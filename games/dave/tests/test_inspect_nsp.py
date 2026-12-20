"""Tests for keyless NSP table inspection. Run: python3 -I tests/test_inspect_nsp.py"""

import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from inspect_nsp import InvalidNSP, inspect


def make_nsp(entries):
    """Construct a tiny PFS0 image from (name, payload) pairs."""
    names = bytearray()
    table = bytearray()
    contents = bytearray()
    for name, payload in entries:
        pos = len(names)
        names.extend(name.encode() + b"\x00")
        table.extend(struct.pack("<QQII", len(contents), len(payload), pos, 0))
        contents.extend(payload)
    return struct.pack("<4sIII", b"PFS0", len(entries), len(names), 0) + table + names + contents


def make_ticket(title_id, rights_suffix=b"\x00" * 8):
    ticket = bytearray(0x2c0)
    struct.pack_into("<I", ticket, 0, 0x10004)  # RSA-2048/SHA-256
    ticket[0x140 + 0x160:0x140 + 0x170] = title_id.to_bytes(8, "big") + rights_suffix
    return bytes(ticket)


class NSPInspectionTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "test.nsp"

    def test_valid_container_only_lists_files(self):
        self.path.write_bytes(make_nsp([("a.nca", b"encrypted"), ("b.cnmt.nca", b"meta")]))
        result = inspect(self.path)
        self.assertEqual([f["name"] for f in result["files"]], ["a.nca", "b.cnmt.nca"])
        self.assertEqual([f["size"] for f in result["files"]], [9, 4])
        self.assertEqual(result["files"][0]["offset"], 16 + 2 * 24 + len("a.nca\x00b.cnmt.nca\x00"))
        self.assertIn("not verified", result["note"])

    def test_invalid_and_short_headers(self):
        for payload in (b"", b"PFS0", b"NCA3" + bytes(12)):
            with self.subTest(payload=payload):
                self.path.write_bytes(payload)
                with self.assertRaises(InvalidNSP):
                    inspect(self.path)

    def test_rejects_bad_offsets_and_overlaps(self):
        blob = bytearray(make_nsp([("one.nca", b"12"), ("two.nca", b"34")]))
        struct.pack_into("<Q", blob, 16, 10000)
        self.path.write_bytes(blob)
        with self.assertRaisesRegex(InvalidNSP, "beyond"):
            inspect(self.path)
        struct.pack_into("<Q", blob, 16, 0)
        struct.pack_into("<Q", blob, 16 + 24, 1)
        self.path.write_bytes(blob)
        with self.assertRaisesRegex(InvalidNSP, "overlapping"):
            inspect(self.path)

    def test_ticket_roles_and_filename_consistency(self):
        base = 0x010097F018538000
        for title, role in ((base, "base"), (base + 0x800, "update"),
                            (base + 0x1001, "dlc"), (0x0100000000000000, "unknown")):
            with self.subTest(role=role):
                rights_id = title.to_bytes(8, "big") + bytes(8)
                self.path.write_bytes(make_nsp([(rights_id.hex() + ".tik", make_ticket(title))]))
                self.assertEqual(inspect(self.path)["tickets"],
                                 [{"title_id_claim": f"{title:016X}", "role_claim": role}])
        self.path.write_bytes(make_nsp([("0" * 32 + ".tik", make_ticket(base))]))
        with self.assertRaisesRegex(InvalidNSP, "does not match"):
            inspect(self.path)

    def test_rejects_truncated_ticket(self):
        self.path.write_bytes(make_nsp([("short.tik", bytes(4))]))
        with self.assertRaisesRegex(InvalidNSP, "signature type"):
            inspect(self.path)
        self.path.write_bytes(make_nsp([("short.tik", make_ticket(0)[:4])]))
        with self.assertRaisesRegex(InvalidNSP, "rights ID"):
            inspect(self.path)

    def test_rejects_duplicate_and_path_names(self):
        for names in (["dup", "dup"], ["../outside"], ["nested/file"]):
            with self.subTest(names=names):
                self.path.write_bytes(make_nsp([(name, b"x") for name in names]))
                with self.assertRaises(InvalidNSP):
                    inspect(self.path)

    def test_rejects_unterminated_string_and_oversize_table(self):
        blob = make_nsp([("entry", b"data")])
        pos = 16 + 24 + len("entry")
        self.path.write_bytes(blob[:pos] + b"!" + blob[pos + 1:])
        with self.assertRaisesRegex(InvalidNSP, "Unterminated|unterminated"):
            inspect(self.path)
        self.path.write_bytes(struct.pack("<4sIII", b"PFS0", 99999, 0, 0))
        with self.assertRaisesRegex(InvalidNSP, "limits"):
            inspect(self.path)


if __name__ == "__main__":
    unittest.main()
