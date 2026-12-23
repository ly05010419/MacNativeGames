#!/usr/bin/env python3
"""MNG Launcher's build of Mario vs. Donkey Kong (user 2026-12-01: "加入 建议第一批"): the launcher's arguments in,
scripts/build_mvdk.py run, the app where the launcher asked for it.

    python3 games/mvdk/build.py <game.nsp|xci> -k <prod.keys> --update <1.0.1 update.nsp>
                                 [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game (0100B99019412000, NSP or XCI) and --update its 1.0.1 update NSP (0100B99019412800): the
app runs 1.0.1 only (scripts/build_mvdk.py: the code from the update, the RomFS of both merged), so --update is
required; without it the build stops here with that reason.

build_mvdk.py does the work in its own five steps, each skipped when its verified output is there: it copies this
folder into the work folder (<work>/mvdk) and writes only there, signs the app with its bundle ID as the designated
requirement, records the work folder in it (MNGWorkFolder) and puts it in place of the app there before (install_app:
the .app folder stays, the game data bundle is kept when unchanged). This adapter gives it the launcher's arguments and
stage lines (tools/port_app/adapter.relay), and refuses what it does not build (a build without the 1.0.1 update,
add-ons) with the reason rather than leaving it out.

Its express update (update_runtime.py) is the same five steps without the game files: build_mvdk.py --from-work on the
work folder the app records, for the version the app is."""
import json
from pathlib import Path
import os
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Mario vs. Donkey Kong'   # tools/builder_jobs/repo.py GAMES['mvdk'] (scripts/build_mvdk.py APP_NAME)
BUNDLE_ID = 'org.macnativegames.mvdk'   # scripts/build_mvdk.py BUNDLE_ID
SCRIPT = GAME / 'scripts/build_mvdk.py'
STEPS = 5                                    # build_mvdk.py's numbered steps
STEP_NAMES = {1: 'tools', 2: 'code', 3: 'data', 4: 'app', 5: 'app'}   # for its lines without a name
NEEDS_UPDATE = (f'{APP_NAME} is built as 1.0.1 (scripts/build_mvdk.py): give its 1.0.1 update NSP with --update')
FOLDERS = {'1.0.1': 'mvdk101'}   # the version it runs -> its folder in the work folder (build_mvdk.py VERSIONS)
TREE = 'mvdk'   # <work>/mvdk: the copy of this folder every step works in (build_mvdk.py prepare_work)
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def command(game, keys, work, app, update=None, firmware=None, shared_fonts=None, python=sys.executable):
    """build_mvdk.py's arguments for these inputs."""
    cmd = [python, SCRIPT, '--game', game, '--keys', keys, '--work', work, '--out', app]
    if update:
        cmd += ['--update', update]
    if firmware:
        cmd += ['--firmware', firmware]
    elif shared_fonts:
        cmd += ['--shared-fonts', shared_fonts]
    return cmd


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game (NSP or XCI)', update_required=False,
                       update_help='the 1.0.1 update NSP (0100B99019412800); required')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, 'mvdk')
    args = p.parse_args(argv)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, update = adapter.inputs(args)
    out, work = adapter.output_and_work(args, game, APP_NAME, 'mvdk')
    cmd = command(game, keys, work, out, update, adapter.given(args.firmware), adapter.given(args.shared_fonts))
    adapter.relay(cmd, total=STEPS, names=STEP_NAMES, cwd=REPO, env=dict(os.environ))
    say(f'Built: {out}')
    return out


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.version_blocker(app, APP_NAME, BUNDLE_ID, FOLDERS, lambda folder, shown: adapter.extracted_files(
        Path(work) / TREE, folder, shown, json.loads((GAME / f'assets/expected-v{shown}.json').read_text())['exefs_sha256']))


def update(app, work):
    """The installed app made again from its work folder, without the game files."""
    return adapter.from_work(SCRIPT, app, work, blocker=blocker, total=STEPS, names=STEP_NAMES)


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
