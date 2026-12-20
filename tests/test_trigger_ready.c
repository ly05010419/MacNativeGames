/* shared/runtime/trigger_ready.h: R2's effect is there before the pull, gone after the shot until R2 is up. */
#include <stdio.h>
#include "../shared/runtime/trigger_ready.h"
static int failures;
static void expect(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; } }
#define MS 1000000ull
int main(void) {
    TriggerReady r = {0, 0, 0};
    uint64_t t = 1000 * MS;
    expect(trigger_ready(&r, 0, 0, t), "up: ready before any pull");
    expect(trigger_ready(&r, 0, 0.5f, t += 10 * MS), "pull: stays while the game has not seen the draw yet");
    expect(trigger_ready(&r, 0, 1, t += 20 * MS), "pull: also at the bottom of a quick one");
    expect(trigger_ready(&r, 1, 1, t += 50 * MS), "drawn: stays");
    expect(trigger_ready(&r, 1, 1, t += 5000 * MS), "drawn: stays however long");
    expect(!trigger_ready(&r, 0, 0.6f, t += 10 * MS), "shot: lets go");
    expect(!trigger_ready(&r, 0, 1, t += 10 * MS), "shot: stays slack while R2 is not up");
    expect(trigger_ready(&r, 0, 0.01f, t += 10 * MS), "up again: ready for the next");
    expect(trigger_ready(&r, 0, 1, t += 10 * MS) && trigger_ready(&r, 1, 1, t += 60 * MS), "the next pull meets it too");
    expect(trigger_ready(&r, 1, 0, t += 10 * MS) && trigger_ready(&r, 0, 0, t += 10 * MS), "let go before the draw ends: ready at once");
    /* R2 held for something else */
    expect(trigger_ready(&r, 0, 1, t += 10 * MS) && trigger_ready(&r, 0, 1, t + 399 * MS), "no draw: holds for a moment");
    expect(!trigger_ready(&r, 0, 1, t + 400 * MS) && !trigger_ready(&r, 0, 1, t + 900 * MS), "no draw: then lets go");
    expect(trigger_ready(&r, 1, 1, t + 1000 * MS), "a late draw still gets it");
    if (failures) return 1;
    puts("trigger_ready: ok");
    return 0;
}
