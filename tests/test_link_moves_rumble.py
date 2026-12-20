"""A rumble for some of Link's moves (games/totk/runtime/link_moves.h) with a pretend Link: tests/link_moves_probe.m.
No controller, no game content."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and the Xcode command line tools')
class LinkMovesRumbleTests(unittest.TestCase):
    def test_probe(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'probe'
            frameworks = [x for name in ('AppKit', 'GameController', 'CoreHaptics', 'IOKit', 'CoreAudio') for x in ('-framework', name)]
            build = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-DTOTK_GAME_V143=1', '-Wall', '-Wextra',
                                    '-Werror', '-Wno-deprecated-declarations', '-I' + str(ROOT / 'games/totk/runtime'),
                                    str(ROOT / 'tests/link_moves_probe.m'), str(ROOT / 'games/totk/runtime/motion_fusion.c'),
                                    *frameworks, '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            env = {key: value for key, value in os.environ.items() if not key.startswith('TOTK_')}
            run = subprocess.run([str(exe), directory], env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("Link's moves: ok", run.stdout)


if __name__ == '__main__':
    unittest.main()
