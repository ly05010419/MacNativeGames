"""Ocarina of Time on the iPhone / iPad (user 2026-11-09): the phone offers the Mac's resolution entries 0-3 and starts at the
lowest, 720p from 480p. Only OOT's iOS copy changes; the Mac's settings and its own run of the game patches stay as they are."""
import importlib.util
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / 'games/oot/ios'
TOOLS = IOS / 'tools'
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define, game_text  # noqa: E402  a file as a game compiles it (unification)
spec = importlib.util.spec_from_file_location('oot_build_ipa_picture', TOOLS / 'build_ipa.py')
build_ipa = importlib.util.module_from_spec(spec)
# build_ipa.py imports compile_seed by name: load this game's copy, not one another game's tests imported first,
# and leave sys.modules as it was for them.
_shared = sys.modules.pop('compile_seed', None)
try:
    spec.loader.exec_module(build_ipa)
finally:
    sys.modules.pop('compile_seed', None)
    if _shared is not None:
        sys.modules['compile_seed'] = _shared

HARNESS = r'''
#include "settings_map.h"
#include <stdio.h>
#include <string.h>
int main(void) {
    static const struct { const char *pick, *tier, *scale, *drawable; } cases[] = {
        {"0", "2", "0.6667", "720"}, {"1", "2", "1", "720"}, {"2", "0", "0.6667", "1080"}, {"3", "0", "1", "1080"}};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        oot_picture p;
        if (!oot_picture_build(cases[i].pick, &p)) { printf("rejected %s\n", cases[i].pick); return 1; }
        if (strcmp(p.tier, cases[i].tier) || strcmp(p.scale, cases[i].scale) || strcmp(p.drawable, cases[i].drawable)) {
            printf("%s -> tier %s, scale %s, drawable %s\n", cases[i].pick, p.tier, p.scale, p.drawable);
            return 1;
        }
    }
    static const char *bad[] = {"", "4", "9", "01", "a", "-1"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        oot_picture p;
        if (oot_picture_build(bad[i], &p)) { printf("accepted \"%s\"\n", bad[i]); return 1; }
    }
    oot_picture p;
    if (oot_picture_build(NULL, &p)) { puts("accepted NULL"); return 1; }
    puts("oot picture ok");
    return 0;
}
'''


class OOTPhonePicture(unittest.TestCase):
    def test_pick_to_canvas_tier_scale_and_rows(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            source, exe = Path(tmp) / 'harness.c', Path(tmp) / 'harness'
            source.write_text(HARNESS)
            build = subprocess.run([compiler, *game_define('oot'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(IOS / 'Sources'),
                                    str(source), str(IOS / 'Sources/settings_map.c'), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('oot picture ok', run.stdout)

    def test_pane_offers_the_macs_entries(self):
        root = plistlib.loads((IOS / 'Settings.bundle/Root.plist').read_bytes())
        rows = {s['Key']: s for s in build_ipa.oot_pane(root)['PreferenceSpecifiers'] if 'Key' in s}
        row = rows['OOT_RESOLUTION']
        self.assertEqual(row['Type'], 'PSMultiValueSpecifier')
        self.assertEqual(row['Values'], ['0', '1', '2', '3'])
        self.assertEqual(row['DefaultValue'], '0')
        self.assertTrue(row['Titles'][0].startswith('720p（480p 放大，默认）'))
        for gone in ('TOTK_DOCKED', 'TOTK_DOCKED_SCENE', 'TOTK_OUTPUT_RES'):
            self.assertNotIn(gone, rows)

    def test_its_entries_are_the_macs_numbers_0_to_3(self):
        # The Mac picks the 3D's size and what it is upscaled to in two rows since 2026-12-27 (oot_upscale.h); the phone keeps
        # the pairs, whose numbers graphics-canvas.txt still has on the Mac: {render, canvas} in oot_up_renders.
        header = (ROOT / 'games/oot/runtime/oot_upscale.h').read_text(encoding='utf-8')
        self.assertIn('pairs[] = {{0,1},{1,1},{1,2},{2,2},', header)
        self.assertIn('oot_up_renders[] = {{854,480,0},{1280,720,1},{1920,1080,3},', header)
        start = game_text(IOS / 'Sources/start_screen.m')
        for label in ('720p（480p 放大', '720p（原生', '1080p（720p 放大', '1080p（原生）'):
            self.assertIn(label, start)
        self.assertIn('OOT_RESOLUTION', start)

    def test_phone_reads_the_pick(self):
        main = (IOS / 'Sources/main.m').read_text()   # the #ifdef GAME_OOT block itself
        start = main.index('#ifdef GAME_OOT', main.index('static void apply_display_settings'))
        block = main[start:main.index('#endif', start)]
        self.assertIn('OOT_RESOLUTION', block)
        self.assertIn('oot_picture_build', block)
        self.assertIn('@"0"', block)

    def test_mac_run_unchanged_export_and_ios_write_the_scale(self):
        patches = game_text(ROOT / 'games/oot/runtime/game_patches_ns2.c')
        fixed = patches[patches.index('static void patch_oot_fixed_res'):]
        fixed = fixed[:fixed.index('\n}\n')]
        self.assertIn('if (getenv("TOTK_EXPORT_IOS")) return;', fixed)   # the Mac's own patch is as it was
        self.assertIn('if (getenv("TOTK_EXPORT_IOS")) export_oot_fixed_res_ios(m);', patches)
        self.assertIn('oot_ios_fixed_res(m);', patches)


class OOTUnifiedShell(unittest.TestCase):
    """Ocarina of Time shares games/totk/ios/ through symlinks and inherits g_wait_for_data, controls.txt,
    the start screen's Advanced button + 5-level performance HUD, Photos read/write permission and overlay autoresizing."""

    def test_oot_ios_uses_shared_totk_shell_symlinks(self):
        totk_ios = ROOT / 'games/totk/ios'
        for rel in (
            'project.yml',
            'Settings.bundle/Root.plist',
            'Sources/Info.plist',
            'Sources/TOTK.entitlements',
            'Sources/advanced_view.h',
            'Sources/advanced_view.m',
            'Sources/main.m',
            'Sources/picture_profile.c',
            'Sources/picture_profile.h',
            'Sources/picture_settings.h',
            'Sources/picture_settings.m',
            'Sources/port_features.h',
            'Sources/settings_map.c',
            'Sources/settings_map.h',
            'Sources/start_screen.h',
            'Sources/start_screen.m',
            'Sources/touch_pad.m',
            'Sources/de.lproj/InfoPlist.strings',
            'Sources/zh-Hans.lproj/InfoPlist.strings',
            'Sources/zh-Hant.lproj/InfoPlist.strings',
            'tools/build_deps.py',
            'tools/build_ipa.py',
            'tools/compile_seed.py',
            'tools/device_pipelines.py',
            'tools/fill_shaders.py',
            'tools/gen_embed.py',
            'tools/install_device.py',
            'tools/settings_fr.json',
        ):
            link = IOS / rel
            self.assertTrue(link.is_symlink(), f'{rel} must symlink to games/totk/ios')
            self.assertEqual(link.resolve(), (totk_ios / rel).resolve(), rel)
        self.assertTrue((TOOLS / 'session_result.py').is_file() and not (TOOLS / 'session_result.py').is_symlink())

    def test_wait_for_data_controls_and_advanced_hud_wired_for_oot(self):
        main = game_text(IOS / 'Sources/main.m')
        self.assertIn('static BOOL g_wait_for_data;', main)
        self.assertIn('if (g_wait_for_data) [self waitForGameData];', main)
        self.assertIn('setenv("TOTK_CONTROLS",[docs stringByAppendingPathComponent:@"controls.txt"].fileSystemRepresentation,0);', main)
        start = game_text(IOS / 'Sources/start_screen.m')
        self.assertIn('_hasOotResolution', start)
        self.assertIn('@selector(openAdvanced)', start)
        self.assertIn('_hasOotResolution ? @[_picture, _fps, _advanced, _start]', start)
        adv = game_text(IOS / 'Sources/advanced_view.m')
        self.assertIn('HUD_MODE_OFF, HUD_MODE_BARE, HUD_MODE_MINIMAL, HUD_MODE_ALL, HUD_MODE_FULL', adv)
        self.assertIn('fps_overlay_set_hud_mode(mode);', adv)
        self.assertIn('forKey:@"TOTK_HUD_MODE"', adv)
        self.assertNotIn('totk_save_custom_picture', adv, 'OOT Advanced view exposes HUD overlay without dead Zelda profile rows')
        root = plistlib.loads((IOS / 'Settings.bundle/Root.plist').read_bytes())
        rows = {s['Key']: s for s in build_ipa.oot_pane(root)['PreferenceSpecifiers'] if 'Key' in s}
        self.assertIn('TOTK_HUD_MODE', rows)
        self.assertEqual(rows['TOTK_HUD_MODE']['Values'], ['0', '4', '2', '1', '3'])

    def test_photos_readwrite_autoresizing_and_close_hook(self):
        frontend = (ROOT / 'games/oot/runtime/frontend_ios.m').read_text()
        self.assertIn('PHAccessLevelReadWrite', frontend)
        self.assertIn('bootStage.autoresizingMask=centred;bootDetail.autoresizingMask=centred;', frontend)
        self.assertIn('bootProgress.autoresizingMask=', frontend)
        self.assertIn('void runtime_front_request_close(void){', frontend)
        self.assertIn('runtime_cloud_save_quit();mng__exit(0,"exit-close"', frontend)
        project = (IOS / 'project.yml').read_text()
        self.assertIn('NSPhotoLibraryUsageDescription:', project)

    def test_input_vr_debug_flags_stay_mac_only(self):
        src = (ROOT / 'games/oot/runtime/input.c').read_text()
        guard = src.index('#if defined(GAME_OOT) && !(defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)', src.index('static int input_game_flag'))
        end = src.index('#endif', guard)
        self.assertIn('runtime_oot_vr_debug', src[guard:end])
        self.assertNotIn('runtime_oot_vr_debug', src[end:])

    def test_clone_uses_clonefile_handles_overwrite_samefile_and_fallback(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / 'a.metal'
            dst = root / 'sub/b.metal'
            src.write_bytes(b'shader-v1')
            build_ipa.clone(src, dst)
            self.assertEqual(dst.read_bytes(), b'shader-v1')
            # Overwriting an existing destination succeeds atomically even when clonefile would return EEXIST
            src.write_bytes(b'shader-v2')
            build_ipa.clone(src, dst)
            self.assertEqual(dst.read_bytes(), b'shader-v2')
            # Cloning onto itself is a safe no-op
            build_ipa.clone(src, src)
            self.assertEqual(src.read_bytes(), b'shader-v2')
            # Fallback to shutil.copy2 when clonefile fails (e.g. EXDEV / ENOTSUP)
            old = build_ipa._CLONEFILE
            build_ipa._CLONEFILE = lambda s, d, f: -1
            try:
                src.write_bytes(b'shader-v3')
                build_ipa.clone(src, dst)
                self.assertEqual(dst.read_bytes(), b'shader-v3')
            finally:
                build_ipa._CLONEFILE = old

    def test_build_ipa_isolates_oot_macros_and_dav1d(self):
        ipa = (TOOLS / 'build_ipa.py').read_text()
        self.assertIn("if a.version=='oot': project=project.replace(' -DGAME_TOTK_RT=1','')", ipa)
        self.assertIn("'oot':'GAME_OOT'", ipa)
        self.assertIn("*(['--dav1d'] if a.version=='oot' else [])", ipa)
        self.assertIn("('libopus.a','libvpx.a','libdav1d.a') if a.version=='oot' else ('libopus.a','libvpx.a')", ipa)
        deps = (TOOLS / 'build_deps.py').read_text()
        self.assertIn("dav1d_opt = '--dav1d' in sys.argv", deps)

    def test_sync_tree_copies_symlinked_oot_ios_and_launcher_excludes_it(self):
        spec_build = importlib.util.spec_from_file_location('oot_build_sync_check', ROOT / 'games/oot/build.py')
        oot_build = importlib.util.module_from_spec(spec_build)
        spec_build.loader.exec_module(oot_build)
        with tempfile.TemporaryDirectory() as tmp:
            dst = Path(tmp) / 'oot-ios'
            oot_build.sync_tree(IOS, dst)
            for rel in ('project.yml', 'Settings.bundle/Root.plist', 'Sources/main.m', 'Sources/advanced_view.m',
                        'tools/build_ipa.py', 'tools/build_deps.py', 'tools/session_result.py'):
                copied = dst / rel
                self.assertTrue(copied.is_file(), rel)
                self.assertFalse(copied.is_symlink(), f'sync_tree should dereference {rel}')
        sys.path.insert(0, str(ROOT))
        from tools import launcher_source
        self.assertIn(':(exclude,glob)games/*/ios/**', launcher_source.pathspecs())


class FillShadersResolution(unittest.TestCase):
    """fill_shaders.py resolves each game's shader list, translator fallback, chain and default bundle ID accurately
    from both games/oot/ios/tools/ (symlink) and games/totk/ios/tools/, and refuses cross-game access in a work tree."""

    def _load(self, name, path):
        spec = importlib.util.spec_from_file_location(name, path)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod

    def test_shader_lists_resolve_per_game_from_both_entries(self):
        oot_fs = self._load('oot_fill_shaders_test', TOOLS / 'fill_shaders.py')
        totk_fs = self._load('totk_fill_shaders_test', ROOT / 'games/totk/ios/tools/fill_shaders.py')
        for mod in (oot_fs, totk_fs):
            for g in ('totk', 'botw', 'oot'):
                want = (ROOT / 'games' / g / 'assets/shader_list.tsv').resolve()
                self.assertEqual(mod.SHADER_LISTS[g].resolve(), want, (mod.__name__, g))
                self.assertEqual(mod.shader_list_for(g).resolve(), want, (mod.__name__, g))
            self.assertTrue(mod.chain('oot').startswith('oot-native-'))
            self.assertTrue(mod.chain('totk').startswith('totk-native-'))

    def test_single_game_work_tree_refuses_cross_game_shader_list(self):
        oot_fs = self._load('oot_fill_shaders_work_test', TOOLS / 'fill_shaders.py')
        with tempfile.TemporaryDirectory() as tmp:
            oot_tree = Path(tmp) / 'oot'
            (oot_tree / 'assets').mkdir(parents=True)
            oot_list = oot_tree / 'assets/shader_list.tsv'
            oot_list.write_text('# oot\n')
            self.assertEqual(oot_fs.shader_list_for('oot', root=oot_tree), oot_list)
            for other in ('totk', 'botw'):
                with self.assertRaisesRegex(RuntimeError, f'cannot use --game {other}'):
                    oot_fs.shader_list_for(other, root=oot_tree)

    def test_default_bundle_id_and_game_resolution(self):
        oot_fs = self._load('oot_fill_shaders_bid_test', TOOLS / 'fill_shaders.py')
        totk_fs = self._load('totk_fill_shaders_bid_test', ROOT / 'games/totk/ios/tools/fill_shaders.py')
        # OOT entry defaults to oot and org.macnativegames.oot
        self.assertEqual(oot_fs.resolve_target(None, None), ('oot', 'org.macnativegames.oot'))
        self.assertEqual(oot_fs.resolve_target('totk', None), ('totk', 'org.macnativegames.totk'))
        self.assertEqual(oot_fs.resolve_target('botw', None), ('botw', 'org.macnativegames.botw'))
        self.assertEqual(oot_fs.resolve_target(None, 'org.macnativegames.totk.TEAM'), ('totk', 'org.macnativegames.totk.TEAM'))
        # TOTK entry defaults to totk, and honours --game oot / botw without keeping totk's bundle ID
        self.assertEqual(totk_fs.resolve_target(None, None), ('totk', 'org.macnativegames.totk'))
        self.assertEqual(totk_fs.resolve_target('oot', None), ('oot', 'org.macnativegames.oot'))
        self.assertEqual(totk_fs.resolve_target('botw', None), ('botw', 'org.macnativegames.botw'))
        self.assertEqual(totk_fs.resolve_target(None, 'org.macnativegames.oot.TEAM'), ('oot', 'org.macnativegames.oot.TEAM'))
        self.assertEqual(totk_fs.resolve_target(None, 'org.macnativegames.botw.TEAM'), ('botw', 'org.macnativegames.botw.TEAM'))

    def test_translator_fallback_never_crosses_games(self):
        oot_fs = self._load('oot_fill_shaders_xlate_test', TOOLS / 'fill_shaders.py')
        totk_fs = self._load('totk_fill_shaders_xlate_test', ROOT / 'games/totk/ios/tools/fill_shaders.py')
        with tempfile.TemporaryDirectory() as tmp:
            empty_tree = Path(tmp) / 'empty'
            empty_tree.mkdir()
            self.assertEqual(oot_fs.translator_service(empty_tree, game='totk').parents[2].resolve(),
                             (ROOT / 'games/totk').resolve())
            self.assertEqual(totk_fs.translator_service(empty_tree, game='oot').parents[2].resolve(),
                             (ROOT / 'games/oot').resolve())
            # Single-game work tree with no sibling: cross-game lookup must fail instead of picking TOTK's binary
            only_oot = Path(tmp) / 'work/oot'
            only_oot.mkdir(parents=True)
            old = oot_fs.TOTK
            oot_fs.TOTK = only_oot
            try:
                with self.assertRaisesRegex(RuntimeError, 'missing shader translator'):
                    oot_fs.translator_service(empty_tree, game='totk')
            finally:
                oot_fs.TOTK = old


if __name__ == '__main__':
    unittest.main()
