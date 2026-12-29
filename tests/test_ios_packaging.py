"""games/totk/ios/tools/build_ipa.py: what an iOS build leaves out of the way and copies (2026-10-23)."""
import sys
import tempfile
import time
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]/'games/totk/ios/tools'
sys.path.insert(0, str(TOOLS))
import build_ipa  # noqa: E402
import install_device  # noqa: E402


class Discard(unittest.TestCase):
    def test_a_folder_is_moved_aside_at_once_and_deleted_later(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d); old = root/'TOTK.app'
            (old/'GameData/shader-seed').mkdir(parents=True)
            for i in range(50):
                (old/f'GameData/shader-seed/{i}.metallib').write_bytes(b'x')
            build_ipa.discard(old)
            self.assertFalse(old.exists())   # the path is free for the new build right away
            for _ in range(100):
                if not any(root.iterdir()):
                    break
                time.sleep(0.05)
            self.assertEqual(list(root.iterdir()), [])   # and the moved folder is gone once the background delete ran

    def test_a_missing_path_is_fine(self):
        with tempfile.TemporaryDirectory() as d:
            build_ipa.discard(Path(d)/'none')


class SeedBeside(unittest.TestCase):
    """--ios-game-data documents leaves the startup shaders beside the output; the README installs the .ipa, and the
    seed was pushed only for an .app folder, so the game said 'No shaders' after a successful install."""
    def layout(self, root, output):
        (root/'Tears of the Kingdom-shader-seed').mkdir()
        (root/'Tears of the Kingdom-shader-seed/fingerprint.txt').write_text('f' * 64)
        app = root/'signed/Payload/TOTK.app'; (app/'GameData').mkdir(parents=True)
        return root/output, app

    def test_an_ipa_gets_its_seed(self):
        with tempfile.TemporaryDirectory() as d:
            ipa, app = self.layout(Path(d), 'Tears of the Kingdom.ipa'); ipa.write_bytes(b'PK')
            self.assertEqual(install_device.seed_beside(ipa, app), Path(d)/'Tears of the Kingdom-shader-seed')

    def test_an_app_folder_gets_its_seed(self):
        with tempfile.TemporaryDirectory() as d:
            out, app = self.layout(Path(d), 'Tears of the Kingdom.app'); out.mkdir()
            self.assertEqual(install_device.seed_beside(out, out), Path(d)/'Tears of the Kingdom-shader-seed')

    def test_an_app_that_carries_its_seed_gets_none(self):
        with tempfile.TemporaryDirectory() as d:
            ipa, app = self.layout(Path(d), 'Tears of the Kingdom.ipa'); (app/'GameData/shader-seed').mkdir()
            self.assertIsNone(install_device.seed_beside(ipa, app))


def read_pack(parts):
    """ios/Sources/main.m seed_unpack, in Python: the files of a pack stream cut into parts."""
    data = b''.join(p.read_bytes() for p in parts); assert data[:9] == b'TOTKPACK1'; at, out = 9, {}
    while True:
        nl = int.from_bytes(data[at:at + 2], 'little'); at += 2
        if not nl: return out, at == len(data)
        name = data[at:at + nl].decode(); at += nl
        size = int.from_bytes(data[at:at + 8], 'little'); at += 8
        out[name] = data[at:at + size]; at += size


class ShaderPack(unittest.TestCase):
    def test_files_come_back_whole_across_part_boundaries(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d); seed = root/'seed'; seed.mkdir(); parts = []
            files = {'a.metal': b'x' * 1000, 'b.json': b'{}', 'empty.variants': b'', 'c.metallib': bytes(range(256)) * 3}
            for n, b in files.items():
                (seed/n).write_bytes(b)
            install_device.write_pack(seed, sorted(files), root, 'shader-seed-x', 97, parts.append)
            self.assertGreater(len(parts), 10)   # cut in the middle of names, sizes and contents
            self.assertTrue(all(p.stat().st_size <= 97 for p in parts))
            got, exact = read_pack(parts)
            self.assertEqual(got, files)
            self.assertTrue(exact)   # nothing after the end mark



class FullHD(unittest.TestCase):
    """Settings › Full HD (docked): off by default on an iPhone, on by default on an iPad (DefaultValuePad, user
    2026-11-01), for both games. Tears of the Kingdom renders its scene at 1600x900 (1.4.3 renders 960x540 on the phone
    otherwise); Breath of the Wild's pane adds its docked scene row (build_ipa.py botw_pane): the Switch's 1600x900 by
    default, or HD 1920x1080."""
    def test_switch_off_by_default_and_docked(self):
        import plistlib, re
        ios = TOOLS.parent
        specs = plistlib.loads((ios/'Settings.bundle/Root.plist').read_bytes())['PreferenceSpecifiers']
        switch = [s for s in specs if s.get('Key') == 'TOTK_DOCKED']
        self.assertEqual(len(switch), 1)
        self.assertIs(switch[0]['DefaultValue'], False)
        self.assertIs(switch[0]['DefaultValuePad'], True)
        main = (ios/'Sources/main.m').read_text()
        # The switch is the pane's preset layer (main.m's apply_settings): it hands its own drawable and scene over
        # through settings_map.c's table, which is where the docked values live.
        self.assertIn('totk_preset_env_build([d boolForKey:@"TOTK_DOCKED"], &prenv)', main)
        for line in ('setenv("TOTK_IOS_DRAWABLE_H", prenv.drawable, 0)',
                     # docked: the pane's TOTK_DOCKED_SCENE row picks 1600x900 or 1920x1080 (settings_map.c totk_docked_scene)
                     'if (prenv.scene)', 'setenv("TOTK_RENDER_RES", totk_docked_scene([d stringForKey:@"TOTK_DOCKED_SCENE"].UTF8String), 0);'):
            self.assertIn(line, main)
        preset = re.search(r'int totk_preset_env_build\(int docked.*?\n}', (ios/'Sources/settings_map.c').read_text(), re.S)
        self.assertIsNotNone(preset)
        table = preset.group(0) if preset else ''
        for value in ('"docked"', '"1080"', '"1600x900"'):
            self.assertIn(value, table)
        # The presets' picture is handed over once, when the game starts (apply_display_settings, after the start
        # screen's pick), and not while the custom layer is on (after PR #433).
        body = re.search(r'static void apply_display_settings\(void\) \{.*?\n}', main, re.S).group(0)
        self.assertIn('if (prenv.drawable) setenv("TOTK_IOS_DRAWABLE_H", prenv.drawable, 0);', body)
        self.assertEqual(main.count('totk_preset_env_build('), 1, 'the presets\' picture goes in one place')
        # Both games have the switch (Breath of the Wild's docked scene is its own row, TOTK_BOTW_SCENE), so no
        # game-specific exception is left in the helper. The only other operation-mode site is visionOS's default.
        self.assertNotIn('#ifndef GAME_BOTW', main)
        vision = 'setenv("TOTK_OPERATION_MODE","docked",1);'
        self.assertIn(vision, main)
        self.assertEqual(main.replace(vision, '').count('setenv("TOTK_OPERATION_MODE",'), 1,
                         'the other operation-mode site is the helper')
        build = (TOOLS/'build_ipa.py').read_text()
        self.assertIn("'      - path: Gen/Settings.bundle'", build)
        self.assertIn("s.get('Key')=='TOTK_DOCKED'", build)
        self.assertIn("specs[at-1]['FooterText']", build)
        self.assertNotIn('del specs[at-1:at+1]', build)

    def test_seed_fingerprint_names_the_gpu(self):
        # The pipelines' index (.tsv) is the same for every GPU: the fingerprint that decides whether the app's seed is
        # copied again must take the pipelines-<arch>-* files themselves, or an iPhone build keeps an iPad's pipelines.
        build = (TOOLS/'build_ipa.py').read_text()
        self.assertIn("for p in sorted(seed.glob('pipelines-*')): fp.update(p.name.encode()", build)

    def test_ipad_default_is_stored_and_used(self):
        main = (TOOLS.parent/'Sources/main.m').read_text()
        self.assertIn('item[@"DefaultValuePad"] && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad', main)
        self.assertIn('for (NSString *key in pad) if (!stored[key]) [d setObject:pad[key] forKey:key];', main)

    def test_ios_export_leaves_the_mac_only_vr_hook_out(self):
        """The iOS export runs the 1.4.3 patches on the Mac; the VR head-look hook branches into the Mac runtime, so it
        must not be installed there (2026-11-03: the iPad jumped to a Mac address, "Invalid Page")."""
        src = (TOOLS.parents[1]/'runtime/game_patches_v143.c').read_text()
        self.assertIn('if (!getenv("TOTK_EXPORT_IOS")) vr_headlook_install(m, &V143_VR);', src)
        self.assertEqual(src.count('vr_headlook_install(m, &V143_VR);'), 1)

    def test_mac_pipelines_are_made_again_for_another_runtime(self):
        """The cached Mac pipelines (build/ios-pipelines) are this runtime's descriptions: their stamp holds the runtime
        binary as well as the shaders and lists (2026-11-03: narrowed vertex formats were never seen otherwise)."""
        # the steps are device_pipelines.make since 2026-11-21 (shared with the ports' build_port_ipa.py): the stamp hashes
        # every want_from file, and build_ipa.py names the host among them
        ipa = (TOOLS/'build_ipa.py').read_text()
        call = ipa[ipa.index('make_device_pipelines(gpus,'):]
        call = call[:call.index('\n    ', call.index('\n') + 1)]
        self.assertIn("lists/'pso_title.tsv',host]", call.replace(' ', ''))
        self.assertLess(ipa.index("host=tree/"), ipa.index('make_device_pipelines(gpus,'))
        tool = (TOOLS/'device_pipelines.py').read_text()
        self.assertIn("b''.join(Path(p).read_bytes() for p in want_from)).hexdigest()", tool)



class PicturePane(unittest.TestCase):
    """The Settings app keeps only the picture profile and MetalFX for the two Zelda games (user 2026-11-17: "dentro do
    jogo é o que vale"); the picture rows of before go, so the pane and the game cannot disagree.
    Bananza and Pokopia keep their own rows (Full HD / output size, frame rate)."""
    PICTURE = {'TOTK_DOCKED', 'TOTK_DOCKED_SCENE', 'TOTK_BOTW_SCENE', 'TOTK_PHONE_FPS', 'TOTK_CUSTOM_PICTURE',
               'TOTK_IOS_PICTURE_MODE', 'TOTK_RENDER_RES', 'TOTK_FPS_CAP', 'TOTK_MFX_UPSCALE', 'TOTK_TAA', 'TOTK_ASPECT',
               'TOTK_OUTPUT_RES'}

    def root(self):
        import plistlib
        return plistlib.loads((TOOLS.parent/'Settings.bundle/Root.plist').read_bytes())

    def panes(self):
        return {'totk': build_ipa.pane_for(self.root(), 'totk'), 'botw': build_ipa.botw_pane(self.root()),
                'pokopia': build_ipa.pane_for(self.root(), 'ns2'), 'bananza': build_ipa.bananza_pane(self.root())}

    def keys(self, pane):
        return [s.get('Key') for s in pane['PreferenceSpecifiers'] if s.get('Key')]

    def test_zelda_panes_have_only_the_profile_and_metalfx(self):
        for game in ('totk', 'botw'):
            with self.subTest(game=game):
                keys = self.keys(self.panes()[game])
                self.assertIn('TOTK_PICTURE_PROFILE', keys)
                self.assertIn('TOTK_METALFX', keys)
                self.assertEqual(self.PICTURE & set(keys), set(), 'no picture row of before')

    def test_values_are_the_models_keys(self):
        # The pane and the app store the same words (picture_profile.c pp_profile_key / pp_metalfx_key).
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import test_picture_profile
        profiles, metalfx = test_picture_profile.keys(self)
        rows = {s['Key']: s for s in self.root()['PreferenceSpecifiers'] if s.get('Key')}
        self.assertEqual(rows['TOTK_PICTURE_PROFILE']['Values'], profiles)
        self.assertEqual(rows['TOTK_METALFX']['Values'], metalfx)
        self.assertEqual(rows['TOTK_PICTURE_PROFILE']['DefaultValue'], 'performance', 'Performance on a new install')
        self.assertEqual(rows['TOTK_METALFX']['DefaultValue'], 'off', 'the game\'s own upscale unless the player turns it on')
        for key in ('TOTK_PICTURE_PROFILE', 'TOTK_METALFX'):
            self.assertEqual(len(rows[key]['Titles']), len(rows[key]['Values']), key)
            self.assertNotIn('DefaultValuePad', rows[key], 'the same default on iPad and iPhone')

    def test_ns2_panes_keep_their_rows(self):
        panes = self.panes()
        for game, own in (('pokopia', 'TOTK_DOCKED'), ('bananza', 'TOTK_OUTPUT_RES')):
            with self.subTest(game=game):
                keys = self.keys(panes[game])
                self.assertIn(own, keys)
                self.assertIn('TOTK_PHONE_FPS', keys)
                self.assertNotIn('TOTK_PICTURE_PROFILE', keys)
                self.assertNotIn('TOTK_METALFX', keys)

    def test_no_empty_group(self):
        for game, pane in self.panes().items():
            specs = pane['PreferenceSpecifiers']
            for i, spec in enumerate(specs):
                if spec.get('Type') == 'PSGroupSpecifier':
                    with self.subTest(game=game, group=spec.get('Title')):
                        self.assertLess(i + 1, len(specs))
                        self.assertNotEqual(specs[i + 1].get('Type'), 'PSGroupSpecifier')

    def test_export_scene_is_a_profile_size(self):
        # build_ipa.py embeds one scene size so the scene patch exists in the exported code; it must be a size the
        # profiles can ask for.
        import re
        build = (TOOLS/'build_ipa.py').read_text()
        size = re.search(r"TOTK_RENDER_RES='(\d+x\d+)'", build).group(1)
        self.assertIn(f'{{"{size}", ', (TOOLS.parent/'Sources/picture_profile.c').read_text())


class Profiles(unittest.TestCase):
    """The picture profiles reach the runtime when the game starts (user 2026-11-17): main.m builds the environment
    from the saved profile, MetalFX and custom combination (picture_settings.m), after a one-time migration of the old
    rows; Tears of the Kingdom's custom layer is gone. Bananza and Pokopia keep their presets."""
    def setUp(self):
        import re
        self.main = (TOOLS.parent/'Sources/main.m').read_text()
        self.display = re.search(r'static void apply_display_settings\(void\) \{.*?\n}', self.main, re.S).group(0)
        self.launch = re.search(r'static void apply_settings\(void\) \{.*?\n}', self.main, re.S).group(0)

    def test_picture_settings_interface(self):
        header = (TOOLS.parent/'Sources/picture_settings.h').read_text()
        for decl in ('pp_picture totk_current_picture(pp_profile *profile, pp_metalfx *mfx);', 'BOOL totk_has_custom_picture(void);',
                     'void totk_choose_profile(pp_profile p);', 'void totk_save_custom_picture(const pp_picture *p);',
                     'void totk_choose_metalfx(pp_metalfx m);', 'void totk_migrate_picture_rows(void);'):
            self.assertIn(decl, header)

    def test_the_profile_drives_the_runtime_at_game_start(self):
        zelda = self.display[self.display.index('#ifndef GAME_NS2'):]
        self.assertIn('pp_picture pic = totk_current_picture(&profile, &mfx);', zelda)
        # the game as picture_settings.h names it: Breath of the Wild, Tears of the Kingdom 1.4.3, or 1.0 / 1.2.1 (after PR #2287)
        self.assertIn('pp_env_build(&pic, mfx, PP_THIS_GAME, &env);', zelda)
        header = (TOOLS.parent/'Sources/picture_settings.h').read_text()
        for game in ('PP_GAME_BOTW', 'PP_GAME_TOTK', 'PP_GAME_TOTK_OLD'):
            self.assertIn(f'#define PP_THIS_GAME {game}', header)
        # overwrite 0: a devicectl value still wins; NULL leaves a variable alone
        self.assertIn('if (env.v[i].value) setenv(env.v[i].name, env.v[i].value, 0);', zelda)

    def test_the_profiles_30_fps_reaches_a_runtime_that_already_read_the_hold(self):
        # iPad A16 2026-11-18: Economy ran at 60. The touch controls draw their 60/30 button when the view loads, before
        # Play, and the runtime keeps the hold it read then (hle_nvn.c phone_holds_30): TOTK_PHONE_FPS set at Play
        # came too late. The hold is set again from the environment (a devicectl value still wins), after every game's
        # frame keys: the profiles' and Bananza's / Pokopia's presets lost their start-screen pick the same way (after PR #2287).
        sync = 'runtime_phone_fps_set(phone_fps && atoi(phone_fps) == 30 ? 30 : 60);'
        self.assertEqual(self.display.count(sync), 1)
        self.assertLess(self.display.index('setenv(env.v[i].name, env.v[i].value, 0);'), self.display.index(sync))
        self.assertLess(self.display.index('apply_frame_env(&fe, 1);'), self.display.index(sync))
        self.assertGreater(self.display.index(sync), self.display.rindex('#endif'), 'outside the per-game branches')
        # ... and the button, drawn before Play, showed 60 while the game held 30: it is drawn again once the picture is set.
        start = self.main[self.main.index('- (void)prepareAndStart {'):self.main.index('- (void)boot {')]
        redraw = 'if ([v isKindOfClass:TOTKTouchPad.class]) [v setNeedsDisplay];'
        self.assertIn(redraw, start)
        self.assertLess(start.index('apply_display_settings();'), start.index(redraw))

    def test_migration_runs_once_before_the_rows_are_handed_over(self):
        self.assertLess(self.launch.index('totk_migrate_picture_rows();'), self.launch.index('for (NSString *key in defaults)'))
        settings = (TOOLS.parent/'Sources/picture_settings.m').read_text()
        self.assertIn('TOTK_PICTURE_MIGRATED', settings)
        self.assertIn('pp_migrate(&old, ', settings)
        self.assertIn('persistentDomainForName', settings, 'only what the player\'s app stored counts, not the pane defaults')

    def test_tears_of_the_kingdoms_custom_layer_is_gone(self):
        self.assertNotIn('TOTK_CUSTOM_PICTURE', self.main, 'only the migration (picture_settings.m) reads the old switch')
        self.assertNotIn('totk_key_layer_of', self.main)
        self.assertNotIn('totk_picture_env_build', self.main)

    def test_the_frame_button_holds_for_the_session(self):
        # 2026-11-17: the 60/30 button in play does not change the saved profile (Zelda); Bananza / Pokopia save it.
        pad = (TOOLS.parent/'Sources/touch_pad.m').read_text()
        body = pad[pad.index('- (void)switchFrameRate {'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('#ifdef GAME_NS2', body)
        self.assertLess(body.index('#ifdef GAME_NS2'), body.index('forKey:@"TOTK_PHONE_FPS"'))
        self.assertNotIn('totk_frame_button_key', pad)


class StartScreen(unittest.TestCase):
    """The start screen (ios/Sources/start_screen.m): the game starts from its button, the picture and frame rate are
    applied then (apply_display_settings in main.m), the picture row only where the Settings pane has Full HD."""
    def test_boots_from_the_start_screen_with_the_settings_applied_there(self):
        import re
        ios = TOOLS.parent
        main = (ios/'Sources/main.m').read_text()
        self.assertIn('#import "start_screen.h"', main)
        start = re.search(r'void \(\^start\)\(void\) = \^\{(.*?)\n    \};', main, re.S)
        self.assertTrue(start, 'the start screen before the boot')
        self.assertIn('TOTKStartView alloc] initWithFrame:self.view.bounds onStart:start]', main)
        # a script's run (TOTK_START_SCREEN=0) starts the same way without the screen (after PR #1174)
        self.assertRegex(main, r'getenv\("TOTK_START_SCREEN"\);\n    if \(screen && !strcmp\(screen, "0"\)\) start\(\);')
        body = start.group(1)
        self.assertLess(body.index('apply_display_settings()'), body.index('runtime_ios_sync_drawable'))
        self.assertLess(body.index('runtime_ios_sync_drawable'), body.index('boot]'))
        finish = main.index('- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:')
        self.assertNotIn('boolForKey:@"TOTK_DOCKED"', main[finish:], 'Full HD is applied when the game starts, not at launch')
        self.assertNotIn('stringForKey:@"TOTK_PHONE_FPS"', main[finish:])

    def test_shows_only_what_the_settings_pane_offers_and_writes_the_same_defaults(self):
        screen = (TOOLS.parent/'Sources/start_screen.m').read_text()
        self.assertIn('settingsPaneHas:@"TOTK_DOCKED"', screen)
        for key in ('forKey:@"TOTK_DOCKED"', 'forKey:@"TOTK_PHONE_FPS"'):
            self.assertIn(key, screen)
        self.assertNotIn('PLAYSHELF', screen.upper(), 'no launcher name on the game\'s screen')

class ProfileStartScreen(unittest.TestCase):
    """The start screen of Tears of the Kingdom and Breath of the Wild (user 2026-11-17): the three profiles (and
    Custom when a custom combination is saved), a line saying what the chosen one does, MetalFX on its own row
    (changing it keeps the profile), an Advanced button and Play. Bananza and Pokopia keep their picture / frame rows."""
    def setUp(self):
        self.screen = (TOOLS.parent/'Sources/start_screen.m').read_text()

    def test_the_profile_layout_where_the_pane_has_the_profile(self):
        self.assertIn('_hasProfiles = [self settingsPaneHas:@"TOTK_PICTURE_PROFILE"];', self.screen)
        self.assertIn('totk_has_custom_picture()', self.screen, 'Custom shows when a combination is saved')
        self.assertIn('totk_choose_profile(', self.screen)
        self.assertIn('totk_choose_metalfx(', self.screen)
        self.assertIn('totk_current_picture(&profile, &mfx)', self.screen)
        self.assertIn('@selector(openAdvanced)', self.screen)

    def test_metalfx_on_keeps_its_saved_variant_and_says_it(self):
        # Final review: with "Scene + screen" saved, Off then On saved "scene" while the segment still read "to the
        # screen". On restores the last On value of this screen, and the title follows what is saved.
        metalfx = self.screen[self.screen.index('- (void)metalfxChanged {'):]
        metalfx = metalfx[:metalfx.index('\n}\n')]
        self.assertIn('_lastMfxOn', metalfx)
        self.assertIn('setTitle:', metalfx)

    def test_scrolls_on_a_short_screen(self):
        # Final review: profile, two notes, MetalFX, Advanced and Play are taller than an iPhone in landscape.
        self.assertIn('UIScrollView', self.screen)

    def test_metalfx_does_not_touch_the_profile(self):
        metalfx = self.screen[self.screen.index('- (void)metalfxChanged {'):]
        metalfx = metalfx[:metalfx.index('\n}\n')]
        self.assertNotIn('totk_choose_profile', metalfx)
        self.assertNotIn('totk_save_custom_picture', metalfx)

    def test_the_presets_screens_stay(self):
        for key in ('settingsPaneHas:@"TOTK_DOCKED"', 'settingsPaneHas:@"TOTK_OUTPUT_RES"', 'forKey:@"TOTK_PHONE_FPS"', 'forKey:@"TOTK_DOCKED"'):
            self.assertIn(key, self.screen)

    def test_the_controller_moves_through_the_shown_controls(self):
        self.assertIn('NSArray<UIView *> *_controls;', self.screen)
        self.assertIn('NSInteger last = (NSInteger)_controls.count - 1;', self.screen)


class Advanced(unittest.TestCase):
    """The Advanced screen (user 2026-11-17): every control of the profiles, one line on what each choice does, inside
    a scroll view (an iPhone in landscape); any change but MetalFX makes the profile Custom; MetalFX is its own
    setting. The aspect ratio only in Tears of the Kingdom."""
    def setUp(self):
        self.view = (TOOLS.parent/'Sources/advanced_view.m').read_text()

    def test_interface(self):
        header = (TOOLS.parent/'Sources/advanced_view.h').read_text()
        self.assertIn('- (instancetype)initWithFrame:(CGRect)frame onBack:(void (^)(void))onBack onStart:(void (^)(void))onStart;', header)
        screen = (TOOLS.parent/'Sources/start_screen.m').read_text()
        opened = screen[screen.index('- (void)openAdvanced {'):]
        self.assertIn('[[TOTKAdvancedView alloc] initWithFrame:', opened[:opened.index('\n}\n')])

    def test_changes_make_the_profile_custom_but_metalfx(self):
        self.assertIn('totk_save_custom_picture(&_pic);', self.view)
        mfx = self.view[self.view.index('- (void)setMetalfx:'):]
        mfx = mfx[:mfx.index('\n}\n')]
        self.assertIn('totk_choose_metalfx(', mfx)
        self.assertNotIn('totk_save_custom_picture', mfx)

    def test_effect_lines_follow_the_model(self):
        self.assertIn('pp_scene_effective(&_pic, PP_THIS_GAME)', self.view, 'says when the scene is held at the limit')
        self.assertIn('pp_mfx_scene_acts(&_pic, PP_THIS_GAME)', self.view, 'says when the scene upscale has nothing to do')

    def test_device_and_game_rows(self):
        aspect = self.view.index('_aspect = ')
        guard = self.view[self.view.rindex('#if', 0, aspect) - 1:aspect]
        self.assertIn('!defined(GAME_BOTW)', guard, 'no aspect row for Breath of the Wild')
        self.assertIn('!SHELL_PORT', guard, 'nor for the ports (port_features.h: no aspect patch of ours)')
        self.assertIn('UIScrollView', self.view)

    def test_the_controller_reaches_every_control(self):
        self.assertIn('pollController', self.view)
        # Final review: the A press that opened Advanced was still down on its first poll, with the focus on Play, so the
        # game started; the screen waits for every button to be let go first.
        init = self.view[self.view.index('- (instancetype)initWithFrame:'):self.view.index('_poll = [NSTimer')]
        self.assertIn('_held = YES;', init)
        self.assertIn('buttonB', self.view, 'B goes back')


class NoSwitchScreenSize(unittest.TestCase):
    """The "Switch screen size" setting is gone for good, for every game built with this app. The maintainer,
    2026-11-21: "进阶里 永久 去掉 Switch 屏幕大小 这个设置，每个游戏都不需求" (remove the Switch screen size setting from
    Advanced permanently; no game needs it). No row, no stored key, no environment variable, no view placement: the game
    view fills the screen. Do not bring it back."""
    WORDS = ('switch_size', 'SWITCH_SIZE', 'switchSize', 'Switch 屏幕大小', 'Switch 螢幕大小', "Switch's screen size",
             "Switch\\'s screen size", 'placeGameView', 'totk_ipad_ppi')

    def files(self):
        ios = TOOLS.parent
        for folder in (ios/'Sources', ios/'Settings.bundle', ios/'tools'):
            for path in sorted(folder.rglob('*')):
                if path.is_file() and '__pycache__' not in path.parts:
                    yield path
        yield from sorted(TOOLS.parents[2].glob('*/ios/tools/build_ipa.py'))

    def test_no_trace_of_the_setting(self):
        found = []
        for path in self.files():
            text = path.read_bytes().decode('utf-8', errors='ignore')
            found += [f'{path}: {word}' for word in self.WORDS if word in text]
        self.assertEqual(found, [], 'the Switch screen size setting was removed for good (user 2026-11-21)')

    def test_the_game_view_fills_the_screen(self):
        main = (TOOLS.parent/'Sources/main.m').read_text()
        load = main[main.index('- (void)viewDidLoad {'):]
        load = load[:load.index('\n}\n')]
        self.assertIn('[[TOTKMetalView alloc] initWithFrame:self.view.bounds]', load)
        self.assertIn('self.gameView.autoresizingMask = UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;', load)
        self.assertNotIn('self.gameView.frame =', main, 'nothing resizes the game view away from the whole screen')


class TouchButtonsPress(unittest.TestCase):
    """A held touch button is drawn pressed, lit and a little smaller (user 2026-11-21: "点击 屏幕 按钮 没有 按下效果"),
    in the shared touch controls every game's phone app uses."""

    def test_held_buttons_are_drawn_pressed(self):
        pad = (TOOLS.parent / 'Sources/touch_pad.m').read_text()
        self.assertIn('held = s.buttons;', pad, 'the held buttons are kept for drawing')
        self.assertIn('BOOL down = (held & b[i].bit) != 0;', pad)
        self.assertIn('down ? lit.CGColor : fill', pad)
        self.assertIn('b[i].size * (down ? kPressedScale : 1)', pad)
        # one pressed button must not ring the others: the stroke is set per button (a label leaves its colour behind)
        loop = pad[pad.index('BOOL down = (held & b[i].bit) != 0;'):]
        loop = loop[:loop.index('\n    }')]
        self.assertIn('CGContextSetStrokeColorWithColor(c, ink.CGColor)', loop)

class TotkNs2Ios(unittest.TestCase):
    """Tears of the Kingdom Nintendo Switch 2 Edition (tk2, GAME_TOTK2) iOS/iPadOS support."""
    def test_build_ipa_and_runtime_wire_tk2_ios(self):
        build = (TOOLS / 'build_ipa.py').read_text()
        self.assertIn("'tk2'", build)
        self.assertIn("'tk2':'GAME_TOTK2'", build.replace(' ', ''))
        self.assertIn("'tk2':'totk2'", build.replace(' ', ''))
        self.assertIn("--nro-dir", build)
        self.assertIn("--nro-manifest", build)
        self.assertIn("needs_nro=a.version in ('tk2','bw2')", build)
        self.assertIn("if (rewritten/'nro').is_dir():", build)
        self.assertEqual(build_ipa.url_scheme('tk2'), 'mng-tk2')
        tk2_patches = (TOOLS.parents[1] / 'runtime/tk2_patches.h').read_text()
        self.assertNotIn('#error "Tears of the Kingdom NS2 has no iOS build', tk2_patches)
        self.assertIn('if (!getenv("TOTK_EXPORT_IOS")) vr_headlook_install(m, &TK2_VR);', tk2_patches)
        self.assertIn('prompt_cache_hook(m, &TK2_PROMPT_SITES, block + TK2_PROMPT, block + TK2_STEPS);', tk2_patches)
        physics = tk2_patches[tk2_patches.index('static void patch_physics_steps'):]
        physics = physics[:physics.index('\nstatic void tk2_patches')]
        self.assertIn('#if !TARGET_OS_IPHONE', physics)
        self.assertIn('if (!getenv("TOTK_EXPORT_IOS") && e && !strcmp(e, "0")) return;', physics)
        tk2_canvas = (TOOLS.parents[1] / 'runtime/tk2_canvas.h').read_text()
        ro_host = (TOOLS.parents[1] / 'runtime/ro_host.c').read_text()
        self.assertNotIn('#error "ro_host.c is not built for iOS', ro_host)
        self.assertIn('ios_nro_embed', ro_host)
        self.assertIn('mach_vm_remap', ro_host)

    def _make_nro_fixture(self, root, digests):
        import hashlib
        rew = root / 'rew'; nro = rew / 'nro'; txt = root / 'txt'; out = root / 'embed.S'
        nro.mkdir(parents=True, exist_ok=True); txt.mkdir(exist_ok=True)
        pg = 0x4000
        main_img = b'\x11' * pg + b'\x22' * pg + b'\x00' * pg + b'\x33' * pg
        (rew / 'main.patched.bin').write_bytes(main_img)
        (rew / 'main.fixups.tsv').write_text(
            f'# TEXT_END\t{pg:#x}\n# DATA_OFF\t{pg:#x}\n# KEY_PAGE_OFF\t{2*pg:#x}\n# PATCH_OFF\t{3*pg:#x}\n')
        (txt / 'main.x0.bin').write_bytes(b'\x44' * pg)
        manifest_lines = ['# test nro manifest\n']
        for idx, digest in enumerate(digests):
            b0 = bytes([0x50 + idx]) * pg
            b1 = bytes([0x60 + idx]) * pg
            b2 = b'\x00' * pg
            b3 = bytes([0x70 + idx]) * pg
            nro_img = b0 + b1 + b2 + b3
            fixups = f'# TEXT_END\t{pg:#x}\n# DATA_OFF\t{pg:#x}\n# KEY_PAGE_OFF\t{2*pg:#x}\n# PATCH_OFF\t{3*pg:#x}\n'.encode()
            gates = b''
            (nro / f'{digest}.patched.bin').write_bytes(nro_img)
            (nro / f'{digest}.fixups.tsv').write_bytes(fixups)
            (nro / f'{digest}.gates.tsv').write_bytes(gates)
            for suffix, raw in (('fixups.tsv', fixups), ('gates.tsv', gates), ('patched.bin', nro_img)):
                manifest_lines.append(f'nro/{digest}.{suffix} {hashlib.sha256(raw).hexdigest()}\n')
        manifest = root / 'nro.txt'
        manifest.write_text(''.join(manifest_lines))
        return rew, nro, txt, out, manifest, pg

    def test_gen_embed_embeds_rewritten_nro_sections(self):
        import hashlib, subprocess
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            digest = 'a' * 64
            stale = 'b' * 64
            rew, nro, txt, out, manifest, pg = self._make_nro_fixture(root, [digest])
            # Leftover unlisted NRO in nro_dir must NOT be embedded when nro.txt lists only `digest`.
            (nro / f'{stale}.patched.bin').write_bytes(b'\x99' * (4 * pg))
            (nro / f'{stale}.fixups.tsv').write_text(
                f'# TEXT_END\t{pg:#x}\n# DATA_OFF\t{pg:#x}\n# KEY_PAGE_OFF\t{2*pg:#x}\n# PATCH_OFF\t{3*pg:#x}\n')
            (nro / f'{stale}.gates.tsv').write_text('')
            flags = subprocess.check_output(
                [sys.executable, str(TOOLS / 'gen_embed.py'), str(rew), str(out),
                 '--text-dir', str(txt), '--nro-dir', str(nro), '--nro-manifest', str(manifest), 'main'],
                text=True).strip()
            self.assertIn('-Wl,-segprot,__TOTKmainW,rw,rw', flags)
            self.assertIn('-Wl,-segprot,__TOTKnro0W,rw,rw', flags)
            self.assertNotIn('__TOTKnro1W', flags)
            self.assertIn('-Wl,-segprot,__TOTKX,r-x,r-x', flags)
            asm = out.read_text()
            for sect in ('__TOTKX,__nro0x0', '__TOTKnro0W,__img', '__TOTKX,__nro0x1'):
                self.assertIn(f'.section {sect}', asm)
            self.assertNotIn('__nro1x0', asm)
            hdr = (root / 'ios_embed.h').read_text()
            self.assertIn('IosNroEmbed', hdr)
            self.assertIn(f'"{digest}","nro0"', hdr)
            self.assertNotIn(stale, hdr)
            self.assertIn(hashlib.sha256(b'\x50' * pg).hexdigest(), hdr)
            self.assertIn(hashlib.sha256(b'\x60' * pg + b'\x00' * pg).hexdigest(), hdr)
            self.assertIn(hashlib.sha256(b'\x70' * pg).hexdigest(), hdr)

    def test_gen_embed_nro_manifest_validation(self):
        import subprocess
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            digest = 'c' * 64
            rew, nro, txt, out, manifest, _ = self._make_nro_fixture(root, [digest])
            # --nro-dir without --nro-manifest is refused (no wildcard fallback).
            r = subprocess.run(
                [sys.executable, str(TOOLS / 'gen_embed.py'), str(rew), str(out),
                 '--text-dir', str(txt), '--nro-dir', str(nro), 'main'],
                capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn('--nro-manifest', r.stderr)
            # Missing listed artifact fails explicitly.
            (nro / f'{digest}.gates.tsv').unlink()
            r = subprocess.run(
                [sys.executable, str(TOOLS / 'gen_embed.py'), str(rew), str(out),
                 '--text-dir', str(txt), '--nro-dir', str(nro), '--nro-manifest', str(manifest), 'main'],
                capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn('missing gates.tsv', r.stderr)
            # Empty or comment-only nro.txt must fail loudly instead of emitting an empty ios_nro_embed table.
            for empty_text in ('', '# comment only\n\n'):
                empty_manifest = root / 'empty-nro.txt'
                empty_manifest.write_text(empty_text)
                r = subprocess.run(
                    [sys.executable, str(TOOLS / 'gen_embed.py'), str(rew), str(out),
                     '--text-dir', str(txt), '--nro-dir', str(nro), '--nro-manifest', str(empty_manifest), 'main'],
                    capture_output=True, text=True)
                self.assertNotEqual(r.returncode, 0)
                self.assertIn('NRO manifest is empty', r.stderr)
            # Neither --nro-dir nor --nro-manifest succeeds cleanly with an empty NRO table.
            r = subprocess.run(
                [sys.executable, str(TOOLS / 'gen_embed.py'), str(rew), str(out),
                 '--text-dir', str(txt), 'main'],
                capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertNotIn(digest, (root / 'ios_embed.h').read_text())

    def test_build_app_ios_keeps_dkb_1440p_overlay_and_skips_4k_5k(self):
        root = TOOLS.parents[3]
        sys.path.insert(0, str(root))
        import build_app  # noqa: E402
        self.assertEqual(build_app.ios_ns2_output_overlays(build_app.NS2_OUTPUT_OVERLAYS['dkb']), ('2560x1440',))
        self.assertEqual(build_app.ios_ns2_output_overlays(build_app.NS2_OUTPUT_OVERLAYS['tk2']), ())
        self.assertEqual(build_app.ios_ns2_output_overlays(('2560x1440', '3840x2160', '5120x2880')), ('2560x1440',))
        src = (root / 'build_app.py').read_text()
        block = src[src.index("    if device_app:\n        if args.native_5k:"):src.index("    for size in sizes:")]
        self.assertIn('sizes = ios_ns2_output_overlays(sizes)', block)
        self.assertNotIn('sizes = ()', block)


class BotwNs2Ios(unittest.TestCase):
    """Breath of the Wild Nintendo Switch 2 Edition (bw2, GAME_BOTW2) iOS/iPadOS support and external split AOC."""
    def test_build_ipa_and_runtime_wire_bw2_ios(self):
        build = (TOOLS / 'build_ipa.py').read_text()
        self.assertIn("'bw2'", build)
        self.assertIn("'bw2':'GAME_BOTW2'", build.replace(' ', ''))
        self.assertIn("'bw2':'botw2'", build.replace(' ', ''))
        self.assertIn("elif a.version=='bw2':", build)
        self.assertIn("if not a.image_outside:", build)
        self.assertEqual(build_ipa.url_scheme('bw2'), 'mng-bw2')
        bw2_patches = (TOOLS.parents[1] / 'runtime/bw2_patches.h').read_text()
        self.assertNotIn('#error "Breath of the Wild NS2 has no iOS build', bw2_patches)
        self.assertIn('if (getenv("TOTK_EXPORT_IOS")) return 0;', bw2_patches)
        bw2_canvas = (TOOLS.parents[1] / 'runtime/bw2_canvas.h').read_text()
        self.assertIn('#if TARGET_OS_IPHONE', bw2_canvas)
        self.assertIn('if (getenv("TOTK_EXPORT_IOS")) {', bw2_canvas)
        self.assertIn('edition_canvas_request(rw, rh);', bw2_canvas)
        aoc = (TOOLS.parents[1] / 'runtime/aoc_romfs.c').read_text()
        self.assertIn('TOTK_AOC_DATA', aoc)
        self.assertIn('open_split_image', aoc)
        self.assertIn('verify_chunks', aoc)
        self.assertIn('aoc_pread', aoc)
        main = (TOOLS.parent / 'Sources/main.m').read_text()
        self.assertIn('setenv("TOTK_AOC_DATA", aocData.fileSystemRepresentation, 1);', main)
        install = (TOOLS / 'install_device.py').read_text()
        self.assertIn("'--aoc-data'", install)
        self.assertIn('def external_aoc_packs(', install)
        self.assertIn('def push_aoc_data(', install)

    def test_external_aoc_packs_detects_outside_images_only(self):
        import install_device
        with tempfile.TemporaryDirectory() as d:
            app = Path(d) / 'TOTK.app'
            for idx, has_img in (('1', False), ('2', True), ('3', False)):
                p = app / 'GameData/aoc' / idx
                p.mkdir(parents=True)
                (p / 'runtime-index.bin').write_bytes(b'idx')
                if has_img:
                    (p / 'romfs.bin').write_bytes(b'img')
            self.assertEqual(install_device.external_aoc_packs(app), ['1', '3'])

    def test_aoc_external_single_file_proof_and_split_tail_remnant(self):
        import shutil, subprocess
        aoc_src = TOOLS.parents[1] / 'runtime/aoc_romfs.c'
        aoc = aoc_src.read_text()
        self.assertIn('static Proof proof_for(const struct stat *s, const char *sha, int is_external)', aoc)
        self.assertIn('static void verify_image_ex(Vol *v, const char *dir, int is_external)', aoc)
        self.assertIn('static int split_marker_committed(const Vol *v, const char *dir)', aoc)
        self.assertIn('static int open_vol_image(Vol *v, const char *img_dir)', aoc)
        self.assertIn('int is_external = img_dir != dir;', aoc)
        self.assertIn('verify_image_ex(v, img_dir, is_external);', aoc)
        self.assertIn('for (unsigned i = 0; i < AOC_MAX_CHUNKS && total < v->image_size; i++)', aoc)
        cc = shutil.which('cc')
        if not cc:
            return
        # Compile and execute a standalone C harness that embeds the exact proof_for, open_split_image,
        # split_marker_committed, and open_vol_image functions under TARGET_OS_IPHONE=1.
        p_start = aoc.index('typedef struct { uint64_t size, dev, ino;')
        p_end = aoc.index('\n/* The image\'s full SHA-256 once;', p_start)
        s_start = aoc.index('static int open_split_image(Vol *v, const char *dir) {')
        s_end = aoc.index('\nstatic void vol_load(Vol *v) {', s_start)
        harness = f"""
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 1
#define AOC_MAX_CHUNKS 64
typedef struct {{
    int index; uint64_t image_size; const char *image_sha, *index_sha;
    uint8_t *index_bytes; size_t index_size; uint64_t file_count, strings_offset; int image_fd; char mount[32]; int loaded;
    int chunk_fds[AOC_MAX_CHUNKS]; unsigned nchunks; uint64_t chunk_size;
}} Vol;
static jmp_buf fail_jmp;
static const char *fail_msg;
static void runtime_fail(const char *m) {{ fail_msg = m; longjmp(fail_jmp, 1); }}
static void need(int c, const char *m) {{ if (!c) runtime_fail(m); }}
{aoc[p_start:p_end]}
{aoc[s_start:s_end]}
static void close_vol(Vol *v) {{
    if (v->nchunks) {{
        for (unsigned i = 0; i < v->nchunks; i++) close(v->chunk_fds[i]);
    }} else if (v->image_fd >= 0) {{
        close(v->image_fd);
    }}
}}
int main(int argc, char **argv) {{
    assert(argc == 7);
    const char *dir_split = argv[1];
    const char *dir_coexist_committed = argv[2];
    const char *dir_coexist_stale = argv[3];
    const char *dir_mono_with_marker = argv[4];
    const char *dir_coexist_copying = argv[5];
    const char *dir_missing_p0_stray_p1 = argv[6];
    const char *sha = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    struct stat a = {{0}}, b = {{0}};
    a.st_size = 1024; a.st_dev = 7; a.st_ino = 100; a.st_mtimespec.tv_sec = 500; a.st_mtimespec.tv_nsec = 11; a.st_ctimespec.tv_sec = 500;
    b = a; b.st_ctimespec.tv_sec = 999; /* ctime-only change (app reinstall) */
    Proof p_bundle = proof_for(&a, sha, 0);
    Proof p_ext_a = proof_for(&a, sha, 1);
    Proof p_ext_b = proof_for(&b, sha, 1);
    assert(p_bundle.dev == 0 && p_bundle.ino == 0 && p_bundle.mtime_s == 0);
    assert(p_ext_a.dev == 7 && p_ext_a.ino == 100 && p_ext_a.mtime_s == 500 && p_ext_a.mtime_ns == 11 && p_ext_a.ctime_s == 0);
    assert(memcmp(&p_bundle, &p_ext_a, sizeof(Proof)) != 0); /* bundle proof cannot match external file */
    assert(memcmp(&p_ext_a, &p_ext_b, sizeof(Proof)) == 0);  /* ctime-only change keeps external proof */
    b = a; b.st_ino = 101;
    Proof p_ext_ino = proof_for(&b, sha, 1);
    assert(memcmp(&p_ext_a, &p_ext_ino, sizeof(Proof)) != 0); /* equal-sized replacement (new ino) invalidates proof */
    b = a; b.st_mtimespec.tv_sec = 501;
    Proof p_ext_mtime = proof_for(&b, sha, 1);
    assert(memcmp(&p_ext_a, &p_ext_mtime, sizeof(Proof)) != 0); /* equal-sized overwrite (new mtime) invalidates proof */

    /* open_split_image: 100 + 40 = 140 bytes, with stale romfs.bin.002 (30 bytes) left over from a larger pack */
    Vol v = {{0}}; v.image_fd = -1;
    v.image_size = 140; v.image_sha = sha;
    assert(setjmp(fail_jmp) == 0);
    assert(open_vol_image(&v, dir_split) == 1);
    assert(v.nchunks == 2 && v.chunk_size == 100);
    close_vol(&v);

    /* Coexisting stale monolithic romfs.bin + committed split parts + matching romfs.sha256 -> must prefer split */
    Vol vc = {{0}}; vc.image_fd = -1;
    vc.image_size = 140; vc.image_sha = sha;
    assert(setjmp(fail_jmp) == 0);
    assert(open_vol_image(&vc, dir_coexist_committed) == 1);
    assert(vc.nchunks == 2 && vc.chunk_size == 100);
    close_vol(&vc);

    /* Coexisting monolithic romfs.bin + split parts + mismatched SHA marker -> must NOT prefer uncommitted split */
    Vol vs = {{0}}; vs.image_fd = -1;
    vs.image_size = 140; vs.image_sha = sha;
    assert(setjmp(fail_jmp) == 0);
    assert(open_vol_image(&vs, dir_coexist_stale) == 0);
    assert(vs.nchunks == 0 && vs.image_fd >= 0);
    close_vol(&vs);

    /* Coexisting monolithic romfs.bin + split parts + copying marker -> must NOT prefer in-progress split */
    Vol vcp = {{0}}; vcp.image_fd = -1;
    vcp.image_size = 140; vcp.image_sha = sha;
    assert(setjmp(fail_jmp) == 0);
    assert(open_vol_image(&vcp, dir_coexist_copying) == 0);
    assert(vcp.nchunks == 0 && vcp.image_fd >= 0);
    close_vol(&vcp);

    /* Matching romfs.sha256 with ONLY monolithic romfs.bin (no .000) -> falls through cleanly to monolithic */
    Vol vm = {{0}}; vm.image_fd = -1;
    vm.image_size = 140; vm.image_sha = sha;
    assert(setjmp(fail_jmp) == 0);
    assert(open_vol_image(&vm, dir_mono_with_marker) == 0);
    assert(vm.nchunks == 0 && vm.image_fd >= 0);
    close_vol(&vm);

    /* Matching romfs.sha256 + missing .000 + stray .001 + stale monolithic -> must fail closed, not fall back */
    Vol vm0 = {{0}}; vm0.image_fd = -1;
    vm0.image_size = 140; vm0.image_sha = sha;
    if (setjmp(fail_jmp) == 0) {{
        open_vol_image(&vm0, dir_missing_p0_stray_p1);
        return 3;
    }}
    assert(strcmp(fail_msg, "add-on content split image missing part 0") == 0);
    close_vol(&vm0);

    /* Oversized total (100 + 40 != 130) must still fail */
    Vol v2 = {{0}}; v2.image_fd = -1;
    v2.image_size = 130; v2.image_sha = sha;
    if (setjmp(fail_jmp) == 0) {{
        open_split_image(&v2, dir_split);
        return 2;
    }}
    assert(strcmp(fail_msg, "add-on content split image size") == 0);
    close_vol(&v2);
    return 0;
}}
"""
        sha = 'a' * 64
        stale_sha = 'b' * 64
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            d_split = tmp / 'split'
            d_split.mkdir()
            (d_split / 'romfs.bin.000').write_bytes(b'0' * 100)
            (d_split / 'romfs.bin.001').write_bytes(b'1' * 40)
            (d_split / 'romfs.bin.002').write_bytes(b'2' * 30)  # leftover tail remnant

            d_cc = tmp / 'coexist_committed'
            d_cc.mkdir()
            (d_cc / 'romfs.bin').write_bytes(b'X' * 99)  # stale monolithic image
            (d_cc / 'romfs.bin.000').write_bytes(b'0' * 100)
            (d_cc / 'romfs.bin.001').write_bytes(b'1' * 40)
            (d_cc / 'romfs.sha256').write_text(sha + '\n')

            d_cs = tmp / 'coexist_stale'
            d_cs.mkdir()
            (d_cs / 'romfs.bin').write_bytes(b'M' * 140)
            (d_cs / 'romfs.bin.000').write_bytes(b'0' * 100)
            (d_cs / 'romfs.bin.001').write_bytes(b'1' * 40)
            (d_cs / 'romfs.sha256').write_text(stale_sha + '\n')

            d_cp = tmp / 'coexist_copying'
            d_cp.mkdir()
            (d_cp / 'romfs.bin').write_bytes(b'M' * 140)
            (d_cp / 'romfs.bin.000').write_bytes(b'0' * 100)
            (d_cp / 'romfs.sha256').write_text(f'copying {sha} 140 done=0\n')

            d_mm = tmp / 'mono_with_marker'
            d_mm.mkdir()
            (d_mm / 'romfs.bin').write_bytes(b'M' * 140)
            (d_mm / 'romfs.sha256').write_text(sha + '\n')

            d_m0 = tmp / 'missing_p0_stray_p1'
            d_m0.mkdir()
            (d_m0 / 'romfs.bin').write_bytes(b'M' * 140)
            (d_m0 / 'romfs.bin.001').write_bytes(b'1' * 40)
            (d_m0 / 'romfs.sha256').write_text(sha + '\n')

            src_c = tmp / 'probe.c'
            exe = tmp / 'probe'
            src_c.write_text(harness)
            res = subprocess.run([cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', str(src_c), '-o', str(exe)],
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            run = subprocess.run([str(exe), str(d_split), str(d_cc), str(d_cs), str(d_mm), str(d_cp), str(d_m0)],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_main_external_aoc_readiness_rejects_incomplete_or_stale_split(self):
        import shutil, subprocess
        main_src = (TOOLS.parent / 'Sources/main.m').read_text()
        self.assertIn('static int aoc_config_lookup(', main_src)
        self.assertIn('static int aoc_external_pack_ready(', main_src)
        cc = shutil.which('cc')
        if not cc:
            return
        h_start = main_src.index('static int aoc_config_lookup(')
        h_end = main_src.index('\n/* The game data and the startup shaders', h_start)
        harness = f"""
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
{main_src[h_start:h_end]}
int main(int argc, char **argv) {{
    assert(argc == 2);
    const char *root = argv[1];
    char cfg[4096], dir[4096];
    snprintf(cfg, sizeof cfg, "%s/aoc-config.txt", root);
    uint64_t sz = 0; char sha[65] = "";
    assert(aoc_config_lookup(cfg, "3", &sz, sha) == 1);
    assert(sz == 140 && strcmp(sha, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == 0);
    assert(aoc_config_lookup(cfg, "9", &sz, sha) == 0);
    assert(aoc_config_lookup(cfg, "../3", &sz, sha) == 0);

    int copying = 0;
    /* 1. .000-only with missing marker -> rejected */
    snprintf(dir, sizeof dir, "%s/p0_only_nomark", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 2. .000-only with matching marker -> rejected (short total) */
    snprintf(dir, sizeof dir, "%s/p0_only_marked", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 3. Complete split parts with missing marker -> rejected */
    snprintf(dir, sizeof dir, "%s/split_nomark", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 4. Complete split parts with mismatched/stale 64-char SHA -> rejected */
    snprintf(dir, sizeof dir, "%s/split_stale_sha", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 5. In-progress copying marker -> rejected with copying=1 */
    snprintf(dir, sizeof dir, "%s/split_copying", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 1);

    /* 6. Wrong total size (oversized last chunk) -> rejected */
    snprintf(dir, sizeof dir, "%s/split_oversized", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 7. Truncated interior chunk (80 + 40 + 20 == 140 but chunk 1 < chunk 0) -> rejected */
    snprintf(dir, sizeof dir, "%s/split_trunc_interior", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 8. Complete committed split (100 + 40) with leftover .002 tail remnant -> accepted */
    snprintf(dir, sizeof dir, "%s/split_ok_remnant", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 1 && copying == 0);

    /* 9. Stale monolithic (140) + matching marker + incomplete .000 -> rejected (does not bypass incomplete split) */
    snprintf(dir, sizeof dir, "%s/mono_plus_incomplete_split", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 10. Monolithic romfs.bin of exact size with no marker -> accepted */
    snprintf(dir, sizeof dir, "%s/mono_ok", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 1 && copying == 0);

    /* 11. Monolithic romfs.bin of wrong size -> rejected */
    snprintf(dir, sizeof dir, "%s/mono_wrong_size", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 12. Monolithic romfs.bin of exact size with empty/corrupt marker -> rejected */
    snprintf(dir, sizeof dir, "%s/mono_empty_mark", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);

    /* 13. Matching marker + missing .000 + stray .001 + equal-length stale monolithic -> rejected */
    snprintf(dir, sizeof dir, "%s/mono_plus_stray_p1_no_p0", root);
    assert(aoc_external_pack_ready(dir, sz, sha, &copying) == 0 && copying == 0);
    return 0;
}}
"""
        sha = 'a' * 64
        stale_sha = 'b' * 64
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / 'aoc-config.txt').write_text(
                f'AOC_PRESENT_MASK 4\nAOC3_IMAGE_SIZE 140\nAOC3_IMAGE_SHA256 {sha}\n'
            )
            def mk(name, files):
                p = root / name
                p.mkdir()
                for k, v in files.items():
                    (p / k).write_bytes(v.encode() if isinstance(v, str) else v)

            mk('p0_only_nomark', {'romfs.bin.000': b'0' * 100})
            mk('p0_only_marked', {'romfs.bin.000': b'0' * 100, 'romfs.sha256': sha + '\n'})
            mk('split_nomark', {'romfs.bin.000': b'0' * 100, 'romfs.bin.001': b'1' * 40})
            mk('split_stale_sha', {'romfs.bin.000': b'0' * 100, 'romfs.bin.001': b'1' * 40, 'romfs.sha256': stale_sha + '\n'})
            mk('split_copying', {'romfs.bin.000': b'0' * 100, 'romfs.bin.001': b'1' * 40, 'romfs.sha256': f'copying {sha} 140 done=0\n'})
            mk('split_oversized', {'romfs.bin.000': b'0' * 100, 'romfs.bin.001': b'1' * 50, 'romfs.sha256': sha + '\n'})
            mk('split_trunc_interior', {'romfs.bin.000': b'0' * 80, 'romfs.bin.001': b'1' * 40, 'romfs.bin.002': b'2' * 20, 'romfs.sha256': sha + '\n'})
            mk('split_ok_remnant', {'romfs.bin.000': b'0' * 100, 'romfs.bin.001': b'1' * 40, 'romfs.bin.002': b'2' * 30, 'romfs.sha256': sha + '\n'})
            mk('mono_plus_incomplete_split', {'romfs.bin': b'M' * 140, 'romfs.bin.000': b'0' * 100, 'romfs.sha256': sha + '\n'})
            mk('mono_ok', {'romfs.bin': b'M' * 140})
            mk('mono_wrong_size', {'romfs.bin': b'M' * 139})
            mk('mono_empty_mark', {'romfs.bin': b'M' * 140, 'romfs.sha256': ''})
            mk('mono_plus_stray_p1_no_p0', {'romfs.bin': b'M' * 140, 'romfs.bin.001': b'1' * 40, 'romfs.sha256': sha + '\n'})

            src_c = root / 'probe_main.c'
            exe = root / 'probe_main'
            src_c.write_text(harness)
            res = subprocess.run([cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', str(src_c), '-o', str(exe)],
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            run = subprocess.run([str(exe), str(root)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_push_split_image_package_swap_interrupted_resume_does_not_keep_old_parts(self):
        import contextlib, hashlib, io, json, subprocess
        from unittest import mock
        old_payload = b'AAAA' + b'BBBB' + b'CC'
        new_payload = b'1111' + b'2222' + b'33'
        old_sha = hashlib.sha256(old_payload).hexdigest()
        new_sha = hashlib.sha256(new_payload).hexdigest()
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            image = folder / 'romfs.bin'
            image.write_bytes(new_payload)
            (folder / 'index.json').write_text(json.dumps({'romfs_sha256': new_sha}))
            remote = {
                'romfs.bin.000': old_payload[0:4],
                'romfs.bin.001': old_payload[4:8],
                'romfs.bin.002': old_payload[8:10],
                'romfs.sha256': (old_sha + '\n').encode(),
            }
            fail_on = {'target': 'romfs.bin.001'}
            writes = []

            def fake_copy(cmd, **kwargs):
                direction = cmd[cmd.index('copy') + 1]
                src = cmd[cmd.index('--source') + 1]
                dst = cmd[cmd.index('--destination') + 1]
                if direction == 'from':
                    Path(dst).write_bytes(remote[Path(src).name])
                    return subprocess.CompletedProcess(cmd, 0, stdout=b'', stderr=b'')
                name = Path(dst).name
                if fail_on['target'] == name:
                    return subprocess.CompletedProcess(cmd, 1, stdout='', stderr='cable unplugged')
                data = Path(src).read_bytes()
                writes.append((name, data))
                remote[name] = data
                return subprocess.CompletedProcess(cmd, 0, stdout='', stderr='')

            with mock.patch.object(install_device, 'PART', 4), \
                 mock.patch.object(install_device.time, 'sleep', lambda _s: None), \
                 mock.patch.object(install_device, 'device_files',
                                   side_effect=lambda *a: {k: len(v) for k, v in remote.items()}), \
                 mock.patch.object(install_device.subprocess, 'run', side_effect=fake_copy):
                # Attempt 1: starts swapping old_sha -> new_sha, writes part 000, fails on part 001.
                with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit):
                    install_device.push_game_data('mock-dev', 'mock.bundle', image)
                self.assertEqual(remote['romfs.sha256'], f'copying {new_sha} 10 done=0\n'.encode())
                self.assertEqual(remote['romfs.bin.000'], b'1111')
                self.assertEqual(remote['romfs.bin.001'], b'BBBB')  # still old equal-sized bytes
                self.assertEqual(remote['romfs.bin.002'], b'CC')    # still old equal-sized bytes

                # Attempt 2: resumes — must skip only part 000 and overwrite old parts 001 and 002.
                writes.clear()
                fail_on['target'] = None
                with contextlib.redirect_stdout(io.StringIO()):
                    install_device.push_game_data('mock-dev', 'mock.bundle', image)
                written_parts = [name for name, _ in writes if name.startswith('romfs.bin.')]
                self.assertEqual(written_parts, ['romfs.bin.001', 'romfs.bin.002'])
                self.assertEqual(remote['romfs.bin.000'] + remote['romfs.bin.001'] + remote['romfs.bin.002'], new_payload)
                self.assertEqual(remote['romfs.sha256'], (new_sha + '\n').encode())

                # Edge case: legacy untracked copying markers (without done=) must re-copy all 3 parts safely.
                for legacy in (f'copying {new_sha} 10\n', f'copying {new_sha}\n'):
                    remote['romfs.bin.000'] = old_payload[0:4]
                    remote['romfs.bin.001'] = old_payload[4:8]
                    remote['romfs.bin.002'] = old_payload[8:10]
                    remote['romfs.sha256'] = legacy.encode()
                    writes.clear()
                    with contextlib.redirect_stdout(io.StringIO()):
                        install_device.push_game_data('mock-dev', 'mock.bundle', image)
                    written_parts = [name for name, _ in writes if name.startswith('romfs.bin.')]
                    self.assertEqual(written_parts, ['romfs.bin.000', 'romfs.bin.001', 'romfs.bin.002'])
                    self.assertEqual(remote['romfs.bin.000'] + remote['romfs.bin.001'] + remote['romfs.bin.002'], new_payload)
                    self.assertEqual(remote['romfs.sha256'], (new_sha + '\n').encode())

                # Edge case: interrupted BEFORE part 000 finishes (done= empty) must re-copy all 3 parts.
                remote['romfs.bin.000'] = old_payload[0:4]
                remote['romfs.bin.001'] = old_payload[4:8]
                remote['romfs.bin.002'] = old_payload[8:10]
                remote['romfs.sha256'] = f'copying {new_sha} 10 done=\n'.encode()
                writes.clear()
                with contextlib.redirect_stdout(io.StringIO()):
                    install_device.push_game_data('mock-dev', 'mock.bundle', image)
                written_parts = [name for name, _ in writes if name.startswith('romfs.bin.')]
                self.assertEqual(written_parts, ['romfs.bin.000', 'romfs.bin.001', 'romfs.bin.002'])
                self.assertEqual(remote['romfs.bin.000'] + remote['romfs.bin.001'] + remote['romfs.bin.002'], new_payload)
                self.assertEqual(remote['romfs.sha256'], (new_sha + '\n').encode())

if __name__ == '__main__':
    unittest.main()
