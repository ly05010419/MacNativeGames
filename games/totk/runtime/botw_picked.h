/* Breath of the Wild 1.9.0 (GAME_BOTW190) and Nintendo Switch 2 Edition 1.9.0 (GAME_BOTW2): the object in the middle of the
   picture must still be there (TOTK_PICKED=0: as shipped, =log: counts; Mac only). While a rune is aimed the game draws the
   owner of every model into a 1x1 image, as a 64-bit pointer (owner = actor + 0x1b0, and *owner = actor), reads the pixel
   back two frames later and copies it every frame into a record (1.9.0 [main+0x1d690b0], NS2 [main+0x1e8d678] -> .bss
   main+0x1ef5968 -> +0x250 valid, +0x258 the owner; written at 1.9.0 main+0x1264e50, NS2 main+0xf3c7a4). The same object
   keeps two actors taken from the record (+0x408, +0x410; 1.9.0 main+0xb33090, NS2 main+0x7c0440). Actors are destroyed on
   another thread at any time, and nothing told the record: the check the game makes before it uses the owner (1.9.0
   main+0xea65e8, NS2 main+0xb5e98c, compared with 2) only ever answers 0 or 1. So the player's update followed an actor that
   was gone (7 crash reports to 2026-12-31, at 1.9.0 main+0x120ccd0: the actor's +0x570 is 0, which only its destructor does).

   Now the actor's destructor (1.9.0 main+0x152043c, NS2 main+0x13cfa50 right after pacibsp at +0x13cfa4c, which every actor
   class ends in) takes the actor out of the record and out of the two kept fields, and lists it; a result that names a listed
   actor, one the GPU still had on its way, is stored as "nothing there", which the game handles. The constructor (1.9.0
   main+0x151ec34, NS2 main+0x13ce22c right after pacibsp at +0x13ce228) takes the address off the list again.
   The order makes the two threads safe against each other: the destructor lists first and clears after, the store looks at
   the list, writes, and looks again, so whichever comes second takes the pointer out.

   1.9.0's main has 28 free bytes left after its code and 44 after the rewriter's; NS2 keeps five 16-byte jump pads at the
   very end of its 1,872-byte patch-area tail (end - 80..end, 1792..1872): dtor, ctor, the record store, and the two kept
   actor stores (+0x410 at main+0x7c0588 and +0x408 at main+0x7c05cc) so a thread that already loaded the actor before
   picked_destroyed() ran cannot leave a destroyed actor written back into +0x410/+0x408 (and when destruction is detected
   during the +0x410 check, returns 0 in x0 so the immediately following main+0xee1ed0 returns early). Each jump
   pad only jumps (16 bytes, x16, free at both functions' starts and at the three store sites), and the entries below keep
   the registers, every argument of the constructor, call, run the word the jump replaced and go back. On NS2, hooking the
   stp after pacibsp preserves the signed x30 verbatim across the trampoline. The functions run on the game's stack in the
   middle of its code: no calls out, nothing thread-local. tests/test_botw_picked.py and tests/test_bw2_picked.py run it
   all with the game's words. */
#pragma once
#if defined(GAME_BOTW190) || (defined(GAME_BOTW2) && !TARGET_OS_IPHONE)
#include <stddef.h>
#include <pthread.h>
#include <unistd.h>
enum { PICKED_OWNER = 0x1b0, PICKED_JUMP = 4, PICKED_GONE = 1024 };
#ifdef GAME_BOTW190
enum { PICKED_DTOR = 0x152043c, PICKED_CTOR = 0x151ec34, PICKED_STORE = 0x1264e50, PICKED_HOLDER = 0x1d690b0 };
#define PICKED_CTOR_PROLOGUE "stp x29, x30, [sp, #-0x60]!\n"
#endif
#ifdef GAME_BOTW2
enum { PICKED_DTOR = 0x13cfa50, PICKED_CTOR = 0x13ce22c, PICKED_STORE = 0xf3c7a4, PICKED_HOLDER = 0x1e8d678,
       PICKED_KEPT1 = 0x7c0588, PICKED_KEPT2 = 0x7c05cc };
#define PICKED_CTOR_PROLOGUE "stp x29, x30, [sp, #-0x50]!\n"
#endif
#define PICKED_LEAF __attribute__((noinline, no_stack_protector))
typedef _Atomic uint64_t PickedSlot;
static PickedSlot g_picked_gone[PICKED_GONE];   /* owners whose actor is destroyed; 0: free */
static _Atomic uint32_t g_picked_next;
static _Atomic uint64_t g_picked_destroyed, g_picked_cleared, g_picked_dropped, g_picked_stored;
static uint8_t *const *g_picked_holder;   /* the GOT word of the object that has the record */

PICKED_LEAF static void picked_forget(uint64_t at, uint64_t value) {   /* 0 there, if it still is the value */
    uint64_t was = value;
    if (atomic_compare_exchange_strong((PickedSlot *)(uintptr_t)at, &was, 0)) atomic_fetch_add_explicit(&g_picked_cleared, 1, memory_order_relaxed);
}
PICKED_LEAF static void picked_destroyed(uint64_t actor) {
    atomic_store(&g_picked_gone[atomic_fetch_add(&g_picked_next, 1) % PICKED_GONE], actor + PICKED_OWNER);
    atomic_fetch_add_explicit(&g_picked_destroyed, 1, memory_order_relaxed);
    /* the GOT word points at the variable that holds the object; both are 0 before the game has made it */
    const uint8_t *const *variable = (const uint8_t *const *)(const void *)*g_picked_holder;
    const uint64_t object = variable ? (uint64_t)(uintptr_t)*variable : 0;
    if (!object) return;
    picked_forget(object + 0x258, actor + PICKED_OWNER);
    picked_forget(object + 0x408, actor);
    picked_forget(object + 0x410, actor);
}
PICKED_LEAF static void picked_created(uint64_t actor) {
    for (unsigned i = 0; i < PICKED_GONE; i++) {
        uint64_t was = actor + PICKED_OWNER;
        if (atomic_load_explicit(&g_picked_gone[i], memory_order_relaxed) == was) atomic_compare_exchange_strong(&g_picked_gone[i], &was, 0);
    }
}
PICKED_LEAF static int picked_is_gone(uint64_t owner) {
    for (unsigned i = 0; i < PICKED_GONE; i++) if (atomic_load(&g_picked_gone[i]) == owner) return 1;
    return 0;
}
PICKED_LEAF static void picked_store(uint64_t owner, PickedSlot *record) {
    if (owner && picked_is_gone(owner)) { owner = 0; atomic_fetch_add_explicit(&g_picked_dropped, 1, memory_order_relaxed); }
    if (owner) atomic_fetch_add_explicit(&g_picked_stored, 1, memory_order_relaxed);
    atomic_store(record, owner);
    if (owner && picked_is_gone(owner)) picked_forget((uint64_t)(uintptr_t)record, owner);   /* destroyed just now */
}
#ifdef GAME_BOTW2
/* Same double-checked store protocol for the two cached actor fields (+0x410, +0x408), closing the window where the
   keeper thread loaded actor from +0x258 just before picked_destroyed() CAS-cleared +0x408/+0x410. Returns 0 when
   destruction is detected during this check (otherwise actor), so the immediately following main+0xee1ed0(x0, w1) sees
   NULL instead of reading [actor + 0x570] for actors already detected as destroyed. */
PICKED_LEAF static uint64_t picked_store_actor(uint64_t actor, PickedSlot *slot) {
    const uint64_t owner = actor ? actor + PICKED_OWNER : 0;
    if (owner && picked_is_gone(owner)) { actor = 0; atomic_fetch_add_explicit(&g_picked_dropped, 1, memory_order_relaxed); }
    atomic_store(slot, actor);
    if (actor && picked_is_gone(owner)) { picked_forget((uint64_t)(uintptr_t)slot, actor); actor = 0; }
    return actor;
}
#endif
/* What the entries call, and where each goes back to. */
typedef struct {
    void (*destroyed)(uint64_t);
    void (*created)(uint64_t);
    void (*store)(uint64_t, PickedSlot *);
    uint64_t dtor, ctor, record;
#ifdef GAME_BOTW2
    uint64_t (*store_actor)(uint64_t, PickedSlot *);
    uint64_t kept1, kept2;
#endif
} PickedTable;
PickedTable g_picked_table;   /* non-static: referenced by _g_picked_table@PAGE in naked asm below */
_Static_assert(offsetof(PickedTable, destroyed) == 0 && offsetof(PickedTable, created) == 8 &&
               offsetof(PickedTable, store) == 16 && offsetof(PickedTable, dtor) == 24 &&
               offsetof(PickedTable, ctor) == 32 && offsetof(PickedTable, record) == 40, "g_picked_table layout");
#ifdef GAME_BOTW2
_Static_assert(offsetof(PickedTable, store_actor) == 48 && offsetof(PickedTable, kept1) == 56 &&
               offsetof(PickedTable, kept2) == 64, "g_picked_table bw2 layout");
#endif
#define PICKED_LOAD(reg, at) "adrp " reg ", _g_picked_table@PAGE\n add " reg ", " reg ", _g_picked_table@PAGEOFF\n ldr " reg ", [" reg ", #" at "]\n"
__attribute__((naked)) static void picked_enter_dtor(void) {
    __asm__("stp x0, x30, [sp, #-16]!\n" PICKED_LOAD("x16", "0") "blr x16\n ldp x0, x30, [sp], #16\n"
            "stp x29, x30, [sp, #-0x20]!\n" PICKED_LOAD("x16", "24") "br x16\n");
}
__attribute__((naked)) static void picked_enter_ctor(void) {
    __asm__("stp x0, x1, [sp, #-80]!\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x30, [sp, #64]\n"
            "stp q0, q1, [sp, #-128]!\n stp q2, q3, [sp, #32]\n stp q4, q5, [sp, #64]\n stp q6, q7, [sp, #96]\n"
            PICKED_LOAD("x16", "8") "blr x16\n"
            "ldp q6, q7, [sp, #96]\n ldp q4, q5, [sp, #64]\n ldp q2, q3, [sp, #32]\n ldp q0, q1, [sp], #128\n"
            "ldp x8, x30, [sp, #64]\n ldp x6, x7, [sp, #48]\n ldp x4, x5, [sp, #32]\n ldp x2, x3, [sp, #16]\n ldp x0, x1, [sp], #80\n"
            PICKED_CTOR_PROLOGUE PICKED_LOAD("x16", "32") "br x16\n");
}
__attribute__((naked)) static void picked_enter_store(void) {   /* x8: the owner; x20 + 8: the record's */
    __asm__("mov x0, x8\n add x1, x20, #8\n" PICKED_LOAD("x16", "16") "blr x16\n" PICKED_LOAD("x16", "40") "br x16\n");
}
#ifdef GAME_BOTW2
/* main+0x7c0588: str x0, [x19, #0x410] before bl main+0xee1ed0(x0, w1=0xa98fb48d); preserve w1 and return kept x0. */
__attribute__((naked)) static void picked_enter_kept1(void) {
    __asm__("str x1, [sp, #-16]!\n add x1, x19, #0x410\n" PICKED_LOAD("x16", "48") "blr x16\n"
            "ldr x1, [sp], #16\n" PICKED_LOAD("x16", "56") "br x16\n");
}
/* main+0x7c05cc: str x9, [x19, #0x408] before b main+0x7c04a8 (no caller-saved registers live after). */
__attribute__((naked)) static void picked_enter_kept2(void) {
    __asm__("mov x0, x9\n add x1, x19, #0x408\n" PICKED_LOAD("x16", "48") "blr x16\n"
            PICKED_LOAD("x16", "64") "br x16\n");
}
#endif
static void *picked_report(void *unused) {   /* TOTK_PICKED=log: every 5 s; its own thread, as the entries may not print */
    (void)unused;
    for (;;) {
        sleep(5);
        fprintf(stderr, "[botw] picked objects: %llu actors destroyed, %llu taken out of the record, %llu late results dropped, %llu results stored\n",
                (unsigned long long)atomic_load(&g_picked_destroyed), (unsigned long long)atomic_load(&g_picked_cleared),
                (unsigned long long)atomic_load(&g_picked_dropped), (unsigned long long)atomic_load(&g_picked_stored));
    }
    return NULL;
}
#ifdef GAME_BOTW190
static void patch_picked(Module *m) {
    const char *e = getenv("TOTK_PICKED");
    if (ios_code()) { fprintf(stderr, "[botw] the picked object is not checked, as shipped (the Mac fix is not in the iPhone and iPad export)\n"); return; }
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] the picked object is not checked, as shipped (TOTK_PICKED=0)\n"); return; }
    static const struct { uint32_t off, original; } check[] = {
        {0x152043cu, 0xa9be7bfdu},      /* stp x29, x30, [sp, #-0x20]! */
        {0x1520440u, 0xa9014ff4u},  /* stp x20, x19, [sp, #0x10] */
        {0x152045cu, 0xaa0003f3u},   /* mov x19, x0: the actor */
        {0x152048cu, 0xf942ba61u},       /* ldr x1, [x19, #0x570]: what it lets go, and the crash then reads */
        {0x151ec34u, 0xa9ba7bfdu},      /* stp x29, x30, [sp, #-0x60]! */
        {0x151ec50u, 0xaa0003f3u},   /* mov x19, x0: the actor */
        {0x1264e48u, 0x94002a9bu}, /* bl main+0x126f8b4: the last result (so x0..x17 and x30 are free) */
        {0x1264e4cu, 0xf94003e8u}, /* ldr x8, [sp]: its owner */
        {0x1264e50u, 0xf9000688u},     /* str x8, [x20, #8] */
        {0x1264e54u, 0xbd400be0u}, /* ldr s0, [sp, #8] */
        {0xb33014u, 0xf9412c08u},        /* ldr x8, [x0, #0x258]: the record */
        {0xb331d4u, 0xf9020a60u},        /* str x0, [x19, #0x410]: the actors kept */
        {0xb33218u, 0xf9020669u},        /* str x9, [x19, #0x408] */
    };
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] picked object main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("the picked object's check requires the 1.9.0 actor code");
        }
    }
    /* one jump in the code's padding after the sound frame's veneer (+0x360, 5 words), two at the very end of the patch area */
    const uint64_t end = (m->file_size + 0x3fff) & ~0x3fffULL, code = ((m->text_end + 15) & ~15ULL) + 0x378;
    const struct { uint32_t site; uint64_t at; void (*enter)(void); } jump[] = {
        {PICKED_STORE, code, picked_enter_store}, {PICKED_DTOR, end - 32, picked_enter_dtor}, {PICKED_CTOR, end - 16, picked_enter_ctor}};
    if (end - 32 < ((m->file_size + 15) & ~15ULL) || code + 16 > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("picked object veneer layout");
    for (size_t i = 0; i < 3; i++) for (size_t k = 0; k < 4 * PICKED_JUMP; k++)
        if (m->base[jump[i].at + k]) runtime_fail("picked object veneer padding not empty");
    const uint64_t base = (uintptr_t)m->base;
    g_picked_table.destroyed = picked_destroyed; g_picked_table.created = picked_created; g_picked_table.store = picked_store;
    g_picked_table.dtor = base + PICKED_DTOR + 4; g_picked_table.ctor = base + PICKED_CTOR + 4; g_picked_table.record = base + PICKED_STORE + 4;
    g_picked_holder = (uint8_t *const *)(const void *)(m->base + PICKED_HOLDER);
    for (size_t i = 0; i < 3; i++) {
        const uint64_t to = (uintptr_t)jump[i].enter;
        const uint32_t words[PICKED_JUMP] = {0x58000050u, 0xd61f0200u, (uint32_t)to, (uint32_t)(to >> 32)};   /* ldr x16, .+8 / br x16 */
        put_words(m, jump[i].at, words, PICKED_JUMP, "picked object jump");
        put_word(m, jump[i].site, branch_to(jump[i].site, jump[i].at), "picked object");
    }
    if (e && !strcmp(e, "log")) { pthread_t t; if (!pthread_create(&t, NULL, picked_report, NULL)) pthread_detach(t); }
    fprintf(stderr, "[botw] the object a rune is aimed at is let go when it is destroyed (TOTK_PICKED=0: as shipped)\n");
}
#endif
#ifdef GAME_BOTW2
static void patch_picked(Module *m) {
    const char *e = getenv("TOTK_PICKED");
    if (getenv("TOTK_EXPORT_IOS")) { fprintf(stderr, "[botw] the picked object is not checked, as shipped (the Mac fix is not in the iPhone and iPad export)\n"); return; }
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] the picked object is not checked, as shipped (TOTK_PICKED=0)\n"); return; }
    const uint64_t end = (m->file_size + 0x3fff) & ~0x3fffULL, tail = (m->file_size + 15) & ~15ULL;
    const uint64_t at_store = end - 80, at_dtor = end - 64, at_ctor = end - 48, at_kept1 = end - 32, at_kept2 = end - 16;
    if (end < 80 || at_store < tail || at_store < m->patch_off || end + 0x4000 != m->size ||
        PICKED_HOLDER < m->data_off || PICKED_HOLDER + 8 > m->key_off)
        runtime_fail(EDITION_NAME ": picked object veneer layout");
    const EditionWord words[] = {
        {0x13cfa4cu, 0xd503237fu /* pacibsp */, 0xd503237fu},
        {0x13cfa50u, 0xa9be7bfdu /* stp x29, x30, [sp, #-0x20]! */, edition_branch(0x13cfa50u, at_dtor)},
        {0x13cfa54u, 0xa9014ff4u /* stp x20, x19, [sp, #0x10] */, 0xa9014ff4u},
        {0x13cfa70u, 0xaa0003f3u /* mov x19, x0: the actor */, 0xaa0003f3u},
        {0x13cfaa0u, 0xf942ba61u /* ldr x1, [x19, #0x570]: what it lets go, and the crash then reads */, 0xf942ba61u},
        {0x13ce228u, 0xd503237fu /* pacibsp */, 0xd503237fu},
        {0x13ce22cu, 0xa9bb7bfdu /* stp x29, x30, [sp, #-0x50]! */, edition_branch(0x13ce22cu, at_ctor)},
        {0x13ce244u, 0xaa0003f3u /* mov x19, x0: the actor */, 0xaa0003f3u},
        {0x13ce664u, 0xf900da73u /* str x19, [x19, #0x1b0]: *owner = actor */, 0xf900da73u},
        {0xf3c79cu, 0x94002b95u /* bl main+0xf475f0: the last result (so x0..x17 and x30 are free) */, 0x94002b95u},
        {0xf3c7a0u, 0xf94003e8u /* ldr x8, [sp]: its owner */, 0xf94003e8u},
        {0xf3c7a4u, 0xf9000688u /* str x8, [x20, #8] */, edition_branch(0xf3c7a4u, at_store)},
        {0xf3c7a8u, 0xbd400be0u /* ldr s0, [sp, #8] */, 0xbd400be0u},
        {0x7c03c0u, 0xf9412c08u /* ldr x8, [x0, #0x258]: the record */, 0xf9412c08u},
        {0x7c0580u, 0x529691a1u /* mov w1, #0xb48d */, 0x529691a1u},
        {0x7c0584u, 0x72b531e1u /* movk w1, #0xa98f, lsl #16 */, 0x72b531e1u},
        {0x7c0588u, 0xf9020a60u /* str x0, [x19, #0x410]: the actors kept */, edition_branch(0x7c0588u, at_kept1)},
        {0x7c058cu, 0x941c8651u /* bl main+0xee1ed0 */, 0x941c8651u},
        {0x7c05c8u, 0xf9400fa9u /* ldr x9, [x29, #0x18] */, 0xf9400fa9u},
        {0x7c05ccu, 0xf9020669u /* str x9, [x19, #0x408] */, edition_branch(0x7c05ccu, at_kept2)},
        {0x7c05d0u, 0x17ffffb6u /* b main+0x7c04a8 */, 0x17ffffb6u},
    };
    edition_check(m, words, (unsigned)(sizeof words / sizeof *words), EDITION_NAME ": picked object code differs from verified 1.9.0");
    for (size_t k = 0; k < 80; k++)
        if (m->base[at_store + k]) runtime_fail(EDITION_NAME ": picked object veneer padding not empty");
    const uint64_t base = (uintptr_t)m->base;
    g_picked_table.destroyed = picked_destroyed; g_picked_table.created = picked_created; g_picked_table.store = picked_store;
    g_picked_table.dtor = base + PICKED_DTOR + 4; g_picked_table.ctor = base + PICKED_CTOR + 4; g_picked_table.record = base + PICKED_STORE + 4;
    g_picked_table.store_actor = picked_store_actor; g_picked_table.kept1 = base + PICKED_KEPT1 + 4; g_picked_table.kept2 = base + PICKED_KEPT2 + 4;
    g_picked_holder = (uint8_t *const *)(const void *)(m->base + PICKED_HOLDER);
    const struct { uint64_t at; void (*enter)(void); } jump[5] = {
        {at_store, picked_enter_store}, {at_dtor, picked_enter_dtor}, {at_ctor, picked_enter_ctor},
        {at_kept1, picked_enter_kept1}, {at_kept2, picked_enter_kept2}};
    for (size_t i = 0; i < 5; i++) {
        const uint64_t to = (uintptr_t)jump[i].enter;
        const uint32_t pad[PICKED_JUMP] = {0x58000050u, 0xd61f0200u, (uint32_t)to, (uint32_t)(to >> 32)};   /* ldr x16, .+8 / br x16 */
        edition_place(m, jump[i].at, pad, sizeof pad, EDITION_NAME ": picked object veneer padding not empty");
    }
    edition_write(m, words, (unsigned)(sizeof words / sizeof *words));
    if (e && !strcmp(e, "log")) { pthread_t t; if (!pthread_create(&t, NULL, picked_report, NULL)) pthread_detach(t); }
    fprintf(stderr, "[botw] " EDITION_NAME ": the object a rune is aimed at is let go when it is destroyed (TOTK_PICKED=0: as shipped)\n");
}
#endif
#endif
