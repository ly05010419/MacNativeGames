"""MNG Launcher's adapter, the part every port's games/<game>/build.py shares (tools/port_app/__init__.py).

The launcher (tools/builder_jobs/build_job.py) runs

    python3 games/<game>/build.py <base> -k <keys> [--update U] [--dlc D ...] [--firmware F | --shared-fonts S] --work W -o OUT

and update_runtime.py imports the same file to call blocker(app, work) and update(app, work): the express update, which
makes the installed app again from its work folder, without the game files. A build.py keeps its game name, bundle ID,
packages, steps and blocker's file list, and uses these for the rest. Every function takes what differs as an argument:
nothing here knows a game."""
import argparse
import collections
import contextlib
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

REPO = Path(__file__).resolve().parents[2]
if str(REPO) not in sys.path:   # the repository root, after the caller's own modules
    sys.path.append(str(REPO))
from tools.failure_reason import failure_reason, last_lines  # noqa: E402  the last error of a failed step, on its ERROR line

XCODE = Path('/Applications/Xcode.app/Contents/Developer')
STOPPED = 'the build stopped (its ERROR line above says why)'
FULL_BUILD = 'a full build is required'
# A stage line ('3/6 data: …') or a heartbeat ('   ... still running (N min)'): MNG Launcher takes them for what they
# are only with the time before them ('[HH:MM:SS] …', tools/builder/progress.py parse_line); without it they were plain
# log lines, and from 2026-11-18 (37b8ba94) to 2026-12-01 no port built through this file showed its steps.
_PROGRESS = re.compile(r'[0-9]{1,3}/[0-9]{1,3} [a-z]+: | {3}\.\.\. still running \(')


def say(message):
    text = str(message)
    if _PROGRESS.match(text):
        text = time.strftime('[%H:%M:%S] ') + text
    print(text, flush=True)


def stage(number, total, words):
    say(f'{number}/{total} {words}')   # tools/builder/progress.py reads the 'i/N' lines as the build's stages


@contextlib.contextmanager
def heartbeat(every=60):
    """'   ... still running (N min)' once a minute while long steps run (tools/builder/progress.py _HEARTBEAT)."""
    done, start = threading.Event(), time.time()

    def beat():
        while not done.wait(every):
            say(f'   ... still running ({(time.time() - start) / 60:.0f} min)')
    threading.Thread(target=beat, daemon=True).start()
    try:
        yield
    finally:
        done.set()


def run_logged(cmd, work, name, env=None, cwd=REPO):
    """One step, its output in <work>/logs/<name>.log (MNG Launcher shows the logs a build starts as its steps)."""
    run_to_log(cmd, Path(work) / 'logs' / f'{name}.log', name, env=env, cwd=cwd)


def run_shown(cmd, what, env=None, cwd=REPO):
    """One step with its output shown as it comes. A failure is a ValueError with the step's own last error in it: the ERROR
    line is all that the Launcher's first line and the list of failed builds show (reports 2060 and 2061 said that its output is
    above)."""
    last = collections.deque(maxlen=25)
    proc = subprocess.Popen([str(c) for c in cmd], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            errors='replace', env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1', **(env or {})})
    with proc.stdout:
        for line in proc.stdout:
            print(line, end='', flush=True)
            last.append(line)
    if proc.wait():
        raise ValueError(f'{what} failed (exit {proc.returncode}){failure_reason(last) or "; its output is above"}')


def run_to_log(cmd, log, name, env=None, cwd=REPO):
    """One step with its whole output in log. A failure is a ValueError naming the step and the log, with the log's last
    lines: build_app.py prints it as the ERROR line, and MNG Launcher sends the log a 'full output: <log>' names with
    the error report (tools/builder_jobs/build_job.py). A bare subprocess.run(check=True) left the player a Python
    traceback and the report no log of the step (Ocarina of Time's import_nup.py, reports 32-34 of 2026-12-14)."""
    log = Path(log)
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open('w') as out:
        result = subprocess.run([str(c) for c in cmd], cwd=cwd, stdout=out, stderr=subprocess.STDOUT,
                                env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1', **(env or {})})
    if result.returncode:
        tail = last_lines(log, 12)
        raise ValueError(f'{name} failed{failure_reason(tail)} (full output: {log})\n' + '\n'.join(tail))


# A game's own one-command build script (games/kirby, mvdk and wonder: scripts/build_<game>.py, 2026-12-01) prints its
# steps as '[HH:MM:SS] 3. data: …' and stops with 'ERROR: …' (stderr) or '[HH:MM:SS] build stopped: …'
_SCRIPT_STEP = re.compile(r'(\[[0-9]{2}:[0-9]{2}:[0-9]{2}\] )?([0-9]{1,2})\. (?:([a-z]+): )?(.*)', re.DOTALL)
_SCRIPT_FAILED = re.compile(r'(?:\[[0-9]{2}:[0-9]{2}:[0-9]{2}\] )?(?:ERROR: |build stopped: )(.*)', re.DOTALL)


def relay(cmd, *, total, names, cwd=REPO, env=None, first=0):
    """Run a game's own one-command build script with its output relayed line by line: its numbered steps as the stage
    lines MNG Launcher follows ('3/6 data: …', tools/builder/progress.py; a step without a name of its own takes names[n]),
    every other line as it is. `first` steps of the build came before the script's own: its step 1 is stage first + 1. Its error and the lines after it are kept for the ERROR line build.py ends with (a
    ValueError), not printed twice."""
    cmd = [str(c) for c in cmd]
    tool = Path(cmd[1] if len(cmd) > 1 else cmd[0]).name
    proc = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            errors='replace')
    failure = []
    with proc.stdout:
        for line in proc.stdout:
            line = line.rstrip('\n')
            failed = _SCRIPT_FAILED.fullmatch(line)
            if failed or failure:
                failure.append(failed.group(1) if failed else line)
                continue
            step = _SCRIPT_STEP.fullmatch(line)
            if step and 1 <= int(step.group(2)) <= total - first:
                number = int(step.group(2))
                say(f'{step.group(1) or ""}{first + number}/{total} {step.group(3) or names.get(number, "build")}: {step.group(4)}')
            else:
                say(line)
    if proc.wait():
        raise ValueError(f'{tool} stopped: ' + ('\n'.join(failure).strip() or 'its output above says why'))


def stamp(path):
    """A file's identity for reuse checks: its real path, size and modification time."""
    st = Path(path).stat()
    return [str(Path(path).resolve()), st.st_size, st.st_mtime_ns]


def same_source(record, path):
    """Whether the step that wrote this record read this very file: the path and the size it noted. With no file (an
    express update has none) any finished step counts, and the game's pinned hashes decide."""
    return bool(record) and (path is None or (record.get('source') == str(path)
                                              and record.get('source_size') == Path(path).stat().st_size))


def resolve_outside_links(source, tree, skip=()):
    """After a game folder is copied into the work folder (rsync -l keeps links as links), each link that points outside
    the folder (games/<game>/runtime/movie_pace.h -> ../../../shared/runtime/movie_pace.h, 3964c8a2) points nowhere in the
    copy: it becomes the file it points to. A copy whose bytes are already those keeps its time, so make rebuilds nothing.
    Links inside the folder, and the top-level folders in skip (the build's own outputs), are left alone. Returns the
    links resolved, relative to the folder (2026-12-01: Ori, Mario vs. Donkey Kong and Wonder built in such a copy and
    could not find the files these links name)."""
    source, tree = Path(source).resolve(), Path(tree)
    done = []
    for top, dirs, files in os.walk(source):
        here = Path(top)
        if here == source:
            dirs[:] = [d for d in dirs if d not in skip]
        for name in dirs + files:
            link = here / name
            if not link.is_symlink():
                continue
            target = link.resolve()
            if target == source or source in target.parents:
                continue
            if not target.is_file():
                raise ValueError(f'{link} points outside {source.name}/ to {target}, which is not a file')
            dest = tree / link.relative_to(source)
            data = target.read_bytes()
            if dest.is_symlink() or not dest.is_file() or dest.read_bytes() != data:
                if dest.is_symlink() or dest.exists():
                    dest.unlink()
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(target, dest)
            done.append(link.relative_to(source).as_posix())
    return sorted(done)


# --- the work folder's Python -------------------------------------------------------------------------------------

def python_for(work, *, packages=None, requirements=None):
    """<work>/venv, made once per work folder and again when what it should hold changed: the pinned `packages`
    (recorded in venv/.packages; pip's output shown), or a `requirements` file (its SHA-256 in venv/.requirements.sha256;
    the output in <work>/logs/venv.log and pip.log)."""
    if (packages is None) == (requirements is None):
        raise TypeError('python_for: give packages or requirements')
    venv = Path(work) / 'venv'
    python = venv / 'bin/python'
    base = shutil.which('python3.14') or sys.executable
    # an environment whose Python is gone (a Launcher moved away): venv stops at its links, so it is made from nothing
    clear = ['--clear'] if venv.is_dir() and not python.is_file() else []
    if packages is not None:
        marker = venv / '.packages'
        if not python.is_file() or not marker.is_file() or marker.read_text().split() != list(packages):
            subprocess.run([base, '-m', 'venv', *clear, str(venv)], check=True)
            subprocess.run([str(python), '-m', 'pip', 'install', '-q', '--disable-pip-version-check', *packages], check=True)
            marker.write_text('\n'.join(packages) + '\n')
        return python
    marker = venv / '.requirements.sha256'
    wanted = hashlib.sha256(Path(requirements).read_bytes()).hexdigest()
    if not python.is_file() or not marker.is_file() or marker.read_text().strip() != wanted:
        run_logged([base, '-m', 'venv', *clear, venv], work, 'venv')
        run_logged([python, '-m', 'pip', 'install', '-q', '-r', requirements], work, 'pip')
        marker.write_text(wanted + '\n')
    return python


def in_venv(work):
    return Path(sys.prefix).resolve() == (Path(work) / 'venv').resolve()


def reexec(script, python, argv, *extra, stopped=STOPPED):
    """build.py again in the work folder's Python (its tools need the venv's packages)."""
    if subprocess.run([str(python), str(Path(script).resolve()), *extra, *map(str, argv)]).returncode:
        raise ValueError(stopped)


def checked_work(work, out, repo=REPO):
    if work == repo or repo in work.parents or work in repo.parents or work == out or out in work.parents:
        raise ValueError('the work folder must be outside the checkout and outside the app')
    return work


# --- the launcher's arguments ---------------------------------------------------------------------------------------

def parser(doc):
    return argparse.ArgumentParser(description=doc, formatter_class=argparse.RawDescriptionHelpFormatter)


def add_inputs(p, *, game_help, update_help, update_required, keys_help=None):
    p.add_argument('game', type=Path, help=game_help)
    p.add_argument('-k', '--keys', type=Path, required=True, help=keys_help)
    p.add_argument('--update', type=Path, required=update_required, help=update_help)


def add_fonts(p):
    fonts = p.add_mutually_exclusive_group()
    fonts.add_argument('--firmware', type=Path, help='unpacked firmware NCA folder with the system fonts')
    fonts.add_argument('--shared-fonts', type=Path, help='the shared-fonts folder of an earlier build')


def add_output(p, app_name, game):
    p.add_argument('--work', type=Path, help=f'work folder (default: the one the app at -o records, else MacNativeGames-work/{game})')
    p.add_argument('-o', '--out', '--output', dest='out', type=Path, help=f'the app to write (default: {app_name}.app next to the game file)')


def given(path):
    """An optional path argument, expanded and resolved (None stays None)."""
    return path.expanduser().resolve() if path else None


def inputs(args):
    """The game file, the keys and the update (None when not given), resolved; each must exist."""
    game, keys, update = given(args.game), given(args.keys), given(args.update)
    for path in (game, keys, *([update] if update else [])):
        if not path.is_file():
            raise ValueError(f'no such file: {path}')
    return game, keys, update


def output_and_work(args, game_file, app_name, game, check=checked_work):
    """The app to write and the work folder: --work, else build_app.default_work (the one the app records, else
    MacNativeGames-work/<game>), checked, said and made."""
    out = (args.out.expanduser() if args.out else game_file.parent / f'{app_name}.app').resolve()
    if out.suffix != '.app':
        raise ValueError(f'the output must end in .app: {out}')
    if args.work:
        work, why = args.work.expanduser().resolve(), 'given with --work'
    else:
        if str(REPO) not in sys.path:
            sys.path.insert(0, str(REPO))
        import build_app
        work, why = build_app.default_work(out, game)
    work = check(work, out)
    say(f'work folder {work} ({why})')
    work.mkdir(parents=True, exist_ok=True)
    return out, work


def rerun_in_venv(script, python, work, argv, out, stopped=STOPPED):
    """False inside the work folder's Python; else build.py run there with the work folder and app named, and True."""
    if in_venv(work):
        return False
    raw = list(sys.argv[1:] if argv is None else argv)
    reexec(script, python, [*raw, '--work', str(work), '-o', str(out)], stopped=stopped)
    return True


# --- the express update (update_runtime.py) -----------------------------------------------------------------------

def app_info(app):
    """The app's Info.plist, or None when it has none that can be read."""
    try:
        return plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes())
    except (OSError, ValueError):
        return None


def first_missing(needed):
    """The blocker line for the first (path, what) whose file is missing, '' when every one is there."""
    for path, what in needed:
        if not Path(path).is_file():
            return f'the work folder has no {what}: {FULL_BUILD}'
    return ''


def app_blocker(app, app_name, bundle_id, needed):
    """'' when the installed app is this game's and the work folder has what its steps took from the game files (needed:
    first_missing's pairs), else why a full build is needed. Only whether the files are there: update_runtime.py --plan
    asks for every installed game each time MNG Launcher shows them; the steps check what the files hold."""
    info = app_info(app)
    if info is None:
        return f'the app has no readable Info.plist: {FULL_BUILD}'
    if info.get('CFBundleIdentifier') != bundle_id:
        return f'not a {app_name} app MNG Launcher built: {FULL_BUILD}'
    return first_missing(needed)


def app_version(app):
    """The version the app says it is (CFBundleShortVersionString), '' without an Info.plist that can be read."""
    return (app_info(app) or {}).get('CFBundleShortVersionString', '')


def extracted_files(root, folder, shown, exefs, fonts=True, manifest=True):
    """first_missing's pairs for what an extraction leaves at the same place in most ports' work folders: the code
    (exefs: the names of its files; manifest: the record beside them) and the RomFS of a version in
    <root>/extracted/<folder>, and the system fonts."""
    base = Path(root) / f'extracted/{folder}'
    code = [*(['extraction-manifest.json'] if manifest else []), *(f'exefs/{name}' for name in exefs)]
    return [*((base / name, f'{shown} code') for name in code),
            *((base / 'romfs' / name, f'{shown} RomFS') for name in ('index.json', 'romfs.bin')),
            *([(Path(root) / 'extracted/firmware/shared-fonts/manifest.json', 'system fonts')] if fonts else [])]


def version_blocker(app, app_name, bundle_id, versions, needed):
    """app_blocker for a game of more than one version. Its work folder may hold several, so an update keeps to the one
    the installed app says it is. versions: that display version -> its folder's name in the work folder; needed(folder,
    shown): first_missing's pairs for it."""
    shown = app_version(app)
    folder = versions.get(shown)
    problem = app_blocker(app, app_name, bundle_id, needed(folder, shown) if folder else [])
    if problem or folder:
        return problem
    return f'this port runs {" and ".join(versions)}, the app is {shown or "of no version"}: {FULL_BUILD}'


def need_game(path, what, error=ValueError):
    """An express update runs the full build's steps with no game files (their paths are None). A step that finds its
    result missing, or other than the game's pins, says so here before it clears anything: without the game files nobody
    can make it again. error: the class the caller's own failures are."""
    if path is None:
        raise error(f'the work folder has no verified {what}: {FULL_BUILD}')


def script_args(p, argv, game_files, update_needs=('work', 'out')):
    """The arguments of a one-command script (games/<game>/scripts/build_<game>.py): its game files (their names in p),
    or in their place --from-work, the express update from_work asks for, with what that needs (update_needs)."""
    p.add_argument('--from-work', metavar='VERSION',
                   help='make the app of this version again from the work folder alone, without the game files (MNG '
                        f"Launcher's express update); with {' and '.join(f'--{name}' for name in update_needs)}")
    args = p.parse_args(argv)

    def given(name):
        return getattr(args, name.replace('-', '_'))
    if args.from_work and any(map(given, game_files)):
        p.error('--from-work takes no game files')
    missing = [f'--{name}' for name in (update_needs if args.from_work else game_files) if not given(name)]
    if missing:
        p.error(f'the following arguments are required: {", ".join(missing)}')
    return args


def version_folder(versions, shown, error=ValueError):
    """The folder in the work folder of the version --from-work names (versions: folder -> its assets/expected-*.json)."""
    for folder, pins in versions.items():
        if pins['display_version'] == shown:
            return folder
    raise error(f'{shown} is not a version this port runs')


def from_work_command(script, shown, work, out, python=sys.executable):
    """A one-command script told to make the app of this version again from the work folder alone (script_args)."""
    return [python, script, '--from-work', shown, '--work', work, '--out', out]


def from_work(script, app, work, *, blocker, total, names):
    """update(app, work) of a game whose build is a one-command script: the script's own steps, given the version the
    installed app is and no game files."""
    app, work = ready_to_update(app, work, blocker=blocker)
    relay(from_work_command(script, app_version(app), work, app), total=total, names=names, cwd=REPO, env=dict(os.environ))
    say(f'Built: {app}')
    return app


def ready_to_update(app, work, *, blocker, check=checked_work):
    """The start of every update(app, work): both resolved, the work folder checked, the blocker asked."""
    app, work = Path(app).resolve(), Path(work).resolve()
    check(work, app)
    problem = blocker(app, work)
    if problem:
        raise ValueError(problem)
    return app, work


def update_in_venv(script, app, work, *, blocker, python, check=checked_work, stopped=STOPPED):
    """ready_to_update for a build whose own steps need the work folder's packages, with that Python made. Inside that
    Python: (app, work, that Python); outside it: build.py --update-app run there, and None."""
    app, work = ready_to_update(app, work, blocker=blocker, check=check)
    interpreter = python(work)
    if not in_venv(work):
        reexec(script, interpreter, [app, work], '--update-app', stopped=stopped)
        return None
    return app, work, interpreter


def main(build, update, argv=None):
    """build.py's entry: `--update-app <app> <work>` (update_runtime.py's update in the work folder's Python), else the
    launcher's build. A ValueError is the ERROR line MNG Launcher shows."""
    argv = list(sys.argv[1:] if argv is None else argv)
    try:
        if argv[:1] == ['--update-app']:
            update(Path(argv[1]), Path(argv[2]))
        else:
            build(argv)
    except (ValueError, subprocess.CalledProcessError) as error:
        print(f'ERROR: {error}', file=sys.stderr, flush=True)
        return 1
    return 0


# --- fonts and Xcode ------------------------------------------------------------------------------------------------

def fonts_ready(folder, row_keys=()):
    """A verified shared-fonts folder: manifest.json passed, its six fonts in type order, each file there (and each row
    holding row_keys)."""
    try:
        manifest = json.loads((Path(folder) / 'manifest.json').read_text())
        return manifest.get('status') == 'pass' and [f['type'] for f in manifest['fonts']] == list(range(6)) and all(
            (Path(folder) / f'{f["type"]}-{f["name"]}.bfttf').is_file() and all(k in f for k in row_keys)
            for f in manifest['fonts'])
    except (OSError, ValueError, KeyError, TypeError):
        return False


def xcode_env():
    """Xcode's developer folder for make, when Xcode is installed (whatever xcode-select names)."""
    return {'DEVELOPER_DIR': str(XCODE)} if XCODE.parent.parent.is_dir() else {}


def developer_dir():
    """The developer folder a build script hands make and the compilers: DEVELOPER_DIR when it is set (MNG Launcher sets
    it when the selected folder's SDK is older than macOS 26, tools/builder_jobs/checks.py build_sdk), else Xcode's when
    Xcode is installed (its Metal compiler with it), else the folder xcode-select names: the command line tools, on a Mac
    without Xcode. Super Mario Odyssey's build took Xcode's path whatever was installed, and six builds of 2026-12-14 on
    Macs with only the command line tools stopped at "Xcode or the command line tools not found at
    /Applications/Xcode.app/Contents/Developer" (reports 68-75). Xcode's path when nothing is selected either, so the
    message names where it looked."""
    given = os.environ.get('DEVELOPER_DIR')
    if given:
        return given
    if (XCODE / 'usr/bin').is_dir():
        return str(XCODE)
    try:
        selected = subprocess.run(['xcode-select', '-p'], capture_output=True, text=True).stdout.strip()
    except OSError:
        selected = ''
    return selected or str(XCODE)


def metal_runs(env=None):
    """Whether the Metal compiler runs: `xcrun -f metal` finds a path even when Xcode lacks its Metal toolchain, and
    that metal then prints nothing on stdout and exits non-zero (report 737, 2026-12-18: the shader seed stopped on an
    IndexError instead of this check's message). So the compiler counts only when `metal --version` prints its line."""
    env = {**os.environ, **(env or {})}
    try:
        found = subprocess.run(['xcrun', '-f', 'metal'], capture_output=True, text=True, env=env)
        if found.returncode or not found.stdout.strip():
            return False
        version = subprocess.run([found.stdout.strip(), '--version'], capture_output=True, text=True, env=env)
    except OSError:
        return False
    return version.returncode == 0 and bool(version.stdout.strip())


def metal_env():
    """The Metal compiler for the shader libraries: the selected developer folder's, else Xcode's."""
    if metal_runs():
        return {}
    if (XCODE / 'usr/bin').is_dir() and metal_runs({'DEVELOPER_DIR': str(XCODE)}):
        return {'DEVELOPER_DIR': str(XCODE)}
    raise ValueError('the shaders are compiled with the Metal compiler, which is not installed: install Xcode, then '
                     'xcodebuild -downloadComponent MetalToolchain')
