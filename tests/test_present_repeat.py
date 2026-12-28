"""A locked 60 on a display that can vary its refresh shows each picture at every refresh, and its delay does not add up."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


class PresentRepeat(unittest.TestCase):
    def test_simulated_displays(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'probe'
            subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(NVN), str(ROOT / 'tests/present_repeat_probe.c'), '-lm', '-o', str(exe)], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout)
            self.assertNotIn('FAIL', run.stdout)

    def test_wiring(self):
        mtl = (NVN / 'nvn_mtl.m').read_text()
        fits = mtl[mtl.index('static int repeat_fits(double period) {'):mtl.index('static void present_again(')]
        self.assertIn('mfx_enabled() || hdr_on() || nogpu()', fits)
        self.assertIn('nvn_repeat_ticks(mtl_link_hz(), front_display_variable(), period)', fits)
        again = mtl[mtl.index('static void present_again('):]
        again = again[:again.index('\n}\n')]
        self.assertEqual(again.count('return;'), 2, 'a repeat is left out only when it does not fit or cannot be drawn, never to catch up')
        self.assertIn('!(i == g_pring_last && present_repeat_on())', mtl, 'the picture shown again is never written meanwhile')
        self.assertIn('#ifdef GAME_OOT\nenum { PRESENT_REPEAT_DEFAULT = 1 };\n#else\nenum { PRESENT_REPEAT_DEFAULT = 0 };', mtl)


if __name__ == '__main__':
    unittest.main()
