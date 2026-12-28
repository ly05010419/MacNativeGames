#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

OT0 = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(OT0 / 'scripts'))
import versions
if str(OT0.parents[1]) not in sys.path:   # the repository root, after this folder's own modules
    sys.path.append(str(OT0.parents[1]))
from tools.failure_reason import failure_reason  # noqa: E402  the last error of a failed step, on its ERROR line
from tools.port_app.make_path import make_path  # noqa: E402  every port's make WORK= (issue #2284)
from tools.port_app import adapter, bundle, game_data  # noqa: E402  the shared steps, the app's signing, its GameData bundle
from tools.port_app.digests import Digests  # noqa: E402  the RomFS image's digest, read once while unchanged

APP_NAME = 'Octopath Traveler 0'
BUNDLE_ID = 'org.macnativegames.ot0'   # Makefile app: CFBundleIdentifier
VERIFIED = 'build/verified-inputs.json'   # the digest record (tools/port_app/digests.py)
MODULES = ('sdk', 'subsdk0', 'main')
REWRITE_FILES = ('patched.bin', 'fixups.tsv', 'gates.tsv', 'cuts.tsv', 'obs.tsv', 'params.tsv', 'sites.tsv')
DEPS = ('opus', 'libvpx')   # linked statically by the Makefile (tools/deps)
APP_FILESYSTEMS = ('apfs', 'hfs')
WORK_UNSAFE = ':$"'
MAKE_UNSAFE = '$"'
HEADROOM = 2 << 30
HELP = f"""Build {APP_NAME} for Apple silicon from your own game files, in one command.

    cd games/ot0
    python3.14 scripts/build_ot0.py --game <card image or base game> --update <1.0.3, 1.0.4 or 1.0.5 update.nsp> -k <prod.keys>
                                    [--work <folder>] [--out <folder>]

Steps (a second run reuses every finished one):
  1. code: the update's ExeFS, identified as {versions.supported()} by its hashes (never by the file name)
  2. data: the RomFS merged from the game file and the update, all six IVFC levels verified
  3. rewrite: every module rewritten for Apple silicon (third_party/d2r), checked against assets/expected-<version>.json
  4. runtime: make prepare runtime shader-tools (the tables, the native host, the NVN-on-Metal layer, the shader tools)
  5. app: "{APP_NAME}.app" next to the game file (or in --out), which carries everything it runs with
The first build needs internet access (Python packages, SPIRV-Cross) and about 10 GB free for the work folder
(OT0_build by default; git ignores it), whose path must not contain spaces, : or $. The app must go on an APFS or Mac OS
Extended volume. One app holds one version:
building the other version into the same folder replaces it, so give that one another --out to keep both.
MNG Launcher's express update runs it with --from-work <the app's version> --work --out in place of the game files: the
same steps, on what an earlier build took from the game files into the work folder.
Game data stays in the work folder and in the app; never share either. Saves, the shader cache, mods and the log live in
~/Library/Application Support/MacNativeGames/OT0 and ~/Library/Logs/MacNativeGames/ot0.log."""


class BuildError(Exception):
    pass


def pinned_deps(*names):
    """OPUS_PREFIX, VPX_PREFIX, … in this process's environment, which the Makefile reads: the repository's tools/deps
    makes them once per Mac from pinned sources, so no Homebrew is needed (2026-11-12)."""
    from tools.deps import DepsError, env
    try:
        os.environ.update(env(*names))
    except DepsError as e:
        raise BuildError(str(e)) from None


def need_game(path, what, version):
    """Before a step clears a result it cannot use: without the game files (--from-work) nobody can make it again."""
    adapter.need_game(path, f'{what} of {versions.expected(version)["display_version"]}', BuildError)


def say(message):
    print(f'[{time.strftime("%H:%M:%S")}] {message}', flush=True)


def run(cmd, log, env=None):
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, 'w') as f:
        code = subprocess.run([str(c) for c in cmd], cwd=OT0, env=env, stdout=f, stderr=subprocess.STDOUT).returncode
    if code:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-20:])
        raise BuildError(f'{log.stem} failed (exit {code}){failure_reason(tail.splitlines())}; full output: {log}\n{tail}')


def sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(8 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def existing(path):
    while not path.exists():
        path = path.parent
    return path


def filesystem(path):
    mount = existing(path).resolve()
    while not os.path.ismount(mount):
        mount = mount.parent
    table = subprocess.run(['mount'], capture_output=True, text=True).stdout
    found = re.search(rf'^\S.* on {re.escape(str(mount))} \(([^,)]+)', table, re.M)
    return found.group(1) if found else 'unknown'


def unsafe(path, chars, spaces):
    return sorted({c for c in str(path) if c in chars or (spaces and c.isspace())})


def largest_romfs():
    return max(pinned['romfs']['size'] for pinned in versions.VERSIONS.values())


def check_setup(work, out, inputs):
    if sys.version_info < (3, 14):
        raise BuildError(f'needs Python 3.14 (this is {sys.version.split()[0]}): start the build with python3.14')
    if subprocess.run(['xcrun', '--find', 'clang'], capture_output=True).returncode:
        raise BuildError("Xcode's Command Line Tools are missing: run xcode-select --install")
    pinned_deps(*DEPS)
    # a space is fine: make is given the work folder through tools/port_app/make_path (a link without one, issue #2284)
    # and every path in a recipe is quoted (MNG Launcher's work folders can have one)
    bad = unsafe(work, WORK_UNSAFE, spaces=False)
    if bad:
        raise BuildError(f'the work folder\'s path has {" ".join(repr(c) for c in bad)}, which make cannot handle: {work}\n'
                         f'choose another with --work (for example --work ~/Games/OT0_build)')
    for path in (out, *inputs):
        bad = unsafe(path, MAKE_UNSAFE, spaces=False)
        if bad:
            raise BuildError(f'{path} has {" ".join(repr(c) for c in bad)}, which make cannot pass on: rename or move it')
    kind = filesystem(out)
    if kind not in APP_FILESYSTEMS:
        raise BuildError(f'{existing(out)} is on a volume formatted as {kind}, where macOS cannot sign the app: '
                         f'choose a folder on your Mac\'s disk with --out')
    if os.stat(existing(out)).st_dev != os.stat(existing(work)).st_dev:
        need = largest_romfs() + (1 << 30)
        if shutil.disk_usage(existing(out)).free < need:
            raise BuildError(f'{existing(out)} is on another volume than the work folder, so the app is a full copy there: '
                             f'it needs about {need / 2**30:.0f} GB free')


def environment(work, logs):
    py = work / 'venv/bin/python'
    requirements = (OT0 / 'requirements.txt').read_text()
    stamp = work / 'venv/requirements.txt'
    if not py.exists() or not stamp.is_file() or stamp.read_text() != requirements:
        say('1/5 code: installing the Python packages the scripts need (once)')
        shutil.rmtree(work / 'venv', ignore_errors=True)
        run([sys.executable, '-m', 'venv', work / 'venv'], logs / 'venv.log')
        run([py, '-m', 'pip', 'install', '-q', '-r', OT0 / 'requirements.txt'], logs / 'pip.log')
        stamp.write_text(requirements)
    return py


def exefs_matches(exefs, version):
    pinned = versions.expected(version)['exefs_sha256']
    return all((exefs / name).is_file() and sha256(exefs / name) == sha for name, sha in pinned.items())


def code(py, update, keys, work, logs):
    staging = work / '.identify'
    shutil.rmtree(staging, ignore_errors=True)
    say('1/5 code: extracting the update\'s ExeFS and identifying its version')
    try:
        run([py, 'scripts/extract_code.py', update, '--keys', keys, '--work', staging], logs / 'extract_code.log')
        found = [d for d in (staging / 'extracted').iterdir() if d.name in versions.VERSIONS]
        if len(found) != 1:
            raise BuildError(f'extract_code.py wrote no version folder under {staging / "extracted"}')
        version = found[0].name
        target = work / f'extracted/{version}'
        if exefs_matches(target / 'exefs', version):
            say(f'1/5 code: {versions.expected(version)["display_version"]}, already extracted')
        else:
            shutil.rmtree(target / 'exefs', ignore_errors=True)
            target.mkdir(parents=True, exist_ok=True)
            (found[0] / 'exefs').rename(target / 'exefs')
            (found[0] / 'extraction-manifest.json').replace(target / 'extraction-manifest.json')
            say(f'1/5 code: {versions.expected(version)["display_version"]}')
    finally:
        shutil.rmtree(staging, ignore_errors=True)
    return version


def romfs_matches(romfs, version, digests):
    """The merged image is the pinned one: its index's and its own SHA-256, the image read only when it is not the file
    the digest record (digests) names, as Tears of the Kingdom's packaging keeps the digests of its verified game files
    (it was read whole at every build)."""
    pinned = versions.expected(version)['romfs']
    image, index = romfs / 'romfs.bin', romfs / 'index.json'
    if not image.is_file() or not index.is_file() or image.stat().st_size != pinned['size']:
        return False
    report = json.loads(index.read_text())
    return (report.get('status') == 'pass' and report.get('romfs_sha256') == pinned['sha256']
            and digests.sha256(image) == pinned['sha256'])


def data(py, game, update, keys, work, version, logs):
    romfs = work / f'extracted/{version}/romfs'
    digests = Digests(work / VERIFIED)
    if romfs_matches(romfs, version, digests):
        digests.save()
        return
    need_game(game, 'RomFS', version)
    shutil.rmtree(romfs, ignore_errors=True)
    need = versions.expected(version)['romfs']['size'] + HEADROOM
    if shutil.disk_usage(existing(work)).free < need:
        raise BuildError(f'merging the {versions.expected(version)["display_version"]} RomFS needs about '
                         f'{need / 2**30:.0f} GB free in {existing(work)}')
    say('2/5 data: merging the RomFS with the update and verifying it')
    run([py, 'scripts/merge_romfs.py', game, update, '--keys', keys, '--work', work], logs / 'merge_romfs.log')
    if not romfs_matches(romfs, version, digests):
        raise BuildError(f'the merged RomFS does not match assets/{versions.FILES[version]}; see {logs / "merge_romfs.log"}')
    digests.save()


def rewrite_hashes(rewritten, module):
    files = [rewritten / f'{module}.{suffix}' for suffix in REWRITE_FILES]
    return {f.name: sha256(f) for f in files} if all(f.is_file() for f in files) else None


def rewrite(py, work, version, logs):
    pinned = versions.expected(version)['rewritten_sha256']
    rewritten = work / f'rewritten/{version}'
    rewritten.mkdir(parents=True, exist_ok=True)
    (work / 'state').mkdir(exist_ok=True)
    for module in MODULES:
        out = rewritten / f'{module}.patched.bin'
        stamp = work / f'state/rewrite-{version}-{module}.json'
        current = rewrite_hashes(rewritten, module)
        if current and current[out.name] == pinned[out.name] and stamp.is_file() and json.loads(stamp.read_text()) == current:
            continue
        say(f'3/5 rewrite: {module} for Apple silicon' + (' (a minute or two)' if module == 'main' else ''))
        run([py, 'third_party/d2r/patch_nso.py', work / f'extracted/{version}/exefs/{module}', rewritten, module],
            logs / f'rewrite-{module}.log', dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0'))
        current = rewrite_hashes(rewritten, module)
        if not current or current[out.name] != pinned[out.name]:
            raise BuildError(f'the rewrite of {module} does not match assets/{versions.FILES[version]}; '
                             f'see {logs / f"rewrite-{module}.log"}')
        stamp.write_text(json.dumps(current, indent=2) + '\n')


def elapsed(seconds):
    return f'{seconds / 60:.0f} min' if seconds >= 90 else f'{seconds:.0f} s'


def main(argv):
    parser = argparse.ArgumentParser(description=HELP, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--game', type=Path, help='the card image (XCI) or the base game (NSP)')
    parser.add_argument('--update', type=Path, help=f'the update (NSP): {versions.supported()}')
    parser.add_argument('-k', '--keys', type=Path, help='prod.keys from your own Switch')
    parser.add_argument('--work', type=Path, help='the work folder (default: OT0_build here)')
    parser.add_argument('--out', type=Path, help='folder for the app (default: next to the game file)')
    a = adapter.script_args(parser, argv, ('game', 'update', 'keys'))
    game, update, keys = (p and p.expanduser().absolute() for p in (a.game, a.update, a.keys))   # None with --from-work
    inputs = tuple(filter(None, (game, update, keys)))
    for path in inputs:
        if not path.is_file():
            raise BuildError(f'no such file: {path}')
    work = (a.work or OT0 / 'OT0_build').expanduser().absolute()
    out = a.out.expanduser().absolute() if a.out else game.parent
    logs = work / 'logs'
    check_setup(work, out, inputs)
    t0 = time.time()

    py = environment(work, logs)
    if a.from_work:
        version = adapter.version_folder(versions.VERSIONS, a.from_work, BuildError)
        if not exefs_matches(work / f'extracted/{version}/exefs', version):
            need_game(update, 'code', version)
    else:
        version = code(py, update, keys, work, logs)
    data(py, game, update, keys, work, version, logs)
    rewrite(py, work, version, logs)

    make = ['make', f'WORK={make_path(work, "ot0")}', f'VERSION={version}', f'PY={py}']
    say('4/5 runtime: building the runtime and the shader tools')
    run([*make, 'prepare'], logs / 'prepare.log')
    run([*make, '-j8', 'runtime', 'shader-tools'], logs / 'runtime.log')

    app = out / f'{APP_NAME}.app'
    say(f'5/5 app: assembling {app}')
    try:
        # what made the app, as build_app.record_update_source writes it (MNGSourceRepo, MNGWorkFolder, MNGBuildPython, MNGSourceCommit):
        # a rebuild without --work (MNG Launcher, build_app.default_work) reuses this work folder
        record = [f'MNG_REPO={OT0.parents[1]}', f'MNG_WORK={work.resolve()}', f'MNG_PYTHON={sys.executable}',
                  f'MNG_COMMIT={bundle.source_commit(OT0.parents[1]) or ""}']
        # without them the app keeps the icon the work folder has (Makefile AppIcon.icns)
        run([*make, 'app', f'APP={app}', f'GAME={update or ""}', f'KEYS={keys or ""}', 'SIGN=0', *record], logs / 'app.log')
        # The RomFS image as Tears of the Kingdom's app carries it (build_app.data_bundle; user 2026-12-09: "统一 以后 不要问我
        # 必须和 塞尔达 统一！！！"): a bundle of its own, Contents/Helpers/GameData-<version>.bundle, signed once in the work
        # folder and kept while the image is the same; make app's clone gives way to a link to it, and the app's seal
        # records only the bundle's signature, so a packaging no longer hashes the image (tools/port_app/game_data.py)
        pin = versions.expected(version)
        game_data.carry(app, work / f'extracted/{version}/romfs',
                        app / f'Contents/Resources/game/extracted/{version}/romfs/romfs.bin', pin['display_version'],
                        BUNDLE_ID, work, pin['romfs'])
        bundle.sign(app, BUNDLE_ID, deep=False)
    except (BuildError, ValueError, OSError, subprocess.CalledProcessError) as error:   # the bundle's and the signing's too
        shutil.rmtree(app, ignore_errors=True)
        detail = (getattr(error, 'stderr', None) or '').strip()
        raise BuildError(f'{error}{chr(10) + detail if detail else ""}\nthe unfinished app was removed') from None
    say(f'done in {elapsed(time.time() - t0)}: {app} ({versions.expected(version)["display_version"]})')


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except BuildError as error:
        print(f'ERROR: {error}', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        print('\nstopped; run the same command again to continue from the last finished step', file=sys.stderr)
        sys.exit(130)
