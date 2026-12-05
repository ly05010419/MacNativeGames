#!/usr/bin/env python3
"""Reads out of the game's own code the two things the ABI gate will not open without: the NVN API version
this game requires, and how much room it reserves for each NVN object it hands the driver.

Static analysis only. The game is never run, nothing is written into its memory, and the cartridge is not
needed — only the decompressed main image that runtime/tools/nso.py produces from the extracted ExeFS.

    nso.py <ExeFS/main> main.bin
    abi_report.py main.bin --uses uses.tsv          # every NVN name the loader fetches, and its use sites
    abi_report.py main.bin --api                    # does the game ever read device info item 0 or 1?
    abi_report.py main.bin --rooms                  # room per NVN object, with the instruction that bounds it

How the room is established, per object instance:

  array element   the stride IS the type's size in the game's own nvn.h. Exact, not a bound.
  stack object    the enclosing function is the object's whole lifetime, so the room is the distance to the
                  nearest other stack access above it ANYWHERE in that function, capped by the callee-saved
                  area. Counting every access, not only those live at the same moment, can only under-state
                  the room. An address taken of a neighbouring local counts as occupying it.
  member object   the distance to the nearest other access to the same base register in the functions this
                  run reads. A member can also be reached from a method the run did not look at, so the
                  scope is part of the result: widen it by hand (the class's other methods, the adjacent
                  instance, the allocation) before pinning a size.

Because the game is one binary built against one nvn.h, sizeof(NVNxxx) is a single number: one sound
reading settles it, and the other sites then have exactly that much room by construction. Where a reading
is missing, the gate stays shut for that type; it never guesses from a neighbouring type.
"""
import argparse
import bisect
import json
import re
import sys
from pathlib import Path

from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM

GAME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME / 'scripts'))
sys.path.insert(0, str(GAME / 'runtime/tools'))
import nso_code                                                            # noqa: E402
import nvn_slots                                                           # noqa: E402

LOADER, TEXT_END = 0x462678, 0x601d10          # main 815a2c19: the SDK's C loader, and the end of .text
RET = 0xd65f03c0
CREATES = re.compile(r'(SetDefaults|Initialize)$')   # the only calls at which the GAME supplies the storage
md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
md.detail = True


class Image:
    def __init__(self, path):
        self.img = Path(path).read_bytes()
        self.ranges = sorted(nso_code.fde_ranges(self.img))
        self.starts = [s for s, _ in self.ranges]

    def at(self, addr, count):
        return list(md.disasm(self.img[addr:addr + count * 4], addr))

    def function(self, addr):
        """(start, end) of the containing function, from the module's own unwind information."""
        i = bisect.bisect_right(self.starts, addr) - 1
        if i < 0:
            return None, None
        start, end = self.ranges[i]
        return (start, end) if start <= addr < end else (None, None)


def writes(ins, reg):
    """Does this instruction write the register spelled `reg`? Conservative: a mnemonic that only reads."""
    if not ins.op_str or ins.mnemonic in (
            'cmp', 'cmn', 'tst', 'b', 'bl', 'blr', 'ret', 'str', 'strb', 'strh', 'stur', 'stp',
            'cbz', 'cbnz', 'tbz', 'tbnz'):
        return False
    first = ins.op_str.split(',')[0].strip()
    return first in (reg, reg.replace('x', 'w'))


def calls_through(image, site, window=36):
    """The blr addresses that call the function pointer loaded at this slot read."""
    out, slot, pointers = [], None, set()
    for ins in image.at(site, window):
        text, operands = ins.mnemonic, ins.op_str
        dst = operands.split(',')[0].strip() if operands else ''
        if ins.address == site:
            slot = dst
            continue
        deref = (text == 'ldr' and slot is not None and
                 operands.split(',', 1)[1].strip().rstrip(']') in (f'[{slot}', f'[{slot}, #0'))
        if deref:
            pointers.add(dst)
            if dst == slot:
                slot = None                       # `ldr x8, [x8]`: the slot address is gone, the pointer is in x8
            continue
        if text == 'blr' and operands.strip() in pointers:
            out.append(ins.address)
            continue
        if slot and writes(ins, slot):
            slot = None
        for reg in list(pointers):
            if writes(ins, reg):
                pointers.discard(reg)
    return out


def constant(image, call, reg, back=40):
    """The constant in `reg` at this call: an int, a set of ints (cinc / csel of two constants), or None."""
    start, _ = image.function(call)
    low = max(call - back * 4, start if start is not None else 0)
    known = {}
    for ins in image.at(low, (call - low) // 4):
        text, operands = ins.mnemonic, ins.op_str
        if not operands:
            continue
        parts = [p.strip() for p in operands.split(',')]
        dst = parts[0]
        if text in ('mov', 'movz') and len(parts) == 2 and parts[1].startswith('#'):
            known[dst] = int(parts[1][1:], 0)
        elif text == 'mov' and len(parts) == 2 and 'zr' in parts[1]:
            known[dst] = 0
        elif text in ('cinc', 'csinc') and len(parts) >= 2:
            base = known.get(parts[1])
            known[dst] = {base, base + 1} if base is not None else None
        elif text == 'csel' and len(parts) >= 3:
            a, b = known.get(parts[1]), known.get(parts[2])
            known[dst] = {a, b} if None not in (a, b) else None
        elif writes(ins, dst):
            known[dst] = None
    return known.get(reg, 'never set in window')


def api_report(image, uses):
    """Every call made through the nvnDeviceGetInteger slot, and the device-info item each one asks for.
    Items 0 and 1 are the NVN API major and minor version: a game that reads them refuses a mismatch."""
    sites = uses.get('nvnDeviceGetInteger', [])
    print(f'{"site":>10} {"call":>10}  item')
    values, unresolved, escapes = set(), [], []
    for site in sites:
        pointers = set()
        slot = None
        for ins in image.at(site, 40):
            text, operands = ins.mnemonic, ins.op_str
            dst = operands.split(',')[0].strip() if operands else ''
            if ins.address == site:
                slot = dst
                continue
            if (text == 'ldr' and slot is not None and
                    operands.split(',', 1)[1].strip().rstrip(']') in (f'[{slot}', f'[{slot}, #0')):
                pointers.add(dst)
                if dst == slot:
                    slot = None
                continue
            if text == 'blr' and operands.strip() in pointers:
                item = constant(image, ins.address, 'w1')
                if isinstance(item, int):
                    values.add(item); shown = hex(item)
                elif isinstance(item, set):
                    values |= item; shown = '{' + ', '.join(hex(v) for v in sorted(item)) + '}'
                else:
                    unresolved.append((ins.address, item)); shown = str(item)
                print(f'{site:#10x} {ins.address:#10x}  {shown}')
                continue
            if text.startswith('st') and slot and dst.lstrip('{').strip() == slot:
                escapes.append(hex(ins.address))   # a copy of the pointer my use-site scan cannot follow
            if slot and writes(ins, slot):
                slot = None
            for reg in list(pointers):
                if writes(ins, reg):
                    pointers.discard(reg)
    print(f'\n{len(sites)} slot reads, items read: {", ".join(hex(v) for v in sorted(values))}')
    print(f'unresolved items: {unresolved or "none"}')
    print(f'pointer copies to memory: {escapes or "none"}')
    print(f'item 0 (NVN API major) read: {0 in values}')
    print(f'item 1 (NVN API minor) read: {1 in values}')
    if unresolved or escapes:
        print('\nan unresolved item or an escaping pointer means this report cannot say the API is unread')
        return 1
    if 0 in values or 1 in values:
        print('\nthis game DOES read the API version: read the comparison at that call site and pin '
              "device_api in game.tsv to the value it demands")
        return 1
    print('\nthis game never reads the NVN API version, so whatever the host reports is never observed')
    return 0


def frame_of(image, start, end=None):
    """How far the prologue moves sp in total: the first push plus any later `sub sp, sp, #N`. Reading only
    the first instruction under-states a frame built in two steps and puts the locals outside it."""
    word = int.from_bytes(image.img[start:start + 4], 'little')
    if word & 0xffc00000 == 0xd1000000:                       # sub sp, sp, #N
        total = (word >> 10) & 0xfff
    elif word & 0xffc003e0 == 0xa98003e0:                     # stp xN, xM, [sp, #-imm]!
        imm = (word >> 15) & 0x7f
        total = (0x80 - imm) * 8 if imm else 0
    elif word & 0xffe00c00 == 0xf8000c00:                     # str xN, [sp, #-imm]!
        imm = (word >> 12) & 0x1ff
        total = (0x200 - imm) if imm else 0
    else:
        return None
    for ins in image.at(start + 4, 23 if end is None else min((end - start) // 4 - 1, 23)):
        parts = [q.strip() for q in ins.op_str.split(',')]
        if ins.mnemonic == 'sub' and len(parts) == 3 and parts[:2] == ['sp', 'sp'] and parts[2].startswith('#'):
            total += int(parts[2][1:], 0)
        elif ins.mnemonic in ('bl', 'blr', 'ret'):
            break
    return total


def fp_delta(image, start, end):
    """x29 - sp, including a second `sub sp` the prologue makes after setting up the frame pointer."""
    delta = None
    for ins in image.at(start, min((end - start) // 4, 24)):
        parts = [p.strip() for p in ins.op_str.split(',')]
        if ins.mnemonic == 'add' and len(parts) == 3 and parts[0] == 'x29' and parts[1] == 'sp':
            delta = int(parts[2][1:], 0)
        elif delta is not None and ins.mnemonic == 'sub' and len(parts) == 3 and parts[:2] == ['sp', 'sp']:
            delta += int(parts[2][1:], 0)
    return delta


def origin(image, call, reg='x0', depth=0):
    """One step back: where the object pointer at this call came from. Never crosses the function start."""
    if depth > 4:
        return ('opaque', reg, None), None
    start, _ = image.function(call)
    low = start if start is not None else max(call - 4096, 0)
    for ins in reversed(image.at(low, (call - low) // 4)):
        if not writes(ins, reg):
            continue
        text, operands = ins.mnemonic, ins.op_str
        parts = [p.strip() for p in operands.split(',')]
        if text == 'add' and len(parts) == 4 and parts[3].startswith(('lsl', 'sxtw', 'uxtw')):
            shift = int(parts[3].split('#')[1], 0) if '#' in parts[3] else 0
            return ('array', f'{parts[1]} + {parts[2]} * {1 << shift}', 1 << shift), ins.address
        if text == 'add' and len(parts) == 3 and parts[2].startswith('#'):
            k = int(parts[2][1:], 0)
            kind = 'stack' if parts[1] == 'sp' else 'fp' if parts[1] == 'x29' else 'member'
            return (kind, parts[1], k), ins.address
        if text == 'sub' and len(parts) == 3 and parts[1] == 'x29' and parts[2].startswith('#'):
            return ('fp-', 'x29', int(parts[2][1:], 0)), ins.address
        if text == 'mov' and len(parts) == 2 and parts[1] == 'sp':
            return ('stack', 'sp', 0), ins.address
        if text == 'mov' and len(parts) == 2 and re.fullmatch(r'x\d+', parts[1]):
            return origin(image, ins.address, parts[1], depth + 1)
        if text in ('ldr', 'ldur'):
            return ('load', operands, None), ins.address
        if text == 'bl':
            return ('retval', operands, None), ins.address
        return ('other', f'{text} {operands}', None), ins.address
    return ('param', reg, None), None              # never written here: the caller supplies the object


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('main', help='the decompressed main image (runtime/tools/nso.py)')
    parser.add_argument('--api', action='store_true', help='does the game ever read the NVN API version?')
    parser.add_argument('--rooms', action='store_true', help='room per NVN object, with the bounding access')
    parser.add_argument('--uses', metavar='TSV', help='write the NVN name and use-site table here')
    args = parser.parse_args()
    image = Image(args.main)
    slots, loader_end = nvn_slots.walk(image.img, LOADER, TEXT_END)
    uses = nvn_slots.use_sites(image.img, slots, LOADER, loader_end, TEXT_END)
    print(f'{len(slots)} NVN names fetched by the loader at {LOADER:#x}, '
          f'{sum(1 for n in slots if uses[n])} with use sites')
    if args.uses:
        Path(args.uses).write_text('name\tslot\tuses\n' + ''.join(
            '%s\t%x\t%s\n' % (n, slots[n][1], ' '.join('%x' % u for u in uses[n]) or '-') for n in slots))
        print(f'written {args.uses}')
    status = 0
    if args.api:
        status |= api_report(image, uses)
    if args.rooms:
        import abi_rooms
        status |= abi_rooms.rooms_report(image, uses,
                                         json.loads((GAME / 'assets/nvn-abi.json').read_text()))
    return status


if __name__ == '__main__':
    sys.exit(main())
