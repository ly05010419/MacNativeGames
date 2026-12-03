// What the settings panel is told about a movie (hle_movie.c mv_publish / mv_forget / dm_movie_stats).
// Three things the panel must never confuse, and this test is where that is held (auditor, 2026-12-03):
// a movie's picture size is not the game's scene target nor the presented texture; the rate published is
// DECODED pictures per second, not pictures shown; and when a movie stops, is reset, is reconfigured or is
// destroyed the numbers go away instead of sitting over the next scene.
// It also covers more than one decoder: a movie's audio decoder must never publish, and a second video
// decoder must not take the panel from one that is still producing pictures.
// No guest and no movie: the decoders here are plain zeroed structs and the clock is this file's own, so a
// window of time passes by setting a variable. Nothing decodes a packet.
#include "../hle_movie.c"
#include <string.h>

static int checks, fails;
#undef CHECK   // stb_vorbis.c, built into hle_movie.c, has one of its own
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

// The sequential checks move time by hand; the concurrency ones need a clock that runs, because the
// handover rule is written in real nanoseconds and two threads cannot share a variable they both step.
static uint64_t g_now = 1000000000ull;
static _Atomic int g_real_clock;
uint64_t now_ns(void) { return atomic_load(&g_real_clock) ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : g_now; }
static void advance_ms(unsigned ms) { g_now += (uint64_t)ms * 1000000ull; }

void *guest_sym(const char *n) { (void)n; return NULL; }
void *dm_guest_thread_spawn(void (*fn)(void *), void *arg, int prio, size_t stack) { (void)fn; (void)arg; (void)prio; (void)stack; return NULL; }
void dm_host_helper_qos(qos_class_t q) { (void)q; }
void dm_yield_to_core_peers(void) { }
static void (*g_gate[OBS_MAX])(const uint64_t *);
void gate_obs_set(int id, void (*fn)(const uint64_t *regs)) { if (id > 0 && id < OBS_MAX) g_gate[id] = fn; }

static mdec_t *video(int w, int h) {
    mdec_t *d = calloc(1, sizeof *d); d->type = MD_TYPE_VP9; d->w = w; d->h = h; return d;
}
static mdec_t *audio(void) {
    mdec_t *d = calloc(1, sizeof *d); d->type = MD_TYPE_VORBIS; d->ch = 2; d->rate = 48000; return d;
}
static void nobody_owns_it(void) {
    atomic_store(&g_mv_who, 0); atomic_store(&g_mv_wh, 0); atomic_store(&g_mv_cdps, 0); atomic_store(&g_mv_ns, 0);
}

// 30 pictures a second for `ms`, as the worker thread would publish them
static void decode_at_30(mdec_t *d, unsigned ms) {
    for (unsigned t = 0; t < ms; t += 33) { mv_publish(d); advance_ms(33); }
}


// --- concurrency controls ----------------------------------------------------------------------------
// The checks above are sequential: they prove the states, not the interleavings. These two reproduce the
// faults an audit found on 2026-12-03, which sequential calls cannot reach:
//   1. a decoder giving the panel up could be overtaken between releasing ownership and zeroing the
//      numbers, and then zero a newcomer's figures;
//   2. Stop ran mv_forget before md_reset waited for the packet in flight, so the worker could take the
//      panel back after it; and the window counters were plain fields two threads wrote.
// Built under -fsanitize=thread as well (the Makefile's tsan goal), which is what reports the second as a
// data race rather than leaving it to chance.
static mdec_t *g_pub;                 // the decoder the busy thread publishes for
static _Atomic int g_pub_stop;
static _Atomic unsigned long g_zeroed_live;   // times the live owner's numbers were found blanked

static void *busy_publisher(void *arg) {
    mdec_t *d = arg;
    while (!atomic_load(&g_pub_stop)) {
        mv_publish(d);
        // Read it straight back: while this decoder is the live owner, its size must be there. A
        // competitor's mv_forget blanking it is fault 1, and this is where it shows.
        int w, h; double fps, age;
        dm_movie_stats(&w, &h, &fps, &age);
        if (atomic_load(&g_mv_who) == (uintptr_t)d && (w != d->w || h != d->h))
            atomic_fetch_add(&g_zeroed_live, 1);
    }
    return NULL;
}

static void concurrency_controls(void) {
    int w, h; double fps, age;
    atomic_store(&g_real_clock, 1);

    // 1. Two decoders taking the panel in turns. The competitor must actually BECOME the owner and then
    // give it up, because that is the only way to reach the fault: a decoder releasing ownership and being
    // overtaken, between the release and the zeroing, by another that claims it and publishes - and then
    // zeroing the newcomer's figures. A first version of this control had the competitor only call
    // mv_forget on a panel it never owned, so its CAS always failed and the buggy code passed it
    // (2026-12-03). The invariant checked is inside busy_publisher: while a decoder owns the panel, a
    // reading must show that decoder's size, never zeros.
    nobody_owns_it();
    mdec_t *live = video(1280, 720), *other = video(640, 480);
    g_pub = live; atomic_store(&g_pub_stop, 0); atomic_store(&g_zeroed_live, 0);
    pthread_t th; pthread_create(&th, NULL, busy_publisher, live);
    for (int i = 0; i < 200000; i++) { mv_publish(other); mv_forget(other); }
    atomic_store(&g_pub_stop, 1); pthread_join(th, NULL);
    CHECK(atomic_load(&g_zeroed_live) == 0, "a decoder cleared the live owner's numbers");
    // How often the reader ran out of tries under this storm. Not a failure - it reports its last whole
    // reading, never half a movie - but it is printed, because a number nobody looks at is not evidence.
    printf("  readers that ran out of tries under 200k publish+forget: %lu\n", atomic_load(&g_mv_read_gaveup));

    // 2. The order Stop uses: wait for the packet in flight, and only then give the panel up. Here the
    // worker is the busy thread, and "waiting" is joining it, as md_reset's d->dmu does for a real one.
    nobody_owns_it();
    atomic_store(&g_pub_stop, 0); atomic_store(&g_zeroed_live, 0);
    pthread_create(&th, NULL, busy_publisher, live);
    for (volatile int i = 0; i < 100000; i++) { }     // let it publish for a while
    atomic_store(&g_pub_stop, 1); pthread_join(th, NULL);   // what md_reset guarantees before mv_forget
    mv_forget(live);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age < 0, "after the worker was waited for, Stop left the panel empty");
    CHECK(atomic_load(&g_mv_who) == 0, "and nobody owns it");
    for (int i = 0; i < 1000; i++) { dm_movie_stats(&w, &h, &fps, &age); if (age >= 0) break; }
    CHECK(age < 0, "and nothing republished it afterwards");

    // 3. A reading is never half a movie: whatever a reader catches, it is one decoder's figures or none
    nobody_owns_it();
    atomic_store(&g_pub_stop, 0);
    pthread_create(&th, NULL, busy_publisher, live);
    int torn = 0;
    for (int i = 0; i < 200000; i++) {
        dm_movie_stats(&w, &h, &fps, &age);
        int none = (w == 0 && h == 0 && age < 0);
        int livef = (w == 1280 && h == 720 && age >= 0);
        if (!none && !livef) torn++;
    }
    atomic_store(&g_pub_stop, 1); pthread_join(th, NULL);
    CHECK(torn == 0, "a reading came back as neither this movie nor no movie");

    // 4. The interleaving the old Stop allowed: the worker publishing for a decoder while another thread
    // gives THAT SAME decoder up. Before the fix, Stop ran mv_forget before md_reset waited for the packet
    // in flight, so these two really did overlap - and mv_win_ns / mv_win_n were plain fields both wrote,
    // which is a data race whatever the globals are. Under -fsanitize=thread this is the control that
    // reports it; in a plain build it checks that no reading comes back as half a movie.
    nobody_owns_it();
    atomic_store(&g_pub_stop, 0); atomic_store(&g_zeroed_live, 0);
    pthread_create(&th, NULL, busy_publisher, live);
    for (int i = 0; i < 200000; i++) mv_forget(live);      // the same decoder, from another thread
    atomic_store(&g_pub_stop, 1); pthread_join(th, NULL);
    torn = 0;
    for (int i = 0; i < 1000; i++) {
        dm_movie_stats(&w, &h, &fps, &age);
        int none = (w == 0 && h == 0), livef = (w == 1280 && h == 720);
        if (!none && !livef) torn++;
    }
    CHECK(torn == 0, "clearing a decoder while it publishes left a reading of half a movie");
    mv_forget(live);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age < 0, "and the panel ends empty");

    atomic_store(&g_real_clock, 0);
    free(live); free(other);
}

int main(void) {
    int w, h; double fps, age;

    // Nothing has decoded: the panel shows "--", which it reads off a negative age
    nobody_owns_it();
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age < 0, "with no movie the age is negative so the panel shows --");
    CHECK(w == 0 && h == 0, "with no movie there is no size");

    // A video decoder publishes its own picture size, and the rate settles on the decoded one
    mdec_t *v = video(1280, 720);
    decode_at_30(v, 2000);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(w == 1280 && h == 720, "the movie's picture size is published");
    CHECK(age >= 0 && age < 0.2, "the age is fresh while it decodes");
    CHECK(fps > 28.0 && fps < 32.0, "the published rate is the decoded one (~30/s)");
    double decoded = fps;

    // An audio decoder must not take the panel even when nobody owns it. The guard that stops it lives in
    // mv_publish itself, not only at the call site: a first version of this test passed because the video
    // decoder happened to own the panel and be live, so the audio decoder was turned away for the wrong
    // reason (2026-12-03). With nobody owning it, an unguarded mv_publish would hand the panel to a
    // decoder that has no picture at all and publish 0 x 0.
    mdec_t *a = audio();
    nobody_owns_it();
    for (int i = 0; i < 100; i++) { mv_publish(a); advance_ms(1); }
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age < 0, "an audio decoder did not publish when the panel was free");
    CHECK(atomic_load(&g_mv_who) == 0, "an audio decoder did not take a free panel");

    // ... and not while a video decoder owns it either
    nobody_owns_it();
    decode_at_30(v, 2000);
    dm_movie_stats(&w, &h, &fps, &age); decoded = fps;
    for (int i = 0; i < 100; i++) { mv_publish(a); advance_ms(1); }
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(w == 1280 && h == 720, "an audio decoder did not overwrite the size");
    CHECK(fps == decoded, "an audio decoder did not change the rate");
    CHECK(atomic_load(&g_mv_who) == (uintptr_t)v, "an audio decoder did not take the panel");

    // A second video decoder, while the first is still producing pictures, leaves it alone
    mdec_t *v2 = video(640, 480);
    mv_publish(v2);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(w == 1280 && h == 720, "a second live decoder did not steal the panel");
    CHECK(atomic_load(&g_mv_who) == (uintptr_t)v, "the first decoder still owns the panel");

    // ... but once the first has been quiet for more than a second, the second takes over
    advance_ms(1500);
    mv_publish(v2);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(atomic_load(&g_mv_who) == (uintptr_t)v2, "a decoder that went quiet hands the panel over");
    CHECK(w == 640 && h == 480, "the new owner's size is shown");
    CHECK(fps == 0.0, "the new owner starts without the old one's rate");

    // Stopping: the owner gives up, and the panel is empty rather than stale
    decode_at_30(v2, 2000);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(fps > 28.0 && fps < 32.0, "the second decoder's rate settled too");
    mv_forget(v2);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age < 0, "after the owner gives up the age is negative again");
    CHECK(w == 0 && h == 0 && fps == 0.0, "nothing of the finished movie is left");

    // A decoder that does not own it cannot clear it
    nobody_owns_it();
    decode_at_30(v, 1000);
    mv_forget(v2);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age >= 0 && w == 1280, "a decoder that does not own the panel cannot clear it");
    mv_forget(v);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(age < 0, "the owner can");

    // Reconfiguring the same decoder is another movie: it starts over at its new size
    nobody_owns_it();
    decode_at_30(v, 1000);
    mv_forget(v);                       // what h_movie_Configure does before reading the new MediaData
    v->w = 1920; v->h = 1080;
    decode_at_30(v, 1000);
    dm_movie_stats(&w, &h, &fps, &age);
    CHECK(w == 1920 && h == 1080, "after a reconfigure the new movie's size is shown");

    free(v); free(v2); free(a);

    concurrency_controls();

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails ? 1 : 0;
}
