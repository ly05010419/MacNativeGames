/* The object a rune is aimed at (games/totk/runtime/botw_picked.h): the real patch on a module image that holds the game's
   own words at its three places, run on this Mac's processor. No game file is read.
   argv[1]: shipped, patched, off (the caller sets TOTK_PICKED=0), mismatch-<n> (checked word n differs), space (the veneers'
   bytes are in use), threads (actors made and destroyed on one thread, results stored on another). */
#include "game_patches_botw.c"
#include <pthread.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }

enum { FILE_SIZE = 0x20a7dd4, BR_X27 = 0xd61f0360, RET = 0xd65f03c0 };
static Module m;
static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { if (failures++ < 20) { printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)
static void put_at(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }

static const struct { uint32_t off, word; } WORDS[] = {   /* in the order the patch checks them */
    {0x152043c, 0xa9be7bfd}, {0x1520440, 0xa9014ff4}, {0x152045c, 0xaa0003f3}, {0x152048c, 0xf942ba61}, {0x151ec34, 0xa9ba7bfd},
    {0x151ec50, 0xaa0003f3}, {0x1264e48, 0x94002a9b}, {0x1264e4c, 0xf94003e8}, {0x1264e50, 0xf9000688}, {0x1264e54, 0xbd400be0},
    {0xb33014, 0xf9412c08}, {0xb331d4, 0xf9020a60}, {0xb33218, 0xf9020669}};

static _Alignas(16) _Atomic uint64_t holder[0x100];   /* the object with the record: +0x258, +0x408, +0x410 */
static uint64_t variable;
#define RECORD holder[0x258 / 8]
#define KEPT holder[0x408 / 8]
#define KEPT2 holder[0x410 / 8]

/* The record's store as its function reaches it: the owner at [sp], x20 the record less 8, the frame above. */
extern void enter_store(uint64_t owner, void *record, void *entry);
__asm__(".text\n.p2align 2\n_enter_store:\n stp x29,x30,[sp,#-64]!\n stp x19,x20,[sp,#16]\n stp x27,x28,[sp,#32]\n sub sp,sp,#32\n"
        " str x0,[sp]\n mov x20,x1\n adr x27,1f\n br x2\n1: add sp,sp,#32\n ldp x19,x20,[sp,#16]\n ldp x27,x28,[sp,#32]\n ldp x29,x30,[sp],#64\n ret\n");
static void store(uint64_t owner) { enter_store(owner, (uint8_t *)holder + 0x250, m.base + 0x1264e4c); }
static void destroy(uint64_t actor) { ((void (*)(uint64_t))(void *)(m.base + 0x152043c))(actor); }
/* The constructor's arguments, integer and floating point, as they reach the code after the veneer. */
static uint64_t create(uint64_t actor, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, double x) {
    return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double))(void *)(m.base + 0x151ec34))(actor, a, b, c, d, e, f, g, x);
}

/* Two threads: one makes and destroys actors, the other stores results that name them, late or not. When a store has ended,
   an actor whose end was complete before may not be in the record. ends[i]: odd while actor i is gone. */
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
    m.name = "main"; m.file_size = FILE_SIZE; m.size = 0x20ac000; m.text_end = 0x15a1c64;
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) return 2;
    for (unsigned i = 0; i < sizeof WORDS / sizeof *WORDS; i++) put_at(WORDS[i].off, WORDS[i].word);
    if (sscanf(mode, "mismatch-%u", &n) == 1) { if (n >= sizeof WORDS / sizeof *WORDS) return 2; put_at(WORDS[n].off, 0xd503201f); }
    if (!strcmp(mode, "space")) m.base[0x20a8000 - 9] = 1;
    variable = (uint64_t)(uintptr_t)holder; { void *at = &variable; memcpy(m.base + 0x1d690b0, &at, 8); }
    if (strcmp(mode, "shipped")) patch_picked(&m);
    const int patched = !strcmp(mode, "patched") || !strcmp(mode, "threads");
    /* the functions' ends, where the game goes on: undo the first stp(s) and return */
    put_at(0x1520444, 0xa9414ff4); put_at(0x1520448, 0xa8c27bfd); put_at(0x152044c, RET);
    /* the constructor: x0 = x0 ^ x1 .. x7 in turn and the double's whole part, so a changed argument shows */
    static const uint32_t sum[] = {0x8b010400, 0x8b020400, 0x8b030400, 0x8b040400, 0x8b050400, 0x8b060400, 0x8b070400, 0x9e780001, 0x8b010400, 0xa8c67bfd, RET};
    for (unsigned i = 0; i < sizeof sum / 4; i++) put_at(0x151ec38 + 4 * i, sum[i]);
    put_at(0x1264e58, BR_X27);
    if (mprotect(m.base, m.size, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 2; }
    sys_icache_invalidate(m.base + 0x1264e00, 0x100); sys_icache_invalidate(m.base + 0x151ec00, 0x2000); sys_icache_invalidate(m.base + 0x20a7f80, 0x80); sys_icache_invalidate(m.base + 0x15a1fe0, 0x20);

    if (!strcmp(mode, "threads")) {
        pthread_t t; if (pthread_create(&t, NULL, destroyer, NULL)) return 2;
        uint64_t stayed = 0, seen = 0;
        for (int r = 0; !atomic_load(&stop); r++) {
            const int i = (r / 4) % ACTORS; const uint64_t owner = actor_at(i) + 0x1b0;
            store(owner);
            const uint64_t was = atomic_load(&ends[i]), record = atomic_load(&RECORD);
            seen += record == owner; stayed += (was & 1) && record == owner && atomic_load(&ends[i]) == was;
        }
        pthread_join(t, NULL);
        CHECK(!stayed, "%llu results of a destroyed actor stayed in the record", (unsigned long long)stayed);
        CHECK(seen, "no result was ever stored");
        printf("%u failures; %s\n", failures, mode); return failures != 0;
    }
    const uint64_t a = actor_at(1), b = actor_at(2), oa = a + 0x1b0, ob = b + 0x1b0;
    uint64_t want = a; { const uint64_t v[] = {1, 2, 3, 4, 5, 6, 7, 9}; for (unsigned i = 0; i < 8; i++) want += v[i] << 1; }
    CHECK(create(a, 1, 2, 3, 4, 5, 6, 7, 9.0) == want, "the constructor's arguments changed");
    create(b, 1, 2, 3, 4, 5, 6, 7, 9.0);
    store(oa); CHECK(RECORD == oa, "a living object is not stored");
    KEPT = a; KEPT2 = b; destroy(b);
    CHECK(RECORD == oa && KEPT == a, "another actor's end changed the record");
    CHECK(KEPT2 == (patched ? 0 : b), "+0x410 is %#llx after its actor's end", (unsigned long long)KEPT2);
    destroy(a);
    CHECK(RECORD == (patched ? 0 : oa), "the record is %#llx after its actor's end", (unsigned long long)RECORD);
    CHECK(KEPT == (patched ? 0 : a), "+0x408 is %#llx after its actor's end", (unsigned long long)KEPT);
    store(oa); CHECK(RECORD == (patched ? 0 : oa), "a late result: the record is %#llx", (unsigned long long)RECORD);
    if (RECORD) printf("the record holds an actor that is gone\n");
    create(a, 1, 2, 3, 4, 5, 6, 7, 9.0); store(oa); CHECK(RECORD == oa, "a new actor at the same address is not stored");
    store(0); CHECK(!RECORD, "nothing there is not stored");
    store(ob); CHECK(RECORD == (patched ? 0 : ob), "the second actor's late result");
    variable = 0; destroy(a);   /* before the game has made the object with the record */
    for (int i = 0; i < 3000; i++) { create(actor_at(100 + i), 0, 0, 0, 0, 0, 0, 0, 0); destroy(actor_at(100 + i)); }
    store(actor_at(3099) + 0x1b0); CHECK(RECORD == (patched ? 0 : actor_at(3099) + 0x1b0), "after many ends");
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
