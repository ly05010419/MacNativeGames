/* Forked from games/totk's translucent glass Settings panel, trimmed to only the Display and Input
   settings that work in DAVE THE DIVER. Key 1 (or Cmd+,) opens and closes it; Esc and the close
   button close it. Every row applies immediately. */
#pragma once
#include <QuartzCore/QuartzCore.h>
#include "control_policy.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_present_policy.h"

extern void runtime_gamepad_type_set(int type);
extern void runtime_gamepad_background_set(int on);
extern void runtime_gamepad_detected_name(char *out, size_t cap);
extern void runtime_rumble_enabled_set(int on);
extern void runtime_motion_enabled_set(int on);

enum { TOTK_WINDOWED, TOTK_FULLSCREEN, TOTK_BORDERLESS };
static const unsigned displaySizes[][2] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
#define DISPLAY_SIZE_COUNT ((int)(sizeof displaySizes / sizeof displaySizes[0]))
static const unsigned nativeSizes[][2] = {{1920, 1080}, {2560, 1440}, {3840, 2160}};
#define NATIVE_SIZE_COUNT ((int)(sizeof nativeSizes / sizeof nativeSizes[0]))
static const int capChoices[] = {30, 60, 120, 0};
#define CAP_CHOICE_COUNT ((int)(sizeof capChoices / sizeof capChoices[0]))

static int displayResolution = 3;   /* always 1:1 with native render resolution */
static int displayNativeRes = 1;    /* 0=1080p, 1=2K, 2=4K */
static int displayMode = TOTK_WINDOWED;
static int controlVsync = 1;
static int controlCap = 60;
static int controlShowHud = 1;
static int controlGamepadType = 0;  /* 0=auto, 1=Xbox, 2=PlayStation, 3=Switch */
static int controlGamepadBg = 0;
static int controlRumble = 1;
static int controlMotion = 1;
static unsigned runningNativeW = 2560, runningNativeH = 1440;
static BOOL displayTransition, displayBorderless, controlsLoaded;
static NSRect displayWindowFrame;
static NSUserDefaults *displayDefaults;

static void display_apply_mode(void);
static void controls_apply(void);

static NSString *dave_display_suite(void) {
    const char *owner = getenv("TOTK_SLOT_OWNER");
    return owner && *owner && strcmp(owner, "user")
        ? @"org.macnativegames.dave.display.tests"
        : @"org.macnativegames.dave.display";
}

/* Called by game_patches.c before nnMain (before the window exists) to read the saved native resolution. */
int runtime_dave_saved_native_res(unsigned *w, unsigned *h) {
    @autoreleasepool {
        NSUserDefaults *d = [[NSUserDefaults alloc] initWithSuiteName:dave_display_suite()];
        NSNumber *n = [d objectForKey:@"nativeRes"];
        int idx = (n && n.integerValue >= 0 && n.integerValue < NATIVE_SIZE_COUNT) ? n.intValue : 1;
        *w = nativeSizes[idx][0];
        *h = nativeSizes[idx][1];
        return 1;
    }
}

void runtime_dave_note_native_res(unsigned w, unsigned h) {
    runningNativeW = w;
    runningNativeH = h;
    for (int i = 0; i < DISPLAY_SIZE_COUNT; i++) {
        if (displaySizes[i][0] == w && displaySizes[i][1] == h) { displayResolution = i; break; }
    }
}

static void display_save(void) {
    [displayDefaults setInteger:displayNativeRes forKey:@"nativeRes"];
    [displayDefaults setInteger:displayMode forKey:@"mode"];
    [displayDefaults setBool:controlVsync forKey:@"vsync"];
    [displayDefaults setInteger:controlCap forKey:@"nativeFrameCap"];
    [displayDefaults setBool:controlShowHud forKey:@"showHud"];
    [displayDefaults setInteger:controlGamepadType forKey:@"gamepadType"];
    [displayDefaults setBool:controlGamepadBg forKey:@"gamepadBackground"];
    [displayDefaults setBool:controlRumble forKey:@"rumble"];
    [displayDefaults setBool:controlMotion forKey:@"motion"];
}

static void display_load(void) {
    displayDefaults = [[NSUserDefaults alloc] initWithSuiteName:dave_display_suite()];
    NSNumber *nr = [displayDefaults objectForKey:@"nativeRes"];
    NSNumber *m = [displayDefaults objectForKey:@"mode"];
    NSNumber *gt = [displayDefaults objectForKey:@"gamepadType"];
    displayNativeRes = (nr && nr.integerValue >= 0 && nr.integerValue < NATIVE_SIZE_COUNT) ? nr.intValue : displayNativeRes;
    displayResolution = displayNativeRes + 2;   /* 1:1 with native render resolution */
    displayMode = (m && m.integerValue >= 0 && m.integerValue <= 2) ? m.intValue : 0;
    controlVsync = [displayDefaults objectForKey:@"vsync"] ? [displayDefaults boolForKey:@"vsync"] : 1;
    controlCap = [displayDefaults objectForKey:@"nativeFrameCap"] ? (int)[displayDefaults integerForKey:@"nativeFrameCap"] : 60;
    if (controlCap != 0 && (controlCap < 15 || controlCap > 240)) controlCap = 60;
    controlShowHud = [displayDefaults objectForKey:@"showHud"] ? [displayDefaults boolForKey:@"showHud"] : 1;
    controlGamepadType = (gt && gt.integerValue >= 0 && gt.integerValue <= 3) ? gt.intValue : 0;
    controlGamepadBg = [displayDefaults objectForKey:@"gamepadBackground"] ? [displayDefaults boolForKey:@"gamepadBackground"] : 0;
    controlRumble = [displayDefaults objectForKey:@"rumble"] ? [displayDefaults boolForKey:@"rumble"] : 1;
    controlMotion = [displayDefaults objectForKey:@"motion"] ? [displayDefaults boolForKey:@"motion"] : 1;
    controlsLoaded = YES;
}

static void display_presentation(void) {
    if (displayTransition || (window.styleMask & NSWindowStyleMaskFullScreen)) return;
    NSApp.presentationOptions = displayBorderless && NSApp.active
        ? (NSApplicationPresentationAutoHideDock | NSApplicationPresentationAutoHideMenuBar)
        : NSApplicationPresentationDefault;
}

static void display_restore_window(void) {
    if (!displayBorderless) return;
    displayBorderless = NO;
    window.styleMask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    window.level = NSNormalWindowLevel;
    display_presentation();
    if (!NSIsEmptyRect(displayWindowFrame)) [window setFrame:displayWindowFrame display:YES];
}

static void display_apply_mode(void) {
    if (displayTransition) return;
    BOOL full = (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
    if (full) {
        if (displayMode != TOTK_FULLSCREEN) { displayTransition = YES; [window toggleFullScreen:nil]; }
        return;
    }
    if (displayMode == TOTK_FULLSCREEN) {
        display_restore_window();
        displayTransition = YES;
        [window toggleFullScreen:nil];
        return;
    }
    if (displayMode == TOTK_BORDERLESS) {
        NSScreen *screen = window.screen ?: NSScreen.mainScreen;
        if (!screen) return;
        if (!displayBorderless) {
            displayWindowFrame = window.frame;
            displayBorderless = YES;
            window.styleMask = NSWindowStyleMaskBorderless;
        }
        if (!NSEqualRects(window.frame, screen.frame)) [window setFrame:screen.frame display:YES];
    } else {
        display_restore_window();
    }
    display_presentation();
    front_sync_drawable();
}

static void dave_sync_hud_visibility(void) {
    if (shortcutHelp) shortcutHelp.hidden = !controlShowHud;
}

static void controls_apply(void) {
    if (!controlsLoaded) display_load();
    nvn_control_pacing(controlVsync, controlCap);
    runtime_gamepad_type_set(controlGamepadType);
    runtime_gamepad_background_set(controlGamepadBg);
    runtime_rumble_enabled_set(controlRumble);
    runtime_motion_enabled_set(controlMotion);
    dave_sync_hud_visibility();
    if (window && metalLayer) {
        front_sync_drawable();
        display_apply_mode();
    }
}

void runtime_controls_prepare(void) {
    @autoreleasepool {
        if (!controlsLoaded) display_load();
        controls_apply();
    }
}

/* ---------- Translucent glass Settings panel (Display + Input tabs, forked from TotK) ---------- */

@interface DaveRowBand : NSView
@end
@implementation DaveRowBand
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.wantsLayer = YES;
        self.layer.cornerRadius = 9;
        self.layer.backgroundColor = [NSColor colorWithCalibratedWhite:1 alpha:0.06].CGColor;
    }
    return self;
}
@end

@interface DaveSettingsPanel : NSView
@property(strong) NSSegmentedControl *tabControl;
@property(strong) NSView *displayPage, *inputPage;
@property(strong) NSPopUpButton *nativeResPop, *modePop, *capPop, *gamepadTypePop;
@property(strong) NSSwitch *vsyncSwitch, *hudSwitch, *gamepadBgSwitch, *rumbleSwitch, *motionSwitch;
@property(strong) NSTextField *noteLabel;
- (void)positionInWindow;
- (void)refresh;
- (void)toggle:(id)sender;
- (void)closePanel:(id)sender;
@end

static DaveSettingsPanel *daveSettingsPanel;

static int dave_cap_index(int cap) {
    for (int i = 0; i < CAP_CHOICE_COUNT; i++) if (capChoices[i] == cap) return i;
    return 0;
}

static NSString *dave_pad_auto_title(void) {
    char name[96] = "";
    runtime_gamepad_detected_name(name, sizeof name);
    if (name[0]) return [NSString stringWithFormat:@(TOTK_UI("自动（%s）", "Auto (%s)")), name];
    return @(TOTK_UI("自动（未连接手柄）", "Auto (no controller)"));
}

@implementation DaveSettingsPanel

- (instancetype)init {
    const CGFloat W = 520, rowH = 38, gap = 8, top = 92, bottom = 50;
    const int nrows = 5;   /* max rows across tabs */
    const CGFloat bodyH = nrows * rowH + (nrows - 1) * gap;
    const CGFloat H = top + bodyH + bottom;
    if (!(self = [super initWithFrame:NSMakeRect(0, 0, W, H)])) return nil;
    self.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    self.wantsLayer = YES;
    self.layer.cornerRadius = 16;
    self.layer.shadowColor = NSColor.blackColor.CGColor;
    self.layer.shadowOpacity = 0.42;
    self.layer.shadowRadius = 28;
    self.layer.shadowOffset = NSMakeSize(0, -14);
    CGPathRef outline = CGPathCreateWithRoundedRect(CGRectMake(0, 0, W, H), 16, 16, NULL);
    self.layer.shadowPath = outline;
    CGPathRelease(outline);

    NSVisualEffectView *glass = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0, 0, W, H)];
    glass.blendingMode = NSVisualEffectBlendingModeWithinWindow;
    glass.state = NSVisualEffectStateActive;
    glass.material = NSVisualEffectMaterialHUDWindow;
    glass.wantsLayer = YES;
    glass.layer.cornerRadius = 16;
    glass.layer.masksToBounds = YES;
    glass.layer.borderWidth = 1;
    glass.layer.borderColor = [NSColor colorWithCalibratedWhite:1 alpha:0.16].CGColor;
    NSView *tint = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, W, H)];
    tint.wantsLayer = YES;
    tint.layer.backgroundColor = [NSColor colorWithCalibratedRed:0.08 green:0.13 blue:0.17 alpha:0.68].CGColor;
    [glass addSubview:tint];
    [self addSubview:glass];
    self.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin;

    NSTextField *title = [NSTextField labelWithString:@(TOTK_UI("设置", "Settings"))];
    title.font = [NSFont systemFontOfSize:17 weight:NSFontWeightSemibold];
    title.textColor = NSColor.whiteColor;
    title.frame = NSMakeRect(18, H - 38, 260, 24);
    [self addSubview:title];

    NSButton *close = [NSButton buttonWithTitle:@"✕" target:self action:@selector(closePanel:)];
    close.bordered = NO;
    close.refusesFirstResponder = YES;
    close.font = [NSFont systemFontOfSize:15 weight:NSFontWeightBold];
    close.contentTintColor = NSColor.whiteColor;
    close.frame = NSMakeRect(W - 40, H - 40, 28, 28);
    [self addSubview:close];

    self.tabControl = [NSSegmentedControl segmentedControlWithLabels:@[@(TOTK_UI("画面", "Display")), @(TOTK_UI("输入", "Input"))]
                                                        trackingMode:NSSegmentSwitchTrackingSelectOne
                                                              target:self
                                                              action:@selector(onTabChanged:)];
    self.tabControl.selectedSegment = 0;
    self.tabControl.refusesFirstResponder = YES;
    self.tabControl.frame = NSMakeRect(14, H - 78, W - 28, 28);
    [self.tabControl setWidth:(W - 32) / 2.0 forSegment:0];
    [self.tabControl setWidth:(W - 32) / 2.0 forSegment:1];
    [self addSubview:self.tabControl];

    self.displayPage = [[NSView alloc] initWithFrame:NSMakeRect(0, bottom, W, bodyH)];
    self.inputPage = [[NSView alloc] initWithFrame:NSMakeRect(0, bottom, W, bodyH)];
    self.inputPage.hidden = YES;
    [self addSubview:self.displayPage];
    [self addSubview:self.inputPage];

    CGFloat rw = W - 28, popW = 228;
    NSView *(^makeRow)(NSView *, int, NSString *) = ^NSView *(NSView *page, int idx, NSString *labelText) {
        CGFloat y = bodyH - (idx + 1) * rowH - idx * gap;
        DaveRowBand *band = [[DaveRowBand alloc] initWithFrame:NSMakeRect(14, y, rw, rowH)];
        NSTextField *lbl = [NSTextField labelWithString:labelText];
        lbl.font = [NSFont systemFontOfSize:13 weight:NSFontWeightMedium];
        lbl.textColor = [NSColor colorWithCalibratedWhite:0.93 alpha:1];
        lbl.frame = NSMakeRect(12, floor((rowH - 18) / 2), rw - popW - 24, 18);
        [band addSubview:lbl];
        [page addSubview:band];
        return band;
    };
    NSPopUpButton *(^makePop)(NSView *, NSArray<NSString *> *, SEL) = ^NSPopUpButton *(NSView *band, NSArray<NSString *> *items, SEL act) {
        NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(rw - popW - 8, floor((rowH - 26) / 2), popW, 26) pullsDown:NO];
        [p addItemsWithTitles:items];
        p.refusesFirstResponder = YES;
        p.target = self;
        p.action = act;
        [band addSubview:p];
        return p;
    };
    NSSwitch *(^makeSwitch)(NSView *, SEL) = ^NSSwitch *(NSView *band, SEL act) {
        NSSwitch *s = [NSSwitch new];
        [s sizeToFit];
        s.frame = NSMakeRect(rw - 12 - s.frame.size.width, floor((rowH - s.frame.size.height) / 2), s.frame.size.width, s.frame.size.height);
        s.refusesFirstResponder = YES;
        s.target = self;
        s.action = act;
        [band addSubview:s];
        return s;
    };

    /* Page 0: Display */
    self.nativeResPop = makePop(makeRow(self.displayPage, 0, @(TOTK_UI("原生渲染分辨率", "Native render resolution"))),
                                @[@"1920 × 1080 (1080p)", @"2560 × 1440 (2K)", @"3840 × 2160 (4K)"],
                                @selector(onNativeRes:));
    self.modePop = makePop(makeRow(self.displayPage, 1, @(TOTK_UI("窗口模式", "Window mode"))),
                           @[@(TOTK_UI("窗口", "Windowed")), @(TOTK_UI("全屏（独立空间）", "Full screen")), @(TOTK_UI("无边框窗口", "Borderless"))],
                           @selector(onMode:));
    self.vsyncSwitch = makeSwitch(makeRow(self.displayPage, 2, @(TOTK_UI("垂直同步", "Vertical sync"))), @selector(onVsync:));
    self.capPop = makePop(makeRow(self.displayPage, 3, @(TOTK_UI("帧率上限", "Frame rate limit"))),
                          @[@"30 FPS", @"60 FPS", @"120 FPS", @(TOTK_UI("不限", "Unlimited"))],
                          @selector(onCap:));
    self.hudSwitch = makeSwitch(makeRow(self.displayPage, 4, @(TOTK_UI("性能监控浮层 (FPS / GPU)", "Performance HUD (FPS / GPU)"))), @selector(onHud:));

    /* Page 1: Input */
    self.gamepadTypePop = makePop(makeRow(self.inputPage, 0, @(TOTK_UI("手柄类型", "Controller type"))),
                                  @[dave_pad_auto_title(),
                                    @(TOTK_UI("Xbox（按 A/B/X/Y 字母）", "Xbox (A/B/X/Y labels)")),
                                    @(TOTK_UI("PlayStation（按位置）", "PlayStation (by position)")),
                                    @(TOTK_UI("Switch（按 Switch 位置）", "Switch (Switch layout)"))],
                                  @selector(onGamepadType:));
    self.gamepadBgSwitch = makeSwitch(makeRow(self.inputPage, 1, @(TOTK_UI("后台手柄输入", "Controller input in background"))), @selector(onGamepadBg:));
    self.rumbleSwitch = makeSwitch(makeRow(self.inputPage, 2, @(TOTK_UI("手柄震动", "Controller rumble"))), @selector(onRumble:));
    self.motionSwitch = makeSwitch(makeRow(self.inputPage, 3, @(TOTK_UI("陀螺仪 / 体感", "Gyro / motion"))), @selector(onMotion:));

    NSTextField *ver = [NSTextField labelWithString:[NSString stringWithFormat:@"%@  %s", @(GAME_NAME), TOTK_GAME_VERSION]];
    ver.font = [NSFont systemFontOfSize:11];
    ver.textColor = [NSColor colorWithCalibratedWhite:0.62 alpha:1];
    ver.frame = NSMakeRect(18, 16, 220, 16);
    [self addSubview:ver];

    self.noteLabel = [NSTextField labelWithString:@(TOTK_UI("按 1 或 Esc 关闭", "Press 1 or Esc to close"))];
    self.noteLabel.font = [NSFont systemFontOfSize:11];
    self.noteLabel.textColor = [NSColor colorWithCalibratedWhite:0.68 alpha:1];
    self.noteLabel.alignment = NSTextAlignmentRight;
    self.noteLabel.frame = NSMakeRect(220, 16, W - 238, 16);
    [self addSubview:self.noteLabel];

    self.hidden = YES;
    return self;
}

- (void)positionInWindow {
    if (!self.superview) return;
    NSRect b = self.superview.bounds;
    self.frame = NSMakeRect(floor((b.size.width - self.frame.size.width) / 2),
                            floor((b.size.height - self.frame.size.height) / 2),
                            self.frame.size.width, self.frame.size.height);
}

- (void)refresh {
    [self.nativeResPop selectItemAtIndex:displayNativeRes];
    [self.modePop selectItemAtIndex:displayMode];
    self.vsyncSwitch.state = controlVsync ? NSControlStateValueOn : NSControlStateValueOff;
    [self.capPop selectItemAtIndex:dave_cap_index(controlCap)];
    self.hudSwitch.state = controlShowHud ? NSControlStateValueOn : NSControlStateValueOff;
    [self.gamepadTypePop itemAtIndex:0].title = dave_pad_auto_title();
    [self.gamepadTypePop selectItemAtIndex:controlGamepadType];
    self.gamepadBgSwitch.state = controlGamepadBg ? NSControlStateValueOn : NSControlStateValueOff;
    self.rumbleSwitch.state = controlRumble ? NSControlStateValueOn : NSControlStateValueOff;
    self.motionSwitch.state = controlMotion ? NSControlStateValueOn : NSControlStateValueOff;

    unsigned wantW = nativeSizes[displayNativeRes][0], wantH = nativeSizes[displayNativeRes][1];
    if (wantW != runningNativeW || wantH != runningNativeH) {
        self.noteLabel.stringValue = @(TOTK_UI("分辨率改动将在下次启动时生效", "Resolution takes effect on next launch"));
        self.noteLabel.textColor = [NSColor colorWithCalibratedRed:1.0 green:0.85 blue:0.35 alpha:1];
    } else {
        self.noteLabel.stringValue = @(TOTK_UI("按 1 或 Esc 关闭", "Press 1 or Esc to close"));
        self.noteLabel.textColor = [NSColor colorWithCalibratedWhite:0.68 alpha:1];
    }
}

- (void)onTabChanged:(id)sender {
    (void)sender;
    BOOL isInput = self.tabControl.selectedSegment == 1;
    self.displayPage.hidden = isInput;
    self.inputPage.hidden = !isInput;
    [self refresh];
}

- (void)onNativeRes:(id)sender {
    (void)sender;
    displayNativeRes = (int)self.nativeResPop.indexOfSelectedItem;
    display_save();
    [self refresh];
}

- (void)onMode:(id)sender {
    (void)sender;
    displayMode = (int)self.modePop.indexOfSelectedItem;
    display_save();
    controls_apply();
}

- (void)onVsync:(id)sender {
    (void)sender;
    controlVsync = self.vsyncSwitch.state == NSControlStateValueOn ? 1 : 0;
    display_save();
    controls_apply();
}

- (void)onCap:(id)sender {
    (void)sender;
    int idx = (int)self.capPop.indexOfSelectedItem;
    controlCap = (idx >= 0 && idx < CAP_CHOICE_COUNT) ? capChoices[idx] : 0;
    display_save();
    controls_apply();
}

- (void)onHud:(id)sender {
    (void)sender;
    controlShowHud = self.hudSwitch.state == NSControlStateValueOn ? 1 : 0;
    display_save();
    dave_sync_hud_visibility();
}

- (void)onGamepadType:(id)sender {
    (void)sender;
    controlGamepadType = (int)self.gamepadTypePop.indexOfSelectedItem;
    display_save();
    runtime_gamepad_type_set(controlGamepadType);
}

- (void)onGamepadBg:(id)sender {
    (void)sender;
    controlGamepadBg = self.gamepadBgSwitch.state == NSControlStateValueOn ? 1 : 0;
    display_save();
    runtime_gamepad_background_set(controlGamepadBg);
}

- (void)onRumble:(id)sender {
    (void)sender;
    controlRumble = self.rumbleSwitch.state == NSControlStateValueOn ? 1 : 0;
    display_save();
    runtime_rumble_enabled_set(controlRumble);
}

- (void)onMotion:(id)sender {
    (void)sender;
    controlMotion = self.motionSwitch.state == NSControlStateValueOn ? 1 : 0;
    display_save();
    runtime_motion_enabled_set(controlMotion);
}

- (void)toggle:(id)sender {
    (void)sender;
    if (self.hidden) {
        [self positionInWindow];
        [self refresh];
        runtime_input_clear();
        self.hidden = NO;
    } else {
        [self closePanel:nil];
    }
}

- (void)closePanel:(id)sender {
    (void)sender;
    runtime_input_clear();   // a focused settings control may have consumed the matching key-up
    self.hidden = YES;
}

@end

static BOOL dave_settings_open(void) {
    return daveSettingsPanel && !daveSettingsPanel.hidden;
}

static void dave_settings_toggle(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (daveSettingsPanel) [daveSettingsPanel toggle:nil];
    });
}

int runtime_controls_active(void) { return controlsLoaded; }

int runtime_controls_handle_key(unsigned code, unsigned modifiers) {
    if (!controlsLoaded) return 0;
    if (dave_settings_open()) {
        if ((code == 18 && modifiers == 0) || code == 53) {   /* 1 or Esc closes */
            dispatch_async(dispatch_get_main_queue(), ^{ [daveSettingsPanel closePanel:nil]; });
        }
        return 1;   /* swallow all keys while the settings panel is open */
    }
    if (code == 18 && modifiers == 0) {   /* key 1 opens */
        dave_settings_toggle();
        return 1;
    }
    return 0;
}

void runtime_front_control_test(const char *command) {
    if (!strncmp(command, "status", 6)) {
        dispatch_async(dispatch_get_main_queue(), ^{
            fprintf(stderr, "[controls-status] frame=%llu native=%ux%u output=%.0fx%.0f vsync=%d cap=%d hud=%d pad=%d\n",
                    (unsigned long long)dm_nvn_frame_count(), runningNativeW, runningNativeH,
                    metalLayer.drawableSize.width, metalLayer.drawableSize.height,
                    controlVsync, controlCap, controlShowHud, controlGamepadType);
        });
        return;
    }
    unsigned w, h; int q, s, cap, fi;
    if (sscanf(command, "%u %u %d %d %d %d", &w, &h, &q, &s, &cap, &fi) != 6 || cap < 0 || cap > 240) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        for (unsigned i = 0; i < (unsigned)DISPLAY_SIZE_COUNT; i++) {
            if (displaySizes[i][0] == w && displaySizes[i][1] == h) {
                displayResolution = (int)i;
                controlVsync = !!s;
                controlCap = cap;
                controls_apply();
                return;
            }
        }
    });
}
