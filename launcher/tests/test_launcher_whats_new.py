"""The 新功能 sheet's update notes (user 2026-11-21: "在添加一个按钮 叫 更新 ， 好的 叫 取消， 更新放右边， 取消 放左边，
什么时候有更新按钮， 当我们有新版本 就显示 更新按钮，然后 新版本 必须提交一个 更新说明文件，这个弹出 就变成 新版本里的
更新说明文件 内容").

Each version commits mac/Resources/whats-new.json (its version and the notes in Chinese and English); make_app.py
carries it in every Launcher and refuses a release whose notes are for another version; the private release tool
publishes it beside the disk image. A Launcher that finds a newer release reads that release's file (only then) and
its sheet shows those notes with 更新 on the right of 取消."""
import importlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from _repos import MAC, LREPO, PORTING as ROOT  # noqa: E402  (MacNativeGames; MAC: launcher/)
releases = importlib.import_module('tools.builder_app.launcher_releases')
make_app = importlib.import_module('tools.builder_app.make_app')
SWIFT = MAC / 'Sources/MNGBuilder'
NOTES = MAC / 'Resources/whats-new.json'


def release(version, notes=True):
    base = 'https://github.com/owner/repo/releases'
    tag = f'launcher-v{version}'
    assets = [{'name': f'MNG-Launcher-{version}-macOS-arm64.dmg',
               'browser_download_url': f'{base}/download/{tag}/MNG-Launcher-{version}-macOS-arm64.dmg'}]
    if notes:
        assets.append({'name': 'whats-new.json', 'browser_download_url': f'{base}/download/{tag}/whats-new.json'})
    return {'tag_name': tag, 'draft': False, 'html_url': f'{base}/tag/{tag}', 'assets': assets}


def notes_of(version, items=None):
    return json.dumps({'version': version, 'items': items or [{'zh': '新的', 'en': 'New'}]}).encode()


class TheFile(unittest.TestCase):
    def test_this_version_commits_its_notes(self):
        notes = make_app.read_whats_new(NOTES.read_bytes())
        self.assertRegex(notes['version'], r'^[0-9]+\.[0-9]+\.[0-9]+$')
        # Each release writes its own notes: what they say is not pinned here, only that every item has both languages.
        self.assertTrue(notes['items'])
        self.assertTrue(all(i['zh'].strip() and i['en'].strip() for i in notes['items']))

    def test_a_release_without_its_own_notes_is_refused(self):
        version = make_app.read_whats_new(NOTES.read_bytes())['version']
        self.assertEqual(make_app.whats_new(version), NOTES)
        self.assertEqual(make_app.whats_new(None), NOTES)              # a checkout's build carries them as they are
        with self.assertRaisesRegex(SystemExit, 'write and commit this version'):
            make_app.whats_new('99.0.0')

    def test_bad_notes_are_refused(self):
        for bad in ({'version': '1.2', 'items': [{'zh': 'a', 'en': 'b'}]}, {'version': '1.2.0', 'items': []},
                    {'version': '1.2.0', 'items': [{'zh': 'a'}]}, {'version': '1.2.0', 'items': [{'zh': ' ', 'en': 'b'}]},
                    {'version': '1.2.0', 'items': [{'zh': 'a', 'en': 'b'}], 'extra': 1}):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                make_app.read_whats_new(json.dumps(bad))

    def test_every_launcher_carries_them_and_a_release_publishes_them(self):
        make = (MAC / 'make_app.py').read_text()
        self.assertIn("notes = whats_new(a.version if a.portable else None)", make)
        self.assertIn("shutil.copy2(notes, stage / 'Contents/Resources' / WHATS_NEW)", make)
        self.assertLess(make.index('notes = whats_new('), make.index('exe = binary('))   # before the long steps


class NewerReleaseNotes(unittest.TestCase):
    conf = {'api': 'https://api.github.com/repos/owner/repo/releases?per_page=30', 'launcher': '1.1.2'}

    def check(self, listing, files):
        def curl(url, **kw):
            return listing if 'api.github.com' in url else files[url]
        with tempfile.TemporaryDirectory() as d, mock.patch.object(releases, 'curl', side_effect=curl) as fake:
            found = releases.check(Path(d), self.conf, now=5000)
            state = json.loads((Path(d) / 'sources/update-check.json').read_text())
        return found, state, [c.args[0] for c in fake.call_args_list]

    def test_a_newer_release_brings_its_notes(self):
        url = 'https://github.com/owner/repo/releases/download/launcher-v1.1.3/whats-new.json'
        listing = json.dumps([release('1.1.3'), release('1.1.2')]).encode()
        found, state, asked = self.check(listing, {url: notes_of('1.1.3')})
        self.assertEqual(found['version'], '1.1.3')
        self.assertEqual(state['launcher']['notes'], [{'zh': '新的', 'en': 'New'}])
        self.assertNotIn('notes_url', state['launcher'])
        self.assertEqual(asked[1:], [url])

    def test_no_newer_release_asks_for_no_notes(self):
        listing = json.dumps([release('1.1.2'), release('1.1.1')]).encode()
        _, state, asked = self.check(listing, {})
        self.assertEqual(len(asked), 1)                                # the list alone
        self.assertNotIn('notes', state['launcher'])

    def test_notes_of_another_version_or_none_leave_the_offer_without_notes(self):
        url = 'https://github.com/owner/repo/releases/download/launcher-v1.1.3/whats-new.json'
        listing = json.dumps([release('1.1.3')]).encode()
        _, state, _ = self.check(listing, {url: notes_of('1.1.2')})
        self.assertEqual(state['launcher']['version'], '1.1.3')        # still offered
        self.assertNotIn('notes', state['launcher'])
        _, state, asked = self.check(json.dumps([release('1.1.3', notes=False)]).encode(), {})
        self.assertNotIn('notes', state['launcher'])
        self.assertEqual(len(asked), 1)

    def test_notes_only_from_github_or_the_website(self):
        elsewhere = release('1.1.3')
        elsewhere['assets'][1]['browser_download_url'] = 'https://example.com/whats-new.json'
        self.assertNotIn('notes_url', releases.newest_launcher([elsewhere]))


class TheSheet(unittest.TestCase):
    def test_cancel_left_update_right_only_with_a_newer_launcher(self):
        whats = (SWIFT / 'WhatsNew.swift').read_text()
        strings = (SWIFT / 'Strings.swift').read_text()
        self.assertIn('static let whatsNewClose = s("Cancel", "取消")', strings)
        self.assertIn('static let whatsNewUpdate = s("Update", "更新")', strings)
        row = whats[whats.index('            HStack {\n                if newer != nil {'):whats.index('private var cancel: some View')]
        update, alone = row.split('} else {', 1)
        # with a newer Launcher: 取消 left, 更新 right; without: 取消 alone on the right ("只有一个取消 按钮， 放右边 就行")
        self.assertLess(update.index('cancel\n'), update.index('Spacer()'))
        self.assertLess(update.index('Spacer()'), update.index('model.updateLauncher()'))
        self.assertIn('.disabled(model.launcherUpdateBlocked || model.launcherUpdateRunning)', update)
        self.assertLess(alone.index('Spacer()'), alone.index('cancel\n'))
        self.assertNotIn('updateLauncher', alone)
        self.assertIn('Button { dismiss() } label: { Text(T.whatsNewClose).frame(minWidth: 72) }', whats)
        # the newer release's notes when one is out, this version's carried file otherwise
        self.assertIn('private var items: [WhatsNew.Item] { newer.map(\\.notes) ?? WhatsNew.carried }', whats)
        # "如果 有更新按钮 显示就是 新功能，如果没有 显示 这次更新": the title says which notes these are
        self.assertIn('Text(newer != nil ? T.whatsNew : T.thisUpdate).font(.title2.weight(.bold))', whats)
        self.assertIn('static let thisUpdate = s("This Update", "这次更新")', strings)
        # the button at the bottom right says the same ("这里也不叫 新功能 … 叫 这次更新"), from the same test of a newer one
        self.assertIn('Label(WhatsNew.newer(model) != nil ? T.whatsNew : T.thisUpdate, systemImage: "sparkles")', whats)
        self.assertIn('private var newer: (version: String, url: URL, notes: [WhatsNew.Item])? { WhatsNew.newer(model) }', whats)
        self.assertIn('Bundle.main.url(forResource: "whats-new", withExtension: "json")', whats)
        model = (SWIFT / 'Model.swift').read_text()
        self.assertIn('@Published var newerLauncher: (version: String, url: URL, notes: [WhatsNew.Item])?', model)
        self.assertIn('found["notes"] as? [[String: String]]', model)


if __name__ == '__main__':
    unittest.main()
