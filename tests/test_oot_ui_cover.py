"""Ocarina of Time's scene-change curtain on a screen that is not 16:9 (2026-12-12, a black block in the middle at 16:10):
the quads that cover the whole layout keep the canvas (gfx/nvn/oot_ui_cover.h), and nvn_mtl.m asks before it squeezes."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


class OotUiCover(unittest.TestCase):
    def test_which_quads_cover(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'cover'
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 str(ROOT / 'tests/test_oot_ui_cover.c'), '-o', str(executable), '-lm'],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('oot ui cover ok', run.stdout)

    def test_asked_before_the_squeeze_is_used(self):
        source = (NVN / 'nvn_mtl.m').read_text()
        body = source[source.index('static void totk_uw_wide_ui('):]
        body = body[:body.index('\n}\n')]
        self.assertIn('#ifdef GAME_OOT\n    if ((ux != 1 || uy != 1) && oot_ui_keeps_canvas(pr, di)) { *pux = *puy = 1; return; }', body)
        self.assertLess(body.index('oot_ui_keeps_canvas'), body.index('ui2d_quad_covers_screen'))


if __name__ == '__main__':
    unittest.main()
