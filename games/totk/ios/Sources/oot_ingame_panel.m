#import "oot_ingame_panel.h"
#ifdef GAME_OOT
#import <GameController/GameController.h>
#include <math.h>
#include "runtime.h"
#include "totk_ui_lang.h"
#include "fps_overlay.h"
#include "audio_input.h"
#include "oot_songs.h"

extern float runtime_oot_scale_now(void);
extern int runtime_oot_scale_live_ready(void);
extern void runtime_oot_scale_set(float s);
extern int nvn_fps_lock(void);
extern int front_display_link_hz(void);
extern void runtime_oot_panel_open_set(int open);

static NSString *oot_panel_t(NSString *z, NSString *e) { return totk_ui_zh() ? z : e; }

static const float kOotScalePresets[] = {0.5f, 0.6667f, 0.75f, 1.0f};
static const NSInteger kOotScaleCount = (NSInteger)(sizeof kOotScalePresets / sizeof *kOotScalePresets);
static const int kOotHudModes[] = {HUD_MODE_OFF, HUD_MODE_BARE, HUD_MODE_MINIMAL, HUD_MODE_ALL, HUD_MODE_FULL};
static const NSInteger kOotHudCount = (NSInteger)(sizeof kOotHudModes / sizeof *kOotHudModes);

static int oot_panel_session_high_fps(void) {
    if (nvn_fps_lock() == 40) return 40;
    return front_display_link_hz() >= 120 ? 120 : 60;
}

static int oot_panel_active_fps(void) {
    if (runtime_phone_fps() == 30) return 30;
    return oot_panel_session_high_fps();
}

static NSString *oot_panel_song_score(const OotSong *song) {
    const int *p = song->phrase;
    NSString *phrase = [NSString stringWithFormat:@"%@ %@ %@",
                        @(oot_notes[p[0]].key), @(oot_notes[p[1]].key), @(oot_notes[p[2]].key)];
    return [NSString stringWithFormat:@"%@  %@", phrase, phrase];
}

static int oot_panel_audio_playing(void) {
#if TARGET_OS_OSX || TARGET_OS_IOS
    return dm_audio_input_playing();
#else
    return 0;
#endif
}

static int oot_panel_audio_play_notes(const double *hz, int count, double note_s, double gap_s) {
#if TARGET_OS_OSX || TARGET_OS_IOS
    return dm_audio_input_play_notes(hz, count, note_s, gap_s);
#else
    (void)hz; (void)count; (void)note_s; (void)gap_s;
    return 0;
#endif
}

static void oot_panel_scroll_to(UIView *v, UIScrollView *scroll) {
    if (!v || !scroll) return;
    [scroll scrollRectToVisible:[v convertRect:CGRectInset(v.bounds, 0, -18) toView:scroll] animated:YES];
}

@implementation OOTInGamePanel {
    void (^_onVisibility)(BOOL open);
    void (^_onFrameChange)(void);
    UIView *_sheet;
    UIScrollView *_scroll;
    UILabel *_ocarinaStatus;
    NSArray<UIButton *> *_songButtons;
    UILabel *_scaleValue;
    UISegmentedControl *_scaleSeg;
    UISegmentedControl *_hudSeg;
    UILabel *_fpsValue;
    UISegmentedControl *_fpsSeg;
    NSTimer *_statusTimer;
    NSTimer *_pollTimer;
    NSInteger _row;      /* 0..2: 2-column song rows; 3: scale; 4: HUD; 5: FPS */
    NSInteger _songCol;  /* 0 or 1 for song rows */
    BOOL _held;
    BOOL _isOpen;
}

- (BOOL)isOpen { return _isOpen; }

- (instancetype)initWithFrame:(CGRect)frame
                  onVisibility:(void (^)(BOOL open))onVisibility
                 onFrameChange:(void (^)(void))onFrameChange {
    if (!(self = [super initWithFrame:frame])) return nil;
    _onVisibility = [onVisibility copy];
    _onFrameChange = [onFrameChange copy];
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
    self.hidden = YES;

    _sheet = [UIView new];
    _sheet.translatesAutoresizingMaskIntoConstraints = NO;
    _sheet.backgroundColor = [UIColor colorWithRed:15.0 / 255.0 green:18.0 / 255.0 blue:26.0 / 255.0 alpha:0.90];
    _sheet.layer.cornerRadius = 16;
    _sheet.layer.masksToBounds = YES;
    _sheet.layer.borderWidth = 1;
    _sheet.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.14].CGColor;
    [self addSubview:_sheet];

    __weak OOTInGamePanel *weak = self;

    /* Header bar */
    UILabel *title = [UILabel new];
    title.text = oot_panel_t(@"时之笛快捷面板", @"Ocarina Quick Panel");
    title.font = [UIFont systemFontOfSize:17 weight:UIFontWeightBold];
    title.textColor = UIColor.whiteColor;

    UIButtonConfiguration *closeCfg = [UIButtonConfiguration plainButtonConfiguration];
    closeCfg.title = @"✕";
    closeCfg.baseForegroundColor = [UIColor colorWithWhite:0.85 alpha:1];
    closeCfg.contentInsets = NSDirectionalEdgeInsetsMake(4, 10, 4, 10);
    UIButton *closeBtn = [UIButton buttonWithConfiguration:closeCfg primaryAction:[UIAction actionWithHandler:^(UIAction *a) {
        (void)a;
        [weak closePanel];
    }]];
    closeBtn.accessibilityLabel = oot_panel_t(@"关闭", @"Close");
    closeBtn.titleLabel.font = [UIFont systemFontOfSize:16 weight:UIFontWeightSemibold];

    UIStackView *header = [[UIStackView alloc] initWithArrangedSubviews:@[title, closeBtn]];
    header.axis = UILayoutConstraintAxisHorizontal;
    header.alignment = UIStackViewAlignmentCenter;
    header.distribution = UIStackViewDistributionEqualSpacing;
    header.translatesAutoresizingMaskIntoConstraints = NO;
    [_sheet addSubview:header];

    UIView *divider = [UIView new];
    divider.translatesAutoresizingMaskIntoConstraints = NO;
    divider.backgroundColor = [UIColor colorWithWhite:1 alpha:0.10];
    [_sheet addSubview:divider];

    /* Scrollable body */
    _scroll = [UIScrollView new];
    _scroll.translatesAutoresizingMaskIntoConstraints = NO;
    _scroll.alwaysBounceVertical = YES;
    _scroll.showsVerticalScrollIndicator = YES;
    _scroll.indicatorStyle = UIScrollViewIndicatorStyleWhite;
    [_sheet addSubview:_scroll];

    NSMutableArray<UIView *> *rows = [NSMutableArray array];

    /* 1. Ocarina Songs */
    [rows addObject:[self sectionLabel:oot_panel_t(@"陶笛曲目", @"Ocarina Songs") detail:nil]];
    _ocarinaStatus = [UILabel new];
    _ocarinaStatus.font = [UIFont systemFontOfSize:12 weight:UIFontWeightMedium];
    _ocarinaStatus.numberOfLines = 0;
    [rows addObject:_ocarinaStatus];

    NSMutableArray<UIButton *> *songBtns = [NSMutableArray arrayWithCapacity:(NSUInteger)OOT_SONG_COUNT];
    for (int i = 0; i < OOT_SONG_COUNT; i++) {
        const OotSong *song = &oot_songs[i];
        UIButtonConfiguration *sc = [UIButtonConfiguration filledButtonConfiguration];
        sc.baseBackgroundColor = [UIColor colorWithRed:0.16 green:0.20 blue:0.30 alpha:0.88];
        sc.baseForegroundColor = UIColor.whiteColor;
        sc.cornerStyle = UIButtonConfigurationCornerStyleMedium;
        sc.contentInsets = NSDirectionalEdgeInsetsMake(7, 10, 7, 10);
        sc.titlePadding = 2;
        sc.titleAlignment = UIButtonConfigurationTitleAlignmentLeading;
        NSDictionary *tAttrs = @{
            NSFontAttributeName: [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold],
            NSForegroundColorAttributeName: UIColor.whiteColor,
        };
        NSDictionary *sAttrs = @{
            NSFontAttributeName: [UIFont monospacedSystemFontOfSize:11 weight:UIFontWeightMedium],
            NSForegroundColorAttributeName: [UIColor colorWithRed:0.65 green:0.84 blue:1.0 alpha:0.95],
        };
        NSString *name = oot_panel_t(@(song->zh), @(song->en));
        NSString *score = oot_panel_song_score(song);
        sc.attributedTitle = [[NSAttributedString alloc] initWithString:name attributes:tAttrs];
        sc.attributedSubtitle = [[NSAttributedString alloc] initWithString:score attributes:sAttrs];
        int songIdx = i;
        UIButton *btn = [UIButton buttonWithConfiguration:sc primaryAction:[UIAction actionWithHandler:^(UIAction *a) {
            (void)a;
            [weak playSongAt:(NSUInteger)songIdx];
        }]];
        btn.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeading;
        btn.accessibilityLabel = [NSString stringWithFormat:@"%@, %@", name, score];
        [songBtns addObject:btn];
    }
    _songButtons = songBtns;
    for (int r = 0; r < OOT_SONG_COUNT; r += 2) {
        UIStackView *pair = [[UIStackView alloc] initWithArrangedSubviews:@[songBtns[(NSUInteger)r], songBtns[(NSUInteger)(r + 1)]]];
        pair.axis = UILayoutConstraintAxisHorizontal;
        pair.distribution = UIStackViewDistributionFillEqually;
        pair.spacing = 8;
        [rows addObject:pair];
    }

    /* 2. Live 3D Render Scale */
    _scaleValue = [self detailLabel];
    [rows addObject:[self sectionLabel:oot_panel_t(@"实时渲染比例", @"Live 3D Render Scale") detail:_scaleValue]];
    _scaleSeg = [self segments:@[@"50%", @"67%", @"75%", @"100%"] action:@selector(scaleChanged)];
    _scaleSeg.accessibilityLabel = oot_panel_t(@"实时渲染比例", @"Live 3D Render Scale");
    [rows addObject:_scaleSeg];

    /* 3. Performance Overlay HUD */
    [rows addObject:[self sectionLabel:oot_panel_t(@"性能信息", @"Overlay HUD") detail:nil]];
    _hudSeg = [self segments:@[
        oot_panel_t(@"关", @"Off"),
        oot_panel_t(@"极简 FPS", @"Bare FPS"),
        oot_panel_t(@"FPS+时长", @"FPS+Time"),
        oot_panel_t(@"全部", @"All"),
        oot_panel_t(@"帧调试", @"Debug"),
    ] action:@selector(hudChanged)];
    _hudSeg.apportionsSegmentWidthsByContent = YES;
    [_hudSeg setTitleTextAttributes:@{NSFontAttributeName: [UIFont systemFontOfSize:12 weight:UIFontWeightMedium]}
                           forState:UIControlStateNormal];
    _hudSeg.accessibilityLabel = oot_panel_t(@"性能信息", @"Overlay HUD");
    [rows addObject:_hudSeg];

    /* 4. Frame Rate (Session Toggle) */
    _fpsValue = [self detailLabel];
    [rows addObject:[self sectionLabel:oot_panel_t(@"帧率", @"Frame Rate") detail:_fpsValue]];
    _fpsSeg = [self segments:@[@"30 fps", @"60 fps"] action:@selector(fpsChanged)];
    _fpsSeg.accessibilityLabel = oot_panel_t(@"帧率", @"Frame Rate");
    [rows addObject:_fpsSeg];

    /* 5. Footer Note */
    UILabel *footer = [UILabel new];
    footer.text = oot_panel_t(
        @"角色模型替换（--mod）因 iOS W^X 限制需在 Mac 编包阶段合并。",
        @"Character mods (--mod) require Mac build-time merging due to iOS W^X.");
    footer.font = [UIFont systemFontOfSize:11.5];
    footer.textColor = [UIColor colorWithWhite:0.65 alpha:1];
    footer.numberOfLines = 0;
    [rows addObject:footer];

    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:rows];
    stack.axis = UILayoutConstraintAxisVertical;
    stack.alignment = UIStackViewAlignmentFill;
    stack.spacing = 10;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [_scroll addSubview:stack];

    UILayoutGuide *safe = self.safeAreaLayoutGuide;
    UILayoutGuide *content = _scroll.contentLayoutGuide;
    UILayoutGuide *frameGuide = _scroll.frameLayoutGuide;

    NSLayoutConstraint *prefW = [_sheet.widthAnchor constraintEqualToConstant:540];
    prefW.priority = UILayoutPriorityDefaultHigh;
    NSLayoutConstraint *hugH = [_scroll.heightAnchor constraintEqualToAnchor:content.heightAnchor];
    hugH.priority = UILayoutPriorityDefaultLow;

    [NSLayoutConstraint activateConstraints:@[
        [_sheet.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [_sheet.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
        prefW,
        [_sheet.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-24],
        [_sheet.widthAnchor constraintLessThanOrEqualToConstant:560],
        [_sheet.heightAnchor constraintLessThanOrEqualToAnchor:safe.heightAnchor constant:-16],

        [header.topAnchor constraintEqualToAnchor:_sheet.topAnchor constant:12],
        [header.leadingAnchor constraintEqualToAnchor:_sheet.leadingAnchor constant:16],
        [header.trailingAnchor constraintEqualToAnchor:_sheet.trailingAnchor constant:-10],

        [divider.topAnchor constraintEqualToAnchor:header.bottomAnchor constant:8],
        [divider.leadingAnchor constraintEqualToAnchor:_sheet.leadingAnchor],
        [divider.trailingAnchor constraintEqualToAnchor:_sheet.trailingAnchor],
        [divider.heightAnchor constraintEqualToConstant:1],

        [_scroll.topAnchor constraintEqualToAnchor:divider.bottomAnchor],
        [_scroll.leadingAnchor constraintEqualToAnchor:_sheet.leadingAnchor],
        [_scroll.trailingAnchor constraintEqualToAnchor:_sheet.trailingAnchor],
        [_scroll.bottomAnchor constraintEqualToAnchor:_sheet.bottomAnchor],
        hugH,

        [stack.topAnchor constraintEqualToAnchor:content.topAnchor constant:12],
        [stack.bottomAnchor constraintEqualToAnchor:content.bottomAnchor constant:-14],
        [stack.leadingAnchor constraintEqualToAnchor:content.leadingAnchor constant:16],
        [stack.trailingAnchor constraintEqualToAnchor:content.trailingAnchor constant:-16],
        [stack.widthAnchor constraintEqualToAnchor:frameGuide.widthAnchor constant:-32],
    ]];

    return self;
}

- (void)dealloc {
    [_statusTimer invalidate];
    [_pollTimer invalidate];
    if (_isOpen) {
        runtime_gamepad_text_capture(0);
        runtime_oot_panel_open_set(0);
    }
}

- (UILabel *)detailLabel {
    UILabel *l = [UILabel new];
    l.font = [UIFont monospacedDigitSystemFontOfSize:12 weight:UIFontWeightMedium];
    l.textColor = [UIColor colorWithWhite:0.70 alpha:1];
    return l;
}

- (UIView *)sectionLabel:(NSString *)title detail:(UILabel *)detail {
    UILabel *l = [UILabel new];
    l.text = title;
    l.font = [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold];
    l.textColor = [UIColor colorWithWhite:0.90 alpha:1];
    if (!detail) return l;
    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[l, detail]];
    row.axis = UILayoutConstraintAxisHorizontal;
    row.distribution = UIStackViewDistributionEqualSpacing;
    row.alignment = UIStackViewAlignmentCenter;
    return row;
}

- (UISegmentedControl *)segments:(NSArray<NSString *> *)items action:(SEL)action {
    UISegmentedControl *s = [[UISegmentedControl alloc] initWithItems:items];
    s.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [s addTarget:self action:action forControlEvents:UIControlEventValueChanged];
    return s;
}

- (void)toggle {
    if (_isOpen) [self closePanel];
    else [self openPanel];
}

- (void)openPanel {
    if (_isOpen) return;
    _isOpen = YES;
    _held = YES;
    self.hidden = NO;
    runtime_gamepad_text_capture(1);
    if (_onVisibility) _onVisibility(YES);
    [self refreshAll];
    [self updateFocus];
    __weak OOTInGamePanel *weak = self;
    _statusTimer = [NSTimer scheduledTimerWithTimeInterval:0.3 repeats:YES block:^(NSTimer *t) {
        (void)t;
        [weak refreshStatus];
    }];
    _pollTimer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60.0 repeats:YES block:^(NSTimer *t) {
        (void)t;
        [weak pollController];
    }];
}

- (void)closePanel {
    if (!_isOpen) return;
    _isOpen = NO;
    [_statusTimer invalidate]; _statusTimer = nil;
    [_pollTimer invalidate]; _pollTimer = nil;
    self.hidden = YES;
    runtime_gamepad_text_capture(0);
    if (_onVisibility) _onVisibility(NO);
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    (void)event;
    UITouch *t = touches.anyObject;
    if (!t) return;
    CGPoint p = [t locationInView:self];
    if (!CGRectContainsPoint(_sheet.frame, p)) [self closePanel];
}

- (void)refreshStatus {
    BOOL avail = dm_audio_input_available() != 0;
    if (!avail) {
        _ocarinaStatus.text = oot_panel_t(
            @"OOT_MIC 未开启：请在开始画面“进阶”或系统“设置”开启“内置曲目”或“麦克风”并重启游戏。",
            @"OOT_MIC is off: enable Songs or Mic in Advanced or Settings and relaunch.");
        _ocarinaStatus.textColor = [UIColor colorWithRed:1.0 green:0.78 blue:0.45 alpha:0.95];
    } else if (oot_panel_audio_playing()) {
        _ocarinaStatus.text = oot_panel_t(@"正在播放…", @"Playing…");
        _ocarinaStatus.textColor = [UIColor colorWithRed:0.45 green:0.80 blue:1.0 alpha:1.0];
    } else if (!dm_audio_input_listening()) {
        _ocarinaStatus.text = oot_panel_t(
            @"游戏没在听：请先拿出陶笛并开启游戏内 Ocarina Mic Input",
            @"Not listening: take out the ocarina with Ocarina Mic Input on");
        _ocarinaStatus.textColor = [UIColor colorWithRed:1.0 green:0.80 blue:0.45 alpha:0.95];
    } else {
        _ocarinaStatus.text = oot_panel_t(
            @"游戏在听：点曲目即可自动吹奏",
            @"Listening: tap any song to play");
        _ocarinaStatus.textColor = [UIColor colorWithRed:0.45 green:0.92 blue:0.65 alpha:1.0];
    }
    CGFloat alpha = avail ? 1.0 : 0.55;
    for (UIButton *b in _songButtons) b.alpha = alpha;
    if (!_scaleSeg.enabled && runtime_oot_scale_live_ready() && runtime_oot_scale_now() > 0) [self refreshScale];
}

- (void)refreshScale {
    float cur = runtime_oot_scale_now();
    BOOL liveReady = runtime_oot_scale_live_ready() && cur > 0;
    NSInteger match = UISegmentedControlNoSegment;
    if (cur > 0) {
        for (NSInteger i = 0; i < kOotScaleCount; i++) {
            if (fabsf(cur - kOotScalePresets[i]) < 0.02f) { match = i; break; }
        }
        _scaleValue.text = [NSString stringWithFormat:@"%.0f%%", roundf(cur * 100.0f)];
    } else {
        _scaleValue.text = @"--";
    }
    _scaleSeg.enabled = liveReady;
    _scaleSeg.alpha = liveReady ? 1.0 : 0.45;
    _scaleSeg.selectedSegmentIndex = match;
}

- (void)refreshHud {
    int hud = fps_overlay_hud_mode();
    NSInteger match = 0;
    for (NSInteger i = 0; i < kOotHudCount; i++) {
        if (kOotHudModes[i] == hud) { match = i; break; }
    }
    _hudSeg.selectedSegmentIndex = match;
}

- (void)refreshFps {
    int highFps = oot_panel_session_high_fps();
    int activeFps = oot_panel_active_fps();
    [_fpsSeg setTitle:[NSString stringWithFormat:@"%d fps", highFps] forSegmentAtIndex:1];
    _fpsSeg.selectedSegmentIndex = runtime_phone_fps() == 30 ? 0 : 1;
    _fpsValue.text = [NSString stringWithFormat:oot_panel_t(@"当前 %d fps（仅本次会话）", @"Active %d fps (session)"), activeFps];
}

- (void)refreshAll {
    [self refreshStatus];
    [self refreshScale];
    [self refreshHud];
    [self refreshFps];
}

- (void)playSongAt:(NSUInteger)index {
    if (index >= (NSUInteger)OOT_SONG_COUNT) return;
    double hz[6];
    oot_song_fill_hz(&oot_songs[index], hz);
    oot_panel_audio_play_notes(hz, 6, 0.45, 0.1);
    [self refreshStatus];
}

- (void)scaleChanged {
    if (!_scaleSeg.enabled || !runtime_oot_scale_live_ready() || runtime_oot_scale_now() <= 0) {
        [self refreshScale];
        return;
    }
    NSInteger idx = _scaleSeg.selectedSegmentIndex;
    if (idx < 0 || idx >= kOotScaleCount) return;
    float s = kOotScalePresets[idx];
    runtime_oot_scale_set(s);
    _scaleValue.text = [NSString stringWithFormat:@"%.0f%%", roundf(s * 100.0f)];
}

- (void)hudChanged {
    NSInteger idx = _hudSeg.selectedSegmentIndex;
    if (idx < 0 || idx >= kOotHudCount) return;
    int mode = kOotHudModes[idx];
    fps_overlay_set_hud_mode(mode);
    [NSUserDefaults.standardUserDefaults setObject:[NSString stringWithFormat:@"%d", mode] forKey:@"TOTK_HUD_MODE"];
}

- (void)fpsChanged {
    NSInteger idx = _fpsSeg.selectedSegmentIndex;
    if (idx < 0 || idx > 1) return;
    /* Session-only toggle: never overwrite saved TOTK_PHONE_FPS (same rule as touch_pad.m for OOT). */
    runtime_phone_fps_set(idx == 0 ? 30 : 60);
    [self refreshFps];
    if (_onFrameChange) _onFrameChange();
}

- (UIView *)focusedView {
    if (_row >= 0 && _row < 3) {
        NSUInteger idx = (NSUInteger)(_row * 2 + (_songCol ? 1 : 0));
        if (idx < _songButtons.count) return _songButtons[idx];
    }
    if (_row == 3) return _scaleSeg;
    if (_row == 4) return _hudSeg;
    return _fpsSeg;
}

- (void)updateFocus {
    BOOL hasGamepad = NO;
    for (GCController *c in GCController.controllers) {
        if (c.extendedGamepad) { hasGamepad = YES; break; }
    }
    UIView *target = hasGamepad ? [self focusedView] : nil;
    CGColorRef blue = [UIColor colorWithRed:0.10 green:0.63 blue:1.0 alpha:1.0].CGColor;
    for (UIButton *b in _songButtons) {
        b.layer.borderWidth = (b == target) ? 2 : 0;
        b.layer.borderColor = blue;
        b.layer.cornerRadius = 8;
    }
    for (UISegmentedControl *s in @[_scaleSeg, _hudSeg, _fpsSeg]) {
        s.layer.borderWidth = (s == target) ? 2 : 0;
        s.layer.borderColor = blue;
        s.layer.cornerRadius = 8;
    }
    if (target) oot_panel_scroll_to(target, _scroll);
}

- (void)pollController {
    if (!_isOpen) return;
    GCExtendedGamepad *g = GCController.current.extendedGamepad ?: GCController.controllers.firstObject.extendedGamepad;
    if (!g) return;
    BOOL combo = g.leftShoulder.isPressed && g.rightShoulder.isPressed && g.buttonOptions.isPressed;
    float x = g.leftThumbstick.xAxis.value, y = g.leftThumbstick.yAxis.value;
    BOOL up = g.dpad.up.isPressed || y > 0.5f, down = g.dpad.down.isPressed || y < -0.5f;
    BOOL left = g.dpad.left.isPressed || x < -0.5f, right = g.dpad.right.isPressed || x > 0.5f;
    BOOL confirm = g.buttonA.isPressed, cancel = g.buttonB.isPressed;
    if (!(combo || up || down || left || right || confirm || cancel)) { _held = NO; return; }
    if (_held || combo) return;
    _held = YES;

    if (cancel) { [self closePanel]; return; }
    if (up) {
        _row = MAX(0, _row - 1);
    } else if (down) {
        _row = MIN(5, _row + 1);
    } else if (left || right) {
        int delta = right ? 1 : -1;
        if (_row < 3) {
            _songCol = right ? 1 : 0;
        } else {
            UISegmentedControl *s = (UISegmentedControl *)[self focusedView];
            if (!s.enabled) { [self updateFocus]; return; }
            NSInteger cur = s.selectedSegmentIndex;
            NSInteger next = (cur == UISegmentedControlNoSegment)
                ? (delta > 0 ? 0 : (NSInteger)s.numberOfSegments - 1)
                : MAX(0, MIN((NSInteger)s.numberOfSegments - 1, cur + delta));
            if (next != cur) {
                s.selectedSegmentIndex = next;
                [s sendActionsForControlEvents:UIControlEventValueChanged];
            }
        }
    } else if (confirm) {
        if (_row < 3) {
            [self playSongAt:(NSUInteger)(_row * 2 + (_songCol ? 1 : 0))];
        } else {
            UISegmentedControl *s = (UISegmentedControl *)[self focusedView];
            if (!s.enabled) { [self updateFocus]; return; }
            NSInteger cur = s.selectedSegmentIndex;
            s.selectedSegmentIndex = (cur == UISegmentedControlNoSegment) ? 0 : (cur + 1) % (NSInteger)s.numberOfSegments;
            [s sendActionsForControlEvents:UIControlEventValueChanged];
        }
    }
    [self updateFocus];
}
@end
#endif
