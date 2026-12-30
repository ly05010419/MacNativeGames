"""Breath of the Wild NS2 (GAME_BOTW2) 1080p and 1080p + MetalFX resolution presets (#2644).

Compiles C and Objective-C probes without game files to verify:
- OUTPUT_MODE_* enum backward compatibility: every pre-existing graphics-output.txt integer value keeps its exact number,
  and OUTPUT_MODE_1080P / OUTPUT_MODE_1080P_METALFX are appended at the end with OUTPUT_MODE_LAST updated.
- ns2_edition_output.h + bw2_canvas.h (GAME_BOTW2): 1080p and 1080p + MetalFX are offered alongside 720p, 720p + MetalFX,
  2560x1440 (the game's own), 2560x1440 + MetalFX, 4K, 4K + MetalFX to 5K, and (with native-5k) 5K; every mode round-trips
  runtime_output_mode_set -> runtime_output_mode, runtime_output_size_current, runtime_output_native, and MetalFX flags;
  OUTPUT_MODE_NATIVE / OUTPUT_MODE_NATIVE_METALFX remain excluded; TOTK_OUTPUT_RES=0 refuses all modes.
- Zero regressions for Tears of the Kingdom NS2 (GAME_TOTK2), Breath of the Wild 1.6.0 / 1.9.0 (GAME_BOTW160 /
  GAME_BOTW190), and Tears of the Kingdom 1.4.3 / 1.2.1 / 1.0.0 (TOTK_GAME_V143 / TOTK_GAME_V121 / v0): none of them
  offer or accept OUTPUT_MODE_1080P / OUTPUT_MODE_1080P_METALFX.
- settings_game.h under GAME_BOTW2: resolution popup lists 1080p and 1080p + MetalFX between 720p + MetalFX and 2560x1440
  in both English and Chinese; settings_window_for targets 1920x1080 for 1080p and 2560x1440 for 1080p + MetalFX;
  graphics-output.txt restores modes 11 and 12 cleanly."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
GFX_INCLUDE = TOTK / 'third_party/d2r_gfx/gfx/nvn/include'

BW2_PROBE_C = textwrap.dedent(r'''
#include "game_patches_ns2.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void runtime_fail(const char *message) {
    fprintf(stderr, "runtime_fail: %s\n", message);
    exit(3);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }

void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }

static int mfx_output_flag, mfx_upscale_flag, mfx_target_flag;
int mfxup_output_enabled(void) { return mfx_output_flag; }
void dm_gfx_set_flag(const char *name, int v) {
    if (!strcmp(name, "mfx_output")) mfx_output_flag = v;
    else if (!strcmp(name, "mfx_upscale")) mfx_upscale_flag = v;
    else if (!strcmp(name, "mfx_target")) mfx_target_flag = v;
    else { fprintf(stderr, "unexpected flag %s\n", name); exit(4); }
}

static unsigned failures;
#define CHECK(c, ...) do { \
    if (!(c)) { failures++; printf("FAIL:%d ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

static void check_enum_stability(void) {
    CHECK(OUTPUT_MODE_OFF == 0, "OFF=%d", OUTPUT_MODE_OFF);
    CHECK(OUTPUT_MODE_METALFX == 1, "METALFX=%d", OUTPUT_MODE_METALFX);
    CHECK(OUTPUT_MODE_NATIVE == 2, "NATIVE=%d", OUTPUT_MODE_NATIVE);
    CHECK(OUTPUT_MODE_NATIVE_METALFX == 3, "NATIVE_METALFX=%d", OUTPUT_MODE_NATIVE_METALFX);
    CHECK(OUTPUT_MODE_720P == 4, "720P=%d", OUTPUT_MODE_720P);
    CHECK(OUTPUT_MODE_NATIVE_4K == 5, "NATIVE_4K=%d", OUTPUT_MODE_NATIVE_4K);
    CHECK(OUTPUT_MODE_NATIVE_5K == 6, "NATIVE_5K=%d", OUTPUT_MODE_NATIVE_5K);
    CHECK(OUTPUT_MODE_NATIVE_4K_METALFX == 7, "NATIVE_4K_METALFX=%d", OUTPUT_MODE_NATIVE_4K_METALFX);
    CHECK(OUTPUT_MODE_NATIVE_6K == 8, "NATIVE_6K=%d", OUTPUT_MODE_NATIVE_6K);
    CHECK(OUTPUT_MODE_720P_METALFX == 9, "720P_METALFX=%d", OUTPUT_MODE_720P_METALFX);
    CHECK(OUTPUT_MODE_4K_TO_5K_METALFX == 10, "4K_TO_5K_METALFX=%d", OUTPUT_MODE_4K_TO_5K_METALFX);
    CHECK(OUTPUT_MODE_1080P == 11, "1080P=%d", OUTPUT_MODE_1080P);
    CHECK(OUTPUT_MODE_1080P_METALFX == 12, "1080P_METALFX=%d", OUTPUT_MODE_1080P_METALFX);
    CHECK(OUTPUT_MODE_LAST == OUTPUT_MODE_1080P_METALFX, "LAST=%d", OUTPUT_MODE_LAST);
}

static void check_round_trip(int mode, unsigned exp_w, unsigned exp_h, int exp_mfx, int exp_5k, const char *label) {
    unsigned w = 0, h = 0;
    CHECK(runtime_output_native(mode, &w, &h) && w == exp_w && h == exp_h,
          "%s: native=%ux%u want %ux%u", label, w, h, exp_w, exp_h);
    CHECK(runtime_output_mode_set(mode), "%s: mode_set refused", label);
    CHECK(runtime_output_mode() == mode, "%s: mode=%d want %d", label, runtime_output_mode(), mode);
    uint64_t cur = runtime_output_size_current();
    CHECK(cur == edition_canvas_pack(exp_w, exp_h), "%s: size=%ux%u want %ux%u",
          label, (unsigned)cur, (unsigned)(cur >> 32), exp_w, exp_h);
    CHECK(mfx_output_flag == exp_mfx && mfx_upscale_flag == exp_mfx,
          "%s: mfx=(%d,%d) want %d", label, mfx_output_flag, mfx_upscale_flag, exp_mfx);
    CHECK((mfx_target_flag != 0) == exp_5k, "%s: mfx_target=%#x want 5k=%d", label, mfx_target_flag, exp_5k);
}

int main(int argc, char **argv) {
    check_enum_stability();
    const char *scenario = argc > 1 ? argv[1] : "4k";
    static _Alignas(64) uint8_t page[64];
    memset(page, 0, sizeof page);

    if (!strcmp(scenario, "off")) {
        /* TOTK_OUTPUT_RES=0: capacity is 0; no modes offered, 1080p refused */
        atomic_store(&bw2_canvas_page, page);
        CHECK(runtime_output_modes() == 0, "TOTK_OUTPUT_RES=0 modes=%#x", runtime_output_modes());
        unsigned w = 0, h = 0;
        CHECK(!runtime_output_native(OUTPUT_MODE_1080P, &w, &h), "1080P native under TOTK_OUTPUT_RES=0");
        CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P), "1080P accepted under TOTK_OUTPUT_RES=0");
        CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P_METALFX), "1080P_METALFX accepted under TOTK_OUTPUT_RES=0");
        printf("pass: bw2 off (%u failures)\n", failures);
        return failures != 0;
    }

    /* Before bw2_canvas_page is installed, no mode is offered. */
    CHECK(runtime_output_modes() == 0, "modes before canvas=%#x", runtime_output_modes());
    CHECK(runtime_output_mode() == -1, "mode before canvas=%d", runtime_output_mode());
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P), "1080P before canvas");

    atomic_store(&bw2_canvas_page, page);
    const int five_k = !strcmp(scenario, "5k");
    const int want_modes =
        1 << OUTPUT_MODE_OFF | 1 << OUTPUT_MODE_METALFX |
        1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_720P_METALFX |
        1 << OUTPUT_MODE_1080P | 1 << OUTPUT_MODE_1080P_METALFX |
        1 << OUTPUT_MODE_NATIVE_4K | 1 << OUTPUT_MODE_4K_TO_5K_METALFX |
        (five_k ? 1 << OUTPUT_MODE_NATIVE_5K : 0);
    CHECK(runtime_output_modes() == want_modes, "modes=%#x want %#x", runtime_output_modes(), want_modes);
    CHECK(!(runtime_output_modes() & (1 << OUTPUT_MODE_NATIVE)), "NATIVE offered on bw2");
    CHECK(!(runtime_output_modes() & (1 << OUTPUT_MODE_NATIVE_METALFX)), "NATIVE_METALFX offered on bw2");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_NATIVE), "NATIVE accepted on bw2");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_NATIVE_METALFX), "NATIVE_METALFX accepted on bw2");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_LAST + 1), "out-of-range mode accepted");
    CHECK(!runtime_output_mode_set(-1), "negative mode accepted");

    /* Default state: the game's own 2560x1440 */
    CHECK(runtime_output_mode() == OUTPUT_MODE_OFF, "default mode=%d", runtime_output_mode());
    CHECK(runtime_output_size_current() == edition_canvas_pack(2560, 1440), "default size");

    /* Round-trip every mode and verify transitions clear stale MetalFX/5K state */
    check_round_trip(OUTPUT_MODE_720P, 1280, 720, 0, 0, "720p");
    check_round_trip(OUTPUT_MODE_720P_METALFX, 1280, 720, 1, 0, "720p+mfx");
    check_round_trip(OUTPUT_MODE_1080P, 1920, 1080, 0, 0, "1080p");
    check_round_trip(OUTPUT_MODE_1080P_METALFX, 1920, 1080, 1, 0, "1080p+mfx");
    check_round_trip(OUTPUT_MODE_1080P, 1920, 1080, 0, 0, "1080p after 1080p+mfx");
    check_round_trip(OUTPUT_MODE_4K_TO_5K_METALFX, 3840, 2160, 0, 1, "4k->5k");
    check_round_trip(OUTPUT_MODE_1080P, 1920, 1080, 0, 0, "1080p clears 5k target");
    check_round_trip(OUTPUT_MODE_1080P_METALFX, 1920, 1080, 1, 0, "1080p+mfx again");
    check_round_trip(OUTPUT_MODE_OFF, 2560, 1440, 0, 0, "own 2560x1440");
    check_round_trip(OUTPUT_MODE_METALFX, 2560, 1440, 1, 0, "own 2560x1440+mfx");
    check_round_trip(OUTPUT_MODE_NATIVE_4K, 3840, 2160, 0, 0, "4k");
    if (five_k) {
        check_round_trip(OUTPUT_MODE_NATIVE_5K, 5120, 2880, 0, 0, "5k");
    } else {
        CHECK(!runtime_output_mode_set(OUTPUT_MODE_NATIVE_5K), "5k accepted without native-5k mark");
    }

    /* Custom window canvas returns -1, then switching back to 1080p+MetalFX works */
    CHECK(runtime_output_canvas_set(1600, 900) && runtime_output_mode() == -1 && !mfx_output_flag && !mfx_target_flag,
          "custom canvas 1600x900");
    check_round_trip(OUTPUT_MODE_1080P_METALFX, 1920, 1080, 1, 0, "1080p+mfx after custom canvas");

    printf("pass: bw2 %s (%u failures)\n", scenario, failures);
    return failures != 0;
}
''')

TK2_PROBE_C = textwrap.dedent(r'''
#include "game_patches_ns2.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void runtime_fail(const char *message) {
    fprintf(stderr, "runtime_fail: %s\n", message);
    exit(3);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }
void vr_resolution(int *w, int *h) { *w = 0; *h = 0; }

static int mfx_output_flag, mfx_upscale_flag, mfx_target_flag;
int mfxup_output_enabled(void) { return mfx_output_flag; }
void dm_gfx_set_flag(const char *name, int v) {
    if (!strcmp(name, "mfx_output")) mfx_output_flag = v;
    else if (!strcmp(name, "mfx_upscale")) mfx_upscale_flag = v;
    else if (!strcmp(name, "mfx_target")) mfx_target_flag = v;
}

static unsigned failures;
#define CHECK(c, ...) do { \
    if (!(c)) { failures++; printf("FAIL:%d ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

int main(void) {
    CHECK(EDITION_OWN_IS_2K == 0, "tk2 EDITION_OWN_IS_2K=%d", EDITION_OWN_IS_2K);
    static _Alignas(64) uint8_t page[64];
    memset(page, 0, sizeof page);
    atomic_store((_Atomic uint64_t *)(void *)(page + TK2_PAGE_OWN), edition_canvas_pack(2048, 1152));
    atomic_store(&tk2_canvas_page, page);

    int modes = runtime_output_modes();
    CHECK(!(modes & (1 << OUTPUT_MODE_1080P)), "tk2 offered 1080P: %#x", modes);
    CHECK(!(modes & (1 << OUTPUT_MODE_1080P_METALFX)), "tk2 offered 1080P_METALFX: %#x", modes);
    CHECK((modes & (1 << OUTPUT_MODE_NATIVE)) && (modes & (1 << OUTPUT_MODE_NATIVE_METALFX)),
          "tk2 missing 2K modes: %#x", modes);
    unsigned w = 0, h = 0;
    CHECK(!runtime_output_native(OUTPUT_MODE_1080P, &w, &h), "tk2 native 1080P");
    CHECK(!runtime_output_native(OUTPUT_MODE_1080P_METALFX, &w, &h), "tk2 native 1080P_METALFX");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P), "tk2 accepted 1080P");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P_METALFX), "tk2 accepted 1080P_METALFX");

    /* Even if tk2's own size becomes 1920x1080, runtime_output_mode() stays OUTPUT_MODE_OFF. */
    atomic_store((_Atomic uint64_t *)(void *)(page + TK2_PAGE_OWN), edition_canvas_pack(1920, 1080));
    CHECK(runtime_output_mode() == OUTPUT_MODE_OFF, "tk2 own 1920x1080 mode=%d", runtime_output_mode());
    CHECK(runtime_output_canvas_set(1920, 1080), "tk2 canvas 1920x1080");
    CHECK(runtime_output_mode() == OUTPUT_MODE_OFF, "tk2 canvas 1920x1080 matching own=%d", runtime_output_mode());

    printf("pass: tk2 unchanged (%u failures)\n", failures);
    return failures != 0;
}
''')

SWITCH1_PROBE_C = textwrap.dedent(r'''
#include "runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void settings_test_output_init(void);
void settings_test_output_cap(unsigned w, unsigned h);

_Noreturn void runtime_fail(const char *message) {
    fprintf(stderr, "runtime_fail: %s\n", message);
    exit(3);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }
void runtime_oe_push_message(uint32_t message) { (void)message; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }
int mfxup_enabled(void) { return 0; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }
int vr_active(void) { return 0; }
void vr_resolution(int *w, int *h) { *w = 0; *h = 0; }
int runtime_metalfx_5k_output(void) { return 0; }
void dm_gfx_fx_set(int i, int on) { (void)i; (void)on; }

static unsigned failures;
#define CHECK(c, ...) do { \
    if (!(c)) { failures++; printf("FAIL:%d ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

int main(void) {
    settings_test_output_init();
    settings_test_output_cap(2560, 1440);
    int modes = runtime_output_modes();
    CHECK(!(modes & (1 << OUTPUT_MODE_1080P)), "Switch 1 offered OUTPUT_MODE_1080P: %#x", modes);
    CHECK(!(modes & (1 << OUTPUT_MODE_1080P_METALFX)), "Switch 1 offered OUTPUT_MODE_1080P_METALFX: %#x", modes);
    unsigned w = 0, h = 0;
    CHECK(!runtime_output_native(OUTPUT_MODE_1080P, &w, &h), "Switch 1 native 1080P");
    CHECK(!runtime_output_native(OUTPUT_MODE_1080P_METALFX, &w, &h), "Switch 1 native 1080P_METALFX");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P), "Switch 1 accepted 1080P");
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_1080P_METALFX), "Switch 1 accepted 1080P_METALFX");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_OFF) && runtime_output_mode() == OUTPUT_MODE_OFF, "Switch 1 OFF");
    printf("pass: switch1 unchanged (%u failures)\n", failures);
    return failures != 0;
}
''')

SETTINGS_BW2_PROBE_M = textwrap.dedent(r'''
#import <AppKit/AppKit.h>
#include "frontend.m"
#include "game_patches_ns2.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void runtime_fail(const char *message) {
    fprintf(stderr, "runtime_fail: %s\n", message);
    exit(3);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }

static int fakeMfxOutput, fakeMfxUpscale, fakeMfxTarget;
int mfxup_output_enabled(void) { return fakeMfxOutput; }
void dm_gfx_set_flag(const char *name, int v) {
    if (!strcmp(name, "mfx_output")) fakeMfxOutput = v;
    else if (!strcmp(name, "mfx_upscale")) fakeMfxUpscale = v;
    else if (!strcmp(name, "mfx_target")) fakeMfxTarget = v;
}

static char savedOutput[32];
int runtime_setting_word(const char *name, char *word, size_t size) {
    if (!strcmp(name, "graphics-output.txt") && savedOutput[0]) {
        snprintf(word, size, "%s", savedOutput);
        return 1;
    }
    return 0;
}
void runtime_setting_save(const char *name, const char *word, const char *what) {
    (void)what;
    if (!strcmp(name, "graphics-output.txt")) snprintf(savedOutput, sizeof savedOutput, "%s", word);
}
int runtime_shared_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_shared_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }
void runtime_setting_remove(const char *name) { (void)name; }
void runtime_setting_dir(char *out, size_t size) { snprintf(out, size, "%s", "/tmp"); }
int fps_overlay_hud_mode(void) { return 0; }
void fps_overlay_set_hud_mode(int m) { (void)m; }
int nvn_fps_lock(void) { return 0; }
void nvn_fps_lock_set(int fps) { (void)fps; }
int mfx_requested(void) { return 0; }
int taa_enabled(void) { return 0; }
int taa_fast_enabled(void) { return 0; }
void taa_set(int on) { (void)on; }
void taa_set_fast(int on) { (void)on; }
void dm_gfx_ssao_start(int pct) { (void)pct; }
int dm_gfx_ssao_locked(void) { return 0; }
int dm_gfx_ssao_live(void) { return 0; }
void dm_gfx_ssao_set(int pct) { (void)pct; }
void dm_gfx_aniso_start(int n) { (void)n; }
int dm_gfx_aniso_locked(void) { return 0; }
int dm_gfx_aniso(void) { return 0; }
void dm_gfx_aniso_set(int n) { (void)n; }
void dm_gfx_keepalive_start(int on) { (void)on; }
int dm_gfx_keepalive_locked(void) { return 0; }
int dm_gfx_keepalive(void) { return 1; }
void dm_gfx_keepalive_set(int on) { (void)on; }
int vr_enabled(void) { return 0; }
int runtime_gamepad_type(int *d) { if (d) *d = -1; return 0; }
int runtime_gamepad_type_set(int t) { return t; }
int runtime_gamepad_background_enabled(void) { return 0; }
void runtime_gamepad_background_set(int on) { (void)on; }
int runtime_triggers_available(void) { return 0; }
int runtime_triggers_locked(void) { return 0; }
int runtime_triggers_choice(void) { return 0; }
void runtime_triggers_choose(int on) { (void)on; }
int runtime_haptics_available(void) { return 0; }
int runtime_haptics_locked(void) { return 0; }
int runtime_haptics_choice(void) { return 0; }
void runtime_haptics_choose(int on) { (void)on; }
int runtime_moves_available(void) { return 0; }
int runtime_moves_locked(void) { return 0; }
int runtime_moves_choice(void) { return 0; }
void runtime_moves_choose(int on) { (void)on; }
int runtime_l2_deadzone(void) { return 10; }
int runtime_l2_deadzone_locked(void) { return 0; }
void runtime_l2_deadzone_set(int p) { (void)p; }
int runtime_mouse_enabled(void) { return 0; }
int runtime_mouse_set(int on) { return on; }
int runtime_mouse_sensitivity(void) { return 50; }
int runtime_mouse_sensitivity_locked(void) { return 0; }
void runtime_mouse_sensitivity_set(int v) { (void)v; }
int runtime_feedback_locked(int g) { (void)g; return 0; }
int runtime_feedback_present(int g) { (void)g; return 0; }
int runtime_feedback_choice(int g) { (void)g; return 0; }
void runtime_feedback_choose(int g, int on) { (void)g; (void)on; }
int runtime_rumble_gain_locked(void) { return 0; }
float runtime_rumble_gain(void) { return 1.0f; }
void runtime_rumble_gain_set(float g) { (void)g; }
void runtime_dsu_settings(RuntimeDSUSettings *out) { memset(out, 0, sizeof *out); }
void runtime_dsu_status(RuntimeDSUStatus *out) { memset(out, 0, sizeof *out); }
int runtime_dsu_apply(const RuntimeDSUSettings *s) { (void)s; return 0; }
int runtime_users_get(RuntimeUser *out, int max) { (void)out; (void)max; return 0; }
int runtime_users_active(RuntimeUser *out) { (void)out; return -1; }
int runtime_users_next(RuntimeUser *out) { (void)out; return -1; }
int runtime_users_choose(int i) { (void)i; return 0; }
int runtime_users_add(const char *name) { (void)name; return -1; }
int runtime_switch2_pro_available(void) { return 0; }
int runtime_switch2_pro_enabled(void) { return 0; }
void runtime_switch2_pro_set(int on) { (void)on; }
int runtime_switch2_pro_connected(void) { return 0; }
int runtime_switch2_pro_connecting(void) { return 0; }
int runtime_phone_connected(void) { return 0; }
int runtime_phone_port(void) { return 0; }
int dm_gfx_fx_count(void) { return 0; }
const char *dm_gfx_fx_id(int i) { (void)i; return ""; }
const char *dm_gfx_fx_name(int i, int english) { (void)i; (void)english; return ""; }
int dm_gfx_fx_available(int i) { (void)i; return 0; }
int dm_gfx_fx_on(int i) { (void)i; return 0; }
void dm_gfx_fx_set(int i, int on) { (void)i; (void)on; }
void dm_gfx_fxaa_set(int on) { (void)on; }
int dm_gfx_fxaa_quality(void) { return 0; }
void dm_gfx_fxaa_quality_set(int q) { (void)q; }
int dm_gfx_aa_method(void) { return 1; }
void dm_gfx_aa_method_set(int m) { (void)m; }
int dm_gfx_smaa_quality(void) { return 2; }
void dm_gfx_smaa_quality_set(int q) { (void)q; }
int dm_gfx_sharpen(void) { return 0; }
void dm_gfx_sharpen_set(int pct) { (void)pct; }
int runtime_auto_attach_available(void) { return 0; }
void dm_gfx_lut_set(int pct) { (void)pct; }
int dm_gfx_lut(void) { return 0; }
int dm_gfx_lut_file(void) { return 0; }
int dm_gfx_botw_fxaa_replaced(void) { return 0; }
const char *runtime_phone_address(void) { return ""; }

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        static _Alignas(64) uint8_t page[64];
        memset(page, 0, sizeof page);
        atomic_store(&bw2_canvas_page, page);

        window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 720)
                                             styleMask:NSWindowStyleMaskTitled
                                               backing:NSBackingStoreBuffered
                                                 defer:NO];
        window.alphaValue = 0; window.hasShadow = NO; window.ignoresMouseEvents = YES;

        NSArray<TOTKSettingRow *> *rows = settings_rows();
        TOTKSettingRow *resRow = nil;
        for (TOTKSettingRow *r in rows) {
            if ([r.title isEqualToString:@"Resolution"] || [r.title isEqualToString:@"分辨率"]) {
                resRow = r;
                break;
            }
        }
        assert(resRow != nil);
        NSArray<NSNumber *> *wantValues = @[
            @(OUTPUT_MODE_720P), @(OUTPUT_MODE_720P_METALFX),
            @(OUTPUT_MODE_1080P), @(OUTPUT_MODE_1080P_METALFX),
            @(OUTPUT_MODE_OFF), @(OUTPUT_MODE_METALFX),
            @(OUTPUT_MODE_NATIVE_4K), @(OUTPUT_MODE_4K_TO_5K_METALFX),
        ];
        assert([resRow.values isEqualToArray:wantValues]);

        int isEn = TOTK_UI(0, 1);
        NSArray<NSString *> *wantTitles = isEn
            ? @[@"720p", @"720p + MetalFX upscaling",
                @"1080p", @"1080p + MetalFX upscaling",
                @"The game's own (2560×1440)", @"2560×1440 + MetalFX upscaling",
                @"Native 4K (3840×2160)", @"4K + MetalFX to 5K"]
            : @[@"720p", @"720p + MetalFX 放大",
                @"1080p", @"1080p + MetalFX 放大",
                @"游戏原尺寸（2560×1440）", @"2560×1440 + MetalFX 放大",
                @"原生 4K（3840×2160）", @"4K + MetalFX 放大到 5K"];
        assert([resRow.choices isEqualToArray:wantTitles]);

        /* Exercise settings_window_for() for 1080p and 1080p + MetalFX (logs render WxH to stderr). */
        settings_window_for(OUTPUT_MODE_1080P);
        settings_window_for(OUTPUT_MODE_1080P_METALFX);

        /* Exercise graphics-output.txt restore for 11 (1080p) and 12 (1080p + MetalFX). */
        snprintf(savedOutput, sizeof savedOutput, "%d", OUTPUT_MODE_1080P);
        settingsPendingOutput = -1;
        settings_restore_begin();
        assert(settingsPendingOutput == OUTPUT_MODE_1080P);
        settings_restore_ready();
        assert(runtime_output_mode() == OUTPUT_MODE_1080P && !fakeMfxOutput && !fakeMfxUpscale);

        snprintf(savedOutput, sizeof savedOutput, "%d", OUTPUT_MODE_1080P_METALFX);
        settingsPendingOutput = -1;
        settings_restore_begin();
        assert(settingsPendingOutput == OUTPUT_MODE_1080P_METALFX);
        settings_restore_ready();
        assert(runtime_output_mode() == OUTPUT_MODE_1080P_METALFX && fakeMfxOutput && fakeMfxUpscale);

        /* Picking via row callback saves the integer enum value cleanly. */
        savedOutput[0] = 0;
        resRow.set(OUTPUT_MODE_1080P);
        assert(!strcmp(savedOutput, "11") && resRow.get() == OUTPUT_MODE_1080P);
        resRow.set(OUTPUT_MODE_1080P_METALFX);
        assert(!strcmp(savedOutput, "12") && resRow.get() == OUTPUT_MODE_1080P_METALFX);

        printf("pass: bw2 settings panel (%s)\n", isEn ? "en" : "zh");
        return 0;
    }
}
''')


@unittest.skipUnless(sys.platform == 'darwin', 'macOS compiler and AppKit required')
class Bw21080pMode(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.compiler = shutil.which('clang') or shutil.which('cc')
        if not cls.compiler:
            raise unittest.SkipTest('A C compiler is required')
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def compile_and_check(self, name, source, extra_flags, sources=()):
        src = self.dir / f'{name}.c'
        if name.endswith('_m'):
            src = self.dir / f'{name}.m'
        src.write_text(source)
        exe = self.dir / name
        cmd = [
            self.compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
            '-I' + str(TOTK / 'runtime'), '-I' + str(GFX_INCLUDE),
            *extra_flags, str(src), *sources, '-o', str(exe),
        ]
        build = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        self.assertEqual(build.returncode, 0, f'compile {name} failed:\n{build.stdout}\n{build.stderr}')
        return exe

    def test_bw2_canvas_and_enum_stability(self):
        exe = self.compile_and_check('bw2_probe', BW2_PROBE_C, ['-DGAME_BOTW2=1', '-DGAME_NS2=1', '-framework', 'CoreFoundation'])
        env = {k: v for k, v in os.environ.items() if k != 'TOTK_OUTPUT_RES'}

        run_4k = subprocess.run([str(exe), '4k'], cwd=self.dir, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(run_4k.returncode, 0, run_4k.stdout + run_4k.stderr)
        self.assertIn('pass: bw2 4k (0 failures)', run_4k.stdout)

        with tempfile.TemporaryDirectory() as app:
            mark = Path(app) / 'extracted/bw2/native-5k'
            mark.parent.mkdir(parents=True)
            mark.write_text('5120x2880\n')
            run_5k = subprocess.run([str(exe), '5k'], cwd=app, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(run_5k.returncode, 0, run_5k.stdout + run_5k.stderr)
        self.assertIn('pass: bw2 5k (0 failures)', run_5k.stdout)

        run_off = subprocess.run([str(exe), 'off'], cwd=self.dir, env={**env, 'TOTK_OUTPUT_RES': '0'},
                                 capture_output=True, text=True, timeout=30)
        self.assertEqual(run_off.returncode, 0, run_off.stdout + run_off.stderr)
        self.assertIn('pass: bw2 off (0 failures)', run_off.stdout)

    def test_tk2_unchanged(self):
        exe = self.compile_and_check(
            'tk2_probe', TK2_PROBE_C,
            ['-DGAME_TOTK2=1', '-DGAME_NS2=1', '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip'],
        )
        env = {k: v for k, v in os.environ.items() if k != 'TOTK_OUTPUT_RES'}
        run = subprocess.run([str(exe)], cwd=self.dir, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('pass: tk2 unchanged (0 failures)', run.stdout)

    def test_switch1_games_unchanged(self):
        fixture = str(ROOT / 'tests/settings_output_fixture.c')
        for label, defines in (
            ('botw160', ['-DGAME_BOTW=1', '-DGAME_BOTW160=1']),
            ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1']),
            ('totk_v143', ['-DTOTK_GAME_V143=1']),
            ('totk_v121', ['-DTOTK_GAME_V121=1']),
            ('totk_v0', []),
        ):
            with self.subTest(game=label):
                exe = self.compile_and_check(
                    f's1_{label}', SWITCH1_PROBE_C,
                    [*defines, '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip'],
                    sources=[fixture],
                )
                env = {k: v for k, v in os.environ.items() if k != 'TOTK_OUTPUT_RES'}
                run = subprocess.run([str(exe)], cwd=self.dir, env=env, capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn('pass: switch1 unchanged (0 failures)', run.stdout)

    def test_bw2_settings_menu_order_window_and_persistence(self):
        exe = self.compile_and_check(
            'settings_bw2_probe_m',
            SETTINGS_BW2_PROBE_M,
            [
                '-fobjc-arc', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip',
                '-framework', 'Cocoa', '-framework', 'QuartzCore', '-framework', 'CoreGraphics', '-framework', 'CoreText',
            ],
        )
        base_env = {k: v for k, v in os.environ.items()
                    if k not in ('TOTK_OUTPUT_RES', 'TOTK_MFX_OUTPUT', 'TOTK_MFX_UPSCALE', 'TOTK_UI_LANG')}
        for lang in ('en', 'zh'):
            with self.subTest(lang=lang):
                run = subprocess.run([str(exe)], cwd=self.dir, env={**base_env, 'TOTK_UI_LANG': lang},
                                     capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn(f'pass: bw2 settings panel ({lang})', run.stdout)
                self.assertIn('for render 1920x1080', run.stderr)
                self.assertIn('for render 2560x1440', run.stderr)


if __name__ == '__main__':
    unittest.main()
