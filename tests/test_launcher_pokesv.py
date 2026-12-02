"""Pokémon Violet in MNG Launcher (the third batch, 2026-12-01): built by games/pokesv/build.py as 4.0.0 from the base game
and its 4.0.0 update (required); add-ons are refused; it loads the system shared fonts, so an NSP without them gets MNG
Launcher's open-source ones; its pages are Storage and Saves (PSV/, read through PSV_PROFILE_DIR and PSV_SHADER_CACHE).
The shared checks: tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, games  # noqa: E402


class Pokesv(PortCase, unittest.TestCase):
    GAME = 'pokesv'
    BASE, UPDATE = '01008F6008C5E000', '01008F6008C5E800'
    UPDATE_VERSION = 786432
    SUPPORTED = {0, 786432}
    DISPLAY, VERSION = '4.0.0', 'v400'
    DATA, PAGES = 'PSV', ('storage', 'saves')
    PROFILE_ENV, SHADER_ENV = 'PSV_PROFILE_DIR', ('PSV_SHADER_CACHE',)
    SIGNED_IN = 'games/pokesv/Makefile'

    def test_its_launcher_keeps_its_data_in_psv(self):
        launcher = (ROOT / 'games/pokesv/app/launcher.m').read_text()
        for name in ('Library/Application Support/MacNativeGames/PSV', 'PSV_PROFILE_DIR', 'PSV_SHADER_CACHE'):
            self.assertIn(name, launcher)
        self.assertFalse((ROOT / 'games/pokesv/runtime/keyboard_map.h').exists())   # why no Controls page
        self.assertEqual(games.POKESV.versions[0].manifest, 'expected-v4.0.0.json')


if __name__ == '__main__':
    unittest.main()
