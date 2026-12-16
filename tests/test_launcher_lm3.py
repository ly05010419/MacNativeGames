"""Luigi's Mansion 3 in MNG Launcher (the third batch, 2026-12-01): built by games/lm3/build.py as 1.2.0 or 1.4.0 (PR #2353)
from the base game and that update (required; the version told by main's SHA-256, not by a title version); add-ons are
refused; it loads the system shared fonts, so an NSP without them gets MNG Launcher's open-source ones; its pages are
Controls, Storage and Saves (LM3/): since PR #2353 its runtime has keyboard_map.h (the settings panel's key bindings),
whose default table is Echoes of Wisdom's. Its build pins SPIRV-Cross and hactool in its Makefile, which the Launcher's
offline store carries. The shared checks: tests/launcher_port_cases.py."""
import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from launcher_port_cases import ROOT, PortCase, games, load_build  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)


class Lm3(PortCase, unittest.TestCase):
    GAME = 'lm3'
    BASE, UPDATE = '0100DCA0064A6000', '0100DCA0064A6800'
    UPDATE_VERSION = 131072
    SUPPORTED = None
    DISPLAY, VERSION = '1.2.0', 'v120'
    DATA, PAGES = 'LM3', ('controls', 'storage', 'saves')
    SIGNED_IN = 'games/lm3/Makefile'

    def test_its_app_script_and_controls_page(self):
        make = game_text((ROOT / 'games/lm3/Makefile'))
        for name in ('MacNativeGames/LM3', 'TOTK_PROFILE_DIR="$$D/profile"', 'TOTK_SHADER_CACHE="$$D/shader-cache"',
                     'TOTK_CONTROLS="$$D/controls.txt"', 'extracted/$(VER)/romfs', 'rewritten/$(VER)'):
            self.assertIn(name, make)
        self.assertNotIn('v120', make.split('LM3_VERSION ?=')[1])   # every folder follows the version
        self.assertEqual([v.manifest for v in games.LM3.versions], ['', ''])   # main's SHA-256s are pinned in its script
        from tools.builder import keyboard_layout as kb
        from tools.builder_jobs import tab_controls
        header = ROOT / 'games/lm3/runtime/keyboard_map.h'
        self.assertEqual(tab_controls.KEYMAP['lm3'], 'games/lm3/runtime/keyboard_map.h')
        text = game_text(header)
        default = text[text.index('static inline void keymap_default'):text.index('#undef KEYMAP_SET')]
        eow = game_text((ROOT / 'games/eow/runtime/keyboard_map.h'))
        self.assertEqual(default, eow[eow.index('static inline void keymap_default'):eow.index('#undef KEYMAP_SET')])
        self.assertIs(kb.defaults_for('lm3'), kb.defaults_for('eow'))

    def test_the_version_is_told_by_main(self):
        build = load_build('lm3')
        runtime = game_text((ROOT / 'games/lm3/scripts/prepare_runtime.py'))
        self.assertEqual(set(build.MAINS), {'1.2.0', '1.4.0'})
        for shown, digest in build.MAINS.items():
            self.assertIn(f"'{shown}': '{digest}'", runtime)
            self.assertEqual(build.version_folder(shown), 'v' + shown.replace('.', ''))
        with tempfile.TemporaryDirectory() as tmp:
            main = Path(tmp) / 'main'
            main.write_bytes(b'not a main')
            self.assertIsNone(build.version_of_main(main))
            with mock.patch.object(build, 'sha256', return_value=build.MAINS['1.4.0']):
                self.assertEqual(build.version_of_main(main), '1.4.0')
        from update_runtime import FULL_BUILD_VERSIONS
        self.assertEqual(FULL_BUILD_VERSIONS['lm3'], {'1.2.0': 'v120', '1.4.0': 'v140'})

    def test_its_git_pins_are_in_the_offline_store(self):
        from tools.deps import offline_pack
        import re
        pins = set(offline_pack.git_pins())
        make = game_text((ROOT / 'games/lm3/Makefile'))
        for repo_name, var in (('SPIRV-Cross', 'SPIRV_CROSS_COMMIT'), ('hactool', 'HACTOOL_COMMIT')):
            url = re.search(rf'git clone -q (https://\S+/{repo_name}\.git)', make).group(1)
            commit = re.search(rf'^{var}\s*:?=\s*([0-9a-f]{{40}})', make, re.M).group(1)
            self.assertIn((url, commit), pins)


if __name__ == '__main__':
    unittest.main()
