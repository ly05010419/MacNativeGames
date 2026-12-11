/* The CPU time of every thread of this process over a span, by thread and by group, for "flag thread_cpu <seconds>"
   (threads.c; user 2026-12-11: "记录清楚 cpu gpu 各种成本 详细记录 … 很清楚 成本在哪"). Passive: two snapshots of
   task_threads (user + system time from THREAD_BASIC_INFO, the name and base priority from THREAD_EXTENDED_INFO), matched
   by thread id; nothing runs on the game's threads and the scheduler is not touched. A thread started in the span counts
   all of its time; one gone by its end is not counted (its time went with it; the first line says how many). describe()
   names the threads the caller knows (threads.c: the guest threads by entry, priority and core, as "game ..."); the
   others go by their own name, unnamed ones by their base priority. The lines start "[thread-cpu]": the totals (all, the
   game threads, the rest), the groups (threads of one name) from the busiest down, then the busiest threads.
   Tests: tests/test_thread_cpu.py (tests/thread_cpu_probe.c). */
#pragma once
#include <mach/mach.h>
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
