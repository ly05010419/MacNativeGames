#pragma once

#if defined(GAME_OOT)
/* The iPad Settings pane as the environment the runtime reads at launch. Kept free of UIKit so
   tests/test_ios_settings.py checks the tables on a Mac.
   Two layers, chosen by the pane's "Use custom settings" switch (TOTK_CUSTOM_PICTURE):
   - presets (off, the default): Full HD (TOTK_DOCKED) and the frame-rate row (TOTK_PHONE_FPS);
   - custom (on): the picture mode, the scene resolution and the frame-rate cap.
   A layer owns its keys completely, so the two never write the same environment variable. */
typedef struct {
    const char *drawable;        /* TOTK_IOS_DRAWABLE_H: rows, "0" = the panel's native pixels */
    const char *output_upscale;  /* TOTK_MFX_OUTPUT: MetalFX spatial scaling of the canvas into the drawable */
    const char *operation;       /* TOTK_OPERATION_MODE: "handheld" or "docked" (the 1080 mode uses the docked settings) */
    const char *scene_upscale;   /* TOTK_MFX_UPSCALE: "1" forces it on (the output upscale needs it); NULL keeps the pane's switch */
} totk_picture_env;

#else
/* The presets of Bananza and Pokopia (Full HD and the frame-rate row) as the environment the runtime reads.
   Tears of the Kingdom and Breath of the Wild use the picture profiles (picture_profile.h).
   Kept free of UIKit so tests/test_ios_settings.py checks them on a Mac. */
#endif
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

#if defined(GAME_OOT)
/* mode is one of the pane's picture values; 0 when it is not (out is untouched). */
int totk_picture_env_build(const char *mode, totk_picture_env *out);
/* cap is "30" or "60". 0 when cap is not a pane value (out is untouched). The iOS display link is fixed at 60 Hz, so
   there is no higher entry: the uncapped path could never show more than 60 either. */
int totk_frame_env_build(const char *cap, totk_frame_env *out);
#endif
/* docked: the pane's Full HD switch. Always succeeds. */
int totk_preset_env_build(int docked, totk_preset_env *out);
const char *totk_docked_scene(const char *choice);   /* TOTK_DOCKED_SCENE -> the docked TOTK_RENDER_RES */
/* fps is the pane's preset row, "60" (up to the display's rate) or "30" (held). 0 for anything else. */
int totk_preset_frame_env_build(const char *fps, totk_frame_env *out);

#if defined(GAME_OOT)
const char *totk_picture_mode_default(void);
const char *totk_frame_cap_default(void);

/* Which layer of the pane owns a key. ALWAYS: the pane's other rows (overlays, controllers, ...), handed over whatever
   the switch says. A key that moves to a layer must be listed here, so main.m's filter and the tests share one table. */
typedef enum { TOTK_KEY_ALWAYS, TOTK_KEY_PRESET, TOTK_KEY_CUSTOM } totk_key_layer;
totk_key_layer totk_key_layer_of(const char *key);

/* The in-game frame-rate button (touch_pad.m). The preset layer saves the choice under its own row; the custom layer
   keeps the cap in the pane, so the button only holds 30 until the next launch and saves nothing (NULL). */
const char *totk_frame_button_key(int custom);
#else
/* The in-game frame-rate button (touch_pad.m). */
#endif
int totk_frame_button_target(int held30);   /* 30 or the normal rate (60); the runtime only knows 30 or not-30 */
#if defined(GAME_OOT)

/* Ocarina of Time (user 2026-11-09): the phone offers the Mac's resolution entries 0-3 (runtime/settings_panel.h's row,
   game_patches_ns2.c's canvas list), 720p from 480p (0) by default. A pick "0".."3" gives the game's handheld canvas tier
   (OOT_GFX_SCALE: 2 lays out 1280x720, 0 lays out 1920x1080), the fixed 3D scale inside it (OOT_FIXED_RES, written into
   the game at start by game_patches_ns2.c oot_ios_fixed_res) and the drawable rows. 0 for anything else. */
typedef struct { const char *tier, *scale, *drawable; } oot_picture;
int oot_picture_build(const char *pick, oot_picture *out);
#endif
