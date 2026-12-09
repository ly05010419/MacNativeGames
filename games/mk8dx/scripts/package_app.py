#!/usr/bin/env python3
"""Put a prepared work folder into Mario Kart 8 Deluxe.app (app/launcher.c says the layout).

What the app carries is checked first: the three rewritten modules against assets/expected-4.0.1.json, the merged RomFS
against its pins (size, SHA-256, file count), the runtime and the shader translator with SPIRV-Cross present, the Mii parts
and the six system fonts against their manifests, each add-on against its report, and the shader seed against this
runtime's translation chain. Large files are APFS clones of the work folder's (no second copy on the same volume). The
app is assembled beside the output and replaces it only when complete, then signed ad hoc with its bundle ID as the
designated requirement; nothing in the new app is run (macOS scans a new app's programs at their first start). The common
steps are tools/port_app/bundle.py (as games/p5r/scripts/package_app.py); what the app carries and how it is checked are
this file's.

    python3 scripts/package_app.py --work <work> --output "<folder>/Mario Kart 8 Deluxe.app" [--icon <AppIcon.icns or image>]
           [--record-work <work>]"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import bundle  # noqa: E402
EXPECTED = json.loads((GAME / 'assets/expected-4.0.1.json').read_text())
BUNDLE_ID = 'org.macnativegames.mk8dx'   # the app's (the runtime's own is mk8dx-native, runtime/game_info.plist)
EXECUTABLE = 'MK8DX'                     # Contents/MacOS: the player's data folder name (runtime/game_version.h GAME_FOLDER)
NAME = DISPLAY_NAME = 'Mario Kart 8 Deluxe'
VERSION = EXPECTED['version']
ROMFS_FILES = ('index.json', 'runtime-index.bin', 'romfs.bin')


def build_script():
    """scripts/build_mk8dx.py: the checks the build's steps make are the ones made here."""
    spec = importlib.util.spec_from_file_location('build_mk8dx', GAME / 'scripts/build_mk8dx.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify(work):
    """What the app carries, checked: {name: path} (the seed and the libraries only when the build made them)."""
    build = build_script()
    files = {
        'runtime': work / 'build/mk8dx-native',
        'translator': work / 'build/shader-service/totk_xlate',
        'spirv-cross': work / 'build/spirv-cross/spirv-cross',
    }
    for name, path in files.items():
        require(path.is_file() and os.access(path, os.X_OK), f'no {name}: run the build\'s runtime step ({path})')
    modules = work / 'rewritten/local'
    wrong = build.rewritten_wrong(modules)
    require(not wrong, f'unverified rewrite: {", ".join(wrong)} in {modules}')
    files['modules'] = modules
    romfs = work / 'extracted/local/romfs'
    problem = build.romfs_problem(romfs)
    require(not problem, problem)
    require((romfs / 'runtime-index.bin').is_file(), f'no runtime index in {romfs}: run the build\'s runtime step')
    files['romfs'] = romfs
    firmware = work / 'extracted/firmware'
    require(build.mii_ready(firmware / 'mii-model'), f'the Mii parts do not check out: {firmware / "mii-model"}')
    require(build.fonts_ready(firmware / 'shared-fonts'), f'the system fonts do not check out: {firmware / "shared-fonts"}')
    files['mii-model'], files['fonts'] = firmware / 'mii-model', firmware / 'shared-fonts'
    files['aoc'] = []
    aoc = work / 'extracted/aoc'
    for folder in sorted(aoc.iterdir()) if aoc.is_dir() else []:
        if folder.is_dir() and folder.name.isdigit():
            report = json.loads((aoc / f'{folder.name}.json').read_text())
            require(report.get('status') == 'pass' and all((folder / f['path']).is_file() for f in report['file_list']),
                    f'add-on {folder.name} does not check out ({aoc / (folder.name + ".json")})')
            files['aoc'].append(folder)
    seed = work / 'build/shader-seed'
    files['seed'] = seed if build.seed_ready(seed) else None
    libs = work / 'build/shader-libs'
    files['libs'] = sorted(libs.glob('*.metallib')) if libs.is_dir() else []
    return files


def package(work, output, icon=None, record=None):
    work, output = work.resolve(), output.resolve()
    require(output.suffix == '.app', '--output must end in .app')
    require(work not in output.parents and output not in work.parents, 'the app and the work folder must be separate')
    files = verify(work)
    if icon is None and (work / 'build/AppIcon.icns').is_file():
        icon = work / 'build/AppIcon.icns'
    with bundle.staged(output) as stage:   # assembled beside the output, which it replaces only when complete
        assemble(stage, files, icon, record)
    bundle.register(output)
    print(f'Packaged: {output} (add-ons: {", ".join(f.name for f in files["aoc"]) or "none"}; shader seed: '
          f'{"yes" if files["seed"] else "none"}; {len(files["libs"])} precompiled Metal libraries)')
    return output


def assemble(stage, files, icon, record):
    """The bundle at stage, signed and verified."""
    contents, macos = stage / 'Contents', stage / 'Contents/MacOS'
    game = contents / 'Resources/game'
    macos.mkdir(parents=True)
    bundle.clone_file(files['runtime'], game / 'build/mk8dx-native')
    bundle.clone_file(files['translator'], game / 'build/shader-service/totk_xlate')
    bundle.clone_file(files['spirv-cross'], game / 'build/spirv-cross/spirv-cross')
    bundle.clone_tree(files['modules'], game / 'rewritten/local')
    for name in ROMFS_FILES:
        bundle.clone_file(files['romfs'] / name, game / 'romfs' / name)
    for font in sorted(files['fonts'].glob('*.bfttf')):   # the runtime opens them by name in TOTK_SHARED_FONTS
        bundle.clone_file(font, game / 'fonts' / font.name)
    for part in sorted(files['mii-model'].glob('*.dat')):
        bundle.clone_file(part, game / 'mii-model' / part.name)
    for folder in files['aoc']:   # the folders only: the reports stay out of what the game mounts
        bundle.clone_tree(folder, game / 'aoc' / folder.name)
    # The whole-game seed: the runtime imports build/shader-seed beside its build/ folder into the player's cache at the
    # first start (totk_shader_rt.m), checking every file against seed-manifest.json; later starts compare the receipt.
    if files['seed']:
        bundle.clone_tree(files['seed'], game / 'build/shader-seed')
    # Metal libraries compiled ahead from the seed: the runtime looks beside the path it was started by (nvn_mtl.m exe_rel),
    # which is build/mk8dx-native (app/launcher.c), so build/shader-libs.
    for library in files['libs']:
        bundle.clone_file(library, game / 'build/shader-libs' / library.name)
    bundle.compile_launcher(GAME / 'app/launcher.c', macos / EXECUTABLE, frameworks=('CoreFoundation',))
    icon_file = bundle.icon(icon, contents / 'Resources', 'AppIcon')
    info = bundle.bundle_info(executable=EXECUTABLE, bundle_id=BUNDLE_ID, name=NAME, display_name=DISPLAY_NAME,
                              version=VERSION, build='1', minimum_system=bundle.deployment_target(), icon_file=icon_file)
    commit = bundle.source_commit(REPO)
    bundle.write_info(stage, {**info, **({'MNGSourceCommit': commit} if commit else {}), **(record or {})})
    bundle.sign(stage, BUNDLE_ID, deep=True)
    bundle.verify_signature(stage)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    ap.add_argument('--icon', type=Path)
    ap.add_argument('--record-work', type=Path, help='recorded in Info.plist (an update reuses this work folder)')
    args = ap.parse_args()
    record = bundle.update_record(args.record_work.resolve(), REPO) if args.record_work else None
    try:
        package(args.work, args.output, args.icon, record)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f'ERROR: packaging failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
