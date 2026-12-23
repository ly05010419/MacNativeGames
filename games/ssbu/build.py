#!/usr/bin/env python3
"""MNG Launcher's build of Super Smash Bros. Ultimate (user 2026-12-01: "第一档 加入"): the launcher's arguments in,
scripts/build_ssbu.py run, the app where the launcher asked for it.

    python3 games/ssbu/build.py <game.xci|nsp> -k <prod.keys> --update <13.0.2 or 13.0.5 update.nsp> [--dlc <DLC.nsp> ...]
                                 [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the 1.0.0 base game (01006A800016E000: the card image, or the base NSP with fonts) and --update its 13.0.2 or
13.0.5 update NSP (01006A800016E800), whose code the app runs; build_ssbu.py tells the two apart by their verified ExeFS
hashes, never by the file name, so --update is required and another update stops the build at that check.

build_ssbu.py does the work in its own seven steps, each skipped when its verified output is there; it writes only in the
work folder (make WORK=), signs the app with its bundle ID as the designated requirement, records the work folder in it
(MNGWorkFolder) and puts it in place of the app there before (install_app: the .app folder stays, the signed game data
bundle is kept when unchanged). Its --dlc takes one folder of DLC NSPs while the launcher passes each add-on file: they
are linked into <work>/dlc-input (made anew for each build, so build_ssbu.py's record of what it read keeps one path), and a
build without add-ons keeps the list read before. This adapter gives build_ssbu.py the launcher's arguments and stage
lines (tools/port_app/adapter.relay).

Its express update (update_runtime.py) is the same seven steps without the game files: build_ssbu.py --from-work on the
work folder the app records, for the version the app is. The add-ons read before stay."""
import json
from pathlib import Path
import os
import shutil
import sys

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Super Smash Bros. Ultimate'   # tools/builder_jobs/repo.py GAMES['ssbu'] (scripts/build_ssbu.py APP_NAME)
BUNDLE_ID = 'org.macnativegames.ssbu'     # scripts/build_ssbu.py BUNDLE_ID
SCRIPT = GAME / 'scripts/build_ssbu.py'
STEPS = 7                                    # build_ssbu.py's numbered steps
STEP_NAMES = {1: 'tools', 2: 'code', 3: 'code', 4: 'data', 5: 'shaders', 6: 'app', 7: 'app'}   # for its lines without a name
FOLDERS = {'13.0.2': 'v1302', '13.0.5': 'v1305'}   # the versions it runs -> their folders in the work folder (build_ssbu.py VERSIONS)
DLC_INPUT = 'dlc-input'                      # <work>/dlc-input: the add-on files given, linked into one folder
NEEDS_UPDATE = (f'{APP_NAME} runs the code of its 13.0.2 or 13.0.5 update (scripts/build_ssbu.py): give that update NSP '
                'with --update')
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def dlc_folder(work, files):
    """<work>/dlc-input holding a link to each add-on NSP given (build_ssbu.py --dlc reads every *.nsp of one folder), or
    None without add-ons. Made anew for each build; two files of the same name are refused rather than one left out."""
    if not files:
        return None
    folder = Path(work) / DLC_INPUT
    if folder.is_symlink() or folder.is_file():
        folder.unlink()
    elif folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    for path in files:
        if path.suffix.lower() != '.nsp':
            raise ValueError(f'{path.name}: {APP_NAME}\'s add-ons are NSP files')
        link = folder / f'{path.stem}.nsp'   # build_ssbu.py looks for *.nsp
        if link.is_symlink():
            raise ValueError(f'two add-on files are named {path.name}: give each add-on once')
        link.symlink_to(path)
    return folder


def command(game, keys, work, app, update, firmware=None, shared_fonts=None, dlc=None, python=sys.executable):
    """build_ssbu.py's arguments for these inputs."""
    cmd = [python, SCRIPT, '--game', game, '--update', update, '--keys', keys, '--work', work, '--out', app]
    if firmware:
        cmd += ['--firmware', firmware]
    elif shared_fonts:
        cmd += ['--shared-fonts', shared_fonts]
    if dlc:
        cmd += ['--dlc', dlc]
    return cmd


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the 1.0.0 base game (the card image, or the base NSP with fonts)', update_required=False,
                       update_help='the 13.0.2 or 13.0.5 update NSP (01006A800016E800); required')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='an add-on NSP you own (repeatable)')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, 'ssbu')
    args = p.parse_args(argv)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    game, keys, update = adapter.inputs(args)
    dlc = [adapter.given(d) for d in args.dlc]
    for path in dlc:
        if not path.is_file():
            raise ValueError(f'no such file: {path}')
        if path.suffix.lower() != '.nsp':
            raise ValueError(f'{path.name}: {APP_NAME}\'s add-ons are NSP files')
    out, work = adapter.output_and_work(args, game, APP_NAME, 'ssbu')
    cmd = command(game, keys, work, out, update, adapter.given(args.firmware), adapter.given(args.shared_fonts),
                  dlc_folder(work, dlc))
    adapter.relay(cmd, total=STEPS, names=STEP_NAMES, cwd=REPO, env=dict(os.environ))
    say(f'Built: {out}')
    return out


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.version_blocker(app, APP_NAME, BUNDLE_ID, FOLDERS, lambda folder, shown: adapter.extracted_files(
        work, folder, shown, json.loads((GAME / f'assets/expected-v{shown}.json').read_text())['exefs_sha256']))


def update(app, work):
    """The installed app made again from its work folder, without the game files."""
    return adapter.from_work(SCRIPT, app, work, blocker=blocker, total=STEPS, names=STEP_NAMES)


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
