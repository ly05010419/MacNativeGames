#!/usr/bin/env python3
"""Prepare and build Persona 5 Royal 1.0.2 on the Zelda-line runtime in a work folder.

    python3 scripts/build_p5r.py --work WORK --base "<base 1.0.0>.nsp" --update "<1.0.2 update>.nsp" --keys prod.keys

The game files are your own: the base game (01004B10157F2000 v0, or the American 01005CA01580E000 with --title; NSP, or
a card image) and its 1.0.2 update NSP (v65536). Steps, each skipped when its output is already there and checks out;
each prints '[HH:MM:SS] N. <name>: …' (MNG Launcher's stage lines through games/p5r/build.py, tools/port_app/adapter.relay)
and a failure ends with 'ERROR: …':
 1. code     the update's ExeFS (games/pla/scripts/extract_exefs.py --update), checked against assets/expected-1.0.2.json
 2. data     the merged RomFS (games/eow/scripts/merge_romfs.py: the update's BKTR patch over the base's RomFS, every
             block of the result checked against the update's six IVFC levels): 13.7 GB, made again only when the
             files it was made from differ in size
 3. rewrite  the ARM64 rewrite of main, subsdk0 and sdk (third_party/d2r/patch_nso.py, native ruleset), each checked
             against rewritten_sha256
 4. runtime  loader tables (scripts/prepare_runtime.py), shader tools (SPIRV-Cross at its pinned commit) and the runtime
             (make; the developer folder xcode-select names, or --developer-dir)
 5. icon     the icon of the game's control data (games/pla/scripts/extract_app_icon.py: build/AppIcon.icns)
The Mac app (scripts/package_app.py) needs nothing more: it carries no shader seed and the runtime translates shaders as
it meets them (a missing build/shader-seed is "no bundled shader seed", totk_shader_rt.m). The iPhone / iPad seed
(scripts/prepare_p5r_shader_seed.py, build/shader-seed, for ios/tools/build_ipa.py) is still to be written (README.md,
"Not yet"), so it is not a step here; build_ipa.py stops on its absence.
MNG Launcher's express update runs it with --from-work <the app's version> --work in place of the game files: the same
steps, on what an earlier build took from the game files into the work folder.
Run the game from the work folder: `make boot WORK=<work>` (README.md lists the environment a test run uses)."""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
ROOT = HERE.parents[1]
if str(ROOT) not in sys.path:   # the repository root, after this folder's own modules
    sys.path.append(str(ROOT))
from tools.port_app import adapter  # noqa: E402  --from-work, which every port's script takes
from tools.port_app.make_path import make_path  # noqa: E402  every port's make WORK= (issue #2284)
EXPECTED = json.loads((HERE / 'assets/expected-1.0.2.json').read_text())
MODULES = ('main', 'subsdk0', 'sdk')
PLA_SCRIPTS = ROOT / 'games/pla/scripts'
EOW_SCRIPTS = ROOT / 'games/eow/scripts'
# The Makefile's SPIRV_CROSS_COMMIT; the same address and commit as build_app.SPIRV_CROSS, which MNG Launcher's offline
# store carries (tools/deps/offline_pack.git_pins: git's url.<store>.insteadOf serves the fetch)
SPIRV_CROSS = ('https://github.com/KhronosGroup/SPIRV-Cross.git', 'aa217aeb6c9f0ace7a0ab233b28807edf45eb165')
NO_SEED = ('the shader seed for the iPhone / iPad is not made: scripts/prepare_p5r_shader_seed.py is still to be written '
           '(README.md); the Mac app carries none')


class Stop(Exception):
    """A step that cannot go on: its message is the ERROR line."""


def need_game(path, what):
    """Before a step clears a result it cannot use: without the game files (--from-work) nobody can make it again."""
    adapter.need_game(path, f'{what} of {EXPECTED["version"]}', Stop)


def say(message):
    print(time.strftime('[%H:%M:%S] ') + message, flush=True)


def run(cmd, what, env=None, cwd=HERE):
    print('   $ ' + ' '.join(str(c) for c in cmd), flush=True)
    done = subprocess.run([str(c) for c in cmd], cwd=cwd, env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1', **(env or {})})
    if done.returncode:
        raise Stop(f'{what} failed (exit {done.returncode}; its output is above)')


def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
    return h.hexdigest()


def exefs_problem(exefs):
    """'' when every module and the NPDM are 1.0.2's (the pins), else what is wrong."""
    for name in (*MODULES, 'main.npdm'):
        path = exefs / name
        if not path.is_file():
            return f'{path} is missing'
        if sha(path) != EXPECTED['exefs_sha256'][name]:
            return f'{name} is not the 1.0.2 module (assets/expected-1.0.2.json): another version of the game?'
    return ''


def romfs_made_from(romfs, base, update):
    """The merged RomFS is there, passed, and was made from files of these sizes (a moved file keeps its size); without
    the game files (--from-work) any merge that passed counts."""
    try:
        index = json.loads((romfs / 'index.json').read_text())
        return (index.get('status') == 'pass' and (romfs / 'romfs.bin').stat().st_size == index['romfs_size']
                and all(path is None or index[name]['source_size'] == path.stat().st_size
                        for name, path in (('base', base), ('update', update))))
    except (OSError, ValueError, KeyError, TypeError):
        return False


def rewritten_wrong(rewritten):
    return [m for m in MODULES if not ((rewritten / f'{m}.patched.bin').is_file()
                                       and sha(rewritten / f'{m}.patched.bin') == EXPECTED['rewritten_sha256'][f'{m}.patched.bin'])]


def step_code(args, py, local):
    exefs = local / 'exefs'
    if exefs.is_dir() and not exefs_problem(exefs):
        say('1. code: the 1.0.2 ExeFS is already extracted and verified')
        return exefs
    need_game(args.update, 'code')
    say(f'1. code: extracting the 1.0.2 ExeFS from {args.update.name}')
    shutil.rmtree(exefs, ignore_errors=True)   # a stopped extraction, or another version's
    run([py, '-B', PLA_SCRIPTS / 'extract_exefs.py', args.update, '--keys', args.keys, '--title', args.title,
         '--update-title', args.update_title, '--update', '--output', exefs], 'extracting the ExeFS', cwd=PLA_SCRIPTS)
    problem = exefs_problem(exefs)
    if problem:
        raise Stop(problem)
    say('1. code: verified (assets/expected-1.0.2.json)')
    return exefs


def step_data(args, py, local):
    romfs = local / 'romfs'
    if romfs_made_from(romfs, args.base, args.update):
        say('2. data: the merged RomFS is already there and verified')
        return
    need_game(args.update, 'RomFS')
    say('2. data: merging the base and 1.0.2 RomFS and verifying all six IVFC levels (13.7 GB; several minutes)')
    shutil.rmtree(romfs, ignore_errors=True)   # merge_romfs.py writes only into a new folder
    run([py, '-B', EOW_SCRIPTS / 'merge_romfs.py', args.base, args.update, '--keys', args.keys, '--title', args.title,
         '--output', romfs], 'merging the RomFS', cwd=EOW_SCRIPTS)
    if not romfs_made_from(romfs, args.base, args.update):
        raise Stop(f'the merged RomFS did not check out ({romfs / "index.json"})')


def step_rewrite(args, py, exefs, rewritten):
    wrong = rewritten_wrong(rewritten)
    if not wrong:
        say('3. rewrite: the rewritten modules are already verified')
        return
    say(f'3. rewrite: rewriting {", ".join(wrong)} for Apple silicon')
    rewritten.mkdir(parents=True, exist_ok=True)
    for name in wrong:
        run([py, '-B', HERE / 'third_party/d2r/patch_nso.py', exefs / name, rewritten, name], f'rewriting {name}',
            env={'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}, cwd=HERE / 'third_party/d2r')
    wrong = rewritten_wrong(rewritten)
    if wrong:
        raise Stop(f'the rewritten {", ".join(wrong)} differs from the reference rewrite (assets/expected-1.0.2.json)')


def spirv_cross(work):
    from tools.deps.core import DepsError, git_fetch
    try:
        git_fetch(*SPIRV_CROSS, work / 'src/SPIRV-Cross')
    except DepsError as error:
        raise Stop(str(error)) from None


def step_runtime(args, py, work):
    say('4. runtime: loader tables, the shader tools and the runtime')
    run([py, '-B', HERE / 'scripts/prepare_runtime.py', '--work', work], 'the loader tables')
    spirv_cross(work)
    env = {'DEVELOPER_DIR': str(args.developer_dir)} if args.developer_dir else {}
    run(['make', f'-j{args.jobs}', 'runtime', f'WORK={make_path(work, "p5r")}', f'PY={py}'], 'make runtime', env=env)


def step_icon(args, py, work):
    icon = work / 'build/AppIcon.icns'
    if icon.is_file():
        say('5. icon: already there')
    elif not args.base:
        say('5. icon: the work folder has none, and its game files are not here: the app gets the default one')
    else:
        say('5. icon: the icon of the game\'s control data')
        run([py, '-B', PLA_SCRIPTS / 'extract_app_icon.py', args.base, '--keys', args.keys, '--title', args.title,
             '--output', icon], 'extracting the icon', cwd=PLA_SCRIPTS)
    say(f'5. icon: {NO_SEED}')


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--base', type=Path, help='the base game (1.0.0): NSP or card image')
    ap.add_argument('--update', type=Path, help='the 1.0.2 update NSP (v65536)')
    ap.add_argument('--keys', type=Path)
    ap.add_argument('--title', default=EXPECTED['title_id'], help='base title ID (the American release: 01005CA01580E000)')
    ap.add_argument('--update-title', help='update title ID (default: the base title ID with 800 at the end)')
    ap.add_argument('--developer-dir', type=Path, help='DEVELOPER_DIR for make (default: what xcode-select names)')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 8)
    args = adapter.script_args(ap, argv, ('base', 'update', 'keys'), ('work',))
    args.update_title = args.update_title or args.title[:-3] + '800'
    try:
        if args.from_work and args.from_work != EXPECTED['version']:
            raise Stop(f'{args.from_work} is not the version this port runs ({EXPECTED["version"]})')
        for path in filter(None, (args.base, args.update, args.keys)):
            if not path.is_file():
                raise Stop(f'not found: {path}')
        work, py = args.work.resolve(), sys.executable
        local = work / 'extracted/local'
        exefs = step_code(args, py, local)
        step_data(args, py, local)
        step_rewrite(args, py, exefs, work / 'rewritten/local')
        step_runtime(args, py, work)
        step_icon(args, py, work)
    except Stop as error:
        print(f'ERROR: {error}', file=sys.stderr, flush=True)
        return 1
    print(f'\nBuilt {work}/build/p5r-native. It runs with game data from your own dump: do not share the work folder.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
