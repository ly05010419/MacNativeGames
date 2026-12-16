#!/usr/bin/env python3
"""Merge a dense or sparse ARK base Program NCA and its BKTR update Program NCA (from two files or one combined XCI).

Verifies all six IVFC levels of the merged RomFS image and indexes its files into <output>/index.json + romfs.bin
without requiring an external hactool binary. Adapted cleanly from games/by3/scripts/merge_romfs.py.
"""
import argparse
import bisect
import hashlib
import json
import struct
import sys
import tempfile
from pathlib import Path
from cryptography.hazmat.primitives.ciphers import modes

sys.path.insert(0, str(Path(__file__).resolve().parent))
from extract_exefs import (
    ARK_BASE_TITLE,
    common_tickets,
    container_entries,
    decrypt,
    load_keys,
    nca_ctr_key,
    read_at,
    read_nca_header,
    require,
)
from extract_romfs import index_romfs

NODE = 0x4000
CHUNK = 16 << 20


def program_header(f, entries, keys, title, *, want_bktr):
    """Select base (want_bktr=False) or update (want_bktr=True) Program NCA."""
    found = []
    for name, offset, length in entries:
        if not name.lower().endswith('.nca') or name.lower().endswith('.cnmt.nca'):
            continue
        hdr = read_nca_header(f, offset, length, keys)
        if hdr[0x205] == 0 and f'{struct.unpack_from("<Q", hdr, 0x210)[0]:016X}' == title:
            has_bktr = any(hdr[0x400 + i * 512 + 4] == 4 for i in range(4))
            if has_bktr == want_bktr:
                found.append((dict(name=name, nca_offset=offset, size=length), hdr))
    require(len(found) == 1, f'Expected one {"update BKTR" if want_bktr else "base"} Program NCA for {title}')
    return found[0]


def romfs_section(hdr):
    for i in range(4):
        start, end = struct.unpack_from('<II', hdr, 0x240 + 16 * i)
        fs = hdr[0x400 + 512 * i:0x600 + 512 * i]
        if start and fs[2:4] == b'\x00\x03':
            require(hashlib.sha256(fs).digest() == hdr[0x280 + 32 * i:0x2a0 + 32 * i], 'FS header hash mismatch')
            return start * 512, end * 512, fs
    raise ValueError('No RomFS section')


class Ctr:
    """AES-CTR over the NCA body at absolute NCA offsets."""

    def __init__(self, f, nca_offset, nca_size, key):
        self.f, self.base, self.size, self.key = f, nca_offset, nca_size, key

    def raw(self, absolute, size):
        require(0 <= absolute and absolute + size <= self.size, 'Read past the stored NCA')
        return read_at(self.f, self.base + absolute, size)

    def read(self, absolute, size, upper):
        aligned = absolute & ~15
        data = self.raw(aligned, size + absolute - aligned)
        return decrypt(self.key, modes.CTR(upper + (aligned // 16).to_bytes(8, 'big')), data)[absolute - aligned:]


def upper_iv(generation, secure):
    return struct.pack('>II', secure, generation)


def bucket_tree(read, size, header, entry_size, unpack):
    magic, version, count = struct.unpack_from('<4sIi', header, 0)
    require(magic == b'BKTR' and version == 1 and count >= 0, 'Unsupported bucket tree header')
    if count == 0:
        return [], 0
    per_set = (NODE - 16) // entry_size
    sets = -(-count // per_set)
    require(sets <= (NODE - 16) // 8, 'Bucket trees with L2 nodes are unsupported')
    require(size == NODE * (1 + sets), 'Bucket tree size does not match its entry count')
    l1 = read(0, NODE)
    index, l1_count, total = struct.unpack_from('<iiq', l1, 0)
    require(index == 0 and l1_count == sets, 'Bucket tree L1 node')
    out = []
    for s in range(sets):
        node = read(NODE * (1 + s), NODE)
        index, n, end = struct.unpack_from('<iiq', node, 0)
        require(index == s and 0 < n <= per_set, 'Bucket tree entry set')
        first = struct.unpack_from('<q', l1, 16 + 8 * s)[0] if s else 0
        rows = [unpack(node, 16 + entry_size * k) for k in range(n)]
        require(rows[0][0] == first, 'Bucket tree entry set offset')
        for k, row in enumerate(rows):
            stop = rows[k + 1][0] if k + 1 < n else end
            require(row[0] < stop, 'Bucket tree entries out of order')
            out.append((row[0], stop) + tuple(row[1:]))
    require(len(out) == count and out[-1][1] == total, 'Bucket tree entry count / end offset')
    return out, total


def indirect_row(node, at):
    return struct.unpack_from('<qqi', node, at)


def ctr_ex_row(node, at):
    offset, encryption, generation = struct.unpack_from('<qB3xi', node, at)
    return offset, encryption, generation


class Ranges:
    def __init__(self, rows):
        self.rows, self.starts = rows, [r[0] for r in rows]

    def split(self, offset, size):
        i = bisect.bisect_right(self.starts, offset) - 1
        while size:
            require(0 <= i < len(self.rows) and self.rows[i][0] <= offset < self.rows[i][1], 'Read outside the table')
            row = self.rows[i]
            n = min(size, row[1] - offset)
            yield row, offset - row[0], n
            offset += n
            size -= n
            i += 1


class DenseBase:
    def __init__(self, ctr, start, end, fs):
        require(fs[4] == 3, 'Dense base: expected an AES-CTR section')
        gen0, self.secure = struct.unpack_from('<II', fs, 0x140)
        self.ctr, self.start, self.upper = ctr, start, upper_iv(gen0, self.secure)
        self.size, self.stored = end - start, 0

    def read(self, offset, size):
        require(0 <= offset and offset + size <= self.size, 'Dense base read out of bounds')
        self.stored += size
        return self.ctr.read(self.start + offset, size, self.upper)


class SparseBase:
    def __init__(self, ctr, start, end, fs):
        boff, bsize = struct.unpack_from('<QQ', fs, 0x148)
        self.phys, generation = struct.unpack_from('<QH', fs, 0x168)
        require(generation != 0, 'Base RomFS is not sparse')
        require(self.phys == start, 'Sparse layout with moved section start is unsupported')
        gen0, self.secure = struct.unpack_from('<II', fs, 0x140)
        self.ctr, self.start, self.upper = ctr, start, upper_iv(gen0, self.secure)
        meta_upper = upper_iv(generation << 16, self.secure)
        rows, total = bucket_tree(lambda o, n: ctr.read(self.phys + boff + o, n, meta_upper), bsize,
                                  fs[0x158:0x168], 0x14, indirect_row)
        require(total == end - start, 'Sparse table does not cover the section')
        require(all(r[3] in (0, 1) for r in rows), 'Sparse storage index')
        self.map, self.data_size, self.stored = Ranges(rows), boff, 0

    def read(self, offset, size):
        out = bytearray()
        for (_, _, phys, storage), within, n in self.map.split(offset, size):
            if storage == 1:
                out += bytes(n)
                continue
            p = phys + within
            require(p + n <= self.data_size, 'Sparse data out of bounds')
            absolute = self.start + offset + len(out)
            pad = absolute & 15
            data = bytes(pad) + self.ctr.raw(self.phys + p, n)
            out += decrypt(self.ctr.key, modes.CTR(self.upper + ((absolute - pad) // 16).to_bytes(8, 'big')), data)[pad:]
            self.stored += n
        return bytes(out)


class Patched:
    def __init__(self, ctr, start, end, fs, base):
        ind_off, ind_size = struct.unpack_from('<QQ', fs, 0x100)
        ex_off, ex_size = struct.unpack_from('<QQ', fs, 0x120)
        gen0, self.secure = struct.unpack_from('<II', fs, 0x140)
        require(fs[4] == 4, 'Expected an AES-CTR-Ex (BKTR) update section')
        require(ind_off + ind_size <= ex_off and ex_off + ex_size <= end - start, 'Patch tables out of bounds')
        plain = upper_iv(gen0, self.secure)
        ex_rows, ex_total = bucket_tree(lambda o, n: ctr.read(start + ex_off + o, n, plain), ex_size,
                                        fs[0x130:0x140], 0x10, ctr_ex_row)
        require(ex_total == ex_off, 'AES-CTR-Ex table must cover the section up to itself')
        self.ctr, self.start, self.base, self.ex = ctr, start, base, Ranges(ex_rows)
        ind_rows, total = bucket_tree(lambda o, n: self.update_data(ind_off + o, n), ind_size,
                                      fs[0x110:0x120], 0x14, indirect_row)
        require(all(r[3] in (0, 1) for r in ind_rows), 'Indirect storage index')
        self.total, self.ind, self.data_size = total, Ranges(ind_rows), ind_off
        self.from_base = self.from_update = 0

    def update_data(self, offset, size):
        out = bytearray()
        for (_, _, encryption, generation), _, n in self.ex.split(offset, size):
            absolute = self.start + offset + len(out)
            if encryption == 1:
                out += self.ctr.raw(absolute, n)
            else:
                require(encryption == 0, 'AES-CTR-Ex encryption value')
                out += self.ctr.read(absolute, n, upper_iv(generation, self.secure))
        return bytes(out)

    def read(self, offset, size):
        out = bytearray()
        for (_, _, target, storage), within, n in self.ind.split(offset, size):
            if storage == 0:
                out += self.base.read(target + within, n)
                self.from_base += n
            else:
                require(target + within + n <= self.data_size, 'Update data out of bounds')
                out += self.update_data(target + within, n)
                self.from_update += n
        return bytes(out)


def verify_ivfc(fs, size, read, image_path):
    """Verify all six IVFC levels using zero-copy memoryviews; stream level 6 to image_path."""
    require(fs[8:12] == b'IVFC' and struct.unpack_from('<III', fs, 12) == (0x20000, 32, 7), 'Unsupported IVFC layout')
    levels = [struct.unpack_from('<QQII', fs, 0x18 + j * 24) for j in range(6)]
    parent, counts, digest = fs[0xc8:0xe8], [], hashlib.sha256()
    sha256 = hashlib.sha256
    with image_path.open('wb') as image:
        for level, (offset, length, power, reserved) in enumerate(levels):
            require(12 <= power <= 24 and reserved == 0 and offset + length <= size, 'IVFC level layout')
            block = 1 << power
            require(len(parent) >= (length + block - 1) // block * 32, 'IVFC parent size')
            captured = bytearray() if level < 5 else None
            pview = memoryview(parent)
            index = 0
            for pos in range(0, length, CHUNK):
                chunk = read(offset + pos, min(CHUNK, length - pos))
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
                    if pos % (1 << 30) < CHUNK:
                        print(f'IVFC level {level}: {pos >> 30} / {length >> 30} GiB', flush=True)
            counts.append(index)
            if captured is not None:
                parent = bytes(captured)
            print(f'IVFC level {level}: {index} blocks verified', flush=True)
    return counts, levels[-1][1], digest.hexdigest()


def open_program(path: Path, keys, title: str, *, want_bktr: bool):
    f = path.open('rb')
    _, entries = container_entries(f, path.stat().st_size)
    record, hdr = program_header(f, entries, keys, title, want_bktr=want_bktr)
    key = nca_ctr_key(hdr, keys, common_tickets(f, entries))
    return f, record, hdr, Ctr(f, record['nca_offset'], record['size'], key)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path, help='Combined 2.0.15 XCI, or base XCI/NSP')
    parser.add_argument('update', nargs='?', type=Path, default=None, help='Optional separate update NSP')
    parser.add_argument('--keys', required=True, type=Path)
    parser.add_argument('--title', default=ARK_BASE_TITLE)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    require(not args.output.exists(), 'Output already exists; choose a new directory')

    keys = load_keys(args.keys)
    update_path = args.update or args.base
    bf, brec, bhdr, bctr = open_program(args.base, keys, args.title, want_bktr=False)
    uf, urec, uhdr, uctr = open_program(update_path, keys, args.title, want_bktr=True)
    with bf, uf:
        bsec = romfs_section(bhdr)
        gen = struct.unpack_from('<QH', bsec[2], 0x168)[1]
        base = DenseBase(bctr, *bsec) if gen == 0 else SparseBase(bctr, *bsec)
        ustart, uend, ufs = romfs_section(uhdr)
        patched = Patched(uctr, ustart, uend, ufs, base)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='.merge-romfs-', dir=args.output.parent) as tmp:
            stage = Path(tmp) / 'out'
            stage.mkdir()
            image = stage / 'romfs.bin'
            counts, size, sha = verify_ivfc(ufs, patched.total, patched.read, image)
            files = index_romfs(image)
            report = dict(
                status='pass',
                base=dict(source=str(args.base.resolve()), source_size=args.base.stat().st_size, program=brec),
                update=dict(source=str(update_path.resolve()), source_size=update_path.stat().st_size, program=urec),
                ivfc_blocks=counts,
                romfs_size=size,
                romfs_sha256=sha,
                bytes_from_base=patched.from_base,
                bytes_from_update=patched.from_update,
                base_stored_bytes_read=base.stored,
                files=files,
                integrity='FS headers and all six IVFC levels verified; RSA signatures not checked',
            )
            (stage / 'index.json').write_text(json.dumps(report, indent=2) + '\n')
            stage.rename(args.output)
        print(json.dumps(dict(status='pass', file_count=len(files), size=size, sha256=sha,
                              bytes_from_base=patched.from_base, bytes_from_update=patched.from_update)), flush=True)


if __name__ == '__main__':
    main()
