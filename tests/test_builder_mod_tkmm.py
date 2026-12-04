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
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from test_builder_mod_library import Base, REPO
from tools.builder import mod_add, mod_find, mod_tkmm

PROGRAM = REPO / mod_tkmm.PROGRAM
APP = Path(os.environ.get('MNG_TKMM_TEST_APP', '/Volumes/开发/MacNativeGames-artifacts/keep/apps/Tears of the Kingdom.app'))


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
        self.assertIn('tkmm_not_imported', self.library.state['notes'][mod_id])
        self.assertEqual(mod_tkmm.mod_inputs(mod), [])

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
            summary = mod_tkmm.merge(REPO, APP, 'v143', [mod.parent], Path(d) / 'out', Path(d) / 'cache')
            out = Path(d) / 'out/romfs'
            self.assertEqual(summary['game_version'], 143)
            self.assertEqual((out / 'Mod/Test.txt').read_bytes(), b'a new file')
            self.assertEqual(sorted(p.name for p in (out / 'System/Resource').iterdir()),
                             ['ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'])


if __name__ == '__main__':
    unittest.main()
