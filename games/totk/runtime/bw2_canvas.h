/* Breath of the Wild NS2 (GAME_BOTW2): the settings panel's resolution, as on Breath of the Wild 1.9.0
   (game_patches_botw.c patch_output_res). Included once, by bw2_patches.h.

   The Edition draws 2560x1440 when docked, in a 3840x2160 swapchain (1.9.0: 1920x1080 in its own size). As in 1.9.0 the
   docked branch of the display-mode routine (main+0xf3d9fc, 1.9.0 main+0x1266074; its jump table main+0x17f7186 sends
   modes 0 and 2 to main+0xf3da48) writes that size: {screen width, render width} as floats at the graphics object's
   +0x1210, {width, height} to the system task (+0x4c0, which the renderer lays its targets out by), and the viewport with
   the window's crop (main+0xb53c34). Six words of the branch now load the size from main's data page, so any size goes
   through the game's own code. The routine runs when a mode is requested (+0x11bd, 0xff = none; main+0xf3d524, under the
   game's lock); +0x11be is the mode in force.

   A pick only writes the page's request. The next present (bw2_canvas_present) moves it to the size the branch loads and
   asks the game to apply its mode again, once for each pick: as soon as the graphics exist, the game is docked and has no
   request of its own. What the game draws at is not looked at, because it is not always the mode's: while a pre-rendered
   movie plays, the game gives the task and the window the movie's 1920x1080 in every frame (main+0xde3f34..0xde3f70), and
   asks for its mode itself when the movie ends (main+0xde3940), which brings the picked size back. Until 2026-12-22 the
   size drawn was compared with the pick at every present: during a movie the two undid each other, and the game made its
   render targets anew in almost every frame until the memory was gone (report 1030: 462 times in 10 s, 7.7 to 16.9 GB).
   The static {2560, 1440} (main+0x1f314f0), by which the dungeon map and the noise gauge scale (main+0xa9ef1c,
   main+0xacf8c0), follows the pick.

   Heaps. They are sized in the code for 2560x1440: the graphics system's GPU heap 460 MiB (main+0xf38f4c), inside
   RootHeap, 8856 MiB (main+0x8f9194), inside the process's 8920 MiB (nninitStartup, main+0x1220). What the GPU heap holds
   grows at most with the canvas's pixels, so it gets that: 3840x2160 1035 MiB, 5120x2880 1840 MiB (under the 2 GiB the
   game's signed sizes hold), and the two around it, and the application pool, as much more. The swapchain and its 192 MiB
   heap (main+0x8f9530) only grow for 5120x2880. These are addresses: a page the game does not touch costs no memory.
   Data page (bw2_patches.h; +0..+12 are the frame step's): +16 {screen, render} floats, +24 {width, height}, +32 the
   request (0 nothing picked, EDITION_CANVAS_OWN, else w | h << 32). */

enum { EDITION_CANVAS_OWN = 1 };   /* the request word: the game's own size again */
static uint64_t edition_canvas_pack(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
enum {
    BW2_PAGE_FLOATS = 16, BW2_PAGE_SIZE = 24, BW2_PAGE_REQUEST = 32,
    BW2_OWN_W = 2560, BW2_OWN_H = 1440, BW2_MIN_W = 640, BW2_MIN_H = 360,
    BW2_GFX = 0x1f31520,            /* -> the graphics object (1.9.0 main+0x1e43df0) */
    BW2_SYSTEM_TASK = 0x1f25f40,    /* -> the system task, +0x4c0 the docked size (main+0xd2cdb4) */
    BW2_STATIC = 0x1f314f0, BW2_STATIC_GUARD = 0x1f314f8,
    BW2_MODE_REQ = 0x11bd, BW2_MODE_CUR = 0x11be, BW2_TV_SIZE = 0x4c0,
    BW2_GPU_MIB = 460, BW2_SWAP_MIB = 192, BW2_ROOT_MIB = 8856, BW2_MEMORY_MIB = 8920,
};
static uint8_t *bw2_main;              /* main's image, set once the patch is in */
static _Atomic(uint8_t *) bw2_canvas_page;
static unsigned bw2_cap_w, bw2_cap_h;   /* the largest canvas of this start; 0 with TOTK_OUTPUT_RES=0 */
static unsigned bw2_gpu_extra, bw2_swap_extra, bw2_extra;   /* MiB more than the game's own heaps */
static pthread_once_t bw2_cap_once = PTHREAD_ONCE_INIT;

#if !TARGET_OS_IPHONE
/* The MiB a heap of <mib> for <from> pixels needs beside them for <to>, in steps of 16. */
static unsigned bw2_heap_growth(unsigned mib, uint64_t from, uint64_t to) {
    if (to <= from) return 0;
    uint64_t more = (mib * (to - from) + from - 1) / from;
    return (unsigned)((more + 15) & ~15ull);
}
#endif
static void bw2_capacity_decide(void) {
#if TARGET_OS_IPHONE
    /* iOS keeps the game's own 2560x1440 heaps and never grows GPU / swapchain / root heaps for 4K or 5K. */
    bw2_cap_w = BW2_OWN_W; bw2_cap_h = BW2_OWN_H;
    bw2_gpu_extra = bw2_swap_extra = bw2_extra = 0;
    fprintf(stderr, "[totk] " EDITION_NAME " resolution: up to %ux%u (iOS: the game's own heaps)\n", bw2_cap_w, bw2_cap_h);
    return;
#else
    if (getenv("TOTK_EXPORT_IOS")) {
        bw2_cap_w = BW2_OWN_W; bw2_cap_h = BW2_OWN_H;
        bw2_gpu_extra = bw2_swap_extra = bw2_extra = 0;
        fprintf(stderr, "[totk] " EDITION_NAME " resolution: up to %ux%u (iOS export: the game's own heaps)\n", bw2_cap_w, bw2_cap_h);
        return;
    }
    const char *e = getenv("TOTK_OUTPUT_RES");
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[totk] " EDITION_NAME " resolution: the game's own (TOTK_OUTPUT_RES=0)\n"); return; }
    const int five_k = !access("extracted/" TOTK_GAME_DIR "/native-5k", R_OK);   /* build_app.py --native-5k, or 32 GB and more */
    bw2_cap_w = five_k ? 5120 : 3840; bw2_cap_h = five_k ? 2880 : 2160;
    const uint64_t px = (uint64_t)bw2_cap_w * bw2_cap_h;
    bw2_gpu_extra = bw2_heap_growth(BW2_GPU_MIB, (uint64_t)BW2_OWN_W * BW2_OWN_H, px);
    if (bw2_shadow_res_wanted()) bw2_gpu_extra += SHADOW_RES_HEAP_MIB;
    bw2_swap_extra = bw2_heap_growth(BW2_SWAP_MIB, 3840ull * 2160, px);
    bw2_extra = (bw2_gpu_extra + bw2_swap_extra + 63) & ~63u;
#endif
}
static void edition_canvas_capacity(unsigned *w, unsigned *h) { pthread_once(&bw2_cap_once, bw2_capacity_decide); *w = bw2_cap_w; *h = bw2_cap_h; }

static _Atomic uint64_t *bw2_page_word(unsigned off) {
    uint8_t *page = atomic_load(&bw2_canvas_page);
    return page ? (_Atomic uint64_t *)(void *)(page + off) : NULL;
}
static uint64_t edition_canvas_own(void) { return atomic_load(&bw2_canvas_page) ? edition_canvas_pack(BW2_OWN_W, BW2_OWN_H) : 0; }
static uint64_t edition_canvas_wanted(void) { _Atomic uint64_t *p = bw2_page_word(BW2_PAGE_REQUEST); return p ? atomic_load(p) : 0; }
static int edition_canvas_request(unsigned w, unsigned h) {
    unsigned cw, ch; edition_canvas_capacity(&cw, &ch);
    _Atomic uint64_t *want = bw2_page_word(BW2_PAGE_REQUEST);
    if (!want || w < BW2_MIN_W || h < BW2_MIN_H || w > cw || h > ch) return 0;
    atomic_store(want, edition_canvas_pack(w, h));
    return 1;
}
static int edition_canvas_request_own(void) {
    _Atomic uint64_t *want = bw2_page_word(BW2_PAGE_REQUEST);
    if (!want) return 0;
    atomic_store(want, EDITION_CANVAS_OWN);
    return 1;
}
static uint64_t edition_canvas_extra_bytes(void) { unsigned w, h; edition_canvas_capacity(&w, &h); return (uint64_t)bw2_extra << 20; }
static int edition_canvas_held(void) { return 0; }
enum { EDITION_OWN_IS_2K = 1 };
#include "ns2_edition_output.h"   /* the settings panel's modes on this canvas */

static uint64_t bw2_floats(uint64_t size) {   /* {screen width, render width}: the scene is drawn at the canvas's size */
    const float w = (float)(uint32_t)size; uint32_t b; memcpy(&b, &w, 4);
    return (uint64_t)b << 32 | b;
}
static uint64_t bw2_main_u64(uint64_t off) { return atomic_load((_Atomic uint64_t *)(void *)(bw2_main + off)); }

static int bw2_ask;   /* the page's size changed and the game has not been asked for it yet; the presenting thread's */

/* At every present, on the presenting thread (runtime_frame_step_update). */
static void bw2_canvas_present(void) {
    _Atomic uint64_t *floats = bw2_page_word(BW2_PAGE_FLOATS), *size = bw2_page_word(BW2_PAGE_SIZE);
    if (!floats) return;
    const uint64_t want = edition_canvas_now();
    if (atomic_load(size) != want) { atomic_store(floats, bw2_floats(want)); atomic_store(size, want); bw2_ask = 1; }
    if (atomic_load((_Atomic uint8_t *)(bw2_main + BW2_STATIC_GUARD)) & 1 && bw2_main_u64(BW2_STATIC) != want)
        atomic_store((_Atomic uint64_t *)(void *)(bw2_main + BW2_STATIC), want);
    const uint8_t *task = (const uint8_t *)(uintptr_t)bw2_main_u64(BW2_SYSTEM_TASK);
    uint8_t *gfx = (uint8_t *)(uintptr_t)bw2_main_u64(BW2_GFX), none = 0xff;
    if (!bw2_ask || !gfx || !task) return;
    const uint8_t mode = atomic_load((_Atomic uint8_t *)(gfx + BW2_MODE_CUR));
    if ((mode != 0 && mode != 2) || !atomic_compare_exchange_strong((_Atomic uint8_t *)(gfx + BW2_MODE_REQ), &none, mode)) return;
    bw2_ask = 0;
    uint32_t drawn[2]; memcpy(drawn, task + BW2_TV_SIZE, 8);
    fprintf(stderr, "[totk] " EDITION_NAME " canvas %ux%u -> %ux%u (the game applies its display mode again)\n",
            drawn[0], drawn[1], (unsigned)want, (unsigned)(want >> 32));
}

/* movz with a 16-bit immediate in 64 KiB (hw 1), and a 64-bit size's two words: movz x, #<low>, lsl #16; movk x, #<high>, lsl #32 */
static uint32_t bw2_imm(uint32_t word, unsigned imm) { return (word & ~(0xffffu << 5)) | (imm & 0xffffu) << 5; }

static void bw2_patch_canvas(Module *m, uint64_t page) {
    unsigned cw, ch; edition_canvas_capacity(&cw, &ch);
    if (!cw) return;
    const uintptr_t b = (uintptr_t)m->base;
    const uint64_t root = (uint64_t)(BW2_ROOT_MIB + bw2_extra) << 20, memory = (uint64_t)(BW2_MEMORY_MIB + bw2_extra) << 20;
    const unsigned swap_w = cw > 3840 ? cw : 3840, swap_h = ch > 2160 ? ch : 2160;
    const EditionWord words[] = {
        /* the docked branch */
        {0xf3da48, 0xd2a8a408 /* mov x8, #0x45200000 (2560.0) */, edition_adrp(8, b + 0xf3da48, b + page)},
        {0xf3da4c, 0x910003e2 /* mov x2, sp */, 0x910003e2},
        {0xf3da50, 0x2a1f03e1 /* mov w1, wzr */, 0x2a1f03e1},
        {0xf3da54, 0xf2e8a408 /* movk x8, #0x4520, lsl #48 */, 0xf9400908 /* ldr x8, [x8, #16] */},
        {0xf3da58, 0xf9090a68 /* str x8, [x19, #0x1210] */, 0xf9090a68},
        {0xf3da5c, 0xd2814008 /* mov x8, #2560 */, edition_adrp(8, b + 0xf3da5c, b + page)},
        {0xf3da60, 0xf2c0b408 /* movk x8, #1440, lsl #32 */, 0xf9400d08 /* ldr x8, [x8, #24] */},
        {0xf3da64, 0xf90003e8 /* str x8, [sp] */, 0xf90003e8},
        {0xf3da68, 0x90007f48 /* adrp x8, main+0x1f25000 */, 0x90007f48},
        {0xf3da6c, 0x913d0108 /* add x8, x8, #0xf40: the system task */, 0x913d0108},
        {0xf3da70, 0xf9400100 /* ldr x0, [x8] */, 0xf9400100},
        {0xf3da74, 0x97f7bcd0 /* bl main+0xd2cdb4 */, 0x97f7bcd0},
        {0xf3da78, 0xf0007a88 /* adrp x8, main+0x1e90000 */, 0xf0007a88},
        {0xf3da7c, 0x2a1f03e1 /* mov w1, wzr */, 0x2a1f03e1},
        {0xf3da80, 0xf9450908 /* ldr x8, [x8, #0xa10] */, 0xf9450908},
        {0xf3da84, 0x2a1f03e2 /* mov w2, wzr */, 0x2a1f03e2},
        {0xf3da88, 0x52814003 /* mov w3, #2560 */, 0xb94003e3 /* ldr w3, [sp] */},
        {0xf3da8c, 0xf9400100 /* ldr x0, [x8] */, 0xf9400100},
        {0xf3da90, 0x5280b404 /* mov w4, #1440 */, 0xb94007e4 /* ldr w4, [sp, #4] */},
        {0xf3da94, 0x97f05868 /* bl main+0xb53c34 */, 0x97f05868},
        /* the task's setter only reads the pair, so [sp] is whole for the viewport */
        {0xd2cdc0, 0xb9400048 /* ldr w8, [x2] */, 0xb9400048},
        {0xd2cdc4, 0xb904c008 /* str w8, [x0, #0x4c0] */, 0xb904c008},
        /* the static's initialisers: checked, the game's own size stays until the first present */
        {0x8f9974, 0xd2814009, 0xd2814009}, {0x8f9980, 0xf2c0b409, 0xf2c0b409},
        {0x8f99a8, 0xd2814009, 0xd2814009}, {0x8f99b4, 0xf2c0b409, 0xf2c0b409},
        {0xf39104, 0xd2814009, 0xd2814009}, {0xf39110, 0xf2c0b409, 0xf2c0b409},
        /* the swapchain, {3840, 2160} at two initialisers */
        {0x8f990c, 0xd281e009 /* mov x9, #3840 */, bw2_imm(0xd281e009, swap_w)},
        {0x8f9918, 0xf2c10e09 /* movk x9, #2160, lsl #32 */, bw2_imm(0xf2c10e09, swap_h)},
        {0x8f9940, 0xd281e009, bw2_imm(0xd281e009, swap_w)}, {0x8f994c, 0xf2c10e09, bw2_imm(0xf2c10e09, swap_h)},
        /* heaps */
        {0xf38f4c, 0x52a3980a /* mov w10, #460 MiB */, bw2_imm(0x52a3980a, (BW2_GPU_MIB + bw2_gpu_extra) << 4)},
        {0x8f9530, 0x52a18000 /* mov w0, #192 MiB */, bw2_imm(0x52a18000, (BW2_SWAP_MIB + bw2_swap_extra) << 4)},
        {0x8f9194, 0xd2a53008 /* mov x8, #0x29800000 */, bw2_imm(0xd2a53008, (unsigned)(root >> 16))},
        {0x8f919c, 0xf2c00048 /* movk x8, #2, lsl #32 */, bw2_imm(0xf2c00048, (unsigned)(root >> 32))},
        {0x1220, 0xd2a5b000 /* mov x0, #0x2d800000 */, bw2_imm(0xd2a5b000, (unsigned)(memory >> 16))},
        {0x1224, 0xf2c00040 /* movk x0, #2, lsl #32 */, bw2_imm(0xf2c00040, (unsigned)(memory >> 32))},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": display mode and heap code differs from verified 1.9.0");
    const uint64_t own = edition_canvas_pack(BW2_OWN_W, BW2_OWN_H);
    uint8_t *data = m->base + page;
    atomic_store((_Atomic uint64_t *)(void *)(data + BW2_PAGE_FLOATS), bw2_floats(own));
    atomic_store((_Atomic uint64_t *)(void *)(data + BW2_PAGE_SIZE), own);
    atomic_store((_Atomic uint64_t *)(void *)(data + BW2_PAGE_REQUEST), 0);
    edition_write(m, words, BW2_COUNT(words));
    bw2_main = m->base;
    atomic_store(&bw2_canvas_page, data);
#if TARGET_OS_IPHONE
    {
        const char *res = getenv("TOTK_OUTPUT_RES");
        unsigned rw = 0, rh = 0;
        if (res && *res && strcmp(res, "0") && ns2_parse_resolution(res, &rw, &rh)) edition_canvas_request(rw, rh);
    }
#else
    if (!getenv("TOTK_EXPORT_IOS")) {
        const char *res = getenv("TOTK_OUTPUT_RES");
        unsigned rw = 0, rh = 0;
        if (res && *res && strcmp(res, "0") && ns2_parse_resolution(res, &rw, &rh)) edition_canvas_request(rw, rh);
    }
#endif
    fprintf(stderr, "[totk] " EDITION_NAME " canvas: the settings panel picks it up to %ux%u (swapchain %ux%u); heaps: GPU %u MiB, swapchain %u MiB, root and memory +%u MiB\n",
            cw, ch, swap_w, swap_h, BW2_GPU_MIB + bw2_gpu_extra, BW2_SWAP_MIB + bw2_swap_extra, bw2_extra);
}
