"""Mario Kart 8 Deluxe in MNG Launcher (2026-12-09): built by games/mk8dx/build.py as 4.0.1 from the base game, its 4.0.1
update (required) and the Booster Course Pass when given; the game cannot start without the console's Mii parts, which
come from the player's firmware, so the plan asks for the firmware folder unless the work folder holds them; compressed
packages are refused; the installed app is found by its bundle ID and gets the express update (update_runtime.py) while
its work folder checks out; its card has the Controls, Storage and Saves pages (MK8DX/); its app launcher
(games/mk8dx/app/launcher.c) refuses an app without its runtime, game data or Mii parts. Not a PortCase
(tests/launcher_port_cases.py): those ports are rebuilt from their game files for every update."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import games, gui_controls_table, keyboard_layout, saves, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tab_controls, tabs  # noqa: E402

GAME = 'mk8dx'
BASE, UPDATE, ADDON = '0100152000022000', '0100152000022800', '0100152000023001'
EXPECTED = json.loads((ROOT / 'games/mk8dx/assets/expected-4.0.1.json').read_text())
UPDATE_VERSION = EXPECTED['version_raw']   # 1507328, 4.0.1
PAGES = ('controls', 'storage', 'saves')


def load_build():
    spec = importlib.util.spec_from_file_location('mk8dx_launcher_build_test', ROOT / 'games/mk8dx/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Temp(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)


class Files(Temp):
    """What the plan makes of dropped files (classify reads only the name and the facts given here)."""

    def item(self, name, role, title, version=0):
        (self.tmp / name).write_bytes(b'PFS0')
        return classify.Item(str(self.tmp / name), role, game=GAME, title=title, version=version)

    def plan(self, *items, work=None):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=True):
            return classify._plan(list(items), work)

    @staticmethod
    def own(plan):
        return [b for b in plan.blocks if b not in plan.keys_problems]

    def base(self, name='base.nsp'):
        return self.item(name, 'base', BASE)

    def update(self, version=UPDATE_VERSION):
        return self.item('update.nsp', 'update', UPDATE, version)

    @staticmethod
    def firmware():
        return classify.Item('/firmware', 'firmware')

    def test_titles_and_versions(self):
        for title in (BASE, UPDATE, ADDON):
            self.assertEqual(repo.game_of_title(title), GAME, title)
        self.assertEqual(classify._supported(GAME), {0, UPDATE_VERSION})
        self.assertNotIn(GAME, build_job.PORTS)   # it has an express update (games/mk8dx/build.py blocker, update)
        self.assertNotIn(GAME, classify.METAL_GAMES)   # Xcode's Metal compiler is optional: libraries compiled when shown
        self.assertNotIn(GAME, classify.NO_SYSTEM_FONTS)   # its fonts come from the firmware with the Mii parts

    def test_the_base_game_with_its_update_add_on_and_firmware_is_built(self):
        dlc = self.item('dlc.nsp', 'dlc', ADDON)
        plan = self.plan(self.base(), self.update(), dlc, self.firmware())
        self.assertEqual(self.own(plan), [])
        self.assertEqual((plan.game, plan.update_version, plan.firmware), (GAME, UPDATE_VERSION, '/firmware'))
        self.assertEqual(plan.dlc, [dlc.path])

    def test_without_the_update_or_with_another_it_is_refused_with_the_reason(self):
        alone = self.own(self.plan(self.base(), self.firmware()))
        self.assertTrue(any('4.0.1 update (NSP) next to the base game' in b for b in alone), alone)
        other = self.own(self.plan(self.base(), self.update(1 << 24), self.firmware()))
        self.assertTrue(any('another version' in b for b in other), other)

    def test_the_firmware_is_asked_for_unless_the_work_folder_has_the_mii_parts(self):
        fonts = classify.Item('/fonts', 'fonts')
        blocks = self.own(self.plan(self.base(), self.update(), fonts))
        self.assertTrue(any('Mii parts' in b for b in blocks), blocks)
        work = self.tmp / 'work'
        manifest = work / 'extracted/firmware/mii-model/manifest.json'
        manifest.parent.mkdir(parents=True)
        manifest.write_text(json.dumps({'status': 'pass', 'files': []}))
        self.assertEqual(self.own(self.plan(self.base(), self.update(), fonts, work=str(work))), [])
        manifest.write_text(json.dumps({'status': 'fail'}))
        self.assertTrue(self.own(self.plan(self.base(), self.update(), fonts, work=str(work))))

    def test_compressed_packages_are_built(self):   # decompressed before the build (tests/test_open_packages.py)
        self.assertEqual(self.own(self.plan(self.base('base.nsz'), self.update(), self.firmware())), [])


class Build(Temp):
    def test_the_build_command(self):
        plan = {'game': GAME, 'base': '/g.nsp', 'update': '/u.nsp', 'update_version': UPDATE_VERSION, 'keys': '/prod.keys',
                'firmware': '/fw', 'dlc': ['/d.nsp'], 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': plan, 'output_dir': str(self.tmp),
                                                                 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / 'games/mk8dx/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', GAME, 'Mario Kart 8 Deluxe.app', '/g.nsp'))
        for flag, value in (('-k', '/prod.keys'), ('--update', '/u.nsp'), ('--firmware', '/fw'), ('--dlc', '/d.nsp'),
                            ('--work', str(self.tmp / GAME)), ('-o', str(out))):
            self.assertEqual(argv[argv.index(flag) + 1], value, flag)
        self.assertTrue(build_job.same_version(plan, {'game': GAME, 'version': 'v1507328'}))
        self.assertFalse(build_job.same_version({**plan, 'update_version': 1 << 24}, {'game': GAME, 'version': 'v1507328'}))

    def test_the_files_are_told_by_their_tickets(self):
        build = load_build()
        base, update, dlc = Path('base.nsp'), Path('update.nsp'), Path('dlc.nsp')

        def with_tickets(names):
            return mock.patch.object(build, 'tickets', side_effect=lambda path: names.get(path.name, []))
        with with_tickets({'update.nsp': [UPDATE], 'dlc.nsp': [ADDON]}):   # a base NSP has no ticket
            build.check_files(base, update, [dlc])
        cases = (({'base.nsp': [UPDATE], 'update.nsp': [UPDATE]}, 'not the base game'),
                 ({'base.nsp': [ADDON], 'update.nsp': [UPDATE]}, 'add-on, not the base game'),
                 ({'base.nsp': ['0100000000010000'], 'update.nsp': [UPDATE]}, 'is not Mario Kart 8 Deluxe'),
                 ({'update.nsp': [BASE]}, 'not its update'),
                 ({'update.nsp': ['0100000000010800']}, 'is not the Mario Kart 8 Deluxe update'),
                 ({'update.nsp': [UPDATE], 'dlc.nsp': ['0100000000010800']}, 'is not a Mario Kart 8 Deluxe add-on'))
        for names, said in cases:
            with with_tickets(names), self.assertRaises(ValueError) as refused:
                build.check_files(base, update, [dlc])
            self.assertIn(said, str(refused.exception), names)
        for name in ('base.nsz', 'base.xcz'):
            with self.assertRaises(ValueError) as refused:
                build.suffix_ok(Path(name), ('.nsp', '.xci'), 'the base game')
            self.assertIn('compressed', str(refused.exception))

    def test_without_the_update_the_build_stops_with_the_reason(self):
        build = load_build()
        game, keys = self.tmp / 'base.nsp', self.tmp / 'prod.keys'
        game.write_bytes(b'PFS0')
        keys.write_text('')
        with mock.patch('sys.stderr') as err:
            self.assertEqual(build.main([str(game), '-k', str(keys), '--firmware', str(self.tmp)]), 1)
        said = ''.join(str(c.args[0]) for c in err.write.call_args_list)
        self.assertIn('ERROR: ' + build.NEEDS_UPDATE, said)


class AppAndUpdate(Temp):
    def setUp(self):
        super().setUp()
        self.build = load_build()
        self.checks = self.build.build_script()
        self.app, self.work = self.tmp / 'Mario Kart 8 Deluxe.app', self.tmp / 'work'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': 'org.macnativegames.mk8dx', 'CFBundleShortVersionString': '4.0.1',
            'MNGWorkFolder': str(self.work)}))

    def complete_work_folder(self):
        """What the express update needs of the work folder, made as the build's own checks read it."""
        w = self.work
        files = [w / 'venv/bin/python', w / 'build/AppIcon.icns',
                 *(w / f'extracted/local/exefs/{m}' for m in self.checks.MODULES),
                 *(w / f'rewritten/local/{m}.patched.bin' for m in self.checks.MODULES)]
        for path in files:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('')
        pin, romfs = EXPECTED['romfs'], w / 'extracted/local/romfs'
        romfs.mkdir(parents=True)
        (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_size': pin['size'],
                                                       'romfs_sha256': pin['sha256'], 'files': [{}] * pin['files']}))
        with (romfs / 'romfs.bin').open('wb') as image:
            image.truncate(pin['size'])   # sparse: the size the index names, no space taken
        mii = w / 'extracted/firmware/mii-model'
        mii.mkdir(parents=True)
        rows = []
        for name in self.checks.MII_FILES:
            (mii / name).write_bytes(name.encode())
            rows.append({'name': name, 'size': len(name), 'sha256': hashlib.sha256(name.encode()).hexdigest()})
        (mii / 'manifest.json').write_text(json.dumps({'status': 'pass', 'files': rows}))
        fonts = w / 'extracted/firmware/shared-fonts'
        fonts.mkdir(parents=True)
        names = ('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional', 'korean',
                 'nintendo-extension')
        for kind, name in enumerate(names):
            (fonts / f'{kind}-{name}.bfttf').write_text('')
        (fonts / 'manifest.json').write_text(json.dumps({'status': 'pass',
                                                         'fonts': [{'type': k, 'name': n} for k, n in enumerate(names)]}))
        return files, romfs, mii, fonts

    def test_app_identity(self):
        self.assertEqual(self.build.APP_NAME, repo.GAMES[GAME])
        self.assertEqual(self.build.BUNDLE_ID, games.MK8DX.bundle_id)
        self.assertIn(games.MK8DX.bundle_id, installed.bundle_ids())
        package = (ROOT / 'games/mk8dx/scripts/package_app.py').read_text()
        self.assertIn(f"BUNDLE_ID = '{games.MK8DX.bundle_id}'", package)
        self.assertIn('bundle.sign(', package)   # -r=designated => identifier "<bundle ID>" (tests/test_port_app.py)
        self.assertIn(f'"{games.MK8DX.data_folder}")', (ROOT / 'games/mk8dx/app/launcher.c').read_text())

    def test_a_complete_work_folder_allows_the_express_update(self):
        import update_runtime
        self.complete_work_folder()
        self.assertEqual(self.build.blocker(self.app, self.work), '')
        answer = update_runtime.plan(self.app)
        self.assertEqual((answer['kind'], answer['game'], answer['version']), ('express', GAME, 'v1507328'))
        self.assertEqual(answer['work'], str(self.work))

    def test_each_part_of_the_work_folder_is_required(self):
        files, romfs, mii, fonts = self.complete_work_folder()
        for path in files:
            path.unlink()
            self.assertIn('full build', self.build.blocker(self.app, self.work), path)
            path.write_text('')
        for folder in (mii, fonts):
            manifest = folder / 'manifest.json'
            good = manifest.read_text()
            manifest.write_text(json.dumps({'status': 'fail'}))
            self.assertIn('Mii parts or system fonts', self.build.blocker(self.app, self.work))
            manifest.write_text(good)
        index = romfs / 'index.json'
        good = index.read_text()
        index.write_text(json.dumps({**json.loads(good), 'romfs_sha256': '0' * 64}))
        self.assertIn('no verified game data', self.build.blocker(self.app, self.work))
        index.write_text(good)
        self.assertEqual(self.build.blocker(self.app, self.work), '')

    def test_a_seed_of_another_translation_chain_takes_a_full_build(self):
        self.complete_work_folder()
        seed = self.work / 'build/shader-seed'
        seed.mkdir(parents=True)
        (seed / 'a.variants').write_text('[]')
        manifest = {'chain': self.checks.runtime_chain(), 'files': {'a.variants': '0' * 64}}
        (seed / 'seed-manifest.json').write_text(json.dumps(manifest))
        self.assertEqual(self.build.blocker(self.app, self.work), '')
        (seed / 'seed-manifest.json').write_text(json.dumps({**manifest, 'chain': 'totk-native-v0-older'}))
        self.assertIn('translation chain changed', self.build.blocker(self.app, self.work))

    def test_another_app_is_refused(self):
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.odyssey'}))
        self.assertIn('not a Mario Kart 8 Deluxe app', self.build.blocker(self.app, self.work))


class Pages(Temp):
    def test_the_pages(self):
        app = self.tmp / 'Mario Kart 8 Deluxe.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.mk8dx'}))
        home = self.tmp / 'home'
        self.assertEqual(games.PAGES[GAME], PAGES)
        ctx = tabs.context(app, home)
        self.assertEqual(ctx.spec.id, GAME)
        self.assertEqual(ctx.data_dir, home / 'Library/Application Support/MacNativeGames/MK8DX')
        self.assertEqual(saves.PROFILE_ENV[GAME], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV[GAME], ('TOTK_SHADER_CACHE',))
        self.assertEqual(storage.shader_dir(ctx.spec, home, environ={}), ctx.data_dir / 'shader-cache')
        for tab in tabs.TABS:
            answer = tabs.call(tab, 'state', app, home=home)
            self.assertEqual(answer['ok'], tab in PAGES, (tab, answer))
        found = tabs.call('saves', 'state', app, home=home)['result']['sources'][0]
        self.assertEqual(found['path'], str(ctx.data_dir / 'profile'))
        self.assertTrue((ROOT / ctx.spec.assets_dir / ctx.spec.versions[0].manifest).is_file())

    def test_the_controls_read_the_game_s_own_key_table(self):
        self.assertEqual(tab_controls.KEYMAP[GAME], 'games/mk8dx/runtime/keyboard_map.h')
        self.assertTrue((ROOT / tab_controls.KEYMAP[GAME]).is_file())
        # no button's use confirmed in play yet: named by the button alone, every row "to confirm"
        self.assertEqual(keyboard_layout.titles(GAME), {**keyboard_layout.TITLES, **keyboard_layout.PLAIN})
        self.assertEqual(set(gui_controls_table.NAMES[GAME].values()), {None})


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class Launcher(Temp):
    def test_check_refuses_an_app_without_runtime_game_data_or_mii_parts(self):
        contents = self.tmp / 'M.app/Contents'
        (contents / 'MacOS').mkdir(parents=True)
        exe = contents / 'MacOS/MK8DX'
        subprocess.run(['xcrun', 'clang', '-O2', '-Wall', '-Wextra', '-Werror', str(ROOT / 'games/mk8dx/app/launcher.c'),
                        '-framework', 'CoreFoundation', '-o', str(exe)], check=True)

        def check():
            return subprocess.run([str(exe), '--check'], capture_output=True, text=True)
        game = contents / 'Resources/game'
        self.assertNotEqual(check().returncode, 0)
        runtime = game / 'build/mk8dx-native'
        runtime.parent.mkdir(parents=True)
        runtime.write_text('#!/bin/sh\n')
        os.chmod(runtime, 0o755)
        self.assertIn('missing game data', check().stderr)
        for path in (game / 'rewritten/local/main.patched.bin', game / 'romfs/runtime-index.bin'):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'')
        self.assertIn('missing the Mii parts', check().stderr)
        shape = game / 'mii-model/ShapeHigh.dat'
        shape.parent.mkdir(parents=True)
        shape.write_bytes(b'')
        done = check()
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn('not launched', done.stdout)


if __name__ == '__main__':
    unittest.main()
