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
from game_build import game_define, game_text, game_view  # noqa: E402  a file as a game compiles it (unification)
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
            'Sources/oot_ingame_panel.h',
            'Sources/oot_ingame_panel.m',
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


DECOUPLED_HARNESS = r'''
#include "settings_map.h"
#include <stdio.h>
#include <string.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); return 1; } } while (0)

int main(void) {
    static const struct {
        const char *render, *upscale;
        int docked, aspect169;
        const char *clamped, *op, *tier, *out_size, *scale, *drawable, *aspect;
        unsigned rh, cw, ch;
        const char *legacy;
    } cases[] = {
        /* 480p: never native (off/720/invalid clamp to 720) */
        {"480", "off",   0, 0, "720",  "handheld", "2", "1280x720",  "0.6667", "720",  "fill", 480,  1280, 720,  "0"},
        {"480", "720",   0, 0, "720",  "handheld", "2", "1280x720",  "0.6667", "720",  "fill", 480,  1280, 720,  "0"},
        {"480", "1080",  1, 0, "1080", "docked",   "0", "1920x1080", "0.4445", "1080", "fill", 480,  1920, 1080, NULL},
        {"480", "1440",  1, 1, "1440", "docked",   "0", "2560x1440", "0.3334", "1440", "0",    480,  2560, 1440, NULL},
        /* 720p: off/720 clamp to off; 1080/1440 upscale */
        {"720", "off",   0, 0, "off",  "handheld", "2", "1280x720",  "1",      "720",  "fill", 720,  1280, 720,  "1"},
        {"720", "720",   0, 1, "off",  "handheld", "2", "1280x720",  "1",      "720",  "0",    720,  1280, 720,  "1"},
        {"720", "1080",  0, 0, "1080", "handheld", "0", "1920x1080", "0.6667", "1080", "fill", 720,  1920, 1080, "2"},
        {"720", "1440",  1, 0, "1440", "docked",   "0", "2560x1440", "0.5",    "1440", "fill", 720,  2560, 1440, NULL},
        /* 1080p: off/720/1080 clamp to off; 1440 upscales at 0.75 */
        {"1080", "off",  0, 0, "off",  "handheld", "0", "1920x1080", "1",      "1080", "fill", 1080, 1920, 1080, "3"},
        {"1080", "720",  1, 1, "off",  "docked",   "0", "1920x1080", "1",      "1080", "0",    1080, 1920, 1080, "3"},
        {"1080", "1080", 0, 0, "off",  "handheld", "0", "1920x1080", "1",      "1080", "fill", 1080, 1920, 1080, "3"},
        {"1080", "1440", 1, 0, "1440", "docked",   "0", "2560x1440", "0.75",   "1440", "fill", 1080, 2560, 1440, NULL},
        /* 1440p: capped at 1440p (iOS 305 MiB RT pool), every target clamps to off */
        {"1440", "off",  1, 0, "off",  "docked",   "0", "2560x1440", "1",      "1440", "fill", 1440, 2560, 1440, NULL},
        {"1440", "720",  0, 1, "off",  "handheld", "0", "2560x1440", "1",      "1440", "0",    1440, 2560, 1440, NULL},
        {"1440", "1080", 1, 1, "off",  "docked",   "0", "2560x1440", "1",      "1440", "0",    1440, 2560, 1440, NULL},
        {"1440", "1440", 0, 0, "off",  "handheld", "0", "2560x1440", "1",      "1440", "fill", 1440, 2560, 1440, NULL},
        /* invalid / NULL fallback -> 480p -> 720p */
        {NULL,   NULL,   0, 0, "720",  "handheld", "2", "1280x720",  "0.6667", "720",  "fill", 480,  1280, 720,  "0"},
        {"2160", "2160", 1, 1, "720",  "docked",   "2", "1280x720",  "0.6667", "720",  "0",    480,  1280, 720,  "0"},
    };
    CHECK(!oot_ios_picture_env_build("720", "1080", 0, 0, NULL));
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        const char *cl = oot_ios_upscale_clamp(cases[i].render, cases[i].upscale);
        CHECK(!strcmp(cl, cases[i].clamped));
        oot_ios_picture_env env;
        CHECK(oot_ios_picture_env_build(cases[i].render, cases[i].upscale, cases[i].docked, cases[i].aspect169, &env));
        CHECK(!strcmp(env.operation, cases[i].op));
        CHECK(!strcmp(env.tier, cases[i].tier));
        CHECK(!strcmp(env.output_size, cases[i].out_size));
        CHECK(!strcmp(env.scale, cases[i].scale));
        CHECK(!strcmp(env.drawable, cases[i].drawable));
        CHECK(!strcmp(env.aspect, cases[i].aspect));
        CHECK(env.render_h == cases[i].rh && env.canvas_w == cases[i].cw && env.canvas_h == cases[i].ch);
        const char *rev = oot_ios_decoupled_to_legacy_resolution(cases[i].render, cases[i].upscale);
        if (cases[i].legacy) CHECK(rev && !strcmp(rev, cases[i].legacy));
        else CHECK(rev == NULL);
    }
    /* Legacy 0..3 bidirectional mapping */
    static const struct { const char *pick, *r, *u; } legacy[] = {
        {"0", "480", "720"}, {"1", "720", "off"}, {"2", "720", "1080"}, {"3", "1080", "off"},
    };
    for (unsigned i = 0; i < 4; i++) {
        const char *r = NULL, *u = NULL;
        CHECK(oot_ios_legacy_resolution_to_decoupled(legacy[i].pick, &r, &u));
        CHECK(!strcmp(r, legacy[i].r) && !strcmp(u, legacy[i].u));
        const char *back = oot_ios_decoupled_to_legacy_resolution(r, u);
        CHECK(back && !strcmp(back, legacy[i].pick));
    }
    CHECK(!oot_ios_legacy_resolution_to_decoupled(NULL, NULL, NULL));
    CHECK(!oot_ios_legacy_resolution_to_decoupled("4", NULL, NULL));
    CHECK(!oot_ios_legacy_resolution_to_decoupled("", NULL, NULL));
    puts("decoupled ok");
    return 0;
}
'''

WX_EXPORT_HARNESS = r'''
#include "game_patches.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "EXPORT FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

void *g_vr_headlook;
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "unexpected runtime_fail: %s\n", message); exit(2); }
int runtime_handheld_mode(void) { return 1; }
void dm_gfx_set_flag(const char *name, int value) { (void)name; (void)value; }
void runtime_operation_mode_report(int docked) { (void)docked; }
int runtime_operation_mode_docked(void) { return 0; }
int runtime_oot_touchpad_active(void) { return 0; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }

int main(int argc, char **argv) {
    /* Synthetic OOT main module layout matching update 131072 site offsets & text padding */
    const uint64_t text_end = 0x3c461d0, ro_off = 0x3c47000, file_size = 0x4ea0000, page = 0x4ea0000, map_size = page + 0x4000;
    uint8_t *base = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED);
    uint32_t w;
    w = 0x360041e8u; memcpy(base + 0x805bd0, &w, 4);
    w = 0x52a7f009u; memcpy(base + 0x806420, &w, 4);
    w = 0xbd414260u; memcpy(base + 0x4c5334, &w, 4);
    w = 0xd3609c08u; memcpy(base + 0x31d3ee4, &w, 4);
    w = 0x290227e8u; memcpy(base + 0x6505fc, &w, 4);
    static const uint32_t input_ctx[] = {
        0xbd42ca60u,0x52a84e08u,0x910be260u,0x1e270101u,0xf0008f88u,
        0x913f2108u,0x5e21d800u,0x1e201820u,0xbd000100u
    };
    static const uint32_t logic_ctx[] = {
        0xbd42caa0u,0xf9400114u,0x39493ea8u,0xb94d3a69u,0x5e21d800u,
        0x7200011fu,0x52a84e08u,0x1e270101u,0x9134e268u,0xb82a1108u,
        0x1e220c21u,0x1e201828u
    };
    static const uint32_t water_ctx[] = {
        0xb9404e68u,0x1e380009u,0xf00261dbu,0xd0026238u,0xf946b37bu,
        0xf9455718u,0x1b097d08u,0xb90037e8u,0x7100051fu,0x5400f94bu
    };
    static const uint32_t phys_ctx[] = {
        0x1f010800u,0x1e380001u,0xb902c801u,0xf9404508u,0xd63f0100u
    };
    memcpy(base + 0x3b4eadc, input_ctx, sizeof input_ctx);
    memcpy(base + 0x6e6c98, logic_ctx, sizeof logic_ctx);
    memcpy(base + 0x475f4, water_ctx, sizeof water_ctx);
    memcpy(base + 0x38aebf4 - 4, phys_ctx, sizeof phys_ctx);
    memcpy(base + 0x38afd20 - 4, phys_ctx, sizeof phys_ctx);

    Module m = {0};
    m.name = "main"; m.base = base; m.size = map_size; m.file_size = file_size;
    m.text_end = text_end; m.ro_off = ro_off; m.patch_off = file_size;

    setenv("TOTK_EXPORT_IOS", "1", 1);
    setenv("TOTK_EXCL_ACQUIRE", "0", 1);
    runtime_game_patches(&m);

    const uint64_t pad = (text_end + 15) & ~15ULL;
    const uint64_t stubs[] = {pad + 248 + 8, pad + 248 + 8 + 16, pad + 248 + 8 + 16 + 24, pad + 248 + 8 + 16 + 24 + 48};
    const uint64_t sites[] = {0x806420, 0x4c5334, 0x31d3ee4, 0x6505fc};
    const unsigned lens[]  = {3, 6, 12, 7};

    /* Fixed-res disabled branch at 0x805bd0 -> 0x80640c */
    memcpy(&w, base + 0x805bd0, 4);
    CHECK(w == (0x14000000u | (uint32_t)((0x80640c - 0x805bd0) / 4)));

    /* All 4 veneer sites branch to their exact stubs and stubs are populated with expected instruction counts */
    for (unsigned i = 0; i < 4; i++) {
        memcpy(&w, base + sites[i], 4);
        int64_t d = ((int64_t)stubs[i] - (int64_t)sites[i]) / 4;
        uint32_t want_b = 0x14000000u | ((uint32_t)d & 0x03ffffffu);
        CHECK(w == want_b);
        for (unsigned k = 0; k < lens[i]; k++) {
            uint32_t insn = 0;
            memcpy(&insn, base + stubs[i] + k * 4, 4);
            CHECK(insn != 0);
        }
        /* Last instruction of each stub branches back to site + 4 */
        uint32_t ret = 0;
        memcpy(&ret, base + stubs[i] + (lens[i] - 1) * 4, 4);
        int64_t rd = ((int64_t)(sites[i] + 4) - (int64_t)(stubs[i] + (lens[i] - 1) * 4)) / 4;
        CHECK(ret == (0x14000000u | ((uint32_t)rd & 0x03ffffffu)));
    }
    /* W^X invariant: export-ios NEVER writes the data page */
    for (unsigned k = 0; k < 128; k++) CHECK(base[page + k] == 0);
    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        CHECK(f != NULL);
        uint32_t hdr[5];
        memcpy(&hdr[0], base + 0x805bd0, 4);
        memcpy(&hdr[1], base + 0x806420, 4);
        memcpy(&hdr[2], base + 0x4c5334, 4);
        memcpy(&hdr[3], base + 0x31d3ee4, 4);
        memcpy(&hdr[4], base + 0x6505fc, 4);
        CHECK(fwrite(hdr, sizeof hdr, 1, f) == 1);
        CHECK(fwrite(base + pad + 248 + 8, 128, 1, f) == 1);
        fclose(f);
    }
    munmap(base, map_size);
    puts("wx export ok");
    return 0;
}
'''

IOS_BIND_HARNESS = r'''
#include "game_patches.h"
#include "runtime.h"
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "IOS BIND FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static jmp_buf fail_jmp;
static int expect_fail;
static char last_fail[256];
_Noreturn void runtime_fail(const char *message) {
    snprintf(last_fail, sizeof last_fail, "%s", message ? message : "");
    if (expect_fail) longjmp(fail_jmp, 1);
    fprintf(stderr, "unexpected runtime_fail: %s\n", last_fail);
    exit(2);
}

static int flag_mfx_upscale = -1, flag_mfx_output = -1;
void dm_gfx_set_flag(const char *name, int value) {
    if (!strcmp(name, "mfx_upscale")) flag_mfx_upscale = value;
    else if (!strcmp(name, "mfx_output")) flag_mfx_output = value;
}

extern void runtime_oot_scale_set(float s);

static float read_f32(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }
static uint32_t read_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t read_u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static uint32_t g_exp_hdr[5];
static uint8_t g_exp_stubs[128];

static void load_exported_blob(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(g_exp_hdr, sizeof g_exp_hdr, 1, f) != 1 || fread(g_exp_stubs, sizeof g_exp_stubs, 1, f) != 1) {
        fprintf(stderr, "failed to load exported veneer blob %s\n", path);
        exit(3);
    }
    fclose(f);
}

static void restore_exported_sites(uint8_t *base, uint64_t pad, int with_aspect, int with_live, int with_output) {
    uint32_t orig_aspect = 0xbd414260u, orig_live = 0xd3609c08u, orig_output = 0x290227e8u;
    uint32_t orig_in = 0x1e201820u, orig_log = 0x1e201828u, orig_wat = 0x1b097d08u, orig_phys = 0x1e380001u;
    memcpy(base + 0x805bd0, &g_exp_hdr[0], 4);
    memcpy(base + 0x806420, &g_exp_hdr[1], 4);
    memcpy(base + 0x4c5334, with_aspect ? &g_exp_hdr[2] : &orig_aspect, 4);
    memcpy(base + 0x31d3ee4, with_live ? &g_exp_hdr[3] : &orig_live, 4);
    memcpy(base + 0x6505fc, with_output ? &g_exp_hdr[4] : &orig_output, 4);
    /* Pre-PR-2B unpatched original update-131072 instructions at the 5 VFR/physics sites */
    memcpy(base + 0x3b4eaf8, &orig_in, 4);
    memcpy(base + 0x6e6cc4, &orig_log, 4);
    memcpy(base + 0x4760c, &orig_wat, 4);
    memcpy(base + 0x38aebf4, &orig_phys, 4);
    memcpy(base + 0x38afd20, &orig_phys, 4);
    memcpy(base + pad + 248 + 8, g_exp_stubs, sizeof g_exp_stubs);
}

int main(int argc, char **argv) {
    CHECK(argc > 1);
    load_exported_blob(argv[1]);

    const uint64_t text_end = 0x3c461d0, ro_off = 0x3c47000, file_size = 0x4ea0000, page = 0x4ea0000, map_size = page + 0x4000;
    const uint64_t pad = (text_end + 15) & ~15ULL;
    uint8_t *base = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED);

    Module m = {0};
    m.name = "main"; m.base = base; m.size = map_size; m.file_size = file_size;
    m.text_end = text_end; m.ro_off = ro_off; m.patch_off = file_size;

    /* 0. Pre-bind runtime_oot_scale_set works before patches are bound (overrides OOT_FIXED_RES) */
    runtime_oot_scale_set(0.6f);

    /* 1. Pre-bind runtime_aspect_view (iPad Pro 11" 2420x1668) + OOT_ASPECT=fill + OOT_OUTPUT_SIZE=2560x1440 */
    runtime_aspect_view(2420.0, 1668.0);
    restore_exported_sites(base, pad, 1, 1, 1);
    setenv("OOT_FIXED_RES", "0.75", 1);
    setenv("OOT_ASPECT", "fill", 1);
    setenv("OOT_OUTPUT_SIZE", "2560x1440", 1);
    runtime_game_patches(&m);

    CHECK(fabsf(read_f32(base + page + 48) - 0.6f) < 1e-6f);
    CHECK(read_u32(base + page + 52) == 0);
    float ipad_ratio = 2420.0f / 1668.0f;
    CHECK(fabsf(read_f32(base + page + 56) - ipad_ratio) < 1e-5f);
    CHECK(fabsf(runtime_aspect_now() - ipad_ratio) < 1e-5f);
    CHECK(fabsf(runtime_aspect_ratio() - ipad_ratio) < 1e-5f);
    CHECK(read_u64(base + page + 64) == ((1440ULL << 32) | 2560ULL));
    CHECK(flag_mfx_upscale == 0 && flag_mfx_output == 0);

    /* 2. Post-bind runtime_aspect_view updates live in fill mode (iPhone 2622x1206 -> 16:9 native -> 0) */
    runtime_aspect_view(2622.0, 1206.0);
    CHECK(fabsf(runtime_aspect_now() - (2622.0f / 1206.0f)) < 1e-5f);
    runtime_aspect_view(1920.0, 1080.0);
    CHECK(read_u32(base + page + 56) == 0);
    CHECK(runtime_aspect_now() == 0.0f);
    CHECK(fabsf(runtime_aspect_ratio() - 16.0f / 9.0f) < 1e-5f);

    /* 3. Live scale update writes +48 and arms +52 */
    runtime_oot_scale_set(0.5f);
    CHECK(fabsf(read_f32(base + page + 48) - 0.5f) < 1e-6f);
    CHECK(read_u32(base + page + 52) == 1);

    /* 4. Explicit OOT_ASPECT formats: 21:9, 2420x1668, 2.35, 0, 16:9 */
    memset(base + page, 0, 128);
    setenv("OOT_ASPECT", "21:9", 1);
    unsetenv("OOT_OUTPUT_SIZE");
    runtime_game_patches(&m);
    CHECK(fabsf(runtime_aspect_now() - (21.0f / 9.0f)) < 1e-5f);
    /* Non-fill mode ignores subsequent runtime_aspect_view updates */
    runtime_aspect_view(2420.0, 1668.0);
    CHECK(fabsf(runtime_aspect_now() - (21.0f / 9.0f)) < 1e-5f);

    memset(base + page, 0, 128);
    setenv("OOT_ASPECT", "2420x1668", 1);
    runtime_game_patches(&m);
    CHECK(fabsf(runtime_aspect_now() - ipad_ratio) < 1e-5f);

    memset(base + page, 0, 128);
    setenv("OOT_ASPECT", "2.35", 1);
    runtime_game_patches(&m);
    CHECK(fabsf(runtime_aspect_now() - 2.35f) < 1e-5f);

    memset(base + page, 0, 128);
    setenv("OOT_ASPECT", "0", 1);
    runtime_game_patches(&m);
    CHECK(runtime_aspect_now() == 0.0f);

    memset(base + page, 0, 128);
    setenv("OOT_ASPECT", "16:9", 1);
    runtime_game_patches(&m);
    CHECK(runtime_aspect_now() == 0.0f);

    /* 5. Invalid OOT_ASPECT and OOT_OUTPUT_SIZE fail cleanly */
    static const char *bad_aspects[] = {"0.4", "8.1", "abc", "16:0", "21:9x"};
    for (unsigned i = 0; i < sizeof bad_aspects / sizeof *bad_aspects; i++) {
        memset(base + page, 0, 128);
        setenv("OOT_ASPECT", bad_aspects[i], 1);
        expect_fail = 1;
        int caught = 0;
        if (setjmp(fail_jmp) == 0) {
            runtime_game_patches(&m);
        } else {
            caught = 1;
        }
        expect_fail = 0;
        CHECK(caught == 1);
    }

    static const char *bad_outputs[] = {"1921x1080", "3840x2160", "320x180", "-1280x720", "bad"};
    setenv("OOT_ASPECT", "0", 1);
    for (unsigned i = 0; i < sizeof bad_outputs / sizeof *bad_outputs; i++) {
        memset(base + page, 0, 128);
        setenv("OOT_OUTPUT_SIZE", bad_outputs[i], 1);
        expect_fail = 1;
        int caught = 0;
        if (setjmp(fail_jmp) == 0) {
            runtime_game_patches(&m);
        } else {
            caught = 1;
        }
        expect_fail = 0;
        CHECK(caught == 1);
    }

    /* 6. Missing, wrong-target-branch, or tampered-stub veneers are rejected cleanly */
    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 1, 0);
    setenv("OOT_OUTPUT_SIZE", "2560x1440", 1);
    expect_fail = 1;
    int caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_game_patches(&m);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    /* Wrong branch target (generic B instruction instead of exact stub target) rejected for output size */
    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 1, 1);
    uint32_t wrong_b = 0x14000100u;
    memcpy(base + 0x6505fc, &wrong_b, 4);
    expect_fail = 1;
    caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_game_patches(&m);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    /* Tampered stub body (exact branch word, 1 flipped bit in stub) rejected for output size */
    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 1, 1);
    base[pad + 248 + 8 + 16 + 24 + 48 + 8] ^= 0x01u;
    expect_fail = 1;
    caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_game_patches(&m);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    /* Wrong branch target and tampered stub rejected for aspect veneer */
    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 1, 1);
    unsetenv("OOT_OUTPUT_SIZE");
    setenv("OOT_ASPECT", "fill", 1);
    memcpy(base + 0x4c5334, &wrong_b, 4);
    expect_fail = 1;
    caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_game_patches(&m);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 1, 1);
    base[pad + 248 + 8 + 16 + 4] ^= 0x01u;
    expect_fail = 1;
    caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_game_patches(&m);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    /* 7. Missing or tampered live scale veneer -> post-bind runtime_oot_scale_set fails explicitly */
    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 0, 1);
    setenv("OOT_ASPECT", "0", 1);
    runtime_game_patches(&m);
    expect_fail = 1;
    caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_oot_scale_set(0.5f);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    memset(base + page, 0, 128);
    restore_exported_sites(base, pad, 1, 1, 1);
    base[pad + 248 + 8 + 16 + 24 + 12] ^= 0x01u;   /* tampered live scale stub */
    runtime_game_patches(&m);
    expect_fail = 1;
    caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_oot_scale_set(0.5f);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    CHECK(caught == 1 && strstr(last_fail, "export-ios") != NULL);

    munmap(base, map_size);
    puts("ios bind ok");
    return 0;
}
'''


class OOTDecoupledPictureAndWX(unittest.TestCase):
    """PR-2A: OOT iOS W^X export veneers, iOS data-page binding, decoupled Render × MetalFX output,
    Docked/Handheld mode, Fill/16:9 aspect, Settings.bundle localization, and #ifdef GAME_OOT isolation."""

    def test_decoupled_picture_env_matrix(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            source, exe = Path(tmp) / 'decoupled.c', Path(tmp) / 'decoupled'
            source.write_text(DECOUPLED_HARNESS)
            build = subprocess.run(
                [compiler, *game_define('oot'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-I', str(IOS / 'Sources'), str(source), str(IOS / 'Sources/settings_map.c'), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('decoupled ok', run.stdout)

    def test_wx_export_veneers_and_ios_data_page_binding(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        oot_rt = ROOT / 'games/oot/runtime'
        nvn_inc = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            # 1. Verify macOS TOTK_EXPORT_IOS emits all 4 W^X veneers cleanly without touching the data page
            exp_src, exp_exe = tmp_path / 'wx_export.c', tmp_path / 'wx_export'
            exp_src.write_text(WX_EXPORT_HARNESS)
            build_exp = subprocess.run(
                [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra',
                 '-DGAME_OOT=1', '-DGAME_NS2=1',
                 '-I', str(oot_rt), '-I', str(nvn_inc), '-I', str(nvn_inc / 'include'),
                 str(exp_src), str(oot_rt / 'game_patches_ns2.c'), '-lm',
                 '-Wl,-undefined,dynamic_lookup', '-o', str(exp_exe)],
                capture_output=True, text=True)
            self.assertEqual(build_exp.returncode, 0, build_exp.stdout + build_exp.stderr)
            exp_blob = tmp_path / 'exported_veneers.bin'
            run_exp = subprocess.run([str(exp_exe), str(exp_blob)], capture_output=True, text=True)
            self.assertEqual(run_exp.returncode, 0, run_exp.stdout + run_exp.stderr)
            self.assertIn('wx export ok', run_exp.stdout)

            # 2. Verify iOS TARGET_OS_IPHONE=1 binds exact exported veneers, rejects wrong-branch/tampered-stub,
            #    serializes fill aspect, and fails fast on post-bind live scale when live veneer is missing
            ios_inc = tmp_path / 'ios_inc'
            ios_inc.mkdir()
            (ios_inc / 'TargetConditionals.h').write_text(
                '#pragma once\n#undef TARGET_OS_IPHONE\n#define TARGET_OS_IPHONE 1\n'
                '#undef TARGET_OS_OSX\n#define TARGET_OS_OSX 0\n')
            bind_src, bind_exe = tmp_path / 'ios_bind.c', tmp_path / 'ios_bind'
            bind_src.write_text(IOS_BIND_HARNESS)
            build_bind = subprocess.run(
                [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_OOT=1', '-DGAME_NS2=1',
                 '-I', str(ios_inc), '-I', str(oot_rt), '-I', str(nvn_inc), '-I', str(nvn_inc / 'include'),
                 str(bind_src), str(oot_rt / 'game_patches_ns2.c'), '-lm', '-o', str(bind_exe)],
                capture_output=True, text=True)
            self.assertEqual(build_bind.returncode, 0, build_bind.stdout + build_bind.stderr)
            run_bind = subprocess.run([str(bind_exe), str(exp_blob)], capture_output=True, text=True)
            self.assertEqual(run_bind.returncode, 0, run_bind.stdout + run_bind.stderr)
            self.assertIn('ios bind ok', run_bind.stdout)

    def test_oot_pane_mode_and_aspect_localization(self):
        import json
        import settings_strings
        root = plistlib.loads((IOS / 'Settings.bundle/Root.plist').read_bytes())
        pane = build_ipa.oot_pane(root)
        rows = {s['Key']: s for s in pane['PreferenceSpecifiers'] if 'Key' in s}
        self.assertIn('OOT_OPERATION_MODE', rows)
        self.assertEqual(rows['OOT_OPERATION_MODE']['Values'], ['handheld', 'docked'])
        self.assertEqual(rows['OOT_OPERATION_MODE']['DefaultValue'], 'handheld')
        self.assertIn('OOT_ASPECT_169', rows)
        self.assertEqual(rows['OOT_ASPECT_169']['Values'], [False, True])
        self.assertIs(rows['OOT_ASPECT_169']['DefaultValue'], False)
        fr = json.loads((TOOLS / 'settings_fr.json').read_text())
        tables = settings_strings.tables(pane, fr)
        for text in settings_strings.texts(pane):
            if not settings_strings.CJK.search(text) or (settings_strings.split(text) is None and text in ('繁體中文', '简体中文', '日本語')):
                continue
            self.assertIn(text, tables['en'])
            en = tables['en'][text]
            self.assertIn(en, fr, f'missing French translation for {en!r}')
            self.assertNotRegex(tables['fr'][text], settings_strings.CJK)

    def test_game_oot_isolation_in_shared_ios_sources(self):
        sources = ROOT / 'games/totk/ios/Sources'
        oot_only_tokens = ('oot_ios_picture_env_build', 'ootOperationModeFromEnvironment', '_ootMode', '_ootRender',
                           '_ootUpscale', '_ootAspect', 'syncOotSelection')
        for game in ('totk', 'botw', 'dkb'):
            for name in ('main.m', 'start_screen.m', 'advanced_view.m', 'settings_map.c'):
                view = game_view(game, sources / name)
                for token in oot_only_tokens:
                    self.assertNotIn(token, view, f'{game}/{name} must not pull in OOT-only symbol {token}')
        oot_adv = game_view('oot', sources / 'advanced_view.m')
        for token in ('_ootMode', '_ootRender', '_ootUpscale', '_ootAspect', 'OOT_OPERATION_MODE', 'OOT_RENDER_RES',
                      'OOT_UPSCALE_TO', 'OOT_ASPECT_169'):
            self.assertIn(token, oot_adv)
        oot_start = game_view('oot', sources / 'start_screen.m')
        self.assertIn('constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-154', oot_start)
        self.assertIn('ootPrefW.priority = UILayoutPriorityDefaultHigh;', oot_start)
        self.assertIn('@selector(ootPictureChanged)', oot_start)
        self.assertIn('syncOotSelection', oot_start)
        changed_body = oot_start[oot_start.index('- (void)changed {'):]
        changed_body = changed_body[:changed_body.index('\n}\n')]
        self.assertNotIn('OOT_RESOLUTION', changed_body, 'changed must not overwrite OOT picture settings on FPS toggle or Play')
        self.assertNotIn('OOT_RENDER_RES', changed_body)
        oot_main = game_view('oot', sources / 'main.m')
        self.assertIn('[d setObject:@(renderStr) forKey:@"OOT_RENDER_RES"];', oot_main)
        self.assertIn('[d setObject:@(upscaleStr) forKey:@"OOT_UPSCALE_TO"];', oot_main)
        self.assertIn('[d setObject:ootPick forKey:@"OOT_RESOLUTION_SYNCED"];', oot_main)
        patches_src = (ROOT / 'games/oot/runtime/game_patches_ns2.c').read_text()
        self.assertIn('pthread_mutex_t g_oot_ios_aspect_mu = PTHREAD_MUTEX_INITIALIZER;', patches_src)
        self.assertIn('oot_ios_veneer_present(', patches_src)
        frontend = (ROOT / 'games/oot/runtime/frontend_ios.m').read_text()
        sync_fn = frontend[frontend.index('void runtime_ios_sync_drawable(UIView *host){'):]
        sync_fn = sync_fn[:sync_fn.index('\n}\n')]
        self.assertIn('if(syncedLayer==metalLayer&&CGSizeEqualToSize(metalLayer.drawableSize,CGSizeMake(vw,vh)))return;', sync_fn)
        self.assertIn('syncedLayer=metalLayer;', sync_fn)
        self.assertIn('runtime_aspect_view(vw,vh);', sync_fn)
        self.assertIn('runtime_ios_sync_safe_area(host);', sync_fn)
        self.assertIn('metalLayer=layer;syncedLayer=nil;', frontend)


if __name__ == '__main__':
    unittest.main()
