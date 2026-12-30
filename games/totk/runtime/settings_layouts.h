/* The UI layouts of the aspect ratio picked in the settings panel (Tears of the Kingdom 1.4.3 on the Mac; ui_layouts.h):
   put into the running game. When that did not work, the panel says that they come with the next start, which picks them by
   the saved ratio (app/launcher.m). Included by settings_game.h (part 1) before its rows. */
#pragma once
#include "ui_layouts.h"

extern double runtime_layout_aspect(void) __attribute__((weak_import));
extern int runtime_layouts_live(double shape, const char *path) __attribute__((weak_import));   /* layouts_live.h */
static void settings_footer_note(NSString *text, BOOL bad);   /* settings_panel.h */
static BOOL layouts_available(void) {   /* the app has them (built since), and no mod brings its own layouts */
 static int have=-1;if(have<0)have=!access("extracted/" TOTK_GAME_DIR "/" UI_LAYOUT_TALL_FOLDER "/manifest.tsv",R_OK)&&!ui_layout_modded(getenv("TOTK_ROMFS_MODS"));
 return have&&runtime_layout_aspect&&runtime_layouts_live&&!getenv("TOTK_ASPECT")&&!getenv("TOTK_UI_SQUEEZE");
}
static double layouts_wanted(void) { return settingsWindowRes?16.0/9:ui_layout_for(runtime_aspect_ratio()); }
static void layouts_follow_notify(int notify) {
 if(!layouts_available()||fabs(layouts_wanted()-runtime_layout_aspect())<0.01)return;
 static dispatch_queue_t q;if(!q)q=dispatch_queue_create("ui-layouts",DISPATCH_QUEUE_SERIAL);
 dispatch_async(q,^{
  __block double wanted;dispatch_sync(dispatch_get_main_queue(),^{wanted=layouts_wanted();});   /* the last pick, after quick changes */
  if(runtime_layouts_live(wanted,"extracted/" TOTK_GAME_DIR "/" UI_LAYOUT_TALL_FOLDER "/live.tsv")||!notify)return;
  dispatch_async(dispatch_get_main_queue(),^{settings_footer_note(settings_text("界面布局重启游戏后生效。","The interface layout changes after a restart."),YES);});
 });
}
static void layouts_follow(void) { layouts_follow_notify(1); }
/* Automatic changes (Auto aspect ratio entering / leaving full screen, or restoring Auto at boot): skip while the boot
   overlay is still up (before the first presented frame, when Common.Product is not in memory yet) and do not pop a
   restart warning outside the settings panel; boot_overlay_hide() calls this again once the game is visible. */
static void layouts_follow_auto(void) { if(atomic_load(&presentedFrames))layouts_follow_notify(0); }
