"""Tears of the Kingdom with a texture pack and mods at once (crash report 1333, 2026-12-22).

A texture pack (scripts/install_texture_pack.py, TOTK_TEXTURE_PACK=1) brings the game's resource size table with the sizes
of its textures, and a mod that changes files brings one with theirs. The game reads one table, so a player with both had a
game that ended after six seconds with "two overlays replace the same file", and applying the mods again, which the notice
on the screen asks for, wrote the same table. scripts/make_mod_manifest.py now merges the two (each record at its larger
size, as the Mods page merges the tables of several mods, #2510) into <mods>/.texture-pack, and runtime/romfs.c reads that
one while both are on. A texture both replace is the mod's.

Synthetic tables, textures and RomFS; the game's side is the game's own romfs.c, built here."""
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib
from compression import zstd

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'games/totk/scripts'), str(ROOT / 'tests')]
import mod_folder                                  # noqa: E402
import test_file_handles as handles                # noqa: E402
import test_start_notice                           # noqa: E402
from install_texture_pack import prepare           # noqa: E402
from make_mod_manifest import HEAPDEF              # noqa: E402
from test_mod_manifest import fake_romfs, run      # noqa: E402
from test_texture_pack_install import heap         # noqa: E402
from tools.builder import mod_tools, restbl_merge  # noqa: E402
from tools.builder_jobs import tab_mods, tabs      # noqa: E402

TABLE = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
A, B, C = 'TexToGo/A.txtg', 'TexToGo/B.txtg', 'Pack/C.pack.zs'
NEW = 'Pack/New.pack'                              # a file a mod adds, by the name its record has
MANY = [f'TexToGo/Many_{i:02}.txtg' for i in range(40)]
STOCK = {A: 1000, B: 2000, 'Pack/C.pack': 3000, **{name: 1000 for name in MANY}}


def table(sizes):
    """A compressed size table with a record per path."""
    return zstd.compress(restbl_merge.write(1, 160, {zlib.crc32(k.encode()): v for k, v in sizes.items()}, {}))


def sizes(raw):
    """{path: size} of a compressed table, for the paths of this test."""
    by_hash = restbl_merge.parse(zstd.decompress(raw))[2]
    return {k: by_hash.get(zlib.crc32(k.encode())) for k in (A, B, 'Pack/C.pack', NEW)}


def put(folder, name, data):
    (folder / name).parent.mkdir(parents=True, exist_ok=True)
    (folder / name).write_bytes(data)


class Case(unittest.TestCase):
    """An app, a texture pack and a mods folder in a home of their own."""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.app = self.root / 'Tears of the Kingdom.app'
        self.romfs = fake_romfs(self.app / 'Contents/Resources/totk/extracted/v143/romfs',
                                {HEAPDEF: zstd.compress(heap(dict(TextureHeap=100, Graphics=200, DynamicTextureAllocatorMem=110))),
                                 TABLE: table(STOCK), A: b'a' * 10, B: b'b' * 10, C: b'original c',
                                 **{name: b'm' * 10 for name in MANY}})
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.totk'}))
        self.home = self.root / 'home'
        home = patch.dict(os.environ, HOME=str(self.home), MNG_LANG='en')
        home.start()
        self.addCleanup(home.stop)
        self.mods = mod_folder.mods_folder('v143')
        self.data = self.mods.parents[1]
        self.mods.mkdir(parents=True)

    def install_pack(self, name='installed', longer=500, textures=(A, B)):
        """The texture pack, installed as the guide says: `textures`, each `longer` bytes longer than the game's."""
        source = self.root / f'{name}-source'
        put(source, HEAPDEF, zstd.compress(heap(dict(TextureHeap=1000, Graphics=200, DynamicTextureAllocatorMem=110))))
        for texture in textures:
            put(source, texture, b'P' * (10 + longer))
        prepare(source, self.app, 'v143', self.root / name)
        (self.data / 'texture-pack-path.txt').write_text(f'{self.root / name}\n')
        return self.root / name

    def add_mod(self, folder=None):
        """A mod that makes one pack bigger, adds a file and has a texture of its own; its table knows of nothing else."""
        folder = folder or self.mods
        put(folder, C, b'the mod\'s c, bigger')
        put(folder, B, b'the mod\'s b')
        put(folder, NEW + '.zs', b'new')
        put(folder, TABLE, table({**STOCK, 'Pack/C.pack': 9000, NEW: 77}))

    def apply(self, *extra):
        result = run(self.mods, '--app', self.app, '--version', 'v143', *extra)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def merged(self):
        return sorted(p.relative_to(self.mods).as_posix() for p in (self.mods / '.texture-pack').rglob('*') if p.is_file())


class Together(Case):
    def test_one_table_with_the_sizes_of_both(self):
        self.install_pack()
        self.add_mod()
        said = self.apply()
        self.assertEqual(self.merged(), ['.texture-pack/' + n for n in (TABLE, 'made-from.tsv', 'manifest.tsv')])
        self.assertEqual(sizes((self.mods / '.texture-pack' / TABLE).read_bytes()),
                         {A: 1500, B: 2500, 'Pack/C.pack': 9000, NEW: 77})
        self.assertIn('merged', said)
        self.assertEqual(sizes((self.mods / TABLE).read_bytes()), {A: 1000, B: 2000, 'Pack/C.pack': 9000, NEW: 77},
                         'the mods keep their own table: the game without the pack reads it')
        manifest = (self.mods / 'manifest.tsv').read_text()
        self.apply()
        self.assertEqual(((self.mods / 'manifest.tsv').read_text(), len(self.merged())), (manifest, 3),
                         'the merged table is never taken for one of the mods\' files')

    def test_check_writes_nothing(self):
        self.install_pack()
        self.add_mod()
        self.assertIn('would be merged', self.apply('--check'))
        self.assertFalse((self.mods / '.texture-pack').exists())

    def test_nothing_to_merge(self):
        with self.subTest('no pack installed'):
            self.add_mod()
            self.apply()
            self.assertEqual(self.merged(), [])
        pack = self.install_pack()
        with self.subTest('mods without a size table'):
            (self.mods / TABLE).unlink()
            self.apply()
            self.assertEqual(self.merged(), [])
        self.add_mod()
        self.apply()
        self.assertNotEqual(self.merged(), [])
        with self.subTest('a pack made for another version of the game'):
            manifest = (pack / 'manifest.tsv').read_text().splitlines()
            other = [line.rsplit('\t', 1)[0] + '\t' + '0' * 64 if line.startswith(TABLE) else line for line in manifest]
            (pack / 'manifest.tsv').write_text('\n'.join(other) + '\n')
            self.apply()
            self.assertEqual(self.merged(), [], 'the old one goes')
        with self.subTest('the pack\'s disk is not connected'):
            self.install_pack('second')
            self.apply()
            self.assertNotEqual(self.merged(), [])
            shutil.move(self.root / 'second', self.root / 'away')
            self.assertFalse(mod_tools.recheck(ROOT, self.app, 'v143', self.mods), 'nothing changed: only the disk is away')
            self.assertIn('is not there now', self.apply())
            self.assertEqual(self.merged(), [])
        with self.subTest('a game without that option'):
            self.assertIsNone(mod_tools.tools(ROOT, 'v143')[0].installed_pack('botw190'))

    def test_a_pack_that_changed_on_the_disk_is_not_merged(self):
        pack = self.install_pack()
        self.add_mod()
        put(pack, TABLE, table(STOCK))
        result = run(self.mods, '--app', self.app, '--version', 'v143')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('install the texture pack again', result.stderr)
        self.assertFalse((self.mods / 'manifest.tsv').exists())

    def test_a_copy_of_the_script_without_the_checkout(self):
        """A build runs the script from its work folder and names the checkout; run by hand there it says what to run."""
        self.install_pack()
        self.add_mod()
        copy = self.root / 'work/totk/totk/scripts'
        shutil.copytree(ROOT / 'games/totk/scripts', copy, ignore=shutil.ignore_patterns('__pycache__'))
        command = [sys.executable, '-B', copy / 'make_mod_manifest.py', self.mods, '--app', self.app, '--version', 'v143']
        env = {k: v for k, v in os.environ.items() if k not in ('MNG_REPO', 'PYTHONPATH')}
        alone = subprocess.run(command, env=env, cwd=self.root, capture_output=True, text=True)
        self.assertNotEqual(alone.returncode, 0)
        self.assertIn('run games/totk/scripts/make_mod_manifest.py of the source folder', alone.stderr)
        self.assertFalse((self.mods / 'manifest.tsv').exists())
        built = subprocess.run(command, env={**env, 'MNG_REPO': str(ROOT)}, cwd=self.root, capture_output=True, text=True)
        self.assertEqual((built.returncode, len(self.merged())), (0, 3), built.stderr)

    def test_the_mods_page_says_when_to_apply_again(self):
        def stale():
            return mod_tools.recheck(ROOT, self.app, 'v143', self.mods)
        self.add_mod()
        self.apply()
        self.assertFalse(stale())
        self.install_pack()
        self.assertTrue(stale(), 'a pack was installed after the mods were applied')
        self.apply()
        self.assertFalse(stale())
        self.install_pack('second', longer=900)
        self.assertTrue(stale(), 'another pack')
        self.apply()
        self.assertFalse(stale())
        (self.data / 'texture-pack-path.txt').unlink()
        self.assertTrue(stale(), 'the pack is gone')


@unittest.skipUnless(sys.platform == 'darwin' and handles.compiler(), "needs a Mac's compiler and CoreFoundation")
class TheGame(Case):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        (folder / 'stubs.c').write_text(test_start_notice.STUBS)
        for header, text in handles.GENERATED.items():
            (folder / header).write_text(text)
        flags = ['-DGAME_TOTK_RT=1', *handles.TOTK_GAMES['totk 1.4.3'], *handles.includes(ROOT / 'games/totk'), f'-I{folder}']
        source = ROOT / 'games/totk/runtime/romfs.c'
        cls.program, problem = handles.build(folder, 'test', [(ROOT / 'tests/texture_pack_with_mods.c', [f'-DHANDLE_SOURCE="{source}"']),
                                                              (folder / 'stubs.c', [])], flags, ['-framework', 'CoreFoundation'])
        if not cls.program:
            raise AssertionError(problem)

    def game(self, pack=True, mods=True, language='en', **env):
        """What the game serves each file from, or why its start ended and what the player reads."""
        env = dict(TEST_SETTINGS=str(self.data), TOTK_ROMFS_PATCHES='0', TOTK_ROMFS_MODS=str(self.mods) if mods else '0',
                   TOTK_SLOT_OWNER='user', TOTK_UI_LANG=language, **({'TOTK_TEXTURE_PACK': '1'} if pack else {}), **env)
        ran = subprocess.run([self.program, self.romfs, TABLE, A, B, C, NEW + '.zs', HEAPDEF], env=env, capture_output=True,
                             text=True, timeout=60)
        self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
        self.log = ran.stderr
        return dict(line.split('\t', 1) for line in ran.stdout.splitlines())

    def test_both_at_once(self):
        pack = self.install_pack()
        self.add_mod()
        self.apply()
        self.assertEqual(self.game(), {
            TABLE: f'{self.mods}/.texture-pack/{TABLE}', A: f'{pack}/{A}', B: f'{self.mods}/{B}', C: f'{self.mods}/{C}',
            NEW + '.zs': f'{self.mods}/{NEW}.zs', HEAPDEF: f'{pack}/heap-default/{HEAPDEF}'})

    def test_one_without_the_other(self):
        pack = self.install_pack()
        self.add_mod()
        self.apply()
        without = self.game(pack=False)
        self.assertEqual([without[n] for n in (TABLE, A, B, HEAPDEF)], [f'{self.mods}/{TABLE}', 'original', f'{self.mods}/{B}', 'original'])
        without = self.game(mods=False)
        self.assertEqual([without[n] for n in (TABLE, A, B, C)], [f'{pack}/{TABLE}', f'{pack}/{A}', f'{pack}/{B}', 'original'])
        (self.mods / TABLE).unlink()                 # mods that need no size table of their own
        self.apply()
        both = self.game()
        self.assertEqual([both[n] for n in (TABLE, A, B, C)], [f'{pack}/{TABLE}', f'{pack}/{A}', f'{self.mods}/{B}', f'{self.mods}/{C}'])

    def test_tables_not_merged_yet(self):
        """The mods were applied before the pack was there, or before another one: the start ends, and says what helps."""
        self.add_mod()
        self.apply()
        for name in ('installed', 'second'):
            self.install_pack(name, longer=500 if name == 'installed' else 900)
            for language, words in (('en', 'click Apply mods again'), ('zh', '再点一次“应用模组”')):
                ended = self.game(language=language)
                self.assertIn('resource size table', ended['ended'])
                self.assertIn('apply the mods again', ended['ended'])
                self.assertIn(words, ended['notice'])
            self.apply()
            self.assertEqual(self.game()[TABLE], f'{self.mods}/.texture-pack/{TABLE}')
        merged = self.root / 'merged'                # an old merge beside mods whose own table is another one now
        shutil.copytree(self.mods / '.texture-pack', merged)
        put(self.mods, TABLE, table({**STOCK, 'Pack/C.pack': 9500, NEW: 77}))
        self.apply()
        shutil.rmtree(self.mods / '.texture-pack')
        shutil.move(merged, self.mods / '.texture-pack')
        self.assertIn('changed since the two were merged', self.game()['ended'])

    def test_applying_on_the_mods_page_is_what_helps(self):
        """The notice asks for it, and with report 1333 it wrote the same table again: the page's own steps, then the game."""
        def page(action, **args):
            answer = tabs.call('mods', action, self.app, args, home=self.home)
            self.assertTrue(answer['ok'], answer)
            return answer['result']
        self.add_mod(self.root / 'mod/romfs')
        [mod] = page('add', path=str(self.root / 'mod'))['mods']
        page('enable', mod=mod['id'], on=True)
        self.assertTrue(page('apply')['ok'])
        self.assertEqual(page('state')['changed'], '')
        pack = self.install_pack()
        self.assertEqual(page('state')['changed'], tab_mods.say('changed.totk'))
        self.assertIn('click Apply mods again', self.game()['notice'])
        applied = page('apply')
        self.assertEqual((applied['ok'], applied['state']['changed']), (True, ''), applied)
        self.assertEqual([self.game()[n] for n in (TABLE, A, B)],
                         [f'{self.mods}/.texture-pack/{TABLE}', f'{pack}/{A}', f'{self.mods}/{B}'])

    def test_an_end_over_the_pack_is_told_as_the_packs(self):
        self.add_mod()
        self.apply()
        ended = self.game()
        self.assertIn('no installed pack path', ended['ended'])
        self.assertIn('texture pack', ended['notice'])
        pack = self.install_pack()
        self.apply()
        shutil.move(pack, self.root / 'away')
        ended = self.game(language='zh')
        self.assertIn('manifest missing', ended['ended'])
        self.assertTrue('材质包' in ended['notice'] and str(pack) in ended['notice'], ended)
        shutil.move(self.root / 'away', pack)
        put(pack, A, b'short')
        self.assertIn('texture pack', self.game()['notice'])
        put(pack, A, b'P' * 510)
        shutil.move(pack / 'heap-default', self.root / 'heap')
        ended = self.game()
        self.assertTrue('missing' in ended['ended'] and 'texture pack' in ended['notice'], ended)
        shutil.move(self.root / 'heap', pack / 'heap-default')
        self.assertNotIn('ended', self.game())
        put(self.mods, C, b'short')
        self.assertIn('your mods', self.game()['notice'], 'an end over the mods is still told as theirs')

    def test_many_shared_textures_are_one_line_of_the_log(self):
        self.install_pack(textures=(A, B, *MANY))
        self.add_mod()
        for name in MANY:
            put(self.mods, name, b'the mod\'s')
        self.apply()
        self.assertEqual(self.game()[B], f'{self.mods}/{B}')
        self.assertIn(f"42 files from {self.mods} replace the texture pack's", self.log)   # B, the 40 and the size table
        self.assertLess(len(self.log.splitlines()), 40, self.log)


if __name__ == '__main__':
    unittest.main()
