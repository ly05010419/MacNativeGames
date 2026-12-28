#if defined(GAME_MVDK)
/* Other picture shapes on the Mac: key 4 cycles the game's 16:9 -> fitting the window / display (a 21:9 or 32:9 monitor, a
   MacBook's 16:10 in full screen below the notch) -> 21:9 -> 16:9. Fitting is skipped while the window is within 1% of
   16:9 or 21:9, where it would show the same. TOTK_ASPECT=32:9, 16:10, 3440x1440 or 2.39 takes the place of 21:9 and
   starts on it; TOTK_ASPECT=display starts on fitting the window. iPhone / iPad: always the screen's shape (no key
   4; TOTK_ASPECT=0 keeps 16:9), see the TARGET_OS_IPHONE part of aspect_install.
   Not a stretched picture: the camera's projection takes the other aspect ratio, so more of the world is seen at the
   sides and shapes keep their proportions (widening only the viewport's width / height division, the first try, gave a
   stretched 16:9 view; the user saw it at once, 2026-10-19). The game still draws into its 16:9 canvas, which then
   holds that wider view squeezed across; the present pass widens the canvas back over the window (nvn_mtl.m
   present_stretch asks runtime_aspect_now). The pixels are the canvas's: across, 1920 of them (1280 on the phone) cover
   the wider window, so it is that much less sharp across; the 3D scene keeps the game's own render size.
   The community's TOTK-Ultrawide mod for emulators (GPL; none of its code is used here) changes the camera parameter
   DefaultAspect (1.777778 in main's read-only data) and a viewport routine's width / height division. DefaultAspect is
   only copied when a camera is made, so it cannot follow a key; instead each place that hands an aspect ratio to the
   perspective projection (sead's +0xb0, found with a watchpoint on the copies) is patched where the value is produced:
   the instruction branches to a stub in main's text padding that runs it and, while a ratio sits on the data page after
   main (+56, 0 = off), puts that instead. The stub keeps its scratch register on the stack, so no liveness is assumed.
   The vertical view stays: wider than 16:9 more is seen at the sides, narrower (16:10) a little less.
   TOTK_ASPECT_VERT=1 (1.4.3 only; 1.2.1 has no room for the stubs) instead widens the camera's fovy below 16:9 so the
   sides stay as at 16:9 (Vert+, aspect_math.h; factor on the data page +60). It stays off by default until its known
   issues (the TODO at aspect_install) are fixed.
   The HUD, drawn into the same 16:9 canvas, is squeezed back by nvn_mtl.m (uw_ui_squeeze). Not adjusted yet: HUD
   markers that follow objects in the world and pixel-snapped positions (5 more routines TOTK-Ultrawide widens in 1.2.1)
   sit off. */
#elif defined(GAME_LM3)
/* Other picture shapes on the Mac: the settings panel picks 16:9 (the game's own), 16:10 or 21:9 and the picture takes
   that shape in the window; key 4 switches between 16:9 and the pick (TOTK_ASPECT, default 21:9; also 32:9, 3440x1440
   or 2.39). TOTK_ASPECT set starts the game with it on and overrides the panel's saved pick. Not on iPhone / iPad.
   The game keeps drawing into its 16:9 canvas, but with the camera's aspect ratio set to the wider one, so the picture
   holds the wider view squeezed horizontally; the present pass then stretches it over the window (nvn_mtl.m
   present_stretch asks runtime_aspect_now), which restores the proportions on a screen of that shape.
   The community's TOTK-Ultrawide mod for emulators (GPL; none of its code is used here) changes the camera parameter
   DefaultAspect (1.777778 in main's read-only data) and a viewport routine's width / height division. DefaultAspect is
   only copied when a camera is made, so it cannot follow a key; instead each place that hands an aspect ratio to the
   perspective projection (sead's +0xb0, found with a watchpoint on the copies) is patched where the value is produced:
   the instruction branches to a stub in main's text padding that runs it and, while a ratio sits on the data page after
   main (+56, 0 = off), puts that instead. The stub keeps its scratch register on the stack, so no liveness is assumed.
   Not adjusted yet: the HUD, drawn into the same 16:9 canvas, is stretched with the picture; HUD markers that follow
   objects in the world and pixel-snapped positions (5 more routines TOTK-Ultrawide widens in 1.2.1) sit off. */
#elif defined(GAME_ORI)
/* Ultrawide pictures on the Mac: key 4 switches between the game's 16:9 and a wider aspect ratio (TOTK_ASPECT, default
   21:9; also 32:9, 3440x1440 or 2.39). TOTK_ASPECT set also starts the game with it on. Not on iPhone / iPad.
   The game keeps drawing into its 16:9 canvas, but with the camera's aspect ratio set to the wider one, so the picture
   holds the wider view squeezed horizontally; the present pass then stretches it over the window (nvn_mtl.m
   present_stretch asks runtime_aspect_now), which restores the proportions on a screen of that shape.
   The community's TOTK-Ultrawide mod for emulators (GPL; none of its code is used here) changes the camera parameter
   DefaultAspect (1.777778 in main's read-only data) and a viewport routine's width / height division. DefaultAspect is
   only copied when a camera is made, so it cannot follow a key; instead each place that hands an aspect ratio to the
   perspective projection (sead's +0xb0, found with a watchpoint on the copies) is patched where the value is produced:
   the instruction branches to a stub in main's text padding that runs it and, while a ratio sits on the data page after
   main (+56, 0 = off), puts that instead. The stub keeps its scratch register on the stack, so no liveness is assumed.
   Not adjusted yet: the HUD, drawn into the same 16:9 canvas, is stretched with the picture; HUD markers that follow
   objects in the world and pixel-snapped positions (5 more routines TOTK-Ultrawide widens in 1.2.1) sit off. */
#elif defined(GAME_WONDER)
/* Other picture shapes on the Mac: the settings panel (key 1, frontend.m) picks 16:9 (the game's own), 16:10, 21:9 or
   32:9, and the window takes that shape (user 2026-10-25; fitting the window's own shape was dropped then).
   TOTK_ASPECT=<w>:<h>, <w>x<h> or a ratio (2.39, 3440x1440) starts on that ratio, which the panel then also offers.
   iPhone / iPad: always the screen's shape (no panel; TOTK_ASPECT=0 keeps 16:9), see the TARGET_OS_IPHONE part of
   aspect_install.
   Not a stretched picture: the camera's projection takes the other aspect ratio, so more of the world is seen at the
   sides and shapes keep their proportions (widening only the viewport's width / height division, the first try, gave a
   stretched 16:9 view; the user saw it at once, 2026-10-19). The game still draws into its 16:9 canvas, which then
   holds that wider view squeezed across; the present pass widens the canvas back over the window (nvn_mtl.m
   present_stretch asks runtime_aspect_now). The pixels are the canvas's: across, 1920 of them (1280 on the phone) cover
   the wider window, so it is that much less sharp across; the 3D scene keeps the game's own render size.
   The community's TOTK-Ultrawide mod for emulators (GPL; none of its code is used here) changes the camera parameter
   DefaultAspect (1.777778 in main's read-only data) and a viewport routine's width / height division. DefaultAspect is
   only copied when a camera is made, so it cannot follow a key; instead each place that hands an aspect ratio to the
   perspective projection (sead's +0xb0, found with a watchpoint on the copies) is patched where the value is produced:
   the instruction branches to a stub in main's text padding that runs it and, while a ratio sits on the data page after
   main (+56, 0 = off), puts that instead. The stub keeps its scratch register on the stack, so no liveness is assumed.
   The vertical view stays: wider than 16:9 more is seen at the sides, narrower (16:10) a little less.
   TOTK_ASPECT_VERT=1 (1.4.3 only; 1.2.1 has no room for the stubs) instead widens the camera's fovy below 16:9 so the
   sides stay as at 16:9 (Vert+, aspect_math.h; factor on the data page +60). It stays off by default until its known
   issues (the TODO at aspect_install) are fixed.
   The HUD, drawn into the same 16:9 canvas, is squeezed back by nvn_mtl.m (uw_ui_squeeze). Not adjusted yet: HUD
   markers that follow objects in the world and pixel-snapped positions (5 more routines TOTK-Ultrawide widens in 1.2.1)
   sit off. */
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* Other picture shapes on the Mac: key 4 cycles the game's 16:9 -> fitting the window / display (a 21:9 or 32:9 monitor, a
   MacBook's 16:10 in full screen below the notch) -> 21:9 -> 16:9. Fitting is skipped while the window is within 1% of
   16:9 or 21:9, where it would show the same. TOTK_ASPECT=32:9, 16:10, 3440x1440 or 2.39 takes the place of 21:9 and
   starts on it; TOTK_ASPECT=display starts on fitting the window. Not on iPhone / iPad.
   The game keeps drawing into its 16:9 canvas, but with the camera's aspect ratio set to the other one, so the picture
   holds the other view squeezed into it; the present pass then stretches it over the window (nvn_mtl.m
   present_stretch asks runtime_aspect_now), which restores the proportions on a screen of that shape.
   The community's TOTK-Ultrawide mod for emulators (GPL; none of its code is used here) changes the camera parameter
   DefaultAspect (1.777778 in main's read-only data) and a viewport routine's width / height division. DefaultAspect is
   only copied when a camera is made, so it cannot follow a key; instead each place that hands an aspect ratio to the
   perspective projection (sead's +0xb0, found with a watchpoint on the copies) is patched where the value is produced:
   the instruction branches to a stub in main's text padding that runs it and, while a ratio sits on the data page after
   main (+56, 0 = off), puts that instead. The stub keeps its scratch register on the stack, so no liveness is assumed.
   The vertical view stays: wider than 16:9 more is seen at the sides, narrower (16:10) a little less.
   TOTK_ASPECT_VERT=1 (1.4.3 only; 1.2.1 has no room for the stubs) instead widens the camera's fovy below 16:9 so the
   sides stay as at 16:9 (Vert+, aspect_math.h; factor on the data page +60). It stays off by default until its known
   issues (the TODO at aspect_install) are fixed.
   The HUD, drawn into the same 16:9 canvas, is squeezed back by nvn_mtl.m (uw_ui_squeeze). Not adjusted yet: HUD
   markers that follow objects in the world and pixel-snapped positions (5 more routines TOTK-Ultrawide widens in 1.2.1)
   sit off. */
#else
/* Other picture shapes on the Mac: the settings panel (key 1, frontend.m) picks 16:9 (the game's own), 16:10, 21:9 or
   32:9, and the window takes that shape (user 2026-10-25; fitting the window's own shape was dropped then).
   TOTK_ASPECT=<w>:<h>, <w>x<h> or a ratio (2.39, 3440x1440) starts on that ratio, which the panel then also offers.
   With ASPECT_AUTO_MAC (Tears of the Kingdom 1.2.1, 1.4.3 and Nintendo Switch 2 Edition), without TOTK_ASPECT the Mac
   starts on Auto: the screen's shape in full screen, 16:9 in a window (runtime_aspect_fullscreen; PR #2280 by @oxyp1e).
   iPhone / iPad: always the screen's shape (no panel; TOTK_ASPECT=0 keeps 16:9), see the TARGET_OS_IPHONE part of
   aspect_install.
   Not a stretched picture: the camera's projection takes the other aspect ratio, so more of the world is seen at the
   sides and shapes keep their proportions (widening only the viewport's width / height division, the first try, gave a
   stretched 16:9 view; the user saw it at once, 2026-10-19). The game still draws into its 16:9 canvas, which then
   holds that wider view squeezed across; the present pass widens the canvas back over the window (nvn_mtl.m
   present_stretch asks runtime_aspect_now). The pixels are the canvas's: across, 1920 of them (1280 on the phone) cover
   the wider window, so it is that much less sharp across; the 3D scene keeps the game's own render size.
   The community's TOTK-Ultrawide mod for emulators (GPL; none of its code is used here) changes the camera parameter
   DefaultAspect (1.777778 in main's read-only data) and a viewport routine's width / height division. DefaultAspect is
   only copied when a camera is made, so it cannot follow a key; instead each place that hands an aspect ratio to the
   perspective projection (sead's +0xb0, found with a watchpoint on the copies) is patched where the value is produced:
   the instruction branches to a stub in main's text padding that runs it and, while a ratio sits on the data page after
   main (+56, 0 = off), puts that instead. The stub keeps its scratch register on the stack, so no liveness is assumed.
   The vertical view stays: wider than 16:9 more is seen at the sides, narrower (16:10) a little less.
   TOTK_ASPECT_VERT=1 (1.4.3 only; 1.2.1 has no room for the stubs) instead widens the camera's fovy below 16:9 so the
   sides stay as at 16:9 (Vert+, aspect_math.h; factor on the data page +60). It stays off by default until its known
   issues (the TODO at aspect_install) are fixed.
   The HUD, drawn into the same 16:9 canvas, is squeezed back by nvn_mtl.m (uw_ui_squeeze). Not adjusted yet: HUD
   markers that follow objects in the world and pixel-snapped positions (5 more routines TOTK-Ultrawide widens in 1.2.1)
   sit off. */
#endif
#endif
#pragma once
#include "runtime.h"
#if defined(GAME_LM3) || defined(GAME_ORI)
#else
#include "aspect_math.h"
#endif
#include <TargetConditionals.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(GAME_LM3) || defined(GAME_ORI)
#define ASPECT_DATA_SLOT 56   /* the ratio's float on the data page after main; 0.0 = the game's own */

#endif
static _Atomic(uint32_t) *g_aspect_slot;   /* points into that page once the stubs are in */
#if defined(GAME_MVDK)
static _Atomic(uint32_t) *g_aspect_vert;   /* the Vert+ factor beside it, when Vert+ stubs are in */
static float g_aspect_wide;               /* key 4's wide step: TOTK_ASPECT's ratio, or 21:9 */
static int g_aspect_named;                /* TOTK_ASPECT gave it */
static atomic_int g_aspect_step;          /* key 4: ASPECT_STEP_GAME, _FIT or _WIDE (aspect_math.h) */
static _Atomic(uint32_t) g_aspect_view;   /* the window's width / height (frontend.m), float bits */
#elif defined(GAME_LM3) || defined(GAME_ORI)
static float g_aspect_wide;               /* the ratio key 4 switches to */
#elif defined(GAME_WONDER)
static _Atomic(uint32_t) *g_aspect_vert;   /* the Vert+ factor beside it, when Vert+ stubs are in */
static float g_aspect_wide;               /* the ratio of the wide step: the panel's pick, TOTK_ASPECT's, or 21:9 */
static int g_aspect_named;                /* TOTK_ASPECT gave it */
static atomic_int g_aspect_step;          /* ASPECT_STEP_GAME or _WIDE (the Mac), _FIT (the phone: the screen's shape) */
static _Atomic(uint32_t) g_aspect_view;   /* the drawable's width / height (frontend.m, frontend_ios.m), float bits */
#else
static _Atomic(uint32_t) *g_aspect_vert;   /* the Vert+ factor beside it, when Vert+ stubs are in */
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static float g_aspect_wide;               /* key 4's wide step: TOTK_ASPECT's ratio, or 21:9 */
#else
static float g_aspect_wide;               /* the ratio of the wide step: the panel's pick, TOTK_ASPECT's, or 21:9 */
#endif
static int g_aspect_named;                /* TOTK_ASPECT gave it */
static float g_aspect_start;              /* immutable startup TOTK_ASPECT ratio (0 without it) */
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static atomic_int g_aspect_step;          /* key 4: ASPECT_STEP_GAME, _FIT or _WIDE (aspect_math.h) */
static _Atomic(uint32_t) g_aspect_view;   /* the window's width / height (frontend.m), float bits */
#else
static atomic_int g_aspect_step;          /* ASPECT_STEP_GAME or _WIDE, _FIT (the phone: the screen's shape; the Mac: Auto or fit) */
static _Atomic(uint32_t) g_aspect_view;   /* the drawable's width / height (frontend.m, frontend_ios.m), float bits */
#if defined(GAME_ALC)
#else
static atomic_int g_aspect_fit_wanted;    /* Mac: 自适应窗口分辨率 on (settings_game.h); may come before the stubs are in */
#ifdef ASPECT_AUTO_MAC
#if !TARGET_OS_IPHONE
static atomic_int g_aspect_full;          /* Mac: the window is in full screen (frontend.m); Auto follows the screen only then */
#endif
static atomic_int g_aspect_vr_hold;       /* VR set the slot (runtime_aspect_vr): Auto's screen changes leave it alone */
#endif
#endif
#endif
#endif

#if defined(GAME_MVDK)
/* TOTK_ASPECT as a ratio (ASPECT_DISPLAY for "display", 0 when unset or "0"). A malformed value stops the start. */
static inline double aspect_requested(void) {
    double a = aspect_parse(getenv("TOTK_ASPECT"));
    if (a == ASPECT_BAD) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h>, a ratio between 0.5 and 8, or display");
    return a;
#elif defined(GAME_LM3) || defined(GAME_ORI)
/* TOTK_ASPECT as a ratio; 0 when unset or "0". A malformed value stops the start. */
static inline float aspect_requested(void) {
    const char *e = getenv("TOTK_ASPECT");
    if (!e || !*e || !strcmp(e, "0")) return 0;
    double a = 0, w, h; char rest;
    if ((sscanf(e, "%lf:%lf%c", &w, &h, &rest) == 2 || sscanf(e, "%lfx%lf%c", &w, &h, &rest) == 2) && w > 0 && h > 0) a = w / h;
    else if (sscanf(e, "%lf%c", &w, &rest) == 1) a = w;
    if (!(a >= 0.5 && a <= 8)) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8");
    return (float)a;
#elif defined(GAME_WONDER)
/* TOTK_ASPECT as a ratio (0 when unset or "0"). A malformed value stops the start. */
static inline double aspect_requested(void) {
    double a = aspect_parse(getenv("TOTK_ASPECT"));
    if (a == ASPECT_BAD) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8");
    return a;
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* TOTK_ASPECT as a ratio (ASPECT_DISPLAY for "display", 0 when unset or "0"). A malformed value stops the start. */
#else
/* TOTK_ASPECT as a ratio (0 when unset or "0"). A malformed value stops the start. */
#endif
static inline double aspect_requested(void) {
    double a = aspect_parse(getenv("TOTK_ASPECT"));
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (a == ASPECT_BAD) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h>, a ratio between 0.5 and 8, or display");
#else
    if (a == ASPECT_BAD) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8");
#endif
    return a;
#endif
}

#if defined(GAME_LM3) || defined(GAME_ORI)
#else
static inline float aspect_bits_float(uint32_t bits) { float v; memcpy(&v, &bits, 4); return v; }
static inline uint32_t aspect_float_bits(float v) { uint32_t bits; memcpy(&bits, &v, 4); return bits; }

#endif
/* The ratio in force (0 = the game's own 16:9): nvn_mtl.m stretches the picture over the window while it is set. */
#if defined(GAME_MVDK)
float runtime_aspect_now(void) { return g_aspect_slot ? aspect_bits_float(atomic_load(g_aspect_slot)) : 0; }

/* The panel (frontend.m): key 4's step, -1 where key 4 is not available; runtime_aspect_now is the ratio it shows. */
int runtime_aspect_step(void) { return g_aspect_slot ? atomic_load(&g_aspect_step) : -1; }

static const char *aspect_step_name(int step) {
    return step == ASPECT_STEP_FIT ? "fit to the window / display" : step == ASPECT_STEP_WIDE ? g_aspect_named ? "TOTK_ASPECT" : "21:9"
                                                                                             : "16:9 (the game's own)";
}

/* Puts the ratio of key 4's step (and its Vert+ factor) on the data page; logs a change. */
static void aspect_apply(void) {
    if (!g_aspect_slot) return;
    double want = aspect_step_ratio(atomic_load(&g_aspect_step), aspect_bits_float(atomic_load(&g_aspect_view)), g_aspect_wide);
    float a = aspect_effective(want), k = g_aspect_vert ? aspect_vert_factor(a) : 0;
    uint32_t old = atomic_exchange(g_aspect_slot, aspect_float_bits(a));
    if (g_aspect_vert) atomic_store(g_aspect_vert, aspect_float_bits(k));
    if (old != aspect_float_bits(a)) {
        if (a && k) fprintf(stderr, "[totk] aspect ratio %.4f, vertical view widened %.3fx (Vert+)\n", a, k);
        else if (a) fprintf(stderr, "[totk] aspect ratio %.4f\n", a);
        else fprintf(stderr, "[totk] aspect ratio 16:9 (the game's own)\n");
    }
}

/* frontend.m: the window's drawable is w x h pixels (on every change). While key 4 fits the window, the view follows. */
void runtime_aspect_view(double w, double h) {
    if (!(w > 0 && h > 0)) return;
    atomic_store(&g_aspect_view, aspect_float_bits((float)(w / h)));
    if (atomic_load(&g_aspect_step) == ASPECT_STEP_FIT) aspect_apply();
}

/* Key 4 (runtime/input.c). Returns 0 where it is not available (iPhone / iPad, other game versions). */
int runtime_aspect_toggle(void) {
    if (!g_aspect_slot) return 0;
    int step = aspect_next_step(atomic_load(&g_aspect_step), aspect_bits_float(atomic_load(&g_aspect_view)), g_aspect_wide);
    atomic_store(&g_aspect_step, step);
    aspect_apply();
    float a = runtime_aspect_now();
    if (step == ASPECT_STEP_GAME) fprintf(stderr, "[totk] key 4: 16:9 (the game's own)\n");
    else if (a) fprintf(stderr, "[totk] key 4: %s, aspect ratio %.4f%s\n", aspect_step_name(step), a,
                        step == ASPECT_STEP_FIT ? "; the view follows the window until key 4 again" : "");
    else fprintf(stderr, "[totk] key 4: %s, which is 16:9 here\n", aspect_step_name(step));
#elif defined(GAME_LM3)
float runtime_aspect_now(void) {
    if (!g_aspect_slot) return 0;
    uint32_t bits = atomic_load(g_aspect_slot); float v; memcpy(&v, &bits, 4); return v;
}

/* The settings panel (display_settings.h): 0 = the game's own 16:9, else that ratio (16:10, 21:9), which key 4 then
   switches with 16:9. Returns 0 where it is not available (iPhone / iPad, other game versions). */
int runtime_aspect_set_ratio(float r) {
    if (!g_aspect_slot) return 0;
    if (r > 0) g_aspect_wide = r;
    uint32_t bits = 0; if (r > 0) memcpy(&bits, &r, 4);
    if (atomic_exchange(g_aspect_slot, bits) != bits) fprintf(stderr, "[totk] aspect ratio %s%.4f\n", r > 0 ? "" : "16:9, the game's own: ", r > 0 ? r : 16.0 / 9.0);
    return 1;
}

/* Key 4 (runtime/input.c). Returns 0 where it is not available (iPhone / iPad, other game versions). */
int runtime_aspect_toggle(void) {
    if (!g_aspect_slot) return 0;
    float next = runtime_aspect_now() ? 0 : g_aspect_wide; uint32_t bits; memcpy(&bits, &next, 4);
    atomic_store(g_aspect_slot, bits);
    fprintf(stderr, "[totk] key 4: aspect ratio %s\n", next ? "wide" : "16:9 (the game's own)");
    if (next) fprintf(stderr, "[totk] aspect ratio %.4f\n", next);
#elif defined(GAME_ORI)
float runtime_aspect_now(void) {
    if (!g_aspect_slot) return 0;
    uint32_t bits = atomic_load(g_aspect_slot); float v; memcpy(&v, &bits, 4); return v;
}

/* Key 4 (runtime/input.c). Returns 0 where it is not available (iPhone / iPad, other game versions). */
int runtime_aspect_toggle(void) {
    if (!g_aspect_slot) return 0;
    float next = runtime_aspect_now() ? 0 : g_aspect_wide; uint32_t bits; memcpy(&bits, &next, 4);
    atomic_store(g_aspect_slot, bits);
    fprintf(stderr, "[totk] key 4: aspect ratio %s\n", next ? "wide" : "16:9 (the game's own)");
    if (next) fprintf(stderr, "[totk] aspect ratio %.4f\n", next);
#elif defined(GAME_WONDER)
float runtime_aspect_now(void) { return g_aspect_slot ? aspect_bits_float(atomic_load(g_aspect_slot)) : 0; }

/* The settings panel (frontend.m): the ratio picked, 16:9 for the game's own; 0 where the shape cannot be changed. */
float runtime_aspect_ratio(void) {
    if (!g_aspect_slot) return 0;
    int step = atomic_load(&g_aspect_step);
    return step == ASPECT_STEP_WIDE ? g_aspect_wide : step == ASPECT_STEP_FIT ? aspect_bits_float(atomic_load(&g_aspect_view)) : (float)ASPECT_GAME;
}
float runtime_aspect_start(void) { return g_aspect_named ? g_aspect_wide : 0; }   /* TOTK_ASPECT's ratio, 0 without it */

/* Puts the ratio of the panel's step (and its Vert+ factor) on the data page; logs a change. */
static void aspect_apply(void) {
    if (!g_aspect_slot) return;
    double want = aspect_step_ratio(atomic_load(&g_aspect_step), aspect_bits_float(atomic_load(&g_aspect_view)), g_aspect_wide);
    float a = aspect_effective(want), k = g_aspect_vert ? aspect_vert_factor(a) : 0;
    uint32_t old = atomic_exchange(g_aspect_slot, aspect_float_bits(a));
    if (g_aspect_vert) atomic_store(g_aspect_vert, aspect_float_bits(k));
    if (old != aspect_float_bits(a)) {
        if (a && k) fprintf(stderr, "[totk] aspect ratio %.4f, vertical view widened %.3fx (Vert+)\n", a, k);
        else if (a) fprintf(stderr, "[totk] aspect ratio %.4f\n", a);
        else fprintf(stderr, "[totk] aspect ratio 16:9 (the game's own)\n");
    }
}

/* frontend.m / frontend_ios.m: the drawable is w x h pixels (on every change). The phone's view follows it (step _FIT). */
void runtime_aspect_view(double w, double h) {
    if (!(w > 0 && h > 0)) return;
    atomic_store(&g_aspect_view, aspect_float_bits((float)(w / h)));
    if (atomic_load(&g_aspect_step) == ASPECT_STEP_FIT) aspect_apply();
}

/* The settings panel: a ratio (0.5..8; within 1% of 16:9 the game's own). Returns 0 where it is not available (iPhone /
   iPad, other game versions) or the ratio is out of range. */
int runtime_aspect_set_ratio(float r) {
    if (!g_aspect_slot || !(r >= 0.5f && r <= 8)) return 0;
    if (aspect_near(r, ASPECT_GAME)) atomic_store(&g_aspect_step, ASPECT_STEP_GAME);
    else { g_aspect_wide = r; atomic_store(&g_aspect_step, ASPECT_STEP_WIDE); }
    aspect_apply();
    float a = runtime_aspect_now();
    if (a) fprintf(stderr, "[totk] aspect: ratio %.4f\n", a); else fprintf(stderr, "[totk] aspect: 16:9 (the game's own)\n");
#else
float runtime_aspect_now(void) { return g_aspect_slot ? aspect_bits_float(atomic_load(g_aspect_slot)) : 0; }

#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* The panel (frontend.m): key 4's step, -1 where key 4 is not available; runtime_aspect_now is the ratio it shows. */
int runtime_aspect_step(void) { return g_aspect_slot ? atomic_load(&g_aspect_step) : -1; }

static const char *aspect_step_name(int step) {
    return step == ASPECT_STEP_FIT ? "fit to the window / display" : step == ASPECT_STEP_WIDE ? g_aspect_named ? "TOTK_ASPECT" : "21:9"
                                                                                             : "16:9 (the game's own)";
#else
/* The settings panel (frontend.m): the ratio picked, 16:9 for the game's own; 0 where the shape cannot be changed. */
float runtime_aspect_ratio(void) {
    if (!g_aspect_slot) return 0;
    int step = atomic_load(&g_aspect_step);
#if defined(ASPECT_AUTO_MAC) && !TARGET_OS_IPHONE
    if (step == ASPECT_STEP_FIT) { float a = runtime_aspect_now(); return a ? a : (float)ASPECT_GAME; }   /* Auto: the ratio it took */
#endif
    return step == ASPECT_STEP_WIDE ? g_aspect_wide : step == ASPECT_STEP_FIT ? aspect_bits_float(atomic_load(&g_aspect_view)) : (float)ASPECT_GAME;
#endif
}
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
float runtime_aspect_start(void) { return g_aspect_start; }   /* immutable startup TOTK_ASPECT ratio, 0 without it */
#endif

#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* Puts the ratio of key 4's step (and its Vert+ factor) on the data page; logs a change. */
#else
#if defined(GAME_ALC)
#else
/* A game whose cameras take their ratio only when made (Animal Crossing: game_patches.c) hands the new ratio to its
   live projections here; ratio 0 = the game's own. Such a game defines ASPECT_CHANGED_HOOK before including this file
   and gives the function; the other ports get this empty one. */
#ifdef ASPECT_CHANGED_HOOK
void runtime_aspect_changed(float a);
#else
static inline void runtime_aspect_changed(float a) { (void)a; }
#endif

#endif
/* Puts the ratio of the panel's step (and its Vert+ factor) on the data page; logs a change. */
#endif
static void aspect_apply(void) {
    if (!g_aspect_slot) return;
    double view = aspect_bits_float(atomic_load(&g_aspect_view));
#if defined(ASPECT_AUTO_MAC) && !TARGET_OS_IPHONE
    if (!atomic_load(&g_aspect_full)) view = 0;   /* Auto in a window: the game's 16:9 (the window keeps its own shape) */
#endif
    double want = aspect_step_ratio(atomic_load(&g_aspect_step), view, g_aspect_wide);
    float a = aspect_effective(want), k = g_aspect_vert ? aspect_vert_factor(a) : 0;
    uint32_t old = atomic_exchange(g_aspect_slot, aspect_float_bits(a));
    if (g_aspect_vert) atomic_store(g_aspect_vert, aspect_float_bits(k));
    if (old != aspect_float_bits(a)) {
        if (a && k) fprintf(stderr, "[totk] aspect ratio %.4f, vertical view widened %.3fx (Vert+)\n", a, k);
        else if (a) fprintf(stderr, "[totk] aspect ratio %.4f\n", a);
        else fprintf(stderr, "[totk] aspect ratio 16:9 (the game's own)\n");
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_ALC)
#else
        runtime_aspect_changed(a);
#endif
#endif
    }
}

#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* frontend.m: the window's drawable is w x h pixels (on every change). While key 4 fits the window, the view follows. */
#else
/* frontend.m / frontend_ios.m: the drawable is w x h pixels (on every change). The phone's view follows it (step _FIT). */
#endif
void runtime_aspect_view(double w, double h) {
    if (!(w > 0 && h > 0)) return;
    atomic_store(&g_aspect_view, aspect_float_bits((float)(w / h)));
#ifdef ASPECT_AUTO_MAC
    if (atomic_load(&g_aspect_step) == ASPECT_STEP_FIT && !atomic_load(&g_aspect_vr_hold)) aspect_apply();
#else
    if (atomic_load(&g_aspect_step) == ASPECT_STEP_FIT) aspect_apply();
#endif
#if defined(GAME_SSBU) || defined(GAME_TMNT)
}

/* Key 4 (runtime/input.c). Returns 0 where it is not available (iPhone / iPad, other game versions). */
int runtime_aspect_toggle(void) {
    if (!g_aspect_slot) return 0;
    int step = aspect_next_step(atomic_load(&g_aspect_step), aspect_bits_float(atomic_load(&g_aspect_view)), g_aspect_wide);
    atomic_store(&g_aspect_step, step);
#else
#if defined(GAME_ALC)
#else
}

#if !TARGET_OS_IPHONE
/* The settings panel's 自适应窗口分辨率 (user 2026-12-09: "想塞尔达 一样 添加 自适应分辨率", Tears of the Kingdom's switch):
   on, the camera takes the window's shape, the step the phone always uses (the drawable's width / height, frontend.m
   runtime_aspect_view on every change), so the picture fills the window with no bars; off, TOTK_ASPECT's ratio or the
   game's 16:9 again. Asked before the guest has loaded main (a start with it on, settings_restore_start), it is kept and
   aspect_install starts on it. Only Animal Crossing's panel calls it so far (games/acnh/runtime/settings_game.h). */
int runtime_aspect_fit(int on);
int runtime_aspect_fit(int on) {
    atomic_store(&g_aspect_fit_wanted, on != 0);
    if (!g_aspect_slot) return 1;
    atomic_store(&g_aspect_step, on ? ASPECT_STEP_FIT : g_aspect_named ? ASPECT_STEP_WIDE : ASPECT_STEP_GAME);
    aspect_apply();
    fprintf(stderr, "[totk] 自适应窗口分辨率 %s\n", on ? "on: the camera takes the window's shape" : "off");
    return 1;
}
#endif

/* VR (third_party/d2r_gfx/gfx/nvn/totk_vr.m, stage 2): the game renders the headset's field of view. Puts ratio a and
   Vert+ factor k (the camera's half-angle tangent times k; a negative k is the tangent itself) on the data page directly, past the panel's steps; a = 0
   gives the panel's choice back. Needs the Vert+ stubs, which VR turns on (game_patches_v143.c). 0 without them. */
int runtime_aspect_vr(float a, float k) {
    if (!g_aspect_slot || !g_aspect_vert) return 0;
#ifdef ASPECT_AUTO_MAC
    atomic_store(&g_aspect_vr_hold, a > 0);
#endif
    if (!(a > 0)) { aspect_apply(); return 1; }
    atomic_store(g_aspect_slot, aspect_float_bits(a));
    atomic_store(g_aspect_vert, aspect_float_bits(k));
    if (k < 0) fprintf(stderr, "[totk] aspect for VR: ratio %.4f, vertical view fixed (half-angle tangent %.4f)\n", a, -k);
    else fprintf(stderr, "[totk] aspect for VR: ratio %.4f, vertical view widened %.3fx\n", a, k);
    return 1;
#endif
}

#if !defined(GAME_ALC) && defined(ASPECT_AUTO_MAC)
/* Auto on the Mac (PR #2280 by @oxyp1e): in full screen the camera takes the screen's shape, so a MacBook's 16:10 area
   below the camera housing is filled (3024x1898 or so: 1.6) and a 16:9 display stays the game's own 16:9; in a window
   it is the game's 16:9 (the window keeps its own shape, with bars where it is not 16:9). It is the start unless
   TOTK_ASPECT is set (TOTK_ASPECT=0: 16:9). frontend.m reports full screen (windowDidEnter/ExitFullScreen and each
   drawable change); the settings panel's Auto choice, saved as "auto" in graphics-aspect.txt, comes back to it. */
void runtime_aspect_fullscreen(int on) {
#if TARGET_OS_IPHONE
    (void)on;
#else
    if (atomic_exchange(&g_aspect_full, on != 0) != (on != 0) && atomic_load(&g_aspect_step) == ASPECT_STEP_FIT &&
        !atomic_load(&g_aspect_vr_hold)) aspect_apply();
#endif
}
int runtime_aspect_set_auto(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    if (!g_aspect_slot) return 0;
    atomic_store(&g_aspect_step, ASPECT_STEP_FIT);
    aspect_apply();
    fprintf(stderr, "[totk] aspect: auto (the screen's shape in full screen)\n");
    return 1;
#endif
}
int runtime_aspect_auto(void) { return !TARGET_OS_IPHONE && g_aspect_slot && atomic_load(&g_aspect_step) == ASPECT_STEP_FIT; }
int runtime_aspect_auto_available(void) { return !TARGET_OS_IPHONE && g_aspect_slot != NULL; }
#endif

/* The settings panel: a ratio (0.5..8; within 1% of 16:9 the game's own). Returns 0 where it is not available (iPhone /
   iPad, other game versions) or the ratio is out of range. */
int runtime_aspect_set_ratio(float r) {
    if (!g_aspect_slot || !(r >= 0.5f && r <= 8)) return 0;
    if (aspect_near(r, ASPECT_GAME)) atomic_store(&g_aspect_step, ASPECT_STEP_GAME);
    else { g_aspect_wide = r; atomic_store(&g_aspect_step, ASPECT_STEP_WIDE); }
#endif
    aspect_apply();
    float a = runtime_aspect_now();
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (step == ASPECT_STEP_GAME) fprintf(stderr, "[totk] key 4: 16:9 (the game's own)\n");
    else if (a) fprintf(stderr, "[totk] key 4: %s, aspect ratio %.4f%s\n", aspect_step_name(step), a,
                        step == ASPECT_STEP_FIT ? "; the view follows the window until key 4 again" : "");
    else fprintf(stderr, "[totk] key 4: %s, which is 16:9 here\n", aspect_step_name(step));
#else
    if (a) fprintf(stderr, "[totk] aspect: ratio %.4f\n", a); else fprintf(stderr, "[totk] aspect: 16:9 (the game's own)\n");
#endif
#endif
    return 1;
}

#if defined(GAME_MVDK)
/* sites: instructions that leave the ratio in an s register (fdiv s<d>, ... or ldr s<d>, [x<n>, #imm]), each with a
   plain stub from stub_off (ASPECT_STUB bytes per site). The first ncam are camera sites: when vert_off is not 0 and
   the inlined setFovy is there, their fovy load also gets a Vert+ stub (ASPECT_VSTUB bytes each, from vert_off). Both
   areas are main's text padding, checked to be zero and inside the last text page; data_off is the page the loader
   reserves after main. */
static inline void aspect_install(Module *m, const char *version, const uint64_t *sites, unsigned nsite, unsigned ncam,
                                  uint64_t stub_off, uint64_t vert_off, uint64_t data_off) {
#if TARGET_OS_IPHONE
    /* The phone fills its screen (user 2026-10-23: "iphone 全屏"), as key 4 on the Mac: the camera's projection takes the
       screen's shape (2.16 on an iPhone 14), so shapes keep their proportions, and the 1280x720 canvas holding that view
       is widened back over the 1558x720 drawable. No extra memory; 1280 pixels across cover the screen's width (82%). The stubs are already in the embedded main (the iOS export runs this function on
       the Mac), so here each site is only checked to branch to its stub and the ratio slot on the data page is used.
       TOTK_ASPECT=0 (or 16:9) keeps the game's 16:9 with bars at the sides. */
    (void)ncam; (void)vert_off;
    const char *e = getenv("TOTK_ASPECT");
    if (e && (!strcmp(e, "0") || !strcmp(e, "16:9"))) { fprintf(stderr, "[totk] %s aspect ratio: 16:9 (TOTK_ASPECT=%s)\n", version, e); return; }
    if (data_off + ASPECT_DATA_SLOT + 4 > m->size) { fprintf(stderr, "[totk] %s aspect ratio: no data page after main, 16:9\n", version); return; }
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t got; memcpy(&got, m->base + sites[i], 4);
        if (got != aspect_b(sites[i], stub_off + ASPECT_STUB * i)) {
            fprintf(stderr, "[totk] %s aspect ratio: site +%#llx is not the export's stub branch (%08x), 16:9\n", version, (unsigned long long)sites[i], got);
            return;
        }
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    atomic_store(g_aspect_slot, 0);
    g_aspect_wide = (float)ASPECT_WIDE;
    atomic_store(&g_aspect_step, ASPECT_STEP_FIT);
    aspect_apply();   /* 0 until the front end reports the drawable (runtime_aspect_view) */
    fprintf(stderr, "[totk] %s aspect ratio: fills the screen (the camera takes the drawable's shape; TOTK_ASPECT=0 for 16:9)\n", version);
#else
    double req = aspect_requested();
    /* TODO(Vert+): opt-in (TOTK_ASPECT_VERT=1) until these are fixed. Known issues:
       - Some UI effects (the button-press effect, for one) sit in the wrong place below 16:9: they are drawn outside
         the HUD quads nvn_mtl.m flattens (uw_ui_squeeze) and probably need the same flattening.
       - Lighting: the first Vert+ changed only the projection's half-angle tangent, sine and cosine and left fovy
         (+0xa0) at the game's value; on 1.4.3 at 16:10 (2940x1846, key 4 on) most sunlit ground lost its light and
         shadows sat wrong. Widening the camera's fovy itself before setFovy derives the rest (this stub) fixed it in
         an A/B at that spot, and the user saw correct sun lighting, shadows and horizon in full screen on a build
         with main at 9e8a514, and again on the latest build; only the UI effects above remain. Which pass read the
         stale value was never found; anything else that reads the camera's field of view (other cameras, a copy of
         fovy) has not been checked. */
    int vert = vert_off && aspect_vert_wanted(getenv("TOTK_ASPECT_VERT"));
    void *tanf_at = vert ? runtime_symbol("tanf") : NULL, *atanf_at = vert ? runtime_symbol("atanf") : NULL;
    if (vert && (!tanf_at || !atanf_at)) { fprintf(stderr, "[totk] aspect patch: the game's tanf / atanf not found, no Vert+\n"); vert = 0; }
    uint64_t page_end = (m->text_end + 0x3fff) & ~0x3fffULL;
    if (stub_off < m->text_end || stub_off + ASPECT_STUB * nsite > page_end) runtime_fail("aspect patch: no room in main's text padding");
    if (vert && (vert_off < m->text_end || vert_off + ASPECT_VSTUB * ncam > page_end)) runtime_fail("aspect patch: no room for the Vert+ stubs");
    if (data_off + ASPECT_ATANF_SLOT + 8 > m->size) runtime_fail("aspect patch: no data page after main");
    for (unsigned i = 0; i < ASPECT_STUB * nsite; i++) if (m->base[stub_off + i]) runtime_fail("aspect patch: text padding in use");
    for (unsigned i = 0; vert && i < ASPECT_VSTUB * ncam; i++) if (m->base[vert_off + i]) runtime_fail("aspect patch: text padding for Vert+ in use");
    unsigned nvert = 0;
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t ins; memcpy(&ins, m->base + sites[i], 4);
        if (!aspect_site_ok(ins)) runtime_fail("aspect patch: the camera code does not match this game version");
        uint32_t code[74] = {0};
        uint64_t s = stub_off + ASPECT_STUB * i;
        const char *err = aspect_stub(ins, s, sites[i], data_off, code);
        uint32_t jump = aspect_b(sites[i], s);
        if (err || !jump) runtime_fail(err ? err : "aspect patch: branch out of range");
        if (vert && i < ncam) {   /* Vert+: the fovy load before it, found from the projection register */
            uint32_t around[8], before[16]; memcpy(around, m->base + sites[i] - 16, sizeof around); memcpy(before, m->base + sites[i] - 64, sizeof before);
            int p = aspect_vert_reg(around), j = p >= 0 ? aspect_fovy_at(before, (unsigned)p) : -1;
            if (j < 0) fprintf(stderr, "[totk] aspect patch: camera site +%#llx is not the expected setFovy, no Vert+ there\n", (unsigned long long)sites[i]);
            else {
                uint64_t fs = sites[i] - 64 + 4 * (uint64_t)j, vs = vert_off + ASPECT_VSTUB * i;
                uint32_t vcode[74], vjump = aspect_b(fs, vs);
                const char *verr = aspect_vstub(before[j], vs, fs, data_off, vcode);
                if (verr || !vjump) runtime_fail(verr ? verr : "aspect patch: branch out of range");
                memcpy(m->base + vs, vcode, sizeof vcode);
                memcpy(m->base + fs, &vjump, 4);
                nvert++;
            }
        }
        memcpy(m->base + s, code, ASPECT_STUB);
        memcpy(m->base + sites[i], &jump, 4);
    }
    if (nvert) {
        uint64_t fa = (uint64_t)(uintptr_t)tanf_at, fb = (uint64_t)(uintptr_t)atanf_at;
        memcpy(m->base + data_off + ASPECT_TANF_SLOT, &fa, 8); memcpy(m->base + data_off + ASPECT_ATANF_SLOT, &fb, 8);
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    if (nvert) g_aspect_vert = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_VERT_SLOT);
    atomic_store(g_aspect_slot, 0);
    if (g_aspect_vert) atomic_store(g_aspect_vert, 0);
    g_aspect_named = req > 0;
    g_aspect_wide = req > 0 ? (float)req : (float)ASPECT_WIDE;
    int step = req > 0 ? ASPECT_STEP_WIDE : req == ASPECT_DISPLAY ? ASPECT_STEP_FIT : ASPECT_STEP_GAME;
    atomic_store(&g_aspect_step, step);
    aspect_apply();
    char wide[48]; if (g_aspect_named) snprintf(wide, sizeof wide, "%.4f (TOTK_ASPECT)", g_aspect_wide); else snprintf(wide, sizeof wide, "21:9");
    fprintf(stderr, "[totk] %s aspect ratio: key 4 cycles 16:9 / fit to the window / %s, starts at %s; %u site(s), %s, stubs +%#llx\n",
            version, wide, aspect_step_name(step), nsite,
            nvert ? "Vert+ below 16:9 (TOTK_ASPECT_VERT=1, experimental: some UI effects sit off)" : "vertical view kept below 16:9 (TOTK_ASPECT_VERT=1: Vert+, experimental)",
            (unsigned long long)stub_off);
#endif
}
#elif defined(GAME_LM3)
static inline uint32_t aspect_branch(uint64_t from, uint64_t to) {
    int64_t d = (int64_t)to - (int64_t)from;
    if ((d & 3) || d < -(1 << 27) || d >= (1 << 27)) runtime_fail("aspect patch: branch out of range");
    return 0x14000000u | ((uint32_t)(d >> 2) & 0x3ffffff);
}

#define ASPECT_STUB 48   /* bytes per patched instruction (12 words) */

/* sites: instructions that leave the ratio in an s register (fdiv s<d>, ..., ldr s<d>, [x<n>, #imm] or
   ldp s<d>, s<e>, [x<n>, #imm]; the first register). Stubs go to main's text padding from stub_off, checked to be zero and inside the last text page;
   data_off is the page the loader reserves after main. Only a ratio near 16:9 (1.5 to 2) is replaced, so cameras
   that draw other shapes (square shadow and reflection views) keep theirs. Mac only. */
static inline void aspect_install(Module *m, const char *version, const uint64_t *sites, unsigned nsite, uint64_t stub_off, uint64_t data_off) {
#if TARGET_OS_IPHONE
    (void)m; (void)version; (void)sites; (void)nsite; (void)stub_off; (void)data_off;
#else
    float start = aspect_requested();
    g_aspect_wide = start ? start : 21.0f / 9.0f;
    uint64_t page_end = (m->text_end + 0xfff) & ~0xfffULL;   /* the game's read-only data starts at the next 4 KiB */
    if (stub_off < m->text_end || stub_off + ASPECT_STUB * nsite > page_end) runtime_fail("aspect patch: no room in main's text padding");
    if (data_off + ASPECT_DATA_SLOT + 4 > m->size) runtime_fail("aspect patch: no data page after main");
    for (unsigned i = 0; i < ASPECT_STUB * nsite; i++) if (m->base[stub_off + i]) runtime_fail("aspect patch: text padding in use");
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t ins; memcpy(&ins, m->base + sites[i], 4);
        unsigned rn = (ins >> 5) & 31, rt2 = (ins >> 10) & 31, d = ins & 31;
        int ldr = (ins & 0xffc00000) == 0xbd400000, ldp = (ins & 0xffc00000) == 0x2d400000, fdiv = (ins & 0xffe0fc00) == 0x1e201800;
        if ((!ldr && !ldp && !fdiv) || (!fdiv && (rn == 10 || rn == 11)) || (ldp && rt2 == d)) runtime_fail("aspect patch: the camera code does not match this game version");
        uint64_t s = stub_off + ASPECT_STUB * i;
        int64_t pages = (int64_t)(data_off >> 12) - (int64_t)((s + 8) >> 12);   /* the module base is page aligned */
        if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("aspect patch: data page out of ADRP range");
        uint32_t imm = (uint32_t)pages & 0x1fffff;
        uint32_t stub[12] = {
            ins,                                                              /* the game's own load: its ratio in s<d> */
            0xa9bf2fea,                                                       /* stp x10, x11, [sp, #-16]! */
            0x90000000u | ((imm & 3) << 29) | ((imm >> 2) << 5) | 10,         /* adrp x10, <data page> */
            0xb9400000u | ((uint32_t)(ASPECT_DATA_SLOT / 4) << 10) | (10 << 5) | 11, /* ldr w11, [x10, #slot] */
            0x34000000u | (6 << 5) | 11,                                      /* cbz w11, out (+6 words): off */
            0x1e260000u | (d << 5) | 10,                                      /* fmov w10, s<d> */
            0x53167d4au,                                                      /* lsr w10, w10, #22 */
            0x7103fd5fu,                                                      /* cmp w10, #0xff: the ratio is in [1.5, 2) */
            0x54000041u,                                                      /* b.ne out (+2 words) */
            0x1e270000u | (11 << 5) | d,                                      /* fmov s<d>, w11: the chosen ratio */
            0xa8c12fea,                                                       /* out: ldp x10, x11, [sp], #16 */
            aspect_branch(s + 44, sites[i] + 4)};                             /* b <after the instruction> */
        memcpy(m->base + s, stub, sizeof stub);
        uint32_t jump = aspect_branch(sites[i], s);
        memcpy(m->base + sites[i], &jump, 4);
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    uint32_t bits = 0; if (start) memcpy(&bits, &start, 4);
    atomic_store(g_aspect_slot, bits);
    fprintf(stderr, "[totk] %s ultrawide: key 4 switches 16:9 / %.4f (TOTK_ASPECT), starts %s; %u camera site(s), stubs +%#llx\n",
            version, g_aspect_wide, start ? "wide" : "at 16:9", nsite, (unsigned long long)stub_off);
#endif
}
#elif defined(GAME_ORI)
static inline uint32_t aspect_branch(uint64_t from, uint64_t to) {
    int64_t d = (int64_t)to - (int64_t)from;
    if ((d & 3) || d < -(1 << 27) || d >= (1 << 27)) runtime_fail("aspect patch: branch out of range");
    return 0x14000000u | ((uint32_t)(d >> 2) & 0x3ffffff);
}

#define ASPECT_STUB 32   /* bytes per patched instruction */

/* sites: instructions that leave the ratio in an s register (fdiv s<d>, ... or ldr s<d>, [x<n>, #imm]). Stubs go to
   main's text padding from stub_off, checked to be zero and inside the last text page; data_off is the page the loader
   reserves after main. Mac only. */
static inline void aspect_install(Module *m, const char *version, const uint64_t *sites, unsigned nsite, uint64_t stub_off, uint64_t data_off) {
#if TARGET_OS_IPHONE
    (void)m; (void)version; (void)sites; (void)nsite; (void)stub_off; (void)data_off;
#else
    float start = aspect_requested();
    g_aspect_wide = start ? start : 21.0f / 9.0f;
    uint64_t page_end = (m->text_end + 0x3fff) & ~0x3fffULL;
    if (stub_off < m->text_end || stub_off + ASPECT_STUB * nsite > page_end) runtime_fail("aspect patch: no room in main's text padding");
    if (data_off + ASPECT_DATA_SLOT + 4 > m->size) runtime_fail("aspect patch: no data page after main");
    for (unsigned i = 0; i < ASPECT_STUB * nsite; i++) if (m->base[stub_off + i]) runtime_fail("aspect patch: text padding in use");
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t ins; memcpy(&ins, m->base + sites[i], 4);
        if ((ins & 0xffe0fc00) != 0x1e201800 && (ins & 0xffc00000) != 0xbd400000)
            runtime_fail("aspect patch: the camera code does not match this game version");
        uint64_t s = stub_off + ASPECT_STUB * i;
        int64_t pages = (int64_t)(data_off >> 12) - (int64_t)((s + 8) >> 12);   /* the module base is page aligned */
        if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("aspect patch: data page out of ADRP range");
        uint32_t imm = (uint32_t)pages & 0x1fffff;
        uint32_t stub[8] = {
            ins,                                                              /* the game's own ratio into s<d> */
            0xf81f0fea,                                                       /* str x10, [sp, #-16]! */
            0x90000000u | ((imm & 3) << 29) | ((imm >> 2) << 5) | 10,         /* adrp x10, <data page> */
            0xb9400000u | ((uint32_t)(ASPECT_DATA_SLOT / 4) << 10) | (10 << 5) | 10, /* ldr w10, [x10, #slot] */
            0x3400004au,                                                      /* cbz w10, +8: off, keep it */
            0x1e270000u | (10 << 5) | (ins & 31),                             /* fmov s<d>, w10: the wide ratio */
            0xf84107ea,                                                       /* ldr x10, [sp], #16 */
            aspect_branch(s + 28, sites[i] + 4)};                             /* b <after the instruction> */
        memcpy(m->base + s, stub, sizeof stub);
        uint32_t jump = aspect_branch(sites[i], s);
        memcpy(m->base + sites[i], &jump, 4);
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    uint32_t bits = 0; if (start) memcpy(&bits, &start, 4);
    atomic_store(g_aspect_slot, bits);
    fprintf(stderr, "[totk] %s ultrawide: key 4 switches 16:9 / %.4f (TOTK_ASPECT), starts %s; %u camera site(s), stubs +%#llx\n",
            version, g_aspect_wide, start ? "wide" : "at 16:9", nsite, (unsigned long long)stub_off);
#endif
}
#elif defined(GAME_WONDER)
/* sites: instructions that leave the ratio in an s register (fdiv s<d>, ... or ldr s<d>, [x<n>, #imm]), each with a
   plain stub from stub_off (ASPECT_STUB bytes per site). The first ncam are camera sites: when vert_off is not 0 and
   the inlined setFovy is there, their fovy load also gets a Vert+ stub (ASPECT_VSTUB bytes each, from vert_off). Both
   areas are main's text padding, checked to be zero and inside the last text page; data_off is the page the loader
   reserves after main. */
static inline void aspect_install(Module *m, const char *version, const uint64_t *sites, unsigned nsite, unsigned ncam,
                                  uint64_t stub_off, uint64_t vert_off, uint64_t data_off) {
#if TARGET_OS_IPHONE
    /* The phone fills its screen (user 2026-10-23: "iphone 全屏"), as key 4 on the Mac: the camera's projection takes the
       screen's shape (2.16 on an iPhone 14), so shapes keep their proportions, and the 1280x720 canvas holding that view
       is widened back over the 1558x720 drawable. No extra memory; 1280 pixels across cover the screen's width (82%). The stubs are already in the embedded main (the iOS export runs this function on
       the Mac), so here each site is only checked to branch to its stub and the ratio slot on the data page is used.
       TOTK_ASPECT=0 (or 16:9) keeps the game's 16:9 with bars at the sides. */
    (void)ncam; (void)vert_off;
    const char *e = getenv("TOTK_ASPECT");
    if (e && (!strcmp(e, "0") || !strcmp(e, "16:9"))) { fprintf(stderr, "[totk] %s aspect ratio: 16:9 (TOTK_ASPECT=%s)\n", version, e); return; }
    if (data_off + ASPECT_DATA_SLOT + 4 > m->size) { fprintf(stderr, "[totk] %s aspect ratio: no data page after main, 16:9\n", version); return; }
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t got; memcpy(&got, m->base + sites[i], 4);
        if (got != aspect_b(sites[i], stub_off + ASPECT_STUB * i)) {
            fprintf(stderr, "[totk] %s aspect ratio: site +%#llx is not the export's stub branch (%08x), 16:9\n", version, (unsigned long long)sites[i], got);
            return;
        }
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    atomic_store(g_aspect_slot, 0);
    g_aspect_wide = (float)ASPECT_WIDE;
    atomic_store(&g_aspect_step, ASPECT_STEP_FIT);
    aspect_apply();   /* 0 until the front end reports the drawable (runtime_aspect_view) */
    fprintf(stderr, "[totk] %s aspect ratio: fills the screen (the camera takes the drawable's shape; TOTK_ASPECT=0 for 16:9)\n", version);
#else
    double req = aspect_requested();
    /* TODO(Vert+): opt-in (TOTK_ASPECT_VERT=1) until these are fixed. Known issues:
       - Some UI effects (the button-press effect, for one) sit in the wrong place below 16:9: they are drawn outside
         the HUD quads nvn_mtl.m flattens (uw_ui_squeeze) and probably need the same flattening.
       - Lighting: the first Vert+ changed only the projection's half-angle tangent, sine and cosine and left fovy
         (+0xa0) at the game's value; on 1.4.3 at 16:10 (2940x1846, key 4 on) most sunlit ground lost its light and
         shadows sat wrong. Widening the camera's fovy itself before setFovy derives the rest (this stub) fixed it in
         an A/B at that spot, and the user saw correct sun lighting, shadows and horizon in full screen on a build
         with main at 9e8a514, and again on the latest build; only the UI effects above remain. Which pass read the
         stale value was never found; anything else that reads the camera's field of view (other cameras, a copy of
         fovy) has not been checked. */
    int vert = vert_off && aspect_vert_wanted(getenv("TOTK_ASPECT_VERT"));
    void *tanf_at = vert ? runtime_symbol("tanf") : NULL, *atanf_at = vert ? runtime_symbol("atanf") : NULL;
    if (vert && (!tanf_at || !atanf_at)) { fprintf(stderr, "[totk] aspect patch: the game's tanf / atanf not found, no Vert+\n"); vert = 0; }
    uint64_t page_end = (m->text_end + 0x3fff) & ~0x3fffULL;
    if (stub_off < m->text_end || stub_off + ASPECT_STUB * nsite > page_end) runtime_fail("aspect patch: no room in main's text padding");
    if (vert && (vert_off < m->text_end || vert_off + ASPECT_VSTUB * ncam > page_end)) runtime_fail("aspect patch: no room for the Vert+ stubs");
    if (data_off + ASPECT_ATANF_SLOT + 8 > m->size) runtime_fail("aspect patch: no data page after main");
    for (unsigned i = 0; i < ASPECT_STUB * nsite; i++) if (m->base[stub_off + i]) runtime_fail("aspect patch: text padding in use");
    for (unsigned i = 0; vert && i < ASPECT_VSTUB * ncam; i++) if (m->base[vert_off + i]) runtime_fail("aspect patch: text padding for Vert+ in use");
    unsigned nvert = 0;
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t ins; memcpy(&ins, m->base + sites[i], 4);
        if (!aspect_site_ok(ins)) runtime_fail("aspect patch: the camera code does not match this game version");
        uint32_t code[74] = {0};
        uint64_t s = stub_off + ASPECT_STUB * i;
        const char *err = aspect_stub(ins, s, sites[i], data_off, code);
        uint32_t jump = aspect_b(sites[i], s);
        if (err || !jump) runtime_fail(err ? err : "aspect patch: branch out of range");
        if (vert && i < ncam) {   /* Vert+: the fovy load before it, found from the projection register */
            uint32_t around[8], before[16]; memcpy(around, m->base + sites[i] - 16, sizeof around); memcpy(before, m->base + sites[i] - 64, sizeof before);
            int p = aspect_vert_reg(around), j = p >= 0 ? aspect_fovy_at(before, (unsigned)p) : -1;
            if (j < 0) fprintf(stderr, "[totk] aspect patch: camera site +%#llx is not the expected setFovy, no Vert+ there\n", (unsigned long long)sites[i]);
            else {
                uint64_t fs = sites[i] - 64 + 4 * (uint64_t)j, vs = vert_off + ASPECT_VSTUB * i;
                uint32_t vcode[74], vjump = aspect_b(fs, vs);
                const char *verr = aspect_vstub(before[j], vs, fs, data_off, vcode);
                if (verr || !vjump) runtime_fail(verr ? verr : "aspect patch: branch out of range");
                memcpy(m->base + vs, vcode, sizeof vcode);
                memcpy(m->base + fs, &vjump, 4);
                nvert++;
            }
        }
        memcpy(m->base + s, code, ASPECT_STUB);
        memcpy(m->base + sites[i], &jump, 4);
    }
    if (nvert) {
        uint64_t fa = (uint64_t)(uintptr_t)tanf_at, fb = (uint64_t)(uintptr_t)atanf_at;
        memcpy(m->base + data_off + ASPECT_TANF_SLOT, &fa, 8); memcpy(m->base + data_off + ASPECT_ATANF_SLOT, &fb, 8);
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    if (nvert) g_aspect_vert = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_VERT_SLOT);
    atomic_store(g_aspect_slot, 0);
    if (g_aspect_vert) atomic_store(g_aspect_vert, 0);
    g_aspect_named = req > 0;
    g_aspect_wide = req > 0 ? (float)req : (float)ASPECT_WIDE;
    atomic_store(&g_aspect_step, req > 0 ? ASPECT_STEP_WIDE : ASPECT_STEP_GAME);
    aspect_apply();
    char start[48]; if (g_aspect_named) snprintf(start, sizeof start, "%.4f (TOTK_ASPECT)", g_aspect_wide); else snprintf(start, sizeof start, "16:9");
    fprintf(stderr, "[totk] %s aspect ratio: the settings panel picks 16:9 / 16:10 / 21:9 / 32:9, starts at %s; %u site(s), %s, stubs +%#llx\n",
            version, start, nsite,
            nvert ? "Vert+ below 16:9 (TOTK_ASPECT_VERT=1, experimental: some UI effects sit off)" : "vertical view kept below 16:9 (TOTK_ASPECT_VERT=1: Vert+, experimental)",
            (unsigned long long)stub_off);
#endif
}
#else
/* sites: instructions that leave the ratio in an s register (fdiv s<d>, ... or ldr s<d>, [x<n>, #imm]), each with a
   plain stub from stub_off (ASPECT_STUB bytes per site). The first ncam are camera sites: when vert_off is not 0 and
   the inlined setFovy is there, their fovy load also gets a Vert+ stub (ASPECT_VSTUB bytes each, from vert_off). Both
   areas are main's text padding, checked to be zero and inside the last text page; data_off is the page the loader
   reserves after main. */
static inline void aspect_install(Module *m, const char *version, const uint64_t *sites, unsigned nsite, unsigned ncam,
                                  uint64_t stub_off, uint64_t vert_off, uint64_t data_off) {
#if TARGET_OS_IPHONE
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    (void)m; (void)version; (void)sites; (void)nsite; (void)ncam; (void)stub_off; (void)vert_off; (void)data_off;
#else
    /* The phone fills its screen (user 2026-10-23: "iphone 全屏"), as key 4 on the Mac: the camera's projection takes the
       screen's shape (2.16 on an iPhone 14), so shapes keep their proportions, and the 1280x720 canvas holding that view
       is widened back over the 1558x720 drawable. No extra memory; 1280 pixels across cover the screen's width (82%). The stubs are already in the embedded main (the iOS export runs this function on
       the Mac), so here each site is only checked to branch to its stub and the ratio slot on the data page is used.
       TOTK_ASPECT=0 (or 16:9) keeps the game's 16:9 with bars at the sides. */
    (void)ncam; (void)vert_off;
    const char *e = getenv("TOTK_ASPECT");
    if (e && (!strcmp(e, "0") || !strcmp(e, "16:9"))) { fprintf(stderr, "[totk] %s aspect ratio: 16:9 (TOTK_ASPECT=%s)\n", version, e); return; }
    if (data_off + ASPECT_DATA_SLOT + 4 > m->size) { fprintf(stderr, "[totk] %s aspect ratio: no data page after main, 16:9\n", version); return; }
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t got; memcpy(&got, m->base + sites[i], 4);
        if (got != aspect_b(sites[i], stub_off + ASPECT_STUB * i)) {
            fprintf(stderr, "[totk] %s aspect ratio: site +%#llx is not the export's stub branch (%08x), 16:9\n", version, (unsigned long long)sites[i], got);
            return;
        }
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    atomic_store(g_aspect_slot, 0);
    g_aspect_wide = (float)ASPECT_WIDE;
    atomic_store(&g_aspect_step, ASPECT_STEP_FIT);
    aspect_apply();   /* 0 until the front end reports the drawable (runtime_aspect_view) */
    fprintf(stderr, "[totk] %s aspect ratio: fills the screen (the camera takes the drawable's shape; TOTK_ASPECT=0 for 16:9)\n", version);
#endif
#else
    double req = aspect_requested();
    /* TODO(Vert+): opt-in (TOTK_ASPECT_VERT=1) until these are fixed. Known issues:
       - Some UI effects (the button-press effect, for one) sit in the wrong place below 16:9: they are drawn outside
         the HUD quads nvn_mtl.m flattens (uw_ui_squeeze) and probably need the same flattening.
       - Lighting: the first Vert+ changed only the projection's half-angle tangent, sine and cosine and left fovy
         (+0xa0) at the game's value; on 1.4.3 at 16:10 (2940x1846, key 4 on) most sunlit ground lost its light and
         shadows sat wrong. Widening the camera's fovy itself before setFovy derives the rest (this stub) fixed it in
         an A/B at that spot, and the user saw correct sun lighting, shadows and horizon in full screen on a build
         with main at 9e8a514, and again on the latest build; only the UI effects above remain. Which pass read the
         stale value was never found; anything else that reads the camera's field of view (other cameras, a copy of
         fovy) has not been checked. */
    int vert = vert_off && aspect_vert_wanted(getenv("TOTK_ASPECT_VERT"));
    void *tanf_at = vert ? runtime_symbol("tanf") : NULL, *atanf_at = vert ? runtime_symbol("atanf") : NULL;
    if (vert && (!tanf_at || !atanf_at)) { fprintf(stderr, "[totk] aspect patch: the game's tanf / atanf not found, no Vert+\n"); vert = 0; }
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_ALC)
#else
    /* An area is main's text padding (below its first read-only page) or the patch area's tail (after the rewritten
       image, below the loader's data page: 1.4.3, text_padding_v143.h). */
#endif
#endif
    uint64_t page_end = (m->text_end + 0x3fff) & ~0x3fffULL;
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (stub_off < m->text_end || stub_off + ASPECT_STUB * nsite > page_end) runtime_fail("aspect patch: no room in main's text padding");
    if (vert && (vert_off < m->text_end || vert_off + ASPECT_VSTUB * ncam > page_end)) runtime_fail("aspect patch: no room for the Vert+ stubs");
#else
#if defined(GAME_ALC)
    if (stub_off < m->text_end || stub_off + ASPECT_STUB * nsite > page_end) runtime_fail("aspect patch: no room in main's text padding");
    if (vert && (vert_off < m->text_end || vert_off + ASPECT_VSTUB * ncam > page_end)) runtime_fail("aspect patch: no room for the Vert+ stubs");
#else
#define ASPECT_ROOM(at, len) (((at) >= m->text_end && (at) + (len) <= page_end) || ((at) >= m->file_size && (at) + (len) <= data_off))
    if (!ASPECT_ROOM(stub_off, ASPECT_STUB * nsite)) runtime_fail("aspect patch: no room for the stubs");
    if (vert && !ASPECT_ROOM(vert_off, ASPECT_VSTUB * ncam)) runtime_fail("aspect patch: no room for the Vert+ stubs");
#undef ASPECT_ROOM
#endif
#endif
    if (data_off + ASPECT_ATANF_SLOT + 8 > m->size) runtime_fail("aspect patch: no data page after main");
    for (unsigned i = 0; i < ASPECT_STUB * nsite; i++) if (m->base[stub_off + i]) runtime_fail("aspect patch: text padding in use");
    for (unsigned i = 0; vert && i < ASPECT_VSTUB * ncam; i++) if (m->base[vert_off + i]) runtime_fail("aspect patch: text padding for Vert+ in use");
    unsigned nvert = 0;
    for (unsigned i = 0; i < nsite; i++) {
        uint32_t ins; memcpy(&ins, m->base + sites[i], 4);
        if (!aspect_site_ok(ins)) runtime_fail("aspect patch: the camera code does not match this game version");
        uint32_t code[74] = {0};
        uint64_t s = stub_off + ASPECT_STUB * i;
        const char *err = aspect_stub(ins, s, sites[i], data_off, code);
        uint32_t jump = aspect_b(sites[i], s);
        if (err || !jump) runtime_fail(err ? err : "aspect patch: branch out of range");
        if (vert && i < ncam) {   /* Vert+: the fovy load before it, found from the projection register */
            uint32_t around[8], before[16]; memcpy(around, m->base + sites[i] - 16, sizeof around); memcpy(before, m->base + sites[i] - 64, sizeof before);
            int p = aspect_vert_reg(around), j = p >= 0 ? aspect_fovy_at(before, (unsigned)p) : -1;
            if (j < 0) fprintf(stderr, "[totk] aspect patch: camera site +%#llx is not the expected setFovy, no Vert+ there\n", (unsigned long long)sites[i]);
            else {
                uint64_t fs = sites[i] - 64 + 4 * (uint64_t)j, vs = vert_off + ASPECT_VSTUB * i;
#if defined(GAME_SSBU) || defined(GAME_TMNT)
                uint32_t vcode[74], vjump = aspect_b(fs, vs);
#else
#if defined(GAME_ALC)
                uint32_t vcode[74], vjump = aspect_b(fs, vs);
#else
                uint32_t vcode[76], vjump = aspect_b(fs, vs);
#endif
#endif
                const char *verr = aspect_vstub(before[j], vs, fs, data_off, vcode);
                if (verr || !vjump) runtime_fail(verr ? verr : "aspect patch: branch out of range");
                memcpy(m->base + vs, vcode, sizeof vcode);
                memcpy(m->base + fs, &vjump, 4);
                nvert++;
            }
        }
        memcpy(m->base + s, code, ASPECT_STUB);
        memcpy(m->base + sites[i], &jump, 4);
    }
    if (nvert) {
        uint64_t fa = (uint64_t)(uintptr_t)tanf_at, fb = (uint64_t)(uintptr_t)atanf_at;
        memcpy(m->base + data_off + ASPECT_TANF_SLOT, &fa, 8); memcpy(m->base + data_off + ASPECT_ATANF_SLOT, &fb, 8);
    }
    g_aspect_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_DATA_SLOT);
    if (nvert) g_aspect_vert = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ASPECT_VERT_SLOT);
    atomic_store(g_aspect_slot, 0);
    if (g_aspect_vert) atomic_store(g_aspect_vert, 0);
    g_aspect_named = req > 0;
    g_aspect_start = req > 0 ? (float)req : 0;
    g_aspect_wide = req > 0 ? (float)req : (float)ASPECT_WIDE;
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    int step = req > 0 ? ASPECT_STEP_WIDE : req == ASPECT_DISPLAY ? ASPECT_STEP_FIT : ASPECT_STEP_GAME;
    atomic_store(&g_aspect_step, step);
    aspect_apply();
    char wide[48]; if (g_aspect_named) snprintf(wide, sizeof wide, "%.4f (TOTK_ASPECT)", g_aspect_wide); else snprintf(wide, sizeof wide, "21:9");
    fprintf(stderr, "[totk] %s aspect ratio: key 4 cycles 16:9 / fit to the window / %s, starts at %s; %u site(s), %s, stubs +%#llx\n",
            version, wide, aspect_step_name(step), nsite,
#else
#if defined(GAME_ALC)
    atomic_store(&g_aspect_step, req > 0 ? ASPECT_STEP_WIDE : ASPECT_STEP_GAME);
    aspect_apply();
    char start[48]; if (g_aspect_named) snprintf(start, sizeof start, "%.4f (TOTK_ASPECT)", g_aspect_wide); else snprintf(start, sizeof start, "16:9");
    fprintf(stderr, "[totk] %s aspect ratio: the settings panel picks 16:9 / 16:10 / 21:9 / 32:9, starts at %s; %u site(s), %s, stubs +%#llx\n",
            version, start, nsite,
#elif defined(ASPECT_AUTO_MAC)
    const char *ae = getenv("TOTK_ASPECT");
    atomic_store(&g_aspect_step, req > 0 ? ASPECT_STEP_WIDE : (ae && *ae) ? ASPECT_STEP_GAME : ASPECT_STEP_FIT);
    aspect_apply();
    char start[48]; if (g_aspect_named) snprintf(start, sizeof start, "%.4f (TOTK_ASPECT)", g_aspect_wide); else snprintf(start, sizeof start, (ae && *ae) ? "16:9" : "auto");
    fprintf(stderr, "[totk] %s aspect ratio: the settings panel picks Auto / 16:9 / 16:10 / 21:9 / 32:9, starts at %s; %u site(s), %s, stubs +%#llx\n",
            version, start, nsite,
#else
    atomic_store(&g_aspect_step, atomic_load(&g_aspect_fit_wanted) ? ASPECT_STEP_FIT : req > 0 ? ASPECT_STEP_WIDE : ASPECT_STEP_GAME);
    aspect_apply();   /* FIT: the drawable frontend.m reported before main was loaded */
    char start[48]; if (g_aspect_named) snprintf(start, sizeof start, "%.4f (TOTK_ASPECT)", g_aspect_wide); else snprintf(start, sizeof start, "16:9");
    fprintf(stderr, "[totk] %s aspect ratio: the settings panel picks 16:9 / 16:10 / 21:9 / 32:9, starts at %s; %u site(s), %s, stubs +%#llx\n",
            version, start, nsite,
#endif
#endif
            nvert ? "Vert+ below 16:9 (TOTK_ASPECT_VERT=1, experimental: some UI effects sit off)" : "vertical view kept below 16:9 (TOTK_ASPECT_VERT=1: Vert+, experimental)",
            (unsigned long long)stub_off);
#endif
}
#endif
