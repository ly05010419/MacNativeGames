#include "exit_reason.h"   /* every way out says why (each game's part below) */
#if defined(GAME_LM3)
/* Luigi's Mansion 3's part of the settings panel (shared/runtime/settings_panel.h reads it, SETTINGS_GAME_PART 1 and 2), as
   the Zelda games have it: key 1 (or Command-,) opens and closes it. It replaces the "Game Controls" window and its F1-F4
   shortcuts (user 2026-11-23: "la meme ui que BOTW"); its picture rows edit the same settings that window did
   (display_settings.h: saved in the org.macnativegames.totk.display defaults, applied by controls_apply). Modelled on
   games/eow's file, this game's sibling fork.
   Display
     overlay              off / bare FPS / FPS + playtime / all / FPS and frame debug info   fps_overlay_set_hud_mode,
                                                                             graphics-overlay.txt
     FPS graph            switch                         fps-graph.txt
     resolution           720p / 900p / 1080p / 1440p    the target the game's picture is made for (with MetalFX below)
     aspect ratio         16:9 / 16:10 / 21:9            runtime_aspect_set_ratio (aspect_patch.h, 1.4.0 only; greyed on
                                                         1.2.0 or with TOTK_ASPECT): the camera frames that shape and the
                                                         picture keeps it in the window
     window mode          windowed / full screen / borderless
     vertical sync        switch
     frame limit          off / 30 / 60 / 120            the real frames' limiter (nvn_control_pacing) and the game's own
                                                         target frame time (runtime_frame_target_set, 1.4.0)
     frame generation     switch                         MetalFX frame generation, one frame between each pair
   Input
     controller type      auto / Xbox / PlayStation / Switch   runtime_gamepad_type_set (gamepad.m), controller-type.txt
     rumble               switch                         runtime_feedback_choose (hid_feedback.c), rumble.txt
     gyro                 shown only (hid_feedback.c decides it at the start)
     DSU                  switch, server, slot, status   the shared DSU rows
   Effects
     MetalFX upscaling    off / quality / balanced / performance   the 3D render size under the resolution above; Reset to
                                                         defaults: quality, the start's default
   Key bindings, with the screenshot row (P, or the touchpad held 3 s); 性能排行榜 and 截图分享 (both off by default).
   Left out, as in Echoes of Wisdom: the User page (the saves stay under the one account, runtime/account.c), the 着色器贡献
   page, VR. */
#if SETTINGS_GAME_PART == 1
#define SETTINGS_HAS_EFFECTS 1
#define SETTINGS_HAS_BOARD 1
#define SETTINGS_HAS_SHOTS 1
#define SETTINGS_HAS_CONTRIB 0

/* Settings live alongside controls.txt and are restored before the guest starts (the picture settings: display_load). */
static void settings_restore_start(void) {
 int v;
 if(settings_read_int("graphics-overlay.txt",&v)&&v<=HUD_MODE_BARE)fps_overlay_set_hud_mode(v);
}
/* What the shared panel asks of a game that this one does not have: no state reporting (gfx/nvn/totk_state_report.m),
   nothing to tell when the panel opens or closes. */
static void (*const totk_sr_settings)(int open) = NULL;

/* The DSU rows of the input page (runtime/dsu_client.h in gamepad.m): a server to read a controller's motion and buttons from. */
#include "dsu_settings_rows.h"
#include "phone_settings_rows.h"
/* A picture setting: set, saved and applied at once (controls_apply: render size, pacing, frame generation, the window). */
static void settings_display_changed(void) { display_save(); controls_apply(); }
/* The effects page: MetalFX upscaling. */
static void settings_effect_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 [rows addObject:settings_row(settings_text("MetalFX 空间超分","MetalFX upscaling"),
  @[settings_text("关闭 · 100% 渲染","Off · 100% rendering"),settings_text("质量 · 约 67% 渲染","Quality · about 67%"),
    settings_text("平衡 · 约 59% 渲染","Balanced · about 59%"),settings_text("性能 · 50% 渲染","Performance · 50%")],@[@0,@1,@2,@3],
  ^int{return controlQuality;},^(int v){controlQuality=v;settings_display_changed();})];
}
/* The effects page's "Reset to defaults" (settings_panel.h resetEffects:): MetalFX upscaling back to quality, the start's
   default (display_load). */
static void settings_effects_reset(void) {
 controlQuality=1;settings_display_changed();
 fprintf(stderr,"[lm3] settings: the effects page back to the defaults\n");
}

static NSArray<TOTKSettingRow *> *settings_rows(void) {
 NSMutableArray<TOTKSettingRow *> *rows=[NSMutableArray array];
 /* Display */
 [rows addObject:settings_row(settings_text("性能信息","Overlay"),
  @[settings_on_off(0),settings_text("极简 FPS","Bare FPS"),settings_text("FPS 与游玩时间","FPS + playtime"),settings_text("全部","All"),
    settings_text("FPS 和帧调试信息","FPS and frame debug info")],
  @[@(HUD_MODE_OFF),@(HUD_MODE_BARE),@(HUD_MODE_MINIMAL),@(HUD_MODE_ALL),@(HUD_MODE_FULL)],
  ^int{return fps_overlay_hud_mode();},^(int v){fps_overlay_set_hud_mode(v);settings_save_int("graphics-overlay.txt",v,"overlay");[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_row(settings_text("帧率图","FPS graph"),nil,nil,
  ^int{return fpsGraphEnabled;},^(int v){fpsGraphEnabled=v;runtime_setting_save("fps-graph.txt",v?"on":"off","FPS graph");[(TOTKFpsGraph *)fpsGraphBox setEnabled:v];[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_row(settings_text("分辨率","Resolution"),@[@"1280 × 720",@"1600 × 900",@"1920 × 1080",@"2560 × 1440"],@[@0,@1,@2,@3],
  ^int{return displayResolution;},^(int v){displayResolution=v;settings_display_changed();})];
 {NSString *t=settings_text("画面比例","Aspect ratio");NSArray<NSString *> *names=@[settings_text("16:9（游戏原有）","16:9 (the game's own)"),@"16:10",@"21:9"];
  const char *env=getenv("TOTK_ASPECT");
  if((env&&*env)||!runtime_aspect_set_ratio(runtime_aspect_now()))
   [rows addObject:settings_fixed(t,env&&*env?[NSString stringWithFormat:@"TOTK_ASPECT=%s",env]:names[0])];
  else [rows addObject:settings_row(t,names,@[@0,@1,@2],^int{return displayAspect;},^(int v){displayAspect=v;settings_display_changed();})];}
 [rows addObject:settings_row(settings_text("窗口模式","Window mode"),
  @[settings_text("窗口","Windowed"),settings_text("全屏（独立空间）","Full screen"),settings_text("无边框窗口","Borderless window")],@[@0,@1,@2],
  ^int{return displayMode;},^(int v){displayMode=v;settings_display_changed();})];
 [rows addObject:settings_row(settings_text("垂直同步","Vertical sync"),nil,nil,^int{return controlVsync;},^(int v){controlVsync=v;settings_display_changed();})];
 [rows addObject:settings_row(settings_text("帧率上限","Frame limit"),@[settings_on_off(0),@"30",@"60",@"120"],@[@0,@30,@60,@120],
  ^int{return controlCap;},^(int v){controlCap=v;settings_display_changed();})];
 [rows addObject:settings_row(settings_text("补帧（MetalFX）","Frame generation (MetalFX)"),nil,nil,^int{return controlFI;},^(int v){controlFI=v;settings_display_changed();})];
 NSUInteger display=rows.count;
 settings_phone_rows(rows);   /* first on the input page: phone_settings_rows.h */
 /* Input */
 TOTKSettingRow *pad=settings_row(settings_text("手柄类型","Controller type"),@[settings_pad_auto_text(),@"Xbox",@"PlayStation",@"Switch"],
  @[@(GAMEPAD_TYPE_AUTO),@(GAMEPAD_TYPE_XBOX),@(GAMEPAD_TYPE_PLAYSTATION),@(GAMEPAD_TYPE_SWITCH)],
  ^int{return runtime_gamepad_type(NULL);},^(int v){runtime_gamepad_type_set(v);});
 pad.firstTitle=^NSString *{return settings_pad_auto_text();};[rows addObject:pad];
 [rows addObject:settings_feedback_row(0)];   /* rumble */
 [rows addObject:settings_feedback_row(1)];   /* gyro: shown, decided at the start */
 settings_dsu_rows(rows);
 NSUInteger input=rows.count;
 /* Effects */
 settings_effect_rows(rows);
 for(NSUInteger i=0;i<rows.count;i++)rows[i].page=i<display?SETTINGS_PAGE_DISPLAY:i<input?SETTINGS_PAGE_INPUT:SETTINGS_PAGE_EFFECTS;
 return rows;
}
/* The game actions the key bindings page lists, in its order; action -1 starts a section (SettingsAction,
   SETTINGS_BIND_PANEL: shared/runtime/settings_panel.h). Named after the Switch buttons; A confirms and B goes back in the menus. */
static const SettingsAction *settings_actions(int *count) {
 static const SettingsAction list[]={
  {-1,"移动（左摇杆）","Movement (left stick)",NULL},
  {KEYMAP_MOVE_UP,"向前","Forward",NULL},{KEYMAP_MOVE_DOWN,"向后","Back",NULL},
  {KEYMAP_MOVE_LEFT,"向左","Left",NULL},{KEYMAP_MOVE_RIGHT,"向右","Right",NULL},
  {-1,"右摇杆","Right stick",NULL},
  {KEYMAP_CAMERA_UP,"右摇杆 向上","Right stick up",NULL},{KEYMAP_CAMERA_DOWN,"右摇杆 向下","Right stick down",NULL},
  {KEYMAP_CAMERA_LEFT,"右摇杆 向左","Right stick left",NULL},{KEYMAP_CAMERA_RIGHT,"右摇杆 向右","Right stick right",NULL},
  {-1,"按键","Buttons",NULL},
  {KEYMAP_A,"A 键（确认）","A button (confirm)","A"},
  {KEYMAP_B,"B 键（返回）","B button (back)","B"},
  {KEYMAP_X,"X 键","X button","X"},
  {KEYMAP_Y,"Y 键","Y button","Y"},
  {KEYMAP_L,"L 键","L button","L"},
  {KEYMAP_R,"R 键","R button","R"},
  {KEYMAP_ZL,"ZL 键","ZL button","ZL"},
  {KEYMAP_ZR,"ZR 键","ZR button","ZR"},
  {KEYMAP_LSTICK,"按下左摇杆","Left stick press","L3"},
  {KEYMAP_RSTICK,"按下右摇杆","Right stick press","R3"},
  {KEYMAP_PLUS,"+ 键","+ button","+"},
  {KEYMAP_MINUS,"− 键","− button","−"},
  {-1,"十字键","D-pad",NULL},
  {KEYMAP_DUP,"十字键 上","D-pad up","↑"},{KEYMAP_DDOWN,"十字键 下","D-pad down","↓"},
  {KEYMAP_DLEFT,"十字键 左","D-pad left","←"},{KEYMAP_DRIGHT,"十字键 右","D-pad right","→"},
  {-1,"设置和截图","Settings & screenshots",NULL},
  {SETTINGS_BIND_PANEL,"打开 / 关闭设置面板","Open / close this panel",NULL},
  {KEYMAP_SCREENSHOT,"截图","Screenshot",NULL}};
 *count=(int)(sizeof list/sizeof *list);
 return list;
}
#elif SETTINGS_GAME_PART == 2
/* Diagnostics (TOTK_INPUT_FILE "panelshot <page> <path>", runtime/input.c): the panel open on page 0 display, 1 input, 2 the
   keyboard and mouse drawing, 3 the controller drawing, drawn into a PNG (window screenshots do not show AppKit views to a
   script). */
void runtime_settings_shot(int page,const char *path){
 NSString *file=@(path);
 dispatch_async(dispatch_get_main_queue(), ^{
  g_settings_bindings_list=NO;
  if(page>=2){g_settings_bindings_device=page-2;g_settings_page=SETTINGS_PAGE_BINDINGS;}else g_settings_page=page?SETTINGS_PAGE_INPUT:SETTINGS_PAGE_DISPLAY;
  if(settingsOpen)settings_rebuild();else settings_show(1);
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(0.5*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
   TOTKSettingsPanel *panel=settingsPanel;if(!panel){fprintf(stderr,"[totk] panelshot: no panel\n");return;}
   [panel refresh];[panel displayIfNeeded];
   NSBitmapImageRep *rep=[panel bitmapImageRepForCachingDisplayInRect:panel.bounds];[panel cacheDisplayInRect:panel.bounds toBitmapImageRep:rep];
   BOOL ok=[[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES];
   fprintf(stderr,"[totk] panelshot: page %d %s %s\n",page,file.UTF8String,ok?"written":"FAILED");});
 });
}
#endif
#else
#if defined(GAME_EOW)
/* Echoes of Wisdom's part of the settings panel (shared/runtime/settings_panel.h reads it, SETTINGS_GAME_PART 1 and 2).
   Until 2026-11-17 this game had no panel: keys 1-4 toggled a reminder box and three shortcuts, of which only key 1 did
   anything here (game_patches.c answered "unavailable" to the 2K and ultrawide keys, and frame interpolation has no hooks
   for this game). It now has the Zelda games' panel and pages, as far as this game supports them (modelled on
   games/acnh's, the other fork of games/by3):
   Display
     overlay              all / FPS full information / FPS + playtime / off   fps_overlay_set_hud_mode (shared fps_overlay.c),
                                                                             graphics-overlay.txt
     FPS graph            switch                         fps-graph.txt
     frame rate           60 fps, greyed out             the game's logic counts frames (README.md: more than 60 is not
                                                         done), so there is nothing to choose
     frame interpolation  not available, greyed out      MetalFX frame interpolation (gfx/nvn/totk_mfx.m) needs the game's
                                                         scene, depth, camera and UI passes; its hooks know Tears of the
                                                         Kingdom's, not this game's
   Input
     controller type      auto / Xbox / PlayStation / Switch   runtime_gamepad_type_set (gamepad.m), controller-type.txt
     rumble               switch                         runtime_feedback_choose (hid_feedback.c), rumble.txt; the game asks
                                                         for its vibration devices at the start, so turned on in a run
                                                         without them it says "from the next launch"
     DSU                  switch, server, slot, status   the shared DSU rows (dsu_settings_rows.h, gamepad.m dsu_client.h)
   Effects
     picture              1080p / 1080p + MetalFX        the window shows the game's picture scaled; MetalFX can upscale it
                          upscaling                      to a larger window or full screen instead of the plain scaling
                                                         (the present's output stage, flags mfx_upscale + mfx_output,
                                                         gfx/nvn/nvn_mtl.m output_upscale), graphics-output.txt;
                                                         TOTK_MFX_UPSCALE / TOTK_MFX_OUTPUT decide first. Reset to
                                                         defaults: plain scaling again (the file removed).
   Key bindings, with the screenshot row (P, or the touchpad held 3 s); 性能排行榜 and 截图分享 (both off by default).
   Left out: the User page (see below), the 着色器贡献 page (this game's shader list grows from a work folder's cache by
   hand, README.md Shaders; no contribution file or upload), VR, the game's language (it follows the Mac: app/launcher.c
   sets TOTK_LOCALE), aspect ratio and render resolution (no patch for them here), gyro aiming (the game reads no motion),
   rumble strength and mouse sensitivity (no such settings here).
   The User page: the shared users (shared/runtime/users.h, account.c) give each user a save area of their own; this game
   keeps the one account it has always had (runtime/account.c, <TOTK_PROFILE_DIR>/account.uid) and its saves under it
   (runtime/fs_host.c profile/save/<uid>), which the app's launcher backs up before each start. Moving those saves under a
   users list is a migration of the player's data that has not been tried on a real profile; until it is, the saves stay
   exactly where they are. The game has its own save files inside that one save area. */
#if SETTINGS_GAME_PART == 1
#define SETTINGS_HAS_EFFECTS 1
#define SETTINGS_HAS_BOARD 1
#define SETTINGS_HAS_SHOTS 1
#define SETTINGS_HAS_CONTRIB 0
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_up.h"   /* mfxup_*: MetalFX upscaling of the picture */

/* The picture: 1 MetalFX upscales it (both flags: the game's own upscale stage, which has no hook in this game, and the
   window's output), 0 plain scaling. */
static int settings_picture_locked(void) { return getenv("TOTK_MFX_UPSCALE")||getenv("TOTK_MFX_OUTPUT"); }
static int settings_picture(void) { return mfxup_enabled()&&mfxup_output_enabled(); }
/* The window follows the Picture choice at once (user 2026-11-17: "调整完 没任何效果" / "立刻生效"): MetalFX only has
   something to do when the window is larger than the game's 1920x1080, so on it is 2560x1440 pixels, off 1920x1080
   (frontend.m's first window), 16:9, kept inside the screen's visible area and centred where it was. Full screen stays. */
static void settings_picture_window(int on) {
 if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
 NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
 CGFloat backing=screen.backingScaleFactor>0?screen.backingScaleFactor:1,w=(on?2560:1920)/backing,h=(on?1440:1080)/backing;
 NSRect vis=screen.visibleFrame,content=[window contentRectForFrameRect:vis];
 CGFloat k=fmin(1,fmin(content.size.width/w,content.size.height/h));w=floor(w*k);h=floor(h*k);
 NSRect old=window.frame,f=[window frameRectForContentRect:NSMakeRect(0,0,w,h)];
 f.origin=NSMakePoint(NSMidX(old)-f.size.width/2,NSMidY(old)-f.size.height/2);
 f.origin.x=fmax(NSMinX(vis),fmin(f.origin.x,NSMaxX(vis)-f.size.width));
 f.origin.y=fmax(NSMinY(vis),fmin(f.origin.y,NSMaxY(vis)-f.size.height));
 [window setFrame:f display:YES];
 fprintf(stderr,"[eow] settings: window %.0fx%.0f points for %s\n",w,h,on?"1080p + MetalFX (2560x1440)":"1080p");
}
static void settings_picture_set(int on) { mfxup_set(on);mfxup_output_set(on);settings_picture_window(on); }
/* Settings live alongside controls.txt and are restored before the guest starts. */
static void settings_restore_start(void) {
 int v;
 if(settings_read_int("graphics-overlay.txt",&v)&&v<=HUD_MODE_BARE)fps_overlay_set_hud_mode(v);
 if(!settings_picture_locked()&&settings_read_int("graphics-output.txt",&v)&&(v==0||v==1))settings_picture_set(v);
}
/* What the shared panel asks of a game that this one does not have: no state reporting (gfx/nvn/totk_state_report.m),
   nothing to tell when the panel opens or closes. */
static void (*const totk_sr_settings)(int open) = NULL;

/* The DSU rows of the input page (runtime/dsu_client.h in gamepad.m): a server to read a controller's motion and buttons from. */
#include "dsu_settings_rows.h"
#include "phone_settings_rows.h"
/* The effects page: this game's picture row. */
static void settings_effect_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 NSString *picture=settings_text("画面","Picture");
 NSArray<NSString *> *pictures=@[@"1080p",settings_text("1080p + MetalFX 放大（大窗口、全屏）","1080p + MetalFX upscaling (large window, full screen)")];
 if(settings_picture_locked())[rows addObject:settings_fixed(picture,pictures[settings_picture()])];
 else [rows addObject:settings_row(picture,pictures,@[@0,@1],^int{return settings_picture();},^(int v){settings_picture_set(v);settings_save_int("graphics-output.txt",v,"picture");})];
}
/* The effects page's "Reset to defaults" (settings_panel.h resetEffects:): the picture back to the plain scaling the game
   starts with (graphics-output.txt removed). A choice the environment made (TOTK_MFX_UPSCALE, TOTK_MFX_OUTPUT) stays, as the
   Zelda games' reset leaves a row the environment decides. */
static void settings_effects_reset(void) {
 if(!settings_picture_locked()){settings_picture_set(0);runtime_setting_remove("graphics-output.txt");}
 fprintf(stderr,"[eow] settings: the effects page back to the defaults\n");
}

static NSArray<TOTKSettingRow *> *settings_rows(void) {
 NSMutableArray<TOTKSettingRow *> *rows=[NSMutableArray array];
 /* Display */
 [rows addObject:settings_row(settings_text("性能信息","Overlay"),
  @[settings_on_off(0),settings_text("极简 FPS","Bare FPS"),settings_text("FPS 与游玩时间","FPS + playtime"),settings_text("全部","All"),
    settings_text("FPS 和帧调试信息","FPS and frame debug info")],   // user 2026-11-18: no notes in brackets, in reverse, the debug one last
  @[@(HUD_MODE_OFF),@(HUD_MODE_BARE),@(HUD_MODE_MINIMAL),@(HUD_MODE_ALL),@(HUD_MODE_FULL)],
  ^int{return fps_overlay_hud_mode();},^(int v){fps_overlay_set_hud_mode(v);settings_save_int("graphics-overlay.txt",v,"overlay");[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_row(settings_text("帧率图","FPS graph"),nil,nil,
  ^int{return fpsGraphEnabled;},^(int v){fpsGraphEnabled=v;runtime_setting_save("fps-graph.txt",v?"on":"off","FPS graph");[(TOTKFpsGraph *)fpsGraphBox setEnabled:v];[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_fixed(settings_text("帧率上限","Frame rate"),settings_text("60 帧（游戏自己的节奏）","60 fps (the game's own pace)"))];
 [rows addObject:settings_fixed(settings_text("补帧（MetalFX）","Frame interpolation (MetalFX)"),settings_text("这个游戏暂不支持","Not available in this game yet"))];
 NSUInteger display=rows.count;
 settings_phone_rows(rows);   /* first on the input page: phone_settings_rows.h */
 /* Input */
 TOTKSettingRow *pad=settings_row(settings_text("手柄类型","Controller type"),@[settings_pad_auto_text(),@"Xbox",@"PlayStation",@"Switch"],
  @[@(GAMEPAD_TYPE_AUTO),@(GAMEPAD_TYPE_XBOX),@(GAMEPAD_TYPE_PLAYSTATION),@(GAMEPAD_TYPE_SWITCH)],
  ^int{return runtime_gamepad_type(NULL);},^(int v){runtime_gamepad_type_set(v);});
 pad.firstTitle=^NSString *{return settings_pad_auto_text();};[rows addObject:pad];
 [rows addObject:settings_feedback_row(0)];   /* rumble: hid_feedback.c's switch (runtime_feedback_* with 0) */
 settings_dsu_rows(rows);
 NSUInteger input=rows.count;
 /* Effects */
 settings_effect_rows(rows);
 for(NSUInteger i=0;i<rows.count;i++)rows[i].page=i<display?SETTINGS_PAGE_DISPLAY:i<input?SETTINGS_PAGE_INPUT:SETTINGS_PAGE_EFFECTS;
 return rows;
}
/* The game actions the key bindings page lists, in its order; action -1 starts a section (SettingsAction,
   SETTINGS_BIND_PANEL: shared/runtime/settings_panel.h). Named after the Switch buttons: what each does in Echoes of
   Wisdom is not all confirmed in play yet (README.md "Keys"); A confirms and B goes back in the menus. */
static const SettingsAction *settings_actions(int *count) {
 static const SettingsAction list[]={
  {-1,"移动（左摇杆）","Movement (left stick)",NULL},
  {KEYMAP_MOVE_UP,"向前","Forward",NULL},{KEYMAP_MOVE_DOWN,"向后","Back",NULL},
  {KEYMAP_MOVE_LEFT,"向左","Left",NULL},{KEYMAP_MOVE_RIGHT,"向右","Right",NULL},
  {-1,"右摇杆","Right stick",NULL},
  {KEYMAP_CAMERA_UP,"右摇杆 向上","Right stick up",NULL},{KEYMAP_CAMERA_DOWN,"右摇杆 向下","Right stick down",NULL},
  {KEYMAP_CAMERA_LEFT,"右摇杆 向左","Right stick left",NULL},{KEYMAP_CAMERA_RIGHT,"右摇杆 向右","Right stick right",NULL},
  {-1,"按键","Buttons",NULL},
  {KEYMAP_A,"A 键（确认）","A button (confirm)","A"},
  {KEYMAP_B,"B 键（返回）","B button (back)","B"},
  {KEYMAP_X,"X 键","X button","X"},
  {KEYMAP_Y,"Y 键","Y button","Y"},
  {KEYMAP_L,"L 键","L button","L"},
  {KEYMAP_R,"R 键","R button","R"},
  {KEYMAP_ZL,"ZL 键","ZL button","ZL"},
  {KEYMAP_ZR,"ZR 键","ZR button","ZR"},
  {KEYMAP_LSTICK,"按下左摇杆","Left stick press","L3"},
  {KEYMAP_RSTICK,"按下右摇杆","Right stick press","R3"},
  {KEYMAP_PLUS,"+ 键","+ button","+"},
  {KEYMAP_MINUS,"− 键","− button","−"},
  {-1,"十字键","D-pad",NULL},
  {KEYMAP_DUP,"十字键 上","D-pad up","↑"},{KEYMAP_DDOWN,"十字键 下","D-pad down","↓"},
  {KEYMAP_DLEFT,"十字键 左","D-pad left","←"},{KEYMAP_DRIGHT,"十字键 右","D-pad right","→"},
  {-1,"设置和截图","Settings & screenshots",NULL},
  {SETTINGS_BIND_PANEL,"打开 / 关闭设置面板","Open / close this panel",NULL},
  {KEYMAP_SCREENSHOT,"截图","Screenshot",NULL}};
 *count=(int)(sizeof list/sizeof *list);
 return list;
}
#elif SETTINGS_GAME_PART == 2
/* Diagnostics (TOTK_INPUT_FILE "panelshot <page> <path>", runtime/input.c): the panel open on page 0 display, 1 input, 2 the
   keyboard and mouse drawing, 3 the controller drawing, drawn into a PNG (window screenshots do not show AppKit views to a
   script). */
void runtime_settings_shot(int page,const char *path){
 NSString *file=@(path);
 dispatch_async(dispatch_get_main_queue(), ^{
  g_settings_bindings_list=NO;
  if(page>=2){g_settings_bindings_device=page-2;g_settings_page=SETTINGS_PAGE_BINDINGS;}else g_settings_page=page?SETTINGS_PAGE_INPUT:SETTINGS_PAGE_DISPLAY;
  if(settingsOpen)settings_rebuild();else settings_show(1);
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(0.5*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
   TOTKSettingsPanel *panel=settingsPanel;if(!panel){fprintf(stderr,"[totk] panelshot: no panel\n");return;}
   [panel refresh];[panel displayIfNeeded];
   NSBitmapImageRep *rep=[panel bitmapImageRepForCachingDisplayInRect:panel.bounds];[panel cacheDisplayInRect:panel.bounds toBitmapImageRep:rep];
   BOOL ok=[[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES];
   fprintf(stderr,"[totk] panelshot: page %d %s %s\n",page,file.UTF8String,ok?"written":"FAILED");});
 });
}
#endif
#else
#if defined(GAME_ACNH)
/* Animal Crossing's part of the settings panel (shared/runtime/settings_panel.h reads it, SETTINGS_GAME_PART 1 and 2). Until
   2026-11-17 this game had its own reduced copy of games/totk's panel (PR #1305: the Zelda panel for Animal Crossing,
   leaving out what this game cannot use); it now has the Zelda games' panel and pages, as far as this game supports them:
   Display
     overlay              all / FPS full information / FPS + playtime / off   fps_overlay_set_hud_mode (shared fps_overlay.c),
                                                                             graphics-overlay.txt
     FPS graph            switch                         fps-graph.txt
     frame rate           30 / 60 / 120 fps, next launch  3.0.1 (60) and 3.0.3 (60, 120) with prepared SpeedFix data: code and
                                                         parameter corrections must be loaded together, so changing modes
                                                         requires a restart. 120 is offered only with a 120 Hz screen
                                                         connected (frame_rate.c display_holds; runtime_display_max_hz): on a
                                                         60 Hz screen the game played at half speed, and a saved 120 starts
                                                         at 60 there. Builds without that data (including 1.2.1) keep 30 fps.
     frame interpolation  not available, greyed out      MetalFX frame interpolation (gfx/nvn/totk_mfx.m) needs the game's
                                                         scene, depth, camera and UI passes; its hooks know Tears of the
                                                         Kingdom's, and in Animal Crossing every frame lacks all four (test
                                                         run 2026-10-29: 0 frames made in 2,100), so 30+30 would only pace
                                                         the game, not add frames. Left out until it has hooks for this game.
     game language        follow the Mac / 14 languages  language.txt, read at the next launch (runtime/services.c
                                                         runtime_desired_language); TOTK_LANG decides first
     分辨率（下次启动生效） 720p … 4K (3.0.3)             the game's own resolution table, graphics-resolution.txt
     自适应窗口分辨率      switch (3.0.3)                 as the Zelda games': the camera takes the window's shape and
                                                         the game's canvas follows the window's size (below);
                                                         graphics-window-res.txt; TOTK_ASPECT first
     画面比例              16:9 / 16:10 / 21:9 / 32:9     the camera and the window take it; graphics-aspect.txt
   The window opens at 1920x1080 pixels (frontend.m).
   Input
     controller type      auto / Xbox / PlayStation / Switch   runtime_gamepad_type_set (gamepad.m), controller-type.txt
     rumble               switch                         runtime_feedback_choose (hid_feedback.c), rumble.txt
     DSU                  switch, server, slot, status   the shared DSU rows (dsu_settings_rows.h, gamepad.m dsu_client.h)
   Effects
     picture              1080p / 1080p + MetalFX        the game draws 1920x1080; MetalFX can upscale that picture to a
                          upscaling                      larger window or full screen instead of the plain scaling
                                                         (flags mfx_upscale + mfx_output, gfx/nvn/totk_mfx_up.m),
                                                         graphics-output.txt; TOTK_MFX_UPSCALE / TOTK_MFX_OUTPUT decide first.
                                                         Reset to defaults: plain scaling again (the file removed).
   Key bindings, with the screenshot row (P, or the touchpad held 3 s); 性能排行榜 and 截图分享 (both off by default).
   The User page (SETTINGS_HAS_USERS, shared/runtime/users.h): each local user gets a save folder of its own
   (runtime/fs_host.c names it after the user's id), so a second user starts a second island; a console shares one
   island between its users instead. The page is the Zelda games': the user this run opened with, the user the next
   launch gets (a popup) and 添加用户….
   着色器贡献 (since 2026-12-10, as Mario Kart 8 Deluxe's; user 2026-12-09: "必须和 塞尔达 统一"): the shaders and
   pipelines the game meets that the app's shader list (games/acnh/assets/shader_list.tsv) lacks go to the contribution
   file, and the page's switch sends them to the shader inbox (totk_contrib_upload.h, GAME_INBOX_ID "acnh"); the launcher
   asks no question, so nothing is sent until the switch is on.
   Left out: VR, rumble strength, gyro aiming and mouse sensitivity (no such settings here). */
#if SETTINGS_GAME_PART == 1
#define SETTINGS_HAS_EFFECTS 1
#define SETTINGS_HAS_BOARD 1
#define SETTINGS_HAS_SHOTS 1
#define SETTINGS_HAS_USERS 1
/* Opaque (games/totk: 0.9): Animal Crossing's bright screens, and its own letter keyboard in the name entry, showed through
   the key bindings drawing and read as keys out of place (reported in play, PR #1305). */
#define SETTINGS_PANEL_ALPHA 1.0
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_up.h"   /* mfxup_*: MetalFX upscaling of the picture */
#include "users.h"   /* the local users (runtime/account.c): the User page's rows */

void dm_gfx_set_flag(const char *name, int value);

/* The picture: 1 MetalFX upscales it (both stages: the game's upscale and the window's output), 0 plain scaling. */
static int settings_picture_locked(void) { return getenv("TOTK_MFX_UPSCALE")||getenv("TOTK_MFX_OUTPUT"); }
static int settings_picture(void) { return mfxup_enabled()&&mfxup_output_enabled(); }
/* The window follows the Picture choice at once (user 2026-11-17: "调整完 没任何效果" / "立刻生效"): MetalFX only has
   something to do when the window is larger than the game's 1920x1080, so on it is 2560x1440 pixels, off 1920x1080
   (frontend.m's first window), 16:9, kept inside the screen's visible area and centred where it was. Full screen stays. */
static void settings_picture_window(int on) {
 if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
 NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen)return;
 CGFloat backing=screen.backingScaleFactor>0?screen.backingScaleFactor:1,w=(on?2560:1920)/backing,h=(on?1440:1080)/backing;
 NSRect vis=screen.visibleFrame,content=[window contentRectForFrameRect:vis];
 CGFloat k=fmin(1,fmin(content.size.width/w,content.size.height/h));w=floor(w*k);h=floor(h*k);
 NSRect old=window.frame,f=[window frameRectForContentRect:NSMakeRect(0,0,w,h)];
 f.origin=NSMakePoint(NSMidX(old)-f.size.width/2,NSMidY(old)-f.size.height/2);
 f.origin.x=fmax(NSMinX(vis),fmin(f.origin.x,NSMaxX(vis)-f.size.width));
 f.origin.y=fmax(NSMinY(vis),fmin(f.origin.y,NSMaxY(vis)-f.size.height));
 [window setFrame:f display:YES];
 fprintf(stderr,"[acnh] settings: window %.0fx%.0f points for %s\n",w,h,on?"1080p + MetalFX (2560x1440)":"1080p");
}
static void settings_picture_set(int on) { mfxup_set(on);mfxup_output_set(on);settings_picture_window(on); }
static void settings_aspect_restore(void);   /* 画面比例, below */
static void settings_window_res_start(void);   /* 自适应窗口分辨率 on at the start, below */
/* Settings live alongside controls.txt and are restored before the guest starts. */
static void settings_restore_start(void) {
 /* The shader contribution (totk_contrib_upload.h): this game asks no question at start (its launcher is a plain C
    program); the settings panel's switch decides, and when it is on the rows go in the background while playing. */
 totk_inbox_start(totk_inbox_claim(totk_contrib_path()),@"mac");   /* this game's file only: claimed before the game writes to it */
 int v;
 if(settings_read_int("graphics-overlay.txt",&v)&&v<=HUD_MODE_BARE)fps_overlay_set_hud_mode(v);
 if(!settings_picture_locked()&&settings_read_int("graphics-output.txt",&v)&&(v==0||v==1))settings_picture_set(v);
 char word[16];   /* 自适应窗口分辨率: asked now, taken when the aspect stubs go in (aspect_patch.h aspect_install) */
 if(!getenv("TOTK_ASPECT")&&runtime_setting_word("graphics-window-res.txt",word,sizeof word)&&!strncmp(word,"on",2)){runtime_aspect_fit(1);settings_window_res_start();}
 else settings_aspect_restore();
}
/* 自适应窗口分辨率 (user 2026-12-09: "想塞尔达 一样 添加 自适应分辨率", then "自适应 为什么 是拉伸？？？" and "做 记住 要一致"):
   as Tears of the Kingdom's (games/totk/runtime/settings_game.h), every part of it. On, the picture takes the window's
   shape and size: the camera sees the window's width / height (aspect_patch.h runtime_aspect_fit), so no bars, and the
   game's canvas is the 16:9 size that covers the window's pixels both ways (no axis upscaled; a multiple of 32x18), at
   most the framebuffers this start made (game_patches.c: with the switch on at the start they cover the screen), so the
   picture is never stretched. MetalFX is off. Resolution, Aspect ratio and Picture are greyed. A resize applies once the
   window has stayed put for half a second. The canvas changes while the game runs through the game's own per-frame pick
   (game_patches.c runtime_acnh_canvas_set: the Switch's handheld 720p in the same buffers works the same way). Off: the
   Resolution row's size, the saved aspect ratio and the saved Picture again. graphics-window-res.txt keeps on / off; the
   framebuffers cover the screen from the next start after turning it on. 3.0.3 only; TOTK_ASPECT decides first. */
static int settingsWindowRes;
static unsigned settingsWindowResGen;
/* The canvas for a window of pw x ph pixels: 16:9 and a multiple of 32 x 18, as large as the window both ways once the
   present has widened or narrowed it to the window's shape, at most the framebuffers. 0 below 640x360 or before the
   table copy is in (Zelda's settings_window_res_fit). */
static int settings_window_res_fit(double pw,double ph,unsigned *w,unsigned *h){
 unsigned mw=0,mh=0;if(!runtime_acnh_canvas_max(&mw,&mh)||!mw||!mh||!(pw>=1)||!(ph>=1))return 0;
 double fh=fmin(fmax(ph,pw*9.0/16),fmin((double)mh,mw*9.0/16));
 unsigned u=(unsigned)floor(fh/18+1e-3);if(u<20)return 0;
 *w=u*32;*h=u*18;return 1;
}
/* The window's pixels: the drawable (front_sync_drawable), or the content view at the backing scale before it has one. */
static CGSize settings_window_px(void){
 if(metalLayer&&metalLayer.drawableSize.width>0)return metalLayer.drawableSize;
 NSView *v=window.contentView;CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1;
 return v?CGSizeMake(round(v.bounds.size.width*s),round(v.bounds.size.height*s)):CGSizeZero;
}
static void settings_window_res_apply(void){
 if(!settingsWindowRes||!window)return;
 CGSize px=settings_window_px();unsigned w,h;
 if(!settings_window_res_fit(px.width,px.height,&w,&h))return;
 if(!settings_picture_locked()&&settings_picture()){mfxup_set(0);mfxup_output_set(0);}   /* MetalFX off, the saved pick kept */
 runtime_aspect_changed(runtime_aspect_now());   /* the cameras again once the window rests (game_patches.c) */
 if(runtime_output_size_current()==((uint64_t)h<<32|w))return;
 if(runtime_acnh_canvas_set(w,h,0))fprintf(stderr,"[acnh] settings: 自适应窗口分辨率, canvas %ux%u for the window %.0fx%.0f\n",w,h,px.width,px.height);
}
/* frontend.m front_sync_drawable: the window's pixels changed. */
static void settings_window_res_view(void){
 if(!settingsWindowRes)return;
 unsigned g=++settingsWindowResGen;
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,500*NSEC_PER_MSEC),dispatch_get_main_queue(),^{if(g==settingsWindowResGen)settings_window_res_apply();});
}
/* On at the start: the canvas once the table copy is in (main's patches come after this panel's restore). */
static void settings_window_res_start(void){
 settingsWindowRes=1;__block int tries=0;
 [NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer){
  unsigned mw,mh;if(runtime_acnh_canvas_max(&mw,&mh)&&window){settings_window_res_apply();[timer invalidate];}
  else if(++tries>240)[timer invalidate];   /* 2 minutes: this version cannot change its canvas */
 }] forMode:NSRunLoopCommonModes];
}
static void settings_window_res_set(int on){
 settingsWindowRes=on!=0;runtime_aspect_fit(on);
 runtime_setting_save("graphics-window-res.txt",on?"on":"off","自适应窗口分辨率");
 if(on){settings_window_res_apply();return;}
 settings_aspect_restore();   /* the saved 画面比例 */
 runtime_acnh_canvas_reset();   /* the Resolution row's size */
 int v;if(!settings_picture_locked()&&settings_read_int("graphics-output.txt",&v)&&(v==0||v==1)){mfxup_set(v);mfxup_output_set(v);}
}
static TOTKSettingRow *settings_window_res_row(void) {
 NSString *t=settings_text("自适应窗口分辨率","Resolution follows the window");
#if ACNH_VERSION_RAW == 2228224
 if(getenv("TOTK_ASPECT"))return settings_fixed(t,[NSString stringWithFormat:@(TOTK_UI("由 TOTK_ASPECT 设置（%s）","Set by TOTK_ASPECT (%s)")),getenv("TOTK_ASPECT")]);
 return settings_row(t,nil,nil,^int{char word[16];return runtime_setting_word("graphics-window-res.txt",word,sizeof word)&&!strncmp(word,"on",2);},
  ^(int v){settings_window_res_set(v);});
#else
 return settings_fixed(t,settings_text("这个版本暂不支持（需要 3.0.3）","Not available in this version (needs 3.0.3)"));
#endif
}
/* 画面比例 (user 2026-12-09: "其他 分辨率 设置 也加上", Tears of the Kingdom's row): 16:9, 16:10, 21:9, 32:9; the camera
   takes the ratio (aspect_patch.h) and the window that shape (frontend.m runtime_front_resize_aspect), at once.
   graphics-aspect.txt keeps it; at the start it is put back once the aspect stubs are in (they go in with main, after this
   panel's restore), unless 自适应窗口分辨率 or TOTK_ASPECT decides. Greyed out while 自适应窗口分辨率 is on. */
static const float settings_aspects[]={16.0f/9,16.0f/10,21.0f/9,32.0f/9};
enum { SETTINGS_ASPECTS = sizeof settings_aspects / sizeof *settings_aspects };
static int settings_window_res_on(void) { char word[16];return runtime_setting_word("graphics-window-res.txt",word,sizeof word)&&!strncmp(word,"on",2); }
static void settings_aspect_restore(void) {
 char word[32];if(getenv("TOTK_ASPECT")||!runtime_setting_word("graphics-aspect.txt",word,sizeof word))return;
 char *end;float r=strtof(word,&end);if(end==word||!isfinite(r)||r<0.5f||r>8)return;
 __block int tries=0;
 [NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer){
  if(runtime_aspect_ratio()>0){if(runtime_aspect_set_ratio(r))runtime_front_resize_aspect(r);[timer invalidate];}
  else if(++tries>240)[timer invalidate];   /* 2 minutes: this version has no aspect sites */
 }] forMode:NSRunLoopCommonModes];
}
static TOTKSettingRow *settings_aspect_row(void) {
 NSString *t=settings_text("画面比例","Aspect ratio");
#if ACNH_VERSION_RAW == 2228224
 if(getenv("TOTK_ASPECT"))return settings_fixed(t,[NSString stringWithFormat:@(TOTK_UI("由 TOTK_ASPECT 设置（%s）","Set by TOTK_ASPECT (%s)")),getenv("TOTK_ASPECT")]);
 NSMutableArray<NSString *> *choices=[NSMutableArray array];NSMutableArray<NSNumber *> *values=[NSMutableArray array];
 for(int i=0;i<SETTINGS_ASPECTS;i++){[choices addObject:settings_ratio_text(settings_aspects[i])];[values addObject:@(i)];}
 TOTKSettingRow *row=settings_row(t,choices,values,^int{
   float now=runtime_aspect_ratio();for(int i=0;i<SETTINGS_ASPECTS;i++)if(now>0&&fabsf(now/settings_aspects[i]-1)<0.01f)return i;return -1;},
  ^(int v){float r=settings_aspects[v];if(runtime_aspect_set_ratio(r)){runtime_front_resize_aspect(r);
   char word[32];snprintf(word,sizeof word,"%.8g",r);runtime_setting_save("graphics-aspect.txt",word,"aspect ratio");}});
 row.enabled=^BOOL{return !settings_window_res_on();};   /* 自适应窗口分辨率 on: the window's shape */
 return row;
#else
 return settings_fixed(t,settings_text("这个版本暂不支持（需要 3.0.3）","Not available in this version (needs 3.0.3)"));
#endif
}
/* 分辨率 (the same request): the size the game draws at, one entry of its own resolution table (game_patches.c
   acnh_resolution_install: framebuffer, layouts and 3D at that size). Set when the game starts, so a pick takes effect
   from the next launch; graphics-resolution.txt keeps the entry, ACNH_RESOLUTION decides first. */
static const struct { int entry; const char *name; } settings_resolutions[]={{1,"720p"},{2,"900p"},{3,"1080p"},{4,"2K（2560×1440）"},{5,"4K（3840×2160）"}};
enum { SETTINGS_RESOLUTIONS = sizeof settings_resolutions / sizeof *settings_resolutions };
static TOTKSettingRow *settings_resolution_row(void) {
 NSString *t=settings_text("分辨率（下次启动生效）","Resolution (from the next launch)");
#if ACNH_VERSION_RAW == 2228224
 if(getenv("ACNH_RESOLUTION"))return settings_fixed(t,[NSString stringWithFormat:@(TOTK_UI("由 ACNH_RESOLUTION 设置（%s）","Set by ACNH_RESOLUTION (%s)")),getenv("ACNH_RESOLUTION")]);
 NSMutableArray<NSString *> *choices=[NSMutableArray array];NSMutableArray<NSNumber *> *values=[NSMutableArray array];
 for(int i=0;i<SETTINGS_RESOLUTIONS;i++){[choices addObject:@(settings_resolutions[i].name)];[values addObject:@(settings_resolutions[i].entry)];}
 TOTKSettingRow *row=settings_row(t,choices,values,^int{int v;return settings_read_int("graphics-resolution.txt",&v)&&v>=1&&v<=5?v:runtime_acnh_resolution();},
  ^(int v){settings_save_int("graphics-resolution.txt",v,"resolution");
   fprintf(stderr,"[acnh] settings: resolution entry %d from the next launch (now %d)\n",v,runtime_acnh_resolution());});
 row.enabled=^BOOL{return !settings_window_res_on();};   /* 自适应窗口分辨率 on: the window's size */
 return row;
#else
 return settings_fixed(t,@"1080p");
#endif
}
/* What the shared panel asks of a game that this one does not have: no state reporting (gfx/nvn/totk_state_report.m),
   nothing to tell when the panel opens or closes. */
static void (*const totk_sr_settings)(int open) = NULL;

/* The game's languages (nn::settings language codes; Animal Crossing has no Portuguese), in their own names. Value 0
   follows the Mac (TOTK_LOCALE / the Mac's language, runtime/services.c). */
static const char *const settings_languages[][2]={{"auto",NULL},{"ja","日本語"},{"en-US","English (US)"},{"en-GB","English (UK)"},
 {"fr","Français"},{"fr-CA","Français (Canada)"},{"de","Deutsch"},{"it","Italiano"},{"es","Español (España)"},
 {"es-419","Español (Latinoamérica)"},{"nl","Nederlands"},{"ru","Русский"},{"ko","한국어"},{"zh-Hans","简体中文"},{"zh-Hant","繁體中文"}};
enum { SETTINGS_LANGUAGES = sizeof settings_languages / sizeof *settings_languages };
static int settings_language(void) {
 char word[32];if(!runtime_setting_word("language.txt",word,sizeof word))return 0;
 word[strcspn(word," \t\r\n")]=0;
 for(int i=1;i<SETTINGS_LANGUAGES;i++)if(!strcmp(word,settings_languages[i][0]))return i;
 return 0;
}
static TOTKSettingRow *settings_language_row(void) {
 NSString *t=settings_text("游戏语言（下次启动生效）","Game language (from the next launch)");
 if(getenv("TOTK_LANG"))return settings_fixed(t,[NSString stringWithFormat:@(TOTK_UI("由 TOTK_LANG 设置（%s）","Set by TOTK_LANG (%s)")),getenv("TOTK_LANG")]);
 NSMutableArray<NSString *> *choices=[NSMutableArray array];NSMutableArray<NSNumber *> *values=[NSMutableArray array];
 for(int i=0;i<SETTINGS_LANGUAGES;i++){[choices addObject:i?@(settings_languages[i][1]):settings_text("跟随 Mac","Follow the Mac")];[values addObject:@(i)];}
 return settings_row(t,choices,values,^int{return settings_language();},^(int v){
  if(v<=0)runtime_setting_remove("language.txt");else runtime_setting_save("language.txt",settings_languages[v][0],"game language");
  fprintf(stderr,"[totk] settings: game language %s from the next launch\n",settings_languages[v>0?v:0][0]);});
}

/* The DSU rows of the input page (runtime/dsu_client.h in gamepad.m): a server to read a controller's motion and buttons from. */
#include "dsu_settings_rows.h"
#include "phone_settings_rows.h"
/* The effects page (2026-11-17: as the Zelda games): this game's picture row, moved from Display. */
static void settings_effect_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 NSString *picture=settings_text("画面","Picture");
 NSArray<NSString *> *pictures=@[@"1080p",settings_text("1080p + MetalFX 放大（大窗口、全屏）","1080p + MetalFX upscaling (large window, full screen)")];
 if(settings_picture_locked())[rows addObject:settings_fixed(picture,pictures[settings_picture()])];
 else {TOTKSettingRow *row=settings_row(picture,pictures,@[@0,@1],^int{return settings_picture();},^(int v){settings_picture_set(v);settings_save_int("graphics-output.txt",v,"picture");});
  row.enabled=^BOOL{return !settings_window_res_on();};   /* 自适应窗口分辨率 on: MetalFX off, the window's size */
  [rows addObject:row];}
}
/* The effects page's "Reset to defaults" (settings_panel.h resetEffects:): the picture back to the plain scaling the game
   starts with (graphics-output.txt removed). A choice the environment made (TOTK_MFX_UPSCALE, TOTK_MFX_OUTPUT) stays, as the
   Zelda games' reset leaves a row the environment decides. */
static void settings_effects_reset(void) {
 if(!settings_picture_locked()){settings_picture_set(0);runtime_setting_remove("graphics-output.txt");}
 fprintf(stderr,"[acnh] settings: the effects page back to the defaults\n");
}

static NSArray<TOTKSettingRow *> *settings_rows(void) {
 NSMutableArray<TOTKSettingRow *> *rows=[NSMutableArray array];
 /* Display */
 [rows addObject:settings_row(settings_text("性能信息","Overlay"),
  @[settings_on_off(0),settings_text("极简 FPS","Bare FPS"),settings_text("FPS 与游玩时间","FPS + playtime"),settings_text("全部","All"),
    settings_text("FPS 和帧调试信息","FPS and frame debug info")],   // user 2026-11-18: no notes in brackets, in reverse, the debug one last
  @[@(HUD_MODE_OFF),@(HUD_MODE_BARE),@(HUD_MODE_MINIMAL),@(HUD_MODE_ALL),@(HUD_MODE_FULL)],
  ^int{return fps_overlay_hud_mode();},^(int v){fps_overlay_set_hud_mode(v);settings_save_int("graphics-overlay.txt",v,"overlay");[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_row(settings_text("帧率图","FPS graph"),nil,nil,
  ^int{return fpsGraphEnabled;},^(int v){fpsGraphEnabled=v;runtime_setting_save("fps-graph.txt",v?"on":"off","FPS graph");[(TOTKFpsGraph *)fpsGraphBox setEnabled:v];[(TOTKHudBox *)hudBox refresh];})];
 if(runtime_frame_rate_available()&&!runtime_frame_rate_locked()) {
  NSMutableArray<NSString *> *rateNames=[NSMutableArray arrayWithObject:settings_text("30 帧","30 fps")];NSMutableArray<NSNumber *> *rateValues=[NSMutableArray arrayWithObject:@30];
  if(runtime_frame_rate_offers(60)){[rateNames addObject:settings_text("60 帧（实验性）","60 fps (experimental)")];[rateValues addObject:@60];}
  /* 120 is offered only with a 120 Hz screen connected (frame_rate.c display_holds): below a steady 120 the game slows down. */
  if(runtime_frame_rate_offers(120)){[rateNames addObject:settings_text("120 帧（实验性）","120 fps (experimental)")];[rateValues addObject:@120];}
  [rows addObject:settings_row(settings_text("帧率上限","Frame rate"),rateNames,rateValues,
   ^int{return runtime_frame_rate_choice();},^(int v){runtime_frame_rate_choose(v);})];
  /* The rate's speed corrections and data go into the game as it starts (frame_rate.c), so a new choice needs a restart:
     this row says which rate runs and restarts the game on request (user 2026-11-17: "立刻生效"). The app launcher
     (scripts/acnh_app_launcher.c) starts the game again when it finds restart-requested.txt after the game closed. */
  extern void runtime_front_request_close(void);   /* frontend.m: the window closes as its close button does */
  TOTKSettingRow *restart=[TOTKSettingRow new];restart.title=settings_text("帧率生效","Frame rate in use");
  restart.text=^NSString *{int now=runtime_frame_rate_active(),want=runtime_frame_rate_choice();
   return now==want?[NSString stringWithFormat:@(TOTK_UI("现在 %d 帧","%d fps now")),now]:
    [NSString stringWithFormat:@(TOTK_UI("现在 %d 帧 · 重启后 %d 帧（上次存档后的进度会丢失）","%d fps now · %d fps after a restart (progress since the last save is lost)")),now,want];};
  restart.buttonTitle=settings_text("立即重启","Restart now");
  restart.buttonAction=^{
   if(runtime_frame_rate_active()==runtime_frame_rate_choice()){settings_footer_note(settings_text("已经是这个帧率","Already at this frame rate"),NO);return;}
   runtime_setting_save("restart-requested.txt","frame rate","restart");
   fprintf(stderr,"[acnh-fps] restart requested for %d FPS\n",runtime_frame_rate_choice());
   mng_close_because("the settings page's restart (the frame rate)");runtime_front_request_close();};
  [rows addObject:restart];
 } else {
  [rows addObject:settings_fixed(settings_text("帧率上限","Frame rate"),
   runtime_frame_rate_active()==120?settings_text("120 帧（启动配置）","120 fps (launch setting)"):runtime_frame_rate_active()==60?settings_text("60 帧（启动配置）","60 fps (launch setting)"):settings_text("30 帧","30 fps"))];
 }
 [rows addObject:settings_resolution_row()];
 [rows addObject:settings_window_res_row()];
 [rows addObject:settings_aspect_row()];
 [rows addObject:settings_fixed(settings_text("补帧（MetalFX）","Frame interpolation (MetalFX)"),settings_text("这个游戏暂不支持","Not available in this game yet"))];
 [rows addObject:settings_language_row()];
 NSUInteger display=rows.count;
 settings_phone_rows(rows);   /* first on the input page: phone_settings_rows.h */
 /* Input */
 TOTKSettingRow *pad=settings_row(settings_text("手柄类型","Controller type"),@[settings_pad_auto_text(),@"Xbox",@"PlayStation",@"Switch"],
  @[@(GAMEPAD_TYPE_AUTO),@(GAMEPAD_TYPE_XBOX),@(GAMEPAD_TYPE_PLAYSTATION),@(GAMEPAD_TYPE_SWITCH)],
  ^int{return runtime_gamepad_type(NULL);},^(int v){runtime_gamepad_type_set(v);});
 pad.firstTitle=^NSString *{return settings_pad_auto_text();};[rows addObject:pad];
 [rows addObject:settings_feedback_row(0)];   /* rumble: hid_feedback.c's switch (runtime_feedback_* with 0) */
 settings_dsu_rows(rows);
 NSUInteger input=rows.count;
 /* User (runtime/users.h, as the Zelda games): the user this run opened with, and the one the next launch gets — the
    save folder is named after the user's id, so another user plays on their own island. A running game keeps its user. */
 RuntimeUser usersAll[RUNTIME_USERS_MAX],usersMe,usersNext;
 int usersCount=runtime_users_get(usersAll,RUNTIME_USERS_MAX);
 int usersMeOk=!runtime_users_active(&usersMe);runtime_users_next(&usersNext);
 NSMutableArray<NSString *> *userNames=[NSMutableArray array];NSMutableArray<NSNumber *> *userIndex=[NSMutableArray array];
 int userPicked=0;
 for(int i=0;i<usersCount;i++){
  [userNames addObject:@(usersAll[i].name)];[userIndex addObject:@(i)];
  if(usersAll[i].lo==usersNext.lo&&usersAll[i].hi==usersNext.hi)userPicked=i;
 }
 [rows addObject:settings_fixed(settings_text("本次运行的用户","User this run"),usersMeOk?@(usersMe.name):settings_text("（无）","(none)"))];
 [rows addObject:settings_row(settings_text("用户（下次启动生效）","User (from the next launch)"),userNames,userIndex,
  ^int{return userPicked;},^(int v){runtime_users_choose(v);
   /* the list's order does not change, but the pick does: the row is made again with the new one in force */
   dispatch_async(dispatch_get_main_queue(),^{settings_rebuild();});})];
 NSUInteger users=rows.count;
 /* Effects */
 settings_effect_rows(rows);
 for(NSUInteger i=0;i<rows.count;i++)rows[i].page=i<display?SETTINGS_PAGE_DISPLAY:i<input?SETTINGS_PAGE_INPUT:i<users?SETTINGS_PAGE_USERS:SETTINGS_PAGE_EFFECTS;
 return rows;
}
/* The game actions the key bindings page lists, in its order; action -1 starts a section (SettingsAction,
   SETTINGS_BIND_PANEL: shared/runtime/settings_panel.h). */
static const SettingsAction *settings_actions(int *count) {
 static const SettingsAction list[]={
  {-1,"移动","Movement",NULL},
  {KEYMAP_MOVE_UP,"向前","Forward",NULL},{KEYMAP_MOVE_DOWN,"向后","Back",NULL},
  {KEYMAP_MOVE_LEFT,"向左","Left",NULL},{KEYMAP_MOVE_RIGHT,"向右","Right",NULL},
  {-1,"视角","Camera",NULL},
  {KEYMAP_CAMERA_UP,"视角向上","Camera up",NULL},{KEYMAP_CAMERA_DOWN,"视角向下","Camera down",NULL},
  {KEYMAP_CAMERA_LEFT,"视角向左","Camera left",NULL},{KEYMAP_CAMERA_RIGHT,"视角向右","Camera right",NULL},
  {-1,"动作","Actions",NULL},
  {KEYMAP_A,"交谈 / 使用工具 / 确认","Talk / Use tool / Confirm","A"},
  {KEYMAP_B,"取消 / 跑步（按住）","Cancel / Run (hold)","B"},
  {KEYMAP_X,"口袋","Pockets","X"},
  {KEYMAP_Y,"捡起","Pick up","Y"},
  {KEYMAP_L,"L 键","L button","L"},
  {KEYMAP_R,"R 键","R button","R"},
  {KEYMAP_LSTICK,"按下左摇杆","Left stick press","L3"},
  {KEYMAP_RSTICK,"按下右摇杆","Right stick press","R3"},
  {-1,"菜单","Menus",NULL},
  {KEYMAP_ZL,"狸端（NookPhone）","NookPhone","ZL"},
  {KEYMAP_ZR,"表情","Reactions","ZR"},
  {KEYMAP_PLUS,"+ 键","+ button","+"},
  {KEYMAP_MINUS,"− 键","− button","−"},
  {-1,"工具（十字键）","Tools (d-pad)",NULL},
  {KEYMAP_DUP,"工具环","Tool ring","↑"},{KEYMAP_DDOWN,"收起工具","Put the tool away","↓"},
  {KEYMAP_DLEFT,"十字键 左","D-pad left","←"},{KEYMAP_DRIGHT,"十字键 右","D-pad right","→"},
  {-1,"设置和截图","Settings & screenshots",NULL},
  {SETTINGS_BIND_PANEL,"打开 / 关闭设置面板","Open / close this panel",NULL},
  {KEYMAP_SCREENSHOT,"截图","Screenshot",NULL}};
 *count=(int)(sizeof list/sizeof *list);
 return list;
}
#elif SETTINGS_GAME_PART == 2
/* Diagnostics (TOTK_INPUT_FILE "panelshot <page> <path>", runtime/input.c): the panel open on page 0 display, 1 input, 2 the
   keyboard and mouse drawing, 3 the controller drawing, drawn into a PNG (window screenshots do not show AppKit views to a
   script). */
void runtime_settings_shot(int page,const char *path){
 NSString *file=@(path);
 dispatch_async(dispatch_get_main_queue(), ^{
  g_settings_bindings_list=NO;
  if(page>=2){g_settings_bindings_device=page-2;g_settings_page=SETTINGS_PAGE_BINDINGS;}else g_settings_page=page?SETTINGS_PAGE_INPUT:SETTINGS_PAGE_DISPLAY;
  if(settingsOpen)settings_rebuild();else settings_show(1);
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(0.5*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
   TOTKSettingsPanel *panel=settingsPanel;if(!panel){fprintf(stderr,"[totk] panelshot: no panel\n");return;}
   [panel refresh];[panel displayIfNeeded];
   NSBitmapImageRep *rep=[panel bitmapImageRepForCachingDisplayInRect:panel.bounds];[panel cacheDisplayInRect:panel.bounds toBitmapImageRep:rep];
   BOOL ok=[[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES];
   fprintf(stderr,"[totk] panelshot: page %d %s %s\n",page,file.UTF8String,ok?"written":"FAILED");});
 });
}
#endif
#else
/* Super Mario Odyssey's part of the settings panel (shared/runtime/settings_panel.h reads it, SETTINGS_GAME_PART 1 and 2),
   adapted from the complete TOTK/BOTW panel at d3389b0 and its later revisions. Its pages (2026-11-17: as the Zelda games',
   with the modules they share in shared/runtime) are Display, Input (with the DSU rows), User, Effects, Key bindings (with
   the screenshot), 着色器贡献, 性能排行榜 and 截图分享; the VR page is the Zelda games' own.
     Effects   anti-aliasing, sharpen (CAS), upscaler, texture filtering (graphics.txt, odyssey_gfx.h) and edge smoothing
               (MetalFX temporal, graphics-taa.txt), moved from Display; "Reset to defaults" (settings_effects_reset)
               sets them back to the game's own, a choice the environment made (ODYSSEY_AA ..., TOTK_TAA) staying.
     User      the user this run opened with and the next launch's (runtime/account.c, shared): each has its own save
               area; the profile's account.uid from before the users is the user "Local", whose saves are the ones
               the game used until now.
   Odyssey keeps its 60 Hz game logic and offers its supported 60+60 interpolation, verified scene resolution caps,
   independent drawable resolution, picture filters and camera aspect ratios. Controller bow triggers are omitted
   because this game has no corresponding bow-state reader. Each setting uses its production runtime implementation. */
#if SETTINGS_GAME_PART == 1
/* Its pages besides Display, Input, Key bindings and 着色器贡献 (no VR, no anti-aliasing quality rows). */
#define SETTINGS_HAS_USERS 1
#define SETTINGS_HAS_EFFECTS 1
#define SETTINGS_HAS_BOARD 1
#define SETTINGS_HAS_SHOTS 1
#include "users.h"           /* the local users (runtime/account.c): the User page */
#include "../third_party/d2r_gfx/gfx/nvn/odyssey_graphics.h"
#include "aspect_math.h"     /* aspect_near, ASPECT_GAME */

void dm_gfx_set_flag(const char *name, int value);
/* Odyssey's logic runs at 60 Hz; interpolation adds pictures without changing that clock. */
static NSTimer *settingsRestoreTimer;
static float settingsPendingAspect;
static void settings_save_frame(void) { dm_gfx_opt_set(GX_FRAME, mfx_requested() != MFX_OFF); }
static void settings_restore_begin(void) {
 int v;char word[32];
 if(settings_read_int("graphics-overlay.txt",&v)&&v<=HUD_MODE_BARE)fps_overlay_set_hud_mode(v);
 if(!getenv("TOTK_MFX"))dm_gfx_set_flag("mfx_interp",dm_gfx_opt_get(GX_FRAME)?MFX_HALF:MFX_OFF);
 if(!getenv("TOTK_TAA")&&settings_read_int("graphics-taa.txt",&v)&&(v==0||v==1))taa_set(v);
 if(!getenv("TOTK_ASPECT")&&runtime_setting_word("graphics-aspect.txt",word,sizeof word)){
  char *end;float ratio=strtof(word,&end);while(*end==' '||*end=='\n'||*end=='\r'||*end=='\t')end++;
  if(end!=word&&!*end&&isfinite(ratio)&&ratio>=0.5f&&ratio<=8)settingsPendingAspect=ratio;
 }
}
/* 60+60 needs a 120 Hz screen (user 2026-11-17: "设置没用"; on a 60 Hz one it only adds pictures the screen drops).
   mtl_display_hz is 0 until the window has sampled its screen: unknown counts as able, the check is made again then. */
int mtl_display_hz(void);   /* gfx/nvn/nvn_mtl.m */
static int settings_screen_hz(void) { return mtl_display_hz(); }
static BOOL settings_interp_possible(void) { int hz=settings_screen_hz(); return hz<=0||hz>=120; }
static BOOL settingsInterpChecked;
static void settings_restore_ready(void) {
 if(settingsPendingAspect>0&&runtime_aspect_ratio()>0){
  float r=settingsPendingAspect;settingsPendingAspect=0;
  if(runtime_aspect_set_ratio(r))runtime_front_resize_aspect(r);
 }
 if(!settingsInterpChecked&&settings_screen_hz()>0){   /* the saved choice stays: a 120 Hz screen gets it at the next launch */
  settingsInterpChecked=YES;
  if(!settings_interp_possible()&&mfx_requested()!=MFX_OFF){
   dm_gfx_set_flag("mfx_interp",MFX_OFF);
   fprintf(stderr,"[odyssey] settings: 60+60 off on this %d Hz screen (needs 120 Hz; the saved choice is kept)\n",settings_screen_hz());
  }
 }
 if(settingsPendingAspect<=0&&settingsInterpChecked){[settingsRestoreTimer invalidate];settingsRestoreTimer=nil;}
}
static void settings_restore_start(void) {
 settings_restore_begin();
 /* The shader contribution (totk_contrib_upload.h): this game asks no question at start (its launcher is a plain C
    program); the settings panel's switch decides, and when it is on the rows go in the background while playing. It used
    to be started only when an aspect ratio was waiting to be restored (an early return above it). */
 totk_inbox_start(totk_inbox_claim(totk_contrib_path()),@"mac");   /* this game's file only: claimed before the game writes to it */
 settingsRestoreTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;settings_restore_ready();}];
 [NSRunLoop.mainRunLoop addTimer:settingsRestoreTimer forMode:NSRunLoopCommonModes];
}

/* The version the panel's corner shows: ODYSSEY_GAME_VERSION, the update the app was built from (the app launcher sets
   it; 1.3.0 and 1.4.1 share their executables), before this build's (frontend.m does the same for the window title). */
static const char *settings_odyssey_version(void) {
 const char *version=getenv("ODYSSEY_GAME_VERSION");return version&&*version?version:TOTK_GAME_VERSION;
}
#define SETTINGS_GAME_VERSION settings_odyssey_version()
/* What the shared panel asks of a game that this one does not have: no state reporting (gfx/nvn/totk_state_report.m),
   nothing to tell when the panel opens or closes. */
static void (*const totk_sr_settings)(int open) = NULL;

/* The DSU rows of the input page (runtime/dsu_client.h in gamepad.m): a server to read a controller's motion from. */
#include "dsu_settings_rows.h"
#include "phone_settings_rows.h"
/* The effects page (user 2026-11-17: as the Zelda games): the picture filters of odyssey_gfx.h (graphics.txt) and edge
   smoothing (graphics-taa.txt). */
static void settings_effect_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 [rows addObject:settings_row(settings_text("抗锯齿","Anti-aliasing"),@[@"Off",@"FXAA",@"SMAA"],@[@0,@1,@2],
  ^int{return dm_gfx_opt_get(GX_AA);},^(int v){dm_gfx_opt_set(GX_AA,v);})];
 [rows addObject:settings_row(settings_text("锐化（CAS）","Sharpen (CAS)"),nil,nil,
  ^int{return dm_gfx_opt_get(GX_CAS);},^(int v){dm_gfx_opt_set(GX_CAS,v);})];
 [rows addObject:settings_row(settings_text("放大器","Upscaler"),@[@"MetalFX",@"FSR 1",@"Lanczos",@"Bilinear"],@[@0,@1,@2,@3],
  ^int{return dm_gfx_opt_get(GX_UP);},^(int v){dm_gfx_opt_set(GX_UP,v);})];
 [rows addObject:settings_row(settings_text("纹理过滤","Texture filtering"),@[settings_text("游戏默认","Game default"),@"4×",@"8×",@"16×"],@[@0,@1,@2,@3],
  ^int{return dm_gfx_opt_get(GX_TEX);},^(int v){dm_gfx_opt_set(GX_TEX,v);})];
 [rows addObject:settings_row(settings_text("边缘平滑（MetalFX 时间性）","Edge smoothing (MetalFX Temporal)"),nil,nil,
  ^int{return taa_enabled();},^(int v){taa_set(v);settings_save_int("graphics-taa.txt",v,"edge smoothing");})];
}
/* The effects page's "Reset to defaults" (settings_panel.h resetEffects:): each row back to the game's own (odyssey_gfx.h's
   first choice: off, off, MetalFX, the game's filtering; edge smoothing off), kept in graphics.txt with its other lines
   (the render resolution, frame generation) and graphics-taa.txt removed. A choice the environment made stays, as the
   Zelda games' reset leaves a row the environment decides. */
static void settings_effects_reset(void) {
 const char *post=getenv("ODYSSEY_POST");
 if(!getenv("ODYSSEY_AA")&&!post)dm_gfx_opt_set(GX_AA,GX_AA_OFF);
 if(!getenv("ODYSSEY_CAS")&&!post)dm_gfx_opt_set(GX_CAS,0);
 if(!getenv("ODYSSEY_UPSCALER"))dm_gfx_opt_set(GX_UP,GX_UP_METALFX);
 if(!getenv("ODYSSEY_TEXTURES"))dm_gfx_opt_set(GX_TEX,0);
 if(!getenv("TOTK_TAA")){taa_set(0);runtime_setting_remove("graphics-taa.txt");}
 fprintf(stderr,"[odyssey] settings: the effects page back to the defaults\n");
}

static NSArray<TOTKSettingRow *> *settings_rows(void) {
 NSMutableArray<TOTKSettingRow *> *rows=[NSMutableArray array];
 /* Display */
 [rows addObject:settings_row(settings_text("性能信息","Overlay"),
  @[settings_on_off(0),settings_text("极简 FPS","Bare FPS"),settings_text("FPS 与游玩时间","FPS + playtime"),settings_text("全部","All"),
    settings_text("FPS 和帧调试信息","FPS and frame debug info")],   // user 2026-11-18: no notes in brackets, in reverse, the debug one last
  @[@(HUD_MODE_OFF),@(HUD_MODE_BARE),@(HUD_MODE_MINIMAL),@(HUD_MODE_ALL),@(HUD_MODE_FULL)],
  ^int{return fps_overlay_hud_mode();},^(int v){fps_overlay_set_hud_mode(v);settings_save_int("graphics-overlay.txt",v,"overlay");[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_row(settings_text("帧率图","FPS graph"),nil,nil,
  ^int{return fpsGraphEnabled;},^(int v){fpsGraphEnabled=v;runtime_setting_save("fps-graph.txt",v?"on":"off","FPS graph");[(TOTKFpsGraph *)fpsGraphBox setEnabled:v];[(TOTKHudBox *)hudBox refresh];})];
 [rows addObject:settings_fixed(settings_text("游戏帧率","Game frame rate"),@"60 fps")];
 if(settings_interp_possible())[rows addObject:settings_row(settings_text("补帧（MetalFX）","Frame interpolation (MetalFX)"),
  @[settings_on_off(0),@"60+60 (120 Hz)"],@[@(MFX_OFF),@(MFX_HALF)],
  ^int{return mfx_requested();},^(int v){dm_gfx_set_flag("mfx_interp",v);settings_save_frame();})];
 else [rows addObject:settings_fixed([NSString stringWithFormat:@(TOTK_UI("补帧（MetalFX）· 这块屏幕 %d Hz，需要 120 Hz","Frame interpolation (MetalFX) · this screen is %d Hz, needs 120 Hz")),settings_screen_hz()],
  settings_on_off(0))];
 NSMutableArray<NSString *> *outputs=[NSMutableArray array];NSMutableArray<NSNumber *> *outputValues=[NSMutableArray array];
 for(unsigned i=0;i<OUTPUT_RESOLUTION_COUNT;i++){
  NSString *label=i==OUTPUT_RESOLUTION_NATIVE?settings_text("原生分辨率（屏幕）","Native (display)"):i==OUTPUT_RESOLUTION_AUTO?settings_text("自动（跟随窗口）","Auto (window)"):
   [NSString stringWithFormat:@"%u × %u",output_resolutions[i].width,output_resolutions[i].height];
  [outputs addObject:label];[outputValues addObject:@(i)];
 }
 [rows addObject:settings_row(settings_text("输出分辨率（缩放）","Output resolution (scaled)"),outputs,outputValues,
  ^int{return front_output_resolution();},^(int v){front_output_resolution_set(v);})];
#if defined(GAME_JAMBOREE)
 /* Scaling the output is live. The game manages its own scene render targets. */
 [rows addObject:settings_fixed(settings_text("渲染分辨率","Render resolution"),settings_text("游戏控制","Game controlled"))];
#else
 unsigned maxW,maxH;runtime_scene_resolution_max(&maxW,&maxH);
 static const unsigned sceneSizes[][2]={{1600,900},{1920,1080},{2240,1260},{2560,1440}};
 NSMutableArray<NSString *> *scenes=[NSMutableArray array];NSMutableArray<NSNumber *> *sceneValues=[NSMutableArray array];
 for(unsigned i=0;i<4;i++)if(sceneSizes[i][0]<=maxW&&sceneSizes[i][1]<=maxH){
  [scenes addObject:[NSString stringWithFormat:@"%u × %u",sceneSizes[i][0],sceneSizes[i][1]]];[sceneValues addObject:@(i)];
 }
 /* Only the sizes this app's canvas holds (build_odyssey.py --render-res, default 2560x1440); a smaller canvas is named */
 /* The game picks its scene size only when it builds a scene (main+0x5efc20's one caller is a constructor, main+0x6f144c):
    a pick counts from the next area, door, pipe or kingdom (user 2026-11-17: "设置没用"). */
 NSString *sceneName=settings_text("渲染分辨率（下个场景生效）","Render resolution (from the next area)");
 NSString *sceneTitle=maxW>=2560?sceneName:
  [NSString stringWithFormat:@"%@ (%@ %u × %u)",sceneName,settings_text("这个包最大","this app: up to"),maxW,maxH];
 [rows addObject:settings_row(sceneTitle,scenes,sceneValues,^int{
  unsigned w,h;runtime_scene_resolution(&w,&h);for(int i=0;i<4;i++)if(sceneSizes[i][0]==w&&sceneSizes[i][1]==h)return i;return 0;
 },^(int v){dm_gfx_opt_set(GX_RES,v);})];
#endif
 NSString *aspect=settings_text("画面比例","Aspect ratio");
 if(!(runtime_aspect_ratio()>0))[rows addObject:settings_fixed(aspect,@"16:9")];
 else{NSMutableArray<NSNumber *> *ratios=[@[@(16.0/9),@(16.0/10),@(21.0/9),@(32.0/9)] mutableCopy];
  float start=runtime_aspect_start();BOOL listed=NO;   /* TOTK_ASPECT's ratio (2.39, 3440x1440 ...) as one more choice */
  for(NSNumber *r in ratios)listed|=aspect_near(start,r.doubleValue);
  if(start>0&&!listed)[ratios addObject:@(start)];
  NSMutableArray<NSString *> *choices=[NSMutableArray array];NSMutableArray<NSNumber *> *values=[NSMutableArray array];
  for(NSUInteger i=0;i<ratios.count;i++){[choices addObject:settings_ratio_text(ratios[i].floatValue)];[values addObject:@((int)i)];}
  [rows addObject:settings_row(aspect,choices,values,^int{
    float now=runtime_aspect_ratio();for(NSUInteger i=0;i<ratios.count;i++)if(aspect_near(now,ratios[i].doubleValue))return (int)i;return -1;},
   ^(int v){float r=ratios[(NSUInteger)v].floatValue;settingsPendingAspect=0;if(runtime_aspect_set_ratio(r)){runtime_front_resize_aspect(r);char word[32];snprintf(word,sizeof word,"%.8g",r);runtime_setting_save("graphics-aspect.txt",word,"aspect ratio");}})];}
 /* The rows the window before the game had (user 2026-11-17: "去掉这个 都放在设置里去设置"); scripts/odyssey_app_launcher.c
    reads their files. Full screen or window: at once, and display.txt is how the next launch starts. */
 [rows addObject:settings_row(settings_text("显示方式","Display"),@[settings_text("全屏","Full screen"),settings_text("窗口","Window")],@[@0,@1],
  ^int{return window&&(window.styleMask&NSWindowStyleMaskFullScreen)?0:1;},
  ^(int v){runtime_setting_save("display.txt",v?"window":"fullscreen","display");
   if(window&&(!!(window.styleMask&NSWindowStyleMaskFullScreen))!=(v==0))[window toggleFullScreen:nil];})];
#if !defined(GAME_JAMBOREE)
 /* The session limit (session-minutes.txt, 0 = none; the launcher reads it again while the game runs): the copied
    renderer has caused GPU driver panics in long sessions, so 20 minutes stays the default. */
 [rows addObject:settings_row(settings_text("单次游玩时长","Session limit"),
  @[settings_text("20 分钟","20 minutes"),settings_text("60 分钟","60 minutes"),settings_text("90 分钟","90 minutes"),
    settings_text("120 分钟","120 minutes"),settings_text("不限","No limit")],@[@20,@60,@90,@120,@0],
  ^int{char w[16];return runtime_setting_word("session-minutes.txt",w,sizeof w)?atoi(w):20;},
  ^(int v){char w[16];snprintf(w,sizeof w,"%d",v);runtime_setting_save("session-minutes.txt",w,"session limit");})];
#endif
 NSUInteger display=rows.count;
 settings_phone_rows(rows);   /* first on the input page: phone_settings_rows.h */
 /* Input */
 TOTKSettingRow *pad=settings_row(settings_text("手柄类型","Controller type"),@[settings_pad_auto_text(),@"Xbox",@"PlayStation",@"Switch"],
  @[@(GAMEPAD_TYPE_AUTO),@(GAMEPAD_TYPE_XBOX),@(GAMEPAD_TYPE_PLAYSTATION),@(GAMEPAD_TYPE_SWITCH)],
  ^int{return runtime_gamepad_type(NULL);},^(int v){runtime_gamepad_type_set(v);});
 pad.firstTitle=^NSString *{return settings_pad_auto_text();};[rows addObject:pad];
 [rows addObject:settings_row(settings_text("鼠标操作（视角、按键）","Mouse (camera, buttons)"),nil,nil,
  ^int{return runtime_mouse_enabled();},^(int v){runtime_mouse_set(v);})];
 [rows addObject:settings_sensitivity_row()];
 [rows addObject:settings_feedback_row(0)];
 [rows addObject:settings_gain_row()];
 [rows addObject:settings_feedback_row(1)];
 /* How A / B / X / Y map (face-buttons.txt, TOTK_FACE_BUTTONS at launch, runtime/gamepad_layout.h). */
 [rows addObject:settings_row(settings_text("手柄 A / B / X / Y（下次启动生效）","Controller A / B / X / Y (next launch)"),
  @[settings_text("按标注（印的字母）","By label (as printed)"),settings_text("按位置","By position")],@[@0,@1],
  ^int{char w[16];return runtime_setting_word("face-buttons.txt",w,sizeof w)&&!strncmp(w,"position",8);},
  ^(int v){runtime_setting_save("face-buttons.txt",v?"position":"label","controller button layout");})];
 settings_dsu_rows(rows);
 NSUInteger input=rows.count;
 /* User (runtime/users.h, docs/users.md; as the Zelda games): the user this run opened with, and the one the next launch
    gets — the save area is named after the user's id, so another user plays on their own saves. A running game keeps its
    user. */
 RuntimeUser usersAll[RUNTIME_USERS_MAX],usersMe,usersNext;
 int usersCount=runtime_users_get(usersAll,RUNTIME_USERS_MAX);
 int usersMeOk=!runtime_users_active(&usersMe);runtime_users_next(&usersNext);
 NSMutableArray<NSString *> *userNames=[NSMutableArray array];NSMutableArray<NSNumber *> *userIndex=[NSMutableArray array];
 int userPicked=0;
 for(int i=0;i<usersCount;i++){
  [userNames addObject:@(usersAll[i].name)];[userIndex addObject:@(i)];
  if(usersAll[i].lo==usersNext.lo&&usersAll[i].hi==usersNext.hi)userPicked=i;
 }
 [rows addObject:settings_fixed(settings_text("本次运行的用户","User this run"),usersMeOk?@(usersMe.name):settings_text("（无）","(none)"))];
 [rows addObject:settings_row(settings_text("用户（下次启动生效）","User (from the next launch)"),userNames,userIndex,
  ^int{return userPicked;},^(int v){runtime_users_choose(v);
   /* the list's order does not change, but the pick does: the row is made again with the new one in force */
   dispatch_async(dispatch_get_main_queue(),^{settings_rebuild();});})];
 NSUInteger users=rows.count;
 /* Effects */
 settings_effect_rows(rows);
 for(NSUInteger i=0;i<rows.count;i++)rows[i].page=i<display?SETTINGS_PAGE_DISPLAY:i<input?SETTINGS_PAGE_INPUT:i<users?SETTINGS_PAGE_USERS:SETTINGS_PAGE_EFFECTS;
 return rows;
}
/* The game actions the key bindings page lists, in its order; action -1 starts a section (SettingsAction,
   SETTINGS_BIND_PANEL: shared/runtime/settings_panel.h). */
static const SettingsAction *settings_actions(int *count) {
 static const SettingsAction list[]={
  {-1,"移动","Movement",NULL},
  {KEYMAP_MOVE_UP,"向前","Forward",NULL},{KEYMAP_MOVE_DOWN,"向后","Back",NULL},
  {KEYMAP_MOVE_LEFT,"向左","Left",NULL},{KEYMAP_MOVE_RIGHT,"向右","Right",NULL},
  {-1,"视角","Camera",NULL},
  {KEYMAP_CAMERA_UP,"视角向上","Camera up",NULL},{KEYMAP_CAMERA_DOWN,"视角向下","Camera down",NULL},
  {KEYMAP_CAMERA_LEFT,"视角向左","Camera left",NULL},{KEYMAP_CAMERA_RIGHT,"视角向右","Camera right",NULL},
  {-1,"动作","Actions",NULL},
  {KEYMAP_A,"跳跃 / 确认","Jump / Confirm","A"},
  {KEYMAP_B,"跳跃 / 取消","Jump / Cancel","B"},
  {KEYMAP_X,"投帽","Throw cap","X"},
  {KEYMAP_Y,"投帽","Throw cap","Y"},
  {KEYMAP_ZR,"蹲下 / 下砸","Crouch / Ground pound","ZR"},
  {KEYMAP_ZL,"蹲下 / 下砸","Crouch / Ground pound","ZL"},
#ifdef GAME_BOTW
  {KEYMAP_L,"希卡石能力","Rune","L"},
#else
  {KEYMAP_L,"L 按钮","L button","L"},
#endif
  {KEYMAP_R,"R 按钮","R button","R"},
  {KEYMAP_LSTICK,"左摇杆按下","Left stick press","L3"},
  {KEYMAP_RSTICK,"右摇杆按下","Right stick press","R3"},
  {-1,"菜单","Menus",NULL},
  {KEYMAP_PLUS,"菜单","Menu","+"},
  {KEYMAP_MINUS,"地图","Map","−"},
  {-1,"十字键","D-pad",NULL},
  {KEYMAP_DUP,"十字键 上","D-pad up","↑"},{KEYMAP_DDOWN,"十字键 下","D-pad down","↓"},
  {KEYMAP_DLEFT,"十字键 左","D-pad left","←"},{KEYMAP_DRIGHT,"十字键 右","D-pad right","→"},
  {-1,"设置和截图","Settings & screenshots",NULL},
  {SETTINGS_BIND_PANEL,"打开 / 关闭设置面板","Open / close this panel",NULL},
  {KEYMAP_SCREENSHOT,"截图","Screenshot",NULL}};
 *count=(int)(sizeof list/sizeof *list);
 return list;
}
#endif
#endif
#endif
#endif
