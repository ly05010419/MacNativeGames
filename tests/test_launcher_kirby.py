"""Kirby and the Forgotten Land in MNG Launcher (user 2026-12-01: "加入 建议第一批"): its files are recognised, an update or
an add-on is refused before the build with the reason (scripts/build_kirby.py builds 1.0.0 only), the build runs
games/kirby/build.py, which runs scripts/build_kirby.py with the launcher's arguments and the app asked for (the packager
replaces an installed one in place only when the new one is complete, tools/port_app/bundle.staged), the app is found by
its bundle ID org.macnativegames.kirby, and update_runtime.py gives it the express update (build_kirby.py --update) when
its work folder holds a full build, as Mario Kart 8 Deluxe's and Odyssey's (user 2026-12-09: "统一 以后 不要问我 必须和
塞尔达 统一！！！"). It has no pages: its data is in "Kirby Data" next to the app."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
import plistlib
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import games  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo  # noqa: E402

BASE, UPDATE = '01004D300C5AE000', '01004D300C5AE800'


def load_build():
    spec = importlib.util.spec_from_file_location('kirby_build_test', ROOT / 'games/kirby/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load_script():
    spec = importlib.util.spec_from_file_location('build_kirby_test', ROOT / 'games/kirby/scripts/build_kirby.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def plan(*items):
    with mock.patch.object(classify, 'no_metal_compiler', return_value=False):
        return classify._plan([*items, classify.Item('/fonts', 'fonts')])


class Wiring(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def item(self, name, role, title, version):
        """A dropped file of this game (classify reads only its name and modification time here)."""
        (self.tmp / name).write_bytes(b'PFS0')
        return classify.Item(str(self.tmp / name), role, game='kirby', title=title, version=version)

    def test_titles_versions_and_refusals(self):
        self.assertEqual(repo.game_of_title(BASE), 'kirby')
        self.assertEqual(repo.game_of_title(UPDATE), 'kirby')
        self.assertEqual(classify._supported('kirby'), {0})
        base = self.item('kirby.nsp', 'base', BASE, 0)
        self.assertFalse([b for b in plan(base).blocks if 'Kirby' in b or '卡比' in b])
        update = self.item('update.nsp', 'update', UPDATE, 65536)
        self.assertTrue(any('1.0.0 only' in b or '只能打包 1.0.0' in b for b in plan(base, update).blocks))
        dlc = self.item('dlc.nsp', 'dlc', '01004D300C5AF001', 0)
        self.assertTrue(any('add-on' in b or '附加内容' in b for b in plan(base, dlc).blocks))

    def test_metal_compiler_is_said_before_the_build(self):
        base = self.item('kirby.nsp', 'base', BASE, 0)
        with mock.patch.object(classify, 'no_metal_compiler', return_value=True):
            p = classify._plan([base, classify.Item('/fonts', 'fonts')])
        self.assertIn('metal', p.tool_needs)

    def test_the_build_command(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = {'game': 'kirby', 'base': '/g.nsp', 'keys': '/prod.keys', 'firmware': '/fw', 'blocks': []}
            script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': tmp, 'work_root': tmp})
        self.assertEqual(script, ROOT / 'games/kirby/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', 'kirby', 'Kirby and the Forgotten Land.app', '/g.nsp'))
        self.assertEqual(argv[argv.index('-k') + 1], '/prod.keys')
        self.assertEqual(argv[argv.index('--firmware') + 1], '/fw')
        self.assertEqual(argv[argv.index('-o') + 1], str(out))
        self.assertFalse(build_job.same_version({'game': 'kirby'}, {'game': 'kirby', 'version': 'v0'}))

    def test_app_identity_and_no_pages(self):
        build = load_build()
        self.assertEqual(build.APP_NAME, repo.GAMES['kirby'])
        self.assertIn(build.BUNDLE_ID, installed.bundle_ids())
        packager = (ROOT / 'games/kirby/scripts/package_native_app.py').read_text()
        self.assertIn(f'BUNDLE_ID = "{build.BUNDLE_ID}"', packager)
        self.assertIn('"CFBundleIdentifier": BUNDLE_ID', packager)
        self.assertNotIn('"CFBundleIdentifier": "local.projectidea.kirby"', packager)
        self.assertIn('bundle.sign(app, BUNDLE_ID, deep=False)', packager)   # -r=designated => identifier (test_port_app)
        self.assertIn('bundle.staged(output)', packager)
        self.assertNotIn('--check', packager)   # nothing runs inside the new app
        self.assertIn("'--record-work', work", (ROOT / 'games/kirby/scripts/build_kirby.py').read_text())
        self.assertNotIn('kirby', games.PAGES)
        self.assertIn('"Kirby Data"', (ROOT / 'games/kirby/scripts/kirby_app_launcher.c').read_text())

    def test_the_packager_records_the_work_folder(self):
        spec = importlib.util.spec_from_file_location('kirby_package_test', ROOT / 'games/kirby/scripts/package_native_app.py')
        package = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(package)
        self.assertEqual(package.update_record(None, None), {})
        record = package.update_record(Path('/w/kirby'), Path('/py'))
        number = package.bundle.code_number.number_of(ROOT)
        self.assertEqual(record, {'MNGSourceRepo': str(ROOT), 'MNGWorkFolder': str(Path('/w/kirby').resolve()),
                                  'MNGBuildPython': '/py', 'MNGSourceCommit': package.bundle.source_commit(ROOT),
                                  # none in a clone without the whole history (GitHub's)
                                  **({'MNGCodeNumber': str(number)} if number else {})})


class Adapter(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.game, self.keys = self.tmp / 'kirby.nsp', self.tmp / 'prod.keys'
        self.game.write_bytes(b'PFS0')
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.build = load_build()

    def run_build(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = self.build.main([str(self.game), '-k', str(self.keys), *extra])
        return code, out.getvalue()

    def test_an_update_or_add_on_is_refused_with_the_reason(self):
        update = self.tmp / 'u.nsp'
        update.write_bytes(b'PFS0')
        code, text = self.run_build('--update', str(update))
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Kirby and the Forgotten Land builds 1.0.0 only', text)
        code, text = self.run_build('--dlc', str(update))
        self.assertEqual(code, 1)
        self.assertIn('takes no add-on packages', text)

    def test_the_arguments_reach_build_kirby(self):
        cmd = self.build.command(self.game, self.keys, self.tmp / 'w', self.tmp / 'K.app',
                                 shared_fonts=self.tmp / 'fonts', python='py')
        self.assertEqual([str(c) for c in cmd],
                         ['py', str(ROOT / 'games/kirby/scripts/build_kirby.py'), '--game', str(self.game), '--keys',
                          str(self.keys), '--work', str(self.tmp / 'w'), '--out', str(self.tmp / 'K.app'),
                          '--shared-fonts', str(self.tmp / 'fonts')])

    def test_the_build_gets_the_installed_app_and_a_failure_leaves_it(self):
        """A stand-in for build_kirby.py: it is given the installed app itself (its packager replaces it in place through
        bundle.staged, which tests/test_packaging_standard.py tries) and prints numbered steps; when it fails, the
        installed app is as it was."""
        out = self.tmp / 'apps/Kirby and the Forgotten Land.app'
        (out / 'Contents').mkdir(parents=True)
        (out / 'Contents/old').write_text('old')
        script = self.tmp / 'fake_build_kirby.py'
        script.write_text(
            'import sys, os\nfrom pathlib import Path\n'
            'a = sys.argv; out = Path(a[a.index("--out") + 1])\n'
            'assert (out / "Contents/old").is_file(), out\n'
            'print("[12:00:00] 1. Python environment for the build tools", flush=True)\n'
            'print("[12:00:01] 2. code: rewriting main for the Mac", flush=True)\n'
            'if os.environ.get("FAIL"):\n'
            '    print("[12:00:02] build stopped: romfs/romfs.bin: abc is not the expected def...", flush=True)\n'
            '    sys.exit(1)\n'
            '(out / "Contents/old").unlink(); (out / "Contents/new").write_text("new")\n')
        work = self.tmp / 'work'
        with mock.patch.object(self.build, 'SCRIPT', script), \
                mock.patch.object(self.build.adapter, 'metal_env', return_value={}), \
                mock.patch.object(self.build.bundle, 'register') as register:
            with mock.patch.dict(os.environ, {'FAIL': '1'}):
                code, text = self.run_build('--work', str(work), '-o', str(out))
            self.assertEqual(code, 1)
            self.assertIn('1/6 tools: Python environment', text)
            self.assertIn('2/6 code: rewriting main', text)
            self.assertIn('ERROR: fake_build_kirby.py stopped: romfs/romfs.bin: abc is not the expected', text)
            self.assertTrue((out / 'Contents/old').is_file())   # the installed app is left as it was
            code, text = self.run_build('--work', str(work), '-o', str(out))
        self.assertEqual(code, 0, text)
        self.assertTrue((out / 'Contents/new').is_file())
        self.assertEqual(sorted(p.name for p in out.parent.iterdir()), [out.name])   # nothing made beside it
        register.assert_called_once_with(out.resolve())


class Update(unittest.TestCase):
    """update_runtime.py's express update (as Mario Kart 8 Deluxe's): blocker(app, work) and update(app, work)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.build = load_build()
        self.app, self.work = self.tmp / 'Kirby and the Forgotten Land.app', self.tmp / 'work'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': 'org.macnativegames.kirby', 'CFBundleShortVersionString': '1.0.0',
            'MNGWorkFolder': str(self.work)}))

    def complete_work_folder(self):
        """What the update needs of the work folder (build.py blocker); build_kirby.py --update checks each against the pins."""
        w = self.work
        files = [w / '.venv/bin/python', w / 'build/kirby-native', w / 'src/SPIRV-Cross/main.cpp',
                 *(w / f'extracted/exefs/{m}' for m in ('rtld', *self.build.MODULES)),
                 *(w / f'rewritten/{m}.patched.bin' for m in self.build.MODULES),
                 w / 'romfs/romfs.bin', w / 'romfs/runtime-index.bin', w / 'fonts/manifest.json']
        for path in files:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('')
        return files

    def test_the_build_script_names_the_same_modules(self):
        self.assertEqual(self.build.MODULES, load_script().MODULES)

    def test_a_complete_work_folder_allows_the_express_update(self):
        import update_runtime
        self.complete_work_folder()
        self.assertEqual(self.build.blocker(self.app, self.work), '')
        answer = update_runtime.plan(self.app)
        self.assertEqual((answer['kind'], answer['game'], answer['version']), ('express', 'kirby', 'v0'))
        self.assertEqual(answer['work'], str(self.work))

    def test_each_part_of_the_work_folder_is_required(self):
        import update_runtime
        for path in self.complete_work_folder():
            path.unlink()
            self.assertIn('full build', self.build.blocker(self.app, self.work), path)
            answer = update_runtime.plan(self.app)
            self.assertEqual(answer['kind'], 'full', path)
            path.write_text('')
        self.assertEqual(self.build.blocker(self.app, self.work), '')

    def test_a_seed_of_another_translation_chain_takes_a_full_build(self):
        self.complete_work_folder()
        seed = self.work / 'build/shader-seed'
        seed.mkdir(parents=True)
        manifest = {'chain': self.build.runtime_chain(), 'files': {}}
        (seed / 'seed-manifest.json').write_text(json.dumps(manifest))
        self.assertEqual(self.build.blocker(self.app, self.work), '')
        (seed / 'seed-manifest.json').write_text(json.dumps({**manifest, 'chain': 'totk-native-v0-older'}))
        self.assertIn('translation chain changed', self.build.blocker(self.app, self.work))

    def test_another_app_is_refused(self):
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.odyssey'}))
        self.assertIn('not a Kirby and the Forgotten Land app', self.build.blocker(self.app, self.work))

    def test_update_runtime_runs_build_kirby_update(self):
        import update_runtime
        from tools.port_app import adapter, bundle
        self.complete_work_folder()
        with mock.patch.object(adapter, 'relay') as relay, mock.patch.object(adapter, 'metal_env', return_value={}), \
                mock.patch.object(bundle, 'register') as register, contextlib.redirect_stdout(io.StringIO()):
            update_runtime.main([str(self.app)])
        (cmd,), kwargs = relay.call_args
        self.assertEqual([str(c) for c in cmd], [sys.executable, str(ROOT / 'games/kirby/scripts/build_kirby.py'),
                                                 '--update', '--work', str(self.work.resolve()),
                                                 '--out', str(self.app.resolve())])
        self.assertEqual(kwargs['total'], 6)
        register.assert_called_once_with(self.app.resolve())

    def test_without_a_full_build_update_runtime_says_why(self):
        import update_runtime
        with self.assertRaises(update_runtime.BuildError) as refused, contextlib.redirect_stdout(io.StringIO()):
            update_runtime.main([str(self.app)])
        self.assertIn('full build', str(refused.exception))


class BuildScript(unittest.TestCase):
    """scripts/build_kirby.py: --update takes no game files; a pinned file is read once while it stays the same file."""

    def setUp(self):
        self.script = load_script()

    def parse_fails(self, *argv):
        with contextlib.redirect_stderr(io.StringIO()) as err, self.assertRaises(SystemExit) as stopped:
            self.script.parse(list(argv))
        self.assertEqual(stopped.exception.code, 2)
        return err.getvalue()

    def test_the_update_arguments(self):
        args = self.script.parse(['--update', '--work', '/w', '--out', '/K.app'])
        self.assertTrue(args.update)
        self.assertIn('--update takes no --game', self.parse_fails('--update', '--work', '/w', '--out', '/K.app',
                                                                   '--game', '/g.nsp'))
        self.assertIn('--update takes no --keys', self.parse_fails('--update', '--work', '/w', '--out', '/K.app',
                                                                   '--keys', '/k'))
        self.assertIn('--update needs --work and --out', self.parse_fails('--update', '--work', '/w'))
        self.assertIn('--game and --keys are required', self.parse_fails('--work', '/w'))

    def test_a_pinned_file_is_read_once_while_unchanged(self):
        from tools.port_app import digests as digests_module
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            (work / 'romfs').mkdir()
            data = b'romfs bytes'
            (work / 'romfs/romfs.bin').write_bytes(data)
            pins = {'romfs/romfs.bin': {'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}}
            reads = []
            real = digests_module.file_sha256
            with mock.patch.object(self.script, 'FILES', pins), \
                    mock.patch.object(digests_module, 'file_sha256', side_effect=lambda p: reads.append(p) or real(p)):
                first = self.script.Digests(work / self.script.VERIFIED)
                self.assertTrue(self.script.pinned(work, 'romfs/romfs.bin', first))
                first.save()
                self.assertEqual(len(reads), 1)
                again = self.script.Digests(work / self.script.VERIFIED)
                self.assertTrue(self.script.pinned(work, 'romfs/romfs.bin', again))
                self.assertEqual(len(reads), 1)   # taken from the record
                (work / 'romfs/new.bin').write_bytes(b'other bytes')   # the same size, other bytes, another file
                os.replace(work / 'romfs/new.bin', work / 'romfs/romfs.bin')
                changed = self.script.Digests(work / self.script.VERIFIED)
                self.assertFalse(self.script.pinned(work, 'romfs/romfs.bin', changed))
                self.assertEqual(len(reads), 2)   # read again: another file now
            with self.assertRaises(self.script.BuildError) as stopped:
                self.script.need_game(None, 'game data (RomFS)')
            self.assertIn('full build with the game files is required', str(stopped.exception))


if __name__ == '__main__':
    unittest.main()
