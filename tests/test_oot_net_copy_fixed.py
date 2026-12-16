"""Ocarina of Time on the Mac always uses MetalFX as its upscaler and always skips the end-of-frame network at a native resolution (user 2026-12-08: "跳过是默认
这里去掉 不能修改"): no settings row for it and no saved choice read, and the graphics layer's Mac default stays skip."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class NetCopyFixed(unittest.TestCase):
    def test_no_row_and_no_saved_choice(self):
        panel = (ROOT / 'games/oot/runtime/settings_game.h').read_text()
        self.assertNotIn('原生分辨率时的收尾网络', panel)
        self.assertNotIn('End-of-frame network at native resolution', panel)
        self.assertNotIn('settings_oot_net_copy_row', panel)
        self.assertNotIn('"graphics-net-copy.txt",&v', panel)   # an old saved "runs" no longer applies
        self.assertNotIn('netbp_copy_set_flag(v)', panel)

    def test_upscaler_is_always_metalfx(self):
        """user 2026-12-08: "默认 metalfx， 去掉这行 不能调整了": no Upscaler row, no saved choice read, MetalFX the default."""
        panel = (ROOT / 'games/oot/runtime/settings_game.h').read_text()
        self.assertNotIn('settings_oot_upscaler_row', panel)
        self.assertNotIn('settings_text("放大方式","Upscaler")', panel)
        self.assertNotIn('"graphics-net-bypass.txt",&v', panel)
        bypass = (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/oot_net_bypass.inc').read_text()
        self.assertIn('v = e ? strcmp(e, "0") != 0 : 1;', bypass)

    def test_mac_default_is_skip(self):
        bypass = (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/oot_net_bypass.inc').read_text()
        self.assertIn('v = e ? strcmp(e, "0") != 0 : !TARGET_OS_IPHONE;', bypass)


if __name__ == '__main__':
    unittest.main()
