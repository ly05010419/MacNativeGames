"""Targeted checks for Breath of the Wild NS2 (GAME_BOTW2) ashot capture and existing input/UI guards."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parent.parent
TOTK_RT = REPO / 'games/totk/runtime'
SHARED_RT = REPO / 'shared/runtime'
NVN_DIR = REPO / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def preprocess(source: str, defines: list[str], includes: list[str] = ()) -> str:
    inc_flags = [flag for p in includes for flag in ('-I', str(p))]
    res = subprocess.run(
        ['xcrun', 'clang', '-E', '-P', '-x', 'c', '-', *inc_flags, *defines],
        input=source, text=True, capture_output=True, check=True,
    )
    return res.stdout


class TestBw2Ashot(unittest.TestCase):
    def test_bindings_diagram_includes_bindings_game_bw2_rune_label(self):
        link = TOTK_RT / 'bindings_diagram.h'
        self.assertTrue(link.is_symlink())
        self.assertEqual(link.resolve(), (SHARED_RT / 'bindings_diagram.h').resolve())

        diagram = (SHARED_RT / 'bindings_diagram.h').read_text()
        self.assertIn('#include "bindings_game.h"', diagram)

        # Verify the real bindings_game.h included by bindings_diagram.h for GAME_BOTW2.
        for defines, expected in (
            (['-DGAME_BOTW2=1'], '"Rune"'),
            (['-DGAME_BOTW=1'], '"Rune"'),
            ([], '"Ability"'),
        ):
            out = preprocess('#include "bindings_game.h"\n', defines, includes=[TOTK_RT])
            m = re.search(r'case KEYMAP_L:\s*return settings_text\([^;]+;', out)
            self.assertIsNotNone(m, f'missing KEYMAP_L case for {defines}')
            self.assertIn(expected, m.group(0))

    def test_gamepad_mouse_points_excludes_bw2(self):
        link = TOTK_RT / 'gamepad.m'
        self.assertTrue(link.is_symlink())
        self.assertEqual(link.resolve(), (SHARED_RT / 'gamepad.m').resolve())

        mouse_h = (SHARED_RT / 'gamepad_mouse.h').read_text()
        self.assertIn('gamepad_game_mouse_points()', mouse_h)

        # Extract and compile the real gamepad_game_mouse_points() from games/totk/runtime/gamepad_game.h.
        gp_game = (TOTK_RT / 'gamepad_game.h').read_text()
        m = re.search(r'static inline int gamepad_game_mouse_points\(void\) \{.*?^\}', gp_game, re.S | re.M)
        self.assertIsNotNone(m)
        probe = (
            '#include <stdint.h>\n'
            '__attribute__((unused)) static uint64_t runtime_keyboard_buttons(void) { return 1ull << 6; }\n'
            '__attribute__((unused)) static struct { uint64_t buttons; } gamepadState = { 1ull << 6 };\n'
            + m.group(0) + '\n'
            'int main(void) { return gamepad_game_mouse_points(); }\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            for tag, defines, expected_rc in (
                ('bw2', ['-DGAME_BOTW2=1'], 0),
                ('botw', ['-DGAME_BOTW=1'], 0),
                ('totk', [], 1),
            ):
                exe = Path(tmp) / f'probe-{tag}'
                subprocess.run(
                    ['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', *defines, '-o', str(exe)],
                    input=probe, text=True, check=True,
                )
                rc = subprocess.run([str(exe)]).returncode
                self.assertEqual(rc, expected_rc, f'unexpected return for {tag}')

    def test_ashot_enabled_for_bw2_across_input_and_nvn(self):
        input_c = (TOTK_RT / 'input.c').read_text()
        self.assertIn('#if defined(GAME_BOTW) || defined(GAME_BOTW2) || defined(GAME_SPLR)', input_c)

        nvn_obj = (NVN_DIR / 'nvn_obj.h').read_text()
        self.assertIn('#if defined(GAME_OOT) || defined(GAME_BOTW2) || defined(GAME_SPLR)', nvn_obj)

        nvn_mtl = (NVN_DIR / 'nvn_mtl.m').read_text()
        self.assertIn('#if defined(GAME_BOTW) || defined(GAME_BOTW2) || defined(GAME_OOT) || defined(GAME_SPLR)', nvn_mtl)
        self.assertRegex(nvn_mtl, r'static size_t ashot_width\(void\) \{[^\n]*dispatch_once\(&once,')

        # Verify preprocessor enables BOTW_ASHOT_POLL under GAME_BOTW2.
        probe = nvn_obj[nvn_obj.index('#if defined(GAME_OOT) || defined(GAME_BOTW2)'):]
        probe = probe[:probe.index('#endif') + len('#endif')] + '\nBOTW_ASHOT_POLL(t, 1)'
        self.assertIn('botw_ashot_poll((t), (1))', preprocess(probe, ['-DGAME_BOTW2=1']))


if __name__ == '__main__':
    unittest.main()
