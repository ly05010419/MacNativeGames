#!/usr/bin/env python3
"""Extract ARK: Survival Evolved Add-On Content (DLC) NCAs from an XCI/NSP into DMROMFS1 .img files.

Each PublicData NCA under title range 0100D4A00B285001..0100D4A00B2850FF (base title + 0x1000 + index)
is IVFC-verified via extract_romfs.verify_ivfc and repacked into extracted/<ver>/aoc/<index>.img in the
DMROMFS1 layout read by runtime/ark_aoc.c.
"""
from concurrent.futures import ProcessPoolExecutor
import argparse
import hashlib
import os
import struct
import tempfile
from pathlib import Path
from cryptography.hazmat.primitives.ciphers import modes

from extract_exefs import (
    common_tickets,
    container_entries,
    decrypt,
    load_keys,
    nca_ctr_key,
    nca_inventory,
    read_at,
    record_offset,
    require,
)
from extract_romfs import index_romfs

BASE_TITLE_ID = 0x0100D4A00B284000
AOC_BASE_ID = BASE_TITLE_ID + 0x1000
CONTENT_TYPE_PUBLIC_DATA = 5
IVFC_CHUNK = 16 << 20


def verify_ivfc_fast(f, nca_offset, hdr, ctr_key, image_path):
    """Verify FS header hash + all six IVFC levels using zero-copy memoryviews."""
    sha256 = hashlib.sha256
    for i in range(4):
        start, end = struct.unpack_from('<II', hdr, 0x240 + i * 16)
        if not start:
            continue
        fs = hdr[0x400 + 512 * i:0x600 + 512 * i]
        require(sha256(fs).digest() == hdr[0x280 + 32 * i:0x2a0 + 32 * i], 'FS header hash')
        if fs[2:5] != bytes([0, 3, 3]):
            continue
        require(fs[8:12] == b'IVFC' and struct.unpack_from('<III', fs, 12) == (0x20000, 32, 7), 'Unsupported IVFC layout')
        levels = [struct.unpack_from('<QQII', fs, 0x18 + j * 24) for j in range(6)]
        iv_prefix = fs[0x140:0x148][::-1]
        sec_off = start * 512
        sec_size = (end - start) * 512

        def read(relative, size):
            require(0 <= relative <= relative + size <= sec_size, 'Section bounds')
            absolute = sec_off + relative
            aligned = absolute & ~15
            skip = absolute - aligned
            iv = iv_prefix + (aligned // 16).to_bytes(8, 'big')
            return decrypt(ctr_key, modes.CTR(iv), read_at(f, nca_offset + aligned, size + skip))[skip:]

        image_path.parent.mkdir(parents=True, exist_ok=True)
        digest = sha256()
        counts = []
        parent = fs[0xc8:0xe8]
        with image_path.open('wb') as image:
            for level, (offset, size, power, reserved) in enumerate(levels):
                require(12 <= power <= 24 and reserved == 0, 'IVFC block size')
                block = 1 << power
                require(len(parent) >= (size + block - 1) // block * 32, 'IVFC parent size')
                captured = bytearray() if level < 5 else None
                pview = memoryview(parent)
                index = 0
                for pos in range(0, size, IVFC_CHUNK):
                    chunk = read(offset + pos, min(IVFC_CHUNK, size - pos))
                    mv = memoryview(chunk)
                    n_full = (len(chunk) // block) * block
                    for j in range(0, n_full, block):
                        require(sha256(mv[j:j + block]).digest() == pview[index * 32:(index + 1) * 32],
                                f'IVFC level {level} block {index} failed')
                        index += 1
                    if n_full < len(chunk):
                        tail = bytes(mv[n_full:]) + bytes(block - (len(chunk) - n_full))
                        require(sha256(tail).digest() == pview[index * 32:(index + 1) * 32],
                                f'IVFC level {level} block {index} failed')
                        index += 1
                    if captured is not None:
                        captured.extend(chunk)
                    else:
                        image.write(chunk)
                        digest.update(chunk)
                counts.append(index)
                if captured is not None:
                    parent = bytes(captured)
        return dict(section=i, ivfc_blocks=counts, romfs_size=levels[-1][1], romfs_sha256=digest.hexdigest())
    raise ValueError('No supported RomFS found')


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
                chunk = src.read(min(rem, 16 << 20))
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


def _extract_one(job):
    container, nca_offset, hdr, ctr_key, tid, aoc_index, out_dir = job
    out_img = out_dir / f"{aoc_index}.img"
    with container.open("rb") as f:
        with tempfile.TemporaryDirectory(prefix=f".tmp-aoc-{aoc_index}-", dir=out_dir) as tmp:
            romfs_bin = Path(tmp) / "romfs.bin"
            verify_ivfc_fast(f, nca_offset, hdr, ctr_key, romfs_bin)
            nfiles = pack_dmromfs(romfs_bin, out_img)
    return aoc_index, tid, nfiles, out_img


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("containers", nargs="+", type=Path, help="Combined XCI and/or DLC NSP files")
    parser.add_argument("--keys", type=Path, required=True, help="Path to your own keys file")
    parser.add_argument("--output", type=Path, default=Path("extracted/v1114112/aoc"), help="Output aoc/ directory")
    parser.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 4), help="Parallel worker processes")
    args = parser.parse_args()

    keys = load_keys(args.keys)
    args.output.mkdir(parents=True, exist_ok=True)
    jobs = []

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
                ctr_key = nca_ctr_key(hdr, keys, tickets)
                jobs.append((container, record_offset(rec), hdr, ctr_key, tid, aoc_index, args.output))

    jobs.sort(key=lambda j: j[5])
    extracted = []
    if len(jobs) <= 1 or args.jobs <= 1:
        results = [_extract_one(j) for j in jobs]
    else:
        with ProcessPoolExecutor(max_workers=min(args.jobs, len(jobs))) as pool:
            results = list(pool.map(_extract_one, jobs))

    for aoc_index, tid, nfiles, out_img in results:
        extracted.append((aoc_index, nfiles, out_img))
        print(f"[ark-aoc] DLC #{aoc_index} ({tid:016x}): {nfiles} files -> {out_img}", flush=True)

    print(f"[ark-aoc] done: {len(extracted)} DLC pack(s) extracted", flush=True)


if __name__ == "__main__":
    main()
