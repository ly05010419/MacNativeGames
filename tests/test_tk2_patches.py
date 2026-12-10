"""Tears of the Kingdom NS2's game-code patches (games/totk/runtime/tk2_patches.h through game_patches_ns2.c, GAME_TOTK2),
compiled without game files against a module image laid out as the NS2 main that holds the verified words at every site
(tests/test_tk2_patches.c).

- The real-time frame step: without it the game advanced one fixed 1/60 s step per presented frame, so uncapped at 98 fps
  its clock ran 50 minutes in 30 s where the Switch 1 version's ran 30. With it the clock ran 0.935 game minutes a second
  against the Switch 1 version's 0.957 (same save, a picture every 2 s, 2026-12-10). Checked: the patched words, the data
  page the game reads, the mean of the last five present intervals with its hitch cut and restart, and "framestep".
- The trampoline check and the fade counters: 1.4.3's high-frame-rate fixes at the NS2 Edition's own sites, in veneers
  in the patch-area tail. Checked: every site and veneer word, and the branch back.
- Cloth and hair get no patch: the NS2 Edition's clock already includes the frame ratio (the header's comment).
- TOTK_REALTIME=0, TOTK_HIGHFPS_FIX=0 and TOTK_FADE_FIX=0 leave what they cover as shipped; a module whose code
  differs, or whose veneer space is in use, is refused."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
SWITCHES = ('TOTK_REALTIME', 'TOTK_HIGHFPS_FIX', 'TOTK_FADE_FIX', 'TOTK_EXCL_ACQUIRE')


@unittest.skipUnless(sys.platform == 'darwin', 'the runtime builds on macOS')
class Tk2Patches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the patch harness')
        cls.directory = tempfile.TemporaryDirectory()
        cls.executable = Path(cls.directory.name) / 'test-tk2-patches'
        build = subprocess.run(
            [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_TOTK2=1', '-DGAME_NS2=1', '-I' + str(TOTK / 'runtime'),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(ROOT / 'tests/test_tk2_patches.c'), str(TOTK / 'runtime/game_patches_ns2.c'),
             '-o', str(cls.executable)],
            capture_output=True, text=True)
        if build.returncode:
            cls.directory.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_mode(self, mode, **env):
        environment = {k: v for k, v in os.environ.items() if k not in SWITCHES}
        environment.update(env)
        return subprocess.run([str(self.executable), mode], capture_output=True, text=True, env=environment, timeout=60)

    def assert_passes(self, mode, **env):
        result = self.run_mode(mode, **env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'0 failures; {mode}', result.stdout)
        return result

    def test_every_patch_in_place(self):
        result = self.assert_passes('patch')
        self.assertIn('real-time frame step: producer and second path at 9 guarded words', result.stderr)
        self.assertIn('trampoline check at the game\'s own 60 Hz scale', result.stderr)
        self.assertIn('fade counters at least 1 at 4 sites', result.stderr)

    def test_the_switches_leave_the_game_as_shipped(self):
        self.assert_passes('as-shipped', TOTK_REALTIME='0', TOTK_HIGHFPS_FIX='0')
        self.assert_passes('realtime-only', TOTK_HIGHFPS_FIX='0')
        self.assert_passes('no-fade', TOTK_FADE_FIX='0')

    def test_code_that_differs_is_refused(self):
        """One word differs at a site of each patch, or the veneer space holds a byte: the game stops before anything
        is written over unknown code."""
        for mode, message in (('mismatch-step', 'frame-step code differs from verified 1.4.3'),
                              ('mismatch-bounce', 'trampoline check differs from verified 1.4.3'),
                              ('mismatch-fade', 'fade code differs from verified 1.4.3'),
                              ('tail-in-use', 'fade veneer space in use')):
            with self.subTest(mode):
                result = self.run_mode(mode)
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn(message, result.stdout)


if __name__ == '__main__':
    unittest.main()
