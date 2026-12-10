#!/usr/bin/env python3
"""Prepare and build Mario Kart 8 Deluxe 4.0.1 on the Zelda-line runtime in a work folder, from your own game files.

    python3 scripts/build_mk8dx.py --work WORK --base "<base v0>.nsp" --update "<4.0.1 update>.nsp" --keys prod.keys \\
        --firmware <firmware NCA folder> [--dlc <add-on NSPs or folders of them> ...] [--shared-fonts <folder>]
    python3 scripts/build_mk8dx.py --work WORK --runtime-only     (an update of the runtime: steps 1, 5 and 6, checks only)

The game files are your own: the base game (0100152000022000 v0, an NSP or a card image), its 4.0.1 update NSP
(0100152000022800 v1507328), the Booster Course Pass add-on when you have it (0100152000023001), and your Switch's
firmware folder (its NCA files): the game cannot start without the console's Mii parts (runtime/mii_model.c), which come
from it with the system fonts. Steps, each skipped when its output is already there and checks out; each prints
'[HH:MM:SS] N. <name>: …' (MNG Launcher's stage lines through games/mk8dx/build.py, tools/port_app/adapter.relay) and a
failure ends with 'ERROR: …':
 1. code      the 4.0.1 ExeFS from the update (games/pla/scripts/extract_exefs.py --update), checked against
              assets/expected-4.0.1.json
 2. data      the merged RomFS (scripts/merge_nsp_romfs.py: the update's BKTR patch over the base NSP's RomFS, every block
              checked against the update's six IVFC levels; 12.1 GB), checked against the pinned size, SHA-256 and file
              count; made again only when it does not check out or the files it was made from differ in size
 3. addons    the add-on content given (scripts/extract_dlc.py: extracted/aoc/<index>, pinned in assets/expected-dlc.json);
              none given keeps what the work folder has
 4. firmware  the Mii parts (scripts/extract_mii_model.py) and the six system fonts (games/pla/scripts/
              extract_shared_fonts.py) from the firmware folder; a --shared-fonts folder of an earlier build serves the fonts
 5. rewrite   the ARM64 rewrite of main, sdk and subsdk0 (third_party/d2r/patch_nso.py, native ruleset), each checked
              against rewritten_sha256
 6. runtime   loader tables (scripts/prepare_runtime.py), the shader tools (the release's prebuilt spirv-cross, else
              SPIRV-Cross at its pinned commit, which MNG Launcher's offline store serves) and the runtime (make)
 7. shaders   the whole-game shader seed (scripts/prepare_mk8dx_shader_seed.py: every shader of the game translated before
              play; about 20 minutes, made again only when the translation chain changed), then its Metal libraries,
              compiled ahead with Xcode's Metal compiler (games/odyssey/scripts/precompile_cached_shaders.py); without that
              compiler the game compiles a library when it is first shown
 8. icon      the icon of the game's control data (games/pla/scripts/extract_app_icon.py: build/AppIcon.icns)
The app is scripts/package_app.py (games/mk8dx/build.py runs it as step 9). Everything written stays in the work folder,
which holds game data from your own files: never share or commit it."""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
ROOT = HERE.parents[1]
if str(ROOT) not in sys.path:   # the repository root, after this folder's own modules
    sys.path.append(str(ROOT))
from tools.port_app.make_path import make_path  # noqa: E402  every port's make WORK= (issue #2284)
EXPECTED = json.loads((HERE / 'assets/expected-4.0.1.json').read_text())
MODULES = ('main', 'sdk', 'subsdk0')
PLA_SCRIPTS = ROOT / 'games/pla/scripts'          # tools/builder_jobs/repo.py GAME_FOLDERS['mk8dx']
ODYSSEY_SCRIPTS = ROOT / 'games/odyssey/scripts'  # the seed tool runs Odyssey's (scripts/prepare_mk8dx_shader_seed.py)
# The Makefile's SPIRV_CROSS_COMMIT; the same address and commit as build_app.SPIRV_CROSS, which MNG Launcher's offline
# store carries (tools/deps/offline_pack.git_pins: git's url.<store>.insteadOf serves the clone)
SPIRV_CROSS = ('https://github.com/KhronosGroup/SPIRV-Cross.git', 'aa217aeb6c9f0ace7a0ab233b28807edf45eb165')
MII_FILES = ('NXTextureLowLinear.dat', 'NXTextureLowSRGB.dat', 'NXTextureMidLinear.dat', 'NXTextureMidSRGB.dat',
             'ShapeHigh.dat', 'ShapeMid.dat')   # runtime/mii_model.c mii_model_files
METAL_FLAGS = ('-fmetal-math-mode=safe',)     # games/odyssey/scripts/precompile_cached_shaders.py FLAGS
NEEDS_FIRMWARE = ('Mario Kart 8 Deluxe cannot start without the console\'s Mii parts (system data MiiModel, '
                  '0100000000000802), which come from your own Switch firmware: give its folder of NCA files with '
                  '--firmware (MNG Launcher: drop the firmware folder with the game files)')


class Stop(Exception):
    """A step that cannot go on: its message is the ERROR line."""


def say(message):
    print(time.strftime('[%H:%M:%S] ') + message, flush=True)


def run(cmd, what, env=None, cwd=HERE):
    print('   $ ' + ' '.join(str(c) for c in cmd), flush=True)
    done = subprocess.run([str(c) for c in cmd], cwd=cwd, env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1', **(env or {})})
    if done.returncode:
        raise Stop(f'{what} failed (exit {done.returncode}; its output is above)')


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
    return h.hexdigest()


def runtime_chain():
    """The translation chain this runtime reads (third_party/d2r_gfx/gfx/nvn/dmsh_chain.h): the seed must be made for it."""
    text = (HERE / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"', text).group(1)


# --- the checks every step and the update share -------------------------------------------------------------------------

def exefs_problem(exefs):
    """'' when every module and the NPDM are 4.0.1's (the pins), else what is wrong."""
    for name in (*MODULES, 'main.npdm'):
        path = exefs / name
        if not path.is_file():
            return f'{path} is missing'
        if sha(path) != EXPECTED['exefs_sha256'][name]:
            return f'{name} is not the 4.0.1 module (assets/expected-4.0.1.json): another version of the game?'
    return ''


def romfs_problem(romfs):
    """'' when the merged RomFS is the pinned 4.0.1 one (its index's size, SHA-256 and file count; the image's size)."""
    pin = EXPECTED['romfs']
    try:
        index = json.loads((romfs / 'index.json').read_text())
        if index.get('status') != 'pass':
            return f'{romfs / "index.json"} did not pass'
        if (index['romfs_size'], index['romfs_sha256'], len(index['files'])) != (pin['size'], pin['sha256'], pin['files']):
            return 'the merged RomFS is not the 4.0.1 one (assets/expected-4.0.1.json romfs): another version of the game?'
        if (romfs / 'romfs.bin').stat().st_size != pin['size']:
            return f'{romfs / "romfs.bin"} is not the size its index names'
    except (OSError, ValueError, KeyError, TypeError) as error:
        return f'no merged RomFS in {romfs} ({error.__class__.__name__})'
    return ''


def romfs_made_from(romfs, base, update):
    """The merged RomFS checks out and was made from files of these sizes (a moved file keeps its size)."""
    if romfs_problem(romfs):
        return False
    index = json.loads((romfs / 'index.json').read_text())
    return index['base']['source_size'] == base.stat().st_size and index['update']['source_size'] == update.stat().st_size


def rewritten_wrong(rewritten):
    return [m for m in MODULES if not ((rewritten / f'{m}.patched.bin').is_file()
                                       and sha(rewritten / f'{m}.patched.bin') == EXPECTED['rewritten_sha256'][f'{m}.patched.bin'])]


def mii_ready(folder):
    """The Mii parts extract_mii_model.py wrote: its manifest passed, every file the game reads there with its SHA-256."""
    try:
        manifest = json.loads((folder / 'manifest.json').read_text())
        rows = {f['name']: f for f in manifest['files']}
        return manifest.get('status') == 'pass' and all(
            name in rows and (folder / name).is_file() and (folder / name).stat().st_size == rows[name]['size']
            and sha(folder / name) == rows[name]['sha256'] for name in MII_FILES)
    except (OSError, ValueError, KeyError, TypeError):
        return False


def fonts_ready(folder):
    """The six system fonts extract_shared_fonts.py wrote (manifest passed, in type order, each file there)."""
    try:
        manifest = json.loads((folder / 'manifest.json').read_text())
        return manifest.get('status') == 'pass' and [f['type'] for f in manifest['fonts']] == list(range(6)) and all(
            (folder / f'{f["type"]}-{f["name"]}.bfttf').is_file() for f in manifest['fonts'])
    except (OSError, ValueError, KeyError, TypeError):
        return False


def seed_ready(seed):
    """A finished seed for this runtime's chain: seed-manifest.json with the chain and its file list, every file there."""
    try:
        manifest = json.loads((seed / 'seed-manifest.json').read_text())
        return (manifest.get('chain') == runtime_chain() and manifest.get('files')
                and all((seed / name).is_file() for name in manifest['files']))
    except (OSError, ValueError, TypeError, AttributeError):
        return False


def seed_list_current(seed):
    """Whether the seed was made with the game's shader list as it is now: its manifest's shader_list_sha256, part of the
    seed tool's identity (prepare_shader_seed.py reusable_seed, as Tears of the Kingdom's). A list the shader inbox grew
    names bind states the seed has not translated; the seed is prepared again, translating only those (the tool's
    translation cache beside it, build/shader-seed.translations), and the app's warm-up lists then name them."""
    listed = HERE / 'assets/shader_list.tsv'
    try:
        made = json.loads((seed / 'seed-manifest.json').read_text()).get('shader_list_sha256')
    except (OSError, ValueError, AttributeError):
        return False
    return made == (sha(listed) if listed.is_file() else None)


# --- the steps --------------------------------------------------------------------------------------------------------

def step_code(args, py, local):
    exefs = local / 'exefs'
    if exefs.is_dir() and not exefs_problem(exefs):
        say('1. code: the 4.0.1 ExeFS is already extracted and verified')
        return exefs
    say(f'1. code: extracting the 4.0.1 ExeFS from {args.update.name}')
    shutil.rmtree(exefs, ignore_errors=True)   # a stopped extraction, or another version's
    run([py, '-B', PLA_SCRIPTS / 'extract_exefs.py', args.update, '--keys', args.keys, '--title', EXPECTED['title_id'],
         '--update-title', EXPECTED['update_title_id'], '--update', '--output', exefs], 'extracting the ExeFS',
        cwd=PLA_SCRIPTS)
    problem = exefs_problem(exefs)
    if problem:
        raise Stop(problem)
    say('1. code: verified (assets/expected-4.0.1.json)')
    return exefs


def step_data(args, py, local):
    romfs = local / 'romfs'
    if romfs_made_from(romfs, args.base, args.update):
        say('2. data: the merged RomFS is already there and verified')
        return
    say('2. data: merging the base and 4.0.1 RomFS and verifying all six IVFC levels (12.1 GB; several minutes)')
    shutil.rmtree(romfs, ignore_errors=True)   # merge_nsp_romfs.py writes a new image
    run([py, '-B', HERE / 'scripts/merge_nsp_romfs.py', args.base, args.update, '--keys', args.keys, '--output', romfs],
        'merging the RomFS')
    problem = romfs_problem(romfs)
    if problem:
        raise Stop(problem)
    say(f'2. data: verified ({EXPECTED["romfs"]["files"]} files, SHA-256 {EXPECTED["romfs"]["sha256"][:12]}…)')


def step_addons(args, py, work):
    aoc = work / 'extracted/aoc'
    have = sorted(p.name for p in aoc.iterdir() if p.is_dir() and p.name.isdigit()) if aoc.is_dir() else []
    if not args.dlc:
        say(f'3. addons: none given; {"the work folder keeps add-on " + ", ".join(have) if have else "the game runs without the Booster Course Pass"}')
        return
    say(f'3. addons: checking and extracting {len(args.dlc)} add-on file(s)')
    run([py, '-B', HERE / 'scripts/extract_dlc.py', *args.dlc, '--keys', args.keys, '--work', work], 'the add-on content')
    have = sorted(p.name for p in aoc.iterdir() if p.is_dir() and p.name.isdigit())
    say(f'3. addons: add-on {", ".join(have)} verified (assets/expected-dlc.json)')


def step_firmware(args, py, work):
    firmware = work / 'extracted/firmware'
    mii, fonts = firmware / 'mii-model', firmware / 'shared-fonts'
    if not mii_ready(mii):
        if not args.firmware:
            raise Stop(NEEDS_FIRMWARE)
        say('4. firmware: the Mii parts (system data MiiModel) from your firmware')
        shutil.rmtree(mii, ignore_errors=True)
        run([py, '-B', HERE / 'scripts/extract_mii_model.py', '--keys', args.keys, '--firmware', args.firmware,
             '--output', mii], 'extracting the Mii parts')
        if not mii_ready(mii):
            raise Stop(f'the Mii parts did not check out ({mii / "manifest.json"})')
    if not fonts_ready(fonts):
        shutil.rmtree(fonts, ignore_errors=True)
        if args.firmware:
            say('4. firmware: the six system fonts from your firmware')
            run([py, '-B', PLA_SCRIPTS / 'extract_shared_fonts.py', '--keys', args.keys, '--firmware', args.firmware,
                 '--output', fonts, '--inventory', work / 'analysis/firmware-inventory.json'], 'extracting the fonts',
                cwd=PLA_SCRIPTS)
        elif args.shared_fonts and fonts_ready(args.shared_fonts):
            say(f'4. firmware: the system fonts of an earlier build ({args.shared_fonts})')
            shutil.copytree(args.shared_fonts, fonts)
        else:
            raise Stop('the system fonts come from your own firmware: give its folder with --firmware')
        if not fonts_ready(fonts):
            raise Stop(f'the system fonts did not check out ({fonts / "manifest.json"})')
    say('4. firmware: the Mii parts and the six system fonts are verified')


def step_rewrite(args, py, exefs, rewritten):
    wrong = rewritten_wrong(rewritten)
    if not wrong:
        say('5. rewrite: the rewritten modules are already verified')
        return
    say(f'5. rewrite: rewriting {", ".join(wrong)} for Apple silicon')
    rewritten.mkdir(parents=True, exist_ok=True)
    for name in wrong:
        run([py, '-B', HERE / 'third_party/d2r/patch_nso.py', exefs / name, rewritten, name], f'rewriting {name}',
            env={'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}, cwd=HERE / 'third_party/d2r')
    wrong = rewritten_wrong(rewritten)
    if wrong:
        raise Stop(f'the rewritten {", ".join(wrong)} differs from the reference rewrite (assets/expected-4.0.1.json)')


def spirv_cross(work):
    """The release's prebuilt spirv-cross when this source carries one (tools/prebuilt.py: True), else its pinned sources."""
    import tools.prebuilt as prebuilt
    try:
        if prebuilt.keep_placed(ROOT, 'spirv-cross', work / 'build/spirv-cross/spirv-cross'):
            return True
        prebuilt.compiler_needed('SPIRV-Cross')
    except prebuilt.Missing as error:
        raise Stop(str(error)) from None
    url, commit = SPIRV_CROSS
    src = work / 'src/SPIRV-Cross'
    head = subprocess.run(['git', '-C', src, 'rev-parse', 'HEAD'], capture_output=True, text=True)
    if (src / '.git').is_dir() and head.stdout.strip() == commit:
        return False
    if not (src / '.git').is_dir():
        shutil.rmtree(src, ignore_errors=True)
        run(['git', 'clone', '--quiet', url, src], 'fetching SPIRV-Cross')
    run(['git', '-C', src, 'checkout', '--quiet', commit], 'checking out SPIRV-Cross')
    return False


def step_runtime(args, py, work):
    say('6. runtime: loader tables, the shader tools and the runtime')
    run([py, '-B', HERE / 'scripts/prepare_runtime.py', '--work', work], 'the loader tables')
    placed = spirv_cross(work)
    env = {'DEVELOPER_DIR': str(args.developer_dir)} if args.developer_dir else {}
    run(['make', f'-j{args.jobs}', 'runtime', f'WORK={make_path(work, "mk8dx")}', f'PY={py}',
         *(['PREBUILT_SPIRV_CROSS=1'] if placed else [])], 'make runtime', env=env)


def metal_compiler(env):
    """(compiler path, identity) of the Metal compiler the libraries are made with, or None when it is not installed."""
    found = subprocess.run(['xcrun', '--find', 'metal'], env=env, capture_output=True, text=True)
    if found.returncode:
        return None
    version = subprocess.run([found.stdout.strip(), '--version'], env=env, capture_output=True, text=True)
    if version.returncode or not version.stdout.splitlines():
        return None
    return found.stdout.strip(), ' '.join((version.stdout.splitlines()[0], *METAL_FLAGS))


def step_shaders(args, py, work):
    seed = work / 'build/shader-seed'
    if args.skip_seed:
        say('7. shaders: skipped (--skip-seed): the game translates each shader when it first draws it')
        return
    if seed_ready(seed) and seed_list_current(seed):
        say(f'7. shaders: the shader seed is already made (chain {runtime_chain()})')
    elif seed_ready(seed):
        say('7. shaders: the game\'s shader list changed since the seed was made: its new bind states are translated, '
            'the rest of the seed is reused')
        run([py, '-B', HERE / 'scripts/prepare_mk8dx_shader_seed.py', '--work', work], 'the shader seed')
        if not seed_ready(seed):
            raise Stop(f'the shader seed did not check out ({seed / "seed-manifest.json"})')
    else:
        say('7. shaders: translating every shader of the game ahead of play (about 20 minutes)')
        shutil.rmtree(seed, ignore_errors=True)   # a stopped run's, or another chain's
        run([py, '-B', HERE / 'scripts/prepare_mk8dx_shader_seed.py', '--work', work], 'the shader seed')
        if not seed_ready(seed):
            raise Stop(f'the shader seed did not check out ({seed / "seed-manifest.json"})')
    env = {**os.environ, 'DEVELOPER_DIR': str(args.developer_dir or os.environ.get('DEVELOPER_DIR')
                                              or '/Applications/Xcode.app/Contents/Developer')}
    compiler = metal_compiler(env)
    if compiler is None:
        say('7. shaders: no Metal compiler (install Xcode, then xcodebuild -downloadComponent MetalToolchain): the game '
            'compiles each shader library when a scene first shows it')
        return
    libs = work / 'build/shader-libs'
    stamp = libs / 'compiler.txt'
    if stamp.is_file() and stamp.read_text() != compiler[1]:
        say('7. shaders: another Metal compiler made the libraries there: compiling them again')
        shutil.rmtree(libs)
    say('7. shaders: compiling the seed\'s Metal libraries ahead of play')
    try:
        run([py, '-B', ODYSSEY_SCRIPTS / 'precompile_cached_shaders.py', '--cache', seed, '--jobs', min(max(args.jobs, 1), 8)],
            'compiling the Metal libraries', env={'ODYSSEY_WORK': str(work), 'DEVELOPER_DIR': env['DEVELOPER_DIR']},
            cwd=ODYSSEY_SCRIPTS)
    except Stop:
        say(f'7. shaders: some libraries were not compiled ({libs / "compile-failures.log"}); the game compiles those '
            'when first shown')
    say(f'7. shaders: {sum(1 for _ in libs.glob("*.metallib"))} Metal libraries ready')


def step_icon(args, py, work):
    icon = work / 'build/AppIcon.icns'
    if icon.is_file():
        say('8. icon: already there')
        return
    say('8. icon: the icon of the game\'s control data')
    run([py, '-B', PLA_SCRIPTS / 'extract_app_icon.py', args.base, '--keys', args.keys, '--title', EXPECTED['title_id'],
         '--output', icon], 'extracting the icon', cwd=PLA_SCRIPTS)


def runtime_only(args, py, work):
    """An update of the runtime (games/mk8dx/build.py update): what it is built from checked, the runtime made again,
    and the seed's new bind states translated when the shader list grew since the seed was made."""
    problem = exefs_problem(work / 'extracted/local/exefs')
    if problem:
        raise Stop(f'{problem}: a full build is required')
    say('1. code: the 4.0.1 ExeFS is verified')
    wrong = rewritten_wrong(work / 'rewritten/local')
    if wrong:
        raise Stop(f'the rewritten {", ".join(wrong)} is not the pinned rewrite: a full build is required')
    say('5. rewrite: the rewritten modules are verified')
    step_runtime(args, py, work)
    # A list the shader inbox grew: its new bind states translated now, as Tears of the Kingdom's express update does
    # (update_runtime.py list_adds_shaders; user 2026-11-17: "极速更新也要补新着色器"), the rest of the seed reused. After
    # the runtime, whose step builds the translator the seed tool runs. Without it (2026-12-09) the seed, made before the
    # list, lacked its two integer colour output variants and both of their warm-up pipelines failed to build.
    seed = work / 'build/shader-seed'
    if seed_ready(seed) and not seed_list_current(seed):
        step_shaders(args, py, work)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--base', type=Path, help='the base game (v0): NSP or card image')
    ap.add_argument('--update', type=Path, help='the 4.0.1 update NSP (v1507328)')
    ap.add_argument('--keys', type=Path)
    ap.add_argument('--dlc', type=Path, action='extend', nargs='+', default=[], help='add-on NSPs, or folders of them')
    ap.add_argument('--firmware', type=Path, help='your Switch firmware: its folder of NCA files')
    ap.add_argument('--shared-fonts', type=Path, help='the shared-fonts folder of an earlier build (the fonts only)')
    ap.add_argument('--developer-dir', type=Path, help='DEVELOPER_DIR for make (default: what xcode-select names)')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 8)
    ap.add_argument('--skip-seed', action='store_true', help='no shader seed (the game translates shaders as it meets them)')
    ap.add_argument('--runtime-only', action='store_true', help='the runtime again from a built work folder (no game files)')
    args = ap.parse_args(argv)
    try:
        work, py = args.work.resolve(), sys.executable
        if args.runtime_only:
            runtime_only(args, py, work)
            print(f'\nBuilt {work}/build/mk8dx-native.')
            return 0
        for name in ('base', 'update', 'keys'):
            path = getattr(args, name)
            if path is None:
                raise Stop(f'--{name} is required')
            if not path.is_file():
                raise Stop(f'not found: {path}')
            setattr(args, name, path.resolve())
        args.dlc = [p.resolve() for p in args.dlc]
        args.firmware = args.firmware.resolve() if args.firmware else None
        args.shared_fonts = args.shared_fonts.resolve() if args.shared_fonts else None
        local = work / 'extracted/local'
        exefs = step_code(args, py, local)
        step_data(args, py, local)
        step_addons(args, py, work)
        step_firmware(args, py, work)
        step_rewrite(args, py, exefs, work / 'rewritten/local')
        step_runtime(args, py, work)
        step_shaders(args, py, work)
        step_icon(args, py, work)
    except Stop as error:
        print(f'ERROR: {error}', file=sys.stderr, flush=True)
        return 1
    print(f'\nBuilt {work}/build/mk8dx-native. It runs with game data from your own files: do not share the work folder.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
