#!/usr/bin/env python3
"""Join the base game (NSP or card image) and a separate update NSP into one NSP (PFS0), the single game file the build reads.

    python3 scripts/merge_nsp.py BASE.nsp UPDATE.nsp --output Odyssey_build/input/joined.nsp [--keys prod.keys]

Every entry of both files is copied unchanged (NCAs, tickets, certificates); a name both files carry must hold the same
bytes. A card image gives the entries of its secure partition. With --keys the NCA headers are read, and when the base file
came with an update of its own, that update's program and metadata are left out: the update given is the one to build (the
site's reports 975, 977-979: a "1.3.0" base with the 1.4.1 update held two, which step 2 refuses). The output is written next
to itself and renamed when complete.
"""

import argparse
import hashlib
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "third_party" / "totk-scripts"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from extract_exefs import container_entries, load_keys, nca_inventory, partition_entries, require  # noqa: E402
from inspect_input import UPDATE_TITLE, is_update_program  # noqa: E402

CHUNK = 8 << 20


def digest(f, start, length):
    h = hashlib.sha256()
    f.seek(start)
    while length:
        block = f.read(min(CHUNK, length))
        require(block, "Truncated input")
        h.update(block)
        length -= len(block)
    return h.digest()


def own_update(records):
    """The names of a file's update: its patch Program NCA and its Meta NCA."""
    return {r["name"] for r, h in records if is_update_program(r, h) or (r["content_type"] == 1 and r["title_id"] == UPDATE_TITLE)}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("nsp", type=Path, nargs="+", help="the base game (NSP or card image), then the update NSP")
    p.add_argument("--output", type=Path, required=True)
    p.add_argument("--keys", type=Path, help="prod.keys from your own Switch: leave out an update the base file came with")
    args = p.parse_args()
    require(len(args.nsp) >= 2, "Give the base NSP and the update NSP")

    sources = [path.open("rb") for path in args.nsp]
    keys = load_keys(args.keys) if args.keys else None
    held = [container_entries(f, path.stat().st_size)[1] for path, f in zip(args.nsp, sources)]
    updates = [own_update(nca_inventory(f, items, keys)) if args.keys else set() for f, items in zip(sources, held)]
    entries, seen = [], {}
    for index, (path, f) in enumerate(zip(args.nsp, sources)):
        superseded = updates[index] - updates[-1] if index < len(sources) - 1 and updates[-1] else set()
        if superseded:
            print(f"{path.name} came with an update of its own: the update given is used instead")
        for name, start, length in held[index]:
            if name in superseded:
                continue
            if name in seen:
                other = entries[seen[name]]
                require(other[3] == length and digest(sources[other[0]], other[2], length) == digest(f, start, length),
                        f"{name} differs between {args.nsp[other[0]].name} and {path.name}")
                continue
            seen[name] = len(entries)
            entries.append((index, name, start, length))

    strings = b"".join(name.encode() + b"\0" for _, name, _, _ in entries)
    strings += b"\0" * (-(16 + 24 * len(entries) + len(strings)) % 0x20)
    table, offset, name_at = [], 0, 0
    for _, name, _, length in entries:
        table.append(struct.pack("<QQII", offset, length, name_at, 0))
        offset += length
        name_at += len(name.encode()) + 1
    header = b"PFS0" + struct.pack("<II", len(entries), len(strings)) + b"\0" * 4 + b"".join(table) + strings

    args.output.parent.mkdir(parents=True, exist_ok=True)
    partial = args.output.with_name(args.output.name + ".partial")
    with partial.open("wb") as out:
        out.write(header)
        for index, _, start, length in entries:
            f = sources[index]
            f.seek(start)
            while length:
                block = f.read(min(CHUNK, length))
                require(block, "Truncated input")
                out.write(block)
                length -= len(block)
    for f in sources:
        f.close()
    with partial.open("rb") as f:
        require(len(partition_entries(f, 0, partial.stat().st_size)) == len(entries), "Merged NSP does not read back")
    partial.replace(args.output)
    print(f"{len(entries)} entries from {len(args.nsp)} files -> {args.output} ({args.output.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
