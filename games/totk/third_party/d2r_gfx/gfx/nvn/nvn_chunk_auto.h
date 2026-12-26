/* Which draws-per-chunk default a submission uses (nvn_mtl.m chunk_cfg). Small chunks start the GPU early, which a game that
   is short of time needs. A game held at 60 fps with time to spare does not: in Ocarina of Time (Kokiri Forest, 2K, M4 Max,
   60 lock, on mains) chunks of 200 draws took about 2 W less than 40 at the same frame times. In macOS Low Power Mode the two
   measured the same, there and in Hyrule Field.
   So the large size needs CHUNK_AUTO_GOOD windows in a row at full rate, and one slow window ends it. */
#ifndef NVN_CHUNK_AUTO_H
#define NVN_CHUNK_AUTO_H
#include <stdint.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#ifndef CHUNK_AUTO_DEFAULT
#if defined(GAME_OOT) && defined(__APPLE__) && !TARGET_OS_IPHONE
#define CHUNK_AUTO_DEFAULT 1
#else
#define CHUNK_AUTO_DEFAULT 0
#endif
#endif
enum { CHUNK_AUTO_DRAWS = 200, CHUNK_AUTO_FRAMES = 30, CHUNK_AUTO_GOOD = 10, CHUNK_AUTO_SLOW_NS = 17200000 };
typedef struct { uint64_t frame, t; int open, good; } chunk_auto;
/* held60: the game is locked at 60 fps and no frame is generated. Returns 1 while the large size is in use. */
static int chunk_auto_large(chunk_auto *s, int held60, uint64_t frame, uint64_t now_ns) {
    if (!held60) { s->open = s->good = 0; return 0; }
    if (!s->open || frame < s->frame) { s->open = 1; s->good = 0; s->frame = frame; s->t = now_ns; return 0; }
    uint64_t n = frame - s->frame;
    if (n >= CHUNK_AUTO_FRAMES || now_ns - s->t > (uint64_t)CHUNK_AUTO_FRAMES * CHUNK_AUTO_SLOW_NS) {
        int slow = !n || (now_ns - s->t) / n > CHUNK_AUTO_SLOW_NS;
        s->good = slow ? 0 : s->good < CHUNK_AUTO_GOOD ? s->good + 1 : CHUNK_AUTO_GOOD;
        s->frame = frame; s->t = now_ns;
    }
    return s->good >= CHUNK_AUTO_GOOD;
}
#endif
