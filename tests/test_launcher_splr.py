"""Splatoon Raiders (splr, PR #2598) in MNG Launcher (2026-12-21, user: "做！"): a case built from its .nup or its Switch 2
dump folder with the release's prebuilt runtime, and found again once installed. Until then the engine knew its files but
only pointed to build_app.py. The .nup here is made up: nobody here has the game, so no real build was run."""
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
from nup_packages import fmt, make_nup  # noqa: E402
from tools import launcher_source, nup_title, prebuilt  # noqa: E402
from tools.builder import games, gui_controls_table  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tabs  # noqa: E402

SWIFT = ROOT / 'launcher/Sources/MNGBuilder'
NAME = 'Splatoon Raiders'
TITLE = int(nup_title.SPLR_TITLE, 16)


class Case(unittest.TestCase):
    def test_a_switch_2_case_on_the_mac_only(self):
        source = (SWIFT / 'GameStrings.swift').read_text()

        def listed(name):
            return re.findall(r'"(\w+)"', re.search(rf'static let {name}[^=]*= \[([^\]]*)\]', source).group(1))
        cases = listed('all')
        self.assertIn('splr', cases)
        self.assertIn('splr', listed('switch2'))
        self.assertNotIn('splr', listed('onIPhone'))
        self.assertIn('"喷射战士 涂击队"', source)
        hints = (SWIFT / 'Strings.swift').read_text()
        self.assertIn('case "splr": return s("Drop the .nup package', hints[hints.index('static func filesFor'):])


class Engine(unittest.TestCase):
    def test_the_app_is_build_app_s(self):
        self.assertEqual(build_app.APPS['splr'], (NAME, 'org.macnativegames.splatoonraiders', 'SplatoonRaiders'))
        self.assertEqual(repo.GAMES['splr'], NAME)
        self.assertIn('org.macnativegames.splatoonraiders', installed.bundle_ids())
        self.assertEqual(repo.game_of_title(nup_title.SPLR_TITLE), 'splr')
        self.assertEqual(repo.GAME_FOLDERS['splr'], ('totk', 'splr'))
        self.assertIn('splr', launcher_source.kept_games())

    def test_the_release_compiles_its_runtime(self):
        self.assertIn('splr', classify.PREBUILT_GAMES)
        self.assertIn(prebuilt.runtime_name('splr'), prebuilt.RUNTIME_NAMES)
        self.assertRegex((ROOT / 'games/totk/Makefile').read_text(), rf"(?m)^build/{prebuilt.runtime_name('splr')}: ")

    def test_its_pages_are_over_its_own_folder(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        app = tmp / f'{NAME}.app'
        (app / 'Contents/Resources/totk/extracted/splr').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.splatoonraiders'}))
        ctx = tabs.context(app, tmp / 'home')
        self.assertEqual((ctx.spec.id, ctx.data_dir), ('splr', tmp / 'home/Library/Application Support/MacNativeGames/SplatoonRaiders'))
        for tab in tabs.TABS:
            answer = tabs.call(tab, 'state', app, home=tmp / 'home')
            self.assertEqual(answer['ok'], tab in games.PAGES['splr'], (tab, answer))
        self.assertEqual(set(gui_controls_table.NAMES['splr']), set(gui_controls_table.ORDER))


class Nup(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.dir)
        env = mock.patch.dict(os.environ, {'MNG_LANG': 'en'})
        env.start()
        self.addCleanup(env.stop)

    def test_its_nup_plans_and_builds(self):
        path = make_nup(self.dir / 'any name.nup', (TITLE + 0x800, fmt.KIND_UPDATE, nup_title.SPLR_VERSION))
        items = classify.classify([path])
        self.assertEqual((items[0].role, items[0].game), ('nup', 'splr'))
        with mock.patch.object(classify, 'no_developer_tools', return_value=True):
            plan = classify.plan(items)
        self.assertEqual((plan.game, plan.base, plan.app_name, plan.needs_keys), ('splr', str(path), NAME, False))
        self.assertEqual((plan.blocks, plan.tool_needs), ([], []))
        req = {'plan': {'game': 'splr', 'base': str(path), 'keys': None, 'blocks': []},
               'output_dir': str(self.dir / 'Apps'), 'work_root': str(self.dir / 'work'), 'platform': 'macos'}
        script, argv, work, out, kind, game = build_job.command(req)
        self.assertEqual((script, kind, game, out), (repo.BUILD_APP, 'full', 'splr', self.dir / f'Apps/{NAME}.app'))
        self.assertEqual(argv, [str(path), '--work', str(work), '-o', str(out)])

    def test_another_version_says_which_one_the_build_needs(self):
        item = classify.classify([make_nup(self.dir / 'old.nup', (TITLE + 0x800, fmt.KIND_UPDATE, 1))])[0]
        self.assertEqual(item.role, 'ignored')
        self.assertIn('this Splatoon Raiders .nup is version v1; the build needs v65536', item.note)


class Installed(unittest.TestCase):
    def test_its_app_is_told_by_its_program_and_version(self):
        app = Path(tempfile.mkdtemp()) / f'{NAME}.app'
        self.addCleanup(shutil.rmtree, app.parent)
        (app / 'Contents/MacOS').mkdir(parents=True)
        (app / 'Contents/Resources/totk/rewritten/splr').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': 'SplatoonRaiders',
                                                                  'CFBundleIdentifier': 'org.macnativegames.splatoonraiders'}))
        self.assertEqual(update_runtime.app_identity(app), ('splr', 'splr'))
        self.assertEqual(update_runtime.VERSIONS['splr']['display_version'], 'v65536')


if __name__ == '__main__':
    unittest.main()
