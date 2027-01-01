/* The production Mac settings panel (key 1, runtime/settings_panel.h), its keyboard handling and the calls each row makes.
   No guest, save files, game data or GPU commands are used. */
#include "../../runtime/frontend.m"
#include "../../runtime/input.c"
#include "../../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#include <assert.h>
#import <MetalFX/MetalFX.h>
#include "../../third_party/d2r_gfx/gfx/nvn/odyssey_gfx.h"
#include "../../../../tests/phone_probe.h"

static int fakeDisplayHz = 120;   /* the window's screen; 0 = not sampled yet */
int mtl_display_hz(void) { return fakeDisplayHz; }
void mfx_set(int mode);
int mfx_latch(void);
void mfxup_set(int on);
void mfxup_output_set(int on);
int mfxup_output_enabled(void);
void settings_test_output_init(void);
void settings_test_output_size(unsigned w, unsigned h);
void settings_test_aspect_init(double view);
void settings_test_aspect_frame(void);

void dm_gfx_set_flag(const char *name, int value) {
    if (!strcmp(name, "mfx_interp")) mfx_set(value);
    else if (!strcmp(name, "mfx_output")) mfxup_output_set(value);
    else if (!strcmp(name, "mfx_upscale")) mfxup_set(value);
    else abort();
}
/* runtime/gamepad.m's controller type and mouse mode without GameController: a DualSense is connected. */
static int fakePadType = GAMEPAD_TYPE_AUTO, fakePadDetected = GAMEPAD_TYPE_PLAYSTATION, fakeMouse;
int runtime_gamepad_type_set(int type) { return fakePadType = type; }
int runtime_gamepad_type(int *detected) { if (detected) *detected = fakePadDetected; return fakePadType; }
int runtime_gamepad_battery_percent(void) { return -1; }
int runtime_gamepad_battery_left_percent(void) { return -1; }
int runtime_mouse_set(int on) { return fakeMouse = !!on; }
int runtime_mouse_enabled(void) { return fakeMouse; }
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
static char removedName[64];
void runtime_setting_remove(const char *name) {
    snprintf(removedName, sizeof removedName, "%s", name);
    const char *dir = getenv("SETTINGS_TEST_DIR"); if (!dir) return;
    char path[4096]; snprintf(path, sizeof path, "%s/%s", dir, name); unlink(path);
}
/* runtime/account.c's local users (shared/runtime/account.c), in memory: "Local" and the users the User page adds. */
static RuntimeUser fakeUsers[RUNTIME_USERS_MAX] = {{0x1111, 0x2222, "Local"}};
static int fakeUsersCount = 1, fakeUsersActive;
int runtime_users_get(RuntimeUser *out, int max) { int n = 0; for (int i = 0; i < fakeUsersCount && n < max; i++) out[n++] = fakeUsers[i]; return n; }
int runtime_users_active(RuntimeUser *out) { *out = fakeUsers[0]; return 0; }   /* the user this run opened with */
int runtime_users_next(RuntimeUser *out) { *out = fakeUsers[fakeUsersActive]; return 0; }
int runtime_users_add(const char *name) {
    if (fakeUsersCount >= RUNTIME_USERS_MAX || !name || !*name) return -1;
    RuntimeUser *u = &fakeUsers[fakeUsersCount]; snprintf(u->name, sizeof u->name, "%s", name); u->lo = 0x3333 + (uint64_t)fakeUsersCount; u->hi = 0x4444;
    return fakeUsersCount++;
}
int runtime_users_choose(int index) { if (index < 0 || index >= fakeUsersCount) return -1; fakeUsersActive = index; return 0; }
/* gamepad.m's screenshot button (held 3 s; -1 none) and the capture button's request (runtime/input.c's P,
   gamepad.m runtime_capture_press, which screenshot.h answers in the game). */
static int fakeShotButton = CONTROLLER_SCREENSHOT_DEFAULT, capturePresses;
int runtime_gamepad_screenshot_button(void) { return fakeShotButton; }
void runtime_gamepad_screenshot_button_set(int physical) { fakeShotButton = physical < 0 ? -1 : physical; }
void runtime_capture_press(void) { capturePresses++; }
/* gamepad.m's DSU client (dsu_client.h), its settings kept here. */
static RuntimeDSUSettings fakeDSU = {.endpoint = "127.0.0.1:26760"}; static int dsuApplies;
void runtime_dsu_settings(RuntimeDSUSettings *out) { *out = fakeDSU; }
void runtime_dsu_status(RuntimeDSUStatus *out) { *out = (RuntimeDSUStatus){0}; }
int runtime_dsu_apply(const RuntimeDSUSettings *settings) { fakeDSU = *settings; dsuApplies++; return 0; }
/* The 排行榜 page (board_tab.h) picks the group of the game's pacing (hle_nvn.c nvn_board_pacing). */
void nvn_board_pacing(int *lock, int *interp) { *lock = 0; *interp = 0; }
/* The game's text bar's controller timer (the User page's add): a controller that is never connected. */
void runtime_gamepad_text_read(RuntimeGamepadState *out) { *out = (RuntimeGamepadState){0}; }
/* runtime/gamepad.m's controller layout and mouse sensitivity, kept here. */
static uint16_t fakeMap[CONTROLLER_BUTTONS]; static uint8_t fakeModes[CONTROLLER_BUTTONS];
void runtime_controller_map_get(uint16_t *map, uint8_t *modes) { memcpy(map, fakeMap, sizeof fakeMap); memcpy(modes, fakeModes, sizeof fakeModes); }
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes) { memcpy(fakeMap, map, sizeof fakeMap); memcpy(fakeModes, modes, sizeof fakeModes); }
void runtime_controller_map_reset(void) { controller_map_default(fakeMap, fakeModes); }
static int fakeSettingsButton = CONTROLLER_SETTINGS_CHORD;   /* gamepad.m's settings panel button (-1 L3 + R3, -2 off) */
int runtime_gamepad_settings_button(void) { return fakeSettingsButton; }
void runtime_gamepad_settings_button_set(int physical) { fakeSettingsButton = physical < CONTROLLER_SETTINGS_NONE ? CONTROLLER_SETTINGS_CHORD : physical; }
static int fakeSettingsShortcut = 1;   /* off while a controller button is being bound */
void runtime_gamepad_settings_enable(int on) { fakeSettingsShortcut = on; }
static int fakeSettingsCapture;
void runtime_gamepad_text_capture(int on) { fakeSettingsCapture = !!on; }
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
/* A window key is the user's input (runtime/input.c user_input): it stops a survey and an auto-load, neither here. */
void runtime_survey_cancel_user(void) {}
void runtime_autoload_user_input(void) {}
uint64_t runtime_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

#define SIZE(w, h) ((uint64_t)(h) << 32 | (w))
static void tick(void) { [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]]; }
/* The panel builds itself anew on the main queue: on a busy Mac that takes more than one tick (2026-12-28). */
static BOOL ticks_until(BOOL (^done)(void)) { for (int i = 0; i < 250 && !done(); i++) tick(); return done(); }
/* Key 1 toggles the panel on the main queue; a run loop pass may end before it is served (right after a key binding was
   captured), so two. */
static void press(unsigned key) { runtime_input_key_synthetic(key, 1); runtime_input_key_synthetic(key, 0); tick(); tick(); }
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
/* The panel's 访问主页 (settings_panel.h settings_home_open, pointed here by the probe): the address it would open. */
static int homeOpens; static NSURL *homeOpened;
static void probe_home_open(NSURL *url) { homeOpens++; homeOpened = url; }
static void shaped(double ratio) {
    NSSize now = window.contentView.bounds.size;
    if (fabs(now.width / now.height - ratio) > 0.01) { fprintf(stderr, "window %.0fx%.0f, expected ratio %.3f\n", now.width, now.height, ratio); abort(); }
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
/* The phone controller has two seats in this game (phone_input.h MNG_PHONE_SEATS): a code for each, and the card says how
   that seat's phone is doing. Its other rows are the same in every game: tests/phone_rows_probe.h. */
void runtime_phone_pad_set(int seat, const uint8_t *sample) { (void)seat; (void)sample; }
MNGPhoneMotion runtime_phone_motion(void) { return NULL; }
uint8_t runtime_phone_rumble(void) { return 0; }
static MNGPhoneCard *phone_card(void) {
    for (TOTKSettingRow *r in settingsPanel.allRows) if ([r.control isKindOfClass:MNGPhoneCard.class]) return (MNGPhoneCard *)r.control;
    return nil;
}
static void phone_seats_probe(void) {
    ProbePhone *phone = [ProbePhone new];
    g_phone = phone; settings_rebuild();
    flip(@"Phone as a controller", YES);
    phone_wait(^{ return (BOOL)(phone.url != nil && phone_card() != nil); });
    NSMutableSet<NSString *> *codes = [NSMutableSet set];
    for (int seat = 1; seat >= 0; seat--) {
        pick(@"Phone plays as", seat ? @"2P" : @"1P");
        NSString *link = [phone.server url:seat], *waiting = [NSString stringWithFormat:@"%dP · Waiting for phone", seat + 1];
        phone_wait(^{ return (BOOL)([phone_card().shown isEqualToString:link] && [phone_card().status.stringValue isEqualToString:waiting]); });
        assert([phone_read(phone_picture(phone_card())) isEqualToString:link]);
        [codes addObject:link];
        [phone connect:2 >> seat];   /* the other seat's phone */
        tick(); tick(); assert([phone_card().status.stringValue isEqualToString:waiting]);
        [phone connect:1 << seat];
        phone_wait(^{ return [phone_card().status.stringValue isEqualToString:[NSString stringWithFormat:@"%dP · Connected · Close the settings to play", seat + 1]]; });
        [phone connect:0];
    }
    assert(codes.count == 2);
    flip(@"Phone as a controller", NO); tick(); tick();
    assert(!phone.on && !phone.server.listener && !phone_card());
}

static void persistence_probe(const char *action) {
    settings_test_output_init();
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,1280,720) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,1280,720)];
    if (!strcmp(action,"save")) {
        settings_test_aspect_init(16.0/9); settingsPanel=[TOTKSettingsPanel new];
        pick(@"Overlay",@"FPS + playtime"); flip(@"FPS graph",YES);
        pick(@"Frame interpolation",@"60+60 (120 Hz)");
        pick(@"Render resolution",@"2240 × 1260"); pick(@"Output resolution",@"1920 × 1080");
        pick(@"Anti-aliasing",@"FXAA"); flip(@"Sharpen",YES); pick(@"Upscaler",@"Lanczos"); pick(@"Texture filtering",@"8×");
        pick(@"Aspect ratio",@"21:9"); flip(@"Edge smoothing",YES);
        assert(gx_live() && gx_aniso()==8 && gx_eff(GX_AA)==GX_AA_FXAA); return;
    }
    settings_restore_begin();
    assert(fps_overlay_hud_mode()==HUD_MODE_MINIMAL && dm_gfx_opt_get(GX_RES)==2 && dm_gfx_opt_get(GX_TEX)==2);
    assert(front_output_resolution()==output_resolution_parse("1920x1080"));
    if (!strcmp(action,"override")) { assert(mfx_requested()==MFX_OFF && !taa_enabled() && !settingsPendingAspect); return; }
    assert(mfx_requested()==MFX_HALF && taa_enabled() && settingsPendingAspect>2.3f);
    settings_restore_ready(); assert(settingsPendingAspect>2.3f);
    settings_test_aspect_init(16.0/9); settings_restore_ready();
    assert(settingsPendingAspect==0 && fabsf(runtime_aspect_ratio()-21.0f/9)<0.001f);
    char word[32]; assert(runtime_setting_word("fps-graph.txt",word,sizeof word) && !strcmp(word,"on\n"));
}

int main(int argc, const char **argv) { @autoreleasepool {
    [NSApplication sharedApplication];
    controller_map_default(fakeMap, fakeModes); setenv("TOTK_UI_LANG", "en", 1); unsetenv("TOTK_SOURCE_COMMIT");
    setenv("TOTK_BOARD_URL", "http://127.0.0.1:9/v1/board", 1);   /* the 排行榜 page reads no real board in a test */
    setenv("TOTK_SHOT_URL", "http://127.0.0.1:9/v1/shots", 1);    /* nor the 截图分享 page real pictures */
    setenv("TOTK_NAME_URL", "http://127.0.0.1:9/v1/name", 1);     /* nor a real nickname */
    setenv("TOTK_STATS_URL", "http://127.0.0.1:9", 1);            /* nor the 着色器贡献 page the real contributors */
    unsetenv("TOTK_BOARD_DIR");                                   /* and this run takes part in neither */
    if (argc == 2) { persistence_probe(argv[1]); puts("pass: settings persistence"); return 0; }
    unsetenv("TOTK_MFX"); /* priority/disabled row covered by the headless frame probe */
    setenv("TOTK_OUTPUT_RES", "2560x1440", 1);   /* the native size the resolution row names */
    settings_test_output_init();
    // In-memory fixture only: do not start the timer or touch a player's profile.
    playtime=[[TOTKPlaytime alloc] initWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 720) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    if (hud_compact()) { TOTKHudBox *box = [[TOTKHudBox alloc] initWithFrame:NSZeroRect]; [window.contentView addSubview:box]; hudBox = box; }

    /* Key 1 opens it; a held key acts once. */
    runtime_input_key_synthetic(18, 1); runtime_input_key_synthetic(18, 1); tick(); runtime_input_key_synthetic(18, 0); tick();
    assert(settingsOpen && fakeSettingsCapture && settingsPanel && !settingsPanel.hidden && settingsPanel.superview == window.contentView);
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    /* Display 9 (+ Display, Session limit: the old window's rows), Input 12 (+ the phone controller, Controller A / B / X / Y, the 4 DSU rows),
       User 2, Effects 5 (the picture filters and edge smoothing, moved from Display on 2026-11-17) */
    assert(settingsPanel.allRows.count == 28);

    /* FPS graph: a switch, off at start, kept in fps-graph.txt. */
    assert(!switched(@"FPS graph"));
    flip(@"FPS graph", YES); assert(fpsGraphEnabled && !strcmp(savedName, "fps-graph.txt") && !strcmp(savedWord, "on"));
    flip(@"FPS graph", NO); assert(!fpsGraphEnabled && !strcmp(savedWord, "off"));

    /* Overlay: all -> FPS + playtime -> off; the corner box follows. */
    hud_publish(HUD_FPS, "FPS 60  2560x1440", 0); hud_publish(HUD_SHADER, "New shaders 3 / total 9", 0);
    shows(@"Overlay", @"All");
    pick(@"Overlay", @"FPS + playtime"); assert(fps_overlay_hud_mode() == HUD_MODE_MINIMAL);
    if (hudBox) { TOTKHudBox *b = (TOTKHudBox *)hudBox; assert(!b.hidden && [b.label.stringValue hasPrefix:@"FPS 60  2560x1440\nSession  0 h 00 m | Total  0 h 00 m\nSettings: key 1"]); }
    pick(@"Overlay", @"Off"); assert(fps_overlay_hud_mode() == HUD_MODE_OFF && (!hudBox || hudBox.hidden));
    pick(@"Overlay", @"All");
    if (hudBox) assert(!hudBox.hidden && [((TOTKHudBox *)hudBox).label.stringValue containsString:@"New shaders"]);

    if (hudBox) assert([((TOTKHudBox *)hudBox).label.stringValue containsString:@"Session  0 h 00 m | Total  0 h 00 m"]);

    /* Odyssey game logic remains 60 Hz; only its supported 60+60 interpolation is exposed. */
    shows(@"Game frame rate",@"60 fps"); assert(!menu(@"Game frame rate").enabled);
    shows(@"Frame interpolation",@"Off");
    pick(@"Frame interpolation",@"60+60 (120 Hz)"); assert(mfx_requested()==MFX_HALF); mfx_latch(); assert(mfx_enabled()==([MTLFXFrameInterpolatorDescriptor supportsMetal4FX:MTLCreateSystemDefaultDevice()]?MFX_HALF:MFX_OFF));
    assert(menu(@"Frame interpolation").numberOfItems==2); pick(@"Frame interpolation",@"Off"); mfx_latch(); assert(!mfx_enabled());
    /* A 60 Hz screen (user 2026-11-17: "设置没用"): the row is greyed and says why; the restore turns 60+60 off without
       forgetting the choice. */
    fakeDisplayHz = 60;
    { NSArray<TOTKSettingRow *> *r60 = settings_rows(); TOTKSettingRow *interp = nil;
      for (TOTKSettingRow *r in r60) if ([r.title hasPrefix:@"Frame interpolation"]) interp = r;
      assert(interp && !interp.set && [interp.title containsString:@"60 Hz, needs 120 Hz"]); }
    dm_gfx_set_flag("mfx_interp", MFX_HALF); settingsInterpChecked = NO; settings_restore_ready();
    assert(mfx_requested() == MFX_OFF && settingsInterpChecked);
    fakeDisplayHz = 120; settingsInterpChecked = NO;
    /* Render caps use production game_patches.c within the allocated canvas; output size is independent. */
    assert(menu(@"Render resolution").numberOfItems==4);
    pick(@"Render resolution",@"2560 × 1440"); unsigned w,h; runtime_scene_resolution(&w,&h); assert(w==2560 && h==1440);
    assert(!runtime_scene_resolution_set(3840,2160) && !runtime_scene_resolution_set(1700,900));
    pick(@"Render resolution",@"1600 × 900"); runtime_scene_resolution(&w,&h); assert(w==1600 && h==900);
    pick(@"Output resolution",@"1920 × 1080"); assert(front_output_resolution()==output_resolution_parse("1920x1080"));
    pick(@"Output resolution",@"Auto (window)"); assert(front_output_resolution()==OUTPUT_RESOLUTION_AUTO);
    pick(@"Anti-aliasing",@"SMAA"); assert(dm_gfx_opt_get(GX_AA)==GX_AA_SMAA && gx_live());
    pick(@"Anti-aliasing",@"Off"); flip(@"Sharpen",YES); assert(dm_gfx_opt_get(GX_CAS)==1); flip(@"Sharpen",NO);
    pick(@"Upscaler",@"FSR 1"); assert(dm_gfx_opt_get(GX_UP)==GX_UP_FSR1); pick(@"Upscaler",@"MetalFX");
    pick(@"Texture filtering",@"16×"); assert(gx_aniso()==16); pick(@"Texture filtering",@"Game default");

    /* Aspect ratio: fixed at 16:9 while the game cannot change it; offered once its code is in (the next opening). */
    assert(!menu(@"Aspect ratio").enabled && [menu(@"Aspect ratio").titleOfSelectedItem isEqualToString:@"16:9"]);
    settings_test_aspect_init(1.6);
    key_event(53, YES); key_event(53, NO); assert(!settingsOpen && settingsPanel.hidden);   /* Esc closes it */
    press(18); assert(settingsOpen);
    /* 16:9, 16:10, 21:9, 32:9 (no fitting the window any more); the window takes each shape at once. */
    assert(menu(@"Aspect ratio").enabled && menu(@"Aspect ratio").numberOfItems == 4 && [menu(@"Aspect ratio") indexOfItemWithTitle:@"Fit to window"] < 0);
    pick(@"Aspect ratio", @"16:10"); assert(fabsf(runtime_aspect_ratio() - 1.6f) < 0.001f && fabsf(runtime_aspect_now() - 1.6f) < 0.001f);
    tick(); shaped(16.0 / 10);
    pick(@"Aspect ratio", @"32:9"); assert(fabsf(runtime_aspect_now() - 32.0f / 9) < 0.001f);
    tick(); shaped(32.0 / 9);
    pick(@"Aspect ratio", @"21:9"); assert(fabsf(runtime_aspect_now() - 21.0f / 9) < 0.001f);
    tick(); shaped(21.0 / 9);
    pick(@"Aspect ratio", @"16:9"); assert(runtime_aspect_now() == 0 && fabsf(runtime_aspect_ratio() - 16.0f / 9) < 0.001f);
    tick(); shaped(16.0 / 9);
    /* Switches. */
    assert(!switched(@"Edge smoothing")); flip(@"Edge smoothing", YES); assert(taa_enabled() && switched(@"Edge smoothing"));
    flip(@"Edge smoothing", NO); assert(!taa_enabled());
    assert(!switched(@"Mouse")); flip(@"Mouse", YES); assert(fakeMouse && switched(@"Mouse")); flip(@"Mouse", NO); assert(!fakeMouse);

    /* Controller type: auto names the controller it sees. */
    shows(@"Controller type", @"Auto (PlayStation)");
    pick(@"Controller type", @"Switch"); assert(fakePadType == GAMEPAD_TYPE_SWITCH);
    pick(@"Controller type", @"Auto (PlayStation)"); assert(fakePadType == GAMEPAD_TYPE_AUTO);
    fakePadDetected = -1; shows(@"Controller type", @"Auto (no controller)");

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
    /* A short window (32:9 on a laptop screen): the rows close up, so the title, the close button and the first row stay in it. */
    NSSize was = window.contentView.bounds.size; press(18); [window setContentSize:NSMakeSize(1728, 486)]; press(18); assert(settingsOpen);
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    press(18); [window setContentSize:was]; press(18); assert(settingsOpen);

    /* While it is open the game gets no keys (only key 1 and Esc act); after it closes, keys reach the game again, through
       the player's layout (E confirms: A). */
    key_event(38, YES); assert(!held[38] && !heldOut.buttons); key_event(38, NO);
    key_event(18, YES); key_event(18, NO); assert(!settingsOpen);
    key_event(38, YES); assert(held[38] && heldOut.buttons == 1); key_event(38, NO); assert(!held[38] && !heldOut.buttons);
    /* Keys 2-7 are no shortcuts any more. */
    int interp = mfx_requested(); float shape = runtime_aspect_ratio();
    for (unsigned k = 19; k <= 26; k++) if (k != 24 && k != 25) press(k);
    assert(mfx_requested() == interp && runtime_aspect_ratio() == shape && !settingsOpen && !taa_enabled() && !fakeMouse);

    /* Pages: Display, Input and Key bindings; the page shown last opens again. */
    press(18); assert(settingsOpen);
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY];
    assert(settingsPanel.rows.count == 9 && [settingsPanel.rows[0].title isEqualToString:@"Overlay"]);
    for (TOTKSettingRow *r in settingsPanel.rows) assert(![r.title hasPrefix:@"Anti-aliasing"] && ![r.title hasPrefix:@"Edge smoothing"] && ![r.title hasPrefix:@"Upscaler"]);
    /* Every page's bottom right: 访问主页 (the shared panel's, games/totk user 2026-11-11: was the display page's star),
       after the rows for a controller (contributing is the shader tab's switch since 585d0734); the version stays clear
       of it; a result shows for a moment where the version is. It opens the site on this game. */
    NSButton *homeButton = settingsPanel.homeButton;
    assert(settingsPanel.displayButtons.count == 0 && [homeButton.title isEqualToString:@"Visit homepage"]);
    assert(!homeButton.hidden && NSMaxX(homeButton.frame) <= settingsPanel.frame.size.width - 14);
    assert(NSMaxX(settingsPanel.versionLabel.frame) <= NSMinX(homeButton.frame) && homeButton.frame.origin.y < 34);
    assert(settingsPanel.controllerTargets.count == settingsPanel.rows.count + 1 && settingsPanel.controllerTargets.lastObject == homeButton);
    NSString *versionText = settingsPanel.versionLabel.stringValue;
    settings_home_open = probe_home_open; [homeButton performClick:nil]; settings_home_open = settings_home_open_default;
    assert(homeOpens == 1 && [homeOpened isEqual:settings_home_url(SETTINGS_PAGE_DISPLAY)] && [homeOpened.query containsString:@"game=odyssey"] && settingsOpen);
    assert([settingsPanel.versionLabel.stringValue isEqualToString:@"The homepage is open in the browser"]);
    [settingsPanel note:@"Thank you!"]; assert([settingsPanel.versionLabel.stringValue isEqualToString:@"Thank you!"]);
    settingsPanel.versionLabel.stringValue = versionText; settingsPanel.versionLabel.frame = NSMakeRect(18, 9, 230, 16);
    [settingsPanel selectPage:SETTINGS_PAGE_INPUT];
    assert(!homeButton.hidden && settingsPanel.controllerTargets.lastObject == homeButton);   /* every page */
    assert(settingsPanel.rows.count == 12 && !settingsPanel.pages[SETTINGS_PAGE_INPUT].hidden && settingsPanel.pages[SETTINGS_PAGE_DISPLAY].hidden);
    /* Its tabs (grouped into top-level categories with per-group sub-tabs; no Play group and no VR page in Odyssey). */
    assert(settings_pages() == 8 && settingsPanel.tabs.segmentCount == 3);
    { NSArray *groupLabels = @[@"Graphics", @"Controls", @"System"];
      for (NSInteger g = 0; g < 3; g++) assert([[settingsPanel.tabs labelForSegment:g] isEqualToString:groupLabels[(NSUInteger)g]]); }
    assert(settingsPanel.tabs.selectedSegment == settings_group_tab_index(SETTINGS_GROUP_CONTROLS));
    assert(settingsPanel.subTabs && settingsPanel.subTabs.segmentCount == 2 && settingsPanel.subTabs.selectedSegment == 0);
    assert(settings_tab_page(2) == SETTINGS_PAGE_USERS && settings_tab_page(3) == SETTINGS_PAGE_EFFECTS && settings_tab_page(4) == SETTINGS_PAGE_BINDINGS &&
           settings_tab_page(5) == SETTINGS_PAGE_CONTRIB && settings_tab_page(6) == SETTINGS_PAGE_BOARD && settings_tab_page(7) == SETTINGS_PAGE_SHOTS);
    assert(!settings_page_present(SETTINGS_PAGE_VR));
    /* The DSU rows (shared dsu_settings_rows.h): a switch, the server with its Edit… button, the slot, the status line. */
    assert(!switched(@"DSU input")); flip(@"DSU input", YES); assert(fakeDSU.enabled && dsuApplies == 1); flip(@"DSU input", NO); assert(!fakeDSU.enabled);
    pick(@"DSU controller slot", @"2"); assert(fakeDSU.slot == 2); pick(@"DSU controller slot", @"0");
    [settingsPanel.timer fire]; assert([row(@"DSU server").textLabel.stringValue isEqualToString:@"127.0.0.1:26760"] && [row(@"DSU status").textLabel.stringValue isEqualToString:@"DSU · Off"]);
    press(18); press(18); assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_INPUT);
    phone_seats_probe(); assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_INPUT && settingsPanel.rows.count == 12);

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
    /* The overlay keeps its build line too (games/totk, user 2026-10-25; after PR #1210). */
    if (hudBox) { [(TOTKHudBox *)hudBox refresh]; assert([((TOTKHudBox *)hudBox).label.stringValue containsString:@"abc1234"]); }
    [settingsPanel selectPage:SETTINGS_PAGE_INPUT];   /* the tallest page (12 rows) sets the panel's height */
    NSRect lastBand = [settingsPanel.rows.lastObject.control.superview convertRect:settingsPanel.rows.lastObject.control.superview.bounds toView:settingsPanel];
    NSRect version = settingsPanel.versionLabel.frame;
    assert(NSMinX(version) <= 20 && NSMinY(version) >= 6 && NSMaxY(version) <= NSMinY(lastBand) - 6 && NSMinY(lastBand) - NSMaxY(version) <= 14);
    for (NSView *view in settingsPanel.subviews)
        if ([view isKindOfClass:NSButton.class] && NSMaxY(view.frame) <= NSMinY(lastBand))   /* below the rows only 访问主页 and the display page's buttons */
            assert(view.hidden || view == settingsPanel.homeButton || (settingsPanel.page == SETTINGS_PAGE_DISPLAY && [settingsPanel.displayButtons containsObject:(NSButton *)view]));
    for (NSView *view in settingsPanel.subviews)
        if ([view isKindOfClass:NSTextField.class] && view != settingsPanel.versionLabel) assert(NSMinY(view.frame) > NSMinY(lastBand));

    /* Key bindings: the default layout; a key, a modifier, a mouse button and a controller button bound (an input in use
       swaps places), key 1 cancels, Command keys pass, a right-click clears, the two resets. */
    g_settings_bindings_list = YES; [settingsPanel selectPage:SETTINGS_PAGE_BINDINGS]; tick();
    assert(!settingsPanel.drawings && settingsPanel.frame.size.width == SETTINGS_W);
    assert(settingsPanel.rows.count == 0 && settingsPanel.controllerTargets.count == 22 && settingsPanel.controllerTargets.lastObject == settingsPanel.homeButton && !settingsPanel.resetButtons[0].hidden && !settingsPanel.resetButtons[1].hidden &&
           [settingsPanel.listToggle.title isEqualToString:@"Show drawings"] && settingsPanel.listToggle.enabled);
    fakePadDetected = -1; fakePadType = GAMEPAD_TYPE_AUTO; [settingsPanel refreshBindings];
    assert(titled(box(KEYMAP_X, 0), @"I") && titled(box(KEYMAP_X, 1), @"—") && titled(box(KEYMAP_X, 2), @"Y"));   /* Xbox names: Switch X sits where Xbox Y is */
    assert(titled(box(KEYMAP_Y, 0), @"U") && titled(box(KEYMAP_ZL, 1), @"Wheel click") && titled(box(KEYMAP_A, 0), @"J") && titled(box(KEYMAP_A, 1), @"—"));
    assert(titled(box(KEYMAP_MOVE_UP, 0), @"W") && titled(box(KEYMAP_MOVE_UP, 2), @"Left stick ↑") && !box(KEYMAP_MOVE_UP, 2).enabled);
    fakePadType = GAMEPAD_TYPE_PLAYSTATION; [settingsPanel refreshBindings];
    assert(titled(box(KEYMAP_A, 2), @"○") && [settingsPanel.padHeader.stringValue isEqualToString:@"Controller (PlayStation)"]);
    fakePadType = GAMEPAD_TYPE_AUTO;
    /* The settings panel's own row (games/totk, user 2026-10-29): key 1 fixed; on a controller L3 + R3, or the button picked (the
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
    /* The screenshot row (shared with games/totk): P, and on a controller the touchpad held 3 s. */
    assert(titled(box(KEYMAP_SCREENSHOT, 0), @"P") && titled(box(KEYMAP_SCREENSHOT, 1), @"—") && titled(box(KEYMAP_SCREENSHOT, 2), @"Touchpad (hold 3 s)"));
    [settingsPanel beginCapture:box(KEYMAP_SCREENSHOT, 2)]; [settingsPanel bindPad:11]; assert(fakeShotButton == 11);
    [settingsPanel clearBinding:box(KEYMAP_SCREENSHOT, 2)]; assert(fakeShotButton == -1 && titled(box(KEYMAP_SCREENSHOT, 2), @"—"));
    [settingsPanel resetController:nil]; assert(fakeShotButton == CONTROLLER_SCREENSHOT_DEFAULT);
    /* P takes a picture once the panel is closed, and drives nothing in the game. */
    press(18); assert(!settingsOpen); key_event(35, YES); assert(capturePresses == 1 && !heldOut.buttons && !heldOut.lx && !heldOut.ly); key_event(35, NO);
    press(18); assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_BINDINGS);
    [settingsPanel beginCapture:box(KEYMAP_X, 0)]; assert(settingsPanel.capturing && titled(box(KEYMAP_X, 0), @"Press a key…"));
    assert([settingsPanel captured:key_down(12, 0)] == nil);   /* Q locked on: it jumps now, lock on takes Space */
    KeyMap keysNow; runtime_keymap_get(&keysNow);
    assert(keysNow.slot[KEYMAP_X][0] == 12 && keysNow.slot[KEYMAP_L][0] == 34 && !settingsPanel.capturing && !strcmp(savedName, "keyboard.txt"));
    assert(titled(box(KEYMAP_X, 0), @"Q") && titled(box(KEYMAP_L, 0), @"I"));
    press(18); assert(!settingsOpen); key_event(12, YES); assert(heldOut.buttons == 1u << KEYMAP_X); key_event(12, NO); press(18); assert(settingsOpen);
    [settingsPanel beginCapture:box(KEYMAP_B, 1)];
    NSEvent *command = key_down(12, NSEventModifierFlagCommand); assert([settingsPanel captured:command] == command && settingsPanel.capturing);
    NSEvent *rightShift = [NSEvent keyEventWithType:NSEventTypeFlagsChanged location:NSZeroPoint modifierFlags:NSEventModifierFlagShift timestamp:0
                                        windowNumber:window.windowNumber context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO keyCode:60];
    assert([settingsPanel captured:rightShift] == nil); runtime_keymap_get(&keysNow); assert(keysNow.slot[KEYMAP_B][1] == 60);
    [settingsPanel beginCapture:box(KEYMAP_A, 1)]; assert([settingsPanel captured:key_down(18, 0)] == nil && !settingsPanel.capturing);   /* key 1 cancels */
    runtime_keymap_get(&keysNow); assert(keysNow.slot[KEYMAP_A][1] == KEYMAP_NONE);
    [settingsPanel beginCapture:box(KEYMAP_Y, 1)];
    NSEvent *right = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:window.windowNumber
                                         context:nil eventNumber:0 clickCount:1 pressure:1];
    assert([settingsPanel captured:right] == nil); runtime_keymap_get(&keysNow);
    assert(keysNow.slot[KEYMAP_Y][1] == KEYMAP_MOUSE_FIRST + 1 && keysNow.slot[KEYMAP_ZR][1] == KEYMAP_MOUSE_FIRST);   /* the bow takes G */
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
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:102 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 7} time:102.1 active:YES];
    assert(settingsPanel.page == SETTINGS_PAGE_USERS);   /* System group follows Controls in visual order */
    { const NSInteger after[] = {SETTINGS_PAGE_CONTRIB, SETTINGS_PAGE_BOARD, SETTINGS_PAGE_SHOTS, SETTINGS_PAGE_DISPLAY};   /* R1 past the last page wraps to the first */
      for (int k = 0; k < 4; k++) {
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:102.2 + k active:YES];
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 7} time:102.3 + k active:YES];
        assert(settingsPanel.page == after[k] && !settingsPanel.pages[(NSUInteger)after[k]].hidden);
      } }
    { const NSInteger before[] = {SETTINGS_PAGE_SHOTS, SETTINGS_PAGE_BOARD, SETTINGS_PAGE_CONTRIB, SETTINGS_PAGE_USERS, SETTINGS_PAGE_BINDINGS};   /* L1 from the first wraps to the last */
      for (int k = 0; k < 5; k++) {
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:106 + k active:YES];
        [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 6} time:106.1 + k active:YES];
        assert(settingsPanel.page == before[k]);
      } }
    /* L2 / R2 jump across active top-level groups. */
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:112 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 9} time:112.1 active:YES];
    assert(settings_page_group(settingsPanel.page) == SETTINGS_GROUP_SYSTEM);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:112.3 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 8} time:112.4 active:YES];
    assert(settingsPanel.page == SETTINGS_PAGE_BINDINGS);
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
    NSRect eKey = [kb rectOfInput:38], oneKey = [kb rectOfInput:18], wheel = [kb rectOfInput:KEYMAP_MOUSE_FIRST + 2], leftClick = [kb rectOfInput:KEYMAP_MOUSE_FIRST];
    assert([kb inputAt:NSMakePoint(NSMidX(eKey), NSMidY(eKey)) rect:NULL] == 38);
    assert([kb inputAt:NSMakePoint(NSMidX(oneKey), NSMidY(oneKey)) rect:NULL] == -1);   /* key 1 opens the panel: not changeable */
    assert([kb inputAt:NSMakePoint(NSMidX(wheel), NSMidY(wheel)) rect:NULL] == KEYMAP_MOUSE_FIRST + 2);
    assert([kb inputAt:NSMakePoint(NSMinX(leftClick) + 8, NSMidY(leftClick)) rect:NULL] == KEYMAP_MOUSE_FIRST);
    NSMenu *actions = [settingsPanel menuForInput:38 pad:NO]; NSMenuItem *ticked = nil, *jump = nil;
    for (NSMenuItem *i in actions.itemArray) { if (i.state == NSControlStateValueOn) ticked = i; if (i.action && i.tag == KEYMAP_X) jump = i; }
    assert([actions.itemArray.firstObject.title isEqualToString:@"J"] && ticked && ticked.tag == KEYMAP_A && jump && [actions.itemArray.lastObject.title isEqualToString:@"None (unused)"]);
    [settingsPanel menuPicked:jump]; runtime_keymap_get(&keysNow);   /* E jumps now (with Space); confirm keeps Return */
    assert(keysNow.slot[KEYMAP_X][0] == 34 && keysNow.slot[KEYMAP_X][1] == 38 && keysNow.slot[KEYMAP_A][0] == KEYMAP_NONE && keysNow.slot[KEYMAP_A][1] == KEYMAP_NONE);
    assert([diagram_missing(0) isEqualToString:@"No key: Jump / Confirm"]);
    [settingsPanel.resetButtons[0] performClick:nil]; assert(diagram_missing(0) == nil);
    settingsPanel.deviceTabs.selectedSegment = 1; [settingsPanel deviceChanged:settingsPanel.deviceTabs];
    assert(settingsPanel.keyboardDiagram.hidden && !settingsPanel.padDiagram.hidden && settingsPanel.resetButtons[0].hidden && !settingsPanel.resetButtons[1].hidden);
    TOTKControllerDiagram *pd = settingsPanel.padDiagram; NSRect north = [pd rectOfPhysical:3];
    assert([pd physicalAt:NSMakePoint(NSMidX(north), NSMidY(north)) rect:NULL] == 3 && [pd order].count == 16 && [pd order][0].intValue == 8);
    actions = [settingsPanel menuForInput:3 pad:YES]; int choices = 0; ticked = nil;
    for (NSMenuItem *i in actions.itemArray) if (i.action) { choices++; assert(i.tag < KEYMAP_SWITCH_BUTTONS); if (i.state == NSControlStateValueOn) ticked = i; }
    assert(choices == 17 && ticked.tag == KEYMAP_X);   /* 16 game buttons and none: no stick directions, settings panel or screenshot */
    [settingsPanel.padPanelPop selectItemWithTag:3]; [settingsPanel padPanelChanged:settingsPanel.padPanelPop];
    assert(fakeSettingsButton == 3); [settingsPanel assignPad:3 action:KEYMAP_X]; assert(fakeSettingsButton == CONTROLLER_SETTINGS_CHORD && fakeMap[3] == 1u << KEYMAP_X);
    [settingsPanel assignPad:3 action:KEYMAP_ZR]; assert(fakeMap[3] == 1u << KEYMAP_ZR && fakeMap[9] == 1u << KEYMAP_ZR && [diagram_missing(1) isEqualToString:@"No button: Throw cap"]);
    assert(settingsPanel.controllerTargets.count == 22 && settingsPanel.controllerTargets.lastObject == settingsPanel.homeButton && pd.selected == -1);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:200 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 15} time:200.1 active:YES];   /* shows where it is */
    assert(settingsPanel.controllerIndex == 0 && settingsPanel.deviceTabs.layer.borderWidth == 2 && pd.selected == -1);
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:201 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 15} time:201.1 active:YES];
    assert(settingsPanel.controllerIndex == 1 && pd.selected == 8 && settingsPanel.deviceTabs.layer.borderWidth == 0);   /* LT */
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1} time:202 active:YES];
    [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = 1u << 14} time:202.1 active:YES];
    assert(fakeMap[8] == 1u << KEYMAP_ZR);   /* right: the next action, after lock on the bow */
    settings_pointer_used(); assert(pd.selected == -1);
    [settingsPanel.resetButtons[1] performClick:nil]; assert(!memcmp(fakeMap, defaultMap, sizeof defaultMap) && diagram_missing(1) == nil);
    [settingsPanel.listToggle performClick:nil]; assert(ticks_until(^BOOL { return g_settings_bindings_list && !settingsPanel.drawings && settingsPanel.page == SETTINGS_PAGE_BINDINGS; }));
    [settingsPanel.listToggle performClick:nil]; assert(ticks_until(^BOOL { return !g_settings_bindings_list && settingsPanel.drawings; }));
    [settingsPanel selectPage:SETTINGS_PAGE_INPUT]; tick(); assert(!settingsPanel.drawings && settingsPanel.frame.size.width == SETTINGS_W);
    press(18); [window setContentSize:NSMakeSize(900, 600)]; g_settings_page = SETTINGS_PAGE_BINDINGS; press(18);
    assert(settingsOpen && !settingsPanel.drawings && settingsPanel.frame.size.width == SETTINGS_W && !settingsPanel.listToggle.enabled);   /* too small: the list */
    press(18); [window setContentSize:NSMakeSize(1280, 720)]; g_settings_page = SETTINGS_PAGE_DISPLAY; press(18); assert(settingsOpen);

    /* The User page (shared account.c, as the Zelda games): the user this run opened with (greyed), the next launch's, and
       Add User… at the bottom right; a user named in the text bar is kept and can be picked for the next launch. */
    [settingsPanel selectPage:SETTINGS_PAGE_USERS];
    assert(settingsPanel.rows.count == 2 && !menu(@"User this run").enabled && [menu(@"User this run").titleOfSelectedItem isEqualToString:@"Local"]);
    assert(menu(@"User (from the next launch)").numberOfItems == 1 && [menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Local"]);
    assert(settingsPanel.userButtons.count == 1 && !settingsPanel.userButtons[0].hidden && [settingsPanel.userButtons[0].title isEqualToString:@"Add User…"]);
    assert(settingsPanel.controllerTargets.count == 4 && settingsPanel.controllerTargets[2] == settingsPanel.userButtons[0] && settingsPanel.controllerTargets.lastObject == settingsPanel.homeButton);
    settings_show(0); settings_user_added(@"Peach"); assert(settingsOpen && fakeUsersCount == 2 && settingsPanel.page == SETTINGS_PAGE_USERS);
    assert([settingsPanel.versionLabel.stringValue hasPrefix:@"User \"Peach\" added"] && menu(@"User (from the next launch)").numberOfItems == 2);
    pick(@"User (from the next launch)", @"Peach"); tick(); tick(); assert(fakeUsersActive == 1);
    assert([menu(@"User (from the next launch)").titleOfSelectedItem isEqualToString:@"Peach"] && [menu(@"User this run").titleOfSelectedItem isEqualToString:@"Local"]);
    pick(@"User (from the next launch)", @"Local"); tick(); tick(); assert(fakeUsersActive == 0);

    /* The Effects page (moved from Display, user 2026-11-17): anti-aliasing, sharpen, upscaler, texture filtering, edge
       smoothing, and Reset to defaults, which sets each back to the game's own (a choice TOTK_TAA made stays). */
    [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS];
    { NSArray *titles = @[@"Anti-aliasing", @"Sharpen (CAS)", @"Upscaler", @"Texture filtering", @"Edge smoothing (MetalFX Temporal)"];
      assert(settingsPanel.rows.count == 5);
      for (NSUInteger i = 0; i < 5; i++) assert([settingsPanel.rows[i].title isEqualToString:titles[i]]); }
    NSButton *resetEffects = settingsPanel.effectsButtons.firstObject;
    assert(resetEffects && !resetEffects.hidden && [resetEffects.title isEqualToString:@"Reset to defaults"] && settingsPanel.controllerTargets.count == 7 &&
           settingsPanel.controllerTargets[5] == resetEffects && settingsPanel.controllerTargets.lastObject == settingsPanel.homeButton);
    pick(@"Anti-aliasing", @"SMAA"); flip(@"Sharpen", YES); pick(@"Upscaler", @"Lanczos"); pick(@"Texture filtering", @"16×"); flip(@"Edge smoothing", YES);
    assert(dm_gfx_opt_get(GX_AA) == GX_AA_SMAA && dm_gfx_opt_get(GX_CAS) == 1 && dm_gfx_opt_get(GX_UP) == GX_UP_LANCZOS && gx_aniso() == 16 && taa_enabled());
    removedName[0] = 0; [resetEffects performClick:nil]; tick(); tick();
    assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_EFFECTS);   /* made again so the rows say what is in force */
    assert(dm_gfx_opt_get(GX_AA) == GX_AA_OFF && dm_gfx_opt_get(GX_CAS) == 0 && dm_gfx_opt_get(GX_UP) == GX_UP_METALFX && dm_gfx_opt_get(GX_TEX) == 0);
    shows(@"Anti-aliasing", @"Off"); shows(@"Upscaler", @"MetalFX"); shows(@"Texture filtering", @"Game default"); assert(!switched(@"Sharpen"));
    if (getenv("TOTK_TAA")) { assert(taa_enabled() && !removedName[0]); flip(@"Edge smoothing", NO); }
    else assert(!taa_enabled() && !strcmp(removedName, "graphics-taa.txt"));
    assert(!taa_enabled() && !switched(@"Edge smoothing"));

    /* 性能排行榜 and 截图分享 (shared board_tab.h, shot_tab.h): a run without the launcher's folder takes part in neither,
       and its switches cannot be turned on; the 截屏 button is the capture button's own request. */
    [settingsPanel selectPage:SETTINGS_PAGE_BOARD];
    { TOTKBoardPage *board = (TOTKBoardPage *)settingsPanel.pages[SETTINGS_PAGE_BOARD];
      assert([board isKindOfClass:TOTKBoardPage.class] && !board.hidden && !board.toggle.enabled && [board.state.stringValue isEqualToString:@"This run takes no part in the board"]); }
    [settingsPanel selectPage:SETTINGS_PAGE_SHOTS];
    { TOTKShotsPage *shots = (TOTKShotsPage *)settingsPanel.pages[SETTINGS_PAGE_SHOTS];
      assert([shots isKindOfClass:TOTKShotsPage.class] && !shots.hidden && !shots.toggle.enabled && [shots.state.stringValue isEqualToString:@"This run shares no screenshots"]);
      assert(shot_tab_take == screenshot_request && [shots.takeButton.title isEqualToString:@"Take screenshot"]); }
    assert([settings_home_url(SETTINGS_PAGE_BOARD).query containsString:@"game=odyssey"] && [settings_home_url(SETTINGS_PAGE_BOARD).query containsString:@"view=board"]);
    [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY];

    press(18); assert(!settingsOpen);

    /* Chinese labels also use Odyssey's safe choices. */
    setenv("TOTK_UI_LANG","zh",1); press(18); assert(settingsOpen);
    shows(@"输出分辨率",@"自动（跟随窗口）"); shows(@"手柄类型",@"自动（未接手柄）");
    fakePadDetected=GAMEPAD_TYPE_SWITCH; shows(@"手柄类型",@"自动（Switch）");
    pick(@"补帧",@"60+60 (120 Hz)"); assert(mfx_requested()==MFX_HALF);
    shows(@"震动强度",@"1×（默认）"); assert(switched(@"震动") && switched(@"体感瞄准"));

    [settingsPanel.timer invalidate];
    puts("pass: settings panel (key 1 / Esc, FPS graph, HUD, safe interpolation, render/output resolution, aspect, input, DSU, users, effects and their reset, board, screenshots, controller navigation, drawings/list, remapping/reset, screenshot key, Chinese)");
    return 0;
}}
