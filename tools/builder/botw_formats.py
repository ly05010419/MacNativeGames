"""Breath of the Wild's container formats as the Switch versions store them (little endian), read and written for the
BCML package merge (mod_botw; user 2026-12-05 chose "a": our own MIT code, no BCML / UKMM). Written from the formats'
public descriptions (zeldamods.org: Yaz0, SARC, ResourceSizeTable.product.rsizetable, AAMP); nothing taken from the game.

- Yaz0: read; written as one literal run per 8 bytes (a valid stream every reader takes; no search for repeats), the
  header's alignment field kept from the file it replaces.
- SARC: name -> bytes in their order, and per file the alignment its offset proves (the largest power of two dividing
  it, up to MAX_ALIGN: never less than the archive needed). Written with the names hashed (multiplier 0x65), sorted by
  hash, each file at a multiple of its alignment.
- RSTB: the CRC32 table and the name table (128-byte names) of the resource size table.
- AAMP (version 2): a list of named lists, objects and parameters by name hash; a parameter's value kept as its type and
  raw bytes, so a merge copies values without reading them."""
from dataclasses import dataclass, field
import struct
import zlib

MAX_ALIGN = 0x2000
SARC_KEY = 0x65
MAX_YAZ0_BYTES = 512 << 20
MAX_SARC_NODES = 65536
MAX_SARC_BYTES = 512 << 20
MAX_SARC_NAME_LEN = 4096


class FormatError(ValueError):
    pass


# --- Yaz0 -----------------------------------------------------------------------------------------------------------

def is_yaz0(data):
    return data[:4] == b'Yaz0'


def yaz0_size(data):
    """The decompressed size the header gives (the size the resource size table counts)."""
    if not is_yaz0(data):
        return len(data)
    if len(data) < 16:
        raise FormatError('Yaz0: truncated header')
    return struct.unpack_from('>I', data, 4)[0]


def yaz0_alignment(data):
    if not is_yaz0(data):
        return 0
    if len(data) < 16:
        raise FormatError('Yaz0: truncated header')
    return struct.unpack_from('>I', data, 8)[0]


def yaz0_decompress(data, limit=None):
    """The decompressed bytes; with limit, only the first limit of them (enough to see what a file is)."""
    if not is_yaz0(data):
        return bytes(data[:limit] if limit else data)
    if len(data) < 16:
        raise FormatError('Yaz0: truncated header')
    unpacked = struct.unpack_from('>I', data, 4)[0]
    size = min(unpacked, limit) if limit is not None else unpacked
    if size > MAX_YAZ0_BYTES:
        raise FormatError(f'Yaz0: declared size too large ({unpacked})')
    out, i, n = bytearray(size), 16, 0
    try:
        while n < size:
            code = data[i]
            i += 1
            for bit in range(8):
                if n >= size:
                    break
                if code & (0x80 >> bit):
                    out[n] = data[i]
                    n, i = n + 1, i + 1
                    continue
                b1, b2 = data[i], data[i + 1]
                i += 2
                distance, length = ((b1 & 0xF) << 8 | b2) + 1, b1 >> 4
                if length == 0:
                    length, i = data[i] + 0x12, i + 1
                else:
                    length += 2
                if distance > n:
                    raise FormatError('Yaz0: a copy outside the data')
                if n + length > unpacked:
                    raise FormatError('Yaz0: a copy exceeds declared uncompressed size')
                if limit is not None and n + length > size:
                    length = size - n
                start = n - distance
                if distance >= length:
                    out[n:n + length] = out[start:start + length]
                else:
                    for k in range(length):
                        out[n + k] = out[start + k]
                n += length
    except IndexError:
        raise FormatError('Yaz0: the data ends early') from None
    return bytes(out)


def yaz0_compress(data, alignment=0):
    """data as a Yaz0 stream of literal bytes only (every group flagged 0xFF)."""
    data = bytes(data)
    out = bytearray(b'Yaz0' + struct.pack('>III', len(data), alignment, 0))
    for k in range(0, len(data), 8):
        chunk = data[k:k + 8]
        out.append((0xFF << (8 - len(chunk))) & 0xFF)
        out += chunk
    return bytes(out)


# --- SARC -----------------------------------------------------------------------------------------------------------

def is_sarc(data):
    return data[:4] == b'SARC'


@dataclass
class Sarc:
    files: dict = field(default_factory=dict)       # name -> bytes, in the archive's order
    align: dict = field(default_factory=dict)       # name -> the alignment its place proves
    big_endian: bool = False


def _proven(offset):
    return min(offset & -offset, MAX_ALIGN) if offset else MAX_ALIGN


def sarc_hash(name):
    h = 0
    for b in name.encode():
        h = (h * SARC_KEY + (b - 256 if b > 127 else b)) & 0xFFFFFFFF
    return h


def sarc_read(data, max_nodes=MAX_SARC_NODES, max_bytes=MAX_SARC_BYTES):
    if not is_sarc(data) or len(data) < 0x20:
        raise FormatError('not a SARC archive')
    if data[6:8] == b'\xfe\xff':
        e = '>'
    elif data[6:8] == b'\xff\xfe':
        e = '<'
    else:
        raise FormatError('SARC: invalid byte order mark')
    try:
        header, file_size, data_offset = struct.unpack_from(e + 'HxxII', data, 4)
        if header < 0x14 or file_size != len(data) or data_offset > len(data) or header + 12 > len(data):
            raise FormatError('SARC: invalid header size or bounds')
        p = header
        if data[p:p + 4] != b'SFAT':
            raise FormatError('SARC: no SFAT')
        sfat_header, count = struct.unpack_from(e + 'HH', data, p + 4)
        if count > max_nodes:
            raise FormatError(f'SARC: too many entries ({count})')
        if sfat_header < 12 or p + sfat_header + 16 * count + 8 > len(data):
            raise FormatError('SARC: truncated SFAT')
        nodes = [struct.unpack_from(e + 'IIII', data, p + sfat_header + 16 * k) for k in range(count)]
        q = p + sfat_header + 16 * count
        if data[q:q + 4] != b'SFNT':
            raise FormatError('SARC: no SFNT')
        sfnt_header, = struct.unpack_from(e + 'H', data, q + 4)
        names = q + sfnt_header
        if sfnt_header < 8 or names > data_offset:
            raise FormatError('SARC: invalid SFNT bounds')
        # Pass 1: validate names, bounds, uniqueness, total byte budget, and non-overlapping spans BEFORE slicing any payload.
        entries, seen, spans, total_bytes = [], set(), [], 0
        for h, attr, start, end in nodes:
            if attr >> 24:
                at = names + (attr & 0xFFFFFF) * 4
                if at >= data_offset:
                    raise FormatError('SARC: file name offset outside SFNT')
                nul = data.find(b'\0', at, min(data_offset, at + MAX_SARC_NAME_LEN + 1))
                if nul < 0 or nul == at:
                    raise FormatError('SARC: unterminated or overlong file name')
                name = data[at:nul].decode('utf-8')
            else:
                raise FormatError(f'SARC: a file without a name ({h:08x})')
            if data_offset + end > len(data) or start > end:
                raise FormatError(f'SARC: {name} lies outside the archive')
            if name in seen:
                raise FormatError(f'SARC: duplicate file {name}')
            seen.add(name)
            size = end - start
            total_bytes += size
            if total_bytes > max_bytes:
                raise FormatError('SARC: extracted member bytes exceed budget')
            if size:
                spans.append((start, end))
            entries.append((name, start, end))
        if len(spans) >= 2:
            spans.sort()
            for i in range(1, len(spans)):
                if spans[i][0] < spans[i - 1][1]:
                    raise FormatError('SARC: overlapping member slices')
        # Pass 2: slice verified, disjoint member payloads.
        out = Sarc(big_endian=e == '>')
        for name, start, end in entries:
            out.files[name] = bytes(data[data_offset + start:data_offset + end])
            out.align[name] = _proven(data_offset + start)
        return out
    except (struct.error, UnicodeDecodeError, ValueError) as err:
        if isinstance(err, FormatError):
            raise
        raise FormatError(f'SARC: {err}') from None


def _round(n, a):
    return (n + a - 1) // a * a


def sarc_write(archive):
    e = '>' if archive.big_endian else '<'
    names = sorted(archive.files, key=sarc_hash)
    hashes = [sarc_hash(n) for n in names]
    if len(set(hashes)) != len(hashes):
        raise FormatError('SARC: two names with one hash')
    table, offsets = bytearray(), []
    for name in names:
        offsets.append(len(table))
        table += name.encode() + b'\0'
        table += b'\0' * (_round(len(table), 4) - len(table))
    head = 0x14 + 0xC + 16 * len(names) + 8 + len(table)
    aligns = [max(4, archive.align.get(n, 4)) for n in names]
    data_offset = _round(head, max(aligns, default=4))
    body, nodes = bytearray(), bytearray()
    for name, h, name_at, a in zip(names, hashes, offsets, aligns):
        if name_at // 4 > 0xFFFFFF:
            raise FormatError('SARC: name table exceeds 24-bit SFAT offset limit')
        start = _round(data_offset + len(body), a) - data_offset
        body += b'\0' * (start - len(body))
        body += archive.files[name]
        nodes += struct.pack(e + 'IIII', h, 0x01000000 | name_at // 4, start, start + len(archive.files[name]))
    size = data_offset + len(body)
    out = bytearray(b'SARC' + struct.pack(e + 'HHIIHH', 0x14, 0xFEFF, size, data_offset, 0x100, 0))
    out += b'SFAT' + struct.pack(e + 'HHI', 0xC, len(names), SARC_KEY) + nodes
    out += b'SFNT' + struct.pack(e + 'HH', 8, 0) + table
    out += b'\0' * (data_offset - len(out))
    out += body
    return bytes(out)


# --- the resource size table ----------------------------------------------------------------------------------------

@dataclass
class Rstb:
    crcs: dict = field(default_factory=dict)        # CRC32 of the canonical path -> size
    names: dict = field(default_factory=dict)       # canonical path -> size (paths whose CRC32 two share)

    def get(self, path):
        if path in self.names:
            return self.names[path]
        return self.crcs.get(zlib.crc32(path.encode()))

    def set(self, path, size):
        if path in self.names:
            self.names[path] = size
        else:
            self.crcs[zlib.crc32(path.encode())] = size

    def delete(self, path):
        self.names.pop(path, None)
        self.crcs.pop(zlib.crc32(path.encode()), None)


def rstb_read(data):
    data = yaz0_decompress(data)
    if data[:4] != b'RSTB' or len(data) < 12:
        raise FormatError('not a resource size table')
    try:
        crc_count, name_count = struct.unpack_from('<II', data, 4)
        if 12 + 8 * crc_count + 132 * name_count != len(data):
            raise FormatError('not a little endian (Switch) resource size table')
        table = Rstb()
        for k in range(crc_count):
            crc, size = struct.unpack_from('<II', data, 12 + 8 * k)
            table.crcs[crc] = size
        base = 12 + 8 * crc_count
        for k in range(name_count):
            record = data[base + 132 * k:base + 132 * (k + 1)]
            table.names[record[:128].split(b'\0', 1)[0].decode('utf-8')] = struct.unpack_from('<I', record, 128)[0]
        return table
    except (struct.error, UnicodeDecodeError, ValueError) as err:
        if isinstance(err, FormatError):
            raise
        raise FormatError(f'RSTB: {err}') from None


def rstb_write(table):
    out = bytearray(b'RSTB' + struct.pack('<II', len(table.crcs), len(table.names)))
    for crc in sorted(table.crcs):
        out += struct.pack('<II', crc, table.crcs[crc])
    for name in sorted(table.names):
        raw = name.encode()
        if len(raw) >= 128:
            raise FormatError(f'RSTB: name too long: {name}')
        out += raw + b'\0' * (128 - len(raw)) + struct.pack('<I', table.names[name])
    return bytes(out)


def canonical(path, data=None):
    """The path the resource size table names a file by: inside any archive, without the 's' a compressed file's
    extension carries (Actor/Pack/X.sbactorpack -> Actor/Pack/X.bactorpack)."""
    stem, dot, ext = path.rpartition('.')
    if dot and ext.startswith('s') and len(ext) > 1 and (data is None or is_yaz0(data)):
        return f'{stem}.{ext[1:]}'
    return path


# --- AAMP -----------------------------------------------------------------------------------------------------------

STRING_TYPES = {7, 8, 15, 20}
BUFFER_TYPES = {13: 4, 14: 4, 18: 4, 19: 1}         # type -> element size; the count is the u32 before the data
FIXED = {0: 4, 1: 4, 2: 4, 3: 8, 4: 12, 5: 16, 6: 16, 9: 0x80, 10: 0x100, 11: 0x180, 12: 0x200, 16: 16, 17: 4}


@dataclass
class PObject:
    params: dict = field(default_factory=dict)     # name hash -> (type, raw bytes)


@dataclass
class PList:
    lists: dict = field(default_factory=dict)       # name hash -> PList
    objects: dict = field(default_factory=dict)     # name hash -> PObject


@dataclass
class Aamp:
    root: PList
    root_name: int = zlib.crc32(b'param_root')
    kind: bytes = b'xml'
    pio_version: int = 0


def name_hash(name):
    return zlib.crc32(name.encode())


def aamp_read(data):
    if data[:4] != b'AAMP':
        raise FormatError('not an AAMP file')
    try:
        version, flags = struct.unpack_from('<II', data, 4)
        if version != 2 or not flags & 1:
            raise FormatError('AAMP: only version 2, little endian')
        pio_version, pio_offset = struct.unpack_from('<II', data, 0x10)
        kind = data[0x30:data.index(b'\0', 0x30)]

        def value(at, kind_):
            if kind_ in STRING_TYPES:
                return data[at:data.index(b'\0', at)]
            if kind_ in BUFFER_TYPES:
                count, = struct.unpack_from('<I', data, at - 4)
                return data[at:at + count * BUFFER_TYPES[kind_]]
            if kind_ not in FIXED:
                raise FormatError(f'AAMP: unknown parameter type {kind_}')
            return data[at:at + FIXED[kind_]]

        def obj(at):
            _, params_at, count = struct.unpack_from('<IHH', data, at)
            out = PObject()
            for k in range(count):
                p = at + params_at * 4 + 8 * k
                crc, word = struct.unpack_from('<II', data, p)
                out.params[crc] = (word >> 24, bytes(value(p + (word & 0xFFFFFF) * 4, word >> 24)))
            return out

        def plist(at, depth=0):
            if depth > 64:
                raise FormatError('AAMP: lists nested too deep')
            _, lists_at, nlists, objects_at, nobjects = struct.unpack_from('<IHHHH', data, at)
            out = PList()
            for k in range(nlists):
                child = at + lists_at * 4 + 12 * k
                out.lists[struct.unpack_from('<I', data, child)[0]] = plist(child, depth + 1)
            for k in range(nobjects):
                child = at + objects_at * 4 + 8 * k
                out.objects[struct.unpack_from('<I', data, child)[0]] = obj(child)
            return out

        root_at = 0x30 + pio_offset
        return Aamp(plist(root_at), struct.unpack_from('<I', data, root_at)[0], bytes(kind), pio_version)
    except (struct.error, ValueError) as e:
        if isinstance(e, FormatError):
            raise
        raise FormatError(f'AAMP: {e}') from None


def aamp_write(pio):
    lists, objects, params = [(pio.root_name, pio.root)], [], []
    first_list, first_object = {}, {}                # index in lists -> index of its first child list / object
    k = 0
    while k < len(lists):                            # breadth first: a list's children are together, after it
        _, plist = lists[k]
        first_list[k] = len(lists)
        lists.extend(plist.lists.items())
        first_object[k] = len(objects)
        objects.extend(plist.objects.items())
        k += 1
    first_param = []
    for _, o in objects:
        first_param.append(len(params))
        params.extend(o.params.items())
    kind = pio.kind + b'\0'
    kind += b'\0' * (_round(len(kind), 4) - len(kind))
    lists_at = 0x30 + len(kind)
    objects_at = lists_at + 12 * len(lists)
    params_at = objects_at + 8 * len(objects)
    data_at = params_at + 8 * len(params)
    data, strings, string_at, placed = bytearray(), bytearray(), {}, []
    for _, (kind_, raw) in params:
        if kind_ in STRING_TYPES:
            placed.append(None)
            if raw not in string_at:
                string_at[raw] = len(strings)
                strings += raw + b'\0'
                strings += b'\0' * (_round(len(strings), 4) - len(strings))
            continue
        if kind_ in BUFFER_TYPES:
            data += struct.pack('<I', len(raw) // BUFFER_TYPES[kind_])
        placed.append(len(data))
        data += raw + b'\0' * (_round(len(raw), 4) - len(raw))
    strings_at = data_at + len(data)
    out = bytearray(data_at)

    def rel(frm, to):
        if (to - frm) % 4 or not 0 <= (to - frm) // 4 <= 0xFFFF:
            raise FormatError('AAMP: too large to write')
        return (to - frm) // 4

    for k, (crc, plist) in enumerate(lists):
        at = lists_at + 12 * k
        struct.pack_into('<IHHHH', out, at, crc, rel(at, lists_at + 12 * first_list[k]), len(plist.lists),
                         rel(at, objects_at + 8 * first_object[k]), len(plist.objects))
    for k, (crc, o) in enumerate(objects):
        at = objects_at + 8 * k
        struct.pack_into('<IHH', out, at, crc, rel(at, params_at + 8 * first_param[k]), len(o.params))
    for k, ((crc, (kind_, raw)), where) in enumerate(zip(params, placed)):
        at = params_at + 8 * k
        target = strings_at + string_at[raw] if where is None else data_at + where
        if (target - at) // 4 > 0xFFFFFF:
            raise FormatError('AAMP: too large to write')
        struct.pack_into('<II', out, at, crc, (target - at) // 4 | kind_ << 24)
    out[0x30:0x30 + len(kind)] = kind
    out += data + strings
    struct.pack_into('<4sIIIIIIIIIII', out, 0, b'AAMP', 2, 3, len(out), pio.pio_version, len(kind), len(lists),
                     len(objects), len(params), len(data), len(strings), 0)
    return bytes(out)


def aamp_string(param):
    """A string parameter's text."""
    kind_, raw = param
    if kind_ not in STRING_TYPES:
        raise FormatError('AAMP: not a string parameter')
    return raw.decode()
