"""Switch 2 Pro Controller in the Breath of the Wild Mac build: the shared driver, and the BOTW targets' wiring.

The offline transport probe is Ocarina of Time's (games/oot/tests/test_switch2_pro.m) compiled the way a BOTW build compiles
runtime files: GAME_TOTK_RT, GAME_BOTW and GAME_BOTW190 with MNG_SWITCH2_PRO, against the files linked into
games/totk/runtime. The make checks see that only the BOTW targets carry the driver and the Bluetooth frameworks."""
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TOTK = ROOT / 'games/totk'
BOTW_FLAGS = ['-DGAME_TOTK_RT=1', '-DGAME_BOTW=1', '-DGAME_BOTW190=1', '-DMNG_SWITCH2_PRO=1']


class Switch2ProBotw(unittest.TestCase):
    def test_runtime_links_share_the_driver(self):
        for name in ('switch2_pro.h', 'switch2_pro.m', 'switch2_proto.h'):
            link = TOTK / 'runtime' / name
            self.assertTrue(link.is_symlink(), link)
            self.assertEqual(link.resolve(), (ROOT / 'shared/runtime' / name).resolve())

    def test_gates_are_not_oot_only(self):
        for rel in ('shared/runtime/gamepad_core.h', 'shared/runtime/gamepad.m', 'shared/runtime/gamepad_feedback.m'):
            text = (ROOT / rel).read_text()
            gated = '\n'.join(line for line in text.splitlines() if 'MNG_SWITCH2_PRO' in line)
            self.assertNotIn('GAME_OOT', gated, rel)
        settings = (TOTK / 'runtime/settings_game.h').read_text()
        self.assertIn('switch2_pro_enabled()', settings)
        self.assertIn('switch2-pro.txt', settings)

    @unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and Xcode command line tools')
    def test_transport(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'probe'
            head = ['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', *BOTW_FLAGS, '-fobjc-arc',
                    '-Wno-deprecated-declarations']
            build = subprocess.run([*head, str(HERE / 'switch2_pro/test_switch2_pro_botw.m'),
                                    '-framework', 'Foundation', '-framework', 'CoreBluetooth', '-framework', 'IOBluetooth',
                                    '-o', str(exe)], capture_output=True, text=True, timeout=90)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=20)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('16 button positions', run.stdout)

    @unittest.skipUnless(shutil.which('make'), 'needs make')
    def test_only_botw_targets_link_the_driver(self):
        if str(HERE) not in sys.path:
            sys.path.insert(0, str(HERE))
        from test_runtime_sources import commands
        for target in ('build/totk-native-botw160', 'build/totk-native-botw190'):
            text = '\n'.join(commands(TOTK, target))
            for word in ('-DMNG_SWITCH2_PRO=1', 'runtime/switch2_pro.m', '-framework CoreBluetooth', '-framework IOBluetooth'):
                self.assertIn(word, text, target)
        for target in ('build/totk-native-v143', 'build/totk-native-tk2'):
            text = '\n'.join(commands(TOTK, target))
            for word in ('switch2_pro', 'MNG_SWITCH2_PRO', 'CoreBluetooth', 'IOBluetooth'):
                self.assertNotIn(word, text, target)

    def test_ios_project_excludes_switch2_pro(self):
        text = (TOTK / 'ios/project.yml').read_text()
        self.assertIn('- switch2_pro.m', text)

    def test_update_runtime_adds_bluetooth_description_for_botw(self):
        if str(ROOT) not in sys.path:
            sys.path.insert(0, str(ROOT))
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            work = root / 'work'
            for game, expect in (('botw', True), ('totk', False)):
                app = root / f'{game}.app'
                (app / 'Contents').mkdir(parents=True)
                plist = app / 'Contents/Info.plist'
                plist.write_bytes(plistlib.dumps({'CFBundleIdentifier': f'org.macnativegames.{game}'}))
                update_runtime.record_commit(app, work, game=game)
                info = plistlib.loads(plist.read_bytes())
                self.assertEqual('NSBluetoothAlwaysUsageDescription' in info, expect, game)


if __name__ == '__main__':
    unittest.main()
