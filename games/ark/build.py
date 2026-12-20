#!/usr/bin/env python3
"""MNG Launcher's build of ARK: Survival Evolved (games/ark): the launcher's arguments in,
extraction + ARM64 rewrite + native runtime build + self-contained .app packaging in the work folder.

    python3 games/ark/build.py <ark-2.0.15.xci|base.nsp> -k <your keys file> [--update <2.0.15.nsp>]
                               [--dlc <dlc.nsp> ...] [--firmware <NCA folder> | --shared-fonts <fonts folder>]
                               [--work <folder>] [-o <app>]

Everything is written in the work folder and the output .app; this repository folder is only read.
Saves, shader cache, and logs live under ~/Library/Application Support/MacNativeGames/ARK.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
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
    for dep, var in (('opus', 'OPUS_PREFIX'), ('libvpx', 'VPX_PREFIX')):
        if not env.get(var):
            prefix = subprocess.check_output([sys.executable, str(REPO / 'tools/deps'), 'prefix', dep], text=True).strip()
            env[var] = prefix
    return env


def blocker(app: Path, work: Path | None) -> str | None:
    """Called by update_runtime.py to check whether an express update is possible."""
    return adapter.FULL_BUILD


def update(app: Path, work: Path):
    raise RuntimeError('ARK: Survival Evolved requires a full build through games/ark/build.py')


def build(args):
    work = Path(args.work).expanduser().resolve()
    work.mkdir(parents=True, exist_ok=True)
    output = Path(args.output).expanduser().resolve()
    game_file = Path(args.game).expanduser().resolve()
    keys_file = Path(args.keys).expanduser().resolve()
    if not game_file.is_file():
        raise ValueError(f'game file not found: {game_file}')
    if not keys_file.is_file():
        raise ValueError(f'keys file not found: {keys_file}')

    adapter.stage(1, STEPS, 'code: syncing build tree and extracting ExeFS')
    src = _ensure_work_tree(work)
    py = adapter.python_for(work, requirements=GAME / 'requirements.txt')
    exefs_dir = work / 'extracted' / GAME_DIR / 'exefs'
    if not (exefs_dir / 'main').is_file():
        exefs_src = Path(args.update).expanduser().resolve() if args.update else game_file
        adapter.run_logged(
            [py, str(src / 'scripts/extract_exefs.py'), str(exefs_src), '--update', '--keys', str(keys_file), '--output', str(exefs_dir)],
            work, 'extract-exefs', cwd=src,
        )

    adapter.stage(2, STEPS, 'data: verifying RomFS and extracting DLC packs')
    romfs_dir = work / 'extracted' / GAME_DIR / 'romfs'
    if not (romfs_dir / 'romfs.bin').is_file():
        merge_cmd = [py, str(src / 'scripts/merge_ark_romfs.py'), str(game_file)]
        if args.update:
            merge_cmd.append(str(Path(args.update).expanduser().resolve()))
        merge_cmd.extend(['--keys', str(keys_file), '--output', str(romfs_dir)])
        adapter.run_logged(merge_cmd, work, 'extract-romfs', cwd=src)

    aoc_dir = work / 'extracted' / GAME_DIR / 'aoc'
    dlc_inputs = [game_file] + [Path(d).expanduser().resolve() for d in (args.dlc or [])]
    if not list(aoc_dir.glob('*.img')):
        adapter.run_logged(
            [py, str(src / 'scripts/extract_ark_aoc.py'), *[str(p) for p in dlc_inputs],
             '--keys', str(keys_file), '--output', str(aoc_dir)],
            work, 'extract-aoc', cwd=src,
        )

    if args.shared_fonts:
        dst_fonts = work / 'extracted/firmware/shared-fonts'
        if not dst_fonts.is_dir():
            shutil.copytree(Path(args.shared_fonts).expanduser().resolve(), dst_fonts)

    adapter.stage(3, STEPS, 'rewrite: rewriting ARM64 main, sdk, and subsdk0')
    rewritten_dir = work / 'rewritten' / GAME_DIR
    rewritten_dir.mkdir(parents=True, exist_ok=True)
    rw_env = {'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}
    todo_rw = [mod for mod in ('sdk', 'subsdk0', 'main') if not (rewritten_dir / f'{mod}.patched.bin').is_file()]
    if todo_rw:
        with ThreadPoolExecutor(max_workers=len(todo_rw)) as pool:
            futs = [
                pool.submit(
                    adapter.run_logged,
                    [py, str(src / 'third_party/d2r/patch_nso.py'), str(exefs_dir / mod), str(rewritten_dir), mod],
                    work, f'rewrite-{mod}', env=rw_env, cwd=src,
                )
                for mod in todo_rw
            ]
            for fut in futs:
                fut.result()

    adapter.stage(4, STEPS, 'runtime: preparing runtime tables and compiling ark-native')
    for link_name in ('extracted', 'rewritten', 'build'):
        (work / link_name).mkdir(parents=True, exist_ok=True)
        link_path = src / link_name
        if link_path.is_symlink() or link_path.exists():
            if link_path.is_symlink() or link_path.is_file():
                link_path.unlink()
            else:
                shutil.rmtree(link_path)
        link_path.symlink_to(work / link_name)

    prep_jobs = []
    if not (work / 'build/game-data' / GAME_DIR / 'runtime-tables.bin').is_file():
        prep_jobs.append(([py, str(src / 'scripts/prepare_runtime.py'), '--version', GAME_DIR], 'prepare-runtime'))
    if not (work / 'build/game-data' / GAME_DIR / 'romfs-config.txt').is_file():
        prep_jobs.append(([py, str(src / 'scripts/prepare_romfs_backend.py'), '--version', GAME_DIR], 'prepare-romfs'))
    if prep_jobs:
        with ThreadPoolExecutor(max_workers=len(prep_jobs)) as pool:
            for fut in [pool.submit(adapter.run_logged, cmd, work, label, cwd=src) for cmd, label in prep_jobs]:
                fut.result()

    env = _deps_env()
    jobs = str(os.cpu_count() or 8)
    adapter.run_logged(['make', '-C', str(src), f'-j{jobs}', 'build/ark-native'], work, 'build-runtime', env=env, cwd=src)

    # Reuse prepared shader caches cleanly; fast-stamp avoids 100k-file rsync churn & preserves Helper bundle cache hits.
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

    adapter.stage(5, STEPS, 'icon: extracting app icon from Control NCA')
    icon_out = work / 'build/AppIcon.icns'
    if not icon_out.is_file() and (src / 'scripts/extract_app_icon.py').is_file():
        subprocess.run(
            [py, str(src / 'scripts/extract_app_icon.py'), str(game_file), '--keys', str(keys_file),
             '--title', '0100d4a00b284000', '--output', str(icon_out)],
            cwd=src, check=False,
        )

    adapter.stage(6, STEPS, f'app: packaging {output.name}')
    pkg_cmd = [
        py, str(GAME / 'scripts/package_app.py'),
        '--work', str(work), '-o', str(output),
        '--build-python', py,
    ]
    if args.external_romfs:
        pkg_cmd.append('--external-romfs')
    adapter.run_logged(pkg_cmd, work, 'package-app', cwd=src)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', help='Base XCI/NSP (or combined 2.0.15 XCI)')
    parser.add_argument('-k', '--keys', required=True, help='Path to your own keys file')
    parser.add_argument('--update', default=None, help='Optional 2.0.15 update NSP')
    parser.add_argument('--dlc', action='append', default=[], help='Optional DLC NSP/XCI files')
    parser.add_argument('--firmware', default=None, help='Optional Switch firmware folder')
    parser.add_argument('--shared-fonts', default=None, help='Optional shared-fonts folder')
    parser.add_argument('--work', default=str(Path.home() / 'Library/Caches/MacNativeGames-work' / TREE), help='Work folder')
    parser.add_argument('-o', '--output', default=str(Path.home() / 'Applications' / f'{APP_NAME}.app'), help='Output .app path')
    parser.add_argument('--external-romfs', action='store_true', help='Reference romfs.bin externally via MNGGameDataFolder')
    args = parser.parse_args()
    try:
        build(args)
    except Exception as exc:
        adapter.say(f'ERROR: {exc}')
        sys.exit(1)


if __name__ == '__main__':
    main()
