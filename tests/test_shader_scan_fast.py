"""Single-pass MSL reflection scans (nvn_refl_mark_stores, nvn_pool_sources_pooled, refl_mark_fetches)
keep identical semantics while avoiding O(bindings * MSL_bytes) repeated strstr passes."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
POOL_TEST = ROOT / 'games/oot/tests/pool_sources.m'


class ShaderScanFast(unittest.TestCase):
    @unittest.skipUnless(shutil.which('xcrun'), 'needs Xcode command line tools')
    def test_pool_sources_and_store_marks_probe(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'pool_sources'
            subprocess.run(
                ['xcrun', 'clang', '-DGAME_OOT=1', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-fobjc-arc', str(POOL_TEST), str(NVN / 'nvn_pool_sources.m'),
                 '-framework', 'Foundation', '-o', str(exe)],
                check=True,
            )
            run = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn('PASS', run.stdout)

    def test_refl_mark_fetches_single_pass_wiring(self):
        mtl = (NVN / 'nvn_mtl.m').read_text()
        start = mtl.index('static void refl_mark_fetches(')
        end = mtl.index('\n}\n', start)
        body = mtl[start:end]
        self.assertIn('static const char k_read[] = ".read(";', body)
        self.assertIn('strstr(s, k_read)', body)
        self.assertNotIn('%s.read(', body)


if __name__ == '__main__':
    unittest.main()
