/* Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 (GAME_BOTW2): its game-code patches. Included once, by
   game_patches_ns2.c (the Switch 2 games' patch file), which calls bw2_patches() for the main module.

   The Edition is 1.9.0's code compiled again. Each site here is one game_patches_botw.c patches in 1.9.0, found by its
   shape and compared with it instruction by instruction (2026-12-16); every word is checked against the verified program
   before any is written. The Edition is made for 60 frames a second (frame ratio 0.5 where the Switch 1 game has 1.0),
   which changes three of them, said at each. Not taken:
   - the physics substeps (1.9.0's fixed six a frame): the Edition's step already runs at least six (main+0x1421398:
     max(6, round(6 * ratio))).
   Havok's sleep counters and deactivation classes (TOTK_PHYS_TICK): paced to 30 fps console steps below (skipping class
   2's multiplier/sleep speed, which main+0x142143c already scales by delta_frame, and keeping class 2's 2 cm / 8 cm
   position tolerances at console size).
   The Edition asks for the present interval in 87 places where 1.9.0 asks in 16: Nintendo's own adjustments for 60
   (interval 1). Of these only the arrows' gravity is added every frame and patched here; the rest stay as at 60.
   And as 1.9.0's patch_output_res, the settings panel's resolution (bw2_canvas.h).
   The veneers sit in the rewriter's patch-area tail, as Tears of the Kingdom NS2's (tk2_patches.h). No iOS build. */
#pragma once
#include "game_patches.h"
#include "runtime.h"
#include "world_survey.h"
#include <TargetConditionals.h>
#include <pthread.h>
#include <unistd.h>

#if TARGET_OS_IPHONE
#error "Breath of the Wild NS2 has no iOS build: its patches write code when the game starts"
#endif
#define EDITION_NAME "Breath of the Wild NS2"
#include "ns2_edition_patches.h"   /* checked words, veneers, the measured frame step */
#include "botw_fov.h"              /* field of view parsing, clamping and data-page slot offsets */
#include "botw_shadow_res.h"       /* sun shadow cascade 2048 parsing, state and heap growth */
#define BOTW_PHYS_SKIP_CLASS_MASK (1u << 2)   /* main+0x142143c already scales class 2 (+0x35c/+0x360) by delta_frame */
#define BOTW_PHYS_GEN_SHIFT 1u                /* bw2 body veneers read 64-bit (gen << 1) | tick: 63-bit gen defeats ABA */
#include "botw_phys_tick.h"        /* Havok deactivation pacing and slow-body class scaling */

enum {   /* the veneer block, in bytes from its start */
    BW2_BLEND = 0, BW2_BLEND_WORDS = 7,           /* patch_blend_first_step */
    BW2_SOUND = 32, BW2_SOUND_WORDS = 5,          /* patch_sound_frame */
    BW2_ARROW = 64, BW2_ARROW_WORDS = 5,          /* patch_arrow_gravity */
    BW2_ANGLE = 96, BW2_ANGLE_WORDS = 14,         /* patch_platform_angle */
    BW2_EMIT = 160, BW2_EMIT_WORDS = 10,          /* patch_emit_wait */
    BW2_POUCH = 208, BW2_POUCH_WORDS = 18,        /* bw2_patch_pouch */
    BW2_FOV = 288, BW2_FOV_WORDS = 11,            /* bw2_patch_fov */
    BW2_PHYS_WORLD_ST = 336, BW2_PHYS_WORLD_WORDS = 9,    /* bw2_patch_phys_tick: ST world step (336..372) */
    BW2_PHYS_WORLD_MT = 372,                              /* bw2_patch_phys_tick: MT world step (372..408) */
    BW2_PHYS_BODY_FREE = 408, BW2_PHYS_BODY_WORDS = 27,   /* bw2_patch_phys_tick: unconstrained bodies (408..516) */
    BW2_PHYS_BODY_CONSTR = 516,                           /* bw2_patch_phys_tick: constrained bodies (516..624) */
    BW2_VENEERS = 624,
    BW2_MOUSE = 640, BW2_MOUSE_WORDS = 84,        /* bw2_patch_mouse_camera (640..976) */
    BW2_FONT_TYPING = 976, BW2_FONT_TYPING_WORDS = 27,   /* bw2_patch_font_size: typewriter speed (976..1084) */
    BW2_CAPTURE = 1088, BW2_CAPTURE_WORDS = 33,          /* bw2_patch_capture_res: UI capture A+B (1088..1220) */
    BW2_VENEERS_ALL = BW2_CAPTURE + BW2_CAPTURE_WORDS * 4,
    /* 1280..1535 reserved for zeldaVR (bw2_vr.h). */
    BW2_BENCH_CAM = 1536, BW2_BENCH_CAM_WORDS = 30,      /* bw2_patch_bench_cam: survey-only LookAt+FOV (1536..1656) */
    BW2_BENCH_CAM_DATA = 0x200,                          /* data page +0x200..+0x26f (112-byte survey camera block) */
    BW2_PICKED_TAIL = 80,                         /* botw_picked.h: 5 x 16-byte jump pads at end - 80..end (1792..1872) */
};
_Static_assert(BW2_BLEND + BW2_BLEND_WORDS * 4 <= BW2_SOUND && BW2_SOUND + BW2_SOUND_WORDS * 4 <= BW2_ARROW &&
               BW2_ARROW + BW2_ARROW_WORDS * 4 <= BW2_ANGLE && BW2_ANGLE + BW2_ANGLE_WORDS * 4 <= BW2_EMIT &&
               BW2_EMIT + BW2_EMIT_WORDS * 4 <= BW2_POUCH && BW2_POUCH + BW2_POUCH_WORDS * 4 <= BW2_FOV &&
               BW2_FOV + BW2_FOV_WORDS * 4 <= BW2_PHYS_WORLD_ST &&
               BW2_PHYS_WORLD_ST + BW2_PHYS_WORLD_WORDS * 4 <= BW2_PHYS_WORLD_MT &&
               BW2_PHYS_WORLD_MT + BW2_PHYS_WORLD_WORDS * 4 <= BW2_PHYS_BODY_FREE &&
               BW2_PHYS_BODY_FREE + BW2_PHYS_BODY_WORDS * 4 <= BW2_PHYS_BODY_CONSTR &&
               BW2_PHYS_BODY_CONSTR + BW2_PHYS_BODY_WORDS * 4 <= BW2_VENEERS, "bw2 veneers overlap");
_Static_assert(BW2_MOUSE >= BW2_VENEERS && (BW2_MOUSE & 15) == 0 &&
               BW2_MOUSE + BW2_MOUSE_WORDS * 4 <= BW2_FONT_TYPING &&
               (BW2_FONT_TYPING & 15) == 0 &&
               BW2_FONT_TYPING + BW2_FONT_TYPING_WORDS * 4 <= BW2_CAPTURE &&
               (BW2_CAPTURE & 15) == 0 &&
               BW2_VENEERS_ALL <= 1264 && BW2_VENEERS_ALL <= 1872 - BW2_PICKED_TAIL,
               "bw2 font/capture veneers must follow mouse camera and end by 1264, before the 80-byte picked-object tail");
_Static_assert(BW2_BENCH_CAM >= 1536 && (BW2_BENCH_CAM & 15) == 0 &&
               BW2_BENCH_CAM + BW2_BENCH_CAM_WORDS * 4 <= 1872 - BW2_PICKED_TAIL,
               "bw2 bench-cam veneer must stay in 1536..1792 (after VR 1280..1535, before picked tail 1792..1872)");
#define BW2_COUNT(a) ((unsigned)(sizeof(a) / sizeof *(a)))
#define BW2_NOP 0xd503201fu

static int bw2_off(const char *name) { const char *e = getenv(name); return e && !strcmp(e, "0"); }

/* The real-time step: ksys::VFR::calc (1.9.0 main+0x151d484) joins its ratio paths at main+0x13cc988, where x9 is free
   (set again at main+0x13cc9a8) and the flags are not read again: the store of s1 to the ratio (+0x3c) now runs every
   frame with the page's. Without it the Edition advances 1/60 s per presented frame, at about 130 frames a second more
   than twice too fast. Two sums use the interval itself (max(interval, 1) * 0.5): a fade and the UI's animation step;
   they take the ratio too. Held buttons count frames, 1.0 a frame, with the Switch 1 game's delays: they count the
   ratio, so a delay is the Switch 1's in real time. */
static void bw2_patch_realtime(Module *m, uint64_t page) {
    const uintptr_t b = (uintptr_t)m->base;
    const EditionWord words[] = {
        {0x13cc988, 0x1e202020 /* fcmp s1, s0 */, edition_adrp(9, b + 0x13cc988, b + page)},
        {0x13cc98c, 0x3900a268 /* strb w8, [x19, #0x28] */, 0x3900a268},
        {0x13cc990, 0x54000040 /* b.eq main+0x13cc998 */, 0xbd400121 /* ldr s1, [x9]: the ratio */},
        {0x13cc994, 0xbd003e61 /* str s1, [x19, #0x3c] */, 0xbd003e61},
        {0x13cc9a8, 0xf9405a69 /* ldr x9, [x19, #0xb0] */, 0xf9405a69},
        /* the fade (1.9.0 main+0x125f118) */
        {0xf36900, 0x1e230000 /* ucvtf s0, w0 */, edition_adrp(8, b + 0xf36900, b + page)},
        {0xf36904, 0x1e2c1001 /* fmov s1, #0.5 */, 0xbd400100 /* ldr s0, [x8] */},
        {0xf36908, 0xb0004388 /* adrp x8, main+0x17a7000 */, 0xb0004388},
        {0xf3690c, 0x1e210800 /* fmul s0, s0, s1 */, BW2_NOP},
        {0xf36910, 0xbd47d101 /* ldr s1, [x8, #0x7d0] */, 0xbd47d101},
        /* the UI's animation step (1.9.0 main+0x1280ecc) */
        {0xf59070, 0x1e230000 /* ucvtf s0, w0 */, edition_adrp(9, b + 0xf59070, b + page)},
        {0xf59084, 0xf9400268 /* ldr x8, [x19] */, 0xf9400268},
        {0xf59088, 0x1e210800 /* fmul s0, s0, s1 */, 0xbd400120 /* ldr s0, [x9] */},
        {0xf5908c, 0xbd0b2100 /* str s0, [x8, #0xb20] */, 0xbd0b2100},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": frame-step code differs from verified 1.9.0");
    edition_write(m, words, BW2_COUNT(words));
    edition_frame_step_start(m, page);
    fprintf(stderr, "[totk] " EDITION_NAME " real-time frame step: the VFR ratio, one fade and the UI's animation step follow the measured frame time (TOTK_REALTIME=0: as shipped)\n");
}

/* sead::ControllerBase's held-button counts (1.9.0 main+0xeb0f78): s8, what a frame adds, is loaded once before the
   loop from a constant 1.0; it now comes from the page. */
static void bw2_patch_pad_repeat(Module *m, uint64_t page) {
    if (bw2_off("TOTK_PAD_REPEAT")) return;
    const uintptr_t b = (uintptr_t)m->base;
    const EditionWord words[] = {
        {0xb69760, 0xd0009948 /* adrp x8, main+0x1e93000 */, edition_adrp(8, b + 0xb69760, b + page)},
        {0xb69764, 0xaa1f03f5 /* mov x21, xzr */, 0xaa1f03f5},
        {0xb69768, 0xf9432d08 /* ldr x8, [x8, #0x658] */, BW2_NOP},
        {0xb69770, 0xbd400108 /* ldr s8, [x8] */, 0xbd400108},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": held-button code differs from verified 1.9.0");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": held buttons repeat by real time (TOTK_PAD_REPEAT=0: as shipped)\n");
}

/* Camera blends (1.9.0 main+0xc33730, #1266): a blend's first step is at least the one the console takes, here half a
   30 Hz frame (1.9.0: a whole one). A blend that has barely moved from 0 gave the game's camera a radius of 800 m. x19
   is the timer (progress at +0x14), s9 a whole frame's step, s0 the ratio. */
static void bw2_patch_blend(Module *m, uint64_t stub) {
    if (bw2_off("TOTK_BLEND_FIRST_STEP")) return;
    const uint32_t code[BW2_BLEND_WORDS] = {
        0xbd401661,   /* ldr s1, [x19, #0x14] */
        0x1e202028,   /* fcmp s1, #0.0 */
        0x54000061,   /* b.ne +12 */
        0x1e2c1001,   /* fmov s1, #0.5 */
        0x1e214800,   /* fmax s0, s0, s1 */
        0x1e200921,   /* fmul s1, s9, s0 */
        edition_branch(stub + 24, 0x8c9f6c),
    };
    const EditionWord words[] = {
        {0x8c9ebc, 0xaa0003f3 /* mov x19, x0 */, 0xaa0003f3},
        {0x8c9ed0, 0xbd401660 /* ldr s0, [x19, #0x14] */, 0xbd401660},
        {0x8c9ee0, 0x1e202821 /* fadd s1, s1, s0 */, 0x1e202821},
        {0x8c9f58, 0x1e201829 /* fdiv s9, s1, s0 */, 0x1e201829},
        {0x8c9f68, 0x1e200921 /* fmul s1, s9, s0 */, edition_branch(0x8c9f68, stub)},
        {0x8c9f6c, 0x17ffffd9 /* b main+0x8c9ed0 */, 0x17ffffd9},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": camera blend code differs from verified 1.9.0");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": camera blend veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": camera blends start with the console's first step (TOTK_BLEND_FIRST_STEP=0: as shipped)\n");
}

/* The sound's frame (1.9.0 main+0x1551004, #145): the sound system takes the frame's length, at least 0.5 of a 30 Hz
   frame, the Edition's own frame. Above 60 the sound's clock ran fast. The floor is now the measured ratio when that is
   shorter (slow motion keeps the floor, as shipped). x8 and s2 are free: both are set before they are read again. */
static void bw2_patch_sound(Module *m, uint64_t page, uint64_t stub) {
    if (bw2_off("TOTK_SOUND_FRAME")) return;
    const uintptr_t b = (uintptr_t)m->base;
    const uint32_t code[BW2_SOUND_WORDS] = {
        edition_adrp(8, b + stub, b + page),
        0xbd400102,   /* ldr s2, [x8] */
        0x1e2c1001,   /* fmov s1, #0.5 */
        0x1e227821,   /* fminnm s1, s1, s2 */
        edition_branch(stub + 16, 0x1400fac),
    };
    const EditionWord words[] = {
        {0x1400fa4, 0x97b7f35e /* bl main+0x1fdd1c: the delta frame */, 0x97b7f35e},
        {0x1400fa8, 0x1e2c1001 /* fmov s1, #0.5 */, edition_branch(0x1400fa8, stub)},
        {0x1400fac, 0x1e212000 /* fcmp s0, s1 */, 0x1e212000},
        {0x1400fb0, 0x1e204c28 /* fcsel s8, s1, s0, mi */, 0x1e204c28},
        {0x1400fd8, 0xf0005908 /* adrp x8, main+0x1f23000 */, 0xf0005908},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": sound frame code differs from verified 1.9.0");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": sound frame veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": the sound's frame is the measured one above 60 frames a second (TOTK_SOUND_FRAME=0: as shipped)\n");
}

/* Arrows (1.9.0 main+0x5ee734, #144): a falling arrow's velocity takes its gravity once per update, with no time step.
   The Edition scales it by 0.46875 at interval 1 (two of its frames: 0.9375 of the Switch 1's); it is now 0.9375 * the
   ratio: 0.46875 at 60, the same a second at every frame rate. x8 and s3 are free: both are set before they are read. */
static void bw2_patch_arrow(Module *m, uint64_t page, uint64_t stub) {
    if (bw2_off("TOTK_ARROW_GRAVITY")) return;
    const uintptr_t b = (uintptr_t)m->base;
    const uint32_t code[BW2_ARROW_WORDS] = {
        edition_adrp(8, b + stub, b + page),
        0xbd400102,   /* ldr s2, [x8] */
        0x1e2dd003,   /* fmov s3, #0.9375 */
        0x1e230842,   /* fmul s2, s2, s3 */
        edition_branch(stub + 16, 0x25254c),
    };
    const EditionWord words[] = {
        {0x25253c, 0x7100041f /* cmp w0, #1 */, 0x7100041f},
        {0x252548, 0x1e2bd002 /* fmov s2, #0.46875 */, edition_branch(0x252548, stub)},
        {0x25254c, 0x1e220800 /* fmul s0, s0, s2 */, 0x1e220800},
        {0x252550, 0xbd410e83 /* ldr s3, [x20, #0x10c] */, 0xbd410e83},
        {0x252554, 0x1e220821 /* fmul s1, s1, s2 */, 0x1e220821},
        {0x252558, 0x1e220862 /* fmul s2, s3, s2 */, 0x1e220862},
        {0x252590, 0xf9404288 /* ldr x8, [x20, #0x80] */, 0xf9404288},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": arrow code differs from verified 1.9.0");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": arrow veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": arrows fall by real time (TOTK_ARROW_GRAVITY=0: as shipped)\n");
}

/* Moving platforms (1.9.0 main+0x12d57fc, #312): the turn left for a keyframed body is 2 acos(|w|), which reads a turn
   under about a milliradian as none; with short frames the body stands still, then jumps, and Link on it hops. The call
   takes 2 atan2(|xyz|, |w|) instead, through the game's own atan2f import (main+0x16606d0, GOT main+0x1e98050). The
   function's only other caller (main+0x11259dc) keeps the game's. */
static void bw2_patch_platforms(Module *m, uint64_t stub) {
    if (bw2_off("TOTK_KF_ANGLE")) return;
    const uint32_t code[BW2_ANGLE_WORDS] = {
        0x3dc00000,   /* ldr q0, [x0]: x, y, z, w */
        0x6e20dc01,   /* fmul v1.4s, v0.4s, v0.4s */
        0x7e30d822,   /* faddp s2, v1.2s */
        0x5e140423,   /* mov s3, v1.s[2] */
        0x1e232842,   /* fadd s2, s2, s3 */
        0x5e1c0401,   /* mov s1, v0.s[3] */
        0x1e20c021,   /* fabs s1, s1 */
        0x1e21c040,   /* fsqrt s0, s2 */
        0xa9bf7bfd,   /* stp x29, x30, [sp, #-16]! */
        0x910003fd,   /* mov x29, sp */
        edition_branch(stub + 40, 0x16606d0) | 0x80000000u,   /* bl atan2f */
        0xa8c17bfd,   /* ldp x29, x30, [sp], #16 */
        0x1e202800,   /* fadd s0, s0, s0 */
        0xd65f03c0,   /* ret */
    };
    const EditionWord words[] = {
        {0x1125f64, 0x3d800260 /* str q0, [x19] */, 0x3d800260},
        {0x1125f68, 0x97f98185 /* bl main+0xf8657c: hkQuaternion::getAngle */, edition_branch(0x1125f68, stub) | 0x80000000u},
        {0x1125f6c, 0x3dc007e1 /* ldr q1, [sp, #0x10] */, 0x3dc007e1},
        {0x1125f70, 0x1e200820 /* fmul s0, s1, s0 */, 0x1e200820},
        {0xf8657c, 0xfd400400 /* ldr d0, [x0, #8] */, 0xfd400400},
        {0xf865a0, 0x941b683c /* bl main+0x1660690: acosf */, 0x941b683c},
        {0x16606d0, 0x900041d0 /* adrp x16, main+0x1e98000 */, 0x900041d0},
        {0x16606d4, 0xf9402a11 /* ldr x17, [x16, #0x50]: atan2f */, 0xf9402a11},
        {0x16606dc, 0xd61f0220 /* br x17 */, 0xd61f0220},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": moving platform code differs from verified 1.9.0");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": moving platform veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": moving platforms keep small turns (TOTK_KF_ANGLE=0: as shipped)\n");
}

/* Particle emitters (1.9.0 main+0x4ee64, #2506; game_patches_botw.c patch_emit_wait has the measurements): an attempt
   that emits nothing clears the emitter's counter, so the next comes one rendered frame late. It now keeps what it had
   over the interval and waits one console frame of real time: counter = min(counter - interval, 2 step) + step - step of
   the console's frame, which is step / (2 ratio) here (1.9.0: step / ratio). s0 is the counter, s1 the interval, s8 the
   step, x24 the counter's address; only the epilogue follows. */
static void bw2_patch_emitters(Module *m, uint64_t page, uint64_t stub) {
    if (bw2_off("TOTK_EMIT_WAIT")) return;
    const uintptr_t b = (uintptr_t)m->base;
    const uint32_t code[BW2_EMIT_WORDS] = {
        0x1e213800,   /* fsub s0, s0, s1 */
        0x1e282901,   /* fadd s1, s8, s8 */
        0x1e215800,   /* fmin s0, s0, s1 */
        edition_adrp(8, b + stub + 12, b + page),
        0xbd400901,   /* ldr s1, [x8, #8]: the interval, 2 ratio */
        0x1e211901,   /* fdiv s1, s8, s1 */
        0x1e213901,   /* fsub s1, s8, s1 */
        0x1e212800,   /* fadd s0, s0, s1 */
        0xbd000300,   /* str s0, [x24] */
        edition_branch(stub + 36, 0x52078),
    };
    const EditionWord words[] = {
        {0x51d68, 0x1e204008 /* fmov s8, s0 */, 0x1e204008},
        {0x51e74, 0xbd400020 /* ldr s0, [x1] */, 0xbd400020},
        {0x51e7c, 0xaa0103f8 /* mov x24, x1 */, 0xaa0103f8},
        {0x51e80, 0xbd400061 /* ldr s1, [x3] */, 0xbd400061},
        {0x51e84, 0x1e212000 /* fcmp s0, s1 */, 0x1e212000},
        {0x51e88, 0x5400008a /* b.ge main+0x51e98 */, 0x5400008a},
        {0x51e8c, 0x1e282800 /* fadd s0, s0, s8 */, 0x1e282800},
        {0x51f24, 0x1e38005a /* fcvtzs w26, s2 */, 0x1e38005a},
        {0x51f2c, 0x34000a5a /* cbz w26, main+0x52074 */, 0x34000a5a},
        {0x51f38, 0x1e213809 /* fsub s9, s0, s1 */, 0x1e213809},
        {0x51f78, 0x1e282920 /* fadd s0, s9, s8 */, 0x1e282920},
        {0x52074, 0xb900031f /* str wzr, [x24] */, edition_branch(0x52074, stub)},
        {0x52078, 0x17fffff7 /* b main+0x52054 */, 0x17fffff7},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": particle emitter code differs from verified 1.9.0");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": particle emitter veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": particle emitters wait by real time (TOTK_EMIT_WAIT=0: as shipped)\n");
}

/* The sun shadow map at 2048 per cascade (botw_shadow_res.h; TOTK_SHADOW_RES=2048 or shadows.txt, off by default):
   the cascade controller (main+0xf26550, 1.9.0's main+0x124ee70) fills its five-level 16-bit table at +0x44 with
   {480, 1080, 1080, 1440, 2048} (level 4 at main+0xf265f8; levels 0-3 packed into x8 at main+0xf26600..0xf2660c).
   Docked play uses level 3 (1440x1440, three Depth16Unorm layers + half-size copy = 15.55 MiB vs 30.00 MiB at 2048,
   +14.45 MiB; the GPU heap grows by SHADOW_RES_HEAP_MIB = 48 MiB in bw2_canvas.h). */
static struct shadow_res_state g_bw2_shadow;
static _Atomic int g_bw2_shadow_saved;
static pthread_once_t g_bw2_shadow_once = PTHREAD_ONCE_INIT;
static void bw2_shadow_res_init(void) {
    char word[32];
    int have = runtime_setting_word("shadows.txt", word, sizeof word);
    g_bw2_shadow = shadow_res_start(getenv("TOTK_SHADOW_RES"), have ? word : NULL);
    atomic_store_explicit(&g_bw2_shadow_saved, g_bw2_shadow.saved, memory_order_release);
}
static void bw2_shadow_res_read(void) { pthread_once(&g_bw2_shadow_once, bw2_shadow_res_init); }
static int bw2_shadow_res_wanted(void) { bw2_shadow_res_read(); return g_bw2_shadow.applied != 0; }
static void bw2_patch_shadow_res(Module *m) {
    const char *env = getenv("TOTK_SHADOW_RES");
    bw2_shadow_res_read();
    if (g_bw2_shadow.bad && g_bw2_shadow.from == SHADOW_FROM_ENV)
        fprintf(stderr, "[totk] " EDITION_NAME " TOTK_SHADOW_RES=%s: not 0 or 2048; shadows as shipped\n", env);
    if (g_bw2_shadow.bad && g_bw2_shadow.from == SHADOW_FROM_FILE)
        fprintf(stderr, "[totk] " EDITION_NAME " shadows.txt: not off or 2048; shadows as shipped\n");
    unsigned w = 0, h = 0;
    if (g_bw2_shadow.applied && !runtime_output_res(&w, &h)) {
        g_bw2_shadow.applied = 0;
        fprintf(stderr, "[totk] " EDITION_NAME " sun shadow map as shipped: the 2048 one needs the larger heaps that TOTK_OUTPUT_RES=0 turns off\n");
    }
    if (!g_bw2_shadow.applied) {
        fprintf(stderr, "[totk] " EDITION_NAME " sun shadow map as shipped (480/1080/1080/1440 per level; TOTK_SHADOW_RES=2048 or shadows.txt for 2048)\n");
        return;
    }
    const EditionWord words[] = {
        {0xf265f8, 0x52810008u /* mov w8, #2048 */, 0x52810008u},
        {0xf265fc, 0x79009a68u /* strh w8, [x19, #0x4c] */, 0x79009a68u},
        {0xf26600, 0xd2803c08u /* mov x8, #480 */, shadow_res_word(0)},
        {0xf26604, 0xf2a08708u /* movk x8, #1080, lsl #16 */, shadow_res_word(1)},
        {0xf26608, 0xf2c08708u /* movk x8, #1080, lsl #32 */, shadow_res_word(2)},
        {0xf2660c, 0xf2e0b408u /* movk x8, #1440, lsl #48 */, shadow_res_word(3)},
        {0xf26610, 0xf8044268u /* stur x8, [x19, #0x44] */, 0xf8044268u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": sun shadow cascade code differs from verified 1.9.0");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME " sun shadow map 2048 per cascade (shipped 480/1080/1080/1440; from %s)\n",
            g_bw2_shadow.from == SHADOW_FROM_ENV ? "TOTK_SHADOW_RES" : "shadows.txt");
}
int runtime_shadow_res_available(void) { return 1; }
int runtime_shadow_res_locked(void) { return getenv("TOTK_SHADOW_RES") != NULL; }
int runtime_shadow_res_saved(void) { bw2_shadow_res_read(); return atomic_load_explicit(&g_bw2_shadow_saved, memory_order_acquire); }
void runtime_shadow_res_save(int size) {
    bw2_shadow_res_read();
    int saved = size > 0 ? (int)SHADOW_RES_SIZE : 0;
    atomic_store_explicit(&g_bw2_shadow_saved, saved, memory_order_release);
    runtime_setting_save("shadows.txt", saved ? "2048" : "off", "sun shadow size");
}

#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"   /* mfx_target_pack: 4K + MetalFX's fixed 5K output */
#include "bw2_canvas.h"   /* the settings panel's resolution (bw2_patch_canvas) */

/* The settings panel's picture ratio (botw_aspect.h), as 1.9.0's: the main camera singleton (made at main+0xdb6934, 1.9.0's
   main+0x10ed664: the same 0x208-byte object with views at +0x28 and +0x118 and their projections at +0x10) and its
   update main+0xdb6d6c, 1.9.0's main+0x10eda5c, whose 13 words from main+0xdb6df0 are 1.9.0's word for word. The UI's
   draws: nvn_obj.h. */
#define UW_CAMERA_SINGLETON 0x1f26c30
#define UW_PERSPECTIVE_VTABLE 0x1dc3978
#include "botw_aspect.h"
enum { BW2_UW_WRITER = 0xdb6df0, BW2_PAGE_ASPECT = 40 };
_Static_assert(BW2_PAGE_ASPECT >= BW2_PAGE_REQUEST + 8, "bw2 data page: the picture ratio overlaps the canvas's");
static void botw_aspect_writer(Module *m) {
    const uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, b = (uintptr_t)m->base;
    const EditionWord words[] = {
        {BW2_UW_WRITER +  0, 0xbd406e80, 0x39006276 /* strb w22, [x19, #0x18]   dirty */},
        {BW2_UW_WRITER +  4, 0x39006276, 0x294da688 /* ldp w8, w9, [x20, #0x6c] near, far */},
        {BW2_UW_WRITER +  8, 0xbd00aa60, 0x29152668 /* stp w8, w9, [x19, #0xa8] */},
        {BW2_UW_WRITER + 12, 0xbd407280, 0x2d4806a0 /* ldp s0, s1, [x21, #0x40] the layer rectangle */},
        {BW2_UW_WRITER + 16, 0x39006276, 0x2d470ea2 /* ldp s2, s3, [x21, #0x38] */},
        {BW2_UW_WRITER + 20, 0xbd00ae60, 0x1e233821 /* fsub s1, s1, s3 */},
        {BW2_UW_WRITER + 24, 0x2d4806a0, 0x1e223800 /* fsub s0, s0, s2 */},
        {BW2_UW_WRITER + 28, 0x2d470ea2, 0x1e211800 /* fdiv s0, s0, s1          the game's ratio */},
        {BW2_UW_WRITER + 32, 0x39006276, edition_adrp(8, b + BW2_UW_WRITER + 32, b + page)},
        {BW2_UW_WRITER + 36, 0x1e233821, 0xbd400101 | (BW2_PAGE_ASPECT / 4) << 10 /* ldr s1, [x8, #40] ours, 0.0 = none */},
        {BW2_UW_WRITER + 40, 0x1e223800, 0x1e202028 /* fcmp s1, #0.0 */},
        {BW2_UW_WRITER + 44, 0x1e211800, 0x1e201c20 /* fcsel s0, s1, s0, ne */},
        {BW2_UW_WRITER + 48, 0xbd00c260, 0xbd00c260 /* str s0, [x19, #0xc0]     the ratio */},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": camera ratio code differs from verified 1.9.0");
    edition_write(m, words, BW2_COUNT(words));
    g_uw_word = (_Atomic uint32_t *)(void *)(m->base + page + BW2_PAGE_ASPECT);
}

/* The pouch's Link. 1.9.0 draws him into a picture the UI shows; the NS2 edition draws him over the menu's background as
   a scene of the whole canvas, with a camera of his own (made at main+0x9e768c: 30 degrees, 16:9, its centre 0.295 of the
   picture's width to the side), so the present stretched him. Every frame main+0x9ea920 writes that camera's centre and
   ends in the angle's setter (s0 the angle, x0 the projection: ratio +0xb0, centre +0xb4 / +0xb8 in picture sizes). It
   now also takes the picture's ratio, and the centre and the angle that put him where the menu's 16:9 is
   (totk_ui_squeeze.h): wider than 16:9 the centre's x shrinks, below it the angle grows and the centre's y shrinks. The
   angle is scaled where its tangent should be: 0.6% too large at 16:10. With no ratio picked all are the game's own. */
static void bw2_patch_pouch(Module *m, uint64_t page, uint64_t stub) {
    const uintptr_t b = (uintptr_t)m->base;
    const uint32_t code[BW2_POUCH_WORDS] = {
        edition_adrp(8, b + stub, b + page),
        0xbd400101 | (BW2_PAGE_ASPECT / 4) << 10,   /* ldr s1, [x8, #40]: the ratio, 0.0 = none */
        0x5291c729, 0x72a7fc69,   /* w9 = 16 / 9 */
        0x1e270122,   /* fmov s2, w9 */
        0x1e202028,   /* fcmp s1, #0.0 */
        0x1e22cc21,   /* fcsel s1, s1, s2, gt */
        0xbd00b001,   /* str s1, [x0, #0xb0] */
        0x2d569003,   /* ldp s3, s4, [x0, #0xb4] */
        0x1e2e1005,   /* fmov s5, #1.0 */
        0x1e211842,   /* fdiv s2, s2, s1: 16:9 over the ratio */
        0x1e257841,   /* fminnm s1, s2, s5 */
        0x1e256842,   /* fmaxnm s2, s2, s5 */
        0x1e210863,   /* fmul s3, s3, s1 */
        0x1e221884,   /* fdiv s4, s4, s2 */
        0x2d169003,   /* stp s3, s4, [x0, #0xb4] */
        0x1e220800,   /* fmul s0, s0, s2 */
        edition_branch(stub + 68, 0xb6d230),
    };
    const EditionWord words[] = {
        {0x9e768c, 0x9406172e /* bl main+0xb6d344: near, far, angle, ratio */, 0x9406172e},
        {0x9eac98, 0xa94a2269 /* ldp x9, x8, [x19, #0xa0] */, 0xa94a2269},
        {0x9eac9c, 0xbd407920 /* ldr s0, [x9, #0x78] */, 0xbd407920},
        {0x9eaca0, 0xbd00b500 /* str s0, [x8, #0xb4] */, 0xbd00b500},
        {0x9eaca4, 0xbd407d20 /* ldr s0, [x9, #0x7c] */, 0xbd407d20},
        {0x9eacac, 0x39002109 /* strb w9, [x8, #8]   dirty */, 0x39002109},
        {0x9eacb0, 0xbd00b900 /* str s0, [x8, #0xb8] */, 0xbd00b900},
        {0x9eacb4, 0xa94a0268 /* ldp x8, x0, [x19, #0xa0] */, 0xa94a0268},
        {0x9eacbc, 0xbd407500 /* ldr s0, [x8, #0x74] */, 0xbd407500},
        {0x9eacc8, 0x1406095a /* b main+0xb6d230     the angle */, edition_branch(0x9eacc8, stub)},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": pouch camera code differs from verified 1.9.0");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": pouch camera veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
}

/* Real-time field of view scaling (botw_fov.h; TOTK_FOV_SCALE, graphics-fov.txt): the main camera's update
   (main+0xdb6d6c) loads the vertical FOV (radians, [x20, #0x74]) at main+0xdb6de8 and passes it to sead's
   PerspectiveProjection::setFovy (main+0xb6d230, storing s0 at [x0, #0xa0] at main+0xb6d248). The load branches to
   a veneer in the patch-area tail that records the game's FOV at data page +0x4c and reads the factor at +0x48 once.
   At 1.0x the arithmetic is skipped so setFovy gets the game's word bit for bit; otherwise fmin(FOV * factor, 2.875)
   in single precision (NaN preserved). x8 and s2 are caller-saved and overwritten before any read after setFovy (with
   or without botw_aspect_writer at main+0xdb6df0); NZCV is untouched. */
enum { BW2_FOV_SITE = 0xdb6de8, BW2_FOV_BACK = 0xdb6dec };
_Static_assert(FOV_FACTOR_SLOT >= BW2_PAGE_ASPECT + 4, "bw2 data page: FOV overlaps the picture ratio");
static _Atomic(_Atomic uint32_t *) g_bw2_fov_factor;
static _Atomic(const _Atomic uint32_t *) g_bw2_fov_game;
static _Atomic double g_bw2_fov_k = 1.0;
static _Atomic int g_bw2_fov_available;

static void bw2_patch_fov(Module *m, uint64_t page, uint64_t stub) {
    double init_k = 1.0;
    const char *env = getenv("TOTK_FOV_SCALE"); char word[32];
    if (env && *env) {
        double k = fov_parse_env(env);
        if (k) init_k = k;
        else fprintf(stderr, "[totk] " EDITION_NAME " TOTK_FOV_SCALE=%s: not 0.5 to 2; the game's field of view\n", env);
    } else if (runtime_setting_word("graphics-fov.txt", word, sizeof word)) {
        int v = fov_parse_file(word);
        if (v > 0) init_k = v / 100.0;
        else fprintf(stderr, "[totk] " EDITION_NAME " graphics-fov.txt: not 50 to 200; the game's field of view\n");
    }
    uint32_t bits;
    if (!fov_factor_bits(init_k, &bits)) { init_k = 1.0; fov_factor_bits(1.0, &bits); }
    const uintptr_t b = (uintptr_t)m->base;
    const uint32_t code[BW2_FOV_WORDS] = {
        0xbd407680u,                                   /* ldr s0, [x20, #0x74]: the camera's vertical FOV */
        edition_adrp(8, b + stub + 4, b + page),       /* adrp x8, <data page> */
        0xbd000100u | ((FOV_GAME_SLOT / 4) << 10),     /* str s0, [x8, #0x4c]: kept for the log */
        0xb9400108u | ((FOV_FACTOR_SLOT / 4) << 10),   /* ldr w8, [x8, #0x48]: the factor, read once */
        0x1e270102u,                                   /* fmov s2, w8 */
        0x52091908u,                                   /* eor w8, w8, #0x3f800000: 0 when it is 1.0 */
        0x34000088u,                                   /* cbz w8, +16: 1x, the game's word bit for bit */
        0x1e220800u,                                   /* fmul s0, s0, s2 */
        0x1e20f002u,                                   /* fmov s2, #2.875 */
        0x1e225800u,                                   /* fmin s0, s0, s2: a NaN stays a NaN */
        edition_branch(stub + 40, BW2_FOV_BACK),       /* b main+0xdb6dec: the setFovy call */
    };
    const EditionWord words[] = {
        {0xdb6de0, 0x39006276u /* strb w22, [x19, #0x18] */, 0x39006276u},
        {0xdb6de4, 0xbd00ca60u /* str s0, [x19, #0xc8] */, 0xbd00ca60u},
        {BW2_FOV_SITE, 0xbd407680u /* ldr s0, [x20, #0x74] */, edition_branch(BW2_FOV_SITE, stub)},
        {BW2_FOV_BACK, 0x97f6d911u /* bl main+0xb6d230: setFovy */, 0x97f6d911u},
        {0xb6d248, 0xbd00a000u /* str s0, [x0, #0xa0]: setFovy stores fovy */, 0xbd00a000u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": field of view code differs from verified 1.9.0");
    for (unsigned i = FOV_FACTOR_SLOT; i < FOV_GAME_SLOT + 4; i++)
        if (m->base[page + i]) runtime_fail(EDITION_NAME ": field of view data page slot in use");
    atomic_store_explicit((_Atomic uint32_t *)(void *)(m->base + page + FOV_FACTOR_SLOT), bits, memory_order_release);   /* first: no frame may read a factor of 0 */
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": field of view veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    atomic_store_explicit(&g_bw2_fov_k, init_k, memory_order_release);
    atomic_store_explicit(&g_bw2_fov_factor, (_Atomic uint32_t *)(void *)(m->base + page + FOV_FACTOR_SLOT), memory_order_release);
    atomic_store_explicit(&g_bw2_fov_game, (const _Atomic uint32_t *)(void *)(m->base + page + FOV_GAME_SLOT), memory_order_release);
    atomic_store_explicit(&g_bw2_fov_available, 1, memory_order_release);
    fprintf(stderr, "[totk] " EDITION_NAME ": field of view x%g (the main camera's vertical FOV at main+%#x), veneer +%#llx\n",
            init_k, BW2_FOV_SITE, (unsigned long long)stub);
}
int runtime_fov_available(void) { return atomic_load_explicit(&g_bw2_fov_available, memory_order_acquire); }
int runtime_fov_scale_locked(void) { const char *e = getenv("TOTK_FOV_SCALE"); return e && *e; }
double runtime_fov_scale(void) { return atomic_load_explicit(&g_bw2_fov_k, memory_order_acquire); }
void runtime_fov_scale_set(double k) {
    uint32_t bits;
    if (!fov_factor_bits(k, &bits)) {
        fprintf(stderr, "[totk] " EDITION_NAME " fovscale: x%g is not 0.5 to 2; x%g kept\n", k,
                atomic_load_explicit(&g_bw2_fov_k, memory_order_acquire));
        return;
    }
    atomic_store_explicit(&g_bw2_fov_k, k, memory_order_release);
    _Atomic uint32_t *factor = atomic_load_explicit(&g_bw2_fov_factor, memory_order_acquire);
    if (factor) atomic_store_explicit(factor, bits, memory_order_release);
    const _Atomic uint32_t *game = atomic_load_explicit(&g_bw2_fov_game, memory_order_acquire);
    uint32_t game_bits = game ? atomic_load_explicit(game, memory_order_relaxed) : 0;
    float now = 0, f = 0; memcpy(&now, &game_bits, 4); memcpy(&f, &bits, 4);
    fprintf(stderr, "[totk] " EDITION_NAME " fovscale: field of view x%g (the game's vertical FOV now %.1f degrees; %.1f with it, computed)\n",
            k, now * 57.29578f, fov_result(now, f) * 57.29578f);
}

/* Havok deactivation at the console's 30 fps pace (botw_phys_tick.h; TOTK_PHYS_TICK=0: as shipped):
   - main+0xfbfb6c (single-threaded world step, skip +0xfbfbc0) and main+0x1450f24 (multithreaded world step, skip
     +0x1450f78): advance hkpWorld +0x3ef only on steps completing a 1/30 s console frame (accumulated from page +0,
     where 1.0 = 30 Hz and 0.5 = 60 Hz), and scale deactivation classes 0, 1, 3, 4, 5 at hkpWorld +0x314 (+8 mult ^ r,
     +0xc sleep_speed * r) every step;
   - main+0xfc3124 (unconstrained body loop, x0 = hkpSolverInfo, x7 = hkpMotion, skip +0xfc3138) and main+0xfc4160
     (constrained body loop, x0 = hkpSolverInfo, x23 = hkpMotion, skip +0xfc4174): advance hkpMotion +0xd only when
     the world's current step ticked (read lock-free from data page +0x80; body veneers preserve all registers and NZCV);
   - main+0x142143c already scales class 2 (+0x35c = powf(0.968, s8), +0x360 = 0.05 * s8) every frame, so class 2 is
     skipped in botw_phys_tick (BOTW_PHYS_SKIP_CLASS_MASK) to avoid double-scaling, and main+0x1421464 (fmul s0, s8, s0)
     is NOP'd so class 2's m_positionSqrd (+0x364/+0x368) stays at the 30 fps 2 cm / 8 cm tolerances matching the paced
     check interval. */
_Static_assert(BOTW_PHYS_TICK_TABLE >= FOV_GAME_SLOT + 4, "bw2 data page: Havok tick table overlaps FOV");
static void bw2_patch_phys_tick(Module *m, uint64_t page, uint64_t block) {
    if (bw2_off("TOTK_PHYS_TICK")) {
        fprintf(stderr, "[totk] " EDITION_NAME ": Havok deactivation per rendered frame, as shipped (TOTK_PHYS_TICK=0)\n");
        return;
    }
    enum {
        WORLD_ST = 0xfbfb6cu, WORLD_ST_SKIP = 0xfbfbc0u,
        WORLD_MT = 0x1450f24u, WORLD_MT_SKIP = 0x1450f78u,
        BODY_FREE = 0xfc3124u, BODY_FREE_SKIP = 0xfc3138u,
        BODY_CONSTR = 0xfc4160u, BODY_CONSTR_SKIP = 0xfc4174u,
        CLASS2_POS_MUL = 0x1421464u,
    };
    const uint64_t v_st = block + BW2_PHYS_WORLD_ST, v_mt = block + BW2_PHYS_WORLD_MT;
    const uint64_t v_free = block + BW2_PHYS_BODY_FREE, v_constr = block + BW2_PHYS_BODY_CONSTR;
    const EditionWord words[] = {
        /* single-threaded world step deactivation counter (main+0xfbfb6c) */
        {0xfbfb68, 0xf9400a88u /* ldr x8, [x20, #0x10]: hkpWorld */, 0xf9400a88u},
        {WORLD_ST, 0x394fbd0au /* ldrb w10, [x8, #0x3ef] */, edition_branch(WORLD_ST, v_st)},
        {0xfbfb70, 0x11000549u /* add w9, w10, #1 */, 0x11000549u},
        {0xfbfb74, 0x1100154au /* add w10, w10, #5 */, 0x1100154au},
        {0xfbfb78, 0x390fbd09u /* strb w9, [x8, #0x3ef] */, 0x390fbd09u},
        {0xfbfb7c, 0x7200095fu /* tst w10, #7 */, 0x7200095fu},
        {0xfbfb80, 0x54000081u /* b.ne main+0xfbfb90 */, 0x54000081u},
        {0xfbfba4, 0x72000d3fu /* tst w9, #0xf */, 0x72000d3fu},
        {0xfbfba8, 0x540000c1u /* b.ne main+0xfbfbc0 */, 0x540000c1u},
        {0xfbfbb4, 0x390fbd1fu /* strb wzr, [x8, #0x3ef] */, 0x390fbd1fu},
        {WORLD_ST_SKIP, 0xf9400a88u /* ldr x8, [x20, #0x10] */, 0xf9400a88u},
        {0xfbfbc4, 0xd503201fu /* nop */, 0xd503201fu},
        /* multithreaded world step deactivation counter (main+0x1450f24) */
        {0x1450f20, 0xf9400a68u /* ldr x8, [x19, #0x10]: hkpWorld */, 0xf9400a68u},
        {WORLD_MT, 0x394fbd0au /* ldrb w10, [x8, #0x3ef] */, edition_branch(WORLD_MT, v_mt)},
        {0x1450f28, 0x11000549u /* add w9, w10, #1 */, 0x11000549u},
        {0x1450f2c, 0x1100154au /* add w10, w10, #5 */, 0x1100154au},
        {0x1450f30, 0x390fbd09u /* strb w9, [x8, #0x3ef] */, 0x390fbd09u},
        {0x1450f34, 0x7200095fu /* tst w10, #7 */, 0x7200095fu},
        {0x1450f38, 0x54000081u /* b.ne main+0x1450f48 */, 0x54000081u},
        {0x1450f5c, 0x72000d3fu /* tst w9, #0xf */, 0x72000d3fu},
        {0x1450f60, 0x540000c1u /* b.ne main+0x1450f78 */, 0x540000c1u},
        {0x1450f6c, 0x390fbd1fu /* strb wzr, [x8, #0x3ef] */, 0x390fbd1fu},
        {WORLD_MT_SKIP, 0xf9400a68u /* ldr x8, [x19, #0x10] */, 0xf9400a68u},
        {0x1450f80, 0xb9404909u /* ldr w9, [x8, #0x48] */, 0xb9404909u},
        /* unconstrained body deactivation check counter (main+0xfc3124) */
        {BODY_FREE, 0x394034f3u /* ldrb w19, [x7, #0xd] */, edition_branch(BODY_FREE, v_free)},
        {0xfc3128, 0x11000673u /* add w19, w19, #1 */, 0x11000673u},
        {0xfc312c, 0x390034f3u /* strb w19, [x7, #0xd] */, 0x390034f3u},
        {0xfc3130, 0x7200067fu /* tst w19, #3 */, 0x7200067fu},
        {0xfc3134, 0x540001c0u /* b.eq main+0xfc316c */, 0x540001c0u},
        {BODY_FREE_SKIP, 0x79401cf3u /* ldrh w19, [x7, #0xe] */, 0x79401cf3u},
        {0xfc316c, 0x72000e7fu /* tst w19, #0xf */, 0x72000e7fu},
        {0xfc3170, 0x54000940u /* b.eq main+0xfc3298 */, 0x54000940u},
        {0xfc3174, 0xaa1f03f3u /* mov x19, xzr */, 0xaa1f03f3u},
        {0xfc3194, 0x8b161416u /* add x22, x0, x22, lsl #5: x0 = hkpSolverInfo */, 0x8b161416u},
        /* constrained body deactivation check counter (main+0xfc4160) */
        {BODY_CONSTR, 0x394036f8u /* ldrb w24, [x23, #0xd] */, edition_branch(BODY_CONSTR, v_constr)},
        {0xfc4164, 0x11000718u /* add w24, w24, #1 */, 0x11000718u},
        {0xfc4168, 0x390036f8u /* strb w24, [x23, #0xd] */, 0x390036f8u},
        {0xfc416c, 0x7200071fu /* tst w24, #3 */, 0x7200071fu},
        {0xfc4170, 0x54000200u /* b.eq main+0xfc41b0 */, 0x54000200u},
        {BODY_CONSTR_SKIP, 0x79401ef8u /* ldrh w24, [x23, #0xe] */, 0x79401ef8u},
        {0xfc41b0, 0x72000f1fu /* tst w24, #0xf */, 0x72000f1fu},
        {0xfc41b4, 0x54000b00u /* b.eq main+0xfc4314 */, 0x54000b00u},
        {0xfc41b8, 0xaa1f03f8u /* mov x24, xzr */, 0xaa1f03f8u},
        {0xfc41d8, 0x8b1b141bu /* add x27, x0, x27, lsl #5: x0 = hkpSolverInfo */, 0x8b1b141bu},
        /* class 2 per-frame update (main+0x142143c): keep 0.02 m / 0.08 m position tolerances at 30 fps console size */
        {0x142144c, 0xbd035e80u /* str s0, [x20, #0x35c]: powf(0.968, s8) */, 0xbd035e80u},
        {0x142145c, 0xbd4d4d00u /* ldr s0, [x8, #0xd4c]: 0.02f */, 0xbd4d4d00u},
        {0x1421460, 0x1e210901u /* fmul s1, s8, s1: 0.05f * s8 */, 0x1e210901u},
        {CLASS2_POS_MUL, 0x1e200900u /* fmul s0, s8, s0 */, BW2_NOP},
        {0x142146c, 0xbd036281u /* str s1, [x20, #0x360] */, 0xbd036281u},
        {0x1421470, 0x1e200801u /* fmul s1, s0, s0: 0.02^2 */, 0x1e200801u},
        {0x1421474, 0xbd036681u /* str s1, [x20, #0x364] */, 0xbd036681u},
        {0x1421478, 0x1e221001u /* fmov s1, #4.0 */, 0x1e221001u},
        {0x142147c, 0x1e210800u /* fmul s0, s0, s1: 0.08 */, 0x1e210800u},
        {0x1421480, 0x1e200800u /* fmul s0, s0, s0: 0.08^2 */, 0x1e200800u},
        {0x1421484, 0xbd036a80u /* str s0, [x20, #0x368] */, 0xbd036a80u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": Havok deactivation code differs from verified 1.9.0");
    for (size_t i = 0; i < BOTW_PHYS_WORLDS * sizeof(BotwPhysTickSlot); i++)
        if (m->base[page + BOTW_PHYS_TICK_TABLE + i]) runtime_fail(EDITION_NAME ": Havok deactivation data-page table in use");

    g_botw_phys_step_data = frame_step_data;
    g_botw_phys_table = g_botw_phys_slots64;
    g_botw_phys_table_len = BOTW_PHYS_TRACKED;
    botw_phys_tick_reset();
    g_botw_phys_tick_fn = runtime_hle_wrap_named((void *)botw_phys_tick, "bw2_phys_tick");
    const uint64_t tramp = (uintptr_t)botw_phys_tick_trampoline;
    atomic_store_explicit((_Atomic uint64_t *)(void *)(m->base + page + BOTW_PHYS_TICK_TABLE),
                          (uint64_t)(uintptr_t)g_botw_phys_slots64, memory_order_release);
    atomic_store_explicit((_Atomic uint64_t *)(void *)(m->base + page + BOTW_PHYS_TICK_TABLE + 8),
                          tramp, memory_order_release);

    const uintptr_t b = (uintptr_t)m->base;
    const struct { uint64_t site, skip, v; } worlds[2] = {
        {WORLD_ST, WORLD_ST_SKIP, v_st},
        {WORLD_MT, WORLD_MT_SKIP, v_mt},
    };
    for (int s = 0; s < 2; s++) {
        const uint64_t v = worlds[s].v;
        const uint32_t code[BW2_PHYS_WORLD_WORDS] = {
            0xa9bf7bf0u,                                 /* stp  x16, x30, [sp, #-16]! */
            edition_adrp(16, b + v + 4, b + page),       /* adrp x16, <data page> */
            0xf9404610u,                                 /* ldr  x16, [x16, #0x88] (trampoline ptr) */
            0xd63f0200u,                                 /* blr  x16 */
            0xa8c17bf0u,                                 /* ldp  x16, x30, [sp], #16 */
            0x35000049u,                                 /* cbnz w9, .+8 */
            edition_branch(v + 24, worlds[s].skip),
            0x394fbd0au,                                 /* ldrb w10, [x8, #0x3ef] */
            edition_branch(v + 32, worlds[s].site + 4),
        };
        edition_place(m, v, code, sizeof code, EDITION_NAME ": Havok deactivation veneer space in use");
    }

    const struct { uint64_t site, skip, v; uint32_t orig_ldrb; } bodies[2] = {
        {BODY_FREE, BODY_FREE_SKIP, v_free, 0x394034f3u},
        {BODY_CONSTR, BODY_CONSTR_SKIP, v_constr, 0x394036f8u},
    };
    for (int s = 0; s < 2; s++) {
        const uint64_t v = bodies[s].v;
        const uint32_t code[BW2_PHYS_BODY_WORDS] = {
            0xa9be2be9u,                                 /* stp  x9, x10, [sp, #-32]! */
            0xa90133ebu,                                 /* stp  x11, x12, [sp, #16] */
            edition_adrp(9, b + v + 8, b + page),        /* adrp x9, <data page> */
            0xf9404129u,                                 /* ldr  x9, [x9, #0x80] (64-slot table ptr) */
            0x5280080bu,                                 /* mov  w11, #64        (BOTW_PHYS_TRACKED) */
            0xc8dffd2au,                                 /* loop: ldar x10, [x9] (acquire scan key) */
            0xcb00014au,                                 /* sub  x10, x10, x0    (x0 = hkpSolverInfo *) */
            0xb40000aau,                                 /* cbz  x10, found      (+20 -> +48) */
            0x91004129u,                                 /* add  x9, x9, #16 */
            0x5100056bu,                                 /* sub  w11, w11, #1 */
            0x35ffff6bu,                                 /* cbnz w11, loop       (-20 -> +20) */
            0x14000009u,                                 /* b    done            (+36 -> +80; x10 != 0) */
            0x9100212cu,                                 /* found: add x12, x9, #8 */
            0xc8dffd8au,                                 /* ldar x10, [x12]      (acquire seq1 = (gen<<1)|tick) */
            0x370000cau,                                 /* tbnz w10, #0, done   (+24 -> +80; tick==1 -> x10!=0) */
            0xc8dffd2bu,                                 /* ldar x11, [x9]       (acquire key) */
            0xc8dffd8cu,                                 /* ldar x12, [x12]      (acquire seq2) */
            0xca0c014au,                                 /* eor  x10, x10, x12   (0 iff seq1 == seq2) */
            0xcb00016bu,                                 /* sub  x11, x11, x0    (0 iff key == x0) */
            0xaa0b014au,                                 /* orr  x10, x10, x11   (0 iff seq1==seq2 && key==x0) */
            0xa94133ebu,                                 /* done: ldp x11, x12, [sp, #16] */
            0xb500006au,                                 /* cbnz x10, run_check  (+12 -> +96) */
            0xa8c22be9u,                                 /* ldp  x9, x10, [sp], #32 */
            edition_branch(v + 92, bodies[s].skip),      /* b    <skip> */
            0xa8c22be9u,                                 /* run_check: ldp x9, x10, [sp], #32 */
            bodies[s].orig_ldrb,                         /* ldrb w19/w24, [x7/x23, #0xd] */
            edition_branch(v + 104, bodies[s].site + 4), /* b    <site + 4> */
        };
        edition_place(m, v, code, sizeof code, EDITION_NAME ": Havok deactivation veneer space in use");
    }

    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": Havok deactivation paced at 30 fps console steps, slow-body damping and sleep speed scaled to the step (TOTK_PHYS_TICK=0: as shipped)\n");
}
#include "botw_mouse_camera.h"
_Static_assert(BW2_MOUSE_WORDS == BW2_MOUSE_CAMERA_VENEER_WORDS, "bw2 mouse camera veneer word count mismatch");
#include "botw_picked.h"
#include "bw2_font_capture.h"

_Static_assert(BW2_BENCH_CAM_DATA >= MOUSE_CAMERA_PAGE_OFFSET + sizeof(BotwMouseCameraPage) &&
               (BW2_BENCH_CAM_DATA & 15) == 0 && BW2_BENCH_CAM_DATA + 112 <= BW2_FONT_TABLE,
               "bw2 bench-cam data block must sit between mouse camera and font table");

/* Weak defaults for standalone unit tests that compile game_patches_ns2.c without world_survey.c;
   build/totk-native-bw2 links world_survey.c which provides strong definitions. */
__attribute__((weak)) uint8_t *runtime_bench_cam;
__attribute__((weak)) void runtime_survey_init(Module *m) { (void)m; }

/* Benchmark camera (survey sessions only, TOTK_SURVEY=1, macOS only):
   CameraState::updateViewMatrix (main+0xdb5760) saves x29/x30/x19, moves x19 = x0 (Camera*), calls the NaN/zero-up
   validator main+0xdb7508 at main+0xdb5774, then calls virtual doUpdateMatrix at main+0xdb5778..0xdb5788 (which
   computes the 3x4 view matrix at [x19+0x8] from float eye/at/up at [x19+0x38/+0x44/+0x50]) and tail-calls main+0xdb5708
   at main+0xdb579c (which updates MainCamera's PerspectiveProjection fovy from [x19+0x74]).
   Hooking main+0xdb5774 leaves main+0xdb5778..0xdb5788 untouched for VR and main+0xdb6de8..0xdb6e20 untouched for FOV/aspect.
   When runtime_bench_cam->active != 0 and x19 matches the selected main camera from [main+UW_CAMERA_SINGLETON], the stub
   writes eye/at/up (+0x38..+0x5b) and fovy (+0x74) before replaying bl 0xdb7508 and branching to 0xdb5778. */
enum { BW2_BENCH_CAM_SITE = 0xdb5774u };
static void bw2_patch_bench_cam(Module *m, uint64_t page, uint64_t block) {
    const char *survey = getenv("TOTK_SURVEY");
    if (getenv("TOTK_EXPORT_IOS") || !survey || strcmp(survey, "1")) return;
    const uint64_t stub = block + BW2_BENCH_CAM;
    const uintptr_t b = (uintptr_t)m->base;
    const uint32_t code[BW2_BENCH_CAM_WORDS] = {
        edition_adrp(8, b + stub + 0, b + page),
        0x91000108u | (BW2_BENCH_CAM_DATA << 10),                /* add   x8, x8, #0x200 */
        0x88dffd09u,                                             /* ldar  w9, [x8]: active? */
        0x34000309u,                                             /* cbz   w9, .done (+96 -> idx 27) */
        edition_adrp(9, b + stub + 16, b + (UW_CAMERA_SINGLETON & ~0xfffULL)),
        0xf9400129u | (((UW_CAMERA_SINGLETON & 0xfffu) / 8u) << 10), /* ldr x9, [x9, #0xc30]: manager */
        0xb40002a9u,                                             /* cbz   x9, .done (+84 -> idx 27) */
        0xb981052au,                                             /* ldrsw x10, [x9, #0x104]: selector.index */
        0x37f8026au,                                             /* tbnz  w10, #31, .done (+76 -> idx 27) */
        0x7100095fu,                                             /* cmp   w10, #2 */
        0x9a9f314au,                                             /* csel  x10, x10, xzr, lo */
        0x91042129u,                                             /* add   x9, x9, #0x108: selector.cameras */
        0xf86a7929u,                                             /* ldr   x9, [x9, x10, lsl #3]: selected */
        0xeb13013fu,                                             /* cmp   x9, x19 */
        0x540001a1u,                                             /* b.ne  .done (+52 -> idx 27) */
        0xf9402509u,                                             /* ldr   x9, [x8, #72]: eye.x, eye.y */
        0xf940290au,                                             /* ldr   x10, [x8, #80]: eye.z, at.x */
        0xf9402d0bu,                                             /* ldr   x11, [x8, #88]: at.y, at.z */
        0xf9001e69u,                                             /* str   x9, [x19, #0x38] */
        0xf900226au,                                             /* str   x10, [x19, #0x40] */
        0xf900266bu,                                             /* str   x11, [x19, #0x48] */
        0xf9401d09u,                                             /* ldr   x9, [x8, #56]: up.x, up.y */
        0xb940410au,                                             /* ldr   w10, [x8, #64]: up.z */
        0xf9002a69u,                                             /* str   x9, [x19, #0x50] */
        0xb9005a6au,                                             /* str   w10, [x19, #0x58] */
        0xb9406109u,                                             /* ldr   w9, [x8, #96]: fovy (rad) */
        0xb9007669u,                                             /* str   w9, [x19, #0x74] */
        0xaa1303e0u,                                             /* .done: mov x0, x19 */
        edition_branch(stub + 28 * 4, 0xdb7508u) | 0x80000000u,  /* bl    main+0xdb7508 */
        edition_branch(stub + 29 * 4, 0xdb5778u),                /* b     main+0xdb5778 */
    };
    const EditionWord words[] = {
        {0xdb5770, 0xaa0003f3u /* mov x19, x0 */, 0xaa0003f3u},
        {BW2_BENCH_CAM_SITE, 0x94000765u /* bl main+0xdb7508 */, edition_branch(BW2_BENCH_CAM_SITE, stub)},
        {0xdb578c, 0xaa1303e0u /* mov x0, x19 */, 0xaa1303e0u},
        {0xdb579c, 0x17ffffdbu /* b main+0xdb5708 */, 0x17ffffdbu},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": benchmark camera code differs from verified 1.9.0");
    if (stub + sizeof code > page - BW2_PICKED_TAIL || page + BW2_BENCH_CAM_DATA + 112 > m->size)
        runtime_fail(EDITION_NAME ": benchmark camera layout");
    for (unsigned i = 0; i < 112; i++)
        if (m->base[page + BW2_BENCH_CAM_DATA + i]) runtime_fail(EDITION_NAME ": benchmark camera data page slot in use");
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": benchmark camera veneer space in use");
    memset(m->base + page + BW2_BENCH_CAM_DATA, 0, 112);
    edition_write(m, words, BW2_COUNT(words));
    runtime_bench_cam = m->base + page + BW2_BENCH_CAM_DATA;
    fprintf(stderr, "[totk] " EDITION_NAME " benchmark camera: look-at and FOV override at main+%#x, stub +%#llx\n",
            BW2_BENCH_CAM_SITE, (unsigned long long)stub);
}

/* Pre-rendered movies (the memories, the intro; 30 WebM files in Movie/, all 1920x1080 at 30.000 fps): as in 1.9.0
   (game_patches_botw.c:2585), the movie player advances one movie frame per game frame, and MoviePlayer::start
   (main+0x12a6dc0) sets ksys::VFR's fixed interval to 2 (30 fps = 60/2, main+0x12a6fd4 -> bl main+0x13cc858) and
   clears it on stop (main+0x12a6ff0 -> bl main+0x13cc874). main+0x1f51f30 (.bss; GOT main+0x1e96bc0) holds the
   movie player singleton pointer (a 0x30-byte object whose +0x20 is the decoder and +0x28 its heap): createInstance
   (main+0x12a74d0) stores it at main+0x12a752c (str x19, [x21, #0xf30]), and destroyInstance (main+0x12a7544)
   clears it at main+0x12a7580 (str xzr, [x19, #0xf30]) after operator delete. While it is non-zero the frame pacing
   holds the game at 30 fps (hle_nvn.c game_hold_fps); shared/runtime/movie_host.c hands it every movie frame
   (MOVIE_PACE_DEFAULT 0). TOTK_MOVIE_30=0 turns the 30 fps hold off. */
enum { BW2_MOVIE_WORD = 0x1f51f30 };
static _Atomic(const uint8_t *) g_bw2_main;
static pthread_once_t g_bw2_movie_once = PTHREAD_ONCE_INIT;
static int g_bw2_movie_on;
static _Atomic int g_bw2_movie_was;
static void bw2_movie_init(void) {
    const char *e = getenv("TOTK_MOVIE_30");
    g_bw2_movie_on = !(e && !strcmp(e, "0"));
}
int runtime_game_fps_limit(void) {
    pthread_once(&g_bw2_movie_once, bw2_movie_init);
    const uint8_t *base = atomic_load_explicit(&g_bw2_main, memory_order_acquire);
    if (!g_bw2_movie_on || !base) return 0;
    uint64_t movie = atomic_load_explicit((const _Atomic uint64_t *)(const void *)(base + BW2_MOVIE_WORD), memory_order_relaxed);
    int active = movie != 0;
    if (atomic_load_explicit(&g_bw2_movie_was, memory_order_relaxed) != active &&
        atomic_exchange_explicit(&g_bw2_movie_was, active, memory_order_relaxed) != active)
        fprintf(stderr, "[botw] movie %s: frame pacing %s\n", active ? "starts" : "ends", active ? "held at 30 fps" : "back to normal");
    return active ? 30 : 0;
}

static void bw2_patches(Module *m) {
    runtime_survey_init(m);
    const uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (page + 0x4000 != m->size) runtime_fail(EDITION_NAME ": data page layout");
    if (BW2_MOVIE_WORD + 8 <= m->size) atomic_store_explicit(&g_bw2_main, m->base, memory_order_release);
    bw2_patch_canvas(m, page);
    const uint64_t block = edition_veneer_block(m, BW2_VENEERS_ALL);
    bw2_patch_font_size(m, page, block + BW2_FONT_TYPING);
    bw2_patch_capture_res(m, block + BW2_CAPTURE);
    bw2_patch_shadow_res(m);
    botw_aspect_install(m);
    bw2_patch_pouch(m, page, block + BW2_POUCH);
    bw2_patch_fov(m, page, block + BW2_FOV);
    bw2_patch_mouse_camera(m, page, block + BW2_MOUSE);
    bw2_patch_bench_cam(m, page, block);
    patch_picked(m);
    if (bw2_off("TOTK_REALTIME")) {   /* the others read the page the step fills */
        fprintf(stderr, "[totk] " EDITION_NAME " frame step as shipped (TOTK_REALTIME=0): one fixed step per frame\n");
        return;
    }
    bw2_patch_realtime(m, page);
    bw2_patch_pad_repeat(m, page);
    bw2_patch_blend(m, block + BW2_BLEND);
    bw2_patch_sound(m, page, block + BW2_SOUND);
    bw2_patch_arrow(m, page, block + BW2_ARROW);
    bw2_patch_platforms(m, block + BW2_ANGLE);
    bw2_patch_emitters(m, page, block + BW2_EMIT);
    bw2_patch_phys_tick(m, page, block);
}
