// TOTK: NVN physical / virtual memory pools.
// A virtual pool is a host VM range whose 64 KiB pages alias pages of physical pools via mach_vm_remap
// (copy=FALSE), so CPU and GPU writes through either view hit the same physical pages.
// Physical pools marked CPU_NO_ACCESS cannot be observed except through virtual mappings, so they get
// 16 KiB-aligned host storage (game storage may be only 4/8 KiB aligned, which Darwin cannot remap).
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
// CPU-visible physical pools must alias the game storage itself and therefore must be 16 KiB aligned.
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
// CPU-visible physical pools must alias the game storage itself and therefore must be 16 KiB aligned.
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
// CPU-visible physical pools must alias the game storage itself and therefore must be 16 KiB aligned.
#else
#if defined(GAME_KIRBY)
// CPU-visible physical pools must alias the game storage itself and therefore must be 16 KiB aligned.
#else
// CPU-visible physical pools keep the game storage itself, which may be only 4 KiB aligned: such pages cannot be remapped,
// but a virtual pool mapped whole onto one physical pool takes that pool's storage as its own (totk_vpool_track below).
#endif
#endif
#endif
#endif
#include "totk_vpool.h"
#include "nvn_mtl.h"
#include "nvn_dirty.h"
#include "../../host/hle.h"
#include <mach/mach.h>
#include "mach_vm_compat.h"
#include <pthread.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
#include <stdatomic.h>
#endif
#endif
#endif
#endif
#include <stdlib.h>
#include <unistd.h>

#define F_CPU_NO_ACCESS NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS
#define F_GPU_NO_ACCESS NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS
#define F_PHYSICAL NVN_MEMORY_POOL_FLAGS_PHYSICAL
#define F_VIRTUAL NVN_MEMORY_POOL_FLAGS_VIRTUAL
#define POOL_MAGIC MAGIC('P', 'O', 'O', 'L')

static pthread_mutex_t g_map_mu = PTHREAD_MUTEX_INITIALIZER;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
static int g_aliases_used;
int totk_vpool_aliases_used(void) { return __atomic_load_n(&g_aliases_used, __ATOMIC_ACQUIRE); }
/* Every range that has been aliased, both sides (virtual and its physical backing), kept once added: a mapping later
   undone may still be read through stale state, so the answer only grows. The bounds give the common answer (a
   buffer outside every aliased range) without the lock. */
typedef struct { uint64_t lo, hi; } alias_range;
static alias_range *g_alias; static int g_nalias, g_capalias; static uint64_t g_alias_lo = UINT64_MAX, g_alias_hi;
static pthread_mutex_t g_alias_mu = PTHREAD_MUTEX_INITIALIZER;
static void alias_note(uint64_t lo, uint64_t len) {
    if (!len) return;
    const uint64_t hi = lo > UINT64_MAX - len ? UINT64_MAX : lo + len;
    pthread_mutex_lock(&g_alias_mu);
    for (int i = 0; i < g_nalias; i++) {
        if (hi < g_alias[i].lo || lo > g_alias[i].hi) continue;
        if (lo < g_alias[i].lo) g_alias[i].lo = lo;
        if (hi > g_alias[i].hi) g_alias[i].hi = hi;
        for (int j = i + 1; j < g_nalias; ) {
            if (g_alias[j].hi < g_alias[i].lo || g_alias[j].lo > g_alias[i].hi) { j++; continue; }
            if (g_alias[j].lo < g_alias[i].lo) g_alias[i].lo = g_alias[j].lo;
            if (g_alias[j].hi > g_alias[i].hi) g_alias[i].hi = g_alias[j].hi;
            g_alias[j] = g_alias[--g_nalias];
        }
        if (g_alias[i].lo < __atomic_load_n(&g_alias_lo, __ATOMIC_RELAXED)) __atomic_store_n(&g_alias_lo, g_alias[i].lo, __ATOMIC_RELEASE);
        if (g_alias[i].hi > __atomic_load_n(&g_alias_hi, __ATOMIC_RELAXED)) __atomic_store_n(&g_alias_hi, g_alias[i].hi, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_alias_mu);
        return;
    }
    if (g_nalias == g_capalias) {
        int ncap = g_capalias ? g_capalias * 2 : 1024;
        alias_range *na = realloc(g_alias, (size_t)ncap * sizeof *na);
        if (na) { g_alias = na; g_capalias = ncap; }
    }
    if (g_nalias < g_capalias) g_alias[g_nalias++] = (alias_range){lo, hi};
    else if (g_nalias > 0) { g_alias[0].lo = lo < g_alias[0].lo ? lo : g_alias[0].lo; g_alias[0].hi = hi > g_alias[0].hi ? hi : g_alias[0].hi; }   /* OOM fallback */
    if (lo < __atomic_load_n(&g_alias_lo, __ATOMIC_RELAXED)) __atomic_store_n(&g_alias_lo, lo, __ATOMIC_RELEASE);
    if (hi > __atomic_load_n(&g_alias_hi, __ATOMIC_RELAXED)) __atomic_store_n(&g_alias_hi, hi, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_alias_mu);
}
int totk_vpool_range_aliased(uint64_t addr, uint64_t len) {
    if (!__atomic_load_n(&g_aliases_used, __ATOMIC_ACQUIRE)) return 0;
    const uint64_t end = addr + (len ? len : 1);
    if (end <= __atomic_load_n(&g_alias_lo, __ATOMIC_ACQUIRE) || addr >= __atomic_load_n(&g_alias_hi, __ATOMIC_ACQUIRE)) return 0;
    pthread_mutex_lock(&g_alias_mu);
    int hit = 0;
    for (int i = 0; i < g_nalias && !hit; i++) hit = addr < g_alias[i].hi && g_alias[i].lo < end;
    pthread_mutex_unlock(&g_alias_mu);
    return hit;
}

/* Virtual pools whose first mapping may give them the physical pool's storage (nxnative 5180ebe0 dm/gfx/nvn/hle_nvn.c
   MapVirtual, MIT): when that mapping covers the whole pool from one physical pool at one base, and no address of the
   pool's own storage has left the host yet (a texture, event or command memory made on it, a buffer or pool address
   asked for: totk_vpool_note_taken), the virtual pool's storage becomes physical mem + poff - voff. One storage, as one
   set of pages on the device: no remap (which Darwin can only do for 16 KiB aligned pages; Ocarina of Time's and Tears of
   the Kingdom's 0x18c pool sits on 4 KiB aligned game storage, so the mapping failed and the GPU read storage the CPU never
   wrote), and nothing for address-based write tracking to miss. Only pools registered by totk_vpool_track take part: the
   other games compiled with this file keep the remap as before. */
typedef struct { const pool_t *pool, *phys; int64_t delta; uint8_t taken, decided, pointed; } vtrack;
static vtrack g_vt[64]; static int g_nvt; static _Atomic int g_vt_open;   // g_vt_open: tracked pools whose first mapping is still to come
static vtrack *vt_find(const pool_t *v) { for (int i = 0; i < g_nvt; i++) if (g_vt[i].pool == v) return &g_vt[i]; return NULL; }
void totk_vpool_track(const pool_t *v) {
    if (!v || !(v->flags & F_VIRTUAL)) return;
    pthread_mutex_lock(&g_map_mu);
    vtrack *t = vt_find(v);
    if (!t && g_nvt < (int)(sizeof g_vt / sizeof *g_vt)) t = &g_vt[g_nvt++];
    if (t) { *t = (vtrack){.pool = v}; atomic_fetch_add_explicit(&g_vt_open, 1, memory_order_release); }
    else LOG("【红】vpool: more than %d virtual pools tracked; %p maps by remap only", (int)(sizeof g_vt / sizeof *g_vt), (const void *)v);
    pthread_mutex_unlock(&g_map_mu);
}
void totk_vpool_note_taken(const pool_t *v) {
    if (!v || !(v->flags & F_VIRTUAL) || !atomic_load_explicit(&g_vt_open, memory_order_acquire)) return;
    pthread_mutex_lock(&g_map_mu);
    vtrack *t = vt_find(v);
    if (t && !t->decided) t->taken = 1;
    pthread_mutex_unlock(&g_map_mu);
}
static void vt_forget(const pool_t *v) {
    pthread_mutex_lock(&g_map_mu);
    vtrack *t = vt_find(v);
    if (t) { if (!t->decided) atomic_fetch_sub_explicit(&g_vt_open, 1, memory_order_release); *t = g_vt[--g_nvt]; }
    pthread_mutex_unlock(&g_map_mu);
}
#endif
#endif
#endif
#endif

static uint64_t host_page(void) { return (uint64_t)getpagesize(); }
static uint64_t round_up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }

/* CPU-visible physical pools whose game storage is not on host pages (Cyberpunk 2077's 2.75 GB streaming pool sits on
   4 KiB-aligned game memory) cannot be remapped from: darwin remaps whole 16 KiB pages only, so every MapVirtual into a
   virtual pool failed and the game fell back to allocating each texture whole, past its own pool allocator's cap (its
   oomHandlerBreak, 2026-12-11). Such a pool gets an aligned mirror at Initialize: remaps alias the mirror, the game
   keeps writing its own storage, and dirty-run tracking copies what it wrote into the mirror before each submission
   (totk_vpool_sync, called at queue submit/flush). The mirrored pools are GPU_NO_ACCESS on this game, so the GPU never
   writes the game's view and no write-back is needed; the game reads GPU results through the virtual pool itself.
   nxnative's general two-tier version is vshadow_map (dm/gfx/nvn/hle_nvn.c, MIT). */
#ifdef GAME_CP77
typedef struct { pool_t *p; uint64_t stamp; } pmirror;
static pmirror g_pm[16]; static int g_npm; static _Atomic int g_pm_used;
#endif
static struct { const pool_t *v; void *vmem; int n; totk_mapping_request r[16]; } g_vpool_keep[8];
typedef struct { uintptr_t va, cpu; uint64_t size; uint32_t pflags; } vmap_ent;
enum { VMAP_MAX = 65536 };
static vmap_ent g_vmap[VMAP_MAX]; static int g_nvmap;
/* Keep g_vmap sorted by va, non-overlapping, with no unmapped (cpu==0) holes, and coalesced where
   va, cpu, and pflags are contiguous. Caller holds g_map_mu. */
static int vmap_lower_bound(uintptr_t va) {
    int lo = 0, hi = g_nvmap;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (g_vmap[mid].va + g_vmap[mid].size <= va) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static void vmap_note(uintptr_t va, uint64_t size, uintptr_t cpu, uint32_t pflags) {
    if (!size) return;
    uintptr_t end = va + (uintptr_t)size;
    int pos = vmap_lower_bound(va);
    /* Remove or clip any existing entries overlapping [va, end). */
    while (pos < g_nvmap && g_vmap[pos].va < end) {
        vmap_ent cur = g_vmap[pos];
        uintptr_t cur_end = cur.va + (uintptr_t)cur.size;
        if (cur.va < va && cur_end > end) {
            /* Split cur into left [cur.va, va) and right [end, cur_end). */
            g_vmap[pos].size = (uint64_t)(va - cur.va);
            if (g_nvmap < VMAP_MAX) {
                memmove(&g_vmap[pos + 2], &g_vmap[pos + 1], (size_t)(g_nvmap - (pos + 1)) * sizeof(vmap_ent));
                g_vmap[pos + 1] = (vmap_ent){
                    .va = end,
                    .cpu = cur.cpu + (end - cur.va),
                    .size = (uint64_t)(cur_end - end),
                    .pflags = cur.pflags
                };
                g_nvmap++;
            }
            pos++;
            break;
        } else if (cur.va < va) {
            g_vmap[pos].size = (uint64_t)(va - cur.va);
            pos++;
        } else if (cur_end > end) {
            uintptr_t cut = end - cur.va;
            g_vmap[pos].va = end;
            g_vmap[pos].cpu = cur.cpu + cut;
            g_vmap[pos].size = (uint64_t)(cur_end - end);
            break;
        } else {
            memmove(&g_vmap[pos], &g_vmap[pos + 1], (size_t)(g_nvmap - pos - 1) * sizeof(vmap_ent));
            g_nvmap--;
        }
    }
    if (!cpu) return;
    /* Try to coalesce with left neighbor g_vmap[pos - 1]. */
    if (pos > 0) {
        vmap_ent *prev = &g_vmap[pos - 1];
        if (prev->pflags == pflags && prev->va + prev->size == va && prev->cpu + prev->size == cpu) {
            prev->size += size;
            /* Also merge with right neighbor g_vmap[pos] if now contiguous. */
            if (pos < g_nvmap) {
                vmap_ent *next = &g_vmap[pos];
                if (next->pflags == pflags && prev->va + prev->size == next->va && prev->cpu + prev->size == next->cpu) {
                    prev->size += next->size;
                    memmove(&g_vmap[pos], &g_vmap[pos + 1], (size_t)(g_nvmap - pos - 1) * sizeof(vmap_ent));
                    g_nvmap--;
                }
            }
            return;
        }
    }
    /* Try to coalesce with right neighbor g_vmap[pos]. */
    if (pos < g_nvmap) {
        vmap_ent *next = &g_vmap[pos];
        if (next->pflags == pflags && end == next->va && cpu + size == next->cpu) {
            next->va = va;
            next->cpu = cpu;
            next->size += size;
            return;
        }
    }
    if (g_nvmap < VMAP_MAX) {
        memmove(&g_vmap[pos + 1], &g_vmap[pos], (size_t)(g_nvmap - pos) * sizeof(vmap_ent));
        g_vmap[pos] = (vmap_ent){.va = va, .cpu = cpu, .size = size, .pflags = pflags};
        g_nvmap++;
    } else {
        static int once;
        if (!once++) LOG("【红】vpool: g_vmap full (%d entries); dirty propagation and backing queries incomplete", VMAP_MAX);
    }
}
#ifdef GAME_CP77
static void mirror_copy_run(void *ctx, uintptr_t lo, uintptr_t hi) {
    pool_t *p = ctx;
    uintptr_t base = (uintptr_t)p->game_mem, end = base + (uintptr_t)p->size;
    if (lo < base) lo = base;
    if (hi > end) hi = end;
    if (hi <= lo) return;
    uintptr_t mlo = (uintptr_t)p->host + (lo - base), len = hi - lo, mhi = mlo + len;
    nvn_dirty_protect((const void *)lo, len);   /* arm BEFORE copy: our read still succeeds on PROT_READ, and any concurrent game write faults and is re-copied next submit */
    memcpy((void *)mlo, (const void *)lo, len);
    for (int j = 0; j < g_nvmap; j++) {
        const vmap_ent *e = &g_vmap[j];
        if (!e->cpu) continue;
        uintptr_t elo = e->cpu, ehi = elo + (uintptr_t)e->size;
        uintptr_t olo = mlo > elo ? mlo : elo, ohi = mhi < ehi ? mhi : ehi;
        if (olo < ohi) nvn_dirty_mark((const void *)(e->va + (olo - elo)), (size_t)(ohi - olo));
    }
    { static _Atomic uint64_t bytes; uint64_t b = atomic_fetch_add(&bytes, len);
      if (!(b >> 27)) return; if (b & (0x4000000ull - 1)) return;   /* every 64 MiB, once */
      LOG("[vpool] mirror sync: %llu MiB copied so far (pool %p)", (unsigned long long)(b >> 20), (const void *)p->game_mem); }
}
void totk_vpool_sync(void) {
    if (!atomic_load_explicit(&g_pm_used, memory_order_acquire)) return;
    pthread_mutex_lock(&g_map_mu);
    for (int i = 0; i < g_npm; i++) {
        pmirror *m = &g_pm[i];
        /* Capture stamp BEFORE scanning so any concurrent guest write faulting after nvn_dirty_protect
           in mirror_copy_run gets gen > next_stamp. Using nvn_dirty_sync_begin also ensures
           no concurrent unprotect_page on another thread has claimed g <= next_stamp without yet
           publishing r->gen[p] (closing the multi-thread g_now gap). */
        int can_advance = 0;
        uint64_t next_stamp = nvn_dirty_sync_begin(&can_advance);
        nvn_dirty_runs_since(m->p->game_mem, m->p->size, m->stamp, mirror_copy_run, m->p);
        if (can_advance && next_stamp > m->stamp) m->stamp = next_stamp;
    }
    pthread_mutex_unlock(&g_map_mu);
}
#else
void totk_vpool_sync(void) {}
#endif

static uint8_t *vm_fresh(uint64_t span) {
    mach_vm_address_t a = 0;
    kern_return_t kr = mach_vm_allocate(mach_task_self(), &a, span, VM_FLAGS_ANYWHERE);
    if (kr != KERN_SUCCESS) { LOG("【红】vpool: mach_vm_allocate(%#llx) failed kr=%d", span, kr); return NULL; }
    return (uint8_t *)(uintptr_t)a;
}

int totk_vpool_init(pool_t *o) {
    int phys = (o->flags & F_PHYSICAL) != 0, virt = (o->flags & F_VIRTUAL) != 0;
    o->game_mem = o->mem; o->host = NULL; o->span = 0;
    if (phys == virt) { LOG("【红】vpool: pool flags %#x must be exactly one of PHYSICAL/VIRTUAL", o->flags); return 0; }
    if (!o->size || o->size % TOTK_VPOOL_PAGE) { LOG("【红】vpool: pool size %#llx not a multiple of 64 KiB", o->size); return 0; }
    if (virt && o->mem) { LOG("【红】vpool: virtual pool given storage %p", (void *)o->mem); return 0; }
    if (phys && !o->mem) { LOG("【红】vpool: physical pool without storage"); return 0; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {
        if ((uintptr_t)o->mem % host_page()) { LOG("【红】vpool: CPU-visible physical pool %p not %#llx aligned; cannot alias", (void *)o->mem, host_page()); return 0; }
        return 1;   // aliases the game storage directly
#elif defined(GAME_TOMODACHI)
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {
        if ((uintptr_t)o->mem % host_page()) { LOG("【红】vpool: CPU-visible physical pool %p not %#llx aligned; cannot alias (size=%#llx flags=%#x)", (void *)o->mem, host_page(),o->size,o->flags); return 0; }
        return 1;   // aliases the game storage directly
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {
        if ((uintptr_t)o->mem % host_page()) { LOG("【红】vpool: CPU-visible physical pool %p not %#llx aligned; cannot alias", (void *)o->mem, host_page()); return 0; }
        return 1;   // aliases the game storage directly
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {
        if ((uintptr_t)o->mem % host_page()) { LOG("【红】vpool: CPU-visible physical pool %p not %#llx aligned; cannot alias", (void *)o->mem, host_page()); return 0; }
        return 1;   // aliases the game storage directly
#else
#if defined(GAME_KIRBY)
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {
        if ((uintptr_t)o->mem % host_page()) { LOG("【红】vpool: CPU-visible physical pool %p not %#llx aligned; cannot alias", (void *)o->mem, host_page()); return 0; }
        return 1;   // aliases the game storage directly
#else
    static int said; const int say = said++ < 8;   /* 2026-12-05: what OOT's pools are (a mapped alias turns several optimisations off) */
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {   // keeps the game storage: a whole mapping shares it, a remap needs 16 KiB aligned pages
#ifdef GAME_CP77
        /* Cyberpunk 2077: the game maps pages of this pool into its virtual pools (true sparse, no whole first mapping),
           so the remap path is the only one that can serve it and the misaligned storage would fail every request. */
        if ((uintptr_t)o->mem % host_page() && !(o->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL)) {
            if (g_npm >= (int)(sizeof g_pm / sizeof *g_pm)) { LOG("【红】vpool: more than %d misaligned CPU-visible physical pools; %p keeps its game storage (remaps of it fail)", (int)(sizeof g_pm / sizeof *g_pm), (const void *)o->mem); return 1; }
            o->span = round_up(o->size, host_page());
            uint8_t *const mirror = vm_fresh(o->span);
            if (!mirror) return 0;   /* the pool fails loudly: without a mirror every MapVirtual into it would fail */
            nvn_dirty_add_range(o->mem, o->size);
            nvn_dirty_protect(o->mem, o->size);   /* arm BEFORE recording stamp so no concurrent write is missed */
            pthread_mutex_lock(&g_map_mu);
            g_pm[g_npm++] = (pmirror){.p = o, .stamp = 0};   /* fresh range starts at gen=0, so stamp=0 catches every first write */
            atomic_store_explicit(&g_pm_used, 1, memory_order_release);
            pthread_mutex_unlock(&g_map_mu);
            o->host = mirror; o->mem = mirror;    /* game_mem keeps the game's own view; MemoryPoolMap returns it (hle_nvn.c) */
            if (say) LOG("vpool: physical pool %p size %#llx flags %#x is not on %#llx-byte host pages: mirrored at %p, the game keeps %p (dirty-run sync at submit)",
                         (void *)o->game_mem, (unsigned long long)o->size, o->flags, (unsigned long long)host_page(), (void *)o->host, (void *)o->game_mem);
            return 1;
        }
#endif
        if (say) LOG("vpool: physical pool %p size %#llx flags %#x (CPU-visible: the game storage%s)", (void *)o->mem, (unsigned long long)o->size, o->flags,
                     (uintptr_t)o->mem % host_page() ? ", not 16 KiB aligned: shared by a whole mapping, not remapped" : "");
        return 1;
#endif
#endif
#endif
#endif
    }
    o->span = round_up(o->size, host_page());
    o->host = vm_fresh(o->span);
    if (!o->host) return 0;
    o->mem = o->host;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
    if (say) LOG("vpool: %s pool %p size %#llx flags %#x (host storage)", phys ? "physical" : "virtual", (void *)o->mem, (unsigned long long)o->size, o->flags);
#endif
#endif
#endif
#endif
    return 1;
}

int totk_vpool_fini(pool_t *o) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
    if (o->flags & F_VIRTUAL) vt_forget(o);
#ifdef GAME_CP77
    int mirrored = 0;
#endif
    pthread_mutex_lock(&g_map_mu);
    if ((o->flags & F_VIRTUAL) && o->mem && o->size) vmap_note((uintptr_t)o->mem, o->size, 0, 0);
    for (int k = 0; k < 8; k++) if (g_vpool_keep[k].v == o) g_vpool_keep[k].v = NULL;
#ifdef GAME_CP77
    for (int i = 0; i < g_npm; i++) if (g_pm[i].p == o) {   /* a mirrored physical pool: drop its dirty-run tracking */
        g_pm[i] = g_pm[--g_npm];
        if (!g_npm) atomic_store_explicit(&g_pm_used, 0, memory_order_release);
        mirrored = 1;
        break;
    }
#endif
    pthread_mutex_unlock(&g_map_mu);
#ifdef GAME_CP77
    if (mirrored) nvn_dirty_remove_range(o->game_mem);
#endif
#endif
#endif
#endif
#endif
    if (!o->host) return 0;
    mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)(uintptr_t)o->host, o->span);
    o->host = NULL; o->mem = o->game_mem; o->span = 0;
    return 1;
}

static int check_request(const pool_t *v, const totk_mapping_request *r, int i) {
    uint64_t end = (uint64_t)r->virtual_offset + r->size;
    if (r->virtual_offset < 0 || r->physical_offset < 0 || !r->size) { LOG("【红】vpool: request %d negative/empty range", i); return 0; }
    if ((r->virtual_offset | r->physical_offset | r->size) % TOTK_VPOOL_PAGE) { LOG("【红】vpool: request %d not 64 KiB aligned (v=%#llx p=%#llx n=%#llx)", i, r->virtual_offset, r->physical_offset, r->size); return 0; }
    if (end < r->size || end > v->size) { LOG("【红】vpool: request %d exceeds virtual pool (%#llx > %#llx)", i, end, v->size); return 0; }
    if (!r->physical_pool) return 1;   // unmap
    const pool_t *p = (const pool_t *)(const void *)r->physical_pool;
    if (p->magic != POOL_MAGIC || !(p->flags & F_PHYSICAL)) { LOG("【红】vpool: request %d source %p is not a physical pool", i, (const void *)p); return 0; }
    uint64_t pend = (uint64_t)r->physical_offset + r->size;
    if (pend < r->size || pend > p->size) { LOG("【红】vpool: request %d exceeds physical pool (%#llx > %#llx)", i, pend, p->size); return 0; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
    return 1;
}
// A remap moves whole host pages: the source must sit on them as the target does.
static int check_remap(const pool_t *v, const totk_mapping_request *r, int i) {
    if (!r->physical_pool) return 1;
    const pool_t *p = (const pool_t *)(const void *)r->physical_pool;
    const uintptr_t src = (uintptr_t)(p->mem + r->physical_offset), dst = (uintptr_t)(v->mem + r->virtual_offset);
    if ((src | dst) % host_page()) {
        LOG("【红】vpool: request %d cannot be remapped: physical pool %p + %#llx (%p) is not on %#llx byte host pages; only a whole first mapping shares such storage",
            i, (const void *)p->mem, (unsigned long long)r->physical_offset, (void *)src, (unsigned long long)host_page());
        return 0;
    }
    return 1;
}
// The first mapping of a tracked pool decides; a pointed pool then takes requests of the same base only. g_map_mu held.
// Returns -1 when the remap path applies, else the result.
#ifdef TOTK_VPOOL_POINT_AT_HOOK
extern void TOTK_VPOOL_POINT_AT_HOOK(void);
#else
#define TOTK_VPOOL_POINT_AT_HOOK() ((void)0)
#endif
static int point_at(pool_t *v, int count, const totk_mapping_request *r) {
    vtrack *t = vt_find(v);
    if (!t) return -1;
    if (!t->decided && count > 0) {
        const pool_t *p = (const pool_t *)(const void *)r[0].physical_pool;
        const int whole = p && r[0].virtual_offset == 0 && r[0].size == v->size;
        int same = whole;
        for (int i = 1; same && i < count; i++) same = r[i].physical_pool == r[0].physical_pool && r[i].physical_offset - r[i].virtual_offset == r[0].physical_offset;
        if (same && !t->taken) {
            uint8_t *base = p->mem + r[0].physical_offset;
            TOTK_VPOOL_POINT_AT_HOOK();
            nvn_dirty_remove_range(v->mem); mtl_pool_del(v->mem);
            if (v->host) { mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)(uintptr_t)v->host, v->span); v->host = NULL; v->span = 0; }
            v->mem = base;
            mtl_pool_add(v->mem, v->size); nvn_dirty_add_range(v->mem, v->size);
            vmap_note((uintptr_t)v->mem, v->size, (uintptr_t)v->mem, p->flags);
            t->pointed = 1; t->phys = p; t->delta = r[0].physical_offset;
            t->decided = 1;
            /* Release g_vt_open ONLY after v->mem relocation and pool registration complete under g_map_mu. */
            atomic_fetch_sub_explicit(&g_vt_open, 1, memory_order_release);
            LOG("vpool: virtual pool storage %p (%#llx bytes) is physical pool %p + %#llx: mapped whole at one base, nothing given out before (no remap)",
                (void *)v->mem, (unsigned long long)v->size, (const void *)p->mem, (unsigned long long)r[0].physical_offset);
            return 1;
        }
        t->decided = 1;
        atomic_fetch_sub_explicit(&g_vt_open, 1, memory_order_release);
        if (same) LOG("vpool: virtual pool %p gave out addresses of its own storage before its first (whole) mapping: remapped, not shared", (void *)v->mem);
    }
    if (!t->pointed) return -1;
    for (int i = 0; i < count; i++) {
        if (!r[i].physical_pool) continue;   // unmapping: the storage stays, as nxnative does
        if ((const pool_t *)(const void *)r[i].physical_pool != t->phys || r[i].physical_offset - r[i].virtual_offset != t->delta) {
            LOG("【红】vpool: request %d maps virtual pool %p onto %p + %#llx, but its storage is physical pool %p + %#llx (separate runs are not implemented)", i, (void *)v->mem,
                (const void *)r[i].physical_pool, (unsigned long long)(r[i].physical_offset - r[i].virtual_offset), (const void *)t->phys, (unsigned long long)t->delta);
            return 0;
        }
    }
#endif
#endif
#endif
#endif
    return 1;
}

// TOTK diagnostics: mapping table (virtual range -> CPU address of the physical backing) defined above.
int totk_vpool_backing(uintptr_t va, uint64_t len, uintptr_t *cpu) {
    pthread_mutex_lock(&g_map_mu); int r = 0;
    int pos = vmap_lower_bound(va);
    if (pos < g_nvmap) {
        const vmap_ent *e = &g_vmap[pos];
        if (e->cpu && va >= e->va && va + len <= e->va + e->size) { *cpu = e->cpu + (va - e->va); r = 1; }
    }
    pthread_mutex_unlock(&g_map_mu); return r;
}
int totk_vpool_backing_flags(uintptr_t va, uint64_t len, uint32_t *pflags_out) {
    pthread_mutex_lock(&g_map_mu);
    int r = 0;
    uint32_t pf = 0;
    uintptr_t end = va + (uintptr_t)(len ? len : 1);
    int pos = vmap_lower_bound(va);
    for (int i = pos; i < g_nvmap && g_vmap[i].va < end; i++) {
        if (!g_vmap[i].cpu) continue;
        pf |= g_vmap[i].pflags;
        r = 1;
    }
    pthread_mutex_unlock(&g_map_mu);
    if (r && pflags_out) *pflags_out = pf;
    return r;
}
static int apply_request(pool_t *v, const totk_mapping_request *r) {
    mach_vm_address_t dst = (mach_vm_address_t)(uintptr_t)(v->mem + r->virtual_offset);
    kern_return_t kr;
    if (!r->physical_pool) {
        kr = mach_vm_allocate(mach_task_self(), &dst, r->size, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE);
    } else {
        const pool_t *p = (const pool_t *)(const void *)r->physical_pool;
        vm_prot_t cur, max;
        kr = mach_vm_remap(mach_task_self(), &dst, r->size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
                           (mach_vm_address_t)(uintptr_t)(p->mem + r->physical_offset), FALSE, &cur, &max, VM_INHERIT_NONE);
        if (kr == KERN_SUCCESS && (cur & (VM_PROT_READ | VM_PROT_WRITE)) != (VM_PROT_READ | VM_PROT_WRITE)) { LOG("【红】vpool: alias lost RW (prot=%d)", cur); return 0; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
        if (kr == KERN_SUCCESS) vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, (uintptr_t)(p->mem + r->physical_offset), p->flags);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
        if (kr == KERN_SUCCESS) vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, (uintptr_t)(p->mem + r->physical_offset), p->flags);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
        if (kr == KERN_SUCCESS) vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, (uintptr_t)(p->mem + r->physical_offset), p->flags);
#else
#if defined(GAME_KIRBY)
        if (kr == KERN_SUCCESS) vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, (uintptr_t)(p->mem + r->physical_offset), p->flags);
#else
        if (kr == KERN_SUCCESS) {
            vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, (uintptr_t)(p->mem + r->physical_offset), p->flags);
            /* the virtual side only: that is where GPU bindings point and where write tracking (by host address)
               misses what the CPU writes through the physical pool (Ocarina of Time: physical 0x18c GPU-no-access,
               virtual 0x2a1 CPU-no-access, so no GPU binding names a physical address) */
            alias_note((uint64_t)(uintptr_t)(v->mem + r->virtual_offset), r->size);
        }
#endif
#endif
#endif
#endif
    }
    if (!r->physical_pool && kr == KERN_SUCCESS) vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, 0, 0);
    if (kr != KERN_SUCCESS || dst != (mach_vm_address_t)(uintptr_t)(v->mem + r->virtual_offset)) {
        LOG("【红】vpool: remap at %#llx size %#llx failed kr=%d", (unsigned long long)dst, r->size, kr);
        return 0;
    }
    return 1;
}

int totk_vpool_map(pool_t *v, int count, const totk_mapping_request *r) {
    if (!v || v->magic != POOL_MAGIC || !(v->flags & F_VIRTUAL) || !v->mem) { LOG("【红】vpool: MapVirtual target %p is not a virtual pool", (void *)v); return 0; }
    if (count < 0 || (count && !r)) { LOG("【红】vpool: invalid request count %d", count); return 0; }
    for (int i = 0; i < count; i++) if (!check_request(v, &r[i], i)) return 0;
    pthread_mutex_lock(&g_map_mu);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
    const int shared = point_at(v, count, r);
    if (shared >= 0) { pthread_mutex_unlock(&g_map_mu); return shared; }
    for (int i = 0; i < count; i++) if (!check_remap(v, &r[i], i)) { pthread_mutex_unlock(&g_map_mu); return 0; }
    /* CP77（2026-12-12，agent-2 定位）：重映射把整个虚拟池的 Metal 派生数据（存储共享条目
       g_by_storage、序列号→纹理表）一次性作废，客方随后每个序号都重新 newTexture ——
       实测每帧上百张、撤销登记 60 GB 而驱动只回收得极慢，是 P1 内存增长的主因之一。
       若这一次重映射与上一次逐字段相同（后备池、池内偏移、虚拟偏移、长度全没变），
       虚拟地址上的物理页没换，纹理内容与布局都仍然有效：只做 VM 重映，不作废派生数据。
       CP77_VPOOL_KEEP=0 可关（默认开，用于 A/B）。 */
    int same = 0;
    const char *e_keep = getenv("CP77_VPOOL_KEEP");
    if ((!e_keep || *e_keep != '0') && count > 0 && count <= 16) {
        for (int k = 0; k < 8; k++) {
            if (g_vpool_keep[k].v != v || g_vpool_keep[k].vmem != (void *)v->mem || g_vpool_keep[k].n != count) continue;
            same = 1;
            for (int i = 0; i < count && same; i++)
                same = g_vpool_keep[k].r[i].physical_pool == r[i].physical_pool &&
                       g_vpool_keep[k].r[i].physical_offset == r[i].physical_offset &&
                       g_vpool_keep[k].r[i].virtual_offset == r[i].virtual_offset &&
                       g_vpool_keep[k].r[i].size == r[i].size;
            if (same) { static long said; if (said++ < 6) LOG("vpool: 重映射与上次逐字段相同（虚拟池 %p，%d 段）：跳过页表重映与 Metal 池重建", (void *)v->mem, count); break; }
        }
    }
    if (same) { pthread_mutex_unlock(&g_map_mu); return 1; }
#endif
#endif
#endif
#endif
    // GPU page tables of the old zero-copy buffer and dirty-page protections refer to the replaced pages.
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
    __atomic_store_n(&g_aliases_used, 1, __ATOMIC_RELEASE);
#endif
#endif
#endif
#endif
#ifdef GAME_CP77
    /* Keep untouched pages' dirty generations and protections intact across partial virtual remaps:
       removing and re-adding the entire virtual pool zeroes r->gen[] for every other streaming texture
       in the pool, permanently erasing pending dirty marks from totk_vpool_sync / earlier MapVirtual
       calls and leaving those ASTC textures stuck on all-zero (solid magenta) uploads. */
    for (int i = 0; i < count; i++)
        if (r[i].size) nvn_dirty_mark(v->mem + r[i].virtual_offset, (size_t)r[i].size);
    mtl_pool_del(v->mem);
    int ok = 1;
    for (int i = 0; ok && i < count; i++) ok = apply_request(v, &r[i]);
    mtl_pool_add(v->mem, v->size);
    if (!nvn_dirty_tracked(v->mem, v->size)) nvn_dirty_add_range(v->mem, v->size);
    for (int i = 0; i < count; i++)
        if (r[i].size) nvn_dirty_mark(v->mem + r[i].virtual_offset, (size_t)r[i].size);
#else
    nvn_dirty_remove_range(v->mem);
    mtl_pool_del(v->mem);
    int ok = 1;
    for (int i = 0; ok && i < count; i++) ok = apply_request(v, &r[i]);
    mtl_pool_add(v->mem, v->size);
    nvn_dirty_add_range(v->mem, v->size);
#endif
    {   /* 记下这一次重映射，供下一次比较；超过 16 段或 0 段时清空该池的旧缓存避免误判 */
        int slot = -1;
        for (int k = 0; k < 8; k++) if (g_vpool_keep[k].v == v) { slot = k; break; }
        if (count > 0 && count <= 16) {
            if (slot < 0) for (int k = 0; k < 8; k++) if (!g_vpool_keep[k].v) { slot = k; break; }
            if (slot >= 0) { g_vpool_keep[slot].v = v; g_vpool_keep[slot].vmem = (void *)v->mem; g_vpool_keep[slot].n = count;
                             for (int i = 0; i < count; i++) g_vpool_keep[slot].r[i] = r[i]; }
        } else if (slot >= 0) {
            g_vpool_keep[slot].v = NULL;
        }
    }
    pthread_mutex_unlock(&g_map_mu);
    if (!ok) die("vpool: mapping failed after validation; virtual pool %p is inconsistent", (void *)v);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
    { static int said; if (said++ < 8) {   /* 2026-12-05: which ranges are aliased (diagnostic, the first calls only) */
        LOG("vpool: map %d request(s) into virtual pool %p size %#llx", count, (void *)v->mem, (unsigned long long)v->size);
        for (int i = 0; i < count && i < 8; i++) { const pool_t *p = (const pool_t *)(const void *)r[i].physical_pool;
            LOG("vpool:   v+%#llx <- %s p+%#llx size %#llx (physical pool %p size %#llx flags %#x)", (unsigned long long)r[i].virtual_offset,
                p ? "physical" : "unmap", (unsigned long long)r[i].physical_offset, (unsigned long long)r[i].size,
                p ? (void *)p->mem : NULL, p ? (unsigned long long)p->size : 0ull, p ? p->flags : 0u); } } }
#endif
#endif
#endif
#endif
    return 1;
}
