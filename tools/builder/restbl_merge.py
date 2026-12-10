"""Tears of the Kingdom's resource size table, merged when several enabled mods carry it (issue #2510). The model: no Tk.

The table (System/Resource/ResourceSizeTable.Product.<version>....rsizetable.zs) tells the game how much memory to reserve
for each resource file. Each mod that changes files ships a whole table of its own, and Apply used to let the later mod's
table replace the others (the conflicts line said "the one lower in the list wins"), so the size changes of every other
mod were lost: with the 画面清晰度 mod (its table written by tkmm_merge) after a translation mod, the translation's larger
font archive kept the original size and the game stopped at start (EXC_BAD_ACCESS).

Apply now writes one table: the game's own, with every record at the largest size any enabled mod's table gives it (a
reservation only ever grows: a mod's smaller value is not taken; a record a mod adds is kept). The layout is the
game's own table's: its header, its name width (160 bytes in 1.4.3; tkmm_merge writes 116), records sorted by hash and
name records sorted by name, as the game binary-searches both. Compressed without a dictionary, the frame declaring its
content size (docs/mods.md: a frame without it stops the game).

Format (RESTBL v1, public description: zeldamods.org): 'RESTBL', u32 version, u32 name width, u32 hash records,
u32 name records; then (u32 crc32 of the path, u32 size) per hash record, then (char[name width], u32 size) per name
record (paths whose crc32 collides)."""
from pathlib import Path
import re
import struct

from tools.builder import mod_tools

HEADER = struct.Struct('<6sIIII')
HASH = struct.Struct('<II')
TABLE = re.compile(r'^System/Resource/ResourceSizeTable\.Product\.[^/]*\.rsizetable\.zs$')


class TableError(Exception):
    """A table could not be read or written; the words say which and why."""


def game_table(repo, app, version, path):
    """The game's own compressed table at path (the app's RomFS index and image), or None when the game has none there."""
    manifest_tool, _ = mod_tools.tools(repo, version)
    index_path = mod_tools.app_index(app, version)
    if not index_path.is_file():
        raise TableError(f'{app} has no RomFS index for {version}')
    entry = manifest_tool.read_index(index_path).get(path)
    if entry is None:
        return None
    offset, size = entry
    with (index_path.parent / 'romfs.bin').open('rb') as image:
        image.seek(offset)
        data = image.read(size)
    if len(data) != size:
        raise TableError(f'{path}: the game image ends early')
    return data


def merge_into(repo, app, version, sources, romfs):
    """Apply's part: each table path that two or more of the sources (romfs folders, in order) carry is written into
    romfs (the composed folder) as their merge with the game's table. The lines that say so."""
    carried = {}
    for source in sources:
        folder = Path(source) / 'System/Resource'
        for file in sorted(folder.glob('ResourceSizeTable.Product.*.rsizetable.zs')) if folder.is_dir() else ():
            carried.setdefault(f'System/Resource/{file.name}', []).append(file)
    lines = []
    for path, files in carried.items():
        if len(files) < 2:
            continue
        game = game_table(repo, app, version, path)
        if game is None:
            continue                                    # not this version's table: the later mod's stays, as before
        (Path(romfs) / path).write_bytes(merge(game, [f.read_bytes() for f in files]))
        lines.append(f'{path}: the size tables of {len(files)} mods merged (each record at its largest size)')
    return lines


def is_table(path):
    """Whether a romfs path is a resource size table."""
    return bool(TABLE.match(path))


def _zstd():
    try:
        import compression.zstd as zstd                 # Python 3.14
    except ImportError:
        raise TableError('this Python has no compression.zstd (3.14 is needed)') from None
    return zstd


def parse(data, name='table'):
    """Raw (decompressed) table -> (version, name width, {crc: size}, {name bytes: size})."""
    if len(data) < HEADER.size:
        raise TableError(f'{name}: too short for a RESTBL header')
    magic, version, width, hashes, names = HEADER.unpack_from(data)
    if magic != b'RESTBL':
        raise TableError(f'{name}: not a RESTBL table')
    if HEADER.size + hashes * HASH.size + names * (width + 4) != len(data):
        raise TableError(f'{name}: its counts do not add up to its size')
    at = HEADER.size
    by_hash = dict(HASH.iter_unpack(data[at:at + hashes * HASH.size]))
    at += hashes * HASH.size
    by_name = {}
    for _ in range(names):
        key = data[at:at + width].split(b'\0', 1)[0]
        by_name[key] = struct.unpack_from('<I', data, at + width)[0]
        at += width + 4
    return version, width, by_hash, by_name


def write(version, width, by_hash, by_name):
    """The raw table: hash records sorted by crc, name records by name, names padded with zeros to width."""
    if any(len(key) >= width for key in by_name):
        raise TableError(f'a name record is longer than the table\'s name width ({width})')
    out = [HEADER.pack(b'RESTBL', version, width, len(by_hash), len(by_name))]
    out += [HASH.pack(crc, by_hash[crc]) for crc in sorted(by_hash)]
    out += [key.ljust(width, b'\0') + struct.pack('<I', by_name[key]) for key in sorted(by_name)]
    return b''.join(out)


def _largest(base, tables):
    merged = dict(base)
    for table in tables:
        for key, size in table.items():
            merged[key] = max(size, merged.get(key, 0))
    return merged


def merge(game_table, mod_tables):
    """The game's compressed table and the mods' compressed tables -> one compressed table (see the module's words)."""
    zstd = _zstd()
    version, width, by_hash, by_name = parse(zstd.decompress(game_table), 'the game\'s table')
    mods = [parse(zstd.decompress(raw), f'mod table {i + 1}') for i, raw in enumerate(mod_tables)]
    raw = write(version, width, _largest(by_hash, [m[2] for m in mods]), _largest(by_name, [m[3] for m in mods]))
    packed = zstd.compress(raw, level=9)
    if not (packed[4] >> 6) & 3 or zstd.decompress(packed) != raw:
        raise TableError('the merged table does not read back the same, or its frame has no content size')
    return packed
