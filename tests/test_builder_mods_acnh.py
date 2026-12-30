"""MNG Launcher's Mods page for Animal Crossing: New Horizons: its library and load folder are
ACNH-3.0.3/mods/acnh303 (the folder acnh_app_launcher.c points TOTK_ROMFS_MODS at); the manifest is written by Animal
Crossing's own make_mod_manifest.py (games/acnh/scripts, loaded under its own module name, so Tears of the Kingdom's copy
is never shadowed); Apply never touches Tears of the Kingdom's files; a code patch is marked not_for_game (only romfs/
is used). A fake built app (no game file), HOME inside the test folder as in test_builder_mods_oot."""
import os
from pathlib import Path
import plistlib
import shutil
import tempfile
import unittest
from unittest.mock import patch

from test_mod_manifest import fake_romfs
from tools.builder import mod_add, mod_library, mod_tools
from tools.builder.controller_mods import LATEST, read_state
from tools.builder.games import ACNH, PAGES, TOTK
from tools.builder.ports import CommandRunner, RealClock
from tools.builder_jobs import tab_mods

REPO = Path(__file__).resolve().parents[1]
FILES = {'Pack/StaticParam.pack': b'original pack', 'Bcsv/NpcInterest.bcsv': b'original bcsv' * 20}


class Base(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        self.tmp = Path(tmp).resolve()
        home = patch.dict(os.environ, HOME=str(self.tmp / 'home'))
        home.start()
        self.addCleanup(home.stop)
        self.data = self.tmp / 'home/Library/Application Support/MacNativeGames'
        _, folder_tool = mod_tools.tools(REPO, 'acnh303')
        self.load = Path(folder_tool.mods_folder('acnh303'))
        self.app = self.tmp / 'Animal Crossing New Horizons.app'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps(
            {'CFBundleIdentifier': 'org.macnativegames.acnh', 'CFBundleShortVersionString': '3.0.3'}))
        fake_romfs(self.app / 'Contents/Resources/game/romfs', FILES)
        self.runner = CommandRunner(RealClock())
        self.library = mod_library.open_library(self.data / 'ACNH-3.0.3', 'acnh303', self.load)

    def source(self, name, files, exefs=None):
        root = self.tmp / 'mods' / name
        for path, data in files.items():
            (root / 'romfs' / path).parent.mkdir(parents=True, exist_ok=True)
            (root / 'romfs' / path).write_bytes(data)
        if exefs:
            (root / 'exefs').mkdir(parents=True)
            (root / 'exefs/mod.pchtxt').write_text(exefs)
        return root

    def add(self, source):
        return mod_add.add(self.runner, REPO, self.app, 'acnh303', self.library, source)

    def apply(self):
        return mod_library.apply(REPO, ACNH, self.app, 'acnh303', self.library, self.data)


def snapshot(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob('*')) if p.is_file()}


class Library(Base):
    def test_the_page_and_the_folder_are_animal_crossings(self):
        self.assertIn('mods', PAGES['acnh'])
        self.assertEqual(LATEST['acnh'], 'acnh303')
        self.assertEqual(self.load, self.data / 'ACNH-3.0.3/mods/acnh303')
        self.assertTrue(mod_tools.supported(REPO, ACNH, 'acnh303'))
        self.assertFalse(mod_tools.supported(REPO, TOTK, 'acnh303'))               # another game's data folder

    def test_each_game_keeps_its_own_tools(self):
        acnh_manifest, _ = mod_tools.tools(REPO, 'acnh303')
        totk_manifest, _ = mod_tools.tools(REPO, 'v143')
        self.assertIsNot(acnh_manifest, totk_manifest)
        self.assertEqual(acnh_manifest.APP_VERSIONS, ('acnh121', 'acnh301', 'acnh303'))
        self.assertEqual(mod_tools.game_tree(REPO, 'acnh303'), REPO / 'games/acnh')

    def test_apply_switch_off_and_on_never_touch_totk(self):
        totk = self.data / 'TOTK'
        (totk / 'mods/v143').mkdir(parents=True)
        (totk / 'mods/v143/manifest.tsv').write_text('theirs\n')
        before = snapshot(totk)
        [mod_id] = self.add(self.source('Better Pack', {'Pack/StaticParam.pack': b'modded pack'}))
        v = mod_library.validation(self.library, mod_id)
        self.assertEqual((v.valid, v.replaced, v.code), (True, 1, 'none'))
        mod_library.set_enabled(self.library, mod_id, True)
        result = self.apply()
        self.assertTrue(result.ok, result)
        self.assertEqual((self.load / 'Pack/StaticParam.pack').read_bytes(), b'modded pack')
        manifest = (self.load / 'manifest.tsv').read_text()
        self.assertIn('Pack/StaticParam.pack\t11\t', manifest)                 # path, size, its hash, the original's
        self.assertEqual(snapshot(totk), before)
        mod_library.set_enabled(self.library, mod_id, False)
        self.assertEqual(self.apply().reason, 'nothing')
        self.assertFalse(self.load.exists())                                  # set aside, in Animal Crossing's folder
        self.assertEqual(snapshot(totk), before)

    def test_a_misspelt_path_is_not_valid(self):
        [mod_id] = self.add(self.source('Wrong case', {'pack/StaticParam.pack': b'x', 'Bcsv/NpcInterest.bcsv': b'y'}))
        self.assertEqual(mod_library.validation(self.library, mod_id).reason, 'misspelt')

    def test_the_state_names_the_game_and_its_version(self):
        state = read_state(REPO, ACNH, self.app, self.data)
        self.assertEqual((state.game, state.version_label, state.reason), ('acnh', '3.0.3', ''))

    def test_code_patches_are_not_used(self):
        [mod_id] = self.add(self.source('Code only', {}, exefs='@nsobid-' + '11' * 20 + '\n'))
        v = mod_library.validation(self.library, mod_id)
        self.assertEqual((v.valid, v.reason, v.code), (False, 'no_romfs', 'not_for_game'))
        state = read_state(REPO, ACNH, self.app, self.data)
        view = tab_mods.view(state)
        self.assertTrue(any('Animal Crossing' in d for d in view['mods'][0]['details']) or view['mods'][0]['valid'] is False)


if __name__ == '__main__':
    unittest.main()
