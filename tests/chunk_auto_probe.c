#include <stdio.h>
#include "nvn_chunk_auto.h"
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static chunk_auto s; static uint64_t frame = 100, now = 1000000000;
/* n frames of ns each, three submissions a frame; returns the frames that used the large size */
static int run(int n, uint64_t ns, int held) { int large = 0; while (n--) { frame++; now += ns; int l = 0; for (int i = 0; i < 3; i++) l = chunk_auto_large(&s, held, frame, now); large += l; } return large; }
int main(void) {
    const uint64_t full = 16666667, slow = 18000000;
    CHECK(run(290, full, 1) == 0);                 /* not before ten windows at full rate */
    CHECK(run(60, full, 1) > 0); CHECK(run(600, full, 1) == 600);
    CHECK(run(600, full, 0) == 0);                 /* another lock, or generated frames: never */
    CHECK(run(290, full, 1) == 0); run(60, full, 1);
    CHECK(run(100, slow, 1) <= 60);                /* a slow stretch ends it within two windows */
    CHECK(run(280, full, 1) == 0); CHECK(run(100, full, 1) > 0);
    run(1, 2000000000, 1); CHECK(run(200, full, 1) == 0);   /* a long pause (loading) ends it too */
    run(200, full, 1); CHECK(run(10, full, 1) == 10);
    frame = 5; CHECK(run(200, full, 1) == 0);      /* the frame counter started over */
    CHECK(run(2000, slow, 1) == 0);                /* a game that never reaches 60 keeps the small size */
    puts("ok"); return 0;
}
