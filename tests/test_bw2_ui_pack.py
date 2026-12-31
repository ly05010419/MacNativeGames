"""Breath of the Wild NS2 (bw2 / GAME_BOTW2) sharp UI texture pack verification:
- tools/ui_pack CLI --game bw2 registration, argument parsing, and games/botw2/assets/ui_pack_keys.tsv validity
- nvn_obj.h MNG_UI_PACK guard and GAME_FOLDER resolution under -DGAME_BOTW2=1 -DGAME_NS2=1
- ui_pack.h tp_kept() (dm_nvn_pin_has_serial) and default MNG_UI_PACK_HARVEST_FS fragment shader prefixes
- shader_list.tsv correspondence for the three GAME_BOTW2 UI harvest fragment shaders."""
import ast
import importlib.util
import json
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

from tools.ui_pack import keylist

ROOT = Path(__file__).resolve().parents[1]
NVN_DIR = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
UI_PACK_H = NVN_DIR / 'ui_pack.h'
NVN_OBJ_H = NVN_DIR / 'nvn_obj.h'
HLE_NVN_C = NVN_DIR / 'hle_nvn.c'
CLI_PY = ROOT / 'tools/ui_pack/cli.py'
BOTW_KEYS = ROOT / 'games/botw/assets/ui_pack_keys.tsv'
BW2_KEYS = ROOT / 'games/botw2/assets/ui_pack_keys.tsv'
BW2_SHADERS = ROOT / 'games/botw2/assets/shader_list.tsv'
RUNTIME_INC = ROOT / 'games/totk/runtime'

KEY_FORMAT = re.compile(r'^[0-9a-f]{16}-\d+x\d+-[0-9a-f]{2}$')
BW2_HARVEST_FS = ('35e9939f', '7f4774f3', 'f26e772b')


def _extract_games_dict():
    for node in ast.parse(CLI_PY.read_text()).body:
        if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id == 'GAMES' for t in node.targets):
            return ast.literal_eval(node.value)
    raise AssertionError('GAMES not found in tools/ui_pack/cli.py')


class Bw2KeyListAndCliTest(unittest.TestCase):
    def test_cli_registers_and_parses_bw2(self):
        games = _extract_games_dict()
        self.assertEqual(games.get('bw2'), 'games/botw2/assets/ui_pack_keys.tsv')
        self.assertTrue((ROOT / games['bw2']).is_file())
        self.assertIn('bw2', CLI_PY.read_text().splitlines()[0])

        # Exercise build_parser() directly even on stdlib-only Python (where tools.ui_pack.build's numpy dep is absent).
        # Load via an isolated module name so neither sys.modules['tools.ui_pack.cli'] nor the parent package
        # tools.ui_pack's attributes are ever polluted for subsequent tests in the same process.
        pkg = sys.modules['tools.ui_pack']
        had_cli = hasattr(pkg, 'cli')
        had_build = hasattr(pkg, 'build')
        fake_build = types.ModuleType('tools.ui_pack.build')
        fake_build.build = lambda *a, **kw: 0
        spec = importlib.util.spec_from_file_location('_bw2_test_ui_pack_cli', CLI_PY)
        self.assertIsNotNone(spec)
        cli = importlib.util.module_from_spec(spec)
        with mock.patch.dict(sys.modules, {'tools.ui_pack.build': fake_build}):
            spec.loader.exec_module(cli)
            self.assertEqual(cli.GAMES['bw2'], 'games/botw2/assets/ui_pack_keys.tsv')
            args = cli.build_parser().parse_args(
                ['build', '--game', 'bw2', '--harvest', '/tmp/h', '--out', '/tmp/o', '--screen-height', '1944']
            )
            self.assertEqual(args.command, 'build')
            self.assertEqual(args.game, 'bw2')
            self.assertEqual(args.screen_height, 1944)
        self.assertEqual(hasattr(pkg, 'cli'), had_cli)
        self.assertEqual(hasattr(pkg, 'build'), had_build)

    def test_bw2_keylist_format_and_aoc3_split(self):
        botw = keylist.read_keylist(BOTW_KEYS)
        bw2 = keylist.read_keylist(BW2_KEYS)
        self.assertEqual(bw2.reference_height, 1080)
        self.assertEqual(bw2.default_scale, 1.0)
        self.assertEqual(len(bw2.entries), 47)

        raw_keys = [
            line.split('\t')[0]
            for line in BW2_KEYS.read_text().splitlines()
            if line.strip() and not line.lstrip().startswith('#')
        ]
        self.assertEqual(raw_keys, sorted(raw_keys))
        self.assertEqual(len(raw_keys), len(set(raw_keys)))

        for key, entry in bw2.entries.items():
            self.assertRegex(key, KEY_FORMAT)
            self.assertEqual(entry.key, key)
            self.assertTrue(entry.scale is None or entry.scale > 0, key)
            self.assertTrue(entry.name, key)
            for opt in entry.options:
                self.assertTrue(opt in keylist.OPTIONS or keylist.LEVELS.match(opt), f'{key}: {opt}')
            self.assertGreater(keylist.draw_scale(entry, bw2, 1944), 0)

        # Base RomFS vs aoc/3 upgrade pack split: 21 unchanged base keys + 26 upgraded 2x/3x keys.
        unchanged = set(bw2.entries) & set(botw.entries)
        upgraded = set(bw2.entries) - set(botw.entries)
        self.assertEqual(len(unchanged), 21)
        self.assertEqual(len(upgraded), 26)
        for key in upgraded:
            # Every aoc/3 upgraded entry explicitly records its scaled draw_scale at 1080p.
            self.assertIsNotNone(bw2.entries[key].scale, key)
            self.assertIn('aoc/3', bw2.entries[key].name)


class Bw2RuntimeCompileAndConfigTest(unittest.TestCase):
    def test_mng_ui_pack_enabled_and_game_folder_for_bw2(self):
        cc = shutil.which('cc')
        if not cc:
            self.skipTest('no C compiler (cc) on this machine')
        obj_h = NVN_OBJ_H.read_text()
        guard = obj_h[obj_h.index('#ifndef MNG_UI_PACK'):obj_h.index('#if MNG_UI_PACK')]
        source = (
            f'{guard}\n#include "game_version.h"\n#include <stdio.h>\n'
            'int main(void) { printf("%d %s", MNG_UI_PACK, GAME_FOLDER); return 0; }\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp, 'g.c'), Path(tmp, 'g')
            src.write_text(source)
            for flags, expected in (
                (['-DGAME_BOTW2=1', '-DGAME_NS2=1'], '1 BotW2'),
                (['-DGAME_BOTW2=1', '-DGAME_NS2=1', '-DMNG_UI_PACK=0'], '0 BotW2'),
            ):
                with self.subTest(' '.join(flags)):
                    subprocess.run([cc, f'-I{RUNTIME_INC}', *flags, '-o', str(exe), str(src)], check=True, capture_output=True)
                    self.assertEqual(subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout, expected)

    def test_tp_kept_and_default_harvest_fs_for_bw2(self):
        cc = shutil.which('cc')
        if not cc:
            self.skipTest('no C compiler (cc) on this machine')
        text = UI_PACK_H.read_text()

        # Extract default harvest FS preprocessor block from tp_setup()
        fs_start = text.index('g_tp_harv_fs = getenv("MNG_UI_PACK_HARVEST_FS")')
        fs_branch = text[text.index('#ifdef GAME_BOTW', fs_start):text.index('#endif', fs_start) + len('#endif')]

        # Extract tp_kept() and tp_fs_ok() directly from ui_pack.h
        kept_start = text.index('static int tp_kept(uint64_t serial) {')
        kept_fn = text[kept_start:text.index('\n}\n', kept_start) + 3]
        fsok_start = text.index('static int tp_fs_ok(const char *key) {')
        fsok_fn = text[fsok_start:text.index('\n}\n', fsok_start) + 3]

        source = (
            '#include <stdint.h>\n#include <stdio.h>\n#include <string.h>\n'
            'static const char *g_tp_harv_fs;\n'
            'int dm_nvn_pin_has_serial(uint64_t serial) { return serial == 42; }\n'
            + kept_fn
            + fsok_fn
            + 'int main(void) {\n'
            + '  g_tp_harv_fs =\n' + fs_branch + '\n'
            + '  printf("%s|%d %d|%d %d %d %d", g_tp_harv_fs, tp_kept(42), tp_kept(99),\n'
            + '         tp_fs_ok("35e9939f5bf0ec38"), tp_fs_ok("7f4774f358954ab8"),\n'
            + '         tp_fs_ok("f26e772be2485e1f"), tp_fs_ok("0000000000000000"));\n'
            + '  return 0;\n}\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp, 'u.c'), Path(tmp, 'u')
            src.write_text(source)
            cases = (
                (['-DGAME_BOTW2=1', '-DGAME_NS2=1'], '35e9939f,7f4774f3,f26e772b|1 0|1 1 1 0'),
                (['-DGAME_BOTW=1'], '87d90016,e6a88e12,e1f8208d|1 0|0 0 0 0'),
                (['-DGAME_TOTK2=1', '-DGAME_NS2=1'], '*|0 0|1 1 1 1'),
            )
            for flags, expected in cases:
                with self.subTest(' '.join(flags)):
                    subprocess.run([cc, '-Wall', '-Wextra', '-Werror', *flags, '-o', str(exe), str(src)], check=True, capture_output=True)
                    self.assertEqual(subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout, expected)

        # Verify dm_nvn_pin_has_serial is defined in hle_nvn.c for linking.
        self.assertIn('int dm_nvn_pin_has_serial(uint64_t serial)', HLE_NVN_C.read_text())

    def test_bw2_harvest_fs_present_in_shader_list(self):
        expected_tex_counts = {'35e9939f': 1, '7f4774f3': 1, 'f26e772b': 3}
        v_found = {}
        r_counts = {p: 0 for p in BW2_HARVEST_FS}
        for line in BW2_SHADERS.read_text().splitlines():
            if line.startswith('V\t'):
                _, h, meta_s = line.split('\t', 2)
                pref = h[:8]
                if pref in expected_tex_counts:
                    meta = json.loads(meta_s)
                    v_found[pref] = meta
            elif line.startswith('R\t'):
                parts = line.split('\t')[1].split(':')
                if len(parts) >= 2 and parts[1][:8] in r_counts:
                    r_counts[parts[1][:8]] += 1
        for pref, tex_n in expected_tex_counts.items():
            with self.subTest(pref):
                self.assertIn(pref, v_found, f'{pref} missing from games/botw2/assets/shader_list.tsv')
                self.assertIn('0', v_found[pref]['fout'])
                self.assertEqual(len(v_found[pref]['tex']), tex_n)
                self.assertGreater(r_counts[pref], 0)


if __name__ == '__main__':
    unittest.main()
