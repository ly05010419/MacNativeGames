"""Breath of the Wild's two lists that are cut into numbered files, the flags and what a save file holds: a mod's are merged
with the game's entry by entry (tools/builder/botw_lists.py), because the game reads the first 32 files of each archive and
leaves the rest out without a word. Merged file by file, a mod whose manager had cut the lists at other places left 36 flag
files, and the game stopped at every start (website crash reports 1448-1482, 2026-12-23).

Made-up flags, ten to a file instead of the game's 4096, in archives named as the game's own (27 files) and as BCML writes
them. Nothing from the game."""
from pathlib import Path
import unittest
from unittest.mock import patch
import zlib

from test_builder_mod_bcml import PackageBase, sarc, table
from tools.builder import botw_byml as B, botw_formats as F, botw_lists, mod_applied, mod_botw, mod_library
from tools.builder.games import BOTW

REPO = Path(__file__).resolve().parents[1]
CUT = 10
SINGLE = ('f32_data', 'string64_data', 'string256_data', 'vector2f_data', 'vector3f_data', 'vector4f_data',
          'bool_array_data', 's32_array_data', 'f32_array_data', 'string64_array_data', 'string256_array_data',
          'vector2f_array_data', 'vector3f_array_data')
HEAD = {'IsCommon': False, 'IsCommonAtSameAccount': False, 'IsSaveSecureCode': True}


def crc(name):
    h = zlib.crc32(name.encode())
    return h - 2**32 * (h >= 2**31)


def flag(name, init=0):
    return {'DataName': name, 'HashValue': crc(name), 'InitValue': init, 'IsSave': True}


def flags(prefix, n):
    return [flag(f'{prefix}_{i:03}') for i in range(n)]


def cut(name, kind, entries):
    return {f'/{name}_{i // CUT}.bgdata': B.byml_write({kind: entries[i:i + CUT]}) for i in range(0, len(entries), CUT)}


GAME = {'bool_data': flags('Bool', 23) + flags('MainField', 79), 's32_data': flags('Count', 9) + flags('Revived', 2),
        'string_data': flags('Name', 6), **{kind: flags(kind, 2) for kind in SINGLE}}
GAME_FLAGS = {**cut('bool_data', 'bool_data', GAME['bool_data'][:23]),
              **cut('revival_bool_data', 'bool_data', GAME['bool_data'][23:]),
              **cut('s32_data', 's32_data', GAME['s32_data'][:9]), **cut('revival_s32_data', 's32_data', GAME['s32_data'][9:]),
              **cut('string32_data', 'string_data', GAME['string_data']),
              **{name: data for kind in SINGLE for name, data in cut(kind, kind, GAME[kind]).items()}}


def manager_flags(kinds):
    """The flag archive as BCML writes it: one list a kind, sorted by name, cut again."""
    return sarc({name: data for kind, entries in kinds.items()
                 for name, data in cut(kind, kind, sorted(entries, key=lambda e: e['DataName'])).items()}, True)


def saves(names, files=4, others=('caption.sav', 'option.sav')):
    """A save list: game_data.sav's entries sorted by hash in this many files, then the other save files' own."""
    rows = sorted(({'HashValue': crc(n), 'DataName': n} for n in names), key=lambda e: e['HashValue'])
    size = -(-len(rows) // files)
    trees = [{'file_list': [{**HEAD, 'file_name': 'game_data.sav'}, rows[i:i + size]], 'save_info': [{'revision': 1}]}
             for i in range(0, len(rows), size)]
    trees += [{'file_list': [{**HEAD, 'file_name': other}, [{'HashValue': k, 'DataName': f'{other}{k}'} for k in (9, 2)]],
               'save_info': [{'revision': 1}]} for other in others]
    return sarc({f'/saveformat_{i}.bgsvdata': B.byml_write(tree) for i, tree in enumerate(trees)}, True)


SAVED = [e['DataName'] for kind in ('bool_data', 's32_data', 'string_data', 'string64_data') for e in GAME[kind]]


def bootup(flag_archive, save_archive):
    return sarc({'GameData/gamedata.ssarc': flag_archive, 'GameData/savedataformat.ssarc': save_archive,
                 'Event/EventInfo.product.sbyml': b'events'})


FILES = {'Pack/Bootup.pack': bootup(sarc(GAME_FLAGS, True), saves(SAVED)),
         mod_botw.RSTB_PATH: table({'GameData/gamedata.sarc': 500, 'Pack/Bootup.pack': 900})}


def as_the_game_reads(pack):
    """({kind: [flag names]}, {save file: [entry names]}) of a Bootup.pack as the game reads it: the first 32 files of each
    archive, in the archive's order (1.9.0 main+0x112bf40, main+0x115acf4)."""
    archive = F.sarc_read(pack).files
    kinds, held = {}, {}
    for data in list(F.sarc_read(F.yaz0_decompress(archive['GameData/gamedata.ssarc'])).files.values())[:32]:
        for kind, entries in B.byml_read(data).items():
            kinds.setdefault(kind, []).extend(e['DataName'] for e in entries)
    for data in list(F.sarc_read(F.yaz0_decompress(archive['GameData/savedataformat.ssarc'])).files.values())[:32]:
        head, entries = B.byml_read(data)['file_list'][:2]
        held.setdefault(head['file_name'], []).extend(e['DataName'] for e in entries)
    return kinds, held


class Lists(PackageBase):
    FILES = FILES

    def setUp(self):
        super().setUp()
        for name in ('FLAGS_A_FILE', 'SAVES_A_FILE'):
            smaller = patch.object(botw_lists, name, CUT)
            smaller.start()
            self.addCleanup(smaller.stop)

    def plain(self, name, pack):
        source = self.tmp / name
        (source / 'romfs/Pack').mkdir(parents=True)
        (source / 'romfs/Pack/Bootup.pack').write_bytes(pack)
        [mod_id] = self.add(source)
        self.assertEqual(self.library.state['notes'][mod_id], ['botw_imported'])
        return mod_id

    def merged(self, mod_id):
        return (self.romfs(mod_id) / 'Pack/Bootup.pack').read_bytes()

    def assertPlayable(self, pack, added, saved):
        """Every flag of the game and of the mod once, and every entry of the save list one of the flags."""
        kinds, held = as_the_game_reads(pack)
        self.assertEqual({k: sorted(v) for k, v in kinds.items()},
                         {k: sorted({e['DataName'] for e in v} | set(added.get(k, ()))) for k, v in GAME.items()})
        every = {name for names in kinds.values() for name in names}
        self.assertEqual([n for n in held['game_data.sav'] if n not in every], [])
        self.assertEqual(sorted(held['game_data.sav']), sorted({*SAVED, *saved}))
        for name, data in F.sarc_read(F.yaz0_decompress(F.sarc_read(pack).files['GameData/savedataformat.ssarc'])).files.items():
            head, entries = B.byml_read(data)['file_list']
            if head['file_name'] == 'game_data.sav':
                self.assertEqual([e['HashValue'] for e in entries], sorted(e['HashValue'] for e in entries), name)
        self.assertEqual({k: v for k, v in held.items() if k != 'game_data.sav'},
                         {k: [f'{k}9', f'{k}2'] for k in ('caption.sav', 'option.sav')})

    def test_the_game_s_own_lists_are_like_the_real_ones(self):
        self.assertEqual(len(GAME_FLAGS), 27)
        self.assertPlayable(FILES['Pack/Bootup.pack'], {}, [])

    def test_a_mod_whose_lists_are_cut_at_other_places(self):
        """BCML's archive of a mod that adds three flags and left some of the game's out."""
        kinds = {**GAME, 'bool_data': [e for e in GAME['bool_data'] if e['DataName'] != 'MainField_020'] +
                 flags('Added', 3)}
        names = [n for n in SAVED if n != 'MainField_020'] + ['Added_000', 'Added_001', 'Added_002']
        mod_id = self.plain('Big', bootup(manager_flags(kinds), saves(names, files=3)))
        self.assertPlayable(self.merged(mod_id), {'bool_data': ('Added_000', 'Added_001', 'Added_002')}, names)

    def test_two_mods_that_both_add_flags(self):
        for name in ('One', 'Two'):
            kinds = {**GAME, 'bool_data': GAME['bool_data'][:-1] + flags(name, 12)}
            pack = bootup(manager_flags(kinds), saves([*SAVED[:-1], f'{name}_000'], files=5))
            mod_library.set_enabled(self.library, self.plain(name, pack), True)
        self.assertTrue(mod_library.apply(REPO, BOTW, self.app, 'botw190', self.library, self.data).ok)
        self.assertPlayable((self.load / 'Pack/Bootup.pack').read_bytes(),
                            {'bool_data': [e['DataName'] for n in ('One', 'Two') for e in flags(n, 12)]}, ('One_000', 'Two_000'))

    def test_the_mod_s_own_values_win(self):
        kinds = {**GAME, 's32_data': [flag('Count_003', 77)]}
        mod_id = self.plain('Values', bootup(manager_flags(kinds), saves(SAVED)))
        archive = F.sarc_read(F.yaz0_decompress(F.sarc_read(self.merged(mod_id)).files['GameData/gamedata.ssarc'])).files
        counts = {e['DataName']: e['InitValue'] for data in archive.values()
                  for e in B.byml_read(data).get('s32_data', ())}
        self.assertEqual((len(counts), counts['Count_003'], counts['Count_004']), (11, 77, 0))

    def test_an_archive_that_lacks_nothing_of_the_game_s_is_kept_byte_for_byte(self):
        """The author's own archives, compressed as they came: nothing of the game's has to be put back. (The flag list
        was the case: 77.8 MB of Bootup.pack for the mod's own.)"""
        kinds = {**GAME, 'bool_data': GAME['bool_data'] + flags('Added', 1)}
        pack = bootup(manager_flags(kinds), saves([*SAVED, 'Added_000'], files=3))
        self.assertEqual(self.merged(self.plain('Whole', pack)), pack)

    def test_more_files_than_the_game_reads_are_never_written(self):
        archive = F.Sarc({'/bool_data_0.bgdata': B.byml_write({'bool_data': flags('A', 1)})})
        with self.assertRaisesRegex(F.FormatError, '33 .*32'):
            botw_lists.with_flags(archive, {'bool_data': {e['DataName']: e for e in flags('B', 33 * CUT)}})
        self.assertEqual(len(botw_lists.with_flags(archive, {'bool_data': {
            e['DataName']: e for e in flags('B', 32 * CUT)}}).files), 32)

    def test_a_mod_added_under_the_old_rules_is_merged_again(self):
        """Its romfs/ is what the older merge made: the page says the mods are not applied, and Apply makes it anew."""
        kinds = {**GAME, 'bool_data': GAME['bool_data'][:-1] + flags('Added', 1)}
        mod_id = self.plain('Before', bootup(manager_flags(kinds), saves([*SAVED[:-1], 'Added_000'])))
        good = self.merged(mod_id)
        mod_library.set_enabled(self.library, mod_id, True)

        def apply():
            return mod_applied.apply_and_record(REPO, BOTW, self.app, 'botw190', self.library, self.data)
        self.assertTrue(apply().ok)
        self.assertFalse(mod_applied.not_applied(self.library))
        self.assertFalse(mod_botw.stale(self.library.path(mod_id), 'botw190'))
        with patch.object(mod_botw, 'rules_sha256', return_value='the rules after a code update'):
            self.assertTrue(mod_botw.stale(self.library.path(mod_id), 'botw190'))
            self.assertTrue(mod_applied.not_applied(self.library))
            (self.romfs(mod_id) / 'Pack/Bootup.pack').write_bytes(b'what the old rules made')
            self.assertTrue(apply().ok)
            self.assertEqual((self.load / 'Pack/Bootup.pack').read_bytes(), good)
            self.assertFalse(mod_applied.not_applied(self.library))
        (self.library.path(mod_id) / mod_botw.MERGED_BY).unlink()       # one added before the rules were recorded
        self.assertTrue(mod_botw.stale(self.library.path(mod_id), 'botw190'))
        self.assertFalse(mod_botw.stale(self.library.path(mod_id), 'v143'))


if __name__ == '__main__':
    unittest.main()
