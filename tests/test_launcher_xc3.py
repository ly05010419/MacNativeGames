"""Xenoblade Chronicles 3 in MNG Launcher (user 2026-12-01: "加入 建议第一批"): its NSPs are recognised (base, the 2.2.1
update, the Expansion Pass add-ons), a card image, another update or add-ons without 2.2.1 are refused before the build
with the reason (games/xc3/build.py refuses the same), the build runs games/xc3/build.py with the launcher's arguments, the
app (signed with its bundle ID as the designated requirement, recording its work folder) is found by
org.macnativegames.xc3, update_runtime.py answers a full build for it, a build installs only what the offline store
carries (Unicorn, for equiv.py only, is in requirements-dev.txt), and its Controls page starts from its runtime's own
GAME_XC3 key table."""
import json
import plistlib
from pathlib import Path
import re
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import games, keyboard_layout as kb, saves, storage  # noqa: E402
from tools.builder.gui_controls_table import NAMES, ORDER  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tab_controls  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

GAME = json.loads((ROOT / 'games/xc3/game.json').read_text())
BASE, UPDATE, VERSION = '010074F013262000', '010074F013262800', 720896
HEADER = ROOT / 'games/xc3/runtime/keyboard_map.h'
ACTION = {'KEYMAP_A': 'a', 'KEYMAP_B': 'b', 'KEYMAP_X': 'x', 'KEYMAP_Y': 'y', 'KEYMAP_LSTICK': 'lstick',
          'KEYMAP_RSTICK': 'rstick', 'KEYMAP_L': 'l', 'KEYMAP_R': 'r', 'KEYMAP_ZL': 'zl', 'KEYMAP_ZR': 'zr',
          'KEYMAP_PLUS': 'plus', 'KEYMAP_MINUS': 'minus', 'KEYMAP_DLEFT': 'left', 'KEYMAP_DUP': 'up',
          'KEYMAP_DRIGHT': 'right', 'KEYMAP_DDOWN': 'down', 'KEYMAP_MOVE_UP': 'move_up', 'KEYMAP_MOVE_DOWN': 'move_down',
          'KEYMAP_MOVE_LEFT': 'move_left', 'KEYMAP_MOVE_RIGHT': 'move_right', 'KEYMAP_CAMERA_UP': 'camera_up',
          'KEYMAP_CAMERA_DOWN': 'camera_down', 'KEYMAP_CAMERA_LEFT': 'camera_left', 'KEYMAP_CAMERA_RIGHT': 'camera_right',
          'KEYMAP_SCREENSHOT': 'screenshot'}


def header_default():
    """keymap_default in games/xc3/runtime/keyboard_map.h as Xenoblade 3 compiles it (its GAME_XC3 branch), in
    keyboard.txt's names (an action it sets no key for has none)."""
    text = game_text(HEADER)
    names = {int(code): name for code, name in re.findall(r'\{(\d+), "([a-z0-9_]+)", "', text)}
    body = text[text.index('static inline void keymap_default'):]
    body = body[:body.index('\n}\n')]
    table = dict.fromkeys(ACTION.values(), ())
    for action, first, second in re.findall(r'KEYMAP_SET\((KEYMAP_\w+), (\w+), (\w+)\);', body):
        table[ACTION[action]] = tuple(names[int(v)] for v in (first, second) if v != 'KEYMAP_NONE')
    return table


class Wiring(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def item(self, name, role, title, version):
        (self.tmp / name).write_bytes(b'PFS0')
        return classify.Item(str(self.tmp / name), role, game='xc3', title=title, version=version)

    def plan(self, *items):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=False):
            return classify._plan([*items, classify.Item('/fonts', 'fonts')])

    def test_titles_versions_and_refusals(self):
        self.assertEqual(GAME['title_id'], BASE)
        for title in (BASE, UPDATE, '010074F013263001'):   # base, 2.2.1, an Expansion Pass volume
            self.assertEqual(repo.game_of_title(title), 'xc3')
        self.assertEqual(classify._supported('xc3'), {0, VERSION})
        base, update = self.item('base.nsp', 'base', BASE, 0), self.item('u.nsp', 'update', UPDATE, VERSION)
        dlc = self.item('dlc.nsp', 'dlc', '010074F013263001', 0)
        good = self.plan(base, update, dlc)
        self.assertFalse([b for b in good.blocks if 'Xenoblade' in b], good.blocks)
        self.assertEqual((good.update, good.dlc), (update.path, [dlc.path]))
        self.assertTrue(any('add-ons need the 2.2.1 update' in b for b in self.plan(base, dlc).blocks))
        other = self.item('other.nsp', 'update', UPDATE, 655360)
        self.assertTrue(any('another version' in b for b in self.plan(base, other).blocks))
        card = self.item('base.xci', 'base', BASE, 0)
        self.assertTrue(any('built from NSP files' in b for b in self.plan(card).blocks))
        with mock.patch.object(classify, 'no_metal_compiler', return_value=True):
            self.assertIn('metal', classify._plan([base, classify.Item('/fonts', 'fonts')]).tool_needs)

    def test_the_build_command(self):
        p = {'game': 'xc3', 'base': '/g.nsp', 'update': '/u.nsp', 'dlc': ['/d1.nsp', '/d2.nsp'], 'keys': '/prod.keys',
             'firmware': '/fw', 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': str(self.tmp), 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / 'games/xc3/build.py')
        self.assertEqual((kind, game, out.name), ('full', 'xc3', f'{GAME["name"]}.app'))
        self.assertEqual(argv, ['/g.nsp', '-k', '/prod.keys', '--update', '/u.nsp', '--dlc', '/d1.nsp', '--dlc', '/d2.nsp',
                                '--firmware', '/fw', '--work', str(self.tmp / 'xc3'), '-o', str(out)])
        self.assertFalse(build_job.same_version(p, {'game': 'xc3', 'version': 'v720896'}))

    def test_the_build_takes_the_launcher_s_arguments(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location('xc3_build_test', ROOT / 'games/xc3/build.py')
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        args = build.parse_args(['/g.nsp', '-k', '/k', '--update', '/u.nsp', '--dlc', '/d.nsp', '--shared-fonts', '/f',
                                 '--work', '/w', '-o', '/A.app'])
        self.assertEqual((str(args.game), str(args.update), [str(d) for d in args.dlc], str(args.shared_fonts)),
                         ('/g.nsp', '/u.nsp', ['/d.nsp'], '/f'))
        self.assertEqual(build.APP_NAME, repo.GAMES['xc3'])

    def test_app_identity_signature_and_record(self):
        self.assertEqual(GAME['bundle_id'], games.XC3.bundle_id)
        self.assertIn(GAME['bundle_id'], installed.bundle_ids())
        source = (ROOT / 'games/xc3/build.py').read_text()
        # signed as every port's app is (bundle.sign: the bundle ID as the designated requirement, build_app.sign_app),
        # once, after the GameData bundle is in (tests/test_port_game_data.py MakeApp)
        self.assertIn("bundle.sign(partial, GAME['bundle_id'], deep=False)", source)
        self.assertIn('shared_build.record_update_source(info, work)', source)
        self.assertIn('METAL_ENV.update(metal_compiler())', source[source.index('def prerequisites'):source.index('def metal_compiler')])
        self.assertIn("logs / 'shader-libs.log', env={**os.environ, **METAL_ENV})", source)
        self.assertIn('-r=\'designated => identifier "org.macnativegames.xc3"\'', (ROOT / 'games/xc3/Makefile').read_text())

    def test_a_build_installs_only_carried_packages(self):
        from tools.deps import offline_pack
        build = [l.split('#')[0].strip() for l in (ROOT / 'games/xc3/requirements.txt').read_text().splitlines()]
        self.assertNotIn('unicorn==2.1.4', build)
        self.assertIn('unicorn==2.1.4', (ROOT / 'games/xc3/requirements-dev.txt').read_text())
        self.assertIn('games/xc3', offline_pack.REQUIREMENTS)
        self.assertIn("HERE / 'requirements.txt'", (ROOT / 'games/xc3/build.py').read_text())

    def test_pages_and_the_key_table(self):
        self.assertEqual(games.PAGES['xc3'], ('controls', 'storage', 'saves'))
        self.assertEqual(games.XC3.data_folder, 'XC3')
        launcher = (ROOT / 'games/xc3/app/launcher.m').read_text()
        for name in ('MacNativeGames/XC3', 'TOTK_PROFILE_DIR', 'TOTK_SHADER_CACHE', 'TOTK_CONTROLS'):
            self.assertIn(name, launcher)
        self.assertEqual(saves.PROFILE_ENV['xc3'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['xc3'], ('TOTK_SHADER_CACHE',))
        self.assertEqual(NAMES['xc3'], dict.fromkeys(ORDER))
        self.assertEqual(tab_controls.KEYMAP['xc3'], 'games/xc3/runtime/keyboard_map.h')
        self.assertEqual(kb.defaults_for('xc3'), header_default())
        self.assertIn('#define GAME_XC3 1', (ROOT / 'games/xc3/runtime/game_version.h').read_text())


class Update(unittest.TestCase):
    def test_update_runtime_answers_a_full_build(self):
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Xenoblade Chronicles 3.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleIdentifier': 'org.macnativegames.xc3', 'CFBundleShortVersionString': '2.2.1',
                'MNGWorkFolder': str(Path(tmp) / 'work')}))
            answer = update_runtime.plan(app)
            self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', 'xc3', 'v720896'))
            with self.assertRaises(update_runtime.BuildError):
                update_runtime.main([str(app)])


if __name__ == '__main__':
    unittest.main()
