"""E6 S6.3: the prompt icons that follow the player's layout. icons_plan (which button each glyph names, B4),
icons_env (the pinned pip, the venv made aside and checked, B2-B3; processes faked, no network), icons_mod (the seeded
size table, B1; building with a faked generator; installing in place with the reserved id, kept last, B5), and Breath
of the Wild's code points shown in each other's place (icons_plan.botw_glyphs, make_botw_button_icons.py)."""
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

from test_builder_mod_library import REPO, Base as LibraryBase
from tools.builder import cancellable, controls_file as cf, icons_env, icons_mod, icons_plan, mod_add, mod_library


def inputs(raw=b'', by_label=False):
    return cf.layout(cf.parse(raw), by_label)[0]


def drawn(entries):
    return {cp: rest for cp, *rest in entries}


class Plan(unittest.TestCase):
    def test_by_position_the_switch_letters_name_other_xbox_buttons(self):
        p = drawn(icons_plan.plan(inputs()))
        self.assertEqual([p[cp] for cp in (0xE040, 0xE041, 0xE042, 0xE043)],
                         [['face', 'B'], ['face', 'A'], ['face', 'Y'], ['face', 'X']])
        self.assertEqual((p[0xE044], p[0xE047], p[0xE04B], p[0xE04C], p[0xE056]),
                         (['bumper', 'LB'], ['trigger', 'RT'], ['menu'], ['view'], ['face', 'L3']))
        self.assertEqual((p[0xE060], p[0xE064], p[0xE049]),
                         (['dpad', ['up']], ['dpad', ['up', 'down']], ['dpad', ['up', 'down', 'left', 'right']]))

    def test_xbox_letters_jump_on_lb_none_and_shared(self):
        p = drawn(icons_plan.plan(cf.xbox_letters(inputs())))
        self.assertEqual([p[cp][1] for cp in (0xE040, 0xE041, 0xE042, 0xE043)], ['A', 'B', 'X', 'Y'])
        self.assertEqual(drawn(icons_plan.plan(cf.swap(inputs(), 'x', 'l1')))[0xE042], ['bumper', 'LB'])
        self.assertEqual(drawn(icons_plan.plan(inputs(b'north = none\n')))[0xE042], ['none'])
        two = inputs(b'l1 = x\n')                                       # Jump on Y and on LB
        self.assertEqual((drawn(icons_plan.plan(two))[0xE042], icons_plan.shared(two)), (['face', 'Y'], ['x']))

    def test_the_d_pad_glyphs_light_real_arms_or_show_labels(self):
        turned = cf.swap(cf.swap(inputs(), 'up', 'left'), 'down', 'right')   # up on the left arm, down on the right
        self.assertEqual(drawn(icons_plan.plan(turned))[0xE064], ['dpad', ['left', 'right']])
        moved = cf.swap(inputs(), 'up', 'l1')
        p = drawn(icons_plan.plan(moved))
        self.assertEqual((p[0xE064], p[0xE049][0]), (['labels', ['LB', '↓']], 'labels'))
        self.assertNotIn(0xE050, p)                                     # stick movements stay


class BotwPlan(unittest.TestCase):
    """Breath of the Wild: each input's code point shows the icon of the button that drives it, from the font's own."""

    def test_by_position_the_face_letters_swap_and_the_rest_stays(self):
        self.assertEqual(icons_plan.botw_glyphs(inputs()), {0xE040: 0xE041, 0xE041: 0xE040, 0xE042: 0xE043,
                                                             0xE043: 0xE042})
        self.assertEqual(icons_plan.botw_glyphs(cf.xbox_letters(inputs())), {})
        self.assertEqual(icons_plan.botw_glyphs(inputs(b'south = a\neast = b\n')), {0xE042: 0xE043, 0xE043: 0xE042})

    def test_shoulders_menu_none_and_stick_presses_use_the_nearest_icon(self):
        letters = cf.xbox_letters(inputs())
        self.assertEqual(icons_plan.botw_glyphs(cf.swap(letters, 'x', 'l1')), {0xE042: 0xE044, 0xE044: 0xE042})
        self.assertEqual(icons_plan.botw_glyphs(cf.swap(letters, 'zr', 'menu'))[0xE047], 0xE04B)
        self.assertEqual(icons_plan.botw_glyphs(cf.swap(letters, 'lstick', 'r3')), {0xE053: 0xE054, 0xE054: 0xE053})
        self.assertEqual(icons_plan.botw_glyphs(inputs(b'north = none\n'))[0xE042], 0xE070)   # no button: a cross

    def test_the_d_pad_icons_follow_real_arms_or_stay(self):
        letters = cf.xbox_letters(inputs())
        turned = cf.swap(cf.swap(letters, 'up', 'left'), 'down', 'right')
        self.assertEqual(icons_plan.botw_glyphs(turned), {0xE05C: 0xE05E, 0xE05E: 0xE05C, 0xE05D: 0xE05F,
                                                          0xE05F: 0xE05D, 0xE060: 0xE061, 0xE061: 0xE060})
        moved = icons_plan.botw_glyphs(cf.swap(letters, 'up', 'l1'))
        self.assertEqual((moved[0xE05C], moved[0xE044]), (0xE044, 0xE05C))
        self.assertFalse({0xE060, 0xE049} & set(moved))                 # no icon for LB and down side by side
        crossed = icons_plan.botw_glyphs(cf.swap(letters, 'up', 'right'))   # up+down on the right and down arms
        self.assertEqual((crossed[0xE060], crossed[0xE061]), (0xE049, 0xE049))   # no such icon: all four arms

    def test_the_action_guide_lights_the_place_of_the_driving_button(self):
        self.assertEqual(icons_plan.botw_diamond(inputs()), {'a': 'right', 'b': 'bottom', 'x': 'top', 'y': 'left'})
        self.assertEqual(icons_plan.botw_diamond(inputs(b'south = a\neast = b\n')),
                         {'a': 'bottom', 'b': 'right', 'x': 'top', 'y': 'left'})
        self.assertEqual(icons_plan.botw_diamond(cf.swap(inputs(), 'x', 'l1')),
                         {'a': 'right', 'b': 'bottom', 'y': 'left'})       # X on LB: its part keeps the Switch drawing

    def test_1_6_0_uses_its_own_code_points_past_the_letters(self):
        letters = cf.xbox_letters(inputs())
        glyphs = lambda layout: icons_plan.botw_glyphs(layout, 'botw160')  # noqa: E731
        self.assertEqual(glyphs(inputs()), icons_plan.botw_glyphs(inputs()))   # the letters are the same in both
        self.assertEqual(glyphs(cf.swap(letters, 'lstick', 'r3')), {0xE056: 0xE057, 0xE057: 0xE056})
        self.assertEqual(glyphs(inputs(b'north = none\n'))[0xE042], 0xE08F)    # its cross
        turned = cf.swap(cf.swap(letters, 'up', 'left'), 'down', 'right')
        self.assertEqual(glyphs(turned), {0xE060: 0xE062, 0xE062: 0xE060, 0xE061: 0xE063, 0xE063: 0xE061,
                                          0xE064: 0xE065, 0xE065: 0xE064})
        crossed = glyphs(cf.swap(letters, 'up', 'right'))
        self.assertEqual((crossed[0xE064], crossed[0xE065]), (0xE049, 0xE049))
        used = {cp for layout in (turned, crossed, inputs(b'north = none\n'), cf.swap(letters, 'lstick', 'r3'))
                for pair in glyphs(layout).items() for cp in pair}
        self.assertFalse(used & {0xE05C, 0xE070, 0xE068})               # code points 1.6.0's font has no icon for
        for layout in (inputs(), turned, crossed, inputs(b'north = none\n'), cf.swap(letters, 'lstick', 'r3')):
            self.assertEqual(icons_plan.botw_glyphs(layout, 'bw2'), glyphs(layout))


class Env(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        self.builder, self.calls = Path(tmp) / 'Builder', []

    def fake(self, fail=None, version=icons_env.VERSION):
        def run(argv, cancel, timeout_s, env=None):
            argv = [str(a) for a in argv]
            self.calls.append((argv, env))
            if argv[-2:] == ['venv', argv[-1]] or '-m' in argv and argv[argv.index('-m') + 1] == 'venv':
                (Path(argv[-1]) / 'bin').mkdir(parents=True)
                (Path(argv[-1]) / 'bin/python').write_text('')
                return (1 if fail == 'venv' else 0), b'', 'no venv'
            if 'pip' in argv:
                return (1 if fail == 'pip' else 0), b'', 'hash mismatch'
            return 0, version.encode() + b'\n', ''
        return patch.object(icons_env.cancellable, 'run', side_effect=run)

    def test_the_exact_pip_line_and_environment(self):                   # B2
        with patch.dict('os.environ', PIP_INDEX_URL='https://elsewhere', PIP_EXTRA_INDEX_URL='x'), self.fake():
            icons_env.install(self.builder)
        argv, env = next(c for c in self.calls if 'pip' in c[0])
        self.assertEqual(argv[1:], ['-I', '-B', '-m', 'pip', 'install', '--isolated', '--disable-pip-version-check',
                                    '--no-input', '--index-url', 'https://pypi.org/simple', '--no-deps',
                                    '--only-binary=:all:', '--require-hashes', '-r', argv[-1]])
        self.assertTrue(argv[0].endswith('icons-venv.partial/bin/python'))     # never bin/pip
        self.assertFalse(any(k.startswith('PIP_') for k in env))
        self.assertEqual(icons_env.requirements().count('--hash=sha256:'), 3)
        self.assertTrue(icons_env.requirements().startswith('fonttools==4.67.0 '))

    def test_made_aside_moved_and_checked(self):                         # B3
        with self.fake():
            self.assertEqual(icons_env.install(self.builder), icons_env.venv(self.builder))
            self.assertEqual(icons_env.status(self.builder), 'ready')
        check = self.calls[-1][0]
        self.assertEqual(check[1:4], ['-I', '-B', '-c'])
        self.assertFalse((self.builder / 'icons-venv.partial').exists())

    def test_a_venv_that_fails_its_check_after_the_move_is_removed(self):  # B3
        real = icons_env._check
        with self.fake(), patch.object(icons_env, '_check',
                                       side_effect=lambda folder, cancel=None: False if folder.name == 'icons-venv'
                                       else real(folder, cancel)):
            with self.assertRaises(icons_env.EnvError) as caught:
                icons_env.install(self.builder)
        self.assertEqual((caught.exception.reason, list(self.builder.iterdir())), ('check', []))

    def test_a_failure_leaves_nothing_and_a_wrong_version_is_broken(self):
        with self.fake(fail='pip'):
            with self.assertRaises(icons_env.EnvError) as caught:
                icons_env.install(self.builder)
        self.assertEqual((caught.exception.reason, list(self.builder.iterdir())), ('pip', []))
        icons_env.venv(self.builder).mkdir(parents=True)
        with self.fake(version='4.0.0'):
            self.assertEqual(icons_env.status(self.builder), 'broken')
        self.assertEqual(icons_env.status(self.builder / 'none'), 'missing')


class Mod(LibraryBase):
    def font_mod(self, name, table=None):
        mod_id = self.add(name, {'UI/C.bfres': b'modded c'})
        romfs = self.library.path(mod_id) / 'romfs'
        (romfs / 'Font').mkdir()
        (romfs / 'Font/Font.Nin_NX_NVN.bfarc.zs').write_bytes(b'font')
        if table is not None:
            (romfs / 'System/Resource').mkdir(parents=True)
            (romfs / 'System/Resource/T.rsizetable.zs').write_bytes(table)
        return mod_id

    def work(self):
        work = self.tmp / 'work'
        (work / 'romfs/UI').mkdir(parents=True)
        (work / 'romfs/UI/C.bfres').write_bytes(b'icons')
        return work

    def test_seeded_table_font_mods_and_status(self):                    # B1
        a = self.font_mod('A', b'table a')
        b = self.font_mod('B', b'table b')
        for mod_id in (a, b):
            mod_library.set_enabled(self.library, mod_id, True)
        self.assertEqual(icons_mod.seed_table(self.library, 'System/Resource/T.rsizetable.zs'), b'table b')
        self.assertEqual(icons_mod.font_mods(self.library), [a, b])
        self.assertEqual(icons_mod.status(self.library, {}), 'none')

    def test_installed_in_place_reserved_last_and_recorded(self):        # B5
        other = self.font_mod('xbox icons')
        mod_library.set_enabled(self.library, other, True)
        v = icons_mod.install(REPO, self.app, 'v143', self.library, self.work(), {'controls': 'h1'}, (other,))
        self.assertTrue(v.valid)
        state = mod_library.open_library(self.data / 'TOTK', 'v143', self.load).state
        self.assertEqual((state['order'][-1], state['enabled'], state['icons']),
                         (mod_library.ICONS, [mod_library.ICONS], {'controls': 'h1'}))
        later = self.add('Later', {'Pack/A.pack.zs': b'later'})
        bad = self.tmp / 'bad'
        (bad / 'romfs/Elsewhere').mkdir(parents=True)                  # adds only: not valid
        (bad / 'romfs/Elsewhere/x').write_bytes(b'x')
        enabled = list(self.library.state['enabled'])
        self.assertFalse(icons_mod.install(REPO, self.app, 'v143', self.library, bad, {'controls': 'bad'},
                                           (later,)).valid)
        self.assertEqual((self.library.state['enabled'], self.library.state['icons']),
                         ([m for m in enabled if m != mod_library.ICONS], {'controls': 'h1'}))
        self.assertEqual(self.library.state['order'][-1], mod_library.ICONS)    # kept last after an Add
        icons_mod.install(REPO, self.app, 'v143', self.library, self.work(), {'controls': 'h2'})
        self.assertEqual(self.library.state['order'].count(mod_library.ICONS), 1)
        self.assertEqual(sorted(p.name for p in self.library.root.iterdir() if p.name.startswith('builder')),
                         [mod_library.ICONS])                            # no .new or .old left
        self.assertEqual(icons_mod.status(self.library, {'controls': 'h2'}), 'current')
        self.assertNotEqual(mod_add.add(self.runner, REPO, self.app, 'v143', self.library,
                                        self.source('builder button icons', {'Pack/A.pack.zs': b'x'}))[0],
                            mod_library.ICONS)
        self.assertIn(later, self.library.state['order'])

    def test_build_seeds_runs_and_cleans(self):
        seen = {}

        def run(argv, cancel, timeout_s, env=None):
            romfs = Path(argv[4])
            seen['seed'] = (romfs / 'System/Resource/T.rsizetable.zs').read_bytes()
            (romfs / 'Font').mkdir()
            (romfs / 'Font/Font.Nin_NX_NVN.bfarc.zs').write_bytes(b'drawn')
            (romfs / 'manifest.tsv').write_text('script')
            return 0, b'', ''
        mod_library.set_enabled(self.library, self.font_mod('A', b'table a'), True)
        with patch.object(icons_mod, 'table_name', return_value='System/Resource/T.rsizetable.zs'), \
                patch.object(icons_mod.cancellable, 'run', side_effect=run):
            work, table = icons_mod.build(REPO, self.app, 'v143', self.library, inputs(), self.tmp / 'Builder')
        self.assertEqual((seen['seed'], table, (work / 'romfs/manifest.tsv').exists()), (b'table a', b'table a', False))
        with patch.object(icons_mod, 'table_name', return_value='System/Resource/T.rsizetable.zs'), \
                patch.object(icons_mod.cancellable, 'run', side_effect=cancellable.Stopped('cancelled')):
            self.assertRaises(icons_mod.BuildError, icons_mod.build, REPO, self.app, 'v143', self.library,
                              inputs(), self.tmp / 'Builder')
        self.assertFalse((self.library.root / '.icons-build').exists())

    def test_botw_runs_its_own_script_with_the_glyphs_and_no_table(self):
        seen = {}

        def run(argv, cancel, timeout_s, env=None):
            argv = [str(a) for a in argv]
            romfs = Path(argv[4])
            plan = json.loads(Path(argv[argv.index('--plan') + 1]).read_text())
            seen['argv'], seen['glyphs'], seen['diamond'] = argv, plan['glyphs'], plan['diamond']
            seen['seeded'] = (romfs / 'System').exists()
            (romfs / 'Font').mkdir()
            (romfs / 'Font/Font_EU.sbfarc').write_bytes(b'remapped')
            (romfs / 'manifest.tsv').write_text('script')
            return 0, b'', ''
        mod_library.set_enabled(self.library, self.font_mod('A', b'table a'), True)
        with patch.object(icons_mod.cancellable, 'run', side_effect=run):
            work, table = icons_mod.build(REPO, self.app, 'botw190', self.library, inputs(), self.tmp / 'Builder')
            self.assertEqual((seen['argv'][:4], seen['argv'][5:9], seen['argv'][-1]),
                             ([sys.executable, '-I', '-B', str(icons_mod.BOTW_SCRIPT)],
                              ['--app', str(self.app), '--version', 'botw190'], '--write-all'))
            self.assertEqual(seen['argv'][-3:-1], ['--style', 'xbox'])
            controller_icons_style = __import__('tools.builder.controller_icons', fromlist=['icon_style']).icon_style
            for word, style in (('playstation', 'playstation'), ('auto', 'xbox'), ('xbox', 'xbox')):
                state = type('State', (), {'type_word': word})()
                self.assertEqual(controller_icons_style(state), style, word)
            self.assertEqual((seen['glyphs'], seen['seeded'], table), ([[0xE040, 0xE041], [0xE041, 0xE040],
                                                                       [0xE042, 0xE043], [0xE043, 0xE042]], False, None))
            self.assertEqual(seen['diamond'], {'a': 'right', 'b': 'bottom', 'x': 'top', 'y': 'left'})
            self.assertEqual([p.name for p in (work / 'romfs').rglob('*') if p.is_file()], ['Font_EU.sbfarc'])
            work, _ = icons_mod.build(REPO, self.app, 'botw190', self.library, cf.xbox_letters(inputs()),
                                      self.tmp / 'Builder')     # nothing to move: the game's icons, still a valid mod
        self.assertEqual((seen['glyphs'], [p.name for p in (work / 'romfs/Font').iterdir()]), ([], ['Font_EU.sbfarc']))
        self.assertEqual(icons_mod.font_mods(self.library, 'botw190'), [])     # a .bfarc.zs is not Breath of the Wild's
        with patch.object(icons_mod.cancellable, 'run', side_effect=run):
            work, table = icons_mod.build(REPO, self.app, 'bw2', self.library, inputs(b'north = none\n'),
                                          self.tmp / 'Builder', style='playstation')
        self.assertEqual((seen['argv'][:4], seen['argv'][5:9], seen['argv'][-3:]),
                         ([sys.executable, '-I', '-B', str(icons_mod.BOTW_SCRIPT)],
                          ['--app', str(self.app), '--version', 'bw2'], ['--style', 'playstation', '--write-all']))
        self.assertIn([0xE042, 0xE08F], seen['glyphs'])
        self.assertIsNone(table)


if __name__ == '__main__':
    unittest.main()


class TableName(unittest.TestCase):
    """The table the icons mod seeds and the generator grows is the one the game reads: the Nintendo Switch 2 Edition's
    RomFS holds the Switch 1 game's NX table too (2026-12-13)."""
    def test_the_edition_names_its_nvn2_table(self):
        from test_mod_manifest import fake_romfs
        nx = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
        nvn2 = 'System/Resource/ResourceSizeTable.Product.143.Nin_Ounce_NVN2.rsizetable.zs'
        with tempfile.TemporaryDirectory() as tmp:
            for version, files, want in (('tk2', {nx: b'a', nvn2: b'b'}, nvn2), ('v143', {nx: b'a'}, nx)):
                app = Path(tmp) / f'{version}.app'
                fake_romfs(app / f'Contents/Resources/totk/extracted/{version}/romfs', files)
                self.assertEqual(icons_mod.table_name(REPO, app, version), want)
