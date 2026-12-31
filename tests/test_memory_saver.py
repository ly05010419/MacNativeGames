"""MNG Launcher's "开启省内存模式" switch (user 2026-11-16: "launcher 里 增加一个 CheckBox 叫 开启省内存模式 我可以随时打开和
关闭"; on by default since the night: "目标 12g"): the card writes memory-saver.txt in the game's data folder, next to
controls.txt, where the runtime reads it at the next start (nvn_mtl.m warm_resident_mode); on is the default (no file),
off is "off". Ocarina of Time, Breath of the Wild and Tears of the Kingdom's Nintendo Switch 2 Edition have it."""
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder_jobs import memory_saver, tabs  # noqa: E402

# the card's switches (HomePage.swift, Strings.swift) are checked in
# launcher/tests/test_porting_contract.py


def fake_app(folder, bundle_id, version=None):
    app = Path(folder) / 'Game.app'
    (app / 'Contents').mkdir(parents=True)
    info = {'CFBundleIdentifier': bundle_id}
    if version: info['CFBundleShortVersionString'] = version   # build_app.py: the game version
    (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    return app


class MemorySaverTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.home = Path(self.tmp.name) / 'home'
        self.data = self.home / 'Library/Application Support/MacNativeGames/OcarinaOfTime'

    def call(self, action, args=None, bundle='org.macnativegames.oot', version=None):
        folder = Path(self.tmp.name) / f'{bundle}-{version}'
        app = fake_app(folder, bundle, version) if not folder.exists() else folder / 'Game.app'
        return tabs.call('storage', action, str(app), args, home=str(self.home))

    def test_on_by_default_off_writes_the_file_the_game_reads(self):
        r = self.call('memory_saver')
        self.assertTrue(r['ok'], r)
        self.assertEqual((r['result']['available'], r['result']['on'], r['result']['default']), (True, True, True))   # no file: on
        r = self.call('set_memory_saver', {'on': False})
        self.assertTrue(r['ok'] and not r['result']['on'], r)
        self.assertEqual((self.data / 'memory-saver.txt').read_text(), 'off\n')
        self.assertEqual(Path(r['result']['file']).parent, self.data)   # next to controls.txt (games/oot/app/launcher.m)
        self.assertEqual([p.name for p in self.data.iterdir()], ['memory-saver.txt'])   # no temporary file left
        r = self.call('set_memory_saver', {'on': True})
        self.assertTrue(r['ok'] and r['result']['on'], r)
        self.assertFalse((self.data / 'memory-saver.txt').exists())   # the default: no file
        self.assertTrue(self.call('set_memory_saver', {'on': True})['ok'])   # on twice is fine

    def test_on_and_an_empty_file_read_as_on(self):
        self.data.mkdir(parents=True)
        for text in ('on\n', '', '\n'):
            (self.data / 'memory-saver.txt').write_text(text)
            self.assertTrue(self.call('memory_saver')['result']['on'], repr(text))

    def test_a_word_the_game_does_not_know_is_shown(self):
        self.data.mkdir(parents=True)
        (self.data / 'memory-saver.txt').write_text('yes\n')
        r = self.call('memory_saver')['result']
        self.assertEqual((r['on'], r['unknown_word']), (True, 'yes'))   # the game reads it as the default, on (warm_saver_word -1)

    def test_breath_of_the_wild_190_has_it_in_its_own_data_folder(self):
        # its runtime reads memory-saver.txt too (nvn_mtl.m warm_resident_mode, GAME_BOTW190): the saver kept its frame
        # times on a Kakariko route with about 1.3 GB less peak memory, so the card offers the same switch
        botw = dict(bundle='org.macnativegames.botw', version='1.9.0')
        r = self.call('memory_saver', **botw)
        self.assertTrue(r['ok'] and r['result']['available'] and r['result']['on'], r)
        r = self.call('set_memory_saver', {'on': False}, **botw)
        self.assertTrue(r['ok'] and not r['result']['on'], r)
        self.assertEqual((self.home / 'Library/Application Support/MacNativeGames/BotW/memory-saver.txt').read_text(), 'off\n')
        self.assertFalse(self.data.exists())   # not Ocarina of Time's
        self.assertFalse(self.call('diagnostics', **botw)['result']['available'])   # its launcher has no such start

    def test_breath_of_the_wild_ns2_has_it_in_its_own_data_folder(self):
        bw2 = dict(bundle='org.macnativegames.botw2', version='1.9.0')
        r = self.call('memory_saver', **bw2)
        self.assertTrue(r['ok'] and r['result']['available'] and r['result']['on'], r)
        r = self.call('set_memory_saver', {'on': False}, **bw2)
        self.assertTrue(r['ok'] and not r['result']['on'], r)
        bw2_file = self.home / 'Library/Application Support/MacNativeGames/BotW2/memory-saver.txt'
        self.assertEqual(bw2_file.read_text(), 'off\n')
        self.assertFalse(self.data.exists())   # not Ocarina of Time's
        r = self.call('set_memory_saver', {'on': True}, **bw2)
        self.assertTrue(r['ok'] and r['result']['on'], r)
        self.assertFalse(bw2_file.exists())
        self.assertFalse(self.call('diagnostics', **bw2)['result']['available'])

    def test_tears_of_the_kingdom_ns2_has_it_in_its_own_data_folder(self):
        tk2 = dict(bundle='org.macnativegames.totk2', version='1.4.3')
        r = self.call('memory_saver', **tk2)
        self.assertTrue(r['ok'] and r['result']['available'] and r['result']['on'], r)
        r = self.call('set_memory_saver', {'on': False}, **tk2)
        self.assertTrue(r['ok'] and not r['result']['on'], r)
        tk2_file = self.home / 'Library/Application Support/MacNativeGames/TOTK2/memory-saver.txt'
        self.assertEqual(tk2_file.read_text(), 'off\n')
        self.assertFalse(self.data.exists())   # not Ocarina of Time's
        r = self.call('set_memory_saver', {'on': True}, **tk2)
        self.assertTrue(r['ok'] and r['result']['on'], r)
        self.assertFalse(tk2_file.exists())
        self.assertFalse(self.call('diagnostics', **tk2)['result']['available'])

    def test_breath_of_the_wild_160_has_none(self):
        # 1.6.0 was not measured and its runtime keeps every list whatever the file says: a switch there would do nothing
        for version in ('1.6.0', None):   # None: an app without the version is not offered it either
            r = self.call('memory_saver', bundle='org.macnativegames.botw', version=version)
            self.assertTrue(r['ok'] and not r['result']['available'], (version, r))
            self.assertFalse(self.call('set_memory_saver', {'on': False}, bundle='org.macnativegames.botw', version=version)['ok'])
        self.assertFalse((self.home / 'Library/Application Support/MacNativeGames/BotW/memory-saver.txt').exists())

    def test_tears_of_the_kingdom_has_none(self):   # 1.4.3, the Switch 1 game: not measured, its runtime keeps every list
        r = self.call('memory_saver', bundle='org.macnativegames.totk')
        self.assertTrue(r['ok'], r)
        self.assertFalse(r['result']['available'])
        r = self.call('set_memory_saver', {'on': True}, bundle='org.macnativegames.totk')
        self.assertFalse(r['ok'])
        self.assertFalse((self.home / 'Library/Application Support/MacNativeGames/TOTK/memory-saver.txt').exists())
        self.assertFalse(self.call('set_memory_saver', {'on': 'yes'})['ok'])   # only true / false

    def test_the_diagnostics_switch_writes_its_own_file(self):   # user 2026-11-16: "诊断模式 也改成 CheckBox"
        r = self.call('diagnostics')
        self.assertTrue(r['ok'] and r['result']['available'] and not r['result']['on'], r)
        r = self.call('set_diagnostics', {'on': True})
        self.assertTrue(r['ok'] and r['result']['on'], r)
        self.assertEqual((self.data / 'diagnostics.txt').read_text(), 'on\n')
        self.assertFalse((self.data / 'memory-saver.txt').exists())   # the other switch is not touched
        self.assertTrue(self.call('set_diagnostics', {'on': False})['ok'])
        self.assertFalse((self.data / 'diagnostics.txt').exists())
        self.assertFalse(self.call('diagnostics', bundle='org.macnativegames.totk')['result']['available'])

    def test_words_match_the_runtime(self):
        self.assertEqual([memory_saver.word(w) for w in ('on\n', ' on ', '', 'off\n', 'ON')], ['on', 'on', '', 'off', None])
        # the runtime's default is the switch's (nvn_warm_resident.h)
        h = (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_warm_resident.h').read_text()
        self.assertIn('#define WARM_SAVER_DEFAULT 1', h)   # user 2026-11-16 night: "目标 12g"
        self.assertIs(memory_saver.SWITCHES['memory_saver'][3], True)
        # the card's help says the same default as the runtime: it said "Off (the default)" while the game took on
        strings = (ROOT / 'launcher/Sources/MNGBuilder/Strings.swift').read_text()
        help_ = strings[strings.index('static let memorySaverHelp = s("'):]
        self.assertTrue(help_.startswith('static let memorySaverHelp = s("On (the default):'), help_[:80])
        self.assertIn('"开（默认）：', help_[:help_.index('\n    static')])
        unknown = strings[strings.index('static func memorySaverUnknown'):]
        self.assertIn('which the game reads as the default, on', unknown[:unknown.index('\n    }')])
        self.assertIs(memory_saver.SWITCHES['diagnostics'][3], False)



if __name__ == '__main__':
    unittest.main()
