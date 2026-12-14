/* A short rumble of the port's own, added to the game's (runtime/gamepad_feedback.m runtime_rumble_pulse): a push that dies
   away, then for some a light tail. The stronger of the two plays, in the low band. Pure C: tests/test_link_moves.c. */
#pragma once
#include <math.h>
typedef struct { float amp, hz, ms, tail, tail_ms; } RumblePulse;   /* amplitudes 0..1 */
static inline int rumble_pulse_ok(const RumblePulse *p) {
    return p->amp >= 0 && p->amp <= 1 && p->tail >= 0 && p->tail <= 1 && p->hz >= 40 && p->hz <= 600 && p->ms > 0 && p->ms <= 2000 && p->tail_ms >= 0 && p->tail_ms <= 5000;
}
static inline float rumble_pulse_length(const RumblePulse *p) { return p->ms + p->tail_ms; }
static inline float rumble_pulse_level(const RumblePulse *p, float ms) {   /* ms since it began */
    if (!(ms >= 0) || ms >= rumble_pulse_length(p)) return 0;
    if (ms >= p->ms) return p->tail;
    float left = 1 - ms / p->ms;
    float a = p->amp * (ms < p->ms / 3 ? 1 : left * 1.5f);   /* full for a third, then down to nothing */
    return a > p->tail || !p->tail_ms ? a : p->tail;
}
static inline void rumble_pulse_mix(const RumblePulse *p, float ms, float v[4]) {   /* v: the game's bands, as runtime_rumble_set */
    float a = rumble_pulse_level(p, ms);
    if (a > v[0]) { v[0] = a; v[1] = p->hz; }
}
