#!/usr/bin/env python3
"""MNG Launcher's build of Mario Kart 8 Deluxe (games/mk8dx): the launcher's arguments in, scripts/build_mk8dx.py and then
scripts/package_app.py run in the work folder's Python, the app where the launcher asked for it.

    python3 games/mk8dx/build.py <base v0.nsp|xci> -k <prod.keys> --update <4.0.1 update.nsp> --firmware <NCA folder>
                                 [--dlc <add-on NSP> ...] [--shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game (v0) and --update its 4.0.1 update NSP (v1507328): the app runs 4.0.1 only (assets/
expected-4.0.1.json: the code from the update, the RomFS of both merged), so --update is required. The game cannot start
without the console's Mii parts (runtime/mii_model.c), which come from the player's firmware, so --firmware is required
until the work folder has them; a --shared-fonts folder serves the system fonts only. --dlc takes the Booster Course Pass
(0100152000023001; two copies of it are read once). The files are told apart by their tickets (read without keys): a
swapped or foreign file stops before any step; the version is told by the hashes of what is extracted, never by a file
name. Compressed packages (.nsz, .xcz) are refused with the reason.

The stages (tools/builder/progress.py: '[HH:MM:SS] i/9 <name>: …'); build_mk8dx.py prints steps 1–8, which
tools/port_app/adapter.relay passes on as stages, and skips each one whose checked output is already there:
  1/9 code      the work folder's Python with requirements.txt (adapter.python_for), opus and libvpx from tools/deps;
                the 4.0.1 ExeFS from the update, checked against the pins
  2/9 data      the merged RomFS (base + update, all six IVFC levels; 12.1 GB), checked against its pins
  3/9 addons    the add-on content given, checked against assets/expected-dlc.json
  4/9 firmware  the Mii parts and the six system fonts from the firmware
  5/9 rewrite   the ARM64 rewrite of main, sdk and subsdk0, each checked against rewritten_sha256
  6/9 runtime   loader tables, the prebuilt shader translator (checked against its SHA-256), spirv-cross (the release's,
                else SPIRV-Cross at its pinned commit) and the runtime (make)
  7/9 shaders   the whole-game shader seed (about 20 minutes) and its Metal libraries, compiled ahead with Xcode's Metal
                compiler when it is installed (without it the game compiles a library when first shown)
  8/9 icon      the icon of the game's control data
  9/9 app       scripts/package_app.py: assembled as <name>.app.partial beside the app, which it replaces only when
                complete; signed with -r=designated => identifier "org.macnativegames.mk8dx"; records MNGSourceRepo,
                MNGWorkFolder and MNGBuildPython (the work folder's Python)
Everything is written in the work folder and the app; this folder is only read (no bytecode either). The game keeps its
saves, shader cache and log in ~/Library/Application Support/MacNativeGames/MK8DX (app/launcher.c), which a rebuild does
not touch.

The update an installed app gets without game files (update_runtime.py) is blocker(app, work) and update(app, work):
what the runtime is built from checked against the pins again, the runtime made again (build_mk8dx.py --runtime-only)
and the app packed again; the seed, the libraries, the game data and the add-ons are the work folder's. A shader list
grown since the seed was made (its shader_list_sha256) has its new bind states translated and compiled in that update
(step 7), the rest of the seed reused, as Tears of the Kingdom's express update translates a grown list's new shaders."""
from contextlib import contextmanager
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Mario Kart 8 Deluxe'           # scripts/package_app.py NAME; tools/builder_jobs/repo.py GAMES['mk8dx']
BUNDLE_ID = 'org.macnativegames.mk8dx'     # scripts/package_app.py BUNDLE_ID (the runtime's own is mk8dx-native)
TREE = 'mk8dx'                             # build_app.default_work's game name: MacNativeGames-work/mk8dx
BUILD_SCRIPT = GAME / 'scripts/build_mk8dx.py'
PACKAGE_SCRIPT = GAME / 'scripts/package_app.py'
STEPS = 9
STEP_NAMES = {1: 'code', 2: 'data', 3: 'addons', 4: 'firmware', 5: 'rewrite', 6: 'runtime', 7: 'shaders', 8: 'icon',
              9: 'app'}
DEPS = ('opus', 'libvpx')                  # the Makefile's OPUS_PREFIX, VPX_PREFIX (tools/deps)
TITLE = '0100152000022000'                 # assets/expected-4.0.1.json title_id
UPDATE_TITLE = '0100152000022800'          # and its update_title_id
ADDON_BASE = 0x0100152000022000 + 0x1000   # scripts/extract_dlc.py AOC_BASE: an add-on is ADDON_BASE + its index
ROMFS_GB, SHADERS_GB, APP_GB = 12.1, 3.0, 0.5
NEEDS_UPDATE = ('Mario Kart 8 Deluxe is built as 4.0.1 (assets/expected-4.0.1.json): give its 4.0.1 update NSP '
                '(0100152000022800) with --update')
NO_COMPRESSED = ('{name}: compressed packages (.nsz, .xcz) are not read by this build: decompress it to an .nsp / .xci '
                 'first')
STOPPED = 'the build stopped (its ERROR line above says why)'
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


def build_script():
    """scripts/build_mk8dx.py, for its checks (standard library only: it can be read in any Python)."""
    spec = importlib.util.spec_from_file_location('build_mk8dx', BUILD_SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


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


def is_addon(title):
    return 1 <= int(title, 16) - ADDON_BASE < 0x1000


def check_files(game, update, dlc):
    """The base game, its update and the add-ons, told by their tickets (the base NSP has none: its Program NCA is
    key-area encrypted); a swapped or foreign file is refused."""
    base_titles, update_titles = tickets(game), tickets(update)
    if UPDATE_TITLE in base_titles:
        raise ValueError(f'{game.name} is the 4.0.1 update of Mario Kart 8 Deluxe, not the base game: give it with '
                         '--update and the base game as the first file')
    if any(is_addon(t) for t in base_titles):
        raise ValueError(f'{game.name} is a Mario Kart 8 Deluxe add-on, not the base game: give it with --dlc')
    if base_titles and TITLE not in base_titles:
        raise ValueError(f'{game.name} is not Mario Kart 8 Deluxe ({TITLE}): its tickets name {", ".join(base_titles)}')
    if TITLE in update_titles:
        raise ValueError(f'{update.name} is the base game of Mario Kart 8 Deluxe, not its update: give it as the first '
                         'file and the 4.0.1 update with --update')
    if update_titles and UPDATE_TITLE not in update_titles:
        raise ValueError(f'{update.name} is not the Mario Kart 8 Deluxe update ({UPDATE_TITLE}): its tickets name '
                         f'{", ".join(update_titles)}')
    for path in dlc:
        if path.is_dir():
            continue   # a folder of add-on NSPs: scripts/extract_dlc.py checks each title against its pins
        suffix_ok(path, ('.nsp',), 'an add-on')
        named = tickets(path)
        if named and not any(is_addon(t) for t in named):
            raise ValueError(f'{path.name} is not a Mario Kart 8 Deluxe add-on (0100152000023xxx): its tickets name '
                             f'{", ".join(named)}')


def free_gb(path):
    path = Path(path)
    while not path.exists():
        path = path.parent
    return shutil.disk_usage(path).free / 2**30


def check_space(work, out):
    """The RomFS (12.1 GB) and the shaders (about 3 GB) in the work folder; the app clones them on the same volume and
    copies them to another one."""
    made = (work / 'extracted/local/romfs/index.json').is_file()
    seeded = (work / 'build/shader-seed/seed-manifest.json').is_file()
    need = 1 + (0 if made else ROMFS_GB + 0.5) + (0 if seeded else SHADERS_GB)
    if free_gb(work) < need:
        raise ValueError(f'needs about {need:.0f} GB free for the work folder {work} ({free_gb(work):.0f} GB free)')
    probe = out.parent
    while not probe.exists():
        probe = probe.parent
    if os.stat(probe).st_dev != os.stat(work).st_dev and free_gb(probe) < ROMFS_GB + SHADERS_GB + APP_GB:
        raise ValueError(f'needs about {ROMFS_GB + SHADERS_GB + APP_GB:.0f} GB free next to the app {out} '
                         f'({free_gb(probe):.0f} GB free)')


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


def build_command(python, game, keys, update, dlc, firmware, fonts, work):
    """No bytecode is written: PYTHONDONTWRITEBYTECODE (a -B here would be the tool relay names)."""
    cmd = [python, BUILD_SCRIPT, '--work', work, '--base', game, '--update', update, '--keys', keys]
    if dlc:
        cmd += ['--dlc', *dlc]
    if firmware:
        cmd += ['--firmware', firmware]
    if fonts:
        cmd += ['--shared-fonts', fonts]
    return cmd


def package_command(python, work, out):
    return [python, PACKAGE_SCRIPT, '--work', work, '--output', out, '--record-work', work]


def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help='the base game v0 (0100152000022000; NSP or card image)',
                       update_required=False, update_help='the 4.0.1 update NSP (v1507328); required')
    p.add_argument('--dlc', type=Path, action='append', default=[],
                   help='the Booster Course Pass add-on NSP (0100152000023001), or a folder of add-on NSPs')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, TREE)
    args = p.parse_args(argv)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    game, keys, update = adapter.inputs(args)
    dlc = [adapter.given(d) for d in args.dlc]
    for path in dlc:
        if not path.exists():
            raise ValueError(f'no such file: {path}')
    firmware, fonts = adapter.given(args.firmware), adapter.given(args.shared_fonts)
    suffix_ok(game, ('.nsp', '.xci'), 'the base game')
    suffix_ok(update, ('.nsp',), 'the 4.0.1 update')
    check_files(game, update, dlc)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE)
    checks = build_script()
    if not firmware and not checks.mii_ready(work / 'extracted/firmware/mii-model'):
        raise ValueError(checks.NEEDS_FIRMWARE)
    check_space(work, out)
    say(f'Mario Kart 8 Deluxe 4.0.1 ({TITLE}), {len(dlc)} add-on file(s); work folder {work}')
    started = time.time()
    say(f'1/{STEPS} code: the Python environment, opus and libvpx')
    toolchain()
    python = python_env(work)
    env = {**os.environ, **deps_env(), 'PYTHONDONTWRITEBYTECODE': '1'}
    with heartbeat():
        adapter.relay(build_command(python, game, keys, update, dlc, firmware, fonts, work), total=STEPS,
                      names=STEP_NAMES, cwd=work, env=env)
        say(f'9/{STEPS} app: packing the app (the RomFS and the shaders are cloned on the same volume)')
        adapter.relay(package_command(python, work, out), total=STEPS, names=STEP_NAMES, cwd=work, env=env)
    if not (out / 'Contents/Info.plist').is_file():
        raise ValueError(f'package_app.py made no app at {out}')
    say(f'9/{STEPS} app: {out}')
    adapter.say(f'Built: {out} in {(time.time() - started) / 60:.0f} min. It carries the game: the work folder {work} '
                'is needed again only to rebuild or update it.')
    return out


# --- MNG Launcher's update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    work = Path(work)
    info = adapter.app_info(app)
    if info is None:
        return 'the app has no readable Info.plist: a full build is required'
    if info.get('CFBundleIdentifier') != BUNDLE_ID:
        return 'not a Mario Kart 8 Deluxe app MNG Launcher built: a full build is required'
    checks = build_script()
    needed = [(work / 'venv/bin/python', 'build Python'), (work / 'build/AppIcon.icns', 'app icon'),
              *((work / f'extracted/local/exefs/{m}', 'program modules') for m in checks.MODULES),
              *((work / f'rewritten/local/{m}.patched.bin', 'rewritten code') for m in checks.MODULES)]
    missing = adapter.first_missing(needed)
    if missing:
        return missing
    if checks.romfs_problem(work / 'extracted/local/romfs'):
        return f'the work folder has no verified game data: {adapter.FULL_BUILD}'
    firmware = work / 'extracted/firmware'
    if not checks.mii_ready(firmware / 'mii-model') or not checks.fonts_ready(firmware / 'shared-fonts'):
        return f'the work folder has no verified Mii parts or system fonts: {adapter.FULL_BUILD}'
    seed = work / 'build/shader-seed'
    if (seed / 'seed-manifest.json').is_file() and not checks.seed_ready(seed):
        return f'the shader translation chain changed since the seed was made (it is translated again): {adapter.FULL_BUILD}'
    return ''


def update(app, work):
    ready = adapter.update_in_venv(__file__, app, work, blocker=blocker, python=python_env, stopped=STOPPED)
    if not ready:
        return None
    app, work, python = ready
    env = {**os.environ, **deps_env(), 'PYTHONDONTWRITEBYTECODE': '1'}
    adapter.relay([python, BUILD_SCRIPT, '--work', work, '--runtime-only'], total=STEPS, names=STEP_NAMES, cwd=work, env=env)
    say(f'9/{STEPS} app: packing the app again')
    adapter.relay(package_command(python, work, app), total=STEPS, names=STEP_NAMES, cwd=work, env=env)
    adapter.say(f'Built: {app}')
    return None


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
