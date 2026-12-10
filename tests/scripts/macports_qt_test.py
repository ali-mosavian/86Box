#!/usr/bin/env python3
# Tests for the setup-macports action's Qt step against stub port and oras
# commands: qtbase and qtdeclarative are built from source with the Vulkan
# patch, kept in the registry as MacPorts archives, and installed from those
# by the next setup. The step pushed the port's image directory, which a
# pull can't extract, so every setup built Qt from source.
#   python3 macports_qt_test.py path/to/setup-macports/action.yml
# Exits 77 (skipped) without PyYAML or bzip2.
import os, shutil, sys, tarfile

try:
    from macports_stub import Root
except ImportError:
    print('skipped: no PyYAML')
    sys.exit(77)
if not shutil.which('bzip2'):
    print('skipped: no bzip2')
    sys.exit(77)

fails = 0


def check(name, ok):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name)
    fails += not ok


# A port command for qt6-qtbase and qt6-qtdeclarative 6.10.1. An install
# from source makes the port's image directory, with Vulkan support when
# the Portfile has the patch; one without takes the archive in
# incoming/verified, or else the binary archive without Vulkan support.
# Installing copies the image's files over the tree. Calls go to port.log.
PORT = r'''#!/usr/bin/env python3
import os, shutil, sys, tarfile
root, args = os.environ['ROOT'], sys.argv[1:]
local = root + '/opt/local'
open(root + '/port.log', 'a').write(' '.join(args) + '\n')
flags = [a for a in args if a.startswith('-')]
args = [a for a in args if not a.startswith('-')]
name = args[-1] if args else ''
image = '%s/var/macports/software/%s/%s-6.10.1_0.darwin_24.arm64' % (local, name, name)
files = {'qt6-qtbase': ('QtGui.framework/Headers/qtgui-config.h', '#define QT_FEATURE_vulkan 1\n'),
         'qt6-qtdeclarative': ('QtQuick.framework/QtQuick', '__ZN19QQuickGraphicsDevice18fromPhysicalDeviceEP18VkPhysicalDevice_T\n')}

def activate():
    shutil.copytree(image + '/opt/local', local, symlinks=True, dirs_exist_ok=True)
    open(root + '/installed-' + name, 'w').close()

if args[0] == 'file':
    print(root + '/Portfile')
elif args[0] == 'installed':
    if os.path.exists(root + '/installed-' + name):
        print('  %s @6.10.1_0 (active)' % name)
elif args[0] == 'info':
    print('6.10.1\t0')
elif args[0] == 'location':
    print(image)
elif args[0] == 'logfile':
    print(root + '/build.log')
elif name in files and args[0] in ('install', 'upgrade'):
    path, text = files[name]
    archive = '%s/var/macports/incoming/verified/%s.tbz2' % (local, os.path.basename(image))
    shutil.rmtree(image, ignore_errors=True)
    if '-s' in flags:
        vulkan = '-no-feature-vulkan' not in open(root + '/Portfile').read()
        os.makedirs(image + '/opt/local/libexec/qt6/lib/' + os.path.dirname(path))
        open(image + '/+CONTENTS', 'w').close()
        open(image + '/opt/local/libexec/qt6/lib/' + path, 'w').write(text if vulkan else '\n')
        # MacPorts' trees have absolute symlinks
        os.symlink('/opt/local/libexec/qt6/lib/' + path, image + '/opt/local/libexec/qt6/lib/link-' + name)
    elif os.path.isfile(archive):
        os.makedirs(image)
        tarfile.open(archive).extractall(image, **({'filter': 'fully_trusted'} if hasattr(tarfile, 'fully_trusted_filter') else {}))
    else:
        os.makedirs(image + '/opt/local/libexec/qt6/lib/' + os.path.dirname(path))
        open(image + '/opt/local/libexec/qt6/lib/' + path, 'w').write('\n')
    activate()
'''

# An oras that keeps what it pushes under the image's name, and pulls it
ORAS = r'''#!/bin/sh
case $1 in
    pull)
        image=$(echo "$4" | tr / _)
        [ -d "$ROOT/registry/$image" ] || exit 1
        mkdir -p "$3" && cp -R "$ROOT/registry/$image/." "$3"
        ;;
    push)
        image=$(echo "$2" | tr / _)
        mkdir -p "$ROOT/registry/$image" && cp -R "${3%%:*}" "$ROOT/registry/$image/"
        ;;
esac
'''

# GNU sed in place of BSD sed, whose -i takes a suffix argument
SED = '''#!/bin/sh
[ "$1" = -i ] && [ "$2" = "" ] && { shift 2; set -- -i "$@"; }
exec sed "$@"
'''

IMAGE = 'ghcr/build-env:macos15-arm64-0123456789abcdef'


def setup(root, registry=None, patch=True):
    """Runs the step on a fresh tree, with the registry of an earlier run,
    and the Portfile patched unless patch is false; returns its exit status,
    output and the port calls."""
    root.write('opt/local/bin/port', PORT, 0o755)
    root.write('stubs/oras', ORAS, 0o755)
    root.write('stubs/sed', SED.replace('exec sed', 'exec ' + shutil.which('sed')) if patch else '#!/bin/sh\n', 0o755)
    root.write('stubs/nm', '#!/bin/sh\ncat "$2"\n', 0o755)
    root.write('Portfile', 'configure.args -no-feature-vulkan\n')
    if registry:
        shutil.copytree(registry, root.dir + '/registry', symlinks=True)
    status, output = root.run('Ensure Qt has Vulkan support', IMAGE=IMAGE)
    return status, output, root.read('port.log').splitlines()


def archives(registry):
    """The registry's archives that hold a MacPorts image, by image name."""
    found = {}
    for image in os.listdir(registry):
        for name in os.listdir(os.path.join(registry, image)):
            path = os.path.join(registry, image, name)
            if os.path.isfile(path) and name.endswith('.tbz2') and './+CONTENTS' in tarfile.open(path).getnames():
                found[image] = name
    return found


with Root(sys.argv[1]) as first:
    status, output, calls = setup(first)
    portfile = first.read('Portfile')
    check('a new setup builds qtbase and qtdeclarative from source',
          status == 0 and [c for c in calls if ' -s ' in c] == ['-N -s install qt6-qtbase', '-N -s install qt6-qtdeclarative'])
    check('the Portfile turns Vulkan on, with MacPorts\' Vulkan SDK',
          '-feature-vulkan' in portfile and '-no-feature-vulkan' not in portfile and 'VULKAN_SDK=${prefix}' in portfile)
    check('both are kept as MacPorts archives', archives(first.dir + '/registry') == {
        'ghcr_build-env:macos15-arm64-qt6-qtbase-6.10.1_0-vk1': 'qt6-qtbase-6.10.1_0.darwin_24.arm64.tbz2',
        'ghcr_build-env:macos15-arm64-qt6-qtdeclarative-6.10.1_0-vk1': 'qt6-qtdeclarative-6.10.1_0.darwin_24.arm64.tbz2'})

    with Root(sys.argv[1]) as second:
        status, output, calls = setup(second, first.dir + '/registry')
        check('the next setup installs both from those archives', status == 0 and not [c for c in calls if ' -s ' in c] and
              [c for c in calls if 'install qt6-' in c] == ['-N install qt6-qtbase', '-N install qt6-qtdeclarative'])

        second.write('port.log', '')
        status, output = second.run('Ensure Qt has Vulkan support', IMAGE=IMAGE)
        calls = second.read('port.log').splitlines()
        check('an up-to-date Qt is left alone', status == 0 and not [c for c in calls if 'install qt6-' in c or 'upgrade' in c])

with Root(sys.argv[1]) as unpatched:
    status, output, calls = setup(unpatched, patch=False)
    check('a Qt built without Vulkan fails the step', status != 0 and 'without Vulkan support' in output)
sys.exit(1 if fails else 0)
