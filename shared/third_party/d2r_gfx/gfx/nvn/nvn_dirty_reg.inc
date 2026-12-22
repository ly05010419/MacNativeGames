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
   first and protect_seg asks for it. */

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
