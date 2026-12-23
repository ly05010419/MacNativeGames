#!/usr/bin/env python3
"""MNG Launcher's build of Super Mario Bros. Wonder (user 2026-12-01: "加入 建议第一批"): the launcher's arguments in,
scripts/build_wonder.py run, the app where the launcher asked for it.

    python3 games/wonder/build.py <game.nsp|xci> -k <prod.keys> [--update <1.2.1 update.nsp>]
                                 [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the 1.0.0 base game (010015100B514000, NSP or XCI); with --update, its 1.2.1 update NSP
(010015100B514800), or a <game> that holds that update too (a card image of both), the app runs 1.2.1
(scripts/build_wonder.py: the code from the update, the RomFS of both merged). Another update given with --update stops the
build at its hash check; one inside <game> is said and left out, and the app runs 1.0.0.

build_wonder.py does the work in its own five steps, each skipped when its verified output is there: it copies this
folder into the work folder (<work>/wonder) and writes only there, signs the app with its bundle ID as the designated
requirement, records the work folder in it (MNGWorkFolder) and puts it in place of the app there before (install_app:
the .app folder stays, the game data bundle is kept when unchanged). This adapter gives it the launcher's arguments and
stage lines (tools/port_app/adapter.relay), and refuses add-ons, which it does not build, with the reason rather
than leaving them out.

Its express update (update_runtime.py) is the same five steps without the game files: build_wonder.py --from-work on the
work folder the app records, for the version the app is."""
import json
from pathlib import Path
import os
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Super Mario Bros. Wonder'   # tools/builder_jobs/repo.py GAMES['wonder'] (scripts/build_wonder.py APP_NAME)
BUNDLE_ID = 'org.macnativegames.wonder'   # scripts/build_wonder.py BUNDLE_ID
SCRIPT = GAME / 'scripts/build_wonder.py'
STEPS = 5                                    # build_wonder.py's numbered steps
STEP_NAMES = {1: 'tools', 2: 'code', 3: 'data', 4: 'app', 5: 'app'}   # for its lines without a name
FOLDERS = {'1.0.0': 'wonder', '1.2.1': 'wonder121'}   # the versions it runs -> their folders in the work folder (build_wonder.py VERSIONS)
TREE = 'wonder'   # <work>/wonder: the copy of this folder every step works in (build_wonder.py prepare_work)
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def command(game, keys, work, app, update=None, firmware=None, shared_fonts=None, python=sys.executable):
    """build_wonder.py's arguments for these inputs."""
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
    adapter.add_inputs(p, game_help='the 1.0.0 base game (NSP or XCI)', update_required=False,
                       update_help='optional: the 1.2.1 update NSP (010015100B514800), unless <game> holds it too; the app '
                                   'then runs 1.2.1')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, 'wonder')
    args = p.parse_args(argv)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, update = adapter.inputs(args)
    out, work = adapter.output_and_work(args, game, APP_NAME, 'wonder')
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
