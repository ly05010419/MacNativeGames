/* The UI layouts changed in the running game (Tears of the Kingdom 1.4.3 on the Mac): from its own 16:9 ones to the
   16:10 ones (ui_layouts.h) and back, when the settings panel's aspect ratio asks for the other set. Included by
   services.c after mem_scan.h, whose reads it uses.
   What there is to change (read in the game's memory, 2026-12-20): the layout archive, unpacked, lies there once, and the
   two sets differ in 423 of its words; a screen built after they are written has the new values. The common screens are
   built at boot and live on: nn::ui2d panes with, from the object, +0x08 the link in the parent's list, +0x18 the parent,
   +0x20 the children, +0x30 translate, +0x48 scale, +0x50 size, +0x58 flags (bit 4: the matrix is to be made again) and
   +0xb0 the name. A screen's root has no parent and is named RootPane; which layout it is, its panes' names tell.
   romfs-patches-16x10/live.tsv says what changes (scripts/live_layouts.py). A move is added and a scale multiplied, so what the game
   or an animation has done to a pane since stays. Heavy scanning runs off-thread with zero writes; archive and pane
   targets are re-verified and committed inside a brief paused guest window through mach_vm_write: preferring the
   #2156 safe guest pause barrier when linked (preserving any pre-existing user pause), otherwise using threads.c's
   sealed guest-freeze gate under memory_lock (blocking new guest-thread entry in thread_main while Mach-suspending
   already-started guest threads). Standalone builds with neither gate linked fail closed with zero writes; any
   re-verification failure also aborts cleanly with zero writes. The boot and title archives' layouts are listed as
   unchanged; a root that fits nothing listed gets what nearly every layout does, the scale. */
#pragma once
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE
#include "ui_layouts.h"

extern int runtime_threads_pause(uint64_t timeout_ns) __attribute__((weak_import));
extern void runtime_threads_resume(void) __attribute__((weak_import));
extern int runtime_threads_is_paused(void) __attribute__((weak_import));
extern int runtime_guest_freeze_begin(unsigned *ports, int max) __attribute__((weak_import));
extern void runtime_guest_freeze_end(const unsigned *ports, int nports) __attribute__((weak_import));

enum { LL_ROOTS = 512, LL_PANES = 6000, LL_NAMES = 192, LL_LINE = 16384, LL_MAX_WRITES = 8192, LL_MAX_THREADS = 512, LL_UNKNOWN_LOG = 32 };
enum { LL_PAUSE_NONE = 0, LL_PAUSE_THREADS = 1, LL_PAUSE_FREEZE = 2 };
enum { LL_FAIL_NONE = 0, LL_FAIL_ARCHIVE_HEAD, LL_FAIL_ARCHIVE_WORD, LL_FAIL_PANE_VERIFY, LL_FAIL_ARCHIVE_WRITE, LL_FAIL_PANE_WRITE };
#define LL_PAUSE_TIMEOUT_NS 1500000000ULL

typedef struct { char name[32]; float y, sy; int n; char names[LL_NAMES][25]; } LLayout;
typedef struct { char layout[32], pane[25], field[3]; float own, tall; int n; char beside[64][25]; } LEdit;
typedef struct { uint32_t at; uint8_t own[4], tall[4]; } LWord;
typedef struct { uint64_t at, parent; char name[25]; } LPane;
typedef struct { uint64_t field_at, flags_at; float old_val, new_val; uint8_t old_flags, new_flags; } LWrite;
typedef struct { int mode, we_paused, mem_locked, nports; unsigned ports[LL_MAX_THREADS]; } LLPause;
static struct { int nl, ne, nw; LLayout l[160]; LEdit e[96]; LWord w[1024]; uint8_t head[64]; } *ll;
static double ll_shape;   /* 0: as the start loaded them */
static pthread_mutex_t ll_lock = PTHREAD_MUTEX_INITIALIZER;
static const uint8_t *ll_pat; static size_t ll_len; static uint64_t *ll_out; static int ll_max, ll_n;

/* The shape of the layouts in force: nvn_mtl.m squeezes the UI from it. */
double runtime_layout_aspect(void) {
    double a; pthread_mutex_lock(&ll_lock); if (!(ll_shape > 0)) ll_shape = ui_layout_loaded(getenv("TOTK_LAYOUT_ASPECT"));
    a = ll_shape; pthread_mutex_unlock(&ll_lock); return a;
}
static int ll_write(uint64_t at, const void *from, size_t len) {
    return mach_vm_write(mach_task_self(), at, (vm_offset_t)(uintptr_t)from, (mach_msg_type_number_t)len) == KERN_SUCCESS;
}
static int ll_threads_pause_available(void) {
    return &runtime_threads_pause && &runtime_threads_resume && &runtime_threads_is_paused;
}
static int ll_freeze_available(void) {
    return &runtime_guest_freeze_begin && &runtime_guest_freeze_end;
}
static int ll_pause_available(void) {
    return ll_threads_pause_available() || ll_freeze_available();
}
/* Enter a guest safe-point / paused window for re-verification and commit.
   Prefers the safe guest pause barrier (#2156) when linked (preserving any pre-existing user pause so a user-paused
   game is never accidentally resumed). Otherwise uses threads.c's sealed guest-freeze gate (locking memory_lock
   before runtime_guest_freeze_begin, which blocks new guest-thread entry and Mach-suspends active guest threads).
   Fails closed when neither synchronization gate is linked. While paused, callers must perform zero heap allocations,
   stdio, or host lock calls. */
static int ll_pause_begin(LLPause *p) {
    memset(p, 0, sizeof *p);
    if (ll_threads_pause_available()) {
        if (runtime_threads_is_paused()) {
            pthread_mutex_lock(&memory_lock);
            if (runtime_threads_is_paused()) {
                p->mode = LL_PAUSE_THREADS; p->we_paused = 0; p->mem_locked = 1;
                return 1;
            }
            pthread_mutex_unlock(&memory_lock);
        }
        if (runtime_threads_pause(LL_PAUSE_TIMEOUT_NS) != 0) return 0;
        pthread_mutex_lock(&memory_lock);
        p->mode = LL_PAUSE_THREADS; p->we_paused = 1; p->mem_locked = 1;
        return 1;
    }
    if (ll_freeze_available()) {
        pthread_mutex_lock(&memory_lock);
        int n = runtime_guest_freeze_begin(p->ports, LL_MAX_THREADS);
        if (n < 0) {
            pthread_mutex_unlock(&memory_lock);
            memset(p, 0, sizeof *p);
            return 0;
        }
        p->mode = LL_PAUSE_FREEZE; p->mem_locked = 1; p->nports = n;
        return 1;
    }
    return 0;
}
static void ll_pause_end(LLPause *p) {
    if (p->mode == LL_PAUSE_THREADS) {
        if (p->mem_locked) pthread_mutex_unlock(&memory_lock);
        if (p->we_paused) runtime_threads_resume();
    } else if (p->mode == LL_PAUSE_FREEZE) {
        runtime_guest_freeze_end(p->ports, p->nports);
        if (p->mem_locked) pthread_mutex_unlock(&memory_lock);
    }
    memset(p, 0, sizeof *p);
}
static void ll_run(uint64_t start, uint64_t end) {
    enum { WINDOW = 1 << 20 }; static uint8_t buf[WINDOW + 64];
    for (uint64_t a = start; a < end && ll_n < ll_max; a += WINDOW) {
        uint64_t len = end - a; if (len > WINDOW + ll_len - 1) len = WINDOW + ll_len - 1;
        if (len < ll_len || !scan_read(a, buf, len)) continue;
        for (const uint8_t *p = buf, *stop = buf + len - ll_len + 1; p < stop && ll_n < ll_max; p++) {
            if (!(p = memchr(p, ll_pat[0], (size_t)(stop - p)))) break;
            if (!memcmp(p, ll_pat, ll_len)) ll_out[ll_n++] = a + (uint64_t)(p - buf);
        }
    }
}
static void ll_range(uint64_t start, uint64_t end) {   /* the touched pages, as mem_scan.h find_range */
    uint64_t pg = vm_page_size, a = start & ~(pg - 1), run = 0; int in = 0; static char vec[4096];
    while (a < end) {
        uint64_t span = end - a; if (span > sizeof vec * pg) span = sizeof vec * pg;
        if (mincore((void *)(uintptr_t)a, span, vec)) { if (in) { ll_run(run, a); in = 0; } a += span; continue; }
        for (uint64_t k = 0; k * pg < span; k++) {
            uint64_t p = a + k * pg, lo = p < start ? start : p;
            if (vec[k] & (MINCORE_INCORE | MINCORE_PAGED_OUT)) { if (!in) { run = lo; in = 1; } }
            else if (in) { ll_run(run, p); in = 0; }
        }
        a += span;
    }
    if (in) ll_run(run, end);
}
static int ll_find(const void *pat, size_t len, uint64_t *out, int max) {
    ll_pat = pat; ll_len = len; ll_out = out; ll_max = max; ll_n = 0; scan_ranges(ll_range); return ll_n;
}
static int ll_hex(const char *s, uint8_t *to, int n) { for (int i = 0; i < n; i++) { unsigned b; if (sscanf(s + 2 * i, "%2x", &b) != 1) return 0; to[i] = (uint8_t)b; } return 1; }
static int ll_load(const char *path) {
    if (ll) return 1;
    FILE *f = fopen(path, "r"); if (!f) return 0;
    ll = calloc(1, sizeof *ll); char *line = malloc(LL_LINE); int ok = ll && line, head = 0;
    while (ok && fgets(line, LL_LINE, f)) {
        char *v[LL_NAMES + 8]; int n = 0; line[strcspn(line, "\n")] = 0;
        for (char *s = line, *t; n < LL_NAMES + 8 && (t = strsep(&s, "\t"));) v[n++] = t;
        if (*v[0] == 'S' && n == 2) head = ll_hex(v[1], ll->head, 64);
        else if (*v[0] == 'A' && n == 4 && ll->nw < 1024) { LWord *w = &ll->w[ll->nw++]; w->at = (uint32_t)strtoul(v[1], NULL, 10); ok = !(w->at & 3) && ll_hex(v[2], w->own, 4) && ll_hex(v[3], w->tall, 4); }
        else if (*v[0] == 'L' && n >= 5 && n - 4 <= LL_NAMES && ll->nl < 160) {
            LLayout *l = &ll->l[ll->nl++]; strlcpy(l->name, v[1], sizeof l->name); l->y = strtof(v[2], NULL); l->sy = strtof(v[3], NULL);
            for (int i = 4; i < n; i++) strlcpy(l->names[l->n++], v[i], 25);
        } else if (*v[0] == 'E' && n >= 6 && n - 6 <= 64 && ll->ne < 96) {
            LEdit *e = &ll->e[ll->ne++]; strlcpy(e->layout, v[1], sizeof e->layout); strlcpy(e->pane, v[2], 25); strlcpy(e->field, v[3], 3); e->own = strtof(v[4], NULL); e->tall = strtof(v[5], NULL);
            for (int i = 6; i < n; i++) strlcpy(e->beside[e->n++], v[i], 25);
        } else ok = 0;
    }
    fclose(f); free(line);
    if (!ok || !head || !ll->nw || !ll->nl) { free(ll); ll = NULL; fprintf(stderr, "[layouts] %s: not understood\n", path); return 0; }
    return 1;
}
/* The panes under the root, parents first. 0: a list that does not close, so no pane tree (or one being changed). */
static int ll_tree(uint64_t root, LPane *p) {
    int n = 0; p[n++] = (LPane){root, 0, "RootPane"};
    for (int i = 0; i < n; i++) {
        const uint64_t head = p[i].at + 0x20; uint64_t next; if (!scan_read(head, &next, 8)) return 0;
        while (next != head) {
            uint8_t o[0xd0]; if (next < 8 || (next & 7) || n == LL_PANES || !scan_read(next - 8, o, sizeof o)) return 0;
            uint64_t parent; memcpy(&parent, o + 0x18, 8); if (parent != p[i].at) return 0;
            p[n] = (LPane){next - 8, parent, ""}; memcpy(p[n].name, o + 0xb0, 24); n++;
            memcpy(&next, o + 8, 8);
        }
    }
    return n;
}
static int ll_has(const LPane *p, int n, const char *name, uint64_t parent) {
    for (int i = 0; i < n; i++) if ((!parent || p[i].parent == parent) && !strcmp(p[i].name, name)) return 1;
    return 0;
}
/* The same pane but for its number: the game copies some (Pa_EnemyNotice_00 .. _15). */
static int ll_same(const char *a, const char *b) {
    size_t n = strlen(a), m = strlen(b); if (n != m || n < 4) return !strcmp(a, b);
    return !strncmp(a, b, n - 2) && (a[n - 3] == '_' || !strcmp(a, b));
}
/* The layout whose names the tree has: at least 7 in 10 of them (the game leaves out what a language does not use), the
   root's own children all among them; the most, then the longer list, then the first listed. */
static const LLayout *ll_which(const LPane *p, int n) {
    const LLayout *best = NULL; double top = 0;
    for (int i = 0; i < ll->nl; i++) {
        const LLayout *l = &ll->l[i]; int hit = 0; if (l->n < 2) continue;
        for (int k = 0; k < l->n; k++) for (int j = 0; j < n; j++) if (ll_same(p[j].name, l->names[k])) { hit++; break; }
        int stray = 0; for (int k = 1; k < n && !stray; k++) if (p[k].parent == p[0].at) { stray = 1; for (int j = 0; j < l->n && stray; j++) stray = !ll_same(l->names[j], p[k].name); }
        double s = (double)hit / l->n; if (stray || s < 0.7) continue;
        s += l->n / 1000.0; if (s > top + 1e-9) { top = s; best = l; }
    }
    return best;
}
static uint32_t ll_field_off(const char *field) { return !strcmp(field, "sy") ? 0x4cu : *field == 'h' ? 0x54u : 0x34u; }
/* Verify a pane inside the paused window and record the pending write without mutating guest memory.
   Returns 1 if planned, 0 if skipped (animation position), -1 if verification failed or write plan overflowed. */
static int ll_plan_change(const LPane *q, const char *field, float from, float to, LWrite *writes, int *nwrites) {
    const uint64_t pane = q->at; uint8_t o[0xd0]; uint64_t parent;
    if (!scan_read(pane, o, sizeof o)) return -1;
    memcpy(&parent, o + 0x18, 8);
    if (parent != q->parent || strncmp((const char *)o + 0xb0, q->name, 24)) return -1;
    const int scale = !strcmp(field, "sy");
    if (scale && (!isfinite(from) || fabsf(from) < 1e-6f)) return -1;
    const uint32_t off = ll_field_off(field);
    float v; memcpy(&v, o + off, 4);
    if (!isfinite(v)) return -1;
    if (*field == 'Y' && fabsf(v - from) > 0.5f) return 0;   /* only where the animation left it (live_layouts.py) */
    const float nv = scale ? v * to / from : v + (to - from);
    if (!isfinite(nv) || *nwrites >= LL_MAX_WRITES) return -1;
    writes[(*nwrites)++] = (LWrite){ pane + off, pane + 0x58, v, nv, o[0x58], (uint8_t)(o[0x58] | 0x10) };
    return 1;
}
/* The layouts of shape (UI_LAYOUT_TALL or 16:9) in the running game; path: live.tsv. 1: they are in force. Takes about a
   second: not for the main thread. */
int runtime_layouts_live(double shape, const char *path) {
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
    static LPane p[LL_PANES];
    static uint64_t roots[LL_ROOTS];
    static LWrite writes[LL_MAX_WRITES];
    static struct { uint64_t root; int np; char first[25]; } unknown_log[LL_UNKNOWN_LOG];
    pthread_mutex_lock(&one); int done = 0; const double was = runtime_layout_aspect(), t0 = scan_now();
    const int tall = fabs(shape - UI_LAYOUT_TALL) < 0.01, now = fabs(was - UI_LAYOUT_TALL) < 0.01;
    if (tall == now) { done = 1; goto out; }
    if (!ll_pause_available()) { fprintf(stderr, "[layouts] safe guest pause barrier unavailable: not changed\n"); goto out; }
    if (!ll_load(path)) goto out;

    /* Phase 1: off-thread scanning with zero guest writes. */
    uint64_t at[4]; int n = ll_find(ll->head, 64, at, 4);
    if (n != 1) { fprintf(stderr, "[layouts] the layout archive is in memory %d times: not changed\n", n); goto out; }
    const uint64_t archive = at[0];
    for (int i = 0; i < ll->nw; i++) {
        uint8_t v[4];
        if (!scan_read(archive + ll->w[i].at, v, 4) || memcmp(v, now ? ll->w[i].tall : ll->w[i].own, 4)) {
            fprintf(stderr, "[layouts] archive +%#x is not as made: not changed\n", ll->w[i].at);
            goto out;
        }
    }
    const int nr = ll_find("RootPane", 9, roots, LL_ROOTS);

    /* Phase 2: brief paused guest window — re-verify archive and all panes, then commit via mach_vm_write. */
    LLPause pause;
    if (!ll_pause_begin(&pause)) {
        fprintf(stderr, "[layouts] could not pause guest threads: not changed\n");
        goto out;
    }
    int fail = LL_FAIL_NONE, committed = 0, screens = 0, unknown = 0, nunknown_log = 0, nwrites = 0;
    uint32_t fail_off = 0;
    uint8_t head_now[64];
    if (!scan_read(archive, head_now, 64) || memcmp(head_now, ll->head, 64)) {
        fail = LL_FAIL_ARCHIVE_HEAD;
        goto resume;
    }
    for (int i = 0; i < ll->nw; i++) {
        uint8_t v[4];
        if (!scan_read(archive + ll->w[i].at, v, 4) || memcmp(v, now ? ll->w[i].tall : ll->w[i].own, 4)) {
            fail = LL_FAIL_ARCHIVE_WORD; fail_off = ll->w[i].at;
            goto resume;
        }
    }
    for (int i = 0; i < nr; i++) {
        if (roots[i] < 0xb0) continue;
        const uint64_t root = roots[i] - 0xb0; uint64_t head[4]; char rname[9];
        if ((root & 7) || !scan_read(root, head, 32) || !head[0] || head[3] ||
            !scan_read(roots[i], rname, 9) || memcmp(rname, "RootPane", 9)) continue;   /* a vtable, no parent, still RootPane */
        const int np = ll_tree(root, p); if (!np) continue;
        const LLayout *l = ll_which(p, np);
        if (!l) {
            unknown++;
            if (nunknown_log < LL_UNKNOWN_LOG) {
                unknown_log[nunknown_log].root = root; unknown_log[nunknown_log].np = np;
                strlcpy(unknown_log[nunknown_log].first, np > 1 ? p[1].name : "-", sizeof unknown_log[nunknown_log].first);
                nunknown_log++;
            }
        }
        const float sy = l ? l->sy : 0.9f, y = l ? l->y : 0; screens++;
        if (sy != 1 && ll_plan_change(&p[0], "sy", now ? sy : 1, now ? 1 : sy, writes, &nwrites) < 0) { fail = LL_FAIL_PANE_VERIFY; goto resume; }
        if (y != 0 && ll_plan_change(&p[0], "y", now ? y : 0, now ? 0 : y, writes, &nwrites) < 0) { fail = LL_FAIL_PANE_VERIFY; goto resume; }
        struct { uint64_t pane; uint32_t off; } did[256]; int ndid = 0;   /* a pane two lines name (two parts with the same panes) changes once */
        for (int k = 0; k < ll->ne; k++) {
            const LEdit *e = &ll->e[k]; const int part = *e->layout == '*';
            if (!part && (!l || strcmp(e->layout, l->name))) continue;
            if (part && l) { int own = 0; for (int b = 0; b < l->n && !own; b++) own = !strcmp(l->names[b], e->pane); if (own) continue; }   /* the screen's own pane of that name */
            const uint32_t foff = ll_field_off(e->field);
            for (int j = 1; j < np; j++) {
                if (strcmp(p[j].name, e->pane) || (part && p[j].parent == root)) continue;
                int fits = 1; for (int b = 0; b < e->n && fits; b++) fits = ll_has(p, np, e->beside[b], p[j].parent);
                for (int b = 0; b < ndid && fits; b++) fits = did[b].pane != p[j].at || did[b].off != foff;
                if (!fits) continue;
                if (ndid < 256) { did[ndid].pane = p[j].at; did[ndid++].off = foff; }
                if (ll_plan_change(&p[j], e->field, now ? e->tall : e->own, now ? e->own : e->tall, writes, &nwrites) < 0) {
                    fail = LL_FAIL_PANE_VERIFY; goto resume;
                }
                if (!part) break;   /* the file's first pane of that name, as tall_layout.py takes it */
            }
        }
    }
    int aw = 0;
    for (; aw < ll->nw; aw++) {
        if (!ll_write(archive + ll->w[aw].at, tall ? ll->w[aw].tall : ll->w[aw].own, 4)) break;
    }
    if (aw < ll->nw) {
        for (int r = aw - 1; r >= 0; r--) (void)ll_write(archive + ll->w[r].at, now ? ll->w[r].tall : ll->w[r].own, 4);
        fail = LL_FAIL_ARCHIVE_WRITE;
        goto resume;
    }
    int pw = 0;
    for (; pw < nwrites; pw++) {
        if (!ll_write(writes[pw].field_at, &writes[pw].new_val, 4) ||
            !ll_write(writes[pw].flags_at, &writes[pw].new_flags, 1)) break;
    }
    if (pw < nwrites) {
        for (int r = pw; r >= 0; r--) {
            (void)ll_write(writes[r].field_at, &writes[r].old_val, 4);
            if (r < pw) (void)ll_write(writes[r].flags_at, &writes[r].old_flags, 1);
        }
        for (int r = ll->nw - 1; r >= 0; r--) (void)ll_write(archive + ll->w[r].at, now ? ll->w[r].tall : ll->w[r].own, 4);
        fail = LL_FAIL_PANE_WRITE;
        goto resume;
    }
    committed = 1;
resume:
    ll_pause_end(&pause);

    /* Phase 3: update active shape and log outside the paused window. */
    if (!committed) {
        if (fail == LL_FAIL_ARCHIVE_HEAD) fprintf(stderr, "[layouts] archive header changed before commit: not changed\n");
        else if (fail == LL_FAIL_ARCHIVE_WORD) fprintf(stderr, "[layouts] archive +%#x changed before commit: not changed\n", fail_off);
        else if (fail == LL_FAIL_PANE_VERIFY) fprintf(stderr, "[layouts] pane verification failed before commit: not changed\n");
        else if (fail == LL_FAIL_ARCHIVE_WRITE) fprintf(stderr, "[layouts] archive write failed: rolled back\n");
        else if (fail == LL_FAIL_PANE_WRITE) fprintf(stderr, "[layouts] pane write failed: rolled back\n");
        goto out;
    }
    for (int i = 0; i < nunknown_log; i++)
        fprintf(stderr, "[layouts] root %#llx (%d panes, %s ...): no layout listed, scaled\n",
                (unsigned long long)unknown_log[i].root, unknown_log[i].np, unknown_log[i].first);
    pthread_mutex_lock(&ll_lock); ll_shape = tall ? UI_LAYOUT_TALL : 16.0 / 9.0; pthread_mutex_unlock(&ll_lock); done = 1;
    fprintf(stderr, "[layouts] %s in the running game: %d words, %d screens (%d unknown), %d values, %.2f s\n", tall ? "16:10" : "16:9", ll->nw, screens, unknown, nwrites, scan_now() - t0);
out:
    pthread_mutex_unlock(&one); return done;
}
#else
double runtime_layout_aspect(void) { return 16.0 / 9.0; }
#endif
