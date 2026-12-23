"""The codes MNG Launcher has unpacked or downloaded and nothing needs any more.

Every code has a folder of its own, <Builder>/sources/<64 digits> (launcher/bundled_job.py, launcher/code_updates.py), about
350 MB; nothing took them away, and 17 of them were 5.9 GB on one Mac (2026-12-22). A game keeps the code it was made with:
its own pages (角色替换, 蓝图, 模型清晰度) run that code's tools (Info.plist MNGSourceRepo). After a build or an update
the others go, in a process of their own (start: the window does not wait).

Until 2026-12-22 a game also kept its contribution file in the code it was built with (MNGContributionFolder: the
player's answer whether shaders may be sent, and the rows not sent yet). It has a folder that stays now (launcher/
bundled_job.py MNG_CONTRIB_FOLDER), and a build or an update takes the file along (bring).

Kept: the code this runs from, the one the Launcher carries, a newer one, one a job is running from, and the one of every
game the Launcher has listed or macOS knows. Of a game on a disk that is not connected the last list wrote the code down
(note); where nobody did, nothing goes this time."""
import fcntl
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import time

from tools import game_code
from tools.builder_jobs import installed, repo

USED = 'used.json'       # {app: the names of the code folders it needs}
GOING = '.old-'          # a folder on its way out: nobody finds it by its name any more
STAGE = '.source-'       # one being unpacked or put together (bundled_job.prepare, code_updates.make)
STAGE_LEFT = 86400       # seconds after which nobody is still working on it
_FOLDER = re.compile(r'[0-9a-f]{64}')


def codes(source=repo.REPO):
    """The folder of the Launcher's codes when source is one of them; None for a checkout or a copy somewhere else."""
    source, root = Path(os.path.realpath(source)), installed.BUILDER / 'sources'
    return source.parent if _FOLDER.fullmatch(source.name) and source.parent == Path(os.path.realpath(root)) else None


def codes_of(info):
    """The names of the code folders an app's Info.plist names: the one it was made with and, in an app from before
    2026-12-22, the one its contribution file is in. None for an app made from a checkout."""
    paths = [Path(str(info.get('MNGSourceRepo') or '')), Path(str(info.get('MNGContributionFolder') or '')).parent]
    return sorted({path.name for path in paths if _FOLDER.fullmatch(path.name)})


def noted(root):
    try:
        said = json.loads((Path(root) / USED).read_text())['apps']
        return {str(app): [str(name) for name in names] for app, names in said.items()}
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}


def note(apps, source=repo.REPO):
    """Write down the codes each of these apps needs ({path: Info.plist}), for when its disk is away. Never raises."""
    root = codes(source)
    if root is None:
        return
    was = noted(root)
    now = {**{app: names for app, names in was.items() if not installed.gone(app)}, **{str(app): codes_of(info) for app, info in apps.items()}}
    if now == was:
        return
    part = root / f'{USED}.{os.getpid()}'
    try:
        part.write_text(json.dumps({'apps': now}, indent=1, ensure_ascii=False) + '\n')
        os.replace(part, root / USED)
    except OSError:
        part.unlink(missing_ok=True)


def _info(app):
    return plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes())


def needed(root):
    """The names of the code folders games need; None when that cannot be told of one of them."""
    was, names = noted(root), set()
    for app in {*installed.known_apps(), *installed.removed_apps(), *was}:
        if installed.gone(app):
            continue
        try:
            names |= set(codes_of(_info(app)))
        except Exception:   # not there, unreadable or no property list (plistlib raises expat's errors too)
            if app not in was:
                return None
            names |= set(was[app])
    for app in installed.registered(installed.bundle_ids()):   # and one macOS knows but no list had yet
        try:
            names |= set(codes_of(_info(app)))
        except Exception:
            continue
    return names


def number(folder):
    return (game_code.read(folder) or {}).get('number', 0)


def carried():
    """The name of the folder of the code the running Launcher carries, or None."""
    try:
        name = _info(os.environ['MNG_LAUNCHER_APP'])['MNGSourceArchiveSHA256']
        return name if _FOLDER.fullmatch(name) else None
    except (KeyError, OSError, ValueError, TypeError, plistlib.InvalidFileException):
        return None


def _put_aside(folder):
    """The folder under a name nobody looks for, unless a job is running from it (code_updates.hold)."""
    away = folder.with_name(f'{GOING}{folder.name}.{os.getpid()}')   # an interrupted tidy may have left its own
    try:
        with (folder / '.ready').open() as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            folder.rename(away)
    except FileNotFoundError:   # never finished: nobody can run from it
        folder.rename(away)
    except BlockingIOError:
        pass


def tidy(source=repo.REPO, now=None):
    """Remove the codes nothing needs. Returns the names of the folders that went."""
    root, own = codes(source), carried()
    if root is None or own is None:
        return []
    with (root / '.code.lock').open('a') as downloads, (root / '.install.lock').open('a') as unpacking:
        try:   # held only while folders are renamed: every job of the window waits for the second one
            fcntl.flock(downloads, fcntl.LOCK_EX | fcntl.LOCK_NB)
            fcntl.flock(unpacking, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return []   # a download or an unpacking: next time
        names = needed(root)
        if names is not None:
            names |= {own, Path(os.path.realpath(source)).name}
            for folder in sorted(root.iterdir()):
                if _FOLDER.fullmatch(folder.name) and folder.is_dir() and not folder.is_symlink() and folder.name not in names \
                        and number(folder) <= number(source):
                    _put_aside(folder)
    for stage in root.glob(STAGE + '*'):
        if (time.time() if now is None else now) - stage.stat().st_mtime > STAGE_LEFT:
            shutil.rmtree(stage, ignore_errors=True)
    going = sorted(root.glob(GOING + '*'))
    for folder in going:
        shutil.rmtree(folder, ignore_errors=True)
    return sorted({folder.name[len(GOING):].partition('.')[0] for folder in going})


def contributions(app):
    """The folder an app keeps its contribution file in, or None: no app yet, or a game that keeps it with its saves."""
    try:
        return Path(_info(app)['MNGContributionFolder'])
    except Exception:   # not there, unreadable or no property list (plistlib raises expat's errors too)
        return None


def bring(old, new):
    """Copy the contribution files of old (contributions() of the app that was replaced) into new (of the app that replaced it),
    each unless new has a later one: several games keep theirs in one folder and move one at a time. Never raises."""
    if old is None or new is None or os.path.realpath(old) == os.path.realpath(new):
        return
    try:
        new.mkdir(parents=True, exist_ok=True)
        for file in old.iterdir():
            there = new / file.name
            if file.name.lstrip('.').startswith('shader-list-contribution') and file.is_file() \
                    and not (there.exists() and there.stat().st_mtime >= file.stat().st_mtime):
                shutil.copy2(file, there)
    except OSError as error:
        print(f'{old}: {error}', file=sys.stderr)


def start(popen=subprocess.Popen, source=repo.REPO):
    """tidy() in a process of its own that outlives the job (python -m tools.builder_jobs tidy); True when it started."""
    if codes(source) is None:
        return False
    env = {**os.environ, 'PYTHONPATH': str(source), 'PYTHONDONTWRITEBYTECODE': '1'}
    try:
        popen([sys.executable, '-B', '-m', 'tools.builder_jobs', 'tidy'], cwd=source, env=env, stdin=subprocess.DEVNULL,
              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        return True
    except OSError:
        return False
