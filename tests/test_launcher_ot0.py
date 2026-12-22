"""Octopath Traveler 0 in MNG Launcher (user 2026-12-01: "第一档 加入"): its files are recognised, a build without its 1.0.3,
1.0.4 or 1.0.5 update, another update or an add-on is refused before the build with the reason, no fonts are asked for or
passed (its runtime reads none), the build runs games/ot0/build.py, which runs scripts/build_ot0.py with the launcher's
arguments into a folder beside the app and puts the new app in place only when it is complete, the app (signed by its
Makefile with its bundle ID as the designated requirement, recording its work folder) is found by org.macnativegames.ot0,
update_runtime.py answers a full build for it, and its pages are Storage and Saves (its data is in OT0/)."""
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

from tools.builder import games, saves, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tabs  # noqa: E402

BASE, UPDATE = '01005270232F2000', '01005270232F2800'
VERSIONS = {'1.0.3': 196608, '1.0.4': 262144, '1.0.5': 327680}


def load_build():
    spec = importlib.util.spec_from_file_location('ot0_build_test', ROOT / 'games/ot0/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Wiring(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def item(self, name, role, title, version):
        """A dropped file of this game (classify reads only its name and modification time here)."""
        (self.tmp / name).write_bytes(b'PFS0')
        return classify.Item(str(self.tmp / name), role, game='ot0', title=title, version=version)

    def plan(self, *items):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=False):
            return classify._plan(list(items))

    def test_titles_versions_and_refusals(self):
        self.assertEqual(repo.game_of_title(BASE), 'ot0')
        self.assertEqual(repo.game_of_title(UPDATE), 'ot0')
        import json
        for display, version in VERSIONS.items():   # the title versions its manifests pin
            manifest = json.loads((ROOT / f'games/ot0/assets/expected-v{display}.json').read_text())
            self.assertEqual((manifest['display_version'], manifest['version']), (display, version))
        self.assertEqual(classify._supported('ot0'), {0, *VERSIONS.values()})
        base = self.item('base.nsp', 'base', BASE, 0)
        update = self.item('update.nsp', 'update', UPDATE, VERSIONS['1.0.5'])
        good = self.plan(base, update)
        self.assertEqual((good.update, good.update_version), (update.path, VERSIONS['1.0.5']))
        self.assertFalse([b for b in good.blocks if 'Octopath' in b or '歧路旅人' in b], good.blocks)
        self.assertFalse(good.open_fonts)   # an NSP without fonts: none asked for, none made (its runtime reads none)
        self.assertIsNone(good.font_block)
        self.assertTrue(any('1.0.3, 1.0.4 or 1.0.5 update' in b or '1.0.5 更新' in b for b in self.plan(base).blocks))
        other = self.item('other.nsp', 'update', UPDATE, 65536)
        self.assertTrue(any('another version' in b or '别的版本' in b for b in self.plan(base, other).blocks))
        dlc = self.item('dlc.nsp', 'dlc', '01005270232F3001', 0)
        self.assertTrue(any('add-on' in b or '附加内容' in b for b in self.plan(base, update, dlc).blocks))

    def test_the_build_command_passes_no_fonts(self):
        p = {'game': 'ot0', 'base': '/g.xci', 'update': '/u.nsp', 'keys': '/prod.keys', 'fonts': '/fonts',
             'firmware': None, 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': str(self.tmp), 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / 'games/ot0/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', 'ot0', 'Octopath Traveler 0.app', '/g.xci'))
        self.assertEqual(argv[argv.index('-k') + 1], '/prod.keys')
        self.assertEqual(argv[argv.index('--update') + 1], '/u.nsp')
        self.assertNotIn('--shared-fonts', argv)
        self.assertNotIn('--firmware', argv)
        self.assertEqual(argv[argv.index('--work') + 1], str(self.tmp / 'ot0'))
        self.assertFalse(build_job.same_version(p, {'game': 'ot0', 'version': 'v327680'}))

    def test_app_identity_signature_record_and_pages(self):
        build = load_build()
        self.assertEqual(build.APP_NAME, repo.GAMES['ot0'])
        self.assertEqual(build.BUNDLE_ID, games.OT0.bundle_id)
        self.assertIn(build.BUNDLE_ID, installed.bundle_ids())
        script = (ROOT / 'games/ot0/scripts/build_ot0.py').read_text()
        self.assertIn(f"APP_NAME = '{build.APP_NAME}'", script)
        self.assertIn("f'MNG_WORK={work.resolve()}'", script)
        make = (ROOT / 'games/ot0/Makefile').read_text()
        self.assertIn(f"<key>CFBundleIdentifier</key><string>{build.BUNDLE_ID}</string>", make)
        self.assertIn(f"""codesign --force --sign - -r='designated => identifier "{build.BUNDLE_ID}"' "$(APP)\"""", make)
        for key, var in (('MNGSourceRepo', 'MNG_REPO'), ('MNGWorkFolder', 'MNG_WORK'), ('MNGBuildPython', 'MNG_PYTHON'),
                         ('MNGSourceCommit', 'MNG_COMMIT')):
            self.assertIn(f'plutil -insert {key} -string "$({var})"', make)
        self.assertEqual(games.OT0.data_folder, 'OT0')
        self.assertEqual(games.PAGES['ot0'], ('storage', 'saves'))
        self.assertFalse((ROOT / 'games/ot0/runtime/keyboard_map.h').exists())   # why no Controls page
        self.assertEqual(saves.PROFILE_ENV['ot0'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['ot0'], ('TOTK_SHADER_CACHE',))
        launcher = (ROOT / 'games/ot0/app/launcher.m').read_text()
        for name in ('TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE', 'Library/Application Support/MacNativeGames/OT0'):
            self.assertIn(name, launcher)
        for version in games.OT0.versions:
            self.assertTrue((ROOT / games.OT0.assets_dir / version.manifest).is_file(), version)

    def test_the_pages_serve_its_app(self):
        app = self.tmp / 'Octopath Traveler 0.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.ot0'}))
        ctx = tabs.context(app, self.tmp / 'home')
        self.assertEqual(ctx.spec.id, 'ot0')
        self.assertEqual(ctx.data_dir, self.tmp / 'home/Library/Application Support/MacNativeGames/OT0')
        self.assertFalse(tabs.call('controls', 'state', app, home=self.tmp / 'home')['ok'])   # no Controls page


class Adapter(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.game, self.update, self.keys = self.tmp / 'base.nsp', self.tmp / 'update.nsp', self.tmp / 'prod.keys'
        for path in (self.game, self.update):
            path.write_bytes(b'PFS0')
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.build = load_build()

    def run_build(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = self.build.main([str(self.game), '-k', str(self.keys), *extra])
        return code, out.getvalue()

    def test_what_it_does_not_build_is_refused_with_the_reason(self):
        code, text = self.run_build()
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Octopath Traveler 0 runs the code of its 1.0.3, 1.0.4 or 1.0.5 update', text)
        code, text = self.run_build('--update', str(self.update), '--dlc', str(self.update))
        self.assertEqual(code, 1)
        self.assertIn('takes no add-on packages', text)

    def test_the_arguments_reach_build_ot0(self):
        cmd = self.build.command(self.game, self.keys, self.tmp / 'w', self.tmp / 'A.partial', self.update, python='py')
        self.assertEqual([str(c) for c in cmd],
                         ['py', str(ROOT / 'games/ot0/scripts/build_ot0.py'), '--game', str(self.game), '--update',
                          str(self.update), '-k', str(self.keys), '--work', str(self.tmp / 'w'), '--out',
                          str(self.tmp / 'A.partial')])

    def test_the_new_app_replaces_the_old_one_only_when_complete(self):
        """A stand-in for build_ot0.py: it writes '<--out>/Octopath Traveler 0.app' and prints its 'i/5' steps (already
        the launcher's stage lines); the old app stays when it fails, and a fonts folder given is left out. The new app
        goes into the installed .app folder, as Tears of the Kingdom's does (bundle.install_app: the folder stays)."""
        out = self.tmp / 'apps/Octopath Traveler 0.app'
        (out / 'Contents/Resources').mkdir(parents=True)
        (out / 'Contents/Resources/old').write_text('old')
        script = self.tmp / 'fake_build_ot0.py'
        script.write_text(
            'import sys, os\nfrom pathlib import Path\n'
            'a = sys.argv; app = Path(a[a.index("--out") + 1]) / "Octopath Traveler 0.app"\n'
            'assert "--shared-fonts" not in a and "--firmware" not in a, a\n'
            'print("[12:00:00] 1/5 code: extracting the update\'s ExeFS and identifying its version", flush=True)\n'
            'if os.environ.get("FAIL"):\n'
            '    print("ERROR: the merged RomFS does not match assets/expected-v1.0.5.json", file=sys.stderr, flush=True)\n'
            '    sys.exit(1)\n'
            'print("[12:00:01] 5/5 app: assembling", app, flush=True)\n'
            '(app / "Contents/Resources").mkdir(parents=True); (app / "Contents/Resources/new").write_text("new")\n'
            'import plistlib; (app / "Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": "org.example.test", "CFBundlePackageType": "APPL"}))\n'
            'import subprocess; subprocess.run(["codesign", "--force", "--sign", "-", str(app)], check=True)\n')
        work = self.tmp / 'work'
        folder = os.stat(out).st_ino
        with mock.patch.object(self.build, 'SCRIPT', script), mock.patch.object(self.build.bundle, 'register') as register, \
                mock.patch.object(self.build.bundle, 'remove_in_background', side_effect=shutil.rmtree):
            with mock.patch.dict(os.environ, {'FAIL': '1'}):
                code, text = self.run_build('--update', str(self.update), '--work', str(work), '-o', str(out))
            self.assertEqual(code, 1)
            self.assertIn('[12:00:00] 1/5 code: extracting', text)
            self.assertIn('ERROR: fake_build_ot0.py stopped: the merged RomFS does not match', text)
            self.assertTrue((out / 'Contents/Resources/old').is_file())   # the installed app is left as it was
            self.assertEqual(sorted(p.name for p in out.parent.iterdir()), [out.name])   # no .partial left
            code, text = self.run_build('--update', str(self.update), '--shared-fonts', str(self.tmp), '--work', str(work),
                                        '-o', str(out))
        self.assertEqual(code, 0, text)
        self.assertIn('reads no system fonts', text)
        self.assertEqual(os.stat(out).st_ino, folder, 'the installed .app folder stays')
        self.assertTrue((out / 'Contents/Resources/new').is_file())
        self.assertFalse((out / 'Contents/Resources/old').exists())
        self.assertEqual(sorted(p.name for p in out.parent.iterdir()), [out.name])   # no .partial or .replaced-N left
        register.assert_called_once_with(out.resolve())

    def test_a_work_folder_with_a_space_is_taken(self):
        """MNG Launcher's work folders can have a space: make gets it through make_path, so build_ot0.py no longer refuses
        one (it still refuses : $ and ", which make cannot pass on)."""
        spec = importlib.util.spec_from_file_location('ot0_script_test', ROOT / 'games/ot0/scripts/build_ot0.py')
        script = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(script)
        self.assertEqual(script.unsafe(Path('/a b/ot0'), script.WORK_UNSAFE, spaces=False), [])
        self.assertEqual(script.unsafe(Path('/a:b/ot0'), script.WORK_UNSAFE, spaces=False), [':'])
        source = (ROOT / 'games/ot0/scripts/build_ot0.py').read_text()
        self.assertIn('bad = unsafe(work, WORK_UNSAFE, spaces=False)', source)
        self.assertIn("make = ['make', f'WORK={make_path(work, \"ot0\")}'", source)


class Update(unittest.TestCase):
    def test_update_runtime_answers_a_full_build(self):
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Octopath Traveler 0.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleIdentifier': 'org.macnativegames.ot0', 'CFBundleShortVersionString': '1.0.5',
                'MNGWorkFolder': str(Path(tmp) / 'work')}))
            answer = update_runtime.plan(app)
            self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', 'ot0', 'v327680'))
            self.assertEqual(answer['work'], str(Path(tmp) / 'work'))
            with self.assertRaises(update_runtime.BuildError) as refused:
                update_runtime.main([str(app)])
            self.assertIn('no update without its game files', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
