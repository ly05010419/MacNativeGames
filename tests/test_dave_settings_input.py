"""Settings must not strand keyboard presses in DAVE's real input state machine."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin', 'requires AppKit')
class DaveSettingsInput(unittest.TestCase):
    def test_release_and_close_leave_the_next_game_press_available(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'probe'
            build = subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                    '-Wno-deprecated-declarations', '-DGAME_DAVE=1',
                                    '-I' + str(ROOT / 'games/dave/third_party/d2r_gfx/gfx/nvn/include'),
                                    '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip',
                                    str(ROOT / 'tests/dave_settings_input_probe.m'), '-framework', 'Cocoa',
                                    '-framework', 'Metal', '-framework', 'QuartzCore', '-framework', 'CoreVideo',
                                    '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == '__main__':
    unittest.main()
