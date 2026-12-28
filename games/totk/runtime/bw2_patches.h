/* Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 (GAME_BOTW2): its game-code patches. Included once, by
   game_patches_ns2.c (the Switch 2 games' patch file), which calls bw2_patches() for the main module.

   The Edition is 1.9.0's code compiled again. Each site here is one game_patches_botw.c patches in 1.9.0, found by its
   shape and compared with it instruction by instruction (2026-12-16); every word is checked against the verified program
   before any is written. The Edition is made for 60 frames a second (frame ratio 0.5 where the Switch 1 game has 1.0),
   which changes three of them, said at each. Not taken:
   - the physics substeps (1.9.0's fixed six a frame): the Edition's step already runs at least six (main+0x1421398:
     max(6, round(6 * ratio)));
   - Havok's sleep counters (TOTK_PHYS_TICK): they advance once a frame, twice as often as on the Switch 1 at the
     Edition's own 60; above 60 they run faster still. Open.
   The Edition asks for the present interval in 87 places where 1.9.0 asks in 16: Nintendo's own adjustments for 60
   (interval 1). Of these only the arrows' gravity is added every frame and patched here; the rest stay as at 60.
   And as 1.9.0's patch_output_res, the settings panel's resolution (bw2_canvas.h).
   The veneers sit in the rewriter's patch-area tail, as Tears of the Kingdom NS2's (tk2_patches.h). No iOS build. */
#pragma once
#include "game_patches.h"
#include "runtime.h"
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

enum {   /* the veneer block, in bytes from its start */
    BW2_BLEND = 0, BW2_BLEND_WORDS = 7,      /* patch_blend_first_step */
    BW2_SOUND = 32, BW2_SOUND_WORDS = 5,     /* patch_sound_frame */
    BW2_ARROW = 64, BW2_ARROW_WORDS = 5,     /* patch_arrow_gravity */
    BW2_ANGLE = 96, BW2_ANGLE_WORDS = 14,    /* patch_platform_angle */
    BW2_EMIT = 160, BW2_EMIT_WORDS = 10,     /* patch_emit_wait */
    BW2_POUCH = 208, BW2_POUCH_WORDS = 18,   /* bw2_patch_pouch */
    BW2_FOV = 288, BW2_FOV_WORDS = 11,       /* bw2_patch_fov */
    BW2_VENEERS = 336,
};
_Static_assert(BW2_BLEND + BW2_BLEND_WORDS * 4 <= BW2_SOUND && BW2_SOUND + BW2_SOUND_WORDS * 4 <= BW2_ARROW &&
               BW2_ARROW + BW2_ARROW_WORDS * 4 <= BW2_ANGLE && BW2_ANGLE + BW2_ANGLE_WORDS * 4 <= BW2_EMIT &&
               BW2_EMIT + BW2_EMIT_WORDS * 4 <= BW2_POUCH && BW2_POUCH + BW2_POUCH_WORDS * 4 <= BW2_FOV &&
               BW2_FOV + BW2_FOV_WORDS * 4 <= BW2_VENEERS, "bw2 veneers overlap");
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

static void bw2_patches(Module *m) {
    const uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (page + 0x4000 != m->size) runtime_fail(EDITION_NAME ": data page layout");
    bw2_patch_canvas(m, page);
    bw2_patch_shadow_res(m);
    botw_aspect_install(m);
    const uint64_t block = edition_veneer_block(m, BW2_VENEERS);
    bw2_patch_pouch(m, page, block + BW2_POUCH);
    bw2_patch_fov(m, page, block + BW2_FOV);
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
}
