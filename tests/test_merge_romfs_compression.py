"""The compressed layer of a RomFS section (tools/port_app/compressed_romfs.py), which games/{eow,dread,wonder}/scripts/
merge_romfs.py read through one reader. Super Mario Party Jamboree is merged by Wonder's script, and its 2.3.0 update is
compressed: every build of it stopped at "RomFS table bounds" (two players' reports, 2026-12-22; #2628). No game file is
used: the sections below are made up."""
import hashlib
import importlib.util
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
NODE = 0x4000
RAW, ZEROS, UNKNOWN, LZ4 = 0, 1, 2, 3
WHOLE = 0xffffffff           # a stored range's own physical size, as the games write it
READERS = ('eow', 'dread', 'wonder')   # wonder: Super Mario Party Jamboree too (games/jamboree/build.py)
BUILD_PACKAGES = all(importlib.util.find_spec(name) for name in ('lz4', 'cryptography'))


def table(entries, total, padding=0):
    """(header, bytes) of the bucket tree of (virtual offset, physical offset, kind, physical size) entries; padding: nodes
    after the ones it uses, as Echoes of Wisdom's base table has."""
    per_set = (NODE - 16) // 0x18
    sets = [entries[at:at + per_set] for at in range(0, len(entries), per_set)]
    first = bytearray(NODE)
    struct.pack_into('<iiq', first, 0, 0, len(sets), total)
    nodes = []
    for index, rows in enumerate(sets):
        struct.pack_into('<q', first, 16 + 8 * index, rows[0][0])
        node = bytearray(NODE)
        struct.pack_into('<iiq', node, 0, index, len(rows), sets[index + 1][0][0] if index + 1 < len(sets) else total)
        for k, (virtual, physical, kind, size) in enumerate(rows):
            struct.pack_into('<qqBBHI', node, 16 + 0x18 * k, virtual, physical, kind, 8 if kind == LZ4 else 0, 0, size)
        nodes.append(bytes(node))
    return struct.pack('<4sIi4x', b'BKTR', 1, len(entries)), bytes(first) + b''.join(nodes) + bytes(NODE * padding)


def section(parts, padding=0, **changed):
    """(FS header, stored bytes, image) of a section whose image is the parts: (kind, bytes) each."""
    from lz4 import block
    stored, image, entries = bytearray(), bytearray(), []
    for kind, data in parts:
        packed = {ZEROS: b'', LZ4: block.compress(data, store_size=False)}.get(kind, data)
        entries.append((len(image), 0 if kind == ZEROS else len(stored), kind, {RAW: WHOLE, ZEROS: 0}.get(kind, len(packed))))
        stored += packed
        image += data
    header, nodes = table(entries, len(image), padding)
    fs = bytearray(0x200)
    struct.pack_into('<QQ', fs, 0x178, changed.get('at', len(stored)), len(nodes))
    fs[0x188:0x198] = header
    return bytes(fs), bytes(stored) + nodes, bytes(image)


@unittest.skipUnless(BUILD_PACKAGES, 'the build environment (games/totk/requirements.txt)')
class CompressedImage(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.image = self.tmp / 'romfs.bin'

    def write(self, fs, stored):
        """write_image over a "verified" section: what verify_ivfc leaves is its stored bytes."""
        from tools.port_app import compressed_romfs

        def verify(path):
            path.write_bytes(stored)
            return [1, 2], len(stored), hashlib.sha256(stored).hexdigest()
        return compressed_romfs.write_image(fs, self.image, verify)

    def written(self, fs, stored, image):
        counts, size, sha, ranges = self.write(fs, stored)
        self.assertEqual((counts, size, sha), ([1, 2], len(image), hashlib.sha256(image).hexdigest()))
        self.assertEqual(self.image.read_bytes(), image)
        self.assertEqual([p.name for p in self.tmp.iterdir()], ['romfs.bin'])   # the stored copy is gone
        return ranges

    def test_an_image_that_is_not_compressed_is_the_verified_section(self):
        self.assertIsNone(self.written(bytes(0x200), b'plain RomFS image', b'plain RomFS image'))

    def test_stored_bytes_zeros_and_lz4_blocks(self):
        parts = [(RAW, b'HEADER 0123456789'), (ZEROS, bytes(70)), (LZ4, b'ABCD' * 900 + b'VWXYZ'), (RAW, b'tail')]
        fs, stored, image = section(parts)
        ranges = self.written(fs, stored, image)
        self.assertEqual((ranges['stored'], ranges['zeros'], ranges['lz4']), (21, 70, 3605))
        self.assertEqual((ranges['stored_size'], ranges['stored_sha256']), (len(stored), hashlib.sha256(stored).hexdigest()))

    def test_more_ranges_than_one_node_holds_and_a_padded_table(self):
        numbers = random.Random(2628)
        parts = [(numbers.choice((RAW, ZEROS, LZ4)), numbers.randbytes(numbers.randrange(1, 60)) * numbers.randrange(1, 9))
                 for _ in range(1500)]
        parts = [(kind, bytes(len(data)) if kind == ZEROS else data) for kind, data in parts]
        for padding in (0, 2):
            with self.subTest(padding=padding):
                self.written(*section(parts, padding))

    def test_reads_that_cut_a_block(self):
        from tools.port_app import compressed_romfs
        block = random.Random(1).randbytes(500) * 40
        parts = section([(RAW, b'x' * 33), (LZ4, block), (ZEROS, bytes(9)), (LZ4, block[::-1])])
        chunk, compressed_romfs.CHUNK = compressed_romfs.CHUNK, 777
        self.addCleanup(setattr, compressed_romfs, 'CHUNK', chunk)
        self.written(*parts)

    def test_what_it_cannot_read_stops_the_build(self):
        data = b'1234' * 9
        fs, stored, _ = section([(RAW, data)])
        elsewhere = bytearray(stored)
        struct.pack_into('<q', elsewhere, len(data) + NODE + 16 + 8, len(data) + 1)   # the range's physical offset
        cases = {'Compression type': section([(RAW, data), (UNKNOWN, b'56')])[:2],
                 'Compression table out of bounds': (section([(RAW, data)], at=1 << 20)[0], stored),
                 'Compressed data out of bounds': (fs, bytes(elsewhere)),
                 'Truncated stored data|out of bounds': (fs, stored[:-1])}
        for why, given in cases.items():
            with self.subTest(why), self.assertRaisesRegex(ValueError, why):
                self.write(*given)


class OneReader(unittest.TestCase):
    """Each port that meets the layer reads it through the shared module, wherever its script runs."""

    def test_no_script_has_a_decoder_of_its_own(self):
        for script in sorted((ROOT / 'games').glob('*/scripts/merge_romfs.py')):
            text = script.read_text()
            with self.subTest(script.parts[-3]):
                self.assertNotRegex(text, r'class Compressed|def lz4_|def decompress|liblz4|libcompression|lz4_block')
                self.assertEqual('compressed_romfs' in text, script.parts[-3] in READERS)

    @unittest.skipUnless(BUILD_PACKAGES, 'the build environment (games/totk/requirements.txt)')
    def test_the_scripts_start_in_a_work_folders_copy(self):
        """Wonder's scripts run from a copy in the work folder: the repository is where MNG_REPO says (tools/deps sets it)."""
        for game in READERS:
            with self.subTest(game), tempfile.TemporaryDirectory() as tmp:
                copy = Path(tmp) / 'work' / game / 'scripts'
                shutil.copytree(ROOT / 'games' / game / 'scripts', copy, ignore=shutil.ignore_patterns('__pycache__'))
                ran = subprocess.run([sys.executable, '-B', copy / 'merge_romfs.py', '--help'], cwd=tmp, text=True,
                                     capture_output=True, env={**os.environ, 'MNG_REPO': str(ROOT)})
                self.assertEqual(ran.returncode, 0, ran.stderr)

    def test_the_repositorys_own_folder_is_found_without_it(self):
        for game in READERS:
            text = (ROOT / 'games' / game / 'scripts/merge_romfs.py').read_text()
            self.assertIn("os.environ.get('MNG_REPO') or str(Path(__file__).resolve().parents[3])", text, game)


if __name__ == '__main__':
    unittest.main()
