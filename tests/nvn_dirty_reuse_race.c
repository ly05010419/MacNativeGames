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
// three asking threads, for a second. Before all that, the pages Metal makes a buffer over (metals_view).
//
// The fault handler answers for a write that faulted earlier, so it is also asked after the pool ended, while its memory
// is being registered again and after that (late), and with the pool, or the page alone, changing hands several times
// during one call (stride). "Not ours" ends the game, and none of these writes may (what may: others_faults). At random
// moments a fourth thread writes as the game does, and its faults come through the signal handler.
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
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

static void step(void);
static void going_live(const volatile void *field);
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
#define atomic_store_explicit(o, v, m) (step(), going_live(o), __c11_atomic_store(o, v, m))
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
#define vm_region_64(...) (step(), vm_region_64(__VA_ARGS__))   // the kernel's word on a page is as good as its moment
#include DIRTY_C
#undef pthread_mutex_lock
#undef sched_yield
#undef calloc
#undef vm_region_64

static int (*fault_hook)(void *, int, void *);
void dm_fault_hook_register(int (*fn)(void *, int, void *)) { fault_hook = fn; }
void dm_guest_write_prep_register(void (*fn)(void *, size_t)) { (void)fn; }

#if (defined(NVN_DIRTY_SPLIT) && NVN_DIRTY_SPLIT) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#define NEIGHBOUR 1   // a pool can share a host page with the pool before it, and a span can lie in both
#else
#define NEIGHBOUR 0
#endif

enum { A_PAGES = 70, C_PAGES = 20, SMALL = 3, LARGE = 100 };   // A: more than one block of page generations (BLK_PAGES)
enum { PAST = 50, PAST_PAGES = 90, GAP = 64 };   // a span past A's end, by more than a block; nobody's pages between A and B
enum { OPEN = 62, OPEN_PAGES = 2, WRITTEN = 66, AGAIN_WRITTEN = 2 };   // pages: writable from before the stamp on; written after it; written after the second registration
enum { FAULTED = 3 };   // the page of the span the fault handler is asked about
enum { FINALIZE, REUSE_SMALL, REUSE_LARGE, AGAIN, EVENTS };
static const char *const event_name[EVENTS] = { "finalized", "finalized, a smaller pool in its slot", "finalized, a larger pool in its slot",
                                                "finalized, registered again and written" };
static uint8_t *A, *B, *C, *D;   // the pool asked about, the next pool elsewhere, a neighbour of A, one that stays
static size_t pg;
static uint8_t *ask; static size_t ask_len;   // the span asked about
static uint64_t stamp, birth_before; static int written;   // written: a page of the span was written after stamp
enum { IN_TIME, ENDED, BEING_REGISTERED, REGISTERED_AGAIN, LATE };
static int late;   // what became of A between the fault and the handler's first look
static const char *const late_name[LATE] = { "", " (the pool had ended)", " (the pool had ended, its memory was being registered again)",
                                             " (the pool had ended and was registered again)" };
enum { TURNS = 6 };
static int stride;   // not 0: something changes hands every so many operations from event_at on, TURNS times at most
static int page_turns;   // the page asked about, written by another thread or set read-only; else A, ended or registered again
static uint8_t *ends; static size_t ends_len;   // the pool the event ends
static int event, event_at, steps;
static int started, done, held_off;   // of the event's thread; started: how often
static int paused, go_on;   // it registers A, and stops before the range goes live
static pthread_t event_thread;
static _Thread_local int asking, is_event;
static const char *op_name = "?";

static int get(int *flag) { return __atomic_load_n(flag, __ATOMIC_SEQ_CST); }
static void set(int *flag, int v) { __atomic_store_n(flag, v, __ATOMIC_SEQ_CST); }
static void bad(const char *what) {
    printf("%s%s, %s, pool %s at operation %d of %d%s: %s\n", op_name, late_name[late], written ? "a page written" : "nothing written",
           page_turns ? "page written or set read-only" : stride ? "ended or registered again" : event_name[event], event_at, steps, stride ? " and from there on" : "", what);
    fflush(stdout); _exit(1);
}
static _Thread_local int is_game;   // the thread that writes as the game does
static void on_signal(int sig, siginfo_t *info, void *context) {
    ucontext_t *u = context; char line[300];
    if (is_game && fault_hook(info->si_addr, (u->uc_mcontext->__es.__esr >> 6) & 1, context)) return;   // as in loader.c
    int n = snprintf(line, sizeof line, "%s, %s, pool %s at operation %d: %s (signal %d)\n", op_name, written ? "a page written" : "nothing written",
                     event_name[event], event_at, is_game ? "\"not ours\" ended the game for a write to its own pool" : "crashed", sig);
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

static range_t *live_range(uintptr_t a);
static void carry_out(void) {   // the event, on its own thread
    if (page_turns) {
        uint8_t *page = ask + FAULTED * pg; range_t *r = live_range((uintptr_t)page);
        if (__c11_atomic_load(&r->state[((uintptr_t)page - r->base) >> g_shift], __ATOMIC_SEQ_CST) == PG_PROT) prep_write(page, 1); else nvn_dirty_protect(page, pg);
        return;
    }
    if (stride && !live_range((uintptr_t)A)) { add_range(A, A_PAGES * pg); nvn_dirty_protect(A, A_PAGES * pg); return; }
    if (stride) { nvn_dirty_remove_range(A); return; }
    if (late == BEING_REGISTERED) { add_range(A, A_PAGES * pg); nvn_dirty_protect(A, A_PAGES * pg); prep_write(A + AGAIN_WRITTEN * pg, 1); return; }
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
static void start_event(void) { set(&done, 0); set(&held_off, 0); if (pthread_create(&event_thread, NULL, event_main, NULL)) _exit(2); }
static void wait_for(int *one, int *other) {
    for (time_t t0 = time(NULL); !get(one) && !get(other); sched_yield()) if (time(NULL) - t0 >= 10) bad("the other thread neither finished nor was held off for 10 s");
}
static void going_live(const volatile void *field) {
    if (!is_event || late != BEING_REGISTERED || get(&paused)) return;
    for (int i = 0; i < MAX_RANGE; i++) if (field == &g_r[i].live) { set(&paused, 1); while (!get(&go_on)) sched_yield(); return; }
}
static void step(void) {
    if (!asking || ++steps < event_at || (stride ? (steps - event_at) % stride || started == TURNS : steps != event_at)) return;
    if (stride && started) {   // the next of several, unless the last is held off by the function that stopped here
        if (!get(&done)) return;
        pthread_join(event_thread, NULL);
    }
    started++;
    if (late == BEING_REGISTERED && started == 1) set(&go_on, 1); else start_event();
    wait_for(&done, &held_off);
}

// ---- the state left behind ----
static range_t *live_range(uintptr_t a) {
    for (int i = 0, n = __c11_atomic_load(&g_nr, __ATOMIC_SEQ_CST); i < n; i++)
        if (__c11_atomic_load(&g_r[i].live, __ATOMIC_SEQ_CST) && a >= g_r[i].base && a < g_r[i].end) return &g_r[i];
    return NULL;
}
static int is_writable(mach_vm_address_t at, mach_vm_address_t *end) {   // *end: as far as that goes
    mach_vm_address_t start = at; mach_vm_size_t size = 0; vm_region_basic_info_data_64_t info; mach_msg_type_number_t n = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t object;
    if (mach_vm_region(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &n, &object) || start > at) bad("the pool's memory is gone");
    *end = start + size;
    return (info.protection & VM_PROT_WRITE) != 0;
}
static void check_pages(const char *pool, uint8_t *mem, size_t pages, int all_read_only) {
    for (mach_vm_address_t at = (uintptr_t)mem, end = at + pages * pg, same; at < end; ) {
        int writable = is_writable(at, &same);
        for (; at < same && at < end; at += pg) {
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
static void op_fault(void) { answer = on_fault(ask + FAULTED * pg + 5, 1, NULL); }
static void check_fault(void) {   // whatever happens to the pools here: A's memory stays the game's, to write to
    if (!answer) bad("\"not ours\": the game ends for a write that would go through now");
}
static void op_stray(void) { answer = on_fault(B - pg + 8, 1, NULL); }
static void check_stray(void) { if (answer) bad("a write to nobody's memory: run again for ever"); }
static void op_gpu_write(void) { nvn_dirty_gpu_write_end(nvn_dirty_gpu_write_begin(ask, ask_len)); }
static int all_writable(const uint8_t *mem, size_t len) {
    for (mach_vm_address_t at = (uintptr_t)mem, end = at + len, same; at < end; at = same) if (!is_writable(at, &same)) return 0;
    return 1;
}
static void op_map(void) {
    size_t read_only; void *window = nvn_dirty_map_begin(ask, ask_len, &read_only);
    if (!all_writable(ask, ask_len)) bad("a page is read-only while Metal makes its buffer");
    nvn_dirty_map_end(window);
}
static void check_map(void) {   // it writes nothing: the textures there are as good as before
    int after = started ? untracked(1) || first_page(1) || second_page(1) : untracked(0) || first_page(0);
    if (nvn_dirty_since(ask, ask_len, stamp) != after) bad(after ? "a page written before counts as not written" : "a page nobody wrote counts as written");
}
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
    { "the fault handler", op_fault, check_fault, WORK, 64, 5 }, { "the fault handler (nobody's memory)", op_stray, check_stray, WORK, 64, 5 },
    { "a write on the GPU's behalf", op_gpu_write, NULL, WORK, 64, 5 },
    { "a buffer made by Metal", op_map, check_map, PROTECT, 60, 9 },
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
    if (late != IN_TIME) nvn_dirty_remove_range(A);
    if (late == REGISTERED_AGAIN) add_range(A, A_PAGES * pg);   // no page read-only yet
    if (late == BEING_REGISTERED) { set(&paused, 0); set(&go_on, 0); start_event(); wait_for(&paused, &done); }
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
static int at_that_moment(int op) {   // 0: the function has no operation event_at
    set_up(); steps = started = 0;
    pthread_t t; if (pthread_create(&t, NULL, ask_main, &op)) _exit(2);
    pthread_join(t, NULL);
    int had = started;
    if (late == BEING_REGISTERED) { set(&go_on, 1); started = 1; }
    if (started) pthread_join(event_thread, NULL);
    if (ops[op].check) ops[op].check();
    check_state(0); tear_down();
    return had;
}
static long every_moment(void) {
    long runs = 0;
    for (int op = 0; op < (int)(sizeof ops / sizeof *ops); op++) for (event = 0; event < EVENTS; event++) for (written = 0; written < 2; written++)
        for (warm = 0; warm < 2; warm++) for (int where = 0; where <= 2 * NEIGHBOUR; where++)   // in A; in A and C, A ends; C ends
        for (late = 0; late < (ops[op].run == op_fault ? LATE : 1); late++) {
            op_name = ops[op].name; ask = A + ops[op].first * pg; ask_len = (ops[op].pages + (where ? 6 : 0)) * pg;
            ends = where == 2 ? C : A; ends_len = where == 2 ? C_PAGES * pg - pg / 2 : A_PAGES * pg;
            if (late == BEING_REGISTERED && event != AGAIN) continue;
            for (event_at = 1; at_that_moment(op); event_at++) runs++;
            runs++;
            if (ops[op].run != op_fault || written || where || event != (late == BEING_REGISTERED ? AGAIN : FINALIZE)) continue;
            page_turns = !late;
            for (stride = 1; stride <= 16; stride++) for (event_at = 1; at_that_moment(op); event_at++) runs++;
            page_turns = stride = 0;
        }
    late = IN_TIME;
    return runs;
}

// ---- what is not the tracker's ----
static int asked_with(const uint8_t *at, int is_write, uint32_t esr) {
    struct __darwin_mcontext64 registers; ucontext_t context; memset(&registers, 0, sizeof registers); memset(&context, 0, sizeof context);
    registers.__es.__esr = esr | (is_write ? 1u << 6 : 0); context.uc_mcontext = &registers;
    return on_fault((void *)at, is_write, &context);
}
static void others_faults(void) {
    enum { DATA = 0x92000000, INSTRUCTION = 0x82000000, NO_PAGE = 0x07, ACCESS_FLAG = 0x0b, REFUSED = 0x0f, TAG = 0x11, ALIGNMENT = 0x21 };
    op_name = "the fault handler"; event = event_at = steps = written = 0; mach_vm_address_t same;
    ask = A + 64 * pg; ask_len = 5 * pg; set_up();
    uint8_t *hole = B - pg, *foreign = B + 5 * pg, *in_pool = A + OPEN * pg, *tracked = A + 20 * pg;   // in_pool: writable, as far as the tracker knows
    munmap(hole, pg);   // the memory after it is writable
    if (asked_with(hole + 8, 1, DATA | NO_PAGE)) bad("a write to nobody's memory: run again for ever");
    mprotect(foreign, pg, PROT_READ);
    if (asked_with(foreign, 1, DATA | REFUSED)) bad("a write to a read-only page of no pool: run again for ever");
    mprotect(foreign, pg, PROT_READ | PROT_WRITE);
    if (!asked_with(foreign, 1, DATA | REFUSED) || !asked_with(foreign, 1, DATA | NO_PAGE) || !asked_with(foreign, 1, DATA | ACCESS_FLAG)) bad("a write the page allows by now ends the game");
    for (int i = 0; i < 2; i++) {   // the page has no say in these: a writable page, one the tracker made read-only
        const uint8_t *at = i ? tracked : foreign;
        if (asked_with(at, 1, DATA | ALIGNMENT) || asked_with(at, 1, DATA | TAG) || asked_with(at, 1, INSTRUCTION | REFUSED)) bad("not a write the page refused: run again for ever");
        if (asked_with(at, 0, DATA | REFUSED)) bad("a read: the tracker refuses none");
    }
    if (is_writable((uintptr_t)tracked, &same)) bad("a page the tracker made read-only was given up for a fault that is not its own");
    nvn_dirty_remove_range(A); add_range(A, A_PAGES * pg); mprotect(in_pool, pg, PROT_READ);   // read-only, and not by the tracker
    if (asked_with(in_pool, 1, DATA | REFUSED)) bad("a page of a pool that somebody else made read-only: run again for ever");
    mprotect(in_pool, pg, PROT_READ | PROT_WRITE);
    for (int i = 0; i < 1000; i++) {   // one address, and each time the pool ended and came back before anybody looked
        if (!asked_with(in_pool, 1, DATA | REFUSED)) bad("again and again, the pool registered anew each time: a write the page allows by now ends the game");
        nvn_dirty_remove_range(A); add_range(A, A_PAGES * pg);
    }
    int times = 0; while (times < 100000 && asked_with(foreign, 1, DATA | NO_PAGE)) times++;   // its contents cannot be read back, say
    if (times == 100000) bad("a write that never goes through: run again for ever");
    if (times < 20) bad("a write the page allows by now ends the game");
    for (int i = 1; i < 1000; i++) if (!asked_with(foreign + 8 * (i & 1), 1, DATA | REFUSED)) bad("elsewhere: a write the page allows by now ends the game");   // that one address was given up, no other
    check_state(1); tear_down();
}

// ---- what Metal finds, and what the game and the renderer do meanwhile ----
static int protected_meanwhile, prepared_meanwhile;
static void *protect_open(void *unused) { (void)unused; nvn_dirty_protect(A + OPEN * pg, OPEN_PAGES * pg); set(&protected_meanwhile, 1); return NULL; }
static void *prepare_58(void *unused) { (void)unused; prep_write(A + 58 * pg, 1); set(&prepared_meanwhile, 1); return NULL; }
static void metals_view(void) {
    op_name = "a buffer made by Metal"; event = event_at = steps = written = 0;
    for (int pool = 0; pool < 3; pool++) {   // inside A; from A into its neighbour C; past the end of both, or of A: pages of nobody
        ask = A + 57 * pg; ask_len = (pool == 0 ? 10 : pool == 1 ? (NEIGHBOUR ? 20 : 13) : A_PAGES + C_PAGES - 57) * pg;
        set_up(); set(&protected_meanwhile, 0); set(&prepared_meanwhile, 0);
        size_t want = 0, read_only; mach_vm_address_t same;
        for (size_t i = 0; i < ask_len; i += pg) want += !is_writable((uintptr_t)ask + i, &same);
        void *window = nvn_dirty_map_begin(ask, ask_len, &read_only); pthread_t t[2];
        if (!want || read_only != want) bad("miscounted the pages that were read-only");
        if (!all_writable(ask, ask_len)) bad("a page is read-only while Metal makes its buffer");
        A[60 * pg + 5] ^= 1; A[OPEN * pg + 5] ^= 1;   // the game writes: to a page that was read-only, to one that was not
        if (pthread_create(&t[0], NULL, protect_open, NULL) || pthread_create(&t[1], NULL, prepare_58, NULL)) _exit(2);
        usleep(20000);
        if (get(&protected_meanwhile) || !all_writable(ask, ask_len)) bad("a page was set read-only while Metal made its buffer");
        if (get(&prepared_meanwhile)) bad("a page was given to a host write that goes unseen");
        nvn_dirty_map_end(window);
        for (int i = 0; i < 2; i++) pthread_join(t[i], NULL);
        for (int i = 57; i < 57 + (int)(ask_len / pg) && i < A_PAGES; i++) {
            int wrote = i == 58 || i == 60;   // the host write, the game's write
            if (nvn_dirty_since(A + i * pg, pg, stamp) != wrote) bad(wrote ? "a write went unseen" : "a page nobody wrote counts as written");
            if (is_writable((uintptr_t)A + i * pg, &same) != wrote) bad(wrote ? "a page that counts as written is read-only" : "a page is no longer read-only: the next write goes unseen");
        }
        check_state(0); tear_down();
    }
    size_t read_only = 1; nvn_dirty_map_end(nvn_dirty_map_begin(B, LARGE * pg, &read_only));   // in no range
    if (read_only) bad("miscounted the pages that were read-only");
    check_state(0);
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
static void *write_on(void *unused) {   // the game: to pages of the pool's, read-only or not, while it ends and comes back
    (void)unused; unsigned s = 104729; long n = 0; is_game = 1;
    for (; !get(&stop); n++) ((volatile uint8_t *)A)[((s = s * 1103515245u + 12345u) >> 16) % A_PAGES * pg + 9]++;
    return (void *)n;
}
static long random_moments(double seconds, long *finalized, long *writes) {
    pthread_t t[3], game; long n = 0; op_name = "four threads"; written = 0; event_at = 0; steps = 0; warm = 1;
    ask = A + 60 * pg; ask_len = 8 * pg; ends = A; ends_len = A_PAGES * pg; set_up();
    for (int i = 0; i < 3; i++) if (pthread_create(&t[i], NULL, ask_on, (void *)(uintptr_t)i)) _exit(2);
    if (pthread_create(&game, NULL, write_on, NULL)) _exit(2);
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
    void *k; pthread_join(game, &k); *writes = (long)k;
    check_state(1); tear_down();
    return n;
}

int main(void) {
    struct sigaction action; memset(&action, 0, sizeof action); action.sa_sigaction = on_signal; action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, NULL); sigaction(SIGBUS, &action, NULL);
    pg = (size_t)getpagesize();
    uint8_t *mem = mmap(NULL, (A_PAGES + C_PAGES + GAP + LARGE + 1 + 1) * pg, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) return 2;
    A = mem; B = A + (A_PAGES + C_PAGES + GAP) * pg; D = B + (LARGE + 1) * pg;   // B above A: the end of the slot's next pool, taken for A's, is past every span
    C = A + A_PAGES * pg - pg / 2;   // starts in the middle of A's last page
    mprotect(A, (A_PAGES + C_PAGES) * pg, PROT_READ | PROT_WRITE); mprotect(B, LARGE * pg, PROT_READ | PROT_WRITE); mprotect(D, pg, PROT_READ | PROT_WRITE);
    arrays = mmap(NULL, 2 * ARRAYS * pg, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    for (int i = 0; i < ARRAYS; i++) mprotect(arrays + (size_t)(2 * i) * pg, pg, PROT_READ | PROT_WRITE);
    add_range(D, pg); nvn_dirty_protect(D, pg); arrays_kept = arrays_used;
    metals_view();
    others_faults();
    long runs = every_moment(), finalized, writes, asked = random_moments(RANDOM_SECONDS, &finalized, &writes);
    printf("ok: %ld runs; %ld calls and %ld writes while the pool was finalized %ld times\n", runs, asked, writes, finalized);
    return 0;
}
