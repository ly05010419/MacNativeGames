/* A short rumble of the port's own, added to the game's (runtime/gamepad_feedback.m runtime_rumble_pulse): points in time,
   each with a strength and frequency for the low and the high band, and straight lines between them. From a point with a
   flutter on, the strength swings between nothing and full that many times a second, on both sides together or in turn.
   In each band the stronger of it and the game's own plays. Pure C: tests/test_link_moves.c. */
#pragma once
#include <math.h>
#include <stdio.h>
#include <string.h>
enum { PULSE_POINTS = 16 };
typedef struct { float ms, amp[2], hz[2], flutter; int turns; } PulsePoint;   /* [0] low, [1] high; amp 0..1; turns: the sides take turns */
typedef struct { PulsePoint at[PULSE_POINTS]; int count; float again, until; } RumblePulse;   /* again..until (ms) repeats while it is held; 0, 0: nothing does */
static inline float rumble_pulse_length(const RumblePulse *p) { return p->count ? p->at[p->count - 1].ms : 0; }
static inline void rumble_pulse_mix(const RumblePulse *p, unsigned side, float ms, float v[4]) {   /* v: the game's bands, as runtime_rumble_set */
    if (!(ms >= 0) || ms >= rumble_pulse_length(p)) return;
    int i = 0; while (i + 2 < p->count && p->at[i + 1].ms <= ms) i++;
    const PulsePoint *a = &p->at[i], *b = a + 1;
    float t = (ms - a->ms) / (b->ms - a->ms), swing = 1;
    if (t < 0) return;   /* before the first point */
    if (a->flutter > 0) swing = 0.5f + 0.5f * cosf(6.28318531f * a->flutter * (ms - a->ms) / 1000 + (a->turns && side ? 3.14159265f : 0));
    for (int k = 0; k < 2; k++) {
        float x = (a->amp[k] + (b->amp[k] - a->amp[k]) * t) * swing;
        if (x > v[k * 2]) { v[k * 2] = x; v[k * 2 + 1] = a->hz[k] + (b->hz[k] - a->hz[k]) * t; }
    }
}
/* Points as text: "ms:strength@Hz", then "+strength@Hz" for the high band and "~rate" (both sides) or "~ratex" (in turn) for
   a flutter, then "*" on two of them: what is between repeats for as long as the pulse is held. A strength without "@Hz" keeps the frequency before it. Times rise; the last point ends it. 1: read. */
static inline int rumble_pulse_parse(const char *s, RumblePulse *out) {
    RumblePulse p; memset(&p, 0, sizeof p); float hz[2] = {160, 320}; int stars = 0;
    for (;;) {
        s += strspn(s, " \t"); if (!*s) break;
        if (p.count == PULSE_POINTS) return 0;
        PulsePoint *o = &p.at[p.count]; int n = 0;
        if (sscanf(s, "%f:%n", &o->ms, &n) != 1 || !n) return 0;
        s += n;
        for (int k = 0; k < 2; k++) {
            if (k) { if (*s != '+') { o->hz[1] = hz[1]; break; } s++; }
            n = 0; if (sscanf(s, "%f%n", &o->amp[k], &n) != 1 || !(o->amp[k] >= 0 && o->amp[k] <= 1)) return 0;
            s += n;
            if (*s == '@') { n = 0; if (sscanf(s + 1, "%f%n", &hz[k], &n) != 1 || !(hz[k] >= 40 && hz[k] <= 1250)) return 0; s += n + 1; }
            o->hz[k] = hz[k];
        }
        if (*s == '~') {
            n = 0; if (sscanf(s + 1, "%f%n", &o->flutter, &n) != 1 || !(o->flutter > 0 && o->flutter <= 50)) return 0;
            s += n + 1; if (*s == 'x') { o->turns = 1; s++; }
        }
        if (*s == '*') { if (++stars > 2) return 0; if (stars == 1) p.again = o->ms; else p.until = o->ms; s++; }
        if ((*s && *s != ' ' && *s != '\t') || !(o->ms >= 0 && o->ms <= 5000) || (p.count && o->ms <= p.at[p.count - 1].ms)) return 0;
        p.count++;
    }
    if (p.count < 2 || stars == 1) return 0;
    *out = p; return 1;
}
