/* Breath of the Wild NS2 (GAME_BOTW2): the object a rune is aimed at (games/totk/runtime/botw_picked.h through
   bw2_patches.h / game_patches_ns2.c). The real patch on a module image laid out as the verified NS2 main that holds the
   game's own words at its five sites, run on this Mac's processor. No game file is read.
   argv[1]: shipped, patched, off (caller sets TOTK_PICKED=0), mismatch-<n> (checked word n differs), space-<k> (jump
   pad k's padding bytes in the patch-area tail are in use), threads (actors made and destroyed on one thread, record and
   kept-actor stores running concurrently on another). */
#include "game_patches_ns2.c"
#include <pthread.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }

enum {
    FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000,
    KEY_OFF = 0x1fa0000, PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000,
    BR_X27 = 0xd61f0360, AUTIBSP = 0xd50323ff, RET = 0xd65f03c0,
};
static Module m;
static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { if (failures++ < 20) { printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)
static void put_at(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }

static const struct { uint32_t off, word; } WORDS[] = {   /* in the order patch_picked checks them */
    {0x13cfa4c, 0xd503237f}, {0x13cfa50, 0xa9be7bfd}, {0x13cfa54, 0xa9014ff4}, {0x13cfa70, 0xaa0003f3}, {0x13cfaa0, 0xf942ba61},
    {0x13ce228, 0xd503237f}, {0x13ce22c, 0xa9bb7bfd}, {0x13ce244, 0xaa0003f3}, {0x13ce664, 0xf900da73},
    {0xf3c79c, 0x94002b95}, {0xf3c7a0, 0xf94003e8}, {0xf3c7a4, 0xf9000688}, {0xf3c7a8, 0xbd400be0},
    {0x7c03c0, 0xf9412c08}, {0x7c0580, 0x529691a1}, {0x7c0584, 0x72b531e1}, {0x7c0588, 0xf9020a60}, {0x7c058c, 0x941c8651},
    {0x7c05c8, 0xf9400fa9}, {0x7c05cc, 0xf9020669}, {0x7c05d0, 0x17ffffb6},
};

static _Alignas(16) _Atomic uint64_t holder[0x100];   /* the object with the record: +0x258, +0x408, +0x410 */
static uint64_t variable;
#define RECORD holder[0x258 / 8]
#define KEPT holder[0x408 / 8]
#define KEPT2 holder[0x410 / 8]

/* The record's store as its function reaches it: the owner at [sp], x20 the record less 8, the frame above. */
extern void enter_store(uint64_t owner, void *record, void *entry);
__asm__(".text\n.p2align 2\n_enter_store:\n stp x29,x30,[sp,#-64]!\n stp x19,x20,[sp,#16]\n stp x27,x28,[sp,#32]\n sub sp,sp,#32\n"
        " str x0,[sp]\n mov x20,x1\n adr x27,1f\n br x2\n1: add sp,sp,#32\n ldp x19,x20,[sp,#16]\n ldp x27,x28,[sp,#32]\n ldp x29,x30,[sp],#64\n ret\n");
static void store(uint64_t owner) { enter_store(owner, (uint8_t *)holder + 0x250, m.base + 0xf3c7a0); }
/* Kept actor store #1 (main+0x7c0580..0x7c058c): x0 = actor, x19 = object, w1 loaded as 0xa98fb48d; returns x0 and writes w1 to *out_w1. */
extern uint64_t enter_kept1(uint64_t actor, void *obj, void *entry, uint32_t *out_w1);
__asm__(".text\n.p2align 2\n_enter_kept1:\n stp x29,x30,[sp,#-64]!\n stp x19,x20,[sp,#16]\n stp x27,x28,[sp,#32]\n"
        " mov x19,x1\n mov x20,x3\n adr x27,1f\n br x2\n1: str w1,[x20]\n ldp x19,x20,[sp,#16]\n ldp x27,x28,[sp,#32]\n ldp x29,x30,[sp],#64\n ret\n");
static uint64_t store_kept1(uint64_t actor, uint32_t *out_w1) { return enter_kept1(actor, (void *)holder, m.base + 0x7c0580, out_w1); }
/* Kept actor store #2 (main+0x7c05c8..0x7c05d0): [x29, #0x18] = actor, x19 = object; branches to main+0x7c04a8. */
extern void enter_kept2(uint64_t actor, void *obj, void *entry);
__asm__(".text\n.p2align 2\n_enter_kept2:\n stp x29,x30,[sp,#-64]!\n stp x19,x20,[sp,#16]\n stp x27,x28,[sp,#32]\n"
        " sub sp,sp,#32\n mov x29,sp\n str x0,[x29,#0x18]\n mov x19,x1\n adr x27,1f\n br x2\n1: add sp,sp,#32\n"
        " ldp x19,x20,[sp,#16]\n ldp x27,x28,[sp,#32]\n ldp x29,x30,[sp],#64\n ret\n");
static void store_kept2(uint64_t actor) { enter_kept2(actor, (void *)holder, m.base + 0x7c05c8); }
/* Enter at pacibsp (the real function entry) so the stp hook runs right after pacibsp with signed x30. */
static void destroy(uint64_t actor) { ((void (*)(uint64_t))(void *)(m.base + 0x13cfa4c))(actor); }
static uint64_t create(uint64_t actor, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, double x) {
    return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double))(void *)(m.base + 0x13ce228))(actor, a, b, c, d, e, f, g, x);
}

/* Two threads: one makes and destroys actors, the other stores results into +0x258 and kept actor slots +0x410/+0x408.
   When a store has ended, an actor whose end was complete before may not be in any of the three fields.
   ends[i]: odd while actor i is gone. */
enum { ACTORS = 8, ROUNDS = 1000000 };
static _Atomic int stop; static _Atomic uint64_t ends[ACTORS];
static uint64_t actor_at(int i) { return 0x7000000000ull + 0x1000ull * (uint64_t)i; }
static void *destroyer(void *unused) {
    (void)unused;
    for (int r = 0; r < ROUNDS; r++) {
        const int i = r % ACTORS;
        if (r >= ACTORS) atomic_fetch_add(&ends[i], 1);
        create(actor_at(i), 1, 2, 3, 4, 5, 6, 7, 1.5); destroy(actor_at(i));
        atomic_fetch_add(&ends[i], 1);
    }
    atomic_store(&stop, 1); return NULL;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patched"; unsigned n = 0;
    m.name = "main"; m.file_size = FILE_SIZE; m.size = SIZE; m.text_end = TEXT_END;
    m.ro_off = RO_OFF; m.data_off = DATA_OFF; m.key_off = KEY_OFF; m.patch_off = PATCH_OFF;
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) return 2;
    for (unsigned i = 0; i < sizeof WORDS / sizeof *WORDS; i++) put_at(WORDS[i].off, WORDS[i].word);
    if (sscanf(mode, "mismatch-%u", &n) == 1) { if (n >= sizeof WORDS / sizeof *WORDS) return 2; put_at(WORDS[n].off, 0xd503201f); }
    if (sscanf(mode, "space-%u", &n) == 1) { if (n >= 5) return 2; m.base[DATA_PAGE - 80 + 16 * n + 7] = 1; }
    variable = (uint64_t)(uintptr_t)holder; { void *at = &variable; memcpy(m.base + PICKED_HOLDER, &at, 8); }
    if (strcmp(mode, "shipped")) patch_picked(&m);
    const int patched = !strcmp(mode, "patched") || !strcmp(mode, "threads");
    /* The functions' ends, where the game goes on: undo the prologue stp(s), authenticate x30, and return. */
    put_at(0x13cfa58, 0xa9414ff4); put_at(0x13cfa5c, 0xa8c27bfd); put_at(0x13cfa60, AUTIBSP); put_at(0x13cfa64, RET);
    /* The constructor: combine x0..x7 and the double's whole part, undo stp #-0x50, authenticate x30, and return. */
    static const uint32_t sum[] = {
        0x8b010400, 0x8b020400, 0x8b030400, 0x8b040400, 0x8b050400, 0x8b060400, 0x8b070400,
        0x9e780001, 0x8b010400, 0xa8c57bfd, AUTIBSP, RET,
    };
    for (unsigned i = 0; i < sizeof sum / 4; i++) put_at(0x13ce230 + 4 * i, sum[i]);
    put_at(0xf3c7ac, BR_X27);
    put_at(0x7c058c, BR_X27);   /* right after str x0, [x19, #0x410] where bl main+0xee1ed0 sits */
    put_at(0x7c04a8, BR_X27);   /* target of b main+0x7c04a8 right after str x9, [x19, #0x408] */
    if (mprotect(m.base, m.size, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 2; }
    sys_icache_invalidate(m.base + 0x7c0480, 0x180);
    sys_icache_invalidate(m.base + 0xf3c780, 0x80);
    sys_icache_invalidate(m.base + 0x13ce200, 0x2000);
    sys_icache_invalidate(m.base + DATA_PAGE - 0x80, 0x80);

    if (!strcmp(mode, "threads")) {
        pthread_t t; if (pthread_create(&t, NULL, destroyer, NULL)) return 2;
        uint64_t stayed = 0, stayed_kept1 = 0, stayed_kept2 = 0, seen = 0, seen_kept1 = 0, seen_kept2 = 0;
        for (int r = 0; !atomic_load(&stop); r++) {
            const int i = (r / 4) % ACTORS;
            const uint64_t actor = actor_at(i), owner = actor + 0x1b0;
            uint32_t w1 = 0;
            store(owner);
            store_kept1(actor, &w1);
            store_kept2(actor);
            const uint64_t was = atomic_load(&ends[i]);
            const uint64_t record = atomic_load(&RECORD), kept1 = atomic_load(&KEPT2), kept2 = atomic_load(&KEPT);
            seen += record == owner; seen_kept1 += kept1 == actor; seen_kept2 += kept2 == actor;
            if ((was & 1) && atomic_load(&ends[i]) == was) {
                stayed += record == owner;
                stayed_kept1 += kept1 == actor;
                stayed_kept2 += kept2 == actor;
            }
        }
        pthread_join(t, NULL);
        CHECK(!stayed, "%llu results of a destroyed actor stayed in the record", (unsigned long long)stayed);
        CHECK(!stayed_kept1, "%llu destroyed actors stayed in +0x410", (unsigned long long)stayed_kept1);
        CHECK(!stayed_kept2, "%llu destroyed actors stayed in +0x408", (unsigned long long)stayed_kept2);
        CHECK(seen && seen_kept1 && seen_kept2, "not all slots observed live stores (%llu, %llu, %llu)",
              (unsigned long long)seen, (unsigned long long)seen_kept1, (unsigned long long)seen_kept2);
        printf("%u failures; %s\n", failures, mode); return failures != 0;
    }
    const uint64_t a = actor_at(1), b = actor_at(2), oa = a + 0x1b0, ob = b + 0x1b0;
    uint32_t w1 = 0;
    uint64_t want = a; { const uint64_t v[] = {1, 2, 3, 4, 5, 6, 7, 9}; for (unsigned i = 0; i < 8; i++) want += v[i] << 1; }
    CHECK(create(a, 1, 2, 3, 4, 5, 6, 7, 9.0) == want, "the constructor's arguments changed");
    create(b, 1, 2, 3, 4, 5, 6, 7, 9.0);
    store(oa); CHECK(RECORD == oa, "a living object is not stored");
    CHECK(store_kept1(b, &w1) == b && w1 == 0xa98fb48du && KEPT2 == b, "living +0x410 store failed (w1=%#x)", w1);
    store_kept2(a); CHECK(KEPT == a, "living +0x408 store failed");
    destroy(b);
    CHECK(RECORD == oa && KEPT == a, "another actor's end changed the record");
    CHECK(KEPT2 == (patched ? 0 : b), "+0x410 is %#llx after its actor's end", (unsigned long long)KEPT2);
    /* Post-CAS write-back window: keeper thread already held b/a on stack when picked_destroyed() ran. */
    w1 = 0;
    uint64_t ret_x0 = store_kept1(b, &w1);
    CHECK(w1 == 0xa98fb48du, "+0x410 hook clobbered w1 (%#x)", w1);
    CHECK(ret_x0 == (patched ? 0 : b) && KEPT2 == (patched ? 0 : b),
          "late +0x410 write-back: x0=%#llx slot=%#llx", (unsigned long long)ret_x0, (unsigned long long)KEPT2);
    store_kept2(b);
    CHECK(KEPT == (patched ? 0 : b), "late +0x408 write-back: slot=%#llx", (unsigned long long)KEPT);
    store_kept2(a); CHECK(KEPT == a, "restored living +0x408");
    destroy(a);
    CHECK(RECORD == (patched ? 0 : oa), "the record is %#llx after its actor's end", (unsigned long long)RECORD);
    CHECK(KEPT == (patched ? 0 : a), "+0x408 is %#llx after its actor's end", (unsigned long long)KEPT);
    store(oa); CHECK(RECORD == (patched ? 0 : oa), "a late result: the record is %#llx", (unsigned long long)RECORD);
    if (RECORD) printf("the record holds an actor that is gone\n");
    create(a, 1, 2, 3, 4, 5, 6, 7, 9.0); store(oa); CHECK(RECORD == oa, "a new actor at the same address is not stored");
    CHECK(store_kept1(a, &w1) == a && w1 == 0xa98fb48du && KEPT2 == a, "recreated actor not stored in +0x410");
    store_kept2(a); CHECK(KEPT == a, "recreated actor not stored in +0x408");
    store(0); CHECK(!RECORD, "nothing there is not stored");
    store(ob); CHECK(RECORD == (patched ? 0 : ob), "the second actor's late result");
    variable = 0; destroy(a);   /* before the game has made the object with the record */
    for (int i = 0; i < 3000; i++) { create(actor_at(100 + i), 0, 0, 0, 0, 0, 0, 0, 0); destroy(actor_at(100 + i)); }
    store(actor_at(3099) + 0x1b0); CHECK(RECORD == (patched ? 0 : actor_at(3099) + 0x1b0), "after many ends");
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
