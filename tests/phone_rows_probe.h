/* settings_panel_probe.m "phone": the phone controller on the settings panel's input page (phone_settings_rows.h), with
   the game's own listener on 127.0.0.1. PHONE_TEST_DIR takes its certificate. PHONE_TEST_PNG: where pictures go. */
#pragma once
#include "phone_probe.h"

void runtime_phone_pad_set(int seat, const uint8_t *sample) { (void)seat; (void)sample; }
MNGPhoneMotion runtime_phone_motion(void) { return NULL; }
uint8_t runtime_phone_rumble(void) { return 0; }

static NSString *const phoneSwitch = @"Phone as a controller (scan a code)", *const phoneLink = @"Phone link",
    *const phoneHTTPS = @"Phone HTTPS (its motion needs it)", *const phoneNetwork = @"Phone network",
    *const phoneCertificate = @"Phone certificate (trust it on the phone first)";

/* The input page starts with these rows (the card has no title) and has no other of the phone's. */
static void phone_rows_are(NSArray<NSString *> *titles) {
    NSMutableArray<NSString *> *input = [NSMutableArray array];
    for (TOTKSettingRow *r in settingsPanel.allRows) if (r.page == SETTINGS_PAGE_INPUT) [input addObject:r.title];
    if (input.count > titles.count && [[input subarrayWithRange:NSMakeRange(0, titles.count)] isEqualToArray:titles] &&
        ![input[titles.count] hasPrefix:@"Phone"]) return;
    fprintf(stderr, "the input page has: %s\n", [input componentsJoinedByString:@" | "].UTF8String); abort();
}

static MNGPhoneCard *phone_card(void) {
    for (TOTKSettingRow *r in settingsPanel.allRows)
        if ([r.control isKindOfClass:MNGPhoneCard.class]) return (MNGPhoneCard *)r.control;
    return nil;
}

static void phone_says(NSString *status, NSColor *color) {
    phone_wait(^{ return [phone_card().status.stringValue isEqualToString:status]; });
    assert([phone_card().status.textColor isEqual:color]);
}

/* The code on the panel, the whole card in view, and the same code in VR's copy of it. A page turned to fades in. */
static void phone_code_is(NSString *link) {
    assert(link);
    phone_wait(^{ return [phone_card().shown isEqualToString:link]; });
    assert([phone_read(phone_picture(phone_card())) isEqualToString:link]);
    NSView *card = phone_card();
    assert(NSContainsRect(settingsPanel.bounds, [card convertRect:card.bounds toView:settingsPanel]));
    assert(!card.enclosingScrollView || NSContainsRect(card.visibleRect, card.bounds));
    phone_wait(^{ return [phone_read(phone_picture(settingsPanel)) isEqualToString:link]; });
    phone_wait(^{
        fakeHeadset = 1; settings_vr_capture(); fakeHeadset = 0;
        return [phone_read(headsetPicture) isEqualToString:link];
    });
}

/* How tall the rows of the other pages are: the phone's rows come and go without a change to them. */
static NSArray<NSNumber *> *phone_other_rows(void) {
    NSMutableArray<NSNumber *> *heights = [NSMutableArray array];
    for (TOTKSettingRow *r in settingsPanel.allRows)
        if (r.page < SETTINGS_PAGE_BINDINGS && r.page != SETTINGS_PAGE_INPUT) [heights addObject:@(r.control.superview.frame.size.height)];
    return heights;
}

static void phone_png(NSString *name) {   /* the panel over a stand-in for the game's picture, at 2x */
    const char *prefix = getenv("PHONE_TEST_PNG");
    if (!prefix) return;
    NSView *view = window.contentView;
    [view layoutSubtreeIfNeeded]; [view displayIfNeeded]; [CATransaction flush];
    NSSize size = view.bounds.size;
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)size.width * 2
        pixelsHigh:(NSInteger)size.height * 2 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
        colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    CGContextRef context = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep].CGContext;
    CGContextScaleCTM(context, 2, 2);
    CGContextSetRGBFillColor(context, .30, .45, .38, 1);
    CGContextFillRect(context, view.bounds);
    [view.layer renderInContext:context];
    CGContextFlush(context);
    NSString *file = [NSString stringWithFormat:@"%s-%@.png", prefix, name];
    assert([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES]);
}

static void phone_window(CGFloat width, CGFloat height) {
    settings_show(0); [window setContentSize:NSMakeSize(width, height)]; settings_show(1); tick();
    rows_fit();
}

static void phone_rows_probe(void) {
    window = probe_window();
    window.contentView = [[TOTKInputView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)];
    window.contentView.wantsLayer = YES;
    ProbePhone *phone = [ProbePhone new];
    g_phone = phone;
    phone_install_menu();
    NSMenuItem *stop = phone.stopItem;
    assert(stop.hidden);

    /* Off: one row at the top of the page, and nothing listens. */
    g_settings_page = SETTINGS_PAGE_INPUT; settings_show(1); rows_fit();
    phone_rows_are(@[phoneSwitch]);
    assert(!phone.on && !phone.server.listener && !switched(phoneSwitch));
    NSArray<NSNumber *> *others = phone_other_rows();
    phone_png(@"off-en");

    /* On: the code. The other pages keep their rows. */
    flip(phoneSwitch, YES);
    phone_wait(^{ return (BOOL)(phone.url != nil); });
    phone_rows_are(@[phoneSwitch, @"", phoneLink, phoneHTTPS]); rows_fit();
    assert([phone_other_rows() isEqualToArray:others] && !stop.hidden && switched(phoneSwitch));
    phone_code_is(phone.url);
    phone_says(@"Waiting for phone", NSColor.whiteColor);
    phone_png(@"on-en");
    assert([row(phoneLink).textLabel.stringValue isEqualToString:@"127.0.0.1"]);
    [row(phoneLink) changed:nil];
    assert([[phone.board stringForType:NSPasteboardTypeString] isEqualToString:phone.url]);
    assert([settingsPanel.versionLabel.stringValue isEqualToString:@"Phone link copied"]);

    /* A phone comes and goes: the same rows, their text new. */
    TOTKSettingsPanel *panel = settingsPanel;
    [phone connect:1]; phone_says(@"Connected · Close the settings to play", NSColor.systemGreenColor);
    [phone connect:0]; phone_says(@"Waiting for phone", NSColor.whiteColor);
    assert(settingsPanel == panel);

    /* The phone stays on with the settings closed, and nothing opens them. The shortcut shows the same code: over
       another page, closed, and the first time in VR, which has a page of its own to open on. */
    NSString *link = phone.url;
    settings_show(0); [phone connect:1]; tick(); tick();
    assert(!settingsOpen && phone.server.listener);
    [phone connect:0]; tick();
    NSEvent *shortcut = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
        modifierFlags:NSEventModifierFlagCommand | NSEventModifierFlagShift timestamp:0 windowNumber:window.windowNumber
        context:nil characters:@"g" charactersIgnoringModifiers:@"g" isARepeat:NO keyCode:5];
    for (int from = 0; from < 3; from++) {
        settings_show(from == 0); fakeVrEnabled = from == 2;
        if (from == 0) [settingsPanel selectPage:SETTINGS_PAGE_DISPLAY]; else g_settings_page = SETTINGS_PAGE_DISPLAY;
        assert([NSApp.mainMenu performKeyEquivalent:shortcut]); tick(); tick();
        assert(settingsOpen && settingsPanel.page == SETTINGS_PAGE_INPUT);
        phone_code_is(link);
        settings_show(0); fakeVrEnabled = 0;
    }

    /* Small and large windows: the code reads, and the other pages keep their rows. */
    const NSSize sizes[] = {{1920, 1080}, {1728, 486}, {960, 540}, {640, 480}, {1280, 720}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        phone_window(sizes[i].width, sizes[i].height);
        NSArray<NSNumber *> *with = phone_other_rows();
        phone_code_is(link);
        phone_png([NSString stringWithFormat:@"%.0fx%.0f", sizes[i].width, sizes[i].height]);
        phone.on = NO; settings_rebuild();
        assert([phone_other_rows() isEqualToArray:with]);
        phone.on = YES; settings_rebuild();
    }

    /* A controller: A turns it off and on again and stays on that row, held down it does so once, and the next row
       is the link: there is nothing to pick on the card. */
    pad_press(0); settingsPanel.controllerIndex = 0; pad_press(PAD_A);   /* the first press only shows the place */
    pad_press(PAD_A); tick(); tick();
    assert(!phone.on && settingsPanel.controllerIndex == 0); phone_rows_are(@[phoneSwitch]);
    pad_press(PAD_A); phone_wait(^{ return (BOOL)(phone.url != nil); });
    for (int i = 0; i < 3; i++) { [settingsPanel controllerPad:(RuntimeGamepadState){.connected = 1, .buttons = PAD_A} time:padAt += 1 active:YES]; tick(); }
    assert(phone.on && ![phone.url isEqualToString:link] && settingsPanel.controllerIndex == 0);
    phone_rows_are(@[phoneSwitch, @"", phoneLink, phoneHTTPS]);
    [phone.board clearContents];
    pad_press(PAD_DOWN); assert(settingsPanel.rows[(NSUInteger)settingsPanel.controllerIndex] == row(phoneLink));
    pad_press(PAD_A); assert([[phone.board stringForType:NSPasteboardTypeString] isEqualToString:phone.url]);

    /* HTTPS: its certificate to put on the phone, and a new link. The controller stays on its row as the next one comes. */
    pad_press(PAD_DOWN); pad_press(PAD_A);
    phone_wait(^{ return [phone.url hasPrefix:@"https://127.0.0.1:"]; });
    phone_rows_are(@[phoneSwitch, @"", phoneLink, phoneHTTPS, phoneCertificate]); rows_fit();
    assert(settingsPanel.rows[(NSUInteger)settingsPanel.controllerIndex] == row(phoneHTTPS) && switched(phoneHTTPS));
    phone_code_is(phone.url);
    assert([row(phoneCertificate).textLabel.stringValue isEqualToString:@"MNG Phone Controller.cer"]);
    assert([phone.certificate checkResourceIsReachableAndReturnError:nil]);
    phone_png(@"https-en");
    pad_press(PAD_A);
    phone_wait(^{ return [phone.url hasPrefix:@"http://"]; });

    /* A network it cannot listen on says so in place of the code. The other one works again. */
    phone.found = @[@"127.0.0.1", @"127.0.0.2"]; phone_changed(); tick(); tick();
    phone_rows_are(@[phoneSwitch, @"", phoneLink, phoneHTTPS, phoneNetwork]); shows(phoneNetwork, @"127.0.0.1");
    pick(phoneNetwork, @"127.0.0.2");
    phone_says(@"Could not start. Check your network.", NSColor.systemRedColor);
    assert(phone.on && !phone.url && !phone_card().code.image); shows(phoneNetwork, @"127.0.0.2");
    phone_png(@"error-en");
    pick(phoneNetwork, @"127.0.0.1");
    phone_wait(^{ return (BOOL)(phone.url != nil); });
    phone_code_is(phone.url);

    /* Off: the row alone, and nothing listens. No network at all, then one: the shortcut tries again. */
    [stop.target stop:stop]; tick(); tick();
    phone_rows_are(@[phoneSwitch]); assert(!phone.server.listener && stop.hidden);
    phone.found = @[];
    flip(phoneSwitch, YES);
    phone_says(@"No local network. Connect to Wi-Fi.", NSColor.systemRedColor);
    phone.found = @[@"127.0.0.1"];
    assert([NSApp.mainMenu performKeyEquivalent:shortcut]);
    phone_wait(^{ return (BOOL)(phone.url != nil); });
    phone_code_is(phone.url);

    /* Chinese: the panel's own language, on the card too. */
    setenv("TOTK_UI_LANG", "zh", 1); settings_rebuild(); tick();
    phone_says(@"等待手机扫码", NSColor.whiteColor);
    phone_png(@"on-zh");
    [phone connect:1]; phone_says(@"已连接 · 关掉设置就能玩", NSColor.systemGreenColor);
    phone.secure = YES; [phone start];
    phone_wait(^{ return [phone.url hasPrefix:@"https://"]; });
    phone_png(@"https-zh");
    [phone stop]; tick(); tick();
    phone_png(@"off-zh");
    settings_show(0); [settingsPanel.timer invalidate];
}
