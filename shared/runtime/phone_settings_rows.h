/* The phone controller on the settings panel's input page: a switch and, while it is on, the code to scan with its link,
   HTTPS and network. A game's settings_game.h includes this after the panel's row helpers (as dsu_settings_rows.h) and
   adds the rows first on the page. The link to this file in the game's runtime folder is what puts the phone in its
   panel: phone_panel.h makes a window of its own for a game without it. */
#pragma once
#include "phone_panel.h"

static NSString *phone_text(NSString *zh, NSString *en) { return TOTK_UI(zh, en); }   // the panel's language

/* The code, and beside it how the phone is doing and what to do with it. */
@interface MNGPhoneCard : NSControl
@property NSImageView *code;
@property NSTextField *status, *help;
@property (copy) NSString *shown;   // the link the picture is of, at its size
@property CGFloat side;
@end

@implementation MNGPhoneCard
- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _code = [NSImageView new];
    _code.wantsLayer = YES;
    _code.layer.cornerRadius = 6;
    _code.layer.masksToBounds = YES;
    _code.layer.backgroundColor = [NSColor colorWithCalibratedWhite:1 alpha:.08].CGColor;
    _code.accessibilityLabel = settings_text("手机手柄二维码", "Phone controller code");
    _status = [NSTextField wrappingLabelWithString:@""];
    _status.font = [NSFont systemFontOfSize:15 weight:NSFontWeightSemibold];
    _help = [NSTextField wrappingLabelWithString:settings_text(
        "手机和这台 Mac 连同一个可信的 Wi-Fi，用相机扫码打开，横着拿。\n关掉设置后手机照样能用。要断开就关掉上面的开关。\n链接只给自己用，不要发给别人。",
        "Join the same trusted Wi-Fi as this Mac, scan the code with the phone's camera and hold it sideways.\n"
        "It keeps working with the settings closed. Turn the switch above off to disconnect.\nKeep the link to yourself.")];
    _help.font = [NSFont systemFontOfSize:12];
    _help.textColor = [NSColor colorWithCalibratedWhite:.78 alpha:1];
    for (NSTextField *text in @[_status, _help]) text.selectable = NO;   // it takes no key presses from the panel
    for (NSView *view in @[_code, _status, _help]) [self addSubview:view];
    return self;
}

- (NSView *)hitTest:(NSPoint)point { (void)point; return nil; }   // nothing to press: a drag on it moves the panel

- (void)setFrameSize:(NSSize)size {
    [super setFrameSize:size];
    CGFloat side = fmax(0, floor(size.height) - 16), x = side + 28, width = fmax(0, size.width - x - 12);
    _code.frame = NSMakeRect(12, 8, side, side);
    _status.frame = NSMakeRect(x, fmax(0, size.height - 48), width, 40);
    _help.frame = NSMakeRect(x, 8, width, fmax(0, size.height - 60));
}

- (void)update {
    MNGPhone *phone = phone_controller();
    NSString *url = phone.url;
    CGFloat side = _code.bounds.size.width;
    if (side != _side || ![url ?: @"" isEqualToString:_shown ?: @""]) {
        self.side = side;
        self.shown = url;
        _code.image = phone_qr(url, side);
    }
    NSString *status = phone.live ? settings_text("已连接 · 关掉设置就能玩", "Connected · Close the settings to play")
                     : url && !_code.image ? settings_text("二维码生成失败，请复制链接", "No code. Copy the link instead.") : phone.status;
#if MNG_PHONE_SEATS == 2
    status = [NSString stringWithFormat:@"%dP · %@", phone.seat + 1, status];
#endif
    if (![_status.stringValue isEqualToString:status]) _status.stringValue = status;
    _status.textColor = phone.error ? NSColor.systemRedColor : phone.live ? NSColor.systemGreenColor : NSColor.whiteColor;
}
@end

@interface MNGPhoneRow : TOTKSettingRow
@end
@implementation MNGPhoneRow
- (void)refresh { [(MNGPhoneCard *)self.control update]; }
@end

/* What the rows on screen were made for. Only these add or remove rows; anything else changes what they say. */
static NSString *phoneLayout;
static NSString *settings_phone_layout(void) {
    MNGPhone *phone = phone_controller();
    return phone.on ? [NSString stringWithFormat:@"%d %@", phone.secure, [[phone networks] componentsJoinedByString:@" "]] : @"";
}

/* On the next turn of the main queue: a row's own switch may have asked, and its row may go. */
static void phone_changed(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!settingsOpen) return;
        if ([settings_phone_layout() isEqualToString:phoneLayout]) settings_refresh_all();
        else settings_rebuild_in_place();
    });
}

static void phone_show(void) { settings_open_page(SETTINGS_PAGE_INPUT); }

static TOTKSettingRow *settings_phone_button(NSString *title, NSString *button, NSString *(^text)(void), void (^action)(void)) {
    TOTKSettingRow *r = [TOTKSettingRow new];
    r.title = title;
    r.text = text;
    r.buttonTitle = button;
    r.buttonAction = action;
    return r;
}

static void settings_phone_rows(NSMutableArray<TOTKSettingRow *> *rows) {
    MNGPhone *phone = phone_controller();
    phoneLayout = settings_phone_layout();
    [rows addObject:settings_row(settings_text("手机手柄（扫码连接）", "Phone as a controller (scan a code)"), nil, nil,
        ^int{ return phone.on; }, ^(int v) { if (v) [phone start]; else [phone stop]; })];
    if (!phone.on) return;

    NSUInteger first = rows.count;
#if MNG_PHONE_SEATS == 2
    [rows addObject:settings_row(settings_text("手机手柄给谁用", "Phone plays as"), @[@"1P", @"2P"], @[@0, @1],
        ^int{ return phone.seat; }, ^(int v) { phone.seat = v; phone_changed(); })];
#endif
    MNGPhoneRow *card = [MNGPhoneRow new];
    card.title = @"";
    card.extraRows = 5;
    card.control = [[MNGPhoneCard alloc] initWithFrame:NSZeroRect];
    [rows addObject:card];

    [rows addObject:settings_phone_button(settings_text("手机手柄链接", "Phone link"), settings_text("复制链接", "Copy Link"),
        ^NSString *{ return phone.url ? [NSURL URLWithString:phone.url].host : @"…"; },
        ^{
            if (!phone.url) return;
            [phone copyLink];
            settings_footer_note(settings_text("已复制手机手柄链接", "Phone link copied"), NO);
        })];
    [rows addObject:settings_row(settings_text("手机手柄 HTTPS（手机体感需要）", "Phone HTTPS (its motion needs it)"), nil, nil,
        ^int{ return phone.secure; }, ^(int v) { phone.secure = v; [phone start]; })];
    if (phone.secure)
        [rows addObject:settings_phone_button(settings_text("手机手柄证书（先在手机上安装并信任）", "Phone certificate (trust it on the phone first)"),
            settings_text("显示证书", "Show Certificate"),
            ^NSString *{ return phone.certificate.lastPathComponent ?: @"…"; }, ^{ [phone showCertificate]; })];

    NSArray<NSString *> *networks = [phone networks];
    if (networks.count > 1) {
        NSMutableArray<NSNumber *> *numbers = [NSMutableArray array];
        for (NSUInteger i = 0; i < networks.count; i++) [numbers addObject:@(i)];
        [rows addObject:settings_row(settings_text("手机手柄网络", "Phone network"), networks, numbers,
            ^int{ NSUInteger i = [networks indexOfObject:phone.address ?: @""]; return i == NSNotFound ? -1 : (int)i; },
            ^(int v) { phone.address = networks[(NSUInteger)v]; [phone start]; })];
    }
    for (NSUInteger i = first; i < rows.count; i++) rows[i].scrolls = YES;
}
