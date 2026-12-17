#!/usr/bin/env python3
"""Prepare a Switch 2 game's shader seed for its app (build_app.py; docs/ns2-port.md): the same folder Tears of the
Kingdom's prepare_shader_seed.py writes (build/shader-seed/<version>: *.variants, *_b.metal, *_b.json, shader-keys.json,
seed-manifest.json), so the app's shader steps take it as they are (step_shader_libs, shader_bundle, resolve_lists,
mac_pipelines).

A Switch 2 game's shaders are not BNSH files in Shader/ packages: scripts/ns2_shader_corpus.py finds every one the game
ships (its modules, LINKDATA, and of its RDB data files' 130,000 shaders those the shared list names: the ones the game
was seen to load) and the game binary's seed-shaders mode translates each through the
runtime itself (totk_rt_variant), so keys and variant names are the runtime's own: the default bind state for every
shader, and every bind state the game's shared shader list (games/<game>/assets/shader_list.tsv) names, with the answers
a build gives that row. The translations go into a cache kept in the work folder (build/ns2-seed-cache/<version>), so
a rebuild translates only what changed; the seed is that cache's translations, checked and listed in its manifest.

The output is game-derived data: it belongs in the work folder, never in the repository.

  prepare_ns2_seed.py --version pkp --depth-mode zero --binary build/totk-native-pkp --list ../pokopia/assets/shader_list.tsv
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
from prepare_shader_seed import CHAIN, shader_key_scope, record_verified   # noqa: E402
from ns2_shader_corpus import KEY_RULE, corpus_rule, corpus_stages, list_key_rule   # noqa: E402  (the key rule the seed's keys are made with; update_runtime.py checks it)

VARIANTS = re.compile(r'^[0-9a-f]{64}\.variants$')
VARIANT = re.compile(r'^[0-9a-f]{64}-[0-9a-f]{12}$')


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


MH_MAGIC_64, LC_SEGMENT_64, LC_CODE_SIGNATURE = 0xfeedfacf, 0x19, 0x1d


def code_sha256(path):
    """SHA-256 of a program's code, the same whatever signed it: a thin 64-bit Mach-O up to its code signature, with the
    three sizes the signature sets zeroed (__LINKEDIT's vmsize and filesize, LC_CODE_SIGNATURE's datasize). MNG Launcher
    ships this repository's translator signed with a Developer ID, whose signature carries a time stamp, so every release
    is another file of the same code (2026-11-18: 9845718d ad-hoc here, 1113882b in the Launcher's 1.0.7 source; the
    11-11 translator signed three times on 11-13: d9f3d149, 3f116d35, eb92d16e). Hashed whole, that made a Launcher build
    and a command-line build of one work folder translate all 42,848 shaders again for each other, and every code update
    do it for players. Anything else (no signature, another format) is hashed whole."""
    data = bytearray(Path(path).read_bytes())
    if len(data) < 32 or struct.unpack_from('<I', data, 0)[0] != MH_MAGIC_64:
        return hashlib.sha256(data).hexdigest()
    ncmds, sizeofcmds = struct.unpack_from('<II', data, 16)
    at, end, sig = 32, 32 + sizeofcmds, None
    for _ in range(ncmds):
        if at + 8 > end:
            return hashlib.sha256(data).hexdigest()
        cmd, size = struct.unpack_from('<II', data, at)
        if size < 8 or at + size > end:
            return hashlib.sha256(data).hexdigest()
        if cmd == LC_SEGMENT_64 and data[at + 8:at + 24].rstrip(b'\0') == b'__LINKEDIT':
            struct.pack_into('<Q', data, at + 32, 0)   # vmsize
            struct.pack_into('<Q', data, at + 48, 0)   # filesize
        elif cmd == LC_CODE_SIGNATURE:
            sig = struct.unpack_from('<I', data, at + 8)[0]
            struct.pack_into('<I', data, at + 12, 0)   # datasize
        at += size
    if sig is None or sig > len(data):
        return hashlib.sha256(Path(path).read_bytes()).hexdigest()
    return hashlib.sha256(bytes(data[:sig])).hexdigest()


def translation_context(translator, depth_mode, spirv_cross=None):
    """The cache folder: what decides every translation at once, the chain, the device depth mode, the translator and the
    spirv-cross it runs (build/spirv-cross/spirv-cross; the runtime passes its path, totk_shader_rt.m service_start). Not the
    runtime that makes the requests: each translation keeps the request it was made from (totk_shader_rt.m variant_request,
    its index entry's "request"), and a seed run of another runtime keeps those it would ask for the same way and makes only
    the others again (TOTK_SEED_VERIFY, seed_verified; user 2026-11-11: "如何让 快速更新 不要这么容易失效"). Until then the
    whole runtime binary counted, and every runtime change translated every shader again.

    The shader/bind-state key alone does not describe device depth mode. The old unversioned seed cache kept vertex
    shaders made with near=0 after the runtime was corrected to NVN's near=-w default.
    The translator is its code (code_sha256), not its file: another signature is the same translator (schema 3, 2026-11-18).
    """
    inputs = dict(schema=3, chain=CHAIN, depth_mode=depth_mode, translator_code_sha256=code_sha256(translator),
                  spirv_cross_sha256=sha256(spirv_cross) if spirv_cross and Path(spirv_cross).is_file() else None)
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def legacy_translation_context(translator, depth_mode, spirv_cross=None):
    """translation_context before 2026-11-18 (schema 2: the translator's whole file), to recognise caches made then."""
    inputs = dict(schema=2, chain=CHAIN, depth_mode=depth_mode, translator_sha256=sha256(translator),
                  spirv_cross_sha256=sha256(spirv_cross) if spirv_cross and Path(spirv_cross).is_file() else None)
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def adopt_legacy_cache(root, translator, depth_mode, spirv_cross, candidates):
    """The cache folder of translation_context(translator) does not exist yet: take over the one made before schema 3 by
    one of `candidates` (the program the last run translated with, build/shader-service/totk_xlate before it is replaced,
    and this one) when it is the same code, so the change to code identity and a new signature translate nothing again.
    Returns the folder taken over, or None."""
    want, code = translation_context(translator, depth_mode, spirv_cross), code_sha256(translator)
    if not root.is_dir() or (root / want).exists():
        return None
    for program in candidates:
        if program.is_file() and code_sha256(program) == code:
            old = root / legacy_translation_context(program, depth_mode, spirv_cross)
            if old.is_dir():
                old.rename(root / want)
                return old
    return None


def run(cmd, log, env=None):
    with open(log, 'w') as out:
        r = subprocess.run([str(c) for c in cmd], stdout=out, stderr=subprocess.STDOUT, env=env)
    if r.returncode:
        raise SystemExit(f'{Path(str(cmd[0])).name} failed ({r.returncode}); see {log}')


def publish_digests(paths, seed, hash_all):
    """name -> SHA-256 of the seed about to be published, and how many files were read for it. A file that is still the
    cache file the last published seed had (same device, inode, size and modification time in that seed's .verified.json,
    record_verified) keeps the digest recorded then; every other one is read (hash_all). The change time is not compared:
    linking a cache file into the new seed changes its inode's. A translation made again is a new file, and an index this
    run writes is new too (user 2026-11-11 "极速更新": hashing all 250,000 files took 3 minutes of every update)."""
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



def parallel_sha256(paths):
    """name -> sha256 of every path, on all cores."""
    import concurrent.futures
    with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
        return dict(zip((p.name for p in paths), pool.map(sha256, paths)))


GENERATED = {'shader-keys.json', 'pso_title.tsv', 'pso_manifest.tsv'}   # written by the publish itself, from the inputs
# Every shader the game ships (the corpus finds them all and keeps only those the list names), as shader_key_scope writes
# it: which shaders are this game's, whatever this seed translated (shader-keys.json names only those). The shader merge
# (games/totk/scripts/collect_shaders.py) reads it, so a row naming a shader outside it is never this game's (user
# 2026-11-12: every game's shaders apart; Pokopia's seed named 8,291 of its 131,090 shaders). Not in the manifest: the
# runtime takes the manifest's files only by its own names (totk_shader_seed.h) and never reads this one.
IDENTITY = 'game-shader-keys.json'


def write_identity(folder, identity):
    """The game's shader keys into folder/IDENTITY, written only when they changed (the shader data bundle is signed again
    when a file of the seed folder changes, build_app.shader_bundle)."""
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
    """Whether the published seed already is this one: made from the same inputs (translator, chain, depth mode, game
    files, shader list, corpus and the scripts that write it), and every translation and index file is the very file it has
    (same device and inode: a translation made again, or an index this run writes, is another file). Then it is kept as it
    is, without new links, digests or manifest, so the shader data bundle made from it is kept too (user 2026-11-11 "极速
    更新": publishing an unchanged seed took 3 minutes, and its new manifest had the bundle signed again, 3 more)."""
    try:
        old = json.loads((out / 'seed-manifest.json').read_text())
        if old.get('inputs') != inputs:
            return False
        names = set(old.get('files', {}))
        if not set(files) <= names or not names - set(files) <= GENERATED:
            return False
        def same(item):   # two stats a file, on all cores (2026-11-16: 117 us a stat on the external disk, 34 us with 16 threads)
            name, src = item
            a, b = (out / name).stat(), src.stat()
            return (a.st_dev, a.st_ino) == (b.st_dev, b.st_ino)
        import concurrent.futures
        with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
            return all(pool.map(same, files.items(), chunksize=512))
    except (OSError, ValueError, AttributeError):
        return False


COMPUTE = 5   # ns2_shader_corpus.py stage_of
THREADGROUP_LIMIT = 32768   # bytes of threadgroup memory Metal gives a kernel; the Switch 2 has 48 KB of shared memory
THREADGROUP_ARRAY = re.compile(r'\n    threadgroup spvUnsafeArray<uint, (\d+)> \w+;')


def threadgroup_bytes(source):
    """The threadgroup memory a kernel declares (spirv-cross's declarations; the sum Metal reports)."""
    return 4 * sum(int(words) for words in THREADGROUP_ARRAY.findall(source))


def compute_rows(seed, compute):
    """'C <variant>_b' for every compute variant the seed folder holds (compute: the keys of the game's compute shaders):
    as Tears of the Kingdom's seed (prepare_shader_seed.py) lists a compute pipeline for each compute variant it makes,
    so the packaging's pipeline archive (build_app.mac_pipelines) and the warm-up before the title make them. Before
    2026-12-10 a Switch 2 seed listed none and every compute pipeline was made in play (26 in three minutes of Tears of
    the Kingdom NS2; Switch 1's seed lists 246). A kernel of more threadgroup memory than Metal allows has no pipeline on any
    Mac and is not listed: one row that cannot be built makes the whole archive step fail, and every pipeline is then made at
    the first start (2026-12-17, a movie upscaler of Tears of the Kingdom NS2 no session was seen to use: 33,536 bytes)."""
    rows = []
    for key in sorted(compute):
        index = seed / f'{key}.variants'
        if not index.is_file():
            continue
        for entry in json.loads(index.read_text()):
            name = entry.get('variant') if isinstance(entry, dict) else None
            if isinstance(name, str) and VARIANT.match(name) and (seed / f'{name}_b.metal').is_file():
                asked = threadgroup_bytes((seed / f'{name}_b.metal').read_text(errors='replace'))
                if asked > THREADGROUP_LIMIT:
                    print(f'{name}_b: {asked} bytes of threadgroup memory, Metal allows {THREADGROUP_LIMIT}: no pipeline is listed', flush=True)
                    continue
                rows.append(f'C\t{name}_b')
    return rows


def seed_files(cache, verified=None):
    """name -> path for the translations of the seed cache: each shader's index and the variants it lists; with verified
    (the variants the seed run checked against its runtime's requests or made), only those, and indexes -> the entries left
    of each shader's index (written into the seed in place of the cache's file)."""
    files, indexes = {}, {}
    # Each index and its files on all cores, put together in the indexes' order as one thread did (2026-11-16: an index read
    # took 649 us on the external disk, 73 us with 16 threads; scratch/runs/2026-11/express-speed/io-probe.log).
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
            if verified is not None and name not in verified:
                continue
            metal, refl = cache / f'{name}_b.metal', cache / f'{name}_b.json'
            if metal.is_file() and refl.is_file():
                found.append((metal, refl))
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
        for metal, refl in found:
            files[metal.name], files[refl.name] = metal, refl
        if kept:
            files[index.name] = index
            if verified is not None and len(kept) != len(entries):
                indexes[index.name] = kept
    return (files, indexes) if verified is not None else files


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--version', required=True, help='the game folder name (pkp)')
    p.add_argument('--depth-mode', choices=('minus-w', 'zero'), required=True, help="the game's observed NVN device depth mode")
    p.add_argument('--binary', type=Path, required=True, help="the game's binary (build/totk-native-<version>)")
    p.add_argument('--list', type=Path, required=True, help="the game's shared shader list")
    p.add_argument('--output', type=Path, help='default build/shader-seed/<version>')
    p.add_argument('--logs', type=Path, default=Path('logs'))
    p.add_argument('--translator', type=Path, default=Path('prebuilt/macos-arm64/totk_xlate'),
                   help="the game's shader translator (build_app.py game_translator: its own, or games/totk's)")
    a = p.parse_args()
    v = a.version
    out = a.output or Path(f'build/shader-seed/{v}')
    romfs, elf = Path(f'extracted/{v}/romfs'), Path(f'extracted/{v}/elf')
    corpus, cache = Path(f'build/ns2-corpus/{v}.bin'), Path(f'build/ns2-seed-cache/{v}')
    a.logs.mkdir(parents=True, exist_ok=True)
    t0 = time.time()
    romfs_sha = json.loads((romfs / 'index.json').read_text())['romfs_sha256']
    if list_key_rule(a.list) != KEY_RULE:   # its rows would name no shader of this seed
        raise SystemExit(f'{a.list}: names its shaders by key rule {list_key_rule(a.list) or "(none said)"}, the seed by {KEY_RULE}: '
                         'move it with ns2_rekey.py --apply first')

    stamp = corpus.with_suffix('.json')   # the corpus is made again only for other game files
    all_keys = corpus.with_suffix('.keys.json')   # every shader the game ships (IDENTITY)
    want = {'romfs_sha256': romfs_sha, 'modules': {e.name: sha256(e) for e in sorted(elf.glob('*.elf'))},
            'tool': sha256(Path(__file__).resolve().parent / 'ns2_shader_corpus.py'), 'list': sha256(a.list)}
    # The add-on packs of this build (build_app.py step_aoc_ns2): their shaders are seeded too. Named in the stamp only when
    # there are some, so a build without add-ons keeps the corpus it has.
    addons = sorted(p.parent for p in Path(f'extracted/{v}/aoc').glob('*/index.json'))
    if addons:
        want['addons'] = {p.name: json.loads((p / 'index.json').read_text())['romfs_sha256'] for p in addons}
    if not corpus.is_file() or not all_keys.is_file() or not stamp.is_file() or json.loads(stamp.read_text()) != want:
        corpus.parent.mkdir(parents=True, exist_ok=True)
        run([sys.executable, Path(__file__).resolve().parent / 'ns2_shader_corpus.py', '--romfs', romfs,
             *[x for p in addons for x in ('--extra-romfs', p)], '--modules', *sorted(elf.glob('*.elf')), '--out', corpus, '--listed', a.list, '--all-keys', all_keys],
            a.logs / f'ns2-corpus-{v}.log')
        stamp.write_text(json.dumps(want))

    service = Path('build/shader-service/totk_xlate')   # where the runtime looks for the translator (totk_shader_rt.m)
    prebuilt = a.translator   # the game's translator (build_app.py game_translator), copied to where the runtime starts it
    spirv_cross = Path('build/spirv-cross/spirv-cross')   # the one the runtime passes to the translator
    # before the service copy is replaced: it is the program the last run translated with (2026-11-18, code identity)
    adopted = adopt_legacy_cache(cache, prebuilt, a.depth_mode, spirv_cross, (service, prebuilt))
    if adopted:
        print(f'translation cache {adopted.name[:12]} taken over: the same translator code (another signature, or the cache '
              f'was named by the whole file before 2026-11-18); nothing is translated again', flush=True)
    if not service.is_file() or sha256(service) != sha256(prebuilt):
        service.parent.mkdir(parents=True, exist_ok=True)
        # A new file, never written over the old one: macOS keeps the code signature it checked for a file it ran, and a
        # program overwritten in place is then killed at launch (SIGKILL, Code Signature Invalid; 2026-11-03).
        service.unlink(missing_ok=True)
        shutil.copy2(prebuilt, service)
    context = translation_context(prebuilt, a.depth_mode, spirv_cross)
    cache = cache / context
    cache.mkdir(parents=True, exist_ok=True)
    log = a.logs / f'ns2-seed-{v}.log'
    verified_list = (cache / 'verified.txt').resolve()   # what this run checked or made (runtime_shader_seed)
    verified_list.unlink(missing_ok=True)
    run([a.binary, f'rewritten/{v}', 'seed-shaders', corpus, a.list], log,
        env=dict(os.environ, TOTK_SHADER_CACHE=str(cache.resolve()), TOTK_SEED_DEPTH_MODE=a.depth_mode,
                 TOTK_RT_BG_WORKERS=str(os.cpu_count() or 8), TOTK_SEED_VERIFY='1', TOTK_SEED_VERIFIED_OUT=str(verified_list)))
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
    shaders = sum(n.endswith('_b.metal') for n in files)
    here = Path(__file__).resolve().parent
    inputs = dict(chain=CHAIN, shader_key_rule=KEY_RULE, version=v, source_romfs_sha256=romfs_sha, translation_context_sha256=context,
                  nvn_depth_mode=a.depth_mode, translator_sha256=sha256(prebuilt), translator_code_sha256=code_sha256(prebuilt), shader_list_sha256=sha256(a.list),
                  corpus_sha256=sha256(corpus), scripts_sha256={n: sha256(here / n) for n in ('prepare_ns2_seed.py', 'prepare_shader_seed.py')})
    if corpus_rule(v) > 1:   # which of its files were read (update_runtime.py corpus_adds_shaders); the other games' seeds stay as they are
        inputs['corpus_rule'] = corpus_rule(v)
    identity = shader_key_scope(json.loads(all_keys.read_text()), v, romfs_sha)
    if not set(keys) <= set(identity['keys']):   # the seed translated only shaders the corpus found
        raise SystemExit(f'{len(set(keys) - set(identity["keys"]))} translated shaders are not among the game\'s {len(identity["keys"])}')
    if not indexes and seed_unchanged(out, files, inputs):
        write_identity(out, identity)
        print(f'seed unchanged: its {len(files)} translation files are the ones published, from the same inputs; '
              'kept as it is (no new links, digests or manifest)', flush=True)
        return
    staging = new_staging(out)
    for name, src in files.items():
        if name in indexes:   # only the variants this run checked or made
            (staging / name).write_text(json.dumps(indexes[name], sort_keys=True, separators=(',', ':'), ensure_ascii=False))
            continue
        os.link(src, staging / name) if src.stat().st_dev == staging.stat().st_dev else shutil.copy2(src, staging / name)
    scope = shader_key_scope(keys, v, romfs_sha)
    (staging / 'shader-keys.json').write_text(json.dumps(scope, separators=(',', ':')) + '\n')
    # A compute pipeline is its shader alone: one for every compute variant of the seed. A render pipeline needs the game's
    # bind state, so those come from the shared list's recorded rows (never invent descriptors).
    compute = {key for key, stage in corpus_stages(corpus).items() if stage == COMPUTE}
    rows = compute_rows(staging, compute)
    (staging / 'pso_manifest.tsv').write_text('# The seed\'s compute pipelines; render pipelines come from the shared list.\n'
                                              + ''.join(row + '\n' for row in rows))
    print(f'pso_manifest.tsv: {len(rows)} compute pipelines of the seed\'s variants', flush=True)
    report = dict(schema=1, chain=CHAIN, shader_key_rule=KEY_RULE, version=v, game=v, source_romfs_sha256=romfs_sha,
                  translation_context_sha256=context,
                  nvn_depth_mode=a.depth_mode,
                  translator_sha256=sha256(prebuilt), translator_code_sha256=code_sha256(prebuilt), shader_list_sha256=sha256(a.list),
                  preparation_sha256=sha256(Path(__file__).resolve()), shaders=shaders,
                  corpus_shaders=int(done.group(2)), translated_default=int(done.group(1)),
                  listed_variants=int(listed.group(1)) if listed else 0, listed_asked=int(listed.group(2)) if listed else 0,
                  seconds=round(time.time() - t0, 1), inputs=inputs, files={})
    report['files'], read = publish_digests(sorted(staging.iterdir()), out, parallel_sha256)
    print(f'seed files: {len(report["files"])}, {read} read again (the rest kept the digest of the last seed)', flush=True)
    (staging / 'seed-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    write_identity(staging, identity)   # after the manifest's digests: never one of its files
    # Publish first; deleting tens of thousands of old files on an external APFS volume takes minutes. The old seed
    # is entirely generated data and no longer read once its replacement is published.
    old = out.with_name(f'.{out.name}.old-{os.getpid()}-{time.time_ns()}')
    if out.exists(): out.rename(old)
    try:
        staging.rename(out)
    except OSError:
        if old.exists(): old.rename(out)
        raise
    if old.exists(): subprocess.Popen(['/bin/rm', '-rf', str(old)], start_new_session=True)
    record_verified(out, report['files'])   # the next publish keeps the digests of the files that stay (publish_digests)
    print(json.dumps({k: report[k] for k in ('version', 'shaders', 'corpus_shaders', 'translated_default',
                                             'listed_variants', 'listed_asked', 'seconds')}))


if __name__ == '__main__':
    main()
