/* Where a guest's stack + heap block and its alias region go in the host's address space, and what holds that space.

   The guest uses host addresses directly, so both must lie below the guest's limit (2^39). On macOS 27 the space there
   is one window: the shared region fills 0x2_E800_0000..0xF_C000_0000, a 385 GiB guard 0xF_C000_0000..0x70_0000_0000,
   and before main libmalloc reserves 24 GiB of 0x70_0000_0000..2^39 at a random place (malloc's own blocks are carved
   from it) and puts a 4 MiB small region at another; vmmap does not list the 24 GiB range. A plain C program has the
   same map (macOS 27.2.1, 2026-12-13). So about 40 GiB is free there, in two or three pieces whose sizes change at
   every start.

   Horizon itself shuffles the order of a process's alias, heap and stack regions (Atmosphère's mesosphère,
   KPageTableBase::InitializeForProcess: "If aslr is enabled, randomize the current region order"), so a game takes the
   alias region below its heap as well as above it. guest_place_apart puts the alias region above the block whenever
   some size from want down to least fits there, as the runtimes always did, and below it only when none does. Keeping
   it above failed on 4 of 300 real maps once Pokopia's application pool grew by 1016 MiB for bigger output sizes
   (601bb230: the block went from 10.75 to 11.74 GiB), and on one real Pokopia start (pkp-zoom-27); with either order
   all 300 placed.

   The runtime's GetInfo (the ASLR region) and QueryMemory (the host's space between the two) take either order through
   guest_first and guest_between. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#endif

typedef struct { uint64_t start, end; } GuestGap;
#define GUEST_GAP_ALIGN (2ULL << 20)
enum { GUEST_ALIAS_EITHER, GUEST_ALIAS_ABOVE, GUEST_ALIAS_BELOW };   /* BELOW alone: tests (TOTK_MEM_PLACE=below) */

static inline uint64_t guest_align_up(uint64_t v) { return (v + GUEST_GAP_ALIGN - 1) & ~(GUEST_GAP_ALIGN - 1); }

/* The lower of the two blocks (the start of the guest's ASLR region): either order. */
static inline uintptr_t guest_first(const void *low, const void *alias) {
    return alias && (uintptr_t)alias < (uintptr_t)low ? (uintptr_t)alias : (uintptr_t)low;
}

/* The host's space between the block [low, low + low_size) and the alias region [alias, alias + alias_size), in either
   order: 1 and its extent when addr is in it. */
static inline int guest_between(uint64_t addr, uint64_t low, uint64_t low_size, uint64_t alias, uint64_t alias_size,
                                uint64_t *base, uint64_t *size) {
    int above = alias >= low + low_size;
    uint64_t lo = above ? low + low_size : alias + alias_size, hi = above ? alias : low;
    if (addr < lo || addr >= hi) return 0;
    *base = lo; *size = hi - lo;
    return 1;
}

/* A place for `low` bytes and `alias` bytes, apart, in the gaps (ascending, not overlapping), with the alias region
   above the block (GUEST_ALIAS_ABOVE: the block at the start of the lowest gap that allows it) or below it
   (GUEST_ALIAS_BELOW: the block at the end of its gap). 1 and both starts (2 MiB aligned), or 0. */
static inline int guest_plan_apart(const GuestGap *gap, unsigned n, uint64_t low, uint64_t alias, int order,
                                   uint64_t *low_at, uint64_t *alias_at) {
    for (unsigned i = 0; order == GUEST_ALIAS_ABOVE && i < n; i++) {
        uint64_t l = guest_align_up(gap[i].start);
        if (l > gap[i].end || gap[i].end - l < low) continue;
        for (unsigned j = i; j < n; j++) {
            uint64_t a = guest_align_up(j == i ? l + low : gap[j].start);
            if (a <= gap[j].end && gap[j].end - a >= alias) { *low_at = l; *alias_at = a; return 1; }
        }
    }
    for (unsigned i = 0; order == GUEST_ALIAS_BELOW && i < n; i++) {
        if (gap[i].end < low) continue;
        uint64_t l = (gap[i].end - low) & ~(GUEST_GAP_ALIGN - 1);
        if (l < gap[i].start) continue;
        for (unsigned j = i + 1; j-- > 0;) {
            uint64_t a = guest_align_up(gap[j].start), e = j == i ? l : gap[j].end;
            if (a <= e && e - a >= alias) { *low_at = l; *alias_at = a; return 1; }
        }
    }
    return 0;
}

/* The largest alias region from want down to least, `step` at a time, that guest_plan_apart places in the given order;
   GUEST_ALIAS_EITHER: above at any of those sizes first, below only when no size fits above. 1, both starts and the
   size, or 0. */
static inline int guest_plan_sizes(const GuestGap *gap, unsigned n, uint64_t low, uint64_t want, uint64_t least,
                                   uint64_t step, int order, uint64_t *low_at, uint64_t *alias_at, uint64_t *alias) {
    for (int pass = 0; pass < 2; pass++) {
        int o = order != GUEST_ALIAS_EITHER ? order : pass ? GUEST_ALIAS_BELOW : GUEST_ALIAS_ABOVE;
        for (uint64_t g = want;; g -= step) {
            if (guest_plan_apart(gap, n, low, g, o, low_at, alias_at)) { *alias = g; return 1; }
            if (g < least + step) break;
        }
        if (order != GUEST_ALIAS_EITHER) break;
    }
    return 0;
}

#if defined(__APPLE__) && !TARGET_OS_IPHONE
/* The free gaps from `from` to `limit` of at least `least` bytes (starts rounded up to 2 MiB). */
static inline unsigned guest_gaps(uint64_t from, uint64_t limit, uint64_t least, GuestGap *out, unsigned max) {
    unsigned n = 0;
    for (uint64_t prev = from;;) {
        mach_vm_address_t r = prev; mach_vm_size_t sz = 0; vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t obj = MACH_PORT_NULL;
        int more = mach_vm_region(mach_task_self(), &r, &sz, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &cnt, &obj) == KERN_SUCCESS;
        if (obj != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), obj);
        uint64_t s = guest_align_up(prev), e = more && r < limit ? r : limit;
        if (e > s && e - s >= least && n < max) out[n++] = (GuestGap){s, e};
        if (!more || r >= limit || !sz || r + sz <= prev) return n;
        prev = r + sz;
    }
}

static inline uint8_t *guest_reserve(uint64_t at, uint64_t size) {   /* FIXED without OVERWRITE: fails on any mapping there */
    mach_vm_address_t a = at;
    return mach_vm_map(mach_task_self(), &a, size, 0, VM_FLAGS_FIXED, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE,
                       VM_PROT_ALL, VM_INHERIT_DEFAULT) == KERN_SUCCESS ? (uint8_t *)(uintptr_t)a : NULL;
}

/* Reserve the block (`low` bytes) and the alias region apart, as guest_plan_sizes places them in this process's map.
   1 and the reservations, or 0 when no layout fits. A gap another thread takes between looking and reserving is looked
   at again, at most four times. */
static inline int guest_place_apart(uint64_t from, uint64_t limit, uint64_t low, uint64_t want, uint64_t least, uint64_t step,
                                    int order, uint8_t **low_out, uint8_t **alias_out, uint64_t *alias_len) {
    GuestGap gap[256];
    for (int attempt = 0; attempt < 4; attempt++) {
        unsigned n = guest_gaps(from, limit, least < low ? least : low, gap, 256);
        uint64_t l = 0, a = 0, g = 0;
        if (!guest_plan_sizes(gap, n, low, want, least, step, order, &l, &a, &g)) return 0;
        uint8_t *lp = guest_reserve(l, low), *ap = lp ? guest_reserve(a, g) : NULL;
        if (lp && ap) { *low_out = lp; *alias_out = ap; *alias_len = g; return 1; }
        if (lp) mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)(uintptr_t)lp, low);
    }
    return 0;
}

/* What holds the guest window: every mapping of 1 MiB or more and every free gap of 64 MiB or more from `from` to
   `limit`, with protection, VM tag (<mach/vm_statistics.h> VM_MEMORY_*; 31 guard, 32 shared region) and share mode.
   The runtime prints it when a placement fails and at every start with TOTK_MEM_MAP=1; TOTK_MEM_MAP=2 also names the
   pid and waits 8 s there, for an outside vmmap of the same moment (vmmap does not list libmalloc's 24 GiB range). */
static inline void guest_window_map(uint64_t from, uint64_t limit, const char *why) {
    fprintf(stderr, "[totk-mem] guest window %#llx..%#llx (%s), pid %d:\n", (unsigned long long)from, (unsigned long long)limit, why, (int)getpid());
    uint64_t prev = from, small = 0; unsigned n = 0, nsmall = 0;
    for (;;) {
        mach_vm_address_t r = prev; mach_vm_size_t sz = 0; vm_region_extended_info_data_t info;
        mach_msg_type_number_t cnt = VM_REGION_EXTENDED_INFO_COUNT; mach_port_t obj = MACH_PORT_NULL;
        int more = mach_vm_region(mach_task_self(), &r, &sz, VM_REGION_EXTENDED_INFO, (vm_region_info_t)&info, &cnt, &obj) == KERN_SUCCESS;
        if (obj != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), obj);
        uint64_t end = more && r < limit ? r : limit;
        if (end > prev && end - prev >= (64ULL << 20))
            fprintf(stderr, "[totk-mem]   free %#llx-%#llx %8.2f GiB\n", (unsigned long long)prev, (unsigned long long)end, (double)(end - prev) / (1ULL << 30));
        if (!more || r >= limit || !sz) break;
        n++;
        if (sz >= (1ULL << 20))
            fprintf(stderr, "[totk-mem]   map  %#llx-%#llx %8.2f GiB prot %d tag %u share %u\n", (unsigned long long)r,
                    (unsigned long long)(r + sz), (double)sz / (1ULL << 30), info.protection, info.user_tag, info.share_mode);
        else { nsmall++; small += sz; }
        prev = r + sz;
    }
    fprintf(stderr, "[totk-mem]   %u mappings; %u under 1 MiB (%llu KiB) not listed\n", n, nsmall, (unsigned long long)(small >> 10));
    const char *e = getenv("TOTK_MEM_MAP");
    if (e && atoi(e) == 2) { fprintf(stderr, "[totk-mem] TOTK_MEM_MAP=2: waiting 8 s, vmmap %d now\n", (int)getpid()); sleep(8); }
}
#endif
