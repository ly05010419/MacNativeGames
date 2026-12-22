"""The code's side of window_questions.swift: a made-up Mac in a folder (installed games with their mods, saves and caches,
files to drop on the Build page), where the real jobs of tools/builder_jobs answer all the window asks. Only what would
reach outside that folder, or take minutes, is not real: STAND_INS, BUILD and other_side(). test_launcher_questions.py
runs it, with HOME in that folder:

    python3 _window.py <folder> <the program built of window_questions.swift> [the parts to ask]

It prints {"problems": [what a player would see go wrong], "never": [what no answer filled], "asked": [each job's arguments]}."""
import dataclasses
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import traceback

from _repos import PORTING

sys.path.insert(0, str(PORTING / 'tests'))
import switch_packages  # noqa: E402
from test_mod_manifest import fake_romfs  # noqa: E402
from tools.builder import controller_icons, storage  # noqa: E402
from tools.builder_jobs import __main__ as jobs, build_job, checks, installed, shared  # noqa: E402

TOTK, OOT, BOTW = 'org.macnativegames.totk', 'org.macnativegames.oot', 'org.macnativegames.botw'
UPDATE = 720896   # Tears of the Kingdom 1.4.3, as its app here
TABLE = 'System/Resource/ResourceSizeTable.Product.143.rsizetable.zs'

# What a job starts outside the folder: what is started instead
STAND_INS = {('/usr/bin/open',): ['/usr/bin/true'],                      # a game, the Finder
             ('/usr/bin/osascript',): ['/usr/bin/true'],                 # the apps macOS knows: none
             ('/usr/bin/xcode-select',): ['/bin/echo', '/nowhere'],      # a Mac without the developer tools
             ('/usr/bin/xcrun', 'swift'): ['/bin/echo', 'true'],         # the GPU's check: 15 s of compiling
             ('ps',): ['/usr/bin/true']}                                 # what the real Mac builds meanwhile

# A build, or an update (at once): its lines, logs and end are what build_app.py's and update_runtime.py's are
BUILD = r'''
import pathlib, plistlib, sys, time
def option(name):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else None
full = option('-o')
app = pathlib.Path(full or sys.argv[1])
work = pathlib.Path(option('--work') or plistlib.loads((app / 'Contents/Info.plist').read_bytes())['MNGWorkFolder'])
(work / 'logs').mkdir(parents=True, exist_ok=True)
print(time.strftime('[%H:%M:%S] ') + '1/4 code: rewriting main', flush=True)
(work / 'logs/rewrite-main.log').write_text('rewritten')
time.sleep(0.6 if full else 0)
print(time.strftime('[%H:%M:%S] ') + '3/4 shaders: translating', flush=True)
log = work / 'logs/prepare-shader-seed.log'
log.write_text('prepared 300/400, skipped 0; 2.0s\n')
time.sleep(0.6 if full else 0)
if app.parent.name == 'fails':
    print(f'\nERROR: tool failed (exit 3); full output: {log}\nthe last line of the tool', file=sys.stderr)
    sys.exit(1)
print(time.strftime('[%H:%M:%S] ') + f'done in 0 min: {app}', flush=True)
'''


def write(path, data=b'x'):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def game(path, bundle, work, extracted, **more):
    """An installed game: what the pages and jobs read of one."""
    info = {'CFBundleIdentifier': bundle, 'CFBundleDisplayName': path.stem, 'CFBundleShortVersionString': '1.0',
            'MNGWorkFolder': str(work), 'MNGSourceCommit': 'abc1234', **more}
    write(path / 'Contents/Info.plist', plistlib.dumps(info))
    fake_romfs(path / 'Contents/Resources/totk/extracted' / extracted / 'romfs',
               {'Pack/A.pack.zs': b'the game\'s', 'Sound/B.bwav': b'the game\'s' * 100, TABLE: b'the game\'s'})
    work.mkdir(parents=True, exist_ok=True)
    return path


def make(folder):
    """The Mac; {the name window_questions.swift has for it: its path}. A Launcher that is out asks for these by name."""
    support = Path.home() / 'Library/Application Support/MacNativeGames'
    work, apps, drop = folder / 'work', folder / 'Applications', folder / 'dropped'
    given = {name: str(folder / name) for name in ('new', 'fails', 'moved', 'elsewhere', 'running')}
    given |= {'folder': str(folder), 'work': str(work), 'apps': str(apps), 'files': str(drop)}

    # the files of a game: its base, two updates, an add-on, the system's fonts; and a game this Mac cannot compile
    base = '0100F2C0115B6000'
    for name, title in (('base', (base, 'base', 0)), ('update', ('0100F2C0115B6800', 'update', UPDATE)),
                        ('older', ('0100F2C0115B6800', 'update', 393216)), ('gift', ('0100F2C0115B7001', 'dlc', 0))):
        switch_packages.nsp(write(drop / f'{name}.nsp'), [title], tickets=[base])
    for i in range(20):
        write(drop / f'firmware/{i:032x}.nca')
    write(drop / 'fonts/standard.bfttf')
    given['compiled'] = str(switch_packages.nsp(write(folder / 'other/base.nsp'), [('0100FE701475A000', 'base', 0)]))
    given['keys'] = str(write(folder / 'my.keys', switch_packages.keys_text().encode()))

    totk = game(apps / 'Tears of the Kingdom.app', TOTK, work / 'totk', 'v143')
    write(support / 'Builder/start-options.json', b'no json')                          # a note on the Settings page
    write(support / 'TOTK/mods/v143.backup-20260101-000000/Pack/A.pack.zs')            # the player's own backup
    write(support / 'TOTK/controls.txt', b'l1 = l tap\n')                              # a line of the player's own
    write(support / 'TOTK/profile/save/0/progress.sav', b'a save')
    write(support / 'TOTK/profile/account.uid', b'who')
    given['mod'] = str(write(folder / 'mods/Better Grass/romfs/Pack/A.pack.zs', b'the mod\'s').parents[2])
    given['broken_mod'] = str(write(folder / 'mods/Broken' / 'romfs' / TABLE, b'no table').parents[3])
    write(folder / 'mods/Better Grass/romfs' / TABLE, b'no table')                     # two tables: they are merged
    given['code_mod'] = str(write(folder / 'mods/Stamina/exefs/main.ips', b'PATCHEOF').parents[1])

    oot = game(apps / 'Ocarina of Time.app', OOT, work / 'oot', 'oot', MNGShaders='title')
    write(work / 'oot/oot/build/shader-bundles/ShaderData.bundle.previous-1/x')        # what a safe clean takes
    write(support / 'OcarinaOfTime/memory-saver.txt', b'perhaps\n')                    # a word the game does not know

    old = game(apps / 'Breath of the Wild.app', BOTW, folder / 'old/work', 'v190')     # one no update fits
    write(support / 'BotW/profile/save/0/progress.sav')
    return given | {'app': str(totk), 'oot': str(oot), 'old': str(old)}


def other_side(folder, given):
    """What is not real of this Mac, put in place; returns what waits for all that was started here."""
    started, start = [], subprocess.Popen

    class Started(start):
        def __init__(self, args, *more, **named):
            words = [str(a) for a in args]
            super().__init__(next((other for first, other in STAND_INS.items() if words[:len(first)] == list(first)), words),
                             *more, **named)
            started.append(self)
    subprocess.Popen = Started

    script = write(folder / 'build.py', BUILD.encode())
    run, describe, plan, icons = build_job.run, shared.describe, installed.plan, controller_icons.icons_info
    build_job.run = lambda request, emit, history, **more: run(request, emit, history, script=script, **more)

    def planned(app, python=None, work=None, env=None):   # update_runtime.py --plan reads a whole app: these two are not
        info = plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes())
        known = {TOTK: {'game': 'totk', 'version': 'v143'}, OOT: {'game': 'oot', 'version': '1.1.1'}}.get(info['CFBundleIdentifier'])
        return {'kind': 'express', 'reason': '', 'work': str(work or info['MNGWorkFolder']), **known} if known else plan(app)
    installed.plan = planned

    def described(record, **fields):   # the record as it is while the job runs: another window's
        describe(record, **fields)
        shutil.copy(shared.folder() / 'current.json', given['running'])
    shared.describe = described

    controller_icons.icons_info = lambda *a: dataclasses.replace(icons(*a), font_mods=(('other-icons', 'Other icons'),))
    controller_icons.make_icons = lambda *a: controller_icons.IconsBuilt(False, 'download', 'no network here')
    checks.compile_free = lambda: False   # the programs a release brings are not asked for: the checks of a checkout
    storage.SYSTEM = frozenset()          # macOS keeps temporary folders, this Mac's among them, in one of its own
    return lambda: [process.wait(60) for process in started]


def answer(arguments, problems):
    """What a job prints, also by what it starts: the window reads all of it."""
    with tempfile.TemporaryFile() as printed:
        sys.stdout.flush()
        out = os.dup(1)
        os.dup2(printed.fileno(), 1)
        try:
            code = jobs.main(arguments)
            if code and arguments[0] != 'build':   # Job.collect takes its answer for an error
                problems.append(f'{" ".join(arguments[:3])}: it ended with {code}')
        except (Exception, SystemExit):   # SystemExit: argparse knows no such job or option
            problems.append(f'{" ".join(arguments[:3])}: {traceback.format_exc()}')
        finally:
            sys.stdout.flush()
            os.dup2(out, 1)
            os.close(out)
        printed.seek(0)
        return printed.read().decode()


def main(folder, window, *parts):
    given = make(Path(folder).resolve())
    asked, problems, never = [], [], ['nothing was said at the end']
    with subprocess.Popen([window, json.dumps(given), *parts], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as process:
        wait = other_side(Path(folder).resolve(), given)
        for line in process.stdout:
            said = json.loads(line)
            if 'ask' in said:
                asked.append(said['ask'])
                process.stdin.write(json.dumps({'printed': answer(said['ask'], problems)}) + '\n')
                process.stdin.flush()
            elif 'problem' in said:
                problems.append(said['problem'])
            else:
                never = said['never']
    if process.returncode:
        problems.append(f'the window ended with {process.returncode}')
    wait()
    print(json.dumps({'problems': problems, 'never': never, 'asked': asked}, ensure_ascii=False))


if __name__ == '__main__':
    main(*sys.argv[1:])
