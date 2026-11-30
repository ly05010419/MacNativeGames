#!/usr/bin/env python3
"""How much room the game leaves for one NVN object: the measurement abi_report.py --rooms prints.

The three ways a room is established, and why each is sound, are in abi_report.py's docstring. This
module only measures; it decides nothing and writes nothing into the pins."""
from abi_report import CREATES, calls_through, fp_delta, frame_of, md, origin, writes


def occupied(image, start, end, base):
    """{offset: [(address, text)]} for everything the function reaches through this register: loads, stores,
    and the address of a neighbour being taken, which occupies it just as firmly."""
    regs, hits = {base}, {}
    stack = base in ('sp', 'x29')
    delta = fp_delta(image, start, end) if stack else None
    for ins in md.disasm(image.img[start:end], start):
        text, operands = ins.mnemonic, ins.op_str
        parts = [p.strip() for p in operands.split(',')]
        dst = parts[0] if parts else ''
        if text == 'mov' and len(parts) == 2 and parts[1] in regs:
            regs.add(dst)
            continue
        found = next((p[1:].rstrip(']') for p in parts
                      if p.startswith('[') and p[1:].rstrip(']') in (regs | {'x29'} if stack else regs)), None)
        if found and text.startswith(('ldr', 'str', 'ldur', 'stur', 'ldp', 'stp')):
            off = 0
            for p in parts:
                if p.startswith('#'):
                    try:
                        off = int(p.rstrip(']')[1:], 0)
                    except ValueError:
                        off = None
            if off is not None:
                if found == 'x29' and stack:
                    if delta is None:
                        off = None
                    else:
                        off = delta + off
                if off is not None:
                    hits.setdefault(off, []).append((ins.address, f'{text} {operands}'))
        if text == 'add' and len(parts) == 3 and parts[1] in regs and parts[2].startswith('#'):
            hits.setdefault(int(parts[2][1:], 0), []).append((ins.address, f'address taken: {text} {operands}'))
        if dst in regs and dst != base and writes(ins, dst):
            regs.discard(dst)
    return hits


def room_of(image, kind, where, slot, start, end, calls):
    """(room, the access that bounds it) for one object instance, or (None, why not)."""
    if kind == 'array':
        return slot, f'stride {slot:#x} ({where}) — exact: a stride is the size in the game\'s own nvn.h'
    if kind in ('stack', 'fp', 'fp-'):
        frame = frame_of(image, start, end)
        delta = fp_delta(image, start, end)
        if frame is None:
            return None, 'the frame size of this function was not recognised'
        if kind == 'fp-':
            if delta is None:
                return None, 'x29 is not set up in this function'
            slot = delta - slot
        elif kind == 'fp':
            if delta is None:
                return None, 'x29 is not set up in this function'
            slot = delta + slot
        hits = occupied(image, start, end, 'sp')
        low, high = min(calls), max(calls)

        def live(off):
            """Touched while the host may be writing, or written before and read after it."""
            at = [a for a, _ in hits[off]]
            return any(low <= a <= high for a in at) or (
                any(a < low for a in at) and any(a > high for a in at))

        above = sorted(o for o in hits if o > slot and live(o))
        nxt = above[0] if above else frame
        bound = hits[nxt][0] if above else (start, 'top of frame: the callee-saved area')
        return nxt - slot, f'slot sp+{slot:#x}, next used sp+{nxt:#x} at {bound[0]:#x}: {bound[1]}'
    if kind in ('member', 'param'):
        base, slot = (where, slot) if kind == 'member' else ('x0', 0)
        hits = occupied(image, start, end, base)
        above = sorted(o for o in hits if o > slot)
        if not above:
            return None, (f'{base}+{slot:#x}: nothing above it is touched in this function, so the container '
                          f'has to be sized elsewhere (its other methods, the adjacent instance, the allocation)')
        bound = hits[above[0]][0]
        return above[0] - slot, f'{base}+{slot:#x}, next {base}+{above[0]:#x} at {bound[0]:#x}: {bound[1]}'
    return None, f'the object pointer comes from {kind}: {where}'


def rooms_report(image, uses, pins):
    """Per NVN type, the room each object instance the game creates leaves for the host's structure."""
    types = sorted(pins['types'], key=len, reverse=True)

    def owner(name):
        body = name[3:].lower()
        return next((t for t in types if body.startswith(t[3:].lower())), None)

    instances = {}
    for name, sites in uses.items():
        nvn = owner(name)
        if nvn is None or not CREATES.search(name):
            continue
        for site in sites:
            for call in calls_through(image, site):
                where, at = origin(image, call)
                start, end = image.function(call)
                if start is None:
                    continue
                key = (nvn, start, where)
                instances.setdefault(key, {'calls': [], 'names': set(), 'end': end, 'at': at})
                instances[key]['calls'].append(call)
                instances[key]['names'].add(name)

    print(f'{"NVN type":<22} {"pinned":>7} {"room":>7}  how it is bounded')
    worst, shut = {}, []
    for (nvn, start, where) in sorted(instances, key=lambda k: (k[0], k[1])):
        entry = instances[(nvn, start, where)]
        room, why = room_of(image, where[0], where[1], where[2], start, entry['end'], entry['calls'])
        pinned = pins['types'][nvn].get('game_size')
        mark = ''
        if room is None:
            shut.append((nvn, start, why))
        else:
            worst[nvn] = min(worst.get(nvn, room), room)
            if pinned is not None and room < pinned:
                mark = '  ** UNDER THE PINNED SIZE **'
        print(f'{nvn:<22} {(("%#x" % pinned) if pinned is not None else "-"):>7} '
              f'{(("%#x" % room) if room is not None else "-"):>7}  fn {start:#x}  {why}{mark}')
    bad = [n for n, r in worst.items()
           if pins['types'][n].get('game_size') is not None and r < pins['types'][n]['game_size']]
    print(f'\n{len(worst)} types measured, {len(shut)} instances this run could not bound')
    if bad:
        print('types whose pinned size is larger than a measured instance: ' + ', '.join(sorted(bad)))
        return 1
    return 0
