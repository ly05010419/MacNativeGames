/* The trainer half of the Cheats page (wonder_cheat_tab.h): one row per cheat of the player's .tnx file, a switch, and
   +/- buttons for those with a value. Cheats start off at every launch. */
#pragma once
#include "wonder_trainer.h"

@interface TOTKTrainerView:NSView
@property(strong) NSScrollView *scroll;
@property(strong) NSTextField *state;
@property(strong) NSMutableArray<NSView *> *controls;
@property(strong) NSMutableDictionary<NSNumber *, NSTextField *> *values;
@property(strong) NSMutableDictionary<NSNumber *, NSSwitch *> *switches;
@end

@implementation TOTKTrainerView
static NSString *wtrainer_number(const wonder_cheat_t *c) { return c->is_float ? [NSString stringWithFormat:@"%.2f", c->value] : [NSString stringWithFormat:@"%.0f", c->value]; }
-(NSTextField *)text:(NSString *)s size:(CGFloat)size white:(CGFloat)white frame:(NSRect)frame into:(NSView *)parent {
    NSTextField *l = [NSTextField labelWithString:s];
    l.font = [NSFont systemFontOfSize:size]; l.textColor = [NSColor colorWithCalibratedWhite:white alpha:1];
    l.lineBreakMode = NSLineBreakByTruncatingTail; l.frame = frame; [parent addSubview:l];
    return l;
}
-(instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    CGFloat W = frame.size.width, H = frame.size.height;
    self.controls = [NSMutableArray array]; self.values = [NSMutableDictionary dictionary]; self.switches = [NSMutableDictionary dictionary];
    int n = wonder_trainer_load();
    self.state = [self text:n ? @"Cheats by Talixme (TalNX2 trainer). The save is copied to user-data/save-before-cheats before the first cheat."
                              : @"No trainer file: put it at user-data/cheats/EC47E6F8846D2A7B.tnx and start the game again."
                       size:11 white:0.7 frame:NSMakeRect(18, H - 20, W - 36, 16) into:self];
    NSScrollView *scroll = [[TOTKPageScroll alloc] initWithFrame:NSMakeRect(0, 0, W, H - 24)];
    scroll.hasVerticalScroller = YES; scroll.drawsBackground = NO; scroll.borderType = NSNoBorder; scroll.scrollerStyle = NSScrollerStyleOverlay;
    [self addSubview:scroll]; self.scroll = scroll;
    enum { ROW = 40, HEAD = 24 };
    CGFloat total = 0; NSString *group = nil;
    for (int i = 0; i < n; i++) { NSString *g = @(wonder_trainer_cheat(i)->group); if (![g isEqualToString:group]) { total += HEAD; group = g; } total += ROW; }
    NSView *doc = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, W, fmax(total, scroll.contentSize.height))];
    CGFloat y = doc.frame.size.height; group = nil;
    for (int i = 0; i < n; i++) {
        const wonder_cheat_t *c = wonder_trainer_cheat(i);
        NSString *g = @(c->group);
        if (![g isEqualToString:group]) { group = g; y -= HEAD; [self text:g size:11 white:0.6 frame:NSMakeRect(20, y + 3, 200, 15) into:doc]; }
        y -= ROW;
        NSSwitch *s = [NSSwitch new]; s.controlSize = NSControlSizeSmall; [s sizeToFit];
        s.frame = NSMakeRect(W - 24 - s.frame.size.width, y + (ROW - s.frame.size.height) / 2, s.frame.size.width, s.frame.size.height);
        s.target = self; s.action = @selector(flipped:); s.tag = i; s.refusesFirstResponder = YES; s.enabled = !c->refused;
        s.state = c->on ? NSControlStateValueOn : NSControlStateValueOff;   /* the panel is made again at every opening */
        [doc addSubview:s]; self.switches[@(i)] = s; [self.controls addObject:s];
        CGFloat left = NSMinX(s.frame) - 12;
        if (c->has_value) {
            CGFloat step = c->is_float ? (c->max <= 5 ? 0.1 : 1) : 1;
            NSArray<NSNumber *> *steps = !c->is_float && c->max > 20 ? @[@100, @10, @1, @(-1), @(-10), @(-100)] : @[@(step), @(-step)];
            NSTextField *value = nil;
            for (NSUInteger k = 0; k < steps.count; k++) {
                if (k == steps.count / 2) {
                    left -= 46; value = [self text:wtrainer_number(c) size:13 white:0.95 frame:NSMakeRect(left, y + 12, 44, 17) into:doc];
                    value.alignment = NSTextAlignmentCenter;
                }
                double d = steps[k].doubleValue;
                NSButton *b = [NSButton buttonWithTitle:fabs(d) >= 1 ? [NSString stringWithFormat:@"%+.0f", d] : (d > 0 ? @"+" : @"−") target:self action:@selector(stepped:)];
                b.controlSize = NSControlSizeSmall; b.font = [NSFont systemFontOfSize:10.5]; b.refusesFirstResponder = YES; [b sizeToFit];
                left -= b.frame.size.width; b.frame = NSMakeRect(left, y + 8, b.frame.size.width, b.frame.size.height);
                b.identifier = [NSString stringWithFormat:@"%d:%g", i, d];
                [doc addSubview:b]; [self.controls addObject:b];
            }
            self.values[@(i)] = value;
            left -= 8;
        }
        NSTextField *name = [self text:@(c->name) size:12.5 white:0.94 frame:NSMakeRect(20, y + 19, left - 24, 17) into:doc];
        NSTextField *note = [self text:@(c->note) size:10 white:0.55 frame:NSMakeRect(20, y + 4, left - 24, 14) into:doc];
        name.toolTip = note.toolTip = @(c->note);
    }
    scroll.documentView = doc; [doc scrollPoint:NSMakePoint(0, doc.frame.size.height)];
    return self;
}
-(void)flipped:(NSSwitch *)s {
    size_t size = 0; uint8_t *base = runtime_main_module(&size);
    const char *why = wonder_trainer_set((int)s.tag, s.state == NSControlStateValueOn, base, size);
    const wonder_cheat_t *c = wonder_trainer_cheat((int)s.tag);
    s.state = c->on ? NSControlStateValueOn : NSControlStateValueOff;
    self.state.stringValue = why ? [NSString stringWithFormat:@"%s: %s", c->name, why] : [NSString stringWithFormat:@"%s %s", c->name, c->on ? "on" : "off"];
}
-(void)stepped:(NSButton *)b {
    NSArray<NSString *> *parts = [b.identifier componentsSeparatedByString:@":"];
    int i = parts[0].intValue;
    wonder_trainer_value(i, round((wonder_trainer_cheat(i)->value + parts[1].doubleValue) * 100) / 100);
    self.values[@(i)].stringValue = wtrainer_number(wonder_trainer_cheat(i));
}
@end
