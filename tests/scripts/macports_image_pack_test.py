#!/usr/bin/env python3
# Tests for the env-image-save action's MacPorts packing, run with bsdtar (as
# macOS' tar) on a tree whose file has an extended attribute. Linux build
# containers unpack the image with GNU tar, which warned about macOS' file
# flags and attributes once per file.
#   python3 macports_image_pack_test.py path/to/env-image-save/action.yml
# Exits 77 (skipped) without PyYAML, bsdtar, zstd, GNU tar or user attributes.
import os, shutil, subprocess, sys, tempfile


def skip(why):
    print('skipped: ' + why)
    sys.exit(77)


try:
    import yaml
except ImportError:
    skip('no PyYAML')
for tool in 'bsdtar', 'zstd':
    if not shutil.which(tool):
        skip('no ' + tool)
if 'GNU tar' not in subprocess.run(['tar', '--version'], capture_output=True, text=True).stdout:
    skip('no GNU tar')

step = next(s for s in yaml.safe_load(open(sys.argv[1]))['runs']['steps'] if s.get('name') == 'Pack image')
fails = 0


def check(name, ok):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name)
    fails += not ok


with tempfile.TemporaryDirectory() as root:
    os.makedirs(root + '/opt/local/lib')
    os.makedirs(root + '/opt/local/bin')
    os.makedirs(root + '/stubs')
    os.makedirs(root + '/out')
    library = root + '/opt/local/lib/libz.1.dylib'
    open(library, 'w').write('library\n')
    try:
        os.setxattr(library, 'user.test', b'1')
    except OSError:
        skip('no user attributes on ' + root)
    # No inactive ports; sudo runs the command; macOS' tar is bsdtar
    for name, text in (('opt/local/bin/port', '#!/bin/sh\nexit 0\n'), ('stubs/sudo', '#!/bin/sh\nexec "$@"\n'),
                       ('stubs/tar', '#!/bin/sh\nexec bsdtar "$@"\n')):
        open(root + '/' + name, 'w').write(text)
        os.chmod(root + '/' + name, 0o755)
    script = root + '/step.sh'
    open(script, 'w').write(step['run'].replace('/opt/local/bin/port', root + '/opt/local/bin/port')
                            .replace('-C /', '-C ' + root))
    packed = subprocess.run(['bash', '--noprofile', '--norc', '-e', '-o', 'pipefail', script],
                            env=dict(os.environ, PATH=root + '/stubs:' + os.environ['PATH'], RUNNER_TEMP=root))
    unpacked = subprocess.run(['sh', '-c', 'zstd -dc "$1" | tar -C "$2" -xf -', 'unpack',
                               root + '/build-env.tar.zst', root + '/out'], capture_output=True, text=True)
    check('the image packs', packed.returncode == 0)
    check('GNU tar unpacks it without warnings', unpacked.returncode == 0 and unpacked.stderr == '')
    check('it holds MacPorts\' files', os.path.isfile(root + '/out/opt/local/lib/libz.1.dylib'))
sys.exit(1 if fails else 0)
