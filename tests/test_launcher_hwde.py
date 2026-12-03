"""Hyrule Warriors: Definitive Edition in MNG Launcher (epic HWDE, story S10): its Saves page reads the save the
game actually writes, a restore refuses while the game holds its own lock, and its Storage page shows the build's
work folder and no shader cache, because that cache ships inside the signed app.

Two things set this port apart from every other entry in the catalogue, and both are its launcher's
(games/hwde/app/launcher.c), not a choice made here:

  - it keeps its files in ~/Library/Application Support/Hyrule Warriors Definitive Edition, not under
    MacNativeGames/, and the variable that moves them (DM_HWDE_PROFILE) names that folder, not the save: the save
    is save/ inside it, beside temp/ and session.lock;
  - DM_MSL_DIR is set unconditionally to <app>/Contents/Resources/game/shader-cache, so there is no external
    shader cache at all. Offering one would be a Clean button for a path inside the bundle.

The lock is the part that cannot be read off the code and believed: a lock path that is wrong does not fail, it
answers "the game is not running", and the page would then restore over a save the game is about to write back.
So the controls here take the real lock with flock from another process and ask the page.
"""
import plistlib
import re
import sys
import shutil
import tempfile
import unittest
import unittest.mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import game_state, games, saves, storage  # noqa: E402
from tools.builder_jobs import tab_saves, tabs  # noqa: E402

TITLE, VERSION = '0100AE00096EA000', 65536
LAUNCHER = ROOT / 'games/hwde/app/launcher.c'
BUILD = ROOT / 'games/hwde/scripts/build_hwde.py'


class TheEntry(unittest.TestCase):
    """The catalogue entry, against the launcher and the build script it describes."""

    def test_the_entry_matches_the_game_it_names(self):
        spec = games.HWDE
        self.assertEqual(spec.title_id, TITLE)
        self.assertEqual(spec.bundle_id, 'org.macnativegames.hwde')
        self.assertEqual([v.display for v in spec.versions], ['1.0.1'])
        build = BUILD.read_text()
        self.assertIn("'CFBundleIdentifier': 'org.macnativegames.hwde'", build)
        self.assertIn("APP_NAME = 'Hyrule Warriors: Definitive Edition'", build)

    def test_it_is_served_by_the_pages_but_is_not_a_build_app_game(self):
        """GAMES is build_app.py's catalogue; this game is built by its own script, as OOT and the rest are."""
        self.assertIn('hwde', games.PAGE_GAMES)
        self.assertNotIn('hwde', games.GAMES)
        self.assertEqual(games.PAGES['hwde'], ('storage', 'saves'))

    def test_the_folder_the_entry_names_is_the_one_the_launcher_makes(self):
        launcher = LAUNCHER.read_text()
        self.assertIn('"Library/Application Support/Hyrule Warriors Definitive Edition"', launcher)
        self.assertEqual(games.HWDE.data_root, 'Hyrule Warriors Definitive Edition')
        self.assertEqual(games.data_dir(games.HWDE, '/home'),
                         Path('/home/Library/Application Support/Hyrule Warriors Definitive Edition'))

    def test_the_save_is_the_subfolder_the_launcher_writes_never_the_root(self):
        """The root also holds temp/ and session.lock: a backup of the root would carry the lock file."""
        launcher = LAUNCHER.read_text()
        self.assertIn('join(save, sizeof save, run, "save");', launcher)
        self.assertEqual(games.HWDE.save_folder, 'save')
        self.assertEqual(saves.profile_dir(games.HWDE, '/home', {}),
                         Path('/home/Library/Application Support/Hyrule Warriors Definitive Edition/save'))

    def test_the_variable_names_the_folder_not_the_save(self):
        """DM_HWDE_PROFILE is the game's folder; the save is still save/ inside it. The other ports' variable
        names the profile folder itself, which is why this one needs its own rule rather than the dict entry."""
        self.assertIn('getenv("DM_HWDE_PROFILE")', LAUNCHER.read_text())
        self.assertEqual(saves.PROFILE_ENV['hwde'], 'DM_HWDE_PROFILE')
        self.assertEqual(saves.profile_dir(games.HWDE, '/home', {'DM_HWDE_PROFILE': '/disposable'}),
                         Path('/disposable/save'))

    def test_the_convention_games_are_untouched(self):
        """This entry adds a rule; it must not move anybody else's save."""
        home = '/home'
        self.assertEqual(saves.profile_dir(games.TOTK, home, {}),
                         Path('/home/Library/Application Support/MacNativeGames/TOTK/profile'))
        self.assertEqual(saves.profile_dir(games.TOTK, home, {'TOTK_PROFILE_DIR': '/elsewhere'}), Path('/elsewhere'))
        self.assertEqual(game_state.lock_file(games.data_dir(games.TOTK, home)),
                         Path('/home/Library/Application Support/MacNativeGames/TOTK/game-slot/lock'))
        self.assertEqual(game_state.lock_file(games.data_dir(games.OOT, home)),   # OOT takes TOTK's slot
                         Path('/home/Library/Application Support/MacNativeGames/TOTK/game-slot/lock'))


class Pages(unittest.TestCase):
    """The pages over a disposable home: a real app bundle, a real save, real backups."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.home = self.tmp / 'home'
        self.app = self.tmp / 'Hyrule Warriors Definitive Edition.app'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': 'org.macnativegames.hwde', 'MNGWorkFolder': str(self.tmp / 'work')}))
        self.root = self.home / 'Library/Application Support/Hyrule Warriors Definitive Edition'
        self.save = self.root / 'save'
        self.save.mkdir(parents=True)
        (self.save / 'slot0.dat').write_bytes(b'progress' * 64)
        (self.save / 'system.bin').write_bytes(b'\x01\x02\x03')
        (self.root / 'temp').mkdir()
        self.lock = self.root / 'session.lock'
        self.lock.write_bytes(b'')

    def ctx(self):
        return tabs.context(self.app, self.home)

    def test_the_page_finds_this_game_and_its_own_folder(self):
        ctx = self.ctx()
        self.assertEqual(ctx.spec.id, 'hwde')
        self.assertEqual(ctx.data_dir, self.root)

    def test_the_listing_reads_the_save_the_game_wrote(self):
        state = tab_saves.state(self.ctx())
        profile = [s for s in state['sources'] if s['kind'] == 'profile']
        self.assertEqual(len(profile), 1, state['sources'])
        self.assertEqual(Path(profile[0]['path']), self.save)
        self.assertTrue(profile[0]['can_backup'])
        self.assertEqual(profile[0]['files'], 2)
        self.assertEqual(profile[0]['bytes'], 8 * 64 + 3)

    def test_the_listing_does_not_take_the_lock_or_the_temp_folder_for_a_save(self):
        """Reading the root instead of save/ would list session.lock and temp/ among the save's files. The page
        only counts them, so the control is on the model's own listing, which is what the count comes from."""
        names = [f.path for f in saves.source(games.HWDE, self.home, {}).files]
        self.assertEqual(sorted(names), ['slot0.dat', 'system.bin'])
        self.assertNotIn('session.lock', names)
        self.assertFalse([n for n in names if n.startswith('temp/')], names)

    def test_backup_then_restore_puts_the_same_bytes_back(self):
        ctx = self.ctx()
        made = tab_saves.backup(ctx, 'profile', label='control')['backup']
        folder = Path(made['path'])
        self.assertTrue((folder / 'backup.json').is_file())
        (self.save / 'slot0.dat').write_bytes(b'overwritten')
        (self.save / 'added-after.dat').write_bytes(b'kept')
        plan = tab_saves.plan(ctx, str(folder))
        done = tab_saves.restore(ctx, str(folder), plan['plan_id'])
        self.assertEqual((self.save / 'slot0.dat').read_bytes(), b'progress' * 64)
        self.assertEqual((self.save / 'system.bin').read_bytes(), b'\x01\x02\x03')
        # A restore never deletes what the backup does not hold, and copies the current save first.
        self.assertEqual((self.save / 'added-after.dat').read_bytes(), b'kept')
        self.assertTrue([p for p in tab_saves.backup_root(ctx).iterdir() if 'pre-restore' in p.name], done)

    def test_a_backup_of_this_game_lands_in_its_own_folder(self):
        ctx = self.ctx()
        tab_saves.backup(ctx, 'profile', label='control')
        self.assertEqual(tab_saves.backup_root(ctx).name, games.HWDE.app_name)


class TheCatalogue(unittest.TestCase):
    """Reaching those pages from the real Launcher. They hang off the game's case in the Cover Flow
    (HomePage.swift: the page opens under the case the player opened), so four things have to agree or the
    pages exist and nobody can press them: the window's list of cases, the window's pages per game, the
    Launcher's own list of app bundles, and update_runtime.py, which is what tells the window a found app is
    this game at all. Nothing here claims the game plays from the Launcher: its case says "Mac - early" and
    the only buttons the pages give are Storage and Saves."""

    SWIFT = ROOT / 'launcher/Sources/MNGBuilder'

    def test_the_window_shows_a_case_for_it(self):
        """In GameCatalog.all itself, not merely somewhere in the file: the name, platforms and colour cases
        name it too, so reading the whole file passed with the case list empty (sabotage H, 2026-12-03)."""
        self.assertIn('hwde', self.catalog('all'))

    def catalog(self, name):
        """One of GameCatalog's lists, as the window reads it. The // comments between the batches are cut
        first: splitting on commas alone pulled a comment and the id after it in as one word."""
        swift = (self.SWIFT / 'GameStrings.swift').read_text()
        start = swift.index(f'static let {name}')
        body = swift[swift.index('[', start) + 1:swift.index(']', start)]
        code = '\n'.join(line.split('//')[0] for line in body.splitlines())
        return re.findall(r'"([^"]+)"', code)

    def test_the_case_has_a_name_a_platforms_line_and_colours(self):
        """A case with no entry in these falls through to a default that would promise Switch 2."""
        swift = (self.SWIFT / 'GameStrings.swift').read_text()
        self.assertIn('case "hwde": return s("Hyrule Warriors: Definitive Edition"', swift)
        self.assertIn('case "hwde": return s("Mac \u00b7 early"', swift)
        self.assertIn('case "hwde": return [Color(', swift)

    def test_it_promises_no_iphone_build(self):
        self.assertNotIn('hwde', self.catalog('onIPhone'))

    def test_the_window_and_python_agree_on_which_pages(self):
        swift = (self.SWIFT / 'Model.swift').read_text()
        self.assertIn('"hwde": ["storage", "saves"]', swift)
        self.assertEqual(games.PAGES['hwde'], ('storage', 'saves'))

    def test_the_launcher_looks_for_its_app(self):
        from tools.builder_jobs import installed
        self.assertIn('org.macnativegames.hwde', installed.PORT_BUNDLES)
        self.assertIn('org.macnativegames.hwde', installed.bundle_ids())

    def test_update_runtime_names_it_and_asks_for_a_full_build(self):
        """What makes a found app this game for the window (installed.plan reads update_runtime --plan). Its build
        takes an extracted root, so there is no update without the game files, as with every other port."""
        import update_runtime
        self.assertEqual(update_runtime.FULL_BUILD_ONLY['org.macnativegames.hwde'],
                         ('hwde', 'Hyrule Warriors: Definitive Edition'))
        self.assertEqual(update_runtime.FULL_BUILD_VERSIONS['hwde'], {'1.0.1': 'v65536'})

    def test_the_version_the_table_names_is_the_one_this_game_builds(self):
        import update_runtime
        display, title = update_version()
        self.assertEqual(title, f'v{VERSION}')
        self.assertEqual(update_runtime.FULL_BUILD_VERSIONS['hwde'], {display: title})
        self.assertEqual([v.display for v in games.HWDE.versions], [display])

    def test_no_page_is_offered_that_does_not_work(self):
        """Controls and Settings are not offered: its runtime has no keyboard_map.h for the key test, and its
        settings are the game's own panel. A page in the list with nothing behind it is a button that fails."""
        for page in ('controls', 'settings', 'mods'):
            self.assertNotIn(page, games.PAGES['hwde'])


def update_version():
    """The title version games/hwde builds and the display version it shows, read from its own pins rather than
    repeated here: the table in update_runtime.py turns one into the other, so both have to come from the pins."""
    import json
    pins = json.loads((ROOT / 'games/hwde/assets/expected-1.0.1.json').read_text())
    return pins['version'], f"v{pins['version_code']}"


if __name__ == '__main__':
    unittest.main()
