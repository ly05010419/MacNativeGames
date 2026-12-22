"""Super Smash Bros. Ultimate in MNG Launcher (user 2026-12-01: "第一档 加入"): its files are recognised, a build without
its 13.0.2 / 13.0.5 update is refused before the build with the reason (the update's version is checked by its code hashes
in the build, so no title version is pinned here), the add-ons the player drops reach scripts/build_ssbu.py as the one
folder its --dlc takes, the build runs games/ssbu/build.py, which runs scripts/build_ssbu.py with the launcher's arguments
and its numbered steps as stage lines, the app (signed with its bundle ID as the designated requirement, recording its
work folder) is found by org.macnativegames.ssbu, update_runtime.py answers a full build for it, and its pages are Storage
and Saves (its data is in SSBU/)."""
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

BASE, UPDATE, DLC = '01006A800016E000', '01006A800016E800', '01006A800016F001'


def load_build():
    spec = importlib.util.spec_from_file_location('ssbu_build_test', ROOT / 'games/ssbu/build.py')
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
        return classify.Item(str(self.tmp / name), role, game='ssbu', title=title, version=version)

    def plan(self, *items, metal=True):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=not metal):
            return classify._plan([*items, classify.Item('/fonts', 'fonts')])

    def test_titles_versions_and_refusals(self):
        for title in (BASE, UPDATE, DLC):
            self.assertEqual(repo.game_of_title(title), 'ssbu', title)
        self.assertIsNone(classify._supported('ssbu'))   # 13.0.2 or 13.0.5, told apart by the build's ExeFS hashes
        base = self.item('base.xci', 'base', BASE, 0)
        update = self.item('update.nsp', 'update', UPDATE, 1234567)
        dlc = self.item('dlc.nsp', 'dlc', DLC, 0)
        good = self.plan(base, update, dlc)
        self.assertEqual((good.update, good.dlc), (update.path, [dlc.path]))
        self.assertFalse([b for b in good.blocks if 'Smash' in b or '大乱斗' in b], good.blocks)   # add-ons too
        self.assertTrue(any('13.0.2 or 13.0.5' in b or '13.0.2 或 13.0.5' in b for b in self.plan(base).blocks))
        self.assertIn('ssbu', classify.METAL_GAMES)   # make shader-libs stops without the Metal compiler
        self.assertTrue(any('Metal' in b for b in self.plan(base, update, metal=False).blocks))

    def test_the_build_command(self):
        p = {'game': 'ssbu', 'base': '/g.xci', 'update': '/u.nsp', 'dlc': ['/d1.nsp', '/d2.nsp'], 'keys': '/prod.keys',
             'firmware': '/fw', 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': str(self.tmp), 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / 'games/ssbu/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', 'ssbu', 'Super Smash Bros. Ultimate.app', '/g.xci'))
        self.assertEqual(argv[argv.index('-k') + 1], '/prod.keys')
        self.assertEqual(argv[argv.index('--update') + 1], '/u.nsp')
        self.assertEqual([argv[i + 1] for i, a in enumerate(argv) if a == '--dlc'], ['/d1.nsp', '/d2.nsp'])
        self.assertEqual(argv[argv.index('--firmware') + 1], '/fw')
        self.assertEqual(argv[argv.index('--work') + 1], str(self.tmp / 'ssbu'))
        self.assertFalse(build_job.same_version(p, {'game': 'ssbu', 'version': 'v1302'}))

    def test_app_identity_signature_record_and_pages(self):
        build = load_build()
        self.assertEqual(build.APP_NAME, repo.GAMES['ssbu'])
        self.assertEqual(build.BUNDLE_ID, games.SSBU.bundle_id)
        self.assertIn(build.BUNDLE_ID, installed.bundle_ids())
        script = (ROOT / 'games/ssbu/scripts/build_ssbu.py').read_text()
        self.assertIn(f"APP_NAME, BUNDLE_ID, EXECUTABLE = '{build.APP_NAME}', '{build.BUNDLE_ID}'", script)
        self.assertIn("f'-r=designated => identifier \"{BUNDLE_ID}\"'", script)
        self.assertIn('**port_bundle.update_record(work.resolve(), GAME_DIR.parents[1])', script)
        self.assertIn('#define GAME_FOLDER "SSBU"', (ROOT / 'games/ssbu/runtime/game_version.h').read_text())
        self.assertEqual(games.SSBU.data_folder, 'SSBU')
        self.assertEqual(games.PAGES['ssbu'], ('storage', 'saves'))
        self.assertFalse((ROOT / 'games/ssbu/runtime/keyboard_map.h').exists())   # why no Controls page
        self.assertEqual(saves.PROFILE_ENV['ssbu'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['ssbu'], ('TOTK_SHADER_CACHE',))
        launcher = (ROOT / 'games/ssbu/app/launcher.m').read_text()
        for name in ('TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE', 'MacNativeGames/" GAME_FOLDER'):
            self.assertIn(name, launcher)
        for version in games.SSBU.versions:
            self.assertTrue((ROOT / games.SSBU.assets_dir / version.manifest).is_file(), version)

    def test_the_pages_serve_its_app(self):
        app = self.tmp / 'Super Smash Bros. Ultimate.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.ssbu'}))
        ctx = tabs.context(app, self.tmp / 'home')
        self.assertEqual(ctx.spec.id, 'ssbu')
        self.assertEqual(ctx.data_dir, self.tmp / 'home/Library/Application Support/MacNativeGames/SSBU')
        self.assertFalse(tabs.call('controls', 'state', app, home=self.tmp / 'home')['ok'])   # no Controls page


class Adapter(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.game, self.update, self.keys = self.tmp / 'base.xci', self.tmp / 'update.nsp', self.tmp / 'prod.keys'
        for path in (self.game, self.update):
            path.write_bytes(b'PFS0')
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.build = load_build()

    def run_build(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = self.build.main([str(self.game), '-k', str(self.keys), *extra])
        return code, out.getvalue()

    def test_a_build_without_the_update_is_refused_with_the_reason(self):
        code, text = self.run_build()
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Super Smash Bros. Ultimate runs the code of its 13.0.2 or 13.0.5 update', text)

    def test_the_arguments_reach_build_ssbu(self):
        cmd = self.build.command(self.game, self.keys, self.tmp / 'w', self.tmp / 'A.app', self.update,
                                 shared_fonts=self.tmp / 'fonts', dlc=self.tmp / 'w/dlc-input', python='py')
        self.assertEqual([str(c) for c in cmd],
                         ['py', str(ROOT / 'games/ssbu/scripts/build_ssbu.py'), '--game', str(self.game), '--update',
                          str(self.update), '--keys', str(self.keys), '--work', str(self.tmp / 'w'), '--out',
                          str(self.tmp / 'A.app'), '--shared-fonts', str(self.tmp / 'fonts'), '--dlc',
                          str(self.tmp / 'w/dlc-input')])

    def test_the_add_ons_are_one_folder_of_links(self):
        work = self.tmp / 'work'
        work.mkdir()
        (self.tmp / 'a').mkdir()
        (self.tmp / 'b').mkdir()
        one, two = self.tmp / 'a/Fighter 1.nsp', self.tmp / 'b/Fighter 2.NSP'
        for path in (one, two):
            path.write_bytes(b'PFS0')
        self.assertIsNone(self.build.dlc_folder(work, []))
        folder = self.build.dlc_folder(work, [one, two])
        self.assertEqual(folder, work / 'dlc-input')
        self.assertEqual(sorted(p.name for p in folder.glob('*.nsp')), ['Fighter 1.nsp', 'Fighter 2.nsp'])
        self.assertEqual((folder / 'Fighter 2.nsp').resolve(), two.resolve())
        self.assertEqual(self.build.dlc_folder(work, [one]), folder)   # made anew: the earlier links are gone
        self.assertEqual([p.name for p in folder.iterdir()], ['Fighter 1.nsp'])
        (self.tmp / 'b/Fighter 1.nsp').write_bytes(b'PFS0')
        with self.assertRaises(ValueError):   # two add-ons of one name: refused, not one left out
            self.build.dlc_folder(work, [one, self.tmp / 'b/Fighter 1.nsp'])
        with self.assertRaises(ValueError):
            self.build.dlc_folder(work, [self.keys])

    def test_steps_become_stage_lines_and_its_error_the_error_line(self):
        """A stand-in for build_ssbu.py prints numbered steps as it does, checks its --dlc folder, then stops with its
        ERROR line (stderr)."""
        dlc = self.tmp / 'Fighter.nsp'
        dlc.write_bytes(b'PFS0')
        script = self.tmp / 'fake_build_ssbu.py'
        script.write_text(
            'import sys\nfrom pathlib import Path\n'
            'a = sys.argv; d = Path(a[a.index("--dlc") + 1])\n'
            'print("[12:00:00] Super Smash Bros. Ultimate; work folder /w", flush=True)\n'
            'print("[12:00:01] 1. Python environment for the build tools", flush=True)\n'
            'print("[12:00:02] 5. shaders: compiling the startup shaders into Metal libraries", flush=True)\n'
            'print("[12:00:03] 6. dlc: reading", len(list(d.glob("*.nsp"))), "DLC NSPs", flush=True)\n'
            'print("ERROR: ExeFS main: SHA-256 abc... is neither 13.0.2 nor 13.0.5", file=sys.stderr, flush=True)\n'
            'sys.exit(1)\n')
        with mock.patch.object(self.build, 'SCRIPT', script):
            code, text = self.run_build('--update', str(self.update), '--dlc', str(dlc), '--work', str(self.tmp / 'work'),
                                        '-o', str(self.tmp / 'apps/Super Smash Bros. Ultimate.app'))
        self.assertEqual(code, 1)
        self.assertIn('[12:00:01] 1/7 tools: Python environment', text)
        self.assertIn('[12:00:02] 5/7 shaders: compiling the startup shaders', text)
        self.assertIn('[12:00:03] 6/7 dlc: reading 1 DLC NSPs', text)
        self.assertEqual(text.count('is neither 13.0.2'), 1)
        self.assertIn('ERROR: fake_build_ssbu.py stopped: ExeFS main: SHA-256 abc... is neither 13.0.2 nor 13.0.5', text)


class Update(unittest.TestCase):
    def test_update_runtime_answers_a_full_build(self):
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Super Smash Bros. Ultimate.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleIdentifier': 'org.macnativegames.ssbu', 'CFBundleShortVersionString': '13.0.5',
                'MNGWorkFolder': str(Path(tmp) / 'work')}))
            answer = update_runtime.plan(app)
            self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', 'ssbu', 'v1305'))
            self.assertEqual(answer['work'], str(Path(tmp) / 'work'))
            with self.assertRaises(update_runtime.BuildError) as refused:
                update_runtime.main([str(app)])
            self.assertIn('no update without its game files', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
