/* The settings panel's Cheats page for Super Mario Bros. Wonder NS2 (Mac; included by settings_panel.h under GAME_WONDER2
   in place of cheat_tab.h). The game has no cheat file for this build, so the page searches the game's memory for a
   number the player sees, in the style of Cheat Engine: enter it, Scan, change it in the game, enter the new one, Narrow;
   then Write or Freeze. Everything is in this process. The number is entered with +/- buttons, so no key press reaches the
   game while the panel is open, and a controller can do all of it. */
#pragma once
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "wonder_trainer_view.h"

enum { WCHEAT_CHUNK = 1 << 22, WCHEAT_MAX_HITS = 1 << 23, WCHEAT_FEW = 16 };

/* Only the queue below touches these. */
static uint64_t *wcheat_hits;       /* rising addresses */
static size_t wcheat_count;
static uint8_t *wcheat_buf;         /* the scan's copy of game memory */
static dispatch_queue_t wcheat_queue;
static dispatch_source_t wcheat_timer;

static BOOL wcheat_alloc(void) {
    mach_vm_address_t a = 0, b = 0;
    if (!wcheat_hits && !mach_vm_allocate(mach_task_self(), &a, WCHEAT_MAX_HITS * sizeof(uint64_t), VM_FLAGS_ANYWHERE)) wcheat_hits = (uint64_t *)(uintptr_t)a;
    if (!wcheat_buf && !mach_vm_allocate(mach_task_self(), &b, WCHEAT_CHUNK, VM_FLAGS_ANYWHERE)) wcheat_buf = (uint8_t *)(uintptr_t)b;
    return wcheat_hits && wcheat_buf;
}

/* Every aligned 32-bit word of the writable memory that holds value. NO: more places than the list holds. */
static BOOL wcheat_scan(int32_t value) {
    mach_vm_address_t at = 0;
    mach_vm_size_t size, got;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t obj;
    uint64_t own_hits = (uintptr_t)wcheat_hits, own_buf = (uintptr_t)wcheat_buf;
    wcheat_count = 0;
    while (!mach_vm_region(mach_task_self(), &at, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &cnt, &obj)) {
        if ((info.protection & (VM_PROT_READ | VM_PROT_WRITE)) == (VM_PROT_READ | VM_PROT_WRITE)) {
            for (mach_vm_size_t off = 0; off < size; off += WCHEAT_CHUNK) {
                mach_vm_size_t len = size - off < WCHEAT_CHUNK ? size - off : WCHEAT_CHUNK;
                if (mach_vm_read_overwrite(mach_task_self(), at + off, len, (mach_vm_address_t)(uintptr_t)wcheat_buf, &got)) continue;
                const int32_t *w = (const int32_t *)wcheat_buf;
                for (size_t i = 0; i < got / 4; i++) {
                    if (w[i] != value) continue;
                    uint64_t a = at + off + i * 4;
                    if (a - own_hits < WCHEAT_MAX_HITS * sizeof(uint64_t) || a - own_buf < WCHEAT_CHUNK) continue;
                    if (wcheat_count == WCHEAT_MAX_HITS) { wcheat_count = 0; return NO; }
                    wcheat_hits[wcheat_count++] = a;
                }
            }
        }
        at += size;
        cnt = VM_REGION_BASIC_INFO_COUNT_64;
    }
    return YES;
}

static BOOL wcheat_read(uint64_t a, int32_t *v) {
    mach_vm_size_t got;
    return !mach_vm_read_overwrite(mach_task_self(), a, 4, (mach_vm_address_t)(uintptr_t)v, &got) && got == 4;
}
static void wcheat_put(uint64_t a, int32_t v) { mach_vm_write(mach_task_self(), a, (vm_offset_t)&v, 4); }

static void wcheat_narrow(int32_t value) {
    size_t kept = 0;
    for (size_t i = 0; i < wcheat_count; i++) { int32_t v; if (wcheat_read(wcheat_hits[i], &v) && v == value) wcheat_hits[kept++] = wcheat_hits[i]; }
    wcheat_count = kept;
}

static void wcheat_unfreeze(void) { if (wcheat_timer) { dispatch_source_cancel(wcheat_timer); wcheat_timer = nil; } }

/* Ten times a second, a number that dropped is put back. Anything else is memory the game has since used for another
   thing, and is left alone. */
static void wcheat_freeze(int32_t value) {
    wcheat_unfreeze();
    wcheat_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, wcheat_queue);
    dispatch_source_set_timer(wcheat_timer, DISPATCH_TIME_NOW, NSEC_PER_SEC / 10, NSEC_PER_SEC / 50);
    dispatch_source_set_event_handler(wcheat_timer, ^{
        for (size_t i = 0; i < wcheat_count; i++) { int32_t v; if (wcheat_read(wcheat_hits[i], &v) && v >= 0 && v < value) wcheat_put(wcheat_hits[i], value); }
    });
    dispatch_resume(wcheat_timer);
}

@interface TOTKSearchView:NSView
@property(strong) NSTextField *number, *state;
@property(strong) NSMutableArray<NSButton *> *steps;
@property(strong) NSButton *scan, *narrow, *write, *freeze;
@property(copy) void (^targetsChanged)(void);
@property int value, frozenAt;      /* frozenAt: -1 when nothing is frozen */
@property size_t places;
@property BOOL busy, scanned;
@property(copy) NSString *message;
@end

@implementation TOTKSearchView
-(NSTextField *)label:(NSString *)text size:(CGFloat)size frame:(NSRect)frame {
    NSTextField *l = [NSTextField wrappingLabelWithString:text];
    l.font = [NSFont systemFontOfSize:size]; l.textColor = [NSColor colorWithCalibratedWhite:0.92 alpha:1];
    l.frame = frame; l.selectable = NO; [self addSubview:l];
    return l;
}
-(NSButton *)button:(NSString *)title action:(SEL)action x:(CGFloat *)x y:(CGFloat)y {
    NSButton *b = [NSButton buttonWithTitle:title target:self action:action];
    b.refusesFirstResponder = YES; [b sizeToFit];
    b.frame = NSMakeRect(*x, y, b.frame.size.width, b.frame.size.height);
    *x += b.frame.size.width + 6; [self addSubview:b];
    return b;
}
-(instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    if (!wcheat_queue) wcheat_queue = dispatch_queue_create("wonder.cheat", DISPATCH_QUEUE_SERIAL);
    CGFloat W = frame.size.width, y = frame.size.height - 58, x;
    self.value = 0; self.frozenAt = -1; self.steps = [NSMutableArray array];
    [self label:@("Enter the number you see, Scan, change it in the game, enter the new one, Narrow. Repeat until 16 places or fewer, then enter what you want and Write or Freeze.")
           size:11.5 frame:NSMakeRect(18, y, W - 36, 46)];
    y -= 46;
    self.number = [self label:@"0" size:26 frame:NSMakeRect(18, y - 4, 90, 34)];
    x = 112;
    for (NSNumber *step in @[@(-100), @(-10), @(-1), @1, @10, @100]) {
        NSButton *b = [self button:[NSString stringWithFormat:@"%+d", step.intValue] action:@selector(step:) x:&x y:y];
        b.tag = step.intValue; [self.steps addObject:b];
    }
    y -= 46; x = 18;
    self.scan = [self button:@"Scan" action:@selector(doScan:) x:&x y:y];
    self.narrow = [self button:@"Narrow" action:@selector(doNarrow:) x:&x y:y];
    self.write = [self button:@"Write" action:@selector(doWrite:) x:&x y:y];
    self.freeze = [self button:@"Stop freezing" action:@selector(doFreeze:) x:&x y:y];
    y -= 46;
    self.state = [self label:@"" size:13 frame:NSMakeRect(18, y - 10, W - 36, 36)];
    [self refresh];
    return self;
}
-(void)refresh {
    self.number.stringValue = [NSString stringWithFormat:@"%d", self.value];
    BOOL idle = !self.busy, few = self.scanned && self.places > 0 && self.places <= WCHEAT_FEW;
    self.scan.enabled = idle;
    self.narrow.enabled = idle && self.scanned && self.places > 0;
    self.write.enabled = idle && few;
    self.freeze.enabled = idle && (few || self.frozenAt >= 0);
    self.freeze.title = self.frozenAt >= 0 ? @"Stop freezing" : @"Freeze";
    NSString *line = self.busy ? @"Searching…" : !self.scanned ? @"Nothing searched yet"
        : [NSString stringWithFormat:@"%zu place%s", self.places, self.places == 1 ? "" : "s"];
    if (self.frozenAt >= 0) line = [line stringByAppendingFormat:@" · frozen at %d", self.frozenAt];
    if (self.message) line = [line stringByAppendingFormat:@" · %@", self.message];
    self.state.stringValue = line;
}
-(void)step:(NSButton *)b { self.value = MAX(0, MIN(99999, self.value + (int)b.tag)); [self refresh]; }
/* work runs on the queue and returns a message (or nil); the page is updated when it is done. */
-(void)run:(NSString *(^)(void))work {
    self.busy = YES; self.message = nil; [self refresh];
    __weak TOTKSearchView *weakSelf = self;
    dispatch_async(wcheat_queue, ^{
        NSString *message = work();
        size_t places = wcheat_count;
        dispatch_async(dispatch_get_main_queue(), ^{
            TOTKSearchView *page = weakSelf; if (!page) return;
            page.busy = NO; page.places = places; page.message = message; [page refresh];
            if (page.targetsChanged) page.targetsChanged();
        });
    });
}
-(void)doScan:(id)sender {
    (void)sender; int32_t v = self.value; self.scanned = YES; self.frozenAt = -1;
    [self run:^NSString *{
        wcheat_unfreeze();
        if (!wcheat_alloc()) return @"no memory for the search";
        return wcheat_scan(v) ? nil : @"too many places: search when the number is less common";
    }];
}
-(void)doNarrow:(id)sender {
    (void)sender; int32_t v = self.value;
    [self run:^NSString *{ wcheat_narrow(v); return nil; }];
}
-(void)doWrite:(id)sender {
    (void)sender; int32_t v = self.value;
    [self run:^NSString *{ for (size_t i = 0; i < wcheat_count; i++) wcheat_put(wcheat_hits[i], v); return [NSString stringWithFormat:@"wrote %d", v]; }];
}
-(void)doFreeze:(id)sender {
    (void)sender; int32_t v = self.value;
    BOOL on = self.frozenAt < 0; self.frozenAt = on ? v : -1;
    [self run:^NSString *{
        if (!on) { wcheat_unfreeze(); return nil; }
        for (size_t i = 0; i < wcheat_count; i++) wcheat_put(wcheat_hits[i], v);
        wcheat_freeze(v); return nil;
    }];
}
-(NSArray<NSView *> *)targets {
    NSMutableArray<NSView *> *t = [NSMutableArray array];
    for (NSButton *b in [self.steps arrayByAddingObjectsFromArray:@[self.scan, self.narrow, self.write, self.freeze]]) if (b.enabled) [t addObject:b];
    return t;
}
@end

/* The page: the trainer and the memory search, one at a time. */
@interface TOTKCheatsPage:NSView
@property(strong) NSSegmentedControl *which;
@property(strong) TOTKTrainerView *trainer;
@property(strong) TOTKSearchView *search;
@property(copy) void (^targetsChanged)(void);
@end
@implementation TOTKCheatsPage
-(instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    CGFloat W = frame.size.width, H = frame.size.height;
    self.which = [NSSegmentedControl segmentedControlWithLabels:@[@"Trainer", @"Search"] trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(picked:)];
    self.which.selectedSegment = 0; self.which.refusesFirstResponder = YES; [self.which sizeToFit];
    self.which.frame = NSMakeRect((W - self.which.frame.size.width) / 2, H - self.which.frame.size.height - 6, self.which.frame.size.width, self.which.frame.size.height);
    [self addSubview:self.which];
    NSRect inner = NSMakeRect(0, 0, W, NSMinY(self.which.frame) - 6);
    self.trainer = [[TOTKTrainerView alloc] initWithFrame:inner]; [self addSubview:self.trainer];
    self.search = [[TOTKSearchView alloc] initWithFrame:inner]; self.search.hidden = YES; [self addSubview:self.search];
    __weak TOTKCheatsPage *weakSelf = self;
    self.search.targetsChanged = ^{ if (weakSelf.targetsChanged) weakSelf.targetsChanged(); };
    return self;
}
-(void)picked:(id)sender {
    (void)sender; self.trainer.hidden = self.which.selectedSegment != 0; self.search.hidden = !self.trainer.hidden;
    if (self.targetsChanged) self.targetsChanged();
}
-(void)refresh { [self.search refresh]; }
-(NSArray<NSView *> *)targets {
    return [@[self.which] arrayByAddingObjectsFromArray:self.search.hidden ? self.trainer.controls : [self.search targets]];
}
@end

@interface TOTKSettingsPanel (CheatsTab)
-(NSView *)cheatsPageWithFrame:(NSRect)frame;
-(void)refreshCheatsPage;
-(NSArray<NSView *> *)cheatsPageTargets;
@end
@implementation TOTKSettingsPanel (CheatsTab)
-(NSView *)cheatsPageWithFrame:(NSRect)frame {
    TOTKCheatsPage *page = [[TOTKCheatsPage alloc] initWithFrame:frame];
    __weak TOTKSettingsPanel *weakSelf = self;
    page.targetsChanged = ^{ TOTKSettingsPanel *panel = weakSelf; if (panel && panel.page == SETTINGS_PAGE_CHEATS) [panel updateTargets]; };
    return page;
}
-(void)refreshCheatsPage { [(TOTKCheatsPage *)self.pages[SETTINGS_PAGE_CHEATS] refresh]; }
-(NSArray<NSView *> *)cheatsPageTargets { return [(TOTKCheatsPage *)self.pages[SETTINGS_PAGE_CHEATS] targets]; }
@end
