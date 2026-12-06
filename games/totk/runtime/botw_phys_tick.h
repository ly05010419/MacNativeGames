/* Breath of the Wild 1.9.0: Havok island deactivation at the console's 30 fps pace (TOTK_PHYS_TICK=0: as shipped; Mac only).
   Havok judges whether a rigid body has come to rest once per physics step, and the game runs one step per rendered frame:
     - a body's island sleeps after 6 checks in a row (every 4 steps; every 16 for the far check) within 2 cm (8 cm) of where
       it was: 24 steps = 0.8 s at 30 fps, 0.2 s at 120 fps, 0.07 s at 360 fps (hkpMotion +0xd counts checks; hkpWorld +0x3ef
       paces the world's check flags);
     - at the end of each step the solver damps slow bodies by a per-step multiplier and zeros velocities below the class's
       sleep speed (hkpWorld + 0x314, 6 classes x 0x20 bytes: +8 multiplier, +0xc sleep speed). At high fps a body starting
       from rest gains only gravity x dt (smaller by the frame ratio r) in one step, which falls below the 30 fps sleep speed
       and gets clamped back to 0 every frame — leaving stationary balls or hanging bridges (e.g. Synced Swing / Mogg Latan
       Shrine after shooting the rope) frozen in place.
   Cause and cure as found by Savage Wind Recomp (#398, runtime/hle/framepace.c rt_phys_tick): count 1/30 s console frames
   per physics world from the measured frame ratio (slow motion left out, clamped to <= 1 so <= 30 fps matches shipped),
   advance the world and body deactivation counters only on steps that complete a console frame, and scale each deactivation
   class's multiplier by powf(mult, r) and sleep speed by speed * r on every step. */
#ifndef BOTW_PHYS_TICK_H
#define BOTW_PHYS_TICK_H

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

enum {
    BOTW_PHYS_WORLDS = 8,
    BOTW_PHYS_SOLVER_INFO = 0x2b0,   /* hkpWorld -> hkpSolverInfo (handed to the body integration loops) */
    BOTW_PHYS_CLASSES = 0x314,       /* hkpWorld -> 6 deactivation classes, 0x20 bytes each */
    BOTW_PHYS_TICK_TABLE = 0x80,     /* data page +0x80: 8 x {uint64_t solver_info; uint64_t tick;} (128 bytes) */
};

typedef struct {
    _Atomic uint64_t solver_info;
    _Atomic uint64_t tick;
} BotwPhysTickSlot;

typedef struct {
    _Atomic uint64_t world;   /* 0 = free */
    float frames;             /* console frames accumulated since the last tick */
    float game[6][2];         /* original {multiplier, sleep_speed} per deactivation class */
    float put[6][2];          /* last scaled values written to hkpWorld */
    float put_r;              /* frame ratio those scaled values were computed for */
} BotwPhysWorld;

static BotwPhysWorld g_botw_phys_worlds[BOTW_PHYS_WORLDS];
static BotwPhysTickSlot *g_botw_phys_table;
static _Atomic uint64_t *g_botw_phys_step_data;

/* Target function pointer invoked by botw_phys_tick_trampoline (set to runtime_hle_wrap_named(botw_phys_tick, ...) in the
   runtime, or directly to botw_phys_tick in standalone native probes). Non-static so the inline asm symbol resolves cleanly. */
void *g_botw_phys_tick_fn;

static void botw_phys_tick_reset(void) {
    memset(g_botw_phys_worlds, 0, sizeof g_botw_phys_worlds);
    if (g_botw_phys_table) memset(g_botw_phys_table, 0, BOTW_PHYS_WORLDS * sizeof *g_botw_phys_table);
}

static int botw_phys_find_world(uint64_t world) {
    for (int i = 0; i < BOTW_PHYS_WORLDS; i++) {
        uint64_t w = atomic_load_explicit(&g_botw_phys_worlds[i].world, memory_order_acquire);
        if (w == world) return i;
        uint64_t none = 0;
        if (!w && atomic_compare_exchange_strong_explicit(&g_botw_phys_worlds[i].world, &none, world,
                                                          memory_order_acq_rel, memory_order_acquire))
            return i;
        if (!w && none == world) return i;
    }
    return -1;
}

static int botw_phys_tick(uint64_t world) {
    if (!world || !g_botw_phys_step_data) return 1;
    int slot = botw_phys_find_world(world);
    if (slot < 0) return 1;
    BotwPhysWorld *p = &g_botw_phys_worlds[slot];

    uint32_t lo = (uint32_t)atomic_load_explicit(g_botw_phys_step_data, memory_order_relaxed);
    float r;
    memcpy(&r, &lo, 4);
    if (!(r > 0.0f) || r > 1.0f) r = 1.0f;

    p->frames += r;
    int tick = p->frames >= 0.999f;
    if (tick) p->frames = fmaxf(p->frames - 1.0f, 0.0f);

    if (g_botw_phys_table) {
        atomic_store_explicit(&g_botw_phys_table[slot].tick, (uint64_t)(unsigned)tick, memory_order_release);
        if (atomic_load_explicit(&g_botw_phys_table[slot].solver_info, memory_order_relaxed) != world + BOTW_PHYS_SOLVER_INFO)
            atomic_store_explicit(&g_botw_phys_table[slot].solver_info, world + BOTW_PHYS_SOLVER_INFO, memory_order_release);
    }

    for (int i = 0; i < 6; i++) {
        float *m = (float *)(uintptr_t)(world + BOTW_PHYS_CLASSES + 0x20u * (unsigned)i + 8u);
        if (m[0] != p->put[i][0] || m[1] != p->put[i][1]) {
            p->game[i][0] = m[0];
            p->game[i][1] = m[1];
            p->put_r = 0.0f;
        }
        if (r == p->put_r) continue;
        m[0] = p->put[i][0] = (r == 1.0f) ? p->game[i][0] : powf(p->game[i][0], r);
        m[1] = p->put[i][1] = p->game[i][1] * r;
    }
    p->put_r = r;
    return tick;
}

#if defined(__aarch64__)
/* Host trampoline called by the phys_tick / phys_tick_mt veneers. Preserves every register (x0..x8, x10..x17, x19..x30,
   q0..q31, NZCV) and returns botw_phys_tick(x8) in w9. */
extern void botw_phys_tick_trampoline(void);
__asm__(
    ".text\n"
    ".p2align 2\n"
    "_botw_phys_tick_trampoline:\n"
    "sub sp, sp, #672\n"
    "stp x29, x30, [sp, #0]\n"
    "mov x29, sp\n"
    "stp x0,  x1,  [sp, #16]\n"
    "stp x2,  x3,  [sp, #32]\n"
    "stp x4,  x5,  [sp, #48]\n"
    "stp x6,  x7,  [sp, #64]\n"
    "stp x8,  x10, [sp, #80]\n"
    "stp x11, x12, [sp, #96]\n"
    "stp x13, x14, [sp, #112]\n"
    "stp x15, x17, [sp, #128]\n"
    "mrs x10, nzcv\n"
    "str x10, [sp, #144]\n"
    "stp q0,  q1,  [sp, #160]\n"
    "stp q2,  q3,  [sp, #192]\n"
    "stp q4,  q5,  [sp, #224]\n"
    "stp q6,  q7,  [sp, #256]\n"
    "stp q8,  q9,  [sp, #288]\n"
    "stp q10, q11, [sp, #320]\n"
    "stp q12, q13, [sp, #352]\n"
    "stp q14, q15, [sp, #384]\n"
    "stp q16, q17, [sp, #416]\n"
    "stp q18, q19, [sp, #448]\n"
    "stp q20, q21, [sp, #480]\n"
    "stp q22, q23, [sp, #512]\n"
    "stp q24, q25, [sp, #544]\n"
    "stp q26, q27, [sp, #576]\n"
    "stp q28, q29, [sp, #608]\n"
    "stp q30, q31, [sp, #640]\n"
    "mov x0, x8\n"
    "adrp x16, _g_botw_phys_tick_fn@PAGE\n"
    "ldr x16, [x16, _g_botw_phys_tick_fn@PAGEOFF]\n"
    "blr x16\n"
    "mov w9, w0\n"
    "ldp q30, q31, [sp, #640]\n"
    "ldp q28, q29, [sp, #608]\n"
    "ldp q26, q27, [sp, #576]\n"
    "ldp q24, q25, [sp, #544]\n"
    "ldp q22, q23, [sp, #512]\n"
    "ldp q20, q21, [sp, #480]\n"
    "ldp q18, q19, [sp, #448]\n"
    "ldp q16, q17, [sp, #416]\n"
    "ldp q14, q15, [sp, #384]\n"
    "ldp q12, q13, [sp, #352]\n"
    "ldp q10, q11, [sp, #320]\n"
    "ldp q8,  q9,  [sp, #288]\n"
    "ldp q6,  q7,  [sp, #256]\n"
    "ldp q4,  q5,  [sp, #224]\n"
    "ldp q2,  q3,  [sp, #192]\n"
    "ldp q0,  q1,  [sp, #160]\n"
    "ldr x10, [sp, #144]\n"
    "msr nzcv, x10\n"
    "ldp x15, x17, [sp, #128]\n"
    "ldp x13, x14, [sp, #112]\n"
    "ldp x11, x12, [sp, #96]\n"
    "ldp x8,  x10, [sp, #80]\n"
    "ldp x6,  x7,  [sp, #64]\n"
    "ldp x4,  x5,  [sp, #48]\n"
    "ldp x2,  x3,  [sp, #32]\n"
    "ldp x0,  x1,  [sp, #16]\n"
    "ldp x29, x30, [sp, #0]\n"
    "add sp, sp, #672\n"
    "ret\n"
);
#endif

#endif /* BOTW_PHYS_TICK_H */
