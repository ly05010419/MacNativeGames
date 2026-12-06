/* Native Apple Silicon probe for Breath of the Wild 1.9.0 Havok deactivation pacing (botw_phys_tick.h + veneers).
   Linked with the assembled body veneer words extracted from game_patches_botw.c by verify_phys_tick_patch.py. */
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../totk/runtime/botw_phys_tick.h"

/* Page-aligned fake data page shared with the assembled body veneer (symbol _probe_data_page). */
__attribute__((aligned(4096))) uint8_t probe_data_page[4096];

/* Provided by the generated assembly file from verify_phys_tick_patch.py:
   calls the extracted body veneer with x20 = motion, [x29 - 0x78] = solver_info; returns 1 if <back>, 0 if <skip>. */
extern int run_body_veneer(uint64_t solver_info, uint8_t *motion, uint32_t *out_w8, uint64_t *out_nzcv);

/* Calls botw_phys_tick_trampoline with canary values in x0..x7, x10..x17, q0..q31 and NZCV;
   returns w9 (tick) and sets *ok = 1 iff every register and NZCV matched the canaries on return. */
static int call_trampoline_checked(uint64_t world, int *ok) {
    uint64_t diff = 0;
    int ret_tick = -1;
    __asm__ volatile(
        "mov x8, %[world]\n"
        /* Set NZCV = 0xa0000000 (N=1, Z=0, C=1, V=0) */
        "mov x9, #0xa0000000\n"
        "msr nzcv, x9\n"
        /* Load distinctive canaries into caller-saved integer and SIMD registers */
        "movz x0, #0x1111\n"
        "movz x1, #0x2222\n"
        "movz x2, #0x3333\n"
        "movz x3, #0x4444\n"
        "movz x4, #0x5555\n"
        "movz x5, #0x6666\n"
        "movz x6, #0x7777\n"
        "movz x7, #0x8888\n"
        "movz x10, #0xaaaa\n"
        "movz x11, #0xbbbb\n"
        "movz x12, #0xcccc\n"
        "movz x13, #0xdddd\n"
        "movz x14, #0xeeee\n"
        "movz x15, #0x1234\n"
        "movz x17, #0x5678\n"
        "dup v0.4s, w0\n"
        "dup v7.4s, w7\n"
        "dup v16.4s, w10\n"
        "dup v31.4s, w15\n"
        "bl _botw_phys_tick_trampoline\n"
        /* Check NZCV first before any flag-modifying instruction */
        "mrs x16, nzcv\n"
        "mov x19, #0xa0000000\n"
        "eor x16, x16, x19\n"
        /* Accumulate differences across all checked registers */
        "movz x19, #0x1111\n" "eor x0, x0, x19\n"   "orr x16, x16, x0\n"
        "movz x19, #0x2222\n" "eor x1, x1, x19\n"   "orr x16, x16, x1\n"
        "movz x19, #0x3333\n" "eor x2, x2, x19\n"   "orr x16, x16, x2\n"
        "movz x19, #0x4444\n" "eor x3, x3, x19\n"   "orr x16, x16, x3\n"
        "movz x19, #0x5555\n" "eor x4, x4, x19\n"   "orr x16, x16, x4\n"
        "movz x19, #0x6666\n" "eor x5, x5, x19\n"   "orr x16, x16, x5\n"
        "movz x19, #0x7777\n" "eor x6, x6, x19\n"   "orr x16, x16, x6\n"
        "movz x19, #0x8888\n" "eor x7, x7, x19\n"   "orr x16, x16, x7\n"
        "eor x8, x8, %[world]\n"                    "orr x16, x16, x8\n"
        "movz x19, #0xaaaa\n" "eor x10, x10, x19\n" "orr x16, x16, x10\n"
        "movz x19, #0xbbbb\n" "eor x11, x11, x19\n" "orr x16, x16, x11\n"
        "movz x19, #0xcccc\n" "eor x12, x12, x19\n" "orr x16, x16, x12\n"
        "movz x19, #0xdddd\n" "eor x13, x13, x19\n" "orr x16, x16, x13\n"
        "movz x19, #0xeeee\n" "eor x14, x14, x19\n" "orr x16, x16, x14\n"
        "movz x19, #0x1234\n" "eor x15, x15, x19\n" "orr x16, x16, x15\n"
        "movz x19, #0x5678\n" "eor x17, x17, x19\n" "orr x16, x16, x17\n"
        "umov w0, v0.s[3]\n"  "movz x19, #0x1111\n" "eor x0, x0, x19\n" "orr x16, x16, x0\n"
        "umov w0, v7.s[2]\n"  "movz x19, #0x8888\n" "eor x0, x0, x19\n" "orr x16, x16, x0\n"
        "umov w0, v16.s[1]\n" "movz x19, #0xaaaa\n" "eor x0, x0, x19\n" "orr x16, x16, x0\n"
        "umov w0, v31.s[0]\n" "movz x19, #0x1234\n" "eor x0, x0, x19\n" "orr x16, x16, x0\n"
        "mov %[diff], x16\n"
        "mov %w[tick], w9\n"
        : [diff] "=&r"(diff), [tick] "=&r"(ret_tick)
        : [world] "r"(world)
        : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
          "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x30",
          "v0", "v7", "v16", "v31", "cc", "memory"
    );
    *ok = (diff == 0);
    return ret_tick;
}

static void set_ratio(float ratio) {
    uint32_t lo = 0, hi = 0;
    float sec = ratio / 30.0f;
    memcpy(&lo, &ratio, 4);
    memcpy(&hi, &sec, 4);
    uint64_t bits = (uint64_t)lo | ((uint64_t)hi << 32);
    atomic_store_explicit(g_botw_phys_step_data, bits, memory_order_release);
}

static void init_world(uint8_t *world, float mult, float sleep_speed) {
    memset(world, 0, 0x400);
    for (int i = 0; i < 6; i++) {
        float *m = (float *)(world + BOTW_PHYS_CLASSES + 0x20 * i + 8);
        m[0] = mult - 0.005f * i;
        m[1] = sleep_speed * (1.0f + 0.1f * i);
    }
}

int main(void) {
    g_botw_phys_step_data = (_Atomic uint64_t *)(void *)probe_data_page;
    g_botw_phys_table = (BotwPhysTickSlot *)(void *)(probe_data_page + BOTW_PHYS_TICK_TABLE);
    g_botw_phys_tick_fn = (void *)botw_phys_tick;

    const int rates[] = {30, 60, 120, 240, 360};
    const float base_mult = 0.96f;
    /* Gravity impulse per 30 fps frame: 9.81/30 = 0.327 m/s; sleep_speed = 0.15 m/s.
       At 120 fps, one step gives 0.08175 m/s (< 0.15 unpatched -> frozen; > 0.0375 patched -> moves). */
    const float gravity = 9.81f;
    const float base_sleep = 0.15f;

    int reg_checks = 0, body_checks = 0, unpatched_frozen_rates = 0;

    for (size_t ri = 0; ri < sizeof rates / sizeof *rates; ri++) {
        int hz = rates[ri];
        float ratio = 30.0f / (float)hz;
        float dt = 1.0f / (float)hz;
        uint8_t world[0x400];
        init_world(world, base_mult, base_sleep);
        botw_phys_tick_reset();
        set_ratio(ratio);

        int ticks = 0, body_ticks = 0;
        double damp_accum = 1.0;
        float v_patched = 0.0f, v_shipped = 0.0f;
        uint8_t motion[32] = {0};
        motion[0xd] = 0x2a;

        for (int f = 0; f < hz; f++) {
            int ok = 0;
            int tick = call_trampoline_checked((uint64_t)(uintptr_t)world, &ok);
            if (!ok) {
                fprintf(stderr, "trampoline clobbered registers or NZCV at %d hz frame %d\n", hz, f);
                return 1;
            }
            reg_checks++;
            ticks += tick;

            /* Verify body veneer follows the world's tick and preserves NZCV */
            uint32_t w8 = 0;
            uint64_t nzcv = 0;
            int body_ran = run_body_veneer((uint64_t)(uintptr_t)(world + BOTW_PHYS_SOLVER_INFO), motion, &w8, &nzcv);
            if (body_ran != tick || nzcv != 0xa0000000ull || (body_ran && w8 != 0x2a)) {
                fprintf(stderr, "body veneer mismatch at %d hz frame %d: ran=%d tick=%d w8=%#x nzcv=%#llx\n",
                        hz, f, body_ran, tick, w8, (unsigned long long)nzcv);
                return 1;
            }
            body_checks++;
            body_ticks += body_ran;

            const float *m = (const float *)(world + BOTW_PHYS_CLASSES + 8);
            damp_accum *= (double)m[0];

            /* Simulate body starting from rest under gravity: patched vs shipped */
            v_patched += gravity * dt;
            if (v_patched < m[1]) v_patched = 0.0f;

            v_shipped += gravity * dt;
            if (v_shipped < base_sleep) v_shipped = 0.0f;
        }

        if (ticks != 30 || body_ticks != 30) {
            fprintf(stderr, "expected 30 ticks/s at %d hz, got world=%d body=%d\n", hz, ticks, body_ticks);
            return 1;
        }
        double ref_damp = pow((double)base_mult, 30.0);
        if (fabs(damp_accum - ref_damp) > 1e-4) {
            fprintf(stderr, "damping mismatch at %d hz: %.6f vs %.6f\n", hz, damp_accum, ref_damp);
            return 1;
        }
        if (v_patched < 9.0f) {
            fprintf(stderr, "body failed to accelerate from rest at %d hz: v=%.4f\n", hz, v_patched);
            return 1;
        }
        if (hz >= 120 && v_shipped == 0.0f) unpatched_frozen_rates++;
    }

    /* Multi-world & unknown-world check: world A tick=0, world B tick=1, unknown world defaults to tick=1 */
    uint8_t world_a[0x400], world_b[0x400], world_unknown[0x400];
    init_world(world_a, base_mult, base_sleep);
    init_world(world_b, base_mult, base_sleep);
    botw_phys_tick_reset();
    set_ratio(0.5f);
    int ta = botw_phys_tick((uint64_t)(uintptr_t)world_a);   /* frames=0.5 -> tick=0 */
    set_ratio(1.0f);
    int tb = botw_phys_tick((uint64_t)(uintptr_t)world_b);   /* frames=1.0 -> tick=1 */
    uint8_t motion[32] = {0};
    motion[0xd] = 7;
    uint32_t w8 = 0; uint64_t nzcv = 0;
    int ra = run_body_veneer((uint64_t)(uintptr_t)(world_a + BOTW_PHYS_SOLVER_INFO), motion, &w8, &nzcv);
    int rb = run_body_veneer((uint64_t)(uintptr_t)(world_b + BOTW_PHYS_SOLVER_INFO), motion, &w8, &nzcv);
    int ru = run_body_veneer((uint64_t)(uintptr_t)(world_unknown + BOTW_PHYS_SOLVER_INFO), motion, &w8, &nzcv);
    if (ta != 0 || tb != 1 || ra != 0 || rb != 1 || ru != 1) {
        fprintf(stderr, "multi-world lookup failed: ta=%d tb=%d ra=%d rb=%d ru=%d\n", ta, tb, ra, rb, ru);
        return 1;
    }

    printf("{\"status\": \"pass\", \"reg_checks\": %d, \"body_checks\": %d, \"unpatched_frozen_rates\": %d}\n",
           reg_checks, body_checks, unpatched_frozen_rates);
    return 0;
}
