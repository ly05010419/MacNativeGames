#!/usr/bin/env python3
"""Package ARK: Survival Evolved (v2.0.15 / v1114112) as a self-contained macOS .app bundle.

Assembles <output>.partial beside the target, populates Contents/MacOS/ARK and
Contents/Resources/totk/ (matching app/launcher.m), ad-hoc signs with the bundle ID
designated requirement, runs `ARK --check`, and atomically replaces the target .app.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.port_app import bundle  # noqa: E402

APP_NAME = 'ARK Survival Evolved'
DISPLAY_NAME = 'ARK: Survival Evolved'
EXECUTABLE = 'ARK'
BUNDLE_ID = 'org.macnativegames.ark'
VERSION = '2.0.15'
GAME_DIR = 'v1114112'


def clone_dir_contents(src: Path, dst: Path):
    """Clone every regular file (dereferencing symlinks) from src into dst using APFS clones."""
    dst.mkdir(parents=True, exist_ok=True)
    for item in sorted(src.iterdir()):
        if item.name.startswith('.'):
            continue
        target = dst / item.name
        if item.is_dir():
            clone_dir_contents(item, target)
        elif item.is_file():
            bundle.clone_file(item.resolve(), target)


def package(
    work: Path,
    output: Path,
    *,
    external_romfs: bool = False,
    icon_source: Path | None = None,
    build_python: str | None = None,
    launcher_version: str | None = None,
):
    work = work.resolve()
    output = output.expanduser().resolve()
    binary = work / 'build/ark-native'
    rewritten = work / 'rewritten' / GAME_DIR
    game_data = work / 'build/game-data' / GAME_DIR
    romfs_dir = work / 'extracted' / GAME_DIR / 'romfs'
    aoc_dir = work / 'extracted' / GAME_DIR / 'aoc'
    fonts_dir = work / 'extracted/firmware/shared-fonts'
    xlate = work / 'prebuilt/macos-arm64/totk_xlate'
    if not xlate.is_file():
        xlate = GAME / 'prebuilt/macos-arm64/totk_xlate'

    for req, label in [
        (binary, 'build/ark-native'),
        (rewritten / 'main.patched.bin', f'rewritten/{GAME_DIR}/main.patched.bin'),
        (rewritten / 'sdk.patched.bin', f'rewritten/{GAME_DIR}/sdk.patched.bin'),
        (rewritten / 'subsdk0.patched.bin', f'rewritten/{GAME_DIR}/subsdk0.patched.bin'),
        (game_data / 'runtime-tables.bin', f'build/game-data/{GAME_DIR}/runtime-tables.bin'),
        (game_data / 'romfs-config.txt', f'build/game-data/{GAME_DIR}/romfs-config.txt'),
        (romfs_dir / 'romfs.bin', f'extracted/{GAME_DIR}/romfs/romfs.bin'),
        (xlate, 'prebuilt/macos-arm64/totk_xlate'),
    ]:
        if not req.is_file():
            raise FileNotFoundError(f'missing required build artifact: {label} ({req})')

    output.parent.mkdir(parents=True, exist_ok=True)
    partial = output.with_name(output.name + '.partial')
    if partial.exists():
        shutil.rmtree(partial)

    contents = partial / 'Contents'
    macos = contents / 'MacOS'
    resources = contents / 'Resources'
    root = resources / 'totk'
    macos.mkdir(parents=True, exist_ok=True)
    root.mkdir(parents=True, exist_ok=True)

    # 1. Main executable (app/launcher.m is compiled into ark-native).
    app_exec = macos / EXECUTABLE
    bundle.clone_file(binary, app_exec)
    app_exec.chmod(0o755)

    # 2. Rewritten NSO modules & game-data tables.
    clone_dir_contents(rewritten, root / 'rewritten' / GAME_DIR)
    clone_dir_contents(game_data, root / 'build/game-data' / GAME_DIR)

    # 3. Prebuilt shader translator.
    xlate_dst = root / 'build/shader-service/totk_xlate'
    bundle.clone_file(xlate, xlate_dst)
    xlate_dst.chmod(0o755)

    # 4. RomFS (embedded via APFS clone by default, or referenced externally via MNGGameDataFolder).
    romfs_dst = root / 'extracted' / GAME_DIR / 'romfs'
    if not external_romfs:
        clone_dir_contents(romfs_dir, romfs_dst)

    # 5. All mounted DLC DMROMFS1 images (extracted/v1114112/aoc/*.img).
    dlc_count = 0
    if aoc_dir.exists():
        aoc_dst = root / 'extracted' / GAME_DIR / 'aoc'
        aoc_dst.mkdir(parents=True, exist_ok=True)
        for img in sorted(aoc_dir.glob('*.img')):
            if img.is_file():
                bundle.clone_file(img.resolve(), aoc_dst / img.name)
                dlc_count += 1

    # 6. Optional shared fonts & shader seed.
    if fonts_dir.is_dir():
        clone_dir_contents(fonts_dir, root / 'extracted/firmware/shared-fonts')
    seed_dir = work / 'build/shader-seed'
    if seed_dir.is_dir():
        clone_dir_contents(seed_dir, root / 'build/shader-seed')

    # 7. Icon (extracted icon if present, otherwise repo icon.png fallback).
    chosen_icon = icon_source
    if chosen_icon is None:
        for cand in (
            work / 'build/AppIcon.icns',
            work / 'extracted' / GAME_DIR / 'icon.png',
            REPO / 'icon.png',
        ):
            if cand.is_file():
                chosen_icon = cand
                break
    icon_name = None
    if chosen_icon and chosen_icon.is_file():
        if chosen_icon.suffix.lower() == '.icns':
            icon_name = bundle.icon(chosen_icon, resources, 'AppIcon')
        else:
            iconset = partial / 'Contents/Resources/AppIcon.iconset'
            iconset.mkdir(parents=True, exist_ok=True)
            for sz in (16, 32, 128, 256, 512):
                subprocess.run(['sips', '-z', str(sz), str(sz), '-s', 'format', 'png', str(chosen_icon), '--out', str(iconset / f'icon_{sz}x{sz}.png')],
                               check=True, stdout=subprocess.DEVNULL)
                subprocess.run(['sips', '-z', str(sz * 2), str(sz * 2), '-s', 'format', 'png', str(chosen_icon), '--out', str(iconset / f'icon_{sz}x{sz}@2x.png')],
                               check=True, stdout=subprocess.DEVNULL)
            subprocess.run(['iconutil', '-c', 'icns', str(iconset), '-o', str(resources / 'AppIcon.icns')], check=True)
            shutil.rmtree(iconset)
            icon_name = 'AppIcon'

    # 8. Info.plist (LSSupportsGameMode=False prevents macOS GPU clock throttling on Apple silicon).
    info = bundle.bundle_info(
        executable=EXECUTABLE,
        bundle_id=BUNDLE_ID,
        name=APP_NAME,
        display_name=DISPLAY_NAME,
        version=VERSION,
        build=VERSION,
        minimum_system='14.0',
        icon_file=icon_name,
    )
    info['LSSupportsGameMode'] = False
    info.update(bundle.update_record(work, repo=REPO, python=build_python))
    commit = bundle.source_commit(REPO)
    if commit:
        info['MNGSourceCommit'] = commit
    if launcher_version:
        info['MNGLauncherVersion'] = launcher_version
    if external_romfs:
        info['MNGGameDataFolder'] = str(romfs_dir.resolve())
    bundle.write_info(partial, info)

    # 9. Ad-hoc sign with designated bundle-ID requirement, then verify with --check.
    bundle.sign(partial, BUNDLE_ID, deep=True)
    check = subprocess.run([str(app_exec), '--check'], capture_output=True, text=True)
    if check.returncode != 0:
        raise RuntimeError(f'--check failed ({check.returncode}): {check.stdout.strip()} {check.stderr.strip()}')

    # 10. Atomic swap into final destination.
    if output.exists():
        shutil.rmtree(output)
    partial.replace(output)
    print(f'[ark-pkg] packaged {output} (version {VERSION}, {dlc_count} DLC packs, {"external" if external_romfs else "embedded"} RomFS)', flush=True)
    print(f'[ark-pkg] --check: {check.stdout.strip()}', flush=True)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, default=GAME, help='Work folder holding build/, rewritten/, extracted/')
    parser.add_argument('-o', '--output', type=Path, default=GAME / 'build' / f'{APP_NAME}.app', help='Output .app bundle path')
    parser.add_argument('--external-romfs', action='store_true', help='Reference romfs.bin externally via MNGGameDataFolder instead of embedding')
    parser.add_argument('--icon', type=Path, default=None, help='Optional icon (.icns/.png) override')
    parser.add_argument('--build-python', default=None, help='Python path recorded in MNGBuildPython')
    parser.add_argument('--launcher-version', default=None, help='MNGLauncherVersion to record')
    args = parser.parse_args()
    package(
        args.work,
        args.output,
        external_romfs=args.external_romfs,
        icon_source=args.icon,
        build_python=args.build_python,
        launcher_version=args.launcher_version,
    )


if __name__ == '__main__':
    main()
