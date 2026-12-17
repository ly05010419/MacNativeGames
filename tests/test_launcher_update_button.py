"""The Launcher checks for a newer upstream build before offering an update."""
import os
import plistlib
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.builder_jobs import installed  # noqa: E402


class Current(unittest.TestCase):
    def test_the_same_commit_is_current(self):
        self.assertTrue(installed.current('15b3fd4', '15b3fd4'))
        self.assertTrue(installed.current('15b3fd40', '15b3fd4'))   # a longer record, the same commit

    def test_another_commit_or_none_is_not(self):
        self.assertFalse(installed.current('8668d94', '15b3fd4'))   # the Launcher carries newer source
        self.assertFalse(installed.current(None, '15b3fd4'))        # an App without a record
        self.assertFalse(installed.current('15b3fd4', ''))          # a source that cannot tell its commit

    def test_the_source_commit_is_build_apps(self):
        with mock.patch.object(installed.repo, 'build_app') as b:
            b.return_value.source_commit.return_value = 'abc1234'
            self.assertEqual(installed.source_commit(), 'abc1234')
            b.return_value.source_commit.side_effect = OSError
            self.assertEqual(installed.source_commit(), '')

    def test_apps_reports_it_per_app(self):
        with tempfile.TemporaryDirectory() as tmp:
            def make(name, commit):
                app = Path(tmp) / name
                (app / 'Contents').mkdir(parents=True)
                info = {'CFBundleIdentifier': 'org.macnativegames.totk'}
                if commit:
                    info['MNGSourceCommit'] = commit
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
                return os.path.realpath(app)
            new, old, bare = make('A.app', 'abc1234'), make('B.app', '0000000'), make('C.app', None)
            with mock.patch.object(installed, 'registered', return_value=[]), \
                 mock.patch.object(installed, 'neighbours', return_value=[]), \
                 mock.patch.object(installed, 'known_apps', return_value=[]), \
                 mock.patch.object(installed, 'remember'), \
                 mock.patch.object(installed, 'plan', side_effect=lambda app, python: {'game': 'totk', 'kind': 'express'}), \
                 mock.patch.object(installed, 'source_commit', return_value='abc1234'):
                got = {a['app']: a['current'] for a in installed.apps(apps_dir=tmp, known_file=Path(tmp) / 'known.json')}
        self.assertEqual(got, {new: True, old: False, bare: False})


class Button(unittest.TestCase):
    def test_check_is_plain_and_only_a_confirmed_update_is_prominent(self):
        source = ROOT / 'launcher/Sources/MNGBuilder'
        home = (source / 'HomePage.swift').read_text()
        case = home[home.index('case "express", "fast":'):home.index('case "full":')]
        self.assertIn('GameUpdateButton(app: app', case)
        update = (source / 'GameUpdate.swift').read_text()
        button, panel = update.split('struct GameUpdatePanel:')
        self.assertIn('.buttonStyle(.bordered)', button)
        self.assertNotIn('borderedProminent', button)
        self.assertIn('GameRevision.same(installed, head.sha)', button)
        self.assertIn('已是最新版本', button)
        self.assertEqual(button.count('model.updatePreview = UpdatePreview'), 1)
        self.assertIn('model.updatePreview = UpdatePreview', button.split('case "ahead":')[1].split('case "identical":')[0])
        self.assertNotIn('model.update(app)', button)
        self.assertIn('if canInstall {', panel)
        self.assertIn('.buttonStyle(.borderedProminent)', panel)
        self.assertIn('model.update(app)', panel)
        reports = (ROOT / 'launcher/Sources/MNGBuilder/Reports.swift').read_text()
        self.assertIn('let current: Bool?', reports)


if __name__ == '__main__':
    unittest.main()
