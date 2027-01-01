/* Did an enemy just take a hit on his shield? For the rumble of Link's hits (feedback_game.h): the game slows Link the same for
   a shield as for a body, but the enemy then plays GuardShock (held), GuardJust or GuardBreak (knocked away) instead of
   SmallDamage / SmashDamage, 10 to 20 ms after (recorded in fights 2026-12-17). Version 1.4.3 and Nintendo Switch 2 Edition
   (GAME_TOTK2), reads only, on macOS and iOS.
   Every actor has one class (vtable main+0x3633078; NS2: main+0x3776860) and they all sit in one part of guest memory (about
   150 MB), so a search of that part finds the enemies: on its own thread, as an attack begins, at most every 2 s. The first
   one looks at the whole guest memory to learn the part. An enemy's animation player has fewer of the .asb's values than
   Link's, so what follows them sits earlier: the actor's own name is there too (Link's +0xa48), and frame and command stand as
   far after it as his (+0x164, +0x168). Included at the end of services.c, after mem_scan.h. */
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
#include "link_moves.h"
#include <dispatch/dispatch.h>
#if TARGET_OS_IPHONE && !defined(FOES_HAVE_SCAN_HELPERS)
/* mem_scan.h is macOS-only; provide the read-only guest memory scan helpers for iOS (services.c). */
static double scan_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static int scan_read(uint64_t at, void *to, uint64_t len) {
    vm_size_t got = 0;
    return vm_read_overwrite(mach_task_self(), (vm_address_t)at, (vm_size_t)len, (vm_address_t)(uintptr_t)to, &got) == KERN_SUCCESS && got == len;
}
#endif
#if (TARGET_OS_IPHONE && !defined(FOES_HAVE_SCAN_HELPERS)) || defined(FOES_TEST_LOCKED_SCAN_RANGES)
typedef struct { uint64_t start, end; } FoesScanRange;
static void scan_ranges(void (*each)(uint64_t start, uint64_t end)) {
    uint8_t *hp = heap;
    size_t hs = __atomic_load_n(&heap_size, __ATOMIC_ACQUIRE);
    if (hp && hs) each((uintptr_t)hp, (uintptr_t)hp + hs);
    if (!alias_space) return;
    const uint64_t base = ALIAS_START;
    uint64_t n = ALIAS_SIZE / 4096;
    if (n > sizeof alias_pages) n = sizeof alias_pages;
    FoesScanRange batch[128];
    uint64_t cursor = 0;
    while (cursor < n) {
        unsigned count = 0;
        pthread_mutex_lock(&memory_lock);
        while (cursor < n && count < sizeof batch / sizeof batch[0]) {
            if (!alias_pages[cursor]) { cursor++; continue; }
            uint64_t j = cursor + 1;
            while (j < n && alias_pages[j]) j++;
            batch[count++] = (FoesScanRange){base + cursor * 4096, base + j * 4096};
            cursor = j;
        }
        pthread_mutex_unlock(&memory_lock);
        for (unsigned k = 0; k < count; k++) each(batch[k].start, batch[k].end);
    }
}
#endif
#if defined(GAME_TOTK2)
enum { FOE_ACTOR_CLASS = 0x3776860, FOE_ACTOR_NAME = TOTK2_ACTOR_NAME, FOE_ACTOR_POS = 0x2b4 };
#else
enum { FOE_ACTOR_CLASS = 0x3633078, FOE_ACTOR_NAME = GAME_ACTOR_NAME, FOE_ACTOR_POS = GAME_ACTOR_POS };
#endif
enum { FOES_MAX = 48, FOE_FRAME = 0x164, FOE_COMMAND = 0x168, FOE_PART_MARGIN = 16 << 20 };
typedef struct { uint64_t actor, name_at; } Foe;   /* name_at: where in his animation player his own name stands */
static pthread_mutex_t foes_lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct { uint64_t actor; int kind; } FoeShield;   /* kind: SHIELD_WOOD, SHIELD_METAL */
static Foe foes[FOES_MAX]; static FoeShield foe_shields[FOES_MAX]; static unsigned foes_count, foe_shields_count; static uint64_t foes_link, foes_own;   /* foes_lock; foes_own: the shield Link carries */
static dispatch_semaphore_t foes_wanted;
static uint64_t foes_class, foes_at[4096]; static unsigned foes_found;   /* the search thread only, as what follows */
static uint64_t foes_lo, foes_hi;
static int foe_read(uint64_t a, void *out, size_t n) { return scan_read(a, out, n); }
static void foes_run(uint64_t start, uint64_t end) {
#if TARGET_OS_IPHONE
    static uint64_t buf[(64 << 10) / 8];
#else
    static uint64_t buf[(1 << 20) / 8];
#endif
    for (uint64_t a = start; a + 8 <= end; a += sizeof buf) {
        uint64_t n = end - a < sizeof buf ? end - a : sizeof buf; if (!scan_read(a, buf, n)) continue;
        for (uint64_t i = 0; i < n / 8; i++) if (buf[i] == foes_class && foes_found < 4096) foes_at[foes_found++] = a + i * 8;
    }
}
static void foes_range(uint64_t start, uint64_t end) {   /* only pages that have been touched, as scan_snap_range */
    if (start >= end) return;
    uint64_t pg = vm_page_size, a = start & ~(pg - 1), run = 0; int in = 0; static char vec[4096];
    while (a < end) {
        uint64_t span = end - a; if (span > sizeof vec * pg) span = sizeof vec * pg;
        int bad = mincore((void *)(uintptr_t)a, span, vec);
        for (uint64_t k = 0; k * pg < span; k++) {
            int on = !bad && (vec[k] & (MINCORE_INCORE | MINCORE_PAGED_OUT));
            if (on && !in) run = a + k * pg;
            if (!on && in) {
                uint64_t rlo = run < start ? start : run;
                uint64_t rhi = a + k * pg; if (rhi > end) rhi = end;
                if (rhi > rlo) foes_run(rlo, rhi);
            }
            in = on;
        }
        a += span;
    }
    if (in) {
        uint64_t rlo = run < start ? start : run;
        if (end > rlo) foes_run(rlo, end);
    }
}
static int foe_text(uint64_t pointer, char out[MOVE_NAME]) {
    out[0] = 0; if (pointer < 0x100000000ull || !scan_read(pointer, out, MOVE_NAME)) return 0;
    out[MOVE_NAME - 1] = 0; return out[0] != 0;
}
static uint64_t foe_name_at(uint64_t base, uint64_t actor, const char *name) {
    uint64_t player = link_move_player(base, actor, foe_read), words[0x1400 / 8]; char text[MOVE_NAME];
    if (!player || !scan_read(player, words, sizeof words)) return 0;
    for (unsigned o = 0x100 / 8; o + FOE_COMMAND / 8 < sizeof words / 8; o++) if (foe_text(words[o], text) && !strcmp(text, name)) return o * 8;
    return 0;
}
static int foes_search(uint64_t base) {   /* 1: Link is among them */
    static Foe list[FOES_MAX]; static FoeShield shields[FOES_MAX]; unsigned n = 0, ns = 0; int kind; uint64_t link = 0, lo = UINT64_MAX, hi = 0;
    foes_class = base + FOE_ACTOR_CLASS; foes_found = 0;
    if (foes_hi) foes_range(foes_lo, foes_hi); else scan_ranges(foes_range);
    for (unsigned i = 0; i < foes_found; i++) {
        uint64_t name; char text[MOVE_NAME], place;
        if (!bow_read_u64(foe_read, foes_at[i] + FOE_ACTOR_NAME, &name) || !foe_text(name, text) || !scan_read(foes_at[i] + FOE_ACTOR_POS, &place, 1)) continue;
        if (foes_at[i] < lo) lo = foes_at[i];
        if (foes_at[i] > hi) hi = foes_at[i];
        if (!strcmp(text, "Player")) link = foes_at[i];
        else if ((kind = link_shield_kind(text))) { if (ns < FOES_MAX) shields[ns++] = (FoeShield){foes_at[i], kind}; }
        else if (!strncmp(text, "Enemy_", 6) && n < FOES_MAX) { uint64_t at = foe_name_at(base, foes_at[i], text); if (at) list[n++] = (Foe){foes_at[i], at}; }
    }
    uint64_t own = 0; float me[3], at[3], best = 1.6f; int alone = link && scan_read(link + FOE_ACTOR_POS, me, sizeof me);
    for (unsigned i = 0; alone && i < n; i++) if (scan_read(list[i].actor + FOE_ACTOR_POS, at, sizeof at) && link_apart(at, me) < 6) alone = 0;
    for (unsigned i = 0; alone && i < ns; i++) if (scan_read(shields[i].actor + FOE_ACTOR_POS, at, sizeof at) && link_apart(at, me) < best) { best = link_apart(at, me); own = shields[i].actor; }
    uint64_t hs = __atomic_load_n(&heap_size, __ATOMIC_ACQUIRE);
    uint64_t first = (uintptr_t)heap, last = first + hs;
    if (alias_space && lo >= ALIAS_START && hi < ALIAS_START + ALIAS_SIZE) { first = ALIAS_START; last = first + ALIAS_SIZE; }
    if (!link || lo < first || hi >= last) foes_lo = foes_hi = 0;   /* another part since: the whole memory next time */
    else { foes_lo = lo > first + FOE_PART_MARGIN ? lo - FOE_PART_MARGIN : first; foes_hi = hi + FOE_PART_MARGIN < last ? hi + FOE_PART_MARGIN : last; }
    pthread_mutex_lock(&foes_lock); memcpy(foes, list, sizeof foes); foes_count = n; memcpy(foe_shields, shields, sizeof foe_shields); foe_shields_count = ns; foes_link = link; if (alone) foes_own = own; pthread_mutex_unlock(&foes_lock);
    return link != 0;
}
static void *foes_thread(void *arg) {
    (void)arg; pthread_setname_np("foes"); double last = -100;
    for (;;) {
        dispatch_semaphore_wait(foes_wanted, DISPATCH_TIME_FOREVER);
        double t = scan_now(); if (t - last < 2) continue;
        uint64_t base = (uintptr_t)runtime_module_base("main"); if (!base) continue;
        int whole = !foes_hi, found = foes_search(base); last = scan_now();
        if (getenv("TOTK_MOVES_LOG")) fprintf(stderr, "[moves] %u enemies (%s, %.0f ms)%s\n", foes_count, whole ? "whole heap" : "actors' part", (last - t) * 1000, found ? "" : "; no Link");
        if (whole && found && foes_hi) last = -100;
    }
    return NULL;
}
void runtime_foes_look(void) {   /* an attack begins */
    static dispatch_once_t once;
    dispatch_once(&once, ^{ foes_wanted = dispatch_semaphore_create(0); pthread_t t; if (!pthread_create(&t, NULL, foes_thread, NULL)) pthread_detach(t); });
    dispatch_semaphore_signal(foes_wanted);
}
int runtime_foe_shield_hit(void) {   /* SHIELD_WOOD or SHIELD_METAL: one within 7 m began to take a hit on his shield in the last tenth of a second; else 0 */
    Foe near[FOES_MAX]; FoeShield shields[FOES_MAX]; LinkShield placed[FOES_MAX]; uint64_t link, own, base = (uintptr_t)runtime_module_base("main"); float me[3], at[3], frame; char move[MOVE_NAME];
    pthread_mutex_lock(&foes_lock); unsigned n = foes_count, ns = foe_shields_count; link = foes_link; own = foes_own; memcpy(near, foes, sizeof near); memcpy(shields, foe_shields, sizeof shields); pthread_mutex_unlock(&foes_lock);
    if (!base || !link || !scan_read(link + FOE_ACTOR_POS, me, sizeof me)) return SHIELD_NONE;
    for (unsigned i = 0; i < n; i++) {
        uint64_t player, text;
        if (!scan_read(near[i].actor + FOE_ACTOR_POS, at, sizeof at) || !(link_apart(at, me) < 7)) continue;
        if (!(player = link_move_player(base, near[i].actor, foe_read)) || !scan_read(player + near[i].name_at + FOE_FRAME, &frame, 4) || !(frame < 3) ||
            !bow_read_u64(foe_read, player + near[i].name_at + FOE_COMMAND, &text) || !foe_text(text, move)) continue;
        if (!strcmp(move, "GuardShock") || !strcmp(move, "GuardBreak") || !strcmp(move, "GuardJust")) {
            unsigned m = 0;
            for (unsigned k = 0; k < ns; k++) if (scan_read(shields[k].actor + FOE_ACTOR_POS, placed[m].at, 12)) { placed[m].actor = shields[k].actor; placed[m++].kind = shields[k].kind; }
            return link_shield_taken(placed, m, at, me, own);
        }
    }
    return SHIELD_NONE;
}
#endif
