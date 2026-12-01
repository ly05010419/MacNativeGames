#!/usr/bin/env python3
"""MNG Launcher's build of Kirby and the Forgotten Land (user 2026-12-01: "加入 建议第一批"): the launcher's arguments in,
scripts/build_kirby.py run, the app where the launcher asked for it.

    python3 games/kirby/build.py <game.nsp|xci> -k <prod.keys> [--firmware <NCA folder> | --shared-fonts <fonts folder>]
                                 [--work <folder>] [-o <app>]

<game> is the base game 1.0.0 (01004D300C5AE000, NSP or XCI). build_kirby.py builds 1.0.0 only ("Updates are not
supported yet"), so --update and --dlc are refused with that reason rather than left out. Its six steps run as they
do from the command line (each skipped when its verified output is there) with the work folder and the app given; this
adapter gives them the launcher's stage lines (tools/port_app/adapter.relay), finds Xcode's Metal compiler for step 5
first (adapter.metal_env: the shaders are compiled into Metal libraries), and has scripts/package_native_app.py record the
work folder in the app (MNGWorkFolder, through build_kirby.py) and sign it with its bundle ID as the designated
requirement.

build_kirby.py refuses to write over an app (scripts/package_native_app.py require_new_output), so the app is made beside
the one asked for (<name>.partial.app, which MNG Launcher never lists) and takes its place only when it is complete; a
failed build leaves the installed app as it was. The game keeps its saves, shader cache and log in "Kirby Data" next to
the app (scripts/kirby_app_launcher.c), which a rebuild does not touch.

There is no update without the game files: update_runtime.py answers 'full' for this app (FULL_BUILD_ONLY), and a
rebuild with the game files reuses the work folder the app records."""
from pathlib import Path
import os
import shutil
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Kirby and the Forgotten Land'   # tools/builder_jobs/repo.py GAMES['kirby']
BUNDLE_ID = 'org.macnativegames.kirby'      # scripts/package_native_app.py BUNDLE_ID
SCRIPT = GAME / 'scripts/build_kirby.py'
STEPS = 6                                    # build_kirby.py's numbered steps
STEP_NAMES = {1: 'tools', 2: 'code', 3: 'data', 4: 'app', 5: 'shaders', 6: 'app'}   # for its lines without a name
NO_UPDATES = (f'{APP_NAME} builds 1.0.0 only: its updates are not supported yet (scripts/build_kirby.py); '
              'leave out --update')
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def staging(out):
    """Where the new app is made: beside out, named so the Launcher never takes it for an app (installed.usable)."""
    return out.with_name(f'{out.stem}.partial.app')


def put_in_place(new, out):
    """The complete new app at out; the one there before is moved aside first and deleted once the new one is in."""
    old = out.with_name(f'{out.name}.replaced-{os.getpid()}') if out.exists() else None
    if old:
        out.rename(old)
    try:
        new.rename(out)
    except OSError:
        if old:
            old.rename(out)
        raise
    if old:
        shutil.rmtree(old, ignore_errors=True)


def command(game, keys, work, app, firmware=None, shared_fonts=None, python=sys.executable):
    """build_kirby.py's arguments for these inputs."""
    cmd = [python, SCRIPT, '--game', game, '--keys', keys, '--work', work, '--out', app]
    if firmware:
        cmd += ['--firmware', firmware]
    elif shared_fonts:
        cmd += ['--shared-fonts', shared_fonts]
    return cmd


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game 1.0.0 (NSP or XCI)', update_required=False,
                       update_help='not accepted: Kirby and the Forgotten Land builds 1.0.0 only')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, 'kirby')
    args = p.parse_args(argv)
    if args.update:
        raise ValueError(NO_UPDATES)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, _ = adapter.inputs(args)
    out, work = adapter.output_and_work(args, game, APP_NAME, 'kirby')
    env = {**os.environ, **adapter.metal_env()}   # step 5 compiles every shader with xcrun metal
    new = staging(out)
    if new.exists():   # a build stopped before: package_native_app.py makes the app anew
        shutil.rmtree(new)
    cmd = command(game, keys, work, new, adapter.given(args.firmware), adapter.given(args.shared_fonts))
    adapter.relay(cmd, total=STEPS, names=STEP_NAMES, cwd=REPO, env=env)
    put_in_place(new, out)
    bundle.register(out)
    say(f'Built: {out}')
    return out


def no_update(app, work):
    """update_runtime.py never asks (FULL_BUILD_ONLY); `build.py --update-app` says why."""
    raise ValueError(f'{APP_NAME} has no update without its game files: build it again with them '
                     '(the work folder the app records is reused)')


def main(argv=None):
    return adapter.main(build, no_update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
