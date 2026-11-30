#!/usr/bin/env python3
"""S2a: the system services this game asks for, who answers them, and where an SDK 3 layout could bite.

The ABI gate (scripts/abi_gate.py) settled one hazard: the host storing its own structures inside the NVN
objects the game allocates. The system services have the same one. This reads it out of the game's own
modules and the host's own sources; the game is never run.

    service_surface.py <ExeFS dir> --imports        who answers each of main's imports
    service_surface.py <ExeFS dir> --hooks          the host files that answer them, and SDK branches
    service_surface.py <ExeFS dir> --structs        the hooks that write into a structure of the game's

Two limits of the search itself, both of which have already hidden something:
  - the declared type does not say whether a parameter is a structure. `ControllerSupportArg` arrives as
    `const int8_t *`, the game's `AudioOut` as `void *`, its `AudioOutParameter` as `const uint8_t *`.
    Filtering these results by declared type drops real candidates.
  - a hook's body is not the whole story. `AppendAudioOutBuffer` used to put the game's buffer in the host's
    queue, and `pull` read `b->size` and dereferenced `b->ptr` on the audio thread long after the hook
    returned. A deferred, off-thread access cannot be seen here at all, which is why that one was settled by
    removing it: Append now snapshots the description into the host's own queue entry and the game's buffer
    is never read, by this thread or any other. buffer_access() below is the check that keeps it that way.

Three things it does NOT establish, and they are the rest of the story:
  - that a hook is CORRECT for this game. "There is a hook" is a different claim from "the shape it
    assumes is SDK 3.5.1's", and only the second one matters for a struct the host writes into.
  - the size of any of those structures in the game's own headers. That is the same reading the ABI gate
    needed for the NVN objects, one type at a time, out of the game's own code.
  - anything about the services the game reaches through its own SDK modules rather than through a hook.
    Those run the game's code on the host, so a layout difference between SDKs cannot arise there; a
    difference between the host's syscall answers and Horizon's still can.
"""
import argparse
import os
import re
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
HOST = GAME / 'runtime/host'
sys.path.insert(0, str(GAME / 'scripts'))
sys.path.insert(0, str(GAME / 'runtime/tools'))


def syms():
    """runtime/tools/nso_syms.py, imported when it is actually needed.

    It pulls in lz4 to decompress the game's modules, and the half of this tool that reads the host's own
    sources needs neither. Importing it at module scope made the host-side tests unrunnable wherever lz4
    is missing — including python3.14, which is the interpreter the repository's own gate uses.
    """
    import nso_syms
    return nso_syms

MODULES = ('main', 'sdk', 'subsdk0', 'subsdk1', 'rtld')
EXTRA_SOURCES = ('../gfx/hle_vi.c', '../gfx/hle_glslc.c', '../gfx/nvn/hle_nvn.c')
# HLE("symbol", "why", return type, host function, parameters...)
HOOK = re.compile(r'\bHLE(?:_FORCE(?:_BIG)?)?\(\s*"([^"]+)"\s*,\s*"(?:[^"\\]|\\.)*"\s*,\s*([^,]+),\s*(\w+)\s*,?\s*([^)]*)\)')
LINKER = {'__rel_dyn_start', '__rel_dyn_end', '__rel_plt_start', '__rel_plt_end'}
# `if`/`while`/`sizeof` and friends look like calls; so does a cast. None of them is a helper.
NOT_HELPERS = {'if', 'while', 'for', 'switch', 'return', 'sizeof', 'LOG', 'OLOG', 'assert', 'memset',
               'memcpy', 'strlcpy', 'snprintf', 'fwrite', 'atomic_load_explicit', 'atomic_store_explicit',
               'HLE', 'HLE_FORCE', 'HLE_FORCE_BIG'}   # the next hook's own macro, when a body runs short


def WRITE(var):
    """An assignment THROUGH the pointer, not a comparison and not a read."""
    return re.compile(rf'(?:\*\s*{var}\s*=(?!=)'
                      rf'|\b{var}\s*->\s*\w+(?:\s*\[[^\]]*\])?\s*(?:=(?!=)|\+=|-=|\|=|&=)'
                      rf'|\b{var}\s*\[[^\]]*\]\s*(?:=(?!=)|\+=|-=|\|=|&=)'
                      rf'|\bmem(?:set|cpy)\s*\(\s*{var}\b)')


def READ(var):
    return re.compile(rf'(?:=\s*\*?\s*{var}\b'
                      rf'|\b{var}\s*->\s*\w+(?!\s*(?:=(?!=)|\+=|-=|\|=|&=))'
                      rf'|\(\s*\*?{var}\s*[-)<>!=]'
                      rf'|\b{var}\s*\[[^\]]*\](?!\s*(?:=(?!=)|\+=|-=|\|=|&=)))')


def HELPER(var):
    """The pointer handed to another function: whatever that one does is not followed here."""
    return re.compile(rf'\b(\w+)\s*\([^;()]*\b{var}\b')


# The host hooks whose MANGLED symbol says the parameter is an AudioOutBuffer, and the one function each that
# the game's pointer then travels through. After this story the buffer arrives as `void *`, so there is no C
# type name left to search for and abi_gate.object_access cannot be pointed at it -- the symbol is the anchor
BUFFER_HOOKS = {
    '_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm': 'b',
    '_ZN2nn5audio28GetAudioOutBufferDataPointerEPKNS0_14AudioOutBufferE': 'b',
    '_ZN2nn5audio25GetAudioOutBufferDataSizeEPKNS0_14AudioOutBufferE': 'b',
    '_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE': 'b',
}
# Where the pointer goes afterwards: the three table functions that hold it as a key, and the queue insert
# that stores it as an identity. Together with the four hooks these are every host function that holds one
BUFFER_CARRIERS = (('static int ab_set(', 'k'), ('static int ab_get(', 'k'),
                   ('static unsigned ab_probe(', 'k'), ('static int au_append(', 'key'))


def buffer_access(source=None):
    """[(where, what)] wherever the host does more with the game's AudioOutBuffer than carry its address.

    The services' counterpart of abi_gate.object_access, and it cannot be written the same way: the buffer
    arrives as `void *`, so the mangled symbol is what says which parameter is one. Scope is one function at
    a time, like the NVN check, so an access laundered through a further function is out of reach; what
    demonstrates the paths is runtime/host/tests/t_audio_buf.c, which maps a real buffer PROT_NONE and runs
    the entry points against it. This check is what keeps the obvious edit honest.

    Fails closed: a hook or carrier that cannot be found at all is reported as a hit, so deleting the thing
    being checked does not read as a clean result.
    """
    import abi_gate
    source = Path(source) if source else HOST / 'hle_audio.c'
    text = source.read_text()
    out = []
    for anchor, var in [(f'"{symbol}"', v) for symbol, v in BUFFER_HOOKS.items()] + list(BUFFER_CARRIERS):
        at = text.find(anchor)
        if at < 0:
            out.append((source.name, f'not found at all: {anchor}'))
            continue
        body, open_at = abi_gate._body(text, at)
        if not body:
            out.append((source.name, f'no body: {anchor}'))
            continue
        if not re.search(r'\*\s*' + re.escape(var) + r'\s*[,)]', text[at:open_at]):
            out.append((source.name, f'{var} is not a pointer parameter of {anchor}'))
            continue
        for pattern, what in abi_gate.POOL_ACCESS:
            for hit in re.finditer(pattern.format(name=re.escape(var)), body):
                line_no = text.count('\n', 0, open_at + 1 + hit.start()) + 1
                line = body[:hit.start()].rsplit('\n', 1)[-1] + body[hit.start():].split('\n', 1)[0]
                out.append((f'{source.name}:{line_no}', f'{what}: {line.strip()[:120]}'))
    return out


def host_sources():
    out = {}
    for path in sorted(HOST.glob('*.c')):
        out[path.name] = path.read_text(encoding='utf-8', errors='replace')
    for extra in EXTRA_SOURCES:
        path = HOST / extra
        if path.is_file():
            out[extra] = path.read_text(encoding='utf-8', errors='replace')
    return out


def game_symbols(exefs):
    """(main's imports, {module: its exports}) — what the game asks for and what it brings itself."""
    imports = syms().imports(exefs)
    exports = {}
    for module in MODULES:
        try:
            exports[module] = syms().exports(exefs, module)
        except (FileNotFoundError, AssertionError, KeyError):
            pass
    return imports, exports


def hooks_for(imports, sources):
    """[(symbol, file, return type, args, [per-pointer finding])] — CANDIDATES, not a verdict.

    Per pointer parameter it records four things, from the hook's own body only:
      write    an assignment through it was found (*p =, p->f =, p[i] =, memset/memcpy into it)
      read     a read through it was found
      helper   the pointer is handed to another function, named — whatever that function does with it
               is NOT followed, so a hook with a helper and no write here can still write (OpenAudioOut
               hands the game's AudioOut to au_info, which writes four of its fields)
      type     the pointed-at type as the host declares it, so a struct is visible as a struct

    A `const` pointer is reported like any other: reading a structure at the wrong offsets is as much a
    layout problem as writing it. The only thing this rules out is a parameter with no pointer at all.
    """
    rows = []
    for name, text in sources.items():
        for match in HOOK.finditer(text):
            symbol, ret, params = match.group(1), match.group(2).strip(), match.group(4)
            if symbol not in imports:
                continue
            body = text[match.end():match.end() + 2600]
            cut = body.find('\n}')
            body = body[:cut if cut > 0 else 2600]
            findings = []
            for arg in [a.strip() for a in params.split(',') if a.strip()]:
                if '*' not in arg:
                    continue
                var = arg.replace('*', ' ').split()[-1]
                kind = arg[:arg.rindex(var)].strip() or arg
                findings.append({
                    'arg': arg, 'var': var, 'type': kind,
                    'write': bool(WRITE(var).search(body)),
                    'read': bool(READ(var).search(body)),
                    'helper': sorted({h for h in HELPER(var).findall(body)} - NOT_HELPERS),
                })
            rows.append((symbol, name, ret, params, findings))
    return rows


def sdk_branching(sources):
    """{file: how many of its hooks look at the game's SDK version at all}"""
    out = {}
    for name, text in sources.items():
        for match in HOOK.finditer(text):
            body = text[match.start():match.start() + 1200]
            out.setdefault(name, 0)
            if 'dm_sdk_major' in body or 'DM_SDK_OLD' in body:
                out[name] += 1
    return out


def report_imports(imports, exports, hooks):
    """Four ways an import can be answered, and they are not the same risk.

    A written hook (HLE / HLE_FORCE) is host code with a shape of its own, so a layout difference between
    SDKs can live there. The libc passthrough (the L(...) table in hle_table.c) forwards to the host's own
    libc, where there is no nn:: structure to get wrong. The game's own SDK modules run the game's code, so
    its headers and its code agree by construction. Nowhere means the loader has nothing to bind.
    """
    hooked = {row[0] for row in hooks}
    answered = syms().host_hooks(str(HOST))            # includes the libc passthrough and the VK layer
    provided = set().union(*exports.values()) if exports else set()
    by_area = {}
    for symbol in sorted(imports):
        row = by_area.setdefault(syms().area(symbol),
                                 {'n': 0, 'hook': 0, 'pass': 0, 'own': 0, 'nowhere': []})
        row['n'] += 1
        if symbol in hooked:
            row['hook'] += 1
        elif symbol in answered:
            row['pass'] += 1
        elif symbol in provided:
            row['own'] += 1
        else:
            row['nowhere'].append(symbol)
    print(f'{"area":<20} {"imports":>8} {"host hook":>10} {"libc":>6} {"own SDK":>8} {"nowhere":>8}')
    totals = [0, 0, 0, 0, 0]
    for area, row in sorted(by_area.items(), key=lambda kv: -kv[1]['n']):
        print(f'{area:<20} {row["n"]:>8} {row["hook"]:>10} {row["pass"]:>6} {row["own"]:>8} '
              f'{len(row["nowhere"]):>8}')
        for i, v in enumerate((row['n'], row['hook'], row['pass'], row['own'], len(row['nowhere']))):
            totals[i] += v
    print(f'{"TOTAL":<20} {totals[0]:>8} {totals[1]:>10} {totals[2]:>6} {totals[3]:>8} {totals[4]:>8}')
    nowhere = sorted(s for row in by_area.values() for s in row['nowhere'])
    stray = [s for s in nowhere if s not in LINKER]
    print(f'\nresolved nowhere: {len(nowhere)}' + (' — all of them the linker symbols for the relocation '
          'tables, which rtld supplies' if nowhere and not stray else ''))
    for symbol in stray:
        print(f'  UNRESOLVED  {symbol}')
    return 1 if stray else 0


def report_hooks(hooks, sources):
    branches = sdk_branching(sources)
    by_file = {}
    for symbol, name, *_ in hooks:
        by_file.setdefault(name, []).append(symbol)
    print(f'{len(hooks)} hooks answer this game\n')
    print(f'{"host file":<22} {"hooks used here":>15} {"SDK-conditional":>16}')
    for name, symbols in sorted(by_file.items(), key=lambda kv: -len(kv[1])):
        print(f'{name:<22} {len(symbols):>15} {branches.get(name, 0):>16}')
    return 0


def report_structs(hooks):
    """Candidates for a manual read, grouped by what was found, and nothing more than that."""
    no_pointer, candidates = [], []
    for row in hooks:
        (candidates if row[4] else no_pointer).append(row)
    print(f'{len(hooks)} hooks this game reaches: {len(candidates)} take at least one pointer, '
          f'{len(no_pointer)} take none\n')
    print('A pointer parameter is a candidate for a layout mismatch whichever way the data flows: the host')
    print('reading a const structure at the wrong offsets is as wrong as writing one. These are search')
    print('results to read by hand, not findings — a helper is named, never followed.\n')
    counts = {'write found here': 0, 'read found here': 0, 'handed to a helper': 0, 'neither': 0}
    for _, _, _, _, findings in candidates:
        for f in findings:
            counts['write found here'] += f['write']
            counts['read found here'] += f['read']
            counts['handed to a helper'] += bool(f['helper'])
            counts['neither'] += not (f['write'] or f['read'] or f['helper'])
    print(f'{sum(len(r[4]) for r in candidates)} pointer parameters in all:')
    for key, n in counts.items():
        print(f'  {n:>4}  {key}')
    print('\n(the columns overlap: a parameter can be read here AND handed to a helper that writes it)\n')
    print(f'{"host file":<18} {"service":<12} {"hook":<52} {"parameter":<22} w r helper')
    for symbol, name, ret, args, findings in sorted(candidates, key=lambda r: (r[1], r[0])):
        for f in findings:
            print(f'  {name:<16} {syms().area(symbol):<12} {re.sub(r"^_ZN?K?", "", symbol)[:50]:<52} '
                  f'{f["type"] + " " + f["var"]:<22} '
                  f'{"W" if f["write"] else "-"} {"R" if f["read"] else "-"} '
                  f'{",".join(f["helper"]) if f["helper"] else "-"}')
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('exefs', help='the extracted ExeFS directory')
    parser.add_argument('--imports', action='store_true', help="who answers each of main's imports")
    parser.add_argument('--hooks', action='store_true', help='the host files that answer them')
    parser.add_argument('--structs', action='store_true', help='the hooks that write into game structures')
    args = parser.parse_args()
    sources = host_sources()
    imports, exports = game_symbols(args.exefs)
    hooks = hooks_for(imports, sources)
    status = 0
    if args.imports or not (args.hooks or args.structs):
        status |= report_imports(imports, exports, hooks)
    if args.hooks:
        status |= report_hooks(hooks, sources)
    if args.structs:
        status |= report_structs(hooks)
    return status


if __name__ == '__main__':
    sys.exit(main())
