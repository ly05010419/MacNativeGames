"""A new translator that changes only some shaders keeps the translations of the others.

A translation context (prepare_ns2_seed.translation_context) names one chain and one translator, so a new one starts an empty
cache and every player translates all 42,959 variants of Ocarina of Time again. When a change is proven to touch only shaders
that contain one instruction, CARRY says so, and carry_unchanged fills the new cache from the old one with every other
variant: only those with the instruction are translated again.

A CARRY row is a measured fact, never a guess: both translators answered every request of the game's corpus
(keep/tools/xlate-rebuild/replay_ns2.py) and every output that differs is of a shader with the instruction. It holds for
exactly the two programs it names (their code, prepare_ns2_seed.code_sha256); any other pair translates everything.
"""
import concurrent.futures
import json
import os
from pathlib import Path
import re
import shutil

CARRY = (
    # VOTEU (0x886) writes its uniform predicate, patch 0034 (PR #2640), measured 2026-12-25: 42,959 variants, 393 differ,
    # 758 contain the instruction, none differs without it.
    dict(from_chain='oot-native-v28-mesh-primitive-blocks',
         from_code='fc53f9da008eb9ea116a6350a6c9467e148c3dc288bbc698a1903c4ed0260fa0',
         to_chain='oot-native-v30-voteu-uniform-predicate',
         to_code='463b1d64b81f78d9621808178ced41d1094625d54dc17ae97e641b7fa97a42fa', opcode=0x886),
)
SHARED = ('_b.metal', '.res.json', '.code')   # the same bytes under both chains; the reflection (_b.json) names its chain


def has_opcode(code, opcode):
    """Whether an Ampere shader has the instruction: 16 bytes each, the operation in the low 12 bits. The header's and the
    data's words are looked at too, so a chance match is translated again; one is never missed."""
    low, high = opcode & 0xff, opcode >> 8
    return any(code[i] == low and code[i + 1] & 0xf == high for i in range(0, len(code) - 15, 16))


def link(source, target):
    try:
        os.link(source, target)
    except OSError:   # another volume, or one without hard links
        shutil.copy2(source, target)


def carry_index(index, new, row):
    """One shader's index and the files of its variants that stay as they are, into the folder new: (kept, left out)."""
    old = index.parent
    try:
        entries = json.loads(index.read_text())
    except (OSError, ValueError):
        return 0, 0
    was, now = re.compile(rb'("chain": ?")' + re.escape(row['from_chain'].encode()) + b'"'), row['to_chain'].encode()   # the runtime writes no space
    kept = []
    for entry in entries:
        name = entry['variant']
        try:
            code, reflection = (old / f'{name}.code').read_bytes(), (old / f'{name}_b.json').read_bytes()
        except OSError:
            continue
        if has_opcode(code, row['opcode']) or len(was.findall(reflection)) != 1 or not all((old / (name + s)).is_file() for s in SHARED):
            continue
        for suffix in SHARED:
            link(old / (name + suffix), new / (name + suffix))
        (new / f'{name}_b.json').write_bytes(was.sub(lambda m: m[1] + now + b'"', reflection))
        kept.append(entry)
    if kept:   # written last: an index never names a file that is not there
        (new / index.name).write_text(json.dumps(kept, sort_keys=True, separators=(',', ':'), ensure_ascii=False))
    return len(kept), len(entries) - len(kept)


def carry_unchanged(root, context_of, chain, code, depth_mode, rows=CARRY):
    """The cache folder of this chain and translator does not exist yet: fill it from the one a CARRY row names. context_of
    (chain, code, depth mode) names a folder. Returns (kept, left to translate), or None when there is nothing to carry."""
    root = Path(root)
    new = root / context_of(chain, code, depth_mode)
    for row in rows:
        old = root / context_of(row['from_chain'], row['from_code'], depth_mode)
        if (row['to_chain'], row['to_code']) != (chain, code) or new.exists() or not old.is_dir():
            continue
        partial = root / f'.{new.name}.partial'   # renamed when complete: an interrupted run starts over
        shutil.rmtree(partial, ignore_errors=True)
        partial.mkdir()
        with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
            done = list(pool.map(lambda index: carry_index(index, partial, row), old.glob('*.variants'), chunksize=128))
        partial.rename(new)
        return sum(k for k, _ in done), sum(n for _, n in done)
    return None
