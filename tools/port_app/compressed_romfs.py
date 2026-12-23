"""The compressed layer of a RomFS section, for the ports' scripts/merge_romfs.py.

Some games keep their RomFS image compressed inside the section (CompressedStorage: the FS header's compression info at
0x178 names a bucket tree of ranges, each kept as it is, all zeros, or one LZ4 block). The section's IVFC hashes cover the
stored bytes, so they all pass without this layer, and the RomFS tables then lie past the end of what was merged ("RomFS
table bounds"). Echoes of Wisdom and Metroid Dread each had this reader. Super Mario Party Jamboree 2.3.0, merged by
games/wonder/scripts, needs it too (#2628; two players' builds stopped there on 2026-12-22), so there is one.

bucket_tree and Ranges also read those scripts' sparse, indirect and AES-CTR-Ex tables."""
import bisect
import hashlib
import struct

from lz4 import block as lz4_block

NODE = 0x4000
CHUNK = 8 << 20
STORED, ZEROS, LZ4 = 0, 1, 3   # a range's kind


def require(ok, why):
    if not ok:
        raise ValueError(why)


def bucket_tree(read, size, header, entry_size, unpack):
    """Entries of a single-level bucket tree (L1 node + entry sets), each with its [start, end) virtual range."""
    magic, version, count = struct.unpack_from('<4sIi', header, 0)
    require(magic == b'BKTR' and version == 1 and count >= 0, 'Unsupported bucket tree header')
    if count == 0:
        return [], 0
    per_set = (NODE - 16) // entry_size
    sets = -(-count // per_set)
    require(sets <= (NODE - 16) // 8, 'Bucket trees with L2 nodes are unsupported')
    # Echoes of Wisdom's base compression table is padded to more nodes than its entries need; the extra nodes are unread.
    require(size >= NODE * (1 + sets) and size % NODE == 0, 'Bucket tree size does not match its entry count')
    l1 = read(0, NODE)
    index, l1_count, total = struct.unpack_from('<iiq', l1, 0)
    require(index == 0 and l1_count == sets, 'Bucket tree L1 node')
    out = []
    for s in range(sets):
        node = read(NODE * (1 + s), NODE)
        index, n, end = struct.unpack_from('<iiq', node, 0)
        require(index == s and 0 < n <= per_set, 'Bucket tree entry set')
        first = struct.unpack_from('<q', l1, 16 + 8 * s)[0] if s else 0
        rows = [unpack(node, 16 + entry_size * k) for k in range(n)]
        require(rows[0][0] == first, 'Bucket tree entry set offset')
        for k, row in enumerate(rows):
            stop = rows[k + 1][0] if k + 1 < n else end
            require(row[0] < stop, 'Bucket tree entries out of order')
            out.append((row[0], stop) + tuple(row[1:]))
    require(len(out) == count and out[-1][1] == total, 'Bucket tree entry count / end offset')
    return out, total


class Ranges:
    """The rows of a bucket tree, looked up by offset."""

    def __init__(self, rows):
        self.rows, self.starts = rows, [r[0] for r in rows]

    def split(self, offset, size):
        """(row, offset within the row's range, length) pieces covering [offset, offset + size)."""
        i = bisect.bisect_right(self.starts, offset) - 1
        while size:
            require(0 <= i < len(self.rows) and self.rows[i][0] <= offset < self.rows[i][1], 'Read outside the table')
            row = self.rows[i]
            n = min(size, row[1] - offset)
            yield row, offset - row[0], n
            offset += n
            size -= n
            i += 1


def compressed_row(node, at):
    offset, physical, kind, _level, physical_size = struct.unpack_from('<qqBb2xI', node, at)
    return offset, physical, kind, physical_size


class Compressed:
    """The image over `read` (the section's stored bytes, `size` of them)."""

    def __init__(self, fs, read, size):
        table_offset, table_size = struct.unpack_from('<qq', fs, 0x178)
        require(0 <= table_offset and table_offset + table_size <= size, 'Compression table out of bounds')
        rows, self.total = bucket_tree(lambda offset, n: read(table_offset + offset, n), table_size, fs[0x188:0x198], 0x18,
                                       compressed_row)
        require(all(kind in (STORED, ZEROS, LZ4) for _, _, _, kind, _ in rows), 'Compression type (expected none / zeros / LZ4)')
        # A stored range is as long as its part of the image; its own size field is not a size (0xffffffff in the games seen).
        require(all(0 <= physical and physical + (end - start if kind == STORED else physical_size) <= table_offset
                    for start, end, physical, kind, physical_size in rows if kind != ZEROS), 'Compressed data out of bounds')
        self.read_stored, self.map, self.last = read, Ranges(rows), (None, b'')
        self.kinds = {kind: sum(r[1] - r[0] for r in rows if r[3] == kind) for kind in (STORED, ZEROS, LZ4)}

    def block(self, start, end, physical, physical_size):
        """An unpacked LZ4 block. A chunk of the image cuts blocks, so the last one is kept."""
        if self.last[0] != start:
            data = lz4_block.decompress(self.read_stored(physical, physical_size), uncompressed_size=end - start)
            require(len(data) == end - start, 'LZ4 block size')
            self.last = (start, data)
        return self.last[1]

    def read(self, offset, size):
        out = bytearray()
        for (start, end, physical, kind, physical_size), within, n in self.map.split(offset, size):
            if kind == ZEROS:
                out += bytes(n)
            elif kind == STORED:
                out += self.read_stored(physical + within, n)
            else:
                out += self.block(start, end, physical, physical_size)[within:within + n]
        return bytes(out)


def reader(f):
    def read(offset, length):
        f.seek(offset)
        data = f.read(length)
        require(len(data) == length, 'Truncated stored data')
        return data
    return read


def write_image(fs, image, verify):
    """Write the section's RomFS image to `image`. verify(path) writes the section's verified bytes to a path and gives their
    block counts, size and SHA-256: those bytes are the image itself, or, with the compressed layer, what it is unpacked
    from. Returns the counts, the image's size and SHA-256, and what the layer's ranges were (None without the layer)."""
    if not struct.unpack_from('<q', fs, 0x180)[0]:
        return *verify(image), None
    stored = image.with_name('romfs.stored.bin')
    counts, size, sha = verify(stored)
    digest = hashlib.sha256()
    with stored.open('rb') as f, image.open('wb') as out:
        compressed = Compressed(fs, reader(f), size)
        for pos in range(0, compressed.total, CHUNK):
            chunk = compressed.read(pos, min(CHUNK, compressed.total - pos))
            out.write(chunk)
            digest.update(chunk)
            if pos % (1 << 30) < CHUNK:
                print(f'decompress: {pos >> 30} / {compressed.total >> 30} GiB', flush=True)
    stored.unlink()
    ranges = dict(stored_size=size, stored_sha256=sha, stored=compressed.kinds[STORED], zeros=compressed.kinds[ZEROS],
                  lz4=compressed.kinds[LZ4])
    return counts, compressed.total, digest.hexdigest(), ranges
