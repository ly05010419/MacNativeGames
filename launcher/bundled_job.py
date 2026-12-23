#!/usr/bin/env python3
"""Run a Release app's job without a developer checkout: with the code it carries, or a newer one published since.

The signed app stays read-only. Each code has its own persistent directory under Application Support; a build tidies away the
ones no game was made from any more (tools/builder_jobs/old_sources.py), because games record theirs for later updates.
Every job runs the newest code that is on this Mac; a build or an update of a game first gets the newest published one
(code_updates.py; user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用"). A new Launcher comes only for what is its own.

Three jobs are answered here, never by the code: news (what is out), code (gets the newest; code <file>: the one in a
package dropped on the window) and the part of build that gets the code.
"""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import runpy
import shutil
import sys
import tarfile
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import code_updates                    # noqa: E402  (beside this file, in the signed app)
import launcher_releases as releases   # noqa: E402


def unpack(resources, digest, folder):
    """The source archive the app carries, once its SHA-256 is the one Info.plist names, into folder."""
    archive = Path(resources) / 'source.tar.gz'
    with archive.open('rb') as f:
        actual = hashlib.file_digest(f, 'sha256').hexdigest()
    if actual != digest:
        raise ValueError('The Launcher source archive is damaged. Download the app again.')
    with tarfile.open(archive) as tar:
        tar.extractall(folder, filter='data')


def prepare(resources, support):
    """The folder of the code this Launcher carries, unpacked once."""
    resources, support = Path(resources), Path(support)
    info = plistlib.loads((resources.parent / 'Info.plist').read_bytes())
    digest = info.get('MNGSourceArchiveSHA256', '')
    if not re.fullmatch(r'[0-9a-f]{64}', digest):
        raise ValueError('The Launcher source archive has no valid SHA-256.')
    root = support / 'sources'
    root.mkdir(parents=True, exist_ok=True)
    target = root / digest
    # Multiple jobs can start together (checks, installed apps, page queries).
    with (root / '.install.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if (target / '.ready').is_file() and (target / 'tools/builder_jobs/__main__.py').is_file():
            return target
        stage = Path(tempfile.mkdtemp(prefix='.source-', dir=root))
        try:
            unpack(resources, digest, stage)
            if not (stage / 'tools/builder_jobs/__main__.py').is_file() or not (stage / 'build_app.py').is_file():
                raise ValueError('The Launcher source archive is incomplete.')
            (stage / '.mng-source-commit').write_text(info['MNGSourceCommit'] + '\n')
            (stage / '.ready').write_text(digest + '\n')
            if target.exists():
                raise ValueError(f'Incomplete source folder: {target}. Move it aside and reopen the Launcher.')
            stage.rename(target)
        finally:
            if stage.exists():
                shutil.rmtree(stage)
    return target


OFFLINE_JOBS = ('build', 'tab', 'shaders', 'checks')   # the jobs that would otherwise download (pip, git, fonts, .NET)


def prepare_offline(resources, support):
    """Resources/offline.tar (make_app.py offline_store), unpacked once into Application Support/…/offline/<SHA-256>:
    everything a build would download, so a player needs no network (user 2026-11-20: "用户安装就能用 不需要 联网"). Only
    this Launcher's store is kept; an older Launcher's is removed (newer code is published only when it needs no more than
    the store of the Launchers it is for).
    Returns the store folder, or None for a Launcher without one (built from a checkout)."""
    resources, support = Path(resources), Path(support)
    archive = resources / 'offline.tar'
    digest = plistlib.loads((resources.parent / 'Info.plist').read_bytes()).get('MNGOfflineStoreSHA256', '')
    if not archive.is_file() or not re.fullmatch(r'[0-9a-f]{64}', digest):
        return None
    root = support / 'offline'
    root.mkdir(parents=True, exist_ok=True)
    target = root / digest
    with (root / '.install.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not (target / '.ready').is_file():
            with archive.open('rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest() != digest:
                    raise ValueError('The Launcher\'s offline store is damaged. Download the app again.')
            stage = Path(tempfile.mkdtemp(prefix='.offline-', dir=root))
            try:
                with tarfile.open(archive) as tar:
                    tar.extractall(stage, filter='data')
                if not (stage / 'offline/manifest.json').is_file():
                    raise ValueError('The Launcher\'s offline store is incomplete. Download the app again.')
                (stage / 'offline/.ready').write_text(digest + '\n')
                shutil.rmtree(target, ignore_errors=True)
                (stage / 'offline').rename(target)
            finally:
                shutil.rmtree(stage, ignore_errors=True)
        for old in root.iterdir():   # an older Launcher's store
            if old.is_dir() and old.name != digest and re.fullmatch(r'[0-9a-f]{64}', old.name):
                shutil.rmtree(old, ignore_errors=True)
    return target


def announce(event, **fields):
    """One line for the window, as tools/builder_jobs/events.py writes them."""
    print(json.dumps({'event': event, 't': round(time.time(), 3), **fields}, ensure_ascii=False), flush=True)


def news(resources, support, conf, carried):
    """What is out, for the window: the newest Launcher (at most once in ten minutes: GitHub answers its list only so often)
    and the newest code. Each is kept in a file the window reads; what cannot be reached only goes to the log."""
    try:
        launcher = releases.settings(resources)
        if launcher and not releases.checked_recently(support):
            releases.check(support, launcher)
    except Exception as error:   # no network, an unreadable list
        print(f'Launcher releases: {error}', file=sys.stderr)
    try:
        if conf:
            code_updates.check(support, conf, carried)
    except Exception as error:
        print(f'Code: {error}', file=sys.stderr)
    known = code_updates.newest(support, conf, carried) if conf else {}
    print(json.dumps({'code': known.get('number'), 'here': code_updates.number(code_updates.here(support, conf, carried)) if conf else None}))


def newest_for(request_path, resources, support, conf, carried):
    """The code a build or an update runs with: the newest one, downloaded first when it is not here; else the one here,
    the log saying why. None when that would only repeat the last update: the app was made by the code that is here, and
    the newer code it was updated for cannot be had (the window then says so instead of working for minutes)."""
    started = time.time()

    def say(state, **fields):
        announce('code', state=state, elapsed=round(time.time() - started), **fields)
    folder, why = code_updates.latest(support, conf, carried, lambda to: unpack(resources, conf['carried'], to), say)
    if why and repeats(request_path, support, conf, carried, folder):
        announce('done', ok=False, cancelled=False, detail='', step_log=None, log=None, elapsed=round(time.time() - started),
                 message=releases.text(f'{why} This game was made with the code that is here, so an update now would change nothing. '
                                       'Try again later, or drop the code file (.mngcode) on this window.',
                                       f'{why}这个游戏已经是用手里的代码打的，现在更新不会有变化。请稍后再试，或把代码包（.mngcode）拖进这个窗口。'))
        return None
    if why:
        print(releases.text(f'{why} Going on with the code that is here.', f'{why}先用手里的代码。'), flush=True)
    return folder


def repeats(request_path, support, conf, carried, folder):
    """A plain update of an app that the code in folder made, asked for while newer code is known."""
    try:
        request = json.loads(Path(request_path).read_text())
        info = plistlib.loads((Path(request['update']) / 'Contents/Info.plist').read_bytes())
    except (OSError, ValueError, KeyError, TypeError, plistlib.InvalidFileException):
        return False
    if [key for key, value in request.items() if value not in (None, False)] != ['update']:
        return False   # a moved work folder, only the shaders, …: something else is wanted than new code
    made, own = str(info.get('MNGSourceCommit') or ''), code_updates.record(folder)
    return (code_updates.newest(support, conf, carried)['number'] or 0) > own.get('number', 0) and \
        len(made) >= 7 and made[:7] == str(own.get('commit'))[:7]


def version(resources):
    """What the reports call this Launcher: the window's word for it (Jobs.swift), else the app's version."""
    return os.environ.get('MNG_LAUNCHER_VERSION') or \
        plistlib.loads((Path(resources).parent / 'Info.plist').read_bytes()).get('CFBundleShortVersionString', '')


def which_code(source):
    """The log's line of the code a build runs with."""
    commit, update = (source / '.mng-source-commit').read_text().strip()[:12], code_updates.is_update(source)
    return releases.text(f'Code: {commit} ({"downloaded since this Launcher" if update else "the code this Launcher carries"})',
                         f'代码：{commit}（{"这个 Launcher 之后下载的" if update else "Launcher 自带的代码"}）')


def get_code(package, resources, support, conf, carried):
    """The code in a package dropped on the window, or with none the newest published (the Build page: the player's files
    are read by the code that will build them), in use for every job after this one. Returns the exit code."""
    started = time.time()

    def say(state, **fields):
        announce('code', state=state, elapsed=round(time.time() - started), **fields)
    try:
        if not conf:
            raise code_updates.CodeError(releases.text('This Launcher takes no code updates.', '这个 Launcher 不能单独更新代码。'))

        def own(to):
            unpack(resources, conf['carried'], to)
        if package:
            folder, new = code_updates.take(support, conf, carried, own, package, say)
        else:
            was = code_updates.here(support, conf, carried)
            folder, why = code_updates.latest(support, conf, carried, own, say)
            if why:
                raise code_updates.CodeError(releases.text(f'{why} Going on with the code that is here.', f'{why}先用手里的代码。'))
            new = folder != was
    except code_updates.CodeError as error:
        announce('done', ok=False, message=str(error))
        return 1
    except OSError as error:   # a full disk
        announce('done', ok=False, message=releases.text(f'The newest code could not be put in place ({error.strerror or error}).',
                                                         f'没能装上最新代码（{error.strerror or error}）。'))
        return 1
    announce('done', ok=True, new=new, commit=code_updates.record(folder).get('commit'), number=code_updates.number(folder))
    return 0


def main():
    resources = Path(__file__).resolve().parent
    support = Path.home() / 'Library/Application Support/MacNativeGames/Builder'
    job, arguments = (sys.argv[1] if len(sys.argv) > 1 else ''), sys.argv[2:]
    carried = prepare(resources, support).resolve()
    conf = code_updates.settings(resources)
    if job == 'news':
        return news(resources, support, conf, carried)
    if job == 'code':
        return get_code(arguments[0] if arguments else None, resources, support, conf, carried)
    source = code_updates.here(support, conf, carried) if conf else carried
    if job == 'build':
        if conf and arguments:
            source = newest_for(arguments[0], resources, support, conf, carried)
            if source is None:
                return 2
        print(which_code(source), flush=True)
    if job == 'apps' and conf:   # what an update would bring (tools/builder_jobs/installed.py current)
        os.environ['MNG_NEWEST_CODE'] = json.dumps(code_updates.newest(support, conf, carried))
    code_updates.hold(source)
    os.chdir(source)
    sys.path.insert(0, str(source))
    os.environ['PYTHONPATH'] = str(source)
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    os.environ['MNG_REPO'] = str(source)
    os.environ['MNG_LAUNCHER_APP'] = str(resources.parent.parent)
    # the games' contribution files (build_app.contrib_folder), beside the games' own folders: codes come and go
    os.environ['MNG_CONTRIB_FOLDER'] = str(support.parent / 'shader-list-contribution')
    if code_updates.is_update(source):   # a report says which code it is about: "1.3.1 code 5731"
        os.environ['MNG_LAUNCHER_VERSION'] = f'{version(resources)} code {code_updates.number(source)}'
    if job in OFFLINE_JOBS:
        store = prepare_offline(resources, support)
        if store is not None:   # tools/deps/offline.py: pip, git and every pinned download come from it
            os.environ['MNG_OFFLINE_STORE'] = str(store)
    runpy.run_module('tools.builder_jobs', run_name='__main__', alter_sys=True)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, tarfile.TarError) as error:
        sys.exit(str(error))
    except KeyboardInterrupt:   # Cancel, before build_job.py took the build's end into its own hands
        if sys.argv[1:2] == ['build']:
            announce('done', ok=False, cancelled=True, message=releases.text('Cancelled.', '已停止。'), detail='', step_log=None,
                     log=None, elapsed=0)
        sys.exit(130)
