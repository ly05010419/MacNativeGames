/* Tears of the Kingdom NS2 (GAME_TOTK2): the settings panel's resolution, as on Tears of the Kingdom 1.4.3
   (game_patches_v143.c patch_output_res; user 2026-12-11: "[分辨率 1080p, 画面比例 16:9] 为什么 不能调整？"). Included once,
   by tk2_patches.h.

   Where the game keeps its canvas: its display configuration (cfg, the graphics system's +0xd8). +0x10 is display 0's
   canvas, which the render layers take their size from every frame (main+0x2ace74); +0x508 the published canvas; +8 bit
   21 "publish". main+0x60f000 runs once a frame (its only call, main+0x60dc6c: 474 times in 3 s); with bit 21 set it
   publishes +0x10 at main+0x60f344..0x60f360: +0x508 and the window crop (main+0x610404 writes the crop and its dirty
   byte), and the layers then lay out their targets at the new size (main+0x2c6000). The game's own canvas is 2048x1152 on
   the 3840x2160 window its display settings make (cfg+0x500).
   Measured 2026-12-11 (inspect runs i1..i4-canvas, the field save; scratch/runs/2026-12/totk2/canvas_exp.py): with the
   game's own heaps 2560x1440 and back are fine; 3440x1440 and 3840x2160 made the game read a null render target at
   main+0x4b4b20. With the Switch 2 heap table's DynamicTextureAllocatorMem and Graphics grown by the pixels above 2048x1152
   (make_output_res_overlay.py --version tk2 3840x2160, and the application pool grown as much) 3840x2160 ran at 15.8 ms a
   frame, then 2560x1440 and 2048x1152 again, all live; resident memory at the game's own canvas grew by 9-41 MiB.

   Who reads which word (inspect run r2-watch, 2026-12-11: a read / write watch of 8 s on each, the resolution changed
   in the middle): display 0's canvas +0x10 is read 800 times by main+0x2ace74 (the layers, every frame) and once by the
   publication (main+0x60f260); the published +0x508 by no game code at all. So the canvas the game draws at is +0x10,
   and a request has to be written there; the game's own size is what the game itself hands its display-0 setter
   main+0x6104c0 (x1 -> {w, h}, w2 = the display), whose only callers are the display configuration's start
   (main+0x94e320) and its mode change (main+0x60f2fc), both with w2 = 0. Run r1-res showed why it must be taken there:
   read back from +0x10 at a later publication, the "game's own" size was the previous request (3840x2160).

   Three veneers, in the patch-area tail with the others (tk2_patches.h):
   - main+0x6104c0, the setter's entry (add x8, x0, #0x10): {w, h} for display 0 to the data page, as the game's own.
   - main+0x60f0a0, the game's "publish?" test (tbnz w8, #21): a canvas wanted (the request, or the game's own) that is
     not display 0's makes the game publish, on its own thread. The runtime never writes the game's flags: the game's
     own read-modify-write of +8 (main+0x60f01c..0x60f070, every frame) would lose a bit set from another thread. Not
     with +8 bit 4 (w8 here): that path publishes +0x518 (main+0x60f400, the game's scaled output), relative to +0x10.
   - main+0x60f344, the publication (lsr x4, x3, #32; str x3, [x19, #0x508]): the wanted canvas replaces x3, so display
     0's canvas, the published size and the crop all take it.
   Data page (tk2_patches.h; +0..+12 are the frame step's): +32 the request (0 nothing picked: the game is left alone;
   1 the game's own size again; else w | h << 32), +48 the game's own size (w | h << 32), 0 until the game sets one. */

enum {
    TK2_PAGE_REQUEST = 32, TK2_PAGE_OWN = 48,
    TK2_REQUEST_OWN = 1,                    /* the request word: the game's own size again */
    TK2_HEAP_W = 2560, TK2_HEAP_H = 1440,   /* the largest canvas the game's own heaps held (i3-canvas) */
    TK2_MIN_W = 640, TK2_MIN_H = 360,
};
static _Atomic(uint8_t *) tk2_canvas_page;
static _Atomic int tk2_out_5k;   /* 4K + MetalFX to 5K: the graphics layer has it as its flag mfx_target (1.4.3's picture_4k_to_5k) */
static unsigned tk2_cap_w, tk2_cap_h;   /* the largest canvas this start's heaps hold; 0 with TOTK_OUTPUT_RES=0 */
static uint64_t tk2_extra_bytes;        /* what the heap overlay adds to the application pool */
static pthread_once_t tk2_cap_once = PTHREAD_ONCE_INIT;

static uint64_t tk2_pack(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
static _Atomic uint64_t *tk2_page_word(unsigned off) {
    uint8_t *page = atomic_load(&tk2_canvas_page);
    return page ? (_Atomic uint64_t *)(void *)(page + off) : NULL;
}
static uint64_t tk2_page_load(unsigned off) { _Atomic uint64_t *p = tk2_page_word(off); return p ? atomic_load(p) : 0; }

/* The heap overlay of a 3840x2160 or (native 5K, build_app.py --native-5k) 5120x2880 canvas the build made (romfs.c
   loads <romfs-patches-out>/<w>x<h>, the capacity's, when the pool grows): its overlay.json says how many KiB it added,
   so the pool grows by exactly that. */
static uint64_t tk2_overlay_kib(const char *dir, const char *size) {
    char path[4096], text[2048];
    if (snprintf(path, sizeof path, "%s/%s/overlay.json", dir, size) >= (int)sizeof path) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(text, 1, sizeof text - 1, f); fclose(f); text[n] = 0;
    const char *v = strstr(text, "\"version\": \"tk2\""), *k = strstr(text, "\"extra_kib\": ");
    if (!v || !k) { fprintf(stderr, "[totk] Tears of the Kingdom NS2: %s is not a tk2 heap overlay; the game's own heaps\n", path); return 0; }
    return strtoull(k + 13, NULL, 10);
}
static void tk2_capacity_decide(void) {
#if TARGET_OS_IPHONE
    /* iOS keeps the game's own heaps (up to 2560x1440) and never patches the swapchain or loads 4K/5K heap overlays. */
    tk2_cap_w = TK2_HEAP_W; tk2_cap_h = TK2_HEAP_H;
    tk2_extra_bytes = 0;
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 resolution: up to %ux%u (iOS: the game's own heaps)\n", tk2_cap_w, tk2_cap_h);
    return;
#else
    if (getenv("TOTK_EXPORT_IOS")) {
        tk2_cap_w = TK2_HEAP_W; tk2_cap_h = TK2_HEAP_H;
        tk2_extra_bytes = 0;
        fprintf(stderr, "[totk] Tears of the Kingdom NS2 resolution: up to %ux%u (iOS export: the game's own heaps)\n", tk2_cap_w, tk2_cap_h);
        return;
    }
    const char *e = getenv("TOTK_OUTPUT_RES");
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[totk] Tears of the Kingdom NS2 resolution: the game's own (TOTK_OUTPUT_RES=0)\n"); return; }
    tk2_cap_w = TK2_HEAP_W; tk2_cap_h = TK2_HEAP_H;
    const char *out = getenv("TOTK_ROMFS_PATCHES_OUT");
    const char *dir = out && *out ? out : "extracted/tk2/romfs-patches-out";
    uint64_t kib = 0;
#if TARGET_OS_OSX   /* native 5K: Mac only, as 1.4.3's */
    if ((kib = tk2_overlay_kib(dir, "5120x2880"))) { tk2_cap_w = 5120; tk2_cap_h = 2880; }
#endif
    if (!kib && (kib = tk2_overlay_kib(dir, "3840x2160"))) { tk2_cap_w = 3840; tk2_cap_h = 2160; }
    tk2_extra_bytes = kib << 10;
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 resolution: up to %ux%u (%s)\n", tk2_cap_w, tk2_cap_h,
            !kib ? "the game's own heaps; no 3840x2160 heap overlay in this app" :
            tk2_cap_w == 5120 ? "the 5120x2880 heap overlay" : "the 3840x2160 heap overlay");
#endif
}
static void tk2_capacity(unsigned *w, unsigned *h) { pthread_once(&tk2_cap_once, tk2_capacity_decide); *w = tk2_cap_w; *h = tk2_cap_h; }

static void tk2_vr_start(void);   /* below: VR's start size */
static int tk2_canvas_request(unsigned w, unsigned h);
static void patch_canvas(Module *m, uint64_t block) {
    unsigned cw, ch; tk2_capacity(&cw, &ch);
    if (!cw) return;
    const uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data + 0x4000 != m->size) runtime_fail("Tears of the Kingdom NS2: canvas data page layout");
    const uintptr_t base = (uintptr_t)m->base;
    const uint64_t own = block + TK2_CANVAS_OWN, check = block + TK2_CANVAS_CHECK, publish = block + TK2_CANVAS_PUBLISH;
    const EditionWord words[] = {
        {0x6104c0, 0x91004008 /* add x8, x0, #0x10 */, edition_branch(0x6104c0, own)},
        {0x60f0a0, 0x37a80da8 /* tbnz w8, #21, 0x60f254 */, edition_branch(0x60f0a0, check)},
        {0x60f344, 0xd360fc64 /* lsr x4, x3, #32 */, edition_branch(0x60f344, publish)},
        {0x6104c4, 0x52800189 /* mov w9, #0xc: where the own veneer returns */, 0x52800189},
        {0x6104f4, 0xf900014b /* str x11, [x10]: the setter's write of the canvas */, 0xf900014b},
        {0x60f348, 0xf9028663 /* str x3, [x19, #0x508]: replayed by the veneer, kept */, 0xf9028663},
        {0x60f34c, 0x9001a4a8 /* adrp x8: where the publication veneer returns */, 0x9001a4a8},
        {0x60f0d4, 0x37a81388 /* tbnz w8, #21, 0x60f344: the only way to the publication */, 0x37a81388},
        {0x60f260, 0xf9400a63 /* ldr x3, [x19, #0x10]: what it publishes */, 0xf9400a63},
        {0x6104e8, 0x320b016b /* orr w11, w11, #0x200000: the game's own publish request */, 0x320b016b},
        {0x610418, 0x29158801 /* stp w1, w2, [x0, #0xac]: the crop */, 0x29158801},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: display-configuration code differs from verified 1.4.3");
    /* Dead registers: x9, x10 at main+0x6104c0 (a function entry; the setter writes them at 0x6104c4 / 0x6104c8 before any
       read); x9..x11 at main+0x60f0a0 (written at 0x60f0a8 / 0x60f254, 0x60f0ac, 0x60f0b0 before any read); x9, x10 at
       main+0x60f344 (no read before the call at 0x60f360). No veneer reads the flags it finds; the check's compare is
       its own. */
    const uint32_t own_code[] = {
        0x91004008,                                /* add x8, x0, #0x10: replayed */
        0x35000082,                                /* cbnz w2, +4: display 0 only */
        0xf9400029,                                /* ldr x9, [x1]: the size the game sets */
        edition_adrp(10, base + own + 12, base + data),
        0xf9001949,                                /* str x9, [x10, #48]: the game's own */
        edition_branch(own + 20, 0x6104c4),
    };
    const uint32_t check_code[] = {
        edition_adrp(9, base + check, base + data),
        0xf940112a,                                /* ldr x10, [x9, #32]: the request */
        0xb400014a,                                /* cbz x10, +10: nothing picked */
        0x37200128,                                /* tbnz w8, #4, +9: the game's scaled output */
        0xf100055f,                                /* cmp x10, #1: the game's own again? */
        0x54000061,                                /* b.ne +3 */
        0xf940192a,                                /* ldr x10, [x9, #48]: the game's own */
        0xb40000aa,                                /* cbz x10, +5: not known yet */
        0xf9400a6b,                                /* ldr x11, [x19, #0x10]: display 0's canvas */
        0xeb0b015f,                                /* cmp x10, x11 */
        0x54000040,                                /* b.eq +2 */
        0x320b0108,                                /* orr w8, w8, #0x200000: publish */
        0x36a80048,                                /* tbz w8, #21, +2: the replaced test */
        edition_branch(check + 52, 0x60f254),
        edition_branch(check + 56, 0x60f0a4),
    };
    const uint32_t publish_code[] = {
        edition_adrp(9, base + publish, base + data),
        0xf940112a,                                /* ldr x10, [x9, #32]: the request */
        0xb40000ea,                                /* cbz x10, +7: nothing picked, as the game has it */
        0xf100055f,                                /* cmp x10, #1 */
        0x54000061,                                /* b.ne +3 */
        0xf940192a,                                /* ldr x10, [x9, #48]: the game's own */
        0xb400006a,                                /* cbz x10, +3 */
        0xaa0a03e3,                                /* mov x3, x10 */
        0xf9000a63,                                /* str x3, [x19, #0x10]: display 0's canvas */
        0xd360fc64,                                /* lsr x4, x3, #32: replayed */
        0xf9028663,                                /* str x3, [x19, #0x508]: replayed */
        edition_branch(publish + 44, 0x60f34c),
    };
    _Static_assert((int)sizeof own_code <= TK2_CANVAS_CHECK - TK2_CANVAS_OWN, "tk2 canvas: the own veneer overlaps the check veneer");
    _Static_assert((int)sizeof check_code <= TK2_CANVAS_PUBLISH - TK2_CANVAS_CHECK, "tk2 canvas: the check veneer overlaps the publication's");
    _Static_assert(TK2_CANVAS_PUBLISH + (int)sizeof publish_code <= TK2_ASPECT, "tk2 canvas: the publication veneer overlaps the aspect stubs");
    edition_place(m, own, own_code, sizeof own_code, "Tears of the Kingdom NS2: canvas veneer space in use");
    edition_place(m, check, check_code, sizeof check_code, "Tears of the Kingdom NS2: canvas veneer space in use");
    edition_place(m, publish, publish_code, sizeof publish_code, "Tears of the Kingdom NS2: canvas veneer space in use");
    uint8_t *page = m->base + data;
    atomic_store((_Atomic uint64_t *)(void *)(page + TK2_PAGE_REQUEST), 0);
    atomic_store((_Atomic uint64_t *)(void *)(page + TK2_PAGE_OWN), 0);
    edition_write(m, words, 3);   /* the three branches; the other words are only checked */
    /* The swapchain as large as the largest canvas, as 1.4.3's patch_output_res (its main+0xbdb578 / 0xbdb584, 1920x1080):
       the game packs its display size, 3840x2160, at main+0xc0b22c / 0xc0b230 into the start's configuration (+0x14), which
       becomes the configuration's +0x9c / +0xa0, then the two window textures (main+0x10835a8, run s2-sizechain). Only for
       a capacity above it, the 5K overlay's 5120x2880: a 5120x2880 canvas in the 3840x2160 swapchain drew, but every
       present was refused ("出图裁切越界 5120x2880 / 3840x2160", run f2-n5k). The game's own canvas keeps its size. */
    if ((uint64_t)cw * ch > 3840ull * 2160) {
        const EditionWord swap[] = {
            {0xc0b22c, 0xd281e008 /* mov x8, #3840 */, 0xd2800008 | cw << 5},
            {0xc0b230, 0xf2c10e08 /* movk x8, #2160, lsl #32 */, 0xf2c00008 | ch << 5},
            {0xc0b234, 0xf8014288 /* stur x8, [x20, #0x14]: kept */, 0xf8014288},
        };
        edition_check(m, swap, 3, "Tears of the Kingdom NS2: the display-size code differs from the verified program");
        edition_write(m, swap, 2);
        fprintf(stderr, "[totk] Tears of the Kingdom NS2: swapchain %ux%u (the largest canvas)\n", cw, ch);
    }
    atomic_store(&tk2_canvas_page, page);
    tk2_vr_start();
#if TARGET_OS_IPHONE
    {
        const char *res = getenv("TOTK_OUTPUT_RES");
        unsigned rw = 0, rh = 0;
        if (res && *res && strcmp(res, "0") && ns2_parse_resolution(res, &rw, &rh)) tk2_canvas_request(rw, rh);
    }
#else
    if (!getenv("TOTK_EXPORT_IOS")) {
        const char *res = getenv("TOTK_OUTPUT_RES");
        unsigned rw = 0, rh = 0;
        if (res && *res && strcmp(res, "0") && ns2_parse_resolution(res, &rw, &rh)) tk2_canvas_request(rw, rh);
    }
#endif
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 canvas: the settings panel picks it up to %ux%u; veneers main+%#llx, main+%#llx, main+%#llx\n",
            cw, ch, (unsigned long long)own, (unsigned long long)check, (unsigned long long)publish);
}

/* The canvas the game shows now (from its next frame on): the requested size, else the game's own. */
static uint64_t tk2_canvas_now(void) {
    uint64_t want = tk2_page_load(TK2_PAGE_REQUEST);
    return want > TK2_REQUEST_OWN ? want : tk2_page_load(TK2_PAGE_OWN);
}
static int tk2_canvas_request(unsigned w, unsigned h) {
    unsigned cw, ch; tk2_capacity(&cw, &ch);
    _Atomic uint64_t *want = tk2_page_word(TK2_PAGE_REQUEST);
    if (!want || !cw || w < TK2_MIN_W || h < TK2_MIN_H || w > cw || h > ch) return 0;
    atomic_store(want, tk2_pack(w, h));
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 canvas %ux%u requested (the game publishes it on its next frame)\n", w, h);
    return 1;
}
/* The game's own size again, and later ones it sets (the check veneer follows the data page's +48). */
static int tk2_canvas_own(void) {
    _Atomic uint64_t *want = tk2_page_word(TK2_PAGE_REQUEST);
    if (!want || !tk2_page_load(TK2_PAGE_OWN)) return 0;
    atomic_store(want, TK2_REQUEST_OWN);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 canvas: the game's own again (published on its next frame)\n");
    return 1;
}
/* VR (zeldaVR), as 1.4.3's patch_output_res: the canvas is the headset's render size per eye (the VR page's, totk_vr.m
   vr_resolution: 1280x1380 by default), asked for at the start and live from the VR page (vr_set_resolution); the resolution
   modes and the window's size are not offered then. A size above this start's heaps is refused (1.4.3: above its 4096x4416
   swapchain); the 3840x2160 overlay holds 1280x1380 to 1792x1932, the 5120x2880 one to 2560x2760. */
#if TARGET_OS_IPHONE
static int vr_active(void) { return 0; }
int runtime_vr_render_size_set(unsigned w, unsigned h) { (void)w; (void)h; return 0; }
static void tk2_vr_start(void) {}
#else
static int vr_active(void);   /* TOTK_VR_CONTROL set: totk_vr_headlook.h */
int runtime_vr_render_size_set(unsigned w, unsigned h) { return vr_active() && tk2_canvas_request(w, h); }
static void tk2_vr_start(void) {
    extern void vr_resolution(int *, int *);   /* the VR settings (settings_game.h) */
    int w = 0, h = 0;
    if (!vr_active()) return;
    vr_resolution(&w, &h);
    if (w > 0 && h > 0 && tk2_canvas_request((unsigned)w, (unsigned)h)) fprintf(stderr, "[vr] Tears of the Kingdom NS2 starts with %dx%d eye targets\n", w, h);
    else fprintf(stderr, "[vr] Tears of the Kingdom NS2: the eye size %dx%d does not fit this start's canvas; the game's own\n", w, h);
}
#endif
/* The size of a resolution mode; the game's own (OUTPUT_MODE_OFF / _METALFX) once it has set one. */
static int tk2_mode_size(int mode, unsigned *w, unsigned *h) {
    unsigned cw, ch; tk2_capacity(&cw, &ch);
    if (!cw) return 0;
    if (mode == OUTPUT_MODE_OFF || mode == OUTPUT_MODE_METALFX) {
        uint64_t own = tk2_page_load(TK2_PAGE_OWN);
        if (!own) return 0;
        *w = (unsigned)own; *h = (unsigned)(own >> 32); return 1;
    }
    if (mode == OUTPUT_MODE_720P || mode == OUTPUT_MODE_720P_METALFX) { *w = 1280; *h = 720; return 1; }
    if (mode == OUTPUT_MODE_NATIVE || mode == OUTPUT_MODE_NATIVE_METALFX) { *w = 2560; *h = 1440; return 1; }
    if (mode == OUTPUT_MODE_NATIVE_4K && cw >= 3840 && ch >= 2160) { *w = 3840; *h = 2160; return 1; }
    if (mode == OUTPUT_MODE_NATIVE_5K && cw >= 5120 && ch >= 2880) { *w = 5120; *h = 2880; return 1; }   /* the 5K overlay and swapchain */
#if TARGET_OS_OSX   /* 4K + MetalFX to 5K: Mac only, as 1.4.3's picture_4k_to_5k_available; the 4K canvas, MetalFX to 5120x2880 */
    if (mode == OUTPUT_MODE_4K_TO_5K_METALFX && cw >= 3840 && ch >= 2160) { *w = 3840; *h = 2160; return 1; }
#endif
    return 0;
}
/* 4K + MetalFX to 5K on or off: mfx_target 5120x2880 with the output scaler's own two flags off (1.4.3's picture_4k_to_5k_set). */
static void tk2_5k_set(int on) {
    extern void dm_gfx_set_flag(const char *, int);
    atomic_store(&tk2_out_5k, on != 0);
    dm_gfx_set_flag("mfx_target", on ? (int)mfx_target_pack(5120, 2880) : 0);
}
static int tk2_mode_metalfx(int mode) {
    return mode == OUTPUT_MODE_METALFX || mode == OUTPUT_MODE_720P_METALFX || mode == OUTPUT_MODE_NATIVE_METALFX;
}

int runtime_output_res(unsigned *w, unsigned *h) {
    unsigned cw, ch; tk2_capacity(&cw, &ch);
    if (!cw) return 0;
    *w = cw; *h = ch; return 1;
}
uint64_t runtime_output_res_extra_bytes(void) { unsigned w, h; tk2_capacity(&w, &h); return tk2_extra_bytes; }
uint64_t runtime_output_size_current(void) { return tk2_canvas_now(); }
int runtime_output_modes(void) {
    if (vr_active()) return 1 << OUTPUT_MODE_NATIVE;   /* as 1.4.3: the VR page has the size */
    if (!tk2_page_load(TK2_PAGE_OWN)) return 0;   /* not before the game has set its own canvas */
    int modes = 0;
    static const int all[] = {OUTPUT_MODE_OFF, OUTPUT_MODE_METALFX, OUTPUT_MODE_720P, OUTPUT_MODE_720P_METALFX,
                              OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_METALFX, OUTPUT_MODE_NATIVE_4K, OUTPUT_MODE_4K_TO_5K_METALFX, OUTPUT_MODE_NATIVE_5K};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++) { unsigned w, h; if (tk2_mode_size(all[i], &w, &h)) modes |= 1 << all[i]; }
    return modes;
}
int runtime_output_mode(void) {
    extern int mfxup_output_enabled(void);
    if (vr_active()) return OUTPUT_MODE_NATIVE;
    uint64_t want = tk2_page_load(TK2_PAGE_REQUEST), now = tk2_canvas_now();
    int mfx = mfxup_output_enabled();
    if (want <= TK2_REQUEST_OWN) return !tk2_page_load(TK2_PAGE_OWN) ? -1 : mfx ? OUTPUT_MODE_METALFX : OUTPUT_MODE_OFF;
    /* a picked size first: one that is also the game's own is still the size picked */
    static const int all[] = {OUTPUT_MODE_720P, OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_4K, OUTPUT_MODE_NATIVE_5K, OUTPUT_MODE_OFF};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++) {
        unsigned w, h;
        if (!tk2_mode_size(all[i], &w, &h) || tk2_pack(w, h) != now) continue;
        if (all[i] == OUTPUT_MODE_NATIVE_4K) return atomic_load(&tk2_out_5k) ? OUTPUT_MODE_4K_TO_5K_METALFX : OUTPUT_MODE_NATIVE_4K;
        if (all[i] == OUTPUT_MODE_NATIVE_5K) return OUTPUT_MODE_NATIVE_5K;
        return mfx ? (all[i] == OUTPUT_MODE_OFF ? OUTPUT_MODE_METALFX : all[i] == OUTPUT_MODE_720P ? OUTPUT_MODE_720P_METALFX : OUTPUT_MODE_NATIVE_METALFX) : all[i];
    }
    return -1;   /* a size no mode has (自适应窗口分辨率) */
}
int runtime_output_mode_set(int mode) {
    extern void dm_gfx_set_flag(const char *, int);
    unsigned w, h;
    if (vr_active()) return 0;   /* the VR page's size stays */
    if (mode < OUTPUT_MODE_OFF || mode > OUTPUT_MODE_LAST || !(runtime_output_modes() & 1 << mode) || !tk2_mode_size(mode, &w, &h)) return 0;
    if (mode == OUTPUT_MODE_OFF || mode == OUTPUT_MODE_METALFX ? !tk2_canvas_own() : !tk2_canvas_request(w, h)) return 0;
    int mfx = tk2_mode_metalfx(mode);
    dm_gfx_set_flag("mfx_output", mfx); dm_gfx_set_flag("mfx_upscale", mfx);
    tk2_5k_set(mode == OUTPUT_MODE_4K_TO_5K_METALFX);
    fprintf(stderr, "[totk] picture: %ux%u%s\n", w, h, mode == OUTPUT_MODE_4K_TO_5K_METALFX ? ", MetalFX to 5120x2880" : mfx ? " + MetalFX" : "");
    return 1;
}
int runtime_output_native(int mode, unsigned *w, unsigned *h) { return tk2_mode_size(mode, w, h); }
int runtime_output_canvas_max(unsigned *w, unsigned *h) {
    if (vr_active() || !runtime_output_modes()) return 0;
    return runtime_output_res(w, h);
}
int runtime_output_canvas_set(unsigned w, unsigned h) {
    extern void dm_gfx_set_flag(const char *, int);
    if (vr_active() || !runtime_output_modes() || !tk2_canvas_request(w, h)) return 0;
    dm_gfx_set_flag("mfx_output", 0); dm_gfx_set_flag("mfx_upscale", 0); tk2_5k_set(0);
    fprintf(stderr, "[totk] picture: the window's size, %ux%u\n", w, h);
    return 1;
}
