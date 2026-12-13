"""DAVE sync adopts a remote identity without changing the local account or losing progress."""
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
A, B, C = (c * 32 for c in 'abc')


@unittest.skipUnless(sys.platform == 'darwin', 'Foundation requires macOS')
class DaveCloudSave(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.build.name) / 'probe'
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                        '-Wno-deprecated-declarations', '-DGAME_DAVE=1', str(ROOT / 'tests/dave_cloud_save_probe.m'),
                        '-framework', 'Foundation', '-o', str(cls.exe)], check=True, timeout=90)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.cloud, self.first, self.other = (self.root / p for p in ('cloud', 'first', 'other'))
        self.run_save(self.cloud, self.first, A, 'push')

    def run_save(self, cloud, profile, uid, mode, selected=None, late=None):
        env = dict(os.environ)
        env.pop('DAVE_CLOUD_USER', None)
        if selected is not None:
            env['DAVE_CLOUD_USER'] = selected
        args = [str(self.exe), str(cloud), str(profile), uid, mode]
        if late:
            args.append(late)
        result = subprocess.run(args, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stderr

    def current(self, uid=A, cloud=None):
        return (cloud or self.cloud) / 'Users' / uid / 'Saves/current'

    def add_remote(self, uid):
        cloud, profile = self.root / ('cloud-' + uid[0]), self.root / ('profile-' + uid[0])
        self.run_save(cloud, profile, uid, 'push')
        shutil.copytree(cloud / 'Users' / uid, self.cloud / 'Users' / uid)

    def test_fresh_install_recovers_and_keeps_local_account_and_backup(self):
        self.other.mkdir()
        account = self.other / 'account.uid'
        account.write_bytes(b'local account id')
        self.run_save(self.cloud, self.other, B, 'pull')
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), A)
        self.assertEqual(account.read_bytes(), b'local account id')
        self.assertFalse((self.cloud / 'Users' / B).exists())
        backups = list((self.other / f'cloud-backups/{B}').glob('*/progress.sav'))
        self.assertEqual([p.read_text() for p in backups], ['local copy'])
        state = plistlib.loads((self.other / f'cloud-sync/{B}.plist').read_bytes())
        self.assertEqual((state['user'], state['gen']), (A, 1))

    def test_adoption_preserves_even_newer_local_progress_before_loading_remote(self):
        self.run_save(self.cloud, self.other, B, 'newer')
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), A)
        self.assertEqual((self.current() / 'progress.sav').read_text(), A)
        self.assertEqual([p.read_text() for p in (self.other / f'cloud-backups/{B}').glob('*/progress.sav')], ['local copy'])

    def test_adopted_identity_round_trips_and_stays_selected_with_multiple_users(self):
        self.run_save(self.cloud, self.other, B, 'pull')
        self.add_remote(C)
        self.run_save(self.cloud, self.other, B, 'push')
        self.assertEqual((self.current() / 'progress.sav').read_text(), B)
        self.assertEqual(plistlib.loads((self.current() / 'sync.plist').read_bytes())['uid'], A)
        self.assertEqual((self.current(C) / 'progress.sav').read_text(), C)
        self.run_save(self.cloud, self.first, A, 'pull')
        self.assertEqual((self.first / f'save/{A}/progress.sav').read_text(), B)

    def test_multiple_unmapped_users_stay_local_until_explicit_selection(self):
        self.add_remote(B)
        before = {p: p.read_bytes() for p in self.cloud.rglob('*') if p.is_file()}
        message = self.run_save(self.cloud, self.other, C, 'notify')
        self.assertIn('multiple remote save identities', message)
        self.assertEqual((self.other / f'save/{C}/progress.sav').read_text(), 'local copy')
        self.assertEqual({p: p.read_bytes() for p in self.cloud.rglob('*') if p.is_file()}, before)
        self.run_save(self.cloud, self.other, C, 'pull', selected=B)
        self.assertEqual((self.other / f'save/{C}/progress.sav').read_text(), B)

    def test_changing_identity_does_not_apply_another_users_generation(self):
        self.run_save(self.cloud, self.other, B, 'pull')
        self.run_save(self.cloud, self.other, B, 'push')   # A's generation is now 2
        self.add_remote(C)   # C's generation is 1
        self.run_save(self.cloud, self.other, B, 'pull', selected=C)
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), C)
        state = plistlib.loads((self.other / f'cloud-sync/{B}.plist').read_bytes())
        self.assertEqual((state['user'], state['gen']), (C, 1))
        self.assertEqual((self.current(A) / 'progress.sav').read_text(), B)

    def test_missing_mapped_identity_does_not_switch_to_another_users_save(self):
        self.run_save(self.cloud, self.other, B, 'pull')
        self.add_remote(C)
        shutil.rmtree(self.cloud / 'Users' / A)
        self.run_save(self.cloud, self.other, B, 'notify')
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), A)
        self.assertFalse((self.cloud / 'Users' / A).exists())
        self.assertEqual((self.current(C) / 'progress.sav').read_text(), C)

    def test_invalid_selection_and_wrong_metadata_never_replace_local_or_remote(self):
        self.run_save(self.cloud, self.other, B, 'notify', selected='../outside')
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), 'local copy')
        path = self.current() / 'sync.plist'
        metadata = plistlib.loads(path.read_bytes()); metadata['uid'] = C
        path.write_bytes(plistlib.dumps(metadata))
        before = {p: p.read_bytes() for p in self.cloud.rglob('*') if p.is_file()}
        self.run_save(self.cloud, self.other, B, 'notify', selected=A)
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), 'local copy')
        self.assertEqual({p: p.read_bytes() for p in self.cloud.rglob('*') if p.is_file()}, before)

    def test_switching_sync_folders_does_not_reuse_the_old_identity_or_generation(self):
        self.run_save(self.cloud, self.other, B, 'pull')
        second = self.root / 'second-cloud'
        self.run_save(second, self.root / 'second-profile', C, 'push')
        self.run_save(second, self.other, B, 'pull')
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), C)
        state = plistlib.loads((self.other / f'cloud-sync/{B}.plist').read_bytes())
        self.assertEqual((state['user'], state['gen']), (C, 1))

    def test_late_identity_does_not_create_an_unrelated_upload(self):
        empty = self.root / 'initially-empty'
        self.run_save(empty, self.other, B, 'notify', late=A)
        self.assertFalse((empty / 'Users' / B).exists())
        self.assertFalse((empty / f'Users/{A}/Saves/current').exists())

    def test_incomplete_remote_identity_waits_instead_of_uploading_local_progress(self):
        empty = self.root / 'incomplete'
        (empty / 'Users' / A).mkdir(parents=True)
        self.run_save(empty, self.other, B, 'notify')
        self.assertFalse((empty / f'Users/{A}/Saves/current').exists())
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), 'local copy')

    def test_symlink_identity_is_not_followed(self):
        self.cloud.rename(self.root / 'real-cloud')
        (self.cloud / 'Users').mkdir(parents=True)
        (self.cloud / 'Users' / A).symlink_to(self.root / f'real-cloud/Users/{A}')
        self.run_save(self.cloud, self.other, B, 'notify')
        self.assertFalse((self.cloud / 'Users' / B).exists())
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), 'local copy')

    def test_explicit_selection_ignores_malformed_old_state(self):
        state_dir = self.other / 'cloud-sync'
        state_dir.mkdir(parents=True)
        state = {'folder': 123, 'user': 456, 'gen': 999, 'hash': '0' * 64}
        (state_dir / f'{B}.plist').write_bytes(plistlib.dumps(state))
        self.run_save(self.cloud, self.other, B, 'pull', selected=A)
        self.assertEqual((self.other / f'save/{B}/progress.sav').read_text(), A)
        actual = plistlib.loads((state_dir / f'{B}.plist').read_bytes())
        self.assertEqual((actual['user'], actual['gen']), (A, 1))


if __name__ == '__main__':
    unittest.main()
