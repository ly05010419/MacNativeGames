"""games/odyssey/scripts/merge_nsp.py: a card image or an NSP that came with an older update, joined with the update given
(the site's reports 1196 and 1197, 975 and 977-979)."""
import importlib.util
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]


def load():
    path = ROOT / 'games/odyssey/scripts/merge_nsp.py'
    before, mine = list(sys.path), {}
    for name in ('extract_exefs', 'inspect_input'):   # other games have modules of these names
        mine[name] = sys.modules.pop(name, None)
    spec = importlib.util.spec_from_file_location('odyssey_merge_nsp', path)
    module = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(module)
    finally:
        sys.path[:] = before
        for name, old in mine.items():
            sys.modules.pop(name, None)
            if old:
                sys.modules[name] = old
    return module


def table(magic, entries, entry_size):
    strings, rows, at = b'', b'', 0
    for name, data in entries:
        rows += struct.pack('<QQI', at, len(data), len(strings)).ljust(entry_size, b'\0')
        strings += name.encode() + b'\0'
        at += len(data)
    return magic + struct.pack('<III', len(entries), len(strings), 0) + rows + strings + b''.join(d for _, d in entries)


def nsp(entries):
    return table(b'PFS0', entries, 0x18)


def card(entries):
    secure = table(b'HFS0', entries, 0x40)
    head = bytearray(0x200)
    head[0x100:0x104] = b'HEAD'
    struct.pack_into('<Q', head, 0x130, 0x200)
    return bytes(head) + table(b'HFS0', [('secure', secure)], 0x40)


PATCH, PLAIN = bytearray(0xC00), bytearray(0xC00)
PATCH[0x404] = 4
BASE, UPDATE = '0100000000010000', '0100000000010800'
KINDS = {'base.nca': (0, BASE, PLAIN), 'data.nca': (2, BASE, PLAIN), 'base.cnmt.nca': (1, BASE, PLAIN),
         'old.nca': (0, BASE, PATCH), 'old.cnmt.nca': (1, UPDATE, PLAIN),
         'new.nca': (0, BASE, PATCH), 'new.cnmt.nca': (1, UPDATE, PLAIN)}


def entries(*names):
    return [(n, n.encode() * 9) for n in names]


def inventory(f, items, keys):
    return [(dict(name=n, content_type=KINDS[n][0], title_id=KINDS[n][1]), KINDS[n][2]) for n, _, _ in items if n in KINDS]


class Join(unittest.TestCase):
    def join(self, base, update, keys=True):
        module = load()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'base').write_bytes(base)
            (tmp / 'update').write_bytes(update)
            argv = ['merge_nsp.py', str(tmp / 'base'), str(tmp / 'update'), '--output', str(tmp / 'out.nsp')]
            with mock.patch.object(sys, 'argv', argv + (['--keys', 'k'] if keys else [])), mock.patch('builtins.print'), \
                    mock.patch.object(module, 'load_keys', return_value={}), mock.patch.object(module, 'nca_inventory', inventory):
                module.main()
            with (tmp / 'out.nsp').open('rb') as f:
                found = module.partition_entries(f, 0, (tmp / 'out.nsp').stat().st_size)
                return [(n, (f.seek(at), f.read(size))[1]) for n, at, size in found]

    def test_a_card_image_and_an_update(self):
        base, update = entries('base.nca', 'data.nca', 'base.cnmt.nca'), entries('new.nca', 'new.cnmt.nca')
        self.assertEqual(self.join(card(base), nsp(update)), base + update)

    def test_the_older_update_of_the_base_file_is_left_out(self):
        base, update = entries('base.nca', 'data.nca', 'base.cnmt.nca'), entries('new.nca', 'new.cnmt.nca')
        old = entries('old.nca', 'old.cnmt.nca')
        for kind in (nsp, card):
            self.assertEqual(self.join(kind(base + old), nsp(update)), base + update)

    def test_the_same_update_in_both_files_stays(self):
        base, update = entries('base.nca', 'data.nca'), entries('new.nca', 'new.cnmt.nca')
        self.assertEqual(self.join(nsp(base + update), nsp(update)), base + update)

    def test_a_second_file_without_an_update_takes_nothing_away(self):
        base, old = entries('base.nca'), entries('old.nca', 'old.cnmt.nca')
        self.assertEqual(self.join(nsp(base + old), nsp(entries('data.nca'))), base + old + entries('data.nca'))

    def test_the_build_reads_the_fonts_of_the_card(self):
        text = (ROOT / 'games/odyssey/scripts/build_odyssey.py').read_text()
        self.assertIn('else ["--xci", card]', text)
        self.assertIn('"--output", merged, "--keys", args.keys]', text)


if __name__ == '__main__':
    unittest.main()
