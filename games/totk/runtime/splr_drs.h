#pragma once
#include "bananza_display.h"

/* ModelScene slot 0. The next instruction overwrites x9. Reuse the same
   aligned read of the scale on both axes, even across a present boundary. */
enum { SPLR_SCALE_WORDS = 6, SPLR_SCALE_OFFSET = 224 };
static inline void splr_scale_code(uint32_t code[SPLR_SCALE_WORDS], uintptr_t slot,
                                   uintptr_t resume, uintptr_t scale) {
    const uint32_t words[SPLR_SCALE_WORDS] = {
        0x58000089, 0xbd400121, bananza_display_branch(slot+8,resume),
        0xd503201f, (uint32_t)scale, (uint32_t)(scale>>32)
    };
    memcpy(code,words,sizeof words);
}

typedef struct {
    unsigned height, samples, settle, spare;
    double gpu, wall;
} SplrDrs;

/* Only sample gameplay. Ignore discontinuities, and let the delayed GPU
   timestamps catch up after resizing. Budget for non-overlapped CPU work.
   Require five seconds of headroom before moving up. Short turns towards
   the ground routinely make two seconds of spare budget appear. */
static inline unsigned splr_drs_step(SplrDrs *d, int playing, double gpu_ms, double wall_ms) {
    if (!playing || !(wall_ms > 0 && wall_ms < 80)) {
        d->samples = d->spare = 0;
        d->gpu = d->wall = 0;
        d->settle = 12;
        return d->height;
    }
    if (d->settle) { --d->settle; return d->height; }
    if (!(gpu_ms > 0 && gpu_ms < 80)) return d->height;
    d->wall += wall_ms;
    d->gpu += gpu_ms;
    if (++d->samples < 30) return d->height;
    double gpu = d->gpu/d->samples, wall = d->wall/d->samples;
    d->samples = 0;
    d->gpu = d->wall = 0;
    unsigned next = d->height;
    if ((gpu > 14.0 || (gpu > 12 && wall > 17.0)) && next > 1260)
        next = gpu > 15.6 ? 1260 : next-90;
    if (gpu < 11.7 && wall < 16.85 && next < 1440) {
        if (++d->spare == 10) next += 90;
    } else d->spare = 0;
    if (next != d->height) {
        d->height = next;
        d->settle = 24;
        d->spare = 0;
    }
    return d->height;
}
