/* The display link's hold of a picture (nvn_present_hold.h, #2389) on simulated tick timelines.

   A small model of nvn_mtl.m's link callback: ticks every refresh, each with a target L refreshes later; the game hands
   frames over on its own tick grid (mtl_link_wait_tick: a new frame every `step` ticks) plus a hand-over time; each tick
   with a queued frame takes the newest one (older ones are merged away), unless the hold says to wait; the copy into the
   drawable ends `copy` seconds after the tick, and a picture whose copy ends after its target goes up at the first
   refresh after it; its presentedTime reaches the callback a millisecond after it goes up. Interpolation (TOTK_MFX):
   the first tick takes the interpolated picture, the game frame follows by nvn_interp_game_due.

   "--old" runs the old callback (no hold) under the same checks: they must fail there. Prints one JSON line. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvn_present_hold.h"

#define MAXF 400
#define MAXP 1000
typedef struct { double t_in; int interp, interp_shown; double interp_ts; double copy_extra; } item;
typedef struct { double up; int game; long frame; } pic;
typedef struct {
    double tick, period; int step, lat, interp; long frames;
    double (*handover)(long i, double tick);   // seconds after the frame's start tick
    double (*copy)(long i, double tick);        // copy into the drawable: seconds after the tick that took it
    int own;   // paced by our own clock: no hold
} scenario;
typedef struct { pic p[MAXP]; int np; long merged; uint64_t skipped; } result;

static int pair_rule = 1;
static void run(const scenario *sc, int hold_on, result *r) {
    memset(r, 0, sizeof *r);
    item q[MAXF]; long qin = 0, qread = 0;   // q[k] is frame k
    nvn_hold_state hs; memset(&hs, 0, sizeof hs);
    double presented[MAXF] = {0}, blit_end[MAXF] = {0}, pres_known_at[MAXF], blit_known_at[MAXF];
    for (long i = 0; i < MAXF; i++) pres_known_at[i] = blit_known_at[i] = 1e30;
    long ticks = sc->frames * sc->step + 40;
    for (long k = 0; k < ticks; k++) {
        double now = k * sc->tick, tts = (k + sc->lat) * sc->tick;
        while (qin < sc->frames && qin < MAXF) {   // frames handed over before this tick
            double t_in = qin * sc->step * sc->tick + sc->handover(qin, sc->tick);
            if (t_in >= now) break;
            q[qin] = (item){t_in, sc->interp, 0, 0, 0}; qin++;
        }
        if (qread == qin) continue;
        long first = qread, tk = qin - 1;
        item *ip = &q[tk];
        int interp = ip->interp && !ip->interp_shown;
        if (!interp && ip->interp && !nvn_interp_game_due(ip->interp_ts, sc->period, sc->tick, tts)) continue;
        if (sc->own && interp && pair_rule && tk > 0 && nvn_pair_owed_own_clock(sc->period, sc->tick)) {   // paced by our own clock
            item *b = &q[tk - 1];
            if (nvn_pair_owed((uint64_t)tk + 1, (uint64_t)qread, b->interp && b->interp_shown, b->interp_ts, sc->period, sc->tick, tts)) { ip = b; tk--; interp = 0; }
        }
        if (hold_on && !sc->own && (interp || !ip->interp)) {   // the first picture of a game frame
            long g = (long)hs.game_ticket;
            double pr = g >= 0 && g < MAXF && now >= pres_known_at[g] ? presented[g] : 0;
            double be = g >= 0 && g < MAXF && now >= blit_known_at[g] ? blit_end[g] : 0;
            if (nvn_hold_applies(interp, sc->period, sc->tick) && nvn_hold_skip(&hs, tts, sc->period, sc->tick, pr, be)) {
                item *b = tk > 0 ? &q[tk - 1] : NULL;
                if (!b || !pair_rule || !nvn_pair_owed((uint64_t)tk + 1, (uint64_t)qread, b->interp && b->interp_shown, b->interp_ts, sc->period, sc->tick, tts)) continue;
                ip = b; tk--; interp = 0;
            }
        }
        if (interp) { ip->interp_shown = 1; ip->interp_ts = tts; qread = tk; }
        else qread = tk + 1;
        if (tk > first && !interp) r->merged += tk - first;
        else if (interp && tk > first) r->merged += tk - first;
        double c = now + (interp ? 0.001 : sc->copy(tk, sc->tick));
        double up = c <= tts ? tts : tts + ceil((c - tts) / sc->tick - 1e-9) * sc->tick;
        if (r->np < MAXP) r->p[r->np++] = (pic){up, !interp, tk};
        if (interp) nvn_hold_note_first(&hs, tts, (uint64_t)tk);
        else {
            if (!ip->interp) nvn_hold_note_first(&hs, tts, (uint64_t)tk);
            nvn_hold_note_game(&hs, tts, (uint64_t)tk);
            blit_end[tk] = c; blit_known_at[tk] = c; presented[tk] = up; pres_known_at[tk] = up + 0.001;
        }
    }
    r->skipped = hs.skipped;
}

/* intervals between game pictures (game) or all pictures, in whole ms, from picture `from` on */
static int intervals(const result *r, int game_only, int from, int *out, int max) {
    int n = 0; double prev = -1;
    for (int i = 0; i < r->np && n < max; i++) {
        if (game_only && !r->p[i].game) continue;
        if (r->p[i].frame < from) { prev = r->p[i].up; continue; }
        if (prev >= 0) out[n++] = (int)lround((r->p[i].up - prev) * 1000);
        prev = r->p[i].up;
    }
    return n;
}
static int count(const int *v, int n, int ms) { int c = 0; for (int i = 0; i < n; i++) c += v[i] == ms; return c; }
static int pairs(const int *v, int n, int long_ms, int short_ms) {
    int c = 0; for (int i = 0; i + 1 < n; i++) c += v[i] == long_ms && v[i + 1] == short_ms; return c;
}

/* hand-over times */
static unsigned rng = 12345;
static double urand(void) { rng = rng * 1103515245u + 12345u; return ((rng >> 8) & 0xffff) / 65536.0; }
static double jit[MAXF];
static double h_jitter(long i, double tick) { return jit[i] * tick; }   // around one refresh: some cross it
static double h_steady(long i, double tick) { (void)i; return 0.5 * tick; }
static double h_one_late(long i, double tick) { return (i == 50 ? 1.5 : 0.5) * tick; }
static double h_every7(long i, double tick) { return (i % 7 == 6 ? 1.3 : 0.4) * tick; }
static double h_drift(long i, double tick) { return (0.2 + 0.012 * i + 0.25 * jit[i]) * tick; }   // our own clock, a little slower than the refreshes, with jitter
static double c_quick(long i, double tick) { (void)i; (void)tick; return 0.002; }
static int g_lat_for_copy = 3;
static double c_one_late(long i, double tick) { return i == 50 ? g_lat_for_copy * tick + 0.002 : 0.002; }

static int failures; static const char *g_mode;
static void check(int ok, const char *what) { if (!ok) { failures++; fprintf(stderr, "[%s] FAIL: %s\n", g_mode, what); } }

int main(int argc, char **argv) {
    int hold = !(argc > 1 && !strcmp(argv[1], "--old"));
    g_mode = hold ? "hold" : "old";
    for (long i = 0; i < MAXF; i++) jit[i] = 0.90 + 0.20 * urand();
    const double t120 = 1.0 / 120, t60 = 1.0 / 60, t100 = 1.0 / 100;
    int v[MAXP], n; result r;
    char buf[160];

    /* 1. Lock 40 on 120 Hz (3 refreshes), hand-over jittering around one refresh (the reported case): steady 25 ms,
          a single 33 when the phase moves a refresh later, never 17; nothing merged away. */
    for (int lat = 1; lat <= 3; lat++) {
        scenario s = {t120, 1.0 / 40, 3, lat, 0, 300, h_jitter, c_quick, 0};
        run(&s, hold, &r); n = intervals(&r, 1, 5, v, MAXP);
        snprintf(buf, sizeof buf, "lock 40 @120 jitter lat %d: 33+17 pairs %d, 17 ms %d, 33 ms %d, 25 ms %d of %d, merged %ld", lat, pairs(v, n, 33, 17), count(v, n, 17), count(v, n, 33), count(v, n, 25), n, r.merged);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(count(v, n, 17) == 0 && count(v, n, 33) <= 1 && count(v, n, 25) >= n - 1 && r.merged == 0, buf);
    }
    /* 2. Lock 40 on 120 Hz, one frame handed over late (frame 50): one 33 (the picture before it stays a refresh longer),
          then 25 again, one refresh later than before; with the old callback a 33 + 17 pair. */
    {
        scenario s = {t120, 1.0 / 40, 3, 2, 0, 200, h_one_late, c_quick, 0};
        run(&s, hold, &r); n = intervals(&r, 1, 5, v, MAXP);
        snprintf(buf, sizeof buf, "lock 40 @120 one late hand-over: 33 %d, 17 %d, 25 %d of %d", count(v, n, 33), count(v, n, 17), count(v, n, 25), n);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(count(v, n, 33) == 1 && count(v, n, 17) == 0 && count(v, n, 25) == n - 1, buf);
    }
    /* 3. Lock 30 on 60 Hz (2 refreshes), a late hand-over every 7th frame: 50 then 33 steady, never 17. */
    {
        scenario s = {t60, 1.0 / 30, 2, 2, 0, 200, h_every7, c_quick, 0};
        run(&s, hold, &r); n = intervals(&r, 1, 5, v, MAXP);
        snprintf(buf, sizeof buf, "lock 30 @60 late every 7th: 17 %d, 50 %d, 33 %d of %d", count(v, n, 17), count(v, n, 50), count(v, n, 33), n);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(count(v, n, 17) == 0 && count(v, n, 50) <= 1 && count(v, n, 33) >= n - 1, buf);
    }
    /* 4. Lock 30 on 120 Hz (4 refreshes), the copy of frame 50 ends after its target (the GPU is late): its picture goes
          up a refresh late; the copy's end is known before the next frame's first tick, so the next one waits a refresh
          as well (33 + 33 + ... instead of 42 + 25). */
    {
        g_lat_for_copy = 2;
        scenario s = {t120, 1.0 / 30, 4, 2, 0, 200, h_steady, c_one_late, 0};
        run(&s, hold, &r); n = intervals(&r, 1, 5, v, MAXP);
        snprintf(buf, sizeof buf, "lock 30 @120 one late copy: 42 %d, 25 %d, 33 %d of %d", count(v, n, 42), count(v, n, 25), count(v, n, 33), n);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(count(v, n, 42) == 1 && count(v, n, 25) == 0 && count(v, n, 33) == n - 1, buf);
    }
    /* 4b. Lock 40 on 120 Hz, the copy of frame 50 late. With a target one refresh after its tick the copy's end is known
           in time: held as in 4. With a target three refreshes after its tick (about 30 ms, as measured on the Mac at
           100 Hz) the next frame's first tick comes before the late copy ends: nothing is known yet, so the 33 + 17
           pair stays, exactly as with the old callback (a limit of the hold, not a regression). */
    {
        g_lat_for_copy = 1;
        scenario s = {t120, 1.0 / 40, 3, 1, 0, 200, h_steady, c_one_late, 0};
        run(&s, hold, &r); n = intervals(&r, 1, 5, v, MAXP);
        snprintf(buf, sizeof buf, "lock 40 @120 lat 1 one late copy: 33 %d, 17 %d, 25 %d of %d", count(v, n, 33), count(v, n, 17), count(v, n, 25), n);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(count(v, n, 33) == 1 && count(v, n, 17) == 0 && count(v, n, 25) == n - 1, buf);
        g_lat_for_copy = 3;
        scenario s3 = {t120, 1.0 / 40, 3, 3, 0, 200, h_steady, c_one_late, 0};
        result o; run(&s3, 0, &o); run(&s3, hold, &r);
        int same = o.np == r.np; for (int i = 0; same && i < r.np; i++) same = o.p[i].up == r.p[i].up;
        n = intervals(&r, 1, 5, v, MAXP);
        snprintf(buf, sizeof buf, "lock 40 @120 lat 3 one late copy (known too late): 33 %d, 17 %d, same as old %d", count(v, n, 33), count(v, n, 17), same);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(same, buf);
    }
    /* 5. Uncapped on 120 Hz (period 1/144, under a refresh) and the 120 lock (one refresh): no hold at all, the same
          pictures as the old callback. */
    {
        scenario s = {t120, 1.0 / 144, 1, 2, 0, 300, h_jitter, c_quick, 0};
        result o; run(&s, 0, &o); run(&s, hold, &r);
        int same = o.np == r.np && r.skipped == 0; for (int i = 0; same && i < r.np; i++) same = o.p[i].up == r.p[i].up && o.p[i].frame == r.p[i].frame;
        check(same, "uncapped @120: the hold changed a picture");
        scenario s1 = {t120, 1.0 / 120, 1, 2, 0, 300, h_jitter, c_quick, 0};
        run(&s1, 0, &o); run(&s1, hold, &r);
        same = o.np == r.np && r.skipped == 0; for (int i = 0; same && i < r.np; i++) same = o.p[i].up == r.p[i].up && o.p[i].frame == r.p[i].frame;
        check(same, "lock 120 @120 (one refresh): the hold changed a picture");
        /* 40 on 100 Hz is paced by our own clock (2.5 refreshes): no hold */
        check(nvn_link_hold_ticks(1.0 / 40, t100) == 0 && nvn_link_hold_ticks(1.0 / 30, t100) == 0 && nvn_link_hold_ticks(1.0 / 144, t120) == 0
              && nvn_link_hold_ticks(1.0 / 120, t120) == 0 && nvn_link_hold_ticks(1.0 / 40, t120) == 3 && nvn_link_hold_ticks(1.0 / 30, t60) == 2
              && nvn_link_hold_ticks(1.0 / 50, t100) == 2 && nvn_link_hold_ticks(1.0 / 60, t120) == 2, "hold ticks per rate");
    }
    /* 6. Interpolation 30+30 on 120 Hz (game frame 4 refreshes), hand-over jittering around one refresh: the first
          pictures of two game frames never come closer than 4 refreshes, so every picture is 17 ms (2 + 2). */
    {
        scenario s = {t120, 1.0 / 30, 4, 2, 1, 200, h_jitter, c_quick, 0};
        run(&s, hold, &r); n = intervals(&r, 0, 5, v, MAXP);
        snprintf(buf, sizeof buf, "30+30 @120 jitter: 8 ms %d, 25 ms %d, 17 ms %d of %d pictures", count(v, n, 8), count(v, n, 25), count(v, n, 17), n);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        check(count(v, n, 8) == 0 && count(v, n, 25) <= 1 && count(v, n, 17) >= n - 1, buf);
    }
    /* 6b. Interpolation 60+60 on 120 Hz: the pair fills its two refreshes, so there is none to hold for; the same pictures
           as the old callback, with nothing skipped. 30+30 and 40+40 there have refreshes to spare and keep the hold. */
    {
        scenario s = {t120, 1.0 / 60, 2, 2, 1, 200, h_jitter, c_quick, 0};
        result o; run(&s, 0, &o); run(&s, hold, &r);
        int same = o.np == r.np && r.skipped == 0; for (int i = 0; same && i < r.np; i++) same = o.p[i].up == r.p[i].up && o.p[i].frame == r.p[i].frame;
        check(same, "60+60 @120: the hold changed a picture");
        check(!nvn_hold_applies(1, 1.0 / 60, t120) && nvn_hold_applies(1, 1.0 / 40, t120) && nvn_hold_applies(1, 1.0 / 30, t120)
              && nvn_hold_applies(0, 1.0 / 60, t120) && !nvn_hold_applies(0, 1.0 / 120, t120), "where the hold applies");
        check(!nvn_interp_pair_fits(60, 60) && !nvn_interp_pair_fits(50, 60) && nvn_interp_pair_fits(40, 60) && nvn_interp_pair_fits(30, 60)
              && nvn_interp_pair_fits(60, 120) && nvn_interp_pair_fits(60, 100) && nvn_interp_pair_fits(0, 60), "a display with room for the pair");
    }
    /* 6c. 40+40 on 120 Hz with one late frame: every game picture still goes up. Without nvn_pair_owed the frames after it
           push each other's out (24 of 200 in this model; the game stayed in that state). On an 80 Hz link every picture lasts 12.5 ms. */
    {
        int lost[2];
        for (int rule = 0; rule < 2; rule++) {
            pair_rule = rule; lost[rule] = 0;
            for (int lat = 1; lat <= 3; lat++) {
                scenario s = {t120, 1.0 / 40, 3, lat, 1, 200, h_one_late, c_quick, 0};
                run(&s, hold, &r); int game = 0; for (int i = 0; i < r.np; i++) game += r.p[i].game;
                if (200 - game > lost[rule]) lost[rule] = 200 - game;
            }
        }
        pair_rule = 1;
        snprintf(buf, sizeof buf, "40+40 @120 after one late frame: %d game pictures of 200 lost (%d without the rule)", lost[1], lost[0]);
        fprintf(stderr, "[%s] %s\n", g_mode, buf);
        if (hold) check(lost[1] == 0 && lost[0] >= 20, buf);
        scenario e = {1.0 / 80, 1.0 / 40, 2, 2, 1, 200, h_steady, c_quick, 0};
        run(&e, hold, &r); int even = 1; for (int i = 11; i < r.np; i++) even &= fabs(r.p[i].up - r.p[i - 1].up - 0.0125) < 1e-9;
        check(even && r.merged == 0, "40+40 on an 80 Hz link: 12.5 ms each");
        for (int rule = 0; rule < 2; rule++) {   // our own clock drifting over the 80 Hz refreshes
            pair_rule = rule; scenario d = {1.0 / 80, 1.0 / 40, 2, 2, 1, 200, h_drift, c_quick, 1};
            run(&d, hold, &r); int game = 0; for (int i = 0; i < r.np; i++) game += r.p[i].game; lost[rule] = 200 - game;
        }
        pair_rule = 1; snprintf(buf, sizeof buf, "40+40 by our own clock on an 80 Hz link: %d game pictures of 200 lost (%d without the rule)", lost[1], lost[0]);
        fprintf(stderr, "[%s] %s\n", g_mode, buf); check(lost[1] <= 1, buf);
        check(!nvn_pair_owed_own_clock(1.0 / 165, t120) && nvn_pair_owed_own_clock(1.0 / 50, t120), "where the pair rule applies without the hold");
        check(nvn_pair_link_hz(120, 40, 1) == 80 && nvn_pair_link_hz(120, 40, 0) == 120 && nvn_pair_link_hz(120, 60, 1) == 120
              && nvn_pair_link_hz(120, 0, 1) == 120 && nvn_pair_link_hz(60, 40, 1) == 60, "which rate the link asks for");
    }
    /* 7. Minimum durations: the same function as presentAfterMinimumDuration's (24.0 ms for 40 on 120 Hz). */
    check(fabs(nvn_present_min_duration(1.0 / 40, t120) - (3 * t120 - 0.001)) < 1e-9 && nvn_present_min_duration(1.0 / 144, t120) == 1.0 / 144
          && fabs(nvn_present_min_duration(1.0 / 40, t100) - (2 * t100 - 0.001)) < 1e-9, "minimum duration");
    /* 8. A display that reports every picture 5 ms after its target (above half a refresh at 120 Hz... below: 4.17):
          the constant offset is not read as lateness, lock 30 @120 stays at 33 ms. */
    {
        nvn_hold_state hs; memset(&hs, 0, sizeof hs); int skips = 0;
        for (int i = 0; i < 40; i++) {
            double tts = 1 + i * 4 * t120;
            if (i) { double t1 = tts - 3 * t120 + 1e-6;   // the first tick after the previous one's minimum (one refresh short)
                     skips += !nvn_hold_skip(&hs, t1, 1.0 / 30, t120, hs.game_tts + 0.005, 0);
                     skips += nvn_hold_skip(&hs, tts, 1.0 / 30, t120, hs.game_tts + 0.005, 0); }
            nvn_hold_note_first(&hs, tts, (uint64_t)i); nvn_hold_note_game(&hs, tts, (uint64_t)i);
        }
        check(skips == 0, "a constant presentedTime offset held pictures");
    }
    printf("{\"status\": \"%s\", \"mode\": \"%s\", \"failures\": %d}\n", failures ? "fail" : "pass", g_mode, failures);
    return failures ? 1 : 0;
}
