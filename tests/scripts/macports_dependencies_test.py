#!/usr/bin/env python3
# Tests for the setup-macports action's dependency step, run the way GitHub
# runs it (bash -e -o pipefail) against a stub port command. A grep that
# found no stuck port failed the step under pipefail, after a good install.
#   python3 macports_dependencies_test.py path/to/setup-macports/action.yml
# Exits 77 (skipped) without PyYAML.
import os, subprocess, sys, tempfile

try:
    import yaml
except ImportError:
    print('skipped: no PyYAML')
    sys.exit(77)

step = next(s for s in yaml.safe_load(open(sys.argv[1]))['runs']['steps'] if s.get('name') == 'Install dependencies')
fails = 0


def check(name, ok):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name)
    fails += not ok


# A port command that prints a stuck port's error on the first install when
# STUCK is set, fails every install when FAIL is set, and logs its calls
PORT = '''#!/bin/sh
echo "$*" >> "$LOG"
[ "$1" = file ] && { echo "$ROOT/Portfile"; exit 0; }
[ "$1" = -N ] && shift
if [ "$1" = install ]; then
    if [ -n "$STUCK" ] && [ ! -e "$ROOT/stuck" ]; then
        touch "$ROOT/stuck"
        echo "Error: zlib cannot be built while another version of zlib is active."
        exit 1
    fi
    [ -n "$FAIL" ] && { echo "Error: Failed to build cmake"; exit 1; }
    echo "--->  Installing cmake"
fi
exit 0
'''


def run_step(**env):
    """Runs the step with MacPorts' tree under a temporary root; returns its
    exit status and the port calls."""
    with tempfile.TemporaryDirectory() as root:
        local = root + '/opt/local'
        os.makedirs(local + '/bin')
        os.makedirs(local + '/libexec/qt5/mkspecs/modules')
        os.makedirs(root + '/.ci')
        os.makedirs(root + '/stubs')
        open(local + '/libexec/qt5/mkspecs/modules/qt_lib_gui.pri', 'w').write('QT.gui.enabled_features = opengl vulkan\n')
        open(root + '/.ci/dependencies_macports.txt', 'w').write('cmake\nqt5-qtbase\n')
        for name, text in (('opt/local/bin/port', PORT), ('stubs/sudo', '#!/bin/sh\nexec "$@"\n'),
                           ('stubs/sed', '#!/bin/sh\nexit 0\n')):
            open(root + '/' + name, 'w').write(text)
            os.chmod(root + '/' + name, 0o755)
        script = root + '/step.sh'
        open(script, 'w').write(step['run'].replace('/opt/local', local))
        log = root + '/port.log'
        status = subprocess.run(['bash', '--noprofile', '--norc', '-e', '-o', 'pipefail', script], cwd=root,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                env=dict(os.environ, PATH=root + '/stubs:' + os.environ['PATH'], RUNNER_TEMP=root,
                                         ROOT=root, LOG=log, **env)).returncode
        calls = open(log).read().splitlines()
    return status, [c for c in calls if c != 'file wget']


status, calls = run_step()
check('an install with no stuck port passes', status == 0 and calls == ['-N install cmake qt5-qtbase'])
status, calls = run_step(STUCK='1')
check('a port another version blocks is deactivated and the install retried',
      status == 0 and calls == ['-N install cmake qt5-qtbase', '-N -f deactivate zlib', '-N install cmake qt5-qtbase'])
status, calls = run_step(FAIL='1')
check('a failed install fails the step', status != 0)
sys.exit(1 if fails else 0)
