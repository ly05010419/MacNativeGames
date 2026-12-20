"""Keyless title-selection tests for Dave's dedicated ExeFS extractor.

Run from outside untrusted download/extraction directories:
    python3 -I games/dave/tests/test_extract_exefs.py
"""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from extract_exefs import BASE_TITLE, UPDATE_TITLE, program_nca, new_output_manifest


def nca(content_type, title_id, bktr=False):
    header = bytearray(0xc00)
    if bktr:
        header[0x400 + 4] = 4
    return {"content_type": content_type, "title_id": title_id}, bytes(header)


class DaveProgramSelectionTest(unittest.TestCase):
    def test_new_output_does_not_overwrite_sibling_manifest(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            manifest = new_output_manifest(root / 'exefs')
            manifest.write_text('original')
            with self.assertRaisesRegex(ValueError, 'manifest already exists'):
                new_output_manifest(root / 'other-exefs')
            self.assertEqual(manifest.read_text(), 'original')

    def test_rejects_existing_output_and_dangling_manifest(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / 'exefs').mkdir()
            with self.assertRaisesRegex(ValueError, 'Output already exists'):
                new_output_manifest(root / 'exefs')
            (root / 'extraction-manifest.json').symlink_to(root / 'missing')
            with self.assertRaisesRegex(ValueError, 'manifest already exists'):
                new_output_manifest(root / 'new-exefs')

    def test_base_requires_its_own_metadata(self):
        records = [nca(0, BASE_TITLE), nca(1, BASE_TITLE), nca(2, BASE_TITLE)]
        self.assertIs(program_nca(records)[0], records[0][0])
        with self.assertRaisesRegex(ValueError, "update Meta"):
            program_nca(records, update=True)

    def test_full_replacement_update_without_bktr(self):
        records = [nca(0, BASE_TITLE), nca(1, UPDATE_TITLE)]
        self.assertIs(program_nca(records, update=True)[0], records[0][0])
        with self.assertRaisesRegex(ValueError, "base Meta"):
            program_nca(records)

    def test_bktr_update_and_mixed_title_rejections(self):
        records = [nca(0, BASE_TITLE, bktr=True), nca(1, UPDATE_TITLE)]
        self.assertIs(program_nca(records, update=True)[0], records[0][0])
        with self.assertRaises(ValueError):
            program_nca([nca(0, BASE_TITLE, bktr=True), nca(1, BASE_TITLE)])
        with self.assertRaisesRegex(ValueError, "Mixed-title"):
            program_nca(records + [nca(2, '010097F018539001')], update=True)

    def test_rejects_multiple_or_foreign_programs(self):
        with self.assertRaisesRegex(ValueError, "exactly one"):
            program_nca([nca(0, BASE_TITLE), nca(0, BASE_TITLE), nca(1, BASE_TITLE)])
        with self.assertRaisesRegex(ValueError, "Mixed-title"):
            program_nca([nca(0, UPDATE_TITLE), nca(1, BASE_TITLE)])
        with self.assertRaisesRegex(ValueError, "another game"):
            program_nca([nca(0, UPDATE_TITLE), nca(1, UPDATE_TITLE)], update=True)
        with self.assertRaisesRegex(ValueError, "base Meta"):
            program_nca([nca(0, BASE_TITLE)])


if __name__ == "__main__":
    unittest.main()
