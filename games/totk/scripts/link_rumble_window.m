/* A window to feel and tune the rumble of Link's moves (runtime/link_moves.h) without playing them: a click plays one on a
   DualSense on a cable, through the game's own waveform (runtime/haptics_synth.h) at its strength setting; the sliders and
   the points change it, and Save writes link-rumble-moves.txt, which a running game reads within a second.
   Build and open: games/totk/scripts/link_rumble_window.sh. `--check` tests the list's text without a window or a
   controller; `--picture <file.png>` draws the window to a file. */
#import <Cocoa/Cocoa.h>
#import <CoreAudio/CoreAudio.h>
#import <IOKit/hid/IOHIDLib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include "../runtime/haptics_synth.h"
#include "../runtime/link_moves.h"

static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

/* ---- the list as text ---- */
static NSString *number(float v) { return [NSString stringWithFormat:@"%.4g", v]; }
static NSString *pulse_text(const RumblePulse *p) {
    NSMutableArray *out = [NSMutableArray array]; BOOL high = NO; NSString *last[2] = {nil, nil};   /* a frequency holds on: written as it changes */
    for (int i = 0; i < p->count; i++) high |= p->at[i].amp[1] > 0;
    for (int i = 0; i < p->count; i++) {
        const PulsePoint *o = &p->at[i];
        NSMutableString *s = [NSMutableString stringWithFormat:@"%@:", number(o->ms)];
        for (int k = 0; k <= high; k++) {
            NSString *hz = number(o->hz[k]); [s appendFormat:@"%@%@", k ? @"+" : @"", number(o->amp[k])];
            if (![hz isEqualToString:last[k]]) { [s appendFormat:@"@%@", hz]; last[k] = hz; }
        }
        if (o->flutter > 0) [s appendFormat:@"~%@%@", number(o->flutter), o->turns ? @"x" : @""];
        if (p->until > p->again && (o->ms == p->again || o->ms == p->until)) [s appendString:@"*"];
        [out addObject:s];
    }
    return [out componentsJoinedByString:@" "];
}
static NSString *list_text(const LinkMoves *m) {
    NSMutableString *s = [NSMutableString string];
    for (int i = 0; i < m->count; i++) [s appendFormat:@"%s %@\n", m->at[i].name, pulse_text(&m->at[i].pulse)];
    return s;
}
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
/* strength as it is felt (the waveform plays the root of an amplitude), pitch and length as factors */
static RumblePulse pulse_scaled(const RumblePulse *p, float strength, float pitch, float length) {
    RumblePulse r = *p;
    if (length > 5000 / rumble_pulse_length(p)) length = 5000 / rumble_pulse_length(p);
    for (int i = 0; i < r.count; i++) {
        PulsePoint *o = &r.at[i];
        for (int k = 0; k < 2; k++) { o->amp[k] = clampf(o->amp[k] * strength * strength, 0, 1); o->hz[k] = clampf(o->hz[k] * pitch, 40, 1250); }
        o->ms *= length; if (o->flutter > 0) o->flutter = clampf(o->flutter / length, 0.1f, 50);
    }
    r.again *= length; r.until *= length;
    RumblePulse again;   /* as the file will have it: its digits are fewer */
    return rumble_pulse_parse(pulse_text(&r).UTF8String, &again) ? again : *p;
}
static NSString *title_of(NSString *name) {
    static NSDictionary *titles;
    if (!titles) titles = @{@"ClimbJump": @"Climbing jump", @"SwimDash": @"Swim dash", @"SwimWaterfallUp": @"Waterfall", @"GuardJust": @"Perfect guard",
        @"ParaEquipOn": @"Paraglider opens", @"ParasailGlide": @"Gliding", @"ParasailGlideSageWind": @"Gliding with Tulin's gust", @"Fall": @"Falling", @"GlideStart": @"Skydive begins",
        @"Glide": @"Skydiving", @"Jump": @"Jump", @"BackFlip": @"Backflip", @"SideStep": @"Sidestep", @"Land": @"Landing", @"ClimbMove": @"Climbing", @"ClimbEd": @"Over the edge",
        @"ClimbSlip": @"Slipping", @"WallOff": @"Letting go of the wall", @"LadderUp": @"Up a ladder", @"LadderDown": @"Down a ladder", @"SwimMove": @"Swimming",
        @"SwimDiveLanding": @"Dive into water", @"SwimAttack": @"Swimming attack", @"SwimWaterfallJump": @"Top of the waterfall", @"SurfingOn": @"Onto the shield", @"SurfingSlide": @"Shield surfing",
        @"SurfingJump": @"Shield jump", @"SurfingLand": @"Shield landing", @"Hit": @"Hit lands", @"CutS1": @"First swing", @"CutS2": @"Second swing", @"CutS3": @"Third swing", @"CutS4": @"Fourth swing",
        @"CutSF": @"Last swing", @"CutDash": @"Running swing", @"CutJumpLand": @"Jump attack lands", @"CutJustRush": @"Flurry rush", @"CutJustFinish": @"Flurry rush finish",
        @"ChargeWait": @"Charging", @"ChargeAttack": @"Charged attack", @"ChargeLSwordSpin": @"Heavy weapon spin", @"BowShoot": @"Bow shot", @"GuardFailHit": @"Blocked hit",
        @"GuardBreak": @"Guard broken", @"DamageS": @"Light hit taken", @"DamageM": @"Medium hit taken", @"DamageL": @"Heavy hit taken", @"DamageShock": @"Electric shock",
        @"LandDamage": @"Hard landing", @"LiftUp": @"Lifting", @"LiftPut": @"Putting down", @"LiftThrow": @"Throwing", @"UltraHandStart": @"Ultrahand begins",
        @"UltraHandWait": @"Ultrahand", @"WarpHeightInJump": @"Ascend leaps", @"WarpHeightInDive": @"Ascend through rock", @"WarpHeightOut": @"Ascend comes out"};
    return titles[name] ?: name;
}
static NSString *section_of(NSString *n) {
    struct { NSString *starts, *section; } s[] = {{@"ClimbJump", @"Climbing"}, {@"Climb", @"Climbing"}, {@"Ladder", @"Climbing"}, {@"WallOff", @"Climbing"}, {@"Swim", @"Water"}, {@"Para", @"Air"}, {@"Glide", @"Air"},
        {@"Fall", @"Air"}, {@"Surfing", @"Shield surfing"}, {@"Hit", @"Attacking"}, {@"Cut", @"Attacking"}, {@"Charge", @"Attacking"}, {@"BowShoot", @"Attacking"}, {@"Guard", @"Defending"}, {@"Damage", @"Defending"},
        {@"LandDamage", @"Defending"}, {@"Lift", @"Hands"}, {@"UltraHand", @"Hands"}, {@"WarpHeight", @"Ascend"}};
    for (size_t i = 0; i < sizeof s / sizeof *s; i++) if ([n hasPrefix:s[i].starts]) return s[i].section;
    return @"On foot";
}

/* ---- the controller: its sound device, and its grips listening to sound (runtime/dualsense_haptics.h says why) ---- */
static HapticsSide side[2]; static double rate = 48000; static _Atomic float gain = 1;
static AudioObjectID device; static AudioDeviceIOProcID proc; static NSMutableArray *grips; static IOHIDManagerRef hids;
static RumblePulse playing; static double playedMs; static BOOL on, held;   /* playLock */
static pthread_mutex_t playLock = PTHREAD_MUTEX_INITIALIZER;
static OSStatus property(AudioObjectID o, AudioObjectPropertySelector s, AudioObjectPropertyScope scope, void *out, UInt32 size) {
    AudioObjectPropertyAddress a = {s, scope, kAudioObjectPropertyElementMain}; return AudioObjectGetPropertyData(o, &a, 0, NULL, &size, out);
}
static OSStatus render(AudioObjectID d, const AudioTimeStamp *n, const AudioBufferList *i, const AudioTimeStamp *it, AudioBufferList *o, const AudioTimeStamp *ot, void *c) {
    (void)d; (void)n; (void)i; (void)it; (void)ot; (void)c;
    AudioBuffer *b = &o->mBuffers[0]; float *x = b->mData; memset(x, 0, b->mDataByteSize);
    if (b->mNumberChannels != 4) return noErr;
    int f = (int)(b->mDataByteSize / 16); uint64_t start = now_ns() - (uint64_t)(f * 1e9 / rate);
    for (int s = 0; s < 2; s++) haptics_render(&side[s], x + 2 + s, 4, f, start, rate, gain, 0.5f);
    return noErr;
}
static AudioObjectID find_device(void) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectID ids[128]; UInt32 size = sizeof ids;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, ids) != noErr) return 0;
    for (UInt32 k = 0; k < size / 4; k++) {
        UInt32 transport = 0; CFStringRef name = NULL; AudioStreamBasicDescription f = {0};
        if (property(ids[k], kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, &transport, 4) != noErr || transport != kAudioDeviceTransportTypeUSB ||
            property(ids[k], kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, &name, sizeof name) != noErr || !name) continue;
        if ([CFBridgingRelease(name) localizedCaseInsensitiveContainsString:@"dualsense"] &&
            property(ids[k], kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeOutput, &f, sizeof f) == noErr && f.mChannelsPerFrame == 4) { rate = f.mSampleRate; return ids[k]; }
    }
    return 0;
}
static void controller_look(void) {   /* main thread, once a second: plugged in or out */
    AudioObjectID found = find_device();
    if (found == device) return;
    if (device) { AudioDeviceStop(device, proc); AudioDeviceDestroyIOProcID(device, proc); device = 0; proc = NULL; grips = nil; if (hids) CFRelease(hids); hids = NULL; }
    if (!found) return;
    AudioObjectPropertyAddress a = {kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}; UInt32 frames = 128;
    AudioObjectSetPropertyData(found, &a, 0, NULL, sizeof frames, &frames);
    haptics_reset(&side[0]); haptics_reset(&side[1]);
    if (AudioDeviceCreateIOProcID(found, render, NULL, &proc) != noErr) return;
    if (AudioDeviceStart(found, proc) != noErr) { AudioDeviceDestroyIOProcID(found, proc); return; }
    hids = IOHIDManagerCreate(NULL, kIOHIDOptionsTypeNone);
    IOHIDManagerSetDeviceMatching(hids, (__bridge CFDictionaryRef)@{@kIOHIDVendorIDKey: @0x054c, @kIOHIDTransportKey: @"USB"});
    IOHIDManagerOpen(hids, kIOHIDOptionsTypeNone);
    grips = [NSMutableArray array];
    for (id d in (NSSet *)CFBridgingRelease(IOHIDManagerCopyDevices(hids))) {
        int p = [(__bridge NSNumber *)IOHIDDeviceGetProperty((__bridge IOHIDDeviceRef)d, CFSTR(kIOHIDProductIDKey)) intValue];
        if (p == 0x0ce6 || p == 0x0df2) [grips addObject:d];
    }
    device = found;
}
static void grips_wake(void) {
    for (id d in grips) {
        uint8_t r[64] = {2}; int size = [(__bridge NSNumber *)IOHIDDeviceGetProperty((__bridge IOHIDDeviceRef)d, CFSTR(kIOHIDMaxOutputReportSizeKey)) intValue];
        IOHIDDeviceSetReport((__bridge IOHIDDeviceRef)d, kIOHIDReportTypeOutput, 2, r, size >= 48 && size <= 64 ? size : 48);
    }
}
static void play(const RumblePulse *p, BOOL hold) {
    grips_wake();
    pthread_mutex_lock(&playLock); playing = *p; playedMs = 0; on = YES; held = hold; pthread_mutex_unlock(&playLock);
}
static void let_go(void) { pthread_mutex_lock(&playLock); held = NO; pthread_mutex_unlock(&playLock); }
static void *player(void *arg) {   /* as runtime_rumble_pulse: a value a side every 5 ms */
    (void)arg; uint64_t last = now_ns();
    for (;; usleep(5000)) {
        uint64_t t = now_ns(); float v[2][4] = {{0, 160, 0, 320}, {0, 160, 0, 320}};
        pthread_mutex_lock(&playLock);
        if (on) {
            for (unsigned s = 0; s < 2; s++) rumble_pulse_mix(&playing, s, (float)playedMs, v[s]);
            playedMs += (t - last) / 1e6;
            if (held && playing.until > playing.again && playedMs >= playing.until) playedMs -= playing.until - playing.again;
            if (playedMs >= rumble_pulse_length(&playing)) on = NO;
        }
        pthread_mutex_unlock(&playLock); last = t;
        for (int s = 0; s < 2; s++) haptics_push(&side[s], v[s], t);
    }
    return NULL;
}

/* ---- the window ---- */
enum { LIST_MAX = 16383 };   /* what runtime/feedback_game.h reads of the file */
static NSString *testFolder;
static NSString *folder(void) { return testFolder ?: [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/MacNativeGames/TOTK"]; }
static NSString *list_path(void) { return [folder() stringByAppendingPathComponent:@"link-rumble-moves.txt"]; }

@interface Graph : NSView
@property (nonatomic) RumblePulse pulse;
@end
@implementation Graph
- (void)drawRect:(NSRect)dirty {
    (void)dirty; NSRect r = NSInsetRect(self.bounds, 1, 1);
    NSBezierPath *box = [NSBezierPath bezierPathWithRoundedRect:r xRadius:8 yRadius:8]; [NSColor.controlBackgroundColor setFill]; [box fill]; [NSColor.separatorColor setStroke]; [box stroke];
    float length = rumble_pulse_length(&_pulse); if (length <= 0) return;
    r = NSInsetRect(r, 14, 14); float w = r.size.width, h = r.size.height;
    if (_pulse.until > _pulse.again) {
        [[NSColor.controlAccentColor colorWithAlphaComponent:0.10] setFill];
        NSRectFillUsingOperation(NSMakeRect(r.origin.x + w * _pulse.again / length, r.origin.y, w * (_pulse.until - _pulse.again) / length, h), NSCompositingOperationSourceOver);
        [@"Repeats while the move lasts" drawAtPoint:NSMakePoint(r.origin.x + w * _pulse.again / length + 6, NSMaxY(r) - 15) withAttributes:@{NSFontAttributeName: [NSFont systemFontOfSize:10], NSForegroundColorAttributeName: NSColor.secondaryLabelColor}];
    }
    for (int s = 0; s < 2; s++) {   /* left up, right down, from the middle */
        NSBezierPath *path = [NSBezierPath bezierPath]; float mid = r.origin.y + h / 2; [path moveToPoint:NSMakePoint(r.origin.x, mid)];
        for (float x = 0; x <= w; x += 0.5f) {
            float v[4] = {0, 160, 0, 320}, level[2]; rumble_pulse_mix(&_pulse, (unsigned)s, x / w * length, v); haptics_levels(v, gain, 0.5f, level);
            [path lineToPoint:NSMakePoint(r.origin.x + x, mid + (s ? -1 : 1) * (level[0] + level[1]) * h * 0.46f / HAPTICS_PEAK)];
        }
        [path lineToPoint:NSMakePoint(NSMaxX(r), mid)]; [path closePath];
        [(s ? NSColor.systemTealColor : NSColor.controlAccentColor) setFill]; [path fill];
    }
    NSDictionary *small = @{NSFontAttributeName: [NSFont systemFontOfSize:10], NSForegroundColorAttributeName: NSColor.secondaryLabelColor};
    [@"Left" drawAtPoint:NSMakePoint(r.origin.x - 6, NSMaxY(r) - 4) withAttributes:small]; [@"Right" drawAtPoint:NSMakePoint(r.origin.x - 6, r.origin.y - 8) withAttributes:small];
    NSString *end = [NSString stringWithFormat:@"%.2f s", length / 1000]; NSSize z = [end sizeWithAttributes:small]; [end drawAtPoint:NSMakePoint(NSMaxX(r) - z.width + 6, r.origin.y - 8) withAttributes:small];
}
@end

/* plays while the mouse is down, so a lasting rumble lasts as long as the press */
@interface HoldButton : NSButton
@property (copy) void (^down)(void); @property (copy) void (^up)(void);
@end
@implementation HoldButton
- (void)mouseDown:(NSEvent *)e { if (self.down) self.down(); [super mouseDown:e]; if (self.up) self.up(); }
@end

@interface Window : NSObject <NSApplicationDelegate, NSTableViewDataSource, NSTableViewDelegate, NSTextFieldDelegate>
@end
@implementation Window {
    LinkMoves _built, _saved, _moves; RumblePulse _base;   /* _base: the picked move before the sliders */
    NSMutableArray *_rows; int _pick;                      /* a row: a section's name, or a move's index */
    NSWindow *_window; NSTableView *_table; NSTextField *_title, *_name, *_status, *_points, *_values[3]; NSSlider *_sliders[3]; Graph *_graph; HoldButton *_play; NSButton *_reset, *_resetAll, *_revert, *_save;
    id _keys; BOOL _space;
}
static NSTextField *label(NSString *s, CGFloat size, BOOL bold, NSColor *c) { NSTextField *l = [NSTextField labelWithString:s]; l.font = [NSFont systemFontOfSize:size weight:bold ? NSFontWeightSemibold : NSFontWeightRegular]; l.textColor = c; return l; }
- (void)load {
    link_moves_parse(LINK_MOVES_DEFAULT, &_built); _saved = _built;
    NSString *text = [NSString stringWithContentsOfFile:list_path() encoding:NSUTF8StringEncoding error:nil];
    LinkMoves *own = calloc(1, sizeof *own);
    if (text) { link_moves_parse(text.UTF8String, own); link_moves_over(&_saved, own); }
    free(own); _moves = _saved;
    NSString *g = [NSString stringWithContentsOfFile:[folder() stringByAppendingPathComponent:@"rumble-gain.txt"] encoding:NSUTF8StringEncoding error:nil];
    if (g.floatValue > 0) gain = g.floatValue;
    NSArray *order = @[@"Climbing", @"Water", @"Air", @"Attacking", @"Defending", @"On foot", @"Shield surfing", @"Hands", @"Ascend"]; _rows = [NSMutableArray array];
    for (NSString *s in order) {
        [_rows addObject:s];
        for (int i = 0; i < _moves.count; i++) if ([section_of(@(_moves.at[i].name)) isEqualToString:s]) [_rows addObject:@(i)];
        if ([_rows.lastObject isKindOfClass:NSString.class]) [_rows removeLastObject];
    }
}
- (void)build {
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 900, 580) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    _window.title = @"Rumble for Link’s moves"; _window.minSize = NSMakeSize(760, 520); _window.releasedWhenClosed = NO; [_window center];
    NSScrollView *scroll = [NSScrollView new]; scroll.hasVerticalScroller = YES; _table = [NSTableView new]; _table.headerView = nil; _table.style = NSTableViewStyleSourceList; _table.rowHeight = 24;
    NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:@"move"]; [_table addTableColumn:column]; _table.dataSource = self; _table.delegate = self; _table.target = self; _table.action = @selector(clicked:); scroll.documentView = _table;
    _title = label(@"", 22, YES, NSColor.labelColor); _name = label(@"", 12, NO, NSColor.secondaryLabelColor); _status = label(@"", 12, NO, NSColor.secondaryLabelColor); _graph = [Graph new];
    _play = [HoldButton buttonWithTitle:@"Play" target:nil action:nil]; _play.controlSize = NSControlSizeLarge; _play.bezelStyle = NSBezelStyleRounded; __weak Window *me = self;
    _play.down = ^{ [me playHeld:YES]; }; _play.up = ^{ let_go(); };
    NSGridView *grid = [NSGridView gridViewWithNumberOfColumns:3 rows:0]; NSArray *names = @[@"Strength", @"Pitch", @"Length"];
    for (int i = 0; i < 3; i++) {
        _sliders[i] = [NSSlider sliderWithValue:100 minValue:i ? 50 : 0 maxValue:200 target:self action:@selector(slid:)]; _sliders[i].continuous = YES; _values[i] = label(@"100%", 12, NO, NSColor.secondaryLabelColor);
        _values[i].font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightRegular]; _sliders[i].accessibilityLabel = names[i];
        [grid addRowWithViews:@[label(names[i], 13, NO, NSColor.labelColor), _sliders[i], _values[i]]];
    }
    grid.rowSpacing = 8; grid.columnSpacing = 10; [grid columnAtIndex:2].width = 46; [_sliders[0].widthAnchor constraintGreaterThanOrEqualToConstant:200].active = YES;
    _points = [NSTextField textFieldWithString:@""]; _points.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular]; _points.delegate = self; _points.accessibilityLabel = @"Points"; _points.cell.wraps = YES; _points.cell.scrollable = NO; _points.usesSingleLineMode = NO;
    _reset = [NSButton buttonWithTitle:@"Reset This Move" target:self action:@selector(resetOne:)]; _resetAll = [NSButton buttonWithTitle:@"Reset All" target:self action:@selector(resetAll:)];
    _revert = [NSButton buttonWithTitle:@"Undo Changes" target:self action:@selector(revert:)]; _save = [NSButton buttonWithTitle:@"Save to Game" target:self action:@selector(save:)]; _save.keyEquivalent = @"s"; _save.keyEquivalentModifierMask = NSEventModifierFlagCommand; _save.bezelColor = NSColor.controlAccentColor;
    NSTextField *points = label(@"Points", 13, NO, NSColor.labelColor); NSView *v = _window.contentView;
    for (NSView *x in @[scroll, _title, _name, _graph, _play, _status, grid, points, _points, _reset, _resetAll, _revert, _save]) { x.translatesAutoresizingMaskIntoConstraints = NO; [v addSubview:x]; }
    NSDictionary *d = NSDictionaryOfVariableBindings(scroll, _title, _name, _graph, _play, _status, grid, points, _points, _reset, _resetAll, _revert, _save);
    for (NSString *f in @[@"H:|[scroll(250)]-22-[_title]-(>=20)-|", @"V:|[scroll]|", @"H:[scroll]-22-[_name]", @"H:[scroll]-22-[_graph]-22-|", @"H:[scroll]-22-[_play(110)]-14-[_status]-(>=22)-|", @"H:[scroll]-22-[grid]-22-|", @"H:[scroll]-22-[points]",
                          @"H:[scroll]-22-[_points]-22-|", @"H:[scroll]-22-[_reset]-8-[_resetAll]-(>=12)-[_revert]-8-[_save]-22-|", @"V:|-20-[_title]-2-[_name]-12-[_graph(>=130)]-14-[_play]-18-[grid]-16-[points]-6-[_points(58)]-18-[_save]-18-|"])
        [v addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:f options:0 metrics:nil views:d]];
    [_status.centerYAnchor constraintEqualToAnchor:_play.centerYAnchor].active = YES; for (NSButton *b in @[_reset, _resetAll, _revert]) [b.centerYAnchor constraintEqualToAnchor:_save.centerYAnchor].active = YES;
    [_table reloadData]; [self pick:[_rows[1] intValue]]; [_table selectRowIndexes:[NSIndexSet indexSetWithIndex:1] byExtendingSelection:NO]; [self refresh];
}
- (void)pick:(int)i { _pick = i; _base = _moves.at[i].pulse; for (int k = 0; k < 3; k++) _sliders[k].doubleValue = 100; [self refresh]; _points.stringValue = pulse_text(&_base); }
- (NSString *)changesText {   /* what the file holds: the moves that are not as built in, so the rest can still change with the game */
    NSMutableString *s = [NSMutableString string];
    for (int i = 0; i < _moves.count; i++) {
        const RumblePulse *b = link_move_pulse(&_built, _moves.at[i].name);
        if (!b || ![pulse_text(b) isEqualToString:pulse_text(&_moves.at[i].pulse)]) [s appendFormat:@"%s %@\n", _moves.at[i].name, pulse_text(&_moves.at[i].pulse)];
    }
    return s;
}
- (BOOL)changed { return ![list_text(&_moves) isEqualToString:list_text(&_saved)]; }
- (void)refresh {
    NSString *name = @(_moves.at[_pick].name); _title.stringValue = title_of(name); _name.stringValue = name; _graph.pulse = _moves.at[_pick].pulse; _graph.needsDisplay = YES;
    for (int k = 0; k < 3; k++) _values[k].stringValue = [NSString stringWithFormat:@"%.0f%%", _sliders[k].doubleValue];
    _revert.enabled = _save.enabled = [self changed]; _window.documentEdited = [self changed]; _play.enabled = device != 0;
    const RumblePulse *b = link_move_pulse(&_built, _moves.at[_pick].name); _reset.enabled = b && ![pulse_text(b) isEqualToString:pulse_text(&_moves.at[_pick].pulse)];
    _resetAll.enabled = ![list_text(&_moves) isEqualToString:list_text(&_built)];
    _status.stringValue = device ? @"DualSense ready" : @"Connect the DualSense with its cable";
}
- (void)playHeld:(BOOL)h { RumblePulse p = _moves.at[_pick].pulse; play(&p, h); }
- (void)slid:(NSSlider *)s {
    (void)s; _moves.at[_pick].pulse = pulse_scaled(&_base, _sliders[0].floatValue / 100, _sliders[1].floatValue / 100, _sliders[2].floatValue / 100);
    _points.stringValue = pulse_text(&_moves.at[_pick].pulse); _points.textColor = NSColor.textColor; [self refresh];
    if (NSApp.currentEvent.type == NSEventTypeLeftMouseUp || NSApp.currentEvent.type == NSEventTypeKeyDown) [self playHeld:NO];
}
- (void)controlTextDidChange:(NSNotification *)n {
    (void)n; RumblePulse p; BOOL ok = rumble_pulse_parse(_points.stringValue.UTF8String, &p); _points.textColor = ok ? NSColor.textColor : NSColor.systemRedColor;
    if (!ok) { _status.stringValue = @"These points can’t be read yet"; _save.enabled = NO; return; }
    _base = _moves.at[_pick].pulse = p; for (int k = 0; k < 3; k++) _sliders[k].doubleValue = 100; [self refresh];
}
- (void)controlTextDidEndEditing:(NSNotification *)n { (void)n; _points.textColor = NSColor.textColor; _points.stringValue = pulse_text(&_moves.at[_pick].pulse); [self refresh]; }
- (void)resetOne:(id)x { (void)x; const RumblePulse *b = link_move_pulse(&_built, _moves.at[_pick].name); if (b) { _moves.at[_pick].pulse = *b; [self pick:_pick]; [self playHeld:NO]; } }
- (void)resetAll:(id)x { (void)x; NSString *name = @(_moves.at[_pick].name); _moves = _built; [self lists:name]; }
- (void)revert:(id)x { (void)x; NSString *name = @(_moves.at[_pick].name); _moves = _saved; [self lists:name]; }
- (void)lists:(NSString *)name {   /* another whole list: its rows may differ */
    LinkMoves *keep = malloc(sizeof *keep); LinkMoves *saved = malloc(sizeof *saved); *keep = _moves; *saved = _saved; [self load]; _moves = *keep; _saved = *saved; free(keep); free(saved);
    NSMutableArray *rows = [NSMutableArray array]; NSUInteger row = 1;
    for (NSString *s in @[@"Climbing", @"Water", @"Air", @"Attacking", @"Defending", @"On foot", @"Shield surfing", @"Hands", @"Ascend"]) {
        [rows addObject:s];
        for (int i = 0; i < _moves.count; i++) if ([section_of(@(_moves.at[i].name)) isEqualToString:s]) { if ([name isEqualToString:@(_moves.at[i].name)]) row = rows.count; [rows addObject:@(i)]; }
        if ([rows.lastObject isKindOfClass:NSString.class]) [rows removeLastObject];
    }
    _rows = rows; [_table reloadData]; [_table selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO]; [self pick:[_rows[row] intValue]];
}
- (void)save:(id)x {
    (void)x; NSError *e = nil; BOOL ok;
    NSString *changes = [self changesText];
    if (changes.length >= LIST_MAX) e = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:@{NSLocalizedDescriptionKey: @"The list is too long for the game. Use fewer points."}];
    if (e) { [[NSAlert alertWithError:e] beginSheetModalForWindow:_window completionHandler:nil]; return; }
    if (!changes.length)   /* no file: the game's own list */
        ok = ![NSFileManager.defaultManager fileExistsAtPath:list_path()] || [NSFileManager.defaultManager removeItemAtPath:list_path() error:&e];
    else ok = [changes writeToFile:list_path() atomically:YES encoding:NSUTF8StringEncoding error:&e];
    if (!ok) { [[NSAlert alertWithError:e] beginSheetModalForWindow:_window completionHandler:nil]; return; }
    _saved = _moves; [self refresh]; _status.stringValue = @"Saved";
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)t { (void)t; return (NSInteger)_rows.count; }
- (BOOL)tableView:(NSTableView *)t isGroupRow:(NSInteger)r { (void)t; return [_rows[(NSUInteger)r] isKindOfClass:NSString.class]; }
- (BOOL)tableView:(NSTableView *)t shouldSelectRow:(NSInteger)r { return ![self tableView:t isGroupRow:r]; }
- (NSView *)tableView:(NSTableView *)t viewForTableColumn:(NSTableColumn *)c row:(NSInteger)r {
    (void)t; (void)c; id x = _rows[(NSUInteger)r]; BOOL group = [x isKindOfClass:NSString.class]; NSTableCellView *cell = [NSTableCellView new];
    NSTextField *l = label(group ? x : title_of(@(_moves.at[[x intValue]].name)), group ? 11 : 13, group, group ? NSColor.secondaryLabelColor : NSColor.labelColor);
    l.translatesAutoresizingMaskIntoConstraints = NO; l.lineBreakMode = NSLineBreakByTruncatingTail; [cell addSubview:l]; cell.textField = l;
    [cell addConstraints:@[[l.leadingAnchor constraintEqualToAnchor:cell.leadingAnchor constant:4], [l.trailingAnchor constraintLessThanOrEqualToAnchor:cell.trailingAnchor], [l.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor]]];
    return cell;
}
- (void)tableViewSelectionDidChange:(NSNotification *)n {
    (void)n; NSInteger r = _table.selectedRow; if (r < 0 || [_rows[(NSUInteger)r] isKindOfClass:NSString.class]) return;
    int i = [_rows[(NSUInteger)r] intValue]; if (i == _pick) return;
    [self pick:i]; [self playHeld:NO];
}
- (void)clicked:(id)x { (void)x; if (_table.clickedRow >= 0 && _table.clickedRow == _table.selectedRow && NSApp.currentEvent.clickCount == 2) [self playHeld:NO]; }
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    (void)n; [self load]; [self build]; controller_look(); [self refresh]; pthread_t t; pthread_create(&t, NULL, player, NULL);
    [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) { (void)timer; AudioObjectID was = device; controller_look(); if (device != was) [self refresh]; }];
    NSTimer *wake = [NSTimer timerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *timer) { (void)timer; pthread_mutex_lock(&playLock); BOOL p = on; pthread_mutex_unlock(&playLock); if (p) grips_wake(); }];
    [NSRunLoop.mainRunLoop addTimer:wake forMode:NSRunLoopCommonModes];   /* also while the mouse is down on Play */
    /* the space bar plays, and holds as the button does; not while the points are edited */
    _keys = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskKeyUp handler:^NSEvent *(NSEvent *e) {
        if (e.keyCode != 49 || [self->_window.firstResponder isKindOfClass:NSText.class]) return e;
        if (e.type == NSEventTypeKeyUp) { self->_space = NO; let_go(); } else if (!self->_space) { self->_space = YES; [self playHeld:YES]; }
        return nil;
    }];
    [_window makeKeyAndOrderFront:nil]; [_window makeFirstResponder:_table]; [NSApp activateIgnoringOtherApps:YES];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { (void)a; return YES; }
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)a {
    (void)a; if (![self changed]) return NSTerminateNow;
    NSAlert *q = [NSAlert new]; q.messageText = @"Save your changes to the game?"; [q addButtonWithTitle:@"Save"]; [q addButtonWithTitle:@"Cancel"]; [q addButtonWithTitle:@"Don’t Save"]; NSModalResponse r = [q runModal];
    if (r == NSAlertFirstButtonReturn) { [self save:nil]; return [self changed] ? NSTerminateCancel : NSTerminateNow; }
    return r == NSAlertSecondButtonReturn ? NSTerminateCancel : NSTerminateNow;
}
- (BOOL)picture:(NSString *)path {
    [self load]; [self build]; [_window.contentView layoutSubtreeIfNeeded]; NSView *v = _window.contentView.superview; NSBitmapImageRep *b = [v bitmapImageRepForCachingDisplayInRect:v.bounds]; [v cacheDisplayInRect:v.bounds toBitmapImageRep:b];
    return [[b representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
}
- (int)savingFails {   /* in testFolder */
    int fails = 0; LinkMoves *m = malloc(sizeof *m); NSString *path = list_path();
    [self load]; [self build]; if ([self changed] || _save.enabled) { puts("changed before anything was"); fails++; }
    _sliders[0].doubleValue = 50; [self slid:_sliders[0]]; float was = _built.at[_pick].pulse.at[2].amp[0], is = _moves.at[_pick].pulse.at[2].amp[0];
    if (fabsf(is - was / 4) > 1e-3f || !_save.enabled || !_reset.enabled) { printf("half as strong: %g from %g\n", is, was); fails++; }
    [self save:nil]; NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    if (!text || link_moves_parse(text.UTF8String, m) || m->count != 1 || strcmp(m->at[0].name, _moves.at[_pick].name) || m->at[0].pulse.at[2].amp[0] != is || _save.enabled) { puts("not saved as it was set"); fails++; }
    Window *again = [Window new]; [again load]; if (![list_text(&again->_moves) isEqualToString:list_text(&_moves)]) { puts("not loaded as saved"); fails++; }
    _points.stringValue = @"0:0.1"; [self controlTextDidChange:[NSNotification notificationWithName:NSControlTextDidChangeNotification object:_points]]; if (_save.enabled || _moves.at[_pick].pulse.count < 3) { puts("unreadable points were taken"); fails++; }
    [self resetAll:nil]; [self save:nil]; if ([NSFileManager.defaultManager fileExistsAtPath:path] || [self changed]) { puts("the game's own list still needs a file"); fails++; }
    free(m); return fails;
}
@end
static int check(void) {
    static LinkMoves a, b; int bad = link_moves_parse(LINK_MOVES_DEFAULT, &a), fails = bad || !a.count;
    if (link_moves_parse(list_text(&a).UTF8String, &b) || b.count != a.count || ![list_text(&a) isEqualToString:list_text(&b)]) { puts("the list does not read back"); fails++; }
    if (list_text(&a).length >= LIST_MAX) { puts("too long for the game"); fails++; }
    for (int i = 0; i < a.count; i++) {
        const RumblePulse *p = &a.at[i].pulse, *q = &b.at[i].pulse;
        if (p->count != q->count || p->again != q->again || p->until != q->until) { printf("%s reads back differently\n", a.at[i].name); fails++; }
        if ([title_of(@(a.at[i].name)) isEqualToString:@(a.at[i].name)] && strcmp(a.at[i].name, "Jump")) { printf("%s has no title\n", a.at[i].name); fails++; }
        for (int k = 0; k < 27; k++) {
            static const float f[3] = {0.5f, 1.37f, 2}; RumblePulse r = pulse_scaled(p, f[k % 3], f[k / 3 % 3], f[k / 9]), t;
            if (r.count != p->count || (p->until > 0) != (r.until > 0) || !rumble_pulse_parse(pulse_text(&r).UTF8String, &t)) { printf("%s does not scale\n", a.at[i].name); fails++; break; }
            if (fabsf(rumble_pulse_length(&r) - fminf(5000, rumble_pulse_length(p) * f[k / 9])) > 2) { printf("%s: length not followed\n", a.at[i].name); fails++; break; }
        }
    }
    testFolder = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]; [NSFileManager.defaultManager createDirectoryAtPath:testFolder withIntermediateDirectories:YES attributes:nil error:nil];
    [NSApplication sharedApplication]; fails += [[Window new] savingFails]; [NSFileManager.defaultManager removeItemAtPath:testFolder error:nil];
    printf("%d moves, %lu characters, %d problems\n", a.count, (unsigned long)list_text(&a).length, fails); return fails != 0;
}
int main(int argc, char **argv) { @autoreleasepool {
    if (argc == 2 && !strcmp(argv[1], "--check")) return check();
    [NSApplication sharedApplication]; Window *w = [Window new];
    if (argc == 3 && !strcmp(argv[1], "--picture")) return ![w picture:@(argv[2])];
    NSApp.activationPolicy = NSApplicationActivationPolicyRegular; NSApp.delegate = w;
    NSMenu *bar = [NSMenu new], *app = [NSMenu new], *edit = [[NSMenu alloc] initWithTitle:@"Edit"]; NSMenuItem *i = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""]; i.submenu = app; [app addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
    i = [bar addItemWithTitle:@"Edit" action:nil keyEquivalent:@""]; i.submenu = edit; [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"]; [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"]; [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"]; [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"]; [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    NSApp.mainMenu = bar; [NSApp run]; return 0;
} }
