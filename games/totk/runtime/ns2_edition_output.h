/* The settings panel's resolution on a canvas the game's own code lays out: what Tears of the Kingdom NS2 (tk2_canvas.h)
   and Breath of the Wild NS2 (bw2_canvas.h) share. Each includes this once, after it has defined
     edition_canvas_capacity     the largest canvas this start's heaps and swapchain hold; 0 with TOTK_OUTPUT_RES=0
     edition_canvas_own          the game's own size, w | h << 32; 0 until it is known
     edition_canvas_wanted       the size picked: 0 nothing, EDITION_CANVAS_OWN the game's own again, else w | h << 32
     edition_canvas_request      pick a size; 0 refused
     edition_canvas_request_own  the game's own size again
     edition_canvas_extra_bytes  what the bigger heaps add to the application pool
     edition_canvas_held         1: the size is not the panel's to change (VR)
     EDITION_OWN_IS_2K           1: the game's own size is 2560x1440, so the panel has no second row for it and offers 1080p instead */
#pragma once
static _Atomic int edition_out_5k;   /* 4K + MetalFX to 5K: the graphics layer has it as its flag mfx_target (1.4.3's picture_4k_to_5k) */

/* The canvas the game shows now (from its next frame on): the requested size, else the game's own. */
static uint64_t edition_canvas_now(void) {
    uint64_t want = edition_canvas_wanted();
    return want > EDITION_CANVAS_OWN ? want : edition_canvas_own();
}
/* The size of a resolution mode; the game's own (OUTPUT_MODE_OFF / _METALFX) once it has set one. */
static int edition_mode_size(int mode, unsigned *w, unsigned *h) {
    unsigned cw, ch; edition_canvas_capacity(&cw, &ch);
    if (!cw) return 0;
    if (mode == OUTPUT_MODE_OFF || mode == OUTPUT_MODE_METALFX) {
        uint64_t own = edition_canvas_own();
        if (!own) return 0;
        *w = (unsigned)own; *h = (unsigned)(own >> 32); return 1;
    }
    if (mode == OUTPUT_MODE_720P || mode == OUTPUT_MODE_720P_METALFX) { *w = 1280; *h = 720; return 1; }
    if (EDITION_OWN_IS_2K && (mode == OUTPUT_MODE_1080P || mode == OUTPUT_MODE_1080P_METALFX) && cw >= 1920 && ch >= 1080) { *w = 1920; *h = 1080; return 1; }
    if (!EDITION_OWN_IS_2K && (mode == OUTPUT_MODE_NATIVE || mode == OUTPUT_MODE_NATIVE_METALFX)) { *w = 2560; *h = 1440; return 1; }
    if (mode == OUTPUT_MODE_NATIVE_4K && cw >= 3840 && ch >= 2160) { *w = 3840; *h = 2160; return 1; }
    if (mode == OUTPUT_MODE_NATIVE_5K && cw >= 5120 && ch >= 2880) { *w = 5120; *h = 2880; return 1; }   /* the 5K overlay and swapchain */
#if TARGET_OS_OSX   /* 4K + MetalFX to 5K: Mac only, as 1.4.3's picture_4k_to_5k_available; the 4K canvas, MetalFX to 5120x2880 */
    if (mode == OUTPUT_MODE_4K_TO_5K_METALFX && cw >= 3840 && ch >= 2160) { *w = 3840; *h = 2160; return 1; }
#endif
    return 0;
}
/* 4K + MetalFX to 5K on or off: mfx_target 5120x2880 with the output scaler's own two flags off (1.4.3's picture_4k_to_5k_set). */
static void edition_5k_set(int on) {
    extern void dm_gfx_set_flag(const char *, int);
    atomic_store(&edition_out_5k, on != 0);
    dm_gfx_set_flag("mfx_target", on ? (int)mfx_target_pack(5120, 2880) : 0);
}
static int edition_mode_metalfx(int mode) {
    return mode == OUTPUT_MODE_METALFX || mode == OUTPUT_MODE_720P_METALFX || mode == OUTPUT_MODE_1080P_METALFX || mode == OUTPUT_MODE_NATIVE_METALFX;
}

int runtime_output_res(unsigned *w, unsigned *h) {
    unsigned cw, ch; edition_canvas_capacity(&cw, &ch);
    if (!cw) return 0;
    *w = cw; *h = ch; return 1;
}
uint64_t runtime_output_res_extra_bytes(void) { return edition_canvas_extra_bytes(); }
uint64_t runtime_output_size_current(void) { return edition_canvas_now(); }
int runtime_output_modes(void) {
    if (edition_canvas_held()) return 1 << OUTPUT_MODE_NATIVE;
    if (!edition_canvas_own()) return 0;   /* not before the game has set its own canvas */
    int modes = 0;
    static const int all[] = {OUTPUT_MODE_OFF, OUTPUT_MODE_METALFX, OUTPUT_MODE_720P, OUTPUT_MODE_720P_METALFX,
                              OUTPUT_MODE_1080P, OUTPUT_MODE_1080P_METALFX,
                              OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_METALFX, OUTPUT_MODE_NATIVE_4K, OUTPUT_MODE_4K_TO_5K_METALFX, OUTPUT_MODE_NATIVE_5K};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++) { unsigned w, h; if (edition_mode_size(all[i], &w, &h)) modes |= 1 << all[i]; }
    return modes;
}
int runtime_output_mode(void) {
    extern int mfxup_output_enabled(void);
    if (edition_canvas_held()) return OUTPUT_MODE_NATIVE;
    uint64_t want = edition_canvas_wanted(), now = edition_canvas_now();
    int mfx = mfxup_output_enabled();
    if (want <= EDITION_CANVAS_OWN) return !edition_canvas_own() ? -1 : mfx ? OUTPUT_MODE_METALFX : OUTPUT_MODE_OFF;
    /* a picked size first: one that is also the game's own is still the size picked */
    static const int all[] = {OUTPUT_MODE_720P, OUTPUT_MODE_1080P, OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_4K, OUTPUT_MODE_NATIVE_5K, OUTPUT_MODE_OFF};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++) {
        unsigned w, h;
        if (!edition_mode_size(all[i], &w, &h) || edition_canvas_pack(w, h) != now) continue;
        if (all[i] == OUTPUT_MODE_NATIVE_4K) return atomic_load(&edition_out_5k) ? OUTPUT_MODE_4K_TO_5K_METALFX : OUTPUT_MODE_NATIVE_4K;
        if (all[i] == OUTPUT_MODE_NATIVE_5K) return OUTPUT_MODE_NATIVE_5K;
        return mfx ? (all[i] == OUTPUT_MODE_OFF ? OUTPUT_MODE_METALFX : all[i] == OUTPUT_MODE_720P ? OUTPUT_MODE_720P_METALFX : all[i] == OUTPUT_MODE_1080P ? OUTPUT_MODE_1080P_METALFX : OUTPUT_MODE_NATIVE_METALFX) : all[i];
    }
    return -1;   /* a size no mode has (自适应窗口分辨率) */
}
int runtime_output_mode_set(int mode) {
    extern void dm_gfx_set_flag(const char *, int);
    unsigned w, h;
    if (edition_canvas_held()) return 0;
    if (mode < OUTPUT_MODE_OFF || mode > OUTPUT_MODE_LAST || !(runtime_output_modes() & 1 << mode) || !edition_mode_size(mode, &w, &h)) return 0;
    if (mode == OUTPUT_MODE_OFF || mode == OUTPUT_MODE_METALFX ? !edition_canvas_request_own() : !edition_canvas_request(w, h)) return 0;
    int mfx = edition_mode_metalfx(mode);
    dm_gfx_set_flag("mfx_output", mfx); dm_gfx_set_flag("mfx_upscale", mfx);
    edition_5k_set(mode == OUTPUT_MODE_4K_TO_5K_METALFX);
    fprintf(stderr, "[totk] picture: %ux%u%s\n", w, h, mode == OUTPUT_MODE_4K_TO_5K_METALFX ? ", MetalFX to 5120x2880" : mfx ? " + MetalFX" : "");
    return 1;
}
int runtime_output_native(int mode, unsigned *w, unsigned *h) { return edition_mode_size(mode, w, h); }
int runtime_output_canvas_max(unsigned *w, unsigned *h) {
    if (edition_canvas_held() || !runtime_output_modes()) return 0;
    return runtime_output_res(w, h);
}
int runtime_output_canvas_set(unsigned w, unsigned h) {
    extern void dm_gfx_set_flag(const char *, int);
    if (edition_canvas_held() || !runtime_output_modes() || !edition_canvas_request(w, h)) return 0;
    dm_gfx_set_flag("mfx_output", 0); dm_gfx_set_flag("mfx_upscale", 0); edition_5k_set(0);
    fprintf(stderr, "[totk] picture: the window's size, %ux%u\n", w, h);
    return 1;
}
