#!/usr/bin/env python3
"""MNG Launcher's build of Pokémon Violet (games/pokesv): the launcher's arguments in, the README's make steps run in
order with the work folder given, the app where the launcher asked for it.

    python3 games/pokesv/build.py <base 1.0.0.nsp|xci> -k <prod.keys> --update <4.0.0 update.nsp>
                                  [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game 1.0.0 (01008F6008C5E000) and --update its 4.0.0 update NSP (01008F6008C5E800, v786432): the
app runs 4.0.0 only (assets/expected-v4.0.0.json: the code from the update, the RomFS of both merged), so --update is
required. The tickets of an NSP name its part of the game (read without keys), so a swapped or foreign file stops before
any step; the version is told by the hashes of what is extracted, never by the file name, and anything but 4.0.0 stops
there. Add-ons are refused with the reason. The game loads the system shared fonts and stops without them: --firmware
(extracted with scripts/extract_shared_fonts.py), a verified --shared-fonts folder (MNG Launcher's open-source fonts
among them), a card image's own update partition, or the fonts an earlier build left in the work folder.

The steps are the README's (make extract, rewrite, prepare, runtime, shader-tools, app), each skipped when its verified
output is there:
  1/6 tools    the work folder's Python with requirements.txt (adapter.python_for); opus and libvpx from tools/deps
  2/6 code     scripts/extract_code.py on the update; make rewrite; every module checked against rewritten_sha256
  3/6 data     scripts/merge_romfs.py (base + update, all six IVFC levels); the shared fonts
  4/6 shaders  make shader-tools (the prebuilt translator checked against its SHA-256; SPIRV-Cross at its pinned commit)
  5/6 runtime  make prepare; make -j runtime
  6/6 app      make app into <name>.app.partial, which takes the app's place only when it is complete
make runs in this folder with WORK set to the work folder (tools/port_app/make_path: a link when its path has a space), so
everything it makes lands there, as the scripts' outputs do; this folder is only read (no bytecode is written either).
make verify (structck.py, equiv.py) is not run: equiv.py needs unicorn (requirements-dev.txt, not in the Launcher's
offline store), and a rewrite byte-identical to the pinned reference is the rewrite those checks passed (README, Status).
The app is signed with its bundle ID as the designated requirement and records the checkout, the work folder and this
Python (MNGSourceRepo, MNGWorkFolder, MNGBuildPython). The game keeps its saves, shader cache and mods in
~/Library/Application Support/MacNativeGames/PSV (app/launcher.m), which a rebuild does not touch.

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
APP_NAME = 'Pokemon Violet'               # Makefile APP and CFBundleName
BUNDLE_ID = 'org.macnativegames.pokesv'   # Makefile app: CFBundleIdentifier
TREE = 'pokesv'                           # build_app.default_work's game name: MacNativeGames-work/pokesv
VERSION = 'v400'                          # Makefile VERSIONS
EXPECTED = json.loads((GAME / 'assets/expected-v4.0.0.json').read_text())
TITLE, UPDATE_TITLE = EXPECTED['title_id'], EXPECTED['update_title_id']
SHOWN = EXPECTED['display_version']
STEPS = 6
FONT_ROWS = ('bfttf_bytes', 'font_bytes', 'sha256')   # what scripts/prepare_runtime.py shared_fonts_config reads
NEEDS_UPDATE = (f'Pokémon Violet is built as {SHOWN} (assets/expected-v4.0.0.json): give its {SHOWN} update NSP '
                f'({UPDATE_TITLE}) with --update')
NO_ADDONS = 'Pokémon Violet takes no add-on packages (The Hidden Treasure of Area Zero is not supported): leave out --dlc'
NO_FONTS = ('Pokémon Violet loads the system shared fonts: give --firmware <unpacked firmware NCA folder> or '
            '--shared-fonts <a verified font folder>')
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle, game_data  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


@dataclass(frozen=True)
class Job:
    game: Path
    update: Path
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
    """make's variables: the work folder and its Python under a path without spaces, the version, opus and libvpx
    (given, so the Makefile does not ask tools/deps itself)."""
    from tools.port_app.make_path import make_path
    seen = make_path(job.work, TREE)
    return [f'WORK={seen}', f'PY={seen / Path(python).relative_to(job.work)}', f'VERSION={VERSION}',
            f'OPUS={deps["opus"]}', f'LIBVPX={deps["libvpx"]}']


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


def code_done(job):
    """The update's ExeFS extracted from this very file and equal to the pinned 4.0.0 one."""
    folder = job.work / f'extracted/{VERSION}'
    manifest = read_json(folder / 'extraction-manifest.json')
    exefs = folder / 'exefs'
    names = sorted(p.name for p in exefs.iterdir()) if exefs.is_dir() else []
    return (adapter.same_source(manifest, job.update) and names == sorted(EXPECTED['exefs_sha256'])
            and all(matches(exefs / n, h) for n, h in EXPECTED['exefs_sha256'].items()))


def rewritten_wrong(job):
    folder = job.work / f'rewritten/{VERSION}'
    return [n for n, h in EXPECTED['rewritten_sha256'].items() if not matches(folder / n, h)]


def romfs_done(job):
    """The RomFS merged from these two files, its six IVFC levels verified, equal to the pinned image."""
    romfs = job.work / f'extracted/{VERSION}/romfs'
    index = read_json(romfs / 'index.json')
    try:
        size = (romfs / 'romfs.bin').stat().st_size
    except OSError:
        return False
    return (index.get('status') == 'pass' and index.get('romfs_sha256') == EXPECTED['romfs']['sha256']
            and size == EXPECTED['romfs']['size'] and adapter.same_source(index.get('base'), job.game)
            and adapter.same_source(index.get('update'), job.update))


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

def check_package(path, want):
    """An NSP's tickets name its part of the game (build_app.ticket_title_ids, read without keys): the other part, or
    another game, is refused here. A card image or an NSP without tickets is checked by the extraction."""
    import build_app
    titles = build_app.ticket_title_ids(path)
    if not titles or want in titles:
        return
    other = {TITLE: 'the base game', UPDATE_TITLE: 'the update'}
    mine = [other[t] for t in titles if t in other]
    if mine:
        where = 'as the first file' if mine[0] == 'the base game' else 'with --update'
        raise ValueError(f'{path.name} is {mine[0]} of Pokémon Violet, not {other[want]}: give it {where}')
    raise ValueError(f'{path.name} is not Pokémon Violet ({TITLE}): its tickets name {", ".join(titles)}')


def font_source(job):
    """Where the fonts come from, refused before any step when there is none."""
    if job.firmware:
        if not job.firmware.is_dir():
            raise ValueError(f'no such folder: {job.firmware}')
        return 'firmware'
    if job.shared_fonts:
        if not fonts_ok(job.shared_fonts):
            raise ValueError(f'{job.shared_fonts}: expected the six shared fonts with their manifest.json '
                             '(scripts/extract_shared_fonts.py writes both)')
        return 'shared'
    if fonts_ok(fonts_folder(job.work)):
        return 'kept'
    adapter.need_game(job.game, 'system fonts')
    if job.game.suffix.lower() == '.xci':
        return 'card'
    raise ValueError(NO_FONTS)


def free_gb(path):
    path = Path(path)
    while not path.exists():
        path = path.parent
    return shutil.disk_usage(path).free / 2**30


def check_space(job):
    """The RomFS (9.2 GB) in the work folder; the app clones it on the same volume and copies it to another one."""
    romfs = EXPECTED['romfs']['size'] / 2**30
    need = 2 + (0 if romfs_done(job) else romfs + 1)
    if free_gb(job.work) < need:
        raise ValueError(f'needs about {need:.0f} GB free for the work folder {job.work} ({free_gb(job.work):.0f} GB free)')
    probe = job.out.parent
    while not probe.exists():
        probe = probe.parent
    if os.stat(probe).st_dev != os.stat(job.work).st_dev and free_gb(probe) < romfs + 1:
        raise ValueError(f'needs about {romfs + 1:.0f} GB free next to the app {job.out} ({free_gb(probe):.0f} GB free)')


# --- the steps --------------------------------------------------------------------------------------------------------

def python_env(work):
    """<work>/venv with requirements.txt (cryptography, lz4, capstone: all in the Launcher's offline store)."""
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


def step_code(job, python, found):
    if code_done(job):
        say(f'2/{STEPS} code: the {SHOWN} code is already extracted and verified')
    else:
        adapter.need_game(job.update, f'{SHOWN} code')
        say(f'2/{STEPS} code: extracting and verifying the {SHOWN} code from {job.update.name}')
        shutil.rmtree(job.work / f'extracted/{VERSION}/exefs', ignore_errors=True)
        shutil.rmtree(job.work / 'extracted/.incoming', ignore_errors=True)
        try:
            run([python, '-B', 'scripts/extract_code.py', job.update, '--keys', job.keys, '--work', job.work], job.work,
                'extract-code')
        except ValueError as e:
            if 'unsupported' in str(e):
                raise ValueError(f'{job.update.name} is not the {SHOWN} update: its code matches none of {SHOWN} '
                                 f'(assets/expected-v4.0.0.json)') from None
            raise
        if not code_done(job):
            raise ValueError(f'the extracted code is not {SHOWN} (assets/expected-v4.0.0.json)')
    wrong = rewritten_wrong(job)
    if not wrong:
        say(f'2/{STEPS} code: the rewritten modules are already verified')
        return
    say(f'2/{STEPS} code: rewriting {", ".join(n.removesuffix(".patched.bin") for n in wrong)} for Apple silicon '
        '(about 1.5 minutes)')
    for name in wrong:
        (job.work / f'rewritten/{VERSION}' / name).unlink(missing_ok=True)
    make(job, python, found, 'rewrite', 'rewrite')
    wrong = rewritten_wrong(job)
    if wrong:
        raise ValueError(f'the rewritten {", ".join(wrong)} differs from the reference rewrite (assets/expected-v4.0.0.json)')
    say(f'2/{STEPS} code: verified (ExeFS and rewrite match assets/expected-v4.0.0.json)')


def step_data(job, python, fonts):
    romfs = job.work / f'extracted/{VERSION}/romfs'
    if romfs_done(job):
        say(f'3/{STEPS} data: the RomFS is already merged and verified')
    else:
        adapter.need_game(job.update, f'{SHOWN} RomFS')
        say(f'3/{STEPS} data: merging the base and {SHOWN} RomFS and verifying all six IVFC levels '
            f'({EXPECTED["romfs"]["size"] / 2**30:.0f} GB; several minutes)')
        shutil.rmtree(romfs, ignore_errors=True)
        shutil.rmtree(romfs.with_name('romfs.incoming'), ignore_errors=True)
        run([python, '-B', 'scripts/merge_romfs.py', job.game, job.update, '--keys', job.keys, '--work', job.work],
            job.work, 'romfs')
        if not romfs_done(job):
            raise ValueError(f'the RomFS differs from the reference {SHOWN} (assets/expected-v4.0.0.json)')
    target = fonts_folder(job.work)
    if fonts == 'kept':
        say(f'3/{STEPS} data: the shared fonts are already in the work folder')
        return
    if fonts == 'shared':
        if not (fonts_ok(target) and read_json(target / 'manifest.json') == read_json(job.shared_fonts / 'manifest.json')):
            shutil.rmtree(target, ignore_errors=True)
            shutil.copytree(job.shared_fonts, target)
        say(f'3/{STEPS} data: shared fonts from {job.shared_fonts}')
        return
    source = ['--firmware', job.firmware] if fonts == 'firmware' else ['--xci', job.game]
    say(f'3/{STEPS} data: extracting the system shared fonts from {source[1]}')
    shutil.rmtree(target, ignore_errors=True)
    run([python, '-B', 'scripts/extract_shared_fonts.py', '--keys', job.keys, *source, '--output', target], job.work,
        'shared-fonts')
    if not fonts_ok(target):
        raise ValueError(f'the shared fonts extracted from {source[1]} do not check out ({target})')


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
    say(f'6/{STEPS} app: compiling the launcher and packing the app (the RomFS is cloned on the same volume)')
    with bundle.staged(job.out) as partial:
        make(job, python, found, 'app', 'app', extra=[f'APP={partial}', f'GAME={job.game or ""}', f'KEYS={job.keys or ""}',
                                                        'SIGN=0'])   # the icon is read from the game file once
        if not (partial / 'Contents/Info.plist').is_file():
            raise ValueError(f'make app made no app at {partial}')
    # The RomFS image as Tears of the Kingdom's app carries it (build_app.data_bundle; user 2026-12-09: "统一 以后 不要问我 必须和
    # 塞尔达 统一！！！"): a bundle of its own, Contents/Helpers/GameData-<version>.bundle, signed once in the work folder and kept
    # while the image is the same; make app's clone gives way to a link to it, and the app's seal records only the bundle's
    # signature, so a packaging no longer hashes the image (tools/port_app/game_data.py)
        game_data.carry(partial, job.work / f'extracted/{VERSION}/romfs',
                        partial / f'Contents/Resources/game/extracted/{VERSION}/romfs/romfs.bin', SHOWN, BUNDLE_ID, job.work,
                        EXPECTED['romfs'])
        record(partial, job.work)
        bundle.sign(partial, BUNDLE_ID, deep=False)
    bundle.register(job.out)
    say(f'6/{STEPS} app: {job.out}')


# --- the launcher's entry ---------------------------------------------------------------------------------------------

def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help=f'the base game 1.0.0 ({TITLE}, NSP or XCI)', update_required=False,
                       update_help=f'the {SHOWN} update NSP ({UPDATE_TITLE}); required')
    p.add_argument('--dlc', type=Path, action='append', default=[], help='not accepted: the game takes no add-ons here')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, TREE)
    args = p.parse_args(argv)
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    if args.dlc:
        raise ValueError(NO_ADDONS)
    game, keys, update = adapter.inputs(args)
    check_package(game, TITLE)
    check_package(update, UPDATE_TITLE)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE)
    return make_app(Job(game, update, keys, adapter.given(args.firmware), adapter.given(args.shared_fonts), out, work))


def make_app(job):
    """The six steps, each skipped when the work folder holds its verified result."""
    fonts = font_source(job)
    check_space(job)
    say(f'Pokémon Violet {SHOWN}; work folder {job.work}')
    started = time.time()
    python, found = step_tools(job)
    step_code(job, python, found)
    step_data(job, python, fonts)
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
                               adapter.extracted_files(work, VERSION, SHOWN, EXPECTED['exefs_sha256']))


def update(app, work):
    """The installed app made again without the game files: the build's own steps from its work folder."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    make_app(Job(None, None, None, None, None, app, work))


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
