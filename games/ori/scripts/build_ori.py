#!/usr/bin/env python3
"""Build Ori and the Blind Forest: Definitive Edition 1.0.1 for Apple silicon from your own game file, in one command.

    cd games/ori
    python3.14 scripts/build_ori.py --game <card image or base game> -k <prod.keys> [--update <1.0.1 update.nsp>]
                                    [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--out <folder>]

Steps (a second run reuses every finished one):
  1. code: the 1.0.1 ExeFS (from the card image, which holds the update, or from --update), checked against
     assets/expected-v101.json (hashes only), then every module rewritten for Apple silicon (third_party/d2r)
  2. data: the RomFS merged with the update, the system shared fonts (from the XCI, or --firmware / --shared-fonts for an
     NSP)
  3. runtime: make runtime (the native host, the NVN-on-Metal layer, the shader translator and SPIRV-Cross)
  4. app: "Ori and the Blind Forest.app" next to the game file (or in --out), which carries everything it runs with
MNG Launcher's express update runs it with --from-work <the app's version> --out in place of the game files: the same
steps, on what an earlier build took from the game files into this folder.
Game data stays in this folder (extracted/, rewritten/, build/: git ignores them) and in the app; never share either.
Saves, the shader cache and the log live in ~/Library/Application Support/MacNativeGames/Ori and
~/Library/Logs/MacNativeGames/ori.log; a build reads the shader cache (see make_seed) and never changes it.
"""
import argparse, hashlib, json, os, plistlib, re, shutil, subprocess, sys, time
from pathlib import Path

ORI = Path(__file__).resolve().parents[1]
TITLE = '010061D00DB74000'
V = 'v101'
EXPECTED = json.loads((ORI / 'assets/expected-v101.json').read_text())
APP_NAME = 'Ori and the Blind Forest'
BUNDLE_ID = 'org.macnativegames.ori'
DATA = Path.home() / 'Library/Application Support/MacNativeGames/Ori'


class BuildError(Exception):
    pass


def need_game(path, what):
    """Before a step clears a result it cannot use: without the game files (--from-work) nobody can make it again. The words
    of tools/port_app/adapter.py need_game, which the copy of this folder in the work folder cannot import."""
    if path is None:
        raise BuildError(f'the work folder has no verified {what} of {EXPECTED["version"]}: a full build is required')


def say(msg):
    print(f'[{time.strftime("%H:%M:%S")}] {msg}', flush=True)


def run(cmd, log, env=None):
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, 'w') as f:
        code = subprocess.run([str(c) for c in cmd], cwd=ORI, env=env, stdout=f, stderr=subprocess.STDOUT).returncode
    if code:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-20:])
        raise BuildError(f'{Path(str(cmd[1] if Path(str(cmd[0])).name.startswith("python") else cmd[0])).name} failed '
                         f'(exit {code}); full output: {log}\n{tail}')


def venv():
    """This folder's Python environment, made again when requirements.txt names other packages."""
    py, made, packages = ORI / '.venv/bin/python', ORI / '.venv/requirements.txt', (ORI / 'requirements.txt').read_text()
    if not py.exists() or not made.is_file() or made.read_text() != packages:
        say('1/4 code: installing the Python packages the scripts need (once)')
        subprocess.run([sys.executable, '-m', 'venv', '--clear', ORI / '.venv'], check=True)
        subprocess.run([py, '-m', 'pip', 'install', '-q', '-r', ORI / 'requirements.txt'], check=True)
        made.write_text(packages)
    return py


def card_update(game, update, keys):
    """The file the 1.0.1 code and data come from: --update, or the game file itself when it is a card image that holds
    the update (an update Program NCA, with a BKTR section). Checks the base game is Ori."""
    sys.path.insert(0, str(ORI / 'scripts'))
    from extract_exefs import load_keys, container_entries, nca_inventory, is_bktr
    k = load_keys(keys)

    def programs(path):
        with path.open('rb') as f:
            _, entries = container_entries(f, path.stat().st_size)
            return [(r['title_id'].upper(), is_bktr(h)) for r, h in nca_inventory(f, entries, k) if r['content_type'] == 0]
    found = programs(game)
    if TITLE not in {t for t, _ in found}:
        raise BuildError(f'{game.name} is not Ori and the Blind Forest: Definitive Edition ({TITLE}); it holds {sorted({t for t, _ in found})}')
    if update:
        return update
    if any(bktr for _, bktr in found):
        return game
    raise BuildError(f'{game.name} holds the base game only: give the 1.0.1 update with --update')


def stale_rewrite():
    record = ORI / f'rewritten/{V}/build_src.sha256'
    return record.exists() and record.read_text().split()[0] != hashlib.sha256((ORI / 'third_party/d2r/patch_nso.py').read_bytes()).hexdigest()


# What the app carries, from this folder: the runtime and its translator tools (found next to the executable,
# build/..), the rewritten code, the game data, main's ExeFS (TOTK_PCHTXT) and the fonts.
ROMFS = f'extracted/{V}/romfs'
APP_PARTS = ('build/ori-native', 'build/shader-service', 'build/spirv-cross/spirv-cross', f'rewritten/{V}',
             ROMFS, f'extracted/{V}/exefs', 'extracted/firmware/shared-fonts')
TITLE_ROWS = 1000   # warm-list rows the first frame waits for: the start, the title screen and its menu
SEED_FILE = re.compile(r'^(?:[0-9a-f]{64}\.variants|[0-9a-f]{64}-[0-9a-f]{12}_b\.(?:metal|json|metallib))$')   # totk_shader_seed.h


def clone(src, dst):
    """An APFS clone when on the same volume (no extra space), else a copy."""
    if subprocess.run(['cp', '-Rc', src, dst], capture_output=True).returncode:
        subprocess.run(['cp', '-R', src, dst], check=True)


def make_seed(cache, lists, out):
    """The app's prepared shaders (build/shader-seed, totk_shader_seed.h): the translations your own play collected in
    the shader cache and the pipelines it built, so a fresh install (another Mac) imports them on its first start and
    builds every known pipeline before the first frame instead of translating while the game plays. Nothing when
    the game has not been played yet."""
    chain = re.search(r'#define DMSH_CHAIN "([^"]+)"', (ORI / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())[1]
    out.mkdir(parents=True)
    files = {}
    for f in sorted(cache.iterdir()):
        if SEED_FILE.match(f.name):
            clone(f, out / f.name)
            files[f.name] = hashlib.sha256((out / f.name).read_bytes()).hexdigest()
    rows, seen = [], set()
    for path in lists:   # every pipeline row once, in the order the game met them
        if path.exists():
            for r in path.read_text().splitlines():
                if r.strip() and r not in seen: seen.add(r); rows.append(r)
    (out / 'pso_manifest.tsv').write_text('\n'.join(rows) + '\n')
    # The first frame waits for the first warm list only (nvn_mtl.m: pso_title.tsv beside the executable).
    (out.parent / 'pso_title.tsv').write_text('\n'.join(rows[:TITLE_ROWS]) + '\n')
    files['pso_manifest.tsv'] = hashlib.sha256((out / 'pso_manifest.tsv').read_bytes()).hexdigest()
    shaders = sum(name.endswith('_b.metal') for name in files)
    (out / 'seed-manifest.json').write_text(json.dumps({'chain': chain, 'schema': 1, 'shaders': shaders, 'files': files}) + '\n')
    return shaders, len(rows)


def make_shader_libs(seed, cache, out):
    """The seed's shaders compiled ahead of time for the GPU with Xcode's Metal toolchain: build/shader-libs/<SHA-256
    of the MSL>.metallib, which nvn_mtl.m shader_lib_prebuilt loads instead of compiling the source. Same option as the
    runtime (safe math). Kept in cache (build/shader-libs-cache), so building again compiles only new shaders."""
    import concurrent.futures
    found = subprocess.run(['xcrun', '--find', 'metal'], capture_output=True, text=True)
    metal = found.stdout.strip()
    if found.returncode or not metal or subprocess.run([metal, '--version'], capture_output=True).returncode:
        say('4/4 app: no Metal toolchain (xcodebuild -downloadComponent MetalToolchain): the shaders are compiled on the first start instead')
        return 0
    files = json.loads((seed / 'seed-manifest.json').read_text())['files']
    todo = {digest: seed / name for name, digest in files.items() if name.endswith('_b.metal')}
    cache.mkdir(parents=True, exist_ok=True)
    missing = {d: s for d, s in todo.items() if not (cache / f'{d}.metallib').is_file()}
    say(f'4/4 app: compiling {len(missing)} of {len(todo)} shaders for the GPU ahead of time')

    def compile_one(item):
        digest, source = item
        partial = cache / f'{digest}.partial'
        if subprocess.run([metal, '-fmetal-math-mode=safe', '-o', partial, source], capture_output=True).returncode:
            partial.unlink(missing_ok=True); return source.name
        partial.replace(cache / f'{digest}.metallib')
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        failed = [f for f in pool.map(compile_one, missing.items()) if f]
    if failed: say(f'   {len(failed)} shaders did not compile ahead of time; they are compiled when first used')
    out.mkdir(parents=True, exist_ok=True)
    libs = [cache / f'{d}.metallib' for d in todo if (cache / f'{d}.metallib').is_file()]
    for lib in libs: clone(lib, out / lib.name)
    return len(libs)


def fonts_ready(folder):
    """A folder with the six fonts its manifest names, as scripts/prepare_shared_fonts.py checks them."""
    try:
        manifest = json.loads((folder / 'manifest.json').read_text())
        rows = manifest['fonts']
        return manifest.get('status') == 'pass' and [f['type'] for f in rows] == list(range(6)) and all(
            (folder / f"{f['type']}-{f['name']}.bfttf").stat().st_size == f['bfttf_bytes'] == f['font_bytes'] + 8
            for f in rows)
    except (OSError, ValueError, KeyError, TypeError):
        return False


def romfs_ready(repo):
    """The merged image, of the size the index names that its extraction wrote when it had verified it."""
    try:
        return bool(port_app(repo).index_sha256(ORI / ROMFS))
    except ValueError:
        return False


def take_fonts(folder):
    """--shared-fonts: a verified font folder (an earlier build's, or MNG Launcher's open-source fonts) as this build's
    extracted/firmware/shared-fonts, the six rows scripts/prepare_shared_fonts.py checks; kept when it is the same."""
    fonts = ORI / 'extracted/firmware/shared-fonts'
    if not fonts_ready(folder):
        raise BuildError(f'{folder} is not a verified shared-fonts folder (manifest.json and its six .bfttf files)')
    if (fonts / 'manifest.json').is_file() and (fonts / 'manifest.json').read_bytes() == (folder / 'manifest.json').read_bytes():
        return
    say('2/4 data: taking the system shared fonts from ' + str(folder))
    shutil.rmtree(fonts, ignore_errors=True)
    fonts.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(folder, fonts)


def update_record(record):
    """What made the app (--record-repo, --record-work, --record-python; build_app.record_update_source's keys), for MNG
    Launcher: a rebuild reuses the work folder the app records (games/ori/build.py runs this script in a copy there)."""
    repo, work, python = record
    if not work:
        return {}
    port_app(repo)
    from tools.port_app import bundle
    return bundle.update_record(Path(work).resolve(), repo or ORI.parents[1], str(python or sys.executable))


def port_app(repo):
    """The repository's tools/port_app.game_data: the checkout --record-repo names (games/ori/build.py runs this script in
    a copy in the work folder), else the one this folder is in."""
    for root in (repo, ORI.parents[1]):
        if root and (Path(root) / 'tools/port_app/game_data.py').is_file():
            if str(root) not in sys.path:
                sys.path.insert(0, str(root))
            from tools.port_app import game_data
            return game_data
    raise BuildError('no tools/port_app beside this folder: run games/ori/build.py, or this script in the checkout')


def make_app(app, icon, version, record=(None, None, None)):
    if app.exists():
        shutil.rmtree(app)
    game = app / 'Contents/Resources/game'
    for part in APP_PARTS:
        (game / part).parent.mkdir(parents=True, exist_ok=True)
        if part == ROMFS:   # all but the image, which goes to its GameData bundle below
            (game / part).mkdir()
            for f in sorted((ORI / part).iterdir()):
                if f.name != 'romfs.bin':
                    clone(f, game / part / f.name)
            continue
        clone(ORI / part, game / part)
    # The RomFS image as Tears of the Kingdom's app carries it (build_app.data_bundle; user 2026-12-09: "统一 以后 不要问我 必须和
    # 塞尔达 统一！！！"): a bundle of its own, Contents/Helpers/GameData-<version>.bundle, signed once here and kept while the
    # image is the same, opened through the link romfs/romfs.bin; the app's seal records only the bundle's signature, so a
    # packaging no longer hashes the image (tools/port_app/game_data.py). Its SHA-256 is its index's, the one
    # scripts/prepare_romfs_backend.py builds into the runtime.
    port_app(record[0]).carry(app, ORI / ROMFS, game / ROMFS / 'romfs.bin', version, BUNDLE_ID, ORI, logs=ORI / 'build/logs')
    cache = DATA / 'shader-cache'
    if cache.is_dir():
        shaders, pipelines = make_seed(cache, [DATA / 'profile/pso_user.tsv', cache / 'pso_collected.tsv'], game / 'build/shader-seed')
        say(f'4/4 app: {shaders} shaders and {pipelines} pipelines from your own play go into the app')
        libs = make_shader_libs(game / 'build/shader-seed', ORI / 'build/shader-libs-cache', game / 'build/shader-libs')
        if libs: say(f'4/4 app: {libs} shaders compiled for the GPU go into the app')
    (app / 'Contents/MacOS').mkdir(parents=True)
    info = {'CFBundleExecutable': 'game', 'CFBundleIdentifier': BUNDLE_ID, 'CFBundleName': APP_NAME,
            'CFBundleDisplayName': APP_NAME, 'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': version,
            'LSMinimumSystemVersion': '26.0', 'NSHighResolutionCapable': True,
            'LSApplicationCategoryType': 'public.app-category.action-games', **update_record(record)}
    if icon.exists():
        shutil.copy(icon, app / 'Contents/Resources/AppIcon.icns')
        info['CFBundleIconFile'] = 'AppIcon'
    with open(app / 'Contents/Info.plist', 'wb') as f:
        plistlib.dump(info, f)
    log = '"$HOME/Library/Logs/MacNativeGames/ori.log"'
    data = '"$HOME/Library/Application Support/MacNativeGames/Ori"'
    script = '\n'.join([
        '#!/bin/zsh',
        'cd "${0:A:h}/../Resources/game" || exit 1',
        # packaging starts it once (bundle.install_app): macOS reads a new app when a program in it starts, which zsh is not
        'if [ "$1" = --check ]; then [ -x build/ori-native ] && exec build/spirv-cross/spirv-cross --help > /dev/null 2>&1; exit 1; fi',
        f'mkdir -p "$HOME/Library/Logs/MacNativeGames" {data}/profile {data}/shader-cache',
        f'[ -f {log} ] && mv -f {log} {log.replace(".log", ".previous.log")}',
        f'export TOTK_SLOT_OWNER=user TOTK_PROFILE_DIR={data}/profile TOTK_SHADER_CACHE={data}/shader-cache TOTK_ROMFS_PATCHES=0',
        # nothing is written inside the app: its signature stays sealed, and it runs from a read-only place too
        # the RomFS proof too (runtime/romfs.c; Tears of the Kingdom's launcher sets it, shared/app/app_launcher.h): it was
        # written beside the image, inside the signed app
        f'export TOTK_GAME_SLOT_DIR={data}/game-slot TOTK_ROMFS_PROOF_DIR={data} TOTK_SHARED_FONTS="$PWD/extracted/firmware/shared-fonts"',
        'export TOTK_GPU_ALLOW_SUBMIT=1 TOTK_GPU_WIDEN=1 TOTK_GPU_BLOCKRT=1 TOTK_GPU_MIDCLEAR=1',
        # Unity renders 1920x1080 docked whatever the window; MetalFX scales it to the window (0 = bilinear)
        'export TOTK_MFX_UPSCALE="${TOTK_MFX_UPSCALE:-1}" TOTK_MFX_OUTPUT="${TOTK_MFX_OUTPUT:-1}"',
        f'exec build/ori-native rewritten/{V} boot > {log} 2>&1', ''])
    launcher = app / 'Contents/MacOS/game'
    launcher.write_text(script)
    launcher.chmod(0o755)
    say('4/4 app: signing the app')
    # the bundle ID as the designated requirement (build_app.sign_app): macOS keeps the player's "removable volume" answer
    # across builds, which an ad hoc signature's code hash does not (tests/test_app_signature_requirement.py)
    subprocess.run(['codesign', '--force', '--sign', '-', f'-r=designated => identifier "{BUNDLE_ID}"', app], check=True,
                   capture_output=True)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', type=Path, help='the card image (XCI, holding 1.0.1) or the base game')
    ap.add_argument('-k', '--keys', type=Path, help='prod.keys from your own Switch')
    ap.add_argument('--update', type=Path, help='the 1.0.1 update (NSP), when the game file does not hold it')
    fonts = ap.add_mutually_exclusive_group()
    fonts.add_argument('--firmware', type=Path, help='unpacked firmware NCA folder for the system fonts (an NSP, or a card without a system update)')
    fonts.add_argument('--shared-fonts', type=Path, help='a verified shared-fonts folder (manifest.json and six .bfttf), in place of --firmware')
    ap.add_argument('--out', type=Path, help='folder for the app (default: next to the game file)')
    ap.add_argument('--from-work', metavar='VERSION', help='make the app of this version again from this folder alone, without '
                    "the game files (MNG Launcher's express update); with --out")
    ap.add_argument('--record-repo', type=Path, help=argparse.SUPPRESS)     # games/ori/build.py: the checkout,
    ap.add_argument('--record-work', type=Path, help=argparse.SUPPRESS)     # the work folder and the build's Python
    ap.add_argument('--record-python', type=Path, help=argparse.SUPPRESS)   # recorded in Info.plist (update_record)
    a = ap.parse_args(argv)
    if a.from_work and (a.from_work != EXPECTED['version'] or not a.out or a.game or a.keys or a.update):
        ap.error(f'--from-work {EXPECTED["version"]} goes with --out and no game files')
    if not a.from_work and not (a.game and a.keys):
        ap.error('the following arguments are required: --game, -k/--keys')
    game, keys, update = (p and p.expanduser().resolve() for p in (a.game, a.keys, a.update))
    for path in (game, keys, update):
        if path and not path.is_file():
            raise BuildError(f'no such file: {path}')
    if game and not a.firmware and not a.shared_fonts and game.suffix.lower() != '.xci':
        raise BuildError('an NSP has no system fonts: give --firmware <unpacked firmware NCA folder> or --shared-fonts <a verified font folder>')
    py = venv()
    if Path(sys.prefix).resolve() != (ORI / '.venv').resolve():
        os.execv(py, [str(py), __file__, *argv])   # this script, with the packages
    t0 = time.time()
    source = card_update(game, update, keys) if game else None   # None with --from-work: what is in this folder
    logs = ORI / 'build/logs'

    exefs = ORI / f'extracted/{V}/exefs'
    if not (exefs / 'main').exists():
        need_game(source, 'code')
        say('1/4 code: extracting the 1.0.1 ExeFS')
        shutil.rmtree(exefs, ignore_errors=True)
        run([py, 'scripts/extract_exefs.py', source, '--update', '--keys', keys, '--output', exefs], logs / 'extract_exefs.log')
    for name, sha in EXPECTED['exefs'].items():
        if hashlib.sha256((exefs / name).read_bytes()).hexdigest() != sha:
            need_game(source, 'code')
            raise BuildError(f'{name} is not Ori 1.0.1 ({EXPECTED["version"]} is the version this port runs); '
                             f'delete extracted/{V} and give the 1.0.1 update')
    if stale_rewrite():
        say('1/4 code: the rewriter changed since the last rewrite; rewriting again')
        shutil.rmtree(ORI / f'rewritten/{V}', ignore_errors=True)
    (ORI / f'rewritten/{V}').mkdir(parents=True, exist_ok=True)
    for m in EXPECTED['exefs']:
        if not (ORI / f'rewritten/{V}/{m}.patched.bin').exists():
            say(f'1/4 code: rewriting {m} for Apple silicon' + (' (a few minutes)' if m == 'main' else ''))
            run([py, 'third_party/d2r/patch_nso.py', exefs / m, f'rewritten/{V}', m], logs / f'rewrite-{m}.log',
                dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0'))

    romfs = ORI / f'extracted/{V}/romfs'
    if not romfs_ready(a.record_repo):
        need_game(game, 'RomFS')
        say('2/4 data: merging the RomFS with the update and verifying it')
        shutil.rmtree(romfs, ignore_errors=True)
        run(['make', 'hactool'], logs / 'hactool.log')
        run([py, 'scripts/extract_update_romfs.py', game, source, '--keys', keys, '--hactool', 'tooling/hactool/hactool',
             '--output', romfs], logs / 'extract_romfs.log')
    fonts = ORI / 'extracted/firmware/shared-fonts'
    if a.shared_fonts:
        take_fonts(a.shared_fonts.expanduser().resolve())
    if not fonts_ready(fonts):
        need_game(game, 'system fonts')
        say('2/4 data: extracting the system shared fonts')
        shutil.rmtree(fonts, ignore_errors=True)
        try: run([py, 'scripts/extract_shared_fonts.py', '--keys', keys,
             *(['--firmware', a.firmware.expanduser().resolve()] if a.firmware else ['--xci', game]), '--output', fonts,
             '--inventory', ORI / 'build/firmware-inventory.json'],
            logs / 'shared_fonts.log')
        except BuildError as e:
            if a.firmware or 'missing from the card' not in str(e): raise
            raise BuildError('this card image carries no system update with the fonts: give --firmware <unpacked firmware NCA folder>')
    icon = ORI / 'build/AppIcon.icns'
    if source and not icon.exists():
        try:
            run([py, 'scripts/extract_app_icon.py', source, '--keys', keys, '--output', icon], logs / 'icon.log')
        except BuildError:
            say('   no icon in the control data: the app gets the default one')

    say('3/4 runtime: building the runtime')
    for stale in ('runtime_tables.h', 'romfs_config.h', 'shared_fonts_config.h'):   # remade from this build's files
        (ORI / 'build' / stale).unlink(missing_ok=True)
    run(['make', '-j8', 'runtime'], logs / 'runtime.log')

    app = (a.out.expanduser().resolve() if a.out else game.parent) / f'{APP_NAME}.app'
    say(f'4/4 app: assembling {app}')
    make_app(app, icon, EXPECTED['version'], (a.record_repo, a.record_work, a.record_python))
    say(f'done in {(time.time() - t0) / 60:.0f} min: {app}')


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except (BuildError, subprocess.CalledProcessError) as e:
        print(f'\nERROR: {e}', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)
