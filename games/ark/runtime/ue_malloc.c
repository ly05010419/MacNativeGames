/* Host heap for ARK's FMallocBinned3 (Unreal 4.26.2).

   The constructor at main+0x1204470 builds a 37 GiB pool inside the 4 GiB virtual region and faults.
   A gate on the call (main+0x11a40c4, svc 0x100) skips that constructor. The guest vtable at
   main+0x6771cc0 is sealed read-only, so the object points at a host copy. The slots that walk the
   pool are replaced; the rest are the relocated guest functions:

     0, 1  destructor          no-op (they free a subobject the constructor never built)
     3     Malloc              host
     5     Realloc             host
     7     Free                host
     8     QuantizeSize        host (the guest one reads the pool's size-class table)
     9     GetAllocationSize   host
     10    Trim                drop this thread's freed ring
     12    thread trim         same
     16    DumpAllocatorStats  no-op

   Slots 4 and 6 are guest trampolines into 3 and 5. Slot 19 returns the UTF-16 name "Binned3".
   Slots 17 and 18 return 1. Those stay.

   Blocks of 64 KiB and up are 64 KiB aligned: Wwise recovers an interior pointer by masking to that
   boundary. Blocks the guest may hand to svcMapMemory (thread stacks) are their own mapping, so the
   move can protect those pages without touching the rest of the heap. A per-thread ring of 16 freed
   blocks up to 32 KiB answers TMap::Add, which reads a block it just freed. */
#include "runtime.h"
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define UE_VT 0x6771cc0u
#define RING_N 16u
#define PAGE 16384u

typedef struct {
    uintptr_t user, raw;
    uint64_t used, capacity, span; /* always mmap-backed (span > 0) */
    uint32_t live;
} Block;

typedef struct {
    uintptr_t key;
    uint32_t idx;
    uint8_t state; /* 0 empty, 1 live, 2 tomb */
} Slot;

typedef struct { void *p[RING_N]; size_t cap[RING_N]; unsigned n; } Ring;

static Block *blocks;
static uint32_t nblocks, block_cap, *spare, nspare, spare_cap;
static Slot *tab;
static uint32_t cap, fill;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_key_t ring_key;
static pthread_once_t ring_once = PTHREAD_ONCE_INIT;
static void ring_destroy(void *arg) {
    Ring *r = (Ring *)arg;
    if (!r) return;
    for (unsigned i = 0; i < r->n; i++) free(r->p[i]);
    free(r);
}
static void ring_init(void) { if (pthread_key_create(&ring_key, ring_destroy)) runtime_fail("FMalloc ring"); }

static uint32_t mix(uintptr_t key) {
    uint64_t x = (uint64_t)key;
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL; x ^= x >> 27;
    return (uint32_t)x;
}

static void slot_grow(void) {
    uint32_t ncap = cap ? cap * 2 : 4096;
    Slot *n = calloc(ncap, sizeof *n);
    if (!n) runtime_fail("FMalloc table");
    uint32_t old = cap; Slot *ot = tab; cap = ncap; tab = n; fill = 0;
    for (uint32_t i = 0; i < old; i++) if (ot[i].state == 1) {
        uint32_t j = mix(ot[i].key) & (ncap - 1);
        while (n[j].state) j = (j + 1) & (ncap - 1);
        n[j] = ot[i]; fill++;
    }
    free(ot);
}

static int slot_find(uintptr_t key, uint32_t *out) {
    if (!cap) return 0;
    uint32_t j = mix(key) & (cap - 1);
    for (uint32_t k = 0; k < cap; k++) {
        Slot *s = &tab[j];
        if (!s->state) return 0;
        if (s->state == 1 && s->key == key) { *out = s->idx; return 1; }
        j = (j + 1) & (cap - 1);
    }
    return 0;
}

static void slot_put(uintptr_t key, uint32_t idx) {
    if (!cap || (fill + 1) * 10 > cap * 7) slot_grow();
    uint32_t j = mix(key) & (cap - 1), tomb = cap;
    for (;;) {
        Slot *s = &tab[j];
        if (s->state == 1 && s->key == key) runtime_fail("FMalloc key already indexed");
        if (s->state == 2 && tomb == cap) tomb = j;
        if (!s->state) break;
        j = (j + 1) & (cap - 1);
    }
    if (tomb != cap) j = tomb;
    if (!tab[j].state) fill++;
    tab[j] = (Slot){key, idx, 1};
}

static void slot_del(uintptr_t key) {
    uint32_t j = mix(key) & (cap - 1);
    for (;;) {
        Slot *s = &tab[j];
        if (!s->state) runtime_fail("FMalloc key missing");
        if (s->state == 1 && s->key == key) { s->state = 2; return; }
        j = (j + 1) & (cap - 1);
    }
}

static void index_block(uint32_t idx) {
    Block *b = &blocks[idx];
    /* MapMemory protects 16 KiB pages inside a stack, not only the base pointer. */
    if (b->span) {
        uintptr_t begin = b->user & ~(uintptr_t)(PAGE - 1);
        for (uintptr_t q = begin; q < b->user + b->capacity; q += PAGE) slot_put(q, idx);
    } else slot_put(b->user, idx);
}

static void unindex(Block *b) {
    if (b->span) {
        uintptr_t begin = b->user & ~(uintptr_t)(PAGE - 1);
        for (uintptr_t q = begin; q < b->user + b->capacity; q += PAGE) slot_del(q);
    } else slot_del(b->user);
}

/* idx is the block. A pointer into a 64 KiB-aligned block resolves through the page key. */
static int find_block(uintptr_t p, uint32_t *idx) {
    if (slot_find(p, idx) && blocks[*idx].live) return 1;
    uintptr_t page = p & ~(uintptr_t)(PAGE - 1);
    if (page == p || !slot_find(page, idx)) return 0;
    Block *b = &blocks[*idx];
    return b->live && p >= b->user && p < b->user + b->capacity;
}

static uint32_t new_block(void) {
    if (nspare) return spare[--nspare];
    if (nblocks == block_cap) {
        uint32_t ncap = block_cap ? block_cap * 2 : 256;
        Block *n = realloc(blocks, (size_t)ncap * sizeof *n);
        if (!n) runtime_fail("FMalloc block table");
        blocks = n; block_cap = ncap;
    }
    return nblocks++;
}

static void release_idx(uint32_t idx) {
    Block *b = &blocks[idx];
    if (!b->live) return;
    unindex(b);
    if (b->span) { if (munmap((void *)b->raw, (size_t)b->span)) runtime_fail("FMalloc munmap"); }
    else free((void *)b->raw);
    b->live = 0;
    if (nspare == spare_cap) {
        uint32_t ncap = spare_cap ? spare_cap * 2 : 64;
        uint32_t *n = realloc(spare, (size_t)ncap * sizeof *n);
        if (!n) runtime_fail("FMalloc free list");
        spare = n; spare_cap = ncap;
    }
    spare[nspare++] = idx;
}

static Ring *get_ring(void) {
    pthread_once(&ring_once, ring_init);
    Ring *r = pthread_getspecific(ring_key);
    if (!r) { r = calloc(1, sizeof *r); if (!r) runtime_fail("FMalloc ring"); pthread_setspecific(ring_key, r); }
    return r;
}

static int ring_has(Ring *r, void *p) {
    for (unsigned i = 0; i < r->n; i++) if (r->p[i] == p) return 1;
    return 0;
}

static void ring_drop(Ring *r, void *p) {
    for (unsigned i = 0; i < r->n; i++) if (r->p[i] == p) {
        r->n--;
        r->p[i] = r->p[r->n];
        r->cap[i] = r->cap[r->n];
        return;
    }
}

/* Drop the oldest ring entry and free it (lock-free, small malloc blocks only). */
static void ring_evict(Ring *r) {
    void *old = r->p[0];
    memmove(r->p, r->p + 1, (RING_N - 1) * sizeof(void *));
    memmove(r->cap, r->cap + 1, (RING_N - 1) * sizeof(size_t));
    r->n--;
    free(old);
}

static uint64_t fit_align(uint32_t ask) {
    uint64_t a = ask;
    if (a < 16 || (a & (a - 1))) a = 16;
    return a;
}
/* TOTK_UE_MALLOC_LOCK=1: diagnostic A/B — route every allocation through the
   locked mmap-block path (no per-thread lock-free small-block ring). */
static int ue_malloc_locked(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_UE_MALLOC_LOCK"); v = e && !strcmp(e, "1"); }
    return v;
}

static void *create_mmap_block(uint64_t size, uint64_t align) {
    if (size >= 0x10000 && align < 0x10000) align = 0x10000;
    if (!size) size = 16;
    uint64_t span_n = (size + align + PAGE + (PAGE - 1)) & ~(uint64_t)(PAGE - 1);
    void *map = mmap(NULL, (size_t)span_n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (map == MAP_FAILED) return NULL;
    uintptr_t u = ((uintptr_t)map + align - 1) & ~(align - 1);
    if (u + size > (uintptr_t)map + span_n) { munmap(map, (size_t)span_n); return NULL; }
    uint32_t idx = new_block();
    blocks[idx] = (Block){u, (uintptr_t)map, size, size, span_n, 1};
    index_block(idx);
    return (void *)u;
}

static void *ue_malloc(void *self, uint64_t size, uint32_t align_ask) {
    (void)self;
    uint64_t align = fit_align(align_ask), need = size ? size : 16;
    if (need < PAGE && align < PAGE && !ue_malloc_locked()) {
        Ring *r = get_ring();
        for (unsigned i = 0; i < r->n; i++) {
            if (r->cap[i] < need || ((uintptr_t)r->p[i] & (align - 1))) continue;
            void *p = r->p[i];
            r->n--;
            r->p[i] = r->p[r->n];
            r->cap[i] = r->cap[r->n];
            return p;
        }
        void *p = NULL;
        if (posix_memalign(&p, (size_t)align, (size_t)need) != 0) return NULL;
        return p;
    }
    pthread_mutex_lock(&lock);
    void *p = create_mmap_block(need, align);
    pthread_mutex_unlock(&lock);
    return p;
}

static void ue_free(void *self, void *ptr) {
    (void)self;
    if (!ptr) return;
    size_t msz = malloc_size(ptr);
    if (msz) {
        Ring *r = get_ring();
        if (ring_has(r, ptr)) return;
        if (r->n == RING_N) ring_evict(r);
        r->p[r->n] = ptr;
        r->cap[r->n] = msz;
        r->n++;
        return;
    }
    pthread_mutex_lock(&lock);
    uint32_t idx;
    if (find_block((uintptr_t)ptr, &idx)) release_idx(idx);
    pthread_mutex_unlock(&lock);
}

static void *ue_realloc(void *self, void *ptr, uint64_t size, uint32_t align_ask) {
    (void)self;
    if (!ptr) return ue_malloc(NULL, size, align_ask);
    if (!size) { ue_free(NULL, ptr); return NULL; }
    uint64_t align = fit_align(align_ask);
    size_t msz = malloc_size(ptr);
    if (msz) {
        Ring *r = get_ring();
        ring_drop(r, ptr);
        if (size <= msz && !((uintptr_t)ptr & (align - 1))) return ptr;
        void *next = ue_malloc(NULL, size, align_ask);
        if (!next) return NULL;
        memcpy(next, ptr, msz < size ? msz : (size_t)size);
        ue_free(NULL, ptr);
        return next;
    }
    pthread_mutex_lock(&lock);
    uint32_t idx;
    if (!find_block((uintptr_t)ptr, &idx)) { pthread_mutex_unlock(&lock); return NULL; }
    Block *b = &blocks[idx];
    if (size <= b->capacity && !(b->user & (align - 1))) {
        b->used = size;
        void *same = (void *)b->user;
        pthread_mutex_unlock(&lock);
        return same;
    }
    uint64_t copy = b->used < size ? b->used : size;
    void *src = (void *)b->user;
    pthread_mutex_unlock(&lock);
    void *next = ue_malloc(NULL, size, align_ask);
    if (!next) return NULL;
    memcpy(next, src, (size_t)copy);
    ue_free(NULL, src);
    return next;
}

static uint64_t ue_quantize(void *self, uint64_t size, uint32_t align_ask) {
    (void)self;
    if (!size) return 0;
    uint64_t align = fit_align(align_ask);
    if (size >= 0x10000 && align < 0x10000) align = 0x10000;
    return (size + align - 1) & ~(align - 1);
}

static int ue_getsize(void *self, void *ptr, uint64_t *out) {
    (void)self;
    if (!ptr) return 0;
    size_t msz = malloc_size(ptr);
    if (msz) {
        if (out) *out = msz;
        return 1;
    }
    pthread_mutex_lock(&lock);
    uint32_t idx; int ok = find_block((uintptr_t)ptr, &idx);
    if (ok && out) *out = blocks[idx].capacity;
    pthread_mutex_unlock(&lock);
    return ok;
}

static void ue_trim(void *self, uint32_t flush) {
    (void)self; (void)flush;
    Ring *r = get_ring();
    for (unsigned i = 0; i < r->n; i++) free(r->p[i]);
    r->n = 0;
}

static void ue_nop(void *self) { (void)self; }

static uint64_t wrap(void *fn, const char *name) {
    return (uint64_t)(uintptr_t)runtime_hle_wrap_named(fn, name);
}

static uint64_t host_vt[24];

void runtime_ue_malloc_install(uint64_t *regs) {
    void *obj = (void *)(uintptr_t)regs[0];
    if (!obj || (uintptr_t)obj & 7) runtime_fail("FMalloc object is null");
    uint8_t *base = runtime_module_base("main");
    if (!base) runtime_fail("main module is not mapped");
    /* The guest vtable sits in a page the loader sealed read-only. Copy it out and replace the pool slots. */
    const uint64_t *guest = (const uint64_t *)(base + UE_VT);
    static int ready;
    if (!ready) {
        if (guest[3] != (uint64_t)(uintptr_t)base + 0x120bf8c || guest[19] != (uint64_t)(uintptr_t)base + 0x120744c)
            runtime_fail("FMallocBinned3 vtable is not the one this heap replaces");
        memcpy(host_vt, guest, sizeof host_vt);
        uint64_t nop = wrap(ue_nop, "FMalloc no-op");
        host_vt[0] = nop; host_vt[1] = nop;
        host_vt[3] = wrap(ue_malloc, "FMalloc::Malloc");
        host_vt[5] = wrap(ue_realloc, "FMalloc::Realloc");
        host_vt[7] = wrap(ue_free, "FMalloc::Free");
        host_vt[8] = wrap(ue_quantize, "FMalloc::QuantizeSize");
        host_vt[9] = wrap(ue_getsize, "FMalloc::GetAllocationSize");
        host_vt[10] = wrap(ue_trim, "FMalloc::Trim");
        /* Slot 11 commits the binned pool (main+0x12078f0 → main+0x11a43cc) once a flag is set. */
        host_vt[11] = nop;
        host_vt[12] = host_vt[10];
        host_vt[16] = nop;
        ready = 1;
        fprintf(stderr, "[ark] FMallocBinned3 uses the host heap\n");
    }
    *(uint64_t *)obj = (uint64_t)(uintptr_t)host_vt;
}

int runtime_ue_covers(uint64_t address, uint64_t size) {
    if (!size || !tab) return 0;
    pthread_mutex_lock(&lock);
    uint32_t idx; int ok = 0;
    if (find_block((uintptr_t)address, &idx)) {
        Block *b = &blocks[idx];
        ok = b->span && address >= b->user && size <= b->user + b->capacity - address;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}
