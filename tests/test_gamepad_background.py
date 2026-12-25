"""Default-off background controller routing, live toggles, release handling and saved preferences."""
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOTK = Path(__file__).resolve().parents[1] / 'games/totk'


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and Xcode command line tools')
class GamepadBackgroundTests(unittest.TestCase):
    def test_routing_and_persistence(self):
        with tempfile.TemporaryDirectory() as tmp:
            probe, data = Path(tmp) / 'probe', Path(tmp) / 'data'
            data.mkdir()
            build = subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                    str(TOTK / 'tests/gamepad_background/probe.m'), str(TOTK / 'runtime/input_prompts.m'),
                                    '-framework', 'CoreText', '-framework', 'CoreGraphics', '-framework', 'Foundation',
                                    '-framework', 'GameController', '-framework', 'IOKit', '-o', str(probe)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(probe), str(data)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(json.loads(run.stdout.strip().splitlines()[-1])['status'], 'pass')

    def test_switch2_pro_and_amiibo(self):
        for game in (['-DTOTK_GAME_V143=1'], ['-DGAME_BOTW=1', '-DGAME_BOTW190=1']):
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                probe = Path(tmp) / 'probe'
                subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1', *game,
                                '-DMNG_SWITCH2_PRO=1', '-DMNG_SWITCH2_PRO_DEFAULT_ON=1',
                                str(TOTK / 'tests/switch2_pro/probe.m'), str(TOTK / 'runtime/input_prompts.m'),
                                '-framework', 'CoreText', '-framework', 'CoreGraphics', '-framework', 'Foundation',
                                '-framework', 'GameController', '-framework', 'IOKit', '-framework', 'CoreBluetooth',
                                '-framework', 'IOBluetooth', '-o', str(probe)], check=True, timeout=120)
                subprocess.run([str(probe), str(Path(tmp) / 'controls.txt')], check=True, timeout=30)
