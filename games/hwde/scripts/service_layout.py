#!/usr/bin/env python3
"""Re-reads the three service structure layouts S2a looked at, out of the game's own code.

Not a general analyser: three specific readings, each the one docs/reference/service-surface.md cites, so
its claims can be checked rather than believed. The game is never run.

    nso.py <ExeFS/main> main.bin && service_layout.py main.bin

Each reading returns one of three verdicts and **fails closed**: missing evidence is "inconclusive", never
agreement. An earlier version returned True when it found no call sites at all, and that is the failure
mode this file is now built against — every required piece of evidence is named, and absence of any one of
them is reported, not shrugged off.

  matches       every required observation was found and matches the host. NOT a confirmation: no
                reading here ties an access to the structure's lifetime, and the compiler reuses stack
                slots, so an access at the host's offset and width can belong to another tenant. There is
                no 'agrees' verdict any more, for that reason
  inconclusive  a piece is missing, so nothing is claimed either way
  no_host_storage
                the question does not arise any more: the host keeps NOTHING inside this structure, so no
                size of it has to be available. The reading of the game is still reported in full and still
                establishes nothing about the size -- what changed is the host, and the verdict is only
                reached when buffer_access() finds the host still carrying the pointer and nothing else
  contradicts   reserved for evidence that does not depend on lifetime. Only one check reaches it: the
                host strides ents[n++] when max > 1, which is about the call's own argument. A distance
                to a neighbour cannot reach it — see read_directory

EXPECTED below is what the document says today. The exit code is non-zero when any reading disagrees with
that, so a row cannot quietly become stronger or weaker than what is written down.
"""
import bisect
import re
import sys
from pathlib import Path

from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM

GAME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME / 'runtime/tools'))
import nso_code                                                        # noqa: E402

TEXT_END = 0x601d10
READ_DIRECTORY = '_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl'
VIBRATION = ('_ZN2nn3hid25GetVibrationDeviceHandlesEPNS0_21VibrationDeviceHandleEiRKjNS_4util10BitFlagSet'
             'ILi32ENS0_12NpadStyleTagEEE')
SET_BUFFER = '_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm'
md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
md.detail = True


class Image:
    def __init__(self, path):
        self.img = Path(path).read_bytes()
        self.ranges = sorted(nso_code.fde_ranges(self.img))
        self.starts = [s for s, _ in self.ranges]
        self.plt = self._plt()

    def _plt(self):
        """{imported symbol: its PLT stub}, the way runtime/tools/sdis.py finds them: each stub is
        `adrp x16 / ldr x17 / add / br x17`, and the GOT slot it loads carries a JUMP_SLOT relocation
        naming the import."""
        import struct
        mod0 = struct.unpack_from('<I', self.img, 4)[0]
        dyn = mod0 + struct.unpack_from('<i', self.img, mod0 + 4)[0]
        tags, offset = {}, dyn
        while True:
            tag, value = struct.unpack_from('<qQ', self.img, offset)
            offset += 16
            if tag == 0:
                break
            tags.setdefault(tag, value)
        sym, strtab = tags[6], tags[5]

        def name_of(index):
            start = strtab + struct.unpack_from('<I', self.img, sym + index * 24)[0]
            return self.img[start:self.img.index(b'\0', start)].decode('latin1')

        got = {}
        for i in range(0, tags.get(2, 0), 24):                    # DT_PLTRELSZ over DT_JMPREL
            slot, info, _addend = struct.unpack_from('<QQq', self.img, tags[23] + i)
            got[slot] = name_of(info >> 32)
        out = {}
        for addr in range(0, TEXT_END - 16, 4):
            word = struct.unpack_from('<I', self.img, addr)[0]
            if word & 0x9f00001f != 0x90000010:                   # adrp x16, #page
                continue
            four = list(md.disasm(self.img[addr:addr + 16], addr))
            if len(four) != 4 or four[1].mnemonic != 'ldr' or four[3].mnemonic != 'br':
                continue
            page = ((word >> 29) & 3) | (((word >> 5) & 0x7ffff) << 2)
            if page & (1 << 20):
                page -= 1 << 21
            text = four[1].op_str
            inner = int(text.split('#')[-1].rstrip(']'), 0) if '#' in text else 0
            slot = (addr & ~0xfff) + (page << 12) + inner
            if slot in got:
                out[got[slot]] = addr
        return out

    def disasm(self, start, count):
        return list(md.disasm(self.img[start:start + count * 4], start))

    def function(self, addr):
        i = bisect.bisect_right(self.starts, addr) - 1
        if i < 0:
            return None, None
        s, e = self.ranges[i]
        return (s, e) if s <= addr < e else (None, None)


def callers(image, target, tail=True):
    """Every `bl` whose destination is this address, and by default every `b` as well.

    A tail call is a plain `b` to the import's stub, with the arguments already in place: looking only for
    `bl` reported nn::account::OpenPreselectedUser as never called, when main reaches it exactly that way
    (`b 0x601090` at 0x3cebc4, with the handle in x0 from `add x0, x19, #0x50` two instructions earlier).
    """
    import struct
    out = []
    words = struct.unpack_from('<%dI' % (TEXT_END // 4), image.img, 0)
    for i, w in enumerate(words):
        kind = w & 0xfc000000
        if kind != 0x94000000 and not (tail and kind == 0x14000000):
            continue
        imm = w & 0x3ffffff
        if imm & (1 << 25):
            imm -= 1 << 26
        if i * 4 + imm * 4 == target:
            out.append(i * 4)
    return out


def body_of(image, addr):
    """(start, end, frame) of the locals body of the containing function.

    A two-step prologue (`str x28, [sp, #-0x60]!` then `sub sp, sp, #0x630`) saves the callee-saved
    registers at the OLD sp, and the epilogue restores them there after `add sp, sp, #0x630`. Both look
    like locals of the frame and are not; reading an offset from either is how a slot at sp+0x10 came out
    as the neighbour of a structure at sp+0x10.
    """
    start, end = image.function(addr)
    if start is None:
        return None, None, None
    low = high = frame = None
    for ins in md.disasm(image.img[start:end], start):
        parts = [p.strip() for p in ins.op_str.split(',')]
        if len(parts) == 3 and parts[:2] == ['sp', 'sp'] and parts[2].startswith('#'):
            if ins.mnemonic == 'sub' and low is None:
                low, frame = ins.address + 4, int(parts[2][1:], 0)
            elif ins.mnemonic == 'add' and low is not None and int(parts[2][1:], 0) == frame:
                high = ins.address
                break
    if low is None:
        # A one-step frame: `stp x29, x30, [sp, #-0x30]!` and nothing else moves sp, so the whole
        # function is the body and the frame is that push. Requiring a `sub sp` reported such a function
        # as "frame not recognised" and lost the reading entirely.
        first = md.disasm(image.img[start:start + 4], start)
        for ins in first:
            parts = [p.strip() for p in ins.op_str.split(',')]
            if ins.mnemonic in ('stp', 'str') and parts and '[sp, #-' in ins.op_str:
                frame = int(ins.op_str.split('#-')[1].split(']')[0], 0)
                low, high = start + 4, end
    return low, (high or end), frame


def argument(image, call, reg, back=48):
    """What set an argument at this call: ('offset', base, imm), ('immediate', None, imm), or ('other', …).

    A `mov x0, x21` is followed back to whatever set x21, because the address of a member is usually
    computed once into a register and moved into place at the call. Not following that hop reported the
    audio buffers as "not an offset from a register" when they are members at a fixed offset.
    The register the answer came through is returned as well, which is what the stride reading needs.
    """
    start, _ = image.function(call)
    low = max(call - back * 4, start or 0)
    state = {}
    for ins in md.disasm(image.img[low:call], low):
        parts = [p.strip() for p in ins.op_str.split(',')]
        if not parts:
            continue
        dst = parts[0]
        if ins.mnemonic == 'add' and len(parts) == 3 and parts[2].startswith('#'):
            state[dst] = ('offset', parts[1], int(parts[2][1:], 0), dst)
        elif ins.mnemonic == 'sub' and len(parts) == 3 and parts[2].startswith('#'):
            # `sub x0, x29, #8`: a local addressed from the frame pointer, which is where a structure
            # near the top of the frame usually lives. Modelling only `add` reported three call sites as
            # "not an offset from a register" and lost them.
            state[dst] = ('offset', parts[1], -int(parts[2][1:], 0), dst)
        elif (ins.mnemonic == 'add' and len(parts) == 3 and parts[2] in state
                and state[parts[2]][0] == 'immediate'):
            # `mov w8, #0x26c8 ; add x0, x0, x8`: the offset arrives in a register, not as an immediate
            state[dst] = ('offset', parts[1], state[parts[2]][2], dst)
        elif ins.mnemonic in ('mov', 'movz') and len(parts) == 2 and parts[1].startswith('#'):
            state[dst] = ('immediate', None, int(parts[1][1:], 0), dst)
        elif ins.mnemonic == 'mov' and len(parts) == 2 and parts[1] == 'sp':
            state[dst] = ('offset', 'sp', 0, dst)
        elif ins.mnemonic == 'mov' and len(parts) == 2 and parts[1] in state:
            via = state[parts[1]]
            state[dst] = (via[0], via[1], via[2], parts[1])      # keep the register it came through
        elif dst in state:
            del state[dst]
    return state.get(reg)


# The fields the game must be seen reading, at the host's offsets and with the host's widths. A test
# patches this to check that a wrong width is reported rather than accepted.
DIRENT_FIELDS = ((0x304, ('ldrb', 'ldrsb'), 'type, one byte'),
                 (0x308, ('ldr',), 'size, eight bytes'))

EXPECTED = {
    # The document's two measured rows. Both rest on the game's own accesses, not on a distance.
    'DirectoryEntry': 'matches',
    # The strongest of the three, and still only a match: the stride is the game's own indexing of the
    # array it passed, found after the call, but nothing proves the member was not reassigned in between.
    'VibrationDeviceHandle': 'matches',
    # The size is STILL not established -- three members 0x28 apart do not establish one, there could be
    # padding or other fields between them, exactly as with the two NVN pools -- and it is no longer needed:
    # the host writes and reads nothing inside this structure. See audio_out_buffers and buffer_access.
    'AudioOutBuffer': 'no_host_storage',
}


def read_directory(image):
    """nn::fs::DirectoryEntry. Required, per call site: the entry is a stack slot; max is a known
    immediate equal to 1 (so the host's ents[n++] never strides); the game reads `type` with a BYTE load
    at entry+0x304 and `size` with a 64-bit load at entry+0x308, the host's offsets and widths; and no
    other local of the frame lies below entry+0x310, which is what the host memsets.

    What this establishes is two matched fields and a distance, and NEITHER CONFIRMS NOR REFUTES the
    host's memset. The distance is not a bound in either direction, for the three reasons
    service_fields.py spells out: the two known field offsets are excluded from the neighbour search,
    which presupposes the host's layout; only this frame's accesses are read; and the scan has no notion
    of lifetime, so the "next local" can be a slot that is already dead when the entry exists — in which
    case the real space is larger — just as a dead earlier tenant can masquerade as a neighbour. So a
    distance under the memset is reported and stays inconclusive, and the two field reads are matches,
    not confirmations: they fall after the call, which is necessary, but nothing ties them to the entry's
    lifetime. The one check that does refute is max > 1, because that is the call's own argument and the
    host would stride ents[n++] by its own sizeof. It is not a proof of sizeof either: a frame can
    simply have nothing else there.
    """
    print('nn::fs::DirectoryEntry — the host memsets 0x310 and indexes ents[n++]')
    sites = callers(image, image.plt[READ_DIRECTORY])
    if not sites:
        print('  no call site found: nothing is established')
        return 'inconclusive'
    verdict = 'matches'
    for call in sites:
        entry, count = argument(image, call, 'x1'), argument(image, call, 'w3')
        low, high, frame = body_of(image, call)
        if not entry or entry[0] != 'offset' or entry[1] != 'sp' or not low:
            print(f'  {call:#x}: the entry is not a stack slot ({entry}) — read by hand')
            verdict = 'inconclusive'
            continue
        if not count or count[0] != 'immediate':
            print(f'  {call:#x}: max is not a known immediate ({count}) — the host may stride here')
            verdict = 'inconclusive'
            continue
        slot = entry[2]
        fields, neighbour = {}, None
        for ins in md.disasm(image.img[low:high], low):
            parts = [q.strip() for q in ins.op_str.split(',')]
            if not any(q.startswith('[sp') for q in parts):
                continue
            off = 0
            for q in parts:
                if q.startswith('#'):
                    try:
                        off = int(q.rstrip(']')[1:], 0)
                    except ValueError:
                        off = None
            if off is None or off <= slot:
                continue
            if off - slot in {f[0] for f in DIRENT_FIELDS}:
                fields.setdefault(off - slot, (ins.mnemonic, ins.address, ins.op_str))
            elif neighbour is None or off < neighbour[0]:
                neighbour = (off, ins.address, f'{ins.mnemonic} {ins.op_str}')
        room = (neighbour[0] if neighbour else frame) - slot
        print(f'  {call:#x}: entry at sp+{slot:#x}, max = {count[2]}, nearest other access +{room:#x}'
              + (f' (next local sp+{neighbour[0]:#x})' if neighbour else ' (to the top of the frame)')
              + ' — an observation over this frame, not a bound: it neither licenses the 0x310 the host '
                'memsets nor refutes it')
        for off, widths, what in DIRENT_FIELDS:
            found = fields.get(off)
            if not found:
                print(f'      +{off:#x} {what:<20} NOT READ here')
                verdict = 'inconclusive'
            elif found[0] not in widths:
                # not 'contradicts': a narrower access is the host's field at another granularity, and a
                # wider or misaligned one can belong to another tenant of the slot. The required
                # evidence is simply absent.
                print(f'      +{off:#x} {what:<20} read as {found[0]}, not {" / ".join(widths)} — the '
                      'width the host needs is not the one the game uses here, so nothing is matched')
                verdict = 'inconclusive'
            elif off == 0x308 and not found[2].startswith('x'):
                print(f'      +{off:#x} {what:<20} read as a 32-bit {found[2]}, not the host\'s 64 bits')
                verdict = 'inconclusive'
            else:
                side = 'after' if found[1] > call else 'before'
                print(f'      +{off:#x} {what:<20} {found[0]} {found[2]}  at {found[1]:#x} '
                      f'({side} the call) — matched, not confirmed: no liveness')
        if count[2] != 1:
            print(f'      max is {count[2]}, not 1: the host would stride ents[n++] here')
            verdict = 'contradicts'
        if room < 0x310:
            print(f'      the nearest other access is +{room:#x}, under the 0x310 the host memsets — and '
                  'that does NOT refute it: without liveness the access can be a dead tenant of the '
                  'slot, which would mean more space, not less')
            verdict = 'inconclusive' if verdict != 'contradicts' else verdict
    return verdict


def vibration_handles(image):
    """nn::hid::VibrationDeviceHandle. Required: at least one call site; a known count at each; and the
    game's own walk of the array it passed, with stride 4, at at least one of them. A site where no walk
    is found establishes nothing and is reported as such; a stride that is not 4 contradicts the host.
    """
    print('\nnn::hid::VibrationDeviceHandle — the host writes h[i], strided by 4')
    sites = callers(image, image.plt[VIBRATION])
    if not sites:
        print('  no call site found: nothing is established')
        return 'inconclusive'
    verdict, walks, bases = 'matches', [], {}
    for call in sites:
        array, count = argument(image, call, 'x0'), argument(image, call, 'w1')
        if not array or array[0] != 'offset':
            print(f'  {call:#x}: the array is not an offset from a register ({array})')
            verdict = 'inconclusive'
            continue
        if not count or count[0] != 'immediate':
            print(f'  {call:#x}: the count is not a known immediate ({count})')
            verdict = 'inconclusive'
            continue
        bases.setdefault(array[1], set()).add(array[2])
        pointer, stride = array[3], None
        for ins in image.disasm(call + 4, 32):
            parts = [q.strip() for q in ins.op_str.split(',')]
            if ins.mnemonic == 'add' and len(parts) == 3 and parts[2].startswith('#'):
                if parts[0] == parts[1] == pointer:
                    stride = (int(parts[2][1:], 0), ins.address)
                    break
                if parts[1] == array[1] and int(parts[2][1:], 0) == array[2]:
                    pointer = parts[0]
        print(f'  {call:#x}: array at {array[1]}+{array[2]:#x}, count = {count[2]}'
              + (f', walked with stride {stride[0]:#x} at {stride[1]:#x}' if stride
                 else ', no walk found after the call'))
        if stride:
            walks.append(stride[0])
            if stride[0] != 4:
                verdict = 'contradicts'
    for base, offsets in bases.items():
        if len(offsets) > 1:
            pair = sorted(offsets)
            print(f'  two arrays off {base} at {", ".join(hex(o) for o in pair)}: '
                  f'{pair[1] - pair[0]:#x} apart for 2 handles each')
    if not walks:
        print('  no walk found at any call site: the stride is not established')
        return 'inconclusive'
    return verdict


def audio_out_buffers(image, source=None):
    """nn::audio::AudioOutBuffer. Reports the spacing of the buffers the game keeps, and says what it does
    NOT establish: a uniform gap of 0x28 is consistent with a 0x28 buffer, with a smaller one followed by
    other fields, and with padding. Nothing read here shows that any byte past the buffer's start belongs to
    it rather than to something beside it — the same gap in the evidence that keeps the two NVN pools pending.

    The size is therefore still not established, and is no longer needed: the host writes and reads nothing
    inside this structure. The verdict is no_host_storage only while service_surface.buffer_access() comes
    back empty — that scan lives beside the rest of the host-source reading, so it runs with no capstone and
    no game — and an access put back here turns this row back into inconclusive and the exit code non-zero.
    """
    print('\nnn::audio::AudioOutBuffer — the host keeps nothing inside it')
    sites = callers(image, image.plt[SET_BUFFER])
    if not sites:
        print('  no call site found: nothing is established')
        return 'inconclusive'
    bases = {}
    for call in sites:
        buffer = argument(image, call, 'x0')
        if not buffer or buffer[0] != 'offset':
            print(f'  {call:#x}: the buffer is not an offset from a register ({buffer})')
            continue
        bases.setdefault(buffer[1], []).append((buffer[2], call))
    for base, items in sorted(bases.items()):
        items.sort()
        offsets = [o for o, _ in items]
        print(f'  {len(items)} buffers off {base}: ' + ', '.join(f'{o:#x} ({c:#x})' for o, c in items))
        gaps = {b - a for a, b in zip(offsets, offsets[1:])}
        if len(gaps) == 1:
            print(f'      spaced {gaps.pop():#x} apart — consistent with that size, and equally with a '
                  f'smaller buffer followed by other fields, or with padding')
    print('      so the size is NOT established, and nothing the host does needs it')
    import service_surface
    hits = service_surface.buffer_access(source)
    for where, what in hits:
        print(f'  REACHES INTO THE BUFFER {where} — {what}')
    if hits:
        print(f'      {len(hits)} access(es) found: the host stores or reads something inside the game\'s buffer again')
        return 'inconclusive'
    print('      the host carries the pointer and nothing else: the four hooks named by their mangled symbol,')
    print('      and ab_set / ab_get / ab_probe / au_append, which hold it as a key and never dereference it')
    return 'no_host_storage'


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    image = Image(sys.argv[1])
    got = {'DirectoryEntry': read_directory(image),
           'VibrationDeviceHandle': vibration_handles(image),
           'AudioOutBuffer': audio_out_buffers(image)}
    print()
    bad = 0
    for name, verdict in got.items():
        want = EXPECTED[name]
        mark = 'as the document says' if verdict == want else f'DOCUMENT SAYS {want}, THIS READING SAYS'
        print(f'  {name:<24} {verdict:<13} {mark}')
        bad += verdict != want
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
