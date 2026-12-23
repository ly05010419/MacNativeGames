"""MNG Launcher's express / fast update button is blue only when it brings something new (user 2026-12-08: "极速更新 这个按钮
总是蓝色，要求 只有需要更新的时候 显示蓝色 比如 laungcher 更新了"): tools/builder_jobs/installed.py reports current, HomePage.swift
draws a plain button for a current App. Since code is published by itself (2026-12-22) the newest code is what the
Launcher knows to be out (MNG_NEWEST_CODE), and an App is current too when its own code makes the same App of its game
(tools/game_code.py)."""
import json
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


OLD, NEW = '8668d94' + '0' * 33, '15b3fd4' + '0' * 33   # two commits, whole; an App records the first seven digits


class Current(unittest.TestCase):
    def current(self, made, newest=NEW, game='totk', **info):
        return installed.current({'MNGSourceCommit': made, **info}, game, {'commit': newest})

    def test_the_same_commit_is_current(self):
        self.assertTrue(self.current('15b3fd4'))
        self.assertTrue(self.current('15b3fd40'))   # a longer record, the same commit

    def test_another_commit_or_none_is_not(self):
        self.assertFalse(self.current('8668d94'))   # there is newer code
        self.assertFalse(self.current(None))        # an App without a record
        self.assertFalse(self.current('15b3fd4', newest=''))          # a source that cannot tell its commit
        self.assertFalse(self.current(None, newest=''))             # two that say nothing are not the same

    def test_newer_code_that_does_not_change_the_game_is_nothing_new(self):
        with tempfile.TemporaryDirectory() as made_with:
            info = {'MNGSourceCommit': OLD[:7], 'MNGSourceRepo': made_with}
            newest = {'commit': NEW, 'number': 9, 'games': {'totk': 'a' * 16, 'oot': 'c' * 16}}
            self.assertFalse(installed.current(info, 'totk', newest))   # an App from before a code said what it is
            record = {'schema': 1, 'commit': OLD, 'number': 5, 'games': {'totk': 'a' * 16, 'oot': 'b' * 16}}
            file = Path(made_with) / '.mng-code.json'
            file.write_text(json.dumps(record))
            self.assertTrue(installed.current(info, 'totk', newest))
            self.assertFalse(installed.current(info, 'oot', newest))
            self.assertFalse(installed.current(info, 'cp77', newest))   # a game neither says anything of
            self.assertFalse(installed.current(info, None, {'commit': NEW, 'number': 9, 'games': None}))
            # the App was made with a newer code than this Launcher knows (an older Launcher): an update would take it back
            self.assertTrue(installed.current(info, 'oot', {**newest, 'number': 4}))
            self.assertFalse(installed.current(info, 'oot', {'commit': NEW}))
            file.write_text(json.dumps({**record, 'commit': NEW}))   # another code is in that folder than the App's
            self.assertFalse(installed.current(info, 'totk', newest))

    def test_the_newest_code_is_what_the_launcher_says(self):
        said = {'commit': NEW, 'number': 9, 'games': {'totk': 'a' * 16}}
        with mock.patch.object(installed, 'source_commit', return_value='abc1234'):
            for value, newest in ((json.dumps(said), said), (json.dumps({'commit': None}), {'commit': 'abc1234'}), ('', {'commit': 'abc1234'}),
                                  ('[]', {'commit': 'abc1234'})):
                with self.subTest(value), mock.patch.dict(os.environ, MNG_NEWEST_CODE=value):
                    self.assertEqual(installed.newest_code(), newest)
            with mock.patch.dict(os.environ):
                os.environ.pop('MNG_NEWEST_CODE', None)
                self.assertEqual(installed.newest_code(), {'commit': 'abc1234'})   # a job of a checkout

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
                 mock.patch.dict(os.environ, MNG_NEWEST_CODE=json.dumps({'commit': 'abc1234' + '0' * 33, 'number': 2, 'games': {}})):
                got = {a['app']: a['current'] for a in installed.apps(apps_dir=tmp, known_file=Path(tmp) / 'known.json')}
        self.assertEqual(got, {new: True, old: False, bare: False})


class Button(unittest.TestCase):
    def test_blue_only_when_not_current(self):
        home = (ROOT / 'launcher/Sources/MNGBuilder/HomePage.swift').read_text()
        case = home[home.index('case "express", "fast":'):home.index('case "full":')]
        self.assertIn('if app.current == true {', case)
        plain, blue = case.split('} else {')
        self.assertIn('update.buttonStyle(.bordered)', plain)
        self.assertNotIn('borderedProminent', plain)
        self.assertIn('update.buttonStyle(.borderedProminent)', blue)
        reports = (ROOT / 'launcher/Sources/MNGBuilder/Reports.swift').read_text()
        self.assertIn('let current: Bool?', reports)


if __name__ == '__main__':
    unittest.main()
