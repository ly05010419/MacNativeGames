#pragma once
#include <stdint.h>

/* One logical tick is 1/60 second. Keep the remainder in sixtieths of a
   nanosecond, so a steady 30, 40 or 50 Hz does not lose fractional ticks. */
typedef struct { uint64_t last; int64_t remainder; unsigned ink_frames; } SplrClock;
static inline unsigned splr_ticks(SplrClock *clock, uint64_t now) {
    uint64_t prev = clock->last;
    clock->last = now;
    if (!prev || now <= prev || now - prev > 100000000) {
        clock->remainder = 0;
        return 1;
    }
    int64_t balance = clock->remainder + (int64_t)(now - prev) * 60;
    /* Two updates before one draw corrupt the double-buffered UI even
       with the layout pass gated. Catch up in pairs. Round to the nearest
       odd number of ticks. After a catch-up, several short frames can
       arrive before the next slow one. Keep up to a full catch-up pair
       of negative balance so those frames do not buy extra ticks. */
    unsigned ticks = balance >= 2000000000LL ? 3 : 1;
    balance -= ticks * 1000000000LL;
    if (balance > 1000000000) balance = 1000000000;
    if (balance < -2000000000LL) balance = -2000000000LL;
    clock->remainder = balance;
    return ticks;
}

/* A second calc before the initial ink-map draw can permanently lose
   that draw. Require consecutive paint frames across the present/replay
   boundary. Discard loading time instead of catching it up in gameplay. */
static inline unsigned splr_frame_ticks(SplrClock *clock, uint64_t now, int ink) {
    if (!ink) clock->ink_frames = 0;
    if (clock->ink_frames < 2) {
        if (ink) clock->ink_frames++;
        clock->last = now;
        clock->remainder = 0;
        return 1;
    }
    return splr_ticks(clock, now);
}

/* v65536 GameFramework::calc. The framework keeps x19 and its own signed
   link across calls. Only the last update builds the UI for this draw.
   Publish remaining ticks for the UI worker before handing work to it. */
#include "bananza_display.h"
enum { SPLR_TICK_WORDS = 22, SPLR_UI_WORD = 11 };
static inline void splr_tick_code(uint32_t code[SPLR_TICK_WORDS], uintptr_t stub,
                                  uintptr_t calc, uintptr_t resume, uintptr_t ui_resume,
                                  uintptr_t state) {
    const uint32_t body[SPLR_TICK_WORDS] = {
        0xa9bf57f4, /* stp x20,x21,[sp,#-16]! */
        0x58000275, /* ldr x21, literal */
        0x88dffeb4, /* ldar w20,[x21] */
        0x910012b5, /* add x21,x21,#4 */
        0x51000694, /* loop: sub w20,w20,#1 */
        0x889ffeb4, /* stlr w20,[x21] */
        0xaa1303e0, /* mov x0,x19 */
        bananza_display_branch(stub+28,calc) | 0x80000000u,
        0x35ffff94, /* cbnz w20,loop */
        0xa8c157f4, /* ldp x20,x21,[sp],#16 */
        bananza_display_branch(stub+40,resume),
        0x3100083f, /* UI: cmn w1,#2 (layout phase -2 only) */
        0x540000c1, /* b.ne final */
        0x580000f0, /* ldr x16, literal */
        0x91001210, /* add x16,x16,#4 */
        0x88dffe10, /* ldar w16,[x16] */
        0x34000050, /* cbz w16,final */
        0xd65f03c0, /* ret */
        0xd503237f, /* final: pacibsp (original) */
        bananza_display_branch(stub+76,ui_resume),
        (uint32_t)state, (uint32_t)(state >> 32)
    };
    memcpy(code,body,sizeof body);
}
