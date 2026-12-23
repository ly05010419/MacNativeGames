#!/usr/bin/env python3
"""Package ARK: Survival Evolved (v2.0.15 / v1114112) as a self-contained macOS .app bundle.

Assembles <output>.partial beside the target, populates Contents/MacOS/ARK and
Contents/Resources/totk/ (matching app/launcher.m), ad-hoc signs with the bundle ID
designated requirement, checks the bundle, and puts it in the target .app
(tools/port_app/bundle.staged: the installed folder and what the new app has unchanged stay).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes
import hashlib
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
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


def clone_dir_contents(src: Path, dst: Path, *, exclude=()):
    """Clone every regular file (dereferencing symlinks) from src into dst using APFS clones."""
    dst.mkdir(parents=True, exist_ok=True)
    for item in sorted(src.iterdir()):
        if item.name.startswith('.') or item.name in exclude:
            continue
        target = dst / item.name
        if item.is_dir():
            clone_dir_contents(item, target)
        elif item.is_file():
            bundle.clone_file(item.resolve(), target)


def _tree_stamp(members):
    """Fingerprint the file identities using fast os.scandir() C dirents/stats."""
    digest = hashlib.sha256()

    def scan_dir(path_str: str, prefix: bytes):
        with os.scandir(path_str) as it:
            entries = sorted((e for e in it if not e.name.startswith('.')), key=lambda e: e.name)
        for e in entries:
            name_b = os.fsencode(e.name)
            rel_b = prefix + name_b if prefix else name_b
            if e.is_dir(follow_symlinks=True):
                scan_dir(e.path, rel_b + b'/')
            elif e.is_file(follow_symlinks=True):
                st = e.stat(follow_symlinks=True)
                digest.update(rel_b + b'\0')
                digest.update(f'{st.st_dev} {st.st_ino} {st.st_size} {st.st_mtime_ns} {st.st_ctime_ns}\n'.encode())

    for source, destination in members:
        digest.update(os.fsencode(destination) + b'\0')
        if source.is_file():
            st = source.stat()
            digest.update(os.fsencode(source.name) + b'\0')
            digest.update(f'{st.st_dev} {st.st_ino} {st.st_size} {st.st_mtime_ns} {st.st_ctime_ns}\n'.encode())
        else:
            scan_dir(str(source.resolve()), b'')
    return digest.hexdigest()


def _prune_hidden(root_path: str):
    """Remove dot-prefixed files/dirs using os.scandir() without extra stat syscalls."""
    with os.scandir(root_path) as it:
        for e in it:
            if e.name.startswith('.'):
                if e.is_dir(follow_symlinks=False):
                    shutil.rmtree(e.path)
                else:
                    os.unlink(e.path)
            elif e.is_dir(follow_symlinks=False):
                _prune_hidden(e.path)


def _helper_bundle(work: Path, name: str, members) -> Path:
    """Seal each changed data Helper once and keep its signed copy in the work folder."""
    store = work / 'build' / 'ark-helper-bundles'
    store.mkdir(parents=True, exist_ok=True)
    want = _tree_stamp(members)
    # Distinct inputs can build concurrently. Put the stamp and Helper in the same published directory.
    entry = store / f'{name}.{want}'
    target = entry / name
    try:
        if (entry / 'identity').read_text() == _tree_stamp([(target, name)]):
            print(f'[ark-pkg] reusing signed {name}', flush=True)
            return target
    except OSError:
        pass
    started = time.monotonic()
    print(f'[ark-pkg] preparing {name}', flush=True)
    with tempfile.TemporaryDirectory(prefix='ark-helper-', dir=store) as temp:
        stage = Path(temp) / 'entry'
        helper = stage / name
        res = helper / 'Contents/Resources'
        res.mkdir(parents=True)
        for src, rel in members:
            if src.is_file():
                bundle.clone_file(src.resolve(), res / rel)
            else:
                destination = res / rel
                destination.parent.mkdir(parents=True, exist_ok=True)
                # One APFS clone pass also avoids spawning a separate cp for each shader file.
                subprocess.run(['/bin/cp', '-cRLp', str(src.resolve()), str(destination)], check=True)
                _prune_hidden(str(destination))
        kind = name.split('-')[0]
        (helper / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': f'{BUNDLE_ID}.{kind.lower()}.{VERSION}',
            'CFBundleName': kind, 'CFBundlePackageType': 'BNDL',
            'CFBundleShortVersionString': VERSION, 'CFBundleVersion': '1',
        }))
        print(f'[ark-pkg] signing {name}', flush=True)
        subprocess.run(['codesign', '--sign', '-', str(helper)], check=True)
        # The seal was just generated by codesign. Validate its structure without a second read of the payload.
        subprocess.run(['codesign', '--verify', '--strict', '--ignore-resources', str(helper)], check=True)
        (stage / 'identity').write_text(_tree_stamp([(helper, name)]))
        if entry.exists():
            # An earlier build may have published the same inputs, or the cached copy was changed.
            # Reuse the former. Quarantine a changed entry before publishing its replacement.
            if (entry / 'identity').is_file() and (entry / 'identity').read_text() == _tree_stamp([(target, name)]):
                return target
            entry.rename(Path(temp) / 'old-entry')
        stage.rename(entry)
    print(f'[ark-pkg] signed {name} ({time.monotonic() - started:.1f}s including copy)', flush=True)
    return target


def _sealed_files(helper: Path):
    seal = plistlib.loads((helper / 'Contents/_CodeSignature/CodeResources').read_bytes())
    return seal['files2']


def _game_config(path: Path):
    return dict(line.split(maxsplit=1) for line in path.read_text().splitlines()
                if line.strip() and not line.startswith('#'))


def _write_aoc_config(root: Path, helper: Path, images):
    """Record the DLC digests from the seal, and check any existing extraction records."""
    config = root / 'build/game-data' / GAME_DIR / 'aoc-config.txt'
    expected = _game_config(config) if config.is_file() else {}
    sealed = _sealed_files(helper)
    mask, lines = 0, []
    for image in images:
        index = int(image.stem)
        if not 1 <= index <= 255 or mask & (1 << (index - 1)):
            raise ValueError(f'invalid or duplicate DLC index: {image.name}')
        mask |= 1 << (index - 1)
        path = f'extracted/{GAME_DIR}/aoc/{image.name}'
        values = {
            f'AOC{index}_IMAGE_SIZE': str((root / path).stat().st_size),
            f'AOC{index}_IMAGE_SHA256': sealed[f'Resources/{path}']['hash2'].hex(),
        }
        for key, value in values.items():
            if expected.get(key, value) != value:
                raise ValueError(f'{image.name} differs from aoc-config.txt ({key})')
            lines.append(f'{key} {value}\n')
    # The source config may be a CoW clone or contain a different selection of DLCs.
    config.write_text(f'AOC_PRESENT_MASK {mask}\n' + ''.join(lines))


def _same_seal(helper: Path, installed: Path):
    """Whether two data Helpers are signed alike: bundle.install_app then keeps the installed one."""
    try:
        return all((helper / name).read_bytes() == (installed / name).read_bytes()
                   for name in ('Contents/_CodeSignature/CodeDirectory', 'Contents/_CodeSignature/CodeResources'))
    except OSError:
        return False


def _write_romfs_shipped_proof(root: Path, helper: Path, output: Path):
    """Bind the SHA-256 already computed by codesign to the packaged file's local identity. An installed Helper that is
    signed alike stays where it is and this copy goes, so the installed app's own receipt goes along: it names that image."""
    game_data = root / 'build/game-data' / GAME_DIR
    receipt = output / 'Contents/Resources/totk/build/game-data' / GAME_DIR / 'romfs-packaged-v2'
    if receipt.is_file() and _same_seal(helper, output / 'Contents/Helpers' / helper.name):
        shutil.copyfile(receipt, game_data / receipt.name)
        return
    vals = _game_config(game_data / 'romfs-config.txt')
    rel = f'extracted/{GAME_DIR}/romfs/romfs.bin'
    sealed = _sealed_files(helper)
    expected = vals['ROMFS_IMAGE_SHA256']
    if sealed[f'Resources/{rel}'].get('hash2') != bytes.fromhex(expected):
        raise ValueError('embedded RomFS SHA-256 differs from romfs-config.txt')
    st = (root / rel).stat()
    size = int(vals['ROMFS_IMAGE_SIZE'])
    if st.st_size != size:
        raise ValueError('embedded RomFS size differs from romfs-config.txt')
    (game_data / 'romfs-packaged-v2').write_bytes(struct.pack(
        '<16s64sQQQqq', b'ARKRFS-PACKED-2', expected.encode(), st.st_dev, st.st_ino, size,
        st.st_mtime_ns, st.st_ctime_ns))


def _install_helper(source: Path, app: Path) -> Path:
    target = app / 'Contents/Helpers' / source.name
    target.parent.mkdir(parents=True, exist_ok=True)
    # One directory clone avoids a separate clone operation for every signed shader file on the same APFS volume.
    clonefile = getattr(ctypes.CDLL(None), 'clonefile', None)
    if clonefile is not None:
        clonefile.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int)
        clonefile.restype = ctypes.c_int
    if clonefile is not None and clonefile(os.fsencode(source), os.fsencode(target), 0) == 0:
        return target / 'Contents/Resources'
    before = _tree_stamp([(source, source.name)])
    bundle.clone_tree(source, target)
    if _tree_stamp([(source, source.name)]) != before:
        raise RuntimeError(f'{source.name} changed while copying')
    return target / 'Contents/Resources'


def _link_resource(source: Path, destination: Path):
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.symlink_to(os.path.relpath(source, destination.parent))


def _check_packaged_app(app: Path):
    """Check the signed staging bundle without executing it during packaging."""
    contents = app / 'Contents'
    info = plistlib.loads((contents / 'Info.plist').read_bytes())
    if (info.get('CFBundleIdentifier'), info.get('CFBundleExecutable'), info.get('CFBundleShortVersionString')) != (BUNDLE_ID, EXECUTABLE, VERSION):
        raise ValueError('packaged ARK identifier, executable or version mismatch')
    executable = contents / 'MacOS' / EXECUTABLE
    if not executable.is_file() or not os.access(executable, os.X_OK):
        raise ValueError('packaged ARK executable is missing or is not executable')

    root = contents / 'Resources/totk'
    data = root / 'build/game-data' / GAME_DIR
    extracted = root / 'extracted' / GAME_DIR
    for path in (*(root / 'rewritten' / GAME_DIR / f'{name}.patched.bin' for name in ('main', 'sdk', 'subsdk0')),
                 data / 'runtime-tables.bin', extracted / 'romfs/runtime-index.bin', root / 'build/shader-service/totk_xlate'):
        if not path.is_file() or not path.resolve().is_relative_to(app.resolve()):
            raise ValueError(f'missing or external packaged resource: {path.relative_to(app)}')

    romfs = _game_config(data / 'romfs-config.txt')
    external = info.get('MNGGameDataFolder')
    image = (Path(external) if external else extracted / 'romfs') / 'romfs.bin'
    if not image.is_file() or image.stat().st_size != int(romfs['ROMFS_IMAGE_SIZE']):
        raise ValueError('packaged RomFS is missing or has a different size than romfs-config.txt')
    if not external and not (data / 'romfs-packaged-v2').is_file():
        raise ValueError('embedded RomFS is missing its packaging receipt')

    dlc = _game_config(data / 'aoc-config.txt')
    indices = [i for i in range(1, 256) if int(dlc['AOC_PRESENT_MASK']) & (1 << (i - 1))]
    for i in indices:
        image = extracted / 'aoc' / f'{i}.img'
        if not image.is_file() or image.stat().st_size != int(dlc[f'AOC{i}_IMAGE_SIZE']):
            raise ValueError(f'packaged DLC {i} is missing or has a different size than aoc-config.txt')
    return f'ok: game version {VERSION}, {len(indices)} DLC packs'


def package(work: Path, output: Path, **options):
    """The app assembled beside the output (_assemble's options), which it takes the place of only when complete. macOS keeps
    its first look at an app with the .app folder, and the runtime its check of the image with that file: both stay."""
    work, output = work.resolve(), output.expanduser().resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    with bundle.staged(output) as partial:
        done = _assemble(partial, work, output, **options)
    bundle.register(output)
    print(f'[ark-pkg] packaged {output} (version {VERSION}, {done})', flush=True)
    return output


def _assemble(
    partial: Path,
    work: Path,
    output: Path,
    *,
    external_romfs: bool = False,
    icon_source: Path | None = None,
    build_python: str | None = None,
    launcher_version: str | None = None,
):
    """The whole signed app in the folder partial, and what it holds in words. output: the app it is for."""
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
    clone_dir_contents(game_data, root / 'build/game-data' / GAME_DIR,
                       exclude=('romfs-verified-v1', 'romfs-packaged-v2'))

    # 3. Prebuilt shader translator.
    xlate_dst = root / 'build/shader-service/totk_xlate'
    bundle.clone_file(xlate, xlate_dst)
    xlate_dst.chmod(0o755)

    # Use the runtime's existing paths through relative links to the signed data Helpers.
    extracted = root / 'extracted'
    images = sorted(img for img in aoc_dir.glob('*.img') if img.is_file())
    members = [(img, f'extracted/{GAME_DIR}/aoc/{img.name}') for img in images]
    if not external_romfs:
        members.append((romfs_dir, f'extracted/{GAME_DIR}/romfs'))
    else:
        # The external image still uses the app's signed runtime index.
        members.append((romfs_dir / 'runtime-index.bin', f'extracted/{GAME_DIR}/romfs/runtime-index.bin'))
    if fonts_dir.is_dir():
        members.append((fonts_dir, 'extracted/firmware/shared-fonts'))
    seed_dir = work / 'build/shader-seed'
    libs_dir = work / 'build/shader-libs'
    sd_members = []
    if libs_dir.is_dir(): sd_members.append((libs_dir, 'shader-libs'))
    if seed_dir.is_dir(): sd_members.append((seed_dir, 'shader-seed'))
    if sd_members:
        with ThreadPoolExecutor(max_workers=2) as pool:
            ark_fut = pool.submit(_helper_bundle, work, f'ARKData-{VERSION}.bundle', members)
            sd_fut = pool.submit(_helper_bundle, work, f'ShaderData-{VERSION}.bundle', sd_members)
            ark_bundle = ark_fut.result()
            sd_bundle = sd_fut.result()
        ark_resources = _install_helper(ark_bundle, partial)
        _link_resource(ark_resources / 'extracted', extracted)
        ark_helper = ark_resources.parents[1]
        _write_aoc_config(root, ark_helper, images)
        if not external_romfs:
            _write_romfs_shipped_proof(root, ark_helper, output)
        shader_resources = _install_helper(sd_bundle, partial)
        for _, rel in sd_members:
            _link_resource(shader_resources / rel, root / 'build' / rel)
    else:
        ark_bundle = _helper_bundle(work, f'ARKData-{VERSION}.bundle', members)
        ark_resources = _install_helper(ark_bundle, partial)
        _link_resource(ark_resources / 'extracted', extracted)
        ark_helper = ark_resources.parents[1]
        _write_aoc_config(root, ark_helper, images)
        if not external_romfs:
            _write_romfs_shipped_proof(root, ark_helper, output)
    for list_name in ('pso_manifest.tsv', 'pso_title.tsv'):
        cached_list = work / 'build' / list_name
        if cached_list.is_file():
            bundle.clone_file(cached_list.resolve(), root / 'build' / list_name)
    # 7. Icon (extracted icon if present, otherwise repo icon.png fallback).
    chosen_icon = icon_source
    if chosen_icon is None:
        for cand in (
            work / 'build/AppIcon.icns',
            work / 'extracted' / GAME_DIR / 'icon.png',
            REPO / 'icon.png',              # fallback if no icon was extracted into the work folder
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

    # 9. Check the staging layout without starting another application process; bundle.staged verifies the outer seal once,
    # with the installed app's unchanged parts in it.
    # Not --deep: the two big Content Helper bundles are already signed; --deep would re-sign (re-hash) them again.
    started = time.monotonic()
    bundle.sign(partial, BUNDLE_ID, deep=False)
    print(f'[ark-pkg] signed outer app ({time.monotonic() - started:.1f}s)', flush=True)
    bundle.verify_signature(partial)
    print(f'[ark-pkg] bundle check: {_check_packaged_app(partial)}', flush=True)
    return f'{len(images)} DLC packs, {"external" if external_romfs else "embedded"} RomFS'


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
