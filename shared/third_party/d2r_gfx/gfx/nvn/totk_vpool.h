// TOTK: NVN physical / virtual memory pools backed by Darwin VM aliasing.
#pragma once
#include <stdint.h>
#include "nvn_obj.h"

// Runtime-verified layout of NVNmappingRequest (0x28 bytes, main nvnMemoryPoolMapVirtual call).
typedef struct {
    const NVNmemoryPool *physical_pool;
    int64_t physical_offset;
    int64_t virtual_offset;
    uint64_t size;
    int32_t storage_class;
    uint32_t padding;
} totk_mapping_request;
_Static_assert(sizeof(totk_mapping_request) == 0x28, "NVNmappingRequest stride");

#define TOTK_VPOOL_PAGE 0x10000ull   // NVN virtual mapping granularity (64 KiB)

// Called by MemoryPoolInitialize for PHYSICAL or VIRTUAL pools. Returns 0 with a logged reason on failure.
int totk_vpool_init(pool_t *pool);
// Called by MemoryPoolFinalize. Returns 1 when it released the pool's host storage.
int totk_vpool_fini(pool_t *pool);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
// A virtual pool whose first mapping may give it the physical pool's storage (see totk_vpool.c): registered at Initialize.
void totk_vpool_track(const pool_t *virtual_pool);
// An address of a tracked virtual pool's own storage left the host (texture, event, command memory, buffer or pool address).
void totk_vpool_note_taken(const pool_t *pool);
#endif
#endif
#endif
#endif
// All requests are validated before any mapping changes; returns 0 and leaves mappings intact on failure.
int totk_vpool_map(pool_t *virtual_pool, int count, const totk_mapping_request *requests);
// TOTK diagnostics: CPU address of the physical backing of a virtual-pool range (1 = mapped, *cpu set).
int totk_vpool_backing(uintptr_t va, uint64_t len, uintptr_t *cpu);
// Backing physical pool flags for a virtual-pool range (1 = at least the start of the range is mapped, *pflags_out set).
int totk_vpool_backing_flags(uintptr_t va, uint64_t len, uint32_t *pflags_out);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
// Once virtual aliases have existed, address-only write tracking is insufficient.
int totk_vpool_aliases_used(void);
// 1 when [addr, addr + len) touches a virtual range that is (or was) mapped onto physical pages: there a CPU write
// through the physical pool is not seen by write tracking on the virtual address. 0 elsewhere, where
// address-only tracking stays exact (2026-12-05: the global answer above turned descriptor demand proofs, mesh batches
// and raw writes off for every buffer once Ocarina of Time's one virtual mapping succeeded).
int totk_vpool_range_aliased(uint64_t addr, uint64_t len);
#endif
#endif
#endif
#endif
// Copy what the game wrote since the last call (dirty-run tracking) into every mirrored physical pool's aligned
// storage: call at each queue submission, before the GPU may read a virtual alias of the mirror (totk_vpool.c).
// Cheap when no pool is mirrored.
void totk_vpool_sync(void);
