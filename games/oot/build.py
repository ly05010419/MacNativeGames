"""Ocarina of Time's isolated native build, called by the repository build_app.py."""
import concurrent.futures
import hashlib
import json
import os
import re
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import time

GAME=Path(__file__).resolve().parent
if str(GAME.parents[1]) not in sys.path:sys.path.append(str(GAME.parents[1]))   # the repository root, after this folder
from tools.port_app.make_path import make_path  # noqa: E402  every port's make WORK= (issue #2284)   # first here (#2045)
from tools import app_info, work_env  # noqa: E402
from tools.port_app import adapter  # noqa: E402  a step that fails names its log (run_logged, run_to_log)
VERSION='oot'
TITLE='0400486024DEC000'
# The App's languages, Info.plist CFBundleLocalizations: macOS offers a per-app language in System Settings only for an app
# that lists them (#2406: "the app does not support additional languages"), as build_app.py GAME_LANGUAGES. Exactly the
# languages of the RomFS's Mals message archives (assets/romfs-v131072.tsv.gz: JPja, US/EUen, US/EUes, US/EUfr, USpt,
# EUde, EUit, EUnl, EUru, EUpl, KRko, CNzh, TWzh), each reached by runtime/game_language.h (tests/test_oot_languages.py).
APP_LOCALIZATIONS=('en','ja','fr','de','es','it','nl','ru','pl','ko','zh-Hans','zh-Hant','pt-BR')

def build_helpers():
    root=str(GAME.parents[1])
    if root not in sys.path:sys.path.insert(0,root)
    import build_app
    return build_app

TREE_SKIP=('__pycache__','*.pyc','.venv','build','extracted','rewritten','analysis','Gen')   # the build's own output and caches (Gen: ios/Gen, the device seed and its compiled-library cache)

def sync_tree(source,tree):
    """The work folder's copy of games/oot mirrors the checkout: files are copied (linked folders, the shared graphics
    layer and zeldaVR, as their contents), and a file or folder the checkout no longer has is deleted. A copy that only
    added files kept another branch's nvn_pool_sources.m, which the Makefile's wildcard compiled with this checkout's
    headers (2026-11-13). The names in TREE_SKIP are neither copied nor deleted."""
    import fnmatch
    shutil.copytree(source,tree,dirs_exist_ok=True,ignore=shutil.ignore_patterns(*TREE_SKIP))
    skip=lambda name:any(fnmatch.fnmatch(name,p) for p in TREE_SKIP)
    for here,dirs,files in os.walk(tree,topdown=True):
        rel=Path(here).relative_to(tree)
        dirs[:]=[d for d in dirs if not skip(d)]
        for name in list(dirs):
            if not (source/rel/name).exists():shutil.rmtree(Path(here)/name);dirs.remove(name)
        for name in files:
            if not skip(name) and not (source/rel/name).exists():(Path(here)/name).unlink()

def sha(path):
    h=hashlib.sha256()
    with Path(path).open('rb') as f:
        while data:=f.read(8<<20):h.update(data)
    return h.hexdigest()

# make judges by file times only. A work folder whose objects are newer than the sources it is given (built by a newer
# checkout, then updated from an older one, such as a Launcher's bundled code) kept its old program: 2026-11-19 the
# nxport copy's v29 runtime stayed ("make: Nothing to be done") while an update from fab08820 re-made the seed as v28,
# and all 29,124 pipelines failed with "Startup shader seed identity is invalid". So the runtime is built anew (make -B)
# whenever the content of its sources differs from the last build's, whatever their times.
RUNTIME_SOURCE_SUFFIXES=frozenset(('.c','.h','.m','.mm','.S','.inc','.plist','.metal'))
RUNTIME_SOURCE_SKIP=frozenset(('tests','ios','assets','prebuilt','docs','scripts','__pycache__'))   # top-level folders make never reads
RUNTIME_STAMP='runtime-source.sha256'   # in the work folder's build/, beside the program
RUNTIME_EXTERNAL_FILES=tuple(Path('../totk/runtime')/name for name in
                             ('cheats.c','cheat_vm.c','cheat_vm.h','cheat_names_zh.h','cheats_mng.h'))

def runtime_source_digest(root=None):
    """One digest of every file the runtime's make can read under root (sources, headers, Makefile), by path and content;
    symbolic links followed (third_party, zeldaVR), each real folder once; includes the shared Atmosphère cheat engine."""
    root=Path(root or GAME);h=hashlib.sha256();seen=set()
    for top,dirs,files in os.walk(root,followlinks=True):
        real=os.path.realpath(top)
        if real in seen:dirs[:]=[];continue
        seen.add(real)
        rel=Path(top).relative_to(root)
        dirs[:]=sorted(d for d in dirs if not (rel==Path('.') and d in RUNTIME_SOURCE_SKIP))
        for name in sorted(files):
            if name=='Makefile' or Path(name).suffix in RUNTIME_SOURCE_SUFFIXES:
                h.update(f'{rel/name}\0{sha(Path(top)/name)}\n'.encode())
    for rel in RUNTIME_EXTERNAL_FILES:
        if (root/rel).is_file():   # make itself stops when one is missing
            h.update(f'{rel.as_posix()}\0{sha(root/rel)}\n'.encode())
    return h.hexdigest()

def prebuilt_runtime(work):
    """The release's prebuilt runtime and pool sources reader in work/build (tools/prebuilt.py, made from this very
    source; user 2026-11-22: "时之笛的运行时改成发布时编好"), or False: a checkout, which compiles them."""
    sys.path.insert(0,str(GAME.parents[1]))
    import tools.prebuilt as prebuilt
    return all(prebuilt.keep_placed(GAME.parents[1],name,work/'build'/made) for name,made in prebuilt.OOT_PROGRAMS.items())

def step_runner(work,env,tree):
    """run(cmd,name[,cwd]): one step of the build, its whole output in <work>/logs/<name>.log. A failure is a ValueError
    naming the step and its log (tools/port_app/adapter.run_logged): build_app.py and update_runtime.py print it as the
    ERROR line and MNG Launcher sends that log with the error report. subprocess.run(check=True) left a Python traceback
    and no step log: reports 32-34 of 2026-12-14 said only that import_nup.py "returned non-zero exit status"."""
    def run(cmd,name,cwd=tree):
        print(name,flush=True)
        adapter.run_logged(cmd,work,name,env=env,cwd=cwd)
    return run

def build_runtime(work,log,jobs,env):
    """make the runtime into work/build; with -B when the sources' content is not the last build's (above). The
    release's prebuilt programs when the source has them: nothing is compiled."""
    stamp=work/'build'/RUNTIME_STAMP
    digest=runtime_source_digest()
    if prebuilt_runtime(work):
        stamp.parent.mkdir(parents=True,exist_ok=True);stamp.write_text(digest+'\n')
        return
    import tools.prebuilt as prebuilt
    prebuilt.compiler_needed('the Ocarina of Time runtime')
    old=stamp.read_text().strip() if stamp.is_file() else ''
    cmd=['make','-C',str(GAME),'WORK='+str(make_path(work,'oot')),'-j'+str(jobs)]
    if old!=digest:
        cmd.append('-B')
        print('runtime: built anew, '+('its sources differ from the last build' if old else 'no record of the sources it was built from'),flush=True)
    adapter.run_to_log(cmd,log,Path(log).stem,env=env,cwd=work)   # a failure names the log (step_runner)
    stamp.parent.mkdir(parents=True,exist_ok=True);stamp.write_text(digest+'\n')

def binary_chain(program):
    """The translation chain a runtime program was built with: its MNG_SHADER_CHAIN= mark (nvn_mtl.m), None without one."""
    m=re.search(rb'MNG_SHADER_CHAIN=([\x21-\x7e]+)',Path(program).read_bytes())
    return m[1].decode() if m else None

def check_runtime_chain(program,chain):
    """Refuse a runtime of another chain than the seed's before anything is built from them: its pipelines all fail."""
    have=binary_chain(program)
    if have!=chain:
        raise ValueError(f'the runtime {program} is of translation chain {have}, the shader seed of {chain}: '
                         'build the runtime from the same sources as the seed (update again; the runtime is rebuilt when its sources differ)')

def _script(name):
    """games/oot/scripts/<name>.py by its path (games/totk/scripts may hold a module of the same name)."""
    import importlib.util
    spec=importlib.util.spec_from_file_location('oot_'+name,GAME/f'scripts/{name}.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);return module

romfs_pin=_script('romfs_pin')

def imported_romfs(tree):
    """The RomFS image this tree imported (its index.json): the shader seed is translated from it and the game-data marker
    names it. Not a pinned image: two retail dumps of update 131072 pack to different images (#2009, #2011)."""
    index=json.loads((Path(tree)/'extracted/oot/romfs/index.json').read_text())
    return dict(sha256=index['romfs_sha256'],size=index['romfs_size'])

def clone_file(source, destination):
    """APFS copy-on-write keeps the verified game image independent without duplicating disk blocks."""
    import ctypes
    source=Path(source);destination=Path(destination)
    destination.parent.mkdir(parents=True,exist_ok=True)
    libc=ctypes.CDLL('/usr/lib/libSystem.B.dylib',use_errno=True)
    clone=libc.clonefile;clone.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.c_int];clone.restype=ctypes.c_int
    if clone(os.fsencode(source),os.fsencode(destination),0):
        if shutil.disk_usage(destination.parent).free<source.stat().st_size+(1<<30):
            raise OSError('APFS cloning unavailable and insufficient space for '+str(source))
        shutil.copy2(source,destination)
    return str(destination)

def bundle_shaders():
    """The App carries the offline seed, the Metal libraries (every shader; OOT_SHADER_SUBSET=listed for test builds:
    shader_subset) and the pipeline archive. User 2026-11-08: no translated shaders while the port changes; 2026-11-09:
    "不要编译全部着色器 … 用我最近玩的 … 管线要全部预热", "只要 我一直用的 我收集的", "为什么不能和以前一样 自动";
    2026-11-10: "用户要编译 预热全部着色器。测试只预热我的". OOT_BUNDLE_SHADERS=0 leaves the shaders out (each translated
    at first use)."""
    return shader_mode()!='none'

SHADER_MODES=('full','title','none')

def shader_mode(app=None):
    """How many shaders the App carries (user 2026-11-13, MNG Launcher's 快速启动): 'full' every one (the player's build),
    'title' only those the shared list's title rows name, so packaging takes minutes and the rest are translated and
    compiled by the game at first use (MNG Launcher's 补全着色器 fills them in later: update_shaders), 'none' none
    (OOT_BUNDLE_SHADERS=0, the older test build). OOT_SHADERS chooses for a build; an update keeps what the App records
    (MNGShaders in its Info.plist) unless OOT_SHADERS is given."""
    want=os.environ.get('OOT_SHADERS','')
    if not want and app is not None:
        try:want=plistlib.loads((Path(app)/'Contents/Info.plist').read_bytes()).get('MNGShaders','')
        except (OSError,ValueError):want=''
    if not want:want='none' if os.environ.get('OOT_BUNDLE_SHADERS','1')=='0' else 'full'
    if want not in SHADER_MODES:raise ValueError(f'OOT_SHADERS={want}: one of '+', '.join(SHADER_MODES))
    return want

def shader_dirs(tree, mode='full'):
    """(seed, Metal libraries, suffix) of a build's shaders: a 'title' build keeps its own (shader-seed-title,
    shader-libs-title, and with the suffix its pipeline cache, warm lists, archive files and shader data bundle), so it
    never replaces or prunes a full build's. 2026-11-13: a title build in the full build's work folder deleted 3,081
    pipeline archive files of the full build and cut its libraries' record to 33 shaders, so the next full update would
    have built 23,710 pipelines and 42,895 libraries again."""
    suffix='-title' if mode=='title' else ''
    return tree/f'build/shader-seed{suffix}/oot',tree/f'build/shader-libs{suffix}',suffix

def title_shader_file(tree, shared):
    """The shaders of the shared list's title rows and of its compute, tile-read and mesh pipelines (shader_list.py
    quick_keys), written for prepare_ns2_seed.py --only (a 'title' build): the packaging then warms those pipelines too."""
    lst=oot_shader_list().ShaderList.load(shared)
    if not lst.title_keys():raise ValueError(f'{shared} has no title rows (flag t): a quick build has nothing to take; record them first (TOTK_PSO_CAPTURE, shader_list.py merge --title)')
    keys=lst.quick_keys()
    path=tree/'build/shader-seed-title.txt';path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text(''.join(k+'\n' for k in sorted(keys)))
    print(f'quick build: the {len(keys)} shaders of the title rows and the compute, tile-read and mesh pipelines; the game translates the rest at first use',flush=True)
    return path

def oot_shader_list():
    """games/oot/scripts/shader_list.py, imported by its path: "import shader_list" can give TOTK's module of the same name
    (another script put games/totk/scripts first, or imported it already), which does not know mesh (M) rows."""
    import importlib.util
    if 'oot_shader_list' not in sys.modules:
        spec=importlib.util.spec_from_file_location('oot_shader_list',GAME/'scripts/shader_list.py')
        module=importlib.util.module_from_spec(spec);sys.modules['oot_shader_list']=module;spec.loader.exec_module(module)
    return sys.modules['oot_shader_list']

def contrib_folder():
    """<clone>/shader-list-contribution (MNG_CONTRIB_FOLDER overrides), as build_app.py contrib_folder: where the launcher
    keeps the contribution file (shader-list-contribution-oot.txt, app/launcher.m contrib_file), which the game contributes
    over HTTPS when the player lets it. Made here if missing."""
    folder=Path(os.environ.get('MNG_CONTRIB_FOLDER') or GAME.parents[1]/'shader-list-contribution')
    folder.mkdir(parents=True,exist_ok=True)
    return folder

# The Mac agent an iOS build installed until 2026-11-10 (ios/tools/shader_contrib_watch.py, Ocarina of Time's own): while
# an iPhone / iPad was connected it asked to send the device's shaders in a GitHub issue. The devices contribute over HTTPS
# on their own now (totk_contrib_upload.h) and the script is gone, so a build takes the agent off (as build_app.py does).
DEVICE_REMINDER_LABEL='org.macnativegames.oot.ios-shader-contrib'

def remove_device_reminder():
    agent=Path.home()/f'Library/LaunchAgents/{DEVICE_REMINDER_LABEL}.plist'
    if not agent.exists():return
    subprocess.run(['launchctl','bootout',f'gui/{os.getuid()}/{DEVICE_REMINDER_LABEL}'],capture_output=True)
    agent.unlink(missing_ok=True)
    print('removed the old Mac reminder for iPhone / iPad shader contributions: the devices contribute on their own now',flush=True)

def resolve_lists(tree, folder, logs, shared=None, mode='full'):
    """The App's warm-up lists beside build/shader-map.tsv, build/pso_manifest.tsv and build/pso_title.tsv: the shared
    list's rows of this game, each variant named as the seed serves its bind state (scripts/shader_list.py resolve), as
    build_app.py resolve_lists makes them for every game it packages. The Mac runtime reads the lists in the shader map's
    folder (nvn_mtl.m warm_start, pso_user_record, pso_contribute) and the launcher prunes the contribution file against them
    (app/launcher.m, totk_shader_contrib.h totk_contrib_prune). With them only in the seed (prepare_ns2_seed.py) every
    pipeline the game drew was written as one the list lacks (2026-11-10: 3,091 rows, 3,040 of them in the list) and the
    title list was never read (user: "要统一").
    Written once per package into folder and returned as (pso_title.tsv, pso_manifest.tsv): the pipeline archive is built
    from these same files and the App carries them (package_app). The seed's own copies are of the list the seed was
    translated with; a fast update keeps that seed, so on 2026-11-11 the archive had 2,957 listed render pipelines of the
    11-09 list while the App's lists named 7,516."""
    seed=shader_dirs(tree,mode)[0];shared=Path(shared) if shared else tree/'assets/shader_list.tsv'   # shared: shader_update.py's download
    folder=Path(folder);folder.mkdir(parents=True,exist_ok=True)
    title,manifest=folder/'pso_title.tsv',folder/'pso_manifest.tsv'
    for path in (title,manifest):path.unlink(missing_ok=True)   # never an older package's file
    log=Path(logs)/'shader-list-resolve.log'
    adapter.run_to_log([sys.executable,'-I','-B',GAME/'scripts/shader_list.py','resolve',seed,shared,manifest,title],log,'shader-list-resolve',cwd=GAME)
    for path in (title,manifest):
        if not path.is_file():raise ValueError(f'the shader list resolve wrote no {path}; see {log}')
    print(log.read_text().strip(),flush=True)
    return title,manifest

def listed_shader_keys(seed, shared, compute):
    """The shaders whose Metal libraries the Mac App carries: every shader the seed's resolved warm-up lists use (a render,
    tile or mesh row names its stages inside its hex key: shader_list.row_variants), the shared list's own variants (its
    V rows) and every compute shader (the compute pipeline archive must be complete). The others are compiled by the game
    at first use. On 2026-11-09 this held all 5,923 shaders picked by hand (the ones played + the warm-up lists)."""
    row_variants=oot_shader_list().row_variants
    keys=set()
    for row in compute:keys.update(name[:64] for name in row_variants(row.split('\t')))
    for path in (Path(seed)/'pso_title.tsv',Path(seed)/'pso_manifest.tsv'):
        if not path.is_file():continue
        for line in path.read_text().splitlines():
            if line and not line.startswith('#'):keys.update(name[:64] for name in row_variants(line.split('\t')))
    if Path(shared).is_file():
        keys.update(line.split('\t')[1] for line in Path(shared).read_text().splitlines() if line.startswith('V\t'))
    return keys

def shader_subset(tree, shared, env=None):
    """Which Metal libraries a full build compiles (user 2026-11-10: "用户要编译 预热全部着色器。测试只预热我的"): a
    player's build compiles every shader (unset); OOT_SHADER_SUBSET=listed, for the test builds, the shaders the list uses
    (listed_shader_file); a path, the keys in that file. None means every shader."""
    want=(os.environ if env is None else env).get('OOT_SHADER_SUBSET','')
    if want in ('','all'):return None
    return listed_shader_file(tree,shared) if want=='listed' else want

def listed_shader_file(tree, shared):
    """listed_shader_keys of this build's seed, written for build_shader_libs.py --only."""
    scripts=str(GAME/'scripts')
    if scripts not in sys.path:sys.path.insert(0,scripts)
    from prepare_compute_pipelines import compute_rows
    seed=tree/'build/shader-seed/oot'
    keys=listed_shader_keys(seed,shared,compute_rows(seed))
    path=tree/'build/shader-libs-listed.txt';path.write_text(''.join(k+'\n' for k in sorted(keys)))
    print(f'Metal libraries: {len(keys)} shaders the list uses (OOT_SHADER_SUBSET=listed; unset compiles every one)',flush=True)
    return str(path)

def verify_shader_resources(tree, mode='full'):
    """Check every prepared variant/library and bind both manifests into the normal build record."""
    seed,libraries,_=shader_dirs(tree,mode)
    if not seed.exists():return None   # explicit development packages from before offline preparation
    metadata=json.loads((seed/'seed-manifest.json').read_text())
    chain=re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: oot\b',(GAME/'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())[1]   # the shared layer's line for this game
    imported=imported_romfs(tree)   # the seed is translated from this tree's own RomFS image (#2009: images differ by dump)
    if (metadata.get('version')!='oot' or metadata.get('source_romfs_sha256')!=imported['sha256'] or
        metadata.get('translator_sha256')!=sha(GAME/'prebuilt/macos-arm64/totk_xlate') or
        metadata.get('chain')!=chain or not metadata.get('all_default') or
        metadata.get('nvn_depth_mode')!='minus-w' or not metadata.get('corpus_shaders') or
        metadata.get('translated_default')!=metadata['corpus_shaders']):
        raise ValueError('OOT shader seed is incomplete or belongs to another translation context')
    libs=json.loads((libraries/'libraries-manifest.json').read_text())
    if not libs.get('complete'):raise ValueError('OOT Metal libraries are incomplete')
    if '-fpreserve-invariance' not in libs.get('compiler','').split():raise ValueError('OOT Metal libraries lack position invariance')
    shared=build_helpers()
    known_seed=shared.seed_digests(seed);known_libs=shared.seed_digests(libraries)
    for name,want in metadata['files'].items():
        if Path(name).name!=name or shared.seed_sha256(seed,name,known_seed)!=want:raise ValueError('damaged shader seed: '+name)
        if name.endswith('_b.metal'):
            if libs.get('subset') and name not in libs['sources']:continue   # OOT_SHADER_SUBSET builds: compiled by the game at first use
            if libs['sources'].get(name)!=want:raise ValueError('library source differs from seed: '+name)
            library=want+'.metallib'
            if shared.seed_sha256(libraries,library,known_libs)!=libs['files'].get(library):raise ValueError('damaged Metal library: '+library)
    for library,want in libs['files'].items():
        if Path(library).name!=library or shared.seed_sha256(libraries,library,known_libs)!=want:
            raise ValueError('damaged Metal library: '+library)
    scripts=str(GAME/'scripts')
    if scripts not in sys.path:sys.path.insert(0,scripts)
    from prepare_shader_seed import record_verified
    record_verified(seed,metadata['files']);record_verified(libraries,libs['files'])
    record=dict(schema=1,chain=chain,nvn_depth_mode=metadata['nvn_depth_mode'],
                corpus_shaders=metadata['corpus_shaders'],shaders=metadata['shaders'],
                seed_manifest_sha256=sha(seed/'seed-manifest.json'),
                libraries_manifest_sha256=sha(libraries/'libraries-manifest.json'),compiler=libs['compiler'])
    # record_ns2_device_build already hashes every build/game-data/oot file.
    (tree/'build/game-data/oot/precompiled-shaders.json').write_text(json.dumps(record,indent=2)+'\n')
    return record

def c1_list(tree,mode='full'):
    """build/c1_bounded<suffix>.tsv: the seed's shaders whose computed c1 indexes are proven inside their shared span
    (tools/c1_bounds.py; 2026-11-16, 7,433 exclusive 64 KiB c1 buffers, 464 MB, in one session before). Made again only
    when the seed manifest changes, so an express update that keeps the seed takes the list as it is."""
    build_helpers()   # the repository on sys.path
    from tools.c1_bounds import write_list
    seed,_,suffix=shader_dirs(tree,mode)
    out=tree/f'build/c1_bounded{suffix}.tsv'
    rows,kept=write_list(str(seed),str(out),sha(seed/'seed-manifest.json'))
    print(f'   c1 list: {rows} shaders proven'+(' (seed unchanged, kept)' if kept else ''),flush=True)
    return out

def pool_list(work,tree,mode='full'):
    """build/pool_sources<suffix>.tsv: the pool proof (nvn_pool_sources.m) of every seed shader with a pooled read, made
    once here by the runtime's own code (tools/pool_sources_list.m, built with the runtime) instead of at every load
    (2026-11-18, user: "a"): one 200 KB shader took 40-70 ms, 99.6 s over the 40,659 translations, at every start's
    warm-up and at the first load in play. Made again only when the seed manifest or nvn_pool_sources.m changes (the
    first line names both). Every row is decoded again before the list is written (--verify)."""
    seed,_,suffix=shader_dirs(tree,mode)
    out=tree/f'build/pool_sources{suffix}.tsv'
    seed_sha,scan_sha=sha(seed/'seed-manifest.json'),sha(GAME/'third_party/d2r_gfx/gfx/nvn/nvn_pool_sources.m')
    if out.is_file():
        with out.open() as f:
            if f.readline().rstrip('\n')==f'# nvn pool sources v1 seed={seed_sha} scan={scan_sha}':
                print('   pool sources: seed and proof unchanged, kept',flush=True);return out
    tool=work/'build/pool-sources-list'
    if not tool.is_file():raise ValueError(f'{tool} is missing: the runtime build makes it (make -C games/oot)')
    subprocess.run([str(tool),str(seed),str(out),seed_sha,scan_sha,'--verify'],check=True)
    return out

# The bundle's shaders as image parts (shader-seed.img.NNN, shader-libs.img.NNN beside the two folders, at most
# IMAGE_PART bytes each; scripts/seed_image.py, read in place by totk_seed_image.h), not 128,674 seed files and 64,699
# libraries (2026-11-17, user: "继续做吧"): from the USB drive the App is on, a library first used in play cost an
# open() of 100 ms or more inside the replay (mtl4-2: 111 ms in lib_from_file), and the first camera turn into a new area
# stalled on batches of them. The folders keep only the other files (the manifests, the lists). IMAGE_LAYOUT is part of
# the bundle's stamp, so a bundle made before is made again once.
IMAGE_LAYOUT=1
IMAGE_PART=1<<30

def write_shader_images(seed,libraries,resources):
    """The seed's and the libraries' shader files into image parts in resources; the rest of the seed copied as files.
    Returns (seed files, libraries) in the images."""
    packer=_script('seed_image')
    (resources/'shader-seed').mkdir(parents=True,exist_ok=True);(resources/'shader-libs').mkdir(parents=True,exist_ok=True)
    every=[p.name for p in seed.iterdir() if p.is_file()]
    imaged=packer.image_names(every)
    for name in sorted(set(every)-set(imaged)):clone_file(seed/name,resources/'shader-seed'/name)
    packer.write_parts(seed,imaged,resources/'shader-seed',IMAGE_PART)
    manifest=json.loads((libraries/'libraries-manifest.json').read_text())
    libs=packer.image_names(manifest['files'])
    if len(libs)!=len(manifest['files']):raise ValueError('a library name the image does not take: '+str(sorted(set(manifest['files'])-set(libs))[:3]))
    packer.write_parts(libraries,libs,resources/'shader-libs',IMAGE_PART)
    clone_file(libraries/'libraries-manifest.json',resources/'shader-libs/libraries-manifest.json')
    return len(imaged),len(libs)

def shader_bundle(tree,record,mode='full'):
    """Seal the large immutable seed once, using the repository's nested-bundle layout."""
    seed,libraries,suffix=shader_dirs(tree,mode)
    shared=build_helpers();bundle=tree/f'build/shader-bundles/ShaderData-oot{suffix}.bundle'
    stamp=bundle.with_name(bundle.name+'.json')
    want={**{k:record[k]for k in ('seed_manifest_sha256','libraries_manifest_sha256')},'layout':IMAGE_LAYOUT}
    if (bundle/'Contents/_CodeSignature/CodeResources').is_file() and stamp.exists() and json.loads(stamp.read_text())==want:
        return bundle
    temporary=bundle.with_name(bundle.name+'.partial-'+str(os.getpid()))
    if temporary.exists():raise ValueError('unfinished shader bundle: '+str(temporary))
    resources=temporary/'Contents/Resources'
    t0=time.time();nseed,nlibs=write_shader_images(seed,libraries,resources)
    print(f'   shader data: {nseed} seed files and {nlibs} libraries written as image parts ({time.time()-t0:.0f} s)',flush=True)
    (temporary/'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier='org.macnativegames.oot.shaders.oot',CFBundleName='Startup shaders',
        CFBundlePackageType='BNDL',CFBundleShortVersionString='131072',CFBundleVersion='1')))
    subprocess.run(['codesign','--force','--sign','-',temporary],check=True)   # nested: not the app
    subprocess.run(['codesign','--verify','--strict',temporary],check=True)
    old=bundle.with_name(bundle.name+'.previous-'+str(time.time_ns()))
    if bundle.exists():bundle.rename(old)
    temporary.rename(bundle);stamp.write_text(json.dumps(want)+'\n')
    return bundle

# The App's pipeline archive as a signed bundle of its own and the helper bundles placed by signature: build_app.py's
# (pipeline_bundle, place_helper), shared with Tears of the Kingdom, Breath of the Wild, Bananza and Pokopia since
# 2026-11-16 (user: "四个游戏 都要支持"). The archive's record (compute-manifest.json, which names this runtime) stays out
# of the bundle: build/compute-manifest.json.
def pipeline_files_stamp(pipelines):
    return build_helpers().pipeline_files_stamp(pipelines)

def pipeline_bundle(tree,pipelines,suffix=''):
    logs=tree.parent/'logs';logs.mkdir(exist_ok=True)
    return build_helpers().pipeline_bundle(pipelines,tree/f'build/pipeline-bundles/Pipelines-oot{suffix}.bundle',
                                           f'org.macnativegames.oot.pipelines.oot{suffix.replace("-",".")}',logs)

def place_helper(bundle,app,installed):
    return build_helpers().place_helper(bundle,app,installed)

def pipeline_cache(folder, suffix):
    """The pipeline-archive tool's folder for one kind of App ('archive' full, 'archive-title' quick), kept from one chain
    to the next (user 2026-11-15: "mac会有同样问题吗？"). It was named after the chain, so every new chain began empty:
    v28's full update compiled all 28,714 pipelines in 2,546 s beside v27's folder, although only 18 of 18,661 shaders
    changed. The tool runs with TOTK_PAR_RECHECK=1 and Metal finds a pipeline only with the functions it was made from,
    so the changed ones are compiled again and the rest come from their files (totk_pipeline_archive.h
    par_same_identity). The first run takes over the newest chain-named folder of the same kind."""
    target=folder/('archive'+suffix)
    if target.exists():return target
    kind=lambda p:p.name.endswith('-title')==bool(suffix)
    old=[p for p in folder.iterdir() if p.is_dir() and p.name.startswith('oot-native-') and kind(p) and (p/'pipelines').is_dir()]
    if old:
        newest=max(old,key=lambda p:(p/'pipelines').stat().st_mtime)
        newest.rename(target)
        print(f'pipeline archive: {target.name} takes over {newest.name} (kept across chains; changed pipelines are compiled again)',flush=True)
    return target

def compute_pipeline_archive(work, tree, lists, mode='full'):
    """Build every seed compute pipeline and, with them, the render pipelines the App's warm-up lists name (lists: the
    pso_title.tsv / pso_manifest.tsv resolve_lists made from the current games/oot/assets/shader_list.tsv, the files the
    App carries), then package only a complete verified archive: every planned compute pipeline must be in the index; the
    render rows are reported."""
    scripts=str(GAME/'scripts')
    if scripts not in sys.path:sys.path.insert(0,scripts)
    from prepare_compute_pipelines import compute_rows
    from dev.game_slot import GameSlot
    seed,libraries,suffix=shader_dirs(tree,mode)
    rows=compute_rows(seed)
    folder=tree/'build/compute-pipelines';folder.mkdir(parents=True,exist_ok=True)
    plan=folder/'compute.tsv';plan.write_text('\n'.join(rows)+'\n')
    chain=json.loads((seed/'seed-manifest.json').read_text())['chain']
    check_runtime_chain(work/'build/oot-native',chain)
    cache=pipeline_cache(folder,suffix)   # a title build's own: its pruning never reaches the full build's files
    # Kept from one package to the next, also when the runtime changed: with TOTK_PAR_RECHECK=1 the tool makes every listed
    # pipeline against the archive (Metal compares the functions and state), so one this runtime describes otherwise is
    # compiled and written again and the rest come from their files (nvn_mtl.m mtl_pipeline_archive_tool, par_stale; user
    # 2026-11-11: "如何让 快速更新 不要这么容易失效"). Until then any runtime change threw it away: 17 min for 21,330 pipelines.
    logs=work/'logs';logs.mkdir(exist_ok=True)
    log=logs/'compute-pipelines.log'
    # TOTK_SHADER_LIBS_DIR: the libraries this App carries (a quick App's shader-libs-title), not TOTK_NATIVE_DIR's
    # shader-libs, the full build's: Metal finds an archived pipeline only with the very library binary it was made from
    env=dict(os.environ,TOTK_NATIVE_DIR=str(tree/'build'),TOTK_SHADER_CACHE=str(cache),TOTK_SHADER_LIBS_DIR=str(libraries),
             TOTK_SHADER_SEED_DIR=str(seed),TOTK_PIPELINE_ARCHIVE_HOST='1',TOTK_DEBUG_LOG='1',TOTK_PAR_RECHECK='1')
    lists_sha256={p.name:sha(p) for p in lists}   # check_archive_lists compares them with the files the App carries
    lists=[p for p in lists if p.is_file() and any(l and not l.startswith('#') for l in p.read_text().splitlines())]
    render_rows=sum(1 for p in lists for l in p.read_text().splitlines() if l.startswith(RENDER_ROWS))
    mesh_rows=sum(1 for p in lists for l in p.read_text().splitlines() if l.startswith(MESH_ROWS))
    print(f'Preparing {len(rows)} compute pipelines, {render_rows} listed render pipelines and {mesh_rows} listed mesh pipelines before packaging',flush=True)
    with GameSlot(owner='build',purpose='OOT offline pipelines',expect_seconds=3600),log.open('w') as f:
        tool=subprocess.run([work/'build/oot-native',tree/'rewritten/oot','pipeline-archive',plan,*lists],
                       cwd=tree,env=env,stdout=f,stderr=subprocess.STDOUT)   # exit 1 when any row failed: judged from its report below
    reports=[json.loads(line) for line in log.read_text().splitlines() if line.startswith('{"render":')]
    if not reports and tool.returncode<0:   # macOS or somebody ended the tool (report 2202: SIGKILL): the game is packaged, as Tears
        # of the Kingdom's is (build_app.py mac_pipelines); what the tool had written stays for the next packaging
        print(f"[RED] the pipeline archive tool was ended by signal {-tool.returncode}: the game's first start makes the pipelines instead; see {log}",flush=True)
        return None
    if not reports:raise ValueError(f'pipeline archive exit {tool.returncode} without a completion report; see {log}')
    report=reports[-1]
    check_archive_libraries(report,libraries)
    # Not every pipeline has to be there (2026-12-25; as Tears of the Kingdom's archive, build_app.py mac_pipelines): the
    # game builds a missing one when it needs it. A file Metal did not write (6 reports, M1 and M2) or a compute shader its
    # compiler dies on (7 reports, all M5 with macOS 26; the same shaders compile with macOS 27's compiler) used to throw
    # away an hour or more of finished pipelines and leave the player without the game.
    if not any(report.get(k) for k in('render','compute','mesh','kept')):raise ValueError('the pipeline archive tool made none: '+str(report))
    if report['write_failed']:print(f"[RED] {report['write_failed']} archive files were not written, the game makes those pipelines itself; see {log}",flush=True)
    if report['failed']:print(f"[RED] {report['failed']} listed pipelines were not built; see {log}",flush=True)
    target=tree/f'build/pipelines{suffix}'
    try:   # the last record: an archive file of the same name, size and modification time keeps its digest (below)
        previous=json.loads((target/'compute-manifest.json').read_text())
        known={n:(d,tuple(previous.get('file_identity',{}).get(n,())))for n,d in previous.get('files',{}).items()}
    except (OSError,ValueError,AttributeError):
        known={}
    count=build_helpers().mac_pipeline_files(cache/'pipelines',target,report['arch'],chain)
    expected={'c'+hashlib.sha256(row[2:].encode()).hexdigest()[:40]for row in rows}
    index=target/f"pipelines-{report['arch']}.tsv"
    actual={line.split('\t')[0]for line in index.read_text().splitlines()} if index.exists() else set()
    missing=missing_compute(rows,actual)
    if missing:print('[RED] '+missing_compute_message(missing,report['arch'],log),flush=True)
    mesh_indexed=sum(1 for key in actual if key.startswith(MESH_KEY))
    if mesh_rows and not mesh_indexed:raise ValueError(f'the pipeline archive holds none of the {mesh_rows} listed mesh pipelines; see {log}')
    if mesh_indexed<mesh_rows:print(f'[RED] {mesh_rows-mesh_indexed} of {mesh_rows} listed mesh pipelines are not in the archive; see {log}',flush=True)
    # The archive files' digests: an archive file clone keeps the time of the file the tool wrote (mac_pipeline_files), so
    # one of the last record's name, size and time keeps its digest; the rest (the index files, rewritten every time, and
    # archives the tool wrote again) are read, on all cores. Reading all 3,791 files (6.8 GB) again took part of every
    # express update's ~23 s outside the fill (2026-11-16).
    def file_digest(p):
        st=p.stat();ident=(st.st_size,st.st_mtime_ns)
        old=known.get(p.name)
        return (old[0] if p.suffix in ('.metalarchive','.mtl4a') and old and old[1]==ident else sha(p)),ident
    import concurrent.futures
    names=sorted(p for p in target.iterdir() if p.is_file() and p.name!='compute-manifest.json')
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        digests=dict(zip((p.name for p in names),pool.map(file_digest,names)))
    report.update(planned=len(rows),listed_render=render_rows,listed_mesh=mesh_rows,mesh_indexed=mesh_indexed,lists=[p.name for p in lists],lists_sha256=lists_sha256,indexed=count,chain=chain,
                  plan_sha256=sha(plan),runtime_sha256=sha(work/'build/oot-native'),
                  files={n:d for n,(d,_) in digests.items()},file_identity={n:list(i) for n,(_,i) in digests.items()})
    (target/'compute-manifest.json').write_text(json.dumps(report,indent=2)+'\n')
    return target

def patched_shaders(tree,mode='full'):
    """build/patched-shaders<suffix>.pack: the patched shader sources the pipeline-archive tool compiled (its folder's
    variants/<SHA-256>.metal, nvn_mtl.m variant_record), which the App compiles before the title instead of in play
    (nvn_patched_ahead.h). Raw deflate, a zero byte after each text. A file whose name is not its digest is left out.
    None when there is none: the App then has no pack and compiles them when first drawn, as before."""
    import zlib
    suffix=shader_dirs(tree,mode)[2]
    texts=[]
    for p in sorted((tree/f'build/compute-pipelines/archive{suffix}/variants').glob('*.metal')):
        text=p.read_bytes()
        if text and b'\0' not in text and hashlib.sha256(text).hexdigest()==p.stem:texts.append(text)
    if not texts:return None
    packer=zlib.compressobj(6,zlib.DEFLATED,-15)
    out=tree/f'build/patched-shaders{suffix}.pack';part=out.with_name(out.name+'.part')
    part.write_bytes(packer.compress(b''.join(t+b'\0' for t in texts))+packer.flush());os.replace(part,out)
    print(f'   patched shaders: {len(texts)} compiled before the title, {out.stat().st_size/1e6:.0f} MB',flush=True)
    return out

RENDER_ROWS=('R\t','B\t','T\t')   # the warm rows that are render pipelines (shader_list.py row kinds)
MESH_ROWS=('M\t',)                 # mesh pipelines: archived since 2026-11-11 (nvn_mesh_tasks.inc mtk_archive_key)
MESH_KEY='m'                       # their archive keys ('m' + 40 hex; render keys are hex, compute keys 'c' + hex)
WARM_LISTS=('pso_title.tsv','pso_manifest.tsv')
MICROPHONE_USAGE=('With the microphone switched on in the settings panel, you can play the ocarina into it '
                  '(the game\'s Ocarina Mic Input option). Nothing is recorded or sent anywhere.')

def check_archive_libraries(report, libraries):
    """The pipeline archive must be made from the libraries the App carries: Metal takes an archived pipeline only with the
    very library binary it was compiled from. 2026-11-15: the packaging tool loaded the full build's libraries for a quick
    App (494 of its 537 differ in bytes); the game's Metal refused 531 of the 602 archived pipelines ("Unable to find
    function main0") and compiled them all again before the title (134 s). report: the tool's JSON line, which names the
    folder it loaded them from (libs). Raises ValueError when it is not this App's."""
    used=report.get('libs')
    if not used:raise ValueError('the pipeline archive tool did not name the libraries it built from (libs): rebuild the runtime')
    if Path(used).resolve()!=Path(libraries).resolve():
        raise ValueError(f'the pipeline archive was built from the libraries in {used}, not from the ones this App carries ({libraries})')

def check_archive_lists(build):
    """The App's pipeline archive must be built from the warm-up lists the App carries (build/pso_title.tsv,
    build/pso_manifest.tsv). On 2026-11-11 a fast update built it from the seed's older list: 2,957 render pipelines in
    the archive, 7,516 in the App's lists, so 4,559 were compiled at the first start. Raises ValueError naming what
    differs; an App without a pipeline archive has nothing to check. The record is build/compute-manifest.json since the
    archive went into its own bundle (pipeline_bundle, 2026-11-16); build/pipelines/compute-manifest.json in an older App."""
    build=Path(build);record=build/'compute-manifest.json'
    if not record.is_file():record=build/'pipelines/compute-manifest.json'
    if not record.is_file():return
    report=json.loads(record.read_text())
    want=report.get('lists_sha256')
    if not isinstance(want,dict) or sorted(want)!=sorted(WARM_LISTS):
        raise ValueError(f'{record} does not name the warm-up lists it was built from (lists_sha256): package again')
    for name in WARM_LISTS:
        path=build/name
        if not path.is_file():raise ValueError(f'the App has no {path}')
        if sha(path)!=want[name]:raise ValueError(f'the pipeline archive was built from another {name} than the App carries ({path})')
    for field,kinds,what in (('listed_render',RENDER_ROWS,'render'),('listed_mesh',MESH_ROWS,'mesh')):
        rows=sum(1 for name in WARM_LISTS for line in (build/name).read_text().splitlines() if line.startswith(kinds))
        if report.get(field)!=rows:
            raise ValueError(f"the pipeline archive planned {report.get(field)} listed {what} pipelines, the App's lists name {rows}")

TRANSLATOR_FILES=(('totk_xlate','totk_xlate.sha256'),('oot_write_proof.dylib','oot_write_proof.dylib.sha256'))

def install_translator(tree):
    """This repository's shader translator and proof analyzer (checked against their .sha256) into the work tree's
    build/shader-service, which package_app copies into the App: the program the game runs to translate a shader or
    variant its seed lacks. Called by every path that packages: the full build, update_runtime and update_shaders.
    2026-11-16 (user: "极速更新 有bug？" / "修 1234"): only the full build installed it, while every update made the seed
    again with the repository's translator (prepare_ns2_seed.py uses its own copy), so the express updates since 11-15
    shipped the seed of translator 9845718d with the in-game translator 3b26a94d of 11-11 (before chain v28's mesh fix
    and the HMMA fix). Unchanged files stay; a changed one is a new file, never written over a program macOS ran."""
    service=tree/'build/shader-service';service.mkdir(parents=True,exist_ok=True)
    prebuilt=GAME/'prebuilt/macos-arm64'
    for name,checksum in TRANSLATOR_FILES:
        want=(prebuilt/checksum).read_text().split()[0]
        if sha(prebuilt/name)!=want:raise ValueError(f'{prebuilt/name} does not match {checksum}: check it out again')
        target=service/name
        if target.is_file() and sha(target)==want:continue
        temporary=service/(name+'.new');temporary.unlink(missing_ok=True)
        shutil.copy2(prebuilt/name,temporary);os.replace(temporary,target)
        print(f'shader translator: {name} installed from this repository ({want[:12]})',flush=True)
    shutil.copy2(prebuilt/'SPIRV-Tools.LICENSE',service/'SPIRV-Tools.LICENSE')

def check_translator(tree,mode):
    """The App's in-game translator (build/shader-service/totk_xlate) is the one its seed was translated with
    (seed-manifest.json translator_sha256); otherwise the seed's shaders and the ones translated in play differ in
    translator, and the device cache named after the seed's translation context holds the other's (install_translator)."""
    manifest=shader_dirs(tree,mode)[0]/'seed-manifest.json'
    want=json.loads(manifest.read_text()).get('translator_sha256')
    service=tree/'build/shader-service/totk_xlate'
    have=sha(service) if service.is_file() else None
    if not want or have!=want:
        raise ValueError(f"the App's shader translator {service} ({(have or 'missing')[:12]}) is not the one its seed was "
                         f"translated with ({(want or 'not recorded')[:12]}, {manifest}): not packaged")

def write_app_main_build_id(tree,app_data):
    build_helpers().write_main_build_id(tree/'extracted/oot/exefs/main',
                                        app_data/'extracted/oot/exefs/main.build-id')

def package_app(work,tree,out,game_data_mode='app',game_data_folder=None,shared=None,mode=None):
    """Stage a sealed App containing its runtime data, then replace the closed App. mode: shader_mode, recorded in the
    App (MNGShaders) for its updates and MNG Launcher."""
    mode=mode or shader_mode()
    clock=[time.monotonic()]
    def took(what):   # every part's time in the log (user 2026-11-16: "极速更新 还是 太慢 看看如何优化")
        now=time.monotonic();print(f'   {what}: {now-clock[0]:.1f} s',flush=True);clock[0]=now
    shader_record=verify_shader_resources(tree,mode) if mode!='none' else None
    if shader_record:check_translator(tree,mode)   # never an App whose in-game translator is not its seed's
    took('shader resources checked')
    suffix=shader_dirs(tree,mode)[2]
    lists=resolve_lists(tree,tree/f'build/warm-lists{suffix}',work/'logs',shared,mode)   # one resolve of the current list: the archive and the App's build/ use it
    took('warm-up lists resolved')
    c1=c1_list(tree,mode) if shader_record else None
    took('c1 list')
    pools=pool_list(work,tree,mode) if shader_record else None
    took('pool sources')
    pipelines=compute_pipeline_archive(work,tree,lists,mode) if shader_record else None
    took('pipeline archive')
    patched=patched_shaders(tree,mode) if shader_record else None   # after the archive: the tool writes the sources
    took('patched shaders')
    prepared=shader_bundle(tree,shader_record,mode) if shader_record else None
    piped=pipeline_bundle(tree,pipelines,suffix) if pipelines else None
    took('shader data and pipeline bundles')
    opening_overlay=tree/'extracted/oot/opening-patches'
    subprocess.run([sys.executable,GAME/'scripts/make_opening_overlay.py','--romfs',tree/'extracted/oot/romfs',
                    '--output',opening_overlay],check=True)
    took('opening overlay')
    vr_rig=tree/'extracted/oot/vr-rig'   # Link's two models for the VR body; a game without them plays on with him drawn whole
    made=subprocess.run([sys.executable,GAME/'scripts/make_vr_rig.py','--romfs',tree/'extracted/oot/romfs','--output',vr_rig])
    if made.returncode:print('   VR models could not be made: first person in VR shows his whole body',flush=True)
    took('VR models')
    vr_icons=tree/'extracted/oot/vr-icons'   # the game's item icons for the VR item wheel; without them it shows the names
    iconed=subprocess.run([sys.executable,GAME/'scripts/make_vr_icons.py','--romfs',tree/'extracted/oot/romfs','--output',vr_icons])
    if iconed.returncode:print('   VR item icons could not be made: the VR item wheel shows names',flush=True)
    took('VR item icons')
    place_names=tree/'extracted/oot/place-names.json'   # the game's Chinese names for the 瞬移 page; without them it is English
    named=subprocess.run([sys.executable,GAME/'scripts/make_place_names.py','--romfs',tree/'extracted/oot/romfs','--output',place_names])
    if named.returncode:print('   瞬移: the game\'s Chinese names could not be read: the page shows English names',flush=True)
    took('瞬移 names')
    temporary=build_helpers().new_app_staging(out)
    mac=temporary/'Contents/MacOS';res=temporary/'Contents/Resources';data=res/'totk'
    mac.mkdir(parents=True);data.mkdir(parents=True)
    clone_file(work/'build/oot-native',mac/'OcarinaOfTime')
    if piped:   # the archive in its own signed bundle, read through build/pipelines (totk_pipeline_archive.h exe_rel("pipelines"))
        kept=place_helper(piped,temporary,out)
        link=data/'build/pipelines';link.parent.mkdir(parents=True,exist_ok=True)
        link.symlink_to(os.path.relpath(temporary/'Contents/Helpers'/piped.name/'Contents/Resources/pipelines',link.parent))
        clone_file(pipelines/'compute-manifest.json',data/'build/compute-manifest.json')   # its record: names this runtime, changes every time
        print('   pipeline archive: '+('unchanged, moved in from the installed App' if kept else 'bundle cloned in'),flush=True)
    for rel in ('build/game-data/oot','build/shader-service','extracted/oot/exefs',
                'extracted/firmware/shared-fonts'):
        shutil.copytree(tree/rel,data/rel,copy_function=clone_file)
    write_app_main_build_id(tree,data)
    # Runtime libraries are addressed by the exact MSL source hash. Carry any
    # libraries prepared by the build so a new translation chain does not make
    # the player's first start compile those sources synchronously again.
    libraries=tree/'build/shader-libs'
    if prepared:
        kept=place_helper(prepared,temporary,out)   # 193,375 files: the installed App's moved in when they are the same
        build_helpers().link_shader_data(temporary,data,prepared.name)
        print('   shader data: '+('unchanged, moved in from the installed App' if kept else 'bundle cloned in'),flush=True)
    elif libraries.is_dir():
        shutil.copytree(libraries,data/'build/shader-libs',copy_function=clone_file)
    shutil.copytree(tree/'extracted/oot/romfs',data/'extracted/oot/romfs',copy_function=clone_file,
                    ignore=shutil.ignore_patterns('romfs.bin','.romfs-verified*'))
    shutil.copytree(opening_overlay,data/'extracted/oot/romfs-patches',copy_function=clone_file)
    if not made.returncode:shutil.copytree(vr_rig,data/'extracted/oot/vr-rig',copy_function=clone_file)
    if not iconed.returncode and vr_icons.is_dir():shutil.copytree(vr_icons,data/'extracted/oot/vr-icons',copy_function=clone_file)
    if not named.returncode and place_names.is_file():clone_file(place_names,data/'extracted/oot/place-names.json')
    # Reuse the repository's existing game-data packaging. Its signed helper
    # avoids hashing an unchanged 26 GB image on every native runtime update.
    build_app=build_helpers()
    if game_data_mode=='library':
        game_data_folder=(Path(game_data_folder) if game_data_folder else Path.home()/'Library/Application Support/MacNativeGames/OcarinaOfTime/GameData').expanduser().resolve()
        repo=GAME.parents[1]
        if game_data_folder==repo or repo in game_data_folder.parents:raise ValueError('game library must remain outside the source checkout')
        build_app.place_library_image(tree,'oot','oot',game_data_folder,expected_romfs=imported_romfs(tree))   # the launcher compares it with romfs-config.txt
    elif game_data_mode=='app':
        logs=work/'logs';logs.mkdir(exist_ok=True)
        bundle=build_app.data_bundle(tree,'oot',logs,bundle_id='org.macnativegames.oot',display_version='131072')
        build_app.place_data_bundle(bundle,temporary,data,'oot')
    else:raise ValueError('invalid Mac game-data mode')
    rewrites=data/'rewritten/oot';rewrites.mkdir(parents=True)
    for module in sorted((tree/'rewritten/oot').glob('*.patched.bin')):clone_file(module,rewrites/module.name)
    if (tree/'rewritten/oot'/MOD_EDITS).is_file():clone_file(tree/'rewritten/oot'/MOD_EDITS,rewrites/MOD_EDITS)   # the start check of a code mod
    clone_file(tree/'build/shader-map.tsv',data/'build/shader-map.tsv')
    title,manifest=lists   # the archive's lists, beside the shader map, where the runtime and the launcher look (build_app.py resolve_lists)
    clone_file(title,data/'build/pso_title.tsv');clone_file(manifest,data/'build/pso_manifest.tsv')
    if c1:clone_file(c1,data/'build/c1_bounded.tsv')   # beside the shader map, where nvn_mtl.m c1_bounded_load reads it
    if patched:clone_file(patched,data/'build/patched-shaders.pack')   # beside it too: nvn_mtl.m patched_ahead
    if pools:clone_file(pools,data/'build/pool_sources.tsv')   # beside it too: nvn_mtl.m pool_list_load
    if pipelines:check_archive_lists(data/'build')   # never an App whose archive was built from other lists
    took('App assembled')
    # VideoToolbox is the primary AV1 decoder; the bounded dav1d fallback is linked statically (build_app.codec_libraries
    # builds it from its pinned source), so the App carries no dylib for it, only its license.
    clone_file(GAME/'third_party/dav1d-COPYING',res/'licenses/dav1d-COPYING')
    # No Game Mode: with it macOS puts the GPU in a slow state about half a minute into play (M4 Max, 60 fps lock, 2K, on mains,
    # 2026-12-27: 685 MHz and 100 % busy for 63 of 79 s in Hyrule Field; without it never, 1380 MHz and 69 % busy), and a
    # heavier view then has no time left. games/ark/scripts/package_app.py leaves it out for the same reason.
    info=dict(CFBundleDevelopmentRegion='en',CFBundleExecutable='OcarinaOfTime',CFBundleIdentifier='org.macnativegames.oot',CFBundleName='Ocarina of Time',CFBundleDisplayName='Ocarina of Time',CFBundlePackageType='APPL',CFBundleShortVersionString='131072',CFBundleVersion='131072',LSMinimumSystemVersion='26.0',NSHighResolutionCapable=True,LSSupportsGameMode=False,GCSupportsControllerUserInteraction=True,CFBundleLocalizations=list(APP_LOCALIZATIONS))
    icon=tree/'build/AppIcon.icns'   # the game's icon (assets/app-icon-original.json, made by build), as build_app.py puts it in the app
    if icon.is_file():clone_file(icon,res/'AppIcon.icns');info['CFBundleIconFile']='AppIcon'
    # The microphone, off unless the settings panel's switch is on (runtime/audio_input.h, app/launcher.m microphone_setting):
    # macOS shows this when it asks; without it the request ends the process
    info['NSMicrophoneUsageDescription']=MICROPHONE_USAGE
    build_app.record_controller_access(info,'oot')   # the Switch 2 Pro Controller, as in the other Zelda games
    if game_data_mode=='library':info['MNGGameDataFolder']=str(game_data_folder)
    info['MNGShaders']=mode   # shader_mode: 'title' is a quick build, filled in by MNG Launcher's 补全着色器 (update_shaders)
    info['MNGContributionFolder']=str(contrib_folder())   # app/launcher.m contrib_file: where players find it, as build_app.py sets it
    build_app.record_update_source(info,work)   # Settings > Update (#2055): the checkout, the work folder and the Python, as build_app.py records them
    commit=build_app.source_commit()
    if commit:info['MNGSourceCommit']=commit   # the HUD box and the Update page name the commit the app was built from
    build_app.record_launcher_version(info)    # the HUD's build line: the Launcher that built the app, before the commit
    (temporary/'Contents/Info.plist').write_bytes(app_info.dumps(info));(temporary/'Contents/PkgInfo').write_bytes(b'APPL????')
    # build_app.sign_app: the designated requirement is the bundle ID, so macOS keeps the player's "removable volume"
    # permission across updates. A plain ad-hoc signature made it this build's code hash: every update asked again, and an
    # app started with open waited in launcher.m running_game's open() until someone clicked (2026-11-15, TCC.db: oot's
    # grant was a cdhash, totk / botw / pokopia's an identifier).
    build_app.sign_app(temporary,work/'logs')
    took('signed')
    # The seal is checked once, by install_app (keep_game_data when it moves the installed bundles in, else itself), before
    # the installed App is touched; a second check here read the 6.8 GB archive again (10.5 s) and could not pass a
    # signature-only bundle, which is only complete once install_app moved the installed one in.
    # The installed .app folder stays and takes the new contents: macOS keeps its first-run check of an app with the folder.
    while app_running(out):time.sleep(5)   # the build may have taken a while: the App is replaced only once it is closed
    replaced=[]   # deleted only once the new App passes its check, as Tears of the Kingdom's (build_app.check_installed)
    build_app.install_app(temporary,out,remove=replaced.append)
    took('installed, its seal checked')
    build_app.check_installed(out,work/'logs',replaced)
    took('started once to check it, so macOS has read it')
    # What this build replaced and no later one reads (old translation contexts, moved-aside bundles and libraries,
    # chain-named pipeline folders): the work folder had grown to 256 GB by 2026-11-17 (work_prune.py; user: "每次 更新完
    # 要清理 … 不影响极速更新"). Only after the App is in place, so a failed build keeps everything.
    if str(GAME) not in sys.path:sys.path.insert(0,str(GAME))
    from work_prune import prune
    prune(tree,log=lambda line:print('   '+line,flush=True))
    took('superseded work files removed')
    return out

def missing_compute(rows,index_ids):
    """The variants of the planned compute rows ("C\\t<variant>") the archive index lacks (index ids: 'c' + 40 hex of the
    row's SHA-256, as mac_pipeline_files names them)."""
    return [row[2:] for row in rows if 'c'+hashlib.sha256(row[2:].encode()).hexdigest()[:40] not in index_ids]

def missing_compute_message(missing,arch,log):
    """#2070: name the shaders whose compute pipelines this Mac's Metal compiler could not build, instead of a bare error."""
    return (f"{len(missing)} compute pipeline{'s' if len(missing)!=1 else ''} could not be built on this Mac ({arch}): "
            +', '.join(missing[:10])+(' …' if len(missing)>10 else '')
            +f"; the reason is in {log}. The game is packaged without {'them' if len(missing)!=1 else 'it'} and tries again while it plays; "
            'what still does not build is left out of the picture. On an M5 with macOS 26, macOS 27 has a newer Metal compiler.')

def app_running(app):
    """The game is running from this App. The Update window runs the same executable as "--update-install <pid>" or
    "--update-check" and waits for this installer, so it is not the game (#1784; build_app.py wait_until_closed, 577e4576).
    The processes are read as build_app.py reads them (libproc and sysctl): /bin/ps is setuid and cannot run under this
    Mac's storage guard (2026-11-15: an update of the quick app stopped at "Operation not permitted: 'ps'")."""
    executable=str((Path(app)/'Contents/MacOS/OcarinaOfTime').resolve())
    build_app=build_helpers()
    for pid,binary in build_app.running_executables():
        if binary!=executable:continue
        command=build_app.process_args(pid)
        if command is None:continue   # it exited between the two queries
        options=command[len(executable)+1:].split() if command.startswith(executable+' ') else []
        if options==['--update-check'] or (len(options)==2 and options[0]=='--update-install' and options[1].isdigit() and int(options[1])>0):continue
        return True
    return False

def seed_context_matches(tree,metadata):
    """The seed (its seed-manifest.json `metadata`) was translated in this repository's translation context: the same chain,
    depth mode and translator code (prepare_ns2_seed.translation_context, schema 4 since 2026-11-18). A seed from before
    names its context by the translator's whole file (schema 3): it still matches when a program it names (the work
    tree's in-game translator, its prebuilt copy or a translation cache's own copy, by whole-file SHA-256) has this
    repository's translator's code and gives that context. So the Launcher's Developer ID copy and this repository's
    ad-hoc one are one translator (user 2026-11-18: an express update after the Launcher's build was refused)."""
    scripts=str(GAME/'scripts')
    if scripts not in sys.path:sys.path.insert(0,scripts)
    from prepare_ns2_seed import translation_context,legacy_translation_context,code_sha256
    repo=GAME/'prebuilt/macos-arm64/totk_xlate';depth=metadata.get('nvn_depth_mode');have=metadata.get('translation_context_sha256')
    if have==translation_context(repo,depth):return True
    named=metadata.get('translator_sha256');code=code_sha256(repo)
    cache=tree/'build/ns2-seed-cache/oot'
    places=[tree/'build/shader-service/totk_xlate',tree/'prebuilt/macos-arm64/totk_xlate',
            *(sorted(cache.glob('*/tool/build/shader-service/totk_xlate')) if cache.is_dir() else [])]
    for program in places:
        if program.is_file() and sha(program)==named and code_sha256(program)==code and legacy_translation_context(program,depth)==have:
            return True
    return False

def update_blocker(work, mode='full', remake=False, code=False, app=None):
    """Why this work folder cannot take an update without the full build ('' when it can): its last full build's files
    are missing, its shaders are of another translation chain or translator than this repository's (the seed's
    translation_context), or its rewritten modules are not this repository's. update_runtime refuses then, and
    update_runtime.py --plan (MNG Launcher, tools/mng.py) answers "full" instead of an express update that would stop
    (2026-11-13: chain v27 made the Launcher start an express update that refused at once).
    A 'title' App's update makes its few shaders again in a minute or two, so neither an earlier seed nor the same
    translation chain is needed for it: only the game files and this repository's rewritten modules.
    remake (the fast update, update_runtime.py --seed; user 2026-11-17: "oot 加上"): every shader is translated again
    from the work folder's game files, as the full build does, so a changed chain or translator does not stop it either.
    The seed's cache is a folder per translation context (prepare_ns2_seed.py), so nothing of the old chain is reused.
    code: the update rewrites main itself (code_steps), so main need not be the rewrite the work folder has.
    app: the App to update; its own game data stands in for a work folder's that is gone (build_app.py image_blocker)."""
    work=Path(work);tree=work/'oot';seed,libraries,_=shader_dirs(tree,'title' if mode=='title' else 'full')
    manifest=seed/'seed-manifest.json'
    shaders=() if mode=='title' or remake else (manifest,libraries/'libraries-manifest.json')
    # what the update reads later on, one by one: a work folder that lost files (the site's reports 1503, 1529, 1639)
    # stopped in the middle with a Python error instead of taking the full build
    modules=json.loads((GAME/'assets/expected-v131072.json').read_text())['rewritten_sha256']
    kept=[tree/'build/shader-map.tsv',*(tree/'extracted/oot/elf'/n.replace('.patched.bin','.elf') for n in modules),
          *(tree/'rewritten/oot'/n for n in modules),*(tree/'rewritten/oot'/n.replace('.patched.bin','.fixups.tsv') for n in modules)]
    for needed in (*shaders,tree/'extracted/oot/romfs/index.json',tree/'rewritten/oot',*kept):
        if not needed.exists():return f'{needed} is missing: run the full build once with this work folder'
    if app:
        why=build_helpers().image_blocker(tree,'oot',app)
        if why:return why
    if mode!='title' and not remake:
        scripts=str(GAME/'scripts')
        if scripts not in sys.path:sys.path.insert(0,scripts)
        try:metadata=json.loads(manifest.read_text())
        except ValueError:return f'{manifest} is not readable: run the full build'
        if not seed_context_matches(tree,metadata):
            return 'the translation chain or the translator changed, or the seed is older than the request checks (2026-11-11): the shaders need the full build'
    expected=json.loads((GAME/'assets/expected-v131072.json').read_text())
    for name,want in expected['rewritten_sha256'].items():
        if sha(tree/'rewritten/oot'/name)==want:continue
        if name=='main.patched.bin' and (code or not mod_rewrite_current(tree)):continue   # a merged code mod's main (merge_mod_code), or one made again now
        return 'rewritten module differs from this repository: run the full build: '+name+(' ('+mod_rewrite_current(tree)+')' if name=='main.patched.bin' else '')
    return ''

def update_runtime(app,work=None,remake=False,shared=None,code=False,mod=None):
    """Put a new runtime into an App this build made, keeping its shaders: rebuild the runtime and its pipeline archive only.
    The translations and Metal libraries of the last full build are reused; a new translation chain, translator or request
    code needs remake (the fast update: every shader translated again from the work folder, no game files or keys) or the
    full build. A running game is waited for, not closed. shared: the shared list to bring the App up to (update_runtime.py
    newest_shader_list: the newest on GitHub; user 2026-11-17 "极速更新也要补新着色器"): its variants the seed lacks are
    translated and its pipelines made, as update_shaders does; else this repository's copy.
    code: main is made again first (code_steps) with the code patches of mod (a folder with exefs/; None: the retail
    main), as the full build makes it: switching a code mod on or off takes this update, not the full build (user
    2026-12-07: OoT Character Select installed with a click, in effect at the game's next start). The shaders, the
    pipelines and the game data do not depend on main."""
    app=Path(app).resolve();work=Path(work).expanduser().resolve() if work else build_helpers().recorded_work_folder(app,'OcarinaOfTime_build')[0]   # the app's own record first
    repo=GAME.parents[1]
    if work==repo or repo in work.parents:raise ValueError('game build data must remain outside the source checkout')
    tree=work/'oot'
    mode=shader_mode(app)
    if mode=='none':mode='full'   # an update always carries shaders, as before (an App of OOT_BUNDLE_SHADERS=0 gets them all)
    blocker=update_blocker(work,mode,remake=remake,code=code,app=app)
    if blocker:raise ValueError(blocker)
    if remake and mode!='title':print('fast update: every shader is translated again from the work folder (a new translation chain or translator)',flush=True)
    told=False
    while app_running(app):
        if not told:print('waiting for the game to close',flush=True);told=True
        time.sleep(5)
    start=time.monotonic()
    build_helpers().restore_image(tree,'oot',app)
    sync_tree(GAME,tree)
    logs=work/'logs';logs.mkdir(exist_ok=True)
    print('building the runtime',flush=True)
    env=dict(os.environ,DM_RULESET='native',DM_PRIVATE_GATES='0')
    build_runtime(work,logs/'native-runtime.log',os.cpu_count() or 4,env)
    run=step_runner(work,env,tree)
    py=tools_python(work,run)
    if code:
        print('code mods: '+(f'merging {Path(mod).name} into main' if mod else 'main without code mods'),flush=True)
        code_steps(tree,Path(mod).expanduser().resolve() if mod else None,run,py)
    else:write_cheat_words(tree,run,py)
    install_translator(tree)   # the seed below is this repository's translator's; so must the App's in-game one be
    # The new runtime asks for every translation again: the ones whose request is the same are kept, the others made again
    # (prepare_ns2_seed.py, totk_shader_rt.m seed_verified), and only the libraries whose source changed are compiled.
    shader_steps(work,tree,logs,run,shared=shared,mode=mode)
    folder=plistlib.loads((app/'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder')
    package_app(work,tree,app,'library' if folder else 'app',folder,shared=shared,mode=mode)
    print(f'updated {app} in {time.monotonic()-start:.0f} s',flush=True)

CODE_FILES=('rewritten/oot','build/game-data/oot')   # what of the App depends on main (package_app, prepare_runtime.py)

def app_code_file(folder,name):
    """Whether package_app puts this file of the work folder's CODE_FILES folder in the App: of rewritten/oot only the
    modules and the mod's edits (its tables and records stay in the work folder), of build/game-data/oot every file."""
    return folder!='rewritten/oot' or name.endswith('.patched.bin') or name==MOD_EDITS

def code_only_blocker(app,tree):
    """'' when the App was made from this work folder as it is (its rewriter and the modules other than main are the
    folder's), so only main need change; else why not (the express update then makes the whole App again)."""
    data=Path(app)/'Contents/Resources/totk'
    for rel in ('build/game-data/oot/rewriter.txt','rewritten/oot/sdk.patched.bin','rewritten/oot/subsdk0.patched.bin'):
        mine,theirs=tree/rel,data/rel
        if not mine.is_file() or not theirs.is_file() or sha(mine)!=sha(theirs):
            return f'the App\'s {rel} is not the work folder\'s'
    return ''

def update_code(app,work=None,mod=None,stage=False):
    """Only main, after the code mods switched on changed (user 2026-12-07, OoT Character Select from the game's 模型选择
    page: "边玩边装，只重启 2–3 分钟"): main merged with mod's code patches (None: the retail main), rewritten, checked and
    bound (code_steps), then the App's files that carry it (CODE_FILES) replaced in place and the App signed again. No
    source sync and no runtime build: the App's runtime, shaders, pipelines and game data stay, none of them depends on
    main. An App not made from this work folder as it is (code_only_blocker) is refused: update_runtime.py --code-only
    runs the express update with the code then. A failure puts the App's old files back.
    stage: only the work folder's part (code_steps), while the game still plays (the in-game install's first half; user
    2026-12-07 "做 123"): the App is not touched, and the later update_code finds main rewritten and checked already."""
    app=Path(app).resolve();work=Path(work).expanduser().resolve() if work else build_helpers().recorded_work_folder(app,'OcarinaOfTime_build')[0]
    tree=work/'oot'
    blocker=code_only_blocker(app,tree)
    if blocker:raise ValueError(f'code only is not enough ({blocker}): run the express update with the code')
    py=work/'venv/bin/python'
    if not py.exists():raise ValueError(f'{py} is missing: run the full build once with this work folder')
    told=stage   # staging does not touch the App: the game may play on
    while not stage and app_running(app):
        if not told:print('waiting for the game to close',flush=True);told=True
        time.sleep(1)
    start=time.monotonic()
    logs=work/'logs';logs.mkdir(exist_ok=True)
    env=dict(os.environ,DM_RULESET='native',DM_PRIVATE_GATES='0')
    run=step_runner(work,env,tree)
    print('code mods: '+(f'merging {Path(mod).name} into main' if mod else 'main without code mods'),flush=True)
    code_steps(tree,Path(mod).expanduser().resolve() if mod else None,run,py)
    if stage:
        print(f'staged the code in {work} in {time.monotonic()-start:.0f} s: the App is replaced when the game is closed',flush=True)
        return
    data=app/'Contents/Resources/totk'
    backup=app.with_name('.'+app.name+'.code-backup');shutil.rmtree(backup,ignore_errors=True)   # beside the App: same volume, so moves are renames
    changed=[]   # (path in the App, its backup or None when it was not there)
    try:
        for rel in CODE_FILES:
            new,old=tree/rel,data/rel
            names={p.name for p in new.iterdir() if p.is_file()}|{p.name for p in old.iterdir() if p.is_file()}
            for name in sorted(n for n in names if app_code_file(rel,n)):
                source,target=new/name,old/name
                if source.is_file() and target.is_file() and sha(source)==sha(target):continue
                kept=backup/rel/name if target.is_file() else None
                if kept:kept.parent.mkdir(parents=True,exist_ok=True);os.replace(target,kept)
                changed.append((target,kept))
                if source.is_file():
                    part=target.with_name('.'+name+'.part');clone_file(source,part);os.replace(part,target)
        print('App files replaced: '+(', '.join(str(t.relative_to(data)) for t,_ in changed) or 'none'),flush=True)
        build_helpers().sign_app(app,logs)
        problem=build_helpers().seal_problem(app)
        if problem:raise ValueError(f'{app}: its signature does not verify after the code update (codesign --verify --strict: {problem})')
    except BaseException:
        for target,kept in reversed(changed):
            target.unlink(missing_ok=True)
            if kept:os.replace(kept,target)
        if changed:build_helpers().sign_app(app,logs)
        print('the App\'s old files are back',flush=True)
        raise
    shutil.rmtree(backup,ignore_errors=True)
    print(f'updated the code of {app} in {time.monotonic()-start:.0f} s',flush=True)

def update_shaders(app,listfile,work=None):
    """Only the shaders and pipelines of an App this build made, from another shared list (shader_update.py: the newest
    from GitHub; user 2026-11-13): the listed variants the seed lacks translated by the work folder's game binary (the
    translations made before are kept), their libraries compiled, the warm-up lists resolved from that list and the
    pipeline archive checked against them, then the App packaged as update_runtime does. The work folder is used as it
    is: no source sync and no runtime build, so the shaders are of the runtime the App carries."""
    app=Path(app).resolve();work=Path(work).expanduser().resolve() if work else build_helpers().recorded_work_folder(app,'OcarinaOfTime_build')[0]
    tree=work/'oot'
    # the App's own seed (a quick App's is shader-seed-title): its translations are of this repository's chain and translator
    manifest=shader_dirs(tree,shader_mode(app))[0]/'seed-manifest.json'
    if not manifest.exists():manifest=build_helpers().app_seed_manifest(app) or manifest   # the app says it too (site reports 1970, 1971)
    for needed in (manifest,tree/'extracted/oot/romfs/index.json',work/'build/oot-native'):
        if not needed.exists():raise ValueError(f'{needed} is missing: the work folder cannot translate shaders (a full build makes it)')
    metadata=json.loads(manifest.read_text())
    if not seed_context_matches(tree,metadata):
        raise ValueError('this repository translates for another chain or translator than the App\'s shaders: update the App first')
    told=False
    while app_running(app):
        if not told:print('waiting for the game to close',flush=True);told=True
        time.sleep(5)
    start=time.monotonic();logs=work/'logs';logs.mkdir(exist_ok=True)
    env=dict(os.environ,DM_RULESET='native',DM_PRIVATE_GATES='0')
    run=step_runner(work,env,tree)
    install_translator(tree)   # the App's in-game translator is the one the seed is checked against above
    shader_steps(work,tree,logs,run,shared=listfile)   # every shader: a quick App becomes a full one (补全着色器)
    folder=plistlib.loads((app/'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder')
    package_app(work,tree,app,'library' if folder else 'app',folder,shared=listfile,mode='full')
    print(f'updated the shaders of {app} in {time.monotonic()-start:.0f} s',flush=True)

def tools_python(work,run):
    """<work>/venv's Python with requirements.txt, made when it is missing or broken (a Launcher moved away, the folder
    tidied up): an update makes it as the full build does, not only tells of it (the website's reports 401-403)."""
    py=work/'venv/bin/python'
    # an environment of an older Python (no compression.zstd) is made again too, where this one is newer
    old=lambda:sys.version_info>=(3,14) and subprocess.run([py,'-c','import compression.zstd'],capture_output=True).returncode
    if not work_env.usable(work/'venv') or old():run([sys.executable,'-m','venv','--clear',work/'venv'],'python-environment',work)
    dependencies=subprocess.run([py,'-c','import lz4.block,capstone,zbic'],capture_output=True)
    if dependencies.returncode:run([py,'-m','pip','install','-r',GAME/'requirements.txt'],'python-dependencies',work)
    return py


def shader_steps(work,tree,logs,run,device=False,shared=None,mode='full'):
    """The seed of the full build and of a runtime update: every translation the runtime asks for, a cached one kept when
    the runtime's request for it is the one it was made from (prepare_ns2_seed.py; user 2026-11-11: "如何让 快速更新 不要这么
    容易失效"), and on the Mac the Metal libraries, compiled only where the translation changed (build_shader_libs.py)."""
    py=tools_python(work,run)
    shared=Path(shared) if shared else GAME/'assets/shader_list.tsv'   # recorded bind states and pipelines (scripts/shader_list.py merge): listed variants and the warm-up lists; shader_update.py gives the newest from GitHub
    only=title_shader_file(tree,shared) if mode=='title' else None   # a quick build: the title rows' shaders only
    seed,libraries,_=shader_dirs(tree,mode)
    run([py,GAME/'scripts/prepare_ns2_seed.py','--version','oot','--depth-mode','minus-w',
        '--binary',work/'build/oot-native','--jobs',str(shader_jobs()),'--logs',logs,'--output',seed,
        *(['--list',shared] if shared.is_file() else []),*(['--only',only] if only else [])],'prepare-shader-seed')
    if not device:
        subset=shader_subset(tree,shared) if mode=='full' else None   # OOT_SHADER_SUBSET (test builds); a title seed holds only its shaders
        run([py,GAME/'scripts/build_shader_libs.py','--cache',seed,
            '--out',libraries,'--jobs',str(shader_jobs()),*(['--only',subset] if subset else [])],'compile-shader-libraries')

def shader_jobs():
    """Translation workers and Metal compiles at once: the cores minus two (the runtime's own threads and the Metal
    compiler service), 8 on this 10-core M4; 4 left most of the machine idle for 9 minutes of translation."""
    return max(4, min(8, (os.cpu_count() or 4) - 2))

def library_image(args,out):
    """The RomFS image an earlier build put in the game library (package_app 'library': <folder>/oot/romfs.bin), to take
    instead of packing the dump's 26 GB again (import_dump.py adopt_image; 2026-11-12): the folder --mac-game-data-folder
    names, else the one the app being replaced records (MNGGameDataFolder), else the default one. None when there is none."""
    folders=[args.mac_game_data_folder]
    try:folders.append(plistlib.loads((out/'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder'))
    except (OSError,ValueError):pass
    folders.append(Path.home()/'Library/Application Support/MacNativeGames/OcarinaOfTime/GameData')
    for folder in folders:
        if folder and (Path(folder).expanduser()/'oot/romfs.bin').is_file():return Path(folder).expanduser()/'oot/romfs.bin'
    return None

def prepare_fonts(fonts, given=None, make=None):
    """The six nn::pl shared fonts in the work folder (fonts: tree/extracted/firmware/shared-fonts), in this order: the
    folder the player gave (--shared-fonts, which must pass build_app.py validate_fonts), the valid ones the work folder
    already has, else the open-source Noto fonts (tools/deps/open_fonts.py; make stands in for it in the tests). A Switch 2
    dump holds no fonts and this build has no --firmware, so until 2026-11-16 a player without an earlier Tears of the
    Kingdom or Breath of the Wild build stopped here after minutes of packaging ("经常有人 安装 oot 缺字体"). In 385 game
    logs of this Mac the game never called nn::pl's font functions (shared_font.c loads them at the first call and logs
    "shared fonts loaded"; Tears of the Kingdom's logs have that line), so the stand-ins have not been seen on screen.
    Returns which fonts it used."""
    fonts=Path(fonts);helpers=build_helpers()
    def copy(folder):
        if fonts.exists():shutil.rmtree(fonts)
        shutil.copytree(folder,fonts)
    if given:
        given=Path(given).expanduser().resolve()
        try:helpers.validate_fonts(given)
        except (helpers.BuildError,OSError) as e:raise ValueError(f'--shared-fonts {given}: {e}') from None
        if given!=fonts.resolve():copy(given)
        return f'the given folder {given}'
    if helpers.fonts_valid(fonts):return f'kept in the work folder ({fonts})'
    if make is None:from tools.deps.open_fonts import open_fonts as make
    made=Path(make())
    helpers.validate_fonts(made)
    copy(made)
    return (f'none given: open-source Noto fonts (SIL OFL 1.1) from {made}; '
            'give --shared-fonts with the firmware fonts of a Tears of the Kingdom or Breath of the Wild build to use those')

MOD_MAIN='extracted/oot/mod-exefs/main'      # the retail main with a mod's code patches merged (scripts/mod_exefs.py)
MOD_REPORT='extracted/oot/mod-exefs.json'   # what was merged, and the rewrite of it (its SHA-256 binds the app to it)
MOD_EDITS='main.mod-edits.txt'              # in rewritten/oot and the app: the main ranges the patches changed

def merge_mod_code(tree,mod,run,py):
    """Merge a mod's code patches for main (its exefs/: .pchtxt, .ips, .ips32) into a copy of the verified retail main,
    before the rewrite (user 2026-12-04: "做 12"; Tears of the Kingdom's build_app.merge_mod_exefs, the same script):
    the merged module is what main is rewritten from and the app is bound to; its data words (<merged>.data, the mod's code
    recovered from its hooks by mod_exefs code_map) are left as they are by the rewriter and structck. The retail extracted/oot/exefs is never
    touched. None when the mod has no patch for main (its romfs/ goes in through the Launcher's Mods page).
    The same patches with the same rewriter keep the last rewrite (its hash is carried over)."""
    report=tree/MOD_REPORT;previous={}
    if report.is_file():
        try:previous=json.loads(report.read_text())
        except ValueError:previous={}
    staged=tree/MOD_MAIN
    if staged.parent.exists():shutil.rmtree(staged.parent)
    run([py,'scripts/mod_exefs.py','apply','--exefs',tree/'extracted/oot/exefs','--mod',mod,'--version','oot','--output',staged,'--report',report],'mod-exefs')
    merged=json.loads(report.read_text())
    for note in merged.get('notes',[]):print('   '+note,flush=True)
    if merged.get('status')=='skipped':
        print(f'code mod: nothing to merge for {mod.name}; main is built from the retail module',flush=True)
        report.unlink();return None
    if merged.get('status')!='pass' or merged.get('version')!='oot':raise ValueError(f'{report} is not a merge report for oot')
    rewriter=sha(tree/'third_party/d2r/patch_nso.py');data_map=sha(tree/(MOD_MAIN+'.data'))   # the mod's data words (mod_exefs code_map): the rewriter leaves them
    same=(previous.get('patched_main_sha256')==merged['patched_main_sha256'] and previous.get('rewriter_sha256')==rewriter
          and previous.get('data_map_sha256')==data_map)
    merged['rewritten_main_sha256']=previous.get('rewritten_main_sha256') if same else None
    merged['rewriter_sha256']=rewriter;merged['data_map_sha256']=data_map
    layout=merged.get('layout',{})
    print(f"code mod: its code {layout.get('code_words')} words ({layout.get('special_in_code') or 'nothing'} to rewrite), its data {layout.get('data_words')} words left as they are",flush=True)
    report.write_text(json.dumps(merged,indent=2)+'\n')
    edits=sum(p['edit_count'] for p in merged['patches'])
    print(f"code mod: merging {mod.name} into main ({edits} edits, {merged['edit_bytes']} bytes) before the rewrite",flush=True)
    return merged

def write_mod_edits(path,merged):
    """The ranges of main the merged patches changed, for the runtime's start check (runtime/loader.c): one line
    "<offset hex> <size> <patch file>" each; a game patch of the runtime that touches one stops the start."""
    lines=[f"# code patches merged into main (games/oot/build.py merge_mod_code): offset size file; rewritten main {merged['rewritten_main_sha256']}"]
    for patch in merged['patches']:
        for edit in patch['edits']:lines.append(f"{edit['address']} {edit['size']} {patch['file']}")
    path.write_text('\n'.join(lines)+'\n')

def mod_rewrite_current(tree):
    """'' when rewritten/oot/main.patched.bin is the rewrite of a merged mod this repository's rewriter made (the
    express update keeps it), else why not."""
    try:merged=json.loads((tree/MOD_REPORT).read_text())
    except (OSError,ValueError):return 'no record of a merged code mod'
    if merged.get('rewriter_sha256')!=sha(tree/'third_party/d2r/patch_nso.py'):return 'the rewriter changed since the code mod was merged'
    if sha(tree/'rewritten/oot/main.patched.bin')!=merged.get('rewritten_main_sha256'):return 'main is not the recorded rewrite of the merged code mod'
    if not (tree/'rewritten/oot'/MOD_EDITS).is_file():return f'rewritten/oot/{MOD_EDITS} is missing'
    return ''

STRUCTCK_RECORD='.structck-passed.json'   # beside the module in rewritten/oot; never in the App (app_code_file)

def structck_inputs(tree,name,source):
    """What structck's verdict on rewritten/oot/<name> rests on: the module and the rewriter's records of it (every
    rewritten/oot/<name>.* file but the verdict and the mod's edit list, written after it), the module it was rewritten from with the mod's data words beside
    it, and the d2r scripts (structck.py, patch_nso.py and what they import). The same inputs give the same verdict, so the
    check is not run twice on them (2026-12-07: the in-game install checks main while the game plays; the restart then
    took 37 s to check the same bytes again)."""
    rewritten=tree/'rewritten/oot';source=Path(source)
    files={f'rewritten/{p.name}':sha(p) for p in sorted(rewritten.glob(name+'.*')) if p.is_file() and not p.name.endswith(STRUCTCK_RECORD) and p.name!=MOD_EDITS}
    files['source']=sha(source)
    data=source.with_name(source.name+'.data')
    if data.is_file():files['source.data']=sha(data)
    for p in sorted((tree/'third_party/d2r').glob('*.py')):files['d2r/'+p.name]=sha(p)
    return files

def structck_passed(tree,name):
    """The inputs structck last passed rewritten/oot/<name> with ({} when it never did, or they are unreadable)."""
    try:return json.loads((tree/'rewritten/oot'/(name+STRUCTCK_RECORD)).read_text())
    except (OSError,ValueError):return {}

def write_cheat_words(tree,run,py):
    """Which words of main are this app's own (runtime/cheats.c: without it no cheat writes main's code). Every way of
    making the App writes it: the express update too, which leaves main as it is (code_steps does not run there)."""
    retail=tree/'extracted/oot/exefs/main'
    if not retail.is_file():
        print(f'cheats: {retail} is missing, so cheats that change code stay off in this App (a full build brings it back)',flush=True);return
    run([py,GAME/'scripts/rewritten_words.py',retail,tree/'rewritten/oot/main.patched.bin',
         tree/'build/game-data/oot/main.rewritten-words'],'prepare-cheat-rewrite-record')

def code_steps(tree,mod,run,py):
    """main from the retail module, or with the code patches of mod (a folder with exefs/, None for none) merged first
    (merge_mod_code), rewritten when its rewrite is not already the one this merge needs, checked (structck), and the
    loader bound to the modules (phase12-validation.json, prepare_runtime.py). The full build and the express update with
    other code mods (update_runtime code=True; user 2026-12-07: a code mod takes effect without the full build, the rest of
    the app does not depend on main) both run it. Returns the merge report, or None for the retail main."""
    code=tree/'extracted/oot/exefs'
    expected=json.loads((GAME/'assets/expected-v131072.json').read_text())
    rewritten=tree/'rewritten/oot';rewritten.mkdir(parents=True,exist_ok=True)
    merged=merge_mod_code(tree,mod,run,py) if mod else None
    if not merged:(rewritten/MOD_EDITS).unlink(missing_ok=True);(tree/MOD_REPORT).unlink(missing_ok=True)   # retail main
    def rewrite(name):
        modded=merged is not None and name=='main'
        source=tree/MOD_MAIN if modded else code/name
        target=rewritten/(name+'.patched.bin');want=merged['rewritten_main_sha256'] if modded else expected['rewritten_sha256'].get(target.name)
        if not want or not target.exists() or sha(target)!=want:run([py,'third_party/d2r/patch_nso.py',source,rewritten,name],'rewrite-'+name)
        checked=structck_inputs(tree,name,source)
        if structck_passed(tree,name)==checked:print('verify-rewrite-'+name+': these bytes passed it before',flush=True)
        else:
            run(build_helpers().with_objdump([py,'third_party/d2r/structck.py',rewritten,name,source]),'verify-rewrite-'+name)
            (rewritten/(name+STRUCTCK_RECORD)).write_text(json.dumps(checked,indent=2,sort_keys=True)+'\n')
        if modded:merged['rewritten_main_sha256']=sha(target);(tree/MOD_REPORT).write_text(json.dumps(merged,indent=2)+'\n')   # the mod's bytes are bound by this hash
        elif sha(target)!=want:raise ValueError('rewrite differs from verified rules: '+name)
    with concurrent.futures.ThreadPoolExecutor(2)as pool:list(pool.map(rewrite,['main','subsdk0','sdk']))
    if merged:write_mod_edits(rewritten/MOD_EDITS,merged)
    hashes={str(p.relative_to(tree)):sha(p)for p in [*(code/n for n in ('main','subsdk0','sdk')),*(rewritten/(n+'.patched.bin')for n in ('main','subsdk0','sdk'))]}
    report=tree/'analysis/oot-port/phase12-validation.json';report.parent.mkdir(parents=True,exist_ok=True)
    report.write_text(json.dumps(dict(format=1,status='pass',rom_version='oot',module_file_sha256=hashes,
                                      **({'mod_exefs':{k:merged[k]for k in('folder','folder_sha256','patches','edit_bytes','patched_main_sha256','rewritten_main_sha256','rewriter_sha256','notes')}}if merged else{})),indent=2)+'\n')
    run([py,'scripts/prepare_runtime.py','--version','oot'],'prepare_runtime')
    write_cheat_words(tree,run,py)
    return merged

def build(args, source):
    if args.platform not in ('macos','ios'):raise ValueError('Ocarina of Time has macOS and iOS build paths only')
    device=args.platform=='ios'
    if args.update or args.dlc:raise ValueError('use the complete original update 131072 in the dump/NUP')
    mod=Path(args.mod).expanduser().resolve() if args.mod else None   # a mod's code patches, merged before the rewrite (merge_mod_code)
    if mod and not mod.is_dir():raise ValueError(f'--mod {mod}: not a folder')
    source=Path(source).resolve()
    out=args.out.expanduser().resolve() if args.out else source.parent/'Ocarina of Time.app'
    # without --work: the folder the app records, else MacNativeGames-work/oot beside the apps folder (build_app.default_work)
    work,why=(args.work.expanduser().resolve(),'given with --work') if args.work else build_helpers().default_work(out,'oot')
    print(f'work folder {work} ({why})',flush=True)
    repo=GAME.parents[1]
    if work==repo or repo in work.parents:raise ValueError('game build data must remain outside the source checkout')
    if out.suffix!='.app' and not (device and out.suffix=='.ipa'):raise ValueError('output must end in .app'+(' or .ipa' if device else ''))
    if out==repo or repo in out.parents:raise ValueError('App must remain outside the source checkout')
    if args.vr or args.native_4k or args.native_5k:raise ValueError('this title currently uses its original rendering options')
    # Nothing to install from Homebrew (2026-11-12): the rewrite check disassembles with Xcode's llvm-objdump
    # (third_party/d2r/structck.py) and the opening overlay cuts its clip in Python (scripts/webm_one_frame.py).
    # Close this title normally before changing its resource workspace or App.
    # The input command follows the same save-safe window close as normal play.
    executable=out/'Contents/MacOS/OcarinaOfTime'
    def running():   # libproc, as app_running: no setuid /bin/ps under this Mac's storage guard
        return str(executable.resolve()) in {path for _,path in build_helpers().running_executables()}
    if running():
        control=Path(os.environ.get('TOTK_INPUT_FILE',str(Path.home()/'Library/Application Support/MacNativeGames/OcarinaOfTime/input.txt')))
        with control.open('a')as f:f.write('close\n')
        deadline=time.monotonic()+120
        while running():
            if time.monotonic()>deadline:raise RuntimeError('game did not finish its normal close; App left untouched')
            time.sleep(1)
    work.mkdir(parents=True,exist_ok=True);tree=work/'oot';logs=work/'logs';logs.mkdir(exist_ok=True)
    sync_tree(GAME,tree)
    env=dict(os.environ,DM_RULESET='native',DM_PRIVATE_GATES='0')
    run=step_runner(work,env,tree)
    py=tools_python(work,run)
    extracted=tree/'extracted/oot';index=extracted/'romfs/index.json'
    expected=json.loads((GAME/'assets/expected-v131072.json').read_text())
    if source.is_file():run([py,'scripts/import_nup.py',source,'--output',extracted],'import-original-nup')
    elif not index.exists():
        print('RomFS: there is no imported game data in this work folder',flush=True)   # a long step says why (2026-11-11)
        library=library_image(args,out)
        if library:
            try:
                run([py,'scripts/import_dump.py',source,'--output',extracted,'--update','131072','--adopted-image',library],'import-original-dump')
                romfs_pin.check(extracted/'romfs')
                print(f'RomFS: taken from the game library ({library}), an earlier pack of this dump: not packed again',flush=True)
            except (subprocess.CalledProcessError,ValueError) as e:
                print(f'RomFS: the game library image {library} is not this dump\'s ({e}): packing the folder',flush=True)
                shutil.rmtree(extracted,ignore_errors=True);library=None
        if not library:
            shutil.rmtree(extracted/'exefs',ignore_errors=True)   # of an import that was stopped after its code: import_dump.py would refuse
            run([py,'scripts/import_dump.py',source,'--output',extracted,'--update','131072'],'import-original-dump')
    code=extracted/'exefs'
    for name,digest in expected['exefs_sha256'].items():
        if sha(code/name)!=digest:raise ValueError('unsupported or damaged original ExeFS: '+name)
    check=romfs_pin.check(extracted/'romfs')   # every file of update 131072 by size and hash (#2009, #2011); ValueError names what differs
    print(f"RomFS: the {check['files']} files of update 131072 verified"+(f"; {len(check['extra'])} more files the list does not name: {', '.join(check['extra'][:20])}" if check['extra'] else '')
          +(f"; {len(check['variant'])} of another retail package (listed size, other bytes, checked against the package's own hashes): {', '.join(check['variant'][:20])}" if check['variant'] else ''),flush=True)
    rom=json.loads(index.read_text())
    if 'directories' not in rom:
        folder=source/'updates/131072/romfs'
        if not folder.is_dir():raise ValueError('directory metadata missing from original dump')
        rom['directories']=sorted(str(p.relative_to(folder))for p in folder.rglob('*')if p.is_dir());index.write_text(json.dumps(rom)+'\n')
    run([py,'scripts/prepare_modules.py',code,'--output',extracted/'elf'],'verify-original-modules')
    code_steps(tree,mod,run,py)   # the code mods switched on merged into main, main rewritten and checked, the loader's tables
    run([py,'scripts/prepare_romfs_backend.py','--version','oot'],'prepare_romfs_backend')
    print('shared fonts: '+prepare_fonts(tree/'extracted/firmware/shared-fonts',args.shared_fonts),flush=True)
    run([py,'scripts/prepare_shared_fonts.py','--version','oot'],'prepare-shared-fonts')
    install_translator(tree)
    (tree/'build/shader-map.tsv').write_text('# TOTK control-code-sha256-v1\n')
    print('native-runtime',flush=True)
    build_runtime(work,logs/'native-runtime.log',2,env)
    icon_spec=GAME/'assets/app-icon-original.json'   # the dump has no Control data: an original icon (game name, colours), as Donkey Kong Bananza; never Nintendo's image (user 2026-12-01)
    if icon_spec.is_file():   # optional: an icon that cannot be drawn only costs the icon, never the build
     try:run([py,'scripts/extract_app_icon.py','--original',icon_spec,'--output','build/AppIcon.icns'],'app-icon')
     except ValueError:print('   no app icon, the app gets the default one (logs/app-icon.log says why)',flush=True)
    mode='full' if device else shader_mode()
    if mode=='none':print('Shaders are not bundled (OOT_BUNDLE_SHADERS=0): translated at first use',flush=True)
    else:
     shader_steps(work,tree,logs,run,device,mode=mode)
    if device:
     build_helpers().build_device_translator(tree, logs)
     # The phone's own Metal libraries and pipeline archive: the seed above is compiled for the device in ios/tools/build_ipa.py.
     run([py,tree/'ios/tools/build_ipa.py','--tree',tree,'--out',out,'--version','oot','--logs',logs,'--app-name','OcarinaOfTime','--bundle-id','org.macnativegames.oot',
         *([] if os.environ.get('OOT_IOS_ALL_SHADERS')=='1' else ['--listed-shaders-only']),   # user 2026-11-09: only the shaders the render pipelines use, for now
         *(['--image-outside'] if args.ios_game_data=='documents' else []),*[x for g in args.device_gpu or [] for x in ('--device-gpu',g)]],'build-ipa')
     remove_device_reminder()
    else:
     package_app(work,tree,out,'library' if args.mac_game_data_folder else args.mac_game_data,args.mac_game_data_folder,mode=mode)
    print(f'Built {out}; native gameplay validation is recorded separately.',flush=True)
    chain=re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: oot\b',(GAME/'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())[1]   # the shared layer's line for this game
    return out,tree,expected,chain
