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

static unsigned oot_ios_parse_render(const char *render_res) {
    if (!render_res) return 480;
    if (!strcmp(render_res, "720")) return 720;
    if (!strcmp(render_res, "1080")) return 1080;
    if (!strcmp(render_res, "1440")) return 1440;
    return 480;
}

const char *oot_ios_upscale_clamp(const char *render_res, const char *upscale_to) {
    unsigned rh = oot_ios_parse_render(render_res);
    unsigned uh = 0;
    if (upscale_to) {
        if (!strcmp(upscale_to, "720")) uh = 720;
        else if (!strcmp(upscale_to, "1080")) uh = 1080;
        else if (!strcmp(upscale_to, "1440")) uh = 1440;
    }
    if (rh == 480) {
        if (uh == 1080) return "1080";
        if (uh == 1440) return "1440";
        return "720";   /* 480p has no native canvas (oot_upscale.h OOT_UP_480P) */
    }
    if (uh <= rh) return "off";
    if (uh == 1080) return "1080";
    if (uh == 1440) return "1440";
    return "off";
}

int oot_ios_picture_env_build(const char *render_res, const char *upscale_to, int docked, int aspect_169, oot_ios_picture_env *out) {
    if (!out) return 0;
    unsigned rh = oot_ios_parse_render(render_res);
    const char *clamped = oot_ios_upscale_clamp(render_res, upscale_to);
    unsigned ch = rh;
    if (!strcmp(clamped, "720")) ch = 720;
    else if (!strcmp(clamped, "1080")) ch = 1080;
    else if (!strcmp(clamped, "1440")) ch = 1440;

    unsigned cw = ch == 720 ? 1280 : ch == 1080 ? 1920 : 2560;
    const char *tier = ch == 720 ? "2" : "0";
    const char *output_size = ch == 720 ? "1280x720" : ch == 1080 ? "1920x1080" : "2560x1440";
    const char *drawable = ch == 720 ? "720" : ch == 1080 ? "1080" : "1440";
    const char *scale = "1";
    if (rh < ch) {
        if (rh == 480 && ch == 720) scale = "0.6667";
        else if (rh == 480 && ch == 1080) scale = "0.4445";
        else if (rh == 480 && ch == 1440) scale = "0.3334";
        else if (rh == 720 && ch == 1080) scale = "0.6667";
        else if (rh == 720 && ch == 1440) scale = "0.5";
        else if (rh == 1080 && ch == 1440) scale = "0.75";
    }

    *out = (oot_ios_picture_env){
        .operation = docked ? "docked" : "handheld",
        .tier = tier,
        .output_size = output_size,
        .scale = scale,
        .drawable = drawable,
        .aspect = aspect_169 ? "0" : "fill",
        .render_h = rh,
        .canvas_w = cw,
        .canvas_h = ch,
    };
    return 1;
}

int oot_ios_legacy_resolution_to_decoupled(const char *pick, const char **render_out, const char **upscale_out) {
    static const struct { const char *render, *upscale; } MAP[] = {
        {"480", "720"}, {"720", "off"}, {"720", "1080"}, {"1080", "off"},
    };
    if (!pick || pick[0] < '0' || pick[0] > '3' || pick[1]) return 0;
    int idx = pick[0] - '0';
    if (render_out) *render_out = MAP[idx].render;
    if (upscale_out) *upscale_out = MAP[idx].upscale;
    return 1;
}

const char *oot_ios_decoupled_to_legacy_resolution(const char *render_res, const char *upscale_to) {
    unsigned rh = oot_ios_parse_render(render_res);
    const char *clamped = oot_ios_upscale_clamp(render_res, upscale_to);
    if (rh == 480 && !strcmp(clamped, "720")) return "0";
    if (rh == 720 && !strcmp(clamped, "off")) return "1";
    if (rh == 720 && !strcmp(clamped, "1080")) return "2";
    if (rh == 1080 && !strcmp(clamped, "off")) return "3";
    return NULL;
}

int oot_ios_frame_env_build(const char *pick, int screen_max_hz, oot_ios_frame_env *out) {
    if (!pick || !out) return 0;
    int promotion = screen_max_hz >= 120;
    if (!strcmp(pick, "30")) {
        *out = (oot_ios_frame_env){60, 30, 0, "30", 30};
        return 1;
    }
    if (!strcmp(pick, "40")) {
        *out = promotion ? (oot_ios_frame_env){120, 60, 40, NULL, 40}
                         : (oot_ios_frame_env){60, 60, 0, NULL, 60};
        return 1;
    }
    if (!strcmp(pick, "60")) {
        *out = (oot_ios_frame_env){60, 60, 0, NULL, 60};
        return 1;
    }
    if (!strcmp(pick, "120")) {
        *out = promotion ? (oot_ios_frame_env){120, 60, 0, NULL, 120}
                         : (oot_ios_frame_env){60, 60, 0, NULL, 60};
        return 1;
    }
    return 0;
}

const char *oot_ios_mic_env_value(const char *pick) {
    if (!pick) return "0";
    if (!strcmp(pick, "songs")) return "songs";
    if (!strcmp(pick, "1")) return "1";
    return "0";
}
#endif
