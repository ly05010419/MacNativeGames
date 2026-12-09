/* The veneer of patch_emit_wait runs here natively; verify_emit_wait_patch.py assembles it from the production words.
 * The emitter's by-time emission is written out below as Breath of the Wild's code does it (1.9.0 main+0x4ecc4..0x4ee68,
 * 1.6.0 main+0x1d5aa24..0x1d5acb0): no original game instructions are loaded.
 *
 * What is checked: an emitter whose attempts can come up empty (a rate under 1 a frame, as the shrines' mist) must emit
 * as many particles a second of real time at any frame rate as the console does at 30 fps, in real time and in slow
 * motion, with a steady and a jittering step; at 30 fps the births must be the shipped ones, frame for frame. Under
 * 30 fps the game's code still makes one attempt a rendered frame at most, so an emitter that needs more than that
 * emits what one attempt a frame gives. The shipped clear is the negative control. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The veneer: counter = what the site would store, from the site's registers (s0 counter, s1 interval, s8 step). */
extern void emit_wait(const float *ratio, float *counter_out, float counter, float interval, float step);

struct emitter { float counter, saving, interval; };
struct run { double births, console_frames; uint64_t trace; };

/* One frame of the by-time branch; returns the particles emitted. cure 0: the shipped clear. */
static int frame(struct emitter *e, float step, float rate, const float *ratio, int cure) {
    if (!(e->counter >= e->interval)) { e->counter += step; return 0; }   /* fcmp / b.ge: an attempt only at or past the interval */
    e->saving += rate;
    int n = (int)e->saving;
    if (!n) {
        if (cure) emit_wait(ratio, &e->counter, e->counter, e->interval, step);
        else e->counter = 0;
        return 0;
    }
    e->saving -= (float)n;
    e->counter = (e->counter - e->interval) + step;
    return n;
}

static uint32_t g_seed;
static double noise(void) { g_seed = g_seed * 1664525u + 1013904223u; return (double)(g_seed >> 8) / 8388608.0 - 1.0; }   /* -1..1 */

/* console_frames of real time at `fps`: the step is the frame's length in 30 fps frames (the mean of the last five
   present intervals, as the runtime samples it) x the time speed. late: the page already holds the next frame's ratio
   when the emitter reads it (presents come from another thread). */
static struct run play(double fps, double jitter, float speed, float rate, float interval, int cure, int late, double console_frames) {
    struct emitter e = {0, 0.01f, interval};
    struct run r = {0, 0, 1469598103934665603ull};
    double last[5]; for (int i = 0; i < 5; i++) last[i] = 1.0 / fps;
    g_seed = 12345u;
    float next_ratio = (float)(1.0 / fps) * 30.0f;
    for (uint64_t f = 0; r.console_frames < console_frames; f++) {
        float ratio = next_ratio;
        last[f % 5] = (1.0 / fps) * (1.0 + jitter * noise());
        double mean = (last[0] + last[1] + last[2] + last[3] + last[4]) / 5;
        next_ratio = (float)mean * 30.0f;
        float step = speed * ratio;
        int n = frame(&e, step, rate, late ? &next_ratio : &ratio, cure);
        r.births += n;
        r.console_frames += ratio;
        if (n) r.trace = (r.trace ^ (f * 31 + (uint64_t)n)) * 1099511628211ull;
    }
    return r;
}

static int fail(const char *what, double fps, double jitter, float speed, float rate, float interval, double got, double want) {
    fprintf(stderr, "%s: %g fps, jitter %g, time speed %g, rate %g, interval %g: %.6g, expected %.6g\n", what, fps, jitter,
            (double)speed, (double)rate, (double)interval, got, want);
    return 1;
}

int main(void) {
    /* 1. The veneer's arithmetic, bit for bit: min(counter - interval, 2 step) + (step - step / ratio). */
    unsigned checks = 0;
    const float counters[] = {1.0f, 1.0000001f, 1.25f, 1.4999f, 2.0f, 3.5f, 64.0f, 1000.0f};
    const float intervals[] = {1.0f, 2.0f, 4.0f, 1.5f};
    const float steps[] = {1.0f, 0.99999f, 0.5f, 0.4992f, 0.18183f, 0.125f, 0.0625f, 1.5f, 2.0f, 0.0f};
    const float ratios[] = {1.0f, 0.99999f, 1.00002f, 0.5f, 0.4992f, 0.18183f, 0.125f, 1.5f, 2.0f, 0.03f};
    for (unsigned c = 0; c < sizeof counters / sizeof *counters; c++)
        for (unsigned i = 0; i < sizeof intervals / sizeof *intervals; i++)
            for (unsigned s = 0; s < sizeof steps / sizeof *steps; s++)
                for (unsigned r = 0; r < sizeof ratios / sizeof *ratios; r++) {
                    volatile float over = counters[c] - intervals[i];
                    volatile float cap = steps[s] + steps[s];
                    volatile float kept = over < cap ? over : cap;
                    volatile float console_step = steps[s] / ratios[r];
                    volatile float less = steps[s] - console_step;
                    volatile float want = kept + less;
                    float got = -77.0f;
                    emit_wait(&ratios[r], &got, counters[c], intervals[i], steps[s]);
                    if (memcmp(&got, (const void *)&want, 4)) return fail("veneer arithmetic", 0, 0, steps[s], counters[c], intervals[i], got, want);
                    checks++;
                }
    /* On the console's grid (ratio 1.0, the counter on the interval) it is the shipped +0.0. */
    for (unsigned i = 0; i < 3; i++) {
        const float one = 1.0f; float got = -1.0f; uint32_t bits;
        emit_wait(&one, &got, intervals[i], intervals[i], 1.0f);
        memcpy(&bits, &got, 4);
        if (bits) return fail("30 fps value", 30, 0, 1, 0, intervals[i], got, 0);
        checks++;
    }
    /* A counter far over the interval is not carried along: after one empty attempt it is within two steps of 0. */
    {
        const float half = 0.5f; float got = -1.0f;
        emit_wait(&half, &got, 1000.0f, 1.0f, 0.5f);
        if (!(got <= 1.0f)) return fail("runaway counter", 60, 0, 1, 0, 1, got, 0);
        checks++;
    }

    /* 2. Particles a console frame of real time, against the console at 30 fps. */
    const double rates_hz[] = {30, 60, 120, 144, 165, 240, 24, 20};
    const float emission[] = {0.266f, 0.1f, 0.5f, 0.9f};
    const float waits[] = {1.0f, 2.0f, 4.0f};
    const float speeds[] = {1.0f, 0.25f, 0.0625f};   /* real time, and two slow motions whose steps are exact in binary */
    const double span = 300000;
    unsigned scenarios = 0;
    double worst = 0, worst_slow = 0;
    for (unsigned s = 0; s < sizeof speeds / sizeof *speeds; s++)
        for (unsigned e = 0; e < sizeof emission / sizeof *emission; e++)
            for (unsigned w = 0; w < sizeof waits / sizeof *waits; w++) {
                struct run console = play(30, 0, speeds[s], emission[e], waits[w], 0, 0, span);
                struct run same = play(30, 0, speeds[s], emission[e], waits[w], 1, 0, span);
                if (same.trace != console.trace || same.births != console.births)
                    return fail("at 30 fps the cure must emit as shipped, frame for frame", 30, 0, speeds[s], emission[e], waits[w], same.births, console.births);
                double want = console.births / console.console_frames;
                for (unsigned h = 0; h < sizeof rates_hz / sizeof *rates_hz; h++)
                    for (int j = 0; j < 3; j++)
                        for (int late = 0; late < 2; late++) {
                            const double jitter = j == 0 ? 0 : j == 1 ? 0.02 : 0.15;
                            if (rates_hz[h] == 30 && !j) continue;
                            struct run got = play(rates_hz[h], jitter, speeds[s], emission[e], waits[w], 1, late, span);
                            /* one attempt a rendered frame at most: rate x fps / 30 particles a console frame */
                            const double ceiling = emission[e] * rates_hz[h] / 30;
                            const double aim = rates_hz[h] < 30 && ceiling < want ? ceiling : want;
                            double off = fabs(got.births / got.console_frames / aim - 1);
                            const double limit = speeds[s] == 1.0f && rates_hz[h] >= 30 ? 0.01 : 0.025;
                            if (off > limit)
                                return fail("particles a second differ from the console's", rates_hz[h], jitter, speeds[s], emission[e], waits[w],
                                            got.births / got.console_frames, aim);
                            if (speeds[s] == 1.0f) { if (off > worst) worst = off; } else if (off > worst_slow) worst_slow = off;
                            scenarios++;
                        }
            }

    /* 3. The negative control and the report: the shrines' mist (rate 0.266, interval 1, life 150 console frames). */
    const float mist = 0.266f;
    struct run console = play(30, 0, 1, mist, 1, 0, 0, span);
    double per_particle = console.console_frames / console.births;
    struct run shipped_165 = play(165, 0.02, 1, mist, 1, 0, 0, span), shipped_60 = play(60, 0.02, 1, mist, 1, 0, 0, span);
    struct run shipped_30 = play(30, 0.02, 1, mist, 1, 0, 0, span);
    struct run cured_165 = play(165, 0.02, 1, mist, 1, 1, 0, span), cured_60 = play(60, 0.02, 1, mist, 1, 1, 0, span);
    struct run cured_30 = play(30, 0.02, 1, mist, 1, 1, 0, span);
    double excess_165 = (shipped_165.births / shipped_165.console_frames) * per_particle;
    double excess_60 = (shipped_60.births / shipped_60.console_frames) * per_particle;
    double lock_30 = (shipped_30.births / shipped_30.console_frames) * per_particle;
    if (excess_165 < 1.3) return fail("negative control: shipped at 165 fps must emit over 1.3x", 165, 0.02, 1, mist, 1, excess_165, 1.44);
    if (lock_30 > 0.92) return fail("negative control: shipped at a jittering 30 fps must emit under 0.92x", 30, 0.02, 1, mist, 1, lock_30, 0.85);
    printf("{\"status\":\"pass\",\"veneer_checks\":%u,\"scenarios\":%u,\"worst_difference\":%.5f,\"worst_difference_slow_motion\":%.5f,"
           "\"mist_console_frames_per_particle\":%.3f,\"mist_alive_console\":%.1f,"
           "\"mist_alive_shipped\":{\"30\":%.1f,\"60\":%.1f,\"165\":%.1f},\"mist_alive_cured\":{\"30\":%.1f,\"60\":%.1f,\"165\":%.1f},"
           "\"shipped_165_excess\":%.3f,\"shipped_60_excess\":%.3f,\"shipped_locked_30\":%.3f}\n",
           checks, scenarios, worst, worst_slow, per_particle, 150 / per_particle,
           150 / per_particle * lock_30, 150 / per_particle * excess_60, 150 / per_particle * excess_165,
           150 * cured_30.births / cured_30.console_frames, 150 * cured_60.births / cured_60.console_frames,
           150 * cured_165.births / cured_165.console_frames, excess_165, excess_60, lock_30);
    return 0;
}
