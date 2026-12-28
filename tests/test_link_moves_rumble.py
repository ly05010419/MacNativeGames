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
    def _run_probe(self, *defines):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'probe'
            stub = Path(directory) / 'shield_stub.c'
            stub.write_text('int probeShield, probeShieldCalls;\nint runtime_foe_shield_hit(void) { probeShieldCalls++; return probeShield; }\n')
            frameworks = [x for name in ('AppKit', 'GameController', 'CoreHaptics', 'IOKit', 'CoreAudio') for x in ('-framework', name)]
            build = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-DPROBE_SHIELD_STUB=1', *defines, '-Wall', '-Wextra',
                                    '-Werror', '-Wno-deprecated-declarations', '-I' + str(ROOT / 'games/totk/runtime'),
                                    str(ROOT / 'tests/link_moves_probe.m'), str(stub), str(ROOT / 'games/totk/runtime/motion_fusion.c'),
                                    *frameworks, '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            env = {key: value for key, value in os.environ.items() if not key.startswith('TOTK_')}
            run = subprocess.run([str(exe), directory], env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("Link's moves: ok", run.stdout)

    def test_probe(self):
        self._run_probe('-DTOTK_GAME_V143=1')

    def test_probe_tk2(self):
        self._run_probe('-DGAME_TOTK2=1', '-DGAME_NS2=1')


if __name__ == '__main__':
    unittest.main()
