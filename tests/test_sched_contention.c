/* Multi-threaded 6-core x 12-worker Horizon scheduler stress, invariant, regression, and contention benchmark.
   Exercises the real shared/runtime/threads.c (via games/totk/runtime/threads.c) under heavy futex,
   arbiter, condvar, event, yield, preemption, priority inheritance, core migration, >64 wake overflow,
   diagnostic G-unlock races, and live flag switching contention without game files or GPU.

   Usage: test_sched_contention [opt]
     opt = 1 (TOTK_SCHED_OPT=1, default) or 0 (TOTK_SCHED_OPT=0, legacy baseline). */
#include <assert.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Instrument pthread_mutex_lock(&G) and condvar waits/signals in this test binary only (zero overhead
   in production builds) to measure exact G lock acquisitions, contention, and condvar traffic. */
static _Atomic uint64_t g_test_G_locks, g_test_G_contended, g_test_G_wait_ns;
static _Atomic uint64_t g_test_cv_waits, g_test_cv_signals;
static pthread_mutex_t *g_test_G_ptr;
static _Atomic int g_r3_arm, g_r3_in_drop, g_r3_resume;
static _Atomic uintptr_t g_r3_waiter_pt;
static int *g_r3_reports_ptr;
static _Atomic int g_r3_reports_base;
static inline uint64_t test_mono_ns(void) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (uint64_t)((__uint128_t)mach_absolute_time() * tb.numer / tb.denom);
}
static inline int test_mutex_lock(pthread_mutex_t *m) {
    if (m != g_test_G_ptr) return pthread_mutex_lock(m);
    atomic_fetch_add_explicit(&g_test_G_locks, 1, memory_order_relaxed);
    if (pthread_mutex_trylock(m) == 0) return 0;
    atomic_fetch_add_explicit(&g_test_G_contended, 1, memory_order_relaxed);
    uint64_t t0 = test_mono_ns();
    int r = pthread_mutex_lock(m);
    atomic_fetch_add_explicit(&g_test_G_wait_ns, test_mono_ns() - t0, memory_order_relaxed);
    return r;
}
static inline int test_mutex_unlock(pthread_mutex_t *m) {
    int pause_diag = 0;
    if (m == g_test_G_ptr && atomic_load_explicit(&g_r3_arm, memory_order_acquire) &&
        (uintptr_t)pthread_self() == atomic_load_explicit(&g_r3_waiter_pt, memory_order_relaxed) &&
        g_r3_reports_ptr && *g_r3_reports_ptr > atomic_load_explicit(&g_r3_reports_base, memory_order_relaxed)) {
        if (atomic_exchange_explicit(&g_r3_arm, 0, memory_order_acq_rel)) pause_diag = 1;
    }
    int r = pthread_mutex_unlock(m);
    if (pause_diag) {
        atomic_store_explicit(&g_r3_in_drop, 1, memory_order_release);
        while (!atomic_load_explicit(&g_r3_resume, memory_order_acquire)) usleep(100);
    }
    return r;
}
static inline int test_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    if (m == g_test_G_ptr) atomic_fetch_add_explicit(&g_test_cv_waits, 1, memory_order_relaxed);
    return pthread_cond_wait(c, m);
}
static inline int test_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *dl) {
    if (m == g_test_G_ptr) atomic_fetch_add_explicit(&g_test_cv_waits, 1, memory_order_relaxed);
    return pthread_cond_timedwait(c, m, dl);
}
static inline int test_cond_timedwait_rel(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *rel) {
    if (m == g_test_G_ptr) atomic_fetch_add_explicit(&g_test_cv_waits, 1, memory_order_relaxed);
    return pthread_cond_timedwait_relative_np(c, m, rel);
}
static inline int test_cond_signal(pthread_cond_t *c) {
    atomic_fetch_add_explicit(&g_test_cv_signals, 1, memory_order_relaxed);
    return pthread_cond_signal(c);
}
#define pthread_mutex_lock(m) test_mutex_lock(m)
#define pthread_mutex_unlock(m) test_mutex_unlock(m)
#define pthread_cond_wait(c, m) test_cond_wait(c, m)
#define pthread_cond_timedwait(c, m, dl) test_cond_timedwait(c, m, dl)
#define pthread_cond_timedwait_relative_np(c, m, rel) test_cond_timedwait_rel(c, m, rel)
#define pthread_cond_signal(c) test_cond_signal(c)
#include "../games/totk/runtime/threads.c"
#undef pthread_cond_signal
#undef pthread_cond_timedwait_relative_np
#undef pthread_cond_timedwait
#undef pthread_cond_wait
#undef pthread_mutex_unlock
#undef pthread_mutex_lock

_Noreturn void runtime_fail(const char *message) {
    fprintf(stderr, "FAIL %s\n", message);
    exit(2);
}
uint64_t runtime_now_ns(void) { return test_mono_ns(); }
uint64_t runtime_hle_tsd_off;
int runtime_guest_code_pc(uint64_t pc) { (void)pc; return 0; }
pthread_key_t runtime_keys[8];
void runtime_thread_init(void) {}

static void need(int cond, const char *msg) {
    if (!cond) runtime_fail(msg);
}

static uint64_t task_csw(void) {
    task_events_info_data_t ev;
    mach_msg_type_number_t c = TASK_EVENTS_INFO_COUNT;
    need(task_info(mach_task_self(), TASK_EVENTS_INFO, (task_info_t)&ev, &c) == KERN_SUCCESS, "task_info csw");
    return (uint64_t)ev.csw;
}

static void ksvc(int num, uint64_t *r) {
    runtime_core_checkpoint();
    need(svc_thread(num, r) == 1, "svc_thread dispatch");
#ifdef GAME_BOTW
    runtime_core_checkpoint();
#endif
}

static int cur_vcore(void) {
    uint64_t r[31] = {0};
    ksvc(0x10, r);
    return (int)(uint32_t)r[0];
}

/* ---------- Core occupancy invariant checker ---------- */
static _Atomic int g_core_occ[NCORE];
static _Atomic int g_total_occ;
static _Atomic uint64_t g_dual_violations, g_over_ncore_violations;

static int enter_guest_work(int check_per_core) {
    int c = cur_vcore();
    need(c >= 0 && c < NCORE, "virtual core out of range");
    int tot = atomic_fetch_add_explicit(&g_total_occ, 1, memory_order_acq_rel) + 1;
    if (tot > NCORE) atomic_fetch_add_explicit(&g_over_ncore_violations, 1, memory_order_relaxed);
    if (check_per_core) {
        int occ = atomic_fetch_add_explicit(&g_core_occ[c], 1, memory_order_acq_rel) + 1;
        if (occ > 1) atomic_fetch_add_explicit(&g_dual_violations, 1, memory_order_relaxed);
    }
    return c;
}
static void leave_guest_work(int c, int check_per_core) {
    if (check_per_core) atomic_fetch_sub_explicit(&g_core_occ[c], 1, memory_order_acq_rel);
    atomic_fetch_sub_explicit(&g_total_occ, 1, memory_order_acq_rel);
}

/* Guest-style Horizon mutex (SDK nn::os::detail::InternalCriticalSection) */
static void guest_mutex_lock(uint32_t *mu, uint32_t self_tag) {
    for (;;) {
        uint32_t expected = 0;
        if (__atomic_compare_exchange_n(mu, &expected, self_tag, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        if ((expected & ~WAITERS_BIT) == self_tag) runtime_fail("recursive guest mutex lock");
        uint32_t with_w = expected | WAITERS_BIT;
        if (expected == with_w ||
            __atomic_compare_exchange_n(mu, &expected, with_w, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            uint64_t r[31] = {0};
            r[0] = expected & ~WAITERS_BIT;
            r[1] = (uintptr_t)mu;
            r[2] = self_tag;
            ksvc(0x1A, r);
            need(r[0] == 0, "ArbitrateLock failed");
            if ((__atomic_load_n(mu, __ATOMIC_ACQUIRE) & ~WAITERS_BIT) == self_tag) return;
        }
    }
}
static void guest_mutex_unlock(uint32_t *mu, uint32_t self_tag) {
    uint32_t expected = self_tag;
    if (__atomic_compare_exchange_n(mu, &expected, 0, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return;
    uint64_t r[31] = {0};
    r[0] = (uintptr_t)mu;
    ksvc(0x1B, r);
    need(r[0] == 0, "ArbitrateUnlock failed");
}
static uint64_t guest_cv_wait(uint32_t *mu, uint32_t *cv, uint32_t self_tag, int64_t timeout_ns) {
    uint64_t r[31] = {0};
    r[0] = (uintptr_t)mu;
    r[1] = (uintptr_t)cv;
    r[2] = self_tag;
    r[3] = (uint64_t)timeout_ns;
    ksvc(0x1C, r);
    if (r[0] == R_TIMEOUT) guest_mutex_lock(mu, self_tag);
    return r[0];
}
static void guest_cv_broadcast(uint32_t *cv) {
    if (__atomic_load_n(cv, __ATOMIC_SEQ_CST) == 0) return;
    uint64_t r[31] = {0};
    r[0] = (uintptr_t)cv;
    r[1] = (uint64_t)(int64_t)-1;
    ksvc(0x1D, r);
    need(r[0] == 0, "SignalProcessWideKey failed");
}
static void guest_cv_signal(uint32_t *cv) {
    if (__atomic_load_n(cv, __ATOMIC_SEQ_CST) == 0) return;
    uint64_t r[31] = {0};
    r[0] = (uintptr_t)cv;
    r[1] = 1;
    ksvc(0x1D, r);
    need(r[0] == 0, "SignalProcessWideKey(1) failed");
}

/* Spawn a guest thread running on a host-allocated stack using production CreateThread/StartThread. */
typedef struct {
    void (*fn)(void *);
    void *arg;
    uint32_t handle;
    void *stack;
} gthread_t;

static void gthread_trampoline(uint64_t raw) {
    gthread_t *gt = (gthread_t *)(uintptr_t)raw;
    gt->fn(gt->arg);
    uint64_t r[31] = {0};
    ksvc(0x0A, r);
    runtime_fail("ExitThread returned");
}

static void gthread_spawn(gthread_t *gt, void (*fn)(void *), void *arg, int prio, int ideal_core, uint64_t mask) {
    gt->fn = fn;
    gt->arg = arg;
    gt->stack = mmap(NULL, 512 << 10, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    need(gt->stack != MAP_FAILED, "guest stack mmap");
    uint64_t r[31] = {0};
    r[1] = (uintptr_t)gthread_trampoline;
    r[2] = (uintptr_t)gt;
    r[3] = (uintptr_t)gt->stack + (512 << 10);
    r[4] = (uint64_t)prio;
    r[5] = (uint64_t)(int64_t)ideal_core;
    ksvc(0x08, r);
    need(r[0] == 0, "CreateThread failed");
    gt->handle = (uint32_t)r[1];
    if (mask) {
        uint64_t m[31] = {0};
        m[0] = gt->handle;
        m[1] = (uint64_t)(int64_t)ideal_core;
        m[2] = mask;
        ksvc(0x0F, m);
        need(m[0] == 0, "SetThreadCoreMask failed");
    }
    uint64_t s[31] = {gt->handle};
    ksvc(0x09, s);
    need(s[0] == 0, "StartThread failed");
}

static void gthread_join(gthread_t *gt) {
    uint32_t h = gt->handle;
    uint64_t r[31] = {0};
    r[1] = (uintptr_t)&h;
    r[2] = 1;
    r[3] = (uint64_t)-1;
    ksvc(0x18, r);
    need(r[0] == 0 && r[1] == 0, "WaitSynchronization(thread) failed");
    uint64_t c[31] = {h};
    ksvc(0x16, c);
    need(c[0] == 0, "CloseHandle(thread) failed");
    need(munmap(gt->stack, 512 << 10) == 0, "munmap guest stack");
}

#ifdef SCHED_OPT_SUPPORTED
/* Wait deterministically until thread handle `h` matches a scheduler predicate (holding G, yielding host CPU). */
static void wait_until_cqueued(uint32_t h, int want_park_mode) {
    for (int i = 0; i < 50000; i++) {
        pthread_mutex_lock(&G);
        thr_t *t = h_peek(h, O_THREAD);
        int ok = t && t->cqueued && (want_park_mode < 0 || t->park_mode == want_park_mode);
        pthread_mutex_unlock(&G);
        if (ok) return;
        usleep(100);
    }
    runtime_fail("timed out waiting for thread to become cqueued");
}
static void wait_until_wkind(uint32_t h, int want_kind, int want_park_mode) {
    for (int i = 0; i < 50000; i++) {
        pthread_mutex_lock(&G);
        thr_t *t = h_peek(h, O_THREAD);
        int ok = t && t->wkind == want_kind && (want_park_mode < 0 || t->park_mode == want_park_mode);
        pthread_mutex_unlock(&G);
        if (ok) return;
        usleep(100);
    }
    runtime_fail("timed out waiting for thread wkind");
}
#endif

/* ============================================================================
 * Phase 1: 12-Worker Condvar + Mutex Job-Batch Storm (TOTK2 6-core x 12-worker)
 * ============================================================================ */
enum { P1_WORKERS = 12, P1_BATCHES = 3000 };
static struct {
    uint32_t mu;
    uint32_t cv_work;
    uint32_t cv_done;
    int batch_id;
    int remaining;
    int stop;
    _Atomic uint64_t jobs_done;
    uint32_t main_tag;
} p1;

static void p1_worker(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    int seen_batch = 0;
    for (;;) {
        int c = enter_guest_work(1);
        volatile uint32_t spin = 0;
        for (int k = 0; k < 40; k++) spin += (uint32_t)(k ^ c);
        (void)spin;
        leave_guest_work(c, 1);

        guest_mutex_lock(&p1.mu, tag);
        while (!p1.stop && p1.batch_id == seen_batch) {
            guest_cv_wait(&p1.mu, &p1.cv_work, tag, -1);
        }
        if (p1.stop) {
            guest_mutex_unlock(&p1.mu, tag);
            return;
        }
        seen_batch = p1.batch_id;
        atomic_fetch_add_explicit(&p1.jobs_done, 1, memory_order_relaxed);
        int rem = --p1.remaining;
        if (rem == 0) guest_cv_signal(&p1.cv_done);
        guest_mutex_unlock(&p1.mu, tag);
    }
}

static void run_phase1(uint32_t main_tag) {
    memset(&p1, 0, sizeof p1);
    p1.main_tag = main_tag;
    gthread_t w[P1_WORKERS];
    for (int i = 0; i < P1_WORKERS; i++)
        gthread_spawn(&w[i], p1_worker, NULL, 44, i % NCORE, ALL_CORES);

    for (int b = 1; b <= P1_BATCHES; b++) {
        guest_mutex_lock(&p1.mu, main_tag);
        p1.batch_id = b;
        p1.remaining = P1_WORKERS;
        guest_cv_broadcast(&p1.cv_work);
        while (p1.remaining > 0) guest_cv_wait(&p1.mu, &p1.cv_done, main_tag, -1);
        guest_mutex_unlock(&p1.mu, main_tag);
    }
    guest_mutex_lock(&p1.mu, main_tag);
    p1.stop = 1;
    guest_cv_broadcast(&p1.cv_work);
    guest_mutex_unlock(&p1.mu, main_tag);
    for (int i = 0; i < P1_WORKERS; i++) gthread_join(&w[i]);
    need(atomic_load(&p1.jobs_done) == (uint64_t)P1_WORKERS * P1_BATCHES, "Phase 1 job count mismatch");
}

/* ============================================================================
 * Phase 2: 12-Worker Address-Arbiter Futex Storm (0x34 / 0x35 + timeout races)
 * ============================================================================ */
enum { P2_WORKERS = 12, P2_ROUNDS = 2500 };
static struct {
    _Atomic int32_t epoch;
    _Atomic int32_t done_cnt;
    _Atomic int32_t stop;
    _Atomic uint64_t wakes;
} p2;

static void p2_worker(void *arg) {
    int id = (int)(intptr_t)arg;
    int32_t seen = 0;
    for (;;) {
        int32_t cur = atomic_load_explicit(&p2.epoch, memory_order_acquire);
        if (atomic_load_explicit(&p2.stop, memory_order_acquire)) return;
        if (cur == seen) {
            uint64_t r[31] = {0};
            r[0] = (uintptr_t)&p2.epoch;
            r[1] = 2; /* WaitIfEqual */
            r[2] = (uint32_t)seen;
            r[3] = (id & 3) == 0 ? 150000ULL : (uint64_t)-1;
            ksvc(0x34, r);
            need(r[0] == 0 || r[0] == R_BAD_STATE || r[0] == R_TIMEOUT, "WaitForAddress unexpected rc");
            continue;
        }
        int c = enter_guest_work(1);
        seen = cur;
        atomic_fetch_add_explicit(&p2.wakes, 1, memory_order_relaxed);
        leave_guest_work(c, 1);
        if (atomic_fetch_add_explicit(&p2.done_cnt, 1, memory_order_acq_rel) + 1 == P2_WORKERS) {
            uint64_t r[31] = {0};
            r[0] = (uintptr_t)&p2.done_cnt;
            r[1] = 0;
            r[2] = 0;
            r[3] = 1;
            ksvc(0x35, r);
        }
    }
}

static void run_phase2(void) {
    memset(&p2, 0, sizeof p2);
    gthread_t w[P2_WORKERS];
    for (int i = 0; i < P2_WORKERS; i++)
        gthread_spawn(&w[i], p2_worker, (void *)(intptr_t)i, 44, i % NCORE, ALL_CORES);

    for (int round = 1; round <= P2_ROUNDS; round++) {
        atomic_store_explicit(&p2.done_cnt, 0, memory_order_release);
        uint64_t r[31] = {0};
        r[0] = (uintptr_t)&p2.epoch;
        r[1] = 1;
        r[2] = (uint32_t)(round - 1);
        r[3] = (uint64_t)(int64_t)-1;
        ksvc(0x35, r);
        need(r[0] == 0, "SignalToAddress(1) failed");
        for (;;) {
            int32_t d = atomic_load_explicit(&p2.done_cnt, memory_order_acquire);
            if (d == P2_WORKERS) break;
            uint64_t wq[31] = {0};
            wq[0] = (uintptr_t)&p2.done_cnt;
            wq[1] = 0;
            wq[2] = P2_WORKERS;
            wq[3] = (uint64_t)-1;
            ksvc(0x34, wq);
        }
    }
    atomic_store_explicit(&p2.stop, 1, memory_order_release);
    uint64_t s[31] = {(uintptr_t)&p2.epoch, 1, (uint32_t)P2_ROUNDS, (uint64_t)(int64_t)-1};
    ksvc(0x35, s);
    for (int i = 0; i < P2_WORKERS; i++) gthread_join(&w[i]);
    need(atomic_load(&p2.wakes) == (uint64_t)P2_WORKERS * P2_ROUNDS, "Phase 2 wake count mismatch");
}

/* ============================================================================
 * Phase 3: Yield Storm with Lower-Priority Waiters (tests g_core_wait_prio + swtch_pri)
 * ============================================================================ */
static struct {
    _Atomic int stop;
    _Atomic uint64_t yields_done;
    _Atomic uint64_t low_runs;
} p3;

static void p3_high_yielder(void *arg) {
    (void)arg;
    for (int i = 0; i < 15000; i++) {
        uint64_t r[31] = {0};
        ksvc(0x0B, r);
        atomic_fetch_add_explicit(&p3.yields_done, 1, memory_order_relaxed);
    }
}
static void p3_low_waiter(void *arg) {
    (void)arg;
    while (!atomic_load_explicit(&p3.stop, memory_order_acquire)) {
        int c = enter_guest_work(1);
        atomic_fetch_add_explicit(&p3.low_runs, 1, memory_order_relaxed);
        leave_guest_work(c, 1);
        uint64_t r[31] = {100000ULL};
        ksvc(0x0B, r);
    }
}

static void run_phase3(void) {
    memset(&p3, 0, sizeof p3);
    gthread_t hi[NCORE], lo[6];
    for (int i = 0; i < 6; i++) gthread_spawn(&lo[i], p3_low_waiter, NULL, 50, i % NCORE, ALL_CORES);
    for (int i = 0; i < NCORE; i++) gthread_spawn(&hi[i], p3_high_yielder, NULL, 44, i, ALL_CORES);
    for (int i = 0; i < NCORE; i++) gthread_join(&hi[i]);
    atomic_store_explicit(&p3.stop, 1, memory_order_release);
    for (int i = 0; i < 6; i++) gthread_join(&lo[i]);
    need(atomic_load(&p3.yields_done) == (uint64_t)NCORE * 15000, "Phase 3 yield count mismatch");
}

/* ============================================================================
 * Phase 4: Multi-Event WaitSynchronization + CancelSynchronization Storm
 * ============================================================================ */
enum { P4_WORKERS = 12, P4_ROUNDS = 400 };
static struct {
    uint32_t ev_w[P4_WORKERS], ev_r[P4_WORKERS];
    uint32_t done_w, done_r;
    _Atomic int ack;
    _Atomic int stop;
    _Atomic uint64_t handled;
} p4;

static void p4_worker(void *arg) {
    int id = (int)(intptr_t)arg;
    uint32_t hs[2] = {p4.ev_r[id], p4.ev_r[(id + 1) % P4_WORKERS]};
    for (;;) {
        uint64_t r[31] = {0};
        r[1] = (uintptr_t)hs;
        r[2] = 1;
        r[3] = (uint64_t)-1;
        ksvc(0x18, r);
        need(r[0] == 0 || r[0] == R_CANCELLED, "Phase 4 WaitSynchronization failed");
        if (atomic_load_explicit(&p4.stop, memory_order_acquire)) return;
        int c = enter_guest_work(1);
        atomic_fetch_add_explicit(&p4.handled, 1, memory_order_relaxed);
        leave_guest_work(c, 1);
        uint64_t clr[31] = {p4.ev_r[id]};
        ksvc(0x12, clr);
        if (atomic_fetch_add_explicit(&p4.ack, 1, memory_order_acq_rel) + 1 == P4_WORKERS) {
            uint64_t sig[31] = {p4.done_w};
            ksvc(0x11, sig);
        }
    }
}

static void run_phase4(void) {
    memset(&p4, 0, sizeof p4);
    uint64_t r[31] = {0};
    ksvc(0x45, r); p4.done_w = (uint32_t)r[1]; p4.done_r = (uint32_t)r[2];
    for (int i = 0; i < P4_WORKERS; i++) {
        ksvc(0x45, r); p4.ev_w[i] = (uint32_t)r[1]; p4.ev_r[i] = (uint32_t)r[2];
    }
    gthread_t w[P4_WORKERS];
    for (int i = 0; i < P4_WORKERS; i++)
        gthread_spawn(&w[i], p4_worker, (void *)(intptr_t)i, 44, i % NCORE, ALL_CORES);

    for (int round = 0; round < P4_ROUNDS; round++) {
        atomic_store_explicit(&p4.ack, 0, memory_order_release);
        uint64_t clr[31] = {p4.done_r};
        ksvc(0x12, clr);
        for (int i = 0; i < P4_WORKERS; i++) {
            uint64_t sig[31] = {p4.ev_w[i]};
            ksvc(0x11, sig);
        }
        uint64_t wq[31] = {0};
        wq[1] = (uintptr_t)&p4.done_r; wq[2] = 1; wq[3] = (uint64_t)-1;
        ksvc(0x18, wq);
        need(wq[0] == 0, "Phase 4 done wait failed");
    }
    atomic_store_explicit(&p4.stop, 1, memory_order_release);
    for (int i = 0; i < P4_WORKERS; i++) {
        if (i & 1) { uint64_t c[31] = {w[i].handle}; ksvc(0x19, c); }
        else { uint64_t s[31] = {p4.ev_w[i]}; ksvc(0x11, s); }
    }
    for (int i = 0; i < P4_WORKERS; i++) {
        gthread_join(&w[i]);
        uint64_t c1[31] = {p4.ev_w[i]}, c2[31] = {p4.ev_r[i]};
        ksvc(0x16, c1); ksvc(0x16, c2);
    }
    uint64_t c1[31] = {p4.done_w}, c2[31] = {p4.done_r};
    ksvc(0x16, c1); ksvc(0x16, c2);
    need(atomic_load(&p4.handled) == (uint64_t)P4_WORKERS * P4_ROUNDS, "Phase 4 event count mismatch");
}

/* ============================================================================
 * Deterministic Regressions (R1..R7): P0-1, P0-2, P1-1, P1-2, >64 wakes, P2, BotW mode-3
 * ============================================================================ */
#ifdef SCHED_OPT_SUPPORTED

/* R1 (P0-1): single-core mask, futex-parked waiter B + zero-timeout / 1->0 toggle by A.
   Before P0-1 fix: A's core_put granted core to B into wb, then A blocked in core_take before wb_flush -> deadlock! */
static struct {
    _Atomic int b_ran;
    _Atomic int a_ready;
    _Atomic int go;
    uint32_t mu;
    uint32_t cv;
} r1;

static void r1_thread_b(void *arg) {
    (void)arg;
    atomic_store_explicit(&r1.b_ran, 1, memory_order_release);
}
static void r1_thread_a(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    /* Lock mu, signal ready so main spawns B on our same single core (core 1), then trigger 1->0 toggle + yield/0-timeout! */
    guest_mutex_lock(&r1.mu, tag);
    atomic_store_explicit(&r1.a_ready, 1, memory_order_release);
    while (!atomic_load_explicit(&r1.go, memory_order_acquire)) __asm__ volatile("yield");
    /* 1. Zero-timeout WaitProcessWideKeyAtomic: lock_handoff + block(ns=0) must not trap wakes. */
    uint64_t w0[31] = {(uintptr_t)&r1.mu, (uintptr_t)&r1.cv, tag, 0};
    ksvc(0x1C, w0);
    need(w0[0] == R_TIMEOUT, "R1 zero-timeout 0x1C should return R_TIMEOUT");
    /* 2. SleepThread(0) yield right after live 1->0 toggle: core_put grants B (in wb) and A enters legacy core_take! */
    uint64_t y[31] = {0};
    ksvc(0x0B, y);
}

static void run_regression_r1_p0_1(void) {
    memset(&r1, 0, sizeof r1);
    need(runtime_thread_flag("sched_opt", 1) == 1, "R1 enable sched_opt");
    gthread_t ta, tb;
    gthread_spawn(&ta, r1_thread_a, NULL, 44, 1, 1ull << 1);
    while (!atomic_load_explicit(&r1.a_ready, memory_order_acquire)) usleep(100);
    /* Spawn B on the exact same single core (core 1) at equal prio 44 -> B parks in core_take_and_unlock (park_mode == 2). */
    gthread_spawn(&tb, r1_thread_b, NULL, 44, 1, 1ull << 1);
    wait_until_cqueued(tb.handle, 2);
    /* Flip sched_opt 1 -> 0 while B is futex-parked with park_mode == 2, then release A to yield on core 1! */
    need(runtime_thread_flag("sched_opt", 0) == 1, "R1 toggle 1->0");
    atomic_store_explicit(&r1.go, 1, memory_order_release);
    gthread_join(&tb);
    gthread_join(&ta);
    need(atomic_load(&r1.b_ran) == 1, "R1 thread B never ran (P0-1 deadlock)");
    need(runtime_thread_flag("sched_opt", 1) == 1, "R1 restore sched_opt");
}

/* R2 (P0-2): morphed park_mode == 2 + finite timeout + live 1->0 toggle, AND live 0->1 toggle on in-flight waiters! */
static struct {
    _Atomic int32_t futex_word;
    _Atomic int32_t futex_word2;
    _Atomic int32_t holder_go;
    _Atomic int stop_holders;
    _Atomic int holders_up;
    _Atomic uint64_t waiter_rc;
    _Atomic uint64_t waiter2_rc;
    _Atomic int core2_ran;
} r2;

static void r2_holder_gated(void *arg) {
    (void)arg;
    while (atomic_load_explicit(&r2.holder_go, memory_order_acquire) == 0) {
        uint64_t w[31] = {(uintptr_t)&r2.holder_go, 2, 0, (uint64_t)-1};
        ksvc(0x34, w);
    }
    atomic_fetch_add_explicit(&r2.holders_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r2.stop_holders, memory_order_acquire)) {
        (void)cur_vcore();
    }
}
static void r2_holder(void *arg) {
    (void)arg;
    atomic_fetch_add_explicit(&r2.holders_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r2.stop_holders, memory_order_acquire)) {
        (void)cur_vcore();
    }
}
static void r2_waiter(void *arg) {
    (void)arg;
    uint64_t r[31] = {0};
    r[0] = (uintptr_t)&r2.futex_word;
    r[1] = 2; /* WaitIfEqual */
    r[2] = 0;
    r[3] = 25000000ULL; /* 25 ms finite timeout; holder is already pre-spawned & gated so handoff takes microseconds */
    ksvc(0x34, r);
    atomic_store_explicit(&r2.waiter_rc, r[0], memory_order_release);
}
static void r2_waiter_legacy(void *arg) {
    (void)arg;
    uint64_t r[31] = {(uintptr_t)&r2.futex_word2, 2, 0, (uint64_t)-1};
    ksvc(0x34, r);
    atomic_store_explicit(&r2.waiter2_rc, r[0], memory_order_release);
}
static void r2_core_legacy(void *arg) {
    (void)arg;
    atomic_store_explicit(&r2.core2_ran, 1, memory_order_release);
}

static void run_regression_r2_p0_2(void) {
    /* 2a: 1 -> 0 live toggle while morphed (park_mode == 2) with finite timeout -> wait deterministically for legacy park_mode == 0! */
    memset(&r2, 0, sizeof r2);
    need(runtime_thread_flag("sched_opt", 1) == 1, "R2 enable sched_opt");
    /* Pre-spawn and park holder th on holder_go BEFORE starting tw's finite timeout so zero thread-creation latency races the timeout! */
    gthread_t th, tw;
    gthread_spawn(&th, r2_holder_gated, NULL, 44, 1, 1ull << 1);
    wait_until_wkind(th.handle, 3, -1);
    gthread_spawn(&tw, r2_waiter, NULL, 44, 1, 1ull << 1);
    wait_until_wkind(tw.handle, 3, 1);
    /* Release pre-spawned holder onto core 1 and wait until it owns core 1. */
    uint64_t hgo[31] = {(uintptr_t)&r2.holder_go, 1, 0, 1};
    ksvc(0x35, hgo);
    need(hgo[0] == 0, "R2 holder_go SignalToAddress failed");
    for (int i = 0; i < 50000 && atomic_load_explicit(&r2.holders_up, memory_order_acquire) < 1; i++) usleep(100);
    need(atomic_load(&r2.holders_up) >= 1, "R2 holder did not acquire core 1");
    /* Wake W via SignalToAddress while core 1 is busy -> W enters g_core_wait! */
    uint64_t sig[31] = {(uintptr_t)&r2.futex_word, 1, 0, 1};
    ksvc(0x35, sig);
    need(sig[0] == 0, "R2 SignalToAddress failed");
    wait_until_cqueued(tw.handle, -1);
    /* Toggle sched_opt 1 -> 0 while W is queued, then wait DETERMINISTICALLY until W's finite timeout fires
       and W re-enters legacy core_take (cqueued == 1 && park_mode == 0)! */
    need(runtime_thread_flag("sched_opt", 0) == 1, "R2 toggle 1->0");
    wait_until_cqueued(tw.handle, 0);
    /* Release core 1 holder -> W MUST wake cleanly from legacy core_take and return 0! */
    atomic_store_explicit(&r2.stop_holders, 1, memory_order_release);
    gthread_join(&th);
    gthread_join(&tw);
    need(atomic_load(&r2.waiter_rc) == 0, "R2 morphed waiter returned wrong result");

    /* 2b: 0 -> 1 live toggle while waiters are parked in-flight in legacy WaitForAddress AND legacy core_take (BEFORE join)! */
    memset(&r2, 0, sizeof r2);
    need(runtime_thread_flag("sched_opt", 0) == 1, "R2b set sched_opt=0");
    gthread_t tw2, th2, tc2;
    gthread_spawn(&tw2, r2_waiter_legacy, NULL, 44, 2, 1ull << 2);
    wait_until_wkind(tw2.handle, 3, 0);
    gthread_spawn(&th2, r2_holder, NULL, 44, 1, 1ull << 1);
    while (atomic_load_explicit(&r2.holders_up, memory_order_acquire) < 1) usleep(100);
    gthread_spawn(&tc2, r2_core_legacy, NULL, 44, 1, 1ull << 1);
    wait_until_cqueued(tc2.handle, 0);
    /* Flip 0 -> 1 while BOTH tw2 (wkind==3, park_mode==0) and tc2 (cqueued==1, park_mode==0) are actively parked! */
    need(runtime_thread_flag("sched_opt", 1) == 1, "R2b toggle 0->1");
    uint64_t sig2[31] = {(uintptr_t)&r2.futex_word2, 1, 0, 1};
    ksvc(0x35, sig2);
    need(sig2[0] == 0, "R2b SignalToAddress failed");
    atomic_store_explicit(&r2.stop_holders, 1, memory_order_release);
    gthread_join(&th2);
    gthread_join(&tw2);
    gthread_join(&tc2);
    need(atomic_load(&r2.waiter2_rc) == 0 && atomic_load(&r2.core2_ran) == 1, "R2b 0->1 in-flight waiters failed");
}

/* R3 (P1-1): Deterministic gate on core_wait_report G-drop concurrently with core_grant. */
static struct {
    _Atomic int ready;
    _Atomic int release;
    _Atomic int waiter_done;
} r3;

static void r3_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r3.ready, 1, memory_order_release);
    while (!atomic_load_explicit(&r3.release, memory_order_acquire)) usleep(100);
}
static void r3_waiter(void *arg) {
    (void)arg;
    int c = cur_vcore();
    need(c == 1, "R3 waiter must acquire core 1");
    atomic_store_explicit(&r3.waiter_done, 1, memory_order_release);
}

static void run_regression_r3_p1_1(void) {
    memset(&r3, 0, sizeof r3);
    gthread_t th, tw;
    gthread_spawn(&th, r3_holder, NULL, 44, 1, 1ull << 1);
    for (int i = 0; i < 50000 && !atomic_load_explicit(&r3.ready, memory_order_acquire); i++) usleep(100);
    need(atomic_load(&r3.ready) == 1, "R3 holder did not become ready");

    if (core_diag_on()) {
        /* Create tw (without StartThread yet), isolate the 400-report cap, and arm the diagnostic G-drop gate
           BEFORE tw ever queues in core_take_and_unlock so the gate can never be missed under host load! */
        tw.fn = r3_waiter;
        tw.arg = NULL;
        tw.stack = mmap(NULL, 512 << 10, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        need(tw.stack != MAP_FAILED, "R3 guest stack mmap");
        uint64_t cr[31] = {0, (uintptr_t)gthread_trampoline, (uintptr_t)&tw, (uintptr_t)tw.stack + (512 << 10), 44, 1};
        ksvc(0x08, cr); need(cr[0] == 0, "R3 CreateThread failed");
        tw.handle = (uint32_t)cr[1];
        uint64_t cm[31] = {tw.handle, 1, 1ull << 1};
        ksvc(0x0F, cm); need(cm[0] == 0, "R3 SetThreadCoreMask failed");

        pthread_mutex_lock(&G);
        int saved_reports = g_core_reports;
        g_core_reports = 0;
        thr_t *wt = h_peek(tw.handle, O_THREAD);
        need(wt != NULL, "R3 missing waiter thr_t");
        g_r3_reports_ptr = &g_core_reports;
        atomic_store_explicit(&g_r3_reports_base, 0, memory_order_relaxed);
        atomic_store_explicit(&g_r3_waiter_pt, (uintptr_t)wt->pt, memory_order_relaxed);
        atomic_store_explicit(&g_r3_in_drop, 0, memory_order_relaxed);
        atomic_store_explicit(&g_r3_resume, 0, memory_order_relaxed);
        atomic_store_explicit(&g_r3_arm, 1, memory_order_release);
        pthread_mutex_unlock(&G);

        uint64_t st[31] = {tw.handle};
        ksvc(0x09, st); need(st[0] == 0, "R3 StartThread failed");

        for (int i = 0; i < 50000 && !atomic_load_explicit(&g_r3_in_drop, memory_order_acquire); i++) usleep(100);
        need(atomic_load(&g_r3_in_drop) == 1, "R3 timed out waiting for core_wait_report G-drop");
        /* tw is now deterministically paused inside core_wait_report with G unlocked! Release th and wait
           until core_grant assigns core 1 to tw while tw is still paused in core_wait_report. */
        atomic_store_explicit(&r3.release, 1, memory_order_release);
        gthread_join(&th);
        pthread_mutex_lock(&G);
        int granted_core = wt->cur_core;
        pthread_mutex_unlock(&G);
        need(granted_core == 1, "R3 expected core_grant to assign core 1 during diag G-drop");
        atomic_store_explicit(&g_r3_resume, 1, memory_order_release);
        gthread_join(&tw);
        pthread_mutex_lock(&G);
        atomic_store_explicit(&g_r3_arm, 0, memory_order_release);
        g_core_reports = saved_reports;
        pthread_mutex_unlock(&G);
        need(atomic_load(&r3.waiter_done) == 1, "R3 waiter re-parked while holding granted core 1");
    } else {
        gthread_spawn(&tw, r3_waiter, NULL, 44, 1, 1ull << 1);
        wait_until_cqueued(tw.handle, -1);
        atomic_store_explicit(&r3.release, 1, memory_order_release);
        gthread_join(&th);
        gthread_join(&tw);
        need(atomic_load(&r3.waiter_done) == 1, "R3 waiter did not complete");
    }
}

/* R4 (P1-2): SetThreadCoreMask expansion, SetThreadPriority boost, and Priority Inheritance (eff_prio)
   via ArbitrateLock (0x1A), SetThreadPriority on a blocked lock waiter (0x0D), and lock_acquire_for (0x1D)! */
static struct {
    _Atomic int stop;
    _Atomic int holder_up;
    _Atomic int ran;
    uint32_t pi_mu;
    uint32_t pi_cv;
    _Atomic int32_t owner_gate;
    _Atomic int pi_owner_locked;
    _Atomic int pi_owner_done;
    _Atomic int pi_hi_done;
} r4;

static void r4_busy(void *arg) {
    (void)arg;
    atomic_fetch_add_explicit(&r4.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r4.stop, memory_order_acquire)) {
        (void)cur_vcore();
    }
}
static void r4_waiter_run(void *arg) {
    (void)arg;
    atomic_store_explicit(&r4.ran, 1, memory_order_release);
}
static void r4_pi_owner(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    guest_mutex_lock(&r4.pi_mu, tag);
    atomic_store_explicit(&r4.pi_owner_locked, 1, memory_order_release);
    /* Deterministic gate: park on owner_gate so tmid takes core 1, then main wakes owner_gate -> to queues on core 1! */
    while (atomic_load_explicit(&r4.owner_gate, memory_order_acquire) == 0) {
        uint64_t w[31] = {(uintptr_t)&r4.owner_gate, 2, 0, (uint64_t)-1};
        ksvc(0x34, w);
    }
    guest_mutex_unlock(&r4.pi_mu, tag);
    atomic_store_explicit(&r4.pi_owner_done, 1, memory_order_release);
}
static void r4_pi_hi(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    guest_mutex_lock(&r4.pi_mu, tag);
    guest_mutex_unlock(&r4.pi_mu, tag);
    atomic_store_explicit(&r4.pi_hi_done, 1, memory_order_release);
}
static void r4_pi_cv_hi(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    guest_mutex_lock(&r4.pi_mu, tag);
    /* WaitProcessWideKeyAtomic unlocks pi_mu and parks as wkind == 2 until 0x1D calls lock_acquire_for! */
    uint64_t r = guest_cv_wait(&r4.pi_mu, &r4.pi_cv, tag, -1);
    need(r == 0, "R4e guest_cv_wait failed");
    guest_mutex_unlock(&r4.pi_mu, tag);
    atomic_store_explicit(&r4.pi_hi_done, 1, memory_order_release);
}

static void r4_setup_owner_behind_mid(gthread_t *to, gthread_t *tmid) {
    gthread_spawn(to, r4_pi_owner, NULL, 52, 1, 1ull << 1);
    while (!atomic_load_explicit(&r4.pi_owner_locked, memory_order_acquire)) usleep(100);
    wait_until_wkind(to->handle, 3, -1);
    gthread_spawn(tmid, r4_busy, NULL, 44, 1, 1ull << 1);
    while (atomic_load_explicit(&r4.holder_up, memory_order_acquire) < 1) usleep(100);
    /* Wake owner_gate while core 1 is held by tmid -> to deterministically enters g_core_wait on core 1! */
    uint64_t s[31] = {(uintptr_t)&r4.owner_gate, 1, 0, 1};
    ksvc(0x35, s);
    need(s[0] == 0, "R4 owner_gate signal failed");
    wait_until_cqueued(to->handle, 2);
}

static void run_regression_r4_p1_2(void) {
    /* 4a: Mask expansion on infinitely-parked waiter -> immediately granted idle core 2 while core 1 stays busy! */
    memset(&r4, 0, sizeof r4);
    gthread_t th, tw;
    gthread_spawn(&th, r4_busy, NULL, 44, 1, 1ull << 1);
    while (atomic_load_explicit(&r4.holder_up, memory_order_acquire) < 1) usleep(100);
    gthread_spawn(&tw, r4_waiter_run, NULL, 44, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    uint64_t m[31] = {tw.handle, 2, (1ull << 1) | (1ull << 2)};
    ksvc(0x0F, m);
    need(m[0] == 0, "R4a SetThreadCoreMask failed");
    gthread_join(&tw);
    need(atomic_load(&r4.ran) == 1, "R4a mask-expanded waiter starved");
    atomic_store_explicit(&r4.stop, 1, memory_order_release);
    gthread_join(&th);

    /* 4b: Priority boost on infinitely-parked waiter -> core_waiter_recheck kicks prio-48 holder on core 1! */
    memset(&r4, 0, sizeof r4);
    gthread_spawn(&th, r4_busy, NULL, 48, 1, 1ull << 1);
    while (atomic_load_explicit(&r4.holder_up, memory_order_acquire) < 1) usleep(100);
    gthread_spawn(&tw, r4_waiter_run, NULL, 52, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    uint64_t p[31] = {tw.handle, 30};
    ksvc(0x0D, p);
    need(p[0] == 0, "R4b SetThreadPriority failed");
    gthread_join(&tw);
    need(atomic_load(&r4.ran) == 1, "R4b priority-boosted waiter starved");
    atomic_store_explicit(&r4.stop, 1, memory_order_release);
    gthread_join(&th);

    /* 4c: PI via ArbitrateLock (0x1A): prio-30 blocks on pi_mu owned by prio-52 `to` behind prio-44 `tmid`. */
    memset(&r4, 0, sizeof r4);
    gthread_t to, tmid, thi;
    r4_setup_owner_behind_mid(&to, &tmid);
    gthread_spawn(&thi, r4_pi_hi, NULL, 30, 2, 1ull << 2);
    gthread_join(&thi);
    atomic_store_explicit(&r4.stop, 1, memory_order_release);
    gthread_join(&tmid);
    gthread_join(&to);
    need(atomic_load(&r4.pi_owner_done) == 1 && atomic_load(&r4.pi_hi_done) == 1, "R4c PI (0x1A) did not unblock owner");

    /* 4d: PI via SetThreadPriority (0x0D) on a blocked lock waiter + verify g_core_wait_prio caches eff_prio! */
    memset(&r4, 0, sizeof r4);
    r4_setup_owner_behind_mid(&to, &tmid);
    /* Spawn prio-50 lock waiter on core 2: eff_prio(to) becomes 50 (> 44), so to stays parked behind tmid! */
    gthread_spawn(&thi, r4_pi_hi, NULL, 50, 2, 1ull << 2);
    wait_until_wkind(thi.handle, 1, -1);
    /* Verify g_core_wait_prio for core 1 reflects eff_prio(to) <= 50 (not raw 52)! */
    {
        uint64_t packed = __atomic_load_n(&g_core_wait_prio, __ATOMIC_ACQUIRE);
        int c1_prio = (int)((packed >> (1 * 8)) & 0xffu);
        need(c1_prio <= 50, "R4d g_core_wait_prio did not reflect eff_prio(to)");
    }
    /* Now boost blocked lock waiter thi from 50 -> 30 via 0x0D -> must re-evaluate owner `to` and preempt tmid! */
    uint64_t boost[31] = {thi.handle, 30};
    ksvc(0x0D, boost);
    need(boost[0] == 0, "R4d SetThreadPriority on lock waiter failed");
    gthread_join(&thi);
    atomic_store_explicit(&r4.stop, 1, memory_order_release);
    gthread_join(&tmid);
    gthread_join(&to);
    need(atomic_load(&r4.pi_owner_done) == 1 && atomic_load(&r4.pi_hi_done) == 1, "R4d PI (0x0D) did not unblock owner");

    /* 4e: PI via lock_acquire_for (0x1D condvar -> mutex transition)! */
    memset(&r4, 0, sizeof r4);
    gthread_spawn(&thi, r4_pi_cv_hi, NULL, 30, 2, 1ull << 2);
    wait_until_wkind(thi.handle, 2, -1);
    r4_setup_owner_behind_mid(&to, &tmid);
    /* SignalProcessWideKey transitions prio-30 thi from wkind==2 -> wkind==1 on pi_mu owned by prio-52 `to`! */
    guest_cv_signal(&r4.pi_cv);
    gthread_join(&thi);
    atomic_store_explicit(&r4.stop, 1, memory_order_release);
    gthread_join(&tmid);
    gthread_join(&to);
    need(atomic_load(&r4.pi_owner_done) == 1 && atomic_load(&r4.pi_hi_done) == 1, "R4e PI (lock_acquire_for) did not unblock owner");

    /* 4f: Cross-core 1->0 toggle + 0x1A PI lock-owner wakeup on legacy block_inner path! */
    memset(&r4, 0, sizeof r4);
    r4_setup_owner_behind_mid(&to, &tmid);
    need(runtime_thread_flag("sched_opt", 0) == 1, "R4f toggle 1->0");
    /* High-prio thi on core 2 enters 0x1A under sched_opt==0 -> legacy block_inner MUST call pi_recheck_owner
       and kick/unblock `to` (still queued on core 1 behind prio-44 `tmid`)! */
    gthread_spawn(&thi, r4_pi_hi, NULL, 30, 2, 1ull << 2);
    gthread_join(&thi);
    atomic_store_explicit(&r4.stop, 1, memory_order_release);
    gthread_join(&tmid);
    gthread_join(&to);
    need(atomic_load(&r4.pi_owner_done) == 1 && atomic_load(&r4.pi_hi_done) == 1, "R4f cross-core 1->0 PI (0x1A) starved owner");
    need(runtime_thread_flag("sched_opt", 1) == 1, "R4f restore sched_opt");
}

/* R5: REAL >64 simultaneous wakes in wake_batch_t (park_mode == 3 WaitSynchronization, no morphing absorption!)
   + deterministic deferred thr_free under active wake_refs while wb_flush is held! */
enum { R5_WAITERS = 80 };
static struct {
    uint32_t ev_w, ev_r;
    _Atomic int exited;
} r5;

static void r5_sync_worker(void *arg) {
    (void)arg;
    uint64_t r[31] = {0};
    r[1] = (uintptr_t)&r5.ev_r;
    r[2] = 1;
    r[3] = (uint64_t)-1;
    ksvc(0x18, r);
    need(r[0] == 0 && r[1] == 0, "R5 WaitSynchronization failed");
    atomic_fetch_add_explicit(&r5.exited, 1, memory_order_release);
}

static void run_regression_r5_overflow_64(void) {
    /* 5a: 80 threads parked in WaitSynchronization (park_mode == 3) -> ONE SignalEvent wakes all 80 via sched_unpark,
       filling wake_batch_t to WAKE_BATCH_CAP (64) and forcing the overflow wake_addr_one fallback for threads 65..80! */
    memset(&r5, 0, sizeof r5);
    uint64_t ev[31] = {0};
    ksvc(0x45, ev); need(ev[0] == 0, "R5 CreateEvent");
    r5.ev_w = (uint32_t)ev[1]; r5.ev_r = (uint32_t)ev[2];
    gthread_t w[R5_WAITERS];
    for (int i = 0; i < R5_WAITERS; i++)
        gthread_spawn(&w[i], r5_sync_worker, NULL, 44, i % NCORE, ALL_CORES);
    for (int i = 0; i < R5_WAITERS; i++) wait_until_wkind(w[i].handle, 4, 3);
    uint64_t s[31] = {r5.ev_w};
    ksvc(0x11, s);
    need(s[0] == 0, "R5 SignalEvent(80) failed");
    for (int i = 0; i < R5_WAITERS; i++) gthread_join(&w[i]);
    need(atomic_load(&r5.exited) == R5_WAITERS, "R5 >64 simultaneous wakes missed threads");
    uint64_t c1[31] = {r5.ev_w}, c2[31] = {r5.ev_r};
    ksvc(0x16, c1); ksvc(0x16, c2);

    /* 5b: Deterministic deferred thr_free while wb_flush is held! */
    memset(&r5, 0, sizeof r5);
    ksvc(0x45, ev); need(ev[0] == 0, "R5b CreateEvent");
    r5.ev_w = (uint32_t)ev[1]; r5.ev_r = (uint32_t)ev[2];
    gthread_t tx;
    gthread_spawn(&tx, r5_sync_worker, NULL, 44, 1, ALL_CORES);
    wait_until_wkind(tx.handle, 4, 3);

    wake_batch_t hold_wb = {0};
    thr_t *tx_ptr = NULL;
    pthread_mutex_lock(&G);
    tx_ptr = h_peek(tx.handle, O_THREAD);
    need(tx_ptr != NULL && tx_ptr->heap_owned == 1, "R5b missing heap-owned thr_t");
    event_t *eobj = h_peek(r5.ev_w, O_EVENT_W);
    need(eobj != NULL, "R5b missing event");
    eobj->signaled = 1;
    wake_batch_t *prev = g_wb_cur;
    g_wb_cur = &hold_wb;
    wake(tx_ptr, 0);
    g_wb_cur = prev;
    need(hold_wb.n == 1 && hold_wb.t[0] == tx_ptr, "R5b wake did not capture tx in hold_wb");
    need(__atomic_load_n(&tx_ptr->wake_refs, __ATOMIC_ACQUIRE) == 2, "R5b wake_refs expected 2");
    pthread_mutex_unlock(&G);

    /* Poke tx's futex WITHOUT calling wb_flush(&hold_wb), then join + CloseHandle tx so thread_main calls thr_free! */
    wake_addr_one(tx_ptr);
    gthread_join(&tx);
    /* Wait deterministically until thread_main finishes thr_release_ref (wake_refs drops 2 -> 1, NOT freed yet!). */
    for (int i = 0; i < 50000 && __atomic_load_n(&tx_ptr->wake_refs, __ATOMIC_ACQUIRE) != 1; i++) usleep(100);
    need(__atomic_load_n(&tx_ptr->wake_refs, __ATOMIC_ACQUIRE) == 1, "R5b deferred thr_free did not retain ref");
    /* Now flush hold_wb -> drops wake_refs 1 -> 0 and frees tx_ptr cleanly with zero UAF! */
    wb_flush(&hold_wb);
    need(hold_wb.n == 0, "R5b wb_flush did not drain hold_wb");
    c1[0] = r5.ev_w; c2[0] = r5.ev_r;
    ksvc(0x16, c1); ksvc(0x16, c2);
}

/* R7 (P0 BotW): >4-handle WaitSynchronization (park_mode == 3) + spurious unrelated event + 1->0 toggle
   must call core_cancel_wait(t) before legacy block so sleeping waiter does not steal core 1 and deadlock producer! */
static struct {
    uint32_t ew[6], er[6];
    uint32_t u_w, u_r;
    _Atomic int holder_up;
    _Atomic int stop_holder;
    _Atomic int prod_done;
    _Atomic uint64_t rc;
    _Atomic uint64_t idx;
} r7;

static void r7_waiter(void *arg) {
    (void)arg;
    uint64_t r[31] = {0};
    r[1] = (uintptr_t)r7.er;
    r[2] = 6;
    r[3] = (uint64_t)-1;
    ksvc(0x18, r);
    atomic_store_explicit(&r7.rc, r[0], memory_order_release);
    atomic_store_explicit(&r7.idx, r[1], memory_order_release);
}
static void r7_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r7.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r7.stop_holder, memory_order_acquire)) (void)cur_vcore();
}
static void r7_producer(void *arg) {
    (void)arg;
    uint64_t s[31] = {r7.ew[5]};
    ksvc(0x11, s);
    need(s[0] == 0, "R7 producer SignalEvent failed");
    atomic_store_explicit(&r7.prod_done, 1, memory_order_release);
}

static void run_regression_r7_botw_mode3_unqueue(void) {
    memset(&r7, 0, sizeof r7);
    need(runtime_thread_flag("sched_opt", 1) == 1, "R7 enable sched_opt");
    for (int i = 0; i < 6; i++) {
        uint64_t r[31] = {0}; ksvc(0x45, r); need(r[0] == 0, "R7 CreateEvent");
        r7.ew[i] = (uint32_t)r[1]; r7.er[i] = (uint32_t)r[2];
    }
    { uint64_t r[31] = {0}; ksvc(0x45, r); need(r[0] == 0, "R7 CreateEvent unrelated"); r7.u_w = (uint32_t)r[1]; r7.u_r = (uint32_t)r[2]; }

    /* Pin waiter tw to core 1 only; let it park on 6 handles with park_mode == 3. */
    gthread_t tw, th, tp;
    gthread_spawn(&tw, r7_waiter, NULL, 44, 1, 1ull << 1);
    wait_until_wkind(tw.handle, 4, 3);
    /* Occupy core 1 with holder th so BotW's wake_queue enqueues tw in g_core_wait on spurious wake! */
    gthread_spawn(&th, r7_holder, NULL, 44, 1, 1ull << 1);
    while (!atomic_load_explicit(&r7.holder_up, memory_order_acquire)) usleep(100);
    /* Flip sched_opt 1 -> 0 while tw is still parked with park_mode == 3, then signal UNRELATED event u_w!
       wake_sync_waiters wakes tw (nwh == 6 > 4), BotW wake_queue puts tw in g_core_wait, tw re-checks handles
       (none ready), sees sched_opt == 0, and MUST core_cancel_wait(tw) before entering legacy block! */
    need(runtime_thread_flag("sched_opt", 0) == 1, "R7 toggle 1->0");
    uint64_t su[31] = {r7.u_w};
    ksvc(0x11, su);
    need(su[0] == 0, "R7 unrelated SignalEvent failed");
    wait_until_wkind(tw.handle, 4, 0);
    pthread_mutex_lock(&G);
    thr_t *wt = h_peek(tw.handle, O_THREAD);
    int still_cqueued = wt ? wt->cqueued : -1;
    pthread_mutex_unlock(&G);
    need(still_cqueued == 0, "R7 stale g_core_wait entry left after 1->0 fallback to legacy block");
    /* Spawn producer on core 1 only, release holder -> producer MUST acquire core 1 and signal ew[5]! */
    gthread_spawn(&tp, r7_producer, NULL, 44, 1, 1ull << 1);
    atomic_store_explicit(&r7.stop_holder, 1, memory_order_release);
    gthread_join(&th);
    gthread_join(&tp);
    gthread_join(&tw);
    need(atomic_load(&r7.prod_done) == 1 && atomic_load(&r7.rc) == 0 && atomic_load(&r7.idx) == 5,
         "R7 BotW mode-3 1->0 fallback failed");
    need(runtime_thread_flag("sched_opt", 1) == 1, "R7 restore sched_opt");
    for (int i = 0; i < 6; i++) {
        uint64_t c1[31] = {r7.ew[i]}, c2[31] = {r7.er[i]};
        ksvc(0x16, c1); ksvc(0x16, c2);
    }
    { uint64_t c1[31] = {r7.u_w}, c2[31] = {r7.u_r}; ksvc(0x16, c1); ksvc(0x16, c2); }
}

/* R6 (P2): Multi-handle WaitSynchronization (6 handles > 4 kept), INT64_MAX timeout overflow guard,
   and all WaitForAddress/SignalToAddress types (0, 1, 2). */
static struct {
    uint32_t hs[6];
    int nhs;
    int64_t timeout;
    _Atomic uint64_t rc;
    _Atomic uint64_t idx;
} r6_sync;

static void r6_sync_waiter(void *arg) {
    (void)arg;
    uint64_t r[31] = {0};
    r[1] = (uintptr_t)r6_sync.hs;
    r[2] = (uint64_t)r6_sync.nhs;
    r[3] = (uint64_t)r6_sync.timeout;
    ksvc(0x18, r);
    atomic_store_explicit(&r6_sync.rc, r[0], memory_order_release);
    atomic_store_explicit(&r6_sync.idx, r[1], memory_order_release);
}

static struct {
    _Atomic int32_t word;
    int type;
    int32_t val;
    _Atomic uint64_t rc;
} r6_addr;

static void r6_addr_waiter(void *arg) {
    (void)arg;
    uint64_t r[31] = {(uintptr_t)&r6_addr.word, (uint64_t)r6_addr.type, (uint32_t)r6_addr.val, (uint64_t)INT64_MAX};
    ksvc(0x34, r);
    atomic_store_explicit(&r6_addr.rc, r[0], memory_order_release);
}

static void run_regression_r6_p2_and_modes(void) {
    /* 6a: WaitSynchronization with 6 handles (>4 kept) and INT64_MAX timeout (tests deadline overflow guard!) */
    uint32_t ew[6], er[6];
    for (int i = 0; i < 6; i++) {
        uint64_t r[31] = {0}; ksvc(0x45, r); need(r[0] == 0, "R6 CreateEvent");
        ew[i] = (uint32_t)r[1]; er[i] = (uint32_t)r[2];
    }
    memset(&r6_sync, 0, sizeof r6_sync);
    for (int i = 0; i < 6; i++) r6_sync.hs[i] = er[i];
    r6_sync.nhs = 6;
    r6_sync.timeout = INT64_MAX;
    gthread_t tw;
    gthread_spawn(&tw, r6_sync_waiter, NULL, 44, 1, ALL_CORES);
    wait_until_wkind(tw.handle, 4, -1);
    uint64_t sig[31] = {ew[5]};
    ksvc(0x11, sig);
    gthread_join(&tw);
    need(atomic_load(&r6_sync.rc) == 0 && atomic_load(&r6_sync.idx) == 5, "R6a 6-handle INT64_MAX WaitSynchronization failed");
    for (int i = 0; i < 6; i++) {
        uint64_t c1[31] = {ew[i]}, c2[31] = {er[i]};
        ksvc(0x16, c1); ksvc(0x16, c2);
    }

    /* 6b: WaitForAddress type 1 (DecrementAndWaitIfLessThan) + INT64_MAX chunked finite timeout + SignalToAddress type 2 */
    memset(&r6_addr, 0, sizeof r6_addr);
    atomic_store(&r6_addr.word, 5);
    r6_addr.type = 1; /* DecrementAndWaitIfLessThan */
    r6_addr.val = 10;
    gthread_t ta[3];
    for (int i = 0; i < 3; i++) gthread_spawn(&ta[i], r6_addr_waiter, NULL, 44, i % NCORE, ALL_CORES);
    for (int i = 0; i < 3; i++) wait_until_wkind(ta[i].handle, 3, -1);
    /* Each of the 3 waiters decremented 5 -> 2. */
    need(atomic_load(&r6_addr.word) == 2, "R6b WaitForAddress type 1 did not decrement");
    /* SignalToAddress type 2 (ModifyByWaitingCountIfEqual), cnt=1 (<3 waiters) -> value stays 2, wakes 1! */
    uint64_t s1[31] = {(uintptr_t)&r6_addr.word, 2, 2, 1};
    ksvc(0x35, s1);
    need(s1[0] == 0 && atomic_load(&r6_addr.word) == 2, "R6b SignalToAddress(2, cnt=1) value mismatch");
    /* SignalToAddress type 2, cnt=-1 (wake all remaining 2 waiters) -> writes val - 2 == 0! */
    uint64_t s2[31] = {(uintptr_t)&r6_addr.word, 2, 2, (uint64_t)(int64_t)-1};
    ksvc(0x35, s2);
    need(s2[0] == 0 && atomic_load(&r6_addr.word) == 0, "R6b SignalToAddress(2, cnt=-1) must write val - 2");
    for (int i = 0; i < 3; i++) gthread_join(&ta[i]);
    need(atomic_load(&r6_addr.rc) == 0, "R6b waiter rc != 0");
    /* SignalToAddress type 2 with 0 waiters -> writes val + 1 == 1! */
    uint64_t s3[31] = {(uintptr_t)&r6_addr.word, 2, 0, 1};
    ksvc(0x35, s3);
    need(s3[0] == 0 && atomic_load(&r6_addr.word) == 1, "R6b SignalToAddress(2, nw=0) must write val + 1");
    /* SignalToAddress type 2 mismatch -> R_BAD_STATE without taking G */
    uint64_t s4[31] = {(uintptr_t)&r6_addr.word, 2, 99, 1};
    ksvc(0x35, s4);
    need(s4[0] == R_BAD_STATE, "R6b SignalToAddress mismatch must return R_BAD_STATE");
}

/* R8 (PR #2680 R1/R2): Running core owner lowers priority (0x0D SetThreadPriority) while a higher-priority
   waiter is parked on that core (external demotion, self-demotion without subsequent SVCs, PI loss when
   a blocked lock waiter lowers priority, cross-core external demotion while caller itself yields, and
   non-AP mode TLR preemption-disabled self-demotion triggering SVC 0x36). */
static struct {
    _Atomic int holder_up;
    _Atomic int caller_up;
    _Atomic int go;
    _Atomic int stop;
    _Atomic int release_w2;
    _Atomic int abort_spin;
    _Atomic int waiter_ran;
    _Atomic int wait2_ran;
    _Atomic int ran_before_ret;
    _Atomic int irq_flag_seen;
    _Atomic int ran_during_disabled;
    _Atomic int ran_after_0x36;
    _Atomic uint32_t target_handle;
    _Atomic uint64_t caller_rc;
    uint32_t mu;
    _Atomic int owner_locked;
    _Atomic int lock_waiter_done;
} r8;

static void r8_svc_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r8.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.stop, memory_order_acquire)) (void)cur_vcore();
}
static void r8_preempt_spin_holder(void *arg) {
    (void)arg;
    thr_t *self = me_or_null();
    need(self != NULL, "R8d missing self thr_t");
    atomic_store_explicit(&r8.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.stop, memory_order_acquire) &&
           !__atomic_load_n(&self->preempt, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("yield");
    }
    while (!atomic_load_explicit(&r8.stop, memory_order_acquire)) (void)cur_vcore();
}
static void r8_cross_core_caller(void *arg) {
    (void)arg;
    atomic_store_explicit(&r8.caller_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.go, memory_order_acquire)) __asm__ volatile("yield");
    /* Call svc_thread(0x0D) directly (without pre-SVC runtime_core_checkpoint) to deterministically hit the
       race window where a higher-priority waiter arrived on our own core just before 0x0D acquires G. */
    uint64_t p[31] = {atomic_load_explicit(&r8.target_handle, memory_order_acquire), 55};
    need(svc_thread(0x0D, p) == 1, "R8d svc_thread(0x0D) dispatch");
    atomic_store_explicit(&r8.caller_rc, p[0], memory_order_release);
}
static void r8_core2_waiter(void *arg) {
    (void)arg;
    need(cur_vcore() == 2, "R8d core-2 waiter expected core 2");
    atomic_store_explicit(&r8.wait2_ran, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.release_w2, memory_order_acquire)) (void)cur_vcore();
}
#ifndef GAME_BOTW
static void r8_tlr_self_demote_holder(void *arg) {
    (void)arg;
    uint16_t fake_tlr[0x104 / 2];
    memset(fake_tlr, 0, sizeof fake_tlr);
    thr_t *self = me_or_null();
    need(self != NULL, "R8e missing self thr_t");
    __atomic_store_n(&self->tlr16, fake_tlr, __ATOMIC_RELEASE);
    atomic_store_explicit(&r8.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.go, memory_order_acquire)) __asm__ volatile("yield");
    fake_tlr[0x100 / 2] = 1;
    fake_tlr[0x102 / 2] = 0;
    uint64_t p[31] = {H_CUR_THREAD, 55};
    ksvc(0x0D, p);
    need(p[0] == 0, "R8e self SetThreadPriority failed");
    atomic_store_explicit(&r8.ran_during_disabled, atomic_load_explicit(&r8.waiter_ran, memory_order_acquire), memory_order_release);
    /* Exit TLR preemption-disabled section: guest SDK calls SVC 0x36 only when interrupt_flag (+0x102) is set. */
    fake_tlr[0x100 / 2] = 0;
    uint16_t irq = fake_tlr[0x102 / 2];
    atomic_store_explicit(&r8.irq_flag_seen, (int)irq, memory_order_release);
    if (irq) {
        runtime_core_checkpoint();
        fake_tlr[0x102 / 2] = 0;
    }
    atomic_store_explicit(&r8.ran_after_0x36, atomic_load_explicit(&r8.waiter_ran, memory_order_acquire), memory_order_release);
    while (!atomic_load_explicit(&r8.waiter_ran, memory_order_acquire) &&
           !atomic_load_explicit(&r8.abort_spin, memory_order_acquire)) {
        __asm__ volatile("yield");
    }
    pthread_mutex_lock(&G);
    __atomic_store_n(&self->tlr16, NULL, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&G);
}
#endif
static void r8_self_demote_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r8.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.go, memory_order_acquire)) __asm__ volatile("yield");
    uint64_t p[31] = {H_CUR_THREAD, 55};
    ksvc(0x0D, p);
    need(p[0] == 0, "R8b self SetThreadPriority failed");
    atomic_store_explicit(&r8.ran_before_ret, atomic_load_explicit(&r8.waiter_ran, memory_order_acquire), memory_order_release);
    /* Pure user-mode wait (no SVCs): waiter MUST already have taken core 1 during 0x0D. */
    while (!atomic_load_explicit(&r8.waiter_ran, memory_order_acquire) &&
           !atomic_load_explicit(&r8.abort_spin, memory_order_acquire)) {
        __asm__ volatile("yield");
    }
}
static void r8_pi_holder(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    guest_mutex_lock(&r8.mu, tag);
    atomic_store_explicit(&r8.owner_locked, 1, memory_order_release);
    while (!atomic_load_explicit(&r8.stop, memory_order_acquire)) (void)cur_vcore();
    guest_mutex_unlock(&r8.mu, tag);
}
static void r8_pi_lock_waiter(void *arg) {
    (void)arg;
    uint32_t tag = runtime_thread_current_handle();
    guest_mutex_lock(&r8.mu, tag);
    guest_mutex_unlock(&r8.mu, tag);
    atomic_store_explicit(&r8.lock_waiter_done, 1, memory_order_release);
}
static void r8_core_waiter(void *arg) {
    (void)arg;
    need(cur_vcore() == 1, "R8 waiter expected core 1");
    atomic_store_explicit(&r8.waiter_ran, 1, memory_order_release);
}

static int wait_flag_300ms(_Atomic int *flag) {
    for (int i = 0; i < 3000; i++) {
        if (atomic_load_explicit(flag, memory_order_acquire)) return 1;
        usleep(100);
    }
    return atomic_load_explicit(flag, memory_order_acquire) != 0;
}

static void run_regression_r8_subcases(int test_pi) {
    /* 8a: External SetThreadPriority lowers running core-1 owner 44 -> 55 while prio-48 waiter is parked on core 1. */
    memset(&r8, 0, sizeof r8);
    gthread_t th, tw;
    gthread_spawn(&th, r8_svc_holder, NULL, 44, 1, 1ull << 1);
    need(wait_flag_300ms(&r8.holder_up), "R8a holder_up timeout");
    gthread_spawn(&tw, r8_core_waiter, NULL, 48, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    uint64_t p[31] = {th.handle, 55};
    ksvc(0x0D, p);
    need(p[0] == 0, "R8a SetThreadPriority failed");
    int ok = wait_flag_300ms(&r8.waiter_ran);
    atomic_store_explicit(&r8.stop, 1, memory_order_release);
    need(ok, "R8a core-1 waiter starved after running owner lowered priority 44->55");
    gthread_join(&tw);
    gthread_join(&th);

    /* 8b: Self SetThreadPriority(H_CUR_THREAD, 55) on core-1 owner followed by pure user-mode spin (no further SVCs). */
    memset(&r8, 0, sizeof r8);
    gthread_spawn(&th, r8_self_demote_holder, NULL, 44, 1, 1ull << 1);
    need(wait_flag_300ms(&r8.holder_up), "R8b holder_up timeout");
    gthread_spawn(&tw, r8_core_waiter, NULL, 48, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    atomic_store_explicit(&r8.go, 1, memory_order_release);
    ok = wait_flag_300ms(&r8.waiter_ran);
    if (!ok) atomic_store_explicit(&r8.abort_spin, 1, memory_order_release);
    need(ok, "R8b core-1 waiter deadlocked after owner self-lowered priority 44->55");
    gthread_join(&tw);
    gthread_join(&th);
    need(atomic_load(&r8.ran_before_ret) == 1, "R8b self-demoted owner returned from 0x0D before higher-prio waiter ran");

    if (!test_pi) return;
    /* 8c: PI drop on running core-1 owner (raw prio 52, boosted to 30 by lock waiter) when lock waiter lowers 30 -> 55. */
    memset(&r8, 0, sizeof r8);
    gthread_t to, tlk;
    gthread_spawn(&to, r8_pi_holder, NULL, 52, 1, 1ull << 1);
    need(wait_flag_300ms(&r8.owner_locked), "R8c owner_locked timeout");
    gthread_spawn(&tlk, r8_pi_lock_waiter, NULL, 30, 2, 1ull << 2);
    wait_until_wkind(tlk.handle, 1, -1);
    gthread_spawn(&tw, r8_core_waiter, NULL, 44, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    uint64_t pd[31] = {tlk.handle, 55};
    ksvc(0x0D, pd);
    need(pd[0] == 0, "R8c SetThreadPriority on lock waiter failed");
    ok = wait_flag_300ms(&r8.waiter_ran);
    atomic_store_explicit(&r8.stop, 1, memory_order_release);
    need(ok, "R8c core-1 waiter starved after running owner lost PI boost via 0x0D");
    gthread_join(&tw);
    gthread_join(&to);
    gthread_join(&tlk);
    need(atomic_load(&r8.lock_waiter_done) == 1, "R8c lock waiter did not complete");
}

static void run_regression_r8_owner_prio_drop(void) {
    run_regression_r8_subcases(1);

    /* 8d (PR #2680 R2 P1-1): Cross-core external demotion (t != me) while caller `me` itself is beaten
       on its own core (core 2) and self-yields in 0x0D -> target `t` on core 1 MUST still be rechecked! */
    memset(&r8, 0, sizeof r8);
    gthread_t tt, tw1, tc, tw2;
    gthread_spawn(&tt, r8_preempt_spin_holder, NULL, 44, 1, 1ull << 1);
    need(wait_flag_300ms(&r8.holder_up), "R8d target holder_up timeout");
    gthread_spawn(&tw1, r8_core_waiter, NULL, 48, 1, 1ull << 1);
    wait_until_cqueued(tw1.handle, 2);
    atomic_store_explicit(&r8.target_handle, tt.handle, memory_order_release);
    gthread_spawn(&tc, r8_cross_core_caller, NULL, 44, 2, 1ull << 2);
    need(wait_flag_300ms(&r8.caller_up), "R8d caller_up timeout");
    gthread_spawn(&tw2, r8_core2_waiter, NULL, 30, 2, 1ull << 2);
    wait_until_cqueued(tw2.handle, -1);
    atomic_store_explicit(&r8.go, 1, memory_order_release);
    int ok2 = wait_flag_300ms(&r8.wait2_ran);
    int ok1 = wait_flag_300ms(&r8.waiter_ran);
    atomic_store_explicit(&r8.release_w2, 1, memory_order_release);
    atomic_store_explicit(&r8.stop, 1, memory_order_release);
    need(ok2, "R8d caller did not self-yield core 2 to higher-prio waiter");
    need(ok1, "R8d cross-core target on core 1 was not rechecked when caller self-yielded in 0x0D");
    gthread_join(&tw1);
    gthread_join(&tw2);
    gthread_join(&tc);
    gthread_join(&tt);
    need(atomic_load(&r8.caller_rc) == 0, "R8d caller SetThreadPriority returned non-zero");

#ifndef GAME_BOTW
    /* Also verify the iOS / TOTK_ASYNC_PREEMPT=0 non-AP raw-priority path on 8a, 8b, and 8e (TLR 0x36). */
    pthread_mutex_lock(&G);
    int saved_ap = totk_ap_on();
    g_totk_ap = 0;
    pthread_mutex_unlock(&G);
    run_regression_r8_subcases(0);

    /* 8e (PR #2680 R2 P1-2): Non-AP mode with TLR preemption disabled (tlr16[0x100/2] == 1): self-demotion
       must still set tlr16[0x102/2] = 1 without sending SIGUSR2 so exiting the critical section triggers SVC 0x36. */
    memset(&r8, 0, sizeof r8);
    pthread_mutex_lock(&G);
    uint64_t kicks_before = g_ap_kicks;
    pthread_mutex_unlock(&G);
    gthread_t th_tlr, tw_tlr;
    gthread_spawn(&th_tlr, r8_tlr_self_demote_holder, NULL, 44, 1, 1ull << 1);
    need(wait_flag_300ms(&r8.holder_up), "R8e holder_up timeout");
    gthread_spawn(&tw_tlr, r8_core_waiter, NULL, 48, 1, 1ull << 1);
    wait_until_cqueued(tw_tlr.handle, 2);
    atomic_store_explicit(&r8.go, 1, memory_order_release);
    int ok_tlr = wait_flag_300ms(&r8.waiter_ran);
    if (!ok_tlr) atomic_store_explicit(&r8.abort_spin, 1, memory_order_release);
    gthread_join(&th_tlr);
    gthread_join(&tw_tlr);
    pthread_mutex_lock(&G);
    uint64_t kicks_after = g_ap_kicks;
    g_totk_ap = saved_ap;
    pthread_mutex_unlock(&G);
    need(ok_tlr, "R8e non-AP TLR preemption-disabled self-demotion did not wake waiter via SVC 0x36");
    need(atomic_load(&r8.ran_during_disabled) == 0, "R8e waiter preempted owner while TLR disable_count was set");
    need(atomic_load(&r8.irq_flag_seen) == 1, "R8e TLR interrupt_flag (+0x102) was not set in non-AP mode");
    need(atomic_load(&r8.ran_after_0x36) == 1, "R8e SVC 0x36 checkpoint did not hand core 1 to waiter");
    need(kicks_after == kicks_before, "R8e non-AP path must not send SIGUSR2");
#endif
}

/* R9 (PR #2680 R1/R2): Running core owner changes affinity mask (0x0F SetThreadCoreMask), freeing its core
   for blocked waiters via migration to an idle core (self and external, respecting waiter priority over LIFO
   queue order) or preemption off a disallowed core when t != cur() (including retry by lower-priority waiters
   when the initial kick signal is filtered by the host-call filter). */
static struct {
    _Atomic int holder_up;
    _Atomic int busy2_up;
    _Atomic int go;
    _Atomic int leave_host;
    _Atomic int stop;
    _Atomic int stop_busy2;
    _Atomic int abort_spin;
    _Atomic int waiter_ran;
    _Atomic int order_seq;
    _Atomic int hi_order;
    _Atomic int lo_order;
    _Atomic int holder_after_core;
    _Atomic int retry_sig_seen;
    _Atomic uint64_t ref_base;
    volatile uintptr_t fake_hle_slot;
} r9;

static void r9_self_expand_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r9.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r9.go, memory_order_acquire)) __asm__ volatile("yield");
    uint64_t m[31] = {H_CUR_THREAD, 2, (1ull << 1) | (1ull << 2)};
    ksvc(0x0F, m);
    need(m[0] == 0, "R9a self SetThreadCoreMask failed");
    /* Pure user-mode spin (no SVCs): waiter pinned to core 1 MUST run concurrently while we now own core 2! */
    while (!atomic_load_explicit(&r9.waiter_ran, memory_order_acquire) &&
           !atomic_load_explicit(&r9.abort_spin, memory_order_acquire)) {
        __asm__ volatile("yield");
    }
    atomic_store_explicit(&r9.holder_after_core, cur_vcore(), memory_order_release);
}
static void r9_pure_spin_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r9.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r9.stop, memory_order_acquire)) __asm__ volatile("yield");
    atomic_store_explicit(&r9.holder_after_core, cur_vcore(), memory_order_release);
}
static void r9_svc_holder(void *arg) {
    (void)arg;
    atomic_store_explicit(&r9.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r9.stop, memory_order_acquire)) (void)cur_vcore();
    atomic_store_explicit(&r9.holder_after_core, cur_vcore(), memory_order_release);
}
static uint64_t r9_read_refused(void) {
#ifdef GAME_BOTW
    return atomic_load_explicit(&g_preempt_refused, memory_order_acquire);
#else
    return __atomic_load_n(&g_ap_refused, __ATOMIC_ACQUIRE);
#endif
}
static void r9_filtered_owner(void *arg) {
    (void)arg;
    thr_t *self = me_or_null();
    need(self != NULL, "R9d missing self thr_t");
    __atomic_store_n(&r9.fake_hle_slot, 0, __ATOMIC_RELEASE); /* simulate owner currently inside a host function so first kick is filtered */
    __atomic_store_n(&self->hle_slot, &r9.fake_hle_slot, __ATOMIC_RELEASE);
    atomic_store_explicit(&r9.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r9.leave_host, memory_order_acquire) &&
           !atomic_load_explicit(&r9.abort_spin, memory_order_acquire)) {
        __asm__ volatile("yield");
    }
    /* Leave simulated host function back to pure guest code (no SVCs): lower-priority waiter's 1 ms retry
       timer must now send SIGUSR2 and deliver it to our preemption handler. */
    __atomic_store_n(&r9.fake_hle_slot, 1, __ATOMIC_RELEASE);
    uint64_t ref0 = atomic_load_explicit(&r9.ref_base, memory_order_acquire);
    while (r9_read_refused() <= ref0 && !atomic_load_explicit(&r9.abort_spin, memory_order_acquire)) {
        __asm__ volatile("yield");
    }
    if (r9_read_refused() > ref0) atomic_store_explicit(&r9.retry_sig_seen, 1, memory_order_release);
    pthread_mutex_lock(&G);
    __atomic_store_n(&self->hle_slot, NULL, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&G);
    while (!atomic_load_explicit(&r9.stop, memory_order_acquire)) (void)cur_vcore();
    atomic_store_explicit(&r9.holder_after_core, cur_vcore(), memory_order_release);
}
static void r9_busy_core2(void *arg) {
    (void)arg;
    atomic_store_explicit(&r9.busy2_up, 1, memory_order_release);
    while (!atomic_load_explicit(&r9.stop_busy2, memory_order_acquire)) (void)cur_vcore();
}
static void r9_waiter_one(void *arg) {
    (void)arg;
    need(cur_vcore() == 1, "R9 waiter expected core 1");
    atomic_store_explicit(&r9.waiter_ran, 1, memory_order_release);
}
static void r9_waiter_hi(void *arg) {
    (void)arg;
    need(cur_vcore() == 1, "R9b hi waiter expected core 1");
    int ord = atomic_fetch_add_explicit(&r9.order_seq, 1, memory_order_acq_rel) + 1;
    atomic_store_explicit(&r9.hi_order, ord, memory_order_release);
}
static void r9_waiter_lo(void *arg) {
    (void)arg;
    need(cur_vcore() == 1, "R9b lo waiter expected core 1");
    int ord = atomic_fetch_add_explicit(&r9.order_seq, 1, memory_order_acq_rel) + 1;
    atomic_store_explicit(&r9.lo_order, ord, memory_order_release);
    atomic_store_explicit(&r9.waiter_ran, 1, memory_order_release);
}

static void run_regression_r9_owner_mask_change(void) {
    /* 9a: Running prio-30 owner on core 1 expands its own mask {1} -> {1, 2} while prio-44 waiter is parked on core 1
       and core 2 is idle, then spins in user mode waiting for the core-1 waiter. */
    memset(&r9, 0, sizeof r9);
    gthread_t th, tw;
    gthread_spawn(&th, r9_self_expand_holder, NULL, 30, 1, 1ull << 1);
    need(wait_flag_300ms(&r9.holder_up), "R9a holder_up timeout");
    gthread_spawn(&tw, r9_waiter_one, NULL, 44, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    atomic_store_explicit(&r9.go, 1, memory_order_release);
    int ok = wait_flag_300ms(&r9.waiter_ran);
    if (!ok) atomic_store_explicit(&r9.abort_spin, 1, memory_order_release);
    need(ok, "R9a core-1 waiter deadlocked after owner expanded mask {1}->{1,2} with core 2 idle");
    gthread_join(&tw);
    gthread_join(&th);
    need(atomic_load(&r9.holder_after_core) == 2, "R9a migrated owner expected virtual core 2");

    /* 9b: External SetThreadCoreMask expands pure-spinning prio-30 owner {1} -> {1, 2} while TWO waiters
       (tw_hi prio 44 queued first, tw_lo prio 52 at LIFO head of g_core_wait) wait on core 1 -> tw_hi runs first! */
    memset(&r9, 0, sizeof r9);
    gthread_t tw_hi, tw_lo;
    gthread_spawn(&th, r9_pure_spin_holder, NULL, 30, 1, 1ull << 1);
    need(wait_flag_300ms(&r9.holder_up), "R9b holder_up timeout");
    gthread_spawn(&tw_hi, r9_waiter_hi, NULL, 44, 1, 1ull << 1);
    wait_until_cqueued(tw_hi.handle, 2);
    gthread_spawn(&tw_lo, r9_waiter_lo, NULL, 52, 1, 1ull << 1);
    wait_until_cqueued(tw_lo.handle, 2);
    uint64_t m[31] = {th.handle, 2, (1ull << 1) | (1ull << 2)};
    ksvc(0x0F, m);
    need(m[0] == 0, "R9b external SetThreadCoreMask failed");
    ok = wait_flag_300ms(&r9.waiter_ran);
    atomic_store_explicit(&r9.stop, 1, memory_order_release);
    need(ok, "R9b core-1 waiters starved after external owner mask expansion {1}->{1,2}");
    gthread_join(&tw_hi);
    gthread_join(&tw_lo);
    gthread_join(&th);
    need(atomic_load(&r9.hi_order) == 1 && atomic_load(&r9.lo_order) == 2, "R9b migrated core did not wake highest-prio waiter first");
    need(atomic_load(&r9.holder_after_core) == 2, "R9b externally migrated owner expected virtual core 2");

    /* 9c: External SetThreadCoreMask moves running owner (t != cur()) to disjoint mask {2} while core 2 is busy,
       releasing core 1 to lower-priority waiter tw! */
    memset(&r9, 0, sizeof r9);
    gthread_t tb2;
    gthread_spawn(&tb2, r9_busy_core2, NULL, 30, 2, 1ull << 2);
    need(wait_flag_300ms(&r9.busy2_up), "R9c busy2_up timeout");
    gthread_spawn(&th, r9_svc_holder, NULL, 30, 1, 1ull << 1);
    need(wait_flag_300ms(&r9.holder_up), "R9c holder_up timeout");
    gthread_spawn(&tw, r9_waiter_one, NULL, 50, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    uint64_t md[31] = {th.handle, 2, 1ull << 2};
    ksvc(0x0F, md);
    need(md[0] == 0, "R9c external disjoint SetThreadCoreMask failed");
    ok = wait_flag_300ms(&r9.waiter_ran);
    atomic_store_explicit(&r9.stop_busy2, 1, memory_order_release);
    atomic_store_explicit(&r9.stop, 1, memory_order_release);
    need(ok, "R9c core-1 waiter starved after external SetThreadCoreMask disallowed core 1 on t != cur()");
    gthread_join(&tw);
    gthread_join(&tb2);
    gthread_join(&th);
    need(atomic_load(&r9.holder_after_core) == 2, "R9c owner expected virtual core 2 after vacating disallowed core 1");

    /* 9d (PR #2680 R2 P1-3): External disjoint SetThreadCoreMask onto busy core 2 while owner is in a host
       call (first signal filtered) and core 1 has only a lower-priority waiter (prio 50 vs owner prio 30).
       The waiter MUST be woken onto its 1 ms retry timer, resend SIGUSR2 once the owner leaves the host
       call, and acquire core 1 without starving. */
    memset(&r9, 0, sizeof r9);
    gthread_spawn(&tb2, r9_busy_core2, NULL, 30, 2, 1ull << 2);
    need(wait_flag_300ms(&r9.busy2_up), "R9d busy2_up timeout");
    gthread_spawn(&th, r9_filtered_owner, NULL, 30, 1, 1ull << 1);
    need(wait_flag_300ms(&r9.holder_up), "R9d holder_up timeout");
    gthread_spawn(&tw, r9_waiter_one, NULL, 50, 1, 1ull << 1);
    wait_until_cqueued(tw.handle, 2);
    pthread_mutex_lock(&G);
#ifdef GAME_BOTW
    int ap_enabled = async_preempt_on();
    uint64_t skip0 = g_kick_skip_host, kicks0 = g_preempt_kicks;
#else
    int ap_enabled = totk_ap_on();
    uint64_t skip0 = g_ap_skip_host, kicks0 = g_ap_kicks;
#endif
    pthread_mutex_unlock(&G);
    uint64_t ref0 = r9_read_refused();
    atomic_store_explicit(&r9.ref_base, ref0, memory_order_release);
    uint64_t md2[31] = {th.handle, 2, 1ull << 2};
    ksvc(0x0F, md2);
    need(md2[0] == 0, "R9d external disjoint SetThreadCoreMask failed");
    if (ap_enabled) {
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        uint64_t skip1 = g_kick_skip_host, kicks1 = g_preempt_kicks;
#else
        uint64_t skip1 = g_ap_skip_host, kicks1 = g_ap_kicks;
#endif
        pthread_mutex_unlock(&G);
        need(skip1 > skip0, "R9d initial kick was not filtered by host-call filter");
        need(kicks1 == kicks0, "R9d filtered initial kick unexpectedly sent SIGUSR2");
        atomic_store_explicit(&r9.leave_host, 1, memory_order_release);
        int ok_sig = wait_flag_300ms(&r9.retry_sig_seen);
        ok = ok_sig && wait_flag_300ms(&r9.waiter_ran);
        if (!ok) atomic_store_explicit(&r9.abort_spin, 1, memory_order_release);
        atomic_store_explicit(&r9.stop_busy2, 1, memory_order_release);
        atomic_store_explicit(&r9.stop, 1, memory_order_release);
        gthread_join(&tw);
        gthread_join(&tb2);
        gthread_join(&th);
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        uint64_t kicks2 = g_preempt_kicks;
#else
        uint64_t kicks2 = g_ap_kicks;
#endif
        pthread_mutex_unlock(&G);
        need(ok_sig && kicks2 > kicks0, "R9d lower-priority waiter did not retry SIGUSR2 after initial filtered kick");
        need(ok, "R9d lower-priority waiter starved after disjoint SetThreadCoreMask with filtered initial signal");
        need(atomic_load(&r9.holder_after_core) == 2, "R9d owner expected virtual core 2 after vacating core 1");
    } else {
        atomic_store_explicit(&r9.abort_spin, 1, memory_order_release);
        atomic_store_explicit(&r9.stop_busy2, 1, memory_order_release);
        atomic_store_explicit(&r9.stop, 1, memory_order_release);
        gthread_join(&tw);
        gthread_join(&tb2);
        gthread_join(&th);
    }
}
#endif

/* ============================================================================
 * Phase 5: Core Migration & H_CUR_THREAD Fast Paths
 * ============================================================================ */
static struct {
    _Atomic int holder_up;
    _Atomic int stop;
    _Atomic int mig_ran;
} p5;

static void p5_spinner(void *arg) {
    (void)arg;
    atomic_store_explicit(&p5.holder_up, 1, memory_order_release);
    while (!atomic_load_explicit(&p5.stop, memory_order_acquire)) (void)cur_vcore();
}
static void p5_migrated_waiter(void *arg) {
    (void)arg;
    int c = cur_vcore();
    need(c == 1, "migrated thread must run on its only allowed core 1");
    atomic_store_explicit(&p5.mig_ran, 1, memory_order_release);
}

static void run_phase5(int opt) {
    memset(&p5, 0, sizeof p5);
    gthread_t holder, pinned;
    gthread_spawn(&holder, p5_spinner, NULL, 30, 1, (1ull << 1) | (1ull << 2));
    while (!atomic_load_explicit(&p5.holder_up, memory_order_acquire)) usleep(100);
    gthread_spawn(&pinned, p5_migrated_waiter, NULL, 44, 1, 1ull << 1);
    gthread_join(&pinned);
    need(atomic_load(&p5.mig_ran) == 1, "Core migration did not allow pinned thread to run");
    atomic_store_explicit(&p5.stop, 1, memory_order_release);
    gthread_join(&holder);

    /* H_CUR_THREAD fast paths */
    uint64_t r[31] = {0};
    r[1] = H_CUR_THREAD;
    ksvc(0x0C, r); need(r[0] == 0 && r[1] == 44, "GetThreadPriority(H_CUR_THREAD) mismatch");
    r[1] = H_CUR_THREAD;
    ksvc(0x25, r); need(r[0] == 0 && r[1] != 0, "GetThreadId(H_CUR_THREAD) mismatch");

#ifdef SCHED_OPT_SUPPORTED
    /* Run all deterministic regressions R1..R9 when opt == 1 */
    if (opt) {
        run_regression_r1_p0_1();
        run_regression_r2_p0_2();
        run_regression_r3_p1_1();
        run_regression_r4_p1_2();
        run_regression_r5_overflow_64();
        run_regression_r6_p2_and_modes();
        run_regression_r7_botw_mode3_unqueue();
        run_regression_r8_owner_prio_drop();
        run_regression_r9_owner_mask_change();
    }
#else
    (void)opt;
#endif
}

int main(int argc, char **argv) {
    int opt = argc > 1 ? atoi(argv[1]) : 1;
    setenv("TOTK_SCHED_OPT", opt ? "1" : "0", 1);
    unsetenv("TOTK_FREE_CORES");
    unsetenv("TOTK_YIELD_LOCK");
    g_test_G_ptr = &G;

    uint32_t main_tag = svc_thread_main_init();

    atomic_store(&g_test_G_locks, 0);
    atomic_store(&g_test_G_contended, 0);
    atomic_store(&g_test_G_wait_ns, 0);
    atomic_store(&g_test_cv_waits, 0);
    atomic_store(&g_test_cv_signals, 0);
    uint64_t csw0 = task_csw();
    uint64_t t0 = test_mono_ns();

    uint64_t p1_t0 = test_mono_ns(); run_phase1(main_tag); uint64_t p1_ns = test_mono_ns() - p1_t0;
    uint64_t p2_t0 = test_mono_ns(); run_phase2();         uint64_t p2_ns = test_mono_ns() - p2_t0;
    uint64_t p3_t0 = test_mono_ns(); run_phase3();         uint64_t p3_ns = test_mono_ns() - p3_t0;
    uint64_t p4_t0 = test_mono_ns(); run_phase4();         uint64_t p4_ns = test_mono_ns() - p4_t0;

    uint64_t dt_ns = test_mono_ns() - t0;
    uint64_t csw = task_csw() - csw0;
    uint64_t locks = atomic_load(&g_test_G_locks);
    uint64_t cont = atomic_load(&g_test_G_contended);
    uint64_t wns = atomic_load(&g_test_G_wait_ns);
    uint64_t cvw = atomic_load(&g_test_cv_waits);
    uint64_t cvs = atomic_load(&g_test_cv_signals);
    uint64_t total_locks = locks + cvw;

    run_phase5(opt);

    need(atomic_load(&g_dual_violations) == 0, "VIRTUAL CORE DUAL-OCCUPANCY VIOLATION");
    need(atomic_load(&g_over_ncore_violations) == 0, "ACTIVE THREADS EXCEEDED NCORE");

    pthread_mutex_lock(&G);
    need(g_wait == NULL, "g_wait not empty at exit");
#ifdef SCHED_OPT_SUPPORTED
    need(g_lock_waiters == 0, "g_lock_waiters not zero at exit");
    for (int i = 0; i < WAIT_BUCKETS; i++) need(g_wbucket[i] == NULL, "g_wbucket not empty at exit");
#endif
    need(g_core_wait == NULL, "g_core_wait not empty at exit");
    pthread_mutex_unlock(&G);

    printf("{\"status\":\"pass\",\"opt\":%d,\"ncore\":%d,\"wall_ms\":%.2f,\"p1_ms\":%.2f,\"p2_ms\":%.2f,\"p3_ms\":%.2f,\"p4_ms\":%.2f,"
           "\"g_locks\":%llu,\"cv_waits\":%llu,\"total_g_locks\":%llu,\"g_contended\":%llu,\"g_wait_ms\":%.2f,\"cv_signals\":%llu,\"csw\":%llu,\"dual_violations\":0}\n",
           opt, NCORE, dt_ns / 1e6, p1_ns / 1e6, p2_ns / 1e6, p3_ns / 1e6, p4_ns / 1e6,
           (unsigned long long)locks, (unsigned long long)cvw, (unsigned long long)total_locks,
           (unsigned long long)cont, wns / 1e6, (unsigned long long)cvs, (unsigned long long)csw);
    return 0;
}
