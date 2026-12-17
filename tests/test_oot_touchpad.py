"""Mac DualSense ocarina, without a controller or game files."""
import platform
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(platform.system() == 'Darwin', 'GameController framework')
class Touchpad(unittest.TestCase):
    def test_notes_and_gamepad_merge(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'touchpad'
            subprocess.run(['xcrun', 'clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                            '-fobjc-arc', '-DGAME_OOT=1', '-I', ROOT / 'games/oot/runtime',
                            ROOT / 'tests/test_oot_touchpad.m', '-framework', 'AppKit', '-framework', 'QuartzCore',
                            '-framework', 'GameController', '-o', exe], check=True)
            subprocess.run([exe], check=True)


if __name__ == '__main__':
    unittest.main()
