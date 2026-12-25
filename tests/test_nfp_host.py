"""The virtual NFC reader's validation, scan queue, events and per-UID area storage."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which('cc'), 'requires a C compiler')
class NfpHostTests(unittest.TestCase):
    def test_virtual_reader(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'nfp-test'
            result = subprocess.run(['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L',
                                     '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                     '-pthread', str(ROOT / 'tests/test_nfp_host.c'), '-o', str(exe)],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10,
                                    env={**os.environ, 'TMPDIR': tmp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('nfp host: OK', result.stdout)


if __name__ == '__main__':
    unittest.main()
