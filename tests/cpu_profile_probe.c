/* Probe for the sampling profile in shared/runtime/thread_cpu.h ("flag cpu_profile <seconds>", tests/test_cpu_profile.py).
   Over the span (argv[2] seconds, a round every argv[3] microseconds on average, the sampler waiting as argv[4] says:
   spin or sleep): probe-spin spins in spin_here the
   whole time, probe-half in half_here half the time (a millisecond on, a millisecond asleep), probe-deep the same
   in deep_spin under 40 calls of deep_call, probe-blocked waits on a condition. The report goes to stdout, the stacks to
   argv[1]. Then the frame walk on records made by hand and the names of code in no image, as "[probe]" lines. */
#include "thread_cpu.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <sys/mman.h>
#include <unistd.h>

static _Atomic int g_stop, g_ready;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
volatile uint64_t g_sink;

__attribute__((noinline)) void spin_here(void) {
    uint64_t x = 1;
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) x = x * 6364136223846793005ull + 1;
    g_sink = x;
}
__attribute__((noinline)) void half_here(void) {   /* a millisecond by the clock, read every 4096 steps */
    uint64_t end = cprof_now_ns() + 1000000, x = 1;
    for (;;) {
        for (int i = 0; i < 4096; i++) x = x * 6364136223846793005ull + 1;
        if (cprof_now_ns() >= end) break;
    }
    g_sink = x;
}
__attribute__((noinline)) void deep_spin(void) { while (!atomic_load(&g_stop)) { half_here(); usleep(1000); } }
__attribute__((noinline, optnone)) int deep_call(int n) {   /* optnone: -O1 turns the recursion into a loop */
    if (n) return deep_call(n - 1) + 1;   /* every level keeps its record */
    deep_spin();
    return 0;
}

static void *spin_main(void *arg) { (void)arg; pthread_setname_np("probe-spin"); atomic_fetch_add(&g_ready, 1); spin_here(); return NULL; }
static void *deep_main(void *arg) { (void)arg; pthread_setname_np("probe-deep"); atomic_fetch_add(&g_ready, 1); g_sink = (uint64_t)deep_call(40); return NULL; }
static void *half_main(void *arg) {
    (void)arg;
    pthread_setname_np("probe-half");
    atomic_fetch_add(&g_ready, 1);
    while (!atomic_load(&g_stop)) { half_here(); usleep(1000); }
    return NULL;
}
static void *blocked_main(void *arg) {
    (void)arg;
    pthread_setname_np("probe-blocked");
    pthread_mutex_lock(&g_lock);
    atomic_fetch_add(&g_ready, 1);
    while (!atomic_load(&g_stop)) pthread_cond_wait(&g_cond, &g_lock);
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static uintptr_t g_fake_base;
static void probe_where(uint64_t pc, char *out, size_t n) {
    if (pc >= g_fake_base && pc < g_fake_base + 4096) snprintf(out, n, "probe+0x%llx", (unsigned long long)(pc - g_fake_base));
    else snprintf(out, n, "0x%llx", (unsigned long long)pc);
}
static uintptr_t probe_name(uintptr_t pc, int ret, char *frame, size_t fn, char *func, size_t un) {
    return cprof_name_with(pc, ret, frame, fn, func, un, probe_where);
}

/* Frame records made by hand: r[i] = {next record, return address}. */
static void frames_line(void) {
    static _Alignas(16) uintptr_t m[64];
    uintptr_t pcs[CPROF_DEPTH];
    #define REC(i, next, ret) (m[(i)] = (uintptr_t)(next), m[(i) + 1] = (uintptr_t)(ret))
    REC(40, &m[50], 0x1000); REC(50, &m[10], 0x2000); REC(10, &m[20], 0xabcd000000003000ull); REC(20, 0, 0x4000);
    int chain = cprof_frames((uintptr_t)&m[40], pcs, 0, CPROF_DEPTH, 0);
    printf("[probe] chain %d: %#lx %#lx %#lx %#lx\n", chain, (unsigned long)pcs[0], (unsigned long)pcs[1],
           (unsigned long)pcs[2], (unsigned long)pcs[3]);
    memset(m, 0, sizeof m);   /* six records, each below the last: the fifth step down ends the walk */
    for (int i = 0; i < 6; i++) REC(60 - 10 * i, i < 5 ? &m[50 - 10 * i] : 0, 0x100 * (i + 1));
    int down = cprof_frames((uintptr_t)&m[60], pcs, 0, CPROF_DEPTH, 0);
    REC(0, &m[0], 0x500);
    int loop = cprof_frames((uintptr_t)&m[0], pcs, 0, CPROF_DEPTH, 0);
    int unaligned = cprof_frames((uintptr_t)&m[0] + 4, pcs, 0, CPROF_DEPTH, 0);
    int unmapped = cprof_frames((uintptr_t)0x10, pcs, 0, CPROF_DEPTH, 0);
    REC(30, &m[34], 0x600); REC(34, &m[38], 0x600); REC(38, 0, 0x700);   /* a recursion: both kept */
    int repeat = cprof_frames((uintptr_t)&m[30], pcs, 0, CPROF_DEPTH, 0);
    pcs[0] = 0x600;   /* the lr read before: the first record's left out, the next one's kept */
    int lr = cprof_frames((uintptr_t)&m[30], pcs, 1, CPROF_DEPTH, 0x600);
    REC(30, &m[34], 0x600); REC(34, &m[38], 0); REC(38, 0, 0x700);
    int zero = cprof_frames((uintptr_t)&m[30], pcs, 0, CPROF_DEPTH, 0);
    for (int i = 0; i < 31; i++) REC(2 * i, &m[2 * i + 2], 0x1000 + 4 * i);
    REC(62, 0, 0x2000);
    int capped = cprof_frames((uintptr_t)&m[0], pcs, 0, CPROF_DEPTH, 0);
    printf("[probe] down %d, loop %d, unaligned %d, unmapped %d, repeat %d, lr %d, zero %d, capped %d\n", down, loop,
           unaligned, unmapped, repeat, lr, zero, capped);
    #undef REC
}
static void names_line(void) {
    uint8_t *code = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);   /* in no image */
    if (code == MAP_FAILED) { puts("[probe] no mapping"); return; }
    g_fake_base = (uintptr_t)code;
    char frame[192], func[160], frame2[192], func2[160], frame3[192], func3[160];
    uintptr_t start = probe_name((uintptr_t)code + 0x10, 0, frame, sizeof frame, func, sizeof func);
    uintptr_t own = probe_name((uintptr_t)spin_here, 0, frame2, sizeof frame2, func2, sizeof func2);
    probe_name((uintptr_t)spin_here, 1, frame3, sizeof frame3, func3, sizeof func3);
    printf("[probe] no image: frame %s, func %s, start at base %d\n", frame, func, start == (uintptr_t)code);
    printf("[probe] own: frame %s, start at spin_here %d; as a return address: %s\n", frame2, own == (uintptr_t)spin_here,
           frame3);
    munmap(code, 4096);
    /* the jumps into libraries (calls to usleep, pthread_*, ...) have no symbols: dladdr gives the symbol before them */
    unsigned long size = 0;
    uint8_t *stubs = getsectiondata(&_mh_execute_header, "__TEXT", "__stubs", &size);
    if (!stubs || size < 16) { puts("[probe] stubs: none"); return; }
    Dl_info di;
    int other = dladdr(stubs + 8, &di) && di.dli_saddr && (uint8_t *)di.dli_saddr < stubs;
    uintptr_t at = probe_name((uintptr_t)stubs + 8, 0, frame, sizeof frame, func, sizeof func);
    printf("[probe] stubs: frame %s, func %s, start at the section %d, dladdr's symbol before them %d\n", frame, func,
           at == (uintptr_t)stubs, other);
}

int main(int argc, char **argv) {
    if (argc != 5) { fputs("usage: cpu-profile-probe <stacks file> <seconds> <microseconds> spin|sleep\n", stderr); return 2; }
    double seconds = atof(argv[2]);
    pthread_t th[4];
    void *(*mains[4])(void *) = {spin_main, half_main, deep_main, blocked_main};
    for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, mains[i], NULL);
    while (atomic_load(&g_ready) < 4) usleep(1000);
    usleep(50000);   /* every name set, the blocked thread waiting */
    static tcpu_row before[TCPU_MAX], after[TCPU_MAX];
    cprof_t *p = cprof_new((uint64_t)atoll(argv[3]) * 1000);
    if (!p) { puts("no memory"); return 1; }
    int nb = tcpu_snapshot(before, TCPU_MAX, NULL);
    cprof_run(p, seconds, strcmp(argv[4], "sleep") ? CPROF_SPIN : CPROF_SLEEP);
    int na = tcpu_snapshot(after, TCPU_MAX, NULL);
    atomic_store(&g_stop, 1);
    pthread_mutex_lock(&g_lock); pthread_cond_broadcast(&g_cond); pthread_mutex_unlock(&g_lock);
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    FILE *stacks = fopen(argv[1], "w");
    if (nb < 0 || na < 0 || !stacks) { puts("no snapshot or no stacks file"); return 1; }
    cprof_report(stdout, stacks, p, before, nb, after, na, probe_name);
    fclose(stacks);
    cprof_free(p);
    frames_line();
    names_line();
    return 0;
}
