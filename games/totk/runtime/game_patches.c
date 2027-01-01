#include "game_patches.h"
#define ASPECT_AUTO_MAC 1
#include "aspect_patch.h"
#include "game_version.h"
#include "pchtxt.h"
#include "world_survey.h"
#include "physics_steps.h"
#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"   /* mfx_target_pack: 4K + MetalFX's fixed 5K output */
#include <TargetConditionals.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdatomic.h>
#include <unistd.h>
#include <math.h>

/* 60 FPS.
   TOTK's adaptive present-interval controller (main+0x8f6bec, called once per frame from main+0x8f68b4) turns the main
   thread's measured frame work time (system object +0x118, written at main+0x8f6a44 just before the present) into a
   number of 60 Hz ticks, clamps it to the controller's [minimum, maximum] interval and hands the result both to
   nvnWindowSetPresentInterval and to the variable-frame-rate step (main+0x7a83e4: ratio = interval * 0.5, frame time =
   interval / 60). Shipping code uses a minimum of 2 (30 fps), so game speed follows whatever interval is chosen.
   The patch lowers the minimum to 1 (60 fps). The controller still raises the interval to 2 or 3 when a frame's work
   does not fit, with its own hysteresis, so slow scenes fall back to 30 or 20 fps at correct speed.
   Two further sites make the lowering robust: the controller now tries a lower interval when the measured work fits
   it (instead of waiting for a stored candidate that shipping code initialises to the old minimum), and the lowered
   result is floored at 1 so an interval of 0 can never reach the window or the frame-rate step.
   TOTK_FPS60=0 leaves the shipping controller untouched. */
typedef struct { uint64_t offset; uint32_t original, replacement; const char *what; } GamePatch;

static const GamePatch fps60_sites[] = {
    {GAME_ADDR(0x8f6c60), 0x6b08015f, 0x7100055f, "clamp: cmp w10, #1 (was cmp w10, w8 = minimum)"},
    {GAME_ADDR(0x8f6c64), 0x1a89b10a, 0x1a9fa52a, "clamp: csinc w10, w9, wzr, ge (desired = max(desired, 1))"},
    {GAME_ADDR(0x8f6c88), 0xb9401a8a, 0xd503201f, "lower trigger: nop the stored-candidate load (try lower when desired < current)"},
    {GAME_ADDR(0x8f6d18), 0x6b08015f, 0x7100055f, "raise path: cmp w10, #1"},
    {GAME_ADDR(0x8f6d28), 0x1a88c1ac, 0x1a9fc5ac, "raise path: csinc w12, w13, wzr, gt (next lower candidate floors at 1)"},
    {GAME_ADDR(0x8f6d7c), 0xb9400288, 0x52800028, "lower path: mov w8, #1 (minimum interval 1)"},
    {GAME_ADDR(0x8f6d98), 0x2a0a03f5, 0x1a9fa555, "lower path: csinc w21, w10, wzr, ge (result never below 1)"},
};

static int fps60_enabled(void) {
    const char *e = getenv("TOTK_FPS60");
    return !(e && !strcmp(e, "0"));
}

/* One atomic 64-bit value holds ratio (low float) and frame seconds (high
   float). The guest reads the two lanes independently; both always remain
   finite and in range, including if an update falls between the reads. */
static _Atomic uint64_t *frame_step_data;
static uint64_t last_present_ns;
static double frame_samples[5];
static unsigned frame_sample_count, frame_sample_next;

static int realtime_enabled(void) {
    const char *e = getenv("TOTK_REALTIME");
    return !(e && !strcmp(e, "0"));
}

static uint64_t frame_step_bits(float seconds) {
    float ratio = seconds * 30.0f;
    uint32_t lo, hi;
    memcpy(&lo, &ratio, 4);
    memcpy(&hi, &seconds, 4);
    return (uint64_t)lo | ((uint64_t)hi << 32);
}

/* Diagnostics (TOTK_INPUT_FILE "framestep <ms>"): pin the frame step to a fixed length, 0 back to real time. 2026-10-17
   this showed the game over "retry" waiting on a step of at least one 30 fps frame. */
static _Atomic uint32_t pinned_step_us;
void runtime_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (frame_step_data && us) atomic_store_explicit(frame_step_data, frame_step_bits((float)(us / 1e6)), memory_order_release);
    if (!us) fprintf(stderr, "[totk] frame step back to real time\n");
    else fprintf(stderr, "[totk] frame step pinned at %.3f ms (ratio %.3f, diagnostics)%s\n", us / 1000.0, us / 1e6 * 30.0,
                 frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}
void runtime_frame_step_update(uint64_t now_ns) {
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
    atomic_store_explicit(frame_step_data, frame_step_bits((float)(sum / frame_sample_count)), memory_order_release);
}

static uint32_t adrp_reg(unsigned rd, uint64_t site, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(site >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("real-time frame-step data outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3u) << 29) | ((imm >> 2) << 5) | (rd & 31u);
}
static uint32_t adrp_x9(uint64_t site, uint64_t target) { return adrp_reg(9, site, target); }
static uint32_t branch_to(uint64_t site, uint64_t target) {   /* b <target>, both offsets in main */
    int64_t delta = (int64_t)target - (int64_t)site;
    if ((delta & 3) || delta < -(1 << 27) || delta >= (1 << 27)) runtime_fail("patch branch outside range");
    return 0x14000000u | ((uint32_t)(delta >> 2) & 0x3ffffffu);
}

/* iOS cannot write code pages at run time: tools/export (TOTK_EXPORT_IOS, runtime/loader.c) runs these same patches on the
   Mac and the patched text is embedded in the app. On the device the loader only checks that the patched words are there. */
#if TARGET_OS_IPHONE
#define CODE_PATCHED_AT_BUILD 1
#else
#define CODE_PATCHED_AT_BUILD 0
#endif

static void put_word(Module *m, uint64_t off, uint32_t word, const char *what) {
    if (!CODE_PATCHED_AT_BUILD) { memcpy(m->base + off, &word, 4); return; }
    uint32_t have;
    memcpy(&have, m->base + off, 4);
    if (have != word) {
        fprintf(stderr, "[totk] %s main+%#llx: embedded %08x, expected patched %08x\n", what, (unsigned long long)off, have, word);
        runtime_fail("embedded main text was not patched at build time (ios/tools/build_embed.sh)");
    }
}

/* Hair and cloth (PR #79 for 1.4.3, game_patches_v143.c patch_secondary_animation): the actor animation update builds a
   second clock {seconds = factor / 30, ratio = factor} every rendered frame, so above 30 FPS hair and cloth swing too fast
   (4x at 120 FPS). The ordinary animation clock already follows the real-time step. The older compiler inlines the update
   in three places and calls the shared update (1.2.1 main+0x89822c) from one more; its other caller already passes
   measured time and is left alone. Each inline place gets two veneers: at the fmul, seconds = measured seconds * factor;
   at the store of the factor into the clock's ratio slot, ratio = measured 30 Hz ratio * factor (the ratio is stored
   before the fmul in some places and after it in others). The call gets PR #79's veneer: s2 / s3 *= measured ratio.
   The veneers read the real-time page (ratio at +0, seconds at +4) and save the registers they use on the stack.
   Text padding +160 (after the bounce veneer). TOTK_CLOTH_REALTIME=0 keeps the original clock (Mac). */
/* One inline place: fmul s<r>, s<f>, s<r> (s<r> = 1/30, s<f> = the time factor) at fmul; the factor goes into the ratio
   slot at store, str s<f>, [sp, #off] or (pair) stp s<r>, s<f>, [x29, #off]. */
typedef struct { uint64_t fmul, store; unsigned r, f; int off; int pair; } ClothInline;
#if defined(TOTK_GAME_V121)
static const ClothInline cloth_inline[3] = {{0x82192c, 0x821928, 0, 8, 0x124, 0}, {0x822a64, 0x822a40, 0, 8, 0x124, 0},
                                            {0x83182c, 0x831830, 1, 0, 0x134, 0}};
static const uint64_t cloth_call = 0x8222f0, cloth_update = 0x89822c;
#else
static const ClothInline cloth_inline[3] = {{0x7b5988, 0x7b598c, 0, 8, -0x40, 1}, {0x7b6b28, 0x7b6b2c, 0, 8, -0x40, 1},
                                            {0x7f5ec4, 0x7f5ed0, 1, 0, 0x114, 0}};
static const uint64_t cloth_call = 0x7b6358, cloth_update = 0x82c224;
#endif
static uint32_t stp_x29(unsigned rt, unsigned rt2, int off) { return 0x2d000000u | ((uint32_t)(off / 4) & 0x7f) << 15 | rt2 << 10 | 29u << 5 | rt; }
static uint32_t str_sp(unsigned rt, unsigned off) { return 0xbd000000u | (off / 4) << 10 | 31u << 5 | rt; }
static uint64_t cloth_put(Module *m, uint64_t at, const uint32_t *code, unsigned n) {
    if (!CODE_PATCHED_AT_BUILD) for (unsigned i = 0; i < 4 * n; i++) if (m->base[at + i]) runtime_fail("cloth veneer padding not empty");
    for (unsigned i = 0; i < n; i++) put_word(m, at + 4 * i, code[i], "cloth/hair clock veneer");
    return at + 4 * n;
}
static void cloth_site(Module *m, uint64_t site, uint32_t original, uint32_t replacement) {
    if (!CODE_PATCHED_AT_BUILD) {
        uint32_t w; memcpy(&w, m->base + site, 4);
        if (w != original) {
            fprintf(stderr, "[totk] cloth/hair clock main+%#llx: found %08x expected %08x\n", (unsigned long long)site, w, original);
            runtime_fail("cloth/hair clock: original instruction mismatch");
        }
    }
    put_word(m, site, replacement, "cloth/hair clock");
}
static void patch_cloth_clock(Module *m, uint64_t data_off) {
    const char *e = getenv("TOTK_CLOTH_REALTIME");
    if (!CODE_PATCHED_AT_BUILD && e && !strcmp(e, "0")) return;
    const uint64_t base = ((m->text_end + 15) & ~15ULL) + 160, end = (m->text_end + 0xfff) & ~0xfffULL;
    const uintptr_t mb = (uintptr_t)m->base;
    uint64_t at = base;
    for (unsigned k = 0; k < 3; k++) {
        const ClothInline *c = &cloth_inline[k];
        const unsigned r = c->r, f = c->f;
        /* seconds: s<r> = measured seconds * s<f> */
        const uint32_t sec[6] = {0xf81f0fe9,                            /* str x9, [sp, #-16]! */
                                 adrp_reg(9, mb + at + 4, mb + data_off),
                                 0xbd400520u | r,                       /* ldr s<r>, [x9, #4] */
                                 0x1e200800u | r << 16 | f << 5 | r,    /* fmul s<r>, s<f>, s<r> */
                                 0xf84107e9,                            /* ldr x9, [sp], #16 */
                                 branch_to(at + 20, c->fmul + 4)};
        cloth_site(m, c->fmul, 0x1e200800u | r << 16 | f << 5 | r, branch_to(c->fmul, at));
        at = cloth_put(m, at, sec, 6);
        /* ratio: measured 30 Hz ratio * s<f> into the slot (s31 and x9 saved; sp moves by 32 for sp-relative slots) */
        const uint32_t original = c->pair ? stp_x29(r, f, c->off) : str_sp(f, (unsigned)c->off);
        const uint32_t store = c->pair ? stp_x29(r, 31, c->off) : str_sp(31, (unsigned)c->off + 32);
        const uint32_t rat[11] = {0xd10083ff,                           /* sub sp, sp, #32 */
                                  0xf90003e9,                           /* str x9, [sp] */
                                  0x3d8007ff,                           /* str q31, [sp, #16] */
                                  adrp_reg(9, mb + at + 12, mb + data_off),
                                  0xbd40013f,                           /* ldr s31, [x9] */
                                  0x1e3f0800u | f << 5 | 31u,           /* fmul s31, s<f>, s31 */
                                  store,
                                  0x3dc007ff,                           /* ldr q31, [sp, #16] */
                                  0xf94003e9,                           /* ldr x9, [sp] */
                                  0x910083ff,                           /* add sp, sp, #32 */
                                  branch_to(at + 40, c->store + 4)};
        cloth_site(m, c->store, original, branch_to(c->store, at));
        at = cloth_put(m, at, rat, 11);
    }
    /* the call: s2 = factor / 30, s3 = factor; x8 and s4 are caller-saved and not arguments of the update */
    const uint32_t call[5] = {adrp_reg(8, mb + at, mb + data_off), 0xbd400104 /* ldr s4, [x8] */,
                              0x1e240842 /* fmul s2, s2, s4 */, 0x1e240863 /* fmul s3, s3, s4 */, branch_to(at + 16, cloth_update)};
    cloth_site(m, cloth_call, branch_to(cloth_call, cloth_update) | 0x80000000u, branch_to(cloth_call, at) | 0x80000000u);
    at = cloth_put(m, at, call, 5);
    if (at > end) runtime_fail("cloth/hair clock veneers reach read-only data");
    fprintf(stderr, "[totk] %s cloth/hair clock: real-time seconds and ratio at 3 inline places and 1 call, veneers +%#llx..+%#llx\n",
            TOTK_GAME_VERSION, (unsigned long long)base, (unsigned long long)at);
}

static void patch_realtime(Module *m) {
    /* The loader reserved a writable page immediately after main's image.
       No game allocation or rewritten-code veneer can overlap this page. */
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || data_off & 0xfff) runtime_fail("real-time frame-step page layout");
    static const struct { uint64_t off; uint32_t original; } sites[] = {
        {GAME_ADDR(0x7a83f4),0x1e220020}, {GAME_ADDR(0x7a83f8),0x52a84e08}, {GAME_ADDR(0x7a83fc),0x1e270101},
        {GAME_ADDR(0x7a8400),0x1e2c1002}, {GAME_ADDR(0x7a840c),0x1e211801}, {GAME_ADDR(0x7a8410),0x1e220800},
        {GAME_ADDR(0x8f68b8),0xbd425e60}, {GAME_ADDR(0x8f68bc),0x1e2c1001},
        {GAME_ADDR(0x8f68cc),0x5e21d800}, {GAME_ADDR(0x8f68d0),0x1e210800}
    };
    for (size_t i = 0; i < sizeof sites / sizeof *sites; i++) {
        uint32_t word = 0;
        if (sites[i].off + 4 > m->text_end) runtime_fail("real-time frame-step site outside main text");
        memcpy(&word, m->base + sites[i].off, 4);
        if (CODE_PATCHED_AT_BUILD) break;   /* checked against the patched words below */
        if (word != sites[i].original) {
            fprintf(stderr,"[totk] real-time frame-step main+%#llx: found %08x expected %08x\n",
                    (unsigned long long)sites[i].off, word, sites[i].original);
            runtime_fail("real-time frame-step requires matching game-version original instructions");
        }
    }
    const uint32_t nop = 0xd503201f;
    uint32_t repl[] = {
        adrp_x9((uintptr_t)m->base + GAME_ADDR(0x7a83f4), (uintptr_t)m->base + data_off),
        0xbd400120, /* ldr s0, [x9]       : ratio = dt * 30 */
        0xbd400521, /* ldr s1, [x9, #4]   : dt in seconds  */
        nop, nop, nop,
        adrp_x9((uintptr_t)m->base + GAME_ADDR(0x8f68b8), (uintptr_t)m->base + data_off),
        0xbd400120, /* global ratio, same shared value */
        nop, nop
    };
    for (size_t i = 0; i < sizeof sites / sizeof *sites; i++)
        put_word(m, sites[i].off, repl[i], "real-time frame step");
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data_off);
    atomic_store(frame_step_data, frame_step_bits(1.0f / 60.0f));
    patch_cloth_clock(m, data_off);
    fprintf(stderr,"[totk] real-time frame step: %zu verified instructions; initial 16.67 ms, sampled at each present\n",
            sizeof sites / sizeof *sites);
}

/* Render resolution (TOTK_RENDER_RES=<w>x<h>, e.g. 960x540).
   main+0xc63064 reads the scene render size {w, h} from the game's parameter tree (main+0xc6325c: handheld 1280x720,
   docked 1600x900), converts it to floats and stores it in the renderer at +0xcc4 / +0xcc8; every scene render target
   is sized from there (traced with TOTK_SIZE_CHAIN: the per-frame render-target requests at main+0xa2818c take their
   size from this view). The community 1008p / 1080p exefs patches change the same place. Here the size comes from the
   loader's data page after main (the real-time frame-step page, +16): three instructions,
     main+0xc630bc  scvtf s0, s8              -> adrp x9, <page>
     main+0xc630c4  str s0, [x19, #0xcc4]     -> ldp s0, s1, [x9, #16]
     main+0xc630c8  scvtf s1, s9              -> str s0, [x19, #0xcc4]
   and the store of s1 at main+0xc630d8 stays. The size read from the parameter is then not used. The host writes the
   page at load, so on the phone (code patched at build) the size is still chosen at run time: TOTK_RENDER_RES, or the
   game's handheld 1280x720 when unset / 0 (the phone always reports handheld mode). The game's final passes scale the
   scene to its output (1280x720 handheld). On the Mac the size is absolute (the game's own entry is a fixed 1600x900,
   there is no canvas factor like 1.4.3's), and unset TOTK_RENDER_RES keeps the scene at the canvas size, written again
   whenever the settings panel changes the canvas (output_size_set). */
static const GamePatch render_res_sites[3] = {
    {GAME_ADDR(0xc630bc), 0x5e21d900, 0, "scvtf s0, s8 -> adrp x9, <data page>"},
    {GAME_ADDR(0xc630c4), 0xbd0cc660, 0x2d420520, "str s0, [x19, #0xcc4] -> ldp s0, s1, [x9, #16]"},
    {GAME_ADDR(0xc630c8), 0x5e21d921, 0xbd0cc660, "scvtf s1, s9 -> str s0, [x19, #0xcc4]"},
};
static int render_canvas;   /* auto: the scene follows the canvas (Mac) */
/* The HeapDef overlay for this canvas (and scene, scene: "<canvas>-scene-<canvas>") that runtime/romfs.c mounts. */
__attribute__((unused)) static int overlay_present(unsigned w, unsigned h, int scene) {
    const char *dir = getenv("TOTK_ROMFS_PATCHES_OUT"); char path[4096];
    if (scene) snprintf(path, sizeof path, "%s/%ux%u-scene-%ux%u/manifest.tsv", dir ? dir : "extracted/" TOTK_GAME_DIR "/romfs-patches-out", w, h, w, h);
    else snprintf(path, sizeof path, "%s/%ux%u/manifest.tsv", dir ? dir : "extracted/" TOTK_GAME_DIR "/romfs-patches-out", w, h);
    return access(path, R_OK) == 0;
}
/* The scene follows the canvas (after PR #1467) only where it was made for: 1.2.1 on the Mac, TOTK_RENDER_RES unset,
   and an app that carries the scene overlays (build_app.py makes them for 1.2.1 and 1.4.3). 1.0.0 shares this
   file but gets none, and an app from before (only update_runtime.py since) has none: both keep the game's own 1600x900
   scene and the plain overlays, as before, instead of stopping at a missing overlay (runtime/romfs.c). */
static int scene_follows_canvas(void) {
#if TARGET_OS_OSX && defined(TOTK_GAME_V121)
    static int decided, on;
    if (!decided) {
        const char *e = getenv("TOTK_RENDER_RES");
        on = !getenv("TOTK_EXPORT_IOS") && (!e || !*e) && overlay_present(1920, 1080, 1);
        if (!on && !getenv("TOTK_EXPORT_IOS") && (!e || !*e))
            fprintf(stderr, "[totk] scene at the game's own 1600x900: this app has no scene overlays (build it again with build_app.py for the scene at the canvas size)\n");
        decided = 1;
    }
    return on;
#else
    return 0;
#endif
}
static uint8_t *render_page;   /* the data page, so the scene size can follow the canvas (output_size_set) */
static int output_full_at_start = 1;   /* TOTK_OUTPUT_RES explicit: the game starts at the full canvas, else at 1080p */
static int render_res(unsigned *w, unsigned *h) {
    const char *e = getenv("TOTK_RENDER_RES");
    if (e && !strcmp(e, "0")) return 0;
    if (!e || !*e) {
        if (!scene_follows_canvas()) return 0;
        render_canvas = 1;
        unsigned ow = 1920, oh = 1080;   /* the largest canvas: the scene it must hold, for the heaps */
        runtime_output_res(&ow, &oh);
        *w = ow; *h = oh;
        return 1;
    }
    if (sscanf(e, "%ux%u", w, h) != 2 || *w < 64 || *h < 64 || *w > 4096 || *h > 4096) runtime_fail("TOTK_RENDER_RES must be <width>x<height>");
    return 1;
}
static void patch_render_res(Module *m) {
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    unsigned w = 1280, h = 720; int set = render_res(&w, &h);
    if (!CODE_PATCHED_AT_BUILD && !set) return;   /* the game's own size unless asked */
    if (render_canvas) {   /* the scene starts at the canvas the game starts at (1080p unless TOTK_OUTPUT_RES starts full) */
        unsigned ow = 1920, oh = 1080;
        if (runtime_output_res(&ow, &oh) && output_full_at_start) { w = ow; h = oh; }
        else { w = 1920; h = 1080; }
    }
    uint32_t want[3] = {adrp_x9((uintptr_t)m->base + render_res_sites[0].offset, (uintptr_t)m->base + data_off),
                        render_res_sites[1].replacement, render_res_sites[2].replacement};
    if (CODE_PATCHED_AT_BUILD) {
        uint32_t have; memcpy(&have, m->base + render_res_sites[0].offset, 4);
        if (have == render_res_sites[0].original) { fprintf(stderr, "[totk] render resolution: the game's own (not patched at build)\n"); return; }
        for (int i = 0; i < 3; i++) put_word(m, render_res_sites[i].offset, want[i], "render resolution");   /* checks */
    } else {
        for (int i = 0; i < 3; i++) {
            uint32_t word; memcpy(&word, m->base + render_res_sites[i].offset, 4);
            if (word != render_res_sites[i].original) {
                fprintf(stderr, "[totk] render resolution patch main+%#llx: found %08x, expected %08x (%s)\n",
                        (unsigned long long)render_res_sites[i].offset, word, render_res_sites[i].original, render_res_sites[i].what);
                runtime_fail("render resolution patch: main does not match the selected game version");
            }
        }
        for (int i = 0; i < 3; i++) memcpy(m->base + render_res_sites[i].offset, &want[i], 4);
    }
    float v[2] = {(float)w, (float)h};
    memcpy(m->base + data_off + 16, v, sizeof v);
    render_page = m->base + data_off;   /* output_size_set keeps the scene at the canvas when the panel switches */
    fprintf(stderr, "[totk] render resolution patch: scene render size %ux%u (3 instructions at main+0xc630bc, value on the data page)%s\n",
            w, h, render_canvas ? ", follows the canvas" : "");
}

/* Output resolution ("true 2K", 2026-10-17; key 3 switches it while playing). Two sizes are 1920x1080 in the game:
   1. The swapchain. nnMain writes the framework's display size as a constant before creating the graphics framework
      ("NvInitializeGraphics"); the framework's system object keeps it at +0x9c / +0xa0 and creates the swapchain from it
      (main+0xe9d8c0). It is made the largest output size (2560x1440), fixed for the run:
        main+0xe996ac  mov  x8, #0x780            (1920)   -> mov  x8, #w
        main+0xe996b0  movk x8, #0x438, lsl #32   (1080)   -> movk x8, #h, lsl #32
   2. The output size of the graphics parameters (docked and handheld entries, with inheritance: +0x38 of the entry, getter
      main+0xc632b0; +0x30 is the scene render size, 1600x900 docked). main+0xc63064 reads it for the current mode and gives it
      to the window crop and to the renderer's display slot 0 (main+0xc631e0 -> main+0xc6322c, renderer +0x388); the canvas the
      game composes the frame in is that slot times the display scale (main+0x93b9c4, scale 1.0), and the final copy to the
      swapchain draws that size. It is read from the loader's data page instead (+32, {w, h}), and the renderer the routine
      works on is stored next to it (+40) so the host can ask for a new layout (the getter has no side effects):
        main+0xc630a4  mov  x0, x20               -> adrp x21, <data page>
        main+0xc630a8  bl   main+0xc632b0         -> str  x19, [x21, #40]   (x19 = the renderer)
        main+0xc630ac  ldr  x21, [x0]             -> ldr  x21, [x21, #32]   (the output size)
   Switching while playing (the settings panel, output_size_set): main+0x1185358 (called from main+0x1185310, an event handler
   the renderer registers by name hash at main+0xec86c8; also main+0xc5fd00) re-runs main+0xc63064 when the operation mode
   changed or bit 0x200 of the renderer's +0xca4 is set, then clears the bit and flags the displays for rebuilding (+0xca0
   bit 0) -- the path a Switch takes when it is docked or undocked. The host writes the other size to the data page, sets
   that bit and posts the "operation mode changed" notification (oe message 30; the mode itself stays docked) so that the
   handler runs; the game lays out its crop, canvas and UI again at the new size. At 1920x1080 the picture fills the
   swapchain's top-left (the crop says so) and the present scales it to the window (MetalFX when the window is bigger: the
   2K output). The scene follows the canvas (patch_render_res: a 1080p canvas renders a 1080p scene, 2K a 2K scene, 4K a
   4K scene; TOTK_RENDER_RES=0 keeps the game's own 1600x900); its final upscale (MetalFX on the Mac, shader a3a570eb)
   writes the canvas.
   TOTK_OUTPUT_RES: auto (the Mac default) = the largest swapchain whose heap overlay the app carries (2K, or 4K when the app carries the
   4K heap overlay) and heaps so that the settings panel can switch at any time, starting at
   1920x1080 (the user's choice, 2026-10-17: "default 1080p"; needs the HeapDef overlay built by make romfs-patches; without
   it the game's own 1920x1080, no switching); <w>x<h> = that largest size, starting there (TOTK_OUTPUT_RES=2560x1440 starts
   in true 2K); 0 = the game's own 1920x1080, no switching. iOS and the iOS export (TOTK_EXPORT_IOS) keep the game's own size. Decided once;
   every caller sees the same answer. Mac only. */
static int output_res_auto(unsigned *w, unsigned *h) {
#if TARGET_OS_OSX
    if (getenv("TOTK_EXPORT_IOS")) return 0;
    /* The largest canvas whose heap overlay the app carries, as <canvas>-scene-<canvas>: the scene follows the canvas
       (patch_render_res), and that overlay is what runtime/romfs.c mounts for it. The plain <canvas> overlays stay for
       TOTK_RENDER_RES=0. */
    /* with the scene at the canvas (scene_follows_canvas) the canvas's <canvas>-scene-<canvas> overlay, else its plain one */
    int scene = scene_follows_canvas();
    static const unsigned sizes[][2] = {{3840, 2160}, {2560, 1440}};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        if (!overlay_present(sizes[i][0], sizes[i][1], scene)) continue;
        *w = sizes[i][0]; *h = sizes[i][1]; output_full_at_start = 0;
        fprintf(stderr, "[totk] bigger output (TOTK_OUTPUT_RES=auto): a %ux%u swapchain, starts at 1920x1080 (the default); the settings panel switches\n", *w, *h);
        return 1;
    }
    fprintf(stderr, "[totk] bigger output (TOTK_OUTPUT_RES=auto): off, no %s overlay for 2560x1440 (make romfs-patches)\n", scene ? "scene" : "output");
    return 0;
#else
    (void)w; (void)h; return 0;
#endif
}
static int output_res(unsigned *w, unsigned *h) {
    static int decided, on; static unsigned cw, ch;
    if (!decided) {
        const char *e = getenv("TOTK_OUTPUT_RES");
        /* iOS shows 720p only (the user, 2026-10-18), auto or not; the iOS export (TOTK_EXPORT_IOS) makes the phone's
           embedded code on the Mac, so it follows the same rule. */
        if (TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS")) {
            on = 0;
            if (e && *e && strcmp(e, "0") && strcmp(e, "auto")) fprintf(stderr, "[totk] TOTK_OUTPUT_RES=%s ignored: iOS shows 720p only\n", e);
        } else if (e && !strcmp(e, "0")) on = 0;
        else if (!e || !*e || !strcmp(e, "auto")) on = output_res_auto(&cw, &ch);
        else if (sscanf(e, "%ux%u", &cw, &ch) != 2 || cw < 640 || ch < 360 || cw > 7680 || ch > 4320) runtime_fail("TOTK_OUTPUT_RES must be <width>x<height> (640x360 .. 7680x4320), auto or 0");
        else on = 1;
        decided = 1;
    }
    if (on) { *w = cw; *h = ch; }
    return on;
}
int runtime_output_res(unsigned *w, unsigned *h) { return !CODE_PATCHED_AT_BUILD && output_res(w, h); }
/* The scene render size the heaps must hold (the overlay name's -scene-<sw>x<sh>, runtime/romfs.c): on the Mac 1.2.1
   keeps it at the canvas, like 1.4.3 does (game_patches_v143.c). iOS keeps the game's own heaps. */
int runtime_render_res(unsigned *w, unsigned *h) { return !getenv("TOTK_EXPORT_IOS") && render_res(w, h); }
/* The canvas-sized render targets come from agl::utl::DynamicTextureAllocator (initialised once, main+0x8e1a98): a single
   heap of the HeapDef size "DynamicTextureAllocatorMem" (113664 KiB), carved from the "Graphics" heap (201728 KiB, the heap
   of gsys::SystemTask), with no parent to grow from. At 2560x1440 the title runs out of it (the allocator main+0x798934
   then dereferences the null block, main+0x799390). The HeapDef overlay for the output and scene sizes
   (scripts/make_output_res_overlay.py, loaded by runtime/romfs.c) scales DynamicTextureAllocatorMem with those pixels
   (the scene with a 1.6 margin, the formula and its measurement from game_patches_v143.c), rounded up to whole MiB, and
   grows Graphics by the same amount; the application pool grows by it too (rounded up to 2 MiB), so no other heap shrinks. */
uint64_t runtime_output_res_extra_bytes(void) {
    unsigned w, h, sw, sh;
    double grow = 0;
    if (runtime_output_res(&w, &h) && (double)w * h > 1920.0 * 1080.0) grow += (double)w * h / (1920.0 * 1080.0) - 1;
    int scene = runtime_render_res(&sw, &sh) && (double)sw * sh > 1600.0 * 900.0;
    if (scene) grow += (double)sw * sh / (1600.0 * 900.0) - 1;
    if (grow <= 0) return 0;
    if (scene) grow *= 1.6;   /* the scene targets' margin, measured on 1.4.3 (game_patches_v143.c) */
    uint64_t kib = (uint64_t)ceil(113664.0 * (1 + grow) / 1024.0) * 1024 - 113664;
    return kib << 10;
}
enum { DP_OUTPUT_SIZE = 32, DP_RENDERER = 40 };   /* data page: the output size {w, h} the game reads; the renderer it stores */
static _Atomic(uint8_t *) output_page;
static unsigned output_w, output_h;   /* the largest output size (the swapchain) */
static uint64_t pack_size(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
uint64_t runtime_output_size_current(void) {
    uint8_t *page = atomic_load(&output_page);
    return page ? atomic_load((_Atomic uint64_t *)(void *)(page + DP_OUTPUT_SIZE)) : pack_size(1920, 1080);
}
static void patch_output_res(Module *m) {
    unsigned w, h;
    if (CODE_PATCHED_AT_BUILD || !output_res(&w, &h)) return;
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || data_off & 0xfff) runtime_fail("output resolution data page layout");
    const GamePatch sites[5] = {
        {GAME_ADDR(0xe996ac), 0xd280f008, 0xd2800000u | (w << 5) | 8u, "mov x8, #0x780 (1920) -> mov x8, #w (the swapchain)"},
        {GAME_ADDR(0xe996b0), 0xf2c08708, 0xf2c00000u | (h << 5) | 8u, "movk x8, #0x438, lsl #32 (1080) -> movk x8, #h, lsl #32"},
        {GAME_ADDR(0xc630a4), 0xaa1403e0, adrp_reg(21, (uintptr_t)m->base + GAME_ADDR(0xc630a4), (uintptr_t)m->base + data_off), "mov x0, x20 -> adrp x21, <data page>"},
        {GAME_ADDR(0xc630a8), GAME_OUTPUT_CALL_WORD, 0xf90016b3, "bl main+0xc632b0 (the parameters' output size) -> str x19, [x21, #40] (the renderer)"},
        {GAME_ADDR(0xc630ac), 0xf9400015, 0xf94012b5, "ldr x21, [x0] -> ldr x21, [x21, #32] (the output size)"},
    };
    for (int i = 0; i < 5; i++) {
        uint32_t word; memcpy(&word, m->base + sites[i].offset, 4);
        if (word != sites[i].original) {
            fprintf(stderr, "[totk] output resolution patch main+%#llx: found %08x, expected %08x (%s)\n", (unsigned long long)sites[i].offset, word, sites[i].original, sites[i].what);
            runtime_fail("output resolution patch: main does not match the selected game version");
        }
    }
    uint8_t *page = m->base + data_off; output_w = w; output_h = h;
    atomic_store((_Atomic uint64_t *)(void *)(page + DP_OUTPUT_SIZE), output_full_at_start ? pack_size(w, h) : pack_size(1920, 1080));
    atomic_store((_Atomic uint64_t *)(void *)(page + DP_RENDERER), 0);
    for (int i = 0; i < 5; i++) memcpy(m->base + sites[i].offset, &sites[i].replacement, 4);
    atomic_store(&output_page, page);   /* Publish initialized state to the HUD on the main thread. */
    fprintf(stderr, "[totk] output resolution patch: swapchain %ux%u (main+0xe996ac), the game's output %s from the data page (main+0xc630a4); texture heap and Graphics +%llu KiB (HeapDef overlay)\n",
            w, h, output_full_at_start ? "at that size" : "1920x1080 for now", (unsigned long long)(runtime_output_res_extra_bytes() >> 10));
}
/* The game's canvas: any size up to the swapchain's. The renderer lays out again at the next frame (see patch_output_res). */
static void output_size_set(uint64_t want) {
    _Atomic uint64_t *size = (_Atomic uint64_t *)(void *)(output_page + DP_OUTPUT_SIZE);
    if (atomic_load(size) == want) return;
    atomic_store(size, want);
    if (render_page) {   /* the scene follows the canvas (patch_render_res): the layout re-run reads this page */
        float v[2] = {(float)(unsigned)want, (float)(unsigned)(want >> 32)};
        memcpy((void *)render_page + 16, v, sizeof v);
        fprintf(stderr, "[totk] scene render size %ux%u (the canvas)\n", (unsigned)want, (unsigned)(want >> 32));
    }
    uint64_t renderer = atomic_load((_Atomic uint64_t *)(void *)(output_page + DP_RENDERER));
    const char *before = "";
    if (renderer) {
        uint32_t old = __atomic_fetch_or((uint32_t *)(uintptr_t)(renderer + 0xca4), 0x200u, __ATOMIC_SEQ_CST);
        before = old & 0x200u ? " (the previous switch was still pending)" : "";
        runtime_oe_push_message(30);   /* nn::oe "operation mode changed": the game runs its display handler (main+0x1185310) */
    }
    fprintf(stderr, "[totk] the game's output %ux%u%s%s\n", (unsigned)want, (unsigned)(want >> 32),
            renderer ? " from the next layout" : "; the game has not laid out its displays yet, it takes this size when it does", before);
}
/* The settings panel's resolution (runtime.h OUTPUT_MODE_*): 1080p, 1080p with the MetalFX output scaler, or the game's
   canvas and UI at the native size (up to the swapchain's, 2K), the same with the MetalFX output scaler up to the window (a 4K
   screen), or 720p, a 1280x720 canvas (the scene scales with it), also with the MetalFX output scaler; native 4K is the same idea at 3840x2160 when the app
   carries the 4K heap overlay, and 4K + MetalFX the same 4K canvas that MetalFX scales to a fixed 5120x2880 with both of
   its other stages off (1.4.3's 4K to 5K). All need a bigger-output start (TOTK_OUTPUT_RES=auto with the HeapDef overlay,
   or <w>x<h>). */
static _Atomic int out_4k_mfx;   /* 4K + MetalFX: the graphics layer has its flag mfx_target, runtime_output_mode reads it back here */
int runtime_output_native(int mode, unsigned *w, unsigned *h) {
    if (!output_page) return 0;
    if (mode == OUTPUT_MODE_NATIVE_4K || mode == OUTPUT_MODE_4K_TO_5K_METALFX) {
        if (output_w < 3840 || output_h < 2160) return 0;
        *w = 3840; *h = 2160; return 1;
    }
    if (mode != OUTPUT_MODE_NATIVE && mode != OUTPUT_MODE_NATIVE_METALFX) return 0;
    *w = output_w >= 3840 ? 2560 : output_w; *h = output_h >= 2160 ? 1440 : output_h; return 1;   /* native stays 2K; 4K is its own mode */
}
int runtime_output_modes(void) {
    if (!output_page) return 0;
    return 1 << OUTPUT_MODE_OFF | 1 << OUTPUT_MODE_METALFX | 1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_720P_METALFX | 1 << OUTPUT_MODE_NATIVE | 1 << OUTPUT_MODE_NATIVE_METALFX |
           (output_w >= 3840 && output_h >= 2160 ? 1 << OUTPUT_MODE_NATIVE_4K : 0) |
#if TARGET_OS_OSX   /* 4K + MetalFX to 5K: Mac only, as 1.4.3's picture_4k_to_5k_available */
           (output_w >= 3840 && output_h >= 2160 ? 1 << OUTPUT_MODE_4K_TO_5K_METALFX : 0) |
#endif
           0;
}
int runtime_output_mode(void) {
    extern int mfxup_output_enabled(void);
    if (!output_page) return OUTPUT_MODE_OFF;
    uint64_t now = atomic_load((_Atomic uint64_t *)(void *)(output_page + DP_OUTPUT_SIZE));
    if (now == pack_size(1280, 720)) return mfxup_output_enabled() ? OUTPUT_MODE_720P_METALFX : OUTPUT_MODE_720P;
    if (now == pack_size(3840, 2160) && out_4k_mfx) return OUTPUT_MODE_4K_TO_5K_METALFX;
    if (now == pack_size(3840, 2160) && !mfxup_output_enabled()) return OUTPUT_MODE_NATIVE_4K;
    if ((unsigned)now > 1920) return mfxup_output_enabled() ? OUTPUT_MODE_NATIVE_METALFX : OUTPUT_MODE_NATIVE;
    return mfxup_output_enabled() ? OUTPUT_MODE_METALFX : OUTPUT_MODE_OFF;
}
int runtime_output_mode_set(int mode) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if (!output_page || mode < OUTPUT_MODE_OFF || mode > OUTPUT_MODE_LAST || !(runtime_output_modes() & 1 << mode)) return 0;
    unsigned w = 1920, h = 1080;
    if (mode == OUTPUT_MODE_720P || mode == OUTPUT_MODE_720P_METALFX) { w = 1280; h = 720; }
    else if (mode == OUTPUT_MODE_NATIVE || mode == OUTPUT_MODE_NATIVE_METALFX || mode == OUTPUT_MODE_NATIVE_4K || mode == OUTPUT_MODE_4K_TO_5K_METALFX) runtime_output_native(mode, &w, &h);
    output_size_set(pack_size(w, h));
    int mfx = mode == OUTPUT_MODE_METALFX || mode == OUTPUT_MODE_NATIVE_METALFX || mode == OUTPUT_MODE_720P_METALFX;
    dm_gfx_set_flag("mfx_output", mfx);
    dm_gfx_set_flag("mfx_upscale", mfx);
    out_4k_mfx = mode == OUTPUT_MODE_4K_TO_5K_METALFX;
    dm_gfx_set_flag("mfx_target", out_4k_mfx ? (int)mfx_target_pack(5120, 2880) : 0);
    fprintf(stderr, "[totk] picture: %s\n", mode == OUTPUT_MODE_720P ? "720p" : mode == OUTPUT_MODE_720P_METALFX ? "720p, MetalFX to the window" : mode == OUTPUT_MODE_4K_TO_5K_METALFX ? "4K, MetalFX to 5K" : mode == OUTPUT_MODE_NATIVE_4K ? "native 4K" :
            mode == OUTPUT_MODE_NATIVE_METALFX ? "native 2K, MetalFX to the window" :
            mode == OUTPUT_MODE_NATIVE ? "native" :
            mode == OUTPUT_MODE_METALFX ? "MetalFX 2K" : "off (1080p)");
    return 1;
}
/* The settings panel's 自适应窗口分辨率 (user 2026-12-08, "画面跟着窗口大小渲染"): the canvas at the window's size (the panel
   picks a 16:9 w x h that fits the window and the swapchain), nothing scaled after it, so MetalFX is off. Not a picture
   mode: graphics-output.txt keeps the player's pick for when the switch is off. */
int runtime_output_canvas_max(unsigned *w, unsigned *h) { if (!output_page) return 0; *w = output_w; *h = output_h; return 1; }
int runtime_output_canvas_set(unsigned w, unsigned h) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if (!output_page || w < 640 || h < 360 || w > output_w || h > output_h) return 0;
    output_size_set(pack_size(w, h));
    dm_gfx_set_flag("mfx_output", 0); dm_gfx_set_flag("mfx_upscale", 0);
    out_4k_mfx = 0; dm_gfx_set_flag("mfx_target", 0);
    fprintf(stderr, "[totk] picture: the window's size, %ux%u\n", w, h);
    return 1;
}

/* Diagnostic (Mac): TOTK_TRAP_AT=<main offset> writes brk #0 there; the crash handler (runtime/loader.c, SIGTRAP) then prints
   the registers and the call chain at that moment, plus what TOTK_CRASH_MEM / TOTK_CRASH_HEAPFIND / TOTK_CRASH_HEAPWALK ask for,
   and exits: "stop here and show me the state" without a debugger. */
static void patch_trap(Module *m) {
    const char *e = getenv("TOTK_TRAP_AT");
    if (CODE_PATCHED_AT_BUILD || !e || !*e) return;
    uint64_t off = strtoull(e, NULL, 0);
    if (off & 3 || off + 4 > m->text_end) runtime_fail("TOTK_TRAP_AT must be a 4-byte aligned offset in main's text");
    uint32_t brk = 0xd4200000, was;
    memcpy(&was, m->base + off, 4);
    memcpy(m->base + off, &brk, 4);
    fprintf(stderr, "[totk] TOTK_TRAP_AT: brk at main+%#llx (was %08x); the game stops there with a register dump\n", (unsigned long long)off, was);
}

static void check_site(const Module *m, const GamePatch *p) {
    if (p->offset + 4 > m->text_end) runtime_fail("60 FPS patch site outside the main text segment");
    uint32_t word;
    memcpy(&word, m->base + p->offset, sizeof word);
    if (word != p->original) {
        fprintf(stderr, "[totk] 60 FPS patch main+%#llx: found %08x, expected %08x (%s)\n",
                (unsigned long long)p->offset, word, p->original, p->what);
        runtime_fail("60 FPS patch: main does not match the selected game version");
    }
}

/* TOTK_PCHTXT=<file> (runtime/pchtxt.h, the reader both games share): this runtime's own patches check the original
   words they replace, so they refuse a file that overlaps them; no further sites are reserved. */
static void patch_pchtxt(Module *m) { pchtxt_apply(m, "totk", NULL, 0); }

/* High frame rates (#61, sky-island trampolines): main+0xce3fec (1.0.0) compares X+0x28 with 100 and, when greater,
   scales the velocity Link takes over from the ground body by 0.1. X is the game's time object ([GOT]+0xc8; X+0x38 the
   30 Hz ratio, X+0x28 = 30 / (ratio * time scale)); at the shipping 30 Hz the check means "time slowed below 0.3", but
   above 100 FPS it fires with time running normally and the trampolines stop bouncing. A veneer in main's text padding
   (+128, after the 1.2.1 ultrawide veneers) compares X+0x28 * X+0x38 = 30 / time scale instead: the same value at 30 Hz,
   independent of the frame rate. Same code in all four versions (1.4.3: game_patches_v143.c). TOTK_HIGHFPS_FIX=0 keeps
   the original check (Mac). */
static void patch_slowmo_bounce(Module *m) {
    const char *e = getenv("TOTK_HIGHFPS_FIX");
    if (!CODE_PATCHED_AT_BUILD && e && !strcmp(e, "0")) return;
    const uint64_t site = GAME_ADDR(0xce3fec), stub = ((m->text_end + 15) & ~15ULL) + 128;
    if (stub + 20 > ((m->text_end + 15) & ~15ULL) + 0x400) runtime_fail("bounce veneer layout");
    static const uint32_t original[3] = {0xbd402900,   /* ldr s0, [x8, #0x28] */
                                         0x52a85908,   /* mov w8, #0x42c80000 (100.0) */
                                         0x1e270101};  /* fmov s1, w8 */
    if (!CODE_PATCHED_AT_BUILD) {
        for (unsigned i = 0; i < 3; i++) {
            uint32_t w; memcpy(&w, m->base + site + 4 * i, 4);
            if (w != original[i]) runtime_fail("bounce check: original instruction mismatch");
        }
        for (unsigned i = 0; i < 20; i++) if (m->base[stub + i]) runtime_fail("bounce veneer padding not empty");
    }
    const uint32_t veneer[5] = {0xbd402900,   /* ldr s0, [x8, #0x28]: X+0x28 */
                                0xbd403901,   /* ldr s1, [x8, #0x38]: the 30 Hz ratio (the next original instruction sets s1 again) */
                                0x1e210800,   /* fmul s0, s0, s1 */
                                0x52a85908,   /* mov w8, #0x42c80000: the original 100.0 */
                                branch_to(stub + 16, site + 8)};
    for (unsigned i = 0; i < 5; i++) put_word(m, stub + 4 * i, veneer[i], "bounce veneer");
    put_word(m, site, branch_to(site, stub), "bounce check");
    fprintf(stderr, "[totk] %s high-FPS fix: trampoline slow-motion check uses the time scale, veneer +%#llx\n",
            TOTK_GAME_VERSION, (unsigned long long)stub);
}

/* At least one physics step a frame (physics_steps.h): the count is made at main+0x12a1634 (1.0.0), in the first job of
   the physics update, and by the same code at main+0x22b063c. The veneer sits in main's text padding at +384, after the
   cloth veneers. TOTK_HIGHFPS_FIX=0 keeps the original (Mac). */
static void patch_physics_steps(Module *m) {
    const char *e = getenv("TOTK_HIGHFPS_FIX");
    if (!CODE_PATCHED_AT_BUILD && e && !strcmp(e, "0")) return;
    const uint64_t sites[2] = {GAME_ADDR(0x12a1634), GAME_ADDR(0x22b063c)}, stub = ((m->text_end + 15) & ~15ULL) + 384;
    if (stub + sizeof physics_steps_code > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("physics-step veneer layout");
    if (!CODE_PATCHED_AT_BUILD) {
        for (unsigned i = 0; i < 2; i++) {
            uint32_t w[3]; memcpy(w, m->base + sites[i] - 4, sizeof w);
            if (w[0] != 0x1e212800 /* fadd s0, s0, s1: count * ratio + 0.001 */ || w[1] != 0x1e380001 /* fcvtzs w1, s0 */ ||
                (w[2] & 0xfc000000u) != 0x94000000u /* bl: the world takes the count */)
                runtime_fail("physics steps: original instruction mismatch");
        }
        for (unsigned i = 0; i < sizeof physics_steps_code; i++) if (m->base[stub + i]) runtime_fail("physics-step veneer padding not empty");
    }
    for (unsigned i = 0; i < 4; i++) put_word(m, stub + 4 * i, physics_steps_code[i], "physics-step veneer");
    for (unsigned i = 0; i < 2; i++) put_word(m, sites[i], branch_to(sites[i], stub) | PHYSICS_STEPS_BL, "physics steps");
    fprintf(stderr, "[totk] %s high-FPS fix: at least one physics step a frame at 2 sites, veneer +%#llx\n",
            TOTK_GAME_VERSION, (unsigned long long)stub);
}

#if defined(TOTK_GAME_V121)
/* 1.2.1 cursors and aim that moved a fixed step per frame (#285). Both updates already read the game's 30 Hz frame ratio
   (1 at 30 fps, 0.5 at 60, 0.25 at 120) for their smoothing but leave it out of the step itself, so the map cursor and
   the vertical Ultrahand aim ran twice as fast at 60 fps and four times as fast at 120 as at the shipping 30 fps. Each
   veneer multiplies the step by that ratio, which gives the shipping speed at any frame rate. The veneers sit in main's
   text padding after the cloth veneers (which end at +384); each checks the instruction it replaces and its padding.
   Map cursor (main+0xec3d9c): the map update eases its pan speed s0 with 1 - 0.75^ratio, reading the ratio from
   [[x23] + 8], then moves the map centre by stick * s0 (ldr s1, [x27]; fmul s1, s1, s0; ...; fmul s2, s0, s2). The
   veneer scales s0 by the same [[x23] + 8]; x9 and s16 are free there (the call at main+0xec3d6c clobbers them).
   Ultrahand aim, vertical (main+0x1d48d64): the aim camera keeps the pitch as a position normalized over its range and
   adds stick * sensitivity / range (fdiv s12, s12, s10) to it each frame at main+0x1d48c80. The horizontal aim and the
   gyro path of the same update (main+0x1d48ccc) multiply by the update's frame ratio at [x20 + 8]; the veneer applies it
   to the vertical step too; s16 is unused in that function. 1.0.0 has its own Ultrahand fix (TOTK_ULTRAHAND_REALTIME).
   Aim gyro, vertical (main+0x1d484e4, used by Recall's aim): the same update copies the gyro's angular velocity each
   frame (main+0xd184cc) and subtracts velocity * sensitivity from its vertical gyro accumulator once per frame (fmul
   s3, s9, s0); the horizontal gyro uses the change of attitude and was right. The veneer multiplies by [x20 + 8] too.
   TOTK_MAP_CURSOR_REALTIME=0 / TOTK_ULTRAHAND_REALTIME=0 leave each one as shipped. */
static void cursor_veneer(Module *m, const char *what, const char *env, uint64_t site, uint32_t original,
                          unsigned at, const uint32_t *code, unsigned n) {
    const char *e = getenv(env);
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[totk] 1.2.1 %s: as shipped (%s=0)\n", what, env); return; }
    const uint64_t stub = ((m->text_end + 15) & ~15ULL) + at;
    if (stub + 4 * (n + 1) > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("1.2.1 cursor veneer layout");
    if (!CODE_PATCHED_AT_BUILD) {
        uint32_t w; memcpy(&w, m->base + site, 4);
        if (w != original) {
            fprintf(stderr, "[totk] %s main+%#llx: found %08x expected %08x\n", what, (unsigned long long)site, w, original);
            runtime_fail("1.2.1 cursor: original instruction mismatch");
        }
        for (unsigned i = 0; i < 4 * (n + 1); i++) if (m->base[stub + i]) runtime_fail("1.2.1 cursor veneer padding not empty");
    }
    for (unsigned i = 0; i < n; i++) put_word(m, stub + 4 * i, code[i], "1.2.1 cursor veneer");
    put_word(m, stub + 4 * n, branch_to(stub + 4 * n, site + 4), "1.2.1 cursor veneer");
    put_word(m, site, branch_to(site, stub), "1.2.1 cursor step");
    fprintf(stderr, "[totk] 1.2.1 %s: one speed at any frame rate, veneer +%#llx\n", what, (unsigned long long)stub);
}
static void patch_cursor_speed(Module *m) {
    static const uint32_t map[] = {0xf94002e9,    /* ldr x9, [x23]: the frame-rate object */
                                   0xbd400930,    /* ldr s16, [x9, #8]: its 30 Hz ratio */
                                   0x1e300800,    /* fmul s0, s0, s16 */
                                   0xbd400361};   /* ldr s1, [x27]: the replaced instruction */
    cursor_veneer(m, "map cursor", "TOTK_MAP_CURSOR_REALTIME", 0xec3d9c, 0xbd400361, 512, map, 4);
    static const uint32_t aim[] = {0x1e2a198c,    /* fdiv s12, s12, s10: the replaced instruction */
                                   0xbd400a90,    /* ldr s16, [x20, #8]: the update's 30 Hz ratio */
                                   0x1e30098c};   /* fmul s12, s12, s16 */
    cursor_veneer(m, "Ultrahand vertical aim", "TOTK_ULTRAHAND_REALTIME", 0x1d48d64, 0x1e2a198c, 544, aim, 3);
    static const uint32_t gyro[] = {0x1e200923,   /* fmul s3, s9, s0: the replaced instruction (velocity * sensitivity) */
                                    0xbd400a90,   /* ldr s16, [x20, #8]: the update's 30 Hz ratio */
                                    0x1e300863};  /* fmul s3, s3, s16 */
    cursor_veneer(m, "aim gyro, vertical", "TOTK_ULTRAHAND_REALTIME", 0x1d484e4, 0x1e200923, 576, gyro, 3);
}
#endif

#if defined(TOTK_GAME_V121)
/* Benchmark camera for 1.2.1 (survey sessions only; see game_patches_v143.c for the block on the data page at +0x100).
   1.2.1's look-at camera update stores eye, target and up into the camera in x20 at main+0xcb4390..0xcb4464 and then
   calls its virtual matrix update with x1 = camera+8 (main+0xcb4468..0xcb4474), which reads those fields; the add at
   main+0xcb4468 branches to a stub that, while the block is active, writes the benchmark camera over them and the FOV
   into the controller (x19) +0x13c, which main+0xcb4ad8 hands to the projection. x9..x11 are free before that call.
   The HUD is hidden as UltraCam's AutoHideUI does it in 1.2.1 ("LayerCalc", subsdk3 0xb50e0): main+0x977808 (a layer's
   calculation, x0 = the layer) is wrapped, and while block +104 is set the 16 bytes at x0+0x58 it computes are cleared
   after it returns. (UltraCam's time-of-day hook no longer finds its function in 1.2.1, so it sets no time there.)
   The stubs sit after the rewriter's patch area (main+file_size up to the data page, executable like the rest of that
   area and never written by the rewriter): main's text padding is taken by the aspect stubs (+0), the bounce veneer
   (+128) and the cloth/hair clock (+160). */
static void patch_bench_cam(Module *m) {
#if TARGET_OS_IPHONE
    (void)m;
#else
    const char *survey = getenv("TOTK_SURVEY");
    if (!survey || strcmp(survey, "1")) return;
    static const uint64_t sites[] = {0xcb4468, 0x977808, 0xab92cc};   /* camera, HUD layer, time of day */
    const uint64_t site = sites[0], hsite = sites[1], csite = sites[2], block = 0x100;
    uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL, stub = (m->file_size + 15) & ~15ULL;   /* the patch area's tail */
    static const uint32_t body[] = {
        0x91040129, 0xb940012a, 0x3400026a,                         /* add x9, x9, #0x100; ldr w10, [x9]; cbz w10, out */
        0xf940252a, 0xf9001e8a, 0xf940292a, 0xf900228a, 0xf9402d2a, 0xf900268a,   /* float eye and target +0x38..+0x4f */
        0xf9401d2a, 0xf9002a8a, 0xb940412a, 0xb9005a8a,             /* up +0x50..+0x5b */
        0xa940ad2a, 0xa9062e8a, 0xa941ad2a, 0xa9072e8a, 0xa942ad2a, 0xa9082e8a,   /* doubles +0x60..+0x8f */
        0xb940612a, 0xb9013e6a,                                     /* FOV into the controller's +0x13c */
        0x91002281};                                                /* out: add x1, x20, #8 (the instruction replaced) */
    uint32_t words[1 + sizeof body / 4 + 1];
    words[0] = adrp_x9((uintptr_t)m->base + stub, (uintptr_t)m->base + data);
    memcpy(words + 1, body, sizeof body);
    words[sizeof words / 4 - 1] = branch_to(stub + sizeof words - 4, site + 4);
    uint64_t tstub = stub + sizeof words;
    uint32_t twords[] = {0xa9be7bfd, 0x910003fd, 0xf9000be0,   /* stp x29, x30, [sp, #-32]!; mov x29, sp; str x0, [sp, #16] */
                         0x94000009,                           /* bl the original (below) */
                         0xf9400be9,                           /* ldr x9, [sp, #16]: the layer */
                         adrp_reg(10, (uintptr_t)m->base + tstub + 20, (uintptr_t)m->base + data),
                         0x9104014a, 0xb940694a, 0x3400004a,   /* add x10, x10, #0x100; ldr w10, [x10, #104]; cbz w10, +8 */
                         0xa905fd3f,                           /* stp xzr, xzr, [x9, #0x58]: nothing of it shown */
                         0xa8c27bfd, 0xd65f03c0,               /* ldp x29, x30, [sp], #32; ret */
                         0x6db82beb,                           /* the original: stp d11, d10, [sp, #-0x80]! (replaced) */
                         branch_to(tstub + 52, hsite + 4)};
    /* main+0xab92cc (UltraCam's "TimeHook"): the last 16 x0 it was called with, block +128 (counter +108), so the
       survey can find the object whose +0x28 is the time of day (survey clocks) */
    uint64_t cstub = tstub + sizeof twords;
    uint32_t cwords[] = {adrp_x9((uintptr_t)m->base + cstub, (uintptr_t)m->base + data),
                         0x91040129, 0xb9406d2a, 0x1100054a, 0xb9006d2a, 0x12000d4a, 0x8b2a4d2a, 0xf9004140,
                         0xa9ba7bfd,   /* stp x29, x30, [sp, #-0x60]! (replaced) */
                         branch_to(cstub + 36, csite + 4)};
    uint32_t got;
    memcpy(&got, m->base + csite, 4);
    if (got != 0xa9ba7bfd) runtime_fail("1.2.1 benchmark time of day: the game code does not match");
    memcpy(&got, m->base + site, 4);
    if (got != 0x91002281) runtime_fail("1.2.1 benchmark camera: the camera code does not match");
    memcpy(&got, m->base + hsite, 4);
    if (got != 0x6db82beb) runtime_fail("1.2.1 benchmark HUD hiding: the game code does not match");
    if (stub < m->patch_off || cstub + sizeof cwords > data || data + block + 256 > m->size)
        runtime_fail("1.2.1 benchmark camera layout");
    for (unsigned i = 0; i < sizeof words + sizeof twords + sizeof cwords; i++)
        if (m->base[stub + i]) runtime_fail("1.2.1 benchmark camera padding not empty");
    memset(m->base + data + block, 0, 256);
    memcpy(m->base + cstub, cwords, sizeof cwords);
    uint32_t cjump = branch_to(csite, cstub);
    memcpy(m->base + csite, &cjump, 4);
    memcpy(m->base + stub, words, sizeof words);
    memcpy(m->base + tstub, twords, sizeof twords);
    uint32_t jump = branch_to(site, stub);
    memcpy(m->base + site, &jump, 4);
    jump = branch_to(hsite, tstub);
    memcpy(m->base + hsite, &jump, 4);
    runtime_bench_cam = m->base + data + block;
    fprintf(stderr, "[totk] 1.2.1 benchmark camera: look-at and FOV override at main+%#llx, HUD hiding at main+%#llx, stubs +%#llx\n",
            (unsigned long long)site, (unsigned long long)hsite, (unsigned long long)stub);
#endif
}
#endif

/* A start-up race (2026-10-30, 1.2.1: about one start in four or five ended at main+0x8e0580, SIGSEGV reading address 0,
   just after the graphics setup and before the first frame; also seen 2026-10-29). A game thread's per-frame update
   (1.2.1: main+0x8e0540, called from main+0x8d35e0 with the object at [x19 + 0xa10]) loads a pointer from that object's
   +0x2b0 and reads through it at once. Another thread fills that pointer while the game starts; on the Switch its
   scheduling always gets there first, on the Mac the threads truly run side by side and the update sometimes comes
   first. The update returns nothing its caller reads. The veneer skips it while the pointer is still empty: it branches
   to the function's own epilogue (add sp, sp, #<frame>, then the saved registers, which are unchanged), so that frame
   keeps the previous values; once the pointer is set the update runs as shipped. 1.0.0 has the same function with the
   same load and a 0x8b0 frame (main+0x84dc74, epilogue main+0x84e26c); 1.1.2 is not mapped (no image here) and 1.4.3
   has its own patch source. TOTK_BOOT_RACE_GUARD=0 leaves the code as shipped (Mac). */
static void patch_boot_race(Module *m) {
#if defined(TOTK_GAME_V112)
    (void)m; fprintf(stderr, "[totk] %s start-up race guard: as shipped (the update's site is not mapped for this version)\n", TOTK_GAME_VERSION);
#else
#if defined(TOTK_GAME_V121)
    const uint64_t site = 0x8e0570, epilogue = 0x8e0ab4; const uint32_t frame_pop = 0x912283ff;   /* add sp, sp, #0x8a0 */
#else
    const uint64_t site = 0x84dc74, epilogue = 0x84e26c; const uint32_t frame_pop = 0x9122c3ff;   /* add sp, sp, #0x8b0 */
#endif
    const char *e = getenv("TOTK_BOOT_RACE_GUARD");   /* the Mac only: an iPhone / iPad build ships the code already patched */
    if (!CODE_PATCHED_AT_BUILD && e && !strcmp(e, "0")) { fprintf(stderr, "[totk] %s start-up race guard: as shipped (TOTK_BOOT_RACE_GUARD=0)\n", TOTK_GAME_VERSION); return; }
    const uint64_t stub = ((m->text_end + 15) & ~15ULL) + 640;   /* after the 1.2.1 cursor veneers (+512..+592) */
    if (stub + 16 > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("start-up race guard layout");
    if (!CODE_PATCHED_AT_BUILD) {
        uint32_t w, x; memcpy(&w, m->base + site, 4); memcpy(&x, m->base + epilogue, 4);
        if (w != 0xf9415816 || x != frame_pop) {   /* ldr x22, [x0, #0x2b0]; add sp, sp, #<frame> */
            fprintf(stderr, "[totk] start-up race guard: found %08x / %08x\n", w, x);
            runtime_fail("start-up race guard: original instruction mismatch");
        }
        for (unsigned i = 0; i < 16; i++) if (m->base[stub + i]) runtime_fail("start-up race guard padding not empty");
    }
    put_word(m, stub,      0xf9415816, "start-up race guard");   /* ldr x22, [x0, #0x2b0]: the replaced instruction */
    put_word(m, stub + 4,  0xb4000056, "start-up race guard");   /* cbz x22, +8 */
    put_word(m, stub + 8,  branch_to(stub + 8, site + 4), "start-up race guard");    /* set: on as shipped */
    put_word(m, stub + 12, branch_to(stub + 12, epilogue), "start-up race guard");   /* empty: return */
    put_word(m, site, branch_to(site, stub), "start-up race guard");
    fprintf(stderr, "[totk] %s start-up race guard: the per-frame update at main+%#llx waits for its pointer, veneer +%#llx\n",
            TOTK_GAME_VERSION, (unsigned long long)(site - 0x30), (unsigned long long)stub);
#endif
}
/* Texture storage offsets past 2 GiB (2026-10-29). The texture loader (1.2.1 main+0xad43e8, 1.0.0 main+0xa7d318) places
   each texture at a 32-bit offset w25 in its texture pool and widens it to 64 bits as a signed number twice: sxtw x2, w25
   for nvnTextureBuilderSetStorage's offset, and add x1, x8, w25, sxtw for SetPackagedTextureData's source (the pool's CPU
   address + offset; the same address as the storage, the data is already in place). The shipping pool is far below
   2 GiB, but the 8 GB mode with a large texture pack (TOTK_DRAM_8GB, the pack's heap table) makes it 3.58 GiB, and every
   texture past 2 GiB then got a negative offset: storage and source 4 GiB below the pool, in the stack region or other
   memory (refused uploads, garbage textures, a SIGBUS in ReadTexels, one in the packaged-data copy). It was the only pool
   over 2 GiB (the next is 252 MiB). Both now widen the offset unsigned, which covers a pool of up to 4 GiB.
   Sites mapped with scripts/map_version_sites.py --from v121 (1.0.0: the same words);
   1.4.3 has its own patch source (game_patches_v143.c) and is not covered. TOTK_POOL_OFFSET_PATCH=0 leaves them as shipped too. */
static void patch_pool_offset(Module *m) {
#if defined(TOTK_GAME_V121)
    static const uint64_t sites[] = {0xad43f0, 0xad440c};
#else
    static const uint64_t sites[] = {0xa7d320, 0xa7d33c};
#endif
    const char *e = getenv("TOTK_POOL_OFFSET_PATCH");   /* the Mac only: an iPhone / iPad build ships the code already patched */
    if (!CODE_PATCHED_AT_BUILD && e && !strcmp(e, "0")) { fprintf(stderr, "[totk] %s texture pool offsets: as shipped (TOTK_POOL_OFFSET_PATCH=0)\n", TOTK_GAME_VERSION); return; }
    const struct { uint64_t site; uint32_t original, replacement; const char *what; } words[] = {
        {sites[0], 0x93407f22, 0x2a1903e2, "sxtw x2, w25 -> mov w2, w25 (SetStorage offset)"},
        {sites[1], 0x8b39c101, 0x8b394101, "add x1, x8, w25, sxtw -> uxtw (packaged data source)"},
    };
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < 2; i++) {   /* there put_word checks the replacement instead (cloth_site) */
        uint32_t w; memcpy(&w, m->base + words[i].site, 4);
        if (w != words[i].original) {
            fprintf(stderr, "[totk] texture pool offset main+%#llx: found %08x expected %08x (%s)\n", (unsigned long long)words[i].site, w, words[i].original, words[i].what);
            runtime_fail("texture pool offset: original instruction mismatch");
        }
    }
    for (unsigned i = 0; i < 2; i++) put_word(m, words[i].site, words[i].replacement, "texture pool offset");
    fprintf(stderr, "[totk] %s texture pool offsets: widened unsigned at main+%#llx and main+%#llx\n", TOTK_GAME_VERSION,
            (unsigned long long)words[0].site, (unsigned long long)words[1].site);
}

void runtime_game_patches(Module *m) {
    runtime_survey_init(m);
    const size_t n = sizeof fps60_sites / sizeof fps60_sites[0];
    if (strcmp(m->name, "main")) runtime_fail("game patches expect the main module");
    if (CODE_PATCHED_AT_BUILD) {
        /* Embedded variant: the code was patched at build time (ios/tools/build_app.sh exports with the real-time frame
           step and the 60 FPS patch), so the phone is not held at the shipping 30 fps; here we only verify the words. */
        patch_realtime(m);
        patch_render_res(m);
        patch_slowmo_bounce(m);
        patch_physics_steps(m);
        for (size_t i = 0; i < n; i++) {
            uint32_t word;
            memcpy(&word, m->base + fps60_sites[i].offset, sizeof word);
            if (word != fps60_sites[i].replacement) {
                fprintf(stderr, "[totk] 60 FPS patch main+%#llx: found %08x, expected the patched %08x (%s)\n",
                        (unsigned long long)fps60_sites[i].offset, word, fps60_sites[i].replacement, fps60_sites[i].what);
                runtime_fail("60 FPS patch: embedded main was not exported with TOTK_FPS60 on");
            }
        }
        fprintf(stderr, "[totk] embedded main: real-time frame step and 60 FPS patch (%zu instructions) applied at build time\n", n);
        return;
    }
    patch_pchtxt(m);   /* first: the runtime's own patches check the original words they replace */
    if (realtime_enabled()) patch_realtime(m);
    else fprintf(stderr,"[totk] real-time frame step off (TOTK_REALTIME=0)\n");
    patch_render_res(m);
    patch_output_res(m);
    patch_slowmo_bounce(m);
    patch_physics_steps(m);
#if defined(TOTK_GAME_V121)
    patch_cursor_speed(m);
#endif
    patch_boot_race(m);
    patch_pool_offset(m);
    patch_trap(m);
#if defined(TOTK_GAME_V121)
    { static const uint64_t sites[] = {0xcb4b10, 0x12521cc, 0x19b36f0, 0x1ecdf68};   /* camera x2, viewport x2 (aspect_patch.h) */
      aspect_install(m, "1.2.1", sites, 4, 2, (m->text_end + 15) & ~15ULL, 0,   /* no free padding for Vert+ stubs */
                     (m->file_size + 0x3fff) & ~0x3fffULL); }
    patch_bench_cam(m);
#elif TARGET_OS_OSX
    /* Mac only: the iOS export (TOTK_EXPORT_IOS) runs these patches too, and 1.0.0 on iOS has no aspect stubs. */
    if (!getenv("TOTK_EXPORT_IOS")) {   /* 1.0.0: camera setup/update load DefaultAspect, viewport setup/update divide width by height. */
        static const uint64_t sites[] = {0xc7e530, 0x1233e80, 0x1968c2c, 0x1e5eae8};
        static const uint32_t originals[] = {0xbd414260, 0xbd414260, 0x1e211800, 0x1e211800};
        /* Check every original before aspect_install writes its first stub or branch. */
        for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++) {
            uint32_t word;
            if (sites[i] + sizeof word > m->text_end) runtime_fail("1.0.0 aspect patch: site outside main text");
            memcpy(&word, m->base + sites[i], sizeof word);
            if (word != originals[i]) {
                fprintf(stderr, "[totk] 1.0.0 aspect patch main+%#llx: found %08x, expected %08x\n",
                        (unsigned long long)sites[i], word, originals[i]);
                runtime_fail("1.0.0 aspect patch: main does not match the selected game version");
            }
        }
        const uint64_t stub_base = (m->text_end + 15) & ~15ULL;
        aspect_install(m, "1.0.0", sites, 4, 2, stub_base, 0,
                       (m->file_size + 0x3fff) & ~0x3fffULL);
    }
#else
    if (aspect_requested()) runtime_fail("TOTK_ASPECT: only 1.2.1 and 1.4.3 so far");
#endif
    if (!fps60_enabled()) {
        fprintf(stderr, "[totk] 60 FPS patch off (TOTK_FPS60=0): shipping present interval range 2..3\n");
        return;
    }
    for (size_t i = 0; i < n; i++) check_site(m, &fps60_sites[i]);   /* verify all before writing any */
    for (size_t i = 0; i < n; i++) memcpy(m->base + fps60_sites[i].offset, &fps60_sites[i].replacement, 4);
    fprintf(stderr, "[totk] %s 60 FPS patch: %zu instructions (interval range 1..3)\n", TOTK_GAME_VERSION, n);
}
