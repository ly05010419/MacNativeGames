"""Echoes of Wisdom's code and RomFS steps take the one Program NCA of the game from a file (games/eow/scripts/
merge_romfs.py program_header). A player's build stopped at "Expected one Program NCA for 01008CF01BAAC000"
(2026-12-14), which said neither how many the file held nor which: the message now names the file, the count and each
one's kind (base game or update, by its patch section as games/xc3 tells them apart)."""
import contextlib
import importlib.util
from pathlib import Path
import struct
import sys
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'games/eow/scripts'
TITLE = '01008CF01BAAC000'


@contextlib.contextmanager
def restored_imports():
    """merge_romfs puts its folder first on sys.path and imports its extract_exefs / extract_romfs, names other games'
    scripts have too: both as they were afterwards, for the tests after this one."""
    path, modules = list(sys.path), dict(sys.modules)
    try:
        yield
    finally:
        sys.path[:] = path
        for name in set(sys.modules) - set(modules):
            del sys.modules[name]
        sys.modules.update(modules)


def load():
    with restored_imports():
        spec = importlib.util.spec_from_file_location('eow_merge_romfs_test', SCRIPTS / 'merge_romfs.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    return module


def header(length, title, patch):
    """A Program NCA's header as program_header reads it once decrypted: NCA3, its size, content type 0, the title, one
    section whose FS header is a patch (BKTR, 4) or plain (3) one."""
    hdr = bytearray(0xc00)
    hdr[0x200:0x204] = b'NCA3'
    struct.pack_into('<Q', hdr, 0x208, length)
    hdr[0x205] = 0
    struct.pack_into('<Q', hdr, 0x210, int(title, 16))
    struct.pack_into('<II', hdr, 0x240, 1, 2)
    hdr[0x400 + 4] = 4 if patch else 3
    return bytes(hdr)


@unittest.skipUnless(importlib.util.find_spec('cryptography') and importlib.util.find_spec('lz4'),
                     'the build environment (games/totk/requirements.txt)')
class ProgramCount(unittest.TestCase):
    def program(self, ncas):
        """program_header over a file holding `ncas` (title, is an update) as NCAs, decryption left out."""
        merge = load()
        entries = [(f'{i}.nca', 0x10000 * (i + 1), 0x8000) for i in range(len(ncas))]
        plain = {offset: header(length, title, patch) for (_, offset, length), (title, patch) in zip(entries, ncas)}
        f = types.SimpleNamespace(name='/somewhere/Echoes combined.nsp')
        with mock.patch.object(merge, 'read_at', side_effect=lambda f, offset, size: plain[offset][:size]), \
                mock.patch.object(merge, 'decrypt', side_effect=lambda key, mode, data: data):
            return merge.program_header(f, entries, {'header_key': bytes(32)}, TITLE)

    def test_the_base_game_and_its_update_in_one_file_are_named(self):
        with self.assertRaises(ValueError) as e:
            self.program([(TITLE, False), (TITLE, True)])
        message = str(e.exception)
        self.assertIn('Echoes combined.nsp', message)
        self.assertIn('found 2 (base game, update)', message)
        self.assertIn('two files', message)
        self.assertNotIn('/somewhere', message)

    def test_a_file_of_another_game_says_none(self):
        with self.assertRaises(ValueError) as e:
            self.program([('0100000000010000', True)])
        self.assertIn('found none', str(e.exception))

    def test_one_program_is_taken(self):
        record, hdr = self.program([(TITLE, True)])
        self.assertEqual(record['name'], '0.nca')
        self.assertEqual(hdr[0x200:0x204], b'NCA3')


if __name__ == '__main__':
    unittest.main()
