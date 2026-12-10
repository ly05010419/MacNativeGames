#!/usr/bin/env python3
"""The NRO modules a game loads through nn::ro (runtime/ro_host.c), rewritten for Apple silicon as its main module is.

Tears of the Kingdom, Nintendo Switch 2 Edition loads .nro/libPorterDll.Nin_Ounce_NVN2.nro.zs (porter::global, its online
services library) at boot and main calls into it, so without it the game stops at its first import. The module is game
data (in the RomFS, zstd with the game's dictionary): this script takes it from the player's imported RomFS, checks it
against the NRR the game registers (.nrr/*.nrr: the SHA-256 of every module the game may load, exactly the ones the
verified values name) and against the verified size and SHA-256 (expected-<version>.json "nro"), writes it as an NSO
(an NSO header in front of the same bytes) and rewrites it with third_party/d2r/patch_nso.py as build_app.py rewrites
main (DM_RULESET=native DM_PRIVATE_GATES=0). The outputs (rewritten/<version>/nro/<SHA-256>.patched.bin, .fixups.tsv,
.gates.tsv) must be the verified rewrite, and its gate table empty: ro_host.c maps no NRO with host gates.

usage: prepare_nro.py --version <folder> --expected <expected-<version>.json>  (in the work folder, build_app.py)"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
NRR_LAYOUTS = (0x4b0, 0x330)   # where the program ID, size and digest list start: Switch 2 SDK (larger signature block), Switch 1


def nso_from_nro(nro):
    """An NSO of the NRO's memory image, for patch_nso.py: its three segments stored uncompressed at their memory offsets
    (an NRO's file is its memory image), with its bss size, build ID and the extents of its API info, dynamic string and
    symbol tables copied over."""
    if len(nro) < 0x80 or nro[0x10:0x14] != b'NRO0':
        raise ValueError('not an NRO image')
    size = struct.unpack_from('<I', nro, 0x18)[0]
    if size != len(nro):
        raise ValueError(f'NRO size field {size:#x} differs from its {len(nro):#x} bytes')
    segments = [struct.unpack_from('<II', nro, 0x20 + 8 * i) for i in range(3)]
    end = 0
    for mem, length in segments:
        if mem != end or mem % 0x1000 or length % 0x1000:
            raise ValueError('NRO segments are not contiguous whole pages from offset 0')
        end = mem + length
    if end != len(nro):
        raise ValueError('NRO data segment does not end the file')
    header = bytearray(0x100)
    header[0:4] = b'NSO0'
    for i, (mem, length) in enumerate(segments):
        struct.pack_into('<III', header, 0x10 + 0x10 * i, 0x100 + mem, mem, length)
        struct.pack_into('<I', header, 0x60 + 4 * i, length)
    struct.pack_into('<I', header, 0x3c, struct.unpack_from('<I', nro, 0x38)[0])
    header[0x40:0x60] = nro[0x40:0x60]
    header[0x88:0xa0] = nro[0x68:0x80]
    return bytes(header) + nro


def nrr_digests(nrr, program):
    """The module digests (32-byte SHA-256 values) an NRR of program (an int) lists. Its layout is the one whose program
    ID is the game's; a list outside the file is refused."""
    if len(nrr) < 0x350 or nrr[:4] != b'NRR0':
        raise ValueError('not an NRR')
    for base in NRR_LAYOUTS:
        if base + 0x18 > len(nrr) or struct.unpack_from('<Q', nrr, base)[0] != program:
            continue
        size = struct.unpack_from('<I', nrr, base + 8)[0]
        offset, count = struct.unpack_from('<II', nrr, base + 0x10)
        if size != len(nrr) or offset < base + 0x18 or offset + 32 * count > size:
            raise ValueError(f'NRR digest list out of bounds (size {size:#x}, {count} digests at {offset:#x})')
        return {nrr[offset + 32 * i:offset + 32 * i + 32] for i in range(count)}
    raise ValueError(f'the NRR is not registered for program {program:016x}')


def modules(romfs, spec):
    """{SHA-256: NRO image} for every module spec names (expected-<version>.json "nro"), read from the imported RomFS
    (romfs: its folder, index.json and romfs.bin) and decompressed with the game's dictionaries. The NRR spec names must
    list exactly these modules; each image must have its verified size and SHA-256."""
    from prepare_shader_seed import decoder   # zstd with the game's dictionaries (Pack/ZsDic.pack.zs)
    romfs = Path(romfs)
    index = json.loads((romfs / 'index.json').read_text())
    if index.get('status') != 'pass':
        raise ValueError('RomFS has not passed integrity verification')
    files = {f['path']: f for f in index['files']}

    def read(path):
        entry = files.get(path)
        if entry is None:
            raise ValueError(f'{path} is not in the RomFS')
        with (romfs / 'romfs.bin').open('rb') as blob:
            blob.seek(entry['offset'])
            data = blob.read(entry['size'])
        if len(data) != entry['size']:
            raise ValueError(f'{path}: the RomFS image ends inside it')
        return data

    listed = nrr_digests(read(spec['nrr']), int(spec['program'], 16))
    named = {bytes.fromhex(d) for d in spec['modules']}
    if listed != named:
        extra, missing = sorted(d.hex() for d in listed - named), sorted(d.hex() for d in named - listed)
        raise ValueError(f'the NRR {spec["nrr"]} does not list the verified modules: not verified {extra}, not listed {missing}')
    decode = decoder(romfs, read)
    images = {}
    for digest, module in spec['modules'].items():
        image = decode(read(module['path']))
        if len(image) != module['size']:
            raise ValueError(f'{module["path"]}: {len(image)} bytes, the verified size is {module["size"]}')
        actual = hashlib.sha256(image).hexdigest()
        if actual != digest:
            raise ValueError(f'{module["path"]}: SHA-256 {actual} differs from the verified {digest}')
        images[digest] = image
    return images


def output_mismatches(folder, digest, want):
    """The rewrite outputs (suffix -> verified SHA-256) of NRO digest in folder that are missing or differ."""
    bad = []
    for suffix, expected in sorted(want.items()):
        path = Path(folder) / f'{digest}.{suffix}'
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            bad.append(suffix)
    return bad


def check_no_gates(path):
    """runtime/ro_host.c maps an NRO without svc or timer gates only: patch_nso.py's gate table must be empty."""
    if Path(path).read_bytes():
        raise ValueError(f'{path}: the NRO rewrite needs host gates, which runtime/ro_host.c does not map')


def pins_text(report, version, root):
    """build/game-data/<version>/nro.txt for prepare_runtime.py: one "nro/<SHA-256>.<suffix> <SHA-256 of the file>" line
    per NRO rewrite file the build's validation report names, which runtime/ro_host.c checks the files against before it
    maps one; each file is checked against the report first. None when the version loads no NRO."""
    prefix = f'rewritten/{version}/'
    lines = []
    for rel, digest in sorted(report['module_file_sha256'].items()):
        if not rel.startswith(prefix + 'nro/'):
            continue
        actual = hashlib.sha256((Path(root) / rel).read_bytes()).hexdigest()
        if actual != digest:
            raise ValueError(f'{rel}: SHA-256 {actual} differs from the verified rewrite {digest}')
        lines.append(f'{rel[len(prefix):]} {digest}\n')
    if not lines:
        return None
    return '# The verified NRO rewrites (scripts/prepare_nro.py); runtime/ro_host.c checks each file against them\n' + ''.join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--version', required=True, help='the version folder (tk2)')
    parser.add_argument('--expected', required=True, type=Path, help="the version's verified values")
    args = parser.parse_args()
    spec = json.loads(args.expected.read_text())['nro']
    out = ROOT / f'rewritten/{args.version}/nro'
    pending = {d: m for d, m in spec['modules'].items() if output_mismatches(out, d, m['rewritten_sha256'])}
    if not pending:
        print(f'{len(spec["modules"])} NRO module(s): the verified rewrites are in place')
        return
    images = modules(ROOT / f'extracted/{args.version}/romfs', spec)
    folder = ROOT / f'extracted/{args.version}/nro'
    folder.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    for digest, module in sorted(pending.items()):
        nso = folder / f'{digest}.nso'
        nso.write_bytes(nso_from_nro(images[digest]))
        print(f'{module["path"]} ({module["size"]:,} bytes, SHA-256 {digest[:16]}…): rewriting', flush=True)
        subprocess.run([sys.executable, str(ROOT / 'third_party/d2r/patch_nso.py'), str(nso), str(out), digest], check=True,
                       cwd=ROOT, env=dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0'))
        check_no_gates(out / f'{digest}.gates.tsv')
        bad = output_mismatches(out, digest, module['rewritten_sha256'])
        if bad:
            raise SystemExit(f'{module["path"]}: the rewrite differs from the verified one ({", ".join(bad)})')
        print(f'{module["path"]}: rewrite verified', flush=True)


if __name__ == '__main__':
    main()
