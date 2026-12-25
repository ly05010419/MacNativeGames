"""A shader stage Metal has no equivalent for (NVN stage 2 geometry, 3 and 4 tessellation) does not end Animal Crossing or
Kirby and the Forgotten Land: the program's draws are skipped, the game goes on. Kirby ended there, the same player at the
same place four times (crash reports 1647-1650, 2026-12-24). The shared graphics layer has one text for both games."""
import sys, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from game_build import game_view


class UnsupportedStages(unittest.TestCase):
    def test_the_draws_are_skipped_and_the_game_goes_on(self):
        for game in ('acnh', 'kirby'):
            with self.subTest(game=game):
                src = game_view(game, ROOT / 'games' / game / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')
                self.assertNotIn('unsupported NVN stage', src)   # the fatal line
                self.assertIn('o->missing|=1<<st;o->unsupported|=1<<st;', src)
                self.assertIn('if (!(o->missing & 1 << st) || (o->unsupported & 1 << st)) continue;', src)   # never looked up again
                draw = src[src.index('static void draw_inner(const p_draw *dw, const p_draw_idx *di) {'):][:1200]
                self.assertIn('pr->missing && !pr->unsupported && async_shaders()', draw)
                self.assertIn('if (pr && pr->missing) {', draw)   # skipped


if __name__ == '__main__':
    unittest.main()
