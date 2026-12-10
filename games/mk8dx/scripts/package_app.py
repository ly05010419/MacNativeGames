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

As Tears of the Kingdom's app, the shader seed and the Metal libraries compiled from it are a signed bundle of their own,
Contents/Helpers/ShaderData-<version>.bundle, read through build/shader-seed and build/shader-libs; the seed is checked
file by file against its manifest with the digests recorded for it, and read where it is at the first start (the app is
signed): tools/port_app/shader_data.py. The first start checked and copied its 90,997 files for 29 s before (2026-12-09).

As Tears of the Kingdom's app (user 2026-12-09: "必须和 塞尔达 统一"), it carries the warm-up lists made from the game's
shader list (assets/shader_list.tsv, which the shader inbox grows) for its seed, build/pso_title.tsv and
build/pso_manifest.tsv, and the pipeline archive made from them for this Mac's GPU, a signed bundle of its own in
Contents/Helpers read through build/pipelines: tools/port_app/pipelines.py. The first start takes the lists' pipelines
from it instead of compiling them in the first race (2,000 compiled there before, 2026-12-09).

As Tears of the Kingdom's app (build_app.data_bundle), the merged RomFS image (12 GB) is a signed bundle of its own,
Contents/Helpers/GameData-<version>.bundle, signed once in the work folder and kept while the image is the same, opened
through the link romfs/romfs.bin: tools/port_app/game_data.py. Every packaging hashed the image for the app's seal before,
and the --deep check read it again (an express update took 283 s, 2026-12-09).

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
from tools.port_app import bundle, game_data, pipelines, shader_data  # noqa: E402
EXPECTED = json.loads((GAME / 'assets/expected-4.0.1.json').read_text())
BUNDLE_ID = 'org.macnativegames.mk8dx'   # the app's (the runtime's own is mk8dx-native, runtime/game_info.plist)
EXECUTABLE = 'MK8DX'                     # Contents/MacOS: the player's data folder name (runtime/game_version.h GAME_FOLDER)
NAME = DISPLAY_NAME = 'Mario Kart 8 Deluxe'
VERSION = EXPECTED['version']
ROMFS_FILES = ('index.json', 'runtime-index.bin')   # beside the image, which is in the GameData bundle (assemble)
SHADER_LIST = GAME / 'assets/shader_list.tsv'   # the game's shader list (shader IDs and pipeline descriptors only)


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
    if files['seed']:   # every file against its manifest, as build_app.check_seed (the recorded digests reused)
        try:
            shader_data.check_seed(seed, build.runtime_chain())
        except shader_data.SeedProblem as problem:
            require(False, f'the shader seed does not check out: {problem} (delete {seed} and build again to prepare it again)')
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
        assemble(stage, files, icon, record, work)
    bundle.register(output)
    print(f'Packaged: {output} (add-ons: {", ".join(f.name for f in files["aoc"]) or "none"}; shader seed: '
          f'{"yes" if files["seed"] else "none"}; {len(files["libs"])} precompiled Metal libraries)')
    return output


def assemble(stage, files, icon, record, work):
    """The bundle at stage, signed and verified."""
    contents, macos = stage / 'Contents', stage / 'Contents/MacOS'
    game = contents / 'Resources/game'
    macos.mkdir(parents=True)
    bundle.clone_file(files['runtime'], game / 'build/mk8dx-native')
    bundle.clone_file(files['translator'], game / 'build/shader-service/totk_xlate')
    bundle.clone_file(files['spirv-cross'], game / 'build/spirv-cross/spirv-cross')
    bundle.clone_tree(files['modules'], game / 'rewritten/local')
    logs = work / 'logs'
    for name in ROMFS_FILES:
        bundle.clone_file(files['romfs'] / name, game / 'romfs' / name)
    # The image in a signed bundle of its own, opened through romfs/romfs.bin (tools/port_app/game_data.py); its SHA-256 is
    # its index's, which verify() checked against the pins (build_mk8dx.romfs_problem).
    helper = game_data.data_bundle(files['romfs'] / 'romfs.bin', EXPECTED['romfs']['sha256'], work / 'build/data-bundles',
                                   VERSION, BUNDLE_ID, logs)
    game_data.place(helper, stage, game / 'romfs/romfs.bin')
    for font in sorted(files['fonts'].glob('*.bfttf')):   # the runtime opens them by name in TOTK_SHARED_FONTS
        bundle.clone_file(font, game / 'fonts' / font.name)
    for part in sorted(files['mii-model'].glob('*.dat')):
        bundle.clone_file(part, game / 'mii-model' / part.name)
    for folder in files['aoc']:   # the folders only: the reports stay out of what the game mounts
        bundle.clone_tree(folder, game / 'aoc' / folder.name)
    # The whole-game seed and the Metal libraries compiled ahead from it, as Tears of the Kingdom's app carries them: a
    # signed bundle of their own in Contents/Helpers, signed once in the work folder and kept while they are the same,
    # and the links the game reads them by, build/shader-seed beside its build/ folder (totk_shader_rt.m, which reads the
    # seed where it is: the app is signed) and build/shader-libs beside the path it was started by, build/mk8dx-native
    # (nvn_mtl.m exe_rel, app/launcher.c). tools/port_app/shader_data.py.
    if files['seed'] or files['libs']:
        helper = shader_data.shader_bundle(files['seed'], files['libs'], work / 'build/shader-bundles', VERSION, BUNDLE_ID, logs)
        shader_data.place(helper, stage, game / 'build')
    # The warm-up lists beside the runtime (nvn_mtl.m reads build/pso_title.tsv and build/pso_manifest.tsv), and the Mac's
    # pipeline archive made from them by the work folder's runtime, with the work folder's build/shader-libs, the
    # libraries the app carries (tools/port_app/pipelines.py; nothing runs in the new app).
    pipelines.warm_lists(SHADER_LIST, files['seed'], game / 'build', logs)
    helper = pipelines.mac_archive(files['runtime'], 'rewritten/local', game / 'build', files['seed'], work, BUNDLE_ID, logs,
                                   cwd=work)
    if helper:
        pipelines.place(helper, stage, game / 'build')
    bundle.compile_launcher(GAME / 'app/launcher.c', macos / EXECUTABLE, frameworks=('CoreFoundation',))
    icon_file = bundle.icon(icon, contents / 'Resources', 'AppIcon')
    info = bundle.bundle_info(executable=EXECUTABLE, bundle_id=BUNDLE_ID, name=NAME, display_name=DISPLAY_NAME,
                              version=VERSION, build='1', minimum_system=bundle.deployment_target(), icon_file=icon_file)
    commit = bundle.source_commit(REPO)
    bundle.write_info(stage, {**info, **({'MNGSourceCommit': commit} if commit else {}), **(record or {})})
    bundle.sign(stage, BUNDLE_ID, deep=False)   # the GameData, ShaderData and Pipelines bundles keep their own signatures (build_app.sign_app)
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
