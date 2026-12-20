/* Tears of the Kingdom, Nintendo Switch 2 Edition 1.4.3 (GAME_TOTK2): its game-code patches. Included once, by
   game_patches_ns2.c (the Switch 2 games' patch file), which calls tk2_patches() for the main module.

   The NS2 Edition is TotK 1.4.3's code compiled again: where these patches change it, the code is 1.4.3's instruction
   for instruction, with other registers, stack slots and object offsets. Each site was found by its shape and compared
   with 1.4.3's, instruction by instruction (2026-12-10); every word is checked against the verified program before any
   is written, and no branch lands inside the changed words (checked over the whole text; one lands on the first word
   of the first fade site, which the veneer runs in full). Of 1.4.3's high-frame-rate patches (game_patches_v143.c):
   - the real-time frame step (patch_realtime): needed, the producer is unchanged (patch_realtime below).
   - cloth and hair (patch_secondary_animation): not needed. 1.4.3 builds that clock from FrameRateMgr +0xd8 * +0x130,
     a time factor that assumes 30 Hz frames; the NS2 Edition builds it from +0x10 * +0x168 * +0x1c0 at all three
     places (the inline clocks main+0x50a468 and main+0x406a4c, the second call's main+0x54bdd0): the same two fields
     0x90 on, times the frame ratio +0x10 that FrameRateMgr's setter stores from the step (main+0x359694). With the
     real-time step that clock follows real time already; 1.4.3's veneers would scale it by the ratio a second time.
   - the trampoline check (patch_slowmo_bounce): needed, unchanged (patch_bounce below).
   - the fade counters (patch_fade_increment): needed, unchanged (patch_fade below).
   And as 1.4.3's patch_output_res, the settings panel's resolution (tk2_canvas.h patch_canvas), and as 1.4.3's
   aspect_install, its aspect ratio (patch_aspect).
   The veneers sit in the rewriter's patch-area tail, from main's file end (16-byte aligned) up to the data page: read
   and executable like the rest of that area (loader.c sets patch_off..page_up(file_size) RX after the patches and
   invalidates its instruction cache) and never written by the rewriter. 1.4.3 keeps its veneer block there too
   (text_padding_v143.h). There is no iOS build: the patches write code when the game starts. */
#pragma once
#include "game_patches.h"
#include "runtime.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <TargetConditionals.h>

#if TARGET_OS_IPHONE
#error "Tears of the Kingdom NS2 has no iOS build: its patches write code when the game starts"
#endif

enum {
    TK2_BOUNCE = 0, TK2_BOUNCE_WORDS = 6,   /* trampoline check (patch_bounce) */
    TK2_FADE = 32, TK2_FADE_WORDS = 20,     /* fade counters (patch_fade) */
    TK2_CANVAS_OWN = 112,                   /* the game's own canvas, at its setter (tk2_canvas.h patch_canvas) */
    TK2_CANVAS_CHECK = 144,                 /* the canvas's "publish?" test */
    TK2_CANVAS_PUBLISH = 208,               /* the canvas's publication */
    TK2_ASPECT = 256, TK2_ASPECT_SITES = 4, /* the aspect ratio's stubs (patch_aspect), ASPECT_STUB bytes a site */
    TK2_ASPECT_VERT = 384,                  /* its Vert+ stubs for the two camera sites (TOTK_ASPECT_VERT=1 only) */
    TK2_EFFECTS = 992,                      /* the effects page's stubs (effects_patch.h, EFFECTS_STUB_BYTES) */
    TK2_PROMPT = 1408,                      /* the button prompts' veneer (prompt_cache.h, 16 bytes) */
    TK2_VENEERS = 1424,                     /* the block */
};
_Static_assert(TK2_BOUNCE + TK2_BOUNCE_WORDS * 4 <= TK2_FADE, "tk2 veneers: the bounce veneer overlaps the fade veneer");
_Static_assert(TK2_FADE + TK2_FADE_WORDS * 4 <= TK2_CANVAS_OWN, "tk2 veneers: the fade veneer overlaps the canvas veneers");
_Static_assert(TK2_FADE % 16 == 0 && TK2_CANVAS_OWN % 16 == 0 && TK2_CANVAS_CHECK % 16 == 0 && TK2_CANVAS_PUBLISH % 16 == 0 &&
               TK2_ASPECT % 16 == 0 && TK2_ASPECT_VERT % 16 == 0 && TK2_VENEERS % 16 == 0, "tk2 veneers: 16-byte aligned");

typedef struct { uint64_t off; uint32_t original, patched; } Tk2Word;

static uint32_t tk2_branch(uint64_t from, uint64_t to) {
    const int64_t delta = (int64_t)to - (int64_t)from;
    if ((delta & 3) || delta < -(1LL << 27) || delta >= (1LL << 27)) runtime_fail("Tears of the Kingdom NS2: veneer branch out of range");
    return 0x14000000u | ((uint32_t)(delta >> 2) & 0x3ffffffu);
}
static uint32_t tk2_adrp(unsigned reg, uint64_t pc, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(pc >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("Tears of the Kingdom NS2: frame-step data outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3) << 29) | ((imm >> 2) << 5) | reg;
}
/* Every original word, all inside main's text, before any is written. */
static void tk2_check(const Module *m, const Tk2Word *w, unsigned n, const char *failure) {
    for (unsigned i = 0; i < n; i++) {
        uint32_t word;
        if (w[i].off + 4 > m->text_end) runtime_fail(failure);
        memcpy(&word, m->base + w[i].off, 4);
        if (word != w[i].original) {
            fprintf(stderr, "[totk] Tears of the Kingdom NS2: main+%#llx is %08x where the verified program has %08x\n",
                    (unsigned long long)w[i].off, word, w[i].original);
            runtime_fail(failure);
        }
    }
}
static void tk2_write(Module *m, const Tk2Word *w, unsigned n) {
    for (unsigned i = 0; i < n; i++) memcpy(m->base + w[i].off, &w[i].patched, 4);
}
/* The veneer block: the patch-area tail, from main's file end up to the data page. */
static uint64_t tk2_veneer_block(const Module *m) {
    const uint64_t at = (m->file_size + 15) & ~15ULL, end = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (at < m->patch_off || at + TK2_VENEERS > end) runtime_fail("Tears of the Kingdom NS2: no room for the veneers in the patch-area tail");
    return at;
}
static void tk2_place(Module *m, uint64_t at, const uint32_t *code, size_t bytes, const char *failure) {
    for (size_t i = 0; i < bytes; i++) if (m->base[at + i]) runtime_fail(failure);
    memcpy(m->base + at, code, bytes);
}

/* Real-time frame step, as TotK 1.4.3's (game_patches_v143.c patch_realtime). FrameRateMgr's producer
   (main+0x35842c..0x358468) turns the nominal interval 60 / FPS (its system object's integer FPS now at +0x2a0, was
   +0x250) into the step with the game's 0.5 / 1.0 selector (+0x224 bit 0, was +0x1da), and a second path
   (main+0x2c1dcd8..0x2c1dcfc) sets a global to 60 / FPS * 0.5. Without this the game advances one fixed 1/60 s step per
   presented frame: uncapped at 98 fps its clock ran 50 minutes in 30 s, the Switch 1 version's 30 (same save,
   2026-12-10); with it 0.935 game minutes a second against the Switch 1 version's 0.957 (a picture every 2 s in both).
   The step is the mean of the last five present intervals, as on 1.4.3: no floor (a 1/120 s floor ran the game fast
   above 120 fps, 2338bb0), a hitch cut at 1/15 s, a gap over 0.25 s or under 1 ms starting the mean again. Its data is
   the page after main's file (loader.c: main's size is page_up(file_size) + 0x4000, readable and writable): +0 seconds
   * 30, +4 seconds, +8 seconds * 60, the layout of 1.4.3. */
static _Atomic uint64_t *frame_step_data;
static _Atomic uint32_t *frame_interval_data;
static _Atomic uint32_t pinned_step_us;
static uint64_t last_present_ns;
static double frame_samples[5];
static unsigned frame_sample_count, frame_sample_next;
static void frame_step_store(float seconds) {
    float values[3] = {seconds * 30.0f, seconds, seconds * 60.0f};
    uint64_t bits; uint32_t interval;
    memcpy(&bits, values, 8); memcpy(&interval, values + 2, 4);
    atomic_store_explicit(frame_step_data, bits, memory_order_release);
    atomic_store_explicit(frame_interval_data, interval, memory_order_release);
}
static void tk2_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (frame_step_data && us) frame_step_store((float)(us / 1e6));
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 frame step %s (pin %.3f ms)%s\n", us ? "pinned" : "real time", us / 1000.0,
            frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}
static void tk2_frame_step_update(uint64_t now_ns) {
    if (!frame_step_data || !now_ns) return;
    if (atomic_load_explicit(&pinned_step_us, memory_order_relaxed)) { last_present_ns = now_ns; return; }
    if (!last_present_ns) { last_present_ns = now_ns; return; }
    double dt = (double)(now_ns - last_present_ns) * 1e-9;
    last_present_ns = now_ns;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    if (dt > 1.0 / 15.0) dt = 1.0 / 15.0;
    frame_samples[frame_sample_next++ % 5] = dt;
    if (frame_sample_count < 5) frame_sample_count++;
    double sum = 0;
    for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    frame_step_store((float)(sum / frame_sample_count));
}
/* The producer: x8 is free from its mov #60.0 until the ldrb w8 two instructions later, and nothing between reads s1,
   so s1 = seconds * 60 and s0 = s1 replace 60.0 and 60 / FPS; the selector is kept, as on 1.4.3. The second path: x9 is
   free until its ldrh w9, so s0 = seconds * 30 replaces 60 / FPS * 0.5 (its fmov s1, #0.5 stays: s1 is 0.5 afterwards
   as before). TOTK_REALTIME=0: as shipped (a fixed step per frame). */
static void patch_realtime(Module *m) {
    const char *enabled = getenv("TOTK_REALTIME");
    if (enabled && !strcmp(enabled, "0")) {
        fprintf(stderr, "[totk] Tears of the Kingdom NS2 frame step as shipped (TOTK_REALTIME=0): one fixed step per frame\n");
        return;
    }
    const uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data + 0x4000 != m->size) runtime_fail("Tears of the Kingdom NS2: frame-step data page layout");
    const uintptr_t base = (uintptr_t)m->base;
    const Tk2Word words[] = {
        {0x358438, 0x52a84e08 /* mov w8, #60.0 */, tk2_adrp(8, base + 0x358438, base + data)},
        {0x35843c, 0x1e270101 /* fmov s1, w8 */, 0xbd400901 /* ldr s1, [x8, #8]: seconds * 60 */},
        {0x35845c, 0x1e201820 /* fdiv s0, s1, s0 */, 0x1e204020 /* fmov s0, s1 */},
        {0x358468, 0x1e210808 /* fmul s8, s0, s1: the selector, kept */, 0x1e210808},
        {0x2c1dcd8, 0xbd42a260 /* ldr s0, [x19, #0x2a0] */, tk2_adrp(9, base + 0x2c1dcd8, base + data)},
        {0x2c1dcdc, 0x52a84e08 /* mov w8, #60.0 */, 0xbd400120 /* ldr s0, [x9]: seconds * 30 */},
        {0x2c1dcf0, 0x5e21d800 /* scvtf s0, s0 */, 0xd503201f},
        {0x2c1dcf4, 0x1e201820 /* fdiv s0, s1, s0 */, 0xd503201f},
        {0x2c1dcfc, 0x1e210800 /* fmul s0, s0, s1 */, 0xd503201f},
    };
    tk2_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: frame-step code differs from verified 1.4.3");
    tk2_write(m, words, sizeof words / sizeof *words);
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data);
    frame_interval_data = (_Atomic uint32_t *)(void *)(m->base + data + 8);
    frame_step_store(1.0f / 60.0f);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 real-time frame step: producer and second path at 9 guarded words; "
                    "the game's 0.5 / 1.0 selector kept\n");
}

/* The trampoline check (#61 on 1.4.3, sky-island trampolines): the contact code at main+0x44c510 scales the bounce by
   0.1 when the time object's X+0x28 > 100. X+0x28 = 1 / min(X+0x20 * X+0x44 * X+0x38, 0.999), X+0x38 being
   FrameRateMgr's frame ratio +0x10 (main+0x358874 stores it; 1.4.3's 0x3e5afc): as the frame rate rises the ratio
   shrinks, X+0x28 grows and the check fires with time running normally. The veneer compares X+0x28 * X+0x38 * 2: the
   value the NS2 Edition computes at its own 60 Hz (ratio 0.5: as shipped it steps 1/60 s a frame), at every frame rate,
   as 1.4.3's veneer gives 1.4.3's 30 Hz value. x8 is X here and the mov the veneer replays sets w8 again; s1 is set by
   the fmov it returns to. TOTK_HIGHFPS_FIX=0: as shipped. */
static void patch_bounce(Module *m, uint64_t block) {
    const char *e = getenv("TOTK_HIGHFPS_FIX");
    if (e && !strcmp(e, "0")) return;
    const uint64_t stub = block + TK2_BOUNCE;
    const uint32_t code[TK2_BOUNCE_WORDS] = {
        0xbd402900,   /* ldr s0, [x8, #0x28] */
        0xbd403901,   /* ldr s1, [x8, #0x38]: the frame ratio */
        0x1e210800,   /* fmul s0, s0, s1 */
        0x1e202800,   /* fadd s0, s0, s0: times 2, the 60 Hz ratio being 0.5 */
        0x52a85908,   /* mov w8, #100.0 (0x42c80000), as the original */
        tk2_branch(stub + 20, 0x44c518),
    };
    const Tk2Word words[] = {
        {0x44c510, 0xbd402900 /* ldr s0, [x8, #0x28] */, tk2_branch(0x44c510, stub)},
        {0x44c514, 0x52a85908 /* mov w8, #100.0 */, 0x52a85908},
        {0x44c518, 0x1e270101 /* fmov s1, w8 */, 0x1e270101},
    };
    tk2_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: trampoline check differs from verified 1.4.3");
    tk2_place(m, stub, code, sizeof code, "Tears of the Kingdom NS2: trampoline veneer space in use");
    tk2_write(m, words, sizeof words / sizeof *words);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 high-FPS fix: trampoline check at the game's own 60 Hz scale, veneer main+%#llx\n",
            (unsigned long long)stub);
}

/* The fade counters (#466, #556, #538 on 1.4.3: translucent rocks, stone lanterns and walls above 60 fps): the
   distance/LOD mesh fades (main+0x2a536c, main+0x9f682c) and the actor fades (main+0x73b7b4, main+0x73b840) add
   trunc(2.1 * ratio) to a byte counter each frame (2.1 at main+0x2e020a0). Below a ratio of 1 / 2.1 (above about
   63 fps) that is 0 and a fade stops part way. As on 1.4.3 the increment is at least 1. The mesh sites end their
   function, nothing reads the flags after them; at the actor sites the next flag reader follows the cmp of their cas
   loop, which branches back after the changed word. TOTK_FADE_FIX=0 or TOTK_HIGHFPS_FIX=0: as shipped. */
static void patch_fade(Module *m, uint64_t block) {
    const char *e = getenv("TOTK_HIGHFPS_FIX"), *f = getenv("TOTK_FADE_FIX");
    if ((e && !strcmp(e, "0")) || (f && !strcmp(f, "0"))) return;
    const uint64_t stub = block + TK2_FADE;
    const uint32_t code[TK2_FADE_WORDS] = {
        /* +0: mesh fade 1 */
        0x1e380008,   /* fcvtzs w8, s0 */
        0x7100011f,   /* cmp w8, #0 */
        0x1a9f1508,   /* csinc w8, w8, wzr, ne: at least 1 */
        0x3942792a,   /* ldrb w10, [x9, #0x9e] */
        0x0b080148,   /* add w8, w10, w8 */
        0x39027928,   /* strb w8, [x9, #0x9e] */
        tk2_branch(stub + 24, 0x2a537c),
        /* +28: mesh fade 2 */
        0x1e380008, 0x7100011f, 0x1a9f1508,
        0x0b080128,   /* add w8, w9, w8 */
        tk2_branch(stub + 44, 0x9f6834),
        /* +48: actor fade 1 */
        0x1e38000a,   /* fcvtzs w10, s0 */
        0x7100015f,   /* cmp w10, #0 */
        0x1a9f154a,   /* csinc w10, w10, wzr, ne */
        tk2_branch(stub + 60, 0x73b7b8),
        /* +64: actor fade 2 */
        0x1e38000a, 0x7100015f, 0x1a9f154a,
        tk2_branch(stub + 76, 0x73b844),
    };
    const Tk2Word words[] = {
        {0x2a536c, 0x1e380008 /* fcvtzs w8, s0 */, tk2_branch(0x2a536c, stub)},
        {0x2a5370, 0x3942792a /* ldrb w10, [x9, #0x9e] */, 0xd503201f},
        {0x2a5374, 0x0b080148 /* add w8, w10, w8 */, 0xd503201f},
        {0x2a5378, 0x39027928 /* strb w8, [x9, #0x9e] */, 0xd503201f},
        {0x9f682c, 0x1e380008 /* fcvtzs w8, s0 */, tk2_branch(0x9f682c, stub + 28)},
        {0x9f6830, 0x0b080128 /* add w8, w9, w8 */, 0xd503201f},
        {0x73b7b4, 0x1e38000a /* fcvtzs w10, s0 */, tk2_branch(0x73b7b4, stub + 48)},
        {0x73b840, 0x1e38000a /* fcvtzs w10, s0 */, tk2_branch(0x73b840, stub + 64)},
    };
    tk2_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: fade code differs from verified 1.4.3");
    tk2_place(m, stub, code, sizeof code, "Tears of the Kingdom NS2: fade veneer space in use");
    tk2_write(m, words, sizeof words / sizeof *words);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 high-FPS fix: fade counters at least 1 at 4 sites, veneer main+%#llx\n",
            (unsigned long long)stub);
}

#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"   /* mfx_target_pack: 4K + MetalFX's fixed 5K output */
#include "tk2_canvas.h"   /* the settings panel's resolution (patch_canvas) */
#include "aspect_patch.h"   /* the settings panel's aspect ratio (patch_aspect) */

_Static_assert(TK2_ASPECT + ASPECT_STUB * TK2_ASPECT_SITES <= TK2_ASPECT_VERT, "tk2 veneers: the aspect stubs overlap the Vert+ stubs");
_Static_assert(TK2_ASPECT_VERT + ASPECT_VSTUB * 2 <= TK2_EFFECTS, "tk2 veneers: the Vert+ stubs overlap the effects page's stubs");
_Static_assert(ASPECT_DATA_SLOT >= TK2_PAGE_OWN + 8, "tk2 data page: the aspect ratio's slots overlap the canvas's");

/* The settings panel's aspect ratio (16:9 / 16:10 / 21:9 / 32:9, and 自适应窗口分辨率's window shape), as 1.4.3's
   (game_patches_v143.c: aspect_patch.h at the same four sites). The camera update and the camera setup hand sead's
   perspective projection its ratio (+0xb0, after the inlined setFovy's +0xa0..+0xac) from main+0x6e0748 (ldr s0, [x19,
   #0x140]) and main+0xc3d56c (ldr s0, [x22, #0x68]); two viewports divide their width by their height into it at
   main+0x2085338 and main+0x25fd2ac (fdiv s0, s0, s1). They are 1.4.3's main+0x628c74, 0xb43460, 0x1ff04f4 and 0x253fbb0:
   main has 42 inlined setFovy followed by a ratio store (1.4.3 44), and only these two load it from the camera's +0x140 /
   +0x68 as 1.4.3's two do, with the 28 instructions around them the same; and six divisions stored straight to +0xb0
   (1.4.3 six, in the same order), of which these are the third and fourth, the 15 instructions around each the same as
   1.4.3's (scratchpad aspect/fovy_sites.py, viewport_sites.py, 2026-12-11). The rewriter leaves the four words as they
   are (rewritten/tk2/main.patched.bin). */
static void patch_aspect(Module *m, uint64_t block) {
    static const uint64_t sites[TK2_ASPECT_SITES] = {0x6e0748, 0xc3d56c, 0x2085338, 0x25fd2ac};
    /* each site and, two words on, the store of its value to the projection's ratio (str s0, [x<n>, #0xb0]) */
    static const Tk2Word words[] = {
        {0x6e0748, 0xbd414260, 0}, {0x6e0750, 0xbd00b280, 0}, {0xc3d56c, 0xbd406ac0, 0}, {0xc3d574, 0xbd00b2e0, 0},
        {0x2085338, 0x1e211800, 0}, {0x208533c, 0xbd00b100, 0}, {0x25fd2ac, 0x1e211800, 0}, {0x25fd2b0, 0xbd00b100, 0},
    };
    tk2_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: aspect-ratio code differs from verified 1.4.3");
    /* VR head look widens the game's field of view to the headset's through the Vert+ stubs (runtime_aspect_vr), as 1.4.3 */
    { const char *ctl = getenv("TOTK_VR_CONTROL"), *hl = getenv("TOTK_VR_HEADLOOK"); if (ctl && *ctl && !(hl && !strcmp(hl, "0"))) setenv("TOTK_ASPECT_VERT", "1", 0); }
    aspect_install(m, "Tears of the Kingdom NS2", sites, TK2_ASPECT_SITES, 2, block + TK2_ASPECT, block + TK2_ASPECT_VERT,
                   (m->file_size + 0x3fff) & ~0x3fffULL);
}

/* The settings panel's effects page (effects_patch.h, the same stubs as 1.4.3): model LOD distance, render distance, field
   of view, shadow resolution, depth of field. Each site is 1.4.3's (game_patches_v143.c V143_EFFECTS), found by its shape
   and compared instruction by instruction (2026-12-12, scratchpad tk2feat/shape.py, lodfind.py, live.py):
   - LOD: the function main+0x1f71d64 (1.4.3 0x1ee8424, word for word but for the renderer's fields 0xca4 -> 0xdf4 and
     0xc50 -> 0xda0) and its copies: main has 12 `fadd` followed by `ldr s, [x8, #0xda0]`, as 1.4.3 has 12 followed by
     #0xc50, each adding the depth (s0 / s2) and the table's bias (s1 / s3) as 1.4.3's.
   - Render distance and field of view: the camera update main+0x6e06f0..0x6e0730, 1.4.3's 0x628c1c..0x628c5c word for
     word but for the sinf / cosf calls' targets (PLT main+0x2c987e0 / 0x2c987b0: sinf, cosf; they read s0 only); x8 is
     reloaded at main+0x6e0740 as at 0x628c6c.
   - Shadow resolution: the cascade setup's multiplies main+0x2dabb4 / 0x2dabd4 (1.4.3 0xf5998 / 0xf59b8; the same 33
     words around them, +0x190 / +0x194 base size, +0x3d8 / +0x3f8 stores); s3 is next met at the call to main+0x2db574,
     whose path reaches nn::os::LockMutex before any FP use. The sun's size: main+0x929208 `add w14, w14, #7` (1.4.3
     0x683604 `add w11, w11, #7`), where the table path and the other meet (b.eq main+0x929208), then the same and, mov
     #0xbb0 and stores to +0x3d8 / +0xf4 / +0xf8; s18, s19, w16 and the flags are written before they are read on every
     path from there.
   - Depth of field: the requester main+0x1f4ef40 (1.4.3 0x1ec606c, the same body with ldset for the ldxr / stxr loops)
     and the final blur main+0x1f4f030, whose first word is pacibsp (1.4.3 0x1ec6180 has none): the stub replays it before
     going on, and returns with nothing signed when DOF is off.
   The rewriter leaves every one of these words as it is (rewritten/tk2/main.patched.bin, checked 2026-12-12). */
#include "effects_patch.h"
static const EffectsSites TK2_EFFECTS_SITES = {
    .name = "Tears of the Kingdom NS2",
    .lod = {0x28e16c, 0x28f070, 0x28fc70, 0x291278, 0x2914e4, 0x1f71db4, 0x294d3d8, 0x294ef00, 0x294f92c, 0x29517ec, 0x2951bb8, 0x295c694},
    .lod_next = 0xbd4da000,   /* ldr s<n>, [x0..x31, #0xda0] */
    .far = {0x6e0704, 0xbd413a60}, .fov = {0x6e0710, 0xbd413e60},   /* ldr s0, [x19, #0x138] / [x19, #0x13c] */
    .camera_guards = {{0x6e070c, 0xbd009e80}, {0x6e0714, 0x1e210808}, {0x6e0718, 0xbd00a280}, {0x6e0740, 0x91051268}},
    .shadow = {{0x2dabb4, 0x1e220801}, {0x2dabd4, 0x1e210800}}, .shadow_next = {{0x2dabb8, 0x1e380029}, {0x2dabd8, 0x1e38000a}},
    .shadow_by_k = {0x1e230821, 0x1e230800},   /* fmul s1, s1, s3 / fmul s0, s0, s3 */
    .sun = {0x929208, 0x11001dce}, .sun_next = {0x92920c, 0x121d71d3}, .sun_scratch = 16,   /* add w14, w14, #7; and w19, w14, #~7 */
    .dof = {{0x1f4ef40, 0xb9400808}, {0x1f4f030, 0xd503237f}}, .dof_next = {{0x1f4ef44, 0x7100007f}, {0x1f4f034, 0xa9ba7bfd}},
};
_Static_assert(TK2_EFFECTS + EFFECTS_STUB_BYTES <= TK2_PROMPT, "tk2 veneers: the effects page's stubs overlap the prompts' veneer");
_Static_assert(TK2_PROMPT % 16 == 0 && TK2_PROMPT + 16 <= TK2_VENEERS, "tk2 veneers: the prompts' veneer runs past the block");

/* The button prompts (1.4.3's prompt_cache_v143.h): the font cache's flush main+0xcd9e80 is 1.4.3's main+0xcd8810 with a
   pacibsp in front, its prologue and constants the same and every cache and glyph offset it reads read as often (+0x28,
   +0x2c, +0x80, +0x1880, +0x1e98, +0x1ea0; glyph +0x30, +0x40..+0x46). Its only two calls are 1.4.3's: main+0xce8ee0 after
   the glyph loop (1.4.3 main+0xc624e8) and main+0xcd9e64 behind ldr x0, [x0, #0xd8] (main+0xcd87fc); its pool map is
   the veneer main+0x11024a4 it calls itself at main+0xcda39c with the cache's +0x1e98 (1.4.3 main+0x10b6344 at
   main+0xcd8d0c). The rewriter leaves both calls as they are (rewritten/tk2/main.patched.bin, checked 2026-12-12). The HUD
   masks are 1.4.3's eight, byte for byte (scripts/prepare_prompt_hud.py on the Edition's RomFS). */
#include "prompt_cache.h"
static const PromptCacheSites TK2_PROMPT_SITES = {
    .name = "Tears of the Kingdom NS2", .calls = {0xce8ee0, 0xcd9e64}, .original = 0xcd9e80, .map = 0x11024a4,
};
_Static_assert(DOF_DATA_SLOT + 4 <= 0x4000 && LOD_DATA_SLOT >= ASPECT_ATANF_SLOT + 8, "tk2 data page: the effects page's slots overlap");

/* The third-person camera distance and the VR head look (zeldaVR), 1.4.3's hook (totk_vr_headlook.h) at this program's
   sites (2026-12-13, scratchpad match/: dis.py, callers.py, live.py, adrp_refs.py, the vtables compared entry by entry):
   - the camera update main+0x6e05c0..0x6e0660 is 1.4.3's 0x628900..0x6289a0 instruction for instruction (the view
     matrix's rows stored to the camera's +8..+0x38), but the camera is in x8, not x20, and the next instruction (the
     hook's site, main+0x6e0664) is ldr x9, [x19, #0x20], not ldr x8: so tk2_cam_entry puts the camera where the shared
     hook takes it (x20: written at main+0x6e066c before any read on every path from here, as x16, x17 and the flags,
     which the shared hook uses) and tk2_cam_back puts it back into x8 (read after the site: main+0x6e09b0, 0x6e0f1c ...)
     and runs the replaced load;
   - the view-set setter main+0x2b8d7c (1.4.3 0xb33e8, the same 0x480-byte views, its first word pacibsp: the veneer
     replays it, so its retab authenticates what it signed) and its view-0 call main+0x2b84b8 (1.4.3 0xbea74: the 4th
     of both programs' 13 calls to it, the same arguments);
   - VR only: the setter's mov x2, x3 (main+0x2b8dd0), PerspectiveProjection's calculator main+0x28b268c and vtable
     main+0x3a47428 (its 14 entries 1.4.3's, word for word at each target), the controller -> holder -> camera /
     projection loads (main+0x6e0394 .. 0x6e06f8; the camera into x8 at +0x6e03a4), the scene manager main+0x3c18958
     (1.4.3 0x3acda18: three of its loads compared). First person: the player's position from world_survey.c (the bow
     trigger's Player, his position at 1.4.3's +0x2b4). */
uint64_t tk2_cam_resume;
extern void tk2_cam_entry(void), tk2_cam_back(void);
__asm__(".text\n.p2align 4\n.globl _tk2_cam_entry\n_tk2_cam_entry:\n"
        "  mov x20, x8\n  b _vr_cam_owner_hook\n"
        ".globl _tk2_cam_back\n_tk2_cam_back:\n"
        "  mov x8, x20\n  ldr x9, [x19, #0x20]\n"
        "  adrp x16, _tk2_cam_resume@PAGE\n  ldr x16, [x16, _tk2_cam_resume@PAGEOFF]\n  br x16\n");
#include "totk_vr_headlook.h"
static const TotkVrSites TK2_VR = {
    .name = "Tears of the Kingdom NS2", .site = 0x6e0664, .site_word = 0xf9401269 /* ldr x9, [x19, #0x20] */,
    .call = 0x2b84b8, .callee = 0x2b8d7c, .callee_entry = 0xd503237f /* pacibsp */,
    .entry = tk2_cam_entry, .back = (void *)tk2_cam_back, .resume = &tk2_cam_resume,
    .arg = 0x2b8dd0, .calc = 0x28b268c, .vtable = 0x3a47428, .vtable_type = 0x2cf840,
    .owners = {{0x6e0394, 0xf9400e68}, {0x6e03a4, 0xf9400508}, {0x6e06e8, 0xf9400e68}, {0x6e06f8, 0xf9400914}},
    .scene_mgr = 0x3c18958, .first_person = 1,
};

static void tk2_patches(Module *m) {
    patch_realtime(m);
    const uint64_t block = tk2_veneer_block(m);
    patch_bounce(m, block);
    patch_fade(m, block);
    patch_canvas(m, block);
    patch_aspect(m, block);
    /* after patch_aspect: Vert+ may hold the FOV load */
    effects_install(m, &TK2_EFFECTS_SITES, block + TK2_EFFECTS, block + TK2_PROMPT, (m->file_size + 0x3fff) & ~0x3fffULL);
    prompt_cache_hook(m, &TK2_PROMPT_SITES, block + TK2_PROMPT, block + TK2_VENEERS);
    /* last: its two veneers take the tail's top 64 bytes and check they are free */
    totk_vr_bind(m, &TK2_VR);
    vr_headlook_install(m, &TK2_VR);
}
