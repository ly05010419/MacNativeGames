/* Fixture for tests/test_oot_gpu_span.py: the per-frame GPU accounting and the watchdog's elapsed-time helper gpu_stall_ns
   of games/oot are spliced in from nvn_mtl.m and totk_sysload.c as written, and driven with synthetic command-buffer
   completions. No Metal, no device, no game data.
   The markers below are replaced by production source; everything else is the harness. */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* ---- the production pieces ---- */
typedef struct { double last_end, busy; } sysload_busy;   /* totk_sysload.h */
/* SYSLOAD_ADD */
/* RING */
/* COUNTERS */
/* WATCHDOG */
/* WATCHDOG_ACTIVE */
static void gpu_watchdog_start(void) {}   /* the watchdog thread itself is not under test */
static void sysload_note_gpu(double start_s, double end_s);
/* TAG_BEGIN */
/* TAG_DONE */
/* READERS */

/* ---- the harness ---- */
static sysload_busy g_busy;
static int g_note_calls;
static double g_note_added;
/* The game's own callback forwards to sysload_busy_add under a mutex (totk_sysload.c); here it is single-threaded. */
static void sysload_note_gpu(double start_s, double end_s) { g_note_calls++; g_note_added += sysload_busy_add(&g_busy, start_s, end_s); }

static int failures;
static void expect(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; } }
static void expect_eq(double got, double want, const char *what) {
    double d = got - want; if (d < 0) d = -d;
    if (!(d <= 1e-6)) { fprintf(stderr, "FAIL: %s (got %.6f, want %.6f)\n", what, got, want); failures++; }
}

/* One command buffer of frame f, committed and then completed with this GPU pair. */
static void buffer(uint64_t f, double g0, double g1) { gpu_tag_begin(f); gpu_tag_done(f, g0, g1); }

/* A valid pair is counted: 1 ms of GPU time, and the span is the pair itself. */
static void valid_interval_counted(void) {
    buffer(1, 105.000, 105.001);
    uint64_t t0 = 0, t1 = 0;
    expect_eq(mtl_gpu_ms(1), 1.0, "a valid pair gives 1 ms");
    expect(mtl_gpu_span(1, &t0, &t1) == 1, "a valid pair reports a span");
    expect_eq((double)t0, 105.000 * 1e9, "the span starts at GPUStartTime");
    expect_eq((double)t1, 105.001 * 1e9, "the span ends at GPUEndTime");
}

/* A zero start with a positive end is dropped, and the frame still finishes: pending reaches zero, so the reader
   answers instead of staying at -1, and the watchdog still sees a completion. This is the pair captured on 2026-11-12
   (g0 = 0.000000000, g1 = 588279.960720750); the old rule charged the frame the whole clock. */
static void zero_start_dropped(void) {
    uint64_t before = atomic_load(&g_cbw_completed);
    buffer(2, 0.0, 588279.960720750);
    uint64_t t0 = 0, t1 = 0;
    expect_eq(mtl_gpu_ms(2), 0.0, "a zero start adds no GPU time");
    expect(mtl_gpu_ms(2) >= 0, "the frame still finishes (pending reached zero)");
    expect(mtl_gpu_span(2, &t0, &t1) == 0, "a zero start leaves no span");
    expect(atomic_load(&g_cbw_completed) == before + 1, "the watchdog still counts the completion");
    expect(atomic_load(&g_cbw_last_done_ns) != 0, "the watchdog still marks the time of the completion");
}

/* The realistic frame: several command buffers, one of them with no start time. The good ones are counted whole. */
static void zero_start_beside_good_ones(void) {
    gpu_tag_begin(3); gpu_tag_begin(3); gpu_tag_begin(3);
    gpu_tag_done(3, 200.000, 200.002);
    gpu_tag_done(3, 0.0, 588300.0);
    gpu_tag_done(3, 200.004, 200.005);
    uint64_t t0 = 0, t1 = 0;
    expect_eq(mtl_gpu_ms(3), 3.0, "only the two usable buffers are counted");
    expect(mtl_gpu_span(3, &t0, &t1) == 1, "the frame reports a span");
    expect_eq((double)t0, 200.000 * 1e9, "the span starts at the earliest usable start");
    expect_eq((double)t1, 200.005 * 1e9, "the span ends at the latest usable end");
}

/* Unchanged: an empty interval was already dropped, and the frame still finishes. */
static void empty_interval_dropped(void) {
    uint64_t before = atomic_load(&g_cbw_completed);
    buffer(4, 300.0, 300.0);
    expect_eq(mtl_gpu_ms(4), 0.0, "an empty interval adds no GPU time");
    expect(atomic_load(&g_cbw_completed) == before + 1, "the watchdog counts the empty interval too");
}

/* The load line. sysload_busy_add clamps the start to the end of the last interval, so a zero start is only harmless
   when the real work began at or before that end. After a gap it is not: with last_end = 100 s, the real interval
   [105, 106] adds 1 s and the pair (0, 106) would add 6. The guard keeps the bad pair away from the accumulator. */
static void load_line_after_a_gap(void) {
    g_busy.last_end = 100.0; g_busy.busy = 0.0;
    g_note_calls = 0; g_note_added = 0.0;
    buffer(5, 0.0, 106.0);
    expect(g_note_calls == 0, "a zero start never reaches the load line");
    expect_eq(g_busy.busy, 0.0, "a zero start adds no busy time after a gap");
    buffer(6, 105.0, 106.0);
    expect(g_note_calls == 1, "a valid pair reaches the load line");
    expect_eq(g_busy.busy, 1.0, "a valid pair adds its own second, not the gap");
}

/* Unchanged: when the slot already belongs to a later frame, nothing is charged and this frame's count is not touched. */
static void slot_already_reused(void) {
    gpu_tag_begin(7);
    int pending_before = atomic_load(&g_gpu[7 % GRING].pending);
    uint64_t completed_before = atomic_load(&g_cbw_completed);
    gpu_tag_begin(7 + GRING);                 /* the same slot, a later frame: the slot is re-armed */
    gpu_tag_done(7, 400.0, 400.001);          /* the late completion of the frame that left */
    expect(atomic_load(&g_gpu[7 % GRING].pending) == 1, "a late completion does not touch the new frame's count");
    expect(atomic_load(&g_cbw_completed) == completed_before + 1, "the watchdog counts the late completion");
    expect(pending_before == 1, "the frame had one buffer outstanding");
    expect_eq(mtl_gpu_ms(7), -1.0, "the frame that left reports nothing");
}
/* The watchdog's elapsed time. The reference is stamped by the submit and completion threads and can be newer than the
   watchdog's own reading; without the guard now - ref underflows and a 10 s limit fires at once. Captured 2026-11-14,
   twice in one hour: 18446744074 s printed, and a healthy game aborted. */
static void watchdog_elapsed_never_wraps(void) {
    expect_eq((double)gpu_stall_ns(1000000000ull, 0, 500000000ull), 500000000.0, "the commit that started the wait is the reference");
    expect_eq((double)gpu_stall_ns(1000000000ull, 600000000ull, 500000000ull), 400000000.0, "a later completion is the reference");
    expect_eq((double)gpu_stall_ns(1000000000ull, 0, 0), 0.0, "nothing submitted: no elapsed time");
    expect_eq((double)gpu_stall_ns(1000000000ull, 1290000000ull, 0), 0.0, "a reference newer than the reading is no elapsed time");
    expect_eq((double)gpu_stall_ns(1000000000ull, 0, 1000000001ull), 0.0, "a reference one nanosecond newer is no elapsed time");
    expect_eq((double)gpu_stall_ns(21000000000ull, 0, 10000000000ull), 11000000000.0, "a real hang keeps counting past the limit");
}

/* One wait, looked at every second as the watchdog does. The process stands still for `gap` seconds in the middle; the GPU
   finishes nothing from second 5 on (a hang) or goes on finishing. Returns the second a 10 s limit fires at, 0 for never. */
static int watched(int gap, int hang) {
    const uint64_t s = 1000000000ull;
    uint64_t looked = 100 * s, from = 0, first = 100 * s, done = 0;
    for (int at = 1; at <= 60 + gap; at += at == 8 ? 1 + gap : 1) {   /* the look after the eighth comes `gap` seconds late */
        uint64_t now = (100 + (uint64_t)at) * s;
        if (at <= 5 || (!hang && at != 9 + gap)) done = now;           /* nothing finished yet at the first look back */
        from = gpu_watch_from(looked, now, from); looked = now;
        if (gpu_stall_ns(now, done, from > first ? from : first) > 10 * s) return at;
    }
    return 0;
}
static void watchdog_ignores_time_it_did_not_run(void) {
    expect(watched(0, 0) == 0, "a GPU that finishes its work is left alone");
    expect(watched(0, 1) == 16, "a hang is found 11 s after the last completion");
    expect(watched(53, 0) == 0, "a process that stood still for 53 s is not a GPU hang");
    expect(watched(53, 1) == 9 + 53 + 11, "a hang is still found once the process goes on");
}

/* Inactive/resume watchdog gating: while inactive no elapsed time is charged, and after resuming the reference is
   re-anchored at resume so inactive wall-clock time (Control Center, app switcher, lock screen) never triggers abort. */
static void watchdog_inactive_and_resume_anchored(void) {
    const uint64_t s = 1000000000ull;
    expect_eq((double)gpu_stall_active_ns(25 * s, 10 * s, 10 * s, 1, 0), 0.0,
              "an inactive app charges no stall time");
    expect_eq((double)gpu_stall_active_ns(25 * s, 10 * s, 10 * s, 0, 24 * s), (double)(1 * s),
              "resume re-anchors elapsed stall time");
    expect_eq((double)gpu_stall_active_ns(25 * s, 10 * s, 10 * s, 0, 5 * s), (double)(15 * s),
              "an older resume does not hide a real active hang");
    expect_eq((double)gpu_stall_active_ns(25 * s, 10 * s, 10 * s, 0, 26 * s), 0.0,
              "a resume newer than now never underflows");
}

/* Combined simulation of process freeze (`gpu_watch_from`) and iOS inactive/resume (`gpu_stall_active_ns`):
   the watchdog ticks every second; while inactive the CPU keeps ticking (no >3 s gap) so `gpu_watch_from` stays idle,
   yet inactive wall-clock time is not charged and resume re-anchors the wait. When both `from` and `resumed` are set,
   the newer anchor wins, and a real hang after the newer anchor still fires after 10 s. */
static int watched_combined(int inactive_from, int inactive_until, int gap_at, int gap, int hang) {
    const uint64_t s = 1000000000ull;
    uint64_t looked = 100 * s, from = 0, first = 100 * s, done = 0, resumed = 0;
    int was_inactive = 0;
    for (int at = 1; at <= 80 + gap; at += (gap > 0 && at == gap_at) ? 1 + gap : 1) {
        uint64_t now = (100 + (uint64_t)at) * s;
        from = gpu_watch_from(looked, now, from); looked = now;
        int inactive = (inactive_from > 0 && at >= inactive_from && at < inactive_until);
        if (was_inactive && !inactive) resumed = (100 + (uint64_t)inactive_until) * s;
        was_inactive = inactive;
        if (inactive) continue;
        if (at <= 5 || (!hang && at != inactive_until && !(gap > 0 && at == gap_at + 1 + gap))) done = now;
        uint64_t eff_first = from > first ? from : first;
        if (gpu_stall_active_ns(now, done, eff_first, 0, resumed) > 10 * s) return at;
    }
    return 0;
}
static void watchdog_freeze_and_resume_compose(void) {
    const uint64_t s = 1000000000ull;
    expect_eq((double)gpu_stall_active_ns(50 * s, 10 * s, 40 * s, 0, 45 * s), (double)(5 * s),
              "newer resume wins over older freeze anchor");
    expect_eq((double)gpu_stall_active_ns(50 * s, 10 * s, 46 * s, 0, 40 * s), (double)(4 * s),
              "newer freeze anchor wins over older resume");
    expect_eq((double)gpu_stall_active_ns(60 * s, 10 * s, 46 * s, 0, 45 * s), (double)(14 * s),
              "real hang past both freeze and resume anchors still fires");
    expect(watched_combined(8, 28, 0, 0, 0) == 0,
           "20 s inactive with 1 s watchdog ticks does not false-fire on resume");
    expect(watched_combined(8, 28, 0, 0, 1) == 28 + 11,
           "real hang after iOS resume fires 11 s after resume");
    expect(watched_combined(43, 55, 10, 30, 0) == 0,
           "freeze followed by inactive/resume does not false-fire");
    expect(watched_combined(43, 55, 10, 30, 1) == 55 + 11,
           "real hang after freeze then inactive/resume fires 11 s after resume");
    expect(watched_combined(8, 20, 22, 30, 0) == 0,
           "inactive/resume followed by freeze does not false-fire");
    expect(watched_combined(8, 20, 22, 30, 1) == 22 + 1 + 30 + 11,
           "real hang after inactive/resume then freeze fires 11 s after thaw");
}

int main(void) {
    valid_interval_counted();
    zero_start_dropped();
    zero_start_beside_good_ones();
    empty_interval_dropped();
    load_line_after_a_gap();
    slot_already_reused();
    watchdog_elapsed_never_wraps();
    watchdog_ignores_time_it_did_not_run();
    watchdog_inactive_and_resume_anchored();
    watchdog_freeze_and_resume_compose();
    if (failures) { fprintf(stderr, "%d checks failed\n", failures); return 1; }
    printf("GPU span accounting: 10 cases passed\n");
    return 0;
}
