/* Breath of the Wild 1.9.0: the object in the middle of the picture must still be there (TOTK_PICKED=0: as shipped, =log: counts;
   Mac only). While a rune is aimed the game draws the owner of every model into a 1x1 image, as a 64-bit pointer (owner =
   actor + 0x1b0, and *owner = actor), reads the pixel back two frames later and copies it every frame into a record
   ([main+0x1d690b0] -> +0x250 valid, +0x258 the owner; written at main+0x1264e50). The same object keeps two actors taken
   from the record (+0x408, +0x410; main+0xb33090). Actors are destroyed on another thread at any time, and nothing told the
   record: the check the game makes before it uses the owner (main+0xea65e8, compared with 2) only ever answers 0 or 1.
   So the player's update followed an actor that was gone (7 crash reports to 2026-12-31, at main+0x120ccd0: the actor's
   +0x570 is 0, which only its destructor does).

   Now the actor's destructor (main+0x152043c, which every actor class ends in) takes the actor out of the record and out of
   the two kept fields, and lists it; a result that names a listed actor, one the GPU still had on its way, is stored as
   "nothing there", which the game handles. The constructor (main+0x151ec34) takes the address off the list again.
   The order makes the two threads safe against each other: the destructor lists first and clears after, the store looks at
   the list, writes, and looks again, so whichever comes second takes the pointer out.

   main has 28 free bytes left after its code and 44 after the rewriter's: a place there only jumps (16 bytes, x16, free at
   both functions' starts and after the call before the store), and the entries below keep the registers, every argument of
   the constructor, call, run the word the jump replaced and go back. The functions run on the game's stack in the middle
   of its code: no calls out, nothing thread-local. tests/test_botw_picked.py runs it all with the game's words. */
#pragma once
#ifdef GAME_BOTW190
#include <pthread.h>
#include <unistd.h>
enum { PICKED_DTOR = 0x152043c, PICKED_CTOR = 0x151ec34, PICKED_STORE = 0x1264e50, PICKED_HOLDER = 0x1d690b0,
       PICKED_OWNER = 0x1b0, PICKED_JUMP = 4, PICKED_GONE = 1024 };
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
/* What the entries call, and where each goes back to. */
struct { void (*destroyed)(uint64_t); void (*created)(uint64_t); void (*store)(uint64_t, PickedSlot *); uint64_t dtor, ctor, record; } g_picked_table;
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
            "stp x29, x30, [sp, #-0x60]!\n" PICKED_LOAD("x16", "32") "br x16\n");
}
__attribute__((naked)) static void picked_enter_store(void) {   /* x8: the owner; x20 + 8: the record's */
    __asm__("mov x0, x8\n add x1, x20, #8\n" PICKED_LOAD("x16", "16") "blr x16\n" PICKED_LOAD("x16", "40") "br x16\n");
}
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
