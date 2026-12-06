"""Tears of the Kingdom's save files (progress.sav, direct_file_save_related.sav): read them and change a few items, for
the 蓝图 page (totk_blueprint.py; user 2026-12-05: "设置里支持 导入cai文件"). Our own MIT code, from the layout read off
the player's saves (checked: the 1.4.x saves of this Mac tile exactly):

  0x00 u32 0x01020304, 0x04 u32 version, 0x08 u32 where the data area starts
  0x20 (u32 hash, u32 value) pairs up to the data area, in 33 groups (GROUPS order), each opened by a pair whose hash is 0.
       The hash is murmur3_32 (seed 0) of the item's name. Bool, Int, Float, Enum and UInt hold their value in the pair;
       every other kind holds the file offset of its data.
  data the items' data back to back in offset order, then the Bool64bitKey block, then zeros to the file's fixed size.

Arrays are {u32 count, elements}; BoolArray elements are bits (a u32 per 32); Binary is {u32 length, bytes};
BinaryArray is {u32 count, {u32 length, bytes} each}. Changing a BinaryArray element's length moves everything after it:
every offset past it moves too and the zeros at the end give or take the difference, so the file keeps its size.

Every change returns a new Save; the bytes of the old one are never touched."""
from dataclasses import dataclass
import struct

MAGIC = 0x01020304
GROUPS = ('Bool', 'BoolArray', 'Int', 'IntArray', 'Float', 'FloatArray', 'Enum', 'EnumArray', 'Vector2', 'Vector2Array',
          'Vector3', 'Vector3Array', 'String16', 'String16Array', 'String32', 'String32Array', 'String64', 'String64Array',
          'Binary', 'BinaryArray', 'UInt', 'UIntArray', 'Int64', 'Int64Array', 'UInt64', 'UInt64Array', 'WString16',
          'WString16Array', 'WString32', 'WString32Array', 'WString64', 'WString64Array', 'Bool64bitKey')
INLINE = frozenset(('Bool', 'Int', 'Float', 'Enum', 'UInt'))
ELEMENT = {'IntArray': 4, 'FloatArray': 4, 'EnumArray': 4, 'Vector2': 8, 'Vector2Array': 8, 'Vector3': 12,
           'Vector3Array': 12, 'String16': 16, 'String16Array': 16, 'String32': 32, 'String32Array': 32, 'String64': 64,
           'String64Array': 64, 'UIntArray': 4, 'Int64': 8, 'Int64Array': 8, 'UInt64': 8, 'UInt64Array': 8,
           'WString16': 32, 'WString16Array': 32, 'WString32': 64, 'WString32Array': 64, 'WString64': 128,
           'WString64Array': 128}
SCALAR_ARRAYS = {'IntArray': 'i', 'FloatArray': 'f', 'UIntArray': 'I', 'EnumArray': 'I'}
HEADER = 0x20


class SaveError(ValueError):
    """Not a save of this layout, or a change that does not fit it."""


def murmur3(data, seed=0):
    """murmur3_32 of bytes: the save's item hashes."""
    c1, c2, h = 0xcc9e2d51, 0x1b873593, seed

    def rotl(x, r):
        return ((x << r) | (x >> (32 - r))) & 0xffffffff

    def mix(k):
        return (rotl((k * c1) & 0xffffffff, 15) * c2) & 0xffffffff

    whole = len(data) // 4 * 4
    for (k,) in struct.iter_unpack('<I', data[:whole]):
        h = (rotl(h ^ mix(k), 13) * 5 + 0xe6546b64) & 0xffffffff
    if len(data) > whole:
        h ^= mix(int.from_bytes(data[whole:], 'little'))
    h ^= len(data)
    for shift, mul in ((16, 0x85ebca6b), (13, 0xc2b2ae35)):
        h = ((h ^ (h >> shift)) * mul) & 0xffffffff
    return h ^ (h >> 16)


def name_hash(name):
    return murmur3(name.encode())


@dataclass(frozen=True)
class Item:
    group: str
    hash: int
    value: int        # the value (inline kinds) or the data's offset
    pair: int         # where the pair is in the file


def _items(buf):
    if len(buf) < HEADER or struct.unpack_from('<I', buf, 0)[0] != MAGIC:
        raise SaveError('not a Tears of the Kingdom save')
    data = struct.unpack_from('<I', buf, 8)[0]
    if not HEADER <= data <= len(buf) or (data - HEADER) % 8:
        raise SaveError("the save's data area is out of place")
    items, group = {}, -1
    for pos in range(HEADER, data, 8):
        h, v = struct.unpack_from('<II', buf, pos)
        if h == 0:
            group += 1
            if group >= len(GROUPS):
                raise SaveError('the save has more groups than this layout')
            continue
        if group < 0:
            raise SaveError("the save's first pair opens no group")
        items[h] = Item(GROUPS[group], h, v, pos)
    if group != len(GROUPS) - 1:
        raise SaveError(f'the save has {group + 1} groups, not {len(GROUPS)}')
    return data, items


def _length(buf, group, off):
    """Bytes of an item's data at off."""
    if group == 'Binary':
        return 4 + struct.unpack_from('<I', buf, off)[0]
    if not group.endswith('Array'):
        return ELEMENT[group]
    count = struct.unpack_from('<I', buf, off)[0]
    if group == 'BoolArray':
        return 4 + 4 * ((count + 31) // 32)
    if group == 'BinaryArray':
        pos = off + 4
        for _ in range(count):
            pos += 4 + struct.unpack_from('<I', buf, pos)[0]
        return pos - off
    return 4 + count * ELEMENT[group]


def _stored(buf, item):
    """An item's value as stored: the pair's value (inline kinds), else its data's bytes."""
    if item.group in INLINE:
        return item.value
    if item.group == 'Bool64bitKey':
        return buf[item.value:].rstrip(b'\0') if item.value else b''
    return buf[item.value:item.value + _length(buf, item.group, item.value)]


@dataclass(frozen=True)
class Save:
    buf: bytes

    @classmethod
    def read(cls, data):
        save = cls(bytes(data))
        save.check()
        return save

    @property
    def version(self):
        return struct.unpack_from('<I', self.buf, 4)[0]

    def items(self):
        return _items(self.buf)[1]

    def item(self, h, group=None):
        found = self.items().get(h)
        if found is None:
            raise SaveError(f'the save has no item {h}')
        if group and found.group != group:
            raise SaveError(f'item {h} is a {found.group}, not a {group}')
        return found

    def check(self):
        """The data area tiles: every item's data starts where the one before ends, from the data area's start."""
        data, items = _items(self.buf)
        pos = data
        for item in sorted((i for i in items.values() if i.group not in INLINE and i.group != 'Bool64bitKey'),
                           key=lambda i: i.value):
            if item.value != pos:
                raise SaveError(f"the save's data does not tile at {pos:#x} (item {item.hash} at {item.value:#x})")
            pos += _length(self.buf, item.group, item.value)
            if pos > len(self.buf):
                raise SaveError('an item runs past the end of the save')
        return pos

    # --- reading
    def inline(self, h):
        item = self.item(h)
        if item.group not in INLINE:
            raise SaveError(f'item {h} is a {item.group}, not a value')
        return struct.unpack('<i' if item.group == 'Int' else '<I', struct.pack('<I', item.value))[0]

    def array(self, h):
        """An array item as a list: ints, floats, bools, (x, y, z) tuples or bytes."""
        item = self.item(h)
        off, group = item.value, item.group
        count = struct.unpack_from('<I', self.buf, off)[0]
        if group == 'BoolArray':
            words = struct.unpack_from(f'<{(count + 31) // 32}I', self.buf, off + 4)
            return [bool(words[i // 32] >> (i % 32) & 1) for i in range(count)]
        if group == 'BinaryArray':
            out, pos = [], off + 4
            for _ in range(count):
                n = struct.unpack_from('<I', self.buf, pos)[0]
                out.append(self.buf[pos + 4:pos + 4 + n])
                pos += 4 + n
            return out
        if group in SCALAR_ARRAYS:
            return list(struct.unpack_from(f'<{count}{SCALAR_ARRAYS[group]}', self.buf, off + 4))
        if group == 'Vector3Array':
            return [struct.unpack_from('<3f', self.buf, off + 4 + 12 * i) for i in range(count)]
        raise SaveError(f'item {h}: {group} is not read here')

    # --- changing (each returns a new Save)
    def with_inline(self, h, value):
        item = self.item(h)
        if item.group not in INLINE:
            raise SaveError(f'item {h} is a {item.group}, not a value')
        buf = bytearray(self.buf)
        struct.pack_into('<i' if item.group == 'Int' else '<I', buf, item.pair + 4, value)
        return Save(bytes(buf))

    def with_element(self, h, index, value):
        """One element of a fixed-size array (BoolArray, Vector3Array, IntArray, FloatArray, UIntArray, EnumArray) set."""
        item = self.item(h)
        off, group = item.value, item.group
        count = struct.unpack_from('<I', self.buf, off)[0]
        if not 0 <= index < count:
            raise SaveError(f'item {h} has {count} elements, not {index + 1}')
        buf = bytearray(self.buf)
        if group == 'BoolArray':
            at = off + 4 + 4 * (index // 32)
            word = struct.unpack_from('<I', buf, at)[0]
            bit = 1 << (index % 32)
            struct.pack_into('<I', buf, at, word | bit if value else word & ~bit)
        elif group == 'Vector3Array':
            struct.pack_into('<3f', buf, off + 4 + 12 * index, *value)
        elif group in SCALAR_ARRAYS:
            struct.pack_into('<' + SCALAR_ARRAYS[group], buf, off + 4 + 4 * index, value)
        else:
            raise SaveError(f'item {h}: {group} elements are not set here')
        return Save(bytes(buf))

    def with_binary(self, h, index, data):
        """One element of a BinaryArray replaced by data of any length: the data after it moves, and so do the offsets
        that point past it; the zeros at the end of the file take up the difference."""
        item = self.item(h, 'BinaryArray')
        count = struct.unpack_from('<I', self.buf, item.value)[0]
        if not 0 <= index < count:
            raise SaveError(f'item {h} has {count} elements, not {index + 1}')
        pos = item.value + 4
        for _ in range(index):
            pos += 4 + struct.unpack_from('<I', self.buf, pos)[0]
        old = 4 + struct.unpack_from('<I', self.buf, pos)[0]
        new = struct.pack('<I', len(data)) + bytes(data)
        delta = len(new) - old
        body = self.buf[:pos] + new + self.buf[pos + old:]
        if delta > 0:
            if any(body[len(self.buf):]):
                raise SaveError('the save has no room left for this')
            body = body[:len(self.buf)]
        else:
            body = body + bytes(-delta)
        buf = bytearray(body)
        for other in self.items().values():
            if other.group not in INLINE and other.value > item.value:
                struct.pack_into('<I', buf, other.pair + 4, other.value + delta)
        moved = Save(bytes(buf))
        moved.check()
        return moved


def changed_items(before, after):
    """The hashes of the items whose value or data differ between two saves of the same layout."""
    a, b = before.items(), after.items()
    if a.keys() != b.keys() or any(a[h].group != b[h].group for h in a):
        raise SaveError('the two saves do not hold the same items')
    return sorted(h for h in a if _stored(before.buf, a[h]) != _stored(after.buf, b[h]))
