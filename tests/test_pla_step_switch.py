"""Pokémon Legends: Arceus: key 5 switches the experimental 60 fps track without writing the game's read-only text
(crash reports 2213 and 2217, 2026-12-31: the game crashed at the key)."""
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'runs arm64 code')
class StepSwitch(unittest.TestCase):
    def test_the_switch_changes_the_step_and_not_the_text(self):
        with tempfile.TemporaryDirectory() as out:
            binary = Path(out) / 'probe'
            build = subprocess.run(['xcrun', 'clang', '-O2', '-Wall', '-Werror', '-Wno-unused-function', '-Wno-unused-variable', '-DGAME_PLA=1',
                                    f'-I{ROOT / "games/pla/runtime"}', f'-I{ROOT / "shared/runtime"}',
                                    str(ROOT / 'tests/pla_step_probe.c'), '-o', str(binary)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stderr[-3000:])
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])


if __name__ == '__main__':
    unittest.main()
