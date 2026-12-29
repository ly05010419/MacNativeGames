/* Breath of the Wild's picture ratio: game_patches_botw.c (1.6.0, 1.9.0) and bw2_patches.h (the Nintendo Switch 2 Edition)
   include it after their UW_CAMERA_SINGLETON (the main camera's pointer) and UW_PERSPECTIVE_VTABLE (its projection's
   class), and define botw_aspect_writer: the version's camera update, rewritten to take the ratio from g_uw_word while it
   is not 0.0. The whole mechanism: the comment above UW_CAMERA_SINGLETON in game_patches_botw.c. */
#include "aspect_math.h"
static _Atomic uint32_t *g_uw_word;          /* the ratio the writer reads, on the data page; 0.0 = the game's own */
static void botw_aspect_writer(Module *m);   /* rewrites the camera update and sets g_uw_word */
static uint8_t *g_uw_main;
static float g_uw_wide;
static _Atomic(uint32_t) g_uw_wide_bits;     /* atomic mirror of g_uw_wide for the present thread */
static float g_uw_start;   /* TOTK_ASPECT's ratio, 0 without it */
static _Atomic(uint32_t) g_uw_on;
static int g_uw_written;        /* the field holds the wide ratio this code wrote (present thread only) */
static float g_uw_written_val;  /* the wide ratio written to the projection field (present thread only) */
static _Atomic(uint32_t) g_uw_effective_bits;   /* float bits of the wide ratio confirmed in the camera field; 0 = not effective */
static _Atomic(uint32_t) g_uw_view_bits;     /* runtime_aspect_view: the drawable's width / height, float bits */
#if !TARGET_OS_IPHONE
static _Atomic int g_uw_auto;   /* Mac Auto (PR #2280): the screen's shape in full screen, 16:9 in a window */
static _Atomic int g_uw_full;   /* Mac: the window is in full screen (frontend.m) */
#endif
static inline float botw_aspect_bits_float(uint32_t bits) { float v; memcpy(&v, &bits, 4); return v; }
static inline uint32_t botw_aspect_float_bits(float v) { uint32_t bits; memcpy(&bits, &v, 4); return bits; }
static float aspect_requested(void) {   /* TOTK's parser (aspect_math.h); "display" is not taken here */
    double a = aspect_parse(getenv("TOTK_ASPECT"));
    if (a < 0) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8");
    return (float)a;
}
static void botw_aspect_word(int on) {
    uint32_t wb = botw_aspect_float_bits(g_uw_wide);
    atomic_store(&g_uw_wide_bits, wb);
    if (!on || atomic_load(&g_uw_effective_bits) != wb) atomic_store(&g_uw_effective_bits, 0);
    if (g_uw_word) atomic_store(g_uw_word, on ? wb : 0u);
}
#if TARGET_OS_IPHONE
static void botw_aspect_phone(float a);
#else
static void botw_aspect_auto_apply(void) {
    double view = atomic_load(&g_uw_full) ? (double)botw_aspect_bits_float(atomic_load(&g_uw_view_bits)) : 0.0;
    float a = aspect_effective(view);
    uint32_t old = g_uw_word ? atomic_load(g_uw_word) : 0u;
    if (a > 0) {
        g_uw_wide = a;
        atomic_store(&g_uw_on, 1);
        botw_aspect_word(1);
    } else {
        atomic_store(&g_uw_on, 0);
        botw_aspect_word(0);
    }
    uint32_t cur = g_uw_word ? atomic_load(g_uw_word) : 0u;
    if (cur != old) {
        if (a > 0) fprintf(stderr, "[botw] aspect ratio %.4f\n", a);
        else fprintf(stderr, "[botw] aspect ratio 16:9 (the game's own)\n");
    }
}
#endif
static void botw_aspect_install(Module *m) {
    float start = aspect_requested();
    g_uw_wide = start ? start : (float)ASPECT_WIDE; g_uw_start = start;
    g_uw_main = m->base;
#if !TARGET_OS_IPHONE
    atomic_store(&g_uw_auto, 0);   /* Auto is a choice, not the start: start stays 16:9 (commit 66671520) */
#endif
    atomic_store(&g_uw_on, start != 0);
    atomic_store(&g_uw_effective_bits, 0);
    botw_aspect_writer(m); botw_aspect_word(start != 0);
    fprintf(stderr, "[botw] ultrawide: the settings panel picks Auto / 16:9 / 16:10 / 21:9 / 32:9, starts %s (%.4f)\n",
            start ? "wide" : "at 16:9", g_uw_wide);
#if TARGET_OS_IPHONE
    float view = botw_aspect_bits_float(atomic_load(&g_uw_view_bits));
    if (view > 0) botw_aspect_phone(view);   /* the phone's screen was reported first */
#endif
}
static void botw_aspect_apply(void) {
    if (!g_uw_main) return;
    uint64_t s; memcpy(&s, g_uw_main + UW_CAMERA_SINGLETON, 8);
    if (!s) { static int told; if (atomic_load(&g_uw_on) && !told++) fprintf(stderr, "[botw] ultrawide: the main camera is not made yet\n"); return; }   /* the camera singleton is not made yet */
    uint8_t *proj = (uint8_t *)(uintptr_t)(s + 0x38);
    uint64_t vt; memcpy(&vt, proj, 8);
    if (vt != (uintptr_t)g_uw_main + UW_PERSPECTIVE_VTABLE) runtime_fail("ultrawide: the main camera is not a sead::PerspectiveProjection in this game version");
    float now; memcpy(&now, proj + 0xb0, 4);
    const float game = 16.0f / 9.0f;
    float wide = botw_aspect_bits_float(atomic_load(&g_uw_wide_bits));
    if (atomic_load(&g_uw_on)) {
        if (now == wide) { atomic_store(&g_uw_effective_bits, botw_aspect_float_bits(wide)); g_uw_written_val = wide; return; }
        if (fabsf(now - game) > 1e-4f && !(g_uw_written && now == g_uw_written_val)) {   /* not set up yet (the constructor's 4:3) or another ratio: left as it is */
            static float told; if (now != told) { told = now; fprintf(stderr, "[botw] ultrawide: main camera aspect %g, not 16:9: left as it is\n", now); }
            return;
        }
        atomic_store(&g_uw_effective_bits, 0);
        memcpy(proj + 0xb0, &wide, 4);
        static unsigned rewrites;   /* the game set 16:9 again after a write of ours: it sets the aspect each frame here */
        if (!g_uw_written && !rewrites) fprintf(stderr, "[botw] ultrawide: main camera %p, aspect %g -> %g\n", (void *)proj, now, wide);
        else if (g_uw_written && fabsf(now - game) <= 1e-4f && (++rewrites == 1 || rewrites % 600 == 0)) fprintf(stderr, "[botw] ultrawide: the game set 16:9 again (%u times)\n", rewrites);
        g_uw_written = 1; g_uw_written_val = wide;
    } else {
        atomic_store(&g_uw_effective_bits, 0);
        if (!g_uw_written || now != g_uw_written_val) return;   /* only the ratio this code wrote is put back */
        memcpy(proj + 0xb0, &game, 4); g_uw_written = 0; g_uw_written_val = 0;
    }
    proj[8] = 1;   /* dirty: the matrix is rebuilt from the fields */
}
/* The present stretches the canvas only while the camera really draws the active wide ratio (g_uw_effective_bits == target):
   a ratio the game puts back, a camera not made yet, or a ratio switch not yet confirmed leaves the picture unstretched (2026-10-23, 1.6.0 stretched). */
float runtime_aspect_now(void) {
    if (!g_uw_main || !atomic_load(&g_uw_on)) return 0;
    uint32_t target = atomic_load(&g_uw_wide_bits);
    return target && atomic_load(&g_uw_effective_bits) == target ? botw_aspect_bits_float(target) : 0;
}
/* The settings panel (frontend.m, which also gives the window that shape): a ratio, 0.5..8; within 1% of 16:9 the
   game's own. The camera writer takes the new ratio from the data page at the next frame, also from one wide ratio to
   another. */
int runtime_aspect_set_ratio(float r) {
    if (!g_uw_main || !(r >= 0.5f && r <= 8)) return 0;
#if !TARGET_OS_IPHONE
    atomic_store(&g_uw_auto, 0);
#endif
    int on = !aspect_near(r, ASPECT_GAME);
    if (on) g_uw_wide = r;
    atomic_store(&g_uw_on, on); botw_aspect_word(on);
    fprintf(stderr, "[botw] aspect: %s (%.4f)\n", on ? "wide" : "16:9 (the game's own)", on ? g_uw_wide : ASPECT_GAME);
    return 1;
}
float runtime_aspect_ratio(void) { return g_uw_main ? (atomic_load(&g_uw_on) ? botw_aspect_bits_float(atomic_load(&g_uw_wide_bits)) : (float)ASPECT_GAME) : 0; }
float runtime_aspect_start(void) { return g_uw_start; }
/* Auto on the Mac (PR #2280 by @oxyp1e, mirroring shared/runtime/aspect_patch.h ASPECT_AUTO_MAC): in full screen the
   camera takes the screen's shape (e.g. a MacBook's 16:10 below the notch) and a 16:9 display stays 16:9; in a window
   it is the game's 16:9. A choice, not the start: that stays 16:9 (commit 66671520). */
void runtime_aspect_fullscreen(int on) {
#if TARGET_OS_IPHONE
    (void)on;
#else
    int full = on != 0;
    if (atomic_exchange(&g_uw_full, full) != full && g_uw_main && atomic_load(&g_uw_auto)) botw_aspect_auto_apply();
#endif
}
int runtime_aspect_set_auto(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    if (!g_uw_main) return 0;
    atomic_store(&g_uw_auto, 1);
    botw_aspect_auto_apply();
    fprintf(stderr, "[botw] aspect: auto (the screen's shape in full screen)\n");
    return 1;
#endif
}
int runtime_aspect_auto(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    return g_uw_main && atomic_load(&g_uw_auto);
#endif
}
int runtime_aspect_auto_available(void) { return !TARGET_OS_IPHONE && g_uw_main != NULL; }
/* iPhone (frontend_ios.m reports the drawable once the view is made): the phone fills its screen as Tears of the Kingdom
   does there (aspect_patch.h, user 2026-10-23 "iphone 全屏"): the wide ratio becomes the screen's shape (2.16 on an
   iPhone 14) and is on from the start, so the camera draws that view into the 1280x720 canvas, the present widens it over
   the screen and the UI is squeezed back to 16:9 (uw_ui_squeeze). No extra memory. A screen not wider than 16:9 (an iPad)
   keeps the game's 16:9 with bars; TOTK_ASPECT=0 (or 16:9) keeps it everywhere. Mac: the settings panel picks the ratio. */
#if TARGET_OS_IPHONE
static void botw_aspect_phone(float a) {
    const char *e = getenv("TOTK_ASPECT");
    if ((e && (!strcmp(e, "0") || !strcmp(e, "16:9"))) || !(a > 16.0f / 9.0f * 1.01f) || a > 8.0f) {
        fprintf(stderr, "[botw] screen shape %.4f: the game's 16:9%s\n", a, e && *e ? " (TOTK_ASPECT)" : ""); return;
    }
    g_uw_wide = a; atomic_store(&g_uw_on, 1); botw_aspect_word(1);
    fprintf(stderr, "[botw] full screen: the camera takes the screen's shape %.4f (TOTK_ASPECT=0: 16:9)\n", a);
}
#endif
void runtime_aspect_view(double w, double h) {
    if (!(w > 0 && h > 0)) return;
    float a = (float)(w / h);
    atomic_store(&g_uw_view_bits, botw_aspect_float_bits(a));
#if TARGET_OS_IPHONE
    if (g_uw_main) botw_aspect_phone(a);
#else
    if (g_uw_main && atomic_load(&g_uw_auto)) botw_aspect_auto_apply();
#endif
}
