#!/usr/bin/env python3
"""MNG Launcher's build of ARK: Survival Evolved (games/ark): the launcher's arguments in,
extraction + ARM64 rewrite + native runtime build + self-contained .app packaging in the work folder.

    python3 games/ark/build.py <ark-2.0.15.xci|base.nsp> -k <your keys file> [--update <2.0.15.nsp>]
                               [--dlc <dlc.nsp> ...] [--firmware <NCA folder> | --shared-fonts <fonts folder>]
                               [--work <folder>] [-o <app>]

Everything is written in the work folder and the output .app; this repository folder is only read.
Saves, shader cache, and logs live under ~/Library/Application Support/MacNativeGames/ARK.

A step is skipped when the work folder holds its verified result: the code and its rewrite have the SHA-256 of
assets/expected-v2.0.15.json, the RomFS is as long as its index says (the packing compares the image's SHA-256), the DLC
packs are those of these very files.

update_runtime.py updates the installed app without the game files (blocker, update): the same steps from the work folder
the app records. A step whose verified result is not there stops before it clears anything (adapter.need_game).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'ARK Survival Evolved'
BUNDLE_ID = 'org.macnativegames.ark'
TREE = 'ark'
VERSION = '2.0.15'
GAME_DIR = 'v1114112'
STEPS = 6
DEPS = ('opus', 'libvpx')
PINS = json.loads((GAME / 'assets/expected-v2.0.15.json').read_text())   # the SHA-256 of 2.0.15's code and of its rewrite
MODULES = ('sdk', 'subsdk0', 'main')

if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter  # noqa: E402


def _ensure_work_tree(work: Path):
    """Sync games/ark sources into work/src (skipping build/extracted/rewritten/user-data) and resolve outside links."""
    src = work / 'src'
    src.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            'rsync', '-a', '--delete',
            '--exclude', '.venv', '--exclude', 'build', '--exclude', 'extracted',
            '--exclude', 'rewritten', '--exclude', 'analysis', '--exclude', 'user-data',
            '--exclude', 'tooling', '--exclude', 'ghidra-projects', '--exclude', 'zeldaVR',
            '--exclude', '__pycache__', '--exclude', '.DS_Store',
            f'{GAME}/', f'{src}/',
        ],
        check=True,
    )
    vr_src = (GAME / 'zeldaVR').resolve()
    if vr_src.is_dir():
        vr_dst = src / 'zeldaVR'
        if vr_dst.is_symlink():
            vr_dst.unlink()
        subprocess.run(['rsync', '-aL', '--delete', '--exclude', '__pycache__', '--exclude', '.DS_Store',
                        f'{vr_src}/', f'{vr_dst}/'], check=True)
    adapter.resolve_outside_links(
        GAME, src, skip=('.venv', 'build', 'extracted', 'rewritten', 'analysis', 'user-data',
                         'tooling', 'ghidra-projects', 'zeldaVR'))
    return src


def _deps_env() -> dict[str, str]:
    env = dict(os.environ)
    for dep, var in zip(DEPS, ('OPUS_PREFIX', 'VPX_PREFIX')):
        if not env.get(var):
            prefix = subprocess.check_output([sys.executable, str(REPO / 'tools/deps'), 'prefix', dep], text=True).strip()
            env[var] = prefix
    return env


# --- what the work folder holds -------------------------------------------------------------------------------------

def sha256(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def not_pinned(folder, pins):
    """The files the pins name that are not in the folder, or are others."""
    return [name for name, want in pins.items() if not (folder / name).is_file() or sha256(folder / name) != want]


def romfs_ready(folder):
    """Whether the merged RomFS of an extraction that passed is there, as long as its index says."""
    try:
        index = json.loads((folder / 'index.json').read_text())
        return index['status'] == 'pass' and (folder / 'romfs.bin').stat().st_size == index['romfs_size']
    except (OSError, ValueError, KeyError, TypeError):
        return False


def extracted(work):
    return work / 'extracted' / GAME_DIR


# --- the steps ------------------------------------------------------------------------------------------------------
# Their game files are None (or none) in an update.

def step_code(py, work, src, source, keys):
    """2.0.15's ExeFS, from the update or a combined card image."""
    folder = extracted(work) / 'exefs'
    if not not_pinned(folder, PINS['exefs_sha256']):
        return
    adapter.need_game(source, f'{VERSION} code')
    shutil.rmtree(folder, ignore_errors=True)   # another file's, or half of an extraction: the script wants a new folder
    adapter.run_logged([py, src / 'scripts/extract_exefs.py', source, '--update', '--keys', keys, '--output', folder],
                       work, 'extract-exefs', cwd=src)
    other = not_pinned(folder, PINS['exefs_sha256'])
    if other:
        raise ValueError(f'{source.name}: its {", ".join(other)} is not that of {APP_NAME} {VERSION}')


def step_data(py, work, src, game, update, keys):
    """The RomFS of the base game and the update, merged."""
    folder = extracted(work) / 'romfs'
    if romfs_ready(folder):
        return
    adapter.need_game(game, f'{VERSION} RomFS')
    shutil.rmtree(folder, ignore_errors=True)
    adapter.run_logged([py, src / 'scripts/merge_ark_romfs.py', game, *([update] if update else []),
                        '--keys', keys, '--output', folder], work, 'extract-romfs', cwd=src)


def step_addons(py, work, src, sources, keys):
    """The DLC packs in the game file and the DLC files. The record beside them says which files they are of, written when
    all are done: until 2026-12-23 any pack in the folder counted as all of them, so a DLC given to a later build, or those
    an extraction that was stopped had not come to, never reached the app. An update keeps the packs there are."""
    folder, wanted = extracted(work) / 'aoc', [adapter.stamp(path) for path in sources]
    record = folder / '.sources.json'
    try:
        done = json.loads(record.read_text()) == wanted
    except (OSError, ValueError):
        done = False
    if not sources or done:
        return
    shutil.rmtree(folder, ignore_errors=True)
    adapter.run_logged([py, src / 'scripts/extract_ark_aoc.py', *sources, '--keys', keys, '--output', folder],
                       work, 'extract-aoc', cwd=src)
    folder.mkdir(parents=True, exist_ok=True)
    record.write_text(json.dumps(wanted) + '\n')


def together(jobs, work, src):
    """Run these (command, log's name, environment) at the same time."""
    if jobs:
        with ThreadPoolExecutor(max_workers=len(jobs)) as pool:
            for job in [pool.submit(adapter.run_logged, cmd, work, name, env=env, cwd=src) for cmd, name, env in jobs]:
                job.result()


def step_rewrite(py, work, src):
    """The three modules as the pins have them; each that is not is rewritten (a new rewriter comes with new pins)."""
    folder = work / 'rewritten' / GAME_DIR
    folder.mkdir(parents=True, exist_ok=True)
    todo = not_pinned(folder, PINS['rewritten_sha256'])
    together([([py, src / 'third_party/d2r/patch_nso.py', extracted(work) / 'exefs' / name, folder, name], f'rewrite-{name}',
               {'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}) for name in MODULES if f'{name}.patched.bin' in todo], work, src)
    other = not_pinned(folder, PINS['rewritten_sha256'])
    if other:
        raise ValueError(f'the rewriter made another {", ".join(other)} than assets/expected-v{VERSION}.json has')


def step_runtime(py, work, src):
    """The tables of the code and the RomFS (each time: seconds, and new code may write them another way), and the program."""
    for name in ('extracted', 'rewritten', 'build'):
        (work / name).mkdir(parents=True, exist_ok=True)
        link = src / name
        if link.is_symlink() or link.is_file():
            link.unlink()
        elif link.exists():
            shutil.rmtree(link)
        link.symlink_to(work / name)
    together([([py, src / f'scripts/{script}.py', '--version', GAME_DIR], name, None) for script, name in (
        ('prepare_runtime', 'prepare-runtime'), ('prepare_romfs_backend', 'prepare-romfs'))], work, src)
    adapter.run_logged(['make', '-C', src, f'-j{os.cpu_count() or 8}', 'build/ark-native'], work, 'build-runtime',
                       env=_deps_env(), cwd=src)


def _dir_stamp(root_dir: Path) -> str:
    h = hashlib.sha256()

    def walk(p: str, prefix: bytes):
        with os.scandir(p) as it:
            entries = sorted((e for e in it if not e.name.startswith('.')), key=lambda e: e.name)
        for e in entries:
            rel_b = prefix + os.fsencode(e.name)
            if e.is_dir(follow_symlinks=True):
                walk(e.path, rel_b + b'/')
            elif e.is_file(follow_symlinks=True):
                st = e.stat(follow_symlinks=True)
                h.update(rel_b + b'\0')
                h.update(f'{st.st_size}:{st.st_mtime_ns}\n'.encode())

    walk(str(root_dir.resolve()), b'')
    return h.hexdigest()


def sync_shader_caches(work):
    """Reuse prepared shader caches cleanly; fast-stamp avoids 100k-file rsync churn & preserves Helper bundle cache hits."""
    for rel in ('build/shader-libs', 'build/shader-seed', 'build/pso_manifest.tsv', 'build/pso_title.tsv'):
        src_item = GAME / rel
        dst_item = work / rel
        if rel == 'build/shader-seed' and not src_item.is_dir():
            prepared = GAME / 'build/ark-seed-meta'
            if (prepared / 'seed-manifest.json').is_file() and (prepared / 'shader-keys.json').is_file():
                src_item = prepared
        if src_item.resolve() == dst_item.resolve():
            continue
        if not src_item.exists():
            adapter.say(f'runtime: no {rel} to sync from the build tree')
            continue
        dst_item.parent.mkdir(parents=True, exist_ok=True)
        if src_item.is_dir():
            stamp_file = dst_item.parent / f'.{dst_item.name}.sync.sha256'
            want_stamp = _dir_stamp(src_item)
            if dst_item.is_dir() and stamp_file.is_file() and stamp_file.read_text().strip() == want_stamp:
                continue
            if not dst_item.exists():
                if subprocess.run(['/bin/cp', '-cRLp', str(src_item), str(dst_item)]).returncode == 0:
                    stamp_file.write_text(want_stamp + '\n')
                    continue
                shutil.rmtree(dst_item, ignore_errors=True)
            dst_item.mkdir(exist_ok=True)
            subprocess.run(['rsync', '-aL', '--delete', f'{src_item}/', f'{dst_item}/'], check=True)
            stamp_file.write_text(want_stamp + '\n')
        elif not dst_item.is_file() or src_item.read_bytes() != dst_item.read_bytes():
            if dst_item.is_symlink() or dst_item.exists():
                dst_item.unlink()
            if subprocess.run(['/bin/cp', '-c', str(src_item), str(dst_item)]).returncode != 0:
                shutil.copy2(src_item, dst_item)


def step_icon(py, work, src, game, keys, installed):
    """What the packing is told of the icon: nothing when the work folder has the game's own, taken out of the game file
    once; an update without it says the installed app's."""
    icon = work / 'build/AppIcon.icns'
    if game and not icon.is_file():
        subprocess.run([str(py), str(src / 'scripts/extract_app_icon.py'), str(game), '--keys', str(keys),
                        '--title', '0100d4a00b284000', '--output', str(icon)], cwd=src, check=False)
    return ['--icon', installed] if installed and installed.is_file() and not icon.is_file() else []


def make_app(work, output, *, game=None, update=None, dlc=(), keys=None, fonts=None, external_romfs=False, icon=None):
    """The six steps. Without the game files (an update, which names the installed app's icon) one whose verified result is
    not in the work folder stops."""
    adapter.stage(1, STEPS, 'code: syncing build tree and extracting ExeFS')
    src = _ensure_work_tree(work)
    py = adapter.python_for(work, requirements=GAME / 'requirements.txt')
    step_code(py, work, src, update or game, keys)

    adapter.stage(2, STEPS, 'data: verifying RomFS and extracting DLC packs')
    step_data(py, work, src, game, update, keys)
    step_addons(py, work, src, [game, *dlc] if game else [], keys)
    if fonts and not (work / 'extracted/firmware/shared-fonts').is_dir():
        shutil.copytree(fonts, work / 'extracted/firmware/shared-fonts')

    adapter.stage(3, STEPS, 'rewrite: rewriting ARM64 main, sdk, and subsdk0')
    step_rewrite(py, work, src)

    adapter.stage(4, STEPS, 'runtime: preparing runtime tables and compiling ark-native')
    step_runtime(py, work, src)
    sync_shader_caches(work)

    adapter.stage(5, STEPS, 'icon: extracting app icon from Control NCA')
    shown = step_icon(py, work, src, game, keys, icon)

    adapter.stage(6, STEPS, f'app: packaging {output.name}')
    adapter.run_logged([py, GAME / 'scripts/package_app.py', '--work', work, '-o', output, '--build-python', py, *shown,
                        *(['--external-romfs'] if external_romfs else [])], work, 'package-app', cwd=src)
    adapter.say(f'Built: {output}')


# --- the express update (update_runtime.py) -------------------------------------------------------------------------

def carried(app, work):
    """What the installed app has beside the game itself, as adapter.first_missing asks for it: its DLC packs and system
    fonts must be in the work folder too, an update takes none away."""
    root = app / 'Contents/Resources/totk/extracted'
    packs = sorted((root / GAME_DIR / 'aoc').glob('*.img'), key=lambda pack: pack.name)
    fonts = Path('firmware/shared-fonts/manifest.json')
    return [*((extracted(work) / 'aoc' / pack.name, f'DLC pack {pack.stem}') for pack in packs),
            *([(work / 'extracted' / fonts, 'system fonts')] if (root / fonts).is_file() else [])]


def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    app, work = Path(app), Path(work)
    return adapter.app_blocker(app, APP_NAME, BUNDLE_ID, [
        *adapter.extracted_files(work, GAME_DIR, VERSION, PINS['exefs_sha256'], fonts=False, manifest=False),
        *carried(app, work)])


def update(app, work):
    """The installed app made again without the game files: the build's own steps from its work folder, its RomFS in the app
    or outside it as it is now."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    make_app(work, app, external_romfs=bool(adapter.app_info(app).get('MNGGameDataFolder')),
             icon=app / 'Contents/Resources/AppIcon.icns')


# --- MNG Launcher's arguments ---------------------------------------------------------------------------------------

def build(argv):
    parser = adapter.parser(__doc__)
    parser.add_argument('game', type=Path, help='Base XCI/NSP (or combined 2.0.15 XCI)')
    parser.add_argument('-k', '--keys', type=Path, required=True, help='Path to your own keys file')
    parser.add_argument('--update', type=Path, help='Optional 2.0.15 update NSP')
    parser.add_argument('--dlc', type=Path, action='append', default=[], help='Optional DLC NSP/XCI files')
    parser.add_argument('--firmware', help='Optional Switch firmware folder')
    parser.add_argument('--shared-fonts', type=Path, help='Optional shared-fonts folder')
    parser.add_argument('--work', type=Path, default=Path.home() / 'Library/Caches/MacNativeGames-work' / TREE, help='Work folder')
    parser.add_argument('-o', '--output', type=Path, default=Path.home() / 'Applications' / f'{APP_NAME}.app', help='Output .app path')
    parser.add_argument('--external-romfs', action='store_true', help='Reference romfs.bin externally via MNGGameDataFolder')
    args = parser.parse_args(argv)
    game, keys, update_file = adapter.inputs(args)
    dlc, fonts = [adapter.given(path) for path in args.dlc], adapter.given(args.shared_fonts)
    for path in dlc:
        if not path.is_file():
            raise ValueError(f'no such file: {path}')
    if fonts and not fonts.is_dir():
        raise ValueError(f'no such folder: {fonts}')
    work, output = adapter.given(args.work), adapter.given(args.output)
    work.mkdir(parents=True, exist_ok=True)
    make_app(work, output, game=game, update=update_file, dlc=dlc, keys=keys, fonts=fonts, external_romfs=args.external_romfs)


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    sys.exit(main())
