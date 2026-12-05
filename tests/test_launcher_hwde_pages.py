"""The two pages of MNG Launcher in action for Hyrule Warriors: Definitive Edition (epic HWDE, story S10),
measured against the real lock and against a profile moved somewhere else.

The catalogue entry and the window's wiring are in tests/test_launcher_hwde.py; what is here is what the pages
do when they are asked: read the save the game writes, refuse a restore or a clean while the game holds its
own lock, follow DM_HWDE_PROFILE wherever it points, and show no shader cache row because that cache ships
inside the signed app.

The lock is the part that cannot be read off the code and believed: a lock path that is wrong does not fail, it
answers "the game is not running", and the page would then restore over a save the game is about to write back,
or clean the work folder and uninstall the app under it. So the controls here take the real lock with flock
from another process and ask the page.
"""
import os
import plistlib
import subprocess
import sys
import shutil
import tempfile
import unittest
import unittest.mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import game_state, games, saves, storage  # noqa: E402
from tools.builder_jobs import tab_saves, tab_storage, tabs  # noqa: E402

LAUNCHER = ROOT / 'games/hwde/app/launcher.c'
BUILD = ROOT / 'games/hwde/scripts/build_hwde.py'


class TheRunningGameRefusal(unittest.TestCase):
    """The control the page's whole promise rests on, measured with the real lock held by another process.

    A child holds flock on session.lock, exactly as games/hwde/app/launcher.c does, and keeps holding it until
    this test lets it go. Reading the refusal out of the source would pass just as well with the lock path
    wrong, which is the fault this control exists for."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.home = self.tmp / 'home'
        self.app = self.tmp / 'Hyrule Warriors Definitive Edition.app'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.hwde'}))
        self.root = self.home / 'Library/Application Support/Hyrule Warriors Definitive Edition'
        (self.root / 'save').mkdir(parents=True)
        (self.root / 'save/slot0.dat').write_bytes(b'progress')
        self.lock = self.root / 'session.lock'
        self.lock.write_bytes(b'')
        self.ctx = tabs.context(self.app, self.home)
        self.backup = Path(tab_saves.backup(self.ctx, 'profile', label='control')['backup']['path'])

    def holding(self):
        """A process holding the launcher's lock, as the running game does."""
        code = ('import fcntl, sys\n'
                f'fd = open({str(self.lock)!r}, "r+")\n'
                'fcntl.flock(fd, fcntl.LOCK_EX)\n'
                'sys.stdout.write("held\\n"); sys.stdout.flush()\n'
                'sys.stdin.readline()\n')
        child = subprocess.Popen([sys.executable, '-c', code], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.release, child)
        self.assertEqual(child.stdout.readline().strip(), 'held')
        return child

    @staticmethod
    def release(child):
        """Let the lock go and close the pipes, whatever the test did."""
        try:
            if child.poll() is None:
                child.stdin.write('go\n'); child.stdin.flush()
                child.wait(timeout=10)
        except (OSError, ValueError, subprocess.TimeoutExpired):
            child.kill(); child.wait(timeout=10)
        finally:
            for pipe in (child.stdin, child.stdout):
                try: pipe.close()
                except OSError: pass

    def test_with_the_lock_free_the_page_restores(self):
        self.assertFalse(tab_saves.running(self.ctx))
        plan = tab_saves.plan(self.ctx, str(self.backup))
        tab_saves.restore(self.ctx, str(self.backup), plan['plan_id'])

    def test_with_the_game_holding_the_lock_the_page_refuses_and_says_so(self):
        child = self.holding()
        try:
            self.assertTrue(tab_saves.running(self.ctx), 'the page does not see the lock the launcher holds')
            self.assertTrue(tab_saves.state(self.ctx)['running'])
            self.assertIn('running', tab_saves.state(self.ctx)['running_line'].lower())
            plan = tab_saves.plan(self.ctx, str(self.backup))
            with self.assertRaises(Exception) as caught:
                tab_saves.restore(self.ctx, str(self.backup), plan['plan_id'])
            self.assertIn('running', str(caught.exception).lower())
        finally:
            self.release(child)

    def test_and_restores_again_once_the_game_is_closed(self):
        child = self.holding()
        self.release(child)
        self.assertFalse(tab_saves.running(self.ctx))
        plan = tab_saves.plan(self.ctx, str(self.backup))
        tab_saves.restore(self.ctx, str(self.backup), plan['plan_id'])

    def test_the_lock_the_page_watches_is_the_one_the_launcher_opens(self):
        launcher = LAUNCHER.read_text()
        self.assertIn('join(lockpath, sizeof lockpath, run, "session.lock");', launcher)
        self.assertIn('flock(lock, LOCK_EX | LOCK_NB)', launcher)
        self.assertEqual(game_state.lock_file(self.root), self.lock)


class TheRefusalForAnotherApp(unittest.TestCase):
    """What the pages say about an app they do not serve. The message named three games by hand while nineteen were
    served, so a new game was missing from it the day it was added (found while checking the real job, 2026-12-03)."""

    def test_the_games_it_names_are_the_ones_it_serves(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        app = tmp / 'Calculator.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'com.apple.calculator'}))
        answer = tabs.call('saves', 'state', app, {}, tmp / 'home')
        self.assertFalse(answer['ok'])
        for spec in games.PAGE_GAMES.values():
            self.assertIn(spec.display_name, answer['error'])


class TheAlternativeProfile(unittest.TestCase):
    """DM_HWDE_PROFILE moves the whole folder, and the save and the lock have to follow it together.

    The first version of S10 failed exactly here (auditor, 2026-12-03): Saves pointed at <profile>/save, but the
    page's context still read the default folder, and lock_file() named the game by the folder's name -- which a
    profile the player or a package validation put elsewhere does not carry. So with the game holding the lock of
    its disposable profile, the page saw no lock and would have restored over a save about to be written back.

    The control is a process holding that profile's own session.lock, with a name no game's folder has."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.home = self.tmp / 'home'
        (self.home / 'Library/Application Support/Hyrule Warriors Definitive Edition/save').mkdir(parents=True)
        self.profile = self.tmp / 'a-name-no-game-has'          # the disposable profile, deliberately not a game's
        (self.profile / 'save').mkdir(parents=True)
        (self.profile / 'save/slot0.dat').write_bytes(b'progress')
        (self.profile / 'temp').mkdir()
        self.lock = self.profile / 'session.lock'
        self.lock.write_bytes(b'')
        self.app = self.tmp / 'Hyrule Warriors Definitive Edition.app'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.hwde'}))
        self.env = {'DM_HWDE_PROFILE': str(self.profile)}

    def ctx(self):
        with unittest.mock.patch.dict(os.environ, self.env, clear=False):
            return tabs.context(self.app, self.home)

    def test_the_page_reads_the_profile_the_game_is_using(self):
        self.assertEqual(self.ctx().data_dir, self.profile)

    def test_the_save_the_lock_and_the_page_agree_on_that_one_profile(self):
        ctx = self.ctx()
        self.assertEqual(saves.profile_dir(games.HWDE, self.home, self.env), self.profile / 'save')
        self.assertEqual(game_state.lock_file(ctx.data_dir, ctx.spec), self.lock)

    def test_the_lock_is_not_looked_for_by_the_folder_s_name(self):
        """The fault itself: this folder's name is no game's, so naming the game by it loses the game."""
        self.assertIsNone(games.spec_for_data_dir(self.profile))
        self.assertEqual(game_state.lock_file(self.profile, games.HWDE), self.lock)

    def test_the_restore_plan_names_the_save_of_that_profile(self):
        """The second half of the same fault: Saves asked the environment again for the target, instead of the profile
        its own context had already resolved. The window runs the job once, so both answers agree there -- but a caller
        that resolved the profile any other way (this test, a validation, MNG_HOME) got a plan over the default folder
        while the backup came from the profile in use."""
        ctx = self.ctx()
        backup = Path(tab_saves.backup(ctx, 'profile', label='control')['backup']['path'])
        plan = tab_saves.plan(ctx, str(backup))
        self.assertEqual(Path(plan['target']), self.profile / 'save')

    def test_the_restore_writes_into_that_profile_and_not_into_the_default_folder(self):
        ctx = self.ctx()
        backup = Path(tab_saves.backup(ctx, 'profile', label='control')['backup']['path'])
        (self.profile / 'save/slot0.dat').write_bytes(b'lost')
        plan = tab_saves.plan(ctx, str(backup))
        tab_saves.restore(ctx, str(backup), plan['plan_id'])
        self.assertEqual((self.profile / 'save/slot0.dat').read_bytes(), b'progress')
        default = self.home / 'Library/Application Support/Hyrule Warriors Definitive Edition/save'
        self.assertEqual(sorted(p.name for p in default.iterdir()), [], 'the restore touched the default folder')

    def test_restoring_that_profile_is_refused_while_the_game_holds_its_lock(self):
        ctx = self.ctx()
        backup = Path(tab_saves.backup(ctx, 'profile', label='control')['backup']['path'])
        code = ('import fcntl, sys\n'
                f'fd = open({str(self.lock)!r}, "r+")\n'
                'fcntl.flock(fd, fcntl.LOCK_EX)\n'
                'sys.stdout.write("held\\n"); sys.stdout.flush()\n'
                'sys.stdin.readline()\n')
        child = subprocess.Popen([sys.executable, '-c', code], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(child.stdout.readline().strip(), 'held')
            self.assertTrue(tab_saves.running(ctx), 'the page does not see the lock of the profile in use')
            plan = tab_saves.plan(ctx, str(backup))
            with self.assertRaises(Exception) as caught:
                tab_saves.restore(ctx, str(backup), plan['plan_id'])
            self.assertIn('running', str(caught.exception).lower())
        finally:
            if child.poll() is None:
                child.stdin.write('go\n'); child.stdin.flush(); child.wait(timeout=10)
            for pipe in (child.stdin, child.stdout):
                try: pipe.close()
                except OSError: pass
        # and with the lock let go, the same restore goes through: the refusal is the lock, not this profile
        self.assertFalse(tab_saves.running(ctx))
        plan = tab_saves.plan(ctx, str(backup))
        tab_saves.restore(ctx, str(backup), plan['plan_id'])
        self.assertEqual((self.profile / 'save/slot0.dat').read_bytes(), b'progress')

    def test_the_variable_the_entry_names_is_the_one_the_launcher_reads(self):
        self.assertEqual(games.HWDE.profile_env, 'DM_HWDE_PROFILE')
        self.assertEqual(saves.PROFILE_ENV['hwde'], games.HWDE.profile_env)
        self.assertIn('getenv("DM_HWDE_PROFILE")', LAUNCHER.read_text())

    def test_a_convention_game_is_not_moved_by_its_own_variable(self):
        """Their variable names the profile folder, not the data folder, so data_dir must ignore it."""
        self.assertEqual(games.data_dir(games.TOTK, '/home', {'TOTK_PROFILE_DIR': '/elsewhere'}),
                         Path('/home/Library/Application Support/MacNativeGames/TOTK'))


class TheStoragePage(unittest.TestCase):
    """The build's work folder, and no cache row: the cache is inside the signed app."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.home = self.tmp / 'home'
        self.work = self.tmp / 'work'
        (self.work / 'build').mkdir(parents=True)
        self.app = self.tmp / 'Hyrule Warriors Definitive Edition.app'
        (self.app / 'Contents/Resources/game/shader-cache').mkdir(parents=True)
        (self.app / 'Contents/Resources/game/shader-cache/b-0.metallib').write_bytes(b'\0' * 32)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': 'org.macnativegames.hwde', 'MNGWorkFolder': str(self.work)}))
        (self.home / 'Library/Application Support/Hyrule Warriors Definitive Edition/save').mkdir(parents=True)
        self.ctx = tabs.context(self.app, self.home)

    def test_the_page_shows_the_work_folder_the_app_recorded(self):
        state = tab_storage.state(self.ctx)
        rows = {row['id']: row for row in state['folders']}
        self.assertEqual(list(rows), ['work'])
        self.assertEqual(Path(rows['work']['path']).resolve(), self.work.resolve())
        self.assertEqual(rows['work']['kind'], 'recorded')

    def test_the_build_records_that_folder(self):
        """Without this the page would show a folder beside the app that no build of this game ever wrote.

        Read from the syntax tree, not as a substring: the first version of this test passed with the line
        commented out or left dead, which is the shape of mistake it exists to catch (review, 2026-12-03).
        What it cannot reach is the written file -- that is measured by hand on a real build, and the app
        built on 2026-12-03 carried MNGWorkFolder = its work folder (game-facts.md, S10)."""
        import ast
        written = [node for node in ast.walk(ast.parse(BUILD.read_text()))
                   if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute)
                   and node.func.attr == 'dump' and isinstance(node.func.value, ast.Name)
                   and node.func.value.id == 'plistlib']
        self.assertTrue(written, 'the build writes no property list through plistlib.dump')
        keys = [ast.unparse(key) for call in written for argument in call.args
                if isinstance(argument, ast.Dict) for key in argument.keys if key is not None]
        self.assertIn("'MNGWorkFolder'", keys, 'the written Info.plist has no MNGWorkFolder key')
        values = {ast.unparse(key): ast.unparse(value) for call in written for argument in call.args
                  if isinstance(argument, ast.Dict) for key, value in zip(argument.keys, argument.values)
                  if key is not None}
        self.assertEqual(values["'MNGWorkFolder'"], 'str(build.parent.resolve())')

    def test_no_cache_row_is_offered_at_all(self):
        self.assertIsNone(storage.shader_dir(games.HWDE, self.home, {}))
        self.assertNotIn('shader', [row['id'] for row in tab_storage.state(self.ctx)['folders']])
        self.assertEqual(tab_storage.folders(self.ctx), ('work',))

    def test_the_page_says_why_there_is_no_cache(self):
        """MNG_LANG is pinned: the page answers in Chinese when it starts with zh (tabs.t), so without this the
        test would fail on a Chinese Mac with nothing wrong in the code (review, 2026-12-03)."""
        with unittest.mock.patch.dict(os.environ, {'MNG_LANG': 'en'}, clear=False):
            self.assertIn('inside the app', tab_storage.state(self.ctx)['note'])

    def test_asking_for_the_cache_by_name_says_why_instead_of_breaking(self):
        with self.assertRaises(Exception) as caught:
            tab_storage.folder_view(self.ctx, 'shader')
        self.assertIn('inside the app', str(caught.exception))

    def test_a_path_inside_the_app_is_refused_by_the_model_too(self):
        """Belt and braces: even handed the packaged cache, the model refuses it, because the app is protected --
        removing a file inside the bundle breaks the signature and the app stops opening. The reason read here is
        whichever rule fires first (under /var, where a test's folder lives, 'system' comes before 'protected'),
        so this asserts the refusal and the rule that makes it one: the app is in the protected set."""
        packaged = self.app / 'Contents/Resources/game/shader-cache'
        guarded = tab_storage.protected(self.ctx)
        self.assertIn(self.app.resolve(), [Path(p).resolve() for p in guarded if p])
        self.assertIsNotNone(storage.refuse_reason(packaged, self.home, guarded))
        # and the rule really is the app. Under /var, where a test's folders live, 'system' fires first, so the
        # assertion above still passes with ctx.app taken out of the guarded set (review, 2026-12-03). With that
        # earlier rule out of the way the answer has to be 'protected', and has to stop being it when the app is
        # no longer guarded -- which is the line of tab_storage.protected this control is about.
        with unittest.mock.patch.object(storage, 'SYSTEM', set()):
            self.assertEqual(storage.refuse_reason(packaged, self.home, guarded), 'protected')
            self.assertNotEqual(storage.refuse_reason(packaged, self.home,
                                                      [p for p in guarded if Path(p) != self.app]), 'protected')

    def test_the_cache_the_launcher_uses_is_the_packaged_one(self):
        launcher = LAUNCHER.read_text()
        self.assertIn('join(msl, sizeof msl, game, "shader-cache");', launcher)
        self.assertIn('setenv("DM_MSL_DIR", msl, 1);', launcher)
        self.assertNotIn('TOTK_SHADER_CACHE', launcher)
        self.assertNotIn('hwde', storage.SHADER_ENV)

    def test_the_other_games_still_get_their_cache_row(self):
        self.assertEqual(storage.shader_dir(games.TOTK, '/home', {}),
                         Path('/home/Library/Application Support/MacNativeGames/TOTK/shader-cache'))


class TheStoragePageWithTheGameOpen(TheRunningGameRefusal):
    """What the Caches page does while the game holds its lock, and what it lists when the cache ships inside
    the app. Both were wrong and neither had a control (review, 2026-12-03):

    - `uninstall_plan` handed `shader_folder(ctx)`, which is None for this game, to a model that does
      `Path(shader_folder).is_dir()`: the page's "what will be deleted?" raised TypeError.
    - `slot_taken` opened `<folder>/game-slot/lock`, a file this game never makes, so with the game open the
      page would clean or move the work folder and uninstall the app and the data.

    It reuses the fixture above, so the lock held here is the real one, held by another process."""

    def test_the_question_about_uninstalling_answers_at_all(self):
        plan = tab_storage.uninstall_plan(self.ctx, False)
        self.assertIn('app', [row['id'] for row in plan['items']])

    def test_no_cache_row_is_offered_for_deletion_because_it_is_inside_the_app(self):
        plan = tab_storage.uninstall_plan(self.ctx, False)
        self.assertNotIn('shader', [row['id'] for row in plan['items']])

    def test_the_page_sees_the_lock_the_launcher_holds(self):
        self.assertFalse(tab_storage.slot_taken(self.ctx))
        self.holding()
        self.assertTrue(tab_storage.slot_taken(self.ctx), 'the Caches page does not see the lock of this game')
        self.assertEqual(tab_storage.busy_reason(self.ctx, 'work'), 'running')

    def test_cleaning_and_uninstalling_are_refused_while_it_runs(self):
        """Moving is left out on purpose: the model judges the destination before the lock, and every folder a
        test can make is under /var, which it refuses as a system folder — so a move here would be measuring
        the destination rules, not the lock. The lock itself is measured above, through busy_reason('work'),
        which is what moving asks."""
        work, _ = tab_storage.work_folder(self.ctx)
        work.mkdir(parents=True, exist_ok=True)
        (work / 'something').write_bytes(b'x')
        self.holding()
        for what in (lambda: tab_storage.clean(self.ctx, 'work'),
                     lambda: tab_storage.uninstall(self.ctx, False, True)):
            with self.assertRaises(Exception) as caught:
                what()
            self.assertIn('running', str(caught.exception).lower())

    def test_the_model_itself_calls_this_game_running_on_the_lock_alone(self):
        """game_running asked for a holder file beside the lock as well, which this game's launcher never
        writes, so it answered 'not running' with the game open; only the Saves page's second reading saved
        it. The page's promise must not rest on that redundancy."""
        self.holding()
        self.assertTrue(game_state.game_running(self.ctx.data_dir, self.ctx.spec))


if __name__ == '__main__':
    unittest.main()
