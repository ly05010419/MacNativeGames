"""tools/builder/restbl_merge.py (issue #2510): when several enabled Tears of the Kingdom mods carry the resource size table,
Apply writes one table, the game's own with each record at the largest size any of them gives it, in the game's layout,
instead of the later mod's whole table replacing the others' size changes (with a translation mod and the 画面清晰度 mod
the font archive kept its original size and the game stopped at start)."""
import struct
import unittest

from test_builder_mod_library import Base
from tools.builder import mod_library, restbl_merge as R

try:
    import compression.zstd as zstd                 # Python 3.14
except ImportError:                                 # pragma: no cover
    zstd = None

TABLE = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
GAME = ({0x10: 100, 0x20: 200, 0x30: 300}, {b'Actor/A.bgyml': 50, b'Actor/B.bgyml': 60})


def table(by_hash, by_name, width=160):
    return zstd.compress(R.write(1, width, by_hash, by_name))


def read(raw):
    return R.parse(zstd.decompress(raw))


@unittest.skipIf(zstd is None, 'needs Python 3.14 (compression.zstd)')
class Merge(unittest.TestCase):
    def test_each_record_takes_the_largest_size_and_the_game_layout(self):
        translation = table({**GAME[0], 0x20: 250}, GAME[1])
        clarity = table({**GAME[0], 0x30: 280, 0x40: 400}, {**GAME[1], b'Actor/B.bgyml': 90}, width=116)  # tkmm_merge's width
        merged = R.merge(table(*GAME), [translation, clarity])
        version, width, by_hash, by_name = read(merged)
        self.assertEqual((version, width), (1, 160))
        self.assertEqual(by_hash, {0x10: 100, 0x20: 250, 0x30: 300, 0x40: 400})   # 280 < the game's 300: not taken
        self.assertEqual(by_name, {b'Actor/A.bgyml': 50, b'Actor/B.bgyml': 90})
        self.assertTrue((merged[4] >> 6) & 3, 'the frame declares its content size')

    def test_records_are_written_sorted(self):
        raw = R.write(1, 160, {0x30: 1, 0x10: 2}, {b'b': 1, b'a': 2})
        hashes = [struct.unpack_from('<I', raw, R.HEADER.size + 8 * i)[0] for i in range(2)]
        names = [raw[R.HEADER.size + 16 + 164 * i:][:1] for i in range(2)]
        self.assertEqual((hashes, names), ([0x10, 0x30], [b'a', b'b']))

    def test_a_table_whose_counts_do_not_add_up_is_refused(self):
        raw = zstd.decompress(table(*GAME))
        with self.assertRaises(R.TableError):
            R.parse(raw[:-1])
        with self.assertRaises(R.TableError):
            R.parse(b'NOTTBL' + raw[6:])

    def test_a_damaged_table_is_refused_in_words(self):
        """One that is no zstd file, or half of one, ended Apply in a Python error where the page says which table it is."""
        good = table(*GAME)
        for damaged in (b'no table', good[:-4]):
            with self.assertRaisesRegex(R.TableError, 'mod table 2: '):
                R.merge(good, [good, damaged])
            with self.assertRaisesRegex(R.TableError, "the mods' table: "):
                R.carry(good, good, damaged)

    def test_only_size_table_paths_are_tables(self):
        self.assertTrue(R.is_table(TABLE))
        self.assertTrue(R.is_table('System/Resource/ResourceSizeTable.Product.121.rsizetable.zs'))
        self.assertFalse(R.is_table('Pack/EnvPalette.pack.zs'))


@unittest.skipIf(zstd is None, 'needs Python 3.14 (compression.zstd)')
class Apply(Base):
    def setUp(self):
        from test_builder_mod_library import FILES
        FILES[TABLE] = table(*GAME)
        self.addCleanup(FILES.pop, TABLE)
        super().setUp()

    def test_two_mods_tables_are_merged_not_replaced(self):
        translation = self.add('translation', {'Font/F.bfarc.zs': b'font', TABLE: table({**GAME[0], 0x20: 250}, GAME[1])})
        clarity = self.add('clarity', {'Pack/A.pack.zs': b'pal', TABLE: table({**GAME[0], 0x30: 380}, GAME[1], 116)})
        for mod_id in (translation, clarity):
            mod_library.set_enabled(self.library, mod_id, True)
        listed = {m.id: m.conflicts for m in mod_library.mods(self.library)}
        self.assertEqual(listed[translation], ())          # merged: not "the one lower in the list wins"
        result = self.apply()
        self.assertTrue(result.ok, result)
        _, width, by_hash, _ = read((self.load / TABLE).read_bytes())
        self.assertEqual((width, by_hash[0x20], by_hash[0x30]), (160, 250, 380))   # the translation's change kept
        self.assertTrue(any('size tables of 2 mods merged' in line for line in result.lines), result.lines)

    def test_one_mods_table_is_used_as_it_came(self):
        only = table({**GAME[0], 0x20: 250}, GAME[1], 116)
        mod_library.set_enabled(self.library, self.add('one', {TABLE: only}), True)
        self.assertTrue(self.apply().ok)
        self.assertEqual((self.load / TABLE).read_bytes(), only)


if __name__ == '__main__':
    unittest.main()
