/* Probe for games/totk/runtime/thread_cpu.h ("flag thread_cpu <seconds>", tests/test_thread_cpu.py). Threads burn a known
   CPU time (by their own CPU clock) between two snapshots: probe-a 300 ms and probe-b 150 ms by their names, probe-game
   200 ms named by the caller as a game thread (describe), probe-new 100 ms started inside the span, probe-gone 50 ms and
   gone before the second snapshot. The report goes to stdout. */
#include "thread_cpu.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static _Atomic int g_go, g_stop, g_burnt;
static _Atomic mach_port_t g_game_port;

static uint64_t cpu_now(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }

static void burn(uint64_t ns) {
    uint64_t t0 = cpu_now();
    volatile uint64_t x = 0;
    while (cpu_now() - t0 < ns) x++;
}

typedef struct { const char *name; uint64_t ns; int stays; } job;

static void *worker(void *arg) {
    const job *j = arg;
    pthread_setname_np(j->name);
    if (!strcmp(j->name, "probe-game")) atomic_store(&g_game_port, pthread_mach_thread_np(pthread_self()));
    while (!atomic_load(&g_go)) usleep(200);
    burn(j->ns);
    atomic_fetch_add(&g_burnt, 1);
    while (j->stays && !atomic_load(&g_stop)) usleep(1000);
    return NULL;
}

static int describe(mach_port_t port, char *group, size_t gn, char *detail, size_t dn) {
    if (!port || port != atomic_load(&g_game_port)) return 0;
    snprintf(group, gn, "game entry main+0x1234, priority 44");
    snprintf(detail, dn, "handle 0x1001, ideal core 0");
    return 1;
}

int main(void) {
    static const job jobs[] = {{"probe-a", 300000000ull, 1}, {"probe-b", 150000000ull, 1}, {"probe-game", 200000000ull, 1},
                               {"probe-gone", 50000000ull, 0}};
    static const job fresh = {"probe-new", 100000000ull, 1};
    enum { N = sizeof jobs / sizeof *jobs };
    pthread_t th[N + 1];
    for (int i = 0; i < N; i++) pthread_create(&th[i], NULL, worker, (void *)&jobs[i]);
    while (!atomic_load(&g_game_port)) usleep(1000);
    usleep(20000);   /* every name set */
    static tcpu_row before[TCPU_MAX], after[TCPU_MAX];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int na = tcpu_snapshot(before, TCPU_MAX, describe);
    atomic_store(&g_go, 1);
    pthread_create(&th[N], NULL, worker, (void *)&fresh);
    while (atomic_load(&g_burnt) < N + 1) usleep(1000);
    pthread_join(th[3], NULL);   /* probe-gone has exited */
    int nb = tcpu_snapshot(after, TCPU_MAX, describe);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (na < 0 || nb < 0) { puts("snapshot failed"); return 1; }
    tcpu_report(stdout, before, na, after, nb, (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
    /* the SDK accessors of 1.4.3's sdk module (GetThreadNamePointer at 0x140c10, GetCurrentThread at 0x140c20, its first
       word the rewriter's branch) and code that must not be read as one */
    static const uint32_t name_fn[2] = {0xf940d000, 0xd65f03c0}, current_fn[3] = {0x142cf728, 0xf940fd00, 0xd65f03c0},
                          other_reg[2] = {0xf940d020, 0xd65f03c0}, no_ret[2] = {0xf940d000, 0xd503201f},
                          load32[2] = {0xb941a000, 0xd65f03c0};
    printf("[probe] name %d, current %d, tlr read %d %d %d, other register %d, no ret %d, 32-bit load %d\n",
           tcpu_ldr_ret(name_fn, 0), tcpu_ldr_ret(current_fn + 1, 8), tcpu_tlr_read(current_fn[0]), tcpu_tlr_read(0xd53bd068),
           tcpu_tlr_read(0xd503201f), tcpu_ldr_ret(other_reg, 0), tcpu_ldr_ret(no_ret, 0), tcpu_ldr_ret(load32, 0));
    char good[32] = "GraphicsWorker", bad[32] = "Graphics\tWorker", full[8] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};
    printf("[probe] names %zu %zu %zu %zu\n", tcpu_name_ok(good, sizeof good), tcpu_name_ok(bad, sizeof bad),
           tcpu_name_ok("", 1), tcpu_name_ok(full, sizeof full));
    atomic_store(&g_stop, 1);
    for (int i = 0; i <= N; i++) if (i != 3) pthread_join(th[i], NULL);
    return 0;
}
