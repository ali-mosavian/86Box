# Helpers for the tests of the setup-macports action: runs one of its steps
# the way GitHub runs it (bash -e -o pipefail), against a MacPorts tree under
# a temporary root. The step and qt.sh are rewritten to use that tree, and
# sudo runs its command. Tests put stub tools in place with write().
import os, subprocess, tempfile, yaml


class Root:
    def __init__(self, action):
        self.action = action
        self.temp = tempfile.TemporaryDirectory()
        self.dir = self.temp.name
        self.local = self.dir + '/opt/local'
        qt = open(os.path.join(os.path.dirname(action), 'qt.sh')).read()
        self.write('action/qt.sh', qt.replace('/opt/local', self.local))
        self.write('stubs/sudo', '#!/bin/sh\nexec "$@"\n', 0o755)
        os.makedirs(self.local + '/bin')
        os.makedirs(self.dir + '/temp')

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.temp.cleanup()

    def write(self, path, text, mode=0o644):
        path = os.path.join(self.dir, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'w').write(text)
        os.chmod(path, mode)

    def read(self, path):
        return open(os.path.join(self.dir, path)).read()

    def run(self, name, **env):
        """Runs the step called name; returns its exit status and output."""
        steps = yaml.safe_load(open(self.action))['runs']['steps']
        script = next(s for s in steps if s.get('name') == name)['run']
        self.write('step.sh', script.replace('/opt/local', self.local))
        result = subprocess.run(['bash', '--noprofile', '--norc', '-e', '-o', 'pipefail', self.dir + '/step.sh'],
                                cwd=self.dir, capture_output=True, text=True,
                                env=dict(os.environ, PATH=self.dir + '/stubs:' + os.environ['PATH'],
                                         RUNNER_TEMP=self.dir + '/temp', GITHUB_ACTION_PATH=self.dir + '/action',
                                         ROOT=self.dir, **env))
        return result.returncode, result.stdout + result.stderr
