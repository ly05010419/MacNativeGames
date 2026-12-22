// The dirty-page tracker (nvn_dirty.c) asked about a pool that another thread ends meanwhile. Built by
// tests/test_nvn_dirty_reuse_race.py against each game's own nvn_dirty.c (DIRTY_C), with that game's switches.
//
// A player's Tears of the Kingdom ended in nvn_dirty_since (December 2026): the function had looked the pool's range up
// twice, and between the two the game finalized the pool. Nothing about that window is special, so every one is tried:
// every atomic operation of the tracker is wrapped here, the function under test runs on a fresh thread, and at its N-th
// operation it stops until a second thread has carried the event out, or is held off by a lock or by a page the function
// holds. N goes from 1 to the function's last operation. The events: the pool is finalized; its slot then goes to a
// smaller or a larger pool elsewhere; the same memory is registered again and written.
//
// Checked after each run: the answer was right at some moment of the call; no page of a live pool is left busy, none of
// a dead one read-only, every read-only page is known as such; the other pool's pages are as their own thread left them;
// nobody still holds a range. A crash names the function, the event and N. Then the same events at random moments, with
// three asking threads, for a second.
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static void step(void);
static int t_lock(pthread_mutex_t *m);
static void t_yield(void);
static void *t_calloc(size_t n, size_t size);
#undef atomic_load
#undef atomic_load_explicit
#undef atomic_store
#undef atomic_store_explicit
#undef atomic_exchange
#undef atomic_fetch_add
#undef atomic_fetch_add_explicit
#undef atomic_fetch_sub
#undef atomic_fetch_sub_explicit
#undef atomic_compare_exchange_strong
#undef atomic_compare_exchange_weak
#define atomic_load(o) (step(), __c11_atomic_load(o, __ATOMIC_SEQ_CST))
#define atomic_load_explicit(o, m) (step(), __c11_atomic_load(o, m))
#define atomic_store(o, v) (step(), __c11_atomic_store(o, v, __ATOMIC_SEQ_CST))
#define atomic_store_explicit(o, v, m) (step(), __c11_atomic_store(o, v, m))
#define atomic_exchange(o, v) (step(), __c11_atomic_exchange(o, v, __ATOMIC_SEQ_CST))
#define atomic_fetch_add(o, v) (step(), __c11_atomic_fetch_add(o, v, __ATOMIC_SEQ_CST))
#define atomic_fetch_add_explicit(o, v, m) (step(), __c11_atomic_fetch_add(o, v, m))
#define atomic_fetch_sub(o, v) (step(), __c11_atomic_fetch_sub(o, v, __ATOMIC_SEQ_CST))
#define atomic_fetch_sub_explicit(o, v, m) (step(), __c11_atomic_fetch_sub(o, v, m))
#define atomic_compare_exchange_strong(o, e, d) (step(), __c11_atomic_compare_exchange_strong(o, e, d, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
#define atomic_compare_exchange_weak(o, e, d) (step(), __c11_atomic_compare_exchange_weak(o, e, d, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
#define RANGE_FIELD(field) (step(), __atomic_load_n(&(field), __ATOMIC_ACQUIRE))   // nvn_dirty_reg.inc: a field the next pool may be writing
#define pthread_mutex_lock(m) t_lock(m)
#define sched_yield() t_yield()
#define calloc(n, size) t_calloc(n, size)
#include DIRTY_C
#undef pthread_mutex_lock
#undef sched_yield
#undef calloc

void dm_fault_hook_register(int (*fn)(void *, int, void *)) { (void)fn; }   // the test never faults: it calls on_fault itself
void dm_guest_write_prep_register(void (*fn)(void *, size_t)) { (void)fn; }

#if (defined(NVN_DIRTY_SPLIT) && NVN_DIRTY_SPLIT) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#define NEIGHBOUR 1   // a pool can share a host page with the pool before it, and a span can lie in both
#else
#define NEIGHBOUR 0
#endif

enum { A_PAGES = 70, C_PAGES = 20, SMALL = 3, LARGE = 100 };   // A: more than one block of page generations (BLK_PAGES)
enum { PAST = 50, PAST_PAGES = 90, GAP = 64 };   // a span past A's end, by more than a block; nobody's pages between A and B
enum { OPEN = 62, OPEN_PAGES = 2, WRITTEN = 66, AGAIN_WRITTEN = 2 };   // pages: writable from before the stamp on; written after it; written after the second registration
enum { FINALIZE, REUSE_SMALL, REUSE_LARGE, AGAIN, EVENTS };
static const char *const event_name[EVENTS] = { "finalized", "finalized, a smaller pool in its slot", "finalized, a larger pool in its slot",
                                                "finalized, registered again and written" };
static uint8_t *A, *B, *C, *D;   // the pool asked about, the next pool elsewhere, a neighbour of A, one that stays
static size_t pg;
static uint8_t *ask; static size_t ask_len;   // the span asked about
static uint64_t stamp, birth_before; static int written;   // written: a page of the span was written after stamp
static uint8_t *ends; static size_t ends_len;   // the pool the event ends
static int event, event_at, steps;
static int started, done, held_off;   // of the event's thread
static pthread_t event_thread;
static _Thread_local int asking, is_event;
static const char *op_name = "?";

static int get(int *flag) { return __atomic_load_n(flag, __ATOMIC_SEQ_CST); }
static void set(int *flag, int v) { __atomic_store_n(flag, v, __ATOMIC_SEQ_CST); }
static void bad(const char *what) {
    printf("%s, %s, pool %s at operation %d of %d: %s\n", op_name, written ? "a page written" : "nothing written", event_name[event], event_at, steps, what);
    fflush(stdout); _exit(1);
}
static void crashed(int sig) {
    char line[300]; int n = snprintf(line, sizeof line, "%s, %s, pool %s at operation %d: crashed (signal %d)\n", op_name,
                                     written ? "a page written" : "nothing written", event_name[event], event_at, sig);
    (void)!write(1, line, (size_t)n); _exit(1);
}

static int t_lock(pthread_mutex_t *m) {
    if (is_event && pthread_mutex_trylock(m)) { set(&held_off, 1); return pthread_mutex_lock(m); }
    return is_event ? 0 : pthread_mutex_lock(m);
}
static void t_yield(void) { if (is_event) set(&held_off, 1); sched_yield(); }   // busy_wait: a page the function holds

/* The arrays a registration gets end where a page begins that nobody may touch: a page number of one pool looked up in the
   arrays of a smaller one crashes. The tracker keeps them for the slot's next pool; between two runs all are free again. */
enum { ARRAYS = 512 };
static uint8_t *arrays; static int arrays_used, arrays_kept;
static _Thread_local int registering;
static void *t_calloc(size_t n, size_t size) {
    if (!registering) return calloc(n, size);
    if (arrays_used == ARRAYS || n * size > pg) _exit(2);
    uint8_t *end = arrays + (size_t)(2 * arrays_used++ + 1) * pg, *at = end - ((n * size + 7) & ~(size_t)7);
    return memset(at, 0, (size_t)(end - at));
}
static void add_range(void *mem, size_t size) { registering = 1; nvn_dirty_add_range(mem, size); registering = 0; }

static void carry_out(void) {   // the event, on its own thread
    nvn_dirty_remove_range(ends);
    if (event == REUSE_SMALL || event == REUSE_LARGE) {
        size_t n = (event == REUSE_SMALL ? SMALL : LARGE) * pg;
        add_range(B, n); nvn_dirty_protect(B, n);
        prep_write(B + pg, 1); nvn_dirty_protect(B, n);   // written after the stamp too: questions look at its pages
    } else if (event == AGAIN) {
        add_range(ends, ends_len); nvn_dirty_protect(ends, ends_len); prep_write(ends + AGAIN_WRITTEN * pg, 1);
    }
}
static void *event_main(void *unused) { (void)unused; is_event = 1; carry_out(); set(&done, 1); return NULL; }
static void step(void) {
    if (!asking || ++steps != event_at) return;
    started = 1;
    if (pthread_create(&event_thread, NULL, event_main, NULL)) _exit(2);
    for (time_t t0 = time(NULL); !get(&done) && !get(&held_off); sched_yield()) if (time(NULL) - t0 >= 10) bad("the other thread neither finished nor was held off for 10 s");
}

// ---- the state left behind ----
static range_t *live_range(uintptr_t a) {
    for (int i = 0, n = __c11_atomic_load(&g_nr, __ATOMIC_SEQ_CST); i < n; i++)
        if (__c11_atomic_load(&g_r[i].live, __ATOMIC_SEQ_CST) && a >= g_r[i].base && a < g_r[i].end) return &g_r[i];
    return NULL;
}
static void check_pages(const char *pool, uint8_t *mem, size_t pages, int all_read_only) {
    for (mach_vm_address_t at = (uintptr_t)mem, end = at + pages * pg; at < end; ) {
        mach_vm_address_t start = at; mach_vm_size_t size = 0; vm_region_basic_info_data_64_t info; mach_msg_type_number_t n = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t object;
        if (mach_vm_region(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &n, &object) || start > at) bad("the pool's memory is gone");
        int writable = (info.protection & VM_PROT_WRITE) != 0;
        for (; at < start + size && at < end; at += pg) {
            range_t *r = live_range(at); int st = r ? __c11_atomic_load(&r->state[(at - r->base) >> g_shift], __ATOMIC_SEQ_CST) : PG_NONE;
            char what[160]; const char *wrong = st == PG_BUSY ? "left busy" : !r && !writable ? "read-only in no live range: the next write is a crash" :
                r && st == PG_PROT && writable ? "known as read-only and writable: writes go unseen" : r && st == PG_NONE && !writable ? "read-only and not known as such" :
                all_read_only && st != PG_PROT ? "made writable by work on the other pool" : NULL;
            if (wrong) { snprintf(what, sizeof what, "page %d of pool %s is %s", (int)((at - (uintptr_t)mem) / pg), pool, wrong); bad(what); }
        }
    }
}
static void check_state(int stress) {
    check_pages("A", A, A_PAGES + C_PAGES, 0);
    range_t *b = live_range((uintptr_t)B);
    check_pages("B", B, LARGE, 0);
    if (b && !stress) check_pages("B", B, (b->end - b->base) / pg, 1);
    check_pages("D", D, 1, 1);
    for (int i = 0; i < g_nr; i++) if (g_r[i].holds) bad("a range is still held");
}

// ---- the functions, and what they may answer ----
static long answer;
static int gone_before_the_last_look(int looks) { return started && get(&done) && steps - event_at >= looks; }
static int has(const uint8_t *at) { uintptr_t p = (uintptr_t)at & ~(pg - 1); return p >= (uintptr_t)ask && p < (uintptr_t)ask + ask_len; }
static int inside(void) { return ask + ask_len <= A + A_PAGES * pg; }   // the span is all in A
static int past_the_end(void) { return ask + ask_len > (NEIGHBOUR ? C + C_PAGES * pg - pg / 2 : A + A_PAGES * pg); }
/* The page written before the event, and the one written after a second registration: which of them the span has under the
   registrations of before the event, and under those of after it. A second registration counts its writes from then on
   (nvn_dirty.h, nvn_dirty_span_epoch), so of A's first page written it knows nothing. */
static int first_page(int after) { return written && has(A + WRITTEN * pg) && !(after && ends == A); }
static int second_page(int after) { return after && event == AGAIN && has(ends + AGAIN_WRITTEN * pg); }
static int untracked(int after) { return past_the_end() || (after && event != AGAIN && (ends == A || !inside())); }

static void op_tracked(void) { answer = nvn_dirty_tracked(ask, ask_len); }
static void check_tracked(void) {
    if (answer && past_the_end()) bad("a span past the pool's end: tracked");
    if (!started && (answer == 0) != untracked(0)) bad("wrong with nobody else around");
}
static void op_since(void) { answer = nvn_dirty_since(ask, ask_len, stamp); }
static void check_since(void) {
    int before = untracked(0) || first_page(0), after = untracked(1) || first_page(1) || second_page(1);
    if (!answer && before && after) bad("answered \"not written\"");
    // the last look is the two loads of reg_same, at the range the span ends in: an earlier range had its own
    if (!answer && after && (inside() || ends == C) && gone_before_the_last_look(2)) bad("answered \"not written\" for a pool that was gone");
    if (!started && answer != before) bad("wrong with nobody else around");
}
#ifdef HAS_RUNS
static int first_seen, second_seen, outside;   // of the runs reported: one has the page; one lies outside the span
static int holds_page(uintptr_t lo, uintptr_t hi, const uint8_t *at) { uintptr_t p = (uintptr_t)at & ~(pg - 1); return lo <= p && hi >= p + pg; }
static void run(void *ctx, uintptr_t lo, uintptr_t hi) {
    (void)ctx;
    if (lo < (uintptr_t)ask || hi > (uintptr_t)ask + ask_len || lo >= hi) outside = 1;
    if (holds_page(lo, hi, A + WRITTEN * pg)) first_seen = 1;
    if (holds_page(lo, hi, ends + AGAIN_WRITTEN * pg)) second_seen = 1;
}
static void op_runs(void) { first_seen = second_seen = outside = 0; answer = nvn_dirty_runs_since(ask, ask_len, stamp, run, NULL); }
static void check_runs(void) {
    if (outside) bad("reported a run outside the span");
    int before = !untracked(0) && first_seen == first_page(0) && !second_seen;
    int after = event == AGAIN && !untracked(1) && first_seen == first_page(1) && second_seen == second_page(1);
    if (answer && !before && !after) bad("its runs are those of no registration");
    if (answer && !after && gone_before_the_last_look(4)) bad("answered for a pool that was gone");
    if (!started && (answer == 0) != untracked(0)) bad("wrong with nobody else around");
}
static void op_epoch(void) { answer = (long)nvn_dirty_span_epoch(ask, ask_len); }
static void check_epoch(void) {
    range_t *a = live_range((uintptr_t)ask), *c = NEIGHBOUR ? live_range((uintptr_t)ask + ask_len - 1) : NULL;
    uint64_t now = a ? a->birth : 0; if (c && c->birth > now) now = c->birth;
    if (answer && past_the_end()) bad("a span past the pool's end: answered");
    if (answer && (uint64_t)answer != birth_before && (uint64_t)answer != now) bad("answered with another pool's registration");
}
#endif
#ifdef HAS_MARK
static void op_mark(void) { nvn_dirty_mark(ask, ask_len); }
#endif
static void op_protect(void) { nvn_dirty_protect(ask, ask_len); }
static void op_prepare(void) { prep_write(ask, ask_len); }
static void op_fault(void) { answer = on_fault(ask + 3 * pg + 5, 1, NULL); }
static void check_fault(void) {   // 0 ends the game: only for a page in no live range (retired before the lookup)
    if (!answer && live_range((uintptr_t)ask + 3 * pg)) bad("a page of a live pool: not ours");
    if (!answer && !started) bad("wrong with nobody else around");
}
static void op_gpu_write(void) { nvn_dirty_gpu_write_end(nvn_dirty_gpu_write_begin(ask, ask_len)); }
enum { QUESTION, PROTECT, WORK };
static const struct { const char *name; void (*run)(void), (*check)(void); int kind, first, pages; } ops[] = {   // on which pages of A
#define QUESTIONS(first, pages, where) \
    { "nvn_dirty_tracked" where, op_tracked, check_tracked, QUESTION, first, pages }, { "nvn_dirty_since" where, op_since, check_since, QUESTION, first, pages }
    QUESTIONS(1, 68, ""), QUESTIONS(OPEN, OPEN_PAGES, " (writable pages)"), QUESTIONS(PAST, PAST_PAGES, " (past the pool's end)"),
#ifdef HAS_RUNS
#define MORE_QUESTIONS(first, pages, where) \
    { "nvn_dirty_runs_since" where, op_runs, check_runs, QUESTION, first, pages }, { "nvn_dirty_span_epoch" where, op_epoch, check_epoch, QUESTION, first, pages }
    MORE_QUESTIONS(1, 68, ""), MORE_QUESTIONS(PAST, PAST_PAGES, " (past the pool's end)"),
#endif
#ifdef HAS_MARK
    { "nvn_dirty_mark", op_mark, NULL, WORK, 64, 5 },
#endif
    { "nvn_dirty_protect", op_protect, NULL, PROTECT, 60, 9 }, { "the preparation of a host write", op_prepare, NULL, WORK, 64, 5 },
    { "the fault handler", op_fault, check_fault, WORK, 64, 5 }, { "a write on the GPU's behalf", op_gpu_write, NULL, WORK, 64, 5 },
};

static void set_up(void) {   // A (and its neighbour C) registered and read-only, the stamp taken, one page written after it
    add_range(A, A_PAGES * pg); nvn_dirty_protect(A, A_PAGES * pg);
    if (NEIGHBOUR) { add_range(C, C_PAGES * pg - pg / 2); nvn_dirty_protect(C + pg, (C_PAGES - 2) * pg); }
    prep_write(A + OPEN * pg, OPEN_PAGES * pg);
    stamp = nvn_dirty_now();
    uint8_t *page = A + (written ? WRITTEN : 0) * pg;   // page 0 is in no span: the pool has a write after the stamp, the span none
    prep_write(page, 1); nvn_dirty_protect(page, pg);
    birth_before = 0;
#ifdef HAS_RUNS
    birth_before = nvn_dirty_span_epoch(ask, ask_len);
#endif
}
static void tear_down(void) {
    for (int i = 0; i < 2; i++) nvn_dirty_remove_range(A);
    if (NEIGHBOUR) nvn_dirty_remove_range(C);
    if (live_range((uintptr_t)B)) nvn_dirty_remove_range(B);
    for (int i = 0; i < g_nr; i++) if (!g_r[i].live) g_r[i].cap = 0;   // the next pool gets new arrays, as a larger one does
    arrays_used = arrays_kept;
}
static int warm;
static void *ask_main(void *op) {   // a fresh thread: nothing in its table of recent ranges, unless warm
    if (warm) nvn_dirty_tracked(ask, ask_len);
    asking = 1; ops[*(int *)op].run(); asking = 0;
    return NULL;
}
static long every_moment(void) {
    long runs = 0;
    for (int op = 0; op < (int)(sizeof ops / sizeof *ops); op++) for (event = 0; event < EVENTS; event++) for (written = 0; written < 2; written++)
        for (warm = 0; warm < 2; warm++) for (int where = 0; where <= 2 * NEIGHBOUR; where++) {   // in A; in A and C, A ends; C ends
            op_name = ops[op].name; ask = A + ops[op].first * pg; ask_len = (ops[op].pages + (where ? 6 : 0)) * pg;
            ends = where == 2 ? C : A; ends_len = where == 2 ? C_PAGES * pg - pg / 2 : A_PAGES * pg;
            for (event_at = 1; ; event_at++) {
                set_up(); steps = started = 0; set(&done, 0); set(&held_off, 0);
                pthread_t t; if (pthread_create(&t, NULL, ask_main, &op)) _exit(2);
                pthread_join(t, NULL);
                if (started) pthread_join(event_thread, NULL);
                if (ops[op].check) ops[op].check();
                check_state(0); tear_down(); runs++;
                if (!started) break;   // the function has no more operations
            }
        }
    return runs;
}

// ---- random moments ----
static int stop;
static void *ask_on(void *kind) {   // one thread for each kind: nvn_dirty_protect waits for the lock most of the time
    unsigned s = 7919; long n = 0;
    while (!get(&stop)) {
        int op = (int)(((s = s * 1103515245u + 12345u) >> 16) % (sizeof ops / sizeof *ops));
        if (ops[op].kind != (int)(uintptr_t)kind) continue;
        ops[op].run(); n++;
        const uint8_t *past = A + PAST * pg; size_t len = PAST_PAGES * pg;   // no pool holds all of it, unless one's start is read with another's end
        if (nvn_dirty_tracked(past, len) || !nvn_dirty_since(past, len, stamp)) bad("a span past the pool's end: tracked");
    }
    return (void *)n;
}
static long random_moments(double seconds, long *finalized) {
    pthread_t t[3]; long n = 0; op_name = "three threads"; written = 0; event_at = 0; steps = 0; warm = 1;
    ask = A + 60 * pg; ask_len = 8 * pg; ends = A; ends_len = A_PAGES * pg; set_up();
    for (int i = 0; i < 3; i++) if (pthread_create(&t[i], NULL, ask_on, (void *)(uintptr_t)i)) _exit(2);
    struct timespec t0, now; clock_gettime(CLOCK_MONOTONIC, &t0);
    for (long k = 0; ; k++) {
        *finalized = k + 1; event = (int)(k % 3); carry_out();
        if (event) nvn_dirty_remove_range(B);
        add_range(A, A_PAGES * pg); nvn_dirty_protect(A, A_PAGES * pg);
        clock_gettime(CLOCK_MONOTONIC, &now);
        if ((double)(now.tv_sec - t0.tv_sec) + 1e-9 * (double)(now.tv_nsec - t0.tv_nsec) > seconds) break;
    }
    set(&stop, 1);
    for (int i = 0; i < 3; i++) { void *k; pthread_join(t[i], &k); n += (long)k; }
    check_state(1); tear_down();
    return n;
}

int main(void) {
    signal(SIGSEGV, crashed); signal(SIGBUS, crashed);
    pg = (size_t)getpagesize();
    uint8_t *mem = mmap(NULL, (A_PAGES + C_PAGES + GAP + LARGE + 1 + 1) * pg, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) return 2;
    A = mem; B = A + (A_PAGES + C_PAGES + GAP) * pg; D = B + (LARGE + 1) * pg;   // B above A: the end of the slot's next pool, taken for A's, is past every span
    C = A + A_PAGES * pg - pg / 2;   // starts in the middle of A's last page
    mprotect(A, (A_PAGES + C_PAGES) * pg, PROT_READ | PROT_WRITE); mprotect(B, LARGE * pg, PROT_READ | PROT_WRITE); mprotect(D, pg, PROT_READ | PROT_WRITE);
    arrays = mmap(NULL, 2 * ARRAYS * pg, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    for (int i = 0; i < ARRAYS; i++) mprotect(arrays + (size_t)(2 * i) * pg, pg, PROT_READ | PROT_WRITE);
    add_range(D, pg); nvn_dirty_protect(D, pg); arrays_kept = arrays_used;
    long runs = every_moment(), finalized, asked = random_moments(RANDOM_SECONDS, &finalized);
    printf("ok: %ld runs; %ld calls while the pool was finalized %ld times\n", runs, asked, finalized);
    return 0;
}
