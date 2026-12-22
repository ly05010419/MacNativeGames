"""What the Launcher's window and the porting code (MacNativeGames, beside this repository: tests/_repos.py) must agree
on. These checks read both repositories, so they live here; until 2026-11-20 they were parts of MacNativeGames tests
(test_active_players, test_app_signature_requirement, test_launcher_acnh / eow / odyssey, test_launcher_tab_storage,
test_memory_saver, test_oot_quick_start, test_prebuilt), which keep their engine halves (user 2026-11-20: the Launcher's
code apart from the porting code)."""
import re
import subprocess
import tarfile
import tempfile
import unittest
from pathlib import Path

from _repos import MAC, LREPO, PORTING as ROOT  # noqa: E402  (MacNativeGames on sys.path)
from tools.builder import games  # noqa: E402
from tools.builder_app import make_app  # noqa: E402  (mac/make_app.py)

SWIFT = MAC / 'Sources/MNGBuilder'


class ActivePlayers(unittest.TestCase):
    """test_active_players: the Launcher reports as every game does (games/totk/runtime/mng_active.h)."""

    def test_the_launcher_uses_the_same_files_address_and_fields(self):
        swift = (SWIFT / 'UsageStats.swift').read_text()
        header = (ROOT / 'games/totk/runtime/mng_active.h').read_text()
        self.assertIn('https://mac-native-games.com/v1/ping', swift)
        self.assertIn('#define MNG_ACTIVE_URL "https://mac-native-games.com/v1/ping"', header)
        for name in ('install-id.txt', 'usage-stats-off', 'usage-sent', 'Library/Application Support/MacNativeGames', 'MNG_HOME'):
            self.assertIn(name, swift, name)
            self.assertIn(name, header, name)
        self.assertIn('["install": id, "app": app, "platform": "mac", "version": version]', swift)
        app = (SWIFT / 'App.swift').read_text()
        self.assertIn('UsageStats.start()', app)
        self.assertIn('Settings { UsageStatsSettings() }', app)   # MNG Launcher > Settings…: the switch


class Signature(unittest.TestCase):
    """test_app_signature_requirement: the Launcher's ad-hoc signature names its bundle ID, as build_app.sign_app."""

    def test_the_launcher_names_its_bundle_id(self):
        self.assertIn('designated => identifier "{BUNDLE_ID}"', (MAC / 'make_app.py').read_text())


class Games(unittest.TestCase):
    """test_launcher_acnh / eow / odyssey / xc3 / kirby / mvdk / wonder / ssbu / ot0 / ori / pokesv / pla / unicorn / by3 /
    alc / lm3 / p5r / mk8dx: each game the engine builds is a case on both Launchers, with its pages."""

    def test_every_game_with_pages_is_a_case(self):
        catalog = re.search(r'static let all = \[[^\]]*\]', (SWIFT / 'GameStrings.swift').read_text()).group(0)
        for game in ('fefw', 'acnh', 'eow', 'odyssey', 'xc3', 'kirby', 'mvdk', 'wonder', 'ssbu', 'ot0', 'ori',
                     'pokesv', 'pla', 'unicorn', 'by3', 'alc', 'lm3', 'p5r', 'mk8dx', 'ark', 'jamboree'):
            self.assertIn(f'"{game}"', catalog, game)

    def test_every_game_the_engine_builds_is_a_case_with_its_name(self):
        """tests/test_launcher_xc3 / kirby / mvdk / wonder (user 2026-12-01: "加入 建议第一批"): the four come after the ten,
        in this order, then ssbu / ot0 / ori (the same day: "第一档 加入"), then the third batch (pokesv, pla, unicorn, by3,
        alc, lm3, p5r), with names in both languages, a platforms line and colours of their own. None of the first two
        batches is on the iPhone Launcher (no iPhone / iPad build in games/<game>); of the third, Arceus is (games/pla/ios,
        the shared port build, scheme mng-pla) and Persona 5 Royal is not (its games/p5r/ios build stops before packing)."""
        from tools.builder_jobs import repo
        source = (SWIFT / 'GameStrings.swift').read_text()
        listed = re.findall(r'"(\w+)"', re.search(r'static let all = \[([^\]]*)\]', source).group(1))
        # the order the user set on 2026-12-04 and 2026-12-10 (GameStrings.swift says how), the Nintendo Switch 2 Edition
        # of Tears of the Kingdom since 2026-12-11 (tests/test_launcher_tk2.py), and the Zelda cases right after Donkey
        # Kong Bananza since 2026-12-12 ("ns1王国 和 旷野 放在大金刚 后面", "ns2的王国也放大金刚后面", "ns2王国 放ns1前面"),
        # Breath of the Wild's Switch 2 Edition the same way since 2026-12-16 (tests/test_launcher_bw2.py),
        # Splatoon Raiders and Jamboree after Pokopia since 2026-12-21
        self.assertEqual(listed, ['oot', 'dkb', 'tk2', 'totk', 'bw2', 'botw', 'acnh', 'mk8dx', 'odyssey', 'eow', 'pkp', 'splr',
                                  'jamboree', 'p5r', 'fefw', 'xc3', 'kirby', 'mvdk', 'wonder', 'ssbu', 'lm3', 'pokesv', 'pla', 'ot0',
                                  'ori', 'unicorn', 'by3', 'alc', 'dread', 'tmnt', 'ark'])
        self.assertEqual(set(listed), set(repo.GAMES))
        iphone = re.search(r'static let onIPhone = \[([^\]]*)\]', source).group(1)
        names = source[source.index('static func gameName'):source.index('static func gamePlatforms')]
        colors = source[source.index('static func gameColors'):]
        hints = (SWIFT / 'Strings.swift').read_text()
        hints = hints[hints.index('static func filesFor'):]
        for game in ('fefw', 'xc3', 'kirby', 'mvdk', 'wonder', 'ssbu', 'ot0', 'ori', 'pokesv', 'pla', 'unicorn', 'by3', 'alc', 'lm3', 'p5r',
                     'mk8dx', 'ark', 'jamboree'):
            self.assertIn(f'case "{game}": return s(', names, game)
            self.assertIn(f'case "{game}": return [Color(', colors, game)
            self.assertIn(f'case "{game}": return s("Drop', hints, game)
            if game == 'pla':
                self.assertIn(f'"{game}"', iphone, game)
                self.assertIn("port_ipa.Port(\n    game='pla'", (ROOT / 'games/pla/ios/tools/build_ipa.py').read_text())
            elif game == 'p5r':
                self.assertNotIn(f'"{game}"', iphone, game)
                self.assertIn('check() below stops before anything is packed', (ROOT / 'games/p5r/ios/tools/build_ipa.py').read_text())
            elif game == 'mk8dx':   # its iPhone / iPad build is the shared port build, not tried with the iPhone Launcher yet
                self.assertNotIn(f'"{game}"', iphone, game)
                self.assertIn("game='mk8dx'", (ROOT / 'games/mk8dx/ios/tools/build_ipa.py').read_text())
            else:
                self.assertNotIn(f'"{game}"', iphone, game)
                self.assertFalse((ROOT / f'games/{game}/ios').exists(), game)

    def test_the_window_shows_the_engine_s_pages(self):
        model = (SWIFT / 'Model.swift').read_text()
        self.assertEqual(games.PAGES['fefw'], ('controls', 'storage', 'saves'))
        self.assertIn('"fefw": ["controls", "storage", "saves"]', model)
        self.assertEqual(games.PAGES['eow'], ('controls', 'storage', 'saves'))
        self.assertIn('"eow": ["controls", "storage", "saves"]', model)
        self.assertEqual(games.PAGES['xc3'], ('controls', 'storage', 'saves'))
        self.assertIn('"xc3": ["controls", "storage", "saves"]', model)
        for game in ('mvdk', 'wonder', 'ssbu', 'ot0', 'ori'):
            self.assertEqual(games.PAGES[game], ('storage', 'saves'))
            self.assertIn(f'"{game}": ["storage", "saves"]', model)
        self.assertNotIn('kirby', games.PAGES)   # its data is in "Kirby Data" next to the app, not the pages' folder
        self.assertNotIn('"kirby":', model)
        for game in ('pokesv', 'alc', 'p5r'):   # the third batch (tools/builder/games.py says why for each)
            self.assertEqual(games.PAGES[game], ('storage', 'saves'))
            self.assertIn(f'"{game}": ["storage", "saves"]', model)
        self.assertEqual(games.PAGES['lm3'], ('controls', 'storage', 'saves'))   # key bindings since PR #2353
        self.assertEqual(games.PAGES['mk8dx'], ('controls', 'storage', 'saves'))   # Odyssey's runtime and key bindings
        self.assertIn('"mk8dx": ["controls", "storage", "saves"]', model)
        self.assertIn('"lm3": ["controls", "storage", "saves"]', model)
        self.assertEqual(games.PAGES['ark'], ('controls', 'storage', 'saves'))
        self.assertIn('"ark": ["controls", "storage", "saves"]', model)
        self.assertEqual(games.PAGES['splr'], ('controls', 'storage', 'saves'))
        self.assertIn('"splr": ["controls", "storage", "saves"]', model)
        self.assertEqual(games.PAGES['jamboree'], ('controls', 'storage', 'saves'))
        self.assertIn('"jamboree": ["controls", "storage", "saves"]', model)
        for game in ('pla', 'by3'):   # a shader cache inside the app, an app that runs the game from its work folder
            self.assertEqual(games.PAGES[game], ('saves',))
            self.assertIn(f'"{game}": ["saves"]', model)
        self.assertNotIn('unicorn', games.PAGES)   # its saves and shader cache are in the work folder its app runs from
        self.assertNotIn('"unicorn":', model)


class StoragePage(unittest.TestCase):
    """test_launcher_tab_storage: the Storage page's button is the engine's safe clean (tab_storage)."""

    def test_the_page_s_button_is_the_safe_clean(self):
        page = (SWIFT / 'StorageTab.swift').read_text()
        self.assertIn('static let safeClean = T.s("Free space safely", "安全清理空间")', page)
        self.assertIn('Ask.safeClean(app)', page)
        self.assertIn('if f.prunable == true', page)
        clean = page[page.index('private func safeClean()'):]
        self.assertLess(clean.index('await load()'), clean.index('await measure(StorageState.workFolder)'))   # the size now, after it
        self.assertNotIn('"storage", "clean"', (SWIFT / 'Questions.swift').read_text())   # emptying it: the command line's
        self.assertNotIn('confirmationDialog', page)


class MemorySaver(unittest.TestCase):
    """test_memory_saver: the card's switches call the engine's storage tab (memory_saver)."""

    def test_the_card_shows_the_switch(self):
        home = (SWIFT / 'HomePage.swift').read_text()
        strings = (SWIFT / 'Strings.swift').read_text()
        self.assertIn('static let memorySaver = s("Memory saver mode", "开启省内存模式")', strings)
        self.assertIn('Toggle(T.memorySaver, isOn: Binding(get: { saver.on }, set: { setSaver($0) }))', home)
        self.assertIn('Ask.setMemorySaver(app.app, on)', home)
        self.assertIn('Ask.memorySaver(app)', home)   # read ahead by app (GameCardState.preload)
        self.assertIn('.task(id: app.app) { await loadSaver() }', home)
        self.assertIn('static let diagnostics = s("Diagnostic mode", "诊断模式")', strings)
        self.assertIn('Toggle(T.diagnostics, isOn: Binding(get: { diagnostics.on }, set: { setDiagnostics($0) }))', home)
        self.assertIn('Ask.setDiagnostics(app.app, on)', home)
        # under the start button, not inside a page (it shows whether or not a page is open)
        body = home[home.index('Button(action: start)'):]
        self.assertLess(body.index('Toggle(T.memorySaver'), body.index('One button named after the update'))


class NewerCode(unittest.TestCase):
    def test_the_window_says_which_games_it_has(self):
        """The code may be newer: a game without a case here asks for a newer Launcher (classify.needs_newer_launcher)."""
        self.assertIn('env["MNG_LAUNCHER_GAMES"] = GameCatalog.all.joined(separator: ",")', (SWIFT / 'Jobs.swift').read_text())


class QuickStart(unittest.TestCase):
    """test_oot_quick_start: the card's 快速启动 sends the engine's request; no diagnostic page."""

    def test_the_card_button_follows_the_game_pages_and_sends_the_same_request(self):
        home = (SWIFT / 'HomePage.swift').read_text()
        self.assertLess(home.index('ForEach(T.gamePages.filter'), home.index('Button { model.quickStart(app) } label: { Text(T.quickStart)'))
        model = (SWIFT / 'Model.swift').read_text()
        self.assertIn('start(BuildRequest(update: app.app, quick: true))', model)
        self.assertIn('quick: quick ? true : nil))', model)   # the Build page's switch: the same field
        self.assertIn('Toggle(T.quickStart', (SWIFT / 'ActionSection.swift').read_text())

    def test_the_installed_list_names_a_quick_app(self):
        self.assertIn("'shaders': info.get('MNGShaders') or 'full'", (ROOT / 'tools/builder_jobs/installed.py').read_text())
        self.assertIn('if app.shaders == "title"', (SWIFT / 'HomePage.swift').read_text())
        self.assertIn('model.updateShaders(app)', (SWIFT / 'HomePage.swift').read_text())
        self.assertIn('var quick: Bool? = nil', (SWIFT / 'Reports.swift').read_text())

    def test_the_diagnostic_page_is_gone(self):
        self.assertFalse((SWIFT / 'DiagTab.swift').exists())
        for name in ('Model.swift', 'HomePage.swift', 'Strings.swift'):
            text = (SWIFT / name).read_text()
            self.assertNotIn('"diag"', text, name)
            self.assertNotIn('DiagPage', text, name)

    def test_the_quick_start_says_it_carries_the_diagnostics(self):
        strings = (SWIFT / 'Strings.swift').read_text()
        start = strings.index('static let quickStartHelp')
        definition = strings[start:strings.index('static let', start + 1)]   # both languages, over two lines
        self.assertIn('诊断', definition)
        self.assertIn('diagnostic', definition)


class SourceArchive(unittest.TestCase):
    """test_prebuilt: a release's source.tar.gz carries the porting commit's .prebuilt programs."""

    def test_the_archive_carries_the_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp) / 'repo'; repo.mkdir()

            def git(*args):
                return subprocess.run(['git', '-C', str(repo), *args], check=True, capture_output=True)
            git('init', '-q')
            for name in ('build_app.py', 'tools/builder_jobs/__main__.py',
                         'games/totk/third_party/d2r_gfx/gfx/nvn/totk_seed_image.h',
                         'games/oot/ios/tools/seed_image.py', 'games/totk/ios/tools/seed_image.py'):
                (repo / name).parent.mkdir(parents=True, exist_ok=True)
                (repo / name).write_text('# fixture\n')
            git('add', '.')
            git('-c', 'user.name=Test', '-c', 'user.email=test@example.invalid', '-c', 'commit.gpgsign=false', 'commit', '-qm', 'x')
            folder = Path(tmp) / 'p/.prebuilt'; folder.mkdir(parents=True)
            (folder / 'manifest.json').write_text('{}'); (folder / 'hactool').write_bytes(b'hac')
            archive = Path(tmp) / 'source.tar.gz'
            make_app.source_archive(repo, archive, prebuilt=folder)
            with tarfile.open(archive) as tar:
                names = tar.getnames()
                self.assertIn('build_app.py', names)
                self.assertIn('.prebuilt/hactool', names)
                self.assertEqual(tar.getmember('.prebuilt/hactool').uname, '')

    def test_a_portable_launcher_carries_them(self):
        text = (MAC / 'make_app.py').read_text()
        self.assertIn("source_archive(REPO, stage / 'Contents/Resources/source.tar.gz', prebuilt=programs)", text)


if __name__ == '__main__':
    unittest.main()
