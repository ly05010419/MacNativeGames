"""MNG Launcher in System Settings > General > Language & Region > Applications (issue #2447): macOS lists an app there
only when its Info.plist declares the languages it has (CFBundleLocalizations), as build_app.py does for the game apps.
The window already follows the language picked there: T.zh reads Locale.preferredLanguages, which takes the app's own
AppleLanguages (measured 2026-12-02: "-AppleLanguages (zh-Hans)" gives zh-Hans, "(en)" en), and keeps Traditional Chinese
in Chinese; Bundle.main.preferredLocalizations would not (it gave "en" for every choice there)."""
import importlib.util
import sys
import unittest
from pathlib import Path

MAC = Path(__file__).resolve().parents[1]


def load_make_app():
    spec = importlib.util.spec_from_file_location('make_app_languages', MAC / 'make_app.py')
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


class LauncherLanguages(unittest.TestCase):
    def test_the_app_declares_english_and_simplified_chinese(self):
        info = load_make_app().info(MAC.parent)
        self.assertEqual(info['CFBundleDevelopmentRegion'], 'en')
        self.assertEqual(info['CFBundleLocalizations'], ['en', 'zh-Hans'])   # the two languages of T.s(en, cn)

    def test_the_window_reads_the_apps_own_language(self):
        strings = (MAC / 'Sources/MNGBuilder/GameStrings.swift').read_text()
        self.assertIn('static let zh = (Locale.preferredLanguages.first ?? "en").hasPrefix("zh")', strings)
        self.assertNotIn('preferredLocalizations', strings)


if __name__ == '__main__':
    unittest.main()
