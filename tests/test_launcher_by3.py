"""Bayonetta 3 in MNG Launcher (the third batch, 2026-12-01): built by games/by3/build.py as 1.2.0 from the base game and
its 1.2.0 update (required); add-ons are refused; it draws with its own fonts, so none is asked for; its one page is Saves
(BY3/profile): its app runs the game from the work folder (BY3WorkFolder), where its shader cache is too, so no Storage
page (it would offer to move that folder). The shared checks: tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase  # noqa: E402


class By3(PortCase, unittest.TestCase):
    GAME = 'by3'
    BASE, UPDATE = '01004A4010FEA000', '01004A4010FEA800'
    UPDATE_VERSION = 131072
    SUPPORTED = {0, 131072}
    DISPLAY, VERSION = '1.2.0', 'v120'
    READS_FONTS = False
    DATA, PAGES = 'BY3', ('saves',)
    SIGNED_IN = 'games/by3/Makefile'

    def test_its_app_runs_the_game_from_the_work_folder(self):
        launcher = (ROOT / 'games/by3/app/launcher.m').read_text()
        self.assertIn('BY3WorkFolder', launcher)
        self.assertIn('Library/Application Support/MacNativeGames/BY3', launcher)
        self.assertIn('setenv("TOTK_PROFILE_DIR"', launcher)


if __name__ == '__main__':
    unittest.main()
