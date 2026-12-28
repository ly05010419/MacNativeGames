"""A compute shader whose pipeline does not build is not compiled again at every dispatch (nvn_compute_retry.h): the
packaging no longer refuses a Mac whose Metal compiler dies on one (games/oot/tests/test_pipeline_gate.py), so the game
meets it."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GAMES = ('totk', 'fefw', 'cp77', 'ark')   # Ocarina of Time and Breath of the Wild use Tears of the Kingdom's


class ComputeRetry(unittest.TestCase):
    def test_the_rule(self):
        for game in GAMES:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                subprocess.run(['clang', '-Wall', '-Werror', '-I', ROOT / f'games/{game}/third_party/d2r_gfx/gfx/nvn',
                                ROOT / 'tests/compute_retry_test.c', '-o', f'{tmp}/t'], check=True)
                self.assertIn('OK', subprocess.run([f'{tmp}/t'], check=True, capture_output=True, text=True).stdout)

    def test_every_build_and_every_dispatch_asks_it(self):
        for game in GAMES:
            with self.subTest(game=game):
                text = (ROOT / f'games/{game}/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
                self.assertEqual(text.count('cs_build(cs, e)'), 1)       # only cs_new builds
                self.assertIn('        if (!cs_due(cs)) return;', text)  # the dispatch


if __name__ == '__main__':
    unittest.main()
