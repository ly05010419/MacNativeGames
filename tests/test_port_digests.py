"""tools/port_app/digests.py: a port's large build inputs (a 6 GB RomFS) are hashed once while they stay the same file, as
Tears of the Kingdom's build_app.seed_digests / record_verified do for its game files (user 2026-12-09: "统一 以后 不要问我
必须和 塞尔达 统一！！！"); a changed, moved or replaced file is read again, and a record of another kind is ignored."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.port_app import digests  # noqa: E402


class Digests(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: __import__('shutil').rmtree(self.tmp))
        self.file = self.tmp / 'romfs.bin'
        self.file.write_bytes(b'game data')
        self.record = self.tmp / 'build/verified-inputs.json'
        self.reads = []
        real = digests.file_sha256
        patcher = mock.patch.object(digests, 'file_sha256', side_effect=lambda p: self.reads.append(Path(p)) or real(p))
        patcher.start()
        self.addCleanup(patcher.stop)

    def digest(self):
        d = digests.Digests(self.record)
        value = d.sha256(self.file)
        d.save()
        return value, d

    def test_an_unchanged_file_is_read_once(self):
        first, d = self.digest()
        self.assertEqual(d.read_again(), 1)
        second, d = self.digest()
        self.assertEqual(second, first)
        self.assertEqual(d.read_again(), 0)
        self.assertEqual(len(self.reads), 1)

    def test_a_replaced_or_touched_file_is_read_again(self):
        first, _ = self.digest()
        new = self.tmp / 'new.bin'
        new.write_bytes(b'game datA')   # the same size, another file
        os.replace(new, self.file)
        second, d = self.digest()
        self.assertNotEqual(second, first)
        self.assertEqual(d.read_again(), 1)
        os.utime(self.file, ns=(1, 1))   # the same bytes, other times
        third, d = self.digest()
        self.assertEqual(third, second)
        self.assertEqual(d.read_again(), 1)
        self.assertEqual(len(self.reads), 3)

    def test_a_foreign_or_broken_record_is_ignored(self):
        self.record.parent.mkdir(parents=True)
        for text in ('not json', json.dumps({'schema': 2, 'files': {}}), json.dumps([1, 2]),
                     json.dumps({'schema': 1, 'files': {str(self.file.resolve()): ['wrong']}})):
            self.record.write_text(text)
            self.digest()
        self.assertEqual(len(self.reads), 4)
        self.digest()
        self.assertEqual(len(self.reads), 4)   # the last one wrote a good record

    def test_saving_keeps_the_other_files_entries(self):
        other = self.tmp / 'other.bin'
        other.write_bytes(b'x')
        d = digests.Digests(self.record)
        d.sha256(other)
        d.save()
        self.digest()   # asks only for self.file
        files = json.loads(self.record.read_text())['files']
        self.assertEqual(set(files), {str(other.resolve()), str(self.file.resolve())})
        self.assertFalse([p for p in self.record.parent.iterdir() if p.name.endswith('.tmp')])


if __name__ == '__main__':
    unittest.main()
