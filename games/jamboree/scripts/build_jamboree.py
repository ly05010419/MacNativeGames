#!/usr/bin/env python3
"""Offline Apple silicon build from a merged, unmodified 2.3.0 extraction.

games/jamboree/build.py (MNG Launcher) makes that extraction from the player's game file and update, then runs this. The
numbered steps and the ERROR line are what tools/port_app/adapter.relay follows.

A build starts from an empty work folder. MNG Launcher's express update runs the same steps on the one an earlier build
left (--from-work 2.3.0 in place of the extraction): what came from the game files is checked against the pins before
anything is cleared (kept), and the rewritten modules and the startup shaders stay while they are what would be made."""
import argparse
from importlib.metadata import version
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from inputs import CROSS, EXPECTED, GAME, MERGED, MODULES, check, extract, font_rows, nro_digests, sha

REPO = GAME.parents[1]
sys.path.insert(0, str(REPO))
from tools.failure_reason import failure_reason  # noqa: E402  the last error of a failed step, on its ERROR line
from tools.port_app.digests import Digests
from tools.port_app.make_path import make_path
from tools.port_app import adapter, game_data
from tools.translator_code import code_sha256
import prepare_runtime
import prepare_shaders

TRANSLATOR = GAME / 'prebuilt/macos-arm64/totk_xlate'


def check_translator(path):
    """The translator this port was made with (scripts/vertex_compaction.py pins what it writes), whole. It is named by its
    code: every MNG Launcher signs it again and writes the new digest beside it, so its file is another in each release."""
    check(code_sha256(path) == EXPECTED['translator_code_sha256']
          and sha(path) == path.with_suffix('.sha256').read_text().split()[0], 'unverified translator')


def preflight(work, source, fonts, cross, output, jobs, replace=False):
    """The packages of this Python, all the rest checked. source and fonts: None for an update (kept)."""
    adapter.checked_work(work, output or work / 'build', REPO)
    check(1 <= jobs <= 32, '--jobs must be between 1 and 32')
    check(sys.version_info >= (3, 14) and not sys.flags.optimize,
          'use Python 3.14 without -O for the native rewriter')
    check(not source or not work.exists() or (work.is_dir() and not any(work.iterdir())), 'use an empty --work directory')
    if output:
        stage = output.with_name(output.name + '.partial')
        check(output.suffix == '.app' and not output.is_symlink() and REPO not in output.parents
              and (replace or not (output.exists() or stage.exists() or stage.is_symlink())) and stage != work and stage not in work.parents,
              'choose a new .app destination and unused .partial folder outside the checkout')
    for folder in filter(None, (source, fonts, cross)):
        check(folder.is_dir(), f'no such input folder: {folder}')
        check(work != folder and folder not in work.parents and (not output or folder not in output.parents),
              'the extraction and dependencies are read-only, choose independent output paths')
    for part in ('ExeFS', MERGED if (source / MERGED).is_dir() else 'RomFS') if source else ():
        check((source / part).is_dir() and not (source / part).is_symlink(), f'--input needs a real {part} directory')
    for var, lib in (('OPUS_PREFIX', 'libopus.a'), ('VPX_PREFIX', 'libvpx.a')):
        prefix = Path(os.environ.get(var, ''))
        check(prefix.is_absolute() and (prefix / 'lib' / lib).is_file(), f'prepare {var} before building')
    check_translator(TRANSLATOR)
    packages = {}
    for line in (GAME / 'requirements.txt').read_text().splitlines():
        if line and not line.startswith('#'):
            package, want = line.split('==')
            check(version(package) == want, f'prepare {line} before building')
            packages[package] = want
    return packages


def cross_source(source, dest):
    """Use only the pinned Git objects, even if the player's checkout has local edits. A folder that holds just these stays
    as it is, and one that does not is written whole: make compiles these files by their times."""
    command = ['git', '--no-lazy-fetch', '--no-replace-objects', '-C', source]
    names = subprocess.check_output([*command, 'ls-tree', '--name-only', CROSS], text=True).splitlines()
    pinned = {name: subprocess.check_output([*command, 'cat-file', 'blob', f'{CROSS}:{name}'])
              for name in names if re.fullmatch(r'[\w.-]+\.(cpp|h|hpp)', name)}
    check('main.cpp' in pinned, 'missing SPIRV-Cross main.cpp')
    if dest.is_dir() and {p.name: p.read_bytes() for p in dest.iterdir() if p.is_file()} == pinned:
        return
    shutil.rmtree(dest, ignore_errors=True)
    dest.mkdir(parents=True)
    for name, data in pinned.items():
        (dest / name).write_bytes(data)


def kept(work):
    """What an earlier build took from the game files (inputs.extract), checked against the pins: an update has nothing to
    take it from again. A file is read once while it stays the same (tools/port_app/digests.py)."""
    target, digests = work / 'extracted/local', Digests(work / 'build/verified-inputs.json')
    pin = dict(size=EXPECTED['romfs_size'], sha256=EXPECTED['romfs_sha256'])

    def modules():
        names = [entry['sha256'] for entry in json.loads((target / 'nro/manifest.json').read_text())['modules']]
        return len(set(names)) == len(names) == EXPECTED['nro_count'] and all(
            digests.sha256(target / f'nro/{name}.nro') == name for name in names)

    for what, holds in (
            ('code', lambda: all(sha(target / 'exefs' / name) == EXPECTED['exefs_sha256'][name] for name in MODULES)),
            ('RomFS', lambda: digests.sha256(target / 'romfs/romfs.bin') == game_data.index_sha256(target / 'romfs', pin)),
            ('modules', modules),
            ('system fonts', lambda: list(font_rows(work / 'extracted/firmware/shared-fonts')))):
        try:
            good = holds()
        except (OSError, ValueError, KeyError, TypeError):
            good = False
        if not good:
            adapter.need_game(None, f'{EXPECTED["version"]} {what}')
    digests.save()


def rewritten_ready(folder):
    """Whether the rewritten modules of the last build are the pinned ones."""
    try:
        return all(sha(folder / name) == digest for name, digest in EXPECTED['rewritten_sha256'].items()) and bool(
            nro_digests(folder / 'nro'))
    except (OSError, ValueError):
        return False


def run(cmd, log, env):
    with log.open('w') as out:
        done = subprocess.run(cmd, cwd=GAME, env=env, stdout=out, stderr=subprocess.STDOUT)
    if done.returncode:   # MNG Launcher sends the log a 'full output: <log>' names with an error report
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-12:])
        raise ValueError(f'{log.stem} failed{failure_reason(tail.splitlines())} (full output: {log})\n{tail}')


def build(work, source, fonts, cross, output, jobs, *, replace=False, record_work=None):
    """source and fonts None: an update, from what an earlier build left in work."""
    packages = preflight(work, source, fonts, cross, output, jobs, replace)
    logs = work / 'logs'
    logs.mkdir(parents=True, exist_ok=True)
    python = sys.executable
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0', PYTHONDONTWRITEBYTECODE='1',
               MACOSX_DEPLOYMENT_TARGET='26.0', GIT_ALLOW_PROTOCOL='')
    print('1. data: verify game, fonts and SPIRV-Cross sources', flush=True)
    if source:
        extract(source, fonts, work)
    else:
        kept(work)   # before anything below clears what it cannot use
    cross_source(cross, work / 'src/SPIRV-Cross')
    print('2. code: rewrite the three startup modules and all registered NROs', flush=True)
    raw, rewritten = work / 'extracted/local', work / 'rewritten/local'
    if rewritten_ready(rewritten):
        print('   the rewritten modules of the last build are verified', flush=True)
    else:
        shutil.rmtree(rewritten, ignore_errors=True)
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
    check(code_sha256(build_dir / 'shader-service/totk_xlate') == EXPECTED['translator_code_sha256'], 'translator changed')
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
        given = [source / n for n in ('AppIcon.icns', 'icon.jpg')] if source else [output / 'Contents/Resources/AppIcon.icns']
        icon = next((path for path in given if path.is_file()), None)   # an update: the installed app's
        package(work, output, icon, replace=replace, record_work=record_work)
    else:
        print('5. app: native build complete, no --output requested', flush=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('work', 'spirv-cross-source'):
        parser.add_argument('--' + arg, required=True, type=Path)
    for arg in ('input', 'shared-fonts'):
        parser.add_argument('--' + arg, type=Path)
    parser.add_argument('--output', type=Path, help='new private .app to create')
    parser.add_argument('--jobs', type=int, default=min(8, max(1, (os.cpu_count() or 4) - 2)))
    parser.add_argument('--replace', action='store_true', help='replace the app at --output (MNG Launcher)')
    parser.add_argument('--record-work', type=Path, help='the work folder the app records (MNG Launcher)')
    args = adapter.script_args(parser, argv, ('input', 'shared-fonts'), update_needs=('output',))
    output = args.output.parent.resolve() / args.output.name if args.output else None
    given = (args.input.resolve(), args.shared_fonts.resolve()) if args.input else (None, None)
    try:
        if args.from_work:
            adapter.version_folder({'local': {'display_version': EXPECTED['version']}}, args.from_work)
        build(args.work.resolve(), *given, args.spirv_cross_source.resolve(), output, args.jobs, replace=args.replace,
              record_work=args.record_work.resolve() if args.record_work else None)
    except (ValueError, OSError, subprocess.CalledProcessError) as problem:
        sys.exit(f'ERROR: {problem}')


if __name__ == '__main__':
    main()
