/* What the window server shows of this game's windows, written to the log when it is not what AppKit asked for (user
   2026-12-08, Ocarina of Time: "我的设置 里 的 下拉框 都无法选择了 … 这个bug很少见 这次要搞清楚 什么原因"). That session: a
   pop-up button's menu was made and tracked (NSPopUpButtonCell trackMouse, NSMenuTrackingSession), its two windows at
   layer 101 inside the screen with alpha 1, but the window server had them off screen (CGWindowList kCGWindowIsOnscreen
   0) until another event came (a click on the title bar showed it and closed it); the first full screen after it stayed
   black ("window covered (or on another Space)" from its first frame, the display link stopped), the window at x=247 on
   the 3440-wide screen; leaving full screen put both right and the next full screen was fine. Nothing of that is left once
   the state is reset, so in a debug session (user 2026-12-08: "加上下拉问题的日志 以后遇到 可以看看 默认加入 debug模式里":
   TOTK_WINDOW_DIAG=1, which the diagnostics of a quick App or of 诊断模式 set, games/oot/app/launcher.m start_diagnostics)
   each time a menu opens its windows are checked 0.3 s later, and each full screen's entry and exit is noted with the window's and the screen's frames and what the window server shows: a session with the fault then
   says when it began and what the windows were, without anyone reproducing it. Read-only (CGWindowListCopyWindowInfo,
   AppKit's own state); main thread. A shown menu is two windows at layer 101 of which the window server lists one, its
   shadow, on screen (games/oot/tests/window_diag_probe.m on macOS 27.2: "menus 1 of 2 on screen", the same in the game
   once it was right again); the faulty session had none of them on screen, so only "none" is written. */
#pragma once
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* TOTK_WINDOW_DIAG=1: on (a debug session sets it); anything else, or unset: off */
static int window_diag_on(void) {
    const char *e = getenv("TOTK_WINDOW_DIAG");
    return e && !strcmp(e, "1");
}

enum { WINDOW_DIAG_MENU_LAYER = 101 };   /* kCGPopUpMenuWindowLevel: a menu and its shadow */
static const double WINDOW_DIAG_MENU_CHECK_S = 0.3;       /* a menu's fade-in is done well before this */
static const double WINDOW_DIAG_FULLSCREEN_CHECK_S = 1.0;

/* This process's windows as the window server has them: " [number layer on|off x,y wxh]"; menus: how many at the menu
   layer, how many of those on screen; main: whether window number main is on screen (-1 not listed) */
static NSString *window_diag_windows(NSInteger main, int *menus, int *menus_on, int *main_on) {
    NSMutableString *out = [NSMutableString string];
    if (menus) *menus = 0;
    if (menus_on) *menus_on = 0;
    if (main_on) *main_on = -1;
    CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
    if (!list) return @" (the window server gave no list)";
    const pid_t me = getpid();
    for (NSDictionary *w in (__bridge NSArray *)list) {
        if ([w[(__bridge id)kCGWindowOwnerPID] intValue] != me) continue;
        const NSInteger number = [w[(__bridge id)kCGWindowNumber] integerValue];
        const int layer = [w[(__bridge id)kCGWindowLayer] intValue], on = [w[(__bridge id)kCGWindowIsOnscreen] boolValue];
        CGRect r = CGRectZero;
        CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(__bridge id)kCGWindowBounds], &r);
        if (r.size.width <= 0 || r.size.height <= 0) continue;   /* not placed yet */
        if (layer == WINDOW_DIAG_MENU_LAYER) { if (menus) ++*menus; if (on && menus_on) ++*menus_on; }
        if (number == main && main_on) *main_on = on;
        [out appendFormat:@" [%ld layer %d %@ %.0f,%.0f %.0fx%.0f]", (long)number, layer, on ? @"on" : @"off",
                          r.origin.x, r.origin.y, r.size.width, r.size.height];
    }
    CFRelease(list);
    return out;
}

/* One line: what AppKit thinks of the window and its screen, and what the window server shows */
static void window_diag_note(NSWindow *win, const char *what) {
    if (!win) return;
    NSRect f = win.frame, s = win.screen ? win.screen.frame : NSZeroRect;
    int menus = 0, menus_on = 0, main_on = -1;
    NSString *windows = window_diag_windows(win.windowNumber, &menus, &menus_on, &main_on);
    fprintf(stderr, "[window] %s: frame %.0f,%.0f %.0fx%.0f on a screen %.0f,%.0f %.0fx%.0f, full screen %d, AppKit: %s, "
                    "on the active Space %d, key %d, app active %d; the window server: window %s, menus %d of %d on screen;"
                    " this game's windows:%s\n",
            what, f.origin.x, f.origin.y, f.size.width, f.size.height, s.origin.x, s.origin.y, s.size.width, s.size.height,
            (win.styleMask & NSWindowStyleMaskFullScreen) != 0,
            (win.occlusionState & NSWindowOcclusionStateVisible) ? "visible" : "covered", win.isOnActiveSpace,
            win.isKeyWindow, NSApp.isActive, main_on < 0 ? "not listed" : main_on ? "on screen" : "off screen",
            menus_on, menus, windows.UTF8String);
}

/* A menu that opened: is it on screen a moment later? Written only when it is not (a menu shown is the normal case) */
static void window_diag_menu_opened(NSWindow *win) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(WINDOW_DIAG_MENU_CHECK_S * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        int menus = 0, menus_on = 0;
        (void)window_diag_windows(0, &menus, &menus_on, NULL);
        if (menus > 0 && menus_on == 0) window_diag_note(win, "a menu opened but the window server does not show it");
    });
}

/* Full screen: noted at entry and exit, and checked a second after entry */
static void window_diag_fullscreen(NSWindow *win, BOOL entered) {
    if (!window_diag_on()) return;
    window_diag_note(win, entered ? "full screen entered" : "full screen left");
    if (!entered) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(WINDOW_DIAG_FULLSCREEN_CHECK_S * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        int main_on = -1;
        (void)window_diag_windows(win.windowNumber, NULL, NULL, &main_on);
        if (main_on != 1) window_diag_note(win, "full screen a second later, and the window server does not show the window");
    });
}

/* Once, after the window is made: every menu of the process (the settings panel's pop-up buttons, the menu bar's) */
static void window_diag_start(NSWindow *win) {
    if (!window_diag_on()) return;
    fprintf(stderr, "[window] the window server's view of this game's menus and full screens is checked (TOTK_WINDOW_DIAG=1)\n");
    __weak NSWindow *weak = win;
    [NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidBeginTrackingNotification object:nil
                                                     queue:nil usingBlock:^(NSNotification *n) {   /* posted on the main thread */
        (void)n;
        window_diag_menu_opened(weak);
    }];
}
