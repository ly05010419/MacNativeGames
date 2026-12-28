"""MNG Launcher's Mods page for Ocarina of Time (2026-12-04, user: "做 12"). Its library and load folder are
OcarinaOfTime/mods/oot (the folder games/oot/app/launcher.m points TOTK_ROMFS_MODS at); the manifest is written by
Ocarina of Time's own make_mod_manifest.py (games/oot/scripts, loaded under its own module name, so Tears of the
Kingdom's copy is never shadowed); Apply never touches Tears of the Kingdom's files; a code patch is checked against
Ocarina of Time 1.1.1's main build id and goes into the next full build (no update file needed). A fake built app (no
game file), HOME inside the test folder as in test_builder_mods_botw."""
import os
from pathlib import Path
import shutil
import tempfile
import unittest
import zlib
from unittest.mock import patch

from test_mod_manifest import fake_romfs
from tools.builder import mod_add, mod_code, mod_library, mod_tools
from tools.builder.controller_mods import LATEST, ModsState, read_state
from tools.builder.games import OOT, PAGES, TOTK
from tools.builder.mod_library import Mod
from tools.builder.mod_tools import Validation
from tools.builder.ports import CommandRunner, RealClock
from tools.builder_jobs import code_mods, tab_mods

REPO = Path(__file__).resolve().parents[1]
FILES = {'Model/Player/Link.bfres.zs': b'original link', 'Layout/Title.blarc.zs': b'original title' * 40}
OOT_MAIN = 'e0f3ccfaf50065ae4ea01eb5aeb13b1a45da3348'


class Base(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        self.tmp = Path(tmp).resolve()
        home = patch.dict(os.environ, HOME=str(self.tmp / 'home'))
        home.start()
        self.addCleanup(home.stop)
        self.data = self.tmp / 'home/Library/Application Support/MacNativeGames'
        _, folder_tool = mod_tools.tools(REPO, 'oot')
        self.load = Path(folder_tool.mods_folder('oot'))
        self.app = self.tmp / 'Ocarina of Time.app'
        fake_romfs(self.app / 'Contents/Resources/totk/extracted/oot/romfs', FILES)
        self.runner = CommandRunner(RealClock())
        self.library = mod_library.open_library(self.data / 'OcarinaOfTime', 'oot', self.load)

    def source(self, name, files, exefs=None):
        root = self.tmp / 'mods' / name
        for path, data in files.items():
            (root / 'romfs' / path).parent.mkdir(parents=True, exist_ok=True)
            (root / 'romfs' / path).write_bytes(data)
        if exefs:
            (root / 'exefs').mkdir(parents=True)
            (root / 'exefs/fast-travel.pchtxt').write_text(exefs)
        return root

    def add(self, source):
        return mod_add.add(self.runner, REPO, self.app, 'oot', self.library, source)

    def apply(self):
        return mod_library.apply(REPO, OOT, self.app, 'oot', self.library, self.data)


def snapshot(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob('*')) if p.is_file()}


class SizeTables(Base):
    """Two mods that carry the resource size table, and a font larger than the game's: one table with room for all of it. The
    later mod's table used to replace the other's, and the game ended at start (crash reports 1732 and 1733, 2026-12-25)."""
    TABLE = 'System/Resource/ResourceSizeTable.Product.111.Nin_Ounce_NVN2.rsizetable.zs'
    FONT = 'Font2/Scalable/External.Nin_Ounce_NVN2.bfotf'

    def test_an_icon_font_beside_another_mods_table(self):
        import compression.zstd as zstd
        from tools.builder import restbl_merge
        font, actor = zlib.crc32(self.FONT.encode()), 0x10

        def table(**sizes):
            return zstd.compress(restbl_merge.write(1, 160, {font: sizes.get('font', 14856), actor: sizes.get('actor', 100)}, {}))
        game = self.app / 'Contents/Resources/totk/extracted/oot/romfs'
        shutil.rmtree(game)
        fake_romfs(game, {**FILES, self.TABLE: table(), self.FONT + '.zs': zstd.compress(b'f' * 14568)})
        icons = {self.FONT + '.zs': zstd.compress(b'g' * 15000)}
        for i, files in enumerate((icons, {self.TABLE: table(actor=170)}, {self.TABLE: table(actor=130)})):
            mod_library.set_enabled(self.library, self.add(self.source(f'm{i}', files))[0], True)
        self.assertFalse(any(mod.conflicts for mod in mod_library.mods(self.library)))   # merged, not "the lower one wins"
        result = self.apply()
        self.assertTrue(result.ok, result)
        _, _, sizes, _ = restbl_merge.parse(zstd.decompress((self.load / self.TABLE).read_bytes()))
        self.assertEqual(sizes, {font: 15008 + 264, actor: 170})


class Library(Base):
    def test_the_page_and_the_folder_are_ocarina_of_times(self):
        self.assertIn('mods', PAGES['oot'])
        self.assertEqual(LATEST['oot'], 'oot')
        self.assertEqual(self.load, self.data / 'OcarinaOfTime/mods/oot')     # games/oot/app/launcher.m's TOTK_ROMFS_MODS
        self.assertTrue(mod_tools.supported(REPO, OOT, 'oot'))
        self.assertFalse(mod_tools.supported(REPO, TOTK, 'oot'))               # another game's data folder

    def test_each_game_keeps_its_own_tools(self):
        oot_manifest, oot_folder = mod_tools.tools(REPO, 'oot')
        totk_manifest, totk_folder = mod_tools.tools(REPO, 'v143')
        self.assertIsNot(oot_manifest, totk_manifest)
        self.assertEqual(oot_manifest.APP_VERSIONS, ('oot',))
        self.assertIn('v143', totk_manifest.APP_VERSIONS)
        self.assertEqual(Path(totk_folder.mods_folder('v143')), self.data / 'TOTK/mods/v143')
        self.assertEqual(mod_tools.game_tree(REPO, 'oot'), REPO / 'games/oot')

    def test_apply_switch_off_and_on_never_touch_totk(self):
        totk = self.data / 'TOTK'
        (totk / 'mods/v143').mkdir(parents=True)
        (totk / 'mods/v143/manifest.tsv').write_text('theirs\n')
        before = snapshot(totk)
        [mod_id] = self.add(self.source('Playable Zelda', {'Model/Player/Link.bfres.zs': b'zelda'}))
        v = mod_library.validation(self.library, mod_id)
        self.assertEqual((v.valid, v.replaced, v.code), (True, 1, 'none'))
        mod_library.set_enabled(self.library, mod_id, True)
        result = self.apply()
        self.assertTrue(result.ok, result)
        self.assertEqual((self.load / 'Model/Player/Link.bfres.zs').read_bytes(), b'zelda')
        manifest = (self.load / 'manifest.tsv').read_text()
        self.assertIn('Model/Player/Link.bfres.zs\t5\t', manifest)            # path, size, its hash, the original's
        self.assertEqual(snapshot(totk), before)
        mod_library.set_enabled(self.library, mod_id, False)
        self.assertEqual(self.apply().reason, 'nothing')
        self.assertFalse(self.load.exists())                                  # set aside, in Ocarina of Time's folder
        self.assertEqual(snapshot(totk), before)

    def test_a_misspelt_path_is_not_valid(self):
        [mod_id] = self.add(self.source('Wrong case', {'model/Player/Link.bfres.zs': b'x'}))
        self.assertEqual(mod_library.validation(self.library, mod_id).reason, 'misspelt')

    def test_the_state_names_the_game_and_its_version(self):
        state = read_state(REPO, OOT, self.app, self.data)
        self.assertEqual((state.game, state.version_label, state.reason), ('oot', '1.1.1', ''))


class StagedApply(Base):
    """Apply's work before the swap done while the game plays (2026-12-07, the in-game install of OoT Character Select:
    the restart spent 25 s applying 6,904 files; user "做 123"): the Apply after the game closed only swaps it in, and
    does the whole Apply again when anything it rests on changed"""
    def setUp(self):
        super().setUp()
        [self.mod_id] = self.add(self.source('Playable Zelda', {'Model/Player/Link.bfres.zs': b'zelda'}))
        mod_library.set_enabled(self.library, self.mod_id, True)
        _, self.tool = mod_tools.tools(REPO, 'oot')
        self.staged = self.load.with_name(self.load.name + '.new')

    def stage(self):
        with patch.object(mod_library.game_state, 'game_running', return_value=True):   # the game plays on
            return mod_library.apply(REPO, OOT, self.app, 'oot', self.library, self.data, stage=True)

    def test_staging_while_the_game_plays_leaves_its_folder_alone(self):
        self.load.mkdir(parents=True)
        (self.load / 'theirs.txt').write_text('what the game loads now')
        result = self.stage()
        self.assertEqual((result.ok, result.reason), (True, 'staged'))
        self.assertEqual(snapshot(self.load), {'theirs.txt': b'what the game loads now'})
        self.assertEqual((self.staged / 'Model/Player/Link.bfres.zs').read_bytes(), b'zelda')
        self.assertTrue((self.staged / 'manifest.tsv').is_file())

    def test_the_apply_after_it_only_swaps_it_in(self):
        self.assertEqual(self.stage().reason, 'staged')
        with patch.object(self.tool, 'install', side_effect=AssertionError('the whole install ran again')):
            result = self.apply()
        self.assertTrue(result.ok, result)
        self.assertIn('only swapped in', result.lines[0])
        self.assertEqual((self.load / 'Model/Player/Link.bfres.zs').read_bytes(), b'zelda')
        self.assertTrue((self.load / mod_library.MARKER).is_file())
        self.assertFalse(self.staged.exists())

    def test_a_changed_mod_is_applied_in_full(self):
        self.stage()
        changed = self.library.path(self.mod_id) / 'romfs/Model/Player/Link.bfres.zs'
        changed.write_bytes(b'zelda 2')
        os.utime(changed, ns=(1, 1))
        result = self.apply()
        self.assertTrue(result.ok, result)
        self.assertNotIn('only swapped in', ' '.join(result.lines))
        self.assertEqual((self.load / 'Model/Player/Link.bfres.zs').read_bytes(), b'zelda 2')

    def test_a_staged_folder_touched_since_is_not_swapped_in(self):
        self.stage()
        (self.staged / 'Model/Player/Link.bfres.zs').write_bytes(b'not what was staged')
        result = self.apply()
        self.assertNotIn('only swapped in', ' '.join(result.lines))
        self.assertEqual((self.load / 'Model/Player/Link.bfres.zs').read_bytes(), b'zelda')

    def test_another_app_is_applied_in_full(self):
        self.stage()
        index = self.app / 'Contents/Resources/totk/extracted/oot/romfs/runtime-index.bin'
        os.utime(index, ns=(2, 2))
        self.assertNotIn('only swapped in', ' '.join(self.apply().lines))

    def test_a_whole_apply_drops_an_older_staging(self):
        self.stage()
        mod_library.set_enabled(self.library, self.mod_id, False)
        mod_library.set_enabled(self.library, self.mod_id, True)
        self.tool._drop_staged('oot')
        self.assertFalse(self.staged.exists())
        self.assertFalse(self.staged.with_name(self.staged.name + '.json').exists())

    def test_clones_replace_and_keep_times(self):
        source = self.tmp / 'a.bin'
        source.write_bytes(b'new')
        os.utime(source, ns=(5_000_000_000, 5_000_000_000))
        dest = self.tmp / 'b.bin'
        dest.write_bytes(b'old')
        mod_library.clone_file(source, dest)
        self.assertEqual(dest.read_bytes(), b'new')
        out = self.tmp / 'copy'
        out.mkdir()
        self.assertEqual(self.tool.copy_tree(self.tmp / 'mods', out), 1)
        copied = out / 'Playable Zelda/romfs/Model/Player/Link.bfres.zs'
        original = self.tmp / 'mods/Playable Zelda/romfs/Model/Player/Link.bfres.zs'
        self.assertEqual(copied.read_bytes(), b'zelda')
        self.assertEqual(copied.stat().st_mtime_ns, original.stat().st_mtime_ns)
        copied.write_bytes(b'changed')                     # a clone: the original stays
        self.assertEqual(original.read_bytes(), b'zelda')


class Code(Base):
    def test_a_patch_for_this_main_can_go_into_the_next_build(self):
        [mod_id] = self.add(self.source('Fast Travel', {}, f'@nsobid-{OOT_MAIN}\n@flag offset_shift 0x100\n@enabled\n10 00000000\n@stop\n'))
        v = mod_library.validation(self.library, mod_id)
        self.assertEqual((v.valid, v.reason, v.code), (False, 'no_romfs', 'ok'))   # code only: nothing to Apply, a build merges it
        mod_code.set_code(self.library, mod_id, True, v)
        mod_library.save(self.library)
        self.assertEqual(mod_code.planned(self.library, 'oot', False), (mod_id,))   # no update file needed
        extra, record = code_mods.compose({'game': 'oot'}, self.tmp / 'home')
        self.assertEqual(extra[0], '--mod')
        self.assertTrue((Path(extra[1]) / 'exefs').is_dir())
        self.assertIsNotNone(record)

    def test_a_patch_for_another_build_is_marked(self):
        [mod_id] = self.add(self.source('Other', {'Model/Player/Link.bfres.zs': b'x'}, '@nsobid-' + '11' * 20 + '\n'))
        v = mod_library.validation(self.library, mod_id)
        self.assertEqual((v.valid, v.code, mod_code.includable(v)), (True, 'other_build', False))

    def test_switched_on_code_goes_into_the_express_update(self):
        # 2026-12-04 a full build merged it; since 2026-12-07 the express update makes main again (update_runtime.py
        # --code-mod, games/oot/build.py code_steps): the rest of the app does not depend on main
        self.app.mkdir(parents=True, exist_ok=True)
        home = self.tmp / 'home'
        self.assertEqual(code_mods.update_arguments('oot', home, self.app), ([], None))         # no code either way
        [mod_id] = self.add(self.source('Fast Travel', {}, f'@nsobid-{OOT_MAIN}\n@flag offset_shift 0x100\n@enabled\n10 00000000\n@stop\n'))
        mod_code.set_code(self.library, mod_id, True, mod_library.validation(self.library, mod_id))
        mod_library.save(self.library)
        self.assertTrue(code_mods.pending({'game': 'oot'}, home, self.app))
        extra, record = code_mods.update_arguments('oot', home, self.app)
        self.assertEqual(extra[0], '--code-mod')
        self.assertTrue((Path(extra[1]) / 'exefs').is_dir())
        record(self.app)                                                                       # what a successful update writes
        self.assertFalse(code_mods.pending({'game': 'oot'}, home, self.app))
        self.assertEqual(code_mods.update_arguments('oot', home, self.app), ([], None))
        mod_code.set_code(self.library, mod_id, False, mod_library.validation(self.library, mod_id))   # switched off again
        mod_library.save(self.library)
        extra, record = code_mods.update_arguments('oot', home, self.app)
        self.assertEqual(extra, ['--no-code-mod'])
        record(self.app)
        self.assertFalse(code_mods.pending({'game': 'oot'}, home, self.app))
        self.assertEqual(code_mods.update_arguments('totk', home, self.app), ([], None))        # TotK: still the full build
        src = (REPO / 'tools/builder_jobs/build_job.py').read_text()
        self.assertIn("(plan['game'] in code_mods.UPDATE_MERGES or not code_mods.pending(plan, home, out))", src)
        self.assertIn("code_mods.update_arguments(game, home, out)", src)

    def test_no_code_folder_without_switched_on_code(self):
        self.assertEqual(code_mods.compose({'game': 'oot'}, self.tmp / 'home')[0], [])


class Page(unittest.TestCase):
    """The page's words for Ocarina of Time: its version and its build, not Tears of the Kingdom's 1.4.3 update file."""

    def setUp(self):
        env = patch.dict(os.environ, MNG_LANG='en')
        env.start()
        self.addCleanup(env.stop)

    def state(self, *mods, **fields):
        return ModsState('oot', 'Ocarina of Time', '1.1.1', Path('/A.app'), mods=mods, **fields)

    def test_code_texts_are_ocarina_of_times(self):
        v = Validation(True, '', 1, 0, code='ok')
        view = tab_mods.view(self.state(Mod('a', 'Fast Travel', False, v), code_next=('Fast Travel',)))
        self.assertIn(tab_mods.say('code.ok.oot'), view['mods'][0]['details'])
        self.assertNotIn('1.4.3', ' '.join(view['mods'][0]['details']) + view['code_line'])
        self.assertIn('an express update is enough', view['code_line'])     # update_runtime.py --code-mod (2026-12-07)
        totk = tab_mods.view(ModsState('totk', 'Tears of the Kingdom', '1.4.3', Path('/T.app'), code_next=('x',)))
        self.assertIn('1.4.3 update file', totk['code_line'])                  # Tears of the Kingdom's wording is kept

    def test_character_select_is_offered_until_it_is_on_the_page(self):
        offer = tab_mods.view(self.state())['offer']
        self.assertEqual(offer['install'], 'character-select')
        self.assertIn('One click', offer['text'])
        v = Validation(True, '', 1, 0, code='ok')
        self.assertIsNone(tab_mods.view(self.state(Mod('a', 'OoT Character Select', True, v)))['offer'])
        self.assertIsNone(tab_mods.view(ModsState('totk', 'Tears of the Kingdom', '1.4.3', Path('/T.app')))['offer'])


if __name__ == '__main__':
    unittest.main()
