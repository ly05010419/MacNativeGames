"""Fire Emblem: Fortune's Weave in MNG Launcher: Switch 2 .nup / dump classification, build and update dispatch,
Controls / Storage / Saves pages (FortunesWeave/ data folder, work_prune safe_clean, FortunesWeave/game-slot), and
open-source Launcher contract checks."""
import fcntl
import os
import plistlib
import shutil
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
from tools import nup_title  # noqa: E402
from tools.builder import game_state, games, saves, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tab_controls, tabs  # noqa: E402

FEFW_TITLE_INT = int(repo.FEFW_TITLE, 16)


def _fefw_app(folder, work=None):
    app = Path(folder) / "Fire Emblem Fortune's Weave.app"
    (app / 'Contents/MacOS').mkdir(parents=True)
    (app / 'Contents/Resources/totk').mkdir(parents=True)
    (app / 'Contents/MacOS/FortunesWeave').write_bytes(b'bin')
    info = {
        'CFBundleDisplayName': "Fire Emblem: Fortune's Weave",
        'CFBundleExecutable': 'FortunesWeave',
        'CFBundleIdentifier': 'org.macnativegames.fortunesweave',
        'CFBundleShortVersionString': '1.1.1',
        'MNGShaders': 'full',
    }
    if work is not None:
        info['MNGWorkFolder'] = str(work)
    (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    return app


class FefwLauncher(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.home = self.tmp / 'home'
        self.home.mkdir()
        self.work = self.tmp / 'fefw-work'
        self.work.mkdir()
        self.app = _fefw_app(self.tmp, work=self.work)

    def test_catalog_names_have_no_colon_in_bundle_or_backup_paths(self):
        self.assertEqual(repo.GAMES['fefw'], "Fire Emblem Fortune's Weave")
        self.assertNotIn(':', repo.GAMES['fefw'])
        spec = games.PAGE_GAMES['fefw']
        self.assertEqual(spec.display_name, "Fire Emblem: Fortune's Weave")
        self.assertEqual(spec.app_name, "Fire Emblem Fortune's Weave")
        self.assertNotIn(':', spec.app_name)
        self.assertEqual(spec.bundle_id, 'org.macnativegames.fortunesweave')
        self.assertEqual(spec.data_folder, 'FortunesWeave')
        self.assertEqual(games.PAGES['fefw'], ('controls', 'storage', 'saves'))
        self.assertIn(spec.bundle_id, installed.bundle_ids())

    def test_classify_nup_and_chinese_messages_use_official_title(self):
        old_nup = make_nup(self.tmp / 'fefw-old.nup', (FEFW_TITLE_INT + 0x800, fmt.KIND_UPDATE, 65536))
        good_nup = make_nup(self.tmp / 'fefw.nup', (FEFW_TITLE_INT + 0x800, fmt.KIND_UPDATE, nup_title.FEFW_VERSION))
        with mock.patch.dict(os.environ, {'MNG_LANG': 'zh'}):
            bad = classify.classify([old_nup])
            self.assertEqual(bad[0].role, 'ignored')
            self.assertIn('火焰纹章：万缕千丝', bad[0].note)
            self.assertNotIn('万紫千红', bad[0].note)
            good = classify.classify([good_nup])
            with mock.patch.object(classify, 'no_metal_compiler', return_value=True):
                blocked = classify.plan(good)
            self.assertEqual(blocked.tool_needs, ['metal'])
            self.assertIn('火焰纹章：万缕千丝', blocked.blocks[0])
            self.assertNotIn('万紫千红', blocked.blocks[0])

    def test_build_and_update_commands(self):
        req = {
            'plan': {'game': 'fefw', 'base': str(self.tmp / 'fw.nup'), 'keys': None, 'blocks': []},
            'output_dir': str(self.tmp / 'Apps'),
            'work_root': str(self.tmp / 'work'),
            'platform': 'macos',
        }
        script, argv, work, out, kind, game = build_job.command(req)
        self.assertEqual((script, kind, game), (repo.BUILD_APP, 'full', 'fefw'))
        self.assertEqual(work, self.tmp / 'work/fefw')
        self.assertEqual(out, self.tmp / "Apps/Fire Emblem Fortune's Weave.app")
        self.assertNotIn('-k', argv)
        self.assertTrue(build_job.same_version({'game': 'fefw'}, {'game': 'fefw'}))

        with mock.patch.object(build_app, 'metal_compiler', return_value=('/usr/bin/metal', 'Apple')), \
             mock.patch.object(update_runtime, 'fefw_update_blocker', return_value=''):
            up = update_runtime.plan(self.app)
        self.assertEqual((up['game'], up['kind'], up['work']), ('fefw', 'express', str(self.work)))
        self.assertEqual(shader_update.identity(self.app), ('fefw', 'fefw'))

    def test_controls_storage_and_saves_pages(self):
        for unsupported in ('settings', 'mods'):
            res = tabs.call(unsupported, 'state', self.app, home=self.home)
            self.assertFalse(res['ok'])
            self.assertIn(unsupported, res['error'])

        ctx = tabs.context(self.app, self.home)
        data_dir = self.home / 'Library/Application Support/MacNativeGames/FortunesWeave'
        self.assertEqual(ctx.data_dir, data_dir)

        # Controls: controller state + keyboard map from games/fefw/runtime/keyboard_map.h
        self.assertTrue((ROOT / tab_controls.KEYMAP['fefw']).is_file())
        ctrl = tabs.call('controls', 'state', self.app, home=self.home)
        self.assertTrue(ctrl['ok'], ctrl)
        self.assertEqual(ctrl['result']['game'], 'fefw')
        kb = tabs.call('controls', 'keyboard', self.app, home=self.home)
        self.assertTrue(kb['ok'], kb)
        titles = {a['id']: a['title'] for a in kb['result']['actions']}
        self.assertEqual([titles[b] for b in 'abxy'], ['A', 'B', 'X', 'Y'])

        # Storage: recorded work folder is prunable (games/fefw/work_prune.py), shader cache is FortunesWeave/shader-cache
        st = tabs.call('storage', 'state', self.app, home=self.home)
        self.assertTrue(st['ok'], st)
        folders = {f['id']: f for f in st['result']['folders']}
        self.assertEqual(folders['work']['path'], str(self.work))
        self.assertTrue(folders['work']['prunable'])
        self.assertEqual(folders['shader']['path'], str(data_dir / 'shader-cache'))
        self.assertEqual(storage.SHADER_ENV['fefw'], ('TOTK_SHADER_CACHE',))

        # Saves: profile path, colon-free backup root, and FortunesWeave/game-slot lock detection
        sv = tabs.call('saves', 'state', self.app, home=self.home)
        self.assertTrue(sv['ok'], sv)
        self.assertEqual(sv['result']['sources'][0]['path'], str(data_dir / 'profile'))
        self.assertEqual(sv['result']['sources'][0]['title_id'], repo.FEFW_TITLE)
        self.assertNotIn(':', Path(sv['result']['root']).name)
        self.assertEqual(saves.PROFILE_ENV['fefw'], 'TOTK_PROFILE_DIR')
        self.assertEqual(game_state.slot_dir(data_dir), data_dir / 'game-slot')

        slot = data_dir / 'game-slot'
        slot.mkdir(parents=True)
        (slot / 'lock').write_text('')
        with open(slot / 'lock') as fd:
            fcntl.flock(fd, fcntl.LOCK_EX)
            try:
                sv_running = tabs.call('saves', 'state', self.app, home=self.home)
                self.assertTrue(sv_running['result']['running'])
            finally:
                fcntl.flock(fd, fcntl.LOCK_UN)

    def test_app_launcher_and_runtime_env_contract(self):
        launcher = (ROOT / 'games/fefw/app/launcher.m').read_text()
        for var in ('TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE', 'TOTK_CONTROLS', 'TOTK_GAME_SLOT_DIR'):
            self.assertIn(var, launcher)
        gv = (ROOT / 'games/fefw/runtime/game_version.h').read_text()
        self.assertIn('#define GAME_FOLDER "FortunesWeave"', gv)
        self.assertIn('#define GAME_INBOX_ID "fefw"', gv)


if __name__ == '__main__':
    unittest.main()
