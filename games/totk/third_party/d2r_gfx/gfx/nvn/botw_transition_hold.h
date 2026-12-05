/* Breath of the Wild (#2138, 2026-12-04): the frames between the world's last picture and the next menu's first are not
   presented while they fall inside the game's 30 Hz frame.

   Opening the D-pad quick select, the game stops drawing the world at once (no 3D passes, its composite target cleared
   to 0 and only the HUD drawn over it) and draws the quick select's layout, its frozen background included, one 30 Hz
   game frame later (the layout's step). At the shipped 30 fps that game frame is the next presented one, so the cleared
   picture is never seen. With the real-time frame step (VFR ratio 0.18 at about 150 fps) the game draws 4 to 6 frames
   in that game frame, each the HUD alone over black: the "white / black frame" of the issue. Measured
   (scratch/runs/2026-12/botw-2138): r2 r3 r4 r6 r8 every press 4 to 6 such frames (pass dumps: no draw of the layout,
   the game's own commands); r11 at 30 fps (frame lock, ratio 0.998) 0, 0, 1, 0.

   This is a patch on the presentation, not on the game's logic: such a frame is left out (the screen keeps the last
   world picture, as at 30 fps) when it draws no world (no depth-stencil clear, no compute dispatch, fewer than
   BOTW_TH_WORLD_DRAWS draws) and its game time since the last frame that drew the world (BOTW_TH_WORLD_DRAWS or more
   draws) is under one 30 Hz frame plus its own step (the layout appeared up to one presented frame after the 30 Hz boundary: 6 frames at 6.56 ms steps).
   A frame that draws the world, a menu frame after that window and anything with no world before it (title, loading)
   are presented as before. The root fix would make the game draw the layout in the same frame the world stops
   (its quick select code), not found yet. TOTK_TRANSITION_HOLD=0: every frame presented, as before. */
#ifndef BOTW_TRANSITION_HOLD_H
#define BOTW_TRANSITION_HOLD_H
#include <stdint.h>

enum { BOTW_TH_WORLD_DRAWS = 200,   /* a world frame without depth clear or compute still drew 500+ (frames.tsv r6 r8 r11) */
       BOTW_TH_MAX_RUN = 16 };      /* never more in a row, whatever the steps say */

typedef struct { double since_world; int after_world, run; } botw_th_state;

/* This frame's work (depth-stencil clears, compute dispatches, draws) and the game time it added (seconds; 0: the
   real-time frame step is off): 1 = leave it out. */
static inline int botw_th_decide(botw_th_state *s, unsigned depth_clears, unsigned dispatches, uint64_t draws, double step) {
    if (draws >= BOTW_TH_WORLD_DRAWS) { s->since_world = 0; s->after_world = 1; s->run = 0; return 0; }   /* the world */
    /* a frame that clears depth or computes with few draws is no world (the loading screen: every 10 frames or so,
       r13 F1593..F1763 lost 4 frames in 10 when it counted as one) and ends a transition */
    if (depth_clears || dispatches) { s->after_world = 0; s->run = 0; return 0; }
    if (!s->after_world || !(step > 0)) return 0;
    s->since_world += step;
    if (s->since_world < 1.0 / 30.0 + step && s->run < BOTW_TH_MAX_RUN) { s->run++; return 1; }
    s->after_world = 0; s->run = 0;   /* past the game frame: a frame without the world from here on is the game's own picture */
    return 0;
}
#endif
