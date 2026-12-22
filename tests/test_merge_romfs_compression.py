"""Unit tests for NCA CompressionStorage (LZ4) support in games/wonder/scripts/merge_romfs.py."""
import hashlib
import importlib.util
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'games/wonder/scripts/merge_romfs.py'


def load_merge_romfs():
    spec = importlib.util.spec_from_file_location('wonder_merge_romfs_comp_test', SCRIPT)
    module = importlib.util.module_from_spec(spec)
    saved = list(sys.path)
    try:
        spec.loader.exec_module(module)
    finally:
        sys.path[:] = saved
    return module


def build_bktr_compression_table(entries, virtual_total):
    """Build a single-set BKTR bucket tree (L1 + 1 entry set = 32 KiB) for CompressionStorage."""
    node_size = 0x4000
    l1 = bytearray(node_size)
    struct.pack_into('<iiq', l1, 0, 0, 1, virtual_total)
    struct.pack_into('<q', l1, 16, entries[0][0])
    leaf = bytearray(node_size)
    struct.pack_into('<iiq', leaf, 0, 0, len(entries), virtual_total)
    for idx, (voff, poff, ctype, clevel, rsv, psize) in enumerate(entries):
        struct.pack_into('<qqBBHI', leaf, 16 + idx * 0x18, voff, poff, ctype, clevel, rsv, psize)
    header = struct.pack('<4sIi4x', b'BKTR', 1, len(entries))
    return header, bytes(l1) + bytes(leaf)


class MergeRomfsCompressionTest(unittest.TestCase):
    def setUp(self):
        self.mod = load_merge_romfs()
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)

    def test_lz4_pure_and_native_match(self):
        # Raw LZ4 block: 4 literals "ABCD" + match(offset=2, len=10 -> "CDCDCDCDCD") + 5 tail literals "VWXYZ"
        # token = (4 << 4) | (10 - 4) = 0x46; offset = 2 (LE); final token = (5 << 4) | 0 = 0x50
        lz4_block = bytes([0x46]) + b'ABCD' + struct.pack('<H', 2) + bytes([0x50]) + b'VWXYZ'
        expected = b'ABCD' + b'CDCDCDCDCD' + b'VWXYZ'
        self.assertEqual(self.mod.lz4_decompress_pure(lz4_block, len(expected)), expected)
        native = self.mod._load_lz4_decompress()
        self.assertEqual(native(lz4_block, len(expected)), expected)

    def test_decompress_noop_without_compression_info(self):
        fs = bytearray(0x200)
        img = self.tmp / 'romfs.bin'
        payload = b'plain romfs image'
        img.write_bytes(payload)
        sha = hashlib.sha256(payload).hexdigest()
        size, out_sha, count = self.mod.decompress_romfs(bytes(fs), img, len(payload), sha)
        self.assertEqual((size, out_sha, count), (len(payload), sha, 0))
        self.assertEqual(img.read_bytes(), payload)

    def test_decompress_raw_zero_and_lz4_entries(self):
        raw_part = b'HEADER_UNCOMPRESSED_0123456789'
        zero_len = 64
        lz4_block = bytes([0x46]) + b'ABCD' + struct.pack('<H', 2) + bytes([0x50]) + b'VWXYZ'
        lz4_expected = b'ABCD' + b'CDCDCDCDCD' + b'VWXYZ'

        phys_raw = 0
        phys_lz4 = len(raw_part)
        comp_off = phys_lz4 + len(lz4_block)
        v_raw = 0
        v_zero = len(raw_part)
        v_lz4 = v_zero + zero_len
        v_total = v_lz4 + len(lz4_expected)

        hdr, table = build_bktr_compression_table([
            (v_raw, phys_raw, 0, 0, 0, 0xFFFFFFFF),
            (v_zero, 0, 1, 0, 0, 0),
            (v_lz4, phys_lz4, 3, 8, 0, len(lz4_block)),
        ], v_total)

        img = self.tmp / 'romfs.bin'
        compressed_img = raw_part + lz4_block + table
        img.write_bytes(compressed_img)

        fs = bytearray(0x200)
        struct.pack_into('<QQ', fs, 0x178, comp_off, len(table))
        fs[0x188:0x198] = hdr

        size, sha, count = self.mod.decompress_romfs(
            bytes(fs), img, len(compressed_img), hashlib.sha256(compressed_img).hexdigest(),
        )
        expected = raw_part + bytes(zero_len) + lz4_expected
        self.assertEqual(count, 3)
        self.assertEqual(size, len(expected))
        self.assertEqual(sha, hashlib.sha256(expected).hexdigest())
        self.assertEqual(img.read_bytes(), expected)

    def test_rejects_unsupported_compression_type(self):
        hdr, table = build_bktr_compression_table([(0, 0, 2, 0, 0, 4)], 16)
        img = self.tmp / 'romfs.bin'
        data = b'1234' + table
        img.write_bytes(data)
        fs = bytearray(0x200)
        struct.pack_into('<QQ', fs, 0x178, 4, len(table))
        fs[0x188:0x198] = hdr
        with self.assertRaisesRegex(ValueError, 'Unsupported NCA compression type 2'):
            self.mod.decompress_romfs(bytes(fs), img, len(data), '0' * 64)

    def test_rejects_out_of_bounds_compression_table(self):
        img = self.tmp / 'romfs.bin'
        img.write_bytes(b'short')
        fs = bytearray(0x200)
        struct.pack_into('<QQ', fs, 0x178, 100, 0x8000)
        with self.assertRaisesRegex(ValueError, 'Compression table out of bounds'):
            self.mod.decompress_romfs(bytes(fs), img, 5, '0' * 64)


if __name__ == '__main__':
    unittest.main()
