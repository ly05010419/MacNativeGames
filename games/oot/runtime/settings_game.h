/* Ocarina of Time's part of the settings panel (shared/runtime/settings_panel.h reads it, SETTINGS_GAME_PART 1 and 2).
   Its rows are those of the Tears of the Kingdom runtime it was made from, as they were then (no GPU keep-alive switch,
   edge smoothing a plain switch), with the branches of the other games left out; and its own (the GAME_OOT blocks): the
   display page's resolution is the size of the 3D (graphics-canvas.txt, 720p by default) and what MetalFX upscales it to
   (graphics-mfx-target.txt: off, the window or a size), its switch that follows the window and the game's quality
   profile, all in force at once (the upscaler is always MetalFX and the end-of-frame network at a native resolution
   always skipped: not settings); with no frame mode saved it starts locked at 30. The Effects page has edge smoothing
   and anisotropic filtering; the rows only Tears of the Kingdom 1.4.3 and Breath of the Wild 1.9.0 have show "Not in this version". The GAME_OOT blocks are
   the Mac's (!TARGET_OS_IPHONE; the phone has no panel, ios/Sources/settings_map.h offers the resolution there). */
#if SETTINGS_GAME_PART == 1
/* Its pages besides Display, Input, Key bindings and 着色器贡献: all of them. */
#define SETTINGS_HAS_USERS 1
#define SETTINGS_HAS_EFFECTS 1
#define SETTINGS_HAS_BOARD 1
#define SETTINGS_HAS_SHOTS 1
#define SETTINGS_HAS_VR 1
#if !TARGET_OS_IPHONE
#define SETTINGS_HAS_CHEATS 1   /* the 金手指 page: per-build Atmosphère .txt files */
#define SETTINGS_HAS_OCARINA 1   /* the 陶笛 page: microphone songs and DualSense touchpad */
#include "oot_touchpad.h"
#define SETTINGS_HAS_MODELS 1    /* the 模型选择 page: be a character of OoT Character Select, swapped at once (2026-12-04) */
#define SETTINGS_HAS_TRAVEL 1    /* the 瞬移 page: warp to any of 214 spots, the game's own warp (2026-12-08, warp_page.h, oot_warp.h) */
#endif
#include "totk_fps_limit.h"   /* totk_fps_limits: the frame lock choices */
#include "aspect_math.h"     /* aspect_near, ASPECT_GAME */
#include "../zeldaVR/runtime/vr_camera.h"   /* runtime_camera_distance_*: 1.4.3's camera hook, a default elsewhere */
#include "input_prompts.h"
#include "feedback_settings.h"   /* feedback_word: ssao.txt */
#include "users.h"           /* the local users (runtime/account.c): the User page */
#include "phone_settings_rows.h"   /* the phone controller on the input page */

void dm_gfx_set_flag(const char *name, int value);
void dm_gfx_ssao_start(int pct); int dm_gfx_ssao_locked(void); int dm_gfx_ssao_live(void); void dm_gfx_ssao_set(int pct);   /* totk_ssao.h */
void dm_gfx_aniso_start(int n); int dm_gfx_aniso_locked(void); int dm_gfx_aniso(void); void dm_gfx_aniso_set(int n);   /* gfx/nvn/nvn_mtl.m */
void dm_gfx_keepalive_start(int on); int dm_gfx_keepalive_locked(void); int dm_gfx_keepalive(void); void dm_gfx_keepalive_set(int on);   /* gfx/nvn/nvn_mtl.m */
void nvn_fps_lock_set(int fps);   /* gfx/nvn/hle_nvn.c: the shared totk_fps_limits choices */
int nvn_fps_lock(void);

/* Picking a resolution sizes the window to it at once (user 2026-10-25): 720p 1280x720, 1080p and 720p + MetalFX 1920x1080, MetalFX 2560x1440, native its own size (2K), 2K + MetalFX and native 4K 3840x2160, in the window's points as the first window (frontend.m runtime_front_run), the picture's shape kept
   (the aspect ratio picked) and shrunk to fit the screen's visible area. Full screen stays as it is. */
static void settings_window_size(unsigned w,unsigned h,double ratio) {
 if(!window||(window.styleMask&NSWindowStyleMaskFullScreen))return;
 NSScreen *screen=window.screen?:NSScreen.mainScreen;if(!screen||!(ratio>0)||!w||!h)return;
 NSRect visible=screen.visibleFrame,content=[window contentRectForFrameRect:visible];
 CGFloat ch=round(fmin(h,fmin(content.size.height,content.size.width/ratio))),cw=round(ch*ratio);
 NSRect old=window.frame,f=[window frameRectForContentRect:NSMakeRect(0,0,cw,ch)];
 f.origin=NSMakePoint(NSMidX(old)-f.size.width/2,NSMidY(old)-f.size.height/2);
 f.origin.x=fmax(NSMinX(visible),fmin(f.origin.x,NSMaxX(visible)-f.size.width));
 f.origin.y=fmax(NSMinY(visible),fmin(f.origin.y,NSMaxY(visible)-f.size.height));
 [window setFrame:f display:YES];
 fprintf(stderr,"[totk] settings: window %.0fx%.0f for render %ux%u\n",cw,ch,w,h);
}
static void settings_window_for(int mode) {
 unsigned w=1920,h=1080;
 if(mode==OUTPUT_MODE_METALFX){w=2560;h=1440;}
 else if(mode==OUTPUT_MODE_NATIVE_METALFX||mode==OUTPUT_MODE_NATIVE_4K||mode==OUTPUT_MODE_NATIVE_4K_METALFX||mode==OUTPUT_MODE_NATIVE_6K){w=3840;h=2160;}
 else if(mode==OUTPUT_MODE_NATIVE_5K){w=5120;h=2880;}
 else if(mode==OUTPUT_MODE_720P){w=1280;h=720;}
 else if(mode==OUTPUT_MODE_NATIVE&&!runtime_output_native(mode,&w,&h)){w=1920;h=1080;}
 double ratio=runtime_aspect_ratio()>0?runtime_aspect_ratio():(double)w/h;
 settings_window_size(w,h,ratio);
}

/* Settings live alongside controls.txt. Restore the graphics switches before the guest starts; output and aspect
   patches become available later, so restore those on the main thread when the guest has installed them. */
static int settingsPendingOutput = -1;
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#include "oot_upscale.h"   /* the render sizes, what each can be upscaled to, and the canvas of a pick */
static int settingsOotRender = OOT_UP_720P;          /* the Resolution row: oot_up_renders */
static uint32_t settingsOotTarget = OOT_UP_OFF;      /* the Upscale to row */
int runtime_oot_upscale_set(unsigned render_h, unsigned w, unsigned h, int live);
/* The window takes the size of the picture (user 2026-11-09): the canvas. Upscaled to the window, the window stays as the
   player made it and the canvas follows it. */
static void settings_oot_window_sync(void) {
 if(settingsOotTarget==OOT_UP_WINDOW)return;
 unsigned w,h;oot_up_canvas(settingsOotRender,settingsOotTarget,0,0,0,&w,&h);
 settings_window_size(w,h,runtime_aspect_ratio()>0?runtime_aspect_ratio():16.0/9);
}
#endif
static float settingsPendingAspect;
static NSTimer *settingsRestoreTimer;
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* The saved picks, or the default (720p native). graphics-canvas.txt keeps its numbers of the fixed pairs, so an older
   version still finds the render size; graphics-mfx-target.txt has what it is upscaled to. Without that file, as an older
   version leaves it, the pair's own canvas counts. */
static void settings_oot_saved(int *render,uint32_t *target){
 int v;char word[32];oot_up_from_number(settings_read_int("graphics-canvas.txt",&v)?v:1,render,target);
 if(!runtime_setting_word("graphics-mfx-target.txt",word,sizeof word))return;
 word[strcspn(word," \t\r\n")]=0;uint32_t t;
 if(oot_up_read(word,&t))*target=oot_up_valid(*render,t);
 else fprintf(stderr,"[oot] graphics-mfx-target.txt: \"%s\" is not off, window or a size of the list; %s\n",word,*target==OOT_UP_OFF?"off":"the saved canvas");
}
/* The size the window opens at (frontend.m): it used to open at 1920x1080 and take the choice's size 1.5 s later, larger
   first and then smaller once 720p became the default (user 2026-11-10: "窗口 为什么 先变大 后变小？"). Upscaled to the
   window, there is no size to take: 1920x1080, or the render size when that is larger. */
static void settings_oot_start_size(unsigned *w,unsigned *h){
 int render;uint32_t target;settings_oot_saved(&render,&target);
 oot_up_canvas(render,target,0,0,0,w,h);
 if(target==OOT_UP_WINDOW&&*w<1920){*w=1920;*h=1080;}
}
/* 自适应窗口分辨率 (user 2026-12-08: "自适应在哪？"; Tears of the Kingdom's switch, d352cfe6): on, the picture takes the window's
   shape and size. The aspect ratio is the window's (0.5..8; the 16:9 canvas with the 3D at that ratio, widened over the window
   as the Aspect ratio row does), so there are no bars; the canvas is the 16:9 size that covers the window's pixels both
   ways, at most 3840x2160, the 3D at that size, no MetalFX (runtime_oot_window_canvas). Resolution and Aspect ratio are
   greyed. A resize applies once the window has stayed put for half a second (each new canvas lays the display out again).
   Off: the Resolution row's pick and the saved aspect ratio again. graphics-window-res.txt keeps on / off. */
int runtime_oot_window_canvas(unsigned w,unsigned h);int runtime_oot_window_canvas_max(unsigned *w,unsigned *h);
static int settingsWindowRes,settingsPendingWindowRes;static unsigned settingsWindowResGen;
static CGSize settings_window_px(void){
 if(metalLayer&&metalLayer.drawableSize.width>0)return metalLayer.drawableSize;
 NSView *v=window.contentView;CGFloat s=window.backingScaleFactor>0?window.backingScaleFactor:1;
 return v?CGSizeMake(round(v.bounds.size.width*s),round(v.bounds.size.height*s)):CGSizeZero;
}
/* Resolution and Upscale to, in force at once: the 3D at its size, the canvas at the target's. */
static int settings_oot_apply(int live){
 CGSize px=settings_window_px();unsigned w,h;
 oot_up_canvas(settingsOotRender,settingsOotTarget,px.width,px.height,runtime_aspect_ratio(),&w,&h);
 return runtime_oot_upscale_set(oot_up_renders[settingsOotRender].h,w,h,live);
}
static void settings_oot_pick(int render,uint32_t target){
 char word[32];settingsOotRender=render;settingsOotTarget=oot_up_valid(render,target);
 settings_save_int("graphics-canvas.txt",oot_up_number(settingsOotRender,settingsOotTarget),"resolution");
 oot_up_word(settingsOotTarget,word,sizeof word);runtime_setting_save("graphics-mfx-target.txt",word,"upscale target");
 settings_oot_apply(1);
 dispatch_async(dispatch_get_main_queue(),^{settings_oot_window_sync();});
}
/* "flag oot_upscale <render * 10 + target>" (input.c, tests): 0 the window, 1 off, 2 to 5 the sizes from 720p to 4K. */
void settings_oot_pick_test(int v){
 int render=v/10,t=v%10;if(v<0||render>=OOT_UP_RENDERS||t>OOT_UP_RENDERS)return;
 uint32_t target=t<2?(uint32_t)t:mfx_target_pack(oot_up_renders[t-1].w,oot_up_renders[t-1].h);
 dispatch_async(dispatch_get_main_queue(),^{settings_oot_pick(render,target);});
}
static int settings_window_res_fit(double pw,double ph,unsigned *w,unsigned *h){
 unsigned mw=0,mh=0;if(!runtime_oot_window_canvas_max(&mw,&mh)||!(pw>=1)||!(ph>=1))return 0;
 double fh=fmin(fmax(ph,pw*9.0/16),fmin((double)mh,mw*9.0/16));
 unsigned u=(unsigned)floor(fh/18+1e-3);if(u<20)return 0;
 *w=u*32;*h=u*18;return 1;
}
static int settings_window_res_apply(void){   /* 1 when applied (the window and the game's aspect cell are there) */
 if(!settingsWindowRes||!window||!(runtime_aspect_ratio()>0))return 0;
 CGSize px=settings_window_px();unsigned w,h;
 if(!settings_window_res_fit(px.width,px.height,&w,&h))return 0;
 float r=(float)fmin(8,fmax(0.5,px.width/px.height));
 if(fabsf(runtime_aspect_ratio()-r)>1e-3f)runtime_aspect_set_ratio(r);
 if(!runtime_oot_window_canvas(w,h))return 0;
 fprintf(stderr,"[oot] settings: 自适应窗口分辨率, canvas %ux%u, aspect %.4f for the window %.0fx%.0f\n",w,h,r,px.width,px.height);
 return 1;
}
static void settings_window_res_view(void){   /* frontend.m front_sync_drawable: the window's pixels changed */
 if(!settingsWindowRes&&settingsOotTarget!=OOT_UP_WINDOW)return;
 unsigned g=++settingsWindowResGen;
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,500*NSEC_PER_MSEC),dispatch_get_main_queue(),^{if(g!=settingsWindowResGen)return;if(settingsWindowRes)settings_window_res_apply();else if(settingsOotTarget==OOT_UP_WINDOW)settings_oot_apply(1);});
}
static void settings_window_res_set(int on){
 settingsWindowRes=on!=0;settingsPendingWindowRes=0;
 runtime_setting_save("graphics-window-res.txt",settingsWindowRes?"on":"off","window resolution");
 if(settingsWindowRes){settings_window_res_apply();return;}
 char word[32];float ratio=16.0f/9;   /* the saved aspect ratio, else the game's own */
 if(runtime_setting_word("graphics-aspect.txt",word,sizeof word)){char *end;float r=strtof(word,&end);if(end!=word&&isfinite(r)&&r>=0.5f&&r<=8)ratio=r;}
 runtime_aspect_set_ratio(ratio);
 settings_oot_apply(1);settings_oot_window_sync();   /* the Resolution and Upscale to rows' picks */
}
#else
static void settings_window_res_view(void){}
#endif
static void settings_save_frame(void) {
 char word[32];int fps=nvn_fps_lock(),mfx=mfx_requested();
 if(fps)snprintf(word,sizeof word,"lock-%d",fps);
 else if(mfx)snprintf(word,sizeof word,"interp-%d",mfx);
 else snprintf(word,sizeof word,"off");
 runtime_setting_save("graphics-frame.txt",word,"frame mode");
}
/* Ambient occlusion (PR #1316): ssao.txt holds off or the strength and radius in percent, read before the guest starts
   because the shaders are patched as they load. The levels the row offers; a hand-written percent is kept too. */
static int settingsSsao;   /* the saved choice: 0 off, else percent */
static void settings_ssao_restore(void) {
 char word[32];if(!runtime_setting_word("ssao.txt",word,sizeof word))return;
 const char *w;size_t n=feedback_word(word,&w);char *end;long pct=strtol(w,&end,10);
 if(n==3&&!strncmp(w,"off",3))pct=0;
 else if(end!=w+n||pct<25||pct>400){fprintf(stderr,"[totk] ssao.txt: not off or a percent in 25..400; off\n");return;}
#ifdef SETTINGS_SSAO
 settingsSsao=(int)pct;dm_gfx_ssao_start(settingsSsao);
#endif
}
/* The effects page: graphics-effects.txt holds the ids of the effects that are off, one word each ("none" when all are
   on); graphics-lod.txt the model detail distance x100, graphics-far.txt the render distance in percent (0.1 to 100). */
static void settings_effects_restore(void) {}
static void settings_restore_begin(void) {
 int v;char word[32];
 if(settings_read_int("graphics-overlay.txt",&v)&&v<=HUD_MODE_BARE)fps_overlay_set_hud_mode(v);
 if(!getenv("TOTK_MFX")&&runtime_setting_word("graphics-frame.txt",word,sizeof word)){
  int n=0;char tail=0;
  if(sscanf(word,"lock-%d %c",&n,&tail)==1&&(n>0&&totk_fps_limit_valid(n))){dm_gfx_set_flag("mfx_interp",MFX_OFF);nvn_fps_lock_set(n);}
  else if(sscanf(word,"interp-%d %c",&n,&tail)==1&&n>=MFX_30&&n<MFX_NMODES){nvn_fps_lock_set(0);dm_gfx_set_flag("mfx_interp",n);}
  else if(!strcmp(word,"off")||!strcmp(word,"off\n")){nvn_fps_lock_set(0);dm_gfx_set_flag("mfx_interp",MFX_OFF);}
 }
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 else if(!getenv("TOTK_MFX"))nvn_fps_lock_set(30);   /* no frame mode saved: locked at 30 (user 2026-11-10: "游戏 默认 锁30 启动"); the panel's "off" is saved as a choice and stays off */
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 runtime_oot_touchpad_set(!settings_read_int("ocarina-touchpad.txt",&v)||v!=0);
 {extern void runtime_operation_mode_choose(int,int);if(!getenv("TOTK_OPERATION_MODE")&&!(settings_read_int("graphics-profile.txt",&v)&&v==0))runtime_operation_mode_choose(0,0);}   /* no choice saved: the handheld quality profile (user 2026-11-10, after comparing in the panel) */   /* the handheld quality profile, before the guest starts */
 settings_oot_saved(&settingsOotRender,&settingsOotTarget);   /* no choice saved: 720p native (user 2026-11-10: "默认 用 掌机， 跳过 收尾网络 720原生"; it was 1080p from 720p, since 2026-11-09) */
 if(runtime_setting_word("graphics-window-res.txt",word,sizeof word)&&!strncmp(word,"on",2)){settingsWindowRes=1;settingsPendingWindowRes=1;}   /* the window decides (settings_restore_ready) */
 else{settings_oot_apply(0);dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(1.5*NSEC_PER_SEC)),dispatch_get_main_queue(),^{if(settingsOotTarget==OOT_UP_WINDOW&&!settingsWindowRes)settings_oot_apply(1);else settings_oot_window_sync();});}   /* the window has its pixels now */
#endif
 if(!getenv("TOTK_TAA")&&settings_read_int("graphics-taa.txt",&v)&&(v==0||v==1))taa_set(v);
 settings_ssao_restore();
 if(!dm_gfx_aniso_locked()&&settings_read_int("graphics-aniso.txt",&v)&&v<=16)dm_gfx_aniso_start(v);
 if(!dm_gfx_keepalive_locked()&&runtime_shared_setting_word("gpu-keepalive.txt",word,sizeof word))dm_gfx_keepalive_start(!strncmp(word,"on",2));
 settings_effects_restore();
 const char *output=getenv("TOTK_OUTPUT_RES");
 if((!output||!*output||!strcmp(output,"auto"))&&!getenv("TOTK_MFX_OUTPUT")&&!getenv("TOTK_MFX_UPSCALE")&&
    settings_read_int("graphics-output.txt",&v)&&v<=OUTPUT_MODE_LAST)settingsPendingOutput=v;
 if(!getenv("TOTK_ASPECT")&&runtime_setting_word("graphics-aspect.txt",word,sizeof word)){
  char *end;float ratio=strtof(word,&end);while(*end==' '||*end=='\n'||*end=='\r'||*end=='\t')end++;
  if(end!=word&&!*end&&isfinite(ratio)&&ratio>=0.5f&&ratio<=8)settingsPendingAspect=ratio;
 }
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 if(settingsWindowRes)settingsPendingAspect=0;   /* 自适应窗口分辨率: the window's shape, not the saved ratio */
#endif
}
static void settings_restore_ready(void) {
 if(settingsPendingAspect>0&&runtime_aspect_ratio()>0){
  float r=settingsPendingAspect;settingsPendingAspect=0;
  if(runtime_aspect_set_ratio(r)){runtime_front_resize_aspect(r);settings_window_res_view();}
 }
 int outputModes=runtime_output_modes();
 if(settingsPendingOutput>=0&&outputModes){
  int mode=settingsPendingOutput;settingsPendingOutput=-1;
  if((outputModes&(1<<mode))&&runtime_output_mode_set(mode))settings_window_for(mode);
 }
 int pendingWindow=0;
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 if(settingsPendingWindowRes&&settings_window_res_apply())settingsPendingWindowRes=0;
 pendingWindow=settingsPendingWindowRes;
#endif
 if(settingsPendingOutput<0&&settingsPendingAspect<=0&&!pendingWindow){[settingsRestoreTimer invalidate];settingsRestoreTimer=nil;}
}
static void settings_restore_start(void) {
 settings_restore_begin();
 int pendingWindow=0;
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 pendingWindow=settingsPendingWindowRes;
#endif
 if(settingsPendingOutput<0&&settingsPendingAspect<=0&&!pendingWindow)return;
 settingsRestoreTimer=[NSTimer timerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t){(void)t;settings_restore_ready();}];
 [NSRunLoop.mainRunLoop addTimer:settingsRestoreTimer forMode:NSRunLoopCommonModes];
}
#define SETTINGS_HDR_ROWS 2   /* the effects page's HDR rows on 1.4.3 when HDR is available (settings_hdr_rows; PR #1129) */
/* VR settings (zeldaVR; user 2026-10-26: "放在一个新设置 叫 vr设置里 可以选这几种分辨率"), shown while VR is on
   (TOTK_VR_CONTROL): the per-eye size the streamer sends to the headset. Picking one restarts the streamer the game
   runs (TOTK_VR_STREAMER) and the headset reconnects in a few seconds. Measured on a Quest 3: 1344x1408 and 1680x1760
   hold 72 Hz (about 81 ms); 1920x2048 is sharper at about 60 Hz and 120 ms; 2048x2208 (user 2026-10-26: "增加 2048×2208")
   the sharpest, its H.264 encode takes about 41 ms a frame (vr开发.md). */
int vr_enabled(void);
int vr_streamer_managed(void);
void vr_resolution(int *w, int *h);
int vr_set_resolution(int w, int h);
int vr_first_person(void);
void vr_set_first_person(int on);
int vr_offset_cm(int axis);
void vr_set_offset_cm(int axis, int cm);
int vr_mirror_mode(void);
void vr_set_mirror_mode(int on);
int vr_quest_view(void);
void vr_set_quest_view(int on);
int vr_quest_zoom(void);
void vr_set_quest_zoom(int x);
int vr_eye_spring_ms(void);
void vr_set_eye_spring_ms(int ms);
int vr_afr(void);
void vr_set_afr(int on);
int vr_ipd_pct(void);
void vr_set_ipd_pct(int pct);
int vr_6dof(void);
void vr_set_6dof(int on);
int vr_snap_ms(void);
void vr_set_snap_ms(int ms);
int vr_motion(void);
int vr_dstereo(void);
void vr_set_dstereo(int on);
int vr_oot_body_mode(void);
void vr_oot_set_body_mode(int m);
int vr_oot_arm_cm(void);
void vr_oot_set_arm_cm(int cm);
int vr_oot_hand_tilt(void);
void vr_oot_set_hand_tilt(int deg);
int vr_oot_wrist_deg(int side, int axis);   /* the wrist calibration (vr.md row 31; zeldaVR/gfx/oot_vr_wristcal_opts.h) */
void vr_oot_set_wrist_deg(int side, int axis, int deg);
int vr_oot_wrist_calibrate(const char *how);
int vr_oot_left_handed(void);
void vr_oot_set_left_handed(int on);
int vr_oot_wrist(void);
void vr_oot_set_wrist(int on);
int vr_oot_wheel(void);
void vr_oot_set_wheel(int on);
int vr_oot_vignette(int cause);
void vr_oot_set_vignette(int cause, int level);
int vr_oot_near_depth(void);
void vr_oot_set_near_depth(int v);
int vr_oot_reticle(void);
void vr_oot_set_reticle(int on);
int vr_oot_turn_speed(void);
void vr_oot_set_turn_speed(int dps);
int vr_oot_stick_jump(void);
void vr_oot_set_stick_jump(int on);
int vr_oot_move_head(void);
void vr_oot_set_move_head(int on);
int vr_oot_hud_deg(void);
void vr_oot_set_hud_deg(int v);
int vr_oot_screen_deg(void);
void vr_oot_set_screen_deg(int v);
int vr_oot_wrist_size(void);
void vr_oot_set_wrist_size(int v);
int vr_oot_wrist_any(void);
void vr_oot_set_wrist_any(int on);
int vr_oot_reticle_size(void);
void vr_oot_set_reticle_size(int v);
int vr_oot_wheel_hand(void);
void vr_oot_set_wheel_hand(int on);
int vr_oot_hand_marks(void);
void vr_oot_set_hand_marks(int on);
int vr_oot_detail(void);
void vr_oot_set_detail(int v);
int vr_oot_lod_true(void);
void vr_oot_set_lod_true(int on);
int vr_oot_quick_select(void);
void vr_oot_set_quick_select(int on);
int vr_oot_events_eyes(void);
void vr_oot_set_events_eyes(int on);
int vr_oot_blade(void);
void vr_oot_set_blade(int on);
int vr_oot_swing_speed(void);
void vr_oot_set_swing_speed(int v);
int vr_oot_swing_arc(void);
void vr_oot_set_swing_arc(int v);
int vr_oot_bow_grip(void);
void vr_oot_set_bow_grip(int on);
int vr_oot_string_input(void);
void vr_oot_set_string_input(int v);
int vr_oot_bow_size(void);
void vr_oot_set_bow_size(int v);
int vr_oot_arrow_fx(void);
void vr_oot_set_arrow_fx(int v);
int vr_oot_eye_cm(void);
void vr_oot_set_eye_cm(int cm);
int vr_oot_crawl(void);
void vr_oot_set_crawl(int on);
int vr_oot_crawl_pose(void);
void vr_oot_set_crawl_pose(int on);
int vr_oot_crawl_cm(void);
void vr_oot_set_crawl_cm(int cm);
int vr_oot_held_grip(void);
void vr_oot_set_held_grip(int on);
int vr_oot_legs(void);
void vr_oot_set_legs(int on);
int vr_oot_wear(void);
void vr_oot_set_wear(int on);
int vr_oot_worn(void);
void vr_oot_set_worn(int on);
int vr_oot_hookshot_hands(void);
void vr_oot_set_hookshot_hands(int on);
int vr_oot_boomerang_hands(void);
void vr_oot_set_boomerang_hands(int on);
int vr_oot_boomerang_throw(void);
void vr_oot_set_boomerang_throw(int v);
int vr_oot_bottle_hands(void);
void vr_oot_set_bottle_hands(int on);
int vr_oot_stick_hands(void);
void vr_oot_set_stick_hands(int on);
int vr_oot_bomb_hands(void);
void vr_oot_set_bomb_hands(int on);
int vr_oot_bomb_throw_mode(void);
void vr_oot_set_bomb_throw_mode(int v);
int vr_oot_bomb_strength(void);
void vr_oot_set_bomb_strength(int v);
int vr_oot_bomb_pull(void);
void vr_oot_set_bomb_pull(int on);
int vr_oot_bomb_reach_dm(void);
void vr_oot_set_bomb_reach_dm(int v);
int vr_oot_bomb_cone(void);
void vr_oot_set_bomb_cone(int v);
int vr_oot_bomb_flowers(void);
void vr_oot_set_bomb_flowers(int on);
void vr_set_motion(int on);
/* Third-person camera distance (zeldaVR, user 2026-10-26: "在第三人称 时候 调整 摄像机距离 ... 在设置里 我可以设置"):
   1.4.3's camera hook (game_patches_v143.c) moves the camera along its view; with VR and without. Other versions have
   no hook: the row is left out (runtime_camera_distance_available, ../zeldaVR/runtime/vr_camera.h). */
/* Link's head (zeldaVR, user 2026-10-26: "第一人称 我希望 去掉头", "先做到 第三人称里 头是去掉 或者隐藏 这样方便调试"): the
   graphics layer leaves the head's meshes out of the picture, not out of the shadows (nvn_mtl.m vr_head_mesh). Auto:
   while VR's first person puts the camera in his head. */
int vr_hide_head_mode(void) __attribute__((weak_import));
void vr_set_hide_head_mode(int m) __attribute__((weak_import));
static void settings_camera_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 if(vr_hide_head_mode&&vr_set_hide_head_mode)
  [rows addObject:settings_row(settings_text("林克的头","Link's head"),
   @[settings_text("自动（第一人称时隐藏）","Auto (hidden in first person)"),settings_text("隐藏","Hidden"),settings_text("显示","Shown")],@[@-1,@1,@0],
   ^int{return vr_hide_head_mode();},^(int v){vr_set_hide_head_mode(v);})];
 if(!runtime_camera_distance_available())return;
 [rows addObject:settings_row(settings_text("摄像机距离（第三人称）","Camera distance (third person)"),
  @[settings_text("默认","Default"),settings_text("近 1 米","1 m closer"),settings_text("近 2 米","2 m closer"),settings_text("近 3 米","3 m closer"),
    settings_text("近 4 米","4 m closer"),settings_text("近 5 米","5 m closer")],   /* user 2026-10-26: "改成 近1m 近2m 近3m 近4m 近5m" */
  @[@0,@-100,@-200,@-300,@-400,@-500],^int{return runtime_camera_distance_cm();},^(int v){runtime_camera_distance_set(v);})];
}
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#include "settings_vr_gear.h"   /* the sword and the shield in the hands (vr.md rows 42-53) */
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#include "settings_vr_scene.h"
#include "settings_vr_window.h"   /* the window view (vr.md row 3) */
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#include "settings_vr_menu.h"   /* the VR menu in the headset and the big screen's drag (vr.md rows 90, 4) */
#endif
static void settings_vr_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 if(!vr_enabled())return;
 [rows addObject:settings_row(settings_text("VR 设置 · 视角","VR · view"),@[settings_text("第一人称","First person"),settings_text("第三人称","Third person")],@[@1,@0],
  ^int{return vr_first_person();},^(int v){vr_set_first_person(v);})];
 /* the camera's spring on the head, ms (user 2026-11-02: "用 弹性 解决" the shaking; 0: bound rigidly) */
 {TOTKSettingRow *r=settings_row(settings_text("第一人称镜头弹性（毫秒，0 = 绑死）","First person camera spring (ms, 0 = rigid)"),nil,nil,^int{return vr_eye_spring_ms();},^(int v){vr_set_eye_spring_ms(v);});
  r.sliderMin=0;r.sliderMax=300;[rows addObject:r];}
 /* The camera's position (user 2026-10-29: "可以改变 摄像头 上下前后左右 位置 ，方便我 实时调整"): -100..100 cm each, from where
    the game's camera faces, applied while dragging (totk_vr.m vr_set_offset_cm, kept in vr-offset.txt). */
 NSArray<NSString *> *axes=@[settings_text("摄像头 上下（厘米）","Camera up / down (cm)"),settings_text("摄像头 前后（厘米）","Camera forward / back (cm)"),
  settings_text("摄像头 左右（厘米）","Camera right / left (cm)")];
 for(int a=0;a<3;a++){TOTKSettingRow *r=settings_row(axes[(NSUInteger)a],nil,nil,^int{return vr_offset_cm(a);},^(int v){vr_set_offset_cm(a,v);});
  r.sliderMin=-100;r.sliderMax=100;[rows addObject:r];}
 /* What the Mac window shows (user 2026-10-29: "屏幕 显示 类似vr 那种 两个屏幕"): both eyes as the headset gets them, or the game's picture. */
 /* "显示 Quest 画面" (user 2026-10-30: "桌面显示 和 quest里面 一样的画面 设置里加一个 按钮 叫 显示quest画面"): the Mac window shows
    both eyes; on, each inside its lens opening as in the headset; off, uncovered ("就是 不遮挡状态"). */
 [rows addObject:settings_row(settings_text("显示 Quest 画面","Show the Quest view"),nil,nil,^int{return vr_quest_view();},^(int v){vr_set_quest_view(v);})];
 /* ... each eye's middle 2..10 times larger then (user 2026-10-30: "设置里可以调 2倍 到 10 倍") */
 {TOTKSettingRow *r=settings_row(settings_text("Quest 画面放大（倍）","Quest view zoom (x)"),nil,nil,^int{return vr_quest_zoom();},^(int v){vr_set_quest_zoom(v);});
  r.sliderMin=2;r.sliderMax=10;[rows addObject:r];}
 /* The head's position (6DoF) and snap turning ("按建议 都做", 2026-10-30, after BotW BetterVR and UEVR). */
 [rows addObject:settings_row(settings_text("头部位置（6DoF：探身、下蹲）","Head position (6DoF: lean, crouch)"),nil,nil,^int{return vr_6dof();},^(int v){vr_set_6dof(v);})];
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 /* Ocarina of Time's stereo is made from the scene depth; alternating eyes would turn it off */
 [rows addObject:settings_row(settings_text("立体（深度重投影）","Stereo (from the depth)"),nil,nil,^int{return vr_dstereo();},^(int v){vr_set_dstereo(v);})];
 [rows addObject:settings_row(settings_text("立体 · 近处（手和剑）","Stereo · close to the eyes (hands, sword)"),@[settings_text("弱（边缘缝隙小）","Low (small gaps at edges)"),settings_text("中","Medium"),settings_text("全","Full")],@[@0,@1,@2],
  ^int{return vr_oot_near_depth();},^(int v){vr_oot_set_near_depth(v);})];
 [rows addObject:settings_row(settings_text("模型细节距离","Model detail distance"),@[settings_text("和游戏一样（推荐）","As the game has it (recommended)"),settings_text("近一些（省性能）","Closer (faster)"),
   settings_text("远一些","Further"),settings_text("最远","Furthest"),settings_text("关（按头显的视场算，最粗）","Off (by the headset's angle, coarsest)")],@[@0,@1,@2,@3,@4],
  ^int{return vr_oot_detail();},^(int v){vr_oot_set_detail(v);})];
 [rows addObject:settings_row(settings_text("模型细节按到眼睛的距离（转头时旁边的东西不变）","Model detail by the distance to the eyes (what is beside you stays as you turn)"),nil,nil,^int{return vr_oot_lod_true();},^(int v){vr_oot_set_lod_true(v);})];
 [rows addObject:settings_row(settings_text("第一人称 · 身体","First person · body"),@[settings_text("只显示手臂","Arms only"),settings_text("不显示","None"),settings_text("整个身体","Whole body")],@[@0,@1,@2],
  ^int{return vr_oot_body_mode();},^(int v){vr_oot_set_body_mode(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("第一人称 · 你的臂长（厘米）","First person · your arm (cm)"),nil,nil,^int{return vr_oot_arm_cm();},^(int v){vr_oot_set_arm_cm(v);});
  r.sliderMin=30;r.sliderMax=80;[rows addObject:r];}
 {TOTKSettingRow *r=settings_row(settings_text("第一人称 · 手部倾斜（度）","First person · hand tilt (degrees)"),nil,nil,^int{return vr_oot_hand_tilt();},^(int v){vr_oot_set_hand_tilt(v);});
  r.sliderMin=-60;r.sliderMax=60;[rows addObject:r];}
 /* the wrist calibration and its six fine-tunes (vr.md row 31, HookshotVR's "Calibrate wrists"; zeldaVR/gfx/oot_vr_wristcal_opts.h):
    the button records both controllers as they are held now; in the game, Menu held + A does the same */
 {TOTKSettingRow *r=[TOTKSettingRow new];r.title=settings_text("第一人称 · 手腕校准（双手前伸、掌心相对、拇指朝上，按“校准”；游戏里按住 Menu 再按 A）",
   "First person · wrist calibration (both hands ahead, palms facing, thumbs up, then Calibrate; in the game, hold Menu and press A)");
  r.text=^NSString *{return [NSString stringWithFormat:settings_text("左 %d / %d / %d，右 %d / %d / %d 度","left %d / %d / %d, right %d / %d / %d deg"),
   vr_oot_wrist_deg(0,0),vr_oot_wrist_deg(0,1),vr_oot_wrist_deg(0,2),vr_oot_wrist_deg(1,0),vr_oot_wrist_deg(1,1),vr_oot_wrist_deg(1,2)];};
  r.buttonTitle=settings_text("校准","Calibrate");r.buttonAction=^{vr_oot_wrist_calibrate("the VR page");settings_refresh_all();};
  [rows addObject:r];}
 {NSArray<NSString *> *wrist=@[settings_text("第一人称 · 左手腕 俯仰（度）","First person · left wrist pitch (degrees)"),settings_text("第一人称 · 左手腕 偏转（度）","First person · left wrist yaw (degrees)"),
   settings_text("第一人称 · 左手腕 翻转（度）","First person · left wrist roll (degrees)"),settings_text("第一人称 · 右手腕 俯仰（度）","First person · right wrist pitch (degrees)"),
   settings_text("第一人称 · 右手腕 偏转（度）","First person · right wrist yaw (degrees)"),settings_text("第一人称 · 右手腕 翻转（度）","First person · right wrist roll (degrees)")];
  for(int k=0;k<6;k++){const int side=k/3,axis=k%3;
   TOTKSettingRow *r=settings_row(wrist[(NSUInteger)k],nil,nil,^int{return vr_oot_wrist_deg(side,axis);},^(int v){vr_oot_set_wrist_deg(side,axis,v);});
   r.sliderMin=-180;r.sliderMax=180;[rows addObject:r];}}
 /* first person's eyes, legs, grips and what Link wears (rows 6, 12, 32, 34-37 of vr.md; totk_vr.m vr_oot_eye_cm and the rest) */
 {TOTKSettingRow *r=settings_row(settings_text("第一人称 · 眼睛高度（大人，厘米；小孩按比例；0 = 自动，同以前）","First person · eye height (adult, cm; a child's in proportion; 0 = automatic, as before)"),nil,nil,^int{return vr_oot_eye_cm();},^(int v){vr_oot_set_eye_cm(v);});
  r.sliderMin=0;r.sliderMax=200;[rows addObject:r];}
 [rows addObject:settings_row(settings_text("钻洞时视线降低","Crawl spaces: the eyes come down"),nil,nil,^int{return vr_oot_crawl();},^(int v){vr_oot_set_crawl(v);})];
 [rows addObject:settings_row(settings_text("钻洞时手臂用游戏的爬行姿势","Crawl spaces: the arms take the game's crawl pose"),nil,nil,^int{return vr_oot_crawl_pose();},^(int v){vr_oot_set_crawl_pose(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("钻洞时的眼睛高度（厘米，0 = 游戏自己的）","Crawl eye height (cm, 0 = the game's own)"),nil,nil,^int{return vr_oot_crawl_cm();},^(int v){vr_oot_set_crawl_cm(v);});
  r.sliderMin=0;r.sliderMax=50;[rows addObject:r];}
 [rows addObject:settings_row(settings_text("第一人称 · 腿（往哪走就怎么迈步）","First person · legs (stepping the way you go)"),nil,nil,^int{return vr_oot_legs();},^(int v){vr_oot_set_legs(v);})];
 [rows addObject:settings_row(settings_text("拿东西时的手指","Fingers on what a hand holds"),@[settings_text("游戏自己的握法","The game's own grip"),settings_text("跟着扳机和握把","Follow the trigger and grip")],@[@1,@0],
  ^int{return vr_oot_held_grip();},^(int v){vr_oot_set_held_grip(v);})];
 [rows addObject:settings_row(settings_text("外衣、手套、手镯跟着 VR 手臂","Tunics, gauntlets, the bracelet on the VR arms"),nil,nil,^int{return vr_oot_wear();},^(int v){vr_oot_set_wear(v);})];
 [rows addObject:settings_row(settings_text("第一人称不画身上戴的（袋子、靴子、面具）","First person leaves out what he wears (bags, boots, masks)"),nil,nil,^int{return vr_oot_worn();},^(int v){vr_oot_set_worn(v);})];
 [rows addObject:settings_row(settings_text("左手模式（持剑手换左手）","Left-handed (the sword in the left hand)"),nil,nil,^int{return vr_oot_left_handed();},^(int v){vr_oot_set_left_handed(v);})];
 /* the sword's hits (user 2026-11-23: "只要 模型剑 碰到怪物 就算击中"; totk_vr.m vr_oot_blade) */
 [rows addObject:settings_row(settings_text("剑的命中","The sword's hits"),@[settings_text("剑刃挥到哪里就打中哪里","Where the blade goes"),settings_text("挥剑 = 按攻击键","A swing presses the attack button")],@[@1,@0],
  ^int{return vr_oot_blade();},^(int v){vr_oot_set_blade(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("挥剑 · 剑刃速度（0.1 米/秒）","A swing · blade speed (0.1 m/s)"),nil,nil,^int{return vr_oot_swing_speed();},^(int v){vr_oot_set_swing_speed(v);});
  r.sliderMin=10;r.sliderMax=60;[rows addObject:r];}
 {TOTKSettingRow *r=settings_row(settings_text("挥剑 · 挥动距离（厘米）","A swing · how far (cm)"),nil,nil,^int{return vr_oot_swing_arc();},^(int v){vr_oot_set_swing_arc(v);});
  r.sliderMin=10;r.sliderMax=60;[rows addObject:r];}
 settings_vr_gear_rows(rows);
 /* the items held in the hands, first person (vr.md rows 63-67; games/oot/runtime/oot_vr_hand_items.h) */
 [rows addObject:settings_row(settings_text("钩爪拿在手里（握把取出，扳机瞄准、松开发射）","Hookshot in the hand (grip takes it, trigger aims, let go fires)"),nil,nil,^int{return vr_oot_hookshot_hands();},^(int v){vr_oot_set_hookshot_hands(v);})];
 [rows addObject:settings_row(settings_text("回旋镖拿在手里（握把取出，扳机瞄准、松开扔出）","Boomerang in the hand (grip takes it, trigger aims, let go throws)"),nil,nil,^int{return vr_oot_boomerang_hands();},^(int v){vr_oot_set_boomerang_hands(v);})];
 [rows addObject:settings_row(settings_text("回旋镖 · 用什么瞄准","Boomerang · aim with"),@[settings_text("拿镖的手","The hand holding it"),settings_text("空着的手","The empty hand"),settings_text("头显","The headset")],@[@0,@1,@2],
  ^int{return vr_oot_boomerang_throw();},^(int v){vr_oot_set_boomerang_throw(v);})];
 [rows addObject:settings_row(settings_text("炸弹拿在手里（握把取出，扳机点火）","Bombs in the hands (grip takes one, trigger lights it)"),nil,nil,^int{return vr_oot_bomb_hands();},^(int v){vr_oot_set_bomb_hands(v);})];
 [rows addObject:settings_row(settings_text("炸弹 · 怎么扔","Bombs · throwing"),@[settings_text("松开握把就扔","Let go of the grip"),settings_text("再握一次才扔","Squeeze again")],@[@0,@1],
  ^int{return vr_oot_bomb_throw_mode();},^(int v){vr_oot_set_bomb_throw_mode(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("炸弹 · 扔的力度（%）","Bombs · throw strength (%)"),nil,nil,^int{return vr_oot_bomb_strength();},^(int v){vr_oot_set_bomb_strength(v);});
  r.sliderMin=50;r.sliderMax=400;[rows addObject:r];}
 [rows addObject:settings_row(settings_text("炸弹 · 隔空抓（张开手对着它，再握）","Bombs · pull from afar (open palm at it, then grip)"),nil,nil,^int{return vr_oot_bomb_pull();},^(int v){vr_oot_set_bomb_pull(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("炸弹 · 隔空抓的距离（分米）","Bombs · pull reach (dm)"),nil,nil,^int{return vr_oot_bomb_reach_dm();},^(int v){vr_oot_set_bomb_reach_dm(v);});
  r.sliderMin=10;r.sliderMax=80;[rows addObject:r];}
 {TOTKSettingRow *r=settings_row(settings_text("炸弹 · 隔空抓的角度（度）","Bombs · pull aim (degrees)"),nil,nil,^int{return vr_oot_bomb_cone();},^(int v){vr_oot_set_bomb_cone(v);});
  r.sliderMin=3;r.sliderMax=45;[rows addObject:r];}
 [rows addObject:settings_row(settings_text("炸弹 · 炸弹花（要哥隆手镯）","Bombs · Bomb Flowers (with the Goron's Bracelet)"),nil,nil,^int{return vr_oot_bomb_flowers();},^(int v){vr_oot_set_bomb_flowers(v);})];
 [rows addObject:settings_row(settings_text("瓶子拿在手里（握把取出，扳机使用）","Bottles in the hand (grip takes it out, trigger uses it)"),nil,nil,^int{return vr_oot_bottle_hands();},^(int v){vr_oot_set_bottle_hands(v);})];
 [rows addObject:settings_row(settings_text("德库木棒握把取出（松手收起）","Deku Stick taken by a grip (let go puts it away)"),nil,nil,^int{return vr_oot_stick_hands();},^(int v){vr_oot_set_stick_hands(v);})];
 /* hearts, magic and rupees on the back of the wrist, looked at as a watch (zeldaVR/gfx/oot_vr_wrist_draw.h) */
 [rows addObject:settings_row(settings_text("手腕面板（抬起手腕看心、魔力、卢比）","Wrist panel (hearts, magic, rupees on the wrist)"),nil,nil,^int{return vr_oot_wrist();},^(int v){vr_oot_set_wrist(v);})];
 [rows addObject:settings_row(settings_text("手腕面板 · 大小","Wrist panel · size"),@[settings_text("小","Small"),settings_text("中","Medium"),settings_text("大","Large")],@[@0,@1,@2],
  ^int{return vr_oot_wrist_size();},^(int v){vr_oot_set_wrist_size(v);})];
 [rows addObject:settings_row(settings_text("手腕面板 · 哪只手腕","Wrist panel · which wrist"),@[settings_text("不拿剑的那只","The one without the sword"),settings_text("两只都行（看哪只就在哪只）","Either (the one looked at)")],@[@0,@1],
  ^int{return vr_oot_wrist_any();},^(int v){vr_oot_set_wrist_any(v);})];
 /* the item wheel: what Link owns in a ring before the player, chosen with the right stick (zeldaVR/gfx/oot_vr_wheel_draw.h) */
 [rows addObject:settings_row(settings_text("道具轮盘（按住左摇杆 + A 打开，右摇杆选）","Item wheel (left stick pressed + A, right stick chooses)"),nil,nil,^int{return vr_oot_wheel();},^(int v){vr_oot_set_wheel(v);})];
 [rows addObject:settings_row(settings_text("道具轮盘 · 在哪里打开","Item wheel · where it opens"),@[settings_text("面前","Before the eyes"),settings_text("右手上方","Over the right hand")],@[@0,@1],
  ^int{return vr_oot_wheel_hand();},^(int v){vr_oot_set_wheel_hand(v);})];
 settings_vr_menu_rows(rows);    /* the VR menu in the headset, the big screen's drag: settings_vr_menu.h */
 settings_vr_scene_rows(rows);   /* scenes (cutscenes, item gets, re-align) and the ocarina in the hands: settings_vr_scene.h */
 [rows addObject:settings_row(settings_text("瞄准准星（弹弓、弓）","Aim mark (slingshot, bow)"),nil,nil,^int{return vr_oot_reticle();},^(int v){vr_oot_set_reticle(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("瞄准准星的大小（%）","Aim mark size (%)"),nil,nil,^int{return vr_oot_reticle_size();},^(int v){vr_oot_set_reticle_size(v);});
  r.sliderMin=40;r.sliderMax=300;[rows addObject:r];}
 /* the bow and the slingshot in the two hands (zeldaVR/gfx/oot_vr_bow_ctl.h; off by default: the play players have now) */
 [rows addObject:settings_row(settings_text("弓、弹弓 · 握把拿起和拿着（松手收起）","Bow, slingshot · a grip takes and holds it (letting go puts it away)"),nil,nil,^int{return vr_oot_bow_grip();},^(int v){vr_oot_set_bow_grip(v);})];
 [rows addObject:settings_row(settings_text("弓、弹弓 · 用什么抓弦","Bow, slingshot · what grabs the string"),@[settings_text("扳机或握把","Trigger or grip"),settings_text("扳机","Trigger"),settings_text("握把","Grip"),settings_text("不抓弦（道具键拉弓发射，同以前）","No string (the item button draws and shoots, as before)")],@[@0,@1,@2,@3],
  ^int{return vr_oot_string_input();},^(int v){vr_oot_set_string_input(v);})];
 {TOTKSettingRow *r=settings_row(settings_text("弓的大小（%）","Bow size (%)"),nil,nil,^int{return vr_oot_bow_size();},^(int v){vr_oot_set_bow_size(v);});
  r.sliderMin=80;r.sliderMax=200;[rows addObject:r];}
 {TOTKSettingRow *r=settings_row(settings_text("火、冰、光之箭的效果（%）","Fire, ice and light arrow effects (%)"),nil,nil,^int{return vr_oot_arrow_fx();},^(int v){vr_oot_set_arrow_fx(v);});
  r.sliderMin=0;r.sliderMax=100;[rows addObject:r];}
 {TOTKSettingRow *r=settings_row(settings_text("HUD 面板的宽度（度）","HUD panel width (degrees)"),nil,nil,^int{return vr_oot_hud_deg();},^(int v){vr_oot_set_hud_deg(v);});
  r.sliderMin=30;r.sliderMax=100;[rows addObject:r];}
 {TOTKSettingRow *r=settings_row(settings_text("标题、菜单、过场屏幕的宽度（度）","Title, menu and cutscene screen width (degrees)"),nil,nil,^int{return vr_oot_screen_deg();},^(int v){vr_oot_set_screen_deg(v);});
  r.sliderMin=60;r.sliderMax=160;[rows addObject:r];}
 settings_vr_window_rows(rows);   /* the screens' shape: the curved screen or a window (settings_vr_window.h) */
 [rows addObject:settings_row(settings_text("调试 · 在手柄位置画小方块","Debug · a mark at each controller"),nil,nil,^int{return vr_oot_hand_marks();},^(int v){vr_oot_set_hand_marks(v);})];
 /* the comfort ring: a dark ring that narrows the view while it moves in a way the head did not (first person) */
 {NSArray<NSString *> *causes=@[settings_text("舒适暗角 · 走动时","Comfort ring · while walking"),settings_text("舒适暗角 · 转身时","Comfort ring · while turning"),
   settings_text("舒适暗角 · 跳下、下落时","Comfort ring · in the air"),settings_text("舒适暗角 · 被游戏带着移动时","Comfort ring · when the game moves you")];
  for(int cause=0;cause<4;cause++)[rows addObject:settings_row(causes[(NSUInteger)cause],@[settings_text("关","Off"),settings_text("弱","Low"),settings_text("中","Medium"),settings_text("强","High")],@[@0,@1,@2,@3],
   ^int{return vr_oot_vignette(cause);},^(int v){vr_oot_set_vignette(cause,v);})];}
#else
 [rows addObject:settings_row(settings_text("立体（左右眼轮流渲染）","Stereo (the eyes rendered in turn)"),nil,nil,^int{return vr_afr();},^(int v){vr_set_afr(v);})];
#endif
 {TOTKSettingRow *r=settings_row(settings_text("立体 · 两眼间距（%）","Stereo · eye distance (%)"),nil,nil,^int{return vr_ipd_pct();},^(int v){vr_set_ipd_pct(v);});
  r.sliderMin=30;r.sliderMax=200;[rows addObject:r];}
 [rows addObject:settings_row(settings_text("体感操作（挥剑、举盾、拉弓、手势）","Motion controls (swing, shield, bow, gestures)"),nil,nil,^int{return vr_motion();},^(int v){vr_set_motion(v);})];
 [rows addObject:settings_row(settings_text("转身方式","Turning"),@[settings_text("平滑","Smooth"),settings_text("分段（小）","Snap (small)"),settings_text("分段（中）","Snap (medium)"),settings_text("分段（大）","Snap (large)")],
  @[@0,@120,@200,@300],^int{return vr_snap_ms();},^(int v){vr_set_snap_ms(v);})];
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
 [rows addObject:settings_row(settings_text("平滑转身的速度","Smooth turning speed"),@[settings_text("慢（每秒 60 度）","Slow (60 degrees a second)"),settings_text("中（每秒 120 度）","Medium (120 degrees a second)"),
   settings_text("快（每秒 180 度）","Fast (180 degrees a second)"),settings_text("很快（每秒 240 度）","Very fast (240 degrees a second)")],@[@60,@120,@180,@240],
  ^int{return vr_oot_turn_speed();},^(int v){vr_oot_set_turn_speed(v);})];
 [rows addObject:settings_row(settings_text("第一人称 · 右摇杆上推 = 跳","First person · right stick up jumps"),nil,nil,^int{return vr_oot_stick_jump();},^(int v){vr_oot_set_stick_jump(v);})];
 [rows addObject:settings_row(settings_text("第一人称 · 单击左摇杆 = 游戏的快速选择","First person · a left stick click opens the game's quick select"),nil,nil,^int{return vr_oot_quick_select();},^(int v){vr_oot_set_quick_select(v);})];
 [rows addObject:settings_row(settings_text("第一人称 · 左摇杆往哪走","First person · the left stick walks"),@[settings_text("往头看的方向","Where the head looks"),settings_text("往身体朝的方向","Where the body faces")],@[@1,@0],
  ^int{return vr_oot_move_head();},^(int v){vr_oot_set_move_head(v);})];
#endif
 static const int sizes[][2]={{1344,1408},{1680,1760},{1920,2048},{2048,2208}};
 NSArray<NSString *> *names=@[settings_text("1344×1408（流畅，72 帧）","1344×1408 (smooth, 72 Hz)"),
  settings_text("1680×1760（推荐，72 帧）","1680×1760 (recommended, 72 Hz)"),
  settings_text("1920×2048（更清楚，约 60 帧）","1920×2048 (sharper, about 60 Hz)"),
  settings_text("2048×2208（最清楚，约 54 帧）","2048×2208 (sharpest, about 54 Hz)")];
 NSString *title=settings_text("VR 设置 · 分辨率（每眼）","VR · resolution (per eye)");
 if(!vr_streamer_managed()){int w=0,h=0;vr_resolution(&w,&h);
  [rows addObject:settings_fixed(title,w>0?[NSString stringWithFormat:@"%d×%d",w,h]:settings_text("未连接","not connected"))];return;}
 [rows addObject:settings_row(title,names,@[@0,@1,@2,@3],^int{int w=0,h=0;vr_resolution(&w,&h);
   for(int i=0;i<4;i++)if(sizes[i][0]==w&&sizes[i][1]==h)return i;return -1;},
  ^(int v){if(v>=0&&v<4)vr_set_resolution(sizes[v][0],sizes[v][1]);})];
}

/* Ambient occlusion: off, or the shadow pre-pass's AO with strength and radius both scaled (1.5x is the PR's tested
   level), applied at once. A run whose shaders carry no parameters (TOTK_SSAO=0) shows its one value. */
static TOTKSettingRow *settings_ssao_row(void) {
 NSString *t=settings_text("环境光遮蔽增强","Stronger ambient occlusion");
#ifndef SETTINGS_SSAO
 return settings_fixed(t,settings_text("这个版本没有","Not in this version"));
#else
 if(dm_gfx_ssao_locked())return settings_fixed(t,settings_text("由 TOTK_SSAO 设置","Set by TOTK_SSAO"));
 if(!dm_gfx_ssao_live())return settings_fixed(t,settings_text("关（游戏原样）","Off (as the game has it)"));
 NSMutableArray<NSNumber *> *values=[@[@0,@150,@200,@300] mutableCopy];
 if(![values containsObject:@(settingsSsao)]){[values addObject:@(settingsSsao)];[values sortUsingSelector:@selector(compare:)];}
 NSMutableArray<NSString *> *choices=[NSMutableArray array];
 for(NSNumber *v in values)[choices addObject:v.intValue?[NSString stringWithFormat:@"%g×",v.intValue/100.0]:settings_text("关（游戏原样）","Off (as the game has it)")];
 return settings_row(t,choices,values,^int{return settingsSsao;},^(int v){
  settingsSsao=v;dm_gfx_ssao_set(v);
  if(v)settings_save_int("ssao.txt",v,"ambient occlusion");else runtime_setting_save("ssao.txt","off","ambient occlusion");});
#endif
}
/* The effects page: the two distances (1.4.3), then a switch per effect (a greyed "not in this version" when the game's
   shaders are not the ones the switches know). */
static TOTKSettingRow *settings_botw_shadow_row(void);   /* below: Breath of the Wild 1.9.0's, greyed elsewhere */
static TOTKSettingRow *settings_botw_fov_row(void);      /* below: Breath of the Wild 1.9.0's, greyed elsewhere */
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#import <AVFAudio/AVFAudio.h>
/* The microphone (runtime/audio_input.h; user 2026-11-20, the Mac only, off by default): saved in microphone.txt, read by
   the launcher (app/launcher.m microphone_setting). The game lists its input device when its audio starts, so the switch
   takes effect at the next start; turning it on asks macOS for access now if it never has, so the next start does not
   stop at the question. The game's own "Ocarina Mic Input" option is the other half. */
static int settings_oot_mic_on(void){int v;return settings_read_int("microphone.txt",&v)&&v==1;}
#include "audio_input.h"
#include "oot_touchpad_guide.h"
static TOTKSettingRow *settings_oot_mic_row(void);   /* below */

@interface OotTouchpadRow : TOTKSettingRow
@end
@implementation OotTouchpadRow
-(void)refresh{[(OotTouchpadMap *)self.control showTouch:runtime_oot_touchpad_preview()];}
@end
static void settings_ocarina_tick(NSArray<TOTKSettingRow *> *rows){
 /* A released finger (zone 0) still has a pad. Rebuild only on a connection
    change, so the page height and controller navigation follow the visible rows. */
 RuntimeOotTouchpadPreview touch=runtime_oot_touchpad_preview();
 OotTouchpadMap *map=nil;
 for(TOTKSettingRow *r in rows)if([r isKindOfClass:OotTouchpadRow.class]){map=(OotTouchpadMap *)r.control;break;}
 if((map!=nil)!=(touch.zone>=0)){settings_rebuild();return;}
 [map showTouch:touch];
}

/* Use the space between the short song names and Play for the fingerings. */
@interface OotSongRow : TOTKSettingRow
@property(nonatomic) const OotSong *song;
@end
@implementation OotSongRow
-(void)refresh{
 if(!self.textLabel||self.textLabel.hidden)return;
 self.textLabel.hidden=YES;
 NSView *band=self.control.superview;
 NSRect frame=NSMakeRect(142,0,NSMinX(self.control.frame)-150,NSHeight(band.bounds));
 OotFingeringView *guide=[[OotFingeringView alloc] initWithFrame:frame];
 guide.song=self.song;guide.toolTip=self.textLabel.stringValue;
 [guide setAccessibilityElement:YES];guide.accessibilityRole=NSAccessibilityStaticTextRole;guide.accessibilityLabel=guide.toolTip;
 [band addSubview:guide];
}
@end

static void settings_oot_ocarina_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 [rows addObject:settings_oot_mic_row()];   /* the microphone switch heads the page (user 2026-11-20: "放在 陶笛tab里") */
 BOOL touchpad=runtime_oot_touchpad_preview().zone>=0;
 if(touchpad){
  [rows addObject:settings_row(settings_text("DualSense 触控板吹陶笛（无需麦克风）","DualSense touchpad ocarina (no mic needed)"),nil,nil,
   ^int{return runtime_oot_touchpad_enabled();},
   ^(int v){runtime_oot_touchpad_set(v);settings_save_int("ocarina-touchpad.txt",v,"touchpad ocarina");})];
  OotTouchpadRow *map=[OotTouchpadRow new];map.extraRows=3;
  map.control=[[OotTouchpadMap alloc] initWithFrame:NSZeroRect];
  [rows addObject:map];
 }
 TOTKSettingRow *state=[TOTKSettingRow new];state.title=@"";state.fullWidthText=YES;
 state.text=^NSString *{
  if(!dm_audio_input_available())return touchpad
   ?settings_text("跟着颜色轻触，每组三个音吹两遍。自动播放需开启麦克风并重启游戏。","Play each group twice. For autoplay, enable the microphone and restart.")
   :settings_text("麦克风没开：打开上面的“麦克风吹陶笛”，再重开游戏","The microphone is off: turn on the switch above, then start the game again");
  if(dm_audio_input_playing())return settings_text("正在播放…","Playing…");
  if(!dm_audio_input_listening())return settings_text("游戏没在听：拿出陶笛（游戏选项里也要开 Ocarina Mic Input）","The game is not listening: take out the ocarina (with the game's Ocarina Mic Input on)");
  return settings_text("游戏在听：点“播放”把曲子吹给它","The game is listening: press Play");};
 [rows addObject:state];
 for(NSUInteger i=0;i<sizeof oot_songs/sizeof *oot_songs;i++){
  const OotSong *song=&oot_songs[i];
  TOTKSettingRow *r;
  if(touchpad){OotSongRow *row=[OotSongRow new];row.song=song;r=row;}
  else r=[TOTKSettingRow new];
  r.title=@(TOTK_UI(song->zh,song->en));
  NSString *guide=touchpad?oot_fingering(song):oot_score(song);
  r.text=^NSString *{return guide;};r.buttonTitle=settings_text("播放","Play");
  r.buttonAction=^{
   double hz[6];for(int j=0;j<6;j++)hz[j]=oot_notes[song->phrase[j%3]].hz;
   dm_audio_input_play_notes(hz,6,0.45,0.1);settings_refresh_all();
  };
  [rows addObject:r];
 }
}
/* The 模型选择 page (user 2026-12-04: "放在 设置里 新tab 叫 模型选择 点击选中 实时换"): the characters of the community mod OoT
   Character Select (its code and data on the Launcher's Mods page), by the names its own menu shows: model-names.json in
   the mods folder, which the Mods page's Apply writes from the mod's message file and picker graph
   (games/oot/scripts/model_names.py): each slot's name and the number the mod's picker stores for it, which is not
   the slot (number 1 is hidden; 2026-12-04, storing the slot asked for a model no file has and the swap stayed black).
   Picking one closes the panel and swaps the field Link at once, through the mod's own swap (oot_model_select.h). */
#include "oot_model_select.h"
static void settings_show(int open);   /* settings_panel.h: the panel closes before the game gets the − menu */
/* names[i] and the number its slot stores, numbers[i]; both empty unless the list holds as many numbers as names */
#include "character_install.h"   /* 一键安装 on the 模型选择 page */
#include "warp_page.h"   /* the 瞬移 page */
static void settings_oot_model_list(NSArray<NSString *> **names, NSArray<NSNumber *> **numbers) {
 *names=@[];*numbers=@[];
 const char *mods=getenv("TOTK_ROMFS_MODS");
 if(!mods||!*mods)return;
 NSData *data=[NSData dataWithContentsOfFile:[@(mods) stringByAppendingPathComponent:@"model-names.json"]];
 NSDictionary *json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
 NSArray *n=[json isKindOfClass:NSDictionary.class]?json[@"names"]:nil, *v=[json isKindOfClass:NSDictionary.class]?json[@"numbers"]:nil;
 if(![n isKindOfClass:NSArray.class]||![v isKindOfClass:NSArray.class]||n.count!=v.count)return;
 for(NSUInteger i=0;i<n.count;i++)if(![n[i] isKindOfClass:NSString.class]||![v[i] isKindOfClass:NSNumber.class])return;
 *names=n;*numbers=v;
}
static void settings_oot_model_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 NSArray<NSString *> *names;NSArray<NSNumber *> *numbers;settings_oot_model_list(&names,&numbers);
 TOTKSettingRow *state=[TOTKSettingRow new];state.title=@"";state.fullWidthText=YES;
 state.text=^NSString *{
  const int now=oot_model_current();
  if(now<0)return settings_oot_charsel_line();   /* character_install.h: what the install row's button does, or how it goes */
  if(!names.count)return settings_text("没找到角色名单：到 Launcher 的“模组”页再“应用模组”一次（名单和编号读不出来时不给名单，免得选错）",
                                      "No character list: apply the mods again on the Launcher's Mods page (no list when its names and numbers cannot be read)");
  const NSUInteger slot=[numbers indexOfObject:@(now)];
  NSString *who=slot!=NSNotFound?names[slot]:[NSString stringWithFormat:@"#%d",now];
  return [NSString stringWithFormat:settings_text("现在是：%@（选一个角色，关掉设置后马上换上）","Now: %@ (pick a character: you become it as the panel closes)"),who];};
 [rows addObject:state];
 if(oot_model_current()<0){[rows addObject:settings_oot_charsel_row()];return;}   /* character_install.h */
 if(!names.count)return;
 [rows addObject:settings_row(settings_text("角色","Character"),names,numbers,
  ^int{const int now=oot_model_current();return now<0?0:now;},
  ^(int v){if(oot_model_pick(v)==0)settings_show(0);else settings_refresh_all();})];
}
static TOTKSettingRow *settings_oot_mic_row(void) {
 return settings_row(settings_text("麦克风吹陶笛（下次启动生效；游戏里也要开 Ocarina Mic Input）","Play the ocarina into the microphone (from the next start; also turn on the game's Ocarina Mic Input)"),nil,nil,
  ^int{return settings_oot_mic_on();},
  ^(int v){settings_save_int("microphone.txt",v?1:0,"microphone");
   if(v&&AVAudioApplication.sharedInstance.recordPermission==AVAudioApplicationRecordPermissionUndetermined)
    [AVAudioApplication requestRecordPermissionWithCompletionHandler:^(BOOL granted){fprintf(stderr,"[ns2-audio] audio input: macOS access %s\n",granted?"granted":"refused");}];});
}
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* The upscaler at the end of the frame is always MetalFX on the Mac (oot_net_bypass.inc: in place of the game's own network).
   Not a setting any more (user 2026-12-08: "默认 metalfx， 去掉这行 不能调整了"); graphics-net-bypass.txt is no longer read.
   OOT_NET_BYPASS=0 and "flag net_bypass 0" keep the game's network for a test. */
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* The end-of-frame network at a native resolution is always skipped on the Mac (oot_net_bypass.inc, net_copy: the picture is
   copied to the canvas; measured 2026-11-10 at native 1080p: 44 -> 48 fps). Not a setting any more (user 2026-12-08: "跳过是默认
   这里去掉 不能修改"); graphics-net-copy.txt is no longer read. OOT_NET_COPY=0 and "flag net_copy 0" keep the network for a test. */
/* The game's own quality profile: told it is docked or handheld (runtime/services.c). Handheld draws less vegetation
   (grass 500 threadgroups a draw against 1,231 docked); measured 2026-11-10 at native 1080p, switched in one game (n90i):
   44 -> 52 fps. In force at once (the game gets the "operation mode changed" notification a Switch sends when it is taken
   off the dock); the resolution stays the row above's. Saved in graphics-profile.txt; TOTK_OPERATION_MODE in the
   environment or the launcher's default (the mode of the start, with the handheld controller) is left alone. */
extern void runtime_operation_mode_choose(int docked,int notify); extern int runtime_operation_mode_docked(void);
static TOTKSettingRow *settings_oot_profile_row(void) {
 return settings_row(settings_text("画质档位","Quality profile"),@[settings_text("底座","Docked"),settings_text("掌机（植被较少，更快，默认）","Handheld (less vegetation, faster, default)")],@[@0,@1],
  ^int{return !runtime_operation_mode_docked();},^(int v){runtime_operation_mode_choose(!v,1);settings_save_int("graphics-profile.txt",v,"quality profile");});
}
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* Resolution (the 3D's size) and Upscale to (the canvas, where MetalFX takes it and the UI is drawn), in force at once: two
   rows as Tears of the Kingdom has them, in place of one list of fixed pairs. MetalFX has no switch of its own: "Off" is
   the render size as it is. */
static void settings_oot_picture_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 NSMutableArray<NSString *> *sizes=[NSMutableArray array];NSMutableArray<NSNumber *> *renders=[NSMutableArray array];
 for(int i=0;i<OOT_UP_RENDERS;i++){unsigned h=oot_up_renders[i].h;
  [sizes addObject:h==1440?settings_text("2K（2560×1440）","2K (2560×1440)"):h==2160?settings_text("4K（3840×2160）","4K (3840×2160)"):[NSString stringWithFormat:@"%up",h]];
  [renders addObject:@(i)];}
 TOTKSettingRow *size=settings_stops(settings_text("分辨率","Resolution"),sizes,renders,^int{return settingsOotRender;},^(int v){
  settings_oot_pick(v,settingsOotTarget);dispatch_async(dispatch_get_main_queue(),^{settings_rebuild_in_place();});});   /* Upscale to's stops follow the render size */
 size.enabled=^BOOL{return !settingsWindowRes;};   /* 自适应窗口分辨率 on: the window decides */
 [rows addObject:size];
 uint32_t stops[OOT_UP_STOPS];unsigned n=oot_up_stops(settingsOotRender,stops);
 NSString *title=settings_text("MetalFX 放大到","Upscale to (MetalFX)");
 if(n<2){[rows addObject:settings_fixed(title,settings_on_off(0))];return;}   /* 4K: nothing larger */
 NSMutableArray<NSString *> *names=[NSMutableArray array];NSMutableArray<NSNumber *> *values=[NSMutableArray array];
 for(unsigned i=0;i<n;i++){unsigned w,h;mfx_target_unpack(stops[i],&w,&h);
  [names addObject:stops[i]==OOT_UP_OFF?settings_on_off(0):stops[i]==OOT_UP_WINDOW?settings_text("窗口","Window"):[NSString stringWithFormat:@"%u×%u",w,h]];
  [values addObject:@((int)stops[i])];}
 TOTKSettingRow *to=settings_stops(title,names,values,^int{return (int)settingsOotTarget;},^(int v){settings_oot_pick(settingsOotRender,(uint32_t)v);});
 to.enabled=^BOOL{return !settingsWindowRes;};
 [rows addObject:to];
}
#endif
static NSArray<TOTKSettingRow *> *settings_effect_rows(void) {   /* other versions: the page says so */
 NSString *none=settings_text("这个版本没有","Not in this version");
 NSArray<TOTKSettingRow *> *rows=@[settings_botw_shadow_row(),settings_fixed(settings_text("景深","Depth of field"),none),settings_botw_fov_row(),settings_fixed(settings_text("FXAA 抗锯齿","FXAA anti-aliasing"),none),settings_fixed(settings_text("锐化","Sharpening"),none),settings_fixed(settings_text("模型细节距离（LOD）","Model detail distance (LOD)"),none),settings_fixed(settings_text("渲染距离","Render distance"),none),
          settings_fixed(settings_text("效果开关","Effect switches"),none)];
 return rows;
}
/* Anisotropic filtering: off (the game's 1x) to 16x for the material textures, in force at once (dm_gfx_aniso_set makes
   the game's samplers again with the new level). */
static TOTKSettingRow *settings_aniso_row(void) {
 NSString *t=settings_text("各向异性过滤","Anisotropic filtering");
 NSString *(^text)(int)=^NSString *(int v){return v<=1?settings_text("关（游戏原样）","Off (as the game has it)"):[NSString stringWithFormat:@"%d×",v];};
 if(dm_gfx_aniso_locked())return settings_fixed(t,text(dm_gfx_aniso()));
 return settings_row(t,@[text(0),text(2),text(4),text(8),text(16)],@[@0,@2,@4,@8,@16],^int{return dm_gfx_aniso()<=1?0:dm_gfx_aniso();},^(int v){
  dm_gfx_aniso_set(v);settings_save_int("graphics-aniso.txt",v,"anisotropic filtering");});
}
/* The effects page's "Reset to defaults" (user 2026-10-30): every row of the page back to the game's own, its file removed;
   a row the environment decides stays. */
static void settings_effects_reset(void) {
 if(!getenv("TOTK_TAA")){taa_set(0);runtime_setting_remove("graphics-taa.txt");}
#ifdef SETTINGS_SSAO
 if(!dm_gfx_ssao_locked()&&dm_gfx_ssao_live()){settingsSsao=0;dm_gfx_ssao_set(0);runtime_setting_remove("ssao.txt");}
#endif
 if(!dm_gfx_aniso_locked()){dm_gfx_aniso_set(0);runtime_setting_remove("graphics-aniso.txt");}
 fprintf(stderr,"[totk] settings: the effects page back to the defaults\n");
}
/* Sun shadows (Breath of the Wild 1.9.0, botw_shadow_res.h): the game's sizes or 2048 per cascade. The game sizes its map
   once, at the start, so the row shows and saves the next launch's choice, never this run's. Where the patch does not act
   (the iOS export's run) the row offers nothing to save. On the effects page of the other versions (TOTK 1.4.3 has its own). */
static TOTKSettingRow *settings_botw_shadow_row(void) {
 NSString *t=settings_text("阴影分辨率","Shadow resolution");
 return settings_fixed(t,settings_text("这个版本没有","Not in this version"));
}
/* The field of view (Breath of the Wild 1.9.0, botw_fov.h): as 1.4.3's row, in hundredths of the game's own, at once; from
   1x up only (1x to 1.5x is the useful range, PR #1575). A file or TOTK_FOV_SCALE value outside it is still shown. */
static TOTKSettingRow *settings_botw_fov_row(void) {
 NSString *t=settings_text("视野（FOV）","Field of view (FOV)");
 return settings_fixed(t,settings_text("这个版本没有","Not in this version"));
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
  ^int{return fpsGraphEnabled;},^(int v){fpsGraphEnabled=v;runtime_shared_setting_save("fps-graph.txt",v?"on":"off","FPS graph");[(TOTKFpsGraph *)fpsGraphBox setEnabled:v];[(TOTKHudBox *)hudBox refresh];})];
 NSMutableArray<NSString *> *lockChoices=[NSMutableArray array];
 NSMutableArray<NSNumber *> *lockValues=[NSMutableArray array];
 for(unsigned i=0;i<TOTK_FPS_LIMIT_COUNT;i++){
  int fps=totk_fps_limits[i];
  [lockChoices addObject:fps?[NSString stringWithFormat:@(TOTK_UI("%d 帧","%d fps")),fps]:settings_on_off(0)];
  [lockValues addObject:@(fps)];
 }
 if(getenv("TOTK_MFX"))[rows addObject:settings_fixed(settings_text("锁帧","Frame lock"),settings_text("由 TOTK_MFX 设置","Set by TOTK_MFX"))];
 else { [rows addObject:settings_row(settings_text("锁帧","Frame lock"),lockChoices,lockValues,
  ^int{return nvn_fps_lock();},^(int v){nvn_fps_lock_set(v);if(v)dm_gfx_set_flag("mfx_interp",MFX_OFF);settings_save_frame();})]; }
 [rows addObject:settings_row(settings_text("补帧（MetalFX）","Frame interpolation (MetalFX)"),
  @[settings_on_off(0),@"30+30",@"40+40",@"50+50",@"60+60",settings_text("不限帧","Unlimited")],
  @[@(MFX_OFF),@(MFX_30),@(MFX_40),@(MFX_50),@(MFX_60),@(MFX_MAX)],
  ^int{return mfx_requested();},^(int v){dm_gfx_set_flag("mfx_interp",v);if(v!=MFX_OFF)nvn_fps_lock_set(0);settings_save_frame();})];   /* HDR stays as it is: MetalFX makes HDR frames then (totk_mfx.m) */
 /* GPU keep-alive, the Tears of the Kingdom panel's row and file (gpu-keepalive.txt, shared by the games): an M4 Max keeps
    60+60 with it off, its GPU 63 to 70 % busy instead of 94 %. */
 {NSString *t=settings_text("GPU 保活（防降频，更热更耗电）","GPU keep-alive (holds the clock up; hotter, more power)");
  if(dm_gfx_keepalive_locked())[rows addObject:settings_fixed(t,settings_on_off(dm_gfx_keepalive()))];
  else [rows addObject:settings_row(t,nil,nil,^int{return dm_gfx_keepalive();},
   ^(int v){dm_gfx_keepalive_set(v);runtime_shared_setting_save("gpu-keepalive.txt",v?"on":"off","GPU keep-alive");})];}
 int modes=runtime_output_modes();
 NSMutableArray<NSString *> *res=[NSMutableArray array];NSMutableArray<NSNumber *> *resModes=[NSMutableArray array];
 static const int order[]={OUTPUT_MODE_720P,OUTPUT_MODE_720P_METALFX,OUTPUT_MODE_OFF,OUTPUT_MODE_METALFX,OUTPUT_MODE_NATIVE,OUTPUT_MODE_NATIVE_METALFX,OUTPUT_MODE_NATIVE_4K,OUTPUT_MODE_NATIVE_5K,
  OUTPUT_MODE_NATIVE_4K_METALFX,OUTPUT_MODE_NATIVE_6K};   /* the last two: VR only (game_patches_v143.c vr_big_mode) */
 for(unsigned i=0;i<sizeof order/sizeof *order;i++){
  int m=order[i];if(!(modes&1<<m))continue;unsigned nw=0,nh=0;runtime_output_native(m,&nw,&nh);
  [res addObject:m==OUTPUT_MODE_720P?@"720p":m==OUTPUT_MODE_720P_METALFX?settings_text("720p + MetalFX 放大","720p + MetalFX upscaling"):m==OUTPUT_MODE_OFF?@"1080p":m==OUTPUT_MODE_METALFX?settings_text("1080p + MetalFX 放大","1080p + MetalFX upscaling"):
   m==OUTPUT_MODE_NATIVE_METALFX?settings_text("2K + MetalFX 放大（4K 屏）","2K + MetalFX upscaling (4K screens)"):
   m==OUTPUT_MODE_NATIVE_5K?settings_text("原生 5K（5120×2880）","Native 5K (5120×2880)"):
   m==OUTPUT_MODE_NATIVE_4K?settings_text("原生 4K（3840×2160）","Native 4K (3840×2160)"):
   m==OUTPUT_MODE_NATIVE_4K_METALFX?settings_text("4K + MetalFX 8K","4K + MetalFX 8K"):
   m==OUTPUT_MODE_NATIVE_6K?settings_text("原生 6K（约 20 帧）","Native 6K (about 20 fps)"):
   nw==2560&&nh==1440?settings_text("2K（2560×1440）","2K (2560×1440)"):
   [NSString stringWithFormat:@(TOTK_UI("原生 %u×%u","Native %u×%u")),nw,nh]];
  [resModes addObject:@(m)];}
 NSString *resolution=settings_text("分辨率","Resolution");
#if   defined(GAME_OOT) && !TARGET_OS_IPHONE
 (void)resolution;   /* every resolution setting of this game is on this page (user 2026-11-09) */
 settings_oot_picture_rows(rows);
 [rows addObject:settings_row(settings_text("自适应窗口分辨率","Resolution follows the window"),nil,nil,^int{return settingsWindowRes;},^(int v){settings_window_res_set(v);})];
 [rows addObject:settings_oot_profile_row()];
#else
 if(res.count<2)[rows addObject:settings_fixed(resolution,@"1080p")];
 else [rows addObject:settings_row(resolution,res,resModes,
  ^int{return runtime_output_mode();},^(int v){settingsPendingOutput=-1;if(runtime_output_mode_set(v)){settings_window_for(v);settings_save_int("graphics-output.txt",v,"resolution");}})];
#endif
 NSString *aspect=settings_text("画面比例","Aspect ratio");
 if(!(runtime_aspect_ratio()>0))[rows addObject:settings_fixed(aspect,@"16:9")];
 else{NSMutableArray<NSNumber *> *ratios=[@[@(16.0/9),@(16.0/10),@(21.0/9),@(32.0/9)] mutableCopy];
  float start=runtime_aspect_start();
  BOOL listed=NO;   /* Include the game's custom ratio as one more choice. */
  for(NSNumber *r in ratios)listed|=aspect_near(start,r.doubleValue);
  if(start>0&&!listed)[ratios addObject:@(start)];
  NSMutableArray<NSString *> *choices=[NSMutableArray array];NSMutableArray<NSNumber *> *values=[NSMutableArray array];
  for(NSUInteger i=0;i<ratios.count;i++){[choices addObject:settings_ratio_text(ratios[i].floatValue)];[values addObject:@((int)i)];}
  [rows addObject:settings_row(aspect,choices,values,^int{
    float now=runtime_aspect_ratio();for(NSUInteger i=0;i<ratios.count;i++)if(aspect_near(now,ratios[i].doubleValue))return (int)i;return -1;},
   ^(int v){float r=ratios[(NSUInteger)v].floatValue;settingsPendingAspect=0;if(runtime_aspect_set_ratio(r)){
    runtime_front_resize_aspect(r);settings_window_res_view();char word[32];snprintf(word,sizeof word,"%.8g",r);runtime_setting_save("graphics-aspect.txt",word,"aspect ratio");
   }})];
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
  rows.lastObject.enabled=^BOOL{return !settingsWindowRes;};   /* 自适应窗口分辨率 on: the window's shape */
#endif
  }
 NSUInteger display=rows.count;
 settings_phone_rows(rows);   /* first on the input page: phone_settings_rows.h */
 /* Input */
 TOTKSettingRow *pad=settings_row(settings_text("手柄类型","Controller type"),@[settings_pad_auto_text(),@"Xbox",@"PlayStation",@"Switch"],
  @[@(GAMEPAD_TYPE_AUTO),@(GAMEPAD_TYPE_XBOX),@(GAMEPAD_TYPE_PLAYSTATION),@(GAMEPAD_TYPE_SWITCH)],
  ^int{return runtime_gamepad_type(NULL);},^(int v){runtime_gamepad_type_set(v);});
 pad.firstTitle=^NSString *{return settings_pad_auto_text();};[rows addObject:pad];
 [rows addObject:settings_row(settings_text("按键提示图标","Button prompts"),
  @[settings_text("自动","Auto"),@"Xbox",@"PlayStation",@"Switch",settings_text("关闭（游戏原图标）","Off (the game's icons)")],
  @[@(PROMPT_AUTO),@(PROMPT_XBOX),@(PROMPT_PLAYSTATION),@(PROMPT_SWITCH),@(PROMPT_STYLE_OFF)],
  ^int{return runtime_prompt_style();},^(int v){runtime_prompt_style_set(v);})];
#if TARGET_OS_OSX && defined(MNG_SWITCH2_PRO)
 settings_switch2_pro_rows(rows);
#endif
 [rows addObject:settings_row(settings_text("后台手柄输入","Controller input in background"),nil,nil,
  ^int{return runtime_gamepad_background_enabled();},^(int v){runtime_gamepad_background_set(v);})];
 NSString *bow=settings_text("DualSense 拉弓扳机（R2）","DualSense bow trigger (R2)");
 if(!runtime_triggers_available())[rows addObject:settings_fixed(bow,settings_text("这个版本没有","Not in this version"))];
 else if(runtime_triggers_locked())[rows addObject:settings_fixed(bow,settings_on_off(runtime_triggers_choice()))];
 else [rows addObject:settings_row(bow,nil,nil,^int{return runtime_triggers_choice();},^(int v){runtime_triggers_choose(v);})];
 [rows addObject:settings_l2_row()];
 [rows addObject:settings_row(settings_text("鼠标操作（视角、按键）","Mouse (camera, buttons)"),nil,nil,
  ^int{return runtime_mouse_enabled();},^(int v){runtime_mouse_set(v);})];
 [rows addObject:settings_sensitivity_row()];
 [rows addObject:settings_feedback_row(0)];
 [rows addObject:settings_gain_row()];
 NSString *grips=settings_text("DualSense 触觉反馈","DualSense haptics");
 if(!runtime_haptics_available())[rows addObject:settings_fixed(grips,settings_text("这个版本没有","Not in this version"))];
 else if(runtime_haptics_locked())[rows addObject:settings_fixed(grips,settings_on_off(runtime_haptics_choice()))];
 else [rows addObject:settings_row(grips,nil,nil,^int{return runtime_haptics_choice();},^(int v){runtime_haptics_choose(v);})];
 NSString *speaker=settings_text("DualSense 扬声器（有线）","DualSense speaker (cable)");
 if(!runtime_haptics_available())[rows addObject:settings_fixed(speaker,settings_text("这个版本没有","Not in this version"))];
 else if(runtime_speaker_locked())[rows addObject:settings_fixed(speaker,settings_on_off(runtime_speaker_choice()))];
 else [rows addObject:settings_row(speaker,nil,nil,^int{return runtime_speaker_choice();},^(int v){runtime_speaker_choose(v);})];
 [rows addObject:settings_feedback_row(1)];
 NSUInteger input=rows.count;
 /* User (runtime/users.h, docs/users.md): the user this run opened with, and the one the next launch gets — the save
    area is named after the user's id, so another user plays on their own saves. A running game keeps its user. */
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
 /* Effects (user 2026-10-30: edge smoothing, stronger AO and anisotropy moved here from the display page) */
 [rows addObject:settings_row(settings_text("边缘平滑（时间性）","Edge smoothing (temporal)"),nil,nil,
  ^int{return taa_enabled();},^(int v){taa_set(v);settings_save_int("graphics-taa.txt",v,"edge smoothing");})];
 [rows addObject:settings_ssao_row()];
 [rows addObject:settings_aniso_row()];
 [rows addObjectsFromArray:settings_effect_rows()];
 for(NSUInteger i=0;i<rows.count;i++)rows[i].page=i<display?SETTINGS_PAGE_DISPLAY:i<input?SETTINGS_PAGE_INPUT:i<users?SETTINGS_PAGE_USERS:SETTINGS_PAGE_EFFECTS;
#if SETTINGS_HAS_MODELS
 {NSUInteger models=rows.count;settings_oot_model_rows(rows);for(NSUInteger i=models;i<rows.count;i++)rows[i].page=SETTINGS_PAGE_MODELS;}
 {NSUInteger travel=rows.count;settings_warp_rows(rows);for(NSUInteger i=travel;i<rows.count;i++)rows[i].page=SETTINGS_PAGE_TRAVEL;}
#endif
#if SETTINGS_HAS_OCARINA
 {NSUInteger ocarina=rows.count;settings_oot_ocarina_rows(rows);for(NSUInteger i=ocarina;i<rows.count;i++)rows[i].page=SETTINGS_PAGE_OCARINA;}
#endif
 if(vr_enabled()){   /* zeldaVR, its own page: the game's render resolution again (the display page's setting), camera, VR settings */
  NSUInteger vr=rows.count;
  if(res.count>=2)[rows addObject:settings_row(settings_text("游戏渲染分辨率","Game render resolution"),res,resModes,
   ^int{return runtime_output_mode();},^(int v){settingsPendingOutput=-1;if(runtime_output_mode_set(v)){settings_window_for(v);settings_save_int("graphics-output.txt",v,"resolution");}})];
  settings_camera_rows(rows);
  settings_vr_rows(rows);
  for(NSUInteger i=vr;i<rows.count;i++)rows[i].page=SETTINGS_PAGE_VR;
 }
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
  {KEYMAP_A,"确认 / 互动","Confirm / Interact","A"},
  {KEYMAP_B,"取消 / 冲刺","Cancel / Sprint","B"},
  {KEYMAP_X,"跳跃","Jump","X"},
  {KEYMAP_Y,"攻击","Attack","Y"},
  {KEYMAP_ZR,"弓（按住拉弓）","Bow (hold to draw)","ZR"},
  {KEYMAP_ZL,"锁定 / 举盾","Lock on / Shield","ZL"},
  {KEYMAP_L,"能力","Ability","L"},
  {KEYMAP_R,"投掷","Throw","R"},
  {KEYMAP_LSTICK,"蹲下","Crouch","L3"},
  {KEYMAP_RSTICK,"主视角","Look (first person)","R3"},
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
