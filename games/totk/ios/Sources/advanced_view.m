#import "advanced_view.h"
#import <GameController/GameController.h>
#include "picture_settings.h"
#include "port_features.h"
#include "totk_ui_lang.h"
#include "fps_overlay.h"   /* the overlay modes (shared), as the Mac panel's "性能信息" row */
#ifdef GAME_OOT
#import <AVFAudio/AVFAudio.h>
#include "settings_map.h"
extern int runtime_ios_screen_max_hz(void);
#endif

static NSString *T(NSString *z, NSString *e) { return totk_ui_zh() ? z : e; }
#ifndef GAME_OOT
static const unsigned SCENE_WIDTHS[] = {0, 1920, 1600, 1280, 960, 800, 640};   /* 0: automatic */
#endif
static const int HUD_MODES[] = {HUD_MODE_OFF, HUD_MODE_BARE, HUD_MODE_MINIMAL, HUD_MODE_ALL, HUD_MODE_FULL};
static NSString *hud_title(int mode) {
    switch (mode) {
    case HUD_MODE_OFF: return T(@"关", @"Off");
    case HUD_MODE_BARE: return T(@"极简 FPS", @"Bare FPS");
    case HUD_MODE_MINIMAL: return T(@"FPS 与游玩时间", @"FPS + playtime");
    case HUD_MODE_FULL: return T(@"FPS 和帧调试信息", @"FPS and frame debug info");
    default: return T(@"全部", @"All");
    }
}

/* The controller's focus moved to v: bring it into view inside the screen's scroll view (an iPhone in landscape shows
   a few rows only; after PR #2287). */
static void scroll_to(UIView *v) {
    UIView *s = v.superview;
    while (s && ![s isKindOfClass:UIScrollView.class]) s = s.superview;
    if (s) [(UIScrollView *)s scrollRectToVisible:[v convertRect:CGRectInset(v.bounds, 0, -24) toView:s] animated:YES];
}
#ifndef GAME_OOT
static const unsigned SCENE_COUNT = sizeof SCENE_WIDTHS / sizeof *SCENE_WIDTHS;
#else
static const char *const OOT_RENDERS[] = {"480", "720", "1080", "1440"};
static const unsigned OOT_RENDER_COUNT = sizeof OOT_RENDERS / sizeof *OOT_RENDERS;
static unsigned oot_render_width(unsigned h) {
    return h == 480 ? 854 : h == 720 ? 1280 : h == 1080 ? 1920 : 2560;
}
static NSString *oot_render_title(NSString *v) {
    if ([v isEqualToString:@"720"]) return @"720p (1280×720)";
    if ([v isEqualToString:@"1080"]) return @"1080p (1920×1080)";
    if ([v isEqualToString:@"1440"]) return @"1440p (2560×1440)";
    return @"480p (854×480)";
}
static NSString *oot_upscale_title(NSString *v) {
    if ([v isEqualToString:@"720"]) return @"720p (1280×720)";
    if ([v isEqualToString:@"1080"]) return @"1080p (1920×1080)";
    if ([v isEqualToString:@"1440"]) return @"1440p (2560×1440)";
    return T(@"关（原生）", @"Off (native)");
}
#endif

@implementation TOTKAdvancedView {
    void (^_onBack)(void), (^_onStart)(void);
#ifndef GAME_OOT
    pp_picture _pic;
    pp_metalfx _mfx;
    UILabel *_profileLabel;
    UISegmentedControl *_mode, *_fps, *_aspect;
    UIButton *_scene, *_metalfx;
    UISwitch *_taa;
#else
    UISegmentedControl *_ootMode, *_ootAspect, *_ootFps, *_ootMic;
    UIButton *_ootRender, *_ootUpscale;
    NSString *_ootRenderVal, *_ootUpscaleVal, *_ootFpsVal, *_ootMicVal;
    NSArray<NSString *> *_ootFpsValues;
    BOOL _ootDocked, _ootAspect169;
#endif
    UIButton *_hud, *_play;
    NSMutableDictionary<NSValue *, UILabel *> *_effects;   // control -> the line under it
    NSArray<UIView *> *_controls;   // the controller's focus, top to bottom; Play last
    NSInteger _row;
    NSTimer *_poll;
    BOOL _held;
}

- (instancetype)initWithFrame:(CGRect)frame onBack:(void (^)(void))onBack onStart:(void (^)(void))onStart {
    if (!(self = [super initWithFrame:frame])) return nil;
    _onBack = [onBack copy]; _onStart = [onStart copy];
#ifndef GAME_OOT
    _pic = totk_current_picture(NULL, &_mfx);
#else
    {
        NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
        NSString *savedPick = [d stringForKey:@"OOT_RESOLUTION"];
        NSString *syncedPick = [d stringForKey:@"OOT_RESOLUTION_SYNCED"];
        NSString *savedRender = [d stringForKey:@"OOT_RENDER_RES"];
        NSString *savedUpscale = [d stringForKey:@"OOT_UPSCALE_TO"];
        BOOL paneChanged = savedPick.length && syncedPick.length && ![savedPick isEqualToString:syncedPick];
        const char *r = NULL, *u = NULL;
        if (!paneChanged && (savedRender.length || savedUpscale.length)) {
            r = savedRender.UTF8String;
            u = savedUpscale.UTF8String;
        } else {
            NSString *pick = savedPick ?: @"0";
            if (!oot_ios_legacy_resolution_to_decoupled(pick.UTF8String, &r, &u))
                oot_ios_legacy_resolution_to_decoupled("0", &r, &u);
        }
        oot_ios_picture_env env;
        oot_ios_picture_env_build(r, u, 0, 0, &env);
        _ootRenderVal = [NSString stringWithFormat:@"%u", env.render_h];
        _ootUpscaleVal = @(oot_ios_upscale_clamp(_ootRenderVal.UTF8String, u));
        _ootDocked = [[d stringForKey:@"OOT_OPERATION_MODE"] isEqualToString:@"docked"];
        _ootAspect169 = [d boolForKey:@"OOT_ASPECT_169"];
        BOOL proMotion = runtime_ios_screen_max_hz() >= 120;
        _ootFpsValues = proMotion ? @[@"30", @"40", @"60", @"120"] : @[@"30", @"60"];
        NSString *savedFps = [d stringForKey:@"TOTK_PHONE_FPS"] ?: @"60";
        oot_ios_frame_env fenv;
        if (!oot_ios_frame_env_build(savedFps.UTF8String, proMotion ? 120 : 60, &fenv))
            oot_ios_frame_env_build("60", proMotion ? 120 : 60, &fenv);
        _ootFpsVal = [NSString stringWithFormat:@"%d", fenv.effective_fps];
        _ootMicVal = @(oot_ios_mic_env_value([d stringForKey:@"OOT_MIC"].UTF8String));
    }
#endif
    _held = YES;   // the press that opened this screen is still down: wait for every button to be let go first
    _effects = [NSMutableDictionary dictionary];
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.backgroundColor = [UIColor colorWithRed:0.06 green:0.07 blue:0.10 alpha:1];

    UIButtonConfiguration *bc = [UIButtonConfiguration plainButtonConfiguration];
    bc.title = T(@"‹ 返回", @"‹ Back"); bc.baseForegroundColor = [UIColor colorWithRed:0.45 green:0.75 blue:1.0 alpha:1];
    __weak TOTKAdvancedView *me = self;   // the buttons' actions must not keep this view alive (after PR #2287)
    UIButton *back = [UIButton buttonWithConfiguration:bc primaryAction:[UIAction actionWithHandler:^(UIAction *a) { (void)a; [me back]; }]];
    UILabel *title = [UILabel new];
    title.text = T(@"进阶", @"Advanced"); title.font = [UIFont systemFontOfSize:22 weight:UIFontWeightBold]; title.textColor = UIColor.whiteColor;
#ifndef GAME_OOT
    _profileLabel = [UILabel new];
    _profileLabel.font = [UIFont systemFontOfSize:14]; _profileLabel.textColor = [UIColor colorWithWhite:0.7 alpha:1];
    UIStackView *bar = [[UIStackView alloc] initWithArrangedSubviews:@[back, title, _profileLabel]];
#else
    UIView *spacer = [UIView new];
    UIStackView *bar = [[UIStackView alloc] initWithArrangedSubviews:@[back, title, spacer]];
#endif
    bar.distribution = UIStackViewDistributionEqualCentering; bar.alignment = UIStackViewAlignmentCenter;

    NSMutableArray<UIView *> *rows = [NSMutableArray arrayWithObject:bar];
    NSMutableArray<UIView *> *controls = [NSMutableArray array];
#ifndef GAME_OOT
    _mode = [self segments:@[T(@"掌机 720p", @"Handheld 720p"), T(@"底座 1080p", @"Docked 1080p")] action:@selector(modeChanged)];
    _scene = [self menuButton];
    _metalfx = [self menuButton];
    _taa = [UISwitch new]; [_taa addTarget:self action:@selector(taaChanged) forControlEvents:UIControlEventValueChanged];
    _fps = [self segments:@[@"30 fps", @"60 fps"] action:@selector(fpsChanged)];
    [self add:T(@"模式", @"Mode") control:_mode rows:rows controls:controls];
#if !SHELL_PORT   // a port draws its own scene and has no edge smoothing of ours (port_features.h)
    [self add:T(@"场景", @"Scene") control:_scene rows:rows controls:controls];
#endif
    [self add:@"MetalFX" control:_metalfx rows:rows controls:controls];
#if !SHELL_PORT
    [self add:T(@"边缘平滑", @"Edge smoothing") control:_taa rows:rows controls:controls];
#endif
#if SHELL_FPS_CHOICE   // Super Mario Odyssey runs at its own 60
    [self add:T(@"帧率", @"Frame rate") control:_fps rows:rows controls:controls];
#endif
#if !defined(GAME_BOTW) && !SHELL_PORT   // Breath of the Wild's aspect key means ultrawide (a separate change); the ports have none
    _aspect = [self segments:@[T(@"填满", @"Fill"), @"16:9"] action:@selector(aspectChanged)];
    [self add:T(@"画面比例", @"Aspect ratio") control:_aspect rows:rows controls:controls];
#endif
#else
    _ootMode = [self segments:@[T(@"掌机", @"Handheld"), T(@"底座", @"Docked")] action:@selector(ootModeChanged)];
    _ootRender = [self menuButton];
    _ootUpscale = [self menuButton];
    _ootAspect = [self segments:@[T(@"填满", @"Fill"), @"16:9"] action:@selector(ootAspectChanged)];
    NSArray<NSString *> *fpsTitles = _ootFpsValues.count > 2
        ? @[@"30 fps", @"40 fps", @"60 fps", @"120 fps"]
        : @[@"30 fps", @"60 fps"];
    _ootFps = [self segments:fpsTitles action:@selector(ootFpsChanged)];
    _ootFps.apportionsSegmentWidthsByContent = YES;
    _ootMic = [self segments:@[T(@"关", @"Off"), T(@"内置曲目", @"Songs"), T(@"麦克风", @"Mic")] action:@selector(ootMicChanged)];
    _ootMic.apportionsSegmentWidthsByContent = YES;
    [self add:T(@"模式", @"Mode") control:_ootMode rows:rows controls:controls];
    [self add:T(@"渲染分辨率", @"Render resolution") control:_ootRender rows:rows controls:controls];
    [self add:T(@"放大到 (MetalFX)", @"Upscale to (MetalFX)") control:_ootUpscale rows:rows controls:controls];
    [self add:T(@"画面比例", @"Aspect ratio") control:_ootAspect rows:rows controls:controls];
    [self add:T(@"帧率", @"Frame rate") control:_ootFps rows:rows controls:controls];
    [self add:T(@"陶笛麦克风", @"Ocarina mic") control:_ootMic rows:rows controls:controls];
#endif

    /* The overlay (user 2026-11-20: "进阶 可以选 fps格式 比如 关闭"): the Mac panel's five choices, saved where the Settings
       pane keeps them (TOTK_HUD_MODE, which the app hands over at start; fps_overlay.c) and in force at once. */
    _hud = [self menuButton];
    [self add:T(@"性能信息", @"Overlay") control:_hud rows:rows controls:controls];
    UIButtonConfiguration *pc = [UIButtonConfiguration filledButtonConfiguration];
    pc.title = T(@"开始游戏", @"Play"); pc.image = [UIImage systemImageNamed:@"play.fill"]; pc.imagePadding = 8;
    pc.baseBackgroundColor = [UIColor colorWithRed:0.10 green:0.63 blue:1.0 alpha:1]; pc.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
    pc.contentInsets = NSDirectionalEdgeInsetsMake(14, 40, 14, 40);
    _play = [UIButton buttonWithConfiguration:pc primaryAction:[UIAction actionWithHandler:^(UIAction *a) { (void)a; [me play]; }]];
    [rows addObject:_play]; [controls addObject:_play];
    _controls = controls; _row = (NSInteger)controls.count - 1;

    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:rows];
    stack.axis = UILayoutConstraintAxisVertical; stack.alignment = UIStackViewAlignmentFill; stack.spacing = 14;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    UIScrollView *scroll = [UIScrollView new];   // an iPhone in landscape has room for a few rows only
    scroll.translatesAutoresizingMaskIntoConstraints = NO; scroll.alwaysBounceVertical = YES;
    [scroll addSubview:stack]; [self addSubview:scroll];
    UILayoutGuide *safe = self.safeAreaLayoutGuide, *content = scroll.contentLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [scroll.topAnchor constraintEqualToAnchor:safe.topAnchor], [scroll.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor],
        [scroll.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor], [scroll.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor],
        [stack.topAnchor constraintEqualToAnchor:content.topAnchor constant:20], [stack.bottomAnchor constraintEqualToAnchor:content.bottomAnchor constant:-20],
        [stack.centerXAnchor constraintEqualToAnchor:scroll.centerXAnchor],
        [stack.widthAnchor constraintEqualToConstant:MIN(560, frame.size.width - 48)]]];
    [self show];
    [self focus];
    __weak TOTKAdvancedView *weak = self;
    _poll = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) { (void)t; [weak pollController]; }];
    return self;
}

- (UISegmentedControl *)segments:(NSArray *)items action:(SEL)action {
    UISegmentedControl *s = [[UISegmentedControl alloc] initWithItems:items];
    s.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [s addTarget:self action:action forControlEvents:UIControlEventValueChanged];
    return s;
}
- (UIButton *)menuButton {
    UIButtonConfiguration *c = [UIButtonConfiguration grayButtonConfiguration];
    c.image = [UIImage systemImageNamed:@"chevron.up.chevron.down"]; c.imagePlacement = NSDirectionalRectEdgeTrailing; c.imagePadding = 6;
    UIButton *b = [UIButton buttonWithConfiguration:c primaryAction:nil];
    b.showsMenuAsPrimaryAction = YES; b.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    return b;
}
/* A row: its label and control, then the line saying what the choice does. */
- (void)add:(NSString *)label control:(UIView *)control rows:(NSMutableArray *)rows controls:(NSMutableArray *)controls {
    UILabel *l = [UILabel new];
    l.text = label; l.font = [UIFont systemFontOfSize:17 weight:UIFontWeightMedium]; l.textColor = [UIColor colorWithWhite:0.9 alpha:1];
    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[l, control]];
    row.distribution = UIStackViewDistributionEqualSpacing; row.alignment = UIStackViewAlignmentCenter;
    UILabel *effect = [UILabel new];
    effect.font = [UIFont systemFontOfSize:13]; effect.textColor = [UIColor colorWithWhite:0.6 alpha:1]; effect.numberOfLines = 0;
    _effects[[NSValue valueWithNonretainedObject:control]] = effect;
    control.accessibilityLabel = label;   // VoiceOver: the row's name on the control, its effect line as the hint (effect:)
    [rows addObjectsFromArray:@[row, effect]]; [controls addObject:control];
}
- (void)effect:(UIView *)control text:(NSString *)text { _effects[[NSValue valueWithNonretainedObject:control]].text = text; control.accessibilityHint = text; }

#ifndef GAME_OOT
static NSString *scene_title(unsigned w) {
    return w ? [NSString stringWithFormat:@"%u×%u", w, w * 9 / 16] : T(@"自动", @"Automatic");
}
static NSString *metalfx_title(pp_metalfx m) {
#if SHELL_PORT
    if (m != PP_MFX_OFF) return T(@"到屏幕", @"To the screen");
#endif
    return m == PP_MFX_OFF ? T(@"关", @"Off") : m == PP_MFX_SCENE ? T(@"场景", @"Scene") : T(@"场景＋屏幕", @"Scene + screen");
}
#endif

/* Every control and line from _pic / _mfx. */
- (void)show {
    __weak TOTKAdvancedView *weak = self;
#ifndef GAME_OOT
    pp_profile profile; totk_current_picture(&profile, NULL);
    NSString *names[] = {T(@"品质", @"Quality"), T(@"性能", @"Performance"), T(@"省电", @"Economy"), T(@"自定义", @"Custom")};
    _profileLabel.text = [NSString stringWithFormat:T(@"画面：%@", @"Profile: %@"), names[profile]];
    _mode.selectedSegmentIndex = _pic.mode == PP_DOCKED ? 1 : 0;
    _fps.selectedSegmentIndex = _pic.fps == 30 ? 0 : 1;
    _taa.on = _pic.taa != 0;
    _aspect.selectedSegmentIndex = _pic.aspect_169 ? 1 : 0;
    NSMutableArray<UIAction *> *scenes = [NSMutableArray array];
    for (unsigned i = 0; i < SCENE_COUNT; i++) {
        unsigned w = SCENE_WIDTHS[i];
        UIAction *a = [UIAction actionWithTitle:scene_title(w) image:nil identifier:nil handler:^(UIAction *x) { (void)x; [weak setScene:w]; }];
        a.state = w == _pic.scene_w ? UIMenuElementStateOn : UIMenuElementStateOff;
        [scenes addObject:a];
    }
    _scene.menu = [UIMenu menuWithChildren:scenes];
    [self title:_scene text:scene_title(_pic.scene_w)];
    NSMutableArray<UIAction *> *mfx = [NSMutableArray array];
    for (int m = PP_MFX_OFF; m <= PP_MFX_SCREEN; m++) {
#if SHELL_PORT   // no smaller scene to upscale (port_features.h): MetalFX is the picture to the screen, as on their Macs
        if (m == PP_MFX_SCENE) continue;
#endif
        UIAction *a = [UIAction actionWithTitle:metalfx_title((pp_metalfx)m) image:nil identifier:nil handler:^(UIAction *x) { (void)x; [weak setMetalfx:(pp_metalfx)m]; }];
        a.state = m == (int)_mfx ? UIMenuElementStateOn : UIMenuElementStateOff;
        [mfx addObject:a];
    }
    _metalfx.menu = [UIMenu menuWithChildren:mfx];
    [self title:_metalfx text:metalfx_title(_mfx)];
#else
    oot_ios_picture_env ootEnv;
    oot_ios_picture_env_build(_ootRenderVal.UTF8String, _ootUpscaleVal.UTF8String, _ootDocked ? 1 : 0, _ootAspect169 ? 1 : 0, &ootEnv);
    _ootMode.selectedSegmentIndex = _ootDocked ? 1 : 0;
    _ootAspect.selectedSegmentIndex = _ootAspect169 ? 1 : 0;
    NSMutableArray<UIAction *> *renders = [NSMutableArray array];
    for (unsigned i = 0; i < OOT_RENDER_COUNT; i++) {
        NSString *val = @(OOT_RENDERS[i]);
        UIAction *a = [UIAction actionWithTitle:oot_render_title(val) image:nil identifier:nil handler:^(UIAction *x) { (void)x; [weak setOotRender:val]; }];
        a.state = [val isEqualToString:_ootRenderVal] ? UIMenuElementStateOn : UIMenuElementStateOff;
        [renders addObject:a];
    }
    _ootRender.menu = [UIMenu menuWithChildren:renders];
    [self title:_ootRender text:oot_render_title(_ootRenderVal)];
    NSArray<NSString *> *stops = [self ootUpscaleStops];
    NSMutableArray<UIAction *> *ups = [NSMutableArray array];
    for (NSString *val in stops) {
        UIAction *a = [UIAction actionWithTitle:oot_upscale_title(val) image:nil identifier:nil handler:^(UIAction *x) { (void)x; [weak setOotUpscale:val]; }];
        a.state = [val isEqualToString:_ootUpscaleVal] ? UIMenuElementStateOn : UIMenuElementStateOff;
        [ups addObject:a];
    }
    _ootUpscale.menu = [UIMenu menuWithChildren:ups];
    [self title:_ootUpscale text:oot_upscale_title(_ootUpscaleVal)];
    [self effect:_ootMode text:_ootDocked
        ? T(@"底座模式：更高的世界细节、LOD 与阴影质量，GPU 负载更高。", @"Docked mode: higher world detail, LOD and shadow quality; heavier on the GPU.")
        : T(@"掌机模式：更凉快、更省电，适合长时间游玩。", @"Handheld mode: cooler and easier on the battery for longer sessions.")];
    unsigned rw = oot_render_width(ootEnv.render_h);
    [self effect:_ootRender text:[NSString stringWithFormat:
        T(@"3D 渲染尺寸：%u×%u。越低越流畅省电；1440p 仍位于 305 MiB 渲染池内。",
          @"3D render size: %u×%u. Lower runs faster and cooler; 1440p stays inside the 305 MiB render pool."),
        rw, ootEnv.render_h]];
    [self effect:_ootUpscale text:ootEnv.render_h == ootEnv.canvas_h
        ? [NSString stringWithFormat:
            T(@"原生 %u×%u 输出，无需放大；UI 直接按画布分辨率绘制。",
              @"Native %u×%u output with no upscale; UI renders directly at canvas resolution."),
            ootEnv.canvas_w, ootEnv.canvas_h]
        : [NSString stringWithFormat:
            T(@"MetalFX 将 3D 画面从 %u×%u 放大到 %u×%u 画布（UI 原生绘制）；1440p 位于 305 MiB 渲染池内。",
              @"MetalFX upscales 3D from %u×%u to a %u×%u canvas (UI draws natively); 1440p stays inside the 305 MiB pool."),
            rw, ootEnv.render_h, ootEnv.canvas_w, ootEnv.canvas_h]];
    [self effect:_ootAspect text:_ootAspect169
        ? T(@"16:9，上下或左右加黑边。", @"16:9 with bars.")
        : T(@"填满屏幕，不拉伸：镜头按 iPad / iPhone 屏幕比例取景。", @"Fills the screen without stretching: the camera matches the iPad / iPhone screen aspect.")];
    NSUInteger fpsIdx = [_ootFpsValues indexOfObject:_ootFpsVal];
    if (fpsIdx == NSNotFound) fpsIdx = [_ootFpsValues indexOfObject:@"60"];
    _ootFps.selectedSegmentIndex = fpsIdx == NSNotFound ? 0 : (NSInteger)fpsIdx;
    NSString *fpsEffect;
    if ([_ootFpsVal isEqualToString:@"30"])
        fpsEffect = T(@"30 fps：更凉快、更省电，适合长时间游玩。",
                      @"30 fps: cooler and easier on the battery for longer sessions.");
    else if ([_ootFpsVal isEqualToString:@"40"])
        fpsEffect = T(@"40 fps（ProMotion）：120 Hz 每 3 帧出 1 帧（25 ms 均匀节奏），比 30 更流畅、比 60 更省电。",
                      @"40 fps (ProMotion): even 120/3 cadence (25 ms per frame), smoother than 30 and cooler than 60.");
    else if ([_ootFpsVal isEqualToString:@"120"])
        fpsEffect = T(@"120 fps（ProMotion）：原生实时可变帧率，含水面与物理子步修正，最高 120 Hz。",
                      @"120 fps (ProMotion): native real-time VFR with water and physics substeps, up to 120 Hz.");
    else
        fpsEffect = T(@"60 fps：流畅、均衡，按 60 Hz 驱动以节省电量与发热。",
                      @"60 fps: smooth and balanced, driven at 60 Hz to save power and heat.");
    [self effect:_ootFps text:fpsEffect];
    _ootMic.selectedSegmentIndex = [_ootMicVal isEqualToString:@"songs"] ? 1 : [_ootMicVal isEqualToString:@"1"] ? 2 : 0;
    NSString *micEffect;
    if ([_ootMicVal isEqualToString:@"songs"]) {
        micEffect = T(@"内置曲目：虚拟陶笛输入，仅用于内置曲目自动吹奏，无需麦克风权限，保持蓝牙 A2DP 立体声。",
                      @"Songs: virtual ocarina input for built-in songs (no microphone permission; keeps Bluetooth A2DP stereo).");
    } else if ([_ootMicVal isEqualToString:@"1"]) {
        if (AVAudioApplication.sharedInstance.recordPermission == AVAudioApplicationRecordPermissionDenied) {
            micEffect = T(@"麦克风权限已被拒绝：请在系统“设置”里允许麦克风访问，或改用“内置曲目”模式。",
                          @"Microphone permission denied: allow microphone access in Settings, or switch to Songs mode.");
        } else {
            micEffect = T(@"麦克风：iPad / iPhone 实时麦克风＋内置曲目（吹陶笛时切换到 PlayAndRecord，支持扬声器与蓝牙 HFP，结束后恢复 Playback）。",
                          @"Mic: live iPad / iPhone microphone + built-in songs (switches to PlayAndRecord with speaker/Bluetooth HFP when the ocarina is out, restores Playback when done).");
        }
    } else {
        micEffect = T(@"关（默认）：关闭陶笛麦克风，保持纯播放音频会话。",
                      @"Off (default): keeps a playback-only audio session.");
    }
    [self effect:_ootMic text:micEffect];
#endif
    int hud = fps_overlay_hud_mode();
    NSMutableArray<UIAction *> *huds = [NSMutableArray array];
    for (size_t i = 0; i < sizeof HUD_MODES / sizeof *HUD_MODES; i++) {
        int m = HUD_MODES[i];
        UIAction *a = [UIAction actionWithTitle:hud_title(m) image:nil identifier:nil handler:^(UIAction *x) { (void)x; [weak setHud:m]; }];
        a.state = m == hud ? UIMenuElementStateOn : UIMenuElementStateOff;
        [huds addObject:a];
    }
    _hud.menu = [UIMenu menuWithChildren:huds];
    [self title:_hud text:hud_title(hud)];
    [self effect:_hud text:hud == HUD_MODE_OFF ? T(@"不显示帧数和其他信息。", @"No frame rate or other information on screen.")
                                               : T(@"画面角上的帧数与信息，和 Mac 的“性能信息”一样。", @"The frame rate and information in the picture's corners, as the Mac's Overlay row.")];

#ifndef GAME_OOT
    unsigned w = pp_scene_effective(&_pic, PP_THIS_GAME), limit = pp_scene_limit(&_pic, PP_THIS_GAME);
    BOOL docked = _pic.mode == PP_DOCKED;
    [self effect:_mode text:docked
        ? T(@"游戏的底座设置，输出 1920×1080。", @"The game's docked settings, 1920×1080 output.")
        : T(@"掌机设置，输出 1280×720。", @"Handheld settings, 1280×720 output.")];
    [self effect:_scene text:_pic.scene_w > w
        ? [NSString stringWithFormat:T(@"掌机模式最高 %u×%u：场景用 %u×%u。", @"Handheld goes up to %u×%u: the scene runs at %u×%u."), limit, limit * 9 / 16, w, w * 9 / 16]
        : [NSString stringWithFormat:T(@"场景 %u×%u。只影响 3D 世界：越低越凉、越省电，画面也越软。", @"Scene %u×%u. The 3D world only: lower runs cooler and saves battery, with a softer picture."), w, w * 9 / 16]];
#if SHELL_PORT   // as their Macs' picture row: MetalFX enlarges the game's picture to the screen's own pixels
    NSString *mfxText = _mfx == PP_MFX_OFF ? T(@"系统直接拉伸到屏幕。", @"The system scales the picture to the screen.")
        : T(@"MetalFX 把游戏画面放大到屏幕的原生像素：更清晰，更耗 GPU。", @"MetalFX enlarges the game's picture to the screen's own pixels: sharper, heavier on the GPU.");
#else
    NSString *mfxText = _mfx == PP_MFX_OFF ? T(@"游戏自己的放大。", @"The game's own upscale.")
        : !pp_mfx_scene_acts(&_pic, PP_THIS_GAME) ? T(@"场景不比画布小：MetalFX 没有场景要放大。", @"The scene is not smaller than the canvas: MetalFX has no scene to upscale.")
        : T(@"MetalFX 把场景放大到画布：更清晰，几乎不耗性能。", @"MetalFX upscales the scene into the canvas: sharper, at almost no cost.");
    if (_mfx == PP_MFX_SCREEN) mfxText = [mfxText stringByAppendingString:
        T(@"再把画布放大到屏幕：最清晰，最耗 GPU。", @" It also enlarges the canvas to the screen: the sharpest, the heaviest on the GPU.")];
#endif
    [self effect:_metalfx text:[mfxText stringByAppendingString:T(@"（独立于画面设置）", @" (a setting of its own, kept by every profile)")]];
    [self effect:_taa text:T(@"MetalFX 时间抗锯齿：边缘更稳，可能有轻微拖影。场景越大越吃 GPU：960×540 约 1 ms，1600×900 约 11 ms（iPad A16）。", @"MetalFX temporal anti-aliasing: steadier edges, slight ghosting possible. Its GPU cost grows with the scene: about 1 ms at 960×540, about 11 ms at 1600×900 (iPad A16).")];
#ifdef GAME_ACNH   // its 60 is the 60 FPS mod's speed corrections, chosen before the game starts (loader.c maps that text)
    [self effect:_fps text:_pic.fps == 30 ? T(@"30 fps：游戏原本的帧率，更凉、更省电。", @"30 fps: the game's own rate, cooler and easier on the battery.")
                                          : T(@"60 fps：60 帧补丁（tmouh/acnh-60fps）的速度修正；更流畅，也更吃性能。",
                                              @"60 fps: the speed corrections of the 60 FPS mod (tmouh/acnh-60fps); smoother, and heavier.")];
#else
    [self effect:_fps text:_pic.fps == 30 ? T(@"30 fps：更凉、更省电。", @"30 fps: cooler, easier on the battery.")
                         : _pic.present_60 ? T(@"60 fps：按屏幕 60 Hz 固定节奏（沿用以前的自定义设置；重新选一次帧率就改成不固定上限）。",
                                               @"60 fps, paced at the screen's 60 Hz (kept from the old custom settings; choosing the frame rate again makes it uncapped).")
                                          : T(@"60 fps：不固定上限，最高到屏幕的刷新率。", @"60 fps: no fixed cap, up to the screen's rate.")];
#endif
    if (_aspect) [self effect:_aspect text:_pic.aspect_169 ? T(@"16:9，上下或左右加黑边。", @"16:9 with bars.")
                                                           : T(@"填满屏幕，不拉伸：镜头按屏幕比例取景。", @"Fills the screen without stretching: the camera takes the screen's shape.")];
#endif
}
- (void)setHud:(int)mode {
    fps_overlay_set_hud_mode(mode);
    [NSUserDefaults.standardUserDefaults setObject:[NSString stringWithFormat:@"%d", mode] forKey:@"TOTK_HUD_MODE"];
    [self show];
}
- (void)title:(UIButton *)b text:(NSString *)text { UIButtonConfiguration *c = b.configuration; c.title = text; b.configuration = c; }

#ifndef GAME_OOT
/* Any control but MetalFX: the combination becomes Custom. */
- (void)changed { totk_save_custom_picture(&_pic); [self show]; }
- (void)modeChanged { _pic.mode = _mode.selectedSegmentIndex == 1 ? PP_DOCKED : PP_HANDHELD; [self changed]; }
- (void)setScene:(unsigned)w { _pic.scene_w = w; [self changed]; }
- (void)taaChanged { _pic.taa = _taa.on; [self changed]; }
- (void)fpsChanged { _pic.fps = _fps.selectedSegmentIndex == 0 ? 30 : 60; _pic.present_60 = 0; [self changed]; }
- (void)aspectChanged { _pic.aspect_169 = _aspect.selectedSegmentIndex == 1; [self changed]; }
- (void)setMetalfx:(pp_metalfx)m {
    _mfx = m;
    totk_choose_metalfx(m);   // its own setting: the profile stays
    [self show];
}
#else
- (NSArray<NSString *> *)ootUpscaleStops {
    if ([_ootRenderVal isEqualToString:@"480"]) return @[@"720", @"1080", @"1440"];
    if ([_ootRenderVal isEqualToString:@"720"]) return @[@"off", @"1080", @"1440"];
    if ([_ootRenderVal isEqualToString:@"1080"]) return @[@"off", @"1440"];
    return @[@"off"];
}
- (void)saveOotSettings {
    _ootUpscaleVal = @(oot_ios_upscale_clamp(_ootRenderVal.UTF8String, _ootUpscaleVal.UTF8String));
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    [d setObject:_ootDocked ? @"docked" : @"handheld" forKey:@"OOT_OPERATION_MODE"];
    [d setObject:_ootRenderVal forKey:@"OOT_RENDER_RES"];
    [d setObject:_ootUpscaleVal forKey:@"OOT_UPSCALE_TO"];
    [d setBool:_ootAspect169 forKey:@"OOT_ASPECT_169"];
    const char *legacy = oot_ios_decoupled_to_legacy_resolution(_ootRenderVal.UTF8String, _ootUpscaleVal.UTF8String);
    if (legacy) {
        NSString *pick = @(legacy);
        [d setObject:pick forKey:@"OOT_RESOLUTION"];
        [d setObject:pick forKey:@"OOT_RESOLUTION_SYNCED"];
    } else {
        [d setObject:([d stringForKey:@"OOT_RESOLUTION"] ?: @"0") forKey:@"OOT_RESOLUTION_SYNCED"];
    }
    [self show];
}
- (void)ootModeChanged { _ootDocked = _ootMode.selectedSegmentIndex == 1; [self saveOotSettings]; }
- (void)ootAspectChanged { _ootAspect169 = _ootAspect.selectedSegmentIndex == 1; [self saveOotSettings]; }
- (void)ootFpsChanged {
    if (_ootFps.selectedSegmentIndex < 0 || (NSUInteger)_ootFps.selectedSegmentIndex >= _ootFpsValues.count) return;
    _ootFpsVal = _ootFpsValues[(NSUInteger)_ootFps.selectedSegmentIndex];
    [NSUserDefaults.standardUserDefaults setObject:_ootFpsVal forKey:@"TOTK_PHONE_FPS"];
    [self show];
}
- (void)ootMicChanged {
    NSInteger idx = _ootMic.selectedSegmentIndex;
    _ootMicVal = idx == 1 ? @"songs" : idx == 2 ? @"1" : @"0";
    [NSUserDefaults.standardUserDefaults setObject:_ootMicVal forKey:@"OOT_MIC"];
    if ([_ootMicVal isEqualToString:@"1"] &&
        AVAudioApplication.sharedInstance.recordPermission == AVAudioApplicationRecordPermissionUndetermined) {
        __weak TOTKAdvancedView *weak = self;
        [AVAudioApplication requestRecordPermissionWithCompletionHandler:^(BOOL granted) {
            fprintf(stderr, "[ns2-audio] audio input (iOS): microphone access %s\n", granted ? "granted" : "refused");
            dispatch_async(dispatch_get_main_queue(), ^{ [weak show]; });
        }];
    }
    [self show];
}
- (void)setOotRender:(NSString *)val { _ootRenderVal = val; [self saveOotSettings]; }
- (void)setOotUpscale:(NSString *)val { _ootUpscaleVal = val; [self saveOotSettings]; }
#endif

- (void)finish { [_poll invalidate]; _poll = nil; }
- (void)back { [self finish]; void (^go)(void) = _onBack; _onBack = nil; if (go) go(); }
- (void)play { [self finish]; void (^go)(void) = _onStart; _onStart = nil; if (go) go(); }

- (void)focus {
    for (NSUInteger i = 0; i < _controls.count; i++) {
        _controls[i].layer.borderWidth = (NSInteger)i == _row ? 2 : 0;
        _controls[i].layer.borderColor = [UIColor colorWithRed:0.10 green:0.63 blue:1.0 alpha:1].CGColor;
        _controls[i].layer.cornerRadius = _controls[i] == _play ? 26 : 9;
    }
    if (_row >= 0 && _row < (NSInteger)_controls.count) scroll_to(_controls[_row]);
}

/* Left / right: a segmented control's neighbour, a menu's next value, a switch on or off. */
- (void)step:(UIView *)at by:(int)d {
    if (at == _hud) {
        int cur = fps_overlay_hud_mode(), n = (int)(sizeof HUD_MODES / sizeof *HUD_MODES), i = 0;
        while (i < n && HUD_MODES[i] != cur) i++;
        i = (i % n) + d; i = i < 0 ? 0 : i >= n ? n - 1 : i;
        [self setHud:HUD_MODES[i]];
#ifndef GAME_OOT
    } else if (at == _scene) {
        unsigned i = 0; while (i < SCENE_COUNT && SCENE_WIDTHS[i] != _pic.scene_w) i++;
        int n = (int)(i % SCENE_COUNT) + d; n = n < 0 ? 0 : n >= (int)SCENE_COUNT ? (int)SCENE_COUNT - 1 : n;
        [self setScene:SCENE_WIDTHS[n]];
    } else if (at == _metalfx) {
        int n = (int)_mfx + d; n = n < PP_MFX_OFF ? PP_MFX_OFF : n > PP_MFX_SCREEN ? PP_MFX_SCREEN : n;
#if SHELL_PORT
        n = d > 0 ? PP_MFX_SCREEN : PP_MFX_OFF;
#endif
        [self setMetalfx:(pp_metalfx)n];
    } else if ([at isKindOfClass:UISwitch.class]) {
        UISwitch *s = (UISwitch *)at; s.on = d > 0;
        if (s == _taa) [self taaChanged];
#else
    } else if (at == _ootRender) {
        int i = 0; while (i < (int)OOT_RENDER_COUNT && ![_ootRenderVal isEqualToString:@(OOT_RENDERS[i])]) i++;
        int n = (i % (int)OOT_RENDER_COUNT) + d; n = n < 0 ? 0 : n >= (int)OOT_RENDER_COUNT ? (int)OOT_RENDER_COUNT - 1 : n;
        [self setOotRender:@(OOT_RENDERS[n])];
    } else if (at == _ootUpscale) {
        NSArray<NSString *> *stops = [self ootUpscaleStops];
        NSInteger idx = [stops indexOfObject:_ootUpscaleVal];
        if (idx == NSNotFound) idx = 0;
        NSInteger n = MAX(0, MIN((NSInteger)stops.count - 1, idx + d));
        [self setOotUpscale:stops[n]];
#endif
    } else if ([at isKindOfClass:UISegmentedControl.class]) {
        UISegmentedControl *s = (UISegmentedControl *)at;
        s.selectedSegmentIndex = MAX(0, MIN((NSInteger)s.numberOfSegments - 1, s.selectedSegmentIndex + d));
        [s sendActionsForControlEvents:UIControlEventValueChanged];
    }
}

- (void)pollController {
    GCExtendedGamepad *g = GCController.current.extendedGamepad ?: GCController.controllers.firstObject.extendedGamepad;
    if (!g) return;
    float x = g.leftThumbstick.xAxis.value, y = g.leftThumbstick.yAxis.value;
    BOOL up = g.dpad.up.isPressed || y > 0.5, down = g.dpad.down.isPressed || y < -0.5;
    BOOL left = g.dpad.left.isPressed || x < -0.5, right = g.dpad.right.isPressed || x > 0.5;
    BOOL confirm = g.buttonA.isPressed || g.buttonMenu.isPressed, cancel = g.buttonB.isPressed;
    if (!(up || down || left || right || confirm || cancel)) { _held = NO; return; }
    if (_held) return;
    _held = YES;
    NSInteger last = (NSInteger)_controls.count - 1;
    if (cancel) { [self back]; return; }
    if (up) _row = MAX(0, _row - 1);
    else if (down) _row = MIN(last, _row + 1);
    else if ((left || right) && _row < last) [self step:_controls[_row] by:right ? 1 : -1];
    else if (confirm && _row == last) { [self play]; return; }
#ifdef GAME_OOT
    else if (confirm && _controls[_row] == _ootRender) {
        int i = 0; while (i < (int)OOT_RENDER_COUNT && ![_ootRenderVal isEqualToString:@(OOT_RENDERS[i])]) i++;
        [self setOotRender:@(OOT_RENDERS[(i + 1) % (int)OOT_RENDER_COUNT])];
    } else if (confirm && _controls[_row] == _ootUpscale) {
        NSArray<NSString *> *stops = [self ootUpscaleStops];
        NSInteger idx = [stops indexOfObject:_ootUpscaleVal];
        [self setOotUpscale:stops[(idx == NSNotFound ? 0 : idx + 1) % stops.count]];
    } else if (confirm && _controls[_row] == _hud) {
        int cur = fps_overlay_hud_mode(), n = (int)(sizeof HUD_MODES / sizeof *HUD_MODES), i = 0;
        while (i < n && HUD_MODES[i] != cur) i++;
        [self setHud:HUD_MODES[(i + 1) % n]];
    }
#endif
    else if (confirm) _row = last;
    [self focus];
}
@end
