#!/usr/bin/env python3
"""Prepare a Switch 2 game's shader seed for its app (build_app.py; docs/ns2-port.md): the same folder Tears of the
Kingdom's prepare_shader_seed.py writes (build/shader-seed/<version>: *.variants, *_b.metal, *_b.json, shader-keys.json,
seed-manifest.json), so the app's shader steps take it as they are (step_shader_libs, shader_bundle, resolve_lists,
mac_pipelines).

scripts/ns2_shader_corpus.py reads Nintendo's BNSH/BAHS/NDVE resources (OOT: Shader, Lib, Effect, Layout2Shader and Movie),
its modules and, for Koei Tecmo games, LINKDATA and the listed RDB shaders. The game's seed-shaders mode translates each through the
runtime itself (totk_rt_variant), so keys and variant names are the runtime's own: the default bind state for every
shader, and every bind state the game's shared shader list (games/<game>/assets/shader_list.tsv) names, with the answers
a build gives that row. The translations go into a cache kept in the work folder (build/ns2-seed-cache/<version>), so
a rebuild translates only what changed; the seed is that cache's translations, checked and listed in its manifest.

The output is game-derived data: it belongs in the work folder, never in the repository.

  prepare_ns2_seed.py --version oot --depth-mode minus-w --binary ../build/oot-native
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
from ns2_shader_corpus import CORPUS_MAGIC, shader_key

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


def translation_context(translator, depth_mode):
    """The cache folder: what decides every translation at once, the chain, the device depth mode and the translator (its
    spirv-cross runs inside it, TOTK_XLATE_SPIRV_CROSS=inproc). Not the runtime code that makes the requests: each
    translation keeps the request it was made from (totk_shader_rt.m variant_request, its index entry's "request"), and a
    seed run of another runtime keeps those it would ask for the same way and makes only the others again
    (TOTK_SEED_VERIFY, seed_verified; user 2026-11-11: "如何让 快速更新 不要这么容易失效"). Until then the source of the
    request functions counted, and removing a fallback for starting the translator (4b308d25) made all 42,891 translate again.
    The translator is its code (code_sha256), not its file: another signature is the same translator (schema 4, 2026-11-18).

    The shader/bind-state key alone does not describe device depth mode. The old unversioned seed cache kept vertex
    shaders made with near=0 after the runtime was corrected to NVN's near=-w default.
    """
    inputs = dict(schema=4, chain=CHAIN, depth_mode=depth_mode, translator_code_sha256=code_sha256(translator))
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def legacy_translation_context(translator, depth_mode):
    """translation_context before 2026-11-18 (schema 3: the translator's whole file), to recognise the folders and seeds
    made then (adopt_legacy_cache, games/oot/build.py seed_context_matches)."""
    inputs = dict(schema=3, chain=CHAIN, depth_mode=depth_mode, translator_sha256=sha256(translator))
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def adopt_legacy_cache(root, translator, depth_mode):
    """The cache folder of translation_context(translator) does not exist yet: take over the newest folder made before
    schema 4 by the same code, so the change to code identity (and a translator signed again) translates nothing again.
    Each folder keeps the program it translated with (tool/build/shader-service/totk_xlate); one of the same code under
    the old name of that program is renamed. Returns the folder taken over, or None."""
    want, code = translation_context(translator, depth_mode), code_sha256(translator)
    if (root / want).exists() or not root.is_dir():
        return None
    found = []
    for folder in root.iterdir():
        tool = folder / 'tool/build/shader-service/totk_xlate'
        if folder.is_dir() and tool.is_file() and code_sha256(tool) == code and folder.name == legacy_translation_context(tool, depth_mode):
            found.append(folder)
    if not found:
        return None
    best = max(found, key=lambda f: f.stat().st_mtime)
    best.rename(root / want)
    return best


def writes_uniform_vote(low, high):
    """VOTEU (0x886) with a result predicate of its own (bits 81..83, 7 = none)."""
    return low & 0xfff == 0x886 and high >> 17 & 7 != 7


# A translator change that can reach only some shaders: (the code before, the code after, whether an instruction, its two
# 64-bit words, is one the change translates in another way). carry_translations keeps the translations of every shader
# without such an instruction. An entry is a promise that the two programs give the same files for all of those: compare
# the whole game's translations of both before adding one, and say so in tools/translator_changes.json.
TRANSLATOR_CARRIES = (
    ('fc53f9da008eb9ea116a6350a6c9467e148c3dc288bbc698a1903c4ed0260fa0',
     'b5bf15da40d7537b915c5cabe6768bc8243a242acdc013668d6a916b6402a429', writes_uniform_vote),   # issue #2718
)
CACHE_FILE = re.compile(r'^([0-9a-f]{64})[-.]')   # <shader>.variants, <shader>-<bind state>_b.metal ...


def unaffected_shaders(corpus, affects):
    """The corpus shaders with no instruction the change translates in another way (Ampere: 16 bytes each)."""
    keys = set()
    with Path(corpus).open('rb') as stream:
        header = stream.read(12)
        if len(header) != 12 or header[:8] != CORPUS_MAGIC:
            raise ValueError('invalid shader corpus')
        for _ in range(struct.unpack('<I', header[8:])[0]):
            _, cn, kn, ln = struct.unpack('<IIIH', stream.read(14))
            stream.seek(ln, 1)
            control, code = stream.read(cn), stream.read(kn)
            if len(control) != cn or len(code) != kn:
                raise ValueError('truncated shader corpus')
            if not any(affects(low, high) for low, high in struct.iter_unpack('<QQ', code[:len(code) // 16 * 16])):
                keys.add(shader_key(control, code))
    return keys


def carry_translations(root, translator, depth_mode, corpus, carries=TRANSLATOR_CARRIES):
    """The cache folder of translation_context(translator) does not exist yet, and an earlier translator's does whose
    difference from this one is known (TRANSLATOR_CARRIES): start the new folder with the earlier translations the change
    cannot reach, so the seed run makes only the others. Without this a fix for 393 of Ocarina of Time's 42,848 shaders
    has every player translate all of them again. The files are linked, not copied, and the old folder stays as it is
    (the runtime writes a cache file whole, as a new one; work_prune.py removes the folder after the update). A shader
    the corpus does not hold is not carried. The folder gets its name last: an interrupted run starts over.
    Returns (the earlier folder, shaders carried, shaders left to translate), or None."""
    want, code = root / translation_context(translator, depth_mode), code_sha256(translator)
    if want.exists() or not root.is_dir():
        return None
    rules = {before: affects for before, after, affects in carries if after == code}
    found = []
    for folder in root.iterdir() if rules else ():
        tool = folder / 'tool/build/shader-service/totk_xlate'
        if folder.is_dir() and tool.is_file() and code_sha256(tool) in rules and folder.name in (
                translation_context(tool, depth_mode), legacy_translation_context(tool, depth_mode)):
            found.append(folder)
    if not found:
        return None
    best = max(found, key=lambda f: f.stat().st_mtime)
    keep = unaffected_shaders(corpus, rules[code_sha256(best / 'tool/build/shader-service/totk_xlate')])
    names, carried, left = [], set(), set()
    with os.scandir(best) as entries:
        for entry in entries:
            match = CACHE_FILE.match(entry.name)
            if match:
                (carried if match[1] in keep else left).add(match[1])
                if match[1] in keep:
                    names.append(entry.name)
    staging = new_staging(want)
    import concurrent.futures
    with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
        for _ in pool.map(lambda name: os.link(best / name, staging / name), names, chunksize=512):
            pass
    staging.rename(want)
    return best, len(carried), len(left)


def run(cmd, log, env=None):
    with open(log, 'w') as out:
        r = subprocess.run([str(c) for c in cmd], stdout=out, stderr=subprocess.STDOUT, env=env)
    if r.returncode:
        raise SystemExit(f'{Path(str(cmd[0])).name} failed ({r.returncode}); see {log}')


def parallel_sha256(paths, jobs=None):
    """name -> sha256 of every path, hashed on all cores: the seed holds 250,000 files (3 GB); one thread took 8 minutes."""
    import concurrent.futures
    with concurrent.futures.ThreadPoolExecutor(jobs or min(16, (os.cpu_count() or 4) * 2)) as pool:
        return dict(zip((p.name for p in paths), pool.map(sha256, paths)))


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


GENERATED = {'shader-keys.json', 'pso_title.tsv', 'pso_manifest.tsv'}   # written by the publish itself, from the inputs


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
        def same(item):   # 128,668 files, two stats each: on all cores (2026-11-16, 117 us a stat on the external disk)
            name, src = item
            a, b = (out / name).stat(), src.stat()
            return (a.st_dev, a.st_ino) == (b.st_dev, b.st_ino)
        import concurrent.futures
        with concurrent.futures.ThreadPoolExecutor(min(16, (os.cpu_count() or 4) * 2)) as pool:
            return all(pool.map(same, files.items(), chunksize=512))
    except (OSError, ValueError, AttributeError):
        return False


def seed_files(cache, verified=None):
    """name -> path for the translations of the seed cache: each shader's index and the variants it lists; with verified
    (the variants the seed run checked against its runtime's requests or made), only those, and indexes -> the entries left
    of each shader's index (written into the seed in place of the cache's file)."""
    files, checks, indexes = {}, [], {}
    # Each index and its files on all cores, put together in the indexes' order as one thread did: 42,848 indexes and two
    # stats each took most of a minute of every express update on the external disk (2026-11-16: 649 us for one index read
    # alone, 73 us with 16 threads; scratch/runs/2026-11/express-speed/io-probe.log).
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
    # The reflections are checked on all cores (42,845 JSON files; one thread read them for minutes).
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
    """Check the actual records, not the seed tool's (formerly filtered) queue count."""
    inventory = {}
    with path.open('rb') as stream:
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
    """The corpus records of these shaders, written to out in the same form (a quick build's seed translates only them:
    --only). Returns how many there are; a key the corpus does not hold is left out, as the full seed would have it."""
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
    """The 64-hex shader keys of an --only file, one per line."""
    keys = {line.strip() for line in Path(path).read_text().splitlines() if line.strip()}
    bad = [k for k in keys if not re.fullmatch('[0-9a-f]{64}', k)]
    if bad or not keys:
        raise ValueError(f'{path}: not a list of shader keys' + (f' ({bad[0]})' if bad else ' (empty)'))
    return keys


def require_complete(inventory, keys, done, listed=None):
    missing = sorted(inventory.keys() - set(keys))
    if missing or not done or int(done.group(1)) != len(inventory) or int(done.group(2)) != len(inventory):
        raise ValueError(f'incomplete shader seed: {len(inventory) - len(missing)}/{len(inventory)} keys; '
                         f'{len(missing)} missing (including skipped stages)')
    if listed and listed.group(1) != listed.group(2):   # a listed variant only warms up: one that fails is translated at its draw, and fails the same way there
        print(f'[RED] the shader list: {listed.group(1)} of {listed.group(2)} bind states translated; the rest are left out of the warm-up', flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--version', required=True, help='the game folder name (oot)')
    p.add_argument('--depth-mode', choices=('minus-w', 'zero'), required=True, help="the game's observed NVN device depth mode")
    p.add_argument('--binary', type=Path, required=True, help="the game's binary (build/totk-native-<version>)")
    p.add_argument('--list', type=Path, help="optional recorded bind states; OOT always extracts all resource shaders")
    p.add_argument('--jobs', type=int, default=4, help='bounded extraction/translation concurrency')
    p.add_argument('--output', type=Path, help='default build/shader-seed/<version>')
    p.add_argument('--logs', type=Path, default=Path('logs'))
    p.add_argument('--only', type=Path, help='translate only these shaders (one 64-hex key per line): a quick build\'s '
                   'seed (games/oot/build.py, the title rows\' shaders); the game translates the rest at first use')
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

    stamp = corpus.with_suffix('.json')   # the corpus is made again only for other game files
    want = {'romfs_sha256': romfs_sha, 'modules': {e.name: sha256(e) for e in sorted(elf.glob('*.elf'))},
            'tool': sha256(Path(__file__).resolve().parent / 'ns2_shader_corpus.py'), 'list': sha256(a.list) if a.list else None}
    if not corpus.is_file() or not stamp.is_file() or json.loads(stamp.read_text()) != want:
        corpus.parent.mkdir(parents=True, exist_ok=True)
        run([sys.executable, Path(__file__).resolve().parent / 'ns2_shader_corpus.py', '--romfs', romfs,
             '--modules', *sorted(elf.glob('*.elf')), '--out', corpus, '--jobs', a.jobs,
             *(['--listed', a.list] if a.list else [])], a.logs / f'ns2-corpus-{v}.log')
        stamp.write_text(json.dumps(want))

    full_corpus, seed_list = corpus, a.list
    only = only_keys(a.only) if a.only else None
    if only:   # the corpus and the list cut to these shaders; the full corpus stays as it is (its stamp), for the next build
        corpus = corpus.with_name(f'{v}-only.bin')
        print(f'quick seed: {corpus_subset(full_corpus, only, corpus)} of the {len(only)} shaders asked for are in the corpus', flush=True)
        if a.list:
            from shader_list import ShaderList
            seed_list = corpus.with_name(f'{v}-only-list.tsv')
            ShaderList.load(a.list).only(only).save(seed_list)

    prebuilt = Path('prebuilt/macos-arm64/totk_xlate')
    context = translation_context(prebuilt, a.depth_mode)
    adopted = adopt_legacy_cache(cache, prebuilt, a.depth_mode)
    if adopted:
        print(f'translation cache {adopted.name[:12]} taken over as {context[:12]}: the same translator code (another '
              f'signature, or the cache was named by the whole file before 2026-11-18); nothing is translated again', flush=True)
    carried = carry_translations(cache, prebuilt, a.depth_mode, full_corpus)
    if carried:
        print(f'translation cache {carried[0].name[:12]} carried over as {context[:12]}: the new translator changes only '
              f'some shaders; {carried[1]} kept, {carried[2]} translated again', flush=True)
    cache = cache / context
    cache.mkdir(parents=True, exist_ok=True)
    # A concurrent App package may replace the shared build/shader-service binary.
    # This preparation uses its own immutable copy, named by the translation context.
    native = cache / 'tool/build'
    service = native / 'shader-service/totk_xlate'
    if not service.is_file() or sha256(service) != sha256(prebuilt):
        service.parent.mkdir(parents=True, exist_ok=True)
        # A new file, never written over the old one: macOS keeps the code signature it checked for a file it ran, and a
        # program overwritten in place is then killed at launch (SIGKILL, Code Signature Invalid; 2026-11-03).
        service.unlink(missing_ok=True)
        shutil.copy2(prebuilt, service)
    log = a.logs / f'ns2-seed-{v}.log'
    sys.path.insert(0, str(Path(__file__).resolve().parent / 'dev'))
    from game_slot import GameSlot
    env = {k: value for k, value in os.environ.items() if k not in ('TOTK_SHADER_XLATE', 'TOTK_SHADER_DEBUGMODE')}
    verified_list = (cache / 'verified.txt').resolve()   # what this run checked or made (runtime_shader_seed)
    verified_list.unlink(missing_ok=True)
    env.update(TOTK_SHADER_CACHE=str(cache.resolve()), TOTK_SEED_DEPTH_MODE=a.depth_mode,
               TOTK_NATIVE_DIR=str(native.resolve()), TOTK_SHADER_SEED='off', TOTK_RT_BG_WORKERS=str(a.jobs),
               TOTK_SHADER_SERVICE='native', TOTK_XLATE_SPIRV_CROSS='inproc',
               TOTK_SEED_VERIFY='1', TOTK_SEED_VERIFIED_OUT=str(verified_list))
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
    missing = {k: inventory[k] for k in sorted(inventory.keys() - set(keys))}
    (a.logs / f'ns2-seed-{v}-missing.json').write_text(json.dumps(missing, indent=2) + '\n')
    require_complete(inventory, keys, done, listed)
    shaders = sum(n.endswith('_b.metal') for n in files)
    here = Path(__file__).resolve().parent
    inputs = dict(chain=CHAIN, version=v, source_romfs_sha256=romfs_sha, translation_context_sha256=context,
                  nvn_depth_mode=a.depth_mode, translator_sha256=sha256(prebuilt), translator_code_sha256=code_sha256(prebuilt),
                  shader_list_sha256=sha256(a.list) if a.list else None, corpus_sha256=sha256(corpus),
                  scripts_sha256={n: sha256(here / n) for n in ('prepare_ns2_seed.py', 'prepare_shader_seed.py', 'shader_list.py')},
                  only_sha256=sha256(a.only) if only else None)
    if not indexes and seed_unchanged(out, files, inputs):
        print(f'seed unchanged: its {len(files)} translation files are the ones published, from the same inputs; '
              'kept as it is (no new links, digests or manifest)', flush=True)
        return
    staging = new_staging(out)
    for name, src in files.items():
        if name in indexes:   # only the variants this run checked or made
            (staging / name).write_text(json.dumps(indexes[name], sort_keys=True, separators=(',', ':'), ensure_ascii=False))
            continue
        os.link(src, staging / name) if src.stat().st_dev == staging.stat().st_dev else shutil.copy2(src, staging / name)
    # every shader of the game, also the ones a quick seed leaves out: the runtime takes the scope as the game's shaders
    # (totk_rt_note_set writes a shader outside it into the player's contribution file as new)
    scope = shader_key_scope(sorted(corpus_inventory(full_corpus)) if only else keys, v, romfs_sha)
    (staging / 'shader-keys.json').write_text(json.dumps(scope, separators=(',', ':')) + '\n')
    # Unlike the shaders, a complete render-pipeline description needs the game's bind state: the warm-up lists come from
    # the shared list's recorded rows (S / C / R / B / T), each variant named as this seed serves it (shader_list.py
    # resolve, as the TOTK packaging's resolve_lists). Without a list the file only says so (never invent descriptors).
    if a.list:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from shader_list import ShaderList, EXPORT, list_name
        lst = ShaderList.load(a.list)
        title, counts_t = lst.resolve(staging, 't')
        rest, counts_m = lst.resolve(staging, 'm', given=title)
        for name, rows, counts in (('pso_title.tsv', title, counts_t), ('pso_manifest.tsv', rest, counts_m)):
            (staging / name).write_text(EXPORT.format(list_name(a.list)) + ''.join('\t'.join(row) + '\n' for row in rows))
            print(f'{name}: {len(rows)} warm rows; left out {counts["other"]} of other versions, {counts["missing"]} the seed cannot build, '
                  f'{counts["renamed"]} renamed to the seed\'s variants', flush=True)
    else:
        (staging / 'pso_manifest.tsv').write_text('# NS2 startup shaders; render pipelines come from the shared list.\n')
    report = dict(schema=1, chain=CHAIN, version=v, game=v, source_romfs_sha256=romfs_sha,
                  translation_context_sha256=context,
                  nvn_depth_mode=a.depth_mode,
                  runtime_sha256=sha256(a.binary), translator_sha256=sha256(prebuilt), translator_code_sha256=code_sha256(prebuilt),
                  shader_list_sha256=sha256(a.list) if a.list else None,
                  corpus_sha256=sha256(corpus), corpus_inputs=want, all_default=True,
                  only=len(only) if only else None,   # a quick seed: only these shaders (the rest translated at first use)
                  stages={str(st): sum(x['stage'] == st for x in inventory.values()) for st in range(6)},
                  preparation_sha256=sha256(Path(__file__).resolve()), shaders=shaders,
                  corpus_shaders=int(done.group(2)), translated_default=int(done.group(1)),
                  listed_variants=int(listed.group(1)) if listed else 0, listed_asked=int(listed.group(2)) if listed else 0,
                  seconds=round(time.time() - t0, 1), inputs=inputs, files={})
    report['files'], read = publish_digests(sorted(staging.iterdir()), out, parallel_sha256)
    print(f'seed files: {len(report["files"])}, {read} read again (the rest kept the digest of the last seed)', flush=True)
    (staging / 'seed-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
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
    record_verified(out, report['files'])
    print(json.dumps({k: report[k] for k in ('version', 'shaders', 'corpus_shaders', 'translated_default',
                                             'listed_variants', 'listed_asked', 'seconds')}))


if __name__ == '__main__':
    main()
