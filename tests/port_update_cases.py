"""The express update of a ported game, for the tests of its build (tests/test_<game>_build.py): the installed app made
again from its work folder, without the game files.

User 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用". Until 2026-12-23 fifteen ports had no update: new code reached
their players only when they dropped the game files into MNG Launcher again. An update is the full build with nothing to
read from the game files: every step that needs them must find its result in the work folder and check it against the
game's pins, and stop before it clears anything when it does not.

A test file mixes UpdateCases into its class of stand-ins for every tool (the setUp and fake_run its Steps use too, which
note each step's name and command in self.calls) and says what differs between the games."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import types
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import update_runtime  # noqa: E402
from tools import first_start  # noqa: E402
from tools.port_app import bundle  # noqa: E402


class UpdateCases:
    GAME = ''                # update_runtime.py's name of the game, and the version it says of the app
    VERSION = ''
    STEPS = ('shader-tools', 'prepare', 'runtime', 'app')   # what an update runs, in order
    NEEDED = ()              # files of the work folder without which an update is not offered
    PINNED = ()              # the ones of them whose content the update checks before it does anything
    IMAGE = ''               # the RomFS image: nobody can make it again without the game files
    REWRITTEN = ''           # a rewritten module, and the step that makes it again
    REWRITE = 'rewrite'
    BEFORE = 0               # how many of STEPS come before that one
    FAILING = ''             # the step that fails in the test of one that does, else the last
    FAILED = r'(?m)^ERROR: app failed'   # and the line it ends with

    # --- what a test file may say in its own way -------------------------------------------------------------------------

    def full_build(self):
        return self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)

    def game_files(self):
        return self.game, self.update, self.keys

    def step_names(self):
        return [call[0] for call in self.calls]

    def step_words(self):
        return [str(word) for call in self.calls for word in call[1]]

    def forget(self):
        self.calls.clear()
        self.build.bundle.register.reset_mock()

    def fail_at(self, step):
        self.fail = step

    def new_rewriter(self):
        """A rewriter that makes other code: what the work folder holds is no longer the pinned rewrite."""
        (self.work / self.REWRITTEN).write_bytes(b'by the rewriter before')

    def check_registered(self):
        self.build.bundle.register.assert_called_once_with(self.out.resolve())

    def check_signature(self):
        shown = subprocess.run(['codesign', '-d', '-r-', str(self.out)], capture_output=True, text=True)
        self.assertIn(f'designated => identifier "{self.build.BUNDLE_ID}"', shown.stdout + shown.stderr)

    # --- an installed app and its update --------------------------------------------------------------------------------

    def installed(self):
        """What a full build leaves on a player's Mac: the app and its work folder, and no game files."""
        code, text = self.full_build()
        self.assertEqual(code, 0, text)
        for path in self.game_files():
            path.unlink()
        self.before = self.out / 'Contents/old'
        self.before.write_text('the app before the update')
        self.forget()

    def run_update(self, app):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main(['--update-app', str(app), str(self.work)])
        return code, text.getvalue()

    def make_again(self):
        return self.run_update(self.out)

    def partial(self):
        return self.out.with_name(self.out.name + '.partial')

    def as_it_was(self):
        """Nothing was packed, and nothing deleted that cannot be made again."""
        self.assertTrue(self.before.is_file(), 'the installed app is as it was')
        self.assertTrue((self.work / self.IMAGE).is_file(), 'the RomFS image is still there')
        self.assertNotIn(self.STEPS[-1], self.step_names())

    def test_an_update_makes_the_app_again_without_the_game_files(self):
        self.installed()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names(), list(self.STEPS))
        for gone in (*map(str, self.game_files()), 'None'):
            self.assertEqual([word for word in self.step_words() if gone in word], [], gone)
        self.assertFalse(self.before.exists())
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual((info['MNGWorkFolder'], info['MNGSourceRepo']), (str(self.work.resolve()), str(ROOT)))
        self.check_signature()
        self.assertFalse(self.partial().exists())
        self.check_registered()
        self.assertIn(f'Built: {self.out.resolve()}', text)

    def test_update_runtime_plans_it_and_runs_it(self):
        self.installed()
        answer = update_runtime.plan(self.out)
        self.assertEqual((answer['kind'], answer['game'], answer['version'], answer['work']),
                         ('express', self.GAME, self.VERSION, str(self.work.resolve())), answer)
        with mock.patch.object(update_runtime, 'standalone_module', return_value=self.build), \
                contextlib.redirect_stdout(io.StringIO()):
            update_runtime.main([str(self.out)])
        self.assertEqual(self.step_names(), list(self.STEPS))

    def test_each_part_of_the_work_folder_is_needed(self):
        self.installed()
        self.assertEqual(self.build.blocker(self.out, self.work), '')
        self.assertTrue(self.NEEDED)
        for name in self.NEEDED:
            aside = self.tmp / 'aside'
            (self.work / name).rename(aside)
            self.assertIn('a full build is required', self.build.blocker(self.out, self.work), name)
            self.assertEqual(update_runtime.plan(self.out)['kind'], 'full', name)
            code, text = self.make_again()
            self.assertEqual(code, 1, name)
            self.assertRegex(text, r'ERROR: .*a full build is required')
            aside.rename(self.work / name)
        self.assertEqual(self.step_names(), [])
        self.as_it_was()

    def test_data_that_is_not_the_pinned_one_stops_it_before_anything_is_cleared(self):
        self.installed()
        self.assertTrue(self.PINNED)
        for name in self.PINNED:
            path = self.work / name
            data = path.read_bytes()
            path.write_bytes(b'{}')
            code, text = self.make_again()
            self.assertEqual(code, 1, name)
            self.assertRegex(text, r'ERROR: (\w+\.py stopped: )?the work folder has no verified .*: a full build is required', name)
            self.as_it_was()
            self.assertEqual(path.read_bytes(), b'{}', name)
            path.write_bytes(data)
        code, text = self.make_again()
        self.assertEqual(code, 0, text)

    def test_a_new_rewriter_rewrites_the_code_the_work_folder_holds(self):
        self.installed()
        self.new_rewriter()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        names, first, rest = self.step_names(), list(self.STEPS[:self.BEFORE]), list(self.STEPS[self.BEFORE:])
        self.assertEqual((names[:self.BEFORE], names[self.BEFORE], names[-len(rest):]), (first, self.REWRITE, rest))

    def test_a_step_that_fails_leaves_the_app_and_says_so(self):
        self.installed()
        self.fail_at(self.FAILING or self.STEPS[-1])
        code, text = self.make_again()
        self.assertEqual(code, 1)
        self.assertRegex(text, self.FAILED)
        self.assertTrue(self.before.is_file())
        self.assertFalse(self.partial().exists())

    def test_an_app_that_does_not_start_is_not_left_there(self):
        """The packaging starts what it made once, in its place, only to check it (tools/first_start.py): macOS reads all of a
        new app then, not when the player opens it, and one that does not start goes out again, with its words."""
        with mock.patch.object(first_start, 'ask_launcher', return_value='no game data') as asked:
            code, text = self.full_build()
        self.assertEqual((code, asked.call_args_list), (1, [mock.call(self.out.resolve())]), text)
        self.assertRegex(text, r'(?m)^ERROR: .*the app does not start: no game data')
        self.assertFalse(self.out.exists())
        self.installed()
        with mock.patch.object(first_start, 'ask_launcher', return_value='no game data') as asked:
            code, text = self.make_again()
        self.assertEqual((code, asked.call_args_list), (1, [mock.call(self.out.resolve())]), text)
        self.assertRegex(text, r'(?m)^ERROR: .*the new app does not start \(no game data\); the previous app was put back')
        self.assertTrue(self.before.is_file(), 'the installed app is as it was')
        self.assertFalse(self.partial().exists())

    def test_another_app_and_one_without_an_info_plist_are_refused(self):
        self.installed()
        plist = self.out / 'Contents/Info.plist'
        plist.write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.kirby'}))
        self.assertRegex(self.build.blocker(self.out, self.work), 'not .* app MNG Launcher built: a full build is required')
        plist.unlink()
        self.assertIn('no readable Info.plist', self.build.blocker(self.out, self.work))
        self.assertEqual(self.make_again()[0], 1)
        self.as_it_was()


class ScriptCases(UpdateCases):
    """UpdateCases for a game whose build.py runs a one-command script (games/<game>/scripts/build_<game>.py). Here the
    script runs in this process: its own steps, with stand-ins for the tools they start (tool(name, words), the name its
    log's) and pins of made-up files. Its messages come through as tools/port_app/adapter.relay passes them on."""
    SCRIPT = ''              # the script, from the repository
    ERROR = 'BuildError'     # the class of its own failures
    STEPS = ('sources', 'pip', 'runtime', 'launcher', 'sign-app')
    REWRITE = 'rewrite-main'
    BEFORE = 2
    FAILING = 'runtime'      # the new code does not compile
    FAILED = r'(?m)^ERROR: \w+\.py stopped: runtime failed'
    SHARED_FONTS = ('nintendo_udsg-r_std_003', 'nintendo_udsg-r_org_zh-cn_003', 'nintendo_udsg-r_ext_zh-cn_003',
                    'nintendo_udjxh-db_zh-tw_003', 'nintendo_udsg-r_ko_003', 'nintendo_ext_003')

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)   # rm of a replaced app may still run there
        home = mock.patch.dict(os.environ, HOME=str(self.tmp / 'home'))   # the player's own notes are read from there
        home.start()
        self.addCleanup(home.stop)
        self.build = self.load(f'games/{self.GAME}/build.py', f'{self.GAME}_update_build')
        self.script = self.load(self.SCRIPT, f'{self.GAME}_update_script')
        self.game, self.update, self.keys = self.tmp / 'base.nsp', self.tmp / 'update.nsp', self.tmp / 'the keys'
        for path in (self.game, self.update, self.keys):
            path.write_bytes(b'PFS0' + path.name.encode())
        self.fonts, self.work = self.tmp / 'given-fonts', self.tmp / 'work'
        self.out = self.tmp / f'apps/{self.build.APP_NAME}.app'
        self.write_fonts(self.fonts)
        self.calls, self.started, self.failing, self.registered = [], [], None, []
        self.patch(self.build.adapter, 'relay', self.relay)
        self.patch(self.script, 'run', self.run_tool)
        self.patch(self.script, 'subprocess', types.SimpleNamespace(**{**vars(subprocess), 'run': self.run_program}))
        space = types.SimpleNamespace(free=1 << 40)   # whatever this Mac has
        self.patch(self.script, 'shutil', types.SimpleNamespace(**{**vars(shutil), 'disk_usage': lambda path: space}))
        self.patch(bundle, 'register', lambda app: self.registered.append(str(app)))
        self.patch(bundle, 'remove_in_background', shutil.rmtree)
        self.stand_ins()

    def load(self, path, name):
        spec = importlib.util.spec_from_file_location(name, ROOT / path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def patch(self, thing, name, value):
        patcher = mock.patch.object(thing, name, value)
        patcher.start()
        self.addCleanup(patcher.stop)

    # --- the game's own part ---------------------------------------------------------------------------------------------

    def stand_ins(self):
        """What else of the script is a stand-in: its pins, and what it takes from the network."""
        raise NotImplementedError

    def tool(self, name, words):
        """What the tool with this log leaves in the work folder; returns what it prints, when the script reads that."""
        raise NotImplementedError

    def ran_from(self):
        """Where the script runs from."""
        return ROOT / self.SCRIPT

    # --- the script and its tools ----------------------------------------------------------------------------------------

    def relay(self, cmd, **_):
        """adapter.relay without the process: the script's arguments, and its error as MNG Launcher gets it."""
        cmd = [str(c) for c in cmd]
        self.assertEqual(cmd[1], str(self.ran_from()))
        try:
            self.script.main(cmd[2:])
        except getattr(self.script, self.ERROR) as error:
            raise ValueError(f'{Path(cmd[1]).name} stopped: {error}') from None

    def run_tool(self, cmd, log, *_, **__):
        """The script's run(): codesign runs, every other tool is the game's stand-in."""
        words, name = [str(c) for c in cmd], Path(log).stem
        self.calls.append((name, words))
        if name == self.failing:
            raise getattr(self.script, self.ERROR)(f'{name} failed (exit 1); full output: {log}\nthe tool said why')
        if Path(words[0]).name == 'codesign':
            subprocess.run(words, check=True, capture_output=True)
        else:
            said = (self.tool(name, words) or '').encode()
            if Path(log).is_absolute():   # a script without a log of its own is given the step's words there (Persona 5 Royal)
                self.write(Path(log), said)

    def run_program(self, cmd, *args, **options):
        """The script's subprocess.run: codesign, ps and cp run, a new Python environment is a folder with a program."""
        words = [str(c) for c in cmd]
        self.started.append(words)
        if Path(words[0]).name in ('codesign', 'ps', 'cp'):
            return subprocess.run(cmd, *args, **options)
        elif words[1:3] == ['-m', 'venv']:
            self.environment(Path(words[-1]))
        return subprocess.CompletedProcess(words, 0, '', '')

    @staticmethod
    def after(words, name):
        return Path(words[words.index(name) + 1])

    @staticmethod
    def write(path, data):
        assert path.is_absolute(), f'"{path}" would be left in the folder the tests run in'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    @staticmethod
    def program(path):
        """A program codesign takes."""
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile('/usr/bin/true', path)
        path.chmod(0o755)

    def environment(self, venv):
        """What `python -m venv` leaves: a Python and its pip. One without pip is made again (tools/work_env.py)."""
        self.program(venv / 'bin/python')
        self.write(venv / 'lib/python3.14/site-packages/pip/__main__.py', b'')

    def write_fonts(self, folder):
        rows = []
        for kind, name in enumerate(self.SHARED_FONTS):
            data = b'\x18\x02\x9a\x7f' + name.encode()
            self.write(folder / f'{kind}-{name}.bfttf', data)
            rows.append({'type': kind, 'name': name, 'sha256': hashlib.sha256(data).hexdigest(), 'bfttf_bytes': len(data),
                         'font_bytes': len(data) - 8})
        self.write(folder / 'manifest.json', json.dumps({'status': 'pass', 'fonts': rows}).encode())

    # --- UpdateCases' hooks -----------------------------------------------------------------------------------------------

    def run_build(self, *extra, base=None):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(a) for a in (base or self.game, '-k', self.keys, *extra)])
        return code, text.getvalue()

    def fail_at(self, step):
        self.failing = step

    def check_registered(self):
        self.assertEqual(self.registered, [str(self.out.resolve())])

    def forget(self):
        self.calls.clear()
        self.registered.clear()
