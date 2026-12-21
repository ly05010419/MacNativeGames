"""The game's HD rumble on a DualSense's own haptics (shared/runtime/dualsense_haptics.h) against a pretend sound system:
tests/dualsense_haptics_probe.m. No controller, no sound, no game content."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and the Xcode command line tools')
class DualSenseHapticsTests(unittest.TestCase):
    def test_probe(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'probe'
            frameworks = [x for name in ('AppKit', 'GameController', 'CoreHaptics', 'IOKit') for x in ('-framework', name)]
            build = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-DGAME_OOT=1', '-DGAME_NS2=1', '-Wall', '-Wextra',
                                    '-Werror', '-Wno-deprecated-declarations', '-I' + str(ROOT / 'games/oot/runtime'),
                                    str(ROOT / 'tests/dualsense_haptics_probe.m'), str(ROOT / 'games/oot/runtime/motion_fusion.c'),
                                    *frameworks, '-lz', '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            env = {key: value for key, value in os.environ.items() if not key.startswith('TOTK_')}
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('DualSense haptics: ok', run.stdout)


if __name__ == '__main__':
    unittest.main()
