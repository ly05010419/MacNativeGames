"""Fire Emblem: Fortune's Weave isolated native build, called by the repository build_app.py."""
import concurrent.futures
import hashlib
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

GAME = Path(__file__).resolve().parent
if str(GAME.parents[1]) not in sys.path:
    sys.path.append(str(GAME.parents[1]))
from tools.port_app.make_path import make_path  # noqa: E402
from tools import app_info, work_env  # noqa: E402
from tools.port_app import adapter  # noqa: E402  a step that fails names its log (run_logged, run_to_log)

VERSION = 'fefw'
TITLE = '04007EF01F8AE000'
UPDATE_VERSION = 131072
DISPLAY_VERSION = '1.1.1'
DEPTH_MODE = 'zero'
APP_NAME = "Fire Emblem: Fortune's Weave"
APP_BUNDLE_NAME = "Fire Emblem Fortune's Weave"
BUNDLE_ID = 'org.macnativegames.fortunesweave'
EXECUTABLE = 'FortunesWeave'


def build_helpers():
    root = str(GAME.parents[1])
    if root not in sys.path:
        sys.path.insert(0, root)
    import build_app
    return build_app


TREE_SKIP = ('__pycache__', '*.pyc', '.venv', 'build', 'extracted', 'rewritten', 'analysis', 'Gen')


def sync_tree(source, tree):
    """Mirror the checkout's games/fefw into tree while keeping work outputs and caches intact."""
    import fnmatch
    shutil.copytree(source, tree, dirs_exist_ok=True, ignore=shutil.ignore_patterns(*TREE_SKIP))
    skip = lambda name: any(fnmatch.fnmatch(name, p) for p in TREE_SKIP)
    for here, dirs, files in os.walk(tree, topdown=True):
        rel = Path(here).relative_to(tree)
        dirs[:] = [d for d in dirs if not skip(d)]
        for name in list(dirs):
            if not (source / rel / name).exists():
                shutil.rmtree(Path(here) / name)
                dirs.remove(name)
        for name in files:
            if not skip(name) and not (source / rel / name).exists():
                (Path(here) / name).unlink()


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as f:
        while data := f.read(8 << 20):
            h.update(data)
    return h.hexdigest()


RUNTIME_SOURCE_SUFFIXES = frozenset(('.c', '.h', '.m', '.mm', '.S', '.inc', '.plist', '.metal'))
RUNTIME_SOURCE_SKIP = frozenset(('tests', 'ios', 'assets', 'prebuilt', 'docs', 'scripts', '__pycache__'))
RUNTIME_STAMP = 'runtime-source.sha256'


def runtime_source_digest(root=None):
    """One digest of every file the runtime's make can read under root."""
    root = Path(root or GAME)
    h = hashlib.sha256()
    seen = set()
    for top, dirs, files in os.walk(root, followlinks=True):
        real = os.path.realpath(top)
        if real in seen:
            dirs[:] = []
            continue
        seen.add(real)
        rel = Path(top).relative_to(root)
        dirs[:] = sorted(d for d in dirs if not (rel == Path('.') and d in RUNTIME_SOURCE_SKIP))
        for name in sorted(files):
            if name == 'Makefile' or Path(name).suffix in RUNTIME_SOURCE_SUFFIXES:
                h.update(f'{rel / name}\0{sha(Path(top) / name)}\n'.encode())
    return h.hexdigest()


def prebuilt_runtime(work):
    """Reuse pinned prebuilt FE:FW runtime programs when present."""
    sys.path.insert(0, str(GAME.parents[1]))
    import tools.prebuilt as prebuilt
    return all(prebuilt.keep_placed(GAME.parents[1], name, work / 'build' / made) for name, made in prebuilt.FEFW_PROGRAMS.items())


def step_runner(work, env, tree):
    """run(cmd, name[, cwd]): one step of the build, its whole output in <work>/logs/<name>.log. A failure is a ValueError
    naming the step and its log (tools/port_app/adapter.run_logged), as games/oot/build.py step_runner: build_app.py and
    update_runtime.py print it as the ERROR line and MNG Launcher sends that log with the error report."""
    def run(cmd, name, cwd=tree):
        print(name, flush=True)
        adapter.run_logged(cmd, work, name, env=env, cwd=cwd)
    return run


def build_runtime(work, log, jobs, env):
    """Build fefw-native and pool-sources-list into work/build; rebuild with -B when source content changed."""
    stamp = work / 'build' / RUNTIME_STAMP
    digest = runtime_source_digest()
    if prebuilt_runtime(work):
        stamp.parent.mkdir(parents=True, exist_ok=True)
        stamp.write_text(digest + '\n')
        return
    import tools.prebuilt as prebuilt
    prebuilt.compiler_needed("the Fire Emblem: Fortune's Weave runtime")
    old = stamp.read_text().strip() if stamp.is_file() else ''
    cmd = ['make', '-C', str(GAME), 'WORK=' + str(make_path(work, 'fefw')), f'-j{jobs}', 'binaries']
    if old != digest:
        cmd.append('-B')
        print('runtime: built anew, ' + ('its sources differ from the last build' if old else 'no record of the sources it was built from'), flush=True)
    adapter.run_to_log(cmd, log, Path(log).stem, env=env, cwd=work)   # a failure names the log (step_runner)
    stamp.parent.mkdir(parents=True, exist_ok=True)
    stamp.write_text(digest + '\n')


def binary_chain(program):
    m = re.search(rb'MNG_SHADER_CHAIN=([\x21-\x7e]+)', Path(program).read_bytes())
    return m[1].decode() if m else None


def check_runtime_chain(program, chain):
    have = binary_chain(program)
    if have != chain:
        raise ValueError(f'the runtime {program} is of translation chain {have}, the shader seed of {chain}: '
                         'build the runtime from the same sources as the seed')


def _script(name):
    import importlib.util
    spec = importlib.util.spec_from_file_location('fefw_' + name, GAME / f'scripts/{name}.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def imported_romfs(tree):
    index = json.loads((Path(tree) / 'extracted/fefw/romfs/index.json').read_text())
    return dict(sha256=index['romfs_sha256'], size=index['romfs_size'])


def clone_file(source, destination):
    """APFS copy-on-write keeps verified images independent without duplicating disk blocks."""
    import ctypes
    source = Path(source)
    destination = Path(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    libc = ctypes.CDLL('/usr/lib/libSystem.B.dylib', use_errno=True)
    clone = libc.clonefile
    clone.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    clone.restype = ctypes.c_int
    if clone(os.fsencode(source), os.fsencode(destination), 0):
        if shutil.disk_usage(destination.parent).free < source.stat().st_size + (1 << 30):
            raise OSError('APFS cloning unavailable and insufficient space for ' + str(source))
        shutil.copy2(source, destination)
    return str(destination)


SHADER_MODES = ('full', 'title', 'none')


def shader_mode(app=None):
    want = os.environ.get('FEFW_SHADERS', '')
    if not want and app is not None:
        try:
            want = plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes()).get('MNGShaders', '')
        except (OSError, ValueError):
            want = ''
    if not want:
        want = 'none' if os.environ.get('FEFW_BUNDLE_SHADERS', '1') == '0' else 'full'
    if want not in SHADER_MODES:
        raise ValueError(f'FEFW_SHADERS={want}: one of ' + ', '.join(SHADER_MODES))
    return want


def bundle_shaders():
    return shader_mode() != 'none'


def shader_dirs(tree, mode='full'):
    suffix = '-title' if mode == 'title' else ''
    return tree / f'build/shader-seed{suffix}/fefw', tree / f'build/shader-libs{suffix}', suffix


def fefw_shader_list():
    import importlib.util
    if 'fefw_shader_list' not in sys.modules:
        spec = importlib.util.spec_from_file_location('fefw_shader_list', GAME / 'scripts/shader_list.py')
        module = importlib.util.module_from_spec(spec)
        sys.modules['fefw_shader_list'] = module
        spec.loader.exec_module(module)
    return sys.modules['fefw_shader_list']


def title_shader_file(tree, shared):
    lst = fefw_shader_list().ShaderList.load(shared)
    if not lst.title_keys():
        raise ValueError(f'{shared} has no title rows (flag t): a quick build has nothing to take')
    keys = lst.quick_keys()
    path = tree / 'build/shader-seed-title.txt'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(''.join(k + '\n' for k in sorted(keys)))
    print(f'quick build: the {len(keys)} shaders of the title rows and compute/tile-read pipelines', flush=True)
    return path


def contrib_folder():
    folder = Path(os.environ.get('MNG_CONTRIB_FOLDER') or GAME.parents[1] / 'shader-list-contribution')
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def resolve_lists(tree, folder, logs, shared=None, mode='full'):
    """Resolve pso_title.tsv and pso_manifest.tsv for the packaged app and archive builder."""
    seed = shader_dirs(tree, mode)[0]
    shared = Path(shared) if shared else tree / 'assets/shader_list.tsv'
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    title, manifest = folder / 'pso_title.tsv', folder / 'pso_manifest.tsv'
    for path in (title, manifest):
        path.unlink(missing_ok=True)
    log = Path(logs) / 'shader-list-resolve.log'
    adapter.run_to_log([sys.executable, '-I', '-B', GAME / 'scripts/shader_list.py', 'resolve', seed, shared, manifest, title],
                       log, 'shader-list-resolve', cwd=GAME)
    for path in (title, manifest):
        if not path.is_file():
            raise ValueError(f'the shader list resolve wrote no {path}; see {log}')
    print(log.read_text().strip(), flush=True)
    return title, manifest


def listed_shader_keys(seed, shared, compute):
    row_variants = fefw_shader_list().row_variants
    keys = set()
    for row in compute:
        keys.update(name[:64] for name in row_variants(row.split('\t')))
    for path in (Path(seed) / 'pso_title.tsv', Path(seed) / 'pso_manifest.tsv'):
        if not path.is_file():
            continue
        for line in path.read_text().splitlines():
            if line and not line.startswith('#'):
                keys.update(name[:64] for name in row_variants(line.split('\t')))
    if Path(shared).is_file():
        keys.update(line.split('\t')[1] for line in Path(shared).read_text().splitlines() if line.startswith('V\t'))
    return keys


def shader_subset(tree, shared, env=None):
    want = (os.environ if env is None else env).get('FEFW_SHADER_SUBSET', '')
    if want in ('', 'all'):
        return None
    return listed_shader_file(tree, shared) if want == 'listed' else want


def listed_shader_file(tree, shared):
    scripts = str(GAME / 'scripts')
    if scripts not in sys.path:
        sys.path.insert(0, scripts)
    from prepare_compute_pipelines import compute_rows
    seed = tree / 'build/shader-seed/fefw'
    keys = listed_shader_keys(seed, shared, compute_rows(seed))
    path = tree / 'build/shader-libs-listed.txt'
    path.write_text(''.join(k + '\n' for k in sorted(keys)))
    print(f'Metal libraries: {len(keys)} shaders the list uses (FEFW_SHADER_SUBSET=listed)', flush=True)
    return str(path)


def verify_shader_resources(tree, mode='full'):
    """Verify every prepared variant and compiled Metal library and record precompiled-shaders.json."""
    seed, libraries, _ = shader_dirs(tree, mode)
    if not seed.exists():
        return None
    metadata = json.loads((seed / 'seed-manifest.json').read_text())
    chain = re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: fefw\b',
                      (GAME / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())[1]
    imported = imported_romfs(tree)
    if (metadata.get('version') != 'fefw' or metadata.get('source_romfs_sha256') != imported['sha256'] or
            metadata.get('translator_sha256') != sha(GAME / 'prebuilt/macos-arm64/fefw_xlate') or
            metadata.get('chain') != chain or not metadata.get('all_default') or
            metadata.get('nvn_depth_mode') != DEPTH_MODE or not metadata.get('corpus_shaders') or
            metadata.get('translated_default') != metadata['corpus_shaders']):
        raise ValueError('FEFW shader seed is incomplete or belongs to another translation context')
    libs = json.loads((libraries / 'libraries-manifest.json').read_text())
    if not libs.get('complete'):
        raise ValueError('FEFW Metal libraries are incomplete')
    if '-fpreserve-invariance' not in libs.get('compiler', '').split():
        raise ValueError('FEFW Metal libraries lack position invariance')
    shared = build_helpers()
    known_seed = shared.seed_digests(seed)
    known_libs = shared.seed_digests(libraries)
    for name, want in metadata['files'].items():
        if Path(name).name != name or shared.seed_sha256(seed, name, known_seed) != want:
            raise ValueError('damaged shader seed: ' + name)
        if name.endswith('_b.metal'):
            if libs.get('subset') and name not in libs['sources']:
                continue
            if libs['sources'].get(name) != want:
                raise ValueError('library source differs from seed: ' + name)
            library = want + '.metallib'
            if shared.seed_sha256(libraries, library, known_libs) != libs['files'].get(library):
                raise ValueError('damaged Metal library: ' + library)
    for library, want in libs['files'].items():
        if Path(library).name != library or shared.seed_sha256(libraries, library, known_libs) != want:
            raise ValueError('damaged Metal library: ' + library)
    scripts = str(GAME / 'scripts')
    if scripts not in sys.path:
        sys.path.insert(0, scripts)
    from prepare_shader_seed import record_verified
    record_verified(seed, metadata['files'])
    record_verified(libraries, libs['files'])
    record = dict(schema=1, chain=chain, nvn_depth_mode=metadata['nvn_depth_mode'],
                  corpus_shaders=metadata['corpus_shaders'], shaders=metadata['shaders'],
                  seed_manifest_sha256=sha(seed / 'seed-manifest.json'),
                  libraries_manifest_sha256=sha(libraries / 'libraries-manifest.json'), compiler=libs['compiler'])
    (tree / 'build/game-data/fefw/precompiled-shaders.json').write_text(json.dumps(record, indent=2) + '\n')
    return record


def c1_list(tree, mode='full'):
    build_helpers()
    from tools.c1_bounds import write_list
    seed, _, suffix = shader_dirs(tree, mode)
    out = tree / f'build/c1_bounded{suffix}.tsv'
    rows, kept = write_list(str(seed), str(out), sha(seed / 'seed-manifest.json'))
    print(f'   c1 list: {rows} shaders proven' + (' (seed unchanged, kept)' if kept else ''), flush=True)
    return out


def pool_list(work, tree, mode='full'):
    seed, _, suffix = shader_dirs(tree, mode)
    out = tree / f'build/pool_sources{suffix}.tsv'
    seed_sha, scan_sha = sha(seed / 'seed-manifest.json'), sha(GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_pool_sources.m')
    if out.is_file():
        with out.open() as f:
            if f.readline().rstrip('\n') == f'# nvn pool sources v1 seed={seed_sha} scan={scan_sha}':
                print('   pool sources: seed and proof unchanged, kept', flush=True)
                return out
    tool = work / 'build/pool-sources-list'
    if not tool.is_file():
        raise ValueError(f'{tool} is missing: the runtime build makes it (make -C games/fefw)')
    subprocess.run([str(tool), str(seed), str(out), seed_sha, scan_sha, '--verify'], check=True)
    return out


IMAGE_LAYOUT = 1
IMAGE_PART = 1 << 30


def write_shader_images(seed, libraries, resources):
    packer = _script('seed_image')
    (resources / 'shader-seed').mkdir(parents=True, exist_ok=True)
    (resources / 'shader-libs').mkdir(parents=True, exist_ok=True)
    every = [p.name for p in seed.iterdir() if p.is_file()]
    imaged = packer.image_names(every)
    for name in sorted(set(every) - set(imaged)):
        clone_file(seed / name, resources / 'shader-seed' / name)
    packer.write_parts(seed, imaged, resources / 'shader-seed', IMAGE_PART)
    manifest = json.loads((libraries / 'libraries-manifest.json').read_text())
    libs = packer.image_names(manifest['files'])
    if len(libs) != len(manifest['files']):
        raise ValueError('a library name the image does not take: ' + str(sorted(set(manifest['files']) - set(libs))[:3]))
    packer.write_parts(libraries, libs, resources / 'shader-libs', IMAGE_PART)
    clone_file(libraries / 'libraries-manifest.json', resources / 'shader-libs/libraries-manifest.json')
    return len(imaged), len(libs)


def shader_bundle(tree, record, mode='full'):
    seed, libraries, suffix = shader_dirs(tree, mode)
    bundle = tree / f'build/shader-bundles/ShaderData-fefw{suffix}.bundle'
    stamp = bundle.with_name(bundle.name + '.json')
    want = {**{k: record[k] for k in ('seed_manifest_sha256', 'libraries_manifest_sha256')}, 'layout': IMAGE_LAYOUT}
    if (bundle / 'Contents/_CodeSignature/CodeResources').is_file() and stamp.exists() and json.loads(stamp.read_text()) == want:
        return bundle
    temporary = bundle.with_name(bundle.name + '.partial-' + str(os.getpid()))
    if temporary.exists():
        raise ValueError('unfinished shader bundle: ' + str(temporary))
    resources = temporary / 'Contents/Resources'
    t0 = time.time()
    nseed, nlibs = write_shader_images(seed, libraries, resources)
    print(f'   shader data: {nseed} seed files and {nlibs} libraries written as image parts ({time.time() - t0:.0f} s)', flush=True)
    (temporary / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier=f'{BUNDLE_ID}.shaders.fefw', CFBundleName='Startup shaders',
        CFBundlePackageType='BNDL', CFBundleShortVersionString=str(UPDATE_VERSION), CFBundleVersion='1')))
    subprocess.run(['codesign', '--force', '--sign', '-', temporary], check=True)   # nested: not the app
    subprocess.run(['codesign', '--verify', '--strict', temporary], check=True)
    old = bundle.with_name(bundle.name + '.previous-' + str(time.time_ns()))
    if bundle.exists():
        bundle.rename(old)
    temporary.rename(bundle)
    stamp.write_text(json.dumps(want) + '\n')
    return bundle


def pipeline_files_stamp(pipelines):
    return build_helpers().pipeline_files_stamp(pipelines)


def pipeline_bundle(tree, pipelines, suffix=''):
    logs = tree.parent / 'logs'
    logs.mkdir(exist_ok=True)
    return build_helpers().pipeline_bundle(pipelines, tree / f'build/pipeline-bundles/Pipelines-fefw{suffix}.bundle',
                                           f'{BUNDLE_ID}.pipelines.fefw{suffix.replace("-", ".")}', logs)


def place_helper(bundle, app, installed):
    return build_helpers().place_helper(bundle, app, installed)


def pipeline_cache(folder, suffix):
    target = folder / ('archive' + suffix)
    if target.exists():
        return target
    kind = lambda p: p.name.endswith('-title') == bool(suffix)
    old = [p for p in folder.iterdir() if p.is_dir() and p.name.startswith('fefw-native-') and kind(p) and (p / 'pipelines').is_dir()]
    if old:
        newest = max(old, key=lambda p: (p / 'pipelines').stat().st_mtime)
        newest.rename(target)
        print(f'pipeline archive: {target.name} takes over {newest.name}', flush=True)
    return target


RENDER_ROWS = ('R\t', 'B\t', 'T\t')
WARM_LISTS = ('pso_title.tsv', 'pso_manifest.tsv')


def check_archive_libraries(report, libraries):
    used = report.get('libs')
    if not used:
        raise ValueError('the pipeline archive tool did not name the libraries it built from (libs): rebuild the runtime')
    if Path(used).resolve() != Path(libraries).resolve():
        raise ValueError(f'the pipeline archive was built from the libraries in {used}, not from the ones this App carries ({libraries})')


def check_archive_lists(build):
    build = Path(build)
    record = build / 'compute-manifest.json'
    if not record.is_file():
        record = build / 'pipelines/compute-manifest.json'
    if not record.is_file():
        return
    report = json.loads(record.read_text())
    want = report.get('lists_sha256')
    if not isinstance(want, dict) or sorted(want) != sorted(WARM_LISTS):
        raise ValueError(f'{record} does not name the warm-up lists it was built from (lists_sha256): package again')
    for name in WARM_LISTS:
        path = build / name
        if not path.is_file():
            raise ValueError(f'the App has no {path}')
        if sha(path) != want[name]:
            raise ValueError(f'the pipeline archive was built from another {name} than the App carries ({path})')
    rows = sum(1 for name in WARM_LISTS for line in (build / name).read_text().splitlines() if line.startswith(RENDER_ROWS))
    if report.get('listed_render') != rows:
        raise ValueError(f"the pipeline archive planned {report.get('listed_render')} listed render pipelines, the App's lists name {rows}")


def missing_compute(rows, index_ids):
    return [row[2:] for row in rows if 'c' + hashlib.sha256(row[2:].encode()).hexdigest()[:40] not in index_ids]


# The archive index names a render pipeline by its bare 40-hex key and a compute pipeline by 'c' + 40 hex (nvn_mtl.m
# pso_archive_key / cs_archive_key), so the two landings are counted apart.
RENDER_KEY = re.compile(r'[0-9a-f]{40}')


def render_indexed(index_ids):
    return sum(1 for key in index_ids if RENDER_KEY.fullmatch(key))


def missing_compute_message(missing, arch, log):
    return (f"{len(missing)} compute pipeline{'s' if len(missing) != 1 else ''} could not be built on this Mac ({arch}): "
            + ', '.join(missing[:10]) + (' …' if len(missing) > 10 else '')
            + f"; the reason is in {log}. The game is packaged without {'them' if len(missing) != 1 else 'it'} and tries again "
            'while it plays; what still does not build is left out of the picture.')


def compute_pipeline_archive(work, tree, lists, mode='full'):
    """Build every seed compute pipeline and listed render pipeline offline before packaging."""
    scripts = str(GAME / 'scripts')
    if scripts not in sys.path:
        sys.path.insert(0, scripts)
    from prepare_compute_pipelines import compute_rows
    from dev.game_slot import GameSlot
    seed, libraries, suffix = shader_dirs(tree, mode)
    rows = compute_rows(seed)
    folder = tree / 'build/compute-pipelines'
    folder.mkdir(parents=True, exist_ok=True)
    plan = folder / 'compute.tsv'
    plan.write_text('\n'.join(rows) + '\n')
    chain = json.loads((seed / 'seed-manifest.json').read_text())['chain']
    check_runtime_chain(work / 'build/fefw-native', chain)
    cache = pipeline_cache(folder, suffix)
    logs = work / 'logs'
    logs.mkdir(exist_ok=True)
    log = logs / 'compute-pipelines.log'
    env = dict(os.environ, TOTK_NATIVE_DIR=str(tree / 'build'), TOTK_SHADER_CACHE=str(cache),
               TOTK_SHADER_LIBS_DIR=str(libraries), TOTK_SHADER_SEED_DIR=str(seed),
               TOTK_PIPELINE_ARCHIVE_HOST='1', TOTK_DEBUG_LOG='1', TOTK_PAR_RECHECK='1')
    lists_sha256 = {p.name: sha(p) for p in lists}
    lists = [p for p in lists if p.is_file() and any(l and not l.startswith('#') for l in p.read_text().splitlines())]
    render_rows = sum(1 for p in lists for l in p.read_text().splitlines() if l.startswith(RENDER_ROWS))
    print(f'Preparing {len(rows)} compute pipelines and {render_rows} listed render pipelines before packaging', flush=True)
    with GameSlot(owner='build', purpose='FEFW offline pipelines', expect_seconds=3600), log.open('w') as f:
        tool = subprocess.run([work / 'build/fefw-native', tree / 'rewritten/fefw', 'pipeline-archive', plan, *lists],
                              cwd=tree, env=env, stdout=f, stderr=subprocess.STDOUT)
    reports = [json.loads(line) for line in log.read_text().splitlines() if line.startswith('{"render":')]
    if not reports and tool.returncode < 0:   # ended by macOS or somebody (games/oot/build.py, report 2202): packaged without
        print(f"[RED] the pipeline archive tool was ended by signal {-tool.returncode}: the game's first start makes the pipelines "
              f'instead; see {log}', flush=True)
        return None
    if not reports:
        raise ValueError(f'pipeline archive exit {tool.returncode} without a completion report; see {log}')
    report = reports[-1]
    check_archive_libraries(report, libraries)
    # Not every pipeline has to be there (2026-12-25; as Tears of the Kingdom's archive, build_app.py mac_pipelines): the
    # game builds a missing one when it needs it. A file Metal did not write (6 reports, M1 and M2) or a compute shader its
    # compiler dies on (7 reports, all M5 with macOS 26; the same shaders compile with macOS 27's compiler) used to throw
    # away an hour or more of finished pipelines and leave the player without the game.
    if not any(report.get(k) for k in ('render', 'compute', 'mesh', 'kept')):
        raise ValueError('the pipeline archive tool made none: ' + str(report))
    if report['write_failed']:
        print(f"[RED] {report['write_failed']} archive files were not written, the game makes those pipelines itself; "
              f"see {log}", flush=True)
    if report['failed']:
        print(f"[RED] {report['failed']} listed pipelines were not built; see {log}", flush=True)
    target = tree / f'build/pipelines{suffix}'
    try:
        previous = json.loads((target / 'compute-manifest.json').read_text())
        known = {n: (d, tuple(previous.get('file_identity', {}).get(n, ()))) for n, d in previous.get('files', {}).items()}
    except (OSError, ValueError, AttributeError):
        known = {}
    count = build_helpers().mac_pipeline_files(cache / 'pipelines', target, report['arch'], chain)
    index = target / f"pipelines-{report['arch']}.tsv"
    actual = {line.split('\t')[0] for line in index.read_text().splitlines()} if index.exists() else set()
    missing = missing_compute(rows, actual)
    if missing:
        print('[RED] ' + missing_compute_message(missing, report['arch'], log), flush=True)
    # Every listed render pipeline must land, as every compute one does (user 2026-12-04: the archive is the whole point
    # of building at packaging time). None of them landing means the lists and the archive's key recipe disagree - the
    # app would compile all of them in play and the packaging would say nothing. Fewer than listed is named, not fatal:
    # a row the Mac's Metal refuses only misses the warm-up (games/oot/build.py says the same of its render rows).
    render_landed = render_indexed(actual)
    if render_rows and not render_landed:
        raise ValueError(f'the pipeline archive holds none of the {render_rows} listed render pipelines '
                         f'(only {len(rows)} compute ones); the lists name keys this runtime does not build - see {log}')
    if render_landed < render_rows:
        print(f"[RED] {render_rows - render_landed} of {render_rows} listed render pipelines are not in the archive; "
              f"the game builds those in play; see {log}", flush=True)

    def file_digest(p):
        st = p.stat()
        ident = (st.st_size, st.st_mtime_ns)
        old = known.get(p.name)
        return (old[0] if p.suffix in ('.metalarchive', '.mtl4a') and old and old[1] == ident else sha(p)), ident

    names = sorted(p for p in target.iterdir() if p.is_file() and p.name != 'compute-manifest.json')
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        digests = dict(zip((p.name for p in names), pool.map(file_digest, names)))
    report.update(planned=len(rows), listed_render=render_rows, render_indexed=render_landed, listed_mesh=0, mesh_indexed=0,
                  lists=[p.name for p in lists], lists_sha256=lists_sha256, indexed=count, chain=chain,
                  plan_sha256=sha(plan), runtime_sha256=sha(work / 'build/fefw-native'),
                  files={n: d for n, (d, _) in digests.items()}, file_identity={n: list(i) for n, (_, i) in digests.items()})
    (target / 'compute-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    return target


TRANSLATOR_FILES = (('fefw_xlate', 'fefw_xlate.sha256'),)
TRANSLATOR_LICENSES = ('SPIRV-Cross.LICENSE', 'dotnet-runtime.LICENSE')


def install_translator(tree):
    service = tree / 'build/shader-service'
    service.mkdir(parents=True, exist_ok=True)
    prebuilt = GAME / 'prebuilt/macos-arm64'
    for name, checksum in TRANSLATOR_FILES:
        want = (prebuilt / checksum).read_text().split()[0]
        if sha(prebuilt / name) != want:
            raise ValueError(f'{prebuilt / name} does not match {checksum}: check it out again')
        target = service / name
        if target.is_file() and sha(target) == want:
            continue
        temporary = service / (name + '.new')
        temporary.unlink(missing_ok=True)
        shutil.copy2(prebuilt / name, temporary)
        os.replace(temporary, target)
        print(f'shader translator: {name} installed from this repository ({want[:12]})', flush=True)
    for lic in TRANSLATOR_LICENSES:
        if (prebuilt / lic).is_file():
            shutil.copy2(prebuilt / lic, service / lic)


def check_translator(tree, mode):
    manifest = shader_dirs(tree, mode)[0] / 'seed-manifest.json'
    want = json.loads(manifest.read_text()).get('translator_sha256')
    service = tree / 'build/shader-service/fefw_xlate'
    have = sha(service) if service.is_file() else None
    if not want or have != want:
        raise ValueError(f"the App's shader translator {service} ({(have or 'missing')[:12]}) is not the one its seed was "
                         f"translated with ({(want or 'not recorded')[:12]}, {manifest}): not packaged")


def app_running(app):
    executable = str((Path(app) / 'Contents/MacOS' / EXECUTABLE).resolve())
    build_app = build_helpers()
    for pid, binary in build_app.running_executables():
        if binary != executable:
            continue
        command = build_app.process_args(pid)
        if command is None:
            continue
        options = command[len(executable) + 1:].split() if command.startswith(executable + ' ') else []
        if options == ['--update-check'] or (len(options) == 2 and options[0] == '--update-install' and options[1].isdigit() and int(options[1]) > 0):
            continue
        return True
    return False


def package_app(work, tree, out, game_data_mode='app', game_data_folder=None, shared=None, mode=None):
    """Stage a sealed App bundle containing its runtime data and replace the closed App atomically."""
    mode = mode or shader_mode()
    clock = [time.monotonic()]

    def took(what):
        now = time.monotonic()
        print(f'   {what}: {now - clock[0]:.1f} s', flush=True)
        clock[0] = now

    shader_record = verify_shader_resources(tree, mode) if mode != 'none' else None
    if shader_record:
        check_translator(tree, mode)
    took('shader resources checked')
    suffix = shader_dirs(tree, mode)[2]
    lists = resolve_lists(tree, tree / f'build/warm-lists{suffix}', work / 'logs', shared, mode)
    took('warm-up lists resolved')
    c1 = c1_list(tree, mode) if shader_record else None
    took('c1 list')
    pools = pool_list(work, tree, mode) if shader_record else None
    took('pool sources')
    pipelines = compute_pipeline_archive(work, tree, lists, mode) if shader_record else None
    took('pipeline archive')
    prepared = shader_bundle(tree, shader_record, mode) if shader_record else None
    piped = pipeline_bundle(tree, pipelines, suffix) if pipelines else None
    took('shader data and pipeline bundles')
    temporary = build_helpers().new_app_staging(out)
    mac = temporary / 'Contents/MacOS'
    res = temporary / 'Contents/Resources'
    data = res / 'totk'
    mac.mkdir(parents=True)
    data.mkdir(parents=True)
    clone_file(work / 'build/fefw-native', mac / EXECUTABLE)
    if piped:
        kept = place_helper(piped, temporary, out)
        link = data / 'build/pipelines'
        link.parent.mkdir(parents=True, exist_ok=True)
        link.symlink_to(os.path.relpath(temporary / 'Contents/Helpers' / piped.name / 'Contents/Resources/pipelines', link.parent))
        clone_file(pipelines / 'compute-manifest.json', data / 'build/compute-manifest.json')
        print('   pipeline archive: ' + ('unchanged, moved in from the installed App' if kept else 'bundle cloned in'), flush=True)
    for rel in ('build/game-data/fefw', 'build/shader-service', 'extracted/fefw/exefs',
                'extracted/firmware/shared-fonts'):
        shutil.copytree(tree / rel, data / rel, copy_function=clone_file)
    libraries = tree / 'build/shader-libs'
    if prepared:
        kept = place_helper(prepared, temporary, out)
        build_helpers().link_shader_data(temporary, data, prepared.name)
        print('   shader data: ' + ('unchanged, moved in from the installed App' if kept else 'bundle cloned in'), flush=True)
    elif libraries.is_dir():
        shutil.copytree(libraries, data / 'build/shader-libs', copy_function=clone_file)
    shutil.copytree(tree / 'extracted/fefw/romfs', data / 'extracted/fefw/romfs', copy_function=clone_file,
                    ignore=shutil.ignore_patterns('romfs.bin', '.romfs-verified*'))
    build_app = build_helpers()
    build_app.write_main_build_id(tree / 'extracted/fefw/exefs/main', data / 'extracted/fefw/exefs/main.build-id')
    if game_data_mode == 'library':
        game_data_folder = (Path(game_data_folder) if game_data_folder else Path.home() / 'Library/Application Support/MacNativeGames' / EXECUTABLE / 'GameData').expanduser().resolve()
        repo = GAME.parents[1]
        if game_data_folder == repo or repo in game_data_folder.parents:
            raise ValueError('game library must remain outside the source checkout')
        build_app.place_library_image(tree, 'fefw', 'fefw', game_data_folder, expected_romfs=imported_romfs(tree))
    elif game_data_mode == 'app':
        logs = work / 'logs'
        logs.mkdir(exist_ok=True)
        bundle = build_app.data_bundle(tree, 'fefw', logs, bundle_id=BUNDLE_ID, display_version=str(UPDATE_VERSION), app=out)
        build_app.place_data_bundle(bundle, temporary, data, 'fefw')
    else:
        raise ValueError('invalid Mac game-data mode')
    rewrites = data / 'rewritten/fefw'
    rewrites.mkdir(parents=True)
    for module in sorted((tree / 'rewritten/fefw').glob('*.patched.bin')):
        clone_file(module, rewrites / module.name)
    clone_file(tree / 'build/shader-map.tsv', data / 'build/shader-map.tsv')
    title, manifest = lists
    clone_file(title, data / 'build/pso_title.tsv')
    clone_file(manifest, data / 'build/pso_manifest.tsv')
    if c1:
        clone_file(c1, data / 'build/c1_bounded.tsv')
    if pools:
        clone_file(pools, data / 'build/pool_sources.tsv')
    if pipelines:
        check_archive_lists(data / 'build')
    took('App assembled')
    if (GAME / 'third_party/dav1d-COPYING').is_file():
        clone_file(GAME / 'third_party/dav1d-COPYING', res / 'licenses/dav1d-COPYING')
    for lic in sorted((GAME / 'third_party/licenses').glob('*')) if (GAME / 'third_party/licenses').is_dir() else ():
        if lic.is_file():
            clone_file(lic, res / 'licenses' / lic.name)
    info = dict(CFBundleDevelopmentRegion='en', CFBundleExecutable=EXECUTABLE, CFBundleIdentifier=BUNDLE_ID,
                CFBundleName=APP_NAME, CFBundleDisplayName=APP_NAME, CFBundlePackageType='APPL',
                CFBundleShortVersionString=DISPLAY_VERSION, CFBundleVersion=str(UPDATE_VERSION + 1),
                LSMinimumSystemVersion='26.0', NSHighResolutionCapable=True,
                LSApplicationCategoryType='public.app-category.strategy-games',
                LSSupportsGameMode=True, GCSupportsControllerUserInteraction=True,
                CFBundleLocalizations=list(build_app.GAME_LANGUAGES))
    icon = tree / 'build/AppIcon.icns'
    if icon.is_file():
        clone_file(icon, res / 'AppIcon.icns')
        info['CFBundleIconFile'] = 'AppIcon'
    if game_data_mode == 'library':
        info['MNGGameDataFolder'] = str(game_data_folder)
    info['MNGShaders'] = mode
    info['MNGContributionFolder'] = str(contrib_folder())
    build_app.record_update_source(info, work)
    commit = build_app.source_commit()
    if commit:
        info['MNGSourceCommit'] = commit
    build_app.record_launcher_version(info)
    (temporary / 'Contents/Info.plist').write_bytes(app_info.dumps(info))
    (temporary / 'Contents/PkgInfo').write_bytes(b'APPL????')
    build_app.sign_app(temporary, work / 'logs')
    took('signed')
    while app_running(out):
        time.sleep(5)
    replaced = []   # deleted only once the new App passes its check, as Tears of the Kingdom's (build_app.check_installed)
    build_app.install_app(temporary, out, remove=replaced.append)
    took('installed, its seal checked')
    build_app.check_installed(out, work / 'logs', replaced)
    took('started once to check it, so macOS has read it')
    if str(GAME) not in sys.path:
        sys.path.insert(0, str(GAME))
    from work_prune import prune
    prune(tree, log=lambda line: print('   ' + line, flush=True))
    took('superseded work files removed')
    return out


def seed_context_matches(tree, metadata):
    scripts = str(GAME / 'scripts')
    if scripts not in sys.path:
        sys.path.insert(0, scripts)
    from prepare_ns2_seed import translation_context, legacy_translation_context, code_sha256
    repo = GAME / 'prebuilt/macos-arm64/fefw_xlate'
    depth = metadata.get('nvn_depth_mode')
    have = metadata.get('translation_context_sha256')
    if have == translation_context(repo, depth):
        return True
    named = metadata.get('translator_sha256')
    code = code_sha256(repo)
    cache = tree / 'build/ns2-seed-cache/fefw'
    places = [tree / 'build/shader-service/fefw_xlate', tree / 'prebuilt/macos-arm64/fefw_xlate',
              *(sorted(cache.glob('*/tool/build/shader-service/fefw_xlate')) if cache.is_dir() else [])]
    for program in places:
        if program.is_file() and sha(program) == named and code_sha256(program) == code and legacy_translation_context(program, depth) == have:
            return True
    return False


def update_blocker(work, mode='full', remake=False, app=None):
    work = Path(work)
    tree = work / 'fefw'
    seed, libraries, _ = shader_dirs(tree, 'title' if mode == 'title' else 'full')
    manifest = seed / 'seed-manifest.json'
    shaders = () if mode == 'title' or remake else (manifest, libraries / 'libraries-manifest.json')
    # what the update reads later on, one by one (games/oot/build.py update_blocker)
    modules = json.loads((GAME / 'assets/expected-v131072.json').read_text())['rewritten_sha256']
    kept = [tree / 'build/shader-map.tsv', *(tree / 'extracted/fefw/elf' / n.replace('.patched.bin', '.elf') for n in modules),
            *(tree / 'rewritten/fefw' / n for n in modules),
            *(tree / 'rewritten/fefw' / n.replace('.patched.bin', '.fixups.tsv') for n in modules)]
    for needed in (*shaders, tree / 'extracted/fefw/romfs/index.json', tree / 'rewritten/fefw', *kept):
        if not needed.exists():
            return f'{needed} is missing: run the full build once with this work folder'
    if app:   # the app's own game data stands in for a work folder's that is gone
        why = build_helpers().image_blocker(tree, 'fefw', app)
        if why:
            return why
    if mode != 'title' and not remake:
        try:
            metadata = json.loads(manifest.read_text())
        except ValueError:
            return f'{manifest} is not readable: run the full build'
        if not seed_context_matches(tree, metadata):
            return 'the translation chain or translator changed: the shaders need the full build (--seed to remake)'
    expected = json.loads((GAME / 'assets/expected-v131072.json').read_text())
    for name, want in expected['rewritten_sha256'].items():
        if sha(tree / 'rewritten/fefw' / name) != want:
            return 'rewritten module differs from this repository: run the full build: ' + name
    return ''


def update_runtime(app, work=None, remake=False, shared=None):
    app = Path(app).resolve()
    work = Path(work).expanduser().resolve() if work else build_helpers().recorded_work_folder(app, f'{EXECUTABLE}_build')[0]
    repo = GAME.parents[1]
    if work == repo or repo in work.parents:
        raise ValueError('game build data must remain outside the source checkout')
    tree = work / 'fefw'
    mode = shader_mode(app)
    if mode == 'none':
        mode = 'full'
    blocker = update_blocker(work, mode, remake=remake, app=app)
    if blocker:
        raise ValueError(blocker)
    if remake and mode != 'title':
        print('fast update: every shader is translated again from the work folder (a new translation chain or translator)', flush=True)
    told = False
    while app_running(app):
        if not told:
            print('waiting for the game to close', flush=True)
            told = True
        time.sleep(5)
    start = time.monotonic()
    build_helpers().restore_image(tree, 'fefw', app)
    sync_tree(GAME, tree)
    logs = work / 'logs'
    logs.mkdir(exist_ok=True)
    print('building the runtime', flush=True)
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0')
    build_runtime(work, logs / 'native-runtime.log', os.cpu_count() or 4, env)

    run = step_runner(work, env, tree)

    install_translator(tree)
    shader_steps(work, tree, logs, run, shared=shared, mode=mode)
    folder = plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder')
    package_app(work, tree, app, 'library' if folder else 'app', folder, shared=shared, mode=mode)
    print(f'updated {app} in {time.monotonic() - start:.0f} s', flush=True)


def update_shaders(app, listfile, work=None):
    app = Path(app).resolve()
    work = Path(work).expanduser().resolve() if work else build_helpers().recorded_work_folder(app, f'{EXECUTABLE}_build')[0]
    tree = work / 'fefw'
    manifest = shader_dirs(tree, shader_mode(app))[0] / 'seed-manifest.json'
    if not manifest.exists():
        manifest = build_helpers().app_seed_manifest(app) or manifest   # the app says it too (site reports 1970, 1971)
    for needed in (manifest, tree / 'extracted/fefw/romfs/index.json', work / 'build/fefw-native'):
        if not needed.exists():
            raise ValueError(f'{needed} is missing: the work folder cannot translate shaders (a full build makes it)')
    metadata = json.loads(manifest.read_text())
    if not seed_context_matches(tree, metadata):
        raise ValueError("this repository translates for another chain or translator than the App's shaders: update the App first")
    told = False
    while app_running(app):
        if not told:
            print('waiting for the game to close', flush=True)
            told = True
        time.sleep(5)
    start = time.monotonic()
    logs = work / 'logs'
    logs.mkdir(exist_ok=True)
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0')

    run = step_runner(work, env, tree)

    install_translator(tree)
    shader_steps(work, tree, logs, run, shared=listfile)
    folder = plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder')
    package_app(work, tree, app, 'library' if folder else 'app', folder, shared=listfile, mode='full')
    print(f'updated the shaders of {app} in {time.monotonic() - start:.0f} s', flush=True)


def shader_jobs():
    return max(4, min(8, (os.cpu_count() or 4) - 2))


def shader_steps(work, tree, logs, run, shared=None, mode='full'):
    py = work / 'venv/bin/python'
    shared = Path(shared) if shared else GAME / 'assets/shader_list.tsv'
    only = title_shader_file(tree, shared) if mode == 'title' else None
    seed, libraries, _ = shader_dirs(tree, mode)
    run([py, GAME / 'scripts/prepare_ns2_seed.py', '--version', 'fefw', '--depth-mode', DEPTH_MODE,
         '--binary', work / 'build/fefw-native', '--jobs', str(shader_jobs()), '--logs', logs, '--output', seed,
         *(['--list', shared] if shared.is_file() else []), *(['--only', only] if only else [])], 'prepare-shader-seed')
    subset = shader_subset(tree, shared) if mode == 'full' else None
    run([py, GAME / 'scripts/build_shader_libs.py', '--cache', seed,
         '--out', libraries, '--jobs', str(shader_jobs()), *(['--only', subset] if subset else [])], 'compile-shader-libraries')


def prepare_fonts(fonts, given=None, make=None):
    fonts = Path(fonts)
    helpers = build_helpers()

    def copy(folder):
        if fonts.exists():
            shutil.rmtree(fonts)
        shutil.copytree(folder, fonts)

    if given:
        given = Path(given).expanduser().resolve()
        try:
            helpers.validate_fonts(given)
        except (helpers.BuildError, OSError) as e:
            raise ValueError(f'--shared-fonts {given}: {e}') from None
        if given != fonts.resolve():
            copy(given)
        return f'the given folder {given}'
    if helpers.fonts_valid(fonts):
        return f'kept in the work folder ({fonts})'
    if make is None:
        from tools.deps.open_fonts import open_fonts as make
    made = Path(make())
    helpers.validate_fonts(made)
    copy(made)
    return (f'none given: open-source Noto fonts (SIL OFL 1.1) from {made}; '
            'give --shared-fonts with the firmware fonts of a Tears of the Kingdom or Breath of the Wild build to use those')


def library_image(args, out):
    folders = [args.mac_game_data_folder]
    try:
        folders.append(plistlib.loads((out / 'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder'))
    except (OSError, ValueError):
        pass
    folders.append(Path.home() / 'Library/Application Support/MacNativeGames' / EXECUTABLE / 'GameData')
    for folder in folders:
        if folder and (Path(folder).expanduser() / 'fefw/romfs.bin').is_file():
            return Path(folder).expanduser() / 'fefw/romfs.bin'
    return None


def build(args, source):
    if args.platform != 'macos':
        raise ValueError("Fire Emblem: Fortune's Weave currently supports macOS builds only")
    if args.update or args.dlc or args.mod:
        raise ValueError('use the complete original update 131072 in the dump/NUP')
    source = Path(source).resolve()
    out = args.out.expanduser().resolve() if args.out else source.parent / f'{APP_BUNDLE_NAME}.app'
    work, why = (args.work.expanduser().resolve(), 'given with --work') if args.work else build_helpers().default_work(out, 'fefw')
    print(f'work folder {work} ({why})', flush=True)
    repo = GAME.parents[1]
    if work == repo or repo in work.parents:
        raise ValueError('game build data must remain outside the source checkout')
    if out.suffix != '.app':
        raise ValueError('output must end in .app')
    if out == repo or repo in out.parents:
        raise ValueError('App must remain outside the source checkout')
    if args.vr or args.native_4k or args.native_5k:
        raise ValueError('this title currently uses its original rendering options')
    executable = out / 'Contents/MacOS' / EXECUTABLE

    def running():
        return str(executable.resolve()) in {path for _, path in build_helpers().running_executables()}

    if running():
        control = Path(os.environ.get('TOTK_INPUT_FILE', str(Path.home() / 'Library/Application Support/MacNativeGames' / EXECUTABLE / 'input.txt')))
        with control.open('a') as f:
            f.write('close\n')
        deadline = time.monotonic() + 120
        while running():
            if time.monotonic() > deadline:
                raise RuntimeError('game did not finish its normal close; App left untouched')
            time.sleep(1)
    work.mkdir(parents=True, exist_ok=True)
    tree = work / 'fefw'
    logs = work / 'logs'
    logs.mkdir(exist_ok=True)
    sync_tree(GAME, tree)
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0')

    run = step_runner(work, env, tree)

    py = work / 'venv/bin/python'
    if not work_env.usable(work / 'venv'):
        run([sys.executable, '-m', 'venv', '--clear', work / 'venv'], 'python-environment', work)
    dependencies = subprocess.run([py, '-c', 'import cryptography,lz4.block,capstone,zbic'], capture_output=True)
    if dependencies.returncode:
        run([py, '-m', 'pip', 'install', '-r', GAME / 'requirements.txt'], 'python-dependencies', work)
    extracted = tree / 'extracted/fefw'
    exefs, romfs = extracted / 'exefs', extracted / 'romfs'
    index = romfs / 'index.json'
    expected = json.loads((GAME / 'assets/expected-v131072.json').read_text())
    nup_args = ['--nup-lib', tree / 'third_party/nup'] if source.is_file() else []

    def imported():
        try:
            idx = json.loads(index.read_text())
        except (OSError, ValueError):
            return False
        return (idx.get('romfs_sha256') == expected['romfs']['sha256'] and (romfs / 'romfs.bin').is_file() and
                (romfs / 'romfs.bin').stat().st_size == expected['romfs']['size'] and
                all((exefs / n).is_file() and sha(exefs / n) == h for n, h in expected['exefs_sha256'].items()))

    helpers = build_helpers()
    if not imported():
        if not helpers.adopt_game_data(tree, out, 'fefw', romfs, logs, index=lambda image, digest, src: [
                py, 'scripts/import_dump.py', source, '--output', extracted, '--update', str(UPDATE_VERSION),
                *nup_args, '--adopted-image', src, '--sha256', digest, '--romfs-output', image.parent],
                expected_romfs=expected['romfs']):
            library = library_image(args, out)
            adopted = False
            if library and library.stat().st_size == expected['romfs']['size'] and sha(library) == expected['romfs']['sha256']:
                try:
                    romfs.mkdir(parents=True, exist_ok=True)
                    clone_file(library, romfs / 'romfs.bin')
                    run([py, 'scripts/import_dump.py', source, '--output', extracted, '--update', str(UPDATE_VERSION),
                         *nup_args, '--adopted-image', library, '--sha256', expected['romfs']['sha256'],
                         '--romfs-output', romfs], 'import-adopted-romfs')
                    print(f'RomFS: taken from the game library ({library}), verified and indexed without repacking', flush=True)
                    adopted = True
                except ValueError as e:
                    print(f'RomFS: could not adopt {library} ({e}); packing from source', flush=True)
                    shutil.rmtree(extracted, ignore_errors=True)
            if not adopted:
                shutil.rmtree(extracted, ignore_errors=True)
                run([py, 'scripts/import_dump.py', source, '--output', extracted, '--update', str(UPDATE_VERSION), *nup_args],
                    'import-original-source')
    for name, digest in expected['exefs_sha256'].items():
        if not (exefs / name).is_file() or sha(exefs / name) != digest:
            raise ValueError('unsupported or damaged original ExeFS: ' + name)
    rom = json.loads(index.read_text())
    if rom.get('romfs_size') != expected['romfs']['size'] or rom.get('romfs_sha256') != expected['romfs']['sha256']:
        raise ValueError('unsupported or damaged original RomFS image')
    run([py, 'scripts/prepare_modules.py', exefs, '--output', extracted / 'elf'], 'verify-original-modules')
    rewritten = tree / 'rewritten/fefw'
    rewritten.mkdir(parents=True, exist_ok=True)
    modules = sorted(n.removesuffix('.patched.bin') for n in expected['rewritten_sha256'])

    def rewrite(name):
        target = rewritten / (name + '.patched.bin')
        want = expected['rewritten_sha256'][target.name]
        if not target.exists() or sha(target) != want:
            run([py, 'third_party/d2r/patch_nso.py', exefs / name, rewritten, name], 'rewrite-' + name)
        run(build_helpers().with_objdump([py, 'third_party/d2r/structck.py', rewritten, name, exefs / name]), 'verify-rewrite-' + name)
        if sha(target) != want:
            raise ValueError('rewrite differs from verified rules: ' + name)

    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        list(pool.map(rewrite, modules))
    hashes = {str(p.relative_to(tree)): sha(p) for p in [*(exefs / n for n in modules), *(rewritten / (n + '.patched.bin') for n in modules)]}
    report = tree / 'analysis/fefw-port/phase12-validation.json'
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps(dict(format=1, status='pass', rom_version='fefw', module_file_sha256=hashes), indent=2) + '\n')
    for script in ('prepare_runtime.py', 'prepare_romfs_backend.py'):
        run([py, 'scripts/' + script, '--version', 'fefw'], script[:-3])
    print('shared fonts: ' + prepare_fonts(tree / 'extracted/firmware/shared-fonts', args.shared_fonts), flush=True)
    run([py, 'scripts/prepare_shared_fonts.py', '--version', 'fefw'], 'prepare-shared-fonts')
    install_translator(tree)
    (tree / 'build/shader-map.tsv').write_text('# TOTK control-code-sha256-v1\n')
    print('native-runtime', flush=True)
    build_runtime(work, logs / 'native-runtime.log', os.cpu_count() or 4, env)
    icon_spec = GAME / 'assets/app-icon-original.json'
    if icon_spec.is_file():
        try:
            run([py, 'scripts/extract_app_icon.py', '--original', icon_spec, '--output', 'build/AppIcon.icns'], 'app-icon')
        except ValueError:
            print('   no app icon, the app gets the default one (logs/app-icon.log says why)', flush=True)
    mode = shader_mode()
    if mode == 'none':
        print('Shaders are not bundled (FEFW_BUNDLE_SHADERS=0): translated at first use', flush=True)
    else:
        shader_steps(work, tree, logs, run, mode=mode)
    package_app(work, tree, out, 'library' if args.mac_game_data_folder else args.mac_game_data, args.mac_game_data_folder, mode=mode)
    print(f'Built {out}; native gameplay validation is recorded separately.', flush=True)
    chain = re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: fefw\b',
                      (GAME / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())[1]
    return out, tree, expected, chain
