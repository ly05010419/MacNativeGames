"""BCML packages (.bnp) and plain mods for Breath of the Wild merged with the player's files (tools/builder/mod_botw.py,
botw_formats.py; user 2026-12-05 chose "a": our own MIT merger). A fake built app whose RomFS holds made-up files in the
game's formats (written by botw_formats: a pack with a nested actor pack, a loose actor pack with a parameter file, a
model, a resource size table); the packages are real 7z archives made with the system's tar. Nothing from the game."""
import json
import math
from pathlib import Path
import subprocess
import zlib

from test_builder_mods_botw import Base
from test_mod_manifest import fake_romfs
from tools.builder import botw_formats as F, mod_add, mod_botw, mod_find, mod_library
from tools.builder_jobs import tab_mods

GAME = '01007EF00011E000/romfs'


def param(value):
    return (2, int(value).to_bytes(4, 'little'))          # an int parameter


def aamp(objects):
    """An AAMP file: param_root with one object per name, its int parameters by name."""
    root = F.PList({}, {F.name_hash(o): F.PObject({F.name_hash(k): param(v) for k, v in ps.items()})
                        for o, ps in objects.items()})
    return F.aamp_write(F.Aamp(root))


def sarc(files, compress=False):
    raw = F.sarc_write(F.Sarc(dict(files), {n: 4 for n in files}))
    return F.yaz0_compress(raw) if compress else raw


PARAMS = aamp({'General': {'Life': 10, 'Speed': 3}})
HERO = sarc({'Actor/Physics/Hero.bphysics': b'hero physics', 'Model/Hero.txt': b'hero model'}, compress=True)
TITLE = sarc({'Actor/Pack/Hero.sbactorpack': HERO, 'Model/Keep.bin': b'kept by every merge', 'New/OnlyIn190.bin': b'190'})
ARMOR = sarc({'Actor/GeneralParamList/Armor.bgparamlist': PARAMS, 'Actor/ModelList/Armor.bmodellist': b'models'}, True)
MODEL = F.yaz0_compress(b'armor model' * 10)
SIZES = {'Model/Armor.bfres': 400, 'Actor/GeneralParamList/Armor.bgparamlist': 300, 'Actor/Pack/Armor.bactorpack': 900,
         'Model/Keep.bin': 77, 'Model/Hero.txt': 50}


def table(sizes):
    t = F.Rstb()
    for path, size in sizes.items():
        t.set(path, size)
    return F.yaz0_compress(F.rstb_write(t))


GAME_FILES = {'Pack/TitleBG.pack': TITLE, 'Actor/Pack/Armor.sbactorpack': ARMOR, 'Model/Armor.sbfres': MODEL,
              mod_botw.RSTB_PATH: table(SIZES)}


def diff_log(changes):
    """A deepmerge.aamp as BCML writes it: FileTable of paths, one list per path (named by its CRC32)."""
    root = F.PList()
    files = F.PObject()
    for k, (path, objects) in enumerate(changes.items()):
        files.params[F.name_hash(f'File{k}')] = (20, path.encode())
        root.lists[F.name_hash(path)] = F.aamp_read(aamp(objects)).root
    root.objects[F.name_hash('FileTable')] = files
    return F.aamp_write(F.Aamp(root))


class PackageBase(Base):
    """A fake 1.9.0 app with FILES in its RomFS, the library, and .bnp packages made with tar (no tests here)."""
    FILES = GAME_FILES

    def setUp(self):
        super().setUp()
        app = self.tmp / 'Breath of the Wild 1.9.app'
        fake_romfs(app / 'Contents/Resources/totk/extracted/botw190/romfs', self.FILES)
        self.app = app
        self.load = self.data / 'BotW/mods/botw190'
        self.library = mod_library.open_library(self.data / 'BotW', 'botw190', self.load)

    def package(self, name, files, logs=None, info=None, options=None, dlc=False):
        """A .bnp (7z) of files under 01007EF00011E000/romfs, logs/, info.json and options/<folder>/."""
        root = self.tmp / 'made' / name
        for path, data in files.items():
            (root / GAME / path).parent.mkdir(parents=True, exist_ok=True)
            (root / GAME / path).write_bytes(data)
        (root / 'logs').mkdir(parents=True, exist_ok=True)
        for log, data in (logs or {}).items():
            (root / 'logs' / log).write_bytes(data if isinstance(data, bytes) else json.dumps(data).encode())
        for folder, payload in (options or {}).items():
            for path, data in payload.items():
                (root / 'options' / folder / GAME / path).parent.mkdir(parents=True, exist_ok=True)
                (root / 'options' / folder / GAME / path).write_bytes(data)
        if dlc:
            (root / '01007EF00011F001/romfs/Pack').mkdir(parents=True)
            (root / '01007EF00011F001/romfs/Pack/AocMainField.pack').write_bytes(b'dlc')
        (root / 'info.json').write_text(json.dumps(info or {'name': name, 'platform': 'switch', 'options': {}}))
        bnp = self.tmp / f'{name}.bnp'
        subprocess.run(['tar', '--format', '7zip', '-cf', str(bnp), '-C', str(root), *sorted(p.name for p in root.iterdir())],
                       check=True)                                  # names as BCML's: no './' in front
        return bnp

    def add(self, source):
        return mod_add.add(self.runner, Path(__file__).resolve().parents[1], self.app, 'botw190', self.library, source)

    def refused(self, source):
        with self.assertRaises(mod_find.Refused) as caught:
            self.add(source)
        self.assertEqual(self.library.state['order'], [])
        self.assertEqual([p.name for p in self.library.root.iterdir() if not p.name.startswith('.')
                          and p.name != mod_library.STATE], [])
        return caught.exception

    def romfs(self, mod_id):
        return self.library.path(mod_id) / 'romfs'


class Packages(PackageBase):
    def test_a_package_merged_with_the_game(self):
        """BCML's stripped pack, a parameter change to a file the package left out, the size log (0 removes the entry),
        and the author's default options: merged into the player's own files."""
        stripped = sarc({'Actor/Pack/Hero.sbactorpack': sarc({'Model/Hero.txt': b'linkle model, longer'}, True)})
        path = f'{GAME}/Actor/Pack/Armor.sbactorpack//Actor/GeneralParamList/Armor.bgparamlist'
        info = {'name': 'Linkle', 'platform': 'switch', 'options': {
            'multi': [{'name': 'Bow', 'folder': 'Bow', 'default': True}, {'name': 'Pj', 'folder': 'Pj', 'default': False}],
            'single': [{'name': 'Hair', 'required': True, 'options': [{'folder': 'Long'}, {'folder': 'Short'}]}]}}
        bnp = self.package('Linkle', {'Pack/TitleBG.pack': stripped, 'Model/Armor.sbfres': F.yaz0_compress(b'L' * 900)},
                           {'rstb.json': {'Model/Armor.bfres': 5000, 'Actor/GeneralParamList/Armor.bgparamlist': 0},
                            'deepmerge.aamp': diff_log({path: {'General': {'Life': 99}}}), 'packs.json': {}},
                           info, {'Bow': {'Model/Bow.bin': b'bow'}, 'Pj': {'Model/Pj.bin': b'pj'},
                                  'Long': {'Model/Long.bin': b'long'}, 'Short': {'Model/Short.bin': b'short'}})
        [mod_id] = self.add(bnp)
        self.assertEqual(self.library.state['notes'][mod_id], ['bnp_merged', 'bnp_options'])
        self.assertTrue(mod_library.validation(self.library, mod_id).valid)
        romfs = self.romfs(mod_id)
        title = F.sarc_read((romfs / 'Pack/TitleBG.pack').read_bytes()).files
        self.assertEqual((title['Model/Keep.bin'], title['New/OnlyIn190.bin']), (b'kept by every merge', b'190'))
        hero = F.sarc_read(F.yaz0_decompress(title['Actor/Pack/Hero.sbactorpack'])).files
        self.assertEqual(hero, {'Actor/Physics/Hero.bphysics': b'hero physics', 'Model/Hero.txt': b'linkle model, longer'})
        armor = F.sarc_read(F.yaz0_decompress((romfs / 'Actor/Pack/Armor.sbactorpack').read_bytes())).files
        general = F.aamp_read(armor['Actor/GeneralParamList/Armor.bgparamlist']).root.objects[F.name_hash('General')]
        self.assertEqual((general.params[F.name_hash('Life')], general.params[F.name_hash('Speed')]), (param(99), param(3)))
        self.assertEqual(armor['Actor/ModelList/Armor.bmodellist'], b'models')
        self.assertEqual(sorted(p.name for p in (romfs / 'Model').iterdir()), ['Armor.sbfres', 'Bow.bin', 'Long.bin'])
        sizes = F.rstb_read((romfs / mod_botw.RSTB_PATH).read_bytes())
        self.assertEqual(sizes.get('Model/Armor.bfres'), 5000)                         # the log's
        self.assertIsNone(sizes.get('Actor/GeneralParamList/Armor.bgparamlist'))      # logged 0: removed
        self.assertEqual(sizes.get('Model/Hero.txt'), math.ceil(50 * 20 / 10))        # grew: scaled
        self.assertEqual((sizes.get('Model/Keep.bin'), sizes.get('Actor/Pack/Armor.bactorpack') >= 900), (77, True))
        self.assertTrue((self.library.path(mod_id) / 'source/info.json').is_file())   # kept for Apply's merge

    def test_what_is_not_merged_yet_is_refused_in_words(self):
        bnp = self.package('Quests', {'Model/Armor.sbfres': b'x'}, {'quests.yml': b'Quest1: {Name: a}\n'})
        refused = self.refused(bnp)
        self.assertEqual((refused.reason, refused.detail), ('bnp_not_yet', 'quests.yml'))
        self.assertIn('quests.yml', tab_mods.say('refused.bnp_not_yet', detail=refused.detail))
        wiiu = self.package('WiiU', {'Model/Armor.sbfres': b'z'}, info={'platform': 'wiiu'})
        self.assertEqual(self.refused(wiiu).reason, 'bnp_failed')
        empty = self.package('Empty logs', {'Model/Armor.sbfres': b'y'}, {'texts.json': {}})
        self.assertEqual(len(self.add(empty)), 1)                                     # an empty log is nothing

    def test_a_package_in_a_zip_and_the_dlc_part(self):
        bnp = self.package('Wolf', {'Model/Armor.sbfres': b'wolf'}, dlc=True)
        holder = self.tmp / 'download'
        holder.mkdir()
        bnp.rename(holder / bnp.name)
        [mod_id] = self.add(holder)
        self.assertEqual(self.library.state['notes'][mod_id], ['bnp_merged', 'dlc_skipped'])
        self.assertEqual([p.relative_to(self.romfs(mod_id)).as_posix() for p in self.romfs(mod_id).rglob('*')
                          if p.is_file()], ['Model/Armor.sbfres'])
        two = self.tmp / 'two'
        two.mkdir()
        for name in ('One', 'Other'):
            made = self.package(name, {'Model/Armor.sbfres': name.encode()})
            made.rename(two / made.name)
        before = list(self.library.state['order'])
        with self.assertRaises(mod_find.Refused) as caught:
            self.add(two)
        self.assertEqual((caught.exception.reason, self.library.state['order']), ('several', before))

    def test_a_plain_mod_made_for_an_older_version(self):
        """A whole pack without this version's new file keeps it; a model that grew gets its size raised."""
        old_title = sarc({'Actor/Pack/Hero.sbactorpack': HERO, 'Model/Keep.bin': b'the mod changed this one'})
        source = self.tmp / 'Mipha'
        for path, data in {'Pack/TitleBG.pack': old_title, 'Model/Armor.sbfres': F.yaz0_compress(b'M' * 220)}.items():
            (source / 'romfs' / path).parent.mkdir(parents=True, exist_ok=True)
            (source / 'romfs' / path).write_bytes(data)
        [mod_id] = self.add(source)
        self.assertEqual(self.library.state['notes'][mod_id], ['botw_imported'])
        title = F.sarc_read((self.romfs(mod_id) / 'Pack/TitleBG.pack').read_bytes()).files
        self.assertEqual((title['Model/Keep.bin'], title['New/OnlyIn190.bin']), (b'the mod changed this one', b'190'))
        sizes = F.rstb_read((self.romfs(mod_id) / mod_botw.RSTB_PATH).read_bytes())
        self.assertEqual(sizes.get('Model/Armor.bfres'), math.ceil(400 * 220 / 110))
        self.assertTrue((self.library.path(mod_id) / 'source/romfs/Pack/TitleBG.pack').is_file())

    def test_apply_merges_two_mods_of_one_pack(self):
        """Two mods changing different files of one pack: both changes reach the load folder."""
        a = self.package('A', {'Pack/TitleBG.pack': sarc({'Model/Keep.bin': b'from A'})})
        b = self.package('B', {'Pack/TitleBG.pack': sarc({'New/OnlyIn190.bin': b'from B'})})
        ids = [*self.add(a), *self.add(b)]
        for mod_id in ids:
            mod_library.set_enabled(self.library, mod_id, True)
        from test_builder_mods_botw import BOTW
        result = mod_library.apply(Path(__file__).resolve().parents[1], BOTW, self.app, 'botw190', self.library, self.data)
        self.assertTrue(result.ok, result)
        title = F.sarc_read((self.load / 'Pack/TitleBG.pack').read_bytes()).files
        self.assertEqual((title['Model/Keep.bin'], title['New/OnlyIn190.bin']), (b'from A', b'from B'))
        self.assertFalse((self.library.root / mod_botw.APPLY).exists())


class Formats(Base):
    def test_sarc_keeps_alignment_and_files(self):
        archive = F.Sarc({'a.bin': b'1' * 5, 'b.bfres': b'2' * 7, 'c': b''}, {'a.bin': 4, 'b.bfres': 0x1000, 'c': 4})
        again = F.sarc_read(F.sarc_write(archive))
        self.assertEqual(again.files, archive.files)
        self.assertGreaterEqual(again.align['b.bfres'], 0x1000)

    def test_yaz0_and_the_size_table(self):
        data = bytes(range(256)) * 3 + b'tail'
        packed = F.yaz0_compress(data, 0x80)
        self.assertEqual((F.yaz0_decompress(packed), F.yaz0_size(packed), F.yaz0_alignment(packed)), (data, len(data), 0x80))
        self.assertEqual(F.yaz0_decompress(packed, 10), data[:10])
        t = F.Rstb({zlib.crc32(b'Model/A.bfres'): 10}, {'Two/Names.bxml': 20})
        self.assertEqual(F.rstb_read(F.rstb_write(t)), t)
        wiiu = b'RSTB' + (1).to_bytes(4, 'big') + (0).to_bytes(4, 'big') + bytes(8)
        self.assertRaises(F.FormatError, F.rstb_read, wiiu)          # a Wii U table: not this one's sizes
        self.assertEqual(F.canonical('Actor/Pack/X.sbactorpack'), 'Actor/Pack/X.bactorpack')
        self.assertEqual(F.canonical('Pack/TitleBG.pack'), 'Pack/TitleBG.pack')

    def test_aamp_round_trip_and_merge(self):
        base = F.aamp_read(aamp({'General': {'Life': 1, 'Speed': 2}, 'Other': {'X': 5}}))
        self.assertEqual(F.aamp_read(F.aamp_write(base)), base)
        merged = mod_botw.merge_params(base.root, F.aamp_read(aamp({'General': {'Life': 7}, 'New': {'Y': 1}})).root)
        self.assertEqual(merged.objects[F.name_hash('General')].params,
                         {F.name_hash('Life'): param(7), F.name_hash('Speed'): param(2)})
        self.assertIn(F.name_hash('New'), merged.objects)
        self.assertEqual(base.root.objects[F.name_hash('General')].params[F.name_hash('Life')], param(1))  # unchanged
