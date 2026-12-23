#!/usr/bin/env python3
"""MNG Launcher's build of Persona 5 Royal (games/p5r): the launcher's arguments in, scripts/build_p5r.py and then
scripts/package_app.py run in the work folder's Python, the app where the launcher asked for it.

    python3 games/p5r/build.py <base 1.0.0.nsp|xci> -k <prod.keys> --update <1.0.2 update.nsp>
                               [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game 1.0.0 and --update its 1.0.2 update NSP (v65536): the app runs 1.0.2 only (assets/
expected-1.0.2.json: the code from the update, the RomFS of both merged), so --update is required. Two releases are
taken, told by the tickets of the NSPs (read without keys): the Asian / European 01004B10157F2000 (update
01004B10157F2800, the one the pins were made from) and the American 01005CA01580E000 (update 01005CA01580E800, the same
main, README.md); a swapped, foreign or mixed pair stops before any step. A card image has no tickets: its release is the
update's. The version is told by the hashes of what is extracted, never by the file name. Compressed packages (.nsz,
.xcz) and add-ons are refused with the reason. The game asks for no system font (app/launcher.c), so a --firmware or
--shared-fonts the launcher passes is not used.

The stages (tools/builder/progress.py: '[HH:MM:SS] i/6 <name>: …'); build_p5r.py prints steps 1–5, which
tools/port_app/adapter.relay passes on as stages, and skips each one whose checked output is already there:
  1/6 code     the work folder's Python with requirements.txt (adapter.python_for), opus and libvpx from tools/deps;
               the 1.0.2 ExeFS from the update, checked against the pins
  2/6 data     the merged RomFS (base + update, all six IVFC levels; 13.7 GB)
  3/6 rewrite  the ARM64 rewrite of main, subsdk0 and sdk, each checked against rewritten_sha256
  4/6 runtime  loader tables, the prebuilt shader translator (checked against its SHA-256), SPIRV-Cross at its pinned
               commit and the runtime (make; DEVELOPER_DIR as xcode-select names it: nothing is compiled for Metal)
  5/6 icon     the icon of the game's control data; no shader seed (the Mac app carries none; the iPhone / iPad seed
               tool is still to be written, README.md)
  6/6 app      scripts/package_app.py: assembled as <name>.app.partial beside the app, which it replaces only when
               complete; signed with -r=designated => identifier "org.macnativegames.p5r"; records MNGSourceRepo,
               MNGWorkFolder and MNGBuildPython (the work folder's Python)
Everything is written in the work folder and the app; this folder is only read (no bytecode either). The game keeps its
saves, shader cache and log in ~/Library/Application Support/MacNativeGames/P5R (app/launcher.c), which a rebuild does
not touch. Its express update (update_runtime.py) is the same six stages without the game files, on the work folder the app
records (build_p5r.py --from-work)."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Persona 5 Royal'             # scripts/package_app.py NAME
BUNDLE_ID = 'org.macnativegames.p5r'     # scripts/package_app.py BUNDLE_ID (the runtime's own is p5r-native)
EXPECTED = json.loads((GAME / 'assets/expected-1.0.2.json').read_text())
FOLDERS = {EXPECTED['version']: 'local'}   # the version it runs -> its folder in the work folder (scripts/prepare_runtime.py VERSION)
TREE = 'p5r'                             # build_app.default_work's game name: MacNativeGames-work/p5r
BUILD_SCRIPT = GAME / 'scripts/build_p5r.py'
PACKAGE_SCRIPT = GAME / 'scripts/package_app.py'
STEPS = 6
STEP_NAMES = {1: 'code', 2: 'data', 3: 'rewrite', 4: 'runtime', 5: 'icon', 6: 'app'}
DEPS = ('opus', 'libvpx')                # the Makefile's OPUS_PREFIX, VPX_PREFIX (tools/deps)
# base title: (release, update title)
RELEASES = {'01004B10157F2000': ('Asia / Europe', '01004B10157F2800'),
            '01005CA01580E000': ('America', '01005CA01580E800')}
UPDATES = {update: base for base, (_, update) in RELEASES.items()}
PINNED = '01004B10157F2000'              # assets/expected-1.0.2.json title_id
ROMFS_GB, APP_GB = 13.7, 1.0
NEEDS_UPDATE = ('Persona 5 Royal is built as 1.0.2 (assets/expected-1.0.2.json): give its 1.0.2 update NSP '
                '(01004B10157F2800, or the American 01005CA01580E800) with --update')
NO_ADDONS = 'Persona 5 Royal takes no add-on packages: leave out --dlc'
NO_COMPRESSED = ('{name}: compressed packages (.nsz, .xcz) are not read by this build: decompress it to an .nsp / .xci '
                 'first')
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter  # noqa: E402  MNG Launcher's side every port's build.py shares


def say(message):
    """A line MNG Launcher reads: with the time, so 'i/N name: …' is a stage (tools/builder/progress.py _TIMESTAMPED)."""
    adapter.say(time.strftime('[%H:%M:%S] ') + message)


@contextmanager
def heartbeat(every=60):
    """'   ... still running (N min)' once a minute while a long step runs (tools/builder/progress.py _HEARTBEAT)."""
    done, start = threading.Event(), time.time()

    def beat():
        while not done.wait(every):
            adapter.say(f'   ... still running ({(time.time() - start) / 60:.0f} min)')
    threading.Thread(target=beat, daemon=True).start()
    try:
        yield
    finally:
        done.set()


# --- the inputs -------------------------------------------------------------------------------------------------------

def tickets(path):
    import build_app
    return build_app.ticket_title_ids(path)


def suffix_ok(path, allowed, what):
    kind = path.suffix.lower()
    if kind in ('.nsz', '.xcz'):
        raise ValueError(NO_COMPRESSED.format(name=path.name))
    if kind not in allowed:
        raise ValueError(f'{path.name}: expected {what} ({" or ".join(allowed)})')


def release(game, update):
    """The base title of these two files, from their tickets; a swapped, foreign or mixed pair is refused."""
    base_titles, update_titles = tickets(game), tickets(update)
    if any(t in UPDATES for t in base_titles):
        raise ValueError(f'{game.name} is the 1.0.2 update of Persona 5 Royal, not the base game: give it with --update '
                         'and the base game as the first file')
    if any(t in RELEASES for t in update_titles):
        raise ValueError(f'{update.name} is the base game of Persona 5 Royal, not its update: give it as the first file '
                         'and the 1.0.2 update with --update')
    mine = [t for t in base_titles if t in RELEASES]
    if base_titles and not mine:
        raise ValueError(f'{game.name} is not Persona 5 Royal (01004B10157F2000 or 01005CA01580E000): its tickets name '
                         f'{", ".join(base_titles)}')
    theirs = [UPDATES[t] for t in update_titles if t in UPDATES]
    if update_titles and not theirs:
        raise ValueError(f'{update.name} is not a Persona 5 Royal update (01004B10157F2800 or 01005CA01580E800): its '
                         f'tickets name {", ".join(update_titles)}')
    if mine and theirs and mine[0] != theirs[0]:
        raise ValueError(f'{game.name} is the {RELEASES[mine[0]][0]} release and {update.name} the update of the '
                         f'{RELEASES[theirs[0]][0]} one: give the update of the same release')
    # no tickets on either (a card image with an update NSP without tickets): the release the pins were made from;
    # extract_exefs.py and merge_romfs.py stop on another title
    return (mine or theirs or [PINNED])[0]


def free_gb(path):
    path = Path(path)
    while not path.exists():
        path = path.parent
    return shutil.disk_usage(path).free / 2**30


def check_space(work, out):
    """The RomFS (13.7 GB) in the work folder; the app clones it on the same volume and copies it to another one."""
    made = (work / 'extracted/local/romfs/index.json').is_file()
    need = 2 + (0 if made else ROMFS_GB + 1)
    if free_gb(work) < need:
        raise ValueError(f'needs about {need:.0f} GB free for the work folder {work} ({free_gb(work):.0f} GB free)')
    probe = out.parent
    while not probe.exists():
        probe = probe.parent
    if os.stat(probe).st_dev != os.stat(work).st_dev and free_gb(probe) < ROMFS_GB + APP_GB:
        raise ValueError(f'needs about {ROMFS_GB + APP_GB:.0f} GB free next to the app {out} ({free_gb(probe):.0f} GB free)')


# --- the steps --------------------------------------------------------------------------------------------------------

def python_env(work):
    """<work>/venv with requirements.txt (cryptography, lz4, capstone: all in the Launcher's offline store)."""
    return adapter.python_for(work, requirements=GAME / 'requirements.txt')


def deps_env():
    """OPUS_PREFIX and VPX_PREFIX: tools/deps makes them once per Mac from pinned sources (the Launcher carries them built)."""
    from tools.deps import DepsError, env
    try:
        return env(*DEPS)
    except DepsError as e:
        raise ValueError(str(e)) from None


def toolchain():
    if subprocess.run(['xcrun', '--find', 'clang'], capture_output=True).returncode:
        raise ValueError('the Xcode command line tools are missing: xcode-select --install')


def build_command(python, game, keys, update, title, work):
    """No bytecode is written: PYTHONDONTWRITEBYTECODE (a -B here would be the tool relay names)."""
    return [python, BUILD_SCRIPT, '--work', work, '--base', game, '--update', update, '--keys', keys,
            '--title', title, '--update-title', RELEASES[title][1]]


def update_command(python, shown, work):
    return [python, BUILD_SCRIPT, '--from-work', shown, '--work', work]


def package_command(python, work, out):
    return [python, PACKAGE_SCRIPT, '--work', work, '--output', out, '--record-work', work]


def make_app(out, work, command_for):
    """The app at out: build_p5r.py's steps (command_for(python): its command), then package_app.py."""
    check_space(work, out)
    started = time.time()
    say(f'1/{STEPS} code: the Python environment, opus and libvpx')
    toolchain()
    python = python_env(work)
    env = {**os.environ, **deps_env(), 'PYTHONDONTWRITEBYTECODE': '1'}
    with heartbeat():
        adapter.relay(command_for(python), total=STEPS, names=STEP_NAMES, cwd=work, env=env)
        say(f'6/{STEPS} app: packing the app (the RomFS is cloned on the same volume)')
        adapter.relay(package_command(python, work, out), total=STEPS, names=STEP_NAMES, cwd=work, env=env)
    if not (out / 'Contents/Info.plist').is_file():
        raise ValueError(f'package_app.py made no app at {out}')
    say(f'6/{STEPS} app: {out}')
    adapter.say(f'Built: {out} in {(time.time() - started) / 60:.0f} min. It carries the game: the work folder {work} '
                'is needed again only to update or rebuild it.')
    return out


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game 1.0.0 (01004B10157F2000 or 01005CA01580E000; NSP or card image)',
                       update_required=False, update_help='the 1.0.2 update NSP (v65536); required')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, TREE)
    args = p.parse_args(argv)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, update = adapter.inputs(args)
    suffix_ok(game, ('.nsp', '.xci'), 'the base game')
    suffix_ok(update, ('.nsp',), 'the 1.0.2 update')
    title = release(game, update)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE)
    if args.firmware or args.shared_fonts:
        say('the game asks for no system font: the fonts given are not used')
    say(f'Persona 5 Royal 1.0.2, {RELEASES[title][0]} release ({title}); work folder {work}')
    return make_app(out, work, lambda python: build_command(python, game, keys, update, title, work))


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.version_blocker(app, APP_NAME, BUNDLE_ID, FOLDERS, lambda folder, shown: adapter.extracted_files(
        work, folder, shown, EXPECTED['exefs_sha256'], fonts=False, manifest=False))


def update(app, work):
    """The installed app made again from its work folder, without the game files."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    shown = adapter.app_version(app)
    say(f'{APP_NAME} {shown}; work folder {work}')
    return make_app(app, work, lambda python: update_command(python, shown, work))


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
