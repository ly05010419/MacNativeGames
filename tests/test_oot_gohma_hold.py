"""Gohma's whole fight held at 60 fps (#2434, games/oot/runtime/oot_gohma.h): the fight counter's veneers run natively,
and its wiring into the patches and the frame pacing."""
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'games/oot/runtime'


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64', 'the words are arm64 code')
class Veneer(unittest.TestCase):
    def test_the_words_run(self):
        tmp = tempfile.mkdtemp()
        try:
            done = subprocess.run([sys.executable, '-B', str(ROOT / 'games/oot/tests/oot_gohma_native.py'), '--work-dir', tmp],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            self.assertIn('another node\'s destructor ignored, hers -1 to 0', done.stdout)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class Wiring(unittest.TestCase):
    def test_installed_on_the_mac_with_the_time_step(self):
        src = (RT / 'game_patches_ns2.c').read_text()
        at = src.index('#elif defined(GAME_OOT) && !TARGET_OS_IPHONE\n    patch_oot_timestep(m);')
        mac = src[at:src.index('#elif defined(GAME_OOT)\n', at)]
        self.assertIn('oot_gohma_install(m);', mac)

    def test_the_pacing_asks_it_after_movies(self):
        codec = (RT / 'ns2_codec.c').read_text()
        body = codec[codec.index('int runtime_cutscene_fps(void) {'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('return oot_gohma_hold_fps();', body)

    def test_only_when_the_game_would_run_above_60(self):
        h = (RT / 'oot_gohma.h').read_text()
        self.assertRegex(h, r'\(lock == 0 \|\| lock > 60\) && \(m == MFX_OFF \|\| m == MFX_MAX\)')
        self.assertIn('return hold ? 60 : 0;', h)

    def test_room_does_not_overlap_the_other_users(self):
        h = (RT / 'oot_gohma.h').read_text()
        cell, stub = (int(x, 0) for x in re.search(r'OOT_GOHMA_CELL = (\w+), OOT_GOHMA_STUB = (\w+)', h).groups())
        ms = (RT / 'oot_model_swap.h').read_text()
        self.assertEqual(int(re.search(r'OOT_MS_BODY = (\w+)', ms).group(1), 0), 0x6000)
        self.assertLess(stub + 32 + 11 * 4, 0x6000)
        self.assertGreaterEqual(stub, 0x1000)   # VR's stubs end below 0x1000
        self.assertNotIn(cell, (1024, 2048))     # VR depth flag, model swap's host function
        self.assertGreater(cell, 128)            # time step, resolution, aspect, VR cells


if __name__ == '__main__':
    unittest.main()
