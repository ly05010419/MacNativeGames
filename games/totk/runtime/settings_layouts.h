/* The UI layouts of the aspect ratio picked in the settings panel (Tears of the Kingdom 1.4.3 / NS2 Edition on the Mac; ui_layouts.h):
   put into the running game. When that did not work, the panel says that they come with the next start, which picks them by
   the saved ratio (app/launcher.m). Included by settings_game.h (part 1) before its rows. */
#pragma once
#include <pthread.h>
#include <stdint.h>
#include "ui_layouts.h"

extern double runtime_layout_aspect(void) __attribute__((weak_import));
extern int runtime_layouts_live(double shape, const char *path) __attribute__((weak_import));   /* layouts_live.h */
static void settings_footer_note(NSString *text, BOOL bad);   /* settings_panel.h */
static BOOL layouts_available(void) {   /* the app has them (built since), and no mod or explicit env override brings its own layouts */
 static int have=-1;if(have<0)have=!access("extracted/" TOTK_GAME_DIR "/" UI_LAYOUT_TALL_FOLDER "/manifest.tsv",R_OK)&&!ui_layout_modded(getenv("TOTK_ROMFS_MODS"));
 const int explicit_override=!ui_layout_auto_active(getenv("TOTK_LAYOUT_AUTO"))&&(getenv("TOTK_ROMFS_PATCHES")||getenv("TOTK_LAYOUT_ASPECT"));
 return have&&runtime_layout_aspect&&runtime_layouts_live&&!getenv("TOTK_ASPECT")&&!getenv("TOTK_UI_SQUEEZE")&&!explicit_override;
}
static double layouts_wanted(void) { return settingsWindowRes?16.0/9:ui_layout_for(runtime_aspect_ratio()); }
static struct {
 pthread_mutex_t lock;
 uint64_t generation;   /* monotonic request generation so rapid toggle-backs are never dropped */
 double target;         /* latest desired layout shape */
 int notify;            /* surface failure for the latest request */
 int active;            /* 1 while a worker pass is queued or running */
} layouts_state={ .lock=PTHREAD_MUTEX_INITIALIZER };
static void layouts_worker(void) {
 for(;;) {
  uint64_t gen;double wanted;int notify;
  pthread_mutex_lock(&layouts_state.lock);
  gen=layouts_state.generation;wanted=layouts_state.target;notify=layouts_state.notify;
  pthread_mutex_unlock(&layouts_state.lock);

  int ok=runtime_layouts_live(wanted,"extracted/" TOTK_GAME_DIR "/" UI_LAYOUT_TALL_FOLDER "/live.tsv");

  int superseded=0;
  pthread_mutex_lock(&layouts_state.lock);
  if(layouts_state.generation!=gen) {
   if(fabs(layouts_state.target-wanted)>=0.01||(!ok&&fabs(layouts_state.target-runtime_layout_aspect())>=0.01))
    superseded=1;
   else {
    if(!ok&&layouts_state.notify)notify=1;
    layouts_state.active=0;
   }
  } else {
   layouts_state.active=0;
  }
  pthread_mutex_unlock(&layouts_state.lock);

  if(superseded)continue;
  if(!ok&&notify)dispatch_async(dispatch_get_main_queue(),^{settings_footer_note(settings_text("界面布局重启游戏后生效。","The interface layout changes after a restart."),YES);});
  return;
 }
}
static void layouts_follow_notify(int notify) {
 if(!layouts_available())return;
 const double wanted=layouts_wanted();
 int schedule=0;
 pthread_mutex_lock(&layouts_state.lock);
 if(!layouts_state.active&&fabs(wanted-runtime_layout_aspect())<0.01) {
  layouts_state.target=wanted;layouts_state.notify=0;
  pthread_mutex_unlock(&layouts_state.lock);
  return;
 }
 if(layouts_state.active&&fabs(layouts_state.target-wanted)<0.01)layouts_state.notify=layouts_state.notify||notify;
 else { layouts_state.target=wanted;layouts_state.notify=notify; }
 layouts_state.generation++;
 if(!layouts_state.active){layouts_state.active=1;schedule=1;}
 pthread_mutex_unlock(&layouts_state.lock);
 if(!schedule)return;
 static dispatch_once_t once;static dispatch_queue_t q;
 dispatch_once(&once,^{q=dispatch_queue_create("ui-layouts",DISPATCH_QUEUE_SERIAL);});
 dispatch_async(q,^{layouts_worker();});
}
static void layouts_follow(void) { layouts_follow_notify(1); }
/* Automatic changes (Auto aspect ratio entering / leaving full screen, or restoring Auto at boot): skip while the boot
   overlay is still up (before the first presented frame, when Common.Product is not in memory yet) and do not pop a
   restart warning outside the settings panel; boot_overlay_hide() calls this again once the game is visible. */
static void layouts_follow_auto(void) { if(atomic_load(&presentedFrames))layouts_follow_notify(0); }
