#!/usr/bin/env python3
"""Pack an already-extracted RomFS tree into the flat image scripts/prepare_runtime.py and runtime/romfs.c read.

    python3 scripts/pack_romfs_image.py --extracted <tree> --output <work>/extracted/local/romfs \
        [--evidence <manifest.tsv>] [--no-verify]

Age of Calamity's RomFS arrives as one image already, merged out of two NSPs by scripts/merge_nsp_romfs.py. Hyrule
Warriors: Definitive Edition's extraction is 8,698 loose files, and the host wants an image: runtime/romfs.c mmaps one
file of ROMFS_IMAGE_SIZE and every index row is an (offset, size) inside it.

The host does not require that image to keep the original container's structure -- it consumes paths, offsets, sizes
and hashes -- so this script packs the files that were extracted, in a deterministic order, into an image of its own.
BKTR is not solved again for this.

What this credits, and what it does not. It credits that the image holds exactly the extraction it was given: every
packed range is read back out of the image and compared, by SHA-256, with the file it came from. It does **not** credit
the integrity of the original cartridge, and the --evidence check is weaker still: the recorded manifest holds paths,
sizes and each file's first 32 bytes, not a hash of every file, so agreeing with it is not the same as the extraction
being unaltered.

Nothing is written inside the extraction: the image and its index go to --output, which must be a different tree.
"""
import argparse
import hashlib
import json
import os
import sys
from pathlib import Path

CHUNK = 8 << 20


def tree(root):
    """Every file under root as (relative path, size), in the order runtime/romfs.c requires.

    romfs.c asserts strcmp(previous, name) < 0 over the index (line 229) and binary-searches it with strcmp, so the
    order is over the encoded bytes, not Python's str comparison, and the paths are relative with no leading slash
    (romfs_path_relative strips the mount and the slash before the lookup).
    """
    out = []
    for folder, _, names in os.walk(root):
        for name in names:
            path = Path(folder) / name
            if path.is_symlink() or not path.is_file():
                raise SystemExit(f'not a plain file: {path}')
            out.append((str(path.relative_to(root)), path.stat().st_size))
    out.sort(key=lambda row: row[0].encode())
    for i in range(1, len(out)):
        if out[i][0] == out[i - 1][0]:
            raise SystemExit(f'duplicate path: {out[i][0]}')
    return out


def evidence_rows(path):
    """The recorded manifest: path, bytes, first 32 bytes. Its paths start with a slash; the index's do not."""
    rows = {}
    for line in path.read_text().splitlines():
        if line.startswith('#') or not line.strip():
            continue
        name, size, head = line.split('\t')[:3]
        rows[name.lstrip('/')] = (int(size), head.strip().lower())
    return rows


def check_evidence(root, files, rows):
    """Paths, sizes and the first 32 bytes against the recorded manifest. Not a hash of each file."""
    here = {name for name, _ in files}
    missing, extra = sorted(set(rows) - here), sorted(here - set(rows))
    if missing or extra:
        raise SystemExit(f'the tree does not match the evidence: {len(missing)} missing, {len(extra)} extra\n'
                         + '\n'.join(f'  missing {m}' for m in missing[:5])
                         + '\n'.join(f'  extra   {e}' for e in extra[:5]))
    bad = []
    for name, size in files:
        want_size, want_head = rows[name]
        if size != want_size:
            bad.append(f'{name}: {size} bytes, the evidence says {want_size}')
            continue
        with open(root / name, 'rb') as fh:
            head = fh.read(32).hex()
        if head != want_head[:len(head)]:
            bad.append(f'{name}: starts {head}, the evidence says {want_head}')
    if bad:
        raise SystemExit('the tree does not match the evidence:\n' + '\n'.join(f'  {b}' for b in bad[:10]))
    print(f'evidence: {len(files)} paths, sizes and first-32-byte headers all agree '
          f'(not a hash of each file: the manifest holds none)', flush=True)


def pack(root, files, image_path):
    """Write the image in that order, with no padding, and return the rows plus the image's own SHA-256."""
    rows, image = [], hashlib.sha256()
    offset = 0
    with open(image_path, 'wb') as out:
        for n, (name, size) in enumerate(files):
            digest = hashlib.sha256()
            with open(root / name, 'rb') as fh:
                left = size
                while left:
                    block = fh.read(min(CHUNK, left))
                    if not block:
                        raise SystemExit(f'{name} is shorter than its {size} bytes')
                    out.write(block)
                    digest.update(block)
                    image.update(block)
                    left -= len(block)
                if fh.read(1):
                    raise SystemExit(f'{name} grew while being packed')
            rows.append(dict(path=name, offset=offset, size=size, sha256=digest.hexdigest()))
            offset += size
            if n % 1000 == 0:
                print(f'  packed {n}/{len(files)} ({offset / 1e9:.2f} GB)', flush=True)
    return rows, image.hexdigest(), offset


def verify_ranges(root, rows, image_path):
    """Read every packed range back out of the image and compare it, by SHA-256, with its source file."""
    with open(image_path, 'rb') as img:
        for n, row in enumerate(rows):
            img.seek(row['offset'])
            digest, left = hashlib.sha256(), row['size']
            while left:
                block = img.read(min(CHUNK, left))
                if not block:
                    raise SystemExit(f'{row["path"]}: the image ends inside its range')
                digest.update(block)
                left -= len(block)
            if digest.hexdigest() != row['sha256']:
                raise SystemExit(f'{row["path"]}: the packed range is not the file it came from')
            if n % 1000 == 0:
                print(f'  verified {n}/{len(rows)}', flush=True)
    print(f'every one of the {len(rows)} packed ranges is byte-for-byte its source file', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--extracted', required=True, type=Path, help='the extracted RomFS tree, read only')
    parser.add_argument('--output', required=True, type=Path, help='where romfs.bin and index.json go')
    parser.add_argument('--evidence', type=Path, help='the recorded manifest (path, bytes, first 32 bytes)')
    parser.add_argument('--no-verify', action='store_true', help='skip the read-back comparison (not recommended)')
    args = parser.parse_args()
    root, out = args.extracted.resolve(), args.output.resolve()
    if root == out or root in out.parents:
        raise SystemExit('--output must be outside the extraction')
    out.mkdir(parents=True, exist_ok=True)

    files = tree(root)
    total = sum(size for _, size in files)
    print(f'{len(files)} files, {total} bytes ({total / 1e9:.2f} GB) under {root}', flush=True)
    if args.evidence:
        check_evidence(root, files, evidence_rows(args.evidence))

    image_path = out / 'romfs.bin'
    free = os.statvfs(out).f_bavail * os.statvfs(out).f_frsize
    if free < total + (1 << 30):
        raise SystemExit(f'{free / 1e9:.1f} GB free where the image goes, {total / 1e9:.1f} GB needed')
    rows, image_sha, written = pack(root, files, image_path)
    if written != total or image_path.stat().st_size != total:
        raise SystemExit('the image is not the size the files add up to')
    if not args.no_verify:
        verify_ranges(root, rows, image_path)

    (out / 'index.json').write_text(json.dumps(dict(
        status='pass', form='packed from an extracted tree by scripts/pack_romfs_image.py',
        source=str(root), romfs_size=total, romfs_sha256=image_sha,
        files=[dict(path=r['path'], offset=r['offset'], size=r['size'], sha256=r['sha256']) for r in rows],
    ), indent=1) + '\n')
    print(json.dumps(dict(files=len(rows), bytes=total, image_sha256=image_sha, image=str(image_path))))


if __name__ == '__main__':
    sys.exit(main())
