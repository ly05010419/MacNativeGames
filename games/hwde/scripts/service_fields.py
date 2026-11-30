#!/usr/bin/env python3
"""The remaining service structures, read out of the game's own code one table row at a time.

Companion to service_layout.py, which holds the three readings that needed bespoke handling. This one is
table driven: STRUCTS says, per structure, which entry points hand it over, which argument it is, how many
bytes the host writes into it, and where the host puts each field. For each the reader prints TWO FINDINGS
and never merges them, because merging them is how a distance became a `sizeof` twice in this story:

  room    the nearest other access above the structure, in the code that was read. NOT A BOUND IN
          EITHER DIRECTION, so it can neither license a write nor refute one. Three assumptions go into
          it; the first two can only make it larger, the third can make it either larger or SMALLER:

            * every access that lands inside one of the host's own field extents is counted as the
              structure's own. If the game's layout were not the host's, one of those could be a
              neighbour's field instead, and the real room would be smaller.
            * only the functions read are read. For a member the scope is ONE FUNCTION, and another
              member function of the same class can use the bytes just above it; for a local the frame is
              the scope, unless the address escapes the frame.
            * the scan has NO NOTION OF LIFETIME. The compiler reuses stack slots, so an access before or
              after the structure is live counts the same as one beside it. At the NpadState frame the
              bytes at slot+4 are written by an earlier tenant of the same region (`strh w8, [sp, #0x14]`
              with `add x1, sp, #0x10` right after it, 0x3cd020 / 0x3cd030, both before any
              GetNpadState call), which is why a room measured over a whole frame cannot be read as
              "what is live beside the object".

          The third limit is what breaks the bound in both directions, and it is the reason this finding
          has no positive verdict and no negative one either:

            * a room AT OR ABOVE what the host writes establishes nothing, because the bytes counted as
              the structure's own (limit 1) could be a neighbour's, and a function not read (limit 2)
              could use the space.
            * a room BELOW what the host writes refutes nothing either, because the access taken as the
              neighbour may be a DEAD earlier or later tenant of the same slot (limit 3), in which case
              the real space is larger, not smaller.

          So the verdicts are 'no liveness' (a number was found and nothing follows from it),
          'inconclusive' (no number at all) and 'not applicable' (the host only reads the structure).
          'contradicts' stays in the code and is UNREACHABLE on purpose: refuting needs the neighbour
          shown to be live while the structure is, which nothing here does. LIVENESS is the evidence
          this whole finding is missing, and it is pending, not assumed.
          'direction' says which side of THIS call the game's own accesses have to be on: 'out' when the
          host fills the structure at this call, 'in' when it only reads it here.
  fields  whether the game itself touches the host's field offsets. This is the correctness question:
          the host's bytes have to mean to the game what they mean to the host. A verdict here covers
          ONLY THE FIELDS ACTUALLY SEEN, never the structure: a matched year says nothing about
          CalendarTime's month, and one of Uid's two words says nothing about the other. So the verdict
          carries the count ('matches 1/6') and every row names which fields matched, which were seen
          only at another granularity, and which were never touched.

          A MATCH IS NOT A CONFIRMATION. The same limit 3 applies: an access at the host's offset and
          exact width can belong to the previous tenant of that slot, so matching offset and width is a
          coincidence detected, not a field tied to the structure. Confirming one needs the access linked
          to the structure's lifetime, which is pending for every row here. What the tool does report,
          because it is cheap and sound, is the SIDE OF THE CALL each access falls on: for a structure
          the host writes, an access before the call cannot be reading the host's bytes, and for one the
          host only reads, an access after the call cannot be what it read.

          A DIFFERENT WIDTH IS NOT A DISAGREEMENT, and this finding CANNOT REFUTE a layout — nor, by
          the paragraph above, confirm one. The game reads the button mask both as a full
          `ldr x8, [sp, #0x18]` (0x3cd85c) and as its low 32 bits with `ldr w8` at five other sites,
          takes the two sticks with one
          one `ldp`, reads the player count one byte wide where the host has four (`ldurb`, 0x3cdc58),
          and stores two bytes at the NpadState slot + 4 — inside the host's eight-byte sampling number
          (`strh w8, [sp, #0x14]`, 0x3cd020). Every one of those is the host's layout at another
          granularity, or another tenant of the slot, and an access that begins inside a wider field is
          indistinguishable from one that begins at a narrower field of the game's own. So `fields` is
          only ever 'matches n/m' (n of the host's m fields seen at their exact offset and width),
          'overlaps 0/m' (accesses overlapping the host's fields at another granularity only) or
          'inconclusive' (the game touches none of them). A real refutation would need the host's layout
          declared in full, an exact access where it says there is no field, AND that access tied to the
          structure's lifetime — none of which these partial tables are. Neither finding here refutes
          anything: the room lost that power to limit 3, and the fields never had it.

Either can come out established while the other does not, and a row says which. Missing evidence is
reported as missing: nothing here returns agreement by default.

    nso.py <ExeFS/main> main.bin && service_fields.py main.bin [name ...]
"""
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME / 'scripts'))
from service_layout import Image, argument, body_of, callers, md        # noqa: E402

NPAD = tuple(f'_ZN2nn3hid12GetNpadStateEPNS0_{n}ERKj' for n in
             ('16NpadFullKeyState', '16NpadJoyDualState', '16NpadJoyLeftState',
              '17NpadHandheldState', '17NpadJoyRightState'))
# A field is (offset, size, mnemonics, name). The SIZE matters as much as the mnemonic: a read at
# field+4 of an eight-byte field is inside the structure, and counting it as the neighbour above made a
# 0x28 structure look as if the game had reserved four bytes for it.
# ldp / stp move two registers at once, which is how this game reads the stick pairs; leaving them out of
# the accepted mnemonics reported the game's own reads as disagreeing with the host.
# The ldur / stur forms (an unscaled signed offset) are the ones the compiler uses for a local addressed
# from the frame pointer, which is where several of these structures live: leaving them out reported the
# game's own `ldursh w8, [x29, #-8]` read of the year as not matching the host's two-byte field.
WORD = ('ldr', 'str', 'ldp', 'stp', 'ldur', 'stur')          # 8 bytes, or 4 when the register is a w
LONG = ('ldr', 'str', 'ldrsw', 'ldp', 'stp', 'ldur', 'stur', 'ldursw')   # 4
SHORT = ('ldrh', 'strh', 'ldrsh', 'ldurh', 'sturh', 'ldursh')            # 2
BYTE = ('ldrb', 'strb', 'ldrsb', 'ldurb', 'sturb', 'ldursb')             # 1

WIDTH = {'ldrb': 1, 'strb': 1, 'ldrsb': 1, 'ldurb': 1, 'sturb': 1, 'ldursb': 1,
         'ldrh': 2, 'strh': 2, 'ldrsh': 2, 'ldurh': 2, 'sturh': 2, 'ldursh': 2,
         'ldrsw': 4, 'ldursw': 4,
         'ldr': None, 'str': None, 'ldp': None, 'stp': None, 'ldur': None, 'stur': None}


def width_of(mnemonic, operands):
    """How many bytes an access moves. For ldr / str / ldp / stp it is the register letter that says."""
    fixed = WIDTH.get(mnemonic)
    if fixed:
        return fixed
    first = operands.split(',')[0].strip()
    return 8 if first.startswith('x') else 4 if first.startswith('w') else None


def print_to(lines, text):
    lines.append(text)


STRUCTS = (
    {'name': 'NpadState', 'direction': 'out', 'symbols': NPAD, 'arg': 'x0', 'host_writes': 0x28,
     'note': 'the host fills all of it in fill() (hle_hid.c:242); the game reads it right after',
     'fields': ((0x00, 8, WORD, 'sampling number, 8'), (0x08, 8, WORD, 'buttons, 8'),
                (0x10, 4, LONG, 'left stick x, 4'), (0x14, 4, LONG, 'left stick y, 4'),
                (0x18, 4, LONG, 'right stick x, 4'), (0x1c, 4, LONG, 'right stick y, 4'),
                (0x20, 4, LONG, 'attributes, 4'))},
    {'name': 'CalendarTime', 'direction': 'out', 'symbols': ('_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_'
                                         '22CalendarAdditionalInfoERKNS0_9PosixTimeE',), 'arg': 'x0',
     'host_writes': 8, 'note': 'the host writes it; the game reads the parts it wants',
     'fields': ((0x00, 2, SHORT, 'year, 2'), (0x02, 1, BYTE, 'month, 1'), (0x03, 1, BYTE, 'day, 1'),
                (0x04, 1, BYTE, 'hour, 1'), (0x05, 1, BYTE, 'minute, 1'), (0x06, 1, BYTE, 'second, 1'))},
    {'name': 'CalendarAdditionalInfo', 'direction': 'out',
     'symbols': ('_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_'
                 '22CalendarAdditionalInfoERKNS0_9PosixTimeE',),
     'arg': 'x1', 'host_writes': 0x18, 'note': 'the second out-parameter of the same call',
     'fields': ((0x00, 4, LONG, 'day of week, 4'), (0x04, 4, LONG, 'day of year, 4'),
                (0x10, 4, LONG, 'daylight saving, 4'), (0x14, 4, LONG, 'UTC offset, 4'))},
    {'name': 'Uid', 'direction': 'out', 'arg': 'x0', 'host_writes': 0x10,
     'symbols': ('_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE',), 'note': 'two 64-bit words',
     'fields': ((0x00, 8, WORD, 'first word, 8'), (0x08, 8, WORD, 'second word, 8'))},
    {'name': 'UserHandle', 'direction': 'out', 'symbols': ('_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE',),
     'arg': 'x0', 'host_writes': 0x18, 'note': 'three 64-bit words',
     'fields': ((0x00, 8, WORD, 'first word, 8'), (0x08, 8, WORD, 'second word, 8'),
                (0x10, 8, WORD, 'third word, 8'))},
    {'name': 'ControllerSupportResultInfo', 'direction': 'out',
     'symbols': ('_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20Controller'
                 'SupportArgE',), 'arg': 'x0', 'host_writes': 8,
     'note': 'the host writes info[0] and info[1] (hle_hid.c:314)',
     'fields': ((0x00, 4, LONG, 'player count, 4'), (0x04, 4, LONG, 'selected id, 4'))},
    {'name': 'ControllerSupportArg', 'direction': 'in',
     'symbols': ('_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20Controller'
                 'SupportArgE',), 'arg': 'x1', 'host_writes': None,
     'note': 'an INPUT: the host reads arg[1] as the player maximum, so the game must be seen writing it',
     'fields': ((0x00, 1, BYTE, 'player minimum, 1'), (0x01, 1, BYTE, 'player maximum, 1'))},
    {'name': 'AudioOut', 'direction': 'out', 'symbols': ('_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_'
                                     '17AudioOutParameterE',), 'arg': 'x0', 'host_writes': 0x10,
     'note': 'the host writes four 32-bit words at offset 0 through au_open_at → au_info',
     'fields': ((0x00, 4, LONG, 'sample rate, 4'), (0x04, 4, LONG, 'channel count, 4'),
                (0x08, 4, LONG, 'sample format, 4'), (0x0c, 4, LONG, 'state, 4'))},
    {'name': 'AudioOutParameter', 'direction': 'in', 'arg': 'x1', 'host_writes': 8,
     'symbols': ('_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE',),
     'note': 'both ways: InitializeAudioOutParameter is memset(p, 0, 8) (hle_audio.c:264), and au_open_at '
             'then reads the rate at +0 as int32 and the channels at +4 as uint16, calling die() on a rate '
             'it does not support',
     'fields': ((0x00, 4, LONG, 'sample rate, 4'), (0x04, 2, SHORT + LONG, 'channel count, 2'))},
    {'name': 'PosixTime', 'direction': 'out', 'symbols': ('_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_'
                                      '9PosixTimeE',), 'arg': 'x0', 'host_writes': 8,
     'note': 'one 64-bit count of seconds', 'fields': ((0x00, 8, WORD, 'seconds, 8'),)},
    {'name': 'NfpDeviceHandle', 'direction': 'out', 'symbols': ('_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii',),
     'arg': 'x0', 'host_writes': 8, 'note': "story S2b's; listed for completeness",
     'fields': ((0x00, 4, LONG, 'id, 4'),)},
)


def accesses(image, base, call, scope):
    """{offset: (mnemonic, operands, address)} for everything the function reaches through `base`.

    `scope` is ('stack', low, high) for a local — the body between `sub sp` and `add sp`, since the
    prologue and epilogue touch the OLD sp and their slots are not locals — or ('member', low, high) for
    an offset from another register, where the scope is one function and that is a real limit on the claim.
    """
    kind, low, high = scope
    found, regs = {}, {base}
    for ins in md.disasm(image.img[low:high], low):
        parts = [q.strip() for q in ins.op_str.split(',')]
        if not parts:
            continue
        if ins.mnemonic == 'mov' and len(parts) == 2 and parts[1] in regs:
            regs.add(parts[0])
            continue
        reached = next((q[1:].rstrip(']') for q in parts
                        if q.startswith('[') and q[1:].rstrip(']') in regs), None)
        if reached and ins.mnemonic.startswith(('ldr', 'str', 'ldur', 'stur', 'ldp', 'stp')):
            offset = 0
            for q in parts:
                if q.startswith('#'):
                    try:
                        offset = int(q.rstrip(']')[1:], 0)
                    except ValueError:
                        offset = None
            if offset is not None:
                found.setdefault(offset, []).append((ins.mnemonic, ins.op_str, ins.address))
        if ins.mnemonic == 'add' and len(parts) == 3 and parts[1] in regs and parts[2].startswith('#'):
            found.setdefault(int(parts[2][1:], 0), []).append(('address taken', ins.op_str, ins.address))
        if parts[0] in regs and parts[0] != base and ins.mnemonic != 'mov':
            regs.discard(parts[0])
    # an offset can be touched several ways; taking the first one hid the load that says the width, so
    # every access is kept and the caller picks
    return found


def liveness(spec, call, room):
    """Is the access `room` bytes above the structure shown to be LIVE while the structure is?

    Always False. It is a named hole, not an oversight: without it a neighbour's distance refutes
    nothing, because the compiler reuses stack slots and the access can belong to a tenant that is
    already dead (or not yet born) when the structure exists — in which case the real space is larger,
    not smaller. Establishing it means tying the access to the structure's lifetime over the control
    flow graph, which this tool does not do. Every row therefore comes out 'no liveness'.
    """
    return False


def read_struct(image, spec):
    """(room verdict, fields verdict, lines) for one structure, the two kept apart."""
    out, sites = [], []
    for symbol in spec['symbols']:
        stub = image.plt.get(symbol)
        if stub is None:
            out.append(f'  {symbol[:56]}: not imported by this game')
            continue
        sites += [(symbol, call) for call in callers(image, stub)]
    if not sites:
        return 'inconclusive', 'inconclusive', out + ['  no call site found: nothing is established']

    # Every byte the host's fields occupy, so an access inside one is not mistaken for the neighbour.
    # THIS PRESUPPOSES THE HOST'S LAYOUT: if the game's were different, one of these excluded accesses
    # could be a neighbour's field, and the room would be smaller than what comes out here. Together with
    # the scope limit below that is why the number is an upper bound and the positive verdict is only
    # 'does not refute'.
    host_bytes = {offset + n for offset, size, _w, _name in spec['fields'] for n in range(size)}
    host_fields = {offset for offset, _s, _w, _name in spec['fields']}
    room_verdict = fields_verdict = None
    matched, granularity, right_side = {}, {}, {}
    for symbol, call in sites:
        where = argument(image, call, spec['arg'])
        if not where or where[0] != 'offset':
            out.append(f'  {call:#x}: the {spec["arg"]} argument is not an offset from a register '
                       f'({where}) — read by hand')
            room_verdict = room_verdict or 'inconclusive'
            fields_verdict = fields_verdict or 'inconclusive'
            continue
        base, slot = where[1], where[2]
        if base in ('sp', 'x29'):
            low, high, frame = body_of(image, call)
            scope = ('stack', low, high) if low else (None, None, None)
            ceiling = frame
        else:
            low, high = image.function(call)
            scope, ceiling = ('member', low, high), None
        if scope[0] is None:
            out.append(f'  {call:#x}: the frame was not recognised')
            room_verdict = room_verdict or 'inconclusive'
            continue
        touched = accesses(image, base, call, scope)
        own = {o - slot: v for o, v in touched.items() if o >= slot and o - slot in host_fields}
        above = sorted(o for o in touched if o > slot and o - slot not in host_bytes)
        room = (above[0] - slot) if above else (ceiling - slot if ceiling else None)
        need = spec['host_writes']
        out.append(f'  {call:#x} ({"local" if base == "sp" else base}+{slot:#x}, scope {scope[0]}): '
                   + (f'nearest other access +{room:#x} above' if room is not None
                      else 'nothing found above it')
                   + (f', the host writes {need:#x}' if need else ', the host only reads it'))
        if need is None:
            room_verdict = room_verdict or 'not applicable'
        elif room is None:
            room_verdict = 'inconclusive'
        elif liveness(spec, call, room):
            # UNREACHABLE while liveness() returns False for every row: refuting needs the neighbour
            # shown to be live while the structure is. The branch is kept so the day that evidence
            # exists there is somewhere for it to land, and a test asserts no row reaches it today.
            out.append(f'      +{room:#x} is under the {need:#x} the host writes AND the access is live '
                       'while the structure is, so the host would write over the game\'s own bytes')
            room_verdict = 'contradicts'
        else:
            out.append(f'      +{room:#x} over scope {scope[0]}'
                       + (' (this one function)' if scope[0] == 'member' else ' (this frame)')
                       + f' is {"under" if room < need else "over"} the {need:#x} the host writes, and '
                         'nothing ties that access to the structure\'s lifetime: by limit 3 it can be a '
                         'dead tenant of the same slot. So it neither licenses the write nor refutes it')
            room_verdict = room_verdict if room_verdict == 'inconclusive' else 'no liveness'
        exact, overlapping = [], []
        for offset, size, widths, what in spec['fields']:
            hits = own.get(offset) or []
            if not hits:
                continue
            best = None
            for hit in hits:                     # an exact-width access is the informative one
                width = width_of(hit[0], hit[1])
                if hit[0] != 'address taken' and width == size and hit[0] in widths:
                    best = ('exact', hit, f'exactly {size} byte{"s" if size > 1 else ""}')
                    break
                if best is None:
                    best = ('over', hit, 'its address is taken' if hit[0] == 'address taken' else
                            f'{width or "?"} bytes where the host has {size} — the same bytes at '
                            f'another granularity')
            (exact if best[0] == 'exact' else overlapping).append((offset, what, best[1], best[2]))
        # Which side of the call an access falls on is the one piece of lifetime evidence that is free:
        # for a structure the host fills at this call ('out'), an access before it cannot be reading the
        # host's bytes; for one the host reads at this call ('in'), an access after it cannot be what it
        # read. It is necessary, not sufficient — a later tenant also sits after the call — so it marks
        # candidates, not matches. The direction is declared per row, not inferred from host_writes:
        # AudioOutParameter is memset by a different hook and only read at this one.
        for offset, what, hit, _how in exact:
            matched[offset] = what
            if (hit[2] > call) if spec['direction'] == 'out' else (hit[2] < call):
                right_side[offset] = what
        for offset, what, _hit, _how in overlapping:
            granularity.setdefault(offset, what)
        # Scanned over EVERY access, not only the ones at a field's start: checking `own` could never
        # fire, because `own` is built from the field offsets themselves. An access that begins between
        # one of the host's field boundaries is the only thing here that says the game's fields are
        # somewhere else.
        for offset, what, hit, how in exact + overlapping:
            side = 'after' if hit[2] > call else 'before'
            print_to(out, f'      +{offset:#04x} {what:<22} {hit[0]} {hit[1]}  at {hit[2]:#x} '
                          f'({side} the call) — {how}')
        if not own:
            out.append('      the game touches none of the host\'s field offsets here')
    # The verdict is about the fields that were seen, not about the structure: one confirmed field used
    # to print 'agrees' for the whole row, which reads as a layout confirmed and is not one. So the count
    # travels with the word and the three groups are spelled out.
    total = len(spec['fields'])
    if matched:
        fields_verdict = f'matches {len(matched)}/{total}'
    elif granularity:
        fields_verdict = f'overlaps 0/{total}'
    else:
        fields_verdict = 'inconclusive'
    # The three groups are DISJOINT and an exact reading wins: a field seen exactly at one call site and
    # at another granularity elsewhere is confirmed, and listing it in both read as if it were in doubt.
    only_wide = {o: w for o, w in granularity.items() if o not in matched}
    untouched = [what for offset, _s, _w, what in spec['fields']
                 if offset not in matched and offset not in only_wide]
    wrong_side = {o: w for o, w in matched.items() if o not in right_side}
    out.append(f'  fields matched exactly ({len(matched)}/{total}), NONE CONFIRMED — liveness is not '
               'established: ' + ('; '.join(matched[o] for o in sorted(matched)) or 'none'))
    out.append('  of those, matched only on the wrong side of the call, so they cannot be the host\'s '
               'bytes: ' + ('; '.join(wrong_side[o] for o in sorted(wrong_side)) or 'none'))
    out.append('  fields seen only at another granularity: '
               + ('; '.join(only_wide[o] for o in sorted(only_wide)) or 'none'))
    out.append('  fields never touched: ' + ('; '.join(untouched) or 'none'))
    return room_verdict or 'inconclusive', fields_verdict, out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    image = Image(sys.argv[1])
    wanted = set(sys.argv[2:])
    print(f'{"structure":<28} {"room":<18} fields (of the host\'s)')
    rows = []
    for spec in STRUCTS:
        if wanted and spec['name'] not in wanted:
            continue
        room, fields, lines = read_struct(image, spec)
        rows.append((spec, room, fields, lines))
        print(f'{spec["name"]:<28} {room:<18} {fields}')
    for spec, room, fields, lines in rows:
        print(f'\n{spec["name"]} — {spec["note"]}')
        for line in lines:
            print(line)
    return 0


if __name__ == '__main__':
    sys.exit(main())
