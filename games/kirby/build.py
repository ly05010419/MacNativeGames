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

scripts/package_native_app.py assembles the app beside the one asked for (<name>.app.partial, which MNG Launcher never
lists) and puts it in place only when it is complete, keeping the installed .app folder and its unchanged files
(tools/port_app/bundle.staged, as Tears of the Kingdom's build_app.install_app); a failed build leaves the installed app
as it was. The game keeps its saves, shader cache and log in "Kirby Data" next to the app (scripts/kirby_app_launcher.c),
which a rebuild does not touch.

The update an installed app gets without game files (update_runtime.py, as Mario Kart 8 Deluxe's and Odyssey's;
user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！") is blocker(app, work) and update(app, work):
build_kirby.py --update checks what the full build extracted and rewrote against the pins again (by the digests it
recorded, so the RomFS is not read again), makes the runtime again from this checkout, brings the shaders up to the
shader list and packs the app again."""
from pathlib import Path
import json
import os
import re
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Kirby and the Forgotten Land'   # tools/builder_jobs/repo.py GAMES['kirby']
BUNDLE_ID = 'org.macnativegames.kirby'      # scripts/package_native_app.py BUNDLE_ID
SCRIPT = GAME / 'scripts/build_kirby.py'
STEPS = 6                                    # build_kirby.py's numbered steps
STEP_NAMES = {1: 'tools', 2: 'code', 3: 'data', 4: 'app', 5: 'shaders', 6: 'app'}   # for its lines without a name
MODULES = ('subsdk0', 'sdk', 'main')   # build_kirby.py MODULES
NO_UPDATES = (f'{APP_NAME} builds 1.0.0 only: its updates are not supported yet (scripts/build_kirby.py); '
              'leave out --update')
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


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
    cmd = command(game, keys, work, out, adapter.given(args.firmware), adapter.given(args.shared_fonts))
    adapter.relay(cmd, total=STEPS, names=STEP_NAMES, cwd=REPO, env=env)
    bundle.register(out)
    say(f'Built: {out}')
    return out


# --- MNG Launcher's update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be updated from the work folder without the game files, else why a full build is needed."""
    work = Path(work)
    info = adapter.app_info(app)
    if info is None:
        return f'the app has no readable Info.plist: {adapter.FULL_BUILD}'
    if info.get('CFBundleIdentifier') != BUNDLE_ID:
        return f'not a {APP_NAME} app MNG Launcher built: {adapter.FULL_BUILD}'
    needed = [(work / '.venv/bin/python', 'build Python'), (work / 'build/kirby-native', 'earlier build'),
              (work / 'src/SPIRV-Cross/main.cpp', 'SPIRV-Cross sources'),
              *((work / f'extracted/exefs/{m}', 'program modules') for m in ('rtld', *MODULES)),
              *((work / f'rewritten/{m}.patched.bin', 'rewritten code') for m in MODULES),
              (work / 'romfs/romfs.bin', 'game data (RomFS)'), (work / 'romfs/runtime-index.bin', 'game data index'),
              (work / 'fonts/manifest.json', 'system fonts')]
    missing = adapter.first_missing(needed)
    if missing:
        return missing
    seed = work / 'build/shader-seed/seed-manifest.json'
    if seed.is_file():
        try:
            chain = json.loads(seed.read_text()).get('chain')
        except (OSError, ValueError, AttributeError):
            chain = None
        if chain != runtime_chain():
            return (f'the shader translation chain changed since the seed was made ({chain} → {runtime_chain()}): all '
                    f'27,000 shaders are translated again: {adapter.FULL_BUILD}')
    return ''


def update(app, work):
    """build_kirby.py --update in the Launcher's Python, as build() runs build_kirby.py (it runs its tools in the work
    folder's .venv itself)."""
    app, work = Path(app).resolve(), Path(work).resolve()
    adapter.checked_work(work, app)
    problem = blocker(app, work)
    if problem:
        raise ValueError(problem)
    env = {**os.environ, **adapter.metal_env()}   # a grown shader list's new shaders are compiled with xcrun metal
    adapter.relay([sys.executable, SCRIPT, '--update', '--work', work, '--out', app], total=STEPS, names=STEP_NAMES,
                  cwd=REPO, env=env)
    bundle.register(app)
    say(f'Built: {app}')
    return None


def runtime_chain():
    """The translation chain the runtime reads (its dmsh_chain.h), which a seed must be made for."""
    text = (GAME / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"', text).group(1)


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
