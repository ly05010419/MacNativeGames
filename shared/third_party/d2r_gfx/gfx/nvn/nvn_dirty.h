// 客体内存写保护脏页跟踪（nvn_dirty.c）
// Write-protect dirty-page tracking for guest memory (nvn_dirty.c)
#pragma once
#include <stddef.h>
#include <stdint.h>

void nvn_dirty_add_range(const void *mem, size_t size);           // 登记一个内存池为跟踪区间（首次调用时注册缺页钩子与宿主写前钩子） | Register a memory pool as a tracked range (the first call registers the page-fault hook and the host pre-write hook)
void nvn_dirty_stat(int *live, int *peak, int *cap);                // 在册的内存池数、峰值、跟踪表容量（内存读数行用） | number of registered memory pools, peak, tracking table capacity (for the memory readout line)
void nvn_dirty_remove_range(const void *mem);                     // 池销毁：受保护页还原可写并标失效 | Pool destruction: restore protected pages to writable and mark invalid
int nvn_dirty_tracked(const void *addr, size_t len);
#if defined(GAME_MVDK)
#if defined(GAME_PSV)
void nvn_dirty_explain(const void *addr, size_t len, char *out, size_t n);   // diagnostic: why a range is not tracked
int nvn_dirty_tracked_span(const void *addr, size_t len);   // covered by one or more back-to-back tracked ranges (zero-copy pool check)
int nvn_dirty_each_tracked(const void *addr, size_t len, void (*fn)(void *, size_t));   // fn on each tracked part of a span (zero-copy pool retry)
#endif
#elif defined(GAME_WONDER)
#else
#if defined(GAME_PSV)
void nvn_dirty_explain(const void *addr, size_t len, char *out, size_t n);   // diagnostic: why a range is not tracked
int nvn_dirty_tracked_span(const void *addr, size_t len);   // covered by one or more back-to-back tracked ranges (zero-copy pool check)
int nvn_dirty_each_tracked(const void *addr, size_t len, void (*fn)(void *, size_t));   // fn on each tracked part of a span (zero-copy pool retry)
#endif
#endif
void nvn_dirty_protect(const void *addr, size_t len);              // 覆盖页设只读 | Set the covered pages read-only
uint64_t nvn_dirty_now(void);                                      // 当前代号：上传前取，作为该份内容的戳 | Current generation: taken before upload, as the stamp of that content
int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp);
void *nvn_dirty_gpu_write_begin(void *addr, size_t len);   // write guest memory on behalf of the GPU: not counted as a CPU write
void nvn_dirty_gpu_write_end(void *tok);
typedef struct { uintptr_t page; uint64_t pc, lr; uint32_t src; } nvn_dirty_rec;   // src 0: guest write (fault), 1: host write
int nvn_dirty_recent(uintptr_t lo, uintptr_t hi, nvn_dirty_rec *out, int max);   // latest unprotections in [lo, hi) (DM_NVN_TILELOG) // 覆盖页在戳之后被写过 → 1 | Covered pages were written after the stamp -> 1
#if defined(GAME_MVDK)
#if defined(GAME_PSV) || defined(GAME_TMNT)
#else
#if defined(GAME_EOW)
uint64_t nvn_dirty_dead_fixes(void);   // EoW: write faults on stale protected pages of destroyed pools, made writable again
#endif
#endif
#elif defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_TMNT)
#else
#if defined(GAME_EOW)
uint64_t nvn_dirty_dead_fixes(void);   // EoW: write faults on stale protected pages of destroyed pools, made writable again
#endif
#endif
#endif
void nvn_dirty_stats(uint64_t *faults, uint64_t *preps);           // 累计：游戏写触发的缺页次数、宿主写前解保护的页数 | Cumulative: number of page faults triggered by game writes, number of pages unprotected before host writes
void nvn_dirty_mp_stats(uint64_t *calls, uint64_t *pages, uint64_t *ns);   // 累计：本模块 mprotect 调用次数、覆盖页数、耗时 | Cumulative: this module's mprotect call count, pages covered, time spent
void nvn_dirty_slot_stats(int *live, int *used_slots, uint64_t *adds_total); // 当前存活槽、槽表高水位、登记总次数 | Currently live slots, slot table high-water mark, total number of registrations
#if defined(GAME_MVDK)
#if defined(GAME_TMNT)

/* Temporarily prevent dirty tracking from protecting pages while Metal registers a no-copy buffer. */
void nvn_dirty_pool_create_begin(void *addr, size_t len);
void nvn_dirty_pool_create_end(void);
#endif
#elif defined(GAME_WONDER)
void nvn_dirty_fast_stats(int *on, uint64_t *blk_skips, uint64_t *hash_hits, uint64_t *scans);   // TOTK_DIRTY_FAST: blocks skipped by nvn_dirty_since, range lookups answered by the page table / by the scan
#else
#if defined(GAME_TMNT)

/* Temporarily prevent dirty tracking from protecting pages while Metal registers a no-copy buffer. */
void nvn_dirty_pool_create_begin(void *addr, size_t len);
void nvn_dirty_pool_create_end(void);
#endif
#endif
