/* Shared macOS front end. Installing the menu item opens no sockets. */
#pragma once
#import <Cocoa/Cocoa.h>
#import <CoreImage/CoreImage.h>
#include <ifaddrs.h>
#include <net/if.h>
#include "phone_server.h"

static NSString *phone_text(NSString *zh, NSString *en) {
    const char *language = getenv("TOTK_UI_LANG");
    if (language && *language) return !strncmp(language, "zh", 2) ? zh : en;
    return [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"] ? zh : en;
}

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

static NSImage *phone_qr(NSString *url) {
    // AppKit loads Core Image. Keep the existing Cocoa-only link rules.
    CIFilter *filter = [NSClassFromString(@"CIFilter") filterWithName:@"CIQRCodeGenerator"];
    [filter setValue:[url dataUsingEncoding:NSUTF8StringEncoding] forKey:@"inputMessage"];
    CIImage *code = filter.outputImage;
    if (!code) return nil;
    CGFloat side = code.extent.size.width, scale = floor(240 / (side + 8));
    return [NSImage imageWithSize:NSMakeSize(240, 240) flipped:NO drawingHandler:^BOOL(NSRect rect) {
        [NSColor.whiteColor setFill];
        NSRectFill(rect);
        NSGraphicsContext.currentContext.imageInterpolation = NSImageInterpolationNone;
        CGFloat origin = floor((240 - side * scale) / 2);
        return [[NSCIImageRep imageRepWithCIImage:code] drawInRect:NSMakeRect(origin, origin, side * scale, side * scale)];
    }];
}

@interface MNGPhonePanel : NSObject
@property NSPanel *panel;
@property NSImageView *qr;
@property NSTextField *status;
@property NSPopUpButton *network;
@property NSSegmentedControl *player;
@property MNGPhoneServer *server;
@property NSMenuItem *stopItem;
@property NSButton *secure, *certificate, *linkButton;
@property NSTextField *hint;
@property NSURL *certificateURL;
@property NSUInteger generation;
@end

@implementation MNGPhonePanel
- (int)seat { return _player ? (int)_player.selectedSegment : 0; }

- (void)updateStatus {
    BOOL live = [_server connected:self.seat];
    _status.stringValue = live ? phone_text(@"已连接 · 可以开始游戏", @"Connected · Ready to play")
                               : phone_text(@"等待手机扫码", @"Waiting for phone");
    _status.textColor = live ? NSColor.systemGreenColor : NSColor.labelColor;
}

- (void)showCode:(id)sender {
    (void)sender;
    if (!_server.host) return;
    _qr.image = phone_qr([_server url:self.seat]);
    [self updateStatus];
    if (!_qr.image) _status.stringValue = phone_text(@"二维码生成失败，请复制链接", @"QR unavailable. Copy the link.");
}

- (void)stop:(id)sender {
    (void)sender;
    ++_generation;
    [_server stop];
    _stopItem.hidden = YES;
    _qr.image = nil;
    [_panel orderOut:nil];
}

- (void)copyLink:(id)sender {
    (void)sender;
    if (!_server.host) return;
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:[_server url:self.seat] forType:NSPasteboardTypeString];
}

- (void)showCertificate:(id)sender {
    (void)sender;
    if (_certificateURL) [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[_certificateURL]];
}

- (void)started:(BOOL)ok {
    _linkButton.enabled = ok;
    _certificate.enabled = ok && _server.secure;
    if (ok) [self showCode:nil];
    else {
        _stopItem.hidden = YES;
        _qr.image = nil;
        _status.stringValue = phone_text(@"启动失败，请检查网络并重试", @"Could not start. Check your network.");
        _status.textColor = NSColor.systemRedColor;
    }
}

- (void)start:(id)sender {
    (void)sender;
    if (!_network.numberOfItems) {
        [self stop:nil];
        NSAlert *alert = [NSAlert new];
        alert.messageText = phone_text(@"无法开启手机手柄", @"Could not start phone controller");
        alert.informativeText = phone_text(@"请连接有内网 IPv4 地址的 Wi-Fi 或以太网，然后重试。",
                                            @"Connect to Wi-Fi or Ethernet with a private IPv4 address and try again.");
        [alert runModal];
        return;
    }
    NSUInteger generation = ++_generation;
    [_server stop];
    _stopItem.hidden = NO;
    _qr.image = nil;
    _certificateURL = nil;
    _certificate.enabled = _linkButton.enabled = NO;
    _status.stringValue = phone_text(@"正在启动…", @"Starting…");
    _status.textColor = NSColor.labelColor;
    NSString *ip = _network.titleOfSelectedItem;
    if (_secure.state != NSControlStateValueOn) {
        _hint.stringValue = phone_text(@"仅限可信网络，请勿分享链接", @"Use a trusted LAN. Keep the link private.");
        if (![_server start:ip identity:nil]) [self started:NO];
        return;
    }
    _hint.stringValue = phone_text(@"首次请将 .cer 文件传到手机，安装并信任后扫码",
                                   @"Install and trust the .cer on your phone first.");
    NSURL *support = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder = [[support URLByAppendingPathComponent:@"MacNativeGames/PhonePad"] URLByAppendingPathComponent:ip];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        sec_identity_t identity = phone_identity(folder, ip);
        dispatch_async(dispatch_get_main_queue(), ^{
            // Ignore stale work after changing networks or turning off the pad.
            if (self.generation != generation) return;
            if (!identity) {
                [self started:NO];
                self.status.stringValue = phone_text(@"无法载入 HTTPS 证书", @"Could not load HTTPS certificate");
                return;
            }
            self.certificateURL = phone_certificate(folder);
            if (![self.server start:ip identity:identity]) [self started:NO];
        });
    });
}

- (void)makePanel {
    _server = [MNGPhoneServer new];
    __weak MNGPhonePanel *weakSelf = self;
    _server.changed = ^{ [weakSelf updateStatus]; };
    _server.ready = ^(BOOL ok) { [weakSelf started:ok]; };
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
    _network.action = @selector(start:);
    [view addSubview:_network];
#if MNG_PHONE_SEATS == 2
    _network.frame = NSMakeRect(28, 420, 186, 28);
    _player = [NSSegmentedControl segmentedControlWithLabels:@[@"1P", @"2P"] trackingMode:NSSegmentSwitchTrackingSelectOne
                                                     target:self action:@selector(showCode:)];
    _player.frame = NSMakeRect(224, 422, 110, 26);
    _player.selectedSegment = 0;
    [view addSubview:_player];
#endif
    _secure = [NSButton checkboxWithTitle:phone_text(@"HTTPS（体感）", @"HTTPS (motion)") target:self action:@selector(start:)];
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
    NSButton *stop = [NSButton buttonWithTitle:phone_text(@"停用", @"Turn Off") target:self action:@selector(stop:)];
    NSButton *done = [NSButton buttonWithTitle:phone_text(@"返回游戏", @"Play") target:_panel action:@selector(orderOut:)];
    done.keyEquivalent = @"\r";
    int x = 18;
    for (NSButton *b in @[_linkButton, stop, done]) {
        b.frame = NSMakeRect(x, 18, 108, 36);
        [view addSubview:b];
        x += 110;
    }
}

- (void)open:(id)sender {
    (void)sender;
    if (!_panel) [self makePanel];
    if (_stopItem.hidden) {
        [_network removeAllItems];
        [_network addItemsWithTitles:phone_addresses()];
        _player.selectedSegment = 0;
        [self start:nil];
    }
    if (!_stopItem.hidden) [_panel orderFront:nil];
}
@end

static void phone_install_menu(void) {
    static MNGPhonePanel *controller;
    if (!NSApp.mainMenu) NSApp.mainMenu = [NSMenu new];
    NSMenu *app = NSApp.mainMenu.itemArray.firstObject.submenu;
    if (!app) {
        app = [NSMenu new];
        [NSApp.mainMenu insertItemWithTitle:@"" action:nil keyEquivalent:@"" atIndex:0].submenu = app;
    }
    controller = [MNGPhonePanel new];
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
