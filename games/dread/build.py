#!/usr/bin/env python3
"""Build the Metroid Dread Mac app in one command: the steps of README.md, each checked against
assets/expected-v2.1.0.json, with the work folder reused across runs.

    python3.14 build.py <base.xci|nsp> --update <update.nsp> -k <prod.keys> [--firmware DIR | --shared-fonts DIR]
                        [-o OUT] [--work DIR]

The game is 2.1.0: the code comes from the update NSP, the RomFS is the base's merged with the update's.

Run it from the top of the repository. --json-progress prints one JSON event per line for a front end, and --inspect only
identifies the game files. The app it writes runs the game from the work folder (Info.plist DreadWorkFolder): do not move
or delete that folder; --platform ios writes an iPhone / iPad app that carries the game. Nothing here reads another game's
folder.
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
if str(REPO) not in sys.path:   # the repository root, after this folder's own modules
    sys.path.append(str(REPO))
from tools import work_env  # noqa: E402  whether the work folder's Python can be used
from tools.failure_reason import failure_reason, last_lines  # noqa: E402  the last error of a failed step, on its ERROR line
from tools.port_app.make_path import make_path  # noqa: E402  every port's make WORK= (issue #2284)
GAME = json.loads((HERE / 'game.json').read_text())
EXPECTED = json.loads((HERE / 'assets/expected-v2.1.0.json').read_text())
VERSION = 'v210'


def select_version(version):
    global VERSION, EXPECTED
    if version not in ('v100', 'v210'):
        raise BuildError(f'unsupported Dread version: {version}', code='unsupported_version')
    VERSION = version
    display = '1.0.0' if version == 'v100' else '2.1.0'
    EXPECTED = json.loads((HERE/f'assets/expected-v{display}.json').read_text())
    os.environ['DREAD_VERSION'] = version

APP_NAME = GAME['name']
SPACE_GB = 11   # the merged RomFS image (5.3 GB), the shader cache and the rest of the work folder; the app itself is small
TOOL_PATHS = []   # git and make: the Xcode command line tools' (/usr/bin); no Homebrew prefix is searched
BUILD_INFO = 'Contents/Resources/build-info.json'
BUILD_INFO_SCHEMA = 1

EVENTS = False
EVENT_SCHEMA = 2   # build_app.py EVENT_SCHEMA: the same events
STAGE = re.compile(r'(\d+)/(\d+) (\w+): ')
stage = {'stage': 'prepare', 'step': 0, 'of': 4}


class BuildError(Exception):
    """As build_app.BuildError: a message for the player, a code for the Builder (ui/README.md), the failed tool's log."""
    def __init__(self, message, code='build', log=None):
        super().__init__(message)
        self.code, self.log = code, log


def pinned_deps(*names):
    """OPUS_PREFIX, VPX_PREFIX, … in this process's environment, which the Makefile reads: the repository's tools/deps
    makes them once per Mac from pinned sources, so no Homebrew is needed (2026-11-12)."""
    sys.path.insert(0, str(REPO))
    from tools.deps import DepsError, env
    try:
        os.environ.update(env(*names))
    except DepsError as e:
        raise BuildError(str(e), code='toolchain') from None


def event(kind, /, **fields):
    print(json.dumps({'type': kind, 'time': round(time.time(), 3), **fields}), flush=True)


def say(msg):
    if not EVENTS:
        print(f'[{time.strftime("%H:%M:%S")}] {msg}', flush=True)
        return
    if msg.lstrip().startswith('... still running'):
        return event('heartbeat', **stage, message=msg.strip())
    if m := STAGE.match(msg):
        stage.update(stage=m[3], step=int(m[1]), of=int(m[2]))
        msg = msg[m.end():]
    event('progress', **stage, message=msg.strip())


def notice(code, msg):
    if not EVENTS:
        return say(msg)
    if m := STAGE.match(msg):
        msg = msg[m.end():]
    event('notice', **stage, code=code, message=msg.strip())


def run(cmd, log, cwd=HERE, env=None):
    """A step's tool with its whole output in log, a line a minute while it runs; on failure the end of the log."""
    cmd = [str(c) for c in cmd]
    log.parent.mkdir(parents=True, exist_ok=True)
    done = threading.Event()

    def beat():
        t0 = time.time()
        while not done.wait(60):
            say(f'   ... still running ({(time.time() - t0) / 60:.0f} min)')
    threading.Thread(target=beat, daemon=True).start()
    try:
        with open(log, 'w') as f:
            p = subprocess.run(cmd, cwd=cwd, env=env, stdout=f, stderr=subprocess.STDOUT)
    finally:
        done.set()
    if p.returncode:
        tail = last_lines(log, 25)
        tool = Path(cmd[1] if Path(cmd[0]).name.startswith('python') else cmd[0]).name
        raise BuildError(f'{tool} failed (exit {p.returncode}){failure_reason(tail)}; full output: {log}\n' + '\n'.join(tail), log=log)


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
    return h.hexdigest()


def matches(path, digest):
    return path.is_file() and sha256(path) == digest


# ---- the game files, read without keys ----
def pfs0_entries(path):
    """(name, offset, size) of each file in a PFS0 package (NSP); [] for anything else."""
    try:
        with path.open('rb') as f:
            head = f.read(16)
            if len(head) < 16 or head[:4] != b'PFS0':
                return []
            count, strings_size = struct.unpack_from('<II', head, 4)
            table, strings = f.read(count * 24), f.read(strings_size)
            if len(table) < count * 24 or len(strings) < strings_size:
                return []
            start = 16 + count * 24 + strings_size
            entries = []
            for i in range(count):
                offset, size, name_at, _ = struct.unpack_from('<QQII', table, i * 24)
                end = strings.find(b'\0', name_at)
                entries.append((strings[name_at:end if end >= 0 else None].decode(errors='replace'), start + offset, size))
            return entries
    except (OSError, struct.error):
        return []


# Ticket body offsets by signature type (build_app.py TICKET_BODIES); only the rights ID is read, never the title key.
TICKET_BODIES = {0x10000: 0x240, 0x10001: 0x140, 0x10002: 0x80, 0x10003: 0x240, 0x10004: 0x140, 0x10005: 0x80}


def ticket_titles(path):
    """The title IDs in the rights IDs of the package's .tik files."""
    ids = []
    with path.open('rb') as f:
        for name, offset, size in pfs0_entries(path):
            if not name.lower().endswith('.tik') or size < 4:
                continue
            f.seek(offset)
            body = TICKET_BODIES.get(struct.unpack('<I', f.read(4))[0])
            if body is None or size < body + 0x168:
                continue
            f.seek(offset + body + 0x160)
            ids.append(f.read(8).hex().upper())
    return ids


def kind_of(path):
    """'nsp' (a PFS0 package) or 'xci' (a card image, HEAD at 0x100); anything else is refused."""
    with path.open('rb') as f:
        if f.read(4) == b'PFS0':
            return 'nsp'
        f.seek(0x100)
        if f.read(4) == b'HEAD':
            return 'xci'
    raise BuildError(f'{path.name}: expected an XCI or NSP holding {APP_NAME} {EXPECTED["display_version"]}', code='input')


def check_package(path, update=False):
    """An NSP's tickets name its title (read without keys): another game, or the wrong part of Metroid Dread (the update
    given as the base, the base as the update, DLC), is refused here. A card image carries no tickets; build_app.py
    identified it before handing it over, and the extraction refuses any other Program NCA. The exact version is checked
    by the hashes of the extracted code and data."""
    kind = kind_of(path)
    if update and kind != 'nsp':
        raise BuildError(f'{path.name}: expected the {APP_NAME} {EXPECTED["display_version"]} update as an NSP', code='input')
    titles = ticket_titles(path) if kind == 'nsp' else []
    want = EXPECTED['update_title_id'] if update else EXPECTED['title_id']
    if update and titles and want not in titles:
        raise BuildError(f'{path.name} is not the {APP_NAME} update ({want}); its tickets name {", ".join(titles)}',
                         code='wrong_game')
    if not update and titles and EXPECTED['title_id'] not in titles:
        def application(t):   # build_app.title_kind: base ends in 000, update in 800, DLC belongs 0x1000 below its block
            v = int(t, 16)
            return f'{v & ~0xFFF:016X}' if v & 0xFFF in (0, 0x800) else f'{(v & ~0xFFF) - 0x1000:016X}'
        if EXPECTED['title_id'] in {application(t) for t in titles}:
            raise BuildError(f'{path.name} is {APP_NAME} add-on content or an update, not the base game: give the base '
                             f'game as the first file and the {EXPECTED["display_version"]} update with --update',
                             code='wrong_game')
        raise BuildError(f'{path.name} is not {APP_NAME} ({EXPECTED["title_id"]}); its tickets name {", ".join(titles)}',
                         code='wrong_game')
    return kind


# ---- the Mac ----
def links(sdk=None):
    with tempfile.TemporaryDirectory() as tmp:
        r = subprocess.run(['xcrun', 'clang++', '-std=c++11', '-arch', 'arm64', '-x', 'c++', '-', '-o', Path(tmp) / 'probe'],
                           input='#include <string>\nint main() { return std::string("x").size() - 1; }\n',
                           capture_output=True, text=True, env=dict(os.environ, SDKROOT=str(sdk)) if sdk else None)
        return r.returncode == 0, r.stderr


def choose_sdk():
    """As build_app.choose_sdk: when the default SDK does not link (an SDK newer than the linker), the newest macOS 26+
    SDK that does."""
    ok, why = links()
    if ok:
        return
    developer = Path(subprocess.run(['xcode-select', '-p'], capture_output=True, text=True).stdout.strip())
    found = {}
    for folder in (developer / 'SDKs', developer / 'Platforms/MacOSX.platform/Developer/SDKs'):
        for sdk in folder.glob('MacOSX*.sdk'):
            try:
                key = tuple(int(x) for x in sdk.name[len('MacOSX'):-len('.sdk')].split('.'))
            except ValueError:
                continue
            if key[0] >= 26:
                found.setdefault(sdk.resolve(), key)
    for sdk in sorted(found, key=found.get, reverse=True):
        if links(sdk)[0]:
            os.environ['SDKROOT'] = str(sdk)
            notice('sdk_fallback', f'the default macOS SDK does not link C++ programs, so the build uses {sdk}')
            return
    raise BuildError(f'clang++ links no C++ program with any macOS SDK here: {why.strip()[:300]}', code='toolchain')


def prerequisites():
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        raise BuildError('needs a Mac with Apple silicon', code='toolchain')
    if int(platform.mac_ver()[0].split('.')[0] or 0) < 26:
        raise BuildError(f'needs macOS 26 or later (Metal 4); this is macOS {platform.mac_ver()[0]}', code='toolchain')
    if subprocess.run(['xcrun', '--find', 'clang'], capture_output=True).returncode:
        raise BuildError('the Xcode command line tools are missing: xcode-select --install', code='toolchain')
    choose_sdk()
    pinned_deps('opus', 'libvpx')
    for tool in ('git', 'make'):
        if not shutil.which(tool, path=os.pathsep.join(TOOL_PATHS + ['/usr/bin'])):
            raise BuildError(f'{tool} not found: xcode-select --install', code='toolchain')


def metal_compiler():
    """Xcode's Metal compiler for `make shader-libs`, said before the build when there is none; Xcode's own when the
    selected developer folder (the command line tools) has none."""
    sys.path.insert(0, str(REPO))
    from tools.port_app.adapter import metal_env
    try:
        os.environ.update(metal_env())
    except ValueError as error:
        raise BuildError(str(error), code='toolchain') from None


def checkout_commit():
    release = REPO / 'release.json'   # a Builder release's sources: no git (build_app.checkout_commit)
    if release.is_file():
        try:
            commit = json.loads(release.read_text())['commit']
        except (OSError, ValueError, KeyError, TypeError):
            return None, None
        return (commit, False) if isinstance(commit, str) and re.fullmatch(r'[0-9a-f]{40}', commit) else (None, None)
    try:
        commit = subprocess.run(['git', '-C', REPO, 'rev-parse', 'HEAD'], capture_output=True, text=True, check=True).stdout.strip()
        dirty = bool(subprocess.run(['git', '-C', REPO, 'status', '--porcelain', '--untracked-files=no'],
                                    capture_output=True, text=True, check=True).stdout.strip())
        return commit, dirty
    except (OSError, subprocess.CalledProcessError):
        return None, None


def build_info(inputs, work):
    """build_app.build_info's record (schema 1): what the app was built from, for the Builder's library. Never the keys."""
    commit, dirty = checkout_commit()
    return dict(schema=BUILD_INFO_SCHEMA, game=GAME['id'], app_name=APP_NAME, version=VERSION,
                display_version=EXPECTED['display_version'], platform='macos',
                built=time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), commit=commit, dirty=dirty, work=str(work),
                inputs={k: str(v) for k, v in inputs.items() if v})


# ---- the steps ----
def prepare_venv(work, logs):
    """<work>/venv with requirements.txt: the Python packages the scripts import."""
    venv = work / 'venv'
    if not work_env.usable(venv):
        say(f'creating the Python environment in {venv}')
        run([sys.executable, '-m', 'venv', '--clear', venv], logs / 'venv.log')
    run([venv / 'bin/python', '-m', 'pip', 'install', '-q', '-r', HERE / 'requirements.txt'], logs / 'pip.log')
    return venv / 'bin/python'


def manifest_source(work):
    """The game file the extraction manifest names (the RomFS step reads that file), or None."""
    try:
        return Path(json.loads((work / f'extracted/{VERSION}/extraction-manifest.json').read_text())['source'])
    except (OSError, ValueError, KeyError, TypeError):
        return None


def step_code(py, work, update, keys, logs):
    """The code of 2.1.0 is the update's ExeFS (every module: main changed, sdk and subsdk0 are 1.0.0's)."""
    exefs = work / f'extracted/{VERSION}/exefs'
    if all(matches(exefs / n, h) for n, h in EXPECTED['exefs_sha256'].items()) and manifest_source(work) == update:
        say(f'1/4 code: {EXPECTED["display_version"]} code is already extracted and verified')
    else:
        say(f'1/4 code: extracting and verifying {EXPECTED["display_version"]} code')
        shutil.rmtree(exefs, ignore_errors=True)
        try:
            tool = 'scripts/extract_exefs.py' if VERSION == 'v100' else 'scripts/extract_code.py'
            run([py, tool, update, '--keys', keys, *([] if VERSION == 'v100' else ['--title', EXPECTED['title_id']]), '--output', exefs],
                logs / 'extract-exefs.log')
        except BuildError as e:   # keys that do not open the NCAs, another game, an update or a damaged dump
            e.code = 'keys_or_dump'
            raise
        bad = [n for n, h in EXPECTED['exefs_sha256'].items() if not matches(exefs / n, h)]
        if bad:
            raise BuildError(f'the extracted code differs from the reference {EXPECTED["display_version"]}: {", ".join(bad)}', code='hash_mismatch')
    rewritten = work / f'rewritten/{VERSION}'
    env = dict(os.environ, DM_RULESET='native', DM_PRIVATE_GATES='0')
    for module in ('sdk', 'subsdk0', 'main'):
        target = rewritten / f'{module}.patched.bin'
        want = EXPECTED['rewritten_sha256'][target.name]
        if matches(target, want):
            continue
        say(f'1/4 code: rewriting {module} for Apple silicon')
        rewritten.mkdir(parents=True, exist_ok=True)
        run([py, 'third_party/d2r/patch_nso.py', exefs / module, rewritten, module], logs / f'rewrite-{module}.log', env=env)
        if not matches(target, want):
            raise BuildError(f'the rewritten {module} differs from the reference rewrite (assets/expected-v2.1.0.json)', code='hash_mismatch')
    elf = work / f'extracted/{VERSION}/elf'
    if not (elf / 'modules.json').is_file():
        run([py, 'scripts/prepare_modules.py', exefs, '--output', elf], logs / 'prepare-modules.log')
    say('1/4 code: verified (ExeFS and rewrite match assets/expected-v2.1.0.json)')


def romfs_done(romfs):
    try:
        index = json.loads((romfs / 'index.json').read_text())
        size = (romfs/'romfs.bin').stat().st_size
    except (OSError, ValueError):
        return False
    if not (index.get('status') == 'pass' and index.get('romfs_sha256') == EXPECTED['romfs']['sha256']
            and size == EXPECTED['romfs']['size']):
        return False
    sys.path.insert(0, str(HERE/'scripts'))
    from dread_bundle import Digests
    digests = Digests(romfs.parents[2]/'build/verified-digests.json')
    valid = digests.sha256(romfs/'romfs.bin') == EXPECTED['romfs']['sha256']
    digests.save()
    return valid


def step_data(py, work, game, update, keys, fonts, logs):
    romfs = work / f'extracted/{VERSION}/romfs'
    if romfs_done(romfs):
        say('2/4 data: the RomFS is already verified')
    else:
        say('2/4 data: merging the base and update RomFS and verifying all six IVFC levels (5.3 GB; a few minutes)')
        shutil.rmtree(romfs, ignore_errors=True)
        command = [py, 'scripts/merge_romfs.py', game, update, '--keys', keys, '--title', EXPECTED['title_id'], '--output', romfs] if update else [
            py, 'scripts/extract_romfs.py', '--keys', keys, '--manifest', work/f'extracted/{VERSION}/extraction-manifest.json', '--output', romfs]
        run(command, logs/'romfs.log')
        if not romfs_done(romfs):
            raise BuildError('the RomFS differs from the reference 2.1.0 (assets/expected-v2.1.0.json)', code='hash_mismatch')
    folder = work / 'extracted/firmware/shared-fonts'
    firmware, shared = fonts
    if firmware:
        say(f'2/4 data: extracting the system shared fonts from {firmware}')
        shutil.rmtree(folder, ignore_errors=True)
        try:
            run([py, 'scripts/extract_shared_fonts.py', '--keys', keys, '--firmware', firmware, '--output', folder],
                logs / 'shared-fonts.log')
        except BuildError as e:
            e.code = 'fonts'
            raise
    elif shared:
        if not fonts_valid(shared):
            raise BuildError(f'{shared}: expected the extracted shared fonts with their manifest.json '
                             '(scripts/extract_shared_fonts.py writes both)', code='fonts')
        if shared.resolve() != folder.resolve():
            shutil.rmtree(folder, ignore_errors=True)
            shutil.copytree(shared, folder)
    if fonts_valid(folder):
        say('2/4 data: shared fonts ready')
    else:
        say('2/4 data: no system shared fonts (optional: the game uses its own fonts)')


def fonts_valid(folder):
    try:
        return json.loads((folder / 'manifest.json').read_text()).get('status') == 'pass'
    except (OSError, ValueError):
        return False


def step_shaders(py, work, logs):
    """The translator, then every shader of the game prepared from the player's RomFS (build/shader-seed: the 1,010
    shaders for their default bind state and the states assets/shader_list.tsv names; reused while nothing changed) and
    compiled into Metal libraries (build/shader-libs, all or nothing). The runtime imports the seed at the first start
    and loads the libraries instead of compiling, so no shader is translated or compiled while playing."""
    say('3/4 shaders: the shader translator (checked against its SHA-256) and SPIRV-Cross')
    mk = make_path(work, 'dread')
    run(['make', 'shader-tools', f'WORK={mk}', f'PY={py}'], logs / 'shader-tools.log')
    say('3/4 shaders: preparing every shader of the game (a few seconds)')
    run(['make', 'shader-seed', f'WORK={mk}', f'PY={py}'], logs / 'shader-seed.log')
    say('3/4 shaders: compiling them into Metal libraries (about a minute the first time)')
    run(['make', 'shader-libs', f'WORK={mk}', f'PY={py}'], logs / 'shader-libs.log')


def step_app(py, work, game, keys, out, logs, inputs):
    sys.path.insert(0, str(HERE/'scripts'))
    from build_app import BuildError as AppError   # the new app's check (dread_bundle.publish, build_app.check_installed)
    from package_dread import package
    from types import SimpleNamespace
    try:
        package(SimpleNamespace(run=run, build_info=build_info, EXPECTED=EXPECTED, VERSION=VERSION, BUILD_INFO=BUILD_INFO),
                py, work, out, logs, inputs)
    except (ValueError, AppError) as error:
        raise BuildError(str(error)) from error   # the ERROR line; anything but this BuildError was a traceback


def update(app, work):
    """Express update: recompile runtime, retain checked translation and archive entries."""
    import plistlib
    sys.path.insert(0, str(HERE/'scripts'))
    from package_dread import blocker
    app, work = Path(app).resolve(), Path(work).resolve()
    if work == REPO or REPO in work.parents or work in REPO.parents or work == app or app in work.parents:
        raise BuildError('work must stay outside the checkout and App', code='input')
    info = plistlib.loads((app/'Contents/Info.plist').read_bytes())
    select_version(info.get('MNGDreadVersion', 'v210'))
    problem = blocker(app, work)
    if problem: raise BuildError(problem, code='full_build')
    if not romfs_done(work/f'extracted/{VERSION}/romfs'):
        raise BuildError('game data is missing or differs from the pinned RomFS', code='full_build')
    prerequisites()
    logs = work/'logs'
    py = prepare_venv(work, logs)
    # prepare_runtime validates original and rewritten module hashes before compiling.
    report = json.loads((app/BUILD_INFO).read_text())
    step_app(py, work, None, None, app, logs, report.get('inputs', {}))


IOS_SPACE_GB = 10   # the app (a clone of the 4.4 GB RomFS while on the same volume), the .ipa, Xcode's build and Opus / libvpx


def ios_prerequisites():
    """What ios/tools/build_ipa.py and build_deps.py need, checked before the long steps instead of at the last one."""
    sys.path.insert(0, str(HERE / 'ios/tools'))
    from xcode_dir import developer_dir
    try:
        developer_dir()
    except RuntimeError as e:
        raise BuildError(f'the iPhone / iPad app needs the full Xcode: {e}', code='toolchain')
    # xcodegen, cmake and ninja from the repository's tools/deps (pinned, made once per Mac), first on PATH for
    # build_ipa.py and build_deps.py, which run them by name
    sys.path.insert(0, str(REPO))
    from tools.deps import DepsError, path
    try:
        os.environ['PATH'] = os.pathsep.join(path('xcodegen', 'cmake', 'ninja') + [os.environ.get('PATH', '')])
    except DepsError as e:
        raise BuildError(str(e), code='toolchain') from None


def step_ios(py, work, out, logs):
    """The Mac runtime first (export-ios runs it to write the code the app embeds), the shader seed, then the unsigned app.
    The device cannot translate shaders: the seed holds every shader of the game for its default bind state and the states
    assets/shader_list.tsv names (scripts/prepare_shader_seed.py, a few seconds; reused while nothing changed), and the
    app also takes what the Mac translated while playing (build/shader-cache)."""
    say('4/4 iPhone / iPad app: generating the runtime tables, compiling the Mac runtime, the shader seed, then the app (Xcode)')
    run(['make', 'prepare', 'mods', 'runtime', f'WORK={make_path(work, "dread")}', f'PY={py}'], logs / 'runtime.log')
    run([py, HERE / 'scripts/prepare_shader_seed.py', '--romfs', work / f'extracted/{VERSION}/romfs',
         '--output', work / 'build/shader-seed', '--translator', work / 'build/shader-service/totk_xlate',
         '--spirv-cross', work / 'build/spirv-cross/spirv-cross', '--version', VERSION], logs / 'shader-seed.log')
    run([sys.executable, HERE / 'ios/tools/build_ipa.py', '--work', work, '--out', out], logs / 'ios.log')
    say(f'4/4 iPhone / iPad app: {out}')


def parse_args(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game', type=Path, help=f'your {APP_NAME} card image (XCI) or NSP of the base game ({EXPECTED["title_id"]})')
    ap.add_argument('--update', type=Path, help=f'your {APP_NAME} {EXPECTED["display_version"]} update NSP '
                    '(optional; the base alone builds 1.0.0)')
    ap.add_argument('-k', '--keys', type=Path, required=True, help='your prod.keys')
    ap.add_argument('-o', '--out', type=Path, help='the app to write (default: next to the game file)')
    ap.add_argument('--work', type=Path, help='work folder (default: Dread_build next to the game file); the app runs the game from it')
    ap.add_argument('--platform', choices=('macos', 'ios', 'visionos'), default='macos',
                    help='macos (default), or ios: an unsigned iPhone / iPad app (.ipa, or .app) with the game\'s shaders '
                         'translated ahead; install it with games/dread/ios/tools/install_device.py')
    fonts = ap.add_mutually_exclusive_group()
    fonts.add_argument('--firmware', type=Path, help='optional: an unpacked firmware NCA directory for the system shared fonts')
    fonts.add_argument('--shared-fonts', type=Path, help='optional: shared fonts extracted before, with their manifest.json')
    # build_app.py's options for other games: refused with a reason, so a hand-off never ignores one
    ap.add_argument('--dlc', type=Path, action='append', help=argparse.SUPPRESS)
    ap.add_argument('--mod', type=Path, help=argparse.SUPPRESS)
    ap.add_argument('--install-mod-romfs', action='store_true', help=argparse.SUPPRESS)
    ap.add_argument('--no-shader-reminder', action='store_true', help=argparse.SUPPRESS)
    ap.add_argument('--json-progress', action='store_true', help='one JSON event per line on stdout')
    ap.add_argument('--inspect', action='store_true', help='identify the game files and what the build needs, then stop')
    return ap.parse_args(argv)


def cancelled(signum, frame):
    raise KeyboardInterrupt


def main(argv):
    global EVENTS
    args = parse_args(argv)
    if args.json_progress:
        EVENTS = True
        signal.signal(signal.SIGTERM, cancelled)
        if not os.environ.pop('MACNATIVEGAMES_HELLO_SENT', None):   # build_app.py wrote it before handing a card image over
            event('hello', schema=EVENT_SCHEMA)
    select_version('v210' if args.update else 'v100')
    game, keys = args.game.expanduser().resolve(), args.keys.expanduser().resolve()
    update = args.update.expanduser().resolve() if args.update else None
    for path in (game, update, keys):
        if path and not path.is_file():
            raise BuildError(f'no such file: {path}', code='input')
    if args.platform == 'visionos':
        raise BuildError(f'{APP_NAME} has no Vision Pro build: build the Mac app, or the iPhone / iPad app with --platform ios', code='platform')
    ios = args.platform == 'ios'
    if args.dlc:
        raise BuildError(f'{APP_NAME} has no DLC support: leave out --dlc', code='input')
    if args.mod or args.install_mod_romfs:
        raise BuildError(f'{APP_NAME} takes its mods from games/dread/mods (README.md), not --mod', code='input')
    firmware = args.firmware.expanduser().resolve() if args.firmware else None
    shared = args.shared_fonts.expanduser().resolve() if args.shared_fonts else None
    for folder in (firmware, shared):
        if folder and not folder.is_dir():
            raise BuildError(f'no such folder: {folder}', code='input')
    out = args.out.expanduser().resolve() if args.out else game.parent / f'{APP_NAME}.{"ipa" if ios else "app"}'
    if out.suffix.lower() not in (('.ipa', '.app') if ios else ('.app',)):
        raise BuildError(f'the output must end in {".ipa or .app" if ios else ".app"}: {out}', code='input')
    sys.path.insert(0, str(REPO))
    import build_app as shared_build
    work, why = (args.work.expanduser().resolve(), 'given with --work') if args.work else shared_build.default_work(out, 'dread')
    if work == REPO or REPO in work.parents or work in REPO.parents or work == out or out in work.parents:
        raise BuildError('work/output must stay outside the checkout and each other', code='input')
    say(f'work folder {work} ({why})')
    kind = check_package(game)
    if update: check_package(update, update=True)
    if args.inspect:
        if EVENTS:
            event('inspect', game=GAME['id'], app_name=APP_NAME, version=VERSION, display_version=EXPECTED['display_version'],
                  kind=kind, needs_fonts=False, needs_update=False, platforms=['macos', 'ios'], dlc=False, mod=False,
                  space_gb={'macos': SPACE_GB, 'ios': SPACE_GB + IOS_SPACE_GB}, work=str(work), default_out=str(out))
        else:
            say(f'{APP_NAME} {EXPECTED["display_version"]} ({kind}); work folder {work}; output {out}')
        return
    prerequisites()
    metal_compiler()
    if ios:
        ios_prerequisites()
    t0 = time.time()
    logs = work / 'logs'
    work.mkdir(parents=True, exist_ok=True)
    if not (work / f'extracted/{VERSION}/romfs/romfs.bin').exists():
        free = shutil.disk_usage(work).free / 2**30
        if free < SPACE_GB:
            raise BuildError(f'needs about {SPACE_GB} GB free for the work folder ({free:.0f} GB free)', code='disk_space')
    say(f'work folder {work}')
    py = prepare_venv(work, logs)
    step_code(py, work, update or game, keys, logs)
    step_data(py, work, game, update, keys, (firmware, shared), logs)
    step_shaders(py, work, logs)
    if ios:
        step_ios(py, work, out, logs)
        say(f'done in {(time.time() - t0) / 60:.0f} min: {out}. Sign and install it with games/dread/ios/tools/install_device.py; '
            'it carries the game, so the work folder is not needed to play.')
    else:
        step_app(py, work, game, keys, out, logs, dict(game=game, update=update, firmware=firmware, shared_fonts=shared))
        say(f'done in {(time.time() - t0) / 60:.0f} min: {out}. It runs the game from {work}: keep that folder where it is.')
    if EVENTS:
        event('done', out=str(out), game=GAME['id'], version=VERSION, platform=args.platform)


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except BuildError as e:
        if EVENTS:
            event('error', code=e.code, message=str(e), log=str(e.log) if e.log else None)
        print(f'\nERROR: {e}', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        if EVENTS:
            event('cancelled')
        sys.exit(130)
