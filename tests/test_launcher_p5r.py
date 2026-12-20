"""Persona 5 Royal in MNG Launcher (the third batch, 2026-12-01): built by games/p5r/build.py as 1.0.2 from the base game and
its 1.0.2 update (required), of the Asian / European release or the American one; add-ons are refused; it asks for no system font, so none is asked for or passed; its pages are Storage and Saves (P5R/). Its build
runs Arceus's and Echoes of Wisdom's scripts, so the Launcher carries those folders. Its iPhone / iPad build is not made
yet, so it is not on the iPhone Launcher. The shared checks: tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, repo  # noqa: E402


class P5r(PortCase, unittest.TestCase):
    GAME = 'p5r'
    BASE, UPDATE = '01004B10157F2000', '01004B10157F2800'
    UPDATE_VERSION = 65536
    SUPPORTED = {0, 65536}
    DISPLAY, VERSION = '1.0.2', 'v65536'
    READS_FONTS = False
    FONTS_PASSED = False
    DATA, PAGES = 'P5R', ('storage', 'saves')
    SIGNED_IN = 'games/p5r/scripts/package_app.py'
    SIGN_MARKS = ("BUNDLE_ID = 'org.macnativegames.p5r'", 'bundle.sign(stage, BUNDLE_ID')

    def test_the_american_release_is_the_same_game(self):
        self.assertEqual(repo.game_of_title('01005CA01580E000'), 'p5r')
        self.assertEqual(repo.game_of_title('01005CA01580E800'), 'p5r')

    def test_compressed_packages_are_built(self):   # decompressed before the build (tests/test_open_packages.py)
        plan = self.plan(self.item('base.nsz', 'base', self.BASE), self.item('update.nsp', 'update', self.UPDATE, 65536))
        self.assertEqual(self.own(plan), [])

    def test_the_launcher_carries_the_folders_its_build_reads(self):
        self.assertEqual(repo.GAME_FOLDERS['p5r'], ('p5r', 'pla', 'eow'))
        script = (ROOT / 'games/p5r/scripts/build_p5r.py').read_text()
        self.assertIn("PLA_SCRIPTS = ROOT / 'games/pla/scripts'", script)
        self.assertIn("EOW_SCRIPTS = ROOT / 'games/eow/scripts'", script)

    def test_not_on_the_iphone_launcher_yet(self):
        import re
        source = (ROOT / 'launcher/Sources/MNGBuilder/GameStrings.swift').read_text()
        self.assertNotIn('"p5r"', re.search(r'static let onIPhone = \[([^\]]*)\]', source).group(1))
        self.assertIn('check() below stops before anything is packed', (ROOT / 'games/p5r/ios/tools/build_ipa.py').read_text())


if __name__ == '__main__':
    unittest.main()
