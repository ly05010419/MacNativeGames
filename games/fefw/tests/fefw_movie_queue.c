/* Capture the real wake callback so we can deliver it after Flush, with
   the same decoder slot already playing a different clip. */
#include <dispatch/dispatch.h>
#include <time.h>
#include <assert.h>
static uint64_t now_ns = 1000000000;
static void *ticket;
static dispatch_function_t fire;
static int ready;
static void schedule(dispatch_time_t when, dispatch_queue_t q, void *ctx, dispatch_function_t fn) {
    assert(!ticket);
    ticket = ctx;
    fire = fn;
}
#define dispatch_after_f schedule
#define clock_gettime_nsec_np(clock) now_ns
#include "ns2_host.c"

char runtime_hle_thunks[1];
int runtime_guest_caller(uint64_t *fp, uint64_t *lr) { return 0; }
void runtime_describe_address(uint64_t a, char *out, size_t n) {}
static void clear(void *ev) { ready = 0; }
void *runtime_symbol(const char *name) {
    assert(strstr(name, "ClearSystemEvent"));
    return clear;
}
void hle_signal_system_event(void *ev) {
    assert(ev == ns2_vds[0].out_event);
    ready = 1;
}
static void push(Ns2VideoDecoder *d, int64_t pts) {
    Dav1dPicture pic = {0};
    assert(ns2_vd_push_slot(d, &pic, NULL, pts, 0));
}
int main(void) {
    setenv("FEFW_MOVIE_SYNC", "1", 1);
    int player, frame;
    void *out = NULL;
    Ns2VideoDecoder *d = ns2_vd_get(&player);
    d->out_bound = 1;
    d->frames[0] = &frame;
    d->nframes = 1;
    push(d, 0);
    assert(ns2_vd_acquire(&player, &out) == RES_OK);
    ns2_vd_release(&player, out);
    push(d, 33000000);
    assert(ns2_vd_acquire(&player, &out) == 0x7b);
    assert(d->q_count == 1 && movie_wake_pending(d));
    assert(!ready && ticket);
    now_ns += 33000000;
    fire(ticket);
    ticket = NULL;
    assert(ready);
    assert(ns2_vd_acquire(&player, &out) == RES_OK);
    assert(ns2_vf_get(out)->timestamp == 33000000);
    ns2_vd_release(&player, out);
    push(d, 66000000);
    assert(ns2_vd_acquire(&player, &out) == 0x7b);
    ns2_vd_flush(&player);
    void *stale = ticket;
    ticket = NULL;
    assert(stale && !movie_wake_pending(d));
    push(d, 0);
    push(d, 33000000);
    push(d, 67000000);
    ns2_movie_clock_start(&d->clock, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - 70000000, 0);
    assert(ns2_vd_acquire(&player, &out) == RES_OK);
    assert(ns2_vf_get(out)->timestamp == 67000000 && d->dropped == 2);
    ns2_vd_release(&player, out);
    /* The hero clip loops without flushing. Its second picture is early. */
    push(d, 0);
    push(d, 33000000);
    assert(ns2_vd_acquire(&player, &out) == RES_OK);
    assert(ns2_vf_get(out)->timestamp == 0 && d->dropped == 2);
    ns2_vd_release(&player, out);
    assert(ns2_vd_acquire(&player, &out) == 0x7b);
    fire(stale);
    assert(!ready && movie_wake_pending(d));
    now_ns += 33000000;
    fire(ticket);
    assert(ready && !movie_wake_pending(d));
    assert(ns2_vd_acquire(&player, &out) == RES_OK);
    ns2_vd_release(&player, out);
    assert(ns2_vd_push_slot(d, NULL, NULL, 66000000, 1));
    assert(ns2_vd_acquire(&player, &out) == RES_OK && ns2_vf_get(out)->eos);
    ns2_vd_release(&player, out);
}
void runtime_hle_describe(unsigned i, char *out, size_t n) { abort(); }
void runtime_trace_guest(uint64_t fp, uint64_t lr) { abort(); }
