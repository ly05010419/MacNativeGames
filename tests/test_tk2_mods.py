"""Mods for Tears of the Kingdom's Nintendo Switch 2 Edition (tk2; 2026-12-12, user: "ns2的 王国 要和ns1一样都有").

The Edition plays the Switch 1 game's 1.4.3 data with its own platform's files beside them: its main names
System/Resource/ResourceSizeTable.%s.%s.Nin_Ounce_NVN2.rsizetable, Pack/Bootup.Nin_Ounce_NVN2.pack and the like, never the
Switch 1 game's Nin_NX_NVN ones, though its RomFS holds those too (its 1.4.3 NX table is the Switch 1 game's, record for
record). The mods players have are made for the Switch 1 game: their size table is the NX one, which the Edition never
reads. Apply therefore carries what the mods change in the NX table over to the Edition's own table: each record a mod
grows grows there by as much (the Edition reserves more than the Switch 1 game for 14k of its files; a mod's growth is
added to that), a record a mod adds is added, nothing shrinks. A mod's Nin_NX_NVN file whose Nin_Ounce_NVN2 twin is in the
Edition's RomFS is not read there: the page says which. Code mods are for the Switch 1 game's main: not for this one."""
import importlib
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest import mock
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'games/totk/scripts'))

from tools.builder import controller_mods, games, mod_library, mod_tkmm, mod_tools, restbl_merge  # noqa: E402

NX = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
NVN2 = 'System/Resource/ResourceSizeTable.Product.143.Nin_Ounce_NVN2.rsizetable.zs'


def crc(path):
    return zlib.crc32(path.encode())


def table(by_hash, by_name=None, width=160):
    zstd = restbl_merge._zstd()
    return zstd.compress(restbl_merge.write(1, width, dict(by_hash), dict(by_name or {})))


def read(packed):
    return restbl_merge.parse(restbl_merge._zstd().decompress(packed))


class Folders(unittest.TestCase):
    def test_its_own_mods_folder_library_and_versions(self):
        manifest = importlib.import_module('make_mod_manifest')
        folder = importlib.import_module('mod_folder')
        self.assertIn('tk2', manifest.APP_VERSIONS)
        self.assertNotIn('tk2', manifest.VERSIONS)   # VERSIONS: the Switch 1 game's own (v0, v121, v143)
        self.assertEqual(folder.mods_folder('tk2'),
                         Path.home() / 'Library/Application Support/MacNativeGames/TOTK2/mods/tk2')   # app/launcher.m GAME_FOLDER
        self.assertEqual(folder.mods_folder('v143'), Path.home() / 'Library/Application Support/MacNativeGames/TOTK/mods/v143')
        self.assertEqual(controller_mods.LATEST['tk2'], 'tk2')
        self.assertTrue(mod_tools.supported(ROOT, games.PAGE_GAMES['tk2'], 'tk2'))
        self.assertTrue(mod_tkmm.supported('tk2'))           # TKMM reads its 1.4.3 data as the Switch 1 game's
        self.assertFalse(mod_tkmm.supported('botw190'))
        # the mods players have sit under the Switch 1 game's title (atmosphere/contents/0100F2C0115B6000/romfs)
        self.assertEqual(mod_library.TITLE_IDS['tk2'], mod_library.TITLE_IDS['v143'])

    def test_code_mods_are_checked_by_its_own_build(self):
        """Its main is another program than the Switch 1 game's (build 6fc84352..., games/totk2's version file): a patch
        named for it is ok, one for 1.4.3's main is another build's, and the build merges what is switched on
        (mod_code.CODE_GAMES: the dump holds the update)."""
        from tools.builder import mod_code
        own = json.loads((ROOT / 'games/totk2/assets/expected-v1.4.3.json').read_text())['main_build_id']
        self.assertEqual(own, '6fc84352f8ff29908d3e708f11be183a9593c8e6')
        for name, want in ((own + '.ips', 'ok'), (own[:32] + '.ips', 'ok'),
                           ('277178b7dba1b6d4949a84778d4abc58.ips', 'other_build'), ('main.ips', 'unchecked')):
            with self.subTest(name), tempfile.TemporaryDirectory() as tmp:
                exefs = Path(tmp) / 'exefs'
                exefs.mkdir()
                (exefs / name).write_bytes(b'PATCHEOF')
                self.assertEqual(mod_tools.code_check(ROOT, 'tk2', exefs), want)
        self.assertIn('tk2', mod_code.CODE_GAMES)


class Carry(unittest.TestCase):
    """restbl_merge.carry: the records the mods changed in the NX table, carried to the Edition's own."""
    A, B, C, D = crc('Pack/Actor/A.pack.zs'), crc('Pack/Actor/B.pack.zs'), crc('Pack/Actor/C.pack.zs'), crc('New.zs')

    def test_growth_carried_added_kept_never_shrunk(self):
        game_nx = {self.A: 100, self.B: 200, self.C: 400}
        game_nvn2 = {self.A: 150, self.B: 200, self.C: 500}
        mods_nx = {self.A: 180, self.B: 200, self.C: 300, self.D: 50}   # A grows 80, B as it was, C smaller, D new
        out = read(restbl_merge.carry(table(game_nx), table(game_nvn2), table(mods_nx)))
        self.assertEqual(out[2], {self.A: 230, self.B: 200, self.C: 500, self.D: 50})

    def test_a_record_only_its_table_has_is_kept_and_names_too(self):
        game_nx, game_nvn2 = {self.A: 100}, {self.A: 100, self.B: 70}
        names_nx, names_nvn2 = {b'x/y.zs': 10}, {b'x/y.zs': 12, b'z.zs': 5}
        out = read(restbl_merge.carry(table(game_nx, names_nx), table(game_nvn2, names_nvn2),
                                      table({self.A: 100}, {b'x/y.zs': 30, b'n.zs': 4})))
        self.assertEqual(out[2], {self.A: 100, self.B: 70})
        self.assertEqual(out[3], {b'x/y.zs': 32, b'z.zs': 5, b'n.zs': 4})
        self.assertEqual((out[0], out[1]), (1, 160))     # the Edition's table's own header

    def test_a_table_a_mod_brings_for_the_edition_is_the_base(self):
        out = read(restbl_merge.carry(table({self.A: 100}), table({self.A: 120}), table({self.A: 110}),
                                      base=table({self.A: 400})))
        self.assertEqual(out[2], {self.A: 410})


class CarryInto(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.romfs = self.tmp / 'compose/romfs'
        (self.romfs / 'System/Resource').mkdir(parents=True)
        self.tables = {NX: table({1: 100}), NVN2: table({1: 150, 2: 9})}

    def carry(self, version='tk2'):
        with mock.patch.object(restbl_merge, 'game_table', lambda repo, app, v, path: self.tables.get(path)):
            return restbl_merge.carry_into(ROOT, self.tmp / 'app', version, self.romfs)

    def test_the_composed_nx_table_makes_the_edition_s(self):
        (self.romfs / NX).write_bytes(table({1: 140}))
        lines = self.carry()
        self.assertEqual(read((self.romfs / NVN2).read_bytes())[2], {1: 190, 2: 9})
        self.assertEqual(len(lines), 1)
        self.assertIn('Nin_Ounce_NVN2', lines[0])

    def test_nothing_without_an_nx_table_or_for_the_switch_1_game(self):
        self.assertEqual(self.carry(), [])
        self.assertFalse((self.romfs / NVN2).exists())
        (self.romfs / NX).write_bytes(table({1: 140}))
        self.assertEqual(self.carry('v143'), [])
        self.assertFalse((self.romfs / NVN2).exists())


class Unread(unittest.TestCase):
    def test_nx_files_with_an_edition_twin_are_named(self):
        index = {'Pack/Bootup.Nin_NX_NVN.pack.zs': (0, 1), 'Pack/Bootup.Nin_Ounce_NVN2.pack.zs': (1, 1),
                 'UI/LayoutArchive/Common.Product.143.Nin_NX_NVN.blarc.zs': (2, 1), 'Pack/Actor/A.pack.zs': (3, 1),
                 'Effect/Only.Nin_NX_NVN.esetb.byml.zs': (4, 1), NX: (5, 1), NVN2: (6, 1)}   # the table: carried, not unread
        mod = ['Pack/Bootup.Nin_NX_NVN.pack.zs', 'Pack/Actor/A.pack.zs', 'Effect/Only.Nin_NX_NVN.esetb.byml.zs',
               'UI/LayoutArchive/Common.Product.143.Nin_NX_NVN.blarc.zs', NX]
        self.assertEqual(mod_tools.unread_on('tk2', index, mod), ['Pack/Bootup.Nin_NX_NVN.pack.zs'])
        self.assertEqual(mod_tools.unread_on('v143', index, mod), [])


if __name__ == '__main__':
    unittest.main()


class CodeIntoTheBuild(unittest.TestCase):
    """A code patch for the Edition's own main is switched on on the Mods page and goes into the next full build
    (tools/builder_jobs/code_mods.compose: --mod; build_app.step_code_ns2 merges it, 2026-12-13). A fake built app (no
    game file), HOME inside the test folder as in test_builder_mods_oot."""
    def setUp(self):
        sys.path.insert(0, str(ROOT / "tests"))
        from test_mod_manifest import fake_romfs
        from tools.builder import mod_add
        from tools.builder.ports import CommandRunner, RealClock
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        self.tmp = Path(tmp).resolve()
        home = mock.patch.dict(os.environ, HOME=str(self.tmp / 'home'))
        home.start()
        self.addCleanup(home.stop)
        _, folder_tool = mod_tools.tools(ROOT, 'tk2')
        self.app = self.tmp / 'Tears of the Kingdom NS2.app'
        fake_romfs(self.app / 'Contents/Resources/totk/extracted/tk2/romfs', {'Pack/Actor/A.pack.zs': b'a'})
        data = self.tmp / 'home/Library/Application Support/MacNativeGames'
        self.library = mod_library.open_library(data / 'TOTK2', 'tk2', Path(folder_tool.mods_folder('tk2')))
        self.add = lambda source: mod_add.add(CommandRunner(RealClock()), ROOT, self.app, 'tk2', self.library, source)

    def test_its_own_patch_goes_into_the_next_full_build(self):
        from tools.builder import mod_code
        from tools.builder_jobs import code_mods
        source = self.tmp / 'mods/Nop'
        (source / 'exefs').mkdir(parents=True)
        (source / 'exefs/nop.pchtxt').write_text('@nsobid-6fc84352f8ff29908d3e708f11be183a9593c8e6\n'
                                                 '@flag offset_shift 0x100\n@enabled\n628dc 1f2003d5\n@stop\n')
        [mod_id] = self.add(source)
        validation = mod_library.validation(self.library, mod_id)
        self.assertEqual(validation.code, 'ok')
        mod_code.set_code(self.library, mod_id, True, validation)
        mod_library.save(self.library)
        self.assertEqual(mod_code.planned(self.library, 'tk2', False), (mod_id,))   # the dump holds the update
        extra, record = code_mods.compose({'game': 'tk2'}, self.tmp / 'home')
        self.assertEqual(extra[0], '--mod')
        self.assertEqual([p.name for p in (Path(extra[1]) / 'exefs').iterdir()], [f'{mod_id}-nop.pchtxt'])
        self.assertTrue(code_mods.pending({'game': 'tk2'}, self.tmp / 'home', self.app))   # a full build, not express
        self.assertNotIn('tk2', code_mods.UPDATE_MERGES)
        record(self.app)
        self.assertFalse(code_mods.pending({'game': 'tk2'}, self.tmp / 'home', self.app))
