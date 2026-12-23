#!/usr/bin/env python3
"""MNG Launcher's build of Ori and the Blind Forest: Definitive Edition (user 2026-12-01: "第一档 加入"): the launcher's
arguments in, scripts/build_ori.py run in a copy of this folder in the work folder, the app where the launcher asked for it.

    python3 games/ori/build.py <game.xci|nsp> -k <prod.keys> [--update <1.0.1 update.nsp>]
                                [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game (010061D00DB74000): a card image that holds the 1.0.1 update, or the base game with its 1.0.1
update NSP as --update; build_ori.py checks the 1.0.1 code by its hashes (assets/expected-v101.json), so another update
stops the build there. An NSP holds no system fonts: --firmware, or a verified --shared-fonts folder (MNG Launcher's
open-source fonts among them). Add-ons are refused with the reason.

build_ori.py has no work folder of its own: it writes its Python environment (.venv), the extracted and rewritten game
(extracted/, rewritten/), the runtime (build/) and the tools make fetches (tooling/) into the folder it is in. So this
adapter copies this folder into <work>/ori first (rsync by content, those folders left as the last build made them, as
games/wonder/scripts/build_wonder.py does) and runs the copy there; the checkout stays clean and a rebuild reuses every
finished step. The Makefile finds opus and libvpx through ../../tools/deps, which the copy has not, so their prefixes come
from tools/deps here (OPUS_PREFIX, VPX_PREFIX). build_ori.py writes the app into a folder (--out), deleting an app of
that name first: it is made in <name>.partial beside the one asked for (MNG Launcher never lists it) and takes its place
only when complete. It signs the app with its bundle ID as the designated requirement and records the work folder, the
checkout and this Python in it (MNGWorkFolder, MNGSourceRepo, MNGBuildPython: --record-*). Its step lines are already the
launcher's stage lines ('1/4 code: …'), which tools/port_app/adapter.relay passes on.

Its express update (update_runtime.py) is the same four steps without the game files: build_ori.py --from-work in the copy
in the work folder the app records."""
import json
from pathlib import Path
import os
import shutil
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Ori and the Blind Forest'     # tools/builder_jobs/repo.py GAMES['ori'] (scripts/build_ori.py APP_NAME)
BUNDLE_ID = 'org.macnativegames.ori'      # scripts/build_ori.py BUNDLE_ID
VERSION, EXPECTED = 'v101', json.loads((GAME / 'assets/expected-v101.json').read_text())   # build_ori.py V, EXPECTED
SCRIPT = 'scripts/build_ori.py'           # run in the copy (<work>/ori)
STEPS = 4                                    # build_ori.py's steps ('i/4 <name>:', already the launcher's stage lines)
STEP_NAMES = {1: 'code', 2: 'data', 3: 'runtime', 4: 'app'}
TREE = 'ori'                                 # <work>/ori: the copy build_ori.py runs in
# what the copy keeps from the last build instead of taking it from the checkout: build_ori.py's outputs (its .gitignore)
GENERATED = ('.venv', 'extracted', 'rewritten', 'build', 'tooling', 'analysis', 'work', 'user-data', 'local.mk')
DEPS = ('opus', 'libvpx')                    # the Makefile's OPUS_PREFIX, VPX_PREFIX (tools/deps)
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def copy_tree(work, source=GAME):
    """<work>/ori: this folder, files compared by content (a changed one gets the time of this copy, so make rebuilds
    what changed; one removed here is removed there), build_ori.py's outputs left as they are."""
    tree = Path(work) / TREE
    tree.mkdir(parents=True, exist_ok=True)
    excludes = [f'--exclude=/{name}' for name in GENERATED]
    adapter.run_logged(['rsync', '-rlpD', '--checksum', '--delete', '--exclude=__pycache__', '--exclude=*.app/', *excludes,
                        f'{source}/', f'{tree}/'], work, 'sources')
    adapter.resolve_outside_links(source, tree, skip=GENERATED)   # runtime/movie_pace.h -> shared/: dangling in the copy
    return tree


def deps_env():
    """OPUS_PREFIX and VPX_PREFIX: tools/deps makes them once per Mac from pinned sources (no Homebrew)."""
    from tools.deps import DepsError, env
    try:
        return env(*DEPS)
    except DepsError as e:
        raise ValueError(str(e)) from None


def staging(out):
    """The folder build_ori.py writes the new app into: beside out, named so the Launcher never takes it for an app."""
    return out.with_name(f'{out.stem}.partial')


def put_in_place(new, out):
    """The complete new app at out, as Tears of the Kingdom's build_app.install_app puts it (bundle.install_app; user
    2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"): the installed .app folder stays, and so does every file the new
    app has unchanged (its GameData bundle among them: the image keeps its inode, so the runtime's record of its full
    hash still holds and the first start after a rebuild does not hash it again); the app's seal is checked once, and
    any error leaves the installed app as it was. A new folder in place of the old one was read again by macOS."""
    bundle.install_app(new, out, check=True)


def recorded(work, python):
    """What the app says made it (build_ori.py update_record): the checkout, the work folder and the Python of the build."""
    return ['--record-repo', REPO, '--record-work', work, '--record-python', python]


def command(tree, game, keys, work, folder, update=None, firmware=None, shared_fonts=None, python=sys.executable):
    """build_ori.py's arguments for these inputs: the app is <folder>/Ori and the Blind Forest.app."""
    cmd = [python, tree / SCRIPT, '--game', game, '-k', keys, '--out', folder, *recorded(work, python)]
    if update:
        cmd += ['--update', update]
    if firmware:
        cmd += ['--firmware', firmware]
    elif shared_fonts:
        cmd += ['--shared-fonts', shared_fonts]
    return cmd


def make_app(out, work, command_for):
    """The app at out, made by build_ori.py in the copy of this folder in the work folder. command_for(tree, folder): its
    command, given that copy and the folder it writes the app into."""
    env = {**os.environ, **deps_env(), 'PYTHONDONTWRITEBYTECODE': '1'}
    say(f'1/{STEPS} code: copying the sources into {work / TREE}')
    tree = copy_tree(work)
    folder = staging(out)
    if folder.exists():   # a build stopped before
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    try:
        adapter.relay(command_for(tree, folder), total=STEPS, names=STEP_NAMES, cwd=tree, env=env)
        new = folder / f'{APP_NAME}.app'
        if not new.is_dir():
            raise ValueError(f'build_ori.py made no {new.name} in {folder}')
        put_in_place(new, out)
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    bundle.register(out)
    say(f'Built: {out}')
    return out


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game: a card image holding 1.0.1, or the base NSP with --update',
                       update_required=False, update_help='the 1.0.1 update NSP, when the game file does not hold it')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, 'ori')
    args = p.parse_args(argv)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, update = adapter.inputs(args)
    firmware, shared_fonts = adapter.given(args.firmware), adapter.given(args.shared_fonts)
    if not firmware and not shared_fonts and game.suffix.lower() != '.xci':   # build_ori.py says the same, after its venv
        raise ValueError('an NSP holds no system fonts: give --firmware <unpacked firmware NCA folder> or --shared-fonts '
                         '<a verified font folder>')
    out, work = adapter.output_and_work(args, game, APP_NAME, 'ori')
    return make_app(out, work, lambda tree, folder: command(tree, game, keys, work, folder, update, firmware, shared_fonts))


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.app_blocker(app, APP_NAME, BUNDLE_ID, adapter.extracted_files(
        Path(work) / TREE, VERSION, EXPECTED['version'], EXPECTED['exefs']))


def update(app, work):
    """The installed app made again from its work folder, without the game files."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    return make_app(app, work, lambda tree, folder: [
        sys.executable, tree / SCRIPT, '--from-work', EXPECTED['version'], '--out', folder, *recorded(work, sys.executable)])


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
