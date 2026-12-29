"""Tears of the Kingdom with a texture pack and mods at once (crash report 1333, 2026-12-22).

A texture pack (scripts/install_texture_pack.py, TOTK_TEXTURE_PACK=1) brings the game's resource size table with the sizes
of its textures, and a mod that changes files brings one with theirs. The game reads one table, so a player with both had a
game that ended after six seconds with "two overlays replace the same file", and applying the mods again, which the notice
on the screen asks for, wrote the same table. scripts/make_mod_manifest.py now merges the two (each record at its larger
size, as the Mods page merges the tables of several mods, #2510) into <mods>/.texture-pack, and runtime/romfs.c reads that
one while both are on. A texture both replace is the mod's.

The heap table (System/HeapSize) is another one the game reads one of, and the pack always brings its own: mods that need
heap sizes too (test_mod_heap_tables.py: a table of their own, or more fonts) ended the start until 2026-12-23. The two's
are merged into <mods>/.texture-pack/heap.

Synthetic tables, textures and RomFS; the game's side is the game's own romfs.c, built here."""
import hashlib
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
from make_mod_manifest import HEAPDEF, heap_sizes, installed_pack  # noqa: E402
from texture_pack_tables import HEAPDEF_OUNCE      # noqa: E402
from test_mod_heap_tables import DICTIONARY, fonts   # noqa: E402
from test_mod_manifest import fake_romfs, run, sarc   # noqa: E402
from test_texture_pack_install import heap         # noqa: E402
from tools.builder import mod_tools, restbl_merge  # noqa: E402
from tools.builder_jobs import tab_mods, tabs      # noqa: E402

TABLE = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
A, B, C = 'TexToGo/A.txtg', 'TexToGo/B.txtg', 'Pack/C.pack.zs'
NEW = 'Pack/New.pack'                              # a file a mod adds, by the name its record has
MANY = [f'TexToGo/Many_{i:02}.txtg' for i in range(40)]
STOCK = {A: 1000, B: 2000, 'Pack/C.pack': 3000, **{name: 1000 for name in MANY}}
FONT = 'Font/Font.Nin_NX_NVN.bfarc.zs'
HEAPS = dict(TextureHeap=100, Graphics=200, DynamicTextureAllocatorMem=110, RSDB=300, UI=45688)
OUTPUT, GROWTH = '2560x1440', 50                   # an output size that needs bigger heaps, and by how much


def on_canvas(sizes):
    return {name: size + GROWTH * (name in ('Graphics', 'DynamicTextureAllocatorMem')) for name, size in sizes.items()}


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
                                {HEAPDEF: zstd.compress(heap(HEAPS)), FONT: fonts(4),
                                 'Pack/ZsDic.pack.zs': zstd.compress(sarc({'zs.zsdic': DICTIONARY.dict_content})),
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
        self.overlays = self.romfs.parent / 'romfs-patches-out'
        self.build_overlay()

    def build_overlay(self, sizes=HEAPS):
        """The app's own heap table for OUTPUT, as a build makes it."""
        raw, original = zstd.compress(heap(on_canvas(sizes))), zstd.compress(heap(HEAPS))
        put(self.overlays / OUTPUT, HEAPDEF, raw)
        (self.overlays / OUTPUT / 'manifest.tsv').write_text(
            '\t'.join((HEAPDEF, str(len(raw)), *(hashlib.sha256(b).hexdigest() for b in (raw, original)))) + '\n')

    def install_pack(self, name='installed', longer=500, textures=(A, B), room=1000):
        """The texture pack, installed as the guide says: `textures`, each `longer` bytes longer than the game's, and a heap of
        `room` KiB for them."""
        source = self.root / f'{name}-source'
        put(source, HEAPDEF, zstd.compress(heap(dict(TextureHeap=room, Graphics=200, DynamicTextureAllocatorMem=110))))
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

    def add_heap_mod(self):
        """A mod that needs heap sizes of its own: a bigger heap, and fonts that need a bigger "UI" heap."""
        put(self.mods, HEAPDEF, zstd.compress(heap({**HEAPS, 'RSDB': 900})))
        put(self.mods, FONT, fonts(12))

    def heaps(self, folder):
        return heap_sizes(zstd.decompress((folder / HEAPDEF).read_bytes()))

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

    def test_one_heap_table_with_the_sizes_of_both(self):
        pack = self.install_pack()
        self.add_heap_mod()
        self.assertIn(f'{HEAPDEF}: this one and the texture pack\'s', self.apply())
        both = {**HEAPS, 'TextureHeap': 1000, 'RSDB': 900, 'UI': 45688 + 1024}
        held = self.mods / '.texture-pack/heap'
        for folder, sizes in (('heap-default', both), (f'romfs-patches-out/{OUTPUT}', on_canvas(both))):
            self.assertEqual(self.heaps(held / folder), sizes)
            self.assertEqual((held / folder / 'app-manifest.tsv').read_bytes(), (pack / folder / 'manifest.tsv').read_bytes())
            self.assertEqual(self.heaps(self.mods / '.heap' / folder)['TextureHeap'], 100, 'the game without the pack reads .heap')
        self.assertEqual(len(self.merged()), 6, 'no size table: these mods bring none')
        self.add_mod()
        self.apply()
        self.assertEqual(len(self.merged()), 9)

    def test_a_pack_whose_heap_table_is_not_the_mods_games(self):
        self.add_heap_mod()
        pack = self.install_pack()
        put(pack / 'heap-default', HEAPDEF, zstd.compress(heap(HEAPS)))
        result = run(self.mods, '--app', self.app, '--version', 'v143')
        self.assertIn('install the texture pack again', result.stderr)
        self.assertFalse((self.mods / 'manifest.tsv').exists())
        pack = self.install_pack('second')
        for manifest in pack.rglob('manifest.tsv'):          # made for another version of the game
            manifest.write_text(''.join(line.rsplit('\t', 1)[0] + '\t' + '0' * 64 + '\n' for line in
                                        manifest.read_text().splitlines()))
        self.apply()
        self.assertEqual(self.merged(), [])
        self.assertFalse(mod_tools.recheck(ROOT, self.app, 'v143', self.mods))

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

    def test_the_mods_page_says_when_the_heap_tables_need_it(self):
        def stale():
            return mod_tools.recheck(ROOT, self.app, 'v143', self.mods)
        self.add_heap_mod()
        self.apply()
        self.assertFalse(stale())
        for name, room in (('installed', 1000), ('second', 3000)):
            self.install_pack(name, room=room)
            self.assertTrue(stale(), name)
            self.apply()
            self.assertFalse(stale(), name)
        shutil.move(self.root / 'second', self.root / 'away')
        self.assertFalse(stale(), 'nothing changed: only the disk is away')
        shutil.move(self.root / 'away', self.root / 'second')
        shutil.rmtree(self.mods / '.texture-pack')
        self.assertTrue(stale(), 'mods applied before the two could be merged')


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

    def game(self, pack=True, mods=True, language='en', output=None):
        """What the game serves each file from, or why its start ended and what the player reads."""
        env = dict(TEST_SETTINGS=str(self.data), TOTK_ROMFS_PATCHES='0', TOTK_ROMFS_MODS=str(self.mods) if mods else '0',
                   TOTK_ROMFS_PATCHES_OUT=str(self.overlays), TOTK_SLOT_OWNER='user', TOTK_UI_LANG=language,
                   **({'TOTK_TEXTURE_PACK': '1'} if pack else {}), **({'TEST_OUTPUT': output} if output else {}))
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

    def test_the_heap_table_of_every_choice(self):
        pack = self.install_pack()
        self.add_heap_mod()
        self.apply()
        for output, folder in ((None, 'heap-default'), (OUTPUT, f'romfs-patches-out/{OUTPUT}')):
            with self.subTest(output=output):
                read = {(p, m): self.game(pack=p, mods=m, output=output)[HEAPDEF] for p in (False, True) for m in (False, True)}
                self.assertEqual(read, {
                    (False, False): f'{self.overlays}/{OUTPUT}/{HEAPDEF}' if output else 'original',
                    (False, True): f'{self.mods}/.heap/{folder}/{HEAPDEF}',
                    (True, False): f'{pack}/{folder}/{HEAPDEF}',
                    (True, True): f'{self.mods}/.texture-pack/heap/{folder}/{HEAPDEF}'})
        (self.overlays / OUTPUT).rename(self.overlays / f'{OUTPUT}-scene-3840x2160')
        self.assertEqual(self.game(pack=False, mods=False, output=f'{OUTPUT}-scene-3840x2160')[HEAPDEF],
                         f'{self.overlays}/{OUTPUT}-scene-3840x2160/{HEAPDEF}')
        self.assertIn('the mods\' heap table for this output / scene size is missing',
                      self.game(pack=False, output=f'{OUTPUT}-scene-3840x2160')['ended'])

    def test_heap_tables_of_mods_applied_before(self):
        """Before another build of the app, before the pack was there, or before another one: the start says what helps."""
        def ended(output=OUTPUT, **choice):
            said = self.game(output=output, **choice)
            self.assertIn('apply the mods again', said.get('ended', 'the game started'))
            self.assertIn('click Apply mods again', said['notice'])
            return said['ended']
        self.add_heap_mod()
        self.apply()
        self.build_overlay({**HEAPS, 'Graphics': 250})
        self.assertIn('another build of this app', ended(pack=False))
        self.assertNotIn('ended', self.game(pack=False), 'the game\'s own size has no overlay')
        self.apply()
        self.assertNotIn('ended', self.game(pack=False, output=OUTPUT))
        for name, room, why in (('installed', 1000, 'is missing'), ('second', 3000, 'another texture pack')):
            self.install_pack(name, room=room)
            for output in (OUTPUT, None):
                self.assertIn(why, ended(output))
            self.apply()
            self.assertNotIn('ended', self.game(output=OUTPUT))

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


@unittest.skipUnless(sys.platform == 'darwin' and handles.compiler(), "needs a Mac's compiler and CoreFoundation")
class TheTk2Game(unittest.TestCase):
    """Tears of the Kingdom NS2 (GAME_TOTK2) texture pack installation, mod merging, and romfs.c overlay mounting."""

    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        (folder / 'stubs.c').write_text(test_start_notice.STUBS)
        for header, text in handles.GENERATED.items():
            (folder / header).write_text(text)
        flags = ['-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1', *handles.includes(ROOT / 'games/totk'), f'-I{folder}']
        source = ROOT / 'games/totk/runtime/romfs.c'
        cls.program, problem = handles.build(folder, 'test-tk2',
                                             [(ROOT / 'tests/texture_pack_with_mods.c', [f'-DHANDLE_SOURCE="{source}"']),
                                              (folder / 'stubs.c', [])], flags, ['-framework', 'CoreFoundation'])
        if not cls.program:
            raise AssertionError(problem)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.app = self.root / 'Tears of the Kingdom NS2.app'
        self.table = 'System/Resource/ResourceSizeTable.Product.143.Nin_Ounce_NVN2.rsizetable.zs'
        self.nx_table = TABLE
        self.ounce_heaps = dict(TextureHeap=4587520, Graphics=403456, DynamicTextureAllocatorMem=212992,
                                NvInitializeGraphics=0, ReservedByFramework=34816, RSDB=300, UI=51832, **{'草': 9318})
        self.nx_heaps = dict(TextureHeap=506880, Graphics=201728, DynamicTextureAllocatorMem=113664,
                             NvInitializeGraphics=16384, ReservedByFramework=43008, RSDB=300, UI=45688, **{'草': 9318})
        self.romfs = fake_romfs(self.app / 'Contents/Resources/totk/extracted/tk2/romfs', {
            HEAPDEF: zstd.compress(heap(self.nx_heaps)),
            HEAPDEF_OUNCE: zstd.compress(heap(self.ounce_heaps)),
            self.nx_table: table(STOCK),
            self.table: table(STOCK),
            A: b'a' * 10, B: b'b' * 10, C: b'original c',
        })
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.totk2'}))
        self.home = self.root / 'home'
        home = patch.dict(os.environ, HOME=str(self.home), MNG_LANG='en')
        home.start()
        self.addCleanup(home.stop)
        self.mods = mod_folder.mods_folder('tk2')
        self.data = self.mods.parents[1]
        self.mods.mkdir(parents=True)
        self.overlays = self.romfs.parent / 'romfs-patches-out'
        orig_zs = zstd.compress(heap(self.ounce_heaps))
        for mode, extra in (('3840x2160', 536576), ('5120x2880', 1126400)):
            grown = {**self.ounce_heaps, 'Graphics': self.ounce_heaps['Graphics'] + extra,
                     'DynamicTextureAllocatorMem': self.ounce_heaps['DynamicTextureAllocatorMem'] + extra}
            raw = zstd.compress(heap(grown))
            put(self.overlays / mode, HEAPDEF_OUNCE, raw)
            (self.overlays / mode / 'manifest.tsv').write_text(
                '\t'.join((HEAPDEF_OUNCE, str(len(raw)), *(hashlib.sha256(b).hexdigest() for b in (raw, orig_zs)))) + '\n')

    def game(self, pack=True, mods=True, output=None):
        env = dict(TEST_SETTINGS=str(self.data), TOTK_ROMFS_PATCHES='0', TOTK_ROMFS_MODS=str(self.mods) if mods else '0',
                   TOTK_ROMFS_PATCHES_OUT=str(self.overlays), TOTK_SLOT_OWNER='user', TOTK_UI_LANG='en',
                   **({'TOTK_TEXTURE_PACK': '1'} if pack else {}), **({'TEST_OUTPUT': output} if output else {}))
        ran = subprocess.run([self.program, self.romfs, self.table, A, B, C, HEAPDEF_OUNCE], env=env,
                             capture_output=True, text=True, timeout=60)
        self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
        self.log = ran.stderr
        return dict(line.split('\t', 1) for line in ran.stdout.splitlines())

    def test_tk2_pack_mounts_overlays_and_merges_with_mods(self):
        source = self.root / 'hd-source'
        put(source, HEAPDEF, zstd.compress(heap({**self.nx_heaps, 'TextureHeap': 3925880, '草': 19318})))
        for texture in (A, B):
            put(source, texture, b'P' * 510)
        pack = self.root / 'installed-tk2'
        prepare(source, self.app, 'tk2', pack)
        (self.data / 'texture-pack-path.txt').write_text(f'{pack}\n')
        self.assertEqual(installed_pack('tk2'), pack)
        self.assertIsNone(installed_pack('v143'))

        # Pack alone: heap-default, 3840x2160, and 5120x2880 overlays all resolve to the pack's Ounce HeapDef
        self.assertEqual(self.game(pack=True, mods=False), {
            self.table: f'{pack}/{self.table}', A: f'{pack}/{A}', B: f'{pack}/{B}', C: 'original',
            HEAPDEF_OUNCE: f'{pack}/heap-default/{HEAPDEF_OUNCE}'})
        self.assertIn('NS2 memory layout', self.log)
        for mode in ('3840x2160', '5120x2880'):
            self.assertEqual(self.game(pack=True, mods=False, output=mode)[HEAPDEF_OUNCE],
                             f'{pack}/romfs-patches-out/{mode}/{HEAPDEF_OUNCE}')
        # Pack disabled: stock resources & app overlays
        self.assertEqual(self.game(pack=False, mods=False, output='3840x2160')[HEAPDEF_OUNCE],
                         f'{self.overlays}/3840x2160/{HEAPDEF_OUNCE}')

        # Mods + pack: Ounce ResourceSizeTable & Ounce HeapDef merge cleanly into .texture-pack/
        put(self.mods, B, b'mod b')
        put(self.mods, C, b'mod c')
        put(self.mods, self.table, table({**STOCK, 'Pack/C.pack': 9000}))
        put(self.mods, HEAPDEF_OUNCE, zstd.compress(heap({**self.ounce_heaps, 'RSDB': 900})))
        applied = run(self.mods, '--app', self.app, '--version', 'tk2')
        self.assertEqual(applied.returncode, 0, applied.stderr)
        self.assertFalse(mod_tools.recheck(ROOT, self.app, 'tk2', self.mods))
        self.assertEqual(self.game(pack=True, mods=True, output='3840x2160'), {
            self.table: f'{self.mods}/.texture-pack/{self.table}',
            A: f'{pack}/{A}', B: f'{self.mods}/{B}', C: f'{self.mods}/{C}',
            HEAPDEF_OUNCE: f'{self.mods}/.texture-pack/heap/romfs-patches-out/3840x2160/{HEAPDEF_OUNCE}'})
        merged_4k = heap_sizes(zstd.decompress(
            (self.mods / '.texture-pack/heap/romfs-patches-out/3840x2160' / HEAPDEF_OUNCE).read_bytes()))
        self.assertEqual(merged_4k['RSDB'], 900)
        self.assertEqual(merged_4k['草'], 19318)
        self.assertEqual(merged_4k['Graphics'], 403456 + 536576)
        self.assertEqual(merged_4k['NvInitializeGraphics'], 0)
        self.assertEqual(tab_mods.say('changed.tk2'), tab_mods.say('changed.totk'))

    def test_tk2_rejects_nx_only_texture_pack_and_nx_only_heap_overlay(self):
        # Build a genuine Switch 1 v143 installed pack whose .txtg and NX tables match tk2 RomFS originals
        v143_app = self.root / 'Tears of the Kingdom.app'
        v143_romfs = fake_romfs(v143_app / 'Contents/Resources/totk/extracted/v143/romfs', {
            HEAPDEF: zstd.compress(heap(self.nx_heaps)),
            self.nx_table: table(STOCK),
            A: b'a' * 10, B: b'b' * 10, C: b'original c',
        })
        orig_nx = zstd.compress(heap(self.nx_heaps))
        grown_nx = zstd.compress(heap({**self.nx_heaps, 'Graphics': self.nx_heaps['Graphics'] + 50,
                                       'DynamicTextureAllocatorMem': self.nx_heaps['DynamicTextureAllocatorMem'] + 50}))
        put(v143_romfs.parent / 'romfs-patches-out/3840x2160', HEAPDEF, grown_nx)
        (v143_romfs.parent / 'romfs-patches-out/3840x2160/manifest.tsv').write_text(
            '\t'.join((HEAPDEF, str(len(grown_nx)), *(hashlib.sha256(b).hexdigest() for b in (grown_nx, orig_nx)))) + '\n')
        source = self.root / 'v143-pack-source'
        put(source, HEAPDEF, zstd.compress(heap({**self.nx_heaps, 'TextureHeap': 3925880, '草': 19318})))
        put(source, A, b'P' * 510)
        nx_pack = self.root / 'installed-v143'
        prepare(source, v143_app, 'v143', nx_pack)

        # Pointing GAME_TOTK2 at the v143 NX-only pack must fail cleanly instead of mounting stock Ounce tables
        (self.data / 'texture-pack-path.txt').write_text(f'{nx_pack}\n')
        for mode in (None, '3840x2160'):
            with self.subTest(case='nx_only_pack', output=mode):
                ended = self.game(pack=True, mods=False, output=mode)
                self.assertIn('missing Ounce resource size table', ended.get('ended', ''))
                self.assertIn('texture pack', ended.get('notice', ''))

        # A pack with Ounce RESTBL in its base manifest but NX-only HeapDef in heap-default / 3840x2160 must fail too
        tk2_pack = self.root / 'installed-tk2-bad-heap'
        prepare(source, self.app, 'tk2', tk2_pack)
        shutil.copytree(nx_pack / 'heap-default', tk2_pack / 'heap-default', dirs_exist_ok=True)
        (tk2_pack / 'heap-default' / HEAPDEF_OUNCE).unlink()
        shutil.copytree(nx_pack / 'romfs-patches-out/3840x2160', tk2_pack / 'romfs-patches-out/3840x2160', dirs_exist_ok=True)
        (tk2_pack / 'romfs-patches-out/3840x2160' / HEAPDEF_OUNCE).unlink()
        (self.data / 'texture-pack-path.txt').write_text(f'{tk2_pack}\n')
        for mode in (None, '3840x2160'):
            with self.subTest(case='nx_only_heap_overlay', output=mode):
                ended = self.game(pack=True, mods=False, output=mode)
                self.assertIn('missing Ounce HeapDef', ended.get('ended', ''))
                self.assertIn('texture pack', ended.get('notice', ''))


if __name__ == '__main__':
    unittest.main()
