"""Tears of the Kingdom, Nintendo Switch 2 Edition (tk2) in MNG Launcher (2026-12-11, user: "添加ns2 王国 新游戏到
launcher"): a case beside the Switch 1 one, built from its .nup through build_app.py's Switch 2 path as Bananza is, with
the release's prebuilt runtime (no command line tools), and found again once installed. The .nup files here are made up:
a package table and no game data."""
import os
from pathlib import Path
import plistlib
import re
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tests'))

import build_app  # noqa: E402
import update_runtime  # noqa: E402
from nup_packages import TOTK, TOTK2, fmt, make_nup  # noqa: E402
from tools import launcher_source, mac_memory, nup_title, prebuilt  # noqa: E402
from tools.builder import game_state, games, gui_controls_table, keyboard_layout, saves, start_options, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tab_controls, tab_settings, tabs  # noqa: E402

SWIFT = ROOT / 'launcher/Sources/MNGBuilder'


def swift_list(name):
    """GameCatalog.<name> in GameStrings.swift."""
    source = (SWIFT / 'GameStrings.swift').read_text()
    return re.findall(r'"(\w+)"', re.search(rf'static let {name} = \[([^\]]*)\]', source).group(1))


class Case(unittest.TestCase):
    def test_beside_the_switch_1_case_on_the_mac_only(self):
        games = swift_list('all')
        # right before its Switch 1 case (user 2026-12-12: "ns2王国 放ns1前面"; both after Donkey Kong Bananza)
        self.assertEqual(games[games.index('tk2') + 1], 'totk')
        self.assertNotIn('tk2', swift_list('onIPhone'))   # no iPhone / iPad build of it
        self.assertFalse((ROOT / 'games/totk2/ios').exists())

    def test_its_name_line_colours_and_what_to_drop(self):
        source = (SWIFT / 'GameStrings.swift').read_text()
        names = source[source.index('static func gameName'):source.index('static func gamePlatforms')]
        lines = source[source.index('static func gamePlatforms'):source.index('static func gameColors')]
        colours = source[source.index('static func gameColors'):]
        self.assertIn('case "tk2": return s("Zelda: Tears of the Kingdom – Nintendo Switch 2 Edition", '
                      '"塞尔达传说 王国之泪 Nintendo Switch 2 Edition")', names)
        self.assertIn('case "tk2", "bw2", "fefw", "splr": return s("Switch 2 · Mac · early", "Switch 2 · Mac · 早期")', lines)
        self.assertIn('case "tk2": return [Color(', colours)
        hints = (SWIFT / 'Strings.swift').read_text()
        hints = hints[hints.index('static func filesFor'):]
        # its .nup alone: build_app.py main_ns2 wants updates/0 in a dump folder, and none of this edition was built
        self.assertIn('case "tk2": return s("Drop the .nup package of the Nintendo Switch 2 Edition (1.4.3).", '
                      '"拖入 Nintendo Switch 2 Edition 的 .nup 包（1.4.3）。")', hints)


class Engine(unittest.TestCase):
    def test_the_app_is_build_app_s(self):
        name, bundle, executable = build_app.APPS['tk2']
        self.assertEqual(repo.GAMES['tk2'], name)
        self.assertEqual((name, bundle, executable), ('Tears of the Kingdom NS2', 'org.macnativegames.totk2', 'TOTK2'))
        self.assertIn(bundle, installed.bundle_ids())
        self.assertEqual(repo.game_of_title(nup_title.TOTK2_TITLE), 'tk2')

    def test_the_launcher_carries_its_folders(self):
        self.assertEqual(repo.GAME_FOLDERS['tk2'], ('totk', 'totk2'))
        self.assertIn('totk2', launcher_source.kept_games())

    def test_the_release_compiles_its_runtime(self):
        """classify.PREBUILT_GAMES says page 1 needs no command line tools for it: true only when tools/prebuilt.py
        compiles its runtime (games/totk/Makefile) and signs it as a runtime, and a build takes it with its own list."""
        self.assertIn('tk2', classify.PREBUILT_GAMES)
        self.assertIn('tk2', prebuilt.TOTK_VERSIONS)
        name = prebuilt.runtime_name('tk2')
        self.assertIn(name, prebuilt.NAMES)
        self.assertIn(name, prebuilt.RUNTIME_NAMES)   # the entitlements that let it map the game's code
        self.assertRegex((ROOT / 'games/totk/Makefile').read_text(), rf'(?m)^build/{re.escape(name)}: ')
        self.assertEqual(build_app.SHADER_LISTS['tk2'], '../totk2/assets/shader_list.tsv')

    def test_every_prebuilt_game_s_runtimes_are_the_release_s(self):
        """The same for every game of classify.PREBUILT_GAMES: one without its runtimes in tools/prebuilt.py would be
        told no tools are needed and stop at the compile (build_app.make_runtime, prebuilt.compiler_needed)."""
        runtimes = {'totk': ('v0', 'v121', 'v143'), 'botw': ('botw160', 'botw190'), 'oot': ('oot-native',),
                    'fefw': ('fefw-native',),
                    **{g['version']: (prebuilt.runtime_name(g['version']),) for g in build_app.NS2.values()}}
        runtimes['totk'] = tuple(map(prebuilt.runtime_name, runtimes['totk']))
        runtimes['botw'] = tuple(map(prebuilt.runtime_name, runtimes['botw']))
        self.assertEqual(set(runtimes) - {'oot', 'fefw'}, set(build_app.APPS))   # every game build_app.py builds
        self.assertEqual(sorted(prebuilt.runtime_name(v) for v in build_app.VERSIONS),
                         sorted(r for g, rs in runtimes.items() if g not in ('oot', 'fefw') for r in rs))
        for game in sorted(classify.PREBUILT_GAMES):
            for runtime in runtimes[game]:
                self.assertIn(runtime, prebuilt.RUNTIME_NAMES, game)


class Nup(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name).resolve()
        env = mock.patch.dict(os.environ, {'MNG_LANG': 'en'})
        env.start()
        self.addCleanup(env.stop)

    def test_its_nup_plans_a_build_with_no_keys_and_no_developer_tools(self):
        path = make_nup(self.dir / 'any name.nup', (TOTK2 + 1, fmt.KIND_BASE, nup_title.TOTK2_VERSION))
        items = classify.classify([path])
        self.assertEqual((items[0].role, items[0].game), ('nup', 'tk2'))
        with mock.patch.object(classify, 'no_developer_tools', return_value=True), \
             mock.patch.object(mac_memory, 'buffer_limit', return_value=mac_memory.LARGEST_POOL['tk2']):
            plan = classify.plan(items)   # on a Mac that can hold the game: GitHub's test Macs have 7 GB, and are told so
        self.assertEqual((plan.game, plan.base, plan.app_name), ('tk2', str(path), 'Tears of the Kingdom NS2'))
        self.assertFalse(plan.needs_keys)
        self.assertEqual((plan.blocks, plan.tool_needs), ([], []))
        with mock.patch.object(build_app, 'main_ns2') as ns2:
            build_app.main([str(path)])
        self.assertEqual(ns2.call_args.args[1], path)

    def test_another_version_says_which_one_the_build_needs(self):
        path = make_nup(self.dir / 'later.nup', (TOTK2 + 0x800, fmt.KIND_UPDATE, 65536))
        item = classify.classify([path])[0]
        self.assertEqual(item.role, 'ignored')
        self.assertIn('this Tears of the Kingdom, Nintendo Switch 2 Edition .nup is version v65536; the build needs v0',
                      item.note)
        self.assertNotIn('dump folder', item.note)
        with mock.patch.dict(os.environ, {'MNG_LANG': 'zh'}):
            note = classify.classify([path])[0].note
        self.assertIn('这个塞尔达传说 王国之泪 Nintendo Switch 2 Edition .nup 的版本是 v65536，打包需要 v0', note)

    def test_a_nup_of_the_switch_1_game_says_xci_or_nsp_and_names_the_edition(self):
        """A .nup of the Switch 1 game (Tears of the Kingdom 1.4.3 as one base package, which a player may take for the
        Switch 2 Edition) is built from its XCI or NSP. Until 2026-12-11 its note said to drop a dump folder (base/,
        updates/), which no Switch 1 game is built from."""
        path = make_nup(self.dir / 'totk_ns2.nup', (TOTK, fmt.KIND_BASE, 720896))
        item = classify.classify([path])[0]
        self.assertEqual((item.role, item.title), ('ignored', f'{TOTK:016X}'))
        self.assertEqual(item.note, 'this .nup holds Tears of the Kingdom v720896 for Switch 1, which is built from its XCI '
                                    'or NSP, not from a .nup; Tears of the Kingdom, Nintendo Switch 2 Edition is built from '
                                    'its own .nup')
        with mock.patch.dict(os.environ, {'MNG_LANG': 'zh'}):
            note = classify.classify([path])[0].note
        self.assertEqual(note, '这个 .nup 里是 Switch 1 版 Tears of the Kingdom v720896，它要用 XCI 或 NSP 打包，不能用 .nup；'
                               '塞尔达传说 王国之泪 Nintendo Switch 2 Edition 要用它自己的 .nup 打包')

    def test_build_command(self):
        nup = str(self.dir / 'tk2.nup')
        req = {'plan': {'game': 'tk2', 'base': nup, 'keys': None, 'blocks': []},
               'output_dir': str(self.dir / 'Apps'), 'work_root': str(self.dir / 'work'), 'platform': 'macos'}
        script, argv, work, out, kind, game = build_job.command(req)
        self.assertEqual((script, kind, game), (repo.BUILD_APP, 'full', 'tk2'))
        self.assertEqual(work, self.dir / 'work/tk2')
        self.assertEqual(out, self.dir / 'Apps/Tears of the Kingdom NS2.app')
        self.assertEqual(argv, [nup, '--work', str(work), '-o', str(out)])


class Installed(unittest.TestCase):
    def test_its_app_is_told_by_its_program_and_version(self):
        """update_runtime.plan, which the Launcher's list of installed games reads ('game'), names it tk2."""
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Tears of the Kingdom NS2.app'
            (app / 'Contents/MacOS').mkdir(parents=True)
            (app / 'Contents/Resources/totk/rewritten/tk2').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': 'TOTK2',
                                                                      'CFBundleIdentifier': 'org.macnativegames.totk2'}))
            self.assertEqual(update_runtime.app_identity(app), ('tk2', 'tk2'))
            self.assertEqual(update_runtime.VERSIONS['tk2']['display_version'], '1.4.3')


if __name__ == '__main__':
    unittest.main()


class Pages(unittest.TestCase):
    """Its card's pages besides building (2026-12-12, user: "ns2的 王国 要和ns1一样都有"): the Switch 1 game's Settings,
    Controls, Storage and Saves over its own folder TOTK2/, never the Switch 1 app's TOTK/."""
    PAGES = ('settings', 'mods', 'controls', 'storage', 'saves')

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(__import__('shutil').rmtree, self.tmp)
        self.home = self.tmp / 'home'
        self.app = self.tmp / 'Tears of the Kingdom NS2.app'
        (self.app / 'Contents/Resources/totk/extracted/tk2').mkdir(parents=True)
        (self.app / 'Contents/Resources/totk/extracted/firmware').mkdir()
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.totk2'}))
        self.data = self.home / 'Library/Application Support/MacNativeGames/TOTK2'

    def test_its_own_folder_and_the_pages_it_has(self):
        self.assertEqual(games.PAGES['tk2'], self.PAGES)
        self.assertEqual(build_app.APPS['tk2'][1:], (games.PAGE_GAMES['tk2'].bundle_id, games.PAGE_GAMES['tk2'].data_folder))
        ctx = tabs.context(self.app, self.home)
        self.assertEqual(ctx.spec.id, 'tk2')
        self.assertEqual(ctx.data_dir, self.data)
        self.assertEqual(game_state.app_version(self.app), 'tk2')
        self.assertEqual(game_state.slot_dir(self.data), self.data / 'game-slot')   # its own launcher's slot
        self.assertEqual(saves.PROFILE_ENV['tk2'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['tk2'], ('TOTK_SHADER_CACHE',))
        self.assertEqual(storage.shader_dir(ctx.spec, self.home, environ={}), self.data / 'shader-cache')
        for tab in tabs.TABS:
            answer = tabs.call(tab, 'state', self.app, home=self.home)
            self.assertEqual(answer['ok'], tab in self.PAGES, (tab, answer))

    def test_settings_are_1_4_3_s_with_its_own_picture_words(self):
        self.assertIs(start_options.OPTIONS['tk2'], start_options.OPTIONS['v143'])
        view = tabs.call('settings', 'state', self.app, home=self.home)['result']
        self.assertEqual(view['reason'], '')
        self.assertEqual([o['id'] for o in view['options']], [o.id for o in start_options.V143])
        picture = next(o for o in view['options'] if o['id'] == 'picture')
        words = tab_settings.PICTURE_BY_GAME['tk2']
        labels = {c['id']: c['label'] for c in picture['choices']}
        self.assertTrue(labels['auto'].endswith(words['0']), labels)   # not "1080p": the size the game sets itself
        self.assertEqual(labels['metalfx'], 'MetalFX')
        self.assertEqual(picture['description'], tab_settings.OPTIONS_BY_GAME['tk2']['picture'][1])
        tabs.call('settings', 'choose', self.app, {'option': 'picture', 'choice': 'native-2k'}, home=self.home)
        self.assertEqual((self.data / 'graphics-output.txt').read_text(), '2\n')   # the panel's 2560x1440
        self.assertFalse((self.data.parent / 'TOTK').exists())
        view = tabs.call('settings', 'state', self.app, home=self.home)['result']
        self.assertEqual(next(o for o in view['options'] if o['id'] == 'picture')['chosen'], 'native-2k')

    def test_its_controls_are_the_switch_1_game_s(self):
        self.assertEqual(gui_controls_table.NAMES['tk2'], gui_controls_table.NAMES['totk'])
        self.assertEqual(keyboard_layout.titles('tk2'), keyboard_layout.titles('totk'))
        self.assertNotIn('tk2', tab_controls.KEYMAP)   # its runtime's keyboard_map.h is games/totk's
        state = tabs.call('controls', 'state', self.app, home=self.home)
        self.assertTrue(state['ok'], state)
