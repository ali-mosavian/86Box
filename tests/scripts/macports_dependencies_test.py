#!/usr/bin/env python3
# Tests for the setup-macports action's dependency step against a stub port
# command. A grep that found no stuck port failed the step under pipefail,
# after a good install, and an install that replaces the Vulkan Qt has to
# fail it.
#   python3 macports_dependencies_test.py path/to/setup-macports/action.yml
# Exits 77 (skipped) without PyYAML.
import sys

try:
    from macports_stub import Root
except ImportError:
    print('skipped: no PyYAML')
    sys.exit(77)

fails = 0


def check(name, ok):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name)
    fails += not ok


# A port command that logs its calls; an install prints a stuck port's error
# the first time when STUCK is set, fails when FAIL is set, and replaces Qt
# with one without Vulkan when NOVULKAN is set
PORT = '''#!/bin/sh
echo "$*" >> "$ROOT/port.log"
[ "$1" = file ] && { echo "$ROOT/Portfile"; exit 0; }
[ "$1" = -N ] && shift
if [ "$1" = install ]; then
    if [ -n "$STUCK" ] && [ ! -e "$ROOT/stuck" ]; then
        touch "$ROOT/stuck"
        echo "Error: zlib cannot be built while another version of zlib is active."
        exit 1
    fi
    [ -n "$FAIL" ] && { echo "Error: Failed to build cmake"; exit 1; }
    [ -n "$NOVULKAN" ] && echo > "$QT_GUI_CONFIG"
    echo "--->  Installing cmake"
fi
exit 0
'''


def run_step(**env):
    """Runs the step with Vulkan Qt installed; returns its exit status and
    the port calls."""
    with Root(sys.argv[1]) as root:
        qt = root.local + '/libexec/qt6/lib'
        root.write('opt/local/bin/port', PORT, 0o755)
        root.write('stubs/sed', '#!/bin/sh\nexit 0\n', 0o755)
        root.write('stubs/nm', '#!/bin/sh\ncat "$2"\n', 0o755)
        root.write('.ci/dependencies_macports.txt', 'cmake\nqt6-qtbase\n')
        root.write(qt + '/QtGui.framework/Headers/qtgui-config.h', '#define QT_FEATURE_vulkan 1\n')
        root.write(qt + '/QtQuick.framework/QtQuick', '__ZN19QQuickGraphicsDevice18fromPhysicalDeviceEP18VkPhysicalDevice_T\n')
        root.write('port.log', '')
        status, _ = root.run('Install dependencies', QT_GUI_CONFIG=qt + '/QtGui.framework/Headers/qtgui-config.h', **env)
        calls = root.read('port.log').splitlines()
    return status, [c for c in calls if c != 'file wget']


status, calls = run_step()
check('an install with no stuck port passes', status == 0 and calls == ['-N install cmake qt6-qtbase'])
status, calls = run_step(STUCK='1')
check('a port another version blocks is deactivated and the install retried',
      status == 0 and calls == ['-N install cmake qt6-qtbase', '-N -f deactivate zlib', '-N install cmake qt6-qtbase'])
status, calls = run_step(FAIL='1')
check('a failed install fails the step', status != 0)
status, calls = run_step(NOVULKAN='1')
check('an install that replaces the Vulkan Qt fails the step', status != 0)
sys.exit(1 if fails else 0)
