/* Shared macOS front end. Installing the menu item opens no sockets.
   The code to scan shows on the settings panel's input page in a game whose runtime folder links
   phone_settings_rows.h, and in a window of its own (below) in a game without the shared panel. */
#pragma once
#import <Cocoa/Cocoa.h>
#import <CoreImage/CoreImage.h>
#include <ifaddrs.h>
#include <net/if.h>
#include "phone_server.h"

static NSString *phone_text(NSString *zh, NSString *en);   // in the language of what shows it

static NSArray<NSString *> *phone_addresses(void) {
    struct ifaddrs *interfaces;
    if (getifaddrs(&interfaces)) return @[];
    NSMutableArray *addresses = [NSMutableArray array];
    for (struct ifaddrs *i = interfaces; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) ||
            (i->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT))) continue;
        struct in_addr addr = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
        uint32_t ip = ntohl(addr.s_addr);
        if (ip >> 24 != 10 && ip >> 20 != 0xac1 && ip >> 16 != 0xc0a8) continue;
        NSString *host = @(inet_ntoa(addr));
        if ([addresses containsObject:host]) continue;
        if (!strncmp(i->ifa_name, "en", 2)) [addresses insertObject:host atIndex:0];
        else [addresses addObject:host];
    }
    freeifaddrs(interfaces);
    return addresses;
}

/* The code on white, `side` points square, its modules in whole pixels. nil without a link. */
static NSImage *phone_qr(NSString *url, CGFloat side) {
    // AppKit loads Core Image. Keep the existing Cocoa-only link rules.
    CIFilter *filter = [NSClassFromString(@"CIFilter") filterWithName:@"CIQRCodeGenerator"];
    [filter setValue:[url dataUsingEncoding:NSUTF8StringEncoding] forKey:@"inputMessage"];
    CIImage *code = url ? filter.outputImage : nil;
    if (!code) return nil;
    CGFloat modules = code.extent.size.width;
    return [NSImage imageWithSize:NSMakeSize(side, side) flipped:NO drawingHandler:^BOOL(NSRect rect) {
        [NSColor.whiteColor setFill];
        NSRectFill(rect);
        NSGraphicsContext *context = NSGraphicsContext.currentContext;
        context.imageInterpolation = NSImageInterpolationNone;
        CGFloat pixels = fmax(1, fabs(CGContextConvertSizeToDeviceSpace(context.CGContext, CGSizeMake(1, 1)).width));
        CGFloat size = modules * floor(side * pixels / (modules + 8)) / pixels, origin = floor((side - size) / 2);
        return [[NSCIImageRep imageRepWithCIImage:code] drawInRect:NSMakeRect(origin, origin, size, size)];
    }];
}

static void phone_show(void);      // the code on screen
static void phone_changed(void);   // what shows it is out of date

/* The phone controller: what the player asked for and how it went. One for the run, whatever shows it: the settings
   panel is made again at every opening, and the phone keeps working with the panel or the window closed. */
@interface MNGPhone : NSObject
@property BOOL on, secure;
@property int seat;                   // whose code is shown
@property (copy) NSString *address;   // the network it listens on
@property (copy) NSString *error;     // why it does not. It stays on, so another network can be picked
@property NSURL *certificate;         // for the phone, with HTTPS
@property MNGPhoneServer *server;
@property NSMenuItem *stopItem;
@property NSUInteger generation;
@property (readonly) NSString *url;   // nil until it listens
@property (readonly) BOOL live;       // a phone is on that seat
@property (readonly) NSString *status;
- (NSArray<NSString *> *)networks;
- (void)start;
- (void)stop;
- (void)copyLink;
- (void)showCertificate;
@end

@implementation MNGPhone
- (instancetype)init {
    if (!(self = [super init])) return nil;
    _server = [MNGPhoneServer new];
    __weak MNGPhone *weakSelf = self;
    _server.changed = ^{ phone_changed(); };
    _server.ready = ^(BOOL ok) {
        if (ok) phone_changed();
        else [weakSelf fail:nil];
    };
    return self;
}

- (NSArray<NSString *> *)networks { return phone_addresses(); }

- (NSURL *)folder {
    NSURL *support = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    return [support URLByAppendingPathComponent:@"MacNativeGames/PhonePad"];
}

- (NSPasteboard *)pasteboard { return NSPasteboard.generalPasteboard; }
- (NSString *)url { return [_server url:_seat]; }
- (BOOL)live { return [_server connected:_seat]; }

- (NSString *)status {
    if (_error) return _error;
    if (!self.url) return phone_text(@"正在启动…", @"Starting…");
    return self.live ? phone_text(@"已连接 · 可以开始游戏", @"Connected · Ready to play")
                     : phone_text(@"等待手机扫码", @"Waiting for phone");
}

- (void)fail:(NSString *)reason {
    self.error = reason ?: phone_text(@"启动失败，请检查网络并重试", @"Could not start. Check your network.");
    phone_changed();
}

- (void)start {
    NSUInteger generation = ++_generation;
    [_server stop];
    _on = YES;
    _stopItem.hidden = NO;
    _certificate = nil;
    self.error = nil;
    phone_changed();
    NSArray<NSString *> *networks = [self networks];
    if (![networks containsObject:_address ?: @""]) self.address = networks.firstObject;
    NSString *ip = _address;
    if (!ip) {
        [self fail:phone_text(@"没有内网地址，请连接 Wi-Fi 或以太网", @"No local network. Connect to Wi-Fi.")];
        return;
    }
    if (!_secure) {
        if (![_server start:ip identity:nil]) [self fail:nil];
        return;
    }
    NSURL *folder = [[self folder] URLByAppendingPathComponent:ip];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        sec_identity_t identity = phone_identity(folder, ip);
        dispatch_async(dispatch_get_main_queue(), ^{
            // Ignore stale work after changing networks or turning off the pad.
            if (self.generation != generation) return;
            if (!identity) {
                [self fail:phone_text(@"无法载入 HTTPS 证书", @"Could not load HTTPS certificate")];
                return;
            }
            self.certificate = phone_certificate(folder);
            if (![self.server start:ip identity:identity]) [self fail:nil];
        });
    });
}

- (void)stop {
    ++_generation;
    [_server stop];
    _on = NO;
    _stopItem.hidden = YES;
    self.error = nil;
    phone_changed();
}

- (void)copyLink {
    NSString *url = self.url;
    if (!url) return;
    NSPasteboard *board = [self pasteboard];
    [board clearContents];
    [board setString:url forType:NSPasteboardTypeString];
}

- (void)showCertificate {
    if (_certificate) [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[_certificate]];
}

- (void)open:(id)sender {
    (void)sender;
    if (!_on || _error) [self start];
    phone_show();
}

- (void)stop:(id)sender {
    (void)sender;
    [self stop];
}
@end

static MNGPhone *g_phone;
static MNGPhone *phone_controller(void) {   // main thread
    if (!g_phone) g_phone = [MNGPhone new];
    return g_phone;
}

#if !__has_include("phone_settings_rows.h")
static NSString *phone_text(NSString *zh, NSString *en) {
    const char *language = getenv("TOTK_UI_LANG");
    if (language && *language) return !strncmp(language, "zh", 2) ? zh : en;
    return [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"] ? zh : en;
}

/* A game without the shared settings panel. Closing the window keeps the phone on. */
@interface MNGPhoneWindow : NSObject
@property NSPanel *panel;
@property NSImageView *qr;
@property NSTextField *status, *hint;
@property NSPopUpButton *network;
@property NSSegmentedControl *player;
@property NSButton *secure, *certificate, *linkButton;
@property (copy) NSString *shown;   // the link its picture is of
@end

@implementation MNGPhoneWindow
- (instancetype)init {
    if (!(self = [super init])) return nil;
    _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 364, 510)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
        backing:NSBackingStoreBuffered defer:NO];
    _panel.title = phone_text(@"手机手柄", @"Phone Controller");
    _panel.releasedWhenClosed = NO;
    _panel.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorMoveToActiveSpace;
    _panel.floatingPanel = YES;
    _panel.becomesKeyOnlyIfNeeded = YES;
    [_panel center];
    NSView *view = _panel.contentView;
    NSTextField *help = [NSTextField wrappingLabelWithString:phone_text(
        @"连入同一可信网络，手机扫码后横握即可。\n关闭窗口后仍可使用，选择「停用」断开。",
        @"Scan on the same trusted LAN. Hold sideways.\nClosing this window keeps the controller on.")];
    help.alignment = NSTextAlignmentCenter;
    help.frame = NSMakeRect(8, 456, 348, 42);
    [view addSubview:help];
    _network = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(60, 420, 244, 28) pullsDown:NO];
    _network.target = self;
    _network.action = @selector(restart:);
    [view addSubview:_network];
#if MNG_PHONE_SEATS == 2
    _network.frame = NSMakeRect(28, 420, 186, 28);
    _player = [NSSegmentedControl segmentedControlWithLabels:@[@"1P", @"2P"] trackingMode:NSSegmentSwitchTrackingSelectOne
                                                     target:self action:@selector(pickSeat:)];
    _player.frame = NSMakeRect(224, 422, 110, 26);
    [view addSubview:_player];
#endif
    _secure = [NSButton checkboxWithTitle:phone_text(@"HTTPS（体感）", @"HTTPS (motion)") target:self action:@selector(restart:)];
    _secure.frame = NSMakeRect(42, 380, 152, 28);
    [view addSubview:_secure];
    _certificate = [NSButton buttonWithTitle:phone_text(@"显示证书", @"Show Certificate") target:self action:@selector(showCertificate:)];
    _certificate.frame = NSMakeRect(184, 377, 150, 34);
    [view addSubview:_certificate];
    _qr = [[NSImageView alloc] initWithFrame:NSMakeRect(62, 130, 240, 240)];
    [view addSubview:_qr];
    _status = [NSTextField labelWithString:@""];
    _status.frame = NSMakeRect(8, 97, 348, 22);
    _status.alignment = NSTextAlignmentCenter;
    _status.font = [NSFont boldSystemFontOfSize:15];
    [view addSubview:_status];
    _hint = [NSTextField labelWithString:@""];
    _hint.textColor = NSColor.secondaryLabelColor;
    _hint.alignment = NSTextAlignmentCenter;
    _hint.frame = NSMakeRect(8, 70, 348, 20);
    [view addSubview:_hint];
    _linkButton = [NSButton buttonWithTitle:phone_text(@"复制链接", @"Copy Link") target:self action:@selector(copyLink:)];
    NSButton *stop = [NSButton buttonWithTitle:phone_text(@"停用", @"Turn Off") target:phone_controller() action:@selector(stop:)];
    NSButton *done = [NSButton buttonWithTitle:phone_text(@"返回游戏", @"Play") target:_panel action:@selector(orderOut:)];
    done.keyEquivalent = @"\r";
    int x = 18;
    for (NSButton *b in @[_linkButton, stop, done]) {
        b.frame = NSMakeRect(x, 18, 108, 36);
        [view addSubview:b];
        x += 110;
    }
    return self;
}

- (void)refresh {
    MNGPhone *phone = phone_controller();
    if (!phone.on) {
        [_panel orderOut:nil];
        return;
    }
    NSArray<NSString *> *networks = [phone networks];
    if (![_network.itemTitles isEqualToArray:networks]) {
        [_network removeAllItems];
        [_network addItemsWithTitles:networks];
    }
    if (phone.address) [_network selectItemWithTitle:phone.address];
    _player.selectedSegment = phone.seat;
    _secure.state = phone.secure ? NSControlStateValueOn : NSControlStateValueOff;
    NSString *url = phone.url;
    if (![url ?: @"" isEqualToString:_shown ?: @""]) {
        self.shown = url;
        _qr.image = phone_qr(url, 240);
    }
    _linkButton.enabled = url != nil;
    _certificate.enabled = url && phone.certificate;
    _status.stringValue = url && !_qr.image ? phone_text(@"二维码生成失败，请复制链接", @"QR unavailable. Copy the link.") : phone.status;
    _status.textColor = phone.error ? NSColor.systemRedColor : phone.live ? NSColor.systemGreenColor : NSColor.labelColor;
    _hint.stringValue = phone.secure ? phone_text(@"首次请将 .cer 文件传到手机，安装并信任后扫码", @"Install and trust the .cer on your phone first.")
                                     : phone_text(@"仅限可信网络，请勿分享链接", @"Use a trusted LAN. Keep the link private.");
}

- (void)restart:(id)sender {
    (void)sender;
    MNGPhone *phone = phone_controller();
    phone.secure = _secure.state == NSControlStateValueOn;
    phone.address = _network.titleOfSelectedItem;
    [phone start];
}

- (void)pickSeat:(id)sender {
    (void)sender;
    phone_controller().seat = (int)_player.selectedSegment;
    [self refresh];
}

- (void)copyLink:(id)sender { (void)sender; [phone_controller() copyLink]; }
- (void)showCertificate:(id)sender { (void)sender; [phone_controller() showCertificate]; }
@end

static MNGPhoneWindow *phoneWindow;
static void phone_changed(void) { [phoneWindow refresh]; }
static void phone_show(void) {
    if (!phoneWindow) phoneWindow = [MNGPhoneWindow new];
    [phoneWindow refresh];
    [phoneWindow.panel orderFront:nil];
}
#endif

static void phone_install_menu(void) {
    if (!NSApp.mainMenu) NSApp.mainMenu = [NSMenu new];
    NSMenu *app = NSApp.mainMenu.itemArray.firstObject.submenu;
    if (!app) {
        app = [NSMenu new];
        [NSApp.mainMenu insertItemWithTitle:@"" action:nil keyEquivalent:@"" atIndex:0].submenu = app;
    }
    MNGPhone *controller = phone_controller();
    // Preserve existing settings items and leave Quit last.
    NSInteger index = MAX(0, app.numberOfItems - 1);
    NSMenuItem *open = [app insertItemWithTitle:phone_text(@"手机手柄…", @"Phone Controller…")
                                         action:@selector(open:) keyEquivalent:@"g" atIndex:index];
    open.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
    open.target = controller;
    controller.stopItem = [app insertItemWithTitle:phone_text(@"停用手机手柄", @"Turn Off Phone Controller")
                                            action:@selector(stop:) keyEquivalent:@"" atIndex:index + 1];
    controller.stopItem.target = controller;
    controller.stopItem.hidden = YES;
    [app insertItem:NSMenuItem.separatorItem atIndex:index + 2];
}
