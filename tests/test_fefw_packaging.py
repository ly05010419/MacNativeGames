"""Tests for Fire Emblem: Fortune's Weave standalone packaging, MNG Launcher integration, and offline shader pipeline."""
import importlib.util
import json
import plistlib
import runpy
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tests'))

import build_app  # noqa: E402
import shader_update  # noqa: E402
import update_runtime  # noqa: E402
from nup_packages import fmt, make_nup  # noqa: E402
from tools import nup_title, prebuilt  # noqa: E402
from tools.builder import games, gui_controls_table, keyboard_layout, saves, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, migrate, repo, tab_controls  # noqa: E402


FEFW_TITLE_INT = int(repo.FEFW_TITLE, 16)


def _fake_app(root, executable='FortunesWeave', bundle_id='org.macnativegames.fortunesweave', version='1.1.1', shaders='full'):
    app = Path(root) / "Fire Emblem Fortune's Weave.app"
    (app / 'Contents/MacOS').mkdir(parents=True)
    (app / 'Contents/Resources/totk').mkdir(parents=True)
    (app / 'Contents/MacOS' / executable).write_bytes(b'bin')
    (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
        'CFBundleExecutable': executable,
        'CFBundleIdentifier': bundle_id,
        'CFBundleShortVersionString': version,
        'MNGShaders': shaders,
    }))
    return app


class FefwLauncherAndPackagingTests(unittest.TestCase):
    def test_repo_and_launcher_catalog(self):
        self.assertEqual(repo.game_of_title(repo.FEFW_TITLE), 'fefw')
        self.assertEqual(repo.GAMES['fefw'], "Fire Emblem Fortune's Weave")
        self.assertEqual(games.PAGE_GAMES['fefw'].display_name, "Fire Emblem: Fortune's Weave")
        self.assertEqual(games.PAGE_GAMES['fefw'].app_name, "Fire Emblem Fortune's Weave")
        self.assertEqual(repo.GAME_FOLDERS['fefw'], ('fefw',))
        self.assertIn('org.macnativegames.fortunesweave', installed.bundle_ids())
        self.assertIn('fefw', games.PAGE_GAMES)
        self.assertEqual(games.PAGES['fefw'], ('controls', 'storage', 'saves'))
        self.assertEqual(games.PAGE_GAMES['fefw'].data_folder, 'FortunesWeave')
        self.assertIn('fefw', classify.PREBUILT_GAMES)
        self.assertIn('fefw', tab_controls.KEYMAP)
        self.assertTrue((ROOT / tab_controls.KEYMAP['fefw']).is_file())
        self.assertIn('fefw', keyboard_layout.PLAIN_GAMES)
        self.assertIn('fefw', gui_controls_table.NAMES)
        self.assertEqual(saves.PROFILE_ENV['fefw'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['fefw'], ('TOTK_SHADER_CACHE',))
        self.assertEqual(migrate.LEGACY['fefw'], 'FortunesWeave_build')

    def test_classify_and_plan_fefw_nup_and_dump(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            nup = make_nup(tmp_dir / 'fefw.nup', (FEFW_TITLE_INT + 0x800, fmt.KIND_UPDATE, nup_title.FEFW_VERSION))
            items = classify.classify([nup])
            self.assertEqual([(i.role, i.game, i.title) for i in items], [('nup', 'fefw', repo.FEFW_TITLE)])
            with mock.patch.object(classify, 'no_metal_compiler', return_value=False):
                plan = classify.plan(items)
            self.assertEqual((plan.game, plan.base, plan.blocks), ('fefw', str(nup.resolve()), []))
            self.assertFalse(plan.needs_keys)

            with mock.patch.object(classify, 'no_metal_compiler', return_value=True):
                blocked = classify.plan(items)
            self.assertEqual(blocked.tool_needs, ['metal'])
            self.assertIn('Metal', blocked.blocks[0])

            old_nup = make_nup(tmp_dir / 'fefw-old.nup', (FEFW_TITLE_INT + 0x800, fmt.KIND_UPDATE, 65536))
            bad_items = classify.classify([old_nup])
            self.assertEqual(bad_items[0].role, 'ignored')
            self.assertIn('v131072', bad_items[0].note)

            dump = tmp_dir / 'fefw-dump'
            exefs = dump / 'updates' / str(nup_title.FEFW_VERSION) / 'exefs'
            exefs.mkdir(parents=True)
            npdm = bytearray(0xa0)
            npdm[:4] = b'META'
            aci0_off, aci0_size = 0x80, 0x20
            npdm[0x70:0x78] = aci0_off.to_bytes(4, 'little') + aci0_size.to_bytes(4, 'little')
            npdm[aci0_off:aci0_off + 4] = b'ACI0'
            npdm[aci0_off + 0x10:aci0_off + 0x18] = FEFW_TITLE_INT.to_bytes(8, 'little')
            (exefs / 'main.npdm').write_bytes(bytes(npdm))
            (exefs.parent / 'romfs').mkdir()
            (exefs.parent / 'romfs/file.bin').write_bytes(b'x')
            dump_items = classify.classify([dump])
            self.assertEqual([(i.role, i.game, i.title) for i in dump_items], [('ns2_dump', 'fefw', repo.FEFW_TITLE)])

    def test_build_job_and_build_app_dispatch(self):
        req = {
            'plan': {'game': 'fefw', 'base': '/tmp/fefw.nup', 'keys': None, 'blocks': []},
            'output_dir': '/tmp/out',
            'work_root': '/tmp/work',
            'platform': 'macos',
        }
        script, argv, work, out, kind, game = build_job.command(req)
        self.assertEqual((script, kind, game), (repo.BUILD_APP, 'full', 'fefw'))
        self.assertEqual(work, Path('/tmp/work/fefw'))
        self.assertEqual(out, Path("/tmp/out/Fire Emblem Fortune's Weave.app"))
        self.assertNotIn('-k', argv)
        self.assertTrue(build_job.same_version({'game': 'fefw'}, {'game': 'fefw'}))

        with tempfile.TemporaryDirectory() as tmp:
            nup = make_nup(Path(tmp) / 'fw.nup', (FEFW_TITLE_INT + 0x800, fmt.KIND_UPDATE, nup_title.FEFW_VERSION))
            with mock.patch.object(build_app, 'build_fefw') as mocked_build:
                build_app.main([str(nup)])
            mocked_build.assert_called_once()

    def test_prebuilt_and_update_and_shader_update(self):
        self.assertIn('fefw-native', prebuilt.FEFW_PROGRAMS)
        self.assertIn('fefw-pool-sources-list', prebuilt.FEFW_PROGRAMS)
        self.assertIn('fefw-native', prebuilt.NAMES)
        self.assertIn('fefw-native', prebuilt.RUNTIME_NAMES)
        self.assertNotIn('fefw-pool-sources-list', prebuilt.RUNTIME_NAMES)

        self.assertEqual(shader_update.LISTS['fefw'], 'games/fefw/assets/shader_list.tsv')
        self.assertEqual(shader_update.TOOLS['fefw'], ROOT / 'games/fefw/scripts')

        with tempfile.TemporaryDirectory() as tmp:
            app = _fake_app(tmp)
            self.assertTrue(update_runtime.fefw_app(app))
            self.assertEqual(shader_update.identity(app), ('fefw', 'fefw'))
            with mock.patch.object(build_app, 'metal_compiler', return_value=('/usr/bin/metal', 'Apple')):
                with mock.patch.object(update_runtime, 'fefw_update_blocker', return_value=''), \
                     mock.patch.object(update_runtime, 'recorded_work_folder', create=True):
                    res = update_runtime.plan(app, work=Path(tmp) / 'w')
            self.assertEqual((res['game'], res['kind']), ('fefw', 'express'))

    def test_no_homebrew_paths_and_seed_image(self):
        text = (ROOT / 'games/fefw/Makefile').read_text() + (ROOT / 'games/fefw/build.py').read_text()
        for gone in ('opt/dav1d', 'libdav1d.dylib', 'llvm@23', 'llvm-objcopy', 'ffmpeg'):
            self.assertNotIn(gone, text)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            seed, libraries, output = root / 'seed', root / 'libs', root / 'res'
            seed.mkdir()
            libraries.mkdir()
            (seed / ('a' * 64 + '.variants')).write_bytes(b'[]')
            lib = 'b' * 64 + '.metallib'
            (libraries / lib).write_bytes(b'MTLB')
            (libraries / 'libraries-manifest.json').write_text(json.dumps({'files': [lib]}))
            mod = runpy.run_path(str(ROOT / 'games/fefw/build.py'))
            self.assertEqual(mod['write_shader_images'](seed, libraries, output), (1, 1))
            for img in ('shader-seed.img.000', 'shader-libs.img.000'):
                self.assertEqual((output / img).read_bytes()[:8], b'TOTKIMG1')

    def test_shader_list_rejects_synthetic_probe_rows(self):
        spec = importlib.util.spec_from_file_location('fefw_sl_test', ROOT / 'games/fefw/scripts/shader_list.py')
        sl = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sl)
        raw_probe = 'probe-border-0-1-0-0'.encode().hex().ljust(160, '0') + 'probe-border-0-1-0-1'.encode().hex().ljust(160, '0')
        raw_probe = raw_probe.ljust(2 * sl.SKEY_SIZE, '0')
        self.assertIsNone(sl.warm_row(['R', raw_probe]))
        self.assertIsNone(sl.warm_row(['B', raw_probe, '-', '1:7:0x1p-1,0x1p-1,0x1p-1,0x1p-1;']))
        self.assertNotIn('70726f62652d', (ROOT / 'games/fefw/assets/shader_list.tsv').read_text())

    def test_fefw_default_uncapped_fps_settings(self):
        hle = (ROOT / 'games/fefw/third_party/d2r_gfx/gfx/nvn/hle_nvn.c').read_text()
        self.assertIn('period=0', hle)
        self.assertIn('nvn_fps_lock_set(0)', (ROOT / 'games/fefw/runtime/settings_game.h').read_text())
        self.assertNotIn('DEFAULT_CAP_FPS', (ROOT / 'games/fefw/runtime/frontend.m').read_text())
        self.assertIn('displaySyncEnabled = wantSync', (ROOT / 'games/fefw/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text())


if __name__ == '__main__':
    unittest.main()
