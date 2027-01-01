#ifndef NVN_PRESENT_LINE_H
#define NVN_PRESENT_LINE_H
/* The line of finished pictures waiting for the screen when the game runs on its own clock and the display link does not show
   them (nvn_mtl.m direct_wanted). Both run at the same rate, so whatever waits at the start, or after a late picture, waits for
   good: 40 ms and more. This says when to move the game's beat back by one refresh, which shortens the line by one refresh
   without the screen showing anything uneven: once the shortest wait of the last pictures leaves more than enough room.
   Pictures are looked at in groups of a second. A move followed by a late picture was one too many: the next one then takes eight
   times as many groups, at most a minute's; a hitch (loading, a stall) says nothing about it. A line of four refreshes moves
   after ten pictures whatever was learnt: there is room for it.
   Pure C: tests/present_line_probe.c. */
#define NVN_LINE_N 60            // pictures in a group, about a second
#define NVN_LINE_GROUPS_MAX 60
#define NVN_LINE_SOON 10
#define NVN_LINE_ROOM 0.006      // over two refreshes: what is left after a move is a refresh and this
#define NVN_LINE_WATCH 180       // pictures after a move in which a late one counts against it
#define NVN_LINE_QUICK 90        // pictures after the start or a return to the window in which all the spare refreshes go at once
#define NVN_LINE_QUICK_N 4       // after this many pictures
#define NVN_LINE_QUICK_SKIP 8    // pictures already in the line when it moved: they say nothing about it
typedef struct { int n, groups, need, since, quick, skip; double least; } nvn_line;   // n, least: this group; groups: with room, in a row
/* waited: from the end of the GPU's work on the picture to the screen (s). refreshes: how long the one before it was up, of the
   ticks it should have been. Returns the refreshes to move the beat back by now: one, or while quick runs (the caller sets it to
   NVN_LINE_QUICK when the pictures start) all that can be spared: one at a time took 0.5 to 1.5 s, felt as a late camera. */
static inline int nvn_line_note(nvn_line *l, double waited, int refreshes, int ticks, double tick) {
    if (!l->need) l->need = 1;
    if (l->quick > 0) {
        if (!--l->quick) { l->n = l->skip = 0; return 0; }
        if (l->skip) { l->skip--; return 0; }
        if (!l->n || waited < l->least) l->least = waited;
        const int spare = (int)((l->least - 2 * tick - NVN_LINE_ROOM) / tick);
        if (++l->n < NVN_LINE_QUICK_N) return 0;
        l->n = 0; if (spare < 1) return 0;
        l->skip = NVN_LINE_QUICK_SKIP; return spare;
    }
    if (l->since) {
        if (refreshes > ticks && refreshes <= ticks + 2) { l->need = l->need * 8 < NVN_LINE_GROUPS_MAX ? l->need * 8 : NVN_LINE_GROUPS_MAX; l->since = 0; }
        else if (++l->since > NVN_LINE_WATCH) { l->since = 0; l->need = 1; }
    }
    if (!l->n || waited < l->least) l->least = waited;
    l->n++;
    if (l->least <= 2 * tick + NVN_LINE_ROOM) l->groups = 0;   // no room in this group
    else if ((l->n >= NVN_LINE_SOON && l->least > 4 * tick) || (l->n >= NVN_LINE_N && ++l->groups >= l->need)) { l->n = l->groups = 0; l->since = 1; return 1; }
    if (l->n >= NVN_LINE_N) l->n = 0;
    return 0;
}
#endif
