"""MNG Launcher step 3: the player chooses where a new game goes, no default (user 2026-11-17: "launcher 打包的时候 第三步
让用户 自己选择位置 不要有默认位置，用户选一个位置 自动生成app目录和build目录 然后打包"); the app goes into
<location>/app, the build's work files into <location>/build/<game>. And the window shows the Launcher's version at its
bottom right (same day: "launcher 右下角 显示 版本号")."""
import sys
import tempfile
import unittest
from pathlib import Path

from _repos import MAC, LREPO, PORTING as ROOT  # noqa: E402  (MacNativeGames; MAC: launcher/)
sys.path.insert(0, str(ROOT))

from tools.builder_jobs import build_job, repo  # noqa: E402

SWIFT = MAC / 'Sources/MNGBuilder'


class NoDefaultLocation(unittest.TestCase):
    def test_the_model_has_no_default_and_derives_app_and_build(self):
        model = (SWIFT / 'Model.swift').read_text()
        self.assertIn('location = defaults.string(forKey: "location") ?? ""', model)
        self.assertNotIn('"/Applications"', model)   # the old default apps folder
        self.assertIn('appendingPathComponent("app")', model)
        self.assertIn('appendingPathComponent("build")', model)
        self.assertIn('+ (plan?.game != nil && needsLocation ? [T.locationNeeded] : [])', model)   # no build without one
        self.assertIn('for folder in [outputDir, workRoot] where !folder.isEmpty', model)   # both made at the start

    def test_step_three_asks_for_it(self):
        content = (SWIFT / 'ContentView.swift').read_text()
        self.assertIn('LocationSection()', content)
        self.assertNotIn('FoldersSection', content)
        self.assertIn('T.updatesInPlace(app)', content)   # an installed game is updated where it is

    def test_a_chosen_location_makes_app_and_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            location = Path(tmp) / 'Games'
            request = {'plan': {'game': 'totk', 'base': '/x/base.nsp', 'keys': '/x/prod.keys'},
                       'output_dir': str(location / 'app'), 'work_root': str(location / 'build'), 'platform': 'macos'}
            script, argv, work, out, kind, game = build_job.command(request)
            self.assertEqual(work, location / 'build' / 'totk')
            self.assertEqual(out, location / 'app' / f'{repo.GAMES["totk"]}.app')
            self.assertEqual(argv[argv.index('--work') + 1], str(work))
            self.assertEqual(argv[argv.index('-o') + 1], str(out))
            self.assertEqual(kind, 'full')


class Version(unittest.TestCase):
    def test_the_title_shows_the_version_and_whats_new_sits_bottom_right(self):
        # user 2026-11-21: "替换 这个 version 信息， version信息 放在 窗口 title 上 MNG Launcher - 1.1.2", the button
        # "what's new" showing this version's changes in its place
        app = (SWIFT / 'App.swift').read_text()
        self.assertIn('HStack(spacing: 0) { LauncherUpdateProgress(); WhatsNewButton() }', app)
        self.assertIn('info["CFBundleShortVersionString"]', app)
        self.assertNotIn('VersionLabel', app)
        whats = (SWIFT / 'WhatsNew.swift').read_text()
        # the notes themselves: a file each version commits (test_launcher_whats_new.py)
        self.assertIn('.sheet(isPresented: $shown) { WhatsNewSheet().environmentObject(model) }', whats)
        self.assertIn('.background(Color.green, in: Capsule())', whats)   # "按钮 用绿色 大一点"
        self.assertIn('.font(.body.weight(.semibold))', whats)
        self.assertNotIn('BuilderApp.windowTitle', whats)   # "去掉 游戏安装器 和 版本号" from the sheet
        self.assertIn('Text(T.whatsNewClose).frame(minWidth: 72)', whats)   # "按键 长一点"
        self.assertIn('static let whatsNew = s("What\'s New", "新功能")', (SWIFT / 'Strings.swift').read_text())

    def test_whats_new_opens_by_itself_once_per_version(self):
        # user 2026-11-21: "每个新版本 第一次 启动 自动 打开 下次就不要了": a release remembers the version whose list
        # it showed; a checkout's build (no version, a new one every build) never opens it by itself
        whats = (SWIFT / 'WhatsNew.swift').read_text()
        self.assertIn('@AppStorage("whatsNewSeen") private var seen = ""', whats)
        self.assertIn('Paths.isRelease ? Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String : nil', whats)
        self.assertIn('guard let version else { return false }\n        return seen != version', whats)
        self.assertIn('guard WhatsNew.opensByItself(seen: seen, version: version) || test else { return }', whats)
        # seen only once the sheet is on screen ("2", 2026-11-21: asked for and not shown, it opens again)
        self.assertIn('.onAppear { if let version = WhatsNew.releaseVersion { seen = version } }', whats)
        self.assertNotIn('if let version { seen = version }', whats)
        self.assertIn('for _ in 0..<40 where !NSApp.windows.contains(where: { $0.isVisible }) {', whats)
        self.assertIn('!Paths.isRelease && ["1", "update"].contains(ProcessInfo.processInfo.environment["MNG_TEST_WHATS_NEW"])', whats)


if __name__ == '__main__':
    unittest.main()
