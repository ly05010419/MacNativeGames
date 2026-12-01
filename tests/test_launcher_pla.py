"""Pokémon Legends: Arceus in MNG Launcher (the third batch, 2026-12-01): built by games/pla/build.py as 1.1.1 from a card
image holding the update, or the base game with its 1.1.1 update (a base NSP alone is refused); add-ons are refused; on the
Mac its runtime serves macOS's Arial Unicode, so no fonts are asked for (the ones dropped are still passed, as its fallback);
its one page is Saves (PLA/profile): its shader cache is inside the app, so no Storage page; its iPhone / iPad build
(games/pla/ios, scheme mng-pla) puts it on the iPhone Launcher. The shared checks: tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase  # noqa: E402


class Pla(PortCase, unittest.TestCase):
    GAME = 'pla'
    BASE, UPDATE = '01001F5010DFA000', '01001F5010DFA800'
    UPDATE_VERSION = 65793   # assets/expected-v1.1.1.json 'version'; the build checks the update by its hashes
    SUPPORTED = None
    DISPLAY, VERSION = '1.1.1', 'v1101'
    CARD_HOLDS_UPDATE = True
    READS_FONTS = False
    DATA, PAGES = 'PLA', ('saves',)
    SIGNED_IN = 'games/pla/Makefile'

    def test_its_shader_cache_is_inside_the_app(self):
        launcher = (ROOT / 'games/pla/app/launcher.m').read_text()
        self.assertIn('Library/Application Support/MacNativeGames/PLA', launcher)
        self.assertIn('setenv("TOTK_PROFILE_DIR"', launcher)
        self.assertNotIn('TOTK_SHADER_CACHE', launcher)   # the runtime's own, under the work folder in the app
        self.assertIn('Contents/Resources/Work', (ROOT / 'games/pla/Makefile').read_text())

    def test_it_is_on_the_iphone_launcher(self):
        import re
        source = (ROOT / 'launcher/Sources/MNGBuilder/GameStrings.swift').read_text()
        self.assertIn('"pla"', re.search(r'static let onIPhone = \[([^\]]*)\]', source).group(1))
        self.assertIn("game='pla'", (ROOT / 'games/pla/ios/tools/build_ipa.py').read_text())


if __name__ == '__main__':
    unittest.main()
