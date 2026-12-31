"""Real folder-sync transactions: separate user identities, backups and invalid remote metadata."""
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
A, B = 'a' * 32, 'b' * 32


@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class CloudSave(unittest.TestCase):
    source_flags = []   # the game whose cloud_save.m the probe includes (default: Tears of the Kingdom's)

    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.temp.name) / 'probe'
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                        '-Wno-deprecated-declarations', *cls.source_flags, str(ROOT / 'tests/cloud_save_probe.m'),
                        '-framework', 'Foundation', '-o', str(cls.exe)], check=True, timeout=90)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_save(self, cloud, profile, uid, mode):
        run = subprocess.run([str(self.exe), str(cloud), str(profile), uid, mode],
                             capture_output=True, text=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_users_keep_separate_remote_state_and_backups(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            legacy = cloud / 'Saves/current/progress.sav'
            legacy.parent.mkdir(parents=True); legacy.write_bytes(b'legacy')
            for uid in (A, B):
                self.run_save(cloud, profile, uid, 'push')
                current = cloud / 'Users' / uid / 'Saves/current'
                self.assertEqual((current / 'progress.sav').read_text(), uid)
                meta = plistlib.loads((current / 'sync.plist').read_bytes())
                self.assertEqual(meta['uid'], uid)
                self.assertEqual(meta['gen'], 1)
                self.assertTrue((profile / f'cloud-sync/{uid}.plist').exists())
            self.assertEqual(legacy.read_bytes(), b'legacy')
            other_device = root / 'other'
            self.run_save(cloud, other_device, A, 'pull')
            self.assertEqual((other_device / f'save/{A}/progress.sav').read_text(), A)
            backups = list((other_device / f'cloud-backups/{A}').glob('*/progress.sav'))
            self.assertEqual(len(backups), 1)
            self.assertEqual(backups[0].read_text(), 'local copy')
            self.assertFalse((other_device / f'cloud-backups/{B}').exists())

    def test_wrong_remote_user_is_neither_downloaded_nor_overwritten(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            self.run_save(cloud, profile, A, 'push')
            current = cloud / f'Users/{A}/Saves/current'
            path = current / 'sync.plist'; meta = plistlib.loads(path.read_bytes())
            meta['uid'] = B; path.write_bytes(plistlib.dumps(meta))
            before = {p.name: p.read_bytes() for p in current.iterdir()}
            other = root / 'other'
            self.run_save(cloud, other, A, 'mismatch')
            self.assertEqual((other / f'save/{A}/progress.sav').read_text(), 'local copy')
            self.assertEqual({p.name: p.read_bytes() for p in current.iterdir()}, before)
            self.assertFalse((other / f'cloud-sync/{A}.plist').exists())

    def test_unchanged_save_never_goes_over_a_newer_one_that_did_not_load(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            self.run_save(cloud, profile, A, 'push')
            current = cloud / f'Users/{A}/Saves/current'
            good = (current / 'progress.sav').read_bytes()
            (current / 'progress.sav').write_bytes(b'half')   # still syncing: the files do not match sync.plist's hash
            other = root / 'other'
            run = subprocess.run([str(self.exe), str(cloud), str(other), A, 'mismatch'],
                                 capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('stay local', run.stderr)
            self.assertEqual((current / 'progress.sav').read_bytes(), b'half')
            self.assertEqual(plistlib.loads((current / 'sync.plist').read_bytes())['gen'], 1)
            (current / 'progress.sav').write_bytes(good)   # the download finished
            self.run_save(cloud, other, A, 'pull')
            self.assertEqual((other / f'save/{A}/progress.sav').read_bytes(), good)
            backups = list((other / f'cloud-backups/{A}').glob('*/progress.sav'))
            self.assertEqual([b.read_text() for b in backups], ['local copy'])

    def test_new_save_after_a_failed_load_stays_local_until_the_next_start(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            self.run_save(cloud, profile, A, 'push')
            current = cloud / f'Users/{A}/Saves/current'
            good = (current / 'progress.sav').read_bytes()
            (current / 'progress.sav').write_bytes(b'half')
            other = root / 'other'
            run = subprocess.run([str(self.exe), str(cloud), str(other), A, 'played'],
                                 capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertNotIn('saved to the sync folder', run.stderr)
            self.assertEqual((current / 'progress.sav').read_bytes(), b'half')
            self.assertEqual(plistlib.loads((current / 'sync.plist').read_bytes())['gen'], 1)
            (current / 'progress.sav').write_bytes(good)   # the download finished
            self.run_save(cloud, other, A, 'pull')
            self.assertEqual((other / f'save/{A}/progress.sav').read_bytes(), good)
            backups = list((other / f'cloud-backups/{A}').glob('*/progress.sav'))
            self.assertEqual(sorted(b.read_text() for b in backups), ['local copy'])

    def test_conflict_copies_stay_while_the_folder_does_not_match_its_metadata(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            self.run_save(cloud, profile, A, 'push')
            current = cloud / f'Users/{A}/Saves/current'
            (current / 'progress.sav').write_bytes(b'half')
            (current / 'progress 2.sav').write_bytes(b'may hold the real data')
            run = subprocess.run([str(self.exe), str(cloud), str(profile), A, 'pull'],
                                 capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('conflict copies kept', run.stderr)
            self.assertEqual((current / 'progress 2.sav').read_bytes(), b'may hold the real data')

    def test_icloud_conflict_copies_do_not_block_a_download(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            self.run_save(cloud, profile, A, 'push')
            current = cloud / f'Users/{A}/Saves/current'
            (current / 'progress 2.sav').write_bytes(b'the other device')   # iCloud keeps a crossed upload's file so
            other = root / 'other'
            self.run_save(cloud, other, A, 'pull')
            self.assertEqual((other / f'save/{A}/progress.sav').read_text(), A)
            self.assertFalse((other / f'save/{A}/progress 2.sav').exists())
            self.assertFalse((current / 'progress 2.sav').exists())   # cleaned from the folder too
            (current / 'progress 2.sav').write_bytes(b'again')
            self.run_save(cloud, other, A, 'pull')   # in sync now: still cleaned
            self.assertFalse((current / 'progress 2.sav').exists())
            self.assertEqual((current / 'progress.sav').read_text(), A)



@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class ChangedSyncFolder(unittest.TestCase):
    """#2460 (Breath of the Wild 1.9.0): after the player chose another, empty sync folder no save was uploaded again. The
    device's sync state (<profile>/cloud-sync/<uid>.plist) was kept per user only, so it still described the old folder,
    and an empty folder with a state reads as "the folder has not listed its files yet": push waited at every save. The
    state now names the folder it describes; another folder starts as on a device that never synced. Every copy of
    cloud_save.m had it: Tears of the Kingdom / Breath of the Wild's (this class) and the subclasses below."""
    source_flags = []
    setUpClass = CloudSave.__dict__['setUpClass']
    tearDownClass = CloudSave.__dict__['tearDownClass']
    run_save = CloudSave.run_save

    def state(self, profile):
        return plistlib.loads((profile / f'cloud-sync/{A}.plist').read_bytes())

    def test_same_generation_with_different_saves_keeps_both(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cloud, profile, offline = root / 'cloud', root / 'profile', root / 'offline'
            current = Path('Users') / A / 'Saves/current'
            # Two devices each publish generation 1 before seeing the other's upload.
            self.run_save(cloud, profile, A, 'mismatch')  # writes "local copy"
            self.run_save(offline, root / 'other', A, 'push')
            before = self.state(profile)
            remote = plistlib.loads((offline / current / 'sync.plist').read_bytes())
            self.assertEqual(before['gen'], remote['gen'])
            self.assertNotEqual(before['hash'], remote['hash'])

            # The provider delivers the other upload, plus a conflict copy.
            folder = cloud / current
            shutil.copytree(offline / current, folder, dirs_exist_ok=True)
            (folder / 'progress 2.sav').write_text('local copy')
            delivered = {f.name: f.read_bytes() for f in folder.iterdir()}
            self.run_save(cloud, profile, A, 'played')
            self.assertEqual((profile / f'save/{A}/progress.sav').read_text(), 'played here')
            self.assertEqual((folder / 'progress.sav').read_text(), A)
            self.assertEqual({f.name: f.read_bytes() for f in folder.iterdir()}, delivered)
            self.assertEqual(self.state(profile), before)

            # Once the two saves match, the next save can upload normally.
            self.run_save(cloud, profile, A, 'push')
            self.run_save(cloud, profile, A, 'played')
            self.assertEqual((folder / 'progress.sav').read_text(), 'played here')
            self.assertEqual(self.state(profile)['gen'], remote['gen'] + 1)

    def test_a_new_empty_folder_gets_the_next_save(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); first, second, profile = root / 'first', root / 'second', root / 'profile'
            self.run_save(first, profile, A, 'push')
            old = first / f'Users/{A}/Saves/current'
            self.assertEqual(plistlib.loads((old / 'sync.plist').read_bytes())['gen'], 1)
            run = subprocess.run([str(self.exe), str(second), str(profile), A, 'played'], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('another sync folder', run.stderr)
            new = second / f'Users/{A}/Saves/current'
            self.assertEqual((new / 'progress.sav').read_text(), 'played here', run.stderr)
            self.assertEqual(plistlib.loads((new / 'sync.plist').read_bytes())['gen'], 1)
            self.assertEqual((old / 'progress.sav').read_text(), A)   # the old folder is left as it was
            self.assertEqual(self.state(profile)['gen'], 1)
            self.assertEqual(Path(self.state(profile)['folder']).resolve(), second.resolve())

    def test_a_state_from_before_names_no_folder_and_stays_with_the_current_one(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); cloud, profile = root / 'cloud', root / 'profile'
            self.run_save(cloud, profile, A, 'push')
            path = profile / f'cloud-sync/{A}.plist'
            old = self.state(profile); del old['folder']; path.write_bytes(plistlib.dumps(old))   # written before 2026-12-03
            run = subprocess.run([str(self.exe), str(cloud), str(profile), A, 'pull'], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("this device's last upload", run.stderr)   # as before: the same folder, the same generation
            self.assertNotIn('another sync folder', run.stderr)
            self.assertEqual(self.state(profile)['gen'], 1)
            self.assertEqual(Path(self.state(profile)['folder']).resolve(), cloud.resolve())   # and it names the folder now



@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class OotChangedSyncFolder(ChangedSyncFolder):
    source_flags = ['-DCLOUD_SAVE_SOURCE="../games/oot/runtime/cloud_save.m"']


@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class AcnhChangedSyncFolder(ChangedSyncFolder):
    source_flags = ['-DGAME_ACNH=1', '-DCLOUD_SAVE_SOURCE="../games/acnh/runtime/cloud_save.m"']


@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class TmntChangedSyncFolder(ChangedSyncFolder):
    source_flags = ['-DCLOUD_SAVE_SOURCE="../games/tmnt/runtime/cloud_save.m"']

@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class AcnhCloudSave(CloudSave):
    """Animal Crossing's own copy (games/acnh/runtime/cloud_save.m) takes the same transactions."""
    source_flags = ['-DGAME_ACNH=1', '-DCLOUD_SAVE_SOURCE="../games/acnh/runtime/cloud_save.m"']

