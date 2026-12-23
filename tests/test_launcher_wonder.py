"""Super Mario Bros. Wonder in MNG Launcher (user 2026-12-01: "加入 建议第一批"): its files are recognised, another update than 1.2.1 or an add-on is refused before
the build with the reason, the build runs games/wonder/build.py, which runs scripts/build_wonder.py with the launcher's
arguments and its numbered steps as stage lines, the app (signed with its bundle ID as the designated requirement,
recording its work folder) is found by org.macnativegames.wonder, update_runtime.py answers a full build for it (there
is no update without the game files), and its pages are Storage and Saves (its data is in Wonder/)."""
import contextlib
import importlib.util
import io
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

BASE, UPDATE, VERSION = '010015100B514000', '010015100B514800', 327680


def load_build():
    spec = importlib.util.spec_from_file_location('wonder_build_test', ROOT / 'games/wonder/build.py')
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
        return classify.Item(str(self.tmp / name), role, game='wonder', title=title, version=version)

    def plan(self, *items):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=False):
            return classify._plan([*items, classify.Item('/fonts', 'fonts')])

    def test_titles_versions_and_refusals(self):
        self.assertEqual(repo.game_of_title(BASE), 'wonder')
        self.assertEqual(repo.game_of_title(UPDATE), 'wonder')
        self.assertEqual(classify._supported('wonder'), {0, VERSION})
        base = self.item('base.nsp', 'base', BASE, 0)
        update = self.item('update.nsp', 'update', UPDATE, VERSION)
        good = self.plan(base, update)
        self.assertEqual((good.update, good.update_version), (update.path, VERSION))
        self.assertFalse([b for b in good.blocks if 'Super Mario Bros. Wonder' in b], good.blocks)
        alone = self.plan(base)
        self.assertIsNone(alone.update)   # 1.0.0
        self.assertFalse([b for b in alone.blocks if 'Super Mario Bros. Wonder' in b])
        other = self.item('other.nsp', 'update', UPDATE, VERSION + 65536)
        self.assertTrue(any('another version' in b or '别的版本' in b for b in self.plan(base, other).blocks))
        dlc = self.item('dlc.nsp', 'dlc', '010015100B515001', 0)
        self.assertTrue(any('add-on' in b or '附加内容' in b for b in self.plan(base, update, dlc).blocks))

    def test_the_build_command(self):
        p = {'game': 'wonder', 'base': '/g.nsp', 'update': '/u.nsp', 'keys': '/prod.keys', 'fonts': '/fonts', 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': str(self.tmp), 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / 'games/wonder/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', 'wonder', 'Super Mario Bros. Wonder.app', '/g.nsp'))
        self.assertEqual(argv[argv.index('-k') + 1], '/prod.keys')
        self.assertEqual(argv[argv.index('--update') + 1], '/u.nsp')
        self.assertEqual(argv[argv.index('--shared-fonts') + 1], '/fonts')
        self.assertEqual(argv[argv.index('--work') + 1], str(self.tmp / 'wonder'))
        self.assertFalse(build_job.same_version(p, {'game': 'wonder', 'version': 'v327680'}))

    def test_app_identity_signature_record_and_pages(self):
        build = load_build()
        self.assertEqual(build.APP_NAME, repo.GAMES['wonder'])
        self.assertEqual(build.BUNDLE_ID, games.WONDER.bundle_id)
        self.assertIn(build.BUNDLE_ID, installed.bundle_ids())
        script = (ROOT / 'games/wonder/scripts/build_wonder.py').read_text()
        self.assertIn(f"APP_NAME, BUNDLE_ID, EXECUTABLE = '{build.APP_NAME}', '{build.BUNDLE_ID}'", script)
        self.assertIn("f'-r=designated => identifier \"{BUNDLE_ID}\"'", script)
        self.assertIn('**port_bundle.update_record(tree.parent.resolve(), GAME_DIR.parents[1])', script)
        self.assertIn('#define GAME_FOLDER "Wonder"', (ROOT / 'games/wonder/runtime/game_version.h').read_text())
        self.assertEqual(games.WONDER.data_folder, 'Wonder')
        self.assertEqual(games.PAGES['wonder'], ('storage', 'saves'))
        self.assertEqual(saves.PROFILE_ENV['wonder'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['wonder'], ('TOTK_SHADER_CACHE',))
        launcher = (ROOT / 'games/wonder/app/launcher.m').read_text()
        for name in ('TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE', 'MacNativeGames/" GAME_FOLDER'):
            self.assertIn(name, launcher)

    def test_the_pages_serve_its_app(self):
        app = self.tmp / 'Super Mario Bros. Wonder.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.wonder'}))
        ctx = tabs.context(app, self.tmp / 'home')
        self.assertEqual(ctx.spec.id, 'wonder')
        self.assertEqual(ctx.data_dir, self.tmp / 'home/Library/Application Support/MacNativeGames/Wonder')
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
        code, text = self.run_build('--update', str(self.update), '--dlc', str(self.update))
        self.assertEqual(code, 1)
        self.assertIn('takes no add-on packages', text)

    def test_the_arguments_reach_build_wonder(self):
        cmd = self.build.command(self.game, self.keys, self.tmp / 'w', self.tmp / 'A.app', self.update,
                                 firmware=self.tmp / 'fw', python='py')
        self.assertEqual([str(c) for c in cmd],
                         ['py', str(ROOT / 'games/wonder/scripts/build_wonder.py'), '--game', str(self.game), '--keys',
                          str(self.keys), '--work', str(self.tmp / 'w'), '--out', str(self.tmp / 'A.app'), '--update',
                          str(self.update), '--firmware', str(self.tmp / 'fw')])

    def test_steps_become_stage_lines_and_its_error_the_error_line(self):
        """A stand-in for build_wonder.py prints numbered steps as it does, then stops with its ERROR line (stderr)."""
        script = self.tmp / 'fake_build_wonder.py'
        script.write_text(
            'import sys\n'
            'print("[12:00:00] Super Mario Bros. Wonder 1.0.0; work folder /w", flush=True)\n'
            'print("[12:00:01] 1. fetching the pinned SPIRV-Cross sources", flush=True)\n'
            'print("[12:00:02] 3. data: extracting and verifying the RomFS (1.3 GB, a minute or two)", flush=True)\n'
            'print("[12:00:03]    ... still running (1 min)", flush=True)\n'
            'print("ERROR: RomFS: SHA-256 abc... is not the expected def...", file=sys.stderr, flush=True)\n'
            'sys.exit(1)\n')
        with mock.patch.object(self.build, 'SCRIPT', script):
            code, text = self.run_build('--update', str(self.update), '--work', str(self.tmp / 'work'),
                                        '-o', str(self.tmp / 'apps/Super Mario Bros. Wonder.app'))
        self.assertEqual(code, 1)
        self.assertIn('[12:00:01] 1/5 tools: fetching the pinned SPIRV-Cross sources', text)
        self.assertIn('[12:00:02] 3/5 data: extracting and verifying the RomFS', text)
        self.assertIn('[12:00:03]    ... still running (1 min)', text)   # the Launcher's heartbeat, as it was
        self.assertEqual(text.count('RomFS: SHA-256 abc'), 1)
        self.assertIn('ERROR: fake_build_wonder.py stopped: RomFS: SHA-256 abc... is not the expected def...', text)


class Update(unittest.TestCase):
    def test_update_runtime_answers_a_full_build(self):
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Super Mario Bros. Wonder.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleIdentifier': 'org.macnativegames.wonder', 'CFBundleShortVersionString': '1.2.1',
                'MNGWorkFolder': str(Path(tmp) / 'work')}))
            answer = update_runtime.plan(app)
            self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', 'wonder', 'v327680'))
            with self.assertRaises(update_runtime.BuildError) as refused:
                update_runtime.main([str(app)])
            self.assertIn('no update without its game files', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
