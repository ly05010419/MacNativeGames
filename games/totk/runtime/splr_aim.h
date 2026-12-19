#pragma once
#include "bananza_display.h"

enum { SPLR_AIM_OFFSET = 256, SPLR_AIM_WORDS = 12, SPLR_AIM_SITES = 4 };

/* Install once, before the loader seals main. The input panel changes only
   the host flag. Preserve x16 and NZCV until the selected instruction, since
   the original branches and fcsel consume the camera's comparison flags.
   The two conditional branches are relocated to word 9, which jumps to
   their original target. Both modes rejoin guest code with SP restored. */
static inline void splr_aim_code(uint32_t *out, uintptr_t slot, uintptr_t flag,
                                 uintptr_t resume, uintptr_t target,
                                 uint32_t original, uint32_t hybrid) {
    const uint32_t code[SPLR_AIM_WORDS] = {
        0xf81f0ff0,  /* str x16, [sp, #-16]! */
        0x58000130,  /* ldr x16, literal at word 10 */
        0x88dffe10,  /* ldar w16, [x16] */
        0x35000090,  /* cbnz w16, hybrid */
        0xf84107f0,  /* ldr x16, [sp], #16 */
        original,
        bananza_display_branch(slot + 24, resume),
        0xf84107f0,  /* ldr x16, [sp], #16 */
        hybrid,
        bananza_display_branch(slot + 36, target),
        (uint32_t)flag, (uint32_t)(flag >> 32)
    };
    memcpy(out, code, sizeof code);
}

/* Splatoon Raiders v65536. Only change the stick part of the camera update.
   Leave the motion flag live for sensor rotation, limits and Y recentering. */
static inline int splr_hybrid_aim(uint8_t *base, size_t text_end, size_t ro_off, uintptr_t flag) {
    static const struct { uint32_t pc, expected; } guards[] = {
        {0x245fa84, 0x3956e708}, {0x245fbdc, 0x1e214161},
        {0x245fd4c, 0x1e2121a0}, {0x245fd50, 0x54000104},
        {0x245fd5c, 0x3950810a}, {0x245fd78, 0xb90077ff},
        {0x245fd94, 0x1e204160}, {0x2460950, 0x1e241c00},
        {0x2460974, 0x1e211c81}, {0x2460a48, 0x340001a8}
    };
    static const struct { uint32_t pc, expected, original, hybrid, target; } sites[] = {
        /* Keep diagonals instead of snapping toward horizontal (b.ne). */
        {0x245fa8c, 0x54000a81, 0x54000081, 0xd503201f, 0x245fbdc},
        /* Keep the normal vertical dead zone in s1 (fcsel or nop). */
        {0x245fd48, 0x1e211c01, 0x1e211c01, 0xd503201f, 0x245fd4c},
        /* Keep pitch above the threshold (tbnz w10, #0). */
        {0x245fd6c, 0x3700012a, 0x3700008a, 0xd503201f, 0x245fd90},
        /* Normal pitch braking (cmp wzr, wzr), preserving w8 for gyro offsets. */
        {0x2460930, 0x7100011f, 0x7100011f, 0x6b1f03ff, 0x2460934}
    };
    _Static_assert(sizeof sites / sizeof sites[0] == SPLR_AIM_SITES, "aim stub count");
    const size_t first = ((text_end + 15) & ~(size_t)15) + SPLR_AIM_OFFSET;
    const size_t stride = SPLR_AIM_WORDS * sizeof(uint32_t);
    if (text_end > ro_off || first < text_end || first > ro_off ||
        ro_off - first < SPLR_AIM_SITES * stride) return 0;
    for (size_t i = 0; i < SPLR_AIM_SITES * stride; ++i)
        if (base[first + i]) return 0;
    for (size_t i = 0; i < sizeof guards / sizeof guards[0]; ++i)
        if (guards[i].pc + 4 > text_end || memcmp(base + guards[i].pc, &guards[i].expected, 4)) return 0;
    for (size_t i = 0; i < SPLR_AIM_SITES; ++i)
        if (sites[i].pc + 4 > text_end || memcmp(base + sites[i].pc, &sites[i].expected, 4)) return 0;

    for (size_t i = 0; i < SPLR_AIM_SITES; ++i) {
        uintptr_t slot = first + i * stride, pc = sites[i].pc;
        splr_aim_code((uint32_t *)(base + slot), slot, flag, pc + 4,
                      sites[i].target, sites[i].original, sites[i].hybrid);
        uint32_t jump = bananza_display_branch(pc, slot);
        memcpy(base + pc, &jump, sizeof jump);
    }
    return 1;
}
