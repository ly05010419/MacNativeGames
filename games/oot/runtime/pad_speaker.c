/* Link's hands on a DualSense's speaker (Mac, on a cable): bow, sword, shield and items, Navi, and the chime of a solved
   riddle also play there, as Twilight Princess and Skyward Sword did with the Wii remote's. The TV's sound is unchanged.
   The game hands the renderer every sound as a voice of its own. One is known by the 16 coefficients its ADPCM encoder made
   for it (pad_speaker_sounds.h), so the game's own samples are played, with its pitch and filters, and nothing is stored.
   The level is the table's, the same wherever the sound comes from; only a fade while it plays is the game's.
   The mixer's thread fills a ring, the controller's audio thread empties it. Nothing is written between sounds, so each one
   starts with PREFILL in hand and the two clocks cannot drift apart. */
#include "pad_speaker.h"
#include "pad_speaker_sounds.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

enum { SLOTS = 1024, BLOCK = 1024, RING = 8192, PREFILL = 720, LATE = 3840, TAIL = 2400 };   /* frames: 15, 80 and 50 ms at 48 kHz */
enum { SOUNDS = sizeof padSounds / sizeof *padSounds };
static const double HIGHPASS = 250;   /* Hz: the speaker plays nothing lower, and it only rattles */

static _Atomic int padRate;
static float ring[RING];
static _Atomic unsigned ringIn, ringOut;
static int reading;                    /* the controller's thread: PREFILL was reached */
static struct { uint64_t key; unsigned frame; float loudest; } slots[SLOTS];   /* the rest: the mixer's thread */
static float sum[BLOCK], z1, z2;
static unsigned frameNumber;
static int tail;
static uint8_t said[SOUNDS];

void pad_speaker_open(double rate) { atomic_store(&padRate, (int)rate); }
int pad_speaker_active(void) { return atomic_load_explicit(&padRate, memory_order_relaxed) != 0; }

#ifdef PAD_SPEAKER_TEST
static uint64_t padTestKey;   /* plays as the table's first sound */
#endif
static uint64_t pad_key(const void *coefficients) {
    uint64_t w[4], h = 0xcbf29ce484222325u; memcpy(w, coefficients, sizeof w);
    for (int i = 0; i < 4; i++) { h = (h ^ w[i]) * 0x9e3779b97f4a7c15u; h ^= h >> 32; }
    return h;
}
static int pad_find(uint64_t key) {
#ifdef PAD_SPEAKER_TEST
    if (key == padTestKey) return 0;
#endif
    int lo = 0, hi = SOUNDS;
    while (lo < hi) { int mid = (lo + hi) / 2; if (padSounds[mid].hash < key) lo = mid + 1; else hi = mid; }
    return lo < SOUNDS && padSounds[lo].hash == key ? lo : -1;
}

void pad_speaker_voice(int slot, const void *coefficients, const float *x, float volume, int frames) {
    if (slot < 0 || slot >= SLOTS || frames > BLOCK) return;
    const uint64_t key = pad_key(coefficients);
    const int i = pad_find(key);
    if (i < 0) return;
    if (slots[slot].key != key || slots[slot].frame != frameNumber - 1) slots[slot].loudest = 0;   /* a new sound */
    slots[slot].key = key; slots[slot].frame = frameNumber;
    if (!(volume > 1e-4f)) return;
    if (volume > slots[slot].loudest) slots[slot].loudest = volume;
    if (!said[i]) {
        static const char *const groups[] = {PAD_SPEAKER_GROUPS};
        said[i] = 1; fprintf(stderr, "[speaker] %s %016llx at %.3f\n", groups[padSounds[i].group], (unsigned long long)key, volume);
    }
    const float g = padSounds[i].gain * volume / slots[slot].loudest;
    for (int k = 0; k < frames; k++) sum[k] += g * x[k];
    tail = TAIL;
}

void pad_speaker_frame(int frames, int rate) {
    frameNumber++;
    if (tail <= 0 || frames > BLOCK) return;
    tail -= frames;
    const unsigned in = atomic_load_explicit(&ringIn, memory_order_relaxed), out = atomic_load_explicit(&ringOut, memory_order_acquire);
    const int room = rate == atomic_load(&padRate) && RING - (in - out) >= (unsigned)frames;
    const double w = tan(M_PI * HIGHPASS / rate), n = 1 / (1 + M_SQRT2 * w + w * w);
    const float b0 = (float)n, a1 = (float)(2 * n * (w * w - 1)), a2 = (float)(n * (1 - M_SQRT2 * w + w * w));
    for (int k = 0; k < frames; k++) {
        float x = sum[k], y = b0 * x + z1;
        z1 = -2 * b0 * x - a1 * y + z2; z2 = b0 * x - a2 * y;
        if (fabsf(y) > 0.2f) y = copysignf(0.2f + 0.15f * tanhf((fabsf(y) - 0.2f) / 0.15f), y);   /* several at once: never past 0.35 */
        if (room) ring[(in + (unsigned)k) % RING] = y;
    }
    memset(sum, 0, (size_t)frames * sizeof *sum);
    if (tail <= 0) z1 = z2 = 0;
    if (room) atomic_store_explicit(&ringIn, in + (unsigned)frames, memory_order_release);
}

void pad_speaker_read(float *x, int frames) {
    const unsigned in = atomic_load_explicit(&ringIn, memory_order_acquire);
    unsigned out = atomic_load_explicit(&ringOut, memory_order_relaxed);
    if (in - out > LATE) out = in - PREFILL;   /* this side stood still for a while: what is left is old */
    if (!reading && in - out < PREFILL) { atomic_store_explicit(&ringOut, out, memory_order_release); return; }
    reading = 1;
    for (int k = 0; k < frames; k++) {
        if (out == in) { reading = 0; break; }
        const float y = ring[out++ % RING];
        x[4 * k] += y; x[4 * k + 1] += y;   /* the speaker plays the right channel */
    }
    atomic_store_explicit(&ringOut, out, memory_order_release);
}
