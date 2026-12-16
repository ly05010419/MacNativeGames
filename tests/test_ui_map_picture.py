"""The map at 16:10, 21:9 and 32:9 (games/totk/third_party/d2r_gfx/gfx/nvn/ui_map_picture.h): its ground is squeezed with the
markers over it. Breath of the Wild, both versions, kept it at the screen's width, so the markers were off (2026-12-16)."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LAYER = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
PROBE = '''#include "ui_map_picture.h"
int main(void) {
    const float ground[4] = {-1.172f, 1.172f, -1, 1}, stone[4] = {-1, 1, -1, 1}, strip[4] = {-3.5f, 3.6f, 0.9f, 1};
    if (!ui_map_picture(1, ground)) return 1;   /* both games' map, as measured */
    if (ui_map_picture(1, stone)) return 2;     /* the stone behind it, a menu's dimming */
    if (ui_map_picture(4, strip)) return 3;     /* a film's bar */
    if (ui_map_picture(-1, ground)) return 4;   /* a draw that is no such quad: its box is an earlier one's */
    return 0;
}
'''


def function(name):
    text = (LAYER / 'nvn_mtl.m').read_text(encoding='utf-8')
    body = text[text.index(f'static void {name}('):]
    return body[:body.index('\n}\n')]


class UiMapPicture(unittest.TestCase):
    @unittest.skipUnless(Path('/usr/bin/xcrun').exists(), 'needs Apple clang')
    def test_the_ground_is_told_from_the_backdrops(self):
        with tempfile.TemporaryDirectory() as folder:
            source, probe = Path(folder) / 'probe.c', Path(folder) / 'probe'
            source.write_text(PROBE)
            subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{LAYER}', str(source), '-o', str(probe)],
                           check=True, capture_output=True, text=True)
            self.assertEqual(subprocess.run([str(probe)], timeout=30).returncode, 0)

    def test_both_rules_ask_it(self):
        botw = function('botw_uw_backdrop')
        self.assertLess(botw.index('if (ui_map_picture(cover, g_ui2d_box)) return;'), botw.index('if (cover == 1) *pux = *puy = 1;'))
        self.assertIn('if (ui_map_picture(cover, g_ui2d_box)) { kept = 0; world = 1; }', function('totk_uw_wide_ui'))


if __name__ == '__main__':
    unittest.main()
