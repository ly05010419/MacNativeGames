#!/usr/bin/env python3
"""MNG Launcher's build of Luigi's Mansion 3 (games/lm3): the launcher's arguments in, the README's steps run in order in
the work folder, the app where the launcher asked for it.

    python3 games/lm3/build.py <base game.xci|nsp> -k <prod.keys> --update <1.2.0 or 1.4.0 update.nsp>
                               [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game (0100DCA0064A6000, card image or NSP) and --update its 1.2.0 or 1.4.0 update NSP
(0100DCA0064A6800): the app runs that version (the code from the update, the RomFS of both merged by the pinned hactool), so
--update is required. The tickets of an NSP name its part of the game (read without keys), so a swapped or foreign file
stops before any step; the version is told by main's SHA-256 (scripts/prepare_runtime.py MAIN, the table the runtime
checks), never by the file name, and any other main stops there (1.4.0 since PR #2353: an owner can only dump the latest
update, and 1.2.0 has not been served since 2020). Add-ons are refused with the reason. The game loads the system shared fonts: --firmware (extracted
with scripts/extract_shared_fonts.py), a verified --shared-fonts folder (MNG Launcher's open-source fonts among them), a
card image's own update partition, or the fonts an earlier build left in the work folder; an NSP without any of them is
refused before the first step.

The scripts and the Makefile write into the folder they are in (scripts/prepare_*.py: Path(__file__).parents[1]), so this
folder is copied into <work>/lm3 first (rsync by content; the copy's extracted/, rewritten/, build/ and tooling/ stay as
the last build left them) and every step runs there; the checkout is only read. Each step is skipped when its verified
output is there:
  1/6 tools    <work>/venv with requirements.txt (adapter.python_for); opus and libvpx from tools/deps (OPUS_PREFIX,
               VPX_PREFIX: the copy has no ../../tools/deps); hactool from build_app.build_hactool (the release's
               prebuilt program, else the same pinned commit and the same changes as this folder's tools/hactool.patch)
  2/6 code     scripts/extract_exefs.py --update; main's SHA-256 names the version (1.2.0 or 1.4.0); every later step
               takes it (LM3_VERSION, extracted/<v>, rewritten/<v>); scripts/prepare_modules.py; make rewrite
  3/6 data     scripts/extract_update_romfs.py (base + update, all six IVFC levels); the shared fonts
  4/6 shaders  make build/shader-service/totk_xlate (the prebuilt translator, checked against its SHA-256); spirv-cross:
               the release's prebuilt program, else make (SPIRV-Cross at build_app.py's pinned commit)
  5/6 runtime  scripts/prepare_runtime.py, prepare_romfs_backend.py, prepare_shared_fonts.py; make -j runtime
  6/6 app      make app into <name>.app.partial, which takes the app's place only when it is complete
make runs with the copy as its folder (tools/port_app/make_path: a link when the path has a space). make verify-rewrites is
not run: equiv.py needs unicorn (requirements-dev.txt, not in the Launcher's offline store). The app carries everything
the game reads in Contents/Resources/game (cloned from the work folder: no extra space on the same volume), its launcher
script finds it beside itself, and the game writes only to ~/Library/Application Support/MacNativeGames/LM3 (saves,
shader cache, game slot, controls.txt, the RomFS check's record) and ~/Library/Logs/MacNativeGames/lm3.log, which a
rebuild does not touch. The app is signed with its bundle ID as the designated requirement and records the checkout,
the work folder and this Python (MNGSourceRepo, MNGWorkFolder, MNGBuildPython).

update_runtime.py updates the installed app without the game files (blocker, update): the same steps from the work folder
the app records, for the version the app is (a work folder may hold both). A step whose verified result is not there stops
before it clears anything (adapter.need_game)."""
from contextlib import contextmanager
from dataclasses import dataclass, replace
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import threading
import time

GAME = Path(__file__).resolve().parent
REPO = GAME.parents[1]
APP_NAME = "Luigi's Mansion 3"            # Makefile APP and CFBundleName
BUNDLE_ID = 'org.macnativegames.lm3'      # Makefile app: CFBundleIdentifier
TREE = 'lm3'                              # <work>/lm3: the copy every step runs in; build_app.default_work's game name
TITLE, UPDATE_TITLE = '0100DCA0064A6000', '0100DCA0064A6800'   # scripts/extract_exefs.py BASE_TITLE, UPDATE_TITLE
MODULES = ('main', 'subsdk0', 'subsdk1', 'sdk')                  # Makefile MODULES
EXEFS = ('rtld', *MODULES)                                       # what scripts/prepare_modules.py reads
STEPS = 6
FONT_ROWS = ('bfttf_bytes', 'font_bytes', 'sha256')               # what scripts/prepare_shared_fonts.py reads
ROMFS_SPACE_GB = 20     # scripts/extract_update_romfs.py wants about 19 GiB free for the update NCA and the merged image
# what the copy keeps from the last build instead of taking it from the checkout (this folder's .gitignore), and game
# files or keys a player may keep here, which are read from where they are given, never copied
GENERATED = ('.venv', 'extracted', 'rewritten', 'build', 'tooling', 'analysis', 'work', 'user-data', 'local.mk',
             'tools/totk_xlate/obj', 'tools/totk_xlate/bin')
NOT_COPIED = ('__pycache__', '*.app/', '*.keys', '*.xci', '*.nsp', 'romfs.bin', '.DS_Store')
NEEDS_UPDATE = (f"{APP_NAME} is built as 1.2.0 or 1.4.0: give that update's NSP ({UPDATE_TITLE}) with --update")
NO_ADDONS = f'{APP_NAME} takes no add-on packages: leave out --dlc'
NO_FONTS = (f'{APP_NAME} loads the system shared fonts, which an NSP does not hold: give --firmware <unpacked firmware NCA '
            'folder> or --shared-fonts <a verified font folder>, or build from the card image (XCI)')
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle, game_data  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


def main_sha256s(source=GAME / 'scripts/prepare_runtime.py'):
    """{version: main's SHA-256} as scripts/prepare_runtime.py checks it (MAIN): one place, read, not copied."""
    block = re.search(r"^MAIN = \{(.*?)\}", Path(source).read_text(), re.M | re.S)
    found = dict(re.findall(r"'(\d+\.\d+\.\d+)': '([0-9a-f]{64})'", block.group(1))) if block else {}
    if not found:
        raise RuntimeError(f'{source}: no MAIN')
    return found


MAINS = main_sha256s()


def version_folder(shown):
    """'1.4.0' -> 'v140': the Makefile's VER, extracted/<v> and rewritten/<v>."""
    return 'v' + shown.replace('.', '')


def version_of_main(path):
    """The version whose main this is, or None."""
    digest = sha256(path)
    return next((shown for shown, want in MAINS.items() if want == digest), None)


@dataclass(frozen=True)
class Job:
    game: Path
    update: Path
    keys: Path
    firmware: Path
    shared_fonts: Path
    out: Path
    work: Path
    tree: Path      # <work>/lm3, where the scripts write
    cwd: Path       # the same folder as make can name it (no space)
    shown: str = ''   # the version main's SHA-256 named (step_code), '' until then; an update's is the installed app's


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


def run(job, cmd, name):
    """One step in the copy, its output in <work>/logs/<name>.log; a failure is a ValueError with the log's end. The
    version found (LM3_VERSION) goes to every step: the Makefile and scripts/prepare_*.py pick their folders by it."""
    with heartbeat():
        adapter.run_logged(cmd, job.work, name, env={'LM3_VERSION': job.shown} if job.shown else None, cwd=job.cwd)


def make(job, python, deps, name, *targets, extra=()):
    """make in the copy with the work folder's Python and the dependencies named (the copy has no ../../tools/deps)."""
    found = [f'{key}={value}' for key, value in sorted(deps.items())]
    version = [f'LM3_VERSION={job.shown}'] if job.shown else []
    run(job, ['make', *targets, f'PY={python}', *found, *version, *extra], name)


# --- the work folder's copy of this folder --------------------------------------------------------------------------

def outward_links(source):
    """{relative path: target} of the links in source that point outside it (runtime/movie_pace.h and the graphics
    layer's compute_shared.h name the repository's shared/ folder): in the copy they would point nowhere."""
    source = Path(source).resolve()
    found = {}
    for path in sorted(source.rglob('*')):
        if path.is_symlink() and '__pycache__' not in path.parts:
            target = path.resolve()
            if source not in target.parents:
                if not target.is_file():
                    raise ValueError(f'{path} points at {target}, which is not a file')
                found[path.relative_to(source).as_posix()] = target
    return found


def copy_tree(work, source=GAME):
    """<work>/lm3: this folder, files compared by content (a changed one gets the time of this copy, so make rebuilds
    what changed; one removed here is removed there), the build's outputs left as they are. A link to a file outside
    this folder becomes a copy of that file, with its time (macOS's rsync cannot follow it with --checksum)."""
    tree = Path(work) / TREE
    tree.mkdir(parents=True, exist_ok=True)
    links = outward_links(source)
    excludes = ([f'--exclude=/{name}' for name in GENERATED] + [f'--exclude={name}' for name in NOT_COPIED]
                + [f'--exclude=/{name}' for name in links])
    adapter.run_logged(['rsync', '-rlpD', '--checksum', '--delete', *excludes, f'{source}/', f'{tree}/'], work, 'sources')
    for name, target in links.items():
        copy = tree / name
        if copy.is_symlink() or not copy.is_file() or copy.read_bytes() != target.read_bytes():
            if copy.is_symlink() or copy.exists():
                copy.unlink()
            copy.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(target, copy)
    return tree


# --- what is already done -------------------------------------------------------------------------------------------

def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(8 << 20), b''):
            h.update(block)
    return h.hexdigest()


def read_json(path):
    try:
        return json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return {}


def extracted(job, shown=None):
    return job.tree / f'extracted/{version_folder(shown or job.shown)}'


def code_done(job, shown):
    """The update's ExeFS extracted from this very file into extracted/<v>, its main that version's, the analysis ELF
    written."""
    folder = extracted(job, shown)
    exefs = folder / 'exefs'
    try:
        same = adapter.same_source(read_json(folder / 'extraction-manifest.json'), job.update)
    except OSError:
        return False
    return (same and all((exefs / n).is_file() for n in EXEFS) and sha256(exefs / 'main') == MAINS[shown]
            and (folder / 'elf/modules.json').is_file())


def rewrite_inputs(job):
    """What a rewrite is made from: the four modules and the rewriter's code (third_party/d2r/*.py)."""
    exefs = extracted(job) / 'exefs'
    rewriter = job.tree / 'third_party/d2r'
    return {'modules': {n: sha256(exefs / n) for n in MODULES},
            'rewriter': {p.name: sha256(p) for p in sorted(rewriter.glob('*.py'))}}


def rewrite_record(job):
    return job.tree / f'rewritten/{version_folder(job.shown)}/.inputs.json'


def rewrite_done(job):
    folder = job.tree / f'rewritten/{version_folder(job.shown)}'
    made = all((folder / f'{n}.patched.bin').is_file() and (folder / f'{n}.fixups.tsv').is_file() for n in MODULES)
    return made and read_json(rewrite_record(job)) == rewrite_inputs(job)


def romfs_folder(job):
    return extracted(job) / 'romfs'


def romfs_record(job):
    return extracted(job) / 'romfs-source.json'


def romfs_sources(job):
    return {'base': adapter.stamp(job.game), 'update': adapter.stamp(job.update)}


def romfs_done(job):
    """The RomFS merged from these two files (by their path, size and time; in an update from whichever the record
    names), its six IVFC levels verified."""
    index = read_json(romfs_folder(job) / 'index.json')
    try:
        size = (romfs_folder(job) / 'romfs.bin').stat().st_size
    except OSError:
        return False
    made_from = read_json(romfs_record(job))
    return (index.get('status') == 'pass' and size == index.get('romfs_size')
            and (bool(made_from) if job.game is None else made_from == romfs_sources(job)))


def fonts_folder(tree):
    return Path(tree) / 'extracted/firmware/shared-fonts'


def fonts_ok(folder, hashes=False):
    """A shared-fonts folder scripts/prepare_shared_fonts.py and the runtime take: the six rows, each file the size its
    row says (and, with hashes, its SHA-256: the runtime refuses another)."""
    if not adapter.fonts_ready(folder, FONT_ROWS):
        return False
    rows = read_json(Path(folder) / 'manifest.json')['fonts']
    for r in rows:
        path = Path(folder) / f'{r["type"]}-{r["name"]}.bfttf'
        if not path.stat().st_size == r['bfttf_bytes'] == r['font_bytes'] + 8:
            return False
        if hashes and sha256(path) != r['sha256']:
            return False
    return True


# --- the inputs -------------------------------------------------------------------------------------------------------

def check_package(path, want):
    """An NSP's tickets name its part of the game (build_app.ticket_title_ids, read without keys): the other part, or
    another game, is refused here. A card image or an NSP without tickets is checked by the extraction."""
    import build_app
    titles = build_app.ticket_title_ids(path)
    if not titles or want in titles:
        return
    names = {TITLE: 'the base game', UPDATE_TITLE: 'the update'}
    mine = [names[t] for t in titles if t in names]
    if mine:
        where = 'as the first file' if mine[0] == 'the base game' else 'with --update'
        raise ValueError(f'{path.name} is {mine[0]} of {APP_NAME}, not {names[want]}: give it {where}')
    raise ValueError(f'{path.name} is not {APP_NAME} ({TITLE}): its tickets name {", ".join(titles)}')


def font_source(job):
    """Where the fonts come from ('firmware', 'shared', 'kept' or 'card'); refused before any step when there is none."""
    if job.firmware:
        if not job.firmware.is_dir():
            raise ValueError(f'no such folder: {job.firmware}')
        return 'firmware'
    if job.shared_fonts:
        if not fonts_ok(job.shared_fonts, hashes=True):
            raise ValueError(f'{job.shared_fonts}: expected the six shared fonts with their manifest.json '
                             '(scripts/extract_shared_fonts.py writes both)')
        return 'shared'
    if fonts_ok(fonts_folder(job.tree)):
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
    """The merge needs about 19 GiB in the work folder (scripts/extract_update_romfs.py), unless it is done."""
    need = 2 if romfs_done(job) else ROMFS_SPACE_GB
    if free_gb(job.work) < need:
        raise ValueError(f'needs about {need} GB free for the work folder {job.work} ({free_gb(job.work):.0f} GB free)')


def check_space_for_app(job):
    """The app clones the RomFS on the same volume and copies it to another one."""
    probe = job.out.parent
    while not probe.exists():
        probe = probe.parent
    romfs = (romfs_folder(job) / 'romfs.bin').stat().st_size / 2**30
    if os.stat(probe).st_dev != os.stat(job.work).st_dev and free_gb(probe) < romfs + 1:
        raise ValueError(f'needs about {romfs + 1:.0f} GB free next to the app {job.out} ({free_gb(probe):.0f} GB free)')


# --- the tools --------------------------------------------------------------------------------------------------------

def python_env(work, tree):
    """<work>/venv with requirements.txt (cryptography, lz4, capstone: all in the Launcher's offline store)."""
    return adapter.python_for(work, requirements=tree / 'requirements.txt')


def deps():
    """OPUS_PREFIX and VPX_PREFIX: tools/deps makes them once per Mac from pinned sources (the Launcher carries them)."""
    from tools.deps import DepsError, env
    try:
        return env('opus', 'libvpx')
    except DepsError as e:
        raise ValueError(str(e)) from None


def toolchain():
    if subprocess.run(['xcrun', '--find', 'clang'], capture_output=True).returncode:
        raise ValueError('the Xcode command line tools are missing: xcode-select --install')


def hactool(job):
    """build_app.py's hactool: the release's prebuilt program, else its pinned commit with the same changes as
    tools/hactool.patch (title-key file, Program NCA read in place, the BKTR padding checks: the patched main.c and nca.c
    are byte for byte the same), built in <work>/src/hactool. One hactool for every game."""
    import build_app
    from tools import prebuilt
    try:
        return build_app.build_hactool(job.tree, job.work / 'logs')
    except (build_app.BuildError, prebuilt.Missing) as e:
        raise ValueError(f'hactool: {e}') from None


def spirv_cross_placed(job):
    """The release's spirv-cross (same pinned commit as the Makefile's) at build/spirv-cross/spirv-cross; False when
    this checkout has none, and make builds it."""
    from tools import prebuilt
    try:
        return prebuilt.keep_placed(REPO, 'spirv-cross', job.tree / 'build/spirv-cross/spirv-cross')
    except prebuilt.Missing as e:
        raise ValueError(str(e)) from None


# --- the steps --------------------------------------------------------------------------------------------------------

def step_tools(job):
    say(f'1/{STEPS} tools: the Python environment, opus, libvpx and hactool')
    toolchain()
    python = python_env(job.work, job.tree)
    found = deps()
    tool = hactool(job)
    say(f'1/{STEPS} tools: ready ({python})')
    return python, found, tool


def step_code(job, python, found):
    """The update's code, extracted and verified; its main's SHA-256 names the version, which the job carries on."""
    known = next((shown for shown in ([job.shown] if job.shown else MAINS) if code_done(job, shown)), None)
    if known:
        job = replace(job, shown=known)
        say(f'2/{STEPS} code: the {known} code is already extracted and verified')
    else:
        adapter.need_game(job.update, f'{job.shown} code')
        say(f'2/{STEPS} code: extracting the code from {job.update.name} and telling its version by main')
        probe = job.tree / 'extracted/update-probe'
        shutil.rmtree(probe, ignore_errors=True)
        run(job, [python, '-B', 'scripts/extract_exefs.py', job.update, '--update', '--keys', job.keys,
                  '--output', 'extracted/update-probe/exefs'], 'extract-code')
        main = probe / 'exefs/main'
        shown = version_of_main(main) if main.is_file() else None
        if not shown:
            shutil.rmtree(probe, ignore_errors=True)
            raise ValueError(f'{job.update.name} is not the 1.2.0 or 1.4.0 update: its main is not one this port runs '
                             '(scripts/prepare_runtime.py MAIN)')
        job = replace(job, shown=shown)
        folder, v = extracted(job), version_folder(shown)
        for old in (folder / 'exefs', folder / 'elf', job.tree / f'rewritten/{v}'):
            shutil.rmtree(old, ignore_errors=True)
        (folder / 'extraction-manifest.json').unlink(missing_ok=True)
        folder.mkdir(parents=True, exist_ok=True)
        (probe / 'exefs').rename(folder / 'exefs')
        (probe / 'extraction-manifest.json').rename(folder / 'extraction-manifest.json')
        shutil.rmtree(probe, ignore_errors=True)
        say(f'2/{STEPS} code: {job.update.name} is the {shown} update')
        run(job, [python, '-B', 'scripts/prepare_modules.py', f'extracted/{v}/exefs', '--output',
                  f'extracted/{v}/elf'], 'prepare-modules')
        if not code_done(job, shown):
            raise ValueError(f'the extracted {shown} code does not check out ({folder})')
    if rewrite_done(job):
        say(f'2/{STEPS} code: the rewritten modules are already made from this code and this rewriter')
        return job
    say(f'2/{STEPS} code: rewriting {", ".join(MODULES)} for Apple silicon')
    rewritten = job.tree / f'rewritten/{version_folder(job.shown)}'
    shutil.rmtree(rewritten, ignore_errors=True)
    try:
        make(job, python, found, 'rewrite', 'rewrite')
    except ValueError:
        shutil.rmtree(rewritten, ignore_errors=True)
        raise
    rewrite_record(job).write_text(json.dumps(rewrite_inputs(job), indent=1, sort_keys=True) + '\n')
    if not rewrite_done(job):
        raise ValueError(f'make rewrite did not make all four modules in {rewritten}')
    return job


def step_data(job, python, tool, fonts):
    romfs = romfs_folder(job)
    if romfs_done(job):
        say(f'3/{STEPS} data: the RomFS is already merged and verified')
    else:
        adapter.need_game(job.game, f'{job.shown} RomFS')
        say(f'3/{STEPS} data: merging the base and {job.shown} RomFS with hactool and verifying all six IVFC levels '
            '(several minutes)')
        shutil.rmtree(romfs, ignore_errors=True)
        romfs_record(job).unlink(missing_ok=True)
        run(job, [python, '-B', 'scripts/extract_update_romfs.py', job.game, job.update, '--keys', job.keys,
                  '--hactool', tool, '--output', f'extracted/{version_folder(job.shown)}/romfs'], 'romfs')
        index = read_json(romfs / 'index.json')
        if index.get('status') != 'pass' or not (romfs / 'romfs.bin').is_file():
            raise ValueError(f'the merged RomFS does not check out ({romfs})')
        romfs_record(job).write_text(json.dumps(romfs_sources(job), indent=1) + '\n')
    target = fonts_folder(job.tree)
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
    run(job, [python, '-B', 'scripts/extract_shared_fonts.py', '--keys', job.keys, *source, '--output',
              'extracted/firmware/shared-fonts'], 'shared-fonts')
    if not fonts_ok(target):
        raise ValueError(f'the shared fonts extracted from {source[1]} do not check out ({target})')


def step_shaders(job, python, found):
    say(f'4/{STEPS} shaders: the shader translator (checked against its SHA-256) and spirv-cross; the game translates '
        'its shaders from the title screen on and keeps them in its shader cache')
    targets = ['build/shader-service/totk_xlate']
    if not spirv_cross_placed(job):
        targets.append('build/spirv-cross/spirv-cross')
    make(job, python, found, 'shader-tools', *targets)


def regenerate(job, python, script, outputs, name):
    """A generated header made again (its inputs are files the Makefile does not list: the rewritten modules, the RomFS
    index), its time kept when its bytes did not change, so make compiles the runtime again only when it must."""
    before = {}
    for path in outputs:
        try:
            before[path] = (path.read_bytes(), path.stat())
        except OSError:
            pass
    run(job, [python, '-B', script], name)
    for path, (data, st) in before.items():
        if path.is_file() and path.read_bytes() == data:
            os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))


def step_runtime(job, python, found):
    say(f'5/{STEPS} runtime: generating the runtime tables and compiling the runtime')
    build = job.tree / 'build'
    regenerate(job, python, 'scripts/prepare_runtime.py', [build / 'runtime_tables.h'], 'prepare-runtime')
    regenerate(job, python, 'scripts/prepare_romfs_backend.py',
               [build / 'romfs_config.h', romfs_folder(job) / 'runtime-index.bin'], 'prepare-romfs')
    regenerate(job, python, 'scripts/prepare_shared_fonts.py', [build / 'shared_fonts_config.h'], 'prepare-fonts')
    make(job, python, found, 'runtime', f'-j{os.cpu_count() or 4}', 'runtime')


def record(app, work):
    """What made the app (update_runtime.py and MNG Launcher read them; build_app.record_update_source's keys)."""
    plist = Path(app) / 'Contents/Info.plist'
    info = {**plistlib.loads(plist.read_bytes()), **bundle.update_record(work, REPO, sys.executable)}
    commit = bundle.source_commit(REPO)
    plist.write_bytes(plistlib.dumps({**info, 'MNGSourceCommit': commit} if commit else info))


def step_app(job, python, found):
    check_space_for_app(job)
    say(f'6/{STEPS} app: packing the app (the RomFS is cloned on the same volume) and signing it')
    with bundle.staged(job.out) as partial:
        make(job, python, found, 'app', 'app', extra=[f'APP={partial}', f'ROM={job.game or ""}', f'KEYS={job.keys or ""}',
                                                        'SIGN=0'])   # the icon is read from the game file once
        for needed in ('Contents/Info.plist', 'Contents/MacOS/LM3', 'Contents/Resources/game/build/lm3-native'):
            if not (partial / needed).is_file():
                raise ValueError(f'make app made no {needed} in {partial}')
        # The RomFS image as Tears of the Kingdom's app carries it (build_app.data_bundle; user 2026-12-09: "统一 以后 不要问我 必须和
        # 塞尔达 统一！！！"): a bundle of its own, Contents/Helpers/GameData-<version>.bundle, signed once in the work folder and
        # kept while the image is the same; make app's clone gives way to a link to it, and the app's seal records only the
        # bundle's signature, so a packaging no longer hashes the image (tools/port_app/game_data.py). The image's SHA-256
        # is its index's, the one scripts/prepare_romfs_backend.py builds into the runtime.
        game_data.carry(partial, romfs_folder(job),
                        partial / f'Contents/Resources/game/extracted/{version_folder(job.shown)}/romfs/romfs.bin', job.shown,
                        BUNDLE_ID, job.work)
        record(partial, job.work)
        bundle.sign(partial, BUNDLE_ID, deep=False)
    bundle.register(job.out)
    say(f'6/{STEPS} app: {job.out}')


# --- the launcher's entry ---------------------------------------------------------------------------------------------

def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help=f'the base game ({TITLE}, card image or NSP)', update_required=False,
                       update_help=f'the 1.2.0 or 1.4.0 update NSP ({UPDATE_TITLE}); required')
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
    firmware, shared_fonts = adapter.given(args.firmware), adapter.given(args.shared_fonts)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE)
    return make_app(Job(game, update, keys, firmware, shared_fonts, out, work, *trees(work)))


def trees(work):
    """The copy every step runs in, and the same folder as make can name it."""
    from tools.port_app.make_path import make_path
    return work / TREE, make_path(work, TREE) / TREE


def make_app(job):
    """The six steps, each skipped when the work folder holds its verified result."""
    fonts = font_source(job)
    check_space(job)
    say(f'{APP_NAME}; work folder {job.work}')
    started = time.time()
    say(f'1/{STEPS} tools: copying the sources into {job.tree}')
    copy_tree(job.work)
    python, found, tool = step_tools(job)
    job = step_code(job, python, found)
    step_data(job, python, tool, fonts)
    step_shaders(job, python, found)
    step_runtime(job, python, found)
    step_app(job, python, found)
    say(f'Built: {job.out} in {(time.time() - started) / 60:.0f} min. It carries the game: the work folder {job.work} is '
        'needed again only to update or rebuild it.')
    return job.out


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    tree = Path(work) / TREE
    return adapter.version_blocker(app, APP_NAME, BUNDLE_ID, {shown: version_folder(shown) for shown in MAINS}, lambda folder, shown: [
        *adapter.extracted_files(tree, folder, shown, EXEFS),
        (tree / f'extracted/{folder}/elf/modules.json', f'{shown} code'),
        (tree / f'extracted/{folder}/romfs-source.json', f'{shown} RomFS')])


def update(app, work):
    """The installed app made again without the game files: the build's own steps from its work folder."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    make_app(Job(None, None, None, None, None, app, work, *trees(work), shown=adapter.app_version(app)))


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
