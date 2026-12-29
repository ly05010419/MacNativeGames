/* Which draws-per-chunk default a submission uses (nvn_mtl.m chunk_cfg). Small chunks start the GPU early, which a game that
   is short of time needs. A game held at 60 fps with time to spare does not: in Ocarina of Time (Kokiri Forest, 2K, M4 Max,
   60 lock, on mains) chunks of 200 draws took about 2 W less than 40 at the same frame times. In macOS Low Power Mode the two
   measured the same, there and in Hyrule Field.
   1000 instead of 200 (Hyrule Castle Town, about 1,790 draws, on battery, two launches): the GPU settles near 1,200 MHz instead
   of 1,400 to 1,500 and the whole Mac takes 5 to 6 W less, with no picture late in either.
   The GPU then starts later in each frame, which a Mac with little time to spare pays for with late frames. No Mac is recognised
   by its model; the game watches itself (windows of CHUNK_AUTO_FRAMES frames):
   - the large size starts after CHUNK_AUTO_GOOD windows in a row at full rate whose GPU time leaves room (CHUNK_AUTO_ROOM_NS);
     Hyrule Castle Town with the small size took 10 to 13.5 ms in Automatic, 14.5 to 18 ms in Low Power Mode, where the large
     size cost 3 to 5 fps;
   - one slow window, or a GPU time near the whole frame (CHUNK_AUTO_FULL_NS), ends it. That counts as a failure, and the next
     try waits longer: 5 s, 30 s, 2 min. After CHUNK_AUTO_TRIES failures the small size stays until the game is started again;
   - a window slow because of one frame alone says little (55 ms once in a minute of play, 2026-12-29): only a second one within
     CHUNK_AUTO_AGAIN windows (10 s) is a failure;
   - a single long pause (loading, a shader compiled in play: CHUNK_AUTO_PAUSE_NS) also ends it but is no failure;
   - CHUNK_AUTO_FORGIVE windows (5 min) without a failure clear the count. */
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
enum { CHUNK_AUTO_DRAWS = 1000, CHUNK_AUTO_FRAMES = 30, CHUNK_AUTO_GOOD = 10, CHUNK_AUTO_SLOW_NS = 17200000, CHUNK_AUTO_ROOM_NS = 14000000,
       CHUNK_AUTO_FULL_NS = 15000000, CHUNK_AUTO_PAUSE_NS = 60000000, CHUNK_AUTO_TRIES = 4, CHUNK_AUTO_FORGIVE = 600, CHUNK_AUTO_AGAIN = 20 };
typedef struct { uint64_t frame, t, last, last_t, longest, gpu; int open, good, gpu_n, large, fails, clean, again; } chunk_auto;
static int chunk_auto_wait(int fails) { return fails <= 0 ? CHUNK_AUTO_GOOD : fails == 1 ? 60 : 240; }   // windows of half a second
/* held60: the game is locked at 60 fps and no frame is generated. gpu_ns: the GPU time of a recent finished frame, 0 = not known.
   Called for every submission. Returns 1 while the large size is in use. */
static int chunk_auto_large(chunk_auto *s, int held60, uint64_t frame, uint64_t now_ns, uint64_t gpu_ns) {
    if (!held60) { s->open = s->good = s->large = s->again = 0; return 0; }
    if (s->fails >= CHUNK_AUTO_TRIES) return 0;
    if (!s->open || frame < s->frame) { *s = (chunk_auto){.open = 1, .fails = s->fails, .frame = frame, .last = frame, .t = now_ns, .last_t = now_ns}; return 0; }
    if (frame != s->last) {
        if (now_ns - s->last_t > s->longest) s->longest = now_ns - s->last_t;
        if (gpu_ns) { s->gpu += gpu_ns; s->gpu_n++; }
        s->last = frame; s->last_t = now_ns;
    }
    uint64_t n = frame - s->frame;
    if (n >= CHUNK_AUTO_FRAMES || now_ns - s->t > (uint64_t)CHUNK_AUTO_FRAMES * CHUNK_AUTO_SLOW_NS) {
        const uint64_t gpu = s->gpu_n ? s->gpu / (uint64_t)s->gpu_n : 0;
        const uint64_t all = now_ns - s->t, open_ns = now_ns - s->last_t, longest = open_ns > s->longest ? open_ns : s->longest;
        const int slow = !n || all / n > CHUNK_AUTO_SLOW_NS, pause = longest > CHUNK_AUTO_PAUSE_NS;
        const int alone = slow && n > 1 && (all - longest) / (n - 1) <= CHUNK_AUTO_SLOW_NS;   // full rate but for one frame
        if (s->large) {
            const int again = s->again; s->again = alone ? CHUNK_AUTO_AGAIN : again > 0 ? again - 1 : 0;
            if (pause) s->large = s->good = s->again = 0;
            else if ((slow && (!alone || again)) || gpu > CHUNK_AUTO_FULL_NS) { s->large = s->good = s->clean = s->again = 0; s->fails++; }
            else if (++s->clean >= CHUNK_AUTO_FORGIVE) s->fails = s->clean = 0;
        } else {
            s->good = slow || pause || !gpu || gpu > CHUNK_AUTO_ROOM_NS ? 0 : s->good + 1;
            if (s->good >= chunk_auto_wait(s->fails)) s->large = 1;
        }
        s->frame = frame; s->t = now_ns; s->longest = s->gpu = 0; s->gpu_n = 0;
    }
    return s->large;
}
#endif
