"""Read embedded BNSH programs from the verified local Jamboree image.

Only the in-memory NVN control and code ranges enter the key. The archive
names never enter a public list. See third_party/COPIES.md for the layouts.
"""
from compression import zstd
import hashlib
import json
import re
import struct

from inputs import check

STAGES = {'vs': 0, 'ps': 1, 'cs': 5}


def take(data, offset, size):
    check(0 <= offset <= len(data) and 0 <= size <= len(data) - offset, 'range outside container')
    return data[offset:offset + size]


def assets(data):
    """Jamboree stores inline ASST records, with an optional zstd frame per member."""
    check(len(data) >= 48 and data[:4] == b'SCNE', 'bad archive header')
    count, table = struct.unpack_from('<QQ', data, 32)
    check(table >= 48 and table + count * 72 <= len(data), 'bad ASST table')
    for offset in range(table, table + count * 72, 72):
        check(data[offset:offset + 4] == b'ASST', 'bad ASST tag')
        packed, size = struct.unpack_from('<II', data, offset + 20)
        start, = struct.unpack_from('<Q', data, offset + 56)
        block = take(data, start, packed)
        if block.startswith(b'\x28\xb5\x2f\xfd'):
            check(size <= 512 << 20, 'oversized ASST member')
            decoder = zstd.ZstdDecompressor()
            block = decoder.decompress(block, size + 1)
            check(decoder.eof and not decoder.unused_data, 'bad ASST frame')
        check(len(block) == size, 'ASST size mismatch')
        yield block


def programs(data):
    """Use the BNSH variation table and the runtime's ctl_key_len rule."""
    for match in re.finditer(b'BNSH', data):
        start = match.start()
        if data[start + 96:start + 100] != b'grsc':
            continue
        size, = struct.unpack_from('<I', data, start + 28)
        blob = take(data, start, size)
        check(len(blob) >= 136 and blob[12:14] == b'\xff\xfe', 'bad BNSH header')
        count, table = struct.unpack_from('<IQ', blob, 124)
        check(table + 64 * count <= size, 'bad BNSH table')
        for entry in range(table, table + 64 * count, 64):
            program, = struct.unpack_from('<Q', blob, entry + 16)
            check(program + 56 <= size, 'bad BNSH program')
            for stage, slot in (('vs', 8), ('ps', 40), ('cs', 48)):
                at, = struct.unpack_from('<Q', blob, program + slot)
                if not at:
                    continue
                co, bo, nb, nc = struct.unpack('<QQII', take(blob, at + 8, 24))
                control = take(blob, co, nc)
                code = take(blob, bo, nb)
                if nc < 0x7cc:  # shorter SDK records have a different ABI
                    continue
                n, = struct.unpack_from('<I', control, 0x20)
                key_bytes = n if 0x7cc <= n < 0x880 else 0x880
                if nc < key_bytes:
                    continue
                control = control[:key_bytes]
                c1, length = struct.unpack_from('<II', control, 0x700)
                actual, = struct.unpack_from('<I', control, 0x714)
                check(actual == STAGES[stage] and c1 <= length <= nb and length > 0, 'bad shader bounds or stage')
                code = code[:length]
                yield hashlib.sha256(control + code).hexdigest(), (stage, control, code)


def inventory(work, wanted=None):
    root = work / 'extracted/local/romfs'
    rows = json.loads((root / 'index.json').read_text())['files']
    found = {}

    def scan(block):
        for key, shader in programs(block):
            if wanted is None or key in wanted:
                found[key] = shader

    for name in ('main', 'subsdk0', 'sdk'):
        scan((work / 'rewritten/local' / (name + '.patched.bin')).read_bytes())
    with (root / 'romfs.bin').open('rb') as image:
        for row in rows:
            if not row['path'].endswith(('.bea', '.nro')):
                continue
            image.seek(row['offset'])
            data = image.read(row['size'])
            check(len(data) == row['size'], 'short archive')
            if row['path'].endswith('.bea'):
                for asset in assets(data):
                    scan(asset)
            else:
                scan(data)
    if wanted is not None:
        check(wanted <= found.keys(), f'{len(wanted - found.keys())} listed shader(s) not found in the verified image')
    return found
