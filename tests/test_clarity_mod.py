"""The 画面清晰度 mod (tools/builder/clarity_mod.py; user 2026-12-05: "...Clarity-Patcher 添加这个支持 用新tab 在设置里").
Synthetic packs only (SARC of BYML v7 dictionaries, zstd with a dictionary trained here): no game file in the repository."""
from pathlib import Path
import json
import struct
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

try:
    import compression.zstd as zstd
except ImportError:                       # tests run on Python 3.14 (test_tests_environment); guard anyway
    zstd = None

from tools.builder import clarity_mod, mod_library, mod_tools  # noqa: E402


# --- a small BYML v7 / SARC writer (tests only) ------------------------------------------------------------------------

def _table(strings):
    body = b''.join(s.encode() + b'\0' for s in strings)
    head = 4 + 4 * (len(strings) + 1)
    offs, at = [], head
    for s in strings:
        offs.append(at)
        at += len(s.encode()) + 1
    offs.append(at)
    out = struct.pack('<I', 0xC2 | len(strings) << 8) + struct.pack(f'<{len(offs)}I', *offs) + body
    return out + b'\0' * (-len(out) % 4)


def byml(tree):
    """A BYML v7 of a dictionary whose values are floats, strings or dictionaries of floats."""
    keys = sorted({k for k in tree} | {k for v in tree.values() if isinstance(v, dict) for k in v})
    strings = sorted({v for v in tree.values() if isinstance(v, str)})
    key_table, string_table = _table(keys), _table(strings) if strings else b''
    keys_at = 16
    strings_at = keys_at + len(key_table) if strings else 0
    nodes_at = keys_at + len(key_table) + len(string_table)
    subs, sub_at = {}, None

    def node(d, values):
        out = struct.pack('<I', 0xC1 | len(d) << 8)
        for k in sorted(d):
            kind, word = values(k, d[k])
            out += struct.pack('<I', keys.index(k) | kind << 24) + word
        return out

    root_size = 4 + 8 * len(tree)
    sub_at = nodes_at + root_size
    blobs = b''
    for k in sorted(tree):
        if isinstance(tree[k], dict):
            subs[k] = sub_at + len(blobs)
            blobs += node(tree[k], lambda _k, v: (0xD2, struct.pack('<f', v)))

    def root_value(k, v):
        if isinstance(v, dict):
            return 0xC1, struct.pack('<I', subs[k])
        if isinstance(v, str):
            return 0xA0, struct.pack('<I', strings.index(v))
        return 0xD2, struct.pack('<f', v)

    root = node(tree, root_value)
    head = b'YB' + struct.pack('<HIII', 7, keys_at, strings_at, nodes_at)
    return head + key_table + string_table + root + blobs


def sarc(files):
    names = sorted(files)
    sfnt, name_off = b'', []
    for n in names:
        name_off.append(len(sfnt) // 4)
        sfnt += n.encode() + b'\0'
        sfnt += b'\0' * (-len(sfnt) % 4)
    data, ranges = b'', []
    for n in names:
        data += b'\0' * (-len(data) % 8)
        ranges.append((len(data), len(data) + len(files[n])))
        data += files[n]
    sfat = b'SFAT' + struct.pack('<HHI', 12, len(names), 0x65)
    for i, n in enumerate(names):
        sfat += struct.pack('<4I', 0, 0x01000000 | name_off[i], *ranges[i])
    head_len = 0x14
    body = sfat + b'SFNT' + struct.pack('<HH', 8, 0) + sfnt
    start = head_len + len(body)
    start += -start % 8
    total = start + len(data)
    head = b'SARC' + struct.pack('<HHIIHH', head_len, 0xFEFF, total, start, 0x100, 0)
    return head + body + b'\0' * (start - head_len - len(body)) + data


ENV_PREFIX = 'WorldMgr/ResEnvPalette/'


def env_pack():
    return sarc({
        ENV_PREFIX + 'Base.game__wm__ResEnvPalette.bgyml': byml({
            'FogStart': 200.0, 'FogEnd': 1000.0, 'YFogColor': {'R': 0.5, 'A': 0.9}, 'VolumeMaskIntensity': 1.5,
            'BloomIntensity': 0.8, 'Exposure': 1.25}),
        ENV_PREFIX + 'Child.game__wm__ResEnvPalette.bgyml': byml({   # FogEnd only: the parent's FogStart is in force
            '$parent': 'Work/' + ENV_PREFIX + 'Base.game__wm__ResEnvPalette.gyml', 'FogEnd': 300.0}),
        ENV_PREFIX + 'Zero.game__wm__ResEnvPalette.bgyml': byml({'FogStart': 0.0, 'FogEnd': 2.0, 'YFogColor': {'A': 3.0}}),
        ENV_PREFIX + 'StartOnly.game__wm__ResEnvPalette.bgyml': byml({'FogStart': 50.0}),
        ENV_PREFIX + 'Plain.game__wm__ResEnvPalette.bgyml': byml({'AmbientScale': 1.0}),
    })


def cave_pack():
    return sarc({'WorldMgr/CavePalette/A.game__wm__CavePalette.bgyml': byml({
        'FogStart': 40.0, 'FogEnd': 100.0, 'CalcVolumeMaskIntencity': 2.0, 'BloomIntencity': 1.0, 'FogRatio': 0.5})})


def values(pack):
    out = {}
    for name, (lo, _) in clarity_mod.sarc_members(pack).items():
        floats, _ = clarity_mod.Byml(pack, lo).fields()
        out[name.split('/')[-1].split('.')[0]] = {p: struct.unpack_from('<f', pack, at)[0] for p, at in floats.items()}
    return out


class Patch(unittest.TestCase):
    def test_surface_preset_multiplies_only_its_fields_in_place(self):
        before = env_pack()
        after, report = clarity_mod.patch_pack(before, clarity_mod.PRESETS['balanced'], cave=False)
        self.assertEqual(len(after), len(before))
        v = values(bytes(after))['Base']
        self.assertAlmostEqual(v['FogStart'], 360.0, places=3)
        self.assertAlmostEqual(v['FogEnd'], 3000.0, places=3)
        self.assertAlmostEqual(v['YFogColor/A'], 0.36, places=5)
        self.assertAlmostEqual(v['YFogColor/R'], 0.5, places=6)        # colour untouched
        self.assertAlmostEqual(v['VolumeMaskIntensity'], 0.75, places=6)
        self.assertAlmostEqual(v['BloomIntensity'], 0.4, places=6)
        self.assertAlmostEqual(v['Exposure'], 1.25, places=6)            # not a clarity field
        # every changed byte lies in a float the preset names
        offsets = set()
        for name, (lo, _) in clarity_mod.sarc_members(before).items():
            floats, _ = clarity_mod.Byml(before, lo).fields()
            offsets |= {at + i for p, at in floats.items() if p in clarity_mod._scales(clarity_mod.PRESETS['balanced'], False)
                        for i in range(4)}
        self.assertTrue(all(i in offsets for i in range(len(before)) if before[i] != after[i]))
        self.assertEqual(report['palettes'], 5)

    def test_fog_end_keeps_ten_beyond_the_start_in_force(self):
        after, _ = clarity_mod.patch_pack(env_pack(), clarity_mod.PRESETS['subtle'], cave=False)
        v = values(bytes(after))
        # Child: 300 x 1.8 = 540, but the parent's FogStart 200 x 1.3 = 260 -> 540 stays; with crystal 300 x 5 = 1500
        self.assertAlmostEqual(v['Child']['FogEnd'], 540.0, places=3)
        after, _ = clarity_mod.patch_pack(env_pack(), clarity_mod.PRESETS['crystal'], cave=False)
        v = values(bytes(after))
        self.assertAlmostEqual(v['Zero']['FogStart'], 0.0)                 # a start of 0 stays 0
        self.assertAlmostEqual(v['Zero']['FogEnd'], 10.0)                  # 2 x 5 = 10, at least 0 + 10
        self.assertAlmostEqual(v['Zero']['YFogColor/A'], 0.45, places=5)   # 3.0 x 0.15
        child = {'FogStart': 0.0, 'FogEnd': 1.0}
        pack = sarc({'P.bgyml': byml({'FogStart': 100.0, 'FogEnd': 120.0}),
                     'C.bgyml': byml({'$parent': 'Work/P.gyml', 'FogEnd': 1.0}), 'Z.bgyml': byml(child)})
        v = values(bytes(clarity_mod.patch_pack(pack, clarity_mod.PRESETS['subtle'], cave=False)[0]))
        self.assertAlmostEqual(v['C']['FogEnd'], 140.0, places=3)          # parent start 100 x 1.3 + 10

    def test_sky_alpha_is_clamped(self):
        pack = sarc({'A.bgyml': byml({'YFogColor': {'A': 5.0}})})
        heavy = clarity_mod.Preset(1, 1, 4.0, 1, 1, 1, 1, 1)
        self.assertEqual(values(bytes(clarity_mod.patch_pack(pack, heavy, cave=False)[0]))['A']['YFogColor/A'], 1.0)

    def test_no_field_is_added(self):
        before = env_pack()
        after, report = clarity_mod.patch_pack(before, clarity_mod.PRESETS['crystal'], cave=False)
        v = values(bytes(after))
        self.assertEqual(set(v['StartOnly']), {'FogStart'})
        self.assertEqual(set(v['Plain']), {'AmbientScale'})
        self.assertEqual(report['inherited'], 1)

    def test_caves_keep_their_start_and_use_their_own_spelling(self):
        after, _ = clarity_mod.patch_pack(cave_pack(), clarity_mod.PRESETS['balanced'], cave=True)
        v = values(bytes(after))['A']
        self.assertAlmostEqual(v['FogStart'], 40.0)
        self.assertAlmostEqual(v['FogEnd'], 220.0, places=3)
        self.assertAlmostEqual(v['CalcVolumeMaskIntencity'], 1.0)
        self.assertAlmostEqual(v['BloomIntencity'], 0.55, places=6)
        self.assertAlmostEqual(v['FogRatio'], 0.5)

    def test_presets_are_the_readme_tables(self):
        p = clarity_mod.PRESETS
        self.assertEqual((p['subtle'].end, p['subtle'].start, p['subtle'].sky, p['subtle'].volume, p['subtle'].bloom),
                         (1.8, 1.3, 0.70, 0.75, 0.75))
        self.assertEqual((p['balanced'].cave_end, p['balanced'].cave_volume, p['balanced'].cave_bloom), (2.2, 0.50, 0.55))
        self.assertEqual((p['crystal'].end, p['crystal'].start, p['crystal'].sky, p['crystal'].bloom), (5.0, 2.5, 0.15, 0.35))

    def test_a_missing_parent_is_refused(self):
        pack = sarc({'C.bgyml': byml({'$parent': 'Work/Nope.gyml', 'FogEnd': 1.0})})
        with self.assertRaises(clarity_mod.ClarityError):
            clarity_mod.patch_pack(pack, clarity_mod.PRESETS['subtle'], cave=False)

    def test_not_a_sarc_is_refused(self):
        with self.assertRaises(clarity_mod.ClarityError):
            clarity_mod.patch_pack(b'Yaz0' + b'\0' * 60, clarity_mod.PRESETS['subtle'], cave=False)


def fake_app(folder, packs):
    """An app with a RomFS index and image holding the given files, and a dictionary pack."""
    romfs = Path(folder) / 'Contents/Resources/totk/extracted/v143/romfs'
    romfs.mkdir(parents=True)
    samples = [byml({'FogEnd': float(i), 'FogStart': float(i) / 3, 'Exposure': 1.0 + i}) * 4 for i in range(200)]
    trained = zstd.train_dict(samples, 4096)
    dict_pack = zstd.compress(sarc({'zs.zsdic': trained.dict_content}))
    dictionary = zstd.ZstdDict(trained.dict_content)
    files = {clarity_mod.DICTS: dict_pack}
    files.update({p: zstd.compress(d, zstd_dict=dictionary) for p, d in packs.items()})
    image, entries, names = b'', [], b''
    for path, data in files.items():
        entries.append((len(image), len(data), len(names), len(path) + 1))
        image += data
        names += path.encode() + b'\0'
    index = b'TOTKRFS1' + struct.pack('<QQ', len(entries), 24 + 24 * len(entries))
    for e in entries:
        index += struct.pack('<QQII', *e)
    (romfs / 'runtime-index.bin').write_bytes(index + names)
    (romfs / 'romfs.bin').write_bytes(image)
    return Path(folder), dictionary


@unittest.skipIf(zstd is None, 'compression.zstd needs Python 3.14')
class Build(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.app, self.dictionary = fake_app(Path(self.tmp.name) / 'Game.app',
                                             {clarity_mod.ENV: env_pack(), clarity_mod.CAVE: cave_pack()})
        self.library = mod_library.Library(Path(self.tmp.name) / 'lib/v143', Path(self.tmp.name) / 'load',
                                           mod_library.open_library(Path(self.tmp.name), 'v143', Path(self.tmp.name) / 'load').state)

    def tearDown(self):
        self.tmp.cleanup()

    def test_build_repacks_with_the_same_dictionary(self):
        work, report = clarity_mod.build(ROOT, self.app, 'v143', self.library, 'balanced', caves=True)
        for path in (clarity_mod.ENV, clarity_mod.CAVE):
            made = (work / 'romfs' / path).read_bytes()
            self.assertEqual(made, (work / 'source/romfs' / path).read_bytes())
            self.assertEqual(zstd.get_frame_info(made).dictionary_id, self.dictionary.dict_id)
            data = zstd.decompress(made, zstd_dict=self.dictionary)
            self.assertEqual(len(data), len(env_pack() if path == clarity_mod.ENV else cave_pack()))
        self.assertAlmostEqual(values(zstd.decompress((work / 'romfs' / clarity_mod.ENV).read_bytes(),
                                                      zstd_dict=self.dictionary))['Base']['FogEnd'], 3000.0, places=3)
        self.assertEqual(report[clarity_mod.CAVE]['palettes'], 1)

    def test_without_caves_only_the_surface_pack(self):
        work, report = clarity_mod.build(ROOT, self.app, 'v143', self.library, 'subtle', caves=False)
        self.assertFalse((work / 'romfs' / clarity_mod.CAVE).exists())
        self.assertEqual(list(report), [clarity_mod.ENV])

    def test_unknown_preset_is_refused(self):
        with self.assertRaises(clarity_mod.ClarityError):
            clarity_mod.build(ROOT, self.app, 'v143', self.library, 'max', caves=True)

    def test_install_enables_it_before_the_icons_and_remove_takes_it_out(self):
        valid = mod_tools.Validation(True, '', 2, 0, (), (), 'none', (), (), mod_tools.RULES)
        state = self.library.state
        state['order'] += ['player-mod', mod_library.ICONS]
        state['enabled'] += ['player-mod', mod_library.ICONS]
        with mock.patch.object(mod_tools, 'validate', return_value=valid):
            work, _ = clarity_mod.build(ROOT, self.app, 'v143', self.library, 'crystal', caves=False)
            clarity_mod.install(ROOT, self.app, 'v143', self.library, work, 'crystal', False)
            self.assertEqual(state['order'], ['player-mod', clarity_mod.CLARITY, mod_library.ICONS])
            self.assertEqual(state['enabled'], ['player-mod', clarity_mod.CLARITY, mod_library.ICONS])
            self.assertEqual(clarity_mod.current(self.library), {'preset': 'crystal', 'caves': False})
            saved = json.loads((self.library.root / mod_library.STATE).read_text())
            self.assertEqual(saved['clarity'], {'preset': 'crystal', 'caves': False})
            work, _ = clarity_mod.build(ROOT, self.app, 'v143', self.library, 'subtle', caves=True)   # replaced in place
            clarity_mod.install(ROOT, self.app, 'v143', self.library, work, 'subtle', True)
            self.assertEqual(state['order'].count(clarity_mod.CLARITY), 1)
            self.assertTrue((self.library.path(clarity_mod.CLARITY) / 'romfs' / clarity_mod.CAVE).is_file())
        clarity_mod.remove(self.library)
        self.assertNotIn(clarity_mod.CLARITY, state['order'])
        self.assertFalse(self.library.path(clarity_mod.CLARITY).exists())
        self.assertIsNone(clarity_mod.current(self.library))

    def test_the_reserved_id_is_never_a_players_mod(self):
        self.assertNotEqual(mod_library._new_id(self.library, 'builder clarity'), clarity_mod.CLARITY)


class Job(unittest.TestCase):
    def test_the_mods_page_job_has_the_actions(self):
        from tools.builder_jobs import tab_mods
        self.assertIn('clarity', tab_mods.ACTIONS)
        self.assertIn('clarity_state', tab_mods.ACTIONS)

    def test_a_bad_preset_is_refused_before_the_lock(self):
        from tools.builder_jobs import tab_mods
        from tools.builder_jobs.tabs import TabError
        with self.assertRaises(TabError):
            tab_mods.clarity(None, 'ultra')

    def test_no_code_of_the_agpl_project(self):
        src = (ROOT / 'tools/builder/clarity_mod.py').read_text()
        self.assertNotIn('clarity_patcher', src)       # its module name: nothing imported or copied from it
        self.assertIn('none of its code', src)


class NintendoSwitch2Edition(unittest.TestCase):
    """The page on the NS2 Edition (2026-12-12): its Pack/ZsDic, EnvPalette and CavePalette .pack.zs are 1.4.3's byte for
    byte (the same sizes and SHA-256 read from both apps), the mod made from the Edition's app validated against it, and
    the run c1-clarity showed the change in game."""
    def test_the_controller_takes_tk2_and_no_other_game(self):
        from tools.builder import controller_mods, games
        self.assertEqual(controller_mods.CLARITY_GAMES, ('totk', 'tk2'))
        with tempfile.TemporaryDirectory() as data:
            with mock.patch.object(controller_mods.game_state, 'app_version', return_value='tk2'), \
                 mock.patch.object(controller_mods.game_state, 'game_running', return_value=True):
                self.assertEqual(controller_mods.clarity(ROOT, games.TK2, Path(data) / 'Game.app', data, 'balanced', True).reason,
                                 'running')   # past the support check: stops only because the game runs
            with mock.patch.object(controller_mods.game_state, 'app_version', return_value='v143'):
                self.assertEqual(controller_mods.clarity(ROOT, games.TK2, Path(data) / 'Game.app', data, 'balanced', True).reason,
                                 'not_supported')   # a Switch 1 app is not the Edition
            with mock.patch.object(controller_mods.game_state, 'app_version', return_value='botw190'):
                self.assertEqual(controller_mods.clarity(ROOT, games.BOTW, Path(data) / 'Game.app', data, 'balanced', True).reason,
                                 'not_supported')

    def test_the_panel_reads_the_editions_library(self):
        text = (ROOT / 'games/totk/runtime/settings_clarity.h').read_text()
        self.assertIn('#define CLARITY_LIBRARY @"mod-library/tk2/library.json"', text)
        self.assertIn('stringByAppendingPathComponent:CLARITY_LIBRARY]', text)
        self.assertNotIn('Component:@"mod-library/v143/library.json"', text)

    def test_the_page_is_built_into_the_edition(self):
        """Each #define SETTINGS_HAS_CLARITY 1 in settings_game.h with the #if blocks around it: the Edition's stands
        outside GAME_TOTK (which a GAME_NS2 build leaves unset), 1.4.3's stays as it was."""
        stack, found = [], []
        for line in (ROOT / 'games/totk/runtime/settings_game.h').read_text().splitlines():
            word = line.strip()
            if word.startswith(('#if ', '#ifdef ', '#ifndef ')):
                stack.append(word)
            elif word.startswith(('#elif ', '#else')) and stack:
                stack[-1] = word
            elif word.startswith('#endif') and stack:
                stack.pop()
            elif word.startswith('#define SETTINGS_HAS_CLARITY 1'):
                found.append(tuple(stack))
        part = '#if SETTINGS_GAME_PART == 1'
        self.assertIn((part, '#if defined(GAME_TOTK2) && !TARGET_OS_IPHONE'), found)
        self.assertIn((part, '#if defined(GAME_TOTK)', '#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE'), found)
        self.assertEqual(len(found), 2, found)


if __name__ == '__main__':
    unittest.main()
