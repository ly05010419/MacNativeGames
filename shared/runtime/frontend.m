/* Native macOS window and VI service adapter. No guest frame is synthesized. */
#import <Cocoa/Cocoa.h>
#include "exit_reason.h"   /* every way out says why: the window's close names who closed it */
#if defined(GAME_TOMODACHI)
#import <CoreGraphics/CoreGraphics.h>
#endif
#import <QuartzCore/CAMetalLayer.h>
#if defined(GAME_LM3) || defined(GAME_ORI)
#import <QuartzCore/CATransaction.h>
#endif
#import <Metal/Metal.h>
#import <CoreVideo/CoreVideo.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include <mach/mach_time.h>
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#import <IOKit/pwr_mgt/IOPMLib.h>
#endif
#endif
#endif
#include <stdatomic.h>
#include <math.h>
#include "runtime.h"
#include "game_version.h"
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
#else
#import "mng_active.h"   /* the day's report of active players (on unless turned off in the Launcher's settings) */
#endif
#if defined(GAME_MVDK)
#include "totk_ui_lang.h"
#include "gamepad_layout.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
int mfxup_output_enabled(void);
#elif defined(GAME_LM3)
#include "totk_ui_lang.h"
#include "gamepad_layout.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#import "playtime.h"
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
#include "totk_ui_lang.h"
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
#import "mng_active.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#endif
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
int mfxup_output_enabled(void);
#elif defined(GAME_TOMODACHI)
#ifndef NATIVE_GAME_TITLE
#define NATIVE_GAME_TITLE "Tears of the Kingdom"
#endif
#elif defined(GAME_WONDER)
#include "totk_ui_lang.h"
#include "gamepad_layout.h"
#import "playtime.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
#include "totk_ui_lang.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
int mfxup_output_enabled(void);
#elif defined(GAME_XC3)
#include "totk_ui_lang.h"
#include "gamepad_layout.h"
#import "playtime.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#elif defined(GAME_PSV)
#include "psv_ui_lang.h"
#include "../third_party/d2r_gfx/gfx/nvn/psv_mfx_mode.h"
int mfxup_output_enabled(void);
#elif defined(GAME_SSBU)
#include "totk_ui_lang.h"
#include "gamepad_layout.h"

/* Q90 (2026-10-25): the Mac's thermal state for the present line of hle_nvn.c (「温控」, every 300 frames; its weak default
   says -1 on the Mac): 0 nominal, 1 fair, 2 serious, 3 critical (NSProcessInfoThermalState). A change also gets a line of
   its own, so a long session shows when the Mac got hot (25.10.: a GPU slowdown after hours could not be told from heat). */
int dm_thermal_now(void){static int last=-1;int t=(int)NSProcessInfo.processInfo.thermalState;if(t!=last){fprintf(stderr,"[thermal] macOS thermal state %d -> %d (0 nominal, 1 fair, 2 serious, 3 critical)\n",last,t);last=t;}return t;}
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
int mfxup_output_enabled(void);
#elif defined(GAME_TMNT)
#include "../third_party/d2r_gfx/gfx/nvn/totk_contrib_upload.h"
#include "totk_ui_lang.h"
#include "gamepad_layout.h"

/* Q90 (2026-10-25): the Mac's thermal state for the present line of hle_nvn.c (「温控」, every 300 frames; its weak default
   says -1 on the Mac): 0 nominal, 1 fair, 2 serious, 3 critical (NSProcessInfoThermalState). A change also gets a line of
   its own, so a long session shows when the Mac got hot (25.10.: a GPU slowdown after hours could not be told from heat). */
int dm_thermal_now(void){static int last=-1;int t=(int)NSProcessInfo.processInfo.thermalState;if(t!=last){fprintf(stderr,"[thermal] macOS thermal state %d -> %d (0 nominal, 1 fair, 2 serious, 3 critical)\n",last,t);last=t;}return t;}
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
int mfxup_output_enabled(void);
#else
#include "totk_ui_lang.h"
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
int mfxup_output_enabled(void);
#elif defined(GAME_ALC)
#include "gamepad_layout.h"
#import "playtime.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#elif defined(GAME_EOW)
#include "gamepad_layout.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#import "playtime.h"
#else
#if defined(GAME_ACNH)
#include "gamepad_layout.h"
#elif defined(GAME_KIRBY)
#include "kirby_preferences.h"
#else
#include "gamepad_layout.h"
#import "playtime.h"
#endif
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
#if defined(GAME_ACNH)
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#import "playtime.h"
#elif defined(GAME_KIRBY)
int mfxup_output_enabled(void);
#else
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
int mfxup_output_enabled(void);
#endif
#endif
#endif
#endif
static NSWindow *window;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#elif defined(GAME_TOMODACHI)
extern int runtime_title_settings_key(unsigned) __attribute__((weak_import));
extern int runtime_title_input_blocked(void) __attribute__((weak_import));
extern double runtime_title_drawable_scale(void) __attribute__((weak_import));
#else
#if defined(GAME_TMNT)
static id gameActivity;
#endif
#endif
uint64_t dm_nvn_frame_count(void);   /* gfx/nvn/hle_nvn.c: game frames presented so far */
static CAMetalLayer *metalLayer;
static NSView *bootOverlay;
static NSTextField *bootStage,*bootDetail;
static NSProgressIndicator *bootProgress;
#if defined(GAME_MVDK)
static NSView *shortcutHelp;
/* Mouse mode (key 7, runtime/gamepad.m): while it is on and the window has the keyboard, the window holds the pointer --
   moved to the window's centre, detached from the mouse and hidden -- and sends the mouse's buttons and movement to
   gamepad.m. It lets go when the window loses the keyboard (Command-Tab, a click elsewhere), during text entry and when
   mouse mode goes off (front_mouse_update). */
static BOOL mouseHeld;
static int textEntryOpen;
static void front_mouse_update(void);
int taa_enabled(void);   /* third_party/d2r_gfx/gfx/nvn/totk_taa.m: key 5 */
int taa_effective(void);   /* a frame has been anti-aliased */
#elif defined(GAME_LM3)
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox, shared/runtime/hud_box.h), hidden with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h) and the text entry bar: while one is open the game gets no keyboard or
   mouse input. */
static int settingsOpen,textEntryOpen;
static void settings_show(int open);
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
static NSView *shortcutHelp;
#elif defined(GAME_TOMODACHI)
#elif defined(GAME_WONDER)
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox), nil with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h): while it is open the game gets no keyboard or mouse input. */
static int settingsOpen;
static void settings_show(int open);
/* Mouse mode (the settings panel, runtime/gamepad.m): while it is on and the window has the keyboard, the window holds the
   pointer -- moved to the window's centre, detached from the mouse and hidden -- and sends the mouse's buttons and
   movement to gamepad.m. It lets go when the window loses the keyboard (Command-Tab, a click elsewhere), during text
   entry, while the settings panel is open and when mouse mode goes off (front_mouse_update). */
static BOOL mouseHeld;
static int textEntryOpen;
static void front_mouse_update(void);
int taa_enabled(void);   /* third_party/d2r_gfx/gfx/nvn/totk_taa.m: edge smoothing in the settings panel */
void taa_set(int on);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
static NSView *shortcutHelp;
#elif defined(GAME_XC3)
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox), nil with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h): while it is open the game gets no keyboard or mouse input. */
static int settingsOpen;
static void settings_show(int open);
/* Mouse mode (the settings panel, runtime/gamepad.m): while it is on and the window has the keyboard, the window holds the
   pointer -- moved to the window's centre, detached from the mouse and hidden -- and sends the mouse's buttons and
   movement to gamepad.m. It lets go when the window loses the keyboard (Command-Tab, a click elsewhere), during text
   entry, while the settings panel is open and when mouse mode goes off (front_mouse_update). */
static BOOL mouseHeld;
static int textEntryOpen;
static void front_mouse_update(void);
int taa_enabled(void);   /* third_party/d2r_gfx/gfx/nvn/totk_taa.m: edge smoothing in the settings panel */
void taa_set(int on);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static NSView *shortcutHelp;
/* Mouse mode (key 7, runtime/gamepad.m): while it is on and the window has the keyboard, the window holds the pointer --
   moved to the window's centre, detached from the mouse and hidden -- and sends the mouse's buttons and movement to
   gamepad.m. It lets go when the window loses the keyboard (Command-Tab, a click elsewhere), during text entry and when
   mouse mode goes off (front_mouse_update). */
static BOOL mouseHeld;
static int textEntryOpen;
static void front_mouse_update(void);
int taa_enabled(void);   /* third_party/d2r_gfx/gfx/nvn/totk_taa.m: key 5 */
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
static NSView *shortcutHelp;
#elif defined(GAME_ALC)
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox), nil with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h): while it is open the game gets no keyboard or mouse input. */
static int settingsOpen;
static void settings_show(int open);
/* Mouse mode (the settings panel, runtime/gamepad.m): while it is on and the window has the keyboard, the window holds the
   pointer -- moved to the window's centre, detached from the mouse and hidden -- and sends the mouse's buttons and
   movement to gamepad.m. It lets go when the window loses the keyboard (Command-Tab, a click elsewhere), during text
   entry, while the settings panel is open and when mouse mode goes off (front_mouse_update). */
static BOOL mouseHeld;
static int textEntryOpen;
static void front_mouse_update(void);
int taa_enabled(void);   /* third_party/d2r_gfx/gfx/nvn/totk_taa.m: edge smoothing in the settings panel */
void taa_set(int on);
#elif defined(GAME_EOW)
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox, shared/runtime/hud_box.h), hidden with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h) and the text entry bar: while one is open the game gets no keyboard or
   mouse input. */
static int settingsOpen,textEntryOpen;
static void settings_show(int open);
#else
#if defined(GAME_ACNH)
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox), hidden with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h) and the text entry bar: while one is open the game gets no keyboard or
   mouse input. */
static int settingsOpen,textEntryOpen;
static void settings_show(int open);
#elif defined(GAME_KIRBY)
static NSView *shortcutHelp;
#else
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox), nil with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* The settings panel (key 1, settings_panel.h): while it is open the game gets no keyboard or mouse input. */
static int settingsOpen;
static void settings_show(int open);
/* Mouse mode (the settings panel, runtime/gamepad.m): while it is on and the window has the keyboard, the window holds the
   pointer -- moved to the window's centre, detached from the mouse and hidden -- and sends the mouse's buttons and
   movement to gamepad.m. It lets go when the window loses the keyboard (Command-Tab, a click elsewhere), during text
   entry, while the settings panel is open and when mouse mode goes off (front_mouse_update). */
static BOOL mouseHeld;
static int textEntryOpen;
static void front_mouse_update(void);
int taa_enabled(void);   /* third_party/d2r_gfx/gfx/nvn/totk_taa.m: edge smoothing in the settings panel */
void taa_set(int on);
#endif
#endif
#endif
#endif
static uint64_t bootStartNS;
static _Atomic uint64_t presentedFrames;
static _Atomic int warmPending;
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#elif defined(GAME_LM3)
/* Counts foreground time after warm-up, including menus, like Screen Time (as games/totk and games/acnh: the corner box's
   playtime line, the session and the total kept in <TOTK_PROFILE_DIR>/playtime.json, beside the save folder, never inside it). */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#elif defined(GAME_WONDER)
/* Counts foreground time after warm-up, including menus, like Screen Time.
   Diagnostic profiles have their own counter and never update the user's file. */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
/* Counts foreground time after warm-up, including menus, like Screen Time.
   Diagnostic profiles have their own counter and never update the user's file. */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC)
/* Counts foreground time after warm-up, including menus, like Screen Time.
   Diagnostic profiles have their own counter and never update the user's file. */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#elif defined(GAME_EOW)
/* Counts foreground time after warm-up, including menus, like Screen Time (as games/totk and games/acnh: the corner box's
   playtime line, the session and the total kept in <TOTK_PROFILE_DIR>/playtime.json, beside the save folder, never inside it). */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#else
#if defined(GAME_ACNH)
/* Counts foreground time after warm-up, including menus, like Screen Time (as games/totk: the corner box's playtime line,
   the session and the total kept in <TOTK_PROFILE_DIR>/playtime.json, beside the save folder, never inside it). */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#elif defined(GAME_KIRBY)
#else
/* Counts foreground time after warm-up, including menus, like Screen Time.
   Diagnostic profiles have their own counter and never update the user's file. */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending);
 [playtime tick:runtime_now_ns()/1e9 active:running];
 if(stopping)[playtime save];
}
static void front_playtime_start(void) {
 const char *profile=getenv("TOTK_PROFILE_DIR");
 NSString *dir=[NSString stringWithUTF8String:profile?profile:"user-data"];
 playtime=[[TOTKPlaytime alloc] initWithPath:[dir stringByAppendingPathComponent:@"playtime.json"]];
 /* Keep counting independent of HUD visibility, the legacy corner layout and its refresh timer. */
 playtimeTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;front_playtime_tick(NO);}];
 [NSRunLoop.mainRunLoop addTimer:playtimeTimer forMode:NSRunLoopCommonModes];
 NSNotificationCenter *nc=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceScreensDidSleepNotification,NSWorkspaceSessionDidResignActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;front_playtime_tick(YES);playtimeSleeping=YES;
  }];
 for(NSString *name in @[NSWorkspaceDidWakeNotification,NSWorkspaceScreensDidWakeNotification,NSWorkspaceSessionDidBecomeActiveNotification])
  [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
   (void)n;playtimeSleeping=NO;[playtime tick:runtime_now_ns()/1e9 active:NO];
  }];
}
#endif
#endif
#endif
#endif
static CVDisplayLinkRef displayLink;
static _Atomic int focused;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#elif defined(GAME_TOMODACHI)
static void text_focus_restore(void);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
/* Refresh rate of the window's screen, sampled on the main thread by front_sync_drawable. 0 until its first call, which
   runtime_front_run makes when the window opens, before the game can present; render threads read it (mtl_display_hz). */
static _Atomic int frontDisplayHz;
int runtime_front_display_hz(void){return atomic_load(&frontDisplayHz);}
#endif
#endif
#endif
#endif
static pthread_mutex_t vsyncLock=PTHREAD_MUTEX_INITIALIZER;
static void *vsyncEvents[16];
static unsigned vsyncCount;
void hle_bind_system_event(void *,int);
void hle_signal_system_event(void *);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#elif defined(GAME_WONDER)
/* TOTK_STATE_REPORTING (gfx/nvn/totk_state_report.m; absent in tests): the game's states for Apple's performance tools on
   macOS 27. Main-thread events only; each call stores a few values and returns. */
extern void totk_sr_start(const char *game,const char *version) __attribute__((weak_import));
extern void totk_sr_picture(int key,int visible) __attribute__((weak_import));
extern void totk_sr_window(int key,int visible) __attribute__((weak_import));
extern void totk_sr_view(int w,int h,int display_hz,int fullscreen) __attribute__((weak_import));
extern void totk_sr_closing(void) __attribute__((weak_import));
extern void totk_sr_settings(int open) __attribute__((weak_import));
int runtime_front_window_visible(void);   /* below: 1 seen, 0 covered, -1 not known yet */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
/* TOTK_STATE_REPORTING (gfx/nvn/totk_state_report.m; absent in tests): the game's states for Apple's performance tools on
   macOS 27. Main-thread events only; each call stores a few values and returns. */
extern void totk_sr_start(const char *game,const char *version) __attribute__((weak_import));
extern void totk_sr_picture(int key,int visible) __attribute__((weak_import));
extern void totk_sr_window(int key,int visible) __attribute__((weak_import));
extern void totk_sr_view(int w,int h,int display_hz,int fullscreen) __attribute__((weak_import));
extern void totk_sr_closing(void) __attribute__((weak_import));
extern void totk_sr_settings(int open) __attribute__((weak_import));
int runtime_front_window_visible(void);   /* below: 1 seen, 0 covered, -1 not known yet */
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_ALC)
/* TOTK_STATE_REPORTING (gfx/nvn/totk_state_report.m; absent in tests): the game's states for Apple's performance tools on
   macOS 27. Main-thread events only; each call stores a few values and returns. */
extern void totk_sr_start(const char *game,const char *version) __attribute__((weak_import));
extern void totk_sr_picture(int key,int visible) __attribute__((weak_import));
extern void totk_sr_window(int key,int visible) __attribute__((weak_import));
extern void totk_sr_view(int w,int h,int display_hz,int fullscreen) __attribute__((weak_import));
extern void totk_sr_closing(void) __attribute__((weak_import));
extern void totk_sr_settings(int open) __attribute__((weak_import));
int runtime_front_window_visible(void);   /* below: 1 seen, 0 covered, -1 not known yet */
#else
static void front_update_awake(void);
static int window_closing;
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
int runtime_front_window_visible(void);   /* below: 1 seen, 0 covered, -1 not known yet */
#endif
#endif
#endif
#endif
void *front_metal_layer(void){return (__bridge void *)metalLayer;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#elif defined(GAME_WONDER)
/* The start-up screen goes once a frame was presented and the warm-up is done: the player sees the game from here on. */
static void boot_overlay_hide(void){
 if(!bootOverlay||bootOverlay.hidden)return;
 bootOverlay.hidden=YES;
 if(totk_sr_picture)totk_sr_picture(window.isKeyWindow,runtime_front_window_visible()!=0);
}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
/* The start-up screen goes once a frame was presented and the warm-up is done: the player sees the game from here on. */
static void boot_overlay_hide(void){
 if(!bootOverlay||bootOverlay.hidden)return;
 bootOverlay.hidden=YES;
 if(totk_sr_picture)totk_sr_picture(window.isKeyWindow,runtime_front_window_visible()!=0);
}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_ALC)
/* The start-up screen goes once a frame was presented and the warm-up is done: the player sees the game from here on. */
static void boot_overlay_hide(void){
 if(!bootOverlay||bootOverlay.hidden)return;
 bootOverlay.hidden=YES;
 if(totk_sr_picture)totk_sr_picture(window.isKeyWindow,runtime_front_window_visible()!=0);
}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
/* The start-up screen goes once a frame was presented and the warm-up is done: the player sees the game from here on. */
static void boot_overlay_hide(void){
 if(!bootOverlay||bootOverlay.hidden)return;
 bootOverlay.hidden=YES;
}
#endif
#endif
#endif
#endif
void front_frame_presented(void){
 if(atomic_fetch_add_explicit(&presentedFrames,1,memory_order_relaxed)==0){
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
  fprintf(stderr,"[totk-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))bootOverlay.hidden=YES;});
#elif defined(GAME_WONDER)
  fprintf(stderr,"[totk-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))boot_overlay_hide();});
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
  fprintf(stderr,"[totk-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))bootOverlay.hidden=YES;});
#elif defined(GAME_XC3)
  fprintf(stderr,"[totk-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))boot_overlay_hide();});
#elif defined(GAME_PSV)
  fprintf(stderr,"[psv-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))bootOverlay.hidden=YES;});
#else
  fprintf(stderr,"[totk-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))bootOverlay.hidden=YES;});
#elif defined(GAME_ALC)
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))boot_overlay_hide();});
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))bootOverlay.hidden=YES;});
#else
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending))boot_overlay_hide();});
#endif
#endif
#endif
#endif
 }
}
void runtime_boot_progress(const char *stage,uint64_t done,uint64_t total){
 static const char *last;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
 if(stage!=last){fprintf(stderr,"[totk-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
#elif defined(GAME_TOMODACHI)
 if(stage!=last){fprintf(stderr,"[totk-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:"正在启动"];
#else
#if defined(GAME_PSV)
 if(stage!=last){fprintf(stderr,"[psv-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:PSV_UI("正在启动","Starting")];
#else
 if(stage!=last){fprintf(stderr,"[totk-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
#endif
#endif
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!bootOverlay||bootOverlay.hidden)return;
  bootStage.stringValue=s;
  if(total){bootDetail.stringValue=[NSString stringWithFormat:@"%.1f / %.1f GB",done/1e9,total/1e9];
   bootProgress.indeterminate=NO;bootProgress.doubleValue=(double)done/(double)total*100.0;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
  else {bootDetail.stringValue=@(TOTK_UI("正在处理，请稍候","Working, please wait"));bootProgress.indeterminate=YES;[bootProgress startAnimation:nil];}
 });
}
void runtime_boot_count(const char *stage,uint64_t done,uint64_t total){
 /* Steps counted in items, not bytes (the shader import: tens of thousands of files, minutes on a phone). */
 static const char *last;
 if(stage!=last){fprintf(stderr,"[totk-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!bootOverlay||bootOverlay.hidden)return;
  bootStage.stringValue=s;bootDetail.stringValue=[NSString stringWithFormat:@"%llu / %llu",(unsigned long long)done,(unsigned long long)total];
  if(total){bootProgress.indeterminate=NO;bootProgress.doubleValue=(double)done/(double)total*100.0;}
#elif defined(GAME_TOMODACHI)
  else {bootDetail.stringValue=@"正在处理，请稍候";bootProgress.indeterminate=YES;[bootProgress startAnimation:nil];}
#else
#if defined(GAME_PSV)
  else {bootDetail.stringValue=@(PSV_UI("正在处理，请稍候","Working, please wait"));bootProgress.indeterminate=YES;[bootProgress startAnimation:nil];}
#else
  else {bootDetail.stringValue=@(TOTK_UI("正在处理，请稍候","Working, please wait"));bootProgress.indeterminate=YES;[bootProgress startAnimation:nil];}
#endif
 });
}
void runtime_boot_count(const char *stage,uint64_t done,uint64_t total){
 /* Steps counted in items, not bytes (the shader import: tens of thousands of files, minutes on a phone). */
 static const char *last;
#if defined(GAME_PSV)
 if(stage!=last){fprintf(stderr,"[psv-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:PSV_UI("正在启动","Starting")];
#else
 if(stage!=last){fprintf(stderr,"[totk-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
#endif
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!bootOverlay||bootOverlay.hidden)return;
  bootStage.stringValue=s;bootDetail.stringValue=[NSString stringWithFormat:@"%llu / %llu",(unsigned long long)done,(unsigned long long)total];
  if(total){bootProgress.indeterminate=NO;bootProgress.doubleValue=(double)done/(double)total*100.0;}
#endif
 });
}
void runtime_boot_status(const char *stage,const char *detail){
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
 if(bootStartNS)fprintf(stderr,"[totk-boot] %.3f %s — %s\n",(runtime_now_ns()-bootStartNS)/1e9,stage?stage:"startup",detail?detail:"");
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
 NSString *d=[NSString stringWithUTF8String:detail?detail:TOTK_UI("正在处理，请稍候","Working, please wait")];
#elif defined(GAME_TOMODACHI)
 if(bootStartNS)fprintf(stderr,"[totk-boot] %.3f %s — %s\n",(runtime_now_ns()-bootStartNS)/1e9,stage?stage:"正在启动",detail?detail:"");
 NSString *s=[NSString stringWithUTF8String:stage?stage:"正在启动"];
 NSString *d=[NSString stringWithUTF8String:detail?detail:"正在处理，请稍候"];
#else
#if defined(GAME_PSV)
 if(bootStartNS)fprintf(stderr,"[psv-boot] %.3f %s — %s\n",(runtime_now_ns()-bootStartNS)/1e9,stage?stage:"startup",detail?detail:"");
 NSString *s=[NSString stringWithUTF8String:stage?stage:PSV_UI("正在启动","Starting")];
 NSString *d=[NSString stringWithUTF8String:detail?detail:PSV_UI("正在处理，请稍候","Working, please wait")];
#else
 if(bootStartNS)fprintf(stderr,"[totk-boot] %.3f %s — %s\n",(runtime_now_ns()-bootStartNS)/1e9,stage?stage:"startup",detail?detail:"");
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
 NSString *d=[NSString stringWithUTF8String:detail?detail:TOTK_UI("正在处理，请稍候","Working, please wait")];
#endif
#endif
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!bootOverlay||bootOverlay.hidden)return;
  bootStage.stringValue=s;bootDetail.stringValue=d;
  bootProgress.indeterminate=YES;[bootProgress startAnimation:nil];
 });
}
void runtime_warm_progress(uint64_t done,uint64_t total,uint64_t shaders,uint64_t shader_total,uint64_t pipelines,uint64_t pipeline_total){
 atomic_store(&warmPending,1);
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!bootOverlay||bootOverlay.hidden)return;
  double percent=total ? fmin(100.0,(double)done/(double)total*100.0) : 100.0;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
  bootStage.stringValue=[NSString stringWithFormat:@(TOTK_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("着色器 %llu/%llu · 管线 %llu/%llu","shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)shaders,(unsigned long long)shader_total,
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_UNICORN)
  bootStage.stringValue=[NSString stringWithFormat:@(TOTK_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("已处理 %llu/%llu 项 · 着色器 %llu/%llu · 管线 %llu/%llu","%llu/%llu items · shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)done,(unsigned long long)total,(unsigned long long)shaders,(unsigned long long)shader_total,
#elif defined(GAME_TOMODACHI)
  bootStage.stringValue=[NSString stringWithFormat:@"预热着色器与管线 %.0f%%",floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@"已处理 %llu/%llu 项 · 着色器 %llu/%llu · 管线 %llu/%llu",
      (unsigned long long)done,(unsigned long long)total,(unsigned long long)shaders,(unsigned long long)shader_total,
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
  bootStage.stringValue=[NSString stringWithFormat:@(TOTK_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("已处理 %llu/%llu 项 · 着色器 %llu/%llu · 管线 %llu/%llu","%llu/%llu items · shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)done,(unsigned long long)total,(unsigned long long)shaders,(unsigned long long)shader_total,
#elif defined(GAME_XC3)
  bootStage.stringValue=[NSString stringWithFormat:@(TOTK_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("着色器 %llu/%llu · 管线 %llu/%llu","shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)shaders,(unsigned long long)shader_total,
#elif defined(GAME_PSV)
  bootStage.stringValue=[NSString stringWithFormat:@(PSV_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@(PSV_UI("已处理 %llu/%llu 项 · 着色器 %llu/%llu · 管线 %llu/%llu","%llu/%llu items · shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)done,(unsigned long long)total,(unsigned long long)shaders,(unsigned long long)shader_total,
#else
  bootStage.stringValue=[NSString stringWithFormat:@(TOTK_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("已处理 %llu/%llu 项 · 着色器 %llu/%llu · 管线 %llu/%llu","%llu/%llu items · shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)done,(unsigned long long)total,(unsigned long long)shaders,(unsigned long long)shader_total,
#elif defined(GAME_ALC)
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("着色器 %llu/%llu · 管线 %llu/%llu","shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)shaders,(unsigned long long)shader_total,
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("已处理 %llu/%llu 项 · 着色器 %llu/%llu · 管线 %llu/%llu","%llu/%llu items · shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)done,(unsigned long long)total,(unsigned long long)shaders,(unsigned long long)shader_total,
#else
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("着色器 %llu/%llu · 管线 %llu/%llu","shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)shaders,(unsigned long long)shader_total,
#endif
#endif
#endif
#endif
      (unsigned long long)pipelines,(unsigned long long)pipeline_total];
  bootProgress.indeterminate=NO;
  bootProgress.doubleValue=percent;
 });
}
void runtime_warm_done(void){
 atomic_store(&warmPending,0);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))bootOverlay.hidden=YES;});
#elif defined(GAME_WONDER)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))boot_overlay_hide();});
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))bootOverlay.hidden=YES;});
#elif defined(GAME_XC3)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))boot_overlay_hide();});
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))bootOverlay.hidden=YES;});
#elif defined(GAME_ALC)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))boot_overlay_hide();});
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))bootOverlay.hidden=YES;});
#else
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))boot_overlay_hide();});
#endif
#endif
#endif
#endif
}
uint64_t front_game_res(int docked){(void)docked;return (720ULL<<32)|1280;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
/* TOTK_ASSUME_FOCUS=1: unattended test runs. macOS refuses to activate an app launched from the background while the user is working in
   another one; the window then never becomes key, GetCurrentFocusState stays 0 and the game waits before its first frame. In this mode the
   game is told it is focused, and the window is shown without taking the keyboard from the user (scripted input does not need it). */
static int assume_focus(void){static int v=-1;if(v<0){const char *e=getenv("TOTK_ASSUME_FOCUS");v=e&&atoi(e);}return v;}
#else
#if defined(GAME_PSV)
/* PSV_ASSUME_FOCUS=1: unattended test runs. macOS refuses to activate an app launched from the background while the user is working in
   another one; the window then never becomes key, GetCurrentFocusState stays 0 and the game waits before its first frame. In this mode the
   game is told it is focused, and the window is shown without taking the keyboard from the user (scripted input does not need it). */
static int assume_focus(void){static int v=-1;if(v<0){const char *e=getenv("PSV_ASSUME_FOCUS");v=e&&atoi(e);}return v;}
#else
/* TOTK_ASSUME_FOCUS=1: unattended test runs. macOS refuses to activate an app launched from the background while the user is working in
   another one; the window then never becomes key, GetCurrentFocusState stays 0 and the game waits before its first frame. In this mode the
   game is told it is focused, and the window is shown without taking the keyboard from the user (scripted input does not need it). */
static int assume_focus(void){static int v=-1;if(v<0){const char *e=getenv("TOTK_ASSUME_FOCUS");v=e&&atoi(e);}return v;}
#endif
#endif
/* Keep the guest active when the macOS window loses key status. Native input is still cleared
   in windowDidResignKey so a held key cannot remain stuck while another app has focus. */
int runtime_front_focus(void){return 1;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV)
static void vsync_tick(void){pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);}
#elif defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_SSBU)
/* The display link calls this on every refresh of the Mac's display, 120 times a second on a ProMotion screen; the Switch's
   display vsync is 60 Hz. Super Smash Bros. Ultimate advances its game by the vsync event (nn::vi::GetDisplayVsyncEvent):
   its speed follows the signal rate, not the presented frames. With every 120 Hz refresh passed
   on, the match timer ran 13.61 s in 7.26 s of real time (1.87x); at 60 Hz 7.33 s in 7.33 s and 7.34 s in 7.33 s (1.00x),
   60 presented frames a second in both (23.10., one match switched live, present times of background shots as the
   clock). The event is now signalled at TOTK_VSYNC_HZ (default 60) by the display link's own
   clock, a refresh that comes up to 2 ms early counting as on time; TOTK_VSYNC_HZ=0 passes every refresh on as before. The
   variable is read again every 120 refreshes, so "setenv TOTK_VSYNC_HZ <n>" switches it while the game runs. */
#elif defined(GAME_TMNT)
/* The display link calls this on every refresh of the Mac's display, 120 times a second on a ProMotion screen; the Switch's
   display vsync is 60 Hz. The guest advances by the vsync event (nn::vi::GetDisplayVsyncEvent):
   its speed follows the signal rate, not the presented frames. With every 120 Hz refresh passed
   on, the match timer ran 13.61 s in 7.26 s of real time (1.87x); at 60 Hz 7.33 s in 7.33 s and 7.34 s in 7.33 s (1.00x),
   60 presented frames a second in both (23.10., one match switched live, present times of background shots as the
   clock). The event is now signalled at TOTK_VSYNC_HZ (default 60) by the display link's own
   clock, a refresh that comes up to 2 ms early counting as on time; TOTK_VSYNC_HZ=0 passes every refresh on as before. The
   variable is read again every 120 refreshes, so "setenv TOTK_VSYNC_HZ <n>" switches it while the game runs. */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
/* ODYSSEY_VSYNC_DIVIDE=N (task B1, measurement only; unset = 1, as before): signal the game's vsync events on every Nth
   display-link callback, e.g. 2 gives 60/s on a 120 Hz panel, to test whether game time depends on the vsync rate. */
static unsigned vsync_divide(void){static unsigned v;if(!v){const char *e=getenv("ODYSSEY_VSYNC_DIVIDE");int n=e?atoi(e):1;v=n>1&&n<=8?(unsigned)n:1;}return v;}
#endif
#endif
#endif
static CVReturn vsync_callback(CVDisplayLinkRef link,const CVTimeStamp *now,const CVTimeStamp *output,CVOptionFlags flags,CVOptionFlags *out,void *ctx){
#if defined(GAME_MVDK)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
#ifdef GAME_WONDER
 /* The Switch display runs at 60 Hz, and Super Mario Bros. Wonder paces its frames by vsync counts: on a 120 Hz Mac
    display it ran at double speed. Its VI vsync therefore keeps a 60 Hz schedule whatever the Mac's refresh rate (TOTK
    paces itself). */
 {static uint64_t next;uint64_t t=runtime_now_ns();const uint64_t period=16666667;
  if(next&&t+2000000<next)return kCVReturnSuccess;
  next=next&&t<next+3*period?next+period:t+period;}
#endif
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
}
@interface TOTKInputView:NSView
@property(strong) NSTimer *cursorHideTimer;
@property BOOL cursorAutoHideActive;
@property BOOL cursorIsHidden;
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
@end
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
-(void)keyDown:(NSEvent *)e{runtime_input_key(e.keyCode,1);}
-(void)keyUp:(NSEvent *)e{runtime_input_key(e.keyCode,0);}
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
@end
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=((TOTKInputView *)window.contentView).cursorAutoHideActive;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (key 7, or Command-Tab, lets it go)":"let go");
}
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
/* Key 6 (runtime/gamepad.m): the controller type; auto says what it takes the connected controller for. */
static NSString *pad_type_text(void){
 static const char *const names[GAMEPAD_TYPE_COUNT]={NULL,"Xbox","PlayStation","Switch"};
 int detected=-1,type=runtime_gamepad_type(&detected);
 if(type>GAMEPAD_TYPE_AUTO&&type<GAMEPAD_TYPE_COUNT)return @(names[type]);
 if(detected>GAMEPAD_TYPE_AUTO&&detected<GAMEPAD_TYPE_COUNT)return [NSString stringWithFormat:@(TOTK_UI("自动（%s）","auto (%s)")),names[detected]];
 return @(TOTK_UI("自动（未接手柄）","auto (no controller)"));
}
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 /* key 4 (runtime/aspect_patch.h): 16:9 -> fit to the window -> 21:9 (or TOTK_ASPECT's ratio) */
 int step=runtime_aspect_step();float ar=runtime_aspect_now();
 NSString *ratio=!ar?@"16:9":fabsf(ar*9-21)<0.05f?@"21:9":[NSString stringWithFormat:@"%.2f:1",ar];
 NSString *shape=step==1?[NSString stringWithFormat:@(TOTK_UI("适配窗口 %@","fit to window %@")),ratio]:step==2?ratio:@"16:9";
 if(step<0)shape=@(TOTK_UI("本游戏暂不支持","not available in this game"));   /* runtime_aspect_step -1: this game version has no aspect sites */
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  提示：全部 → 只显示 FPS → 隐藏\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  画面比例：当前 %@（按键切换）\n5  边缘平滑（MetalFX 时间性）：%@\n6  手柄类型：当前 %@（按键切换）\n7  鼠标操作：当前 %@（按键切换）","Shortcuts\n1  Overlays: all → FPS only → off\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Aspect ratio: %@ (current; press to cycle)\n5  Edge smoothing (MetalFX Temporal): %@\n6  Controller type: %@ (current; press to cycle)\n7  Mouse: %@ (current; press to switch)")),[NSString stringWithUTF8String:interp],picture,shape,
  taa_enabled()?(taa_effective()?@(TOTK_UI("开","on")):@(TOTK_UI("开（未生效）","on (not in effect)"))):@(TOTK_UI("关","off")),pad_type_text(),
  runtime_mouse_enabled()?@(TOTK_UI("开（视角、按键，⌘Tab 释放指针）","on (camera, buttons; Command-Tab frees the pointer)")):@(TOTK_UI("关","off"))];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 int full=fps_overlay_full_hud();   // key 1 minimal: the FPS line (line 0) only; the others keep their last text, so skip them
 for(int i=0;i<4;i++){char t[128];int hl=0;if((!full&&i!=0)||!hud_snapshot(i,t,sizeof t,&hl))continue;   // FPS, shaders, render pipelines, load
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(!full){if(a.length)[a deleteCharactersInRange:NSMakeRange(a.length-1,1)];   // no empty line under the single FPS line
  else [a appendAttributedString:[[NSAttributedString alloc] initWithString:@"FPS --" attributes:hud_text_style(mono,green)]];}
 else if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=240;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
void runtime_shortcut_help_toggle(void){int mode=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{   // key 1: all -> minimal (FPS only) -> off
 shortcutHelp.hidden=mode==0||(mode==2&&!hud_compact());[(TOTKShortcutHelp *)shortcutHelp refresh];});}   // mode 0 off, 2 minimal (fps_overlay.h HUD_MODE_*)
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_LM3)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
}
@interface TOTKGameWindow:NSWindow
@end
@implementation TOTKGameWindow
-(BOOL)canBecomeKeyWindow{return YES;}
-(BOOL)canBecomeMainWindow{return YES;}
@end
static int cheat_panel_key(NSEvent *e);
static NSView *cheatPanel;
/* 1 / 0: the modifier key e (a flag change) is down / up; -1: not one the layout takes (Command, Caps Lock, fn). Each side
   has its own device bit; a flag change without them (a synthesized event) goes by the shared flag. */
static int front_modifier_down(NSEvent *e){
 NSEventModifierFlags f=e.modifierFlags,shared;unsigned long side,pair;
 switch(e.keyCode){
  case 56:shared=NSEventModifierFlagShift;side=0x2;pair=0x6;break;case 60:shared=NSEventModifierFlagShift;side=0x4;pair=0x6;break;
  case 59:shared=NSEventModifierFlagControl;side=0x1;pair=0x2001;break;case 62:shared=NSEventModifierFlagControl;side=0x2000;pair=0x2001;break;
  case 58:shared=NSEventModifierFlagOption;side=0x20;pair=0x60;break;case 61:shared=NSEventModifierFlagOption;side=0x40;pair=0x60;break;
  default:return -1;}
 if(!(f&shared))return 0;
 return f&pair?!!(f&side):1;
}
@interface TOTKInputView:NSView
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
@end
/* The shared settings panel (settings_panel.h) and the mouse: Echoes of Wisdom's pointer stays free (nothing to aim), so
   there is no mouse mode to hand over when the panel opens or closes; the panel only needs the pointer shown. */
static void front_mouse_update(void){}
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{if(!enabled)[NSCursor setHiddenUntilMouseMoves:NO];}
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the
   game's - button) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{if(cheat_panel_key(e))return;   /* #22: the open cheat panel takes the keys first */
 if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
-(void)keyUp:(NSEvent *)e{if(cheatPanel&&!cheatPanel.hidden)return;runtime_input_key(e.keyCode,0);}
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);}
/* The mouse's buttons over the game picture are inputs of the layout (keyboard_map.h; none drives anything by default). */
-(void)mouseDown:(NSEvent *)e{(void)e;if(!settingsOpen&&!textEntryOpen)runtime_input_mouse(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_input_mouse(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(!settingsOpen&&!textEntryOpen)runtime_input_mouse(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_input_mouse(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(!settingsOpen&&!textEntryOpen)runtime_input_mouse((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_input_mouse((int)e.buttonNumber,0);}
@end
/* The corner box and the FPS graph (shared/runtime/hud_box.h, as the Zelda games): FPS, shader, load and playtime lines
   (published by gfx/nvn/fps_overlay.c, refreshed twice a second), the controller's battery and how to open the settings
   panel; the panel's overlay row picks all, FPS full information, FPS + playtime or none. It replaces the shortcut box of
   keys 1-4 (the settings panel replaced those keys). TOTK_HUD=corners: the lines stay in the picture's corners. */
#include "hud_box.h"
/* The capture button (gamepad.m), the screenshot key (P) and a controller button held 3 s: a picture of the game's next
   frame, saved as a PNG (screenshot.h, shared with games/totk). Its folder is the 截图分享 page's row, so that header comes
   before settings_panel.h; a probe that links this file without the renderer offers its own picture and write. */
#if defined(__APPLE__) && TARGET_OS_OSX
#define TOTK_SCREENSHOT_WINDOW 1
#endif
#if defined(TOTK_SCREENSHOT_WINDOW) && !defined(TOTK_SCREENSHOT_PICTURE)
/* The renderer's next frame: mtl_grab_next_game_frame (third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) has the present thread copy
   the game's own frame -- the source texture before the output upscale, no letterbox bars -- and hands the picture over
   when the GPU is done, so neither the main thread nor the game waits. Weak, so a probe links this file without the
   renderer and answers with no picture. */
extern void mtl_grab_next_present(void (^cb)(CGImageRef img)) __attribute__((weak_import));
extern void mtl_grab_next_game_frame(void (^cb)(CGImageRef img)) __attribute__((weak_import));
static void screenshot_picture(void (^cb)(CGImageRef img)) {
    if (mtl_grab_next_game_frame) mtl_grab_next_game_frame(cb);
    else if (mtl_grab_next_present) mtl_grab_next_present(cb);
    else cb(NULL);
}
#define TOTK_SCREENSHOT_PICTURE screenshot_picture
#endif
static void front_sync_drawable(void);
#include "display_settings.h"   /* the picture settings the panel's rows edit (settings_game.h) */
#include "screenshot.h"
#include "settings_panel.h"
#if defined(TOTK_SCREENSHOT_WINDOW)
#include "shot_upload.h"   /* 截图分享: with its switch on, each saved screenshot is shared (screenshot.h totk_screenshot_shared) */
#else
static void screenshot_request(void) {}   /* gamepad.m calls the hook; there is nothing to take a picture with here */
#endif
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_ORI)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
}
@interface TOTKGameWindow:NSWindow
@end
@implementation TOTKGameWindow
-(BOOL)canBecomeKeyWindow{return YES;}
-(BOOL)canBecomeMainWindow{return YES;}
@end
static int cheat_panel_key(NSEvent *e);
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
static BOOL dave_settings_open(void);
#endif
static NSView *cheatPanel;
@interface TOTKInputView:NSView
@end
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
-(void)keyDown:(NSEvent *)e{
 if(cheat_panel_key(e))return;   /* #22: the open cheat panel takes the keys first */
 unsigned mods=((e.modifierFlags&NSEventModifierFlagCommand)?1:0)|((e.modifierFlags&NSEventModifierFlagOption)?2:0)|((e.modifierFlags&NSEventModifierFlagControl)?4:0)|((e.modifierFlags&NSEventModifierFlagShift)?8:0);
 if(!e.isARepeat)runtime_input_key_modifiers(e.keyCode,1,mods);
}
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
-(void)keyUp:(NSEvent *)e{if((cheatPanel&&!cheatPanel.hidden)||dave_settings_open())return;runtime_input_key_modifiers(e.keyCode,0,0);}
#else
-(void)keyUp:(NSEvent *)e{if(cheatPanel&&!cheatPanel.hidden)return;runtime_input_key_modifiers(e.keyCode,0,0);}
#endif
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
#else
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
#endif
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): live FPS, shader and load readings in the window's top-right corner,
   published by gfx/nvn/fps_overlay.c and refreshed twice a second. TOTK_HUD=corners
   keeps those readings in the game picture; shortcut discovery lives in Game Controls. */
@implementation TOTKShortcutHelp
/* Shortcut discovery lives in Game Controls; this panel keeps the upstream live readings. */
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:@""];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;[self refresh];
  __weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}}return self;}
-(void)refresh{
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 NSFont *mono=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium];
#else
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]);
#endif
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 for(int i=0;i<HUD_LINES;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:@{NSFontAttributeName:mono,NSForegroundColorAttributeName:hl?yellow:green}]];}
#else
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
#endif

 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=190;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* Fixed output pixels are independent of window size. The window-sized fallback
   and TOTK_DRAWABLE_SCALE remain available for probes. WindowServer scales the
   drawable; the layer frame preserves the normal or ultrawide camera aspect. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
static void front_sync_drawable(void);
#include "display_settings.h"
#elif defined(GAME_TOMODACHI)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
}
@interface TOTKGameWindow : NSWindow
@end
@implementation TOTKGameWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end
@interface TOTKInputView:NSView
@end
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
-(void)nativePointer:(NSEvent *)event phase:(int)phase{
 if(runtime_title_input_blocked&&runtime_title_input_blocked())return;
 extern void runtime_title_pointer(int,double,double) __attribute__((weak_import));
 if(!runtime_title_pointer)return;
 NSPoint p=[self convertPoint:event.locationInWindow fromView:nil];
 double w=self.bounds.size.width,h=self.bounds.size.height;
 double scale=fmin(w/1280.0,h/720.0),left=(w-1280*scale)/2,top=(h-720*scale)/2;
 if(scale<=0)return;
 double x=(p.x-left)/(1280*scale),y=(h-p.y-top)/(720*scale);
 if(phase==0&&(x<0||x>1||y<0||y>1))return;
 runtime_title_pointer(phase,x,y);
}
-(void)mouseDown:(NSEvent *)e{[self nativePointer:e phase:0];}
-(void)mouseDragged:(NSEvent *)e{[self nativePointer:e phase:1];}
-(void)mouseUp:(NSEvent *)e{[self nativePointer:e phase:2];}
-(void)keyDown:(NSEvent *)e{if(runtime_title_settings_key&&e.keyCode==18){if(!e.isARepeat)runtime_title_settings_key(e.keyCode);return;}if(runtime_title_input_blocked&&runtime_title_input_blocked())return;runtime_input_key(e.keyCode,1);}
-(void)keyUp:(NSEvent *)e{runtime_input_key(e.keyCode,0);}
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f>: the drawable is that many times the window's pixels and the window server scales it down
   for the screen. 1 = the window's native 2x Retina pixels (3690x2074 here, default); 0.5 = 1x (1845x1037), the
   performance mode measured at ~110 fps in the cave versus ~100 fps at 2x. It started as a test knob (exercise the
   2K output path on a screen smaller than that, 2026-10-17) and is now also the resolution/performance switch. */
static CGFloat drawable_scale(void){if(runtime_title_drawable_scale)return runtime_title_drawable_scale();static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_UNICORN)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
}
@interface TOTKInputView:NSView
@end
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
-(void)keyDown:(NSEvent *)e{runtime_input_key(e.keyCode,1);}
-(void)keyUp:(NSEvent *)e{runtime_input_key(e.keyCode,0);}
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  显示 / 隐藏所有提示\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  21:9 宽屏：开 / 关","Shortcuts\n1  Show / hide all overlays\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Ultrawide 21:9: on / off")),[NSString stringWithUTF8String:interp],picture];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_WONDER)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
#ifdef GAME_WONDER
 /* The Switch display runs at 60 Hz, and Super Mario Bros. Wonder paces its frames by vsync counts: on a 120 Hz Mac
    display it ran at double speed. Its VI vsync therefore keeps a 60 Hz schedule whatever the Mac's refresh rate (TOTK
    paces itself). */
 {static uint64_t next;uint64_t t=runtime_now_ns();const uint64_t period=16666667;
  if(next&&t+2000000<next)return kCVReturnSuccess;
  next=next&&t<next+3*period?next+period:t+period;}
#endif
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
}
@interface TOTKInputView:NSView
@property(strong) NSTimer *cursorHideTimer;
@property BOOL cursorAutoHideActive;
@property BOOL cursorIsHidden;
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
@end
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the game's
   menu) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
-(void)keyUp:(NSEvent *)e{runtime_input_key(e.keyCode,0);}
-(void)flagsChanged:(NSEvent *)e{int shift=!!(e.modifierFlags&NSEventModifierFlagShift),option=!!(e.modifierFlags&NSEventModifierFlagOption);
 if(e.keyCode==56&&(!(settingsOpen||textEntryOpen)||!shift))runtime_input_key(56,shift);if(e.keyCode==58&&(!(settingsOpen||textEntryOpen)||!option))runtime_input_key(58,option);}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
@end
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen&&!settingsOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=((TOTKInputView *)window.contentView).cursorAutoHideActive;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (the settings panel, key 1, or Command-Tab lets it go)":"let go");
}
enum { FPS_GRAPH_SAMPLES = 61, FPS_GRAPH_WIDTH = 220, FPS_GRAPH_HEIGHT = 90 };
/* Text attributes of the corner box and the FPS graph (main thread). monospacedSystemFontOfSize:weight: is declared
   nonnull but returns nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in
   an NSDictionary literal throws; a throw in drawRect: ends the app (AppKit's _crashOnException:). So the box and the
   graph make each font once and keep it (a nil one is made again the next time), and this leaves a nil value out: the
   text is then drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKHudBox:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second); the settings panel's overlay row picks all, FPS + playtime or none.
   TOTK_HUD=corners: the lines stay in the picture's corners and there is no box. */
@implementation TOTKHudBox
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:0.72].CGColor;self.layer.cornerRadius=7;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:0.14].CGColor;
 self.label=[NSTextField labelWithString:@""];self.label.alignment=NSTextAlignmentLeft;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByClipping;[self addSubview:self.label];
 [self refresh];if(hud_compact()){__weak TOTKHudBox *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}}return self;}
-(void)refresh{
 BOOL showText=hud_compact()&&fps_overlay_hud_mode()!=HUD_MODE_OFF;
 self.hidden=!showText&&!fpsGraphEnabled;self.label.hidden=!showText;
 if(showText){
  static NSFont *monoFont;   // made once (hud_text_style)
  NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]);
  NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
  NSMutableAttributedString *a=[NSMutableAttributedString new];
  int full=fps_overlay_full_hud();   // FPS only: the FPS line (line 0); the others keep their last text, so skip them
  for(int i=0;i<4;i++){char t[128];int hl=0;if((!full&&i!=0)||!hud_snapshot(i,t,sizeof t,&hl))continue;   // FPS, shaders, render pipelines, load
   [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
  if(!a.length)[a appendAttributedString:[[NSAttributedString alloc] initWithString:@"FPS --\n" attributes:hud_text_style(mono,green)]];
  if(playtime)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[playtime.text stringByAppendingString:@"\n"]
   attributes:hud_text_style(mono,green)]];
  /* The commit the app was built from (user 2026-10-25), last and grey: TOTK_SOURCE_COMMIT from the launcher. */
  const char *commit=getenv("TOTK_SOURCE_COMMIT");
  if(commit&&*commit)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@(TOTK_UI("版本 %s\n","build %s\n")),commit]
   attributes:hud_text_style(mono,[NSColor colorWithCalibratedWhite:0.6 alpha:1])]];
  [a deleteCharactersInRange:NSMakeRange(a.length-1,1)];   // no empty line under the last one
  BOOL changed=![a isEqualToAttributedString:self.label.attributedStringValue];
  if(changed)self.label.attributedStringValue=a;
  if(changed||self.textSize.height==0){
   NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];
   self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));
  }
 }else self.textSize=NSZeroSize;
 [self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;
 CGFloat graphH=fpsGraphEnabled?FPS_GRAPH_HEIGHT:0,graphW=fpsGraphEnabled?FPS_GRAPH_WIDTH:0;
 CGFloat contentW=fmax(self.textSize.width,graphW);
 CGFloat w=contentW+16,h=self.textSize.height+graphH+10,m=10;
 NSRect f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);
 if(!NSEqualRects(self.frame,f))self.frame=f;
 self.label.frame=NSMakeRect(8,graphH+5,self.textSize.width,self.textSize.height);
 if(fpsGraphEnabled)fpsGraphBox.frame=NSMakeRect(8,5,contentW,FPS_GRAPH_HEIGHT);}
@end
@interface TOTKFpsGraph:NSView {
 int _samples[FPS_GRAPH_SAMPLES];
 NSUInteger _sampleCount;
}
@property(strong) NSTimer *timer;
-(void)setEnabled:(BOOL)enabled;
-(void)sample;
@end
@implementation TOTKFpsGraph
-(instancetype)initWithFrame:(NSRect)frame {
 if((self=[super initWithFrame:frame]))self.hidden=YES;
 return self;
}
-(void)setEnabled:(BOOL)enabled {
 self.hidden=!enabled;
 [self.timer invalidate];
 self.timer=nil;
 _sampleCount=0;
 if(!enabled)return;

 [self sample];
 __weak TOTKFpsGraph *weak=self;
 self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak sample];}];
}
-(void)sample {
 int fps=fps_overlay_value();
 if(_sampleCount<FPS_GRAPH_SAMPLES)_samples[_sampleCount++]=fps;
 else {
  for(NSUInteger i=1;i<FPS_GRAPH_SAMPLES;i++)_samples[i-1]=_samples[i];
  _samples[FPS_GRAPH_SAMPLES-1]=fps;
 }
 [self setNeedsDisplay:YES];
}
-(void)drawRect:(NSRect)dirtyRect {
 (void)dirtyRect;
 int minFPS=-1,maxFPS=-1;
 for(NSUInteger i=0;i<_sampleCount;i++) {
  int fps=_samples[i];
  if(fps<0)continue;
  if(minFPS<0||fps<minFPS)minFPS=fps;
  if(fps>maxFPS)maxFPS=fps;
 }

 int currentFPS=_sampleCount?_samples[_sampleCount-1]:-1;
 NSString *currentText=currentFPS<0?@"--":[NSString stringWithFormat:@"%d",currentFPS];
 NSString *stats=maxFPS<0?@"min --   max --   cur --":
  [NSString stringWithFormat:@"min %d   max %d   cur %@",minFPS,maxFPS,currentText];
 static NSFont *statsFont,*axisFont;   // made once (hud_text_style)
 if(!statsFont)statsFont=[NSFont monospacedSystemFontOfSize:9 weight:NSFontWeightMedium];
 NSDictionary *statsStyle=hud_text_style(statsFont,[NSColor colorWithCalibratedWhite:0.88 alpha:1]);
 [stats drawAtPoint:NSMakePoint(8,58) withAttributes:statsStyle];
 if(maxFPS<0)return;

 NSRect plot=NSMakeRect(40,12,self.bounds.size.width-50,36);
 double axisLow=0,axisHigh=fmax(30,ceil(maxFPS*1.10/30)*30);
 double axisMid=(axisLow+axisHigh)/2;

 NSColor *axisColor=[NSColor colorWithCalibratedWhite:0.75 alpha:0.65];
 NSColor *gridColor=[NSColor colorWithCalibratedWhite:0.75 alpha:0.18];
 NSBezierPath *grid=[NSBezierPath bezierPath];
 CGFloat midY=NSMinY(plot)+(axisMid-axisLow)/(axisHigh-axisLow)*plot.size.height;
 [grid moveToPoint:NSMakePoint(NSMinX(plot),midY)];
 [grid lineToPoint:NSMakePoint(NSMaxX(plot),midY)];
 [gridColor setStroke];
 grid.lineWidth=0.5;
 [grid stroke];

 NSBezierPath *axis=[NSBezierPath bezierPath];
 [axis moveToPoint:NSMakePoint(35,NSMinY(plot))];
 [axis lineToPoint:NSMakePoint(35,NSMaxY(plot))];
 if(!axisFont)axisFont=[NSFont monospacedSystemFontOfSize:8 weight:NSFontWeightRegular];
 NSDictionary *axisStyle=hud_text_style(axisFont,axisColor);
 double axisLabels[]={axisLow,axisMid,axisHigh};
 for(int i=0;i<3;i++) {
  CGFloat y=NSMinY(plot)+(axisLabels[i]-axisLow)/(axisHigh-axisLow)*plot.size.height;
  [axis moveToPoint:NSMakePoint(35,y)];
  [axis lineToPoint:NSMakePoint(39,y)];
  [[NSString stringWithFormat:@"%.0f",axisLabels[i]] drawAtPoint:NSMakePoint(8,y-5) withAttributes:axisStyle];
 }
 [axisColor setStroke];
 axis.lineWidth=0.75;
 [axis stroke];

 NSBezierPath *line=[NSBezierPath bezierPath];
 NSPoint last=NSZeroPoint;
 NSUInteger points=0;
 for(NSUInteger i=0;i<_sampleCount;i++) {
  int fps=_samples[i];
  if(fps<0)continue;
  double xFraction=(double)i/(FPS_GRAPH_SAMPLES-1);
  double yFraction=fmax(0,fmin(1,(fps-axisLow)/(axisHigh-axisLow)));
  NSPoint point=NSMakePoint(NSMinX(plot)+xFraction*plot.size.width,
                            NSMinY(plot)+yFraction*plot.size.height);
  if(points)[line lineToPoint:point];else[line moveToPoint:point];
  last=point;
  points++;
 }

 NSColor *totk_colour=[NSColor colorWithCalibratedRed:0.541 green:0.969 blue:0.588 alpha:1];
 [totk_colour setStroke];
 [totk_colour setFill];
 line.lineWidth=1.5;
 [line stroke];
 if(points==1)[[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(last.x-1,last.y-1,2,2)] fill];
}
@end
#include "settings_panel.h"
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 const char *commit=getenv("TOTK_SOURCE_COMMIT");   /* the commit the app was built from (build_app.py, the launcher) */
 if(commit&&*commit){NSMenuItem *build=[[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@(TOTK_UI("版本 %s","Build %s")),commit] action:nil keyEquivalent:@""];build.enabled=NO;[fpsMenu addItem:build];}
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
/* TOTK_STATE_REPORTING: the drawable, the refresh rate of the screen the window is on, full screen. */
static void front_sr_view(void){
 if(!totk_sr_view||!window||!metalLayer)return;
 CGSize px=metalLayer.drawableSize;
 totk_sr_view((int)px.width,(int)px.height,window.screen?(int)window.screen.maximumFramesPerSecond:0,(window.styleMask&NSWindowStyleMaskFullScreen)!=0);
}
static void front_sr_window(void){if(totk_sr_window&&window)totk_sr_window(window.isKeyWindow,runtime_front_window_visible()!=0);}
#else
#if defined(GAME_OT0) || defined(GAME_PSV)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;vsync_tick();return kCVReturnSuccess;
#elif defined(GAME_PLA) || defined(GAME_XC3)
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
 (void)link;(void)output;(void)flags;(void)out;(void)ctx;
 static unsigned calls;static int hz=-1;static uint64_t next_due;static mach_timebase_info_data_t tb;
 if(!tb.denom)mach_timebase_info(&tb);
 if(hz<0||!(calls%120)){const char *e=getenv("TOTK_VSYNC_HZ");int v=e?atoi(e):60;if(v<0||v>1000)v=60;if(v!=hz)fprintf(stderr,"[totk] vsync to the game: %s\n",v?[NSString stringWithFormat:@"%d Hz",v].UTF8String:"every display refresh");hz=v;}
 calls++;
 if(hz>0&&now){
  uint64_t t=now->hostTime*tb.numer/tb.denom,period=1000000000ull/(uint64_t)hz;
  if(!next_due||t>next_due+period)next_due=t;   // start, or fell behind by more than a period: count from now
  if(t+2000000ull<next_due)return kCVReturnSuccess;   // early: this refresh is between two of the game's
  next_due+=period;
 }
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
#else
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
 static unsigned tick;if(vsync_divide()>1&&tick++%vsync_divide())return kCVReturnSuccess;
#if defined(GAME_ACNH)
 /* The Switch display runs at 60 Hz and Animal Crossing paces its frames by VI vsync counts. Signalled on every refresh of a
    120 Hz panel, its loop ran ahead of its 30 Hz logic and filled the gaps by re-presenting the last scene without the
    UI pass: the HUD blinked. Keep a 60 Hz schedule whatever the Mac's refresh rate (as games/wonder in Kolkka's fork). */
 {static uint64_t next;uint64_t t=runtime_now_ns();const uint64_t period=16666667;
  if(next&&t+2000000<next)return kCVReturnSuccess;
  next=next&&t<next+3*period?next+period:t+period;}
#elif defined(GAME_KIRBY)
 /* The Switch display runs at 60 Hz and Kirby paces its frames by VI vsync counts. Signalled on every refresh of a
    120 Hz panel, its loop ran ahead of its 30 Hz logic and filled the gaps by re-presenting the last scene without the
    UI pass: the HUD blinked. Keep a 60 Hz schedule whatever the Mac's refresh rate (as games/wonder in Kolkka's fork). */
 {static uint64_t next;uint64_t t=runtime_now_ns();const uint64_t period=16666667;
  if(next&&t+2000000<next)return kCVReturnSuccess;
  next=next&&t<next+3*period?next+period:t+period;}
#endif
#endif
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);return kCVReturnSuccess;
#endif
}
#if defined(GAME_OT0)
static dispatch_source_t vsyncTimer;
@interface TOTKInputView:NSView
@property(strong) NSTimer *cursorTimer;
-(void)restartCursorTimer;
-(void)stopCursorTimer;
#elif defined(GAME_XC3)
/* 1 / 0: the modifier key e (a flag change) is down / up; -1: not one the layout takes (Command, Caps Lock, fn). Each side
   has its own device bit; a flag change without them (a synthesized event) goes by the shared flag. */
static int front_modifier_down(NSEvent *e){
 NSEventModifierFlags f=e.modifierFlags,shared;unsigned long side,pair;
 switch(e.keyCode){
  case 56:shared=NSEventModifierFlagShift;side=0x2;pair=0x6;break;case 60:shared=NSEventModifierFlagShift;side=0x4;pair=0x6;break;
  case 59:shared=NSEventModifierFlagControl;side=0x1;pair=0x2001;break;case 62:shared=NSEventModifierFlagControl;side=0x2000;pair=0x2001;break;
  case 58:shared=NSEventModifierFlagOption;side=0x20;pair=0x60;break;case 61:shared=NSEventModifierFlagOption;side=0x40;pair=0x60;break;
  default:return -1;}
 if(!(f&shared))return 0;
 return f&pair?!!(f&side):1;
}
@interface TOTKInputView:NSView
@property(strong) NSTimer *cursorHideTimer;
@property BOOL cursorAutoHideActive;
@property BOOL cursorIsHidden;
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
#elif defined(GAME_PSV)
static dispatch_source_t vsyncTimer;
#include "settings_panel.h"
@interface PSVInputView:NSView
@property(strong) NSTimer *cursorTimer;
-(void)restartCursorTimer;
-(void)stopCursorTimer;
#elif defined(GAME_PLA)
@interface TOTKInputView:NSView
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
@interface TOTKInputView:NSView
@property(strong) NSTimer *cursorHideTimer;
@property BOOL cursorAutoHideActive;
@property BOOL cursorIsHidden;
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC) || defined(GAME_EOW)
/* 1 / 0: the modifier key e (a flag change) is down / up; -1: not one the layout takes (Command, Caps Lock, fn). Each side
   has its own device bit; a flag change without them (a synthesized event) goes by the shared flag. */
static int front_modifier_down(NSEvent *e){
 NSEventModifierFlags f=e.modifierFlags,shared;unsigned long side,pair;
 switch(e.keyCode){
  case 56:shared=NSEventModifierFlagShift;side=0x2;pair=0x6;break;case 60:shared=NSEventModifierFlagShift;side=0x4;pair=0x6;break;
  case 59:shared=NSEventModifierFlagControl;side=0x1;pair=0x2001;break;case 62:shared=NSEventModifierFlagControl;side=0x2000;pair=0x2001;break;
  case 58:shared=NSEventModifierFlagOption;side=0x20;pair=0x60;break;case 61:shared=NSEventModifierFlagOption;side=0x40;pair=0x60;break;
  default:return -1;}
 if(!(f&shared))return 0;
 return f&pair?!!(f&side):1;
}
#else
#if defined(GAME_KIRBY)
#else
/* 1 / 0: the modifier key e (a flag change) is down / up; -1: not one the layout takes (Command, Caps Lock, fn). Each side
   has its own device bit; a flag change without them (a synthesized event) goes by the shared flag. */
static int front_modifier_down(NSEvent *e){
 NSEventModifierFlags f=e.modifierFlags,shared;unsigned long side,pair;
 switch(e.keyCode){
  case 56:shared=NSEventModifierFlagShift;side=0x2;pair=0x6;break;case 60:shared=NSEventModifierFlagShift;side=0x4;pair=0x6;break;
  case 59:shared=NSEventModifierFlagControl;side=0x1;pair=0x2001;break;case 62:shared=NSEventModifierFlagControl;side=0x2000;pair=0x2001;break;
  case 58:shared=NSEventModifierFlagOption;side=0x20;pair=0x60;break;case 61:shared=NSEventModifierFlagOption;side=0x40;pair=0x60;break;
  default:return -1;}
 if(!(f&shared))return 0;
 return f&pair?!!(f&side):1;
}
#endif
#endif
@interface TOTKInputView:NSView
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC)
@property(strong) NSTimer *cursorHideTimer;
@property BOOL cursorAutoHideActive;
@property BOOL cursorIsHidden;
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
#elif defined(GAME_EOW)
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
#else
#if defined(GAME_ACNH)
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
#elif defined(GAME_KIRBY)
#else
@property(strong) NSTimer *cursorHideTimer;
@property BOOL cursorAutoHideActive;
@property BOOL cursorIsHidden;
-(void)setCursorAutoHideEnabled:(BOOL)enabled;
#endif
#endif
#endif
@end
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
@implementation TOTKInputView
#elif defined(GAME_PSV)
@implementation PSVInputView
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_EOW)
/* The shared settings panel (settings_panel.h) and the mouse: Echoes of Wisdom's pointer stays free (nothing to aim), so
   there is no mouse mode to hand over when the panel opens or closes; the panel only needs the pointer shown. */
static void front_mouse_update(void){}
#else
#if defined(GAME_ACNH)
/* The shared settings panel (settings_panel.h) and the mouse: Animal Crossing's pointer stays free (nothing to aim), so there
   is no mouse mode to hand over when the panel opens or closes; the panel only needs the pointer shown while it is open
   (front_start_cursor_hiding hides it after 3 s without moving). */
static void front_mouse_update(void){}
#endif
#endif
@implementation TOTKInputView
#endif
-(BOOL)acceptsFirstResponder{return YES;}
#if defined(GAME_OT0)
-(void)updateTrackingAreas{[super updateTrackingAreas];if(!self.trackingAreas.count)[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved|NSTrackingMouseEnteredAndExited|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect owner:self userInfo:nil]];}
-(void)mouseMoved:(NSEvent *)e{(void)e;[self restartCursorTimer];}
-(void)mouseEntered:(NSEvent *)e{(void)e;[self restartCursorTimer];}
-(void)mouseExited:(NSEvent *)e{(void)e;[self stopCursorTimer];}
-(void)restartCursorTimer{[self.cursorTimer invalidate];self.cursorTimer=[NSTimer scheduledTimerWithTimeInterval:5 target:self selector:@selector(hideIdleCursor:) userInfo:nil repeats:NO];}
-(void)stopCursorTimer{[self.cursorTimer invalidate];self.cursorTimer=nil;}
-(void)hideIdleCursor:(NSTimer *)t{(void)t;self.cursorTimer=nil;
 NSPoint p=[self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil];
 if(self.window.isKeyWindow&&NSPointInRect(p,self.bounds))[NSCursor setHiddenUntilMouseMoves:YES];}
-(void)keyDown:(NSEvent *)e{runtime_input_key(e.keyCode,1);}
#elif defined(GAME_XC3)
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the game's
   menu) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
#elif defined(GAME_PSV)
-(void)updateTrackingAreas{[super updateTrackingAreas];if(!self.trackingAreas.count)[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved|NSTrackingMouseEnteredAndExited|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect owner:self userInfo:nil]];}
-(void)mouseMoved:(NSEvent *)e{(void)e;[self restartCursorTimer];}
-(void)mouseEntered:(NSEvent *)e{(void)e;[self restartCursorTimer];}
-(void)mouseExited:(NSEvent *)e{(void)e;[self stopCursorTimer];}
-(void)restartCursorTimer{[self.cursorTimer invalidate];self.cursorTimer=[NSTimer scheduledTimerWithTimeInterval:5 target:self selector:@selector(hideIdleCursor:) userInfo:nil repeats:NO];}
-(void)stopCursorTimer{[self.cursorTimer invalidate];self.cursorTimer=nil;}
-(void)hideIdleCursor:(NSTimer *)t{(void)t;self.cursorTimer=nil;
 NSPoint p=[self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil];
 if(self.window.isKeyWindow&&NSPointInRect(p,self.bounds))[NSCursor setHiddenUntilMouseMoves:YES];}
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here) are taken. */
-(void)keyDown:(NSEvent *)e{if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
#elif defined(GAME_PLA)
-(void)keyDown:(NSEvent *)e{
#if SCENECAP_HOOKS
if(e.keyCode==101){extern void runtime_scenecap_hotkey(void);runtime_scenecap_hotkey();return;}if(e.keyCode==109){extern void runtime_scenecap_record(unsigned);runtime_scenecap_record(0);return;}
#endif
runtime_input_key(e.keyCode,1);}   /* F9: capture a scenecap scene package */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
-(void)keyDown:(NSEvent *)e{runtime_input_key(e.keyCode,1);}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
-(void)keyDown:(NSEvent *)e{runtime_input_key(e.keyCode,1);}
#elif defined(GAME_ALC)
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the game's
   menu) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
#elif defined(GAME_EOW)
-(void)setCursorAutoHideEnabled:(BOOL)enabled{if(!enabled)[NSCursor setHiddenUntilMouseMoves:NO];}
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the
   game's - button) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
#else
#if defined(GAME_ACNH)
-(void)setCursorAutoHideEnabled:(BOOL)enabled{if(!enabled)[NSCursor setHiddenUntilMouseMoves:NO];}
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the
   game's B) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{[NSCursor setHiddenUntilMouseMoves:YES];if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
#elif defined(GAME_KIRBY)
-(void)keyDown:(NSEvent *)e{[NSCursor setHiddenUntilMouseMoves:YES];runtime_input_key(e.keyCode,1);}
#else
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the game's
   menu) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);}
#endif
#endif
#endif
-(void)keyUp:(NSEvent *)e{runtime_input_key(e.keyCode,0);}
#if defined(GAME_OT0)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  显示 / 隐藏所有提示\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  21:9 宽屏：开 / 关","Shortcuts\n1  Show / hide all overlays\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Ultrawide 21:9: on / off")),[NSString stringWithUTF8String:interp],picture];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_XC3)
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
@end
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen&&!settingsOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=((TOTKInputView *)window.contentView).cursorAutoHideActive;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (the settings panel, key 1, or Command-Tab lets it go)":"let go");
}
enum { FPS_GRAPH_SAMPLES = 61, FPS_GRAPH_WIDTH = 220, FPS_GRAPH_HEIGHT = 90 };
/* Text attributes of the corner box and the FPS graph (main thread). monospacedSystemFontOfSize:weight: is declared
   nonnull but returns nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in
   an NSDictionary literal throws; a throw in drawRect: ends the app (AppKit's _crashOnException:). So the box and the
   graph make each font once and keep it (a nil one is made again the next time), and this leaves a nil value out: the
   text is then drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKHudBox:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second); the settings panel's overlay row picks all, FPS + playtime or none.
   TOTK_HUD=corners: the lines stay in the picture's corners and there is no box. */
@implementation TOTKHudBox
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:0.72].CGColor;self.layer.cornerRadius=7;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:0.14].CGColor;
 self.label=[NSTextField labelWithString:@""];self.label.alignment=NSTextAlignmentLeft;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByClipping;[self addSubview:self.label];
 [self refresh];if(hud_compact()){__weak TOTKHudBox *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}}return self;}
-(void)refresh{
 BOOL showText=hud_compact()&&fps_overlay_hud_mode()!=HUD_MODE_OFF;
 self.hidden=!showText&&!fpsGraphEnabled;self.label.hidden=!showText;
 if(showText){
  static NSFont *monoFont;   // made once (hud_text_style)
  NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]);
  NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
  NSMutableAttributedString *a=[NSMutableAttributedString new];
  int full=fps_overlay_full_hud();   // FPS only: the FPS line (line 0); the others keep their last text, so skip them
  for(int i=0;i<4;i++){char t[128];int hl=0;if((!full&&i!=0)||!hud_snapshot(i,t,sizeof t,&hl))continue;   // FPS, shaders, render pipelines, load
   [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
  if(!a.length)[a appendAttributedString:[[NSAttributedString alloc] initWithString:@"FPS --\n" attributes:hud_text_style(mono,green)]];
  if(playtime)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[playtime.text stringByAppendingString:@"\n"]
   attributes:hud_text_style(mono,green)]];
  int bpct=runtime_gamepad_battery_percent();
  if(bpct>=0)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@(TOTK_UI("手柄电量 %d%%\n","Controller %d%%\n")),bpct]
   attributes:hud_text_style(mono,green)]];
  /* The commit the app was built from (user 2026-10-25), last and grey: TOTK_SOURCE_COMMIT from the launcher. */
  const char *commit=getenv("TOTK_SOURCE_COMMIT");
  if(commit&&*commit)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@(TOTK_UI("版本 %s\n","build %s\n")),commit]
   attributes:hud_text_style(mono,[NSColor colorWithCalibratedWhite:0.6 alpha:1])]];
  [a deleteCharactersInRange:NSMakeRange(a.length-1,1)];   // no empty line under the last one
  BOOL changed=![a isEqualToAttributedString:self.label.attributedStringValue];
  if(changed)self.label.attributedStringValue=a;
  if(changed||self.textSize.height==0){
   NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];
   self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));
  }
 }else self.textSize=NSZeroSize;
 [self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;
 CGFloat graphH=fpsGraphEnabled?FPS_GRAPH_HEIGHT:0,graphW=fpsGraphEnabled?FPS_GRAPH_WIDTH:0;
 CGFloat contentW=fmax(self.textSize.width,graphW);
 CGFloat w=contentW+16,h=self.textSize.height+graphH+10,m=10;
 NSRect f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);
 if(!NSEqualRects(self.frame,f))self.frame=f;
 self.label.frame=NSMakeRect(8,graphH+5,self.textSize.width,self.textSize.height);
 if(fpsGraphEnabled)fpsGraphBox.frame=NSMakeRect(8,5,contentW,FPS_GRAPH_HEIGHT);}
@end
@interface TOTKFpsGraph:NSView {
 int _samples[FPS_GRAPH_SAMPLES];
 NSUInteger _sampleCount;
}
@property(strong) NSTimer *timer;
-(void)setEnabled:(BOOL)enabled;
-(void)sample;
@end
@implementation TOTKFpsGraph
-(instancetype)initWithFrame:(NSRect)frame {
 if((self=[super initWithFrame:frame]))self.hidden=YES;
 return self;
}
-(void)setEnabled:(BOOL)enabled {
 self.hidden=!enabled;
 [self.timer invalidate];
 self.timer=nil;
 _sampleCount=0;
 if(!enabled)return;

 [self sample];
 __weak TOTKFpsGraph *weak=self;
 self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak sample];}];
}
-(void)sample {
 int fps=fps_overlay_value();
 if(_sampleCount<FPS_GRAPH_SAMPLES)_samples[_sampleCount++]=fps;
 else {
  for(NSUInteger i=1;i<FPS_GRAPH_SAMPLES;i++)_samples[i-1]=_samples[i];
  _samples[FPS_GRAPH_SAMPLES-1]=fps;
 }
 [self setNeedsDisplay:YES];
}
-(void)drawRect:(NSRect)dirtyRect {
 (void)dirtyRect;
 int minFPS=-1,maxFPS=-1;
 for(NSUInteger i=0;i<_sampleCount;i++) {
  int fps=_samples[i];
  if(fps<0)continue;
  if(minFPS<0||fps<minFPS)minFPS=fps;
  if(fps>maxFPS)maxFPS=fps;
 }

 int currentFPS=_sampleCount?_samples[_sampleCount-1]:-1;
 NSString *currentText=currentFPS<0?@"--":[NSString stringWithFormat:@"%d",currentFPS];
 NSString *stats=maxFPS<0?@"min --   max --   cur --":
  [NSString stringWithFormat:@"min %d   max %d   cur %@",minFPS,maxFPS,currentText];
 static NSFont *statsFont,*axisFont;   // made once (hud_text_style)
 if(!statsFont)statsFont=[NSFont monospacedSystemFontOfSize:9 weight:NSFontWeightMedium];
 NSDictionary *statsStyle=hud_text_style(statsFont,[NSColor colorWithCalibratedWhite:0.88 alpha:1]);
 [stats drawAtPoint:NSMakePoint(8,58) withAttributes:statsStyle];
 if(maxFPS<0)return;

 NSRect plot=NSMakeRect(40,12,self.bounds.size.width-50,36);
 double axisLow=0,axisHigh=fmax(30,ceil(maxFPS*1.10/30)*30);
 double axisMid=(axisLow+axisHigh)/2;

 NSColor *axisColor=[NSColor colorWithCalibratedWhite:0.75 alpha:0.65];
 NSColor *gridColor=[NSColor colorWithCalibratedWhite:0.75 alpha:0.18];
 NSBezierPath *grid=[NSBezierPath bezierPath];
 CGFloat midY=NSMinY(plot)+(axisMid-axisLow)/(axisHigh-axisLow)*plot.size.height;
 [grid moveToPoint:NSMakePoint(NSMinX(plot),midY)];
 [grid lineToPoint:NSMakePoint(NSMaxX(plot),midY)];
 [gridColor setStroke];
 grid.lineWidth=0.5;
 [grid stroke];

 NSBezierPath *axis=[NSBezierPath bezierPath];
 [axis moveToPoint:NSMakePoint(35,NSMinY(plot))];
 [axis lineToPoint:NSMakePoint(35,NSMaxY(plot))];
 if(!axisFont)axisFont=[NSFont monospacedSystemFontOfSize:8 weight:NSFontWeightRegular];
 NSDictionary *axisStyle=hud_text_style(axisFont,axisColor);
 double axisLabels[]={axisLow,axisMid,axisHigh};
 for(int i=0;i<3;i++) {
  CGFloat y=NSMinY(plot)+(axisLabels[i]-axisLow)/(axisHigh-axisLow)*plot.size.height;
  [axis moveToPoint:NSMakePoint(35,y)];
  [axis lineToPoint:NSMakePoint(39,y)];
  [[NSString stringWithFormat:@"%.0f",axisLabels[i]] drawAtPoint:NSMakePoint(8,y-5) withAttributes:axisStyle];
 }
 [axisColor setStroke];
 axis.lineWidth=0.75;
 [axis stroke];

 NSBezierPath *line=[NSBezierPath bezierPath];
 NSPoint last=NSZeroPoint;
 NSUInteger points=0;
 for(NSUInteger i=0;i<_sampleCount;i++) {
  int fps=_samples[i];
  if(fps<0)continue;
  double xFraction=(double)i/(FPS_GRAPH_SAMPLES-1);
  double yFraction=fmax(0,fmin(1,(fps-axisLow)/(axisHigh-axisLow)));
  NSPoint point=NSMakePoint(NSMinX(plot)+xFraction*plot.size.width,
                            NSMinY(plot)+yFraction*plot.size.height);
  if(points)[line lineToPoint:point];else[line moveToPoint:point];
  last=point;
  points++;
 }

 NSColor *totk_colour=[NSColor colorWithCalibratedRed:0.541 green:0.969 blue:0.588 alpha:1];
 [totk_colour setStroke];
 [totk_colour setFill];
 line.lineWidth=1.5;
 [line stroke];
 if(points==1)[[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(last.x-1,last.y-1,2,2)] fill];
}
@end
#include "settings_panel.h"
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 const char *commit=getenv("TOTK_SOURCE_COMMIT");   /* the commit the app was built from (build_app.py, the launcher) */
 if(commit&&*commit){NSMenuItem *build=[[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@(TOTK_UI("版本 %s","Build %s")),commit] action:nil keyEquivalent:@""];build.enabled=NO;[fpsMenu addItem:build];}
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
/* TOTK_STATE_REPORTING: the drawable, the refresh rate of the screen the window is on, full screen. */
static void front_sr_view(void){
 if(!totk_sr_view||!window||!metalLayer)return;
 CGSize px=metalLayer.drawableSize;
 totk_sr_view((int)px.width,(int)px.height,window.screen?(int)window.screen.maximumFramesPerSecond:0,(window.styleMask&NSWindowStyleMaskFullScreen)!=0);
}
static void front_sr_window(void){if(totk_sr_window&&window)totk_sr_window(window.isKeyWindow,runtime_front_window_visible()!=0);}
#elif defined(GAME_PSV)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface PSVShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. PSV_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation PSVShortcutHelp
static NSString *shortcut_text(void){   /* only key 1: the settings panel (settings_panel.h) */
 return @(PSV_UI("快捷键说明\n1  设置","Shortcuts\n1  Settings"));
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak PSVShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* PSV_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("PSV_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_PLA)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 NSString *txt=[NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  显示 / 隐藏所有提示\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  21:9 宽屏：开 / 关","Shortcuts\n1  Show / hide all overlays\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Ultrawide 21:9: on / off")),[NSString stringWithUTF8String:interp],picture];
#if SCENECAP_HOOKS
 txt=[txt stringByAppendingString:@(TOTK_UI("\nF9  抓帧（生成 scenecap 场景包）\nF10 录制（默认 60 帧）","\nF9  Capture a scenecap scene package\nF10 Record a clip (60 frames by default)"))];
#endif
 return txt;
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_SSBU)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
@end
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=((TOTKInputView *)window.contentView).cursorAutoHideActive;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (key 7, or Command-Tab, lets it go)":"let go");
}
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
/* Key 6 (runtime/gamepad.m): the controller type; auto says what it takes the connected controller for. */
static NSString *pad_type_text(void){
 static const char *const names[GAMEPAD_TYPE_COUNT]={NULL,"Xbox","PlayStation","Switch"};
 int detected=-1,type=runtime_gamepad_type(&detected);
 if(type>GAMEPAD_TYPE_AUTO&&type<GAMEPAD_TYPE_COUNT)return @(names[type]);
 if(detected>GAMEPAD_TYPE_AUTO&&detected<GAMEPAD_TYPE_COUNT)return [NSString stringWithFormat:@(TOTK_UI("自动（%s）","auto (%s)")),names[detected]];
 return @(TOTK_UI("自动（未接手柄）","auto (no controller)"));
}
static NSString *shortcut_text(void){
 const char *interp=runtime_interp_name();   /* a game that names key 2 its own way (Mario: 60 fps / 60+60 = 120 fps) */
 if(!interp)switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 const char *gamePicture=runtime_picture_name();   /* a game whose key 3 is not the 2K canvas names its own state (Mario: 3D scene size) */
 if(gamePicture)picture=@(gamePicture);
 else if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 /* key 4 (runtime/aspect_patch.h): 16:9 -> fit to the window -> 21:9 (or TOTK_ASPECT's ratio) */
 int step=runtime_aspect_step();float ar=runtime_aspect_now();
 NSString *ratio=!ar?@"16:9":fabsf(ar*9-21)<0.05f?@"21:9":[NSString stringWithFormat:@"%.2f:1",ar];
 NSString *shape=step==1?[NSString stringWithFormat:@(TOTK_UI("适配窗口 %@","fit to window %@")),ratio]:step==2?ratio:@"16:9";
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  提示：全部 → 只显示 FPS → 隐藏\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  画面比例：当前 %@（按键切换）\n5  边缘平滑（MetalFX 时间性）：%@\n6  手柄类型：当前 %@（按键切换）\n7  鼠标操作：当前 %@（按键切换）","Shortcuts\n1  Overlays: all → FPS only → off\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Aspect ratio: %@ (current; press to cycle)\n5  Edge smoothing (MetalFX Temporal): %@\n6  Controller type: %@ (current; press to cycle)\n7  Mouse: %@ (current; press to switch)")),[NSString stringWithUTF8String:interp],picture,shape,
  taa_enabled()?@(TOTK_UI("开","on")):@(TOTK_UI("关","off")),pad_type_text(),
  runtime_mouse_enabled()?@(TOTK_UI("开（视角、按键，⌘Tab 释放指针）","on (camera, buttons; Command-Tab frees the pointer)")):@(TOTK_UI("关","off"))];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 int full=fps_overlay_full_hud();   // key 1 minimal: the FPS line (line 0) only; the others keep their last text, so skip them
 for(int i=0;i<4;i++){char t[128];int hl=0;if((!full&&i!=0)||!hud_snapshot(i,t,sizeof t,&hl))continue;   // FPS, shaders, render pipelines, load
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(!full){if(a.length)[a deleteCharactersInRange:NSMakeRange(a.length-1,1)];   // no empty line under the single FPS line
  else [a appendAttributedString:[[NSAttributedString alloc] initWithString:@"FPS --" attributes:hud_text_style(mono,green)]];}
 else if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=240;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
/* Diagnostics (input command "label <text>"): the window title ends in "[text]", so whoever watches a test run sees which
   variant is running ("fix1 ...") while it runs; an empty text removes it. */
void runtime_window_label(const char *text){
 NSString *s=@(text?text:"");
 dispatch_async(dispatch_get_main_queue(),^{if(!window)return;NSString *now=window.title;NSRange r=[now rangeOfString:@" — ["];
  NSString *base=r.location==NSNotFound?now:[now substringToIndex:r.location];window.title=s.length?[NSString stringWithFormat:@"%@ — [%@]",base,s]:base;});
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
void runtime_shortcut_help_toggle(void){int mode=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{   // key 1: all -> minimal (FPS only) -> off
 shortcutHelp.hidden=mode==0||(mode==2&&!hud_compact());[(TOTKShortcutHelp *)shortcutHelp refresh];});}   // mode 0 off, 2 minimal (fps_overlay.h HUD_MODE_*)
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_TMNT)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
@end
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=((TOTKInputView *)window.contentView).cursorAutoHideActive;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (key 7, or Command-Tab, lets it go)":"let go");
}
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
/* Key 6 (runtime/gamepad.m): the controller type; auto says what it takes the connected controller for. */
static NSString *shortcut_text(void){
 return @(TOTK_UI("1  设置：帧率 / 输入 / 窗口 / 存档同步", "1  Settings: frame rate / input / window / save sync"));
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 int full=fps_overlay_full_hud();   // key 1 minimal: the FPS line (line 0) only; the others keep their last text, so skip them
 for(int i=0;i<4;i++){char t[128];int hl=0;if((!full&&i!=0)||!hud_snapshot(i,t,sizeof t,&hl))continue;   // FPS, shaders, render pipelines, load
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(!full){if(a.length)[a deleteCharactersInRange:NSMakeRange(a.length-1,1)];   // no empty line under the single FPS line
  else [a appendAttributedString:[[NSAttributedString alloc] initWithString:@"FPS --" attributes:hud_text_style(mono,green)]];}
 else if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=240;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
/* Diagnostics (input command "label <text>"): the window title ends in "[text]", so whoever watches a test run sees which
   variant is running ("fix1 ...") while it runs; an empty text removes it. */
void runtime_window_label(const char *text){
 NSString *s=@(text?text:"");
 dispatch_async(dispatch_get_main_queue(),^{if(!window)return;NSString *now=window.title;NSRange r=[now rangeOfString:@" — ["];
  NSString *base=r.location==NSNotFound?now:[now substringToIndex:r.location];window.title=s.length?[NSString stringWithFormat:@"%@ — [%@]",base,s]:base;});
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
#include "tmnt_settings.h"
void runtime_shortcut_help_toggle(void) { tmnt_settings_toggle(); }
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  显示 / 隐藏所有提示\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  21:9 宽屏：开 / 关","Shortcuts\n1  Show / hide all overlays\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Ultrawide 21:9: on / off")),[NSString stringWithUTF8String:interp],picture];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_ALC)
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
@end
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen&&!settingsOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=((TOTKInputView *)window.contentView).cursorAutoHideActive;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (the settings panel, key 1, or Command-Tab lets it go)":"let go");
}
enum { FPS_GRAPH_SAMPLES = 61, FPS_GRAPH_WIDTH = 220, FPS_GRAPH_HEIGHT = 90 };
/* Text attributes of the corner box and the FPS graph (main thread). monospacedSystemFontOfSize:weight: is declared
   nonnull but returns nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in
   an NSDictionary literal throws; a throw in drawRect: ends the app (AppKit's _crashOnException:). So the box and the
   graph make each font once and keep it (a nil one is made again the next time), and this leaves a nil value out: the
   text is then drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKHudBox:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second); the settings panel's overlay row picks all, FPS + playtime or none.
   TOTK_HUD=corners: the lines stay in the picture's corners and there is no box. */
@implementation TOTKHudBox
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:0.72].CGColor;self.layer.cornerRadius=7;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:0.14].CGColor;
 self.label=[NSTextField labelWithString:@""];self.label.alignment=NSTextAlignmentLeft;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByClipping;[self addSubview:self.label];
 [self refresh];if(hud_compact()){__weak TOTKHudBox *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}}return self;}
-(void)refresh{
 BOOL showText=hud_compact()&&fps_overlay_hud_mode()!=HUD_MODE_OFF;
 self.hidden=!showText&&!fpsGraphEnabled;self.label.hidden=!showText;
 if(showText){
  static NSFont *monoFont;   // made once (hud_text_style)
  NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]);
  NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
  NSMutableAttributedString *a=[NSMutableAttributedString new];
  int full=fps_overlay_full_hud();   // FPS only: the FPS line (line 0); the others keep their last text, so skip them
  for(int i=0;i<4;i++){char t[128];int hl=0;if((!full&&i!=0)||!hud_snapshot(i,t,sizeof t,&hl))continue;   // FPS, shaders, render pipelines, load
   [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
  if(!a.length)[a appendAttributedString:[[NSAttributedString alloc] initWithString:@"FPS --\n" attributes:hud_text_style(mono,green)]];
  if(playtime)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[playtime.text stringByAppendingString:@"\n"]
   attributes:hud_text_style(mono,green)]];
  int bpct=runtime_gamepad_battery_percent(),bleft=runtime_gamepad_battery_left_percent();
  if(bpct>=0)[a appendAttributedString:[[NSAttributedString alloc] initWithString:bleft>=0?[NSString stringWithFormat:@(TOTK_UI("手柄电量 左 %d%% 右 %d%%\n","Controller L %d%% R %d%%\n")),bleft,bpct]:[NSString stringWithFormat:@(TOTK_UI("手柄电量 %d%%\n","Controller %d%%\n")),bpct]
   attributes:hud_text_style(mono,green)]];
  /* The commit the app was built from (user 2026-10-25), last and grey: TOTK_SOURCE_COMMIT from the launcher. */
  const char *commit=getenv("TOTK_SOURCE_COMMIT");
  if(commit&&*commit)[a appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@(TOTK_UI("版本 %s\n","build %s\n")),commit]
   attributes:hud_text_style(mono,[NSColor colorWithCalibratedWhite:0.6 alpha:1])]];
  [a deleteCharactersInRange:NSMakeRange(a.length-1,1)];   // no empty line under the last one
  BOOL changed=![a isEqualToAttributedString:self.label.attributedStringValue];
  if(changed)self.label.attributedStringValue=a;
  if(changed||self.textSize.height==0){
   NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];
   self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));
  }
 }else self.textSize=NSZeroSize;
 [self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;
 CGFloat graphH=fpsGraphEnabled?FPS_GRAPH_HEIGHT:0,graphW=fpsGraphEnabled?FPS_GRAPH_WIDTH:0;
 CGFloat contentW=fmax(self.textSize.width,graphW);
 CGFloat w=contentW+16,h=self.textSize.height+graphH+10,m=10;
 NSRect f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);
 if(!NSEqualRects(self.frame,f))self.frame=f;
 self.label.frame=NSMakeRect(8,graphH+5,self.textSize.width,self.textSize.height);
 if(fpsGraphEnabled)fpsGraphBox.frame=NSMakeRect(8,5,contentW,FPS_GRAPH_HEIGHT);}
@end
@interface TOTKFpsGraph:NSView {
 int _samples[FPS_GRAPH_SAMPLES];
 NSUInteger _sampleCount;
}
@property(strong) NSTimer *timer;
-(void)setEnabled:(BOOL)enabled;
-(void)sample;
@end
@implementation TOTKFpsGraph
-(instancetype)initWithFrame:(NSRect)frame {
 if((self=[super initWithFrame:frame]))self.hidden=YES;
 return self;
}
-(void)setEnabled:(BOOL)enabled {
 self.hidden=!enabled;
 [self.timer invalidate];
 self.timer=nil;
 _sampleCount=0;
 if(!enabled)return;

 [self sample];
 __weak TOTKFpsGraph *weak=self;
 self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak sample];}];
}
-(void)sample {
 int fps=fps_overlay_value();
 if(_sampleCount<FPS_GRAPH_SAMPLES)_samples[_sampleCount++]=fps;
 else {
  for(NSUInteger i=1;i<FPS_GRAPH_SAMPLES;i++)_samples[i-1]=_samples[i];
  _samples[FPS_GRAPH_SAMPLES-1]=fps;
 }
 [self setNeedsDisplay:YES];
}
-(void)drawRect:(NSRect)dirtyRect {
 (void)dirtyRect;
 int minFPS=-1,maxFPS=-1;
 for(NSUInteger i=0;i<_sampleCount;i++) {
  int fps=_samples[i];
  if(fps<0)continue;
  if(minFPS<0||fps<minFPS)minFPS=fps;
  if(fps>maxFPS)maxFPS=fps;
 }

 int currentFPS=_sampleCount?_samples[_sampleCount-1]:-1;
 NSString *currentText=currentFPS<0?@"--":[NSString stringWithFormat:@"%d",currentFPS];
 NSString *stats=maxFPS<0?@"min --   max --   cur --":
  [NSString stringWithFormat:@"min %d   max %d   cur %@",minFPS,maxFPS,currentText];
 static NSFont *statsFont,*axisFont;   // made once (hud_text_style)
 if(!statsFont)statsFont=[NSFont monospacedSystemFontOfSize:9 weight:NSFontWeightMedium];
 NSDictionary *statsStyle=hud_text_style(statsFont,[NSColor colorWithCalibratedWhite:0.88 alpha:1]);
 [stats drawAtPoint:NSMakePoint(8,58) withAttributes:statsStyle];
 if(maxFPS<0)return;

 NSRect plot=NSMakeRect(40,12,self.bounds.size.width-50,36);
 double axisLow=0,axisHigh=fmax(30,ceil(maxFPS*1.10/30)*30);
 double axisMid=(axisLow+axisHigh)/2;

 NSColor *axisColor=[NSColor colorWithCalibratedWhite:0.75 alpha:0.65];
 NSColor *gridColor=[NSColor colorWithCalibratedWhite:0.75 alpha:0.18];
 NSBezierPath *grid=[NSBezierPath bezierPath];
 CGFloat midY=NSMinY(plot)+(axisMid-axisLow)/(axisHigh-axisLow)*plot.size.height;
 [grid moveToPoint:NSMakePoint(NSMinX(plot),midY)];
 [grid lineToPoint:NSMakePoint(NSMaxX(plot),midY)];
 [gridColor setStroke];
 grid.lineWidth=0.5;
 [grid stroke];

 NSBezierPath *axis=[NSBezierPath bezierPath];
 [axis moveToPoint:NSMakePoint(35,NSMinY(plot))];
 [axis lineToPoint:NSMakePoint(35,NSMaxY(plot))];
 if(!axisFont)axisFont=[NSFont monospacedSystemFontOfSize:8 weight:NSFontWeightRegular];
 NSDictionary *axisStyle=hud_text_style(axisFont,axisColor);
 double axisLabels[]={axisLow,axisMid,axisHigh};
 for(int i=0;i<3;i++) {
  CGFloat y=NSMinY(plot)+(axisLabels[i]-axisLow)/(axisHigh-axisLow)*plot.size.height;
  [axis moveToPoint:NSMakePoint(35,y)];
  [axis lineToPoint:NSMakePoint(39,y)];
  [[NSString stringWithFormat:@"%.0f",axisLabels[i]] drawAtPoint:NSMakePoint(8,y-5) withAttributes:axisStyle];
 }
 [axisColor setStroke];
 axis.lineWidth=0.75;
 [axis stroke];

 NSBezierPath *line=[NSBezierPath bezierPath];
 NSPoint last=NSZeroPoint;
 NSUInteger points=0;
 for(NSUInteger i=0;i<_sampleCount;i++) {
  int fps=_samples[i];
  if(fps<0)continue;
  double xFraction=(double)i/(FPS_GRAPH_SAMPLES-1);
  double yFraction=fmax(0,fmin(1,(fps-axisLow)/(axisHigh-axisLow)));
  NSPoint point=NSMakePoint(NSMinX(plot)+xFraction*plot.size.width,
                            NSMinY(plot)+yFraction*plot.size.height);
  if(points)[line lineToPoint:point];else[line moveToPoint:point];
  last=point;
  points++;
 }

 NSColor *totk_colour=[NSColor colorWithCalibratedRed:0.541 green:0.969 blue:0.588 alpha:1];
 [totk_colour setStroke];
 [totk_colour setFill];
 line.lineWidth=1.5;
 [line stroke];
 if(points==1)[[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(last.x-1,last.y-1,2,2)] fill];
}
@end
#include "settings_panel.h"
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 const char *commit=getenv("TOTK_SOURCE_COMMIT");   /* the commit the app was built from (build_app.py, the launcher) */
 if(commit&&*commit){NSMenuItem *build=[[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@(TOTK_UI("版本 %s","Build %s")),commit] action:nil keyEquivalent:@""];build.enabled=NO;[fpsMenu addItem:build];}
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
/* TOTK_STATE_REPORTING: the drawable, the refresh rate of the screen the window is on, full screen. */
static void front_sr_view(void){
 if(!totk_sr_view||!window||!metalLayer)return;
 CGSize px=metalLayer.drawableSize;
 totk_sr_view((int)px.width,(int)px.height,window.screen?(int)window.screen.maximumFramesPerSecond:0,(window.styleMask&NSWindowStyleMaskFullScreen)!=0);
}
static void front_sr_window(void){if(totk_sr_window&&window)totk_sr_window(window.isKeyWindow,runtime_front_window_visible()!=0);}
#elif defined(GAME_EOW)
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);}
/* The mouse's buttons over the game picture are inputs of the layout (keyboard_map.h; none drives anything by default). */
-(void)mouseDown:(NSEvent *)e{(void)e;if(!settingsOpen&&!textEntryOpen)runtime_input_mouse(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_input_mouse(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(!settingsOpen&&!textEntryOpen)runtime_input_mouse(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_input_mouse(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(!settingsOpen&&!textEntryOpen)runtime_input_mouse((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_input_mouse((int)e.buttonNumber,0);}
@end
/* The corner box and the FPS graph (shared/runtime/hud_box.h, as the Zelda games): FPS, shader, load and playtime lines
   (published by gfx/nvn/fps_overlay.c, refreshed twice a second), the controller's battery and how to open the settings
   panel; the panel's overlay row picks all, FPS full information, FPS + playtime or none. It replaces the shortcut box of
   keys 1-4 (the settings panel replaced those keys). TOTK_HUD=corners: the lines stay in the picture's corners. */
#include "hud_box.h"
/* The capture button (gamepad.m), the screenshot key (P) and a controller button held 3 s: a picture of the game's next
   frame, saved as a PNG (screenshot.h, shared with games/totk). Its folder is the 截图分享 page's row, so that header comes
   before settings_panel.h; a probe that links this file without the renderer offers its own picture and write. */
#if defined(__APPLE__) && TARGET_OS_OSX
#define TOTK_SCREENSHOT_WINDOW 1
#endif
#if defined(TOTK_SCREENSHOT_WINDOW) && !defined(TOTK_SCREENSHOT_PICTURE)
/* The renderer's next frame: mtl_grab_next_game_frame (third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) has the present thread copy
   the game's own frame -- the source texture before the output upscale, no letterbox bars -- and hands the picture over
   when the GPU is done, so neither the main thread nor the game waits. Weak, so a probe links this file without the
   renderer and answers with no picture. */
extern void mtl_grab_next_present(void (^cb)(CGImageRef img)) __attribute__((weak_import));
extern void mtl_grab_next_game_frame(void (^cb)(CGImageRef img)) __attribute__((weak_import));
static void screenshot_picture(void (^cb)(CGImageRef img)) {
    if (mtl_grab_next_game_frame) mtl_grab_next_game_frame(cb);
    else if (mtl_grab_next_present) mtl_grab_next_present(cb);
    else cb(NULL);
}
#define TOTK_SCREENSHOT_PICTURE screenshot_picture
#endif
#include "screenshot.h"
#include "settings_panel.h"
#if defined(TOTK_SCREENSHOT_WINDOW)
#include "shot_upload.h"   /* 截图分享: with its switch on, each saved screenshot is shared (screenshot.h totk_screenshot_shared) */
#else
static void screenshot_request(void) {}   /* gamepad.m calls the hook; there is nothing to take a picture with here */
#endif
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#elif defined(GAME_XCX)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 uint64_t size=runtime_output_size_current();unsigned w=(uint32_t)size,h=(uint32_t)(size>>32);
 NSString *picture;
 if(mfxup_output_enabled())picture=@"MetalFX 2K";
 else if(w==2560&&h==1440)picture=@(TOTK_UI("原生 2K","native 2K"));
 else if(w!=1920||h!=1080)picture=[NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","native %u×%u")),w,h];
 else picture=@(TOTK_UI("关闭","off"));
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  显示 / 隐藏所有提示\n2  补帧：当前 %@（按键切换）\n3  画质：当前 %@（按键切换）\n4  21:9 宽屏：开 / 关","Shortcuts\n1  Show / hide all overlays\n2  Interpolation: %@ (current; press to cycle)\n3  Picture: %@ (current; press to cycle)\n4  Ultrawide 21:9: on / off")),[NSString stringWithUTF8String:interp],picture];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 if(!hud_compact()){self.label.stringValue=shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<3;i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
@end
void runtime_shortcut_help_toggle(void){int show=fps_overlay_toggle_hints();dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=!show;});}
/* XCX renders its own docked picture. Cap the presentation drawable at Full HD
   instead of multiplying a large window by Retina's backing scale unchecked. */
#include "drawable_size.h"
#else
#if defined(GAME_ACNH)
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);}
/* The mouse's buttons over the game picture are inputs of the layout (keyboard_map.h: the left talks, the right picks up,
   the wheel click the tool ring, the side buttons the d-pad); the pointer stays free (Animal Crossing has nothing to aim). */
-(void)mouseDown:(NSEvent *)e{(void)e;if(!settingsOpen&&!textEntryOpen)runtime_input_mouse(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_input_mouse(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(!settingsOpen&&!textEntryOpen)runtime_input_mouse(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_input_mouse(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(!settingsOpen&&!textEntryOpen)runtime_input_mouse((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_input_mouse((int)e.buttonNumber,0);}
#elif defined(GAME_KIRBY)
-(void)flagsChanged:(NSEvent *)e{if(e.keyCode==56)runtime_input_key(56,!!(e.modifierFlags&NSEventModifierFlagShift));if(e.keyCode==58)runtime_input_key(58,!!(e.modifierFlags&NSEventModifierFlagOption));}
@end
/* Text attributes of the corner box (main thread). monospacedSystemFontOfSize:weight: is declared nonnull but returns
   nil now and then on macOS 27 while other threads of the process make fonts, and a nil value in an NSDictionary
   literal throws; the box's first refresh runs before [NSApp run], where a throw ends the app. So refresh makes its
   font once and keeps it (a nil one is made again the next time), and this leaves a nil value out: the text is then
   drawn in the default font. */
static NSDictionary *hud_text_style(NSFont *font,NSColor *color) {
 NSMutableDictionary *style=[NSMutableDictionary dictionaryWithCapacity:2];
 if(font)style[NSFontAttributeName]=font;
 if(color)style[NSForegroundColorAttributeName]=color;
 return style;
}
@interface TOTKShortcutHelp:NSView
@property(strong) NSTextField *label;
@property(strong) NSTimer *timer;
@property NSSize textSize;
-(void)position;
-(void)refresh;
@end
/* Compact HUD (default): one small box in the window's top-right corner with the FPS, shader and load lines (published by
   gfx/nvn/fps_overlay.c, refreshed twice a second) above the shortcuts. TOTK_HUD=corners: the lines stay in the picture's
   corners and this is the larger centred shortcut box. */
@implementation TOTKShortcutHelp
static NSString *shortcut_text(void){
 const char *interp;
 switch(mfx_enabled()){
  case MFX_30:interp="30+30";break;
  case MFX_HALF:interp=TOTK_UI("刷新率一半","half refresh rate");break;
  case MFX_MAX:interp=TOTK_UI("不限帧","unlimited");break;
  default:interp=TOTK_UI("关闭","off");break;
 }
 if(!runtime_kirby_settings_available())
  return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  提示：全部 → 只显示 FPS → 隐藏\n2  补帧：当前 %@（按键切换）","Shortcuts\n1  Overlays: all → FPS only → off\n2  Interpolation: %@ (current; press to cycle)")),[NSString stringWithUTF8String:interp]];
 NSString *res=runtime_kirby_fixed_res()?@(TOTK_UI("固定 1920×1080","fixed 1920×1080")):@(TOTK_UI("动态（游戏默认）","dynamic (game default)"));
 return [NSString stringWithFormat:@(TOTK_UI("快捷键说明\n1  提示：全部 → 只显示 FPS → 隐藏\n2  补帧：当前 %@（按键切换）\n3  分辨率：当前 %@（按键切换）\n4  帧率：当前 %d FPS（按键切换）",
  "Shortcuts\n1  Overlays: all → FPS only → off\n2  Interpolation: %@ (current; press to cycle)\n3  Resolution: %@ (current; press to switch)\n4  Frame rate: %d FPS (current; press to switch)")),
  [NSString stringWithUTF8String:interp],res,runtime_kirby_fps()];
}
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){int compact=hud_compact();self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.04 alpha:compact?0.72:0.86].CGColor;self.layer.cornerRadius=compact?7:14;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:compact?0.14:0.2].CGColor;
 self.label=[NSTextField labelWithString:shortcut_text()];self.label.font=[NSFont systemFontOfSize:17 weight:NSFontWeightMedium];self.label.textColor=NSColor.whiteColor;self.label.alignment=NSTextAlignmentCenter;self.label.maximumNumberOfLines=0;self.label.lineBreakMode=NSLineBreakByWordWrapping;self.label.frame=NSInsetRect(self.bounds,20,18);self.label.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;[self addSubview:self.label];
 if(compact){self.label.alignment=NSTextAlignmentLeft;self.label.lineBreakMode=NSLineBreakByClipping;}
 [self refresh];__weak TOTKShortcutHelp *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;[weak refresh];}];}return self;}
-(void)refresh{
 int minimal=fps_overlay_hud_mode()==2;
 if(!hud_compact()){self.label.stringValue=minimal?@"":shortcut_text();return;}
 static NSFont *monoFont;   // made once (hud_text_style)
 NSFont *mono=monoFont?:(monoFont=[NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightMedium]),*small=[NSFont systemFontOfSize:10];
 NSColor *green=[NSColor colorWithCalibratedRed:80/255.0 green:1 blue:120/255.0 alpha:1],*yellow=[NSColor colorWithCalibratedRed:1 green:230/255.0 blue:40/255.0 alpha:1];
 NSMutableAttributedString *a=[NSMutableAttributedString new];
 for(int i=0;i<(minimal?1:3);i++){char t[128];int hl=0;if(!hud_snapshot(i,t,sizeof t,&hl))continue;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:[([NSString stringWithUTF8String:t] ?: @"") stringByAppendingString:@"\n"] attributes:hud_text_style(mono,hl?yellow:green)]];}
 if(minimal){if(a.length)[a deleteCharactersInRange:NSMakeRange(a.length-1,1)];}
 else if(a.length){NSMutableParagraphStyle *gap=[NSMutableParagraphStyle new];gap.paragraphSpacingBefore=4;
  [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1],NSParagraphStyleAttributeName:gap}]];}
 else [a appendAttributedString:[[NSAttributedString alloc] initWithString:shortcut_text() attributes:@{NSFontAttributeName:small,NSForegroundColorAttributeName:[NSColor colorWithCalibratedWhite:0.75 alpha:1]}]];
 if([a isEqualToAttributedString:self.label.attributedStringValue])return;
 self.label.attributedStringValue=a;NSSize z=[self.label sizeThatFits:NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX)];self.textSize=NSMakeSize(ceil(z.width),ceil(z.height));[self position];}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
-(void)viewDidMoveToSuperview{[super viewDidMoveToSuperview];[self position];}
-(void)layout{[super layout];[self position];}
-(void)position{if(!self.superview)return;NSRect f,in;
 if(hud_compact()){CGFloat w=self.textSize.width+16,h=self.textSize.height+10,m=10;f=NSMakeRect(floor(self.superview.bounds.size.width-w-m),floor(self.superview.bounds.size.height-h-m),w,h);in=NSMakeRect(8,5,self.textSize.width,self.textSize.height);}
 else{CGFloat w=MIN(560,MAX(280,self.superview.bounds.size.width-40)),h=168;f=NSMakeRect(floor((self.superview.bounds.size.width-w)/2),floor((self.superview.bounds.size.height-h)/2),w,h);in=NSInsetRect(NSMakeRect(0,0,w,h),20,18);}
 if(!NSEqualRects(self.frame,f))self.frame=f;self.label.frame=in;}
#else
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!(self.window.styleMask&NSWindowStyleMaskFullScreen))return;
 if(!self.cursorIsHidden){[NSCursor hide];self.cursorIsHidden=YES;}
}
-(void)mouseMoved:(NSEvent *)e{
 if(mouseHeld){runtime_mouse_move(e.deltaX,e.deltaY);return;}
 if(!self.cursorAutoHideActive)return;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
 self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
}
-(void)mouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)rightMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)otherMouseDragged:(NSEvent *)e{if(mouseHeld)runtime_mouse_move(e.deltaX,e.deltaY);}
-(void)mouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(0,1);}
-(void)mouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(0,0);}
-(void)rightMouseDown:(NSEvent *)e{(void)e;if(mouseHeld)runtime_mouse_button(1,1);}   /* no context menu */
-(void)rightMouseUp:(NSEvent *)e{(void)e;runtime_mouse_button(1,0);}
-(void)otherMouseDown:(NSEvent *)e{if(mouseHeld)runtime_mouse_button((int)e.buttonNumber,1);}   /* 2 middle, 3 and 4 the side buttons */
-(void)otherMouseUp:(NSEvent *)e{runtime_mouse_button((int)e.buttonNumber,0);}
-(void)setCursorAutoHideEnabled:(BOOL)enabled{
 self.cursorAutoHideActive=enabled;
 [self.cursorHideTimer invalidate];self.cursorHideTimer=nil;
 if(enabled){
  self.window.acceptsMouseMovedEvents=YES;
  self.cursorHideTimer=[NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(hideCursorIfIdle:) userInfo:nil repeats:NO];
 }else{
  if(self.cursorIsHidden){[NSCursor unhide];self.cursorIsHidden=NO;}
  self.window.acceptsMouseMovedEvents=mouseHeld;
 }
}
#endif
@end
#if defined(GAME_ACNH)
#include "hud_box.h"   /* shared/runtime/hud_box.h: the corner box and the FPS graph (as the Zelda games) */
/* The capture button (gamepad.m), the screenshot key (P) and a controller button held 3 s: a picture of the game's next
   frame, saved as a PNG (screenshot.h, shared with games/totk). Its folder is the 截图分享 page's row, so that header comes
   before settings_panel.h; a probe that links this file without the renderer offers its own picture and write. */
#if defined(__APPLE__) && TARGET_OS_OSX
#define TOTK_SCREENSHOT_WINDOW 1
#endif
#if defined(TOTK_SCREENSHOT_WINDOW) && !defined(TOTK_SCREENSHOT_PICTURE)
/* The renderer's next frame: mtl_grab_next_game_frame (third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) has the present thread copy
   the game's own frame -- the source texture before the output upscale, no letterbox bars -- and hands the picture over
   when the GPU is done, so neither the main thread nor the game waits. Weak, so a probe links this file without the
   renderer and answers with no picture. */
extern void mtl_grab_next_present(void (^cb)(CGImageRef img)) __attribute__((weak_import));
extern void mtl_grab_next_game_frame(void (^cb)(CGImageRef img)) __attribute__((weak_import));
static void screenshot_picture(void (^cb)(CGImageRef img)) {
    if (mtl_grab_next_game_frame) mtl_grab_next_game_frame(cb);
    else if (mtl_grab_next_present) mtl_grab_next_present(cb);
    else cb(NULL);
}
#define TOTK_SCREENSHOT_PICTURE screenshot_picture
#endif
#include "screenshot.h"
#include "settings_panel.h"
#if defined(TOTK_SCREENSHOT_WINDOW)
#include "shot_upload.h"   /* 截图分享: with its switch on, each saved screenshot is shared (screenshot.h totk_screenshot_shared) */
#else
static void screenshot_request(void) {}   /* gamepad.m calls the hook; there is nothing to take a picture with here */
#endif
#elif defined(GAME_KIRBY)
/* Key 1 and the Settings menu: all overlays -> FPS only -> off, kept in the app's preferences (KirbyOverlays). */
static void front_overlays_apply(int mode){fps_overlay_set_hud_mode(mode);[NSUserDefaults.standardUserDefaults setInteger:mode forKey:@"KirbyOverlays"];
 dispatch_async(dispatch_get_main_queue(), ^{shortcutHelp.hidden=mode==0||(mode==2&&!hud_compact());[(TOTKShortcutHelp *)shortcutHelp refresh];});}
void runtime_shortcut_help_toggle(void){int m=fps_overlay_hud_mode();front_overlays_apply(m==1?2:m==2?0:1);}
#else
static void front_mouse_update(void){   /* main thread; also runtime/gamepad.m's hook when mouse mode changes */
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen&&!settingsOpen;
 if(want==mouseHeld)return;
 mouseHeld=want;
 if(want){
  NSRect f=[window convertRectToScreen:window.contentView.frame];CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
  CGWarpMouseCursorPosition(CGPointMake(NSMidX(f),top-NSMidY(f)));   /* clicks land in the window */
  CGAssociateMouseAndMouseCursorPosition(false);[NSCursor hide];window.acceptsMouseMovedEvents=YES;
 }else{
  CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];runtime_mouse_release();
  window.acceptsMouseMovedEvents=NO;
 }
 fprintf(stderr,"[totk] mouse %s\n",want?"held by the window (the settings panel, key 1, or Command-Tab lets it go)":"let go");
}
#include "hud_box.h"   /* shared/runtime/hud_box.h: the corner box and the FPS graph */
#include "output_resolution.h"
static int frontOutputResolution = -1;
static void front_sync_drawable(void);
/* The current display mode's physical pixels, including Retina; NSScreen.frame is in logical points. */
static CGSize front_native_resolution(void) {
 NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return CGSizeZero;
 CGDirectDisplayID display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
 CGDisplayModeRef mode=CGDisplayCopyDisplayMode(display);
 CGSize size=CGSizeMake(screen.frame.size.width*screen.backingScaleFactor,screen.frame.size.height*screen.backingScaleFactor);
 if(mode){size=CGSizeMake(CGDisplayModeGetPixelWidth(mode),CGDisplayModeGetPixelHeight(mode));CGDisplayModeRelease(mode);}
 if((size.width>size.height)!=(screen.frame.size.width>screen.frame.size.height)){CGFloat swap=size.width;size.width=size.height;size.height=swap;}
 return size;
}
static int front_output_resolution(void) {
 if(frontOutputResolution<0){char word[64]={0};frontOutputResolution=runtime_setting_word("output-resolution.txt",word,sizeof word)?output_resolution_parse(word):OUTPUT_RESOLUTION_NATIVE;}
 return frontOutputResolution;
}
static void front_output_resolution_set(int choice) {
 if(choice<0||(unsigned)choice>=OUTPUT_RESOLUTION_COUNT)return;
 frontOutputResolution=choice;
 runtime_setting_save("output-resolution.txt",output_resolutions[choice].word,"output resolution");
 front_sync_drawable();
}
/* The capture button (gamepad.m), the screenshot key (P) and a controller button held 3 s: a picture of the game's next
   frame, saved as a PNG (screenshot.h, shared with games/totk). Its folder is the 截图分享 page's row, so that header comes
   before settings_panel.h; a probe that links this file without the renderer offers its own picture and write. */
#if defined(__APPLE__) && TARGET_OS_OSX
#define TOTK_SCREENSHOT_WINDOW 1
#endif
#if defined(TOTK_SCREENSHOT_WINDOW) && !defined(TOTK_SCREENSHOT_PICTURE)
/* The renderer's next frame: mtl_grab_next_game_frame (third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) has the present thread copy
   the game's own frame -- the source texture before the output upscale and the picture filters, no letterbox bars -- and
   hands the picture over when the GPU is done, so neither the main thread nor the game waits. Weak, so a probe links this
   file without the renderer and answers with no picture. */
extern void mtl_grab_next_present(void (^cb)(CGImageRef img)) __attribute__((weak_import));
extern void mtl_grab_next_game_frame(void (^cb)(CGImageRef img)) __attribute__((weak_import));
static void screenshot_picture(void (^cb)(CGImageRef img)) {
    if (mtl_grab_next_game_frame) mtl_grab_next_game_frame(cb);
    else if (mtl_grab_next_present) mtl_grab_next_present(cb);
    else cb(NULL);
}
#define TOTK_SCREENSHOT_PICTURE screenshot_picture
#endif
#include "screenshot.h"
#include "settings_panel.h"
#if defined(TOTK_SCREENSHOT_WINDOW)
#include "shot_upload.h"   /* 截图分享: with its switch on, each saved screenshot is shared (screenshot.h totk_screenshot_shared) */
#else
static void screenshot_request(void) {}   /* gamepad.m calls the hook; there is nothing to take a picture with here */
#endif
/* The live FPS in the menu bar: a menu of the game's own, after its app menu on the left, whose title is the frame rate
   ("60 FPS", "50+50 FPS" while frame interpolation shows generated frames), refreshed twice a second with the value the
   overlay uses. Part of the app's own menu bar, so macOS shows it whenever the game is in front (a status item next to
   the clock can be hidden by System Settings > Menu Bar). Independent of key 1; hidden in full screen with the menu bar.
   TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
extern int dm_gfx_fps_now(int *generated) __attribute__((weak_import));   // gfx/nvn/nvn_mtl.m (absent in tests)
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static int menubar_fps_enabled(void){const char *e=getenv("TOTK_MENUBAR_FPS");return !(e&&!strcmp(e,"0"));}
static void front_menubar_fps_add(NSMenu *bar){   // from front_install_menu
 if(!menubar_fps_enabled())return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率（TOTK_MENUBAR_FPS=0 可隐藏）","Live frame rate (TOTK_MENUBAR_FPS=0 hides it)")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 const char *commit=getenv("TOTK_SOURCE_COMMIT");   /* the commit the app was built from (build_app.py, the launcher) */
 if(commit&&*commit){NSMenuItem *build=[[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@(TOTK_UI("版本 %s","Build %s")),commit] action:nil keyEquivalent:@""];build.enabled=NO;[fpsMenu addItem:build];}
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
/* TOTK_TITLE_FPS=1: the window title also ends in the frame rate ("Tears of the Kingdom  Mac — Ver. 1.4.3 — 60 FPS"),
   kept after whatever title the game set. Off by default: the menu bar already shows it. */
static int title_fps_enabled(void){const char *e=getenv("TOTK_TITLE_FPS");return e&&!strcmp(e,"1");}
static NSString *titleBase,*titleShown;
static void front_title_fps(NSString *fps){
 if(!title_fps_enabled()||!window)return;
 NSString *now=window.title;
 if(!titleShown||![now isEqualToString:titleShown])titleBase=now;   // the game changed its title: keep that one as the base
 titleShown=[NSString stringWithFormat:@"%@ — %@",titleBase,fps];
 if(![now isEqualToString:titleShown])window.title=titleShown;
}
static void front_menubar_fps(void){   // starts the refresh once the window exists
 if((!fpsMenu&&!title_fps_enabled())||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;
  int gen=0,fps=dm_gfx_fps_now?dm_gfx_fps_now(&gen):-1;
  NSString *title=fps<0?@"FPS --":gen>0?[NSString stringWithFormat:@"%d+%d FPS",fps,gen]:[NSString stringWithFormat:@"%d FPS",fps];
  if(fpsMenu&&![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}
  front_title_fps(title);}];
}
#endif
/* The drawable follows the window's pixel size; the present pass scales the game picture (1920x1080 docked) into it and
   keeps 16:9 (black bars on other shapes), so a larger window or full screen shows the game at its own resolution instead
   of a fixed small drawable that the compositor stretches. */
/* TOTK_DRAWABLE_SCALE=<f> (test scripts only): the drawable is that many times the window's pixels and the window server
   scales it down for the screen. It lets a test exercise the 2K output path (a 2560x1440 picture) on a screen smaller than
   that (2026-10-17: the Mac reported a 1920x1080 display); the desktop launcher never sets it. */
static CGFloat drawable_scale(void){static CGFloat f=-1;if(f<0){const char *e=getenv("TOTK_DRAWABLE_SCALE");f=e?atof(e):1;if(f<0.25||f>4)f=1;}return f;}
#if defined(GAME_ACNH)
/* frame_rate.c: the fastest refresh rate among the connected screens (120 on a ProMotion or 120 Hz external display). */
int runtime_display_max_hz(void){NSInteger hz=0;for(NSScreen *sc in NSScreen.screens)hz=MAX(hz,sc.maximumFramesPerSecond);return (int)hz;}
/* game_patches.c (自适应窗口分辨率 at the start): the largest screen's pixels, the size the canvas may have to cover.
   CoreGraphics, safe on the game's loader thread. 0 without a screen. */
int runtime_display_max_px(unsigned *w,unsigned *h){
 CGDirectDisplayID ids[16];uint32_t n=0;unsigned bw=0,bh=0;
 if(CGGetActiveDisplayList(16,ids,&n)!=kCGErrorSuccess)return 0;
 for(uint32_t i=0;i<n;i++){CGDisplayModeRef mode=CGDisplayCopyDisplayMode(ids[i]);if(!mode)continue;
  unsigned pw=(unsigned)CGDisplayModeGetPixelWidth(mode),ph=(unsigned)CGDisplayModeGetPixelHeight(mode);CGDisplayModeRelease(mode);
  if((double)pw*ph>(double)bw*bh){bw=pw;bh=ph;}}
 if(!bw||!bh)return 0;*w=bw;*h=bh;return 1;
}
#endif
#endif
#endif
#endif
static void front_sync_drawable(void){
 NSView *v=window.contentView;if(!v||!metalLayer)return;
#if defined(GAME_MVDK)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_view(px.width,px.height);
}
/* BotW key 4: the window takes the selected camera ratio. Keep the chosen height across toggles, even when a wide
   window has to shrink to fit the display; a manual resize establishes a new height. AppKit stays on the main queue. */
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
  NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
  static NSSize lastSize;static CGFloat preferredHeight;
  NSRect oldFrame=window.frame;NSSize current=window.contentView.bounds.size;
  if(preferredHeight<=0||fabs(current.width-lastSize.width)>1||fabs(current.height-lastSize.height)>1)preferredHeight=current.height;
  NSRect visible=screen.visibleFrame;
  NSRect content=[window contentRectForFrameRect:visible];
  CGFloat h=fmin(preferredHeight,fmin(content.size.height,content.size.width/ratio));
  if(h<=0)return;
  NSRect frame=[window frameRectForContentRect:NSMakeRect(0,0,round(h*ratio),round(h))];
  frame.origin=NSMakePoint(NSMidX(oldFrame)-frame.size.width/2,NSMidY(oldFrame)-frame.size.height/2);
  frame.origin.x=fmax(NSMinX(visible),fmin(frame.origin.x,NSMaxX(visible)-frame.size.width));
  frame.origin.y=fmax(NSMinY(visible),fmin(frame.origin.y,NSMaxY(visible)-frame.size.height));
  [window setFrame:frame display:YES];
  lastSize=window.contentView.bounds.size;
  front_sync_drawable();
 });
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
@end
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);if(window.styleMask&NSWindowStyleMaskFullScreen)[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_LM3)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();
 CGSize px=displayResolution>=0?CGSizeMake(displaySizes[displayResolution][0],displaySizes[displayResolution][1]):CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1)return;
 CGRect frame=v.bounds;
 const char *stretch=getenv("TOTK_STRETCH");
 if(displayResolution>=0&&(!stretch||strcmp(stretch,"1"))){CGFloat aspect=runtime_aspect_now();if(aspect<=0)aspect=px.width/px.height;CGFloat height=fmin(frame.size.height,frame.size.width/aspect);CGSize size=CGSizeMake(height*aspect,height);frame=CGRectMake((frame.size.width-size.width)/2,(frame.size.height-size.height)/2,size.width,size.height);}
 [CATransaction begin];[CATransaction setDisableActions:YES];metalLayer.frame=frame;metalLayer.contentsScale=s;[CATransaction commit];
 if(CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.drawableSize=px;
 fprintf(stderr,"[totk-display] drawable %.0fx%.0f (%s; window %.0fx%.0f points, backing %.0f)\n",px.width,px.height,displayResolution<0?"automatic":"fixed",v.bounds.size.width,v.bounds.size.height,s);
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate,NSApplicationDelegate>
@end
@implementation TOTKWindowDelegate
-(void)applicationDidBecomeActive:(NSNotification *)n{(void)n;display_presentation();}
-(void)applicationDidResignActive:(NSNotification *)n{(void)n;display_presentation();}
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_ORI)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();
 CGSize px=displayResolution>=0?CGSizeMake(displaySizes[displayResolution][0],displaySizes[displayResolution][1]):CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1)return;
 CGRect frame=v.bounds;
 const char *stretch=getenv("TOTK_STRETCH");
 if(displayResolution>=0&&(!stretch||strcmp(stretch,"1"))){CGFloat aspect=runtime_aspect_now();if(aspect<=0)aspect=px.width/px.height;CGFloat height=fmin(frame.size.height,frame.size.width/aspect);CGSize size=CGSizeMake(height*aspect,height);frame=CGRectMake((frame.size.width-size.width)/2,(frame.size.height-size.height)/2,size.width,size.height);}
 [CATransaction begin];[CATransaction setDisableActions:YES];metalLayer.frame=frame;metalLayer.contentsScale=s;[CATransaction commit];
 if(CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.drawableSize=px;
 fprintf(stderr,"[totk-display] drawable %.0fx%.0f (%s; window %.0fx%.0f points, backing %.0f)\n",px.width,px.height,displayResolution<0?"automatic":"fixed",v.bounds.size.width,v.bounds.size.height,s);
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate,NSApplicationDelegate>
@end
@implementation TOTKWindowDelegate
-(void)applicationDidBecomeActive:(NSNotification *)n{(void)n;display_presentation();}
-(void)applicationDidResignActive:(NSNotification *)n{(void)n;display_presentation();}
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_TOMODACHI)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
}
void runtime_front_refresh_drawable(void){dispatch_async(dispatch_get_main_queue(), ^{front_sync_drawable();});}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
@end
static int front_storage_busy(void) {
 extern int runtime_title_exit_busy(void) __attribute__((weak_import));
 return runtime_fs_save_busy()||(runtime_title_exit_busy&&runtime_title_exit_busy());
}
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);text_focus_restore();runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();extern void runtime_title_pointer(int,double,double) __attribute__((weak_import));if(runtime_title_pointer)runtime_title_pointer(3,0,0);runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_UNICORN)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
@end
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_WONDER)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_view(px.width,px.height);
 front_sr_view();
}
/* BotW, the settings panel's aspect ratio: the window takes the selected camera ratio. Keep the chosen height across toggles, even when a wide
   window has to shrink to fit the display; a manual resize establishes a new height. AppKit stays on the main queue. */
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
  NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
  static NSSize lastSize;static CGFloat preferredHeight;
  NSRect oldFrame=window.frame;NSSize current=window.contentView.bounds.size;
  if(preferredHeight<=0||fabs(current.width-lastSize.width)>1||fabs(current.height-lastSize.height)>1)preferredHeight=current.height;
  NSRect visible=screen.visibleFrame;
  NSRect content=[window contentRectForFrameRect:visible];
  CGFloat h=fmin(preferredHeight,fmin(content.size.height,content.size.width/ratio));
  if(h<=0)return;
  NSRect frame=[window frameRectForContentRect:NSMakeRect(0,0,round(h*ratio),round(h))];
  frame.origin=NSMakePoint(NSMidX(oldFrame)-frame.size.width/2,NSMidY(oldFrame)-frame.size.height/2);
  frame.origin.x=fmax(NSMinX(visible),fmin(frame.origin.x,NSMaxX(visible)-frame.size.width));
  frame.origin.y=fmax(NSMinY(visible),fmin(frame.origin.y,NSMaxY(visible)-frame.size.height));
  [window setFrame:frame display:YES];
  lastSize=window.contentView.bounds.size;
  front_sync_drawable();
 });
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
@end
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);if(window.styleMask&NSWindowStyleMaskFullScreen)[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");front_sr_window();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_sr_window();}
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
#elif defined(GAME_XC3)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_view(px.width,px.height);
 front_sr_view();
}
/* BotW, the settings panel's aspect ratio: the window takes the selected camera ratio. Keep the chosen height across toggles, even when a wide
   window has to shrink to fit the display; a manual resize establishes a new height. AppKit stays on the main queue. */
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
  NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
  static NSSize lastSize;static CGFloat preferredHeight;
  NSRect oldFrame=window.frame;NSSize current=window.contentView.bounds.size;
  if(preferredHeight<=0||fabs(current.width-lastSize.width)>1||fabs(current.height-lastSize.height)>1)preferredHeight=current.height;
  NSRect visible=screen.visibleFrame;
  NSRect content=[window contentRectForFrameRect:visible];
  CGFloat h=fmin(preferredHeight,fmin(content.size.height,content.size.width/ratio));
  if(h<=0)return;
  NSRect frame=[window frameRectForContentRect:NSMakeRect(0,0,round(h*ratio),round(h))];
  frame.origin=NSMakePoint(NSMidX(oldFrame)-frame.size.width/2,NSMidY(oldFrame)-frame.size.height/2);
  frame.origin.x=fmax(NSMinX(visible),fmin(frame.origin.x,NSMaxX(visible)-frame.size.width));
  frame.origin.y=fmax(NSMinY(visible),fmin(frame.origin.y,NSMaxY(visible)-frame.size.height));
  [window setFrame:frame display:YES];
  lastSize=window.contentView.bounds.size;
  front_sync_drawable();
 });
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
#elif defined(GAME_PSV)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[psv] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
}
@interface PSVWindowDelegate:NSObject<NSWindowDelegate>
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_view(px.width,px.height);
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
#elif defined(GAME_ALC)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_view(px.width,px.height);
 front_sr_view();
}
/* BotW, the settings panel's aspect ratio: the window takes the selected camera ratio. Keep the chosen height across toggles, even when a wide
   window has to shrink to fit the display; a manual resize establishes a new height. AppKit stays on the main queue. */
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
  NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
  static NSSize lastSize;static CGFloat preferredHeight;
  NSRect oldFrame=window.frame;NSSize current=window.contentView.bounds.size;
  if(preferredHeight<=0||fabs(current.width-lastSize.width)>1||fabs(current.height-lastSize.height)>1)preferredHeight=current.height;
  NSRect visible=screen.visibleFrame;
  NSRect content=[window contentRectForFrameRect:visible];
  CGFloat h=fmin(preferredHeight,fmin(content.size.height,content.size.width/ratio));
  if(h<=0)return;
  NSRect frame=[window frameRectForContentRect:NSMakeRect(0,0,round(h*ratio),round(h))];
  frame.origin=NSMakePoint(NSMidX(oldFrame)-frame.size.width/2,NSMidY(oldFrame)-frame.size.height/2);
  frame.origin.x=fmax(NSMinX(visible),fmin(frame.origin.x,NSMaxX(visible)-frame.size.width));
  frame.origin.y=fmax(NSMinY(visible),fmin(frame.origin.y,NSMaxY(visible)-frame.size.height));
  [window setFrame:frame display:YES];
  lastSize=window.contentView.bounds.size;
  front_sync_drawable();
 });
#elif defined(GAME_XCX)
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1;
 double w=round(v.bounds.size.width*s),h=round(v.bounds.size.height*s);xcx_drawable_size(&w,&h);CGSize px=CGSizeMake(w,h);
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
 NSScreen *screen=window.screen?:NSScreen.mainScreen;
 CGDirectDisplayID display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
 CGDisplayModeRef mode=display?CGDisplayCopyDisplayMode(display):NULL;
 double rate=mode?CGDisplayModeGetRefreshRate(mode):0;if(mode)CGDisplayModeRelease(mode);
 int hz=rate>0?(int)lround(rate):(int)screen.maximumFramesPerSecond;
 if(atomic_exchange(&frontDisplayHz,hz)!=hz)fprintf(stderr,"[odyssey-display] window screen %u: %d Hz\n",display,hz);
 if(displayLink&&display)CVDisplayLinkSetCurrentCGDisplay(displayLink,display);
#endif
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
#if defined(GAME_ACNH)
 if(px.width<1||px.height<1)return;
 runtime_aspect_view(px.width,px.height);   /* 自适应窗口分辨率: the camera may take the window's shape (aspect_patch.h) */
 if(CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
 settings_window_res_view();   /* 自适应窗口分辨率: the canvas follows (settings_game.h), as the Zelda games' */
}
/* The settings panel's 画面比例 (as Tears of the Kingdom's, games/totk/runtime/frontend.m): the window takes the ratio, so the
   picture (stretched over the window while a ratio is set) keeps its proportions. The chosen height is kept across picks,
   even when a wide window has to shrink to fit the screen; a manual resize sets a new height. Full screen stays. */
/* input.c test command "window <w> <h>": the window's content at w x h pixels, as a drag would leave it (the drawable,
   front_sync_drawable and 自适应窗口分辨率 follow); not in full screen. */
void runtime_front_resize_px(unsigned w,unsigned h){
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen)||w<64||h<64)return;
  CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1;NSRect old=window.frame;
  NSRect f=[window frameRectForContentRect:NSMakeRect(0,0,w/s,h/s)];
  f.origin=NSMakePoint(NSMinX(old),NSMaxY(old)-f.size.height);
  [window setFrame:f display:YES];
  fprintf(stderr,"[acnh] test: window content %ux%u pixels\n",w,h);
 });
}
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
  NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
  static NSSize lastSize;static CGFloat preferredHeight;
  NSRect oldFrame=window.frame;NSSize current=window.contentView.bounds.size;
  if(preferredHeight<=0||fabs(current.width-lastSize.width)>1||fabs(current.height-lastSize.height)>1)preferredHeight=current.height;
  NSRect visible=screen.visibleFrame,content=[window contentRectForFrameRect:visible];
  CGFloat h=fmin(preferredHeight,fmin(content.size.height,content.size.width/ratio));
  if(h<=0)return;
  NSRect frame=[window frameRectForContentRect:NSMakeRect(0,0,round(h*ratio),round(h))];
  frame.origin=NSMakePoint(NSMidX(oldFrame)-frame.size.width/2,NSMidY(oldFrame)-frame.size.height/2);
  frame.origin.x=fmax(NSMinX(visible),fmin(frame.origin.x,NSMaxX(visible)-frame.size.width));
  frame.origin.y=fmax(NSMinY(visible),fmin(frame.origin.y,NSMaxY(visible)-frame.size.height));
  [window setFrame:frame display:YES];
  lastSize=window.contentView.bounds.size;
  fprintf(stderr,"[acnh] window for ratio %.4f: content %.0fx%.0f points (screen visible %.0fx%.0f, scale %.0f)\n",ratio,lastSize.width,lastSize.height,visible.size.width,visible.size.height,window.backingScaleFactor);
  front_sync_drawable();
 });
#elif defined(GAME_KIRBY)
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);
#else
 CGSize native=front_native_resolution();output_resolution_pixels(front_output_resolution(),native.width,native.height,&px.width,&px.height);
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_view(px.width,px.height);

}
/* BotW, the settings panel's aspect ratio: the window takes the selected camera ratio. Keep the chosen height across toggles, even when a wide
   window has to shrink to fit the display; a manual resize establishes a new height. AppKit stays on the main queue. */
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
  NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
  static NSSize lastSize;static CGFloat preferredHeight;
  NSRect oldFrame=window.frame;NSSize current=window.contentView.bounds.size;
  if(preferredHeight<=0||fabs(current.width-lastSize.width)>1||fabs(current.height-lastSize.height)>1)preferredHeight=current.height;
  NSRect visible=screen.visibleFrame;
  NSRect content=[window contentRectForFrameRect:visible];
  CGFloat h=fmin(preferredHeight,fmin(content.size.height,content.size.width/ratio));
  if(h<=0)return;
  NSRect frame=[window frameRectForContentRect:NSMakeRect(0,0,round(h*ratio),round(h))];
  frame.origin=NSMakePoint(NSMidX(oldFrame)-frame.size.width/2,NSMidY(oldFrame)-frame.size.height/2);
  frame.origin.x=fmax(NSMinX(visible),fmin(frame.origin.x,NSMaxX(visible)-frame.size.width));
  frame.origin.y=fmax(NSMinY(visible),fmin(frame.origin.y,NSMaxY(visible)-frame.size.height));
  [window setFrame:frame display:YES];
  lastSize=window.contentView.bounds.size;
  front_sync_drawable();
 });
#endif
#endif
}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
#endif
@end
#if defined(GAME_OT0)
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);[(TOTKInputView *)window.contentView restartCursorTimer];runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);[(TOTKInputView *)window.contentView stopCursorTimer];runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_XC3)
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);if(window.styleMask&NSWindowStyleMaskFullScreen)[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");front_sr_window();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_sr_window();}
#elif defined(GAME_PSV)
@implementation PSVWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);[(PSVInputView *)window.contentView restartCursorTimer];runtime_oe_push_message(15);fprintf(stderr,"[psv] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);[(PSVInputView *)window.contentView stopCursorTimer];runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[psv] window lost focus\n");}
#elif defined(GAME_PLA)
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);if(!assume_focus())runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();if(!assume_focus())runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);if(window.styleMask&NSWindowStyleMaskFullScreen)[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#else
@implementation TOTKWindowDelegate
#if defined(GAME_BY3) || defined(GAME_DREAD)
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_ALC)
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);if(window.styleMask&NSWindowStyleMaskFullScreen)[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");front_sr_window();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_sr_window();}
#elif defined(GAME_EOW)
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#elif defined(GAME_XCX)
-(BOOL)windowShouldClose:(NSWindow *)sender{
 if(runtime_exit_request_close())return YES;
 /* Keep the window alive and retry on the UI queue once the guard can leave. */
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,100000000),dispatch_get_main_queue(),^{[sender performClose:nil];});
 return NO;
}
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");}
#else
#if defined(GAME_ACNH)
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");front_update_awake();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_update_awake();}
-(void)windowDidMiniaturize:(NSNotification *)n{(void)n;front_update_awake();}
-(void)windowDidDeminiaturize:(NSNotification *)n{(void)n;front_update_awake();}
#elif defined(GAME_KIRBY)
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;atomic_store(&focused,1);runtime_oe_push_message(15);fprintf(stderr,"[totk] window gained focus\n");front_update_awake();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;atomic_store(&focused,0);runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_update_awake();}
-(void)windowDidMiniaturize:(NSNotification *)n{(void)n;front_update_awake();}
-(void)windowDidDeminiaturize:(NSNotification *)n{(void)n;front_update_awake();}
#else
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);if(window.styleMask&NSWindowStyleMaskFullScreen)[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");front_update_awake();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_input_clear();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_update_awake();}
#endif
#endif
#endif
#endif
/* The process ends with the window. Save writes go straight to the files (runtime/fs_host.c), so a close in the middle of a
   save waits (up to 15 s, the window already gone) until the game has written and committed it (runtime_fs_save_busy). */
#if defined(GAME_MVDK)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_LM3)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");runtime_cloud_save_quit();mng_window_closed("the window closed: %s",closeWhy);}
#else
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
#endif
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_TOMODACHI)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 if(!front_storage_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_WONDER)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
 if(totk_sr_closing)totk_sr_closing();
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 runtime_triggers_release();   /* _exit skips atexit; a save can also keep the game running a while without its window */
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_XC3)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
 if(totk_sr_closing)totk_sr_closing();
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 runtime_triggers_release();   /* _exit skips atexit; a save can also keep the game running a while without its window */
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_PSV)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 if(!runtime_fs_save_busy()){fprintf(stderr,"[psv] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[psv] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_SSBU)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#elif defined(GAME_TMNT)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");runtime_cloud_save_quit();mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
#elif defined(GAME_ALC)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
 if(totk_sr_closing)totk_sr_closing();
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 runtime_triggers_release();   /* _exit skips atexit; a save can also keep the game running a while without its window */
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
#elif defined(GAME_EOW)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
#else
#if defined(GAME_ACNH)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
#elif defined(GAME_KIRBY)
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;
#else
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
#endif
 window_closing=1;front_update_awake();
#if defined(GAME_ACNH)
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");runtime_cloud_save_quit();mng_window_closed("the window closed: %s",closeWhy);}
#elif defined(GAME_KIRBY)
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
#else
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 runtime_triggers_release();   /* _exit skips atexit; a save can also keep the game running a while without its window */
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");mng_window_closed("the window closed: %s",closeWhy);}
#endif
#endif
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
#endif
#endif
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
  uint64_t t0=runtime_now_ns();while(runtime_fs_save_busy()&&runtime_now_ns()-t0<15000000000ull)usleep(20000);
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);runtime_cloud_save_quit();mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#else
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#endif
#elif defined(GAME_TOMODACHI)
  uint64_t t0=runtime_now_ns();while(front_storage_busy()&&runtime_now_ns()-t0<15000000000ull)usleep(20000);
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",front_storage_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#else
  uint64_t t0=runtime_now_ns();while(runtime_fs_save_busy()&&runtime_now_ns()-t0<15000000000ull)usleep(20000);
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_XC3)
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#elif defined(GAME_PSV)
  fprintf(stderr,"[psv] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#elif defined(GAME_TMNT)
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);runtime_cloud_save_quit();mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#else
#if defined(GAME_ACNH)
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);runtime_cloud_save_quit();mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#else
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
#endif
#endif
#endif
#endif
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
-(void)screenParametersChanged:(NSNotification *)n{(void)n;front_sync_drawable();}
-(void)windowDidChangeScreen:(NSNotification *)n{(void)n;front_sync_drawable();}
#endif
#endif
#endif
#endif
-(void)windowDidResize:(NSNotification *)n{(void)n;front_sync_drawable();}
#if defined(GAME_MVDK)
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];}
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#elif defined(GAME_LM3) || defined(GAME_ORI)
-(void)windowDidChangeScreen:(NSNotification *)n{(void)n;if(displayBorderless)display_apply_mode();front_sync_drawable();}
-(void)windowWillEnterFullScreen:(NSNotification *)n{(void)n;displayTransition=YES;displayMode=TOTK_FULLSCREEN;display_save();}
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;displayTransition=NO;display_apply_mode();front_sync_drawable();}
-(void)windowWillExitFullScreen:(NSNotification *)n{(void)n;displayTransition=YES;if(displayMode==TOTK_FULLSCREEN){displayMode=TOTK_WINDOWED;display_save();}}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;displayTransition=NO;display_apply_mode();front_sync_drawable();}
-(void)windowDidFailToEnterFullScreen:(NSWindow *)w{(void)w;displayTransition=NO;displayMode=TOTK_WINDOWED;display_save();display_apply_mode();}
-(void)windowDidFailToExitFullScreen:(NSWindow *)w{(void)w;displayTransition=NO;displayMode=TOTK_FULLSCREEN;display_save();}
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#elif defined(GAME_WONDER)
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];front_sr_view();}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_sr_view();}
-(void)windowDidChangeScreen:(NSNotification *)n{(void)n;front_sr_view();}
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#elif defined(GAME_XC3)
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];front_sr_view();}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_sr_view();}
-(void)windowDidChangeScreen:(NSNotification *)n{(void)n;front_sr_view();}
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#elif defined(GAME_PSV)
/* Whether any part of the window can be seen (2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];}
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_ALC)
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];front_sr_view();}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_sr_view();}
-(void)windowDidChangeScreen:(NSNotification *)n{(void)n;front_sr_view();}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];}
#endif
#endif
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
#endif
#endif
static _Atomic int windowVisible=-1;   /* -1 not known yet; read by the present path's stall lines (runtime_front_window_visible) */
static void note_occlusion(const char *when){int v=(window.occlusionState&NSWindowOcclusionStateVisible)!=0;atomic_store(&windowVisible,v);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());}
#elif defined(GAME_WONDER)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());
 front_sr_window();}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());}
#elif defined(GAME_XC3)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());
 front_sr_window();}
#elif defined(GAME_PSV)
 fprintf(stderr,"[psv] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());}
#elif defined(GAME_ALC)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());
 front_sr_window();}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());front_update_awake();}
#else
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());
 front_update_awake();}
#endif
#endif
#endif
#endif
-(void)windowDidChangeOcclusionState:(NSNotification *)n{(void)n;note_occlusion("");}
-(void)windowDidChangeBackingProperties:(NSNotification *)n{(void)n;front_sync_drawable();}
@end
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static TOTKWindowDelegate *windowDelegate;
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
/* Use the window-close path, not terminate:, so Command-Q also waits for active saves. */
static void front_install_menu(void){
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];
 NSMenuItem *appItem=[NSMenuItem new];appItem.submenu=appMenu;[menu addItem:appItem];
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 " GAME_NAME,"Quit " GAME_NAME)) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];front_menubar_fps_add(menu);NSApp.mainMenu=menu;
}
#elif defined(GAME_LM3)
static TOTKWindowDelegate *windowDelegate;
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
/* Cheats menu (runtime/cheats.c): one item per cheat baked into the app, rebuilt each time the menu opens. Code patches
   take effect at the next launch, so their items say so until then; refused cheats are listed, disabled, with the reason. */
@interface TOTKCheatMenu:NSObject<NSMenuDelegate>
@end
static NSString *cheat_title(int i){
 int st=runtime_cheats_state(i);const char *why=runtime_cheats_problem(i);
 NSString *title=@(runtime_cheats_name(i))?:@"?";
 if(st&CHEAT_REFUSED)return [title stringByAppendingFormat:@(TOTK_UI("（不支持：%s）"," (not supported: %s)")),why];
 if(why[0])return [title stringByAppendingFormat:@" (%s)",why];   // e.g. a code patch that conflicts with another
 if((st&CHEAT_AT_LAUNCH)&&!!(st&CHEAT_ON)!=!!(st&CHEAT_APPLIED))return [title stringByAppendingString:@(st&CHEAT_ON?TOTK_UI("（重启后生效）"," (applies after restart)"):TOTK_UI("（重启后关闭）"," (turns off after restart)"))];
 return title;
}
/* Code cheats switched since this launch: they apply (or turn off) only when the game starts again. */
static int cheats_pending(void){int k=0;for(int i=0;i<runtime_cheats_count();i++){int st=runtime_cheats_state(i);if((st&CHEAT_AT_LAUNCH)&&!(st&CHEAT_REFUSED)&&!!(st&CHEAT_ON)!=!!(st&CHEAT_APPLIED))k++;}return k;}
static NSString *cheats_pending_note(int k){return k==1?@(TOTK_UI("重启游戏以应用 1 项作弊码更改","Restart the game to apply 1 cheat change")):[NSString stringWithFormat:@(TOTK_UI("重启游戏以应用 %d 项作弊码更改","Restart the game to apply %d cheat changes")),k];}
static int cheats_any_on(void){for(int i=0;i<runtime_cheats_count();i++)if(runtime_cheats_state(i)&CHEAT_ON)return 1;return 0;}
static void cheats_all_off(void){for(int i=0;i<runtime_cheats_count();i++)if(runtime_cheats_state(i)&CHEAT_ON)runtime_cheats_set(i,0);}
@implementation TOTKCheatMenu
-(void)menuNeedsUpdate:(NSMenu *)menu{
 [menu removeAllItems];int n=runtime_cheats_count();
 if(!n){NSMenuItem *none=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("此 App 未内置作弊码","No cheats are built into this app")) action:nil keyEquivalent:@""];none.enabled=NO;[menu addItem:none];return;}
 for(int i=0;i<n;i++){
  int st=runtime_cheats_state(i);
  NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:cheat_title(i) action:(st&CHEAT_REFUSED)?nil:@selector(toggle:) keyEquivalent:@""];
  item.target=self;item.tag=i;item.state=(st&CHEAT_ON)?NSControlStateValueOn:NSControlStateValueOff;item.enabled=!(st&CHEAT_REFUSED);[menu addItem:item];
 }
 [menu addItem:NSMenuItem.separatorItem];
 int k=cheats_pending();
 if(k){NSMenuItem *note=[[NSMenuItem alloc] initWithTitle:cheats_pending_note(k) action:nil keyEquivalent:@""];note.enabled=NO;[menu addItem:note];}
 NSMenuItem *off=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("关闭全部作弊码","Turn Off All Cheats")) action:@selector(allOff:) keyEquivalent:@""];
 off.target=self;off.enabled=cheats_any_on();[menu addItem:off];
}
-(void)allOff:(NSMenuItem *)item{(void)item;cheats_all_off();}
-(void)toggle:(NSMenuItem *)item{runtime_cheats_set((int)item.tag,!(runtime_cheats_state((int)item.tag)&CHEAT_ON));}
@end
static TOTKCheatMenu *cheatMenu;
/* Cheat panel (key 5): the same cheats as the menu over the game picture. While it is open the keyboard drives it
   (Up/Down select, Space/Return toggle, 5/Esc close) instead of the game, which keeps running; rows can be clicked. */
/* TOTKFlippedView: settings_panel.h's. */
@interface TOTKCheatPanel:NSView
@property(strong) NSTextField *title,*hint,*note;
@property(strong) NSScrollView *scroll;
@property(strong) TOTKFlippedView *list;
@property(strong) NSMutableArray<NSButton *> *rows;
@property NSInteger selected;
@end
@implementation TOTKCheatPanel
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){
 self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.05 alpha:0.92].CGColor;self.layer.cornerRadius=12;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:0.2].CGColor;
 self.title=[NSTextField labelWithString:@(TOTK_UI("作弊码","Cheats"))];self.title.font=[NSFont systemFontOfSize:15 weight:NSFontWeightSemibold];self.title.textColor=NSColor.whiteColor;[self addSubview:self.title];
 self.hint=[NSTextField labelWithString:@(TOTK_UI("↑↓ / 方向键 选择 · 空格 / A 切换 · 5 / Esc / B / L3+R3 关闭 · 修改代码的作弊码重启游戏后生效","↑↓ or D-pad select · Space or A toggles · 5, Esc, B or L3+R3 closes · code cheats apply when the game restarts"))];
 self.hint.font=[NSFont systemFontOfSize:11];self.hint.textColor=[NSColor colorWithCalibratedWhite:0.7 alpha:1];self.hint.lineBreakMode=NSLineBreakByTruncatingTail;[self addSubview:self.hint];
 self.note=[NSTextField labelWithString:@""];self.note.font=[NSFont systemFontOfSize:12 weight:NSFontWeightMedium];self.note.textColor=[NSColor colorWithCalibratedRed:1 green:0.85 blue:0.3 alpha:1];self.note.hidden=YES;[self addSubview:self.note];
 self.list=[[TOTKFlippedView alloc] initWithFrame:NSZeroRect];
 self.scroll=[[NSScrollView alloc] initWithFrame:NSZeroRect];self.scroll.drawsBackground=NO;self.scroll.hasVerticalScroller=YES;self.scroll.autohidesScrollers=YES;self.scroll.documentView=self.list;[self addSubview:self.scroll];
 self.rows=[NSMutableArray new];}return self;}
-(void)reload{
 for(NSView *v in self.rows)[v removeFromSuperview];[self.rows removeAllObjects];
 int n=runtime_cheats_count();
 for(int i=0;i<n;i++){
  int st=runtime_cheats_state(i);
  NSButton *b=[NSButton checkboxWithTitle:@"" target:self action:@selector(clicked:)];
  b.attributedTitle=[[NSAttributedString alloc] initWithString:cheat_title(i) attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:13],NSForegroundColorAttributeName:(st&CHEAT_REFUSED)?[NSColor colorWithCalibratedWhite:0.5 alpha:1]:NSColor.whiteColor}];
  b.tag=i;b.state=(st&CHEAT_ON)?NSControlStateValueOn:NSControlStateValueOff;b.enabled=!(st&CHEAT_REFUSED);b.refusesFirstResponder=YES;
  b.wantsLayer=YES;b.layer.cornerRadius=5;[self.list addSubview:b];[self.rows addObject:b];
 }
 if(n){   // the last row: turn every cheat off (code cheats then at the next launch)
  NSButton *off=[NSButton buttonWithTitle:@"" target:self action:@selector(allOff:)];off.bordered=NO;off.alignment=NSTextAlignmentLeft;off.tag=n;off.refusesFirstResponder=YES;
  off.attributedTitle=[[NSAttributedString alloc] initWithString:@(TOTK_UI("  关闭全部作弊码","  Turn off all cheats")) attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold],NSForegroundColorAttributeName:cheats_any_on()?[NSColor colorWithCalibratedRed:1 green:0.55 blue:0.5 alpha:1]:[NSColor colorWithCalibratedWhite:0.5 alpha:1]}];
  off.wantsLayer=YES;off.layer.cornerRadius=5;[self.list addSubview:off];[self.rows addObject:off];
 }
 int k=cheats_pending();self.note.stringValue=k?cheats_pending_note(k):@"";self.note.hidden=!k;
 if(!n){NSButton *none=[NSButton buttonWithTitle:@"" target:nil action:nil];none.bordered=NO;none.enabled=NO;none.attributedTitle=[[NSAttributedString alloc] initWithString:@(TOTK_UI("此 App 未内置作弊码","No cheats are built into this app")) attributes:@{NSForegroundColorAttributeName:NSColor.whiteColor}];[self.list addSubview:none];[self.rows addObject:none];}
 if(self.selected>=(NSInteger)self.rows.count)self.selected=(NSInteger)self.rows.count-1;if(self.selected<0)self.selected=0;
 [self position];[self highlight];
}
-(void)highlight{for(NSUInteger i=0;i<self.rows.count;i++)self.rows[i].layer.backgroundColor=(NSInteger)i==self.selected?[NSColor colorWithCalibratedWhite:1 alpha:0.14].CGColor:NSColor.clearColor.CGColor;
 if(self.selected<(NSInteger)self.rows.count)[self.list scrollRectToVisible:self.rows[(NSUInteger)self.selected].frame];}
-(void)position{if(!self.superview)return;NSSize sv=self.superview.bounds.size;CGFloat noteH=self.note.hidden?0:20,rowH=26,w=MIN(600,MAX(300,sv.width-40)),listH=rowH*self.rows.count+8,h=MIN(listH+76+noteH,MAX(160,sv.height-60));
 NSRect f=NSMakeRect(floor((sv.width-w)/2),floor((sv.height-h)/2),w,h);if(!NSEqualRects(self.frame,f))self.frame=f;
 self.title.frame=NSMakeRect(16,h-34,w-32,20);self.hint.frame=NSMakeRect(16,10,w-32,16);self.note.frame=NSMakeRect(16,30,w-32,16);self.scroll.frame=NSMakeRect(8,34+noteH,w-16,h-74-noteH);
 CGFloat lw=self.scroll.contentSize.width;self.list.frame=NSMakeRect(0,0,lw,listH);
 for(NSUInteger i=0;i<self.rows.count;i++)self.rows[i].frame=NSMakeRect(6,4+rowH*i,lw-12,rowH-2);}
-(void)layout{[super layout];[self position];}
-(void)move:(int)d{NSInteger n=(NSInteger)self.rows.count;if(!n)return;self.selected=(self.selected+d+n)%n;[self highlight];}
-(void)set:(NSInteger)i on:(int)on{if(i<0||i>=runtime_cheats_count())return;runtime_cheats_set((int)i,on);[self reload];}
-(void)allOff:(NSButton *)b{(void)b;cheats_all_off();[self reload];}
-(void)toggleSelected{NSInteger i=self.selected;if(i==runtime_cheats_count()&&i>0){[self allOff:nil];return;}if(i<runtime_cheats_count()&&!(runtime_cheats_state((int)i)&CHEAT_REFUSED))[self set:i on:!(runtime_cheats_state((int)i)&CHEAT_ON)];}
-(void)clicked:(NSButton *)b{self.selected=b.tag;[self set:b.tag on:b.state==NSControlStateValueOn];}
@end
static void cheat_panel_toggle(void){
 TOTKCheatPanel *p=(TOTKCheatPanel *)cheatPanel;if(!p)return;
 if(p.hidden){[p reload];p.hidden=NO;runtime_input_clear();}   // keys held when it opens must not stay pressed in the game
 else p.hidden=YES;
}
/* Controllers, while the panel is open (key 5 or the Cheats menu opens it; L3+R3 is the settings panel's): D-pad or left
   stick select, A toggles, B closes. While it is open the game gets no controller input (runtime/gamepad.m). */
enum { PAD_A = 1, PAD_B = 2, PAD_L3 = 16, PAD_R3 = 32, PAD_UP = 1 << 13, PAD_DOWN = 1 << 15, PAD_STICK_UP = 1 << 16, PAD_STICK_DOWN = 1 << 17 };
static int cheat_panel_pad(uint64_t held, uint64_t pressed){(void)held;
 TOTKCheatPanel *p=(TOTKCheatPanel *)cheatPanel;if(!p||!runtime_cheats_count())return 0;   /* LM3: no panel without cheats */
 if(p.hidden)return 0;
 if(pressed&(PAD_UP|PAD_STICK_UP))[p move:-1];
 if(pressed&(PAD_DOWN|PAD_STICK_DOWN))[p move:1];
 if(pressed&PAD_A)[p toggleSelected];
 if(pressed&PAD_B)p.hidden=YES;   // returning 1 keeps this B from the game; it stays hidden until released
 return 1;
}
static int cheat_panel_key(NSEvent *e){
 if(e.keyCode==23&&runtime_cheats_count()){if(!e.isARepeat)cheat_panel_toggle();return 1;}   // key 5 (key 4 is the ultrawide view)
 TOTKCheatPanel *p=(TOTKCheatPanel *)cheatPanel;if(!p||p.hidden)return 0;
 switch(e.keyCode){
 case 126:[p move:-1];break;                    // up
 case 125:[p move:1];break;                     // down
 case 49:case 36:case 76:if(!e.isARepeat)[p toggleSelected];break;   // space, return, enter
 case 53:p.hidden=YES;break;                    // esc
 default:break;                                 // every other key stays away from the game while the panel is open
 }
 return 1;
}
/* Command-, opens and closes the settings panel, as key 1 does. */
@interface TOTKSettingsMenuTarget:NSObject
@end
@implementation TOTKSettingsMenuTarget
-(void)toggleSettings:(id)sender{(void)sender;runtime_settings_toggle();}
@end
static TOTKSettingsMenuTarget *settingsMenuTarget;
/* Use the window-close path, not terminate:, so Command-Q also waits for active saves. */
static void front_install_menu(void){
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];
 NSMenuItem *appItem=[NSMenuItem new];appItem.submenu=appMenu;[menu addItem:appItem];
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 路易吉洋馆 3","Quit Luigi's Mansion 3")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 settingsMenuTarget=[TOTKSettingsMenuTarget new];
 NSMenuItem *settings=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("设置…","Settings…")) action:@selector(toggleSettings:) keyEquivalent:@","];
 settings.keyEquivalentModifierMask=NSEventModifierFlagCommand;settings.target=settingsMenuTarget;
 [appMenu addItem:settings];[appMenu addItem:NSMenuItem.separatorItem];
 [appMenu addItem:quit];
 NSMenu *cheats=[[NSMenu alloc] initWithTitle:@(TOTK_UI("作弊","Cheats"))];cheatMenu=[TOTKCheatMenu new];cheats.delegate=cheatMenu;cheats.autoenablesItems=NO;
 NSMenuItem *cheatsItem=[NSMenuItem new];cheatsItem.submenu=cheats;if(runtime_cheats_count())[menu addItem:cheatsItem];   /* LM3: no menu without cheats */
 NSApp.mainMenu=menu;
}
#elif defined(GAME_ORI)
static TOTKWindowDelegate *windowDelegate;
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
/* Cheats menu (runtime/cheats.c): one item per cheat baked into the app, rebuilt each time the menu opens. Code patches
   take effect at the next launch, so their items say so until then; refused cheats are listed, disabled, with the reason. */
@interface TOTKCheatMenu:NSObject<NSMenuDelegate>
@end
static NSString *cheat_title(int i){
 int st=runtime_cheats_state(i);const char *why=runtime_cheats_problem(i);
 NSString *title=@(runtime_cheats_name(i))?:@"?";
 if(st&CHEAT_REFUSED)return [title stringByAppendingFormat:@(TOTK_UI("（不支持：%s）"," (not supported: %s)")),why];
 if(why[0])return [title stringByAppendingFormat:@" (%s)",why];   // e.g. a code patch that conflicts with another
 if((st&CHEAT_AT_LAUNCH)&&!!(st&CHEAT_ON)!=!!(st&CHEAT_APPLIED))return [title stringByAppendingString:@(st&CHEAT_ON?TOTK_UI("（重启后生效）"," (applies after restart)"):TOTK_UI("（重启后关闭）"," (turns off after restart)"))];
 return title;
}
/* Code cheats switched since this launch: they apply (or turn off) only when the game starts again. */
static int cheats_pending(void){int k=0;for(int i=0;i<runtime_cheats_count();i++){int st=runtime_cheats_state(i);if((st&CHEAT_AT_LAUNCH)&&!(st&CHEAT_REFUSED)&&!!(st&CHEAT_ON)!=!!(st&CHEAT_APPLIED))k++;}return k;}
static NSString *cheats_pending_note(int k){return k==1?@(TOTK_UI("重启游戏以应用 1 项作弊码更改","Restart the game to apply 1 cheat change")):[NSString stringWithFormat:@(TOTK_UI("重启游戏以应用 %d 项作弊码更改","Restart the game to apply %d cheat changes")),k];}
static int cheats_any_on(void){for(int i=0;i<runtime_cheats_count();i++)if(runtime_cheats_state(i)&CHEAT_ON)return 1;return 0;}
static void cheats_all_off(void){for(int i=0;i<runtime_cheats_count();i++)if(runtime_cheats_state(i)&CHEAT_ON)runtime_cheats_set(i,0);}
@implementation TOTKCheatMenu
-(void)menuNeedsUpdate:(NSMenu *)menu{
 [menu removeAllItems];int n=runtime_cheats_count();
 if(!n){NSMenuItem *none=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("此 App 未内置作弊码","No cheats are built into this app")) action:nil keyEquivalent:@""];none.enabled=NO;[menu addItem:none];return;}
 for(int i=0;i<n;i++){
  int st=runtime_cheats_state(i);
  NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:cheat_title(i) action:(st&CHEAT_REFUSED)?nil:@selector(toggle:) keyEquivalent:@""];
  item.target=self;item.tag=i;item.state=(st&CHEAT_ON)?NSControlStateValueOn:NSControlStateValueOff;item.enabled=!(st&CHEAT_REFUSED);[menu addItem:item];
 }
 [menu addItem:NSMenuItem.separatorItem];
 int k=cheats_pending();
 if(k){NSMenuItem *note=[[NSMenuItem alloc] initWithTitle:cheats_pending_note(k) action:nil keyEquivalent:@""];note.enabled=NO;[menu addItem:note];}
 NSMenuItem *off=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("关闭全部作弊码","Turn Off All Cheats")) action:@selector(allOff:) keyEquivalent:@""];
 off.target=self;off.enabled=cheats_any_on();[menu addItem:off];
}
-(void)allOff:(NSMenuItem *)item{(void)item;cheats_all_off();}
-(void)toggle:(NSMenuItem *)item{runtime_cheats_set((int)item.tag,!(runtime_cheats_state((int)item.tag)&CHEAT_ON));}
@end
static TOTKCheatMenu *cheatMenu;
/* Cheat panel (key 5): the same cheats as the menu over the game picture. While it is open the keyboard drives it
   (Up/Down select, Space/Return toggle, 5/Esc close) instead of the game, which keeps running; rows can be clicked. */
@interface TOTKFlippedView:NSView
@end
@implementation TOTKFlippedView
-(BOOL)isFlipped{return YES;}
@end
@interface TOTKCheatPanel:NSView
@property(strong) NSTextField *title,*hint,*note;
@property(strong) NSScrollView *scroll;
@property(strong) TOTKFlippedView *list;
@property(strong) NSMutableArray<NSButton *> *rows;
@property NSInteger selected;
@end
@implementation TOTKCheatPanel
-(instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){
 self.wantsLayer=YES;self.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0.05 alpha:0.92].CGColor;self.layer.cornerRadius=12;self.layer.borderWidth=1;self.layer.borderColor=[NSColor colorWithCalibratedWhite:1 alpha:0.2].CGColor;
 self.title=[NSTextField labelWithString:@(TOTK_UI("作弊码","Cheats"))];self.title.font=[NSFont systemFontOfSize:15 weight:NSFontWeightSemibold];self.title.textColor=NSColor.whiteColor;[self addSubview:self.title];
 self.hint=[NSTextField labelWithString:@(TOTK_UI("↑↓ / 方向键 选择 · 空格 / A 切换 · 5 / Esc / B / L3+R3 关闭 · 修改代码的作弊码重启游戏后生效","↑↓ or D-pad select · Space or A toggles · 5, Esc, B or L3+R3 closes · code cheats apply when the game restarts"))];
 self.hint.font=[NSFont systemFontOfSize:11];self.hint.textColor=[NSColor colorWithCalibratedWhite:0.7 alpha:1];self.hint.lineBreakMode=NSLineBreakByTruncatingTail;[self addSubview:self.hint];
 self.note=[NSTextField labelWithString:@""];self.note.font=[NSFont systemFontOfSize:12 weight:NSFontWeightMedium];self.note.textColor=[NSColor colorWithCalibratedRed:1 green:0.85 blue:0.3 alpha:1];self.note.hidden=YES;[self addSubview:self.note];
 self.list=[[TOTKFlippedView alloc] initWithFrame:NSZeroRect];
 self.scroll=[[NSScrollView alloc] initWithFrame:NSZeroRect];self.scroll.drawsBackground=NO;self.scroll.hasVerticalScroller=YES;self.scroll.autohidesScrollers=YES;self.scroll.documentView=self.list;[self addSubview:self.scroll];
 self.rows=[NSMutableArray new];}return self;}
-(void)reload{
 for(NSView *v in self.rows)[v removeFromSuperview];[self.rows removeAllObjects];
 int n=runtime_cheats_count();
 for(int i=0;i<n;i++){
  int st=runtime_cheats_state(i);
  NSButton *b=[NSButton checkboxWithTitle:@"" target:self action:@selector(clicked:)];
  b.attributedTitle=[[NSAttributedString alloc] initWithString:cheat_title(i) attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:13],NSForegroundColorAttributeName:(st&CHEAT_REFUSED)?[NSColor colorWithCalibratedWhite:0.5 alpha:1]:NSColor.whiteColor}];
  b.tag=i;b.state=(st&CHEAT_ON)?NSControlStateValueOn:NSControlStateValueOff;b.enabled=!(st&CHEAT_REFUSED);b.refusesFirstResponder=YES;
  b.wantsLayer=YES;b.layer.cornerRadius=5;[self.list addSubview:b];[self.rows addObject:b];
 }
 if(n){   // the last row: turn every cheat off (code cheats then at the next launch)
  NSButton *off=[NSButton buttonWithTitle:@"" target:self action:@selector(allOff:)];off.bordered=NO;off.alignment=NSTextAlignmentLeft;off.tag=n;off.refusesFirstResponder=YES;
  off.attributedTitle=[[NSAttributedString alloc] initWithString:@(TOTK_UI("  关闭全部作弊码","  Turn off all cheats")) attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold],NSForegroundColorAttributeName:cheats_any_on()?[NSColor colorWithCalibratedRed:1 green:0.55 blue:0.5 alpha:1]:[NSColor colorWithCalibratedWhite:0.5 alpha:1]}];
  off.wantsLayer=YES;off.layer.cornerRadius=5;[self.list addSubview:off];[self.rows addObject:off];
 }
 int k=cheats_pending();self.note.stringValue=k?cheats_pending_note(k):@"";self.note.hidden=!k;
 if(!n){NSButton *none=[NSButton buttonWithTitle:@"" target:nil action:nil];none.bordered=NO;none.enabled=NO;none.attributedTitle=[[NSAttributedString alloc] initWithString:@(TOTK_UI("此 App 未内置作弊码","No cheats are built into this app")) attributes:@{NSForegroundColorAttributeName:NSColor.whiteColor}];[self.list addSubview:none];[self.rows addObject:none];}
 if(self.selected>=(NSInteger)self.rows.count)self.selected=(NSInteger)self.rows.count-1;if(self.selected<0)self.selected=0;
 [self position];[self highlight];
}
-(void)highlight{for(NSUInteger i=0;i<self.rows.count;i++)self.rows[i].layer.backgroundColor=(NSInteger)i==self.selected?[NSColor colorWithCalibratedWhite:1 alpha:0.14].CGColor:NSColor.clearColor.CGColor;
 if(self.selected<(NSInteger)self.rows.count)[self.list scrollRectToVisible:self.rows[(NSUInteger)self.selected].frame];}
-(void)position{if(!self.superview)return;NSSize sv=self.superview.bounds.size;CGFloat noteH=self.note.hidden?0:20,rowH=26,w=MIN(600,MAX(300,sv.width-40)),listH=rowH*self.rows.count+8,h=MIN(listH+76+noteH,MAX(160,sv.height-60));
 NSRect f=NSMakeRect(floor((sv.width-w)/2),floor((sv.height-h)/2),w,h);if(!NSEqualRects(self.frame,f))self.frame=f;
 self.title.frame=NSMakeRect(16,h-34,w-32,20);self.hint.frame=NSMakeRect(16,10,w-32,16);self.note.frame=NSMakeRect(16,30,w-32,16);self.scroll.frame=NSMakeRect(8,34+noteH,w-16,h-74-noteH);
 CGFloat lw=self.scroll.contentSize.width;self.list.frame=NSMakeRect(0,0,lw,listH);
 for(NSUInteger i=0;i<self.rows.count;i++)self.rows[i].frame=NSMakeRect(6,4+rowH*i,lw-12,rowH-2);}
-(void)layout{[super layout];[self position];}
-(void)move:(int)d{NSInteger n=(NSInteger)self.rows.count;if(!n)return;self.selected=(self.selected+d+n)%n;[self highlight];}
-(void)set:(NSInteger)i on:(int)on{if(i<0||i>=runtime_cheats_count())return;runtime_cheats_set((int)i,on);[self reload];}
-(void)allOff:(NSButton *)b{(void)b;cheats_all_off();[self reload];}
-(void)toggleSelected{NSInteger i=self.selected;if(i==runtime_cheats_count()&&i>0){[self allOff:nil];return;}if(i<runtime_cheats_count()&&!(runtime_cheats_state((int)i)&CHEAT_REFUSED))[self set:i on:!(runtime_cheats_state((int)i)&CHEAT_ON)];}
-(void)clicked:(NSButton *)b{self.selected=b.tag;[self set:b.tag on:b.state==NSControlStateValueOn];}
@end
static void cheat_panel_toggle(void){
 TOTKCheatPanel *p=(TOTKCheatPanel *)cheatPanel;if(!p)return;
 if(p.hidden){[p reload];p.hidden=NO;runtime_input_clear();}   // keys held when it opens must not stay pressed in the game
 else p.hidden=YES;
}
/* Controllers: both sticks pressed together (L3+R3) open and close the panel; D-pad or left stick select, A toggles,
   B closes. While it is open the game gets no controller input (runtime/gamepad.m). */
enum { PAD_A = 1, PAD_B = 2, PAD_L3 = 16, PAD_R3 = 32, PAD_UP = 1 << 13, PAD_DOWN = 1 << 15, PAD_STICK_UP = 1 << 16, PAD_STICK_DOWN = 1 << 17 };
static int cheat_panel_pad(uint64_t held, uint64_t pressed){
 TOTKCheatPanel *p=(TOTKCheatPanel *)cheatPanel;if(!p||!runtime_cheats_count())return 0;   /* LM3: no panel without cheats */
 if((held&(PAD_L3|PAD_R3))==(PAD_L3|PAD_R3)&&(pressed&(PAD_L3|PAD_R3))){cheat_panel_toggle();return 1;}
 if(p.hidden)return 0;
 if(pressed&(PAD_UP|PAD_STICK_UP))[p move:-1];
 if(pressed&(PAD_DOWN|PAD_STICK_DOWN))[p move:1];
 if(pressed&PAD_A)[p toggleSelected];
 if(pressed&PAD_B)p.hidden=YES;   // returning 1 keeps this B from the game; it stays hidden until released
 return 1;
}
static int cheat_panel_key(NSEvent *e){
 if(e.keyCode==23&&runtime_cheats_count()){if(!e.isARepeat)cheat_panel_toggle();return 1;}   // key 5 (key 4 is the ultrawide view)
 TOTKCheatPanel *p=(TOTKCheatPanel *)cheatPanel;if(!p||p.hidden)return 0;
 switch(e.keyCode){
 case 126:[p move:-1];break;                    // up
 case 125:[p move:1];break;                     // down
 case 49:case 36:case 76:if(!e.isARepeat)[p toggleSelected];break;   // space, return, enter
 case 53:p.hidden=YES;break;                    // esc
 default:break;                                 // every other key stays away from the game while the panel is open
 }
 return 1;
}
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
/* Save sync (runtime/cloud_save.m): the folder the saves are copied to, e.g. an iCloud Drive folder shared with the
   iPhone / iPad or another Apple ID. Stored in RUNTIME_SAVE_SYNC_DEFAULTS (TOTK_CLOUD_SAVE_FOLDER, read by runtime/cloud_save.m)
   and used from the next start: the running game already chose its save. A sheet, so the game keeps drawing. */
static NSUserDefaults *syncDefaults(void){static NSUserDefaults *d;static dispatch_once_t once;dispatch_once(&once,^{d=[[NSUserDefaults alloc] initWithSuiteName:@RUNTIME_SAVE_SYNC_DEFAULTS];});return d;}
@interface TOTKCloudMenu:NSObject @property(nonatomic,strong) NSMenuItem *status; @end
@implementation TOTKCloudMenu
-(void)refresh{NSString *f=[syncDefaults() stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"];
 self.status.title=f.length?[NSString stringWithFormat:@(TOTK_UI("同步文件夹：%@","Sync folder: %@")),[f stringByAbbreviatingWithTildeInPath]]:@(TOTK_UI("未选择同步文件夹","No sync folder chosen"));}
-(void)note:(NSString *)text{NSAlert *a=[NSAlert new];a.messageText=text;a.informativeText=@(TOTK_UI("下次启动游戏时生效。","Takes effect the next time the game starts."));[a beginSheetModalForWindow:window completionHandler:nil];}
-(void)choose:(id)sender{(void)sender;
 NSOpenPanel *p=[NSOpenPanel openPanel];p.canChooseFiles=NO;p.canChooseDirectories=YES;p.canCreateDirectories=YES;p.allowsMultipleSelection=NO;
 p.message=@(TOTK_UI("选择每台设备都能看到的文件夹（例如 iCloud 云盘里共享的文件夹）。存档仍保存在本机，只把副本放进这里。","Choose a folder every device can see (e.g. a shared folder in iCloud Drive). Saves stay on this Mac; only a copy goes here."));
 p.prompt=@(TOTK_UI("选择","Choose"));
 NSString *cur=[syncDefaults() stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"];
 NSString *drive=[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Mobile Documents/com~apple~CloudDocs"];
 p.directoryURL=[NSURL fileURLWithPath:cur.length?cur:drive isDirectory:YES];
 [p beginSheetModalForWindow:window completionHandler:^(NSModalResponse r){
  if(r!=NSModalResponseOK||!p.URL)return;
  [syncDefaults() setObject:p.URL.path forKey:@"TOTK_CLOUD_SAVE_FOLDER"];[self refresh];
  dispatch_async(dispatch_get_main_queue(),^{[self note:[NSString stringWithFormat:@(TOTK_UI("存档会同步到 %@","Saves will sync through %@")),[p.URL.path stringByAbbreviatingWithTildeInPath]]];});
 }];}
-(void)stop:(id)sender{(void)sender;[syncDefaults() removeObjectForKey:@"TOTK_CLOUD_SAVE_FOLDER"];[syncDefaults() setBool:YES forKey:@"TOTK_CLOUD_SAVE_ASKED"];[self refresh];
 [self note:@(TOTK_UI("不再使用同步文件夹","The sync folder is no longer used"))];}
-(BOOL)validateMenuItem:(NSMenuItem *)item{return item.action!=@selector(stop:)||[syncDefaults() stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"].length>0;}
@end
static TOTKCloudMenu *cloudMenu;
static void front_menu_cloud_add(NSMenu *appMenu){
 cloudMenu=[TOTKCloudMenu new];
 NSMenu *sub=[[NSMenu alloc] initWithTitle:@(TOTK_UI("存档同步","Save Sync"))];
 cloudMenu.status=[[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];cloudMenu.status.enabled=NO;[sub addItem:cloudMenu.status];
 NSMenuItem *choose=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("选择同步文件夹…","Choose Sync Folder…")) action:@selector(choose:) keyEquivalent:@""];choose.target=cloudMenu;[sub addItem:choose];
 NSMenuItem *stop=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("停止同步","Stop Syncing")) action:@selector(stop:) keyEquivalent:@""];stop.target=cloudMenu;[sub addItem:stop];
 NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:sub.title action:nil keyEquivalent:@""];item.submenu=sub;[appMenu addItem:item];
 [appMenu addItem:[NSMenuItem separatorItem]];[cloudMenu refresh];
}
/* A notice from the game's services (runtime/cloud_save.m: the folder's newer save did not load), as a sheet on the
   game window; the game keeps running behind it. */
void runtime_front_notice(const char *title,const char *detail){
 NSString *t=@(title?title:""),*d=@(detail?detail:"");
 dispatch_async(dispatch_get_main_queue(),^{
  NSAlert *a=[NSAlert new];a.messageText=t;a.informativeText=d;[a addButtonWithTitle:@(TOTK_UI("好","OK"))];
  if(window&&window.visible)[a beginSheetModalForWindow:window completionHandler:nil];else [a runModal];
 });
}
#endif
/* Use the window-close path, not terminate:, so Command-Q also waits for active saves. */
static void front_install_menu(void){
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];
 NSMenuItem *appItem=[NSMenuItem new];appItem.submenu=appMenu;[menu addItem:appItem];
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 潜水员戴夫","Quit DAVE THE DIVER")) action:@selector(performClose:) keyEquivalent:@"q"];
#else
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 奥日与黑暗森林","Quit Ori and the Blind Forest")) action:@selector(performClose:) keyEquivalent:@"q"];
#endif
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 daveSettingsPanel=[DaveSettingsPanel new];
 NSMenuItem *settings=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("设置…","Settings…")) action:@selector(toggle:) keyEquivalent:@","];
 settings.keyEquivalentModifierMask=NSEventModifierFlagCommand;settings.target=daveSettingsPanel;
#else
 displaySettings=[TOTKDisplaySettings new];
 NSMenuItem *settings=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("控制菜单…","Game Controls…")) action:@selector(showSettings:) keyEquivalent:@","];
 settings.keyEquivalentModifierMask=NSEventModifierFlagCommand;settings.target=displaySettings;
#endif
 [appMenu addItem:settings];[appMenu addItem:NSMenuItem.separatorItem];
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 front_menu_cloud_add(appMenu);
#endif
 [appMenu addItem:quit];
 NSMenu *cheats=[[NSMenu alloc] initWithTitle:@(TOTK_UI("作弊","Cheats"))];cheatMenu=[TOTKCheatMenu new];cheats.delegate=cheatMenu;cheats.autoenablesItems=NO;
 NSMenuItem *cheatsItem=[NSMenuItem new];cheatsItem.submenu=cheats;if(runtime_cheats_count())[menu addItem:cheatsItem];   /* LM3: no menu without cheats */
 NSApp.mainMenu=menu;
}
#elif defined(GAME_TOMODACHI)
static TOTKWindowDelegate *windowDelegate;
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
#elif defined(GAME_UNICORN)
static TOTKWindowDelegate *windowDelegate;
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
/* Use the window-close path, not terminate:, so Command-Q also waits for active saves. */
static void front_install_menu(void){
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];
 NSMenuItem *appItem=[NSMenuItem new];appItem.submenu=appMenu;[menu addItem:appItem];
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出圣兽之王","Quit Unicorn Overlord")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static TOTKWindowDelegate *windowDelegate;
#elif defined(GAME_PSV)
static PSVWindowDelegate *windowDelegate;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
/* Gamepad input does not reset macOS's idle timer, so controller play would let the display dim and sleep. While the game
   window is visible, key and not minimised, the display is kept awake; the assertion is dropped otherwise and on close.
   Called on the main thread only (window delegate, occlusion notes). `pmset -g assertions` lists it while held. */
static IOPMAssertionID awakeAssertion;
static int awakeHeld;
static void front_update_awake(void){
 int want=!window_closing&&atomic_load(&windowVisible)==1&&atomic_load(&focused)&&!window.miniaturized;
 if(want==awakeHeld)return;
#if defined(GAME_ACNH)
 if(want){if(IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,kIOPMAssertionLevelOn,CFSTR("Animal Crossing is being played"),&awakeAssertion)!=kIOReturnSuccess){fprintf(stderr,"[totk] 【红】display-sleep assertion could not be created\n");return;}}
#elif defined(GAME_KIRBY)
 if(want){if(IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,kIOPMAssertionLevelOn,CFSTR("Kirby is being played"),&awakeAssertion)!=kIOReturnSuccess){fprintf(stderr,"[totk] 【红】display-sleep assertion could not be created\n");return;}}
#else
#if defined(GAME_ODYSSEY)
 if(want){if(IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,kIOPMAssertionLevelOn,CFSTR("Super Mario Odyssey is being played"),&awakeAssertion)!=kIOReturnSuccess){fprintf(stderr,"[totk] 【红】display-sleep assertion could not be created\n");return;}}
#else
 if(want){if(IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,kIOPMAssertionLevelOn,CFSTR(GAME_NAME " is being played"),&awakeAssertion)!=kIOReturnSuccess){fprintf(stderr,"[totk] 【红】display-sleep assertion could not be created\n");return;}}
#endif
#endif
 else IOPMAssertionRelease(awakeAssertion);
 awakeHeld=want;fprintf(stderr,"[totk] display sleep %s (frame %llu)\n",want?"held off while the game is visible":"allowed again",(unsigned long long)dm_nvn_frame_count());
}
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* The pointer hides over the game after 3 s without moving while the window is key (keyboard presses hide it at once,
   TOTKInputView keyDown); the first mouse move shows it again. Controller input arrives in gamepad.m, hence the poll. */
static void front_start_cursor_hiding(void){
 static NSPoint last;static int still;
 [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *t){(void)t;NSPoint p=[NSEvent mouseLocation];
  if(!NSEqualPoints(p,last)){last=p;still=0;return;}
  if(++still==3&&window.isKeyWindow&&NSPointInRect(p,window.frame))[NSCursor setHiddenUntilMouseMoves:YES];}];
}
#endif
#endif
static TOTKWindowDelegate *windowDelegate;
#endif
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_TMNT) || defined(GAME_XC3)
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
#elif defined(GAME_SSBU)
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
/* A menu of the app whose choice is a word in a file the launcher reads at the next start (the Picture and Log menus).
   The first value is the default, also for a file that is missing or holds another word; nothing restarts, a fight goes on
   (the player's rule, 2026-10-24: no key that can restart the game by accident). */
@interface TOTKStartChoice:NSObject
@property(nonatomic,copy) NSString *path,*what;
@property(nonatomic,strong) NSArray<NSMenuItem *> *items;
@end
@implementation TOTKStartChoice
-(NSString *)saved{NSString *s=[[NSString stringWithContentsOfFile:self.path encoding:NSUTF8StringEncoding error:nil] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
 for(NSMenuItem *i in self.items)if([i.representedObject isEqualToString:s])return s;return self.items.firstObject.representedObject;}
-(void)mark{NSString *s=[self saved];for(NSMenuItem *i in self.items)i.state=[i.representedObject isEqualToString:s]?NSControlStateValueOn:NSControlStateValueOff;}
-(void)pick:(NSMenuItem *)sender{NSError *e=nil;NSString *v=sender.representedObject;
 if(![[v stringByAppendingString:@"\n"] writeToFile:self.path atomically:YES encoding:NSUTF8StringEncoding error:&e])
  fprintf(stderr,"[ssbu] %s: cannot write %s: %s\n",self.what.UTF8String,self.path.fileSystemRepresentation,e.localizedDescription.UTF8String);
 else fprintf(stderr,"[ssbu] %s for the next start: %s\n",self.what.UTF8String,v.UTF8String);
 [self mark];}
@end
static TOTKStartChoice *pictureMenu,*logMenu;
/* Adds menu <title> to the bar: a disabled line with <now>, then one item per title / value pair (the first one the default). */
static TOTKStartChoice *front_start_choice_add(NSMenu *bar,const char *file,NSString *title,NSString *what,NSString *now,NSArray<NSString *> *titles,NSArray<NSString *> *values){
 TOTKStartChoice *c=[TOTKStartChoice new];c.path=@(file);c.what=what;
 NSMenu *m=[[NSMenu alloc] initWithTitle:title];m.autoenablesItems=NO;
 NSMenuItem *info=[[NSMenuItem alloc] initWithTitle:now action:nil keyEquivalent:@""];info.enabled=NO;[m addItem:info];[m addItem:NSMenuItem.separatorItem];
 NSMutableArray<NSMenuItem *> *items=[NSMutableArray array];
 for(NSUInteger k=0;k<titles.count;k++){NSMenuItem *i=[[NSMenuItem alloc] initWithTitle:titles[k] action:@selector(pick:) keyEquivalent:@""];
  i.representedObject=values[k];i.target=c;[m addItem:i];[items addObject:i];}
 c.items=items;[c mark];
 NSMenuItem *top=[[NSMenuItem alloc] initWithTitle:m.title action:nil keyEquivalent:@""];top.submenu=m;[bar addItem:top];
 return c;
}
/* Q80, the Picture menu of the app (only when the launcher names SSBU_RENDER_SIZE_FILE): the 3D picture size for the next
   start, 1080p as shipped or 2K. Smash makes its render images once at start (game_patches.c, TOTK_RENDER_RES), so the
   choice is written to the file and the launcher passes it on next time. */
static void front_picture_menu_add(NSMenu *bar){
 const char *file=getenv("SSBU_RENDER_SIZE_FILE");if(!file||!*file)return;   // the start script (ssbu-play.sh) chooses its own size
 const char *now=getenv("TOTK_RENDER_RES");
 pictureMenu=front_start_choice_add(bar,file,@(TOTK_UI("画面","Picture")),@"picture size",
  [NSString stringWithFormat:@(TOTK_UI("现在 %s，改动下次启动生效","Now %s; a change applies at the next start")),now&&*now?now:"1920x1080"],
  @[@(TOTK_UI("1080p（1920x1080，原版）","1080p (1920x1080, as shipped)")),@(TOTK_UI("2K（2560x1440）","2K (2560x1440)"))],@[@"1080p",@"2k"]);
}
/* Q95, the Log menu of the app (only when the launcher names SSBU_GAME_LOG_FILE): whether the next start writes the game
   log (~/Library/Logs/MacNativeGames/ssbu.log and its session archive), on as shipped or off. The launcher redirects the
   game's output at start, so the choice applies then; SSBU_GAME_LOG names this start's state. */
static void front_log_menu_add(NSMenu *bar){
 const char *file=getenv("SSBU_GAME_LOG_FILE");if(!file||!*file)return;   // start scripts keep their own logs
 const char *now=getenv("SSBU_GAME_LOG");int off=now&&!strcmp(now,"off");
 logMenu=front_start_choice_add(bar,file,@(TOTK_UI("日志","Log")),@"game log",
  @(off?TOTK_UI("现在关闭，改动下次启动生效","Now off; a change applies at the next start"):TOTK_UI("现在开启，改动下次启动生效","Now on; a change applies at the next start")),
  @[@(TOTK_UI("开启（查崩溃和卡顿需要）","On (needed to find crashes and stutters)")),@(TOTK_UI("关闭（不写日志文件）","Off (no log file)"))],@[@"on",@"off"]);
}
/* Q96, the DLC menu of the app (only when the launcher names SSBU_DLC_FILE and SSBU_DLC_FOLDER_FILE): DLC on as shipped
   or off, and the folder of the player's DLC NSPs (Choose DLC Folder...). Both apply at the next start, since the game asks
   for its DLC once, at boot (runtime/services.c). A chosen folder is counted at once (aoc_scan.h), so the menu says what
   the next start will find. */
#include "aoc_scan.h"
/* A menu item that chooses a folder (the DLC and Photos menus): the folder goes to a file the launcher reads at start, and
   describe() turns it into the menu's folder line (and does what applies at once). */
@interface TOTKFolderPick:NSObject
@property(nonatomic,copy) NSString *path,*message,*what;
@property(nonatomic,strong) NSMenuItem *line;
@property(nonatomic,copy) NSString *(^describe)(NSString *dir);
@end
@implementation TOTKFolderPick
-(void)choose:(id)sender{(void)sender;
 NSOpenPanel *p=[NSOpenPanel openPanel];p.canChooseDirectories=YES;p.canChooseFiles=NO;p.allowsMultipleSelection=NO;p.canCreateDirectories=YES;
 p.message=self.message;p.prompt=@(TOTK_UI("选择","Choose"));
 [p beginWithCompletionHandler:^(NSModalResponse r){
  if(r!=NSModalResponseOK||!p.URL)return;
  NSString *dir=p.URL.path;NSError *e=nil;
  if(![[dir stringByAppendingString:@"\n"] writeToFile:self.path atomically:YES encoding:NSUTF8StringEncoding error:&e]){
   fprintf(stderr,"[ssbu] %s folder: cannot write %s: %s\n",self.what.UTF8String,self.path.fileSystemRepresentation,e.localizedDescription.UTF8String);
   self.line.title=[NSString stringWithFormat:@(TOTK_UI("%@ 文件夹没能保存","The %@ folder could not be saved")),self.what];return;}
  self.line.title=self.describe(dir);
 }];
}
@end
static TOTKStartChoice *dlcMenu;static TOTKFolderPick *dlcFolder,*photoFolder;
static void front_dlc_menu_add(NSMenu *bar){
 const char *file=getenv("SSBU_DLC_FILE"),*folderFile=getenv("SSBU_DLC_FOLDER_FILE");
 if(!file||!*file||!folderFile||!*folderFile)return;   // start scripts: build/dlc/owned.txt or SSBU_DLC_DIR
 int fighters=0,n=runtime_aoc_owned(&fighters);
 NSString *now=n<0?@(TOTK_UI("现在关闭，改动下次启动生效","Now off; a change applies at the next start")):
  [NSString stringWithFormat:@(TOTK_UI("现在 %d 个 DLC（%d 名斗士），改动下次启动生效","Now %d DLC (%d fighters); a change applies at the next start")),n,fighters];
 dlcMenu=front_start_choice_add(bar,file,@"DLC",@"DLC",now,@[@(TOTK_UI("开启","On")),@(TOTK_UI("关闭（不告诉游戏有 DLC）","Off (the game sees no DLC)"))],@[@"on",@"off"]);
 NSMenu *m=dlcMenu.items.firstObject.menu;[m addItem:NSMenuItem.separatorItem];
 const char *dir=getenv("SSBU_DLC_DIR");
 NSMenuItem *folder=[[NSMenuItem alloc] initWithTitle:dir&&*dir?[NSString stringWithFormat:@(TOTK_UI("文件夹：%s","Folder: %s")),dir]:@(TOTK_UI("还没有选 DLC 文件夹","No DLC folder chosen")) action:nil keyEquivalent:@""];
 folder.enabled=NO;[m addItem:folder];
 dlcFolder=[TOTKFolderPick new];dlcFolder.path=@(folderFile);dlcFolder.line=folder;dlcFolder.what=@"DLC";
 dlcFolder.message=@(TOTK_UI("选择放 DLC（.nsp 文件）的文件夹","Choose the folder with your DLC (.nsp files)"));
 dlcFolder.describe=^NSString *(NSString *d){
  static int found[2048];int nsps=0,skipped=0,n=aoc_scan_dir(d.fileSystemRepresentation,GAME_TITLE_ID,found,2048,&nsps,&skipped);
  int f=n>0?aoc_fighters(found,n):0;if(n<0)n=0;
  fprintf(stderr,"[ssbu] DLC folder for the next start: %s (%d DLC, %d fighters; %d of %d NSPs not a Smash DLC)\n",d.fileSystemRepresentation,n,f,skipped,nsps);
  return [NSString stringWithFormat:@(TOTK_UI("下次启动：%d 个 DLC（%d 名斗士），来自 %s","Next start: %d DLC (%d fighters) from %s")),n,f,d.lastPathComponent.UTF8String];};
 NSMenuItem *choose=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("选择 DLC 文件夹…","Choose DLC Folder…")) action:@selector(choose:) keyEquivalent:@""];
 choose.target=dlcFolder;[m addItem:choose];
}
/* Q56, the Photos menu (only when the launcher names SSBU_PHOTO_FOLDER_FILE): where the photos taken in the game go
   (runtime/album_service.c writes each as a PNG), ~/Pictures/Super Smash Bros. Ultimate unless a folder is chosen; a
   folder chosen here applies to the next photo at once and is kept for the next start. */
@interface TOTKPhotoShow:NSObject
@end
@implementation TOTKPhotoShow
-(void)show:(id)sender{(void)sender;
 const char *d=getenv("SSBU_PHOTO_DIR");NSString *dir=photoFolder.line.representedObject?:(d&&*d?@(d):[NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/Super Smash Bros. Ultimate"]);
 [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:dir isDirectory:YES]];}
@end
static TOTKPhotoShow *photoShow;
static void front_photo_menu_add(NSMenu *bar){
 const char *file=getenv("SSBU_PHOTO_FOLDER_FILE");if(!file||!*file)return;
 const char *d=getenv("SSBU_PHOTO_DIR");
 NSString *dir=d&&*d?@(d):[NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/Super Smash Bros. Ultimate"];
 NSMenu *m=[[NSMenu alloc] initWithTitle:@(TOTK_UI("照片","Photos"))];m.autoenablesItems=NO;
 NSMenuItem *line=[[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@(TOTK_UI("游戏里拍的照片存到：%@","Photos from the game go to: %@")),dir] action:nil keyEquivalent:@""];
 line.enabled=NO;line.representedObject=dir;[m addItem:line];[m addItem:NSMenuItem.separatorItem];
 photoFolder=[TOTKFolderPick new];photoFolder.path=@(file);photoFolder.line=line;photoFolder.what=@"photo";
 photoFolder.message=@(TOTK_UI("选择保存游戏照片的文件夹","Choose the folder for the photos you take in the game"));
 photoFolder.describe=^NSString *(NSString *dd){
  runtime_album_set_photo_dir(dd.fileSystemRepresentation);photoFolder.line.representedObject=dd;
  fprintf(stderr,"[ssbu] photo folder: %s (from the next photo)\n",dd.fileSystemRepresentation);
  return [NSString stringWithFormat:@(TOTK_UI("游戏里拍的照片存到：%@","Photos from the game go to: %@")),dd];};
 NSMenuItem *choose=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("选择照片文件夹…","Choose Photo Folder…")) action:@selector(choose:) keyEquivalent:@""];
 choose.target=photoFolder;[m addItem:choose];
 photoShow=[TOTKPhotoShow new];
 NSMenuItem *show=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("在访达中显示","Show in Finder")) action:@selector(show:) keyEquivalent:@""];
 show.target=photoShow;[m addItem:show];
 NSMenuItem *top=[[NSMenuItem alloc] initWithTitle:m.title action:nil keyEquivalent:@""];top.submenu=m;[bar addItem:top];
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
#else
/* Headless test runs (TOTK_HEADLESS) have no window to close: "close" (TOTK_INPUT_FILE), SIGTERM and SIGINT end the game
   here instead, after the GPU has finished what was submitted (up to 10 s; mtl_quiesce), never by a kill in the middle of
   GPU work (2026-11-22: runs killed mid-frame left the GPU busy and its memory held after the process was gone). */
static _Atomic int headlessClosing;
static void *headless_close(void *arg){
 (void)arg;if(atomic_exchange(&headlessClosing,1))return NULL;
 extern int mtl_quiesce(uint64_t timeout_ns);extern uint64_t mtl_last_fence(void);
 fprintf(stderr,"[totk] headless close: waiting for the GPU to finish fence %llu (up to 10 s)\n",(unsigned long long)mtl_last_fence());
 int ok=mtl_quiesce(10000000000ull);
 fprintf(stderr,"[totk] headless close: GPU %s; exiting\n",ok?"idle":"still busy after 10 s");
 mng__exit(ok?0:4,"exit-close","the headless close (%s): the GPU %s",mng_close_reason(),ok?"idle":"still busy after 10 s");
}
static int headlessSignalPipe[2]={-1,-1};
static void headless_signal(int sig){char c=(char)sig;if(headlessSignalPipe[1]>=0)(void)!write(headlessSignalPipe[1],&c,1);}
static void *headless_signal_wait(void *arg){(void)arg;char c;while(read(headlessSignalPipe[0],&c,1)!=1){}
 mng_close_because(c==SIGTERM?"SIGTERM (a headless run)":c==SIGINT?"SIGINT (a headless run)":"a signal (a headless run)");headless_close(NULL);return NULL;}
static void headless_close_setup(void){
 if(pipe(headlessSignalPipe))return;
 pthread_t t;if(pthread_create(&t,NULL,headless_signal_wait,NULL))return;pthread_detach(t);
 signal(SIGTERM,headless_signal);signal(SIGINT,headless_signal);
}
void runtime_front_request_close(void){
 if(getenv("TOTK_HEADLESS")){pthread_t t;if(!pthread_create(&t,NULL,headless_close,NULL))pthread_detach(t);return;}
 dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});
}
#endif
#endif
/* The data folder is the parent of TOTK_PROFILE_DIR: "Odyssey Data" for the app, whose launcher writes last-run.log there;
   a probe's save copy for agent runs, where there is no log and Show Log is disabled. */
static NSURL *front_data_folder(void){const char *p=getenv("TOTK_PROFILE_DIR");return p&&*p?[[NSURL fileURLWithPath:@(p)] URLByDeletingLastPathComponent]:nil;}
static NSURL *front_log_file(void){NSURL *d=front_data_folder();NSURL *f=[d URLByAppendingPathComponent:@"last-run.log"];return f&&[NSFileManager.defaultManager fileExistsAtPath:f.path]?f:nil;}
@interface TOTKMenuTarget:NSObject<NSMenuItemValidation>
@end
#if defined(GAME_KIRBY)
static void front_overlays_apply(int mode);
#endif
@implementation TOTKMenuTarget
#if defined(GAME_MK8DX)
-(void)openSettings:(id)sender{(void)sender;settings_show(1);}
#endif
-(void)showLog:(id)s{(void)s;NSURL *f=front_log_file();if(f)[NSWorkspace.sharedWorkspace openURL:f];}
-(void)openDataFolder:(id)s{(void)s;NSURL *d=front_data_folder();if(d)[NSWorkspace.sharedWorkspace openURL:d];}
#if defined(GAME_KIRBY)
-(void)setFrameRate:(NSMenuItem *)s{runtime_kirby_set_fps((int)s.tag);[(TOTKShortcutHelp *)shortcutHelp refresh];}
-(void)setResolution:(NSMenuItem *)s{runtime_kirby_set_fixed_res((int)s.tag);[(TOTKShortcutHelp *)shortcutHelp refresh];}
-(void)setOverlays:(NSMenuItem *)s{front_overlays_apply((int)s.tag);}
-(void)setLanguage:(NSMenuItem *)item {
 kirby_language_save((int)item.tag);
 NSAlert *alert = [NSAlert new];
 alert.messageText = @(TOTK_UI("语言设置已保存，下次启动生效", "Language saved for the next launch"));
 alert.informativeText = @(TOTK_UI("请先在游戏中保存进度，再正常退出并重新打开 Kirby。",
                                 "Save your progress in the game, then quit normally and reopen Kirby."));
 [alert addButtonWithTitle:@(TOTK_UI("好", "OK"))];
 [alert beginSheetModalForWindow:window completionHandler:nil];
}
-(BOOL)validateMenuItem:(NSMenuItem *)item{
 if(item.action==@selector(setFrameRate:)){item.state=runtime_kirby_fps()==item.tag?NSControlStateValueOn:NSControlStateValueOff;return runtime_kirby_settings_available();}
 if(item.action==@selector(setResolution:)){item.state=runtime_kirby_fixed_res()==item.tag?NSControlStateValueOn:NSControlStateValueOff;return runtime_kirby_settings_available();}
 if(item.action==@selector(setOverlays:)){item.state=fps_overlay_hud_mode()==item.tag?NSControlStateValueOn:NSControlStateValueOff;return YES;}
 if(item.action==@selector(setLanguage:)){item.state=kirby_language_choice()==item.tag?NSControlStateValueOn:NSControlStateValueOff;return YES;}
 return item.action==@selector(showLog:)?front_log_file()!=nil:front_data_folder()!=nil;}
#else
#if defined(GAME_MK8DX)
-(BOOL)validateMenuItem:(NSMenuItem *)item{
 if(item.action==@selector(openSettings:))return window!=nil&&!textEntryOpen;
 return item.action==@selector(showLog:)?front_log_file()!=nil:front_data_folder()!=nil;
}
#else
-(BOOL)validateMenuItem:(NSMenuItem *)item{return item.action==@selector(showLog:)?front_log_file()!=nil:front_data_folder()!=nil;}
#endif
#endif
@end
static TOTKMenuTarget *menuTarget;
static NSMenuItem *menu_item(NSMenu *menu,const char *title,SEL action,NSString *key,NSEventModifierFlags mods,id target){
 NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:@(title) action:action keyEquivalent:key];item.keyEquivalentModifierMask=mods;item.target=target;[menu addItem:item];return item;
#if defined(GAME_KIRBY)
}
/* The live FPS in the menu bar (as TOTK): a menu after the app's own, titled with the rate of new pictures ("34 FPS"),
   refreshed twice a second. Independent of key 1. TOTK_MENUBAR_FPS=0 leaves the menu bar alone. */
static NSMenu *fpsMenu;static NSMenuItem *fpsMenuItem;static NSTimer *fpsTimer;
static void front_menubar_fps_add(NSMenu *bar){
 const char *e=getenv("TOTK_MENUBAR_FPS");if(e&&!strcmp(e,"0"))return;
 fpsMenu=[[NSMenu alloc] initWithTitle:@"FPS --"];
 NSMenuItem *about=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("实时帧率：每秒新画面数","Live frame rate: new pictures per second")) action:nil keyEquivalent:@""];
 about.enabled=NO;[fpsMenu addItem:about];fpsMenu.autoenablesItems=NO;
 fpsMenuItem=[[NSMenuItem alloc] initWithTitle:@"FPS --" action:nil keyEquivalent:@""];fpsMenuItem.submenu=fpsMenu;[bar addItem:fpsMenuItem];
}
static void front_menubar_fps(void){
 if(!fpsMenu||fpsTimer)return;
 fpsTimer=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;int fps=fps_overlay_value();
  NSString *title=fps<0?@"FPS --":[NSString stringWithFormat:@"%d FPS",fps];if(![fpsMenu.title isEqualToString:title]){fpsMenu.title=title;fpsMenuItem.title=title;}}];
#endif
}
#if defined(GAME_ACNH)
/* Save sync (runtime/cloud_save.m): the folder the saves are copied to, e.g. an iCloud Drive folder shared with the
   iPhone / iPad or another Apple ID. Stored in RUNTIME_SAVE_SYNC_DEFAULTS (TOTK_CLOUD_SAVE_FOLDER, read by runtime/cloud_save.m)
   and used from the next start: the running game already chose its save. A sheet, so the game keeps drawing. */
static NSUserDefaults *syncDefaults(void){static NSUserDefaults *d;static dispatch_once_t once;dispatch_once(&once,^{d=[[NSUserDefaults alloc] initWithSuiteName:@RUNTIME_SAVE_SYNC_DEFAULTS];});return d;}
@interface TOTKCloudMenu:NSObject @property(nonatomic,strong) NSMenuItem *status; @end
@implementation TOTKCloudMenu
-(void)refresh{NSString *f=[syncDefaults() stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"];
 self.status.title=f.length?[NSString stringWithFormat:@(TOTK_UI("同步文件夹：%@","Sync folder: %@")),[f stringByAbbreviatingWithTildeInPath]]:@(TOTK_UI("未选择同步文件夹","No sync folder chosen"));}
-(void)note:(NSString *)text{NSAlert *a=[NSAlert new];a.messageText=text;a.informativeText=@(TOTK_UI("下次启动游戏时生效。","Takes effect the next time the game starts."));[a beginSheetModalForWindow:window completionHandler:nil];}
-(void)choose:(id)sender{(void)sender;
 NSOpenPanel *p=[NSOpenPanel openPanel];p.canChooseFiles=NO;p.canChooseDirectories=YES;p.canCreateDirectories=YES;p.allowsMultipleSelection=NO;
 p.message=@(TOTK_UI("选择每台设备都能看到的文件夹（例如 iCloud 云盘里共享的文件夹）。存档仍保存在本机，只把副本放进这里。","Choose a folder every device can see (e.g. a shared folder in iCloud Drive). Saves stay on this Mac; only a copy goes here."));
 p.prompt=@(TOTK_UI("选择","Choose"));
 NSString *cur=[syncDefaults() stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"];
 NSString *drive=[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Mobile Documents/com~apple~CloudDocs"];
 p.directoryURL=[NSURL fileURLWithPath:cur.length?cur:drive isDirectory:YES];
 [p beginSheetModalForWindow:window completionHandler:^(NSModalResponse r){
  if(r!=NSModalResponseOK||!p.URL)return;
  [syncDefaults() setObject:p.URL.path forKey:@"TOTK_CLOUD_SAVE_FOLDER"];[self refresh];
  dispatch_async(dispatch_get_main_queue(),^{[self note:[NSString stringWithFormat:@(TOTK_UI("存档会同步到 %@","Saves will sync through %@")),[p.URL.path stringByAbbreviatingWithTildeInPath]]];});
 }];}
-(void)stop:(id)sender{(void)sender;[syncDefaults() removeObjectForKey:@"TOTK_CLOUD_SAVE_FOLDER"];[syncDefaults() setBool:YES forKey:@"TOTK_CLOUD_SAVE_ASKED"];[self refresh];   // 
 [self note:@(TOTK_UI("不再使用同步文件夹","The sync folder is no longer used"))];}
-(BOOL)validateMenuItem:(NSMenuItem *)item{return item.action!=@selector(stop:)||[syncDefaults() stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"].length>0;}
@end
static TOTKCloudMenu *cloudMenu;
static void front_menu_cloud_add(NSMenu *appMenu){   // from front_install_menu
 cloudMenu=[TOTKCloudMenu new];
 NSMenu *sub=[[NSMenu alloc] initWithTitle:@(TOTK_UI("存档同步","Save Sync"))];
 cloudMenu.status=[[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];cloudMenu.status.enabled=NO;[sub addItem:cloudMenu.status];
 NSMenuItem *choose=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("选择同步文件夹…","Choose Sync Folder…")) action:@selector(choose:) keyEquivalent:@""];choose.target=cloudMenu;[sub addItem:choose];
 NSMenuItem *stop=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("停止同步","Stop Syncing")) action:@selector(stop:) keyEquivalent:@""];stop.target=cloudMenu;[sub addItem:stop];
 NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:sub.title action:nil keyEquivalent:@""];item.submenu=sub;[appMenu addItem:item];
 [appMenu addItem:[NSMenuItem separatorItem]];[cloudMenu refresh];
}
/* A notice from the game's services (runtime/cloud_save.m: the folder's newer save did not load), as a sheet on the
   game window; the game keeps running behind it. */
void runtime_front_notice(const char *title,const char *detail){
 NSString *t=@(title?title:""),*d=@(detail?detail:"");
 dispatch_async(dispatch_get_main_queue(),^{
  NSAlert *a=[NSAlert new];a.messageText=t;a.informativeText=d;[a addButtonWithTitle:@(TOTK_UI("好","OK"))];
  if(window&&window.visible)[a beginSheetModalForWindow:window completionHandler:nil];else [a runModal];
 });
}

#endif
#endif
#endif
/* Use the window-close path, not terminate:, so Command-Q also waits for active saves. */
static void front_install_menu(void){
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];
#else
 NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new],*windowMenu=[[NSMenu alloc] initWithTitle:@(TOTK_UI("窗口","Window"))];
#endif
#endif
 NSMenuItem *appItem=[NSMenuItem new];appItem.submenu=appMenu;[menu addItem:appItem];
#if defined(GAME_OT0)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 Octopath Traveler 0","Quit Octopath Traveler 0")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#elif defined(GAME_TMNT) || defined(GAME_XC3)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 " GAME_NAME,"Quit " GAME_NAME)) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];front_menubar_fps_add(menu);NSApp.mainMenu=menu;
#elif defined(GAME_PSV)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(PSV_UI("退出 宝可梦 紫","Quit Pokémon Violet")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#elif defined(GAME_PLA)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 Pokémon Legends: Arceus","Quit Pokémon Legends: Arceus")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#elif defined(GAME_SSBU)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 " GAME_NAME,"Quit " GAME_NAME)) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];front_picture_menu_add(menu);front_log_menu_add(menu);front_dlc_menu_add(menu);front_photo_menu_add(menu);front_menubar_fps_add(menu);NSApp.mainMenu=menu;
#else
#if defined(GAME_BY3)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 Bayonetta 3","Quit Bayonetta 3")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#elif defined(GAME_ALC)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 " GAME_NAME,"Quit " GAME_NAME)) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];front_menubar_fps_add(menu);NSApp.mainMenu=menu;
#elif defined(GAME_DREAD)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 Metroid Dread","Quit Metroid Dread")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#elif defined(GAME_EOW)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 塞尔达传说 智慧的再现","Quit The Legend of Zelda: Echoes of Wisdom")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#elif defined(GAME_XCX)
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 Xenoblade Chronicles X Experiment","Quit Xenoblade Chronicles X Experiment")) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;
 [appMenu addItem:quit];NSApp.mainMenu=menu;
#else
 menuTarget=[TOTKMenuTarget new];
#if defined(GAME_MK8DX)
 menu_item(appMenu,TOTK_UI("设置…","Settings…"),@selector(openSettings:),@",",NSEventModifierFlagCommand,menuTarget);
 [appMenu addItem:NSMenuItem.separatorItem];
#endif
 menu_item(appMenu,TOTK_UI("显示日志","Show Log"),@selector(showLog:),@"",0,menuTarget);
 menu_item(appMenu,TOTK_UI("打开数据文件夹","Open Data Folder"),@selector(openDataFolder:),@"",0,menuTarget);
 [appMenu addItem:NSMenuItem.separatorItem];
#if defined(GAME_ACNH)
 front_menu_cloud_add(appMenu);
 menu_item(appMenu,TOTK_UI("隐藏 Animal Crossing","Hide Animal Crossing"),@selector(hide:),@"h",NSEventModifierFlagCommand,NSApp);
#elif defined(GAME_KIRBY)
 menu_item(appMenu,TOTK_UI("隐藏 Kirby","Hide Kirby"),@selector(hide:),@"h",NSEventModifierFlagCommand,NSApp);
#else
#if defined(GAME_ODYSSEY)
 menu_item(appMenu,TOTK_UI("隐藏 Super Mario Odyssey","Hide Super Mario Odyssey"),@selector(hide:),@"h",NSEventModifierFlagCommand,NSApp);
#else
 menu_item(appMenu,TOTK_UI("隐藏 " GAME_NAME,"Hide " GAME_NAME),@selector(hide:),@"h",NSEventModifierFlagCommand,NSApp);
#endif
#endif
 [appMenu addItem:NSMenuItem.separatorItem];
#if defined(GAME_ACNH)
 menu_item(appMenu,TOTK_UI("退出 Animal Crossing","Quit Animal Crossing"),@selector(performClose:),@"q",NSEventModifierFlagCommand,window);
#elif defined(GAME_KIRBY)
 menu_item(appMenu,TOTK_UI("退出 Kirby","Quit Kirby"),@selector(performClose:),@"q",NSEventModifierFlagCommand,window);
/* Settings (as TOTK's keys, with checkmarks): frame rate, resolution, overlays. */
 NSMenu *settings=[[NSMenu alloc] initWithTitle:@(TOTK_UI("设置","Settings"))];
 NSMenuItem *settingsItem=[NSMenuItem new];settingsItem.submenu=settings;[menu addItem:settingsItem];
 menu_item(settings,TOTK_UI("帧率：60 FPS","Frame Rate: 60 FPS"),@selector(setFrameRate:),@"",0,menuTarget).tag=60;
 menu_item(settings,TOTK_UI("帧率：30 FPS","Frame Rate: 30 FPS"),@selector(setFrameRate:),@"",0,menuTarget).tag=30;
 [settings addItem:NSMenuItem.separatorItem];
 menu_item(settings,TOTK_UI("分辨率：动态（游戏默认）","Resolution: Dynamic (game default)"),@selector(setResolution:),@"",0,menuTarget).tag=0;
 menu_item(settings,TOTK_UI("分辨率：固定 1920×1080","Resolution: Fixed 1920×1080"),@selector(setResolution:),@"",0,menuTarget).tag=1;
 [settings addItem:NSMenuItem.separatorItem];
 menu_item(settings,TOTK_UI("提示：全部","Overlays: All"),@selector(setOverlays:),@"",0,menuTarget).tag=1;
 menu_item(settings,TOTK_UI("提示：只显示 FPS","Overlays: FPS Only"),@selector(setOverlays:),@"",0,menuTarget).tag=2;
 menu_item(settings,TOTK_UI("提示：隐藏","Overlays: Off"),@selector(setOverlays:),@"",0,menuTarget).tag=0;
 [settings addItem:NSMenuItem.separatorItem];
 NSMenu *languageMenu=[[NSMenu alloc] initWithTitle:@"Language / 语言"];
 NSMenuItem *languageItem=[[NSMenuItem alloc] initWithTitle:@"Language / 语言" action:nil keyEquivalent:@""];languageItem.submenu=languageMenu;[settings addItem:languageItem];
 menu_item(languageMenu,"跟随系统 / Follow System",@selector(setLanguage:),@"",0,menuTarget).tag=0;
 menu_item(languageMenu,"简体中文",@selector(setLanguage:),@"",0,menuTarget).tag=1;
 menu_item(languageMenu,"English",@selector(setLanguage:),@"",0,menuTarget).tag=2;
 [settings addItem:NSMenuItem.separatorItem];
#else
#if defined(GAME_ODYSSEY)
 menu_item(appMenu,TOTK_UI("退出 Super Mario Odyssey","Quit Super Mario Odyssey"),@selector(performClose:),@"q",NSEventModifierFlagCommand,window);
#else
 menu_item(appMenu,TOTK_UI("退出 " GAME_NAME,"Quit " GAME_NAME),@selector(performClose:),@"q",NSEventModifierFlagCommand,window);
#endif
#endif
 NSMenuItem *windowItem=[NSMenuItem new];windowItem.submenu=windowMenu;[menu addItem:windowItem];
#if defined(GAME_KIRBY)
 front_menubar_fps_add(menu);
#endif
 menu_item(windowMenu,TOTK_UI("最小化","Minimize"),@selector(performMiniaturize:),@"m",NSEventModifierFlagCommand,window);
 menu_item(windowMenu,TOTK_UI("进入 / 退出全屏","Toggle Full Screen"),@selector(toggleFullScreen:),@"f",NSEventModifierFlagCommand|NSEventModifierFlagControl,window);
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 NSApp.mainMenu=menu;NSApp.windowsMenu=windowMenu;
#else
 front_menubar_fps_add(menu);NSApp.mainMenu=menu;NSApp.windowsMenu=windowMenu;front_menubar_fps();
#endif
#endif
#endif
}
#endif
static void *guest_main(void *callback){@autoreleasepool{((void(*)(void))callback)();}return NULL;}
void runtime_front_run(void(*callback)(void)){
 @autoreleasepool{
  bootStartNS=runtime_now_ns();
#if defined(GAME_MVDK)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_mouse_set_hook(front_mouse_update);
  runtime_gamepad_start();
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
  CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k);
  window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,ww,wh) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
#elif defined(GAME_LM3) || defined(GAME_ORI)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
  const char *reportOwner = getenv("TOTK_SLOT_OWNER");
  const char *report = getenv("DAVE_USAGE_STATS");
  if (report && !strcmp(report, "1") && (!reportOwner || !*reportOwner || !strcmp(reportOwner, "user")))
    mng_active_start(@"dave", mng_active_version());
#endif
  runtime_gamepad_start();if(!controlsLoaded)display_load();
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
  CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k);
  window=[[TOTKGameWindow alloc] initWithContentRect:NSMakeRect(0,0,ww,wh) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
#elif defined(GAME_TOMODACHI)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_gamepad_start();
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);
  CGRect db=CGDisplayBounds(CGMainDisplayID());
  NSRect display=NSMakeRect(db.origin.x,db.origin.y,db.size.width,db.size.height);
  int true_full=0, window_max=0;
  { const char *e=getenv("TOTK_FULLSCREEN"); if(e&&*e&&strcmp(e,"0")) true_full=1; }
  { const char *e=getenv("TOTK_WINDOW_MAX"); if(e&&*e&&strcmp(e,"0")) window_max=1; }
  CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
  if (true_full) { ww=display.size.width; wh=display.size.height; }
  else { CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k); }
  window=[[TOTKGameWindow alloc] initWithContentRect:(true_full?display:NSMakeRect(0,0,ww,wh)) styleMask:(true_full?NSWindowStyleMaskBorderless:(NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable)) backing:NSBackingStoreBuffered defer:NO];
#elif defined(GAME_UNICORN)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_gamepad_start();
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* BY3_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("BY3_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
  CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k);
  window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,ww,wh) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
#elif defined(GAME_WONDER)
  {const char *commit=getenv("TOTK_SOURCE_COMMIT");fprintf(stderr,"[totk] built from commit %s\n",commit&&*commit?commit:"(not recorded)");}
#ifdef GAME_BOTW
  if(totk_sr_start)totk_sr_start("botw",TOTK_GAME_VERSION);   /* TOTK_STATE_REPORTING=1: starting */
#else
  if(totk_sr_start)totk_sr_start("wonder",TOTK_GAME_VERSION);   /* Super Mario Bros. Wonder, not Tears of the Kingdom (after PR #1211) */
#endif
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_mouse_set_hook(front_mouse_update);
  runtime_gamepad_start();
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
  CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k);
  window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,ww,wh) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
#elif defined(GAME_XC3)
  {const char *commit=getenv("TOTK_SOURCE_COMMIT");fprintf(stderr,"[totk] built from commit %s\n",commit&&*commit?commit:"(not recorded)");}
#ifdef GAME_BOTW
  if(totk_sr_start)totk_sr_start("botw",TOTK_GAME_VERSION);   /* TOTK_STATE_REPORTING=1: starting */
#else
  if(totk_sr_start)totk_sr_start("totk",TOTK_GAME_VERSION);
#endif
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_mouse_set_hook(front_mouse_update);
#elif defined(GAME_SSBU)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_mouse_set_hook(front_mouse_update);
#elif defined(GAME_TMNT)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
 gameActivity=[NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep|NSActivityLatencyCritical reason:@"TMNT frame pacing"];
 tmnt_settings_load();
 const char *profile=getenv("TOTK_PROFILE_DIR");
 if(profile && *profile){
  NSString *contribution=[@(profile) stringByAppendingPathComponent:@GAME_CONTRIB_FILE];
  contribution=totk_inbox_claim(contribution);
  if(contribution){
   setenv("TOTK_SHADER_CONTRIB",contribution.fileSystemRepresentation,1);
   if(totk_inbox_should_ask(contribution)){
    NSAlert *prompt=[NSAlert new];prompt.messageText=totk_inbox_prompt_title();prompt.informativeText=totk_inbox_prompt_text();
    for(NSString *answer in totk_inbox_prompt_answers())[prompt addButtonWithTitle:answer];
    totk_inbox_answer(contribution,[prompt runModal]==NSAlertFirstButtonReturn?TOTK_INBOX_AUTO:TOTK_INBOX_NEVER);
   }
   totk_inbox_start(contribution,@"mac");
  }
 }
 [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *event) {
  if (event.window == tmntSettingsPanel && !tmntSettingsPanel.attachedSheet &&
      tmntSettingsPanel.visible && (event.keyCode == 18 || event.keyCode == 53)) {
   if (!event.isARepeat) tmnt_settings_toggle(); return nil;
  }
  return event;
 }];

  runtime_mouse_set_hook(front_mouse_update);
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
#elif defined(GAME_ALC)
  {const char *commit=getenv("TOTK_SOURCE_COMMIT");fprintf(stderr,"[totk] built from commit %s\n",commit&&*commit?commit:"(not recorded)");}
#ifdef GAME_BOTW
  if(totk_sr_start)totk_sr_start("botw",TOTK_GAME_VERSION);   /* TOTK_STATE_REPORTING=1: starting */
#else
  if(totk_sr_start)totk_sr_start("totk",TOTK_GAME_VERSION);
#endif
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  runtime_mouse_set_hook(front_mouse_update);
#else
#if defined(GAME_ACNH)
  [NSApplication sharedApplication];
  /* TOTK_WINDOW_FLOAT=1 (test scripts only, as Tears of the Kingdom's games/totk/runtime/frontend.m): an accessory app, the only
     kind whose window macOS shows over another app's full screen Space. */
  {const char *e=getenv("TOTK_WINDOW_FLOAT");[NSApp setActivationPolicy:e&&!strcmp(e,"1")?NSApplicationActivationPolicyAccessory:NSApplicationActivationPolicyRegular];}
#elif defined(GAME_KIRBY)
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
#else
  {const char *commit=getenv("TOTK_SOURCE_COMMIT");fprintf(stderr,"[totk] built from commit %s\n",commit&&*commit?commit:"(not recorded)");}
#if defined(GAME_MK8DX)
  [NSApplication sharedApplication];
  /* TOTK_WINDOW_FLOAT=1, as Tears of the Kingdom's front end: an accessory app (no Dock icon), the only kind whose window
     macOS shows over another app's full screen Space; a regular app's floating window stays covered there. Both race runs
     of 2026-12-09 night (seed-in-place-2, -3) had the window covered while the user worked full screen, and its present
     fell back to taking drawables itself (20 ms frames on the 100 Hz screen) for the race. */
  {const char *e=getenv("TOTK_WINDOW_FLOAT");[NSApp setActivationPolicy:e&&!strcmp(e,"1")?NSApplicationActivationPolicyAccessory:NSApplicationActivationPolicyRegular];}
#else
  [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
#endif
  runtime_mouse_set_hook(front_mouse_update);
#endif
#endif
#endif
  runtime_gamepad_start();
#if defined(GAME_OT0)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* OT0_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("OT0_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
#elif defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
#elif defined(GAME_PSV)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* PSV_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* PSV_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("PSV_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("PSV_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
#elif defined(GAME_PLA)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* PLA_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("PLA_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
#else
#if defined(GAME_BY3)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* BY3_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("BY3_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
#elif defined(GAME_ALC)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
#elif defined(GAME_DREAD)
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* DREAD_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("DREAD_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
#elif defined(GAME_EOW)
  /* Default window: the docked output size, 1920x1080 in the screen's own pixels (960x540 points on a 2x Retina screen),
     so the window shows the picture pixel for pixel instead of stretching it (as games/acnh, 2026-11-17); scaled down,
     16:9 kept, when the screen's visible area is smaller. Resizing or full screen still scales the picture. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* EOW_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("EOW_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat backing=screen&&screen.backingScaleFactor>0?screen.backingScaleFactor:1,ww=1920/backing,wh=1080/backing;
#elif defined(GAME_XCX)
  /* Start at 1280x720 points, fitting smaller screens. Retina/full screen still
     uses at most a 1920x1080 drawable. TOTK_WINDOW_SIZE overrides window points. */
  /* XCX_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("XCX_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1280,wh=720;
#else
#if defined(GAME_ACNH)
  /* Default window: the docked output size, 1920x1080 in the screen's own pixels (960x540 points on a 2x Retina screen),
     so the window shows the game picture pixel for pixel instead of stretching 1080p over a larger drawable (reported on
     3.0.3, 2026-11-17: a 2940x1648 drawable for the 1920x1080 picture). Scaled down, 16:9 kept, when the screen's visible
     area is smaller. Resizing or full screen still scales the picture (MetalFX in the settings panel sharpens that). */
#else
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
#endif
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  /* BY3_DISPLAY=<n> (the launcher's monitor choice): NSScreen.screens[n] holds the window, and full screen opens there. */
  NSScreen *screen=NSScreen.mainScreen;
  {const char *d=getenv("BY3_DISPLAY");NSArray<NSScreen *> *all=NSScreen.screens;if(d&&*d){unsigned long i=strtoul(d,NULL,10);if(i<all.count)screen=all[i];}}
#if defined(GAME_ACNH)
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat backing=screen&&screen.backingScaleFactor>0?screen.backingScaleFactor:1,ww=1920/backing,wh=1080/backing;
#else
  NSRect vis=screen?screen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
#endif
#endif
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
#endif
  CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k);
  window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,ww,wh) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
#endif
  window.releasedWhenClosed=NO;   /* a close that waits for a save (windowWillClose) must not free the window the static pointer still holds */
#if defined(GAME_MVDK) || defined(GAME_WONDER)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@GAME_NAME "  Mac — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);runtime_aspect_view(ww,wh);
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=metalLayer;
#elif defined(GAME_LM3)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Luigi's Mansion 3  Mac — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;NSApp.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=[CALayer layer];window.contentView.layer.backgroundColor=NSColor.blackColor.CGColor;[window.contentView.layer addSublayer:metalLayer];
#elif defined(GAME_ORI)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"%@  Mac — Ver. %s",@(GAME_NAME),TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;NSApp.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=[CALayer layer];window.contentView.layer.backgroundColor=NSColor.blackColor.CGColor;[window.contentView.layer addSublayer:metalLayer];
#elif defined(GAME_TOMODACHI)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@"测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭",owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:"代理测试"]:[NSString stringWithFormat:@"%s  Mac — Ver. %s",NATIVE_GAME_TITLE,TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  if (true_full) { window.level=NSMainMenuWindowLevel+1; window.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle|NSWindowCollectionBehaviorFullScreenAuxiliary; }
  else window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.backgroundColor=[NSColor blackColor];   /* 窗口/图层默认白底会在 drawable 未呈现时闪一下；黑底不透明，激活/遮挡回来不再白闪 */
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
  metalLayer.opaque=YES;metalLayer.backgroundColor=[NSColor blackColor].CGColor;
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=metalLayer;
#elif defined(GAME_UNICORN)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Unicorn Overlord  Mac — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=metalLayer;
#else
#if defined(GAME_OT0)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Octopath Traveler 0 — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
#elif defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@GAME_NAME "  Mac — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);runtime_aspect_view(ww,wh);
#elif defined(GAME_PSV)
  /* An agent's test game (PSV_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("PSV_SLOT_OWNER"),*purpose=getenv("PSV_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(PSV_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,PSV_GAME_VERSION,purpose&&*purpose?purpose:PSV_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Pokémon Violet — Ver. %s",PSV_GAME_VERSION];
  windowDelegate=[PSVWindowDelegate new];window.delegate=windowDelegate;
  front_install_menu();
  settings_restore();   /* settings.txt: frame lock and MetalFX before the first frame */
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[PSVInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
#elif defined(GAME_PLA)
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Pokémon Legends: Arceus  Mac — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
  /* TOTK_WINDOW_FLOAT=1: the window floats above the user's other windows, so their work does not cover it (macOS stops the
     display link of a covered window and the game's presents stop with it: a test's frames would say nothing). */
  {const char *e=getenv("TOTK_WINDOW_FLOAT");if(e&&!strcmp(e,"1")){window.level=NSFloatingWindowLevel;window.collectionBehavior|=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;}}
#elif defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
  /* TOTK_WINDOW_FLOAT=1 (test scripts only, as in Tears of the Kingdom's front end): the window floats above the user's other
     windows and on every Space, in the screen's top-right corner. A covered window gets no presents, so a test's frames on
     screen say nothing: both race runs of 9 December (second-start-2, third-start-1) were covered from start to end. */
  {const char *e=getenv("TOTK_WINDOW_FLOAT");if(e&&!strcmp(e,"1")){window.level=NSFloatingWindowLevel;window.collectionBehavior|=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;}}   /* also over another app in full screen */
#endif
#endif
#endif
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
#if defined(GAME_BY3)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Bayonetta 3  Mac — Ver. %s",TOTK_GAME_VERSION];
#elif defined(GAME_ALC)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@GAME_NAME "  Mac — Ver. %s",TOTK_GAME_VERSION];
#elif defined(GAME_DREAD)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Metroid Dread  Mac — Ver. %s",TOTK_GAME_VERSION];
#elif defined(GAME_EOW)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Zelda: Echoes of Wisdom  Mac — Ver. %s",TOTK_GAME_VERSION];
#elif defined(GAME_XCX)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Xenoblade Chronicles X Experiment  Mac — Ver. %s",TOTK_GAME_VERSION];
#else
#if defined(GAME_ACNH)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Animal Crossing: New Horizons — Ver. %s",TOTK_GAME_VERSION];
#elif defined(GAME_KIRBY)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Kirby and the Forgotten Land — Ver. %s",TOTK_GAME_VERSION];
#else
  /* the update the app was built from (the app launcher sets it; 1.3.0 and 1.4.1 share their executables) */
  const char *version=getenv("ODYSSEY_GAME_VERSION");if(!version||!*version)version=TOTK_GAME_VERSION;
#if defined(GAME_ODYSSEY)
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,version,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@"Super Mario Odyssey Mac — Ver. %s",version];
#else
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,version,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@GAME_NAME " Mac — Ver. %s",version];
#endif
#endif
#endif
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  front_install_menu();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
#else
#if defined(GAME_ACNH)
  front_install_menu();front_start_cursor_hiding();
  if(window.level!=NSFloatingWindowLevel)window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;   /* a floating test window is an auxiliary one */
#elif defined(GAME_KIRBY)
  front_install_menu();front_start_cursor_hiding();
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
#else
  [NSNotificationCenter.defaultCenter addObserver:windowDelegate selector:@selector(screenParametersChanged:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
  front_install_menu();
#if defined(GAME_MK8DX)
  if(window.level!=NSFloatingWindowLevel)window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;   /* a floating test window is an auxiliary one */
#else
  window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;
#endif
#endif
#endif
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
#elif defined(GAME_ALC)
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);runtime_aspect_view(ww,wh);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);
#else
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;metalLayer.drawableSize=CGSizeMake(ww,wh);runtime_aspect_view(ww,wh);
#endif
#endif
#endif
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=metalLayer;
#endif
  bootOverlay=[[NSView alloc] initWithFrame:window.contentView.bounds];bootOverlay.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
  bootOverlay.wantsLayer=YES;bootOverlay.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:1].CGColor;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动海拉鲁","Starting Hyrule"))];
#elif defined(GAME_LM3) || defined(GAME_ORI)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动","Starting"))];
#elif defined(GAME_TOMODACHI)
  bootStage=[NSTextField labelWithString:@"正在启动海拉鲁"];
#elif defined(GAME_UNICORN)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动圣兽之王","Starting Unicorn Overlord"))];
#else
#if defined(GAME_OT0)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Octopath Traveler 0","Starting Octopath Traveler 0"))];
#elif defined(GAME_SSBU) || defined(GAME_XC3)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动海拉鲁","Starting Hyrule"))];
#elif defined(GAME_PSV)
  bootStage=[NSTextField labelWithString:@(PSV_UI("正在启动 宝可梦 紫","Starting Pokémon Violet"))];
#elif defined(GAME_PLA)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Pokémon Legends: Arceus","Starting Pokémon Legends: Arceus"))];
#elif defined(GAME_TMNT)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动忍者神龟","Starting Teenage Mutant Ninja Turtles"))];
#else
#if defined(GAME_BY3)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Bayonetta 3","Starting Bayonetta 3"))];
#elif defined(GAME_ALC)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动海拉鲁","Starting Hyrule"))];
#elif defined(GAME_DREAD)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Metroid Dread","Starting Metroid Dread"))];
#elif defined(GAME_EOW)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 塞尔达传说 智慧的再现","Starting The Legend of Zelda: Echoes of Wisdom"))];
#elif defined(GAME_XCX)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Xenoblade Chronicles X Experiment","Starting Xenoblade Chronicles X Experiment"))];
#else
#if defined(GAME_ACNH)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Animal Crossing: New Horizons","Starting Animal Crossing: New Horizons"))];
#elif defined(GAME_KIRBY)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Kirby and the Forgotten Land","Starting Kirby and the Forgotten Land"))];
#else
#if defined(GAME_ODYSSEY)
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 Super Mario Odyssey","Starting Super Mario Odyssey"))];
#else
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动 " GAME_NAME,"Starting " GAME_NAME))];
#endif
#endif
#endif
#endif
#endif
  bootStage.font=[NSFont systemFontOfSize:25 weight:NSFontWeightSemibold];bootStage.textColor=NSColor.whiteColor;
  bootStage.alignment=NSTextAlignmentCenter;bootStage.frame=NSMakeRect(0,wh/2+20,ww,40);bootStage.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
  bootDetail=[NSTextField labelWithString:@(TOTK_UI("正在准备游戏环境","Preparing the game environment"))];
#elif defined(GAME_TOMODACHI)
  bootDetail=[NSTextField labelWithString:@"正在准备游戏环境"];
#else
#if defined(GAME_PSV)
  bootDetail=[NSTextField labelWithString:@(PSV_UI("正在准备游戏环境","Preparing the game environment"))];
#else
  bootDetail=[NSTextField labelWithString:@(TOTK_UI("正在准备游戏环境","Preparing the game environment"))];
#endif
#endif
  bootDetail.font=[NSFont systemFontOfSize:14];bootDetail.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];
  bootDetail.alignment=NSTextAlignmentCenter;bootDetail.frame=NSMakeRect(0,wh/2-20,ww,28);bootDetail.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
  bootProgress=[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(ww/2-140,wh/2-55,280,10)];
  bootProgress.minValue=0;bootProgress.maxValue=100;bootProgress.indeterminate=YES;bootProgress.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  [bootOverlay addSubview:bootStage];[bootOverlay addSubview:bootDetail];[bootOverlay addSubview:bootProgress];
  [window.contentView addSubview:bootOverlay];[bootProgress startAnimation:nil];
#if defined(GAME_MVDK)
  front_menubar_fps();
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"mvdk", mng_active_version());
#elif defined(GAME_LM3)
  settings_restore_start();
  settings_controller_start();
  runtime_capture_set_hook(screenshot_request);   /* the controller's capture button, P, a held button: a picture of the game (screenshot.h) */
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, kept in fps-graph.txt next to controls.txt ("on" / "off", default off). */
  {char word[16];if(runtime_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!strncmp(word,"on",2);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];
  cheatPanel=[[TOTKCheatPanel alloc] initWithFrame:NSZeroRect];cheatPanel.hidden=YES;cheatPanel.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  [window.contentView addSubview:cheatPanel];runtime_gamepad_set_overlay(cheat_panel_pad);
  [window center];
  front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"lm3", mng_active_version());
  totk_board_start();   /* the leaderboard's rounds (board_upload.h): nothing is sent unless the player turned 我要上榜 on */
#if defined(TOTK_SCREENSHOT_WINDOW)
  totk_screenshot_shared=totk_shot_queue;totk_shot_start();   /* 截图分享 (shot_upload.h): off unless the player turned it on */
#endif
#elif defined(GAME_ORI)
  if(hud_compact()){shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
  [(TOTKShortcutHelp *)shortcutHelp position];dave_sync_hud_visibility();}
#else
  [(TOTKShortcutHelp *)shortcutHelp position];}
#endif
  cheatPanel=[[TOTKCheatPanel alloc] initWithFrame:NSZeroRect];cheatPanel.hidden=YES;cheatPanel.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  [window.contentView addSubview:cheatPanel];runtime_gamepad_set_overlay(cheat_panel_pad);
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
  /* Forked translucent glass Settings panel (key 1 / Cmd+,): replaces the old top-left button. */
  [window.contentView addSubview:daveSettingsPanel positioned:NSWindowAbove relativeTo:bootOverlay];
  [daveSettingsPanel positionInWindow];
#else
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  NSButton *controlButton=[NSButton buttonWithTitle:@(TOTK_UI("控制菜单","Game Controls")) target:displaySettings action:@selector(showSettings:)];
  controlButton.frame=NSMakeRect(14,wh-46,120,30);controlButton.autoresizingMask=NSViewMaxXMargin|NSViewMinYMargin;
  [window.contentView addSubview:controlButton positioned:NSWindowAbove relativeTo:bootOverlay];
#endif
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
#else
  mng_active_start(@"ori", mng_active_version());
#endif
#elif defined(GAME_TOMODACHI)
  /* The FPS counter is drawn into the game picture's top-right corner (with the on-screen size) by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  if (true_full) [window setFrame:display display:YES];
  else if (window_max) [window setFrame:vis display:YES];
  else [window center];
  front_sync_drawable();
  extern void runtime_title_frontend_ready(void *) __attribute__((weak_import));
  if(runtime_title_frontend_ready)runtime_title_frontend_ready((__bridge void *)window);
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"tomodachi", mng_active_version());
#elif defined(GAME_UNICORN)
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"unicorn", mng_active_version());
  /* BY3_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("BY3_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#elif defined(GAME_WONDER)
  front_menubar_fps();
  settings_restore_start();
  settings_controller_start();
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, kept in fps-graph.txt next to controls.txt ("on" / "off", default off). */
  {char word[16];if(runtime_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!strncmp(word,"on",2);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"wonder", mng_active_version());
  front_sr_view();
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;front_sr_view();}];   /* a refresh rate changed on the same screen */
#else
#if defined(GAME_OT0)
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"ot0", mng_active_version());
  /* OT0_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("OT0_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#elif defined(GAME_XC3)
  front_menubar_fps();
  settings_restore_start();
  settings_controller_start();
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, one for both games (user 2026-10-29: "改成两个游戏共用 默认打开"): fps-graph.txt
     in the folder above the game's ("on" / "off"), on when there is none. */
  {char word[16];fpsGraphEnabled=1;if(runtime_shared_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!!strncmp(word,"off",3);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"xc3", mng_active_version());
  front_sr_view();
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;front_sr_view();}];   /* a refresh rate changed on the same screen */
#elif defined(GAME_PSV)
  shortcutHelp=[[PSVShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(PSVShortcutHelp *)shortcutHelp position];
  settings_restore_overlay();
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with PSV_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"pokesv", mng_active_version());
  /* PSV_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("PSV_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#elif defined(GAME_PLA)
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"pla", mng_active_version());
  /* PLA_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("PLA_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#elif defined(GAME_SSBU)
  front_menubar_fps();
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  mng_active_start(@"ssbu", mng_active_version());
#elif defined(GAME_TMNT)
  tmnt_settings_restore_window();front_menubar_fps();
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
  if(getenv("TMNT_HIDE_WINDOW")){
    /* Background diagnostics never take focus or expose the boot window. This
       changes presentation only; the guest and GPU still run normally. */
    window.alphaValue=0.0;window.ignoresMouseEvents=YES;[window orderBack:nil];
  }else if(assume_focus()){[window orderFrontRegardless];}
  else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}
  mng_active_start(@"tmnt", mng_active_version());
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
#elif defined(GAME_ALC)
  front_menubar_fps();
  settings_restore_start();
  settings_controller_start();
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, one for both games (user 2026-10-29: "改成两个游戏共用 默认打开"): fps-graph.txt
     in the folder above the game's ("on" / "off"), on when there is none. */
  {char word[16];fpsGraphEnabled=1;if(runtime_shared_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!!strncmp(word,"off",3);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
#elif defined(GAME_EOW)
  settings_restore_start();
  settings_controller_start();
  runtime_capture_set_hook(screenshot_request);   /* the controller's capture button, P, a held button: a picture of the game (screenshot.h) */
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, kept in fps-graph.txt next to controls.txt ("on" / "off", default off). */
  {char word[16];if(runtime_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!strncmp(word,"on",2);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
#else
#if defined(GAME_ACNH)
  settings_restore_start();
  settings_controller_start();
  runtime_capture_set_hook(screenshot_request);   /* the controller's capture button, P, a held button: a picture of the game (screenshot.h) */
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, kept in fps-graph.txt next to controls.txt ("on" / "off", default off). */
  {char word[16];if(runtime_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!strncmp(word,"on",2);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
#elif defined(GAME_KIRBY)
  shortcutHelp=[[TOTKShortcutHelp alloc] initWithFrame:NSZeroRect];shortcutHelp.autoresizingMask=hud_compact()?NSViewMinXMargin|NSViewMinYMargin:NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  /* Keep discovery/warm-up visible; the help appears after the opaque boot
     overlay is hidden. Key 1 still controls its requested visibility. */
  [window.contentView addSubview:shortcutHelp positioned:NSWindowBelow relativeTo:bootOverlay];
  [(TOTKShortcutHelp *)shortcutHelp position];
  {NSUserDefaults *d=NSUserDefaults.standardUserDefaults;int m=[d objectForKey:@"KirbyOverlays"]?(int)[d integerForKey:@"KirbyOverlays"]:1;
   if(m<0||m>2)m=1;fps_overlay_set_hud_mode(m);shortcutHelp.hidden=m==0||(m==2&&!hud_compact());}
  front_menubar_fps();
  /* The FPS, shader and load lines: in the corner panel above (compact HUD), or with TOTK_HUD=corners drawn into the game picture's corners by the present encoder (gfx/nvn/fps_overlay.c). */
  [window makeFirstResponder:window.contentView];
  {NSRect f=window.frame;f.origin.x=NSMidX(vis)-f.size.width/2;f.origin.y=NSMidY(vis)-f.size.height/2;[window setFrame:f display:NO];}   /* centred on the chosen screen */
  front_sync_drawable();
#else
  front_menubar_fps();
  settings_restore_start();
  settings_controller_start();
  runtime_capture_set_hook(screenshot_request);   /* the controller's capture button, P, a held button: a picture of the game (screenshot.h) */
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  TOTKHudBox *box=[[TOTKHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, kept in fps-graph.txt next to controls.txt ("on" / "off", default off). */
  {char word[16];if(runtime_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!strncmp(word,"on",2);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
#if defined(GAME_MK8DX)
  [window makeFirstResponder:window.contentView];[window center];
  if(window.level==NSFloatingWindowLevel){NSRect f=window.frame;[window setFrameOrigin:NSMakePoint(NSMaxX(vis)-f.size.width,NSMaxY(vis)-f.size.height)];}   /* TOTK_WINDOW_FLOAT: top-right corner */
  front_sync_drawable();
#else
  [window makeFirstResponder:window.contentView];[window center];front_sync_drawable();
#endif
#endif
#endif
  if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
#if defined(GAME_BY3)
  mng_active_start(@"by3", mng_active_version());
  /* BY3_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("BY3_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#elif defined(GAME_ALC)
  mng_active_start(@"alc", mng_active_version());
  front_sr_view();
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;front_sr_view();}];   /* a refresh rate changed on the same screen */
#elif defined(GAME_DREAD)
  mng_active_start(@"dread", mng_active_version());
  /* DREAD_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("DREAD_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#elif defined(GAME_EOW)
  mng_active_start(@"eow", mng_active_version());
  /* EOW_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("EOW_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
  totk_board_start();   /* the leaderboard's rounds (board_upload.h): nothing is sent unless the player turned 我要上榜 on */
#if defined(TOTK_SCREENSHOT_WINDOW)
  totk_screenshot_shared=totk_shot_queue;totk_shot_start();   /* 截图分享 (shot_upload.h): off unless the player turned it on */
#endif
#elif defined(GAME_XCX)
  mng_active_start(@"xcx", mng_active_version());
  /* XCX_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("XCX_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#else
#if defined(GAME_ACNH)
  mng_active_start(@"acnh", mng_active_version());
  /* BY3_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("BY3_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
  totk_board_start();   /* the leaderboard's rounds (board_upload.h): nothing is sent unless the player turned 我要上榜 on */
#if defined(TOTK_SCREENSHOT_WINDOW)
  totk_screenshot_shared=totk_shot_queue;totk_shot_start();   /* 截图分享 (shot_upload.h): off unless the player turned it on */
#endif
#elif defined(GAME_KIRBY)
  mng_active_start(@"kirby", mng_active_version());
  /* BY3_FULLSCREEN=1 (the launcher's "Full screen"): macOS full screen from the start; the green button or ⌃⌘F leaves it. */
  {const char *fs=getenv("BY3_FULLSCREEN");if(fs&&!strcmp(fs,"1"))dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});}
#else
#if defined(GAME_ODYSSEY)
  mng_active_start(@"odyssey", mng_active_version());
#elif defined(GAME_MK8DX)
  mng_active_start(@"mk8dx", mng_active_version());
#else
#if defined(GAME_P5R)
  mng_active_start(@"p5r", mng_active_version());
#elif defined(GAME_W3)
  mng_active_start(@"w3", mng_active_version());
#else
#if defined(GAME_HWDEX)
  mng_active_start(@"hwdex", mng_active_version());
#else
  mng_active_start(@"aocx", mng_active_version());
#endif
#endif
#endif
  totk_board_start();   /* the leaderboard's rounds (board_upload.h): nothing is sent unless the player turned 我要上榜 on */
#if defined(TOTK_SCREENSHOT_WINDOW)
  totk_screenshot_shared=totk_shot_queue;totk_shot_start();   /* 截图分享 (shot_upload.h): off unless the player turned it on */
#endif
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;front_sync_drawable();}];
#endif
#endif
#endif
#endif
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC),dispatch_get_main_queue(),^{note_occlusion(" 3 s after opening");});
  atomic_store(&focused,1);
#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
  if(CVDisplayLinkCreateWithActiveCGDisplays(&displayLink)||CVDisplayLinkSetOutputCallback(displayLink,vsync_callback,NULL)||CVDisplayLinkStart(displayLink))runtime_fail("native display link initialization");
#elif defined(GAME_LM3) || defined(GAME_ORI)
  displayWindowFrame=window.frame;display_apply_mode();
  if(CVDisplayLinkCreateWithActiveCGDisplays(&displayLink)||CVDisplayLinkSetOutputCallback(displayLink,vsync_callback,NULL)||CVDisplayLinkStart(displayLink))runtime_fail("native display link initialization");
#else
#if defined(GAME_OT0)
  if(CVDisplayLinkCreateWithActiveCGDisplays(&displayLink)||CVDisplayLinkSetOutputCallback(displayLink,vsync_callback,NULL)||CVDisplayLinkStart(displayLink)){
   if(displayLink){CVDisplayLinkRelease(displayLink);displayLink=NULL;}
   fprintf(stderr,"[totk] no active display (screen locked or asleep, or lid closed): vsync from a 60 Hz timer\n");
   vsyncTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0));
   if(!vsyncTimer)runtime_fail("vsync timer");
   dispatch_source_set_timer(vsyncTimer,dispatch_time(DISPATCH_TIME_NOW,0),NSEC_PER_SEC/60,NSEC_PER_SEC/2000);
   dispatch_source_set_event_handler(vsyncTimer,^{vsync_tick();});
   dispatch_resume(vsyncTimer);
  }
#elif defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
  if(CVDisplayLinkCreateWithActiveCGDisplays(&displayLink)||CVDisplayLinkSetOutputCallback(displayLink,vsync_callback,NULL)||CVDisplayLinkStart(displayLink))runtime_fail("native display link initialization");
#elif defined(GAME_PSV)
  if(CVDisplayLinkCreateWithActiveCGDisplays(&displayLink)||CVDisplayLinkSetOutputCallback(displayLink,vsync_callback,NULL)||CVDisplayLinkStart(displayLink)){
   if(displayLink){CVDisplayLinkRelease(displayLink);displayLink=NULL;}
   fprintf(stderr,"[psv] no active display (screen locked or asleep, or lid closed): vsync from a 60 Hz timer\n");
   vsyncTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0));
   if(!vsyncTimer)runtime_fail("vsync timer");
   dispatch_source_set_timer(vsyncTimer,dispatch_time(DISPATCH_TIME_NOW,0),NSEC_PER_SEC/60,NSEC_PER_SEC/2000);
   dispatch_source_set_event_handler(vsyncTimer,^{vsync_tick();});
   dispatch_resume(vsyncTimer);
  }
#else
  if(CVDisplayLinkCreateWithActiveCGDisplays(&displayLink)||CVDisplayLinkSetOutputCallback(displayLink,vsync_callback,NULL)||CVDisplayLinkStart(displayLink))runtime_fail("native display link initialization");
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
  front_sync_drawable();   /* the link exists now: point it at the window's screen (the call above came before it) */
#endif
#endif
#endif
#endif
  pthread_t guest;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,8*1024*1024);int err=pthread_create(&guest,&attr,guest_main,(void *)callback);pthread_attr_destroy(&attr);if(err)runtime_fail("native game thread creation");
  mng_game_window_runs();[NSApp run];runtime_fail("native event loop returned unexpectedly");
 }
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN)
/* Text entry for the game (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c; on the Switch a keyboard applet takes the screen).
   User, 2026-10-17: no on-screen keyboard, just the Mac keyboard. A bar at the bottom of the game window shows the game's
   prompt and one text field (input methods work); Return confirms, Escape cancels. Characters the game disallows and text
   beyond its length limit are removed as they are typed (the caller checks again). The calling guest thread waits on a
   semaphore; the game's keys are cleared while the bar has the keyboard. */
@interface TOTKTextBar:NSView<NSTextFieldDelegate>
@property(strong) NSTextField *field;
@property int maxUnits,minUnits,digitsOnly;
@property uint32_t disabled;
@property(copy) void(^done)(NSString *text);   /* nil: cancelled */
-(void)refilter;
@end
@implementation TOTKTextBar
-(BOOL)allowed:(unichar)c{
 BOOL digit=c>='0'&&c<='9';uint32_t d=self.disabled;
 if(self.digitsOnly&&!digit)return NO;
 if(c<0x20||c==0x7f)return NO;
 if((d&1u<<1&&c==' ')||(d&1u<<2&&c=='@')||(d&1u<<3&&c=='%')||(d&1u<<4&&c=='/')||(d&1u<<5&&c=='\\')||(d&1u<<6&&digit))return NO;
 return YES;
}
-(void)controlTextDidChange:(NSNotification *)n{(void)n;[self refilter];}
-(void)refilter{
 NSText *ed=self.field.currentEditor;if([ed isKindOfClass:NSTextView.class]&&((NSTextView *)ed).hasMarkedText)return;   /* still composing */
 NSString *s=self.field.stringValue;NSMutableString *t=[NSMutableString string];
 [s enumerateSubstringsInRange:NSMakeRange(0,s.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *sub,NSRange r,NSRange er,BOOL *stop){
  (void)r;(void)er;
  if(sub.length==1&&![self allowed:[sub characterAtIndex:0]])return;
  if(self.maxUnits>0&&t.length+sub.length>(NSUInteger)self.maxUnits){*stop=YES;return;}
  [t appendString:sub];}];
 if(![t isEqualToString:s]){self.field.stringValue=t;NSBeep();}
}
-(void)finish:(NSString *)text{void(^d)(NSString *)=self.done;self.done=nil;if(d)d(text);}
-(BOOL)control:(NSControl *)c textView:(NSTextView *)tv doCommandBySelector:(SEL)sel{
 (void)c;(void)tv;
 if(sel==@selector(insertNewline:)){[self refilter];NSString *s=self.field.stringValue;
  if((NSInteger)s.length<self.minUnits||!s.length){NSBeep();return YES;}[self finish:s];return YES;}
 if(sel==@selector(cancelOperation:)){[self finish:nil];return YES;}
 return NO;
}
@end
static __weak TOTKTextBar *openBar;   /* main thread only */
#elif defined(GAME_TOMODACHI)
/* Text entry for the game (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c; on the Switch a keyboard applet takes the screen).
   User, 2026-10-17: no on-screen keyboard, just the Mac keyboard. A bar at the bottom of the game window shows the game's
   prompt and one text field (input methods work); Return confirms, Escape cancels. Characters the game disallows and text
   beyond its length limit are removed as they are typed (the caller checks again). The calling guest thread waits on a
   semaphore; the game's keys are cleared while the bar has the keyboard. */
@interface TOTKTextBar:NSView<NSTextFieldDelegate>
@property(strong) NSTextField *field;
@property int maxUnits,minUnits,digitsOnly;
@property uint32_t disabled;
@property(assign) void *requestContext;
@property(copy) void(^done)(NSString *text);   /* nil: cancelled */
@property(copy) void(^changed)(NSString *text);
-(void)refilter;
@end
@implementation TOTKTextBar
-(BOOL)allowed:(unichar)c{
 BOOL digit=c>='0'&&c<='9';uint32_t d=self.disabled;
 if(self.digitsOnly&&!digit)return NO;
 if(c<0x20||c==0x7f)return NO;
 if((d&1u<<1&&c==' ')||(d&1u<<2&&c=='@')||(d&1u<<3&&c=='%')||(d&1u<<4&&c=='/')||(d&1u<<5&&c=='\\')||(d&1u<<6&&digit))return NO;
 return YES;
}
-(void)controlTextDidChange:(NSNotification *)n{(void)n;[self refilter];}
-(void)refilter{
 NSText *ed=self.field.currentEditor;if([ed isKindOfClass:NSTextView.class]&&((NSTextView *)ed).hasMarkedText)return;   /* still composing */
 NSString *s=self.field.stringValue;NSMutableString *t=[NSMutableString string];
 [s enumerateSubstringsInRange:NSMakeRange(0,s.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *sub,NSRange r,NSRange er,BOOL *stop){
  (void)r;(void)er;
  if(sub.length==1&&![self allowed:[sub characterAtIndex:0]])return;
  if(self.maxUnits>0&&t.length+sub.length>(NSUInteger)self.maxUnits){*stop=YES;return;}
  [t appendString:sub];}];
 if(![t isEqualToString:s]){self.field.stringValue=t;NSBeep();}
 if(self.changed)self.changed(self.field.stringValue);
}
-(void)finish:(NSString *)text{void(^d)(NSString *)=self.done;self.done=nil;if(d)d(text);}
-(BOOL)control:(NSControl *)c textView:(NSTextView *)tv doCommandBySelector:(SEL)sel{
 (void)c;(void)tv;
 if(sel==@selector(insertNewline:)){[self refilter];NSString *s=self.field.stringValue;
  if((NSInteger)s.length<self.minUnits||!s.length){NSBeep();return YES;}[self finish:s];return YES;}
 if(sel==@selector(cancelOperation:)){[self finish:nil];return YES;}
 return NO;
}
@end
static __weak TOTKTextBar *openBar;   /* main thread only */
static void text_focus_restore(void){
 if(openBar && window.isKeyWindow && NSApp.isActive)[window makeFirstResponder:openBar.field];
}
void runtime_front_text_cancel(void *context){
 dispatch_async(dispatch_get_main_queue(), ^{
  TOTKTextBar *bar=openBar;
  if(bar && bar.requestContext==context)[bar finish:nil];
 });
}
#elif defined(GAME_WONDER)
/* AppKit text entry, including controller navigation; independent of the renderer. */
#include "text_keyboard.h"
static __weak TOTKTextBar *openBar;   /* main thread only */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
/* Text entry for the game (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c; on the Switch a keyboard applet takes the screen).
   User, 2026-10-17: no on-screen keyboard, just the Mac keyboard. A bar at the bottom of the game window shows the game's
   prompt and one text field (input methods work); Return confirms, Escape cancels. Characters the game disallows and text
   beyond its length limit are removed as they are typed (the caller checks again). The calling guest thread waits on a
   semaphore; the game's keys are cleared while the bar has the keyboard. */
@interface TOTKTextBar:NSView<NSTextFieldDelegate>
@property(strong) NSTextField *field;
@property int maxUnits,minUnits,digitsOnly;
@property uint32_t disabled;
@property(copy) void(^done)(NSString *text);   /* nil: cancelled */
-(void)refilter;
@end
@implementation TOTKTextBar
-(BOOL)allowed:(unichar)c{
 BOOL digit=c>='0'&&c<='9';uint32_t d=self.disabled;
 if(self.digitsOnly&&!digit)return NO;
 if(c<0x20||c==0x7f)return NO;
 if((d&1u<<1&&c==' ')||(d&1u<<2&&c=='@')||(d&1u<<3&&c=='%')||(d&1u<<4&&c=='/')||(d&1u<<5&&c=='\\')||(d&1u<<6&&digit))return NO;
 return YES;
}
-(void)controlTextDidChange:(NSNotification *)n{(void)n;[self refilter];}
-(void)refilter{
 NSText *ed=self.field.currentEditor;if([ed isKindOfClass:NSTextView.class]&&((NSTextView *)ed).hasMarkedText)return;   /* still composing */
 NSString *s=self.field.stringValue;NSMutableString *t=[NSMutableString string];
 [s enumerateSubstringsInRange:NSMakeRange(0,s.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *sub,NSRange r,NSRange er,BOOL *stop){
  (void)r;(void)er;
  if(sub.length==1&&![self allowed:[sub characterAtIndex:0]])return;
  if(self.maxUnits>0&&t.length+sub.length>(NSUInteger)self.maxUnits){*stop=YES;return;}
  [t appendString:sub];}];
 if(![t isEqualToString:s]){self.field.stringValue=t;NSBeep();}
}
-(void)finish:(NSString *)text{void(^d)(NSString *)=self.done;self.done=nil;if(d)d(text);}
-(BOOL)control:(NSControl *)c textView:(NSTextView *)tv doCommandBySelector:(SEL)sel{
 (void)c;(void)tv;
 if(sel==@selector(insertNewline:)){[self refilter];NSString *s=self.field.stringValue;
  if((NSInteger)s.length<self.minUnits||!s.length){NSBeep();return YES;}[self finish:s];return YES;}
 if(sel==@selector(cancelOperation:)){[self finish:nil];return YES;}
 return NO;
}
@end
static __weak TOTKTextBar *openBar;   /* main thread only */
#elif defined(GAME_XC3)
/* AppKit text entry, including controller navigation; independent of the renderer. */
#include "text_keyboard.h"
static __weak TOTKTextBar *openBar;   /* main thread only */
#elif defined(GAME_PSV)
/* Text entry for the game (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c; on the Switch a keyboard applet takes the screen).
   User, 2026-10-17: no on-screen keyboard, just the Mac keyboard. A bar at the bottom of the game window shows the game's
   prompt and one text field (input methods work); Return confirms, Escape cancels. Characters the game disallows and text
   beyond its length limit are removed as they are typed (the caller checks again). The calling guest thread waits on a
   semaphore; the game's keys are cleared while the bar has the keyboard. */
@interface PSVTextBar:NSView<NSTextFieldDelegate>
@property(strong) NSTextField *field;
@property int maxUnits,minUnits,digitsOnly;
@property uint32_t disabled;
@property(copy) void(^done)(NSString *text);   /* nil: cancelled */
-(void)refilter;
@end
@implementation PSVTextBar
-(BOOL)allowed:(unichar)c{
 BOOL digit=c>='0'&&c<='9';uint32_t d=self.disabled;
 if(self.digitsOnly&&!digit)return NO;
 if(c<0x20||c==0x7f)return NO;
 if((d&1u<<1&&c==' ')||(d&1u<<2&&c=='@')||(d&1u<<3&&c=='%')||(d&1u<<4&&c=='/')||(d&1u<<5&&c=='\\')||(d&1u<<6&&digit))return NO;
 return YES;
}
-(void)controlTextDidChange:(NSNotification *)n{(void)n;[self refilter];}
-(void)refilter{
 NSText *ed=self.field.currentEditor;if([ed isKindOfClass:NSTextView.class]&&((NSTextView *)ed).hasMarkedText)return;   /* still composing */
 NSString *s=self.field.stringValue;NSMutableString *t=[NSMutableString string];
 [s enumerateSubstringsInRange:NSMakeRange(0,s.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *sub,NSRange r,NSRange er,BOOL *stop){
  (void)r;(void)er;
  if(sub.length==1&&![self allowed:[sub characterAtIndex:0]])return;
  if(self.maxUnits>0&&t.length+sub.length>(NSUInteger)self.maxUnits){*stop=YES;return;}
  [t appendString:sub];}];
 if(![t isEqualToString:s]){self.field.stringValue=t;NSBeep();}
}
-(void)finish:(NSString *)text{void(^d)(NSString *)=self.done;self.done=nil;if(d)d(text);}
-(BOOL)control:(NSControl *)c textView:(NSTextView *)tv doCommandBySelector:(SEL)sel{
 (void)c;(void)tv;
 if(sel==@selector(insertNewline:)){[self refilter];NSString *s=self.field.stringValue;
  if((NSInteger)s.length<self.minUnits||!s.length){NSBeep();return YES;}[self finish:s];return YES;}
 if(sel==@selector(cancelOperation:)){[self finish:nil];return YES;}
 return NO;
}
@end
static __weak PSVTextBar *openBar;   /* main thread only */
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
/* Text entry for the game (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c; on the Switch a keyboard applet takes the screen).
   User, 2026-10-17: no on-screen keyboard, just the Mac keyboard. A bar at the bottom of the game window shows the game's
   prompt and one text field (input methods work); Return confirms, Escape cancels. Characters the game disallows and text
   beyond its length limit are removed as they are typed (the caller checks again). The calling guest thread waits on a
   semaphore; the game's keys are cleared while the bar has the keyboard. */
@interface TOTKTextBar:NSView<NSTextFieldDelegate>
@property(strong) NSTextField *field;
@property int maxUnits,minUnits,digitsOnly;
@property uint32_t disabled;
@property(copy) void(^done)(NSString *text);   /* nil: cancelled */
-(void)refilter;
@end
@implementation TOTKTextBar
-(BOOL)allowed:(unichar)c{
 BOOL digit=c>='0'&&c<='9';uint32_t d=self.disabled;
 if(self.digitsOnly&&!digit)return NO;
 if(c<0x20||c==0x7f)return NO;
 if((d&1u<<1&&c==' ')||(d&1u<<2&&c=='@')||(d&1u<<3&&c=='%')||(d&1u<<4&&c=='/')||(d&1u<<5&&c=='\\')||(d&1u<<6&&digit))return NO;
 return YES;
}
-(void)controlTextDidChange:(NSNotification *)n{(void)n;[self refilter];}
-(void)refilter{
 NSText *ed=self.field.currentEditor;if([ed isKindOfClass:NSTextView.class]&&((NSTextView *)ed).hasMarkedText)return;   /* still composing */
 NSString *s=self.field.stringValue;NSMutableString *t=[NSMutableString string];
 [s enumerateSubstringsInRange:NSMakeRange(0,s.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *sub,NSRange r,NSRange er,BOOL *stop){
  (void)r;(void)er;
  if(sub.length==1&&![self allowed:[sub characterAtIndex:0]])return;
  if(self.maxUnits>0&&t.length+sub.length>(NSUInteger)self.maxUnits){*stop=YES;return;}
  [t appendString:sub];}];
 if(![t isEqualToString:s]){self.field.stringValue=t;NSBeep();}
}
-(void)finish:(NSString *)text{void(^d)(NSString *)=self.done;self.done=nil;if(d)d(text);}
-(BOOL)control:(NSControl *)c textView:(NSTextView *)tv doCommandBySelector:(SEL)sel{
 (void)c;(void)tv;
 if(sel==@selector(insertNewline:)){[self refilter];NSString *s=self.field.stringValue;
  if((NSInteger)s.length<self.minUnits||!s.length){NSBeep();return YES;}[self finish:s];return YES;}
 if(sel==@selector(cancelOperation:)){[self finish:nil];return YES;}
 return NO;
}
@end
#elif defined(GAME_ALC)
/* AppKit text entry, including controller navigation; independent of the renderer. */
#include "text_keyboard.h"
#else
#if defined(GAME_ACNH)
/* AppKit text entry, including controller navigation; independent of the renderer. The shared keyboard (as the Zelda
   games): a full-window card with its own keys, the Mac keyboard still first responder for typing, selection, paste and
   IMEs; the caller's guest thread waits on a semaphore, and the game's keys are cleared while it is up. */
#include "text_keyboard.h"
#elif defined(GAME_KIRBY)
/* Text entry for the game (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c; on the Switch a keyboard applet takes the screen).
   User, 2026-10-17: no on-screen keyboard, just the Mac keyboard. A bar at the bottom of the game window shows the game's
   prompt and one text field (input methods work); Return confirms, Escape cancels. Characters the game disallows and text
   beyond its length limit are removed as they are typed (the caller checks again). The calling guest thread waits on a
   semaphore; the game's keys are cleared while the bar has the keyboard. */
@interface TOTKTextBar:NSView<NSTextFieldDelegate>
@property(strong) NSTextField *field;
@property int maxUnits,minUnits,digitsOnly;
@property uint32_t disabled;
@property(copy) void(^done)(NSString *text);   /* nil: cancelled */
-(void)refilter;
@end
@implementation TOTKTextBar
-(BOOL)allowed:(unichar)c{
 BOOL digit=c>='0'&&c<='9';uint32_t d=self.disabled;
 if(self.digitsOnly&&!digit)return NO;
 if(c<0x20||c==0x7f)return NO;
 if((d&1u<<1&&c==' ')||(d&1u<<2&&c=='@')||(d&1u<<3&&c=='%')||(d&1u<<4&&c=='/')||(d&1u<<5&&c=='\\')||(d&1u<<6&&digit))return NO;
 return YES;
}
-(void)controlTextDidChange:(NSNotification *)n{(void)n;[self refilter];}
-(void)refilter{
 NSText *ed=self.field.currentEditor;if([ed isKindOfClass:NSTextView.class]&&((NSTextView *)ed).hasMarkedText)return;   /* still composing */
 NSString *s=self.field.stringValue;NSMutableString *t=[NSMutableString string];
 [s enumerateSubstringsInRange:NSMakeRange(0,s.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *sub,NSRange r,NSRange er,BOOL *stop){
  (void)r;(void)er;
  if(sub.length==1&&![self allowed:[sub characterAtIndex:0]])return;
  if(self.maxUnits>0&&t.length+sub.length>(NSUInteger)self.maxUnits){*stop=YES;return;}
  [t appendString:sub];}];
 if(![t isEqualToString:s]){self.field.stringValue=t;NSBeep();}
}
-(void)finish:(NSString *)text{void(^d)(NSString *)=self.done;self.done=nil;if(d)d(text);}
-(BOOL)control:(NSControl *)c textView:(NSTextView *)tv doCommandBySelector:(SEL)sel{
 (void)c;(void)tv;
 if(sel==@selector(insertNewline:)){[self refilter];NSString *s=self.field.stringValue;
  if((NSInteger)s.length<self.minUnits||!s.length){NSBeep();return YES;}[self finish:s];return YES;}
 if(sel==@selector(cancelOperation:)){[self finish:nil];return YES;}
 return NO;
}
@end
#else
/* AppKit text entry, including controller navigation; independent of the renderer. */
#include "text_keyboard.h"
#endif
#endif
static __weak TOTKTextBar *openBar;   /* main thread only */
#endif
#endif
void runtime_front_text_test(const char *op,const char *text){
 NSString *o=[NSString stringWithUTF8String:op],*t=[NSString stringWithUTF8String:text?text:""]?:@"";
 dispatch_async(dispatch_get_main_queue(), ^{
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
  TOTKTextBar *bar=openBar;if(!bar){fprintf(stderr,"[totk] keyboard test: no text entry bar is open\n");return;}
#else
#if defined(GAME_PSV)
  PSVTextBar *bar=openBar;if(!bar){fprintf(stderr,"[psv] keyboard test: no text entry bar is open\n");return;}
#else
  TOTKTextBar *bar=openBar;if(!bar){fprintf(stderr,"[totk] keyboard test: no text entry bar is open\n");return;}
#endif
#endif
  if([o isEqualToString:@"type"]){bar.field.stringValue=[bar.field.stringValue stringByAppendingString:t];[bar refilter];}
  else if([o isEqualToString:@"enter"])[bar control:bar.field textView:(NSTextView *)bar.field.currentEditor doCommandBySelector:@selector(insertNewline:)];
  else if([o isEqualToString:@"shot"]){   /* the bar as drawn (window screenshots of the game picture do not include AppKit views) */
   NSBitmapImageRep *rep=[bar bitmapImageRepForCachingDisplayInRect:bar.bounds];[bar cacheDisplayInRect:bar.bounds toBitmapImageRep:rep];
   NSData *png=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];BOOL ok=[png writeToFile:t atomically:YES];
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
   fprintf(stderr,"[totk] keyboard test: bar picture %s %s\n",t.UTF8String,ok?"written":"FAILED");return;}
#else
#if defined(GAME_PSV)
   fprintf(stderr,"[psv] keyboard test: bar picture %s %s\n",t.UTF8String,ok?"written":"FAILED");return;}
#else
   fprintf(stderr,"[totk] keyboard test: bar picture %s %s\n",t.UTF8String,ok?"written":"FAILED");return;}
#endif
#endif
  else if([o isEqualToString:@"esc"])[bar control:bar.field textView:(NSTextView *)bar.field.currentEditor doCommandBySelector:@selector(cancelOperation:)];
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
  fprintf(stderr,"[totk] keyboard test: %s -> field \"%s\"\n",o.UTF8String,bar.field.stringValue.UTF8String);
#else
#if defined(GAME_PSV)
  fprintf(stderr,"[psv] keyboard test: %s -> field \"%s\"\n",o.UTF8String,bar.field.stringValue.UTF8String);
#else
  fprintf(stderr,"[totk] keyboard test: %s -> field \"%s\"\n",o.UTF8String,bar.field.stringValue.UTF8String);
#endif
#endif
 });
}
int runtime_front_text_input(const RuntimeTextRequest *req,char *out,size_t out_size){
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
 if(!window||!req||!out||!out_size){fprintf(stderr,"[totk] keyboard: no game window for text entry; cancelled\n");return 0;}
#else
#if defined(GAME_PSV)
 if(!window||!req||!out||!out_size){fprintf(stderr,"[psv] keyboard: no game window for text entry; cancelled\n");return 0;}
#else
 if(!window||!req||!out||!out_size){fprintf(stderr,"[totk] keyboard: no game window for text entry; cancelled\n");return 0;}
#endif
#endif
 NSString *prompt=[NSString stringWithUTF8String:req->prompt?req->prompt:""]?:@"",*initial=[NSString stringWithUTF8String:req->initial?req->initial:""]?:@"";
 int maxU=req->max_units,minU=req->min_units,digits=req->digits_only,secure=req->secure;uint32_t dis=req->disabled;
 __block NSString *result=nil;dispatch_semaphore_t sem=dispatch_semaphore_create(0);
 dispatch_async(dispatch_get_main_queue(), ^{
#if defined(GAME_MVDK)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
  bar.maxUnits=maxU;bar.minUnits=minU;bar.digitsOnly=digits;bar.disabled=dis;
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];textEntryOpen=0;front_mouse_update();dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
  if(window.miniaturized)[window deminiaturize:nil];
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:field];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_LM3)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
  bar.maxUnits=maxU;bar.minUnits=minU;bar.digitsOnly=digits;bar.disabled=dis;
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];runtime_gamepad_text_capture(0);
   [window makeFirstResponder:window.contentView];textEntryOpen=0;dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  if(settingsOpen)settings_show(0);
  runtime_input_clear();runtime_gamepad_text_capture(1);textEntryOpen=1;
  if(window.miniaturized)[window deminiaturize:nil];
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:field];
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
  bar.maxUnits=maxU;bar.minUnits=minU;bar.digitsOnly=digits;bar.disabled=dis;
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
  if(window.miniaturized)[window deminiaturize:nil];
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:field];
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_TOMODACHI)
  if(req->cancelled && req->cancelled(req->context)){dispatch_semaphore_signal(sem);return;}
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
  bar.maxUnits=maxU;bar.minUnits=minU;bar.digitsOnly=digits;bar.disabled=dis;bar.requestContext=req->context;
  if(req->changed){void(*changed)(const char*,void*)=req->changed;void *context=req->context;
   bar.changed=^(NSString *text){changed(text.UTF8String,context);};}
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@"最多 %d 个字 · ",maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@"%@用键盘输入，回车确定，Esc 取消",limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];TOTKTextBar *finished=weakBar;
   if(openBar==finished){openBar=nil;if(window.firstResponder==finished.field || finished.field.currentEditor)[window makeFirstResponder:window.contentView];}
   [finished removeFromSuperview];dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
  /* A game callback may arrive while the user is in another app. Keep the
     bar in this window, without activating, raising or restoring that window. */
  if(!assume_focus())text_focus_restore();
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_WONDER)
  if(openBar){dispatch_semaphore_signal(sem);return;}   /* do not strand an earlier guest request */
  if(settingsOpen)settings_show(0);
  NSView *cv=window.contentView;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:cv.bounds];
  bar.maxUnits=maxU;bar.minUnits=minU;bar.digitsOnly=digits;bar.disabled=dis;
  [bar buildWithPrompt:prompt initial:initial secure:secure];
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];openBar=nil;
   runtime_gamepad_text_capture(0);[window makeFirstResponder:window.contentView];
   textEntryOpen=0;front_mouse_update();dispatch_semaphore_signal(sem);};
  [cv addSubview:bar];openBar=bar;
  runtime_input_clear();
  if(window.miniaturized)[window deminiaturize:nil];
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:bar.field];
  runtime_gamepad_text_capture(1);[bar startController];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
#elif defined(GAME_XC3)
  if(openBar){dispatch_semaphore_signal(sem);return;}   /* do not strand an earlier guest request */
  if(settingsOpen)settings_show(0);
  NSView *cv=window.contentView;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:cv.bounds];
#elif defined(GAME_PSV)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  PSVTextBar *bar=[[PSVTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
#elif defined(GAME_ALC)
  if(openBar){dispatch_semaphore_signal(sem);return;}   /* do not strand an earlier guest request */
  if(settingsOpen)settings_show(0);
  NSView *cv=window.contentView;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:cv.bounds];
#else
#if defined(GAME_KIRBY)
  NSView *cv=window.contentView;CGFloat w=fmin(720,cv.bounds.size.width-40),h=104;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width-w)/2),48,w,h)];
  bar.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMaxYMargin;bar.wantsLayer=YES;bar.layer.cornerRadius=12;
  bar.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:0.92].CGColor;
#else
  if(openBar){dispatch_semaphore_signal(sem);return;}   /* do not strand an earlier guest request */
  if(settingsOpen)settings_show(0);
  NSView *cv=window.contentView;
  TOTKTextBar *bar=[[TOTKTextBar alloc] initWithFrame:cv.bounds];
#endif
#endif
#endif
  bar.maxUnits=maxU;bar.minUnits=minU;bar.digitsOnly=digits;bar.disabled=dis;
#if defined(GAME_OT0) || defined(GAME_PLA)
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
#elif defined(GAME_XC3)
  [bar buildWithPrompt:prompt initial:initial secure:secure];
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];openBar=nil;
   runtime_gamepad_text_capture(0);[window makeFirstResponder:window.contentView];
   textEntryOpen=0;front_mouse_update();dispatch_semaphore_signal(sem);};
  [cv addSubview:bar];openBar=bar;
  runtime_input_clear();
#elif defined(GAME_PSV)
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(PSV_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(PSV_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak PSVTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
  __weak TOTKTextBar *weakBar=bar;
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];textEntryOpen=0;front_mouse_update();dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
#elif defined(GAME_ALC)
  [bar buildWithPrompt:prompt initial:initial secure:secure];
#else
#if defined(GAME_KIRBY)
  NSTextField *label=[NSTextField labelWithString:prompt];label.font=[NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
  label.textColor=NSColor.whiteColor;label.frame=NSMakeRect(18,h-36,w-36,22);label.lineBreakMode=NSLineBreakByTruncatingTail;
  NSString *limit=maxU>0?[NSString stringWithFormat:@(TOTK_UI("最多 %d 个字 · ","Up to %d characters · ")),maxU]:@"";
  NSTextField *hint=[NSTextField labelWithString:[NSString stringWithFormat:@(TOTK_UI("%@用键盘输入，回车确定，Esc 取消","%@Type with the keyboard, Return to confirm, Esc to cancel")),limit]];
  hint.font=[NSFont systemFontOfSize:12];hint.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];hint.alignment=NSTextAlignmentRight;
  hint.frame=NSMakeRect(18,h-36,w-36,20);hint.autoresizingMask=NSViewWidthSizable;
  NSTextField *field=secure?[[NSSecureTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)]:[[NSTextField alloc] initWithFrame:NSMakeRect(18,16,w-36,34)];
  field.font=[NSFont systemFontOfSize:20];field.stringValue=initial;field.delegate=bar;field.bezelStyle=NSTextFieldRoundedBezel;bar.field=field;
#else
  [bar buildWithPrompt:prompt initial:initial secure:secure];
#endif
#endif
  __weak TOTKTextBar *weakBar=bar;
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  runtime_input_clear();
#elif defined(GAME_ALC)
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];openBar=nil;
   runtime_gamepad_text_capture(0);[window makeFirstResponder:window.contentView];
   textEntryOpen=0;front_mouse_update();dispatch_semaphore_signal(sem);};
  [cv addSubview:bar];openBar=bar;
  runtime_input_clear();
#elif defined(GAME_EOW)
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];runtime_gamepad_text_capture(0);
   [window makeFirstResponder:window.contentView];textEntryOpen=0;dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
  if(settingsOpen)settings_show(0);
  runtime_input_clear();runtime_gamepad_text_capture(1);textEntryOpen=1;
#else
#if defined(GAME_KIRBY)
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];[window makeFirstResponder:window.contentView];dispatch_semaphore_signal(sem);};
  [bar addSubview:label];[bar addSubview:hint];[bar addSubview:field];[cv addSubview:bar];openBar=bar;
#else
  bar.done=^(NSString *text){result=[text copy];[weakBar removeFromSuperview];openBar=nil;
   runtime_gamepad_text_capture(0);[window makeFirstResponder:window.contentView];
   textEntryOpen=0;front_mouse_update();dispatch_semaphore_signal(sem);};
  [cv addSubview:bar];openBar=bar;
#endif
  runtime_input_clear();
#endif
#endif
  if(window.miniaturized)[window deminiaturize:nil];
#if defined(GAME_OT0) || defined(GAME_PLA)
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:field];
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_XC3)
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:bar.field];
  runtime_gamepad_text_capture(1);[bar startController];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_PSV)
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:field];
  fprintf(stderr,"[psv] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_SSBU)
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
  [window makeFirstResponder:field];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#elif defined(GAME_TMNT)
  if(!assume_focus()&&!getenv("TMNT_HIDE_WINDOW")){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}
  [window makeFirstResponder:field];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#else
  if(!assume_focus()){[NSApp activateIgnoringOtherApps:YES];[window makeKeyAndOrderFront:nil];}   /* test windows never take the keyboard */
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
  [window makeFirstResponder:field];
#elif defined(GAME_ALC)
  [window makeFirstResponder:bar.field];
  runtime_gamepad_text_capture(1);[bar startController];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
#else
#if defined(GAME_KIRBY)
  [window makeFirstResponder:field];
#else
  [window makeFirstResponder:bar.field];
  runtime_gamepad_text_capture(1);[bar startController];
  textEntryOpen=1;front_mouse_update();   /* the pointer is the player's while typing */
#endif
#endif
  fprintf(stderr,"[totk] keyboard: text entry bar shown (%s)\n",prompt.UTF8String);
#endif
#endif
 });
 dispatch_semaphore_wait(sem,DISPATCH_TIME_FOREVER);
 if(!result)return 0;
 snprintf(out,out_size,"%s",result.UTF8String?result.UTF8String:"");
 return 1;
}
static int viReady;
static unsigned displayIdentity,layerIdentity;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
#elif defined(GAME_PSV)
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[psv] native VI display initialized\n");}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
#else
/* TOTK_HEADLESS (test runs without a window: the game boots on the main thread, loader.c): the picture goes to a layer that
   is in no window, the game's own 1920x1080, so screenshots ("shot", TOTK_INPUT_FILE) and the frame timing still work and
   nothing is drawn on the screen (WindowServer is left alone). */
static void headless_layer(void){
 if(metalLayer||!getenv("TOTK_HEADLESS"))return;
 metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;
 metalLayer.drawableSize=CGSizeMake(1920,1080);metalLayer.framebufferOnly=NO;runtime_aspect_view(1920,1080);
 fprintf(stderr,"[totk] headless: the picture goes to a 1920x1080 layer in no window\n");
 headless_close_setup();
}
static void vi_initialize(void){headless_layer();if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
#endif
#endif
#endif
#endif
#endif
static uint32_t vi_open(void **out){if(!viReady||!out)return 0xf601;*out=&displayIdentity;return 0;}
static uint32_t vi_layer(void **out,void *display){if(!out||display!=&displayIdentity)return 0xf601;*out=&layerIdentity;return 0;}
static uint32_t vi_window(void **out,void *layer){if(!out||layer!=&layerIdentity)return 0xf601;*out=front_metal_layer();return 0;}
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#elif defined(GAME_LM3)
/* nn::vi::ListFrameHistory(FrameInfo*, int, const Layer*), called by 1.4.0 (not by 1.2.0): the SDK reads the layer's
   IPC object, which the host layer identity has not; no recorded frames, as the SDK answers before any present. */
static int vi_frame_history(void *out,int count,const void *layer){(void)out;(void)count;(void)layer;return 0;}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static uint32_t vi_scale(void *layer,int mode){if(layer!=&layerIdentity)return 0xf601;(void)mode;return 0;}
#endif
#endif
#endif
#endif
static uint32_t vi_vsync(void *ev,void *display){
 if(!ev||display!=&displayIdentity)return 0xf601;hle_bind_system_event(ev,1);
 pthread_mutex_lock(&vsyncLock);if(vsyncCount>=16)runtime_fail("VI display event limit");vsyncEvents[vsyncCount++]=ev;pthread_mutex_unlock(&vsyncLock);return 0;
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
static uint32_t vi_scaling_mode(void *layer,int mode){(void)layer;(void)mode;return 0;}
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
#elif defined(GAME_XC3)
#ifdef GAME_BOTW
static uint32_t vi_scaling_mode(void *layer,int mode){(void)layer;(void)mode;return 0;}
#endif
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static uint32_t vi_scaling_mode(void *layer,int mode){(void)layer;(void)mode;return 0;}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC)
#ifdef GAME_BOTW
static uint32_t vi_scaling_mode(void *layer,int mode){(void)layer;(void)mode;return 0;}
#endif
#elif defined(GAME_EOW)
/* Echoes of Wisdom crops its layer (nn::vi::SetLayerCrop); the Switch compositor then shows only that part of each
   buffer. Recorded and logged for now; the present path uses NVN's window crop (nvnWindowSetCrop) only. */
static int layerCrop[4];
static void vi_layer_crop(void *layer,int x,int y,int w,int h){
 if(layer!=&layerIdentity)runtime_fail("SetLayerCrop on an unknown layer");
 int v[4]={x,y,w,h};if(memcmp(v,layerCrop,sizeof v)){memcpy(layerCrop,v,sizeof v);fprintf(stderr,"[totk] VI layer crop %d,%d %dx%d (not applied)\n",x,y,w,h);}
}
static void vi_destroy_layer(void *layer){if(layer!=&layerIdentity)runtime_fail("DestroyLayer on an unknown layer");}
static void vi_close_display(void *display){if(display!=&displayIdentity)runtime_fail("CloseDisplay on an unknown display");}
static void vi_finalize(void){}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_ODYSSEY)
#elif defined(GAME_MK8DX)
/* As games/totk's: the layer's scaling mode (Mario Kart 8 Deluxe sets 2, FitToLayer, after CreateLayer); the window scales itself. */
static uint32_t vi_scaling_mode(void *layer,int mode){if(layer!=&layerIdentity)return 0xf601;(void)mode;return 0;}
#else
/* Red Dead Redemption (SDK 15.3.2) creates its layer with a size (the 4-argument CreateLayer) and crops it; the window
   scales the game's picture itself, so the size and crop are logged, not applied (games/eow answers its crop the same). */
static uint32_t vi_layer_sized(void **out,void *display,int w,int h){uint32_t r=vi_layer(out,display);fprintf(stderr,"[totk] VI layer %dx%d\n",w,h);return r;}
static int layerCrop[4];
static void vi_layer_crop(void *layer,int x,int y,int w,int h){
 if(layer!=&layerIdentity)runtime_fail("SetLayerCrop on an unknown layer");
 int v[4]={x,y,w,h};if(memcmp(v,layerCrop,sizeof v)){memcpy(layerCrop,v,sizeof v);fprintf(stderr,"[totk] VI layer crop %d,%d %dx%d (not applied)\n",x,y,w,h);}
}
static void vi_destroy_layer(void *layer){if(layer!=&layerIdentity)runtime_fail("DestroyLayer on an unknown layer");}
static void vi_close_display(void *display){if(display!=&displayIdentity)runtime_fail("CloseDisplay on an unknown display");}
static void vi_finalize(void){}
/* As games/totk's: the layer's scaling mode (Mario Kart 8 Deluxe sets 2, FitToLayer, after CreateLayer); the window scales itself. */
static uint32_t vi_scaling_mode(void *layer,int mode){if(layer!=&layerIdentity)return 0xf601;(void)mode;return 0;}
#endif
#endif
#endif
#endif
#endif
void *runtime_front_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_EOW)
 {"_ZN2nn2vi12SetLayerCropEPNS0_5LayerEiiii",vi_layer_crop},{"_ZN2nn2vi12DestroyLayerEPNS0_5LayerE",vi_destroy_layer},
 {"_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE",vi_close_display},{"_ZN2nn2vi8FinalizeEv",vi_finalize},
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_ODYSSEY)
#else
 {"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scaling_mode},
#endif
#endif
#endif
#endif
#endif
 {"_ZN2nn2vi10InitializeEv",vi_initialize},{"_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE",vi_open},
 {"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE",vi_layer},{"_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE",vi_window},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}
#ifdef GAME_BOTW
 ,{"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scaling_mode}   /* SDK 7: the window scales itself */
#endif
 };
#elif defined(GAME_LM3)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync},
 {"_ZN2nn2vi16ListFrameHistoryEPNS0_9FrameInfoEiPKNS0_5LayerE",vi_frame_history}};
#elif defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}};
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}};
#elif defined(GAME_XC3)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}
#ifdef GAME_BOTW
 ,{"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scaling_mode}   /* SDK 7: the window scales itself */
#endif
 };
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}
 ,{"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scaling_mode}   /* SDK 7: the window scales itself */
 };
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}};
#elif defined(GAME_ALC)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}
#ifdef GAME_BOTW
 ,{"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scaling_mode}   /* SDK 7: the window scales itself */
#endif
 };
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync},
 {"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scale}};
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}};
#else
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync},
 {"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayEii",vi_layer_sized},{"_ZN2nn2vi12SetLayerCropEPNS0_5LayerEiiii",vi_layer_crop},
 {"_ZN2nn2vi12DestroyLayerEPNS0_5LayerE",vi_destroy_layer},{"_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE",vi_close_display},
 {"_ZN2nn2vi8FinalizeEv",vi_finalize}};
#endif
#endif
#endif
#endif
#endif
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
