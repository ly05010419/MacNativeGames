"""tools/builder_jobs/old_sources.py: the codes MNG Launcher unpacked or downloaded that no game was made with go after a
build, and nothing a game or a running job still needs does. tools/builder_jobs/ready.py, what a downloaded code is asked
before it is used."""
import fcntl
import json
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools import prebuilt  # noqa: E402
from tools.builder_jobs import installed, old_sources, ready  # noqa: E402

CARRIED, FIRST, SECOND, THIRD, NEWEST = (digit * 64 for digit in '01234')


class Codes(unittest.TestCase):
    """A Mac with a Launcher that carries CARRIED (code 1) and codes 0, 2, 3 and 4 beside it; jobs run from THIRD (3)."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(os.path.realpath(folder.name))
        self.builder, self.sources = self.root / 'Builder', self.root / 'Builder/sources'
        for name, number in ((CARRIED, 1), (FIRST, None), (SECOND, 2), (THIRD, 3), (NEWEST, 4)):
            self.code(name, number)
        launcher = self.app('MNG Launcher', MNGSourceArchiveSHA256=CARRIED)
        self.known = []
        for patch in (mock.patch.multiple(installed, BUILDER=self.builder, known_apps=lambda: [str(a) for a in self.known],
                                          removed_apps=lambda *a: [], registered=lambda ids: []),
                      mock.patch.dict(os.environ, MNG_LAUNCHER_APP=str(launcher))):
            patch.start()
            self.addCleanup(patch.stop)
        self.source = self.sources / THIRD

    def code(self, name, number):
        folder = self.sources / name
        (folder / 'tools').mkdir(parents=True)
        (folder / '.ready').write_text(name + '\n')
        if number is not None:   # a code from before 2026-12-22 does not say its number
            (folder / '.mng-code.json').write_text(json.dumps({'schema': 1, 'commit': name[:40], 'number': number, 'games': {}}))

    def app(self, name, folder=None, **info):
        app = (folder or self.root / 'apps') / f'{name}.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
        return app

    def game(self, name, made_with, **info):
        self.known.append(self.app(name, MNGSourceRepo=str(self.sources / made_with), **info))
        return self.known[-1]

    def here(self):
        return ''.join(p.name[0] for p in sorted(self.sources.iterdir()) if p.is_dir() and not p.name.startswith('.'))

    def test_what_no_game_was_made_with_goes(self):
        self.game('Zelda', SECOND)
        self.assertEqual(old_sources.tidy(self.source), [FIRST])
        self.assertEqual(self.here(), '0234')   # carried; the game's; the one running; a newer one
        self.assertEqual(list(self.sources.glob('.old-*')), [])
        self.assertEqual(old_sources.tidy(self.source), [])

    def test_without_games_the_carried_the_running_and_newer_ones_stay(self):
        self.assertEqual(old_sources.tidy(self.source), [FIRST, SECOND])
        self.assertEqual(self.here(), '034')

    def test_the_code_a_game_keeps_its_contribution_file_in_stays(self):
        self.game('Zelda', SECOND, MNGContributionFolder=str(self.sources / FIRST / 'shader-list-contribution'))
        self.assertEqual(old_sources.tidy(self.source), [])

    def test_the_code_of_a_game_taken_off_the_list_or_only_known_to_macos_stays(self):
        off = self.app('Off', MNGSourceRepo=str(self.sources / FIRST))
        found = self.app('Found', MNGSourceRepo=str(self.sources / SECOND))
        with mock.patch.multiple(installed, removed_apps=lambda: [str(off)], registered=lambda ids: [str(found), '/nowhere/A.app']):
            self.assertEqual(old_sources.tidy(self.source), [])

    def test_a_game_on_a_disk_that_is_away_is_remembered(self):
        away = self.game('Away', FIRST)
        info = plistlib.loads((away / 'Contents/Info.plist').read_bytes())
        shutil.rmtree(away)
        with mock.patch.object(installed, 'disk_connected', return_value=False):
            self.assertEqual(old_sources.tidy(self.source), [])   # nobody wrote down what it was made with: nothing goes
            self.assertEqual(self.here(), '01234')
            old_sources.note({str(away): info}, self.source)      # as the list of games does
            self.assertEqual(old_sources.tidy(self.source), [SECOND])
            self.assertEqual(self.here(), '0134')
        # its disk is back and the game is not on it: it was deleted
        self.assertEqual(old_sources.tidy(self.source), [FIRST])
        old_sources.note({}, self.source)
        self.assertEqual(json.loads((self.sources / 'used.json').read_text()), {'apps': {}})

    def test_the_list_of_games_writes_the_codes_down(self):
        game = self.app('Zelda', CFBundleIdentifier='org.macnativegames.totk', MNGSourceRepo=str(self.sources / SECOND))
        with mock.patch.object(old_sources, 'codes', return_value=self.sources), mock.patch.multiple(
                installed, known_apps=lambda *a: [str(game)], neighbours=lambda paths: [], remember=lambda *a: None,
                plan=lambda app, python: {'game': 'totk', 'kind': 'express'}):
            installed.apps(known_file=self.root / 'known.json')
        self.assertEqual(json.loads((self.sources / 'used.json').read_text()), {'apps': {str(game): [SECOND]}})

    def test_a_code_a_job_runs_from_stays(self):
        with (self.sources / FIRST / '.ready').open() as held:
            fcntl.flock(held, fcntl.LOCK_SH)   # code_updates.hold
            self.assertEqual(old_sources.tidy(self.source), [SECOND])
        self.assertEqual(old_sources.tidy(self.source), [FIRST])

    def test_nothing_goes_while_code_is_downloaded_or_unpacked(self):
        for name in ('.code.lock', '.install.lock'):
            with self.subTest(name), (self.sources / name).open('a') as held:
                fcntl.flock(held, fcntl.LOCK_EX)
                self.assertEqual(old_sources.tidy(self.source), [])
        self.assertEqual(self.here(), '01234')

    def test_what_was_left_half_made_goes_after_a_day(self):
        for name in ('.source-1', '.old-' + FIRST + '.7', f'.old-{SECOND}.{os.getpid() + 1}'):
            (self.sources / name / 'tools').mkdir(parents=True)
        self.assertEqual(old_sources.tidy(self.source), [FIRST, SECOND])   # the leftovers and the codes that came back since
        self.assertEqual([p.name for p in self.sources.glob('.*-*') if p.is_dir()], ['.source-1'])   # someone may be at it
        old_sources.tidy(self.source, now=(self.sources / '.source-1').stat().st_mtime + 86401)
        self.assertEqual([p.name for p in self.sources.glob('.*-*') if p.is_dir()], [])

    def test_anything_else_in_the_folder_is_left_alone(self):
        (self.sources / 'mine').mkdir()
        (self.sources / ('f' * 64)).symlink_to(self.root)
        old_sources.tidy(self.source)
        self.assertTrue((self.sources / 'mine').is_dir())
        self.assertTrue((self.sources / ('f' * 64)).is_symlink())

    def test_a_checkout_tidies_nothing(self):
        checkout = self.root / 'MacNativeGames'
        shutil.copytree(self.source, checkout)
        self.assertEqual(old_sources.tidy(checkout), [])
        self.assertFalse(old_sources.start(popen=self.fail, source=checkout))
        with mock.patch.dict(os.environ, MNG_LAUNCHER_APP=str(self.root)):   # a job nobody knows the Launcher of
            self.assertEqual(old_sources.tidy(self.source), [])
        self.assertEqual(self.here(), '01234')

    def test_a_build_starts_it_and_does_not_wait(self):
        asked = []
        self.assertTrue(old_sources.start(popen=lambda cmd, **how: asked.append((cmd, how)), source=self.source))
        (cmd, how), = asked
        self.assertEqual(cmd[-2:], ['tools.builder_jobs', 'tidy'])
        self.assertTrue(how['start_new_session'])
        self.assertEqual((how['cwd'], how['env']['PYTHONPATH']), (self.source, str(self.source)))

    def test_the_command(self):
        """The real one, with a home folder of its own: it finds the codes by where it runs."""
        home = self.root / 'home'
        sources = home / 'Library/Application Support/MacNativeGames/Builder/sources'
        shutil.copytree(self.sources, sources)
        shutil.copytree(ROOT / 'tools', sources / THIRD / 'tools', dirs_exist_ok=True, ignore=shutil.ignore_patterns('__pycache__', 'prebuilt'))
        (sources / THIRD / 'build_app.py').write_text('APPS = {}\n')
        env = {**os.environ, 'HOME': str(home), 'PYTHONPATH': str(sources / THIRD), 'PYTHONDONTWRITEBYTECODE': '1'}
        done = subprocess.run([sys.executable, '-B', '-m', 'tools.builder_jobs', 'tidy'], cwd=sources / THIRD, env=env,
                              capture_output=True, text=True, timeout=60)
        self.assertEqual((done.returncode, done.stderr), (0, ''))
        self.assertEqual(json.loads(done.stdout), {'removed': [FIRST, SECOND]})


class Contributions(unittest.TestCase):
    """The contribution file of a game made before 2026-12-22 was in the folder of the code; it comes out with an update."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.old, self.new = Path(folder.name, 'code/shader-list-contribution'), Path(folder.name, 'stays/shader-list-contribution')
        self.old.mkdir(parents=True)

    def put(self, folder, name, text, at):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / name).write_text(text)
        os.utime(folder / name, (at, at))

    def test_the_answer_and_the_rows_come_along(self):
        self.put(self.old, '.shader-list-contribution-oot.txt.upload', 'off\n', 100)
        self.put(self.old, 'shader-list-contribution-oot.txt', 'rows\n', 100)
        self.put(self.old, 'notes.txt', 'mine', 100)
        old_sources.bring(self.old, self.new)
        self.assertEqual(sorted(p.name for p in self.new.iterdir()), ['.shader-list-contribution-oot.txt.upload', 'shader-list-contribution-oot.txt'])
        self.assertEqual((self.new / '.shader-list-contribution-oot.txt.upload').read_text(), 'off\n')

    def test_the_later_of_two_stays(self):
        """Zelda moved first, with Metroid's file as it was then. Metroid's player changed the answer before it moved too."""
        self.put(self.old, '.shader-list-contribution-oot.txt.upload', 'auto\n', 100)
        self.put(self.old, '.shader-list-contribution-dread.txt.upload', 'auto\n', 100)
        old_sources.bring(self.old, self.new)
        self.put(self.new, '.shader-list-contribution-oot.txt.upload', 'off\n', 200)
        self.put(self.old, '.shader-list-contribution-dread.txt.upload', 'off\n', 300)
        old_sources.bring(self.old, self.new)
        self.assertEqual([p.read_text() for p in sorted(self.new.iterdir())], ['off\n', 'off\n'])

    def test_nothing_to_bring_is_no_error(self):
        for old, new in ((None, self.new), (self.old, None), (self.old, self.old), (self.old / 'gone', self.new)):
            with self.subTest(old=old, new=new), mock.patch('sys.stderr'):
                old_sources.bring(old, new)
        self.assertIsNone(old_sources.contributions(self.old / 'No.app'))

    def test_an_update_through_the_launcher_names_the_folder_that_stays(self):
        import update_runtime
        app = self.old.parent / 'Zelda.app'
        (app / 'Contents').mkdir(parents=True)
        plist = app / 'Contents/Info.plist'
        for before, folder, after in ((str(self.old), str(self.new), str(self.new)), (str(self.old), None, str(self.old)), (None, str(self.new), None)):
            plist.write_bytes(plistlib.dumps({'CFBundleName': 'Zelda', **({'MNGContributionFolder': before} if before else {})}))
            with self.subTest(before=before, folder=folder), mock.patch.dict(os.environ):
                os.environ.pop('MNG_CONTRIB_FOLDER', None)
                if folder:
                    os.environ['MNG_CONTRIB_FOLDER'] = folder
                update_runtime.record_commit(app, self.old.parent / 'work')
                said = old_sources.contributions(app)
            self.assertEqual(said and str(said), after)


class Ready(unittest.TestCase):
    def test_this_code_runs_with_the_python_that_runs_it(self):
        done = subprocess.run([sys.executable, '-B', '-m', 'tools.builder_jobs', 'ready'], cwd=ROOT, capture_output=True, text=True,
                              env={**os.environ, 'PYTHONPATH': str(ROOT)}, timeout=120)
        self.assertEqual(done.returncode, 0, done.stderr)
        said = json.loads(done.stdout.splitlines()[-1])['ready']
        if (ROOT / '.git').exists():
            head = subprocess.run(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
            self.assertEqual(said, head[:7])

    def test_it_reads_every_module_the_jobs_use(self):
        names = ready.modules()
        self.assertLessEqual({'tools.builder_jobs.build_job', 'tools.builder_jobs.installed', 'tools.builder.saves', 'update_runtime'}, set(names))
        self.assertNotIn('tools.builder.icons_generate', names)

    def test_a_downloaded_code_says_its_whole_commit_and_needs_its_programs(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder)
            (source / '.mng-source-commit').write_text('a' * 40 + '\n')
            self.assertEqual(ready.ready(source), 'a' * 40)
            (source / prebuilt.FOLDER).mkdir()
            with mock.patch.object(prebuilt, 'program', side_effect=lambda source, name: None if name == 'spirv-cross' else source / name), \
                    self.assertRaisesRegex(ready.NotReady, 'spirv-cross'):
                ready.ready(source)
            with mock.patch.object(prebuilt, 'program', side_effect=lambda source, name: source / name):
                self.assertEqual(ready.ready(source), 'a' * 40)


if __name__ == '__main__':
    unittest.main()
