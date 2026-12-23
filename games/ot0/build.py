#!/usr/bin/env python3
"""MNG Launcher's build of Octopath Traveler 0 (user 2026-12-01: "第一档 加入"): the launcher's arguments in,
scripts/build_ot0.py run, the app where the launcher asked for it.

    python3 games/ot0/build.py <game.xci|nsp> -k <prod.keys> --update <1.0.3, 1.0.4 or 1.0.5 update.nsp>
                                [--work <folder>] [-o <app>]

<game> is the base game (01005270232F2000, card image or NSP) and --update its 1.0.3, 1.0.4 or 1.0.5 update NSP
(01005270232F2800), whose code the app runs: build_ot0.py tells the three apart by their verified ExeFS hashes, never by
the file name, so --update is required and another update stops the build at that check. The game reads no system fonts:
a --firmware or --shared-fonts folder is left out (said so); add-ons are refused with the reason.

build_ot0.py runs its five steps as from the command line (each skipped when its verified output is there), writing only
in the work folder; its make app signs the app with its bundle ID as the designated requirement and records the work
folder in it (MNGWorkFolder). It writes the app into a folder it is given (--out), removing an app of that name first, so
the app is made in <name>.partial beside the one asked for (MNG Launcher never lists it) and takes its place only when it
is complete: a failed build leaves the installed app as it was. Its step lines are already the launcher's stage lines
('1/5 code: …'); tools/port_app/adapter.relay passes them on and keeps its ERROR line for the one build.py ends with.

Its express update (update_runtime.py) is the same five steps without the game files: build_ot0.py --from-work on the
work folder the app records, for the version the app is."""
import json
from pathlib import Path
import os
import shutil
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Octopath Traveler 0'          # tools/builder_jobs/repo.py GAMES['ot0'] (scripts/build_ot0.py APP_NAME)
BUNDLE_ID = 'org.macnativegames.ot0'      # Makefile app: CFBundleIdentifier
SCRIPT = GAME / 'scripts/build_ot0.py'
STEPS = 5                                    # build_ot0.py's steps ('i/5 <name>:', already the launcher's stage lines)
STEP_NAMES = {1: 'code', 2: 'data', 3: 'rewrite', 4: 'runtime', 5: 'app'}
FOLDERS = {'1.0.3': 'v103', '1.0.4': 'v104', '1.0.5': 'v105'}   # the versions it runs -> their folders in the work folder (scripts/versions.py)
NEEDS_UPDATE = (f'{APP_NAME} runs the code of its 1.0.3, 1.0.4 or 1.0.5 update (scripts/build_ot0.py): give that update '
                'NSP with --update')
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
NO_FONTS = f'{APP_NAME} reads no system fonts: the fonts folder given is left out'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def staging(out):
    """The folder build_ot0.py writes the new app into: beside out, named so the Launcher never takes it for an app
    (installed.usable lists *.app only)."""
    return out.with_name(f'{out.stem}.partial')


def put_in_place(new, out):
    """The complete new app at out, as Tears of the Kingdom's build_app.install_app puts it (bundle.install_app; user
    2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"): the installed .app folder stays, and so does every file the new
    app has unchanged (its GameData bundle among them: the image keeps its inode, so the runtime's record of its full
    hash still holds and the first start after a rebuild does not hash it again); the app's seal is checked once, and
    any error leaves the installed app as it was. A new folder in place of the old one was read again by macOS."""
    bundle.install_app(new, out, check=True)


def command(game, keys, work, folder, update, python=sys.executable):
    """build_ot0.py's arguments for these inputs: the app is <folder>/Octopath Traveler 0.app."""
    return [python, SCRIPT, '--game', game, '--update', update, '-k', keys, '--work', work, '--out', folder]


def make_app(cmd, out):
    """The app at out, made by build_ot0.py (cmd: its command, the folder it writes the app into being staging(out))."""
    folder = staging(out)
    if folder.exists():   # a build stopped before
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    try:
        adapter.relay(cmd, total=STEPS, names=STEP_NAMES, cwd=REPO, env=dict(os.environ))
        new = folder / f'{APP_NAME}.app'
        if not new.is_dir():
            raise ValueError(f'build_ot0.py made no {new.name} in {folder}')
        put_in_place(new, out)
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    bundle.register(out)
    say(f'Built: {out}')
    return out


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game (card image or NSP)', update_required=False,
                       update_help='the 1.0.3, 1.0.4 or 1.0.5 update NSP (01005270232F2800); required')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)   # accepted and left out: the game reads no system fonts
    adapter.add_output(p, APP_NAME, 'ot0')
    args = p.parse_args(argv)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    if args.firmware or args.shared_fonts:
        say(NO_FONTS)
    game, keys, update = adapter.inputs(args)
    out, work = adapter.output_and_work(args, game, APP_NAME, 'ot0')
    return make_app(command(game, keys, work, staging(out), update), out)


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.version_blocker(app, APP_NAME, BUNDLE_ID, FOLDERS, lambda folder, shown: adapter.extracted_files(
        work, folder, shown, json.loads((GAME / f'assets/expected-v{shown}.json').read_text())['exefs_sha256'], fonts=False))


def update(app, work):
    """The installed app made again from its work folder, without the game files."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    return make_app(adapter.from_work_command(SCRIPT, adapter.app_version(app), work, staging(app)), app)


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
