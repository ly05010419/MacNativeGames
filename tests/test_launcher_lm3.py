"""Luigi's Mansion 3 in MNG Launcher (the third batch, 2026-12-01): built by games/lm3/build.py as 1.2.0 from the base game
and its 1.2.0 update (required; told by main's SHA-256, not by a title version); add-ons are refused; it loads the system
shared fonts, so an NSP without them gets MNG Launcher's open-source ones; its pages are Storage and Saves (LM3/). Its
app's script sets TOTK_CONTROLS, but its runtime has no keyboard_map.h for the key test, so no Controls page. Its build
pins SPIRV-Cross and hactool in its Makefile, which the Launcher's offline store carries. The shared checks:
tests/launcher_port_cases.py."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, games  # noqa: E402


class Lm3(PortCase, unittest.TestCase):
    GAME = 'lm3'
    BASE, UPDATE = '0100DCA0064A6000', '0100DCA0064A6800'
    UPDATE_VERSION = 131072
    SUPPORTED = None
    DISPLAY, VERSION = '1.2.0', 'v120'
    DATA, PAGES = 'LM3', ('storage', 'saves')
    SIGNED_IN = 'games/lm3/Makefile'

    def test_its_app_script_and_no_controls_page(self):
        make = (ROOT / 'games/lm3/Makefile').read_text()
        for name in ('MacNativeGames/LM3', 'TOTK_PROFILE_DIR="$$D/profile"', 'TOTK_SHADER_CACHE="$$D/shader-cache"'):
            self.assertIn(name, make)
        self.assertFalse((ROOT / 'games/lm3/runtime/keyboard_map.h').exists())
        self.assertEqual(games.LM3.versions[0].manifest, '')   # no manifest: main's SHA-256 is pinned in its script

    def test_its_git_pins_are_in_the_offline_store(self):
        from tools.deps import offline_pack
        import re
        pins = set(offline_pack.git_pins())
        make = (ROOT / 'games/lm3/Makefile').read_text()
        for repo_name, var in (('SPIRV-Cross', 'SPIRV_CROSS_COMMIT'), ('hactool', 'HACTOOL_COMMIT')):
            url = re.search(rf'git clone -q (https://\S+/{repo_name}\.git)', make).group(1)
            commit = re.search(rf'^{var}\s*:?=\s*([0-9a-f]{{40}})', make, re.M).group(1)
            self.assertIn((url, commit), pins)


if __name__ == '__main__':
    unittest.main()
