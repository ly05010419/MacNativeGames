"""NVN2 programs in Nintendo resources must survive packing without changing their runtime keys."""
import importlib.util
from pathlib import Path
import struct
import sys
import tempfile
import unittest

try:
    import compression.zstd as zstd
except ImportError:   # Python before 3.14
    zstd = None

SCRIPTS = Path(__file__).resolve().parents[1] / 'games/totk/scripts'
sys.path.insert(0, str(SCRIPTS))
spec = importlib.util.spec_from_file_location('ns2_corpus', SCRIPTS / 'ns2_shader_corpus.py')
corpus = importlib.util.module_from_spec(spec)
spec.loader.exec_module(corpus)


def bnsh(stage=1):
    data = bytearray(0x600)
    data[:8] = b'BNSH\0\0\0\0'
    struct.pack_into('<I', data, 0x1c, len(data))
    data[0x60:0x64] = b'grsc'
    struct.pack_into('<IQ', data, 0x7c, 1, 0x100)
    struct.pack_into('<Q', data, 0x110, 0x140)
    struct.pack_into('<Q', data, 0x148, 0x180)
    struct.pack_into('<QQII', data, 0x188, 0x200, 0x400, 0x100, 0xd8)
    data[0x200:0x208] = corpus.CTL_MAGIC + b'\xc9\0\0\0'
    struct.pack_into('<I', data, 0x230, 0xd8)
    struct.pack_into('<I', data, 0x244, 0x100)
    struct.pack_into('<I', data, 0x400, (stage << 10) | 1)
    return data


class NintendoCorpus(unittest.TestCase):
    @staticmethod
    def agl_package(names=b'', table_size=0x88):
        """A BAHS package whose binary table, at the header's start + 0x150, names one vertex record; a lookalike compute
        control sits in the metadata after it, and `names` in the 0x150 bytes before the table (Donkey Kong Bananza's
        agl_common.sharcb holds names there; the other 34 packages of 1.4.3, the NS2 Edition and Bananza, zeros)."""
        data = bytearray(0x1000)
        data[:4] = b'BAHS'
        start = 0x20
        struct.pack_into('<3I', data, 20, start, 0x800, 0x800)   # table start, code region size, code region
        data[start:start + len(names)] = names
        table = start + 0x150
        struct.pack_into('<II', data, table, table_size, 1)      # table size, one entry
        struct.pack_into('<I', data, table + 8, 0x80)            # entry size
        record = table + 0x18
        struct.pack_into('<IIIi', data, record, 0, 0, 0xd0, 0x108)   # code offset, 0, control size, control from record
        control = record + 0x108
        data[control:control + 8] = corpus.CTL_MAGIC + b'\xc9\0\0\0'
        struct.pack_into('<I', data, control + 0x30, 0xd0)
        struct.pack_into('<I', data, control + 0x44, 0x100)
        data[control + 0x56] = 0                                 # vertex
        struct.pack_into('<I', data, 0x800, (1 << 10) | 1)       # SPH type vertex
        decoy = 0x400
        struct.pack_into('<IIIi', data, decoy, 0x100, 0, 0xd0, 0x200)
        fake = decoy + 0x200
        data[fake:fake + 8] = corpus.CTL_MAGIC + b'\xc9\0\0\0'
        struct.pack_into('<I', data, fake + 0x30, 0xd0)
        struct.pack_into('<I', data, fake + 0x44, 0x80)
        data[fake + 0x56] = 5                                    # compute
        return bytes(data), record

    def test_bahs_reads_only_the_records_its_binary_table_names(self):
        """An agl package's code region holds many control-like bytes: the game loads the table's records, not every
        lookalike inside an entry's payload (issue #2547's compute shader was one of those)."""
        data, record = self.agl_package()
        found = corpus.nintendo_shaders(data, 'agl')
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0][1], 0)
        self.assertEqual(found[0][4], f'agl#BAHS@{record:#x}')

    def test_bahs_table_after_names(self):
        """Bananza's agl_common.sharcb has names in the 0x150 bytes before its table: the first non-zero word after the
        header's start is a name there, and taking it for the table stopped Bananza's whole corpus (2026-12-14)."""
        data, record = self.agl_package(names=b'\0mOcclusionCloseDistance\0mAnalyzeDividedNodeNear\0')
        self.assertEqual(corpus.bahs_entries(data), [record])
        self.assertEqual([s[4] for s in corpus.nintendo_shaders(data, 'agl')], [f'agl#BAHS@{record:#x}'])

    def test_a_bahs_table_that_does_not_walk_to_its_size_stops(self):
        """Another layout is not guessed at: a table whose entries do not add up to its size stops the corpus (a corpus
        missing shaders would look complete)."""
        data, _ = self.agl_package(table_size=0x90)
        with self.assertRaisesRegex(ValueError, 'does not walk to its size'):
            corpus.nintendo_shaders(data, 'agl')

    def test_embedded_bnsh_offsets_are_relative_to_the_bnsh(self):
        data = bnsh()
        found = corpus.nintendo_shaders(b'prefix' * 5 + data, 'main')
        self.assertEqual(len(found), 1)
        key, stage, ctl, code, _ = found[0]
        self.assertEqual(stage, 0)
        self.assertEqual(code, data[0x400:0x500])
        self.assertEqual(key, corpus.shader_key(ctl, code))

    def test_geometry_stage_is_preserved(self):
        self.assertEqual(corpus.nintendo_shaders(bnsh(4), 'terrain')[0][1], 2)

    def test_a_truncated_resource_is_rejected(self):
        with self.assertRaises(ValueError):
            corpus.nintendo_shaders(bnsh()[:-1], 'broken')

    def test_code_cannot_point_outside_its_bnsh_into_the_next_resource(self):
        data = bnsh()
        struct.pack_into('<Q', data, 0x190, 0x590)
        with self.assertRaises(ValueError):
            corpus.nintendo_shaders(data + bytes(0x100), 'broken')


@unittest.skipIf(zstd is None, 'needs Python 3.14 (compression.zstd)')
class BreathOfTheWild(unittest.TestCase):
    """Breath of the Wild NS2: Yaz0 archives, and roulibr's file of movie upscaling networks with no table of them all."""
    @staticmethod
    def networks():
        data = bytearray(0x600)
        for at, stage in ((0x40, 5), (0x300, 0)):   # a compute shader, and bytes like a control section of another stage
            data[at:at + 8] = corpus.CTL_MAGIC + b'\xc9\0\0\0'
            struct.pack_into('<I', data, at + 0x30, 0xd8)
            struct.pack_into('<I', data, at + 0x44, 0x80)
            data[at + 0x56] = stage
            data[at + 0xd8:at + 0xd8 + 0x80] = bytes([at & 0xff | 1]) * 0x80
        return bytes(data)

    def test_a_yaz0_archive_is_read(self):
        from test_prepare_nro import fake_sarc, stored_yaz0
        packed = stored_yaz0(fake_sarc({'a.bnsh': bytes(bnsh())}))
        self.assertEqual([s[0] for s in corpus.nintendo_shaders(packed, 'Pack/Bootup.pack')],
                         [s[0] for s in corpus.nintendo_shaders(bytes(bnsh()), 'a')])

    def test_the_movie_networks_compute_shaders_are_read(self):
        found = corpus.nintendo_shaders(self.networks(), 'System/Rouleau/rouleau.ssarc/roulibr_nvn.dat')
        self.assertEqual([(s[1], s[3]) for s in found], [(5, b'\x41' * 0x80)])
        self.assertEqual(corpus.nintendo_shaders(self.networks(), 'Pack/other.dat'), [], 'only in that file')


@unittest.skipIf(zstd is None, 'needs Python 3.14 (compression.zstd)')
class DictionaryCompressed(unittest.TestCase):
    """Tears of the Kingdom NS2 compresses its RomFS files with the dictionaries in its Pack/ZsDic.pack.zs: 3,593 of the
    files the corpus reads stopped it with "Dictionary mismatch" (2026-12-10). A frame names its dictionary by ID."""
    PACKAGE = 'Shader/Test.Product.100.product.Nin_NX_NVN.bfsha.zs'

    def setUp(self):
        import random
        rng = random.Random(3)
        samples = [bytes(rng.choice(b'BNSHgrscNVN') for _ in range(64)) * 2 for _ in range(300)]
        self.dictionary = zstd.train_dict(samples, 4096)
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def scan(self, files):
        from test_prepare_nro import romfs_folder
        return corpus.scan_nintendo(romfs_folder(self.root, files), self.PACKAGE)

    def test_a_package_compressed_with_the_games_dictionary_is_read(self):
        from test_prepare_nro import fake_sarc
        package = fake_sarc({'a.bnsh': bytes(bnsh())})
        _, _, found = self.scan({'Pack/ZsDic.pack.zs': zstd.compress(fake_sarc({'bfsha.zsdic': self.dictionary.dict_content})),
                                 self.PACKAGE: zstd.compress(package, zstd_dict=self.dictionary)})
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0][3], bytes(bnsh())[0x400:0x500])

    def test_a_romfs_without_dictionaries_reads_plain_frames(self):
        from test_prepare_nro import fake_sarc
        _, _, found = self.scan({self.PACKAGE: zstd.compress(fake_sarc({'a.bnsh': bytes(bnsh())}))})
        self.assertEqual(len(found), 1)


class ShaderFiles(unittest.TestCase):
    """The files the corpus reads: every one that holds a Nintendo shader resource, in each Switch 2 game's layout."""

    class FakeSource:
        def __init__(self, names):
            self.files = dict.fromkeys(names)

    def test_tears_of_the_kingdoms_ui_layout_archives_are_read(self):
        # Tears of the Kingdom NS2 keeps its UI layouts' shaders (bgsh/__ArchiveShader.bnsh) in UI/LayoutArchive, not in
        # Layout/ as Bananza does: 141 + 73 shaders, in no seed before 2026-12-10; its other UI files hold none.
        names = ['UI/LayoutArchive/Common.Product.140.Nin_Ounce_NVN2.blarc.zs',
                 'UI/LayoutArchive/Title.Product.140.Nin_Ounce_NVN2.blarc.zs',
                 'Layout/Boot.Nin_Ounce_NVN2.blarc.zs', 'Shader/material.Product.140.product.Nin_Ounce_NVN2.bfsha.zs',
                 'UI/ScreenParam/Title.engine__UIScreenParam.bgyml', 'Font/Font.Nin_Ounce_NVN2.bfarc.zs',
                 'Env/GameScene.Nin_Ounce_NVN2.genvb.zs']
        # Its RomFS has the file that marks Breath of the Wild NS2's upgrade pack as well (PR #2585: the full build of Launcher
        # 1.2.7 took it for that pack and stopped with no shader file found).
        self.assertEqual(corpus.nintendo_files(self.FakeSource([*names, corpus.UPGRADE_PACK])),
                         ['Layout/Boot.Nin_Ounce_NVN2.blarc.zs', 'Shader/material.Product.140.product.Nin_Ounce_NVN2.bfsha.zs',
                          'UI/LayoutArchive/Common.Product.140.Nin_Ounce_NVN2.blarc.zs',
                          'UI/LayoutArchive/Title.Product.140.Nin_Ounce_NVN2.blarc.zs'])

    def test_breath_of_the_wilds_come_from_its_upgrade_pack_alone(self):
        """Its base RomFS and DLC packs hold the Switch 1 game's archives, which the NS2 Edition never loads."""
        names = ['Effect/AncientBall.sesetlist', 'Event/Demo016_0.sbeventpack', 'Pack/Bootup.pack',
                 'Aoc/0010/Pack/AocMainField.pack', 'System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc',
                 'Model/Animal_Bass.TexH.sbfres', 'UI/StockItem/AncientArrow.sbitemico']
        self.assertEqual(corpus.nintendo_files(self.FakeSource(names)), [])
        self.assertEqual(corpus.nintendo_files(self.FakeSource([*names, corpus.UPGRADE_PACK])),
                         sorted(names[:5]))

    def test_rekeying_reads_the_same_files_as_the_corpus(self):
        rekey = (SCRIPTS / 'ns2_rekey.py').read_text()
        self.assertIn('corpus.nintendo_files(src)', rekey)
        self.assertNotIn("'Layout/'", rekey, 'one list of the folders that hold shaders: ns2_shader_corpus.nintendo_files')


if __name__ == '__main__':
    unittest.main()
