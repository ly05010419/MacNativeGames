"""NVN alpha-test comparisons on Metal with dynamic reference changes."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'Metal runs on macOS')
class SplrAlpha(unittest.TestCase):
    def test_reference_and_depth_writes(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'splr-alpha'
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                '-I' + str(NVN), str(ROOT / 'tests/splr_alpha_probe.m'), '-framework', 'Foundation',
                '-framework', 'Metal', '-o', str(binary)], capture_output=True, text=True, timeout=90)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], env={**os.environ, 'MTL_DEBUG_LAYER': '1'},
                                 capture_output=True, text=True, timeout=60)
            if run.returncode == 77:
                self.skipTest('no Metal device')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('24 alpha colour/depth checks passed', run.stdout)
