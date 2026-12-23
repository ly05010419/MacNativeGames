"""Verify a player's own merged 2.3.0 files, including the modules loaded at run time."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct

GAME = Path(__file__).resolve().parents[1]
EXPECTED = json.loads((GAME / 'assets/expected-2.3.0.json').read_text())
MODULES = ('main', 'subsdk0', 'sdk')
NRO_PARTS = ('fixups.tsv', 'gates.tsv', 'patched.bin')
CHUNK = 4 << 20
CROSS = re.search(r'^SPIRV_CROSS_COMMIT := ([0-9a-f]{40})$', (GAME / 'Makefile').read_text(), re.M)[1]
MERGED = 'merged-romfs'   # in --input instead of RomFS: a merged image with its index (merged)


def check(test, why):
    if not test:
        raise ValueError(why)


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def verified_copy(src, dst, digest):
    check(not src.is_symlink() and src.is_file(), f'expected a regular file at {src}')
    shutil.copyfile(src, dst)
    check(sha(dst) == digest, f'SHA-256 mismatch for {src.name}')


def font_rows(folder):
    manifest = json.loads((folder / 'manifest.json').read_text())
    fonts = manifest['fonts']
    check(manifest['status'] == 'pass' and [f['type'] for f in fonts] == list(range(6)),
          'expected the six shared fonts and their manifest')
    for f in fonts:
        check(re.fullmatch('[a-z0-9-]+', f['name']), 'invalid font name')
        path = folder / f"{f['type']}-{f['name']}.bfttf"
        check(not path.is_symlink() and path.stat().st_size == f['bfttf_bytes'] == f['font_bytes'] + 8
              and 12 <= f['bfttf_bytes'] <= 64 << 20 and sha(path) == f['sha256'],
              f'bad shared font {path.name}')
        yield path, f


def copy_fonts(source, dest):
    dest.mkdir(parents=True)
    for path, _ in font_rows(source):
        shutil.copyfile(path, dest / path.name)
    for name in ('manifest.json', 'OFL.txt'):
        if (source / name).is_file():
            shutil.copyfile(source / name, dest / name)


def files(root):
    entries = []
    for path in root.rglob('*'):
        if path.name == '.DS_Store' or path.name.startswith('._'):
            continue
        check(not path.is_symlink(), 'links are not part of the merged image')
        if path.is_dir():
            continue
        check(path.is_file(), 'expected an ordinary file')
        entries.append(path.relative_to(root).as_posix())
    return sorted(entries, key=str.encode)


def loose(root):
    """(path, its bytes in chunks) of every file of an extracted RomFS folder, in the packed order."""
    def chunks(path):
        with path.open('rb') as src:
            while chunk := src.read(CHUNK):
                yield chunk
    return [(name, chunks(root / name)) for name in files(root)]


def merged(folder):
    """The same from a merged RomFS image: romfs.bin and the index.json games/wonder/scripts/merge_romfs.py writes with
    it (games/jamboree/build.py), so its files are never written out one by one."""
    image = folder / 'romfs.bin'
    index = {r['path']: (r['offset'], r['size']) for r in json.loads((folder / 'index.json').read_text())['files']}

    def chunks(offset, size):
        with image.open('rb') as src:
            src.seek(offset)
            while size:
                chunk = src.read(min(CHUNK, size))
                check(chunk, 'the merged RomFS image ends early')
                size -= len(chunk)
                yield chunk
    return [(name, chunks(*index[name])) for name in sorted(index, key=str.encode)]


def pack(entries, output):
    """Contiguous ranges sorted by the UTF-8 bytes used for the host's binary search."""
    check(len(entries) == EXPECTED['romfs_files'], 'wrong file count, use the base game with its 2.3.0 update')
    output.mkdir(parents=True)
    rows, whole = [], hashlib.sha256()
    with (output / 'romfs.bin').open('xb') as out:
        for name, chunks in entries:
            offset, h = out.tell(), hashlib.sha256()
            for chunk in chunks:
                whole.update(chunk)
                h.update(chunk)
                out.write(chunk)
            rows.append(dict(path=name, offset=offset, size=out.tell() - offset, sha256=h.hexdigest()))
        size = out.tell()
    check(size == EXPECTED['romfs_size'] and whole.hexdigest() == EXPECTED['romfs_sha256'],
          'RomFS digest mismatch, use unmodified Super Mario Party Jamboree 2.3.0')
    index = dict(status='pass', romfs_size=size, romfs_sha256=whole.hexdigest(), files=rows)
    (output / 'index.json').write_text(json.dumps(index) + '\n')
    return rows


def registered_modules(data):
    check(len(data) >= 0x350 and data[:4] == b'NRR0', 'invalid NRR header')
    title, size = struct.unpack_from('<QI', data, 0x330)
    start, count = struct.unpack_from('<II', data, 0x340)
    check(title == int(EXPECTED['title_id'], 16) and len(data) == size, 'NRR title or size mismatch')
    check(count == EXPECTED['nro_count'] and 0x350 <= start <= size - count * 32, 'invalid NRR table')
    hashes = {data[p:p+32].hex() for p in range(start, start + count * 32, 32)}
    check(len(hashes) == count, 'duplicate NRO digest')
    return hashes


def extract_nros(romfs, rows, output):
    """Read by offset from the pinned image. The index's file names stay in the work folder."""
    output.mkdir()
    nrr = [r for r in rows if r['path'].endswith('.nrr')]
    modules = [r for r in rows if r['path'].endswith('.nro')]
    check(len(nrr) == 1 and nrr[0]['sha256'] == EXPECTED['nrr_sha256'], 'unverified NRR')
    with (romfs / 'romfs.bin').open('rb') as image:
        def read(row):
            image.seek(row['offset'])
            data = image.read(row['size'])
            check(hashlib.sha256(data).hexdigest() == row['sha256'], 'corrupt module range')
            return data

        allowed = registered_modules(read(nrr[0]))
        check(len(modules) == len(allowed) and {r['sha256'] for r in modules} == allowed,
              'NRO set differs from the NRR')
        for row in modules:
            (output / (row['sha256'] + '.nro')).write_bytes(read(row))
    info = dict(status='pass', modules=[dict(sha256=h) for h in sorted(allowed)])
    (output / 'manifest.json').write_text(json.dumps(info) + '\n')


def extract(source, fonts, work):
    target = work / 'extracted/local'
    (target / 'exefs').mkdir(parents=True)
    for name, digest in EXPECTED['exefs_sha256'].items():
        if name == 'main.npdm' and sha(source / 'ExeFS' / name) != digest:
            continue   # a dump tool may have signed it again; nothing here or in the app reads it
        verified_copy(source / 'ExeFS' / name, target / 'exefs' / name, digest)
    copy_fonts(fonts, work / 'extracted/firmware/shared-fonts')
    image = source / MERGED
    rows = pack(merged(image) if image.is_dir() else loose(source / 'RomFS'), target / 'romfs')
    extract_nros(target / 'romfs', rows, target / 'nro')


def nro_digests(folder):
    """Bind all three inputs of each LoadModule call to the native executable."""
    table = {}
    for image in sorted(folder.glob('*.patched.bin')):
        key = image.name.split('.')[0]
        check(re.fullmatch('[0-9a-f]{64}', key), 'malformed NRO key')
        for part in NRO_PARTS:
            path = folder / f'{key}.{part}'
            check(part != 'gates.tsv' or path.stat().st_size == 0, 'unexpected gates in an NRO')
            table['nro/' + path.name] = sha(path)
    serialized = ''.join(f'{k} {v}\n' for k, v in table.items())
    check(len(table) == EXPECTED['nro_count'] * len(NRO_PARTS)
          and hashlib.sha256(serialized.encode()).hexdigest() == EXPECTED['nro_table_sha256'],
          'NRO rewrites differ from the verified version')
    return table
