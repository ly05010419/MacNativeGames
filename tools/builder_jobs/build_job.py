"""One build: build_app.py with the plan's files, its output turned into events (events.py) for the window.

Contract: command() makes build_app.py's arguments from a request and refuses a plan that blocks. run() starts
build_app.py in a process group of its own, reports each stage (its 'i/4' lines), each step (each log it starts in
the work folder's logs/) and the progress once a second, and ends with exactly one 'done' or 'error' event. A cancel
(SIGINT or SIGTERM to this process) sends the build's group SIGINT, then SIGKILL 10 seconds later; so does the end of this
process, however it ends (stop_with_job). Every line the build
prints is also kept in ~/Library/Logs/MacNativeGames/builder-app-<game>-<date>-<time>.log."""
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import threading
import time

from tools.builder import progress as parse
from tools.builder_jobs import history, old_sources, repo, shared
from tools.builder_jobs.events import Emitter
from tools.builder_jobs.text import t

LOGS = Path.home() / 'Library/Logs/MacNativeGames'   # tests replace it with a temporary folder
# The log a failure names, which its error report carries as the failed step's (build_errors.report, error_reports.
# whole_build_log): build_app.py's and the ports' "full output: <log>", and Ocarina of Time's and Fortune's Weave's "the
# reason is in <log>" and "see <log>" (games/oot/build.py, games/fefw/build.py). Only "full output:" was read until
# 2026-12-14: the site's report 114, an M5 whose Metal compiler failed on two compute pipelines, came with the Launcher's
# log alone and the reason stayed in the player's compute-pipelines.log. A path may hold spaces ("…/The Legend of Zelda
# Ocarina of Time/build/oot/logs/…"): it ends at the first ".log" that no letter, digit or "-" follows.
_FULL_OUTPUT = re.compile(r'(?:full output: |the reason is in |see )([/~][^\n]*?\.log)(?![\w-])')
_COUNT = re.compile(r'(?<![\d/.])(\d{1,9}) ?/ ?(\d{1,9})(?![\d/.])')   # 'prepared 16590/25787' in a step's log


class Refused(Exception):
    pass


CHARACTER_SELECT = Path(__file__).resolve().parent / 'character_select.py'


# The ports added 2026-12-01 (user: "加入 建议第一批"): each built by its own games/<game>/build.py with the launcher's
# arguments (game, -k, --update, --dlc, --firmware / --shared-fonts, --work, -o)
PORTS = ('xc3', 'kirby', 'mvdk', 'wonder',
         'ssbu', 'ot0', 'ori',   # the second batch (user 2026-12-01: "第一档 加入")
         'pokesv', 'pla', 'unicorn', 'by3', 'alc', 'lm3', 'p5r', 'ark', 'jamboree')   # the third batch (2026-12-01) + ark, jamboree
# The games whose build reads no fonts at all, so none is passed: TMNT (after PR #2125), Octopath Traveler 0 (no fonts
# step) and Persona 5 Royal (app/launcher.c asks for no system font; its build.py says the fonts given are not used)
NO_FONTS_PASSED = ('tmnt', 'ot0', 'p5r', 'ark')
# The games built by their own games/<game>/build.py, which updates them without game files too (update_runtime.py
# standalone_game)
OWN_BUILDS = ('dread', 'tmnt', 'acnh', 'eow', 'odyssey', 'mk8dx', *PORTS)


def express_plan(app, python=sys.executable, work=None, quick=False):
    """update_runtime.py --plan for an installed app (tools/builder_jobs/installed.py asks the same). quick: asked for a
    快速启动, whose update makes only the title's shaders again, so a new translator or chain needs no full build for it
    (games/oot/build.py update_blocker 'title')."""
    from tools.builder_jobs.installed import plan
    if quick:
        return plan(app, python, work, env={**os.environ, 'OOT_SHADERS': 'title'})
    return plan(app, python, work) if work else plan(app, python)


def same_version(plan, update_plan):
    """Whether the dropped files are of the installed app's game version, so an update of the app is the same build. Only
    when it is known: a card image without [vNNN] in its name, or files of another version, take the full build."""
    if update_plan.get('game') != plan.get('game'):
        return False
    if plan['game'] in ('oot', 'fefw', 'cp77'):   # one version is built, checked by the build itself
        return True
    # The Switch 2 games of build_app.py's NS2 table (Bananza, Pokopia, the Nintendo Switch 2 Edition of Tears of the
    # Kingdom; their game is the table's version, repo.game_of_title) are built of one update each, the one the table
    # pins (unchanged since each was added; changing one in place would need this revisited). Their plan carries no
    # update_version, so the comparison below took 0 against Bananza's 458752 and Pokopia's 655360: their files beside an
    # installed app were built again in full instead of an express update (until 2026-12-11). Files that hold the pinned
    # update are the app's version; a dump folder of another one takes the full build, which refuses it (main_ns2).
    ns2 = {g['version']: g for g in repo.build_app().NS2.values()}
    if plan['game'] in ns2:
        return bool(plan.get('base')) and repo.build_app().ns2_holds_update(Path(plan['base']), ns2[plan['game']]['update'])
    # the update dropped, or the one the base game's file holds too (classify._update_in_base): 0 for neither
    dropped = plan.get('update_version') if plan.get('update') else plan.get('update_version') or 0
    if plan['game'] == 'tmnt':
        return update_plan.get('version') == 'v0' and not plan.get('update')
    if plan['game'] == 'dread':
        expected = 327680 if update_plan.get('version') == 'v210' else 0 if update_plan.get('version') == 'v100' else None
        return expected is not None and dropped == expected
    if plan['game'] == 'odyssey':   # 1.3.0 and 1.4.1 build the same app (the same code and merged data)
        return True
    if plan['game'] in PORTS:   # files dropped for one are built with (add-ons may be among them): the full build, which
        return False            # keeps every finished step of the work folder; its update is the button's, without files
    if plan['game'] == 'eow':   # one version is built (1.1.0)
        return plan.get('update_version') == 196608
    if plan['game'] == 'mk8dx':   # one version is built (4.0.1: games/mk8dx/assets/expected-4.0.1.json version_raw)
        return plan.get('update_version') == 1507328
    if plan['game'] == 'acnh':   # update_runtime.plan: 'v<update version>' of the app
        return plan.get('update') is not None and update_plan.get('version') == f'v{plan.get("update_version")}'
    app_version = repo.build_app().VERSIONS.get(update_plan.get('version') or '', {}).get('version')
    return dropped is not None and app_version is not None and str(app_version) == str(dropped)


def command(request, python=sys.executable):
    """(script, arguments, work folder, app path, kind, game) for a request, kind being express, fast or full (the three updates
    of docs/install.md, the fastest that fits; user 2026-11-12: "不要用最慢的形式打包"):
      {update: <app>, shaders: true}                  only its shaders and pipelines, from the newest list: shader_update.py
      {install: 'character-select', app: <app>}       OoT Character Select with one click (kind mod-install, an Ocarina
                                                      of Time app an express or fast update fits): character_select.py
      {update: <app>, work?}                          an installed app, without files: update_runtime.py [--seed]
                                                      [--work <work>] (a work folder moved on the Storage page;
                                                      the app records it from then on)
      {plan, output_dir, work_root, platform, app?}   dropped files: into app (an installed one of that game) or
                                                      <output_dir>/<name>.app; an update when that app is there, of the
                                                      same version, and an update fits; else build_app.py
    The work folder is the one the app records, else work_root/<game>, else build_app.default_work (the one rule of
    build_app.py, update_runtime.py and the Launcher)."""
    b = repo.build_app()
    if request.get('install') == 'character-select':   # OoT Character Select with one click (character_select.py)
        app = Path(request['app']).expanduser()
        up = express_plan(app, python)
        if up.get('game') != 'oot':
            raise Refused(t('OoT Character Select is a mod for Ocarina of Time', 'OoT Character Select 是时之笛的模组'))
        if up['kind'] not in ('express', 'fast') or not up.get('work'):
            raise Refused(t(f'this app needs a full build first: {up["reason"]}', f'这个 App 要先完整打包一次：{up["reason"]}'))
        return CHARACTER_SELECT, [str(app), '--work', str(up['work'])], Path(up['work']), app, 'mod-install', 'oot'
    if request.get('update') and request.get('shaders'):   # only the shaders and pipelines (shader_update.py)
        app = Path(request['update']).expanduser()
        up = express_plan(app, python)
        if not up.get('work'):
            raise Refused(up.get('reason') or t('the app records no work folder', '这个 App 没有记录工作文件夹'))
        return repo.SHADER_UPDATE, [str(app)], Path(up['work']), app, 'shaders', up.get('game')
    if request.get('update'):
        app = Path(request['update']).expanduser()
        given = request.get('work')
        up = express_plan(app, python, given, quick=bool(request.get('quick')))   # 快速启动 from a card: the same quick build
        if up['kind'] == 'full':
            raise Refused(t(f'this app needs a full build: {up["reason"]}. Drop its game files in step 1',
                            f'这个 App 要完整打包：{up["reason"]}。请在第一步拖入它的游戏文件'))
        if up['kind'] not in ('express', 'fast'):
            raise Refused(up['reason'])
        argv = [str(app)] + (['--seed'] if up['kind'] == 'fast' else []) + (['--work', str(given)] if given else [])
        return repo.UPDATE_RUNTIME, argv, Path(up['work']), app, up['kind'], up.get('game')
    plan = request['plan']
    if plan.get('blocks'):
        raise Refused(plan['blocks'][0])
    if not plan.get('game') or not plan.get('base'):
        raise Refused(t('no game to build', '没有要打包的游戏'))
    platform = request.get('platform', 'macos')
    if platform != 'macos':
        raise Refused(t('this builder makes Mac apps so far', '这个打包器目前只打 Mac 包'))
    app_name = 'Cyberpunk2077' if plan['game'] == 'cp77' else repo.GAMES[plan['game']]   # not in the launcher catalog yet
    out = Path(request['app']).expanduser() if request.get('app') else \
        Path(request['output_dir']).expanduser() / f'{app_name}.app'
    work_root = (request.get('work_root') or '').strip()
    work = b.default_work(out, plan['game'])[0] if out.is_dir() or not work_root else Path(work_root).expanduser() / plan['game']
    if out.is_dir():
        up = express_plan(out, python, quick=bool(request.get('quick')))
        from tools.builder_jobs import code_mods   # the code mods switched on differ from the app's: a full build merges them,
        home = Path(os.environ.get('MNG_HOME') or Path.home())   # but Ocarina of Time's update does (run(): --code-mod)
        if up['kind'] in ('express', 'fast') and same_version(plan, up) and \
                (plan['game'] in code_mods.UPDATE_MERGES or not code_mods.pending(plan, home, out)):
            return (repo.UPDATE_RUNTIME, [str(out)] + (['--seed'] if up['kind'] == 'fast' else []), Path(up['work']), out,
                    up['kind'], plan['game'])
    argv = [plan['base']]
    if plan.get('keys') and plan['game'] in ('totk', 'botw', 'dread', 'tmnt', 'acnh', 'eow', 'odyssey', 'mk8dx', *PORTS):
        argv += ['-k', plan['keys']]
    if plan.get('update'):
        argv += ['--update', plan['update']]
    for dlc in plan.get('dlc') or []:
        argv += ['--dlc', dlc]
    if plan.get('firmware') and plan['game'] not in NO_FONTS_PASSED:
        argv += ['--firmware', plan['firmware']]
    elif plan.get('fonts') and plan['game'] not in NO_FONTS_PASSED:
        argv += ['--shared-fonts', plan['fonts']]
    argv += ['--work', str(work), '-o', str(out)]
    script = repo.REPO/f'games/{plan["game"]}/build.py' if plan['game'] in OWN_BUILDS else repo.BUILD_APP
    return script, argv, work, out, 'full', plan['game']


class Steps:
    """The logs build_app.py starts in <work>/logs after `since`, in the order they start."""

    def __init__(self, logs, since):
        self.logs, self.since, self.seen, self.counted = Path(logs), since, {}, {}

    def poll(self, now):
        try:
            entries = list(os.scandir(self.logs))
        except OSError:
            return self.ordered()
        for e in entries:
            if e.name.endswith('.log') and e.name not in self.seen:
                try:
                    if e.stat().st_mtime >= self.since:
                        self.seen[e.name] = now
                except OSError:
                    pass
        return self.ordered()

    def ordered(self):
        return [(n[:-4], t) for n, t in sorted(self.seen.items(), key=lambda kv: kv[1])]

    def count(self, name):
        """(done, total) of the last 'N/M' counter in the end of a step's log, or None: the tools that run long
        (translation, shader libraries, pipelines) print one as they go. A counter the step has shown stays until its
        next one: the pipeline tool prints one every 512 pipelines and its other lines in between pushed it out of the
        4 KB read here, so the Launcher's counter went away while the build went on (player report 2026-11-24:
        "The pipeline counter disappears during an active build", 6,144 to 6,656 of 29,300)."""
        try:
            with open(self.logs / f'{name}.log', 'rb') as f:
                f.seek(0, os.SEEK_END)
                f.seek(max(0, f.tell() - 4096))
                tail = f.read().decode(errors='replace')
        except OSError:
            return self.counted.get(name)
        for m in reversed(list(_COUNT.finditer(tail))):
            done, total = int(m.group(1)), int(m.group(2))
            if 2 <= total and done <= total:
                self.counted[name] = done, total
                break
        return self.counted.get(name)


def stay_awake(pid):
    """Keep the Mac from idle sleep until the build's process ends (caffeinate -i -w: it leaves with it, also when this
    job is killed; the display may still sleep). A build is 40-60 min of nobody touching the Mac, and a Mac that slept
    through part of it made the build that much longer (player report 2026-11-24: "macOS entered idle sleep several
    times"). Without caffeinate the build runs as before."""
    try:
        return subprocess.Popen(['/usr/bin/caffeinate', '-i', '-w', str(pid)], stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    except OSError:
        return None


_GUARD = '''read -r _
kill -INT -- -"$1" 2>/dev/null
i=0
while [ $i -lt 40 ] && kill -0 -- -"$1" 2>/dev/null; do sleep 0.25; i=$((i+1)); done
kill -KILL -- -"$1" 2>/dev/null'''


def stop_with_job(group, lock=None):
    """A guard that stops the build's process group when this job ends without having done so: killed, or its window gone
    and the next event with it. The build is in a session of its own and went on alone, while the job's lock was free: the
    next build then wrote into the same work folder (report 2334: two pipeline tools in one log, the seed's files gone under
    the first). The guard waits on a pipe that closes with this process, and holds the lock until the build has stopped."""
    return subprocess.Popen(['/bin/sh', '-c', _GUARD, 'build-guard', str(group)], stdin=subprocess.PIPE,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
                            pass_fds=(lock.fileno(),) if lock else ())


QUICK_GAMES = {'oot'}   # games whose build can carry only the title's shaders (games/oot/build.py shader_mode 'title')


def job_env(request, game):
    """The build's environment: this one's, and for a quick build (request quick: MNG Launcher's 快速启动, user 2026-11-13:
    "就带上 菜单的 着色器就行") OOT_SHADERS=title, so the app carries only the title's shaders; its card then offers
    补全着色器 (a shaders request), which makes it a full app."""
    env = dict(os.environ)
    if request.get('quick'):
        if game not in QUICK_GAMES:
            raise Refused(t('a quick start is only for Ocarina of Time so far', '快速启动目前只支持时之笛'))
        env['OOT_SHADERS'] = 'title'
    return env


def compiles_here(request, kind, game):
    """A Mac build or update of a game the release's programs do not cover (classify.PREBUILT_GAMES): its runtime is
    compiled on this Mac with the developer tools. Ocarina of Time's shaders and mods and an iPhone build are not."""
    from tools.builder_jobs import classify
    return (kind in ('full', 'express', 'fast') and bool(game) and game not in classify.PREBUILT_GAMES
            and (request.get('platform') or 'macos') == 'macos')


def with_build_sdk(env, game, emit):
    """The build's environment once its developer tools are checked, before it starts (checks.build_sdk): refused at
    once without them or without a macOS 26 SDK, not minutes later at the compile (2026-12-14, a player's Mario Kart 8
    Deluxe build); with DEVELOPER_DIR when the folder xcode-select names has an older SDK and Xcode's or the command line
    tools' has 26, with SDKROOT when only `xcrun --sdk macosx` names the SDK (tools/macos_sdk.py)."""
    from tools.builder_jobs import checks, classify
    if classify.no_developer_tools():   # read from the files: xcrun would open Apple's install dialog
        raise Refused(classify.needs_developer_tools(game))
    changes, problem = checks.build_sdk(env)
    if problem:
        raise Refused(problem)
    if changes:
        using = ', '.join(f'{name}={value}' for name, value in changes.items())
        emit('log', text=t(f'the developer tools xcode-select names do not give a macOS SDK with Metal 4 by themselves: '
                           f'this build uses {using}', f'xcode-select 选的开发工具自己给不出带 Metal 4 的 macOS SDK：这次打包用 {using}'))
        env = {**env, **changes}
    return env


# The jobs that write into a work folder and sign an app: what their folders' disks must do is tried first (check_folders)
FOLDER_KINDS = ('full', 'express', 'fast', 'shaders', 'mod-install')


def check_folders(work, out):
    """Refused before the build starts when the disk of its work folder or of its app's folder cannot do what the build
    does there (tools/folder_check.py: hard links, extended attributes kept with the file). Three Breath of the Wild
    builds of 2026-12-14 on an exFAT disk (reports 64-66) stopped a minute into the shader seed with "OSError: [Errno 45]
    Operation not supported", and an app signed on such a disk does not verify."""
    from tools import folder_check
    found = folder_check.problems(work, out)
    if found:
        raise Refused('\n'.join(t(*p) for p in found))


def check_memory(game):
    """Refused before an app is built or updated for a Mac whose GPU can never hold the game's largest block of memory
    (tools/mac_memory.py). A plan of dropped files has it among its blocks already (classify.plan); this is for the
    update of an app that is there."""
    from tools import mac_memory
    found = mac_memory.problem(game)
    if found:
        raise Refused(t(*found))


def with_open_fonts(argv, emit, make=None):
    """用开源字体 (user 2026-11-18): the build's arguments with --shared-fonts <the open-source Noto fonts of
    tools/deps/open_fonts.py>, made once per Mac, as Ocarina of Time takes them (games/oot/build.py prepare_fonts). Every
    build that takes --shared-fonts (build_app.py, games/<game>/build.py) accepts the folder: its manifest has the six
    rows build_app.py validate_fonts checks, and each runtime decodes a BFTTF by its header's key (0 here). A folder the
    player gave (--firmware, --shared-fonts) wins. make stands in for open_fonts in the tests."""
    if '--firmware' in argv or '--shared-fonts' in argv:
        return argv
    if make is None:
        from tools.deps.open_fonts import open_fonts as make
    emit('log', text=t('making the system fonts from open-source Noto fonts (downloaded once for this Mac)',
                       '正在用开源 Noto 字体制作系统字体（这台 Mac 只下载一次）'))
    try:
        folder = Path(make())
    except Exception as e:   # tools/deps DepsError (a download or fontTools step), or an OSError
        raise Refused(t(f'the open-source fonts could not be made: {e}', f'开源字体没做成：{e}')) from None
    at = argv.index('--work')
    return argv[:at] + ['--shared-fonts', str(folder)] + argv[at:]


def with_open_packages(script, argv, game, work):
    """The build through tools/open_packages.py when a file dropped is compressed (.nsz, .xcz) or a combined card its build
    does not read: opened in the same job, so the window shows the step, Stop ends it and a failure has its log."""
    from tools import open_packages
    if '-k' not in argv or not open_packages.needed(game, argv):
        return script, argv
    return Path(open_packages.__file__), ['--game', game, '--work', str(work), '--', str(script), *argv]


def renew_open_fonts(work):
    """The open-source fonts an older Launcher made in this work folder, made again (tools/deps/open_fonts.py renew)."""
    from tools.deps.open_fonts import renew
    try:
        renew(work)
    except Exception as e:   # tools/deps DepsError (a download or fontTools step), or an OSError
        raise Refused(t(f'the open-source fonts could not be made: {e}', f'开源字体没做成：{e}')) from None


def run(request, emit, history_dir, python=sys.executable, script=None, record=None, lock=None):
    chosen, argv, work, out, kind, game = command(request, python)
    if script is None and kind in FOLDER_KINDS:   # a real build (tests pass a script of their own)
        check_folders(work, out)
        check_memory(game)
    env = job_env(request, game)
    if script is None and compiles_here(request, kind, game):   # a real build (tests pass a script of their own)
        env = with_build_sdk(env, game, emit)
    if record is not None:   # the shared record names the job for a window that did not start it (shared.py)
        shared.describe(record, game=game, app=str(out), kind=kind)
    home = Path(os.environ.get('MNG_HOME') or Path.home())
    record_mods = None
    if kind == 'full' and script is None:   # a real build (tests pass a script of their own): the Mods page's code patches
        from tools.builder_jobs import code_mods
        extra, record_mods = code_mods.compose(request.get('plan') or {}, home)
        if extra:
            at = argv.index('--work')
            argv = argv[:at] + extra + argv[at:]
    elif kind in ('express', 'fast') and script is None:   # Ocarina of Time: other code mods than the app's, merged by the update
        from tools.builder_jobs import code_mods
        extra, writer = code_mods.update_arguments(game, home, out)
        if extra:
            argv, record_mods = argv + extra, writer
            emit('log', text=t('the code mods switched on changed: main is made again in this update',
                               '打开代码的模组变了：这次更新会重新合并、改写游戏代码（main）'))
    # each kind of update has its own measured history: an express update takes minutes, a full build much longer
    record = history.record_path(history_dir, game, ('macos-quick' if request.get('quick') else
                                                      'macos' if kind == 'full' else f'macos-{kind}'))
    estimator = history.Estimator(history.load(record))
    start = time.time()
    LOGS.mkdir(parents=True, exist_ok=True)
    keep = LOGS / f'builder-app-{game}-{time.strftime("%Y%m%d-%H%M%S")}.log'
    real_build = script is None   # tests pass a script of their own: nothing of theirs goes into the Launcher's list
    contributions = old_sources.contributions(out)   # where the app that is replaced keeps them
    script = script or chosen
    # steps_last: how many steps the same kind of build took on this Mac last time (the window says "N steps last time")
    if kind == 'full' and (request.get('plan') or {}).get('open_fonts'):
        argv = with_open_fonts(argv, emit)
    if kind == 'full' and real_build:   # a full build keeps the valid fonts of its work folder; an update renews them itself
        renew_open_fonts(work)
    if kind == 'full' and real_build:
        script, argv = with_open_packages(script, argv, game, work)
    emit('plan', game=game, app=str(out), work=str(work), log=str(keep), measured=estimator.last is not None,
         command=[str(script), *argv], kind=kind, steps_last=len(estimator.last) if estimator.last else None)
    proc = subprocess.Popen([python, '-u', str(script), *argv], cwd=repo.REPO, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors='replace', start_new_session=True, env=env)
    guard = stop_with_job(proc.pid, lock)
    awake = stay_awake(proc.pid)
    cancelled = threading.Event()

    def cancel(*_):
        if cancelled.is_set() or proc.poll() is not None:
            return
        cancelled.set()
        emit('cancelling')
        try:
            os.killpg(proc.pid, signal.SIGINT)
        except ProcessLookupError:
            return
        def kill():
            try:
                if proc.poll() is None:
                    os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:   # it ended between the poll and the signal
                pass
        threading.Timer(10, kill).start()
    previous = {s: signal.signal(s, cancel) for s in (signal.SIGINT, signal.SIGTERM)}
    steps = Steps(work / 'logs', start - 1)
    state = {'stage': 1, 'step': None, 'reported': 0, 'done': False}

    def new_steps(now):
        """Report every step started since the last call, in order; the steps of one poll can be several."""
        seen = steps.poll(now)
        for i in range(state['reported'], len(seen)):
            emit('step', name=seen[i][0], index=i + 1)
        state['reported'] = len(seen)
        state['step'] = seen[-1][0] if seen else None
        return seen

    def tick():
        last = 0
        while not state['done']:
            now = time.time()
            seen = new_steps(now)
            if now - last >= 1:
                last = now
                since = now - seen[-1][1] if seen else 0
                counted = steps.count(state['step']) if state['step'] else None
                fraction, left, measured, step_left = estimator.update(state['step'], since, state['stage'], counted)
                emit('progress', fraction=round(fraction, 4), left=None if left is None else round(left),
                     elapsed=round(now - start), measured=measured,
                     step_done=counted and counted[0], step_total=counted and counted[1],
                     step_left=None if step_left is None else round(step_left))
            time.sleep(0.25)
    ticker = threading.Thread(target=tick, daemon=True)
    ticker.start()
    error, failed_log = [], None
    try:
        with keep.open('w') as log:
            # the kind of disk each folder is on, first: a failed build's report sends this log (tools/folder_check.py disks)
            from tools import folder_check
            log.write(f'[launcher] {folder_check.disks(work, out)}\n')
            log.flush()
            for line in proc.stdout:
                log.write(line)
                log.flush()
                event = parse.parse_line(line)
                if isinstance(event, parse.Stage):
                    state['stage'] = event.index
                    emit('stage', index=event.index, total=event.total, name=event.name, text=event.text)
                elif isinstance(event, parse.Failure) or error:
                    error.append(event.text if isinstance(event, parse.Failure) else line.rstrip('\n'))
                    found = _FULL_OUTPUT.search(line)
                    failed_log = failed_log or (found and os.path.expanduser(found.group(1)))
                else:
                    emit('log', text=getattr(event, 'text', line.rstrip('\n')))
        code = proc.wait()
    finally:
        state['done'] = True
        if proc.poll() is not None:   # else the guard stops it, now that its pipe closes
            guard.kill()
        guard.stdin.close()
        guard.wait()
        if awake:   # it has left with the build, or leaves now
            awake.terminate()
            awake.wait()
        ticker.join(timeout=3)
        new_steps(time.time())   # a step that started after the ticker's last look
        for s, h in previous.items():
            signal.signal(s, h)
    end = time.time()
    if code == 0:
        history.record(record, steps.poll(end), end)
        if record_mods:
            record_mods(out)
        if real_build:   # the app goes into the Launcher's own list (installed.py known-apps.json)
            from tools.builder_jobs.installed import remember
            remember([str(out)])
            old_sources.bring(contributions, old_sources.contributions(out))
            old_sources.start()
        emit('progress', fraction=1.0, left=0, elapsed=round(end - start), measured=True)
        emit('done', ok=True, app=str(out), elapsed=round(end - start), note=mods_note(game, out, True, ''))
        return 0
    message = error[0] if error else (t(f'the build was cancelled (exit {code})', f'打包已停止（退出码 {code}）')
                                      if cancelled.is_set() else
                                      t(f'{Path(script).name} stopped (exit {code})', f'{Path(script).name} 停下了（退出码 {code}）'))
    detail = '\n'.join(error[1:])[-6000:]
    # the error report with the build's whole log, unless turned off (build_errors.py, error_reports.py; user
    # 2026-12-13): saved to ~/Library/Logs/MacNativeGames/build-errors, then sent; not a cancel, not a test's script
    reported = False
    if real_build and not cancelled.is_set():
        from tools.builder_jobs import build_errors, error_reports
        fields = build_errors.report(game=game, kind=kind, message=message, detail=detail, step_log=failed_log,
                                     build_log=keep, work=work, source=os.environ.get('MNG_JOB_SOURCE'))
        saved = fields and error_reports.queue_build(fields, error_reports.whole_build_log(failed_log, keep, start))
        reported = bool(saved) and error_reports.start_sending()
    emit('done', ok=False, cancelled=cancelled.is_set(), message=message, detail=detail,
         step_log=failed_log, log=str(keep), elapsed=round(end - start), reported=reported,
         note=mods_note(game, out, False, '\n'.join(error)) if kind == 'full' else '')
    return code or 1


def mods_note(game, app, ok, error):
    """The Mods page's line after a build of this app (tab_mods.after_build): a code patch for another build stopped it,
    or the applied mods no longer fit the new app; '' for other games or when there is nothing to say."""
    if game not in ('totk', 'botw', 'bw2') or not Path(app).is_dir():
        return ''
    from tools.builder_jobs.tabs import call
    answer = call('mods', 'after_build', app, {'ok': ok, 'error': error}, os.environ.get('MNG_HOME'))
    return (answer.get('result') or {}).get('note', '') if answer.get('ok') else ''


def start(request, stream, history_dir, source=None):
    """Run one request as the Mac's one job (shared.claim), its events into stream and current.ndjson; the exit code.
    source says who started it, for whoever else looks (MNG_JOB_SOURCE: the window sets launcher:<pid>)."""
    source = source or os.environ.get('MNG_JOB_SOURCE') or 'the command line'
    try:
        with shared.claim(stream, source) as (tee, record):
            try:
                return run(request, Emitter(tee), history_dir, record=record, lock=tee.lock)
            except (Refused, OSError, ValueError, KeyError) as e:
                Emitter(tee)('done', ok=False, cancelled=False, message=str(e), detail='', step_log=None, log=None, elapsed=0)
                return 2
    except shared.Busy as e:
        Emitter(stream)('done', ok=False, cancelled=False, message=str(e), detail='', step_log=None, log=None, elapsed=0, busy=True)
        return 3


def main(request_path, history_dir):
    try:
        request = json.loads(Path(request_path).read_text())
    except (OSError, ValueError) as e:
        Emitter(sys.stdout)('done', ok=False, cancelled=False, message=str(e), detail='', step_log=None, log=None, elapsed=0)
        return 2
    return start(request, sys.stdout, history_dir)
