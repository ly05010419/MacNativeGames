"""What a finished build leaves in the work folder that no later build reads.

Mirrors games/oot/work_prune.py for Fire Emblem: Fortune's Weave: moves superseded
translation caches, *.previous-* bundles/libraries, and chain-named compute-pipelines
folders into build/.trash-<time> and deletes them in a detached process.
"""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import time

TRASH = '.trash-'


def _seed_contexts(build):
    """Translation contexts the seeds of this work folder were made with, by version folder name."""
    keep = {}
    for manifest in build.glob('shader-seed*/*/seed-manifest.json'):
        try:
            context = json.loads(manifest.read_text()).get('translation_context_sha256')
        except (OSError, ValueError):
            continue
        if context:
            keep.setdefault(manifest.parent.name, set()).add(context)
    return keep


def superseded(tree):
    """Paths under tree/build no later build reads. Nothing outside tree/build, no symbolic links."""
    build = Path(tree) / 'build'
    found = []
    contexts = _seed_contexts(build)
    for version in sorted((build / 'ns2-seed-cache').glob('*')):
        keep = contexts.get(version.name)
        if not keep or not version.is_dir() or version.is_symlink():
            continue
        found += [p for p in sorted(version.iterdir()) if p.is_dir() and not p.is_symlink() and p.name not in keep]
    found += sorted(p for p in (build / 'shader-bundles').glob('*.previous-*') if p.is_dir() and not p.is_symlink())
    found += sorted(p for p in build.glob('shader-libs*.previous-*') if p.is_dir() and not p.is_symlink())
    compute = build / 'compute-pipelines'
    for suffix in ('', '-title'):
        chain = [p for p in compute.glob('fefw-native-*') if p.is_dir() and not p.is_symlink() and p.name.endswith('-title') == bool(suffix)]
        if (compute / ('archive' + suffix)).is_dir():
            found += sorted(chain)
        elif len(chain) > 1:
            newest = max(chain, key=lambda p: ((p / 'pipelines').stat().st_mtime if (p / 'pipelines').exists() else 0, p.name))
            found += sorted(p for p in chain if p != newest)
    return found


def trash_folders(tree):
    """Trash folders a previous prune left (its delete was interrupted or is still running)."""
    return sorted(p for p in (Path(tree) / 'build').glob(TRASH + '*') if p.is_dir() and not p.is_symlink())


def prune(tree, log=print, delete=True):
    """Move what superseded() names into one trash folder and delete it in a detached process."""
    build = (Path(tree) / 'build').resolve()
    moved = []
    found = superseded(tree)
    if found:
        trash = build / f'{TRASH}{time.time_ns()}'
        trash.mkdir()
        for i, path in enumerate(found):
            if build not in path.resolve().parents:
                raise ValueError(f'refusing to remove {path}: not inside {build}')
            path.rename(trash / f'{i:04d}-{path.name}')
            moved.append(path)
        log(f'work folder: {len(moved)} superseded folders no later build reads moved out to be deleted: '
            + ', '.join(str(p.relative_to(Path(tree))) for p in moved[:6]) + (' …' if len(moved) > 6 else ''))
    left = trash_folders(tree)
    detached = dict(start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, close_fds=True)
    if left and delete:
        subprocess.Popen([sys.executable, '-I', '-B', __file__, '--delete', *map(str, left)], **detached)
    if delete and old_spv(tree, limit=1):
        subprocess.Popen([sys.executable, '-I', '-B', __file__, '--delete-spv', str(tree)], **detached)
    return moved


def _unlink_all(files, threads=8):
    from concurrent.futures import ThreadPoolExecutor

    def one(path):
        try:
            os.unlink(path)
        except OSError:
            pass
    with ThreadPoolExecutor(threads) as pool:
        for _ in pool.map(one, files, chunksize=256):
            pass


def _rmtree_parallel(root):
    files, dirs = [], []
    for here, subdirs, names in os.walk(root, topdown=False):
        files += [os.path.join(here, n) for n in names]
        files += [os.path.join(here, d) for d in subdirs if os.path.islink(os.path.join(here, d))]
        dirs.append(here)
    _unlink_all(files)
    for d in dirs:
        try:
            os.rmdir(d)
        except OSError:
            pass
    if os.path.isdir(root):
        shutil.rmtree(root, ignore_errors=True)


def delete_trash(paths):
    for p in map(Path, paths):
        if p.name.startswith(TRASH) and p.is_dir() and not p.is_symlink():
            _rmtree_parallel(str(p))


def old_spv(tree, older_than_s=600, limit=None):
    build = Path(tree) / 'build'
    cutoff = time.time() - older_than_s
    found = []
    for version in (build / 'ns2-seed-cache').glob('*'):
        for context in version.glob('*'):
            if not context.is_dir() or context.is_symlink():
                continue
            with os.scandir(context) as it:
                for e in it:
                    if e.name.endswith('.spv') and e.is_file(follow_symlinks=False) and e.stat(follow_symlinks=False).st_mtime < cutoff:
                        found.append(e.path)
                        if limit and len(found) >= limit:
                            return found
    return found


if __name__ == '__main__':
    if len(sys.argv) >= 3 and sys.argv[1] == '--delete':
        os.nice(10)
        delete_trash(sys.argv[2:])
    elif len(sys.argv) == 3 and sys.argv[1] == '--delete-spv':
        os.nice(10)
        _unlink_all(old_spv(sys.argv[2]))
    elif len(sys.argv) == 2:
        prune(sys.argv[1])
    else:
        sys.exit('usage: work_prune.py <work folder>/fefw | --delete <trash folder> ... | --delete-spv <work folder>/fefw')
