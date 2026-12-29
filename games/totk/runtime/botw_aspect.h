/* Breath of the Wild's picture ratio: game_patches_botw.c (1.6.0, 1.9.0) and bw2_patches.h (the Nintendo Switch 2 Edition)
   include it after their UW_CAMERA_SINGLETON (the main camera's pointer) and UW_PERSPECTIVE_VTABLE (its projection's
   class), and define botw_aspect_writer: the version's camera update, rewritten to take the ratio from g_uw_word while it
   is not 0.0. The whole mechanism: the comment above UW_CAMERA_SINGLETON in game_patches_botw.c. */
#include "aspect_math.h"
static _Atomic uint32_t *g_uw_word;          /* the ratio the writer reads, on the data page; 0.0 = the game's own */
static void botw_aspect_writer(Module *m);   /* rewrites the camera update and sets g_uw_word */
static uint8_t *g_uw_main;
static float g_uw_wide;
static float g_uw_start;   /* TOTK_ASPECT's ratio, 0 without it */
static _Atomic(uint32_t) g_uw_on;
static int g_uw_written;   /* the field holds the wide ratio this code wrote (present thread only) */
static _Atomic int g_uw_effective;   /* the wide ratio stayed in the field from one present to the next: the picture is wide */
static float aspect_requested(void) {   /* TOTK's parser (aspect_math.h); "display" is not taken here */
    double a = aspect_parse(getenv("TOTK_ASPECT"));
    if (a < 0) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8");
    return (float)a;
}
static void botw_aspect_word(int on) { float v = on ? g_uw_wide : 0.0f; uint32_t b; memcpy(&b, &v, 4); if (g_uw_word) atomic_store(g_uw_word, b); }
static float g_uw_view;                  /* runtime_aspect_view, below */
static void botw_aspect_phone(float a);
static void botw_aspect_install(Module *m) {
    float start = aspect_requested();
    g_uw_wide = start ? start : (float)ASPECT_WIDE; g_uw_start = start;
    g_uw_main = m->base; atomic_store(&g_uw_on, start != 0);
    botw_aspect_writer(m); botw_aspect_word(start != 0);
    fprintf(stderr, "[botw] ultrawide: the settings panel picks 16:9 / 16:10 / 21:9 / 32:9, starts %s (%.4f)\n", start ? "wide" : "at 16:9", g_uw_wide);
    if (g_uw_view > 0) botw_aspect_phone(g_uw_view);   /* the phone's screen was reported first */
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
    if (atomic_load(&g_uw_on)) {
        if (now == g_uw_wide) { atomic_store(&g_uw_effective, 1); return; }
        if (fabsf(now - game) > 1e-4f) {   /* not set up yet (the constructor's 4:3) or another ratio: left as it is */
            static float told; if (now != told) { told = now; fprintf(stderr, "[botw] ultrawide: main camera aspect %g, not 16:9: left as it is\n", now); }
            return;
        }
        atomic_store(&g_uw_effective, 0);
        memcpy(proj + 0xb0, &g_uw_wide, 4);
        static unsigned rewrites;   /* the game set 16:9 again after a write of ours: it sets the aspect each frame here */
        if (!g_uw_written && !rewrites) fprintf(stderr, "[botw] ultrawide: main camera %p, aspect %g -> %g\n", (void *)proj, now, g_uw_wide);
        else if (g_uw_written && (++rewrites == 1 || rewrites % 600 == 0)) fprintf(stderr, "[botw] ultrawide: the game set 16:9 again (%u times)\n", rewrites);
        g_uw_written = 1;
    } else {
        if (!g_uw_written || now != g_uw_wide) return;   /* only the ratio this code wrote is put back */
        memcpy(proj + 0xb0, &game, 4); g_uw_written = 0; atomic_store(&g_uw_effective, 0);
    }
    proj[8] = 1;   /* dirty: the matrix is rebuilt from the fields */
}
/* The present stretches the canvas only while the camera really draws wide (g_uw_effective): a ratio the game puts back,
   or a camera not made yet, leaves the picture 16:9 instead of stretching it (2026-10-23, 1.6.0 stretched). */
float runtime_aspect_now(void) { return g_uw_main && atomic_load(&g_uw_on) && atomic_load(&g_uw_effective) ? g_uw_wide : 0; }
/* The settings panel (frontend.m, which also gives the window that shape): a ratio, 0.5..8; within 1% of 16:9 the
   game's own. The camera writer takes the new ratio from the data page at the next frame, also from one wide ratio to
   another. */
int runtime_aspect_set_ratio(float r) {
    if (!g_uw_main || !(r >= 0.5f && r <= 8)) return 0;
    int on = !aspect_near(r, ASPECT_GAME);
    if (on) g_uw_wide = r;
    atomic_store(&g_uw_on, on); botw_aspect_word(on);
    fprintf(stderr, "[botw] aspect: %s (%.4f)\n", on ? "wide" : "16:9 (the game's own)", on ? g_uw_wide : ASPECT_GAME);
    return 1;
}
float runtime_aspect_ratio(void) { return g_uw_main ? (atomic_load(&g_uw_on) ? g_uw_wide : (float)ASPECT_GAME) : 0; }
float runtime_aspect_start(void) { return g_uw_start; }
void runtime_aspect_fullscreen(int on) { (void)on; }   /* Auto: Tears of the Kingdom only (aspect_patch.h) */
int runtime_aspect_set_auto(void) { return 0; }
int runtime_aspect_auto(void) { return 0; }
int runtime_aspect_auto_available(void) { return 0; }
/* iPhone (frontend_ios.m reports the drawable once the view is made): the phone fills its screen as Tears of the Kingdom
   does there (aspect_patch.h, user 2026-10-23 "iphone 全屏"): the wide ratio becomes the screen's shape (2.16 on an
   iPhone 14) and is on from the start, so the camera draws that view into the 1280x720 canvas, the present widens it over
   the screen and the UI is squeezed back to 16:9 (uw_ui_squeeze). No extra memory. A screen not wider than 16:9 (an iPad)
   keeps the game's 16:9 with bars; TOTK_ASPECT=0 (or 16:9) keeps it everywhere. Mac: the settings panel picks the ratio. */
/* g_uw_view: the drawable's shape, which may come before the main module is patched (botw_aspect_install takes it then). */
static void botw_aspect_phone(float a) {
#if TARGET_OS_IPHONE
    const char *e = getenv("TOTK_ASPECT");
    if ((e && (!strcmp(e, "0") || !strcmp(e, "16:9"))) || !(a > 16.0f / 9.0f * 1.01f) || a > 8.0f) {
        fprintf(stderr, "[botw] screen shape %.4f: the game's 16:9%s\n", a, e && *e ? " (TOTK_ASPECT)" : ""); return;
    }
    g_uw_wide = a; atomic_store(&g_uw_on, 1); botw_aspect_word(1);
    fprintf(stderr, "[botw] full screen: the camera takes the screen's shape %.4f (TOTK_ASPECT=0: 16:9)\n", a);
#else
    (void)a;
#endif
}
void runtime_aspect_view(double w, double h) {
    if (!(w > 0 && h > 0)) return;
    g_uw_view = (float)(w / h);
    if (g_uw_main) botw_aspect_phone(g_uw_view);
}
