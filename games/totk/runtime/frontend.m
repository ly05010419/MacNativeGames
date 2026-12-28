/* Native macOS window and VI service adapter. No guest frame is synthesized. */
#import <Cocoa/Cocoa.h>
#include "exit_reason.h"   /* every way out says why: the window's close names who closed it */
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>
#import <QuartzCore/CAShapeLayer.h>
#import <Metal/Metal.h>
#import <CoreVideo/CoreVideo.h>
#include <stdatomic.h>
#include <math.h>
#include <pthread.h>
#include "runtime.h"
#include "phone_panel.h"
#include "game_version.h"
#include "totk_ui_lang.h"
#include "gamepad_layout.h"
#include "pause_state.h"
#import "playtime.h"
#import "mng_active.h"   /* the day's report of active players (on unless turned off in the Launcher's settings) */
#define TOTK_HDR_FRONTEND 1
#include "../third_party/d2r_gfx/gfx/nvn/totk_hdr.h"
#include "hdr_auto.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"
#include "../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
static NSWindow *window;
uint64_t dm_nvn_frame_count(void);   /* gfx/nvn/hle_nvn.c: game frames presented so far */
static CAMetalLayer *metalLayer;
static _Atomic float hdrHeadroom=1;
static _Atomic float hdrPotential=1;   /* what the tag asks macOS for (front_hdr_tag_for) */
static _Atomic int hdrMapped;   /* drawn for the potential: macOS maps the canvas down (front_hdr_tag) */
static _Atomic int hdrEnabled;
static _Atomic int hdrChoice;   /* HDR_CHOICE_OFF / ON / AUTO (hdr_auto.h); hdrEnabled is what it means on the window's screen */
static CGColorSpaceRef hdrSDRColorSpace;
static int hdrSDRRemembered;
int front_hdr_supported(void){return totk_hdr_available();}
int front_hdr_enabled(void){return atomic_load(&hdrEnabled);}
int front_hdr_choice(void){return atomic_load(&hdrChoice);}   /* the settings row shows the choice, not the switch */

static pthread_mutex_t hdrParameterLock=PTHREAD_MUTEX_INITIALIZER;
static float hdrParameters[TOTK_HDR_PARAMETER_COUNT];
static int hdrParametersReady;
void front_hdr_parameters(float *values){
 pthread_mutex_lock(&hdrParameterLock);
 for(int i=0;i<TOTK_HDR_PARAMETER_COUNT;i++)values[i]=hdrParametersReady?hdrParameters[i]:totk_hdr_parameters[i].initial;
 pthread_mutex_unlock(&hdrParameterLock);
}
__attribute__((unused)) static float front_hdr_parameter(int which){   /* the HDR rows of the effects page (TOTK 1.4.3, BotW 1.9.0: settings_game.h) */
 float values[TOTK_HDR_PARAMETER_COUNT];front_hdr_parameters(values);return values[which];
}
static NSTimer *hdrSaveTimer;
static unsigned char hdrParameterDirty[TOTK_HDR_PARAMETER_COUNT];   /* main thread */
static void front_hdr_parameters_flush(void){
 [hdrSaveTimer invalidate];hdrSaveTimer=nil;
 for(int i=0;i<TOTK_HDR_PARAMETER_COUNT;i++)if(hdrParameterDirty[i]){
  hdrParameterDirty[i]=0;char word[32];snprintf(word,sizeof word,"%.5g",front_hdr_parameter(i));
  runtime_setting_save(totk_hdr_parameters[i].file,word,"HDR parameter");
 }
}
__attribute__((unused)) static void front_hdr_parameter_save(int which,float value){
 const TotkHDRParameter *p=&totk_hdr_parameters[which];
 if(!isfinite(value))return;
 value=fminf(fmaxf(value,p->minimum),p->maximum);
 pthread_mutex_lock(&hdrParameterLock);hdrParameters[which]=value;pthread_mutex_unlock(&hdrParameterLock);
 hdrParameterDirty[which]=1;[hdrSaveTimer invalidate];
 hdrSaveTimer=[NSTimer scheduledTimerWithTimeInterval:0.25 repeats:NO block:^(NSTimer *t){(void)t;front_hdr_parameters_flush();}];
}
static void front_hdr_parameters_load(void){
 float values[TOTK_HDR_PARAMETER_COUNT];
 for(int i=0;i<TOTK_HDR_PARAMETER_COUNT;i++){
  const TotkHDRParameter *p=&totk_hdr_parameters[i];values[i]=p->initial;
  char word[64]={0};const char *text=NULL;
  if(runtime_setting_word(p->file,word,sizeof word))text=word;
  else if(i==TOTK_HDR_GAME_WHITE)text=getenv("TOTK_HDR_GAME_WHITE");
  else if(i==TOTK_HDR_UI_WHITE)text=getenv("TOTK_HDR_UI_WHITE");
  if(text&&*text){char *end=NULL;float v=strtof(text,&end);
   while(*end==' '||*end=='\t'||*end=='\n'||*end=='\r')end++;
   if(end!=text&&!*end&&isfinite(v)&&v>=p->minimum&&v<=p->maximum)values[i]=v;
  }
 }
 pthread_mutex_lock(&hdrParameterLock);memcpy(hdrParameters,values,sizeof values);hdrParametersReady=1;pthread_mutex_unlock(&hdrParameterLock);
}

float front_hdr_headroom(void){return atomic_load_explicit(&hdrHeadroom,memory_order_relaxed);}
/* hdrEnabled, the switch every reader takes (totk_hdr_active: the renderer latches it once a frame; frame interpolation
   then makes HDR frames), follows the choice on the window's screen. Main thread, from front_hdr_update: the start,
   the window changing screen or backing, the 0.5 s timer (a screen's HDR turned on or off in System Settings) and the
   settings row. Tests pass a potential. */
static void front_hdr_auto(double potential,const char *screen){
 static int shown=-1;int choice=atomic_load(&hdrChoice),on=totk_hdr_available()&&hdr_choice_effective(choice,potential);
 atomic_store(&hdrEnabled,on);
 if(choice!=HDR_CHOICE_AUTO){shown=-1;return;}
 if(on!=shown){shown=on;fprintf(stderr,"[hdr] auto: %s, potential EDR %.2f: HDR %s\n",screen?:"no screen",potential,on?"on":"off");}
}
/* The canvas is drawn for the headroom the display has now, and macOS shows it untouched (toneMapMode never): drawn
   for the potential and mapped down by macOS to what the built-in XDR screen had, the highlights were dimmer than the
   game's own map to it. The tag still asks for the potential (front_hdr_tag_for): macOS grants a tagged layer only the
   headroom of its tag (tagged with the current 1.2, the built-in XDR screen stayed at 1.2 for a whole run). An external
   HDR display can report current 1.0 while it shows HDR (potential above 1, an HDR video on it; Apple developer forum
   thread 810008), and the canvas drawn for that had no HDR there: at current 1 the canvas is drawn for the potential,
   and macOS maps it down to what the display has (toneMapMode ifSupported), as before. Main thread, from
   front_hdr_update; tests pass the values. */
static void front_hdr_draw_for(double potential,double current,const char *screen){
 int on=front_hdr_enabled()&&isfinite(potential)&&potential>1;
 int now=on&&isfinite(current)&&current>1;
 float h=!on?1:now?(float)current:(float)potential;
 atomic_store(&hdrPotential,on?(float)potential:1);atomic_store(&hdrMapped,on&&!now);
 float old=atomic_exchange(&hdrHeadroom,h);
 if(fabsf(old-h)>0.05f)fprintf(stderr,"[hdr] display %s: drawn for headroom %.3f (current %.3f, potential %.3f; SDR white = 1)\n",screen?:"no screen",h,current,potential);
}
static void front_hdr_update(void){
 if(!totk_hdr_available())return;
 NSScreen *screen=window.screen?:NSScreen.mainScreen;
 double potential=screen?screen.maximumPotentialExtendedDynamicRangeColorComponentValue:1;
 /* auto keeps what it had while the window is on no screen (minimized, between screens) */
 if(!window||window.screen||atomic_load(&hdrChoice)!=HDR_CHOICE_AUTO)front_hdr_auto(potential,screen.localizedName.UTF8String);
 front_hdr_draw_for(potential,screen?screen.maximumExtendedDynamicRangeColorComponentValue:1,screen.localizedName.UTF8String);
}

/* Startup and control changes run on the main thread. The presenter applies the
 * surface format between frames, after draining old GPU work. Off is the original
 * BGRA8 surface and its original default color space. The HDR canvas keeps sRGB
 * primaries: a P3 label alone would reinterpret, rather than convert, its colors. */
static void front_hdr_init(void){
 front_hdr_parameters_load();
 if(!totk_hdr_available()){atomic_store(&hdrEnabled,0);return;}
 char word[32]={0};
 const char *e=getenv("TOTK_HDR");
 atomic_store(&hdrChoice,hdr_choice_parse(e,!(e && *e) && runtime_setting_word("hdr.txt",word,sizeof word)?strtok(word," \t\r\n"):NULL));
 front_hdr_update();   /* hdrEnabled from the choice on the window's screen, before the layer takes its format */
}
/* The HDR canvas's tag (CALayer contentsHeadroom, macOS 26), what it asks macOS for (front_hdr_tag_for), and whether
   macOS maps it (front_hdr_draw_for). Main thread or the presenter; the explicit transaction commits the change at once
   on the presenter thread too, which has no run loop to commit an implicit one. */
static void front_hdr_tag(float peak){
 if(@available(macOS 26.0,*)){
  CGFloat h=fmaxf(peak,1);
  int mapped=atomic_load(&hdrMapped);CAToneMapMode mode=mapped?CAToneMapModeIfSupported:CAToneMapModeNever;
  BOOL sameMode=[metalLayer.toneMapMode isEqualToString:mode];
  if(fabs(metalLayer.contentsHeadroom-h)<=0.01&&sameMode)return;
  [CATransaction begin];[CATransaction setDisableActions:YES];
  metalLayer.contentsHeadroom=h;if(!sameMode)metalLayer.toneMapMode=mode;
  [CATransaction commit];
  static float logged;static int loggedMapped=-1;
  if(fabsf(logged-(float)h)>0.25f||loggedMapped!=mapped){logged=(float)h;loggedMapped=mapped;fprintf(stderr,"[hdr] canvas tagged with headroom %.3f (%s)\n",(double)h,mapped?"drawn for it, macOS maps it to the display":"drawn for the current headroom, shown as it is");}
 }
}
/* The tag: the display's potential, capped by the HDR peak row, and never below the peak a frame was drawn for. */
static float front_hdr_tag_for(float drawn){
 float tag=atomic_load(&hdrPotential),row=front_hdr_parameter(TOTK_HDR_PEAK);
 if(row>0)tag=fminf(tag,fmaxf(row,1));
 return fmaxf(tag,drawn);
}
void front_hdr_present_mode(int enabled){
 if(!metalLayer || !totk_hdr_available())return;
 if(!hdrSDRRemembered){hdrSDRColorSpace=metalLayer.colorspace;if(hdrSDRColorSpace)CFRetain(hdrSDRColorSpace);hdrSDRRemembered=1;}
 BOOL on=!!enabled;MTLPixelFormat format=on?MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm;
 if(metalLayer.pixelFormat==format)return;
 CGColorSpaceRef cs=on?CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB):NULL;
 [CATransaction begin];[CATransaction setDisableActions:YES];   /* the presenter calls this too: committed at once, as front_hdr_tag */
 metalLayer.pixelFormat=format;metalLayer.colorspace=on?cs:hdrSDRColorSpace;
 /* macOS 26's layer HDR (the Mac builds need macOS 26): a tagged canvas, in place of wantsExtendedDynamicRangeContent;
    front_hdr_tag sets its tone map mode. */
 if(@available(macOS 26.0,*)){
  metalLayer.preferredDynamicRange=on?CADynamicRangeHigh:CADynamicRangeStandard;
  if(on)front_hdr_tag(front_hdr_tag_for(1));else{metalLayer.toneMapMode=CAToneMapModeAutomatic;metalLayer.contentsHeadroom=0;}   /* front_hdr_present_headroom keeps the tag each frame */
 }
 [CATransaction commit];
 if(cs)CGColorSpaceRelease(cs);
 fprintf(stderr,"[hdr] surface %s: format %lu, color space %s\n",on?"on":"off",(unsigned long)format,metalLayer.colorspace?[(NSString *)CFBridgingRelease(CGColorSpaceCopyName(metalLayer.colorspace)) UTF8String]:"default");
}
/* The presenter, for each HDR frame: the peak the canvas was drawn for (the headroom, capped by the HDR peak row). */
void front_hdr_present_headroom(float peak){
 if(metalLayer && isfinite(peak))front_hdr_tag(front_hdr_tag_for(peak));
}
static void front_hdr_apply(int enabled){
 if(!totk_hdr_available())return;
 atomic_store(&hdrChoice,enabled==HDR_CHOICE_AUTO?HDR_CHOICE_AUTO:!!enabled);   /* front_hdr_update sets hdrEnabled from it */
 runtime_setting_save("hdr.txt",hdr_choice_word(front_hdr_choice()),"HDR / EDR");
 front_hdr_update();
 fprintf(stderr,"[hdr] EDR %s (settings panel: %s); display headroom %.3f\n",front_hdr_enabled()?"on":"off",hdr_choice_word(front_hdr_choice()),front_hdr_headroom());
}
void runtime_front_hdr_set(int enabled){if(NSThread.isMainThread)front_hdr_apply(enabled);else dispatch_async(dispatch_get_main_queue(),^{front_hdr_apply(enabled);});}
void runtime_front_hdr_toggle(void){dispatch_async(dispatch_get_main_queue(),^{front_hdr_apply(!front_hdr_enabled());});}

static NSView *bootOverlay;
static NSTextField *bootStage,*bootDetail;
static NSProgressIndicator *bootProgress;
static NSView *hudBox;   /* the FPS / shader / load box (TOTKHudBox), nil with TOTK_HUD=corners */
static NSView *fpsGraphBox;
static int fpsGraphEnabled;
/* Full screen around the notch (PR #2281 by @oxyp1e; off by default; TOTK_NOTCH=1 or the settings panel's row, saved in
   fullscreen-notch.txt): on a screen with a camera housing, full screen is a borderless window over the whole panel
   (NSScreen.frame, 3024x1964 on a 14" MacBook Pro) above the menu bar, instead of macOS's full screen, which stops below
   the housing (3024x1898). The picture keeps the aspect ratio picked; at the panel's own shape (3024x1964, 1.54) it
   fills it, the 3D on both sides of the housing. A screen without a housing keeps native full screen. The app's
   Info.plist has NSPrefersDisplaySafeAreaCompatibilityMode = false (build_app.py), so macOS does not letterbox the
   whole display for a window over the housing. */
static BOOL fullPanel;   /* main thread: the window covers the whole panel now */
static BOOL win_full(void);
static int front_notch_enabled(void);
static int front_notch_locked(void);
static void front_notch_set(int on);
static CGFloat front_top_inset(void);
#if defined(TOTK_GAME_V143) && TARGET_OS_OSX
static void layouts_follow_auto(void);   /* settings_layouts.h */
#endif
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
void taa_set_fast(int on);   /* totk_taa.m: edge smoothing's resolve, MetalFX (0) or fast (1); graphics-taa-mode.txt */
int taa_fast_enabled(void);   /* totk_taa.m: the resolve in use (the settings panel shows it) */
static uint64_t bootStartNS;
static _Atomic uint64_t presentedFrames;
static _Atomic int warmPending;
static _Atomic int titleFree;   /* runtime_warm_title: the warm-up no longer holds the title back */
/* Counts foreground time after warm-up, including menus, like Screen Time.
   Diagnostic profiles have their own counter and never update the user's file. */
static TOTKPlaytime *playtime;
static NSTimer *playtimeTimer;
static BOOL playtimeSleeping;
static void front_playtime_tick(BOOL stopping) {
 if(!playtime)return;
 BOOL running=!stopping&&!playtimeSleeping&&NSApp.isActive&&window.isKeyWindow
  &&!window.miniaturized&&atomic_load(&presentedFrames)&&!atomic_load(&warmPending)
  &&!runtime_threads_is_paused();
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
#include "vsync_link.h"
static CVDisplayLinkRef displayLink;
static CVReturn vsync_callback(CVDisplayLinkRef,const CVTimeStamp *,const CVTimeStamp *,CVOptionFlags,CVOptionFlags *,void *);
static _Atomic int focused;
int runtime_front_game_input(void){return atomic_load(&focused)&&runtime_gamepad_game_input();}
static pthread_mutex_t vsyncLock=PTHREAD_MUTEX_INITIALIZER;
static void *vsyncEvents[16];
static unsigned vsyncCount;
void hle_bind_system_event(void *,int);
void hle_signal_system_event(void *);
/* TOTK_STATE_REPORTING (gfx/nvn/totk_state_report.m; absent in tests): the game's states for Apple's performance tools on
   macOS 27. Main-thread events only; each call stores a few values and returns. */
extern void totk_sr_start(const char *game,const char *version) __attribute__((weak_import));
extern void totk_sr_picture(int key,int visible) __attribute__((weak_import));
extern void totk_sr_window(int key,int visible) __attribute__((weak_import));
extern void totk_sr_view(int w,int h,int display_hz,int fullscreen) __attribute__((weak_import));
extern void totk_sr_closing(void) __attribute__((weak_import));
extern void mtl_pipeline_archive_quit(void) __attribute__((weak_import));   /* nvn_mtl.m (absent in builds without the graphics layer) */
extern void totk_sr_settings(int open) __attribute__((weak_import));
int runtime_front_window_visible(void);   /* below: 1 seen, 0 covered, -1 not known yet */
void *front_metal_layer(void){return (__bridge void *)metalLayer;}
/* The display the window is on and its refresh rate (0 before the window exists): the pacing follows that rate
   (gfx/nvn mtl_display_hz), not the main display's. A BOTW window moved to a 75 Hz monitor while the 120 Hz built-in
   screen stayed the main display was paced in 120 Hz ticks: 60 FPS became 75 / 37 FPS, 30+30 four 75 Hz refreshes a
   frame (19 FPS; 2026-10-20, PR #257). The display link follows it too (it drives the guest's vsync events). Set on the
   main thread at start, when the window changes screen and when a screen's parameters change (a new rate on the same
   display); the present path reads the rate every frame without asking CoreGraphics. */
static _Atomic uint32_t windowDisplay;
static _Atomic int windowDisplayHz;
int front_display_hz(void){return atomic_load(&windowDisplayHz);}
#ifdef GAME_BOTW2
static _Atomic int windowDisplayHolds80;   /* the window's display (ProMotion) can show a picture for 12.5 ms: 40+40 evenly (nvn_mtl.m mtl_link_hz) */
int front_display_holds_80(void){return atomic_load(&windowDisplayHolds80);}
static _Atomic int windowDisplayVariable;   /* the window's display can vary its refresh: ProMotion, or Adaptive-Sync on another one */
int front_display_variable(void){return atomic_load(&windowDisplayVariable);}
static int screen_holds_80(NSScreen *s){
 double lo=s.minimumRefreshInterval,hi=s.maximumRefreshInterval,step=s.displayUpdateGranularity;
 if(!s||step<=0||hi<=lo||0.0125<lo-1e-5||0.0125>hi+1e-5)return 0;
 double k=(0.0125-lo)/step;return fabs(k-round(k))<0.02;
}
#endif
static void note_window_screen(void){
 NSScreen *scr=window.screen;
 NSNumber *n=scr.deviceDescription[@"NSScreenNumber"];uint32_t d=n?n.unsignedIntValue:CGMainDisplayID();
 CGDisplayModeRef m=CGDisplayCopyDisplayMode(d);int hz=m?(int)(CGDisplayModeGetRefreshRate(m)+0.5):0;if(m)CGDisplayModeRelease(m);
#ifdef GAME_BOTW2
 atomic_store(&windowDisplayHolds80,screen_holds_80(scr));
 atomic_store(&windowDisplayVariable,scr&&scr.maximumRefreshInterval>scr.minimumRefreshInterval+1e-5);
#endif
 uint32_t was=atomic_exchange(&windowDisplay,d);int wasHz=atomic_exchange(&windowDisplayHz,hz);
 int fresh=vsync_link_retry(&displayLink,vsync_callback);
 if(was==d&&wasHz==hz&&!fresh)return;
 if(displayLink&&(was!=d||fresh))CVDisplayLinkSetCurrentCGDisplay(displayLink,d);
 fprintf(stderr,"[totk] window on display %u (%d Hz%s)\n",d,hz,d==CGMainDisplayID()?", the main display":"");
}
/* The start-up screen goes once a frame was presented and the warm-up is done, or lets the title come before it ends
   (runtime_warm_title): the player sees the game from here on. */
static void boot_overlay_hide(void){
 if(!bootOverlay||bootOverlay.hidden)return;
 bootOverlay.hidden=YES;
 fprintf(stderr,"[totk-boot] %.3f start-up screen hidden\n",(runtime_now_ns()-bootStartNS)/1e9);
 if(totk_sr_picture)totk_sr_picture(window.isKeyWindow,runtime_front_window_visible()!=0);
#if defined(TOTK_GAME_V143) && TARGET_OS_OSX
 layouts_follow_auto();
#endif
}
void front_frame_presented(void){
 if(atomic_fetch_add_explicit(&presentedFrames,1,memory_order_relaxed)==0){
  fprintf(stderr,"[totk-boot] %.3f first presented frame\n",(runtime_now_ns()-bootStartNS)/1e9);
  dispatch_async(dispatch_get_main_queue(), ^{if(!atomic_load(&warmPending)||atomic_load(&titleFree))boot_overlay_hide();});
 }
}
void runtime_boot_progress(const char *stage,uint64_t done,uint64_t total){
 static const char *last;
 if(stage!=last){fprintf(stderr,"[totk-boot] %.3f %s\n",bootStartNS?(runtime_now_ns()-bootStartNS)/1e9:0,stage?stage:"startup");last=stage;}
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!bootOverlay||bootOverlay.hidden)return;
  bootStage.stringValue=s;
  if(total){bootDetail.stringValue=[NSString stringWithFormat:@"%.1f / %.1f GB",done/1e9,total/1e9];
   bootProgress.indeterminate=NO;bootProgress.doubleValue=(double)done/(double)total*100.0;}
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
 });
}
void runtime_boot_status(const char *stage,const char *detail){
 if(bootStartNS)fprintf(stderr,"[totk-boot] %.3f %s — %s\n",(runtime_now_ns()-bootStartNS)/1e9,stage?stage:"startup",detail?detail:"");
 NSString *s=[NSString stringWithUTF8String:stage?stage:TOTK_UI("正在启动","Starting")];
 NSString *d=[NSString stringWithUTF8String:detail?detail:TOTK_UI("正在处理，请稍候","Working, please wait")];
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
  bootStage.stringValue=[NSString stringWithFormat:@(TOTK_UI("预热着色器与管线 %.0f%%","Warming shaders and pipelines %.0f%%")),floor(percent)];
  bootDetail.stringValue=[NSString stringWithFormat:@(TOTK_UI("着色器 %llu/%llu · 管线 %llu/%llu","shaders %llu/%llu · pipelines %llu/%llu")),
      (unsigned long long)shaders,(unsigned long long)shader_total,
      (unsigned long long)pipelines,(unsigned long long)pipeline_total];
  bootProgress.indeterminate=NO;
  bootProgress.doubleValue=percent;
 });
}
void runtime_warm_done(void){
 atomic_store(&warmPending,0);
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))boot_overlay_hide();});
}
/* nvn_mtl.m warm_start, where the game's sound starts: the title may be seen. With the rest of the warm-up going on behind
   the menu (a Mac with a complete pipeline archive, TOTK_WARM_BEFORE_TITLE=0) the start-up screen covered a title that
   already played its music and took input until the warm-up ended (2026-10-30); it now goes with the first frame. */
void runtime_warm_title(void){
 atomic_store(&titleFree,1);
 dispatch_async(dispatch_get_main_queue(), ^{if(atomic_load(&presentedFrames))boot_overlay_hide();});
}
uint64_t front_game_res(int docked){(void)docked;return (720ULL<<32)|1280;}
/* TOTK_NO_RAISE=1: start without activating or raising the window above other apps (for example open -g from a script). The window
   opens behind them. A window that is not raised cannot become key, so assume_focus also returns true here: the game must still be
   told it is focused or it waits for focus before its first frame. */
static int no_raise(void){static int v=-1;if(v<0){const char *e=getenv("TOTK_NO_RAISE");v=e&&atoi(e);}return v;}
/* TOTK_ASSUME_FOCUS=1: unattended test runs. macOS refuses to activate an app launched from the background while the user is working in
   another one; the window then never becomes key, GetCurrentFocusState stays 0 and the game waits before its first frame. In this mode the
   game is told it is focused, and the window is shown without taking the keyboard from the user (scripted input does not need it). */
static int assume_focus(void){static int v=-1;if(v<0){const char *e=getenv("TOTK_ASSUME_FOCUS");v=e&&atoi(e);}return v||no_raise();}
/* Keep the guest active when the macOS window loses key status. Window keys and mouse input are cleared
   in windowDidResignKey so they cannot stick; physical controllers follow their saved background-input choice. */
int runtime_front_focus(void){return 1;}
__attribute__((weak)) int runtime_threads_is_paused(void) { return 0; }
__attribute__((weak)) int runtime_threads_pause(uint64_t timeout_ns) { (void)timeout_ns; return -1; }
__attribute__((weak)) void runtime_threads_resume(void) {}
__attribute__((weak)) void runtime_guest_time_pause(void) {}
__attribute__((weak)) void runtime_guest_time_resume(void) {}
__attribute__((weak)) uint64_t runtime_guest_time_ns(void) { return runtime_now_ns(); }
__attribute__((weak)) void runtime_ns2_audio_out_pause(int on) { (void)on; }
__attribute__((weak)) void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high) { (void)side; (void)amp_low; (void)freq_low; (void)amp_high; (void)freq_high; }

typedef NS_OPTIONS(NSUInteger, TOTKPauseReason) {
    TOTKPauseReasonNone       = 0,
    TOTKPauseReasonManual     = TOTK_PAUSE_MANUAL,
    TOTKPauseReasonSettings   = TOTK_PAUSE_SETTINGS,
    TOTKPauseReasonBackground = TOTK_PAUSE_BACKGROUND,
};
/* All coordination state lives on the main thread. The worker gets only one
   immutable operation and returns its acknowledgement to the main thread. */
static TotkPauseState g_pauseState;
static dispatch_queue_t g_pauseQueue;
static NSMenuItem *pauseMenuItem = nil;
static int front_pause_available(void) {
#ifdef COMMAND_Q_PROBE
    return 0;
#else
    return 1;
#endif
}
static void front_pause_queue_ensure(void) {
    if (!g_pauseQueue) g_pauseQueue = dispatch_queue_create("org.macnativegames.pause", DISPATCH_QUEUE_SERIAL);
}
static void front_pause_update_ui(void) {
    if (!pauseMenuItem) return;
    pauseMenuItem.state = NSControlStateValueOff;
    pauseMenuItem.toolTip = nil;
    if (!front_pause_available()) {
        pauseMenuItem.title = @(TOTK_UI("暂停（暂不可用）", "Pause (Unavailable)"));
        pauseMenuItem.toolTip = @(TOTK_UI("当前测试模式未启用安全暂停。", "Safe pause is unavailable in this mode."));
        return;
    }
    if (g_pauseState.phase == TOTK_PAUSE_PAUSING)
        pauseMenuItem.title = @(TOTK_UI("正在暂停…", "Pausing…"));
    else if (g_pauseState.phase == TOTK_PAUSE_RESUMING)
        pauseMenuItem.title = @(TOTK_UI("正在继续…", "Resuming…"));
    else if (g_pauseState.phase == TOTK_PAUSE_PAUSED) {
        if (g_pauseState.reasons == TOTKPauseReasonBackground)
            pauseMenuItem.title = @(TOTK_UI("返回游戏窗口后继续", "Resumes When Game Is Active"));
        else pauseMenuItem.title = (g_pauseState.reasons & TOTKPauseReasonSettings)
            ? @(TOTK_UI("关闭设置并继续", "Close Settings and Resume")) : @(TOTK_UI("继续", "Resume"));
        pauseMenuItem.state = NSControlStateValueOn;
    } else pauseMenuItem.title = @(TOTK_UI("暂停", "Pause"));
}
static int front_pause_execute_pause(void) {
    int result = runtime_threads_pause(1500000000ull);
    if (result != 0) {
        /* A failed backend must not leave any partially acquired pause behind. */
        runtime_threads_resume();
        return -1;
    }
    runtime_guest_time_pause();
    runtime_ns2_audio_out_pause(1);
    runtime_rumble_set(0, 0, 0, 0, 0);
    runtime_rumble_set(1, 0, 0, 0, 0);
    runtime_triggers_release();
    runtime_input_clear();
    return 0;
}
static void front_pause_execute_resume(void) {
    runtime_guest_time_resume();
    runtime_ns2_audio_out_pause(0);
    runtime_threads_resume();
}
static void front_pause_pump(void) {
    TotkPauseWork work = totk_pause_next(&g_pauseState);
    front_pause_update_ui();
    front_mouse_update();
    if (work == TOTK_PAUSE_NO_WORK) return;
    front_pause_queue_ensure();
    dispatch_async(g_pauseQueue, ^{
        int result = 0;
        if (work == TOTK_PAUSE_DO_PAUSE) result = front_pause_execute_pause();
        else front_pause_execute_resume();
        dispatch_async(dispatch_get_main_queue(), ^{
            int failed = totk_pause_complete(&g_pauseState, work, result);
            if (work == TOTK_PAUSE_DO_PAUSE && !failed) {
                runtime_mouse_release();
                front_playtime_tick(YES);
            } else if (work == TOTK_PAUSE_DO_RESUME) {
                front_playtime_tick(NO);
            }
            front_pause_pump();
            if (failed && !g_pauseState.closing) {
                fprintf(stderr, "[totk] pause failed; game continues running\n");
                NSAlert *alert = [NSAlert new];
                alert.messageText = @(TOTK_UI("未能暂停游戏", "Could Not Pause"));
                alert.informativeText = @(TOTK_UI("运行时未能安全停止游戏。游戏仍在运行，请使用游戏内菜单后再操作。", "The runtime could not safely stop the game. It is still running; use the in-game menu before continuing."));
                if (window.isVisible && !window.attachedSheet) [alert beginSheetModalForWindow:window completionHandler:nil];
            }
        });
    });
}
static void front_pause_shutdown(void) {
    totk_pause_shutdown(&g_pauseState);
    front_pause_pump();
    /* Run after any in-flight pause, even if its main-thread acknowledgement is
       still queued. Save completion on close/update must never wait on pause. */
    front_pause_queue_ensure();
    dispatch_async(g_pauseQueue, ^{
        front_pause_execute_resume();
    });
}
static void front_pause_toggle_manual(void) {
    if (!front_pause_available()) return;
    if (!totk_pause_toggle_manual(&g_pauseState)) return;
    if (settingsOpen) settings_show(0);
    front_pause_pump();
}
static void vsync_tick(void){
 if(runtime_threads_is_paused())return;
 pthread_mutex_lock(&vsyncLock);for(unsigned i=0;i<vsyncCount;i++)hle_signal_system_event(vsyncEvents[i]);pthread_mutex_unlock(&vsyncLock);
}
static CVReturn vsync_callback(CVDisplayLinkRef link,const CVTimeStamp *now,const CVTimeStamp *output,CVOptionFlags flags,CVOptionFlags *out,void *ctx){
 (void)link;(void)now;(void)output;(void)flags;(void)out;(void)ctx;
 vsync_tick();return kCVReturnSuccess;
}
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
@end
@implementation TOTKInputView
-(BOOL)acceptsFirstResponder{return YES;}
/* While the settings panel is open only key 1 (it closes the panel, runtime/input.c) and Esc (closes it here, not the game's
   menu) do anything; releases still go through so nothing stays held. */
-(void)keyDown:(NSEvent *)e{
 /* AppKit normally handles menu equivalents first. If a Command event reaches
    this view, offer it to the menu rather than turning its key into gameplay. */
 if(e.modifierFlags&NSEventModifierFlagCommand){[NSApp.mainMenu performKeyEquivalent:e];return;}
 if(textEntryOpen)return;if(settingsOpen&&e.keyCode!=18){if(e.keyCode==53)settings_show(0);return;}runtime_input_key(e.keyCode,1);
}
-(void)keyUp:(NSEvent *)e{runtime_input_key(e.keyCode,0);}
/* Shift, Control and Option, left and right apart, are keys of the layout (keyboard_map.h); they come as flag changes.
   While the settings panel or text entry is open only their releases go through. */
-(void)flagsChanged:(NSEvent *)e{
 /* Command takes over from window input; do not leave movement or modifiers held. */
 if(e.modifierFlags&NSEventModifierFlagCommand){runtime_input_clear_window();return;}
 int down=front_modifier_down(e);if(down>=0&&(!(settingsOpen||textEntryOpen)||!down))runtime_input_key(e.keyCode,down);
}
/* The game has no mouse controls. In native full screen, keep the pointer out of the picture while idle, but show it again
   as soon as it moves; restore it when the window loses focus or leaves full screen. */
-(void)hideCursorIfIdle:(NSTimer *)timer{
 (void)timer;self.cursorHideTimer=nil;
 if(!self.cursorAutoHideActive||!self.window.isKeyWindow||!win_full())return;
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
 BOOL want=window&&runtime_mouse_enabled()&&window.isKeyWindow&&!textEntryOpen&&!settingsOpen
  &&g_pauseState.phase!=TOTK_PAUSE_PAUSED&&g_pauseState.phase!=TOTK_PAUSE_PAUSING;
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
#include "hud_box.h"   /* shared/runtime/hud_box.h: the corner box and the FPS graph */
/* Full screen around the notch: the corner box keeps below the strip beside the camera housing and the panel's rounded
   top corner (front_top_inset; 0 otherwise, so the shared box is as it was). */
@interface TOTKNotchHudBox:TOTKHudBox
@end
@implementation TOTKNotchHudBox
-(void)position{
 [super position];
 CGFloat t=front_top_inset();if(t<=0||!self.superview)return;
 NSRect f=self.frame;f.origin.y=floor(self.superview.bounds.size.height-f.size.height-10-t);
 if(!NSEqualRects(self.frame,f))self.frame=f;
}
@end
#include "fullscreen_start.h"   /* shared/runtime/fullscreen_start.h: --fullscreen, MNG_FULLSCREEN, fullscreen.txt (#2357) */
/* Once the window is on screen: full screen when the launch argument, MNG_FULLSCREEN or fullscreen.txt asks for it, as
   the menu's Ctrl-Cmd-F (a Steam shortcut can pass --fullscreen but no environment, #2357). */
static void front_start_fullscreen(void){
 NSArray<NSString *> *args=NSProcessInfo.processInfo.arguments;
 const char *argv[64];int argc=0;for(NSString *a in args){if(argc==64)break;argv[argc++]=a.UTF8String;}
 char word[16];const char *file=runtime_setting_word("fullscreen.txt",word,sizeof word)?word:NULL;
 const char *from="";int want=mng_fullscreen_requested(argc,argv,getenv("MNG_FULLSCREEN"),file,&from);
 if(want<0)return;
 fprintf(stderr,"[totk] start: %s (%s)\n",want?"full screen":"window",from);
 if(want&&!(window.styleMask&NSWindowStyleMaskFullScreen))
  dispatch_async(dispatch_get_main_queue(),^{if(!(window.styleMask&NSWindowStyleMaskFullScreen))[window toggleFullScreen:nil];});
}
/* zeldaVR: the headset's picture on the Mac window (user 2026-10-29: "屏幕 显示 类似vr 那种 两个屏幕"): both eyes side by side,
   the newest image the VR thread handed to the streamer (gfx/nvn/totk_vr.m vr_mirror_copy, an IOSurface, +1), as this
   view's layer contents over the game's picture, 60 times a second; hidden while there is none (VR off, not connected,
   or the VR page's "Mac 屏幕" set to the game's picture). Clicks go through. */
void *vr_mirror_copy(void) __attribute__((weak_import));
void vr_mirror_crop(double out[4]);   /* gfx/nvn/totk_vr.m: the part of the image to show (x, y, w, h; 0..1) */
double vr_mirror_aspect(void);   /* gfx/nvn/totk_vr.m: the whole image's width / height */
int vr_quest_view(void);   /* gfx/nvn/totk_vr.m: each eye inside its lens opening ("显示 Quest 画面") */
@interface TOTKVRMirror:NSView
@property(strong) NSTimer *timer;
@property void *shown;
@property(strong) CALayer *picture;       /* the eyes, aspect-fit in the view (with "显示 Quest 画面": the left eye) */
@property(strong) CALayer *picture2;      /* with "显示 Quest 画面": the right eye */
@property(strong) CAShapeLayer *lens,*lens2;   /* each eye's lens opening (user 2026-10-30: "mac上 显示 比quest 多的 画面") */
@property int lensOn;
@end
@implementation TOTKVRMirror
-(instancetype)initWithFrame:(NSRect)frame{
 if((self=[super initWithFrame:frame])){self.wantsLayer=YES;self.layer.backgroundColor=NSColor.blackColor.CGColor;self.hidden=YES;
  self.picture=[CALayer layer];self.picture.contentsGravity=kCAGravityResize;[self.layer addSublayer:self.picture];
  self.lens=[CAShapeLayer layer];self.picture.mask=self.lens;
  self.picture2=[CALayer layer];self.picture2.contentsGravity=kCAGravityResize;self.picture2.hidden=YES;[self.layer addSublayer:self.picture2];
  self.lens2=[CAShapeLayer layer];self.picture2.mask=self.lens2;
  if(vr_mirror_copy){__weak TOTKVRMirror *weak=self;self.timer=[NSTimer scheduledTimerWithTimeInterval:1.0/60 repeats:YES block:^(NSTimer *t){(void)t;[weak tick];}];}}
 return self;
}
/* "显示 Quest 画面": the VR thread's own image for the window (gfx/nvn/totk_vr.m mac_view_encode): each eye's middle
   enlarged there (user 2026-10-30: "把 现在的 图像 中间的 地方 放大2倍显示", "设置里可以调 2倍 到 10 倍"; close to the
   Quest's own screen, whose lens predistortion enlarges the middle: a plain zoom, not the lens's curve), drawn from the
   game's picture at the pose it was rendered with; here each half goes in its own lens opening (k_quest_lens). */
/* Each eye's opening as the Quest 3 shows it (user 2026-11-01: "quest 遮罩 用这种 真实的效果 不是两个圆"): the outline of
   the area its own screen shows, from 59 of its screencaps (adb exec-out screencap, both eyes 4128x2208; pixels lit in
   60% of them, each eye's outermost lit pixel at 96 angles round its centre; tools/quest_lens_outline.py, 2026-11-01). Unit
   coordinates of the eye's half, y from the top. Before: an ellipse per eye. */
static const float k_quest_lens[2][192]={   /* x, y per point */{
  0.999,0.51,0.9999,0.5396,0.9987,0.5694,0.9992,0.5999,0.9994,0.6312,0.999,0.6634,0.9998,0.6975,0.9996,0.7331,0.9998,0.7713,0.9998,0.8125,0.9915,0.8514,0.9593,0.8737,
  0.926,0.8937,0.8944,0.9139,0.8606,0.9304,0.8272,0.9461,0.7941,0.9611,0.7594,0.9722,0.7258,0.9845,0.6909,0.9929,0.6557,0.9991,0.62,1,0.5844,0.9994,0.5499,1,
  0.5155,1,0.4812,0.9989,0.4465,0.9994,0.4113,0.9995,0.3753,0.9991,0.3376,0.9998,0.2985,0.9996,0.2664,0.982,0.2388,0.9579,0.2123,0.934,0.188,0.9088,0.1647,0.8838,
  0.1434,0.8577,0.1228,0.8319,0.1042,0.805,0.086,0.7782,0.0682,0.7513,0.054,0.7227,0.0401,0.694,0.0282,0.6646,0.0166,0.6349,0.0089,0.6041,0.0034,0.573,0.002,0.5414,
  0.0009,0.51,0.0001,0.4784,0.0015,0.4467,0.0013,0.4144,0.0016,0.3813,0.0006,0.3466,0.0006,0.3106,0.0087,0.2764,0.0362,0.2513,0.0634,0.2276,0.0888,0.2039,0.114,0.1809,
  0.1406,0.1596,0.1672,0.1388,0.1963,0.1212,0.2242,0.1025,0.2533,0.0856,0.2836,0.0705,0.3148,0.0572,0.3457,0.0425,0.3783,0.0314,0.4109,0.0187,0.445,0.0097,0.4798,0.0011,
  0.5155,0.0018,0.5512,0.0011,0.5872,0.0007,0.6238,0.0009,0.6612,0.0016,0.7002,0.0013,0.7406,0.0019,0.7723,0.0233,0.7999,0.0494,0.8262,0.0754,0.85,0.1025,0.8727,0.1293,
  0.893,0.1571,0.9111,0.1857,0.9299,0.2128,0.9449,0.2418,0.9611,0.2695,0.9752,0.2981,0.9873,0.3273,0.999,0.3565,0.9994,0.3888,0.9992,0.42,0.9987,0.4505,0.9999,0.4803},
{
  0.9981,0.5095,0.9989,0.5411,0.9994,0.573,0.992,0.604,0.9843,0.6349,0.9744,0.6652,0.9607,0.6942,0.9467,0.723,0.9308,0.7509,0.913,0.7777,0.8964,0.8056,0.8777,0.8326,
  0.8556,0.8573,0.8343,0.8834,0.8109,0.9083,0.7866,0.9335,0.7602,0.9574,0.7326,0.9815,0.7005,0.9991,0.6614,0.9993,0.6237,0.9986,0.5877,0.999,0.5524,0.9989,0.5178,0.9984,
  0.4835,0.9995,0.4492,0.9984,0.4146,0.9989,0.3793,0.999,0.3433,0.9986,0.3075,0.9941,0.274,0.9823,0.2396,0.9718,0.2058,0.959,0.1728,0.9441,0.1383,0.9299,0.1058,0.912,
  0.073,0.8932,0.0412,0.8721,0.009,0.8498,0.0024,0.81,0.0026,0.769,0.0029,0.731,0.0027,0.6956,0.0036,0.6617,0.0034,0.6297,0.0036,0.5987,0.0022,0.5687,0.003,0.5389,
  0.002,0.5095,0.003,0.48,0.0022,0.4503,0.0036,0.4203,0.0034,0.3892,0.0054,0.3578,0.0117,0.3268,0.0255,0.2984,0.0396,0.2699,0.0557,0.2423,0.0707,0.2134,0.0879,0.1852,
  0.1073,0.1579,0.1289,0.1315,0.1502,0.1034,0.1728,0.0749,0.2,0.0505,0.2276,0.0244,0.2591,0.0031,0.2988,0.0008,0.3378,0.0011,0.3752,0.0004,0.4118,0.0003,0.4478,0.0006,
  0.4835,0.0013,0.5192,0.0006,0.554,0.0093,0.5881,0.0182,0.6212,0.0291,0.6533,0.042,0.6849,0.0551,0.7154,0.07,0.7447,0.0867,0.7748,0.102,0.8038,0.1193,0.8317,0.1383,
  0.8583,0.1591,0.885,0.1804,0.9118,0.2023,0.9388,0.2251,0.9644,0.25,0.9903,0.2759,0.9984,0.3102,1,0.3456,1,0.3798,1,0.4132,1,0.4458,0.9989,0.4779}};
static CGPathRef mirror_path(CGSize z,int eye){   /* +1; eye -1: the whole rectangle */
 CGMutablePathRef p=CGPathCreateMutable();
 if(eye<0||eye>1){CGPathAddRect(p,NULL,CGRectMake(0,0,z.width,z.height));return p;}
 for(int i=0;i<96;i++){const CGFloat x=k_quest_lens[eye][2*i]*z.width,y=(1-k_quest_lens[eye][2*i+1])*z.height;   /* the layer's y is up */
  if(i)CGPathAddLineToPoint(p,NULL,x,y);else CGPathMoveToPoint(p,NULL,x,y);}
 CGPathCloseSubpath(p);return p;
}
-(void)tick{
 void *s=vr_mirror_copy();
 if(!s){if(!self.hidden){self.hidden=YES;self.picture.contents=nil;self.picture2.contents=nil;self.shown=NULL;}return;}
 self.hidden=NO;
 [CATransaction begin];[CATransaction setDisableActions:YES];
 double c[4];vr_mirror_crop(c);   /* both eyes, or the left eye's middle at 16:9 */
 const int lens=c[2]>=0.99&&vr_quest_view();
 if(s!=self.shown){self.picture.contents=(__bridge id)s;self.picture2.contents=lens?(__bridge id)s:nil;self.shown=s;}
 /* the picture aspect-fit; with "显示 Quest 画面" each eye in its own layer, inside the opening its lens shows (k_quest_lens), black outside */
 double iw=c[2],ih=c[3],ar=ih>0?iw/ih*vr_mirror_aspect():16.0/9;NSSize b=self.bounds.size;double w=b.width,h=w/ar;if(h>b.height){h=b.height;w=h*ar;}
 CGRect fit=CGRectMake(floor((b.width-w)/2),floor((b.height-h)/2),w,h);
 CGRect crop=lens?CGRectMake(0,0,0.5,1):CGRectMake(c[0],c[1],c[2],c[3]),crop2=CGRectMake(0.5,0,0.5,1);   /* the eyes, unit coordinates */
 if(!CGRectEqualToRect(self.picture.contentsRect,crop))self.picture.contentsRect=crop;
 if(lens&&!CGRectEqualToRect(self.picture2.contentsRect,crop2))self.picture2.contentsRect=crop2;
 CGRect left=lens?CGRectMake(fit.origin.x,fit.origin.y,floor(w/2),h):fit,right=CGRectMake(fit.origin.x+floor(w/2),fit.origin.y,w-floor(w/2),h);
 if(!CGRectEqualToRect(self.picture.frame,left)||lens!=self.lensOn){
  if(lens!=self.lensOn)self.picture2.contents=lens?(__bridge id)s:nil;
  self.lensOn=lens;self.picture.frame=left;self.picture2.frame=right;self.picture2.hidden=!lens;
  CGPathRef p=mirror_path(left.size,lens?0:-1);self.lens.path=p;CGPathRelease(p);
  p=mirror_path(right.size,1);self.lens2.path=p;CGPathRelease(p);
 }
 [CATransaction commit];
 CFRelease(s);
}
-(NSView *)hitTest:(NSPoint)p{(void)p;return nil;}
@end
/* The controller's capture button (gamepad.m): a picture of the game's next frame, saved as a PNG (screenshot.h). Its
   folder is one of the settings panel's rows, so that header comes after this one; a probe that links this file without
   the renderer (tests/command_q/probe.m) offers its own picture and write. */
#if defined(__APPLE__) && TARGET_OS_OSX
#define TOTK_SCREENSHOT_WINDOW 1
#endif
#if defined(TOTK_SCREENSHOT_WINDOW) && !defined(TOTK_SCREENSHOT_PICTURE)
/* The renderer's next frame: mtl_grab_next_game_frame (third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) has the present thread copy
   the game's own frame -- the source texture before the output upscale, no letterbox bars -- and hands the picture over
   when the GPU is done, so the capture button waits on no thread and the main thread never spins. A renderer that only
   offers the window picture (mtl_grab_next_present) gets that instead; weak, so a probe links this file without the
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
#endif
void runtime_front_resize_output(unsigned w,unsigned h) {
 dispatch_async(dispatch_get_main_queue(),^{settings_window_size(w,h,h?(double)w/h:0);});
}
#ifndef TOTK_SCREENSHOT_WINDOW
/* gamepad.m calls the hook; there is nothing to take a picture with here. */
static void screenshot_request(void) {}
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
 totk_sr_view((int)px.width,(int)px.height,window.screen?(int)window.screen.maximumFramesPerSecond:0,win_full());
}
static void front_sr_window(void){if(totk_sr_window&&window)totk_sr_window(window.isKeyWindow,runtime_front_window_visible()!=0);}
static void front_sync_drawable(void){
 NSView *v=window.contentView;if(!v||!metalLayer)return;
 CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1,ts=drawable_scale();CGSize px=CGSizeMake(round(v.bounds.size.width*s*ts),round(v.bounds.size.height*s*ts));
 if(px.width<1||px.height<1||CGSizeEqualToSize(metalLayer.drawableSize,px))return;
 metalLayer.contentsScale=s;metalLayer.drawableSize=px;fprintf(stderr,"[totk] window drawable %.0fx%.0f (scale %.0f)\n",px.width,px.height,s);runtime_aspect_fullscreen(win_full());runtime_aspect_view(px.width,px.height);
#if defined(TOTK_GAME_V143) && TARGET_OS_OSX
 layouts_follow_auto();
#endif
 front_sr_view();
 settings_window_res_view();   /* 自适应窗口分辨率: the canvas follows (settings_game.h) */
}
/* BotW, the settings panel's aspect ratio: the window takes the selected camera ratio. Keep the chosen height across toggles, even when a wide
   window has to shrink to fit the display; a manual resize establishes a new height. AppKit stays on the main queue. */
void runtime_front_resize_aspect(double ratio){
 if(!isfinite(ratio)||ratio<0.5||ratio>8)return;
 dispatch_async(dispatch_get_main_queue(), ^{
  if(!window||win_full())return;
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
/* ---- Full screen around the notch (PR #2281 by @oxyp1e; see fullPanel above) ---- */
extern void mtl_hud_safe_top(int top) __attribute__((weak_import));   /* hud_panel.inc: TOTK_HUD=corners boxes keep below it */
/* A screen with a camera housing: macOS reports the strip beside it as the top safe-area inset (32 pt on the 14" M5). */
static BOOL screen_notched(NSScreen *s){return s&&s.safeAreaInsets.top>0;}
static BOOL win_full(void){return window&&(fullPanel||(window.styleMask&NSWindowStyleMaskFullScreen));}
/* What the corner overlays keep clear of at the top, in points: the strip beside the housing and the rounded corners. */
static CGFloat front_top_inset(void){return fullPanel&&window.screen?window.screen.safeAreaInsets.top:0;}
static int notchSetting=-1;   /* fullscreen-notch.txt, read once: -1 not read yet */
static int front_notch_locked(void){const char *e=getenv("TOTK_NOTCH");return e&&*e;}
static int front_notch_enabled(void){
 const char *e=getenv("TOTK_NOTCH");if(e&&*e)return strcmp(e,"0")!=0;
 if(notchSetting<0){char w[16]={0};notchSetting=runtime_setting_word("fullscreen-notch.txt",w,sizeof w)&&!strncmp(w,"on",2);}
 return notchSetting;
}
static void panel_leave(void);
static void front_native_toggle(void);
static void front_notch_set(int on){
 notchSetting=!!on;runtime_setting_save("fullscreen-notch.txt",on?"on":"off","full screen around the notch");
 if(!on&&fullPanel){panel_leave();front_native_toggle();}   /* turned off while in use: the system's full screen instead */
}
static NSRect panelSavedFrame;static NSWindowStyleMask panelSavedStyle;static NSWindowLevel panelSavedLevel;
/* Above the menu bar with the Dock and the menu bar hidden, while the game is the active app (the options apply only then;
   AppKit restores them when it is not). */
static void panel_raise(void){
 if(!fullPanel)return;
 window.level=NSMainMenuWindowLevel+1;
 @try{NSApp.presentationOptions=NSApplicationPresentationHideDock|NSApplicationPresentationHideMenuBar;}
 @catch(NSException *x){fprintf(stderr,"[totk] full panel: presentation options refused (%s)\n",x.reason.UTF8String);}
}
/* The same as windowDidEnterFullScreen / windowDidExitFullScreen, for the full panel. */
static void panel_changed(void){
 front_sync_drawable();
 runtime_aspect_fullscreen(win_full());
#if defined(TOTK_GAME_V143) && TARGET_OS_OSX
 layouts_follow_auto();
#endif
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:win_full()&&window.isKeyWindow];
 if(mtl_hud_safe_top){CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1;mtl_hud_safe_top((int)lround(front_top_inset()*s*drawable_scale()));}
 [(TOTKHudBox *)hudBox position];front_sr_view();
 NSRect f=window.frame;
 fprintf(stderr,"[totk] full screen around the notch %s: window %.0fx%.0f pt at %.0f,%.0f, top inset %.0f pt\n",fullPanel?"on":"off",f.size.width,f.size.height,f.origin.x,f.origin.y,front_top_inset());
}
static void panel_enter(void){
 NSScreen *s=window.screen?:NSScreen.mainScreen;if(fullPanel||!s)return;
 panelSavedFrame=window.frame;panelSavedStyle=window.styleMask;panelSavedLevel=window.level;
 fullPanel=YES;   /* first: TOTKWindow's frame constraint and key-window answer follow it */
 window.styleMask=NSWindowStyleMaskBorderless;
 panel_raise();
 [window setFrame:s.frame display:YES];
 [window makeKeyAndOrderFront:nil];[window makeFirstResponder:window.contentView];
 panel_changed();
}
static NSRect panel_fit_screen(NSRect frame,NSScreen *target){
 NSRect vis=target.visibleFrame;
 if(frame.size.width>vis.size.width)frame.size.width=vis.size.width;
 if(frame.size.height>vis.size.height)frame.size.height=vis.size.height;
 frame.origin.x=floor(NSMidX(vis)-frame.size.width/2);
 frame.origin.y=floor(NSMidY(vis)-frame.size.height/2);
 return frame;
}
static void panel_leave_to(NSScreen *target){
 if(!fullPanel)return;
 fullPanel=NO;
 @try{NSApp.presentationOptions=NSApplicationPresentationDefault;}@catch(NSException *x){(void)x;}
 window.level=panelSavedLevel;window.styleMask=panelSavedStyle;
 NSRect restore=target?panel_fit_screen(panelSavedFrame,target):panelSavedFrame;
 [window setFrame:restore display:YES];
 NSScreen *s=target?:window.screen?:NSScreen.mainScreen;
 if(!target&&s&&!NSIntersectsRect(window.frame,s.visibleFrame))[window center];   /* its screen went away (docked): back in view */
 [window makeFirstResponder:window.contentView];
 panel_changed();
}
static void panel_leave(void){panel_leave_to(nil);}
/* The window's screen changed (docked, undocked, another resolution): on a screen without a housing (a 16:9 Studio
   Display) the system's full screen takes over there; on a notched one the panel follows the screen's frame. */
static void panel_check_screen(void){
 static BOOL busy;if(!fullPanel||busy)return;busy=YES;
 NSScreen *s=window.screen?:NSScreen.mainScreen;
 if(!screen_notched(s)){
  fprintf(stderr,"[totk] full panel: the window's screen has no camera housing; native full screen there\n");
  NSScreen *target=s;
  panel_leave_to(target);
  dispatch_async(dispatch_get_main_queue(),^{
   if(!(window.styleMask&NSWindowStyleMaskFullScreen)){
    if(target&&window.screen!=target)[window setFrame:panel_fit_screen(window.frame,target) display:YES];
    front_native_toggle();
   }
  });
 }else if(!NSEqualRects(window.frame,s.frame)){[window setFrame:s.frame display:YES];panel_changed();}
 busy=NO;
}
/* The game window: a borderless one can take the keyboard, keeps a frame over the menu bar while it covers the panel, and
   closes through the same path as a titled one (Command-Q, runtime_front_request_close). Full screen requests (the green
   button, Control-Command-F, the View menu) go to the full panel when it is chosen and the screen has a housing. */
@interface TOTKWindow:NSWindow
-(void)nativeToggleFullScreen;
@end
@implementation TOTKWindow
-(BOOL)canBecomeKeyWindow{return fullPanel||[super canBecomeKeyWindow];}
-(BOOL)canBecomeMainWindow{return fullPanel||[super canBecomeMainWindow];}
-(NSRect)constrainFrameRect:(NSRect)r toScreen:(NSScreen *)s{return fullPanel?r:[super constrainFrameRect:r toScreen:s];}
-(void)toggleFullScreen:(id)sender{
 if(fullPanel){panel_leave();return;}
 if(!(self.styleMask&NSWindowStyleMaskFullScreen)&&front_notch_enabled()&&screen_notched(self.screen)){panel_enter();return;}
 [super toggleFullScreen:sender];
}
-(void)nativeToggleFullScreen{[super toggleFullScreen:nil];}
/* performClose: of a window without a close button only beeps */
-(void)performClose:(id)sender{
 if(!fullPanel){[super performClose:sender];return;}
 id<NSWindowDelegate> d=self.delegate;
 if(![d respondsToSelector:@selector(windowShouldClose:)]||[d windowShouldClose:self])[self close];
}
@end
static void front_native_toggle(void){if([window isKindOfClass:TOTKWindow.class])[(TOTKWindow *)window nativeToggleFullScreen];else [window toggleFullScreen:nil];}
@interface TOTKWindowDelegate:NSObject<NSWindowDelegate>
@end
@implementation TOTKWindowDelegate
-(void)windowDidBecomeKey:(NSNotification *)n{(void)n;front_playtime_tick(NO);atomic_store(&focused,1);runtime_gamepad_focus(1);if(win_full())[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:YES];runtime_oe_push_message(15);front_mouse_update();fprintf(stderr,"[totk] window gained focus\n");front_sr_window();}
-(void)windowDidResignKey:(NSNotification *)n{(void)n;front_playtime_tick(YES);atomic_store(&focused,0);[(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_mouse_update();runtime_gamepad_focus(0);runtime_input_clear_window();runtime_oe_push_message(15);fprintf(stderr,"[totk] window lost focus\n");front_sr_window();}
/* The process ends with the window. Save writes go straight to the files (runtime/fs_host.c), so a close in the middle of a
   save waits (up to 15 s, the window already gone) until the game has written and committed it (runtime_fs_save_busy). */
-(void)windowWillClose:(NSNotification *)n{(void)n;const char *closeWhy=mng_window_close_reason((NSWindow *)n.object);(void)closeWhy;front_playtime_tick(YES);front_hdr_parameters_flush();
 front_pause_shutdown();
 if(totk_sr_closing)totk_sr_closing();
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];
 if(mouseHeld){mouseHeld=NO;CGAssociateMouseAndMouseCursorPosition(true);[NSCursor unhide];}
 runtime_triggers_release();   /* _exit skips atexit; a save can also keep the game running a while without its window */
 if(mtl_pipeline_archive_quit)mtl_pipeline_archive_quit();   /* the device list's queued rows (nvn_mtl.m pso_user_queue): _exit skips their atexit drain */
 if(!runtime_fs_save_busy()){fprintf(stderr,"[totk] window closed; graceful guest shutdown pending\n");runtime_cloud_save_quit();mng_window_closed("the window closed: %s",closeWhy);}
 fprintf(stderr,"[totk] window closed while the game is saving: quitting when the save is done\n");
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
  uint64_t t0=runtime_now_ns();while(runtime_fs_save_busy()&&runtime_now_ns()-t0<15000000000ull)usleep(20000);
  fprintf(stderr,"[totk] save %s after %.2f s; quitting\n",runtime_fs_save_busy()?"still in progress (gave up)":"done",(runtime_now_ns()-t0)/1e9);runtime_cloud_save_quit();mng_window_closed("the window closed: %s (after the save in progress)",closeWhy);});
}
-(void)windowDidResize:(NSNotification *)n{(void)n;front_sync_drawable();}
-(void)windowDidEnterFullScreen:(NSNotification *)n{(void)n;runtime_aspect_fullscreen(1);
#if defined(TOTK_GAME_V143) && TARGET_OS_OSX
 layouts_follow_auto();
#endif
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:window.isKeyWindow];front_sr_view();}
-(void)windowDidExitFullScreen:(NSNotification *)n{(void)n;runtime_aspect_fullscreen(0);
#if defined(TOTK_GAME_V143) && TARGET_OS_OSX
 layouts_follow_auto();
#endif
 [(TOTKInputView *)window.contentView setCursorAutoHideEnabled:NO];front_sr_view();}
-(void)windowDidChangeScreen:(NSNotification *)n{(void)n;note_window_screen();front_sr_view();front_hdr_update();panel_check_screen();}
/* Whether any part of the window can be seen (TOTK, 2026-10-16 night): macOS stops the display link's callbacks for a
   fully covered window, so presents stop and per-picture measurements of that stretch are void; a test session's log
   says when (the user working in other apps covered the test windows of the frame interpolation tests). */
static _Atomic int windowVisible=-1;   /* -1 not known yet; read by the present path's stall lines (runtime_front_window_visible) */
static void note_occlusion(const char *when){int v=(window.occlusionState&NSWindowOcclusionStateVisible)!=0;atomic_store(&windowVisible,v);
 fprintf(stderr,"[totk] window %s%s (frame %llu)\n",v?"visible":"covered (or on another Space): no presents until it is visible again",when,(unsigned long long)dm_nvn_frame_count());
 front_sr_window();}
-(void)windowDidChangeOcclusionState:(NSNotification *)n{(void)n;note_occlusion("");}
-(void)windowDidChangeBackingProperties:(NSNotification *)n{(void)n;front_sync_drawable();front_hdr_update();}
@end
static TOTKWindowDelegate *windowDelegate;
int runtime_front_window_visible(void){return atomic_load(&windowVisible);}
void runtime_front_request_close(void){dispatch_async(dispatch_get_main_queue(), ^{[window performClose:nil];});}
/* Save sync (runtime/cloud_save.m): the folder the saves are copied to, e.g. an iCloud Drive folder shared with the
   iPhone / iPad or another Apple ID. Stored in RUNTIME_SAVE_SYNC_DEFAULTS (TOTK_CLOUD_SAVE_FOLDER, read by app/launcher.m)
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
-(void)stop:(id)sender{(void)sender;[syncDefaults() removeObjectForKey:@"TOTK_CLOUD_SAVE_FOLDER"];[syncDefaults() setBool:YES forKey:@"TOTK_CLOUD_SAVE_ASKED"];[self refresh];   // and no offer at start (app/launcher.m)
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
/* Native app-menu actions must also work while a settings control owns first responder. */
@interface TOTKMenuActions:NSObject<NSMenuItemValidation>
-(void)openSettings:(id)sender;
-(void)toggleFullscreen:(id)sender;
-(void)chooseFrameLimit:(NSMenuItem *)sender;
-(void)togglePause:(id)sender;
@end
@implementation TOTKMenuActions
-(void)openSettings:(id)sender{(void)sender;settings_show(1);}
-(void)toggleFullscreen:(id)sender{(void)sender;[window toggleFullScreen:nil];}
-(void)chooseFrameLimit:(NSMenuItem *)sender{
 if(getenv("TOTK_MFX"))return;   /* the panel's frame lock row says "Set by TOTK_MFX" then: so does the menu */
 int fps=(int)sender.tag;nvn_fps_lock_set(fps);
 if(fps)dm_gfx_set_flag("mfx_interp",MFX_OFF);
 settings_save_frame();settings_refresh_all();
}
-(void)togglePause:(id)sender{(void)sender;front_pause_toggle_manual();}
-(void)displayRate:(id)sender{(void)sender;}
-(BOOL)validateMenuItem:(NSMenuItem *)item{
 if(item.action==@selector(toggleFullscreen:))item.title=@(win_full()?TOTK_UI("退出全屏","Exit Full Screen"):TOTK_UI("进入全屏","Enter Full Screen"));
 if(item.action==@selector(togglePause:)){
  front_pause_update_ui();
  return window!=nil && front_pause_available() && !g_pauseState.closing && !textEntryOpen
   && !(g_pauseState.phase==TOTK_PAUSE_PAUSED&&g_pauseState.reasons==TOTKPauseReasonBackground);
 }
 if(item.action==@selector(chooseFrameLimit:)){item.state=nvn_fps_lock()==item.tag?NSControlStateValueOn:NSControlStateValueOff;if(getenv("TOTK_MFX"))return NO;}
 /* the screen the window is on now (another display, a changed refresh rate): read when the menu opens */
 if(item.action==@selector(displayRate:)){item.title=[NSString stringWithFormat:@(TOTK_UI("显示器刷新率：%ld Hz","Display refresh: %ld Hz")),(long)(window.screen?:NSScreen.mainScreen).maximumFramesPerSecond];return NO;}
 return window!=nil && !(item.action==@selector(openSettings:)&&textEntryOpen);
}
@end
static TOTKMenuActions *menuActions;
#ifdef RUNTIME_AMIIBO
static void front_menu_amiibo_add(NSMenu *bar);   /* amiibo_picker.h */
#endif
/* Use the window-close path, not terminate:, so Command-Q also waits for active saves. */
static void front_install_menu(void){
 front_pause_queue_ensure();
 g_pauseState.supported=front_pause_available();
 menuActions=[TOTKMenuActions new];
 NSMenu *menu=[NSMenu new],*appMenu=[[NSMenu alloc] initWithTitle:@GAME_NAME];
 NSMenuItem *appItem=[[NSMenuItem alloc] initWithTitle:@GAME_NAME action:nil keyEquivalent:@""];
 appItem.submenu=appMenu;[menu addItem:appItem];
 NSMenuItem *settings=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("设置…","Settings…")) action:@selector(openSettings:) keyEquivalent:@","];
 settings.keyEquivalentModifierMask=NSEventModifierFlagCommand;settings.target=menuActions;[appMenu addItem:settings];
 [appMenu addItem:NSMenuItem.separatorItem];
 front_menu_cloud_add(appMenu);
 NSMenuItem *quit=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("退出 " GAME_NAME,"Quit " GAME_NAME)) action:@selector(performClose:) keyEquivalent:@"q"];
 quit.keyEquivalentModifierMask=NSEventModifierFlagCommand;quit.target=window;[appMenu addItem:quit];
 NSMenu *view=[[NSMenu alloc] initWithTitle:@(TOTK_UI("显示","View"))];
 NSMenuItem *viewItem=[[NSMenuItem alloc] initWithTitle:view.title action:nil keyEquivalent:@""];viewItem.submenu=view;[menu addItem:viewItem];
 NSMenuItem *full=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("进入全屏","Enter Full Screen")) action:@selector(toggleFullscreen:) keyEquivalent:@"f"];
 full.keyEquivalentModifierMask=NSEventModifierFlagControl|NSEventModifierFlagCommand;full.target=menuActions;[view addItem:full];
 NSMenu *rates=[[NSMenu alloc] initWithTitle:@(TOTK_UI("渲染帧率上限","Render Frame Limit"))];
 NSMenuItem *ratesItem=[[NSMenuItem alloc] initWithTitle:rates.title action:nil keyEquivalent:@""];ratesItem.submenu=rates;[view addItem:ratesItem];
 for(unsigned i=0;i<TOTK_FPS_LIMIT_COUNT;i++){   /* the panel's frame lock choices (totk_fps_limit.h), named as there */
  int fps=totk_fps_limits[i];
  NSString *title=fps?[NSString stringWithFormat:@(TOTK_UI("%d 帧","%d fps")),fps]:@(TOTK_UI("关","Off"));
  NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:title action:@selector(chooseFrameLimit:) keyEquivalent:@""];
  item.tag=fps;item.target=menuActions;[rates addItem:item];
 }
 NSMenuItem *screen=[[NSMenuItem alloc] initWithTitle:@"" action:@selector(displayRate:) keyEquivalent:@""];
 screen.target=menuActions;[view addItem:screen];
 NSMenu *gameMenu=[[NSMenu alloc] initWithTitle:@(TOTK_UI("游戏","Game"))];
 NSMenuItem *gameItem=[[NSMenuItem alloc] initWithTitle:gameMenu.title action:nil keyEquivalent:@""];gameItem.submenu=gameMenu;[menu addItem:gameItem];
 pauseMenuItem=[[NSMenuItem alloc] initWithTitle:@(TOTK_UI("暂停","Pause")) action:@selector(togglePause:) keyEquivalent:@"p"];
 pauseMenuItem.keyEquivalentModifierMask=NSEventModifierFlagCommand;pauseMenuItem.target=menuActions;[gameMenu addItem:pauseMenuItem];
 front_pause_update_ui();pauseMenuItem.enabled=front_pause_available();
#ifdef RUNTIME_AMIIBO
 front_menu_amiibo_add(menu);
#endif
 front_menubar_fps_add(menu);NSApp.mainMenu=menu;
}
/* execv can make Launch Services show the nested runtime as a generic Unix executable.
   Recover the enclosing app's system icon, including launches from the diagnostic command line. */
static void front_install_bundle_icon(void) {
 NSString *path=NSProcessInfo.processInfo.arguments.firstObject;
 if(!path.length)return;
 if(!path.isAbsolutePath)path=[NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:path];
 path=path.stringByResolvingSymlinksInPath;
 while(path.length>1){
  if([path.pathExtension.lowercaseString isEqualToString:@"app"]){
   /* The raw icns has no rounded app mask; Finder's own icon for the app keeps macOS's presentation. */
   NSImage *icon=[[NSWorkspace.sharedWorkspace iconForFile:path] copy];
   if(icon){
    icon.size=NSMakeSize(512,512);   /* NSWorkspace gives 32 points; 512 lets the Dock pick a high-resolution representation. */
    NSApp.applicationIconImage=icon;
   }
   return;
  }
  path=path.stringByDeletingLastPathComponent;
 }
}
static void *guest_main(void *callback){@autoreleasepool{((void(*)(void))callback)();}return NULL;}
void runtime_front_run(void(*callback)(void)){
 @autoreleasepool{
  bootStartNS=runtime_now_ns();
  {const char *commit=getenv("TOTK_SOURCE_COMMIT");fprintf(stderr,"[totk] built from commit %s\n",commit&&*commit?commit:"(not recorded)");}
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
  if(totk_sr_start)totk_sr_start("botw",TOTK_GAME_VERSION);   /* TOTK_STATE_REPORTING=1: starting */
#else
  if(totk_sr_start)totk_sr_start("totk",TOTK_GAME_VERSION);
#endif
  [NSApplication sharedApplication];
  /* TOTK_WINDOW_FLOAT=1: an accessory app (no Dock icon), the only kind whose window macOS shows over another app's full
     screen Space; a regular app's floating window stays covered there (2026-11-03, the user working full screen). */
  {const char *e=getenv("TOTK_WINDOW_FLOAT");[NSApp setActivationPolicy:e&&!strcmp(e,"1")?NSApplicationActivationPolicyAccessory:NSApplicationActivationPolicyRegular];}
  front_install_bundle_icon();
  runtime_mouse_set_hook(front_mouse_update);
  runtime_gamepad_start();
  /* Default window: the docked output size, 1920x1080, scaled down (16:9 kept) when the screen's visible area is smaller. */
  /* TOTK_WINDOW_SIZE=<w>x<h> (test scripts only, e.g. the 2K output test; the desktop launcher never sets it): another starting size. */
  NSRect vis=NSScreen.mainScreen?NSScreen.mainScreen.visibleFrame:NSMakeRect(0,0,1920,1080+28);CGFloat ww=1920,wh=1080;
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
  {uint64_t size=runtime_output_size_current();unsigned w=(unsigned)size,h=(unsigned)(size>>32);if(w&&h){ww=w;wh=h;}}
#endif
  {const char *e=getenv("TOTK_WINDOW_SIZE");int w=0,h=0;if(e&&sscanf(e,"%dx%d",&w,&h)==2&&w>=320&&h>=180&&w<=8192&&h<=8192){ww=w;wh=h;}}
  CGFloat k=fmin(1,fmin(vis.size.width/ww,(vis.size.height-28)/wh));ww=floor(ww*k);wh=floor(wh*k);
  window=[[TOTKWindow alloc] initWithContentRect:NSMakeRect(0,0,ww,wh) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
  /* Black behind the game from the start (PR #2281 by @oxyp1e): until a frame is presented (and while a full screen
     change, a Space switch or the full screen around the notch resizes the window before the next frame at the new size)
     the window's own background shows, the system's windowBackgroundColor, near white in the light appearance. */
  window.backgroundColor=NSColor.blackColor;
  window.releasedWhenClosed=NO;   /* a close that waits for a save (windowWillClose) must not free the window the static pointer still holds */
  /* TOTK_WINDOW_FLOAT=1 (test scripts only): the window floats above the user's other windows, in the screen's top-right
     corner, so their work does not cover it: macOS stops the display link of a covered window and the game's presents stop
     with it (a test's frames and pictures then say nothing). */
  {const char *e=getenv("TOTK_WINDOW_FLOAT");if(e&&!strcmp(e,"1")){window.level=NSFloatingWindowLevel;window.collectionBehavior|=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;}}   /* also over another app in full screen */
  /* An agent's test game (TOTK_SLOT_OWNER other than user) says so in its title: it plays a save copy and its script closes it. */
  const char *owner=getenv("TOTK_SLOT_OWNER"),*purpose=getenv("TOTK_SLOT_PURPOSE");
  window.title=owner&&*owner&&strcmp(owner,"user")?[NSString stringWithFormat:@(TOTK_UI("测试局（%s）Ver. %s：%s — 存档副本，进度不会存进你的存档，脚本会自己关闭","Test session (%s) Ver. %s: %s — save copy, progress is not saved to your save, the script closes it")),owner,TOTK_GAME_VERSION,purpose&&*purpose?purpose:TOTK_UI("代理测试","agent test")]:[NSString stringWithFormat:@GAME_NAME "  Mac — Ver. %s",TOTK_GAME_VERSION];
  windowDelegate=[TOTKWindowDelegate new];window.delegate=windowDelegate;
  front_hdr_init();
  front_install_menu();
  if(window.level!=NSFloatingWindowLevel)window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary;   /* a floating test window is an auxiliary one */
  window.tabbingMode=NSWindowTabbingModeDisallowed;
  window.contentView=[[TOTKInputView alloc] initWithFrame:NSMakeRect(0,0,ww,wh)];
  metalLayer=[CAMetalLayer layer];metalLayer.device=MTLCreateSystemDefaultDevice();metalLayer.pixelFormat=MTLPixelFormatBGRA8Unorm;
  metalLayer.backgroundColor=NSColor.blackColor.CGColor;   /* the same behind the layer's drawable (see the window above) */
  if(totk_hdr_available()){
   front_hdr_present_mode(front_hdr_enabled());front_hdr_update();
   [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer){(void)timer;front_hdr_update();}];
   fprintf(stderr,"[hdr] %s scene HDR: EDR %s (choice %s), FP16 extended linear sRGB, RenoDX-style tone mapping\n",
#ifdef GAME_BOTW190
    "BotW 1.9.0",
#elif defined(GAME_BOTW2)
    "BotW NS2",
#else
    "TOTK 1.4.3",
#endif
    front_hdr_enabled()?"on":"off",hdr_choice_word(front_hdr_choice()));
  }
  metalLayer.drawableSize=CGSizeMake(ww,wh);runtime_aspect_view(ww,wh);
  metalLayer.framebufferOnly=NO;window.contentView.wantsLayer=YES;window.contentView.layer=metalLayer;
  bootOverlay=[[NSView alloc] initWithFrame:window.contentView.bounds];bootOverlay.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
  bootOverlay.wantsLayer=YES;bootOverlay.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.035 green:0.075 blue:0.09 alpha:1].CGColor;
  bootStage=[NSTextField labelWithString:@(TOTK_UI("正在启动海拉鲁","Starting Hyrule"))];
  bootStage.font=[NSFont systemFontOfSize:25 weight:NSFontWeightSemibold];bootStage.textColor=NSColor.whiteColor;
  bootStage.alignment=NSTextAlignmentCenter;bootStage.frame=NSMakeRect(0,wh/2+20,ww,40);bootStage.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
  bootDetail=[NSTextField labelWithString:@(TOTK_UI("正在准备游戏环境","Preparing the game environment"))];
  bootDetail.font=[NSFont systemFontOfSize:14];bootDetail.textColor=[NSColor colorWithCalibratedWhite:0.72 alpha:1];
  bootDetail.alignment=NSTextAlignmentCenter;bootDetail.frame=NSMakeRect(0,wh/2-20,ww,28);bootDetail.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
  bootProgress=[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(ww/2-140,wh/2-55,280,10)];
  bootProgress.minValue=0;bootProgress.maxValue=100;bootProgress.indeterminate=YES;bootProgress.autoresizingMask=NSViewMinXMargin|NSViewMaxXMargin|NSViewMinYMargin|NSViewMaxYMargin;
  [bootOverlay addSubview:bootStage];[bootOverlay addSubview:bootDetail];[bootOverlay addSubview:bootProgress];
  [window.contentView addSubview:bootOverlay];[bootProgress startAnimation:nil];
  front_menubar_fps();
  settings_restore_start();
  settings_controller_start();
  runtime_capture_set_hook(screenshot_request);   /* the controller's capture button: a picture of the game (screenshot.h) */
  front_playtime_start();
  /* The FPS, shader and load lines: in the corner box (compact HUD), or with TOTK_HUD=corners drawn into the game picture's
     corners by the present encoder (gfx/nvn/fps_overlay.c). The box sits under the opaque boot overlay until it is hidden. */
  {TOTKVRMirror *mirror=[[TOTKVRMirror alloc] initWithFrame:window.contentView.bounds];mirror.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;   /* zeldaVR */
   [window.contentView addSubview:mirror positioned:NSWindowBelow relativeTo:bootOverlay];}
  TOTKHudBox *box=[[TOTKNotchHudBox alloc] initWithFrame:NSZeroRect];box.autoresizingMask=NSViewMinXMargin|NSViewMinYMargin;
  [window.contentView addSubview:box positioned:NSWindowBelow relativeTo:bootOverlay];hudBox=box;
  /* The settings panel's FPS graph switch, one for both games (user 2026-10-29: "改成两个游戏共用 默认打开"): fps-graph.txt
     in the folder above the game's ("on" / "off"), on when there is none. */
  {char word[16];fpsGraphEnabled=1;if(runtime_shared_setting_word("fps-graph.txt",word,sizeof word))fpsGraphEnabled=!!strncmp(word,"off",3);}
  TOTKFpsGraph *graph=[[TOTKFpsGraph alloc] initWithFrame:NSZeroRect];[box addSubview:graph];fpsGraphBox=graph;[graph setEnabled:fpsGraphEnabled];[box refresh];
  [window makeFirstResponder:window.contentView];[window center];
  if(window.level==NSFloatingWindowLevel){NSRect f=window.frame;[window setFrameOrigin:NSMakePoint(NSMaxX(vis)-f.size.width,NSMaxY(vis)-f.size.height)];}   /* TOTK_WINDOW_FLOAT: top-right corner */
  front_sync_drawable();
  if(no_raise()){[window orderBack:nil];}else if(assume_focus()){[window orderFrontRegardless];}else{[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}   /* in front of other apps' windows, keyboard left alone */
  front_start_fullscreen();   /* --fullscreen / MNG_FULLSCREEN / fullscreen.txt (#2357) */
  totk_board_start();   /* the leaderboard's rounds (board_upload.h): nothing is sent unless the player turned 我要上榜 on */
#ifdef GAME_INBOX_ID   /* game_version.h names Breath of the Wild, Bananza and Pokopia; Tears of the Kingdom otherwise */
  mng_active_start(@GAME_INBOX_ID, mng_active_version());
#else
  mng_active_start(@"totk", mng_active_version());
#endif
#if defined(TOTK_SCREENSHOT_WINDOW)
  totk_screenshot_shared=totk_shot_queue;totk_shot_start();   /* 截图分享 (shot_upload.h): off unless the player turned it on */
#endif
  front_sr_view();
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;note_window_screen();front_sr_view();panel_check_screen();}];   /* a refresh rate changed on the same screen */
  /* Full panel: Command-Tab away lowers it to a normal window (other apps' windows come in front of it), back raises it again. */
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidResignActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;if(fullPanel)window.level=NSNormalWindowLevel;}];
  [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){(void)n;panel_raise();panel_check_screen();}];
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC),dispatch_get_main_queue(),^{note_occlusion(" 3 s after opening");});
  atomic_store(&focused,1);
  runtime_gamepad_focus(window.isKeyWindow||assume_focus());   /* a test window never becomes key (TOTK_ASSUME_FOCUS) */
  if(!vsync_link_start(&displayLink,vsync_callback,vsync_tick))runtime_fail("native display link initialization");   /* a 60 Hz timer while macOS gives no link */
  note_window_screen();
  pthread_t guest;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,8*1024*1024);int err=pthread_create(&guest,&attr,guest_main,(void *)callback);pthread_attr_destroy(&attr);if(err)runtime_fail("native game thread creation");
  phone_install_menu();
  mng_game_window_runs();[NSApp run];runtime_fail("native event loop returned unexpectedly");
 }
}
/* AppKit text entry, including controller navigation; independent of the renderer. */
#include "text_keyboard.h"
static __weak TOTKTextBar *openBar;   /* main thread only */
void runtime_front_text_test(const char *op,const char *text){
 NSString *o=[NSString stringWithUTF8String:op],*t=[NSString stringWithUTF8String:text?text:""]?:@"";
 dispatch_async(dispatch_get_main_queue(), ^{
  TOTKTextBar *bar=openBar;if(!bar){fprintf(stderr,"[totk] keyboard test: no text entry bar is open\n");return;}
  if([o isEqualToString:@"type"]){bar.field.stringValue=[bar.field.stringValue stringByAppendingString:t];[bar refilter];}
  else if([o isEqualToString:@"enter"])[bar control:bar.field textView:(NSTextView *)bar.field.currentEditor doCommandBySelector:@selector(insertNewline:)];
  else if([o isEqualToString:@"shot"]){   /* the bar as drawn (window screenshots of the game picture do not include AppKit views) */
   NSBitmapImageRep *rep=[bar bitmapImageRepForCachingDisplayInRect:bar.bounds];[bar cacheDisplayInRect:bar.bounds toBitmapImageRep:rep];
   NSData *png=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];BOOL ok=[png writeToFile:t atomically:YES];
   fprintf(stderr,"[totk] keyboard test: bar picture %s %s\n",t.UTF8String,ok?"written":"FAILED");return;}
  else if([o isEqualToString:@"esc"])[bar control:bar.field textView:(NSTextView *)bar.field.currentEditor doCommandBySelector:@selector(cancelOperation:)];
  fprintf(stderr,"[totk] keyboard test: %s -> field \"%s\"\n",o.UTF8String,bar.field.stringValue.UTF8String);
 });
}
int runtime_front_text_input(const RuntimeTextRequest *req,char *out,size_t out_size){
 if(!window||!req||!out||!out_size){fprintf(stderr,"[totk] keyboard: no game window for text entry; cancelled\n");return 0;}
 NSString *prompt=[NSString stringWithUTF8String:req->prompt?req->prompt:""]?:@"",*initial=[NSString stringWithUTF8String:req->initial?req->initial:""]?:@"";
 int maxU=req->max_units,minU=req->min_units,digits=req->digits_only,secure=req->secure;uint32_t dis=req->disabled;
 __block NSString *result=nil;dispatch_semaphore_t sem=dispatch_semaphore_create(0);
 dispatch_async(dispatch_get_main_queue(), ^{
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
 });
 dispatch_semaphore_wait(sem,DISPATCH_TIME_FOREVER);
 if(!result)return 0;
 snprintf(out,out_size,"%s",result.UTF8String?result.UTF8String:"");
 return 1;
}
#ifdef RUNTIME_AMIIBO
#include "amiibo_picker.h"
#endif
static int viReady;
static unsigned displayIdentity,layerIdentity;
static void vi_initialize(void){if(!metalLayer)runtime_fail("VI requires native macOS window");viReady=1;fprintf(stderr,"[totk] native VI display initialized\n");}
static uint32_t vi_open(void **out){if(!viReady||!out)return 0xf601;*out=&displayIdentity;return 0;}
static uint32_t vi_layer(void **out,void *display){if(!out||display!=&displayIdentity)return 0xf601;*out=&layerIdentity;return 0;}
static uint32_t vi_window(void **out,void *layer){if(!out||layer!=&layerIdentity)return 0xf601;*out=front_metal_layer();return 0;}
static uint32_t vi_vsync(void *ev,void *display){
 if(!ev||display!=&displayIdentity)return 0xf601;hle_bind_system_event(ev,1);
 pthread_mutex_lock(&vsyncLock);if(vsyncCount>=16)runtime_fail("VI display event limit");vsyncEvents[vsyncCount++]=ev;pthread_mutex_unlock(&vsyncLock);return 0;
}
#ifdef GAME_BOTW
static uint32_t vi_scaling_mode(void *layer,int mode){(void)layer;(void)mode;return 0;}
#endif
void *runtime_front_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn2vi10InitializeEv",vi_initialize},{"_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE",vi_open},
 {"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE",vi_layer},{"_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE",vi_window},
 {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",vi_vsync}
#ifdef GAME_BOTW
 ,{"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",vi_scaling_mode}   /* SDK 7: the window scales itself */
#endif
 };
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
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
