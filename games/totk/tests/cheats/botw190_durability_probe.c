/* The app's own durability cheat for Breath of the Wild 1.9.0 (runtime/cheats_mng.h, issue 2652). The cheat is run by the
   real interpreter over the retail words; what it leaves must be the nine instructions below, word for word, and those
   are executed here: equipment (-1 beside its life) keeps its life, everything else loses the damage, never below 0, and
   the answer says whether the life changed. Another build's words stay. Prints one JSON line; exit 1 on failure. */
#include "cheat_vm.h"
#include "cheats_mng.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

enum { AT = 0xb95420, WORDS = 9, MAIN_SIZE = 0xb96000 };
static const uint32_t retail[WORDS] = {0xb9400268, 0xb9401fa9, 0x1e220100, 0x4b090108, 0x0aa87d08, 0x1e220101, 0xb9000268, 0x1e212000, 0x1a9f07e0};
static uint8_t *main_mem;
static int ok(uint64_t a, unsigned n) { return a >= (uintptr_t)main_mem && a - (uintptr_t)main_mem + n <= MAIN_SIZE; }
static int rd(void *c, uint64_t a, void *out, unsigned n) { (void)c; if (!ok(a, n)) return 0; memcpy(out, (void *)(uintptr_t)a, n); return 1; }
static int wr(void *c, uint64_t a, const void *in, unsigned n) { (void)c; if (!ok(a, n)) return 0; memcpy((void *)(uintptr_t)a, in, n); return 1; }

/* int durability(int32_t life[2], const int32_t *frame): the game's x19 and x29 (its damage at frame + 0x1c) around them */
int durability(int32_t *life, const int32_t *frame);
extern const uint32_t durability_words[];
__asm__(".text\n.p2align 2\n.globl _durability\n.globl _durability_words\n_durability:\n"
        "stp x29, x30, [sp, #-32]!\nstr x19, [sp, #16]\nmov x19, x0\nmov x29, x1\n"
        "_durability_words:\n"
        "ldp w8, w10, [x19]\nldr w9, [x29, #0x1c]\ncmn w10, #1\ncsel w9, wzr, w9, eq\nsub w9, w8, w9\n"
        "bic w9, w9, w9, asr #31\nstr w9, [x19]\ncmp w8, w9\ncset w0, ne\n"
        "ldr x19, [sp, #16]\nldp x29, x30, [sp], #32\nret\n");

static int run(const Cheat *c, uint64_t *saved) {
    CheatEnv env = {.base = {(uintptr_t)main_mem, 0, 0, 0}, .read = rd, .write = wr, .saved = saved};
    char err[160] = "";
    int r = cheat_run(c, &env, err, sizeof err);
    CHECK(r == 1, "the cheat: %s", err);
    return r;
}
int main(void) {
    static Cheat cs[8];
    static uint64_t saved[16];
    char err[128] = "";
    main_mem = calloc(1, MAIN_SIZE);
    int n = cheat_parse(mng_cheats_text, cs, 8, err, sizeof err);
    CHECK(n == 2 && !strcmp(MNG_CHEATS_BID, "CD57B23FA4BBAD65"), "parse: %d %s", n, err);
    memcpy(main_mem + AT, retail, sizeof retail);
    run(&cs[1], saved);
    CHECK(!memcmp(main_mem + AT, durability_words, sizeof retail), "the words written are not the instructions run here");
    run(&cs[1], saved);   /* the next tick */
    CHECK(!memcmp(main_mem + AT, durability_words, sizeof retail), "a second run changes them");
    for (int i = 0; i < WORDS; i++) { uint32_t other = 0x12345678; memcpy(main_mem + AT + 4 * i, &other, 4); }
    run(&cs[1], saved);
    for (int i = 0; i < WORDS; i++) { uint32_t w; memcpy(&w, main_mem + AT + 4 * i, 4); CHECK(w == 0x12345678, "another build's word %d", i); }

    const int32_t lives[] = {0, 1, 100, 300, 5000, 0x7fffffff}, damages[] = {0, 1, 99, 100, 101, 5000}, beside[] = {-1, 0, 1, (int32_t)0xb4a223c7, -2};
    for (size_t a = 0; a < sizeof lives / 4; a++) for (size_t b = 0; b < sizeof damages / 4; b++) for (size_t c = 0; c < sizeof beside / 4; c++) {
        int32_t life[2] = {lives[a], beside[c]}, frame[8] = {0};
        frame[7] = damages[b];
        int64_t left = (int64_t)lives[a] - (beside[c] == -1 ? 0 : damages[b]);
        int32_t want = left < 0 ? 0 : (int32_t)left;
        int changed = durability(life, frame);
        CHECK(life[0] == want && life[1] == beside[c] && changed == (want != lives[a]), "life %d damage %d beside %d: %d, %d", lives[a], damages[b], beside[c], life[0], changed);
    }
    printf("{\"probe\":\"botw190-durability\",\"build\":\"%s\",\"checks\":%d,\"failures\":%d}\n", MNG_CHEATS_BID, checks, failures);
    return failures ? 1 : 0;
}
