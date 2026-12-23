#!/usr/bin/env python3
"""MNG Launcher's build of Bayonetta 3 (games/by3): the launcher's arguments in, the README's steps run in order with the
work folder given, the app where the launcher asked for it.

    python3 games/by3/build.py <base.nsp|xci> -k <prod.keys> --update <1.2.0 update.nsp>
                               [--firmware <NCA folder> | --shared-fonts <fonts folder>] [--work <folder>] [-o <app>]

<game> is the base game (01004A4010FEA000, v65536; an eShop NSP, whose Program NCA is sparse, or a card image) and
--update its 1.2.0 update NSP (01004A4010FEA800, v131072): every code module comes from the update and the RomFS is the
two merged, so --update is required (assets/expected-v1.2.0.json pins all of it). The tickets of an NSP name its part of
the game (read without keys), so a swapped or foreign file stops before any step; the version is told by the hashes of
what is extracted, never by the file name, and anything but 1.2.0 stops there. Add-ons are refused with the reason.
The game draws with its own fonts (CHANGELOG, stage 4: the system fonts were never asked for), so the shared fonts are
optional: --firmware (scripts/extract_shared_fonts.py), a verified --shared-fonts folder, a card image's own update
partition, or the fonts an earlier build left in the work folder; without any the runtime stops with instructions if
the game ever asks for one.

The steps are the README's "Build and play", each skipped when its verified output is there:
  1/6 tools    the work folder's Python with requirements.txt (adapter.python_for); opus and libvpx from tools/deps
  2/6 code     scripts/extract_code.py on the update; third_party/d2r/patch_nso.py for sdk, subsdk0 and main
               (DM_RULESET=native DM_PRIVATE_GATES=0); every module checked against assets/expected-v1.2.0.json;
               scripts/prepare_modules.py (the modules' ELF and symbol inventory)
  3/6 data     scripts/merge_romfs.py (base + update, all six IVFC levels); the shared fonts when there are any
  4/6 shaders  make shader-tools (the prebuilt translator checked against its SHA-256; SPIRV-Cross at its pinned commit)
  5/6 runtime  make prepare; make patches and make mods (the same scripts, given the mods folder the app reads:
               <work>/../mods); scripts/make_res_patch.py 1600 900 (the launcher's fixed 900p); make -j runtime
  6/6 app      make app into <name>.app.partial, which takes the app's place only when it is complete
make runs in this folder with WORK set to the work folder (tools/port_app/make_path: a link when its path has a space), so
everything it makes lands there, as the scripts' outputs do; this folder is only read (no bytecode is written either).
make's checks of the rewrite (structck.py, equiv.py) are not run: equiv.py needs unicorn (requirements-dev.txt, not in
the Launcher's offline store), and a rewrite byte-identical to the pinned one is the rewrite those checks passed (README,
Stage 1). The app is small: its launcher runs the game from the work folder it names (BY3WorkFolder, as before, and
MNGWorkFolder), so the work folder must stay. It is signed with its bundle ID as the designated requirement and records
the checkout, the work folder and this Python (MNGSourceRepo, MNGWorkFolder, MNGBuildPython). The game keeps its saves in
~/Library/Application Support/MacNativeGames/BY3/profile and its shader cache in <work>/build/shader-cache, which a
rebuild does not touch.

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
APP_NAME = 'Bayonetta 3'                  # Makefile APP and CFBundleName
BUNDLE_ID = 'org.macnativegames.by3'      # Makefile app: CFBundleIdentifier
TREE = 'by3'                              # build_app.default_work's game name: MacNativeGames-work/by3
VERSION = 'v120'                          # the folders the scripts, the Makefile and the launcher use
MODULES = ('sdk', 'subsdk0', 'main')      # README: patch_nso.py for each, in this order
EXPECTED = json.loads((GAME / 'assets/expected-v1.2.0.json').read_text())
TITLE, UPDATE_TITLE = EXPECTED['title_id'], EXPECTED['update_title_id']
SHOWN = EXPECTED['display_version']
STEPS = 6
RESOLUTION = ('1600', '900')              # app/launcher.m fixed900_patch: patches/res-1600x900 first
REWRITE_ENV = {'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}   # README; CHANGELOG pitfalls: never the defaults
FONT_ROWS = ('bfttf_bytes', 'font_bytes', 'sha256')   # what scripts/prepare_runtime.py shared_fonts_config reads
NEEDS_UPDATE = (f'Bayonetta 3 is built as {SHOWN} (assets/expected-v1.2.0.json), whose code is only in the update: give '
                f'its {SHOWN} update NSP ({UPDATE_TITLE}) with --update')
NO_ADDONS = 'Bayonetta 3 takes no add-on packages (Prologue: Bayonetta Origins is a separate game): leave out --dlc'
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import adapter, bundle  # noqa: E402  MNG Launcher's side every port's build.py shares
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
    """make's variables: the work folder and its Python under a path without spaces, opus and libvpx (given, so the
    Makefile does not ask tools/deps through ../../tools/deps itself)."""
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


def exefs_folder(work):
    return Path(work) / f'extracted/{VERSION}/exefs'


def code_matches(job):
    """The extracted ExeFS is the pinned 1.2.0 one, file for file."""
    exefs = exefs_folder(job.work)
    names = sorted(p.name for p in exefs.iterdir()) if exefs.is_dir() else []
    return names == sorted(EXPECTED['exefs_sha256']) and all(
        matches(exefs / n, h) for n, h in EXPECTED['exefs_sha256'].items())


def code_done(job):
    """The update's ExeFS extracted from this very file (extract_code.py's manifest) and equal to the pinned one."""
    manifest = read_json(exefs_folder(job.work).parent / 'extraction-manifest.json')
    return adapter.same_source(manifest, job.update) and code_matches(job)


def rewritten_wrong(job):
    folder = job.work / f'rewritten/{VERSION}'
    return [m for m in MODULES if not matches(folder / f'{m}.patched.bin', EXPECTED['rewritten_sha256'][f'{m}.patched.bin'])]


def romfs_folder(work):
    return Path(work) / f'extracted/{VERSION}/romfs'


def romfs_done(job):
    """The RomFS merged from these two files, its six IVFC levels verified, equal to the pinned image."""
    romfs = romfs_folder(job.work)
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
    return Path(work) / 'extracted/firmware/shared-fonts'   # scripts/prepare_runtime.py shared_fonts_config


def mods_folder(work):
    """The player's mods: next to the work folder, where app/launcher.m mods_folder() looks (<work>/../mods)."""
    return Path(work).parent / 'mods'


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
        raise ValueError(f'{path.name} is {mine[0]} of Bayonetta 3, not {other[want]}: give it {where}')
    raise ValueError(f'{path.name} is not Bayonetta 3 ({TITLE}): its tickets name {", ".join(titles)}')


def font_source(job):
    """Where the fonts come from: firmware, shared, kept, card or none (the game does without; refused only when a
    given source is unusable)."""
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
    if job.game and job.game.suffix.lower() == '.xci':
        return 'card'
    return 'none'


def free_gb(path):
    path = Path(path)
    while not path.exists():
        path = path.parent
    return shutil.disk_usage(path).free / 2**30


def check_space(job):
    """The merged RomFS (15.0 GB) and the runtime in the work folder; the app itself is small."""
    need = 2 + (0 if romfs_done(job) else EXPECTED['romfs']['size'] / 2**30 + 1)
    if free_gb(job.work) < need:
        raise ValueError(f'needs about {need:.0f} GB free for the work folder {job.work} ({free_gb(job.work):.0f} GB free)')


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


def extract_code(job, python):
    adapter.need_game(job.update, f'{SHOWN} code')
    say(f'2/{STEPS} code: extracting and verifying the {SHOWN} code from {job.update.name}')
    exefs = exefs_folder(job.work)
    shutil.rmtree(exefs, ignore_errors=True)   # extract_code.py refuses an existing output
    (exefs.parent / 'extraction-manifest.json').unlink(missing_ok=True)
    exefs.parent.mkdir(parents=True, exist_ok=True)
    run([python, '-B', 'scripts/extract_code.py', job.update, '--keys', job.keys, '--output', exefs], job.work,
        'extract-code')
    if not code_matches(job):
        raise ValueError(f'{job.update.name} is not the {SHOWN} update: its code matches none of '
                         f'assets/expected-v1.2.0.json')


def rewrite(job, python, wrong):
    say(f'2/{STEPS} code: rewriting {", ".join(wrong)} for Apple silicon (a few minutes)')
    folder = job.work / f'rewritten/{VERSION}'
    env = {**os.environ, 'PYTHONDONTWRITEBYTECODE': '1', **REWRITE_ENV}
    for module in wrong:
        (folder / f'{module}.patched.bin').unlink(missing_ok=True)
        run([python, '-B', 'third_party/d2r/patch_nso.py', exefs_folder(job.work) / module, folder, module], job.work,
            f'rewrite-{module}', env=env)
    still = rewritten_wrong(job)
    if still:
        raise ValueError(f'the rewritten {", ".join(still)} differs from the reference rewrite (assets/expected-v1.2.0.json)')


def step_code(job, python):
    fresh = not code_done(job)
    if fresh:
        extract_code(job, python)
    else:
        say(f'2/{STEPS} code: the {SHOWN} code is already extracted and verified')
    wrong = rewritten_wrong(job)
    if wrong:
        rewrite(job, python, wrong)
    else:
        say(f'2/{STEPS} code: the rewritten modules are already verified')
    elf = job.work / f'extracted/{VERSION}/elf'
    if fresh or wrong or not (elf / 'modules.json').is_file():
        run([python, '-B', 'scripts/prepare_modules.py', exefs_folder(job.work), '--output', elf], job.work, 'modules')
    say(f'2/{STEPS} code: verified (ExeFS and rewrite match assets/expected-v1.2.0.json)')


def step_romfs(job, python):
    romfs = romfs_folder(job.work)
    if romfs_done(job):
        say(f'3/{STEPS} data: the RomFS is already merged and verified')
        return
    adapter.need_game(job.game, f'{SHOWN} RomFS')
    say(f'3/{STEPS} data: merging the base and {SHOWN} RomFS and verifying all six IVFC levels '
        f'({EXPECTED["romfs"]["size"] / 2**30:.0f} GB; several minutes)')
    shutil.rmtree(romfs, ignore_errors=True)   # merge_romfs.py refuses an existing output
    romfs.parent.mkdir(parents=True, exist_ok=True)
    run([python, '-B', 'scripts/merge_romfs.py', job.game, job.update, '--keys', job.keys, '--output', romfs],
        job.work, 'romfs')
    if not romfs_done(job):
        raise ValueError(f'the RomFS differs from the reference {SHOWN} (assets/expected-v1.2.0.json)')


def step_fonts(job, python, fonts):
    target = fonts_folder(job.work)
    if fonts == 'none':
        say(f'3/{STEPS} data: no system fonts given; the game uses its own (give --firmware or --shared-fonts to add them)')
        return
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
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        run([python, '-B', 'scripts/extract_shared_fonts.py', '--keys', job.keys, *source, '--output', target], job.work,
            'shared-fonts')
    except ValueError:
        if fonts == 'firmware':
            raise
        shutil.rmtree(target, ignore_errors=True)   # a card without its update partition: the game does without
        say(f'3/{STEPS} data: WARNING: {job.game.name} holds no system fonts ({job.work / "logs/shared-fonts.log"}); '
            'the game uses its own')
        return
    if not fonts_ok(target):
        raise ValueError(f'the shared fonts extracted from {source[1]} do not check out ({target})')


def step_shaders(job, python, found):
    say(f'4/{STEPS} shaders: the shader translator (checked against its SHA-256) and SPIRV-Cross; the game translates '
        'its shaders as it meets them and keeps them in its shader cache')
    make(job, python, found, 'shader-tools', 'shader-tools')


def step_mods(job, python):
    """make patches and make mods, given the mods folder the app reads instead of this folder's mods/."""
    mods = mods_folder(job.work)
    run([python, '-B', 'scripts/prepare_patches.py', mods / SHOWN, '--work', job.work], job.work, 'patches')
    run([python, '-B', 'scripts/make_res_patch.py', *RESOLUTION, '--work', job.work], job.work, 'res-patch')
    romfs_mods = sorted(p for p in mods.glob('*/romfs') if p.is_dir()) if mods.is_dir() else []
    for folder in romfs_mods:
        run([python, '-B', 'scripts/make_mod_manifest.py', folder, '--romfs', romfs_folder(job.work)], job.work,
            f'mod-{folder.parent.name}')
    exefs = sorted(p.parents[1].name for p in (mods / SHOWN).glob('*/exefs/*.pchtxt'))
    say(f'5/{STEPS} runtime: patches {", ".join(exefs) or "none"} from {mods / SHOWN} and the fixed 900p one; '
        f'RomFS mods {", ".join(p.parent.name for p in romfs_mods) or "none"} from {mods}')


def step_runtime(job, python, found):
    say(f'5/{STEPS} runtime: generating the runtime tables, the patches and compiling the runtime')
    make(job, python, found, 'prepare', 'prepare')
    step_mods(job, python)
    make(job, python, found, 'runtime', f'-j{os.cpu_count() or 4}', 'runtime')


def record(app, work):
    """What made the app (update_runtime.py and MNG Launcher read them; build_app.record_update_source's keys), and the
    work folder the launcher runs the game from (BY3WorkFolder: make wrote the path it was given, a link when the real
    one has a space)."""
    plist = Path(app) / 'Contents/Info.plist'
    info = {**plistlib.loads(plist.read_bytes()), 'BY3WorkFolder': str(work),
            **bundle.update_record(work, REPO, sys.executable)}
    commit = bundle.source_commit(REPO)
    plist.write_bytes(plistlib.dumps({**info, 'MNGSourceCommit': commit} if commit else info))


def step_app(job, python, found):
    say(f'6/{STEPS} app: compiling the launcher and packing the app (it runs the game from the work folder)')
    with bundle.staged(job.out) as partial:
        make(job, python, found, 'app', 'app', extra=[f'APP={partial}', f'GAME={job.update or ""}', f'KEYS={job.keys or ""}'])
        if not (partial / 'Contents/Info.plist').is_file():
            raise ValueError(f'make app made no app at {partial}')
        record(partial, job.work)
        bundle.sign(partial, BUNDLE_ID, deep=False)
    bundle.register(job.out)
    say(f'6/{STEPS} app: {job.out}')


# --- the launcher's entry ---------------------------------------------------------------------------------------------

def build(argv=None):
    p = adapter.parser(__doc__)
    adapter.add_inputs(p, game_help=f'the base game ({TITLE}, NSP or XCI)', update_required=False,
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
    say(f'Bayonetta 3 {SHOWN}; work folder {job.work}')
    started = time.time()
    python, found = step_tools(job)
    step_code(job, python)
    step_romfs(job, python)
    step_fonts(job, python, fonts)
    step_shaders(job, python, found)
    step_runtime(job, python, found)
    step_app(job, python, found)
    say(f'Built: {job.out} in {(time.time() - started) / 60:.0f} min. It runs the game from the work folder {job.work}: '
        'keep it.')
    return job.out


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def blocker(app, work):
    """'' when the app can be made again from its work folder without the game files, else why it cannot."""
    return adapter.app_blocker(app, APP_NAME, BUNDLE_ID,
                               adapter.extracted_files(work, VERSION, SHOWN, EXPECTED['exefs_sha256'], fonts=False))


def update(app, work):
    """The installed app made again without the game files: the build's own steps from its work folder."""
    app, work = adapter.ready_to_update(app, work, blocker=blocker)
    make_app(Job(None, None, None, None, None, app, work))


def main(argv=None):
    return adapter.main(build, update, argv)


if __name__ == '__main__':
    raise SystemExit(main())
