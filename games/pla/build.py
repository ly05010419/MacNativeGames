#!/usr/bin/env python3
"""MNG Launcher's build of Pokémon Legends: Arceus (games/pla): the launcher's arguments in, the README's steps run in
order with the work folder given, the app where the launcher asked for it.

    python3 games/pla/build.py <game.xci|nsp> -k <prod.keys> [--update <1.1.1 update.nsp>]
                               [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

The app runs 1.1.1 only (assets/expected-v1.1.1.json: the code from the update 01001F5010DFA800, the RomFS of the base
1.0.0 01001F5010DFA000 with the update's patch applied). <game> is either one card image holding both (the README's
input), or the base game (XCI or NSP) with its 1.1.1 update NSP as --update. The tickets of an NSP name its part of
the game (read without keys), so a swapped or foreign file stops before any step; the version is told by the hashes of
what is extracted, never by the file name, and anything but 1.0.0 + 1.1.1 stops there. Add-ons are refused with the
reason. Fonts: on the Mac the runtime serves macOS's Arial Unicode as the shared font (runtime/shared_font.c), so none
is needed; --firmware (scripts/extract_shared_fonts.py) or a verified --shared-fonts folder is put in the work folder
as the fallback the runtime reads when that font is missing.

The steps are the README's, each skipped when its verified output is there:
  1/6 tools    the work folder's Python with requirements.txt (adapter.python_for); opus and libvpx from tools/deps
  2/6 code     scripts/extract_exefs.py --update (the update's ExeFS, checked against exefs_sha256);
               third_party/d2r/patch_nso.py for sdk, subsdk0, subsdk1, main (DM_RULESET=native DM_PRIVATE_GATES=0),
               every module checked against rewritten_sha256
  3/6 data     scripts/extract_exefs.py (the base's ExeFS and manifest, main checked against base_exefs_sha256),
               scripts/extract_romfs.py (the base RomFS, six IVFC levels), scripts/merge_romfs.py (the update's patch
               over it, six IVFC levels, checked against the pinned image; the base RomFS is deleted after); the fonts
  4/6 shaders  make shader-tools (the prebuilt translator checked against its SHA-256; SPIRV-Cross at its pinned commit)
  5/6 runtime  make prepare; make -j runtime
  6/6 app      make app into <name>.app.partial, which takes the app's place only when it is complete
make runs in this folder with WORK set to the work folder (tools/port_app/make_path: a link when its path has a space), so
everything it makes lands there, as the scripts' outputs do; this folder is only read (no bytecode is written either).
The base game's extraction goes to <work>/base, outside the extracted/ folder make app copies into the bundle.
make verify is not run: equiv.py needs unicorn (requirements-dev.txt, not in the Launcher's offline store), and a rewrite
byte-identical to the pinned reference is the rewrite those checks passed. The app carries the game (Resources/Work); it
is signed with its bundle ID as the designated requirement and records the checkout, the work folder and this Python
(MNGSourceRepo, MNGWorkFolder, MNGBuildPython). The game keeps its saves in
~/Library/Application Support/MacNativeGames/PLA/profile (app/launcher.m), which a rebuild does not touch.

update_runtime.py updates the installed app without the game files (blocker, update): the same steps from the work folder
the app records. A step whose verified result is not there stops before it clears anything (adapter.need_game)."""
from contextlib import contextmanager
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import threading
import time

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = 'Pokemon Legends Arceus'      # Makefile APP and CFBundleName
BUNDLE_ID = 'org.macnativegames.pla'     # Makefile app: CFBundleIdentifier
TREE = 'pla'                             # build_app.default_work's game name: MacNativeGames-work/pla
VERSION = 'v1101'                        # scripts/prepare_runtime.py VERSION
MODULES = ('sdk', 'subsdk0', 'subsdk1', 'main')   # the README's rewrite loop, in its order
REWRITE_ENV = {'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}
EXPECTED = json.loads((GAME / 'assets/expected-v1.1.1.json').read_text())
TITLE, UPDATE_TITLE = EXPECTED['title_id'], EXPECTED['update_title_id']
TITLES = ['--title', TITLE, '--update-title', UPDATE_TITLE]
SHOWN = EXPECTED['display_version']
STEPS = 6
FONT_ROWS = ('bfttf_bytes', 'font_bytes', 'sha256')   # what scripts/prepare_runtime.py shared_fonts_config reads
NEEDS_UPDATE = (f'Pokémon Legends: Arceus is built as {SHOWN} (assets/expected-v1.1.1.json): give a card image holding '
                f'the base game and its {SHOWN} update, or give its {SHOWN} update NSP ({UPDATE_TITLE}) with --update')
NO_ADDONS = 'Pokémon Legends: Arceus takes no add-on packages: leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle, game_data  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


@dataclass(frozen=True)
class Job:
    game: Path
    update: Path      # the file the update comes from: --update, else the card image itself
    separate: bool    # the update is a file of its own (--update)
    keys: Path
    firmware: Path
    shared_fonts: Path
    out: Path
    work: Path


# --- running a step -------------------------------------------------------------------------------------------------

@contextmanager
def heartbeat(every=60):
    """'   ... still running (N min)' once a minute while a long step runs (tools/builder/progress.py _HEARTBEAT)."""
    done, start = threading.Event(), time.time()

    def beat():
        while not done.wait(every):
            say(f'   ... still running ({(time.time() - start) / 60:.0f} min)')
    threading.Thread(target=beat, daemon=True).start()
    try:
        yield
    finally:
        done.set()


def run(cmd, work, name, env=None):
    """One step in this folder, its output in <work>/logs/<name>.log; a failure is a ValueError with the log's end."""
    with heartbeat():
        adapter.run_logged(cmd, work, name, env=env, cwd=GAME)


def make_vars(job, python, deps):
    """make's variables: the work folder and its Python under a path without spaces, opus and libvpx (given, so the
    Makefile does not ask tools/deps itself)."""
    from tools.port_app.make_path import make_path
    seen = make_path(job.work, TREE)
    return [f'WORK={seen}', f'PY={seen / Path(python).relative_to(job.work)}', f'OPUS_PREFIX={deps["opus"]}',
            f'VPX_PREFIX={deps["libvpx"]}']


def make(job, python, deps, name, *targets, extra=()):
    run(['make', *targets, *make_vars(job, python, deps), *extra], job.work, name)


# --- what is already done -------------------------------------------------------------------------------------------

def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(8 << 20), b''):
            h.update(block)
    return h.hexdigest()


def matches(path, digest):
    return Path(path).is_file() and sha256(path) == digest


def read_json(path):
    try:
        return json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return {}


def code_folder(work):
    return Path(work) / f'extracted/{VERSION}'


def code_done(job):
    """The update's ExeFS extracted from this very file and equal to the pinned 1.1.1 one."""
    folder = code_folder(job.work)
    exefs = folder / 'exefs'
    names = sorted(p.name for p in exefs.iterdir()) if exefs.is_dir() else []
    return (adapter.same_source(read_json(folder / 'extraction-manifest.json'), job.update)
            and names == sorted(EXPECTED['exefs_sha256'])
            and all(matches(exefs / n, h) for n, h in EXPECTED['exefs_sha256'].items()))


def rewritten_wrong(job):
    folder = job.work / f'rewritten/{VERSION}'
    return [n for n, h in EXPECTED['rewritten_sha256'].items() if not matches(folder / n, h)]


def romfs_folder(work):
    return Path(work) / f'extracted/{VERSION}/romfs'


def romfs_done(job):
    """The RomFS merged from these files, its six IVFC levels verified, equal to the pinned image."""
    folder = romfs_folder(job.work)
    index = read_json(folder / 'index.json')
    try:
        size = (folder / 'romfs.bin').stat().st_size
    except OSError:
        return False
    update = index.get('update') or index.get('game')   # merge_romfs.py records the update's own file (--update-file)
    return (index.get('status') == 'pass' and index.get('romfs_sha256') == EXPECTED['romfs']['sha256']
            and size == EXPECTED['romfs']['size'] and adapter.same_source(index.get('game'), job.game)
            and adapter.same_source(update, job.update))


def fonts_ok(folder):
    """A shared-fonts folder scripts/prepare_runtime.py takes: the six rows, each file the size its row says."""
    if not adapter.fonts_ready(folder, FONT_ROWS):
        return False
    rows = read_json(Path(folder) / 'manifest.json')['fonts']
    return all((Path(folder) / f'{r["type"]}-{r["name"]}.bfttf').stat().st_size == r['bfttf_bytes'] == r['font_bytes'] + 8
               for r in rows)


def fonts_folder(work):
    return Path(work) / 'extracted/firmware/shared-fonts'


# --- the inputs -------------------------------------------------------------------------------------------------------

def ticket_titles(path):
    """The title IDs an NSP's tickets name (build_app.ticket_title_ids, read without keys); [] for a card image."""
    import build_app
    return build_app.ticket_title_ids(path)


def check_inputs(game, update):
    """A swapped, foreign or incomplete pair refused before any step. A card image, or an NSP without tickets, is
    checked by the extraction."""
    part = {TITLE: 'the base game', UPDATE_TITLE: 'the update'}
    found = ticket_titles(game)
    if found and TITLE not in found:
        mine = [part[t] for t in found if t in part]
        if mine:
            raise ValueError(f'{game.name} is {mine[0]} of Pokémon Legends: Arceus, not the base game: give the base '
                             'game (or a card image holding both) first and the update with --update')
        raise ValueError(f'{game.name} is not Pokémon Legends: Arceus ({TITLE}): its tickets name {", ".join(found)}')
    if update is None:
        if found and UPDATE_TITLE not in found:   # an NSP of the base game alone
            raise ValueError(NEEDS_UPDATE)
        return
    found = ticket_titles(update)
    if found and UPDATE_TITLE not in found:
        mine = [part[t] for t in found if t in part]
        if mine:
            raise ValueError(f'{update.name} is {mine[0]} of Pokémon Legends: Arceus, not the update: give it as the '
                             'first file')
        raise ValueError(f'{update.name} is not the Pokémon Legends: Arceus update ({UPDATE_TITLE}): its tickets name '
                         f'{", ".join(found)}')


def check_fonts(firmware, shared_fonts):
    if firmware and not firmware.is_dir():
        raise ValueError(f'no such folder: {firmware}')
    if shared_fonts and not fonts_ok(shared_fonts):
        raise ValueError(f'{shared_fonts}: expected the six shared fonts with their manifest.json '
                         '(scripts/extract_shared_fonts.py writes both)')


def free_gb(path):
    path = Path(path)
    while not path.exists():
        path = path.parent
    return shutil.disk_usage(path).free / 2**30


def check_space(job):
    """The merged RomFS (6 GB) and, while it is made, the base RomFS (6 GB) in the work folder; the app clones the
    RomFS on the same volume and copies it to another one."""
    romfs = EXPECTED['romfs']['size'] / 2**30
    need = 2 + (0 if romfs_done(job) else 2 * romfs + 1)
    if free_gb(job.work) < need:
        raise ValueError(f'needs about {need:.0f} GB free for the work folder {job.work} ({free_gb(job.work):.0f} GB free)')
    probe = job.out.parent
    while not probe.exists():
        probe = probe.parent
    if os.stat(probe).st_dev != os.stat(job.work).st_dev and free_gb(probe) < romfs + 1:
        raise ValueError(f'needs about {romfs + 1:.0f} GB free next to the app {job.out} ({free_gb(probe):.0f} GB free)')


def check_work(work, out):
    """adapter.checked_work, and the app not inside the work folder (the Makefile's check-paths refuses that too)."""
    adapter.checked_work(work, out)
    if work in out.parents:
        raise ValueError('the app must be outside the work folder')
    return work


# --- the steps --------------------------------------------------------------------------------------------------------

def python_env(work):
    """<work>/venv with requirements.txt (cryptography, lz4, capstone, nsz: all in the Launcher's offline store)."""
    return adapter.python_for(work, requirements=GAME / 'requirements.txt')


def deps():
    """opus and libvpx: tools/deps makes them once per Mac from pinned sources (the Launcher carries them built)."""
    from tools.deps import DepsError, prefix
    try:
        return {'opus': prefix('opus'), 'libvpx': prefix('libvpx')}
    except DepsError as e:
        raise ValueError(str(e)) from None


def toolchain():
    if subprocess.run(['xcrun', '--find', 'clang'], capture_output=True).returncode:
        raise ValueError('the Xcode command line tools are missing: xcode-select --install')


def step_tools(job):
    say(f'1/{STEPS} tools: the Python environment, opus and libvpx')
    toolchain()
    python = python_env(job.work)
    found = deps()
    say(f'1/{STEPS} tools: ready ({python})')
    return python, found


def extract_code(job, python):
    adapter.need_game(job.update, f'{SHOWN} code')
    say(f'2/{STEPS} code: extracting and verifying the {SHOWN} code from {job.update.name}')
    folder = code_folder(job.work)
    shutil.rmtree(folder / 'exefs', ignore_errors=True)
    (folder / 'extraction-manifest.json').unlink(missing_ok=True)
    try:
        run([python, '-B', 'scripts/extract_exefs.py', job.update, '--keys', job.keys, *TITLES, '--update',
             '--output', folder / 'exefs'], job.work, 'extract-code')
    except ValueError as e:
        if 'Expected one update (BKTR) Program NCA' in str(e):
            raise ValueError(f'{job.update.name} holds no update of Pokémon Legends: Arceus. {NEEDS_UPDATE}') from None
        raise
    if not code_done(job):
        raise ValueError(f'the code in {job.update.name} is not the {SHOWN} update (assets/expected-v1.1.1.json)')


def step_code(job, python):
    if code_done(job):
        say(f'2/{STEPS} code: the {SHOWN} code is already extracted and verified')
    else:
        extract_code(job, python)
    wrong = rewritten_wrong(job)
    if not wrong:
        say(f'2/{STEPS} code: the rewritten modules are already verified')
        return
    out = job.work / f'rewritten/{VERSION}'
    out.mkdir(parents=True, exist_ok=True)
    for name in MODULES:
        if f'{name}.patched.bin' in wrong:
            say(f'2/{STEPS} code: rewriting {name} for Apple silicon')
            run([python, '-B', 'third_party/d2r/patch_nso.py', code_folder(job.work) / 'exefs' / name, out, name],
                job.work, f'rewrite-{name}', env=REWRITE_ENV)
    wrong = rewritten_wrong(job)
    if wrong:
        raise ValueError(f'the rewritten {", ".join(wrong)} differs from the reference rewrite (assets/expected-v1.1.1.json)')
    say(f'2/{STEPS} code: verified (ExeFS and rewrite match assets/expected-v1.1.1.json)')


def base_folder(work):
    return Path(work) / 'base'


def step_base(job, python):
    """The base game's ExeFS (its manifest names the Program NCA extract_romfs.py reads) and its RomFS: in <work>/base,
    which make app does not copy."""
    base = base_folder(job.work)
    manifest = base / 'extraction-manifest.json'
    main_digest = EXPECTED['base_exefs_sha256']['main']
    if not (adapter.same_source(read_json(manifest), job.game) and matches(base / 'exefs/main', main_digest)):
        shutil.rmtree(base, ignore_errors=True)
        run([python, '-B', 'scripts/extract_exefs.py', job.game, '--keys', job.keys, *TITLES,
             '--output', base / 'exefs'], job.work, 'extract-base')
        if not matches(base / 'exefs/main', main_digest):
            raise ValueError(f'{job.game.name} is not the 1.0.0 base game the {SHOWN} update patches '
                             '(assets/expected-v1.1.1.json base_exefs_sha256)')
    romfs = base / 'romfs'
    if read_json(romfs / 'index.json').get('status') != 'pass' or not (romfs / 'romfs.bin').is_file():
        shutil.rmtree(romfs, ignore_errors=True)
        run([python, '-B', 'scripts/extract_romfs.py', '--keys', job.keys, *TITLES, '--manifest', manifest,
             '--output', romfs], job.work, 'romfs-base')
    return romfs / 'romfs.bin'


def step_data(job, python):
    romfs = romfs_folder(job.work)
    if romfs_done(job):
        say(f'3/{STEPS} data: the RomFS is already merged and verified')
    else:
        adapter.need_game(job.game, f'{SHOWN} RomFS')
        say(f'3/{STEPS} data: extracting the base RomFS and verifying all six IVFC levels '
            f'({EXPECTED["romfs"]["size"] / 2**30:.0f} GB; several minutes)')
        base_romfs = step_base(job, python)
        say(f'3/{STEPS} data: applying the {SHOWN} update and verifying all six IVFC levels (several minutes)')
        shutil.rmtree(romfs, ignore_errors=True)
        source = ['--update-file', job.update] if job.separate else []
        run([python, '-B', 'scripts/merge_romfs.py', job.game, '--keys', job.keys, *TITLES, *source,
             '--base-romfs', base_romfs, '--output', romfs], job.work, 'romfs')
        if not romfs_done(job):
            raise ValueError(f'the RomFS differs from the reference {SHOWN} (assets/expected-v1.1.1.json)')
        shutil.rmtree(base_romfs.parent, ignore_errors=True)   # 6 GB the merged image no longer needs
    step_fonts(job, python)


def step_fonts(job, python):
    target = fonts_folder(job.work)
    if job.shared_fonts:
        if not (fonts_ok(target) and read_json(target / 'manifest.json') == read_json(job.shared_fonts / 'manifest.json')):
            shutil.rmtree(target, ignore_errors=True)
            shutil.copytree(job.shared_fonts, target)
        say(f'3/{STEPS} data: shared fonts from {job.shared_fonts} (the fallback for macOS\'s Arial Unicode)')
    elif job.firmware:
        say(f'3/{STEPS} data: extracting the system shared fonts from {job.firmware}')
        shutil.rmtree(target, ignore_errors=True)
        run([python, '-B', 'scripts/extract_shared_fonts.py', '--keys', job.keys, '--firmware', job.firmware,
             '--output', target], job.work, 'shared-fonts')
        if not fonts_ok(target):
            raise ValueError(f'the shared fonts extracted from {job.firmware} do not check out ({target})')
    elif fonts_ok(target):
        say(f'3/{STEPS} data: the shared fonts are already in the work folder')
    else:
        say(f'3/{STEPS} data: no shared fonts given: the game uses macOS\'s Arial Unicode (runtime/shared_font.c)')


def step_shaders(job, python, found):
    say(f'4/{STEPS} shaders: the shader translator (checked against its SHA-256) and SPIRV-Cross; the game translates '
        'its shaders as it meets them and keeps them in its shader cache')
    make(job, python, found, 'shader-tools', 'shader-tools')


def step_runtime(job, python, found):
    say(f'5/{STEPS} runtime: generating the runtime tables and compiling the runtime')
    make(job, python, found, 'prepare', 'prepare')
    make(job, python, found, 'runtime', f'-j{os.cpu_count() or 4}', 'runtime')


def record(app, work):
    """What made the app (update_runtime.py and MNG Launcher read them; build_app.record_update_source's keys)."""
    plist = Path(app) / 'Contents/Info.plist'
    info = {**plistlib.loads(plist.read_bytes()), **bundle.update_record(work, REPO, sys.executable)}
    commit = bundle.source_commit(REPO)
    plist.write_bytes(plistlib.dumps({**info, 'MNGSourceCommit': commit} if commit else info))


def step_app(job, python, found):
    say(f'6/{STEPS} app: compiling the launcher and packing the app (the game data is cloned on the same volume)')
    with bundle.staged(job.out) as partial:
        # SIGN=0: make leaves the signing to this step, after the record below (a later change would break the seal)
        make(job, python, found, 'app', 'app',
             extra=[f'APP={partial}', f'GAME={job.game or ""}', f'KEYS={job.keys or ""}', 'SIGN=0'])
        if not (partial / 'Contents/Info.plist').is_file():
            raise ValueError(f'make app made no app at {partial}')
        # The RomFS image as Tears of the Kingdom's app carries it (build_app.data_bundle; user 2026-12-09: "统一 以后 不要问我 必须和
        # 塞尔达 统一！！！"): a bundle of its own, Contents/Helpers/GameData-<version>.bundle, signed once in the work folder and
        # kept while the image is the same; make app's clone gives way to a link to it. The app is then signed once and without
        # --deep, as Tears of the Kingdom's (build_app.sign_app): its seal records the bundle's signature, not the 12 GB image,
        # which the two --deep passes here hashed twice at every packaging (tools/port_app/game_data.py)
        game_data.carry(partial, romfs_folder(job.work), partial / f'Contents/Resources/Work/extracted/{VERSION}/romfs/romfs.bin',
                        SHOWN, BUNDLE_ID, job.work, EXPECTED['romfs'])
        record(partial, job.work)
        say(f'6/{STEPS} app: signing')
        bundle.sign(partial, BUNDLE_ID, deep=False)
    bundle.register(job.out)
    say(f'6/{STEPS} app: {job.out}')


# --- the launcher's entry ---------------------------------------------------------------------------------------------

def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help=f'a card image holding the base game and its {SHOWN} update, or the base game '
                                    f'1.0.0 ({TITLE}, XCI or NSP) with --update', update_required=False,
                       update_help=f'the {SHOWN} update NSP ({UPDATE_TITLE}), when the game file does not hold it')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, TREE)
    args = p.parse_args(argv)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, update = adapter.inputs(args)
    check_inputs(game, update)
    firmware, shared_fonts = adapter.given(args.firmware), adapter.given(args.shared_fonts)
    check_fonts(firmware, shared_fonts)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE, check=check_work)
    return make_app(Job(game, update or game, update is not None, keys, firmware, shared_fonts, out, work))


def make_app(job):
    """The six steps, each skipped when the work folder holds its verified result."""
    check_space(job)
    say(f'Pokémon Legends: Arceus {SHOWN}; work folder {job.work}')
    started = time.time()
    python, found = step_tools(job)
    step_code(job, python)
    step_data(job, python)
    step_shaders(job, python, found)
    step_runtime(job, python, found)
    step_app(job, python, found)
    say(f'Built: {job.out} in {(time.time() - started) / 60:.0f} min. It carries the game: the work folder {job.work} is '
        'needed again only to update or rebuild it.')
    return job.out


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.app_blocker(app, APP_NAME, BUNDLE_ID,
                               adapter.extracted_files(work, VERSION, SHOWN, EXPECTED['exefs_sha256'], fonts=False))


def update(app, work):
    """The installed app made again without the game files: the build's own steps from its work folder."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker, check=check_work)
    make_app(Job(None, None, False, None, None, None, app, work))


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
