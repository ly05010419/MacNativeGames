"""Install OoT Character Select with one click (user 2026-12-07: "能不能像金手指一样 点击 自动下载 安装 生效 或者 重启生效",
then "做 Launcher 带上那几个包"): MNG Launcher runs this as a job (build_job.py, request {install: 'character-select'}).

    python3 tools/builder_jobs/character_select.py "<Ocarina of Time.app>" [--work <its work folder>]

1/4 download   the mod's release zip from its GitHub releases page (snaildev99/OoT-Character-Select, MIT), checked
               against the SHA-256 its README and the release give (PIN); nothing of it is in this repository or the app
2/4 models     the mod carries no game file: its own tool (build-from-your-game/player.py) makes the characters'
               models, colours and menu from the player's game. Its sources are taken out of the work folder's RomFS
               image (romfs.bin, each checked against index.json's SHA-256) into a scratch folder, and the tool runs
               on the Launcher's carried Python environment (tools/deps python oot-characters: numpy, pyzstd,
               astc_encoder_py, texture2ddecoder; the Launcher's offline store holds their wheels)
3/4 mods       added to the Mods page's library (a copy of it there before replaced), switched on with its code, applied
4/4 code       update_runtime.py --code-mod: main made again with the mod's code merged (games/oot/build.py
               code_steps), then the express update; the game takes it at its next start

From the game (its 模型选择 page; user 2026-12-07: "我说 在游戏里 一键安装", then "边玩边装，只重启 2–3 分钟"), in two phases
that write their progress to --status (a JSON file the page reads every half second):

    --phase prepare   1-5 while the game plays on: download, models, the mod into the library switched on with its code,
                      then all the restart's work that does not need the game closed (user 2026-12-07 "做 123"): main
                      rewritten and checked in the work folder (update_runtime.py --code-only --stage) and the mods
                      made ready beside their folder (the Mods page's Apply with stage); nothing the running game
                      reads changes
    --phase finish    after the game (--after-pid) has closed: only the App's code files replaced (update_runtime.py
                      --code-only: games/oot/build.py update_code, which finds main rewritten and checked) and the
                      ready mods swapped in; the page's shell opens the game again. Measured 2026-12-07: 14 s from the
                      press to the reopen (2 min 24 s before the staging), the prepare about 4 minutes

The download is the one step that needs the network: GitHub cannot be reached from much of China, and the step says so.
Every line is for build_job.py: '[HH:MM:SS] i/4 name: text' stages, 'ERROR: …' on failure, and each step's log in
<work>/logs with an 'N/M' counter (the window's step counter)."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import plistlib
import re
import shutil
import subprocess
import sys
import threading
import time
import zipfile

REPO = Path(__file__).resolve().parents[2]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

# The release this Launcher installs: its zip's SHA-256 is the one the mod's README and GitHub's release list give
PIN = {
    'version': '0.2.2',
    'url': 'https://github.com/snaildev99/OoT-Character-Select/releases/download/v0.2.2/OoT-Character-Select-v0.2.2.zip',
    'sha256': '75cd9a4c71645d1abcf7151fc074df1922af3f9db0b31a3c383eaf7d2497620b',
    'size': 144562971,
    'top': 'OoT-Character-Select-v0.2.2',
}
MOD_NAME = 'OoT Character Select'          # its mod folder's name, and the name on the Mods page
TOOL = 'build-from-your-game'
DICTIONARY = 'Pack/ZsDic.pack.zs'          # the tool reads the game's zstd dictionaries first
ENVIRONMENT = 'oot-characters'             # tools/deps/pins.py PYTHON_ENVIRONMENTS
FOLDER = 'mods/character-select'           # in the work folder: the download's unpacked copy and the RomFS sources


class Failed(Exception):
    pass


def say(text, stage=None):
    prefix = f'{stage[0]}/{stage[2] if len(stage) > 2 else 4} {stage[1]}: ' if stage else ''   # (n, name[, steps])
    print(f'[{time.strftime("%H:%M:%S")}] {prefix}{text}', flush=True)


class Status:
    """The progress the game's page shows: {"phase", "step", "detail", "error"} written whole (a rename) at path."""
    def __init__(self, path):
        self.path = Path(path) if path else None
        self.now = {}

    def __call__(self, **fields):
        if not self.path:
            return
        self.now = {**self.now, **fields, 'time': round(time.time())}
        part = self.path.with_name('.' + self.path.name + '.part')
        part.write_text(json.dumps(self.now, ensure_ascii=False))
        part.replace(self.path)


def quiet(**fields):
    pass


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


# ---- 1/4 download
def download(target, log, curl='/usr/bin/curl', progress=quiet, pin=None):
    """The pinned zip at target (kept from an earlier run when it is the pinned one), its size counted into log. pin: another
    release, else this one's."""
    PIN = pin or globals()['PIN']
    if target.is_file() and target.stat().st_size == PIN['size'] and sha256(target) == PIN['sha256']:
        log.write_text(f'kept {target.name}: {PIN["size"] // 1048576}/{PIN["size"] // 1048576} MB, SHA-256 checked\n')
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    part = target.with_name(target.name + '.part')
    part.unlink(missing_ok=True)
    unit, size = ('MB', 1048576) if PIN['size'] >= 1048576 else ('KB', 1024)   # Fast Travel's 0.3 MB showed as 0/0 MB
    total = PIN['size'] // size
    with log.open('w') as out:
        proc = subprocess.Popen([curl, '-fL', '--retry', '2', '--connect-timeout', '20', '-o', str(part), PIN['url']],
                                stdout=out, stderr=subprocess.STDOUT)
        while proc.poll() is None:
            done = part.stat().st_size // size if part.exists() else 0
            out.write(f'downloaded {min(done, total)}/{total} {unit}\n')
            out.flush()
            progress(detail=f'{min(done, total)}/{total} {unit}')
            time.sleep(1)
    if proc.returncode or not part.is_file():
        part.unlink(missing_ok=True)
        raise Failed(f'the download from GitHub failed (curl exit {proc.returncode}; GitHub often cannot be reached from '
                     f'China): {PIN["url"]}')
    if part.stat().st_size != PIN['size'] or sha256(part) != PIN['sha256']:
        part.unlink()
        raise Failed('the downloaded file is not the release this Launcher knows (its SHA-256 differs): not installed')
    part.replace(target)
    return target


def unpack(archive, folder):
    """The tool and the mod folder of the zip into folder (anything else, the Windows .exe included, is left out)."""
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    wanted = (f'{PIN["top"]}/{TOOL}/', f'{PIN["top"]}/mods/{MOD_NAME}/')
    with zipfile.ZipFile(archive) as z:
        for info in z.infolist():
            name = PurePosixPath(info.filename)
            if name.is_absolute() or '..' in name.parts or not info.filename.startswith(PIN['top'] + '/'):
                raise Failed(f'the zip holds a path outside its folder: {info.filename}')
            if info.is_dir() or not info.filename.startswith(wanted) or info.filename.endswith('.exe'):
                continue
            target = folder.joinpath(*name.parts[1:])
            target.parent.mkdir(parents=True, exist_ok=True)
            with z.open(info) as source, open(target, 'wb') as out:
                shutil.copyfileobj(source, out, 1 << 20)
    for needed in (folder / TOOL / 'player.py', folder / TOOL / 'recipes.json', folder / 'mods' / MOD_NAME / 'exefs'):
        if not needed.exists():
            raise Failed(f'the release has no {needed.relative_to(folder)}')
    return folder / TOOL, folder / 'mods' / MOD_NAME


# ---- 2/4 models
def sources_wanted(recipes):
    """The RomFS files the tool reads: its dictionary and every recipe's sources."""
    wanted = {DICTIONARY}
    for entry in recipes['files']:
        for source in entry.get('sources', []):
            wanted.add(source[0])
        if 'source' in entry:
            wanted.add(entry['source'][0])
    return sorted(wanted)


def take_sources(romfs, wanted, target, log):
    """Each wanted file out of the work folder's romfs.bin into target, checked against index.json's SHA-256."""
    gone = next((romfs / name for name in ('index.json', 'romfs.bin') if not (romfs / name).is_file()), None)
    if gone:
        raise Failed(f"the game data this needs is not in the app's work folder any more ({gone}): it was moved or deleted. "
                     'Build Ocarina of Time once more from your game files, then install the mod')
    index = json.loads((romfs / 'index.json').read_text())
    files = {f['path']: f for f in index['files']}
    missing = [p for p in wanted if p not in files]
    if missing:
        raise Failed(f'the game has no {missing[0]} (and {len(missing) - 1} more): is this Ocarina of Time 1.1.1?')
    shutil.rmtree(target, ignore_errors=True)
    with open(romfs / 'romfs.bin', 'rb') as image, log.open('w') as out:
        for i, path in enumerate(wanted, 1):
            entry = files[path]
            image.seek(entry['offset'])
            data = image.read(entry['size'])
            if hashlib.sha256(data).hexdigest() != entry['sha256']:
                raise Failed(f'{path} in the work folder\'s RomFS is not the checked one: run a full build')
            dest = target.joinpath(*PurePosixPath(path).parts)
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
            if i % 25 == 0 or i == len(wanted):
                out.write(f'taken {i}/{len(wanted)} files\n')
                out.flush()


def make_models(python, tool, romfs, mod, log, progress=quiet):
    """The mod's own tool, its 'N of M' lines written as 'N/M' for the window's counter."""
    counter = re.compile(r'^\s*(\d+) of (\d+) \(')
    with log.open('w') as out:
        proc = subprocess.Popen([str(python), '-I', str(tool / 'player.py'), '--romfs', str(romfs), '--mod', str(mod)],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                                cwd=tool)
        last = []
        with proc.stdout:
            for line in proc.stdout:
                m = counter.match(line)
                out.write(f'made {m.group(1)}/{m.group(2)} files\n' if m else line)
                if m:
                    progress(detail=f'{m.group(1)}/{m.group(2)}')
                out.flush()
                last = (last + [line.rstrip()])[-5:]
        if proc.wait():
            raise Failed('the mod\'s tool did not make its files: ' + ' | '.join(last))


# ---- 3/4 mods
def library_call(app, action, **args):
    from tools.builder_jobs.tabs import call
    answer = call('mods', action, str(app), args, os.environ.get('MNG_HOME'))
    if not answer.get('ok'):
        raise Failed(f'the Mods page refused ({action}): {answer.get("error")}')
    return answer['result']


# The community mod Fast Travel's add-on folders, when a player put one on the Mods page: their code and this mod's change
# the same bytes of main (main+0x101b054), so switching this one on switches them off (user 2026-12-08). The game's own
# 瞬移 page (games/oot/runtime/oot_warp.h) needs no code mod and goes with this one.
CLASHES = ('Fast Travel (Visited Patch)', 'Fast Travel (All Places Patch)')


def switch_off(app, names):
    """The library's mods of these names switched off with their code (their files stay); the names switched off."""
    off = []
    for mod in library_call(app, 'state', full=False).get('mods', []):
        if mod['name'] in names and (mod.get('code') or mod.get('enabled')):
            if mod.get('code'):
                library_call(app, 'code', mod=mod['id'], on=False)
            if mod.get('enabled'):   # a code-only mod (Fast Travel) is never enabled: the page refuses it, no RomFS part
                library_call(app, 'enable', mod=mod['id'], on=False)
            off.append(mod['name'])
    return off


def into_library(app, mod, apply=True):
    """The mod on the Mods page, switched on with its code, applied (apply); an earlier copy of it removed first; Fast
    Travel switched off (CLASHES)."""
    off = switch_off(app, CLASHES)
    if off:
        say(f'{", ".join(off)} switched off: it and OoT Character Select change the same bytes of the game\'s code', ('3', 'mods'))
    state = library_call(app, 'state', full=False)
    for old in [m for m in state.get('mods', []) if m['name'] == MOD_NAME]:
        library_call(app, 'remove', mod=old['id'])
    added = library_call(app, 'add', path=str(mod))
    if not added['status']['ok']:
        raise Failed(added['status']['text'])
    ids = [m['id'] for m in added['mods'] if m['name'] == MOD_NAME]
    if len(ids) != 1:
        raise Failed(f'{MOD_NAME} is not on the Mods page after adding it')
    library_call(app, 'enable', mod=ids[0], on=True)
    library_call(app, 'code', mod=ids[0], on=True)
    if apply:
        apply_mods(app)
    return ids[0]


def apply_mods(app, stage=False):
    """The Mods page's Apply, without the page's read after it. stage: only the work before the swap, while the game
    plays (mod_library.apply stage); the Apply after the game closed then only swaps it in."""
    applied = library_call(app, 'apply', read=False, stage=stage)
    if not applied['ok']:
        raise Failed(f'applying the mods failed: {applied["message"]} {" ".join(applied["lines"])}')


# ---- 4/4 code
# The code update's steps as update_runtime.py prints them, each with its share of the time (user 2026-12-08: "大约 2 分钟
# 要有进度条"). Seconds measured 2026-12-08 on this Mac, Fast Travel's prepare (scratch/runs/2026-12/travel-e2e: the step
# logs' times, 130 s in all): rewrite-main.log written 70 s after mod-exefs, verify-rewrite-main.log 56 s after it.
CODE_STEPS = (('mod-exefs', 3), ('rewrite-main', 70), ('verify-rewrite-subsdk0', 2), ('verify-rewrite-sdk', 2),
              ('verify-rewrite-main', 56), ('prepare_runtime', 2))


class CodeProgress:
    """The code update's percent from the step names on its output: the finished steps' shares, and within the step under
    way its elapsed time against its share, never past 95 % of that share (a slower Mac waits there, not at 100 %)."""
    def __init__(self, progress, clock=time.monotonic):
        self.progress, self.clock = progress, clock
        self.total = sum(s for _, s in CODE_STEPS)
        self.done, self.share, self.started = 0, 0, None

    def line(self, text):
        name = text.strip().split(':')[0]
        for i, (step, share) in enumerate(CODE_STEPS):
            if name == step:
                self.done = sum(s for _, s in CODE_STEPS[:i])
                self.share, self.started = share, self.clock()
                self.tick()
                return

    def percent(self):
        inside = min(self.clock() - self.started, 0.95 * self.share) if self.started is not None else 0
        return min(99, int(100 * (self.done + inside) / self.total))

    def tick(self):
        self.progress(progress=self.percent())


def update_code(app, work, python=sys.executable, code_only=False, stage=False, progress=None):
    """update_runtime.py with the code mods the Mods page switches on now (code_mods.update_arguments); code_only: only
    main and the App's code files (--code-only); stage (with code_only): only main rewritten and checked in the work
    folder while the game plays (--stage), the App not touched and nothing recorded. progress: the status, given the
    percent (CodeProgress) as the output names its steps and once a second in between."""
    from tools.builder_jobs import code_mods
    home = Path(os.environ.get('MNG_HOME') or Path.home())
    extra, writer = code_mods.update_arguments('oot', home, app)
    if not extra:
        say('main already has the mod\'s code: nothing to rewrite', ('4', 'code'))
        return
    command = [python, '-u', str(REPO / 'update_runtime.py'), str(app), '--work', str(work), *extra,
               *(['--code-only'] if code_only else []), *(['--stage'] if stage else [])]
    if progress is None:
        proc = subprocess.run(command, cwd=REPO)
    else:
        meter, ended = CodeProgress(progress), threading.Event()
        def ticking():
            while not ended.wait(1):
                meter.tick()
        proc = subprocess.Popen(command, cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        clock = threading.Thread(target=ticking, daemon=True)
        clock.start()
        with proc.stdout:
            for text in proc.stdout:
                sys.stdout.write(text)
                sys.stdout.flush()
                meter.line(text)
        proc.wait()
        ended.set()
        clock.join()
    if proc.returncode:
        raise Failed(f'the update that merges the mod\'s code stopped (exit {proc.returncode})')
    if not stage:
        writer(app)


def launcher_store(home=None):
    """The installed MNG Launcher's unpacked offline store (launcher/bundled_job.py prepare_offline keeps only the newest
    Launcher's, Builder/offline/<SHA-256>), for a job the game starts, which runs without the Launcher's environment; the
    newest one with a manifest, or None (then the tool's wheels are downloaded, as in a checkout)."""
    root = Path(home or Path.home()) / 'Library/Application Support/MacNativeGames/Builder/offline'
    found = [d for d in root.glob('*') if re.fullmatch(r'[0-9a-f]{64}', d.name) and (d / 'manifest.json').is_file()]
    return max(found, key=lambda d: d.stat().st_mtime) if found else None


def work_folder(app, given):
    if given:
        return Path(given).expanduser().resolve()
    folder = plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('MNGWorkFolder')
    if not folder or not Path(folder).is_dir():
        raise Failed('the app records no work folder: build Ocarina of Time once with MNG Launcher')
    return Path(folder)


def prepare(app, work, cache, status=quiet, apply=False):
    """Steps 1-3: download, models, the mod into the library switched on with its code (applied only with apply).
    Without apply (the in-game install, the game playing on): steps 4-5, what the restart would do that does not need the
    game closed (user 2026-12-07 "做 123": the restart took 2 min 24 s, 103 s of it main rewritten and checked, 25 s the
    mods made ready): main rewritten and checked in the work folder, the mods made ready beside their folder.
    Returns the downloaded archive."""
    logs = work / 'logs'
    logs.mkdir(parents=True, exist_ok=True)
    status(phase='prepare', step=1, detail='', error='')
    say(f'OoT Character Select {PIN["version"]} (snaildev99, MIT) from GitHub, 138 MB', ('1', 'download'))
    archive = download(cache / f'{PIN["top"]}.zip', logs / 'character-select-download.log', progress=status)
    folder = work / FOLDER
    tool, mod = unpack(archive, folder / 'release')
    status(step=2, detail='')
    say('making the characters\' models, colours and menu from your game (a minute or two)', ('2', 'models'))
    from tools.deps import python_environment
    try:
        python = python_environment(ENVIRONMENT)   # from the Launcher's offline store; a checkout downloads the wheels
    except Exception as e:   # tools.deps DepsError: a wheel missing or not the pinned one
        raise Failed(f'the Python packages of the mod\'s tool could not be set up: {e}') from None
    romfs = folder / 'romfs-sources'
    take_sources(work / 'oot/extracted/oot/romfs', sources_wanted(json.loads((tool / 'recipes.json').read_text())),
                 romfs, logs / 'character-select-sources.log')
    make_models(python, tool, romfs, mod, logs / 'character-select-models.log', progress=status)
    shutil.rmtree(romfs)   # game files: never kept beyond the step
    status(step=3, detail='')
    say('adding it to the Mods page, switched on with its code' + (', and applying it' if apply else ''), ('3', 'mods'))
    into_library(app, mod, apply=apply)
    shutil.rmtree(folder)   # the library holds its own copy
    if not apply:
        status(step=4, detail='')
        say('rewriting and checking the game\'s code (main) with its code in the work folder (the app is not touched)',
            ('3', 'mods'))
        update_code(app, work, code_only=True, stage=True, progress=status)
        status(step=5, detail='', progress=None)
        say('making the mods ready beside the mod folder (they go in when the game is closed)', ('3', 'mods'))
        apply_mods(app, stage=True)
    return archive


def install(app, work, cache):
    """All four steps (MNG Launcher's Mods page)."""
    archive = prepare(app, work, cache, apply=True)
    say('merging its code into the game\'s code (main) and updating the app', ('4', 'code'))
    update_code(app, work)
    archive.unlink(missing_ok=True)
    say('done: start the game; the 模型选择 page lists the characters')


def wait_for(pid, status=quiet):
    """Until the process pid (the game) has ended."""
    status(phase='finish', step=6, detail='')
    while True:
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return
        except PermissionError:   # alive, another user's
            pass
        time.sleep(0.5)


def finish(app, work, cache, after_pid=None, status=quiet):
    """Once the game is closed: main with the mod's code, only the App's code files replaced, then the mods applied.
    The code first: when it fails the App is as it was (update_code puts the old files back) and nothing is applied."""
    if after_pid:
        wait_for(after_pid, status)
    status(phase='finish', step=7, detail='')
    say('merging its code into the game\'s code (main), only the app\'s code files replaced', ('4', 'code'))
    update_code(app, work, code_only=True)
    status(step=8, detail='')
    say('applying the mods', ('4', 'code'))
    apply_mods(app)
    (cache / f'{PIN["top"]}.zip').unlink(missing_ok=True)
    say('done: the 模型选择 page lists the characters')


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('app', type=Path)
    ap.add_argument('--work', type=Path)
    ap.add_argument('--phase', choices=('all', 'prepare', 'finish'), default='all')
    ap.add_argument('--status', type=Path, help='the progress file the game\'s 模型选择 page reads')
    ap.add_argument('--after-pid', type=int, help='finish: wait until this process (the game) has ended')
    args = ap.parse_args(argv)
    app = args.app.expanduser().resolve()
    status = Status(args.status)
    if args.phase != 'all' and not os.environ.get('MNG_OFFLINE_STORE'):   # started by the game, not by the Launcher
        from tools.deps import offline
        store = launcher_store(os.environ.get('MNG_HOME'))
        if store:
            os.environ[offline.STORE_ENV] = str(store)
            offline.activate()
    try:
        if plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('CFBundleExecutable') != 'OcarinaOfTime':
            raise Failed(f'{app} is not Ocarina of Time')
        cache = Path(os.environ.get('MNG_DEPS_CACHE') or Path.home() / 'Library/Caches/MacNativeGames/deps').parent / 'mods'
        work = work_folder(app, args.work)
        if args.phase == 'prepare':
            prepare(app, work, cache, status)
            status(phase='prepared', step=5, detail='')
        elif args.phase == 'finish':
            finish(app, work, cache, args.after_pid, status)
            status(phase='done', step=8, detail='')
        else:
            install(app, work, cache)
    except (Failed, OSError, ValueError, zipfile.BadZipFile) as e:
        print(f'ERROR: {e}', file=sys.stderr, flush=True)
        try:
            status(phase='failed', error=str(e))
        except OSError:
            pass
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
