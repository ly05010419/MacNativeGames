"""Animal Crossing on a screen whose rate is not a multiple of its fixed 60 Hz (the maintainer's 100 Hz).

The display link cannot tick at 60 Hz there: it ticked 50 times a second and the game, waiting for each tick, ran at 49.3 fps
with the GPU at 2.5 ms a frame (2026-12-09). The game is now paced by its own clock and the link runs at the screen's rate,
as in Mario Kart 8 Deluxe's copy; the same day's run measured 59.4 fps. These checks keep the pieces in ACNH's own copy of the
graphics layer (games/acnh/third_party/d2r_gfx, each port carries its own), and keep the probe that covers them
(probe-gfx: dm_nvn_probe_present_interval, with negative control 42).
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/acnh/third_party/d2r_gfx/gfx/nvn'


class AcnhOwnClockPacing(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.hle = (NVN / 'hle_nvn.c').read_text(encoding='utf-8')
        cls.mtl = (NVN / 'nvn_mtl.m').read_text(encoding='utf-8')

    def test_own_clock_only_when_the_screen_is_not_a_multiple(self):
        self.assertIn('paced > 0 && scr > 0 && scr % paced != 0', self.hle)
        self.assertIn('atomic_load(&g_own_clock_flag) && mfx_enabled() == MFX_OFF && !g_uncapped && !g_display_mode', self.hle)

    def test_the_game_does_not_wait_for_link_ticks_on_its_own_clock(self):
        self.assertIn('if (mtl_link_active() && !uncapped_now() && !mfx_own_clock() && !nvn_screen_own_clock())', self.hle)

    def test_the_link_runs_at_the_screens_rate(self):
        self.assertIn('if (mode == 1 && scr > 0 && nvn_screen_own_clock()) return CAFrameRateRangeMake(scr, scr, scr);', self.mtl)
        self.assertIn('if (want == applied && hz == applied_hz && own == applied_own) return;', self.mtl)

    def test_flag_and_probe(self):
        self.assertIn('if (!strcmp(name, "own_clock"))', self.mtl)
        self.assertIn('const int screen[] = {60, 100, 120, 144, 75}, own[] = {0, 1, 0, 1, 1}', self.hle)
        self.assertIn('neg && atoi(neg) == 42 ? 120 : screen[i]', self.hle)
        self.assertIn('void mtl_display_hz_force(int hz)', self.mtl)


if __name__ == '__main__':
    unittest.main()
