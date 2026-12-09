/* shared/runtime/window_diag.h on a real window server (run by hand on a Mac with a screen; it shows a small window and
   its pop-up menu for about a second): the menu of an NSPopUpButton posts NSMenuDidBeginTrackingNotification (so the
   check runs), the check finds the menu's windows at the menu layer and on screen (so a shown menu writes nothing), and
   window_diag_note writes its line. Prints "pass: ..." or exits non-zero. */
#import <Cocoa/Cocoa.h>
#include "window_diag.h"

static int began, menus_seen, menus_on_seen, failed;

int main(void) {
    @autoreleasepool {
        setenv("TOTK_WINDOW_DIAG", "1", 1);   /* as a debug session sets it */
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        NSRect screen = NSScreen.mainScreen.visibleFrame;
        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(NSMaxX(screen) - 260, NSMinY(screen) + 40, 220, 60)
                                                    styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        NSPopUpButton *pop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(10, 15, 200, 26) pullsDown:NO];
        [pop addItemsWithTitles:@[ @"one", @"two", @"three" ]];
        [win.contentView addSubview:pop];
        [win makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        window_diag_start(win);
        [NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidBeginTrackingNotification object:nil queue:nil
                                                    usingBlock:^(NSNotification *n) { (void)n; began++; }];
        NSTimer *look = [NSTimer timerWithTimeInterval:0.6 repeats:NO block:^(NSTimer *t) {
            (void)t;
            int menus = 0, on = 0, main_on = -1;
            (void)window_diag_windows(win.windowNumber, &menus, &on, &main_on);
            menus_seen = menus; menus_on_seen = on;
            if (main_on != 1) { fprintf(stderr, "the probe's own window is not on screen (%d)\n", main_on); failed = 1; }
            [pop.menu cancelTracking];
        }];
        [NSRunLoop.mainRunLoop addTimer:look forMode:NSRunLoopCommonModes];
        dispatch_async(dispatch_get_main_queue(), ^{
            [pop performClick:nil];   /* returns when the menu closes */
            window_diag_note(win, "probe");
            [win close];
            if (!began) { fprintf(stderr, "no NSMenuDidBeginTrackingNotification for the pop-up button's menu\n"); failed = 1; }
            if (menus_seen < 1 || menus_on_seen < 1) { fprintf(stderr, "menu windows at layer %d: %d, on screen %d\n", WINDOW_DIAG_MENU_LAYER, menus_seen, menus_on_seen); failed = 1; }
            if (!failed) printf("pass: the menu posted its notification %d time(s); %d window(s) at the menu layer, %d on screen\n", began, menus_seen, menus_on_seen);
            exit(failed);
        });
        [NSApp run];
    }
    return 1;
}
