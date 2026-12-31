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
import zlib

from tools.builder import mod_tools

GAMES = re.compile(r'^(v\d+|tk2|oot)$')   # the versions whose game reads such a table: Tears of the Kingdom's and Ocarina of Time's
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
    """Apply's part: each table path the sources (romfs folders, in order) carry is written into romfs (the composed
    folder) as their merge with the game's table. One mod's table alone stays as it came unless it gives a file less than
    the game's own does: the game then runs out of memory reading that file (Tears of the Kingdom, main+0x21794c, crash
    reports 2059-2206: a table with 3072 for a file the game's gives 3200). The lines that say so."""
    carried = {}
    for source in sources:
        folder = Path(source) / 'System/Resource'
        for file in sorted(folder.glob('ResourceSizeTable.Product.*.rsizetable.zs')) if folder.is_dir() else ():
            carried.setdefault(f'System/Resource/{file.name}', []).append(file)
    lines = []
    for path, files in carried.items():
        game = game_table(repo, app, version, path)
        if game is None:
            continue                                    # not this version's table: the later mod's stays, as before
        tables = [f.read_bytes() for f in files]
        less = smaller(game, tables[0]) if len(tables) == 1 else 0
        if len(tables) == 1 and not less:
            continue
        (Path(romfs) / path).write_bytes(merge(game, tables))
        if less:
            lines.append(f"{path}: {less} records of a mod's size table were smaller than the game's or missing: the "
                         f"game's kept")
            continue
        lines.append(f'{path}: the size tables of {len(files)} mods merged (each record at its largest size)')
    return lines


PLATFORMS = mod_tools.PLATFORMS   # version: (the platform the mods are made for, the one the game reads)


def _carried(game_from, game_to, mods_from):
    """{key: size} of the game's own table (game_to) with what the mods changed in the other one carried over: a record the
    mods grow grows by as much (the game's own reservation of it kept, the mods' growth added), one they add is added
    (or kept at its size here when larger), nothing shrinks; game_from is the game's own other table, mods_from the mods'."""
    out = dict(game_to)
    for key, size in mods_from.items():
        own = game_from.get(key)
        if own is None:
            out[key] = max(size, out.get(key, 0))
        elif size > own:
            out[key] = out[key] + size - own if key in out else size
    return out


def carry(game_from, game_to, mods_from, base=None):
    """The game's own compressed table (game_to) with the mods' changes of the other platform's carried over (_carried):
    game_from is the game's own table of that platform, mods_from the composed one. base: the table a mod brought for this
    platform, which takes the game's place. Compressed as merge() writes."""
    zstd = _zstd()
    _, _, from_hash, from_name = _read(game_from, "the game's table it was made for")
    version, width, to_hash, to_name = _read(base or game_to, "the game's own table")
    _, _, mods_hash, mods_name = _read(mods_from, "the mods' table")
    raw = write(version, width, _carried(from_hash, to_hash, mods_hash), _carried(from_name, to_name, mods_name))
    packed = zstd.compress(raw, level=9)
    if not _declares_size(packed) or zstd.decompress(packed) != raw:
        raise TableError('the carried table does not read back the same, or its frame has no content size')
    return packed


def carry_into(repo, app, version, romfs):
    """Apply's part for a game that reads another platform's table than the mods carry (PLATFORMS): each composed table of
    the mods' platform carried into the game's own (carry), written beside it in romfs. The lines that say so."""
    if version not in PLATFORMS:
        return []
    made_for, reads = PLATFORMS[version]
    lines = []
    folder = Path(romfs) / 'System/Resource'
    for file in sorted(folder.glob(f'ResourceSizeTable.Product.*{made_for}rsizetable.zs')) if folder.is_dir() else ():
        path_from = f'System/Resource/{file.name}'
        path_to = path_from.replace(made_for, reads)
        game_from, game_to = game_table(repo, app, version, path_from), game_table(repo, app, version, path_to)
        if game_from is None or game_to is None:
            continue
        brought = Path(romfs) / path_to
        packed = carry(game_from, game_to, file.read_bytes(), brought.read_bytes() if brought.is_file() else None)
        brought.write_bytes(packed)
        lines.append(f'{path_to}: what the mods change in {file.name} carried over (the game reads this one)')
    return lines


FRAME = 18   # bytes that hold a zstd frame's header with its content size (RFC 8878 3.1.1.1: 14 at most, 4 of magic)
STEP = 32    # the game rounds a file's size up to this in its table (the 34 fonts of Ocarina of Time: size up to 32, + 264)


def _unpacked(head):
    """The size a compressed file unpacks to, as its frame's header says, or None (not zstd, or no size in it)."""
    zstd = _zstd()
    if head[:4] != b'\x28\xb5\x2f\xfd' or not _declares_size(head):
        return None
    try:
        return zstd.get_frame_info(head).decompressed_size
    except zstd.ZstdError:
        return None


def _up(size):
    return -(-size // STEP) * STEP


def grown(by_hash, by_name, own_hash, own_name, sizes):
    """The records ({key: size} of by_hash, by_name) that are too small for the mods' larger files, at the size they need.
    sizes: path (as in the table) -> (unpacked size of the game's file, of the mods'); own_*: the game's own table. A file
    needs at least the game's own record and what it grew by; a record already that large stays, none shrinks."""
    hashes, names = {}, {}
    for path, (was, now) in sizes.items():
        more = _up(now) - _up(was)
        name, crc = path.encode(), zlib.crc32(path.encode())
        have, own, out, key = ((by_name, own_name, names, name) if name in own_name else (by_hash, own_hash, hashes, crc))
        if more > 0 and key in own and have.get(key, 0) < own[key] + more:
            out[key] = own[key] + more
    return hashes, names


def grow_into(repo, app, version, romfs):
    """Apply's part, last: the table the game reads gets room for every file of the composed romfs that unpacks to more than
    the game's own. A mod can replace a file with a larger one and bring no table, or have it replaced by another mod's:
    the game then has no memory for the file, takes it for missing and ends at start (Ocarina of Time with an icon font
    beside Character Select, main+0xa7f6d4, crash reports 1732 and 1733; Tears of the Kingdom, main+0xc609f4). The table is
    written into romfs when no mod brought one. The lines that say so."""
    manifest_tool, _ = mod_tools.tools(repo, version)
    index_path = mod_tools.app_index(app, version)
    if not index_path.is_file():
        return []                                       # Apply's own check says what is wrong with such an app
    index, romfs = manifest_tool.read_index(index_path), Path(romfs)
    reads = PLATFORMS.get(version, ('', ''))[1]
    tables = [path for path in index if is_table(path) and reads in path]
    if len(tables) != 1:
        return []
    sizes = {}
    with (index_path.parent / 'romfs.bin').open('rb') as image:
        for file in sorted(romfs.rglob('*.zs')):
            path = file.relative_to(romfs).as_posix()
            if path not in index or is_table(path):
                continue
            image.seek(index[path][0])
            was = _unpacked(image.read(min(FRAME, index[path][1])))
            with file.open('rb') as handle:
                now = _unpacked(handle.read(FRAME))
            if was is not None and now is not None and now > was:
                sizes[path[:-len('.zs')]] = (was, now)
    if not sizes:
        return []
    game = game_table(repo, app, version, tables[0])
    brought = romfs / tables[0]
    layout, width, by_hash, by_name = _read(brought.read_bytes() if brought.is_file() else game, "the mods' table")
    _, _, own_hash, own_name = _read(game, "the game's table")
    hashes, names = grown(by_hash, by_name, own_hash, own_name, sizes)
    if not hashes and not names:
        return []
    raw = write(layout, width, {**by_hash, **hashes}, {**by_name, **names})
    packed = _zstd().compress(raw, level=9)
    if not _declares_size(packed) or _zstd().decompress(packed) != raw:
        raise TableError('the grown table does not read back the same, or its frame has no content size')
    brought.parent.mkdir(parents=True, exist_ok=True)
    brought.write_bytes(packed)
    return [f'{tables[0]}: room made for {len(hashes) + len(names)} files that are larger than the game\'s own']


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


def _read(packed, name):
    """parse() of a compressed table."""
    zstd = _zstd()
    try:
        raw = zstd.decompress(packed)
    except zstd.ZstdError as e:
        raise TableError(f'{name}: {e}') from None
    return parse(raw, name)


def write(version, width, by_hash, by_name):
    """The raw table: hash records sorted by crc, name records by name, names padded with zeros to width."""
    if any(len(key) >= width for key in by_name):
        raise TableError(f'a name record is longer than the table\'s name width ({width})')
    out = [HEADER.pack(b'RESTBL', version, width, len(by_hash), len(by_name))]
    out += [HASH.pack(crc, by_hash[crc]) for crc in sorted(by_hash)]
    out += [key.ljust(width, b'\0') + struct.pack('<I', by_name[key]) for key in sorted(by_name)]
    return b''.join(out)


def _declares_size(packed):
    """Whether a zstd frame declares its content size (RFC 8878 3.1.1.1.1): a Frame_Content_Size_Flag, or the
    Single_Segment_Flag, with which a size under 256 takes one byte and the flag stays 0."""
    descriptor = packed[4]
    return bool((descriptor >> 6) & 3 or (descriptor >> 5) & 1)


def _largest(base, tables):
    merged = dict(base)
    for table in tables:
        for key, size in table.items():
            merged[key] = max(size, merged.get(key, 0))
    return merged


def smaller(game_table, mod_table):
    """How many of the game's records a mod's table (both compressed) lacks or gives a smaller size."""
    _, _, by_hash, by_name = _read(game_table, "the game's table")
    _, _, mod_hash, mod_name = _read(mod_table, "the mod's table")
    return sum(have.get(key, 0) < size for own, have in ((by_hash, mod_hash), (by_name, mod_name))
               for key, size in own.items())


def merge(game_table, mod_tables):
    """The game's compressed table and the mods' compressed tables -> one compressed table (see the module's words)."""
    zstd = _zstd()
    version, width, by_hash, by_name = _read(game_table, "the game's table")
    mods = [_read(raw, f'mod table {i + 1}') for i, raw in enumerate(mod_tables)]
    raw = write(version, width, _largest(by_hash, [m[2] for m in mods]), _largest(by_name, [m[3] for m in mods]))
    packed = zstd.compress(raw, level=9)
    if not _declares_size(packed) or zstd.decompress(packed) != raw:
        raise TableError('the merged table does not read back the same, or its frame has no content size')
    return packed
