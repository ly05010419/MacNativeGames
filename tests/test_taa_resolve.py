"""Real Metal comparison of the production FP32 tiled resolve and its reference."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'Metal runs on macOS')
class Resolve(unittest.TestCase):
    def test_reference_pixels_edges_history_and_nonfinite_inputs(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'taa-resolve'
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                '-I' + str(NVN), str(ROOT / 'tests/taa_resolve_probe.m'), '-framework', 'Foundation',
                '-framework', 'Metal', '-o', str(binary)], capture_output=True, text=True, timeout=90)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], env={**os.environ, 'MTL_DEBUG_LAYER': '1'},
                                 capture_output=True, text=True, timeout=60)
            if run.returncode == 77:
                self.skipTest('no Metal device')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('384 reference comparisons passed', run.stdout)
