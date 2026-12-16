"""A runtime update run without --work uses the work folder the app records (MNGWorkFolder), not a new one next to the app.

2026-11-11: an update of the desktop Tears of the Kingdom app without --work made a second 2.2 GB TOTK_build in the folder
that holds the apps (the one for what must be kept), and the updated app then recorded it, although the app recorded the
work folder of its build. The in-app hint tells players to run `update_runtime.py "<app>"` without --work, so this is the
path players take too. Every build and update records the folder (build_app.record_update_source).
"""
import plistlib
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402


def app_with(folder, info):
    app = Path(folder) / 'Tears of the Kingdom.app'
    (app / 'Contents').mkdir(parents=True)
    (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    return app


class RecordedWorkFolder(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.base = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_the_recorded_folder_is_used(self):
        work = self.base / 'scratch/build/totk'; work.mkdir(parents=True)
        app = app_with(self.base / 'apps', {'MNGWorkFolder': str(work)})
        folder, why = build_app.recorded_work_folder(app, 'TOTK_build')
        self.assertEqual(folder, work.resolve())
        self.assertIn('recorded', why)

    def test_an_app_without_a_record_falls_back_next_to_it(self):
        app = app_with(self.base / 'apps', {})
        folder, why = build_app.recorded_work_folder(app, 'TOTK_build')
        self.assertEqual(folder, app.parent / 'TOTK_build')
        self.assertIn('records no work folder', why)

    def test_a_deleted_work_folder_is_made_again_where_it_was(self):
        # a player deleted the work folder to free space: the app carries its game data, so a new one there is enough
        work = self.base / 'work/totk'; work.parent.mkdir(parents=True)
        app = app_with(self.base / 'apps', {'MNGWorkFolder': str(work)})
        folder, why = build_app.recorded_work_folder(app, 'TOTK_build')
        self.assertEqual(folder, work)
        self.assertIn('made again', why)
        self.assertFalse((app.parent / 'TOTK_build').exists())

    def test_a_work_folder_on_a_missing_disk_is_an_error_not_a_new_folder_next_to_the_app(self):
        # Pokopia 11-11: the app recorded a folder on a volume deleted since; the fallback would have made one among the apps
        volumes = self.base / 'Volumes'
        volumes.mkdir()
        app = app_with(self.base / 'apps', {'MNGWorkFolder': str(volumes / 'old-volume/build/work')})
        with self.assertRaisesRegex(build_app.BuildError, 'old-volume.*not connected.*connect that disk.*--work'):
            build_app.recorded_work_folder(app, 'TOTK_build', volumes=volumes)
        self.assertFalse((app.parent / 'TOTK_build').exists())
        self.assertFalse((volumes / 'old-volume').exists(), 'a folder was made where the disk would be mounted')

    def test_a_folder_left_where_a_disk_was_mounted_is_not_the_disk(self):
        volumes = self.base / 'Volumes'
        (volumes / 'old-volume').mkdir(parents=True)   # an empty folder macOS left behind: nothing is mounted there
        app = app_with(self.base / 'apps', {'MNGWorkFolder': str(volumes / 'old-volume/build/work')})
        with self.assertRaisesRegex(build_app.BuildError, 'not connected'):
            build_app.recorded_work_folder(app, 'TOTK_build', volumes=volumes, mounted=lambda folder: False)

    def test_a_work_folder_deleted_with_the_folder_it_was_in_is_made_again_when_its_disk_is_connected(self):
        # 2026-11-25: a work folder <drive>/app/build/oot was deleted together with build/ while the disk stayed connected, and
        # the Launcher's card said "cannot be updated now ... a disk that is not connected" (user: "为什么不能更新")
        volumes = self.base / 'Volumes'
        (volumes / 'mac-win/app').mkdir(parents=True)
        recorded = volumes / 'mac-win/app/build/oot'
        app = app_with(volumes / 'mac-win/app', {'MNGWorkFolder': str(recorded)})
        folder, why = build_app.recorded_work_folder(app, 'OcarinaOfTime_build', volumes=volumes, mounted=lambda folder: folder == volumes / 'mac-win')
        self.assertEqual(folder, recorded)
        self.assertIn('made again', why)
        self.assertFalse((app.parent / 'OcarinaOfTime_build').exists())

    def test_a_work_folder_on_the_system_disk_deleted_with_its_parent_is_made_again(self):
        volumes = self.base / 'Volumes'
        volumes.mkdir()
        recorded = self.base / 'home/Games/work/TOTK'   # not below Volumes: the disk the system runs from
        app = app_with(self.base / 'apps', {'MNGWorkFolder': str(recorded)})
        folder, why = build_app.recorded_work_folder(app, 'TOTK_build', volumes=volumes)
        self.assertEqual(folder, recorded)
        self.assertIn('made again', why)

    def test_a_folder_this_user_cannot_make_is_not_used(self):
        # 2026-12-15: an app made by another user records a folder in that user's home; every update of it ended in mkdir's
        # PermissionError. The work folder goes where a new one goes, and the updated app records it.
        theirs = self.base / 'Users/someone'
        (theirs / 'kept/totk').mkdir(parents=True)
        here = self.base / 'MacNativeGames-work'
        for recorded in ('gone/zelda/work/totk', 'new', 'kept/totk'):   # deleted with its parents, deleted alone, still there
            with self.subTest(recorded=recorded):
                app = app_with(self.base / f'apps{len(recorded)}', {'MNGWorkFolder': str(theirs / recorded)})
                for place in (theirs / 'kept/totk', theirs): place.chmod(0o555)
                try:
                    for name, game in (('TOTK_build', 'totk'), ('BotW_build', 'botw'), ('OcarinaOfTime_build', 'oot'),
                                       ('FortunesWeave_build', 'fefw'), ('Pokopia_build', 'pkp')):
                        folder, why = build_app.recorded_work_folder(app, name, volumes=self.base / 'Volumes')
                        self.assertEqual(folder, here / game)
                        self.assertIn('cannot write', why)
                        self.assertEqual(build_app.default_work(app, game)[0], here / game)
                finally:
                    for place in (theirs, theirs / 'kept/totk'): place.chmod(0o755)

    def test_every_old_work_folder_name_names_its_game(self):
        import update_runtime
        for game in build_app.APPS:
            app = app_with(self.base / game, {'MNGWorkFolder': '/no-such-root-folder/work'})
            with self.subTest(game=game):
                folder, _ = build_app.recorded_work_folder(app, update_runtime.old_work_name(game))
                self.assertEqual(folder, self.base / 'MacNativeGames-work' / game)

    def test_a_damaged_info_plist_falls_back(self):
        app = self.base / 'apps/Broken.app'; (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(b'not a plist')
        folder, _ = build_app.recorded_work_folder(app, 'BotW_build')
        self.assertEqual(folder, app.parent / 'BotW_build')


class UpdatesUseIt(unittest.TestCase):
    """Both update paths take their default from recorded_work_folder; --work still wins."""
    def test_tears_breath_of_the_wild_and_the_switch_2_games(self):
        # one default for every game update_runtime.py updates (old_work_name names the folder an app that records none
        # used, beside it; 32247916 added Bananza and Pokopia, which had only the full build until then)
        source = (ROOT / 'update_runtime.py').read_text()
        self.assertIn("build_app.recorded_work_folder(app, old_work_name(game))", source)
        self.assertNotIn("else app.parent / ('BotW_build' if game == 'botw' else 'TOTK_build')", source)
        import update_runtime
        self.assertEqual({g: update_runtime.old_work_name(g) for g in ('totk', 'botw', 'dkb', 'pkp')},
                         {'totk': 'TOTK_build', 'botw': 'BotW_build', 'dkb': 'Bananza_build', 'pkp': 'Pokopia_build'})

    def test_ocarina_of_time(self):
        source = (ROOT / 'update_runtime.py').read_text()
        self.assertIn('build_app.recorded_work_folder(app, name)', source)
        self.assertIn('build_app.recorded_work_folder(app, fallback_work)', source)
        self.assertIn("'OcarinaOfTime_build'", source)
        self.assertIn("'FortunesWeave_build'", source)
        oot = (ROOT / 'games/oot/build.py').read_text()
        self.assertNotIn("else app.parent/'OcarinaOfTime_build'", oot)
        fefw = (ROOT / 'games/fefw/build.py').read_text()
        self.assertNotIn("else app.parent/'FortunesWeave_build'", fefw)


if __name__ == '__main__':
    unittest.main()
