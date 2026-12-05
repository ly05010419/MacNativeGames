// TOTK: NVN physical / virtual memory pools.
// A virtual pool is a host VM range whose 64 KiB pages alias pages of physical pools via mach_vm_remap
// (copy=FALSE), so CPU and GPU writes through either view hit the same physical pages.
// Physical pools marked CPU_NO_ACCESS cannot be observed except through virtual mappings, so they get
// 16 KiB-aligned host storage (game storage may be only 4/8 KiB aligned, which Darwin cannot remap).
// CPU-visible physical pools must alias the game storage itself and therefore must be 16 KiB aligned.
#include "totk_vpool.h"
#include "nvn_mtl.h"
#include "nvn_dirty.h"
#include "../../host/hle.h"
#include <mach/mach.h>
#include "mach_vm_compat.h"
#include <pthread.h>
#include <unistd.h>

#define F_CPU_NO_ACCESS NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS
#define F_GPU_NO_ACCESS NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS
#define F_PHYSICAL NVN_MEMORY_POOL_FLAGS_PHYSICAL
#define F_VIRTUAL NVN_MEMORY_POOL_FLAGS_VIRTUAL
#define POOL_MAGIC MAGIC('P', 'O', 'O', 'L')

static pthread_mutex_t g_map_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_aliases_used;
int totk_vpool_aliases_used(void) { return __atomic_load_n(&g_aliases_used, __ATOMIC_ACQUIRE); }
/* Every range that has been aliased, both sides (virtual and its physical backing), kept once added: a mapping later
   undone may still be read through stale state, so the answer only grows. The bounds give the common answer (a
   buffer outside every aliased range) without the lock. */
typedef struct { uint64_t lo, hi; } alias_range;
static alias_range g_alias[1024]; static int g_nalias; static uint64_t g_alias_lo = UINT64_MAX, g_alias_hi;
static pthread_mutex_t g_alias_mu = PTHREAD_MUTEX_INITIALIZER;
static void alias_note(uint64_t lo, uint64_t len) {
    if (!len) return;
    const uint64_t hi = lo + len;
    pthread_mutex_lock(&g_alias_mu);
    int known = 0;
    for (int i = 0; i < g_nalias; i++) if (g_alias[i].lo <= lo && hi <= g_alias[i].hi) { known = 1; break; }
    if (!known) {
        if (g_nalias < (int)(sizeof g_alias / sizeof *g_alias)) g_alias[g_nalias++] = (alias_range){lo, hi};
        else { g_alias[0].lo = lo < g_alias[0].lo ? lo : g_alias[0].lo; g_alias[0].hi = hi > g_alias[0].hi ? hi : g_alias[0].hi; }   /* full: widen one */
        if (lo < __atomic_load_n(&g_alias_lo, __ATOMIC_RELAXED)) __atomic_store_n(&g_alias_lo, lo, __ATOMIC_RELEASE);
        if (hi > __atomic_load_n(&g_alias_hi, __ATOMIC_RELAXED)) __atomic_store_n(&g_alias_hi, hi, __ATOMIC_RELEASE);
    }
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

static uint64_t host_page(void) { return (uint64_t)getpagesize(); }
static uint64_t round_up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }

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
    static int said; const int say = said++ < 8;   /* 2026-12-05: what OOT's pools are (a mapped alias turns several optimisations off) */
    if (phys && !(o->flags & F_CPU_NO_ACCESS)) {
        if ((uintptr_t)o->mem % host_page()) { LOG("【红】vpool: CPU-visible physical pool %p not %#llx aligned; cannot alias", (void *)o->mem, host_page()); return 0; }
        if (say) LOG("vpool: physical pool %p size %#llx flags %#x (CPU-visible: aliases the game storage)", (void *)o->mem, (unsigned long long)o->size, o->flags);
        return 1;   // aliases the game storage directly
    }
    o->span = round_up(o->size, host_page());
    o->host = vm_fresh(o->span);
    if (!o->host) return 0;
    o->mem = o->host;
    if (say) LOG("vpool: %s pool %p size %#llx flags %#x (host storage)", phys ? "physical" : "virtual", (void *)o->mem, (unsigned long long)o->size, o->flags);
    return 1;
}

int totk_vpool_fini(pool_t *o) {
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
    return 1;
}

// TOTK diagnostics: mapping table (virtual range -> CPU address of the physical backing) so a watch on a GPU
// address can protect the pages the CPU actually touches (the game reads/writes physical pools through their own view).
typedef struct { uintptr_t va, cpu; uint64_t size; } vmap_ent;
static vmap_ent g_vmap[512]; static int g_nvmap;
static void vmap_note(uintptr_t va, uint64_t size, uintptr_t cpu) {
    for (int i = 0; i < g_nvmap; i++) if (g_vmap[i].va == va) { g_vmap[i] = (vmap_ent){va, cpu, size}; return; }
    if (g_nvmap < 512) g_vmap[g_nvmap++] = (vmap_ent){va, cpu, size};
}
int totk_vpool_backing(uintptr_t va, uint64_t len, uintptr_t *cpu) {
    pthread_mutex_lock(&g_map_mu); int r = 0;
    for (int i = 0; i < g_nvmap; i++) { const vmap_ent *e = &g_vmap[i]; if (e->cpu && va >= e->va && va + len <= e->va + e->size) { *cpu = e->cpu + (va - e->va); r = 1; break; } }
    pthread_mutex_unlock(&g_map_mu); return r;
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
        if (kr == KERN_SUCCESS) {
            vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, (uintptr_t)(p->mem + r->physical_offset));
            /* the virtual side only: that is where GPU bindings point and where write tracking (by host address)
               misses what the CPU writes through the physical pool (Ocarina of Time: physical 0x18c GPU-no-access,
               virtual 0x2a1 CPU-no-access, so no GPU binding names a physical address) */
            alias_note((uint64_t)(uintptr_t)(v->mem + r->virtual_offset), r->size);
        }
    }
    if (!r->physical_pool && kr == KERN_SUCCESS) vmap_note((uintptr_t)(v->mem + r->virtual_offset), r->size, 0);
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
    // GPU page tables of the old zero-copy buffer and dirty-page protections refer to the replaced pages.
    __atomic_store_n(&g_aliases_used, 1, __ATOMIC_RELEASE);
    nvn_dirty_remove_range(v->mem);
    mtl_pool_del(v->mem);
    int ok = 1;
    for (int i = 0; ok && i < count; i++) ok = apply_request(v, &r[i]);
    mtl_pool_add(v->mem, v->size);
    nvn_dirty_add_range(v->mem, v->size);
    pthread_mutex_unlock(&g_map_mu);
    if (!ok) die("vpool: mapping failed after validation; virtual pool %p is inconsistent", (void *)v);
    { static int said; if (said++ < 8) {   /* 2026-12-05: which ranges are aliased (diagnostic, the first calls only) */
        LOG("vpool: map %d request(s) into virtual pool %p size %#llx", count, (void *)v->mem, (unsigned long long)v->size);
        for (int i = 0; i < count && i < 8; i++) { const pool_t *p = (const pool_t *)(const void *)r[i].physical_pool;
            LOG("vpool:   v+%#llx <- %s p+%#llx size %#llx (physical pool %p size %#llx flags %#x)", (unsigned long long)r[i].virtual_offset,
                p ? "physical" : "unmap", (unsigned long long)r[i].physical_offset, (unsigned long long)r[i].size,
                p ? (void *)p->mem : NULL, p ? (unsigned long long)p->size : 0ull, p ? p->flags : 0u); } } }
    return 1;
}
