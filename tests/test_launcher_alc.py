"""Astral Chain in MNG Launcher (the third batch, 2026-12-01): built by games/alc/build.py as 1.0.1 from a card image holding
the update, or the base game with its 1.0.1 update (a base NSP alone is refused); it has no add-ons; it loads the system
shared fonts, so an NSP without them gets MNG Launcher's open-source ones; its pages are Storage and Saves (ALC/). Its
runtime has a keyboard_map.h, but its launcher sets no TOTK_CONTROLS, so no Controls page. The shared checks:
tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase  # noqa: E402


class Alc(PortCase, unittest.TestCase):
    GAME = 'alc'
    BASE, UPDATE = '01007300020FA000', '01007300020FA800'
    UPDATE_VERSION = 65536
    SUPPORTED = {0, 65536}
    DISPLAY, VERSION = '1.0.1', 'v101'
    CARD_HOLDS_UPDATE = True
    DATA, PAGES = 'ALC', ('storage', 'saves')
    SIGNED_IN = 'games/alc/Makefile'

    def test_no_controls_page_without_the_launcher_s_controls_file(self):
        self.assertTrue((ROOT / 'games/alc/runtime/keyboard_map.h').is_file())
        launcher = (ROOT / 'games/alc/app/launcher.m').read_text()
        self.assertNotIn('TOTK_CONTROLS', launcher)
        for name in ('TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE'):
            self.assertIn(name, launcher)
        self.assertIn('#define GAME_FOLDER "ALC"', (ROOT / 'games/alc/runtime/game_version.h').read_text())


if __name__ == '__main__':
    unittest.main()
