/* Fire Emblem's settings panel is a copy of its own (games/fefw/runtime/settings_panel.h): the phone controller's rows on
   it, in windows of several sizes. What the panel asks of the rest of the game answers 0 (test_phone_pad.py), except for
   the calls below, which fill something in. The rows themselves: phone_rows_probe.h. */
#include "../games/fefw/runtime/frontend.m"
#include "phone_probe.h"

void runtime_phone_pad_set(int seat, const uint8_t *sample) { (void)seat; (void)sample; }
void runtime_dsu_settings(RuntimeDSUSettings *out) { *out = (RuntimeDSUSettings){.endpoint = "127.0.0.1:26760"}; }
void runtime_dsu_status(RuntimeDSUStatus *out) { *out = (RuntimeDSUStatus){0}; }
int runtime_users_active(RuntimeUser *out) { *out = (RuntimeUser){.name = "Local"}; return 0; }
int runtime_users_next(RuntimeUser *out) { return runtime_users_active(out); }
int runtime_users_get(RuntimeUser *out, int max) { return max > 0 && !runtime_users_active(out); }

static NSString *const phoneSwitch = @"Phone as a controller (scan a code)";

static TOTKSettingRow *row(NSString *title) {
    for (TOTKSettingRow *r in settingsPanel.allRows) if ([r.title isEqualToString:title]) return r;
    return nil;
}

static void flip(BOOL on) {
    NSSwitch *control = (NSSwitch *)row(phoneSwitch).control;
    control.state = on ? NSControlStateValueOn : NSControlStateValueOff;
    [row(phoneSwitch) changed:control];
}

static MNGPhoneCard *card(void) {
    for (TOTKSettingRow *r in settingsPanel.allRows) if ([r.control isKindOfClass:MNGPhoneCard.class]) return (MNGPhoneCard *)r.control;
    return nil;
}

/* The panel is in the window and no row covers another. How tall the rows of the other pages are. */
static NSArray<NSNumber *> *rows_fit(void) {
    assert(NSContainsRect(window.contentView.bounds, settingsPanel.frame));
    NSMutableArray<NSNumber *> *heights = [NSMutableArray array];
    for (NSInteger page = 0; page < SETTINGS_PAGE_BINDINGS; page++) {
        NSView *document = settingsPanel.pages[(NSUInteger)page];
        assert(NSContainsRect(settingsPanel.bounds, document.frame));
        if ([document isKindOfClass:NSScrollView.class]) document = ((NSScrollView *)document).documentView;
        CGFloat bottom = NSMaxY(document.bounds);
        for (TOTKSettingRow *r in settingsPanel.allRows) if (r.page == page) {
            NSView *band = r.control.superview;
            assert(band.superview == document && NSContainsRect(document.bounds, band.frame) && NSMaxY(band.frame) <= bottom);
            bottom = NSMinY(band.frame);
            if (page != SETTINGS_PAGE_INPUT) [heights addObject:@(band.frame.size.height)];
        }
    }
    return heights;
}

int main(void) { @autoreleasepool {
    [NSApplication sharedApplication];
    ProbePhone *phone = [ProbePhone new];
    g_phone = phone;
    const NSSize sizes[] = {{1280, 720}, {1920, 1080}, {1728, 486}, {640, 480}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        NSRect frame = {.size = sizes[i]};
        window = [[NSWindow alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        window.alphaValue = 0; window.hasShadow = NO; window.ignoresMouseEvents = YES;   // never seen
        window.contentView = [[TOTKInputView alloc] initWithFrame:frame];
        phone_show();
        assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_INPUT && settingsPanel.rows[0] == row(phoneSwitch) && !card());
        NSArray<NSNumber *> *others = rows_fit();
        NSUInteger count = settingsPanel.rows.count;

        flip(YES);
        phone_wait(^{ return (BOOL)(phone.url && [card().shown isEqualToString:phone.url]); });
        assert([rows_fit() isEqualToArray:others] && settingsPanel.rows.count == count + 3);
        assert(!card().enclosingScrollView || NSContainsRect(card().visibleRect, card().bounds));
        phone_wait(^{ return [phone_read(phone_picture(settingsPanel)) isEqualToString:phone.url]; });

        flip(NO);
        phone_wait(^{ return (BOOL)(settingsPanel.rows.count == count); });
        assert(!phone.server.listener && [rows_fit() isEqualToArray:others]);
        settings_show(0);
        [settingsPanel.timer invalidate];
    }
    puts("pass: phone controller on Fire Emblem's panel");
    return 0;
}}
