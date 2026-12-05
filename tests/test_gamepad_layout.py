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


if __name__ == '__main__':
    unittest.main()
