#!/usr/bin/env python3
"""Which words of main's code, padding and read-only data the app changed: the record the cheats read (runtime/cheats.c).

A cheat may write main below its data only over the game's own retail words. The rewrite (third_party/d2r/patch_nso.py)
turns 43,488 instructions of 1.4.3's main into branches into the patch area and 8 "blr x18" into "blr x30"; an ExeFS mod
merged at build time changes more. The runtime cannot tell those from retail words, so the build writes them down:
every 4-byte word below the data segment where the retail module (extracted/<version>/exefs/main) and the rewritten
image (rewritten/<version>/main.patched.bin) differ.

The file (little-endian): b"MNGWORD1", the rewritten image's SHA-256 as 64 lowercase hex digits (the loader's own check
of that image, so a record of another image is refused), the count (u32), the word offsets (u32, ascending).

  python3 games/totk/scripts/rewritten_words.py <retail main> <main.patched.bin> <out>
"""
import hashlib
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

MAGIC = b'MNGWORD1'


def changed_words(retail_image, patched, end):
    """Offsets of the 4-byte words below end where the two images differ (both at least end long)."""
    if len(retail_image) < end or len(patched) < end:
        raise ValueError(f'an image is shorter than its read-only part ({len(retail_image):#x} / {len(patched):#x} < {end:#x})')
    words = []
    step = 1 << 20   # compare in blocks, word by word only where a block differs
    for block in range(0, end, step):
        stop = min(end, block + step)
        if retail_image[block:stop] == patched[block:stop]:
            continue
        for off in range(block, stop - 3, 4):
            if retail_image[off:off + 4] != patched[off:off + 4]:
                words.append(off)
    return words


def encode(digest_hex, words):
    if len(digest_hex) != 64:
        raise ValueError('the digest is a SHA-256 in hex')
    return MAGIC + digest_hex.encode('ascii') + struct.pack(f'<I{len(words)}I', len(words), *words)


def decode(data):
    """(digest hex, offsets) of a record; ValueError when it is not one."""
    if data[:8] != MAGIC or len(data) < 76:
        raise ValueError('not a rewritten-words record')
    count = struct.unpack_from('<I', data, 72)[0]
    if len(data) != 76 + 4 * count:
        raise ValueError('the record is cut short')
    return data[8:72].decode('ascii'), list(struct.unpack_from(f'<{count}I', data, 76))


def write(retail_main, patched_path, out, nso_class=None):
    """Writes the record for the app's main; returns how many words it lists."""
    if nso_class is None:
        from mod_exefs import Nso
        nso_class = Nso
    retail = nso_class(Path(retail_main).read_bytes(), str(retail_main))
    patched = Path(patched_path).read_bytes()
    end = retail.segments[2].address & ~3   # the data segment: cheats write there freely
    words = changed_words(bytes(retail.image()), patched, end)
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(out.name + '.tmp')
    tmp.write_bytes(encode(hashlib.sha256(patched).hexdigest(), words))
    tmp.replace(out)
    return len(words)


def main(argv):
    if len(argv) != 4:
        print(__doc__.strip().splitlines()[-1].strip(), file=sys.stderr)
        return 2
    count = write(argv[1], argv[2], argv[3])
    print(f'{argv[3]}: {count} words of main are the app\'s own')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
