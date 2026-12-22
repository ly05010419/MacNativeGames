/* How nvn_dirty.c uses a tracking range that another thread can end meanwhile. Included there after range_t, g_r and
   find(); one text for every copy of the tracker.

   find() takes no lock, so from the moment it returns the game can finalize the pool on another thread
   (nvn_dirty_remove_range), and the range's slot can go to another pool: another base, end and other page arrays. The
   tracker used to look an address up once to see whether it is tracked and once more for the work. A player's Tears of
   the Kingdom (1.4.3, December 2026) ended in nvn_dirty_since because the pool was finalized between the two: the
   write-backs of completed stages (45167438) do not run in the replay section, which is what a finalize takes.

   Questions (tracked, since, runs_since, span_epoch) read the registration once (reg_read, reg_at), and after their last
   look at the pages ask whether it is still that one (reg_same). If it is not, the span is untracked, which every caller
   takes for "written".

   Work on the pages' protection (the fault handler, the preparation of a host write, a write on the GPU's behalf, a
   span set read-only) holds the range (range_hold, range_let_go). A held range can still be retired: its pages are then
   writable and their states NONE. But no other pool gets its slot before it is let go (slot_free), so its base, its
   arrays and the page numbers stay those of the range that was found. Atomics only: the fault handler holds too.

   Setting a span read-only must not land after the retirement made its pages writable: read-only pages in no live range
   fault with nobody to answer, a crash. Where a pool has one range, nvn_dirty_protect keeps g_slot_mu, the retirement's
   lock, from the lookup to the last page (nxnative af616f54); where it can have several, the retirement raises g_rdying
   first and protect_seg asks for it.

   After that: what the signal handler is told about a write that faulted (on_fault), and pages kept writable while Metal
   makes a buffer over them (nvn_dirty_map_begin). */

#include <mach/mach.h>
#include <sys/ucontext.h>

#ifndef RANGE_FIELD   // a plain field that another thread may be writing for the slot's next pool (the race test stops at each)
#define RANGE_FIELD(field) __atomic_load_n(&(field), __ATOMIC_ACQUIRE)
#endif

static _Atomic uint64_t g_births;   // registrations so far (range_t.birth)

/* One registration as reg_at read it. */
typedef struct {
    range_t *r;
    uint64_t birth;
    uintptr_t base, end;
    _Atomic uint64_t *gen;
#ifdef RANGE_HAS_BLK
    _Atomic uint64_t *blk;
#endif
} reg_t;

/* Is the slot still under the registration that was read, and in use? Every load of a range's fields and arrays is an
   acquire one (or stronger) and the next pool's come after the fence in slot_reuse, so whoever read one of the next
   pool's values sees here that the old registration is over. live before birth: a new registration stores its birth
   first. (An acquire fence here instead costs a few ns in each question; there are thousands in a frame.) */
static int reg_same(const reg_t *g) {
    return atomic_load_explicit(&g->r->live, memory_order_acquire) && atomic_load_explicit(&g->r->birth, memory_order_relaxed) == g->birth;
}

/* The registration that holds address a, its fields read one by one: 1 and *g, or 0 (untracked). Whether they belong
   together only reg_same can say: ask it before g's arrays are used, and after the last look at them. */
static int reg_read(uintptr_t a, reg_t *g) {
    range_t *r = find(a);
    if (!r) return 0;
    g->r = r;
    g->birth = atomic_load_explicit(&r->birth, memory_order_acquire);   // before the fields: a slot that changes hands from here on has another birth
    g->base = RANGE_FIELD(r->base);
    g->end = RANGE_FIELD(r->end);
    g->gen = RANGE_FIELD(r->gen);
#ifdef RANGE_HAS_BLK
    g->blk = RANGE_FIELD(r->blk);
#endif
    return a >= g->base && a < g->end;
}

/* The same with that asked: 0 also when the pool was retired while its registration was read. */
static int reg_at(uintptr_t a, reg_t *g) { return reg_read(a, g) && reg_same(g); }

/* Pages [p, q] of g: one written after stamp? */
static int pages_since(const reg_t *g, uintptr_t p, uintptr_t q, uint64_t stamp);
#ifndef RANGE_HAS_BLK
static int pages_since(const reg_t *g, uintptr_t p, uintptr_t q, uint64_t stamp) {
    for (uintptr_t i = p; i <= q; i++) if (atomic_load(&g->gen[i]) > stamp) return 1;
    return 0;
}
#endif

/* Was a page of [a, e), all of it in g (reg_read), written after stamp? 1 also when the pool was retired meanwhile: it is
   untracked then. The generation of the last write before an upload is at most the stamp taken for it, that of any later
   write is above it. latest first: mostly nothing in the whole pool was written since the stamp, and no page needs a look. */
static int reg_since(const reg_t *g, uintptr_t a, uintptr_t e, uint64_t stamp) {
    if (atomic_load(&g->r->latest) > stamp && (!reg_same(g) || pages_since(g, (a - g->base) >> g_shift, (e - 1 - g->base) >> g_shift, stamp))) return 1;
    return !reg_same(g);
}

/* Hold the range find(a) gave. 0: it was retired since (and its pages made writable before that); nothing is held.
   The count goes up before the look at live: either this sees the range retired, or slot_free sees the hold. */
static int range_hold(range_t *r, uintptr_t a) {
    atomic_fetch_add(&r->holds, 1);
    if (atomic_load(&r->live) && a >= r->base && a < r->end) return 1;
    atomic_fetch_sub(&r->holds, 1);
    return 0;
}
static void range_let_go(range_t *r) { atomic_fetch_sub(&r->holds, 1); }

/* Under g_slot_mu: may the slot go to a new pool? */
static int slot_free(range_t *r) { return !atomic_load(&r->live) && !atomic_load(&r->holds); }

/* Under g_slot_mu, before the first write for the new pool, and the last before live = 1. */
static void slot_reuse(void) { atomic_thread_fence(memory_order_release); }
static void range_born(range_t *r) { atomic_store(&r->birth, atomic_fetch_add(&g_births, 1) + 1); }   // its page generations start over

/* ---- A write that faulted (the signal handler asks: yours?) ----

   "Not ours" ends the game, and the fault is history by the time anybody looks: in between another thread can have ended
   the pool, which makes its pages writable, and can have registered the memory again, no page of it read-only yet. No
   range answers for the page then, and the write would go through. So a page the tracker has no word on is not disowned
   before the kernel has said what the page allows now; if that is the access, it is run again.

   Nothing is changed for it. Echoes of Wisdom kept a list of ended pools and made such a page writable itself: by then it
   could be the next pool's, read-only, and the game's writes there went unseen from then on.

   A page is disowned when the kernel refuses twice with no registration born in between. Once is not enough: a pool can
   go live, and its page read-only, between the lookup and the kernel's answer. One pool at most is born and not yet live
   (g_slot_mu), so the second lookup finds it. */

#ifndef RANGE_READ_FAULTS   // can the tracker refuse a read? (the no-read probe of some copies does)
#define RANGE_READ_FAULTS 0
#endif
/* r: held. 1: run the access again; 0: no word on it (the page was never read-only under this registration, or stays
   another thread's). */
static int fault_in(range_t *r, void *addr, int is_write, void *uc);

/* Was it the page that refused: a translation, access flag or permission fault of a data access? Anything else, such as an
   address that is not aligned, fails again however often it is run. */
static int page_refused(const void *uc) {
    if (!uc) return 1;   // a test's own call
    uint32_t esr = ((const ucontext_t *)uc)->uc_mcontext->__es.__esr, kind = esr & 0x3f;
    return esr >> 26 == 0x24 && kind >= 0x04 && kind <= 0x0f;
}
static int page_allows(uintptr_t a, int is_write) {   // now, by the kernel's word
    vm_address_t at = a; vm_size_t size; vm_region_basic_info_data_64_t info; mach_port_t object;
    mach_msg_type_number_t n = VM_REGION_BASIC_INFO_COUNT_64;
    if (vm_region_64(mach_task_self(), &at, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &n, &object) != KERN_SUCCESS) return 0;
    return at <= a && (info.protection & (is_write ? VM_PROT_WRITE : VM_PROT_READ));   // at > a: the next memory after a hole
}

/* AGAIN_MOST times at one address with no pool registered in between: something else refuses it (contents that cannot be
   read back from the disk, say), and the thread would fault for ever. Then a crash report is better. */
enum { AGAIN_MOST = 100 };
static _Thread_local struct { uintptr_t a; uint64_t births; int times; } g_again;
static int run_again(uintptr_t a, uint64_t births) {
    if (g_again.a != a || g_again.births != births) { g_again.a = a; g_again.births = births; g_again.times = 0; }
    return ++g_again.times <= AGAIN_MOST;
}

/* 1: run the access again. 0: not ours. */
static int on_fault(void *addr, int is_write, void *uc) {
    uintptr_t a = (uintptr_t)addr;
    if (!(is_write || RANGE_READ_FAULTS) || !page_refused(uc)) return 0;
    uint64_t births = atomic_load(&g_births);
    for (int refused = 0; refused < 2; ) {
        range_t *r = find(a); int ours = 0;
        if (r && range_hold(r, a)) { ours = fault_in(r, addr, is_write, uc); range_let_go(r); }
        if (ours) return 1;
        if (page_allows(a, is_write)) return run_again(a, births);
        uint64_t now = atomic_load(&g_births);
        refused = now == births ? refused + 1 : 0;
        births = now;
    }
    return 0;
}

/* ---- A zero-copy GPU buffer over tracked memory (nvn_pool_buffer.inc) ----

   Metal takes the protection each page has while the buffer is made, and keeps it: over one page that is read-only then,
   the GPU can read the buffer and write nowhere in it. From nvn_dirty_map_begin to nvn_dirty_map_end every page of the
   span is writable, in whichever pools' ranges it lies, and nobody changes that: the pages are BUSY, and g_slot_mu, held
   all the time, lets no range come or go.

   The game's writes to a page that was read-only go unseen meanwhile, so what the page holds is summed up before and
   after. Changed, it counts as written; else it is read-only again with its generation kept. (To count each as written
   would send textures of the neighbours to the GPU again for every pool the game makes.)

   Ranges are taken by address, as in nvn_dirty_gpu_write_begin: of two threads that hold pages BUSY and wait for the
   next one, neither waits for the other. */

#ifndef RANGE_BUSY_WAIT   // some copies of busy_wait want to know who waits
#define RANGE_BUSY_WAIT(r, p) busy_wait(r, p)
#endif
static void unprotect_page(range_t *r, uintptr_t p);

typedef struct { range_t *r; uintptr_t p0, p1; } map_seg;   // pages p0..p1 of r
typedef struct { size_t n; map_seg *seg; uint64_t *sum; uint8_t *was; } map_tok;   // sum, was: a page each, one segment after the other
enum { MAP_NOT_OURS, MAP_WRITABLE, MAP_READ_ONLY };   // was: BUSY_WAIT_MS over and still another thread's; NONE; PROT

static uint64_t page_sum(const range_t *r, uintptr_t p) {   // one word changed: always another sum
    const uint64_t k = 0x9e3779b97f4a7c15ull, *w = (const uint64_t *)(r->base + (p << g_shift));
    uint64_t h[4] = { 0 };
    for (size_t i = 0; i < g_pg / sizeof *w; i += 4) for (int j = 0; j < 4; j++) h[j] = (h[j] ^ w[i + j]) * k;
    return ((h[0] * k + h[1]) * k + h[2]) * k + h[3];
}
static void map_protect(const map_tok *t, int prot) {   // the pages that were read-only, run by run
    const uint8_t *was = t->was;
    for (size_t s = 0; s < t->n; s++) {
        const map_seg *g = &t->seg[s]; uintptr_t pages = g->p1 - g->p0 + 1;
        for (uintptr_t i = 0, run; i < pages; i++) {
            for (run = i; i < pages && was[i] == MAP_READ_ONLY; i++) {}
            if (i > run) mp(g->r->base + ((g->p0 + run) << g_shift), (i - run) << g_shift, prot);
        }
        was += pages;
    }
}
/* *read_only: how many pages were not writable. NULL: no memory for the token, the pages are as they were. */
void *nvn_dirty_map_begin(const void *addr, size_t len, size_t *read_only) {
    uintptr_t a = (uintptr_t)addr, e = a + len, pg = (uintptr_t)getpagesize();
    size_t pages = (e + pg - 1) / pg - a / pg + 1, k = 0;   // of the span, and so of ranges in it: no two share a page
    map_tok *t = calloc(1, sizeof *t + pages * (sizeof *t->seg + sizeof *t->sum + sizeof *t->was));
    *read_only = 0;
    if (!t) return NULL;
    t->seg = (map_seg *)(t + 1); t->sum = (uint64_t *)(t->seg + pages); t->was = (uint8_t *)(t->sum + pages);
    pthread_mutex_lock(&g_slot_mu);
    for (int i = 0, slots = atomic_load(&g_nr); i < slots; i++) {
        range_t *r = &g_r[i];
        if (!atomic_load(&r->live) || e <= r->base || a >= r->end) continue;
        size_t at = t->n++;
        for (; at && t->seg[at - 1].r->base > r->base; at--) t->seg[at] = t->seg[at - 1];
        t->seg[at] = (map_seg){ r, a > r->base ? (a - r->base) >> g_shift : 0, ((e < r->end ? e : r->end) - 1 - r->base) >> g_shift };
    }
    for (size_t s = 0; s < t->n; s++) for (uintptr_t p = t->seg[s].p0; p <= t->seg[s].p1; p++, k++) {
        range_t *r = t->seg[s].r;
        for (;;) {
            uint8_t st = PG_NONE;
            if (atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) { t->was[k] = MAP_WRITABLE; break; }
            if (st == PG_PROT && atomic_compare_exchange_strong(&r->state[p], &st, PG_BUSY)) {
                t->was[k] = MAP_READ_ONLY; t->sum[k] = page_sum(r, p); ++*read_only; break; }
            if (st == PG_BUSY && !RANGE_BUSY_WAIT(r, p)) break;
        }
    }
    map_protect(t, PROT_READ | PROT_WRITE);
    return t;
}
void nvn_dirty_map_end(void *tok) {
    map_tok *t = tok; size_t k = 0;
    if (!t) return;
    map_protect(t, PROT_READ);   // first: a write from here on faults and waits for the state set below
    for (size_t s = 0; s < t->n; s++) for (uintptr_t p = t->seg[s].p0; p <= t->seg[s].p1; p++, k++) {
        range_t *r = t->seg[s].r;
        if (t->was[k] == MAP_READ_ONLY && page_sum(r, p) != t->sum[k]) unprotect_page(r, p);
        else if (t->was[k]) atomic_store(&r->state[p], t->was[k] == MAP_READ_ONLY ? PG_PROT : PG_NONE);
    }
    pthread_mutex_unlock(&g_slot_mu);
    free(t);
}
