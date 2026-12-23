#!/usr/bin/env python3
"""Make "MNG Launcher.app": the SwiftUI window of launcher/ (this folder of MacNativeGames), with a Python of its own
inside, run against a MacNativeGames checkout (this one by default: the porting code, its build engine
tools/builder_jobs, its pins and its source, which a release carries as source.tar.gz). The Launcher's code is open
source here again since 2026-12-01 (user: "我要开源launcher 让社区支持新游戏"); the official release is made by the
maintainer alone, with a private add-on for the cases' 3D (--add-on, CoverAddOn.swift). Without one this builds a
complete Launcher, its cases flat.

  python3 launcher/make_app.py [-o "~/Applications/MNG Launcher.app"] [--no-python] [--add-on <folder>]

Steps: swift build (release); the pinned Python of python-build-standalone (PSF licence), downloaded once into the
cache and checked against its SHA-256; the one package the window's job layer needs before a build (cryptography, to
read a game card with the player's keys, at games/totk/requirements.txt's version); Info.plist with this checkout's path
(MNGRepo), so the window runs its tools/builder_jobs; an ad-hoc signature. Runs with the system's python3 (3.9)."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
LAUNCHER_REPO = HERE.parent   # MacNativeGames: launcher/ is this window's code
# MacNativeGames: the porting code the window runs and a release carries (--porting-repo; MNG_PORTING_REPO; else the
# checkout this folder is in). main() sets it from --porting-repo before anything reads it.
REPO = Path(os.environ.get('MNG_PORTING_REPO') or LAUNCHER_REPO).resolve()
NAME = 'MNG Launcher'   # the app's name (user 2026-11-12: "这个打包工具叫 MNG Launcher")
BUNDLE_ID = 'org.macnativegames.launcher'
EXECUTABLE = 'MNGLauncher'   # Contents/MacOS (swift build names its product MNGBuilder, after the target)
# python-build-standalone release 20261021 (three weeks old when pinned), CPython 3.14.9; digest from the release asset
PYTHON_URL = ('https://github.com/astral-sh/python-build-standalone/releases/download/20261021/'
              'cpython-3.14.9%2B20261021-aarch64-apple-darwin-install_only.tar.gz')
PYTHON_SHA256 = '226d696642a8a53d03b4d5b255b1c319b1575a6d44bd723a953c9f507755e36a'
CACHE = Path.home() / 'Library/Caches/MacNativeGames/builder-app'


def say(msg):
    print(msg, flush=True)


def run(cmd, **kw):
    say('$ ' + ' '.join(str(c) for c in cmd))
    subprocess.run([str(c) for c in cmd], check=True, **kw)


def requirement(name):
    """The pinned version of a package in games/totk/requirements.txt, the build's own pins."""
    for line in (REPO / 'games/totk/requirements.txt').read_text().splitlines():
        m = re.match(r'\s*' + re.escape(name) + r'==([^\s#]+)', line)
        if m:
            return f'{name}=={m.group(1)}'
    raise SystemExit(f'{name} is not pinned in games/totk/requirements.txt')


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def zip_app(app, archive):
    # Keep the public local-build path independent of the maintainer's signing
    # tools. Omit xattrs so Archive Utility cannot add AppleDouble sidecars.
    run(['/usr/bin/ditto', '-c', '-k', '--norsrc', '--noextattr', '--keepParent', app, archive])
    archive.with_name(archive.name + '.sha256').write_text(sha256(archive) + '  ' + archive.name + '\n')


def python_archive(cache):
    archive = cache / PYTHON_URL.rsplit('/', 1)[1].replace('%2B', '+')
    if archive.is_file() and sha256(archive) == PYTHON_SHA256:
        return archive
    cache.mkdir(parents=True, exist_ok=True)
    partial = archive.with_name(archive.name + '.partial')
    say(f'downloading {PYTHON_URL}')
    # macOS's curl, not urllib: python.org's Python has no CA certificates until its Install Certificates step
    subprocess.run(['/usr/bin/curl', '-fL', '--retry', '3', '-o', partial, PYTHON_URL], check=True)
    got = sha256(partial)
    if got != PYTHON_SHA256:
        partial.unlink()
        raise SystemExit(f'the Python archive does not match its pinned SHA-256 ({got})')
    partial.replace(archive)
    return archive


# What the Launcher's Python never uses (user 2026-11-22: "123 做"): python3.14 is linked statically (otool -L names no
# libpython) and no module links libpython3.14.dylib, 19 MB; Tcl/Tk serve only tkinter, and the Tk windows are gone
# (2026-11-12, the builder's pages are the Launcher's). About 29 MB unpacked. The interpreter must still start and pip
# must still make a virtual environment (trim_python checks both).
PYTHON_UNUSED = ('lib/libpython3.14.dylib', 'lib/libtcl9.0.dylib', 'lib/libtcl9tk9.0.dylib', 'lib/tcl9', 'lib/tcl9.0',
                 'lib/tk9.0', 'lib/itcl4.3.8', 'lib/thread3.0.6', 'lib/python3.14/tkinter', 'lib/python3.14/idlelib',
                 'lib/python3.14/turtledemo', 'lib/python3.14/lib-dynload/_tkinter.cpython-314-darwin.so')


def trim_python(python):
    """Removes PYTHON_UNUSED (each must be there: a new Python release that moved one is noticed), then checks that the
    interpreter imports what the builds use and makes a virtual environment with pip, and that it stays as it is signed."""
    for name in PYTHON_UNUSED:
        path = python / name
        if path.is_dir() and not path.is_symlink():
            shutil.rmtree(path)
        elif path.exists() or path.is_symlink():
            path.unlink()
        else:
            raise SystemExit(f'{path}: not in this Python; check PYTHON_UNUSED against it')
    py = python / 'bin/python3.14'
    run([py, '-B', '-c', 'import ssl, sqlite3, ctypes, lzma, zlib, json, venv, ensurepip, cryptography'])
    with tempfile.TemporaryDirectory() as t:
        run([py, '-m', 'venv', Path(t) / 'venv'])
        run([Path(t) / 'venv/bin/python', '-m', 'pip', '--version'])
    keep_sealed(python)


# Python writes the bytecode of a module it imports for the first time beside it, a new file that breaks the signed app's
# seal. The Launcher's jobs tell it not to (PYTHONDONTWRITEBYTECODE, bundled_job.py); a build typed by hand in a work
# folder the Launcher made does not (three files on 2026-12-22), and -I ignores the variable. So this Python tells
# itself: sitecustomize is read at every start, in a work folder's environment and with -I too. What a start reads before
# that depends on how it is started (warnings with -W, which pip's own set-up uses, or -X dev; a codec for a Terminal in
# GB18030), so the bytecode of the whole library is in the app (19 MB, 9 more than 1.3.0 has) and there is none to write.
# -O keeps bytecode of its own: nothing here starts Python that way.
NO_BYTECODE = 'import sys\nsys.dont_write_bytecode = True\n'


def keep_sealed(python):
    """Gives the Python NO_BYTECODE and its library's bytecode, then checks that starts which do not ask for it leave
    every file as it was."""
    lib, py = python / 'lib/python3.14', python / 'bin/python3.14'
    (lib / 'sitecustomize.py').write_text(NO_BYTECODE)
    # unchecked: never out of date, else a copy of the app with other dates would have some of it written again
    run([py, '-I', '-B', '-m', 'compileall', '-q', '-f', '--invalidation-mode', 'unchecked-hash', lib])

    def dated():
        return {p: p.stat().st_mtime_ns for p in python.rglob('*') if p.is_file()}

    before = dated()
    env = {k: v for k, v in os.environ.items() if not k.startswith('PYTHON')}   # the builder's may forbid bytecode
    with tempfile.TemporaryDirectory() as t:
        run([py, '-m', 'venv', Path(t) / 'venv'], env=env)
        for start in (py, Path(t) / 'venv/bin/python'):
            run([start, '-W', 'ignore', '-c', 'import sys; sys.dont_write_bytecode or sys.exit("it may write bytecode '
                 'into the app: its sitecustomize.py did not forbid it")'], env=env)
    written = [str(p) for p, date in dated().items() if before.get(p) != date]
    if written:
        raise SystemExit(f'the Python the Launcher carries writes into the app, which breaks its signature: {written[:3]}')


ADD_ON_SOURCES = 'Sources'   # an add-on's Swift files, built with the window's; its CoverAddOns.swift replaces ours
ADD_ON_SCRIPT = 'addon.py'    # its resources(resources, required, say): what it puts in the app, a list
ADD_ON_PICK = 'CoverAddOns.swift'   # the one file an add-on replaces (CoverAddOn.swift)


def add_on_sources(folder):
    """An add-on folder's Swift files (--add-on; CoverAddOn.swift): its CoverAddOns.swift and the files it draws with,
    none of them named as one of the window's own. Stops on a folder that is not an add-on."""
    sources = sorted((folder / ADD_ON_SOURCES).glob('*.swift'))
    if not (folder / ADD_ON_SCRIPT).is_file() or ADD_ON_PICK not in {f.name for f in sources}:
        raise SystemExit(f'{folder}: not a Launcher add-on (needs {ADD_ON_SCRIPT} and {ADD_ON_SOURCES}/{ADD_ON_PICK})')
    clash = {f.name for f in sources} & {f.name for f in (HERE / 'Sources/MNGBuilder').glob('*.swift')} - {ADD_ON_PICK}
    if clash:
        raise SystemExit(f'{folder}: {", ".join(sorted(clash))} would replace the window\'s own sources')
    return sources


def package(scratch, add_on):
    """The package swift build builds: this folder, or, with an add-on, a copy of its package beside the Swift build
    folder with the add-on's Swift files in (this checkout never holds them: the add-on is private, this is not).
    copy2 keeps the files' times, so a build after one with the same sources is incremental."""
    if add_on is None:
        return HERE
    stage = scratch.parent / (scratch.name + '-package')
    shutil.rmtree(stage, ignore_errors=True)
    stage.mkdir(parents=True)
    for name in ('Package.swift', 'Package.resolved'):
        shutil.copy2(HERE / name, stage / name)
    shutil.copytree(HERE / 'Sources', stage / 'Sources')
    for source in add_on_sources(add_on):
        shutil.copy2(source, stage / 'Sources/MNGBuilder' / source.name)
    return stage


def add_on_resources(add_on, resources, required):
    """What the add-on puts in Contents/Resources (its addon.py resources()): a list of what it carried."""
    import importlib.util
    spec = importlib.util.spec_from_file_location('mng_launcher_add_on', add_on / ADD_ON_SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return list(module.resources(resources, required, say))


def add_on_commit(add_on, portable):
    """The add-on's commit, recorded in Info.plist (MNGAddOnCommit); a release's add-on is committed."""
    def git(*args):
        return subprocess.run(['git', '-C', str(add_on), *args], capture_output=True, text=True)
    commit = git('rev-parse', '--short', 'HEAD').stdout.strip()
    if portable and (not commit or git('status', '--porcelain', '--', '.').stdout.strip()):
        raise SystemExit(f'{add_on}: a release needs its add-on committed')
    return commit


SCRATCH_SOURCE = 'mng-package-path'   # in the Swift build folder: the package it was last built from


def own_scratch(scratch, package_path=HERE):
    """A Swift build folder last used by another copy of the package keeps that copy's build plan: swift build then
    says "Build complete!" in 0.09 s and hands back the other copy's program (2026-11-20: the folder of the old
    worktree built none of MNG-Launcher's new sources and the App carried a program without its newest step). The
    plan and the products go (the checked-out packages stay); the folder then records this package."""
    marker = scratch / SCRATCH_SOURCE
    used = marker.read_text().strip() if marker.is_file() else None
    planned = any((scratch / f).exists() for f in ('release.yaml', 'debug.yaml', 'build.db'))
    if used != str(package_path) and (used is not None or planned):
        say(f'the Swift build folder was used by {used or "another copy of the package"}: its build plan is redone')
        for name in ('release.yaml', 'debug.yaml', 'build.db', 'plugin-tools.yaml', 'plugin-tools.db',
                     'release', 'debug'):
            path = scratch / name
            if path.is_symlink() or path.is_file():
                path.unlink()
        for name in (f'{platform.machine()}-apple-macosx', 'plugins'):
            shutil.rmtree(scratch / name, ignore_errors=True)
    scratch.mkdir(parents=True, exist_ok=True)
    marker.write_text(f'{package_path}\n')


SCRATCH_METAL = 'mng-metal-path'   # in the Swift build folder: the Metal compiler its build plan names


def metal_compiler():
    """Where Xcode's Metal compiler is now; '' without one (Command Line Tools alone)."""
    found = subprocess.run(['xcrun', '-f', 'metal'], capture_output=True, text=True)
    return found.stdout.strip() if found.returncode == 0 else ''


def same_metal(scratch, metal):
    """macOS mounts the Metal toolchain at a new path at every start, and the build plan keeps the old one: the first
    build after a restart then stops with "unable to spawn process ... metal" (2026-12-21). The plan goes when the
    compiler moved (or its path was never recorded); what is compiled stays."""
    if not metal:
        return
    marker = scratch / SCRATCH_METAL
    used = marker.read_text().strip() if marker.is_file() else None
    plan = scratch / 'out/Intermediates.noindex/XCBuildData'
    if used != metal and plan.is_dir():
        say('the Metal compiler is at another path than at the last build (a restart): the build plan is redone')
        shutil.rmtree(plan)
    scratch.mkdir(parents=True, exist_ok=True)
    marker.write_text(f'{metal}\n')


def binary(scratch, add_on=None):
    here = package(scratch, add_on)
    own_scratch(scratch, here)
    same_metal(scratch, metal_compiler())
    env = dict(os.environ)
    # --disable-sandbox: SwiftPM compiles a dependency's manifest (SwiftTerm, pinned in Package.swift) in a sandbox of
    # its own, which cannot be made inside another one (this Mac's storage_guard runs every build in sandbox-exec)
    run(['swift', 'build', '-c', 'release', '--disable-sandbox', '--package-path', here, '--scratch-path', scratch], env=env)
    out = subprocess.run(['swift', 'build', '-c', 'release', '--disable-sandbox', '--package-path', str(here),
                          '--scratch-path', str(scratch), '--show-bin-path'], check=True, capture_output=True, text=True).stdout.strip()
    return Path(out) / 'MNGBuilder'


WHATS_NEW = 'whats-new.json'   # launcher/Resources: this version's update notes, carried and published with the release


def read_whats_new(data):
    """The update notes, {'version': 'x.y.z', 'items': [{'zh': …, 'en': …}, …]}, checked: raises ValueError otherwise.
    The same rule as launcher_releases.parse_notes, which reads a newer release's copy."""
    notes = json.loads(data)
    if not isinstance(notes, dict) or set(notes) != {'version', 'items'}:
        raise ValueError(f'{WHATS_NEW} must hold exactly version and items')
    if not isinstance(notes['version'], str) or not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', notes['version']):
        raise ValueError(f'{WHATS_NEW}: version must be major.minor.patch')
    items = notes['items']
    if not isinstance(items, list) or not items or not all(
            isinstance(i, dict) and set(i) == {'zh', 'en'} and all(isinstance(i[k], str) and i[k].strip() for k in i)
            for i in items):
        raise ValueError(f'{WHATS_NEW}: items must be a non-empty list of {{"zh": …, "en": …}}')
    return notes


def whats_new(release_version):
    """mac/Resources/whats-new.json, checked; a release must carry the notes of its own version (user 2026-11-21: "新版本
    必须提交一个 更新说明文件"): the 新功能 sheet shows them, and a Launcher that finds this release newer than itself
    shows them with its 更新 button (launcher_releases.py). Returns the file."""
    path = HERE / 'Resources' / WHATS_NEW
    try:
        notes = read_whats_new(path.read_bytes())
    except (OSError, ValueError) as error:
        raise SystemExit(f'the update notes {path}: {error}')
    if release_version is not None and notes['version'] != release_version:
        raise SystemExit(f'{path} is for {notes["version"]}, this release is {release_version}: write and commit this '
                         f'version\'s update notes first')
    return path


def licenses(scratch, resources):
    """The licence and notice files of every package SwiftPM checked out (SwiftTerm, MIT; swift-argument-parser,
    Apache-2.0, which only SwiftTerm's own tools use), into Contents/Resources/licenses/<package>/: the app carries
    their code. Returns the packages."""
    done = []
    for package in sorted(p for p in (Path(scratch) / 'checkouts').glob('*') if p.is_dir()):
        files = [f for f in package.iterdir() if f.is_file() and re.match(r'(LICEN[CS]E|NOTICE|COPYING)', f.name, re.I)]
        if not files:
            raise SystemExit(f'{package.name}: no licence file in its checkout; the app cannot carry its code without one')
        target = resources / 'licenses' / package.name
        target.mkdir(parents=True, exist_ok=True)
        for f in files:
            shutil.copy2(f, target / f.name)
        done.append(package.name)
    return done


RELEASES_REPO = 'ly05010419/MacNativeGames'   # where MNG Launcher's releases (tag launcher-v*) are published


def check_release_source(repo, commit='HEAD'):
    """Only a committed tree is distributable: no ignored notes, keys, build data or unrelated untracked files.
    Archive the source as data so signing the app cannot change the pinned translator executables inside it.
    commit: HEAD for a Launcher (its window and source must match the checkout), or the commit of a source release.
    """
    if commit == 'HEAD' and subprocess.run(['git', '-C', repo, 'diff', '--quiet', 'HEAD', '--']).returncode:
        raise ValueError('Portable builds require committed source changes; the window and bundled source must match.')
    names = set(subprocess.check_output(['git', '-C', repo, 'ls-tree', '-r', '--name-only', commit], text=True).splitlines())
    # the porting code a job runs (bundled_job.py prepare); the Launcher's own files (JOB_PROGRAMS, UPDATE_PROGRAMS) are
    # in the signed app, from launcher/ (check_launcher)
    required = {
        'build_app.py', 'tools/builder_jobs/__main__.py',
        'games/totk/third_party/d2r_gfx/gfx/nvn/totk_seed_image.h',
        'games/oot/ios/tools/seed_image.py', 'games/totk/ios/tools/seed_image.py',
    }
    missing = required - names
    if missing:
        raise ValueError('Release source is incomplete; commit these dependencies first: ' + ', '.join(sorted(missing)))
    forbidden = names & {'CLAUDE.md', 'AGENTS.md', 'prod.keys', 'title.keys'}
    if forbidden:
        raise ValueError('Local-only files in release source: ' + ', '.join(sorted(forbidden)))


# The Launcher's own programs, in the signed app: the ones that decide what code runs are never taken from a source archive or
# a code update. A Launcher built from a checkout runs the checkout and needs only the ones that replace it.
JOB_PROGRAMS = ('bundled_job.py', 'code_updates.py', 'code_package.py')
UPDATE_PROGRAMS = ('launcher_update.py', 'launcher_releases.py')


def check_launcher(launcher=LAUNCHER_REPO):
    """A release's window and the files it carries from here are committed: what a version is made of can be found."""
    if subprocess.run(['git', '-C', launcher, 'diff', '--quiet', 'HEAD', '--']).returncode:
        raise ValueError("Portable builds require the Launcher's changes committed (launcher/).")
    names = set(subprocess.check_output(['git', '-C', launcher, 'ls-tree', '-r', '--name-only', 'HEAD'], text=True).splitlines())
    folder = HERE.relative_to(LAUNCHER_REPO).as_posix()   # launcher/ in any checkout
    missing = {f'{folder}/{name}' for name in (*JOB_PROGRAMS, *UPDATE_PROGRAMS)} - names
    if missing:
        raise ValueError("The Launcher's own files are not committed: " + ', '.join(sorted(missing)))


def build_python(cache=None):
    """The Python a release's own steps run the porting code on (tools/prebuilt.py, the offline store, the source list):
    the pinned one this Launcher carries (python_archive), unpacked once into the cache, untrimmed. Never a Python of the
    machine (user 2026-11-25: "只用我们的 launcher里的 环境"): until then this took python.org's or Homebrew's 3.14, and a
    Mac without one could not make a release. tests/test_launcher_build_python.py."""
    cache = CACHE if cache is None else Path(cache)
    archive = python_archive(cache)   # also makes the cache folder
    folder = cache / f'build-python-{PYTHON_SHA256[:16]}'
    python = folder / 'python/bin/python3.14'
    if (folder / '.ready').is_file() and python.is_file():
        return str(python)
    stage = Path(tempfile.mkdtemp(prefix='.build-python-', dir=cache))
    try:
        with tarfile.open(archive) as t:
            t.extractall(stage, filter='data') if sys.version_info >= (3, 12) else t.extractall(stage)
        (stage / '.ready').write_text(PYTHON_SHA256 + '\n')
        shutil.rmtree(folder, ignore_errors=True)
        stage.rename(folder)
    finally:
        shutil.rmtree(stage, ignore_errors=True)
    return str(python)


def prebuilt_programs(repo, commit, scratch, store=None, reference=None):
    """tools/prebuilt.py build in an unpacked copy of the commit, in scratch (outside the checkout): the folder of
    programs a source archive carries so a player's build compiles nothing (user 2026-11-17). Reused when scratch
    already holds this commit's complete folder. store (the offline store) gives the libraries the runtimes link,
    reference the folder of the recorded spirv-cross (tools/prebuilt.py MNG_OFFLINE_STORE, MNG_PREBUILT_REFERENCE): the
    programs run on macOS 26 whatever Mac makes the release (user 2026-11-26, #2395)."""
    folder = _prebuilt_programs(repo, commit, scratch, store, reference)
    if folder is not None:
        check_prebuilt(repo, folder)
    return folder


def check_prebuilt(repo, folder):
    """SystemExit unless the folder's spirv-cross is the recorded one and no program needs a macOS newer than the
    commit's tools/prebuilt.py MACOS_MIN (a reused folder too: one made on the macOS 27 Mac before 2026-11-26 is not)."""
    sys.path.insert(0, str(repo))
    try:
        import tools.prebuilt as prebuilt
    finally:
        sys.path.remove(str(repo))
    if not hasattr(prebuilt, 'check_macos_min'):
        return   # a commit before the check: its archive is as it was
    prebuilt.check_macos_min(folder)
    code = prebuilt._tool('translator_code').code_sha256(folder / 'spirv-cross')
    if code != prebuilt.SPIRV_CROSS_CODE:
        raise SystemExit(f'{folder}/spirv-cross: code {code[:16]}…, not the recorded {prebuilt.SPIRV_CROSS_CODE[:16]}…')


def check_macos_min(repo, app, minimum):
    """SystemExit when anything the app carries (its programs, the source archive's .prebuilt, the offline store's
    libraries and programs) needs a macOS newer than its LSMinimumSystemVersion (the porting repository's
    tools/macho_minos.py; user 2026-11-26: "哪怕我用这个新机器打包 26依然支持", #2395)."""
    tool = Path(repo) / 'tools/macho_minos.py'
    if not tool.is_file():
        raise SystemExit(f'{repo} has no tools/macho_minos.py: a release must check what macOS its programs need')
    import importlib.util
    spec = importlib.util.spec_from_file_location('_macho_minos', tool)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    bad = module.too_new([app], minimum)
    if bad:
        raise SystemExit(f'{len(bad)} Mach-O image(s) in {app.name} need a macOS newer than {minimum} '
                         '(LSMinimumSystemVersion), which players on it cannot use:\n'
                         + '\n'.join(f'  {m}  {what}' for what, m in bad[:30]))
    say(f'every program and library the app carries runs on macOS {minimum}')


def _prebuilt_programs(repo, commit, scratch, store, reference):
    full = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', '--verify', commit + '^{commit}'], text=True).strip()
    if subprocess.run(['git', '-C', str(repo), 'cat-file', '-e', f'{full}:tools/prebuilt.py'], capture_output=True).returncode:
        return None   # a commit before tools/prebuilt.py: its archive is the source alone, as it was
    copy = Path(scratch) / f'prebuilt-{full[:12]}'
    sys.path.insert(0, str(repo))
    try:
        import tools.prebuilt as prebuilt
    finally:
        sys.path.remove(str(repo))
    if copy.is_dir() and prebuilt.complete(copy):
        return copy / prebuilt.FOLDER
    shutil.rmtree(copy, ignore_errors=True)
    copy.mkdir(parents=True)
    archive = subprocess.run(['git', '-C', str(repo), 'archive', '--format=tar', full], check=True, capture_output=True).stdout
    import io
    with tarfile.open(fileobj=io.BytesIO(archive)) as t:
        t.extractall(copy, filter='data') if sys.version_info >= (3, 12) else t.extractall(copy)
    (copy / '.mng-source-commit').write_text(full + '\n')
    say(f'prebuilt programs of {full[:12]} (tools/prebuilt.py, a few minutes)')
    env = dict(os.environ)
    if store is not None:
        env['MNG_OFFLINE_STORE'] = str(store)
    if reference is not None:
        env['MNG_PREBUILT_REFERENCE'] = str(reference)
    run([build_python(), '-B', copy / 'tools/prebuilt.py', 'build', copy], env=env)
    if not prebuilt.complete(copy):
        raise SystemExit(f'{copy}: tools/prebuilt.py did not make every program')
    return copy / prebuilt.FOLDER


def offline_store(repo, scratch, destination):
    """Resources/offline.tar: everything a build of any game would download (the porting repository's
    tools/deps/offline_pack.py; user 2026-11-20: "launcher 的目标 用户安装就能用 不需要 联网， 所有东西 我们打包的时候 都放进去";
    most players are in China, where GitHub cannot be reached). One uncompressed tar of what is already compressed, as
    the source archive is (bundled_job.py prepare_offline unpacks it once): notarization reads zip files, and a Python
    wheel is one. The store is kept in CACHE/offline-store, so the next release downloads only what changed; a release
    carries it only when offline_pack.py check passed for this very store with the network off, which proves a build
    needs nothing else. The check denies the network itself and is run here (user 2026-11-25: until then a person ran it
    under the storage guard's --offline, which is retired and refuses every command on the new Mac). Returns the tar's
    SHA-256."""
    store = Path(scratch)
    if subprocess.run(['git', '-C', str(repo), 'cat-file', '-e', 'HEAD:tools/deps/offline_pack.py'], capture_output=True).returncode:
        raise SystemExit(f'{repo} has no tools/deps/offline_pack.py: a release must carry the offline store')
    say('offline store (tools/deps/offline_pack.py build: every download a build would make)')
    run([build_python(), '-B', '-m', 'tools.deps.offline_pack', 'build', store], cwd=repo)
    sys.path.insert(0, str(repo))
    try:
        from tools.deps.offline_pack import checked
    finally:
        sys.path.remove(str(repo))
    if not checked(store):   # a store already checked for this very manifest is not checked again
        say('offline store check (tools/deps/offline_pack.py check: every item from the store alone, the network denied)')
        run([build_python(), '-B', '-m', 'tools.deps.offline_pack', 'check', store], cwd=repo)
    if not checked(store):
        raise SystemExit(f'the offline store {store} has not passed its check with the network off: in {repo} run\n  '
                         f'{build_python()} -B -m tools.deps.offline_pack check {store}\nand read what it lacks')
    def plain(info):   # no owner or build machine names in the archive
        info.uid = info.gid = 0
        info.uname = info.gname = ''
        return info
    with tarfile.open(destination, 'w', format=tarfile.PAX_FORMAT) as t:
        t.add(store, arcname='offline', filter=plain)
    say(f'offline store: {destination.stat().st_size / 1e6:.0f} MB')
    return sha256(destination)


def source_paths(repo, commit):
    """The pathspecs of what the Launcher carries of the commit: its games and the code its jobs run, not the other
    games, the iPhone / iPad parts or the tests (the porting repository's tools/launcher_source.py; user 2026-11-22:
    "123 做": 494 MB unpacked before, 260 MB of it games the Launcher does not build). A commit without that file:
    everything, as before."""
    if subprocess.run(['git', '-C', str(repo), 'cat-file', '-e', f'{commit}:tools/launcher_source.py'],
                      capture_output=True).returncode:
        return []
    out = subprocess.run([build_python(), '-B', str(Path(repo) / 'tools/launcher_source.py'), 'pathspecs', commit],
                         capture_output=True, text=True, check=True).stdout.split('\n')
    return ['--', *[line for line in out if line]]


CODE_RECORD = '.mng-code.json'   # in the source archive (tools/game_code.py FILE)


def code_record(repo, commit):
    """Which code the commit is, for its source archive: its number, and for every game which code its app is made of (the
    porting repository's tools/game_code.py). The update buttons and code updates go by it. None for a commit from before
    that file."""
    if subprocess.run(['git', '-C', str(repo), 'cat-file', '-e', f'{commit}:tools/game_code.py'], capture_output=True).returncode:
        return None
    return subprocess.run([build_python(), '-B', str(Path(repo) / 'tools/game_code.py'), commit], stdout=subprocess.PIPE, check=True).stdout


def source_archive(repo, destination, commit='HEAD', prebuilt=None):
    """git archive of the commit (tar.gz), with the record of which code it is (code_record) and prebuilt (a .prebuilt
    folder of this commit, prebuilt_programs) added as .prebuilt when given."""
    check_release_source(repo, commit)
    paths, record = source_paths(repo, commit), code_record(repo, commit)
    if prebuilt is None and record is None:
        run(['git', '-C', repo, 'archive', '--format=tar.gz', '-o', destination, commit, *paths])
        return sha256(destination)
    import gzip
    import io
    tar = Path(str(destination) + '.tar')
    run(['git', '-C', repo, 'archive', '--format=tar', '-o', tar, commit, *paths])

    def plain(info):   # no owner or build machine names in the archive
        info.uid = info.gid = 0
        info.uname = info.gname = ''
        return info
    with tarfile.open(tar, 'a') as t:
        if record is not None:
            entry = tarfile.TarInfo(CODE_RECORD)
            entry.size, entry.mode = len(record), 0o644
            t.addfile(entry, io.BytesIO(record))
        if prebuilt is not None:
            t.add(prebuilt, arcname='.prebuilt', filter=plain)
    with open(tar, 'rb') as src, gzip.open(destination, 'wb') as dst:
        shutil.copyfileobj(src, dst)
    tar.unlink()
    return sha256(destination)


def release_settings():
    """Where a Release Launcher finds a newer Launcher (launcher_releases.py: the version label and the update button) and
    newer code for the games (code_updates.py; user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用"). The website
    is asked only when GitHub does not answer: GitHub cannot be reached from much of China."""
    return {'MNGLauncherReleases': RELEASES_REPO,
            'MNGCodeUpdates': [f'https://github.com/{RELEASES_REPO}/releases/download/code/', 'https://mac-native-games.com/code/']}


CODE_TYPE = 'org.macnativegames.code-update'   # a code update as a file (code_package.py), from the website or a net disk


def icon(resources):
    """Resources/AppIcon.icns from mac/Resources/AppIcon.png (the project's own artwork, 1024 px, the shape
    on the macOS icon grid), every size iconutil wants, drawn with AppKit (resize_icon.js; sips writes through the
    user's temporary folder, which this Mac's build sandbox refuses)."""
    art = HERE / 'Resources/AppIcon.png'
    iconset = resources / 'AppIcon.iconset'
    iconset.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            name = f'icon_{size}x{size}{"@2x" if scale == 2 else ""}.png'
            run(['/usr/bin/osascript', '-l', 'JavaScript', HERE / 'resize_icon.js', art, str(size * scale), iconset / name],
                stdout=subprocess.DEVNULL)
    run(['iconutil', '-c', 'icns', iconset, '-o', resources / 'AppIcon.icns'])
    shutil.rmtree(iconset)


def info(repo):
    commit = subprocess.run(['git', '-C', str(repo), 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True).stdout.strip()
    return {
        'CFBundleName': NAME, 'CFBundleDisplayName': NAME, 'CFBundleIdentifier': BUNDLE_ID,
        'CFBundleExecutable': EXECUTABLE, 'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': '1.0',
        'CFBundleVersion': '1', 'LSMinimumSystemVersion': '26.0', 'NSHighResolutionCapable': True,
        'LSApplicationCategoryType': 'public.app-category.developer-tools',
        # the window's two languages (T.s(en, cn)): macOS offers a per-app language in System Settings only for an app
        # that lists them (issue #2447); the window follows it through Locale.preferredLanguages (GameStrings.swift T.zh)
        'CFBundleDevelopmentRegion': 'en', 'CFBundleLocalizations': ['en', 'zh-Hans'],
        # a code update opens with the Launcher: a double click, a drop on its icon
        'UTExportedTypeDeclarations': [{
            'UTTypeIdentifier': CODE_TYPE, 'UTTypeDescription': 'MNG code update', 'UTTypeConformsTo': ['public.data'],
            'UTTypeTagSpecification': {'public.filename-extension': ['mngcode']}}],
        'CFBundleDocumentTypes': [{'CFBundleTypeName': 'MNG code update', 'CFBundleTypeRole': 'Viewer', 'LSHandlerRank': 'Owner',
                                   'LSItemContentTypes': [CODE_TYPE]}],
        'MNGRepo': str(repo), 'MNGSourceCommit': commit, 'CFBundleIconFile': 'AppIcon',
        'MNGLauncherCommit': subprocess.run(['git', '-C', str(HERE), 'rev-parse', '--short', 'HEAD'],
                                            capture_output=True, text=True).stdout.strip(),
    }


def main(argv):
    global REPO   # the porting checkout, from --porting-repo, for every step below
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('-o', '--out', type=Path, default=Path.home() / 'Applications' / f'{NAME}.app')
    ap.add_argument('--porting-repo', type=Path, default=REPO,
                    help='the MacNativeGames checkout the window runs and a release carries (default: %(default)s)')
    ap.add_argument('--scratch', type=Path, default=CACHE / 'swift', help='the Swift build folder')
    ap.add_argument('--no-python', action='store_true', help='use /opt/homebrew/bin/python3.14 instead of carrying one')
    ap.add_argument('--portable', action='store_true', help='bundle committed source for download and installation on another Mac')
    # No default (user 2026-11-17: "版本号 不对？？？"): a default of 1.0.0 made every Launcher built from a checkout show
    # "1.0.0", a release that is not it. A release (--portable) names its version; one built here has none and says so
    # (App.swift VersionLabel: 开发版 and its commit).
    ap.add_argument('--version', help='release version (major.minor.patch); --portable needs it')
    ap.add_argument('--zip', type=Path, help='also write a ZIP download containing the app')
    # The store and the recorded spirv-cross live where a new Mac keeps them (the private release tool passes
    # keep/launcher-release): 1.1.5 was made on a new Mac whose cache held no store, so its prebuilt items were compiled
    # again on macOS 27 (user 2026-11-26: "除了 代码 一切不能和 1.1.4 保持不变").
    ap.add_argument('--offline-store', type=Path, default=CACHE / 'offline-store',
                    help='the offline store a release carries (default: %(default)s)')
    ap.add_argument('--prebuilt-reference', type=Path,
                    help="the folder of the recorded spirv-cross (tools/prebuilt.py SPIRV_CROSS_CODE); --portable needs it")
    # the official release's own cases (CoverAddOn.swift), kept outside this repository; without it a complete Launcher
    ap.add_argument('--add-on', type=Path, help='a folder of Swift files and addon.py that draws the cases (CoverAddOn.swift)')
    a = ap.parse_args(argv)
    add_on = a.add_on.expanduser().resolve() if a.add_on else None
    if add_on is not None:
        add_on_sources(add_on)   # stops before the long steps on a folder that is not one
    REPO = a.porting_repo.expanduser().resolve()
    if not (REPO / 'tools/builder_jobs/__main__.py').is_file() or not (REPO / 'build_app.py').is_file():
        raise SystemExit(f'{REPO} is not a MacNativeGames checkout (no tools/builder_jobs, build_app.py): --porting-repo')
    out = a.out.expanduser().resolve()
    if out.suffix != '.app':
        raise SystemExit('-o must end in .app')
    if a.portable and a.version is None:
        raise SystemExit('--portable needs --version (major.minor.patch)')
    if a.portable and a.prebuilt_reference is None:
        raise SystemExit('--portable needs --prebuilt-reference (the folder of the recorded spirv-cross)')
    if a.version is not None and not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', a.version):
        raise SystemExit('--version must be major.minor.patch')
    if a.portable and (a.no_python or platform.machine() != 'arm64'):
        raise SystemExit('Portable releases require Apple silicon and the bundled Python (no --no-python).')
    if any(out == r or r in out.parents for r in (REPO, LAUNCHER_REPO, *([add_on] if add_on else []))):
        raise SystemExit('The built app must be outside the source checkouts.')
    notes = whats_new(a.version if a.portable else None)   # before the long steps: a release without its notes stops here
    if a.portable:
        check_release_source(REPO)
        check_launcher()
    addon_commit = add_on_commit(add_on, a.portable) if add_on else None
    exe = binary(a.scratch.expanduser(), add_on)
    stage = out.with_name(out.name + '.partial')
    shutil.rmtree(stage, ignore_errors=True)
    (stage / 'Contents/MacOS').mkdir(parents=True)
    (stage / 'Contents/Resources').mkdir()
    shutil.copy2(exe, stage / 'Contents/MacOS' / EXECUTABLE)
    say('licences: ' + ', '.join(licenses(a.scratch.expanduser(), stage / 'Contents/Resources')))
    icon(stage / 'Contents/Resources')
    shutil.copy2(notes, stage / 'Contents/Resources' / WHATS_NEW)   # the 新功能 sheet's list (WhatsNew.swift)
    # no game's art: a case shows its built app's icon, made from the player's own files (user 2026-12-01: "开源部分 不要有
    # 侵权资源", "封面用玩家自己的游戏文件"; until then every Launcher carried the official key art and its depth maps)
    if add_on is not None:
        carried = add_on_resources(add_on, stage / 'Contents/Resources', required=a.portable)
        say(f'add-on {add_on.name}: ' + (', '.join(carried) if carried else 'nothing carried'))
    else:
        say('no add-on: the cases are flat')
    plist = info(REPO)
    if addon_commit is not None:
        plist['MNGAddOnCommit'] = addon_commit
    if a.version is not None:   # a checkout's build keeps info()'s placeholder; its window says 开发版, not a version
        plist['CFBundleShortVersionString'] = a.version
        plist['CFBundleVersion'] = a.version
    if a.portable:
        plist.pop('MNGRepo')
        plist['MNGSourceCommit'] = subprocess.check_output(['git', '-C', REPO, 'rev-parse', 'HEAD'], text=True).strip()
        store = a.offline_store.expanduser().resolve()
        # the store first: the prebuilt runtimes link its libraries (tools/prebuilt.py MNG_OFFLINE_STORE)
        plist['MNGOfflineStoreSHA256'] = offline_store(REPO, store, stage / 'Contents/Resources/offline.tar')
        # with the programs a build compiles, made from this commit (tools/prebuilt.py): players need no command line tools
        programs = prebuilt_programs(REPO, 'HEAD', a.scratch.expanduser().parent / 'prebuilt', store,
                                     a.prebuilt_reference.expanduser().resolve() if a.prebuilt_reference else None)
        plist['MNGSourceArchiveSHA256'] = source_archive(REPO, stage / 'Contents/Resources/source.tar.gz', prebuilt=programs)
        plist.update(release_settings())
        # the code that unpacks the carried source, and the code that takes newer code, live in the signed app
        for name in JOB_PROGRAMS:
            shutil.copy2(HERE / name, stage / 'Contents/Resources' / name)
    # the code that replaces the Launcher with a newer release (launcher_update.py, the update button) and reads the
    # release list (launcher_releases.py, which it imports), in every Launcher: the porting checkout a checkout's
    # Launcher runs reads them from launcher/ as well
    for name in UPDATE_PROGRAMS:
        shutil.copy2(HERE / name, stage / 'Contents/Resources' / name)
    if not a.no_python:
        with tarfile.open(python_archive(CACHE)) as t:
            t.extractall(stage / 'Contents/Resources', filter='data') if sys.version_info >= (3, 12) else t.extractall(stage / 'Contents/Resources')
        py = stage / 'Contents/Resources/python/bin/python3.14'
        run([py, '-m', 'pip', 'install', '-q', '--disable-pip-version-check', '--no-compile', requirement('cryptography')])
        trim_python(stage / 'Contents/Resources/python')
    else:
        plist['MNGPython'] = '/opt/homebrew/bin/python3.14'
    with open(stage / 'Contents/Info.plist', 'wb') as f:
        plistlib.dump(plist, f)
    if a.portable:
        check_macos_min(REPO, stage, plist['LSMinimumSystemVersion'])
    # The designated requirement is the bundle ID, not the ad-hoc default (this build's code hash): macOS keeps the
    # "removable volume" permission by it, so a rebuilt Launcher is not asked again (2026-11-15: TCC.db held a cdhash for
    # org.macnativegames.launcher; build_app.sign_app does the same for the game apps).
    run(['codesign', '--force', '--deep', '--sign', '-', f'-r=designated => identifier "{BUNDLE_ID}"', stage])
    run(['codesign', '--verify', '--deep', '--strict', stage])
    if out.exists():
        shutil.rmtree(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    stage.rename(out)
    say(f'made {out} (source {REPO}, commit {plist["MNGSourceCommit"]}; Launcher {plist["MNGLauncherCommit"]}); '
        'open it from Finder')
    if a.zip:
        archive = a.zip.expanduser().resolve()
        if any(archive == r or r in archive.parents for r in (REPO, LAUNCHER_REPO, out)):
            raise SystemExit('The ZIP must be outside the source checkouts and the app.')
        archive.parent.mkdir(parents=True, exist_ok=True)
        zip_app(out, archive)
        say(f'download: {archive} (ad-hoc signed; not notarized)')


if __name__ == '__main__':
    main(sys.argv[1:])
