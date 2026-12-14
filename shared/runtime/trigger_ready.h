/* Has R2's bowstring to be there before the pull? (games/totk's and games/oot's runtime/feedback_game.h.)
   The game says Link is drawing only some frames after the press, and a controller takes another 30-45 ms over Bluetooth, so
   a quick pull reached the bottom of R2 before it resisted (player, 2026-12-13). So the effect is set while R2 is up and the
   shot could start, and stays through the pull. It lets go when the shot flies or the draw ends, until R2 is up again, and
   when R2 is held for TRIGGER_READY_NS without a draw (it does something else then, so it should not push back).
   Pure C: tests/test_trigger_ready.c. */
#pragma once
#include <stdint.h>
#define TRIGGER_READY_UP 0.03f          /* R2 up: below this much of its travel */
#define TRIGGER_READY_NS 400000000ull
#define L2_CLICK_STRENGTH 0.125f        /* the lowest of the controller's eight steps */
typedef struct { int drew, spent; uint64_t since; } TriggerReady;
/* drawn: the game reads drawing; pull: R2, 0..1; now: ns. 1 while R2 takes its effect. */
static inline int trigger_ready(TriggerReady *r, int drawn, float pull, uint64_t now) {
    if (drawn) { *r = (TriggerReady){1, 0, 0}; return 1; }
    if (r->drew) *r = (TriggerReady){0, 1, 0};
    if (pull < TRIGGER_READY_UP) { *r = (TriggerReady){0, 0, 0}; return 1; }
    if (r->spent) return 0;
    if (!r->since) r->since = now;
    if (now - r->since < TRIGGER_READY_NS) return 1;
    r->spent = 1;
    return 0;
}
