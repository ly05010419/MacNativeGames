"""OoT Character Select installed from the game's 模型选择 page (user 2026-12-07: "我说 在游戏里 一键安装", then "边玩边装，
只重启 2–3 分钟"): tools/builder_jobs/character_select.py --phase prepare (while the game plays on: nothing applied) and
--phase finish (after the game closed: only main and the App's code files replaced, then the mods applied), the code-only
update (games/oot/build.py update_code, update_runtime.py --code-only) and the page (games/oot/runtime/character_install.h)."""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.builder_jobs import character_select as cs  # noqa: E402
import update_runtime  # noqa: E402


def oot_build():
    spec = importlib.util.spec_from_file_location('oot_build_code_only_test', ROOT / 'games/oot/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.status = self.tmp / 'status.json'

    def read_status(self):
        return json.loads(self.status.read_text())


class Phases(Base):
    """prepare never applies (the running game reads the applied mods), finish replaces the code before it applies"""
    def prepare_mocks(self, calls):
        work = self.tmp / 'work'
        tool, mod = work / cs.FOLDER / 'release' / cs.TOOL, work / cs.FOLDER / 'release' / 'mods' / cs.MOD_NAME
        def unpack(archive, folder):
            tool.mkdir(parents=True)
            mod.mkdir(parents=True)
            (tool / 'recipes.json').write_text(json.dumps({'files': []}))
            return tool, mod
        def take(romfs, wanted, target, log):
            target.mkdir(parents=True)
        def library(app, action, **args):
            calls.append(action)
            if action == 'state':
                return {'mods': []}
            if action == 'add':
                return {'status': {'ok': True}, 'mods': [{'id': 'm1', 'name': cs.MOD_NAME}]}
            if action == 'apply':
                return {'ok': True}
            return {}
        def download(target, log, curl='/usr/bin/curl', progress=cs.quiet):
            progress(detail='138/138 MB')
            return target
        return work, [mock.patch.object(cs, 'download', side_effect=download),
                      mock.patch.object(cs, 'unpack', side_effect=unpack),
                      mock.patch('tools.deps.python_environment', return_value=Path(sys.executable)),
                      mock.patch.object(cs, 'take_sources', side_effect=take),
                      mock.patch.object(cs, 'make_models'),
                      mock.patch.object(cs, 'library_call', side_effect=library)]

    def test_prepare_adds_switches_on_and_stages_but_never_applies(self):
        # 2026-12-07 "做 123": the restart's work that does not need the game closed is done here, while it plays
        calls = []
        work, patches = self.prepare_mocks(calls)
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        status = cs.Status(self.status)
        code = []
        with mock.patch.object(cs, 'update_code', side_effect=lambda app, work, **a: code.append(a)), \
             mock.patch.object(cs, 'library_call', side_effect=lambda app, action, **a: calls.append((action, a)) or
                               {'state': {'mods': []}, 'add': {'status': {'ok': True}, 'mods': [{'id': 'm1', 'name': cs.MOD_NAME}]},
                                'apply': {'ok': True}}.get(action, {})):
            cs.prepare(self.tmp / 'app', work, self.tmp / 'cache', status)
        # the first state: Fast Travel switched off if it is there (character_select.switch_off, user 2026-12-08)
        self.assertEqual([c[0] for c in calls], ['state', 'state', 'add', 'enable', 'code', 'apply'])
        self.assertEqual(calls[-1][1], {'read': False, 'stage': True})   # staged, never applied
        self.assertEqual(code, [{'code_only': True, 'stage': True, 'progress': status}])   # main in the work folder only;
        # the page's progress bar is fed from the status (user 2026-12-08: "大约 2 分钟 要有进度条")
        self.assertEqual(self.read_status()['step'], 5)
        self.assertFalse((work / cs.FOLDER).exists())   # the library holds its own copy; the RomFS sources are gone

    def test_finish_replaces_the_code_first_then_applies(self):
        order = []
        with mock.patch.object(cs, 'update_code', side_effect=lambda app, work, code_only=False: order.append(('code', code_only))), \
             mock.patch.object(cs, 'library_call', side_effect=lambda app, action, **a: order.append(action) or {'ok': True}):
            cs.finish(self.tmp / 'app', self.tmp / 'work', self.tmp / 'cache', None, cs.Status(self.status))
        self.assertEqual(order, [('code', True), 'apply'])
        self.assertEqual(self.read_status()['step'], 8)

    def test_a_failed_code_update_applies_nothing_and_the_page_hears_why(self):
        app = self.tmp / 'Ocarina of Time.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(__import__('plistlib').dumps({'CFBundleExecutable': 'OcarinaOfTime'}))
        applied = []
        with mock.patch.object(cs, 'update_code', side_effect=cs.Failed('the update stopped (exit 1)')), \
             mock.patch.object(cs, 'library_call', side_effect=lambda app, action, **a: applied.append(action)), \
             mock.patch.dict(os.environ, {'MNG_OFFLINE_STORE': str(self.tmp)}):
            code = cs.main([str(app), '--work', str(self.tmp), '--phase', 'finish', '--status', str(self.status)])
        self.assertEqual(code, 1)
        self.assertEqual(applied, [])
        self.assertEqual(self.read_status()['phase'], 'failed')
        self.assertIn('exit 1', self.read_status()['error'])

    def test_finish_waits_for_the_game_to_end(self):
        # the game is not the job's child (the page's shell starts the job); here it is, so it is reaped beside
        game = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(1.5)'])
        reaper = __import__('threading').Thread(target=game.wait)
        reaper.start()
        start = __import__('time').monotonic()
        cs.wait_for(game.pid)
        self.assertGreater(__import__('time').monotonic() - start, 1.0)
        reaper.join(5)

    def test_a_job_the_game_starts_uses_the_launchers_offline_store(self):
        store = self.tmp / 'Library/Application Support/MacNativeGames/Builder/offline' / ('a' * 64)
        store.mkdir(parents=True)
        self.assertIsNone(cs.launcher_store(self.tmp))   # no manifest: not a store
        (store / 'manifest.json').write_text('{}')
        self.assertEqual(cs.launcher_store(self.tmp), store)


class CodeOnlyUpdate(Base):
    """games/oot/build.py update_code: only the App's files that carry main change, the App is signed again, and a failure
    puts the old files back"""
    def setUp(self):
        super().setUp()
        self.build = oot_build()
        self.work = self.tmp / 'work'
        self.tree = self.work / 'oot'
        self.app = self.tmp / 'Ocarina of Time.app'
        self.data = self.app / 'Contents/Resources/totk'
        for root in (self.tree, self.data):
            for rel, text in (('rewritten/oot/main.patched.bin', 'retail main'), ('rewritten/oot/sdk.patched.bin', 'sdk'),
                              ('rewritten/oot/subsdk0.patched.bin', 'subsdk0'),
                              ('build/game-data/oot/rewriter.txt', 'rewriter'),
                              ('build/game-data/oot/runtime-tables.bin', 'retail tables'),
                              ('build/game-data/oot/romfs-config.txt', 'romfs')):
                (root / rel).parent.mkdir(parents=True, exist_ok=True)
                (root / rel).write_text(text)
        (self.data / 'build/shader-map.tsv').write_text('shaders')
        (self.work / 'venv/bin').mkdir(parents=True)
        (self.work / 'venv/bin/python').write_text('')

    def code_steps(self, tree, mod, run, py):
        (tree / 'rewritten/oot/main.patched.bin').write_text('modded main')
        (tree / 'rewritten/oot' / self.build.MOD_EDITS).write_text('edits')
        (tree / 'build/game-data/oot/runtime-tables.bin').write_text('modded tables')

    def update(self, seal=True):
        helpers = mock.Mock()
        helpers.seal_problem.return_value = None if seal else 'a sealed resource is missing or invalid'   # codesign's words
        with mock.patch.object(self.build, 'code_steps', side_effect=self.code_steps), \
             mock.patch.object(self.build, 'build_helpers', return_value=helpers), \
             mock.patch.object(self.build, 'app_running', return_value=False):
            self.build.update_code(self.app, self.work, mod=self.tmp / 'mod')
        return helpers

    def test_only_mains_files_are_replaced_and_the_app_signed(self):
        (self.tree / 'rewritten/oot/main.cuts.tsv').write_text('a table package_app leaves in the work folder')
        helpers = self.update()
        self.assertFalse((self.data / 'rewritten/oot/main.cuts.tsv').exists())   # 2026-12-07: the first real run copied it
        self.assertEqual((self.data / 'rewritten/oot/main.patched.bin').read_text(), 'modded main')
        self.assertEqual((self.data / 'rewritten/oot' / self.build.MOD_EDITS).read_text(), 'edits')
        self.assertEqual((self.data / 'build/game-data/oot/runtime-tables.bin').read_text(), 'modded tables')
        self.assertEqual((self.data / 'build/shader-map.tsv').read_text(), 'shaders')   # nothing else of the App
        helpers.sign_app.assert_called_once()
        self.assertFalse(self.app.with_name('.' + self.app.name + '.code-backup').exists())

    def test_a_seal_that_does_not_verify_puts_the_old_files_back(self):
        with self.assertRaises(ValueError) as raised:
            self.update(seal=False)
        self.assertIn('a sealed resource is missing or invalid', str(raised.exception))   # report 115: the reason goes along
        self.assertEqual((self.data / 'rewritten/oot/main.patched.bin').read_text(), 'retail main')
        self.assertFalse((self.data / 'rewritten/oot' / self.build.MOD_EDITS).exists())
        self.assertEqual((self.data / 'build/game-data/oot/runtime-tables.bin').read_text(), 'retail tables')

    def test_an_app_not_made_from_this_work_folder_is_refused(self):
        (self.data / 'build/game-data/oot/rewriter.txt').write_text('another rewriter')
        self.assertIn('rewriter.txt', self.build.code_only_blocker(self.app, self.tree))
        with self.assertRaises(ValueError), mock.patch.object(self.build, 'code_steps') as steps:
            self.build.update_code(self.app, self.work)
        steps.assert_not_called()

    def test_update_runtime_takes_the_express_update_when_code_only_is_not_enough(self):
        module = mock.Mock()
        module.code_only_blocker.return_value = 'the App\'s rewriter.txt is not the work folder\'s'
        with mock.patch.object(update_runtime.build_app, 'codec_libraries'), \
             mock.patch.object(update_runtime, '_standalone_ns2_module', return_value=module):
            update_runtime.update_ocarina(self.app, self.work, mod='m', code_only=True)
        module.update_code.assert_not_called()
        self.assertTrue(module.update_runtime.call_args.kwargs['code'])
        module.code_only_blocker.return_value = ''
        with mock.patch.object(update_runtime, '_standalone_ns2_module', return_value=module):
            update_runtime.update_ocarina(self.app, self.work, mod='m', code_only=True)
        module.update_code.assert_called_once_with(self.app, self.work, mod='m', stage=False)
        module.reset_mock()
        module.code_only_blocker.return_value = 'the App\'s rewriter.txt is not the work folder\'s'
        with mock.patch.object(update_runtime, '_standalone_ns2_module', return_value=module):
            update_runtime.update_ocarina(self.app, self.work, mod='m', code_only=True, stage=True)
        module.update_code.assert_not_called()   # nothing staged: the update after the game closed does it all
        module.update_runtime.assert_not_called()

    def test_code_only_goes_with_a_code_mod_switch(self):
        with self.assertRaises(update_runtime.BuildError):
            update_runtime.main([str(self.app), '--code-only'])
        with self.assertRaises(update_runtime.BuildError):
            update_runtime.main([str(self.app), '--no-code-mod', '--stage'])

    def test_staging_rewrites_main_in_the_work_folder_and_never_touches_the_app(self):
        before = {p: p.read_bytes() for p in self.app.rglob('*') if p.is_file()}
        helpers = mock.Mock()
        running = mock.Mock(return_value=True)   # the game plays on: staging does not wait for it
        with mock.patch.object(self.build, 'code_steps', side_effect=self.code_steps), \
             mock.patch.object(self.build, 'build_helpers', return_value=helpers), \
             mock.patch.object(self.build, 'app_running', running):
            self.build.update_code(self.app, self.work, mod=self.tmp / 'mod', stage=True)
        self.assertEqual({p: p.read_bytes() for p in self.app.rglob('*') if p.is_file()}, before)
        self.assertEqual((self.tree / 'rewritten/oot/main.patched.bin').read_text(), 'modded main')
        helpers.sign_app.assert_not_called()
        running.assert_not_called()


class StructckOnce(Base):
    """structck is not run twice on the same bytes with the same checker (the restart checked the main the install had
    just checked: 37 s); any input changed runs it again"""
    def setUp(self):
        super().setUp()
        self.build = oot_build()
        self.tree = self.tmp / 'oot'
        self.game = self.tmp / 'game'
        expected = {}
        for name in ('main', 'subsdk0', 'sdk'):
            (self.tree / 'extracted/oot/exefs').mkdir(parents=True, exist_ok=True)
            (self.tree / 'extracted/oot/exefs' / name).write_text('retail ' + name)
            target = self.tree / 'rewritten/oot' / (name + '.patched.bin')
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text('rewritten ' + name)
            expected[name + '.patched.bin'] = self.build.sha(target)
        (self.tree / 'rewritten/oot/main.cuts.tsv').write_text('cuts')
        (self.tree / 'third_party/d2r').mkdir(parents=True)
        (self.tree / 'third_party/d2r/structck.py').write_text('checker 1')
        (self.game / 'assets').mkdir(parents=True)
        (self.game / 'assets/expected-v131072.json').write_text(json.dumps({'rewritten_sha256': expected}))

    def steps(self):
        ran = []
        with mock.patch.object(self.build, 'GAME', self.game):
            self.build.code_steps(self.tree, None, lambda cmd, name, cwd=None: ran.append(name), 'py')
        return sorted(n for n in ran if n.startswith('verify-'))

    def test_the_same_bytes_are_checked_once(self):
        everything = ['verify-rewrite-main', 'verify-rewrite-sdk', 'verify-rewrite-subsdk0']
        self.assertEqual(self.steps(), everything)
        self.assertEqual(self.steps(), [])
        (self.tree / 'rewritten/oot/main.cuts.tsv').write_text('other cuts')   # a record of the rewrite changed
        self.assertEqual(self.steps(), ['verify-rewrite-main'])
        (self.tree / 'third_party/d2r/structck.py').write_text('checker 2')     # another checker: all again
        self.assertEqual(self.steps(), everything)

    def test_a_failed_check_records_nothing(self):
        def run(cmd, name, cwd=None):
            if name.startswith('verify-'):
                raise subprocess.CalledProcessError(1, cmd)
        with mock.patch.object(self.build, 'GAME', self.game), self.assertRaises(subprocess.CalledProcessError):
            self.build.code_steps(self.tree, None, run, 'py')
        self.assertFalse(list((self.tree / 'rewritten/oot').glob('*' + self.build.STRUCTCK_RECORD)))


class Page(unittest.TestCase):
    """the 模型选择 page: the install row while the mod's code is not in the game, its two phases, the restart"""
    # the install engine is mod_install.h (shared with Fast Travel since 2026-12-08), the mod's words character_install.h
    PAGE = (ROOT / 'games/oot/runtime/mod_install.h').read_text() + (ROOT / 'games/oot/runtime/character_install.h').read_text()
    SETTINGS = (ROOT / 'games/oot/runtime/settings_game.h').read_text()

    def test_the_row_shows_while_the_mods_code_is_missing(self):
        self.assertIn('if(oot_model_current()<0){[rows addObject:settings_oot_charsel_row()];return;}', self.SETTINGS)
        self.assertIn('#include "character_install.h"', self.SETTINGS)

    def test_prepare_while_playing_finish_after_the_game_closed(self):
        self.assertIn('--phase prepare', self.PAGE)
        self.assertIn('--phase finish --after-pid', self.PAGE)
        self.assertIn('runtime_front_request_close();', self.PAGE)     # Quit's path: a save in progress is waited for
        self.assertIn('--env TOTK_PROFILE_DIR=', self.PAGE)            # the game opens again with its profile
        self.assertIn('character-select-status.json', self.PAGE)

    def test_a_test_can_press_the_button(self):
        # the input file's "settings press <n>" (as Tears of the Kingdom's): without it the test game stopped at
        # "invalid diagnostic input command" (2026-12-07, the first run of this page)
        self.assertIn('"settings press %d %n"', (ROOT / 'games/oot/runtime/input.c').read_text())
        self.assertIn('void runtime_settings_press(int n) { (void)n; }', (ROOT / 'games/oot/ios/Sources/main.m').read_text())

    def test_the_button_says_what_it_does_now(self):
        panel = (ROOT / 'shared/runtime/settings_panel.h').read_text()
        self.assertIn('NSString *(^buttonText)(void);', panel)
        self.assertIn('r.buttonText=^NSString *{return modinst_button(k);};', self.PAGE)
        self.assertIn('return modinst_row(&charsel_kind,@"OoT Character Select"', self.PAGE)
        for title in ('一键安装', '安装中…', '重启生效'):
            self.assertIn(title, self.PAGE)


if __name__ == '__main__':
    unittest.main()
