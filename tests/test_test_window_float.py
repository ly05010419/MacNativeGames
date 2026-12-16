"""A test script's floating window (TOTK_WINDOW_FLOAT=1) makes the app an accessory app, in every game's front end.

macOS stops the display link of a covered window, so a covered test window presents nothing and its frame numbers say
nothing. A floating window is enough over ordinary windows, but over another app's full screen Space only an accessory
app's window is shown (games/totk/runtime/frontend.m, 2026-11-03: the user working full screen). Mario Kart 8 Deluxe's
front end floated its window without it: both race runs of 2026-12-09 night (seed-in-place-2, -3) were covered until
about frame 8,600, and the race ran on the fallback present (20 ms frames on the 100 Hz screen)."""
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
ACCESSORY = re.compile(r'getenv\("TOTK_WINDOW_FLOAT"\).{0,120}NSApplicationActivationPolicyAccessory', re.S)


def floats_without_accessory(text):
    """The front end floats its window for test scripts but leaves the app a regular one."""
    return 'TOTK_WINDOW_FLOAT' in text and 'NSFloatingWindowLevel' in text and not ACCESSORY.search(text)


class TestWindowFloat(unittest.TestCase):
    def test_every_floating_test_window_belongs_to_an_accessory_app(self):
        fronts = sorted(ROOT.glob('games/*/runtime/frontend*.m'))
        self.assertTrue(fronts)
        wrong = [str(p.relative_to(ROOT)) for p in fronts if floats_without_accessory(p.read_text(errors='replace'))]
        self.assertEqual(wrong, [], 'set NSApplicationActivationPolicyAccessory when TOTK_WINDOW_FLOAT=1, as '
                                    'games/totk/runtime/frontend.m does')

    def test_the_check_catches_mario_kart_s_front_end_of_2026_12_09(self):
        # 3bb13be2's front end: floating window, regular app.
        old = subprocess.run(['git', 'show', '3bb13be2:games/mk8dx/runtime/frontend.m'], cwd=ROOT,
                             capture_output=True, text=True)
        if old.returncode:
            self.skipTest('commit 3bb13be2 is not in this checkout')
        self.assertTrue(floats_without_accessory(old.stdout))
        self.assertFalse(floats_without_accessory((ROOT / 'games/totk/runtime/frontend.m').read_text()))


if __name__ == '__main__':
    unittest.main()
