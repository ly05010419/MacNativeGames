#import "start_screen.h"
#import <GameController/GameController.h>
#include "totk_ui_lang.h"
#include "ns2_resolution.h"
#include "picture_settings.h"
#include "port_features.h"
#ifdef GAME_OOT
#include "settings_map.h"
extern int runtime_ios_screen_max_hz(void);
extern const char *oot_ios_env_fps(void);
extern const char *oot_ios_env_resolution(void);
extern const char *oot_ios_env_operation_mode(void);
#endif
#import "advanced_view.h"

static BOOL zh(void) { return totk_ui_zh(); }   // the language of the host's other text (boot screen, overlays; TOTK_UI_LANG overrides)
static NSString *T(NSString *z, NSString *e) { return zh() ? z : e; }

@implementation TOTKStartView {
    void (^_onStart)(void);
    UISegmentedControl *_picture, *_fps;
    UISegmentedControl *_profile, *_metalfx;   // Tears of the Kingdom / Breath of the Wild: the picture profile and MetalFX
    UIButton *_start, *_advanced;
    UILabel *_profileNote;   // what the chosen profile does
#ifdef GAME_OOT
    UILabel *_ootNote;       // active OOT mode / render -> canvas / aspect / fps summary
    NSArray<NSString *> *_ootFpsValues;   // @[@"30", @"40", @"60", @"120"] on ProMotion, @[@"30", @"60"] on 60 Hz
#endif
    TOTKAdvancedView *_advancedView;   // open over this screen; this screen's controller polling waits meanwhile
    pp_metalfx _lastMfxOn;   // what "On" saves: the last On value (Scene, or Scene + screen from Advanced)
    BOOL _hasProfiles;       // the pane has the picture profile (the two Zelda games)
    NSArray<UIView *> *_controls;   // what the controller's focus moves through, top to bottom; the Play button last
    NSInteger _row;          // index into _controls
    NSTimer *_poll;
    BOOL _held, _done;       // a controller button or direction held since the last poll
    BOOL _hasPicture;        // the game's Settings pane has Full HD (docked): the picture row is shown
    BOOL _hasScene;          // and a docked scene row: 1080p comes as original and HD
    BOOL _hasResolution;     // the game's own width x height parameter
    BOOL _hasOotResolution;  // Ocarina of Time: the Mac's resolution entries 0-3 (OOT_RESOLUTION, settings_map.c oot_picture_build)
    NSString *_sceneKey;     // that row's key: TOTK_BOTW_SCENE (Breath of the Wild) or TOTK_DOCKED_SCENE (Tears of the Kingdom)
}

- (instancetype)initWithFrame:(CGRect)frame onStart:(void (^)(void))onStart {
    if (!(self = [super initWithFrame:frame])) return nil;
    _onStart = [onStart copy];
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    CAGradientLayer *bg = [CAGradientLayer layer];
    bg.colors = @[(id)[UIColor colorWithRed:0.10 green:0.11 blue:0.15 alpha:1].CGColor, (id)[UIColor colorWithRed:0.04 green:0.05 blue:0.07 alpha:1].CGColor];
    bg.frame = self.bounds; bg.needsDisplayOnBoundsChange = YES;
    [self.layer addSublayer:bg];

    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    NSString *name = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?: @"Game";

    UIImageView *icon = [[UIImageView alloc] initWithImage:[self appIcon]];
    icon.layer.cornerRadius = 28; icon.layer.cornerCurve = kCACornerCurveContinuous; icon.clipsToBounds = YES;
    icon.contentMode = UIViewContentModeScaleAspectFill; icon.backgroundColor = [UIColor colorWithWhite:1 alpha:0.08];
    [icon.widthAnchor constraintEqualToConstant:128].active = YES; [icon.heightAnchor constraintEqualToConstant:128].active = YES;

    UILabel *title = [UILabel new];
    title.text = name; title.font = [UIFont systemFontOfSize:34 weight:UIFontWeightBold]; title.textColor = UIColor.whiteColor;
    title.adjustsFontSizeToFitWidth = YES; title.minimumScaleFactor = 0.6;

    /* The pane's docked scene row (Breath of the Wild: TOTK_BOTW_SCENE, build_ipa.py botw_pane; Tears of the Kingdom:
       TOTK_DOCKED_SCENE, settings_map.c totk_docked_scene): 1080p original is the Switch's 1600x900 scene upscaled to
       1920x1080, 1080p HD the scene at 1920x1080. */
    _sceneKey = [self settingsPaneHas:@"TOTK_BOTW_SCENE"] ? @"TOTK_BOTW_SCENE" : [self settingsPaneHas:@"TOTK_DOCKED_SCENE"] ? @"TOTK_DOCKED_SCENE" : nil;
    _hasScene = _sceneKey != nil;
    _hasResolution = [self settingsPaneHas:@"TOTK_OUTPUT_RES"];
    _picture = _hasScene
        ? [[UISegmentedControl alloc] initWithItems:@[T(@"720p（掌机）", @"720p (handheld)"), T(@"1080p 原始", @"1080p original"), T(@"1080p 高清", @"1080p HD")]]
        : [[UISegmentedControl alloc] initWithItems:@[T(@"720p（掌机）", @"720p (handheld)"), T(@"1080p（底座）", @"1080p (docked)")]];
    _picture.selectedSegmentIndex = ![d boolForKey:@"TOTK_DOCKED"] ? 0 : _hasScene && [[d stringForKey:_sceneKey] isEqualToString:@"1920x1080"] ? 2 : 1;
    if (_hasResolution) {
        _picture = [[UISegmentedControl alloc] initWithItems:@[@"540p", @"720p", @"1080p", T(@"自定义…", @"Custom…")]];
        NSString *size=[d stringForKey:@"TOTK_OUTPUT_RES"] ?: @"960x540";
        _picture.selectedSegmentIndex=[size isEqualToString:@"960x540"]?0:[size isEqualToString:@"1280x720"]?1:[size isEqualToString:@"1920x1080"]?2:3;
    }
    _hasOotResolution = [self settingsPaneHas:@"OOT_RESOLUTION"];
    if (_hasOotResolution) {   // the Mac's resolution row (user 2026-11-09), the lowest by default
        _picture = [[UISegmentedControl alloc] initWithItems:@[T(@"720p（480p 放大）", @"720p (from 480p)"), T(@"720p（原生）", @"720p (native)"),
                                                                T(@"1080p（720p 放大）", @"1080p (from 720p)"), T(@"1080p（原生）", @"1080p (native)")]];
        _picture.apportionsSegmentWidthsByContent = YES;
        _picture.selectedSegmentIndex = MAX(0, MIN(3, ([d stringForKey:@"OOT_RESOLUTION"] ?: @"0").integerValue));
    }
#ifdef GAME_OOT
    if (_hasOotResolution) {
        BOOL proMotion = runtime_ios_screen_max_hz() >= 120;
        _ootFpsValues = proMotion ? @[@"30", @"40", @"60", @"120"] : @[@"30", @"60"];
        NSArray<NSString *> *fpsTitles = proMotion ? @[@"30 fps", @"40 fps", @"60 fps", @"120 fps"]
                                                   : @[@"30 fps", @"60 fps"];
        _fps = [[UISegmentedControl alloc] initWithItems:fpsTitles];
        _fps.apportionsSegmentWidthsByContent = YES;
        [self syncOotFpsSegment];
    } else
#endif
    {
        _fps = [[UISegmentedControl alloc] initWithItems:@[@"30 fps", @"60 fps"]];
        _fps.selectedSegmentIndex = [[d stringForKey:@"TOTK_PHONE_FPS"] isEqualToString:@"30"] ? 0 : 1;
    }
    for (UISegmentedControl *s in @[_picture, _fps]) {
        s.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
        if (!(_hasOotResolution && (s == _picture
#ifdef GAME_OOT
                                    || s == _fps
#endif
                                    ))) {
            [s.widthAnchor constraintEqualToConstant:(_hasScene || _hasResolution) && s == _picture ? 420 : 340].active = YES;   // picture presets need the room
        }
        SEL action = (s == _picture && _hasResolution) ? @selector(resolutionChanged:)
                   : (s == _picture && _hasOotResolution) ? @selector(ootPictureChanged)
#ifdef GAME_OOT
                   : (s == _fps && _hasOotResolution) ? @selector(ootFpsChanged)
#endif
                   : @selector(changed);
        [s addTarget:self action:action forControlEvents:UIControlEventValueChanged];
    }
    UIStackView *pictureRow = [self row:T(@"画面", @"Picture") control:_picture];
    UIStackView *fpsRow = [self row:T(@"帧率", @"Frame rate") control:_fps];
    _hasPicture = _hasResolution || _hasOotResolution || [self settingsPaneHas:@"TOTK_DOCKED"];
    /* Tears of the Kingdom and Breath of the Wild (user 2026-11-17): the picture
       profiles, a line on what the chosen one does, MetalFX on its own row (it never changes the profile), Advanced. */
    _hasProfiles = [self settingsPaneHas:@"TOTK_PICTURE_PROFILE"];
    UIStackView *profileRow = nil, *metalfxRow = nil;
    UILabel *mfxNote = nil;
    if (_hasProfiles) {
        pp_profile profile; pp_metalfx mfx;
        totk_current_picture(&profile, &mfx);
        NSMutableArray *items = [@[T(@"品质", @"Quality"), T(@"性能", @"Performance"), T(@"省电", @"Economy")] mutableCopy];
        if (totk_has_custom_picture() || profile == PP_CUSTOM) [items addObject:T(@"自定义", @"Custom")];
        _profile = [[UISegmentedControl alloc] initWithItems:items];
        _profile.selectedSegmentIndex = profile == PP_CUSTOM && items.count < 4 ? PP_PERFORMANCE : (NSInteger)profile;
        _metalfx = [[UISegmentedControl alloc] initWithItems:@[T(@"关", @"Off"), mfx == PP_MFX_SCREEN ? T(@"开（到屏幕）", @"On (to the screen)") : T(@"开", @"On")]];
        _metalfx.selectedSegmentIndex = mfx == PP_MFX_OFF ? 0 : 1;
        _lastMfxOn = mfx == PP_MFX_SCREEN ? PP_MFX_SCREEN : PP_MFX_SCENE;
#if SHELL_PORT   // no scene stage of its own: MetalFX on is the canvas to the screen
        _lastMfxOn = PP_MFX_SCREEN;
#endif
        for (UISegmentedControl *c in @[_profile, _metalfx]) {
            c.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
            [c.widthAnchor constraintEqualToConstant:c == _profile ? 460 : 340].active = YES;
        }
        [_profile addTarget:self action:@selector(profileChanged) forControlEvents:UIControlEventValueChanged];
        [_metalfx addTarget:self action:@selector(metalfxChanged) forControlEvents:UIControlEventValueChanged];
        profileRow = [self row:T(@"画面", @"Picture") control:_profile];
        metalfxRow = [self row:@"MetalFX" control:_metalfx];
        _profileNote = [UILabel new];
        mfxNote = [UILabel new];
#if SHELL_PORT
        mfxNote.text = T(@"MetalFX 把画面放大到屏幕：更清晰，更耗 GPU。", @"MetalFX enlarges the picture to the screen: sharper, heavier on the GPU.");
#else
        mfxNote.text = T(@"MetalFX 放大场景：更清晰，几乎不耗性能。", @"MetalFX upscales the scene: sharper, at almost no cost.");
#endif
        for (UILabel *l in @[_profileNote, mfxNote]) {
            l.font = [UIFont systemFontOfSize:13]; l.textColor = [UIColor colorWithWhite:0.6 alpha:1];
            l.numberOfLines = 0; l.textAlignment = NSTextAlignmentCenter;
            [l.widthAnchor constraintLessThanOrEqualToConstant:520].active = YES;
        }
        UIButtonConfiguration *ac = [UIButtonConfiguration plainButtonConfiguration];
        ac.title = T(@"进阶 ›", @"Advanced ›"); ac.baseForegroundColor = [UIColor colorWithRed:0.45 green:0.75 blue:1.0 alpha:1];
        _advanced = [UIButton buttonWithConfiguration:ac primaryAction:nil];
        [_advanced addTarget:self action:@selector(openAdvanced) forControlEvents:UIControlEventTouchUpInside];
        [self showProfile];
    }
    if (_hasOotResolution && !_advanced) {
        UIButtonConfiguration *ac = [UIButtonConfiguration plainButtonConfiguration];
        ac.title = T(@"进阶 ›", @"Advanced ›"); ac.baseForegroundColor = [UIColor colorWithRed:0.45 green:0.75 blue:1.0 alpha:1];
        _advanced = [UIButton buttonWithConfiguration:ac primaryAction:nil];
        [_advanced addTarget:self action:@selector(openAdvanced) forControlEvents:UIControlEventTouchUpInside];
    }

    UILabel *note = [UILabel new];
    if (_hasOotResolution) {
#ifdef GAME_OOT
        _ootNote = note;
        [self syncOotSelection];
#else
        note.text = T(@"和 Mac 相同的分辨率档位（不含 2K），默认最低的 720p（480p 放大）。也可以在“设置”App 里改。保留原始贴图及完整 mip。",
                      @"The Mac's resolution entries (without 2K); the lowest, 720p from 480p, by default. The Settings app has them too. Original textures and full mip chains are preserved.");
#endif
    } else if (_hasResolution)
        note.text = T(@"默认 540p（960×540）。自定义宽×高可在这里或“设置”App 中修改。保留原始贴图及完整 mip。",
                      @"540p (960×540) by default. Enter a custom width × height here or in Settings. Original textures and full mip chains are preserved.");
    else if (_hasScene)
        note.text = T(@"1080p 原始：输出 1920×1080，画面 1600×900，和 Switch 底座一样。1080p 高清：画面也是 1920×1080，更清晰也更吃性能。设置也可以在“设置”App 里改。",
                      @"1080p original: 1920×1080 output with a 1600×900 scene, as the Switch docked. 1080p HD: the scene at 1920×1080 too, sharper and heavier. The Settings app has these choices too.");
    else   // a pane without the scene row keeps the docked scene at 1600x900 (main.m apply_display_settings)
        note.text = T(@"1080p：输出 1920×1080，画面 1600×900，和 Switch 底座一样，更清晰也更吃性能。设置也可以在“设置”App 里改。",
                      @"1080p: 1920×1080 output with a 1600×900 scene, as the Switch docked; sharper and heavier. The Settings app has these choices too.");
    note.font = [UIFont systemFontOfSize:13]; note.textColor = [UIColor colorWithWhite:0.6 alpha:1];
    note.numberOfLines = 0; note.textAlignment = NSTextAlignmentCenter;
    [note.widthAnchor constraintLessThanOrEqualToConstant:520].active = YES;

    UIButtonConfiguration *cfg = [UIButtonConfiguration filledButtonConfiguration];
    cfg.title = T(@"开始游戏", @"Play"); cfg.image = [UIImage systemImageNamed:@"play.fill"]; cfg.imagePadding = 8;
    cfg.baseBackgroundColor = [UIColor colorWithRed:0.10 green:0.63 blue:1.0 alpha:1]; cfg.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
    cfg.contentInsets = NSDirectionalEdgeInsetsMake(14, 40, 14, 40);
    cfg.titleTextAttributesTransformer = ^NSDictionary *(NSDictionary *a) {
        NSMutableDictionary *m = a.mutableCopy; m[NSFontAttributeName] = [UIFont systemFontOfSize:20 weight:UIFontWeightSemibold]; return m; };
    _start = [UIButton buttonWithConfiguration:cfg primaryAction:[UIAction actionWithHandler:^(UIAction *a) { (void)a; [self start]; }]];

    /* The icon only on an iPad: on an iPhone in landscape the rows did not fit with it (user 2026-11-01). */
    NSMutableArray<UIView *> *rows = [NSMutableArray arrayWithObject:title];
    if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) [rows insertObject:icon atIndex:0];
    if (_hasProfiles) [rows addObjectsFromArray:@[profileRow, _profileNote, metalfxRow, mfxNote, _advanced, _start]];
    else if (_hasOotResolution) [rows addObjectsFromArray:@[pictureRow, fpsRow, note, _advanced, _start]];
    else [rows addObjectsFromArray:_hasPicture ? @[pictureRow, fpsRow, note, _start] : @[fpsRow, _start]];
    _controls = _hasProfiles ? @[_profile, _metalfx, _advanced, _start]
              : _hasOotResolution ? @[_picture, _fps, _advanced, _start]
              : _hasPicture ? @[_picture, _fps, _start] : @[_fps, _start];
    _row = (NSInteger)_controls.count - 1;   // the focus starts on Play
    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:rows];
    stack.axis = UILayoutConstraintAxisVertical; stack.alignment = UIStackViewAlignmentCenter; stack.spacing = 18;
    [stack setCustomSpacing:28 afterView:title];
    if ([rows containsObject:note]) [stack setCustomSpacing:26 afterView:note];
    if (_hasProfiles) [stack setCustomSpacing:26 afterView:mfxNote];
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    /* In a scroll view: the profile rows are taller than an iPhone in landscape (final review 2026-11-18). Centred while
       they fit, scrolled when they do not. */
    UIScrollView *scroll = [UIScrollView new];
    scroll.translatesAutoresizingMaskIntoConstraints = NO;
    [scroll addSubview:stack]; [self addSubview:scroll];
    UILayoutGuide *content = scroll.contentLayoutGuide, *visible = scroll.frameLayoutGuide, *safe = self.safeAreaLayoutGuide;
    NSLayoutConstraint *fill = [content.heightAnchor constraintEqualToAnchor:visible.heightAnchor]; fill.priority = UILayoutPriorityDefaultLow;
    [NSLayoutConstraint activateConstraints:@[
        [scroll.topAnchor constraintEqualToAnchor:safe.topAnchor], [scroll.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor],
        [scroll.leadingAnchor constraintEqualToAnchor:self.leadingAnchor], [scroll.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        [content.widthAnchor constraintEqualToAnchor:visible.widthAnchor],
        [content.heightAnchor constraintGreaterThanOrEqualToAnchor:visible.heightAnchor], fill,
        [stack.centerXAnchor constraintEqualToAnchor:content.centerXAnchor],
        [stack.centerYAnchor constraintEqualToAnchor:content.centerYAnchor],
        [stack.topAnchor constraintGreaterThanOrEqualToAnchor:content.topAnchor constant:16],
        [stack.bottomAnchor constraintLessThanOrEqualToAnchor:content.bottomAnchor constant:-16],
        [stack.leadingAnchor constraintGreaterThanOrEqualToAnchor:safe.leadingAnchor constant:24]]];
    if (_hasOotResolution) {
        NSLayoutConstraint *ootPrefW = [_picture.widthAnchor constraintEqualToConstant:600];
        ootPrefW.priority = UILayoutPriorityDefaultHigh;
        [NSLayoutConstraint activateConstraints:@[
            ootPrefW,
            [_picture.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-154]]];
#ifdef GAME_OOT
        NSLayoutConstraint *fpsPrefW = [_fps.widthAnchor constraintEqualToConstant:_ootFpsValues.count > 2 ? 420 : 340];
        fpsPrefW.priority = UILayoutPriorityDefaultHigh;
        [NSLayoutConstraint activateConstraints:@[
            fpsPrefW,
            [_fps.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-154]]];
#endif
    }
    [self focus];
    [self startPolling];
    return self;
}

- (void)startPolling {
    __weak TOTKStartView *weak = self;
    _poll = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) { (void)t; [weak pollController]; }];
}

/* Whether the app's Settings pane offers a setting: the start screen shows only what the Settings app has. */
- (BOOL)settingsPaneHas:(NSString *)key {
    NSString *path = [NSBundle.mainBundle pathForResource:@"Root" ofType:@"plist" inDirectory:@"Settings.bundle"];
    for (NSDictionary *spec in [NSDictionary dictionaryWithContentsOfFile:path][@"PreferenceSpecifiers"] ?: @[])
        if ([spec[@"Key"] isEqualToString:key]) return YES;
    return NO;
}

- (void)layoutSubviews { [super layoutSubviews]; self.layer.sublayers.firstObject.frame = self.bounds; }

- (UIStackView *)row:(NSString *)label control:(UIView *)control {
    UILabel *l = [UILabel new];
    l.text = label; l.font = [UIFont systemFontOfSize:17 weight:UIFontWeightMedium]; l.textColor = [UIColor colorWithWhite:0.85 alpha:1];
    [l.widthAnchor constraintEqualToConstant:90].active = YES;
    UIStackView *s = [[UIStackView alloc] initWithArrangedSubviews:@[l, control]];
    s.spacing = 16; s.alignment = UIStackViewAlignmentCenter;
    return s;
}

/* The home screen icon the build put in the app (build_ipa.py: the game's own). */
- (UIImage *)appIcon {
    NSDictionary *icons = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleIcons"];
    NSString *file = [icons[@"CFBundlePrimaryIcon"][@"CFBundleIconFiles"] lastObject];
    UIImage *image = file ? [UIImage imageNamed:file] : nil;
    return image ?: [UIImage imageNamed:@"AppIcon"] ?: [UIImage systemImageNamed:@"gamecontroller.fill"];
}

- (void)ootPictureChanged {
    if (!_hasOotResolution || _picture.selectedSegmentIndex < 0) return;
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    NSString *pick = [NSString stringWithFormat:@"%ld", (long)_picture.selectedSegmentIndex];
    [d setObject:pick forKey:@"OOT_RESOLUTION"];
#ifdef GAME_OOT
    const char *renderStr = NULL, *upscaleStr = NULL;
    if (oot_ios_legacy_resolution_to_decoupled(pick.UTF8String, &renderStr, &upscaleStr)) {
        [d setObject:@(renderStr) forKey:@"OOT_RENDER_RES"];
        [d setObject:@(upscaleStr) forKey:@"OOT_UPSCALE_TO"];
        [d setObject:pick forKey:@"OOT_RESOLUTION_SYNCED"];
    }
    [self showOotSummary];
#endif
}

#ifdef GAME_OOT
- (void)ootFpsChanged {
    if (!_hasOotResolution || _fps.selectedSegmentIndex < 0 ||
        (NSUInteger)_fps.selectedSegmentIndex >= _ootFpsValues.count) return;
    NSString *val = _ootFpsValues[(NSUInteger)_fps.selectedSegmentIndex];
    [NSUserDefaults.standardUserDefaults setObject:val forKey:@"TOTK_PHONE_FPS"];
    [self showOotSummary];
}
#endif

- (void)changed {
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    if (_hasOotResolution) {
        /* OOT picture settings are written only by ootPictureChanged and TOTKAdvancedView so FPS toggles and Play
           never overwrite custom 1440p or Settings.app selections. */
#ifdef GAME_OOT
        /* OOT frame-rate selection is written by ootFpsChanged / TOTKAdvancedView; never clobber 40/120 on Play. */
        return;
#endif
    } else if (_hasResolution) {
        if(_picture.selectedSegmentIndex>=0 && _picture.selectedSegmentIndex<3) [d setObject:@[@"960x540",@"1280x720",@"1920x1080"][_picture.selectedSegmentIndex] forKey:@"TOTK_OUTPUT_RES"];
    } else [d setBool:_picture.selectedSegmentIndex >= 1 forKey:@"TOTK_DOCKED"];
    if (_hasScene && _picture.selectedSegmentIndex >= 1)   // 720p keeps the docked scene the player chose last
        [d setObject:_picture.selectedSegmentIndex == 2 ? @"1920x1080" : @"1600x900" forKey:_sceneKey];
    [d setObject:_fps.selectedSegmentIndex == 0 ? @"30" : @"60" forKey:@"TOTK_PHONE_FPS"];
}

/* The chosen profile, and what it does (user 2026-11-17); Custom says what its combination is. */
- (pp_profile)chosenProfile { return (pp_profile)_profile.selectedSegmentIndex; }
- (void)profileChanged { totk_choose_profile([self chosenProfile]); [self showProfile]; }
- (void)metalfxChanged {
    totk_choose_metalfx(_metalfx.selectedSegmentIndex == 0 ? PP_MFX_OFF : _lastMfxOn);
    [_metalfx setTitle:_lastMfxOn == PP_MFX_SCREEN ? T(@"开（到屏幕）", @"On (to the screen)") : T(@"开", @"On") forSegmentAtIndex:1];
}
- (void)openAdvanced {
    if (_advancedView || _done) return;
    [_poll invalidate]; _poll = nil;
    __weak TOTKStartView *weak = self;
    _advancedView = [[TOTKAdvancedView alloc] initWithFrame:self.bounds onBack:^{ [weak closeAdvanced]; }
                                                    onStart:^{ [weak closeAdvanced]; [weak start]; }];
    [self addSubview:_advancedView];
}
/* Back from Advanced: the profile may now be Custom and MetalFX another value. */
- (void)closeAdvanced {
    [_advancedView removeFromSuperview]; _advancedView = nil;
    if (_hasProfiles) {
        pp_profile profile; pp_metalfx mfx;
        totk_current_picture(&profile, &mfx);
        if (profile == PP_CUSTOM && _profile.numberOfSegments < 4) [_profile insertSegmentWithTitle:T(@"自定义", @"Custom") atIndex:3 animated:NO];
        _profile.selectedSegmentIndex = (NSInteger)profile;
        if (mfx != PP_MFX_OFF) _lastMfxOn = mfx;
        [_metalfx setTitle:_lastMfxOn == PP_MFX_SCREEN ? T(@"开（到屏幕）", @"On (to the screen)") : T(@"开", @"On") forSegmentAtIndex:1];
        _metalfx.selectedSegmentIndex = mfx == PP_MFX_OFF ? 0 : 1;
        [self showProfile];
    }
#ifdef GAME_OOT
    if (_hasOotResolution) [self syncOotSelection];
#endif
    _held = YES;   // the button that closed Advanced is still down
    if (!_done) [self startPolling];
}
#ifdef GAME_OOT
- (void)ootCurrentRender:(const char **)renderOut upscale:(const char **)upscaleOut {
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    NSString *savedPick = [d stringForKey:@"OOT_RESOLUTION"];
    NSString *syncedPick = [d stringForKey:@"OOT_RESOLUTION_SYNCED"];
    NSString *savedRender = [d stringForKey:@"OOT_RENDER_RES"];
    NSString *savedUpscale = [d stringForKey:@"OOT_UPSCALE_TO"];
    BOOL paneChanged = savedPick.length && syncedPick.length && ![savedPick isEqualToString:syncedPick];
    if (!paneChanged && (savedRender.length || savedUpscale.length)) {
        *renderOut = savedRender.UTF8String;
        *upscaleOut = savedUpscale.UTF8String;
        return;
    }
    NSString *pick = savedPick ?: @"0";
    if (!oot_ios_legacy_resolution_to_decoupled(pick.UTF8String, renderOut, upscaleOut))
        oot_ios_legacy_resolution_to_decoupled("0", renderOut, upscaleOut);
}
- (void)syncOotFpsSegment {
    if (!_ootFpsValues.count) return;
    NSString *saved = [NSUserDefaults.standardUserDefaults stringForKey:@"TOTK_PHONE_FPS"] ?: @"60";
    NSUInteger idx = [_ootFpsValues indexOfObject:saved];
    if (idx == NSNotFound) {
        idx = [_ootFpsValues indexOfObject:@"60"];
        if (idx == NSNotFound) idx = _ootFpsValues.count - 1;
    }
    _fps.selectedSegmentIndex = (NSInteger)idx;
}
- (void)syncOotSelection {
    const char *renderStr = NULL, *upscaleStr = NULL;
    [self ootCurrentRender:&renderStr upscale:&upscaleStr];
    const char *legacy = oot_ios_decoupled_to_legacy_resolution(renderStr, upscaleStr);
    _picture.selectedSegmentIndex = legacy ? (NSInteger)(legacy[0] - '0') : UISegmentedControlNoSegment;
    [self syncOotFpsSegment];
    [self showOotSummary];
}
- (void)showOotSummary {
    if (!_ootNote) return;
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    BOOL envOverride = NO;
    const char *renderStr = NULL, *upscaleStr = NULL;
    const char *envRes = oot_ios_env_resolution();
    if (envRes) {
        envOverride = YES;
        if (!oot_ios_legacy_resolution_to_decoupled(envRes, &renderStr, &upscaleStr))
            oot_ios_legacy_resolution_to_decoupled("0", &renderStr, &upscaleStr);
    } else {
        [self ootCurrentRender:&renderStr upscale:&upscaleStr];
    }
    const char *envOp = oot_ios_env_operation_mode();
    int docked;
    if (envOp && *envOp) {
        envOverride = YES;
        docked = !strcmp(envOp, "docked") ? 1 : 0;
    } else {
        docked = [[d stringForKey:@"OOT_OPERATION_MODE"] isEqualToString:@"docked"] ? 1 : 0;
    }
    const char *envAspect = getenv("OOT_ASPECT");
    int aspect169 = [d boolForKey:@"OOT_ASPECT_169"] ? 1 : 0;
    NSString *aspectText;
    if (envAspect && *envAspect) {
        envOverride = YES;
        if (!strcmp(envAspect, "0") || !strcmp(envAspect, "16:9")) aspectText = @"16:9";
        else if (!strcmp(envAspect, "fill") || !strcmp(envAspect, "auto") || !strcmp(envAspect, "screen"))
            aspectText = T(@"填满", @"Fill");
        else aspectText = @(envAspect);
    } else {
        aspectText = aspect169 ? @"16:9" : T(@"填满", @"Fill");
    }
    oot_ios_picture_env env;
    oot_ios_picture_env_build(renderStr, upscaleStr, docked, aspect169, &env);
    const char *envFps = oot_ios_env_fps();
    if (envFps) envOverride = YES;
    NSString *fpsPick = envFps ? @(envFps) : ([d stringForKey:@"TOTK_PHONE_FPS"] ?: @"60");
    int maxHz = runtime_ios_screen_max_hz();
    oot_ios_frame_env fenv;
    if (!oot_ios_frame_env_build(fpsPick.UTF8String, maxHz, &fenv))
        oot_ios_frame_env_build("60", maxHz, &fenv);
    NSString *modeText = docked ? T(@"底座", @"Docked") : T(@"掌机", @"Handheld");
    NSString *resText = env.render_h == env.canvas_h
        ? [NSString stringWithFormat:T(@"%up 原生", @"%up native"), env.render_h]
        : [NSString stringWithFormat:T(@"%up → %up (MetalFX)", @"%up → %up (MetalFX)"), env.render_h, env.canvas_h];
    NSString *fpsText = [NSString stringWithFormat:@"%d fps", fenv.effective_fps];
    NSString *envSuffix = envOverride ? T(@"（环境变量）", @" (env)") : @"";
    _ootNote.text = [NSString stringWithFormat:
        T(@"当前：%@ · %@ · %@ · %@%@。可在“进阶”里调整 1440p、底座模式、帧率与画面比例。",
          @"Active: %@ · %@ · %@ · %@%@. Use Advanced for 1440p, Docked mode, frame rate, and aspect ratio."),
        modeText, resText, aspectText, fpsText, envSuffix];
}
#endif
- (void)showProfile {
    pp_picture pic = totk_current_picture(NULL, NULL);
#if SHELL_PORT   /* a port: no scene size or edge smoothing (port_features.h); Animal Crossing's 60 is the 60 FPS mod */
    {
#if SHELL_FPS_CHOICE
        NSString *f30 = @", 30 fps", *f60 = T(@", 60 fps（60 帧补丁）", @", 60 fps (the 60 FPS mod)");
#else
        NSString *f30 = @"", *f60 = @"";
#endif
        switch ([self chosenProfile]) {
        case PP_QUALITY: _profileNote.text = [NSString stringWithFormat:T(@"1080p 底座模式%@。最清晰；会发热。", @"1080p docked%@. The sharpest; runs warm."), f30]; return;
        case PP_PERFORMANCE: _profileNote.text = [NSString stringWithFormat:T(@"720p 掌机模式%@。流畅。", @"720p handheld%@. Smooth."), f60]; return;
        case PP_ECONOMY: _profileNote.text = [NSString stringWithFormat:T(@"720p 掌机模式%@。发热最少，最省电。", @"720p handheld%@. The coolest, easiest on the battery."), f30]; return;
        default: {
            NSMutableArray<NSString *> *parts = [NSMutableArray arrayWithObject:pic.mode == PP_DOCKED ? T(@"1080p 底座", @"1080p docked") : T(@"720p 掌机", @"720p handheld")];
            if (SHELL_FPS_CHOICE) [parts addObject:[NSString stringWithFormat:@"%d fps", pic.fps]];
            _profileNote.text = [NSString stringWithFormat:T(@"自定义：%@。在“进阶”里修改。", @"Custom: %@. Change it under Advanced."),
                                 [parts componentsJoinedByString:@" · "]];
            return;
        } }
    }
#endif
    switch ([self chosenProfile]) {
    case PP_QUALITY:
        _profileNote.text = T(@"1080p，场景 1600×900，边缘平滑，30 fps。最清晰；会发热。",
                              @"1080p with a 1600×900 scene, smooth edges, 30 fps. The sharpest; runs warm."); break;
    case PP_PERFORMANCE: {   /* the game's own handheld scene: 960x540, 1280x720 on Tears of the Kingdom 1.0 / 1.2.1 (after PR #2287) */
        pp_picture perf; pp_profile_picture(PP_PERFORMANCE, &perf);
        unsigned w = pp_scene_effective(&perf, PP_THIS_GAME);
        _profileNote.text = [NSString stringWithFormat:T(@"720p，场景 %u×%u，60 fps。流畅、均衡。", @"720p with a %u×%u scene, 60 fps. Smooth and balanced."),
                             w, w * 9 / 16]; break; }
    case PP_ECONOMY:
        _profileNote.text = T(@"720p，场景 640×360，30 fps。发热最少，最省电。",
                              @"720p with a 640×360 scene, 30 fps. The coolest, easiest on the battery."); break;
    default: {
        unsigned w = pp_scene_effective(&pic, PP_THIS_GAME);
        NSMutableArray<NSString *> *parts = [NSMutableArray arrayWithObjects:
            pic.mode == PP_DOCKED ? T(@"1080p 底座", @"1080p docked") : @"720p",
            [NSString stringWithFormat:T(@"场景 %u×%u%@", @"%u×%u scene%@"), w, w * 9 / 16,
             pic.scene_w > w ? T(@"（掌机上限）", @" (the handheld limit)") : @""],
            [NSString stringWithFormat:@"%d fps", pic.fps], nil];
        if (pic.taa) [parts addObject:T(@"边缘平滑", @"smooth edges")];
        _profileNote.text = [NSString stringWithFormat:T(@"自定义：%@。在“进阶”里修改。", @"Custom: %@. Change it under Advanced."),
                             [parts componentsJoinedByString:@" · "]];
    } }
}

- (void)resolutionChanged:(UISegmentedControl *)sender {
    if(sender.selectedSegmentIndex!=3) { [self changed]; return; }
    NSUserDefaults *d=NSUserDefaults.standardUserDefaults;
    UIAlertController *a=[UIAlertController alertControllerWithTitle:T(@"自定义分辨率",@"Custom resolution")
        message:T(@"输入宽x高，例如 960x540 或 1280x720。",@"Enter widthxheight, such as 960x540 or 1280x720.") preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField *t){
        t.text=[d stringForKey:@"TOTK_OUTPUT_RES"] ?: @"960x540";
        t.autocapitalizationType=UITextAutocapitalizationTypeNone;t.autocorrectionType=UITextAutocorrectionTypeNo;t.keyboardType=UIKeyboardTypeASCIICapable;
        t.accessibilityLabel=T(@"渲染分辨率",@"Render resolution");
    }];
    [a addAction:[UIAlertAction actionWithTitle:T(@"取消",@"Cancel") style:UIAlertActionStyleCancel handler:^(UIAlertAction *action){
        (void)action;NSString *s=[d stringForKey:@"TOTK_OUTPUT_RES"];
        sender.selectedSegmentIndex=[s isEqualToString:@"960x540"]?0:[s isEqualToString:@"1280x720"]?1:[s isEqualToString:@"1920x1080"]?2:3;
    }]];
    [a addAction:[UIAlertAction actionWithTitle:T(@"使用",@"Use") style:UIAlertActionStyleDefault handler:^(UIAlertAction *action){
        (void)action;unsigned w,h;NSString *s=[a.textFields.firstObject.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if(!ns2_parse_resolution(s.UTF8String,&w,&h)) {
            a.textFields.firstObject.text=@"960x540";
            sender.selectedSegmentIndex=0;[self changed];
            UIAlertController *error=[UIAlertController alertControllerWithTitle:T(@"分辨率格式无效",@"Invalid resolution")
                message:T(@"请输入宽x高，每边 1–16384，例如 1280x720。已恢复 540p。",@"Use widthxheight, each 1–16384, such as 1280x720. Restored 540p.") preferredStyle:UIAlertControllerStyleAlert];
            [error addAction:[UIAlertAction actionWithTitle:T(@"好",@"OK") style:UIAlertActionStyleDefault handler:nil]];
            [self.window.rootViewController presentViewController:error animated:YES completion:nil];return;
        }
        [d setObject:[NSString stringWithFormat:@"%ux%u",w,h] forKey:@"TOTK_OUTPUT_RES"];
        sender.selectedSegmentIndex=(w==960&&h==540)?0:(w==1280&&h==720)?1:(w==1920&&h==1080)?2:3;
    }]];
    [self.window.rootViewController presentViewController:a animated:YES completion:nil];
}

- (void)start {
    if (_done) return;
    _done = YES;
    [_poll invalidate]; _poll = nil;
    if (!_hasProfiles) [self changed];   // the profile and MetalFX are saved as they change
    void (^go)(void) = _onStart; _onStart = nil;
    [UIView animateWithDuration:0.25 animations:^{ self.alpha = 0; } completion:^(BOOL f) { (void)f; [self removeFromSuperview]; }];
    if (go) go();
}

/* The controller's focus: a ring around the row it moves. */
- (void)focus {
    for (NSUInteger i = 0; i < _controls.count; i++) {
        _controls[i].layer.borderWidth = (NSInteger)i == _row ? 2 : 0;
        _controls[i].layer.borderColor = [UIColor colorWithRed:0.10 green:0.63 blue:1.0 alpha:1].CGColor;
        _controls[i].layer.cornerRadius = _controls[i] == _start ? 26 : 9;
    }
    /* bring the focused row into view: the profile rows are taller than an iPhone in landscape (after PR #2287) */
    if (_row >= 0 && _row < (NSInteger)_controls.count) {
        UIView *v = _controls[_row], *s = v.superview;
        while (s && ![s isKindOfClass:UIScrollView.class]) s = s.superview;
        if (s) [(UIScrollView *)s scrollRectToVisible:[v convertRect:CGRectInset(v.bounds, 0, -24) toView:s] animated:YES];
    }
}

- (void)pollController {
    GCExtendedGamepad *g = GCController.current.extendedGamepad ?: GCController.controllers.firstObject.extendedGamepad;
    if (!g) return;
    float x = g.leftThumbstick.xAxis.value, y = g.leftThumbstick.yAxis.value;
    BOOL up = g.dpad.up.isPressed || y > 0.5, down = g.dpad.down.isPressed || y < -0.5;
    BOOL left = g.dpad.left.isPressed || x < -0.5, right = g.dpad.right.isPressed || x > 0.5;
    BOOL confirm = g.buttonA.isPressed || g.buttonMenu.isPressed;   // A or the menu button; B is back, never "Play" (after PR #1174)
    BOOL any = up || down || left || right || confirm;
    if (!any) { _held = NO; return; }
    if (_held) return;
    _held = YES;
    NSInteger last = (NSInteger)_controls.count - 1;   // the Play button
    UIView *at = _controls[_row];
    if (up) _row = MAX(0, _row - 1);
    else if (down) _row = MIN(last, _row + 1);
    else if ((left || right) && [at isKindOfClass:UISegmentedControl.class]) {
        UISegmentedControl *s = (UISegmentedControl *)at;
        s.selectedSegmentIndex = MAX(0, MIN((NSInteger)s.numberOfSegments - 1, s.selectedSegmentIndex + (right ? 1 : -1)));
        if (s == _profile) [self profileChanged];
        else if (s == _metalfx) [self metalfxChanged];
        else if (_hasResolution && s == _picture) [self resolutionChanged:s];
        else if (_hasOotResolution && s == _picture) [self ootPictureChanged];
#ifdef GAME_OOT
        else if (_hasOotResolution && s == _fps) [self ootFpsChanged];
#endif
        else [self changed];
    } else if (confirm && at == _advanced) { [self openAdvanced]; return; }
    else if (confirm && _row == last) { [self start]; return; }
    else if (confirm) _row = last;
    [self focus];
}
@end
