#include "settings_map.h"
#include <string.h>

/* The Full HD preset is the game's docked settings as the Vision Pro build uses them: 1920x1080 output on a 1080-row
   drawable with the scene at 1600x900. Off is the handheld default of the runtime (no drawable or scene override).
   Breath of the Wild sizes its docked scene through its own patch (game_patches_botw.c patch_render_phone, from the
   pane's TOTK_BOTW_SCENE row), so TOTK_RENDER_RES is left alone there. */
/* Tears of the Kingdom's docked scene (the pane's TOTK_DOCKED_SCENE row, the start screen's 1080p original / HD, as
   Breath of the Wild's TOTK_BOTW_SCENE): the Switch's 1600x900, or 1920x1080, the canvas's own size; anything else is
   the Switch's. main.m hands it over as TOTK_RENDER_RES when the preset is docked. */
const char *totk_docked_scene(const char *choice) {
    return choice && !strcmp(choice, "1920x1080") ? "1920x1080" : "1600x900";
}
int totk_preset_env_build(int docked, totk_preset_env *out) {
    *out = docked ? (totk_preset_env){"docked", "1080", "1600x900", "0"}
                  : (totk_preset_env){"handheld", NULL, NULL, "0"};
#ifdef GAME_BOTW
    out->scene = NULL;
#endif
    return 1;
}

/* The preset row's "60" leaves the pacing to the uncapped path (ceiling: the display's rate); "30" is the phone's own
   hold (TOTK_PHONE_FPS), which keeps the game's frame interval in display units. */
int totk_preset_frame_env_build(const char *fps, totk_frame_env *out) {
    if (!fps) return 0;
    if (!strcmp(fps, "30")) *out = (totk_frame_env){NULL, "30"};
    else if (!strcmp(fps, "60")) *out = (totk_frame_env){NULL, NULL};
    else return 0;
    return 1;
}

int totk_frame_button_target(int held30) { return held30 ? 60 : 30; }

#if defined(GAME_OOT)
/* The Mac's canvas list 0-3 (game_patches_ns2.c runtime_oot_canvas_set): 1280x720 at 0.6667 and 1, 1920x1080 at 0.6667
   and 1. Measured on the Mac (handheld): tier 2 lays out the 1280x720 canvas (combo-v23-a, T 960x540 -> O 1280x720),
   tier 0 the 1920x1080 one (T 1280x720 -> O 1920x1080). */
int oot_picture_build(const char *pick, oot_picture *out) {
    static const oot_picture LIST[] = {{"2", "0.6667", "720"}, {"2", "1", "720"}, {"0", "0.6667", "1080"}, {"0", "1", "1080"}};
    if (!pick || pick[0] < '0' || pick[0] > '3' || pick[1]) return 0;
    *out = LIST[pick[0] - '0'];
    return 1;
}
#endif
