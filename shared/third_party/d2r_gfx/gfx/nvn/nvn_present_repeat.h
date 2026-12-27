#ifndef NVN_PRESENT_REPEAT_H
#define NVN_PRESENT_REPEAT_H
/* A locked 60 on a display that can vary its refresh (ProMotion, Adaptive-Sync) running at 120, 180 or 240 Hz: the display
   link's callback shows the last picture again at a refresh with no new one (nvn_mtl.m present_again), so macOS gets a
   picture at every refresh. Given one at every second refresh, ProMotion shows them for 12.5 and 20.8 ms in turn for tens
   of seconds at a time (Ocarina of Time, M4 Max, 2026-12-27). A fixed display can only show whole refreshes and needs none
   of this; at a rate 60 does not divide (144, 165 Hz) nothing changes. Pure C: tests/present_repeat_probe.c. */
#include "nvn_present_hold.h"

/* The refreshes each picture is up for, or 0: do not repeat. */
static inline int nvn_repeat_ticks(int hz, int variable, double period) {
    if (!variable || hz < 120 || hz % 60) return 0;
    return nvn_link_hold_ticks(period, 1.0 / hz) == hz / 60 ? hz / 60 : 0;
}
/* The hold keeps each picture up for its whole time, so a late picture moves all the later ones back. The delay cannot add
   up: the newest picture takes the place of any still waiting, so none waits longer than one picture's time. What is left
   is given back: once every one of the last NVN_GIVE_BACK_N pictures had more than a refresh to spare, both in the queue
   and between the end of its copy and its target, one picture goes up a refresh early. */
#define NVN_GIVE_BACK_N 60
#define NVN_GIVE_BACK_MARGIN 0.002
typedef struct { int n; } nvn_give_back;
static inline void nvn_give_back_note(nvn_give_back *g, double waited, double copy_ahead, double tick) {
    g->n = waited > tick + NVN_GIVE_BACK_MARGIN && copy_ahead > tick + NVN_GIVE_BACK_MARGIN ? g->n + 1 : 0;
}
/* 1: the hold may let the next picture take this tick (target tts), one refresh before its time. shown: the last one's target. */
static inline int nvn_give_back_take(nvn_give_back *g, double tts, double shown, int ticks, double tick) {
    if (g->n < NVN_GIVE_BACK_N || ticks < 2 || shown <= 0 || tts < shown + (ticks - 1) * tick - 0.001) return 0;
    g->n = 0; return 1;
}
/* With a picture at every refresh the display's queue has no gap to empty in: once it is a picture too long, every copy waits
   a refresh longer for its drawable and every picture goes up a refresh late, for good (40 % uneven, 38 of 720 lost, 14 ms
   more delay; 2026-12-27). So a repeat is left out when the picture before the last one went up late: 1 = leave it out. At
   most one in NVN_DRAIN_EVERY pictures, for the next ones to show whether it helped. shown: when that picture went up (0: not
   yet known); 4 ms late is ProMotion's own unevenness, not the queue. */
#define NVN_DRAIN_EVERY 4
typedef struct { uint64_t at; } nvn_drain;
static inline int nvn_drain_take(nvn_drain *d, uint64_t ticket, double target, double shown, double now, double tick) {
    if (target <= 0 || shown < 0 || (d->at && ticket < d->at + NVN_DRAIN_EVERY)) return 0;
    if ((shown > 0 ? shown : now) - target < 0.75 * tick) return 0;
    d->at = ticket; return 1;
}
#endif
