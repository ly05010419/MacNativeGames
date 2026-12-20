#!/usr/bin/env python3
"""Inspect encrypted Switch NSP container tables without keys or extracting game data.

This is a preparation tool, not a Dave the Diver port or a way to run the game.
Run it with Python's isolated mode when inspecting untrusted dumps: python3 -I scripts/inspect_nsp.py ...
"""

import argparse
import json
import struct
from pathlib import Path

MAX_ENTRIES = 4096
MAX_NAMES_BYTES = 1024 * 1024
DAVE_TITLE_ID = 0x010097F018538000  # Ticket metadata from the provided base NSP; not authenticated.
# Signed-ticket body offsets for RSA-4096, RSA-2048 and ECDSA signatures.
TICKET_BODIES = {0x10000: 0x240, 0x10001: 0x140, 0x10002: 0x80,
                 0x10003: 0x240, 0x10004: 0x140, 0x10005: 0x80}


class InvalidNSP(ValueError):
    """The input is not a bounded, well-formed PFS0 container."""


def inspect(path: Path) -> dict:
    size = path.stat().st_size
    with path.open("rb") as stream:
        header = stream.read(16)
        if len(header) != 16 or header[:4] != b"PFS0":
            raise InvalidNSP("expected a PFS0 NSP header")
        count, names_size = struct.unpack_from("<II", header, 4)
        if count > MAX_ENTRIES or names_size > MAX_NAMES_BYTES:
            raise InvalidNSP("partition table exceeds inspection limits")
        table_size = 16 + 24 * count + names_size
        if table_size > size:
            raise InvalidNSP("partition table is truncated")
        table = stream.read(24 * count)
        names = stream.read(names_size)
        if len(table) != 24 * count or len(names) != names_size:
            raise InvalidNSP("partition table is truncated")

    files = []
    used_names = set()
    for index in range(count):
        offset, length, name_offset = struct.unpack_from("<QQI", table, index * 24)
        if name_offset >= len(names):
            raise InvalidNSP("filename offset is out of bounds")
        terminator = names.find(b"\x00", name_offset)
        if terminator < 0:
            raise InvalidNSP("unterminated filename")
        try:
            name = names[name_offset:terminator].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise InvalidNSP("filename is not UTF-8") from exc
        if not name or name in (".", "..") or "/" in name or "\\" in name or "\x00" in name:
            raise InvalidNSP("unsafe filename")
        if name in used_names:
            raise InvalidNSP("duplicate filename")
        used_names.add(name)
        if offset > size - table_size or length > size - table_size - offset:
            raise InvalidNSP("file extends beyond NSP")
        files.append({"name": name, "offset": table_size + offset, "size": length})

    end = table_size
    for item in sorted(files, key=lambda file: file["offset"]):
        if item["offset"] < end:
            raise InvalidNSP("overlapping NSP entries")
        end = item["offset"] + item["size"]

    # Only the public rights ID is read from each ticket. Never read, print or save its encrypted title key.
    tickets = []
    with path.open("rb") as stream:
        for item in files:
            if not item["name"].lower().endswith(".tik"):
                continue
            if item["size"] < 4:
                raise InvalidNSP("truncated ticket")
            stream.seek(item["offset"])
            signature_type = struct.unpack("<I", stream.read(4))[0]
            if signature_type not in TICKET_BODIES:
                raise InvalidNSP("unsupported ticket signature type")
            rights_offset = TICKET_BODIES[signature_type] + 0x160
            if item["size"] < rights_offset + 16:
                raise InvalidNSP("truncated ticket rights ID")
            stream.seek(item["offset"] + rights_offset)
            rights = stream.read(16)
            if len(rights) != 16:
                raise InvalidNSP("truncated ticket rights ID")
            ticket_name = item["name"][:-4]
            if len(ticket_name) == 32 and all(c in "0123456789abcdefABCDEF" for c in ticket_name):
                if ticket_name.lower() != rights.hex():
                    raise InvalidNSP("ticket filename does not match rights ID")
            title_id = int.from_bytes(rights[:8], "big")
            role = ("base" if title_id == DAVE_TITLE_ID else
                    "update" if title_id == DAVE_TITLE_ID + 0x800 else
                    "dlc" if DAVE_TITLE_ID + 0x1000 <= title_id < DAVE_TITLE_ID + 0x2000 else
                    "unknown")
            tickets.append({"title_id_claim": f"{title_id:016X}", "role_claim": role})

    return {"path": str(path), "size": size, "files": files, "tickets": tickets,
            "note": "Only PFS0 and unsigned ticket metadata inspected; game identity, version and content not verified"}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nsp", nargs="+", type=Path, help="base, update and optional DLC NSP paths")
    args = parser.parse_args()
    records = []
    failed = False
    for path in args.nsp:
        try:
            records.append(inspect(path))
        except (OSError, InvalidNSP) as exc:
            failed = True
            records.append({"path": str(path), "error": str(exc)})
    print(json.dumps(records, indent=2, ensure_ascii=False))
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
