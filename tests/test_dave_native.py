"""Compile and run DAVE's data-free C probes with UBSan in the source gate.

Keep references to this standalone port inside tests/: MNG Launcher does not carry
games/dave, while it carries the root Makefile for the games that it builds.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and clang')
class DaveNative(unittest.TestCase):
    def test_hid_abi_and_stage_bindings(self):
        result = subprocess.run(['make', 'test-c'], cwd=ROOT / 'games/dave',
                                capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
