#!/usr/bin/env python3
"""The NVN surface of a main that reaches the driver by name: which entry points it fetches, and where it
calls each of them. abi_report.py imports this; on its own it writes the table.

This game's main imports exactly one NVN symbol, nvnBootstrapLoader. It calls it once to get the name
resolver and then hands that resolver to the SDK's loader, which fills one pointer slot per name. So the
set of names the loader walks is the complete set of NVN functions the game can ever reach, and a read of
a slot is the only way to call one. runtime/tools/nvn_slots_got.py is the donor's version of this walk; it
reports the first use site per name, and sizing an object needs them all.

Usage: nvn_slots.py <main raw image> <loader addr> <text end> [<out tsv>]
"""
import struct
import sys


def relocations(img):
    """{slot address: value} for the module's R_AARCH64_RELATIVE relocations. A GOT entry holds no value
    in the image itself; its target is only in the relocation."""
    mod0 = struct.unpack_from('<I', img, 4)[0]
    dyn = mod0 + struct.unpack_from('<i', img, mod0 + 4)[0]
    tags = {}
    for i in range(512):
        tag, value = struct.unpack_from('<qQ', img, dyn + i * 16)
        if tag == 0:
            break
        tags.setdefault(tag, value)
    out = {}
    for k in range(tags.get(8, 0) // 24):                      # DT_RELA / DT_RELASZ
        off, info, addend = struct.unpack_from('<QQq', img, tags[7] + k * 24)
        if info & 0xffffffff == 1027:
            out[off] = addend
    return out


def adrp(word, pc):
    imm = ((word >> 29) & 3) | (((word >> 5) & 0x7ffff) << 2)
    if imm & (1 << 20):
        imm -= 1 << 21
    return (pc & ~0xfff) + (imm << 12)


def _writes(word, reg):
    """The same conservative register-write test the donor's nvn_slots.py uses."""
    op0 = (word >> 25) & 0xf
    if word & 0xfc000000 == 0x94000000 or word & 0xfffffc1f == 0xd63f0000:
        return reg <= 18                                       # a call clobbers the argument registers
    if op0 in (0b1000, 0b1001, 0b0101, 0b1101):
        return (word & 31) == reg
    if op0 & 0b0101 == 0b0100:
        load = (word >> 22) & 1
        if (word >> 27) & 7 == 0b101:
            wb = (word >> 23) & 3 in (1, 3)
            return (load and ((word & 31) == reg or ((word >> 10) & 31) == reg)) or \
                   (wb and ((word >> 5) & 31) == reg)
        if (word >> 27) & 7 == 0b111 and (word >> 24) & 3 == 0:
            wb = (word >> 21) & 1 == 0 and (word >> 10) & 3 in (1, 3)
            return (load and (word & 31) == reg) or (wb and ((word >> 5) & 31) == reg)
        if (word >> 27) & 7 == 0b111:
            return bool(load) and (word & 31) == reg
        if (word >> 27) & 7 == 0b011:
            return (word & 31) == reg
    return False


def walk(img, loader, text_end):
    """({name: slot address}, loader end): the loader's `name -> GOT entry -> slot` sequence."""
    words = struct.unpack_from('<%dI' % (text_end // 4), img, 0)
    rel = relocations(img)
    cstr = lambda a: img[a:img.index(b'\0', a)].decode()
    i, reg, got_of, name, fetched, slots = loader // 4, {}, {}, None, None, {}
    while words[i] != 0xd65f03c0:
        word, pc = words[i], i * 4
        if word & 0x9f000000 == 0x90000000:
            reg[word & 31] = adrp(word, pc); got_of.pop(word & 31, None)
        elif word & 0xffc00000 == 0x91000000 and (word & 31) == 1:
            name = cstr(reg[(word >> 5) & 31] + ((word >> 10) & 0xfff))
        elif word & 0xfffffc1f == 0xd63f0000:
            fetched = name                                     # the name in x1 is consumed by this call
        elif word & 0xffc00000 == 0xf9400000:
            rn, rt = (word >> 5) & 31, word & 31
            if rn in reg:
                got_of[rt] = reg[rn] + ((word >> 10) & 0xfff) * 8
        elif word & 0xffc00000 == 0xf9000000 and (word & 31) == 0:
            rn = (word >> 5) & 31
            if rn in got_of and fetched:
                entry = got_of[rn]
                if entry not in rel:
                    sys.exit(f'GOT entry {entry:#x} has no RELATIVE relocation')
                slots[fetched] = (entry, rel[entry] + ((word >> 10) & 0xfff) * 8)
                fetched = None
        i += 1
    return slots, i * 4


def use_sites(img, slots, loader, loader_end, text_end):
    """{name: [address]} for every read of a slot outside the loader: the game's call sites."""
    words = struct.unpack_from('<%dI' % (text_end // 4), img, 0)
    by_addr = {}
    for name, (entry, slot) in slots.items():
        by_addr[entry] = name
        by_addr.setdefault(slot, name)
    offsets = {a & 0xfff for a in by_addr}
    uses = {name: [] for name in slots}
    for i in range(len(words)):
        if loader // 4 <= i < loader_end // 4:
            continue
        word = words[i]
        if word & 0xffc00000 != 0xf9400000:
            continue
        off, rn = ((word >> 10) & 0xfff) * 8, (word >> 5) & 31
        if off & 0xfff not in offsets or rn == 31:
            continue
        for j in range(i - 1, max(i - 4000, -1), -1):
            prev = words[j]
            if prev == 0xd65f03c0:
                break
            if _writes(prev, rn):
                if prev & 0x9f000000 == 0x90000000 and (prev & 31) == rn:
                    name = by_addr.get(adrp(prev, j * 4) + off)
                    if name:
                        uses[name].append(i * 4)
                break
    return uses


def main():
    img = open(sys.argv[1], 'rb').read()
    loader, text_end = int(sys.argv[2], 0), int(sys.argv[3], 0)
    slots, loader_end = walk(img, loader, text_end)
    uses = use_sites(img, slots, loader, loader_end, text_end)
    rows = ['name\tslot\tuses'] + [
        '%s\t%x\t%s' % (n, slots[n][1], ' '.join('%x' % u for u in uses[n]) or '-') for n in slots]
    text = '\n'.join(rows) + '\n'
    if len(sys.argv) > 4:
        open(sys.argv[4], 'w').write(text)
    else:
        print(text, end='')
    print(f'loader {loader:#x}..{loader_end:#x}: {len(slots)} names, '
          f'{sum(1 for n in slots if uses[n])} used, {sum(len(u) for u in uses.values())} sites',
          file=sys.stderr)


if __name__ == '__main__':
    main()
