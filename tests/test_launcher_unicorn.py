"""Unicorn Overlord in MNG Launcher (the third batch, 2026-12-01): built by games/unicorn/build.py as the Asian 1.05 from the
base game and its 1.05 update (required), with either of its two add-ons; it draws with its own fonts, so none is asked
for; it has no pages: its app runs the game from the work folder (UnicornWorkFolder), which holds its saves and shader
cache too. The shared checks: tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, repo  # noqa: E402


class Unicorn(PortCase, unittest.TestCase):
    GAME = 'unicorn'
    BASE, UPDATE = '010054B01AD92000', '010054B01AD92800'
    UPDATE_VERSION = 262144
    SUPPORTED = {0, 262144}
    DISPLAY, VERSION = '1.05', 'v262144'
    ADDONS = True
    READS_FONTS = False
    SIGNED_IN = 'games/unicorn/Makefile'

    def test_its_add_ons_are_its_own(self):
        import json
        expected = json.loads((ROOT / 'games/unicorn/assets/expected-v1.05.json').read_text())
        for entry in expected['aoc'].values():
            self.assertEqual(repo.game_of_title(entry['title_id']), 'unicorn')

    def test_its_app_runs_the_game_from_the_work_folder(self):
        launcher = (ROOT / 'games/unicorn/app/launcher.m').read_text()
        self.assertIn('UnicornWorkFolder', launcher)
        self.assertNotIn('Application Support/MacNativeGames', launcher)


if __name__ == '__main__':
    unittest.main()
