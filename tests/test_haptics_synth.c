/* Test the HD rumble's waveform for a DualSense's grips (shared/runtime/haptics_synth.h): pitch, both bands at once, the
   game's 5 ms steps, silence, the peak and the queue. */
#include "../games/oot/runtime/haptics_synth.h"
#include <stdio.h>

enum { RATE = 48000, BUFFER = 128 };
static int failures;
static void expect(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; } }
static HapticsSide side;
static float out[RATE * 4];

/* frames in buffers of the size the controller's device gets, from second 1 on */
static const uint64_t T0 = 1000000000ull;
static void play(int from, int frames, float gain) {
    for (int i = from; i < from + frames; i += BUFFER) haptics_render(&side, out + i, 1, BUFFER, T0 + (uint64_t)(i * 1e9 / RATE), RATE, gain, 0.5f);
}
/* the amplitude of one frequency in n samples (n a whole number of its turns) */
static float tone(const float *x, int n, float f) {
    double c = 0, s = 0;
    for (int i = 0; i < n; i++) { double a = 2 * M_PI * f * i / RATE; c += x[i] * cos(a); s += x[i] * sin(a); }
    return (float)(2 * sqrt(c * c + s * s) / n);
}
static float peak(const float *x, int n) { float p = 0; for (int i = 0; i < n; i++) if (fabsf(x[i]) > p) p = fabsf(x[i]); return p; }
static void send(float al, float fl, float ah, float fh, uint64_t ms) { haptics_push(&side, (const float[4]){al, fl, ah, fh}, T0 + ms * 1000000); }
static void clear(void) { memset(&side, 0, sizeof side); memset(out, 0, sizeof out); }

int main(void) {
    /* both bands at once, each at its own frequency and strength; sqrt(0.25) = 0.5, sqrt(0.09) = 0.3 */
    clear(); for (int ms = 0; ms < 1000; ms += 5) send(0.25f, 160, 0.09f, 320, (uint64_t)ms);
    play(0, RATE / 2, 1);
    expect(fabsf(tone(out + 4800, 4800, 160) - 0.5f * HAPTICS_PEAK) < 0.01f, "the low band at 160 Hz");
    expect(fabsf(tone(out + 4800, 4800, 320) - 0.3f * HAPTICS_PEAK) < 0.01f, "the high band at 320 Hz");
    expect(tone(out + 4800, 4800, 240) < 0.01f, "nothing between them");

    /* steps 5 ms apart that all arrive before one look still play one after the other */
    clear(); send(0, 160, 1, 400, 0); send(0, 160, 0, 400, 5); send(0, 160, 1, 400, 10); send(0, 160, 0, 400, 15);
    play(0, 4800, 1);
    expect(peak(out + 100, 140) > 0.4f, "the first pulse");
    expect(peak(out + 440, 30) < 0.15f, "the gap between two pulses");
    expect(peak(out + 580, 140) > 0.4f, "the second pulse");
    expect(peak(out + 1400, 3000) < 0.001f, "then silence");

    /* no value for 250 ms is silence: the grips never buzz on their own */
    clear(); send(1, 160, 0, 320, 0); play(0, RATE, 1);
    expect(peak(out + 9600, 1000) > 0.7f, "a held value plays for a while");
    expect(peak(out + RATE * 3 / 10, RATE / 2) == 0, "and stops exactly at nothing");

    /* full strength, four times the gain: never past the peak, no jumps between samples */
    clear(); for (int i = 0; i < 200; i++) send(i % 2 ? 1 : 0.2f, 40 + (float)(i * 7 % 600), 1, 80 + (float)(i * 31 % 1100), (uint64_t)i * 5);
    play(0, RATE * 9 / 10, 4);
    expect(peak(out, RATE * 9 / 10) <= HAPTICS_PEAK + 1e-4f, "the peak holds");
    float jump = 0; for (int i = 1; i < RATE * 9 / 10; i++) if (fabsf(out[i] - out[i - 1]) > jump) jump = fabsf(out[i] - out[i - 1]);
    expect(jump < 0.15f, "no clicks when frequencies jump");

    /* what a game may send outside the bands, and nonsense */
    expect(haptics_freq(13, 0) > 40 && haptics_freq(13, 1) > 81 && haptics_freq(5000, 1) < 1253 && haptics_freq(NAN, 0) > 40, "frequencies stay in a Switch controller's range");
    float l[2]; haptics_levels((const float[4]){NAN, 160, -1, 320}, 1, 0.5f, l); expect(l[0] == 0 && l[1] == 0, "no amplitude from nonsense");

    /* a full queue drops what comes next and works again once read */
    clear(); for (int i = 0; i < HAPTICS_RING * 2; i++) send(0.5f, 160, 0, 320, 0);
    expect(atomic_load(&side.head) == HAPTICS_RING, "a full queue takes no more");
    play(0, BUFFER, 1); send(0, 160, 0, 320, 1);
    expect(atomic_load(&side.head) == HAPTICS_RING + 1, "and takes values again after a read");
    haptics_reset(&side); play(0, BUFFER, 1); expect(peak(out, BUFFER) == 0, "a reset is silent");

    if (failures) return 1;
    puts("haptics synth: ok");
    return 0;
}
