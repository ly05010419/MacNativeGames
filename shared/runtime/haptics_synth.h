/* The game's HD rumble as a waveform, for a controller whose grips are voice coils driven by sound (a DualSense on a
   cable: runtime/dualsense_haptics.h). Plain C without CoreAudio, shared by the runtime and tests/test_haptics_synth.c.
   The game sends each side two bands, each an amplitude (0..1) at a frequency (Hz), about every 5 ms. Each value is
   queued with the time it came and played one audio buffer later at that same spacing, so two values that fall within one
   buffer both play. A band is a sine wave at the game's frequency: frequencies change without a jump in the wave, and
   amplitudes ease over about 2 ms, so neither clicks. */
#pragma once
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

enum { HAPTICS_RING = 256, HAPTICS_BLOCK = 32 };   /* queued values a side (over 1 s of them); frames between looks at the queue */
#define HAPTICS_STALE_NS 250000000ull   /* no value for this long is silence, as for Core Haptics (RUMBLE_STALE_MS) */
#define HAPTICS_PEAK 0.8f               /* both bands together never swing past this */

typedef struct { uint64_t at; float v[4]; } HapticsValue;   /* v: amplitude low, frequency low, amplitude high, frequency high */
typedef struct {
    HapticsValue ring[HAPTICS_RING];
    _Atomic uint32_t head, tail;        /* head: the sender's (one at a time); tail: the audio thread's */
    HapticsValue now;                   /* from here on the audio thread's only */
    float amp[2], phase[2];
} HapticsSide;

/* A value from the game; its senders take turns (the caller's lock). A full queue (the audio thread stopped) drops it. */
static inline void haptics_push(HapticsSide *s, const float v[4], uint64_t at) {
    uint32_t h = atomic_load_explicit(&s->head, memory_order_relaxed);
    if (h - atomic_load_explicit(&s->tail, memory_order_acquire) >= HAPTICS_RING) return;
    HapticsValue *e = &s->ring[h % HAPTICS_RING];
    e->at = at; memcpy(e->v, v, sizeof e->v);
    atomic_store_explicit(&s->head, h + 1, memory_order_release);
}
/* Silence and an empty queue; only while the audio thread is stopped. */
static inline void haptics_reset(HapticsSide *s) {
    atomic_store(&s->tail, atomic_load(&s->head));
    s->now = (HapticsValue){0}; s->amp[0] = s->amp[1] = s->phase[0] = s->phase[1] = 0;
}
/* A Switch controller's own range for each band. A game may ask for less (below 30 Hz); the controller then plays its lowest. */
static inline float haptics_freq(float f, int high) {
    float lo = high ? 81.75f : 40.88f, hi = high ? 1252.57f : 626.29f;
    return f > lo ? (f < hi ? f : hi) : lo;   /* not a number: the lowest */
}
/* The two bands' swing: gain times amplitude^curve (below 1 lifts the weak ones), scaled down together past the peak. */
static inline void haptics_levels(const float v[4], float gain, float curve, float out[2]) {
    for (int b = 0; b < 2; b++) {
        float a = v[b * 2];
        a = a > 0 ? gain * powf(a < 1 ? a : 1, curve) : 0;
        out[b] = a < 1 ? a : 1;
    }
    float sum = out[0] + out[1], k = sum > 1 ? HAPTICS_PEAK / sum : HAPTICS_PEAK;
    out[0] *= k; out[1] *= k;
}
/* frames samples to out[0], out[stride], ...; start is the time (ns, the clock of haptics_push) the first one stands for. */
static inline void haptics_render(HapticsSide *s, float *out, int stride, int frames, uint64_t start, double rate, float gain, float curve) {
    const float ease = 1 - expf(-1 / (0.002f * (float)rate)), turn = 6.28318531f;
    for (int from = 0; from < frames; from += HAPTICS_BLOCK) {
        int n = frames - from < HAPTICS_BLOCK ? frames - from : HAPTICS_BLOCK;
        uint64_t t = start + (uint64_t)(from * 1e9 / rate);
        uint32_t tail = atomic_load_explicit(&s->tail, memory_order_relaxed), head = atomic_load_explicit(&s->head, memory_order_acquire);
        while (tail != head && s->ring[tail % HAPTICS_RING].at <= t) s->now = s->ring[tail++ % HAPTICS_RING];
        atomic_store_explicit(&s->tail, tail, memory_order_release);
        float want[2] = {0, 0}, step[2];
        if (s->now.at && (t <= s->now.at || t - s->now.at < HAPTICS_STALE_NS)) haptics_levels(s->now.v, gain, curve, want);
        for (int b = 0; b < 2; b++) step[b] = turn * haptics_freq(s->now.v[b * 2 + 1], b) / (float)rate;
        for (int i = 0; i < n; i++) {
            float x = 0;
            for (int b = 0; b < 2; b++) {
                s->amp[b] += (want[b] - s->amp[b]) * ease;
                if (want[b] == 0 && s->amp[b] < 1e-5f) s->amp[b] = 0;
                x += s->amp[b] * sinf(s->phase[b]);
                s->phase[b] += step[b]; if (s->phase[b] >= turn) s->phase[b] -= turn;
            }
            out[(from + i) * stride] = x;
        }
    }
}
