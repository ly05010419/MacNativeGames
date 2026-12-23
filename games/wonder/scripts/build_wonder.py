#!/usr/bin/env python3
"""Build Super Mario Bros. Wonder.app from your own dump of Super Mario Bros. Wonder 1.0.0 in one command.

    python3.14 scripts/build_wonder.py --game WONDER.nsp --keys prod.keys (--firmware DIR | --shared-fonts DIR)
                                       [--update UPDATE-1.2.1.nsp] [--work Wonder_build] [--out "Super Mario Bros. Wonder.app"]

MNG Launcher's express update runs it with --from-work <the app's version> --work --out in place of the game files: the
same steps, on what an earlier build took from the game files into the work folder.

The game file is the 1.0.0 base game (NSP or XCI; an XCI carries the system fonts, an NSP needs --firmware or
--shared-fonts). With --update (the 1.2.1 update NSP, 010015100B514800) the app runs 1.2.1: its code comes from the update,
its RomFS is the base game's merged with the update's. Steps (each is skipped when its verified output is already there, so a stopped run can be started again):
 1. this folder copied into the work folder (<work>/wonder: the scripts write extracted/, rewritten/, analysis/ and build/
    next to themselves), the Python environment (<work>/venv, from requirements.txt) and the pinned SPIRV-Cross sources
 2. the code from the game file (or the update) and its two modules (main, sdk) rewritten for the Mac, each against
    assets/expected-v1.0.0.json (or expected-v1.2.1.json)
 3. the RomFS (3.7 GB, all six IVFC levels verified; with the update, merged from both) and the six system fonts
 4. SPIRV-Cross, the game binary, the launcher and the game's icon
 5. the app: the game data as a signed bundle in Contents/Helpers, checked once by macOS

There is no startup shader set for this game yet: each shader is translated the first time the game draws it, then cached.
Everything this writes stays in the work folder, which Git ignores: it holds game data, so never share or commit it. The
app keeps saves, the shader cache and its log in ~/Library/Application Support/MacNativeGames/Wonder and
~/Library/Logs/MacNativeGames/wonder.log; the build never touches them.
"""
import argparse
import concurrent.futures
import ctypes
import glob
import hashlib
import json
import os
import plistlib
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

GAME_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME_DIR.parents[1]))
from tools.port_app import adapter  # noqa: E402  what every port's build shares
# runtime/game_version.h TOTK_GAME_DIR (extracted/<version>, rewritten/<version>) -> the pinned hashes of that version
VERSIONS = {'wonder': json.loads((GAME_DIR / 'assets/expected-v1.0.0.json').read_text()),
            'wonder121': json.loads((GAME_DIR / 'assets/expected-v1.2.1.json').read_text())}
VERSION = 'wonder'   # main() sets the version to build: wonder (1.0.0) or, with --update, wonder121 (1.2.1)
EXPECTED = VERSIONS[VERSION]
APP_NAME, BUNDLE_ID, EXECUTABLE = 'Super Mario Bros. Wonder', 'org.macnativegames.wonder', 'Wonder'
DATA_FOLDER = 'Wonder'   # runtime/game_version.h GAME_FOLDER
TITLE_ID = '010015100b514000'
MODULES = ('main', 'sdk')   # the modules both versions ship (assets/expected-*.json rewritten_sha256)
SPIRV_CROSS = ('https://github.com/KhronosGroup/SPIRV-Cross.git', 'aa217aeb6c9f0ace7a0ab233b28807edf45eb165')
SPIRV_CROSS_SOURCES = ('main.cpp', 'spirv_cfg.cpp', 'spirv_cpp.cpp', 'spirv_cross.cpp', 'spirv_cross_parsed_ir.cpp',
                       'spirv_cross_util.cpp', 'spirv_glsl.cpp', 'spirv_hlsl.cpp', 'spirv_msl.cpp', 'spirv_parser.cpp',
                       'spirv_reflect.cpp')
SPIRV_CROSS_FLAGS = ('-O3', '-DNDEBUG', '-std=c++11', '-arch', 'arm64', '-Wno-deprecated-declarations')
LSREGISTER = '/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister'
DEPS = ('opus', 'libvpx')   # linked statically by the Makefile (tools/deps)


class BuildError(Exception):
    pass


def pinned_deps(*names):
    """OPUS_PREFIX, VPX_PREFIX, … in this process's environment, which the Makefile reads: the repository's tools/deps
    makes them once per Mac from pinned sources, so no Homebrew is needed (2026-11-12)."""
    from tools.deps import DepsError, env
    try:
        os.environ.update(env(*names))
    except DepsError as e:
        raise BuildError(str(e)) from None


def need_game(path, what):
    """Before a step clears a result it cannot use: without the game files (--from-work) nobody can make it again."""
    adapter.need_game(path, f'{what} of {EXPECTED["display_version"]}', BuildError)


def say(msg):
    print(f'[{time.strftime("%H:%M:%S")}] {msg}', flush=True)


def run(cmd, log, cwd=GAME_DIR, env=None):
    """Run a step with its whole output in log, a line a minute while it runs; on failure show the end of the log."""
    cmd = [str(c) for c in cmd]
    log.parent.mkdir(parents=True, exist_ok=True)
    done = threading.Event()

    def beat():
        t0 = time.time()
        while not done.wait(60):
            say(f'   ... still running ({(time.time() - t0) / 60:.0f} min)')
    threading.Thread(target=beat, daemon=True).start()
    try:
        with open(log, 'w') as f:
            p = subprocess.run(cmd, cwd=cwd, env=env, stdout=f, stderr=subprocess.STDOUT)
    finally:
        done.set()
    if p.returncode:
        tail = log.read_text(errors='replace').splitlines()[-25:]
        raise BuildError(f'{Path(cmd[1] if Path(cmd[0]).name.startswith("python") else cmd[0]).name} failed '
                         f'(exit {p.returncode}); full output: {log}\n' + '\n'.join(tail))


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
    return h.hexdigest()


def check(what, got, want):
    if got != want:
        raise BuildError(f'{what}: SHA-256 {got[:16]}... is not the expected {want[:16]}... '
                         f'(is this the supported game version, and the dump complete?)')


# ---- files: APFS clones where possible (the app is a clone of the work folder, no extra space) ----
_libc = None


def clonefile(src, dst):
    global _libc
    if _libc is None:
        _libc = ctypes.CDLL(None, use_errno=True)
        _libc.clonefile.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32]
    return _libc.clonefile(os.fsencode(src), os.fsencode(dst), 0) == 0


def clone(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists() or dst.is_symlink():
        dst.unlink()
    if not clonefile(src, dst):
        shutil.copy2(src, dst)


def copy_tree(src, dst):
    if not dst.exists():
        dst.parent.mkdir(parents=True, exist_ok=True)
        if clonefile(src, dst):
            return
    for p in sorted(src.rglob('*')):
        if p.is_file():
            clone(p, dst / p.relative_to(src))


def remove_tree(path):
    """Finder can put .DS_Store back while a bundle is deleted, which makes the last rmdir fail."""
    for _ in range(5):
        try:
            shutil.rmtree(path)
            return
        except OSError as error:
            if error.errno != 66 or not path.exists():
                raise
            time.sleep(0.2)
    shutil.rmtree(path)


def link(path, target):
    if path.is_symlink() or path.exists():
        if path.is_symlink() and path.resolve() == Path(target).resolve():
            return
        path.unlink() if path.is_symlink() else shutil.rmtree(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.symlink_to(target)


# ---- 1. inputs, the work tree and the Python environment ----
def input_kind(game):
    with game.open('rb') as f:
        if f.read(4) == b'PFS0':
            return 'nsp'
        f.seek(0x100)
        if f.read(4) == b'HEAD':
            return 'xci'
    raise BuildError(f'{game}: expected an XCI card image or an NSP')


def git_fetch(url, commit, dst, log):
    if (dst / '.git').is_dir() and subprocess.run(['git', '-C', dst, 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip() == commit:
        return
    if dst.exists():
        shutil.rmtree(dst)
    dst.mkdir(parents=True)
    run(['git', '-C', dst, 'init', '-q'], log)
    run(['git', '-C', dst, 'fetch', '-q', '--depth', '1', url, commit], log)
    run(['git', '-C', dst, 'checkout', '-q', 'FETCH_HEAD'], log)


def source_tree(work, logs, source=GAME_DIR):
    """<work>/wonder: this folder with the generated files inside it. Files are compared by content and a changed file gets
    the time of this copy, so make rebuilds what changed even when the checkout is older than the last build's objects; one
    this folder no longer has goes from the copy (the Makefile compiles what lies there), what the build made there stays."""
    tree = work / 'wonder'
    tree.mkdir(parents=True, exist_ok=True)
    generated = ('extracted', 'rewritten', 'build', 'analysis', '.venv', 'tooling', 'Wonder_build')
    excludes = [f'--exclude=/{name}' for name in generated]
    run(['rsync', '-rlpD', '--checksum', '--delete', '--exclude=__pycache__', '--exclude=*.app/', *excludes, f'{source}/',
         f'{tree}/'], logs / 'sources.log')
    # its links into the repository's shared/ (runtime/movie_pace.h, …; 3964c8a2) point nowhere in the copy: their files
    adapter.resolve_outside_links(source, tree, skip=generated)
    return tree


def prepare_work(work, python, logs):
    tree = source_tree(work, logs)
    say('1. fetching the pinned SPIRV-Cross sources')
    git_fetch(*SPIRV_CROSS, work / 'src/SPIRV-Cross', logs / 'fetch-spirv-cross.log')
    venv = work / 'venv'
    if not (venv / 'bin/python').exists():
        say('1. Python environment for the build tools')
        run([python, '-m', 'venv', '--clear', venv], logs / 'venv.log')
    run([venv / 'bin/python', '-m', 'pip', 'install', '-q', '-r', tree / 'requirements.txt'], logs / 'pip.log')
    probe = subprocess.run([venv / 'bin/python', '-c', 'import compression.zstd'], capture_output=True)
    if probe.returncode:
        raise BuildError(f'{venv}: needs Python 3.14; start the build with python3.14, or delete the venv folder made by an older Python')
    link(tree / '.venv', venv)
    for name in ('analysis', 'build'):
        (tree / name).mkdir(exist_ok=True)
    return tree


# ---- 2. code ----
def step_code(tree, game, keys, logs, update=None):
    py = tree / '.venv/bin/python'
    source = update or game   # the code of 1.2.1 is the update's
    exefs = tree / f'extracted/{VERSION}/exefs'
    want = EXPECTED['exefs_sha256']
    manifest = exefs.parent / 'extraction-manifest.json'   # extract_romfs.py reads the game file named there
    try:
        read = json.loads(manifest.read_text()).get('source')
    except (OSError, ValueError):
        read = None
    same_source = read == str(source) if source else bool(read)
    if not same_source or not all((exefs / n).is_file() and (n == 'main.npdm' or sha256(exefs / n) == h) for n, h in want.items()):
        need_game(source, 'code')
        say('2. code: extracting the ExeFS from the ' + ('update' if update else 'game file'))
        if exefs.exists():
            shutil.rmtree(exefs)
        manifest.unlink(missing_ok=True)
        run([py, 'scripts/extract_exefs.py', source, '--keys', keys, '--output', exefs, '--title-id', EXPECTED['title_id'],
             *(['--update'] if update else [])],
            logs / 'extract-exefs.log', cwd=tree)
    for n, h in want.items():
        if not (exefs / n).is_file():
            raise BuildError(f'ExeFS {n} is missing; not the supported version')
        if n == 'main.npdm' and sha256(exefs / n) != h:   # a dump tool may sign it again; the game does not use it
            say('2. code: main.npdm differs from the reference dump (signed again by a dump tool?); the game does not use it')
            continue
        check(f'ExeFS {n}', sha256(exefs / n), h)
    if not (tree / f'extracted/{VERSION}/elf/main-inventory.json').exists():
        run([py, 'scripts/prepare_modules.py', exefs, '--output', tree / f'extracted/{VERSION}/elf'], logs / 'prepare-modules.log', cwd=tree)
    out = tree / f'rewritten/{VERSION}'
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0')
    for name in sorted(MODULES, key=lambda n: n == 'main'):   # main last: the big one
        image, h = out / f'{name}.patched.bin', EXPECTED['rewritten_sha256'][f'{name}.patched.bin']
        if image.is_file() and sha256(image) == h:
            continue
        say(f'2. code: rewriting {name} for the Mac' + (' (the big one: about a minute)' if name == 'main' else ''))
        run([py, 'third_party/d2r/patch_nso.py', exefs / name, out, name], logs / f'rewrite-{name}.log', cwd=tree, env=env)
        check(f'rewritten {name}', sha256(image), h)
    # The loader binds itself to these images (scripts/prepare_runtime.py reads this report).
    report = dict(format=1, status='pass', rom_version=VERSION, scope=f'hash match with the {EXPECTED["display_version"]} rewrite',
                  module_file_sha256={**{f'extracted/{VERSION}/exefs/{n}': want[n] for n in MODULES},
                                      **{f'rewritten/{VERSION}/{n}.patched.bin': EXPECTED['rewritten_sha256'][f'{n}.patched.bin'] for n in MODULES}})
    path = tree / f'analysis/{VERSION}-port/phase12-validation.json'
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(report, indent=2) + '\n'
    if not path.is_file() or path.read_text() != text:   # unchanged: make keeps the tables
        path.write_text(text)


# ---- 3. data ----
def romfs_valid(romfs):
    try:
        index = json.loads((romfs / 'index.json').read_text())
        return index['romfs_sha256'] == EXPECTED['romfs']['sha256'] and (romfs / 'romfs.bin').stat().st_size == EXPECTED['romfs']['size']
    except (OSError, ValueError, KeyError):
        return False


def fonts_valid(folder):
    """scripts/extract_shared_fonts.py finished: six fonts, each <type>-<name>.bfttf with the SHA-256 the manifest names."""
    try:
        manifest = json.loads((folder / 'manifest.json').read_text())
        return (manifest.get('status') == 'pass' and [f['type'] for f in manifest['fonts']] == list(range(6))
                and all(sha256(folder / f"{f['type']}-{f['name']}.bfttf") == f['sha256'] for f in manifest['fonts']))
    except (OSError, ValueError, KeyError, TypeError):
        return False


def step_data(tree, game, keys, logs, firmware=None, shared_fonts=None, update=None):
    py = tree / '.venv/bin/python'
    romfs = tree / f'extracted/{VERSION}/romfs'
    if not romfs_valid(romfs):
        need_game(game, 'RomFS')
        say(f"3. data: extracting and verifying the RomFS ({EXPECTED['romfs']['size'] / 1e9:.1f} GB, a minute or two)"
            + (', the base game\'s merged with the update\'s' if update else ''))
        if romfs.exists():
            shutil.rmtree(romfs)
        if update:
            run([py, 'scripts/merge_romfs.py', game, update, '--keys', keys, '--title', EXPECTED['title_id'], '--output', romfs],
                logs / 'merge-romfs.log', cwd=tree)
        else:
            run([py, 'scripts/extract_romfs.py', '--keys', keys, '--manifest', romfs.parent / 'extraction-manifest.json',
                 '--output', romfs], logs / 'extract-romfs.log', cwd=tree)
        check('RomFS', json.loads((romfs / 'index.json').read_text())['romfs_sha256'], EXPECTED['romfs']['sha256'])
    fonts = tree / 'extracted/firmware/shared-fonts'
    if shared_fonts and shared_fonts.resolve() != fonts.resolve():
        if not fonts_valid(shared_fonts):
            raise BuildError(f'{shared_fonts}: not a verified font folder (manifest.json and the six .bfttf files it names)')
        if not fonts_valid(fonts) or (shared_fonts / 'manifest.json').read_bytes() != (fonts / 'manifest.json').read_bytes():
            if fonts.exists():
                shutil.rmtree(fonts)
            copy_tree(shared_fonts, fonts)
    elif not fonts_valid(fonts):
        need_game(game, 'system fonts')
        if not firmware and input_kind(game) != 'xci':
            raise BuildError('an NSP carries no system fonts: pass --firmware <unpacked firmware NCA folder> or '
                             '--shared-fonts <a verified font folder>')
        say('3. data: the six system fonts' + ('' if firmware else " from the card image's system update partition"))
        if fonts.exists():
            shutil.rmtree(fonts)
        source_args = ['--firmware', firmware] if firmware else ['--xci', game]
        run([py, 'scripts/extract_shared_fonts.py', '--keys', keys, *source_args, '--output', fonts], logs / 'shared-fonts.log', cwd=tree)
    if not fonts_valid(fonts):
        raise BuildError(f'the system fonts in {fonts} do not check out (see {logs / "shared-fonts.log"})')


# ---- 4. binary, launcher, icon ----
def build_spirv_cross(tree, logs):
    """The spirv-cross program with clang (the sources and flags of SPIRV-Cross's CMake Release build of it)."""
    src, out = tree.parent / 'src/SPIRV-Cross', tree / 'build/spirv-cross'
    if (out / 'spirv-cross').is_file():
        return
    say('4. app: building SPIRV-Cross with clang')
    objs = out / 'obj'
    objs.mkdir(parents=True, exist_ok=True)

    def compile_one(name):
        run(['xcrun', 'clang++', *SPIRV_CROSS_FLAGS, '-c', src / name, '-o', objs / (name + '.o')], logs / 'spirv-cross' / (name + '.log'))
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        list(pool.map(compile_one, SPIRV_CROSS_SOURCES))
    run(['xcrun', 'clang++', '-arch', 'arm64', *[objs / (n + '.o') for n in SPIRV_CROSS_SOURCES], '-o', out / 'spirv-cross'],
        logs / 'spirv-cross' / 'link.log')


def step_binary(tree, game, keys, logs):
    say('4. app: the game binary and the launcher')
    run(['make', f'-j{os.cpu_count() or 4}', f'VERSION={VERSION}', 'runtime'], logs / 'runtime.log', cwd=tree)
    # the launcher is per version (runtime/game_version.h: the version it checks, the folder it starts, the backup of saves)
    defines = ['-DGAME_WONDER=1', *(['-DWONDER_V121=1'] if VERSION == 'wonder121' else [])]
    run(['xcrun', 'clang', '-fobjc-arc', '-O2', '-Wall', '-Ithird_party/d2r_gfx/gfx/nvn', '-Iruntime', *defines,
         'app/launcher.m', '-framework', 'AppKit',
         '-framework', 'GameController', '-framework', 'IOKit', '-o', 'build/app-launcher'], logs / 'launcher.log', cwd=tree)
    icon = tree / 'build/AppIcon.icns'
    if game and not icon.exists():   # the game's own icon from its control data; optional
        try:
            run([tree / '.venv/bin/python', 'scripts/extract_app_icon.py', game, '--keys', keys, '--title', TITLE_ID,
                 '--output', icon], logs / 'app-icon.log', cwd=tree)
        except BuildError as e:
            say(f'   no app icon, the app gets the default one ({str(e).splitlines()[0]})')


# ---- 5. the app ----
def data_bundle(tree, logs):
    """The RomFS image as a bundle of its own, signed once and kept in the work folder (build/data-bundles): the app
    carries a clone of it in Contents/Helpers and its seal records only the bundle's signature, so a packaging does not
    hash the image again. The stamp names the image (size, modification time and the SHA-256 the extraction verified).
    The game opens the image through a link at extracted/<version>/romfs/romfs.bin and checks it itself."""
    image = tree / f'extracted/{VERSION}/romfs/romfs.bin'
    bundle = tree / f'build/data-bundles/GameData-{VERSION}.bundle'
    stamp = bundle.with_name(bundle.name + '.json')
    st = image.stat()
    want = dict(format=2, size=st.st_size, mtime_ns=st.st_mtime_ns,
                sha256=json.loads((image.parent / 'index.json').read_text()).get('romfs_sha256'))
    try:
        if (bundle / 'Contents/_CodeSignature/CodeResources').is_file() and json.loads(stamp.read_text()) == want:
            return bundle
    except (OSError, ValueError):
        pass
    say('5. app: signing the game data once (later builds reuse it)')
    tmp = bundle.with_name(bundle.name + '.partial')
    if tmp.exists():
        shutil.rmtree(tmp)
    clone(image, tmp / 'Contents/Resources/romfs.bin')
    (tmp / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier=f'{BUNDLE_ID}.data.{VERSION}', CFBundleName='Game data', CFBundlePackageType='BNDL',
        CFBundleShortVersionString=EXPECTED['display_version'], CFBundleVersion='1')))
    run(['codesign', '--force', '--sign', '-', tmp], logs / 'sign-data.log')   # nested: not the app (a bundle in Contents/Helpers)
    run(['codesign', '--verify', '--strict', tmp], logs / 'verify-data.log')
    stamp.unlink(missing_ok=True)
    if bundle.exists():
        shutil.rmtree(bundle)
    tmp.rename(bundle)
    stamp.write_text(json.dumps(want))
    return bundle


def seal_problem(app):
    """None when the app's own seal verifies, else what codesign said, its first lines on one line (build_app.seal_problem;
    the site's report 115 said only that a seal did not verify)."""
    done = subprocess.run(['codesign', '--verify', '--strict', '-v', app], capture_output=True, text=True, errors='replace')
    if done.returncode == 0:
        return None
    said = [line.strip() for line in (done.stderr + done.stdout).splitlines() if line.strip()]
    return '; '.join(said[:6]) or f'codesign exit {done.returncode}, nothing printed'


def app_seal_valid(app):
    return seal_problem(app) is None


def keep_game_data(new, old):
    """When the installed app carries the same signed game data (same signature, Info.plist and image size), move its
    data bundle into the new app in place of the fresh clone: the image keeps its inode and times, so the runtime's
    RomFS check (keyed by them) still matches and the first start does not hash the image again."""
    image = 'Contents/Resources/romfs.bin'
    kept = False
    for bundle in sorted((new / 'Contents/Helpers').glob('GameData-*.bundle')):
        before = old / 'Contents/Helpers' / bundle.name
        if not all((before / rel).is_file() and (before / rel).read_bytes() == (bundle / rel).read_bytes()
                   for rel in ('Contents/_CodeSignature/CodeResources', 'Contents/Info.plist')):
            continue
        if not (before / image).is_file() or (before / image).stat().st_size != (bundle / image).stat().st_size:
            continue
        fresh = new.with_name(f'{new.name}.{bundle.name}.fresh')
        if fresh.exists():
            remove_tree(fresh)
        bundle.rename(fresh)
        try:
            before.rename(bundle)
        except OSError:
            fresh.rename(bundle)
            continue
        if not app_seal_valid(new):
            bundle.rename(before)
            fresh.rename(bundle)
            continue
        remove_tree(fresh)
        kept = True
    return kept


def install_app(new, out):
    """Put the signed app `new` at `out`, its seal checked before the installed app is touched. The .app folder itself
    stays (macOS keeps its first-run check of an app with the folder) and takes the new contents; the replaced contents
    are deleted in the background."""
    kept = out.exists() and keep_game_data(new, out)
    if not kept and not app_seal_valid(new):
        raise BuildError(f'{new}: the new app\'s signature does not verify (codesign --verify --strict: '
                         f'{seal_problem(new) or "it verified when asked again"}); the installed app is unchanged')
    leftovers = sorted(out.parent.glob(f'{glob.escape(out.name)}.replaced-*'))
    if out.exists():
        old = out.with_name(f'{out.name}.replaced-{os.getpid()}')
        if old.exists():
            remove_tree(old)
        old.mkdir()
        for entry in list(out.iterdir()):
            entry.rename(old / entry.name)
        for entry in list(new.iterdir()):
            entry.rename(out / entry.name)
        new.rmdir()
        leftovers.append(old)
    else:
        new.rename(out)
    for path in leftovers:
        subprocess.Popen(['rm', '-rf', str(path)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, start_new_session=True)
    return kept


def step_app(tree, out, logs):
    tmp = out.with_name(out.name + '.partial')
    if tmp.exists():
        remove_tree(tmp)
    res = tmp / 'Contents/Resources/totk'   # the launcher's game folder (app/launcher.m)
    clone(tree / ('build/wonder-native' if VERSION == 'wonder' else f'build/wonder-native-{VERSION}'), res / 'build/totk-native')
    files = ['build/spirv-cross/spirv-cross', f'extracted/{VERSION}/romfs/runtime-index.bin']   # romfs.bin: data_bundle
    files += [f'rewritten/{VERSION}/{m}.patched.bin' for m in MODULES]
    # the game data folder the runtime reads at start (runtime/game_data.h: module tables, RomFS and font hashes; make game-data)
    files += [f'build/game-data/{VERSION}/{name}' for name in ('runtime-tables.bin', 'rewriter.txt', 'romfs-config.txt', 'shared-fonts.txt')]
    for rel in files:
        clone(tree / rel, res / rel)
    clone(tree / 'prebuilt/macos-arm64/totk_xlate', res / 'build/shader-service/totk_xlate')   # where totk_shader_rt.m looks for it
    copy_tree(tree / 'extracted/firmware/shared-fonts', res / 'extracted/firmware/shared-fonts')
    bundle = data_bundle(tree, logs)   # after the copies above: signing it is slow
    copy_tree(bundle, tmp / 'Contents/Helpers' / bundle.name)
    link_path = res / f'extracted/{VERSION}/romfs/romfs.bin'
    link_path.parent.mkdir(parents=True, exist_ok=True)
    link_path.symlink_to(os.path.relpath(tmp / 'Contents/Helpers' / bundle.name / 'Contents/Resources/romfs.bin', link_path.parent))
    clone(tree / 'build/app-launcher', tmp / f'Contents/MacOS/{EXECUTABLE}')
    from tools.port_app import bundle as port_bundle
    info = dict(CFBundleDevelopmentRegion='en', CFBundleExecutable=EXECUTABLE, CFBundleIdentifier=BUNDLE_ID, CFBundleName=APP_NAME,
                CFBundleDisplayName=APP_NAME, CFBundlePackageType='APPL', CFBundleShortVersionString=EXPECTED['display_version'],
                CFBundleVersion=str(EXPECTED['version'] + 1), LSMinimumSystemVersion='26.0', NSHighResolutionCapable=True,
                LSApplicationCategoryType='public.app-category.action-games', LSSupportsGameMode=True,
                GCSupportsControllerUserInteraction=True,
                # what made the app, as build_app.record_update_source writes it: a rebuild without --work (MNG Launcher,
                # build_app.default_work) reuses this work folder
                **port_bundle.update_record(tree.parent.resolve(), GAME_DIR.parents[1]))
    icon = tree / 'build/AppIcon.icns'
    if icon.exists():
        clone(icon, tmp / 'Contents/Resources/AppIcon.icns')
        info['CFBundleIconFile'] = 'AppIcon'
    (tmp / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    (tmp / 'Contents/PkgInfo').write_bytes(b'APPL????')
    # the bundle ID as the designated requirement (build_app.sign_app): macOS keeps the player's "removable volume" answer
    # across builds, which an ad hoc signature's code hash does not (tests/test_app_signature_requirement.py)
    run(['codesign', '--force', '--sign', '-', f'-r=designated => identifier "{BUNDLE_ID}"', tmp],
        logs / 'sign-app.log')   # a failed seal leaves the installed app alone
    old_binary = out / 'Contents/Resources/totk/build/totk-native'
    notified = 0
    while old_binary.is_file():   # replacing the resources of a running game is not safe: wait for it to close
        processes = subprocess.run(['ps', '-axo', 'comm='], capture_output=True, text=True, check=True).stdout.splitlines()
        if str(old_binary.resolve()) not in (p.strip() for p in processes):
            break
        if time.monotonic() - notified >= 60:
            say('5. app: the new app is ready; waiting for the running game to close before replacing it')
            notified = time.monotonic()
        time.sleep(2)
    if install_app(tmp, out):
        say('5. app: the game data is unchanged; kept the installed copy, so the first start need not check it again')


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--game', type=Path, help='the 1.0.0 base game (NSP, or XCI)')
    ap.add_argument('--keys', type=Path, help='your prod.keys')
    ap.add_argument('--update', type=Path, help='the 1.2.1 update NSP (010015100B514800); the app then runs 1.2.1')
    ap.add_argument('--work', type=Path, help='work folder (default: Wonder_build next to the game file)')
    ap.add_argument('--out', type=Path, help='the app to write (default: next to the game file)')
    fonts = ap.add_mutually_exclusive_group()
    fonts.add_argument('--firmware', type=Path, help='an unpacked firmware NCA folder with the six system fonts (needed for an NSP)')
    fonts.add_argument('--shared-fonts', type=Path, help='a font folder an earlier build verified (manifest.json + six .bfttf)')
    a = adapter.script_args(ap, argv, ('game', 'keys'))
    t0 = time.time()
    game, keys, update = (p and p.expanduser().resolve() for p in (a.game, a.keys, a.update))   # None with --from-work
    for p in filter(None, (game, keys, update)):
        if not p.is_file():
            raise BuildError(f'no such file: {p}')
    if game:
        input_kind(game)
    if update and input_kind(update) != 'nsp':
        raise BuildError(f'{update}: the 1.2.1 update is an NSP')
    global VERSION, EXPECTED
    VERSION = 'wonder121' if update else 'wonder'
    if a.from_work:
        VERSION = adapter.version_folder(VERSIONS, a.from_work, BuildError)
    EXPECTED = VERSIONS[VERSION]
    work = a.work.expanduser().resolve() if a.work else game.parent / 'Wonder_build'
    out = a.out.expanduser().resolve() if a.out else game.parent / f'{APP_NAME}.app'
    if out.suffix != '.app':
        raise BuildError(f'the output must end in .app: {out}')
    pinned_deps(*DEPS)
    work.mkdir(parents=True, exist_ok=True)
    logs = work / 'logs/build'
    if game and shutil.disk_usage(work).free / 2**30 < 10 and not romfs_valid(work / f'wonder/extracted/{VERSION}/romfs'):
        raise BuildError('needs about 10 GB free for the work folder (the app itself is an APFS clone of it on the same volume)')
    say(f'{APP_NAME} {EXPECTED["display_version"]}; work folder {work}')
    tree = prepare_work(work, sys.executable, logs)
    step_code(tree, game, keys, logs, update=update)
    step_data(tree, game, keys, logs, firmware=a.firmware and a.firmware.expanduser().resolve(),
              shared_fonts=a.shared_fonts and a.shared_fonts.expanduser().resolve(), update=update)
    build_spirv_cross(tree, logs)
    step_binary(tree, game, keys, logs)
    say(f'5. app: assembling {out}')
    step_app(tree, out, logs)
    subprocess.run([LSREGISTER, '-f', out], check=False)   # the app is built either way (build_app.register_app)
    say('5. app: macOS checks the app once (seconds when this app folder was checked before, a few minutes for a new one)')
    r = subprocess.run([out / f'Contents/MacOS/{EXECUTABLE}', '--check'], capture_output=True, text=True, timeout=1800)
    if r.returncode:
        raise BuildError(f'the app does not start: {(r.stdout + r.stderr).strip()}')
    say(f'done in {(time.time() - t0) / 60:.0f} min: {out}')
    say('Open it from Finder. The first start verifies the game data. There is no startup shader set for this game yet: '
        'each shader is translated the first time the game uses it (a short stutter) and cached for later starts. Saves, '
        f'the shader cache and the log go to ~/Library/Application Support/MacNativeGames/{DATA_FOLDER} and '
        '~/Library/Logs/MacNativeGames/wonder.log.')


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except BuildError as e:
        print(f'ERROR: {e}', file=sys.stderr)
        sys.exit(1)
