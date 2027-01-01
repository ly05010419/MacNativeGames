"""PR-3B: OOT iOS Lightweight In-Game Quick Panel (Ocarina Songs, Live Render Scale, HUD Overlay, Session FPS).

Verifies:
1. Compiled pure-C harness testing games/oot/runtime/oot_songs.h (6 songs, exact note frequencies and button keys,
   oot_song_fill_hz output, zero UIKit/AppKit dependencies).
2. Compiled C harness testing runtime_oot_scale_now() + runtime_oot_scale_set() on iOS data page +48/+52
   (returns 0 when unbound, reads initial bound scale, live-updates +48 and arms +52 for every preset).
3. Symlinks games/oot/ios/Sources/oot_ingame_panel.{h,m} -> games/totk/ios/Sources/ and strict #ifdef GAME_OOT
   isolation (non-OOT builds compile cleanly with an empty stub and zero OOT touch_pad triggers).
4. Panel invariants: ocarina live status states, 6 songs via oot_songs.h, 4 live render scale presets,
   5-level HUD switcher saving TOTK_HUD_MODE, session-only frame-rate toggle (never clobbering TOTK_PHONE_FPS),
   W^X footer note, gamepad combo (L1 + R1 + Minus/Options held 0.35s) & panel gamepad capture.
"""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OOT_IOS = ROOT / 'games/oot/ios'
TOTK_IOS = ROOT / 'games/totk/ios'
OOT_RT = ROOT / 'games/oot/runtime'
NVN_INC = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define, game_view  # noqa: E402


SONGS_HARNESS = r'''
#include "oot_songs.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "SONGS FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    CHECK(OOT_SONG_COUNT == 6);
    CHECK(sizeof oot_songs / sizeof *oot_songs == 6);

    /* Exact note frequencies and A/C-button labels */
    CHECK(fabs(oot_notes[OOT_D4].hz - 293.66) < 1e-9 && !strcmp(oot_notes[OOT_D4].key, "A"));
    CHECK(fabs(oot_notes[OOT_F4].hz - 349.23) < 1e-9 && !strcmp(oot_notes[OOT_F4].key, "↓"));
    CHECK(fabs(oot_notes[OOT_A4].hz - 440.00) < 1e-9 && !strcmp(oot_notes[OOT_A4].key, "→"));
    CHECK(fabs(oot_notes[OOT_B4].hz - 493.88) < 1e-9 && !strcmp(oot_notes[OOT_B4].key, "←"));
    CHECK(fabs(oot_notes[OOT_D5].hz - 587.33) < 1e-9 && !strcmp(oot_notes[OOT_D5].key, "↑"));

    static const struct {
        const char *en;
        int phrase[3];
        const char *score;
    } expected[6] = {
        {"Zelda's Lullaby", {OOT_B4, OOT_D5, OOT_A4}, "← ↑ → ← ↑ →"},
        {"Epona's Song",    {OOT_D5, OOT_B4, OOT_A4}, "↑ ← → ↑ ← →"},
        {"Saria's Song",    {OOT_F4, OOT_A4, OOT_B4}, "↓ → ← ↓ → ←"},
        {"Sun's Song",      {OOT_A4, OOT_F4, OOT_D5}, "→ ↓ ↑ → ↓ ↑"},
        {"Song of Time",    {OOT_A4, OOT_D4, OOT_F4}, "→ A ↓ → A ↓"},
        {"Song of Storms",  {OOT_D4, OOT_F4, OOT_D5}, "A ↓ ↑ A ↓ ↑"},
    };

    for (int i = 0; i < OOT_SONG_COUNT; i++) {
        CHECK(!strcmp(oot_songs[i].en, expected[i].en));
        CHECK(oot_songs[i].zh && oot_songs[i].zh[0]);
        double hz[6] = {0};
        oot_song_fill_hz(&oot_songs[i], hz);
        for (int j = 0; j < 6; j++) {
            int want_note = expected[i].phrase[j % 3];
            CHECK(oot_songs[i].phrase[j % 3] == want_note);
            CHECK(fabs(hz[j] - oot_notes[want_note].hz) < 1e-9);
        }
        char buf[128];
        const int *p = oot_songs[i].phrase;
        snprintf(buf, sizeof buf, "%s %s %s %s %s %s",
                 oot_notes[p[0]].key, oot_notes[p[1]].key, oot_notes[p[2]].key,
                 oot_notes[p[0]].key, oot_notes[p[1]].key, oot_notes[p[2]].key);
        CHECK(!strcmp(buf, expected[i].score));
    }

    /* NULL / out-of-range defensive checks */
    double safe[6] = {1, 2, 3, 4, 5, 6};
    oot_song_fill_hz(NULL, safe);
    CHECK(safe[0] == 1.0);
    oot_song_fill_hz(&oot_songs[0], NULL);
    OotSong bogus = {"x", "x", {OOT_NO_NOTE, 99, -1}};
    oot_song_fill_hz(&bogus, safe);
    for (int j = 0; j < 6; j++) CHECK(safe[j] == 0.0);

    puts("oot songs ok");
    return 0;
}
'''


EXPORT_HELPER = r'''
#include "game_patches.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "EXP FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

void *g_vr_headlook;
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "unexpected runtime_fail: %s\n", message); exit(2); }
int runtime_handheld_mode(void) { return 1; }
void dm_gfx_set_flag(const char *name, int value) { (void)name; (void)value; }
void runtime_operation_mode_report(int docked) { (void)docked; }
int runtime_operation_mode_docked(void) { return 0; }
int runtime_oot_touchpad_active(void) { return 0; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }

int main(int argc, char **argv) {
    CHECK(argc > 1);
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
    FILE *f = fopen(argv[1], "wb");
    CHECK(f != NULL);
    uint32_t sites[10];
    static const uint64_t offs[10] = {
        0x805bd0, 0x806420, 0x4c5334, 0x31d3ee4, 0x6505fc,
        0x3b4eaf8, 0x6e6cc4, 0x4760c, 0x38aebf4, 0x38afd20
    };
    for (int i = 0; i < 10; i++) memcpy(&sites[i], base + offs[i], 4);
    CHECK(fwrite(sites, sizeof sites, 1, f) == 1);
    CHECK(fwrite(base + pad, 512, 1, f) == 1);
    fclose(f);
    munmap(base, map_size);
    return 0;
}
'''


SCALE_IOS_HARNESS = r'''
#include "game_patches.h"
#include "runtime.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "SCALE FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "unexpected runtime_fail: %s\n", message); exit(2); }
void dm_gfx_set_flag(const char *name, int value) { (void)name; (void)value; }

extern float runtime_oot_scale_now(void);
extern int runtime_oot_scale_live_ready(void);
extern void runtime_oot_scale_set(float s);

static float rd_f32(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static uint32_t rd_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

int main(int argc, char **argv) {
    CHECK(argc > 1);
    uint32_t sites[10];
    uint8_t pad_blob[512];
    FILE *f = fopen(argv[1], "rb");
    CHECK(f != NULL);
    CHECK(fread(sites, sizeof sites, 1, f) == 1);
    CHECK(fread(pad_blob, sizeof pad_blob, 1, f) == 1);
    fclose(f);

    /* Unbound before runtime_game_patches: both scale_now and scale_live_ready return 0 */
    CHECK(runtime_oot_scale_now() == 0.0f);
    CHECK(runtime_oot_scale_live_ready() == 0);

    const uint64_t text_end = 0x3c461d0, ro_off = 0x3c47000, file_size = 0x4ea0000, page = 0x4ea0000, map_size = page + 0x4000;
    const uint64_t pad = (text_end + 15) & ~15ULL;
    uint8_t *base = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED);

    static const uint64_t offs[10] = {
        0x805bd0, 0x806420, 0x4c5334, 0x31d3ee4, 0x6505fc,
        0x3b4eaf8, 0x6e6cc4, 0x4760c, 0x38aebf4, 0x38afd20
    };
    for (int i = 0; i < 10; i++) memcpy(base + offs[i], &sites[i], 4);
    memcpy(base + pad, pad_blob, sizeof pad_blob);

    Module m = {0};
    m.name = "main"; m.base = base; m.size = map_size; m.file_size = file_size;
    m.text_end = text_end; m.ro_off = ro_off; m.patch_off = file_size;

    setenv("OOT_FIXED_RES", "0.6667", 1);
    setenv("OOT_ASPECT", "0", 1);
    unsetenv("OOT_OUTPUT_SIZE");

    /* Old export: oot_scale_cell bound (+48), live scale veneer at 0x31d3ee4 absent -> live_ready == 0 */
    uint32_t orig_live = 0xd3609c08u;
    memcpy(base + 0x31d3ee4, &orig_live, 4);
    runtime_game_patches(&m);
    CHECK(fabsf(runtime_oot_scale_now() - 0.6667f) < 1e-6f);
    CHECK(runtime_oot_scale_live_ready() == 0);

    /* Full export: both oot_scale_cell (+48) and oot_scale_apply_cell (+52) bound -> live_ready == 1 */
    memset(base + page, 0, 128);
    memcpy(base + 0x31d3ee4, &sites[3], 4);
    runtime_game_patches(&m);

    /* Bound: reads +48 atomically, +52 starts 0, live_ready == 1 */
    CHECK(fabsf(runtime_oot_scale_now() - 0.6667f) < 1e-6f);
    CHECK(runtime_oot_scale_live_ready() == 1);
    CHECK(fabsf(rd_f32(base + page + 48) - 0.6667f) < 1e-6f);
    CHECK(rd_u32(base + page + 52) == 0);

    /* Live preset updates write +48, arm +52, and reflect immediately via runtime_oot_scale_now() */
    static const float presets[4] = {0.5f, 0.6667f, 0.75f, 1.0f};
    for (int i = 0; i < 4; i++) {
        memset(base + page + 52, 0, 4);   /* simulate guest consuming apply cell */
        runtime_oot_scale_set(presets[i]);
        CHECK(fabsf(runtime_oot_scale_now() - presets[i]) < 1e-6f);
        CHECK(fabsf(rd_f32(base + page + 48) - presets[i]) < 1e-6f);
        CHECK(rd_u32(base + page + 52) == 1);
    }

    /* Out-of-range scales are rejected without clobbering +48 or arming +52 */
    memset(base + page + 52, 0, 4);
    runtime_oot_scale_set(0.0f);
    runtime_oot_scale_set(-0.5f);
    runtime_oot_scale_set(1.5f);
    CHECK(fabsf(runtime_oot_scale_now() - 1.0f) < 1e-6f);
    CHECK(rd_u32(base + page + 52) == 0);

    munmap(base, map_size);
    puts("oot scale live ok");
    return 0;
}
'''


class OOTInGamePanelTests(unittest.TestCase):
    def test_pure_c_oot_songs_header(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        header = (OOT_RT / 'oot_songs.h').read_text(encoding='utf-8')
        for forbidden in ('<AppKit', '<UIKit', '<Foundation', '@interface', '@implementation', 'NSString', 'NSColor', 'UIButton'):
            self.assertNotIn(forbidden, header, f'oot_songs.h must stay pure C (no {forbidden})')
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'songs.c'
            exe = Path(tmp) / 'songs'
            src.write_text(SONGS_HARNESS, encoding='utf-8')
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-I', str(OOT_RT), str(src), '-lm', '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('oot songs ok', run.stdout)

        # macOS shares the exact same table with zero duplication
        guide = (OOT_RT / 'oot_touchpad_guide.h').read_text(encoding='utf-8')
        self.assertIn('#include "oot_songs.h"', guide)
        self.assertNotIn("Zelda's Lullaby", guide)
        settings_game = (OOT_RT / 'settings_game.h').read_text(encoding='utf-8')
        self.assertIn('oot_song_fill_hz(song,hz)', settings_game)

    def test_runtime_oot_scale_now_and_set_on_ios_data_page(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            exp_src, exp_exe = tmp_path / 'export.c', tmp_path / 'export'
            bind_src, bind_exe = tmp_path / 'bind.c', tmp_path / 'bind'
            blob = tmp_path / 'veneers.bin'
            exp_src.write_text(EXPORT_HELPER, encoding='utf-8')
            bind_src.write_text(SCALE_IOS_HARNESS, encoding='utf-8')

            b1 = subprocess.run(
                [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra',
                 '-DGAME_OOT=1', '-DGAME_NS2=1',
                 '-I', str(OOT_RT), '-I', str(NVN_INC), '-I', str(NVN_INC / 'include'),
                 str(exp_src), str(OOT_RT / 'game_patches_ns2.c'), '-lm',
                 '-Wl,-undefined,dynamic_lookup', '-o', str(exp_exe)],
                capture_output=True, text=True)
            self.assertEqual(b1.returncode, 0, b1.stdout + b1.stderr)
            r1 = subprocess.run([str(exp_exe), str(blob)], capture_output=True, text=True)
            self.assertEqual(r1.returncode, 0, r1.stdout + r1.stderr)

            # Compile host executable with simulated TARGET_OS_IPHONE=1 branch (same technique as PR-2A/PR-2B)
            ios_inc = tmp_path / 'ios_inc'
            ios_inc.mkdir()
            (ios_inc / 'TargetConditionals.h').write_text(
                '#pragma once\n'
                '#undef TARGET_OS_IPHONE\n#define TARGET_OS_IPHONE 1\n'
                '#undef TARGET_OS_IOS\n#define TARGET_OS_IOS 1\n'
                '#undef TARGET_OS_OSX\n#define TARGET_OS_OSX 0\n'
                '#undef TARGET_OS_VISION\n#define TARGET_OS_VISION 0\n'
            )
            b2 = subprocess.run(
                [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_OOT=1', '-DGAME_NS2=1',
                 '-I', str(ios_inc), '-I', str(OOT_RT), '-I', str(NVN_INC), '-I', str(NVN_INC / 'include'),
                 str(bind_src), str(OOT_RT / 'game_patches_ns2.c'), '-lm', '-o', str(bind_exe)],
                capture_output=True, text=True)
            self.assertEqual(b2.returncode, 0, b2.stdout + b2.stderr)
            r2 = subprocess.run([str(bind_exe), str(blob)], capture_output=True, text=True)
            self.assertEqual(r2.returncode, 0, r2.stdout + r2.stderr)
            self.assertIn('oot scale live ok', r2.stdout)

    def test_symlinks_and_game_oot_isolation(self):
        for name in ('oot_ingame_panel.h', 'oot_ingame_panel.m'):
            link = OOT_IOS / 'Sources' / name
            target = TOTK_IOS / 'Sources' / name
            self.assertTrue(link.is_symlink(), f'{name} must symlink from games/oot/ios/Sources to games/totk/ios/Sources')
            self.assertEqual(link.resolve(), target.resolve())

        sources = TOTK_IOS / 'Sources'
        oot_panel_tokens = (
            'OOTInGamePanel',
            'ootPanel',
            'ootPanelButton',
            'ootPanelButtonAt',
            'toggleOotPanel',
            'pollOotCombo',
            'oot_songs.h',
            'oot_song_fill_hz',
            'runtime_oot_scale_now',
            'runtime_oot_scale_set',
            'dm_audio_input_play_notes',
        )
        for game in ('totk', 'botw', 'dkb', 'pkp'):
            for name in ('oot_ingame_panel.h', 'oot_ingame_panel.m', 'touch_pad.m'):
                view = game_view(game, sources / name)
                for token in oot_panel_tokens:
                    self.assertNotIn(token, view, f'{game}/{name} must not expose OOT-only token {token}')

        oot_panel = game_view('oot', sources / 'oot_ingame_panel.m')
        for token in (
            '#include "oot_songs.h"',
            '#include "audio_input.h"',
            'dm_audio_input_available()',
            'dm_audio_input_playing()',
            'dm_audio_input_listening()',
            'dm_audio_input_play_notes(hz, count, note_s, gap_s)',
            'oot_song_fill_hz(&oot_songs[index], hz)',
            'oot_panel_audio_play_notes(hz, 6, 0.45, 0.1)',
            '0.5f, 0.6667f, 0.75f, 1.0f',
            'runtime_oot_scale_now()',
            'runtime_oot_scale_live_ready()',
            'runtime_oot_scale_set(s)',
            'BOOL liveReady = runtime_oot_scale_live_ready() && cur > 0;',
            '_scaleSeg.enabled = liveReady;',
            'if (!_scaleSeg.enabled || !runtime_oot_scale_live_ready() || runtime_oot_scale_now() <= 0)',
            'runtime_oot_panel_open_set(0);',
            'HUD_MODE_OFF, HUD_MODE_BARE, HUD_MODE_MINIMAL, HUD_MODE_ALL, HUD_MODE_FULL',
            'fps_overlay_set_hud_mode(mode)',
            'forKey:@"TOTK_HUD_MODE"',
            'runtime_phone_fps_set(',
            'runtime_gamepad_text_capture(1)',
            'runtime_gamepad_text_capture(0)',
            'Character mods (--mod) require Mac build-time merging due to iOS W^X.',
            '角色模型替换（--mod）因 iOS W^X 限制需在 Mac 编包阶段合并。',
        ):
            self.assertIn(token, oot_panel, f'OOT panel missing {token}')
        self.assertNotIn('@"TOTK_PHONE_FPS"', oot_panel, 'Session FPS toggle must never clobber saved TOTK_PHONE_FPS')

        oot_pad = game_view('oot', sources / 'touch_pad.m')
        for token in (
            'oot_ingame_panel.h',
            'ootPanelButton',
            'ootPanelButtonAt:',
            'toggleOotPanel',
            'pollOotCombo',
            'kOotComboHoldSeconds = 0.35',
            'leftShoulder.isPressed && g.rightShoulder.isPressed && g.buttonOptions.isPressed',
            'runtime_oot_panel_open_set(open ? 1 : 0);',
            'runtime_oot_panel_open_set(0);',
            '@"☰"',
        ):
            self.assertIn(token, oot_pad, f'OOT touch_pad.m missing {token}')

        # Item 10 P2: FPS button check must precede [points setObject:v forKey:t] in touchesBegan:
        tb = oot_pad[oot_pad.index('- (void)touchesBegan:'):oot_pad.index('- (void)touchesMoved:')]
        self.assertLess(
            tb.index('if ([self fpsButtonAt:p]) { [self switchFrameRate]; continue; }'),
            tb.index('[points setObject:v forKey:t];'),
            'OOT touchesBegan: must handle fpsButtonAt: before inserting into points',
        )
        tm = oot_pad[oot_pad.index('- (void)touchesMoved:'):oot_pad.index('- (void)touchesEnded:')]
        self.assertIn('if (![points objectForKey:t]) continue;', tm)

    def test_gamepad_ios_combo_suppression_and_atomic_scale_publication(self):
        # Item 4 P1: gamepad.m suppresses L1+R1+Options immediately and zeroes game input while panel is open,
        # strictly inside #if defined(GAME_OOT) && TARGET_OS_IPHONE (non-OOT games and macOS untouched).
        gp_path = OOT_RT / 'gamepad.m'
        gp_src = gp_path.read_text(encoding='utf-8')
        self.assertIn('#if defined(GAME_OOT) && TARGET_OS_IPHONE', gp_src)
        self.assertIn('static _Atomic int g_oot_panel_open;', gp_src)
        self.assertIn('void runtime_oot_panel_open_set(int open)', gp_src)
        self.assertIn('atomic_store_explicit(&g_oot_panel_open, on, memory_order_release);', gp_src)
        self.assertIn('atomic_load_explicit(&g_oot_panel_open, memory_order_acquire)', gp_src)
        self.assertIn('pad.leftShoulder.isPressed && pad.rightShoulder.isPressed && pad.buttonOptions.isPressed', gp_src)
        self.assertIn('buttons &= ~((1ULL << 6) | (1ULL << 7) | (1ULL << 11));', gp_src)
        # Item 1 P1 (R2): latched pressedEdges cleared while panel open and for mapped L1+R1+Options combo
        self.assertIn('int ootComboHeld = 0;', gp_src)
        self.assertIn('if (pad.leftShoulder.isPressed && pad.rightShoulder.isPressed && pad.buttonOptions.isPressed) ootComboHeld = 1;', gp_src)
        self.assertIn('pressedEdges = 0;', gp_src)
        self.assertIn('uint64_t comboMapped = controller_map_apply(controllerMap, (1ULL << 6) | (1ULL << 7) | (1ULL << 11));', gp_src)
        self.assertIn('pressedEdges &= ~comboMapped;', gp_src)

        for game in ('totk', 'botw', 'dkb', 'pkp'):
            view = game_view(game, gp_path)
            for token in ('g_oot_panel_open', 'runtime_oot_panel_open_set', 'oot_ios_filter_buttons', 'ootComboHeld', 'comboMapped'):
                self.assertNotIn(token, view, f'{game}/gamepad.m must not include {token}')

        # Verify macOS GAME_OOT preprocessing excludes iOS-only g_oot_panel_open
        xcrun = shutil.which('xcrun')
        if xcrun:
            mac_pp = subprocess.run(
                [xcrun, '--sdk', 'macosx', 'clang', '-E', '-fobjc-arc', '-DGAME_OOT', '-DGAME_NS2',
                 '-I', str(OOT_RT), '-I', str(NVN_INC), '-I', str(NVN_INC / 'include'),
                 str(gp_path)],
                capture_output=True, text=True)
            self.assertEqual(mac_pp.returncode, 0, mac_pp.stderr)
            self.assertNotIn('g_oot_panel_open', mac_pp.stdout)
            self.assertNotIn('runtime_oot_panel_open_set', mac_pp.stdout)
            self.assertNotIn('ootComboHeld', mac_pp.stdout)

            ios_sdk = subprocess.run([xcrun, '--sdk', 'iphoneos', '--show-sdk-path'], capture_output=True, text=True)
            if ios_sdk.returncode == 0:
                ios_pp = subprocess.run(
                    [xcrun, '--sdk', 'iphoneos', 'clang', '-E', '-fobjc-arc', '-arch', 'arm64', '-mios-version-min=17.0',
                     '-DGAME_OOT', '-DGAME_NS2',
                     '-I', str(OOT_RT), '-I', str(NVN_INC), '-I', str(NVN_INC / 'include'),
                     str(gp_path)],
                    capture_output=True, text=True)
                self.assertEqual(ios_pp.returncode, 0, ios_pp.stderr)
                self.assertIn('runtime_oot_panel_open_set', ios_pp.stdout)
                self.assertIn('oot_ios_filter_buttons', ios_pp.stdout)
                self.assertIn('comboMapped', ios_pp.stdout)

        # Item 5 P1 + R2 Item 2 P1: atomic uintptr_t publication and runtime_oot_scale_live_ready()
        patches = (OOT_RT / 'game_patches_ns2.c').read_text(encoding='utf-8')
        self.assertIn('static _Atomic uintptr_t oot_scale_cell_addr, oot_scale_apply_cell_addr;', patches)
        self.assertIn('int runtime_oot_scale_live_ready(void)', patches)
        self.assertNotIn('static _Atomic uint32_t *oot_scale_cell', patches)
        self.assertIn('atomic_load_explicit(&oot_scale_cell_addr, memory_order_acquire)', patches)
        self.assertIn('atomic_load_explicit(&oot_scale_apply_cell_addr, memory_order_acquire)', patches)
        self.assertIn('atomic_store_explicit(&oot_scale_cell_addr,', patches)
        self.assertIn('atomic_store_explicit(&oot_scale_apply_cell_addr,', patches)
        self.assertIn('atomic_store_explicit(&g_oot_ios_patches_bound, 1, memory_order_release);', patches)
        self.assertIn('atomic_load_explicit(&g_oot_ios_patches_bound, memory_order_acquire)', patches)

    def test_iphoneos_syntax_across_games(self):
        xcrun = shutil.which('xcrun')
        if not xcrun:
            self.skipTest('xcrun is required')
        sdk_check = subprocess.run([xcrun, '--sdk', 'iphoneos', '--show-sdk-path'], capture_output=True, text=True)
        if sdk_check.returncode != 0:
            self.skipTest('iphoneos SDK not installed')

        sources = TOTK_IOS / 'Sources'
        cases = [
            ('oot',  ['-DGAME_OOT', '-DGAME_NS2'], OOT_RT),
            ('totk', ['-DGAME_TOTK', '-DGAME_TOTK_RT=1'], ROOT / 'games/totk/runtime'),
            ('botw', ['-DGAME_BOTW'], ROOT / 'games/totk/runtime'),
            ('dkb',  ['-DGAME_DKB', '-DGAME_NS2'], ROOT / 'games/totk/runtime'),
            ('pkp',  ['-DGAME_POKOPIA', '-DGAME_NS2'], ROOT / 'games/totk/runtime'),
        ]
        for label, defs, rt_dir in cases:
            for fname in ('oot_ingame_panel.m', 'touch_pad.m'):
                cmd = [
                    xcrun, '--sdk', 'iphoneos', 'clang', '-fsyntax-only', '-fobjc-arc',
                    '-arch', 'arm64', '-mios-version-min=17.0',
                    '-Wall', '-Wextra', '-Werror',
                    *defs,
                    '-I', str(sources),
                    '-I', str(rt_dir),
                    '-I', str(NVN_INC),
                    '-I', str(NVN_INC / 'include'),
                    str(sources / fname),
                ]
                res = subprocess.run(cmd, capture_output=True, text=True)
                self.assertEqual(res.returncode, 0, f'{label}/{fname} failed syntax check:\n{res.stdout}{res.stderr}')


if __name__ == '__main__':
    unittest.main()
