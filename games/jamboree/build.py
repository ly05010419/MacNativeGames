#!/usr/bin/env python3
"""MNG Launcher's build of Super Mario Party Jamboree 2.3.0 (2026-12-21): the launcher's arguments in, the extraction
scripts/build_jamboree.py wants made from the player's own files, that script run, the app where the launcher asked.

    python3 games/jamboree/build.py <game.nsp|xci> -k <keys file> --update <2.3.0 update.nsp>
                                    [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game (0100965017338000), --update its 2.3.0 update (0100965017338800, v458752). Another update stops
the build at its hash checks (assets/expected-2.3.0.json). A compressed file or a card holding both titles comes here
already opened (tools/open_packages.py).

In the work folder: input/ (the update's ExeFS and the merged RomFS image, both verified block by block by
games/wonder/scripts, kept until a build succeeds so that a stopped one does not merge again), src/ (SPIRV-Cross),
venv/, and jamboree/, build_jamboree.py's own work folder, made anew by each build.

    update_runtime.py "<Super Mario Party Jamboree.app>"        # MNG Launcher's express update, no game files

makes the app again from the jamboree/ of its last build with this checkout's code (build_jamboree.py --from-work)."""
import json
import os
from pathlib import Path
import shutil
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Super Mario Party Jamboree'       # scripts/package_app.py NAME, tools/builder_jobs/repo.py GAMES
BUNDLE_ID = 'org.macnativegames.jamboree'     # scripts/package_app.py BUNDLE_ID
TREE = 'jamboree'
VERSION = '2.3.0'
MODULES = ('main', 'subsdk0', 'sdk')
SCRIPT = GAME / 'scripts/build_jamboree.py'
WONDER_SCRIPTS = REPO / 'games/wonder/scripts'   # the readers of a game file that take any title
# The commit is the Makefile's SPIRV_CROSS_COMMIT (tests/test_jamboree_launcher_build.py)
SPIRV_CROSS = ('https://github.com/KhronosGroup/SPIRV-Cross.git', 'aa217aeb6c9f0ace7a0ab233b28807edf45eb165')
DEPS = ('opus', 'libvpx')                     # OPUS_PREFIX, VPX_PREFIX (tools/deps)
FIRST, OWN_STEPS = 2, 5                       # this file's steps, then build_jamboree.py's numbered ones
STEPS = FIRST + OWN_STEPS
STEP_NAMES = {1: 'data', 2: 'code', 3: 'runtime', 4: 'shaders', 5: 'app'}
NEEDS_GB = 14                                 # the merged image and the packed one (5.7 GB each), and the build
NEEDS_UPDATE = f'{APP_NAME} is built as 2.3.0: give its 2.3.0 update (NSP) with --update'
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter  # noqa: E402
from tools.port_app.adapter import say  # noqa: E402


def expected():
    return json.loads((GAME / 'assets/expected-2.3.0.json').read_text())


# --- 1. tools ---------------------------------------------------------------------------------------------------------

def spirv_cross(work):
    """A Git folder holding the pinned SPIRV-Cross commit (build_jamboree.py reads its objects)."""
    from tools.deps.core import DepsError, git_fetch
    try:
        return git_fetch(*SPIRV_CROSS, Path(work) / 'src/SPIRV-Cross')
    except DepsError as problem:
        raise ValueError(str(problem)) from None


def deps_env():
    from tools.deps import DepsError, env
    try:
        return env(*DEPS)
    except DepsError as problem:
        raise ValueError(str(problem)) from None


# --- 2. data ----------------------------------------------------------------------------------------------------------

def stamp(game, update):
    """What an extraction was made from: each file's path, size and time."""
    return [[str(p), p.stat().st_size, p.stat().st_mtime_ns] for p in (game, update)]


def extracted(folder, made_from):
    try:
        return json.loads((folder / 'made-from.json').read_text()) == made_from
    except (OSError, ValueError):
        return False


def extract(python, game, update, keys, work):
    """<work>/input as build_jamboree.py takes it: ExeFS/ and merged-romfs/ (scripts/inputs.py MERGED)."""
    folder, made_from = Path(work) / 'input', stamp(game, update)
    if extracted(folder, made_from):
        say('the game files are already extracted and verified')
        return folder
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    title = expected()['title_id']
    adapter.run_logged([python, '-B', WONDER_SCRIPTS / 'extract_exefs.py', update, '--keys', keys, '--update',
                        '--title-id', title, '--output', folder / 'ExeFS'], work, 'extract-exefs')
    adapter.run_logged([python, '-B', WONDER_SCRIPTS / 'merge_romfs.py', game, update, '--keys', keys, '--title', title,
                        '--output', folder / 'merged-romfs'], work, 'merge-romfs')
    try:   # the game's own icon; without it the app has the system's
        adapter.run_logged([python, '-B', WONDER_SCRIPTS / 'extract_app_icon.py', game, '--keys', keys, '--title', title,
                            '--output', folder / 'AppIcon.icns'], work, 'app-icon')
    except ValueError as problem:
        say(f'the game file gave no icon, the app is made without one: {str(problem).splitlines()[0]}')
    (folder / 'made-from.json').write_text(json.dumps(made_from) + '\n')
    return folder


def fonts(python, game, keys, work, firmware=None, shared=None):
    """The six shared fonts: those given, the firmware's, a card image's own, else the open-source ones (user 2026-11-20:
    no fonts is no error; the port was played with the open ones, README.md)."""
    if shared:
        if not adapter.fonts_ready(shared, ('sha256', 'font_bytes', 'bfttf_bytes')):
            raise ValueError(f'{shared}: not a verified font folder (manifest.json and its six .bfttf files)')
        return shared
    source = ['--firmware', firmware] if firmware else ['--xci', game] if game.suffix.lower() == '.xci' else None
    if source:
        folder = Path(work) / 'fonts'
        shutil.rmtree(folder, ignore_errors=True)
        try:
            adapter.run_logged([python, '-B', WONDER_SCRIPTS / 'extract_shared_fonts.py', '--keys', keys, *source,
                                '--output', folder], work, 'shared-fonts')
            return folder
        except ValueError as problem:
            if firmware:
                raise
            say(f'the card image gave no system fonts, the open-source ones go in: {str(problem).splitlines()[0]}')
    from tools.deps.open_fonts import open_fonts
    return open_fonts()


# --- the build --------------------------------------------------------------------------------------------------------

def command(python, given, cross, work, app):
    """build_jamboree.py's arguments; given: the game's extracted files and the fonts, or --from-work and the version."""
    return [python, SCRIPT, '--work', Path(work) / TREE, *given, '--spirv-cross-source', cross, '--output', app, '--replace',
            '--record-work', work]


def run_script(python, given, cross, work, app, env, *, total, first):
    adapter.relay(command(python, given, cross, work, app), total=total, names=STEP_NAMES, cwd=REPO,
                  env={**os.environ, **env, 'PYTHONDONTWRITEBYTECODE': '1'}, first=first)
    if not (app / 'Contents/Info.plist').is_file():
        raise ValueError(f'build_jamboree.py made no app at {app}')


def check_space(work):
    free = shutil.disk_usage(work).free / 2**30
    if free < NEEDS_GB:
        raise ValueError(f'needs about {NEEDS_GB} GB free for the work folder {work} ({free:.0f} GB free)')


def check_output(app):
    """An app already there is replaced only when it is this game's."""
    if app.exists() and (adapter.app_info(app) or {}).get('CFBundleIdentifier') != BUNDLE_ID:
        raise ValueError(f'{app} is not a {APP_NAME} app: choose another name with -o')


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game (NSP or XCI)', update_required=False,
                       update_help='the 2.3.0 update NSP (0100965017338800), required')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, TREE)
    args = p.parse_args(argv)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    game, keys, update = adapter.inputs(args)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE)
    check_output(out)
    made = extracted(work / 'input', stamp(game, update))
    shutil.rmtree(work / TREE, ignore_errors=True)   # the last build's products: build_jamboree.py starts from nothing
    if not made:
        check_space(work)
    with adapter.heartbeat():
        adapter.stage(1, STEPS, 'tools: the Python environment, opus, libvpx and the SPIRV-Cross sources')
        python = adapter.python_for(work, requirements=GAME / 'requirements.txt')
        env, cross = deps_env(), spirv_cross(work)
        adapter.stage(2, STEPS, 'data: extracting the 2.3.0 code and merging the game data (5.7 GB, a few minutes)')
        source = extract(python, game, update, keys, work)
        font_folder = fonts(python, game, keys, work, adapter.given(args.firmware), adapter.given(args.shared_fonts))
        run_script(python, ['--input', source, '--shared-fonts', font_folder], cross, work, out, env, total=STEPS, first=FIRST)
    shutil.rmtree(work / 'input', ignore_errors=True)   # the packed image in jamboree/ and the app hold it now
    say(f'Built: {out}')
    return out


def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files (it is this game's and the folder holds
    what its last build took from them), else why it cannot."""
    local = Path(work) / TREE / 'extracted/local'
    return adapter.app_blocker(app, APP_NAME, BUNDLE_ID, [
        *adapter.extracted_files(Path(work) / TREE, 'local', VERSION, MODULES, manifest=False),
        (local / 'nro/manifest.json', f'the game modules of {VERSION}')])


def update(app, work):
    """Every step of the build again from what the work folder holds (build_jamboree.py kept): what this checkout's code
    did not change stays as it is. Returns the app."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    steps = 1 + OWN_STEPS
    with adapter.heartbeat():
        adapter.stage(1, steps, 'tools: the Python environment, opus, libvpx and the SPIRV-Cross sources')
        python = adapter.python_for(work, requirements=GAME / 'requirements.txt')
        run_script(python, ['--from-work', VERSION], spirv_cross(work), work, app, deps_env(), total=steps, first=1)
    say(f'Built: {app}')
    return app


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
