"""The game slot of Tears of the Kingdom (games/totk) and Ocarina of Time (games/oot): the scripts, the runtime and the
App's launcher use one folder by default, and the slot knows every App's game.

2026-11-11: both copies of scripts/dev/game_slot.py and runtime/game_slot.c defaulted to <game>/analysis/game-slot,
while the Apps' games take the slot in ~/Library/Application Support/MacNativeGames/TOTK/game-slot (app/launcher.m);
and neither counted OcarinaOfTime as a game. So Ocarina of Time's packaging step (games/oot/build.py, pipeline-archive)
and Tears of the Kingdom's Makefile probes (GAME_SLOT_RUN) never waited for a running game, and a user's game could not
stop an agent's Ocarina of Time test game holding the slot (preempt_holder only signals a pid it counts as a game).

2026-12-13 (user: "launcher里允许 同时启动多个游戏，除非测试性能 否则 可以同时启动游戏"): the player's games run side by side.
Each App takes its own slot, Ocarina of Time's too (it took TOTK/game-slot, so with Tears of the Kingdom open it only
brought that one to the front), and the user's game no longer waits for games in other slots. A test game (owner not
user) still waits until no other game runs, and the test scripts keep the shared folder."""
import importlib.util
import ctypes
import errno
import os
import shutil
import subprocess
import tempfile
import time
import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
GAMES = ('totk', 'oot')
SHARED = 'Library/Application Support/MacNativeGames/TOTK/game-slot'
BUILDS = 'Library/Application Support/MacNativeGames/build-slot'


def load_slot(game):
    spec = importlib.util.spec_from_file_location(f'{game}_game_slot_under_test', ROOT / f'games/{game}/scripts/dev/game_slot.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def environment(home, **extra):
    env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_GAME_SLOT')}
    env.update(HOME=str(home), **extra)
    return env


class DefaultFolder(unittest.TestCase):
    def test_scripts_default_to_the_folder_the_game_uses(self):
        for game in GAMES:
            slot = load_slot(game)
            with tempfile.TemporaryDirectory() as home:
                with mock.patch.dict(os.environ, environment(home), clear=True):
                    self.assertEqual(slot.slot_dir(), (Path(home) / SHARED).resolve(), game)
                self.assertTrue((Path(home) / SHARED / 'queue').is_dir(), game)

    def test_an_explicit_folder_still_wins(self):
        for game in GAMES:
            slot = load_slot(game)
            with tempfile.TemporaryDirectory() as home, tempfile.TemporaryDirectory() as own:
                with mock.patch.dict(os.environ, environment(home, TOTK_GAME_SLOT_DIR=own), clear=True):
                    self.assertEqual(slot.slot_dir(), Path(own).resolve(), game)

    def test_each_app_takes_its_own_slot(self):
        for game, folder in (('totk', 'TOTK'), ('oot', 'OcarinaOfTime')):
            launcher = (ROOT / f'games/{game}/app/launcher.m').read_text(encoding='utf-8')
            self.assertIn('@"Library/Application Support/MacNativeGames/" GAME_FOLDER', launcher, game)
            self.assertIn('env_or("TOTK_GAME_SLOT_DIR", [data stringByAppendingPathComponent:@"game-slot"])', launcher, game)
            self.assertNotIn(f'@"{SHARED}"', launcher, f'{game}: an App never takes another game\'s slot')
            self.assertIn(f'#define GAME_FOLDER "{folder}"', (ROOT / f'games/{game}/runtime/game_version.h').read_text(encoding='utf-8'))

    def test_games_outside_the_slot_are_never_ignored_in_the_shared_folder(self):
        for game in GAMES:
            slot = load_slot(game)
            with tempfile.TemporaryDirectory() as home, tempfile.TemporaryDirectory() as own:
                shared = Path(home) / SHARED
                with mock.patch.dict(os.environ, environment(home, TOTK_GAME_SLOT_DIR=str(shared),
                                                             TOTK_GAME_SLOT_TEST_IGNORE_LEGACY='1'), clear=True):
                    with self.assertRaises(SystemExit, msg=game):
                        slot.test_ignores_legacy(slot.slot_dir())
                with mock.patch.dict(os.environ, environment(home, TOTK_GAME_SLOT_DIR=own,
                                                             TOTK_GAME_SLOT_TEST_IGNORE_LEGACY='1'), clear=True):
                    self.assertTrue(slot.test_ignores_legacy(slot.slot_dir()), game)

    def test_a_packaging_step_never_takes_a_games_slot(self):
        """Report 2076 (2026-12-28): the player opened Tears of the Kingdom while Ocarina of Time was being packaged, and the
        game stopped the shader translation that held its slot. The Apps out there keep that rule, so the steps stay out of
        every game's folder."""
        for game in ('totk', 'oot', 'fefw', 'cp77', 'ark'):
            slot = load_slot(game)
            with tempfile.TemporaryDirectory() as home, mock.patch.dict(os.environ, environment(home), clear=True):
                step = slot.GameSlot(owner='build', purpose='translation')
                self.assertEqual(step.dir, (Path(home) / BUILDS).resolve(), game)
                self.assertEqual(slot.GameSlot(owner='claude').dir, (Path(home) / SHARED).resolve(), game)
        for path in sorted(ROOT.glob('games/*/scripts/*.py')) + sorted(ROOT.glob('games/*/build.py')):
            source = path.read_text(encoding='utf-8', errors='replace')
            if "owner='build'" in source:
                self.assertNotIn('TOTK_GAME_SLOT_DIR', source, path.relative_to(ROOT))

    def test_a_test_game_waits_for_a_packaging_step(self):
        slot = load_slot('totk')
        with tempfile.TemporaryDirectory() as home, mock.patch.dict(os.environ, environment(home), clear=True), \
                mock.patch.object(slot, 'legacy_games', return_value=[]):
            said = []
            with slot.GameSlot(owner='build', purpose='translation'):
                test = slot.GameSlot(owner='claude', log=said.append)
                with mock.patch.object(slot.time, 'sleep', side_effect=InterruptedError), self.assertRaises(InterruptedError):
                    test.acquire()
            self.assertIn('正在打包', said[0])
            with slot.GameSlot(owner='claude', log=said.append):
                self.assertEqual(len(said), 1, 'the step is over: the test goes ahead')

    def test_the_packaging_step_and_the_probes_take_the_default_slot(self):
        """Neither names a folder of its own: they get the scripts' default (the packaging's own, the game's folder)."""
        source = (ROOT / 'games/oot/build.py').read_text(encoding='utf-8')
        self.assertIn("GameSlot(owner='build',purpose='OOT offline pipelines'", source)
        self.assertNotIn('TOTK_GAME_SLOT_DIR', source)
        makefile = (ROOT / 'games/totk/Makefile').read_text(encoding='utf-8')
        self.assertIn('GAME_SLOT_RUN = python3 scripts/dev/game_slot.py run', makefile)
        self.assertNotIn('TOTK_GAME_SLOT_DIR', makefile)


class GameProcesses(unittest.TestCase):
    GAME_PATHS = ('/Applications/Ocarina of Time.app/Contents/MacOS/OcarinaOfTime', '/w/scratch/build/oot/build/oot-native',
                  '/w/build/totk-native.base', '/A/Tears of the Kingdom.app/Contents/MacOS/TOTK',
                  '/A/Tears of the Kingdom NS2.app/Contents/MacOS/TOTK2',
                  '/A/Breath of the Wild.app/Contents/MacOS/BotW',
                  '/A/Breath of the Wild NS2.app/Contents/MacOS/BotW2',
                  '/A/Pokémon Pokopia.app/Contents/MacOS/Pokopia', '/A/Donkey Kong Bananza.app/Contents/MacOS/Bananza')
    OTHER_PATHS = ('/tmp/OcarinaOfTime', '/A/X.app/Contents/MacOS/OcarinaOfTimeHelper', '/usr/bin/python3', '')

    def test_every_app_the_packaging_makes_is_known(self):
        """build_app.py APPS names each App's game program (its third field); every one of them is a game to the slot.
        Read from the source: Bananza and Pokopia use their own slot folders, so only their process name tells."""
        import ast
        tree = ast.parse((ROOT / 'build_app.py').read_text(encoding='utf-8'))
        names = set()
        for node in ast.walk(tree):
            value = getattr(node, 'value', None)
            targets = getattr(node, 'targets', [])
            if not (isinstance(value, (ast.Dict, ast.Tuple)) and targets):
                continue
            target = targets[0]
            is_apps = (isinstance(target, ast.Name) and target.id == 'APPS') or \
                      (isinstance(target, ast.Subscript) and getattr(target.value, 'id', '') == 'APPS')
            if not is_apps:
                continue
            for entry in (value.values if isinstance(value, ast.Dict) else [value]):
                if isinstance(entry, ast.Tuple) and len(entry.elts) == 3 and isinstance(entry.elts[2], ast.Constant):
                    names.add(entry.elts[2].value)
        self.assertTrue({'TOTK', 'BotW', 'Pokopia', 'Bananza'} <= names, names)
        for game in GAMES:
            slot = load_slot(game)
            for name in sorted(names):
                self.assertTrue(slot.is_game_path(f'/A/X.app/Contents/MacOS/{name}'), f'{game}: {name}')

    def test_scripts_know_every_apps_game(self):
        for game in GAMES:
            slot = load_slot(game)
            for path in self.GAME_PATHS:
                self.assertTrue(slot.is_game_path(path), f'{game}: {path}')
            for path in self.OTHER_PATHS:
                self.assertFalse(slot.is_game_path(path), f'{game}: {path}')

    def test_runtimes_know_every_apps_game_and_the_folder(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        for game in GAMES:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as work:
                exe = Path(work) / 'game-slot-probe'
                build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                        f'-DGAME_SLOT_C="../games/{game}/runtime/game_slot.c"',
                                        str(ROOT / 'tests/game_slot_probe.c'), '-o', str(exe)],
                                       capture_output=True, text=True, timeout=120)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                run = subprocess.run([str(exe), '/Users/someone'], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn('pass: game processes and the default slot folder', run.stdout)


class ExitingProcesses(unittest.TestCase):
    """OOT's stuck-lock recovery must still read exit state when setuid ps is unavailable."""
    def setUp(self):
        self.slot = load_slot('oot')

    def test_kernel_exit_flag_and_zombie_status_do_not_confuse_stopped_processes(self):
        for flags, status, expected in [(0, 2, False), (0x10, 2, False), (2, 2, False),
                                        (0, 4, False), (4, 2, True), (0x14, 2, True), (0, 5, True)]:
            def info(pid, kind, arg, buf, size):
                data = flags.to_bytes(4, 'little') + status.to_bytes(4, 'little') + bytes(size - 8)
                ctypes.memmove(buf, data, size)
                return size
            with self.subTest(flags=flags, status=status), \
                 mock.patch.object(self.slot._libproc, 'proc_pidinfo', side_effect=info), \
                 mock.patch.object(self.slot.subprocess, 'run', side_effect=AssertionError('must not exec ps')):
                self.assertEqual(self.slot.pid_stuck_exiting(123), expected)

    def test_only_missing_process_is_treated_as_gone(self):
        for error, size in [(errno.EPERM, 0), (errno.EACCES, 0), (0, 8), (0, 0)]:
            def info(*args):
                ctypes.set_errno(error)
                return size
            with self.subTest(error=error, size=size), \
                 mock.patch.object(self.slot._libproc, 'proc_pidinfo', side_effect=info), self.assertRaises(OSError):
                self.slot.pid_stuck_exiting(123)
        def gone(*args):
            ctypes.set_errno(errno.ESRCH)
            return 0
        with mock.patch.object(self.slot._libproc, 'proc_pidinfo', side_effect=gone):
            self.assertTrue(self.slot.pid_stuck_exiting(123))

    def test_query_failure_does_not_rotate_a_held_lock(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'lock').write_text('original')
            (folder/'holder').write_text(f'game_pid={os.getpid()}\n')
            inode = (folder/'lock').stat().st_ino
            with mock.patch.object(self.slot, 'pid_stuck_exiting', side_effect=PermissionError('unknown state')), \
                 self.assertRaises(PermissionError):
                self.slot.rotate_stuck_lock(folder, lambda text: None)
            self.assertEqual((folder/'lock').stat().st_ino, inode)
            self.assertEqual((folder/'lock').read_text(), 'original')

    def test_real_self_and_child_exit_state_without_ps(self):
        self.assertFalse(self.slot.pid_stuck_exiting(os.getpid()))
        child = subprocess.Popen([sys.executable, '-B', '-c', 'import sys;sys.stdin.read()'], stdin=subprocess.PIPE)
        try:
            self.assertFalse(self.slot.pid_stuck_exiting(child.pid))
        finally:
            child.communicate(timeout=10)
        self.assertTrue(self.slot.pid_stuck_exiting(child.pid))


class SeveralGames(unittest.TestCase):
    """Every copy of runtime/game_slot.c lets the user's game start beside others. The real one (tests/game_slot_probe.c):
    with another game running in another slot, the user's game starts at once and a test game waits for it to end."""
    def test_every_game_slot_copy_lets_the_users_game_start_beside_others(self):
        copies = {p.resolve() for p in ROOT.glob('games/*/runtime/game_slot.c')} | {ROOT / 'shared/runtime/game_slot.c'}
        for path in sorted(copies):
            source = path.read_text(encoding='utf-8')
            with self.subTest(copy=str(path.relative_to(ROOT))):
                self.assertNotIn('ignore_legacy = test_ignores_legacy();', source)
                self.assertGreater(source.count('ignore_legacy = user || test_ignores_legacy();'), 0)

    def test_the_users_game_leaves_a_packaging_step_alone(self):
        """The real runtime/game_slot.c on both sides: a step's program that is a game by its name, held by scripts/dev's
        GameSlot, and the player's game starting in Tears of the Kingdom's own slot. A step in that slot is stopped."""
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        slot = load_slot('oot')
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'totk-native-step'
            build = subprocess.run([compiler, '-std=c11', '-Wno-unused-function', '-DGAME_SLOT_C="../games/totk/runtime/game_slot.c"',
                                    str(ROOT / 'tests/game_slot_probe.c'), '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stderr)
            for folder, stopped in ((None, False), (SHARED, True)):
                extra = {'TOTK_GAME_SLOT_DIR': str(Path(work) / folder)} if folder else {}
                base = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
                with self.subTest(slot=folder or BUILDS), mock.patch.dict(os.environ, dict(base, HOME=work, **extra), clear=True), \
                        mock.patch.object(slot, 'legacy_games', return_value=[]), \
                        slot.GameSlot(owner='build', purpose='translation', expect_seconds=60) as step:
                    child = step.popen([str(exe), 'watch', '-1', '6'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    try:
                        deadline = time.monotonic() + 10
                        while slot.num(slot.kv_read(step.dir / 'holder'), 'game_pid') != child.pid and time.monotonic() < deadline:
                            time.sleep(0.05)
                        game = subprocess.Popen([str(exe), 'watch', '-1', '0.5'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                                env=dict(base, HOME=work, TOTK_SLOT_OWNER='user', TOTK_GAME_SLOT_DIR=str(Path(work) / SHARED)))
                        if stopped:
                            self.assertEqual(child.wait(timeout=10), -15)
                            game.kill()
                            game.communicate()
                        else:
                            out, err = game.communicate(timeout=5)
                            self.assertIn('no close by', out, err)
                            self.assertIsNone(child.poll(), 'the step goes on')
                    finally:
                        for proc in (child, locals().get('game')):
                            if proc and proc.poll() is None:
                                proc.kill()
                                proc.wait()

    def test_the_users_game_starts_beside_another_and_a_test_game_waits(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'game-slot-probe'
            build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                    '-DGAME_SLOT_C="../games/totk/runtime/game_slot.c"', str(ROOT / 'tests/game_slot_probe.c'),
                                    '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            other = Path(work) / 'totk-native-other'   # a game by its name (slot_path_is_game)
            shutil.copy2(exe, other)
            base = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
            base.update(HOME=work, TOTK_AGENT_IDLE_S='0', TOTK_SLOT_EXPECT_S='60', TOTK_AGENT_GRACE_S='0')
            running = subprocess.Popen([str(other), 'watch', '-1', '20'], text=True, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, env=dict(base, TOTK_GAME_SLOT_DIR=str(Path(work) / 'a'),
                                                                        TOTK_SLOT_OWNER='user', TOTK_GAME_SLOT_TEST_IGNORE_LEGACY='1'))
            try:
                deadline = time.monotonic() + 10
                while not (Path(work) / 'a/holder').exists() and time.monotonic() < deadline:
                    time.sleep(0.05)
                self.assertTrue((Path(work) / 'a/holder').exists(), 'the first game took its slot')
                user = subprocess.run([str(exe), 'watch', '-1', '0.5'], text=True, capture_output=True, timeout=30,
                                      env=dict(base, TOTK_GAME_SLOT_DIR=str(Path(work) / 'b'), TOTK_SLOT_OWNER='user'))
                self.assertEqual(user.returncode, 0, user.stderr)
                self.assertIn('no close by', user.stdout, 'the user\'s game ran beside the other one')
                test = subprocess.Popen([str(exe), 'watch', '-1', '0.5'], text=True, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, env=dict(base, TOTK_GAME_SLOT_DIR=str(Path(work) / 'c'),
                                                                         TOTK_SLOT_OWNER='claude', TOTK_SLOT_PURPOSE='fps'))
                try:
                    out, err = test.communicate(timeout=3)
                    self.fail(f'a test game started while another game ran:\n{out}{err}')
                except subprocess.TimeoutExpired:
                    pass
                running.terminate(); running.communicate(timeout=10)
                slot = load_slot('totk')
                real = [p for p in slot.all_pids() if p not in (test.pid, os.getpid()) and slot.is_game(p)]
                if real:   # a real game on this Mac (another session's test, the user's): the test game waits for it too
                    return
                out, err = test.communicate(timeout=20)   # the other game ended: the test game goes ahead
                self.assertIn('没有接入游戏锁', err)
                self.assertIn('no close by', out, err)
            finally:
                for proc in (running, locals().get('test')):
                    if proc and proc.poll() is None:
                        proc.kill(); proc.communicate()


class AgentGameWatch(unittest.TestCase):
    """An agent's test game closes itself when nobody uses it (runtime/agent_slot_limit.h; user 2026-11-11: "你这样开着游戏
    别的session 无法使用 … 必须用代码保证"): the real runtime/game_slot.c in tests/game_slot_probe.c, a test slot folder, short
    TOTK_AGENT_* times, and a timeline of the first frame, input-file commands and user input."""
    # name: (environment, probe timeline, the close expected between these seconds, or None: no close)
    CASES = {
        'idle from the last command, not before the first frame': (
            dict(TOTK_SLOT_OWNER='claude', TOTK_AGENT_IDLE_S='2'), ['3', '9', 'c1', 'c4'], (5.9, 7.0)),
        'the user\'s game is never closed': (
            dict(TOTK_SLOT_OWNER='user', TOTK_AGENT_IDLE_S='1', TOTK_SLOT_EXPECT_S='1', TOTK_AGENT_GRACE_S='0'), ['0', '3'], None),
        'a game without an owner is never closed': (
            dict(TOTK_AGENT_IDLE_S='1', TOTK_SLOT_EXPECT_S='1', TOTK_AGENT_GRACE_S='0'), ['0', '3'], None),
        'over its expected time': (
            dict(TOTK_SLOT_OWNER='claude', TOTK_AGENT_IDLE_S='0', TOTK_SLOT_EXPECT_S='2', TOTK_AGENT_GRACE_S='1'),
            ['0', '9', 'c1', 'c2', 'c2.5'], (2.9, 4.0)),
        'not over its time while the user plays': (
            dict(TOTK_SLOT_OWNER='claude', TOTK_AGENT_IDLE_S='0', TOTK_SLOT_EXPECT_S='1', TOTK_AGENT_GRACE_S='0'),
            ['0', '4', 'u0.5'], None),
    }

    def test_both_runtimes_share_one_rule(self):
        self.assertEqual((ROOT / 'games/totk/runtime/agent_slot_limit.h').read_bytes(),
                         (ROOT / 'games/oot/runtime/agent_slot_limit.h').read_bytes())
        for game in GAMES:
            source = (ROOT / f'games/{game}/runtime/input.c').read_text(encoding='utf-8')
            self.assertIn('runtime_slot_activity(1);', source, game)   # user_input()
            # every input-file command: the shared reader (shared/runtime/input_file.h) that input.c includes
            self.assertIn('#include "input_file.h"', source, game)
            reader = (ROOT / f'games/{game}/runtime/input_file.h').read_text(encoding='utf-8')
            self.assertIn('runtime_slot_activity(0);', reader, game)

    def test_a_packaging_step_has_no_session_limit(self):
        """Reports 447-450 (2026-12-17): Ocarina of Time's translation (owner build, 1200 s expected) was closed by the
        runtime after 21 minutes, 17,760 of 42,848 shaders done. A test game keeps both limits."""
        for game in ('totk', 'oot', 'fefw', 'cp77'):
            slot = load_slot(game)
            with tempfile.TemporaryDirectory() as home, mock.patch.dict(os.environ, environment(home), clear=True):
                step = slot.GameSlot(owner='build', purpose='translation', expect_seconds=1200).env({})
                self.assertEqual((step['TOTK_AGENT_LIMIT_S'], step['TOTK_AGENT_IDLE_S']), ('0', '0'), game)
                test = slot.GameSlot(owner='claude', purpose='a test', expect_seconds=1200).env({})
                self.assertNotIn('TOTK_AGENT_LIMIT_S', test, game)
                self.assertNotIn('TOTK_AGENT_IDLE_S', test, game)

    def test_agent_games_close_themselves(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        for game in GAMES:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as work:
                exe = Path(work) / 'game-slot-probe'
                build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                        f'-DGAME_SLOT_C="../games/{game}/runtime/game_slot.c"',
                                        str(ROOT / 'tests/game_slot_probe.c'), '-o', str(exe)],
                                       capture_output=True, text=True, timeout=120)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                runs = {}
                for i, (name, (extra, timeline, _)) in enumerate(self.CASES.items()):
                    slot = Path(work) / f'slot{i}'
                    env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
                    env.update(HOME=work, TOTK_GAME_SLOT_DIR=str(slot), TOTK_GAME_SLOT_TEST_IGNORE_LEGACY='1', **extra)
                    runs[name] = (slot, subprocess.Popen([str(exe), 'watch', *timeline], env=env, text=True,
                                                         stdout=subprocess.PIPE, stderr=subprocess.PIPE))
                for name, (slot, proc) in runs.items():
                    out, err = proc.communicate(timeout=60)
                    window = self.CASES[name][2]
                    with self.subTest(case=name):
                        self.assertEqual(proc.returncode, 0, out + err)
                        history = (slot / 'history.log').read_text(encoding='utf-8')
                        if window is None:
                            self.assertIn('no close by', out, err)
                            self.assertNotIn('agent-close', history)
                            continue
                        self.assertIn('close requested at', out, err)
                        at = float(out.split('close requested at ')[1].split()[0])
                        self.assertTrue(window[0] <= at <= window[1], f'closed at {at} s, expected {window}\n{err}')
                        self.assertIn('[slot] agent game claude: closes itself after', err)
                        self.assertIn('agent-close owner=claude', history)
                        if 'idle' in name:
                            self.assertIn('[slot] agent game claude closed: no command or input for 2 s', err)
                            self.assertIn('reason=idle', history)
                        else:
                            self.assertIn('[slot] agent game claude closed: over its expected 2 s', err)
                            self.assertIn('[slot] warning: TOTK_AGENT_IDLE_S=0', err)
                            self.assertIn('reason=limit', history)


if __name__ == '__main__':
    unittest.main()
