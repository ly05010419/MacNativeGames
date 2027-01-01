"""The packaging plumbing of the ports MNG Launcher builds through their own build.py (tools/port_app/__init__.py): Super
Mario Odyssey (scripts/package_native_app.py), Animal Crossing (scripts/package_native_app.py) and Echoes of Wisdom
(scripts/package_app.py). Each packager keeps what its app carries, its checks of it and its Info.plist values; these
are the steps every one of them takes the same way.

The signing and the update keys are the ones build_app.py gives the Zelda games (sign_app, record_update_source);
tests/test_port_app.py checks both say the same. Packaging again keeps the installed app's folder and the files it has
unchanged, as build_app.install_app does for them (install_app here). build_app.py is not imported here: it would bring
games/totk's scripts into these ports' packaging."""
from contextlib import contextmanager
import glob
import os
from pathlib import Path
import plistlib
import shutil
import stat
import subprocess
import sys
import time

from tools import app_info, app_strays, code_number, finder_marks, first_start
from tools.app_seal import seal_problem

REPO = Path(__file__).resolve().parents[2]
LSREGISTER = Path('/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister')
CLANG = ('xcrun', 'clang', '-O2', '-Wall', '-Wextra', '-Werror')


def clone_file(source, target):
    """An APFS copy-on-write clone of one file (no extra space; a link is followed), a plain copy where cp -c cannot."""
    target = Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    if subprocess.run(['/bin/cp', '-c', str(source), str(target)], capture_output=True).returncode != 0:
        shutil.copy2(source, target)


def clone_tree(source, target):
    """A file or a whole folder as APFS clones (cp -cRp: links inside stay links; on another volume cp copies)."""
    target = Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(['/bin/cp', '-cRp', str(source), str(target)], check=True)


def compile_launcher(source, output, *, defines=(), frameworks=()):
    """The app launcher (its C file includes shared/app/app_launcher.h through a link beside it), warnings as errors."""
    subprocess.run([*CLANG, *(f'-D{d}' for d in defines), str(source), *(a for f in frameworks for a in ('-framework', f)),
                    '-o', str(output)], check=True)


def icon(source, resources, name):
    """The app icon as Contents/Resources/<name>.icns: an .icns cloned, any other image converted (sips). The name for
    CFBundleIconFile, or None when there is no source."""
    if not source or not Path(source).is_file():
        return None
    target = Path(resources) / f'{name}.icns'
    if Path(source).suffix.lower() == '.icns':
        clone_file(source, target)
    else:
        target.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['sips', '-s', 'format', 'icns', str(source), '--out', str(target)], check=True,
                       stdout=subprocess.DEVNULL)
    return name


def bundle_info(*, executable, bundle_id, name, display_name, version, build, minimum_system, icon_file=None):
    """The Info.plist keys every port's app has."""
    info = {
        'CFBundleDevelopmentRegion': 'en', 'CFBundleDisplayName': display_name, 'CFBundleExecutable': executable,
        'CFBundleIdentifier': bundle_id, 'CFBundleInfoDictionaryVersion': '6.0', 'CFBundleName': name,
        'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': version, 'CFBundleVersion': build,
        'LSApplicationCategoryType': 'public.app-category.games', 'LSMinimumSystemVersion': minimum_system,
        'NSHighResolutionCapable': True,
    }
    return {**info, 'CFBundleIconFile': icon_file} if icon_file else info


def deployment_target():
    """The macOS the app targets: MACOSX_DEPLOYMENT_TARGET of the build, else 26.0."""
    return os.environ.get('MACOSX_DEPLOYMENT_TARGET', '26.0')


def source_commit(repo=REPO):
    """The source's commit in seven digits, as build_app.source_commit: of MNG Launcher's own copy of the source, which has
    no .git, the one its .mng-source-commit names. None where neither says."""
    marker = Path(repo) / '.mng-source-commit'
    if marker.is_file():
        return marker.read_text().strip()[:7]
    done = subprocess.run(['git', '-C', str(repo), 'rev-parse', '--short=7', 'HEAD'], capture_output=True, text=True)
    return done.stdout.strip() if done.returncode == 0 else None


def update_record(work, repo=REPO, python=None):
    """What made the app, for MNG Launcher's update (update_runtime.py reads them; build_app.record_update_source writes
    the same keys): this checkout, the work folder and the build's Python; and its commit, which a crash report and the HUD
    name, and by which MNG Launcher tells whether an update brings anything new (tools/builder_jobs/installed.py current);
    and the code's number, which the settings panel shows."""
    commit, number = source_commit(repo), code_number.number_of(repo)
    return {'MNGSourceRepo': str(repo), 'MNGWorkFolder': str(work), 'MNGBuildPython': python or sys.executable,
            **({'MNGSourceCommit': commit} if commit else {}), **({'MNGCodeNumber': str(number)} if number else {})}


def write_info(app, info):
    (Path(app) / 'Contents/Info.plist').write_bytes(app_info.dumps(info))


def sign(app, bundle_id, *, deep):
    """Ad hoc, with the bundle ID as the designated requirement (build_app.sign_app): macOS keeps the player's answer to
    "files on a removable volume" by that requirement; the ad hoc default (this build's code hash) asked again after
    every build. deep: nested code signed too (games/mj2013's app, its image still loose, as Animal Crossing's was until
    2026-12-10; not an app with GameData or ShaderData bundles, each signed once by itself, tools/port_app/game_data.py)."""
    def attempt():
        done = subprocess.run(['codesign', '--force', *(['--deep'] if deep else []), '--sign', '-', f'-r=designated => identifier "{bundle_id}"', str(app)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        return done, done.stderr if done.returncode else ''
    done = finder_marks.without(app, attempt)   # in a folder iCloud Drive syncs Finder marks the app, and codesign refuses it
    if done.returncode:
        raise subprocess.CalledProcessError(done.returncode, done.args, stderr=done.stderr)


# Not --deep, as build_app.app_seal_valid checks Tears of the Kingdom's app: the app's seal records each bundle in
# Contents/Helpers by its cdhash (codesign checks that, not the files in it), and a GameData bundle's 12 GB image would
# be read again by --deep at every packaging (game_data.py; each bundle is checked once where it is signed).
VERIFY = ('codesign', '--verify', '--strict')
# An app staged() is assembling (its absolute path) -> what its packager asked install_app for, done where the app stays: its
# seal to be checked (verify_signature)
_STAGES = {}


def verify_signature(app):
    """codesign --verify --strict (VERIFY). The app a staged() block is assembling is checked once, by install_app, after the
    installed app's unchanged files are kept in it: checking it here as well would read the whole app (13 GB) twice."""
    key = os.path.abspath(app)
    if key in _STAGES:
        _STAGES[key] = {**_STAGES[key], 'check': True}
        return
    subprocess.run([*VERIFY, str(app)], check=True)


def seal_valid(app):
    """Whether the app's signature and the seal of its files verify (codesign --verify --strict)."""
    return seal_problem(app) is None


def _unsealed(app):
    """The error for a new app whose seal does not verify, in codesign's words (build_app.install_app says the same)."""
    said = seal_problem(app) or 'it verified when asked again'
    return ValueError(f"{app}: the new app's signature does not verify (codesign --verify --strict: {said}); "
                      f"the installed app is unchanged{finder_marks.advice(said)}")


@contextmanager
def staged(output):
    """The app assembled as <output>.partial beside it (MNG Launcher never lists a .partial), put in place by install_app
    only when the block ends without an error; on an error it is removed and the app there before stays as it was."""
    output = Path(output)
    if output.is_symlink():
        raise ValueError(f'{output} is a link: give the path of the app itself')
    stage = output.with_name(output.name + '.partial')
    if stage.exists() or stage.is_symlink():
        shutil.rmtree(stage)
    key = os.path.abspath(stage)
    _STAGES[key] = {}
    try:
        yield stage
        install_app(stage, output, **_STAGES.pop(key))
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)   # only the new app's files: the installed app's never move into it
        raise
    finally:
        _STAGES.pop(key, None)


def install_app(stage, output, *, check=False, verify=None, remove=None):
    """Put the signed app `stage` at `output`. The installed .app folder stays, as build_app.install_app keeps the Zelda
    games' (macOS keeps its first look at an app with the folder: a new folder with the same contents was read again,
    185-200 s for the 17 GB one, new contents in the same folder were not, 2026-10-22); so does every file of it that the
    new app has unchanged: the same entry in both apps' seals and the same mode. Such a file is not moved, so it keeps its
    inode and times, and the runtime's record of its full RomFS hash (runtime/romfs.c proof_for: device, inode, size,
    mtime, ctime, birth) still holds. Mario Kart 8 Deluxe's first start after an express update waited 146 s before its
    launcher ran and hashed the 12 GB image again for 31 s (2026-12-09). The rest of the new app moves in; the rest of the
    installed one moves to <output>.replaced-<pid>, deleted in the background with any left by an earlier packaging.

    When a file was kept, or the packager asked (check: verify_signature in the staged block), the app's seal is checked,
    once. A kept file changed since its app was signed does not verify: everything goes back, and the new app's own files
    go in. Then the app is started once, only to check it (_ask). Any error puts the installed app back as it was. Returns
    the number of files kept."""
    stage, output = Path(stage), Path(output)
    verify, remove = verify or seal_valid, remove or remove_in_background
    finder_marks.clear(stage)   # Finder may have marked it since it was signed (a folder iCloud Drive syncs)
    if not (output.exists() or output.is_symlink()):
        if check and not verify(stage):
            raise _unsealed(stage)
        stage.rename(output)
        try:
            _ask(output, 'the app does not start: {}')
        except BaseException:
            output.rename(stage)   # nothing was there before; staged() removes it
            raise
        return 0
    if output.is_symlink() or not output.is_dir():
        raise ValueError(f'{output} is not an app folder: give the path of the app itself')
    replaced = output.with_name(f'{output.name}.replaced-{os.getpid()}')
    leftovers = [p for p in sorted(output.parent.glob(f'{glob.escape(output.name)}.replaced-*')) if p != replaced]
    if replaced.exists() or replaced.is_symlink():
        shutil.rmtree(replaced)
    replaced.mkdir()
    seals = (sealed_files(stage), sealed_files(output))
    moves, started = _Moves(), time.monotonic()
    try:
        kept = _merge(stage, output, replaced, (), seals, moves)
        if (kept[0] or check) and not verify(output):
            if not kept[0]:
                raise _unsealed(output)
            print('App: a file kept from the installed app no longer matches its seal; the new app\'s own files go in')
            moves.restore()
            kept = _merge(stage, output, replaced, (), (seals[0], {}), moves)
            if check and not verify(output):
                raise _unsealed(output)
        sealed = time.monotonic() - started
        _ask(output, 'the new app does not start ({}); the previous app was put back')
    except BaseException as error:
        try:
            moves.restore()
        except OSError as stuck:
            raise RuntimeError(f'{output} could not be put back as it was ({stuck}); the files it had are in {replaced}: '
                               f'move them back before packaging again. The packaging had stopped at: {error}') from error
        shutil.rmtree(replaced, ignore_errors=True)   # its folders only: every file in it went back
        raise
    if kept[0]:
        print(f'App: kept the folder and {kept[0]:,} unchanged files ({kept[1] / 1e9:.1f} GB) of the installed app; '
              f'seal checked in {sealed:.0f} s')
    app_strays.move_out(output, replaced=replaced)   # the rest of it is deleted here, and those are not the app's
    stage.rename(replaced / '.new-copies')   # the new app's copies of the files kept
    for path in (*leftovers, replaced):
        remove(path)
    return kept[0]


def _ask(app, words):
    """The app in its place asked by its launcher's --check, which starts no game (tools/first_start.py), as Tears of the
    Kingdom's is (build_app.check_installed). macOS reads all of a new app then, not at the player's first start, and an app
    that does not start is not left there. Never in the .partial folder: its look at that one is thrown away with it, 103 of
    the 105 seconds of packing Persona 5 Royal (13.7 GB) at every update (2026-12-23)."""
    print('App: macOS checks it once (seconds in a folder it has checked before, a few minutes for a new app)', flush=True)
    started = time.monotonic()
    problem = first_start.ask_launcher(app)
    print(f'App: checked in {time.monotonic() - started:.0f} s', flush=True)
    if problem:
        raise ValueError(words.format(problem))


def sealed_files(app):
    """The seal of the app's files (CodeResources files2: an entry per path under Contents), {} when it cannot be read."""
    try:
        table = plistlib.loads((Path(app) / 'Contents/_CodeSignature/CodeResources').read_bytes())
    except (OSError, ValueError):
        return {}
    files = table.get('files2') if isinstance(table, dict) else None
    return files if isinstance(files, dict) else {}


def _kind(path):
    try:
        mode = os.lstat(path).st_mode
    except FileNotFoundError:
        return None
    return 'link' if stat.S_ISLNK(mode) else 'dir' if stat.S_ISDIR(mode) else 'file' if stat.S_ISREG(mode) else 'other'


def _unchanged(rel, new, old, seals):
    """The same entry in both seals (a file's SHA-256, a link's target, nested code's hash) and the same mode."""
    entry = _sealed(rel, seals[0])
    return (entry is not None and entry == _sealed(rel, seals[1])
            and stat.S_IMODE(os.lstat(new).st_mode) == stat.S_IMODE(os.lstat(old).st_mode))


def _sealed(rel, seal):
    return seal.get('/'.join(rel[1:])) if len(rel) > 1 and rel[0] == 'Contents' else None


def _signed_by_itself(rel, seals):
    """Whether the new app's seal has the folder as nested code (its cdhash): a bundle of its own, GameData or ShaderData.
    Its files are not in the app's seal, so none of them is kept by itself; the bundle goes in as one folder. Moved one by
    one its files each got a new ctime, which ARK's receipt of its image names, and a seed took 90,000 renames."""
    entry = _sealed(rel, seals[0])
    return isinstance(entry, dict) and 'cdhash' in entry


def _merge(new, old, replaced, rel, seals, moves):
    """Make the folder `old` hold what `new` holds: an entry unchanged (the same in both seals) stays in old untouched, the
    rest of old moves to the same place under replaced, the rest of new into old. Returns (files kept, their bytes)."""
    kept = [0, 0]
    for name in sorted(set(os.listdir(new)) | set(os.listdir(old))):
        n, o, r = new / name, old / name, (*rel, name)
        kind, was = _kind(n), _kind(o)
        if kind is not None and kind == was and _unchanged(r, n, o, seals):
            kept = [kept[0] + 1, kept[1] + (os.lstat(o).st_size if kind == 'file' else 0)]
        elif kind == was == 'dir' and not _signed_by_itself(r, seals):
            inner = _merge(n, o, replaced, r, seals, moves)
            kept = [kept[0] + inner[0], kept[1] + inner[1]]
        else:
            if was is not None:
                target = replaced.joinpath(*r)
                target.parent.mkdir(parents=True, exist_ok=True)
                moves.move(o, target)
            if kind is not None:
                moves.move(n, o)
    return kept


class _Moves:
    """The renames an install made, undone in reverse order when it does not finish."""
    def __init__(self):
        self.done = []

    def move(self, source, target):   # noted first: an interruption right after the rename still has it undone
        self.done.append((source, target))
        os.rename(source, target)

    def restore(self):
        while self.done:
            source, target = self.done[-1]
            if os.path.lexists(target):
                if os.path.lexists(source):
                    raise OSError(f'{source} is in the way of {target} going back')
                os.rename(target, source)
            self.done.pop()   # a target that is not there: that rename never happened (every target was new)


def remove_in_background(path):
    """Delete a folder without waiting for it (the files an app replaced: 90,000 seed files take 25 s)."""
    subprocess.Popen(['/bin/rm', '-rf', str(path)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                     stderr=subprocess.DEVNULL, start_new_session=True)


def register(app):
    """Finder and the Dock keep the icon they cached for this path (reported in play, PR #1305: the app showed the old,
    blank icon in Finder while the running app's was right): a new modification date and Launch Services registration
    make them read the new bundle's."""
    os.utime(app)
    if LSREGISTER.is_file():
        subprocess.run([str(LSREGISTER), '-f', str(app)], check=False)
