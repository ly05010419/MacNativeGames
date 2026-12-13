"""Dave's C checks (HID and program bindings), compiled as the root Makefile compiles its C tests (C_TEST_CFLAGS).

They live here, not in the root Makefile's C_TESTS: the Launcher's source package leaves games/dave out
(tests/test_launcher_source.py), and the root Makefile is carried.
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
CFLAGS = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all']
UNITS = {'dave_hid': ['tests/test_dave_hid.c', 'runtime/dave_hid.c'],
         'program_bindings': ['tests/test_program_bindings.c']}


@unittest.skipUnless(sys.platform == 'darwin', 'built with xcrun clang')
class DaveCUnits(unittest.TestCase):
    def test_units(self):
        for name, sources in UNITS.items():
            with self.subTest(name), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / name
                subprocess.run(['xcrun', 'clang', *CFLAGS, *sources, '-o', str(exe)], cwd=GAME, check=True)
                run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == '__main__':
    unittest.main()
