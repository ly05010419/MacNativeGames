#!/usr/bin/env python3
"""Prepare optional Mac TOTK textures for an installed app, without changing the source pack or the app's stock data.

Usage: install_texture_pack.py <pack's RomFS or .zip> --app <app> --version v143|tk2 --output <external folder>
Then put the output's absolute path in texture-pack-path.txt beside controls.txt (TOTK/ or TOTK2/). The pack is off by
default and has no settings row; TOTK_TEXTURE_PACK=1 explicitly enables it for a launch. All resources retain the usual
SHA-256 checks.
"""
import argparse
import hashlib
import json
import shutil
import struct
import zipfile
import zlib
from contextlib import nullcontext
from pathlib import Path, PurePosixPath
from compression import zstd

from make_mod_manifest import HEAPDEF, MANIFEST_HEADER, app_image_dir, read_index, sha256_range
from texture_pack_tables import (TEXTURE_PACK_VERSIONS, fit_heapdef, grow_restbl, heapdef_for,
                                 resolution_heap, restbl_entries, restbl_for)

STREAM_CHUNK = 1 << 20


def keep_pack_budgets(table, pack_tables, paths):
    """Keep the pack's declared allocation for each replaced texture, matched by full path or resource CRC32.

    Start with this game's table: unrelated records and collision slots from other versions are never imported.
    """
    out = bytearray(table)
    crcs, names = restbl_entries(table)
    raised = set()
    for source in pack_tables:
        src_crcs, src_names = restbl_entries(source)
        for path in paths:
            crc = zlib.crc32(path.encode())
            dst, src = names.get(path, crcs.get(crc)), src_names.get(path, src_crcs.get(crc))
            if dst is None or src is None:
                continue
            budget = struct.unpack_from('<I', source, src)[0]
            if budget > struct.unpack_from('<I', out, dst)[0]:
                struct.pack_into('<I', out, dst, budget)
                raised.add(path)
    return bytes(out), len(raised)


def _is_junk(rel_path):
    parts = PurePosixPath(rel_path).parts
    return any(part == '__MACOSX' or part.startswith('._') for part in parts)


def _normalize_zip_member(filename):
    normalized = PurePosixPath(filename.replace('\\', '/')).as_posix()
    if normalized.startswith('/') or '..' in PurePosixPath(normalized).parts:
        raise ValueError(f'{filename}: invalid archive member path')
    return normalized


def _open_pack_source(pack, heapdef_name):
    """Return (context_manager, textures, pack_heap_name, pack_heap_raw, budget_blobs) for a folder or .zip pack.

    textures is a sorted list of (romfs_rel_path, size, copy_and_hash_fn(target_path) -> sha256_hex).
    budget_blobs is a sorted list of (filename, raw_bytes).
    """
    if pack.is_file() and pack.suffix.lower() == '.zip':
        zf = zipfile.ZipFile(pack, 'r')
        try:
            infos = {}
            for info in zf.infolist():
                if info.is_dir():
                    continue
                norm = _normalize_zip_member(info.filename)
                if _is_junk(norm):
                    continue
                if norm in infos:
                    raise ValueError(f'pack archive contains duplicate entry: {norm}')
                infos[norm] = info
            prefixes = set()
            for name in infos:
                if name.endswith('.txtg'):
                    if name.startswith('TexToGo/'):
                        prefixes.add('')
                    elif '/TexToGo/' in name:
                        prefixes.add(name.split('/TexToGo/', 1)[0] + '/')
            if len(prefixes) != 1:
                raise ValueError('pack archive must contain a single RomFS root with TexToGo/*.txtg')
            prefix = next(iter(prefixes))

            def pick_heap():
                for candidate in (heapdef_name, *((HEAPDEF,) if heapdef_name != HEAPDEF else ())):
                    member = prefix + candidate
                    if member in infos:
                        return candidate, zf.read(infos[member])
                return None, None

            pack_heap_name, pack_heap_raw = pick_heap()
            txtg_prefix = prefix + 'TexToGo/'
            textures = []
            for member in sorted(infos):
                if member.startswith(txtg_prefix) and member.endswith('.txtg'):
                    rel = member[len(prefix):]
                    info = infos[member]

                    def copy_zip(target, member_info=info):
                        digest = hashlib.sha256()
                        written = 0
                        with zf.open(member_info, 'r') as src, target.open('wb') as dst:
                            while chunk := src.read(STREAM_CHUNK):
                                dst.write(chunk)
                                digest.update(chunk)
                                written += len(chunk)
                        if written != member_info.file_size:
                            raise ValueError(f'{member_info.filename}: truncated zip entry')
                        return digest.hexdigest()

                    textures.append((rel, info.file_size, copy_zip))

            res_prefix = prefix + 'System/Resource/'
            budget_blobs = [(PurePosixPath(member).name, zf.read(infos[member]))
                            for member in sorted(infos)
                            if member.startswith(res_prefix) and member.endswith('.rsizetable.zs')
                            and '/' not in member[len(res_prefix):]]
            if not textures or pack_heap_raw is None:
                raise ValueError('pack must contain TexToGo/*.txtg and its System/HeapSize table')
            return zf, textures, pack_heap_name, pack_heap_raw, budget_blobs
        except BaseException:
            zf.close()
            raise

    files = sorted(f for f in (pack / 'TexToGo').rglob('*.txtg') if f.is_file() and not _is_junk(f.relative_to(pack).as_posix()))
    pack_heap_name = None
    for candidate in (heapdef_name, *((HEAPDEF,) if heapdef_name != HEAPDEF else ())):
        if (pack / candidate).is_file():
            pack_heap_name = candidate
            break
    if not files or pack_heap_name is None:
        raise ValueError('pack must contain TexToGo/*.txtg and its System/HeapSize table')
    pack_heap_raw = (pack / pack_heap_name).read_bytes()
    textures = []
    for file in files:
        rel = file.relative_to(pack).as_posix()
        size = file.stat().st_size

        def copy_file(target, src=file, expected=size):
            shutil.copy2(src, target)
            with target.open('rb') as handle:
                return sha256_range(handle, 0, expected)

        textures.append((rel, size, copy_file))

    budget_files = sorted(f for f in (pack / 'System/Resource').glob('*.rsizetable.zs')
                          if f.is_file() and not f.name.startswith('._'))
    budget_blobs = [(f.name, f.read_bytes()) for f in budget_files]
    return nullcontext(), textures, pack_heap_name, pack_heap_raw, budget_blobs


def prepare(pack, app, version, output):
    pack, app, output = (p.expanduser().resolve() for p in (pack, app, output))
    if output.exists():
        raise ValueError(f'{output} already exists; choose a new output folder')
    if pack.is_dir() and output.is_relative_to(pack):
        raise ValueError('output must be outside the source pack')
    res = app / 'Contents/Resources/totk'
    romfs = res / f'extracted/{version}/romfs'
    index = read_index(romfs / 'runtime-index.bin')
    image_dir = romfs if (romfs / 'romfs.bin').is_file() else app_image_dir(app, version)
    heapdef_name = heapdef_for(version)
    source_ctx, textures, pack_heap_name, pack_heap_raw, budget_blobs = _open_pack_source(pack, heapdef_name)
    with source_ctx:
        unknown = [name for name, _, _ in textures if name not in index]
        if unknown:
            raise ValueError(f'{len(unknown)} textures absent from this game version: {unknown[:5]}')
        stage = output.with_name(output.name + '.partial')
        if stage.exists():
            raise ValueError(f'{stage} already exists; inspect the incomplete installation first')
        stage.mkdir(parents=True)
        try:
            with (image_dir / 'romfs.bin').open('rb') as image:
                def read(name):
                    offset, size = index[name]
                    image.seek(offset)
                    data = image.read(size)
                    if len(data) != size:
                        raise ValueError('RomFS ends early')
                    return data

                def write_manifest(folder, replacements):
                    rows = []
                    for name, raw in sorted(replacements.items()):
                        target = folder / name
                        target.parent.mkdir(parents=True, exist_ok=True)
                        target.write_bytes(raw)
                        rows.append(f'{name}\t{len(raw)}\t{hashlib.sha256(raw).hexdigest()}\t{hashlib.sha256(read(name)).hexdigest()}')
                    (folder / 'manifest.tsv').write_text(MANIFEST_HEADER + '\n'.join(rows) + '\n')

                heap_raw = read(heapdef_name)
                original = zstd.decompress(heap_raw)
                if pack_heap_name != heapdef_name:
                    if HEAPDEF not in index:
                        raise ValueError(f'cannot transpose {pack_heap_name} onto {heapdef_name}: RomFS is missing baseline {HEAPDEF}')
                    baseline = zstd.decompress(read(HEAPDEF))
                else:
                    baseline = None
                fitted, raised = fit_heapdef(original, zstd.decompress(pack_heap_raw), baseline=baseline)
                growth = {name: max(0, size - index[name][1]) for name, size, _ in textures}
                table_name = restbl_for(index, version)
                table = zstd.decompress(read(table_name))
                table, grown, missing = grow_restbl(table, table, growth)
                if missing:
                    raise ValueError(f'{len(missing)} textures have no resource size entry: {missing[:5]}')
                table, budgets = keep_pack_budgets(table, [zstd.decompress(raw) for _, raw in budget_blobs], growth)
                write_manifest(stage, {table_name: zstd.compress(table, level=19)})
                rows = (stage / 'manifest.tsv').read_text().splitlines()
                for name, size, copy_and_hash in textures:
                    target = stage / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    digest = copy_and_hash(target)
                    offset, orig_size = index[name]
                    rows.append(f'{name}\t{size}\t{digest}\t{sha256_range(image, offset, orig_size)}')
                (stage / 'manifest.tsv').write_text('\n'.join(rows) + '\n')
                write_manifest(stage / 'heap-default', {heapdef_name: zstd.compress(fitted, level=19)})
                modes = []
                for manifest in sorted((res / f'extracted/{version}/romfs-patches-out').glob('*/manifest.tsv')):
                    entries = [line.split('\t') for line in manifest.read_text().splitlines() if line and not line.startswith('#')]
                    if len(entries) != 1 or entries[0][0] != heapdef_name:
                        raise ValueError(f'{manifest}: expected a canvas-only heap overlay')
                    _, length, digest, orig = entries[0]
                    raw = (manifest.parent / heapdef_name).read_bytes()
                    if len(raw) != int(length) or hashlib.sha256(raw).hexdigest() != digest or hashlib.sha256(heap_raw).hexdigest() != orig:
                        raise ValueError(f'{manifest}: canvas overlay integrity mismatch')
                    canvas = resolution_heap(original, fitted, zstd.decompress(raw))
                    write_manifest(stage / 'romfs-patches-out' / manifest.parent.name, {heapdef_name: zstd.compress(canvas, level=19)})
                    modes.append(manifest.parent.name)
            report = dict(version=version, source=str(pack), app=str(app), textures=len(textures),
                          heapdef=heapdef_name, pack_heapdef=pack_heap_name, restbl=table_name,
                          resource_entries_grown=grown,
                          pack_budget_entries_raised=budgets,
                          pack_budget_sha256={name: hashlib.sha256(raw).hexdigest() for name, raw in budget_blobs},
                          raised_heaps=raised, canvas_modes=modes,
                          installer_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
            (stage / 'installation.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n')
            stage.rename(output)
            return report
        except BaseException:
            shutil.rmtree(stage)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pack', type=Path)
    parser.add_argument('--app', type=Path, required=True)
    parser.add_argument('--version', choices=TEXTURE_PACK_VERSIONS, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(prepare(args.pack, args.app, args.version, args.output), ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
