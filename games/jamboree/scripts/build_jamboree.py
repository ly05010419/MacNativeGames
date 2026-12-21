#!/usr/bin/env python3
"""Offline Apple silicon build from a merged, unmodified 2.3.0 extraction.

games/jamboree/build.py (MNG Launcher) makes that extraction from the player's game file and update, then runs this. The
numbered steps and the ERROR line are what tools/port_app/adapter.relay follows."""
import argparse
from importlib.metadata import version
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from inputs import EXPECTED, GAME, MERGED, MODULES, check, extract, sha

REPO = GAME.parents[1]
sys.path.insert(0, str(REPO))
from tools.port_app.make_path import make_path
from tools.port_app import adapter
import prepare_runtime
import prepare_shaders

CROSS = re.search(r'^SPIRV_CROSS_COMMIT := ([0-9a-f]{40})$', (GAME / 'Makefile').read_text(), re.M)[1]
TRANSLATOR = GAME / 'prebuilt/macos-arm64/totk_xlate'


def preflight(work, source, fonts, cross, output, jobs, replace=False):
    adapter.checked_work(work, output or work / 'build', REPO)
    check(1 <= jobs <= 32, '--jobs must be between 1 and 32')
    check(sys.version_info >= (3, 14) and not sys.flags.optimize,
          'use Python 3.14 without -O for the native rewriter')
    check(not work.exists() or (work.is_dir() and not any(work.iterdir())), 'use an empty --work directory')
    if output:
        stage = output.with_name(output.name + '.partial')
        check(output.suffix == '.app' and not output.is_symlink() and REPO not in output.parents
              and (replace or not (output.exists() or stage.exists() or stage.is_symlink())) and stage != work and stage not in work.parents,
              'choose a new .app destination and unused .partial folder outside the checkout')
    for folder in (source, fonts, cross):
        check(folder.is_dir(), f'no such input folder: {folder}')
        check(work != folder and folder not in work.parents and (not output or folder not in output.parents),
              'the extraction and dependencies are read-only, choose independent output paths')
    for part in ('ExeFS', MERGED if (source / MERGED).is_dir() else 'RomFS'):
        check((source / part).is_dir() and not (source / part).is_symlink(), f'--input needs a real {part} directory')
    for var, lib in (('OPUS_PREFIX', 'libopus.a'), ('VPX_PREFIX', 'libvpx.a')):
        prefix = Path(os.environ.get(var, ''))
        check(prefix.is_absolute() and (prefix / 'lib' / lib).is_file(), f'prepare {var} before building')
    check(sha(TRANSLATOR) == EXPECTED['translator_sha256']
          == TRANSLATOR.with_suffix('.sha256').read_text().split()[0], 'unverified translator')
    packages = {}
    for line in (GAME / 'requirements.txt').read_text().splitlines():
        if line and not line.startswith('#'):
            package, want = line.split('==')
            check(version(package) == want, f'prepare {line} before building')
            packages[package] = want
    return packages


def cross_source(source, dest):
    """Use only the pinned Git objects, even if the player's checkout has local edits."""
    command = ['git', '--no-lazy-fetch', '--no-replace-objects', '-C', source]
    names = subprocess.check_output([*command, 'ls-tree', '--name-only', CROSS], text=True).splitlines()
    dest.mkdir(parents=True)
    for name in names:
        if re.fullmatch(r'[\w.-]+\.(cpp|h|hpp)', name):
            data = subprocess.check_output([*command, 'cat-file', 'blob', f'{CROSS}:{name}'])
            (dest / name).write_bytes(data)
    check((dest / 'main.cpp').is_file(), 'missing SPIRV-Cross main.cpp')


def run(cmd, log, env):
    with log.open('w') as out:
        done = subprocess.run(cmd, cwd=GAME, env=env, stdout=out, stderr=subprocess.STDOUT)
    if done.returncode:   # MNG Launcher sends the log a 'full output: <log>' names with an error report
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-12:])
        raise ValueError(f'{log.stem} failed (full output: {log})\n{tail}')


def build(work, source, fonts, cross, output, jobs, *, replace=False, record_work=None):
    packages = preflight(work, source, fonts, cross, output, jobs, replace)
    logs = work / 'logs'
    logs.mkdir(parents=True)
    python = sys.executable
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0', PYTHONDONTWRITEBYTECODE='1',
               MACOSX_DEPLOYMENT_TARGET='26.0', GIT_ALLOW_PROTOCOL='')
    print('1. data: verify game, fonts and SPIRV-Cross sources', flush=True)
    cross_source(cross, work / 'src/SPIRV-Cross')
    extract(source, fonts, work)
    print('2. code: rewrite the three startup modules and all registered NROs', flush=True)
    raw, rewritten = work / 'extracted/local', work / 'rewritten/local'
    rewritten.mkdir(parents=True)
    for name in MODULES:
        run([python, 'third_party/d2r/patch_nso.py', raw / 'exefs' / name, rewritten, name],
            logs / f'rewrite-{name}.log', env)
    run([python, 'scripts/rewrite_nros.py', '--nro', raw / 'nro', '--output', rewritten / 'nro',
         '--jobs', str(jobs)], logs / 'rewrite-nros.log', env)
    print('3. runtime: bind verified modules, compile the shared runtime and graphics layer', flush=True)
    layout = prepare_runtime.prepare(work)
    run(['make', f'-j{jobs}', 'runtime', f'WORK={make_path(work, "jamboree")}', f'PY={python}'],
        logs / 'make.log', env)
    build_dir = work / 'build'
    check(sha(build_dir / 'shader-service/totk_xlate') == EXPECTED['translator_sha256'], 'translator changed')
    print('4. shaders: build startup shaders locally', flush=True)
    prepare_shaders.prepare(work, jobs)
    tools = [GAME / 'Makefile', GAME / 'assets/expected-2.3.0.json', GAME / 'assets/shader_list.tsv',
             *sorted((GAME / 'scripts').glob('*.py')), *sorted((GAME / 'third_party/d2r').glob('*.py'))]
    products = ['jamboree-native', 'shader-service/totk_xlate', 'spirv-cross/spirv-cross',
                'shader-seed/seed-manifest.json', 'runtime_tables.h', 'nro_digests.h',
                'shared_fonts_config.h', 'romfs_config.h']
    report = dict(version=EXPECTED['version'], packages=packages, python=sys.version.split()[0],
                  spirv_cross=CROSS, ruleset=env['DM_RULESET'], private_gates=False,
                  tools={str(p.relative_to(GAME)): sha(p) for p in tools}, layout=layout,
                  products={name: sha(build_dir / name) for name in products})
    (build_dir / 'build-report.json').write_text(json.dumps(report, indent=2) + '\n')
    if output:
        print('5. app: assemble and verify the private app', flush=True)
        from package_app import package
        icon = next((source / n for n in ('AppIcon.icns', 'icon.jpg') if (source / n).is_file()), None)
        package(work, output, icon, replace=replace, record_work=record_work)
    else:
        print('5. app: native build complete, no --output requested', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('work', 'input', 'shared-fonts', 'spirv-cross-source'):
        parser.add_argument('--' + arg, required=True, type=Path)
    parser.add_argument('--output', type=Path, help='new private .app to create')
    parser.add_argument('--jobs', type=int, default=min(8, max(1, (os.cpu_count() or 4) - 2)))
    parser.add_argument('--replace', action='store_true', help='replace the app at --output (MNG Launcher)')
    parser.add_argument('--record-work', type=Path, help='the work folder the app records (MNG Launcher)')
    args = parser.parse_args()
    output = args.output.parent.resolve() / args.output.name if args.output else None
    try:
        build(args.work.resolve(), args.input.resolve(), args.shared_fonts.resolve(),
              args.spirv_cross_source.resolve(), output, args.jobs, replace=args.replace,
              record_work=args.record_work.resolve() if args.record_work else None)
    except (ValueError, OSError, subprocess.CalledProcessError) as problem:
        sys.exit(f'ERROR: {problem}')


if __name__ == '__main__':
    main()
