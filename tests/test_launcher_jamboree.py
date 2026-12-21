"""Super Mario Party Jamboree in MNG Launcher (2026-12-21, user: "做！"): built by games/jamboree/build.py as 2.3.0 from the
base game and its 2.3.0 update; its pages are Controls, Storage and Saves (Jamboree/). The shared checks:
tests/launcher_port_cases.py; the build's own steps: tests/test_jamboree_launcher_build.py."""
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, repo  # noqa: E402
from tools import open_packages  # noqa: E402


class Jamboree(PortCase, unittest.TestCase):
    GAME = 'jamboree'
    BASE, UPDATE = '0100965017338000', '0100965017338800'
    UPDATE_VERSION = 458752
    SUPPORTED = {0, 458752}
    DISPLAY, VERSION = '2.3.0', 'v458752'
    DATA, PAGES = 'Jamboree', ('controls', 'storage', 'saves')
    SIGNED_IN = 'games/jamboree/scripts/package_app.py'
    SIGN_MARKS = ("BUNDLE_ID = 'org.macnativegames.jamboree'", 'bundle.sign(stage, BUNDLE_ID')

    def test_its_launcher_keeps_the_data_where_the_pages_look(self):
        self.assertTrue((ROOT / 'games/jamboree/runtime/keyboard_map.h').is_file())
        self.assertIn('TOTK_CONTROLS', (ROOT / 'games/jamboree/app/launcher.c').read_text())
        self.assertIn('#define GAME_FOLDER "Jamboree"', (ROOT / 'games/jamboree/runtime/game_version.h').read_text())

    def test_a_card_with_its_update_is_split_before_the_build(self):
        self.assertIn('jamboree', open_packages.ONE_TITLE)   # its merge takes one title per file

    def test_its_build_carries_the_scripts_it_borrows(self):
        self.assertEqual(repo.GAME_FOLDERS['jamboree'], ('jamboree', 'wonder', 'aocx'))

    def test_a_mac_case_with_its_boxed_cover(self):
        source = (ROOT / 'launcher/Sources/MNGBuilder/GameStrings.swift').read_text()
        self.assertNotIn('"jamboree"', re.search(r'static let onIPhone = \[([^\]]*)\]', source).group(1))
        self.assertIn('"jamboree": "A7HLA"', source)


if __name__ == '__main__':
    unittest.main()
