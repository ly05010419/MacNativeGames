#!/usr/bin/env python3
"""Merge an update NSP's RomFS (BKTR) over the base NSP's RomFS in one pass, reading the base straight from its NSP.

    python3 scripts/merge_nsp_romfs.py <base.nsp> <update.nsp> --keys prod.keys --output <work>/extracted/local/romfs

Mario Kart 8 Deluxe comes as two files: the base game (v0, a 7.3 GB NSP; its Program NCA is key-area encrypted, so
the base NSP needs no ticket) and the 4.0.1 update (a patch NSP with its common ticket). This script takes the base
Program NCA from the base NSP and the update's patch NCA from the update NSP, and reuses the Zelda line's merge as it
is: games/pla's bucket trees, indirect and AES-CTR-Ex reads and the six-level IVFC check of the merged image, with
`CardBase` (scripts/nca_romfs_section.py: the base RomFS section decrypted on demand, here from the base NSP) in place
of an extracted base image. Copied from games/aocx (third_party/COPIES.md); only the titles are this game's.

Integrity: every block of the merged image is checked against the update's IVFC hash tree (all six levels), which covers
the bytes taken from the base too; RSA signatures are not checked (as the other extraction scripts). Keys stay in memory.
Writes romfs.bin and index.json (games/pla's report shape, which scripts/prepare_runtime.py reads).
"""
import argparse
import json
import struct
import sys
from pathlib import Path

GAMES = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(GAMES / 'pla/scripts'))
from pla_artifact_paths import outside_source  # noqa: E402
from extract_exefs import (require, load_keys, container_entries, common_tickets, nca_inventory,  # noqa: E402
                           program_nca, nca_ctr_key)
from extract_romfs import index_romfs  # noqa: E402
import merge_romfs  # noqa: E402
from merge_romfs import Ctr, Ranges, bucket_tree, ctr_ex_row, indirect_row, upper_iv, verify_ivfc  # noqa: E402
from nca_romfs_section import CardBase, romfs_section  # noqa: E402

TITLE = '0100152000022000'          # assets/expected-4.0.1.json title_id
UPDATE_TITLE = '0100152000022800'   # and its update_title_id


class Patched(merge_romfs.Patched):
    """games/pla's patched section, with the other extent of the AES-CTR-Ex table. The table itself is plain AES-CTR,
    and its extent says what it covers: up to itself, the indirect table included (the games games/pla's merge was
    written for), or only the data before the indirect table, which is then plain AES-CTR too. Mario Kart 8 Deluxe
    4.0.1's ends at the indirect table (2026-12-09: indirect table at 0x11fe92400, 0x18000 bytes; AES-CTR-Ex table at
    0x11feaa400, covering 0x0-0x11fe92400 in 1,106 rows), as Super Mario Odyssey 1.4.1's does: the constructor is
    games/odyssey/third_party/by3-scripts/merge_romfs.py's, which reads both. A wrong choice fails the indirect
    table's bucket checks or the IVFC hashes; the reads are games/pla's."""

    def __init__(self, ctr, start, end, fs, base):   # noqa: super().__init__ is the extent check this replaces
        ind_off, ind_size = struct.unpack_from('<QQ', fs, 0x100)
        ex_off, ex_size = struct.unpack_from('<QQ', fs, 0x120)
        gen0, self.secure = struct.unpack_from('<II', fs, 0x140)
        require(fs[4] == 4, 'Expected an AES-CTR-Ex (BKTR) update section')
        require(ind_off + ind_size <= ex_off and ex_off + ex_size <= end - start, 'Patch tables out of bounds')
        plain = upper_iv(gen0, self.secure)
        ex_rows, ex_total = bucket_tree(lambda o, n: ctr.read(start + ex_off + o, n, plain), ex_size,
                                        fs[0x130:0x140], 0x10, ctr_ex_row)
        require(ex_total in (ex_off, ind_off), 'AES-CTR-Ex table must cover the section up to itself or up to the indirect table')
        self.ctr, self.start, self.base, self.ex = ctr, start, base, Ranges(ex_rows)
        read_table = (lambda o, n: self.update_data(ind_off + o, n)) if ex_total == ex_off else \
                     (lambda o, n: ctr.read(start + ind_off + o, n, plain))
        ind_rows, total = bucket_tree(read_table, ind_size, fs[0x110:0x120], 0x14, indirect_row)
        require(all(r[3] in (0, 1) for r in ind_rows), 'Indirect storage index')
        self.total, self.ind, self.data_size = total, Ranges(ind_rows), ind_off
        self.from_base = self.from_update = 0


def open_program(f, path, keys, update, title, update_title):
    """(record, header, Ctr) of the base or the update Program NCA of one NSP."""
    _, entries = container_entries(f, path.stat().st_size)
    tickets = common_tickets(f, entries)
    records = nca_inventory(f, entries, keys)
    rec, hdr = program_nca(records, update=update, title=title, update_title=update_title)
    return rec, hdr, Ctr(f, rec['nca_offset'], rec['size'], nca_ctr_key(hdr, keys, tickets))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('base', type=Path, help='the base game NSP (its Program NCA holds the full RomFS)')
    parser.add_argument('update', type=Path, help='the update NSP (its Program NCA holds the BKTR patch)')
    parser.add_argument('--keys', required=True, type=Path)
    parser.add_argument('--title', default=TITLE)
    parser.add_argument('--update-title', default=UPDATE_TITLE)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    args.output = outside_source(args.output)
    require(not (args.output / 'romfs.bin').exists(), 'romfs.bin already exists; choose a new directory')
    keys = load_keys(args.keys)
    with args.base.open('rb') as bf, args.update.open('rb') as uf:
        base_rec, base_hdr, bctr = open_program(bf, args.base, keys, False, args.title, args.update_title)
        upd_rec, upd_hdr, uctr = open_program(uf, args.update, keys, True, args.title, args.update_title)
        bstart, bend, bfs = romfs_section(base_hdr)
        ustart, uend, ufs = romfs_section(upd_hdr)
        patched = Patched(uctr, ustart, uend, ufs, CardBase(bctr, bstart, bend - bstart, bfs))
        args.output.mkdir(parents=True, exist_ok=True)
        image = args.output / 'romfs.bin'
        counts, size, sha = verify_ivfc(ufs, patched.total, patched.read, image)
    files = index_romfs(image)
    report = dict(status='pass', base=dict(source=str(args.base.resolve()), source_size=args.base.stat().st_size),
                  update=dict(source=str(args.update.resolve()), source_size=args.update.stat().st_size),
                  base_program=base_rec, update_program=upd_rec, ivfc_blocks=counts, romfs_size=size,
                  romfs_sha256=sha, bytes_from_base=patched.from_base, bytes_from_update=patched.from_update,
                  files=files, integrity='FS headers and all six IVFC levels of the merged image verified (the base '
                  'bytes read from the base NSP); RSA signatures not checked')
    (args.output / 'index.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(dict(status='pass', file_count=len(files), size=size, sha256=sha,
                          bytes_from_base=patched.from_base, bytes_from_update=patched.from_update)), flush=True)


if __name__ == '__main__':
    main()
