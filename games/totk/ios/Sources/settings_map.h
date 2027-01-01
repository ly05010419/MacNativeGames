#pragma once

/* The presets of Bananza, Pokopia and Ocarina of Time (Full HD / resolution and the frame-rate row) as the
   environment the runtime reads. Tears of the Kingdom and Breath of the Wild use the picture profiles
   (picture_profile.h). Kept free of UIKit so tests/test_ios_settings.py and tests/test_oot_ios_picture.py check them
   on a Mac. */
typedef struct {
    const char *present_hz;      /* DM_PRESENT_HZ, NULL: leave unset */
    const char *phone_fps;       /* TOTK_PHONE_FPS, NULL: leave unset */
} totk_frame_env;

/* The Full HD preset (docked 1 / 0): its own drawable, scene and output upscale; the operation mode follows. */
typedef struct {
    const char *operation;
    const char *drawable;        /* NULL: leave the runtime's handheld default */
    const char *scene;           /* TOTK_RENDER_RES, NULL: leave the runtime's default */
    const char *output_upscale;
} totk_preset_env;

/* docked: the pane's Full HD switch. Always succeeds. */
int totk_preset_env_build(int docked, totk_preset_env *out);
const char *totk_docked_scene(const char *choice);   /* TOTK_DOCKED_SCENE -> the docked TOTK_RENDER_RES */
/* fps is the pane's preset row, "60" (up to the display's rate) or "30" (held). 0 for anything else. */
int totk_preset_frame_env_build(const char *fps, totk_frame_env *out);

/* The in-game frame-rate button (touch_pad.m). */
int totk_frame_button_target(int held30);   /* 30 or the normal rate (60); the runtime only knows 30 or not-30 */
#if defined(GAME_OOT)

/* Ocarina of Time (user 2026-11-09): the phone offers the Mac's resolution entries 0-3 (runtime/settings_panel.h's row,
   game_patches_ns2.c's canvas list), 720p from 480p (0) by default. A pick "0".."3" gives the game's handheld canvas tier
   (OOT_GFX_SCALE: 2 lays out 1280x720, 0 lays out 1920x1080), the fixed 3D scale inside it (OOT_FIXED_RES, written into
   the game at start by game_patches_ns2.c oot_ios_fixed_res) and the drawable rows. 0 for anything else. */
typedef struct { const char *tier, *scale, *drawable; } oot_picture;
int oot_picture_build(const char *pick, oot_picture *out);

/* Decoupled OOT iOS picture settings: 4 render tiers capped at 1440p (iOS 305 MiB RT pool safety),
   independent MetalFX canvas output (720p/1080p/1440p via OOT_OUTPUT_SIZE), Handheld/Docked mode, and Fill/16:9 aspect. */
typedef struct {
    const char *operation;       /* "handheld" or "docked" */
    const char *tier;            /* OOT_GFX_SCALE: "2" (720p canvas) or "0" (1080p+ canvas) */
    const char *output_size;     /* OOT_OUTPUT_SIZE: "1280x720", "1920x1080", or "2560x1440" */
    const char *scale;           /* OOT_FIXED_RES: e.g. "0.6667", "0.75", "0.5", "0.3334", "1" */
    const char *drawable;        /* TOTK_IOS_DRAWABLE_H: "720", "1080", or "1440" */
    const char *aspect;          /* OOT_ASPECT: "fill" or "0" (16:9) */
    unsigned render_h;           /* effective 3D render height: 480, 720, 1080, 1440 */
    unsigned canvas_w, canvas_h; /* effective canvas size */
} oot_ios_picture_env;

/* Clamp upscale_to ("off"|"720"|"1080"|"1440") for render_res ("480"|"720"|"1080"|"1440").
   480p has no native canvas so "off"/invalid clamps to "720"; targets <= render_res clamp to "off". */
const char *oot_ios_upscale_clamp(const char *render_res, const char *upscale_to);

/* Build environment mapping from decoupled settings (invalid render_res defaults to "480"). Returns 1 on success, 0 if out is NULL. */
int oot_ios_picture_env_build(const char *render_res, const char *upscale_to, int docked, int aspect_169, oot_ios_picture_env *out);

/* Map legacy OOT_RESOLUTION ("0".."3") to decoupled (render_res, upscale_to). Returns 1 on valid pick, 0 otherwise. */
int oot_ios_legacy_resolution_to_decoupled(const char *pick, const char **render_out, const char **upscale_out);

/* Reverse map decoupled (render_res, upscale_to) to legacy OOT_RESOLUTION ("0".."3"), or NULL if custom (e.g. 1440p). */
const char *oot_ios_decoupled_to_legacy_resolution(const char *render_res, const char *upscale_to);

/* OOT iOS frame pacing configuration (30 / 40 / 60 / 120 fps, ProMotion-aware). */
typedef struct {
    int link_hz;        /* CADisplayLink Hz: 60 or 120 */
    int phone_fps;      /* runtime_phone_fps_set: 30 or 60 (30 = phone hold 30, 60 = uncapped/lock path) */
    int fps_lock;       /* nvn_fps_lock_set: 0 (none) or 40 (exact 120/3 cadence on ProMotion) */
    const char *env_phone_fps; /* TOTK_PHONE_FPS: "30" or NULL */
    int effective_fps;  /* 30, 40, 60, or 120 */
} oot_ios_frame_env;

/* Build OOT iOS frame pacing config from pick ("30", "40", "60", "120") and screen_max_hz (e.g. 60 or 120).
   Returns 1 on valid pick, 0 on unknown pick. Clamps 40/120 safely to 60 when screen_max_hz < 120. */
int oot_ios_frame_env_build(const char *pick, int screen_max_hz, oot_ios_frame_env *out);

/* OOT iOS ocarina microphone mode ("0" = off, "songs" = virtual songs-only input, "1" = hardware mic + songs).
   Anything else or NULL maps to "0" (default OFF). */
const char *oot_ios_mic_env_value(const char *pick);
#endif
