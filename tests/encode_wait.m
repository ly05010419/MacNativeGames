/* The replay thread waiting for an encode stage that is slow: one game's whole nvn_mtl.m (NVN_MTL_M, built by
   test_encode_wait.py for every game) with its two threads. Two stand-ins: the command buffer, whose encoder takes as long
   as the case says, and the clock, which moves on when the replay thread looks at it during such a call and so leaves
   nothing to chance. */
#include <stdint.h>
#include <time.h>
#include <pthread.h>
static uint64_t looked(clockid_t clock);
#define clock_gettime_nsec_np looked
#include NVN_MTL_M
#include <signal.h>

enum { MS = 1000000 };
static _Atomic uint64_t g_clock = 1000 * 1000ull * MS;
static pthread_t g_replay;
static uint64_t g_stopped;           // the whole process stands still for this long while the replay thread waits
static _Atomic uint64_t g_until;     // when the call that the encode stage is in returns
static uint64_t looked(clockid_t clock) {
    (void)clock;
    uint64_t step = 1000;
    if (pthread_equal(pthread_self(), g_replay)) {
        static int looks;
        step = atomic_load(&g_clock) >= atomic_load(&g_until) ? 0 : ++looks == 5 ? 10 * MS + g_stopped : 10 * MS;
    }
    return atomic_fetch_add(&g_clock, step) + step;
}

static const char *g_case;
static uint64_t g_takes;   // how long each call on the encoder takes, 0 = it does not return
static _Atomic int g_calls;
static void taking(void) {
    atomic_fetch_add(&g_calls, 1);
    uint64_t until = g_takes ? atomic_load(&g_clock) + g_takes : UINT64_MAX;
    atomic_store(&g_until, until);
    while (atomic_load(&g_clock) < until) sched_yield();
}

@interface SlowEncoder : NSObject @end
@implementation SlowEncoder
- (void)setArgumentTable:(id)table atStages:(MTLRenderStages)stages { (void)table; (void)stages; }
- (void)setCullMode:(MTLCullMode)mode { (void)mode; taking(); }
- (void)endEncoding { taking(); }
@end
@interface Commands : NSObject @end
@implementation Commands
- (id)renderCommandEncoderWithDescriptor:(id)d { (void)d; return [SlowEncoder new]; }
@end

static void ended(int sig) { _exit(sig == SIGABRT ? 42 : 1); }   // 42: the game gave up; 1: it hangs
int main(int argc, char **argv) {
    g_case = argc > 1 ? argv[1] : ""; g_replay = pthread_self();
    signal(SIGABRT, ended); signal(SIGALRM, ended); alarm(30);
    int calls = !strcmp(g_case, "steady") ? 40 : 1;   // "steady": every call is slow, but one after the other they get done
    if (!strcmp(g_case, "stopped")) g_stopped = 1000 * 1000ull * MS;
    g_takes = !strcmp(g_case, "stuck") ? 0 : !strcmp(g_case, "slow") ? 20 * 1000ull * MS : 5 * 1000ull * MS;
    if (!rs_stream_pass()) { puts("no encode stage"); return 1; }
    uint64_t began = atomic_load(&g_clock);
    @autoreleasepool {
        id commands = [Commands new], pass = [NSObject new];
        id e = rs_pass_begin(pass, nil, nil, commands, 0, 0);
        for (int i = 1; i < calls; i++) rs_put((nvn_encode_packet){.op = RS_CULL, .u = {(uint64_t)MTLCullModeNone}}, 1);
        rs_pass_end(e, 0, 0);
        rs_sync();
    }
    int done = atomic_load(&g_calls);
    printf("%s: %d of %d calls, %llu s\n", done == calls ? "ok" : "FAILED", done, calls, (unsigned long long)((atomic_load(&g_clock) - began) / 1000 / MS));
    return done != calls;
}
