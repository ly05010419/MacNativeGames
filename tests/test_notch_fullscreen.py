"""Full screen around the notch (PR #2281 by @oxyp1e, off by default) and its interaction with Auto aspect ratio
(PR #2280 by @oxyp1e) on Tears of the Kingdom NS2 (GAME_TOTK2) and Breath of the Wild NS2 (GAME_BOTW2) on the shared
Zelda Mac runtime.

No game data, no GPU work, and no visible window on screen."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
GFX = TOTK / 'third_party/d2r_gfx/gfx/nvn'

EDITION_PROBE = r'''
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#import <Cocoa/Cocoa.h>

/* Include the real Mac frontend (which includes settings_panel.h + settings_game.h) compiled for GAME_TOTK2 or GAME_BOTW2. */
#define TOTK_SCREENSHOT_PICTURE probe_shot
static void probe_shot(void (^cb)(CGImageRef img)) { cb(NULL); }
#include "frontend.m"

/* Minimal host stubs for frontend.m / settings_game.h (no GPU, no game binary). */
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
/* Auto-attach (PR #2694) is in the Nintendo Switch 2 Edition of Tears of the Kingdom only. */
#ifdef GAME_TOTK2
int runtime_auto_attach_available(void) { return 1; }
#else
int runtime_auto_attach_available(void) { return 0; }
#endif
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
void runtime_dsu_settings(RuntimeDSUSettings *s) { memset(s, 0, sizeof *s); snprintf(s->endpoint, sizeof s->endpoint, "127.0.0.1:26760"); }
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
/* Breath of the Wild's finish (PR #2710): no colour filter file, the game's own edge pass. */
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
int runtime_output_modes(void) { return (1 << OUTPUT_MODE_OFF) | (1 << OUTPUT_MODE_NATIVE); }
int runtime_output_mode(void) { return OUTPUT_MODE_OFF; }
int runtime_output_mode_set(int m) { (void)m; return 1; }
int runtime_output_native(int m, unsigned *w, unsigned *h) {
    if (m == OUTPUT_MODE_OFF) { *w = 2048; *h = 1152; return 1; }
    if (m == OUTPUT_MODE_NATIVE) { *w = 2560; *h = 1440; return 1; }
    return 0;
}
int runtime_output_canvas_max(unsigned *w, unsigned *h) { *w = 2560; *h = 1440; return 1; }
int runtime_output_canvas_set(unsigned w, unsigned h) { (void)w; (void)h; return 1; }
uint64_t runtime_output_size_current(void) { return 2048ull | (1152ull << 32); }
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

#ifdef GAME_TOTK2
/* Production aspect_patch.h compiled with ASPECT_AUTO_MAC (as tk2_patches.h does). */
#define ASPECT_AUTO_MAC 1
#include "aspect_patch.h"
#else
/* BotW NS2 (GAME_BOTW2): uses botw_aspect.h (with Auto aspect ratio on Mac, PR #2280). */
#define UW_CAMERA_SINGLETON 0x100
#define UW_PERSPECTIVE_VTABLE 0x200
#include "botw_aspect.h"
static void botw_aspect_writer(Module *m) { (void)m; }
#endif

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

static int lastSafeTop = -1;
void mtl_hud_safe_top(int top) { lastSafeTop = top; }

/* Synthetic screen and TOTKWindow subclass for testing cross-display fallback without two physical monitors. */
@interface ProbeScreen : NSObject
@property NSRect fakeFrame;
@property NSRect fakeVisibleFrame;
@property NSEdgeInsets fakeSafeArea;
@end
@implementation ProbeScreen
- (NSRect)frame { return self.fakeFrame; }
- (NSRect)visibleFrame { return self.fakeVisibleFrame; }
- (NSEdgeInsets)safeAreaInsets { return self.fakeSafeArea; }
- (NSInteger)maximumFramesPerSecond { return 60; }
- (id)forwardingTargetForSelector:(SEL)sel { (void)sel; return NSScreen.mainScreen; }
@end

@interface ProbeWindow : TOTKWindow
@property(strong) ProbeScreen *overrideScreen;
@property int nativeToggleCalls;
@property NSRect nativeToggleFrame;
@property NSRect trackedFrame;
@end
@implementation ProbeWindow
- (NSScreen *)screen { return self.overrideScreen ? (NSScreen *)(id)self.overrideScreen : [super screen]; }
- (void)setFrame:(NSRect)frameRect display:(BOOL)flag {
    self.trackedFrame = frameRect;
    if (!self.overrideScreen) [super setFrame:frameRect display:flag];
}
- (void)setStyleMask:(NSWindowStyleMask)styleMask {
    if (!self.overrideScreen) [super setStyleMask:styleMask];
}
- (void)setLevel:(NSWindowLevel)level {
    if (!self.overrideScreen) [super setLevel:level];
}
- (NSRect)frame { return !NSIsEmptyRect(self.trackedFrame) ? self.trackedFrame : [super frame]; }
- (void)nativeToggleFullScreen {
    self.nativeToggleCalls++;
    self.nativeToggleFrame = self.frame;
    self.overrideScreen = nil;
}
@end

static TOTKSettingRow *find_row(NSArray<TOTKSettingRow *> *rows, NSString *title) {
    for (TOTKSettingRow *r in rows) if ([r.title isEqualToString:title]) return r;
    return nil;
}

static NSUInteger count_page(NSArray<TOTKSettingRow *> *rows, int page) {
    NSUInteger n = 0;
    for (TOTKSettingRow *r in rows) if (r.page == page) n++;
    return n;
}

int main(int argc, char **argv) { @autoreleasepool {
    assert(argc == 2);
    snprintf(testDir, sizeof testDir, "%s", argv[1]);
    setenv("TOTK_UI_LANG", "en", 1);
    unsetenv("TOTK_NOTCH");
    unsetenv("TOTK_ASPECT");

#ifdef GAME_TOTK2
    static _Atomic(uint32_t) aspectSlot;
    g_aspect_slot = &aspectSlot;
    g_aspect_wide = (float)ASPECT_WIDE;
    atomic_store(&g_aspect_step, ASPECT_STEP_FIT);
    aspect_apply();
#else
    static uint8_t fakeMain[0x400];
    static _Atomic(uint32_t) uwWord;
    g_uw_main = fakeMain;
    g_uw_word = &uwWord;
    g_uw_wide = (float)ASPECT_WIDE;
#endif

    [NSApplication sharedApplication];
    ProbeWindow *pw = [[ProbeWindow alloc] initWithContentRect:NSMakeRect(100, 100, 1280, 720)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:YES];
    pw.trackedFrame = NSMakeRect(100, 100, 1280, 720);
    window = pw;
    window.backgroundColor = NSColor.blackColor;
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    metalLayer = [CAMetalLayer layer];
    metalLayer.backgroundColor = NSColor.blackColor.CGColor;

    /* 1. Strictly OFF by default; verify TK2 and BW2 Display + total row counts. */
    assert(!front_notch_enabled() && !front_notch_locked() && !fullPanel && !win_full());
    NSArray<TOTKSettingRow *> *rows = settings_rows();
    NSUInteger displayCount = count_page(rows, SETTINGS_PAGE_DISPLAY);
    assert(displayCount == 9);
    assert([rows[0].title isEqualToString:@"Overlay"]);
    assert([rows[displayCount - 1].title isEqualToString:@"Full screen around the notch"]);
#ifdef GAME_TOTK2
    /* Display 9 + Input 17 (with Button prompts and Auto-attach) + User 2 + Effects 14 (11 + 3 HDR rows) + Clarity 4 = 46 */
    assert(rows.count == 46);
    assert(count_page(rows, SETTINGS_PAGE_INPUT) == 17);
    assert(count_page(rows, SETTINGS_PAGE_EFFECTS) == 14);
    assert(count_page(rows, SETTINGS_PAGE_CLARITY) == 4);
    TOTKSettingRow *hdrRow = find_row(rows, @"HDR / EDR");
    assert(hdrRow && ([hdrRow.choices isEqualToArray:@[@"Off", @"BT.2446 (SDR to HDR)", @"Game's HDR"]]));
    assert(find_row(rows, @"HDR game brightness") && find_row(rows, @"HDR highlight boost"));
#else
    /* GAME_BOTW2: Display 9 + Input 15 (no Button prompts) + User 2 + Effects 14 (with Colour filter and 2 RenoDX HDR rows) = 40 */
    assert(rows.count == 40);
    assert(count_page(rows, SETTINGS_PAGE_INPUT) == 15);
    assert(count_page(rows, SETTINGS_PAGE_EFFECTS) == 14);
    TOTKSettingRow *hdrRow = find_row(rows, @"HDR / EDR");
    assert(hdrRow && ([hdrRow.choices isEqualToArray:@[@"Off", @"Auto (on an HDR screen)", @"On"]]));
    assert(find_row(rows, @"HDR game brightness") && !find_row(rows, @"HDR highlight boost"));
#endif

    TOTKSettingRow *aspectRow = find_row(rows, @"Aspect ratio");
    TOTKSettingRow *notchRow = find_row(rows, @"Full screen around the notch");
    assert(aspectRow && notchRow && notchRow.set && notchRow.get() == 0);
#ifdef GAME_TOTK2
    assert(aspectRow.choices.count == 5 && [aspectRow.choices[0] isEqualToString:@"Auto"]);
    assert(aspectRow.get() == SETTINGS_ASPECT_AUTO);   /* picked above */
#else
    assert(aspectRow.choices.count == 5 && [aspectRow.choices[0] isEqualToString:@"Auto"]);
    assert(runtime_aspect_auto_available() && !runtime_aspect_auto());   /* default start stays 16:9 */
    assert(aspectRow.get() == 0);   /* 16:9 */
#endif

    /* 2. Toggle notch row on -> saves "on", does not enter full panel until next full screen. */
    notchRow.set(1);
    assert(front_notch_enabled() && !fullPanel);
    char saved[32] = {0};
    assert(runtime_setting_word("fullscreen-notch.txt", saved, sizeof saved) && !strncmp(saved, "on", 2));

    /* 3. Simulate fullPanel + Auto aspect ratio on a 14" MBP notched panel (3024x1964). */
#ifndef GAME_TOTK2
    assert(runtime_aspect_set_auto() == 1 && runtime_aspect_auto());
    assert(aspectRow.get() == SETTINGS_ASPECT_AUTO);
#endif
    runtime_aspect_view(3024, 1964);
    assert(runtime_aspect_now() == 0);   /* windowed: 16:9 */
    fullPanel = YES;
    assert(win_full());
    assert([window canBecomeKeyWindow] && [window canBecomeMainWindow]);
    NSRect unclipped = NSMakeRect(0, 0, 1512, 982);
    assert(NSEqualRects([window constrainFrameRect:unclipped toScreen:nil], unclipped));
    runtime_aspect_fullscreen(win_full());
    assert(fabsf(runtime_aspect_ratio() - 3024.0f / 1964.0f) < 0.001f);
#ifdef GAME_TOTK2
    assert(fabsf(runtime_aspect_now() - 3024.0f / 1964.0f) < 0.001f);
#else
    assert(fabsf(botw_aspect_bits_float(atomic_load(&uwWord)) - 3024.0f / 1964.0f) < 0.001f);
#endif
    fullPanel = NO;
    runtime_aspect_fullscreen(win_full());
    assert(!win_full() && runtime_aspect_now() == 0 && runtime_aspect_auto());
#ifndef GAME_TOTK2
    assert(atomic_load(&uwWord) == 0);
#endif

    /* 4. Cross-display fallback (P1): moving from notched screen (0,0,1512,982) to a non-notched external display
       (1512,0,2560,1440) must position the window on the external display before triggering native full screen,
       NOT restore the old notched screen's panelSavedFrame (100,100). */
    ProbeScreen *notched = [ProbeScreen new];
    notched.fakeFrame = NSMakeRect(0, 0, 1512, 982);
    notched.fakeVisibleFrame = NSMakeRect(0, 0, 1512, 950);
    notched.fakeSafeArea = NSEdgeInsetsMake(32, 0, 0, 0);

    ProbeScreen *external = [ProbeScreen new];
    external.fakeFrame = NSMakeRect(1512, 0, 2560, 1440);
    external.fakeVisibleFrame = NSMakeRect(1512, 0, 2560, 1415);
    external.fakeSafeArea = NSEdgeInsetsMake(0, 0, 0, 0);

    assert(screen_notched((NSScreen *)(id)notched) && !screen_notched((NSScreen *)(id)external));
    panelSavedFrame = NSMakeRect(100, 100, 1280, 720);
    panelSavedStyle = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable;
    panelSavedLevel = NSNormalWindowLevel;
    fullPanel = YES;
    pw.overrideScreen = external;
    pw.trackedFrame = notched.fakeFrame;
    pw.nativeToggleCalls = 0;
    panel_check_screen();
    assert(!fullPanel);
    /* Window must already be moved onto external.visibleFrame, not back to (100,100) on notched. */
    assert(pw.frame.origin.x >= external.fakeVisibleFrame.origin.x);
    assert(NSContainsRect(external.fakeVisibleFrame, pw.frame));
    assert(!NSIntersectsRect(pw.frame, notched.fakeFrame));
    /* Pump main queue so the deferred front_native_toggle() runs on the external display. */
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(pw.nativeToggleCalls == 1);
    assert(NSContainsRect(external.fakeVisibleFrame, pw.nativeToggleFrame));
    assert(pw.nativeToggleFrame.origin.x >= external.fakeVisibleFrame.origin.x);
    /* Verify panel_fit_screen also clamps a window larger than a smaller external display. */
    ProbeScreen *smallExt = [ProbeScreen new];
    smallExt.fakeVisibleFrame = NSMakeRect(2000, 0, 1024, 600);
    NSRect clamped = panel_fit_screen(NSMakeRect(100, 100, 1920, 1080), (NSScreen *)(id)smallExt);
    assert(clamped.size.width == 1024 && clamped.size.height == 600 && clamped.origin.x == 2000 && clamped.origin.y == 0);
    pw.overrideScreen = nil;

    /* 5. Toggle notch row off -> saves "off". */
    notchRow.set(0);
    assert(!front_notch_enabled());
    assert(runtime_setting_word("fullscreen-notch.txt", saved, sizeof saved) && !strncmp(saved, "off", 3));

    /* 6. TOTK_NOTCH=1 / 0 override and lock the settings row. */
    setenv("TOTK_NOTCH", "1", 1);
    assert(front_notch_locked() && front_notch_enabled());
    rows = settings_rows();
    notchRow = find_row(rows, @"Full screen around the notch");
    assert(notchRow && !notchRow.set && [notchRow.choices[0] isEqualToString:@"Set by TOTK_NOTCH"]);

    setenv("TOTK_NOTCH", "0", 1);
    assert(front_notch_locked() && !front_notch_enabled());

    /* 7. Unset TOTK_NOTCH and simulate fresh launch reading saved "on" from fullscreen-notch.txt. */
    unsetenv("TOTK_NOTCH");
    runtime_setting_save("fullscreen-notch.txt", "on", "test");
    notchSetting = -1;
    assert(!front_notch_locked() && front_notch_enabled());
    runtime_setting_remove("fullscreen-notch.txt");
    notchSetting = -1;
    assert(!front_notch_enabled());

    puts("pass: edition auto aspect, row counts and notch fullscreen");
    return 0;
} }
'''


def run_edition_probe(testcase, edition, extra_flags):
    """Build and run the headless NS2 Edition (GAME_TOTK2 / GAME_BOTW2) frontend + settings probe."""
    compiler = shutil.which('clang')
    if not compiler:
        testcase.skipTest('clang is required')
    with tempfile.TemporaryDirectory() as directory:
        src = Path(directory) / f'{edition}_probe.m'
        exe = Path(directory) / f'{edition}_probe'
        saved = Path(directory) / 'saved'
        saved.mkdir()
        src.write_text(EDITION_PROBE)
        cmd = [compiler, '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
               '-Wno-deprecated-declarations', '-Wno-unused-function',
               '-DGAME_TOTK_RT=1', '-DGAME_NS2=1', *extra_flags,
               '-I' + str(TOTK / 'runtime'), '-I' + str(GFX / 'include'),
               '-Wl,-undefined,dynamic_lookup',
               str(src), str(TOTK / 'runtime/input_prompts.m'),
               '-framework', 'Cocoa', '-framework', 'QuartzCore', '-framework', 'Metal',
               '-framework', 'CoreVideo', '-framework', 'CoreText', '-framework', 'CoreGraphics',
               '-o', str(exe)]
        build = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        testcase.assertEqual(build.returncode, 0, build.stdout + build.stderr[-4000:])
        env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'DM_', 'MNG_'))}
        run = subprocess.run([str(exe), str(saved)], env=env, capture_output=True, text=True, timeout=60)
        testcase.assertEqual(run.returncode, 0, run.stdout + run.stderr[-4000:])
        testcase.assertIn('pass: edition auto aspect, row counts and notch fullscreen', run.stdout)


class NotchWiring(unittest.TestCase):
    def test_info_plist_disables_safe_area_compatibility_mode(self):
        self.assertIn('NSPrefersDisplaySafeAreaCompatibilityMode=False', (ROOT / 'build_app.py').read_text())
        self.assertIn("info['NSPrefersDisplaySafeAreaCompatibilityMode'] = False", (ROOT / 'update_runtime.py').read_text())

    def test_frontend_black_background_and_full_panel_aspect(self):
        front = (TOTK / 'runtime/frontend.m').read_text()
        self.assertIn('window.backgroundColor=NSColor.blackColor;', front)
        self.assertIn('metalLayer.backgroundColor=NSColor.blackColor.CGColor;', front)
        self.assertIn('runtime_aspect_fullscreen(win_full());', front)
        self.assertIn('@interface TOTKNotchHudBox:TOTKHudBox', front)
        self.assertIn('panel_leave_to(target);', front)

    def test_shared_hud_panel_supports_top_safe_inset(self):
        hud = (ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/hud_panel.inc').read_text()
        self.assertIn('void mtl_hud_safe_top(int top)', hud)
        self.assertIn('return t > 0 && t > vp.originY ? t - vp.originY : 0;', hud)
        self.assertIn('hud_inset_top(vp)', hud)


@unittest.skipUnless(sys.platform == 'darwin', 'AppKit requires macOS')
class EditionAutoAspectAndNotch(unittest.TestCase):
    def test_tk2_probe(self):
        run_edition_probe(self, 'tk2', ['-DGAME_TOTK2=1'])

    def test_bw2_probe(self):
        run_edition_probe(self, 'bw2', ['-DGAME_BOTW2=1'])


if __name__ == '__main__':
    unittest.main()
