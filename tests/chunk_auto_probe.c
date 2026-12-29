#include <stdio.h>
#include "nvn_chunk_auto.h"
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static chunk_auto s; static uint64_t frame = 100, now = 1000000000, gpu = 9000000;
/* n frames of ns each, three submissions a frame; returns the frames that used the large size */
static int run(int n, uint64_t ns, int held) { int large = 0; while (n--) { frame++; now += ns; int l = 0; for (int i = 0; i < 3; i++) l = chunk_auto_large(&s, held, frame, now, gpu); large += l; } return large; }
int main(void) {
    const uint64_t full = 16666667, slow = 18000000;
    CHECK(run(290, full, 1) == 0);                 /* not before ten windows at full rate */
    CHECK(run(60, full, 1) > 0); CHECK(run(600, full, 1) == 600);
    CHECK(run(600, full, 0) == 0);                 /* another lock, or generated frames: never */
    CHECK(run(290, full, 1) == 0); run(60, full, 1); CHECK(s.fails == 0);
    run(1, 2000000000, 1); CHECK(run(200, full, 1) <= 30); CHECK(s.fails == 0);   /* a long pause (loading) ends it, and is no failure */
    CHECK(run(200, full, 1) > 0); CHECK(s.fails == 0);
    CHECK(run(100, slow, 1) <= 60); CHECK(s.fails == 1);   /* a slow stretch ends it within two windows */
    CHECK(run(1700, full, 1) == 0); CHECK(run(200, full, 1) > 0);   /* then 30 s, not 5 */
    CHECK(run(18000 + 60, full, 1) == 18060); CHECK(s.fails == 0);  /* five good minutes clear it */
    run(400, full, 1); CHECK(s.large); CHECK(run(300, slow, 0) == 0); CHECK(s.fails == 0); CHECK(run(290, full, 1) == 0); CHECK(run(60, full, 1) > 0);   /* window covered and slow meanwhile: no failure, 5 s again */
    CHECK(s.large); run(1, 50000000, 1); CHECK(run(900, full, 1) == 900); CHECK(s.fails == 0);   /* one 50 ms frame alone: nothing */
    run(1, 50000000, 1); run(200, full, 1); CHECK(s.large); run(1, 50000000, 1); CHECK(run(100, full, 1) <= 60); CHECK(s.fails == 1);   /* twice within 10 s: a failure */
    s = (chunk_auto){0}; run(400, full, 1); CHECK(s.large); run(1, 33333334, 1); run(29, full, 1); run(1, 33333334, 1); run(60, full, 1); CHECK(s.fails == 1);   /* a picture dropped every half second */
    s = (chunk_auto){0};
    frame = 5; CHECK(run(200, full, 1) == 0);      /* the frame counter started over */
    CHECK(run(2000, slow, 1) == 0); CHECK(s.fails == 0);   /* a game that never reaches 60 keeps the small size */
    gpu = 13500000; CHECK(run(320, full, 1) > 0); run(1, 2000000000, 1); gpu = 14500000; CHECK(run(3000, full, 1) == 0);        /* 60 held, but no time to spare */
    gpu = 0; CHECK(run(3000, full, 1) == 0);               /* the GPU time not known */
    gpu = 9000000; run(400, full, 1); CHECK(s.large); gpu = 15500000; CHECK(run(100, full, 1) <= 60); CHECK(s.fails == 1);   /* the frame nearly full */
    /* a Mac that only just holds 60: every try is late. Four tries in an hour, a second each at most, then never again */
    s = (chunk_auto){0}; gpu = 11000000; int large = 0, tries = 0, was = 0;
    for (int i = 0; i < 216000; i++) { int l = run(1, was ? slow : full, 1); large += l; tries += l && !was; was = l; }
    CHECK(tries == CHUNK_AUTO_TRIES); CHECK(large <= CHUNK_AUTO_TRIES * 60); CHECK(run(20000, full, 1) == 0);
    puts("ok"); return 0;
}
