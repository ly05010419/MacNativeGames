/* Exercise the real runtime/threads.c pause barrier & resume behavior (TotK, BotW, and NS2 6-core TK2/BW2),
   including strictly async-signal-safe SIGUSR2 guest-PC parking under multi-core stress. */
#include "../games/totk/runtime/threads.c"
#include <assert.h>
#include <mach/mach_time.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <unistd.h>

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "FAIL %s\n", message); exit(2); }
uint64_t runtime_now_ns(void) { mach_timebase_info_data_t t; mach_timebase_info(&t); return (uint64_t)((__uint128_t)mach_absolute_time() * t.numer / t.denom); }
uint64_t runtime_hle_tsd_off;
pthread_key_t runtime_keys[8];
static pthread_key_t g_hle_key;

static _Atomic uintptr_t g_guest_pc_lo, g_guest_pc_hi;
int runtime_guest_code_pc(uint64_t pc) {
    uintptr_t lo = atomic_load_explicit(&g_guest_pc_lo, memory_order_acquire);
    uintptr_t hi = atomic_load_explicit(&g_guest_pc_hi, memory_order_acquire);
    return lo && pc >= lo && pc < hi;
}

static thr_t workers[NCORE];
static thr_t preemptor;
static _Atomic int worker_ready[NCORE], worker_stop, blocker_hold;
static _Atomic uint64_t worker_loops[NCORE], preemptor_runs;
static _Atomic int worker_spin_mode;

/* Real guest-code-like spin loop (NO SVCs, NO checkpoints) whose PC range is registered
   in [g_guest_pc_lo, g_guest_pc_hi) so SIGUSR2 parks it via the async-signal-safe handler. */
__attribute__((noinline)) static void guest_spin_body(int idx) {
    while (!atomic_load_explicit(&worker_stop, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&worker_loops[idx], 1, memory_order_relaxed);
        __asm__ volatile("yield" ::: "memory");
    }
}
__attribute__((noinline)) static void guest_spin_end_marker(void) { __asm__ volatile("" ::: "memory"); }

static void *worker_fn(void *arg) {
    int idx = (int)(intptr_t)arg;
    thr_t *w = &workers[idx];
    pthread_setspecific(g_keythr, w);
    pthread_mutex_lock(&G);
    core_take(w);
    atomic_store(&worker_ready[idx], 1);
    pthread_mutex_unlock(&G);
    while (!atomic_load(&worker_stop)) {
        if (atomic_load(&worker_spin_mode)) runtime_spin_wait(0, 0x1000);
        else runtime_core_checkpoint();
        atomic_fetch_add(&worker_loops[idx], 1);
        usleep(200);
    }
    pthread_mutex_lock(&G);
    core_put(w);
    pthread_mutex_unlock(&G);
    return NULL;
}

static void *sig_guest_worker_fn(void *arg) {
    int idx = (int)(intptr_t)arg;
    thr_t *w = &workers[idx];
    void *alt = malloc(256u << 10);
    assert(alt != NULL);
    stack_t ss = {.ss_sp = alt, .ss_size = 256u << 10, .ss_flags = 0};
    assert(sigaltstack(&ss, NULL) == 0);
    uint16_t *tlr = calloc(0x100, sizeof(uint16_t));
    assert(tlr != NULL);
    assert(pthread_setspecific(runtime_keys[2], tlr) == 0);
    assert(pthread_setspecific(g_hle_key, (void *)(uintptr_t)1) == 0);   /* non-zero: top-level guest code */
    assert(pthread_setspecific(g_keythr, w) == 0);

    pthread_mutex_lock(&G);
    core_take(w);
    pthread_mutex_unlock(&G);
    /* Record hle_slot / tlr16 just like a guest thread's first SVC does. */
    runtime_core_checkpoint();
    atomic_store_explicit(&worker_ready[idx], 1, memory_order_release);

    guest_spin_body(idx);

    assert(pthread_setspecific(g_hle_key, NULL) == 0);
    pthread_mutex_lock(&G);
    core_put(w);
    pthread_mutex_unlock(&G);
    stack_t off = {.ss_flags = SS_DISABLE};
    sigaltstack(&off, NULL);
    free(tlr);
    free(alt);
    return NULL;
}

static void *blocker_worker_fn(void *arg) {
    int idx = (int)(intptr_t)arg;
    thr_t *w = &workers[idx];
    assert(pthread_setspecific(g_hle_key, NULL) == 0);   /* 0: simulates host code (SIGUSR2 refused) */
    assert(pthread_setspecific(g_keythr, w) == 0);
    pthread_mutex_lock(&G);
    core_take(w);
    pthread_mutex_unlock(&G);
    runtime_core_checkpoint();
    atomic_store_explicit(&worker_ready[idx], 1, memory_order_release);
    while (!atomic_load_explicit(&worker_stop, memory_order_acquire)) {
        if (!atomic_load_explicit(&blocker_hold, memory_order_acquire)) runtime_core_checkpoint();
        usleep(200);
    }
    pthread_mutex_lock(&G);
    core_put(w);
    pthread_mutex_unlock(&G);
    return NULL;
}

static void *preemptor_fn(void *unused) {
    (void)unused;
    assert(pthread_setspecific(g_keythr, &preemptor) == 0);
    while (!atomic_load_explicit(&worker_stop, memory_order_acquire)) {
        pthread_mutex_lock(&G);
        core_take(&preemptor);
        pthread_mutex_unlock(&G);
        atomic_fetch_add_explicit(&preemptor_runs, 1, memory_order_relaxed);
        usleep(300);
        pthread_mutex_lock(&G);
        core_put(&preemptor);
        pthread_mutex_unlock(&G);
        usleep(300);
    }
    return NULL;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    int mode = atoi(argv[1]);
    if (mode == 3) setenv("TOTK_FREE_CORES", "1", 1);
    else unsetenv("TOTK_FREE_CORES");
    if (mode == 1 || mode == 4) setenv("TOTK_ASYNC_PREEMPT", "0", 1);
    else unsetenv("TOTK_ASYNC_PREEMPT");
    pthread_key_t reserved;
    assert(!pthread_key_create(&reserved, NULL));
    assert(!pthread_key_create(&g_keythr, NULL));
    for (int i = 0; i < 4; i++) assert(!pthread_key_create(&runtime_keys[i], NULL));
    assert(!pthread_key_create(&g_hle_key, NULL));

    if (mode == 0) {
        assert(!runtime_threads_is_paused());
        assert(runtime_threads_pause(50000000ull) == 0);
        assert(runtime_threads_is_paused() == 1);
        assert(runtime_threads_pause(50000000ull) == 0);
        runtime_threads_resume();
        assert(runtime_threads_is_paused() == 0);
        runtime_threads_resume();

        workers[0] = (thr_t){.handle = 0x1101, .cur_core = -1, .mask = 1, .core = 0, .prio = 44};
        pthread_cond_init(&workers[0].cv, NULL);
        assert(!pthread_create(&workers[0].pt, NULL, worker_fn, (void *)(intptr_t)0));
        while (!atomic_load(&worker_ready[0])) usleep(100);

        assert(runtime_threads_pause(1000000000ull) == 0);
        assert(runtime_threads_is_paused() == 1 && workers[0].cur_core == -1);
        uint64_t paused_at = atomic_load(&worker_loops[0]);
        usleep(20000);
        assert(atomic_load(&worker_loops[0]) == paused_at);

        runtime_threads_resume();
        assert(runtime_threads_is_paused() == 0);
        for (int i = 0; i < 500 && atomic_load(&worker_loops[0]) == paused_at; i++) usleep(1000);
        assert(atomic_load(&worker_loops[0]) > paused_at);
        atomic_store(&worker_stop, 1);
        assert(!pthread_join(workers[0].pt, NULL));
        puts("pass: threads pause checkpoint barrier and resume");
    } else if (mode == 1) {
        /* With TOTK_ASYNC_PREEMPT=0, timeout must roll back cleanly without raising unhandled SIGUSR2. */
        workers[0] = (thr_t){.handle = 0x1102, .cur_core = -1, .mask = 1, .core = 0, .prio = 44, .pt = pthread_self()};
        pthread_cond_init(&workers[0].cv, NULL);
        pthread_mutex_lock(&G); core_take(&workers[0]); pthread_mutex_unlock(&G);
        assert(runtime_threads_pause(30000000ull) == -1);
        assert(!runtime_threads_is_paused() && atomic_load(&g_pause_state) == 0 && workers[0].cur_core == 0);
        pthread_mutex_lock(&G); core_put(&workers[0]); pthread_mutex_unlock(&G);
        puts("pass: threads pause timeout rollback without async preempt");
    } else if (mode == 2) {
        /* Saturate every Horizon application core (3 on Switch 1, 6 on NS2/TK2/BW2), pause all, and resume all. */
#ifdef GAME_NS2
        assert(NCORE == 6);
#else
        assert(NCORE == 3);
#endif
        for (int i = 0; i < NCORE; i++) {
            workers[i] = (thr_t){.handle = 0x1200u + (uint32_t)i, .cur_core = -1, .mask = 1ull << i, .core = i, .prio = 44};
            pthread_cond_init(&workers[i].cv, NULL);
            assert(!pthread_create(&workers[i].pt, NULL, worker_fn, (void *)(intptr_t)i));
        }
        for (int i = 0; i < NCORE; i++) while (!atomic_load(&worker_ready[i])) usleep(100);
        pthread_mutex_lock(&G);
        for (int i = 0; i < NCORE; i++) assert(g_core_owner[i] == &workers[i]);
        pthread_mutex_unlock(&G);

        assert(runtime_threads_pause(1000000000ull) == 0);
        assert(runtime_threads_is_paused() == 1);
        uint64_t frozen[NCORE];
        for (int i = 0; i < NCORE; i++) {
            assert(workers[i].cur_core == -1 && g_core_owner[i] == NULL);
            frozen[i] = atomic_load(&worker_loops[i]);
        }
        usleep(20000);
        for (int i = 0; i < NCORE; i++) assert(atomic_load(&worker_loops[i]) == frozen[i]);

        runtime_threads_resume();
        assert(runtime_threads_is_paused() == 0);
        for (int i = 0; i < NCORE; i++) {
            for (int t = 0; t < 500 && atomic_load(&worker_loops[i]) == frozen[i]; t++) usleep(1000);
            assert(atomic_load(&worker_loops[i]) > frozen[i]);
        }
        atomic_store(&worker_stop, 1);
        for (int i = 0; i < NCORE; i++) assert(!pthread_join(workers[i].pt, NULL));
        printf("pass: threads pause all %d cores saturated and resumed\n", NCORE);
    } else if (mode == 3) {
        /* TOTK_FREE_CORES=1 disables virtual cores; pause must refuse instead of claiming success. */
        assert(runtime_threads_pause(50000000ull) == -1);
        assert(!runtime_threads_is_paused());
        puts("pass: threads pause refuses safely under TOTK_FREE_CORES=1");
    } else if (mode == 4) {
        /* Gated spin-wait threads must yield to the pause barrier even with TOTK_ASYNC_PREEMPT=0. */
        atomic_store(&worker_spin_mode, 1);
        workers[0] = (thr_t){.handle = 0x1301, .cur_core = -1, .mask = 1, .core = 0, .prio = 44};
        pthread_cond_init(&workers[0].cv, NULL);
        assert(!pthread_create(&workers[0].pt, NULL, worker_fn, (void *)(intptr_t)0));
        while (!atomic_load(&worker_ready[0])) usleep(100);

        assert(runtime_threads_pause(1000000000ull) == 0);
        assert(runtime_threads_is_paused() == 1 && workers[0].cur_core == -1);
        uint64_t frozen = atomic_load(&worker_loops[0]);
        usleep(20000);
        assert(atomic_load(&worker_loops[0]) == frozen);

        runtime_threads_resume();
        for (int t = 0; t < 500 && atomic_load(&worker_loops[0]) == frozen; t++) usleep(1000);
        assert(atomic_load(&worker_loops[0]) > frozen);
        atomic_store(&worker_stop, 1);
        assert(!pthread_join(workers[0].pt, NULL));
        puts("pass: threads pause yields from runtime_spin_wait without async preempt");
    } else if (mode == 5) {
        /* Real SIGUSR2 guest-PC async-signal-safe pause stress across all NCORE cores (no SVCs in loop). */
        runtime_hle_tsd_off = (uint64_t)g_hle_key * 8u;
        uintptr_t lo = (uintptr_t)&guest_spin_body;
        uintptr_t hi = (uintptr_t)&guest_spin_end_marker;
        if (hi <= lo) hi = lo + 0x1000;
        atomic_store_explicit(&g_guest_pc_lo, lo, memory_order_release);
        atomic_store_explicit(&g_guest_pc_hi, hi, memory_order_release);

        for (int i = 0; i < NCORE; i++) {
            workers[i] = (thr_t){.handle = 0x1400u + (uint32_t)i, .cur_core = -1, .mask = 1ull << i, .core = i, .prio = 44};
            pthread_cond_init(&workers[i].cv, NULL);
            assert(!pthread_create(&workers[i].pt, NULL, sig_guest_worker_fn, (void *)(intptr_t)i));
        }
        for (int i = 0; i < NCORE; i++) while (!atomic_load_explicit(&worker_ready[i], memory_order_acquire)) usleep(100);
        /* Wait until all workers are actively spinning inside guest_spin_body. */
        for (int i = 0; i < NCORE; i++) while (atomic_load_explicit(&worker_loops[i], memory_order_relaxed) < 10) usleep(100);

        for (int cycle = 0; cycle < 15; cycle++) {
            uint64_t sig_before = atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed);
            assert(runtime_threads_pause(1000000000ull) == 0);
            assert(runtime_threads_is_paused() == 1);
            uint64_t ep = atomic_load_explicit(&g_pause_epoch, memory_order_acquire);
            uint64_t frozen[NCORE];
            for (int i = 0; i < NCORE; i++) {
                assert(atomic_load_explicit(&workers[i].sig_pause_epoch, memory_order_acquire) == ep);
                frozen[i] = atomic_load_explicit(&worker_loops[i], memory_order_relaxed);
            }
            usleep(6000);
            for (int i = 0; i < NCORE; i++) assert(atomic_load_explicit(&worker_loops[i], memory_order_relaxed) == frozen[i]);

            runtime_threads_resume();
            assert(runtime_threads_is_paused() == 0);
            for (int i = 0; i < NCORE; i++) {
                for (int t = 0; t < 500 && atomic_load_explicit(&worker_loops[i], memory_order_relaxed) == frozen[i]; t++) usleep(1000);
                assert(atomic_load_explicit(&worker_loops[i], memory_order_relaxed) > frozen[i]);
            }
            for (int t = 0; t < 200 && atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed) < sig_before + (uint64_t)NCORE; t++) usleep(1000);
            assert(atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed) >= sig_before + (uint64_t)NCORE);
        }

        atomic_store_explicit(&worker_stop, 1, memory_order_release);
        for (int i = 0; i < NCORE; i++) assert(!pthread_join(workers[i].pt, NULL));
        printf("pass: threads pause async-signal-safe SIGUSR2 guest-PC stress (%d cores x 15 cycles)\n", NCORE);
    } else if (mode == 6) {
        /* Overlap SIGUSR2 guest-PC pause + timeout rollback + concurrent higher-priority preemption. */
        runtime_hle_tsd_off = (uint64_t)g_hle_key * 8u;
        uintptr_t lo = (uintptr_t)&guest_spin_body;
        uintptr_t hi = (uintptr_t)&guest_spin_end_marker;
        if (hi <= lo) hi = lo + 0x1000;
        atomic_store_explicit(&g_guest_pc_lo, lo, memory_order_release);
        atomic_store_explicit(&g_guest_pc_hi, hi, memory_order_release);

        int nspin = NCORE - 1;
        for (int i = 0; i < nspin; i++) {
            workers[i] = (thr_t){.handle = 0x1500u + (uint32_t)i, .cur_core = -1, .mask = 1ull << i, .core = i, .prio = 44};
            pthread_cond_init(&workers[i].cv, NULL);
            assert(!pthread_create(&workers[i].pt, NULL, sig_guest_worker_fn, (void *)(intptr_t)i));
        }
        workers[nspin] = (thr_t){.handle = 0x15ffu, .cur_core = -1, .mask = 1ull << nspin, .core = nspin, .prio = 44};
        pthread_cond_init(&workers[nspin].cv, NULL);
        assert(!pthread_create(&workers[nspin].pt, NULL, blocker_worker_fn, (void *)(intptr_t)nspin));

        for (int i = 0; i < NCORE; i++) while (!atomic_load_explicit(&worker_ready[i], memory_order_acquire)) usleep(100);
        for (int i = 0; i < nspin; i++) while (atomic_load_explicit(&worker_loops[i], memory_order_relaxed) < 10) usleep(100);

        /* High-priority preemptor competes for core 0 while pause + timeout rollback run. */
        preemptor = (thr_t){.handle = 0x15fe, .cur_core = -1, .mask = 1ull, .core = 0, .prio = 30};
        pthread_cond_init(&preemptor.cv, NULL);
        assert(!pthread_create(&preemptor.pt, NULL, preemptor_fn, NULL));

        int rollbacks = 0, full_pauses = 0;
        for (int cycle = 0; cycle < 20; cycle++) {
            if (cycle & 1) {
                /* Force timeout rollback while guest workers are receiving SIGUSR2 & preemptor is kicking. */
                atomic_store_explicit(&blocker_hold, 1, memory_order_release);
                int rc = runtime_threads_pause(4000000ull);
                if (rc == -1) {
                    rollbacks++;
                    assert(!runtime_threads_is_paused() && atomic_load_explicit(&g_pause_state, memory_order_acquire) == 0);
                } else {
                    runtime_threads_resume();
                }
                atomic_store_explicit(&blocker_hold, 0, memory_order_release);
            } else {
                atomic_store_explicit(&blocker_hold, 0, memory_order_release);
                assert(runtime_threads_pause(1000000000ull) == 0);
                assert(runtime_threads_is_paused() == 1);
                full_pauses++;
                usleep(4000);
                runtime_threads_resume();
                assert(runtime_threads_is_paused() == 0);
            }
            usleep(1000);
        }
        assert(rollbacks >= 5 && full_pauses >= 5);
        assert(atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed) > 0);
        assert(atomic_load_explicit(&preemptor_runs, memory_order_relaxed) > 0);

        atomic_store_explicit(&blocker_hold, 0, memory_order_release);
        atomic_store_explicit(&worker_stop, 1, memory_order_release);
        assert(!pthread_join(preemptor.pt, NULL));
        for (int i = 0; i < NCORE; i++) assert(!pthread_join(workers[i].pt, NULL));
        assert(!runtime_threads_is_paused() && atomic_load_explicit(&g_pause_state, memory_order_acquire) == 0);
        printf("pass: threads pause overlap stress (rollbacks=%d pauses=%d sig_parks=%llu preempts=%llu)\n",
               rollbacks, full_pauses, (unsigned long long)atomic_load(&g_pause_sig_taken),
               (unsigned long long)atomic_load(&preemptor_runs));
    } else if (mode == 7) {
        /* Deterministic reverse-preempt interleaving: normal preemption SIGUSR2 reads
           g_pause_state == 0 && sig_pause_pending == 0, blocks on G while pause publishes
           under G alongside a higher-priority waiter, and must unlock G + pause_signal_park
           rather than entering core_put/core_take (pthread_cond_wait) inside SIGUSR2. */
        runtime_hle_tsd_off = (uint64_t)g_hle_key * 8u;
        uintptr_t lo = (uintptr_t)&guest_spin_body;
        uintptr_t hi = (uintptr_t)&guest_spin_end_marker;
        if (hi <= lo) hi = lo + 0x1000;
        atomic_store_explicit(&g_guest_pc_lo, lo, memory_order_release);
        atomic_store_explicit(&g_guest_pc_hi, hi, memory_order_release);

        /* Install SIGUSR2 handler via async-preempt initializer before sending the test kick. */
        pthread_mutex_lock(&G);
#ifndef GAME_BOTW
        assert(totk_ap_on());
#else
        assert(async_preempt_on());
#endif
        pthread_mutex_unlock(&G);

        workers[0] = (thr_t){.handle = 0x1601, .cur_core = -1, .mask = 1ull, .core = 0, .prio = 44};
        pthread_cond_init(&workers[0].cv, NULL);
        assert(!pthread_create(&workers[0].pt, NULL, sig_guest_worker_fn, (void *)(intptr_t)0));
        while (!atomic_load_explicit(&worker_ready[0], memory_order_acquire)) usleep(100);
        while (atomic_load_explicit(&worker_loops[0], memory_order_relaxed) < 10) usleep(100);

        /* Fake higher-priority waiter queued on g_core_wait so should_yield(workers[0]) is TRUE. */
        thr_t waiter = {.handle = 0x1602, .cur_core = -1, .mask = 1ull, .core = 0, .prio = 30};
        pthread_mutex_lock(&G);
        waiter.cnext = g_core_wait;
        g_core_wait = &waiter;
        /* Deliver a NORMAL preemption SIGUSR2 (g_pause_state == 0, sig_pause_pending == 0)
           while holding G so the signal handler deterministically stalls at pthread_mutex_lock(&G). */
        __atomic_store_n(&workers[0].preempt, 1, __ATOMIC_RELEASE);
        assert(pthread_kill(workers[0].pt, SIGUSR2) == 0);
        uint64_t stalled = 0;
        for (int tries = 0; tries < 200; tries++) {
            uint64_t a = atomic_load_explicit(&worker_loops[0], memory_order_relaxed);
            usleep(1000);
            uint64_t b = atomic_load_explicit(&worker_loops[0], memory_order_relaxed);
            if (a == b) { stalled = a; break; }
            assert(pthread_kill(workers[0].pt, SIGUSR2) == 0);
        }
        assert(stalled > 0);
        assert(atomic_load_explicit(&workers[0].sig_pause_epoch, memory_order_acquire) == 0);

        /* Now publish pause under G before releasing G: the waiting handler MUST observe
           g_pause_state != 0, unlock G, and enter pause_signal_park (keeping cur_core == 0). */
        uint64_t ep = atomic_fetch_add_explicit(&g_pause_epoch, 1, memory_order_relaxed) + 1;
        atomic_store_explicit(&g_pause_state, 1, memory_order_release);
        pthread_mutex_unlock(&G);

        for (int t = 0; t < 500 && atomic_load_explicit(&workers[0].sig_pause_epoch, memory_order_acquire) != ep; t++) usleep(1000);
        assert(atomic_load_explicit(&workers[0].sig_pause_epoch, memory_order_acquire) == ep);
        assert(workers[0].cur_core == 0);   /* did NOT enter core_put/core_take inside SIGUSR2 */
        assert(atomic_load_explicit(&worker_loops[0], memory_order_relaxed) == stalled);

        /* Clean up fake waiter and resume. */
        pthread_mutex_lock(&G);
        g_core_wait = waiter.cnext;
        atomic_store_explicit(&g_pause_state, 2, memory_order_release);
        pthread_mutex_unlock(&G);
        assert(runtime_threads_is_paused() == 1);

        uint64_t sig_before = atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed);
        runtime_threads_resume();
        assert(runtime_threads_is_paused() == 0);
        for (int t = 0; t < 500 && atomic_load_explicit(&worker_loops[0], memory_order_relaxed) == stalled; t++) usleep(1000);
        assert(atomic_load_explicit(&worker_loops[0], memory_order_relaxed) > stalled);
        for (int t = 0; t < 200 && atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed) <= sig_before; t++) usleep(1000);
        assert(atomic_load_explicit(&g_pause_sig_taken, memory_order_relaxed) > sig_before);

        atomic_store_explicit(&worker_stop, 1, memory_order_release);
        assert(!pthread_join(workers[0].pt, NULL));
        puts("pass: threads pause deterministic reverse-preempt interleaving");
    } else {
        fprintf(stderr, "unknown mode %d\n", mode);
        return 2;
    }
    return 0;
}
