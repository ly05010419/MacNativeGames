/* The CPU time of every thread of this process over a span, by thread and by group, for "flag thread_cpu <seconds>"
   (threads.c; user 2026-12-11: "记录清楚 cpu gpu 各种成本 详细记录 … 很清楚 成本在哪"). Passive: two snapshots of
   task_threads (user + system time from THREAD_BASIC_INFO, the name and base priority from THREAD_EXTENDED_INFO), matched
   by thread id; nothing runs on the game's threads and the scheduler is not touched. A thread started in the span counts
   all of its time; one gone by its end is not counted (its time went with it; the first line says how many). describe()
   names the threads the caller knows (threads.c: the guest threads by entry, priority and core, as "game ..."); the
   others go by their own name, unnamed ones by their base priority. The lines start "[thread-cpu]": the totals (all, the
   game threads, the rest), the groups (threads of one name) from the busiest down, then the busiest threads.
   Tests: tests/test_thread_cpu.py (tests/thread_cpu_probe.c). The functions that use that time: the sampling profile
   below (cprof_*, "flag cpu_profile <seconds>"). */
#pragma once
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TCPU_MAX = 1024, TCPU_NAME = 96, TCPU_DETAIL = 48, TCPU_THREAD_ROWS = 40 };
typedef struct { uint64_t tid, cpu_ns; int prio, game; char group[TCPU_NAME], detail[TCPU_DETAIL]; } tcpu_row;
typedef struct { char name[TCPU_NAME]; uint64_t cpu_ns; int threads; } tcpu_group;
/* 1 when the caller knows this thread: its group ("game ..." for a game thread) and a detail; 0 to let it go by its name */
typedef int (*tcpu_describe_fn)(mach_port_t port, char *group, size_t gn, char *detail, size_t dn);

static inline int tcpu_read(mach_port_t th, tcpu_row *r, tcpu_describe_fn describe) {
    thread_identifier_info_data_t id; mach_msg_type_number_t c1 = THREAD_IDENTIFIER_INFO_COUNT;
    thread_basic_info_data_t bi; mach_msg_type_number_t c2 = THREAD_BASIC_INFO_COUNT;
    thread_extended_info_data_t xi; mach_msg_type_number_t c3 = THREAD_EXTENDED_INFO_COUNT;
    if (thread_info(th, THREAD_IDENTIFIER_INFO, (thread_info_t)&id, &c1) != KERN_SUCCESS ||
        thread_info(th, THREAD_BASIC_INFO, (thread_info_t)&bi, &c2) != KERN_SUCCESS) return 0;
    if (thread_info(th, THREAD_EXTENDED_INFO, (thread_info_t)&xi, &c3) != KERN_SUCCESS) memset(&xi, 0, sizeof xi);
    tcpu_row row = {.tid = id.thread_id,
                    .cpu_ns = ((uint64_t)bi.user_time.seconds + (uint64_t)bi.system_time.seconds) * 1000000000ull +
                              ((uint64_t)bi.user_time.microseconds + (uint64_t)bi.system_time.microseconds) * 1000ull,
                    .prio = xi.pth_priority};
    if (describe && describe(th, row.group, sizeof row.group, row.detail, sizeof row.detail)) row.game = !strncmp(row.group, "game ", 5);
    else if (xi.pth_name[0]) snprintf(row.group, sizeof row.group, "%s", xi.pth_name);
    else snprintf(row.group, sizeof row.group, "unnamed, priority %d", row.prio);
    *r = row;
    return 1;
}

/* The game's thread names come from the SDK's own accessors (threads.c): the byte offset of a one-load function,
   "ldr x0, [x<base>, #off]; ret" (LDR, 64-bit, unsigned offset), or -1 when the two words are other code. */
static inline int tcpu_ldr_ret(const uint32_t w[2], unsigned base) {
    if ((w[0] & 0xFFC003FFu) != (0xF9400000u | (base & 31u) << 5) || w[1] != 0xD65F03C0u) return -1;
    return (int)((w[0] >> 10 & 0xFFFu) * 8u);
}
/* 1 when w reads the TLR into x8: "mrs x8, tpidrro_el0", or the branch the rewriter puts in its place (its site list:
   tpidrro_r). */
static inline int tcpu_tlr_read(uint32_t w) { return w == 0xD53BD068u || (w & 0xFC000000u) == 0x14000000u; }
/* The length of the name in s[0..n): ended by a NUL, 1 to n - 1 printable ASCII characters; 0 otherwise. */
static inline size_t tcpu_name_ok(const char *s, size_t n) {
    size_t i = 0;
    while (i < n && s[i] >= 0x20 && s[i] <= 0x7e) i++;
    return i > 0 && i < n && s[i] == 0 ? i : 0;
}

/* Every thread of this process now; -1 when task_threads fails. */
static inline int tcpu_snapshot(tcpu_row *rows, int max, tcpu_describe_fn describe) {
    thread_act_array_t th = NULL; mach_msg_type_number_t nth = 0;
    if (task_threads(mach_task_self(), &th, &nth) != KERN_SUCCESS || !th) return -1;
    int n = 0;
    for (mach_msg_type_number_t i = 0; i < nth; i++) {
        if (n < max && tcpu_read(th[i], &rows[n], describe)) n++;
        mach_port_deallocate(mach_task_self(), th[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)th, nth * sizeof *th);
    return n;
}

/* out[i]: after[i] with the CPU time it spent since before (all of it when before did not have it). */
static inline void tcpu_spent(const tcpu_row *before, int nb, const tcpu_row *after, int na, tcpu_row *out, int *fresh, int *gone) {
    *fresh = *gone = 0;
    for (int i = 0; i < na; i++) {
        int k = 0;
        while (k < nb && before[k].tid != after[i].tid) k++;
        out[i] = after[i];
        if (k == nb) ++*fresh;
        else out[i].cpu_ns = after[i].cpu_ns >= before[k].cpu_ns ? after[i].cpu_ns - before[k].cpu_ns : 0;
    }
    for (int k = 0; k < nb; k++) {
        int i = 0;
        while (i < na && after[i].tid != before[k].tid) i++;
        if (i == na) ++*gone;
    }
}

static inline int tcpu_group_desc(const void *x, const void *y) {
    uint64_t a = ((const tcpu_group *)x)->cpu_ns, b = ((const tcpu_group *)y)->cpu_ns;
    return a < b ? 1 : a > b ? -1 : 0;
}
static inline int tcpu_row_desc(const void *x, const void *y) {
    uint64_t a = ((const tcpu_row *)x)->cpu_ns, b = ((const tcpu_row *)y)->cpu_ns;
    return a < b ? 1 : a > b ? -1 : 0;
}

/* The threads of spent[] summed by group name, busiest first; returns the number of groups. */
static inline int tcpu_groups(const tcpu_row *spent, int n, tcpu_group *groups) {
    int ng = 0;
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (k < ng && strcmp(groups[k].name, spent[i].group)) k++;
        if (k == ng) { memcpy(groups[ng].name, spent[i].group, sizeof groups[ng].name); groups[ng].cpu_ns = 0; groups[ng++].threads = 0; }
        groups[k].cpu_ns += spent[i].cpu_ns; groups[k].threads++;
    }
    qsort(groups, (size_t)ng, sizeof *groups, tcpu_group_desc);
    return ng;
}

static inline void tcpu_print(FILE *f, const tcpu_row *spent, int n, const tcpu_group *groups, int ng, double span_s) {
    for (int k = 0; k < ng && groups[k].cpu_ns / 1e9 >= span_s * 0.002; k++)
        fprintf(f, "[thread-cpu] group %6.3f cores %8.3f s %3d thread%s: %s\n", groups[k].cpu_ns / 1e9 / span_s,
                groups[k].cpu_ns / 1e9, groups[k].threads, groups[k].threads == 1 ? "" : "s", groups[k].name);
    for (int i = 0; i < n && i < TCPU_THREAD_ROWS && spent[i].cpu_ns / 1e9 >= span_s * 0.002; i++)
        fprintf(f, "[thread-cpu] thread %6.3f cores %8.3f s id %llu: %s%s%s%s\n", spent[i].cpu_ns / 1e9 / span_s,
                spent[i].cpu_ns / 1e9, (unsigned long long)spent[i].tid, spent[i].group, spent[i].detail[0] ? " (" : "",
                spent[i].detail, spent[i].detail[0] ? ")" : "");
}

/* The report of the span between two snapshots (span_s: the wall time between them). */
static inline void tcpu_report(FILE *f, const tcpu_row *before, int nb, const tcpu_row *after, int na, double span_s) {
    tcpu_row *spent = (tcpu_row *)calloc((size_t)(na ? na : 1), sizeof *spent);
    tcpu_group *groups = (tcpu_group *)calloc((size_t)(na ? na : 1), sizeof *groups);
    if (!spent || !groups || span_s <= 0) { fputs("[thread-cpu] no memory or no span\n", f); free(spent); free(groups); return; }
    int fresh, gone; uint64_t all = 0, game = 0;
    tcpu_spent(before, nb, after, na, spent, &fresh, &gone);
    for (int i = 0; i < na; i++) { all += spent[i].cpu_ns; if (spent[i].game) game += spent[i].cpu_ns; }
    fprintf(f, "[thread-cpu] over %.3f s: all threads %.3f s CPU = %.3f cores; game threads %.3f s = %.3f cores; "
               "the rest %.3f s = %.3f cores; %d threads, %d new in the span, %d gone (their time not counted)\n",
            span_s, all / 1e9, all / 1e9 / span_s, game / 1e9, game / 1e9 / span_s, (all - game) / 1e9,
            (all - game) / 1e9 / span_s, na, fresh, gone);
    int ng = tcpu_groups(spent, na, groups);
    qsort(spent, (size_t)na, sizeof *spent, tcpu_row_desc);
    tcpu_print(f, spent, na, groups, ng, span_s);
    free(spent); free(groups);
}

/* ---------- The functions that use the CPU: a sampling profile for "flag cpu_profile <seconds>" (threads.c) ----------
   Apple's sample(1) does not see these threads: over one span of the same run it found the game's worker threads, our
   replay and encode threads and the Presentation Thread on a core in 0-1 % of its samples (ModuleSystemWorker4: 925 of
   929 in __psynch_cvwait) while their exact times were 0.1-0.3 cores each (2026-12-11, TotK 1.4.3 and the NS2 Edition
   at 4K). So the process samples itself, as Sentry's profiler does (SentryBacktrace.cpp): every round a helper thread
   looks at each thread of the task; one whose run state is TH_STATE_RUNNING (on a core, or ready for one) is stopped
   (thread_suspend returns once it is off its core), its registers read, its frame records walked, and it is resumed.
   While a thread is stopped nothing runs that can take a lock (no malloc, dladdr, pthread_*_np or stdio: the thread may
   hold it): the frames are read with vm_read_overwrite (a bad pointer ends the walk instead of faulting; KSCrash reads
   memory so; <mach/mach.h> has it on iOS too) into a table made before. A record may point down or far up where a thread runs host code for the game
   (hle_stack.S links the host stack's first record to the guest frame below), so CPROF_JUMPS such steps are allowed.
   The rounds are interval apart on average, each at a random point of [interval / 2, 3 interval / 2) after the last (a
   fixed step would see a frame's work at the same few moments of every frame), and the sampler waits for it by reading
   the clock, not on a timer: its own timer interrupts fire the other threads' timers that are due (their leeway cut
   short), so a thread that sleeps on a timer wakes when the sampler does and is found running too often (probe, M6,
   2026-12-11: a thread busy 0.40 cores, a millisecond on and a usleep(1000) off, sampled as 0.48-0.57 cores with the
   sampler on nanosleep or a real-time timer; 0.39-0.44 with it reading the clock, or with the thread woken by a
   semaphore instead). So the sampler keeps one core busy (the first line says how much); wait = CPROF_SLEEP uses
   nanosleep instead, for a comparison. A sample stands for span / rounds of its thread's time; the report sets their sum against the thread's exact time over the same span (thread_basic_info), so
   a group its samples do not cover shows it (a thread ready but kept off a core counts as on one; one that blocks
   between the look and the stop is sampled in its wait). A sampled thread waits some 30-50 us per round. Frames are
   named after the span (cprof_name_fn): code in an image by dladdr (the nearest symbol: the system's libraries keep only
   their exported ones), the game's by where() as module+offset, summed by module. A symbol dladdr gives from another
   section than the address is not its function: such code goes by its section, as image`(__stubs) for the jumps into
   other libraries (2026-12-11: the game program's __stubs came out as the 36-byte compiler-rt function before them,
   __isPlatformOrVariantPlatformVersionAtLeast.cold.1, 1.9-2.6 % of the replay thread and 0.5-1.5 % of the encode stage);
   so does code outside __text that dladdr gives no symbol for (what lies before __stubs is the toolchain's choice).
   Tests: tests/test_cpu_profile.py (tests/cpu_profile_probe.c). */
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <time.h>

enum { CPROF_DEPTH = 24, CPROF_STACKS = 1 << 18, CPROF_THREADS = 1024, CPROF_JUMPS = 4, CPROF_REFRESH = 50,
       CPROF_FUNCTIONS = 12, CPROF_SYMBOLS = 1 << 20 };
#define CPROF_ADDR 0x0000ffffffffffffull   /* the pointer-authentication bits off a return address */
#define CPROF_FAR (16ull << 20)            /* a record further up than this is on another stack */
typedef struct { uint32_t count; uint16_t slot, depth; uintptr_t pc[CPROF_DEPTH]; } cprof_stack;
enum { CPROF_SPIN = 0, CPROF_SLEEP = 1 };   /* how the sampler waits for its next round */
typedef struct {
    cprof_stack *stacks;                                                            /* CPROF_STACKS, by hash */
    uint64_t tid[CPROF_THREADS], samples[CPROF_THREADS]; int nslots;                /* each thread sampled */
    mach_port_t port[CPROF_THREADS]; uint64_t port_tid[CPROF_THREADS]; int nports;  /* the task's threads now */
    mach_port_t self; int wait;
    uint64_t rounds, dropped, unstopped, span_ns, sampler_ns, interval_ns, random;
} cprof_t;
/* Names pc (a return address when ret: the call before it is looked up). frame: its text in the stacks file; func: the
   name its samples are summed by (its function, or the module for the game's code); returns where that starts. */
typedef uintptr_t (*cprof_name_fn)(uintptr_t pc, int ret, char *frame, size_t fn, char *func, size_t un);
typedef void (*cprof_where_fn)(uint64_t pc, char *out, size_t n);   /* code in no image: "module+0x..." */

static inline uint64_t cprof_now_ns(void) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return mach_absolute_time() * tb.numer / tb.denom;
}
static inline uint64_t cprof_cpu_ns(mach_port_t th) {
    thread_basic_info_data_t bi; mach_msg_type_number_t c = THREAD_BASIC_INFO_COUNT;
    if (thread_info(th, THREAD_BASIC_INFO, (thread_info_t)&bi, &c) != KERN_SUCCESS) return 0;
    return ((uint64_t)bi.user_time.seconds + (uint64_t)bi.system_time.seconds) * 1000000000ull +
           ((uint64_t)bi.user_time.microseconds + (uint64_t)bi.system_time.microseconds) * 1000ull;
}
static inline uint64_t cprof_mix(uint64_t x) {
    x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ull;
    return x ^ x >> 33;
}

/* The return addresses of the frame records from fp up, after the n that pcs holds; the first record's is left out when
   it is lr (already in pcs: the function stopped in made its record and has not called since). A recursion repeats one
   return address from record to record: all are kept. Takes no lock and allocates nothing. */
static inline int cprof_frames(uintptr_t fp, uintptr_t *pcs, int n, int max, uintptr_t lr) {
    for (int jumps = 0, first = 1; n < max && fp && !(fp & 7); first = 0) {
        uintptr_t f[2]; vm_size_t got = 0;
        if (vm_read_overwrite(mach_task_self(), (vm_address_t)fp, sizeof f, (vm_address_t)f, &got) != KERN_SUCCESS ||
            got != sizeof f) break;
        uintptr_t ret = f[1] & CPROF_ADDR;
        if (!ret) break;
        if (!first || ret != lr) pcs[n++] = ret;
        if (f[0] == fp || ((f[0] < fp || f[0] - fp > CPROF_FAR) && ++jumps > CPROF_JUMPS)) break;
        fp = f[0];
    }
    return n;
}
/* One thread stopped for its stack: its pc, its lr, then its frame records; 0 when it could not be stopped. The lr is
   the caller of a function stopped before its record is made or that makes none; in one that has called since, the
   function itself again (it is kept: the caller of a leaf without a record would be lost otherwise). */
static inline int cprof_walk(mach_port_t th, uintptr_t *pcs, int max) {
    if (thread_suspend(th) != KERN_SUCCESS) return 0;
    arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT; int n = 0;
    if (thread_get_state(th, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt) == KERN_SUCCESS) {
        pcs[n++] = (uintptr_t)arm_thread_state64_get_pc(st) & CPROF_ADDR;
        uintptr_t lr = (uintptr_t)arm_thread_state64_get_lr(st) & CPROF_ADDR;
        if (lr && lr != pcs[0] && n < max) pcs[n++] = lr;
        else lr = 0;
        n = cprof_frames((uintptr_t)arm_thread_state64_get_fp(st), pcs, n, max, lr);
    }
    thread_resume(th);
    return n;
}

static inline cprof_t *cprof_new(uint64_t interval_ns) {
    cprof_t *p = (cprof_t *)calloc(1, sizeof *p);
    if (p && !(p->stacks = (cprof_stack *)calloc(CPROF_STACKS, sizeof *p->stacks))) { free(p); p = NULL; }
    if (p) { p->interval_ns = interval_ns ? interval_ns : 1; p->random = 0x9e3779b97f4a7c15ull; }
    return p;
}
static inline void cprof_free(cprof_t *p) { if (p) { free(p->stacks); free(p); } }
/* The task's threads now (every CPROF_REFRESH rounds), the sampling thread left out. */
static inline void cprof_threads(cprof_t *p) {
    for (int i = 0; i < p->nports; i++) mach_port_deallocate(mach_task_self(), p->port[i]);
    p->nports = 0;
    thread_act_array_t th = NULL; mach_msg_type_number_t nth = 0;
    if (task_threads(mach_task_self(), &th, &nth) != KERN_SUCCESS || !th) return;
    for (mach_msg_type_number_t i = 0; i < nth; i++) {
        thread_identifier_info_data_t id; mach_msg_type_number_t c = THREAD_IDENTIFIER_INFO_COUNT;
        if (p->nports < CPROF_THREADS && th[i] != p->self &&
            thread_info(th[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&id, &c) == KERN_SUCCESS) {
            p->port[p->nports] = th[i]; p->port_tid[p->nports++] = id.thread_id;
        } else mach_port_deallocate(mach_task_self(), th[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)th, nth * sizeof *th);
}
static inline int cprof_slot(cprof_t *p, uint64_t tid) {
    for (int i = 0; i < p->nslots; i++) if (p->tid[i] == tid) return i;
    if (p->nslots == CPROF_THREADS) return -1;
    p->tid[p->nslots] = tid;
    return p->nslots++;
}
static inline void cprof_add(cprof_t *p, int slot, const uintptr_t *pcs, int n) {
    uint64_t h = 0xcbf29ce484222325ull ^ (uint64_t)slot;
    for (int i = 0; i < n; i++) h = (h ^ pcs[i]) * 0x100000001b3ull;
    h = cprof_mix(h);
    for (uint32_t k = 0; k < 64; k++) {
        cprof_stack *s = &p->stacks[(h + k) & (CPROF_STACKS - 1)];
        if (!s->count) { s->slot = (uint16_t)slot; s->depth = (uint16_t)n; memcpy(s->pc, pcs, (size_t)n * sizeof *pcs); }
        else if (s->slot != slot || s->depth != n || memcmp(s->pc, pcs, (size_t)n * sizeof *pcs)) continue;
        s->count++;
        return;
    }
    p->dropped++;
}
static inline void cprof_round(cprof_t *p) {
    if (!(p->rounds % CPROF_REFRESH)) cprof_threads(p);
    for (int i = 0; i < p->nports; i++) {
        thread_basic_info_data_t bi; mach_msg_type_number_t c = THREAD_BASIC_INFO_COUNT;
        if (thread_info(p->port[i], THREAD_BASIC_INFO, (thread_info_t)&bi, &c) != KERN_SUCCESS ||
            bi.run_state != TH_STATE_RUNNING || bi.suspend_count || (bi.flags & TH_FLAGS_IDLE)) continue;
        uintptr_t pcs[CPROF_DEPTH];
        int n = cprof_walk(p->port[i], pcs, CPROF_DEPTH), slot = n > 0 ? cprof_slot(p, p->port_tid[i]) : -1;
        if (n <= 0) p->unstopped++;
        else if (slot < 0) p->dropped++;
        else { p->samples[slot]++; cprof_add(p, slot, pcs, n); }
    }
    p->rounds++;
}
static inline uint64_t cprof_step(cprof_t *p) {   /* [interval / 2, 3 interval / 2): xorshift64 */
    uint64_t x = p->random;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    p->random = x;
    return p->interval_ns / 2 + x % p->interval_ns;
}
/* Rounds for seconds on the calling thread (one late is not made up), waiting by wait (CPROF_SPIN or CPROF_SLEEP). */
static inline void cprof_run(cprof_t *p, double seconds, int wait) {
    p->self = mach_thread_self(); p->wait = wait;
    uint64_t c0 = cprof_cpu_ns(p->self), t0 = cprof_now_ns(), end = t0 + (uint64_t)(seconds * 1e9), next = t0;
    for (uint64_t now = t0; now < end;) {
        cprof_round(p);
        next += cprof_step(p); now = cprof_now_ns();
        if (next <= now) next = now;
        else if (wait == CPROF_SPIN) while ((now = cprof_now_ns()) < next) {}
        else {
            struct timespec ts = {(time_t)((next - now) / 1000000000ull), (long)((next - now) % 1000000000ull)};
            nanosleep(&ts, NULL); now = cprof_now_ns();
        }
    }
    p->span_ns = cprof_now_ns() - t0;
    p->sampler_ns = cprof_cpu_ns(p->self) - c0;
    for (int i = 0; i < p->nports; i++) mach_port_deallocate(mach_task_self(), p->port[i]);
    p->nports = 0;
    mach_port_deallocate(mach_task_self(), p->self);
}

/* The section of the image whose mach header is at base (dladdr's dli_fbase) that holds pc: its start and end where the
   image is loaded, and its name. 0 when no section does. */
static inline int cprof_section(const void *base, uintptr_t pc, uintptr_t *start, uintptr_t *end, char *name, size_t n) {
    const struct mach_header_64 *h = (const struct mach_header_64 *)base;
    if (!h || h->magic != MH_MAGIC_64) return 0;
    const struct load_command *lc = (const struct load_command *)(h + 1);
    intptr_t slide = 0;
    int text = 0;
    for (uint32_t i = 0; i < h->ncmds && !text; i++, lc = (const struct load_command *)((const char *)lc + lc->cmdsize))
        if (lc->cmd == LC_SEGMENT_64 && !strncmp(((const struct segment_command_64 *)lc)->segname, "__TEXT", 16)) {
            slide = (intptr_t)base - (intptr_t)((const struct segment_command_64 *)lc)->vmaddr;
            text = 1;
        }
    if (!text) return 0;
    lc = (const struct load_command *)(h + 1);
    for (uint32_t i = 0; i < h->ncmds; i++, lc = (const struct load_command *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd != LC_SEGMENT_64) continue;
        const struct segment_command_64 *sg = (const struct segment_command_64 *)lc;
        const struct section_64 *s = (const struct section_64 *)(sg + 1);
        for (uint32_t k = 0; k < sg->nsects; k++, s++) {
            uintptr_t a = (uintptr_t)((intptr_t)s->addr + slide);
            if (pc >= a && pc - a < s->size) {
                *start = a; *end = a + (uintptr_t)s->size;
                snprintf(name, n, "%.16s", s->sectname);
                return 1;
            }
        }
    }
    return 0;
}

/* A name for pc: in an image, "image`symbol" (dladdr: the executable's local symbols too) or "image+0x..."; elsewhere
   what where() says ("main+0x1234", summed as "game code in main"). Code whose nearest symbol lies in another section
   (the __stubs), or that has none outside __text, goes by its section, "image`(__stubs)". */
static inline uintptr_t cprof_name_with(uintptr_t pc, int ret, char *frame, size_t fn, char *func, size_t un,
                                        cprof_where_fn where) {
    Dl_info di;
    uintptr_t code = ret ? pc - 1 : pc;   /* a return address may start the next function */
    if (dladdr((void *)code, &di) && di.dli_fname) {
        const char *image = strrchr(di.dli_fname, '/');
        image = image ? image + 1 : di.dli_fname;
        uintptr_t s0, s1;
        char sect[24];
        int sym = di.dli_sname && di.dli_saddr;
        /* the symbol is of another section, or there is none and the code is not in __text (2026-12-11, CI's toolchain
           put no function before __stubs: dladdr gave no symbol and the jumps came out as image+0x2f58) */
        if (cprof_section(di.dli_fbase, code, &s0, &s1, sect, sizeof sect) &&
            (sym ? (uintptr_t)di.dli_saddr < s0 || (uintptr_t)di.dli_saddr >= s1 : strcmp(sect, "__text") != 0)) {
            snprintf(frame, fn, "%s`(%s)", image, sect); snprintf(func, un, "%s`(%s)", image, sect);
            return s0;
        }
        if (sym) {
            snprintf(frame, fn, "%s`%s", image, di.dli_sname); snprintf(func, un, "%s`%s", image, di.dli_sname);
            return (uintptr_t)di.dli_saddr;
        }
        snprintf(frame, fn, "%s+%#lx", image, (unsigned long)(pc - (uintptr_t)di.dli_fbase));
        snprintf(func, un, "%s", image);
        return (uintptr_t)di.dli_fbase;
    }
    char at[96] = "";
    if (where) where(pc, at, sizeof at);
    const char *plus = strrchr(at, '+');
    snprintf(frame, fn, "%s", at[0] ? at : "?");
    if (!plus || plus == at) { snprintf(func, un, "code in no image"); return 1; }
    snprintf(func, un, "game code in %.*s", (int)(plus - at), at);
    return pc - (uintptr_t)strtoull(plus + 1, NULL, 16);
}

typedef struct { uintptr_t key, start; char *frame, *func; } cprof_sym;
typedef struct { int group; uintptr_t start; const char *func; uint64_t count; } cprof_leaf;
static inline const cprof_sym *cprof_name(cprof_sym *syms, size_t cap, uintptr_t pc, int ret, cprof_name_fn name) {
    uintptr_t key = pc | (ret ? 1u : 0u);   /* code is 4-byte aligned */
    for (size_t k = 0, h = (size_t)cprof_mix(key); k < cap; k++) {
        cprof_sym *s = &syms[(h + k) & (cap - 1)];
        if (s->frame && s->key == key) return s;
        if (s->frame) continue;
        char frame[192] = "", func[160] = "";
        uintptr_t start = name(pc, ret, frame, sizeof frame, func, sizeof func);
        char *fr = strdup(frame[0] ? frame : "?"), *fu = strdup(func[0] ? func : "?");
        if (!fr || !fu) { free(fr); free(fu); return NULL; }
        for (char *c = fr; *c; c++) if (*c == ';' || *c == '\n') *c = ',';   /* the stacks file parts frames with ';' */
        *s = (cprof_sym){key, start, fr, fu};
        return s;
    }
    return NULL;
}
static inline int cprof_leaf_by_start(const void *x, const void *y) {
    const cprof_leaf *a = (const cprof_leaf *)x, *b = (const cprof_leaf *)y;
    if (a->group != b->group) return a->group < b->group ? -1 : 1;
    if (a->start != b->start) return a->start < b->start ? -1 : 1;
    return strcmp(a->func, b->func);
}
static inline int cprof_leaf_by_count(const void *x, const void *y) {
    const cprof_leaf *a = (const cprof_leaf *)x, *b = (const cprof_leaf *)y;
    if (a->group != b->group) return a->group < b->group ? -1 : 1;
    return a->count < b->count ? 1 : a->count > b->count ? -1 : 0;
}
static inline void cprof_put(FILE *f, const char *s) { for (; *s; s++) fputc(*s == ';' || *s == '\n' ? ',' : *s, f); }

/* Each sampled thread's group (-1: gone by the end; groups from tcpu_groups) and each group's samples. */
static inline void cprof_tally(const cprof_t *p, const tcpu_row *spent, int na, const tcpu_group *groups, int ng,
                               int *group_of, uint64_t *sampled, uint64_t *all, uint64_t *gone) {
    *all = *gone = 0;
    for (int s = 0; s < p->nslots; s++) {
        group_of[s] = -1;
        for (int i = 0; i < na && group_of[s] < 0; i++) {
            if (spent[i].tid != p->tid[s]) continue;
            for (int g = 0; g < ng; g++) if (!strcmp(groups[g].name, spent[i].group)) { group_of[s] = g; break; }
        }
        if (group_of[s] >= 0) sampled[group_of[s]] += p->samples[s];
        else *gone += p->samples[s];
        *all += p->samples[s];
    }
}
/* The samples of each group summed by the function they were in (the stack's first frame), the most first. */
static inline size_t cprof_leaves(const cprof_t *p, const int *group_of, cprof_sym *syms, size_t cap, cprof_name_fn name,
                                  cprof_leaf *leaves) {
    size_t nl = 0, merged = 0;
    for (size_t i = 0; i < CPROF_STACKS; i++) {
        const cprof_stack *st = &p->stacks[i];
        if (!st->count) continue;
        const cprof_sym *s = cprof_name(syms, cap, st->pc[0], 0, name);
        leaves[nl++] = (cprof_leaf){group_of[st->slot], s ? s->start : st->pc[0], s ? s->func : "?", st->count};
    }
    qsort(leaves, nl, sizeof *leaves, cprof_leaf_by_start);
    for (size_t i = 0; i < nl; i++) {
        if (merged && !cprof_leaf_by_start(&leaves[merged - 1], &leaves[i])) leaves[merged - 1].count += leaves[i].count;
        else leaves[merged++] = leaves[i];
    }
    qsort(leaves, merged, sizeof *leaves, cprof_leaf_by_count);
    return merged;
}
static inline void cprof_print(FILE *f, const tcpu_group *groups, int ng, const uint64_t *sampled,
                               const cprof_leaf *leaves, size_t nl, double span, double per) {
    for (int g = 0; g < ng; g++) {
        double exact = groups[g].cpu_ns / 1e9 / span, est = (double)sampled[g] * per / span;
        if (exact < 0.002 && est < 0.002) continue;
        fprintf(f, "[cpu-profile] group %6.3f cores, sampled %6.3f cores (%3.0f%%), %3d thread%s: %s\n", exact, est,
                exact > 0 ? 100 * est / exact : 0, groups[g].threads, groups[g].threads == 1 ? "" : "s", groups[g].name);
        int shown = 0;
        for (size_t i = 0; i < nl && shown < CPROF_FUNCTIONS; i++) {
            if (leaves[i].group != g) continue;
            double share = 100.0 * (double)leaves[i].count / (double)sampled[g];
            if (share < 1) break;
            fprintf(f, "[cpu-profile]   %5.1f%% %s\n", share, leaves[i].func);
            shown++;
        }
    }
}
/* Every stack in the folded form flame graph tools read: "thread group;root frame;...;leaf frame samples". */
static inline void cprof_write_stacks(FILE *f, const cprof_t *p, const tcpu_group *groups, int ng, const int *group_of,
                                      const uint64_t *sampled, cprof_sym *syms, size_t cap, cprof_name_fn name,
                                      double span, double per) {
    fprintf(f, "# cpu-profile over %.3f s, a round every %.3f ms on average (%llu rounds); a sample stands for that much "
               "of its thread's time. A line: thread group;root frame;...;leaf frame samples; the frames past the "
               "leaf are return addresses.\n", span, per * 1e3, (unsigned long long)p->rounds);
    for (int g = 0; g < ng; g++)
        fprintf(f, "# group %.6f s CPU, %llu samples: %s\n", groups[g].cpu_ns / 1e9, (unsigned long long)sampled[g],
                groups[g].name);
    for (size_t i = 0; i < CPROF_STACKS; i++) {
        const cprof_stack *st = &p->stacks[i];
        if (!st->count) continue;
        int g = group_of[st->slot];
        cprof_put(f, g >= 0 ? groups[g].name : "thread gone by the end");
        for (int d = st->depth - 1; d >= 0; d--) {
            const cprof_sym *s = cprof_name(syms, cap, st->pc[d], d > 0, name);
            fputc(';', f); fputs(s ? s->frame : "?", f);
        }
        fprintf(f, " %u\n", st->count);
    }
}
/* The report ("[cpu-profile]" lines to f): the totals, then each thread group (thread_cpu's) with its exact time, the
   time its samples stand for and the functions they were in by share; every stack to stacks when given. */
static inline void cprof_report(FILE *f, FILE *stacks, const cprof_t *p, const tcpu_row *before, int nb,
                                const tcpu_row *after, int na, cprof_name_fn name) {
    size_t nstacks = 0, frames = 0, cap = 1024, rows = (size_t)(na > 0 ? na : 1);
    for (size_t i = 0; i < CPROF_STACKS; i++) if (p->stacks[i].count) { nstacks++; frames += p->stacks[i].depth; }
    while (cap < 2 * frames && cap < CPROF_SYMBOLS) cap <<= 1;
    tcpu_row *spent = (tcpu_row *)calloc(rows, sizeof *spent);
    tcpu_group *groups = (tcpu_group *)calloc(rows, sizeof *groups);
    uint64_t *sampled = (uint64_t *)calloc(rows, sizeof *sampled);
    int *group_of = (int *)calloc(CPROF_THREADS, sizeof *group_of);
    cprof_sym *syms = (cprof_sym *)calloc(cap, sizeof *syms);
    cprof_leaf *leaves = (cprof_leaf *)calloc(nstacks ? nstacks : 1, sizeof *leaves);
    double span = p->span_ns / 1e9, per = p->rounds ? span / (double)p->rounds : 0;
    if (spent && groups && sampled && group_of && syms && leaves && span > 0) {
        int fresh, gone_threads; uint64_t all, gone, exact = 0;
        tcpu_spent(before, nb, after, na, spent, &fresh, &gone_threads);
        for (int i = 0; i < na; i++) exact += spent[i].cpu_ns;
        int ng = tcpu_groups(spent, na, groups);
        cprof_tally(p, spent, na, groups, ng, group_of, sampled, &all, &gone);
        size_t nl = cprof_leaves(p, group_of, syms, cap, name, leaves);
        fprintf(f, "[cpu-profile] over %.3f s, a round every %.2f ms on average (%llu rounds): all threads %.3f cores, "
                   "sampled %.3f cores in %llu samples, %zu stacks; the sampler %.3f cores (%s); %llu samples not "
                   "kept (table full), %llu threads not stopped, %llu samples of threads gone by the end\n", span,
                per * 1e3, (unsigned long long)p->rounds, exact / 1e9 / span, (double)all * per / span,
                (unsigned long long)all, nstacks, p->sampler_ns / 1e9 / span,
                p->wait == CPROF_SPIN ? "waits reading the clock" : "waits on a timer: timer sleepers over-counted",
                (unsigned long long)p->dropped, (unsigned long long)p->unstopped, (unsigned long long)gone);
        cprof_print(f, groups, ng, sampled, leaves, nl, span, per);
        if (stacks) cprof_write_stacks(stacks, p, groups, ng, group_of, sampled, syms, cap, name, span, per);
    } else fputs("[cpu-profile] no memory or no span for the report\n", f);
    for (size_t i = 0; syms && i < cap; i++) { free(syms[i].frame); free(syms[i].func); }
    free(spent); free(groups); free(sampled); free(group_of); free(syms); free(leaves);
}
