"""TKMM packages (.tkcl) for Tears of the Kingdom (tools/builder/mod_tkmm.py, tools/tkmm; user 2026-12-04: "1 用方案1 在玩家mac
上生成"): a package picked, or one in an archive, is merged with the player's game files into an ordinary mod and kept
beside it; Apply merges several TKMM mods together; Breath of the Wild still refuses them; the merger carries nothing made
from the game. Without game files the merge is a stand-in that writes what tkmm_merge would; MNG_TKMM_TEST_PACKAGE (a
.tkcl) and an installed Tears of the Kingdom app run the real one."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from local_paths import artifact
from test_builder_mod_library import Base, REPO
from tools.builder import mod_add, mod_find, mod_library, mod_tkmm

PROGRAM = REPO / mod_tkmm.PROGRAM
APP = Path(os.environ.get('MNG_TKMM_TEST_APP') or artifact('keep/apps/Tears of the Kingdom.app'))   # tests/local_paths.py


IMPORT_PLAIN = mod_tkmm.import_plain           # the Base of test_builder_mod_library stands in for it


def stand_in(outputs, calls):
    """mod_tkmm.merge as tkmm_merge behaves: out gets romfs/ of every package's files (a later one wins); a plain mod
    folder gives its files with b'merged ' in front."""
    def merge(repo, app, version, packages, out, cache):
        calls.append([Path(p).name for p in packages])
        for package in packages:
            if Path(package).is_dir():
                romfs = Path(package) / 'romfs'
                changed = {p.relative_to(romfs).as_posix(): b'merged ' + p.read_bytes() for p in romfs.rglob('*') if p.is_file()}
            else:
                changed = outputs[Path(package).read_bytes()]
            for path, data in changed.items():
                (Path(out) / 'romfs' / path).parent.mkdir(parents=True, exist_ok=True)
                (Path(out) / 'romfs' / path).write_bytes(data)
        return {'game_version': 143, 'packages': []}
    return merge


class Packages(Base):
    def setUp(self):
        super().setUp()
        self.calls = []
        self.outputs = {b'TKMP sword': {'Pack/A.pack.zs': b'merged sword'},
                        b'TKMP shield': {'Pack/A.pack.zs': b'merged shield', 'Sound/B.bwav': b'shield b'}}
        merge = patch.object(mod_tkmm, 'merge', stand_in(self.outputs, self.calls))
        merge.start()
        self.addCleanup(merge.stop)

    def package(self, name, data):
        path = self.tmp / 'downloads' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def test_a_package_becomes_a_mod_and_is_kept(self):
        [mod_id] = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Sword.tkcl', b'TKMP sword'))
        self.assertEqual(self.calls, [['Sword.tkcl']])
        mod = self.library.path(mod_id)
        self.assertEqual((mod / 'romfs/Pack/A.pack.zs').read_bytes(), b'merged sword')
        self.assertEqual([p.name for p in mod_tkmm.mod_packages(mod)], ['Sword.tkcl'])
        self.assertFalse((self.library.root / mod_add.MERGED).exists())
        self.assertTrue(self.library.state['validation'][mod_id]['valid'])

    def test_a_package_in_an_archive(self):
        archive = self.tmp / 'downloads/shield.zip'
        archive.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(archive, 'w') as z:
            z.writestr('Shield/Shield.tkcl', b'TKMP shield')
        [mod_id] = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, archive)
        self.assertEqual(self.calls, [['Shield.tkcl']])
        self.assertEqual((self.library.path(mod_id) / 'romfs/Sound/B.bwav').read_bytes(), b'shield b')

    def test_apply_merges_several_tkmm_mods_together(self):
        sword = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Sword.tkcl', b'TKMP sword'))[0]
        plain = self.add('Plain', {'UI/C.bfres': b'plain c'})
        shield = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Shield.tkcl', b'TKMP shield'))[0]
        self.library.state['enabled'] = [sword, plain, shield]
        self.calls.clear()
        result = self.apply()
        self.assertTrue(result.ok, result)
        self.assertEqual(self.calls, [['Sword.tkcl', 'Shield.tkcl']])     # one merge, in the list's order
        self.assertEqual((self.load / 'Pack/A.pack.zs').read_bytes(), b'merged shield')
        self.assertEqual((self.load / 'UI/C.bfres').read_bytes(), b'plain c')
        self.assertFalse((self.library.root / mod_tkmm.APPLY).exists())

    def test_one_tkmm_mod_is_not_merged_again(self):
        sword = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Sword.tkcl', b'TKMP sword'))[0]
        self.library.state['enabled'] = [sword]
        self.calls.clear()
        self.assertTrue(self.apply().ok)
        self.assertEqual(self.calls, [])

    def test_a_failed_merge_says_why(self):
        def fails(*args):
            raise mod_tkmm.MergeFailed('InvalidDataException: Invalid TotK mod pack.')
        with patch.object(mod_tkmm, 'merge', fails), self.assertRaises(mod_find.Refused) as caught:
            mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Bad.tkcl', b'x'))
        self.assertEqual((caught.exception.reason, caught.exception.detail), ('tkmm_failed', 'InvalidDataException: Invalid TotK mod pack.'))
        self.assertEqual(self.library.state['order'], [])

    def test_a_plain_mod_is_read_as_tkmm_imports_it(self):
        """User 2026-12-04 ("查到底"): GameBanana's Rikuu mod, made with 1.2, crashes 1.4.3 as it is and plays once TkSharp
        has read it. The mod's romfs/ is what the merge made, the mod as it came is kept in source/, the note says so."""
        with patch.object(mod_tkmm, 'import_plain', IMPORT_PLAIN):
            mod_id = self.add('Rikuu', {'Pack/A.pack.zs': b'old a', 'Model/New.bfres': b'new'})
        mod = self.library.path(mod_id)
        self.assertEqual(self.calls, [['source']])
        self.assertEqual((mod / 'romfs/Pack/A.pack.zs').read_bytes(), b'merged old a')
        self.assertEqual((mod / 'source/romfs/Pack/A.pack.zs').read_bytes(), b'old a')
        self.assertIn('tkmm_imported', self.library.state['notes'][mod_id])
        self.assertFalse((self.library.root / mod_add.MERGED).exists())
        self.assertEqual(mod_tkmm.mod_inputs(mod), [mod / 'source'])

    def test_a_plain_mod_that_cannot_be_read_is_used_as_it_came(self):
        def fails(*args):
            raise mod_tkmm.MergeFailed('InvalidDataException: no')
        with patch.object(mod_tkmm, 'import_plain', IMPORT_PLAIN), patch.object(mod_tkmm, 'merge', fails):
            mod_id = self.add('Odd', {'Pack/A.pack.zs': b'odd a'})
        mod = self.library.path(mod_id)
        self.assertEqual(((mod / 'romfs/Pack/A.pack.zs').read_bytes(), (mod / 'source').exists()), (b'odd a', False))
        self.assertIn('tkmm_failed', self.library.state['notes'][mod_id])     # TkSharp's tables were there: no retry
        self.assertEqual(mod_tkmm.mod_inputs(mod), [])
        self.calls.clear()
        self.assertFalse(mod_add.reimport(REPO, self.app, 'v143', self.library, mod_id))
        self.assertEqual(self.calls, [])

    def test_one_read_without_tkmm_s_tables_is_read_again_when_switched_on(self):
        """2026-12-06 (user: "为什么？"): Nayru Water Dress, made for 1.1, could not be read without TkSharp's tables
        (GitHub out of reach, or added before they were downloaded): switching it on reads it again (mod_add.reimport,
        controller_mods enable), and it is the mod TkSharp made; one read before the tables (tkmm_not_imported) too."""
        def no_tables(*args):
            raise mod_tkmm.MergeFailed('ArgumentOutOfRangeException', tables=False)
        for old_note in ('tkmm_no_tables', 'tkmm_not_imported'):
            with patch.object(mod_tkmm, 'import_plain', IMPORT_PLAIN), patch.object(mod_tkmm, 'merge', no_tables):
                mod_id = self.add('Nayru', {'Pack/A.pack.zs': b'nayru a'})
            self.assertIn('tkmm_no_tables', self.library.state['notes'][mod_id])
            self.library.state['notes'][mod_id] = ['case_fixed', old_note]
            with patch.object(mod_tkmm, 'import_plain', IMPORT_PLAIN):
                self.assertTrue(mod_add.reimport(REPO, self.app, 'v143', self.library, mod_id))
            mod = self.library.path(mod_id)
            self.assertEqual(((mod / 'romfs/Pack/A.pack.zs').read_bytes(), (mod / 'source/romfs/Pack/A.pack.zs').read_bytes()),
                             (b'merged nayru a', b'nayru a'))
            self.assertEqual(self.library.state['notes'][mod_id], ['case_fixed', 'tkmm_imported'])
            self.assertFalse((self.library.root / mod_add.MERGED).exists())
            self.assertFalse(mod_add.reimport(REPO, self.app, 'v143', self.library, mod_id))   # read: nothing again
            mod_library.remove(self.library, mod_id)

    def test_a_mod_another_merger_made_is_merged_again_on_apply(self):
        """2026-12-06: a new tkmm_merge reads more (TkSharp's tables, every language's new text), but the library's TKMM
        mods kept the romfs/ the old one made. Each records which merger made it; another one makes the library not
        applied (the 角色替换 page then says restart), and Apply merges it again from what it came as."""
        from tools.builder import mod_applied
        from tools.builder.games import TOTK

        def apply():
            return mod_applied.apply_and_record(REPO, TOTK, self.app, 'v143', self.library, self.data)
        with patch.object(mod_tkmm, 'import_plain', IMPORT_PLAIN):
            plain = self.add('Nayru', {'Pack/A.pack.zs': b'nayru a'})
        sword = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Sword.tkcl', b'TKMP sword'))[0]
        for mod_id in (plain, sword):
            self.assertFalse(mod_tkmm.stale(self.library.path(mod_id), 'v143'))
        self.library.state['enabled'] = [sword]
        self.assertTrue(apply().ok)
        self.assertFalse(mod_applied.not_applied(self.library))
        self.calls.clear()
        with patch.object(mod_tkmm, 'merger_sha256', lambda: 'a newer merger'):
            self.assertTrue(mod_tkmm.stale(self.library.path(sword), 'v143'))
            self.assertFalse(mod_tkmm.stale(self.library.path(sword), 'botw160'))   # Breath of the Wild's are not TKMM's
            self.assertTrue(mod_applied.not_applied(self.library))
            self.assertTrue(apply().ok)
            self.assertEqual(self.calls, [['Sword.tkcl']])                       # merged again, alone
            self.assertFalse(mod_tkmm.stale(self.library.path(sword), 'v143'))
            self.assertFalse(mod_applied.not_applied(self.library))
            self.assertTrue(mod_tkmm.stale(self.library.path(plain), 'v143'))   # not switched on: left until it is
        self.assertEqual((self.library.path(sword) / 'romfs/Pack/A.pack.zs').read_bytes(), b'merged sword')
        self.assertFalse(any(p.name.startswith(mod_tkmm.APPLY + '-') for p in self.library.root.iterdir()))

    def test_switching_on_reads_it_again(self):
        """controller_mods enable: a mod the tool cannot switch on is read again first (and then refused or switched on)."""
        source = (REPO / 'tools/builder/controller_mods.py').read_text()
        enable = source[source.index("elif action == 'enable':"):source.index("elif action == 'move':")]
        self.assertIn('mod_add.reimport(', enable)
        self.assertLess(enable.index('mod_add.reimport('), enable.index('mod_library.set_enabled('))

    def test_apply_merges_a_plain_mod_with_a_package(self):
        with patch.object(mod_tkmm, 'import_plain', IMPORT_PLAIN):
            plain = self.add('Rikuu', {'Pack/A.pack.zs': b'old a'})
        sword = mod_add.add(self.runner, REPO, self.app, 'v143', self.library, self.package('Sword.tkcl', b'TKMP sword'))[0]
        self.library.state['enabled'] = [plain, sword]
        self.calls.clear()
        self.assertTrue(self.apply().ok)
        self.assertEqual(self.calls, [['source', 'Sword.tkcl']])               # one merge, in the list's order

    def test_only_tears_of_the_kingdom(self):
        self.assertTrue(mod_tkmm.supported('v143'))
        self.assertFalse(mod_tkmm.supported('botw190'))
        self.assertFalse(mod_tkmm.supported('oot'))


class Tables(unittest.TestCase):
    """TkSharp's tables made from the game's files (2026-12-06, user "做"): downloaded on the player's Mac from TkSharp's
    repository at the pinned commit, each checked by size and SHA-256, never in the repository or the program; without
    them a merge goes on as before."""
    def setUp(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        self.tmp = Path(tmp)
        from tools.deps.pins import DEV_SOURCES
        self.commit = DEV_SOURCES['tksharp'][2]
        self.pinned = mod_tkmm.TABLES
        self.served = {'TkSharp.Merging/Resources/RsdbIndex.bpcc': b'rows', 'TkSharp.Merging/Resources/GameDataDelta/GameDataDelta.110-140.gdldelta': b'delta'}
        for path, data in self.served.items():
            (self.tmp / 'site' / self.commit / path).parent.mkdir(parents=True, exist_ok=True)
            (self.tmp / 'site' / self.commit / path).write_bytes(data)
        tables = tuple((path, len(data), hashlib.sha256(data).hexdigest()) for path, data in self.served.items())
        for name, value in (('TABLES', tables), ('TABLES_URL', 'file://' + str(self.tmp / 'site') + '/{commit}/{path}')):
            patcher = patch.object(mod_tkmm, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def test_downloaded_once_and_checked(self):
        folder = mod_tkmm.tables(self.tmp / 'cache')
        self.assertEqual(folder, self.tmp / 'cache' / f'tksharp-tables-{self.commit[:12]}')
        self.assertEqual(sorted(p.name for p in folder.iterdir()),
                         ['TkSharp.Merging.Resources.GameDataDelta.GameDataDelta.110-140.gdldelta',   # as Program.cs names it
                          'TkSharp.Merging.Resources.RsdbIndex.bpcc'])
        with patch.object(subprocess, 'run', side_effect=AssertionError('downloaded again')):
            self.assertEqual(mod_tkmm.tables(self.tmp / 'cache'), folder)
        (folder / 'TkSharp.Merging.Resources.RsdbIndex.bpcc').write_bytes(b'ROWS')      # not the pinned one: again
        self.assertEqual(mod_tkmm.tables(self.tmp / 'cache'), folder)
        self.assertEqual((folder / 'TkSharp.Merging.Resources.RsdbIndex.bpcc').read_bytes(), b'rows')

    def test_none_when_one_cannot_be_had(self):
        (self.tmp / 'site' / self.commit / 'TkSharp.Merging/Resources/RsdbIndex.bpcc').write_bytes(b'other')
        self.assertIsNone(mod_tkmm.tables(self.tmp / 'cache'))
        shutil.rmtree(self.tmp / 'site')                                               # no network
        self.assertIsNone(mod_tkmm.tables(self.tmp / 'cache2'))
        self.assertEqual([p.name for p in (self.tmp / 'cache').rglob('*.part')], [])

    def test_the_merge_passes_them_and_says_when_they_were_missing(self):
        seen = []

        def run(argv, **kwargs):
            seen.append(argv)
            return subprocess.CompletedProcess(argv, 1, '', 'tkmm_merge: ArgumentOutOfRangeException: no\n')
        mod = self.tmp / 'Nayru'
        (mod / 'romfs/RSDB').mkdir(parents=True)
        (mod / 'romfs/RSDB/Tag.Product.111.rstbl.byml.zs').write_bytes(b'rows')
        plain = self.tmp / 'Hair'
        (plain / 'romfs/TexToGo').mkdir(parents=True)
        (plain / 'romfs/TexToGo/Hair.txtg').write_bytes(b'hair')
        asked = []

        def tables(cache, found):
            asked.append(cache)
            return found
        with patch.object(mod_tkmm, 'romfs_of', lambda *a: (Path('/r'), Path('/r/romfs.bin'))), \
                patch.object(mod_tkmm, 'program', lambda repo: Path('/tkmm_merge')), patch.object(mod_tkmm.subprocess, 'run', run):
            with patch.object(mod_tkmm, 'tables', lambda cache: tables(cache, Path('/t'))), self.assertRaises(mod_tkmm.MergeFailed) as had:
                mod_tkmm.merge(REPO, APP, 'v143', [mod], self.tmp / 'out', self.tmp / 'cache')
            with patch.object(mod_tkmm, 'tables', lambda cache: tables(cache, None)), self.assertRaises(mod_tkmm.MergeFailed) as missing:
                mod_tkmm.merge(REPO, APP, 'v143', [mod], self.tmp / 'out', self.tmp / 'cache')
            with patch.object(mod_tkmm, 'tables', lambda cache: tables(cache, None)), self.assertRaises(mod_tkmm.MergeFailed) as unneeded:
                mod_tkmm.merge(REPO, APP, 'v143', [plain, self.tmp / 'Sword.tkcl'], self.tmp / 'out', self.tmp / 'cache')
        self.assertEqual(seen[0][seen[0].index('--tables') + 1], '/t')
        self.assertNotIn('--tables', seen[1])
        self.assertEqual(len(asked), 2)                          # not for textures and a package: nothing to download
        self.assertEqual((had.exception.tables, missing.exception.tables, unneeded.exception.tables, str(missing.exception)),
                         (True, False, True, 'ArgumentOutOfRangeException: no'))
        self.assertTrue(mod_tkmm.needs_tables([mod]))
        (plain / 'romfs/Model').mkdir()
        (plain / 'romfs/Model/Hair.Hair.bfres.mc').write_bytes(b'model')        # MaterialDiff
        self.assertTrue(mod_tkmm.needs_tables([plain]))

    def test_the_pinned_tables_are_tksharp_s(self):
        """TABLES against the TkSharp checkout tools/tkmm/build.py compiles from, where it is on this Mac."""
        from tools.deps import cache
        source = cache() / 'src' / f'tksharp-{self.commit[:12]}'
        if not (source / 'TkSharp.Merging/Resources').is_dir():
            self.skipTest('no TkSharp checkout (tools/tkmm/build.py fetches it)')
        made = sorted(str(p.relative_to(source)) for p in (source / 'TkSharp.Merging/Resources').rglob('*') if p.is_file())
        self.assertEqual(sorted(path for path, _, _ in self.pinned), made)
        for path, size, sha256 in self.pinned:
            self.assertEqual((size, hashlib.sha256((source / path).read_bytes()).hexdigest()), ((source / path).stat().st_size, sha256))


class Program(unittest.TestCase):
    def test_the_prebuilt_merger_is_the_recorded_one(self):
        self.assertEqual(hashlib.sha256(PROGRAM.read_bytes()).hexdigest(),
                         PROGRAM.with_name('tkmm_merge.sha256').read_text().split()[0])
        self.assertEqual(mod_tkmm.program(REPO), PROGRAM)

    def test_it_carries_nothing_made_from_the_game(self):
        """TkSharp's embedded tables (game data rows, checksums, the pack lookup, the material table) are left out."""
        data = PROGRAM.read_bytes()
        for table in (b'RsdbCache.bpcc', b'RsdbIndex.bpcc', b'GameDataIndex.bpclt', b'GameDataDelta.100-', b'gdldelta\x00', b'Checksums.bpclt',
                      b'PackFileLookup.pkcache', b'o_expression_pre_normal": ['):
            self.assertNotIn(table, data)
        targets = (REPO / 'tools/tkmm/no_game_data.targets').read_text()
        self.assertIn('<EmbeddedResource Remove="@(EmbeddedResource)"', targets)
        self.assertEqual(json.loads((REPO / 'tools/tkmm/MaterialDiff.empty.json').read_text()), {})

    def test_it_is_carried_as_a_separate_agpl_program(self):
        """It links three AGPL-3.0-or-later libraries (Tkmm.BymlLibrary, SarcLibrary, MessageStudio): the user chose on
        2026-12-05 to carry it as a separate AGPL program. Its license text, the corresponding source and the notice stay
        beside it; nothing else in the repository imports it (the Mods tool runs it as a process)."""
        folder = PROGRAM.parent
        self.assertIn('GNU AFFERO GENERAL PUBLIC LICENSE', (folder / 'AGPL-3.0.txt').read_text())
        notice = (folder / 'NOTICE.md').read_text()
        for source in ('TKMM-Team/Tkmm.BymlLibrary', 'EPD-Libraries/SarcLibrary', 'EPD-Libraries/MessageStudio',
                       'TKMM-Team/TkSharp', 'AGPL-3.0-or-later', 'tools/tkmm/build.py'):
            self.assertIn(source, notice)
        self.assertIn('MIT', (folder / 'TkSharp.LICENSE').read_text())
        self.assertIn('AGPL-3.0-or-later', next(line for line in (REPO / 'THIRD_PARTY_NOTICES.md').read_text().splitlines()
                                                 if 'tkmm_merge' in line))
        self.assertIn('subprocess.run', (REPO / 'tools/builder/mod_tkmm.py').read_text())

    def test_tksharp_is_pinned(self):
        """A development source: tools/tkmm/build.py compiles the prebuilt from it; no build fetches it, no Launcher carries it."""
        from tools.deps.pins import DEV_SOURCES, SOURCES
        _, url, commit = DEV_SOURCES['tksharp']
        self.assertEqual((url, len(commit)), ('https://github.com/TKMM-Team/TkSharp.git', 40))
        self.assertNotIn('tksharp', SOURCES)
        self.assertIn('DEV_SOURCES', (REPO / 'tools/tkmm/build.py').read_text())

    def test_tksharp_s_table_reads_go_through_mng_tables(self):
        """build.py compiles a copy of TkSharp whose five reads of its embedded tables open the downloaded ones first
        (MngTables.cs); the program takes them with --tables."""
        sys.path.insert(0, str(REPO / 'tools/tkmm'))
        import build
        from tools.deps import cache
        from tools.deps.pins import DEV_SOURCES
        source = cache() / 'src' / f'tksharp-{DEV_SOURCES["tksharp"][2][:12]}'
        self.assertIn('--tables', (REPO / 'tools/tkmm/Program.cs').read_text())
        self.assertIn('MngTables.Folder = tables', (REPO / 'tools/tkmm/Program.cs').read_text())
        if not (source / 'TkSharp.Merging').is_dir():
            self.skipTest('no TkSharp checkout (tools/tkmm/build.py fetches it)')
        with tempfile.TemporaryDirectory() as d:
            copy = build.tksharp_copy(source, Path(d) / 'tksharp')
            merging = copy / 'TkSharp.Merging'
            self.assertTrue((merging / 'MngTables.cs').is_file())
            text = ''.join(p.read_text(encoding='utf-8') for p in merging.rglob('*.cs'))
            self.assertEqual(text.count('global::TkSharp.Merging.MngTables.Open(typeof('), build.TABLE_READS)
            self.assertNotIn('.Assembly.GetManifestResourceStream', text.replace('assembly.GetManifestResourceStream', ''))

    def test_usage_and_failure_lines(self):
        run = subprocess.run([str(PROGRAM)], capture_output=True, text=True)
        self.assertEqual(run.returncode, 2)
        self.assertIn('usage: tkmm_merge', run.stderr)
        with tempfile.TemporaryDirectory() as d:
            bad = Path(d) / 'romfs'
            bad.mkdir()
            (bad / 'runtime-index.bin').write_bytes(b'nope')
            run = subprocess.run([str(PROGRAM), '--romfs', str(bad), '--cache', d, '--out', str(Path(d) / 'out'),
                                  str(Path(d) / 'x.tkcl')], capture_output=True, text=True)
            self.assertEqual(run.returncode, 1)
            self.assertIn('tkmm_merge: InvalidDataException: not a RomFS index', run.stderr)
            self.assertFalse((Path(d) / 'out').exists())

    def test_every_flags_enum_of_the_model_libraries_lists_its_values(self):
        """#2551: Syroot.BinaryData checks a [Flags] value it reads or writes strictly that is not one named value with
        Enum.GetValues, which this NativeAOT program can do only for an enum whose array type it names (MngEnumArrays.cs).
        Without it a model with both of its shape's flags set could not be saved (TkSharp saves a model it changed, as when
        a 1.2.1 package's materials are brought to 1.4.3) and Weapons of Legend Redux did not merge:
        "'BfresLibrary.ShapeFlags[]' is missing native code or metadata". The program checks every such enum itself."""
        run = subprocess.run([str(PROGRAM), '--check-enums'], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        result = json.loads(run.stdout)
        self.assertGreaterEqual(result['checked'], 10, result)     # BfresLibrary's nine and Bntx's AccessFlags (2026-12-14)
        self.assertEqual(result['missing'], [], result)

    def test_the_build_checks_the_enums_before_it_copies_the_program(self):
        """A rebuild (another TkSharp, another BfresLibrary) cannot bring the failure back unseen: build.py compiles
        MngEnumArrays.cs and stops before copying a program whose --check-enums fails."""
        build = (REPO / 'tools/tkmm/build.py').read_text()
        self.assertIn("'MngEnumArrays.cs'", build)
        self.assertIn("'--check-enums'", build)
        self.assertLess(build.index("'--check-enums'"), build.index('shutil.copy2(built, OUT)'))
        self.assertIn('MngEnumArrays.Check(stdout)', (REPO / 'tools/tkmm/Program.cs').read_text())

    def test_the_notice_names_every_source_file(self):
        """The program is AGPL as a whole: its corresponding source table names every source file of tools/tkmm."""
        notice = (PROGRAM.parent / 'NOTICE.md').read_text()
        for source in sorted((REPO / 'tools/tkmm').glob('*.cs')) + [REPO / 'tools/tkmm/TkmmMerge.csproj']:
            self.assertIn(f'{source.name}`', notice)


@unittest.skipUnless(os.environ.get('MNG_TKMM_TEST_PACKAGE') and (APP / 'Contents/Resources/totk/extracted/v143/romfs/runtime-index.bin').is_file(),
                     'MNG_TKMM_TEST_PACKAGE (a .tkcl) and an installed Tears of the Kingdom 1.4.3 app')
class RealMerge(unittest.TestCase):
    def test_merges_against_the_app(self):
        package = Path(os.environ['MNG_TKMM_TEST_PACKAGE'])
        with tempfile.TemporaryDirectory() as d:
            summary = mod_tkmm.merge(REPO, APP, 'v143', [package], Path(d) / 'out', Path(d) / 'cache')
            self.assertEqual(summary['game_version'], 143)
            out = Path(d) / 'out'
            self.assertTrue((out / 'romfs/System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs').is_file())
            if all(p['code'] == 0 for p in summary['packages']):
                self.assertFalse((out / 'exefs').exists(), "TKMM's default IPS is not kept without the package's own code")
            self.assertEqual(len(list((Path(d) / 'cache').glob('tkmm-nested-*.tsv'))), 1)


@unittest.skipUnless((APP / 'Contents/Resources/totk/extracted/v143/romfs/runtime-index.bin').is_file(),
                     'an installed Tears of the Kingdom 1.4.3 app')
class RealPlainMod(unittest.TestCase):
    def test_a_plain_folder_gets_this_versions_size_table(self):
        """A plain mod with only other versions' size tables (as Rikuu: 100 to 121) comes out with 1.4.3's, the old ones
        left out."""
        with tempfile.TemporaryDirectory() as d:
            mod = Path(d) / 'Plain/romfs'
            (mod / 'Mod').mkdir(parents=True)
            (mod / 'Mod/Test.txt').write_bytes(b'a new file')
            (mod / 'System/Resource').mkdir(parents=True)
            (mod / 'System/Resource/ResourceSizeTable.Product.120.rsizetable.zs').write_bytes(b'an old table')
            with patch.object(mod_tkmm, 'tables', lambda cache: None):          # no download in a test
                summary = mod_tkmm.merge(REPO, APP, 'v143', [mod.parent], Path(d) / 'out', Path(d) / 'cache')
            out = Path(d) / 'out/romfs'
            self.assertEqual(summary['game_version'], 143)
            self.assertEqual((out / 'Mod/Test.txt').read_bytes(), b'a new file')
            self.assertEqual(sorted(p.name for p in (out / 'System/Resource').iterdir()),
                             ['ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'])


@unittest.skipUnless(os.environ.get('MNG_TKMM_TEST_OLD_MOD') and os.environ.get('MNG_TKMM_TEST_TABLES')
                     and (APP / 'Contents/Resources/totk/extracted/v143/romfs/runtime-index.bin').is_file(),
                     'MNG_TKMM_TEST_OLD_MOD (a mod folder made for 1.1, as Nayru Water Dress), MNG_TKMM_TEST_TABLES (the '
                     'downloaded tables) and an installed Tears of the Kingdom 1.4.3 app')
class RealOldMod(unittest.TestCase):
    def test_a_mod_made_for_1_1_is_read_for_1_4_3(self):
        """2026-12-06: Nayru Water Dress (its game data list of 1.1.0, resource databases of 1.1.1) failed without TkSharp's
        tables; with them it comes out as 1.4.3's files, and the mod tool takes it."""
        from tools.builder import mod_tools
        with tempfile.TemporaryDirectory() as d:
            with patch.object(mod_tkmm, 'tables', lambda cache: Path(os.environ['MNG_TKMM_TEST_TABLES'])):
                mod_tkmm.merge(REPO, APP, 'v143', [Path(os.environ['MNG_TKMM_TEST_OLD_MOD'])], Path(d) / 'out', Path(d) / 'cache')
            names = [p.name for p in (Path(d) / 'out/romfs').rglob('*') if p.is_file()]
            self.assertIn('GameDataList.Product.140.byml.zs', names)
            self.assertFalse([n for n in names if '.Product.110.' in n or '.Product.111.' in n])
            self.assertTrue(mod_tools.validate(REPO, APP, 'v143', Path(d) / 'out').valid)
            # its text is English only: a Chinese game gets the new outfit's names, and none of its own lines changed
            from tools.builder import mod_outfits
            with patch.dict(os.environ, MNG_LANG='zh'):
                reader = mod_outfits.text_reader(REPO, APP, 'v143')
                game = mod_outfits.names(REPO, APP, 'v143', reader)
                merged = mod_outfits.mod_names(Path(d) / 'out/romfs', reader[1])
            self.assertEqual(merged['Armor_WDO_Upper'], 'Nayru Water Dress')
            self.assertEqual({k: merged[k] for k in game}, game)
            self.assertEqual(len(list((Path(d) / 'out/romfs/Mals').glob('*.Product.*.sarc.zs'))), 15)

    def test_the_program_gives_every_language_the_new_text(self):
        program = (REPO / 'tools/tkmm/Program.cs').read_text()
        self.assertIn('MngMals.ForEveryLanguage(changelogs, rom.MalsLocales(), rom)', program)
        self.assertIn('new TkMerger(new FolderModWriter(staging), rom, locales,', program)


if __name__ == '__main__':
    unittest.main()
