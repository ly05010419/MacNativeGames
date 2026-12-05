#!/usr/bin/env python3
"""Validate an extracted Hyrule Warriors: Definitive Edition image without keys or container tooling.

This verifies NSO segment hashes and records extracted-file identities. It cannot
authenticate NCA signatures or container integrity.

Unlike the donor's, this game's base/update composition IS checkable from the extracted files: the
update replaces `main` and nothing else, so main's build ID alone says whether the update was applied.
A merged "1G+1U" cartridge extracts 1.0.0 unless the image is passed in both nx_extract slots, so that
check is the point of this file, not a formality.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

GAME = Path(__file__).resolve().parents[1]
TITLE = '0100AE00096EA000'
# Build IDs are 32-byte fields; these are the 16-byte prefixes the tools print, and every comparison
# below is a startswith() on that prefix. The full fields are pinned in assets/expected-*.json.
# Measured on 2026-11-25: the update replaces main only — sdk, subsdk0 and subsdk1 are byte-identical
# in the 1.0.0 and the 1.0.1 extraction.
COMMON = dict(sdk='ae34e75d02925f4417b24499ad80c394',
              subsdk0='8e7d6d12b5980b540e55f0feda56d246',
              subsdk1='798c30e126697f2222cf843f78f5c140')
VERSIONS = {'1.0.1': dict(name='1.0.1', code=65536, tag='v65536', pins='expected-1.0.1.json',
                          main='815a2c19d176789688ff33ea875c26c5')}
# The base game, which is NOT supported: naming it turns the commonest mistake into a legible error.
BASE_ONLY = dict(name='1.0.0', code=0, main='0c869f41b8b9175e29b2329f594e0a4f')
BUILDS = dict(main=VERSIONS['1.0.1']['main'], **COMMON)


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def nso(path):
    import lz4.block
    b = path.read_bytes()
    if len(b) < 256 or b[:4] != b'NSO0':
        raise ValueError(f'not an original NSO: {path.name}')
    flags = struct.unpack_from('<I', b, 12)[0]
    segments = []
    for i, name in enumerate(('text', 'rodata', 'data')):
        offset, address, size = struct.unpack_from('<III', b, 0x10 + 16*i)
        stored = struct.unpack_from('<I', b, 0x60 + 4*i)[0]
        if offset < 256 or offset + stored > len(b):
            raise ValueError(f'truncated NSO segment: {path.name}/{name}')
        raw = b[offset:offset+stored]
        if flags & (1 << i):
            raw = lz4.block.decompress(raw, uncompressed_size=size)
        if len(raw) != size:
            raise ValueError(f'NSO segment size mismatch: {path.name}/{name}')
        digest = hashlib.sha256(raw).hexdigest()
        verified = bool(flags & (1 << (i+3)))
        if verified and digest != b[0xa0+32*i:0xc0+32*i].hex():
            raise ValueError(f'NSO segment hash mismatch: {path.name}/{name}')
        segments.append(dict(name=name, address=address, size=size,
                             sha256=digest, header_hash_verified=verified))
    return dict(size=len(b), sha256=hashlib.sha256(b).hexdigest(),
                build_id=b[0x40:0x60].hex(), segments=segments,
                mapped_size=segments[2]['address']+segments[2]['size']+
                struct.unpack_from('<I', b, 0x3c)[0])


def npdm(path):
    b = path.read_bytes()
    if len(b) < 128 or b[:4] != b'META':
        raise ValueError('invalid main.npdm META header')
    offset, size = struct.unpack_from('<II', b, 0x70)
    if size < 0x40 or offset + size > len(b) or b[offset:offset+4] != b'ACI0':
        raise ValueError('invalid main.npdm ACI0 range')
    program = struct.unpack_from('<Q', b, offset+0x10)[0]
    if f'{program:016X}' != TITLE:
        raise ValueError(f'unsupported NPDM program ID: {program:016X}')
    sys_resource = struct.unpack_from('<I', b, 0x14)[0]
    if sys_resource != 0:
        raise ValueError(f'unsupported NPDM system resource: {sys_resource:#x}')
    return dict(size=len(b), sha256=hashlib.sha256(b).hexdigest(),
                program_id=f'{program:016X}', sys_resource=sys_resource,
                main_thread_priority=b[0xe], main_thread_core=b[0xf],
                main_thread_stack=struct.unpack_from('<I', b, 0x1c)[0],
                signature_verification='not performed')


def romfs_manifest_rows(path):
    """{path: (size, the first 32 bytes as lower-case hex)} out of nx_extract --manifest's TSV."""
    rows = {}
    for line in Path(path).read_text().splitlines():
        if line.startswith('#') or not line.strip():
            continue
        parts = line.split('\t')
        if len(parts) < 2:
            raise ValueError(f'malformed romfs manifest row: {line[:60]!r}')
        head = parts[2].strip().lower() if len(parts) > 2 else ''
        rows[parts[0].lstrip('/')] = (int(parts[1]), head)
    if not rows:
        raise ValueError('empty romfs manifest')
    return rows


def romfs_manifest_file(path):
    """nx_extract --manifest writes romfs_manifest.tsv instead of unpacking 12.75 GB. Its identity is the
    file's own SHA-256; per-file digests are not in it, so this form records fewer facts than a tree and
    says so in `form`."""
    rows = romfs_manifest_rows(path)
    return dict(form='manifest', files=len(rows), bytes=sum(size for size, _head in rows.values()),
                sha256=sha256(path))


# What a tree checked against the pinned manifest does and does not establish. A constant and not prose
# in one report, because the scope is the part that gets dropped in the retelling: "verified against the
# pin" would be read as the 12.75 GB having been verified, and only the first 32 bytes of each file were.
ROMFS_SCOPE = ('per-file path, size and first 32 bytes, plus the file and byte totals -- that is the whole '
               'scope. The manifest carries no per-file digest, so a file whose body differs after its '
               'first 32 bytes at the same size would pass this chain unnoticed: the contents are NOT '
               'verified. The sha256 beside this does cover every byte, but it is computed from this very '
               'extraction, so it records what was read and confirms nothing by itself')


def tree_against_manifest(root, manifest):
    """Check an UNPACKED RomFS against nx_extract's manifest of the same card, file by file.

    Per-file digests are not in the manifest -- what it carries is every file's path, size and first 32
    bytes -- so this is not a hash of the tree, and it is not described as one. What it is: one check per
    file against rows that chain to something pinned, because the manifest's own SHA-256 is in the asset.
    Its reach stops there, and ROMFS_SCOPE above is that limit written down: the bodies past each file's
    first 32 bytes go unread, so this says the right files of the right sizes are present and opening as
    the card's did, NOT that 12.75 GB of content is verified.
    Raises naming the first few files that differ; returns the number of rows checked.
    """
    rows = romfs_manifest_rows(manifest)
    on_disk = {p.relative_to(root).as_posix(): p for p in root.rglob('*')
               if p.is_file() and p.name != '.DS_Store'}
    for what, names in (('missing from the tree', sorted(set(rows) - set(on_disk))),
                        ('in the tree and not in the manifest', sorted(set(on_disk) - set(rows)))):
        if names:
            raise ValueError(f'{len(names)} RomFS files {what}: {names[:4]}')
    wrong_size, wrong_head = [], []
    for name, (size, head) in rows.items():
        path = on_disk[name]
        if path.stat().st_size != size:
            wrong_size.append(name)
            continue
        if head:
            with path.open('rb') as handle:
                if handle.read(32).hex() != head[:64]:
                    wrong_head.append(name)
    if wrong_size:
        raise ValueError(f'{len(wrong_size)} RomFS files are not the size the manifest records: {wrong_size[:4]}')
    if wrong_head:
        raise ValueError(f'{len(wrong_head)} RomFS files differ from the manifest in their first 32 '
                         f'bytes: {wrong_head[:4]}')
    return len(rows)


def tree_manifest(root):
    if not root.is_dir():
        raise ValueError('RomFS must be the supplied extracted directory tree; images are not accepted by this input mode')
    rows = []
    for p in sorted(root.rglob('*')):
        if p.is_symlink():
            raise ValueError(f'symlink in original tree: {p}')
        if p.is_file() and p.name != '.DS_Store':
            rows.append(dict(path=p.relative_to(root).as_posix(), size=p.stat().st_size, sha256=sha256(p)))
    if not rows:
        raise ValueError('empty RomFS directory')
    identity = ''.join(f'{r["sha256"]}\t{r["size"]}\t{r["path"]}\n' for r in rows)
    return dict(form='directory', files=len(rows), bytes=sum(r['size'] for r in rows),
                sha256=hashlib.sha256(identity.encode()).hexdigest(), entries=rows)


def version_of(build_id):
    """The supported version whose main has this build ID."""
    for version in VERSIONS.values():
        if build_id.startswith(version['main']):
            return version
    if build_id.startswith(BASE_ONLY['main']):
        raise ValueError(
            "this is the base game 1.0.0, not update 1.0.1: the cartridge's update was not applied. "
            'A merged 1G+1U card must be passed to nx_extract in BOTH the base and the update slot '
            '(scripts/extract_hwde.py does this); passing "-" as the update extracts 1.0.0.')
    raise ValueError(f'unsupported executable build: main {build_id}')


def version_of_input(root):
    """The supported version of an extracted root, from its main alone."""
    return version_of(nso(root.expanduser().resolve()/'ExeFS/main')['build_id'])


def pins_of(version):
    return GAME/'assets'/version['pins']


def inspect(root, pins_path=None):
    root = root.expanduser().resolve()
    exefs, romfs = root/'ExeFS', root/'RomFS'
    if not exefs.is_dir():
        raise ValueError('expected an extracted root containing ExeFS/')
    expected = set(BUILDS) | {'rtld', 'main.npdm'}
    actual = {p.name for p in exefs.iterdir() if p.name != '.DS_Store'}
    if actual != expected or any(p.is_symlink() for p in exefs.iterdir()):
        raise ValueError(f'unsupported ExeFS file set: {sorted(actual)}')
    modules = {name:nso(exefs/name) for name in sorted(set(BUILDS) | {'rtld'})}
    version = version_of(modules['main']['build_id'])
    for name, bid in COMMON.items():
        if not modules[name]['build_id'].startswith(bid):
            raise ValueError(f'unsupported executable build: {name} {modules[name]["build_id"]}')
    meta = npdm(exefs/'main.npdm')
    if pins_path:
        pins = json.loads(pins_path.read_text())
        for name, pin in pins['modules'].items():
            if any(modules[name][k] != pin[k] for k in ('size','sha256','build_id')):
                raise ValueError(f'original ExeFS hash mismatch: {name}')
        if meta != pins['npdm']:
            raise ValueError('original NPDM differs from pinned profile')
    manifest = root/'romfs_manifest.tsv'
    chained = False
    if romfs.is_dir():
        rom = tree_manifest(romfs)
        for marker in ('sound/BGMProduct.g1l', 'data/deferred/DeferredShader.bin.gz'):
            if not (romfs/marker).is_file():
                raise ValueError(f'missing KTGL resource: {marker}')
        # An unpacked tree cannot be compared against a pin that describes the MANIFEST: the two forms
        # record different facts, and until 2026-11-29 that came back as "original RomFS hash mismatch"
        # -- reading like a corrupted extraction when it is a different form of the same card. The chain
        # is what verifies it: the pin fixes the manifest's own SHA-256, the manifest carries every
        # file's path, size and first 32 bytes, and the tree is checked against those row by row. It is
        # why extract_hwde.py writes the manifest beside the tree when it unpacks -- with nothing to
        # chain to, this refuses rather than guess, and never re-pins what it finds on disk.
        if pins_path and pins['romfs'].get('form') == 'manifest':
            if not manifest.is_file():
                raise ValueError('an unpacked RomFS is pinned through nx_extract\'s manifest of the same '
                                 f'card, and this extraction carries none: {manifest}')
            if sha256(manifest) != pins['romfs']['sha256']:
                raise ValueError('the romfs manifest beside the tree is not the pinned one')
            checked = tree_against_manifest(romfs, manifest)
            for key in ('files', 'bytes'):
                if rom[key] != pins['romfs'][key]:
                    raise ValueError(f'original RomFS {key} mismatch: {rom[key]} against '
                                     f'{pins["romfs"][key]}')
            rom = dict(rom, verified_against=(
                f'the pinned manifest {pins["romfs"]["sha256"][:16]}\u2026, row by row: the path, size and '
                f'first 32 bytes of each of its {checked} files, and the two totals against the pin'),
                verification_scope=ROMFS_SCOPE)
            chained = True
    elif manifest.is_file():
        rom = romfs_manifest_file(manifest)
    else:
        raise ValueError('expected an extracted root with RomFS/ or nx_extract\'s romfs_manifest.tsv')
    if pins_path and not chained and any(rom[k] != pins['romfs'][k] for k in ('form','files','bytes','sha256')):
        raise ValueError('original RomFS hash mismatch')
    return dict(title_id=TITLE, version=version['name'], version_code=version['code'],
                identity_basis='pinned NSO build IDs, NPDM and extracted-file SHA-256',
                container_integrity='unavailable: original containers not supplied',
                base_update_composition=(
                    'verified from main\'s build ID: the update replaces main only, so a main carrying '
                    f'{VERSIONS["1.0.1"]["main"]} is update 1.0.1 applied over the base'),
                modules=modules, npdm=meta, romfs=rom)


def inspect_dlc(root, version):
    """Hyrule Warriors: Definitive Edition takes no add-on content (tools/builder_jobs/classify.py blocks
    a DLC file for this game, and the donor's upstream script refuses one). Kept so the donor's call
    sites fail loudly instead of silently accepting a folder."""
    raise ValueError('this game accepts no add-on packages')


def write_report(report, destination, public=False):
    report = dict(report)
    if public:
        report['romfs'] = {k:v for k,v in report['romfs'].items() if k != 'entries'}
    destination.parent.mkdir(parents=True,exist_ok=True)
    temporary = destination.with_suffix('.partial.json')
    temporary.write_text(json.dumps(report,indent=2)+'\n')
    temporary.replace(destination)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs',type=Path)
    parser.add_argument('--report',required=True,type=Path)
    args=parser.parse_args()
    write_report(inspect(args.inputs),args.report)
