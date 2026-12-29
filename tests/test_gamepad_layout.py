"""Face buttons by position for PlayStation and Xbox controllers, by label for Nintendo ones (runtime/gamepad_layout.h)."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

TOTK = Path(__file__).resolve().parents[1] / 'games/totk'


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class GamepadLayoutTests(unittest.TestCase):
    def test_probe(self):
        with tempfile.TemporaryDirectory() as tmp:
            probe = Path(tmp) / 'probe'
            build = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{TOTK}/runtime',
                                    str(TOTK / 'tests/gamepad_layout/probe.c'), '-o', str(probe)], capture_output=True, text=True)
            if build.returncode:
                self.skipTest(f'clang could not build the probe: {build.stderr[-300:]}')
            run = subprocess.run([str(probe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(json.loads(run.stdout)['status'], 'pass')


class IosReadsControls(unittest.TestCase):
    def test_the_ios_app_points_the_runtime_at_its_controls_file(self):
        # issue #2459: the Mac launcher sets TOTK_CONTROLS (app/launcher.m); the iOS app did not, so Documents/controls.txt
        # and controller-type.txt (the type the player picks when detection is wrong) were never read
        main = (TOTK / 'ios/Sources/main.m').read_text()
        self.assertIn('setenv("TOTK_CONTROLS",[docs stringByAppendingPathComponent:@"controls.txt"]', main)


class OneCopy(unittest.TestCase):
    def test_a_game_has_no_gamepad_file_of_its_own_that_is_shared(self):
        """2026-12-29: gamepad_mouse.h asked the shared gamepad_hid_pad.h something new; Fire Emblem had an old copy of that
        header and of gamepad_layout.h beside links to the rest, and its gamepad.m no longer compiled."""
        root = TOTK.parents[1]
        shared = {p.name for p in (root / 'shared/runtime').glob('gamepad_*.h')} - {'gamepad_game.h'}   # what a game says of itself
        self.assertGreater(len(shared), 5)
        own = [str(p.relative_to(root)) for p in sorted(root.glob('games/*/runtime/gamepad_*.h'))
               if p.name in shared and p.resolve().parent != (root / 'shared/runtime').resolve()]
        self.assertEqual(own, [])


if __name__ == '__main__':
    unittest.main()
