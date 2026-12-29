"""The Launcher's version label (user 2026-11-17: "版本号 不对？？？"): make_app.py's --version defaulted to 1.0.0, so every
Launcher built from a checkout said "MNG Launcher 1.0.0", a release that is not it. Only a release (--portable) has a
version, and it must name it; a checkout's build says 开发版 and its commit."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

from _repos import MAC, LREPO, PORTING as ROOT  # noqa: E402  (MacNativeGames; MAC: launcher/)
sys.path.insert(0, str(ROOT))
from tools.builder_app import make_app  # noqa: E402

SOURCES = MAC / 'Sources/MNGBuilder'


class LauncherVersion(unittest.TestCase):
    def test_no_made_up_default(self):
        text = (MAC / 'make_app.py').read_text()
        self.assertNotIn("default='1.0.0'", text)

    def test_a_release_must_name_its_version(self):
        with self.assertRaisesRegex(SystemExit, '--portable needs --version'):
            make_app.main(['--portable', '-o', '/tmp/never/MNG Launcher.app'])

    def test_a_checkout_build_says_development_build(self):
        # the version is in the window's title (user 2026-11-21: "MNG Launcher - 1.1.2", in Chinese "MNG 游戏安装器")
        app = (SOURCES / 'App.swift').read_text()
        self.assertIn('Window(Self.windowTitle(code: nil), id: "main")', app)
        self.assertIn('T.windowTitle(release: Paths.isRelease, version: info["CFBundleShortVersionString"]', app)
        strings = (SOURCES / 'Strings.swift').read_text()
        self.assertIn('static let windowName = s("MNG Launcher", "MNG 游戏安装器")', strings)
        self.assertIn('Text(T.windowName).font(.largeTitle.weight(.bold))', (SOURCES / 'HomePage.swift').read_text())
        self.assertIn('guard release else { return "\\(windowName) - " + s("development build', strings)
        self.assertIn('开发版', strings)

    def test_the_title_says_the_code_in_use(self):
        """User 2026-12-29: "launcher标题 要求 显示 代码的 version". The function itself, built alone; the window hands it the
        number of the code its jobs run with, which a code update changes."""
        app, strings = (SOURCES / 'App.swift').read_text(), (SOURCES / 'Strings.swift').read_text()
        self.assertIn('.navigationTitle(Self.windowTitle(code: model.codeNumbers.here))', app)
        swiftc = shutil.which('swiftc')
        if not swiftc:
            self.skipTest('no swiftc on this Mac')
        made = re.search(r'    static func windowTitle\(.*?\n    }\n', strings, re.S).group()
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'main.swift', Path(folder) / 'title'
            source.write_text('enum T {\n    static let windowName = "MNG 游戏安装器"\n    static func s(_ en: String, _ zh: String) -> String { zh }\n'
                              + made + '}\nfor code in [nil, 0, 3460] as [Int?] { print(T.windowTitle(release: true, version: "1.3.1", commit: "abc", code: code)) }\n'
                              'print(T.windowTitle(release: false, version: "1.0", commit: "abc12345", code: 3460))\n')
            subprocess.run([swiftc, '-swift-version', '5', '-o', program, source], check=True, capture_output=True)
            said = subprocess.run([program], check=True, capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(said, ['MNG 游戏安装器 - 1.3.1', 'MNG 游戏安装器 - 1.3.1', 'MNG 游戏安装器 - 1.3.1 · 代码 3460',
                                'MNG 游戏安装器 - 开发版 abc12345'])


if __name__ == '__main__':
    unittest.main()
