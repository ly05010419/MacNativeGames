#!/usr/bin/env python3
"""MNG Launcher's build of Unicorn Overlord (圣兽之王, games/unicorn): the launcher's arguments in, the README's steps run
in order with the work folder given, the app where the launcher asked for it.

    python3 games/unicorn/build.py <base 1.0.0.nsp|xci> -k <prod.keys> --update <1.05 update.nsp> [--dlc <add-on.nsp> ...]
                                   [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

Only the Asia version 1.05 is supported: <game> is the base game (010054B01AD92000) and --update its 1.05 update
(010054B01AD92800, v262144), so --update is required (assets/expected-v1.05.json pins the code from the update and the
RomFS of both merged). The tickets of an NSP name its part of the game (read without keys), so a swapped file or another
region's game (another title ID) stops before any step; the version is told by the hashes of what is extracted, never by
the file name. --dlc takes the two add-ons (010054B01AD93001, 010054B01AD93002), each pinned by its package hash; the
app reports exactly the ones given (a build without --dlc removes those an earlier build extracted). An .nsz is
decompressed with nsz first (into <work>/containers), as the README does by hand. The game draws with its own fonts: the
system shared fonts are optional (--firmware, a verified --shared-fonts folder, or the ones an earlier build left).

The steps are the README's, each skipped when its verified output is there:
  1/6 tools    the work folder's Python with requirements.txt (adapter.python_for); opus and libvpx from tools/deps
  2/6 code     (nsz -D for an .nsz) scripts/extract_exefs.py --update; third_party/d2r/patch_nso.py and structck.py for
               main and sdk; every module checked against assets/expected-v1.05.json
  3/6 data     scripts/merge_romfs.py (base + update, all six IVFC levels); the shared fonts; scripts/extract_addons.py
  4/6 shaders  make shader-tools (the prebuilt translator checked against its SHA-256; SPIRV-Cross from third_party)
  5/6 runtime  make prepare; make -j runtime
  6/6 app      the icon from the base game's control data (scripts/extract_app_icon.py, optional); make app into
               <name>.app.partial, which takes the app's place only when it is complete
make and the scripts run in this folder with the work folder given (WORK, --output, DM_ROOT; tools/port_app/make_path
when its path has a space), so everything lands there; this folder is only read (no bytecode is written either).
third_party/d2r/equiv.py (the rewrite's equivalence check) is not run: it needs unicorn (requirements-dev.txt, not in
the Launcher's offline store), and a rewrite byte-identical to the pinned one is the rewrite that check passed.

The app is small: it runs <work>/build/unicorn-native in the work folder (app/launcher.m reads UnicornWorkFolder), where
the game data, the saves (user-data/save), the shader cache and boot.log stay, so the work folder must be kept. The app
is signed with its bundle ID as the designated requirement and records the checkout, the work folder and this Python
(MNGSourceRepo, MNGWorkFolder, MNGBuildPython).

update_runtime.py updates the installed app without the game files (blocker, update): the same steps from the work folder
the app records, with the add-ons the last build extracted. A step whose verified result is not there stops before it
clears anything (adapter.need_game)."""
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
APP_NAME = 'Unicorn Overlord'               # app/Info.plist CFBundleExecutable
BUNDLE_ID = 'org.macnativegames.unicorn'    # app/Info.plist CFBundleIdentifier
TREE = 'unicorn'                            # build_app.default_work's game name: MacNativeGames-work/unicorn
VERSION = 'v262144'                         # runtime/game_version.h TOTK_GAME_DIR
EXPECTED = json.loads((GAME / 'assets/expected-v1.05.json').read_text())
TITLE = EXPECTED['title_id']                # 010054B01AD92000 (Asia)
UPDATE_TITLE = '010054B01AD92800'           # scripts/extract_exefs.py program_nca
ADDONS = {e['title_id']: index for index, e in EXPECTED['aoc'].items()}
SHOWN = EXPECTED['display_version']
MODULES = ('main', 'sdk')
STEPS = 6
FONT_ROWS = ('bfttf_bytes', 'font_bytes', 'sha256')   # what scripts/prepare_runtime.py shared_fonts_config reads
ADDON_LIMIT = 256 << 20   # an add-on package is a few KB (a 652-byte RomFS): a bigger file is not one
INPUTS = ('Makefile', 'requirements.txt', 'scripts/*.py', 'third_party/d2r/*.py', 'assets/expected-v1.05.json')
NEEDS_UPDATE = (f'Unicorn Overlord is built as {SHOWN} (Asia, {TITLE}; assets/expected-v1.05.json): give its {SHOWN} '
                f'update NSP ({UPDATE_TITLE}) with --update')
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle  # noqa: E402  MNG Launcher's side every port's build.py shares
from tools.port_app.adapter import say  # noqa: E402


@dataclass(frozen=True)
class Job:
    game: Path
    update: Path
    keys: Path
    dlc: tuple          # the add-on packages; None in an update: the ones the work folder holds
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
    """One step in this folder, its output in <work>/logs/<name>.log; a failure is a ValueError with the log's end.
    DM_ROOT is the work folder: structck.py keeps its disassembly cache under it (README)."""
    with heartbeat():
        adapter.run_logged(cmd, work, name, env={'DM_ROOT': str(work), **(env or {})}, cwd=GAME)


def make_vars(job, python, deps):
    """make's variables: the work folder and its Python under a path without spaces, opus and libvpx given (so the
    Makefile does not ask ../../tools/deps itself)."""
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


def code_done(job, update):
    """The update's ExeFS extracted from this very file and equal to the pinned 1.05 one."""
    folder = job.work / f'extracted/{VERSION}'
    return (adapter.same_source(read_json(folder / 'extraction-manifest.json'), update)
            and all(matches(folder / 'exefs' / n, h) for n, h in EXPECTED['exefs_sha256'].items()))


def rewrite_wrong(job):
    """The modules whose rewrite is not the pinned one, or lacks the tables scripts/prepare_runtime.py reads."""
    folder = job.work / f'rewritten/{VERSION}'
    return [m for m in MODULES if not (matches(folder / f'{m}.patched.bin', EXPECTED['rewritten_sha256'][f'{m}.patched.bin'])
                                       and (folder / f'{m}.fixups.tsv').is_file() and (folder / f'{m}.gates.tsv').is_file())]


def romfs_done(job, game, update):
    """The RomFS merged from these two files, its six IVFC levels verified, equal to the pinned image."""
    romfs = job.work / f'extracted/{VERSION}/romfs'
    index = read_json(romfs / 'index.json')
    try:
        size = (romfs / 'romfs.bin').stat().st_size
    except OSError:
        return False
    return (index.get('status') == 'pass' and index.get('romfs_sha256') == EXPECTED['romfs']['sha256']
            and size == EXPECTED['romfs']['size'] and adapter.same_source(index.get('base'), game)
            and adapter.same_source(index.get('update'), update))


def kept_addons(work):
    """The add-ons the last build extracted, as an update names them: by index, without their packages."""
    folder = Path(work) / f'extracted/{VERSION}/aoc'
    return {index: None for index in EXPECTED['aoc'] if (folder / index).is_dir()}


def addons_done(job, packages):
    """<work>/extracted/v262144/aoc holds exactly these packages' add-ons, each extracted and verified from them."""
    folder = job.work / f'extracted/{VERSION}/aoc'
    have = sorted(p.name for p in folder.iterdir()) if folder.is_dir() else []
    if have != sorted(packages):
        return False
    for index, package in packages.items():
        report, pin = read_json(folder / index / 'index.json'), EXPECTED['aoc'][index]
        if not (report.get('status') == 'pass' and (package is None or report.get('source') == str(package))
                and matches(folder / index / 'romfs.bin', pin['sha256'])):
            return False
    return True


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

def titles(path):
    import build_app
    return build_app.ticket_title_ids(path)


def check_package(path, want):
    """An NSP's tickets name its part of the game (build_app.ticket_title_ids, read without keys): the other part, an
    add-on, or another game (another region's among them) is refused here. A card image or an NSP without tickets is
    checked by the extraction."""
    found = titles(path)
    if not found or want in found:
        return
    parts = {TITLE: 'the base game', UPDATE_TITLE: 'the update', **{t: f'add-on {i}' for t, i in ADDONS.items()}}
    mine = [parts[t] for t in found if t in parts]
    if mine:
        where = {'the base game': 'as the first file', 'the update': 'with --update'}.get(mine[0], 'with --dlc')
        raise ValueError(f'{path.name} is {mine[0]} of Unicorn Overlord, not {parts[want]}: give it {where}')
    raise ValueError(f'{path.name} is not Unicorn Overlord (Asia, {TITLE}): its tickets name {", ".join(found)}; '
                     f'only the Asia version {SHOWN} is supported')


def check_addon(path):
    """An add-on package: its tickets (when it has any) name one of the two add-ons."""
    found = titles(path)
    if found and not set(found) & set(ADDONS):
        if TITLE in found or UPDATE_TITLE in found:
            check_package(path, next(iter(ADDONS)))
        raise ValueError(f'{path.name} is not an add-on of Unicorn Overlord (Asia, {TITLE}): its tickets name '
                         f'{", ".join(found)}')


def addon_index(path):
    """Which of the two pinned add-ons the package is (assets/expected-v1.05.json package_sha256)."""
    if path.stat().st_size > ADDON_LIMIT:
        raise ValueError(f'{path.name} is not an add-on of Unicorn Overlord {SHOWN}: too large for one')
    digest = sha256(path)
    for index, pin in EXPECTED['aoc'].items():
        if pin['package_sha256'] == digest:
            return index
    raise ValueError(f'{path.name} is not one of the two add-ons of Unicorn Overlord {SHOWN} (its SHA-256 matches none '
                     'in assets/expected-v1.05.json; a repacked package is not accepted)')


def font_source(job):
    """Where the fonts come from: none is fine, the game draws with its own (README)."""
    if job.firmware:
        if not job.firmware.is_dir():
            raise ValueError(f'no such folder: {job.firmware}')
        return 'firmware'
    if job.shared_fonts:
        if not fonts_ok(job.shared_fonts):
            raise ValueError(f'{job.shared_fonts}: expected the six shared fonts with their manifest.json '
                             '(scripts/extract_shared_fonts.py writes both)')
        return 'shared'
    return 'kept' if fonts_ok(fonts_folder(job.work)) else 'none'


def free_gb(path):
    path = Path(path)
    while not path.exists():
        path = path.parent
    return shutil.disk_usage(path).free / 2**30


def check_space(job):
    """The RomFS (3.3 GB) in the work folder; the app refers to it there (nothing is copied next to the app)."""
    need = 1 + (0 if romfs_done(job, job.game, job.update) else EXPECTED['romfs']['size'] / 2**30 + 1)
    if free_gb(job.work) < need:
        raise ValueError(f'needs about {need:.0f} GB free for the work folder {job.work} ({free_gb(job.work):.0f} GB free)')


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
    for tool in ('clang', 'llvm-objdump'):   # llvm-objdump: third_party/d2r/structck.py
        if subprocess.run(['xcrun', '--find', tool], capture_output=True).returncode:
            raise ValueError(f'the Xcode command line tools are missing ({tool}): xcode-select --install')


def step_tools(job):
    say(f'1/{STEPS} tools: the Python environment, opus and libvpx')
    toolchain()
    python = python_env(job.work)
    found = deps()
    say(f'1/{STEPS} tools: ready ({python})')
    return python, found


def unpacked(job, python, path, role):
    """An .nsz as the NSP it holds (nsz -D, its NCA hashes verified), kept in <work>/containers/<role> and reused while
    the .nsz is the same file; any other file (and none, in an update) as it is."""
    if path is None or path.suffix.lower() != '.nsz':
        return path
    folder = job.work / 'containers' / role
    output, record = folder / f'{path.stem}.nsp', folder / f'{path.stem}.json'
    stamp = adapter.stamp(path)
    if output.is_file() and read_json(record).get('source') == stamp:
        return output
    say(f'2/{STEPS} code: decompressing {path.name} (nsz, its NCA hashes verified)')
    output.unlink(missing_ok=True)
    folder.mkdir(parents=True, exist_ok=True)
    nsz = Path(python).parent / 'nsz'
    run([nsz, '-D', '--keys', job.keys, '-o', folder, path], job.work, f'nsz-{role}-{path.stem}')
    if not output.is_file():
        raise ValueError(f'nsz made no {output.name} from {path.name}')
    record.write_text(json.dumps({'source': stamp}) + '\n')
    return output


def step_code(job, python):
    """The containers as NSP, the 1.05 ExeFS, the rewrite of main and sdk. Returns (base, update, add-ons by index)."""
    game = unpacked(job, python, job.game, 'base')
    update = unpacked(job, python, job.update, 'update')
    packages = kept_addons(job.work) if job.dlc is None else {}
    for dlc in job.dlc or ():
        package = unpacked(job, python, dlc, 'dlc')
        index = addon_index(package)
        if index in packages:
            raise ValueError(f'{dlc.name} is add-on {index} again: give each add-on once')
        packages[index] = package
    folder = job.work / f'extracted/{VERSION}'
    if code_done(job, update):
        say(f'2/{STEPS} code: the {SHOWN} code is already extracted and verified')
    else:
        adapter.need_game(update, f'{SHOWN} code')
        say(f'2/{STEPS} code: extracting and verifying the {SHOWN} code from {job.update.name}')
        shutil.rmtree(folder / 'exefs', ignore_errors=True)
        (folder / 'extraction-manifest.json').unlink(missing_ok=True)
        run([python, '-B', 'scripts/extract_exefs.py', update, '--update', '--keys', job.keys, '--output',
             folder / 'exefs'], job.work, 'extract-exefs')
        if not code_done(job, update):
            raise ValueError(f'{job.update.name} is not the {SHOWN} update ({VERSION}): its code matches none of '
                             'assets/expected-v1.05.json; only the Asia version 1.05 is supported')
    wrong = rewrite_wrong(job)
    if not wrong:
        say(f'2/{STEPS} code: the rewritten modules are already verified')
        return game, update, packages
    out = job.work / f'rewritten/{VERSION}'
    out.mkdir(parents=True, exist_ok=True)
    for module in wrong:
        say(f'2/{STEPS} code: rewriting {module} for Apple silicon and checking its structure')
        nso = folder / 'exefs' / module
        run([python, '-B', 'third_party/d2r/patch_nso.py', nso, out, module], job.work, f'rewrite-{module}')
        run([python, '-B', 'third_party/d2r/structck.py', out, module, nso], job.work, f'structck-{module}')
    wrong = rewrite_wrong(job)
    if wrong:
        raise ValueError(f'the rewritten {", ".join(wrong)} differs from the reference rewrite (assets/expected-v1.05.json)')
    say(f'2/{STEPS} code: verified (ExeFS and rewrite match assets/expected-v1.05.json)')
    return game, update, packages


def step_romfs(job, python, game, update):
    romfs = job.work / f'extracted/{VERSION}/romfs'
    if romfs_done(job, game, update):
        say(f'3/{STEPS} data: the RomFS is already merged and verified')
        return
    adapter.need_game(game, f'{SHOWN} RomFS')
    say(f'3/{STEPS} data: merging the base and {SHOWN} RomFS and verifying all six IVFC levels '
        f'({EXPECTED["romfs"]["size"] / 2**30:.1f} GB; several minutes)')
    shutil.rmtree(romfs, ignore_errors=True)
    run([python, '-B', 'scripts/merge_romfs.py', game, update, '--keys', job.keys, '--output', romfs], job.work, 'romfs')
    if not romfs_done(job, game, update):
        raise ValueError(f'the merged RomFS differs from the reference {SHOWN} (assets/expected-v1.05.json): '
                         f'{job.game.name} is not the base game of the Asia version')


def step_fonts(job, python, fonts):
    target = fonts_folder(job.work)
    if fonts == 'none':
        shutil.rmtree(target, ignore_errors=True)   # an unfinished extraction: scripts/prepare_runtime.py would stop on it
        say(f'3/{STEPS} data: no system shared fonts (the game draws with its own)')
    elif fonts == 'kept':
        say(f'3/{STEPS} data: the shared fonts are already in the work folder')
    elif fonts == 'shared':
        if not (fonts_ok(target) and read_json(target / 'manifest.json') == read_json(job.shared_fonts / 'manifest.json')):
            shutil.rmtree(target, ignore_errors=True)
            shutil.copytree(job.shared_fonts, target)
        say(f'3/{STEPS} data: shared fonts from {job.shared_fonts}')
    else:
        say(f'3/{STEPS} data: extracting the system shared fonts from {job.firmware}')
        shutil.rmtree(target, ignore_errors=True)
        run([python, '-B', 'scripts/extract_shared_fonts.py', '--keys', job.keys, '--firmware', job.firmware,
             '--output', target], job.work, 'shared-fonts')
        if not fonts_ok(target):
            raise ValueError(f'the shared fonts extracted from {job.firmware} do not check out ({target})')


def step_addons(job, python, packages):
    folder = job.work / f'extracted/{VERSION}/aoc'
    if addons_done(job, packages):
        say(f'3/{STEPS} data: add-on {", ".join(sorted(packages))} already extracted and verified' if packages
            else f'3/{STEPS} data: no add-ons')
        return
    adapter.need_game(job.game, 'add-ons')
    shutil.rmtree(folder, ignore_errors=True)
    if not packages:
        say(f'3/{STEPS} data: no add-ons (the ones an earlier build extracted are removed)')
        return
    say(f'3/{STEPS} data: extracting and verifying add-on {", ".join(sorted(packages))}')
    run([python, '-B', 'scripts/extract_addons.py', *(packages[i] for i in sorted(packages)), '--keys', job.keys,
         '--output', folder], job.work, 'addons')
    if not addons_done(job, packages):
        raise ValueError(f'the extracted add-ons differ from assets/expected-v1.05.json ({folder})')


def step_shaders(job, python, found):
    say(f'4/{STEPS} shaders: the shader translator (checked against its SHA-256) and SPIRV-Cross; the game translates '
        'its shaders as it meets them and keeps them in its shader cache')
    make(job, python, found, 'shader-tools', 'shader-tools')


def step_runtime(job, python, found):
    say(f'5/{STEPS} runtime: generating the runtime tables and compiling the runtime')
    make(job, python, found, 'prepare', 'prepare')
    make(job, python, found, 'runtime', f'-j{os.cpu_count() or 4}', 'runtime')


def record_inputs(work):
    """<work>/build-inputs.sha256: the README's fingerprint of what made this build (shasum -a 256's format)."""
    files = sorted({p for pattern in INPUTS for p in GAME.glob(pattern) if p.is_file()})
    (Path(work) / 'build-inputs.sha256').write_text(
        ''.join(f'{sha256(p)}  {p.relative_to(GAME).as_posix()}\n' for p in files))


def app_icon(job, python, game):
    """<work>/build/AppIcon.icns from the base game's own control data (scripts/extract_app_icon.py), kept for the next
    build; MNG Launcher draws the game's case from it. None when the file gives none, and in an update (game is None)
    after a build that found none: the app still plays."""
    icon = job.work / 'build/AppIcon.icns'
    if icon.is_file():
        return icon
    if game is None:
        return None
    icon.parent.mkdir(parents=True, exist_ok=True)
    try:
        run([python, '-B', 'scripts/extract_app_icon.py', game, '--keys', job.keys, '--title', TITLE, '--output', icon],
            job.work, 'app-icon')
    except ValueError:
        icon.unlink(missing_ok=True)
    if icon.is_file():
        return icon
    say(f'6/{STEPS} app: no icon from the game file, the app gets the default one (logs/app-icon.log)')
    return None


def record(app, work, icon=None):
    """The work folder the app runs from (UnicornWorkFolder: make app writes the path make saw, a link when the real one
    has a space), what made it (update_runtime.py and MNG Launcher read them; build_app.record_update_source's keys) and
    the icon it carries."""
    plist = Path(app) / 'Contents/Info.plist'
    name = bundle.icon(icon, Path(app) / 'Contents/Resources', 'AppIcon')
    info = {**plistlib.loads(plist.read_bytes()), 'UnicornWorkFolder': str(work),
            **bundle.update_record(work, REPO, sys.executable), **({'CFBundleIconFile': name} if name else {})}
    commit = bundle.source_commit(REPO)
    plist.write_bytes(plistlib.dumps({**info, 'MNGSourceCommit': commit} if commit else info))


def step_app(job, python, found, game):
    say(f'6/{STEPS} app: compiling the launcher and packing the app (it runs the game from the work folder)')
    record_inputs(job.work)
    icon = app_icon(job, python, game)
    with bundle.staged(job.out) as partial:
        make(job, python, found, 'app', 'app', extra=[f'APP={partial}'])
        if not (partial / 'Contents/Info.plist').is_file():
            raise ValueError(f'make app made no app at {partial}')
        record(partial, job.work, icon)
        bundle.sign(partial, BUNDLE_ID, deep=False)
    bundle.register(job.out)
    say(f'6/{STEPS} app: {job.out}')


# --- the launcher's entry ---------------------------------------------------------------------------------------------

def arguments(argv):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help=f'the base game ({TITLE}, Asia; NSP, NSZ or XCI)', update_required=False,
                       update_help=f'the {SHOWN} update NSP or NSZ ({UPDATE_TITLE}); required')
    p.add_argument('--dlc', type=Path, action='append', default=[],
                   help='an add-on package (NSP or NSZ): 010054B01AD93001 or 010054B01AD93002; repeat for both')
    adapter.add_fonts(p)
    adapter.add_output(p, APP_NAME, TREE)
    return p.parse_args(argv)


def inputs(args):
    """The checked inputs, before the work folder is made: one ERROR line for anything this build cannot take."""
    if not args.update:
        raise ValueError(NEEDS_UPDATE)
    for path in (args.game, args.update, *args.dlc):
        if path.suffix.lower() == '.xcz':
            raise ValueError(f'{path.name} is an XCZ: convert it to an XCI first')
    game, keys, update = adapter.inputs(args)
    dlc = tuple(adapter.given(d) for d in args.dlc)
    for path in dlc:
        if not path.is_file():
            raise ValueError(f'no such file: {path}')
    check_package(game, TITLE)
    check_package(update, UPDATE_TITLE)
    for path in dlc:
        check_addon(path)
        if path.suffix.lower() != '.nsz':   # an .nsz is told once it is decompressed
            addon_index(path)
    return game, keys, update, dlc


def build(argv=None):
    args = arguments(argv)
    game, keys, update, dlc = inputs(args)
    out, work = adapter.output_and_work(args, game, APP_NAME, TREE)
    return make_app(Job(game, update, keys, dlc, adapter.given(args.firmware), adapter.given(args.shared_fonts), out, work))


def make_app(job):
    """The six steps, each skipped when the work folder holds its verified result."""
    fonts = font_source(job)
    check_space(job)
    say(f'Unicorn Overlord {SHOWN} (Asia); work folder {job.work}')
    started = time.time()
    python, found = step_tools(job)
    game, update, packages = step_code(job, python)
    step_romfs(job, python, game, update)
    step_fonts(job, python, fonts)
    step_addons(job, python, packages)
    step_shaders(job, python, found)
    step_runtime(job, python, found)
    step_app(job, python, found, game)
    say(f'Built: {job.out} in {(time.time() - started) / 60:.0f} min. It runs the game from the work folder {job.work}, '
        'which holds the game data and the saves: keep it')
    return job.out


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.app_blocker(app, APP_NAME, BUNDLE_ID,
                               adapter.extracted_files(work, VERSION, SHOWN, EXPECTED['exefs_sha256'], fonts=False))


def update(app, work):
    """The installed app made again without the game files: the build's own steps from its work folder."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    make_app(Job(None, None, None, None, None, None, app, work))


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
