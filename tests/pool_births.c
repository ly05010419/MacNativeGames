/* nvn_pool_index.h: "was this range in a pool that was registered by then, and still is" (pidx_births, pidx_held_since),
   against a plain list, over random registrations and ends at a few addresses that are used again and again, with nested
   and overlapping pools. Animal Crossing and Kirby register a pool in pieces (PIDX_PIECE). */
#include <stdio.h>
#include "nvn_pool_index.h"

#ifdef PIDX_PIECE
#define UNIT (PIDX_PIECE / 4)
#else
#define UNIT 0x1000ull
#endif
typedef struct { uintptr_t lo, hi; uint64_t born; uintptr_t key; } range;
static range ranges[4096]; static int live;
static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(uint64_t n) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed % n; }

static int held(uintptr_t lo, uintptr_t hi, uint64_t births) {
    for (int i = 0; i < live; i++) if (ranges[i].lo <= lo && ranges[i].hi >= hi && ranges[i].born <= births) return 1;
#ifdef PIDX_PIECE   // from one piece into the next
    for (int i = 0; i < live; i++)
        if (ranges[i].lo <= lo && ranges[i].hi > lo && ranges[i].hi - ranges[i].lo == PIDX_PIECE && ranges[i].born <= births && held(ranges[i].hi, hi, births)) return 1;
#endif
    return 0;
}
int main(void) {
    static pidx x; static uint64_t noted[256]; long asked = 0, yes = 0, wrong = 0; uint64_t born = 0;
    for (long step = 0; step < 400000; step++) {
        uint64_t what = rnd(100);
        if (what < 12 && live < 48) {   // a pool begins
            uintptr_t lo = (1 + rnd(64)) * UNIT, size = (1 + rnd(12)) * UNIT, key = lo + (uintptr_t)step * 0x100000000000ull;
#ifdef PIDX_PIECE
            for (uintptr_t at = lo; at < lo + size; at += PIDX_PIECE) {
                uintptr_t end = at + PIDX_PIECE < lo + size ? at + PIDX_PIECE : lo + size;
#else
            { uintptr_t at = lo, end = lo + size;
#endif
                pidx_ent e = {.lo = at, .hi = end, .key = (void *)key};
                if (!pidx_insert(&x, &e)) return 2;
                ranges[live++] = (range){at, end, ++born, key};
            }
        } else if (what < 24 && live) {   // one ends, with all its pieces
            uintptr_t key = ranges[rnd((uint64_t)live)].key; pidx_ent e;
            while (pidx_remove(&x, (void *)key, &e)) {}
            for (int i = 0; i < live;) if (ranges[i].key == key) ranges[i] = ranges[--live]; else i++;
        } else if (what < 40) noted[rnd(256)] = pidx_births(&x);
        else {
            uintptr_t lo = UNIT + rnd(72 * UNIT), size = rnd(3) ? rnd(UNIT) : rnd(9 * UNIT);
            uint64_t births = noted[rnd(256)];
            int answer = pidx_held_since(&x, lo, size, births), expected = held(lo, lo + size, births);
            asked++; yes += expected; wrong += answer != expected;
        }
    }
    if (pidx_births(&x) != born) wrong++;
    if (pidx_held_since(&x, UINTPTR_MAX - 8, 64, UINT64_MAX)) wrong++;   // past the end of the address space
    printf("%s: %ld asked, %ld yes, %ld wrong\n", wrong ? "FAILED" : "ok", asked, yes, wrong);
    return wrong != 0;
}
