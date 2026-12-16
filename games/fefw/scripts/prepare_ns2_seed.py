#!/usr/bin/env python3
"""Prepare Fire Emblem: Fortune's Weave's shader seed (games/fefw/build.py; OoT offline parity):
the same folder format (build/shader-seed/<version>: *.variants, *_b.metal, *_b.json,
shader-keys.json, game-shader-keys.json, pso_title.tsv, pso_manifest.tsv, seed-manifest.json)
that step_shader_libs, c1_bounds, pool-sources-list, pipeline-archive, and seed_image consume.

scripts/ns2_shader_corpus.py extracts every NVN2 shader across Shaders/*.bfsha.zst,
Effect/*.ptcl.zst, Layout/*.arc.zst, and extracted modules. fefw-native's `seed-shaders` mode
translates each through the runtime itself (`totk_rt_variant`) for the default bind state and
every bind state named in assets/shader_list.tsv. Cached translations under
build/ns2-seed-cache/<version>/<translation_context> are reused across builds.

The output is game-derived data and belongs in the work folder, never in the repo.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
from prepare_shader_seed import CHAIN, record_verified, shader_key_scope  # noqa: E402
from ns2_shader_corpus import CORPUS_MAGIC, KEY_RULE, list_key_rule, shader_key  # noqa: E402

VARIANTS = re.compile(r'^[0-9a-f]{64}\.variants$')
VARIANT = re.compile(r'^[0-9a-f]{64}-[0-9a-f]{12}$')
MH_MAGIC_64, LC_SEGMENT_64, LC_CODE_SIGNATURE = 0xfeedfacf, 0x19, 0x1d
GENERATED = {'shader-keys.json', 'pso_title.tsv', 'pso_manifest.tsv'}
IDENTITY = 'game-shader-keys.json'


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def code_sha256(path):
    """SHA-256 of a thin 64-bit Mach-O's code up to its code signature, signature sizes zeroed."""
    data = bytearray(Path(path).read_bytes())
    whole = hashlib.sha256(bytes(data)).hexdigest()
    if len(data) < 32 or struct.unpack_from('<I', data, 0)[0] != MH_MAGIC_64:
        return whole
    ncmds, sizeofcmds = struct.unpack_from('<II', data, 16)
    at, end, sig = 32, 32 + sizeofcmds, None
    for _ in range(ncmds):
        if at + 8 > end:
            return whole
        cmd, size = struct.unpack_from('<II', data, at)
        if size < 8 or at + size > end:
            return whole
        if cmd == LC_SEGMENT_64 and data[at + 8:at + 24].rstrip(b'\0') == b'__LINKEDIT':
            struct.pack_into('<Q', data, at + 32, 0)
            struct.pack_into('<Q', data, at + 48, 0)
        elif cmd == LC_CODE_SIGNATURE:
            sig = struct.unpack_from('<I', data, at + 8)[0]
            struct.pack_into('<I', data, at + 12, 0)
        at += size
    if sig is None or sig > len(data):
        return whole
    return hashlib.sha256(bytes(data[:sig])).hexdigest()


def translation_context(translator, depth_mode):
    """Cache identity: chain, device depth mode, and translator code digest (SPIRV-Cross runs in-process)."""
    inputs = dict(
        schema=4,
        chain=CHAIN,
        depth_mode=depth_mode,
        translator_code_sha256=code_sha256(translator),
    )
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def legacy_translation_context(translator, depth_mode):
    inputs = dict(
        schema=3,
        chain=CHAIN,
        depth_mode=depth_mode,
        translator_sha256=sha256(translator),
    )
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def adopt_legacy_cache(root, translator, depth_mode, candidates=()):
    """Rename a schema-3 cache folder of the same translator code into the schema-4 folder when present."""
    want, code = translation_context(translator, depth_mode), code_sha256(translator)
    if not root.is_dir() or (root / want).exists():
        return None
    for program in candidates:
        if program.is_file() and code_sha256(program) == code:
            old = root / legacy_translation_context(program, depth_mode)
            if old.is_dir():
                old.rename(root / want)
                return old
    for folder in root.iterdir():
        tool = folder / 'tool/build/shader-service/fefw_xlate'
        if folder.is_dir() and tool.is_file() and code_sha256(tool) == code and folder.name == legacy_translation_context(tool, depth_mode):
            folder.rename(root / want)
            return folder
    return None


def run(cmd, log, env=None):
    with open(log, 'w') as out:
        r = subprocess.run([str(c) for c in cmd], stdout=out, stderr=subprocess.STDOUT, env=env)
    if r.returncode:
        raise SystemExit(f'{Path(str(cmd[0])).name} failed ({r.returncode}); see {log}')


def parallel_sha256(paths, jobs=None):
    import concurrent.futures
    with concurrent.futures.ThreadPoolExecutor(jobs or min(16, (os.cpu_count() or 4) * 2)) as pool:
        return dict(zip((p.name for p in paths), pool.map(sha256, paths)))


def publish_digests(paths, seed, hash_all):
    known = {}
    try:
        record = json.loads(seed.with_name(seed.name + '.verified.json').read_text())
        if record.get('schema') == 1 and isinstance(record.get('files'), dict):
            known = record['files']
    except (OSError, ValueError):
        pass
    out, todo = {}, []
    for path in paths:
        entry = known.get(path.name)
        try:
            st = path.stat()
        except OSError:
            todo.append(path)
            continue
        if isinstance(entry, list) and len(entry) == 6 and entry[:4] == [st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns]:
            out[path.name] = entry[5]
        else:
            todo.append(path)
    out.update(hash_all(todo))
    return out, len(todo)


def write_identity(folder, identity):
    path, text = folder / IDENTITY, json.dumps(identity, separators=(',', ':')) + '\n'
    if not path.is_file() or path.read_text() != text:
        path.write_text(text)


def new_staging(out):
    """The empty folder <out>.partial a seed is put together in. What an interrupted run left there is moved aside first
    and deleted in the background: deleting it in place can leave the folder behind (Finder puts a .DS_Store back while
    it is emptied), and the new one could then not be made (2026-12-15: an update stopped here after 10 minutes)."""
    staging = out.with_name(out.name + '.partial')
    if staging.exists() or staging.is_symlink():
        aside = staging.with_name(f'.{out.name}.old-{os.getpid()}-{time.time_ns()}')
        staging.rename(aside)
        subprocess.Popen(['/bin/rm', '-rf', str(aside)], start_new_session=True)
    staging.mkdir(parents=True)
    return staging


def seed_unchanged(out, files, inputs):
    try:
        old = json.loads((out / 'seed-manifest.json').read_text())
        if old.get('inputs') != inputs:
            return False
        names = set(old.get('files', {}))
        if not set(files) <= names or not names - set(files) <= GENERATED:
            return False

        def same(item):
            name, src = item
            a, b = (out / name).stat(), src.stat()
            return (a.st_dev, a.st_ino) == (b.st_dev, b.st_ino)

        import concurrent.futures
        with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
            return all(pool.map(same, files.items(), chunksize=512))
    except (OSError, ValueError, AttributeError):
        return False


def seed_files(cache, verified=None):
    """Gather translated shader variants and validate their chain/key metadata against CHAIN."""
    files, checks, indexes = {}, [], {}

    def one(index):
        try:
            entries = json.loads(index.read_text())
        except (OSError, ValueError):
            return None
        kept, found = [], []
        for entry in entries if isinstance(entries, list) else []:
            name = entry.get('variant') if isinstance(entry, dict) else None
            if not isinstance(name, str) or not VARIANT.match(name):
                continue
            if name[:64] != index.stem:
                raise ValueError(f'seed index refers to another shader: {index}')
            if verified is not None and name not in verified:
                continue
            metal, refl = cache / f'{name}_b.metal', cache / f'{name}_b.json'
            if metal.is_file() and metal.stat().st_size and refl.is_file():
                found.append((name, metal, refl))
                kept.append(entry)
        return entries, kept, found

    import concurrent.futures
    candidates = sorted(p for p in cache.glob('*.variants') if VARIANTS.match(p.name))
    with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
        results = list(pool.map(one, candidates, chunksize=256))
    for index, result in zip(candidates, results):
        if result is None:
            continue
        entries, kept, found = result
        for name, metal, refl in found:
            checks.append((name, refl))
            files[metal.name], files[refl.name] = metal, refl
        if kept:
            files[index.name] = index
            if verified is not None and len(kept) != len(entries):
                indexes[index.name] = kept

    def check(item):
        name, refl = item
        reflection = json.loads(refl.read_text())
        if reflection.get('chain') != CHAIN or reflection.get('key') != name + '_b' or not reflection.get('entry'):
            raise ValueError(f'invalid seed reflection: {refl}')

    with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
        for _ in pool.map(check, checks, chunksize=256):
            pass
    return (files, indexes) if verified is not None else files


def corpus_inventory(path):
    """Read NS2SHC01 corpus records directly and return key -> {stage, source}."""
    inventory = {}
    with Path(path).open('rb') as stream:
        header = stream.read(12)
        if len(header) != 12 or header[:8] != CORPUS_MAGIC:
            raise ValueError('invalid shader corpus')
        count, = struct.unpack('<I', header[8:])
        for _ in range(count):
            st, cn, kn, ln = struct.unpack('<IIIH', stream.read(14))
            label = stream.read(ln).decode()
            control, code = stream.read(cn), stream.read(kn)
            if len(control) != cn or len(code) != kn:
                raise ValueError('truncated shader corpus')
            key = shader_key(control, code)
            if key in inventory:
                raise ValueError('duplicate shader in corpus: ' + key)
            inventory[key] = dict(stage=st, source=label)
        if stream.read(1) or not count:
            raise ValueError('empty corpus or trailing bytes')
    return inventory


def corpus_subset(path, keys, out):
    """Write a subset NS2SHC01 corpus containing only the requested shader keys."""
    records = []
    with Path(path).open('rb') as stream:
        header = stream.read(12)
        if len(header) != 12 or header[:8] != CORPUS_MAGIC:
            raise ValueError('invalid shader corpus')
        count, = struct.unpack('<I', header[8:])
        for _ in range(count):
            head = stream.read(14)
            st, cn, kn, ln = struct.unpack('<IIIH', head)
            label, control, code = stream.read(ln), stream.read(cn), stream.read(kn)
            if len(control) != cn or len(code) != kn:
                raise ValueError('truncated shader corpus')
            if shader_key(control, code) in keys:
                records.append(head + label + control + code)
    if not records:
        raise ValueError('none of the --only shaders is in the corpus')
    out = Path(out)
    out.write_bytes(CORPUS_MAGIC + struct.pack('<I', len(records)) + b''.join(records))
    return len(records)


def only_keys(path):
    keys = {line.strip() for line in Path(path).read_text().splitlines() if line.strip()}
    bad = [k for k in keys if not re.fullmatch('[0-9a-f]{64}', k)]
    if bad or not keys:
        raise ValueError(f'{path}: not a list of shader keys' + (f' ({bad[0]})' if bad else ' (empty)'))
    return keys


def require_complete(inventory, keys, done, listed=None):
    expected = {k for k, v in inventory.items() if v.get('stage') != 2}
    missing = sorted(expected - set(keys))
    if missing or not done or int(done.group(1)) != len(expected) or int(done.group(2)) != len(expected):
        raise ValueError(f'incomplete shader seed: {len(expected) - len(missing)}/{len(expected)} keys; '
                         f'{len(missing)} missing (including skipped stages)')
    if listed and listed.group(1) != listed.group(2):
        print(f'[RED] the shader list: {listed.group(1)} of {listed.group(2)} bind states translated; the rest are left out of the warm-up', flush=True)


def _stage_tool(dst, src):
    """Copy a binary into place under an isolated native dir without overwriting a mapped file in place."""
    if not dst.is_file() or sha256(dst) != sha256(src):
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.unlink(missing_ok=True)
        shutil.copy2(src, dst)
        os.chmod(dst, 0o755)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--version', required=True, help='the game folder name (fefw)')
    p.add_argument('--depth-mode', choices=('minus-w', 'zero'), required=True, help="the game's observed NVN device depth mode")
    p.add_argument('--binary', type=Path, required=True, help="the game's binary (build/fefw-native)")
    p.add_argument('--list', type=Path, help="the game's shared shader list")
    p.add_argument('--jobs', type=int, default=min(16, os.cpu_count() or 8), help='bounded translation concurrency')
    p.add_argument('--output', type=Path, help='default build/shader-seed/<version>')
    p.add_argument('--logs', type=Path, default=Path('logs'))
    p.add_argument('--only', type=Path, help='translate only these shaders (one 64-hex key per line)')
    a = p.parse_args()
    if not 1 <= a.jobs <= 32:
        p.error('--jobs must be between 1 and 32')
    a.binary = a.binary.resolve()
    v = a.version
    out = a.output or Path(f'build/shader-seed/{v}')
    romfs, elf = Path(f'extracted/{v}/romfs'), Path(f'extracted/{v}/elf')
    corpus, cache = Path(f'build/ns2-corpus/{v}.bin'), Path(f'build/ns2-seed-cache/{v}')
    a.logs.mkdir(parents=True, exist_ok=True)
    t0 = time.time()
    romfs_sha = json.loads((romfs / 'index.json').read_text())['romfs_sha256']
    if a.list and list_key_rule(a.list) != KEY_RULE:
        raise SystemExit(f'{a.list}: names its shaders by key rule {list_key_rule(a.list) or "(none said)"}, the seed by {KEY_RULE}: '
                         'move it with ns2_rekey.py --apply first')

    stamp = corpus.with_suffix('.json')
    all_keys = corpus.with_suffix('.keys.json')
    want = {'romfs_sha256': romfs_sha, 'modules': {e.name: sha256(e) for e in sorted(elf.glob('*.elf'))},
            'tool': sha256(Path(__file__).resolve().parent / 'ns2_shader_corpus.py'), 'list': sha256(a.list) if a.list else None}
    addons = sorted(p.parent for p in Path(f'extracted/{v}/aoc').glob('*/index.json'))
    if addons:
        want['addons'] = {p.name: json.loads((p / 'index.json').read_text())['romfs_sha256'] for p in addons}
    if not corpus.is_file() or not all_keys.is_file() or not stamp.is_file() or json.loads(stamp.read_text()) != want:
        corpus.parent.mkdir(parents=True, exist_ok=True)
        run([sys.executable, Path(__file__).resolve().parent / 'ns2_shader_corpus.py', '--romfs', romfs,
             *[x for p in addons for x in ('--extra-romfs', p)], '--modules', *sorted(elf.glob('*.elf')),
             '--out', corpus, '--jobs', a.jobs, '--all-keys', all_keys],
            a.logs / f'ns2-corpus-{v}.log')
        stamp.write_text(json.dumps(want))

    full_corpus, seed_list = corpus, a.list
    only = only_keys(a.only) if a.only else None
    if only:
        corpus = corpus.with_name(f'{v}-only.bin')
        print(f'quick seed: {corpus_subset(full_corpus, only, corpus)} of the {len(only)} shaders asked for are in the corpus', flush=True)
        if a.list:
            from shader_list import ShaderList
            seed_list = corpus.with_name(f'{v}-only-list.tsv')
            ShaderList.load(a.list).only(only).save(seed_list)

    prebuilt = Path('prebuilt/macos-arm64/fefw_xlate')
    context = translation_context(prebuilt, a.depth_mode)
    service_legacy = Path('build/shader-service/fefw_xlate')
    adopted = adopt_legacy_cache(cache, prebuilt, a.depth_mode, (service_legacy, prebuilt))
    if adopted:
        print(f'translation cache {adopted.name[:12]} taken over as {context[:12]}: the same translator code; '
              'nothing is translated again', flush=True)
    cache = cache / context
    cache.mkdir(parents=True, exist_ok=True)
    native = cache / 'tool/build'
    _stage_tool(native / 'shader-service/fefw_xlate', prebuilt)

    log = a.logs / f'ns2-seed-{v}.log'
    sys.path.insert(0, str(Path(__file__).resolve().parent / 'dev'))
    from game_slot import GameSlot
    os.environ.setdefault('TOTK_GAME_SLOT_DIR', str(Path.home() / 'Library/Application Support/MacNativeGames/TOTK/game-slot'))
    env = {k: value for k, value in os.environ.items() if k not in ('TOTK_SHADER_XLATE', 'TOTK_SHADER_DEBUGMODE')}
    verified_list = (cache / 'verified.txt').resolve()
    verified_list.unlink(missing_ok=True)
    env.update(TOTK_SHADER_CACHE=str(cache.resolve()), TOTK_SEED_DEPTH_MODE=a.depth_mode,
               TOTK_NATIVE_DIR=str(native.resolve()), TOTK_SHADER_SEED='off', TOTK_RT_BG_WORKERS=str(a.jobs),
               TOTK_SHADER_SERVICE='native', TOTK_SEED_VERIFY='1', TOTK_SEED_VERIFIED_OUT=str(verified_list))
    with GameSlot(owner='build', purpose=f'{v}: complete offline shader translation', expect_seconds=1200) as slot:
        with log.open('w') as output:
            result = slot.popen([str(a.binary), f'rewritten/{v}', 'seed-shaders', str(corpus),
                                 *([str(seed_list)] if seed_list else [])], env=env, stdout=output, stderr=subprocess.STDOUT).wait()
        if result:
            raise SystemExit(f'seed-shaders failed ({result}); see {log}')
    text = log.read_text(errors='replace')
    done = re.search(r'\[seed\] done in \d+ s: (\d+) of (\d+) shaders', text)
    listed = re.search(r"the shader list's bind states: (\d+) of (\d+) translated", text)
    if not done:
        raise SystemExit(f'the seed did not finish; see {log}')
    if not verified_list.is_file():
        raise SystemExit(f'the seed run wrote no {verified_list.name}; see {log}')
    checked = re.search(r'\[seed\] requests checked: (\d+) variants for this runtime, (\d+) cached ones kept, (\d+) made again', text)
    if checked:
        print(f'translations: {checked.group(2)} kept for this runtime\'s requests, {checked.group(3)} made again '
              f'(another request), {int(checked.group(1)) - int(checked.group(2))} made in all', flush=True)

    files, indexes = seed_files(cache, set(verified_list.read_text().split()))
    keys = sorted(n[:-len('.variants')] for n in files if n.endswith('.variants'))
    inventory = corpus_inventory(corpus)
    expected = {k for k, info in inventory.items() if info.get('stage') != 2}
    missing = {k: inventory[k] for k in sorted(expected - set(keys))}
    (a.logs / f'ns2-seed-{v}-missing.json').write_text(json.dumps(missing, indent=2) + '\n')
    require_complete(inventory, keys, done, listed)
    shaders = sum(n.endswith('_b.metal') for n in files)
    here = Path(__file__).resolve().parent
    inputs = dict(chain=CHAIN, shader_key_rule=KEY_RULE, version=v, source_romfs_sha256=romfs_sha, translation_context_sha256=context,
                  nvn_depth_mode=a.depth_mode, translator_sha256=sha256(prebuilt), translator_code_sha256=code_sha256(prebuilt),
                  shader_list_sha256=sha256(a.list) if a.list else None, corpus_sha256=sha256(corpus),
                  scripts_sha256={n: sha256(here / n) for n in ('prepare_ns2_seed.py', 'prepare_shader_seed.py', 'shader_list.py')},
                  only_sha256=sha256(a.only) if only else None)
    identity = shader_key_scope(json.loads(all_keys.read_text()), v, romfs_sha)
    if not set(keys) <= set(identity['keys']):
        raise SystemExit(f'{len(set(keys) - set(identity["keys"]))} translated shaders are not among the game\'s {len(identity["keys"])}')
    if not indexes and seed_unchanged(out, files, inputs):
        write_identity(out, identity)
        print(f'seed unchanged: its {len(files)} translation files are the ones published, from the same inputs; '
              'kept as it is (no new links, digests or manifest)', flush=True)
        return
    staging = new_staging(out)
    for name, src in files.items():
        if name in indexes:
            (staging / name).write_text(json.dumps(indexes[name], sort_keys=True, separators=(',', ':'), ensure_ascii=False))
            continue
        os.link(src, staging / name) if src.stat().st_dev == staging.stat().st_dev else shutil.copy2(src, staging / name)
    scope = shader_key_scope(sorted(corpus_inventory(full_corpus)) if only else keys, v, romfs_sha)
    (staging / 'shader-keys.json').write_text(json.dumps(scope, separators=(',', ':')) + '\n')
    if a.list:
        from shader_list import EXPORT, ShaderList, list_name
        lst = ShaderList.load(a.list)
        title, counts_t = lst.resolve(staging, 't')
        rest, counts_m = lst.resolve(staging, 'm', given=title)
        for name, rows, counts in (('pso_title.tsv', title, counts_t), ('pso_manifest.tsv', rest, counts_m)):
            (staging / name).write_text(EXPORT.format(list_name(a.list)) + ''.join('\t'.join(row) + '\n' for row in rows))
            print(f'{name}: {len(rows)} warm rows; left out {counts["other"]} of other versions, {counts["missing"]} the seed cannot build, '
                  f'{counts["renamed"]} renamed to the seed\'s variants', flush=True)
    else:
        (staging / 'pso_manifest.tsv').write_text('# NS2 startup shaders; render pipelines come from the shared list.\n')
    report = dict(schema=1, chain=CHAIN, shader_key_rule=KEY_RULE, version=v, game=v, source_romfs_sha256=romfs_sha,
                  translation_context_sha256=context, nvn_depth_mode=a.depth_mode,
                  runtime_sha256=sha256(a.binary), translator_sha256=sha256(prebuilt), translator_code_sha256=code_sha256(prebuilt),
                  shader_list_sha256=sha256(a.list) if a.list else None,
                  corpus_sha256=sha256(corpus), corpus_inputs=want, all_default=True,
                  only=len(only) if only else None,
                  stages={str(st): sum(x['stage'] == st for x in inventory.values()) for st in range(6)},
                  preparation_sha256=sha256(Path(__file__).resolve()), shaders=shaders,
                  corpus_shaders=int(done.group(2)), translated_default=int(done.group(1)),
                  listed_variants=int(listed.group(1)) if listed else 0, listed_asked=int(listed.group(2)) if listed else 0,
                  seconds=round(time.time() - t0, 1), inputs=inputs, files={})
    report['files'], read = publish_digests(sorted(staging.iterdir()), out, parallel_sha256)
    print(f'seed files: {len(report["files"])}, {read} read again (the rest kept the digest of the last seed)', flush=True)
    (staging / 'seed-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    write_identity(staging, identity)
    old = out.with_name(f'.{out.name}.old-{os.getpid()}-{time.time_ns()}')
    if out.exists():
        out.rename(old)
    try:
        staging.rename(out)
    except OSError:
        if old.exists():
            old.rename(out)
        raise
    if old.exists():
        subprocess.Popen(['/bin/rm', '-rf', str(old)], start_new_session=True)
    record_verified(out, report['files'])
    print(json.dumps({k: report[k] for k in ('version', 'shaders', 'corpus_shaders', 'translated_default',
                                             'listed_variants', 'listed_asked', 'seconds')}))


if __name__ == '__main__':
    main()
