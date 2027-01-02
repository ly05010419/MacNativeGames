"""A locked 60 on a display that can vary its refresh shows each picture at every refresh, and its delay does not add up."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
TOTK_FRONTEND = ROOT / 'games/totk/runtime/frontend.m'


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
        self.assertIn('#if defined(GAME_OOT) || ((defined(GAME_BOTW2) || defined(GAME_TOTK2)) && !TARGET_OS_IPHONE)\nenum { PRESENT_REPEAT_DEFAULT = 1 };\n#else\nenum { PRESENT_REPEAT_DEFAULT = 0 };\n#endif', mtl)
        fe = TOTK_FRONTEND.read_text()
        self.assertIn('#if defined(GAME_BOTW2) || defined(GAME_TOTK2)\nstatic _Atomic int windowDisplayHolds80;', fe)
        self.assertIn('int front_display_variable(void){return atomic_load(&windowDisplayVariable);}', fe)

    @unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
    def test_present_repeat_default_per_game(self):
        """PRESENT_REPEAT_DEFAULT is 1 for GAME_OOT, GAME_BOTW2, and GAME_TOTK2 on macOS; 0 for iOS and Switch 1 Zelda builds."""
        mtl = (NVN / 'nvn_mtl.m').read_text()
        start = mtl.index('#if defined(GAME_OOT) || ((defined(GAME_BOTW2) || defined(GAME_TOTK2)) && !TARGET_OS_IPHONE)\nenum { PRESENT_REPEAT_DEFAULT = 1 };')
        snippet = mtl[start:mtl.index('#endif', start) + len('#endif')]
        src = (f'#include <stdio.h>\n#ifdef TEST_IOS\n#undef TARGET_OS_IPHONE\n#define TARGET_OS_IPHONE 1\n#elif !defined(TARGET_OS_IPHONE)\n#define TARGET_OS_IPHONE 0\n#endif\n'
               f'{snippet}\nint main(void) {{ printf("%d\\n", PRESENT_REPEAT_DEFAULT); return 0; }}\n')
        for name, flags, expected in (('botw2_mac', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], '1'),
                                      ('botw2_ios', ['-DGAME_BOTW2=1', '-DGAME_NS2=1', '-DTEST_IOS=1'], '0'),
                                      ('totk2_mac', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], '1'),
                                      ('totk2_ios', ['-DGAME_TOTK2=1', '-DGAME_NS2=1', '-DTEST_IOS=1'], '0'),
                                      ('oot', ['-DGAME_OOT=1'], '1'),
                                      ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1'], '0'),
                                      ('botw_ns1', ['-DGAME_BOTW=1'], '0'),
                                      ('totk143', ['-DTOTK_GAME_V143=1'], '0'),
                                      ('totk_ns1', [], '0')):
            with self.subTest(name), tempfile.TemporaryDirectory() as tmp:
                cfile, exe = Path(tmp) / 'check.c', Path(tmp) / 'check'
                cfile.write_text(src)
                subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', *flags, str(cfile), '-o', str(exe)], check=True)
                out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.strip()
                self.assertEqual(out, expected)


if __name__ == '__main__':
    unittest.main()
