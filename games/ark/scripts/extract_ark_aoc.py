#!/usr/bin/env python3
"""Extract ARK: Survival Evolved Add-On Content (DLC) NCAs from an XCI/NSP into DMROMFS1 .img files.

Each PublicData NCA under title range 0100D4A00B285001..0100D4A00B2850FF (base title + 0x1000 + index)
is IVFC-verified via extract_romfs.verify_ivfc and repacked into extracted/<ver>/aoc/<index>.img in the
DMROMFS1 layout read by runtime/ark_aoc.c.
"""
import argparse
import struct
import tempfile
from pathlib import Path

from extract_exefs import (
    common_tickets,
    container_entries,
    load_keys,
    nca_ctr_key,
    nca_inventory,
    record_offset,
    require,
)
from extract_romfs import index_romfs, verify_ivfc

BASE_TITLE_ID = 0x0100D4A00B284000
AOC_BASE_ID = BASE_TITLE_ID + 0x1000
CONTENT_TYPE_PUBLIC_DATA = 5


def pack_dmromfs(romfs_bin: Path, out_img: Path) -> int:
    """Convert a standard Nintendo RomFS image into a DMROMFS1 .img file."""
    files = index_romfs(romfs_bin)

    # Build directory tree: dir_path -> (subdirs_dict, files_list)
    root = {"dirs": {}, "files": []}
    for rec in files:
        rel = rec["path"].lstrip("/")
        parts = [p for p in rel.split("/") if p]
        if not parts:
            continue
        cur = root
        for part in parts[:-1]:
            cur = cur["dirs"].setdefault(part, {"dirs": {}, "files": []})
        cur["files"].append((parts[-1], int(rec["offset"]), int(rec["size"])))

    # Flatten tree in BFS order so every directory's children are contiguous.
    # Node tuple: [a, b, name_bytes, is_file, src_offset_or_None]
    nodes = [[0, 0, b"", 0, None]]
    queue = [(0, root)]
    while queue:
        idx, folder = queue.pop(0)
        first_child = len(nodes)
        for dname in sorted(folder["dirs"]):
            child_idx = len(nodes)
            nodes.append([0, 0, dname.encode("utf-8"), 0, None])
            queue.append((child_idx, folder["dirs"][dname]))
        for fname, src_off, fsize in sorted(folder["files"], key=lambda x: x[0]):
            nodes.append([0, fsize, fname.encode("utf-8"), 1, src_off])
        nodes[idx][0] = first_child
        nodes[idx][1] = len(nodes) - first_child

    out_img.parent.mkdir(parents=True, exist_ok=True)
    tmp_img = out_img.with_suffix(".img.tmp")
    with romfs_bin.open("rb") as src, tmp_img.open("wb") as dst:
        dst.write(b"\x00" * 32)  # header placeholder
        data_pos = 32
        for node in nodes:
            if node[3] != 1:
                continue
            pad = (-data_pos) & 15
            if pad:
                dst.write(b"\x00" * pad)
                data_pos += pad
            node[0] = data_pos
            rem = node[1]
            src.seek(node[4])
            while rem > 0:
                chunk = src.read(min(rem, 8 << 20))
                require(bool(chunk), "Truncated RomFS data while packing DMROMFS1")
                dst.write(chunk)
                rem -= len(chunk)
                data_pos += len(chunk)

        pad = (-data_pos) & 15
        if pad:
            dst.write(b"\x00" * pad)
            data_pos += pad
        idx_off = data_pos

        str_pool = bytearray()
        node_blob = bytearray()
        for a, b, name_b, is_file, _ in nodes:
            name_off = len(str_pool)
            str_pool.extend(name_b)
            str_pool.append(0)
            node_blob.extend(struct.pack("<QQIHH", a, b, name_off, len(name_b), is_file))

        dst.write(node_blob)
        dst.write(str_pool)
        idx_sz = len(node_blob) + len(str_pool)
        dst.seek(0)
        dst.write(struct.pack("<8sQQQ", b"DMROMFS1", idx_off, idx_sz, len(nodes)))

    tmp_img.replace(out_img)
    return len(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("containers", nargs="+", type=Path, help="Combined XCI and/or DLC NSP files")
    parser.add_argument("--keys", type=Path, required=True, help="Path to prod.keys")
    parser.add_argument("--output", type=Path, default=Path("extracted/v1114112/aoc"), help="Output aoc/ directory")
    args = parser.parse_args()

    keys = load_keys(args.keys)
    args.output.mkdir(parents=True, exist_ok=True)
    extracted = []

    for container in args.containers:
        with container.open("rb") as f:
            _, entries = container_entries(f, container.stat().st_size)
            tickets = common_tickets(f, entries)
            for rec, hdr in nca_inventory(f, entries, keys):
                if rec.get("content_type") != CONTENT_TYPE_PUBLIC_DATA:
                    continue
                tid = int(rec["title_id"], 16)
                if not (AOC_BASE_ID < tid <= AOC_BASE_ID + 255):
                    continue
                aoc_index = tid - AOC_BASE_ID
                out_img = args.output / f"{aoc_index}.img"
                ctr_key = nca_ctr_key(hdr, keys, tickets)
                with tempfile.TemporaryDirectory(prefix=f"ark-aoc-{aoc_index}-") as tmp:
                    romfs_bin = Path(tmp) / "romfs.bin"
                    verify_ivfc(f, record_offset(rec), hdr, ctr_key, romfs_bin)
                    nfiles = pack_dmromfs(romfs_bin, out_img)
                extracted.append((aoc_index, nfiles, out_img))
                print(f"[ark-aoc] DLC #{aoc_index} ({tid:016x}): {nfiles} files -> {out_img}", flush=True)

    print(f"[ark-aoc] done: {len(extracted)} DLC pack(s) extracted", flush=True)


if __name__ == "__main__":
    main()
