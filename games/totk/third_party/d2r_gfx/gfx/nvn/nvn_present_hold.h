#ifndef NVN_PRESENT_HOLD_H
#define NVN_PRESENT_HOLD_H
#include <math.h>
#include <stdint.h>

/* How long a picture stays on screen when the game is held to a rate that spans several refreshes (#2389, #1455).

   Without the display link (DM_PRESENT_LINK=0) the system holds every picture for its whole-refresh period
   (presentAfterMinimumDuration with nvn_present_min_duration). The display link's drawables refuse that call
   ("-presentAfterMinimumDuration should not be called when using CAMetalDisplayLink", probe 2026-12-02, macOS 27.2.1),
   so the link callback holds the picture itself: a tick whose target comes earlier than the previous picture's time on
   screen + its whole-refresh period (less min(1 ms, tick / 4)) does not take the next frame; the frame stays queued for
   a later tick. Before, a frame handed over just after a tick went up a refresh late and the next one on its own tick:
   33 + 17 ms at the 40 fps lock on 120 Hz instead of 25 + 25.

   The previous picture's time on screen is its target, moved by the whole refreshes it went up late: known from its
   presentedTime (counted from the smallest offset of the recent pictures, so a display that reports every picture a
   little after its target is not read as late) or, sooner, from the GPU end of its copy into the drawable (a copy that
   ends after the target goes up at the first refresh after it). With MetalFX interpolation the hold is between the
   first pictures of two game frames (the interpolated ones); the game frame of a pair keeps its own rule
   (nvn_interp_game_due). Pure C so tests/present_hold_probe.c runs the same code on simulated tick timelines. */

/* Whole refreshes in a present period; 0 when the period is shorter than (0.98 of) one refresh. */
static inline int nvn_period_whole_ticks(double period, double tick) {
    if (tick <= 0 || period < tick * 0.98) return 0;
    return (int)floor(period / tick + 0.02);
}
/* The minimum display time of a picture: the period cut down to whole refreshes, less a millisecond (a quarter refresh
   above 250 Hz); a period shorter than one refresh unchanged. Both paths use it: presentAfterMinimumDuration without
   the display link, the callback's hold with it. */
static inline double nvn_present_min_duration(double period, double tick) {
    int n = nvn_period_whole_ticks(period, tick);
    return n ? n * tick - fmin(0.001, tick / 4) : period;
}
/* The refreshes the display link holds a picture for: the period's whole refreshes when the period is (within 2 %) a
   whole number of at least two refreshes. 0 (no hold) for one refresh, for uncapped periods shorter than a refresh, and
   for a held rate the refresh rate does not divide (40 on 100 Hz: our own clock paces it, hle_nvn.c mfx_own_clock). */
static inline int nvn_link_hold_ticks(double period, double tick) {
    int n = nvn_period_whole_ticks(period, tick);
    return n >= 2 && fabs(period / tick - n) <= 0.02 ? n : 0;
}
/* MetalFX interpolation (existing rule): the game frame goes up at the refresh nearest to half a game frame after its
   interpolated picture, so the two share the frame's time evenly. */
static inline int nvn_interp_game_due(double interp_ts, double period, double tick, double tts) {
    return !(tts < interp_ts + period / 2 - tick / 2);
}

#define NVN_HOLD_OFFS 16
typedef struct {
    double first_tts;        // target of the first picture of the last game frame shown (its interpolated one, if any); 0: none
    double game_tts;         // target of that game frame's own picture; 0: not shown yet
    uint64_t game_ticket;    // its ticket (presentedTime and copy end are looked up by it)
    double off[NVN_HOLD_OFFS];   // presentedTime - target of recent game pictures (the display's constant offset)
    int noff;
    uint64_t off_ticket;     // the last ticket whose offset is in off[]
    uint64_t skipped;        // ticks the hold skipped (statistics)
} nvn_hold_state;

/* How many whole refreshes after its target the last game picture went up (0..cap). presented: its presentedTime
   (0 = not known yet, < 0 = dropped); blit_end: GPU end of its copy into the drawable (0 = not known yet). */
static inline int nvn_hold_late_ticks(nvn_hold_state *s, double presented, double blit_end, double tick, int cap) {
    if (s->game_tts <= 0 || tick <= 0) return 0;
    int late = 0;
    if (presented > 0) {
        double o = presented - s->game_tts;
        if (s->off_ticket != s->game_ticket) { s->off[s->noff++ % NVN_HOLD_OFFS] = o; s->off_ticket = s->game_ticket; }
        double floor_o = o; int n = s->noff < NVN_HOLD_OFFS ? s->noff : NVN_HOLD_OFFS;
        for (int i = 0; i < n; i++) if (s->off[i] < floor_o) floor_o = s->off[i];
        if (floor_o < 0) floor_o = 0;
        int k = (int)floor((o - floor_o) / tick + 0.5);
        if (k > late) late = k;
    }
    if (blit_end > s->game_tts) {
        int k = (int)ceil((blit_end - s->game_tts) / tick - 1e-6);
        if (k > late) late = k;
    }
    return late > cap ? cap : late;
}
/* 1: this tick (target tts) must not take the first picture of the next game frame. */
static inline int nvn_hold_skip(nvn_hold_state *s, double tts, double period, double tick, double presented, double blit_end) {
    int n = nvn_link_hold_ticks(period, tick);
    if (!n || s->first_tts <= 0 || tts <= 0) return 0;
    double anchor = s->first_tts + nvn_hold_late_ticks(s, presented, blit_end, tick, n) * tick;
    if (tts < anchor + nvn_present_min_duration(period, tick)) { s->skipped++; return 1; }
    return 0;
}
/* A tick took the first picture of a game frame (its interpolated picture, or the game frame itself). */
static inline void nvn_hold_note_first(nvn_hold_state *s, double tts, uint64_t ticket) { s->first_tts = tts; s->game_tts = 0; s->game_ticket = ticket; }
/* A tick took a game frame's own picture (after its interpolated one, or as its first picture). */
static inline void nvn_hold_note_game(nvn_hold_state *s, double tts, uint64_t ticket) { s->game_tts = tts; s->game_ticket = ticket; }
#endif
