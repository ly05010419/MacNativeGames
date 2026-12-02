"""Kirby and the Forgotten Land in MNG Launcher (user 2026-12-01: "加入 建议第一批"): its files are recognised, an update or
an add-on is refused before the build with the reason (scripts/build_kirby.py builds 1.0.0 only), the build runs
games/kirby/build.py, which runs scripts/build_kirby.py with the launcher's arguments and puts the new app in place of the
old one only when it is complete, the app is found by its bundle ID org.macnativegames.kirby, and update_runtime.py
answers a full build for it (there is no update without the game files). It has no pages: its data is in "Kirby Data"
next to the app."""
import contextlib
import importlib.util
import io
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
        self.assertIn("f'-r=designated => identifier \"{BUNDLE_ID}\"'", packager)
        self.assertIn("'--record-work', work", (ROOT / 'games/kirby/scripts/build_kirby.py').read_text())
        self.assertNotIn('kirby', games.PAGES)
        self.assertIn('"Kirby Data"', (ROOT / 'games/kirby/scripts/kirby_app_launcher.c').read_text())

    def test_the_packager_records_the_work_folder(self):
        spec = importlib.util.spec_from_file_location('kirby_package_test', ROOT / 'games/kirby/scripts/package_native_app.py')
        package = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(package)
        self.assertEqual(package.update_record(None, None), {})
        record = package.update_record(Path('/w/kirby'), Path('/py'))
        self.assertEqual(record, {'MNGSourceRepo': str(ROOT), 'MNGWorkFolder': str(Path('/w/kirby').resolve()),
                                  'MNGBuildPython': '/py'})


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
        cmd = self.build.command(self.game, self.keys, self.tmp / 'w', self.tmp / 'K.partial.app',
                                 shared_fonts=self.tmp / 'fonts', python='py')
        self.assertEqual([str(c) for c in cmd],
                         ['py', str(ROOT / 'games/kirby/scripts/build_kirby.py'), '--game', str(self.game), '--keys',
                          str(self.keys), '--work', str(self.tmp / 'w'), '--out', str(self.tmp / 'K.partial.app'),
                          '--shared-fonts', str(self.tmp / 'fonts')])

    def test_the_new_app_replaces_the_old_one_only_when_complete(self):
        """A stand-in for build_kirby.py: it writes the app it is given (which must not exist, as package_native_app.py
        requires) and prints numbered steps; the old app stays when it fails."""
        out = self.tmp / 'apps/Kirby and the Forgotten Land.app'
        (out / 'Contents').mkdir(parents=True)
        (out / 'Contents/old').write_text('old')
        script = self.tmp / 'fake_build_kirby.py'
        script.write_text(
            'import sys, os\nfrom pathlib import Path\n'
            'a = sys.argv; out = Path(a[a.index("--out") + 1])\n'
            'assert not out.exists(), out\n'
            'print("[12:00:00] 1. Python environment for the build tools", flush=True)\n'
            'print("[12:00:01] 2. code: rewriting main for the Mac", flush=True)\n'
            'if os.environ.get("FAIL"):\n'
            '    print("[12:00:02] build stopped: romfs/romfs.bin: abc is not the expected def...", flush=True)\n'
            '    sys.exit(1)\n'
            '(out / "Contents").mkdir(parents=True); (out / "Contents/new").write_text("new")\n')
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
        self.assertFalse((out / 'Contents/old').exists())
        self.assertEqual(sorted(p.name for p in out.parent.iterdir()), [out.name])   # no .partial.app or .replaced-N left
        register.assert_called_once_with(out.resolve())


class Update(unittest.TestCase):
    def test_update_runtime_answers_a_full_build(self):
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Kirby and the Forgotten Land.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleIdentifier': 'org.macnativegames.kirby', 'CFBundleShortVersionString': '1.0.0',
                'MNGWorkFolder': str(Path(tmp) / 'work')}))
            answer = update_runtime.plan(app)
            self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', 'kirby', 'v0'))
            self.assertEqual(answer['work'], str(Path(tmp) / 'work'))
            with self.assertRaises(update_runtime.BuildError) as refused:
                update_runtime.main([str(app)])
            self.assertIn('no update without its game files', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
