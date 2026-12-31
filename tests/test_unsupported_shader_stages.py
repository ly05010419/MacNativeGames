"""A shader stage Metal has no equivalent for (NVN stage 2 geometry, 3 and 4 tessellation) does not end a game on
Animal Crossing's code: the program's draws are skipped, the game goes on. Kirby ended there, the same player at the same
place four times (crash reports 1647-1650, 2026-12-24), Mario Party after 85 minutes (2220, 2026-12-30)."""
import sys, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from game_build import game_view


SKIPS = ('acnh', 'kirby', 'jamboree', 'aocx', 'hwdex', 'p5r', 'mk8dx')   # the games on that code


class UnsupportedStages(unittest.TestCase):
    def test_the_draws_are_skipped_and_the_game_goes_on(self):
        for game in SKIPS:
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
