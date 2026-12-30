/* Multi-threaded command recording handle lifecycle, deterministic barrier, and fault-guard
   probe for games/totk's hle_nvn.c + totk_nvn_ext.c (run by tests/test_nvn_recording_race.py
   under -O2, -fsanitize=address,undefined, and -fsanitize=thread).

   Modes (selected by argv[1], default "sync"):
   - "sync": synchronous replay (GAME_BOTW2 default, OOT_QUEUE_ORDER=0) — runs all callback,
     mark-span, wraparound, cross-page PROT_NONE fault-guard, deterministic inline/submit
     barrier, unrelated-reader non-starvation, 6-worker stress, 64-shard lock-independence
     and 8-thread sharded stress, GAME_BOTW2 unused boot-handle lifetime, provenance,
     unended/already-scanned bucket texture-pin, and virtual-pool fast-path tests.
   - "qo":   guest queue ordering (OOT_QUEUE_ORDER=1, OOT_QO_ASYNC=0, OOT_REPLAY_AT_FLUSH=1) —
     runs deterministic barrier test where copy_drop races between copy_acquire_batch and
     qo_submit, followed by deferred replay via nvnQueueFlush / nvnQueueFinish.
   - "qo_async": async guest queue ordering (OOT_QUEUE_ORDER=1, OOT_QO_ASYNC=1, OOT_REPLAY_AT_FLUSH=1) —
     deterministic post-unlock free(it) barrier + 4-thread submit/flush race test.
   - "qo_async_imm": immediate async guest queue ordering (OOT_QUEUE_ORDER=1, OOT_QO_ASYNC=1,
     OOT_REPLAY_AT_FLUSH=0) — deterministic post-unlock free(it) barrier + 4-thread submit race test. */

#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Deterministic two-thread barrier used by NVN_COPY_HOOK_* below (only active when armed). */
typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int armed;
    int arrived;
    int release;
} test_gate;

static void gate_init(test_gate *g) {
    pthread_mutex_init(&g->mu, NULL);
    pthread_cond_init(&g->cv, NULL);
    g->armed = g->arrived = g->release = 0;
}
static void gate_arm(test_gate *g) {
    pthread_mutex_lock(&g->mu);
    g->armed = 1; g->arrived = 0; g->release = 0;
    pthread_mutex_unlock(&g->mu);
}
static void gate_hit_and_wait(test_gate *g) {
    pthread_mutex_lock(&g->mu);
    if (g->armed) {
        g->arrived = 1;
        pthread_cond_broadcast(&g->cv);
        while (!g->release) pthread_cond_wait(&g->cv, &g->mu);
        g->armed = 0;
    }
    pthread_mutex_unlock(&g->mu);
}
static void gate_wait_arrived(test_gate *g) {
    pthread_mutex_lock(&g->mu);
    while (!g->arrived) pthread_cond_wait(&g->cv, &g->mu);
    pthread_mutex_unlock(&g->mu);
}
static void gate_release(test_gate *g) {
    pthread_mutex_lock(&g->mu);
    g->release = 1;
    pthread_cond_broadcast(&g->cv);
    pthread_mutex_unlock(&g->mu);
}

static test_gate g_gate_inline, g_gate_submit, g_gate_qo, g_gate_qo_unlock, g_gate_qo_destroy, g_gate_vpool;
void probe_vpool_point_at_hook(void) { gate_hit_and_wait(&g_gate_vpool); }

#define NVN_COPY_HOOK_AFTER_INLINE_ACQUIRE(h) do { (void)(h); gate_hit_and_wait(&g_gate_inline); } while (0)
#define NVN_COPY_HOOK_BEFORE_SUBMIT_EXEC(h, n) do { (void)(h); (void)(n); gate_hit_and_wait(&g_gate_submit); } while (0)
#define NVN_COPY_HOOK_BEFORE_QO_SUBMIT(h, n) do { (void)(h); (void)(n); gate_hit_and_wait(&g_gate_qo); } while (0)
#define NVN_QO_HOOK_AFTER_SUBMIT_UNLOCK() gate_hit_and_wait(&g_gate_qo_unlock)
#define NVN_QO_HOOK_AFTER_ITEM_DESTROY() gate_hit_and_wait(&g_gate_qo_destroy)

#include NVN_HLE_SOURCE

static int g_fail;
static void check_cond(const char *name, int ok, const char *detail) {
    if (ok) printf("ok %s\n", name);
    else { printf("FAIL %s: %s\n", name, detail ? detail : "failed"); g_fail++; }
}

/* --- Runtime fault guard & mng_exit_notice_hook capture for fault-guard and negative tests --- */
__thread sigjmp_buf *runtime_fault_guard;
static __thread sigjmp_buf *t_die_jb;
static __thread int t_die_caught;
static __thread char t_die_msg[256];

static void probe_exit_notice_hook(const char *msg) {
    if (t_die_jb) {
        t_die_caught = 1;
        snprintf(t_die_msg, sizeof t_die_msg, "%s", msg ? msg : "");
        siglongjmp(*t_die_jb, 1);
    }
}

static void fault_handler(int sig) {
    (void)sig;
    if (runtime_fault_guard) { sigjmp_buf *g = runtime_fault_guard; runtime_fault_guard = NULL; siglongjmp(*g, 1); }
    _exit(128 + sig);
}

static void install_fault_handler(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = fault_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}

/* Override mtl_pool_addressed / mtl_pool_forget_address to record exact addresses registered. */
static _Atomic uint64_t g_hook_addressed_calls, g_hook_forget_calls;
static _Atomic(const void *) g_hook_last_addr_mem;
void mtl_pool_addressed(const void *owner, const void *mem, uint64_t size) {
    (void)owner; (void)size;
    atomic_store_explicit(&g_hook_last_addr_mem, mem, memory_order_release);
    atomic_fetch_add_explicit(&g_hook_addressed_calls, 1, memory_order_relaxed);
}
void mtl_pool_forget_address(const void *owner) {
    (void)owner;
    atomic_fetch_add_explicit(&g_hook_forget_calls, 1, memory_order_relaxed);
}

/* Override mtl_exec to actually read every op_hdr (and ClearTexture's pinned tex->serial /
   BindTextures handles) of the submitted recording so ASan immediately catches any premature
   free(pf) or premature texture-pin free during synchronous or deferred QO replay. */
static _Atomic uint64_t g_exec_ops_read;
static _Atomic uint64_t g_exec_last_clear_serial;
static _Atomic uint64_t g_exec_bind_n;
static _Atomic uint64_t g_exec_bind_h[64];
void mtl_exec(const uint8_t *p) {
    if (!p) return;
    for (unsigned guard = 0; guard < 100000; guard++) {
        op_hdr h;
        memcpy(&h, p, sizeof h);
        atomic_fetch_add_explicit(&g_exec_ops_read, 1, memory_order_relaxed);
        if (h.op == OP_CLEAR_TEX) {
            const p_clear_tex *ct = (const p_clear_tex *)(const void *)(p + 8);
            if (ct->tex) atomic_store_explicit(&g_exec_last_clear_serial, ct->tex->serial, memory_order_release);
        } else if (h.op == OP_BIND_TEX) {
            const p_bind_handles *bh = (const p_bind_handles *)(const void *)(p + 8);
            if (bh->n > 0) {
                uint64_t idx = atomic_fetch_add_explicit(&g_exec_bind_n, 1, memory_order_relaxed);
                if (idx < 64) atomic_store_explicit(&g_exec_bind_h[idx], bh->h[0], memory_order_release);
            }
        }
        if (h.op == OP_END || h.size < 8) break;
        p += h.size;
    }
}

/* --- Test 1: SetControlMemoryCallbackEnabled (disable, exhaust, re-enable, re-init) --- */
typedef struct { uint8_t *ring; size_t size; int calls; } ring_cb_ctx;
static void ring_refill_cb(NVNcommandBuffer *cb, NVNcommandBufferMemoryEvent ev, size_t min_sz, void *data) {
    (void)min_sz;
    if (ev != NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_CONTROL_MEMORY) return;
    ring_cb_ctx *ctx = (ring_cb_ctx *)data;
    ctx->calls++;
    h_nvnCommandBufferAddControlMemory(cb, ctx->ring, ctx->size);
}

static void test_ctl_callback_enabled(void) {
    typedef void (*set_cb_en_fn)(NVNcommandBuffer *, NVNboolean);
    set_cb_en_fn set_ctl_cb_enabled = (set_cb_en_fn)nvn_lookup("nvnCommandBufferSetControlMemoryCallbackEnabled");
    check_cond("SetControlMemoryCallbackEnabled lookup succeeds", set_ctl_cb_enabled != NULL, "missing symbol");
    if (!set_ctl_cb_enabled) return;

    static uint8_t ctl[256], caller_ctl[256], cmds[4096];
    pool_t pool = {.mem = cmds};
    ring_cb_ctx ctx = {.ring = ctl, .size = sizeof ctl, .calls = 0};
    NVNcommandBuffer cb, caller;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferInitialize(&caller, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&caller, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferAddControlMemory(&caller, caller_ctl, sizeof caller_ctl);
    h_nvnCommandBufferSetMemoryCallback(&cb, ring_refill_cb);
    h_nvnCommandBufferSetMemoryCallbackData(&cb, &ctx);

    set_ctl_cb_enabled(&cb, 0);
    NVNcommandHandle h[5];
    for (int i = 0; i < 5; i++) {
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetScissor(&cb, i, i + 1, 10, 20);
        h[i] = h_nvnCommandBufferEndRecording(&cb);
    }
    check_cond("disabled control-memory callback is not invoked", ctx.calls == 0, "callback fired while disabled");
    int h0_live = atomic_load_explicit(&copy_of(h[0])->magic, memory_order_acquire) == COPY_MAGIC;
    check_cond("recordings survive past ctl_size when callback is disabled", h0_live, "h[0] was prematurely retired");
    if (h0_live) {
        h_nvnCommandBufferBeginRecording(&caller);
        h_nvnCommandBufferCallCommands(&caller, 5, h);
        NVNcommandHandle h_caller = h_nvnCommandBufferEndRecording(&caller);
        copy_touch(h_caller, submits_now());
    }

    set_ctl_cb_enabled(&cb, 1);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 99, 99, 10, 20);
    NVNcommandHandle h_after = h_nvnCommandBufferEndRecording(&cb);
    copy_touch(h_after, submits_now());
    check_cond("re-enabled control-memory callback is invoked", ctx.calls == 1, "callback did not fire after re-enable");

    /* Re-initializing a command buffer restores callback-enabled default (ctl_cb_off == 0). */
    set_ctl_cb_enabled(&cb, 0);
    h_nvnCommandBufferFinalize(&cb);
    h_nvnCommandBufferInitialize(&cb, NULL);
    check_cond("Initialize resets ctl_cb_off to enabled default", CB(&cb)->ctl_cb_off == 0, "ctl_cb_off stayed disabled");

    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferAddControlMemory(&caller, caller_ctl, sizeof caller_ctl);
    h_nvnCommandBufferFinalize(&cb);
    h_nvnCommandBufferFinalize(&caller);
}

/* --- Test 2: 8-byte-aligned overlap, page-straddling 16B mark, and unsigned wraparound guards --- */
static void test_mark_span_and_wraparound(void) {
    size_t pg = 4096;
    uint8_t *buf = NULL;
    if (posix_memalign((void **)&buf, pg, pg * 2) != 0 || !buf) {
        check_cond("page-aligned control buffer alloc", 0, "posix_memalign failed");
        return;
    }
    memset(buf, 0, pg * 2);
    static uint8_t cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer a, b;
    h_nvnCommandBufferInitialize(&a, NULL);
    h_nvnCommandBufferInitialize(&b, NULL);
    h_nvnCommandBufferAddCommandMemory(&a, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&b, (NVNmemoryPool *)&pool, 0, sizeof cmds);

    size_t copies0 = g_ncopies;
    uint64_t drop_readd0 = g_copy_drop_readd, drop_tok0 = g_copy_drop_token;
    h_nvnCommandBufferAddControlMemory(&a, buf, 256);
    h_nvnCommandBufferBeginRecording(&a);
    h_nvnCommandBufferSetScissor(&a, 1, 2, 3, 4);
    NVNcommandHandle ha1 = h_nvnCommandBufferEndRecording(&a);
    copy_touch(ha1, submits_now());

    h_nvnCommandBufferAddControlMemory(&b, buf + 8, 256);
    check_cond("8-byte-aligned overlapping AddControlMemory retires prior 16-byte mark",
               g_ncopies == copies0 && g_copy_drop_readd == drop_readd0 + 1,
               "prior copy was not retired by release_copies");

    h_nvnCommandBufferBeginRecording(&b);
    h_nvnCommandBufferSetScissor(&b, 5, 6, 7, 8);
    NVNcommandHandle hb1 = h_nvnCommandBufferEndRecording(&b);
    pin_sweep(submits_now(), 1);
    check_cond("no spurious mark-gone drop after adjacent 8-byte AddControlMemory",
               g_copy_drop_token == drop_tok0,
               "pin_scan saw a clobbered mark");
    copy_touch(hb1, submits_now());
    h_nvnCommandBufferAddControlMemory(&b, buf + 8, 256);

    /* Mark straddling 4 KiB page boundary [buf+4088, buf+4104). */
    drop_readd0 = g_copy_drop_readd;
    drop_tok0 = g_copy_drop_token;
    h_nvnCommandBufferAddControlMemory(&a, buf + pg - 8, 256);
    h_nvnCommandBufferBeginRecording(&a);
    h_nvnCommandBufferSetScissor(&a, 9, 10, 11, 12);
    NVNcommandHandle ha2 = h_nvnCommandBufferEndRecording(&a);
    copy_touch(ha2, submits_now());

    h_nvnCommandBufferAddControlMemory(&b, buf + pg, 256);
    check_cond("page-straddling 16-byte mark retired by next-page AddControlMemory",
               g_ncopies == copies0 && g_copy_drop_readd == drop_readd0 + 1,
               "page-straddling mark was missed by release_copies");
    h_nvnCommandBufferBeginRecording(&b);
    h_nvnCommandBufferSetScissor(&b, 13, 14, 15, 16);
    NVNcommandHandle hb2 = h_nvnCommandBufferEndRecording(&b);
    pin_sweep(submits_now(), 1);
    check_cond("no spurious mark-gone drop after page-straddling AddControlMemory",
               g_copy_drop_token == drop_tok0,
               "pin_scan saw a clobbered page-straddling mark");
    copy_touch(hb2, submits_now());
    h_nvnCommandBufferAddControlMemory(&b, buf + pg, 256);

    /* Unsigned wraparound guards: m + n wrapping from both high and low addresses (must NOT clamp to UINTPTR_MAX
       and scan 2^52 pages under g_copy_mu!), plus ctl_used + 64 near SIZE_MAX. */
    h_nvnCommandBufferAddControlMemory(&a, buf, 256);
    h_nvnCommandBufferBeginRecording(&a);
    h_nvnCommandBufferSetScissor(&a, 15, 16, 17, 18);
    NVNcommandHandle h_keep = h_nvnCommandBufferEndRecording(&a);
    h_nvnCommandBufferAddControlMemory(&a, (void *)(UINTPTR_MAX - 8), 64);
    h_nvnCommandBufferAddControlMemory(&a, buf, (size_t)-16);
    check_cond("wrapping AddControlMemory (m + n overflow) is rejected cleanly without retiring live copies or hanging",
               atomic_load_explicit(&copy_of(h_keep)->magic, memory_order_acquire) == COPY_MAGIC &&
               CB(&a)->ctl_size == 0,
               "wrapping AddControlMemory retired live copy or kept bogus size");
    copy_touch(h_keep, submits_now());
    h_nvnCommandBufferAddControlMemory(&a, buf, 256);
    CB(&a)->ctl_used = SIZE_MAX - 32;
    h_nvnCommandBufferBeginRecording(&a);
    h_nvnCommandBufferSetScissor(&a, 17, 18, 19, 20);
    NVNcommandHandle hw = h_nvnCommandBufferEndRecording(&a);
    check_cond("ctl_used near SIZE_MAX saturates without wraparound or mark corruption",
               CB(&a)->ctl_used == SIZE_MAX && atomic_load_explicit(&copy_of(hw)->magic, memory_order_acquire) == COPY_MAGIC,
               "ctl_used wrapped or copy invalid");
    copy_touch(hw, submits_now());
    h_nvnCommandBufferAddControlMemory(&a, buf, 256);

    h_nvnCommandBufferFinalize(&a);
    h_nvnCommandBufferFinalize(&b);
    free(buf);
}

/* --- Test 3: cross-page copy_token_write into PROT_NONE 2nd page unlocks g_copy_mu & frees copy --- */
static void test_copy_token_write_fault_guard(void) {
    size_t pg = (size_t)getpagesize();
    uint8_t *pages = mmap(NULL, pg * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (pages == MAP_FAILED) {
        check_cond("mmap 2 pages for cross-page fault test", 0, "mmap failed");
        return;
    }
    if (mprotect(pages + pg, pg, PROT_NONE) != 0) {
        munmap(pages, pg * 2);
        check_cond("mprotect 2nd page PROT_NONE", 0, "mprotect failed");
        return;
    }

    static uint8_t cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer cb;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    /* Start 8 bytes before page 2: copy_token_write writes bytes 0..7 on page 1 and faults at byte 8 on page 2! */
    h_nvnCommandBufferAddControlMemory(&cb, pages + pg - 8, 64);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 1, 2, 3, 4);

    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);
    sigjmp_buf outer_guard_sentinel, die_jb;
    runtime_fault_guard = &outer_guard_sentinel;
    t_die_caught = 0;
    t_die_msg[0] = '\0';
    t_die_jb = &die_jb;
    if (!sigsetjmp(die_jb, 1)) {
        (void)h_nvnCommandBufferEndRecording(&cb);
    }
    t_die_jb = NULL;

    int guard_restored = (runtime_fault_guard == &outer_guard_sentinel);
    runtime_fault_guard = NULL;

    int mu_unlocked = (pthread_mutex_trylock(&g_copy_mu) == 0);
    if (mu_unlocked) pthread_mutex_unlock(&g_copy_mu);

    sigset_t cur;
    sigprocmask(SIG_BLOCK, NULL, &cur);
    int sigs_unblocked = !sigismember(&cur, SIGSEGV) && !sigismember(&cur, SIGBUS);

    check_cond("cross-page PROT_NONE copy_token_write reports cleanly via die",
               t_die_caught && strstr(t_die_msg, "not writable") != NULL,
               "fault was not caught cleanly");
    check_cond("copy_token_write fault unlocks g_copy_mu, restores guard, and frees unpublished copy",
               mu_unlocked && guard_restored && sigs_unblocked &&
               g_ncopies == copies0 && atomic_load(&g_copy_bytes) == bytes0,
               "lock leaked, guard clobbered, signals blocked, or copy leaked");

    h_nvnCommandBufferFinalize(&cb);
    munmap(pages, pg * 2);
}

/* --- Test 4: Deterministic barriers for per-copy refcounting (inline & sync submit) --- */
typedef struct {
    NVNcommandBuffer *caller;
    NVNcommandHandle h;
} inline_thr_arg;

static void *inline_thr_fn(void *arg) {
    inline_thr_arg *a = (inline_thr_arg *)arg;
    h_nvnCommandBufferBeginRecording(a->caller);
    h_nvnCommandBufferCallCommands(a->caller, 1, &a->h);
    NVNcommandHandle out = h_nvnCommandBufferEndRecording(a->caller);
    copy_touch(out, submits_now());
    return NULL;
}

typedef struct {
    NVNqueue *q;
    NVNcommandHandle h;
} submit_thr_arg;

static void *submit_thr_fn(void *arg) {
    submit_thr_arg *a = (submit_thr_arg *)arg;
    h_nvnQueueSubmitCommands(a->q, 1, &a->h);
    return NULL;
}

static void test_deterministic_refcount_barriers_sync(void) {
    static uint8_t rec_ctl[256], caller_ctl[256], cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer rec, caller;
    h_nvnCommandBufferInitialize(&rec, NULL);
    h_nvnCommandBufferInitialize(&caller, NULL);
    h_nvnCommandBufferAddCommandMemory(&rec, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&caller, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&rec, rec_ctl, sizeof rec_ctl);
    h_nvnCommandBufferAddControlMemory(&caller, caller_ctl, sizeof caller_ctl);

    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);

    /* 4a: Pause inline_recording right after copy_acquire; drop h via AddControlMemory; resume & verify no UAF. */
    h_nvnCommandBufferBeginRecording(&rec);
    h_nvnCommandBufferSetScissor(&rec, 11, 22, 33, 44);
    NVNcommandHandle h1 = h_nvnCommandBufferEndRecording(&rec);

    gate_arm(&g_gate_inline);
    pthread_t th;
    inline_thr_arg ia = {.caller = &caller, .h = h1};
    if (pthread_create(&th, NULL, inline_thr_fn, &ia) != 0) abort();
    gate_wait_arrived(&g_gate_inline);

    /* Retire h1 while thread is paused right after copy_acquire (refs: 2 -> 1, NOT freed yet). */
    h_nvnCommandBufferAddControlMemory(&rec, rec_ctl, sizeof rec_ctl);
    uint32_t refs_while_held = atomic_load_explicit(&copy_of(h1)->refs, memory_order_acquire);
    int revoked_from_live = 0;
    pthread_mutex_lock(&g_copy_mu);
    revoked_from_live = !live_copy_has((const uint8_t *)(uintptr_t)h1);
    pthread_mutex_unlock(&g_copy_mu);

    gate_release(&g_gate_inline);
    pthread_join(th, NULL);

    /* Clean up caller's recording. */
    h_nvnCommandBufferAddControlMemory(&caller, caller_ctl, sizeof caller_ctl);
    check_cond("inline barrier: concurrent copy_drop revokes lookup while ref keeps copy alive until reader finishes",
               refs_while_held == 1 && revoked_from_live && g_ncopies == copies0 &&
               g_ndetached == 0 && atomic_load(&g_copy_bytes) == bytes0,
               "refcount or reclamation invariant violated");

    /* 4b: Pause synchronous nvnQueueSubmitCommands right before submit_exec; drop h2; resume & verify mtl_exec reads intact ops. */
    h_nvnCommandBufferBeginRecording(&rec);
    h_nvnCommandBufferSetScissor(&rec, 55, 66, 77, 88);
    NVNcommandHandle h2 = h_nvnCommandBufferEndRecording(&rec);

    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');
    uint64_t ops0 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);

    gate_arm(&g_gate_submit);
    submit_thr_arg sa = {.q = &q, .h = h2};
    if (pthread_create(&th, NULL, submit_thr_fn, &sa) != 0) abort();
    gate_wait_arrived(&g_gate_submit);

    h_nvnCommandBufferAddControlMemory(&rec, rec_ctl, sizeof rec_ctl);
    uint32_t sub_refs = atomic_load_explicit(&copy_of(h2)->refs, memory_order_acquire);
    gate_release(&g_gate_submit);
    pthread_join(th, NULL);

    uint64_t ops1 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);
    check_cond("sync submit barrier: concurrent copy_drop keeps copy alive through submit_exec and frees immediately after",
               sub_refs == 1 && ops1 > ops0 && g_ncopies == copies0 &&
               g_ndetached == 0 && atomic_load(&g_copy_bytes) == bytes0,
               "sync submit barrier failed");

    h_nvnCommandBufferFinalize(&rec);
    h_nvnCommandBufferFinalize(&caller);
}

/* --- Test 5: Unrelated active reader MUST NOT starve reclamation of retired copies (P1 closure) --- */
static void test_no_retired_starvation_under_overlapping_readers(void) {
    static uint8_t pinned_ctl[256], caller_ctl[256], churn_ctl[256], cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer pinned_cb, caller_cb, churn_cb;
    h_nvnCommandBufferInitialize(&pinned_cb, NULL);
    h_nvnCommandBufferInitialize(&caller_cb, NULL);
    h_nvnCommandBufferInitialize(&churn_cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&pinned_cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&caller_cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&churn_cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&pinned_cb, pinned_ctl, sizeof pinned_ctl);
    h_nvnCommandBufferAddControlMemory(&caller_cb, caller_ctl, sizeof caller_ctl);
    h_nvnCommandBufferAddControlMemory(&churn_cb, churn_ctl, sizeof churn_ctl);

    h_nvnCommandBufferBeginRecording(&pinned_cb);
    h_nvnCommandBufferSetScissor(&pinned_cb, 1, 1, 10, 10);
    NVNcommandHandle pinned_h = h_nvnCommandBufferEndRecording(&pinned_cb);

    /* Hold an active reader paused on pinned_h. */
    gate_arm(&g_gate_inline);
    pthread_t th;
    inline_thr_arg ia = {.caller = &caller_cb, .h = pinned_h};
    if (pthread_create(&th, NULL, inline_thr_fn, &ia) != 0) abort();
    gate_wait_arrived(&g_gate_inline);

    uint64_t bytes_with_pinned = atomic_load(&g_copy_bytes);
    size_t max_detached_seen = 0;
    uint64_t max_bytes_seen = bytes_with_pinned;

    /* Continuously create and retire 500 unrelated transient recordings while pinned_h is actively read. */
    for (int i = 0; i < 500; i++) {
        h_nvnCommandBufferBeginRecording(&churn_cb);
        h_nvnCommandBufferSetScissor(&churn_cb, i, i, 64, 64);
        NVNcommandHandle hc = h_nvnCommandBufferEndRecording(&churn_cb);
        copy_touch(hc, submits_now());
        h_nvnCommandBufferAddControlMemory(&churn_cb, churn_ctl, sizeof churn_ctl);
        pthread_mutex_lock(&g_copy_mu);
        if (g_ndetached > max_detached_seen) max_detached_seen = g_ndetached;
        pthread_mutex_unlock(&g_copy_mu);
        uint64_t b = atomic_load(&g_copy_bytes);
        if (b > max_bytes_seen) max_bytes_seen = b;
    }

    gate_release(&g_gate_inline);
    pthread_join(th, NULL);

    h_nvnCommandBufferAddControlMemory(&caller_cb, caller_ctl, sizeof caller_ctl);
    h_nvnCommandBufferAddControlMemory(&pinned_cb, pinned_ctl, sizeof pinned_ctl);
    h_nvnCommandBufferFinalize(&pinned_cb);
    h_nvnCommandBufferFinalize(&caller_cb);
    h_nvnCommandBufferFinalize(&churn_cb);

    check_cond("unrelated active reader does not starve retired copy reclamation",
               max_detached_seen == 0 && max_bytes_seen == bytes_with_pinned,
               "detached list grew or unrelated copies were not freed immediately");
}

/* --- Test 6: 6-worker + 1-submit multi-threaded stress + DM_NVN_CMDSTAT + g_freed_token provenance --- */
enum { NWORKERS = 6, WORKER_ITERS = 600, STATIC_PER_WORKER = 8 };
typedef struct {
    int id;
    _Atomic int *stop;
    NVNtexturePool *tp0;
    NVNtexturePool *tp1;
    NVNcommandHandle static_h[STATIC_PER_WORKER];
    uint8_t *static_ctl;
    size_t static_ctl_sz;
    _Atomic int ready;
} worker_arg;

static uint8_t g_stress_cmds[65536];
static pool_t g_stress_pool = {.magic = MAGIC('P', 'O', 'O', 'L'), .mem = g_stress_cmds, .size = sizeof g_stress_cmds};

static void *worker_fn(void *arg) {
    worker_arg *w = (worker_arg *)arg;
    size_t transient_sz = 4096;
    uint8_t *tctl = NULL;
    if (posix_memalign((void **)&tctl, 4096, transient_sz) != 0) abort();
    memset(tctl, 0, transient_sz);

    NVNcommandBuffer static_cb, cb;
    h_nvnCommandBufferInitialize(&static_cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&static_cb, (NVNmemoryPool *)&g_stress_pool, 0, sizeof g_stress_cmds);
    h_nvnCommandBufferAddControlMemory(&static_cb, w->static_ctl, w->static_ctl_sz);
    for (int s = 0; s < STATIC_PER_WORKER; s++) {
        h_nvnCommandBufferBeginRecording(&static_cb);
        h_nvnCommandBufferSetScissor(&static_cb, w->id * 100 + s, s, 64, 64);
        h_nvnCommandBufferBindUniformBuffer(&static_cb, NVN_SHADER_STAGE_VERTEX, 0, 0x10000 + (uint64_t)s * 256, 256);
        w->static_h[s] = h_nvnCommandBufferEndRecording(&static_cb);
    }
    h_nvnCommandBufferFinalize(&static_cb);
    atomic_store_explicit(&w->ready, 1, memory_order_release);

    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&g_stress_pool, 0, sizeof g_stress_cmds);
    h_nvnCommandBufferAddControlMemory(&cb, tctl, transient_sz);

    for (int it = 0; it < WORKER_ITERS; it++) {
        if (it % 16 == 0) h_nvnCommandBufferAddControlMemory(&cb, tctl, transient_sz);
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetTexturePool(&cb, (it & 1) ? w->tp1 : w->tp0);
        h_nvnCommandBufferBindTexture(&cb, NVN_SHADER_STAGE_FRAGMENT, 0, (NVNtextureHandle)(1 + (it & 7)));
        h_nvnCommandBufferSetScissor(&cb, it, w->id, 128, 128);
        NVNcommandHandle sec = h_nvnCommandBufferEndRecording(&cb);

        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferCallCommands(&cb, 1, &w->static_h[it % STATIC_PER_WORKER]);
        h_nvnCommandBufferCopyCommands(&cb, 1, &sec);
        NVNcommandHandle outer = h_nvnCommandBufferEndRecording(&cb);
        copy_touch(outer, submits_now());
    }

    h_nvnCommandBufferAddControlMemory(&cb, tctl, transient_sz);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferCallCommands(&cb, STATIC_PER_WORKER, w->static_h);
    NVNcommandHandle fin_h = h_nvnCommandBufferEndRecording(&cb);
    copy_touch(fin_h, submits_now());
    h_nvnCommandBufferAddControlMemory(&cb, tctl, transient_sz);
    h_nvnCommandBufferFinalize(&cb);
    free(tctl);
    return NULL;
}

typedef struct { worker_arg *workers; _Atomic int *stop; } submit_arg;
static void *submit_fn(void *arg) {
    submit_arg *sa = (submit_arg *)arg;
    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');
    while (!atomic_load_explicit(sa->stop, memory_order_acquire)) {
        NVNcommandHandle batch[NWORKERS];
        int nb = 0;
        for (int i = 0; i < NWORKERS; i++)
            if (atomic_load_explicit(&sa->workers[i].ready, memory_order_acquire))
                batch[nb++] = sa->workers[i].static_h[0];
        if (nb > 0) h_nvnQueueSubmitCommands(&q, nb, batch);
    }
    return NULL;
}

static void test_multithread_stress_and_provenance(void) {
    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);
    uint64_t drop_tok0 = g_copy_drop_token;

    NVNtexturePool tp0, tp1;
    h_nvnTexturePoolInitialize(&tp0, (NVNmemoryPool *)&g_stress_pool, 0, 1024);
    h_nvnTexturePoolInitialize(&tp1, (NVNmemoryPool *)&g_stress_pool, 0, 1024);

    worker_arg wa[NWORKERS];
    memset(wa, 0, sizeof wa);
    _Atomic int stop = 0;
    for (int i = 0; i < NWORKERS; i++) {
        wa[i].id = i; wa[i].stop = &stop; wa[i].tp0 = &tp0; wa[i].tp1 = &tp1; wa[i].static_ctl_sz = 4096;
        if (posix_memalign((void **)&wa[i].static_ctl, 4096, wa[i].static_ctl_sz) != 0) abort();
        memset(wa[i].static_ctl, 0, wa[i].static_ctl_sz);
    }

    pthread_t submit_thr, worker_thr[NWORKERS];
    submit_arg sa = {.workers = wa, .stop = &stop};
    if (pthread_create(&submit_thr, NULL, submit_fn, &sa) != 0) abort();
    for (int i = 0; i < NWORKERS; i++)
        if (pthread_create(&worker_thr[i], NULL, worker_fn, &wa[i]) != 0) abort();
    for (int i = 0; i < NWORKERS; i++) pthread_join(worker_thr[i], NULL);
    atomic_store_explicit(&stop, 1, memory_order_release);
    pthread_join(submit_thr, NULL);

    int all_static_live = 1;
    for (int i = 0; i < NWORKERS; i++)
        for (int s = 0; s < STATIC_PER_WORKER; s++)
            if (atomic_load_explicit(&copy_of(wa[i].static_h[s])->magic, memory_order_acquire) != COPY_MAGIC)
                all_static_live = 0;
    check_cond("all static handles remain live after 6-thread stress + pin_scan", all_static_live, "static handle dropped");
    check_cond("zero spurious mark-gone drops during 6-thread stress", g_copy_drop_token == drop_tok0, "spurious mark-gone drop");

    NVNcommandBuffer cleanup;
    h_nvnCommandBufferInitialize(&cleanup, NULL);
    for (int i = 0; i < NWORKERS; i++) {
        h_nvnCommandBufferAddControlMemory(&cleanup, wa[i].static_ctl, wa[i].static_ctl_sz);
        free(wa[i].static_ctl);
    }
    h_nvnCommandBufferFinalize(&cleanup);
    pthread_mutex_lock(&g_copy_mu);
    size_t left = g_ncopies, ndet = g_ndetached, live_n = live_copy_count();
    pthread_mutex_unlock(&g_copy_mu);
    check_cond("zero copy leak and live index consistent after 6-thread stress",
               left == copies0 && live_n == copies0 && ndet == 0 && atomic_load(&g_copy_bytes) == bytes0,
               "leaked copies or inconsistent live index");

    /* Dedicated g_freed_token provenance check. */
    static uint8_t ctl_tok[256], ctl_churn[256], cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer cb;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&cb, ctl_tok, sizeof ctl_tok);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 1, 2, 3, 4);
    NVNcommandHandle h_tok = h_nvnCommandBufferEndRecording(&cb);
    memset(ctl_tok, 0x5a, 16);
    pin_sweep(submits_now(), 1);
    for (int i = 0; i < 64; i++) {
        h_nvnCommandBufferAddControlMemory(&cb, ctl_churn, sizeof ctl_churn);
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetScissor(&cb, i, i, 2, 2);
        NVNcommandHandle h_ch = h_nvnCommandBufferEndRecording(&cb);
        copy_touch(h_ch, submits_now());
    }
    h_nvnCommandBufferAddControlMemory(&cb, ctl_churn, sizeof ctl_churn);
    int found = 0;
    pthread_mutex_lock(&g_copy_mu);
    for (unsigned i = 0; i < FREED_TOKEN_RING && i < g_nfreed_token; i++)
        if (g_freed_token[i].h == (uintptr_t)h_tok && g_freed_token[i].by_token == 1) { found = 1; break; }
    pthread_mutex_unlock(&g_copy_mu);
    check_cond("g_freed_token retains by_token provenance across AddControlMemory churn", found, "evicted");
    check_cond("FREED_RING on macOS holds >= 131072 entries", FREED_RING >= 131072, "FREED_RING too small");
    h_nvnCommandBufferFinalize(&cb);
}

/* --- Test 7 (QO mode): copy_drop racing between copy_acquire_batch and qo_submit + flush/drain --- */
static void test_qo_mode_barrier_and_flush(void) {
    setenv("OOT_QUEUE_ORDER", "1", 1);
    setenv("OOT_QO_ASYNC", "0", 1);
    setenv("OOT_REPLAY_AT_FLUSH", "1", 1);
    setenv("TOTK_ASYNC_REPLAY", "0", 1);
    check_cond("QO mode enabled for QO barrier test", qo_on() == 1 && async_replay() == 0, "qo_on != 1 or async_replay != 0");

    static uint8_t rec_ctl[256], cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer rec;
    h_nvnCommandBufferInitialize(&rec, NULL);
    h_nvnCommandBufferAddCommandMemory(&rec, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&rec, rec_ctl, sizeof rec_ctl);

    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);

    h_nvnCommandBufferBeginRecording(&rec);
    h_nvnCommandBufferSetScissor(&rec, 101, 202, 303, 404);
    NVNcommandHandle h = h_nvnCommandBufferEndRecording(&rec);

    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');
    uint64_t ops0 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);

    /* Pause right BEFORE qo_submit (after copy_acquire_batch & resolve_deferred). */
    gate_arm(&g_gate_qo);
    pthread_t th;
    submit_thr_arg sa = {.q = &q, .h = h};
    if (pthread_create(&th, NULL, submit_thr_fn, &sa) != 0) abort();
    gate_wait_arrived(&g_gate_qo);

    /* Concurrently retire h BEFORE qo_submit has even incremented g_qo_seq! */
    h_nvnCommandBufferAddControlMemory(&rec, rec_ctl, sizeof rec_ctl);
    gate_release(&g_gate_qo);
    pthread_join(th, NULL);

    /* Still deferred until nvnQueueFlush: copy MUST still be alive & readable (zero UAF under ASan)! */
    uint32_t body_while_deferred = copy_of(h)->body_bytes;
    pthread_mutex_lock(&g_copy_mu);
    size_t detached_before_flush = g_ndetached;
    pthread_mutex_unlock(&g_copy_mu);

    /* Explicit flush + finish replays the deferred item and releases its ref per-item cleanly. */
    h_nvnQueueFlush(&q);
    h_nvnQueueFinish(&q);
    uint64_t ops1 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);

    pthread_mutex_lock(&g_copy_mu);
    size_t detached_after_flush = g_ndetached;
    size_t copies_after = g_ncopies;
    pthread_mutex_unlock(&g_copy_mu);

    check_cond("QO barrier: copy dropped before qo_submit survives until flush/replay and frees cleanly after",
               body_while_deferred > 0 && detached_before_flush == 1 && ops1 > ops0 &&
               detached_after_flush == 0 && copies_after == copies0 && atomic_load(&g_copy_bytes) == bytes0,
               "QO barrier lifetime or reclamation failed");

    h_nvnCommandBufferFinalize(&rec);

    /* --- Test 7b (P0): Cross-queue ClearTexture pin lifetime across >=3 PIN_SWEEP_SUBMITS windows with negative-control pin --- */
    {
        static uint8_t ctl_a[256], ctl_b[256], ctl_ctrl[256], cmds_ab[4096], tex_backing[4096];
        pool_t pool_ab = {.mem = cmds_ab};
        NVNmemoryPool tex_mp;
        NVNmemoryPoolBuilder mpb;
        memset(&mpb, 0, sizeof mpb);
        h_nvnMemoryPoolBuilderSetDefaults(&mpb);
        h_nvnMemoryPoolBuilderSetStorage(&mpb, tex_backing, sizeof tex_backing);
        h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
        h_nvnMemoryPoolInitialize(&tex_mp, &mpb);

        NVNtexture tex, tex_ctrl;
        NVNtextureBuilder tb;
        memset(&tex, 0, sizeof tex);
        memset(&tex_ctrl, 0, sizeof tex_ctrl);
        memset(&tb, 0, sizeof tb);
        h_nvnTextureBuilderSetDefaults(&tb);
        h_nvnTextureBuilderSetStorage(&tb, &tex_mp, 0);
        h_nvnTextureInitialize(&tex, &tb);
        h_nvnTextureInitialize(&tex_ctrl, &tb);
        uint64_t expected_serial = ((const tex_t *)&tex)->serial;
        uint64_t ctrl_serial = ((const tex_t *)&tex_ctrl)->serial;

        NVNcommandBuffer cb_a, cb_b, cb_ctrl;
        h_nvnCommandBufferInitialize(&cb_a, NULL);
        h_nvnCommandBufferInitialize(&cb_b, NULL);
        h_nvnCommandBufferInitialize(&cb_ctrl, NULL);
        h_nvnCommandBufferAddCommandMemory(&cb_a, (NVNmemoryPool *)&pool_ab, 0, sizeof cmds_ab);
        h_nvnCommandBufferAddCommandMemory(&cb_b, (NVNmemoryPool *)&pool_ab, 0, sizeof cmds_ab);
        h_nvnCommandBufferAddCommandMemory(&cb_ctrl, (NVNmemoryPool *)&pool_ab, 0, sizeof cmds_ab);
        h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);
        h_nvnCommandBufferAddControlMemory(&cb_b, ctl_b, sizeof ctl_b);
        h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);

        NVNcopyRegion reg = {0, 0, 0, 16, 16, 1};
        float rgba[4] = {1.0f, 0.5f, 0.25f, 1.0f};
        h_nvnCommandBufferBeginRecording(&cb_a);
        h_nvnCommandBufferClearTexture(&cb_a, &tex, NULL, &reg, rgba, 0xf);
        NVNcommandHandle h_a = h_nvnCommandBufferEndRecording(&cb_a);
        h_nvnTextureFinalize(&tex);

        /* Same-age negative-control pin: recorded, touched, and immediately retired without any live submission. */
        h_nvnCommandBufferBeginRecording(&cb_ctrl);
        h_nvnCommandBufferClearTexture(&cb_ctrl, &tex_ctrl, NULL, &reg, rgba, 0xf);
        NVNcommandHandle h_ctrl = h_nvnCommandBufferEndRecording(&cb_ctrl);
        copy_touch(h_ctrl, submits_now());
        h_nvnTextureFinalize(&tex_ctrl);
        h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);

        NVNqueue qa, qb;
        memset(&qa, 0, sizeof qa);
        memset(&qb, 0, sizeof qb);
        ((queue_t *)&qa)->magic = MAGIC('Q', 'U', 'E', 'U');
        ((queue_t *)&qb)->magic = MAGIC('Q', 'U', 'E', 'U');

        /* Queue A submits ClearTexture recording WITHOUT flushing; AddControlMemory detaches h_a from g_cbk! */
        h_nvnQueueSubmitCommands(&qa, 1, &h_a);
        h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);

        /* Queue B submits & flushes >= 3 * PIN_SWEEP_SUBMITS + 150 times (1,950 submits -> >=3 sweep decisions
           crossing grace + 2-window free threshold!). */
        h_nvnCommandBufferBeginRecording(&cb_b);
        h_nvnCommandBufferSetScissor(&cb_b, 1, 2, 3, 4);
        NVNcommandHandle h_b = h_nvnCommandBufferEndRecording(&cb_b);
        for (int i = 0; i < PIN_SWEEP_SUBMITS * 3 + 150; i++) {
            h_nvnQueueSubmitCommands(&qb, 1, &h_b);
            h_nvnQueueFlush(&qb);
        }
        h_nvnQueueFinish(&qb);

        int ctrl_freed_before_qa_flush = !dm_nvn_pin_has_serial(ctrl_serial);
        int pin_alive_before_qa_flush = dm_nvn_pin_has_serial(expected_serial);
        atomic_store_explicit(&g_exec_last_clear_serial, 0, memory_order_release);

        /* Now Queue A flushes: mtl_exec dereferences ct->tex->serial (ASan catches any UAF immediately!). */
        h_nvnQueueFlush(&qa);
        h_nvnQueueFinish(&qa);
        uint64_t observed_serial = atomic_load_explicit(&g_exec_last_clear_serial, memory_order_acquire);

        /* Clean up Queue B recording, then run 2 sweep windows past grace to verify the pin IS reclaimed once A completes. */
        h_nvnCommandBufferAddControlMemory(&cb_b, ctl_b, sizeof ctl_b);
        uint64_t far_now = submits_now() + PIN_SWEEP_SUBMITS * 2 + 10;
        pin_sweep(far_now, 1);
        pin_sweep(far_now + PIN_SWEEP_SUBMITS, 1);
        int pin_reclaimed_after = !dm_nvn_pin_has_serial(expected_serial);

        pthread_mutex_lock(&g_copy_mu);
        size_t det_after = g_ndetached;
        pthread_mutex_unlock(&g_copy_mu);

        check_cond("QO dual-queue ClearTexture pin survives >=3 sweep windows (negative-control pin freed) while detached in unflushed Queue A and reclaims after flush",
                   expected_serial != 0 && ctrl_serial != 0 && ctrl_freed_before_qa_flush &&
                   pin_alive_before_qa_flush && observed_serial == expected_serial &&
                   pin_reclaimed_after && det_after == 0 && atomic_load(&g_copy_bytes) == bytes0,
                   "negative control not freed, ClearTexture pin freed prematurely, or leaked after Queue A flush");

        h_nvnCommandBufferFinalize(&cb_a);
        h_nvnCommandBufferFinalize(&cb_b);
        h_nvnCommandBufferFinalize(&cb_ctrl);
        h_nvnMemoryPoolFinalize(&tex_mp);
    }

    /* --- Test 7c (P1): Unflushed Queue A MUST NOT block per-item Queue B ref reclamation --- */
    {
        static uint8_t ctl_a[256], ctl_b[256], cmds_ab[4096];
        pool_t pool_ab = {.mem = cmds_ab};
        NVNcommandBuffer cb_a, cb_b;
        h_nvnCommandBufferInitialize(&cb_a, NULL);
        h_nvnCommandBufferInitialize(&cb_b, NULL);
        h_nvnCommandBufferAddCommandMemory(&cb_a, (NVNmemoryPool *)&pool_ab, 0, sizeof cmds_ab);
        h_nvnCommandBufferAddCommandMemory(&cb_b, (NVNmemoryPool *)&pool_ab, 0, sizeof cmds_ab);
        h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);
        h_nvnCommandBufferAddControlMemory(&cb_b, ctl_b, sizeof ctl_b);

        NVNqueue qa, qb;
        memset(&qa, 0, sizeof qa);
        memset(&qb, 0, sizeof qb);
        ((queue_t *)&qa)->magic = MAGIC('Q', 'U', 'E', 'U');
        ((queue_t *)&qb)->magic = MAGIC('Q', 'U', 'E', 'U');

        /* Queue A submits 1 item and stays UNFLUSHED; detach its copy so it sits in g_detached_live (count=1). */
        h_nvnCommandBufferBeginRecording(&cb_a);
        h_nvnCommandBufferSetScissor(&cb_a, 7, 8, 9, 10);
        NVNcommandHandle h_a = h_nvnCommandBufferEndRecording(&cb_a);
        h_nvnQueueSubmitCommands(&qa, 1, &h_a);
        h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);
        uint64_t bytes_with_a = atomic_load(&g_copy_bytes);

        size_t max_det_after_b = 0;
        uint64_t max_bytes_after_b = bytes_with_a;
        for (int i = 0; i < 200; i++) {
            h_nvnCommandBufferBeginRecording(&cb_b);
            h_nvnCommandBufferSetScissor(&cb_b, i, i + 1, 32, 32);
            NVNcommandHandle h_b = h_nvnCommandBufferEndRecording(&cb_b);
            h_nvnQueueSubmitCommands(&qb, 1, &h_b);
            /* Detach h_b BEFORE flushing Queue B so h_b enters g_detached_live, then flush Queue B. */
            h_nvnCommandBufferAddControlMemory(&cb_b, ctl_b, sizeof ctl_b);
            h_nvnQueueFlush(&qb);
            pthread_mutex_lock(&g_copy_mu);
            size_t d = g_ndetached;
            pthread_mutex_unlock(&g_copy_mu);
            if (d > max_det_after_b) max_det_after_b = d;
            uint64_t cur_b = atomic_load(&g_copy_bytes);
            if (cur_b > max_bytes_after_b) max_bytes_after_b = cur_b;
        }
        h_nvnQueueFinish(&qb);

        /* Flush Queue A at the end and verify full reclamation. */
        h_nvnQueueFlush(&qa);
        h_nvnQueueFinish(&qa);
        pthread_mutex_lock(&g_copy_mu);
        size_t det_end = g_ndetached;
        pthread_mutex_unlock(&g_copy_mu);

        check_cond("QO dual-queue: unflushed Queue A does not block Queue B per-item copy reclamation over 200 flushes",
                   max_det_after_b == 1 && max_bytes_after_b == bytes_with_a &&
                   det_end == 0 && atomic_load(&g_copy_bytes) == bytes0,
                   "Queue B copies accumulated while Queue A remained unflushed");

        h_nvnCommandBufferFinalize(&cb_a);
        h_nvnCommandBufferFinalize(&cb_b);
    }

    /* --- Test 7d (P1): Deferred-bind snapshot across back-to-back submits of the same handle before flush --- */
    {
        typedef void (*bind_def_fn)(NVNcommandBuffer *, NVNshaderStage, int, int, const NVNtextureHandle *);
        bind_def_fn bind_tex_def = (bind_def_fn)nvn_lookup("nvnCommandBufferBindTexturesDeferred");
        check_cond("BindTexturesDeferred lookup succeeds for QO snapshot test", bind_tex_def != NULL, "missing symbol");
        if (bind_tex_def) {
            static uint8_t ctl_d[256], cmds_d[4096];
            pool_t pool_d = {.mem = cmds_d};
            NVNcommandBuffer cb_d;
            h_nvnCommandBufferInitialize(&cb_d, NULL);
            h_nvnCommandBufferAddCommandMemory(&cb_d, (NVNmemoryPool *)&pool_d, 0, sizeof cmds_d);
            h_nvnCommandBufferAddControlMemory(&cb_d, ctl_d, sizeof ctl_d);

            NVNtextureHandle slot = 0x11110001ull;
            h_nvnCommandBufferBeginRecording(&cb_d);
            bind_tex_def(&cb_d, NVN_SHADER_STAGE_FRAGMENT, 0, 1, &slot);
            NVNcommandHandle hd = h_nvnCommandBufferEndRecording(&cb_d);

            NVNqueue qd;
            memset(&qd, 0, sizeof qd);
            ((queue_t *)&qd)->magic = MAGIC('Q', 'U', 'E', 'U');
            atomic_store_explicit(&g_exec_bind_n, 0, memory_order_release);
            atomic_store_explicit(&g_exec_bind_h[0], 0, memory_order_release);
            atomic_store_explicit(&g_exec_bind_h[1], 0, memory_order_release);

            slot = 0xAAAA0001ull;
            h_nvnQueueSubmitCommands(&qd, 1, &hd);
            slot = 0xBBBB0002ull;
            h_nvnQueueSubmitCommands(&qd, 1, &hd);
            slot = 0xCCCC0003ull;   /* mutated again after both submits, before flush */

            h_nvnQueueFlush(&qd);
            h_nvnQueueFinish(&qd);

            uint64_t nb = atomic_load_explicit(&g_exec_bind_n, memory_order_acquire);
            uint64_t h0 = atomic_load_explicit(&g_exec_bind_h[0], memory_order_acquire);
            uint64_t h1 = atomic_load_explicit(&g_exec_bind_h[1], memory_order_acquire);

            /* Verify the shared live copy hd itself was never mutated in place. */
            const uint8_t *orig_op = (const uint8_t *)(uintptr_t)hd + 8;   /* skip OP_BEGIN (8B) */
            const p_bind_handles *orig_bh = (const p_bind_handles *)(const void *)(orig_op + 8);
            uint64_t orig_h0 = orig_bh->h[0];

            h_nvnCommandBufferAddControlMemory(&cb_d, ctl_d, sizeof ctl_d);
            h_nvnCommandBufferFinalize(&cb_d);

            pthread_mutex_lock(&g_copy_mu);
            size_t det_end = g_ndetached;
            pthread_mutex_unlock(&g_copy_mu);

            check_cond("QO deferred-bind snapshot: back-to-back submits of same handle preserve distinct X and Y bindings without mutating shared copy",
                       nb == 2 && h0 == 0xAAAA0001ull && h1 == 0xBBBB0002ull && orig_h0 == 0x11110001ull &&
                       det_end == 0 && atomic_load(&g_copy_bytes) == bytes0,
                       "deferred bind snapshot clobbered earlier submit or leaked clone");
        }
    }
}

/* --- Test 7e (P0): Unended recorder (BeginRecording..EndRecording) texture pin protection --- */
typedef struct {
    NVNcommandBuffer *cb;
    const NVNtexture *tex;
    NVNcommandHandle copy_src;   /* non-zero: CopyCommands case; zero: direct ClearTexture case */
    test_gate *paused_gate;
    NVNcommandHandle out_h;
} unended_rec_arg;

static void *unended_rec_thr_fn(void *arg) {
    unended_rec_arg *a = (unended_rec_arg *)arg;
    h_nvnCommandBufferBeginRecording(a->cb);
    if (a->copy_src) {
        h_nvnCommandBufferCopyCommands(a->cb, 1, &a->copy_src);
    } else {
        NVNcopyRegion reg = {0, 0, 0, 16, 16, 1};
        float rgba[4] = {0.25f, 0.5f, 0.75f, 1.0f};
        h_nvnCommandBufferClearTexture(a->cb, a->tex, NULL, &reg, rgba, 0xf);
    }
    /* Pause BEFORE EndRecording while Thread B drives >= 3 * PIN_SWEEP_SUBMITS submits! */
    gate_hit_and_wait(a->paused_gate);
    a->out_h = h_nvnCommandBufferEndRecording(a->cb);
    return NULL;
}

static void test_unended_recorder_pin_protection(void) {
    static uint8_t ctl_a[256], ctl_b[256], ctl_src[256], ctl_ctrl[256], cmds[4096], tex_backing[4096];
    pool_t pool = {.mem = cmds};
    NVNmemoryPool tex_mp;
    NVNmemoryPoolBuilder mpb;
    memset(&mpb, 0, sizeof mpb);
    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, tex_backing, sizeof tex_backing);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
    h_nvnMemoryPoolInitialize(&tex_mp, &mpb);

    NVNcommandBuffer cb_a, cb_b, cb_src, cb_ctrl;
    h_nvnCommandBufferInitialize(&cb_a, NULL);
    h_nvnCommandBufferInitialize(&cb_b, NULL);
    h_nvnCommandBufferInitialize(&cb_src, NULL);
    h_nvnCommandBufferInitialize(&cb_ctrl, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb_a, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_b, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_src, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_ctrl, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);
    h_nvnCommandBufferAddControlMemory(&cb_b, ctl_b, sizeof ctl_b);
    h_nvnCommandBufferAddControlMemory(&cb_src, ctl_src, sizeof ctl_src);
    h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);

    h_nvnCommandBufferBeginRecording(&cb_b);
    h_nvnCommandBufferSetScissor(&cb_b, 1, 2, 3, 4);
    NVNcommandHandle h_b = h_nvnCommandBufferEndRecording(&cb_b);

    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');
    NVNcopyRegion reg = {0, 0, 0, 16, 16, 1};
    float rgba[4] = {1.0f, 0.25f, 0.5f, 1.0f};

    /* Case A: Thread A records ClearTexture into unended cb_a and pauses before EndRecording. */
    {
        NVNtexture tex_a, tex_ctrl;
        NVNtextureBuilder tb;
        memset(&tex_a, 0, sizeof tex_a);
        memset(&tex_ctrl, 0, sizeof tex_ctrl);
        memset(&tb, 0, sizeof tb);
        h_nvnTextureBuilderSetDefaults(&tb);
        h_nvnTextureBuilderSetStorage(&tb, &tex_mp, 0);
        h_nvnTextureInitialize(&tex_a, &tb);
        h_nvnTextureInitialize(&tex_ctrl, &tb);
        uint64_t serial_a = ((const tex_t *)&tex_a)->serial;
        uint64_t serial_ctrl = ((const tex_t *)&tex_ctrl)->serial;

        /* Same-age unreferenced negative-control pin. */
        h_nvnCommandBufferBeginRecording(&cb_ctrl);
        h_nvnCommandBufferClearTexture(&cb_ctrl, &tex_ctrl, NULL, &reg, rgba, 0xf);
        NVNcommandHandle h_ctrl = h_nvnCommandBufferEndRecording(&cb_ctrl);
        copy_touch(h_ctrl, submits_now());
        h_nvnTextureFinalize(&tex_ctrl);
        h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);

        test_gate gate;
        gate_init(&gate);
        gate_arm(&gate);
        unended_rec_arg ra = {.cb = &cb_a, .tex = &tex_a, .copy_src = 0, .paused_gate = &gate, .out_h = 0};
        pthread_t thr;
        if (pthread_create(&thr, NULL, unended_rec_thr_fn, &ra) != 0) abort();
        gate_wait_arrived(&gate);
        h_nvnTextureFinalize(&tex_a);

        /* Thread B drives >= 3 * PIN_SWEEP_SUBMITS + 150 submits (crossing >= 3 sweep decisions past grace). */
        for (int i = 0; i < PIN_SWEEP_SUBMITS * 3 + 150; i++)
            h_nvnQueueSubmitCommands(&q, 1, &h_b);

        int ctrl_freed = !dm_nvn_pin_has_serial(serial_ctrl);
        int a_alive = dm_nvn_pin_has_serial(serial_a);

        gate_release(&gate);
        pthread_join(thr, NULL);

        atomic_store_explicit(&g_exec_last_clear_serial, 0, memory_order_release);
        h_nvnQueueSubmitCommands(&q, 1, &ra.out_h);
        uint64_t got_serial = atomic_load_explicit(&g_exec_last_clear_serial, memory_order_acquire);

        /* Retire cb_a: EndRecording marked serial_a in the current sweep window, so it survives that window +
           1 unreferenced window and is reclaimed on the 2nd unreferenced window (3 pin_sweep calls total). */
        h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);
        uint64_t far_now = submits_now() + PIN_SWEEP_SUBMITS * 2 + 10;
        pin_sweep(far_now, 1);
        pin_sweep(far_now + PIN_SWEEP_SUBMITS, 1);
        int a_marked_on_end = dm_nvn_pin_has_serial(serial_a);
        pin_sweep(far_now + PIN_SWEEP_SUBMITS * 2, 1);
        int a_reclaimed = !dm_nvn_pin_has_serial(serial_a);

        check_cond("unended recorder (direct ClearTexture): pin survives >=3 sweeps (control pin freed), replays valid serial, and reclaims after retire",
                   serial_a != 0 && serial_ctrl != 0 && ctrl_freed && a_alive &&
                   got_serial == serial_a && a_marked_on_end && a_reclaimed &&
                   atomic_load_explicit(&g_rec_pins_n, memory_order_relaxed) == 0,
                   "unended direct ClearTexture pin failed");
    }

    /* Case B: Thread A runs CopyCommands of a ClearTexture recording, pauses before EndRecording,
       and source AddControlMemory frees the source recording completely while >=3 sweeps run. */
    {
        NVNtexture tex_b, tex_ctrl2;
        NVNtextureBuilder tb;
        memset(&tex_b, 0, sizeof tex_b);
        memset(&tex_ctrl2, 0, sizeof tex_ctrl2);
        memset(&tb, 0, sizeof tb);
        h_nvnTextureBuilderSetDefaults(&tb);
        h_nvnTextureBuilderSetStorage(&tb, &tex_mp, 0);
        h_nvnTextureInitialize(&tex_b, &tb);
        h_nvnTextureInitialize(&tex_ctrl2, &tb);
        uint64_t serial_b = ((const tex_t *)&tex_b)->serial;
        uint64_t serial_ctrl2 = ((const tex_t *)&tex_ctrl2)->serial;

        h_nvnCommandBufferBeginRecording(&cb_src);
        h_nvnCommandBufferClearTexture(&cb_src, &tex_b, NULL, &reg, rgba, 0xf);
        NVNcommandHandle h_src = h_nvnCommandBufferEndRecording(&cb_src);
        h_nvnTextureFinalize(&tex_b);

        h_nvnCommandBufferBeginRecording(&cb_ctrl);
        h_nvnCommandBufferClearTexture(&cb_ctrl, &tex_ctrl2, NULL, &reg, rgba, 0xf);
        NVNcommandHandle h_ctrl2 = h_nvnCommandBufferEndRecording(&cb_ctrl);
        copy_touch(h_ctrl2, submits_now());
        h_nvnTextureFinalize(&tex_ctrl2);
        h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);

        test_gate gate;
        gate_init(&gate);
        gate_arm(&gate);
        unended_rec_arg ra = {.cb = &cb_a, .tex = NULL, .copy_src = h_src, .paused_gate = &gate, .out_h = 0};
        pthread_t thr;
        if (pthread_create(&thr, NULL, unended_rec_thr_fn, &ra) != 0) abort();
        gate_wait_arrived(&gate);

        /* Completely free the source recording so ONLY unended cb_a references serial_b! */
        h_nvnCommandBufferAddControlMemory(&cb_src, ctl_src, sizeof ctl_src);

        for (int i = 0; i < PIN_SWEEP_SUBMITS * 3 + 150; i++)
            h_nvnQueueSubmitCommands(&q, 1, &h_b);

        int ctrl2_freed = !dm_nvn_pin_has_serial(serial_ctrl2);
        int b_alive = dm_nvn_pin_has_serial(serial_b);

        gate_release(&gate);
        pthread_join(thr, NULL);

        atomic_store_explicit(&g_exec_last_clear_serial, 0, memory_order_release);
        h_nvnQueueSubmitCommands(&q, 1, &ra.out_h);
        uint64_t got_serial = atomic_load_explicit(&g_exec_last_clear_serial, memory_order_acquire);

        h_nvnCommandBufferAddControlMemory(&cb_a, ctl_a, sizeof ctl_a);
        uint64_t far_now = submits_now() + PIN_SWEEP_SUBMITS * 2 + 10;
        pin_sweep(far_now, 1);
        pin_sweep(far_now + PIN_SWEEP_SUBMITS, 1);
        int b_marked_on_end = dm_nvn_pin_has_serial(serial_b);
        pin_sweep(far_now + PIN_SWEEP_SUBMITS * 2, 1);
        int b_reclaimed = !dm_nvn_pin_has_serial(serial_b);

        check_cond("unended recorder (CopyCommands + source freed): inlined pin survives >=3 sweeps (control pin freed), replays valid serial, and reclaims after retire",
                   serial_b != 0 && serial_ctrl2 != 0 && ctrl2_freed && b_alive &&
                   got_serial == serial_b && b_marked_on_end && b_reclaimed &&
                   atomic_load_explicit(&g_rec_pins_n, memory_order_relaxed) == 0,
                   "unended CopyCommands pin failed");
    }

    h_nvnCommandBufferAddControlMemory(&cb_b, ctl_b, sizeof ctl_b);
    h_nvnCommandBufferFinalize(&cb_a);
    h_nvnCommandBufferFinalize(&cb_b);
    h_nvnCommandBufferFinalize(&cb_src);
    h_nvnCommandBufferFinalize(&cb_ctrl);
    h_nvnMemoryPoolFinalize(&tex_mp);
}

/* --- Test 7f (P2): Concurrent present (dump_frame) + diagnostic g_frame / g_frame_pub reads under TSan --- */
typedef struct {
    _Atomic int *stop;
    NVNtexturePool *tp0;
    NVNtexturePool *tp1;
} diag_reader_arg;

static void *diag_reader_thr_fn(void *arg) {
    diag_reader_arg *a = (diag_reader_arg *)arg;
    static uint8_t cmds[4096];
    uint8_t ctl[256];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer cb;
    prog_t prog;
    memset(&prog, 0, sizeof prog);
    prog.magic = MAGIC('P', 'R', 'O', 'G');
    prog.serial = 42;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    for (int i = 0; i < 64 && !atomic_load_explicit(a->stop, memory_order_acquire); i++) {
        h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetTexturePool(&cb, (i & 1) ? a->tp1 : a->tp0);
        h_nvnCommandBufferBindProgram(&cb, (const NVNprogram *)&prog, 1);
        NVNcommandHandle dh = h_nvnCommandBufferEndRecording(&cb);
        copy_touch(dh, submits_now());
        (void)dm_nvn_frame_count();
    }
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferFinalize(&cb);
    return NULL;
}

static void test_concurrent_present_diag_frame_reads(void) {
    /* Enable TOTK_BIND_TRACE, TOTK_BINDPROG_LOG, and TOTK_CTL_LOG before first cache init, then run
       dump_frame() (advancing g_frame / g_frame_pub) concurrently with diagnostic readers under TSan. */
    setenv("TOTK_BIND_TRACE", "1", 1);
    setenv("TOTK_BINDPROG_LOG", "0-100000", 1);
    setenv("TOTK_CTL_LOG", "1", 1);
    setenv("DM_NVN_FRAMES", "0", 1);

    NVNtexturePool tp0, tp1;
    h_nvnTexturePoolInitialize(&tp0, (NVNmemoryPool *)&g_stress_pool, 0, 128);
    h_nvnTexturePoolInitialize(&tp1, (NVNmemoryPool *)&g_stress_pool, 0, 128);

    _Atomic int stop = 0;
    diag_reader_arg da = {.stop = &stop, .tp0 = &tp0, .tp1 = &tp1};
    pthread_t rthr;
    if (pthread_create(&rthr, NULL, diag_reader_thr_fn, &da) != 0) abort();

    uint64_t f0 = dm_nvn_frame_count();
    for (int i = 0; i < 40; i++) dump_frame();
    atomic_store_explicit(&stop, 1, memory_order_release);
    pthread_join(rthr, NULL);
    uint64_t f1 = dm_nvn_frame_count();

    check_cond("concurrent present dump_frame + diagnostic g_frame/g_frame_pub reads are TSan-clean",
               f1 == f0 + 40 && __atomic_load_n(&g_frame_pub, __ATOMIC_ACQUIRE) == f1,
               "frame counters did not advance cleanly");
}

/* --- Test 8: totk_vpool.c point_at migration barrier + pool_mark_addressed 6-thread fast path --- */
typedef struct {
    NVNmemoryPool *virt;
    totk_mapping_request req;
    NVNboolean ok;
} vpool_map_arg;

static void *vpool_map_thr_fn(void *arg) {
    vpool_map_arg *a = (vpool_map_arg *)arg;
    a->ok = h_nvnMemoryPoolMapVirtual(a->virt, 1, (const NVNmappingRequest *)&a->req);
    return NULL;
}

typedef struct {
    NVNmemoryPool *virt;
    _Atomic int entered;
    NVNbufferAddress got_addr;
} vpool_query_arg;

static void *vpool_query_thr_fn(void *arg) {
    vpool_query_arg *a = (vpool_query_arg *)arg;
    atomic_store_explicit(&a->entered, 1, memory_order_release);
    a->got_addr = h_nvnMemoryPoolGetBufferAddress(a->virt);
    return NULL;
}

typedef struct {
    NVNmemoryPool *shared_pool;
    NVNbuffer *shared_buf;
    NVNtexture *shared_tex;
    NVNtextureAddress (*tex_addr_fn)(const NVNtexture *);
} pool_worker_arg;

static void *pool_worker_fn(void *arg) {
    pool_worker_arg *w = (pool_worker_arg *)arg;
    for (int i = 0; i < 2000; i++) {
        (void)h_nvnBufferGetAddress(w->shared_buf);
        if (w->tex_addr_fn) (void)w->tex_addr_fn(w->shared_tex);
        (void)h_nvnMemoryPoolGetBufferAddress(w->shared_pool);
    }
    uint8_t local_mem[4096];
    NVNmemoryPool local_mp;
    NVNmemoryPoolBuilder mpb;
    NVNbuffer local_buf;
    NVNbufferBuilder bb;
    for (int r = 0; r < 16; r++) {
        h_nvnMemoryPoolBuilderSetDefaults(&mpb);
        h_nvnMemoryPoolBuilderSetStorage(&mpb, local_mem, sizeof local_mem);
        h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
        h_nvnMemoryPoolInitialize(&local_mp, &mpb);
        h_nvnBufferBuilderSetDefaults(&bb);
        h_nvnBufferBuilderSetStorage(&bb, &local_mp, 0, sizeof local_mem);
        h_nvnBufferInitialize(&local_buf, &bb);
        for (int k = 0; k < 32; k++) (void)h_nvnBufferGetAddress(&local_buf);
        h_nvnBufferFinalize(&local_buf);
        h_nvnMemoryPoolFinalize(&local_mp);
    }
    return NULL;
}

static void test_vpool_migration_and_pool_issue_fast_path(void) {
    /* 8a: Deterministic barrier pausing point_at() between decision and v->mem swap on the LAST undecided
       tracked virtual pool (g_vt_open == 1). A concurrent GetBufferAddress -> pool_mark_addressed MUST block
       on g_map_mu until v->mem = phys_mem completes, never registering the stale pre-migration VM address. */
    size_t sz = TOTK_VPOOL_PAGE;
    uint8_t *phys_mem = NULL;
    if (posix_memalign((void **)&phys_mem, 4096, sz) != 0 || !phys_mem) abort();
    memset(phys_mem, 0, sz);

    NVNmemoryPool phys_mp, virt_mp;
    NVNmemoryPoolBuilder mpb;
    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, phys_mem, sz);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_PHYSICAL | NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS);
    h_nvnMemoryPoolInitialize(&phys_mp, &mpb);

    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, NULL, sz);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_VIRTUAL | NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
    h_nvnMemoryPoolInitialize(&virt_mp, &mpb);
    const void *old_virt_mem = ((const pool_t *)&virt_mp)->mem;

    atomic_store_explicit(&g_hook_last_addr_mem, NULL, memory_order_release);
    uint64_t addr_before = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);

    gate_arm(&g_gate_vpool);
    vpool_map_arg ma = {
        .virt = &virt_mp,
        .req = {.physical_pool = &phys_mp, .physical_offset = 0, .virtual_offset = 0, .size = sz, .storage_class = 0},
        .ok = 0,
    };
    pthread_t map_thr, q_thr;
    if (pthread_create(&map_thr, NULL, vpool_map_thr_fn, &ma) != 0) abort();
    gate_wait_arrived(&g_gate_vpool);

    /* Launch concurrent address query while point_at() is paused BEFORE v->mem = phys_mem. */
    vpool_query_arg qa = {.virt = &virt_mp, .entered = 0, .got_addr = 0};
    if (pthread_create(&q_thr, NULL, vpool_query_thr_fn, &qa) != 0) abort();
    while (!atomic_load_explicit(&qa.entered, memory_order_acquire)) {}
    usleep(5000);   /* Give query thread time to hit totk_vpool_note_taken and block on g_map_mu. */
    uint64_t addr_while_paused = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    const void *mem_while_paused = atomic_load_explicit(&g_hook_last_addr_mem, memory_order_acquire);

    gate_release(&g_gate_vpool);
    pthread_join(map_thr, NULL);
    pthread_join(q_thr, NULL);

    const void *mem_after = atomic_load_explicit(&g_hook_last_addr_mem, memory_order_acquire);
    uint64_t addr_after = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    check_cond("vpool migration barrier: pool_mark_addressed blocked until v->mem swap and never registered stale address",
               ma.ok && old_virt_mem != phys_mem &&
               addr_while_paused == addr_before && mem_while_paused == NULL &&
               qa.got_addr == (NVNbufferAddress)(uintptr_t)phys_mem &&
               mem_after == phys_mem && addr_after == addr_before + 1,
               "query bypassed g_map_mu or registered stale pre-migration v->mem");

    /* Repeated queries on the migrated pool skip mtl_pool_addressed. */
    for (int i = 0; i < 100; i++) (void)h_nvnMemoryPoolGetBufferAddress(&virt_mp);
    check_cond("migrated virtual pool skips redundant mtl_pool_addressed calls",
               atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed) == addr_after,
               "redundant calls not skipped");

    h_nvnMemoryPoolFinalize(&virt_mp);
    h_nvnMemoryPoolFinalize(&phys_mp);

    /* 8b: nvnTextureInitialize on an undecided tracked virtual pool freezes v->mem BEFORE reading it. */
    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, phys_mem, sz);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_PHYSICAL | NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS);
    h_nvnMemoryPoolInitialize(&phys_mp, &mpb);
    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, NULL, sz);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_VIRTUAL | NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
    h_nvnMemoryPoolInitialize(&virt_mp, &mpb);
    void *orig_vmem = ((pool_t *)&virt_mp)->mem;
    NVNtexture tex_v;
    NVNtextureBuilder tb;
    memset(&tex_v, 0, sizeof tex_v);
    memset(&tb, 0, sizeof tb);
    h_nvnTextureBuilderSetDefaults(&tb);
    h_nvnTextureBuilderSetStorage(&tb, &virt_mp, 0);
    h_nvnTextureInitialize(&tex_v, &tb);
    /* Since TextureInitialize called totk_vpool_note_taken BEFORE reading mem, subsequent MapVirtual must NOT relocate virt_mp->mem! */
    totk_mapping_request req2 = {.physical_pool = &phys_mp, .physical_offset = 0, .virtual_offset = 0, .size = sz, .storage_class = 0};
    (void)h_nvnMemoryPoolMapVirtual(&virt_mp, 1, (const NVNmappingRequest *)&req2);
    check_cond("nvnTextureInitialize freezes tracked virtual pool before reading mem",
               ((const tex_t *)&tex_v)->mem == orig_vmem && ((const pool_t *)&virt_mp)->mem == orig_vmem,
               "virtual pool relocated after TextureInitialize");
    h_nvnTextureFinalize(&tex_v);
    h_nvnMemoryPoolFinalize(&virt_mp);
    h_nvnMemoryPoolFinalize(&phys_mp);
    free(phys_mem);

    /* 8c: 6-thread pool_mark_addressed fast path, Finalize clear, nvnTextureGetTextureAddress & escape hatch. */
    typedef NVNtextureAddress (*tex_addr_fn_t)(const NVNtexture *);
    tex_addr_fn_t tex_addr_fn = (tex_addr_fn_t)nvn_lookup("nvnTextureGetTextureAddress");
    check_cond("nvnTextureGetTextureAddress lookup succeeds", tex_addr_fn != NULL, "missing symbol");

    static uint8_t backing[4096];
    NVNmemoryPool mp;
    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, backing, sizeof backing);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
    h_nvnMemoryPoolInitialize(&mp, &mpb);

    uint64_t c0 = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    NVNbuffer buf;
    NVNbufferBuilder bb;
    h_nvnBufferBuilderSetDefaults(&bb);
    h_nvnBufferBuilderSetStorage(&bb, &mp, 0, sizeof backing);
    h_nvnBufferInitialize(&buf, &bb);
    uint64_t c1 = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);

    NVNtexture tex;
    memset(&tex, 0, sizeof tex);
    ((tex_t *)&tex)->pool = (pool_t *)&mp;
    ((tex_t *)&tex)->mem = backing;
    for (int i = 0; i < 500; i++) {
        (void)h_nvnBufferGetAddress(&buf);
        (void)h_nvnMemoryPoolGetBufferAddress(&mp);
        if (tex_addr_fn) (void)tex_addr_fn(&tex);
    }
    uint64_t c2 = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    check_cond("GAME_BOTW2 defaults pool_issue_once ON and skips redundant mtl_pool_addressed",
               c1 == c0 + 1 && c2 == c1,
               "redundant mtl_pool_addressed calls were not skipped");

    uint64_t f0 = atomic_load_explicit(&g_hook_forget_calls, memory_order_relaxed);
    h_nvnMemoryPoolFinalize(&mp);
    uint64_t f1 = atomic_load_explicit(&g_hook_forget_calls, memory_order_relaxed);
    check_cond("nvnMemoryPoolFinalize clears address_issued and forgets owner",
               f1 == f0 + 1 && atomic_load_explicit(&((pool_t *)&mp)->address_issued, memory_order_acquire) == 0,
               "address_issued not cleared or forget not called");

    h_nvnMemoryPoolInitialize(&mp, &mpb);
    h_nvnBufferInitialize(&buf, &bb);
    uint64_t c3 = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    check_cond("re-initialized pool re-registers with mtl_pool_addressed",
               c3 == c2 + 1, "re-initialized pool failed to register");

    uint64_t st0[3], st1[3];
    nvn_pool_issue_statistics(st0, 1);
    pthread_t pthr[NWORKERS];
    pool_worker_arg pwa[NWORKERS];
    for (int i = 0; i < NWORKERS; i++) {
        pwa[i] = (pool_worker_arg){&mp, &buf, &tex, tex_addr_fn};
        if (pthread_create(&pthr[i], NULL, pool_worker_fn, &pwa[i]) != 0) abort();
    }
    for (int i = 0; i < NWORKERS; i++) pthread_join(pthr[i], NULL);
    nvn_pool_issue_statistics(st1, 0);
    uint64_t d_calls = st1[0] - st0[0], d_skips = st1[1] - st0[1], d_marks = st1[2] - st0[2];
    check_cond("6-thread pool_mark_addressed skips >99% of calls without races",
               d_calls > 30000 && d_skips * 100 > d_calls * 99 && d_marks == NWORKERS * 16,
               "unexpected skip/mark counts under 6-thread contention");

    nvn_pool_issue_once_set(0);
    uint64_t off0 = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    (void)h_nvnBufferGetAddress(&buf);
    (void)h_nvnBufferGetAddress(&buf);
    uint64_t off1 = atomic_load_explicit(&g_hook_addressed_calls, memory_order_relaxed);
    nvn_pool_issue_once_set(1);
    check_cond("nvn_pool_issue_once_set(0) disables fast path cleanly", off1 == off0 + 2, "escape hatch failed");

    h_nvnBufferFinalize(&buf);
    h_nvnMemoryPoolFinalize(&mp);
}

/* --- Test 9 (R1 P1 #1): EndRecording into an already-scanned g_cbk bucket during incremental pin_scan --- */
static void test_end_recording_already_scanned_bucket_pin_mark(void) {
    enum { NPAGES = 32 };
    size_t pg = 4096;
    uint8_t *pages = NULL;
    if (posix_memalign((void **)&pages, pg, pg * NPAGES) != 0 || !pages) abort();
    memset(pages, 0, pg * NPAGES);

    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);

    /* Pre-populate the 32 page buckets so g_cbk_cap stays fixed and select the lowest & highest bucket indices. */
    size_t idx_lo = SIZE_MAX, idx_hi = 0;
    uint8_t *ctl_lo = NULL, *ctl_hi = NULL;
    pthread_mutex_lock(&g_copy_mu);
    for (int i = 0; i < NPAGES; i++) {
        uint8_t *p = pages + (size_t)i * pg;
        copy_bucket *b = cbk_get((uintptr_t)p >> COPY_PAGE_SHIFT, 1);
        size_t idx = (size_t)(b - g_cbk);
        if (idx < idx_lo) { idx_lo = idx; ctl_lo = p; }
        if (idx >= idx_hi) { idx_hi = idx; ctl_hi = p; }
    }
    size_t cap_fixed = g_cbk_cap;
    pthread_mutex_unlock(&g_copy_mu);

    size_t slice_buckets = (cap_fixed + PIN_SCAN_SLICES - 1) / PIN_SCAN_SLICES;
    check_cond("already-scanned bucket setup: distinct low/high g_cbk buckets separated across scan slices",
               ctl_lo != NULL && ctl_hi != NULL && idx_lo + slice_buckets * 4 < idx_hi,
               "failed to find separated g_cbk bucket indices");

    static uint8_t ctl_ctrl[256], ctl_fin[256], ctl_rebeg[256], ctl_dummy[256], cmds[8192], tex_backing[4096];
    pool_t pool = {.mem = cmds};
    NVNmemoryPool tex_mp;
    NVNmemoryPoolBuilder mpb;
    memset(&mpb, 0, sizeof mpb);
    h_nvnMemoryPoolBuilderSetDefaults(&mpb);
    h_nvnMemoryPoolBuilderSetStorage(&mpb, tex_backing, sizeof tex_backing);
    h_nvnMemoryPoolBuilderSetFlags(&mpb, NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
    h_nvnMemoryPoolInitialize(&tex_mp, &mpb);

    NVNcommandBuffer cb_lo, cb_hi, cb_ctrl, cb_fin, cb_rebeg, cb_dummy;
    h_nvnCommandBufferInitialize(&cb_lo, NULL);
    h_nvnCommandBufferInitialize(&cb_hi, NULL);
    h_nvnCommandBufferInitialize(&cb_ctrl, NULL);
    h_nvnCommandBufferInitialize(&cb_fin, NULL);
    h_nvnCommandBufferInitialize(&cb_rebeg, NULL);
    h_nvnCommandBufferInitialize(&cb_dummy, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb_lo, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_hi, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_ctrl, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_fin, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_rebeg, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_dummy, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&cb_lo, ctl_lo, pg);
    h_nvnCommandBufferAddControlMemory(&cb_hi, ctl_hi, pg);
    h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);
    h_nvnCommandBufferAddControlMemory(&cb_fin, ctl_fin, sizeof ctl_fin);
    h_nvnCommandBufferAddControlMemory(&cb_rebeg, ctl_rebeg, sizeof ctl_rebeg);
    h_nvnCommandBufferAddControlMemory(&cb_dummy, ctl_dummy, sizeof ctl_dummy);

    NVNtexture tex_aged, tex_ctrl, tex_fin, tex_rebeg;
    NVNtextureBuilder tb;
    memset(&tex_aged, 0, sizeof tex_aged);
    memset(&tex_ctrl, 0, sizeof tex_ctrl);
    memset(&tex_fin, 0, sizeof tex_fin);
    memset(&tex_rebeg, 0, sizeof tex_rebeg);
    memset(&tb, 0, sizeof tb);
    h_nvnTextureBuilderSetDefaults(&tb);
    h_nvnTextureBuilderSetStorage(&tb, &tex_mp, 0);
    h_nvnTextureInitialize(&tex_aged, &tb);
    h_nvnTextureInitialize(&tex_ctrl, &tb);
    h_nvnTextureInitialize(&tex_fin, &tb);
    h_nvnTextureInitialize(&tex_rebeg, &tb);
    uint64_t serial_aged = ((const tex_t *)&tex_aged)->serial;
    uint64_t serial_ctrl = ((const tex_t *)&tex_ctrl)->serial;
    uint64_t serial_fin = ((const tex_t *)&tex_fin)->serial;
    uint64_t serial_rebeg = ((const tex_t *)&tex_rebeg)->serial;

    NVNcopyRegion reg = {0, 0, 0, 16, 16, 1};
    float rgba[4] = {0.1f, 0.4f, 0.7f, 1.0f};

    /* 1. Target aged pin starts in high bucket (idx_hi); finalize NVNtexture so only pin_t keeps serial_aged alive. */
    h_nvnCommandBufferBeginRecording(&cb_hi);
    h_nvnCommandBufferClearTexture(&cb_hi, &tex_aged, NULL, &reg, rgba, 0xf);
    int direct_set_flag = (CB(&cb_hi)->has_rec_pins == 1);
    NVNcommandHandle h_hi = h_nvnCommandBufferEndRecording(&cb_hi);
    int end_cleared_flag = (CB(&cb_hi)->has_rec_pins == 0);
    h_nvnTextureFinalize(&tex_aged);

    /* 2. Negative control 1: same-age retired recording. */
    h_nvnCommandBufferBeginRecording(&cb_ctrl);
    h_nvnCommandBufferClearTexture(&cb_ctrl, &tex_ctrl, NULL, &reg, rgba, 0xf);
    NVNcommandHandle h_ctrl = h_nvnCommandBufferEndRecording(&cb_ctrl);
    copy_touch(h_ctrl, submits_now());
    h_nvnTextureFinalize(&tex_ctrl);
    h_nvnCommandBufferAddControlMemory(&cb_ctrl, ctl_ctrl, sizeof ctl_ctrl);

    /* 3. Negative control 2 & 3: unended recorders kept open until past last_pin grace, then abandoned via
       Finalize (cb_fin) and re-BeginRecording (cb_rebeg), verifying neither path marks pins! */
    h_nvnCommandBufferBeginRecording(&cb_fin);
    h_nvnCommandBufferClearTexture(&cb_fin, &tex_fin, NULL, &reg, rgba, 0xf);
    h_nvnTextureFinalize(&tex_fin);

    h_nvnCommandBufferBeginRecording(&cb_rebeg);
    h_nvnCommandBufferClearTexture(&cb_rebeg, &tex_rebeg, NULL, &reg, rgba, 0xf);
    h_nvnTextureFinalize(&tex_rebeg);

    h_nvnCommandBufferBeginRecording(&cb_dummy);
    h_nvnCommandBufferSetScissor(&cb_dummy, 1, 1, 8, 8);
    NVNcommandHandle h_dummy = h_nvnCommandBufferEndRecording(&cb_dummy);

    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');

    uint64_t born_at = submits_now();
    while (submits_now() <= born_at + PIN_SWEEP_SUBMITS + 16)
        h_nvnQueueSubmitCommands(&q, 1, &h_dummy);

    /* Drive to the exact start of a fresh incremental sweep window (right after a pin_decide resets g_pin_scan_pos = 0). */
    pthread_mutex_lock(&g_pin_mu);
    uint64_t s0 = g_pin_sweep_id;
    pthread_mutex_unlock(&g_pin_mu);
    for (;;) {
        h_nvnQueueSubmitCommands(&q, 1, &h_dummy);
        pthread_mutex_lock(&g_pin_mu);
        uint64_t sc = g_pin_sweep_id;
        pthread_mutex_unlock(&g_pin_mu);
        if (sc > s0) break;
    }

    /* Now all 4 pins are strictly past last_pin + PIN_SWEEP_SUBMITS and a new window just started at g_pin_scan_pos == 0.
       Abandon cb_fin via Finalize and cb_rebeg via BeginRecording: neither may mark its abandoned pin! */
    h_nvnCommandBufferFinalize(&cb_fin);
    h_nvnCommandBufferBeginRecording(&cb_rebeg);
    h_nvnCommandBufferSetScissor(&cb_rebeg, 2, 2, 4, 4);
    NVNcommandHandle h_rebeg = h_nvnCommandBufferEndRecording(&cb_rebeg);
    copy_touch(h_rebeg, submits_now());
    h_nvnCommandBufferAddControlMemory(&cb_rebeg, ctl_rebeg, sizeof ctl_rebeg);

    int relay_ok = 1, inline_flags_ok = 1;
    NVNcommandHandle h_lo = 0;
    for (int w = 0; w < 3; w++) {
        pthread_mutex_lock(&g_pin_mu);
        uint64_t win_sweep = g_pin_sweep_id;
        pthread_mutex_unlock(&g_pin_mu);

        /* Advance incremental pin_scan until idx_lo HAS been scanned while idx_hi has NOT been scanned yet. */
        for (;;) {
            pthread_mutex_lock(&g_copy_mu);
            size_t pos = g_pin_scan_pos;
            int done = g_pin_scan_done;
            pthread_mutex_unlock(&g_copy_mu);
            if (pos > idx_lo) {
                if (done || pos > idx_hi) relay_ok = 0;
                break;
            }
            h_nvnQueueSubmitCommands(&q, 1, &h_dummy);
        }

        /* Copy/call h_hi into cb_lo (which lands in already-scanned idx_lo), retire h_hi from unscanned idx_hi,
           and call EndRecording(&cb_lo) so ONLY rec_pins_end's pin_mark can mark serial_aged in this window! */
        h_nvnCommandBufferAddControlMemory(&cb_lo, ctl_lo, pg);
        h_nvnCommandBufferBeginRecording(&cb_lo);
        if (w & 1) h_nvnCommandBufferCallCommands(&cb_lo, 1, &h_hi);
        else h_nvnCommandBufferCopyCommands(&cb_lo, 1, &h_hi);
        if (CB(&cb_lo)->has_rec_pins != 1) inline_flags_ok = 0;
        h_nvnCommandBufferAddControlMemory(&cb_hi, ctl_hi, pg);
        h_lo = h_nvnCommandBufferEndRecording(&cb_lo);
        if (CB(&cb_lo)->has_rec_pins != 0) inline_flags_ok = 0;

        /* Finish this sweep window so pin_decide runs. */
        for (;;) {
            h_nvnQueueSubmitCommands(&q, 1, &h_dummy);
            pthread_mutex_lock(&g_pin_mu);
            uint64_t sc = g_pin_sweep_id;
            pthread_mutex_unlock(&g_pin_mu);
            if (sc > win_sweep) break;
        }

        if (w < 2) {
            /* Move recording back to unscanned idx_hi at g_pin_scan_pos == 0 for the next window's relay. */
            h_nvnCommandBufferAddControlMemory(&cb_hi, ctl_hi, pg);
            h_nvnCommandBufferBeginRecording(&cb_hi);
            h_nvnCommandBufferCopyCommands(&cb_hi, 1, &h_lo);
            h_hi = h_nvnCommandBufferEndRecording(&cb_hi);
            h_nvnCommandBufferAddControlMemory(&cb_lo, ctl_lo, pg);
        }
    }

    int ctrl_freed = !dm_nvn_pin_has_serial(serial_ctrl);
    int fin_freed = !dm_nvn_pin_has_serial(serial_fin);
    int rebeg_freed = !dm_nvn_pin_has_serial(serial_rebeg);
    int aged_alive = dm_nvn_pin_has_serial(serial_aged);

    atomic_store_explicit(&g_exec_last_clear_serial, 0, memory_order_release);
    h_nvnQueueSubmitCommands(&q, 1, &h_lo);
    uint64_t got_serial = atomic_load_explicit(&g_exec_last_clear_serial, memory_order_acquire);

    /* Retire cb_lo & cb_dummy and confirm serial_aged is reclaimed after closing any active window + 2 unreferenced windows. */
    h_nvnCommandBufferAddControlMemory(&cb_lo, ctl_lo, pg);
    h_nvnCommandBufferAddControlMemory(&cb_hi, ctl_hi, pg);
    h_nvnCommandBufferAddControlMemory(&cb_dummy, ctl_dummy, sizeof ctl_dummy);
    uint64_t far_now = submits_now() + PIN_SWEEP_SUBMITS * 2 + 10;
    pin_sweep(far_now, 1);
    pin_sweep(far_now + PIN_SWEEP_SUBMITS, 1);
    pin_sweep(far_now + PIN_SWEEP_SUBMITS * 2, 1);
    int aged_reclaimed = !dm_nvn_pin_has_serial(serial_aged);

    h_nvnCommandBufferFinalize(&cb_lo);
    h_nvnCommandBufferFinalize(&cb_hi);
    h_nvnCommandBufferFinalize(&cb_ctrl);
    h_nvnCommandBufferFinalize(&cb_rebeg);
    h_nvnCommandBufferFinalize(&cb_dummy);
    h_nvnMemoryPoolFinalize(&tex_mp);
    free(pages);

    check_cond("EndRecording into already-scanned g_cbk bucket marks aged pin across 3 incremental sweep windows",
               relay_ok && direct_set_flag && end_cleared_flag && inline_flags_ok &&
               aged_alive && got_serial == serial_aged && aged_reclaimed &&
               g_ncopies == copies0 && atomic_load(&g_copy_bytes) == bytes0,
               "aged pin transferred to already-scanned bucket was freed prematurely or leaked");
    check_cond("Finalize and re-BeginRecording remain non-marking for abandoned unended recorders",
               ctrl_freed && fin_freed && rebeg_freed &&
               atomic_load_explicit(&g_rec_pins_n, memory_order_relaxed) == 0,
               "abandoned unended recorder pin was unexpectedly kept alive");
}

/* --- Test 10 (R1 P1 #2): Async qo_submit never touches qo_item after unlocking g_qo_mu --- */
typedef struct {
    NVNqueue *q;
    int defer_to_flush;
    int iters;
} qo_async_stress_arg;

typedef struct {
    NVNqueue *qs;
    int nq;
    _Atomic int *stop;
} qo_async_flusher_arg;

static void *qo_async_flusher_thr_fn(void *arg) {
    qo_async_flusher_arg *fa = (qo_async_flusher_arg *)arg;
    while (!atomic_load_explicit(fa->stop, memory_order_acquire)) {
        for (int i = 0; i < fa->nq; i++) h_nvnQueueFlush(&fa->qs[i]);
        sched_yield();
    }
    return NULL;
}

static void *qo_async_stress_thr_fn(void *arg) {
    qo_async_stress_arg *a = (qo_async_stress_arg *)arg;
    uint8_t ctl[256], cmds[4096];
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer cb;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    for (int i = 0; i < a->iters; i++) {
        h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetScissor(&cb, i, i + 1, 16, 16);
        NVNcommandHandle h = h_nvnCommandBufferEndRecording(&cb);
        h_nvnQueueSubmitCommands(a->q, 1, &h);
        if (a->defer_to_flush && (i & 3) == 0) h_nvnQueueFlush(a->q);
    }
    if (a->defer_to_flush) h_nvnQueueFlush(a->q);
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferFinalize(&cb);
    return NULL;
}

static void test_qo_async_submit_no_post_unlock_uaf(int defer_to_flush) {
    setenv("OOT_QUEUE_ORDER", "1", 1);
    setenv("OOT_QO_ASYNC", "1", 1);
    setenv("OOT_REPLAY_AT_FLUSH", defer_to_flush ? "1" : "0", 1);
    setenv("TOTK_ASYNC_REPLAY", "0", 1);
    check_cond("async QO mode latches expected flags",
               qo_on() == 1 && qo_async() == 1 && qo_defer_to_flush() == (defer_to_flush != 0) && async_replay() == 0,
               "unexpected QO flags");

    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);

    static uint8_t ctl[256], boot_ctl[512], cmds[4096];
    memset(boot_ctl, 0, sizeof boot_ctl);
    pool_t pool = {.mem = cmds};
    NVNcommandBuffer rec, boot_cb;
    h_nvnCommandBufferInitialize(&rec, NULL);
    h_nvnCommandBufferInitialize(&boot_cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&rec, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&boot_cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddControlMemory(&rec, ctl, sizeof ctl);
    h_nvnCommandBufferBeginRecording(&rec);
    h_nvnCommandBufferSetScissor(&rec, 7, 8, 9, 10);
    NVNcommandHandle h = h_nvnCommandBufferEndRecording(&rec);

    /* Record an unused boot handle at submit 0, then re-add overlapping control memory at submit 0;
       must survive the entire async QO storm below and execute cleanly on qo_worker afterwards. */
    uint64_t boot_sub0 = submits_now();
    h_nvnCommandBufferAddControlMemory(&boot_cb, boot_ctl + 0x58, sizeof boot_ctl - 0x58);
    h_nvnCommandBufferBeginRecording(&boot_cb);
    h_nvnCommandBufferSetScissor(&boot_cb, 31, 32, 33, 34);
    NVNcommandHandle h_boot_async = h_nvnCommandBufferEndRecording(&boot_cb);
    h_nvnCommandBufferAddControlMemory(&boot_cb, boot_ctl, sizeof boot_ctl);

    enum { NSTRESS = 4, STRESS_ITERS = 250 };
    NVNqueue qs[NSTRESS];
    memset(qs, 0, sizeof qs);
    for (int i = 0; i < NSTRESS; i++) ((queue_t *)&qs[i])->magic = MAGIC('Q', 'U', 'E', 'U');

    uint64_t ops0 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);

    /* 10a: Deterministic two-gate barrier: pause qo_submit right AFTER pthread_mutex_unlock(&g_qo_mu),
       let qo_worker replay and free(it) completely (confirmed by g_gate_qo_destroy), then resume qo_submit! */
    gate_arm(&g_gate_qo_unlock);
    gate_arm(&g_gate_qo_destroy);
    pthread_t sub_thr;
    submit_thr_arg sa = {.q = &qs[0], .h = h};
    if (pthread_create(&sub_thr, NULL, submit_thr_fn, &sa) != 0) abort();
    gate_wait_arrived(&g_gate_qo_unlock);

    if (defer_to_flush) h_nvnQueueFlush(&qs[0]);
    gate_wait_arrived(&g_gate_qo_destroy);
    gate_release(&g_gate_qo_destroy);
    gate_release(&g_gate_qo_unlock);
    pthread_join(sub_thr, NULL);
    h_nvnQueueFinish(&qs[0]);

    uint64_t ops1 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);
    h_nvnCommandBufferAddControlMemory(&rec, ctl, sizeof ctl);
    h_nvnCommandBufferFinalize(&rec);

    check_cond("async qo_submit deterministic barrier: caller never touches qo_item after unlock when worker already freed it",
               ops1 > ops0 && g_ncopies == copies0 + 1 && live_copy_has((const uint8_t *)(uintptr_t)h_boot_async),
               "async qo_submit barrier failed or boot handle prematurely dropped");

    /* 10b: 4-queue concurrent async submit (+ cross-thread flush) storm under ASan/TSan. */
    pthread_t sthr[NSTRESS], flusher_thr;
    qo_async_stress_arg sargs[NSTRESS];
    _Atomic int flush_stop = 0;
    qo_async_flusher_arg farg = {.qs = qs, .nq = NSTRESS, .stop = &flush_stop};
    uint64_t ops_before_storm = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);
    if (defer_to_flush && pthread_create(&flusher_thr, NULL, qo_async_flusher_thr_fn, &farg) != 0) abort();
    for (int i = 0; i < NSTRESS; i++) {
        sargs[i] = (qo_async_stress_arg){.q = &qs[i], .defer_to_flush = defer_to_flush, .iters = STRESS_ITERS};
        if (pthread_create(&sthr[i], NULL, qo_async_stress_thr_fn, &sargs[i]) != 0) abort();
    }
    for (int i = 0; i < NSTRESS; i++) pthread_join(sthr[i], NULL);
    if (defer_to_flush) {
        atomic_store_explicit(&flush_stop, 1, memory_order_release);
        pthread_join(flusher_thr, NULL);
    }
    for (int i = 0; i < NSTRESS; i++) {
        h_nvnQueueFlush(&qs[i]);
        h_nvnQueueFinish(&qs[i]);
    }

    uint64_t ops_after_storm = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);
    /* Now submit and flush the submit-0 unused boot handle through OOT_QO_ASYNC=1 after the 1000-submit storm,
       then re-add its control memory and confirm clean retirement. */
    h_nvnQueueSubmitCommands(&qs[0], 1, &h_boot_async);
    if (defer_to_flush) h_nvnQueueFlush(&qs[0]);
    h_nvnQueueFinish(&qs[0]);
    uint64_t ops_after_boot = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);
    h_nvnCommandBufferAddControlMemory(&boot_cb, boot_ctl, sizeof boot_ctl);
    h_nvnCommandBufferFinalize(&boot_cb);

    pthread_mutex_lock(&g_copy_mu);
    size_t det_left = g_ndetached, copies_left = g_ncopies, live_left = live_copy_count();
    pthread_mutex_unlock(&g_copy_mu);
    check_cond("async qo_submit 4-thread concurrent submit/flush storm + submit-0 boot handle completes without UAF, race, or leak",
               boot_sub0 == 0 && ops_after_storm >= ops_before_storm + (uint64_t)(NSTRESS * STRESS_ITERS * 2) &&
               ops_after_boot > ops_after_storm && !live_copy_has((const uint8_t *)(uintptr_t)h_boot_async) &&
               det_left == 0 && copies_left == copies0 && live_left == copies0 && atomic_load(&g_copy_bytes) == bytes0,
               "async qo_submit storm or boot handle failed or leaked");
}

/* --- Test 11 (W6-2): 64-shard live index lock independence, 8-thread sharded stress, and error-path lock safety --- */
typedef struct {
    const NVNcommandHandle *hs;
    int nh;
    _Atomic int done;
    int ok;
} lock_indep_arg;

static void *lock_indep_thr_fn(void *arg) {
    lock_indep_arg *a = (lock_indep_arg *)arg;
    uint64_t now = submits_now();
    /* Acquire/unref individually and via batch while caller holds g_copy_mu: must NOT touch g_copy_mu! */
    for (int r = 0; r < 4; r++) {
        for (int i = 0; i < a->nh; i++) {
            NVNcommandHandle got = copy_acquire(a->hs[i], now);
            if (got != a->hs[i]) a->ok = 0;
            copy_touch(got, now);
            copy_unref(copy_of(got));
        }
        NVNcommandHandle out[16];
        copy_acquire_batch(a->hs, out, a->nh, now);
        for (int i = 0; i < a->nh; i++) if (out[i] != a->hs[i]) a->ok = 0;
        copy_release_batch(out, a->nh);
    }
    atomic_store_explicit(&a->done, 1, memory_order_release);
    return NULL;
}

typedef struct {
    int id;
    const NVNcommandHandle *shared_hs;
    int nshared;
} shard_stress_arg;

static void *shard_stress_thr_fn(void *arg) {
    shard_stress_arg *a = (shard_stress_arg *)arg;
    uint8_t ctl[512];
    memset(ctl, 0, sizeof ctl);
    NVNcommandBuffer cb;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&g_stress_pool, 0, sizeof g_stress_cmds);
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');

    for (int it = 0; it < 250; it++) {
        /* Hot sharded reads: inline CallCommands + 8-handle batch submit across all 64 shards. */
        NVNcommandHandle batch[8];
        for (int k = 0; k < 8; k++) batch[k] = a->shared_hs[(a->id * 37 + it * 7 + k * 13) % a->nshared];
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferCallCommands(&cb, 4, batch);
        NVNcommandHandle local_h = h_nvnCommandBufferEndRecording(&cb);
        h_nvnQueueSubmitCommands(&q, 8, batch);
        h_nvnQueueSubmitCommands(&q, 1, &local_h);
        if ((it & 3) == 3) h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    }
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferFinalize(&cb);
    return NULL;
}

static void test_sharded_live_index_and_lock_independence(void) {
    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);

    /* Create enough live recordings to populate all 64 shards (512 recordings -> P(empty shard) < 2e-2). */
    enum { NSHARED = 512 };
    size_t ctl_sz = NSHARED * 64;
    uint8_t *ctl = calloc(1, ctl_sz);
    if (!ctl) abort();
    NVNcommandBuffer rec;
    h_nvnCommandBufferInitialize(&rec, NULL);
    h_nvnCommandBufferAddCommandMemory(&rec, (NVNmemoryPool *)&g_stress_pool, 0, sizeof g_stress_cmds);
    h_nvnCommandBufferAddControlMemory(&rec, ctl, ctl_sz);
    NVNcommandHandle shared_hs[NSHARED];
    uint64_t shard_mask = 0;
    for (int i = 0; i < NSHARED; i++) {
        h_nvnCommandBufferBeginRecording(&rec);
        h_nvnCommandBufferSetScissor(&rec, i, i + 1, 32, 32);
        shared_hs[i] = h_nvnCommandBufferEndRecording(&rec);
        shard_mask |= UINT64_C(1) << live_copy_shard_idx(live_copy_hash((const uint8_t *)(uintptr_t)shared_hs[i]));
    }
    check_cond("sharded live index distributes handles across all 64 shards",
               LIVE_SHARDS == 64 && shard_mask == UINT64_MAX && live_copy_count() == copies0 + NSHARED,
               "not all 64 shards populated or count mismatch");

    /* 11a: Hold g_copy_mu on main thread while worker runs copy_acquire / copy_acquire_batch / copy_touch / copy_unref.
       Any g_copy_mu acquisition on the hot path would deadlock here! */
    lock_indep_arg lia = {.hs = shared_hs, .nh = 16, .done = 0, .ok = 1};
    pthread_t indep_thr;
    pthread_mutex_lock(&g_copy_mu);
    if (pthread_create(&indep_thr, NULL, lock_indep_thr_fn, &lia) != 0) abort();
    /* Wait up to 2 seconds for worker to finish while g_copy_mu stays held. */
    int waited_ms = 0;
    while (!atomic_load_explicit(&lia.done, memory_order_acquire) && waited_ms < 2000) {
        usleep(1000);
        waited_ms++;
    }
    int finished_while_held = atomic_load_explicit(&lia.done, memory_order_acquire);
    pthread_mutex_unlock(&g_copy_mu);
    pthread_join(indep_thr, NULL);
    check_cond("copy_acquire / copy_acquire_batch / copy_unref hot path completes without acquiring g_copy_mu",
               finished_while_held && lia.ok,
               "hot path blocked on g_copy_mu or returned wrong handle");

    /* 11b: 8-thread concurrent sharded acquire/batch/record/readd stress across all 64 shards. */
    enum { NSHARD_THRS = 8 };
    pthread_t sthr[NSHARD_THRS];
    shard_stress_arg sargs[NSHARD_THRS];
    for (int i = 0; i < NSHARD_THRS; i++) {
        sargs[i] = (shard_stress_arg){.id = i, .shared_hs = shared_hs, .nshared = NSHARED};
        if (pthread_create(&sthr[i], NULL, shard_stress_thr_fn, &sargs[i]) != 0) abort();
    }
    for (int i = 0; i < NSHARD_THRS; i++) pthread_join(sthr[i], NULL);

    /* 11c: Fatal copy_not_live_die_locked path from shard-only copy_acquire and mid-batch copy_acquire_batch:
       must unlock shard before locking g_copy_mu, release earlier batch refs cleanly, and leave all locks unlocked. */
    static uint8_t dead_ctl[256];
    NVNcommandBuffer dead_cb;
    h_nvnCommandBufferInitialize(&dead_cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&dead_cb, (NVNmemoryPool *)&g_stress_pool, 0, sizeof g_stress_cmds);
    h_nvnCommandBufferAddControlMemory(&dead_cb, dead_ctl, sizeof dead_ctl);
    h_nvnCommandBufferBeginRecording(&dead_cb);
    h_nvnCommandBufferSetScissor(&dead_cb, 1, 2, 3, 4);
    NVNcommandHandle dead_h = h_nvnCommandBufferEndRecording(&dead_cb);
    copy_touch(dead_h, submits_now());
    h_nvnCommandBufferAddControlMemory(&dead_cb, dead_ctl, sizeof dead_ctl);   /* retires dead_h */
    h_nvnCommandBufferFinalize(&dead_cb);

    sigjmp_buf die_jb;
    t_die_caught = 0; t_die_msg[0] = '\0'; t_die_jb = &die_jb;
    if (!sigsetjmp(die_jb, 1)) (void)copy_acquire(dead_h, submits_now());
    t_die_jb = NULL;
    int single_die_ok = t_die_caught && strstr(t_die_msg, "not a live recording") != NULL;
    int gcopy_free_1 = (pthread_mutex_trylock(&g_copy_mu) == 0);
    if (gcopy_free_1) pthread_mutex_unlock(&g_copy_mu);
    live_shard *dead_shard = &g_live_shards[live_copy_shard_idx(live_copy_hash((const uint8_t *)(uintptr_t)dead_h))];
    int shard_free_1 = os_unfair_lock_trylock(&dead_shard->lock);
    if (shard_free_1) os_unfair_lock_unlock(&dead_shard->lock);

    NVNcommandHandle bad_batch[3] = {shared_hs[0], shared_hs[1], dead_h};
    NVNcommandHandle bad_out[3] = {0, 0, 0};
    t_die_caught = 0; t_die_msg[0] = '\0'; t_die_jb = &die_jb;
    if (!sigsetjmp(die_jb, 1)) copy_acquire_batch(bad_batch, bad_out, 3, submits_now());
    t_die_jb = NULL;
    int batch_die_ok = t_die_caught && strstr(t_die_msg, "not a live recording") != NULL;
    int gcopy_free_2 = (pthread_mutex_trylock(&g_copy_mu) == 0);
    if (gcopy_free_2) pthread_mutex_unlock(&g_copy_mu);
    int shard_free_2 = os_unfair_lock_trylock(&dead_shard->lock);
    if (shard_free_2) os_unfair_lock_unlock(&dead_shard->lock);
    uint32_t r0 = atomic_load_explicit(&copy_of(shared_hs[0])->refs, memory_order_acquire);
    uint32_t r1 = atomic_load_explicit(&copy_of(shared_hs[1])->refs, memory_order_acquire);

    check_cond("fatal copy_acquire / copy_acquire_batch error paths unlock shard + g_copy_mu and roll back batch refs",
               single_die_ok && gcopy_free_1 && shard_free_1 &&
               batch_die_ok && gcopy_free_2 && shard_free_2 && r0 == 1 && r1 == 1,
               "lock leaked or partial batch ref leaked on not-live abort");

    /* Touch any remaining untouched shared handles and retire all 512 cleanly. */
    for (int i = 0; i < NSHARED; i++) copy_touch(shared_hs[i], submits_now());
    h_nvnCommandBufferAddControlMemory(&rec, ctl, ctl_sz);
    h_nvnCommandBufferFinalize(&rec);
    free(ctl);

    pthread_mutex_lock(&g_copy_mu);
    size_t left = g_ncopies, ndet = g_ndetached, live_n = live_copy_count();
    pthread_mutex_unlock(&g_copy_mu);
    check_cond("8-thread 64-shard stress completes with zero leak and exact live index count",
               left == copies0 && live_n == copies0 && ndet == 0 && atomic_load(&g_copy_bytes) == bytes0,
               "copy leak or live index mismatch after 8-thread 64-shard stress");
}

/* --- Test 12 (W6-2 / M4 v3): GAME_BOTW2 boot-handle (made_at==0, !used) vs post-boot (made_at>0) lifetime --- */
static void test_bw2_unused_boot_handle_lifetime(void) {
    /* Reproduces the 1/16 Mac mini M4 W5-12 startup crash and validates the M4-verified v3 boot-handle rule:
       (a) submit-0 (made_at == 0, !used) boot handles survive BOTH AddControlMemory AND same-slot EndRecording
           mark overwrite (which clears ec->token = 0) AND subsequent pin_scan sweeps until first call at submit
           2600+, then retire immediately once used == 1;
       (b) post-boot (made_at > 0) unused copies retire immediately on AddControlMemory AND on EndRecording overlap
           (marked, page-straddling, unmarked 48-byte !token, and mixed) so live copy count stays strictly bounded. */
    size_t pg = 4096;
    uint8_t *buf = NULL;
    if (posix_memalign((void **)&buf, pg, pg * 2) != 0 || !buf) abort();
    memset(buf, 0, pg * 2);
    static uint8_t small_ctl[48], dummy_ctl[256], cmds[4096];
    memset(small_ctl, 0, sizeof small_ctl);
    memset(dummy_ctl, 0, sizeof dummy_ctl);
    pool_t pool = {.mem = cmds};

    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);
    uint64_t sub0 = submits_now();

    NVNcommandBuffer cb, cb2, cb_small, cb_small2, cb_dummy;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferInitialize(&cb2, NULL);
    h_nvnCommandBufferInitialize(&cb_small, NULL);
    h_nvnCommandBufferInitialize(&cb_small2, NULL);
    h_nvnCommandBufferInitialize(&cb_dummy, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb2, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_small, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_small2, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_dummy, (NVNmemoryPool *)&pool, 0, sizeof cmds);

    /* Place boot recording at 8-byte-aligned offset buf + 0x1d8 (matching 0x...6d8 alignment from crash log). */
    h_nvnCommandBufferAddControlMemory(&cb, buf + 0x1d8, pg - 0x1d8);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 77, 88, 99, 111);
    NVNcommandHandle h_boot = h_nvnCommandBufferEndRecording(&cb);

    /* Also test an unused < 64-byte (!token) boot handle recorded at submit 0. */
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
    h_nvnCommandBufferBeginRecording(&cb_small);
    h_nvnCommandBufferSetScissor(&cb_small, 12, 34, 56, 78);
    NVNcommandHandle h_small = h_nvnCommandBufferEndRecording(&cb_small);

    /* Re-add the ENTIRE control memory region overlapping buf + 0x1d8 (and small_ctl) at submit 0 while unused! */
    h_nvnCommandBufferAddControlMemory(&cb, buf, pg);
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);

    /* Record earlier handles into buf + 0 and buf + 64 without overwriting buf + 0x1d8. */
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 1, 2, 3, 4);
    NVNcommandHandle h_early0 = h_nvnCommandBufferEndRecording(&cb);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 5, 6, 7, 8);
    NVNcommandHandle h_early1 = h_nvnCommandBufferEndRecording(&cb);
    copy_touch(h_early0, submits_now());
    copy_touch(h_early1, submits_now());
    h_nvnCommandBufferAddControlMemory(&cb, buf, pg);   /* retires used early handles, MUST preserve unused h_boot! */

    int survived_readd = live_copy_has((const uint8_t *)(uintptr_t)h_boot) &&
                         live_copy_has((const uint8_t *)(uintptr_t)h_small) &&
                         !live_copy_has((const uint8_t *)(uintptr_t)h_early0) &&
                         !live_copy_has((const uint8_t *)(uintptr_t)h_early1);

    /* Same-slot EndRecording mark overwrite on submit-0 unused h_boot AND same-slot !token EndRecording on h_small:
       EndRecording MUST clear h_boot's ec->token = 0 (not drop h_boot) so subsequent pin_scan sweeps do not kill it! */
    h_nvnCommandBufferAddControlMemory(&cb, buf + 0x1d8, pg - 0x1d8);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 21, 22, 23, 24);
    NVNcommandHandle h_boot_slot_ow = h_nvnCommandBufferEndRecording(&cb);

    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
    h_nvnCommandBufferBeginRecording(&cb_small);
    h_nvnCommandBufferSetScissor(&cb_small, 25, 26, 27, 28);
    NVNcommandHandle h_small_slot_ow = h_nvnCommandBufferEndRecording(&cb_small);

    uint64_t tok_drops_before_boot_sweep = g_copy_drop_token;
    pin_sweep(submits_now(), 1);
    int survived_same_slot_ow = live_copy_has((const uint8_t *)(uintptr_t)h_boot) &&
                                live_copy_has((const uint8_t *)(uintptr_t)h_boot_slot_ow) &&
                                live_copy_has((const uint8_t *)(uintptr_t)h_small) &&
                                live_copy_has((const uint8_t *)(uintptr_t)h_small_slot_ow) &&
                                g_copy_drop_token == tok_drops_before_boot_sweep;

    /* Touch and retire the overwriting submit-0 handles; unused h_boot and h_small MUST stay alive. */
    copy_touch(h_boot_slot_ow, submits_now());
    copy_touch(h_small_slot_ow, submits_now());
    h_nvnCommandBufferAddControlMemory(&cb, buf, pg);
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);

    /* Advance past 2600 submits (exceeding submit 2598 + 4 pin_sweep windows!). */
    h_nvnCommandBufferAddControlMemory(&cb_dummy, dummy_ctl, sizeof dummy_ctl);
    h_nvnCommandBufferBeginRecording(&cb_dummy);
    h_nvnCommandBufferSetScissor(&cb_dummy, 9, 9, 9, 9);
    NVNcommandHandle h_dummy = h_nvnCommandBufferEndRecording(&cb_dummy);
    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');
    for (int i = 0; i < 2600; i++) h_nvnQueueSubmitCommands(&q, 1, &h_dummy);

    /* Post-boot same-slot EndRecording overwrite at buf + 0x1d8 + guest mark clobber + pin_sweep:
       h_boot (made_at == 0, !used, ec->token == 0) MUST still survive while post-boot h_post_ow is reclaimed! */
    h_nvnCommandBufferAddControlMemory(&cb, buf + 0x1d8, pg - 0x1d8);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 31, 32, 33, 34);
    NVNcommandHandle h_post_ow = h_nvnCommandBufferEndRecording(&cb);
    memset(buf + 0x1d8, 0x55, 16);
    pin_sweep(submits_now(), 1);
    int survived_post_boot_sweeps = live_copy_has((const uint8_t *)(uintptr_t)h_boot) &&
                                    live_copy_has((const uint8_t *)(uintptr_t)h_small) &&
                                    !live_copy_has((const uint8_t *)(uintptr_t)h_post_ow);

    /* Now use h_boot and h_small for the very first time at submit >= 2600! */
    uint64_t ops0 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);
    NVNcommandHandle boot_pair[2] = {h_boot, h_small};
    h_nvnQueueSubmitCommands(&q, 2, boot_pair);
    uint64_t ops1 = atomic_load_explicit(&g_exec_ops_read, memory_order_relaxed);

    /* Once used, re-adding their control memory MUST retire both immediately (zero leak!). */
    h_nvnCommandBufferAddControlMemory(&cb, buf, pg);
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
    h_nvnCommandBufferAddControlMemory(&cb_dummy, dummy_ctl, sizeof dummy_ctl);
    int retired_after_use = !live_copy_has((const uint8_t *)(uintptr_t)h_boot) &&
                            !live_copy_has((const uint8_t *)(uintptr_t)h_small) &&
                            g_ncopies == copies0 && atomic_load(&g_copy_bytes) == bytes0;

    check_cond("GAME_BOTW2 submit-0 unused boot handle survives AddControlMemory, same-slot EndRecording mark overwrite, and pin_scan sweeps to submit 2600+ then retires after use",
               sub0 == 0 && survived_readd && survived_same_slot_ow && survived_post_boot_sweeps &&
               ops1 > ops0 && retired_after_use,
               "boot handle prematurely freed or leaked after use");

    /* Post-boot check 1 (made_at > 0): AddControlMemory MUST immediately retire unused post-boot copies
       (both marked token==1 and 48-byte !token) without waiting for use or overwrite! */
    h_nvnCommandBufferAddControlMemory(&cb, buf, pg);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 41, 42, 43, 44);
    NVNcommandHandle h_pb_marked = h_nvnCommandBufferEndRecording(&cb);

    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
    h_nvnCommandBufferBeginRecording(&cb_small);
    h_nvnCommandBufferSetScissor(&cb_small, 45, 46, 47, 48);
    NVNcommandHandle h_pb_small = h_nvnCommandBufferEndRecording(&cb_small);

    int pb_made_after_boot = copy_of(h_pb_marked)->made_at > 0 && copy_of(h_pb_small)->made_at > 0 &&
                             !atomic_load_explicit(&copy_of(h_pb_marked)->used, memory_order_relaxed) &&
                             !atomic_load_explicit(&copy_of(h_pb_small)->used, memory_order_relaxed);
    h_nvnCommandBufferAddControlMemory(&cb, buf, pg);
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
    int pb_retired_on_readd = !live_copy_has((const uint8_t *)(uintptr_t)h_pb_marked) &&
                              !live_copy_has((const uint8_t *)(uintptr_t)h_pb_small) &&
                              g_ncopies == copies0 && atomic_load(&g_copy_bytes) == bytes0;
    check_cond("GAME_BOTW2 post-boot (made_at > 0) unused copies (marked and 48-byte !token) retire immediately on AddControlMemory",
               pb_made_after_boot && pb_retired_on_readd,
               "post-boot unused copy survived AddControlMemory");

    /* Post-boot check 2: 200x repeated record/re-add stays bounded to 1 live copy (marked and 48-byte !token)
       and pin_scan mark check reclaims guest-overwritten unused copy. */
    uint64_t bytes_before_ow = atomic_load(&g_copy_bytes);
    for (int i = 0; i < 200; i++) {
        h_nvnCommandBufferAddControlMemory(&cb, buf, pg);
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetScissor(&cb, i, i + 1, 16, 16);
        (void)h_nvnCommandBufferEndRecording(&cb);
    }
    size_t after_ow_copies = g_ncopies - copies0;
    uint64_t tok_drops0 = g_copy_drop_token;
    memset(buf, 0xaa, 16);
    pin_sweep(submits_now(), 1);
    int tok_reclaimed = (g_copy_drop_token == tok_drops0 + 1) && g_ncopies == copies0 &&
                        atomic_load(&g_copy_bytes) == bytes_before_ow;

    for (int i = 0; i < 200; i++) {
        h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
        h_nvnCommandBufferBeginRecording(&cb_small);
        h_nvnCommandBufferSetScissor(&cb_small, i, i + 1, 8, 8);
        (void)h_nvnCommandBufferEndRecording(&cb_small);
    }
    size_t after_small_ow = g_ncopies - copies0;
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);

    /* Post-boot check 3 (R1 #4): EndRecording overlap drops post-boot unused copies WITHOUT intervening AddControlMemory:
       (i) page-straddling mark overlap, (ii) marked overwriting unmarked 48-byte copy, (iii) same-slot 48-byte !token. */
    h_nvnCommandBufferAddControlMemory(&cb2, buf + pg, 256);
    h_nvnCommandBufferAddControlMemory(&cb, buf + pg - 8, 256);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 3, 4, 5, 6);
    NVNcommandHandle h_strad = h_nvnCommandBufferEndRecording(&cb);
    int strad_live_before_ow = live_copy_has((const uint8_t *)(uintptr_t)h_strad);
    h_nvnCommandBufferBeginRecording(&cb2);
    h_nvnCommandBufferSetScissor(&cb2, 7, 8, 9, 10);
    NVNcommandHandle h_nextpg = h_nvnCommandBufferEndRecording(&cb2);
    int strad_dropped_on_ow = !live_copy_has((const uint8_t *)(uintptr_t)h_strad) &&
                              live_copy_has((const uint8_t *)(uintptr_t)h_nextpg);
    h_nvnCommandBufferAddControlMemory(&cb2, buf + pg, 256);

    /* Mixed: unmarked (!token) 48-byte recording at buf + 8, then marked (token==1) recording at buf + 0
       spanning [buf, buf + 16) without AddControlMemory in between -> MUST retire the unmarked copy at buf + 8! */
    h_nvnCommandBufferAddControlMemory(&cb2, buf, 256);
    h_nvnCommandBufferAddControlMemory(&cb_small, buf + 8, 48);
    h_nvnCommandBufferBeginRecording(&cb_small);
    h_nvnCommandBufferSetScissor(&cb_small, 2, 3, 4, 5);
    NVNcommandHandle h_unmarked = h_nvnCommandBufferEndRecording(&cb_small);
    int unmarked_live_before_ow = live_copy_has((const uint8_t *)(uintptr_t)h_unmarked);
    h_nvnCommandBufferBeginRecording(&cb2);
    h_nvnCommandBufferSetScissor(&cb2, 6, 7, 8, 9);
    NVNcommandHandle h_marked_over = h_nvnCommandBufferEndRecording(&cb2);
    int unmarked_retired_by_marked = !live_copy_has((const uint8_t *)(uintptr_t)h_unmarked) &&
                                     live_copy_has((const uint8_t *)(uintptr_t)h_marked_over);
    h_nvnCommandBufferAddControlMemory(&cb2, buf, 256);

    /* Same-slot 48-byte (!token && in_ctl) EndRecording without AddControlMemory in between -> retires prior copy! */
    h_nvnCommandBufferAddControlMemory(&cb_small, small_ctl, sizeof small_ctl);
    h_nvnCommandBufferAddControlMemory(&cb_small2, small_ctl, sizeof small_ctl);
    h_nvnCommandBufferBeginRecording(&cb_small);
    h_nvnCommandBufferSetScissor(&cb_small, 11, 12, 13, 14);
    NVNcommandHandle h_s0 = h_nvnCommandBufferEndRecording(&cb_small);
    int s0_live_before_ow = live_copy_has((const uint8_t *)(uintptr_t)h_s0);
    h_nvnCommandBufferBeginRecording(&cb_small2);
    h_nvnCommandBufferSetScissor(&cb_small2, 15, 16, 17, 18);
    NVNcommandHandle h_s1 = h_nvnCommandBufferEndRecording(&cb_small2);
    int s0_retired_by_notoken = !live_copy_has((const uint8_t *)(uintptr_t)h_s0) &&
                                live_copy_has((const uint8_t *)(uintptr_t)h_s1);
    h_nvnCommandBufferAddControlMemory(&cb_small2, small_ctl, sizeof small_ctl);

    h_nvnCommandBufferFinalize(&cb);
    h_nvnCommandBufferFinalize(&cb2);
    h_nvnCommandBufferFinalize(&cb_small);
    h_nvnCommandBufferFinalize(&cb_small2);
    h_nvnCommandBufferFinalize(&cb_dummy);
    free(buf);

    check_cond("post-boot unused recordings stay strictly bounded via AddControlMemory, EndRecording overlap (!token and token), and pin_scan mark check",
               after_ow_copies == 1 && tok_reclaimed && after_small_ow == 1 &&
               strad_live_before_ow && strad_dropped_on_ow &&
               unmarked_live_before_ow && unmarked_retired_by_marked &&
               s0_live_before_ow && s0_retired_by_notoken &&
               g_ncopies == copies0 && live_copy_count() == copies0 && atomic_load(&g_copy_bytes) == bytes0,
               "overwritten post-boot unused recordings accumulated or failed to reclaim");
}

/* --- Test 13 (R1 #4 / M4 v3): GAME_BOTW2 TOTK_COPY_TOKEN=0 boot-handle preservation & post-boot same-slot retirement --- */
static void test_bw2_notoken_same_slot_retirement(void) {
    static uint8_t ctl[512], dummy_ctl[256], cmds[4096];
    memset(ctl, 0, sizeof ctl);
    memset(dummy_ctl, 0, sizeof dummy_ctl);
    pool_t pool = {.mem = cmds};
    size_t copies0 = g_ncopies;
    uint64_t bytes0 = atomic_load(&g_copy_bytes);
    uint64_t sub0 = submits_now();

    NVNcommandBuffer cb, cb2, cb_dummy;
    h_nvnCommandBufferInitialize(&cb, NULL);
    h_nvnCommandBufferInitialize(&cb2, NULL);
    h_nvnCommandBufferInitialize(&cb_dummy, NULL);
    h_nvnCommandBufferAddCommandMemory(&cb, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb2, (NVNmemoryPool *)&pool, 0, sizeof cmds);
    h_nvnCommandBufferAddCommandMemory(&cb_dummy, (NVNmemoryPool *)&pool, 0, sizeof cmds);

    NVNqueue q;
    memset(&q, 0, sizeof q);
    ((queue_t *)&q)->magic = MAGIC('Q', 'U', 'E', 'U');

    /* Part A: submit-0 unused boot handle under TOTK_COPY_TOKEN=0 survives AddControlMemory and same-slot EndRecording. */
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 7, 8, 9, 10);
    NVNcommandHandle h_boot_nt = h_nvnCommandBufferEndRecording(&cb);
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    int boot_survived_readd = live_copy_has((const uint8_t *)(uintptr_t)h_boot_nt);

    /* Advance submit count >= 1 so subsequent recordings are post-boot (made_at > 0). */
    h_nvnCommandBufferAddControlMemory(&cb_dummy, dummy_ctl, sizeof dummy_ctl);
    h_nvnCommandBufferBeginRecording(&cb_dummy);
    h_nvnCommandBufferSetScissor(&cb_dummy, 1, 1, 4, 4);
    NVNcommandHandle h_dummy = h_nvnCommandBufferEndRecording(&cb_dummy);
    h_nvnQueueSubmitCommands(&q, 1, &h_dummy);
    h_nvnCommandBufferAddControlMemory(&cb_dummy, dummy_ctl, sizeof dummy_ctl);

    /* Same-slot post-boot !token EndRecording at ctl+0 MUST preserve unused submit-0 h_boot_nt! */
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 11, 12, 13, 14);
    NVNcommandHandle h_post_ow_nt = h_nvnCommandBufferEndRecording(&cb);
    int boot_survived_same_slot = live_copy_has((const uint8_t *)(uintptr_t)h_boot_nt) &&
                                  live_copy_has((const uint8_t *)(uintptr_t)h_post_ow_nt);
    /* Use h_boot_nt then re-add ctl: retires BOTH used h_boot_nt and post-boot unused h_post_ow_nt! */
    h_nvnQueueSubmitCommands(&q, 1, &h_boot_nt);
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    int boot_retired_cleanly = !live_copy_has((const uint8_t *)(uintptr_t)h_boot_nt) &&
                               !live_copy_has((const uint8_t *)(uintptr_t)h_post_ow_nt) &&
                               g_ncopies == copies0;

    /* Part B: Post-boot (made_at > 0) 200x unused copies at ctl+0 with TOTK_COPY_TOKEN=0: only 1 remains live. */
    for (int i = 0; i < 200; i++) {
        h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
        h_nvnCommandBufferBeginRecording(&cb);
        h_nvnCommandBufferSetScissor(&cb, i, i + 1, 16, 16);
        (void)h_nvnCommandBufferEndRecording(&cb);
    }
    size_t after_200 = g_ncopies - copies0;
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    int readd_retired_200 = (g_ncopies == copies0);

    /* Part C: Same-slot EndRecording retirement WITHOUT intervening AddControlMemory (cb and cb2 share ctl):
       cb records ctl+0 and ctl+64; cb2 records ctl+0 -> retires prior ctl+0 while preserving distinct ctl+64! */
    h_nvnCommandBufferAddControlMemory(&cb2, ctl, sizeof ctl);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 21, 22, 16, 16);
    NVNcommandHandle h_slot0 = h_nvnCommandBufferEndRecording(&cb);
    h_nvnCommandBufferBeginRecording(&cb);
    h_nvnCommandBufferSetScissor(&cb, 99, 100, 16, 16);
    NVNcommandHandle h_slot1 = h_nvnCommandBufferEndRecording(&cb);
    size_t after_two = g_ncopies - copies0;

    h_nvnCommandBufferBeginRecording(&cb2);
    h_nvnCommandBufferSetScissor(&cb2, 1, 2, 16, 16);
    NVNcommandHandle h_slot0_new = h_nvnCommandBufferEndRecording(&cb2);
    int slot1_preserved = !live_copy_has((const uint8_t *)(uintptr_t)h_slot0) &&
                          live_copy_has((const uint8_t *)(uintptr_t)h_slot1) &&
                          live_copy_has((const uint8_t *)(uintptr_t)h_slot0_new) &&
                          (g_ncopies - copies0) == 2;

    /* Re-adding ctl immediately retires both unused post-boot copies without needing copy_touch. */
    h_nvnCommandBufferAddControlMemory(&cb, ctl, sizeof ctl);
    h_nvnCommandBufferFinalize(&cb);
    h_nvnCommandBufferFinalize(&cb2);
    h_nvnCommandBufferFinalize(&cb_dummy);

    check_cond("GAME_BOTW2 TOTK_COPY_TOKEN=0 preserves submit-0 boot handle and retires post-boot same-slot !token copies without unbounded growth",
               !copy_token_on() && sub0 == 0 && boot_survived_readd && boot_survived_same_slot &&
               boot_retired_cleanly && after_200 == 1 && readd_retired_200 && after_two == 2 &&
               slot1_preserved && g_ncopies == copies0 && live_copy_count() == copies0 &&
               atomic_load(&g_copy_bytes) == bytes0,
               "TOTK_COPY_TOKEN=0 boot preservation or post-boot same-slot retirement failed");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    gate_init(&g_gate_inline);
    gate_init(&g_gate_submit);
    gate_init(&g_gate_qo);
    gate_init(&g_gate_qo_unlock);
    gate_init(&g_gate_qo_destroy);
    gate_init(&g_gate_vpool);
    __atomic_store_n(&mng_exit_notice_hook, probe_exit_notice_hook, __ATOMIC_RELEASE);
    install_fault_handler();

    const char *mode = argc > 1 ? argv[1] : "sync";
    if (!strcmp(mode, "qo")) {
        test_qo_mode_barrier_and_flush();
    } else if (!strcmp(mode, "qo_async")) {
        test_qo_async_submit_no_post_unlock_uaf(1);
    } else if (!strcmp(mode, "qo_async_imm")) {
        test_qo_async_submit_no_post_unlock_uaf(0);
    } else if (!strcmp(mode, "notoken")) {
        setenv("OOT_QUEUE_ORDER", "0", 1);
        setenv("TOTK_ASYNC_REPLAY", "0", 1);
        setenv("TOTK_COPY_TOKEN", "0", 1);
        test_bw2_notoken_same_slot_retirement();
    } else {
        setenv("OOT_QUEUE_ORDER", "0", 1);
        setenv("TOTK_ASYNC_REPLAY", "0", 1);
        check_cond("sync mode enforces OOT_QUEUE_ORDER=0 and TOTK_ASYNC_REPLAY=0", qo_on() == 0 && async_replay() == 0, "qo_on != 0 or async_replay != 0");
        test_bw2_unused_boot_handle_lifetime();
        test_concurrent_present_diag_frame_reads();
        test_ctl_callback_enabled();
        test_mark_span_and_wraparound();
        test_copy_token_write_fault_guard();
        test_deterministic_refcount_barriers_sync();
        test_no_retired_starvation_under_overlapping_readers();
        test_multithread_stress_and_provenance();
        test_sharded_live_index_and_lock_independence();
        test_unended_recorder_pin_protection();
        test_end_recording_already_scanned_bucket_pin_mark();
        test_vpool_migration_and_pool_issue_fast_path();
    }
    printf("done %d\n", g_fail);
    return g_fail != 0;
}
