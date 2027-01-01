#!/usr/bin/env python3
"""Import one program of a multi-program dump (<dump>/updates/<version>/program/<n>/) as import_dump.py imports a dump.

The ExeFS is taken from the chosen program. The RomFS is program 0's (the shared data) with the chosen program's own
files over it. --overlay folders (an upgrade pack's RomFS, which holds an NS2 Edition's own data) go between the two.
The dump is only read.

usage: import_multiprogram.py <dump folder> --update <version> --program <n> --output extracted/<name>
       [--overlay <romfs folder>]... [--romfs-only]
"""
import argparse
import hashlib
import json
from pathlib import Path

import import_dump


class OverlayTree:
    """Several RomFS folders as one tree; a later folder's file replaces an earlier one's."""
    integrity = 'RomFS folders of a multi-program dump, packed together; no NCA, so no IVFC levels to verify'

    def __init__(self, roots):
        self.trees = [import_dump.FolderTree(root) for root in roots]
        self.label = ' + '.join(str(root) for root in roots)
        self.owner = {}
        self.sizes = {}
        for tree in self.trees:
            for rel, size in tree.files():
                self.owner[rel] = tree
                self.sizes[rel] = size

    def files(self):
        return sorted(self.sizes.items())

    def chunks(self, rel):
        return self.owner[rel].chunks(rel)


def verify(tree, romfs_output):
    """Read the image back and compare every file with its source."""
    index = json.loads((romfs_output / 'index.json').read_text())
    with (romfs_output / 'romfs.bin').open('rb') as image:
        for row in index['files']:
            expected = hashlib.sha256()
            for chunk in tree.chunks(row['path']):
                expected.update(chunk)
            image.seek(row['offset'])
            actual = hashlib.sha256()
            left = row['size']
            while left:
                chunk = image.read(min(left, import_dump.CHUNK))
                if not chunk:
                    raise SystemExit(f'{row["path"]}: image is short')
                actual.update(chunk)
                left -= len(chunk)
            if actual.digest() != expected.digest():
                raise SystemExit(f'{row["path"]}: image differs from the dump')
    return len(index['files'])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('dump', type=Path)
    parser.add_argument('--update', type=int, required=True)
    parser.add_argument('--program', type=int, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--overlay', type=Path, action='append', default=[], help='a RomFS folder over program 0 (repeatable)')
    parser.add_argument('--romfs-only', action='store_true', help='keep the ExeFS already imported')
    args = parser.parse_args()
    programs = args.dump.resolve() / 'updates' / str(args.update) / 'program'
    chosen = programs / str(args.program)
    modules = []
    if not args.romfs_only:
        modules = import_dump.import_exefs(chosen / 'exefs', args.output)
        for name in modules:
            if (args.output / 'exefs' / name).read_bytes() != (chosen / 'exefs' / name).read_bytes():
                raise SystemExit(f'{name}: copy differs from the dump')
    roots = [programs / '0' / 'romfs', *args.overlay]
    if args.program:
        roots.append(chosen / 'romfs')
    tree = OverlayTree(roots)
    romfs = import_dump.pack_tree(tree, args.output / 'romfs')
    print(json.dumps(dict(exefs=modules, romfs=romfs)), flush=True)
    print(f'verified {verify(tree, args.output / "romfs")} files', flush=True)


if __name__ == '__main__':
    main()
