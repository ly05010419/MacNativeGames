// 客体内存写保护脏页跟踪：预排布贴图（CPU 写、GPU 读）的池页上传后设只读，游戏一写即缺页 → 标脏、解保护；
// 使用前查覆盖页的写代号，比上传时新就重传。NVN 语义：贴图描述符指向池内存，GPU 每次读的是当前内容
// （实测游戏会把流式素材写进仍被采样的贴图存储，不重新登记）。
// 信号处理约束：缺页路径只用原子操作与 mprotect，不分配、不加锁。
// Write-protect dirty-page tracking for guest memory: pool pages of packaged textures (CPU writes, GPU reads) are set read-only after upload, and as soon as the game writes it faults -> mark dirty, unprotect;
// before use, check the write generation of the covered pages and re-upload if newer than at upload time. NVN semantics: a texture descriptor points to pool memory, and the GPU reads the current content every time
// (measured: the game writes streamed assets into texture storage that is still being sampled, without re-registering).
// Signal handler constraint: the page-fault path uses only atomic operations and mprotect, no allocation, no locks.
#include "nvn_dirty.h"
#include "../../host/dm.h"
#include <stdatomic.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#include <mach/mach_time.h>
#include <sched.h>

// 页状态与 mprotect 的次序（改保护的一方先把状态改成 BUSY，mprotect 落地后才改成终态；别的线程见 BUSY 就等）：
//   设只读：NONE → BUSY → mprotect(只读) → PROT；解保护：PROT → BUSY → mprotect(可写) → NONE。
// 不变式：状态是 NONE 的页一定可写、是 PROT 的页一定只读。原先设只读是「先记 PROT、攒一段再 mprotect」，这段时间里另一线程的写前解保护
// 会把状态改回 NONE，随后攒批的 mprotect 落地 ⇒ 页只读而状态 NONE：游戏线程写它时缺页处理只回「重执行」永远空转；
// 宿主用系统调用往里读文件时 prep_write 看状态 NONE 跳过，系统调用不走缺页处理，直接 EFAULT、数据读不全。
// BUSY 最长持续 = 一次 mprotect 的时间（设只读时再加上给这一段逐页改状态的几次原子写）。等待有上限 BUSY_WAIT_MS，超限报红：
// 缺页处理里超限按「不是我们的页」返回，交给崩溃处理如实报崩，不静默空转。等待只读原子量、不拿任何锁。
// Order of page state and mprotect (the side changing protection first sets the state to BUSY and sets the final state only after mprotect has landed; other threads wait when they see BUSY):
//   set read-only: NONE -> BUSY -> mprotect(read-only) -> PROT; unprotect: PROT -> BUSY -> mprotect(writable) -> NONE.
// Invariant: a page whose state is NONE is always writable, and one whose state is PROT is always read-only. Setting read-only used to be "record PROT first, batch up a run, then mprotect"; during that time another thread's unprotect-before-write
// could set the state back to NONE, and then the batched mprotect landed => the page read-only with state NONE: when the game thread wrote to it the page-fault handler only returned "re-execute" and spun forever;
// when the host read a file into it with a system call, prep_write saw state NONE and skipped, the system call did not go through the page-fault handler and failed with EFAULT, leaving the data incomplete.
// BUSY lasts at most one mprotect (plus, when setting read-only, the few atomic writes that change the state of the pages in the run). The wait has an upper limit BUSY_WAIT_MS and reports red beyond it:
// in the page-fault handler, exceeding it returns "not our page" and lets the crash handler report the crash truthfully instead of spinning silently. The wait only reads atomics and takes no lock.
enum { PG_NONE = 0, PG_PROT = 1, PG_BUSY = 2 };
enum { BUSY_WAIT_MS = 2000 };
// 跟踪区间 = 各内存池（MemoryPoolInitialize 登记）。池销毁后复用 live=0 的槽，信号处理里无锁扫描。
// Tracked ranges = the memory pools (registered by MemoryPoolInitialize). After a pool is destroyed its live=0 slot is reused; the signal handler scans without locks.
#if defined(GAME_MVDK)
#define MAX_RANGE 16384 // 原为 256：内存池多于它时超出的池不跟踪，里面的贴图每次取用都当成脏的重传（暗黑实测峰值见内存读数行的「内存池」；塞尔达约 300 个，踩过）。扫描只到已用的槽数，容量大不增加开销 | was 256: with more memory pools than that the excess pools are untracked and their textures are treated as dirty and re-uploaded on every use (for Diablo's measured peak see "memory pools" in the memory readout line; Zelda has about 300 and hit this). The scan only covers slots in use, so a larger capacity costs nothing. TOTK (2026-10-17): 4096 was full in the user's own games and most long test games (about 3,900 live pools in the world, more when moving between regions); now 16384
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; } range_t;   // latest (TOTK): highest page generation in the range
#if defined(GAME_BOTW)
/* BOTW: a pool that shares host pages with live ranges gets ranges for its other pages (the gaps), so ranges never share
   a page and the fault handler still finds at most one range per page. Before, such a pool got no range: its textures
   counted as untracked and were uploaded again at every submission (one 256x32 texture, 1 MB a frame). A texture across a
   range border is looked at range by range. g_rmem is the pool that owns each range: a pool is destroyed through its own
   address, which can lie in another pool's range (it starts on that pool's last page), so the address lookup dropped the
   other pool's range (after the map's Hero's Path playback about 350 uploads, 130 MB a frame, 33 ms of submit CPU).
   g_rdying: set before the removal unprotects the range, so a texture of a neighbour pool that shares a page with it does
   not protect that page meanwhile (a page left read-only in a dead range would fault with no range to find). */
static uintptr_t g_rmem[MAX_RANGE];
static _Atomic uint8_t g_rdying[MAX_RANGE];
static _Atomic uint64_t g_ov_inside, g_ov_split, g_ov_same, g_ov_many, g_rm_none;
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
#define MAX_RANGE 16384 // 原为 256：内存池多于它时超出的池不跟踪，里面的贴图每次取用都当成脏的重传（暗黑实测峰值见内存读数行的「内存池」；塞尔达约 300 个，踩过）。扫描只到已用的槽数，容量大不增加开销 | was 256: with more memory pools than that the excess pools are untracked and their textures are treated as dirty and re-uploaded on every use (for Diablo's measured peak see "memory pools" in the memory readout line; Zelda has about 300 and hit this). The scan only covers slots in use, so a larger capacity costs nothing. TOTK (2026-10-17): 4096 was full in the user's own games and most long test games (about 3,900 live pools in the world, more when moving between regions); now 16384
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; } range_t;   // latest (TOTK): highest page generation in the range
#elif defined(GAME_WONDER)
#define MAX_RANGE 16384 // 原为 256：内存池多于它时超出的池不跟踪，里面的贴图每次取用都当成脏的重传（暗黑实测峰值见内存读数行的「内存池」；塞尔达约 300 个，踩过）。扫描只到已用的槽数，容量大不增加开销 | was 256: with more memory pools than that the excess pools are untracked and their textures are treated as dirty and re-uploaded on every use (for Diablo's measured peak see "memory pools" in the memory readout line; Zelda has about 300 and hit this). The scan only covers slots in use, so a larger capacity costs nothing. TOTK (2026-10-17): 4096 was full in the user's own games and most long test games (about 3,900 live pools in the world, more when moving between regions); now 16384
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; _Atomic uint64_t *blk; } range_t;   // latest (TOTK): highest page generation in the range; blk: the same per block of BLK_PAGES pages
/* TOTK_DIRTY_FAST (default on; =0 off), 2026-10-23. Two lookups the replay makes for every CPU-mirrored texture at its
   check in each submission (tex_mtl: about 2.5% of the translate thread in the Korok Forest profile):
   - nvn_dirty_since walked every page of the texture whenever anything else in its pool had been written since the stamp
     (the big material pools are written by streaming all the time; a 42 MB texture is 2,600 pages). blk[] keeps the
     highest page generation per block of BLK_PAGES pages, raised by unprotect_page after the page's own generation and
     before the range's latest, so a block whose maximum is not above the stamp holds no page that is: it is skipped, and
     the answer is the page walk's.
   - find() scanned the ~4,000 live ranges whenever the address was not in one of the thread's last 8 ranges. A per-thread
     table by page of the address answers first; an entry counts only if its range is live and holds the address, as for
     the recent list, and live ranges never share a page, so it is the range the scan would find. */
enum { BLK_SHIFT = 6, BLK_PAGES = 1 << BLK_SHIFT, FIND_HASH = 1024 };
static int g_dirty_fast = 1;   // set once, before the first range exists (nvn_dirty_add_range)
static _Atomic uint64_t g_blk_skips, g_find_hash_hits, g_find_scans;
static inline size_t blk_count(size_t np) { return (np + BLK_PAGES - 1) >> BLK_SHIFT; }
#if defined(GAME_BOTW)
/* BOTW: a pool that shares host pages with live ranges gets ranges for its other pages (the gaps), so ranges never share
   a page and the fault handler still finds at most one range per page. Before, such a pool got no range: its textures
   counted as untracked and were uploaded again at every submission (one 256x32 texture, 1 MB a frame). A texture across a
   range border is looked at range by range. g_rmem is the pool that owns each range: a pool is destroyed through its own
   address, which can lie in another pool's range (it starts on that pool's last page), so the address lookup dropped the
   other pool's range (after the map's Hero's Path playback about 350 uploads, 130 MB a frame, 33 ms of submit CPU).
   g_rdying: set before the removal unprotects the range, so a texture of a neighbour pool that shares a page with it does
   not protect that page meanwhile (a page left read-only in a dead range would fault with no range to find). */
static uintptr_t g_rmem[MAX_RANGE];
static _Atomic uint8_t g_rdying[MAX_RANGE];
static _Atomic uint64_t g_ov_inside, g_ov_split, g_ov_same, g_ov_many, g_rm_none;
#endif
#else
#if defined(GAME_PSV)
#define MAX_RANGE 16384 // 原为 256：内存池多于它时超出的池不跟踪，里面的贴图每次取用都当成脏的重传（暗黑实测峰值见内存读数行的「内存池」；另一移植约 300 个，踩过）。扫描只到已用的槽数，容量大不增加开销 | was 256: with more memory pools than that the excess pools are untracked and their textures are treated as dirty and re-uploaded on every use (for Diablo's measured peak see "memory pools" in the memory readout line; another port has about 300 and hit this). The scan only covers slots in use, so a larger capacity costs nothing. (2026-10-17): 4096 was full in the user's own games and most long test games (about 3,900 live pools in the world, more when moving between regions); now 16384
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; const void *owner; } range_t;   // latest : highest page generation in the range; owner: the pool that registered it
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#define MAX_RANGE 16384 // 原为 256：内存池多于它时超出的池不跟踪，里面的贴图每次取用都当成脏的重传（暗黑实测峰值见内存读数行的「内存池」；塞尔达约 300 个，踩过）。扫描只到已用的槽数，容量大不增加开销 | was 256: with more memory pools than that the excess pools are untracked and their textures are treated as dirty and re-uploaded on every use (for Diablo's measured peak see "memory pools" in the memory readout line; Zelda has about 300 and hit this). The scan only covers slots in use, so a larger capacity costs nothing. TOTK (2026-10-17): 4096 was full in the user's own games and most long test games (about 3,900 live pools in the world, more when moving between regions); now 16384
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; } range_t;   // latest (TOTK): highest page generation in the range
/* BOTW: a pool that shares host pages with live ranges gets ranges for its other pages (the gaps), so ranges never share
   a page and the fault handler still finds at most one range per page. Before, such a pool got no range: its textures
   counted as untracked and were uploaded again at every submission (one 256x32 texture, 1 MB a frame). A texture across a
   range border is looked at range by range. g_rmem is the pool that owns each range: a pool is destroyed through its own
   address, which can lie in another pool's range (it starts on that pool's last page), so the address lookup dropped the
   other pool's range (after the map's Hero's Path playback about 350 uploads, 130 MB a frame, 33 ms of submit CPU).
   g_rdying: set before the removal unprotects the range, so a texture of a neighbour pool that shares a page with it does
   not protect that page meanwhile (a page left read-only in a dead range would fault with no range to find). */
static uintptr_t g_rmem[MAX_RANGE];
static _Atomic uint8_t g_rdying[MAX_RANGE];
static _Atomic uint64_t g_ov_inside, g_ov_split, g_ov_same, g_ov_many, g_rm_none;
#else
#define MAX_RANGE 16384 // 原为 256：内存池多于它时超出的池不跟踪，里面的贴图每次取用都当成脏的重传（暗黑实测峰值见内存读数行的「内存池」；塞尔达约 300 个，踩过）。扫描只到已用的槽数，容量大不增加开销 | was 256: with more memory pools than that the excess pools are untracked and their textures are treated as dirty and re-uploaded on every use (for Diablo's measured peak see "memory pools" in the memory readout line; Zelda has about 300 and hit this). The scan only covers slots in use, so a larger capacity costs nothing. TOTK (2026-10-17): 4096 was full in the user's own games and most long test games (about 3,900 live pools in the world, more when moving between regions); now 16384
#if defined(GAME_EOW)
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; } range_t;   // latest (TOTK): highest page generation in the range
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
typedef struct { uintptr_t base, end, pool; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; } range_t;   // latest (TOTK): highest page generation in the range
#else
typedef struct { uintptr_t base, end; _Atomic uint8_t *state; _Atomic uint64_t *gen; size_t cap; _Atomic int live; _Atomic uint64_t latest; } range_t;   // latest (TOTK): highest page generation in the range
#endif
#endif
#endif
#endif
static range_t g_r[MAX_RANGE];
static _Atomic int g_nr;
static uintptr_t g_pg, g_shift;
static _Atomic uint64_t g_now = 1;
static _Atomic uint64_t g_faults, g_preps;
static _Atomic uint64_t g_adds_total;
static _Atomic int g_live, g_live_peak;   // 在册的池数与峰值（内存读数行用） | number of registered pools and peak (for the memory readout line)
void nvn_dirty_stat(int *live, int *peak, int *cap) { *live = atomic_load(&g_live); *peak = atomic_load(&g_live_peak); *cap = MAX_RANGE; }
static _Atomic int g_overflow_logged;
#if defined(GAME_MVDK)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_TMNT)
/* Metal records page access when a no-copy buffer is created. Serialize new read-only
   protections with that creation; fault handling and writes must not take this lock. */
static pthread_mutex_t g_create_mu = PTHREAD_MUTEX_INITIALIZER;
#endif
#endif
static pthread_mutex_t g_slot_mu = PTHREAD_MUTEX_INITIALIZER;   // 建池 / 销池（客体线程，可能并发）互斥选槽；缺页处理路径不碰它 | Pool creation / destruction (guest threads, possibly concurrent) pick slots under a mutex; the page-fault handling path does not touch it
static _Atomic uint64_t g_mp_calls, g_mp_pages, g_mp_ticks;   // 本模块的 mprotect：调用次数、覆盖页数、耗时（mach 时基，缺页路径里也安全） | This module's mprotect: call count, pages covered, time spent (mach timebase, safe in the page-fault path too)
static void mp(uintptr_t a, size_t len, int prot) {
    uint64_t t = mach_absolute_time(); mprotect((void *)a, len, prot);
    atomic_fetch_add(&g_mp_ticks, mach_absolute_time() - t); atomic_fetch_add(&g_mp_calls, 1); atomic_fetch_add(&g_mp_pages, len >> g_shift);
}

static mach_timebase_info_data_t g_tb;   // 首次登记池时取好（缺页路径里只做乘除） | Obtained when a pool is first registered (the fault path only multiplies and divides)
static _Atomic int g_busy_red;
// 等这一页离开 BUSY。返回 1 = 已离开；0 = 等过了上限（报红一次）。信号处理里可用：只有原子读、mach_absolute_time、sched_yield
// Wait for this page to leave BUSY. Returns 1 = it has left; 0 = waited past the limit (reported red once). Usable in a signal handler: only atomic reads, mach_absolute_time and sched_yield
static int busy_wait(range_t *r, uintptr_t p) {
    uint64_t t0 = 0;
    for (unsigned n = 1; atomic_load(&r->state[p]) == PG_BUSY; n++) {
        if (n & 0x3ff) continue;
        uint64_t now = mach_absolute_time(); if (!t0) t0 = now;
        if ((now - t0) * g_tb.numer / g_tb.denom > (uint64_t)BUSY_WAIT_MS * 1000000ull) {
            if (!atomic_exchange(&g_busy_red, 1)) LOG("【红】脏页跟踪：页 %p 停在「忙」超过 %d 毫秒（改保护的线程没走完），不再等", (void *)(r->base + (p << g_shift)), BUSY_WAIT_MS);
            return 0; }
        sched_yield();
    }
    return 1;
}
#if defined(GAME_MVDK)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV)
/* Live ranges sorted by base (2026-11-01): a lookup that missed the recent-hit cache scanned all ~4,000 live pools, and an
   address no pool covers missed every time (8.7% of the game thread's CPU in a profile of the world). Ranges never
   overlap (nvn_dirty_add_range refuses overlaps), so a binary search finds the one candidate. Written under g_slot_mu
   with a sequence count (odd while the list changes); a reader that sees it odd or changed falls back to the scan
   (no spinning: the fault handler may interrupt the writer on its own thread). */
static _Atomic uint16_t g_ix[MAX_RANGE];
static _Atomic int g_ixn;
static _Atomic uint64_t g_ixseq;
/* Kept sorted by one insert or removal per pool (2026-11-04): a full qsort of the ~4,000 live ranges per pool create or
   finalize, under g_slot_mu, stalled a ball throw's 240 ms frame while the game freed and made hundreds of pools. */
static int ix_pos(uintptr_t base) {   /* holds g_slot_mu: first index whose range starts at or above base */
    int lo = 0, hi = atomic_load_explicit(&g_ixn, memory_order_relaxed);
    while (lo < hi) { int mid = (lo + hi) / 2; if (g_r[atomic_load_explicit(&g_ix[mid], memory_order_relaxed)].base < base) lo = mid + 1; else hi = mid; }
    return lo;
}
static void ix_check(const char *what) {   /* DM_DIRTY_IXCHECK=1: after each change, the index must hold every live range once, sorted by base */
    static int on = -1; if (on < 0) on = getenv("DM_DIRTY_IXCHECK") != NULL; if (!on) return;
    static _Atomic uint64_t checks, bad; int k = atomic_load(&g_ixn), n = atomic_load(&g_nr), live = 0, ok = 1;
    for (int i = 0; i < n; i++) live += atomic_load(&g_r[i].live) != 0;
    if (live != k) ok = 0;
    for (int i = 0; i < k && ok; i++) { uint16_t x = atomic_load(&g_ix[i]); if (!atomic_load(&g_r[x].live) || (i && g_r[atomic_load(&g_ix[i - 1])].base >= g_r[x].base)) ok = 0; }
    uint64_t c = atomic_fetch_add(&checks, 1) + 1;
    if (!ok && atomic_fetch_add(&bad, 1) < 5) LOG("【红】脏页跟踪：区间索引不对（%s 之后，索引 %d 个，活的 %d 个）", what, k, live);
    if (c % 2000 == 0) LOG("[dirty] range index checked %llu times, %llu wrong", (unsigned long long)c, (unsigned long long)atomic_load(&bad));
}
static void ix_insert(int slot) {   /* holds g_slot_mu; g_r[slot].base is set */
    int k = atomic_load_explicit(&g_ixn, memory_order_relaxed), at = ix_pos(g_r[slot].base);
    atomic_fetch_add_explicit(&g_ixseq, 1, memory_order_relaxed); atomic_thread_fence(memory_order_release);
    for (int i = k; i > at; i--) atomic_store_explicit(&g_ix[i], atomic_load_explicit(&g_ix[i - 1], memory_order_relaxed), memory_order_relaxed);
    atomic_store_explicit(&g_ix[at], (uint16_t)slot, memory_order_relaxed);
    atomic_store_explicit(&g_ixn, k + 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&g_ixseq, 1, memory_order_release);
}
static void ix_remove(int slot) {   /* holds g_slot_mu */
    int k = atomic_load_explicit(&g_ixn, memory_order_relaxed), at = ix_pos(g_r[slot].base);
    while (at < k && atomic_load_explicit(&g_ix[at], memory_order_relaxed) != slot) at++;   /* ranges never overlap: at most a step */
    if (at >= k) return;
    atomic_fetch_add_explicit(&g_ixseq, 1, memory_order_relaxed); atomic_thread_fence(memory_order_release);
    for (int i = at; i < k - 1; i++) atomic_store_explicit(&g_ix[i], atomic_load_explicit(&g_ix[i + 1], memory_order_relaxed), memory_order_relaxed);
    atomic_store_explicit(&g_ixn, k - 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&g_ixseq, 1, memory_order_release);
}
/* 1 = answered (*out the range or NULL), 0 = the list was changing: scan instead. */
static int ix_find(uintptr_t a, range_t **out) {
    uint64_t s0 = atomic_load_explicit(&g_ixseq, memory_order_acquire);
    if (s0 & 1) return 0;
    int lo = 0, hi = atomic_load_explicit(&g_ixn, memory_order_relaxed) - 1, at = -1;
    while (lo <= hi) { int mid = (lo + hi) / 2; uint16_t i = atomic_load_explicit(&g_ix[mid], memory_order_relaxed);
        if (g_r[i].base <= a) { at = i; lo = mid + 1; } else hi = mid - 1; }
    range_t *r = at >= 0 && atomic_load_explicit(&g_r[at].live, memory_order_acquire) && a >= g_r[at].base && a < g_r[at].end ? &g_r[at] : NULL;
    atomic_thread_fence(memory_order_acquire);
    if (atomic_load_explicit(&g_ixseq, memory_order_relaxed) != s0) return 0;
    *out = r; return 1;
}
#endif
#endif
static range_t *find(uintptr_t a) {
#if defined(GAME_MVDK)
    /* TOTK: the replay asks about the same few pools over and over; the last hits per thread (8, round robin) are checked
       first (a slot reused for another pool fails the bounds or live test and falls through to the scan), so the scan over
       the ~4,000 live pools of the world mostly runs for the first touch of a pool. */
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    /* TOTK: the replay asks about the same few pools over and over; the last hits per thread (8, round robin) are checked
       first (a slot reused for another pool fails the bounds or live test and falls through to the scan), so the scan over
       the ~4,000 live pools of the world mostly runs for the first touch of a pool. */
#else
#if defined(GAME_PSV)
    /* the replay asks about the same few pools over and over; the last hits per thread (8, round robin) are checked
       first (a slot reused for another pool fails the bounds or live test and falls through to the scan), so the scan over
       the ~4,000 live pools of the world mostly runs for the first touch of a pool. */
#else
    /* TOTK: the replay asks about the same few pools over and over; the last hits per thread (8, round robin) are checked
       first (a slot reused for another pool fails the bounds or live test and falls through to the scan), so the scan over
       the ~4,000 live pools of the world mostly runs for the first touch of a pool. */
#endif
#endif
    static __thread range_t *recent[8]; static __thread unsigned next;
#if defined(GAME_MVDK)
#elif defined(GAME_WONDER)
    static __thread range_t *hashed[FIND_HASH];   // TOTK_DIRTY_FAST: by page of the address
#endif
    for (int k = 0; k < 8; k++) {
        range_t *l = recent[k];
        if (l && atomic_load_explicit(&l->live, memory_order_acquire) && a >= l->base && a < l->end) return l;
    }
#if defined(GAME_MVDK)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
#elif defined(GAME_WONDER)
    unsigned h = 0;
    if (g_dirty_fast) {
        uintptr_t pg = a >> g_shift; h = (unsigned)(pg ^ (pg >> 10) ^ (pg >> 20)) & (FIND_HASH - 1);
        range_t *l = hashed[h];
        if (l && atomic_load_explicit(&l->live, memory_order_acquire) && a >= l->base && a < l->end) { recent[next++ & 7] = l; atomic_fetch_add_explicit(&g_find_hash_hits, 1, memory_order_relaxed); return l; }
        atomic_fetch_add_explicit(&g_find_scans, 1, memory_order_relaxed);
    }
#else
#if defined(GAME_PSV)
    range_t *r;
    if (ix_find(a, &r)) { if (r) recent[next++ & 7] = r; return r; }
#endif
#endif
    int n = atomic_load(&g_nr);
#if defined(GAME_MVDK)
    for (int i = 0; i < n; i++) if (atomic_load_explicit(&g_r[i].live, memory_order_acquire) && a >= g_r[i].base && a < g_r[i].end) { recent[next++ & 7] = &g_r[i]; return &g_r[i]; }
#elif defined(GAME_WONDER)
    for (int i = 0; i < n; i++) if (atomic_load_explicit(&g_r[i].live, memory_order_acquire) && a >= g_r[i].base && a < g_r[i].end) { recent[next++ & 7] = &g_r[i]; if (g_dirty_fast) hashed[h] = &g_r[i]; return &g_r[i]; }
#else
    for (int i = 0; i < n; i++) if (atomic_load_explicit(&g_r[i].live, memory_order_acquire) && a >= g_r[i].base && a < g_r[i].end) { recent[next++ & 7] = &g_r[i]; return &g_r[i]; }
#endif
    return NULL;
}
#if defined(GAME_MVDK)
/* TOTK diagnostic (on with DM_NVN_TILELOG): a ring of the latest page unprotections with the writer, read by
   nvn_dirty_recent: game writes (fault: pc / lr of the faulting code) and host writes (dm_guest_write_prepare caller). */
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
/* TOTK diagnostic (on with DM_NVN_TILELOG): a ring of the latest page unprotections with the writer, read by
   nvn_dirty_recent: game writes (fault: pc / lr of the faulting code) and host writes (dm_guest_write_prepare caller). */
#elif defined(GAME_WONDER)
static void dirty_fast_init(void) { const char *e = getenv("TOTK_DIRTY_FAST"); g_dirty_fast = !(e && !atoi(e)); if (!g_dirty_fast) LOG("TOTK_DIRTY_FAST=0: dirty checks walk every page, range lookups scan the list"); }
/* Pages [p, q] of r: one written after stamp? (TOTK_DIRTY_FAST: blocks whose maximum is not above the stamp are skipped.) */
static int pages_since(range_t *r, uintptr_t p, uintptr_t q, uint64_t stamp) {
    if (!g_dirty_fast) { for (uintptr_t i = p; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1; return 0; }
    uint64_t skipped = 0;
    for (uintptr_t i = p; i <= q;) {
        uintptr_t last = ((i >> BLK_SHIFT) << BLK_SHIFT) + BLK_PAGES - 1; if (last > q) last = q;
        if (atomic_load(&r->blk[i >> BLK_SHIFT]) <= stamp) { i = last + 1; skipped++; continue; }
        for (; i <= last; i++) if (atomic_load(&r->gen[i]) > stamp) { if (skipped) atomic_fetch_add_explicit(&g_blk_skips, skipped, memory_order_relaxed); return 1; }
    }
    if (skipped) atomic_fetch_add_explicit(&g_blk_skips, skipped, memory_order_relaxed);
    return 0;
}
void nvn_dirty_fast_stats(int *on, uint64_t *blk_skips, uint64_t *hash_hits, uint64_t *scans) {
    *on = g_dirty_fast; *blk_skips = atomic_load(&g_blk_skips); *hash_hits = atomic_load(&g_find_hash_hits); *scans = atomic_load(&g_find_scans);
}
/* TOTK diagnostic (on with DM_NVN_TILELOG): a ring of the latest page unprotections with the writer, read by
   nvn_dirty_recent: game writes (fault: pc / lr of the faulting code) and host writes (dm_guest_write_prepare caller). */
#else
#if defined(GAME_PSV)
/* Diagnostic (on with DM_NVN_TILELOG): a ring of the latest page unprotections with the writer, read by
   nvn_dirty_recent: game writes (fault: pc / lr of the faulting code) and host writes (dm_guest_write_prepare caller). */
#else
/* TOTK diagnostic (on with DM_NVN_TILELOG): a ring of the latest page unprotections with the writer, read by
   nvn_dirty_recent: game writes (fault: pc / lr of the faulting code) and host writes (dm_guest_write_prepare caller). */
#endif
#endif
#include <sys/ucontext.h>
static nvn_dirty_rec g_drec[4096]; static _Atomic uint64_t g_drec_n; static int g_drec_on;
uint64_t dm_host_write_pc;   // set by dm_guest_write_prepare (runtime/gfx_bridge.c) before calling prep_write
static void drec_add(uintptr_t page, uint64_t pc, uint64_t lr, uint32_t src) {
    if (!g_drec_on) return;
    uint64_t i = atomic_fetch_add(&g_drec_n, 1) % 4096; g_drec[i] = (nvn_dirty_rec){ page, pc, lr, src };
}
int nvn_dirty_recent(uintptr_t lo, uintptr_t hi, nvn_dirty_rec *out, int max) {
    uint64_t n = atomic_load(&g_drec_n); int k = 0;
    for (uint64_t j = n > 4096 ? n - 4096 : 0; j < n && k < max; j++) { nvn_dirty_rec r = g_drec[j % 4096]; if (r.page >= lo && r.page < hi) out[k++] = r; }
    return k;
}
static void unprotect_page(range_t *r, uintptr_t p) {   // 调用方已把状态从 PROT 改成 BUSY | The caller has already changed the state from PROT to BUSY
    mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE);
    uint64_t g = atomic_fetch_add(&g_now, 1) + 1, l = atomic_load(&r->latest);
    atomic_store(&r->gen[p], g);
#if defined(GAME_MVDK)
#elif defined(GAME_WONDER)
    { _Atomic uint64_t *b = &r->blk[p >> BLK_SHIFT]; uint64_t bv = atomic_load(b);   // TOTK_DIRTY_FAST: the block's maximum before the range's (readers look at latest, then the block, then the page)
      while (bv < g && !atomic_compare_exchange_weak(b, &bv, g)) {} }
#endif
    while (l < g && !atomic_compare_exchange_weak(&r->latest, &l, g)) {}
#if defined(GAME_MVDK)
    /* TOTK (#90): "now" moves on once more after the page's generation is stored. A checker that read "now" between the
       first step and the stores found the page clean and kept that "now" as its last look (tex_mtl's now == seen); the page
       is writable from here on, so without a newer "now" every later write went unseen until something else faulted. */
    atomic_fetch_add(&g_now, 1);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
#elif defined(GAME_WONDER)
    /* TOTK (#90): "now" moves on once more after the page's generation is stored. A checker that read "now" between the
       first step and the stores found the page clean and kept that "now" as its last look (tex_mtl's now == seen); the page
       is writable from here on, so without a newer "now" every later write went unseen until something else faulted. */
    atomic_fetch_add(&g_now, 1);
#else
#if defined(GAME_PSV)
    /* (#90): "now" moves on once more after the page's generation is stored. A checker that read "now" between the
       first step and the stores found the page clean and kept that "now" as its last look (tex_mtl's now == seen); the page
       is writable from here on, so without a newer "now" every later write went unseen until something else faulted. */
#else
    /* TOTK (#90): "now" moves on once more after the page's generation is stored. A checker that read "now" between the
       first step and the stores found the page clean and kept that "now" as its last look (tex_mtl's now == seen); the page
       is writable from here on, so without a newer "now" every later write went unseen until something else faulted. */
#endif
    atomic_fetch_add(&g_now, 1);
#endif
    atomic_store(&r->state[p], PG_NONE);
}
#if defined(GAME_MVDK)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_EOW)
/* EoW: ranges of destroyed pools (a ring, written under g_slot_mu). A protect that raced the destruction (it found the range
   live, the destruction unprotected the pages, then the protect landed) leaves read-only pages nobody tracks; the game's
   next write there (in EoW: the host's nvnBufferFinalize on an object in reused pool memory, entering the first cave) was
   reported as a crash. A write fault in such a range just makes the page writable again. */
#define NDEAD 1024
static struct { _Atomic uintptr_t base, end; } g_dead[NDEAD]; static _Atomic unsigned g_dead_n; static _Atomic uint64_t g_dead_fix;
static int dead_fix(uintptr_t a) {
    for (unsigned i = 0; i < NDEAD; i++) if (a >= atomic_load(&g_dead[i].base) && a < atomic_load(&g_dead[i].end)) {
        mp(a & ~(g_pg - 1), g_pg, PROT_READ | PROT_WRITE); atomic_fetch_add(&g_dead_fix, 1); return 1; }
    return 0;
}
uint64_t nvn_dirty_dead_fixes(void) { return atomic_load(&g_dead_fix); }
#endif
#endif
#endif
static int on_fault(void *addr, int is_write, void *uc) {
    (void)uc;
    range_t *r = is_write ? find((uintptr_t)addr) : NULL;
#if defined(GAME_MVDK)
    if (!r) return 0;
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    if (!r) return 0;
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
    if (!r) return 0;
#else
#if defined(GAME_EOW)
    if (!r) return is_write && dead_fix((uintptr_t)addr);
#else
    if (!r) return 0;
#endif
#endif
#endif
    uintptr_t p = ((uintptr_t)addr - r->base) >> g_shift;
    uint8_t st = PG_PROT;
    if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { unprotect_page(r, p); atomic_fetch_add(&g_faults, 1);
        if (g_drec_on && uc) { _STRUCT_MCONTEXT64 *mc = ((ucontext_t *)uc)->uc_mcontext; drec_add(r->base + (p << g_shift), mc->__ss.__pc, mc->__ss.__lr, 0); }
        return 1; }
    if (st == PG_BUSY) return busy_wait(r, p);   // 别的线程正在改这页的保护：等它改完重执行（改成了只读就再缺页一次、走上面那一支） | Another thread is changing this page's protection: wait for it to finish and re-execute (if it became read-only, it faults once more and takes the branch above)
#if defined(GAME_MVDK)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_EOW)
    if (!atomic_load(&r->gen[p]) && dead_fix((uintptr_t)addr)) return 1;   // EoW: a new pool over stale protected pages of a destroyed one
#endif
#endif
#endif
    return atomic_load(&r->gen[p]) != 0;   // 刚被别的线程解掉（本次缺页发生在解之前）：重执行；从未保护过的页不是我们的 | Just unprotected by another thread (this fault happened before the unprotect): re-execute; pages that were never protected are not ours
}
static void prep_write(void *addr, size_t len) {
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (len && a < e) {
        range_t *r = find(a);
        if (!r) { a = (a + g_pg) & ~(g_pg - 1); continue; }
        uintptr_t stop = e < r->end ? e : r->end;
        for (uintptr_t p = (a - r->base) >> g_shift, q = (stop - 1 - r->base) >> g_shift; p <= q; p++) {
            for (;;) { uint8_t st = PG_PROT;   // 见 BUSY 等完要重看：对方可能是在设只读，等完这页是 PROT，照样得解 | After waiting out BUSY, look again: the other side may have been setting read-only, in which case the page is PROT after the wait and still has to be unprotected
                if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { unprotect_page(r, p); atomic_fetch_add(&g_preps, 1); drec_add(r->base + (p << g_shift), dm_host_write_pc, 0, 1); break; }
                if (st != PG_BUSY || !busy_wait(r, p)) break; }
        }
        a = stop;
    }
}

/* Writes on behalf of the GPU (a rendering written back into CPU-visible memory): the bytes change without counting as
   a CPU write. Protected pages are taken to BUSY (a guest write meanwhile waits in the fault handler, then faults again
   and is recorded as usual), made writable, and protected again by nvn_dirty_gpu_write_end with their generation kept.
   Pages already unprotected are left as they are. Returns a token for nvn_dirty_gpu_write_end (NULL: nothing tracked). */
#if defined(GAME_MVDK)
#if !defined(GAME_BOTW)
typedef struct { range_t *r; uintptr_t p0, p1; uint8_t *was; } gpu_write_tok;
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len) return NULL;
    range_t *r = find((uintptr_t)addr); if (!r || (uintptr_t)addr + len > r->end) return NULL;
    uintptr_t a = (uintptr_t)addr, p0 = (a - r->base) >> g_shift, p1 = (a + len - 1 - r->base) >> g_shift;
    gpu_write_tok *t = malloc(sizeof *t); uint8_t *was = calloc(p1 - p0 + 1, 1); if (!t || !was) { free(t); free(was); return NULL; }
    *t = (gpu_write_tok){ r, p0, p1, was };
    for (uintptr_t p = p0; p <= p1; p++) {
        for (;;) { uint8_t st = PG_PROT;
            if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
            if (st != PG_BUSY || !busy_wait(r, p)) break; }
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (uintptr_t p = t->p0; p <= t->p1; p++) if (t->was[p - t->p0]) { mp(t->r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&t->r->state[p], PG_PROT); }
    free(t->was); free(t);
}
#endif

#if !defined(GAME_BOTW)
void nvn_dirty_add_range(const void *mem, size_t size) {
    static int inited;
    if (!inited) { inited = 1; g_pg = (uintptr_t)getpagesize(); g_shift = __builtin_ctzl(g_pg); mach_timebase_info(&g_tb); dm_fault_hook_register(on_fault); dm_guest_write_prep_register(prep_write); g_drec_on = getenv("DM_NVN_TILELOG") != NULL; }
    atomic_fetch_add(&g_adds_total, 1);
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr);
    int slot = -1;
    {   /* TOTK: a pool created over memory that another live pool already covers must not get a second tracking range: find() returns
           the first live range for an address, so a fault on a page protected under the older range would be looked up in the newer one
           (state NONE, generation 0) and reported as a crash. Inside an existing range the pages are tracked already; any other overlap
           leaves the new pool untracked (its textures are treated as always dirty, which is safe). */
        uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
        for (int i = 0; i < n; i++) {
            if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
            static _Atomic int said; int expected = 0;
            if (atomic_compare_exchange_strong(&said, &expected, 1))
                LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间 %#lx-%#lx 重叠，%s", mem, size, (unsigned long)g_r[i].base, (unsigned long)g_r[i].end,
                    nb >= g_r[i].base && ne <= g_r[i].end ? "已由该区间跟踪" : "不另行跟踪");
            pthread_mutex_unlock(&g_slot_mu); return;
        }
    }
    for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
    if (slot < 0) {
        if (n >= MAX_RANGE) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
            pthread_mutex_unlock(&g_slot_mu); return;
        }
        slot = n;
    }
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    uintptr_t base = (uintptr_t)mem & ~(g_pg - 1), end = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen);
        if (!state || !gen) die("脏页表分配失败（%zu 页）", np);
        // 旧数组不 free：信号处理里可能仍有极短暂的陈旧读者，泄漏量 = 每页 9 字节。
        // The old array is not freed: the signal handler may still have a very brief stale reader; leak = 9 bytes per page.
        r->cap = np;
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen);
    }
    r->base = base; r->end = end; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
    pthread_mutex_unlock(&g_slot_mu);
}
// 池销毁：先把仍受保护的页还原成可写（池内存归还游戏后可能另作他用），再标失效
// Pool destruction: first restore still-protected pages to writable (the pool memory may be reused for something else once returned to the game), then mark invalid
void nvn_dirty_remove_range(const void *mem) {
    pthread_mutex_lock(&g_slot_mu);
    range_t *r = find((uintptr_t)mem);
    if (r) { prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); }
    pthread_mutex_unlock(&g_slot_mu);
}
int nvn_dirty_tracked(const void *addr, size_t len) {
    range_t *r = find((uintptr_t)addr); return r && (uintptr_t)addr + len <= r->end;
}
// 设只读：先把页标成 BUSY，mprotect 落地后才标 PROT（次序与不变式见文件头的状态说明）
// Set read-only: mark the page BUSY first, and mark it PROT only after mprotect has landed (for the order and the invariant see the state notes at the top of the file)
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    range_t *r = find((uintptr_t)addr);
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    // 连续置成 PROT 的页合成一次 mprotect（逐页调用在首传大贴图时一帧上千次；选角页启动帧 5：4888 次）。
    // 已是 PROT / BUSY 的页断开连续段：不重复保护，也不碰别的线程正在改的页
    // Consecutive pages set to PROT are merged into one mprotect (per-page calls ran to over a thousand per frame when large textures were first uploaded; character select, startup frame 5: 4888 calls).
    // Pages already PROT / BUSY break a run: they are not protected again, and pages another thread is changing are left alone
    // TOTK (#90): a BUSY page is waited out (the run so far is protected first, so nothing of ours is BUSY meanwhile) and
    // looked at again. An unprotect in progress leaves the page writable with a generation the caller's stamp may already
    // cover: skipped, later writes to it never faulted and the texture stayed stale (letters missing in the glyph cache).
    uintptr_t run = 0; int open = 0;
    for (uintptr_t i = p; i <= q + 1; i++) {
        uint8_t st = PG_NONE;
        int took = i <= q && atomic_compare_exchange_strong(&r->state[i], &st, PG_BUSY);
        if (took && !open) { run = i; open = 1; }
        if (!took && open) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ); for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], PG_PROT); open = 0; }
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
    }
}
#endif
uint64_t nvn_dirty_now(void) { return atomic_load(&g_now); }
#if !defined(GAME_BOTW)
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    if (!nvn_dirty_tracked(addr, len)) return 1;   // 未跟踪时保守视为脏，宁可多传也不显示旧内容 | When untracked, conservatively treat as dirty: better to upload more than to show stale content
    range_t *r = find((uintptr_t)addr);
    if (atomic_load(&r->latest) <= stamp) return 0;   // TOTK: nothing in the whole pool was written since the stamp (no per-page scan)
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    for (uintptr_t i = p; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;   // 上传前最后一次写的代号 ≤ 戳；之后的写必 > 戳 | The generation of the last write before upload is <= the stamp; any later write must be > the stamp
    return 0;
}
#endif
#if defined(GAME_BOTW)
/* BOTW versions of the functions above: a pool's pages can lie in several ranges (its own gaps and the neighbours' shared
   pages, see g_rmem), so the lookups walk range by range; a page in no live range makes the span untracked. */
static void range_put(int slot, int n, uintptr_t base, uintptr_t end, const void *mem) {   // under g_slot_mu
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen);
        if (!state || !gen) die("脏页表分配失败（%zu 页）", np);
        r->cap = np;   // the old arrays are not freed (see nvn_dirty_add_range above)
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen);
    }
    r->base = base; r->end = end; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
    g_rmem[slot] = (uintptr_t)mem; atomic_store(&g_rdying[slot], 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
}
static void ov_log(const char *what, _Atomic uint64_t *c, const void *mem, size_t size) {
    uint64_t k = atomic_fetch_add(c, 1) + 1;
    if (k <= 3 || !(k & (k - 1))) LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间重叠，%s（累计 %llu 次）", mem, size, what, (unsigned long long)k);
}
void nvn_dirty_add_range(const void *mem, size_t size) {
    static int inited;
    if (!inited) { inited = 1; g_pg = (uintptr_t)getpagesize(); g_shift = __builtin_ctzl(g_pg); mach_timebase_info(&g_tb); dm_fault_hook_register(on_fault); dm_guest_write_prep_register(prep_write); g_drec_on = getenv("DM_NVN_TILELOG") != NULL; }
    atomic_fetch_add(&g_adds_total, 1);
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr);
    uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    /* the live ranges this pool overlaps, by base; the pool gets one range for each gap between them */
    enum { MAX_OV = 16 }; uintptr_t ob[MAX_OV], oe[MAX_OV]; int no = 0, same = 0;
    for (int i = 0; i < n; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load_explicit(&r->live, memory_order_acquire) || ne <= r->base || nb >= r->end) continue;
        same |= g_rmem[i] == (uintptr_t)mem;
        if (no == MAX_OV) { ov_log("重叠区间太多，不另行跟踪", &g_ov_many, mem, size); pthread_mutex_unlock(&g_slot_mu); return; }
        int k = no++; while (k && ob[k - 1] > r->base) { ob[k] = ob[k - 1]; oe[k] = oe[k - 1]; k--; }
        ob[k] = r->base; oe[k] = r->end;
    }
    if (same) ov_log("起点与另一个池相同", &g_ov_same, mem, size);
    int made = 0;
    for (int k = 0; k <= no; k++) {
        uintptr_t gb = k ? oe[k - 1] : nb, ge = k < no ? ob[k] : ne;
        if (gb < nb) gb = nb;
        if (ge > ne) ge = ne;
        if (gb >= ge) continue;
        int slot = -1;
        for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
        if (slot < 0) {
            if (n >= MAX_RANGE) {
                int expected = 0;
                if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
                break;
            }
            slot = n;
        }
        range_put(slot, n, gb, ge, mem); made++;
        if (slot == n) n++;
    }
    if (no) ov_log(made ? "只跟踪它自己的页" : "整个在已跟踪区间内，由该区间跟踪", made ? &g_ov_split : &g_ov_inside, mem, size);
    pthread_mutex_unlock(&g_slot_mu);
}
void nvn_dirty_remove_range(const void *mem) {
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr), found = 0;
    for (int i = 0; i < n; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load_explicit(&r->live, memory_order_acquire) || g_rmem[i] != (uintptr_t)mem) continue;
        atomic_store(&g_rdying[i], 1);   // before the unprotect: see protect_seg
        prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); found++;
    }
    /* "now" moves on: a texture of a neighbour pool that crossed into the removed range is untracked from here on, and the
       replay's shortcut (nothing written since the last look = clean, nvn_mtl.m) must look again */
    if (found) atomic_fetch_add(&g_now, 1);
    if (!found) { uint64_t k = atomic_fetch_add(&g_rm_none, 1) + 1;
        if (k <= 3 || !(k & (k - 1))) LOG("脏页跟踪：销毁的池 %p 没有自己的跟踪区间，别的池的区间不动（累计 %llu 次）", mem, (unsigned long long)k); }
    pthread_mutex_unlock(&g_slot_mu);
}
int nvn_dirty_tracked(const void *addr, size_t len) {
    uintptr_t a = (uintptr_t)addr, e = a + len;
    do { range_t *r = find(a); if (!r) return 0; a = r->end; } while (a < e);
    return 1;
}
/* Set read-only the pages of [a, e) in range r (as nvn_dirty_protect above). A run is set read-only only if the range is not
   being removed: the remover sets g_rdying before it unprotects, so either this sees the flag or the remover meets the
   run's pages BUSY, waits, and unprotects them. */
static void protect_seg(range_t *r, uintptr_t a, uintptr_t e) {
    uintptr_t p = (a - r->base) >> g_shift, q = (e - 1 - r->base) >> g_shift, run = 0; int open = 0;
    _Atomic uint8_t *dying = &g_rdying[r - g_r];
    for (uintptr_t i = p; i <= q + 1; i++) {
        uint8_t st = PG_NONE;
        int took = i <= q && atomic_compare_exchange_strong(&r->state[i], &st, PG_BUSY);
        if (took && !open) { run = i; open = 1; }
        if (!took && open) {
            int keep = !atomic_load(dying);
            if (keep) mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ);
            for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], keep ? PG_PROT : PG_NONE);
            open = 0; }
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
    }
}
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) { range_t *r = find(a); if (!r) return; uintptr_t stop = e < r->end ? e : r->end; protect_seg(r, a, stop); a = stop; }
}
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); if (!r) return 1;   // untracked: dirty
        uintptr_t stop = e < r->end ? e : r->end;
        if (atomic_load(&r->latest) > stamp)
            for (uintptr_t i = (a - r->base) >> g_shift, q = (stop - 1 - r->base) >> g_shift; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;
        a = stop;
    }
    return 0;
}
/* GPU writes (as above), over up to 4 ranges */
typedef struct { int n; range_t *r[4]; uintptr_t p0[4], p1[4]; uint8_t *was[4]; } gpu_write_tok;
void nvn_dirty_gpu_write_end(void *tok);
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return NULL;
    gpu_write_tok *t = calloc(1, sizeof *t); if (!t) return NULL;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); uintptr_t stop = r ? (e < r->end ? e : r->end) : e;
        uintptr_t p0 = r ? (a - r->base) >> g_shift : 0, p1 = r ? (stop - 1 - r->base) >> g_shift : 0;
        uint8_t *was = r && t->n < 4 ? calloc(p1 - p0 + 1, 1) : NULL;
        if (!was) { nvn_dirty_gpu_write_end(t); return NULL; }   // a range went away meanwhile, or more than 4: writes fault as usual
        int k = t->n++; t->r[k] = r; t->p0[k] = p0; t->p1[k] = p1; t->was[k] = was;
        for (uintptr_t p = p0; p <= p1; p++) {
            for (;;) { uint8_t st = PG_PROT;
                if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
                if (st != PG_BUSY || !busy_wait(r, p)) break; }
        }
        a = stop;
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (int k = 0; k < t->n; k++) {
        range_t *r = t->r[k]; int keep = !atomic_load(&g_rdying[r - g_r]);   // a range being removed gets its pages back writable
        for (uintptr_t p = t->p0[k]; p <= t->p1[k]; p++) if (t->was[k][p - t->p0[k]]) { if (keep) mp(r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&r->state[p], keep ? PG_PROT : PG_NONE); }
        free(t->was[k]);
    }
    free(t);
}
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
typedef struct { range_t *r; uintptr_t p0, p1; uint8_t *was; } gpu_write_tok;
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len) return NULL;
    range_t *r = find((uintptr_t)addr); if (!r || (uintptr_t)addr + len > r->end) return NULL;
    uintptr_t a = (uintptr_t)addr, p0 = (a - r->base) >> g_shift, p1 = (a + len - 1 - r->base) >> g_shift;
    gpu_write_tok *t = malloc(sizeof *t); uint8_t *was = calloc(p1 - p0 + 1, 1); if (!t || !was) { free(t); free(was); return NULL; }
    *t = (gpu_write_tok){ r, p0, p1, was };
    for (uintptr_t p = p0; p <= p1; p++) {
        for (;;) { uint8_t st = PG_PROT;
            if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
            if (st != PG_BUSY || !busy_wait(r, p)) break; }
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (uintptr_t p = t->p0; p <= t->p1; p++) if (t->was[p - t->p0]) { mp(t->r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&t->r->state[p], PG_PROT); }
    free(t->was); free(t);
}

void nvn_dirty_add_range(const void *mem, size_t size) {
    static int inited;
    if (!inited) { inited = 1; g_pg = (uintptr_t)getpagesize(); g_shift = __builtin_ctzl(g_pg); mach_timebase_info(&g_tb); dm_fault_hook_register(on_fault); dm_guest_write_prep_register(prep_write); g_drec_on = getenv("DM_NVN_TILELOG") != NULL; }
    atomic_fetch_add(&g_adds_total, 1);
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr);
    int slot = -1;
    {   /* TOTK: a pool created over memory that another live pool already covers must not get a second tracking range: find() returns
           the first live range for an address, so a fault on a page protected under the older range would be looked up in the newer one
           (state NONE, generation 0) and reported as a crash. Inside an existing range the pages are tracked already; any other overlap
           leaves the new pool untracked (its textures are treated as always dirty, which is safe). */
        uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
        for (int i = 0; i < n; i++) {
            if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
            static _Atomic int said; int expected = 0;
            if (atomic_compare_exchange_strong(&said, &expected, 1))
                LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间 %#lx-%#lx 重叠，%s", mem, size, (unsigned long)g_r[i].base, (unsigned long)g_r[i].end,
                    nb >= g_r[i].base && ne <= g_r[i].end ? "已由该区间跟踪" : "不另行跟踪");
            pthread_mutex_unlock(&g_slot_mu); return;
        }
    }
    for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
    if (slot < 0) {
        if (n >= MAX_RANGE) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
            pthread_mutex_unlock(&g_slot_mu); return;
        }
        slot = n;
    }
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    uintptr_t base = (uintptr_t)mem & ~(g_pg - 1), end = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen);
        if (!state || !gen) die("脏页表分配失败（%zu 页）", np);
        // 旧数组不 free：信号处理里可能仍有极短暂的陈旧读者，泄漏量 = 每页 9 字节。
        // The old array is not freed: the signal handler may still have a very brief stale reader; leak = 9 bytes per page.
        r->cap = np;
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen);
    }
    r->base = base; r->end = end; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
    pthread_mutex_unlock(&g_slot_mu);
}
// 池销毁：先把仍受保护的页还原成可写（池内存归还游戏后可能另作他用），再标失效
// Pool destruction: first restore still-protected pages to writable (the pool memory may be reused for something else once returned to the game), then mark invalid
void nvn_dirty_remove_range(const void *mem) {
    pthread_mutex_lock(&g_slot_mu);
    range_t *r = find((uintptr_t)mem);
    if (r) { prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); }
    pthread_mutex_unlock(&g_slot_mu);
}
int nvn_dirty_tracked(const void *addr, size_t len) {
    range_t *r = find((uintptr_t)addr); return r && (uintptr_t)addr + len <= r->end;
}
// 设只读：先把页标成 BUSY，mprotect 落地后才标 PROT（次序与不变式见文件头的状态说明）
// Set read-only: mark the page BUSY first, and mark it PROT only after mprotect has landed (for the order and the invariant see the state notes at the top of the file)
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    range_t *r = find((uintptr_t)addr);
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    // 连续置成 PROT 的页合成一次 mprotect（逐页调用在首传大贴图时一帧上千次；选角页启动帧 5：4888 次）。
    // 已是 PROT / BUSY 的页断开连续段：不重复保护，也不碰别的线程正在改的页
    // Consecutive pages set to PROT are merged into one mprotect (per-page calls ran to over a thousand per frame when large textures were first uploaded; character select, startup frame 5: 4888 calls).
    // Pages already PROT / BUSY break a run: they are not protected again, and pages another thread is changing are left alone
    uintptr_t run = 0; int open = 0;
    for (uintptr_t i = p; i <= q + 1; i++) {
        uint8_t st = PG_NONE;
        int took = i <= q && atomic_compare_exchange_strong(&r->state[i], &st, PG_BUSY);
        if (took && !open) { run = i; open = 1; }
        if (!took && open) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ); for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], PG_PROT); open = 0; }
    }
}
uint64_t nvn_dirty_now(void) { return atomic_load(&g_now); }
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    if (!nvn_dirty_tracked(addr, len)) return 1;   // 未跟踪时保守视为脏，宁可多传也不显示旧内容 | When untracked, conservatively treat as dirty: better to upload more than to show stale content
    range_t *r = find((uintptr_t)addr);
    if (atomic_load(&r->latest) <= stamp) return 0;   // TOTK: nothing in the whole pool was written since the stamp (no per-page scan)
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    for (uintptr_t i = p; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;   // 上传前最后一次写的代号 ≤ 戳；之后的写必 > 戳 | The generation of the last write before upload is <= the stamp; any later write must be > the stamp
    return 0;
}
#elif defined(GAME_WONDER)
#if !defined(GAME_BOTW)
typedef struct { range_t *r; uintptr_t p0, p1; uint8_t *was; } gpu_write_tok;
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len) return NULL;
    range_t *r = find((uintptr_t)addr); if (!r || (uintptr_t)addr + len > r->end) return NULL;
    uintptr_t a = (uintptr_t)addr, p0 = (a - r->base) >> g_shift, p1 = (a + len - 1 - r->base) >> g_shift;
    gpu_write_tok *t = malloc(sizeof *t); uint8_t *was = calloc(p1 - p0 + 1, 1); if (!t || !was) { free(t); free(was); return NULL; }
    *t = (gpu_write_tok){ r, p0, p1, was };
    for (uintptr_t p = p0; p <= p1; p++) {
        for (;;) { uint8_t st = PG_PROT;
            if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
            if (st != PG_BUSY || !busy_wait(r, p)) break; }
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (uintptr_t p = t->p0; p <= t->p1; p++) if (t->was[p - t->p0]) { mp(t->r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&t->r->state[p], PG_PROT); }
    free(t->was); free(t);
}
#endif

#if !defined(GAME_BOTW)
void nvn_dirty_add_range(const void *mem, size_t size) {
    static int inited;
    if (!inited) { inited = 1; g_pg = (uintptr_t)getpagesize(); g_shift = __builtin_ctzl(g_pg); mach_timebase_info(&g_tb); dirty_fast_init(); dm_fault_hook_register(on_fault); dm_guest_write_prep_register(prep_write); g_drec_on = getenv("DM_NVN_TILELOG") != NULL; }
    atomic_fetch_add(&g_adds_total, 1);
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr);
    int slot = -1;
    {   /* TOTK: a pool created over memory that another live pool already covers must not get a second tracking range: find() returns
           the first live range for an address, so a fault on a page protected under the older range would be looked up in the newer one
           (state NONE, generation 0) and reported as a crash. Inside an existing range the pages are tracked already; any other overlap
           leaves the new pool untracked (its textures are treated as always dirty, which is safe). */
        uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
        for (int i = 0; i < n; i++) {
            if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
            static _Atomic int said; int expected = 0;
            if (atomic_compare_exchange_strong(&said, &expected, 1))
                LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间 %#lx-%#lx 重叠，%s", mem, size, (unsigned long)g_r[i].base, (unsigned long)g_r[i].end,
                    nb >= g_r[i].base && ne <= g_r[i].end ? "已由该区间跟踪" : "不另行跟踪");
            pthread_mutex_unlock(&g_slot_mu); return;
        }
    }
    for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
    if (slot < 0) {
        if (n >= MAX_RANGE) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
            pthread_mutex_unlock(&g_slot_mu); return;
        }
        slot = n;
    }
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    uintptr_t base = (uintptr_t)mem & ~(g_pg - 1), end = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen, *blk = r->blk;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen); blk = calloc(blk_count(np), sizeof *blk);
        if (!state || !gen || !blk) die("脏页表分配失败（%zu 页）", np);
        // 旧数组不 free：信号处理里可能仍有极短暂的陈旧读者，泄漏量 = 每页 9 字节。
        // The old array is not freed: the signal handler may still have a very brief stale reader; leak = 9 bytes per page.
        r->cap = np;
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen); memset((void *)blk, 0, blk_count(np) * sizeof *blk);
    }
    r->base = base; r->end = end; r->state = state; r->gen = gen; r->blk = blk; atomic_store(&r->latest, 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
    pthread_mutex_unlock(&g_slot_mu);
}
// 池销毁：先把仍受保护的页还原成可写（池内存归还游戏后可能另作他用），再标失效
// Pool destruction: first restore still-protected pages to writable (the pool memory may be reused for something else once returned to the game), then mark invalid
void nvn_dirty_remove_range(const void *mem) {
    pthread_mutex_lock(&g_slot_mu);
    range_t *r = find((uintptr_t)mem);
    if (r) { prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); }
    pthread_mutex_unlock(&g_slot_mu);
}
int nvn_dirty_tracked(const void *addr, size_t len) {
    range_t *r = find((uintptr_t)addr); return r && (uintptr_t)addr + len <= r->end;
}
// 设只读：先把页标成 BUSY，mprotect 落地后才标 PROT（次序与不变式见文件头的状态说明）
// Set read-only: mark the page BUSY first, and mark it PROT only after mprotect has landed (for the order and the invariant see the state notes at the top of the file)
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    range_t *r = find((uintptr_t)addr);
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    // 连续置成 PROT 的页合成一次 mprotect（逐页调用在首传大贴图时一帧上千次；选角页启动帧 5：4888 次）。
    // 已是 PROT / BUSY 的页断开连续段：不重复保护，也不碰别的线程正在改的页
    // Consecutive pages set to PROT are merged into one mprotect (per-page calls ran to over a thousand per frame when large textures were first uploaded; character select, startup frame 5: 4888 calls).
    // Pages already PROT / BUSY break a run: they are not protected again, and pages another thread is changing are left alone
    // TOTK (#90): a BUSY page is waited out (the run so far is protected first, so nothing of ours is BUSY meanwhile) and
    // looked at again. An unprotect in progress leaves the page writable with a generation the caller's stamp may already
    // cover: skipped, later writes to it never faulted and the texture stayed stale (letters missing in the glyph cache).
    uintptr_t run = 0; int open = 0;
    for (uintptr_t i = p; i <= q + 1; i++) {
        uint8_t st = PG_NONE;
        int took = i <= q && atomic_compare_exchange_strong(&r->state[i], &st, PG_BUSY);
        if (took && !open) { run = i; open = 1; }
        if (!took && open) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ); for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], PG_PROT); open = 0; }
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
    }
}
#endif
uint64_t nvn_dirty_now(void) { return atomic_load(&g_now); }
#if !defined(GAME_BOTW)
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    if (!nvn_dirty_tracked(addr, len)) return 1;   // 未跟踪时保守视为脏，宁可多传也不显示旧内容 | When untracked, conservatively treat as dirty: better to upload more than to show stale content
    range_t *r = find((uintptr_t)addr);
    if (atomic_load(&r->latest) <= stamp) return 0;   // TOTK: nothing in the whole pool was written since the stamp (no per-page scan)
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    return pages_since(r, p, q, stamp);   // 上传前最后一次写的代号 ≤ 戳；之后的写必 > 戳 | The generation of the last write before upload is <= the stamp; any later write must be > the stamp
}
#endif
#if defined(GAME_BOTW)
/* BOTW versions of the functions above: a pool's pages can lie in several ranges (its own gaps and the neighbours' shared
   pages, see g_rmem), so the lookups walk range by range; a page in no live range makes the span untracked. */
static void range_put(int slot, int n, uintptr_t base, uintptr_t end, const void *mem) {   // under g_slot_mu
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen, *blk = r->blk;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen); blk = calloc(blk_count(np), sizeof *blk);
        if (!state || !gen || !blk) die("脏页表分配失败（%zu 页）", np);
        r->cap = np;   // the old arrays are not freed (see nvn_dirty_add_range above)
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen); memset((void *)blk, 0, blk_count(np) * sizeof *blk);
    }
    r->base = base; r->end = end; r->state = state; r->gen = gen; r->blk = blk; atomic_store(&r->latest, 0);
    g_rmem[slot] = (uintptr_t)mem; atomic_store(&g_rdying[slot], 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
}
static void ov_log(const char *what, _Atomic uint64_t *c, const void *mem, size_t size) {
    uint64_t k = atomic_fetch_add(c, 1) + 1;
    if (k <= 3 || !(k & (k - 1))) LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间重叠，%s（累计 %llu 次）", mem, size, what, (unsigned long long)k);
}
void nvn_dirty_add_range(const void *mem, size_t size) {
    static int inited;
    if (!inited) { inited = 1; g_pg = (uintptr_t)getpagesize(); g_shift = __builtin_ctzl(g_pg); mach_timebase_info(&g_tb); dirty_fast_init(); dm_fault_hook_register(on_fault); dm_guest_write_prep_register(prep_write); g_drec_on = getenv("DM_NVN_TILELOG") != NULL; }
    atomic_fetch_add(&g_adds_total, 1);
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr);
    uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    /* the live ranges this pool overlaps, by base; the pool gets one range for each gap between them */
    enum { MAX_OV = 16 }; uintptr_t ob[MAX_OV], oe[MAX_OV]; int no = 0, same = 0;
    for (int i = 0; i < n; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load_explicit(&r->live, memory_order_acquire) || ne <= r->base || nb >= r->end) continue;
        same |= g_rmem[i] == (uintptr_t)mem;
        if (no == MAX_OV) { ov_log("重叠区间太多，不另行跟踪", &g_ov_many, mem, size); pthread_mutex_unlock(&g_slot_mu); return; }
        int k = no++; while (k && ob[k - 1] > r->base) { ob[k] = ob[k - 1]; oe[k] = oe[k - 1]; k--; }
        ob[k] = r->base; oe[k] = r->end;
    }
    if (same) ov_log("起点与另一个池相同", &g_ov_same, mem, size);
    int made = 0;
    for (int k = 0; k <= no; k++) {
        uintptr_t gb = k ? oe[k - 1] : nb, ge = k < no ? ob[k] : ne;
        if (gb < nb) gb = nb;
        if (ge > ne) ge = ne;
        if (gb >= ge) continue;
        int slot = -1;
        for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
        if (slot < 0) {
            if (n >= MAX_RANGE) {
                int expected = 0;
                if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
                break;
            }
            slot = n;
        }
        range_put(slot, n, gb, ge, mem); made++;
        if (slot == n) n++;
    }
    if (no) ov_log(made ? "只跟踪它自己的页" : "整个在已跟踪区间内，由该区间跟踪", made ? &g_ov_split : &g_ov_inside, mem, size);
    pthread_mutex_unlock(&g_slot_mu);
}
void nvn_dirty_remove_range(const void *mem) {
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr), found = 0;
    for (int i = 0; i < n; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load_explicit(&r->live, memory_order_acquire) || g_rmem[i] != (uintptr_t)mem) continue;
        atomic_store(&g_rdying[i], 1);   // before the unprotect: see protect_seg
        prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); found++;
    }
    /* "now" moves on: a texture of a neighbour pool that crossed into the removed range is untracked from here on, and the
       replay's shortcut (nothing written since the last look = clean, nvn_mtl.m) must look again */
    if (found) atomic_fetch_add(&g_now, 1);
    if (!found) { uint64_t k = atomic_fetch_add(&g_rm_none, 1) + 1;
        if (k <= 3 || !(k & (k - 1))) LOG("脏页跟踪：销毁的池 %p 没有自己的跟踪区间，别的池的区间不动（累计 %llu 次）", mem, (unsigned long long)k); }
    pthread_mutex_unlock(&g_slot_mu);
}
int nvn_dirty_tracked(const void *addr, size_t len) {
    uintptr_t a = (uintptr_t)addr, e = a + len;
    do { range_t *r = find(a); if (!r) return 0; a = r->end; } while (a < e);
    return 1;
}
/* Set read-only the pages of [a, e) in range r (as nvn_dirty_protect above). A run is set read-only only if the range is not
   being removed: the remover sets g_rdying before it unprotects, so either this sees the flag or the remover meets the
   run's pages BUSY, waits, and unprotects them. */
static void protect_seg(range_t *r, uintptr_t a, uintptr_t e) {
    uintptr_t p = (a - r->base) >> g_shift, q = (e - 1 - r->base) >> g_shift, run = 0; int open = 0;
    _Atomic uint8_t *dying = &g_rdying[r - g_r];
    for (uintptr_t i = p; i <= q + 1; i++) {
        uint8_t st = PG_NONE;
        int took = i <= q && atomic_compare_exchange_strong(&r->state[i], &st, PG_BUSY);
        if (took && !open) { run = i; open = 1; }
        if (!took && open) {
            int keep = !atomic_load(dying);
            if (keep) mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ);
            for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], keep ? PG_PROT : PG_NONE);
            open = 0; }
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
    }
}
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) { range_t *r = find(a); if (!r) return; uintptr_t stop = e < r->end ? e : r->end; protect_seg(r, a, stop); a = stop; }
}
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); if (!r) return 1;   // untracked: dirty
        uintptr_t stop = e < r->end ? e : r->end;
        if (atomic_load(&r->latest) > stamp && pages_since(r, (a - r->base) >> g_shift, (stop - 1 - r->base) >> g_shift, stamp)) return 1;
        a = stop;
    }
    return 0;
}
/* GPU writes (as above), over up to 4 ranges */
typedef struct { int n; range_t *r[4]; uintptr_t p0[4], p1[4]; uint8_t *was[4]; } gpu_write_tok;
void nvn_dirty_gpu_write_end(void *tok);
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return NULL;
    gpu_write_tok *t = calloc(1, sizeof *t); if (!t) return NULL;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); uintptr_t stop = r ? (e < r->end ? e : r->end) : e;
        uintptr_t p0 = r ? (a - r->base) >> g_shift : 0, p1 = r ? (stop - 1 - r->base) >> g_shift : 0;
        uint8_t *was = r && t->n < 4 ? calloc(p1 - p0 + 1, 1) : NULL;
        if (!was) { nvn_dirty_gpu_write_end(t); return NULL; }   // a range went away meanwhile, or more than 4: writes fault as usual
        int k = t->n++; t->r[k] = r; t->p0[k] = p0; t->p1[k] = p1; t->was[k] = was;
        for (uintptr_t p = p0; p <= p1; p++) {
            for (;;) { uint8_t st = PG_PROT;
                if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
                if (st != PG_BUSY || !busy_wait(r, p)) break; }
        }
        a = stop;
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (int k = 0; k < t->n; k++) {
        range_t *r = t->r[k]; int keep = !atomic_load(&g_rdying[r - g_r]);   // a range being removed gets its pages back writable
        for (uintptr_t p = t->p0[k]; p <= t->p1[k]; p++) if (t->was[k][p - t->p0[k]]) { if (keep) mp(r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&r->state[p], keep ? PG_PROT : PG_NONE); }
        free(t->was[k]);
    }
    free(t);
}
#endif
#else
#if defined(GAME_PSV)
typedef struct gpu_write_tok { range_t *r; uintptr_t p0, p1; uint8_t *was; struct gpu_write_tok *next; } gpu_write_tok;
static gpu_write_tok *gpu_write_begin_in(range_t *r, uintptr_t a, size_t len);
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {   /* one token per tracked range the span crosses */
    if (!len || !nvn_dirty_tracked(addr, len)) return NULL;
    gpu_write_tok *head = NULL;
    for (uintptr_t a = (uintptr_t)addr, e = a + len; a < e; ) {
        range_t *r = find(a); if (!r) break;
        uintptr_t stop = e < r->end ? e : r->end; gpu_write_tok *t = gpu_write_begin_in(r, a, stop - a);
        if (t) { t->next = head; head = t; }
        a = stop;
    }
    return head;
}
static gpu_write_tok *gpu_write_begin_in(range_t *r, uintptr_t a, size_t len) {
    uintptr_t p0 = (a - r->base) >> g_shift, p1 = (a + len - 1 - r->base) >> g_shift;
    gpu_write_tok *t = malloc(sizeof *t); uint8_t *was = calloc(p1 - p0 + 1, 1); if (!t || !was) { free(t); free(was); return NULL; }
    *t = (gpu_write_tok){ r, p0, p1, was, NULL };
    for (uintptr_t p = p0; p <= p1; p++) {
        for (;;) { uint8_t st = PG_PROT;
            if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
            if (st != PG_BUSY || !busy_wait(r, p)) break; }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)

uint64_t nvn_dirty_now(void) { return atomic_load(&g_now); }
/* BOTW versions of the functions above: a pool's pages can lie in several ranges (its own gaps and the neighbours' shared
   pages, see g_rmem), so the lookups walk range by range; a page in no live range makes the span untracked. */
static void range_put(int slot, int n, uintptr_t base, uintptr_t end, const void *mem) {   // under g_slot_mu
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen);
        if (!state || !gen) die("脏页表分配失败（%zu 页）", np);
        r->cap = np;   // the old arrays are not freed (see nvn_dirty_add_range above)
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen);
#else
typedef struct { range_t *r; uintptr_t p0, p1; uint8_t *was; } gpu_write_tok;
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len) return NULL;
    range_t *r = find((uintptr_t)addr); if (!r || (uintptr_t)addr + len > r->end) return NULL;
    uintptr_t a = (uintptr_t)addr, p0 = (a - r->base) >> g_shift, p1 = (a + len - 1 - r->base) >> g_shift;
    gpu_write_tok *t = malloc(sizeof *t); uint8_t *was = calloc(p1 - p0 + 1, 1); if (!t || !was) { free(t); free(was); return NULL; }
    *t = (gpu_write_tok){ r, p0, p1, was };
    for (uintptr_t p = p0; p <= p1; p++) {
        for (;;) { uint8_t st = PG_PROT;
            if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
            if (st != PG_BUSY || !busy_wait(r, p)) break; }
#endif
    }
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    r->base = base; r->end = end; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
    g_rmem[slot] = (uintptr_t)mem; atomic_store(&g_rdying[slot], 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
#else
    return t;
#endif
}
#if defined(GAME_PSV)
void nvn_dirty_gpu_write_end(void *tok) {
    for (gpu_write_tok *t = tok, *next; t; t = next) {
        next = t->next;
        for (uintptr_t p = t->p0; p <= t->p1; p++) if (t->was[p - t->p0]) { mp(t->r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&t->r->state[p], PG_PROT); }
        free(t->was); free(t);
    }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static void ov_log(const char *what, _Atomic uint64_t *c, const void *mem, size_t size) {
    uint64_t k = atomic_fetch_add(c, 1) + 1;
    if (k <= 3 || !(k & (k - 1))) LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间重叠，%s（累计 %llu 次）", mem, size, what, (unsigned long long)k);
#else
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (uintptr_t p = t->p0; p <= t->p1; p++) if (t->was[p - t->p0]) { mp(t->r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&t->r->state[p], PG_PROT); }
    free(t->was); free(t);
#endif
}
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else

#endif
void nvn_dirty_add_range(const void *mem, size_t size) {
    static int inited;
    if (!inited) { inited = 1; g_pg = (uintptr_t)getpagesize(); g_shift = __builtin_ctzl(g_pg); mach_timebase_info(&g_tb); dm_fault_hook_register(on_fault); dm_guest_write_prep_register(prep_write); g_drec_on = getenv("DM_NVN_TILELOG") != NULL; }
    atomic_fetch_add(&g_adds_total, 1);
    pthread_mutex_lock(&g_slot_mu);
    int n = atomic_load(&g_nr);
#if defined(GAME_PSV)
    int slot = -1;
    uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    {   /* a pool created over memory that another live pool already covers must not get a second tracking range: find() returns
           the first live range for an address, so a fault on a page protected under the older range would be looked up in the newer one
           (state NONE, generation 0) and reported as a crash. Inside an existing range the pages are tracked already.
           Pokémon Violet (2026-11-01): NVN pools are 4 KiB aligned and Mac pages 16 KiB, so neighbouring pools share their edge
           pages. A new pool that overlaps others only there is tracked from the first page after them to the last page before
           them; its textures that start or end in a shared page are covered back to back (nvn_dirty_tracked). Before, the
           whole pool went untracked and its textures were uploaded again on every use: 53 static textures, 30 MB per frame
           in the grassland. An overlap in the middle still leaves the new pool untracked (always dirty, which is safe). */
        for (int changed = 1; changed && nb < ne; ) {
            changed = 0;
            for (int i = 0; i < n; i++) {
                if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
                if (g_r[i].base <= nb) { nb = g_r[i].end; changed = 1; }
                else if (g_r[i].end >= ne) { ne = g_r[i].base; changed = 1; }
            }
        }
        for (int i = 0; i < n && nb < ne; i++) {
            if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
            static _Atomic int said; int expected = 0;
            if (atomic_compare_exchange_strong(&said, &expected, 1))
                LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间 %#lx-%#lx 中间重叠，不另行跟踪", mem, size, (unsigned long)g_r[i].base, (unsigned long)g_r[i].end);
            pthread_mutex_unlock(&g_slot_mu); return;
        }
        if (nb >= ne) { pthread_mutex_unlock(&g_slot_mu); return; }   /* covered by tracked ranges already */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
    /* the live ranges this pool overlaps, by base; the pool gets one range for each gap between them */
    enum { MAX_OV = 16 }; uintptr_t ob[MAX_OV], oe[MAX_OV]; int no = 0, same = 0;
    for (int i = 0; i < n; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load_explicit(&r->live, memory_order_acquire) || ne <= r->base || nb >= r->end) continue;
        same |= g_rmem[i] == (uintptr_t)mem;
        if (no == MAX_OV) { ov_log("重叠区间太多，不另行跟踪", &g_ov_many, mem, size); pthread_mutex_unlock(&g_slot_mu); return; }
        int k = no++; while (k && ob[k - 1] > r->base) { ob[k] = ob[k - 1]; oe[k] = oe[k - 1]; k--; }
        ob[k] = r->base; oe[k] = r->end;
    }
    if (same) ov_log("起点与另一个池相同", &g_ov_same, mem, size);
    int made = 0;
    for (int k = 0; k <= no; k++) {
        uintptr_t gb = k ? oe[k - 1] : nb, ge = k < no ? ob[k] : ne;
        if (gb < nb) gb = nb;
        if (ge > ne) ge = ne;
        if (gb >= ge) continue;
        int slot = -1;
        for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
        if (slot < 0) {
            if (n >= MAX_RANGE) {
                int expected = 0;
                if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
                break;
            }
            slot = n;
        }
        range_put(slot, n, gb, ge, mem); made++;
        if (slot == n) n++;
#else
    int slot = -1;
#if defined(GAME_EOW)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
#endif
#endif
    {   /* TOTK: a pool created over memory that another live pool already covers must not get a second tracking range: find() returns
           the first live range for an address, so a fault on a page protected under the older range would be looked up in the newer one
           (state NONE, generation 0) and reported as a crash. Inside an existing range the pages are tracked already; any other overlap
           leaves the new pool untracked (its textures are treated as always dirty, which is safe). */
#if defined(GAME_EOW)
        uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        /* Kirby: Switch pools are 4 KiB aligned and packed back to back, so a pool often shares its first or last 16 KiB host
           page with the pool beside it. That one shared page stays with the older range and the rest of the new pool is
           tracked: left untracked, every texture in it was re-uploaded on every frame (about 400 per frame in the first
           stage, most of the replay's CPU time). Textures on the shared page are looked up in the older range and fall
           back to "always dirty", as before. */
        for (int trimmed = 1; trimmed && nb < ne; ) {
            trimmed = 0;
            for (int i = 0; i < n; i++) {
                if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
                if (g_r[i].base <= nb && g_r[i].end == nb + g_pg && ne > nb + g_pg) { nb += g_pg; trimmed = 1; }
                else if (g_r[i].end >= ne && g_r[i].base == ne - g_pg && ne - g_pg > nb) { ne -= g_pg; trimmed = 1; }
            }
        }
#else
        uintptr_t nb = (uintptr_t)mem & ~(g_pg - 1), ne = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
#endif
#endif
        for (int i = 0; i < n; i++) {
            if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire) || ne <= g_r[i].base || nb >= g_r[i].end) continue;
            static _Atomic int said; int expected = 0;
            if (atomic_compare_exchange_strong(&said, &expected, 1))
                LOG("脏页跟踪：池 %p+%#zx 与已跟踪区间 %#lx-%#lx 重叠，%s", mem, size, (unsigned long)g_r[i].base, (unsigned long)g_r[i].end,
                    nb >= g_r[i].base && ne <= g_r[i].end ? "已由该区间跟踪" : "不另行跟踪");
            pthread_mutex_unlock(&g_slot_mu); return;
        }
#endif
    }
#if defined(GAME_PSV)
    for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
    if (slot < 0) {
        if (n >= MAX_RANGE) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
            pthread_mutex_unlock(&g_slot_mu); return;
        }
        slot = n;
    }
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
    uintptr_t base = nb, end = ne;
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen);
        if (!state || !gen) die("脏页表分配失败（%zu 页）", np);
        // 旧数组不 free：信号处理里可能仍有极短暂的陈旧读者，泄漏量 = 每页 9 字节。
        // The old array is not freed: the signal handler may still have a very brief stale reader; leak = 9 bytes per page.
        r->cap = np;
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen);
    }
    r->base = base; r->end = end; r->state = state; r->gen = gen; r->owner = mem; atomic_store(&r->latest, 0);
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
    ix_insert(slot); ix_check("add");
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (no) ov_log(made ? "只跟踪它自己的页" : "整个在已跟踪区间内，由该区间跟踪", made ? &g_ov_split : &g_ov_inside, mem, size);
#else
    for (int i = 0; i < n; i++) if (!atomic_load_explicit(&g_r[i].live, memory_order_acquire)) { slot = i; break; }
    if (slot < 0) {
        if (n >= MAX_RANGE) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&g_overflow_logged, &expected, 1)) LOG("【红】脏页跟踪区间已满（%d），池 %p 不跟踪", MAX_RANGE, mem);
            pthread_mutex_unlock(&g_slot_mu); return;
        }
        slot = n;
    }
    { int lv = atomic_fetch_add(&g_live, 1) + 1, pk = atomic_load(&g_live_peak); while (lv > pk && !atomic_compare_exchange_weak(&g_live_peak, &pk, lv)) {} }
    range_t *r = &g_r[slot];
#if defined(GAME_EOW)
    uintptr_t base = (uintptr_t)mem & ~(g_pg - 1), end = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    if (nb >= ne) { pthread_mutex_unlock(&g_slot_mu); return; }   /* Kirby: nothing left after the shared pages */
    uintptr_t base = nb, end = ne;
#else
    uintptr_t base = (uintptr_t)mem & ~(g_pg - 1), end = ((uintptr_t)mem + size + g_pg - 1) & ~(g_pg - 1);
#endif
#endif
    size_t np = (end - base) >> g_shift;
    _Atomic uint8_t *state = r->state;
    _Atomic uint64_t *gen = r->gen;
    if (r->cap < np) {
        state = calloc(np, 1); gen = calloc(np, sizeof *gen);
        if (!state || !gen) die("脏页表分配失败（%zu 页）", np);
        // 旧数组不 free：信号处理里可能仍有极短暂的陈旧读者，泄漏量 = 每页 9 字节。
        // The old array is not freed: the signal handler may still have a very brief stale reader; leak = 9 bytes per page.
        r->cap = np;
    } else {
        memset((void *)state, 0, np); memset((void *)gen, 0, np * sizeof *gen);
    }
#if defined(GAME_EOW)
    r->base = base; r->end = end; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    r->base = base; r->end = end; r->pool = (uintptr_t)mem; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
#else
    r->base = base; r->end = end; r->state = state; r->gen = gen; atomic_store(&r->latest, 0);
#endif
#endif
    if (slot == n) atomic_store(&g_nr, n + 1);
    atomic_store_explicit(&r->live, 1, memory_order_release);
#endif
    pthread_mutex_unlock(&g_slot_mu);
}
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
// 池销毁：先把仍受保护的页还原成可写（池内存归还游戏后可能另作他用），再标失效
// Pool destruction: first restore still-protected pages to writable (the pool memory may be reused for something else once returned to the game), then mark invalid
#endif
void nvn_dirty_remove_range(const void *mem) {
    pthread_mutex_lock(&g_slot_mu);
#if defined(GAME_PSV)
    /* Pokémon Violet: the range this pool registered, not whatever range covers its address. A pool that overlapped a live
       range was never tracked (nvn_dirty_add_range); find() then returned the other pool's range and its finalize ended
       that tracking, so the other pool's textures were never seen as written again (stale textures). */
    range_t *r = NULL; int n = atomic_load(&g_nr);
    for (int i = 0; i < n; i++) if (atomic_load_explicit(&g_r[i].live, memory_order_acquire) && g_r[i].owner == mem) { r = &g_r[i]; break; }
    if (r) { prep_write((void *)r->base, r->end - r->base); ix_remove((int)(r - g_r)); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); ix_check("remove"); }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    int n = atomic_load(&g_nr), found = 0;
    for (int i = 0; i < n; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load_explicit(&r->live, memory_order_acquire) || g_rmem[i] != (uintptr_t)mem) continue;
        atomic_store(&g_rdying[i], 1);   // before the unprotect: see protect_seg
        prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); found++;
    }
    /* "now" moves on: a texture of a neighbour pool that crossed into the removed range is untracked from here on, and the
       replay's shortcut (nothing written since the last look = clean, nvn_mtl.m) must look again */
    if (found) atomic_fetch_add(&g_now, 1);
    if (!found) { uint64_t k = atomic_fetch_add(&g_rm_none, 1) + 1;
        if (k <= 3 || !(k & (k - 1))) LOG("脏页跟踪：销毁的池 %p 没有自己的跟踪区间，别的池的区间不动（累计 %llu 次）", mem, (unsigned long long)k); }
#else
#if defined(GAME_EOW)
    range_t *r = find((uintptr_t)mem);
    /* EoW: a pool inside another pool's range is tracked by that range (nvn_dirty_add_range); destroying the inner pool
       must not end tracking of the outer one. */
    if (r && r->base != ((uintptr_t)mem & ~(g_pg - 1))) r = NULL;
    if (r) { prep_write((void *)r->base, r->end - r->base);
        unsigned d = atomic_fetch_add(&g_dead_n, 1) % NDEAD; atomic_store(&g_dead[d].end, 0); atomic_store(&g_dead[d].base, r->base); atomic_store(&g_dead[d].end, r->end);
        atomic_store_explicit(&r->live, 0, memory_order_seq_cst); atomic_fetch_sub(&g_live, 1);
        mp(r->base, r->end - r->base, PROT_READ | PROT_WRITE); }   // EoW: pages a racing protect set read-only after prep_write
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    /* Kirby: by the pool it was added for, not by address: a trimmed pool starts on a page its neighbour tracks. */
    range_t *r = NULL;
    for (int i = 0, n = atomic_load(&g_nr); i < n && !r; i++) if (atomic_load_explicit(&g_r[i].live, memory_order_acquire) && g_r[i].pool == (uintptr_t)mem) r = &g_r[i];
#else
    range_t *r = find((uintptr_t)mem);
#endif
    if (r) { prep_write((void *)r->base, r->end - r->base); atomic_store_explicit(&r->live, 0, memory_order_release); atomic_fetch_sub(&g_live, 1); }
#endif
#endif
    pthread_mutex_unlock(&g_slot_mu);
}
#if defined(GAME_PSV)
/* Diagnostic: why a range is not tracked (DM_REUP_LOG). */
void nvn_dirty_explain(const void *addr, size_t len, char *out, size_t n) {
    uintptr_t a = (uintptr_t)addr; range_t *r = find(a);
    if (r) { snprintf(out, n, "in range %#lx-%#lx, end %s", (unsigned long)r->base, (unsigned long)r->end, a + len <= r->end ? "inside" : "past it"); return; }
    uintptr_t below = 0, above = UINTPTR_MAX; int nr = atomic_load(&g_nr);
    for (int i = 0; i < nr; i++) if (atomic_load(&g_r[i].live)) { if (g_r[i].end <= a && g_r[i].end > below) below = g_r[i].end; if (g_r[i].base > a && g_r[i].base < above) above = g_r[i].base; }
    snprintf(out, n, "no range (nearest end below %#lx, next base %#lx)", (unsigned long)below, (unsigned long)above);
}
/* Tracked = covered by tracked ranges back to back (one range, or neighbours that met at a shared edge page). */
int nvn_dirty_tracked(const void *addr, size_t len) { return nvn_dirty_tracked_span(addr, len); }
/* Covered by tracked ranges back to back (Pokémon Violet: a small pool made at the end of one tracked pool runs into the
   next): its write-protected pages are all the tracker's own. Only for that question; nvn_dirty_protect and the others
   work inside one range and keep using nvn_dirty_tracked. */
int nvn_dirty_tracked_span(const void *addr, size_t len) {
    uintptr_t a = (uintptr_t)addr, end = a + len;
    while (a < end) { range_t *r = find(a); if (!r || r->end <= a) return 0; a = r->end; }
    return 1;
}
/* Pokémon Violet: a pool can also lie only partly in tracked ranges (2026-10-30, a 0xb0000 pool at the end of one; the
   driver refused its zero-copy buffer at boot). Calls fn on each tracked part, returns how many there were. */
int nvn_dirty_each_tracked(const void *addr, size_t len, void (*fn)(void *, size_t)) {
    uintptr_t a = (uintptr_t)addr, end = a + len; int n = 0;
    while (a < end) {
        range_t *r = find(a);
        if (r && r->end > a) { uintptr_t e = r->end < end ? r->end : end; fn((void *)a, e - a); n++; a = e; continue; }
        /* Untracked here: jump to the next tracked range that starts inside, not page by page (every pool comes here) */
        uintptr_t next = end; int nr = atomic_load(&g_nr);
        for (int i = 0; i < nr; i++)
            if (atomic_load_explicit(&g_r[i].live, memory_order_acquire) && g_r[i].base > a && g_r[i].base < next) next = g_r[i].base;
        a = next;
    }
    return n;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
int nvn_dirty_tracked(const void *addr, size_t len) {
    uintptr_t a = (uintptr_t)addr, e = a + len;
    do { range_t *r = find(a); if (!r) return 0; a = r->end; } while (a < e);
    return 1;
#else
int nvn_dirty_tracked(const void *addr, size_t len) {
    range_t *r = find((uintptr_t)addr); return r && (uintptr_t)addr + len <= r->end;
#endif
}
#if defined(GAME_PSV)
// 设只读：先把页标成 BUSY，mprotect 落地后才标 PROT（次序与不变式见文件头的状态说明）
// Set read-only: mark the page BUSY first, and mark it PROT only after mprotect has landed (for the order and the invariant see the state notes at the top of the file)
static void protect_in(range_t *r, uintptr_t a, size_t len);
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    for (uintptr_t a = (uintptr_t)addr, e = a + len; a < e; ) {
        range_t *r = find(a); if (!r) return;
        uintptr_t stop = e < r->end ? e : r->end; protect_in(r, a, stop - a); a = stop;
    }
}
static void protect_in(range_t *r, uintptr_t a, size_t len) {
    uintptr_t p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    // 连续置成 PROT 的页合成一次 mprotect（逐页调用在首传大贴图时一帧上千次；选角页启动帧 5：4888 次）。
    // 已是 PROT / BUSY 的页断开连续段：不重复保护，也不碰别的线程正在改的页
    // Consecutive pages set to PROT are merged into one mprotect (per-page calls ran to over a thousand per frame when large textures were first uploaded; character select, startup frame 5: 4888 calls).
    // Pages already PROT / BUSY break a run: they are not protected again, and pages another thread is changing are left alone
    // (#90): a BUSY page is waited out (the run so far is protected first, so nothing of ours is BUSY meanwhile) and
    // looked at again. An unprotect in progress leaves the page writable with a generation the caller's stamp may already
    // cover: skipped, later writes to it never faulted and the texture stayed stale (letters missing in the glyph cache).
    uintptr_t run = 0; int open = 0;
#elif defined(GAME_SSBU)
/* Set read-only the pages of [a, e) in range r (as nvn_dirty_protect above). A run is set read-only only if the range is not
   being removed: the remover sets g_rdying before it unprotects, so either this sees the flag or the remover meets the
   run's pages BUSY, waits, and unprotects them. */
static void protect_seg(range_t *r, uintptr_t a, uintptr_t e) {
    uintptr_t p = (a - r->base) >> g_shift, q = (e - 1 - r->base) >> g_shift, run = 0; int open = 0;
    _Atomic uint8_t *dying = &g_rdying[r - g_r];
#elif defined(GAME_TMNT)
/* Set read-only the pages of [a, e) in range r (as nvn_dirty_protect above). A run is set read-only only if the range is not
   being removed: the remover sets g_rdying before it unprotects, so either this sees the flag or the remover meets the
   run's pages BUSY, waits, and unprotects them. */
static void protect_seg(range_t *r, uintptr_t a, uintptr_t e) {
    uintptr_t p = (a - r->base) >> g_shift, q = (e - 1 - r->base) >> g_shift, run = 0; int open = 0;
    pthread_mutex_lock(&g_create_mu);
    _Atomic uint8_t *dying = &g_rdying[r - g_r];
#else
// 设只读：先把页标成 BUSY，mprotect 落地后才标 PROT（次序与不变式见文件头的状态说明）
// Set read-only: mark the page BUSY first, and mark it PROT only after mprotect has landed (for the order and the invariant see the state notes at the top of the file)
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    range_t *r = find((uintptr_t)addr);
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    // 连续置成 PROT 的页合成一次 mprotect（逐页调用在首传大贴图时一帧上千次；选角页启动帧 5：4888 次）。
    // 已是 PROT / BUSY 的页断开连续段：不重复保护，也不碰别的线程正在改的页
    // Consecutive pages set to PROT are merged into one mprotect (per-page calls ran to over a thousand per frame when large textures were first uploaded; character select, startup frame 5: 4888 calls).
    // Pages already PROT / BUSY break a run: they are not protected again, and pages another thread is changing are left alone
    // TOTK (#90): a BUSY page is waited out (the run so far is protected first, so nothing of ours is BUSY meanwhile) and
    // looked at again. An unprotect in progress leaves the page writable with a generation the caller's stamp may already
    // cover: skipped, later writes to it never faulted and the texture stayed stale (letters missing in the glyph cache).
    uintptr_t run = 0; int open = 0;
#endif
    for (uintptr_t i = p; i <= q + 1; i++) {
        uint8_t st = PG_NONE;
        int took = i <= q && atomic_compare_exchange_strong(&r->state[i], &st, PG_BUSY);
        if (took && !open) { run = i; open = 1; }
#if defined(GAME_PSV)
        if (!took && open) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ); for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], PG_PROT); open = 0; }
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
#elif defined(GAME_SSBU)
        if (!took && open) {
            int keep = !atomic_load(dying);
            if (keep) mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ);
            for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], keep ? PG_PROT : PG_NONE);
            open = 0; }
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
#elif defined(GAME_TMNT)
        if (!took && open) {
            int keep = !atomic_load(dying);
            if (keep) mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ);
            for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], keep ? PG_PROT : PG_NONE);
            open = 0; }
        if (!took && st == PG_BUSY) {
            pthread_mutex_unlock(&g_create_mu);
            int ready = busy_wait(r, i);
            pthread_mutex_lock(&g_create_mu);
            if (ready) i--;
        }
    }
    pthread_mutex_unlock(&g_create_mu);
}
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) { range_t *r = find(a); if (!r) return; uintptr_t stop = e < r->end ? e : r->end; protect_seg(r, a, stop); a = stop; }
}
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); if (!r) return 1;   // untracked: dirty
        uintptr_t stop = e < r->end ? e : r->end;
        if (atomic_load(&r->latest) > stamp)
            for (uintptr_t i = (a - r->base) >> g_shift, q = (stop - 1 - r->base) >> g_shift; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;
        a = stop;
    }
    return 0;
}
/* GPU writes (as above), over up to 4 ranges */
typedef struct { int n; range_t *r[4]; uintptr_t p0[4], p1[4]; uint8_t *was[4]; } gpu_write_tok;
void nvn_dirty_gpu_write_end(void *tok);
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return NULL;
    gpu_write_tok *t = calloc(1, sizeof *t); if (!t) return NULL;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); uintptr_t stop = r ? (e < r->end ? e : r->end) : e;
        uintptr_t p0 = r ? (a - r->base) >> g_shift : 0, p1 = r ? (stop - 1 - r->base) >> g_shift : 0;
        uint8_t *was = r && t->n < 4 ? calloc(p1 - p0 + 1, 1) : NULL;
        if (!was) { nvn_dirty_gpu_write_end(t); return NULL; }   // a range went away meanwhile, or more than 4: writes fault as usual
        int k = t->n++; t->r[k] = r; t->p0[k] = p0; t->p1[k] = p1; t->was[k] = was;
        for (uintptr_t p = p0; p <= p1; p++) {
            for (;;) { uint8_t st = PG_PROT;
                if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
                if (st != PG_BUSY || !busy_wait(r, p)) break; }
        }
        a = stop;
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    pthread_mutex_lock(&g_create_mu);
    for (int k = 0; k < t->n; k++) {
        range_t *r = t->r[k]; int keep = !atomic_load(&g_rdying[r - g_r]);   // a range being removed gets its pages back writable
        for (uintptr_t p = t->p0[k]; p <= t->p1[k]; p++) if (t->was[k][p - t->p0[k]]) { if (keep) mp(r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&r->state[p], keep ? PG_PROT : PG_NONE); }
        free(t->was[k]);
    }
    pthread_mutex_unlock(&g_create_mu);
    free(t);
}
/* Hold both locks until Metal has created the buffer. Preparation happens before locking:
   an outstanding GPU write may need g_create_mu to finish and release a busy page. */
void nvn_dirty_pool_create_begin(void *addr, size_t len) {
    uint64_t start = mach_absolute_time();
    for (;;) {
        if (g_pg) prep_write(addr, len);
        pthread_mutex_lock(&g_slot_mu);
        pthread_mutex_lock(&g_create_mu);
        int ready = 1;
        if (g_pg) {
            uintptr_t a=(uintptr_t)addr, end=a+len;
            while (a<end) {
                range_t *r=find(a);
                if (!r) { a=(a+g_pg)&~(g_pg-1); continue; }
                uintptr_t stop=end<r->end?end:r->end;
                for (uintptr_t p=(a-r->base)>>g_shift,q=(stop-1-r->base)>>g_shift;p<=q;p++)
                    if (atomic_load(&r->state[p])!=PG_NONE) {ready=0;break;}
                if(!ready)break;
                a=stop;
            }
        }
        if (ready) return;
        pthread_mutex_unlock(&g_create_mu);
        pthread_mutex_unlock(&g_slot_mu);
        if (g_tb.denom && (mach_absolute_time() - start) * g_tb.numer / g_tb.denom > 5000000000ull)
            die("dirty tracker could not prepare writable pages for Metal pool creation");
        sched_yield();
#else
#if defined(GAME_EOW)
        if (!took && open) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ); for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], PG_PROT); open = 0;
            if (!atomic_load_explicit(&r->live, memory_order_seq_cst)) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ | PROT_WRITE); return; } }   // EoW: the pool was destroyed meanwhile
#else
        if (!took && open) { mp(r->base + (run << g_shift), (i - run) << g_shift, PROT_READ); for (uintptr_t k = run; k < i; k++) atomic_store(&r->state[k], PG_PROT); open = 0; }
#endif
        if (!took && st == PG_BUSY && busy_wait(r, i)) i--;   // this page again
#endif
    }
}
#if defined(GAME_PSV)
uint64_t nvn_dirty_now(void) { return atomic_load(&g_now); }
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    if (!nvn_dirty_tracked(addr, len)) return 1;   // 未跟踪时保守视为脏，宁可多传也不显示旧内容 | When untracked, conservatively treat as dirty: better to upload more than to show stale content
    for (uintptr_t a = (uintptr_t)addr, e = a + len; a < e; ) {   /* each tracked range the span crosses */
        range_t *r = find(a); if (!r) return 1;
        uintptr_t stop = e < r->end ? e : r->end;
        if (atomic_load(&r->latest) > stamp) {   // else nothing in the whole pool was written since the stamp (no per-page scan)
            uintptr_t p = (a - r->base) >> g_shift, q = (stop - 1 - r->base) >> g_shift;
            for (uintptr_t i = p; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;   // 上传前最后一次写的代号 ≤ 戳；之后的写必 > 戳 | The generation of the last write before upload is <= the stamp; any later write must be > the stamp
        }
        a = stop;
    }
    return 0;
#elif defined(GAME_SSBU)
void nvn_dirty_protect(const void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) { range_t *r = find(a); if (!r) return; uintptr_t stop = e < r->end ? e : r->end; protect_seg(r, a, stop); a = stop; }
}
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); if (!r) return 1;   // untracked: dirty
        uintptr_t stop = e < r->end ? e : r->end;
        if (atomic_load(&r->latest) > stamp)
            for (uintptr_t i = (a - r->base) >> g_shift, q = (stop - 1 - r->base) >> g_shift; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;
        a = stop;
    }
    return 0;
}
/* GPU writes (as above), over up to 4 ranges */
typedef struct { int n; range_t *r[4]; uintptr_t p0[4], p1[4]; uint8_t *was[4]; } gpu_write_tok;
void nvn_dirty_gpu_write_end(void *tok);
void *nvn_dirty_gpu_write_begin(void *addr, size_t len) {
    if (!len || !nvn_dirty_tracked(addr, len)) return NULL;
    gpu_write_tok *t = calloc(1, sizeof *t); if (!t) return NULL;
    uintptr_t a = (uintptr_t)addr, e = a + len;
    while (a < e) {
        range_t *r = find(a); uintptr_t stop = r ? (e < r->end ? e : r->end) : e;
        uintptr_t p0 = r ? (a - r->base) >> g_shift : 0, p1 = r ? (stop - 1 - r->base) >> g_shift : 0;
        uint8_t *was = r && t->n < 4 ? calloc(p1 - p0 + 1, 1) : NULL;
        if (!was) { nvn_dirty_gpu_write_end(t); return NULL; }   // a range went away meanwhile, or more than 4: writes fault as usual
        int k = t->n++; t->r[k] = r; t->p0[k] = p0; t->p1[k] = p1; t->was[k] = was;
        for (uintptr_t p = p0; p <= p1; p++) {
            for (;;) { uint8_t st = PG_PROT;
                if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { mp(r->base + (p << g_shift), g_pg, PROT_READ | PROT_WRITE); was[p - p0] = 1; break; }
                if (st != PG_BUSY || !busy_wait(r, p)) break; }
        }
        a = stop;
    }
    return t;
}
void nvn_dirty_gpu_write_end(void *tok) {
    gpu_write_tok *t = tok; if (!t) return;
    for (int k = 0; k < t->n; k++) {
        range_t *r = t->r[k]; int keep = !atomic_load(&g_rdying[r - g_r]);   // a range being removed gets its pages back writable
        for (uintptr_t p = t->p0[k]; p <= t->p1[k]; p++) if (t->was[k][p - t->p0[k]]) { if (keep) mp(r->base + (p << g_shift), g_pg, PROT_READ); atomic_store(&r->state[p], keep ? PG_PROT : PG_NONE); }
        free(t->was[k]);
    }
    free(t);
#elif defined(GAME_TMNT)
void nvn_dirty_pool_create_end(void) {
    pthread_mutex_unlock(&g_create_mu);
    pthread_mutex_unlock(&g_slot_mu);
#else
uint64_t nvn_dirty_now(void) { return atomic_load(&g_now); }
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    if (!nvn_dirty_tracked(addr, len)) return 1;   // 未跟踪时保守视为脏，宁可多传也不显示旧内容 | When untracked, conservatively treat as dirty: better to upload more than to show stale content
    range_t *r = find((uintptr_t)addr);
    if (atomic_load(&r->latest) <= stamp) return 0;   // TOTK: nothing in the whole pool was written since the stamp (no per-page scan)
    uintptr_t a = (uintptr_t)addr, p = (a - r->base) >> g_shift, q = (a + len - 1 - r->base) >> g_shift;
    for (uintptr_t i = p; i <= q; i++) if (atomic_load(&r->gen[i]) > stamp) return 1;   // 上传前最后一次写的代号 ≤ 戳；之后的写必 > 戳 | The generation of the last write before upload is <= the stamp; any later write must be > the stamp
    return 0;
#endif
}
#endif
void nvn_dirty_slot_stats(int *live, int *used_slots, uint64_t *adds_total) {
    int n = atomic_load(&g_nr), active = 0;
    for (int i = 0; i < n; i++) active += atomic_load_explicit(&g_r[i].live, memory_order_acquire) != 0;
    *live = active; *used_slots = n; *adds_total = atomic_load(&g_adds_total);
}
void nvn_dirty_stats(uint64_t *faults, uint64_t *preps) { *faults = atomic_load(&g_faults); *preps = atomic_load(&g_preps); }
void nvn_dirty_mp_stats(uint64_t *calls, uint64_t *pages, uint64_t *ns) {
    static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);
    *calls = atomic_load(&g_mp_calls); *pages = atomic_load(&g_mp_pages); *ns = atomic_load(&g_mp_ticks) * tb.numer / tb.denom;
}
