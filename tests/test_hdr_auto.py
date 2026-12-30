"""The HDR / EDR choice off / on / auto (games/totk/runtime/hdr_auto.h, frontend.m front_hdr_auto): the settings probe's
hdr mode. No application, window, GPU or player data; the screen's potential EDR value comes from the probe."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / 'games/totk'
GFX = GAME / 'third_party/d2r_gfx/gfx/nvn'

NS2_HDR_PROBE = r'''
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#import <Cocoa/Cocoa.h>

#define TOTK_SCREENSHOT_PICTURE probe_shot
static void probe_shot(void (^cb)(CGImageRef img)) { cb(NULL); }
#include "frontend.m"

extern void *runtime_ns2_override(const char *name);
extern int ns2_hdr_output_active(void);

_Noreturn void runtime_fail(const char *m) { fprintf(stderr, "fail: %s\n", m); _exit(2); }
uint64_t runtime_now_ns(void) { return 1000000000ull; }
void runtime_input_key(unsigned c, int d) { (void)c; (void)d; }
void runtime_input_mouse(int b, int d) { (void)b; (void)d; }
void runtime_input_clear(void) {}
void runtime_input_clear_window(void) {}
uint64_t runtime_keyboard_buttons(void) { return 0; }
void runtime_keymap_get(struct KeyMap *m) { memset(m, 0, sizeof *m); }
void runtime_keymap_set(const struct KeyMap *m) { (void)m; }
void runtime_keymap_reset(void) {}
void runtime_oe_push_message(uint32_t m) { (void)m; }
void hle_bind_system_event(void *e, int a) { (void)e; (void)a; }
void hle_signal_system_event(void *e) { (void)e; }
uint64_t dm_nvn_frame_count(void) { return 0; }
int runtime_fs_save_busy(void) { return 0; }
void runtime_cloud_save_quit(void) {}
void runtime_gamepad_start(void) {}
void runtime_gamepad_focus(int on) { (void)on; }
void runtime_gamepad_text_capture(int on) { (void)on; }
void runtime_gamepad_text_read(RuntimeGamepadState *o) { memset(o, 0, sizeof *o); }
void runtime_gamepad_settings_enable(int e) { (void)e; }
int runtime_gamepad_settings_requested(void) { return 0; }
int runtime_gamepad_settings_button(void) { return -1; }
void runtime_gamepad_settings_button_set(int p) { (void)p; }
int runtime_gamepad_screenshot_button(void) { return -1; }
void runtime_gamepad_screenshot_button_set(int p) { (void)p; }
int runtime_gamepad_background_enabled(void) { return 0; }
void runtime_gamepad_background_set(int on) { (void)on; }
int runtime_gamepad_type_set(int t) { return t; }
int runtime_gamepad_type(int *d) { if (d) *d = -1; return 0; }
int runtime_gamepad_battery_percent(void) { return -1; }
int runtime_gamepad_battery_left_percent(void) { return -1; }
void runtime_controller_map_get(uint16_t *m, uint8_t *md) { (void)m; (void)md; }
void runtime_controller_map_set(const uint16_t *m, const uint8_t *md) { (void)m; (void)md; }
void runtime_controller_map_reset(void) {}
void runtime_mouse_set_hook(void (*h)(void)) { (void)h; }
void runtime_capture_set_hook(void (*h)(void)) { (void)h; }
int runtime_mouse_set(int on) { return on; }
int runtime_mouse_enabled(void) { return 0; }
void runtime_mouse_move(double dx, double dy) { (void)dx; (void)dy; }
void runtime_mouse_button(int b, int d) { (void)b; (void)d; }
void runtime_mouse_release(void) {}
int runtime_mouse_sensitivity(void) { return 50; }
int runtime_mouse_sensitivity_locked(void) { return 0; }
void runtime_mouse_sensitivity_set(int v) { (void)v; }
int runtime_l2_deadzone(void) { return 10; }
int runtime_l2_deadzone_locked(void) { return 0; }
void runtime_l2_deadzone_set(int v) { (void)v; }
int runtime_feedback_locked(int g) { (void)g; return 0; }
int runtime_feedback_present(int g) { (void)g; return 0; }
int runtime_feedback_choice(int g) { (void)g; return 0; }
void runtime_feedback_choose(int g, int o) { (void)g; (void)o; }
int runtime_rumble_gain_locked(void) { return 0; }
float runtime_rumble_gain(void) { return 1; }
void runtime_rumble_gain_set(float g) { (void)g; }
int runtime_haptics_available(void) { return 0; }
int runtime_haptics_locked(void) { return 0; }
int runtime_haptics_choice(void) { return 0; }
void runtime_haptics_choose(int o) { (void)o; }
int runtime_moves_available(void) { return 0; }
int runtime_moves_locked(void) { return 0; }
int runtime_moves_choice(void) { return 0; }
void runtime_moves_choose(int o) { (void)o; }
int runtime_auto_attach_available(void) { return 0; }
int runtime_auto_attach_locked(void) { return 0; }
int runtime_auto_attach_choice(void) { return 0; }
void runtime_auto_attach_choose(int o) { (void)o; }
int runtime_triggers_available(void) { return 0; }
int runtime_triggers_locked(void) { return 0; }
int runtime_triggers_choice(void) { return 0; }
void runtime_triggers_choose(int o) { (void)o; }
void runtime_triggers_release(void) {}
int runtime_amiibo_count(void) { return 0; }
const char *runtime_amiibo_name(int i) { (void)i; return ""; }
int runtime_amiibo_current(void) { return -1; }
void runtime_amiibo_place(int i) { (void)i; }
int runtime_users_get(RuntimeUser *o, int n) { (void)o; (void)n; return 0; }
int runtime_users_active(RuntimeUser *o) { (void)o; return -1; }
int runtime_users_next(RuntimeUser *o) { memset(o, 0, sizeof *o); return 0; }
int runtime_users_choose(int i) { (void)i; return 0; }
int runtime_users_add(const char *n) { (void)n; return -1; }
int runtime_users_rename(int i, const char *n) { (void)i; (void)n; return -1; }
int runtime_users_delete(int i) { (void)i; return -1; }
void runtime_dsu_settings(RuntimeDSUSettings *s) { memset(s, 0, sizeof *s); }
void runtime_dsu_status(RuntimeDSUStatus *s) { memset(s, 0, sizeof *s); }
int runtime_dsu_apply(const RuntimeDSUSettings *s) { (void)s; return 0; }
void fps_overlay_set_hud_mode(int m) { (void)m; }
int fps_overlay_hud_mode(void) { return HUD_MODE_ALL; }
int fps_overlay_full_hud(void) { return 1; }
int fps_overlay_value(void) { return 60; }
int hud_compact(void) { return 1; }
int hud_snapshot(int l, char *o, size_t n, int *h) { (void)l; (void)o; (void)n; (void)h; return 0; }
int hud_line_shown(int l) { (void)l; return 1; }
int dm_gfx_fps_now(int *g) { if (g) *g = 0; return 60; }
void dm_gfx_set_flag(const char *n, int v) { (void)n; (void)v; }
void dm_gfx_ssao_start(int p) { (void)p; }
int dm_gfx_ssao_locked(void) { return 0; }
int dm_gfx_ssao_live(void) { return 1; }
void dm_gfx_ssao_set(int p) { (void)p; }
void dm_gfx_aniso_start(int n) { (void)n; }
int dm_gfx_aniso_locked(void) { return 0; }
int dm_gfx_aniso(void) { return 0; }
void dm_gfx_aniso_set(int n) { (void)n; }
void dm_gfx_keepalive_start(int o) { (void)o; }
int dm_gfx_keepalive_locked(void) { return 0; }
int dm_gfx_keepalive(void) { return 1; }
void dm_gfx_keepalive_set(int o) { (void)o; }
int dm_gfx_fx_count(void) { return 0; }
void dm_gfx_lut_set(int p) { (void)p; }
int dm_gfx_lut(void) { return 0; }
int dm_gfx_lut_file(void) { return -1; }
int dm_gfx_botw_fxaa_replaced(void) { return 0; }
const char *dm_gfx_fx_id(int i) { (void)i; return ""; }
const char *dm_gfx_fx_name(int i, int e) { (void)i; (void)e; return ""; }
int dm_gfx_fx_available(int i) { (void)i; return 0; }
int dm_gfx_fx_on(int i) { (void)i; return 1; }
void dm_gfx_fx_set(int i, int o) { (void)i; (void)o; }
double runtime_lod_scale(void) { return 1; }
void runtime_lod_scale_set(double k) { (void)k; }
int runtime_lod_scale_locked(void) { return 0; }
double runtime_far_scale(void) { return 1; }
void runtime_far_scale_set(double k) { (void)k; }
int runtime_far_scale_locked(void) { return 0; }
double runtime_fov_scale(void) { return 1; }
void runtime_fov_scale_set(double k) { (void)k; }
int runtime_fov_scale_locked(void) { return 0; }
int runtime_fov_available(void) { return 1; }
double runtime_shadow_scale(void) { return 1; }
void runtime_shadow_scale_set(double k) { (void)k; }
int runtime_shadow_scale_locked(void) { return 0; }
void runtime_dof_set(int o) { (void)o; }
int runtime_dof_on(void) { return 1; }
void dm_gfx_fxaa_set(int o) { (void)o; }
int dm_gfx_fxaa_on(void) { return 1; }
void dm_gfx_sharpen_set(int p) { (void)p; }
int dm_gfx_sharpen(void) { return 0; }
void dm_gfx_smaa_set(int o) { (void)o; }
int dm_gfx_smaa_on(void) { return 0; }
int dm_gfx_smaa_quality(void) { return 2; }
void dm_gfx_smaa_quality_set(int q) { (void)q; }
int dm_gfx_aa_method(void) { return 1; }
void dm_gfx_aa_method_set(int m) { (void)m; }
int dm_gfx_fxaa_quality(void) { return 0; }
void dm_gfx_fxaa_quality_set(int q) { (void)q; }
int nvn_fps_lock(void) { return 0; }
void nvn_fps_lock_set(int f) { (void)f; }
int mfx_requested(void) { return MFX_OFF; }
int taa_enabled(void) { return 0; }
void taa_set(int o) { (void)o; }
void taa_set_fast(int o) { (void)o; }
int taa_fast_enabled(void) { return 0; }
int mfxup_output_enabled(void) { return 0; }
int runtime_output_modes(void) { return (1 << OUTPUT_MODE_OFF); }
int runtime_output_mode(void) { return OUTPUT_MODE_OFF; }
int runtime_output_mode_set(int m) { (void)m; return 1; }
int runtime_output_native(int m, unsigned *w, unsigned *h) { (void)m; *w = 1920; *h = 1080; return 1; }
int runtime_output_canvas_max(unsigned *w, unsigned *h) { *w = 2560; *h = 1440; return 1; }
int runtime_output_canvas_set(unsigned w, unsigned h) { (void)w; (void)h; return 1; }
uint64_t runtime_output_size_current(void) { return 1920ull | (1080ull << 32); }
int vr_enabled(void) { return 0; }
int vr_streamer_managed(void) { return 0; }
void vr_resolution(int *w, int *h) { *w = *h = 0; }
void vr_stream_resolution(int *w, int *h) { *w = *h = 0; }
int vr_set_resolution(int w, int h) { (void)w; (void)h; return 0; }
int vr_first_person(void) { return 0; }
void vr_set_first_person(int o) { (void)o; }
int vr_offset_cm(int a) { (void)a; return 0; }
void vr_set_offset_cm(int a, int c) { (void)a; (void)c; }
int vr_mirror_mode(void) { return 0; }
void vr_set_mirror_mode(int o) { (void)o; }
int vr_quest_view(void) { return 0; }
void vr_set_quest_view(int o) { (void)o; }
int vr_quest_zoom(void) { return 2; }
void vr_set_quest_zoom(int x) { (void)x; }
int vr_eye_spring_ms(void) { return 0; }
void vr_set_eye_spring_ms(int m) { (void)m; }
int vr_afr(void) { return 0; }
void vr_set_afr(int o) { (void)o; }
int vr_ipd_pct(void) { return 100; }
void vr_set_ipd_pct(int p) { (void)p; }
int vr_6dof(void) { return 0; }
void vr_set_6dof(int o) { (void)o; }
int vr_snap_ms(void) { return 0; }
void vr_set_snap_ms(int m) { (void)m; }
int vr_motion(void) { return 0; }
void vr_set_motion(int o) { (void)o; }
int runtime_camera_distance_available(void) { return 0; }
int runtime_camera_distance_cm(void) { return 0; }
void runtime_camera_distance_set(int c) { (void)c; }
void fps_board_start(void) {}
void fps_board_reset(void) {}
int fps_board_counting(void) { return 0; }
int fps_board_snapshot(fps_board_stats *s) { (void)s; return 0; }
void mtl_board_view(int *ow, int *oh, int *sw, int *sh, int *m) { *ow = *oh = *sw = *sh = *m = 0; }
void nvn_board_pacing(int *l, int *i) { *l = *i = 0; }
int mtl_display_hz(void) { return 60; }
int runtime_cheats_count(void) { return 0; }
const char *runtime_cheats_name(int i) { (void)i; return ""; }
int runtime_cheats_on(int i) { (void)i; return 0; }
int runtime_cheats_set(int i, int o) { (void)i; return o; }
int runtime_cheats_reload(void) { return 0; }
const char *runtime_cheats_build_id(void) { return ""; }
int runtime_cheats_path(char *out, size_t n, const char *suffix) { (void)out; (void)n; (void)suffix; return 0; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
void runtime_aspect_fullscreen(int on) { (void)on; }
float runtime_aspect_now(void) { return 0; }
float runtime_aspect_ratio(void) { return 16.0f / 9.0f; }
float runtime_aspect_start(void) { return 16.0f / 9.0f; }
int runtime_aspect_auto_available(void) { return 0; }
int runtime_aspect_auto(void) { return 0; }
int runtime_aspect_set_ratio(float r) { (void)r; return 0; }
int runtime_aspect_set_auto(void) { return 0; }
int runtime_aspect_locked(void) { return 0; }
void mtl_hud_safe_top(int top) { (void)top; }

static char testDir[1024];
int runtime_setting_word(const char *name, char *word, size_t size) {
    char path[2048]; snprintf(path, sizeof path, "%s/%s", testDir, name);
    FILE *f = fopen(path, "r"); if (!f) return 0;
    size_t n = fread(word, 1, size - 1, f); fclose(f); word[n] = 0;
    return n > 0;
}
void runtime_setting_save(const char *name, const char *word, const char *what) {
    (void)what;
    char path[2048]; snprintf(path, sizeof path, "%s/%s", testDir, name);
    FILE *f = fopen(path, "w"); assert(f); fprintf(f, "%s\n", word); fclose(f);
}
int runtime_shared_setting_word(const char *name, char *word, size_t size) { return runtime_setting_word(name, word, size); }
void runtime_shared_setting_save(const char *name, const char *word, const char *what) { runtime_setting_save(name, word, what); }
void runtime_setting_remove(const char *name) {
    char path[2048]; snprintf(path, sizeof path, "%s/%s", testDir, name); unlink(path);
}

typedef uint32_t (*ViHdrStatusFn)(uint8_t *on, uint32_t *fmt, uint16_t *peak, const void *disp);

static TOTKSettingRow *find_row(NSArray<TOTKSettingRow *> *rows, NSString *title) {
    for (TOTKSettingRow *r in rows) if ([r.title isEqualToString:title]) return r;
    return nil;
}

int main(int argc, char **argv) { @autoreleasepool {
    assert(argc == 2);
    snprintf(testDir, sizeof testDir, "%s", argv[1]);
    setenv("TOTK_UI_LANG", "en", 1);
    unsetenv("TOTK_HDR");
    unsetenv("TOTK_HDR_CONTROL");

    ViHdrStatusFn vi_hdr = (ViHdrStatusFn)runtime_ns2_override(
        "_ZN2nn2vi21QueryDisplayHdrStatusEPbPNS0_15HdrOutputFormatEPtPKNS0_7DisplayE");
    assert(vi_hdr != NULL);
    uint8_t on = 99; uint32_t fmt = 99; uint16_t peak = 99;

#ifdef GAME_TOTK2
    assert(totk_hdr_available());
    assert(SETTINGS_HDR_ROWS == 3);

    /* Off: EDR off, native off, VI reports SDR. */
    setenv("TOTK_HDR", "0", 1); front_hdr_init();
    front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
    assert(front_hdr_choice() == HDR_CHOICE_OFF && !front_hdr_enabled() && !front_hdr_native_enabled());
    assert(vi_hdr(&on, &fmt, &peak, NULL) == 0 && on == 0 && fmt == 0 && peak == 0 && !ns2_hdr_output_active());

    /* BT.2446 (TOTK_HDR=auto): EDR on when potential > 1, native off, VI still reports SDR. */
    setenv("TOTK_HDR", "auto", 1); front_hdr_init();
    front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
    assert(front_hdr_choice() == HDR_CHOICE_AUTO && front_hdr_enabled() && !front_hdr_native_enabled());
    assert(fabsf(front_hdr_headroom() - 2.5f) < 0.01f && fabsf(front_hdr_potential() - 4.0f) < 0.01f);
    assert(vi_hdr(&on, &fmt, &peak, NULL) == 0 && on == 0 && fmt == 0 && peak == 0 && !ns2_hdr_output_active());
    front_hdr_auto(1.0, "probe SDR"); front_hdr_draw_for(1.0, 1.0, "probe SDR");
    assert(!front_hdr_enabled() && !front_hdr_native_enabled());

    /* Game's HDR (TOTK_HDR=1): EDR on and native on when potential > 1, VI reports HDR + peak nits; off on SDR screen. */
    setenv("TOTK_HDR", "1", 1); front_hdr_init();
    front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
    assert(front_hdr_choice() == HDR_CHOICE_ON && front_hdr_enabled() && front_hdr_native_enabled());
    assert(vi_hdr(&on, &fmt, &peak, NULL) == 0 && on == 1 && fmt == 1 && peak == 812 && ns2_hdr_output_active());

    /* Mid-session toggle off or to BT.2446 without a new VI query: ns2_hdr_output_active() stays 1 (the game still
       outputs 10-bit PQ), while front_hdr_enabled() / front_hdr_headroom() follow the new output setting. */
    front_hdr_apply(HDR_CHOICE_OFF);
    front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
    assert(ns2_hdr_output_active() == 1);
    assert(!front_hdr_enabled() && !front_hdr_native_enabled() && fabsf(front_hdr_headroom() - 1.0f) < 0.01f);
    front_hdr_apply(HDR_CHOICE_AUTO);
    front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
    assert(ns2_hdr_output_active() == 1);
    assert(front_hdr_enabled() && !front_hdr_native_enabled() && fabsf(front_hdr_headroom() - 2.5f) < 0.01f);
    front_hdr_apply(HDR_CHOICE_ON);

    front_hdr_auto(1.0, "probe SDR"); front_hdr_draw_for(1.0, 1.0, "probe SDR");
    assert(!front_hdr_enabled() && !front_hdr_native_enabled());
    assert(vi_hdr(&on, &fmt, &peak, NULL) == 0 && on == 0 && fmt == 0 && peak == 0 && !ns2_hdr_output_active());

    /* Stable FP16 EDR layer across Off/On and dynamic headroom updates. */
    if (@available(macOS 26.0, *)) {
        metalLayer = [CAMetalLayer layer];
        front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
        front_hdr_present_mode(1);
        assert(metalLayer.pixelFormat == MTLPixelFormatRGBA16Float && metalLayer.wantsExtendedDynamicRangeContent);
        assert(fabs(metalLayer.contentsHeadroom - 4.0) < 0.01);
        front_hdr_present_headroom(5.0f);
        assert(fabs(metalLayer.contentsHeadroom - 5.0) < 0.01);
        front_hdr_present_mode(0);
        assert(metalLayer.pixelFormat == MTLPixelFormatRGBA16Float && metalLayer.wantsExtendedDynamicRangeContent);
        metalLayer = nil;
    }

    /* Settings rows: 3 HDR rows, including highlight boost persistence. */
    [NSApplication sharedApplication];
    unsetenv("TOTK_HDR");
    NSArray<TOTKSettingRow *> *rows = settings_rows();
    NSUInteger hdrCount = 0;
    for (TOTKSettingRow *r in rows) hdrCount += [r.title hasPrefix:@"HDR"];
    assert(hdrCount == SETTINGS_HDR_ROWS);
    TOTKSettingRow *modeRow = find_row(rows, @"HDR / EDR");
    TOTKSettingRow *whiteRow = find_row(rows, @"HDR game brightness");
    TOTKSettingRow *boostRow = find_row(rows, @"HDR highlight boost");
    assert(modeRow && whiteRow && boostRow);
    assert(([modeRow.choices isEqualToArray:@[@"Off", @"BT.2446 (SDR to HDR)", @"Game's HDR"]]));
    assert(boostRow.get() == 1000);
    boostRow.set(2000);
    assert(boostRow.get() == 2000);
    front_hdr_parameters_flush();
    char saved[32] = {0};
    assert(runtime_setting_word("hdr-pq-highlights.txt", saved, sizeof saved) && !strncmp(saved, "2", 1));
    front_hdr_parameters_load();
    assert(fabsf(front_hdr_parameter(TOTK_HDR_PQ_HIGHLIGHTS) - 2.0f) < 0.001f);
#else
    /* BotW NS2 (GAME_BOTW2) uses RenoDX scene-referred Mac HDR (2 rows, Off/Auto/On) and stays isolated from TK2's
       BT.2446 / VI native PQ / highlight-boost path: VI always reports SDR and the layer switches back to BGRA8 when Off. */
    [NSApplication sharedApplication];
    assert(totk_hdr_available());
    assert(SETTINGS_HDR_ROWS == 2);
    setenv("TOTK_HDR", "1", 1); front_hdr_init();
    front_hdr_auto(4.0, "probe XDR"); front_hdr_draw_for(4.0, 2.5, "probe XDR");
    assert(front_hdr_choice() == HDR_CHOICE_ON && front_hdr_enabled());
    assert(vi_hdr(&on, &fmt, &peak, NULL) == 0 && on == 0 && fmt == 0 && peak == 0 && !ns2_hdr_output_active());
    if (@available(macOS 26.0, *)) {
        metalLayer = [CAMetalLayer layer];
        front_hdr_present_mode(1);
        assert(metalLayer.pixelFormat == MTLPixelFormatRGBA16Float);
        front_hdr_present_mode(0);
        assert(metalLayer.pixelFormat == MTLPixelFormatBGRA8Unorm);
        metalLayer = nil;
    }
    unsetenv("TOTK_HDR");
    NSArray<TOTKSettingRow *> *rows = settings_rows();
    NSUInteger hdrCount = 0;
    for (TOTKSettingRow *r in rows) hdrCount += [r.title hasPrefix:@"HDR"];
    assert(hdrCount == SETTINGS_HDR_ROWS);
    TOTKSettingRow *modeRow = find_row(rows, @"HDR / EDR");
    TOTKSettingRow *whiteRow = find_row(rows, @"HDR game brightness");
    assert(modeRow && whiteRow && !find_row(rows, @"HDR highlight boost"));
    assert(([modeRow.choices isEqualToArray:@[@"Off", @"Auto (on an HDR screen)", @"On"]]));
#endif
    puts("pass: NS2 HDR modes and isolation");
    return 0;
} }
'''


@unittest.skipUnless(sys.platform == 'darwin', 'Mac source probe')
class HdrChoice(unittest.TestCase):
    def run_checked(self, command, **kwargs):
        result = subprocess.run(command, capture_output=True, text=True, timeout=90, **kwargs)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_hdr_choice(self):
        # Tears of the Kingdom 1.4.3 and Breath of the Wild 1.9.0 / NS2 have the 2 RenoDX HDR rows; TOTK 1.2.1 (base) and BotW 1.6.0 have none (TOTK2's 3-row BT.2446 / Game's HDR path is covered below)
        versions = {'base': [], 'v143': ['-DTOTK_GAME_V143=1'], 'botw160': ['-DGAME_BOTW160=1', '-DGAME_BOTW=1'],
                    'botw190': ['-DGAME_BOTW190=1', '-DGAME_BOTW=1'], 'botw2': ['-DGAME_BOTW2=1', '-DGAME_NS2=1']}
        with tempfile.TemporaryDirectory() as directory:
            for version, flags in versions.items():
                with self.subTest(version=version):
                    executable = Path(directory) / version
                    output_src = str(GAME / 'runtime/game_patches_ns2.c') if version == 'botw2' else str(ROOT / 'tests/settings_output_fixture.c')
                    self.run_checked(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                      '-Wno-deprecated-declarations', '-I' + str(GFX / 'include'),
                                      '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip',
                                      str(ROOT / 'tests/settings_panel_probe.m'),
                                      output_src,
                                      str(GFX / 'totk_mfx.m'), str(GFX / 'totk_mfx_up.m'),
                                      str(GFX / 'totk_taa.m'), str(GFX / 'fps_overlay.c'),
                                      '-framework', 'Cocoa', '-framework', 'Metal', '-framework', 'MetalFX',
                                      '-framework', 'QuartzCore', '-framework', 'CoreVideo', '-o', str(executable), *flags])
                    folder = Path(directory) / (version + '-settings')
                    folder.mkdir()
                    env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'DM_', 'MNG_'))}
                    env.update(SETTINGS_TEST_DIR=str(folder), TOTK_UI_LANG='en')
                    output = self.run_checked([str(executable), 'hdr'], env=env)
                    self.assertIn('pass: HDR / EDR choice', output)

    def test_tk2_hdr_modes_and_ns2_isolation(self):
        # TOTK NS2 (GAME_TOTK2) has BT.2446, native VI/PQ HDR, and 3 HDR rows; BotW NS2 (GAME_BOTW2) keeps RenoDX 2-row HDR and SDR-only VI.
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / 'ns2_hdr_probe.m'
            src.write_text(NS2_HDR_PROBE)
            for edition, flags in (('tk2', ['-DGAME_TOTK2=1']), ('bw2', ['-DGAME_BOTW2=1'])):
                with self.subTest(edition=edition):
                    exe = Path(directory) / f'ns2-hdr-{edition}'
                    saved = Path(directory) / f'saved-{edition}'
                    saved.mkdir()
                    self.run_checked([
                        'xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                        '-Wno-deprecated-declarations', '-Wno-unused-function',
                        '-DGAME_TOTK_RT=1', '-DGAME_NS2=1', *flags,
                        '-I' + str(GAME / 'runtime'), '-I' + str(GFX / 'include'),
                        '-Wl,-undefined,dynamic_lookup',
                        str(src), str(GAME / 'runtime/ns2_host.c'), str(GAME / 'runtime/input_prompts.m'),
                        '-framework', 'Cocoa', '-framework', 'QuartzCore', '-framework', 'Metal',
                        '-framework', 'CoreVideo', '-framework', 'CoreText', '-framework', 'CoreGraphics',
                        '-o', str(exe),
                    ])
                    env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'DM_', 'MNG_'))}
                    output = self.run_checked([str(exe), str(saved)], env=env)
                    self.assertIn('pass: NS2 HDR modes and isolation', output)


if __name__ == '__main__':
    unittest.main()
