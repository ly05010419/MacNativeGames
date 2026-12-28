/* Actual settings view, shortcut latch and gamepad routing; no game files or player settings. */
#define FRONTEND_REAL_GAMEPAD
#define main command_q_main
#include "../command_q/probe.m"
#undef main
#include "../../runtime/gamepad.m"
#include <assert.h>
int mtl_display_hz(void) { return 120; }   /* gfx/nvn/nvn_mtl.m: the window's screen (the interpolation row asks) */
void runtime_feedback_attach(GCController *c){(void)c;}
void runtime_feedback_detach(GCController *c){(void)c;}
void runtime_feedback_quiet(void){}
int runtime_gyro_enabled(void){return 0;}
void runtime_motion_mouse(int on){(void)on;}
void runtime_motion_feed_mouse(const double a[3],const double g[3],uint64_t n){(void)a;(void)g;(void)n;}
uint64_t runtime_keyboard_buttons(void){return 0;}
/* runtime/account.c's users (the User page) and hle_nvn.c's pacing (the 排行榜 page), as the panel probe has them. */
static RuntimeUser probeUsers[1]={{1,2,"Local"}};
int runtime_users_get(RuntimeUser *out,int max){if(max<1)return 0;out[0]=probeUsers[0];return 1;}
int runtime_users_active(RuntimeUser *out){*out=probeUsers[0];return 0;}
int runtime_users_next(RuntimeUser *out){*out=probeUsers[0];return 0;}
int runtime_users_add(const char *name){(void)name;return -1;}
int runtime_users_choose(int index){return index?-1:0;}
void nvn_board_pacing(int *lock,int *interp){*lock=0;*interp=0;}
static int probeCaptures;
static void probe_capture(void){probeCaptures++;}
static unsigned checks;
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static RuntimeGamepadState pad(uint64_t b){return (RuntimeGamepadState){.connected=1,.buttons=b};}
static double instant;
static void press(uint64_t b){[settingsPanel controllerPad:pad(0) time:instant+=1 active:YES];[settingsPanel controllerPad:pad(b) time:instant+=0.1 active:YES];}
@interface SettingsPreviewDelegate:NSObject<NSWindowDelegate>
@end
@implementation SettingsPreviewDelegate
-(void)windowWillClose:(NSNotification *)n{(void)n;[NSApp stop:nil];}
@end
int main(int argc,char **argv){@autoreleasepool{
 if(argc<2)return 2;start=clock_ns();
 /* no network in a test: the 排行榜, 截图分享 and 着色器贡献 pages read a closed port, and no data folder takes part */
 setenv("TOTK_BOARD_URL","http://127.0.0.1:9/v1/board",1);setenv("TOTK_SHOT_URL","http://127.0.0.1:9/v1/shots",1);
 setenv("TOTK_NAME_URL","http://127.0.0.1:9/v1/name",1);setenv("TOTK_STATS_URL","http://127.0.0.1:9",1);unsetenv("TOTK_BOARD_DIR");unsetenv("TOTK_DSU");
 NSString *controls=[@(argv[1]) stringByAppendingPathComponent:@"controls.txt"];setenv("TOTK_CONTROLS",controls.UTF8String,1);
 [NSApplication sharedApplication];controller_map_default(controllerMap,controllerModes);
 window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,1000,760) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
 window.releasedWhenClosed=NO;window.contentView=[[TOTKInputView alloc] initWithFrame:window.contentView.bounds];
 /* L3 + R3 pressed together opens the panel at once (games/totk, user 2026-10-29), not one of them alone; from there the game gets
    nothing until both are released; once per press. A button picked in the key bindings replaces the chord, opens the
    panel by itself, never reaches the game, and is saved in controller-settings.txt (-1: the chord, the file removed). */
 hidPad=(HIDPadState){.present=1};runtime_gamepad_settings_enable(1);RuntimeGamepadState out;
 CHECK(SETTINGS_CHORD==((1ull<<4)|(1ull<<5))&&runtime_gamepad_settings_button()==-1);
 hidPad.buttons=1ull<<4;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());
 hidPad.buttons=0;refresh_gamepads();hidPad.buttons=1ull<<5;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());
 hidPad.buttons=1ull<<8|1ull<<9|1ull<<4;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());   /* the old chord does nothing */
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 hidPad.buttons=1ull<<4;refresh_gamepads();hidPad.buttons=SETTINGS_CHORD;refresh_gamepads();
 CHECK(runtime_gamepad_settings_requested());CHECK(!runtime_gamepad_settings_requested());
 runtime_gamepad_read(&out);CHECK(!out.buttons&&textCapture==2);
 refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());   /* once per press */
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);CHECK(textCapture==0);
 runtime_gamepad_settings_enable(0);hidPad.buttons=SETTINGS_CHORD;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);runtime_gamepad_settings_enable(1);
 NSString *saved=[@(argv[1]) stringByAppendingPathComponent:@"controller-settings.txt"];
 runtime_gamepad_settings_button_set(10);   /* the menu button (+ in the game) */
 CHECK(runtime_gamepad_settings_button()==10&&[[NSString stringWithContentsOfFile:saved encoding:NSUTF8StringEncoding error:nil] isEqualToString:@"menu\n"]);
 hidPad.buttons=SETTINGS_CHORD;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());
 runtime_gamepad_read(&out);CHECK(out.buttons);   /* the chord is the game's again */
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 hidPad.buttons=1ull<<10;refresh_gamepads();CHECK(runtime_gamepad_settings_requested());
 runtime_gamepad_read(&out);CHECK(!(out.buttons&(1ull<<10)));
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);runtime_gamepad_read(&out);CHECK(textCapture==0);
 hidPad.buttons=1ull<<10;refresh_gamepads();CHECK(runtime_gamepad_settings_requested());hidPad.buttons=0;refresh_gamepads();
 runtime_gamepad_read(&out);runtime_gamepad_read(&out);
 atomic_store(&settingsButton,-1);load_settings_button();CHECK(runtime_gamepad_settings_button()==10);   /* the next start reads it */
 runtime_gamepad_settings_button_set(CONTROLLER_SETTINGS_NONE);
 CHECK(runtime_gamepad_settings_button()==CONTROLLER_SETTINGS_NONE&&[[NSString stringWithContentsOfFile:saved encoding:NSUTF8StringEncoding error:nil] isEqualToString:@"none\n"]);
 atomic_store(&settingsButton,-1);load_settings_button();CHECK(runtime_gamepad_settings_button()==CONTROLLER_SETTINGS_NONE);
 hidPad.buttons=SETTINGS_CHORD;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());
 runtime_gamepad_read(&out);CHECK(out.buttons==((1ull<<4)|(1ull<<5)));
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 runtime_gamepad_settings_button_set(CONTROLLER_SETTINGS_CHORD);
 CHECK(runtime_gamepad_settings_button()==-1&&![NSFileManager.defaultManager fileExistsAtPath:saved]);
 hidPad.buttons=1ull<<10;refresh_gamepads();CHECK(!runtime_gamepad_settings_requested());runtime_gamepad_read(&out);CHECK(out.buttons);
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 /* The screenshot button (shared screenshot.h, as games/totk): the touchpad held 3 s takes one picture per hold through the
    capture hook, the game still gets what the button drives; another button can take the hold (controller-screenshot.txt),
    "none" turns it off, the default removes the file. The probe's clock runs 100 times faster (mode 2). */
 runtime_capture_set_hook(probe_capture);mode=2;
 CHECK(runtime_gamepad_screenshot_button()==CONTROLLER_SCREENSHOT_DEFAULT&&CONTROLLER_SCREENSHOT_DEFAULT==16);
 hidPad.buttons=1ull<<16;refresh_gamepads();CHECK(probeCaptures==0);
 usleep(40000);refresh_gamepads();CHECK(probeCaptures==1);
 usleep(40000);refresh_gamepads();CHECK(probeCaptures==1);   /* once per hold */
 hidPad.buttons=0;refresh_gamepads();hidPad.buttons=1ull<<16;refresh_gamepads();usleep(40000);refresh_gamepads();CHECK(probeCaptures==2);
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 NSString *shotSaved=[@(argv[1]) stringByAppendingPathComponent:@"controller-screenshot.txt"];
 runtime_gamepad_screenshot_button_set(3);CHECK(runtime_gamepad_screenshot_button()==3&&[NSFileManager.defaultManager fileExistsAtPath:shotSaved]);
 hidPad.buttons=1ull<<16;refresh_gamepads();usleep(40000);refresh_gamepads();CHECK(probeCaptures==2);   /* the touchpad no longer */
 hidPad.buttons=1ull<<3;refresh_gamepads();usleep(40000);refresh_gamepads();CHECK(probeCaptures==3);
 hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 atomic_store(&screenshotButton,16);load_screenshot_button();CHECK(runtime_gamepad_screenshot_button()==3);   /* the next start reads it */
 runtime_gamepad_screenshot_button_set(-1);CHECK([[NSString stringWithContentsOfFile:shotSaved encoding:NSUTF8StringEncoding error:nil] isEqualToString:@"none\n"]);
 hidPad.buttons=1ull<<3;refresh_gamepads();usleep(40000);refresh_gamepads();CHECK(probeCaptures==3);hidPad.buttons=0;refresh_gamepads();runtime_gamepad_read(&out);
 runtime_gamepad_screenshot_button_set(CONTROLLER_SCREENSHOT_DEFAULT);CHECK(![NSFileManager.defaultManager fileExistsAtPath:shotSaved]);
 runtime_capture_press();CHECK(probeCaptures==4);   /* the input file's "capture" and the P key */
 runtime_capture_set_hook(NULL);
 mode=0;
 hidPad=(HIDPadState){0};runtime_gamepad_clear();
 settings_controller_tick(pad(0),NO,YES,0);settings_controller_tick(pad(SETTINGS_CHORD),YES,YES,0.1);CHECK(settingsOpen&&textCapture==1);
 CHECK(settingsPanel.controllerTargets.count==settingsPanel.rows.count+(settingsPanel.page==SETTINGS_PAGE_DISPLAY?settingsPanel.displayButtons.count:0)+1&&settingsPanel.controllerTargets.lastObject==settingsPanel.homeButton);   /* the display page: its buttons after the rows; every page: 访问主页 last (the shared panel, as games/totk) */
 /* The effects page (2026-11-17: the picture filters and edge smoothing, moved from Display): its rows, then Reset to
    defaults, then 访问主页. The row tests below run there: a menu first, then switches. */
 [settingsPanel selectPage:SETTINGS_PAGE_EFFECTS];
 CHECK(settingsPanel.rows.count==5&&settingsPanel.controllerTargets.count==settingsPanel.rows.count+2&&settingsPanel.controllerTargets[5]==settingsPanel.effectsButtons[0]&&settingsPanel.controllerTargets.lastObject==settingsPanel.homeButton);
 /* Replace row setters with test-local values; changes must use each row's original control action. */
 __block int choice=0,toggle=0;
 TOTKSettingRow *r=settingsPanel.rows[0];r.choices=@[@"Off",@"30",@"60"];r.values=@[@0,@30,@60];r.get=^int{return choice;};r.set=^(int v){choice=v;};
 NSPopUpButton *popup=(NSPopUpButton *)r.control;[popup removeAllItems];[popup addItemsWithTitles:r.choices];[r refresh];
 settingsPanel.rows[1].set=nil;settingsPanel.rows[1].control.enabled=NO;
 /* The first switch past row 1, found by kind: rows move when the panel gains one (PR #940's FPS graph). */
 NSUInteger sw=NSNotFound;for(NSUInteger i=2;i<settingsPanel.rows.count&&sw==NSNotFound;i++)if(!settingsPanel.rows[i].choices&&settingsPanel.rows[i].control.enabled)sw=i;
 CHECK(sw!=NSNotFound);
 TOTKSettingRow *s=settingsPanel.rows[sw];s.get=^int{return toggle;};s.set=^(int v){toggle=v;};
 settingsPanel.controllerIndex=0;[settingsPanel controllerHighlight];
 [settingsPanel controllerPad:pad(1) time:0.2 active:YES];CHECK(choice==0); /* opening input must be released */
 for(NSView *v in settingsPanel.controllerTargets)CHECK(v.layer.borderWidth==0);   /* nothing highlighted before the controller moves */
 press(1ull<<14);CHECK(choice==0&&settingsPanel.controllerTargets[0].layer.borderWidth==2);   /* the first move only shows where it is */
 press(1ull<<14);CHECK(choice==30);press(1ull<<12);CHECK(choice==0);
 press(1ull<<15);CHECK(settingsPanel.controllerIndex!=1&&settingsPanel.controllerIndex>1);
 settingsPanel.controllerIndex=sw;press(1ull<<14);CHECK(toggle==1);press(1ull<<14);CHECK(toggle==1);press(1ull<<12);CHECK(toggle==0);
 for(int family=GAMEPAD_TYPE_XBOX;family<=GAMEPAD_TYPE_SWITCH;family++){
  runtime_gamepad_type_set(family);settingsPanel.controllerIndex=sw;toggle=0;g_settings_controller_active=YES;
  settingsPanel.rows[sw].get=^int{return toggle;};settingsPanel.rows[sw].set=^(int v){toggle=v;};
  press(family==GAMEPAD_TYPE_SWITCH?2:1);CHECK(toggle==1);
  press(family==GAMEPAD_TYPE_SWITCH?1:2);CHECK(!settingsOpen&&textCapture==2);
  settings_show(1);CHECK(settingsOpen);
 }
 [settingsPanel controllerPad:pad(0) time:2 active:NO];[settingsPanel controllerPad:pad(1ull<<15) time:3 active:YES];CHECK(!settingsPanel.controllerArmed);
 [settingsPanel controllerPad:pad(0) time:4 active:YES];CHECK(settingsPanel.controllerArmed);
 g_settings_controller_active=YES;settingsPanel.controllerIndex=0;[settingsPanel controllerPad:pad(1ull<<15) time:5 active:YES];NSInteger first=settingsPanel.controllerIndex;
 [settingsPanel controllerPad:pad(1ull<<15) time:5.1 active:YES];CHECK(settingsPanel.controllerIndex==first);
 [settingsPanel controllerPad:pad(1ull<<15) time:5.5 active:YES];CHECK(settingsPanel.controllerIndex!=first);
 settings_show(0);textEntryOpen=1;settings_show(1);CHECK(!settingsOpen);
 settings_controller_tick(pad(SETTINGS_CHORD),YES,YES,6);CHECK(!settingsOpen);textEntryOpen=0;
 settings_controller_tick(pad(SETTINGS_CHORD),YES,YES,7);CHECK(!settingsOpen);
 settings_controller_tick(pad(0),NO,YES,8);settings_controller_tick(pad(SETTINGS_CHORD),YES,YES,9);CHECK(settingsOpen);
 settings_controller_tick(pad(0),NO,YES,10);settings_controller_tick(pad(SETTINGS_CHORD),YES,YES,11);CHECK(!settingsOpen);
 printf("pass: controller settings (%u checks)\n",checks);
 if(argc>2){
  window.title=@"Controller Settings Preview — no game settings changed";
  runtime_gamepad_clear();runtime_gamepad_type_set(!strcmp(argv[2],"--preview")?GAMEPAD_TYPE_AUTO:GAMEPAD_TYPE_PLAYSTATION);
  settings_show(1);[window center];[window.contentView layoutSubtreeIfNeeded];
  if(strcmp(argv[2],"--preview")){
   NSView *v=window.contentView;NSBitmapImageRep *rep=[v bitmapImageRepForCachingDisplayInRect:v.bounds];[v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
   CHECK([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(argv[2]) atomically:YES]);
  }else{
   SettingsPreviewDelegate *delegate=[SettingsPreviewDelegate new];window.delegate=delegate;
   [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];
   dispatch_async(dispatch_get_main_queue(),^{runtime_gamepad_start();settings_controller_start();});[NSApp run];
  }
 }
 [settingsPanel.timer invalidate];[settingsControllerTimer invalidate];runtime_gamepad_settings_enable(0);return 0;
}}
