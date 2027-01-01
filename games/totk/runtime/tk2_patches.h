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
   - at least one physics step a frame (patch_physics_steps): needed, unchanged (patch_physics_steps below).
   And as 1.4.3's patch_output_res, the settings panel's resolution (tk2_canvas.h patch_canvas), and as 1.4.3's
   aspect_install, its aspect ratio (patch_aspect).
   The veneers sit in the rewriter's patch-area tail, from main's file end (16-byte aligned) up to the data page: read
   and executable like the rest of that area (loader.c sets patch_off..page_up(file_size) RX after the patches and
   invalidates its instruction cache) and never written by the rewriter. 1.4.3 keeps its veneer block there too
   (text_padding_v143.h). There is no iOS build: the patches write code when the game starts. */
#pragma once
#include "game_patches.h"
#include "runtime.h"
#include <errno.h>
#include <math.h>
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
#define EDITION_NAME "Tears of the Kingdom NS2"
#include "ns2_edition_patches.h"   /* checked words, veneers, the measured frame step */
#include "physics_steps.h"
#include "resource_memory.h"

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
    TK2_STEPS = 1424,                       /* at least one physics step a frame (patch_physics_steps, 16 bytes) */
    TK2_RENDER_RES = 1440, TK2_RENDER_RES_WORDS = 16, /* manual render-resolution canvas sync (patch_render_res, 64 bytes) */
    TK2_MOUSE = 1504, TK2_MOUSE_WORDS = 62, /* direct mouse camera (tk2_mouse_camera.h, 248 bytes) */
    TK2_AUTO_ATTACH = 1760, TK2_AUTO_ATTACH_BYTES = 288, /* PR #1632: poll + manual material request */
    TK2_VENEERS = 2048,                     /* the block */
    TK2_BENCH_CAM = 2048,                   /* survey-only benchmark camera stub (108 bytes, TOTK_SURVEY=1) */
    TK2_BENCH_CAM_DATA = 0x100u,            /* data-page camera block (112 bytes, matching 1.4.3 BENCH_CAM_DATA) */
};
_Static_assert(TK2_BOUNCE + TK2_BOUNCE_WORDS * 4 <= TK2_FADE, "tk2 veneers: the bounce veneer overlaps the fade veneer");
_Static_assert(TK2_FADE + TK2_FADE_WORDS * 4 <= TK2_CANVAS_OWN, "tk2 veneers: the fade veneer overlaps the canvas veneers");
_Static_assert(TK2_PROMPT + 16 <= TK2_STEPS && TK2_STEPS + sizeof physics_steps_code <= TK2_RENDER_RES &&
               TK2_RENDER_RES + TK2_RENDER_RES_WORDS * 4 <= TK2_MOUSE &&
               TK2_MOUSE + TK2_MOUSE_WORDS * 4 <= TK2_VENEERS, "tk2 veneers: the physics-step / render-res / mouse-camera veneers");
_Static_assert(TK2_FADE % 16 == 0 && TK2_CANVAS_OWN % 16 == 0 && TK2_CANVAS_CHECK % 16 == 0 && TK2_CANVAS_PUBLISH % 16 == 0 &&
               TK2_ASPECT % 16 == 0 && TK2_ASPECT_VERT % 16 == 0 && TK2_RENDER_RES % 16 == 0 && TK2_MOUSE % 16 == 0 &&
               TK2_VENEERS % 16 == 0, "tk2 veneers: 16-byte aligned");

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
    const EditionWord words[] = {
        {0x358438, 0x52a84e08 /* mov w8, #60.0 */, edition_adrp(8, base + 0x358438, base + data)},
        {0x35843c, 0x1e270101 /* fmov s1, w8 */, 0xbd400901 /* ldr s1, [x8, #8]: seconds * 60 */},
        {0x35845c, 0x1e201820 /* fdiv s0, s1, s0 */, 0x1e204020 /* fmov s0, s1 */},
        {0x358468, 0x1e210808 /* fmul s8, s0, s1: the selector, kept */, 0x1e210808},
        {0x2c1dcd8, 0xbd42a260 /* ldr s0, [x19, #0x2a0] */, edition_adrp(9, base + 0x2c1dcd8, base + data)},
        {0x2c1dcdc, 0x52a84e08 /* mov w8, #60.0 */, 0xbd400120 /* ldr s0, [x9]: seconds * 30 */},
        {0x2c1dcf0, 0x5e21d800 /* scvtf s0, s0 */, 0xd503201f},
        {0x2c1dcf4, 0x1e201820 /* fdiv s0, s1, s0 */, 0xd503201f},
        {0x2c1dcfc, 0x1e210800 /* fmul s0, s0, s1 */, 0xd503201f},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: frame-step code differs from verified 1.4.3");
    edition_write(m, words, sizeof words / sizeof *words);
    edition_frame_step_start(m, data);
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
        edition_branch(stub + 20, 0x44c518),
    };
    const EditionWord words[] = {
        {0x44c510, 0xbd402900 /* ldr s0, [x8, #0x28] */, edition_branch(0x44c510, stub)},
        {0x44c514, 0x52a85908 /* mov w8, #100.0 */, 0x52a85908},
        {0x44c518, 0x1e270101 /* fmov s1, w8 */, 0x1e270101},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: trampoline check differs from verified 1.4.3");
    edition_place(m, stub, code, sizeof code, "Tears of the Kingdom NS2: trampoline veneer space in use");
    edition_write(m, words, sizeof words / sizeof *words);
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
        edition_branch(stub + 24, 0x2a537c),
        /* +28: mesh fade 2 */
        0x1e380008, 0x7100011f, 0x1a9f1508,
        0x0b080128,   /* add w8, w9, w8 */
        edition_branch(stub + 44, 0x9f6834),
        /* +48: actor fade 1 */
        0x1e38000a,   /* fcvtzs w10, s0 */
        0x7100015f,   /* cmp w10, #0 */
        0x1a9f154a,   /* csinc w10, w10, wzr, ne */
        edition_branch(stub + 60, 0x73b7b8),
        /* +64: actor fade 2 */
        0x1e38000a, 0x7100015f, 0x1a9f154a,
        edition_branch(stub + 76, 0x73b844),
    };
    const EditionWord words[] = {
        {0x2a536c, 0x1e380008 /* fcvtzs w8, s0 */, edition_branch(0x2a536c, stub)},
        {0x2a5370, 0x3942792a /* ldrb w10, [x9, #0x9e] */, 0xd503201f},
        {0x2a5374, 0x0b080148 /* add w8, w10, w8 */, 0xd503201f},
        {0x2a5378, 0x39027928 /* strb w8, [x9, #0x9e] */, 0xd503201f},
        {0x9f682c, 0x1e380008 /* fcvtzs w8, s0 */, edition_branch(0x9f682c, stub + 28)},
        {0x9f6830, 0x0b080128 /* add w8, w9, w8 */, 0xd503201f},
        {0x73b7b4, 0x1e38000a /* fcvtzs w10, s0 */, edition_branch(0x73b7b4, stub + 48)},
        {0x73b840, 0x1e38000a /* fcvtzs w10, s0 */, edition_branch(0x73b840, stub + 64)},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: fade code differs from verified 1.4.3");
    edition_place(m, stub, code, sizeof code, "Tears of the Kingdom NS2: fade veneer space in use");
    edition_write(m, words, sizeof words / sizeof *words);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 high-FPS fix: fade counters at least 1 at 4 sites, veneer main+%#llx\n",
            (unsigned long long)stub);
}

#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"   /* mfx_target_pack: 4K + MetalFX's fixed 5K output */
#include "tk2_canvas.h"   /* the settings panel's resolution (patch_canvas) */
#define ASPECT_AUTO_MAC 1
#include "aspect_patch.h"   /* the settings panel's aspect ratio (patch_aspect) */

enum { TK2_PAGE_RENDER_RES = 16 };   /* two floats {render_w, render_h} on main's data page (as 1.4.3's +16) */
_Static_assert(TK2_PAGE_RENDER_RES >= 12 && TK2_PAGE_RENDER_RES + 8 <= TK2_PAGE_REQUEST, "tk2 data page: render resolution overlaps frame step or canvas");

/* No dynamic resolution by default, as on 1.4.3 (game_patches_v143.c patch_fixed_res; TOTK_FIXED_RES=0 lets the game
   step again). The DRS controller main+0x6b8580 (1.4.3 0x584300, called once from the renderer's per-frame update at
   main+0x6b7140) returns (status << 32) | scale_bits in x0; the caller writes (+0xe14 * scale) / (+0xe10) to +0xe1c
   (1.4.3 +0xcc4 / +0xcc0 -> +0xccc, shifted +0x150). Every path leaves through the single epilogue at
   main+0x6b8b8c..0x6b8ba0 (no other return or tail call in [0x6b8580, 0x6b90c0), no branch into 0x6b8b84..0x6b8ba0),
   where mov w9, w23 (0x2a1703e9, identical to 1.4.3 0x5848a8) moves the tier's scale into x0's low word. Replacing it
   with mov w9, #0x3f800000 (1.0f) holds every tier at 100 % while keeping the status bits in x8. */
static void patch_fixed_res(Module *m) {
    const char *e = getenv("TOTK_FIXED_RES");
    if (e && !strcmp(e, "0")) return;
    const EditionWord words[] = {
        {0x6b8b8c, 0x2a1703e9 /* mov w9, w23 */, 0x52a7f009 /* mov w9, #0x3f800000 (1.0f) */},
        {0x6b8b94, 0xaa090100 /* orr x0, x8, x9: kept */, 0xaa090100},
        {0x6b8ba0, 0xd65f0fff /* retab: kept */, 0xd65f0fff},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: fixed resolution code differs from verified 1.4.3");
    edition_write(m, words, 1);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 fixed resolution (TOTK_FIXED_RES): dynamic resolution held at 100 %% (1 instruction at main+0x6b8b8c)\n");
}

/* Strict decimal "<width>x<height>" (no whitespace, no signs, no 32-bit wrap such as 4294968576x720), 16:9 and
   multiples of 8 (the game scales both axes uniformly by (+0xe14 * drs_scale) / (+0xe10) and quantizes render targets
   to 8-pixel multiples at main+0x868304 / main+0x1f71bcc). */
static int tk2_parse_render_res(const char *e, unsigned *w, unsigned *h) {
    if (!e || !*e || !strcmp(e, "0")) return 0;
    if (e[0] < '0' || e[0] > '9') runtime_fail("TOTK_RENDER_RES must be <width>x<height>");
    char *mid = NULL, *end = NULL;
    errno = 0;
    unsigned long long pw = strtoull(e, &mid, 10);
    if (errno || !mid || mid == e || *mid != 'x' || mid[1] < '0' || mid[1] > '9')
        runtime_fail("TOTK_RENDER_RES must be <width>x<height>");
    errno = 0;
    unsigned long long ph = strtoull(mid + 1, &end, 10);
    if (errno || !end || end == mid + 1 || *end != '\0')
        runtime_fail("TOTK_RENDER_RES must be <width>x<height>");
    if (pw < 64 || ph < 64 || pw > 5120 || ph > 4096)
        runtime_fail("TOTK_RENDER_RES must be <width>x<height>");
    if (pw * 9ULL != ph * 16ULL || (pw & 7ULL) || (ph & 7ULL))
        runtime_fail("TOTK_RENDER_RES must be a 16:9 <width>x<height> with multiples of 8");
    *w = (unsigned)pw;
    *h = (unsigned)ph;
    return 1;
}

/* Manual 3D internal render resolution (TOTK_RENDER_RES=<w>x<h>, e.g. 1280x720 or 1920x1080), as 1.4.3's
   game_patches_v143.c patch_render_res. Unlike Switch 1 1.4.3 (whose docked BaseResolution 1600x900 is smaller than
   its 1920x1080 canvas), NS2's Console_Main_Ounce BaseResolution is 2560x1440 (>= its 2048x1152 canvas), so unpatched
   the game already renders at 100 % of the canvas; unset or "0" therefore leaves the code untouched.
   When TOTK_RENDER_RES=<w>x<h> is set (ignored while VR owns the non-16:9 eye targets):
   - The requested size must fit this start's heap capacity (edition_canvas_capacity, or the game's own 2560x1440 heaps
     when TOTK_OUTPUT_RES=0 disables the 4K/5K heap overlays).
   - main+0x6bb348 (1.4.3 0x585e48): every path converges through main+0x6bb420..0x6bb438, storing float render_w to
     [x19, #0xe14], render_h to [x19, #0xe18] and base_w to [x19, #0xe10] (x3 and s1 are dead here; no branch lands in
     0x6bb418..0x6bb43c). Four instructions at 0x6bb420..0x6bb430 load {render_w, render_h} from main's data page +16.
   - Because the renderer scales layers by (+0xe14 * drs_scale) / (+0xe10) at main+0x6b71e4..0x6b71fc and the settings
     panel (tk2_canvas.h) can change the canvas live (720p / 2048x1152 / 2K / 4K / 5K), a veneer at main+0x6b7178
     (before tbnz w8, #3, 0x6b71e4; x8..x10, s0, s1 and NZCV are dead on both targets, x0 and x19 preserved) reads the
     active canvas width from the data page (request > 1 ? request : own) and, when it differs from [x19, #0xe10],
     updates [x19, #0xe10] and sets bit 3 of [x19, #0xdf0] so +0xe1c = (render_w * drs_scale) / canvas_w and the layers
     render at the requested size on every canvas. With TOTK_OUTPUT_RES=0 both data-page words are 0 and the veneer
     leaves [x19, #0xe10] as the game set it. */
static void patch_render_res(Module *m, uint64_t block) {
    const char *e = getenv("TOTK_RENDER_RES");
    if (!e || !*e || !strcmp(e, "0")) return;
    if (vr_active()) {
        fprintf(stderr, "[totk] Tears of the Kingdom NS2 render resolution (TOTK_RENDER_RES): ignored while VR is active (the VR page owns the eye size)\n");
        return;
    }
    unsigned w = 0, h = 0;
    if (!tk2_parse_render_res(e, &w, &h)) return;
    unsigned cap_w = 0, cap_h = 0;
    edition_canvas_capacity(&cap_w, &cap_h);
    if (!cap_w || !cap_h) { cap_w = TK2_HEAP_W; cap_h = TK2_HEAP_H; }   /* TOTK_OUTPUT_RES=0: native shipped heaps */
    if (w > cap_w || h > cap_h) {
        fprintf(stderr, "[totk] Tears of the Kingdom NS2: TOTK_RENDER_RES %ux%u exceeds available heap capacity %ux%u\n",
                w, h, cap_w, cap_h);
        runtime_fail("TOTK_RENDER_RES exceeds available heap capacity");
    }
    const uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data + 0x4000 != m->size) runtime_fail("Tears of the Kingdom NS2: render-resolution data page layout");
    const uintptr_t base = (uintptr_t)m->base;
    const uint64_t stub = block + TK2_RENDER_RES;
    const EditionWord setup[] = {
        {0x6bb420, 0x1e220100 /* scvtf s0, w8 */, edition_adrp(3, base + 0x6bb420, base + data)},
        {0x6bb424, 0xbd0e1660 /* str s0, [x19, #0xe14] */, 0x2d420460 /* ldp s0, s1, [x3, #16] */},
        {0x6bb428, 0x1e220140 /* scvtf s0, w10 */, 0xbd0e1660 /* str s0, [x19, #0xe14] */},
        {0x6bb42c, 0xf946c668 /* ldr x8, [x19, #0xd88]: kept */, 0xf946c668},
        {0x6bb430, 0xbd0e1a60 /* str s0, [x19, #0xe18] */, 0xbd0e1a61 /* str s1, [x19, #0xe18] */},
        {0x6bb434, 0x1e220120 /* scvtf s0, w9: kept */, 0x1e220120},
        {0x6bb438, 0xbd0e1260 /* str s0, [x19, #0xe10]: kept */, 0xbd0e1260},
    };
    const EditionWord sync[] = {
        {0x6b7178, 0x3977c268 /* ldrb w8, [x19, #0xdf0] */, edition_branch(0x6b7178, stub)},
        {0x6b717c, 0x37180348 /* tbnz w8, #3, 0x6b71e4: kept */, 0x37180348},
        {0x6b71e4, 0x1e270000 /* fmov s0, w0: kept */, 0x1e270000},
        {0x6b71e8, 0xbd4e1661 /* ldr s1, [x19, #0xe14]: kept */, 0xbd4e1661},
        {0x6b71ec, 0x1e200820 /* fmul s0, s1, s0: kept */, 0x1e200820},
        {0x6b71f0, 0xbd4e1261 /* ldr s1, [x19, #0xe10]: kept */, 0xbd4e1261},
        {0x6b71f8, 0x1e211800 /* fdiv s0, s0, s1: kept */, 0x1e211800},
        {0x6b71fc, 0xbd0e1e60 /* str s0, [x19, #0xe1c]: kept */, 0xbd0e1e60},
    };
    const uint32_t code[TK2_RENDER_RES_WORDS] = {
        edition_adrp(8, base + stub, base + data),
        0xf9401109,   /* ldr x9, [x8, #32]: TK2_PAGE_REQUEST */
        0xf100053f,   /* cmp x9, #1 */
        0x54000048,   /* b.hi +2: explicit requested canvas */
        0xf9401909,   /* ldr x9, [x8, #48]: TK2_PAGE_OWN */
        0x34000129,   /* cbz w9, +9: canvas unknown (TOTK_OUTPUT_RES=0) */
        0x1e230120,   /* ucvtf s0, w9: (float)canvas_w */
        0xbd4e1261,   /* ldr s1, [x19, #0xe10]: renderer->base_w */
        0x1e212000,   /* fcmp s0, s1 */
        0x540000a0,   /* b.eq +5: already synced to current canvas */
        0xbd0e1260,   /* str s0, [x19, #0xe10] */
        0xb94df26a,   /* ldr w10, [x19, #0xdf0] */
        0x321d014a,   /* orr w10, w10, #8: recompute +0xe1c and update layers */
        0xb90df26a,   /* str w10, [x19, #0xdf0] */
        0x3977c268,   /* ldrb w8, [x19, #0xdf0]: replayed */
        edition_branch(stub + 60, 0x6b717c),
    };
    edition_check(m, setup, sizeof setup / sizeof *setup, "Tears of the Kingdom NS2: render-resolution code differs from verified 1.4.3");
    edition_check(m, sync, sizeof sync / sizeof *sync, "Tears of the Kingdom NS2: render-resolution scale code differs from verified 1.4.3");
    edition_place(m, stub, code, sizeof code, "Tears of the Kingdom NS2: render-resolution veneer space in use");
    /* +1 ULP on render_w keeps fcvtzs exact (== w) while preventing single-precision (render_w / canvas_w) * canvas_h
       from landing 1 ULP below h (e.g. 1664x936 -> 935.999939 -> floor/8*8 = 928 on 1280x720 / 2560x1440 canvases). */
    const float dims[2] = {nextafterf((float)w, INFINITY), (float)h};
    memcpy(m->base + data + TK2_PAGE_RENDER_RES, dims, sizeof dims);
    edition_write(m, setup, sizeof setup / sizeof *setup);
    edition_write(m, sync, 1);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 render resolution (TOTK_RENDER_RES): scene %ux%u "
                    "(4 words at main+0x6bb420, canvas-sync veneer main+%#llx)\n", w, h, (unsigned long long)stub);
}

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
    static const EditionWord words[] = {
        {0x6e0748, 0xbd414260, 0}, {0x6e0750, 0xbd00b280, 0}, {0xc3d56c, 0xbd406ac0, 0}, {0xc3d574, 0xbd00b2e0, 0},
        {0x2085338, 0x1e211800, 0}, {0x208533c, 0xbd00b100, 0}, {0x25fd2ac, 0x1e211800, 0}, {0x25fd2b0, 0xbd00b100, 0},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: aspect-ratio code differs from verified 1.4.3");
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
_Static_assert(TK2_PROMPT % 16 == 0 && TK2_PROMPT + 16 <= TK2_STEPS, "tk2 veneers: the prompts' veneer runs into the physics step's");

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
_Static_assert(TK2_BENCH_CAM_DATA >= ASPECT_ATANF_SLOT + 8 && TK2_BENCH_CAM_DATA + 112 <= LOD_DATA_SLOT, "tk2 data page: the benchmark camera block overlaps");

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

/* At least one physics step a frame (physics_steps.h): the count is made at main+0x3a32a8, in the first job of the
   physics update, and by the same code at main+0x2a7e7a0. TOTK_HIGHFPS_FIX=0: as shipped. */
static void patch_physics_steps(Module *m, uint64_t block) {
    const char *e = getenv("TOTK_HIGHFPS_FIX");
    if (e && !strcmp(e, "0")) return;
    const uint64_t stub = block + TK2_STEPS;
    const EditionWord words[] = {
        {0x3a32a4, 0x1f000820 /* fmadd s0, s1, s0, s2: count * ratio + 0.001 */, 0x1f000820},
        {0x3a32a8, 0x1e380001 /* fcvtzs w1, s0 */, edition_branch(0x3a32a8, stub) | PHYSICS_STEPS_BL},
        {0x3a32ac, 0xb902d001 /* str w1, [x0, #0x2d0] */, 0xb902d001},
        {0x3a32b0, 0xf9403d08 /* ldr x8, [x8, #0x78] */, 0xf9403d08},
        {0x3a32b4, 0xd63f0100 /* blr x8: the world takes the count */, 0xd63f0100},
        {0x2a7e79c, 0x1f000820, 0x1f000820},
        {0x2a7e7a0, 0x1e380001, edition_branch(0x2a7e7a0, stub) | PHYSICS_STEPS_BL},
        {0x2a7e7a4, 0xb902d001, 0xb902d001},
        {0x2a7e7a8, 0xf9403d08, 0xf9403d08},
        {0x2a7e7ac, 0xd63f0100, 0xd63f0100},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: physics-step code differs from verified 1.4.3");
    edition_place(m, stub, physics_steps_code, sizeof physics_steps_code, "Tears of the Kingdom NS2: physics-step veneer space in use");
    edition_write(m, words, sizeof words / sizeof *words);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 high-FPS fix: at least one physics step a frame at 2 sites, veneer main+%#llx\n",
            (unsigned long long)stub);
}

/* A shop's list for a target without a "ForSale" link. main+0x21d828c looks the link up (main+0x21d817c, null when there
   is none) and counts the link's items (main+0x2be5be0) without a look at the null, so the game stopped with a
   read of 0xf4 at main+0x2be5be4: seen while building with Ultrahand, no shop near (2026-12-20). The count is never below
   0, so one cbz does the work of the cmp and the b.lt after it, and the word this frees looks at the link first: without
   one, the function leaves as it does for a link with no items. */
static void patch_sale_list(Module *m) {
    const EditionWord words[] = {
        {0x21d8374, 0x9428361b /* bl main+0x2be5be0: the count */, 0xb4000c95 /* cbz x21, main+0x21d8504 */},
        {0x21d8378, 0x7100041f /* cmp w0, #1 */, 0x9428361a /* bl main+0x2be5be0 */},
        {0x21d837c, 0x54000c4b /* b.lt main+0x21d8504 */, 0x34000c40 /* cbz w0, main+0x21d8504 */},
        {0x21d8334, 0x97ffff92 /* bl main+0x21d817c: the link */, 0x97ffff92}, {0x21d8338, 0xaa0003f5 /* mov x21, x0 */, 0xaa0003f5},
        {0x21d8364, 0xaa1503e1 /* mov x1, x21 */, 0xaa1503e1}, {0x21d8504, 0xd10083a0 /* sub x0, x29, #0x20: the way out */, 0xd10083a0},
        {0x2be5be0, 0xaa0003e8 /* mov x8, x0 */, 0xaa0003e8}, {0x2be5be4, 0xb940f42b /* ldr w11, [x1, #0xf4] */, 0xb940f42b},
    };
    edition_check(m, words, sizeof words / sizeof *words, "Tears of the Kingdom NS2: for-sale list code differs from verified 1.4.3");
    edition_write(m, words, 3);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2: a target with no ForSale link has an empty list (3 words at main+0x21d8374)\n");
}

/* With mods, more memory for the game's loaded resources (resource_memory.h; app_pool in services.c grows by the same).
   Although Product.Nin_Ounce_NVN2.HeapDef lists VirtualAddressMemory as 2,076 MiB and nninitStartup loads w2 = 0x81c00000
   at main+0xca7138, its memory-config callee main+0xca7218 (only called at main+0xca714c) ignores x2/x3/x5 and copies x4
   (main+0xca724c: mov x19, x4), which main+0xca7140 still loads as 0x43400000 (1,076 MiB). */
static void patch_resource_memory(Module *m) {
    const uint64_t extra = resource_memory_extra();
    if (!extra) return;
    const EditionWord words[] = {
        {0xca7140, RESOURCE_MEMORY_ORIGINAL_TK2 /* mov w4, #0x43400000 */,
         resource_memory_instruction_for(RESOURCE_MEMORY_ORIGINAL_TK2, extra)},
        {0xca714c, 0x94000033 /* bl 0xca7218 */, 0x94000033},
        {0xca724c, 0xaa0403f3 /* mov x19, x4 */, 0xaa0403f3},
    };
    edition_check(m, words, sizeof words / sizeof *words,
                  "Tears of the Kingdom NS2: resource-memory code differs from verified 1.4.3");
    edition_write(m, words, 1);
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 resource memory: +%llu MiB for the player's mods (TOTK_RESOURCE_EXTRA_MB)\n",
            (unsigned long long)(extra >> 20));
}

#include "tk2_mouse_camera.h"
_Static_assert(TK2_MOUSE_WORDS == TK2_MOUSE_CAMERA_VENEER_WORDS, "tk2 mouse camera veneer word count mismatch");
_Static_assert(TK2_AUTO_ATTACH % 16 == 0 && TK2_AUTO_ATTACH_BYTES % 16 == 0 &&
               TK2_MOUSE + TK2_MOUSE_WORDS * 4 <= TK2_AUTO_ATTACH &&
               TK2_AUTO_ATTACH + TK2_AUTO_ATTACH_BYTES <= TK2_VENEERS, "tk2 veneers: auto-attach overlaps");

/* Benchmark camera (survey sessions only, TOTK_SURVEY=1), as 1.4.3's patch_bench_cam (game_patches_v143.c):
   the look-at camera update stores eye/target/up into the camera in x8 (was x20 in 1.4.3) at main+0x6e0474..0x6e04e4,
   then loads the camera vtable in x9 at main+0x6e04e0 and compares it against LookAtCamera at main+0x6e04e8..0x6e04f8
   before building the view matrix from d1,d2,d0 / d3,d4,d5 / s7,s16,s17. At main+0x6e04e8 (`adrp x10, 0x3ab5000`,
   0xb0019eaa), x9 is live and x10 is dead; the stub saves x11 on the stack, checks [data+0x100], and when active loads
   eye/target/up into both the registers and [x8, #0x38..#0x88] plus vertical FOV into [x19, #0x13c], then replays
   `adrp x10, 0x3ab5000` and returns to main+0x6e04ec. */
static void patch_bench_cam(Module *m, uint64_t block) {
    const char *survey = getenv("TOTK_SURVEY");
    if (getenv("TOTK_EXPORT_IOS") || !survey || strcmp(survey, "1")) return;
    const uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL;
    const uint64_t stub = block + TK2_BENCH_CAM;
    const uint64_t headlook_start = (data - 64) & ~15ULL;
    static const uint32_t body[] = {
        0x9104014a, /* add x10, x10, #0x100 */
        0xb940014b, /* ldr w11, [x10]: active? */
        0x3400028b, /* cbz w11, restore (20 instructions on) */
        0x6d408941, 0xfd400d40, 0x6d421143, 0xfd401945,   /* ldp d1,d2 / ldr d0 / ldp d3,d4 / ldr d5: eye and target */
        0x2d474147, 0xbd404151,                           /* ldp s7,s16 / ldr s17: up */
        0x6d060901, 0x6d070d00, 0x6d081504,               /* stp into the camera's doubles [x8, #0x60..#0x88] */
        0x2d0a4107, 0xbd005911,                           /* stp s7,s16,[x8,#0x50] / str s17,[x8,#0x58] */
        0xf940254b, 0xf9001d0b, 0xf940294b, 0xf900210b, 0xf9402d4b, 0xf900250b,   /* float eye and target [x8,#0x38..#0x4f] */
        0xb940614b, 0xb9013e6b,                           /* ldr w11, [x10, #96] / str w11, [x19, #0x13c]: FOV */
        0xf84107eb, /* restore: ldr x11, [sp], #16 */
    };
    enum { N = 2 + sizeof body / 4 + 2 };
    const uintptr_t base = (uintptr_t)m->base;
    uint32_t words[N];
    words[0] = 0xf81f0feb;   /* str x11, [sp, #-16]! */
    words[1] = edition_adrp(10, base + stub + 4, base + data);
    memcpy(words + 2, body, sizeof body);
    words[N - 2] = edition_adrp(10, base + stub + (N - 2) * 4, base + 0x3ab5000);   /* replaced adrp x10, 0x3ab5000 */
    words[N - 1] = edition_branch(stub + (N - 1) * 4, 0x6e04ec);
    const EditionWord site[] = {
        {0x6e04e8, 0xb0019eaa /* adrp x10, 0x3ab5000 */, edition_branch(0x6e04e8, stub)},
    };
    edition_check(m, site, 1, "Tears of the Kingdom NS2: benchmark camera code differs from verified 1.4.3");
    if (stub + sizeof words > headlook_start || data + TK2_BENCH_CAM_DATA + 112 > m->size)
        runtime_fail("Tears of the Kingdom NS2: benchmark camera layout");
    edition_place(m, stub, words, sizeof words, "Tears of the Kingdom NS2: benchmark camera veneer space in use");
    memset(m->base + data + TK2_BENCH_CAM_DATA, 0, 112);
    edition_write(m, site, 1);
    runtime_bench_cam = m->base + data + TK2_BENCH_CAM_DATA;
    fprintf(stderr, "[totk] Tears of the Kingdom NS2 benchmark camera: look-at and FOV override at main+0x6e04e8 (HUD not hidden yet), stub +%#llx\n",
            (unsigned long long)stub);
}

static void tk2_patches(Module *m) {
    runtime_survey_init(m);
    patch_realtime(m);
    patch_sale_list(m);
    patch_resource_memory(m);
    const uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL;
    const uint64_t block = edition_veneer_block(m, TK2_VENEERS);
    patch_bounce(m, block);
    patch_fade(m, block);
    patch_physics_steps(m, block);
    runtime_auto_attach_install(m, block + TK2_AUTO_ATTACH);
    patch_canvas(m, block);
    patch_fixed_res(m);
    patch_render_res(m, block);
    patch_aspect(m, block);
    /* after patch_aspect: Vert+ may hold the FOV load */
    effects_install(m, &TK2_EFFECTS_SITES, block + TK2_EFFECTS, block + TK2_PROMPT, data);
    prompt_cache_hook(m, &TK2_PROMPT_SITES, block + TK2_PROMPT, block + TK2_STEPS);
    tk2_patch_mouse_camera(m, data, block + TK2_MOUSE);
    patch_bench_cam(m, block);
    /* last: its two veneers take the tail's top 64 bytes and check they are free */
    totk_vr_bind(m, &TK2_VR);
    vr_headlook_install(m, &TK2_VR);
}
