/* Exercise the same listener, QR renderer, and controller path as the Mac game.
   No game data, physical controller or external network required. */
#include "../games/totk/runtime/gamepad.m"
static double lastAcc[3], lastGyro[3];
static int count;
void runtime_motion_feed(const double a[3], const double g[3], uint64_t t) {
    (void)t; memcpy(lastAcc, a, sizeof lastAcc); memcpy(lastGyro, g, sizeof lastGyro); ++count;
}
void runtime_motion_live(int on) { (void)on; }
void runtime_motion_deadzone_default(double deg) { (void)deg; }
int runtime_motion_axes(const char *axes) { (void)axes; return 0; }
#include "../games/mj2013/runtime/phone_panel.h"   // a game without the shared settings panel: the window
#include "phone_probe.h"
#include <objc/runtime.h>
#include <assert.h>

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "%s\n", message); exit(1); }
static uint64_t clockNow = 1000000000;
uint64_t runtime_now_ns(void) { return clockNow; }
int runtime_rumble_enabled(void) { return 1; }
void runtime_input_mouse(int button, int down) { (void)button; (void)down; }
int runtime_gyro_enabled(void) { return 1; }
void runtime_motion_mouse(int on) { (void)on; }
void runtime_motion_feed_mouse(const double a[3], const double g[3], uint64_t n) { (void)a; (void)g; (void)n; }
uint64_t runtime_keyboard_buttons(void) { return 0; }
static NSArray *no_pads(id obj, SEL sel) { (void)obj; (void)sel; return @[]; }
/* The server goes by the same clock. It moves only by the commands below, so a Mac that stalls ends no seat, and what
   ends one is what the test did. */
static double uptime(id obj, SEL sel) { (void)obj; (void)sel; return clockNow / 1e9; }

static void check_input(void) {
    controller_map_default(controllerMap, controllerModes);
    method_setImplementation(class_getClassMethod(GCController.class, @selector(controllers)), (IMP)no_pads);
    uint8_t press[6] = {2, 0, 127, 0, 0, 0};
    RuntimeGamepadState state;
    hidPad = (HIDPadState){.present=1, .buttons=1, .lx=500, .ry=1234};
    runtime_phone_pad_set(0, press);
    runtime_gamepad_read(&state);
    assert(state.connected && state.buttons == 3 && state.lx == 32767 && state.ry == 1234);
    runtime_gamepad_focus(0);
    runtime_gamepad_read(&state);
    assert(!state.buttons && !state.lx);
    runtime_phone_pad_set(0, NULL);
    runtime_gamepad_focus(1);
    runtime_gamepad_read(&state);
    assert(state.buttons == 2 && state.lx == 500 && state.ry == 1234);
    hidPad = (HIDPadState){0};
    controllerMap[1] = 1 << 6;
    runtime_phone_pad_set(0, press);
    runtime_phone_pad_set(0, NULL);
    runtime_gamepad_read(&state);
    assert(state.buttons == (1 << 6));  // a tap shorter than a frame
    controller_map_default(controllerMap, controllerModes);
}

static void window_says(NSString *status, NSColor *color) {
    phone_wait(^{ return [phoneWindow.status.stringValue isEqualToString:status]; });
    assert([phoneWindow.status.textColor isEqual:color]);
}

static void window_code_is(NSString *link) {
    assert(link && [phone_read(phone_picture(phoneWindow.qr)) isEqualToString:link]);
}

/* The window of a game without the shared settings panel, from its menu item to turning it off. Real, never seen. */
static void check_window(void) {
    [NSApplication sharedApplication];
    setenv("TOTK_UI_LANG", "en", 1);
    ProbePhone *phone = [ProbePhone new];
    g_phone = phone;
    phone_install_menu();
    phoneWindow = [MNGPhoneWindow new];
    phoneWindow.panel.alphaValue = 0;
    phoneWindow.panel.ignoresMouseEvents = YES;
    assert(!phone.server.listener && phone.stopItem.hidden && !phoneWindow.panel.visible);
    phone_changed();   // nothing opens it by itself
    assert(!phoneWindow.panel.visible);

    [phone open:nil];
    phone_wait(^{ return (BOOL)(phone.url != nil); });
    assert(phoneWindow.panel.visible && !phone.stopItem.hidden && phoneWindow.linkButton.enabled && !phoneWindow.certificate.enabled);
    assert([phoneWindow.network.titleOfSelectedItem isEqualToString:@"127.0.0.1"]);
    window_says(@"Waiting for phone", NSColor.labelColor);
    NSString *link = phone.url;
    window_code_is(link);
    [phoneWindow.linkButton performClick:nil];
    assert([[phone.board stringForType:NSPasteboardTypeString] isEqualToString:link]);
    [phone connect:1]; window_says(@"Connected · Ready to play", NSColor.systemGreenColor);
    [phoneWindow.panel orderOut:nil];   // closed: the phone stays on, and opening it again shows the same code
    [phone connect:0]; assert(phone.server.listener && !phoneWindow.panel.visible);
    [phone open:nil]; assert(phoneWindow.panel.visible); window_code_is(link);

    [phoneWindow.secure performClick:nil];
    phone_wait(^{ return [phone.url hasPrefix:@"https://"]; });
    window_code_is(phone.url); assert(phoneWindow.certificate.enabled);
    [phoneWindow.secure performClick:nil];
    phone_wait(^{ return [phone.url hasPrefix:@"http://"]; });

    phone.found = @[@"127.0.0.1", @"127.0.0.2"]; [phoneWindow refresh];
    [phoneWindow.network selectItemWithTitle:@"127.0.0.2"]; [phoneWindow restart:phoneWindow.network];
    window_says(@"Could not start. Check your network.", NSColor.systemRedColor);
    assert(phoneWindow.panel.visible && !phoneWindow.qr.image && !phoneWindow.linkButton.enabled);
    [phoneWindow.network selectItemWithTitle:@"127.0.0.1"]; [phoneWindow restart:phoneWindow.network];
    phone_wait(^{ return (BOOL)(phone.url != nil); });
    window_code_is(phone.url);
    [phone.stopItem.target stop:phone.stopItem];
    assert(!phoneWindow.panel.visible && phone.stopItem.hidden && !phone.server.listener);
    puts("pass: the phone controller's window");
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc == 2 && !strcmp(argv[1], "window")) { check_window(); return 0; }
    check_input();
    class_replaceMethod(object_getClass(NSProcessInfo.processInfo), @selector(systemUptime), (IMP)uptime, "d@:");
    MNGPhoneServer *server = [MNGPhoneServer new];
    assert(!server.listener && ![server start:@"0.0.0.0" identity:nil]);
    __weak MNGPhoneServer *weakServer = server;
    server.ready = ^(BOOL ok) {
        assert(ok);
        puts([weakServer url:0].UTF8String); fflush(stdout);
    };
    NSURL *folder = argc == 2 ? [NSURL fileURLWithPath:@(argv[1]) isDirectory:YES] : nil;
    assert([server start:@"127.0.0.1" identity:nil]);
    dispatch_source_t commands = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, STDIN_FILENO, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(commands, ^{
        char c;
        if (read(STDIN_FILENO, &c, 1) != 1 || c == 'q') { [server stop]; exit(0); }
        if (c == 'r' || c == 't') {
            sec_identity_t identity = c == 't' ? phone_identity(folder, @"127.0.0.1") : nil;
            assert(c != 't' || identity);
            assert([server start:@"127.0.0.1" identity:identity]);
        } else if (c == 'v' || c == 'w' || c == 'z' || c == 'e') {
            if (c == 'v' || c == 'w') clockNow += 65000000;   // the next burst follows the last by 64 ms
            if (c == 'v') runtime_rumble_set(0, .5f, 160, 0, 320);
            if (c == 'w') runtime_rumble_set(1, 0, 160, 1, 320);
            if (c == 'z') runtime_feedback_quiet();
            if (c == 'e') clockNow += 251000000;
            printf("%u\n", runtime_phone_rumble());
        } else if (c == 'm') {
            printf("%d %d %g %g %g %g %g %g\n", runtime_dsu_motion_active(), count, lastAcc[0], lastAcc[1], lastAcc[2],
                   lastGyro[0], lastGyro[1], lastGyro[2]);
        } else if (c == 'i') {
            NSImage *qr = phone_qr([server url:0], 240);
            assert(qr);
            NSData *tiff = qr.TIFFRepresentation;
            assert(tiff.length);
            puts(phone_read([NSClassFromString(@"CIImage") imageWithData:tiff]).UTF8String ?: "unreadable");
        } else {
            if (c == 'x') [server stop];
            RuntimeGamepadState s;
            runtime_gamepad_read(&s);
            printf("%d %llu %d %d %d %d\n", s.connected, (unsigned long long)s.buttons, s.lx, s.ly, s.rx, s.ry);
        }
        fflush(stdout);
    });
    dispatch_resume(commands);
    dispatch_main();
} }
