/* The production Mac settings panel (key 1, runtime/settings_panel.h), its keyboard handling and the calls each row makes.
   No guest, save files, game data or GPU commands are used. */
#import <Foundation/Foundation.h>
#define SETTINGS_TILT_HOOKS 1
#include "../shared/runtime/gyro_tilt.h"
#include "../games/totk/runtime/frontend.m"
#include "../games/totk/runtime/input.c"
#include "../games/totk/third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#include <assert.h>

/* The probe's game window: real (AppKit lays it out, draws it and routes the probe's events), never seen (user 2026-11-03:
   test windows must not show): fully transparent, no shadow, and the mouse goes through it to whatever is below. */
static NSWindow *probe_window(void) {
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 720) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    w.alphaValue = 0; w.hasShadow = NO; w.ignoresMouseEvents = YES;
    return w;
}

void mfx_set(int mode);
int mfx_latch(void);
void mfxup_set(int on);
void mfxup_output_set(int on);
int mfxup_output_enabled(void);
void settings_test_output_init(void);
void settings_test_output_size(unsigned w, unsigned h);
void settings_test_output_4k(int on);
void settings_test_aspect_init(double view);
void settings_test_aspect_frame(void);
#ifdef GAME_BOTW190
void settings_test_fov_refused(int refused); void settings_test_fov_init(void); uint32_t settings_test_fov_word(void);
static uint32_t float_bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
#endif

static uint32_t fakeMfxTarget = 0xffffffffu;   /* the fixed MetalFX output size flag (game_patches_v143.c picture_4k_to_5k_set), 0xffffffff: never set */
void dm_gfx_set_flag(const char *name, int value) {
    if (!strcmp(name, "mfx_interp")) mfx_set(value);
    else if (!strcmp(name, "mfx_output")) mfxup_output_set(value);
    else if (!strcmp(name, "mfx_upscale")) mfxup_set(value);
    else if (!strcmp(name, "mfx_target")) fakeMfxTarget = (uint32_t)value;
    else abort();
}
/* gfx/nvn/totk_ssao.h's row calls (PR #1316): whether this run patched the AO shaders, and the level last set. */
/* The cheat engine (games/totk/runtime/cheats.c) behind the 金手指 page: a heading, a cheat that can be switched, one
   refused, the master code (not listed). */
static int fakeCheatState[4] = {8, 0, 2, 16};
static const char *const fakeCheatNames[4] = {"--Hearts--", "Infinite hearts", "Moon jump", "Master"};
int runtime_cheats_ready(void) { return 1; }
int runtime_cheats_code_ok(void) { return 1; }
int runtime_cheats_count(void) { return 4; }
const char *runtime_cheats_name(int i) { return i >= 0 && i < 4 ? fakeCheatNames[i] : ""; }
int runtime_cheats_state(int i) { return i >= 0 && i < 4 ? fakeCheatState[i] : 0; }
void runtime_cheats_problem(int i, char *out, size_t n) { snprintf(out, n, "%s", i == 2 ? "main+0x10 is the app's own code" : ""); }
int runtime_cheats_set(int i, int on) { if (i == 1) fakeCheatState[1] = on ? 1 : 0; return runtime_cheats_state(i); }
int runtime_cheats_reload(void) { return 1; }
int runtime_cheats_path(char *out, size_t n, const char *suffix) { snprintf(out, n, "/nonexistent/cheats/277178B7DBA1B6D4%s", suffix); return 1; }
int runtime_cheats_dir(char *out, size_t n) { snprintf(out, n, "/nonexistent/cheats"); return 1; }
const char *runtime_cheats_build_id(void) { return "277178B7DBA1B6D4"; }
const char *runtime_cheats_name_zh(int i) { return i == 1 ? "无限血量" : NULL; }
static int fakeSsaoLive = 1, fakeSsaoSet = -1, fakeSsaoStart = -1;
void dm_gfx_ssao_start(int pct) { fakeSsaoStart = pct; }
int dm_gfx_ssao_locked(void) { return 0; }
int dm_gfx_ssao_live(void) { return fakeSsaoLive; }
void dm_gfx_ssao_set(int pct) { if (fakeSsaoLive) fakeSsaoSet = pct; }
/* gfx/nvn/totk_fx.h's effect switches (two of them here; 1.4.3 only); the two distances are game_patches_v143.c's own (the fixture). */
#ifdef TOTK_GAME_V143
#define TOTK_V143 1
#else
#define TOTK_V143 0
#endif
#ifdef GAME_BOTW190   /* PR #1602: Breath of the Wild 1.9.0's effects page has 1.4.3's rows; of the switches only AO acts */
#define BOTW_V190 1
#else
#define BOTW_V190 0
#endif
static const char *const fakeFxIds[2] = {"ao", "bloom"}, *const fakeFxNames[2][2] = {{"环境光遮蔽", "Ambient occlusion"}, {"泛光", "Bloom"}};
static int fakeFxOn[2] = {1, 1};
static int fakeAnisoStart = -1, fakeSharpen;
/* Use the actual graphics selection state: the probe must not reimplement method / preset switching. */
#define MLOG(...) ((void)0)
#include "../games/totk/third_party/d2r_gfx/gfx/nvn/totk_aa_config.h"
#undef MLOG
#define fakeFxaa dm_gfx_fxaa_on()
#define fakeSmaa dm_gfx_smaa_on()
#define fakeSmaaQuality dm_gfx_smaa_quality()
#define fakeFxaaQuality dm_gfx_fxaa_quality()
void dm_gfx_aniso_start(int n) { fakeAnisoStart = n; }
int dm_gfx_aniso_locked(void) { return 0; }
static int fakeAniso;
int dm_gfx_aniso(void) { return fakeAniso; }
void dm_gfx_aniso_set(int n) { fakeAniso = n; }
static int fakeKeepalive = 1;
void dm_gfx_keepalive_start(int on) { fakeKeepalive = on != 0; }
int dm_gfx_keepalive_locked(void) { return 0; }
int dm_gfx_keepalive(void) { return fakeKeepalive; }
void dm_gfx_keepalive_set(int on) { fakeKeepalive = on != 0; }
void dm_gfx_sharpen_set(int pct) { fakeSharpen = pct; }
int dm_gfx_sharpen(void) { return fakeSharpen; }
static int fakeLut, fakeLutFile = 1;   /* Breath of the Wild 1.9.0's colour filter (gfx/nvn/botw_finish.h): its strength; 1 = color-filter.cube read, -1 = none */
void dm_gfx_lut_set(int pct) { fakeLut = pct; }
int dm_gfx_lut(void) { return fakeLut; }
int dm_gfx_lut_file(void) { return fakeLutFile; }
static int fakeFxaaReplaced;   /* Breath of the Wild 1.9.0: MetalFX replaces the FXAA / upscale draw (gfx/nvn/botw_finish.h) */
int dm_gfx_botw_fxaa_replaced(void) { return fakeFxaaReplaced; }
int dm_gfx_fx_count(void) { return 2; }
const char *dm_gfx_fx_id(int i) { return fakeFxIds[i]; }
const char *dm_gfx_fx_name(int i, int english) { return fakeFxNames[i][english != 0]; }
int dm_gfx_fx_available(int i) { return !BOTW_V190 || i == 0; }   /* as totk_fx.h: on 1.9.0 only AO */
int dm_gfx_fx_on(int i) { return fakeFxOn[i]; }
void dm_gfx_fx_set(int i, int on) { fakeFxOn[i] = on != 0; }
/* runtime/gamepad.m's controller type and mouse mode without GameController: a DualSense is connected. */
static int fakePadType = GAMEPAD_TYPE_AUTO, fakePadDetected = GAMEPAD_TYPE_PLAYSTATION, fakeMouse;
int runtime_gamepad_type_set(int type) { return fakePadType = type; }
int runtime_gamepad_type(int *detected) { if (detected) *detected = fakePadDetected; return fakePadType; }
int runtime_gamepad_battery_percent(void) { return -1; }
static int fakePadBackground;
int runtime_gamepad_background_enabled(void) { return fakePadBackground; }
void runtime_gamepad_background_set(int on) { fakePadBackground = !!on; }
static RuntimeDSUSettings fakeDSU = {.endpoint="127.0.0.1:26760"};
static RuntimeDSUStatus fakeDSUStatus;
void runtime_dsu_settings(RuntimeDSUSettings *out) { *out=fakeDSU; }
void runtime_dsu_status(RuntimeDSUStatus *out) { *out=fakeDSUStatus; }
int runtime_dsu_apply(const RuntimeDSUSettings *settings) { fakeDSU=*settings; return 0; }
int runtime_gamepad_battery_left_percent(void) { return -1; }
int runtime_mouse_set(int on) { return fakeMouse = !!on; }
int runtime_mouse_enabled(void) { return fakeMouse; }
static int fakeVrEnabled, fakeVrManaged;
int vr_enabled(void) { return fakeVrEnabled; }
int vr_streamer_managed(void) { return fakeVrManaged; }
void vr_resolution(int *w, int *h) { *w = *h = 0; }
void vr_stream_resolution(int *w,int *h) { *w=2048;*h=2208; }
int vr_set_resolution(int w, int h) { (void)w; (void)h; return 0; }
int vr_first_person(void) { return 0; }
void vr_set_first_person(int on) { (void)on; }
int vr_offset_cm(int axis) { (void)axis; return 0; }
int vr_mirror_mode(void) { return 0; }
int vr_quest_view(void) { return 0; }
void vr_set_quest_view(int on) { (void)on; }
int vr_quest_zoom(void) { return 2; }
void vr_set_quest_zoom(int x) { (void)x; }
int vr_eye_spring_ms(void) { return 300; }
void vr_set_eye_spring_ms(int ms) { (void)ms; }
int vr_6dof(void) { return 0; }
int vr_motion(void) { return 0; }
void vr_set_motion(int on) { (void)on; }
/* What VR shows of the panel (settings_vr_capture), kept as a picture. */
static int fakeHeadset;
static CIImage *headsetPicture;
int vr_panel_in_headset(void) { return fakeHeadset; }
void vr_panel_image(const void *p, int w, int h, int s) {
    headsetPicture = p ? [NSClassFromString(@"CIImage") imageWithBitmapData:[NSData dataWithBytes:p length:(NSUInteger)h * (NSUInteger)s]
        bytesPerRow:(size_t)s size:CGSizeMake(w, h) format:kCIFormatBGRA8 colorSpace:NULL] : nil;
}
void vr_set_6dof(int on) { (void)on; }
int vr_afr(void) { return 0; }
void vr_set_afr(int on) { (void)on; }
int vr_ipd_pct(void) { return 100; }
void vr_set_ipd_pct(int pct) { (void)pct; }
int vr_snap_ms(void) { return 0; }
void vr_set_snap_ms(int ms) { (void)ms; }
void vr_set_mirror_mode(int on) { (void)on; }
void vr_set_offset_cm(int axis, int cm) { (void)axis; (void)cm; }
#if !defined(TOTK_GAME_V143) && !defined(GAME_BOTW) && !defined(GAME_TOTK2)   /* 1.2.1 has no camera hook (1.4.3's and Breath of the Wild's are their own) */
int runtime_camera_distance_available(void) { return 0; }
#endif
void runtime_mouse_set_hook(void (*hook)(void)) { (void)hook; }
void runtime_mouse_move(double dx, double dy) { (void)dx; (void)dy; }
void runtime_mouse_button(int button, int down) { (void)button; (void)down; }
void runtime_mouse_release(void) {}
static int fakeSensitivity = 50, fakeSensitivityLocked;
int runtime_mouse_sensitivity(void) { return fakeSensitivity; }
int runtime_mouse_sensitivity_locked(void) { return fakeSensitivityLocked; }
void runtime_mouse_sensitivity_set(int sensitivity) { fakeSensitivity = sensitivity; }
void runtime_gamepad_clear(void) {}
static char savedName[64], savedWord[16];
void runtime_setting_save(const char *name, const char *word, const char *what) {
    (void)what; snprintf(savedName, sizeof savedName, "%s", name); snprintf(savedWord, sizeof savedWord, "%s", word);
    const char *dir = getenv("SETTINGS_TEST_DIR"); if (!dir) return;
    char path[4096]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "w"); assert(f); assert(fprintf(f, "%s\n", word) > 0); assert(!fclose(f));
}
int runtime_setting_word(const char *name, char *word, size_t size) {
    const char *dir = getenv("SETTINGS_TEST_DIR"); if (!dir) return 0;
    char path[4096]; snprintf(path, sizeof path, "%s/%s", dir, name); FILE *f = fopen(path, "r"); if (!f) return 0;
    size_t n = fread(word, 1, size - 1, f); word[n] = 0; fclose(f); return 1;
}
static int sharedSaves;   /* saves of a setting both games share (runtime_shared_setting_save) */
void runtime_shared_setting_save(const char *name, const char *word, const char *what) { sharedSaves++; runtime_setting_save(name, word, what); }
int runtime_shared_setting_word(const char *name, char *word, size_t size) { return runtime_setting_word(name, word, size); }
static char removedName[64], removedAll[512];   /* the last file removed, and every one since removedAll was cleared */
void runtime_setting_remove(const char *name) {
    snprintf(removedName, sizeof removedName, "%s", name);
    strlcat(removedAll, name, sizeof removedAll); strlcat(removedAll, " ", sizeof removedAll);
    const char *dir = getenv("SETTINGS_TEST_DIR"); if (!dir) return;
    char path[4096]; snprintf(path, sizeof path, "%s/%s", dir, name); unlink(path);
}
/* runtime/account.c's local users, in memory (the file store itself is tests/test_users.c). */
static RuntimeUser fakeUsers[RUNTIME_USERS_MAX];
static int fakeUsersCount, fakeUsersActive;
int runtime_users_get(RuntimeUser *out, int max) {
    int n = 0;
    for (int i = 0; i < fakeUsersCount && n < max; i++) out[n++] = fakeUsers[i];
    return n;
}
static const int fakeUsersRunning = 0;   /* the user this run opened with: choosing another does not change it */
int runtime_users_active(RuntimeUser *out) { *out = fakeUsers[fakeUsersRunning]; return 0; }
int runtime_users_next(RuntimeUser *out) { *out = fakeUsers[fakeUsersActive]; return 0; }   /* the next launch's */
int runtime_users_add(const char *name) {
    if (fakeUsersCount >= RUNTIME_USERS_MAX || !name || !*name) return -1;
    RuntimeUser *u = &fakeUsers[fakeUsersCount];
    snprintf(u->name, sizeof u->name, "%s", name);
    arc4random_buf(&u->lo, sizeof u->lo); arc4random_buf(&u->hi, sizeof u->hi);
    return fakeUsersCount++;
}
int runtime_users_choose(int index) { if (index < 0 || index >= fakeUsersCount) return -1; fakeUsersActive = index; return 0; }
/* runtime/gamepad.m's controller layout and mouse sensitivity, kept here. */
static uint16_t fakeMap[CONTROLLER_BUTTONS]; static uint8_t fakeModes[CONTROLLER_BUTTONS];
void runtime_controller_map_get(uint16_t *map, uint8_t *modes) { memcpy(map, fakeMap, sizeof fakeMap); memcpy(modes, fakeModes, sizeof fakeModes); }
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes) { memcpy(fakeMap, map, sizeof fakeMap); memcpy(fakeModes, modes, sizeof fakeModes); }
void runtime_controller_map_reset(void) { controller_map_default(fakeMap, fakeModes); }
static int fakeSettingsButton = CONTROLLER_SETTINGS_CHORD;   /* gamepad.m's settings panel button (-1 L3 + R3, -2 off) */
int runtime_gamepad_settings_button(void) { return fakeSettingsButton; }
void runtime_gamepad_settings_button_set(int physical) { fakeSettingsButton = physical < CONTROLLER_SETTINGS_NONE ? CONTROLLER_SETTINGS_CHORD : physical; }
static int fakeShotButton = CONTROLLER_SCREENSHOT_DEFAULT;   /* gamepad.m's screenshot button (-1 none) */
int runtime_gamepad_screenshot_button(void) { return fakeShotButton; }
void runtime_gamepad_screenshot_button_set(int physical) { fakeShotButton = physical < 0 ? -1 : physical; }
/* The capture button's request: runtime/input.c's screenshot key (gamepad.m runtime_capture_press), and the 截图分享
   page's 截屏 button (shot_tab.h shot_tab_take, pointed here by the probe). */
static int capturePresses, shotTabTakes;
void runtime_capture_press(void) { capturePresses++; }
static void probe_shot_tab_take(void) { shotTabTakes++; }
/* The panel's 访问主页 (settings_panel.h settings_home_open, pointed here by the probe): the address it would open. */
static int homeOpens; static NSURL *homeOpened;
static void probe_home_open(NSURL *url) { homeOpens++; homeOpened = url; }
static int fakeSettingsShortcut = 1;   /* off while a controller button is being bound */
void runtime_gamepad_settings_enable(int on) { fakeSettingsShortcut = on; }
static int fakeSettingsCapture;
void runtime_gamepad_text_capture(int on) { fakeSettingsCapture = !!on; }
/* The text bar's controller timer (the User page's add opens the bar here): a controller that is never connected. */
void runtime_gamepad_text_read(RuntimeGamepadState *out) { *out = (RuntimeGamepadState){0}; }
/* The 排行榜 page (board_tab.h) picks the group of the game's pacing: none here. */
void nvn_board_pacing(int *lock, int *interp) { *lock = 0; *interp = 0; }
/* runtime/hid_feedback.c's and gamepad_feedback.m's rumble, strength and gyro switches without a controller. */
static int fakeFeedback[2] = {1, 1}, fakeFeedbackLocked[2], fakeFeedbackPresent[2] = {1, 1}, fakeGainLocked;
static float fakeGain = 1;
int runtime_feedback_locked(int gyro) { return fakeFeedbackLocked[gyro]; }
int runtime_feedback_present(int gyro) { return fakeFeedbackPresent[gyro]; }
int runtime_feedback_choice(int gyro) { return fakeFeedback[gyro]; }
void runtime_feedback_choose(int gyro, int on) { fakeFeedback[gyro] = !!on; }
int runtime_rumble_gain_locked(void) { return fakeGainLocked; }
float runtime_rumble_gain(void) { return fakeGain; }
void runtime_rumble_gain_set(float gain) { fakeGain = gain; }
/* gamepad.m's tilt mode rows (BotW / BotW NS2 only; off during the base TOTK assertions unless enabled in tilt_probe). */
static int fakeTiltAvailable, fakeMotionLive, fakeTiltSpeed = 60, fakeTiltInvert;
int runtime_tilt_available(void) { return fakeTiltAvailable; }
int runtime_tilt_allowed(void) { return gyro_tilt_allowed(getenv("TOTK_GYRO_EMU"), fakeFeedbackPresent[1] && fakeFeedback[1], fakeMotionLive); }
int runtime_tilt_speed(void) { return fakeTiltSpeed; }
void runtime_tilt_speed_set(int speed) { fakeTiltSpeed = speed; }
int runtime_tilt_invert(void) { return fakeTiltInvert; }
void runtime_tilt_invert_set(int invert) { fakeTiltInvert = invert; }
/* gfx/nvn/hle_nvn.c's frame lock (its pacing is checked by probe-gfx's present-interval probe). */
static int fakeLock;
void nvn_fps_lock_set(int fps) { if (totk_fps_limit_valid(fps)) fakeLock = fps; }
int nvn_fps_lock(void) { return fakeLock; }
/* runtime/gamepad_feedback.m's DualSense bow trigger switch without a controller. */
static int fakeTriggers = 1, fakeTriggersLocked;
#ifndef GAME_BOTW160
static int fakeTriggersAvailable = 1;
#endif
static int fakeAutoAvailable, fakeAutoChoice, fakeAutoLocked;
int runtime_auto_attach_available(void){return fakeAutoAvailable;}
int runtime_auto_attach_choice(void){return fakeAutoChoice;}
int runtime_auto_attach_locked(void){return fakeAutoLocked;}
void runtime_auto_attach_choose(int on){assert(!fakeAutoLocked);fakeAutoChoice=!!on;}
int runtime_triggers_available(void) {
#ifdef GAME_BOTW160
    return 0;   /* This game version has no bow-state reader. */
#else
    return fakeTriggersAvailable;
#endif
}
int runtime_triggers_locked(void) { return fakeTriggersLocked; }
int runtime_triggers_choice(void) { return fakeTriggers; }
void runtime_triggers_choose(int on) { fakeTriggers = !!on; }
void runtime_triggers_release(void) {}
/* runtime/gamepad_core.h's L2 dead zone without a controller. */
static int fakeL2 = 10, fakeL2Locked;
int runtime_l2_deadzone(void) { return fakeL2; }
int runtime_l2_deadzone_locked(void) { return fakeL2Locked; }
void runtime_l2_deadzone_set(int percent) { fakeL2 = percent; }
/* runtime/dualsense_haptics.h's switch without a controller. */
static int fakeHaptics = 1, fakeHapticsLocked, fakeHapticsAvailable = 1;
int runtime_haptics_available(void) { return fakeHapticsAvailable; }
int runtime_haptics_locked(void) { return fakeHapticsLocked; }
int runtime_haptics_choice(void) { return fakeHaptics; }
void runtime_haptics_choose(int on) { fakeHaptics = !!on; }
static int fakeMoves = 1, fakeMovesLocked;
int runtime_moves_available(void) { return TOTK_V143; }
int runtime_moves_locked(void) { return fakeMovesLocked; }
int runtime_moves_choice(void) { return fakeMoves; }
void runtime_moves_choose(int on) { fakeMoves = !!on; }
/* A window key is the user's input (runtime/input.c user_input): it stops a survey and an auto-load, neither here. */
void runtime_survey_cancel_user(void) {}
void runtime_autoload_user_input(void) {}
uint64_t runtime_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

#define SIZE(w, h) ((uint64_t)(h) << 32 | (w))
/* Key 1, a page that needs another panel and the aspect ratio's window size all act through the main queue. This returns when
   what is queued so far has run: the queue keeps its order, so a block queued behind them shows it. A fixed wait does not
   do: a run loop pass can use up the time before it looks at the queue (10-19 ms on an M5 Pro right after the panel with the
   drawings was made, more on a busy runner) and then leaves, the queue unserved. */
static void tick(void) {
    __block BOOL served = NO;
    dispatch_async(dispatch_get_main_queue(), ^{ served = YES; });
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:20];   /* within the test's 35 s for a run */
    while (!served && limit.timeIntervalSinceNow > 0) [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:limit];
    if (!served) { fprintf(stderr, "the main queue was not served in 20 s\n"); abort(); }
}
/* Text entry also crosses a background queue: any number of main-queue passes can finish before it runs. */
static void wait_for(BOOL (^ready)(void)) {
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:10];
    while (!ready() && limit.timeIntervalSinceNow > 0) {
        tick();
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.001]];
    }
    assert(ready());
}
static void press(unsigned key) { runtime_input_key_synthetic(key, 1); runtime_input_key_synthetic(key, 0); tick(); }
static void key_event(unsigned short code, BOOL down) {
    NSEvent *e = [NSEvent keyEventWithType:down ? NSEventTypeKeyDown : NSEventTypeKeyUp location:NSZeroPoint modifierFlags:0
                                 timestamp:0 windowNumber:window.windowNumber context:nil characters:@"x"
               charactersIgnoringModifiers:@"x" isARepeat:NO keyCode:code];
    if (down) [window.contentView keyDown:e]; else [window.contentView keyUp:e];
    tick();
}
static TOTKSettingRow *row(NSString *title) {
    for (TOTKSettingRow *r in settingsPanel.allRows) if ([r.title hasPrefix:title]) return r;
    fprintf(stderr, "no row %s\n", title.UTF8String); abort();
}
static NSPopUpButton *menu(NSString *title) { return (NSPopUpButton *)row(title).control; }
static void footer_spacing_probe(void) {
    NSUInteger counts[SETTINGS_PAGES] = {0};
    for (TOTKSettingRow *r in settingsPanel.allRows) counts[r.page]++;
    NSInteger previous = settingsPanel.page, longest = SETTINGS_PAGE_DISPLAY;
    for (NSInteger p = 0; p < SETTINGS_PAGES; p++)
        if (counts[p] > counts[longest]) longest = p;
    [settingsPanel selectPage:longest]; tick();
    NSView *band = settingsPanel.rows.lastObject.control.superview;
    NSRect lastBand = [band convertRect:band.bounds toView:settingsPanel];
    NSRect version = settingsPanel.versionLabel.frame;
    assert(NSMinX(version) <= 20 && NSMinY(version) >= 6 &&
           NSMaxY(version) <= NSMinY(lastBand) - 6 && NSMinY(lastBand) - NSMaxY(version) <= 14);
    [settingsPanel selectPage:previous]; tick();
}
static void pick(NSString *title, NSString *choice) {
    NSPopUpButton *p = menu(title);
    assert(p.enabled && [p indexOfItemWithTitle:choice] >= 0);
    [p selectItemWithTitle:choice]; [row(title) changed:p]; settings_test_aspect_frame();
}
static void flip(NSString *title, BOOL on) {
    NSSwitch *s = (NSSwitch *)row(title).control;
    s.state = on ? NSControlStateValueOn : NSControlStateValueOff; [row(title) changed:s];
}
static void shows(NSString *title, NSString *choice) {
    [settingsPanel.timer fire];
    NSString *now = menu(title).titleOfSelectedItem;
    if (![now isEqualToString:choice]) { fprintf(stderr, "%s shows %s, expected %s\n", title.UTF8String, now.UTF8String, choice.UTF8String); abort(); }
}
/* The window's content: that height (or the most the screen's visible area holds), 16:9, each side within a point of the
   exact size: whole points cannot always be 16:9 (a 1512-point screen holds 1512x850.5; 1511x850 fits, 851 high would need 1513). */
static void window_is(CGFloat h) {
    NSRect room = [window contentRectForFrameRect:(window.screen ?: NSScreen.mainScreen).visibleFrame];
    CGFloat want = fmin(h, fmin(room.size.height, room.size.width * 9 / 16));
    NSSize now = window.contentView.bounds.size;
    if (fabs(now.height - want) > 1 || fabs(now.width - want * 16 / 9) > 1) {
        fprintf(stderr, "window %.0fx%.0f, expected height %.0f at 16:9\n", now.width, now.height, want); abort();
    }
}
static void shaped(double ratio) {
    NSSize now = window.contentView.bounds.size;
    if (fabs(now.width / now.height - ratio) > 0.01) { fprintf(stderr, "window %.0fx%.0f, expected ratio %.3f\n", now.width, now.height, ratio); abort(); }
}
static void rows_fit(void) {
    /* Short windows compress rows, then scroll: check their actual geometry instead of assuming the default height. */
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    for (NSInteger page = 0; page < SETTINGS_PAGE_BINDINGS; page++) {
        NSView *view = settingsPanel.pages[(NSUInteger)page], *document = view;
        assert(NSContainsRect(settingsPanel.bounds, view.frame));
        if ([view isKindOfClass:NSScrollView.class]) {
            NSScrollView *scroll = (NSScrollView *)view;
            assert(scroll.hasVerticalScroller && scroll.documentView);
            document = scroll.documentView;
        }
        CGFloat previousBottom = NSMaxY(document.bounds);
        for (TOTKSettingRow *r in settingsPanel.allRows) if (r.page == page) {
            NSView *band = r.control.superview;
            assert(band && band.superview == document && band.frame.size.height >= 24);
            assert(NSContainsRect(document.bounds, band.frame));
            assert(NSMaxY(band.frame) <= previousBottom);   /* no overlapping rows */
            previousBottom = NSMinY(band.frame);
        }
    }
}
static NSEvent *key_down(unsigned short code, NSEventModifierFlags flags) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags timestamp:0 windowNumber:window.windowNumber
                             context:nil characters:@"x" charactersIgnoringModifiers:@"x" isARepeat:NO keyCode:code];
}
static TOTKBindingButton *box(int action, int slot) {
    for (TOTKBindingButton *b in settingsPanel.bindingButtons) if (b.gameAction == action && b.slot == slot) return b;
    fprintf(stderr, "no box %d/%d\n", action, slot); abort();
}
static BOOL titled(NSButton *b, NSString *text) {
    if ([b.title isEqualToString:text]) return YES;
    fprintf(stderr, "box shows %s, expected %s\n", b.title.UTF8String, text.UTF8String); return NO;
}
static BOOL switched(NSString *title) { [settingsPanel.timer fire]; return ((NSSwitch *)row(title).control).state == NSControlStateValueOn; }

static void persistence_probe(const char *action) {
#ifdef GAME_BOTW190
    const int outputMode = OUTPUT_MODE_METALFX;   /* 1.9.0 has no native 2K canvas mode. */
    NSString *outputChoice = @"1080p + MetalFX upscaling";
#else
    const int outputMode = OUTPUT_MODE_NATIVE;
    NSString *outputChoice = @"2K (2560×1440)";
#endif
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    if (!strcmp(action, "save")) {
        settings_test_output_init(); settings_test_aspect_init(16.0 / 9); settings_show(1);
        pick(@"Overlay", @"FPS + playtime"); pick(@"Frame interpolation", @"40+40");
        pick(@"Resolution", outputChoice); pick(@"Aspect ratio", @"21:9"); pick(@"Edge smoothing", @"MetalFX");
#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190)   /* 1.4.3's anti-aliasing rows on both */
        pick(@"Anti-aliasing method",@"FXAA");pick(@"Anti-aliasing quality",@"Quality");
        pick(@"Anti-aliasing method",@"SMAA");tick();pick(@"Anti-aliasing quality",@"Ultra");
#endif
#ifdef GAME_BOTW190
        pick(@"Colour filter (color-filter.cube)", @"75%"); assert(fakeLut == 75);
#endif
        assert(fakeLock == 0 && mfx_requested() == MFX_40); return;
    }
    settings_restore_begin();
#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190)   /* 1.4.3's anti-aliasing rows on both */
    if(!strcmp(action,"restore")||!strcmp(action,"override")){
        assert(fakeSmaa&&fakeSmaaQuality==3&&fakeFxaaQuality==1);
        dm_gfx_aa_method_set(1);assert(atomic_load(&g_fin_fxaa_quality));
        dm_gfx_aa_method_set(2);assert(fakeSmaaQuality==3&&!atomic_load(&g_fin_fxaa_quality));
#ifdef GAME_BOTW190
        assert(fakeLut == 75);   /* the colour filter's strength comes back at the next launch */
#endif
    }
#endif
    if (!strcmp(action, "auto")) {   /* graphics-aspect.txt "auto" (the row's Auto) comes back once the patch is in */
        assert(settingsPendingAuto && settingsPendingAspect == 0);
        settings_restore_ready(); assert(settingsPendingAuto);   /* not yet: no aspect patch */
        settings_test_output_init(); settings_test_aspect_init(16.0 / 9); assert(!runtime_aspect_auto());
        settings_restore_ready(); assert(!settingsPendingAuto);
        assert(runtime_aspect_auto() && runtime_aspect_now() == 0);
        return;
    }
    assert(!settingsPendingAuto);
    if (!strcmp(action, "corrupt")) {
        assert(settingsPendingOutput == -1 && settingsPendingAspect == 0 && fakeLock == 0 && mfx_requested() == MFX_OFF);
        assert(fps_overlay_hud_mode() == HUD_MODE_ALL && !taa_enabled()); return;
    }
    assert(fps_overlay_hud_mode() == HUD_MODE_MINIMAL);
    if (!strcmp(action, "override")) {
        assert(settingsPendingOutput == -1 && settingsPendingAspect == 0 && mfx_requested() == MFX_MAX && !taa_enabled()); return;
    }
    if (!strcmp(action, "lock")) { assert(fakeLock == 60 && mfx_requested() == MFX_OFF); return; }
    assert(fakeLock == 0 && mfx_requested() == MFX_40 && taa_enabled());
    assert(settingsPendingOutput == outputMode && settingsPendingAspect > 2.3f);
    settings_restore_ready(); assert(settingsPendingOutput == outputMode && settingsPendingAspect > 2.3f);
    settings_test_output_init(); settings_test_aspect_init(16.0 / 9); settings_restore_ready();
    assert(settingsPendingOutput == -1 && settingsPendingAspect == 0);
    assert(runtime_output_mode() == outputMode && fabsf(runtime_aspect_ratio() - 21.0f / 9) < 0.001f);
}

/* Original FXAA and split AA preferences through production selection state; no NSApplication, window or GPU. */
#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190)   /* 1.4.3's anti-aliasing rows on both */
static void aa_preferences_probe(void) {
    settings_effects_restore();
    int method=atoi(getenv("SETTINGS_TEST_AA_METHOD"));
    assert(dm_gfx_aa_method()==method);
    assert(dm_gfx_fxaa_quality()==atoi(getenv("SETTINGS_TEST_FXAA_QUALITY")));
    assert(dm_gfx_smaa_quality()==atoi(getenv("SETTINGS_TEST_SMAA_QUALITY")));
    TOTKSettingRow *quality=nil;
    for(TOTKSettingRow *r in settings_effect_rows())if([r.title isEqualToString:@"Anti-aliasing quality"])quality=r;
    if(!method)assert(!quality&&!atomic_load(&g_fin_fxaa_quality));
    else assert(quality&&quality.choices.count==(method==1?2:4));
    if(method==2)assert(!atomic_load(&g_fin_fxaa_quality));
    puts("pass: AA preferences");
}
#endif
/* Only row models and settings functions: no NSApplication, window or GPU. */
static TOTKSettingRow *frame_row(NSString *title) {
    for (TOTKSettingRow *r in settings_rows()) if ([r.title isEqualToString:title]) return r;
    abort();
}
static void frame_probe(void) {
    assert(getenv("SETTINGS_TEST_DIR"));
    unsetenv("TOTK_MFX");
    TOTKSettingRow *lock=frame_row(@"Frame lock"), *interp=frame_row(@"Frame interpolation (MetalFX)");
    assert(([lock.values isEqualToArray:@[@0,@30,@40,@45,@60,@72,@90,@120]] && lock.set));
    assert(fakeLock==0); settings_restore_begin(); assert(fakeLock==0);
    const int rates[]={0,30,40,45,60,72,90,120};
    for(unsigned i=0;i<sizeof rates/sizeof *rates;i++){
        int fps=rates[i]; char expected[32];
        if(fps)snprintf(expected,sizeof expected,"lock-%d",fps);else strcpy(expected,"off");
        mfx_set(MFX_OFF); lock.set(fps);
        assert(fakeLock==fps && mfx_requested()==MFX_OFF);
        assert(!strcmp(savedName,"graphics-frame.txt") && !strcmp(savedWord,expected));
        fakeLock=0; settings_restore_begin(); assert(fakeLock==fps && mfx_requested()==MFX_OFF);
    }
    lock.set(72); interp.set(MFX_40);
    assert(fakeLock==0 && mfx_requested()==MFX_40 && !strcmp(savedWord,"interp-2"));
    mfx_set(MFX_OFF); settings_restore_begin(); assert(fakeLock==0 && mfx_requested()==MFX_40);
    lock.set(90); assert(mfx_requested()==MFX_OFF && !strcmp(savedWord,"lock-90"));
    interp.set(MFX_30); interp.set(MFX_OFF);
    assert(fakeLock==0 && !strcmp(savedWord,"off"));
    lock.set(120);
    for(unsigned i=0;i<2;i++){
        setenv("TOTK_MFX",i?"interpmax":"0",1);fakeLock=0;mfx_set(i?MFX_MAX:MFX_OFF);
        settings_restore_begin();
        assert(fakeLock==0 && mfx_requested()==(i?MFX_MAX:MFX_OFF));
        assert(!frame_row(@"Frame lock").set);
        char word[32]; assert(runtime_setting_word("graphics-frame.txt",word,sizeof word) && !strcmp(word,"lock-120\n"));
    }
    unsetenv("TOTK_MFX");mfx_set(MFX_OFF);
    const char *bad[]={"lock-0","lock-73","lock--1","lock-90junk","lock-120 trailing","invalid"};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        runtime_setting_save("graphics-frame.txt",bad[i],"test");fakeLock=0;settings_restore_begin();assert(fakeLock==0);
    }
    runtime_setting_save("graphics-frame.txt","lock-72  ","test");settings_restore_begin();assert(fakeLock==72);
    runtime_input_key_synthetic(25,1);runtime_input_key_synthetic(25,0);assert(fakeLock==72); /* key 9 is unassigned */
    NSString *path=[@(getenv("SETTINGS_TEST_DIR")) stringByAppendingPathComponent:@"graphics-frame.txt"];
    assert([NSFileManager.defaultManager removeItemAtPath:path error:nil]);fakeLock=0;settings_restore_begin();assert(fakeLock==0);
    unsetenv("SETTINGS_TEST_DIR");lock.set(90); /* no directory: no player file is written */
    puts("pass: frame lock choices, shared persistence, interpolation, overrides, invalid/deleted files, key 9 inert");
}

/* A controller's press, as the pages' tests use it. */
static double padAt = 1000;
enum { PAD_A = 1u << 0, PAD_L1 = 1u << 6, PAD_R1 = 1u << 7, PAD_UP = 1u << 13, PAD_DOWN = 1u << 15 };
static void pad_press(uint64_t buttons) {
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:padAt += 1 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = buttons} time:padAt += 0.1 active:YES];
}

/* The 截图分享 page (shot_tab.h): its tab and place, the switch greyed out without the launcher's folder and flipped by A
   with it. TOTK_SHOT_URL is a closed port unless SHOTS_TEST_URL names the inbox's test/local-server.js: then six pictures
   are shared (three this Mac's, three another player's) and the grid, the player's own (green, Delete), the whole picture
   (A, then B; a click, then Esc), a delete, the switch's marks and reading on at the end of the list are checked.
   SHOTS_TEST_PNG: where pictures of the panel go (-grid, -picture, -zh before the extension). */
@interface TOTKShotsPage (Probe)
-(void)takeNewest:(NSDictionary *)data;
-(void)showShots:(NSArray<NSDictionary *> *)all;
@end
enum { SHOTS_PAD_B = 1u << 1 };
static TOTKShotsPage *shots_page(void) { return (TOTKShotsPage *)settingsPanel.pages[SETTINGS_PAGE_SHOTS]; }
static void shots_wait(const char *what, BOOL (^ready)(void)) {
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:25];
    while (!ready() && limit.timeIntervalSinceNow > 0) [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    if (!ready()) { fprintf(stderr, "screenshots page: no %s in 25 s (status \"%s\")\n", what, shots_page().status.stringValue.UTF8String); abort(); }
}
/* Esc as typed: through the application's event queue (where local monitors see it), then sent on. */
static void shots_escape(void) {
    NSEvent *esc = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:window.windowNumber
                                     context:nil characters:@"\x1b" charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:53];
    [NSApp postEvent:esc atStart:YES];
    NSEvent *got = [NSApp nextEventMatchingMask:NSEventMaskKeyDown untilDate:[NSDate dateWithTimeIntervalSinceNow:0.3] inMode:NSDefaultRunLoopMode dequeue:YES];
    if (got) [NSApp sendEvent:got];
    tick(); tick();
}
static NSUInteger shots_own(void) { NSUInteger n = 0; for (TOTKShotCell *c in shots_page().cells) n += c.mine && c.deleteButton; return n; }
static void shots_png(NSString *suffix) {
    const char *png = getenv("SHOTS_TEST_PNG"); if (!png) return;
    NSView *v = settingsPanel; [v displayIfNeeded];
    NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds]; [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
    NSString *path = [[@(png) stringByDeletingPathExtension] stringByAppendingFormat:@"%@.png", suffix];
    assert([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES]);
    printf("picture: %s\n", path.UTF8String);
}
/* A made-up game picture: sky, ground and a sun, in colours of its own (w x h: one is 4:3, the box stays 16:9). */
static CGImageRef shots_picture(int n, size_t w, size_t h) {
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, space, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGColorSpaceRelease(space); assert(c);
    CGContextSetFillColorWithColor(c, [NSColor colorWithHue:n / 6.0 saturation:0.45 brightness:0.92 alpha:1].CGColor);
    CGContextFillRect(c, CGRectMake(0, 0, w, h));
    CGContextSetFillColorWithColor(c, [NSColor colorWithHue:fmod(n / 6.0 + 0.3, 1) saturation:0.6 brightness:0.45 alpha:1].CGColor);
    CGContextFillRect(c, CGRectMake(0, 0, w, h * (0.25 + 0.08 * n)));
    CGContextSetFillColorWithColor(c, NSColor.whiteColor.CGColor);
    CGContextFillEllipseInRect(c, CGRectMake(w * (0.75 - 0.1 * n), h * 0.65, h * 0.18, h * 0.18));
    CGImageRef img = CGBitmapContextCreateImage(c); CGContextRelease(c); return img;
}
/* Shared as player `board` (nil: this Mac's own id), with shot_upload.h's own body and post. */
static void shots_share(int n, NSString *board) {
    CGImageRef img = shots_picture(n, n == 3 ? 1024 : 1920, n == 3 ? 768 : 1080);
    NSMutableDictionary *body = [totk_shot_body(img) mutableCopy]; CGImageRelease(img); assert(body);
    if (board) body[@"board_id"] = board;
    NSData *json = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    __block NSInteger status = 0;
    dispatch_sync(totk_shot_worker(), ^{ status = totk_shot_post(json); });
    if (status != 200) { fprintf(stderr, "screenshots page: sharing picture %d answered %ld\n", n, (long)status); abort(); }
}
/* The HDR / EDR choice (runtime/hdr_auto.h, frontend.m front_hdr_auto): off, on, auto. No window: front_hdr_auto takes
   the screen's potential EDR value from the test. */
static void hdr_start(const char *env, const char *file) {
    if (env) setenv("TOTK_HDR", env, 1); else unsetenv("TOTK_HDR");
    if (file) runtime_setting_save("hdr.txt", file, "test"); else runtime_setting_remove("hdr.txt");
    front_hdr_init();
}
static void hdr_probe(void) {
    assert(getenv("SETTINGS_TEST_DIR"));
    unsetenv("TOTK_HDR_CONTROL"); unsetenv("TOTK_MFX");
#if !defined(TOTK_GAME_V143) && !defined(GAME_BOTW190) && !defined(GAME_BOTW2)
    /* 1.2.1 and Breath of the Wild 1.6.0 have no HDR: no row, and auto changes nothing */
    hdr_start("auto", "auto"); front_hdr_auto(16, "probe XDR");
    assert(!totk_hdr_available() && front_hdr_choice() == HDR_CHOICE_OFF && !front_hdr_enabled());
    for (TOTKSettingRow *r in settings_rows()) assert(![r.title hasPrefix:@"HDR"]);
#else
    /* The start: TOTK_HDR, set and not empty, wins (1 on, auto auto, anything else off); otherwise hdr.txt's first word. */
    static const struct { const char *env, *file; int choice; } starts[] = {
        {NULL, NULL, HDR_CHOICE_OFF}, {NULL, "on", HDR_CHOICE_ON}, {NULL, " auto ", HDR_CHOICE_AUTO}, {NULL, "off", HDR_CHOICE_OFF},
        {NULL, "1", HDR_CHOICE_OFF}, {NULL, "  ", HDR_CHOICE_OFF}, {"", "auto", HDR_CHOICE_AUTO}, {"", "on", HDR_CHOICE_ON},
        {"1", NULL, HDR_CHOICE_ON}, {"1", "off", HDR_CHOICE_ON}, {"1", "auto", HDR_CHOICE_ON}, {"auto", NULL, HDR_CHOICE_AUTO},
        {"auto", "off", HDR_CHOICE_AUTO}, {"auto", "on", HDR_CHOICE_AUTO}, {"0", "on", HDR_CHOICE_OFF}, {"0", "auto", HDR_CHOICE_OFF}};
    for (size_t i = 0; i < sizeof starts / sizeof *starts; i++) { hdr_start(starts[i].env, starts[i].file); assert(front_hdr_choice() == starts[i].choice); }
    /* On and off are the switch as before, whatever the screen. */
    hdr_start(NULL, "on"); front_hdr_auto(1, "probe SDR monitor"); assert(front_hdr_enabled());
    hdr_start(NULL, "off"); front_hdr_auto(16, "probe XDR"); assert(!front_hdr_enabled());
    hdr_start(NULL, NULL); front_hdr_auto(16, "probe XDR"); assert(!front_hdr_enabled());   /* no setting: off, as before */
    /* No window yet: auto starts from the main screen's own potential, whichever screen that is here. The switch is
       put the other way first, so the start is seen to set it on an SDR screen and on an HDR one alike. */
    int here = NSScreen.mainScreen && NSScreen.mainScreen.maximumPotentialExtendedDynamicRangeColorComponentValue > 1;
    hdr_start(NULL, here ? "off" : "on"); assert(front_hdr_enabled() == !here);
    hdr_start("auto", NULL); assert(front_hdr_choice() == HDR_CHOICE_AUTO && front_hdr_enabled() == here);

    /* Auto as the window moves: an SDR monitor (potential 1), an XDR screen (16), back. Frame interpolation stays on
       through it: with HDR on MetalFX makes HDR frames (totk_mfx.m), so the game stays held at the mode's rate. */
    front_hdr_auto(1, "probe SDR monitor"); assert(!front_hdr_enabled());
    mfx_set(MFX_30); mfx_latch(); assert(mfx_enabled() == MFX_30);
    front_hdr_auto(16, "probe XDR"); assert(front_hdr_enabled() && mfx_enabled() == MFX_30);
    mfx_latch(); assert(mfx_enabled() == MFX_30 && mfx_requested() == MFX_30);
    front_hdr_auto(1, "probe SDR monitor"); mfx_latch(); assert(!front_hdr_enabled() && mfx_enabled() == MFX_30);
    mfx_set(MFX_OFF); mfx_latch();

    /* The canvas is drawn for the headroom the screen has now, and macOS shows it untouched: drawn for the potential 16,
       the built-in XDR screen's highlights were mapped down a second time to the 4 or so it had, dimmer than before. An
       external HDR display can report current 1.0 while it shows HDR, and a canvas drawn for that showed none: there
       the canvas is drawn for the potential. Off, or a screen without HDR, draws for SDR white. */
    hdr_start(NULL, "on");
    front_hdr_draw_for(4.18, 1.0, "probe external HDR display"); assert(front_hdr_headroom() == 4.18f);
    front_hdr_draw_for(16, 4, "probe XDR"); assert(front_hdr_headroom() == 4);
    front_hdr_draw_for(16, 1.2, "probe XDR"); assert(front_hdr_headroom() == 1.2f);
    front_hdr_draw_for(16, NAN, "probe XDR"); assert(front_hdr_headroom() == 16);
    front_hdr_draw_for(1, 1, "probe SDR monitor"); assert(front_hdr_headroom() == 1);
    front_hdr_draw_for(NAN, 1, "probe"); assert(front_hdr_headroom() == 1);
    /* The tag asks macOS for the potential, whatever the canvas is drawn for: macOS grants a tagged layer no more than
       its tag (tagged with the current 1.2, the built-in XDR screen stayed at 1.2). The HDR peak row caps it, and it is
       never below the peak a frame was drawn for. */
    front_hdr_draw_for(16, 4, "probe XDR"); assert(front_hdr_tag_for(4) == 16);
    front_hdr_draw_for(4.18, 1.0, "probe external HDR display"); assert(front_hdr_tag_for(4.18f) == 4.18f);
    runtime_setting_save("hdr-peak.txt", "4", "test"); hdr_start(NULL, "on");
    front_hdr_draw_for(16, 8, "probe XDR"); assert(front_hdr_headroom() == 8 && front_hdr_tag_for(4) == 4);
    assert(front_hdr_tag_for(8) == 8);   /* a frame drawn for 8 before the row went down to 4 keeps a tag of 8 */
    runtime_setting_remove("hdr-peak.txt"); hdr_start(NULL, "on");
    front_hdr_draw_for(4, 8, "probe XDR"); assert(front_hdr_tag_for(8) == 8);
    hdr_start(NULL, "off"); front_hdr_draw_for(16, 8, "probe XDR"); assert(front_hdr_headroom() == 1 && front_hdr_tag_for(1) == 1);
    /* The layer itself: a canvas drawn for the current headroom is shown as it is (toneMapMode never), else the highlights
       are mapped twice; one drawn for the potential (current 1) is mapped down by macOS (ifSupported), else what the
       display lacks clips. The tag stays the potential each frame: tagged with the frame's peak, the screen stayed there. */
    if (@available(macOS 26.0, *)) {
        metalLayer = [CAMetalLayer layer];
        hdr_start(NULL, "on");
        front_hdr_draw_for(16, 4, "probe XDR"); front_hdr_present_mode(1);
        assert(metalLayer.pixelFormat == MTLPixelFormatRGBA16Float && metalLayer.contentsHeadroom == 16);
        assert([metalLayer.toneMapMode isEqualToString:CAToneMapModeNever]);
        front_hdr_present_headroom(4); assert(metalLayer.contentsHeadroom == 16);
        front_hdr_draw_for(4.18, 1.0, "probe external HDR display"); front_hdr_present_headroom(4.18f);
        assert([metalLayer.toneMapMode isEqualToString:CAToneMapModeIfSupported] && fabs(metalLayer.contentsHeadroom - 4.18) < 0.01);
        front_hdr_draw_for(4.18, 2.8, "probe external HDR display"); front_hdr_present_headroom(2.8f);
        assert([metalLayer.toneMapMode isEqualToString:CAToneMapModeNever] && fabs(metalLayer.contentsHeadroom - 4.18) < 0.01);
        front_hdr_present_mode(0);
        assert(metalLayer.pixelFormat == MTLPixelFormatBGRA8Unorm && metalLayer.contentsHeadroom == 0);
        assert([metalLayer.toneMapMode isEqualToString:CAToneMapModeAutomatic]);
        metalLayer = nil;
    }

    /* hdr.txt takes each choice's word and the start reads it back. */
    unsetenv("TOTK_HDR");
    for (int c = HDR_CHOICE_OFF; c <= HDR_CHOICE_AUTO; c++) {
        runtime_front_hdr_set(c); front_hdr_auto(c == HDR_CHOICE_ON ? 1 : 16, "probe");
        assert(!strcmp(savedName, "hdr.txt") && !strcmp(savedWord, hdr_choice_word(c)) && front_hdr_choice() == c);
        assert(front_hdr_enabled() == (c != HDR_CHOICE_OFF));
        front_hdr_init(); assert(front_hdr_choice() == c);
    }

    /* The row: Off / Auto / On. It shows the choice, not the switch. Neither it nor frame interpolation changes the other. */
    TOTKSettingRow *hdr = frame_row(@"HDR / EDR"), *interp = frame_row(@"Frame interpolation (MetalFX)");
    assert(([hdr.choices isEqualToArray:@[@"Off", @"Auto (on an HDR screen)", @"On"]]));
    assert(([hdr.values isEqualToArray:@[@(HDR_CHOICE_OFF), @(HDR_CHOICE_AUTO), @(HDR_CHOICE_ON)]] && hdr.set));
    NSUInteger rows = 0; for (TOTKSettingRow *r in settings_rows()) rows += [r.title hasPrefix:@"HDR"];
    assert(rows == SETTINGS_HDR_ROWS);
    hdr.set(HDR_CHOICE_OFF); interp.set(MFX_30);
    hdr.set(HDR_CHOICE_AUTO); front_hdr_auto(1, "probe SDR monitor");
    assert(hdr.get() == HDR_CHOICE_AUTO && !front_hdr_enabled() && !strcmp(savedWord, "auto") && mfx_requested() == MFX_30);   /* auto keeps interpolation */
    interp.set(MFX_40); assert(hdr.get() == HDR_CHOICE_AUTO && mfx_requested() == MFX_40);   /* auto is off here: nothing to turn off */
    front_hdr_auto(16, "probe XDR"); assert(hdr.get() == HDR_CHOICE_AUTO && front_hdr_enabled());
    interp.set(MFX_60);   /* auto is on here: HDR stays on with interpolation */
    assert(hdr.get() == HDR_CHOICE_AUTO && front_hdr_enabled() && mfx_requested() == MFX_60);
    hdr.set(HDR_CHOICE_ON); assert(hdr.get() == HDR_CHOICE_ON && front_hdr_enabled() && mfx_requested() == MFX_60);   /* On keeps interpolation */
    mfx_latch(); assert(mfx_enabled() == MFX_60);
    hdr.set(HDR_CHOICE_OFF); assert(hdr.get() == HDR_CHOICE_OFF && !front_hdr_enabled() && !strcmp(savedWord, "off"));
    mfx_set(MFX_OFF); mfx_latch();
#endif
    puts("pass: HDR / EDR choice");
}
static void shots_probe(void) {
    const char *dir = getenv("SETTINGS_TEST_DIR"), *server = getenv("SHOTS_TEST_URL"); assert(dir);
    NSString *game = [@(dir) stringByAppendingPathComponent:@"shots/TOTK"];   /* the board id lives in the folder above */
    assert([NSFileManager.defaultManager createDirectoryAtPath:game withIntermediateDirectories:YES attributes:nil error:nil]);
    if (server) setenv("TOTK_SHOT_URL", server, 1);
    setenv("TOTK_CONTROLS", [@(dir) stringByAppendingPathComponent:@"controls.txt"].UTF8String, 1);
    settings_test_output_init();
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];

    /* A run the launcher named no folder for: the switch greyed out and out of the controller's way. */
    unsetenv("TOTK_BOARD_DIR"); g_settings_page = SETTINGS_PAGE_SHOTS; settings_show(1);
    TOTKShotsPage *page = shots_page();
    assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_SHOTS && settingsPanel.tabs.selectedSegment == settings_group_tab_index(SETTINGS_GROUP_SYSTEM) && !page.hidden);
    assert(settingsPanel.subTabs && [[settingsPanel.subTabs labelForSegment:settingsPanel.subTabs.selectedSegment] isEqualToString:@"Screenshots"] && SETTINGS_PAGE_SHOTS == SETTINGS_PAGE_BOARD + 1);
    { NSInteger activeGroups[SETTINGS_GROUPS]; assert(settingsPanel.tabs.segmentCount == settings_active_groups(activeGroups)); }
    assert(settings_tab_page(settings_pages() - 1) == (vr_enabled() ? SETTINGS_PAGE_VR : SETTINGS_HAS_BLUEPRINTS ? SETTINGS_PAGE_BLUEPRINTS : SETTINGS_HAS_CLARITY ? SETTINGS_PAGE_CLARITY : SETTINGS_HAS_CHARACTERS && SETTINGS_SHOW_CHARACTERS ? SETTINGS_PAGE_CHARACTERS : SETTINGS_HAS_CHEATS ? SETTINGS_PAGE_CHEATS : SETTINGS_PAGE_SHOTS));
    for (int t = 0; t < settings_pages(); t++) assert(settings_tab_page(t) != SETTINGS_PAGE_CHARACTERS || SETTINGS_SHOW_CHARACTERS);   /* hidden (user 2026-12-06) */
#if SETTINGS_HAS_CLARITY
    {   /* the 画面清晰度 page (settings_clarity.h): four rows; what is in force read from the mod library's record */
        NSUInteger n = 0; for (TOTKSettingRow *r in settingsPanel.allRows) n += r.page == SETTINGS_PAGE_CLARITY;
        assert(n == 4 && [settings_page_title(SETTINGS_PAGE_CLARITY) isEqualToString:@"Clarity"] && settings_page_group(SETTINGS_PAGE_CLARITY) == SETTINGS_GROUP_GRAPHICS);
        const char *profile = getenv("TOTK_PROFILE_DIR"); char *kept = profile ? strdup(profile) : NULL;
        NSString *data = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"clarity-probe-%d", getpid()]];
        setenv("TOTK_PROFILE_DIR", [data stringByAppendingPathComponent:@"profile"].fileSystemRepresentation, 1);
        int preset, caves; clarity_now(&preset, &caves);
        assert(preset == CLARITY_OFF && caves == 1 && !clarity_pending());   /* no library: 原版 */
        clarity_pick = CLARITY_BALANCED; assert(clarity_pending()); clarity_pick = -1;
        /* what 应用并重启 hands the job: caves a JSON boolean (tab_mods._flag refuses 1 / 0) */
        assert([clarity_args(CLARITY_BALANCED, 1) isEqualToString:@"{\"caves\":true,\"preset\":\"balanced\"}"]);
        assert([clarity_args(CLARITY_OFF, 0) isEqualToString:@"{\"caves\":false,\"preset\":null}"]);
        assert([clarity_args(CLARITY_CRYSTAL, 2 != 0) isEqualToString:@"{\"caves\":true,\"preset\":\"crystal\"}"]);
        NSString *lib = [data stringByAppendingPathComponent:@"mod-library/v143"];
        [NSFileManager.defaultManager createDirectoryAtPath:lib withIntermediateDirectories:YES attributes:nil error:NULL];
        [@"{\"enabled\": [\"builder-clarity\"], \"clarity\": {\"preset\": \"balanced\", \"caves\": false}}" writeToFile:[lib stringByAppendingPathComponent:@"library.json"] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        clarity_now(&preset, &caves);
        assert(preset == CLARITY_BALANCED && caves == 0 && !clarity_pending());
        clarity_pick = CLARITY_OFF; assert(clarity_pending()); clarity_pick = -1;
        [NSFileManager.defaultManager removeItemAtPath:data error:NULL];
        if (kept) { setenv("TOTK_PROFILE_DIR", kept, 1); free(kept); } else unsetenv("TOTK_PROFILE_DIR");
        clarity_now(&preset, &caves); assert(preset == CLARITY_OFF);
    }
#endif
#if SETTINGS_HAS_CHEATS
    {   /* the 金手指 page (cheat_tab.h) from the fake engine above: a heading, one switch on, one refused with its reason, no master */
        [settingsPanel selectPage:SETTINGS_PAGE_CHEATS];
        TOTKCheatsPage *cheats = (TOTKCheatsPage *)settingsPanel.pages[SETTINGS_PAGE_CHEATS];
        assert(!cheats.hidden && cheats.switches.count == 2 && cheats.switches[0].enabled && !cheats.switches[1].enabled);
        assert([cheats.problems[1].stringValue isEqualToString:@"main+0x10 is the app's own code"] && [cheats.state.stringValue containsString:@"277178B7DBA1B6D4"]);
        assert([settingsPanel.controllerTargets containsObject:cheats.switches[0]] && ![settingsPanel.controllerTargets containsObject:cheats.switches[1]]);
        if (getenv("CHEATS_TEST_PNG")) {   /* a picture of the page, for a look */
            if (getenv("CHEATS_TEST_ZH")) { setenv("TOTK_UI_LANG", "zh", 1); [cheats rebuild]; [cheats refresh]; }   /* its Chinese names */
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.6]];   /* the page's fade-in */
            NSView *v = settingsPanel; NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds]; [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
            [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(getenv("CHEATS_TEST_PNG")) atomically:YES];
        }
        cheats.switches[0].state = NSControlStateValueOn; [cheats flipped:cheats.switches[0]];
        assert(runtime_cheats_state(1) == 1 && cheats.switches[0].state == NSControlStateValueOn);
        [cheats.switches[0] setState:NSControlStateValueOff]; [cheats flipped:cheats.switches[0]]; assert(runtime_cheats_state(1) == 0);
        [settingsPanel selectPage:SETTINGS_PAGE_SHOTS];
    }
#endif
#if SETTINGS_HAS_CHARACTERS
    {   /* 角色替换: a download of several mods offered as parts to choose (character_parts.h; 2026-12-05, a wolf Link of 47
           folders refused as several): one folder at a time, one of each 必要配置 group, 安装所选 only when each is filled */
        TOTKCharactersPage *chars = (TOTKCharactersPage *)settingsPanel.pages[SETTINGS_PAGE_CHARACTERS];
        NSArray<NSString *> *parts = @[@"P/Free", @"P/Std/W Ver3.2", @"P/Std/W【必要配置1】a", @"P/Std/W【必要配置1】b", @"P/Std/W【可选功能】c"];
        [chars offerParts:parts target:@"/nonexistent/parts.zip" mod:@5];
        assert(chars.choice && chars.scroll.hidden && chars.partBoxes.count == 5 && chars.choiceButtons.count == 7 && !chars.partsInstall.enabled);
        assert([chars.partBoxes[1].title isEqualToString:@"Ver3.2"] && [chars.partBoxes[2].title isEqualToString:@"【必要配置1】a"] && [chars.partBoxes[0].title isEqualToString:@"Free"]);
        [chars togglePart:chars.partBoxes[1]];
        assert(!chars.partsInstall.enabled && [chars.message containsString:@"1"]);          /* 必要配置1 still empty */
        [chars togglePart:chars.partBoxes[3]];
        assert(chars.partsInstall.enabled && chars.partBoxes[1].state == NSControlStateValueOn && chars.partBoxes[3].state == NSControlStateValueOn);
        [chars togglePart:chars.partBoxes[2]];                                                 /* the other item of group 1 */
        assert(chars.partBoxes[2].state == NSControlStateValueOn && chars.partBoxes[3].state == NSControlStateValueOff && chars.partsInstall.enabled);
        [chars togglePart:chars.partBoxes[0]];                                                 /* another folder: the rest go */
        assert(chars.partBoxes[0].state == NSControlStateValueOn && chars.partBoxes[1].state == NSControlStateValueOff && chars.partsInstall.enabled);
        [chars cancelParts:nil];
        assert(!chars.choice && !chars.scroll.hidden && !chars.choiceParts && !chars.partBoxes);
        /* the row of the mod coming down (user 2026-12-05: "在 row 上显示 进度条 和取消 按钮"): a bar, the amount, 取消 */
        [chars.records setArray:@[@{@"_idRow": @7, @"_sName": @"Wolf"}, @{@"_idRow": @8, @"_sName": @"Other"}]]; [chars layoutList];
        NSTextField *sub = [chars.installs[0].superview viewWithTag:CHARACTER_TAB_SUB_TAG]; NSString *detail = sub.stringValue;
        chars.busy = YES; chars.downloadMod = @7; [chars showDownloadRow];
        assert(chars.downloadBar && chars.downloadBar.superview == chars.installs[0].superview && chars.downloadCancel == chars.installs[0]);
        assert([chars.installs[0].title isEqualToString:@"Cancel"] && chars.installs[0].action == @selector(cancelDownload:));
        assert(NSMaxX(chars.installs[0].frame) <= NSWidth(chars.installs[0].superview.frame) && NSMaxX(chars.downloadBar.frame) < NSMinX(chars.installs[0].frame));
        chars.downloadFraction = 0.07; chars.downloadAmount = character_tab_amount(8400000, 119051131); [chars updateDownloadRow]; [chars refresh];
        assert(chars.downloadBar.doubleValue == 0.07 && [sub.stringValue isEqualToString:@"8.4 of 119.1 MB (7%)"]);
        assert(chars.installs[0].enabled && !chars.installs[1].enabled);                    /* busy: only 取消 */
        [chars.records insertObject:@{@"_idRow": @6, @"_sName": @"New"} atIndex:0]; [chars layoutList];   /* laid out again */
        assert([chars.installs[1].title isEqualToString:@"Cancel"] && chars.downloadBar.superview == chars.installs[1].superview);
        sub = [chars.installs[1].superview viewWithTag:CHARACTER_TAB_SUB_TAG];
        chars.busy = NO; [chars endDownloadRow];
        assert(!chars.downloadMod && !chars.downloadBar && [chars.installs[1].title isEqualToString:@"Download"] && chars.installs[1].action == @selector(install:));
        assert([sub.stringValue isEqualToString:detail]);
        /* one in use per category (user 2026-12-05 "b"): each row's button from the library and the game's folder
           (character_library.h), the one in use outlined and marked; 我的模型 adds 删除 */
        NSDictionary *dl = @{@6: @{@"stems": @[@"a"], @"meta": @{@"category": @(SETTINGS_GAMEBANANA_CHARACTERS), @"_sName": @"New"}},
                             @7: @{@"stems": @[@"b"], @"meta": @{@"category": @(SETTINGS_GAMEBANANA_CHARACTERS), @"_sName": @"Wolf"}},
                             @8: @{@"stems": @[@"c"], @"meta": @{@"category": @(SETTINGS_GAMEBANANA_MODELS), @"_sName": @"Other"}}};
        chars.downloads = dl;
        chars.library = @{@6: @{@"state": @(CHARACTER_OFF), @"ids": @[@"a"], @"wear": @"Wear: Hylian Hood"}, @7: @{@"state": @(CHARACTER_LIVE), @"ids": @[@"b"], @"on": @[@"b"], @"wear": @"Wear: Cap of the Wild"},
                          @8: @{@"state": @(CHARACTER_PENDING), @"ids": @[@"c"], @"on": @[@"c"]}};
        [chars layoutList]; [chars refresh];
        assert([chars.installs[0].title isEqualToString:@"Use"] && chars.installs[0].action == @selector(useMod:));
        assert([chars.installs[1].title isEqualToString:@"Stop using"] && chars.installs[1].action == @selector(stopMod:));
        assert([chars.installs[2].title isEqualToString:@"Restart the game"] && chars.installs[2].action == @selector(restartGame:));
        NSTextField *liveLine = [chars.installs[1].superview viewWithTag:CHARACTER_TAB_SUB_TAG];
        assert([((NSTextField *)[chars.installs[0].superview viewWithTag:CHARACTER_TAB_SUB_TAG]).stringValue hasPrefix:@"Wear: Hylian Hood · "]);   /* what to wear (user 2026-12-05 "1 做") */
        assert([liveLine.stringValue hasPrefix:@"✓ In use · in the game · Wear: Cap of the Wild"] && chars.installs[1].superview.layer.borderWidth > 0 && chars.installs[0].superview.layer.borderWidth == 0);
        assert([[chars currentLine] isEqualToString:@"Character: Wolf (in the game) · Model: Other (after a restart)"]);
        /* 2026-12-06 (user: "为什么？"): a mod the tool cannot switch on says why and offers no Use (删除 only, 我的模型);
           one that Use reads again keeps Use with its line */
        chars.library = @{@6: @{@"state": @(CHARACTER_UNUSABLE), @"ids": @[@"a"], @"why": @"Made for TOTK 1.1.0–1.1.1 and could not be converted for 1.4.3: it cannot be used."},
                          @7: @{@"state": @(CHARACTER_OFF), @"ids": @[@"b"], @"why": @"Made for TOTK 1.1.0–1.1.1: Use converts it for 1.4.3."}, @8: @{@"state": @(CHARACTER_OFF), @"ids": @[@"c"]}};
        [chars layoutList]; [chars refresh];
        NSTextField *unusable = [chars.installs[0].superview viewWithTag:CHARACTER_TAB_SUB_TAG];
        assert([chars.installs[0].title isEqualToString:@"Cannot use"] && !chars.installs[0].action && !chars.installs[0].enabled);
        assert([unusable.stringValue hasPrefix:@"Made for TOTK 1.1.0–1.1.1 and could not be converted"] && [unusable.textColor isEqual:NSColor.systemRedColor]);
        assert(chars.installs[0].superview.layer.borderWidth == 0);
        assert([chars.installs[1].title isEqualToString:@"Use"] && chars.installs[1].action == @selector(useMod:));
        assert([((NSTextField *)[chars.installs[1].superview viewWithTag:CHARACTER_TAB_SUB_TAG]).stringValue hasPrefix:@"Made for TOTK 1.1.0–1.1.1: Use converts it"]);
        assert([[chars currentLine] isEqualToString:@"Character: original · Model: original"]);
        chars.downloads = @{@6: dl[@6]}; chars.library = @{@6: @{@"state": @(CHARACTER_DOWNLOADED), @"ids": @[]}}; [chars layoutList];   /* 7 not downloaded */
        assert([chars.installs[0].title isEqualToString:@"Install"] && chars.installs[0].action == @selector(installLocal:));
        assert([chars.installs[1].title isEqualToString:@"Download"] && chars.installs[1].action == @selector(install:));
        assert([[chars currentLine] isEqualToString:@"Character: original · Model: original"]);
        chars.notes[@7] = @"Download failed (offline)"; [chars layoutList];
        assert([chars.installs[1].title isEqualToString:@"Try again"] && [((NSTextField *)[chars.installs[1].superview viewWithTag:CHARACTER_TAB_SUB_TAG]).stringValue hasPrefix:@"Download failed (offline)"]);
        [chars.notes removeAllObjects]; chars.downloads = dl;
        chars.kind.selectedSegment = 2; [chars showMine];
        assert(chars.mine && chars.records.count == 3 && chars.deletes.count == 3 && chars.more.hidden);
        NSButton *del = chars.deletes[0], *main0 = chars.installs[0];
        assert(del.action == @selector(deleteMod:) && NSMaxX(del.frame) < NSMinX(main0.frame) && del.superview == main0.superview);
        assert(NSMaxX([main0.superview viewWithTag:CHARACTER_TAB_TITLE_TAG].frame) < NSMinX(del.frame));
        assert(del.enabled == main0.enabled);   /* both need the Launcher's tools; the probe's app has none: both off */
        del.enabled = main0.enabled = YES; NSArray *targets = [chars targets];   /* a controller reaches 删除 before the row's button */
        assert([targets indexOfObject:del] != NSNotFound && [targets indexOfObject:del] < [targets indexOfObject:main0]);
        chars.kind.selectedSegment = 0; chars.downloads = nil; chars.library = nil;
        {   /* a stopped download (user 2026-12-05: "必须支持 续传"): its row says how much has come and 继续下载 */
            const char *profile = getenv("TOTK_PROFILE_DIR"); char *kept = profile ? strdup(profile) : NULL;
            NSString *data = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"resume-probe-%d", getpid()]];
            setenv("TOTK_PROFILE_DIR", [data stringByAppendingPathComponent:@"profile"].fileSystemRepresentation, 1);
            NSString *dir = [data stringByAppendingPathComponent:@"mod-downloads/9"];
            [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
            [[NSData dataWithBytes:"x" length:1] writeToFile:[dir stringByAppendingPathComponent:@".resume"] atomically:YES];
            [[NSJSONSerialization dataWithJSONObject:@{@"file": @{@"_sFile": @"w.zip", @"_nFilesize": @119051131}, @"got": @8400000} options:0 error:NULL]
             writeToFile:[dir stringByAppendingPathComponent:@".resume.json"] atomically:YES];
            [chars.records setArray:@[@{@"_idRow": @9, @"_sName": @"Wolf"}]]; [chars layoutList];
            NSTextField *paused = [chars.installs[0].superview viewWithTag:CHARACTER_TAB_SUB_TAG];
            assert([chars.installs[0].title isEqualToString:@"Continue"] && chars.installs[0].action == @selector(resumeDownload:));
            assert([paused.stringValue hasPrefix:@"Paused · 8.4 of 119.1 MB (7%)"]);
            [NSFileManager.defaultManager removeItemAtPath:data error:NULL]; [chars layoutList];
            assert([chars.installs[0].title isEqualToString:@"Download"]);
            if (kept) { setenv("TOTK_PROFILE_DIR", kept, 1); free(kept); } else unsetenv("TOTK_PROFILE_DIR");
        }
        /* a long list: every row's button its own width at the row's right, its name and line beside it (2026-12-05: the
           tags of the name and the line were 8 and 7, so rows 8 and 9 found their own button and shrank it to 20 px) */
        NSMutableArray *many = [NSMutableArray array];
        for (int i = 0; i < 12; i++) [many addObject:@{@"_idRow": @(100 + i), @"_sName": [NSString stringWithFormat:@"Mod %d", i]}];
        [chars.records setArray:many];
        chars.downloads = @{@(108): @{@"stems": @[@"r"], @"meta": @{@"category": @(SETTINGS_GAMEBANANA_CHARACTERS)}}};
        chars.library = @{@(108): @{@"state": @(CHARACTER_PENDING), @"ids": @[@"r"], @"on": @[@"r"]}}; [chars layoutList];
        for (NSButton *b in chars.installs) {
            NSView *band = b.superview; NSView *name = [band viewWithTag:CHARACTER_TAB_TITLE_TAG], *line = [band viewWithTag:CHARACTER_TAB_SUB_TAG];
            assert(name != b && line != b && [name isKindOfClass:NSTextField.class] && [line isKindOfClass:NSTextField.class]);
            assert(NSWidth(b.frame) >= 40 && NSMaxX(b.frame) <= NSWidth(band.frame) && NSMaxX(name.frame) < NSMinX(b.frame) && NSMaxX(line.frame) < NSMinX(b.frame));
        }
        assert([chars.installs[8].title isEqualToString:@"Restart the game"] && NSWidth(chars.installs[8].frame) > NSWidth(chars.installs[7].frame));
        chars.downloads = nil; chars.library = nil;
        [chars.records removeAllObjects]; [chars layoutList];
    }
#endif
    assert(!page.toggle.enabled && [page.state.stringValue isEqualToString:@"This run shares no screenshots"] && ![settingsPanel.controllerTargets containsObject:page.toggle]);
    for (NSInteger p = 0; p < (NSInteger)settingsPanel.pages.count; p++) assert(settingsPanel.pages[(NSUInteger)p].hidden == (p != SETTINGS_PAGE_SHOTS));
    /* 截屏 (user 2026-11-11): the capture button's request (screenshot.h screenshot_request is what it calls in the game), by a
       click or a controller's A, with or without sharing; the panel stays open. */
    assert(shot_tab_take == screenshot_request && [page.takeButton.title isEqualToString:@"Take screenshot"] && page.takeButton.enabled && !page.takeButton.hidden);
    assert(NSMaxX(page.takeButton.frame) <= NSWidth(page.bounds) - 10 && NSMinY(page.takeButton.frame) >= NSMinY(page.toggle.frame) - 4 &&
           NSMaxX(page.toggle.frame) < NSMinX(page.takeButton.frame));   /* the switch's line, at its right */
    assert([settingsPanel.controllerTargets isEqualToArray:(@[page.takeButton, page.folderButton, settingsPanel.homeButton])]);
    /* 截图保存目录 (user 2026-11-11: moved here from the input page): the folder in force and 更改文件夹…, under the nickname. */
    assert([page.folderButton.title isEqualToString:@"Change Folder…"] && [page.folderLabel.stringValue hasPrefix:@"Screenshot folder: /"]);
    assert(NSMaxY(page.folderButton.frame) <= NSMinY(page.nick.frame) && NSMaxY(page.scroll.frame) <= NSMinY(page.folderButton.frame) && NSMaxX(page.folderButton.frame) <= NSWidth(page.bounds) - 10);
    assert(NSMaxX(page.folderLabel.frame) <= NSMinX(page.folderButton.frame));
    shot_tab_take = probe_shot_tab_take;
    [page.takeButton performClick:nil]; assert(shotTabTakes == 1 && settingsOpen && !page.hidden);
    pad_press(PAD_A); pad_press(PAD_A);   /* the first shows where the controller is */
    assert(shotTabTakes == 2 && settingsOpen);
    settings_show(0);

    setenv("TOTK_BOARD_DIR", game.UTF8String, 1);
    NSString *other = NSUUID.UUID.UUIDString.lowercaseString;
    if (server) for (int n = 0; n < 6; n++) shots_share(n, n % 2 ? other : nil);   /* the newest (5) another player's */
    settings_show(1); page = shots_page();
    assert(page.toggle.enabled && page.toggle.state == NSControlStateValueOff && !totk_shot_on());
    assert([page.state.stringValue isEqualToString:@"Off: nothing is sent"] && settingsPanel.controllerTargets.firstObject == page.toggle && settingsPanel.controllerTargets[1] == page.takeButton);
    assert(settingsPanel.controllerTargets[2] == page.nick.button && [page.nick.button.title isEqualToString:@"Change"]);   /* the nickname's 修改 (nick_row.h) */
    if (!server) {
        /* No server: the read fails and says it tries again; A on the switch turns sharing on and off. */
        shots_wait("failed read", ^BOOL{ return [page.status.stringValue hasPrefix:@"The screenshots could not be read ("]; });
        assert([page.status.stringValue hasSuffix:@"); trying again in a minute"] && page.cells.count == 0);
        pad_press(PAD_A); pad_press(PAD_A);   /* the first shows where the controller is */
        assert(totk_shot_on() && page.toggle.state == NSControlStateValueOn && [page.state.stringValue isEqualToString:@"On: every screenshot is shared, up to 20 a day"]);
        pad_press(PAD_A); assert(!totk_shot_on() && [page.state.stringValue isEqualToString:@"Off: nothing is sent"]);
        settings_show(0); return;
    }
    /* Off: everyone's pictures, none marked as the player's (no id is sent). */
    shots_wait("list", ^BOOL{ return page.cells.count == 6; });
    assert(shots_own() == 0 && page.status.stringValue.length == 0 && !page.next);
    for (NSUInteger i = 1; i < page.shots.count; i++) assert([page.shots[i - 1][@"id"] longLongValue] > [page.shots[i][@"id"] longLongValue]);   /* newest first */
    /* On (A): read again at once, the player's own three marked, each with its Delete after it for the controller. */
    pad_press(PAD_A); pad_press(PAD_A); assert(totk_shot_on());
    shots_wait("own pictures", ^BOOL{ return shots_own() == 3; });
    NSArray<TOTKShotCell *> *cells = page.cells; NSArray *targets = settingsPanel.controllerTargets;
    assert(!cells[0].mine && cells[1].mine && !cells[2].mine && cells[3].mine && !cells[0].deleteButton);
    assert(targets.count == 4 + 6 + 3 + 1 && targets[0] == page.toggle && targets[1] == page.takeButton && targets[2] == page.nick.button && targets[3] == page.folderButton && targets[4] == cells[0] && targets[5] == cells[1] && targets[6] == cells[1].deleteButton && targets.lastObject == settingsPanel.homeButton);
    assert(NSMaxY(page.scroll.frame) <= NSMinY(page.nick.frame) && NSMinY(page.nick.frame) >= 0 && NSMaxY(page.nick.frame) <= NSMinY(page.state.frame));   /* the row between the state line and the grid */
    assert(NSWidth(cells[0].frame) * 4 + 3 * SHOT_TAB_GAP <= NSWidth(page.grid.frame) && NSMinX(cells[3].frame) > NSMinX(cells[2].frame));   /* four to a row */
    assert(NSMinY(cells[4].frame) > NSMinY(cells[0].frame));
    shots_wait("thumbnails", ^BOOL{ for (TOTKShotCell *c in page.cells) if (!c.thumb.image) return NO; return YES; });
    shots_png(@"-grid");
    /* A on a picture: the whole of it over the page; B closes it and the panel stays open. */
    settingsPanel.controllerIndex = 4; [settingsPanel controllerHighlight]; pad_press(PAD_A);
    assert(page.viewer && page.viewer.superview == page && NSEqualRects(page.viewer.frame, page.bounds));
    shots_wait("whole picture", ^BOOL{ return page.viewer.image.image != nil; });
    assert(page.viewer.image.image.size.width == 1920 && page.viewer.status.hidden);
    shots_png(@"-picture");
    pad_press(SHOTS_PAD_B); assert(!page.viewer && settingsOpen);
    /* A click on a thumbnail shows it too; Esc (through the event queue, as typed) closes the picture, not the panel. */
    NSPoint at = [cells[3] convertPoint:NSMakePoint(NSMidX(cells[3].bounds), NSMidY(cells[3].bounds)) toView:nil];
    NSEvent *up = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:at modifierFlags:0 timestamp:0 windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:0];
    assert([cells[3] hitTest:[cells[3].superview convertPoint:at fromView:nil]] == cells[3]);
    [cells[3] mouseUp:up]; assert(page.viewer);
    shots_escape(); assert(!page.viewer && settingsOpen);
    /* ... and it is the picture's own key monitor that does it: without it the same Esc leaves the picture (this hidden
       window is never the key one, so the game view's Esc, which closes the panel, is not reached here). */
    [cells[3] mouseUp:up]; assert(page.viewer && page.viewer.keyMonitor);
    [NSEvent removeMonitor:page.viewer.keyMonitor]; page.viewer.keyMonitor = nil;
    shots_escape(); assert(page.viewer && settingsOpen);
    pad_press(SHOTS_PAD_B); assert(!page.viewer && settingsOpen);
    /* Delete (A on the button): gone from the grid, and from the server's list read again. */
    NSString *gone = cells[1].shotId;
    settingsPanel.controllerIndex = 6; [settingsPanel controllerHighlight]; pad_press(PAD_A);
    shots_wait("delete", ^BOOL{ return page.cells.count == 5 && shots_own() == 2; });
    for (NSDictionary *s in page.shots) assert(![s[@"id"] isEqual:gone]);
    shots_wait("list read again", ^BOOL{ return !page.fetching && page.fetchedAt > 0; });
    assert(page.cells.count == 5 && settingsPanel.controllerTargets.count == 4 + 5 + 2 + 1);
    /* A picture of the player's just shared (shot_upload.h posts TOTK_SHOT_SHARED_NOTE once the server took it): the list is
       read at once, not at the next minute. Without the note nothing reads it in the next second and a half. */
    shots_share(2, other);
    NSDate *still = [NSDate dateWithTimeIntervalSinceNow:1.5];
    while (still.timeIntervalSinceNow > 0) [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(page.cells.count == 5 && !page.fetching);
    totk_shot_announce();
    shots_wait("list read on the note", ^BOOL{ return page.cells.count == 6; });
    /* Off again: the marks go. */
    settingsPanel.controllerIndex = 0; [settingsPanel controllerHighlight]; pad_press(PAD_A); assert(!totk_shot_on());
    shots_wait("marks gone", ^BOOL{ return shots_own() == 0 && page.cells.count == 6; });
    /* The end of the list: a full page with "next" (made up here: the server holds 5), scrolled to its end, reads the
       older ones with before= and puts them below. */
    NSMutableArray *made = [NSMutableArray array];
    for (int i = 0; i < 60; i++) [made addObject:@{@"id": [NSString stringWithFormat:@"%d", 1000 - i], @"name": @"Test", @"at": @"2026-11-11T00:00:00.000Z", @"w": @1920, @"h": @1080, @"me": @NO}];
    [page showShots:@[]]; page.fetchedAt = CACurrentMediaTime();   /* no minute's read in between */
    [page takeNewest:@{@"shots": made, @"next": @"941"}];
    assert(page.cells.count == 60 && [page.next isEqualToString:@"941"] && !page.fetchingMore);
    [page.grid scrollPoint:NSMakePoint(0, NSHeight(page.grid.frame))];
    shots_wait("older pictures", ^BOOL{ return page.cells.count == 66 && !page.next; });
    assert([page.shots[60][@"id"] longLongValue] < 941);
    settings_show(0);
    /* In Chinese, for the picture. */
    setenv("TOTK_UI_LANG", "zh", 1); g_settings_page = SETTINGS_PAGE_SHOTS; settings_show(1); page = shots_page();
    pad_press(PAD_A); pad_press(PAD_A); assert(totk_shot_on());
    shots_wait("list", ^BOOL{ return page.cells.count == 6 && shots_own() == 2; });
    shots_wait("thumbnails", ^BOOL{ for (TOTKShotCell *c in page.cells) if (!c.thumb.image) return NO; return YES; });
    assert([[settingsPanel.tabs labelForSegment:SETTINGS_PAGE_SHOTS] isEqualToString:@"截图分享"] && [page.state.stringValue isEqualToString:@"已开启：每张截图自动分享，每天最多 20 张"]);
    shots_png(@"-zh");
    settings_show(0); setenv("TOTK_UI_LANG", "en", 1);
}

/* The player's nickname (nick_row.h): one row on the 排行榜 and 截图分享 pages. Without NICK_TEST_URL: the row in a run
   without the launcher's folder (greyed, out of the controller's way), "not set" before any id (nothing read), and 修改
   through the text bar to a send that gets no answer (network error, orange). With NICK_TEST_URL (the root of the inbox's
   test/local-server.js) and NICK_TEST_TAKEN (a nickname another player holds, set over HTTP by the test): a board record
   and a picture of this Mac's id; from the board page by the controller, 修改 → "Link": GET /v1/name answers it, the board
   and the pictures list it, and no upload switch went on; the 截图分享 row shows it without another read; NICK_TEST_TAKEN
   is refused as taken (orange) and "Link" stays; an empty entry clears it. NICK_TEST_PNG=<path prefix>: pictures of both
   pages with a nickname and with a refusal, in English and Chinese, and in a 600 pt panel. */
static TOTKBoardPage *nick_board(void) { return (TOTKBoardPage *)settingsPanel.pages[SETTINGS_PAGE_BOARD]; }
static void nick_wait(const char *what, BOOL (^ready)(void)) {
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:25];
    while (!ready() && limit.timeIntervalSinceNow > 0) [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    if (!ready()) { fprintf(stderr, "nickname: no %s in 25 s (state \"%s\", row \"%s\")\n", what, nick_board().state.stringValue.UTF8String, nick_board().nick.label.stringValue.UTF8String); abort(); }
}
static void nick_png(NSString *name) {
    const char *png = getenv("NICK_TEST_PNG"); if (!png) return;
    /* the panel's layers as Core Animation composes them (as the VR capture does); cacheDisplayInRect: sometimes left the
       panel's own layer background out */
    [settingsPanel layoutSubtreeIfNeeded]; [settingsPanel displayIfNeeded]; [CATransaction flush];
    NSSize z = settingsPanel.bounds.size; const CGFloat k = 2;
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)(z.width * k) pixelsHigh:(NSInteger)(z.height * k)
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    NSGraphicsContext *context = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    CGContextScaleCTM(context.CGContext, k, k); [settingsPanel.layer renderInContext:context.CGContext]; [context flushGraphics];
    NSString *path = [NSString stringWithFormat:@"%s-%s-%@.png", png, getenv("TOTK_UI_LANG"), name];
    assert([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES]);
    printf("picture: %s\n", path.UTF8String);
}
/* The text bar after 修改: up (the panel closed), filled with `initial`; `text` typed in its place and confirmed; the
   panel back on the same page. */
static void nick_enter(TOTKNickRow *row, NSString *initial, NSString *text) {
    if (row) [row.button performClick:nil];
    nick_wait("text bar", ^BOOL{ return openBar != nil && !settingsOpen; });
    if (![openBar.field.stringValue isEqualToString:initial]) { fprintf(stderr, "nickname: the bar has \"%s\"\n", openBar.field.stringValue.UTF8String); abort(); }
    assert(openBar.maxUnits == NICK_ROW_MAX && openBar.minUnits == 0 && ![openBar allowed:'/'] && [openBar allowed:' ']);
    openBar.field.stringValue = @""; [openBar refilter];
    if (text.length) runtime_front_text_test("type", text.UTF8String);
    tick();
    runtime_front_text_test("enter", "");
    nick_wait("panel back", ^BOOL{ return settingsOpen && openBar == nil; });
}
static BOOL nick_state(NSTextField *state, NSString *text, NSColor *color) {
    return [state.stringValue isEqualToString:text] && [state.textColor isEqual:color];
}
static NSString *nick_read(void) {
    __block NSString *got = nil, *why = nil; __block BOOL came = NO;
    totk_name_fetch(^(NSString *name, NSString *error) { got = name; why = error; came = YES; });
    nick_wait("nickname read", ^BOOL{ return came; });
    assert(!why);
    return got;
}
static NSDictionary *nick_board_entry(NSString *name) {
    for (NSDictionary *e in nick_board().entries) if ([e[@"name"] isEqual:name]) return e;
    return nil;
}
static NSArray *nick_shots(void) {
    __block NSDictionary *list = nil; __block BOOL came = NO;
    totk_shot_fetch(nil, ^(NSDictionary *data, NSString *error) { (void)error; list = data; came = YES; });
    nick_wait("pictures read", ^BOOL{ return came; });
    assert(list);
    return list[@"shots"];
}
/* The row's place on a page: under the state line, above the list, the button after the name and inside the page. */
static void nick_fits(NSView *page, TOTKNickRow *row, NSTextField *state, NSView *list) {
    assert(NSMaxY(row.frame) <= NSMinY(state.frame) && NSMinY(row.frame) >= NSMaxY(list.frame) && NSMaxX(row.frame) <= NSWidth(page.bounds) - 10);
    assert(NSMaxX(row.label.frame) <= NSMinX(row.button.frame) && NSMaxX(row.button.frame) <= NSWidth(row.bounds) && row.label.frame.size.width > 40);
    assert(row.label.frame.size.width >= ceil([row.label.stringValue sizeWithAttributes:@{NSFontAttributeName: row.label.font}].width));   /* the name whole */
}
/* 访问主页 (user 2026-11-11): the site's home on its root (the inbox's), with this game, the view of the page shown
   (board / contrib, the photo wall's #wall from the 截图分享 page) and the player's public codes when this Mac has their
   ids; never an id itself. Returns the query items; the fragment is checked here. */
static NSDictionary *home_query(NSInteger page) {
    NSURLComponents *site = [NSURLComponents componentsWithURL:settings_home_url(page) resolvingAgainstBaseURL:NO];
    NSURLComponents *root = contrib_tab_root();
    assert(site && root && [site.host isEqualToString:root.host] && [(site.port ?: @0) isEqual:(root.port ?: @0)] && [site.path isEqualToString:@"/"]);
    NSMutableDictionary *items = [NSMutableDictionary dictionary];
    for (NSURLQueryItem *i in site.queryItems) items[i.name] = i.value;
    assert([items[@"game"] isEqual:@GAME_INBOX_ID]);
    assert(page == SETTINGS_PAGE_BOARD ? [items[@"view"] isEqual:@"board"] : page == SETTINGS_PAGE_CONTRIB ? [items[@"view"] isEqual:@"contrib"] : !items[@"view"]);
    assert(page == SETTINGS_PAGE_SHOTS ? [site.fragment isEqual:@"wall"] : !site.fragment);
    NSString *bid = totk_board_id(NO);
    NSString *path = totk_contrib_path(), *install = path ? [NSString stringWithContentsOfFile:totk_contrib_side(path, @"install") encoding:NSUTF8StringEncoding error:nil] : nil;
    assert(!bid || ![site.URL.absoluteString containsString:bid]);
    assert(!install.length || ![site.URL.absoluteString containsString:[install stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]]);
    return items;
}
static void nick_probe(void) {
    const char *dir = getenv("SETTINGS_TEST_DIR"), *server = getenv("NICK_TEST_URL"), *taken = getenv("NICK_TEST_TAKEN"); assert(dir);
    NSString *game = [@(dir) stringByAppendingPathComponent:@"nick/TOTK"];   /* the board id lives in the folder above */
    assert([NSFileManager.defaultManager createDirectoryAtPath:game withIntermediateDirectories:YES attributes:nil error:nil]);
    if (server) {
        setenv("TOTK_NAME_URL", [@(server) stringByAppendingString:@"/v1/name"].UTF8String, 1);
        setenv("TOTK_BOARD_URL", [@(server) stringByAppendingString:@"/v1/board"].UTF8String, 1);
        setenv("TOTK_SHOT_URL", [@(server) stringByAppendingString:@"/v1/shots"].UTF8String, 1);
    }
    setenv("TOTK_CONTROLS", [@(dir) stringByAppendingPathComponent:@"controls.txt"].UTF8String, 1);
    settings_test_output_init();
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];

    /* No folder from the launcher: no nickname here, and 修改 greyed and out of the controller's way, on both pages. */
    unsetenv("TOTK_BOARD_DIR"); g_settings_page = SETTINGS_PAGE_BOARD; settings_show(1);
    TOTKBoardPage *board = nick_board();
    assert(settingsOpen && [board.nick.label.stringValue isEqualToString:@"Nickname: not available in this run"] && !board.nick.button.enabled);
    assert([board.nick.button.title isEqualToString:@"Change"] && [settingsPanel.controllerTargets isEqualToArray:@[settingsPanel.homeButton]]);
    assert(!home_query(SETTINGS_PAGE_BOARD)[@"code"]);   /* no id: no code */
    [settingsPanel selectPage:SETTINGS_PAGE_SHOTS]; assert(![settingsPanel.controllerTargets containsObject:shots_page().nick.button] && !shots_page().nick.button.enabled);
    settings_show(0);

    /* A folder but no id yet: "not set", and nothing is read (no id is made to read). */
    setenv("TOTK_BOARD_DIR", game.UTF8String, 1);
    assert(!totk_board_id(NO));
    g_settings_page = SETTINGS_PAGE_BOARD; settings_show(1); board = nick_board();
    nick_wait("row without an id", ^BOOL{ return [nick_board().nick.label.stringValue isEqualToString:@"Nickname: not set (the anonymous code shows)"]; });
    assert(board.nick.button.enabled && [settingsPanel.controllerTargets isEqualToArray:(@[board.toggle, board.nick.button, settingsPanel.homeButton])]);
    nick_fits(board, board.nick, board.state, board.table.enclosingScrollView);
    assert(!totk_board_id(NO));
    if (!server) {
        /* 修改, then a send nobody answers: the panel back on the page, the refusal in orange, the row as it was. */
        nick_enter(board.nick, @"", @"Link");
        board = nick_board();
        assert(settingsPanel.page == SETTINGS_PAGE_BOARD);
        nick_wait("network error", ^BOOL{ return nick_state(nick_board().state, @"Nickname not changed: network error, try again later", NSColor.systemOrangeColor); });
        board = nick_board();
        assert([board.nick.label.stringValue isEqualToString:@"Nickname: not set (the anonymous code shows)"] && board.nick.button.enabled);
        assert(!totk_board_on() && !totk_shot_on());
        settings_show(0); return;
    }
    assert(taken && *taken);

    /* This Mac's player on the board and with a picture, under the anonymous code. */
    NSString *me = totk_board_id(YES); assert(me);
    NSDictionary *record = @{@"schema": @1, @"game": @GAME_INBOX_ID, @"board_id": me, @"game_version": @"1.0.0", @"app_build": @"test", @"platform": @"mac",
        @"os": @"macOS 26.0", @"chip": @"Apple M4", @"gpu_cores": @10, @"memory_gb": @16,
        @"settings": @{@"lock": @0, @"interp": @0, @"out_w": @1920, @"out_h": @1080, @"scene_w": @1920, @"scene_h": @1080, @"metalfx": @NO, @"display_hz": @60},
        @"stats": @{@"seconds": @600, @"frames": @36000, @"avg": @60.0, @"median": @60.0, @"low1": @50.0, @"max": @61.0, @"interp_fps": @0}};
    assert(totk_board_post(record));
    shots_share(0, nil);
    settings_show(0); g_settings_page = SETTINGS_PAGE_BOARD; settings_show(1); board = nick_board();
    nick_wait("board", ^BOOL{ return nick_board().entries.count == 1 && [nick_board().nick.label.stringValue isEqualToString:@"Nickname: not set (the anonymous code shows)"]; });
    NSString *code = board.entries[0][@"name"];
    assert(code.length == 6 && ![board.entries[0][@"nick"] boolValue]);
    /* 访问主页 from this page: the board, with the code the server names this player by, and the board read with it marks
       their row; a click and a controller's A open it (here: kept, no browser). */
    NSDictionary *site = home_query(SETTINGS_PAGE_BOARD); assert([site[@"code"] isEqual:code]);
    NSURL *marked = [NSURL URLWithString:[NSString stringWithFormat:@"%s/v1/board?game=%s&code=%@", server, GAME_INBOX_ID, code]];
    NSDictionary *listing = [NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfURL:marked] options:0 error:nil];
    NSDictionary *mine = nil; for (NSDictionary *g in listing[@"data"][@"groups"]) for (NSDictionary *e in g[@"entries"]) if ([e[@"me"] boolValue]) mine = e;
    assert(mine && [mine[@"name"] isEqual:code]);
    settings_home_open = probe_home_open;
    [settingsPanel.homeButton performClick:nil]; assert(homeOpens == 1 && [homeOpened isEqual:settings_home_url(SETTINGS_PAGE_BOARD)] && settingsOpen);
    pad_press(PAD_DOWN);
    for (int n = 0; n < 4 && settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex] != settingsPanel.homeButton; n++) pad_press(PAD_DOWN);
    pad_press(PAD_A); assert(homeOpens == 2 && settingsOpen);
    settings_home_open = settings_home_open_default;
    settings_show(0); g_settings_page = SETTINGS_PAGE_BOARD; settings_show(1); board = nick_board();
    nick_wait("board again", ^BOOL{ return nick_board().entries.count == 1; });

    /* The controller reaches 修改 after the switch; A opens the bar, empty; "Link" is set. */
    pad_press(PAD_DOWN); assert(g_settings_controller_active);
    for (int n = 0; n < 4 && settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex] != board.nick.button; n++) pad_press(PAD_DOWN);
    assert(settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex] == board.nick.button);
    pad_press(PAD_A);
    nick_enter(nil, @"", @"Link");
    assert(settingsPanel.page == SETTINGS_PAGE_BOARD);
    nick_wait("nickname set", ^BOOL{ return nick_state(nick_board().state, @"Nickname set to \"Link\"", NSColor.systemGreenColor); });
    board = nick_board();
    assert([board.nick.label.stringValue isEqualToString:@"Nickname: Link"] && board.nick.button.enabled);
    assert(!totk_board_on() && !totk_shot_on());   /* a nickname turns on no upload switch */
    assert([nick_read() isEqualToString:@"Link"]);
    nick_wait("board read again", ^BOOL{ NSDictionary *e = nick_board_entry(@"Link"); return e && [e[@"nick"] boolValue]; });
    assert(!nick_board_entry(code));
    NSArray *shots = nick_shots(); assert(shots.count == 1 && [shots[0][@"name"] isEqual:@"Link"] && [shots[0][@"nick"] boolValue]);

    /* The 截图分享 page: the same nickname, at once (read once per opening), its 修改 after 截屏 for the controller. */
    [settingsPanel selectPage:SETTINGS_PAGE_SHOTS];
    TOTKShotsPage *page = shots_page();
    assert([page.nick.label.stringValue isEqualToString:@"Nickname: Link"] && settingsPanel.controllerTargets[2] == page.nick.button);
    nick_fits(page, page.nick, page.state, page.scroll);
    shots_wait("pictures with the nickname", ^BOOL{ return page.shots.count == 1 && [page.shots[0][@"name"] isEqual:@"Link"]; });

    /* A nickname another player holds: refused as taken, in orange; "Link" stays. */
    nick_enter(page.nick, @"Link", @(taken));
    assert(settingsPanel.page == SETTINGS_PAGE_SHOTS);
    nick_wait("taken", ^BOOL{ return nick_state(shots_page().state, @"Nickname not changed: this nickname is taken", NSColor.systemOrangeColor); });
    page = shots_page();
    assert([page.nick.label.stringValue isEqualToString:@"Nickname: Link"] && [nick_read() isEqualToString:@"Link"]);
    [settingsPanel selectPage:SETTINGS_PAGE_BOARD]; tick();
    assert(nick_state(nick_board().state, @"Nickname not changed: this nickname is taken", NSColor.systemOrangeColor));   /* the same line on the other page */

    /* Empty clears it, no question asked: the anonymous code again everywhere. */
    nick_enter(nick_board().nick, @"Link", @"");
    nick_wait("cleared", ^BOOL{ return nick_state(nick_board().state, @"Nickname cleared: the anonymous code shows", NSColor.systemGreenColor); });
    assert([nick_board().nick.label.stringValue isEqualToString:@"Nickname: not set (the anonymous code shows)"] && nick_read() == nil);
    nick_wait("board with the code", ^BOOL{ return nick_board_entry(code) != nil; });
    shots = nick_shots(); assert([shots[0][@"name"] isEqual:code] && ![shots[0][@"nick"] boolValue]);

    /* Pictures: both pages with a nickname and with a refusal, in English and Chinese, then in a 600 pt panel. */
    if (getenv("NICK_TEST_PNG")) {
        for (int zh = 0; zh < 2; zh++) {
            setenv("TOTK_UI_LANG", zh ? "zh" : "en", 1);
            NSString *name = zh ? @"海拉鲁的林克" : @"Link";
            settings_show(0); g_settings_page = SETTINGS_PAGE_BOARD; settings_show(1);
            nick_enter(nick_board().nick, zh ? @"Link" : @"", name);   /* the English pass's is there */
            nick_wait("board with the nickname", ^BOOL{ return nick_board_entry(name) != nil && [nick_board().nick.label.stringValue hasSuffix:name]; });
            nick_png(@"board-nick");
            [settingsPanel selectPage:SETTINGS_PAGE_SHOTS];
            shots_wait("pictures with the nickname", ^BOOL{ TOTKShotsPage *p = shots_page();
                return p.cells.count == 1 && [p.shots[0][@"name"] isEqual:name] && p.cells[0].thumb.image; });
            nick_png(@"shots-nick");
            nick_enter(shots_page().nick, name, @(taken));
            nick_wait("taken", ^BOOL{ return [shots_page().state.textColor isEqual:NSColor.systemOrangeColor]; });
            shots_wait("thumbnails", ^BOOL{ TOTKShotsPage *p = shots_page(); return p.cells.count == 1 && p.cells[0].thumb.image; });
            nick_png(@"shots-error");
            [settingsPanel selectPage:SETTINGS_PAGE_BOARD];
            nick_wait("board", ^BOOL{ return nick_board_entry(name) != nil; });
            nick_png(@"board-error");
        }
    }
    /* A window 604 pt wide: the panel's narrowest (600 pt); the row still between the state line and the list, whole. */
    settings_show(0); setenv("TOTK_UI_LANG", "en", 1); nick_row_flash = nil;   /* the Chinese pass's refusal */
    NSSize was = window.contentView.bounds.size; [window setContentSize:NSMakeSize(604, 720)];
    g_settings_page = SETTINGS_PAGE_BOARD; settings_show(1);
    assert(NSWidth(settingsPanel.frame) == SETTINGS_NARROW_W);
    board = nick_board();
    nick_wait("narrow board", ^BOOL{ return nick_board().entries.count == 1 && [nick_board().nick.label.stringValue hasPrefix:@"Nickname: "]; });
    nick_fits(board, board.nick, board.state, board.table.enclosingScrollView);
    nick_png(@"board-narrow");
    [settingsPanel selectPage:SETTINGS_PAGE_SHOTS]; page = shots_page();
    nick_fits(page, page.nick, page.state, page.scroll);
    shots_wait("narrow pictures", ^BOOL{ TOTKShotsPage *p = shots_page(); return p.cells.count == 1 && p.cells[0].thumb.image; });
    nick_png(@"shots-narrow");
    settings_show(0); [window setContentSize:was];
}

/* 着色器贡献 (contrib_tab.h, user 2026-11-11): laid out as the 排行榜 page. The panel's 访问主页 from it opens the site's
   contributors for this game with the player's 8-hex pseudonym, sha256("player:" + install id) as the server names them
   (MacNativeGamesWeb lib/admin.js pseudonym); with no install id yet (nothing sent) no player and none is made; never the
   id itself. The list is the site's (GET /v1/stats): with CONTRIB_TEST_URL (a local inbox where the Python test
   sent two players' rows, this Mac's with its install id below, the other with more) both are listed, most first, and
   this Mac's row is marked once its id is there; without, the read fails and says so. */
static void contrib_site_fits(TOTKContribPage *page) {
    assert(NSMaxY(page.counts.frame) <= NSMinY(page.state.frame) && NSMaxY(page.state.frame) <= NSMinY(page.toggle.frame) + 4);
    assert(NSMaxY(page.table.enclosingScrollView.frame) <= NSMinY(page.counts.frame) && NSMinY(page.table.enclosingScrollView.frame) >= NSMaxY(page.note.frame));
    CGFloat used = 0; for (NSTableColumn *c in page.table.tableColumns) used += c.width + page.table.intercellSpacing.width;
    assert(used <= page.table.enclosingScrollView.contentSize.width);   /* every column shows without scrolling sideways */
}
static void contrib_wait(const char *what, BOOL (^ready)(void)) {
    for (int i = 0; i < 250 && !ready(); i++) { [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]]; [settingsPanel refreshContribPage]; }
    if (!ready()) { fprintf(stderr, "contributions: no %s in 25 s (status \"%s\")\n", what, ((TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB]).status.stringValue.UTF8String); abort(); }
}
static void contrib_probe(void) {
    const char *dir = getenv("SETTINGS_TEST_DIR"), *server = getenv("CONTRIB_TEST_URL"); assert(dir);
    setenv("TOTK_STATS_URL", server ? server : "http://127.0.0.1:9", 1);
    NSString *folder = [@(dir) stringByAppendingPathComponent:@"contrib"];
    assert([NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil]);
    NSString *file = [folder stringByAppendingPathComponent:@"shader-list-contribution-test.txt"];
    assert([@"" writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    setenv("TOTK_SHADER_CONTRIB", file.UTF8String, 1); unsetenv("TOTK_SHADER_SEED");
    NSString *side = totk_contrib_side(file, @"install");
    settings_test_output_init();
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    settings_home_open = probe_home_open; homeOpens = 0;
    /* Opened on another page, the board and contributors pages read nothing (2026-11-15: the panel is made again at
       every opening, and each opening read both from the site); shown, below, they read at once. */
    g_settings_page = SETTINGS_PAGE_DISPLAY; settings_show(1); [settingsPanel refresh];
    TOTKContribPage *unseenContrib = (TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB];
    TOTKBoardPage *unseenBoard = (TOTKBoardPage *)settingsPanel.pages[SETTINGS_PAGE_BOARD];
    assert(!unseenContrib.fetching && !unseenContrib.fetchedAt && !unseenBoard.fetching && !unseenBoard.fetchedAt);
    settings_show(0);
    /* No install id yet: the contributors without a player, and no id made by asking. */
    g_settings_page = SETTINGS_PAGE_CONTRIB; settings_show(1);
    TOTKContribPage *page = (TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB];
    contrib_site_fits(page);
    assert([settingsPanel.controllerTargets isEqualToArray:(@[page.toggle, settingsPanel.homeButton])]);
    assert([page.counts.stringValue isEqualToString:@"0 shaders and pipelines contributed · nothing new found yet"]);
    assert(!home_query(SETTINGS_PAGE_CONTRIB)[@"player"] && ![NSFileManager.defaultManager fileExistsAtPath:side] && !page.me);
    if (server) {
        contrib_wait("list", ^BOOL{ return ((TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB]).players.count == 2; });
        assert(page.status.stringValue.length == 0 && [page.table numberOfRows] == 2);
    } else {
        contrib_wait("failed read", ^BOOL{ return [((TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB]).status.stringValue hasPrefix:@"The contributors could not be read ("]; });
        assert(page.players.count == 0);
    }
    [settingsPanel.homeButton performClick:nil]; assert(homeOpens == 1 && [homeOpened isEqual:settings_home_url(SETTINGS_PAGE_CONTRIB)] && settingsOpen);
    /* An install id: its pseudonym, the one the server lists; the row marked; a controller's A opens the site too. */
    NSString *install = @"0f0f0f0f-0000-4000-8000-000000001234";
    assert([[install stringByAppendingString:@"\n"] writeToFile:side atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    NSData *d = [[@"player:" stringByAppendingString:install] dataUsingEncoding:NSUTF8StringEncoding]; unsigned char h[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(d.bytes, (CC_LONG)d.length, h);
    NSString *expected = [NSString stringWithFormat:@"%02x%02x%02x%02x", h[0], h[1], h[2], h[3]];
    [settingsPanel refreshContribPage]; assert([page.me isEqualToString:expected]);
    NSDictionary *items = home_query(SETTINGS_PAGE_CONTRIB); assert([items[@"player"] isEqual:expected]);
    assert([home_query(SETTINGS_PAGE_SHOTS)[@"player"] isEqual:expected] && [home_query(SETTINGS_PAGE_DISPLAY)[@"player"] isEqual:expected]);   /* every page carries it */
    if (server) {
        /* the other player sent more, so this Mac's is second, in green and bold */
        assert(![page.players[0][@"player"] isEqual:expected] && [page.players[1][@"player"] isEqual:expected]);
        assert([page.players[0][@"shaders"] integerValue] > [page.players[1][@"shaders"] integerValue]);
        NSTextField *mine = (NSTextField *)[page.table viewAtColumn:1 row:1 makeIfNecessary:YES], *other = (NSTextField *)[page.table viewAtColumn:1 row:0 makeIfNecessary:YES];
        assert([mine.stringValue isEqualToString:expected] && [mine.textColor isEqual:NSColor.systemGreenColor] && ![other.textColor isEqual:NSColor.systemGreenColor]);
        assert([((NSTextField *)[page.table viewAtColumn:0 row:1 makeIfNecessary:YES]).stringValue isEqualToString:@"2"]);
        const char *otherName = getenv("CONTRIB_TEST_OTHER_NAME");   /* the other player sent their board id and has a nickname: shown */
        if (otherName) assert([other.stringValue isEqualToString:@(otherName)] && [page.players[0][@"nick"] boolValue] && ![page.players[1][@"nick"] boolValue]);
    }
    pad_press(PAD_DOWN);
    for (int n = 0; n < 3 && settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex] != settingsPanel.homeButton; n++) pad_press(PAD_DOWN);
    assert(settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex] == settingsPanel.homeButton);
    pad_press(PAD_A); assert(homeOpens == 2 && [homeOpened.absoluteString containsString:[@"player=" stringByAppendingString:expected]]);
    /* The panel's narrowest (600 pt): the same layout, every column in view. */
    settings_show(0); [window setContentSize:NSMakeSize(604, 720)];
    g_settings_page = SETTINGS_PAGE_CONTRIB; settings_show(1);
    assert(NSWidth(settingsPanel.frame) == SETTINGS_NARROW_W);
    contrib_site_fits((TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB]);
    if (server && getenv("CONTRIB_TEST_PNG")) {   /* a picture of the page, for a look */
        contrib_wait("list again", ^BOOL{ return ((TOTKContribPage *)settingsPanel.pages[SETTINGS_PAGE_CONTRIB]).players.count > 0; });
        NSView *v = settingsPanel; NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds]; [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
        [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(getenv("CONTRIB_TEST_PNG")) atomically:YES];
    }
    settings_home_open = settings_home_open_default;
    settings_show(0);
}
/* The labelled-stops slider and a row that greys out (settings_stops, TOTKSettingRow.enabled), on a panel of just those two rows. */
/* 自适应窗口分辨率 (settings_game.h, user 2026-12-08): on, the canvas is the largest 16:9 size the window's pixels hold (at
   most the swapchain), MetalFX off and Resolution greyed; a resize applies half a second after; off, the saved pick
   again; a start with it on applies it in place of the saved pick. */
static uint64_t window_fit(void) {   /* the expected canvas, worked out here apart from settings_window_res_fit */
    CGFloat s = window.backingScaleFactor > 0 ? window.backingScaleFactor : 1;
    double pw = round(window.contentView.bounds.size.width * s), ph = round(window.contentView.bounds.size.height * s);
    unsigned mw, mh; assert(runtime_output_canvas_max(&mw, &mh));
    double h = fmin(fmax(ph, pw * 9 / 16), fmin((double)mh, mw * 9.0 / 16));   /* covers the window both ways */
    unsigned u = (unsigned)floor(h / 18 + 1e-3);
    return (uint64_t)(u * 18) << 32 | u * 32;
}
static void settle(double seconds) { [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]]; tick(); }
static void window_res_probe(void) {
    NSString *follow = @"Resolution follows the window";
    assert(getenv("SETTINGS_TEST_DIR"));
    unsetenv("TOTK_MFX"); unsetenv("TOTK_OUTPUT_RES"); unsetenv("TOTK_MFX_OUTPUT"); unsetenv("TOTK_MFX_UPSCALE");
    settings_test_output_init(); settings_test_aspect_init(16.0 / 9);
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    settings_show(1); assert(settingsOpen);
    pick(@"Resolution", @"1080p + MetalFX upscaling"); window.contentView.frame = NSMakeRect(0, 0, 1280, 720);
    [window setContentSize:NSMakeSize(1280, 720)];
    assert(runtime_output_mode() == OUTPUT_MODE_METALFX && !switched(follow));
    assert(row(@"Resolution").control.enabled);

    flip(follow, YES);
    uint64_t want = window_fit();
    assert(runtime_output_size_current() == want && !mfxup_output_enabled() && switched(follow));
    [settingsPanel.timer fire]; assert(!row(@"Resolution").control.enabled);   /* greyed: the window decides */
    char word[16]; assert(runtime_setting_word("graphics-window-res.txt", word, sizeof word) && !strncmp(word, "on", 2));

    [window setContentSize:NSMakeSize(960, 540)]; settings_window_res_view(); settings_window_res_view();   /* a drag: one apply */
    assert(runtime_output_size_current() == want);   /* not yet: the window has to stay put */
    settle(0.8);
    uint64_t smaller = window_fit();
    assert(smaller != want && runtime_output_size_current() == smaller);

    /* A window wider than 16:9: the aspect ratio is its shape (no bars), Aspect ratio greyed. */
    [window setContentSize:NSMakeSize(1280, 600)]; settings_window_res_view(); settle(0.8);
    assert(fabsf(runtime_aspect_ratio() - 1280.0f / 600) < 0.01f && runtime_output_size_current() == window_fit());
    [settingsPanel.timer fire]; assert(!row(@"Aspect ratio").control.enabled);

    flip(follow, NO);
    assert(runtime_output_mode() == OUTPUT_MODE_METALFX && mfxup_output_enabled() && !switched(follow));   /* the saved pick */
    assert(fabsf(runtime_aspect_ratio() - 16.0f / 9) < 0.01f);   /* no ratio saved: the game's 16:9, not Auto */
    assert(!runtime_aspect_auto());
    /* With TOTK_ASPECT=21:9 set BEFORE init (g_aspect_named=1), toggling Follow-window on in a non-16:9 window overwrites
       g_aspect_wide, and toggling it back off must still restore 21:9 (immutable runtime_aspect_start()). */
    setenv("TOTK_ASPECT", "21:9", 1);
    settings_test_aspect_init(16.0 / 9);
    assert(fabsf(runtime_aspect_start() - 21.0f / 9) < 0.001f && fabsf(runtime_aspect_ratio() - 21.0f / 9) < 0.001f);
    [window setContentSize:NSMakeSize(1280, 800)];   /* 16:10 window (1.6) */
    flip(follow, YES);
    assert(fabsf(runtime_aspect_ratio() - 1.6f) < 0.01f && fabsf(runtime_aspect_start() - 21.0f / 9) < 0.001f);
    flip(follow, NO);
    assert(!runtime_aspect_auto() && fabsf(runtime_aspect_ratio() - 21.0f / 9) < 0.01f && fabsf(runtime_aspect_start() - 21.0f / 9) < 0.001f);
    setenv("TOTK_ASPECT", "0", 1);
    settings_test_aspect_init(16.0 / 9);
    flip(follow, YES); flip(follow, NO);
    assert(!runtime_aspect_auto() && fabsf(runtime_aspect_ratio() - 16.0f / 9) < 0.01f);
    unsetenv("TOTK_ASPECT");
    settings_test_aspect_init(16.0 / 9);
    [settingsPanel.timer fire]; assert(row(@"Aspect ratio").control.enabled);
    [settingsPanel.timer fire]; assert(row(@"Resolution").control.enabled);
    assert(runtime_setting_word("graphics-window-res.txt", word, sizeof word) && !strncmp(word, "off", 3));
    settings_show(0);

    /* A start with it on: the window's canvas, not the saved pick (1080p + MetalFX). */
    runtime_setting_save("graphics-window-res.txt", "on", "test");
    assert(runtime_output_mode_set(OUTPUT_MODE_OFF));
    runtime_setting_save("graphics-aspect.txt", "1.6", "test");   /* a saved 16:10 the window's shape wins over */
    settingsWindowRes = 0; settings_restore_start(); settings_restore_ready();
    assert(settingsWindowRes && settingsPendingOutput < 0 && settingsPendingAspect <= 0 && runtime_output_size_current() == window_fit() && !mfxup_output_enabled());
    CGFloat sc = window.backingScaleFactor > 0 ? window.backingScaleFactor : 1;
    assert(fabsf(runtime_aspect_ratio() - (float)(round(window.contentView.bounds.size.width * sc) / round(window.contentView.bounds.size.height * sc))) < 0.01f);
    runtime_setting_remove("graphics-aspect.txt");
    runtime_setting_save("graphics-window-res.txt", "off", "test");
}
static void stops_probe(void) {
    [NSApplication sharedApplication];
    __block int current = 20, last = -1; __block BOOL on = YES;
    TOTKSettingRow *stops = settings_stops(@"Stops", @[@"a", @"b", @"c"], @[@10, @20, @30], ^int{ return current; }, ^(int v) { current = last = v; });
    __block int switchSets = 0;   /* the switch reads on; a set is counted */
    TOTKSettingRow *sw = settings_row(@"Switch", nil, nil, ^int{ return 1; }, ^(int v) { (void)v; switchSets++; });
    sw.enabled = ^BOOL{ return on; };
    __block BOOL slideOn = YES;   /* a third row: stops that grey out ("Upscale to" while MetalFX is off) */
    TOTKSettingRow *dim = settings_stops(@"Dim", @[@"x", @"y"], @[@0, @1], ^int{ return 0; }, ^(int v) { (void)v; });
    dim.enabled = ^BOOL{ return slideOn; };
    stops.page = sw.page = dim.page = SETTINGS_PAGE_DISPLAY;
    settingsPanel = [[TOTKSettingsPanel alloc] initWithRows:@[stops, sw, dim]];
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY]; settings_refresh_all();
    NSSlider *s = (NSSlider *)stops.control;
    assert([s isKindOfClass:NSSlider.class] && s.numberOfTickMarks == 3 && !s.continuous && s.allowsTickMarkValuesOnly);
    assert(s.minValue == 0 && s.maxValue == 2);
    assert(s.integerValue == 1 && [stops.valueLabel.stringValue isEqualToString:@"b"]);
    assert(stops.valueLabel.alignment == NSTextAlignmentRight);
    NSString *wide = @"2K (2560×1440)";
    assert([wide sizeWithAttributes:@{NSFontAttributeName: stops.valueLabel.font}].width <= stops.valueLabel.frame.size.width);
    s.integerValue = 2; [stops changed:s];
    assert(last == 30 && [stops.valueLabel.stringValue isEqualToString:@"c"]);
    last = -1; [stops changed:s];   /* released on the stop it already has: nothing applied again (a Resolution pick
                                       makes the rows again and sizes the window) */
    assert(last == -1 && [stops.valueLabel.stringValue isEqualToString:@"c"]);
    settingsPanel.controllerIndex = 0;
    [settingsPanel controllerChange:1 select:NO];   /* right from the last stop stays there, nothing applied */
    assert(s.integerValue == 2 && last == -1 && [stops.valueLabel.stringValue isEqualToString:@"c"]);
    [settingsPanel controllerChange:-1 select:NO];
    assert(s.integerValue == 1 && last == 20 && [stops.valueLabel.stringValue isEqualToString:@"b"]);
    assert(sw.control.enabled);
    /* a switch stepped to the state it has applies nothing again (right on an on switch), one that changes does */
    settingsPanel.controllerIndex = 1; [settingsPanel controllerChange:1 select:NO];
    assert(switchSets == 0 && ((NSSwitch *)sw.control).state == NSControlStateValueOn);
    [settingsPanel controllerChange:-1 select:NO]; assert(switchSets == 1);
    on = NO; settings_refresh_all();
    assert(!sw.control.enabled && ![settingsPanel controllerEnabled:1] && [settingsPanel controllerEnabled:0]);
    on = YES; settings_refresh_all(); assert(sw.control.enabled);
    /* a greyed stops row dims its label too, not only the slider */
    assert(dim.control.enabled && dim.valueLabel.alphaValue == 1);
    slideOn = NO; settings_refresh_all();
    assert(!dim.control.enabled && dim.valueLabel.alphaValue < 0.6 && ![settingsPanel controllerEnabled:2]);
    slideOn = YES; settings_refresh_all(); assert(dim.control.enabled && dim.valueLabel.alphaValue == 1);
    puts("pass: slider stops");
}
#if SETTINGS_HAS_BLUEPRINTS
/* The 蓝图 page (blueprint_tab.h, Tears of the Kingdom 1.4.3) against the inbox's test/local-server.js (BLUEPRINTS_TEST_URL,
   its /v1/shots). 我的蓝图: a save's history of two entries (one with the game's picture, one without), 分享 on the first
   (the blueprint and the picture's JPEG on the site, byte for byte), its mark read back from the site, a save that changed
   under the page (nothing sent). 网站分享: the shared one listed (mine), 选择 fetches it into the blueprints folder; with
   no history in the game it says to load a save; with one (another slot's than the newest save) the dialog offers 排第一
   and its 第 1 个, 第 2 个, the import is told the place picked and its SHA-256 and the outcome is shown; 取消 imports
   nothing. Then 撤回分享. The dialog, the outcome and the import are the page's hooks, answered here.
   BLUEPRINTS_TEST_PNG: pictures of the page (-mine, -site). */
#include <CommonCrypto/CommonDigest.h>
static NSData *bp_cai(uint8_t tag) {   /* a blueprint as the game keeps one: 6688 bytes, CmbAct, version 2, two parts */
    NSMutableData *d = [NSMutableData dataWithLength:6688]; uint8_t *b = d.mutableBytes;
    memcpy(b, "CmbAct", 6); b[8] = 2; b[9] = 2; b[10] = 1; b[0x1900] = tag;
    const char *names[] = {"SpObj_WindGenerator_A_01", "AsbObj_WoodRectangle_A_LL_01"};
    for (int i = 0; i < 2; i++) memcpy(b + 0xc + 0x118 * i + 0x98, names[i], strlen(names[i]));
    float box[6] = {0, 0, 0, 3, 4, 0}; memcpy(b + 0x1800, box, sizeof box);
    return d;
}
static NSString *bp_sha(NSData *d) {
    unsigned char h[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, h);
    NSMutableString *s = [NSMutableString string]; for (int i = 0; i < CC_SHA256_DIGEST_LENGTH; i++) [s appendFormat:@"%02x", h[i]];
    return s;
}
static NSData *bp_got(NSString *url) {   /* a GET from the local server, waited for */
    __block NSData *got = nil; __block BOOL done = NO;
    [[NSURLSession.sharedSession dataTaskWithURL:[NSURL URLWithString:url] completionHandler:^(NSData *data, NSURLResponse *r, NSError *e) {
        got = !e && [(NSHTTPURLResponse *)r statusCode] == 200 ? data : nil; done = YES; }] resume];
    wait_for(^BOOL { return done; });
    return got;
}
static NSDictionary *bp_export_answer;   /* what the fake export answers */
static void bp_fake_export(NSInteger index, void (^done)(NSDictionary *, NSString *)) {
    NSDictionary *answer = bp_export_answer;
    dispatch_async(dispatch_get_main_queue(), ^{ done(answer ? [answer dictionaryWithValuesForKeys:answer.allKeys] : nil, answer ? nil : [NSString stringWithFormat:@"no entry %ld", (long)index]); });
}
/* the 选择 dialog, the outcome and the import, answered here (blueprint_tab_ask / _tell / _import) */
static NSArray<NSString *> *bp_asked;     /* the places the dialog offered */
static NSInteger bp_answer;               /* the place the player picks, NSNotFound: 取消 */
static NSString *bp_told;                 /* "title: text" of the last message */
static NSDictionary *bp_import_got;       /* what the import was told (blueprint_import_args) */
static NSInteger bp_ask(NSString *title, NSPopUpButton *where) {
    NSMutableArray *titles = [NSMutableArray array]; for (NSMenuItem *i in where.itemArray) [titles addObject:i.title];
    bp_asked = titles; (void)title;
    if (bp_answer != NSNotFound) assert([where indexOfItemWithTag:bp_answer] >= 0);
    return bp_answer;
}
static void bp_tell(NSString *title, NSString *text) { bp_told = [NSString stringWithFormat:@"%@: %@", title, text]; }
/* the game's memory and the blueprints job for 选择 (blueprint_live_now): bp_memory_why set = the game holds no history
   (the title screen); else bp_job answers blueprint_view with bp_live (nil: the job's live_error), or fails with bp_job_fails */
static NSString *bp_memory_why, *bp_job_fails;
static NSDictionary *bp_live;
static int bp_memory_reads, bp_job_runs;
static NSString *bp_memory(NSString *name, NSDictionary **stateOut, NSString **whyOut) {
    bp_memory_reads++;
    if (bp_memory_why) { *stateOut = nil; *whyOut = bp_memory_why; return nil; }
    *stateOut = @{@"counter": @7}; *whyOut = nil;
    return [NSTemporaryDirectory() stringByAppendingPathComponent:name];
}
static void bp_job(NSString *file, void (^done)(NSDictionary *, NSString *)) {
    bp_job_runs++; assert(file);
    dispatch_async(dispatch_get_main_queue(), ^{
        if (bp_job_fails) { done(nil, bp_job_fails); return; }
        NSMutableDictionary *answer = [blueprint_view mutableCopy]; [answer removeObjectForKey:@"live"];
        if (bp_live) answer[@"live"] = bp_live; else answer[@"live_error"] = @"each blob is 6688 bytes";
        blueprint_view = answer; done(answer, nil);
    });
}
static NSString *bp_pick_answer;          /* the file 选择文件's panel answers (blueprint_tab_pick), nil: none picked */
static int bp_picked;
static NSString *bp_pick(void) { bp_picked++; return bp_pick_answer; }
static void bp_import(void (^finished)(BOOL, NSString *)) {
    bp_import_got = blueprint_import_args(blueprint_chosen()[@"path"], "/p");
    dispatch_async(dispatch_get_main_queue(), ^{ finished(YES, @"Imported: entry 2 of the Autobuild history. Go and play it in the game!"); });
}
static void bp_picture(TOTKBlueprintsPage *page, const char *suffix) {
    const char *png = getenv("BLUEPRINTS_TEST_PNG"); if (!png) return;
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.6]];
    NSView *v = settingsPanel; NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds]; [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
    NSString *path = [[@(png) stringByDeletingPathExtension] stringByAppendingFormat:@"-%s.png", suffix];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
    (void)page;
}
static void blueprints_probe(void) {
    const char *dir = getenv("SETTINGS_TEST_DIR"), *server = getenv("BLUEPRINTS_TEST_URL"); assert(dir && server);
    NSString *game = [@(dir) stringByAppendingPathComponent:@"bp/TOTK"];
    assert([NSFileManager.defaultManager createDirectoryAtPath:game withIntermediateDirectories:YES attributes:nil error:nil]);
    setenv("TOTK_BOARD_DIR", game.fileSystemRepresentation, 1); setenv("TOTK_SHOT_URL", server, 1);
    setenv("TOTK_PROFILE_DIR", [game stringByAppendingPathComponent:@"profile"].fileSystemRepresentation, 1);   /* <data> = game */
    setenv("TOTK_CONTROLS", [@(dir) stringByAppendingPathComponent:@"controls.txt"].UTF8String, 1);
    NSString *base = [@(server) stringByDeletingLastPathComponent];   /* .../v1 */
    /* the game's picture of the first entry: a 320x180 PNG with alpha, as the game writes them */
    NSString *picture = [@(dir) stringByAppendingPathComponent:@"Draft_061.png"];
    NSBitmapImageRep *png = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:320 pixelsHigh:180 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    for (int y = 0; y < 180; y++) for (int x = 0; x < 320; x++) { NSUInteger px[4] = {(NSUInteger)x * 255 / 320, 120, (NSUInteger)y * 255 / 180, 255}; [png setPixel:px atX:x y:y]; }
    assert([[png representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:picture atomically:YES]);
    NSData *first = bp_cai(1), *second = bp_cai(2);
    blueprint_view = @{@"slot": @"slot_02", @"free": @1, @"files": @[], @"history": @[
        @{@"index": @0, @"order": @0, @"favorite": @NO, @"picture": @30, @"parts": @2, @"size_m": @5.0, @"sha256": bp_sha(second)},
        @{@"index": @1, @"order": @-1, @"favorite": @NO, @"picture": @-1},
        @{@"index": @2, @"order": @1, @"favorite": @YES, @"picture": @61, @"parts": @2, @"size_m": @5.0, @"sha256": bp_sha(first), @"picture_file": picture,
          @"actors": @[@{@"actor": @"SpObj_WindGenerator_A_01", @"count": @1}]},
        /* the same blueprint again, no picture of the game's (an import): the site's stands in once it is shared */
        @{@"index": @3, @"order": @2, @"favorite": @NO, @"picture": @72, @"parts": @2, @"size_m": @5.0, @"sha256": bp_sha(first)}]};
    blueprint_read_at = [NSDate distantFuture];   /* no job: the view above stays */
    blueprint_tab_export = bp_fake_export;
    blueprint_tab_ask = bp_ask; blueprint_tab_tell = bp_tell; blueprint_tab_import = bp_import;
    blueprint_live_memory = bp_memory; blueprint_read_job = bp_job;
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    g_settings_page = SETTINGS_PAGE_BLUEPRINTS; settings_show(1);
    TOTKBlueprintsPage *page = (TOTKBlueprintsPage *)settingsPanel.pages[SETTINGS_PAGE_BLUEPRINTS];
    assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_BLUEPRINTS && !page.hidden);
    assert([settings_page_title(SETTINGS_PAGE_BLUEPRINTS) isEqualToString:@"Blueprints"] && settings_page_group(SETTINGS_PAGE_BLUEPRINTS) == SETTINGS_GROUP_PLAY);
    assert(settingsPanel.tabs.selectedSegment == settings_group_tab_index(SETTINGS_GROUP_PLAY));
    /* 网站分享 first: nothing shared yet */
    wait_for(^BOOL { return page.siteList != nil; });
    assert(blueprint_tab_view == BLUEPRINT_VIEW_SITE && page.siteButton.state == NSControlStateValueOn && page.cells.count == 0);
    assert([page.status.stringValue isEqualToString:@"No one has shared a blueprint yet"]);
    assert([settingsPanel.controllerTargets[0] isEqual:page.siteButton] && [settingsPanel.controllerTargets[1] isEqual:page.mineButton]);   /* no file import, no 导入到 */
    /* 我的蓝图 */
    [page.mineButton performClick:nil];
    wait_for(^BOOL { return page.shared != nil && page.cells.count == 3; });   /* no board id yet: nothing shared, nothing asked */
    TOTKBlueprintCell *newest = page.cells[0], *older = page.cells[1];
    assert([newest.row[@"index"] isEqual:@0] && [older.row[@"index"] isEqual:@2]);   /* newest first */
    assert([older.button.title isEqualToString:@"Share"] && older.button.enabled && [newest.button.title isEqualToString:@"Share"]);
    assert([page.state.stringValue containsString:@"slot_02"] && [page.state.stringValue containsString:@"3 / 30"]);
    BOOL (^pictured)(NSUInteger) = ^BOOL(NSUInteger i) {   /* a tile showing a picture */
        for (NSView *box in page.cells[i].subviews) for (NSView *v in box.subviews) if ([v isKindOfClass:NSImageView.class] && ((NSImageView *)v).image) return YES;
        return NO; };
    assert(pictured(1) && !pictured(2));   /* the game's picture; the import has none (nothing on the site yet) */
    assert([settingsPanel.controllerTargets containsObject:older.button]);
    /* 分享 on the entry with the picture: the blueprint and its picture on the site */
    bp_export_answer = @{@"sha256": bp_sha(first), @"cai": [first base64EncodedStringWithOptions:0], @"picture_file": picture};
    [older.button performClick:nil];
    wait_for(^BOOL { return page.shared[bp_sha(first)] != nil; });
    NSString *shareId = page.shared[bp_sha(first)], *me = totk_board_id(NO);
    assert(me && [older.button.title isEqualToString:@"Take back"] && [page.state.stringValue containsString:@"Shared"]);
    NSData *list = bp_got([base stringByAppendingString:@"/blueprints?game=totk"]);
    NSDictionary *listed = [NSJSONSerialization JSONObjectWithData:list options:0 error:nil][@"data"][@"blueprints"][0];
    assert([listed[@"id"] isEqual:shareId] && [listed[@"picture"] boolValue] && [listed[@"parts"] isEqual:@2] && ![listed[@"me"] boolValue]);
    assert(!bp_got([NSString stringWithFormat:@"%@/blueprints/%@?what=cai", base, shareId]));   /* no download without the game's id */
    assert([bp_got([NSString stringWithFormat:@"%@/blueprints/%@?what=cai&me=%@", base, shareId, me]) isEqual:first]);
    NSData *thumb = bp_got([NSString stringWithFormat:@"%@/blueprints/%@?what=thumb", base, shareId]);
    assert(thumb.length > 3 && ((const uint8_t *)thumb.bytes)[0] == 0xff && ((const uint8_t *)thumb.bytes)[1] == 0xd8);
    NSBitmapImageRep *back = [NSBitmapImageRep imageRepWithData:thumb]; assert(back.pixelsWide == 320 && back.pixelsHigh == 180);
    /* the mark read back from the site (the page shown again a minute later) */
    page.shared = nil; page.fetchedAt = 0; [page refresh];
    wait_for(^BOOL { return page.shared != nil && !page.fetching; });
    assert([page.shared[bp_sha(first)] isEqual:shareId] && page.shared.count == 1 && older.layer.borderWidth == 2);
    /* the save changed under the page: nothing sent */
    bp_export_answer = @{@"sha256": bp_sha(bp_cai(9)), @"cai": [bp_cai(9) base64EncodedStringWithOptions:0]};
    [newest.button performClick:nil];
    wait_for(^BOOL { return ![page.busy containsObject:bp_sha(second)]; });
    assert([page.state.stringValue containsString:@"The save just changed"] && !page.shared[bp_sha(second)]);
    bp_picture(page, "mine");
    /* 网站分享: the shared one, the player's own; 选择 fetches it into the blueprints folder */
    [page.siteButton performClick:nil];
    wait_for(^BOOL { return page.siteList.count == 1 && page.cells.count == 1 && !page.siteFetching; });
    TOTKBlueprintCell *shared = page.cells[0];
    assert(shared.site && [shared.row[@"id"] isEqual:shareId] && [shared.row[@"me"] boolValue] && [shared.button.title isEqualToString:@"Choose"]);
    NSString *fetched = [[game stringByAppendingPathComponent:@"blueprints"] stringByAppendingPathComponent:[NSString stringWithFormat:@"shared-%@.cai", shareId]];
    /* no history in the game yet (the title screen): read from its memory at the press, told why; nothing asked or imported */
    bp_asked = nil; bp_told = nil; bp_import_got = nil; bp_answer = NSNotFound;
    bp_memory_why = @"the game has no game data yet"; bp_memory_reads = 0; bp_job_runs = 0;
    [shared.button performClick:nil];
    wait_for(^BOOL { return bp_told != nil && ![page.busy containsObject:shareId]; });
    assert([blueprint_file isEqual:fetched] && [[NSData dataWithContentsOfFile:fetched] isEqual:first]);
    assert([bp_told hasPrefix:@"Not yet: The game's Autobuild history could not be read (the game has no game data yet)."]);
    assert(!bp_asked && !bp_import_got && bp_memory_reads == 1 && bp_job_runs == 0);
    /* in the game, the job fails, or cannot read what the game holds: told so, in its words; nothing asked */
    bp_memory_why = nil; bp_job_fails = @"No module named tools.builder_jobs"; bp_told = nil;
    [shared.button performClick:nil];
    wait_for(^BOOL { return bp_told != nil && ![page.busy containsObject:shareId]; });
    assert([bp_told isEqualToString:@"Not yet: Reading the history failed: No module named tools.builder_jobs"] && !bp_asked && !bp_import_got);
    bp_job_fails = nil; bp_live = nil; bp_told = nil;
    [shared.button performClick:nil];
    wait_for(^BOOL { return bp_told != nil && ![page.busy containsObject:shareId]; });
    assert([bp_told hasPrefix:@"Not yet: The game's Autobuild history could not be read (each blob is 6688 bytes)."] && !bp_asked && !bp_import_got);
    /* the player in the game, the page's last answer from before (user 2026-12-07: a player in the game was told there was
       none): the press reads the game's history now, and the dialog offers its places, 排第一 and 第 1, 第 2. The game
       holds another slot's history than the newest save. */
    assert(!blueprint_live_view());
    bp_live = @{@"free": [NSNull null], @"history": @[
        @{@"index": @0, @"order": @1, @"favorite": @NO, @"picture": @40, @"parts": @3, @"sha256": bp_sha(bp_cai(5))},
        @{@"index": @1, @"order": @0, @"favorite": @YES, @"picture": @41, @"parts": @2, @"sha256": bp_sha(bp_cai(6))}]};
    assert([shared.button.title isEqualToString:@"Choose"] && shared.button.enabled);   /* chosen before: can be chosen again */
    bp_told = nil; bp_answer = 0;   /* 第 2 个: entry 0 */
    [shared.button performClick:nil];
    wait_for(^BOOL { return bp_told != nil; });
    [page refresh];
    assert([page.state.stringValue containsString:@"The game's Autobuild history 2 / 30"]);
    assert([bp_asked isEqualToArray:(@[@"First (the history is full: the oldest that is not a favourite goes)",
                                       @"#1 (in place of it: 2 parts, a favourite)", @"#2 (in place of it: 3 parts)"])]);
    assert([bp_import_got isEqual:(@{@"file": fetched, @"profile": @"/p", @"replace": @0, @"expect": bp_sha(bp_cai(5))})]);
    assert([bp_told isEqualToString:@"Imported: Imported: entry 2 of the Autobuild history. Go and play it in the game!"]);
    /* 取消: nothing imported */
    bp_asked = nil; bp_told = nil; bp_import_got = nil; bp_answer = NSNotFound;
    [shared.button performClick:nil];
    wait_for(^BOOL { return bp_asked != nil && ![page.busy containsObject:shareId] && [page.state.stringValue containsString:@"Not imported"]; });
    assert(!bp_import_got && !bp_told);
    /* 选择文件 (user 2026-12-06: "还是支持 文件安装吧 流程和 网站一样，添加一个按钮 选择文件 然后继续选择 位置"): a .cai file on
       this Mac goes the same way: checked, then the same places, then the live import with that file */
    blueprint_tab_pick = bp_pick;
    assert([page.fileButton.title isEqualToString:@"Choose a file"] && [settingsPanel.controllerTargets containsObject:page.fileButton]);
    NSString *previous = blueprint_file;
    bp_pick_answer = nil; bp_picked = 0; bp_asked = nil; bp_told = nil; bp_import_got = nil;
    [page.fileButton performClick:nil];   /* nothing picked: nothing asked or imported */
    assert(bp_picked == 1 && !bp_asked && !bp_told && !bp_import_got && [blueprint_file isEqual:previous]);
    NSString *notOne = [@(dir) stringByAppendingPathComponent:@"bp/not-a-blueprint.cai"];
    [[NSData dataWithBytes:"CmbAct" length:6] writeToFile:notOne atomically:YES];   /* the right start, the wrong size */
    bp_pick_answer = notOne; bp_answer = NSNotFound;
    [page.fileButton performClick:nil];
    assert([bp_told isEqualToString:@"Not a blueprint: not-a-blueprint.cai is not one of the game's blueprint files (.cai)."]);
    assert(!bp_asked && !bp_import_got && [blueprint_file isEqual:previous]);
    NSMutableData *exported = [bp_cai(9) mutableCopy]; [exported increaseLengthBy:24];   /* a save editor's export: + the camera */
    NSString *mine = [@(dir) stringByAppendingPathComponent:@"bp/blueprint_1695015365351.cai"];
    [exported writeToFile:mine atomically:YES];
    bp_pick_answer = mine; bp_told = nil; bp_answer = 1;   /* 第 1 个: entry 1 */
    [page.fileButton performClick:nil];
    wait_for(^BOOL { return bp_told != nil; });
    assert([bp_asked isEqualToArray:(@[@"First (the history is full: the oldest that is not a favourite goes)",
                                       @"#1 (in place of it: 2 parts, a favourite)", @"#2 (in place of it: 3 parts)"])]);
    assert([blueprint_file isEqual:mine]);
    assert([bp_import_got isEqual:(@{@"file": mine, @"profile": @"/p", @"replace": @1, @"expect": bp_sha(bp_cai(6))})]);
    assert([bp_told hasPrefix:@"Imported: "]);
    bp_pick_answer = mine; bp_asked = nil; bp_told = nil; bp_import_got = nil; bp_answer = NSNotFound;   /* 取消 */
    [page.fileButton performClick:nil];
    wait_for(^BOOL { return bp_asked != nil && [page.state.stringValue containsString:@"Not imported"]; });
    assert(!bp_import_got && !bp_told);
    assert([settingsPanel.controllerTargets containsObject:shared.button] && [settingsPanel.controllerTargets containsObject:page.mineButton]);
    bp_picture(page, "site");
    /* 撤回分享 */
    [page.mineButton performClick:nil];
    wait_for(^BOOL { return page.cells.count == 3 && page.cells[1].button.enabled; });
    older = page.cells[1];
    wait_for(^BOOL { return pictured(2); });   /* the import: the shared one's picture from the site */
    [older.button performClick:nil];
    wait_for(^BOOL { return page.shared[bp_sha(first)] == nil && ![page.busy containsObject:bp_sha(first)]; });
    assert([older.button.title isEqualToString:@"Share"] && [page.state.stringValue containsString:@"Taken back"]);
    list = bp_got([base stringByAppendingString:@"/blueprints?game=totk"]);
    assert([[NSJSONSerialization JSONObjectWithData:list options:0 error:nil][@"data"][@"blueprints"] count] == 0);
    /* shared before the game drew its picture: the site has none; once the save has the picture, the page sends it */
    bp_export_answer = @{@"sha256": bp_sha(second), @"cai": [second base64EncodedStringWithOptions:0]};
    [page.cells[0].button performClick:nil];
    wait_for(^BOOL { return page.shared[bp_sha(second)] != nil && ![page.busy containsObject:bp_sha(second)]; });
    NSString *bareId = page.shared[bp_sha(second)];
    NSDictionary *(^siteRow)(void) = ^NSDictionary *{
        NSData *l = bp_got([base stringByAppendingString:@"/blueprints?game=totk"]);
        return [NSJSONSerialization JSONObjectWithData:l options:0 error:nil][@"data"][@"blueprints"][0]; };
    assert([siteRow()[@"id"] isEqual:bareId] && ![siteRow()[@"picture"] boolValue]);
    page.fetchedAt = 0; [page refresh];
    wait_for(^BOOL { return !page.fetching && [page.bare containsObject:bp_sha(second)]; });
    NSMutableArray *history = [blueprint_view[@"history"] mutableCopy];   /* the game saved: entry 0 has its picture now */
    NSMutableDictionary *drawn = [history[0] mutableCopy]; drawn[@"picture_file"] = picture; history[0] = drawn;
    NSMutableDictionary *saved = [blueprint_view mutableCopy]; saved[@"history"] = history; blueprint_view = saved;
    bp_export_answer = @{@"sha256": bp_sha(second), @"cai": [second base64EncodedStringWithOptions:0], @"picture_file": picture};
    [page refresh];
    wait_for(^BOOL { return ![page.bare containsObject:bp_sha(second)]; });
    assert([siteRow()[@"id"] isEqual:bareId] && [siteRow()[@"picture"] boolValue]);   /* the same share, now with its picture */
    assert([page.pictureTried containsObject:bp_sha(second)]);
    settings_show(0);
}
#endif
#include "phone_rows_probe.h"

int main(int argc, const char **argv) { @autoreleasepool {
    setenv("TOTK_BOARD_URL", "http://127.0.0.1:9/v1/board", 1);   /* the 排行榜 page reads no real board in a test */
    setenv("TOTK_SHOT_URL", "http://127.0.0.1:9/v1/shots", 1);    /* nor the 截图分享 page real pictures */
    setenv("TOTK_NAME_URL", "http://127.0.0.1:9/v1/name", 1);     /* nor a real nickname */
    setenv("TOTK_STATS_URL", "http://127.0.0.1:9", 1);            /* nor the 着色器贡献 page the real contributors */
    if (argc==2 && !strcmp(argv[1],"auto-attach-rows")) {
        setenv("TOTK_UI_LANG","en",1);
#ifdef GAME_BOTW2
        const int modes=1;   /* the real bw2 runtime never offers auto-attach */
#else
        const int modes=3;
#endif
#ifdef GAME_TOTK2
        const NSUInteger inputBase=16;   /* includes the Edition's button-prompt row */
#elif defined(TOTK_GAME_V143)
        const NSUInteger inputBase=17;   /* includes button prompts and Link's moves rumble */
#else
        const NSUInteger inputBase=15;
#endif
        NSUInteger baseline[SETTINGS_PAGES]={0};
        for(int mode=0;mode<modes;mode++){
            fakeAutoAvailable=mode!=0;fakeAutoLocked=mode==2;fakeAutoChoice=0;
            NSArray<TOTKSettingRow *> *rows=settings_rows();
            TOTKSettingRow *found=nil;NSUInteger counts[SETTINGS_PAGES]={0};
            for(TOTKSettingRow *r in rows){
                assert(r.page>=0 && r.page<SETTINGS_PAGES);counts[r.page]++;
                if([r.title isEqualToString:@"Auto-attach last item to arrow"])found=r;
            }
            assert(counts[SETTINGS_PAGE_INPUT]==inputBase+(mode!=0));
            if(!mode)memcpy(baseline,counts,sizeof baseline);
            for(int page=0;page<SETTINGS_PAGES;page++)
                assert(counts[page]==baseline[page]+(page==SETTINGS_PAGE_INPUT && mode!=0));
            if(!mode)assert(!found);
            else if(mode==1){assert(found.get && found.set && !found.get());found.set(1);assert(fakeAutoChoice && found.get());found.set(0);assert(!fakeAutoChoice);}
            else assert(found && !found.set && [found.choices isEqualToArray:@[@"Off"]]);
            printf("auto-attach rows mode=%d input=%lu total=%lu\n",mode,(unsigned long)counts[SETTINGS_PAGE_INPUT],(unsigned long)rows.count);
        }
        puts("PASS: auto-attach rows unavailable, off/on toggle and environment lock");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"vr-rows")) {
        /* Exercise production row construction without NSApplication, a game,
           a window, or GPU work. Unsupported settings must not be offered. */
        setenv("TOTK_UI_LANG","en",1);fakeVrEnabled=fakeVrManaged=1;
        NSMutableArray<TOTKSettingRow *> *rows=[NSMutableArray array];settings_vr_rows(rows);
        NSMutableDictionary<NSString *,TOTKSettingRow *> *byTitle=[NSMutableDictionary dictionary];
        for(TOTKSettingRow *r in rows)byTitle[r.title]=r;
        assert(byTitle[@"VR · view"] && byTitle[@"Stereo · eye distance (%)"]);
#if defined(GAME_BOTW) || defined(TOTK_GAME_V143)
        assert(!byTitle[@"Show the Quest view"] && !byTitle[@"Mac preview zoom (x)"]);
        assert(!byTitle[@"Head position (6DoF: lean, crouch)"]);
        assert(!byTitle[@"Stereo (the eyes rendered in turn)"]);
#ifdef GAME_BOTW
        assert(!byTitle[@"First person camera spring (ms, 0 = rigid)"]);
#else
        assert(byTitle[@"First person camera spring (ms, 0 = rigid)"]);
#endif
#ifdef GAME_BOTW190
        assert(!byTitle[@"VR · view"].set && [byTitle[@"VR · view"].choices isEqualToArray:@[@"Third person"]]);
#else
        assert(([byTitle[@"VR · view"].choices isEqualToArray:@[@"Third person",@"First person"]]));
#endif
#else
        assert(byTitle[@"Show the Quest view"] && byTitle[@"Mac preview zoom (x)"]);
        assert(byTitle[@"Head position (6DoF: lean, crouch)"]);
        assert(byTitle[@"Stereo (the eyes rendered in turn)"]);
        assert(byTitle[@"First person camera spring (ms, 0 = rigid)"]);
#endif
#if defined(GAME_BOTW160) || defined(TOTK_GAME_V143)
        assert(([byTitle[@"Render resolution (per eye, immediate)"].choices isEqualToArray:@[@"0.625×　1280×1380",@"0.75×　1536×1656",@"0.875×　1792×1932",@"1.0×　2048×2208",@"1.25×　2560×2760",@"1.5×　3072×3312",@"1.75×　3584×3864",@"2.0×　4096×4416"]]));
        assert(byTitle[@"Stream resolution (per eye)"]&&!byTitle[@"Stream resolution (per eye)"].set);
#else
        assert(([byTitle[@"VR · resolution (per eye)"].choices isEqualToArray:@[@"1344×1408",@"1680×1760",@"1920×2048",@"2048×2208"]]));
#endif
        puts("pass: supported VR settings rows");return 0;
    }
#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190)   /* 1.4.3's anti-aliasing rows on both */
    if(argc==2&&!strcmp(argv[1],"aa")){aa_preferences_probe();return 0;}
#endif
    if (argc==2 && !strcmp(argv[1],"stops")) { setenv("TOTK_UI_LANG","en",1); stops_probe(); return 0; }
    if (argc==2 && !strcmp(argv[1],"frame")) { frame_probe(); return 0; }
    if (argc==2 && !strcmp(argv[1],"hdr")) { setenv("TOTK_UI_LANG","en",1); hdr_probe(); return 0; }
    [NSApplication sharedApplication];
    controller_map_default(fakeMap, fakeModes); setenv("TOTK_UI_LANG", "en", 1); unsetenv("TOTK_SOURCE_COMMIT");
    fakeUsersCount = 2; fakeUsersActive = 0;   /* the store the User page reads (tests/test_users.c covers the files) */
    snprintf(fakeUsers[0].name, sizeof fakeUsers[0].name, "Local");
    snprintf(fakeUsers[1].name, sizeof fakeUsers[1].name, "Zelda");
    for (int i = 0; i < 2; i++) { arc4random_buf(&fakeUsers[i].lo, sizeof fakeUsers[i].lo); arc4random_buf(&fakeUsers[i].hi, sizeof fakeUsers[i].hi); }
    if (argc == 2 && !strcmp(argv[1], "window-res")) { window_res_probe(); puts("pass: window resolution switch"); return 0; }
#if SETTINGS_HAS_BLUEPRINTS
    if (argc == 2 && !strcmp(argv[1], "blueprints")) { blueprints_probe(); puts("pass: blueprints page with the server"); return 0; }
#endif
    if (argc == 2 && !strcmp(argv[1], "shots")) { shots_probe(); puts(getenv("SHOTS_TEST_URL") ? "pass: screenshots page with pictures" : "pass: screenshots page"); return 0; }
    if (argc == 2 && !strcmp(argv[1], "nick")) { nick_probe(); puts(getenv("NICK_TEST_URL") ? "pass: nickname with the server" : "pass: nickname"); return 0; }
    if (argc == 2 && !strcmp(argv[1], "contrib")) { contrib_probe(); puts(getenv("CONTRIB_TEST_URL") ? "pass: contribution page with the server" : "pass: contribution page"); return 0; }
    if (argc == 2 && !strcmp(argv[1], "phone")) { phone_rows_probe(); puts("pass: phone controller on the input page"); return 0; }
    if (argc == 2 && !strcmp(argv[1], "tilt")) {
        window = probe_window();
        window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
        /* With tilt mode unavailable (non-BotW builds): no tilt rows and no tiltStrip. */
        fakeTiltAvailable = 0; fakeMotionLive = 0; fakeTiltSpeed = 60; fakeTiltInvert = 0;
        g_settings_bindings_list = YES; g_settings_page = SETTINGS_PAGE_BINDINGS;
        settings_show(1); tick();
        assert(!settingsPanel.tiltStrip && settingsPanel.rows.count == 0);
        NSUInteger baseAllRows = settingsPanel.allRows.count;
        NSUInteger baseListTargets = settingsPanel.controllerTargets.count;
        settings_show(0);

        /* With tilt mode available (BotW / BotW NS2): two menus on Key bindings under the list and controller drawing. */
        fakeTiltAvailable = 1;
        g_settings_bindings_list = YES; g_settings_page = SETTINGS_PAGE_BINDINGS;
        settings_show(1); tick();
        assert(settingsPanel.allRows.count == baseAllRows + 2);
        assert(settingsPanel.rows.count == 2 && settingsPanel.tiltStrip && !settingsPanel.tiltStrip.hidden);
        assert(settingsPanel.controllerTargets.count == baseListTargets + 2);
        NSUInteger speedIdx = settingsPanel.bindingTargets.count;
        assert(settingsPanel.controllerTargets[speedIdx] == menu(@"Tilt speed").superview);
        assert(settingsPanel.controllerTargets[speedIdx + 1] == menu(@"Reverse tilt").superview);
        shows(@"Tilt speed", @"60°/s (default)");
        pick(@"Tilt speed", @"90°/s"); assert(fakeTiltSpeed == 90); shows(@"Tilt speed", @"90°/s");
        pick(@"Tilt speed", @"180°/s"); assert(fakeTiltSpeed == 180);
        pick(@"Tilt speed", @"360°/s"); assert(fakeTiltSpeed == 360);
        pick(@"Tilt speed", @"60°/s (default)"); assert(fakeTiltSpeed == 60);
        shows(@"Reverse tilt", @"Off");
        pick(@"Reverse tilt", @"Left stick up / down"); assert(fakeTiltInvert == SETTINGS_TILT_INVERT_LY);
        pick(@"Reverse tilt", @"All"); assert(fakeTiltInvert == SETTINGS_TILT_INVERT_ALL);
        pick(@"Reverse tilt", @"Off"); assert(fakeTiltInvert == 0);

        /* Controller left/right/A cycling on the tilt menus. */
        settingsPanel.controllerIndex = (NSInteger)speedIdx;
        [settingsPanel controllerChange:1 select:NO]; assert(fakeTiltSpeed == 90);
        [settingsPanel controllerChange:-1 select:NO]; assert(fakeTiltSpeed == 60);
        settingsPanel.controllerIndex = (NSInteger)speedIdx + 1;
        [settingsPanel controllerChange:-1 select:NO]; assert(fakeTiltInvert == SETTINGS_TILT_INVERT_RX);
        [settingsPanel controllerChange:1 select:YES]; assert(fakeTiltInvert == 0);

        /* A controller with a real gyro hides the strip and gives its height back to the list. */
        unsetenv("TOTK_GYRO_EMU");
        CGFloat listH = settingsPanel.bindingsScroll.frame.size.height;
        fakeMotionLive = 1; [settingsPanel refresh];
        assert(settingsPanel.tiltStrip.hidden && settingsPanel.controllerTargets.count == baseListTargets);
        assert(fabs(settingsPanel.bindingsScroll.frame.size.height - (listH + SETTINGS_ROW_H + 6)) < 0.5);
        /* Canonical predicate parity: TOTK_GYRO_EMU=1 shows menus even while a real-gyro controller is live. */
        setenv("TOTK_GYRO_EMU", "1", 1); [settingsPanel refresh];
        assert(!settingsPanel.tiltStrip.hidden && settingsPanel.controllerTargets.count == baseListTargets + 2);
        assert(fabs(settingsPanel.bindingsScroll.frame.size.height - listH) < 0.5);
        /* Six-axis device off (gyro disabled): menus stay hidden even with TOTK_GYRO_EMU=1. */
        fakeFeedback[1] = 0; [settingsPanel refresh];
        assert(settingsPanel.tiltStrip.hidden && settingsPanel.controllerTargets.count == baseListTargets);
        fakeFeedback[1] = 1;
        /* TOTK_GYRO_EMU=0 hides menus even with no real-gyro controller connected. */
        fakeMotionLive = 0; setenv("TOTK_GYRO_EMU", "0", 1); [settingsPanel refresh];
        assert(settingsPanel.tiltStrip.hidden && settingsPanel.controllerTargets.count == baseListTargets);
        unsetenv("TOTK_GYRO_EMU"); [settingsPanel refresh];
        assert(!settingsPanel.tiltStrip.hidden && settingsPanel.controllerTargets.count == baseListTargets + 2);
        assert(fabs(settingsPanel.bindingsScroll.frame.size.height - listH) < 0.5);

        /* Drawings view: hidden on Keyboard & mouse tab, visible under Controller diagram, hidden when real gyro connects. */
        g_settings_bindings_list = NO; g_settings_bindings_device = 0;
        settings_rebuild(); tick();
        assert(settingsPanel.drawings && settingsPanel.tiltStrip && settingsPanel.tiltStrip.hidden);
        settingsPanel.deviceTabs.selectedSegment = 1; [settingsPanel deviceChanged:settingsPanel.deviceTabs];
        assert(!settingsPanel.tiltStrip.hidden);
        CGFloat padH = settingsPanel.padDiagram.frame.size.height;
        fakeMotionLive = 1; [settingsPanel refresh];
        assert(settingsPanel.tiltStrip.hidden && fabs(settingsPanel.padDiagram.frame.size.height - (padH + SETTINGS_ROW_H + 6)) < 0.5);
        fakeMotionLive = 0; [settingsPanel refresh];
        assert(!settingsPanel.tiltStrip.hidden && fabs(settingsPanel.padDiagram.frame.size.height - padH) < 0.5);

        /* Chinese localization. */
        setenv("TOTK_UI_LANG", "zh", 1);
        settings_rebuild(); tick();
        shows(@"倾斜速度", @"60°/秒（默认）");
        shows(@"反转倾斜", @"关");
        [settingsPanel.timer invalidate];
        puts("pass: tilt mode settings menus");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "dsu")) {
        window=probe_window();window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,1280,720)];
        g_settings_page=SETTINGS_PAGE_INPUT;settings_show(1);
        assert(row(@"DSU input") && row(@"DSU server").buttonAction);
        pick(@"DSU controller slot", @"2");assert(fakeDSU.slot==2);
        NSSwitch *toggle=(NSSwitch *)row(@"DSU input").control;toggle.state=NSControlStateValueOn;
        [row(@"DSU input") changed:toggle];assert(fakeDSU.enabled);
        settings_dsu_change(-1,0,@"localhost:1234");[settingsPanel refresh];
        assert([row(@"DSU server").textLabel.stringValue isEqualToString:@"localhost:1234"]);
        fakeDSUStatus=(RuntimeDSUStatus){.connected=1,.sensor=1,.buttons=1,.axes={128,255,0,128},.acc={0,0,-1},.gyro={10,-20,30}};
        [settingsPanel refresh];assert([row(@"DSU status").textLabel.stringValue containsString:@"Connected"]);
        assert([row(@"DSU status").textLabel.stringValue containsString:@"-20.0"]);
        assert([row(@"DSU status").textLabel.stringValue containsString:@"L128,255 R0,128"]);
        assert(row(@"DSU status").fullWidthText && row(@"DSU status").textLabel.bounds.size.width>600);
        NSUInteger dsuRows=0;for(TOTKSettingRow *r in settingsPanel.rows)if([r.title hasPrefix:@"DSU "])dsuRows++;
        assert(dsuRows==4);
        footer_spacing_probe();
        for(const char **language=(const char *[]){"en","zh",NULL};*language;language++){
            setenv("TOTK_UI_LANG",*language,1);settings_rebuild();[settingsPanel selectPage:SETTINGS_PAGE_INPUT];[settingsPanel refresh];
            const char *png=getenv("DSU_TEST_PNG");if(png){
                NSBitmapImageRep *rep=[settingsPanel bitmapImageRepForCachingDisplayInRect:settingsPanel.bounds];
                [settingsPanel cacheDisplayInRect:settingsPanel.bounds toBitmapImageRep:rep];
                NSString *file=[NSString stringWithFormat:@"%s-%s.png",png,*language];
                assert([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES]);
            }
        }
        fakeDSUStatus.connected=fakeDSUStatus.sensor=0;[settingsPanel refresh];
        assert([row(@"DSU 状态").textLabel.stringValue containsString:@"等待"]);
        fakeDSU.locked=1;settings_rebuild();assert(!row(@"DSU 输入（环境变量指定）").control.enabled && !row(@"DSU 服务器").buttonAction);
        [settingsPanel.timer invalidate];puts("pass: DSU settings, live status, localization and environment lock");return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "look")) {
        /* Pictures of every page for a look, no checks: <prefix>-<tab>.png and <prefix>-<tab>-pad.png (a row picked with the
           controller), the panel over a bright stand-in for the game's picture. The blur behind the glass is the window
           server's and is not in these: they show the tint over the picture as it is. */
        settings_test_output_init();
        playtime=[[TOTKPlaytime alloc] initWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
        window = probe_window();
        window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
        window.contentView.wantsLayer = YES;
        CAGradientLayer *scene = [CAGradientLayer layer]; scene.frame = window.contentView.bounds;
        scene.colors = @[(id)[NSColor colorWithCalibratedRed:0.35 green:0.62 blue:0.90 alpha:1].CGColor, (id)[NSColor colorWithCalibratedRed:0.86 green:0.90 blue:0.78 alpha:1].CGColor,
                         (id)[NSColor colorWithCalibratedRed:0.30 green:0.55 blue:0.25 alpha:1].CGColor, (id)[NSColor colorWithCalibratedRed:0.16 green:0.30 blue:0.14 alpha:1].CGColor];
        scene.locations = @[@0, @0.45, @0.55, @1]; scene.startPoint = CGPointMake(0.3, 1); scene.endPoint = CGPointMake(0.7, 0);
        [window.contentView.layer addSublayer:scene];
        press(18); assert(settingsOpen && settingsPanel);
        for (int tab = 0; tab < settings_pages(); tab++) for (int pad = 0; pad < 2; pad++) {
            [settingsPanel selectPage:settings_tab_page(tab)]; tick();
            if (pad) { pad_press(PAD_DOWN); pad_press(PAD_DOWN); } else settings_pointer_used();
            NSView *v = window.contentView; [v layoutSubtreeIfNeeded]; [v displayIfNeeded]; [CATransaction flush];
            NSSize z = v.bounds.size; const CGFloat k = 2;
            NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)(z.width * k) pixelsHigh:(NSInteger)(z.height * k)
                bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
            NSGraphicsContext *context = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
            CGContextScaleCTM(context.CGContext, k, k); [v.layer renderInContext:context.CGContext]; [context flushGraphics];
            NSString *path = [NSString stringWithFormat:@"%s-%d%s.png", argv[2], tab, pad ? "-pad" : ""];
            assert([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES]);
        }
        [settingsPanel.timer invalidate]; return 0;
    }
    if (argc == 2) { persistence_probe(argv[1]); puts("pass: settings persistence"); return 0; }
    unsetenv("TOTK_MFX"); /* priority/disabled row covered by the headless frame probe */
    setenv("TOTK_OUTPUT_RES", "2560x1440", 1);   /* the native size the resolution row names */
    settings_test_output_init();
    // In-memory fixture only: do not start the timer or touch a player's profile.
    playtime=[[TOTKPlaytime alloc] initWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    if (hud_compact()) { TOTKHudBox *box = [[TOTKHudBox alloc] initWithFrame:NSZeroRect]; [window.contentView addSubview:box]; hudBox = box; }

    /* Key 1 opens it; a held key acts once. */
    runtime_input_key_synthetic(18, 1); runtime_input_key_synthetic(18, 1); tick(); runtime_input_key_synthetic(18, 0); tick();
    assert(settingsOpen && fakeSettingsCapture && settingsPanel && !settingsPanel.hidden && settingsPanel.superview == window.contentView);
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    assert(settingsPanel.allRows.count == 37 + 4*TOTK_V143 + 3*BOTW_V190 + 4*SETTINGS_HAS_CLARITY + ((TOTK_V143 || BOTW_V190) && totk_hdr_available() ? SETTINGS_HDR_ROWS : 0));   /* + the HDR rows (PR #1129; BotW 1.9.0), + the 画面清晰度 page's four (1.4.3) */   /* 18 (anisotropy last on the display page, the phone controller and
                                                                 controller background input on the input page), the user page's
                                                                 two, then the effects page: FOV, two distances, shadows,
                                                                 depth of field, FXAA, sharpening and effect switches
                                                                 (1.4.3, and Breath of the Wild 1.9.0 with its shadow
                                                                 resolution and AO live; both with the anti-aliasing method
                                                                 and, for FXAA, its quality), or eight greyed rows */

    /* Native 4K modes as game_patches.c serves them for 1.2.1 (the fixture swaps in a 4K swapchain); off again before
       the rows below read the mode. */
#ifndef GAME_BOTW
    settings_test_output_4k(1);
    assert(runtime_output_modes() & 1 << OUTPUT_MODE_NATIVE_4K);
    unsigned nw4 = 0, nh4 = 0;
    assert(runtime_output_native(OUTPUT_MODE_NATIVE_4K, &nw4, &nh4) && nw4 == 3840 && nh4 == 2160);
    assert(runtime_output_native(OUTPUT_MODE_NATIVE, &nw4, &nh4) && nw4 == 2560 && nh4 == 1440);   /* native stays 2K */
    assert(runtime_output_mode_set(OUTPUT_MODE_NATIVE_4K));
    assert(runtime_output_mode() == OUTPUT_MODE_NATIVE_4K);
    assert(runtime_output_mode_set(OUTPUT_MODE_OFF) && runtime_output_mode() == OUTPUT_MODE_OFF);
    settings_test_output_4k(0);
#endif

    /* FPS graph: a switch (here off at start; frontend.m turns it on when nothing is saved), kept in fps-graph.txt
       that both games share (user 2026-10-29). */
    assert(!switched(@"FPS graph"));
    int shared0 = sharedSaves;
    flip(@"FPS graph", YES); assert(fpsGraphEnabled && !strcmp(savedName, "fps-graph.txt") && !strcmp(savedWord, "on") && sharedSaves == shared0 + 1);
    flip(@"FPS graph", NO); assert(!fpsGraphEnabled && !strcmp(savedWord, "off") && sharedSaves == shared0 + 2);

    /* Overlay: all -> FPS + playtime -> off; the corner box follows. */
    hud_publish(HUD_FPS, "FPS 60  2560x1440", 0); hud_publish(HUD_SHADER, "New shaders 3 / total 9", 0);
    shows(@"Overlay", @"All");
    /* user 2026-11-18: no notes in brackets, the choices in reverse, "FPS 全信息" renamed and last */
    assert([menu(@"Overlay").itemTitles isEqualToArray:(@[@"Off", @"Bare FPS", @"FPS + playtime", @"All", @"FPS and frame debug info"])]);
    pick(@"Overlay", @"FPS + playtime"); assert(fps_overlay_hud_mode() == HUD_MODE_MINIMAL);
    if (hudBox) { TOTKHudBox *b = (TOTKHudBox *)hudBox; assert(!b.hidden && [b.label.stringValue isEqualToString:@"FPS 60  2560x1440\nSession  0 h 00 m | Total  0 h 00 m\nSettings: key 1 · controller L3 + R3"]); }   /* the last line: how to open this panel (a DualSense connected) */
    /* Bare FPS (user 2026-11-18: "极简fps 只显示 fps和分辨率， 放大3倍（只有这个 放大3倍）"): the FPS line alone, at three
       times the font of the other modes. */
    CGFloat usual = 0; if (hudBox) usual = [[((TOTKHudBox *)hudBox).label.attributedStringValue attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize];
    pick(@"Overlay", @"Bare FPS"); assert(fps_overlay_hud_mode() == HUD_MODE_BARE);
    assert(hud_line_shown(HUD_FPS) && !hud_line_shown(HUD_SHADER) && !hud_line_shown(HUD_LOAD));
    if (hudBox) { TOTKHudBox *b = (TOTKHudBox *)hudBox; assert(!b.hidden && [b.label.stringValue isEqualToString:@"FPS 60  2560x1440"]);
        NSFont *font = [b.label.attributedStringValue attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL];
        assert(usual > 0 && fabs(font.pointSize - HUD_BARE_SCALE * usual) < 0.01); }
    { fps_overlay_info info = {.fps = 46, .screen_w = 2560, .screen_h = 1440, .mfx = 1, .gen = 0, .big = 1, .scene_w = 1707, .scene_h = 960}; char line[96];
      fps_overlay_text(&info, line, sizeof line); assert(!strcmp(line, "FPS 46  2560x1440"));   /* no internal size, MetalFX or 2K mark */
      pick(@"Overlay", @"FPS + playtime"); fps_overlay_text(&info, line, sizeof line); assert(strstr(line, "(1707x960)") && strstr(line, "MetalFX")); }
    if (hudBox) assert(fabs([[((TOTKHudBox *)hudBox).label.attributedStringValue attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] - usual) < 0.01);   /* only that mode is larger */
    pick(@"Overlay", @"Off"); assert(fps_overlay_hud_mode() == HUD_MODE_OFF && (!hudBox || hudBox.hidden));
    pick(@"Overlay", @"All");
    if (hudBox) assert(!hudBox.hidden && [((TOTKHudBox *)hudBox).label.stringValue containsString:@"New shaders"]);

    if (hudBox) assert([((TOTKHudBox *)hudBox).label.stringValue containsString:@"Session  0 h 00 m | Total  0 h 00 m"]);

    /* Frame lock: off -> 30 -> 60 -> off. */
    shows(@"Frame lock", @"Off");
    pick(@"Frame lock", @"30 fps"); assert(fakeLock == 30);
    pick(@"Frame lock", @"40 fps"); assert(fakeLock == 40);
    pick(@"Frame lock", @"45 fps"); assert(fakeLock == 45);   /* user 2026-12-02 "添加 45帧 支持" */
    pick(@"Frame lock", @"60 fps"); assert(fakeLock == 60);
    pick(@"Frame lock", @"72 fps"); assert(fakeLock == 72);
    pick(@"Frame lock", @"90 fps"); assert(fakeLock == 90);
    pick(@"Frame lock", @"120 fps"); assert(fakeLock == 120);
    pick(@"Frame lock", @"Off"); assert(fakeLock == 0);
    nvn_fps_lock_set(60); shows(@"Frame lock", @"60 fps"); nvn_fps_lock_set(0);
    /* Frame lock and interpolation exclude each other: picking one turns the other off, both rows show it at once. */
    mfx_set(MFX_30); mfx_latch(); [settingsPanel refresh];
    pick(@"Frame lock", @"60 fps");
    assert(fakeLock == 60 && mfx_requested() == MFX_OFF && [menu(@"Frame interpolation").titleOfSelectedItem isEqualToString:@"Off"]);
    pick(@"Frame interpolation", @"30+30");
    assert(fakeLock == 0 && mfx_requested() == MFX_30 && [menu(@"Frame lock").titleOfSelectedItem isEqualToString:@"Off"]);
    pick(@"Frame interpolation", @"Off"); assert(fakeLock == 0);   /* interpolation off leaves the lock off */
    pick(@"Frame lock", @"30 fps"); pick(@"Frame lock", @"Off"); assert(mfx_requested() == MFX_OFF);

    /* Frame interpolation: the pick shows at once (the game takes it at its next frame); a change elsewhere shows too. */
    mfx_set(MFX_OFF); mfx_latch(); shows(@"Frame interpolation", @"Off");
    pick(@"Frame interpolation", @"30+30"); assert(mfx_requested() == MFX_30); shows(@"Frame interpolation", @"30+30");
    mfx_latch(); assert(mfx_enabled() == MFX_30);
    mfx_set(MFX_MAX); shows(@"Frame interpolation", @"Unlimited");
    pick(@"Frame interpolation", @"40+40"); assert(mfx_requested() == MFX_40);
    pick(@"Frame interpolation", @"50+50"); assert(mfx_requested() == MFX_50);
    pick(@"Frame interpolation", @"60+60"); assert(mfx_requested() == MFX_60);
    assert(menu(@"Frame interpolation").numberOfItems == 6 && menu(@"Frame lock").numberOfItems == 8);
    pick(@"Frame interpolation", @"Off"); mfx_latch(); assert(!mfx_enabled());

    /* Resolution: the player picks; 1080p without MetalFX at the start. */
    mfxup_output_set(0); mfxup_set(0); shows(@"Resolution", @"1080p");
    BOOL nativeResolution = !!(runtime_output_modes() & (1 << OUTPUT_MODE_NATIVE));
    if (nativeResolution) {
    BOOL mfx720 = !!(runtime_output_modes() & (1 << OUTPUT_MODE_720P_METALFX));   /* Tears of the Kingdom; not Breath of the Wild */
    assert(menu(@"Resolution").numberOfItems == 5 + mfx720 && [menu(@"Resolution").itemTitles.firstObject isEqualToString:@"720p"]);
    if (mfx720) {
    pick(@"Resolution", @"720p + MetalFX upscaling");   /* the 720p canvas, MetalFX scaling it to a 1080p window */
    assert(runtime_output_mode() == OUTPUT_MODE_720P_METALFX && mfxup_output_enabled() && runtime_output_size_current() == SIZE(1280, 720));
    window_is(1080);
    } else assert(!runtime_output_mode_set(OUTPUT_MODE_720P_METALFX));
    pick(@"Resolution", @"720p"); assert(runtime_output_mode() == OUTPUT_MODE_720P && !mfxup_output_enabled() && runtime_output_size_current() == SIZE(1280, 720));
    window_is(720);
    } else {
        assert(menu(@"Resolution").numberOfItems == 2);
        assert([menu(@"Resolution") indexOfItemWithTitle:@"720p"] < 0);
        assert(!runtime_output_mode_set(OUTPUT_MODE_720P) && !runtime_output_mode_set(OUTPUT_MODE_720P_METALFX) && !runtime_output_mode_set(OUTPUT_MODE_NATIVE));
    }
    pick(@"Resolution", @"1080p + MetalFX upscaling");
    assert(runtime_output_mode() == OUTPUT_MODE_METALFX && mfxup_output_enabled() && runtime_output_size_current() == SIZE(1920, 1080));
    if (nativeResolution) {
    pick(@"Resolution", @"2K (2560×1440)");
    assert(runtime_output_mode() == OUTPUT_MODE_NATIVE && !mfxup_output_enabled() && runtime_output_size_current() == SIZE(2560, 1440));
    window_is(1440);   /* the window takes the picked size at once */
    }
    pick(@"Resolution", @"1080p");
    assert(runtime_output_mode() == OUTPUT_MODE_OFF && !mfxup_output_enabled() && runtime_output_size_current() == SIZE(1920, 1080));
    window_is(1080);
    if (nativeResolution) {
        settings_test_output_size(2560, 1440); shows(@"Resolution", @"2K (2560×1440)");   /* set elsewhere: shown */
        settings_test_output_size(1920, 1080);
    }

    /* Aspect ratio: fixed at 16:9 while the game cannot change it; offered once its code is in (the next opening). */
    assert(!menu(@"Aspect ratio").enabled && [menu(@"Aspect ratio").titleOfSelectedItem isEqualToString:@"16:9"]);
    settings_test_aspect_init(1.6);
    key_event(53, YES); key_event(53, NO); assert(!settingsOpen && settingsPanel.hidden);   /* Esc closes it */
    press(18); assert(settingsOpen);
    /* 16:9, 16:10, 21:9, 32:9 (no fitting the window any more); the window takes each shape at once. Auto first:
       the screen's shape in full screen, 16:9 in a window (aspect_patch.h / botw_aspect.h). */
    int hasAuto = runtime_aspect_auto_available();
    assert(hasAuto && [[menu(@"Aspect ratio") itemTitleAtIndex:0] isEqualToString:@"Auto"]);
    assert(menu(@"Aspect ratio").enabled && menu(@"Aspect ratio").numberOfItems == 4 + hasAuto && [menu(@"Aspect ratio") indexOfItemWithTitle:@"Fit to window"] < 0);
    if (hasAuto) {
        pick(@"Aspect ratio", @"Auto"); assert(runtime_aspect_auto() && runtime_aspect_now() == 0);   /* a window: 16:9 */
        shows(@"Aspect ratio", @"Auto");
        runtime_aspect_fullscreen(1); settings_test_aspect_frame();
        assert(fabsf(runtime_aspect_now() - 1.6f) < 0.001f && fabsf(runtime_aspect_ratio() - 1.6f) < 0.001f);   /* the screen's 16:10 */
        runtime_aspect_view(16.0 * 1080 / 9, 1080); settings_test_aspect_frame();
        assert(runtime_aspect_now() == 0);   /* a 16:9 screen: the game's own */
        runtime_aspect_view(1.6 * 1080, 1080); settings_test_aspect_frame();
        assert(fabsf(runtime_aspect_now() - 1.6f) < 0.001f);
        runtime_aspect_fullscreen(0); settings_test_aspect_frame();
        assert(runtime_aspect_now() == 0 && runtime_aspect_auto());
        shows(@"Aspect ratio", @"Auto");
    }
    pick(@"Aspect ratio", @"16:10"); assert(fabsf(runtime_aspect_ratio() - 1.6f) < 0.001f && fabsf(runtime_aspect_now() - 1.6f) < 0.001f);
    tick(); shaped(16.0 / 10);
    pick(@"Aspect ratio", @"32:9"); assert(fabsf(runtime_aspect_now() - 32.0f / 9) < 0.001f);
    tick(); shaped(32.0 / 9);
    pick(@"Aspect ratio", @"21:9"); assert(fabsf(runtime_aspect_now() - 21.0f / 9) < 0.001f);
    tick(); shaped(21.0 / 9);
    pick(@"Aspect ratio", @"16:9"); assert(runtime_aspect_now() == 0 && fabsf(runtime_aspect_ratio() - 16.0f / 9) < 0.001f);
    tick(); shaped(16.0 / 9);
    if (hasAuto) {   /* 16:9 picked: full screen does not follow the screen */
        assert(!runtime_aspect_auto()); runtime_aspect_fullscreen(1); assert(runtime_aspect_now() == 0); runtime_aspect_fullscreen(0);
    }
    /* 2K + MetalFX for a 4K screen: the 2K canvas, the MetalFX output stage on, a 3840x2160 window (as far as the screen holds). */
    if (nativeResolution) {
    pick(@"Resolution", @"2K + MetalFX upscaling (4K screens)");
    assert(runtime_output_mode() == OUTPUT_MODE_NATIVE_METALFX && runtime_output_size_current() == SIZE(2560, 1440) && mfxup_output_enabled());
    window_is(2160);
    pick(@"Resolution", @"2K (2560×1440)"); assert(runtime_output_mode() == OUTPUT_MODE_NATIVE && !mfxup_output_enabled());
    window_is(1440);
    } else assert([menu(@"Resolution") indexOfItemWithTitle:@"2K + MetalFX upscaling (4K screens)"] < 0);
    pick(@"Resolution", @"1080p"); assert(runtime_output_size_current() == SIZE(1920, 1080)); window_is(1080);

    /* Switches. */
    /* Edge smoothing: off / fast (one compute pass) / MetalFX (after ishaanzee's fork, 94f13c98). */
    shows(@"Edge smoothing", @"Off"); pick(@"Edge smoothing", @"Fast"); assert(taa_enabled() && taa_fast_enabled()); shows(@"Edge smoothing", @"Fast");
    pick(@"Edge smoothing", @"MetalFX"); assert(taa_enabled() && !taa_fast_enabled()); shows(@"Edge smoothing", @"MetalFX");
    pick(@"Edge smoothing", @"Off"); assert(!taa_enabled()); shows(@"Edge smoothing", @"Off");
    /* Stronger ambient occlusion (PR #1316): off by default; every level acts at once (the Mac's shaders always carry the
       parameters) and is saved; a run without them (TOTK_SSAO=0) shows off, greyed out (rows are made at each opening). */
#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190) || defined(TOTK_GAME_V121)
    shows(@"Stronger ambient occlusion", @"Off (as the game has it)"); assert(fakeSsaoStart == -1);
    pick(@"Stronger ambient occlusion", @"1.5×"); assert(settingsSsao == 150 && fakeSsaoSet == 150 && !strcmp(savedName, "ssao.txt") && !strcmp(savedWord, "150"));
    pick(@"Stronger ambient occlusion", @"2×"); assert(fakeSsaoSet == 200 && !strcmp(savedWord, "200"));
    pick(@"Stronger ambient occlusion", @"Off (as the game has it)"); assert(!settingsSsao && fakeSsaoSet == 0 && !strcmp(savedWord, "off"));
    press(18); fakeSsaoLive = 0; press(18); assert(settingsOpen && !menu(@"Stronger ambient occlusion").enabled);
    press(18); fakeSsaoLive = 1; press(18); assert(settingsOpen && menu(@"Stronger ambient occlusion").enabled);
#else
    shows(@"Stronger ambient occlusion", @"Not in this version"); assert(!menu(@"Stronger ambient occlusion").enabled);
#endif
    /* The effects page (2026-10-30): the two distances (1.4.3 only) and a switch per effect, each in force and saved at once. */
#ifdef TOTK_GAME_V143
    shows(@"Model detail distance (LOD)", @"1x (as the game has it)"); shows(@"Render distance", @"1x (as the game has it)");
    pick(@"Model detail distance (LOD)", @"4×"); assert(runtime_lod_scale() == 4 && !strcmp(savedName, "graphics-lod.txt") && !strcmp(savedWord, "400"));
    pick(@"Render distance", @"3×"); assert(runtime_far_scale() == 3 && !strcmp(savedName, "graphics-far.txt") && !strcmp(savedWord, "300"));
    pick(@"Model detail distance (LOD)", @"100×"); assert(runtime_lod_scale() == 100 && !strcmp(savedWord, "10000"));
    pick(@"Render distance", @"10×"); assert(runtime_far_scale() == 10 && !strcmp(savedWord, "1000"));
    pick(@"Model detail distance (LOD)", @"Always the finest"); assert(runtime_lod_scale() >= 1e6 && !strcmp(savedWord, "max"));
    shows(@"Shadow resolution", @"1x (as the game has it, 800)");
    pick(@"Shadow resolution", @"2×（1600）"); assert(runtime_shadow_scale() == 2 && !strcmp(savedName, "graphics-effects.txt"));
    pick(@"Shadow resolution", @"1x (as the game has it, 800)"); assert(runtime_shadow_scale() == 1);
    shows(@"Field of view (FOV)", @"1x (as the game has it)");
    pick(@"Field of view (FOV)", @"1.2×"); assert(runtime_fov_scale() == 1.2 && !strcmp(savedName, "graphics-fov.txt") && !strcmp(savedWord, "120"));
    pick(@"Field of view (FOV)", @"1x (as the game has it)");
    shows(@"Anti-aliasing method",@"FXAA");shows(@"Anti-aliasing quality",@"Original");
    assert(menu(@"Anti-aliasing method").numberOfItems==3);
    [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS];
    settingsPanel.controllerIndex=(NSInteger)[settingsPanel.rows indexOfObject:row(@"Anti-aliasing method")];
    BOOL wasControllerActive=g_settings_controller_active;g_settings_controller_active=YES;[settingsPanel controllerHighlight];
    pick(@"Anti-aliasing method",@"Off");tick();assert(!fakeFxaa&&!fakeSmaa&&!atomic_load(&g_fin_fxaa_quality));
    for(TOTKSettingRow *r in settingsPanel.allRows)assert(![r.title isEqualToString:@"Anti-aliasing quality"]);
    assert(settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex]==row(@"Anti-aliasing method").control.superview);
    pick(@"Anti-aliasing method",@"SMAA");tick();shows(@"Anti-aliasing quality",@"High");
    assert(fakeSmaa&&fakeFxaa&&!strcmp(savedName,"graphics-aa-method.txt")&&!strcmp(savedWord,"2"));
    assert(menu(@"Anti-aliasing quality").numberOfItems==4);
    pick(@"Anti-aliasing quality",@"Low");assert(fakeSmaaQuality==0);
    pick(@"Anti-aliasing quality",@"Medium");assert(fakeSmaaQuality==1);
    pick(@"Anti-aliasing quality",@"Ultra");assert(fakeSmaaQuality==3);
    pick(@"Anti-aliasing method",@"FXAA");tick();shows(@"Anti-aliasing quality",@"Original");
    assert(menu(@"Anti-aliasing quality").numberOfItems==2);
    pick(@"Anti-aliasing quality",@"Quality");assert(fakeFxaaQuality==1&&atomic_load(&g_fin_fxaa_quality));
    pick(@"Anti-aliasing method",@"SMAA");tick();shows(@"Anti-aliasing quality",@"Ultra");
    assert(!atomic_load(&g_fin_fxaa_quality));   /* remembered FXAA quality never runs alongside SMAA */
    pick(@"Anti-aliasing method",@"Off");tick();assert(fakeFxaaQuality==1&&fakeSmaaQuality==3);
    pick(@"Anti-aliasing method",@"FXAA");tick();shows(@"Anti-aliasing quality",@"Quality");
    assert(atomic_load(&g_fin_fxaa_quality));
    pick(@"Anti-aliasing quality",@"Original");assert(!atomic_load(&g_fin_fxaa_quality));
    for(TOTKSettingRow *r in settingsPanel.allRows)assert(![r.title hasPrefix:@"SMAA edge sensitivity"]&&![r.title hasPrefix:@"SMAA blend amount"]);
    g_settings_controller_active=wasControllerActive;[settingsPanel controllerHighlight];
    assert(switched(@"Depth of field")); flip(@"Depth of field", NO); assert(!runtime_dof_on() && !strcmp(savedName, "graphics-dof.txt") && !strcmp(savedWord, "off"));
    pick(@"Sharpening", @"50%"); assert(fakeSharpen == 50 && !strcmp(savedName, "graphics-sharpen.txt") && !strcmp(savedWord, "50"));
    pick(@"Sharpening", @"Off (as the game has it)"); assert(!fakeSharpen);
    /* "Reset to defaults" (the effects page's bottom right): every row back to the game's own, the files removed. */
    pick(@"Field of view (FOV)", @"1.3×"); pick(@"Model detail distance (LOD)", @"10×"); pick(@"Render distance", @"5×");
    pick(@"Anti-aliasing method",@"SMAA");tick();pick(@"Anti-aliasing quality",@"High"); pick(@"Sharpening", @"75%"); flip(@"Bloom", NO);
    [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS]; tick();
    NSButton *resetEffects = settingsPanel.effectsButtons[0];
    assert(!resetEffects.hidden && [resetEffects.title isEqualToString:@"Reset to defaults"] && [settingsPanel.controllerTargets containsObject:resetEffects]);
    [resetEffects performClick:nil]; tick();
    assert(runtime_fov_scale() == 1 && runtime_lod_scale() == 1 && runtime_far_scale() == 1 && fakeFxaa && !fakeSmaa && !fakeSharpen && fakeFxOn[0] && fakeFxOn[1] && !fakeAniso);
    assert(strstr(removedAll,"graphics-aa-method.txt "));
    assert(fakeSmaaQuality==2&&!fakeFxaaQuality);
    assert(!strcmp(removedName, "graphics-dof.txt") && settingsPanel.page == SETTINGS_PAGE_EFFECTS && runtime_dof_on());   /* the last file the reset removes */
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY]; tick();
    pick(@"Model detail distance (LOD)", @"1x (as the game has it)"); pick(@"Render distance", @"1x (as the game has it)"); assert(runtime_lod_scale() == 1 && runtime_far_scale() == 1);
    assert(switched(@"Bloom")); flip(@"Bloom", NO); assert(!fakeFxOn[1] && !strcmp(savedName, "graphics-effects.txt") && !strcmp(savedWord, "bloom"));
    flip(@"Ambient occlusion", NO); assert(!strcmp(savedWord, "ao bloom"));
    flip(@"Bloom", YES); flip(@"Ambient occlusion", YES); assert(fakeFxOn[0] && fakeFxOn[1] && !strcmp(savedWord, "none"));
#else
    /* Shadow resolution (Breath of the Wild 1.9.0, the production calls of game_patches_botw.c): the next launch's choice,
       saved in shadows.txt (this run keeps the size it started with: tests/test_botw_shadow_res.c); greyed out while
       TOTK_SHADOW_RES decides (rows are made at each opening). */
#  ifdef GAME_BOTW190
    assert([row(@"Shadow resolution").title isEqualToString:@"Shadow resolution (from the next launch)"]);
    shows(@"Shadow resolution", @"As the game has it");
    pick(@"Shadow resolution", @"2048 per cascade"); assert(runtime_shadow_res_saved() == 2048 && !strcmp(savedName, "shadows.txt") && !strcmp(savedWord, "2048"));
    shows(@"Shadow resolution", @"2048 per cascade");
    pick(@"Shadow resolution", @"As the game has it"); assert(!runtime_shadow_res_saved() && !strcmp(savedWord, "off"));
    press(18); setenv("TOTK_SHADOW_RES", "2048", 1); press(18); assert(settingsOpen && !menu(@"Shadow resolution").enabled);
    shows(@"Shadow resolution", @"Set by TOTK_SHADOW_RES");
    press(18); unsetenv("TOTK_SHADOW_RES"); press(18); assert(settingsOpen && menu(@"Shadow resolution").enabled);
    /* Where the patch does not act (ios_code(): the iOS export's run here, the device's code there) nothing is offered. */
    press(18); setenv("TOTK_EXPORT_IOS", "/nonexistent", 1); press(18); assert(settingsOpen && !menu(@"Shadow resolution").enabled);
    shows(@"Shadow resolution", @"Not in this version");
    press(18); unsetenv("TOTK_EXPORT_IOS"); press(18); assert(settingsOpen && menu(@"Shadow resolution").enabled);
    /* "Reset to defaults" sets it back to the game's own and removes shadows.txt. */
    /* The effect switches (PR #1602): ambient occlusion acts at once and is saved as on 1.4.3; the others greyed. */
    shows(@"Bloom", @"Not in this version"); assert(!menu(@"Bloom").enabled);
    assert(switched(@"Ambient occlusion")); flip(@"Ambient occlusion", NO);
    assert(!fakeFxOn[0] && !strcmp(savedName, "graphics-effects.txt") && !strcmp(savedWord, "ao"));
    shows(@"Depth of field", @"Not in this version"); shows(@"Model detail distance (LOD)", @"Not in this version");
    /* Anti-aliasing and sharpening (gfx/nvn/botw_finish.h): 1.4.3's rows and files, the quality row following the method
       (settings_aa_rebuild); while MetalFX replaces the FXAA / upscale draw both rows say so (rows are made at each opening). */
    for (TOTKSettingRow *r in settingsPanel.allRows) assert(![r.title isEqualToString:@"FXAA anti-aliasing"]);
    shows(@"Anti-aliasing method", @"FXAA"); shows(@"Anti-aliasing quality", @"Original");
    pick(@"Anti-aliasing method", @"Off"); tick(); assert(!fakeFxaa && !fakeSmaa && !atomic_load(&g_fin_fxaa_quality));
    assert(!strcmp(savedName, "graphics-aa-method.txt") && !strcmp(savedWord, "0"));
    for (TOTKSettingRow *r in settingsPanel.allRows) assert(![r.title isEqualToString:@"Anti-aliasing quality"]);
    pick(@"Anti-aliasing method", @"SMAA"); tick(); shows(@"Anti-aliasing quality", @"High"); assert(fakeSmaa && menu(@"Anti-aliasing quality").numberOfItems == 4);
    pick(@"Anti-aliasing quality", @"Low"); assert(fakeSmaaQuality == 0 && !strcmp(savedWord, "2"));   /* the method, saved last */
    pick(@"Anti-aliasing quality", @"Ultra"); assert(fakeSmaaQuality == 3);
    pick(@"Anti-aliasing method", @"FXAA"); tick(); pick(@"Anti-aliasing quality", @"Quality"); assert(fakeFxaaQuality == 1 && atomic_load(&g_fin_fxaa_quality));
    pick(@"Anti-aliasing method", @"SMAA"); tick(); assert(!atomic_load(&g_fin_fxaa_quality));   /* never alongside SMAA */
    pick(@"Sharpening", @"75%"); assert(fakeSharpen == 75 && !strcmp(savedName, "graphics-sharpen.txt") && !strcmp(savedWord, "75"));
    /* The colour filter (user 2026-12-11: "放在第一行"): the page's first row; greyed without a filter file. */
    assert([[(TOTKSettingRow *)settings_effect_rows()[0] title] isEqualToString:@"Colour filter (color-filter.cube)"]);
    shows(@"Colour filter (color-filter.cube)", @"Off (as the game has it)");
    pick(@"Colour filter (color-filter.cube)", @"50%"); assert(fakeLut == 50 && !strcmp(savedName, "graphics-lut.txt") && !strcmp(savedWord, "50"));
    press(18); fakeLutFile = -1; press(18); assert(settingsOpen && !menu(@"Colour filter (color-filter.cube)").enabled);
    shows(@"Colour filter (color-filter.cube)", @"No filter file");
    press(18); fakeLutFile = 1; press(18); assert(settingsOpen && menu(@"Colour filter (color-filter.cube)").enabled);
    press(18); fakeFxaaReplaced = 1; press(18);
    assert(settingsOpen && !menu(@"Anti-aliasing method").enabled && !menu(@"Anti-aliasing quality").enabled);
    shows(@"Anti-aliasing method", @"MetalFX replaces it"); shows(@"Anti-aliasing quality", @"MetalFX replaces it"); assert(menu(@"Sharpening").enabled);
    press(18); fakeFxaaReplaced = 0; press(18); assert(settingsOpen && menu(@"Anti-aliasing method").enabled); shows(@"Anti-aliasing quality", @"Ultra");
    /* "Reset to defaults" sets them back to the game's own (FXAA Original; SMAA High remembered) and removes shadows.txt,
       graphics-effects.txt, the anti-aliasing files (the older graphics-fxaa.txt too) and graphics-sharpen.txt. */
    pick(@"Shadow resolution", @"2048 per cascade"); [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS]; tick();
    removedAll[0] = 0; [settingsPanel.effectsButtons[0] performClick:nil]; tick();
    assert(!runtime_shadow_res_saved() && fakeFxOn[0] && strstr(removedAll, "shadows.txt ") && strstr(removedAll, "graphics-effects.txt "));
    assert(fakeFxaa && !fakeSmaa && !fakeFxaaQuality && fakeSmaaQuality == 2 && !atomic_load(&g_fin_fxaa_quality) && !fakeSharpen && !fakeLut);
    for (const char *const *f = (const char *const[]){"graphics-fxaa.txt ", "graphics-aa-method.txt ", "graphics-fxaa-quality.txt ",
                                                     "graphics-smaa-quality.txt ", "graphics-sharpen.txt ", "graphics-lut.txt ", NULL}; *f; f++) assert(strstr(removedAll, *f));
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY]; tick();
    /* The field of view (Breath of the Wild 1.9.0, the production calls of game_patches_botw.c; the stub itself:
       tests/test_botw_fov.c): 1x, as the game has it; each choice acts at once and is saved in graphics-fov.txt (x100). */
    settings_test_fov_init(); assert(!settings_test_fov_word());
    shows(@"Field of view (FOV)", @"1x (as the game has it)");
    assert(menu(@"Field of view (FOV)").numberOfItems == 6 && [[menu(@"Field of view (FOV)") itemTitleAtIndex:5] isEqual:@"1.5×"]);   /* 1x up */
    pick(@"Field of view (FOV)", @"1.2×"); assert(runtime_fov_scale() == 1.2 && !strcmp(savedName, "graphics-fov.txt") && !strcmp(savedWord, "120"));
    assert(settings_test_fov_word() == float_bits(1.2f));   /* the word the stub reads, at once */
    runtime_fov_scale_set(0); runtime_fov_scale_set(-1); runtime_fov_scale_set(NAN); runtime_fov_scale_set(3);
    assert(runtime_fov_scale() == 1.2 && settings_test_fov_word() == float_bits(1.2f));   /* outside 0.5..2: never taken */
    press(18); setenv("TOTK_FOV_SCALE", "1.3", 1); press(18); assert(settingsOpen && !menu(@"Field of view (FOV)").enabled);
    shows(@"Field of view (FOV)", @"1.2×");
    press(18); unsetenv("TOTK_FOV_SCALE"); press(18); assert(settingsOpen && menu(@"Field of view (FOV)").enabled);
    press(18); setenv("TOTK_EXPORT_IOS", "/nonexistent", 1); press(18); assert(settingsOpen && !menu(@"Field of view (FOV)").enabled);
    shows(@"Field of view (FOV)", @"Not in this version");
    press(18); unsetenv("TOTK_EXPORT_IOS"); press(18); assert(settingsOpen && menu(@"Field of view (FOV)").enabled);
    press(18); settings_test_fov_refused(1); press(18); assert(settingsOpen && !menu(@"Field of view (FOV)").enabled);
    shows(@"Field of view (FOV)", @"Not in this version");   /* the camera code was not as shipped: nothing patched */
    press(18); settings_test_fov_refused(0); press(18); assert(settingsOpen && menu(@"Field of view (FOV)").enabled);
    /* "Reset to defaults" sets it back to 1x and removes graphics-fov.txt. */
    pick(@"Field of view (FOV)", @"1.3×"); [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS]; tick();
    removedAll[0] = 0; [settingsPanel.effectsButtons[0] performClick:nil]; tick();
    assert(runtime_fov_scale() == 1 && settings_test_fov_word() == float_bits(1.0f) && strstr(removedAll, "graphics-fov.txt "));
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY]; tick();
#  else
    shows(@"Shadow resolution", @"Not in this version"); assert(!menu(@"Shadow resolution").enabled);
    shows(@"Field of view (FOV)", @"Not in this version"); assert(!menu(@"Field of view (FOV)").enabled);
#  endif
    shows(@"Render distance", @"Not in this version"); assert(!menu(@"Render distance").enabled);
#  ifndef GAME_BOTW190
    shows(@"Effect switches", @"Not in this version");
    shows(@"Sharpening", @"Not in this version");
#  endif
#endif
    /* Anisotropic filtering (effects page, every version): in force at once. */
    shows(@"Anisotropic filtering", @"Off (as the game has it)");
    pick(@"Anisotropic filtering", @"16×"); assert(fakeAniso == 16 && !strcmp(savedName, "graphics-aniso.txt") && !strcmp(savedWord, "16"));
    shows(@"Anisotropic filtering", @"16×");
    assert(!switched(@"Mouse")); flip(@"Mouse", YES); assert(fakeMouse && switched(@"Mouse")); flip(@"Mouse", NO); assert(!fakeMouse);

    /* The DualSense bow trigger: a switch; greyed out while TOTK_DUALSENSE_TRIGGERS or a test session decides, and on a
       game version without the bow's state (rows are made at each opening). */
#ifdef GAME_BOTW160
    shows(@"DualSense bow trigger", @"Not in this version");
    assert(!menu(@"DualSense bow trigger").enabled);
#else
    assert(switched(@"DualSense bow trigger")); flip(@"DualSense bow trigger", NO); assert(!fakeTriggers && !switched(@"DualSense bow trigger"));
    flip(@"DualSense bow trigger", YES); assert(fakeTriggers);
    press(18); fakeTriggersLocked = 1; fakeTriggers = 0; press(18); assert(settingsOpen);
    assert(!menu(@"DualSense bow trigger").enabled && [menu(@"DualSense bow trigger").titleOfSelectedItem isEqualToString:@"Off"]);
    press(18); fakeTriggersLocked = 0; fakeTriggersAvailable = 0; press(18);
    assert(!menu(@"DualSense bow trigger").enabled && [menu(@"DualSense bow trigger").titleOfSelectedItem isEqualToString:@"Not in this version"]);
    press(18); fakeTriggersAvailable = 1; fakeTriggers = 1; press(18); assert(settingsOpen && switched(@"DualSense bow trigger"));
#endif

    /* L2's dead zone: a menu, at once; a hand-written one joins it; greyed out while TOTK_L2_DEADZONE decides. */
    shows(@"L2 (ZL) deadzone", @"10%"); pick(@"L2 (ZL) deadzone", @"20%"); assert(fakeL2 == 20);
    pick(@"L2 (ZL) deadzone", @"Off"); assert(fakeL2 == 0);
    press(18); fakeL2 = 12; press(18); shows(@"L2 (ZL) deadzone", @"12%");
    press(18); fakeL2Locked = 1; press(18); assert(!menu(@"L2 (ZL) deadzone").enabled);
    press(18); fakeL2Locked = 0; fakeL2 = 10; press(18); shows(@"L2 (ZL) deadzone", @"10%");

    /* The DualSense haptics switch, likewise (and stays off across settings_show(0) -> settings_show(1), issue #2672); without the feature (iPhone, iPad) the row says so. */
    assert(switched(@"DualSense haptics")); flip(@"DualSense haptics", NO); assert(!fakeHaptics && !switched(@"DualSense haptics"));
    press(18); assert(!settingsOpen); press(18); assert(settingsOpen && !fakeHaptics && !switched(@"DualSense haptics"));
    flip(@"DualSense haptics", YES); assert(fakeHaptics);
    press(18); fakeHapticsLocked = 1; fakeHaptics = 0; press(18);
    assert(!menu(@"DualSense haptics").enabled && [menu(@"DualSense haptics").titleOfSelectedItem isEqualToString:@"Off"]);
    press(18); fakeHapticsLocked = 0; fakeHapticsAvailable = 0; press(18); shows(@"DualSense haptics", @"Not in this version");
    press(18); fakeHapticsAvailable = 1; fakeHaptics = 1; press(18); assert(settingsOpen && switched(@"DualSense haptics"));

#if TOTK_V143
    /* The rumble of Link's moves. */
    assert(switched(@"Rumble for Link")); flip(@"Rumble for Link", NO); assert(!fakeMoves); flip(@"Rumble for Link", YES); assert(fakeMoves);
    press(18); fakeMovesLocked = 1; fakeMoves = 0; press(18); assert(!menu(@"Rumble for Link").enabled);
    press(18); fakeMovesLocked = 0; fakeMoves = 1; press(18); assert(settingsOpen && switched(@"Rumble for Link"));
#endif

    /* Controller type: auto names the controller it sees. */
    shows(@"Controller type", @"Auto (PlayStation)");
    pick(@"Controller type", @"Switch"); assert(fakePadType == GAMEPAD_TYPE_SWITCH);
    pick(@"Controller type", @"Auto (PlayStation)"); assert(fakePadType == GAMEPAD_TYPE_AUTO);
    fakePadDetected = -1; shows(@"Controller type", @"Auto (no controller)");
#if TOTK_V143
    /* Style changes publish immediately and leave controller routing alone. */
    shows(@"Button prompts", @"Auto");
    pick(@"Button prompts", @"PlayStation");
    PromptBindings prompt;
    runtime_prompt_snapshot(&prompt); assert(prompt.device == PROMPT_PLAYSTATION);
    assert(fakePadType == GAMEPAD_TYPE_AUTO);
    pick(@"Button prompts", @"Keyboard / mouse");
    runtime_prompt_snapshot(&prompt); assert(prompt.device == PROMPT_KEYBOARD);
    pick(@"Button prompts", @"Auto");
#endif


    assert(!switched(@"Controller input in background"));
    flip(@"Controller input in background", YES); assert(fakePadBackground && switched(@"Controller input in background"));
    flip(@"Controller input in background", NO); assert(!fakePadBackground && !switched(@"Controller input in background"));

    /* Rumble, its strength and gyro aiming. */
    assert(switched(@"Rumble")); flip(@"Rumble", NO); assert(!fakeFeedback[0] && !switched(@"Rumble")); flip(@"Rumble", YES); assert(fakeFeedback[0]);
    shows(@"Rumble strength", @"1× (default)");
    pick(@"Rumble strength", @"2×"); assert(fakeGain == 2); shows(@"Rumble strength", @"2×");
    pick(@"Rumble strength", @"0.5×"); assert(fakeGain == 0.5f); pick(@"Rumble strength", @"1× (default)"); assert(fakeGain == 1);
    assert(switched(@"Gyro aiming")); flip(@"Gyro aiming", NO); assert(!fakeFeedback[1]); flip(@"Gyro aiming", YES); assert(fakeFeedback[1]);
    /* Rows are made at each opening: a variable that decides (greyed out), a device the run started without (the next
       launch), a strength the file holds that is not a choice. */
    press(18); fakeFeedbackLocked[1] = 1; fakeFeedbackPresent[0] = 0; fakeGain = 2.5f; press(18); assert(settingsOpen);
    assert(!menu(@"Gyro aiming").enabled && [menu(@"Gyro aiming").titleOfSelectedItem isEqualToString:@"On"]);
    (void)row(@"Rumble (from the next launch)"); flip(@"Rumble (from the next launch)", NO); assert(!fakeFeedback[0]);
    shows(@"Rumble strength", @"2.5×"); pick(@"Rumble strength", @"3×"); assert(fakeGain == 3);
    press(18); fakeGainLocked = 1; press(18); assert(!menu(@"Rumble strength").enabled && [menu(@"Rumble strength").titleOfSelectedItem isEqualToString:@"3×"]);
    press(18); fakeFeedbackLocked[1] = 0; fakeFeedbackPresent[0] = 1; fakeFeedback[0] = 1; fakeGainLocked = 0; fakeGain = 1; press(18); assert(settingsOpen);
    assert(switched(@"Rumble") && menu(@"Rumble strength").enabled);

    /* Users: the page shows the user this run opened with, and a pop-up for the next launch's user; the pick marks
       the user and makes the row again; the footer button names a new user in the game's text bar — the panel closes
       while the bar is up and comes back with the users read again. */
    [settingsPanel selectPage:SETTINGS_PAGE_USERS];
    assert(settingsPanel.rows.count == 2 && !row(@"User this run").control.enabled &&
           [menu(@"User this run").titleOfSelectedItem isEqualToString:@"Local"]);
    shows(@"User (from the next launch)", @"Local");
    assert(settingsPanel.controllerTargets.count == 4 && settingsPanel.controllerTargets.lastObject == settingsPanel.homeButton);   /* the rows, 添加用户…, 访问主页 */
    {   /* All pages fit, including the user page's two rows. */
        NSUInteger perPage[SETTINGS_PAGES] = {0};
        for (TOTKSettingRow *r in settingsPanel.allRows) perPage[r.page]++;
        rows_fit();
        assert(perPage[SETTINGS_PAGE_USERS] == 2);
    }
    NSButton *addUser = settingsPanel.userButtons[0];
    assert([addUser.title isEqualToString:@"Add User…"] && !addUser.hidden);
    pick(@"User (from the next launch)", @"Zelda");
    /* The row is made again with Zelda marked; wait for the dispatched remake. */
    wait_for(^BOOL{ return ![menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Local"]; });
    addUser = settingsPanel.userButtons[0];
    assert(fakeUsersActive == 1 && settingsPanel.rows.count == 2 &&
           [menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Zelda"]);
    assert([menu(@"User this run").titleOfSelectedItem isEqualToString:@"Local"]);   /* this run keeps its user */
    [addUser performClick:nil];
    wait_for(^BOOL{ return !settingsOpen; });   /* the text bar opens; the panel closed */
    assert(!settingsOpen && settingsPanel.hidden);
    runtime_front_text_test("type", "Link"); tick();
    runtime_front_text_test("enter", "");
    wait_for(^BOOL{ return settingsOpen != 0; });   /* the panel comes back, the user kept */
    assert(settingsOpen && fakeUsersCount == 3 && !strcmp(fakeUsers[2].name, "Link"));
    assert(menu(@"User (from the next launch)").numberOfItems == 3 &&
           [menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Zelda"]);
    addUser = settingsPanel.userButtons[0];
    [addUser performClick:nil];
    wait_for(^BOOL{ return !settingsOpen; });
    runtime_front_text_test("esc", "");   /* Escape answers the bar: nothing is added */
    wait_for(^BOOL{ return settingsOpen != 0; });
    assert(settingsOpen && fakeUsersCount == 3);
    addUser = settingsPanel.userButtons[0];
    while (fakeUsersCount < RUNTIME_USERS_MAX) assert(runtime_users_add("Filler") >= 0);
    [addUser performClick:nil];
    wait_for(^BOOL{ return !settingsOpen; });   /* the console is full: the bar still asks, the user is not kept */
    runtime_front_text_test("type", "Extra"); tick();
    runtime_front_text_test("enter", "");
    wait_for(^BOOL{ return settingsOpen != 0; });
    assert(settingsOpen && fakeUsersCount == RUNTIME_USERS_MAX);
    assert([settingsPanel.versionLabel.stringValue containsString:@"At most 8 users"]);
    while (fakeUsersCount > 2) fakeUsersCount--;   /* the two the next checks name */
    pick(@"User (from the next launch)", @"Local");
    wait_for(^BOOL{ return [menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Local"]; });
    assert(fakeUsersActive == 0 && [menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Local"]);

    /* Key bindings and the later pages follow the user page in the tabs, so the checks below start on the input page again. */
    [settingsPanel selectPage:SETTINGS_PAGE_INPUT]; tick();

    /* A short window (32:9 on a laptop screen): the rows close up, so the title, the close button and the first row stay in it. */
    NSSize was = window.contentView.bounds.size; press(18); [window setContentSize:NSMakeSize(1728, 486)]; press(18); assert(settingsOpen);
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    rows_fit();
    press(18); [window setContentSize:was]; press(18); assert(settingsOpen);
#ifdef TOTK_GAME_V143
    /* More effects than fit: both pointer scrolling and controller navigation can reach the top and bottom. */
    press(18);[window setContentSize:NSMakeSize(1728,360)];press(18);[settingsPanel selectPage:SETTINGS_PAGE_EFFECTS];
    assert(NSContainsRect(window.contentView.bounds,settingsPanel.frame));
    rows_fit();
    NSScrollView *effects=(NSScrollView *)settingsPanel.pages[SETTINGS_PAGE_EFFECTS];
    assert([effects isKindOfClass:NSScrollView.class]&&effects.documentView.bounds.size.height>effects.contentSize.height);
    settingsPanel.controllerIndex=0;
    for(NSUInteger i=1;i<settingsPanel.rows.count;i++)[settingsPanel controllerMove:1];
    NSView *last=settingsPanel.rows.lastObject.control.superview;
    assert(NSContainsRect(effects.documentVisibleRect,last.frame));
    for(NSUInteger i=1;i<settingsPanel.rows.count;i++)[settingsPanel controllerMove:-1];
    NSView *first=settingsPanel.rows.firstObject.control.superview;
    assert(NSContainsRect(effects.documentVisibleRect,first.frame));
    settingsPanel.controllerIndex=(NSInteger)[settingsPanel.rows indexOfObject:row(@"Anti-aliasing method")];
    [row(@"Anti-aliasing method").control.superview scrollRectToVisible:row(@"Anti-aliasing method").control.superview.bounds];
    [settingsPanel controllerHighlight];
    uint64_t heldButtons=settingsPanel.previousButtons;BOOL armed=settingsPanel.controllerArmed;
    pick(@"Anti-aliasing method",@"Off");tick();
    assert(settingsPanel.controllerTargets[(NSUInteger)settingsPanel.controllerIndex]==row(@"Anti-aliasing method").control.superview);
    assert(settingsPanel.previousButtons==heldButtons&&settingsPanel.controllerArmed==armed);
    effects=(NSScrollView *)settingsPanel.pages[SETTINGS_PAGE_EFFECTS];
    assert(NSContainsRect(effects.documentVisibleRect,row(@"Anti-aliasing method").control.superview.frame));
    pick(@"Anti-aliasing method",@"SMAA");tick();
    assert(NSContainsRect(window.contentView.bounds,settingsPanel.frame));
    press(18);[window setContentSize:was];press(18);
#endif

    /* While it is open the game gets no keys (only key 1 and Esc act); after it closes, keys reach the game again, through
       the player's layout (E confirms: A). */
    key_event(14, YES); assert(!held[14] && !heldOut.buttons); key_event(14, NO);
    key_event(18, YES); key_event(18, NO); assert(!settingsOpen);
    key_event(14, YES); assert(held[14] && heldOut.buttons == 1); key_event(14, NO); assert(!held[14] && !heldOut.buttons);
    /* Keys 2-7 are no shortcuts any more. */
    int interp = mfx_requested(); float shape = runtime_aspect_ratio();
    for (unsigned k = 19; k <= 26; k++) if (k != 24 && k != 25) press(k);
    assert(mfx_requested() == interp && runtime_aspect_ratio() == shape && !settingsOpen && !taa_enabled() && !fakeMouse);

    /* Pages: Display, Input, User and Key bindings; the page shown last opens again. */
    press(18); assert(settingsOpen);
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY];
    assert(settingsPanel.rows.count == 9 && [settingsPanel.rows[0].title isEqualToString:@"Overlay"]);   /* + 自适应窗口分辨率 (2026-12-08) + Full screen around the notch (PR #2281); edge smoothing, AO and anisotropy are on the effects page; the GPU keep-alive switch is on this one */
    /* Full screen around the notch, last on the page: off by default, and the window is not over the panel. */
    assert([settingsPanel.rows.lastObject.title isEqualToString:@"Full screen around the notch"] && !front_notch_enabled() && !fullPanel);
    flip(@"Full screen around the notch", YES); assert(front_notch_enabled() && !fullPanel);   /* the next full screen; the window stays */
    flip(@"Full screen around the notch", NO); assert(!front_notch_enabled() && !fullPanel);
    /* Every page's bottom right: 访问主页 (user 2026-11-11, was the display page's star), after the rows for a controller;
       the version stays clear of it; a result shows for a moment where the version is. */
    NSButton *starButton = settingsPanel.homeButton;
    assert(settingsPanel.displayButtons.count == 0 && [starButton.title isEqualToString:@"Visit homepage"]);
    assert(!starButton.hidden && NSMaxX(starButton.frame) <= settingsPanel.frame.size.width - 14);
    assert(NSMaxX(settingsPanel.versionLabel.frame) <= NSMinX(starButton.frame) && starButton.frame.origin.y < 34);
    assert(settingsPanel.controllerTargets.count == settingsPanel.rows.count + 1 && settingsPanel.controllerTargets.lastObject == starButton);
    assert(settingsPanel.effectsButtons[0].hidden);   /* "Reset to defaults" only on the effects page */
    NSString *versionText = settingsPanel.versionLabel.stringValue;
    [settingsPanel note:@"Thank you!"]; assert([settingsPanel.versionLabel.stringValue isEqualToString:@"Thank you!"]);
    settingsPanel.versionLabel.stringValue = versionText; settingsPanel.versionLabel.frame = NSMakeRect(18, 9, 230, 16);
    [settingsPanel selectPage:SETTINGS_PAGE_INPUT];
    assert(!starButton.hidden && settingsPanel.controllerTargets.lastObject == starButton);   /* every page */
    assert(settingsPanel.rows.count == 15 + 2*TOTK_V143 && !settingsPanel.pages[SETTINGS_PAGE_INPUT].hidden && settingsPanel.pages[SETTINGS_PAGE_DISPLAY].hidden);   /* the screenshot folder is on the 截图分享 page */
    assert(settingsPanel.tabs.selectedSegment == settings_group_tab_index(SETTINGS_GROUP_CONTROLS));
    press(18); press(18); assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_INPUT);

    /* Mouse sensitivity: a slider from 1 to 100, at once; greyed out while TOTK_MOUSE_SENSITIVITY decides. */
    NSSlider *slider = (NSSlider *)row(@"Mouse sensitivity").control;
    assert([slider isKindOfClass:NSSlider.class] && slider.minValue == 1 && slider.maxValue == 100 && slider.intValue == 50);
    slider.intValue = 80; [row(@"Mouse sensitivity") changed:slider];
    assert(fakeSensitivity == 80 && [row(@"Mouse sensitivity").valueLabel.stringValue isEqualToString:@"80"]);
    fakeSensitivity = 30; [settingsPanel.timer fire]; assert(slider.intValue == 30);
    press(18); fakeSensitivityLocked = 1; press(18);
    assert(!menu(@"Mouse sensitivity").enabled && [menu(@"Mouse sensitivity").titleOfSelectedItem isEqualToString:@"30"]);
    press(18); fakeSensitivityLocked = 0; fakeSensitivity = 50; press(18); assert(settingsOpen);

    /* The bottom line: the version in the bottom-left corner (not in the overlay box), no key hints, no buttons on the
       settings pages, a small margin under the last row. */
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY];
    assert([settingsPanel.versionLabel.stringValue isEqualToString:@"Ver. " TOTK_GAME_VERSION]);
    press(18); setenv("TOTK_SOURCE_COMMIT", "abc1234", 1); press(18); assert(settingsOpen);
    assert([settingsPanel.versionLabel.stringValue isEqualToString:@"Ver. " TOTK_GAME_VERSION " · build abc1234"]);
    /* the code's number once the app records it (user 2026-12-29: "显示 代码的 version"), whole in its room */
    press(18); setenv("TOTK_CODE_NUMBER", "3460", 1); press(18); assert(settingsOpen);
    assert([settingsPanel.versionLabel.stringValue isEqualToString:@"Ver. " TOTK_GAME_VERSION " · code 3460"]);
    assert(settingsPanel.versionLabel.intrinsicContentSize.width <= settingsPanel.versionLabel.frame.size.width);
    unsetenv("TOTK_CODE_NUMBER");
    /* The overlay keeps its build line too (user 2026-10-25; after PR #1210). */
    if (hudBox) { [(TOTKHudBox *)hudBox refresh]; assert([((TOTKHudBox *)hudBox).label.stringValue containsString:@"abc1234"]); }
    /* The Launcher that built the app comes first (user 2026-11-18: "版本号 旁边 显示 launcher的版本号（launcher版本号放第一）"). */
    assert([hud_build_text(NULL, "abc1234") isEqualToString:@"build abc1234"] && [hud_build_text("", "abc1234") isEqualToString:@"build abc1234"]);
    assert([hud_build_text("1.0.6", "abc1234") isEqualToString:@"Launcher 1.0.6 · build abc1234"]);
    assert([hud_build_text("dev", "abc1234") isEqualToString:@"dev · build abc1234"]);
    assert(!hud_build_text("1.0.6", NULL) && !hud_build_text("1.0.6", ""));
    setenv("TOTK_LAUNCHER_VERSION", "1.0.6", 1);
    if (hudBox) { [(TOTKHudBox *)hudBox refresh]; assert([((TOTKHudBox *)hudBox).label.stringValue containsString:@"Launcher 1.0.6 · build abc1234"]); }
    unsetenv("TOTK_LAUNCHER_VERSION");
    footer_spacing_probe();   /* the longest page keeps the original tight footer spacing */
    [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS]; tick();
    NSRect lastBand = [settingsPanel.rows.lastObject.control.superview convertRect:settingsPanel.rows.lastObject.control.superview.bounds toView:settingsPanel];
    NSRect version = settingsPanel.versionLabel.frame;
    assert(NSMinX(version) <= 20 && NSMinY(version) >= 6 && NSMaxY(version) <= NSMinY(lastBand) - 6);
    for (NSView *view in settingsPanel.subviews)
        if ([view isKindOfClass:NSButton.class] && NSMaxY(view.frame) <= NSMinY(lastBand))   /* below the rows only the effects page's reset and 访问主页 */
            assert(view.hidden || [settingsPanel.effectsButtons containsObject:(NSButton *)view] || view == settingsPanel.homeButton);
    assert(NSMaxX(settingsPanel.versionLabel.frame) <= NSMinX(settingsPanel.effectsButtons[0].frame) && NSMaxX(settingsPanel.effectsButtons[0].frame) <= NSMinX(settingsPanel.homeButton.frame));   /* the reset, then 访问主页 at the far right */
    for (NSView *view in settingsPanel.subviews)
        if ([view isKindOfClass:NSTextField.class] && view != settingsPanel.versionLabel) assert(NSMinY(view.frame) > NSMinY(lastBand));
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY]; tick();

    /* Key bindings: the default layout; a key, a modifier, a mouse button and a controller button bound (an input in use
       swaps places), key 1 cancels, Command keys pass, a right-click clears, the two resets. */
    g_settings_bindings_list = YES; [settingsPanel selectPage:SETTINGS_PAGE_BINDINGS]; tick();
    assert(!settingsPanel.drawings && settingsPanel.frame.size.width == SETTINGS_W);
    assert(settingsPanel.rows.count == 0 && settingsPanel.controllerTargets.count == 22 && !settingsPanel.resetButtons[0].hidden && !settingsPanel.resetButtons[1].hidden &&
           [settingsPanel.listToggle.title isEqualToString:@"Show drawings"] && settingsPanel.listToggle.enabled);
    fakePadDetected = -1; fakePadType = GAMEPAD_TYPE_AUTO; [settingsPanel refreshBindings];
    assert(titled(box(KEYMAP_X, 0), @"Space") && titled(box(KEYMAP_X, 1), @"—") && titled(box(KEYMAP_X, 2), @"Y"));   /* Xbox names: Switch X sits where Xbox Y is */
    assert(titled(box(KEYMAP_Y, 0), @"Left click") && titled(box(KEYMAP_ZL, 1), @"Wheel click") && titled(box(KEYMAP_A, 0), @"E") && titled(box(KEYMAP_A, 1), @"Return"));
    assert(titled(box(KEYMAP_MOVE_UP, 0), @"W") && titled(box(KEYMAP_MOVE_UP, 2), @"Left stick ↑") && !box(KEYMAP_MOVE_UP, 2).enabled);
    fakePadType = GAMEPAD_TYPE_PLAYSTATION; [settingsPanel refreshBindings];
    assert(titled(box(KEYMAP_A, 2), @"○") && [settingsPanel.padHeader.stringValue isEqualToString:@"Controller (PlayStation)"]);
    fakePadType = GAMEPAD_TYPE_AUTO;
    /* The settings panel's own row (user 2026-10-29): key 1 fixed; on a controller L3 + R3, or the button picked (the
       touchpad here), cleared back to L3 + R3 by a right-click and by the controller reset; a button a game action takes
       back leaves the panel on L3 + R3. */
    [settingsPanel refreshBindings];
    assert(titled(box(SETTINGS_BIND_PANEL, 0), @"1") && !box(SETTINGS_BIND_PANEL, 0).enabled && !box(SETTINGS_BIND_PANEL, 1).enabled);
    assert(titled(box(SETTINGS_BIND_PANEL, 2), @"LS + RS") && box(SETTINGS_BIND_PANEL, 2).enabled);
    [settingsPanel beginCapture:box(SETTINGS_BIND_PANEL, 2)]; assert(!fakeSettingsShortcut); [settingsPanel bindPad:16];
    assert(fakeSettingsShortcut && fakeSettingsButton == 16 && !settingsPanel.capturing && titled(box(SETTINGS_BIND_PANEL, 2), @"Touchpad"));
    [settingsPanel clearBinding:box(SETTINGS_BIND_PANEL, 2)]; assert(fakeSettingsButton == -1 && titled(box(SETTINGS_BIND_PANEL, 2), @"LS + RS"));
    [settingsPanel clearBinding:box(SETTINGS_BIND_PANEL, 2)]; assert(fakeSettingsButton == CONTROLLER_SETTINGS_NONE && titled(box(SETTINGS_BIND_PANEL, 2), @"—"));
    [settingsPanel clearBinding:box(SETTINGS_BIND_PANEL, 2)]; assert(fakeSettingsButton == CONTROLLER_SETTINGS_CHORD && titled(box(SETTINGS_BIND_PANEL, 2), @"LS + RS"));
    [settingsPanel beginCapture:box(SETTINGS_BIND_PANEL, 2)]; [settingsPanel bindPad:10]; assert(fakeSettingsButton == 10);
    [settingsPanel beginCapture:box(KEYMAP_PLUS, 2)]; [settingsPanel bindPad:10]; assert(fakeSettingsButton == -1);
    [settingsPanel beginCapture:box(SETTINGS_BIND_PANEL, 2)]; [settingsPanel bindPad:16]; [settingsPanel resetController:nil]; assert(fakeSettingsButton == -1);
    /* The screenshot row (user 2026-11-11), the last: P and a free second box on the keyboard, the touchpad held
       3 s on a controller. */
    {
        int count; const SettingsAction *all = settings_actions(&count);
        assert(all[count - 1].action == KEYMAP_SCREENSHOT && !strcmp(all[count - 1].en, "Screenshot") && !strcmp(all[count - 1].zh, "截图"));
        assert(settingsPanel.controllerTargets[17] == box(KEYMAP_SCREENSHOT, 0).superview);   /* the last row a controller reaches */
    }
    assert(titled(box(KEYMAP_SCREENSHOT, 0), @"P") && titled(box(KEYMAP_SCREENSHOT, 1), @"—") && titled(box(KEYMAP_SCREENSHOT, 2), @"Touchpad (hold 3 s)"));
    assert(box(KEYMAP_SCREENSHOT, 0).enabled && box(KEYMAP_SCREENSHOT, 1).enabled && box(KEYMAP_SCREENSHOT, 2).enabled);
    {
        KeyMap shotKeys; runtime_keymap_get(&shotKeys); char text[8192]; assert(keymap_format(&shotKeys, text, sizeof text) > 0 && strstr(text, "\nscreenshot = p\n"));
        [settingsPanel beginCapture:box(KEYMAP_SCREENSHOT, 1)]; assert([settingsPanel captured:key_down(105, 0)] == nil);   /* F13: not a layout key, waits */
        assert(settingsPanel.capturing && [settingsPanel captured:key_down(31, 0)] == nil && !settingsPanel.capturing);   /* O */
        runtime_keymap_get(&shotKeys); assert(shotKeys.slot[KEYMAP_SCREENSHOT][0] == 35 && shotKeys.slot[KEYMAP_SCREENSHOT][1] == 31 && !strcmp(savedName, "keyboard.txt"));
        assert(titled(box(KEYMAP_SCREENSHOT, 1), @"O"));
        assert(keymap_format(&shotKeys, text, sizeof text) > 0 && strstr(text, "\nscreenshot = p o\n"));
        KeyMap back; keymap_default(&back); const char *error = NULL; assert(!keymap_parse(text, &back, &error) && !memcmp(&back, &shotKeys, sizeof back));
        [settingsPanel clearBinding:box(KEYMAP_SCREENSHOT, 1)]; runtime_keymap_get(&shotKeys); assert(shotKeys.slot[KEYMAP_SCREENSHOT][1] == KEYMAP_NONE);
    }
    [settingsPanel beginCapture:box(KEYMAP_SCREENSHOT, 2)]; assert(!fakeSettingsShortcut); [settingsPanel bindPad:10];
    assert(fakeSettingsShortcut && fakeShotButton == 10 && fakeMap[10] == 1u << KEYMAP_PLUS && fakeSettingsButton == -1 && titled(box(KEYMAP_SCREENSHOT, 2), @"Menu (hold 3 s)"));
    assert(titled(box(KEYMAP_PLUS, 2), @"Menu"));   /* the menu button still opens the game's menu */
    [settingsPanel clearBinding:box(KEYMAP_SCREENSHOT, 2)]; assert(fakeShotButton == -1 && titled(box(KEYMAP_SCREENSHOT, 2), @"—") && fakeMap[10] == 1u << KEYMAP_PLUS);
    [settingsPanel resetController:nil]; assert(fakeShotButton == CONTROLLER_SCREENSHOT_DEFAULT && titled(box(KEYMAP_SCREENSHOT, 2), @"Touchpad (hold 3 s)"));
    /* P takes the screenshot and nothing of it reaches the game; while the panel is open keys other than 1 and Esc do nothing. */
    press(18); assert(!settingsOpen);
    capturePresses = 0; key_event(35, YES); assert(capturePresses == 1 && heldOut.buttons == 0 && !heldOut.lx && !heldOut.ly && !heldOut.rx && !heldOut.ry);
    key_event(35, YES); assert(capturePresses == 1);   /* held: one picture */
    key_event(35, NO); assert(capturePresses == 1);
    press(18); assert(settingsOpen); key_event(35, YES); key_event(35, NO); assert(capturePresses == 1);
    [settingsPanel beginCapture:box(KEYMAP_X, 0)]; assert(settingsPanel.capturing && titled(box(KEYMAP_X, 0), @"Press a key…"));
    assert([settingsPanel captured:key_down(12, 0)] == nil);   /* Q locked on: it jumps now, lock on takes Space */
    KeyMap keysNow; runtime_keymap_get(&keysNow);
    assert(keysNow.slot[KEYMAP_X][0] == 12 && keysNow.slot[KEYMAP_ZL][0] == 49 && !settingsPanel.capturing && !strcmp(savedName, "keyboard.txt"));
    assert(titled(box(KEYMAP_X, 0), @"Q") && titled(box(KEYMAP_ZL, 0), @"Space"));
    press(18); assert(!settingsOpen); key_event(12, YES); assert(heldOut.buttons == 1u << KEYMAP_X); key_event(12, NO); press(18); assert(settingsOpen);
    [settingsPanel beginCapture:box(KEYMAP_B, 1)];
    NSEvent *command = key_down(12, NSEventModifierFlagCommand); assert([settingsPanel captured:command] == command && settingsPanel.capturing);
    NSEvent *rightShift = [NSEvent keyEventWithType:NSEventTypeFlagsChanged location:NSZeroPoint modifierFlags:NSEventModifierFlagShift timestamp:0
                                        windowNumber:window.windowNumber context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO keyCode:60];
    assert([settingsPanel captured:rightShift] == nil); runtime_keymap_get(&keysNow); assert(keysNow.slot[KEYMAP_B][1] == 60);
    [settingsPanel beginCapture:box(KEYMAP_A, 1)]; assert([settingsPanel captured:key_down(18, 0)] == nil && !settingsPanel.capturing);   /* key 1 cancels */
    runtime_keymap_get(&keysNow); assert(keysNow.slot[KEYMAP_A][1] == 36);
    [settingsPanel beginCapture:box(KEYMAP_Y, 1)];
    NSEvent *right = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:window.windowNumber
                                         context:nil eventNumber:0 clickCount:1 pressure:1];
    assert([settingsPanel captured:right] == nil); runtime_keymap_get(&keysNow);
    assert(keysNow.slot[KEYMAP_Y][1] == KEYMAP_MOUSE_FIRST + 1 && keysNow.slot[KEYMAP_ZR][0] == 5);   /* the bow takes G */
    [settingsPanel clearBinding:box(KEYMAP_Y, 1)]; runtime_keymap_get(&keysNow); assert(keysNow.slot[KEYMAP_Y][1] == KEYMAP_NONE && titled(box(KEYMAP_Y, 1), @"—"));
    /* A controller button: through the panel's controller input, L1 now jumps and the ability takes the top button. */
    [settingsPanel beginCapture:box(KEYMAP_X, 2)]; assert(titled(box(KEYMAP_X, 2), @"Press a button…"));
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:100 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 6} time:100.1 active:YES];
    assert(fakeMap[6] == 1u << KEYMAP_X && fakeMap[3] == 1u << KEYMAP_L && !settingsPanel.capturing && titled(box(KEYMAP_X, 2), @"LB") && titled(box(KEYMAP_L, 2), @"Y"));
    [settingsPanel clearBinding:box(KEYMAP_X, 2)]; assert(!fakeMap[6] && titled(box(KEYMAP_X, 2), @"—"));
    [settingsPanel.resetButtons[0] performClick:nil]; runtime_keymap_get(&keysNow);
    KeyMap defaults; keymap_default(&defaults); assert(!memcmp(&keysNow, &defaults, sizeof defaults) && !strcmp(removedName, "keyboard.txt"));
    [settingsPanel.resetButtons[1] performClick:nil];
    uint16_t defaultMap[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaultMap, defaultModes);
    assert(!memcmp(fakeMap, defaultMap, sizeof defaultMap) && titled(box(KEYMAP_X, 2), @"Y"));
    /* With a controller: nothing is highlighted until it moves (PR #1210); the first A only shows where it is, the
       next on a row waits for the new button; R1 / L1 change the page. */
    for (NSView *v in settingsPanel.controllerTargets) assert(v.layer.borderWidth == 0);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:101 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1} time:101.1 active:YES];
    assert(!settingsPanel.capturing && settingsPanel.controllerTargets[0].layer.borderWidth == 2);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:101.2 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1} time:101.3 active:YES];
    assert(settingsPanel.capturing && settingsPanel.capturing.slot == 2);
    settings_pointer_used(); assert(settingsPanel.controllerTargets[0].layer.borderWidth == 0);   /* a click: the highlight goes */
    [settingsPanel endCapture];
    { NSInteger nextAfterBindings = settings_step_page(SETTINGS_PAGE_BINDINGS, 1);
      [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:102 active:YES];
      [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 7} time:102.1 active:YES];
      assert(settingsPanel.page == nextAfterBindings);
      [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:103 active:YES];
      [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 6} time:103.1 active:YES];
      assert(settingsPanel.page == SETTINGS_PAGE_BINDINGS);
      /* L2 / R2 jump across active top-level groups. */
      NSInteger activeGroups[SETTINGS_GROUPS]; int groupCount = settings_active_groups(activeGroups);
      if (groupCount > 1) {
        NSInteger curG = settings_group_tab_index(settings_page_group(settingsPanel.page));
        NSInteger nextG = activeGroups[(curG + 1) % groupCount];
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:103.5 active:YES];
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 9} time:103.6 active:YES];
        assert(settings_page_group(settingsPanel.page) == nextG);
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:103.8 active:YES];
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 8} time:103.9 active:YES];
        assert(settingsPanel.page == SETTINGS_PAGE_BINDINGS);
      } }
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY];

    /* Key bindings as drawings (PR #1210): the panel made wider for them; the keyboard and mouse, or the controller,
       with what each key or button does; a click's menu of actions; the actions nothing drives; a controller moves through
       the controller's buttons and changes them; a window too small for them gets the list. */
    press(18); [window setContentSize:NSMakeSize(1280, 720)]; g_settings_bindings_list = NO; g_settings_bindings_device = 0; press(18); assert(settingsOpen);
    for (NSView *v in settingsPanel.controllerTargets) assert(v.layer.borderWidth == 0);   /* nothing looks picked at the opening */
    [settingsPanel selectPage:SETTINGS_PAGE_BINDINGS]; tick();
    assert(settingsPanel.drawings && settingsPanel.page == SETTINGS_PAGE_BINDINGS && settingsPanel.frame.size.width == SETTINGS_WIDE_W);
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame) && settingsPanel.tabs.selectedSegment == settings_group_tab_index(SETTINGS_GROUP_CONTROLS));
    assert(!settingsPanel.keyboardDiagram.hidden && settingsPanel.padDiagram.hidden && !settingsPanel.resetButtons[0].hidden && settingsPanel.resetButtons[1].hidden);
    assert([settingsPanel.listToggle.title isEqualToString:@"Show as list"] && [settingsPanel.drawingsHelp.stringValue hasPrefix:@"Click a key"]);
    TOTKKeyboardDiagram *kb = settingsPanel.keyboardDiagram;
    NSRect eKey = [kb rectOfInput:14], oneKey = [kb rectOfInput:18], wheel = [kb rectOfInput:KEYMAP_MOUSE_FIRST + 2], leftClick = [kb rectOfInput:KEYMAP_MOUSE_FIRST];
    assert([kb inputAt:NSMakePoint(NSMidX(eKey), NSMidY(eKey)) rect:NULL] == 14);
    assert([kb inputAt:NSMakePoint(NSMidX(oneKey), NSMidY(oneKey)) rect:NULL] == -1);   /* key 1 opens the panel: not changeable */
    assert([kb inputAt:NSMakePoint(NSMidX(wheel), NSMidY(wheel)) rect:NULL] == KEYMAP_MOUSE_FIRST + 2);
    assert([kb inputAt:NSMakePoint(NSMinX(leftClick) + 8, NSMidY(leftClick)) rect:NULL] == KEYMAP_MOUSE_FIRST);
    /* Only a press on the panel itself drags it: a drag that started on the drawing still reaches the panel, and it used to
       jump there from the last press's spot. */
    NSEvent *(^mouse)(NSEventType, NSPoint) = ^NSEvent *(NSEventType type, NSPoint at) {
        return [NSEvent mouseEventWithType:type location:at modifierFlags:0 timestamp:0 windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]; };
    NSPoint spot = settingsPanel.frame.origin, savedAt = g_settings_at, background = [settingsPanel convertPoint:NSMakePoint(6, settingsPanel.bounds.size.height - 6) toView:nil];
    [settingsPanel mouseDown:mouse(NSEventTypeLeftMouseDown, background)];
    [settingsPanel mouseDragged:mouse(NSEventTypeLeftMouseDragged, NSMakePoint(background.x + 3, background.y + 2))];
    [settingsPanel mouseUp:mouse(NSEventTypeLeftMouseUp, NSMakePoint(background.x + 3, background.y + 2))];
    assert(NSEqualPoints(settingsPanel.frame.origin, NSMakePoint(spot.x + 3, spot.y + 2)));
    spot = settingsPanel.frame.origin;
    NSPoint onDrawing = [kb convertPoint:NSMakePoint(NSMidX(oneKey), NSMidY(oneKey)) toView:nil];   /* no menu there */
    [kb mouseDown:mouse(NSEventTypeLeftMouseDown, onDrawing)];
    [kb mouseDragged:mouse(NSEventTypeLeftMouseDragged, NSMakePoint(onDrawing.x + 3, onDrawing.y + 2))];
    [kb mouseUp:mouse(NSEventTypeLeftMouseUp, NSMakePoint(onDrawing.x + 3, onDrawing.y + 2))];
    assert(NSEqualPoints(settingsPanel.frame.origin, spot));
    g_settings_at = savedAt; [settingsPanel center];
    NSMenu *actions = [settingsPanel menuForInput:14 pad:NO]; NSMenuItem *ticked = nil, *jump = nil;
    for (NSMenuItem *i in actions.itemArray) { if (i.state == NSControlStateValueOn) ticked = i; if (i.action && i.tag == KEYMAP_X) jump = i; }
    assert([actions.itemArray.firstObject.title isEqualToString:@"E"] && ticked && ticked.tag == KEYMAP_A && jump && [actions.itemArray.lastObject.title isEqualToString:@"None (unused)"]);
    [settingsPanel menuPicked:jump]; runtime_keymap_get(&keysNow);   /* E jumps now (with Space); confirm keeps Return */
    assert(keysNow.slot[KEYMAP_X][0] == 49 && keysNow.slot[KEYMAP_X][1] == 14 && keysNow.slot[KEYMAP_A][0] == 36 && keysNow.slot[KEYMAP_A][1] == KEYMAP_NONE);
    [settingsPanel assignInput:36 action:-1]; NSString *missing = diagram_missing(0);
    if (![missing isEqualToString:@"No key: Confirm / Interact"]) fprintf(stderr, "diagram_missing(0): %s\n", missing.UTF8String);
    assert([missing isEqualToString:@"No key: Confirm / Interact"]);
    [settingsPanel.resetButtons[0] performClick:nil]; assert(diagram_missing(0) == nil);
    settingsPanel.deviceTabs.selectedSegment = 1; [settingsPanel deviceChanged:settingsPanel.deviceTabs];
    assert(settingsPanel.keyboardDiagram.hidden && !settingsPanel.padDiagram.hidden && settingsPanel.resetButtons[0].hidden && !settingsPanel.resetButtons[1].hidden);
    TOTKControllerDiagram *pd = settingsPanel.padDiagram; NSRect north = [pd rectOfPhysical:3];
    assert([pd physicalAt:NSMakePoint(NSMidX(north), NSMidY(north)) rect:NULL] == 3 && [pd order].count == 16 && [pd order][0].intValue == 8);
    actions = [settingsPanel menuForInput:3 pad:YES]; int choices = 0; ticked = nil;
    for (NSMenuItem *i in actions.itemArray) if (i.action) { choices++; assert(i.tag < KEYMAP_SWITCH_BUTTONS); if (i.state == NSControlStateValueOn) ticked = i; }
    assert(choices == 17 && ticked.tag == KEYMAP_X);   /* 16 game buttons and none: no stick directions, settings panel or screenshot */
    /* Function-to-button controls below the controller diagram: Settings panel and Screenshot. */
    assert(settingsPanel.padPanelPop && settingsPanel.padShotPop && !settingsPanel.padPanelBand.hidden && !settingsPanel.padShotBand.hidden);
    assert([settingsPanel.padShotPop.selectedItem.title isEqualToString:@"Default (PS touchpad only)"]);
    fakePadType = GAMEPAD_TYPE_PLAYSTATION; [settingsPanel refreshBindings];
    assert([settingsPanel.padShotPop.selectedItem.title isEqualToString:@"Touchpad (hold 3 s)"]);
    fakeSettingsButton = 16; fakePadType = GAMEPAD_TYPE_AUTO; [settingsPanel refreshBindings];
    assert([settingsPanel.padPanelPop.selectedItem.title isEqualToString:@"PS touchpad only"]);
    fakeSettingsButton = CONTROLLER_SETTINGS_CHORD; [settingsPanel refreshBindings];
    [settingsPanel.padPanelPop selectItemWithTag:CONTROLLER_SETTINGS_NONE]; [settingsPanel padPanelChanged:settingsPanel.padPanelPop];
    assert(fakeSettingsButton == CONTROLLER_SETTINGS_NONE && settingsPanel.padPanelPop.selectedTag == CONTROLLER_SETTINGS_NONE);
    [settingsPanel.padPanelPop selectItemWithTag:3]; [settingsPanel padPanelChanged:settingsPanel.padPanelPop];
    assert(fakeSettingsButton == 3); [settingsPanel assignPad:3 action:KEYMAP_X]; assert(fakeSettingsButton == CONTROLLER_SETTINGS_CHORD && fakeMap[3] == 1u << KEYMAP_X);
    [settingsPanel.padShotPop selectItemWithTag:10]; [settingsPanel padShotChanged:settingsPanel.padShotPop];
    assert(fakeShotButton == 10 && [[settingsPanel.padShotPop.menu itemWithTag:10].title isEqualToString:@"Menu (hold 3 s)"]);
    [settingsPanel assignPad:10 action:-1]; [settingsPanel refreshBindings];
    assert(fakeShotButton == 10 && [[settingsPanel.padShotPop.menu itemWithTag:10].title isEqualToString:@"Menu (hold 3 s)"]);
    [settingsPanel.resetButtons[1] performClick:nil]; assert(fakeShotButton == CONTROLLER_SCREENSHOT_DEFAULT && fakeSettingsButton == CONTROLLER_SETTINGS_CHORD && fakeMap[3] == 1u << KEYMAP_X);
    [settingsPanel assignPad:3 action:KEYMAP_ZR]; assert(fakeMap[3] == 1u << KEYMAP_ZR && fakeMap[9] == 1u << KEYMAP_ZR && [diagram_missing(1) isEqualToString:@"No button: Jump"]);
    assert(settingsPanel.controllerTargets.count == 22 && pd.selected == -1);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:200 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 15} time:200.1 active:YES];   /* shows where it is */
    assert(settingsPanel.controllerIndex == 0 && settingsPanel.deviceTabs.layer.borderWidth == 2 && pd.selected == -1);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:201 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 15} time:201.1 active:YES];
    assert(settingsPanel.controllerIndex == 1 && pd.selected == 8 && settingsPanel.deviceTabs.layer.borderWidth == 0);   /* LT */
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:202 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 14} time:202.1 active:YES];
    assert(fakeMap[8] == 1u << KEYMAP_ZR);   /* right: the next action, after lock on the bow */
    settingsPanel.controllerIndex = 17; [settingsPanel controllerHighlight];   /* padPanelBand */
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:203 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 14} time:203.1 active:YES];
    assert(fakeSettingsButton == 0);   /* cycled past LS + RS to first button (A / south) */
    settings_pointer_used(); assert(pd.selected == -1);
    [settingsPanel.resetButtons[1] performClick:nil]; assert(!memcmp(fakeMap, defaultMap, sizeof defaultMap) && diagram_missing(1) == nil);
    [settingsPanel.listToggle performClick:nil]; tick(); assert(g_settings_bindings_list && !settingsPanel.drawings && settingsPanel.page == SETTINGS_PAGE_BINDINGS);
    [settingsPanel.listToggle performClick:nil]; tick(); assert(!g_settings_bindings_list && settingsPanel.drawings);
    [settingsPanel selectPage:SETTINGS_PAGE_INPUT]; tick(); assert(!settingsPanel.drawings && settingsPanel.frame.size.width == SETTINGS_W);
    press(18); [window setContentSize:NSMakeSize(900, 600)]; g_settings_page = SETTINGS_PAGE_BINDINGS; press(18);
    assert(settingsOpen && !settingsPanel.drawings && settingsPanel.frame.size.width == SETTINGS_W && !settingsPanel.listToggle.enabled);   /* too small: the list */
    press(18); [window setContentSize:NSMakeSize(700, 600)]; press(18);   /* narrower than the panel: it narrows to stay inside */
    assert(settingsOpen && settingsPanel.frame.size.width == 692 && NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    press(18); [window setContentSize:NSMakeSize(500, 400)]; press(18);   /* never below the old 600 pt */
    assert(settingsOpen && settingsPanel.frame.size.width == SETTINGS_NARROW_W);
    press(18); [window setContentSize:NSMakeSize(1280, 720)]; g_settings_page = SETTINGS_PAGE_DISPLAY; press(18); assert(settingsOpen);

    press(18); assert(!settingsOpen);

    /* Chinese. */
    setenv("TOTK_UI_LANG", "zh", 1); press(18); assert(settingsOpen);
    shows(@"分辨率", @"1080p"); shows(@"手柄类型", @"自动（未接手柄）");
#ifdef TOTK_GAME_V143
    shows(@"抗锯齿方式",@"SMAA");shows(@"抗锯齿质量",@"High");
    pick(@"抗锯齿方式",@"FXAA");tick();shows(@"抗锯齿质量",@"原版");
#endif
    assert([row(@"本次运行的用户").control isKindOfClass:[NSPopUpButton class]]);
    shows(@"用户（下次启动生效）", @"Local");
    assert([settingsPanel.userButtons[0].title isEqualToString:@"添加用户…"]);
#ifdef GAME_BOTW160
    shows(@"DualSense 拉弓扳机", @"这个版本没有"); assert(!menu(@"DualSense 拉弓扳机").enabled);
#else
    assert(switched(@"DualSense 拉弓扳机"));
#endif
    fakePadDetected = GAMEPAD_TYPE_SWITCH; shows(@"手柄类型", @"自动（Switch）");
    pick(@"补帧", @"50+50"); assert(mfx_requested() == MFX_50);
    shows(@"震动强度", @"1×（默认）"); assert(switched(@"震动") && switched(@"体感瞄准"));

    if (argc == 2) {
        NSBitmapImageRep *rep = [settingsPanel bitmapImageRepForCachingDisplayInRect:settingsPanel.bounds];
        [settingsPanel cacheDisplayInRect:settingsPanel.bounds toBitmapImageRep:rep];
        assert([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(argv[1]) atomically:YES]);
    }
    [settingsPanel.timer invalidate];
    puts("pass: settings panel (key 1 / Esc, overlay, frame lock, interpolation, resolution 1080p / MetalFX / 2K / 4K and window size, aspect 16:9 / 16:10 / 21:9 / 32:9, aspect ratio, switches, controller type, rumble / rumble strength / gyro aiming, users: this run, next launch, added through the text bar, full console, game keys blocked while open, keys 2-7 inert, Chinese)");
    return 0;
}}
