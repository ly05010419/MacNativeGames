"""ARK: Survival Evolved in MNG Launcher: built by games/ark/build.py as 2.0.15 from a combined 2.0.15 card image
or the base game with its 2.0.15 update (NSP) and optional DLC NSPs; takes no system fonts; its pages are Controls,
Storage and Saves (ARK/). The shared checks: tests/launcher_port_cases.py."""
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, repo  # noqa: E402


class Ark(PortCase, unittest.TestCase):
    GAME = 'ark'
    BASE, UPDATE = '0100D4A00B284000', '0100D4A00B284800'
    UPDATE_VERSION = 1114112
    SUPPORTED = {0, 1114112}
    DISPLAY, VERSION = '2.0.15', 'v1114112'
    CARD_HOLDS_UPDATE = True
    ADDONS = True
    READS_FONTS = False
    FONTS_PASSED = False
    DATA, PAGES = 'ARK', ('controls', 'storage', 'saves')
    SIGNED_IN = 'games/ark/scripts/package_app.py'
    SIGN_MARKS = ("BUNDLE_ID = 'org.macnativegames.ark'", 'bundle.sign(partial, BUNDLE_ID')

    def test_controls_and_keyboard_map_agree_with_the_launcher(self):
        self.assertTrue((ROOT / 'games/ark/runtime/keyboard_map.h').is_file())
        launcher = (ROOT / 'games/ark/app/launcher.m').read_text()
        for name in ('TOTK_CONTROLS', 'TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE'):
            self.assertIn(name, launcher)
        self.assertIn('#define GAME_FOLDER "ARK"', (ROOT / 'games/ark/runtime/game_version.h').read_text())

    def test_not_on_the_iphone_launcher(self):
        source = (ROOT / 'launcher/Sources/MNGBuilder/GameStrings.swift').read_text()
        self.assertNotIn('"ark"', re.search(r'static let onIPhone = \[([^\]]*)\]', source).group(1))


if __name__ == '__main__':
    unittest.main()
