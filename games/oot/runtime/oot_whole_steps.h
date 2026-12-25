/* Whole time steps at a steady frame rate, Ocarina of Time update 131072.

   The step veneers (oot_timestep.h) give the game each frame's measured length as a ratio to 1/60 s. At a steady 60 fps
   the ratio is 1 give or take the frame's jitter, where the console's is exactly 1. Main cuts the ratio to a whole number
   at a number of places and adds that to a counter: the ocarina's playback (main+0x3293410), the Scarecrow's Song's
   recording (main+0x3296b08, main+0x32926c8), the count-up of a pickup (main+0xa68300). 0.9999 adds 0 there, so they
   ran at about half speed at 60 fps, and at about three quarters at 30 fps, where the ratio is 2.

   A length within an eighth of a whole number of 1/60 s is that whole number, and what it is off by goes to the next
   frame, so the game's time stays the clock's. A length between two whole numbers (45 fps: 1.33) stays as measured.
   A stall still counts as two steps at most, by the veneers' own limit.

   The routine takes the place of the veneers' "fmul s16, s16, s17" (ticks to seconds) and runs in their stack frame:
   s16 the seconds, s17 free, x17 the data page. No flags are touched. Mac only, as the veneers are. OOT_WHOLE_STEPS=0
   gives the measured lengths. games/oot/tests/test_oot_whole_steps.py runs the words. */
#pragma once
enum { OOT_WHOLE_STUB = 0x3000, OOT_WHOLE_INPUT_CELL = 40, OOT_WHOLE_LOGIC_CELL = 44,   /* data page: what each veneer carries over */
       OOT_WHOLE_WORDS = 28, OOT_WHOLE_BACK = 24, OOT_WHOLE_AT = 11 };                  /* the word replaced in both veneers */
static const uint8_t oot_whole_cell_words[4] = { 2, 6, 19, 21 };                        /* the words that name the cell */
static const uint32_t oot_whole_words[OOT_WHOLE_WORDS] = {
    0x1e310a10,   /* fmul s16, s16, s17        the length in seconds */
    0xadbf4ff2,   /* stp q18, q19, [sp, #-0x20]! */
    0xbd402a31,   /* ldr s17, [x17, #40]       carried over */
    0x1e2c1012,   /* fmov s18, #0.5 */
    0x1e320a12,   /* fmul s18, s16, s18 */
    0x1e312a10,   /* fadd s16, s16, s17 */
    0xbd002a30,   /* str s16, [x17, #40]       what is due */
    0x1e324a10,   /* fmax s16, s16, s18        never less than half the frame's length */
    0x1c000231,   /* ldr s17, =60 */
    0x1e310a11,   /* fmul s17, s16, s17 */
    0x1e264232,   /* frinta s18, s17 */
    0x1e2e1013,   /* fmov s19, #1 */
    0x1e334a52,   /* fmax s18, s18, s19        the nearest whole number, 1 or more */
    0x7eb2d631,   /* fabd s17, s17, s18 */
    0x1c000193,   /* ldr s19, =1/8 */
    0x7e31e671,   /* fcmge s17, s19, s17       near it: all ones */
    0x1c000173,   /* ldr s19, =1/60 */
    0x1e330a52,   /* fmul s18, s18, s19 */
    0x2e701e51,   /* bsl v17.8b, v18.8b, v16.8b */
    0xbd402a32,   /* ldr s18, [x17, #40] */
    0x1e313a52,   /* fsub s18, s18, s17        due and not given */
    0xbd002a32,   /* str s18, [x17, #40] */
    0x1e204230,   /* fmov s16, s17 */
    0xacc14ff2,   /* ldp q18, q19, [sp], #0x20 */
    0x14000000,   /* b <the veneer's next word> */
    0x42700000, 0x3e000000, 0x3c888889,
};
static void patch_oot_whole_steps(Module *m) {
    const char *e = getenv("OOT_WHOLE_STEPS");
    if (!oot_step_pin || (e && !strcmp(e, "0"))) return;   /* no step veneers (OOT_REALTIME=0, the iPhone's export) */
    const uint64_t page = (uint64_t)((const uint8_t *)(const void *)oot_step_pin - m->base), pad = oot_pad_begin(m) + OOT_WHOLE_STUB;
    const uint64_t sites[2] = { 0x3b4eaf8, 0x6e6cc4 };
    if (pad + 2 * sizeof oot_whole_words > oot_pad_end(m)) runtime_fail("OOT whole time steps: no room left");
    for (uint64_t k = pad; k < pad + 2 * sizeof oot_whole_words; k++) if (m->base[k]) runtime_fail("OOT whole time steps: patch space already in use");
    for (uint64_t k = page + OOT_WHOLE_INPUT_CELL; k < page + OOT_WHOLE_LOGIC_CELL + 4; k++) if (m->base[k]) runtime_fail("OOT whole time steps: data page already in use");
    for (unsigned i = 0; i < 2; i++) {
        uint32_t jump, was, code[OOT_WHOLE_WORDS];
        memcpy(&jump, m->base + sites[i], 4);   /* the site's branch leads to its veneer */
        const uint64_t veneer = sites[i] + (uint64_t)(((int64_t)(int32_t)(jump << 6) >> 6) * 4), at = veneer + 4 * OOT_WHOLE_AT, stub = pad + i * sizeof code;
        memcpy(&was, m->base + at, 4);
        if (jump >> 26 != 5 || was != oot_whole_words[0]) runtime_fail("OOT whole time steps: the step veneers are not the known ones");
        memcpy(code, oot_whole_words, sizeof code);
        if (i) for (unsigned k = 0; k < sizeof oot_whole_cell_words; k++) code[oot_whole_cell_words[k]] += 1u << 10;   /* the logic veneer's own cell: +44 */
        code[OOT_WHOLE_BACK] = oot_step_branch(stub + 4 * OOT_WHOLE_BACK, at + 4);
        const uint32_t to = oot_step_branch(at, stub);
        memcpy(m->base + stub, code, sizeof code);
        memcpy(m->base + at, &to, 4);
    }
    fprintf(stderr, "[oot] whole time steps: a frame near a whole number of 1/60 s counts as that number (OOT_WHOLE_STEPS=0: as measured), veneer main+0x%llx\n", (unsigned long long)pad);
}
