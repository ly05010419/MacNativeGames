#include "game_patches.h"
#include "aspect_patch.h"   /* shared/runtime: the picture in the screen's shape, as the Zelda ports' */
#include "game_version.h"
#include "world_survey.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ACNH 1.2.1 game-code hooks: one thread per context in main+0x1be5b30 (acnh_ctx_lock.c; ACNH_CTX_LOCK=0 leaves it out),
   diagnostics-only draw hook (acnh_draw_hook.c, ACNH_DRAWHOOK=1), and LocationAdjuster NULL guards (acnh_ui_patch.c). */
void acnh_ctx_lock_install(Module *m);
void acnh_draw_hook_install(Module *m);
void acnh_ui_patch_install(Module *m);
/* The screen's shape (user 2026-11-20: "动森 全屏支持 iphone 不要黑边 真正全屏"; shared/runtime/aspect_patch.h, as Tears of the
   Kingdom's): the three places 3.0.3's sead::PerspectiveProjection takes its aspect ratio, the viewport's width over its
   height into +0xb0 (the projection made, main+0x3db3654; its fovy set, main+0x3db3830; the field camera's own, main+0x1513cc0,
   which NXNative's notes on this game call the views that follow the field camera), each the fdiv that leaves the ratio
   in s0. While a ratio sits on the data page after main the stub puts it instead: the camera sees the wider view (more
   at the sides, shapes in proportion), the 16:9 canvas holds it squeezed across and the present widens it over the
   screen (nvn_mtl.m present_stretch), the HUD squeezed back (uw_ui_squeeze). iPhone / iPad: always the screen's shape
   (TOTK_ASPECT=0 for 16:9); Mac: TOTK_ASPECT. The stubs sit in main's text padding (from text_end, 3 x 32 bytes); the
   iOS export runs this on the Mac, so the embedded text carries them. */
#if ACNH_VERSION_RAW == 2228224
static void acnh_aspect_install(Module *m) {
    static const uint64_t sites[] = {0x1513cc0, 0x3db3654, 0x3db3830};
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;   /* main's extra page (loader.c map_module) */
    aspect_install(m, "3.0.3", sites, sizeof sites / sizeof *sites, 0, (m->text_end + 15) & ~15ULL, 0, data_off);
}
#endif
/* The game's own resolution table (3.0.3): main+0x4076728 holds 960x540, 1280x720, 1600x900, 1920x1080, 2560x1440 and
   3840x2160 as float pairs. Every frame main+0x1527ebc picks entry 3 (console) or 1 (handheld) for the 3D views' render
   scale (the entry over the framebuffer's size) and the display buffer's crop; the framebuffer itself is made at start from
   the platform config's sizes, fixed 1920x1080 immediates. A resolution is one entry everywhere: the create arg's display
   size (main+0x5c9b78), the platform config's static display size (slot 7, +0x5cdd14) and slot 3's size (+0x5cdcc0), the
   layouts' DrawInfo framebuffer size as floats and integers (+0x31cee58, +0x31cee98), and the console mode's pick (+0x1527ec0),
   so the framebuffer is made at that size and the 3D draws it at scale 1. Read at start: graphics-resolution.txt (the
   settings panel, the next launch) or ACNH_RESOLUTION=<entry 0..5> first. The sites are the ones NXNative's notes on this
   game list for its screen shape (dm/games/01006F8002326000/patches.py, MIT; none of its code is used); each word is checked
   to be the original before it is changed. */
#if ACNH_VERSION_RAW == 2228224
static const unsigned acnh_res_sizes[6][2] = {{960, 540}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
static int acnh_res_entry = 3;   /* the entry in force: 3, the game's 1920x1080, unless one was chosen */
static uint32_t movz_w(unsigned rd, unsigned imm) { return 0x52800000u | imm << 5 | rd; }
static uint32_t movz_x(unsigned rd, unsigned imm) { return 0xd2800000u | imm << 5 | rd; }
static uint32_t movz_x16(unsigned rd, unsigned imm) { return 0xd2a00000u | imm << 5 | rd; }   /* lsl #16 */
static uint32_t movk_x32(unsigned rd, unsigned imm) { return 0xf2c00000u | imm << 5 | rd; }
static uint32_t movk_x48(unsigned rd, unsigned imm) { return 0xf2e00000u | imm << 5 | rd; }
static unsigned float_hi(float v) { uint32_t b; memcpy(&b, &v, 4); return b >> 16; }   /* every entry's low half is 0 */
static int acnh_res_wanted(void) {
    const char *e = getenv("ACNH_RESOLUTION"); char word[16];
    if (!e && runtime_setting_word("graphics-resolution.txt", word, sizeof word)) e = word;
    if (!e || !*e) return 3;
    char *end; long v = strtol(e, &end, 10);
    if (end == e || v < 0 || v > 5) { fprintf(stderr, "[acnh] resolution: \"%s\" is not an entry 0..5, 1920x1080\n", e); return 3; }
    return (int)v;
}
/* The framebuffer pool's growth over 1920x1080 for entry k (12.8 bytes a pixel), page-rounded; 0 at or below 1080p. */
static uint64_t acnh_res_grow(int k) {
    uint64_t px = (uint64_t)acnh_res_sizes[k][0] * acnh_res_sizes[k][1], base = 1920ull * 1080;
    return px > base ? ((px - base) * 64 / 5 + 0xfff) & ~0xfffull : 0;
}
static uint32_t acnh_res_rt_pool(int k) {   /* the render-target pool for entry k: 0x4c00000 x the pixels over 1920x1080, whole MiB */
    uint64_t px = (uint64_t)acnh_res_sizes[k][0] * acnh_res_sizes[k][1], base = 1920ull * 1080;
    uint64_t n = px > base ? (0x4c00000ull * px / base + 0xfffff) & ~0xfffffull : 0x4c00000;
    return (uint32_t)n;
}
static void acnh_resolution_install(Module *m) {
    int k = acnh_res_wanted(); if (k == 3) return;
    unsigned w = acnh_res_sizes[k][0], h = acnh_res_sizes[k][1];
    const struct { uint64_t at; uint32_t was, now; } sites[] = {
        {0x5c9b78, 0x52808708, movz_w(8, h)}, {0x5c9b7c, 0x5280f009, movz_w(9, w)},                  /* create arg +0x60 */
        {0x5cdd14, 0x52808709, movz_w(9, h)}, {0x5cdd18, 0x5280f008, movz_w(8, w)},                  /* slot 7 */
        {0x5cdcc0, 0xd280f008, movz_x(8, w)}, {0x5cdcc4, 0xf2c08708, movk_x32(8, h)},                /* slot 3 +0x14 */
        {0x31cee58, 0xd2a89e18, movz_x16(24, float_hi((float)w))}, {0x31cee60, 0xf2e890f8, movk_x48(24, float_hi((float)h))},   /* DrawInfo +0x108 */
        {0x31cee98, 0xd280f008, movz_x(8, w)}, {0x31cee9c, 0xf2c08708, movk_x32(8, h)},              /* DrawInfo +0x138 */
        {0x1527ec0, 0x52800069, movz_w(9, (unsigned)k)},                                             /* the console mode's entry */
        /* The render targets' GPU pool: create arg +0xa8, 0x4c00000 at 1920x1080 (the physical and virtual pools of that
           size, TOTK_POOL_LOG / vpool), host memory. Its allocator (main+0x3867170, 64 KiB blocks) returned 0 at 2560x1440
           (main+0x3849414, then the fault at +0x38497e0), so it takes the pixels' ratio, in MiB. */
        {0x5c9b90, 0x52a0980a, 0x52a0000au | acnh_res_rt_pool(k) >> 16 << 5},
    };
    enum { N = sizeof sites / sizeof *sites };
    /* The framebuffers' memory pool (the second pool the game makes, inside FWGfxSystem) is 12.8 bytes a pixel: 0x1950000 at
       1920x1080, 0x2d00000 at 2560x1440 (TOTK_POOL_LOG, both runs). It comes out of cSys, whose size is the first entry of
       the game's heap size table (main+0x404d658: cSys 0xa8df000, cGfx, cRes, cSnd, cScene, cDbg); AppSysHeap takes what cSys
       has left (size 0, main+0x6ba760), so at 2K it kept 0x1d58 bytes and the next 0x2640-byte allocation returned 0
       (TOTK_CRASH_HEAPS at the crash, main+0x37c6a10). cSys grows by the pool's growth, and the memory reported to the game
       by the same (runtime_output_res_extra_bytes): no other heap gets less. */
    uint64_t grow = acnh_res_grow(k), rt_grow = acnh_res_rt_pool(k) - 0x4c00000ull;
    if (grow) {
        uint64_t was[2]; memcpy(was, m->base + 0x404d658, 16);
        if (was[0] != 0xa8df000 || was[1] != 0x9900000) { fprintf(stderr, "[acnh] resolution: the heap size table is %#llx %#llx, not cSys 0xa8df000 cGfx 0x9900000; the game's 1920x1080 kept\n", (unsigned long long)was[0], (unsigned long long)was[1]); return; }
    }
    for (unsigned i = 0; i < N; i++) {
        uint32_t got; memcpy(&got, m->base + sites[i].at, 4);
        if (got != sites[i].was) { fprintf(stderr, "[acnh] resolution: +%#llx is %08x, not %08x; the game's 1920x1080 kept\n", (unsigned long long)sites[i].at, got, sites[i].was); return; }
    }
    for (unsigned i = 0; i < N; i++) memcpy(m->base + sites[i].at, &sites[i].now, 4);
    if (grow) { uint64_t now[2] = {0xa8df000 + grow, 0x9900000 + rt_grow}; memcpy(m->base + 0x404d658, now, 16);
        fprintf(stderr, "[acnh] resolution: cSys heap %#llx (+%llu KiB for the framebuffers), cGfx heap %#llx (+%llu KiB for the render-target pool)\n",
                (unsigned long long)now[0], (unsigned long long)(grow >> 10), (unsigned long long)now[1], (unsigned long long)(rt_grow >> 10)); }
    acnh_res_entry = k;
    fprintf(stderr, "[acnh] resolution: render-target pool %#x\n", acnh_res_rt_pool(k));
    fprintf(stderr, "[acnh] resolution %ux%u: the game's own table entry %d (framebuffer, layouts and 3D at that size; %u sites)\n", w, h, k, N);
}
#endif
void runtime_game_patches(Module *m) {
    runtime_survey_init(m);
#if ACNH_VERSION_RAW == 2228224
    acnh_aspect_install(m);
    acnh_resolution_install(m);
#endif
#if ACNH_VERSION_RAW == 458752
    acnh_ctx_lock_install(m);
    acnh_draw_hook_install(m);
    acnh_ui_patch_install(m);
#endif
    fprintf(stderr,"[acnh] verified main mapped at %p\n", (void *)m->base);
}
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
#if ACNH_VERSION_RAW == 2228224
uint64_t runtime_output_res_extra_bytes(void) { static int k = -1; if (k < 0) k = acnh_res_wanted(); return acnh_res_grow(k) + acnh_res_rt_pool(k) - 0x4c00000ull; }   /* services.c app_pool: cSys's and cGfx's growth */
#else
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
#endif
#if ACNH_VERSION_RAW == 2228224
uint64_t runtime_output_size_current(void) { return (uint64_t)acnh_res_sizes[acnh_res_entry][1] << 32 | acnh_res_sizes[acnh_res_entry][0]; }
int runtime_acnh_resolution(void) { return acnh_res_entry; }
#else
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_acnh_resolution(void) { return 3; }
#endif
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
#if ACNH_VERSION_RAW != 2228224   /* 1.2.1 / 3.0.1: no aspect sites found; the game's own 16:9 */
float runtime_aspect_now(void) { return 0; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
int runtime_aspect_fit(int on) { (void)on; return 0; }
float runtime_aspect_ratio(void) { return 0; }
int runtime_aspect_set_ratio(float r) { (void)r; return 0; }
#endif
