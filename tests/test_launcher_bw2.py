"""Breath of the Wild, Nintendo Switch 2 Edition (bw2) in MNG Launcher (2026-12-16, user: "支持 ns2的旷野"): a case before
the Switch 1 one, as Tears of the Kingdom's (tests/test_launcher_tk2.py, whose general checks cover every prebuilt game),
built from its .nup with the release's prebuilt runtime, and found again once installed. The .nup here is made up."""
import os
from pathlib import Path
import plistlib
import re
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tests'))

import build_app  # noqa: E402
import update_runtime  # noqa: E402
from nup_packages import BOTW2, fmt, make_nup  # noqa: E402
from tools import launcher_source, nup_title, prebuilt  # noqa: E402
from tools.builder import games, gui_controls_table  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tabs  # noqa: E402

SWIFT = ROOT / 'launcher/Sources/MNGBuilder'
NAME = 'Breath of the Wild NS2'


class Case(unittest.TestCase):
    def test_before_the_switch_1_case_on_the_mac_only(self):
        source = (SWIFT / 'GameStrings.swift').read_text()

        def listed(name):
            return re.findall(r'"(\w+)"', re.search(rf'static let {name}[^=]*= \[([^\]]*)\]', source).group(1))
        cases = listed('all')
        self.assertEqual(cases[cases.index('bw2') + 1], 'botw')
        self.assertIn('bw2', listed('switch2'))
        self.assertNotIn('bw2', listed('onIPhone'))
        self.assertIn('"塞尔达传说 旷野之息 Nintendo Switch 2 Edition"', source)
        hints = (SWIFT / 'Strings.swift').read_text()
        self.assertIn('case "bw2": return s("Drop the .nup package', hints[hints.index('static func filesFor'):])


class Engine(unittest.TestCase):
    def test_the_app_is_build_app_s(self):
        self.assertEqual(build_app.APPS['bw2'], (NAME, 'org.macnativegames.botw2', 'BotW2'))
        self.assertEqual(repo.GAMES['bw2'], NAME)
        self.assertIn('org.macnativegames.botw2', installed.bundle_ids())
        self.assertEqual(repo.game_of_title(nup_title.BOTW2_TITLE), 'bw2')
        self.assertEqual(repo.GAME_FOLDERS['bw2'], ('totk', 'botw2'))
        self.assertIn('botw2', launcher_source.kept_games())

    def test_the_release_compiles_its_runtime(self):
        self.assertIn('bw2', classify.PREBUILT_GAMES)
        self.assertIn(prebuilt.runtime_name('bw2'), prebuilt.RUNTIME_NAMES)
        self.assertRegex((ROOT / 'games/totk/Makefile').read_text(), rf"(?m)^build/{prebuilt.runtime_name('bw2')}: ")

    def test_its_pages_are_over_its_own_folder(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        app = tmp / f'{NAME}.app'
        (app / 'Contents/Resources/totk/extracted/bw2').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.botw2'}))
        ctx = tabs.context(app, tmp / 'home')
        self.assertEqual((ctx.spec.id, ctx.data_dir), ('bw2', tmp / 'home/Library/Application Support/MacNativeGames/BotW2'))
        for tab in tabs.TABS:
            answer = tabs.call(tab, 'state', app, home=tmp / 'home')
            self.assertEqual(answer['ok'], tab in games.PAGES['bw2'], (tab, answer))
        self.assertEqual(gui_controls_table.NAMES['bw2'], gui_controls_table.NAMES['botw'])


class Nup(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.dir)
        env = mock.patch.dict(os.environ, {'MNG_LANG': 'en'})
        env.start()
        self.addCleanup(env.stop)

    def test_its_nup_plans_and_builds(self):
        path = make_nup(self.dir / 'any name.nup', (BOTW2 + 1, fmt.KIND_BASE, nup_title.BOTW2_VERSION))
        items = classify.classify([path])
        self.assertEqual((items[0].role, items[0].game), ('nup', 'bw2'))
        with mock.patch.object(classify, 'no_developer_tools', return_value=True):
            plan = classify.plan(items)
        self.assertEqual((plan.game, plan.base, plan.app_name, plan.needs_keys), ('bw2', str(path), NAME, False))
        self.assertEqual((plan.blocks, plan.tool_needs), ([], []))
        req = {'plan': {'game': 'bw2', 'base': str(path), 'keys': None, 'blocks': []},
               'output_dir': str(self.dir / 'Apps'), 'work_root': str(self.dir / 'work'), 'platform': 'macos'}
        script, argv, work, out, kind, game = build_job.command(req)
        self.assertEqual((script, kind, game, out), (repo.BUILD_APP, 'full', 'bw2', self.dir / f'Apps/{NAME}.app'))
        self.assertEqual(argv, [str(path), '--work', str(work), '-o', str(out)])

    def test_another_version_says_which_one_the_build_needs(self):
        item = classify.classify([make_nup(self.dir / 'old.nup', (BOTW2 + 1, fmt.KIND_BASE, 0))])[0]
        self.assertEqual(item.role, 'ignored')
        self.assertIn('this Breath of the Wild, Nintendo Switch 2 Edition .nup is version v0; the build needs v1114112', item.note)


class Installed(unittest.TestCase):
    def test_its_app_is_told_by_its_program_and_version(self):
        app = Path(tempfile.mkdtemp()) / f'{NAME}.app'
        self.addCleanup(shutil.rmtree, app.parent)
        (app / 'Contents/MacOS').mkdir(parents=True)
        (app / 'Contents/Resources/totk/rewritten/bw2').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': 'BotW2',
                                                                  'CFBundleIdentifier': 'org.macnativegames.botw2'}))
        self.assertEqual(update_runtime.app_identity(app), ('bw2', 'bw2'))
        self.assertEqual(update_runtime.VERSIONS['bw2']['display_version'], '1.9.0')


if __name__ == '__main__':
    unittest.main()
