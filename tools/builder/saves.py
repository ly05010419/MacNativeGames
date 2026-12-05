"""The saves the builder can back up and restore.

Two runtimes keep saves here: the mainline games write a profile folder the launcher owns
(~/Library/Application Support/MacNativeGames/<TOTK|BotW>/profile, or the folder in the launcher's
*_PROFILE_DIR variable), and nxnative keeps one folder per 16-digit title id
(~/Library/Application Support/nxnative/<title id>). Everything in this module is standard library
copying: a backup is a plain directory of the same files and folder names, beside a backup.json that
says what it holds (game, source, time, every file's size and SHA-256), so a person can also read a
backup with the Finder.

Restore never deletes: it writes the backup's files over the profile and leaves anything the profile
has and the backup does not, reporting both. The window backs the current profile up first
(<game>-pre-restore-<time>) and never removes an older backup.
"""
from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat

from tools.builder import games

FORMAT = 1
BACKUP_JSON = 'backup.json'
HASH_LIMIT = 2 * 1024 * 1024 * 1024       # larger single files are listed by size only, never read whole

PROFILE_ENV = {'hwde': 'DM_HWDE_PROFILE',   # games/hwde/app/launcher.c: names the game's folder, not the save
               'totk': 'TOTK_PROFILE_DIR', 'botw': 'TOTK_PROFILE_DIR', 'oot': 'TOTK_PROFILE_DIR', 'fefw': 'TOTK_PROFILE_DIR',
               'acnh': 'TOTK_PROFILE_DIR', 'eow': 'TOTK_PROFILE_DIR',
               'odyssey': 'TOTK_PROFILE_DIR', 'xc3': 'TOTK_PROFILE_DIR', 'mvdk': 'TOTK_PROFILE_DIR',
               'wonder': 'TOTK_PROFILE_DIR', 'ssbu': 'TOTK_PROFILE_DIR', 'ot0': 'TOTK_PROFILE_DIR',
               'ori': 'TOTK_PROFILE_DIR', 'pokesv': 'PSV_PROFILE_DIR', 'pla': 'TOTK_PROFILE_DIR',
               'by3': 'TOTK_PROFILE_DIR', 'alc': 'TOTK_PROFILE_DIR', 'lm3': 'TOTK_PROFILE_DIR',
               'p5r': 'TOTK_PROFILE_DIR'}   # games/totk/app/launcher.m (both games), games/oot/app/launcher.m
NXNATIVE = 'nxnative'


@dataclass(frozen=True)
class SaveFile:
    path: str                       # relative to the saved folder, with '/' separators
    size: int
    sha256: str | None = None


@dataclass(frozen=True)
class SaveSource:
    """One place a game keeps saves: the mainline profile, or an nxnative title folder."""

    game: str                       # the game id ('totk', 'botw') or '' for an unknown nxnative title
    kind: str                       # 'profile' | 'nxnative'
    title_id: str
    path: Path
    exists: bool
    files: tuple = ()
    bytes: int = 0
    protected: tuple = ()           # the game file and app a clean/restore must never touch


@dataclass(frozen=True)
class Backup:
    directory: Path
    game: str
    source: str
    created: str
    files: tuple
    bytes: int
    title_id: str = ''


@dataclass(frozen=True)
class RestorePlan:
    """What a restore writes, what it leaves alone, and what is already the same."""

    write: tuple = ()
    same: tuple = ()
    kept: tuple = ()
    target_exists: bool = True


def timestamp(now):
    return datetime.fromtimestamp(now).strftime('%Y%m%d-%H%M%S')


def default_backup_root(home):
    return Path(home) / 'Documents' / 'MacNativeGames-Backups'


def game_backup_root(home, spec):
    """Where one game's backups go: a folder of its own, named as its app, under the backups folder (user 2026-11-18:
    "所有游戏的 存档备份 都在一起 必须分开 放在 自己游戏的 固定位置")."""
    return default_backup_root(home) / spec.app_name


def sort_backups(home, specs):
    """Move the backups made straight into the shared backups folder (before 2026-11-18) into their game's folder, by the
    game their backup.json names; a backup of another game or of none stays. A rename on the same disk: nothing is
    copied or rewritten, and a folder already there is never replaced. Returns ((old, new), ...)."""
    root = default_backup_root(home)
    by_id = {spec.id: spec for spec in specs}
    moved = []
    for item in find_backups(root):
        spec = by_id.get(item.game)
        if spec is None:
            continue
        target = game_backup_root(home, spec) / item.directory.name
        if target.exists() or target.is_symlink():
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        item.directory.rename(target)
        moved.append((item.directory, target))
    return tuple(moved)


def profile_dir(spec, home, environ=None, data_dir=None):
    """data_dir: the folder this game is actually using, when the caller already resolved it (every page has it as
    ctx.data_dir). Passing it is what keeps the save and the lock on ONE profile: resolving the folder here from the
    environment a second time is two readings that can disagree, and they did (auditor, 2026-12-03)."""
    environ = os.environ if environ is None else environ
    value = environ.get(PROFILE_ENV.get(spec.id, ''))
    # A game with a folder of its own: its variable names that folder and the save is a subfolder of it, so the
    # save is never the root itself (hwde's root also holds temp/ and session.lock -- backing it up or restoring
    # over it would take the lock file with it). games.data_dir is the one reading of where the folder is.
    if spec.data_root:
        root = Path(data_dir) if data_dir else (Path(value).expanduser() if value else games.data_dir(spec, home, environ))
        return root / spec.save_folder
    if value:
        return Path(value).expanduser()
    return Path(home) / 'Library/Application Support/MacNativeGames' / spec.data_folder / 'profile'


def nxnative_root(home):
    return Path(home) / 'Library/Application Support' / NXNATIVE


def nxnative_dirs(home, titles=()):
    """The title folders nxnative has actually written, as (title id, path), newest first; a name
    that is not a 16-digit hex title id is not a title folder and is skipped. With titles, only those (the
    filter was accepted and ignored until 2026-11-12, so a game's page listed other games' saves too)."""
    root = nxnative_root(home)
    titles = {t.upper() for t in titles}
    found = []
    try:
        entries = list(os.scandir(root))
    except OSError:
        return ()
    for entry in entries:
        name = entry.name.upper()
        if len(name) != 16 or any(c not in '0123456789ABCDEF' for c in name):
            continue
        if titles and name not in titles:
            continue
        if entry.is_dir(follow_symlinks=False):
            found.append((name, Path(entry.path)))
    return tuple(sorted(found, key=lambda pair: pair[1].name))


def list_files(path):
    """(SaveFile, ...) under a folder, without following symlinks; one unreadable file keeps the
    rest of the list (it is left out and appears in the count the caller can compare)."""
    path = Path(path)
    if not path.is_dir():
        return ()
    files = []
    for root, folders, names in os.walk(path, followlinks=False):
        folders[:] = sorted(f for f in folders if not Path(root, f).is_symlink())
        for name in sorted(names):
            item = Path(root, name)
            if item.is_symlink():
                continue
            try:
                size = item.stat().st_size
            except OSError:
                continue
            files.append(SaveFile(item.relative_to(path).as_posix(), size))
    return tuple(files)


def source(spec, home, environ=None, data_dir=None):
    """The mainline profile for a game, whether or not it exists yet. data_dir: see profile_dir."""
    path = profile_dir(spec, home, environ, data_dir)
    files = list_files(path)
    return SaveSource(spec.id, 'profile', spec.title_id, path, path.is_dir(), files,
                      sum(f.size for f in files))


def nxnative_sources(home, titles=('0100F2C0115B6000', '01007EF00011E000')):
    """The nxnative title folders found of these titles (the two games' by default; () for every one), each
    marked with its game id when it is one of the two."""
    known = {'0100F2C0115B6000': 'totk', '01007EF00011E000': 'botw'}
    found = []
    for title_id, path in nxnative_dirs(home, titles):
        files = list_files(path)
        found.append(SaveSource(known.get(title_id, ''), 'nxnative', title_id, path, True, files,
                                sum(f.size for f in files)))
    return tuple(found)


def _sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def _inside(child, parent):
    child, parent = Path(child).resolve(), Path(parent).resolve()
    return child == parent or parent in child.parents


def backup(source_path, root, label, game, now, title_id='', with_hash=True):
    """Copy a save folder into a new <label>-<time> folder under root, with backup.json beside the
    files. Refuses a root inside the source (that would copy the backup into itself) and an
    existing folder (never overwrites a backup). Returns (Backup, None) or (None, reason)."""
    source_path = Path(source_path).expanduser()
    root = Path(root).expanduser()
    if not source_path.is_dir():
        return None, 'source_missing'
    if _inside(root, source_path):
        return None, 'root_inside_source'
    directory = root / f'{label}-{timestamp(now)}'
    if directory.exists():
        return None, 'backup_exists'
    try:
        directory.mkdir(parents=True)
    except OSError as error:
        return None, error.strerror or str(error)
    files = []
    try:
        for entry in list(os.scandir(source_path)):
            target = directory / entry.name
            if entry.is_dir(follow_symlinks=False):
                shutil.copytree(entry.path, target, symlinks=False)
            elif entry.is_file(follow_symlinks=False):
                shutil.copy2(entry.path, target)
            else:
                continue                        # a broken link or a socket: not a save file
        for saved in list_files(directory):
            item = directory / saved.path
            hashed = None
            if with_hash and saved.size <= HASH_LIMIT:
                try:
                    hashed = _sha256(item)
                except OSError:
                    hashed = None
            files.append(SaveFile(saved.path, saved.size, hashed))
    except (OSError, shutil.Error) as error:
        return None, error.strerror if isinstance(error, OSError) else str(error)
    manifest = {
        'format': FORMAT, 'game': game, 'title_id': title_id, 'source': str(source_path),
        'created': datetime.fromtimestamp(now).isoformat(timespec='seconds'),
        'files': [{'path': f.path, 'size': f.size, 'sha256': f.sha256} for f in files],
    }
    try:
        (directory / BACKUP_JSON).write_text(json.dumps(manifest, indent=2, sort_keys=True) + '\n',
                                             encoding='utf-8')
    except OSError as error:
        return None, error.strerror or str(error)
    return Backup(directory, game, str(source_path), manifest['created'], tuple(files),
                  sum(f.size for f in files), title_id), None


def _relative(path):
    """True for a plain relative path with '/' separators and no '..' or empty part."""
    parts = path.split('/')
    return bool(path) and not path.startswith('/') and '\\' not in path and all(p not in ('', '.', '..') for p in parts)


def read_backup(directory):
    """A backup folder's manifest as a Backup, or None when it is not a backup the builder wrote."""
    directory = Path(directory)
    try:
        data = json.loads((directory / BACKUP_JSON).read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return None
    if not isinstance(data, dict) or data.get('format') != FORMAT or not isinstance(data.get('files'), list):
        return None
    files = []
    for item in data['files']:
        if not isinstance(item, dict) or not isinstance(item.get('path'), str) or not isinstance(item.get('size'), int):
            return None
        if not _relative(item['path']):
            return None                         # a path that would leave the backup or the save folder
        sha = item.get('sha256')
        files.append(SaveFile(item['path'], item['size'], sha if isinstance(sha, str) else None))
    return Backup(directory, str(data.get('game', '')), str(data.get('source', '')),
                  str(data.get('created', '')), tuple(files), sum(f.size for f in files),
                  str(data.get('title_id', '')))


def plan_restore(backup, target):
    """What restoring backup into target writes, leaves, and finds already equal. Comparison uses
    the manifest's SHA-256 when it has one, otherwise the size, and says which one was used by the
    tuple it returns: write = (SaveFile, ...), kept = (relative path, ...)."""
    target = Path(target)
    current = {f.path: f for f in list_files(target)}
    write, same = [], []
    for saved in backup.files:
        now = current.get(saved.path)
        if now is None or now.size != saved.size:
            write.append(saved)
        elif saved.sha256 is None:
            write.append(saved)                 # size matches but content is unproven: write it
        else:
            try:
                equal = _sha256(target / saved.path) == saved.sha256
            except OSError:
                equal = False
            (same if equal else write).append(saved)
    kept = tuple(sorted(path for path in current if path not in {f.path for f in backup.files}))
    return RestorePlan(tuple(write), tuple(same), kept, target.is_dir())


def _reason(error):
    """shutil errors are OSErrors too, but their strerror can be None."""
    for message in (getattr(error, 'strerror', None), str(error)):
        if isinstance(message, str) and message.strip():
            return message.strip()
    return type(error).__name__


def _check_backup_file(directory, saved):
    """Check one recorded file through one descriptor; never follow a final link or wait on a FIFO."""
    try:
        for flag in ('O_NOFOLLOW', 'O_NONBLOCK'):
            if not getattr(os, flag, None):
                raise ValueError(f'safe backup validation requires {flag}')
        flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | getattr(os, 'O_CLOEXEC', 0)
        fd = os.open(Path(directory) / saved.path, flags)
        try:
            info = os.fstat(fd)
            if not stat.S_ISREG(info.st_mode):
                raise ValueError('not a regular file')
            if info.st_size != saved.size:
                raise ValueError('size differs from manifest')
            if saved.sha256 is not None:
                digest = hashlib.sha256()
                while block := os.read(fd, 1024 * 1024):
                    digest.update(block)
                if digest.hexdigest() != saved.sha256:
                    raise ValueError('SHA-256 differs from manifest')
        finally:
            os.close(fd)
    except (OSError, ValueError) as error:
        return f'Backup file {saved.path!r}: {_reason(error)}'
    return None


def restore(backup, target):
    """Check every recorded file before writing, then copy plan.write without removing extra files.
    Hashless entries get type/size checks only. Files may change after preflight; linked ancestors
    and destination links are not confined. Copy errors can leave a partially updated target.
    Returns (RestorePlan, nonempty error or None); a planning error has an empty fallback plan.
    """
    plan = RestorePlan()
    copying = False
    copying_path = None
    try:
        target = Path(target)
        plan = plan_restore(backup, target)
        for saved in backup.files:              # check plan.same too; ignore unrecorded backup files
            reason = _check_backup_file(backup.directory, saved)
            if reason is not None:
                return plan, reason
        copying = True
        target.mkdir(parents=True, exist_ok=True)
        for saved in plan.write:
            copying_path = saved.path
            src, dst = Path(backup.directory) / saved.path, target / saved.path
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
    except (OSError, ValueError) as error:
        reason = _reason(error)
        if copying:
            if copying_path is not None:
                reason = f'Restore of {copying_path!r} failed: {reason}'
            reason += '; destination may be partially updated'
        return plan, reason
    return plan, None


def find_backups(root):
    """(Backup, ...) the backups under a root, newest first; an unreadable folder is left out."""
    root = Path(root).expanduser()
    try:
        entries = sorted((Path(e.path) for e in os.scandir(root) if e.is_dir(follow_symlinks=False)),
                         key=lambda p: p.name, reverse=True)
    except OSError:
        return ()
    found = []
    for directory in entries:
        item = read_backup(directory)
        if item is not None:
            found.append(item)
    return tuple(found)
