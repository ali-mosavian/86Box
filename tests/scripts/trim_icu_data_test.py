#!/usr/bin/env python3
# Tests for .ci/trim_icu_data.py: the compiler that rebuilds ICU's data
# library. A cross build gives its own (macOS slices were built with the
# host's clang, which made Linux objects), and the default is the platform's.
# The tools the script runs are stubbed; the test checks what it runs.
#   python3 trim_icu_data_test.py path/to/trim_icu_data.py
import importlib.util, os, sys, tempfile

spec = importlib.util.spec_from_file_location('trim_icu_data', sys.argv[1])
trim = importlib.util.module_from_spec(spec)
spec.loader.exec_module(trim)
fails = 0


def check(name, ok):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name)
    fails += not ok


# Answers for the tools a macOS slice is trimmed with, keyed by tool and option
ANSWERS = {
    ('lipo', '-archs'): 'arm64\n',
    ('nm', '-gU'): '0000000000004000 S _icudt77_dat\n',
    ('otool', '-D'): 'in.dylib:\n@rpath/libicudata.77.dylib\n',
    ('otool', '-L'): 'in.dylib:\n\t@rpath/libicudata.77.dylib (compatibility version 77.0.0, current version 77.1.0)\n',
    ('otool', '-l'): '    minos 11.0\n',
}


def compiler_used(args, header):
    """Runs the script's main on a library starting with header; returns the
    compiler it linked the trimmed library with."""
    used = []

    def run(*cmd):
        if cmd[0] == 'lipo' and '-output' in cmd:
            open(cmd[-1], 'wb').close()
            return ''
        for (tool, option), answer in ANSWERS.items():
            if cmd[0] == tool and option in cmd:
                return answer
        used.append(cmd[0])
        open(cmd[cmd.index('-o') + 1], 'wb').close()
        return ''

    trim.run = run
    trim.find_package = lambda data: 0
    trim.sections = lambda path, arch: [('__TEXT', '__const', 0, 16)]
    trim.trim_package = lambda data, start, end: (b'package', 1)
    trim.trim_elf = lambda path, cc, workdir: used.append(cc)
    with tempfile.TemporaryDirectory() as workdir:
        library = os.path.join(workdir, 'libicudata.dylib')
        open(library, 'wb').write(header + bytes(12))
        sys.argv = ['trim_icu_data.py'] + args + [library]
        trim.main()
    return used


MACHO = b'\xcf\xfa\xed\xfe'
check('a cross build\'s compiler builds macOS slices',
      compiler_used(['--cc', '/tc/arm64-apple-darwin-clang'], MACHO) == ['/tc/arm64-apple-darwin-clang'])
check('macOS slices default to clang', compiler_used([], MACHO) == ['clang'])
check('Linux libraries default to cc', compiler_used([], b'\x7fELF') == ['cc'])
sys.exit(1 if fails else 0)
