/* The app's own durability cheat for Breath of the Wild 1.9.0 (runtime/cheats_mng.h, issue 2652), run by the real
   interpreter over the retail words of main+0x7b09e0..0x7b09f8, the call that takes the wear off a life. The words before
   and after are also executed here around a stand-in for the called code: retail loses the damage and says so, the cheat
   leaves the life alone and says "not changed". Another build's words stay. Prints one JSON line; exit 1 on failure. */
#include "cheat_vm.h"
#include "cheats_mng.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

#ifdef GAME_BOTW2
enum { AT = 0x428b80, WORDS = 7, MAIN_SIZE = 0x1663000, EXPECT_CHEATS = 13 };
#define EXPECT_BID "417ADA05F4C747CD"
#define PROBE_NAME "botw2-durability"
#else
enum { AT = 0x7b09e0, WORDS = 7, MAIN_SIZE = 0xda0000, EXPECT_CHEATS = 5 };
#define EXPECT_BID "CD57B23FA4BBAD65"
#define PROBE_NAME "botw190-durability"
#endif
static uint8_t *main_mem;
static int writes;
static int ok(uint64_t a, unsigned n) { return a >= (uintptr_t)main_mem && a - (uintptr_t)main_mem + n <= MAIN_SIZE; }
static int rd(void *c, uint64_t a, void *out, unsigned n) { (void)c; if (!ok(a, n)) return 0; memcpy(out, (void *)(uintptr_t)a, n); return 1; }
static int wr(void *c, uint64_t a, const void *in, unsigned n) { (void)c; if (!ok(a, n)) return 0; memcpy((void *)(uintptr_t)a, in, n); writes++; return 1; }

/* int wear(int32_t *life, void *component, void *weapon): the seven words with x0 = the life, x21 = the component (its
   table's entry 0x78 is called), x20 = the weapon; the answer is what they leave in w21. */
typedef int wear_t(int32_t *life, void *component, void *weapon);
wear_t wear_retail, wear_cheat;
extern const uint32_t wear_retail_words[], wear_cheat_words[];
#define WEAR(name, life_arg, answer) \
    __asm__(".text\n.p2align 2\n.globl _" name "\n.globl _" name "_words\n_" name ":\n" \
            "stp x29, x30, [sp, #-48]!\nstp x20, x21, [sp, #16]\nmov x21, x1\nmov x20, x2\nsub sp, sp, #16\n" \
            "_" name "_words:\n" \
            "ldr x8, [x21]\n" life_arg "\nmov x0, x21\nldr x8, [x8, #0x78]\nblr x8\nldr x8, [x20]\n" answer "\n" \
            "mov w0, w21\nadd sp, sp, #16\nldp x20, x21, [sp, #16]\nldp x29, x30, [sp], #48\nret\n")
WEAR("wear_retail", "mov x1, x0", "mov w21, w0");
WEAR("wear_cheat", "add x1, sp, #8", "mov w21, wzr");

static int damage, calls;
static int take(void *component, int32_t *life) {
    (void)component; calls++;
    int64_t left = (int64_t)*life - damage;
    int32_t now = left < 0 ? 0 : (int32_t)left, changed = now != *life;
    *life = now;
    return changed;
}
static void run(const Cheat *c, uint64_t *saved) {
    CheatEnv env = {.base = {(uintptr_t)main_mem, 0, 0, 0}, .read = rd, .write = wr, .saved = saved};
    char err[160] = "";
    CHECK(cheat_run(c, &env, err, sizeof err) == 1, "the cheat: %s", err);
}
static uint32_t word_at(uint32_t off) { uint32_t w; memcpy(&w, main_mem + off, 4); return w; }
static void put_word(uint32_t off, uint32_t w) { memcpy(main_mem + off, &w, 4); }
/* sites: {offset, retail word, written word}. Retail words take the new ones, a second run is idempotent with 0 writes,
   and mismatched words are left untouched with 0 writes. */
static void patch_sites(const Cheat *c, const uint32_t sites[][3], int n, uint64_t *saved, const char *name) {
    for (int i = 0; i < n; i++) put_word(sites[i][0], sites[i][1]);
    writes = 0; run(c, saved);
    CHECK(writes == n, "%s: expected %d writes, got %d", name, n, writes);
    for (int i = 0; i < n; i++) CHECK(word_at(sites[i][0]) == sites[i][2], "%s: site %d not written", name, i);
    writes = 0; run(c, saved);
    CHECK(writes == 0, "%s: rerun expected 0 writes, got %d", name, writes);
    for (int i = 0; i < n; i++) CHECK(word_at(sites[i][0]) == sites[i][2], "%s: run again %d", name, i);
    for (int i = 0; i < n; i++) put_word(sites[i][0], 0x12345678);
    writes = 0; run(c, saved);
    CHECK(writes == 0, "%s: mismatch expected 0 writes, got %d", name, writes);
    for (int i = 0; i < n; i++) CHECK(word_at(sites[i][0]) == 0x12345678, "%s: other word %d changed", name, i);
}
int main(void) {
    static Cheat cs[32];
    static uint64_t saved[16];
    char err[128] = "";
    main_mem = calloc(1, MAIN_SIZE);
    int n = cheat_parse(mng_cheats_text, cs, 32, err, sizeof err);
    CHECK(n == EXPECT_CHEATS && !strcmp(MNG_CHEATS_BID, EXPECT_BID), "parse: %d %s", n, err);
    memcpy(main_mem + AT, wear_retail_words, 4 * WORDS);
    for (int i = 0; i < 2; i++) {
        writes = 0;
        run(&cs[1], saved);
        CHECK(writes == (i == 0 ? 2 : 0), "run %d: expected %d writes, got %d", i, i == 0 ? 2 : 0, writes);
        CHECK(!memcmp(main_mem + AT, wear_cheat_words, 4 * WORDS), "run %d: not the words run here", i);
    }
    const uint32_t other = 0x12345678;
    for (int i = 0; i < WORDS; i++) memcpy(main_mem + AT + 4 * i, &other, 4);
    writes = 0; run(&cs[1], saved);
    CHECK(writes == 0, "all-mismatch: expected 0 writes, got %d", writes);
    for (int i = 0; i < WORDS; i++) CHECK(!memcmp(main_mem + AT + 4 * i, &other, 4), "another build's word %d", i);
    /* Perturbing either patched site alone (index 1 or index 6) must suppress BOTH writes (atomic guard). */
    const int patched_idx[2] = {1, 6};
    for (int p = 0; p < 2; p++) {
        uint32_t snap[WORDS];
        memcpy(snap, wear_retail_words, sizeof snap);
        snap[patched_idx[p]] ^= 1u;
        memcpy(main_mem + AT, snap, sizeof snap);
        writes = 0; run(&cs[1], saved);
        CHECK(writes == 0 && !memcmp(main_mem + AT, snap, sizeof snap),
              "single-word mismatch (word %d): writes=%d", patched_idx[p], writes);
    }
#ifdef GAME_BOTW2
    static const uint32_t invincible[][3] = {{0x96183c, 0xb9000013, 0xd503201f}, {0x95f3e8, 0xb90002b9, 0xd503201f},
                                             {0x95f3c8, 0x97fb236b, 0xd503201f}};
    static const uint32_t stamina[][3] = {{0x961b20, 0xbd00a668, 0xd503201f}};
    static const uint32_t arrows[][3] = {{0xa3c544, 0x4b160128, 0x51000128}};
#else
    static const uint32_t invincible[][3] = {{0xcc7174, 0xb9000013, 0xd503201f}, {0xcc4e70, 0xb90002b9, 0xd503201f},
                                             {0xcc4e50, 0x97fb411a, 0xd503201f}};
    static const uint32_t stamina[][3] = {{0xcc7430, 0xbd00a668, 0xd503201f}};
    static const uint32_t arrows[][3] = {{0xd939c0, 0x4b160128, 0x51000128}};
#endif
    CHECK(!strcmp(cs[2].name, "MNG: Invincible (Including Ice Water)") && !strcmp(cs[3].name, "MNG: Infinite Stamina") &&
          !strcmp(cs[4].name, "MNG: Infinite Arrows"), "names: %s / %s / %s", cs[2].name, cs[3].name, cs[4].name);
    patch_sites(&cs[2], invincible, 3, saved, "invincible");
    patch_sites(&cs[3], stamina, 1, saved, "stamina");
    patch_sites(&cs[4], arrows, 1, saved, "arrows");

    void *table[16] = {0};
    table[0x78 / 8] = (void *)take;
    void *component = table, *weapon = table;
    const int32_t lives[] = {1, 100, 300, 1300};
    for (size_t a = 0; a < sizeof lives / sizeof *lives; a++) {
        damage = 100; calls = 0;
        int32_t life = lives[a], left = lives[a] > 100 ? lives[a] - 100 : 0;
        CHECK(wear_retail(&life, &component, &weapon) == 1 && life == left && calls == 1, "retail: %d -> %d", lives[a], life);
        life = lives[a];
        CHECK(wear_cheat(&life, &component, &weapon) == 0 && life == lives[a] && calls == 2, "cheat: %d -> %d", lives[a], life);
    }
    printf("{\"probe\":\"" PROBE_NAME "\",\"build\":\"%s\",\"checks\":%d,\"failures\":%d}\n", MNG_CHEATS_BID, checks, failures);
    return failures ? 1 : 0;
}
