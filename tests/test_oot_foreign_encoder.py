"""Ocarina of Time skips a render pass's start barrier when the encoder before it was a game pass (bar_start_mode).
Edge smoothing and MetalFX encode on the same command buffer with encoders of their own, so each of those calls has to
clear that state (oot_bar_foreign). Without it the compose draw read the smoothed picture while it was being written:
vertical bands of an older frame on the left of the screen (2026-12-24)."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
MTL = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'
BYPASS = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/oot_net_bypass.inc'
CALL = re.compile(r'\b(taa_encode|tup_encode|mfxup_encode|mfxup_encode_ex)\([^;]*\bg_cb\b')


class ForeignEncoder(unittest.TestCase):
    def test_every_foreign_encode_clears_the_skipped_barrier(self):
        found = 0
        for path in (MTL, BYPASS):
            lines = path.read_text(encoding='utf-8').splitlines()
            for i, line in enumerate(lines):
                if not CALL.search(line):
                    continue
                found += 1
                near = '\n'.join(lines[max(0, i - 8):i + 1])
                self.assertIn('oot_bar_foreign();', near, f'{path.name}:{i + 1}')
        self.assertGreaterEqual(found, 6)   # a renamed call must not empty this test

    def test_it_clears_the_state_the_start_barrier_goes_by(self):
        text = MTL.read_text(encoding='utf-8')
        body = re.search(r'static inline void oot_bar_foreign\(void\) \{(.*?)\}', text).group(1)
        self.assertIn('g_oot_bar_last, 0', body)
        self.assertIn('int last = atomic_load_explicit(&g_oot_bar_last', text)


if __name__ == '__main__':
    unittest.main()
