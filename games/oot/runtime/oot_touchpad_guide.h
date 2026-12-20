/* The Mac Ocarina tab. The same note IDs drive touch hit testing, the map,
   the song fingerings and microphone playback. */
#pragma once
#include "oot_touchpad.h"
#include "oot_pad_shapes.h"

static const struct {
    int button;  /* DualSense physical indices, as in the default in-game prompts */
    const char *symbol, *pitch, *zh, *en;
    double hz;
    unsigned color;
} oot_notes[] = {
    [OOT_B4] = { 2, "□",  "B4", "左上", "Top left",     493.88, 0xc3b3ff },
    [OOT_D5] = { 3, "△",  "D5", "中上", "Top middle",   587.33, 0xffa9c1 },
    [OOT_A4] = { 1, "○",  "A4", "右上", "Top right",    440.00, 0xffc48b },
    [OOT_D4] = { 6, "L1", "D4", "左下", "Bottom left",  293.66, 0x9bd2ff },
    [OOT_F4] = { 7, "R1", "F4", "右下", "Bottom right", 349.23, 0x80e5ce },
};

static NSString *oot_position(int zone) {
    return settings_text(oot_notes[zone].zh, oot_notes[zone].en);
}

/* All six songs on this page repeat a three-note phrase twice. */
typedef struct { const char *zh, *en; int phrase[3]; } OotSong;
static const OotSong oot_songs[] = {
    {"塞尔达摇篮曲", "Zelda's Lullaby", {OOT_B4, OOT_D5, OOT_A4}},
    {"艾波娜之歌", "Epona's Song",     {OOT_D5, OOT_B4, OOT_A4}},
    {"萨里亚之歌", "Saria's Song",     {OOT_F4, OOT_A4, OOT_B4}},
    {"太阳之歌", "Sun's Song",        {OOT_A4, OOT_F4, OOT_D5}},
    {"时之歌", "Song of Time",        {OOT_A4, OOT_D4, OOT_F4}},
    {"暴风雨之歌", "Song of Storms",  {OOT_D4, OOT_F4, OOT_D5}},
};

/* Without a DualSense, keep the original six-note A / C-button score. */
static NSString *oot_score(const OotSong *song) {
    static NSString *const keys[OOT_NOTE_COUNT] = {
        [OOT_D4] = @"A", [OOT_F4] = @"↓", [OOT_A4] = @"→", [OOT_B4] = @"←", [OOT_D5] = @"↑"
    };
    const int *p = song->phrase;
    NSString *phrase = [NSString stringWithFormat:@"%@ %@ %@", keys[p[0]], keys[p[1]], keys[p[2]]];
    return [NSString stringWithFormat:@"%@ %@", phrase, phrase];
}

static NSString *oot_fingering(const OotSong *song) {
    NSMutableArray *steps = [NSMutableArray array];
    for (int i = 0; i < 3; i++) {
        int z = song->phrase[i];
        [steps addObject:[NSString stringWithFormat:@"%@  %@", @(oot_notes[z].symbol), oot_position(z)]];
    }
    return [[steps componentsJoinedByString:@"      "] stringByAppendingString:@"     × 2"];
}

static NSColor *oot_note_color(int zone) {
    unsigned c = oot_notes[zone].color;
    return [NSColor colorWithSRGBRed:(c >> 16) / 255.0 green:((c >> 8) & 255) / 255.0 blue:(c & 255) / 255.0 alpha:1];
}

/* AppKit's origin is at the bottom left, like the positive-up controller Y axis.
   Each box gets the same inset on both sides of a seam. */
static NSRect oot_note_box(NSRect pad, int zone) {
    BOOL top = oot_touch_top(zone);
    CGFloat w = NSWidth(pad) / oot_touch_columns(top), h = NSHeight(pad) / 2;
    int col = zone - oot_touch_first(top);
    return NSInsetRect(NSMakeRect(NSMinX(pad) + col*w, NSMinY(pad) + (top ? h : 0), w, h), 1.5, 1.5);
}

static void oot_guide_text(NSString *text, CGFloat x, CGFloat y, CGFloat size, NSFontWeight weight, NSColor *color, BOOL centered) {
    NSDictionary *style = @{NSFontAttributeName:[NSFont systemFontOfSize:size weight:weight], NSForegroundColorAttributeName:color};
    NSSize s = [text sizeWithAttributes:style];
    [text drawAtPoint:NSMakePoint(round(x - (centered ? s.width/2 : 0)), round(y - s.height/2)) withAttributes:style];
}

static void oot_note_badge(int z, CGFloat x, CGFloat y, CGFloat diameter, BOOL active) {
    NSColor *accent = oot_note_color(z);
    CGContextRef ctx = NSGraphicsContext.currentContext.CGContext;
    [(active ? NSColor.blackColor : accent) setFill];
    if (oot_notes[z].button < 4) {
        CGRect disc = CGRectMake(x-diameter/2, y-diameter/2, diameter, diameter);
        CGContextFillEllipseInRect(ctx, disc);
        oot_face_mark(ctx, disc, oot_notes[z].button, active ? 1 : 0);
    } else {
        oot_shoulder_cap(ctx, CGRectMake(x-.59*diameter, y-.40*diameter, 1.18*diameter, .8*diameter), NO);
        oot_guide_text(@(oot_notes[z].symbol), x, y, round(.55*diameter), NSFontWeightBold, active ? NSColor.whiteColor : NSColor.blackColor, YES);
    }
}

/* One marker per touch, in the same color as the pad. Keep the positions
   aligned from one song to the next even in the narrow English panel. */
@interface OotFingeringView : NSView
@property(nonatomic) const OotSong *song;
@end
@implementation OotFingeringView
- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    self.needsDisplay = YES;  /* the controller selection turns the row white */
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    CGFloat step = floor((NSWidth(self.bounds)-36)/3), y = NSMidY(self.bounds);
    BOOL small = step < 132;
    CGFloat d = small ? 18 : 21;
    for (int i=0; i<3; i++) {
        int z = self.song->phrase[i];
        CGFloat x = step*i;
        oot_note_badge(z, x+d/2, y, d, NO);
        oot_guide_text(oot_position(z), x+d+6, y, small ? 11 : 13, NSFontWeightMedium, NSColor.labelColor, NO);
    }
    oot_guide_text(@"× 2", step*3, y, 13, NSFontWeightSemibold, NSColor.labelColor, NO);
}
@end

@interface OotTouchpadMap : NSControl
@property(nonatomic, readonly) int zone;
@property(nonatomic, strong) CALayer *contact;
- (void)showTouch:(RuntimeOotTouchpadPreview)touch;
@end
@implementation OotTouchpadMap
- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _zone = -2;  /* first update includes the disconnected state */
    self.wantsLayer = YES;
    _contact = [CALayer layer];
    _contact.bounds = CGRectMake(0, 0, 14, 14);
    _contact.cornerRadius = 7;
    _contact.backgroundColor = NSColor.whiteColor.CGColor;
    _contact.borderColor = [NSColor colorWithWhite:0 alpha:.6].CGColor;
    _contact.borderWidth = 1.5;
    _contact.shadowOpacity = .95;
    _contact.shadowRadius = 2;
    _contact.shadowOffset = CGSizeZero;
    _contact.hidden = YES;
    [self.layer addSublayer:_contact];
    [self setAccessibilityElement:YES];
    self.accessibilityRole = NSAccessibilityImageRole;
    NSMutableArray *labels = [NSMutableArray array];
    for (int z = OOT_NO_NOTE+1; z < OOT_NOTE_COUNT; z++)
        [labels addObject:[NSString stringWithFormat:@"%@  %@  %@", oot_position(z), @(oot_notes[z].symbol), @(oot_notes[z].pitch)]];
    self.accessibilityLabel = [labels componentsJoinedByString:@", "];
    return self;
}
- (NSString *)reading {
    int z = self.zone;
    if (z <= 0) return settings_text("轻触任一音区", "Touch any zone");
    return [NSString stringWithFormat:@"%@  ·  %@", oot_position(z), @(oot_notes[z].pitch)];
}
- (NSRect)padBounds {
    return NSMakeRect(12, 19, floor(NSWidth(self.bounds)*.57), NSHeight(self.bounds)-38);
}
/* Only the dot moves within a zone. Avoid redrawing text at input rate. */
- (void)showTouch:(RuntimeOotTouchpadPreview)touch {
    if (_zone != touch.zone) {
        _zone = touch.zone;
        self.accessibilityValue = self.reading;
        self.needsDisplay = YES;
    }
    NSRect pad = self.padBounds;
    CGPoint p = CGPointMake(round(NSMidX(pad) + fmin(1, fmax(-1, touch.x))*NSWidth(pad)/2),
                            round(NSMidY(pad) + fmin(1, fmax(-1, touch.y))*NSHeight(pad)/2));
    BOOL hide = touch.zone <= 0;
    if (_contact.hidden == hide && (hide || CGPointEqualToPoint(p, _contact.position))) return;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _contact.hidden = hide;
    if (!hide) _contact.position = p;
    [CATransaction commit];
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    CGFloat h = NSHeight(self.bounds);
    NSRect pad = self.padBounds;
    NSColor *ink = [NSColor colorWithSRGBRed:.06 green:.09 blue:.15 alpha:1];
    NSColor *light = [NSColor colorWithWhite:1 alpha:.82];
    oot_guide_text(settings_text("靠近 USB 接口", "USB port side"), NSMidX(pad), h-10, 11, NSFontWeightMedium, light, YES);
    oot_guide_text(settings_text("靠近摇杆", "Stick side"), NSMidX(pad), 10, 11, NSFontWeightMedium, light, YES);
    /* A narrow illuminated rim along the top and sides, like the physical pad. */
    NSBezierPath *rim = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(pad,-4,-2.5) xRadius:12 yRadius:12];
    [[NSColor colorWithSRGBRed:.42 green:.68 blue:1 alpha:.8] setFill];
    [rim fill];
    [ink setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(pad,-2,-2) xRadius:11 yRadius:11] fill];
    for (int z = OOT_NO_NOTE+1; z < OOT_NOTE_COUNT; z++) {
        NSRect box = oot_note_box(pad, z);
        NSColor *accent = oot_note_color(z);
        BOOL hit = z == self.zone;
        NSBezierPath *tile = [NSBezierPath bezierPathWithRoundedRect:box xRadius:8 yRadius:8];
        [(hit ? accent : [accent colorWithAlphaComponent:.16]) setFill];
        [tile fill];
        [(hit ? NSColor.whiteColor : [accent colorWithAlphaComponent:.55]) setStroke];
        tile.lineWidth = hit ? 2 : 1;
        [tile stroke];
        CGFloat x = NSMidX(box), y = NSMidY(box);
        BOOL compact = NSHeight(box) < 40;
        CGFloat line = y+(compact ? 6 : 8);
        oot_note_badge(z, x-(compact ? 12 : 15), line, compact ? 15 : 20, hit);
        oot_guide_text(@(oot_notes[z].pitch), x+(compact ? 10 : 13), line, compact ? 14 : 18, NSFontWeightBold, hit ? ink : accent, YES);
        oot_guide_text(oot_position(z), x, y-(compact ? 7 : 11), compact ? 10 : 12, NSFontWeightMedium, hit ? ink : NSColor.whiteColor, YES);
    }
    CGFloat x = NSMaxX(pad)+22, y = h/2, step = MIN(26, floor(h/5));
    oot_guide_text(settings_text("静音练习", "Silent practice"), x, y+1.5*step, 12, NSFontWeightMedium, light, NO);
    oot_guide_text(self.reading, x, y+.5*step, 18, NSFontWeightBold, self.zone > 0 ? oot_note_color(self.zone) : NSColor.whiteColor, NO);
    oot_guide_text(settings_text("白点跟随指尖，图标对应下方曲谱", "The white dot tracks your finger."), x, y-.6*step, 12, NSFontWeightRegular, light, NO);
    oot_guide_text(settings_text("关闭设置，按十字键左拿出陶笛", "Close Settings. Press D-pad Left."), x, y-1.4*step, 12, NSFontWeightRegular, light, NO);
}
@end
