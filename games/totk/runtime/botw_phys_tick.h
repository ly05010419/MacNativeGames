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
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
    BOTW_PHYS_WORLDS = 8,            /* inline data-page veneer slots on BotW 1.9.0 */
    BOTW_PHYS_TRACKED = 64,          /* full software + bw2 body-veneer table slots (never evict an active world) */
    BOTW_PHYS_EVICTED = 512,         /* evicted scaled-world originals so reactivated worlds are never double-scaled */
    BOTW_PHYS_SOLVER_INFO = 0x2b0,   /* hkpWorld -> hkpSolverInfo (handed to the body integration loops) */
    BOTW_PHYS_CLASSES = 0x314,       /* hkpWorld -> 6 deactivation classes, 0x20 bytes each */
    BOTW_PHYS_TICK_TABLE = 0x80,     /* data page +0x80: 8 inline slots on 1.9.0, or {slots64_ptr, tramp_ptr} on bw2 */
    BOTW_PHYS_STALE_STEPS = 120,     /* steps by other worlds before a slot is considered idle / phase resets */
};
_Static_assert(BOTW_PHYS_TRACKED < 255 && BOTW_PHYS_WORLDS < 255, "slot indices fit in uint8_t (+1 encoding)");
#define BOTW_PHYS_STALE_NS 500000000ull   /* 0.5 s idle gap resets accumulated phase / allows idle slot recycling */
#ifndef BOTW_PHYS_GEN_SHIFT
#define BOTW_PHYS_GEN_SHIFT 32u   /* 1.9.0 body veneer loads lower 32 bits (ldr w10); bw2 overrides to 1 (63-bit gen) */
#endif

typedef struct {
    _Atomic uint64_t solver_info;
    _Atomic uint64_t tick;        /* packed (gen << BOTW_PHYS_GEN_SHIFT) | (tick ? 1 : 0) */
} BotwPhysTickSlot;
_Static_assert(sizeof(BotwPhysTickSlot) == 16, "BotwPhysTickSlot must be 16 bytes for body veneer stride");

typedef struct {
    uint64_t world;           /* 0 = free (protected by g_botw_phys_lock) */
    uint64_t last_seq;        /* global step sequence when this slot was last stepped */
    uint64_t last_ns;         /* monotonic timestamp when this slot was last stepped */
    uint64_t slot_gen;        /* monotonic generation for this world's current table-slot tenure */
    uint8_t table_slot_plus1; /* 0 = none, 1..g_botw_phys_table_len = published table slot + 1 */
    float frames;             /* console frames accumulated since the last tick */
    float game[6][2];         /* original {multiplier, sleep_speed} per deactivation class */
    float put[6][2];          /* last scaled values written to hkpWorld */
    float put_r;              /* frame ratio those scaled values were computed for */
} BotwPhysWorld;

typedef struct {
    uint64_t world;        /* 0 = free (protected by g_botw_phys_lock) */
    uint64_t solver_info;  /* world + BOTW_PHYS_SOLVER_INFO */
    uint64_t evicted_seq;  /* monotonic eviction sequence for LRU replacement */
    float game[6][2];      /* original unscaled {multiplier, sleep_speed} per deactivation class */
    float put[6][2];       /* last scaled values written to hkpWorld */
    float put_r;           /* frame ratio those scaled values were computed for */
} BotwPhysEvicted;

static atomic_flag g_botw_phys_lock = ATOMIC_FLAG_INIT;
static uint64_t g_botw_phys_seq;
static uint64_t g_botw_phys_gen;
static BotwPhysWorld g_botw_phys_worlds[BOTW_PHYS_TRACKED];
static BotwPhysEvicted g_botw_phys_evicted_inline[BOTW_PHYS_EVICTED];
static BotwPhysEvicted *g_botw_phys_evicted = g_botw_phys_evicted_inline;
static int g_botw_phys_evicted_cap = BOTW_PHYS_EVICTED;
static uint64_t g_botw_phys_evicted_seq;
static uint8_t g_botw_phys_slot_owner_plus1[BOTW_PHYS_TRACKED];   /* 0 = free, 1..BOTW_PHYS_TRACKED = world_idx + 1 */
static __attribute__((unused)) _Alignas(16) BotwPhysTickSlot g_botw_phys_slots64[BOTW_PHYS_TRACKED];
static BotwPhysTickSlot *g_botw_phys_table;
static int g_botw_phys_table_len = BOTW_PHYS_WORLDS;
static _Atomic uint64_t *g_botw_phys_step_data;

/* Target function pointer invoked by botw_phys_tick_trampoline (set to runtime_hle_wrap_named(botw_phys_tick, ...) in the
   runtime, or directly to botw_phys_tick in standalone native probes). Non-static so the inline asm symbol resolves cleanly. */
void *g_botw_phys_tick_fn;

static uint64_t botw_phys_now_ns(void) {
#if defined(__APPLE__)
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

static void botw_phys_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_botw_phys_lock, memory_order_acquire)) {}
}

static void botw_phys_unlock(void) {
    atomic_flag_clear_explicit(&g_botw_phys_lock, memory_order_release);
}

static float botw_phys_load_f32(const void *addr) {
    uint32_t bits = atomic_load_explicit((const _Atomic uint32_t *)addr, memory_order_acquire);
    float v;
    memcpy(&v, &bits, 4);
    return v;
}

static void botw_phys_store_f32(void *addr, float v) {
    uint32_t bits;
    memcpy(&bits, &v, 4);
    atomic_store_explicit((_Atomic uint32_t *)addr, bits, memory_order_release);
}

static uint64_t botw_phys_pack_state(uint64_t gen, int tick) {
    return (gen << BOTW_PHYS_GEN_SHIFT) | (uint64_t)(tick ? 1u : 0u);
}

static int botw_phys_table_count(void) {
    return g_botw_phys_table_len > 0 && g_botw_phys_table_len <= BOTW_PHYS_TRACKED
               ? g_botw_phys_table_len
               : BOTW_PHYS_WORLDS;
}

static int botw_phys_is_idle(uint64_t last_seq, uint64_t last_ns, uint64_t seq, uint64_t now_ns) {
    uint64_t seq_gap = seq - last_seq;
    uint64_t ns_gap = now_ns > last_ns ? now_ns - last_ns : 0;
    return seq_gap > BOTW_PHYS_STALE_STEPS || ns_gap > BOTW_PHYS_STALE_NS;
}

static void botw_phys_release_table_slot_locked(int slot) {
    uint8_t op1 = g_botw_phys_slot_owner_plus1[slot];
    if (op1) {
        g_botw_phys_worlds[op1 - 1].table_slot_plus1 = 0;
        g_botw_phys_worlds[op1 - 1].slot_gen = 0;
        g_botw_phys_slot_owner_plus1[slot] = 0;
    }
    if (g_botw_phys_table) {
        /* Bump monotonic generation and set safe tick=1 BEFORE clearing solver_info so any concurrent
           (seq1, key, seq2) reader observes seq1 != seq2 even across an A -> B -> A recycle. */
        uint64_t g = ++g_botw_phys_gen;
        atomic_store_explicit(&g_botw_phys_table[slot].tick, botw_phys_pack_state(g, 1), memory_order_release);
        atomic_store_explicit(&g_botw_phys_table[slot].solver_info, 0, memory_order_release);
    }
}

static void botw_phys_save_evicted_locked(const BotwPhysWorld *ev) {
    if (!ev || !ev->world) return;
    const uint64_t sinfo = ev->world + BOTW_PHYS_SOLVER_INFO;
    int match = -1, free_idx = -1, oldest = 0;
    for (int i = 0; i < g_botw_phys_evicted_cap; i++) {
        if (g_botw_phys_evicted[i].world == ev->world && g_botw_phys_evicted[i].solver_info == sinfo) {
            match = i;
            break;
        }
        if (!g_botw_phys_evicted[i].world) {
            if (free_idx < 0) free_idx = i;
        } else if (g_botw_phys_evicted[i].evicted_seq < g_botw_phys_evicted[oldest].evicted_seq) {
            oldest = i;
        }
    }
    if (ev->put_r == 0.0f || ev->put_r == 1.0f) {
        /* World memory currently holds unscaled originals; drop any stale evicted record. */
        if (match >= 0) memset(&g_botw_phys_evicted[match], 0, sizeof g_botw_phys_evicted[match]);
        return;
    }
    if (match < 0 && free_idx < 0 && g_botw_phys_evicted_cap < 65536) {
        int new_cap = g_botw_phys_evicted_cap * 2;
        BotwPhysEvicted *grown = (BotwPhysEvicted *)calloc((size_t)new_cap, sizeof *grown);
        if (grown) {
            memcpy(grown, g_botw_phys_evicted, (size_t)g_botw_phys_evicted_cap * sizeof *grown);
            if (g_botw_phys_evicted != g_botw_phys_evicted_inline) free(g_botw_phys_evicted);
            free_idx = g_botw_phys_evicted_cap;
            g_botw_phys_evicted = grown;
            g_botw_phys_evicted_cap = new_cap;
        }
    }
    int dst = match >= 0 ? match : (free_idx >= 0 ? free_idx : oldest);
    g_botw_phys_evicted[dst].world = ev->world;
    g_botw_phys_evicted[dst].solver_info = sinfo;
    g_botw_phys_evicted[dst].evicted_seq = ++g_botw_phys_evicted_seq;
    memcpy(g_botw_phys_evicted[dst].game, ev->game, sizeof ev->game);
    memcpy(g_botw_phys_evicted[dst].put, ev->put, sizeof ev->put);
    g_botw_phys_evicted[dst].put_r = ev->put_r;
}

static int botw_phys_take_evicted_locked(uint64_t world, BotwPhysWorld *dst) {
    const uint64_t sinfo = world + BOTW_PHYS_SOLVER_INFO;
    for (int i = 0; i < g_botw_phys_evicted_cap; i++) {
        if (g_botw_phys_evicted[i].world == world && g_botw_phys_evicted[i].solver_info == sinfo) {
            memcpy(dst->game, g_botw_phys_evicted[i].game, sizeof dst->game);
            memcpy(dst->put, g_botw_phys_evicted[i].put, sizeof dst->put);
            dst->put_r = g_botw_phys_evicted[i].put_r;
            memset(&g_botw_phys_evicted[i], 0, sizeof g_botw_phys_evicted[i]);
            return 1;
        }
    }
    return 0;
}

static void botw_phys_tick_reset(void) {
    botw_phys_lock();
    g_botw_phys_seq = 0;
    g_botw_phys_evicted_seq = 0;
    memset(g_botw_phys_worlds, 0, sizeof g_botw_phys_worlds);
    if (g_botw_phys_evicted != g_botw_phys_evicted_inline) {
        free(g_botw_phys_evicted);
        g_botw_phys_evicted = g_botw_phys_evicted_inline;
        g_botw_phys_evicted_cap = BOTW_PHYS_EVICTED;
    }
    memset(g_botw_phys_evicted_inline, 0, sizeof g_botw_phys_evicted_inline);
    memset(g_botw_phys_slot_owner_plus1, 0, sizeof g_botw_phys_slot_owner_plus1);
    if (g_botw_phys_table) {
        const int n = botw_phys_table_count();
        for (int i = 0; i < n; i++) {
            uint64_t g = ++g_botw_phys_gen;
            atomic_store_explicit(&g_botw_phys_table[i].tick, botw_phys_pack_state(g, 1), memory_order_release);
            atomic_store_explicit(&g_botw_phys_table[i].solver_info, 0, memory_order_release);
        }
    }
    botw_phys_unlock();
}

static int botw_phys_find_world_locked(uint64_t world, uint64_t seq, uint64_t now_ns, int *fresh) {
    int free_idx = -1, idle_idx = -1;
    for (int i = 0; i < BOTW_PHYS_TRACKED; i++) {
        uint64_t w = g_botw_phys_worlds[i].world;
        if (w == world) {
            if (botw_phys_is_idle(g_botw_phys_worlds[i].last_seq, g_botw_phys_worlds[i].last_ns, seq, now_ns))
                g_botw_phys_worlds[i].frames = 0.0f;
            *fresh = 0;
            return i;
        }
        if (!w) {
            if (free_idx < 0) free_idx = i;
        } else if (botw_phys_is_idle(g_botw_phys_worlds[i].last_seq, g_botw_phys_worlds[i].last_ns, seq, now_ns)) {
            if (idle_idx < 0 || g_botw_phys_worlds[i].last_seq < g_botw_phys_worlds[idle_idx].last_seq)
                idle_idx = i;
        }
    }
    int idx = free_idx >= 0 ? free_idx : idle_idx;
    if (idx < 0) return -1;   /* all software slots belong to currently active worlds; never evict */
    if (g_botw_phys_worlds[idx].table_slot_plus1)
        botw_phys_release_table_slot_locked((int)g_botw_phys_worlds[idx].table_slot_plus1 - 1);
    /* Take incoming world's saved originals BEFORE saving the evicted slot so a full evicted ledger
       can never overwrite the returning world's own entry. */
    BotwPhysWorld incoming = {0};
    incoming.world = world;
    int restored = botw_phys_take_evicted_locked(world, &incoming);
    if (g_botw_phys_worlds[idx].world)
        botw_phys_save_evicted_locked(&g_botw_phys_worlds[idx]);
    g_botw_phys_worlds[idx] = incoming;
    *fresh = restored ? 0 : 1;
    return idx;
}

static int botw_phys_acquire_table_slot_locked(int world_idx, uint64_t seq, uint64_t now_ns) {
    if (g_botw_phys_worlds[world_idx].table_slot_plus1)
        return (int)g_botw_phys_worlds[world_idx].table_slot_plus1 - 1;
    const int n = botw_phys_table_count();
    int free_slot = -1, idle_slot = -1;
    for (int s = 0; s < n; s++) {
        uint8_t op1 = g_botw_phys_slot_owner_plus1[s];
        if (!op1) { free_slot = s; break; }
        const BotwPhysWorld *ow = &g_botw_phys_worlds[op1 - 1];
        if (botw_phys_is_idle(ow->last_seq, ow->last_ns, seq, now_ns)) {
            if (idle_slot < 0 || ow->last_seq < g_botw_phys_worlds[g_botw_phys_slot_owner_plus1[idle_slot] - 1].last_seq)
                idle_slot = s;
        }
    }
    int slot = free_slot >= 0 ? free_slot : idle_slot;
    if (slot < 0) return -1;   /* all veneer slots belong to currently active worlds; do not evict */
    if (g_botw_phys_slot_owner_plus1[slot]) botw_phys_release_table_slot_locked(slot);
    g_botw_phys_slot_owner_plus1[slot] = (uint8_t)(world_idx + 1);
    g_botw_phys_worlds[world_idx].table_slot_plus1 = (uint8_t)(slot + 1);
    return slot;
}

#ifndef BOTW_PHYS_SKIP_CLASS_MASK
#define BOTW_PHYS_SKIP_CLASS_MASK 0u
#endif

static int botw_phys_tick(uint64_t world) {
    if (!world || !g_botw_phys_step_data) return 1;

    uint32_t lo = (uint32_t)atomic_load_explicit(g_botw_phys_step_data, memory_order_acquire);
    float r;
    memcpy(&r, &lo, 4);
    if (!(r > 0.0f) || r > 1.0f) r = 1.0f;

    uint64_t now_ns = botw_phys_now_ns();
    botw_phys_lock();
    uint64_t seq = ++g_botw_phys_seq;
    int fresh = 0;
    int idx = botw_phys_find_world_locked(world, seq, now_ns, &fresh);
    if (idx < 0) {
        botw_phys_unlock();
        return 1;
    }
    BotwPhysWorld *p = &g_botw_phys_worlds[idx];

    int recreated = 0;
    for (int i = 0; i < 6; i++) {
        if (BOTW_PHYS_SKIP_CLASS_MASK & (1u << i)) continue;
        uint8_t *m = (uint8_t *)(uintptr_t)(world + BOTW_PHYS_CLASSES + 0x20u * (unsigned)i + 8u);
        float m0 = botw_phys_load_f32(m);
        float m1 = botw_phys_load_f32(m + 4);
        if (fresh || m0 != p->put[i][0] || m1 != p->put[i][1]) {
            if (!fresh && p->put_r != 0.0f) recreated = 1;
            p->game[i][0] = m0;
            p->game[i][1] = m1;
            p->put_r = 0.0f;
        }
        if (r == p->put_r) continue;
        float n0 = (r == 1.0f) ? p->game[i][0] : powf(p->game[i][0], r);
        float n1 = p->game[i][1] * r;
        p->put[i][0] = n0;
        p->put[i][1] = n1;
        botw_phys_store_f32(m, n0);
        botw_phys_store_f32(m + 4, n1);
    }
    p->put_r = r;
    if (recreated) p->frames = 0.0f;

    p->frames += r;
    int tick = p->frames >= 0.999f;
    if (tick) p->frames = fmaxf(p->frames - 1.0f, 0.0f);
    p->last_seq = seq;
    p->last_ns = now_ns;

    if (g_botw_phys_table) {
        const uint64_t sinfo = world + BOTW_PHYS_SOLVER_INFO;
        int slot = botw_phys_acquire_table_slot_locked(idx, seq, now_ns);
        if (slot >= 0) {
            uint64_t cur = atomic_load_explicit(&g_botw_phys_table[slot].solver_info, memory_order_relaxed);
            if (cur == sinfo) {
                atomic_store_explicit(&g_botw_phys_table[slot].tick,
                                      botw_phys_pack_state(p->slot_gen, tick), memory_order_release);
            } else {
                if (cur != 0) {
                    uint64_t g0 = ++g_botw_phys_gen;
                    atomic_store_explicit(&g_botw_phys_table[slot].tick,
                                          botw_phys_pack_state(g0, 1), memory_order_release);
                    atomic_store_explicit(&g_botw_phys_table[slot].solver_info, 0, memory_order_release);
                }
                /* Publish new owner key while state still has tick=1, then advance gen and publish tick. */
                atomic_store_explicit(&g_botw_phys_table[slot].solver_info, sinfo, memory_order_release);
                uint64_t g1 = ++g_botw_phys_gen;
                p->slot_gen = g1;
                atomic_store_explicit(&g_botw_phys_table[slot].tick,
                                      botw_phys_pack_state(g1, tick), memory_order_release);
            }
        }
    }
    botw_phys_unlock();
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
