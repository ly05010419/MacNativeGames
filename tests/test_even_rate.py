"""The unlocked frame rate on ProMotion: the fastest of 120 / 80 / 60 / 48 / 40 the machine keeps up with (nvn_even_rate.h)."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


class EvenRate(unittest.TestCase):
    @unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
    def test_settles_on_the_fastest_rate_that_holds(self):
        with tempfile.TemporaryDirectory() as tmp:
            probe = Path(tmp) / 'probe'
            subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{NVN}',
                            str(ROOT / 'tests/even_rate_probe.c'), '-o', str(probe)], check=True)
            run = subprocess.run([str(probe)], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_unlocked_ocarina_of_time_on_promotion_only(self):
        hle = (NVN / 'hle_nvn.c').read_text()
        self.assertIn('#ifdef GAME_OOT\nenum { EVEN_RATE_DEFAULT = 1 };\n#else\nenum { EVEN_RATE_DEFAULT = 0 };\n#endif', hle)
        self.assertIn('if (even_on() && period && !atomic_load(&g_fps_lock) && mfx_enabled() == MFX_OFF && !runtime_cutscene_fps() '
                      '&& !dm_detclock_enabled() && mtl_display_holds_any()) {', hle)


if __name__ == '__main__':
    unittest.main()
