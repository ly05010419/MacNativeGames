"""Animal Crossing's field ranges follow the picture's ratio (user 2026-12-10: "做 改游戏自己的地面绘制范围", then
"地面加载正常了 但是 物品 还是 没有加载", "人物走动的时候 游戏物品才渲染"). At 3440x474 the game drew the ground, the
field drawer's items and the model renderer's things only in its 16:9 ranges; the things came in only once the player
walked. games/acnh/runtime/game_patches.c widens each range by the same factor (ratio / (16/9), at most 4.5) and, when the
factor changes, sets the game's own request to put every tile in again (runs vf2, vf3: x 345..1145 standing, against
735..985). These checks keep each part in place; the game itself is checked by running it."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PATCHES = ROOT / 'games/acnh/runtime/game_patches.c'


def body(text, start):
    part = text[text.index(start):]
    return part[:part.index('\n}\n')]


class AcnhFieldBands(unittest.TestCase):
    def setUp(self):
        self.src = PATCHES.read_text(encoding='utf-8')
        self.install = body(self.src, 'static void acnh_band_install(Module *m) {')
        self.set = body(self.src, 'static void acnh_band_set(float a) {')

    def test_ground_and_items_bands(self):
        self.assertIn('{"ground", 0x11fe014, 0x291c2a68u', self.src)
        self.assertIn('{"items", 0x14688a4, 0xb91a3a6au', self.src)
        self.assertIn('#define ACNH_BAND_MAX 4.5', self.src)

    def test_model_area_reach_both_branches(self):
        sites = re.findall(r'\{(0x[0-9a-f]+), (\d)\},', self.src[self.src.index('acnh_reach[] = {'):])
        self.assertEqual(sites[:2], [('0x1125fec', '5'), ('0x112614c', '4')])
        self.assertIn('#define ACNH_REACH_FSUB 0x1e283803u', self.src)
        self.assertIn('if (got != ACNH_REACH_FSUB)', self.install)   # the original instruction is checked first
        self.assertIn('fmul s8, s8, s<v>', self.install)
        self.assertIn('fmul s9, s9, s<v>', self.install)

    def test_reach_shares_the_bands_factor(self):
        self.assertIn('if (f > ACNH_BAND_MAX) f = ACNH_BAND_MAX;', self.set)
        self.assertIn('float reach = (float)(f > 1 ? f : 1);', self.set)

    def test_new_factor_asks_the_games_full_pass(self):
        self.assertIn('#define ACNH_REFRESH_FLAGS 0x4fdfb34', self.src)
        reach = self.set[self.set.index('float reach'):]
        self.assertIn('atomic_fetch_or((_Atomic(uint16_t) *)(void *)(acnh_main + ACNH_REFRESH_FLAGS), 1)', reach)

    def test_called_when_the_ratio_changes(self):
        self.assertIn('acnh_band_set(runtime_aspect_now())', self.src)
        changed = body(self.src, 'void runtime_aspect_changed(')
        self.assertIn('acnh_band_set(', changed)


if __name__ == '__main__':
    unittest.main()
