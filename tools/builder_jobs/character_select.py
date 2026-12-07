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
    prefix = f'{stage[0]}/4 {stage[1]}: ' if stage else ''
    print(f'[{time.strftime("%H:%M:%S")}] {prefix}{text}', flush=True)


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


# ---- 1/4 download
def download(target, log, curl='/usr/bin/curl'):
    """The pinned zip at target (kept from an earlier run when it is the pinned one), its size counted into log."""
    if target.is_file() and target.stat().st_size == PIN['size'] and sha256(target) == PIN['sha256']:
        log.write_text(f'kept {target.name}: {PIN["size"] // 1048576}/{PIN["size"] // 1048576} MB, SHA-256 checked\n')
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    part = target.with_name(target.name + '.part')
    part.unlink(missing_ok=True)
    total = PIN['size'] // 1048576
    with log.open('w') as out:
        proc = subprocess.Popen([curl, '-fL', '--retry', '2', '--connect-timeout', '20', '-o', str(part), PIN['url']],
                                stdout=out, stderr=subprocess.STDOUT)
        while proc.poll() is None:
            done = part.stat().st_size // 1048576 if part.exists() else 0
            out.write(f'downloaded {min(done, total)}/{total} MB\n')
            out.flush()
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


def make_models(python, tool, romfs, mod, log):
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


def into_library(app, mod):
    """The mod on the Mods page, switched on with its code, applied; an earlier copy of it removed first."""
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
    applied = library_call(app, 'apply')
    if not applied['ok']:
        raise Failed(f'applying the mods failed: {applied["message"]} {" ".join(applied["lines"])}')
    return ids[0]


# ---- 4/4 code
def update_code(app, work, python=sys.executable):
    """update_runtime.py with the code mods the Mods page switches on now (code_mods.update_arguments)."""
    from tools.builder_jobs import code_mods
    home = Path(os.environ.get('MNG_HOME') or Path.home())
    extra, writer = code_mods.update_arguments('oot', home, app)
    if not extra:
        say('main already has the mod\'s code: nothing to rewrite', ('4', 'code'))
        return
    proc = subprocess.run([python, '-u', str(REPO / 'update_runtime.py'), str(app), '--work', str(work), *extra], cwd=REPO)
    if proc.returncode:
        raise Failed(f'the update that merges the mod\'s code stopped (exit {proc.returncode})')
    writer(app)


def work_folder(app, given):
    if given:
        return Path(given).expanduser().resolve()
    folder = plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('MNGWorkFolder')
    if not folder or not Path(folder).is_dir():
        raise Failed('the app records no work folder: build Ocarina of Time once with MNG Launcher')
    return Path(folder)


def install(app, work, cache):
    logs = work / 'logs'
    logs.mkdir(parents=True, exist_ok=True)
    say(f'OoT Character Select {PIN["version"]} (snaildev99, MIT) from GitHub, 138 MB', ('1', 'download'))
    archive = download(cache / f'{PIN["top"]}.zip', logs / 'character-select-download.log')
    folder = work / FOLDER
    tool, mod = unpack(archive, folder / 'release')
    say('making the characters\' models, colours and menu from your game (a minute or two)', ('2', 'models'))
    from tools.deps import python_environment
    try:
        python = python_environment(ENVIRONMENT)   # from the Launcher's offline store; a checkout downloads the wheels
    except Exception as e:   # tools.deps DepsError: a wheel missing or not the pinned one
        raise Failed(f'the Python packages of the mod\'s tool could not be set up: {e}') from None
    romfs = folder / 'romfs-sources'
    take_sources(work / 'oot/extracted/oot/romfs', sources_wanted(json.loads((tool / 'recipes.json').read_text())),
                 romfs, logs / 'character-select-sources.log')
    make_models(python, tool, romfs, mod, logs / 'character-select-models.log')
    shutil.rmtree(romfs)   # game files: never kept beyond the step
    say('adding it to the Mods page, switched on with its code, and applying it', ('3', 'mods'))
    into_library(app, mod)
    shutil.rmtree(folder)   # the library holds its own copy
    say('merging its code into the game\'s code (main) and updating the app', ('4', 'code'))
    update_code(app, work)
    archive.unlink(missing_ok=True)
    say('done: start the game; the 模型选择 page lists the characters')


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('app', type=Path)
    ap.add_argument('--work', type=Path)
    args = ap.parse_args(argv)
    app = args.app.expanduser().resolve()
    try:
        if plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('CFBundleExecutable') != 'OcarinaOfTime':
            raise Failed(f'{app} is not Ocarina of Time')
        cache = Path(os.environ.get('MNG_DEPS_CACHE') or Path.home() / 'Library/Caches/MacNativeGames/deps').parent / 'mods'
        install(app, work_folder(app, args.work), cache)
    except (Failed, OSError, ValueError, zipfile.BadZipFile) as e:
        print(f'ERROR: {e}', file=sys.stderr, flush=True)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
