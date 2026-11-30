#!/usr/bin/env python3
"""The ABI gate: nothing boots until this game's NVN object sizes are confirmed.

Why this exists. The host stores its own structures **in place inside the NVN object memory the game
allocates** (runtime/gfx/nvn/nvn_obj.h), for every type but the two descriptor pools. Its only guard is `FITS(T, H)`, a `_Static_assert(sizeof(T) <=
sizeof(H))` against the host's own `nvn.h` — a header whose opaque types were shaped for SDK 16 (it was
converted from SDK 12). Hyrule Warriors: Definitive Edition is **SDK 3.5.1, NVN API 53**. If its NVN
reserves less for an object than that header does, the static assertion still passes and the host writes
past the end of the game's object. That corrupts memory before anything legible is logged, which is why
this check runs before the first boot and not after it.

What it does
  1. Re-derives, from the tree, the opaque sizes in the host's nvn.h and every FITS pair, so drift between
     the header and the host's structures is caught rather than assumed.
  2. Compares that against assets/nvn-abi.json, where each type carries the size THIS GAME reserves and a
     status. A type whose size is not confirmed makes the gate fail.
  3. Reports the NVN entry-point surface: the nvn* names the game's main carries and which of them the
     host's hle_nvn.c does not mention.
  4. For a type marked `no_host_storage` — the game creates one, the host keeps NOTHING inside it — checks
     that this stays true: no size pinned, no FITS pair, and no pointer of that type cast, dereferenced,
     indexed or bulk-written inside the function it is a parameter of (object_access). That scan IS the
     negative control, because with no host structure left there is no FITS pair that could catch it.
  5. Exits non-zero while any type is unconfirmed. Exit 0 is the only thing that may be followed by a boot,
     and it does not lift the first-boot hold, which is a separate lock (assets/first-boot.json).

Confirming a size, and why no canary goes into the game's memory at all. A guard word written at
`sizeof(T)` is not safe even once `game_size` is known: if the two sizes are equal it lands outside the
object, and where there is slack those bytes may still be the game's own. So nothing is ever written into
a real NVN object to test it. A size is established by STATIC ANALYSIS first — the allocation the game
makes for the object, objects it keeps on the stack, and the fields it accesses directly — and each entry
in the pins records the instruction or call that justifies its size, because an allocator block can carry
rounding or hold several objects and its size alone proves nothing. Neither does the distance to the END
of a container: it bounds the room from above and says nothing about how much of it is the object, which
is why NVNtexturePool and NVNsamplerPool are pending here rather than confirmed.

Two things are worth doing and confirm nothing. The host's writes exercised against a SYNTHETIC allocation
with guard pages or guard words OUTSIDE a stand-in object measure how far OUR writes go — which sizeof
already says — not how much room the game reserves. And intercepting a real object's initialisation to
stop before the host's first write makes watching it safe without measuring it. Both check our own
implementation; neither opens the gate. What does open it for a type whose size will not come out of the
code is to stop needing it: keep the whole state in a host-side table and write nothing into the game's
object at all. That is the route NVNtexturePool and NVNsamplerPool took on 2026-11-28, and what demonstrates
it is not this gate but runtime/gfx/tests/t_dpool.c, which maps a real pool object PROT_NONE and runs the
entry points against it in a child process. The scan here is a defence in addition to that test, one
function wide: it catches the obvious edit putting the access back, not one laundered through a local.

`--emit-header` writes the generated header that turns each confirmed size into a `_Static_assert`. That
header is part of the build, not a side report: it is included at the end of gfx/nvn/hle_nvn.c, after both
nvn_obj.h's structures and the two declared in that file, so a host structure that outgrows the game's
object fails the compile. This gate checks that the include is still there.
"""
import argparse
import json
import re
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
PINS = GAME / 'assets/nvn-abi.json'
NVN_H = GAME / 'runtime/gfx/nvn/include/nvn.h'
HLE_NVN = GAME / 'runtime/gfx/nvn/hle_nvn.c'


def header_sizes(path=NVN_H):
    """{NVNtype: bytes} for every opaque type the host's nvn.h declares with a reserved[] array."""
    text = path.read_text()
    out = {}
    for match in re.finditer(r'typedef\s+struct\s*(?:\w+\s*)?\{(.*?)\}\s*(NVN\w+)\s*;', text, re.S):
        body, name = match.group(1), match.group(2)
        reserved = re.search(r'char\s+reserved\s*\[\s*(0x[0-9a-fA-F]+|\d+)\s*\]', body)
        if reserved:
            out[name] = int(reserved.group(1), 0)
    return out


def fits_pairs(root=None):
    """[(host struct, NVN type, file)] for every FITS() in the runtime, excluding the macro's own definition."""
    root = root or GAME / 'runtime'
    out = []
    for path in sorted(root.rglob('*')):
        if path.is_file() and path.suffix in ('.c', '.h', '.m'):
            text = path.read_text(errors='ignore')
            for match in re.finditer(r'FITS\(\s*(\w+)\s*,\s*(\w+)\s*\)', text):
                host, nvn = match.group(1), match.group(2)
                if nvn == 'H' and host == 'T':
                    continue                     # #define FITS(T, H)
                out.append((host, nvn, str(path.relative_to(GAME))))
    return out


POOL_ACCESS = (
    (r'\(\s*(?:const\s+|volatile\s+|struct\s+)*\w+\s*\*+\s*\)\s*{name}\b', 'the pointer cast to another type'),
    (r'\*\s*{name}\b', 'the pointer dereferenced'),
    (r'\b{name}\s*\[', 'the object indexed'),
    (r'\b{name}\s*->', 'a member of the object read'),
    (r'\b(?:memcpy|memmove|memset|bcopy|bzero)\s*\(\s*{name}\b', 'a bulk write into the object'),
)


def _body(text, start):
    """The function body that begins at the first brace after `start`, by brace matching."""
    open_at = text.find('{', start)
    if open_at < 0:
        return '', 0
    depth, i = 0, open_at
    while i < len(text):
        if text[i] == '{':
            depth += 1
        elif text[i] == '}':
            depth -= 1
            if depth == 0:
                return text[open_at + 1:i], open_at
        i += 1
    return text[open_at + 1:], open_at


def object_access(type_name, root=None):
    """[(where, line)] wherever the host does more with a pointer to this NVN object than carry it around.

    The negative control for a type the host keeps NO storage inside. Its scope is one function at a time: a
    parameter of that pointer type, read inside the body it was declared in. That catches the access being put
    back the way it was written before this changed — a cast of the pointer to a host structure, a dereference,
    indexing, a bulk write — which is what the gate's own test injects. It cannot catch an access laundered
    through a local or through another function, so it is a defence IN ADDITION to runtime/gfx/tests/t_dpool.c,
    which maps a real object PROT_NONE and runs the entry points against it. That test is what demonstrates the
    paths; this check is what keeps the obvious edit honest, and it keeps working with no FITS pair to look at.

    root defaults to this game's runtime and may be a copy of it elsewhere, which is how the gate's own
    negative control injects an access without ever writing in the checkout it is run from.
    """
    root = root or GAME / 'runtime'
    out = []
    for path in sorted(root.rglob('*')):
        if not (path.is_file() and path.suffix in ('.c', '.h', '.m')):
            continue
        text = path.read_text(errors='ignore')
        for decl in re.finditer(r'(?:const\s+)?' + type_name + r'\s*\*\s*(\w+)\s*[,)]', text):
            name = decl.group(1)
            body, open_at = _body(text, decl.end())
            if not body:
                continue
            for pattern, what in POOL_ACCESS:
                for hit in re.finditer(pattern.format(name=re.escape(name)), body):
                    line_no = text.count('\n', 0, open_at + 1 + hit.start()) + 1
                    line = body[:hit.start()].rsplit('\n', 1)[-1] + body[hit.start():].split('\n', 1)[0]
                    try:
                        where = path.relative_to(GAME)
                    except ValueError:        # a root outside this game: the gate's own test scans a COPY
                        where = path.relative_to(root)
                    out.append((f'{where}:{line_no}', f'{what}: {line.strip()[:120]}'))
    return out


def profile_keys(path=None):
    """The game profile's key/value lines (game.tsv), so the gate can check device_api against the
    confirmed API instead of letting the host fall back to a default meant for another SDK."""
    path = path or GAME / 'runtime/games/0100AE00096EA000/game.tsv'
    out = {}
    for line in path.read_text().splitlines():
        if line.startswith('#') or not line.strip():
            continue
        parts = line.split('\t')
        out[parts[0]] = '\t'.join(parts[1:])
    return out


def nvn_surface(main):
    """(names the game's main carries, names hle_nvn.c never mentions)."""
    sys.path.insert(0, str(GAME / 'runtime/tools'))
    import nso_syms
    image = nso_syms.load(str(main))
    names = sorted({m.decode() for m in re.findall(rb'nvn[A-Za-z0-9_]{3,60}', image)})
    mentioned = set(re.findall(r'\bnvn[A-Za-z0-9_]{3,60}\b', HLE_NVN.read_text()))
    return names, [n for n in names if n not in mentioned]


def check(main=None):
    pins = json.loads(PINS.read_text())
    sizes, pairs = header_sizes(), fits_pairs()
    problems, unconfirmed = [], []

    used = sorted({nvn for _, nvn, _ in pairs})
    for name in used:
        if name not in sizes:
            problems.append(f'{name}: the host writes into it but nvn.h declares no reserved[] size')
        if name not in pins['types']:
            problems.append(f'{name}: the host writes into it but assets/nvn-abi.json does not list it')
    notes, not_created, no_storage = [], [], []
    for name, pin in pins['types'].items():
        if name in sizes and pin['header_size'] != sizes[name]:
            problems.append(f'{name}: nvn.h now reserves {sizes[name]:#x}, the pins say {pin["header_size"]:#x}')
        status = pin['status']
        if status == 'no_host_storage':
            # The game creates one, but the host keeps NOTHING inside it: its whole state is in a host-side
            # table keyed by the game's pointer. No size has to be available, so this type cannot be overflowed
            # — as long as that stays true, which is what the three checks below are for. A size pinned here
            # would mean something was measured after all, and a FITS pair would mean a host structure is
            # inside the object again.
            no_storage.append(name)
            if pin.get('game_size') is not None:
                problems.append(f'{name}: marked no_host_storage, yet a game_size is pinned; one of the two is wrong')
            if not pin.get('justification'):
                problems.append(f'{name}: marked no_host_storage but nothing records how that was established '
                                f'(where the state lives instead, and the test that runs the entry points '
                                f"against the game's object made inaccessible)")
            if name in used:
                inside = [h for h, n, _ in pairs if n == name]
                problems.append(f'{name}: marked no_host_storage, yet a FITS pair still puts {", ".join(inside)} '
                                f'inside it, so the host does write into the object')
            for where, what in object_access(name):
                problems.append(f'{name}: marked no_host_storage, but the host reaches into the object at {where} — {what}')
        elif status == 'not_created':
            # The game never creates one, so the host is never handed storage for it and cannot overflow it.
            # It must then reserve nothing: a size here would mean the two claims disagree.
            not_created.append(name)
            if pin.get('game_size') is not None:
                problems.append(f'{name}: marked not_created, yet a game_size is pinned; one of the two is wrong')
            if not pin.get('justification'):
                problems.append(f'{name}: marked not_created but nothing records how that was established '
                                f'(the game reaches NVN by name: show that none of its entry points is fetched)')
        elif status != 'confirmed' or pin.get('game_size') is None:
            unconfirmed.append(name)
        elif not pin.get('justification'):
            problems.append(f'{name}: the size is marked confirmed but nothing records what justifies it '
                            f'(the instruction or call); an allocator block size alone is not a confirmation')
        elif pin['game_size'] < pin['header_size']:
            # Not an error. What the host may write is sizeof(its own structure), not the header's reserved
            # size, and that comparison is the generated _Static_assert the build carries. This only says the
            # game is tighter here than the host's own nvn.h, so the slack the FITS pair relies on is smaller.
            notes.append(f'{name}: this game reserves {pin["game_size"]:#x}, under the header\'s '
                         f'{pin["header_size"]:#x}; the build\'s assertion against {pin["game_size"]:#x} is '
                         f'what holds, not FITS')

    print(f'nvn.h opaque types with a reserved[] size: {len(sizes)}')
    print(f'FITS pairs in the runtime: {len(pairs)} over {len(used)} NVN types')
    if main:
        names, missing = nvn_surface(Path(main).expanduser().resolve())
        print(f"nvn* names in the game's main: {len(names)}; not mentioned by hle_nvn.c: {len(missing)}")
        if missing:
            print('  first ten: ' + ', '.join(missing[:10]))
        print('  (a name in rodata does not prove the game asks for it at run time, and "mentioned" is a '
              'weaker test than "implemented": both are an upper bound, not a verdict)')
    api = pins['required_api']
    print(f"required NVN API for this game: {api['value']} ({api['status']})")
    api_unconfirmed = api.get('status') not in ('confirmed', 'not_queried')
    profile = profile_keys()
    configured = profile.get('device_api')
    if api['status'] == 'confirmed':
        if configured is None:
            problems.append("the API is confirmed as " + str(api['value']) + " but game.tsv sets no "
                            "device_api, so the host would fall back to its default for SDK 10 and older "
                            "(hle_nvn.c nvn_api)")
        elif configured != api['value']:
            problems.append(f"game.tsv's device_api is {configured}, the confirmed API is {api['value']}")
    elif api['status'] == 'not_queried':
        # The game never reads device info 0 or 1, so whatever the host reports is never observed. Pinning a
        # device_api anyway would put a number in the profile that nothing measured and nothing checks.
        if not api.get('justification'):
            problems.append('the API is marked not_queried but nothing records how that was established '
                            '(the item each nvnDeviceGetInteger call asks for)')
        if configured is not None:
            problems.append(f"game.tsv sets device_api {configured} while the pins say this game never reads "
                            f"the API; either it does read it, or that line is an unmeasured number")

    include = 'nvn_abi_assert.h'
    if include not in HLE_NVN.read_text():
        problems.append(f'gfx/nvn/hle_nvn.c does not include {include}: the generated assertions are not '
                        f'in the build, so a host structure could outgrow a confirmed size unnoticed')

    for note in notes:
        print(f'NOTE     {note}')
    if not_created:
        print(f'NOT CREATED  {len(not_created)} types this game never makes, so the host is never handed '
              f'storage for them: {", ".join(sorted(not_created))}')
    if no_storage:
        print(f'NO HOST STORAGE  {len(no_storage)} types the game creates and the host keeps nothing inside: '
              f'{", ".join(sorted(no_storage))}. Their size is still unknown and no longer needed; the whole '
              f'state is in the host\'s own table (hle_nvn.c dpool_e), and runtime/gfx/tests/t_dpool.c runs '
              f'the entry points against a real object mapped PROT_NONE')
    for problem in problems:
        print(f'PROBLEM  {problem}')
    if api_unconfirmed:
        print('UNCONFIRMED  the NVN API this game requires: read its own check out of main, write it into '
              "assets/nvn-abi.json as confirmed, and set game.tsv's device_api to the same value")
    if unconfirmed:
        print(f'UNCONFIRMED  {len(unconfirmed)} of {len(pins["types"])} types have no confirmed size for '
              f'this game: {", ".join(unconfirmed[:8])}' + (' …' if len(unconfirmed) > 8 else ''))
        for name in unconfirmed:
            note = pins['types'][name].get('not_established')
            if note:
                print(f'             {name}: {note.split(": ", 1)[1][:150]}…')
            for n, step in enumerate(pins['types'][name].get('how_to_settle', []), 1):
                print(f'               {n}. {step.split(".")[0]}.')
            for step in pins['types'][name].get('does_not_settle_it', []):
                print(f'               not this: {step.split(".")[0]}.')
    if problems or unconfirmed or api_unconfirmed:
        missing = [what for what, yes in (('the sizes above', unconfirmed), ('the NVN API', api_unconfirmed),
                                          ('the problems above', problems)) if yes]
        print('\nGATE CLOSED: do not boot. Settle ' + ', '.join(missing) + ' and run this again. Each size is '
              'established by static analysis, with the instruction or call recorded in the pins (see this '
              "file's docstring: nothing is written into the game's own objects to find out), and a distance "
              'to the end of a container is not one of them.')
        return 1
    print('\nGATE OPEN: every NVN object size the host writes into is confirmed for this game.')
    return 0


def emit_header(destination, pins_path=None, pairs=None):
    """A generated header turning each confirmed size into a build-time assertion."""
    pins = json.loads(Path(pins_path or PINS).read_text())
    pairs = pairs if pairs is not None else fits_pairs()
    lines = ['// Generated by scripts/abi_gate.py --emit-header. Do not edit.',
             '// One assertion per NVN object whose size THIS GAME reserves is confirmed; a host structure',
             '// that outgrew the game\'s object fails the build instead of overflowing it at run time.',
             '//',
             '// Included at the END of gfx/nvn/hle_nvn.c, after nvn_obj.h\'s structures and the two that',
             '// file declares itself, so every FITS pair is in scope. scripts/build_hwde.py regenerates it',
             '// into the staged tree on every build; abi_gate.py fails if the include is gone.',
             '#pragma once', '']
    for host, nvn, _ in pairs:
        pin = pins['types'].get(nvn)
        if pin and pin['status'] == 'confirmed' and pin.get('game_size') is not None:
            lines.append(f'_Static_assert(sizeof({host}) <= {pin["game_size"]:#x}, '
                         f'"{host} exceeds what this game reserves for {nvn}");')
    not_created = sorted(n for n, p in pins['types'].items() if p['status'] == 'not_created')
    no_storage = sorted(n for n, p in pins['types'].items() if p['status'] == 'no_host_storage')
    unconfirmed = sorted(n for n, p in pins['types'].items()
                         if p['status'] not in ('confirmed', 'not_created', 'no_host_storage') or
                         (p['status'] == 'confirmed' and p.get('game_size') is None))
    if not_created:
        lines += ['', f'// {len(not_created)} types this game never creates, so nothing of the host is ever',
                  '// written into its memory for them and there is no size to assert against:',
                  '// ' + ', '.join(not_created)]
    if no_storage:
        lines += ['', f'// {len(no_storage)} types the host keeps NO storage inside: their whole state is in the',
                  "// host's own table, so there is no host structure to assert a size against and the size",
                  '// itself is not needed. The gate re-checks that nothing reaches into the object:',
                  '// ' + ', '.join(no_storage)]
    if unconfirmed:
        lines += ['', f'// {len(unconfirmed)} types still unconfirmed, so they carry no assertion:',
                  '// ' + ', '.join(unconfirmed)]
    Path(destination).write_text('\n'.join(lines) + '\n')
    print(f'written {destination}: {len(lines)} lines')
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--main', help="the extracted ExeFS/main, to report the NVN entry-point surface")
    parser.add_argument('--emit-header', metavar='PATH', help='write the generated assertion header and exit')
    parser.add_argument('--pins', help='an alternative pins file (tests drive the generator with a fixture)')
    args = parser.parse_args()
    if args.emit_header:
        return emit_header(args.emit_header, args.pins)
    return check(args.main)


if __name__ == '__main__':
    sys.exit(main())
