#!/usr/bin/env python3
"""Run a Release app's job with its bundled source snapshot, without a developer checkout.

The signed app stays read-only. Each source archive has its own persistent directory under Application Support;
old versions stay available because built games record their source folder for later updates.
Every job runs the code this Launcher carries: newer code comes only with a newer Launcher (user 2026-11-20: "这个功能去掉
用户只能通过 更新 launcher 更新代码"; from 1.0.2 to 1.1.1 a Launcher also downloaded signed source releases and ran them).
"""
import fcntl
import hashlib
import os
from pathlib import Path
import plistlib
import re
import runpy
import shutil
import sys
import tarfile
import tempfile


def prepare(resources, support):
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
        archive = resources / 'source.tar.gz'
        with archive.open('rb') as f:
            actual = hashlib.file_digest(f, 'sha256').hexdigest()
        if actual != digest:
            raise ValueError('The Launcher source archive is damaged. Download the app again.')
        stage = Path(tempfile.mkdtemp(prefix='.source-', dir=root))
        try:
            with tarfile.open(archive) as tar:
                tar.extractall(stage, filter='data')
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
    this Launcher's store is kept; an older Launcher's is removed (the code an update runs is always this Launcher's).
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


def newer_launcher_check(resources, support):
    """The home page's job ('apps') reads the Launcher release list at most once in ten minutes, for the version label
    (launcher_releases.py). A Launcher built from a checkout reads nothing; a failure only goes to the log."""
    try:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import launcher_releases as lr
        conf = lr.settings(resources)
        if conf and not lr.checked_recently(support):
            lr.check(support, conf)
    except Exception as error:   # no network, an unreadable list: the Launcher's jobs go on
        print(f'Launcher releases: {error}', file=sys.stderr)


def main():
    resources = Path(__file__).resolve().parent
    support = Path.home() / 'Library/Application Support/MacNativeGames/Builder'
    source = prepare(resources, support).resolve()
    job = sys.argv[1] if len(sys.argv) > 1 else ''
    if job == 'apps':
        newer_launcher_check(resources, support)
    if job == 'build':   # an update's log says which code it builds with: always the code this Launcher carries
        commit = (source / '.mng-source-commit').read_text().strip()[:12]
        zh = os.environ.get('MNG_LANG') == 'zh'
        print(f'代码：{commit}（Launcher 自带的代码）' if zh else f'Code: {commit} (the code this Launcher carries)', flush=True)
    os.chdir(source)
    sys.path.insert(0, str(source))
    os.environ['PYTHONPATH'] = str(source)
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    os.environ['MNG_REPO'] = str(source)
    os.environ['MNG_LAUNCHER_APP'] = str(resources.parent.parent)
    if job in OFFLINE_JOBS:
        store = prepare_offline(resources, support)
        if store is not None:   # tools/deps/offline.py: pip, git and every pinned download come from it
            os.environ['MNG_OFFLINE_STORE'] = str(store)
    runpy.run_module('tools.builder_jobs', run_name='__main__', alter_sys=True)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, tarfile.TarError) as error:
        sys.exit(str(error))
