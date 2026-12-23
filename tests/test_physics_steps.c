/* At least one physics step a frame (shared/runtime/physics_steps.h): each program's real patch, on a module image that
   holds the game's own words at its two sites, and then those words run on this Mac's processor as the game runs them:
   the count and the ratio read from the time object, the product, the conversion, the call that takes the count.
   One build a program: -DSTEPS_TK2 (Tears of the Kingdom, Switch 2 Edition), -DSTEPS_V143, -DSTEPS_V121, -DSTEPS_V0,
   -DSTEPS_OOT (tests/test_physics_steps.py). No game file is read.

   argv[1]: shipped (no patch: the game's own arithmetic, with its zero), patched, off (the caller sets the switch that
   leaves the game as shipped), mismatch-<site>-<word> (that word of the site differs) or space (the veneer's bytes are in
   use): the last two must stop the start. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

typedef struct { uint64_t at; unsigned words; uint32_t word[12]; } Site;   /* the game's words, from the count's load to the call */
#if defined(STEPS_TK2)
#include "game_patches_ns2.c"
enum { FILE_SIZE = 0x44b819c, TEXT_END = 0x2c9b3a0, RO_OFF = 0x2c9c000, KEY_OFF = 0x3c30000, PATCH_OFF = 0x3c40000 };
enum { VENEER = 0x44b81a0 + TK2_STEPS, CONVERT = 7, COUNT = 8, FPS = 30, FUSED = 1 };
static const Site SITES[2] = {
    {0x3a328c, 11, {0xbd41fe80, 0xf00152e8, 0xbd403a81, 0xbd430102, 0xf9400008, 0x5e21d800, 0x1f000820, 0x1e380001, 0xb902d001, 0xf9403d08, 0xd63f0100}},
    {0x2a7e784, 11, {0xbd41fe80, 0x90001c28, 0xbd403a81, 0xbd430102, 0xf9400008, 0x5e21d800, 0x1f000820, 0x1e380001, 0xb902d001, 0xf9403d08, 0xd63f0100}},
};
static void patch(Module *m) { patch_physics_steps(m, edition_veneer_block(m, TK2_VENEERS)); }
#elif defined(STEPS_V143)
#include "game_patches_v143.c"
enum { FILE_SIZE = 0x44f26b4, TEXT_END = 0x2bb9c00, RO_OFF = 0x2bba000, KEY_OFF = 0x3c80000, PATCH_OFF = 0x3c90000 };
enum { VENEER = 0x44f4000 - PAD_V143_VR_TOP - PAD_V143_SIZE + PAD_V143_STEPS, CONVERT = 7, COUNT = 8, FPS = 30, FUSED = 1 };
static const Site SITES[2] = {
    {0x14ca7c, 11, {0xbd41fe80, 0xd0015da8, 0xbd403a81, 0xbd460902, 0xf9400008, 0x5e21d800, 0x1f000820, 0x1e380001, 0xb902d001, 0xf9403d08, 0xd63f0100}},
    {0x299f2a4, 11, {0xbd41fe80, 0xf0001b08, 0xbd403a81, 0xbd460902, 0xf9400008, 0x5e21d800, 0x1f000820, 0x1e380001, 0xb902d001, 0xf9403d08, 0xd63f0100}},
};
static void patch(Module *m) { patch_physics_steps(m); }
#elif defined(STEPS_V121)   /* the caller defines TOTK_GAME_V121 */
#include "game_patches.c"
enum { FILE_SIZE = 0x50a96c4, TEXT_END = 0x2b19a50, RO_OFF = 0x2b1a000, KEY_OFF = 0x4680000, PATCH_OFF = 0x4690000 };
enum { VENEER = 0x2b19a50 + 384, CONVERT = 7, COUNT = 8, FPS = 30, FUSED = 0 };
static const Site SITES[2] = {
    {0x12bd330, 9, {0xbd41fe81, 0xb0012aa8, 0xbd403a80, 0x5e21d821, 0x1e210800, 0xbd49f101, 0x1e212800, 0x1e380001, 0x94000015}},
    {0x232d188, 9, {0xbd41fe81, 0xb000a728, 0xbd403a80, 0x5e21d821, 0x1e210800, 0xbd49f101, 0x1e212800, 0x1e380001, 0x97be407f}},
};
static void patch(Module *m) { patch_physics_steps(m); }
#elif defined(STEPS_V0)
#include "game_patches.c"
enum { FILE_SIZE = 0x7100104, TEXT_END = 0x2aa6a10, RO_OFF = 0x2aa7000, KEY_OFF = 0x45a0000, PATCH_OFF = 0x45b0000 };
enum { VENEER = 0x2aa6a10 + 384, CONVERT = 7, COUNT = 8, FPS = 30, FUSED = 0 };
static const Site SITES[2] = {
    {0x12a1618, 9, {0xbd41fe81, 0xb00126a8, 0xbd403a80, 0x5e21d821, 0x1e210800, 0xbd4c0901, 0x1e212800, 0x1e380001, 0x94000015}},
    {0x22b0620, 9, {0xbd41fe81, 0xd000a628, 0xbd403a80, 0x5e21d821, 0x1e210800, 0xbd4c0901, 0x1e212800, 0x1e380001, 0x97bfc413}},
};
static void patch(Module *m) { patch_physics_steps(m); }
#elif defined(STEPS_OOT)
#include "runtime.h"
#include <stdatomic.h>
#include "oot_stub_area.h"
#include "oot_timestep.h"
enum { FILE_SIZE = 0x86b82b4, TEXT_END = 0x3c461d0, RO_OFF = 0x3c47000, KEY_OFF = 0x4ea0000, PATCH_OFF = 0x4eb0000 };
enum { VENEER = 0x4ea4000 + 416, CONVERT = 7, COUNT = 8, FPS = 60, FUSED = 1 };
static const Site SITES[2] = {
    {0x38aebd8, 11, {0xbd424721, 0xf0002c88, 0xbd403b20, 0xbd440d02, 0xf9400008, 0x5e21d821, 0x1f010800, 0x1e380001, 0xb902c801, 0xf9404508, 0xd63f0100}},
    {0x38afd04, 11, {0xbd424661, 0xd0002c88, 0xbd403a60, 0xbd440d02, 0xf9400008, 0x5e21d821, 0x1f010800, 0x1e380001, 0xb902c801, 0xf9404508, 0xd63f0100}},
};
static void patch(Module *m) { patch_oot_physics_steps(m); }
#else
#error "name the program: STEPS_TK2, STEPS_V143, STEPS_V121, STEPS_V0 or STEPS_OOT"
#endif

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
#if defined(STEPS_TK2) || defined(STEPS_V143)
int vr_link_views(vr_views *out) { (void)out; return 0; }   /* the VR link (totk_vr_link.c), which the VR veneers' code names */
#endif

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; if (failures < 20) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static void put_at(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }
static int64_t branch_target(uint64_t off) {   /* of a B or BL */
    int64_t imm = word_at(off) & 0x3ffffff;
    if (imm & (1 << 25)) imm -= 1 << 26;
    return (int64_t)off + imm * 4;
}

/* The game's two objects at a site: the time object (the count, the ratio at +0x38) and the physics world (its first
   word the function table the count is handed through). */
static _Alignas(16) uint8_t time_fields[0x400], world_fields[0x400];
static void *functions[64];
static int taken_steps, takes;
static void take(void *self, int steps) {   /* what the game calls with the count */
    CHECK(self == (void *)world_fields, "the call's object is %p", self);
    taken_steps = steps; takes++;
}
/* Enter the site's first word as its function does: x0 the world, the time object in the callee-saved registers the
   sites read it from (x19, x20, x25); the word after the site's call is "br x27", back here. */
extern void enter_site(void *world_object, void *time, void *entry);
__asm__(".text\n.p2align 2\n_enter_site:\n"
        "stp x29,x30,[sp,#-96]!\n stp x19,x20,[sp,#16]\n stp x21,x22,[sp,#32]\n stp x23,x24,[sp,#48]\n"
        "stp x25,x26,[sp,#64]\n stp x27,x28,[sp,#80]\n"
        "mov x19,x1\n mov x20,x1\n mov x25,x1\n adr x27,1f\n br x2\n"
        "1: ldp x19,x20,[sp,#16]\n ldp x21,x22,[sp,#32]\n ldp x23,x24,[sp,#48]\n ldp x25,x26,[sp,#64]\n"
        "ldp x27,x28,[sp,#80]\n ldp x29,x30,[sp],#96\n ret\n");
enum { BR_X27 = 0xd61f0360 };

static void place_sites(void) {
    for (unsigned s = 0; s < 2; s++) {
        const Site *site = &SITES[s];
        for (unsigned i = 0; i < site->words; i++) put_at(site->at + 4 * i, site->word[i]);
    }
}
/* What the site's code reaches: 0.001 where its adrp + ldr read it, and the function its bl calls. */
static void place_surroundings(void) {
    const float bias = 0.001f;
    for (unsigned s = 0; s < 2; s++) {
        const Site *site = &SITES[s];
        const uint64_t last = site->at + 4 * (site->words - 1);
        put_at(last + 4, BR_X27);
        const uint32_t adrp = site->word[1];
        int64_t pages = (int64_t)(((adrp >> 5 & 0x7ffff) << 2) | (adrp >> 29 & 3));
        if (pages & (1 << 20)) pages -= 1 << 21;
        for (unsigned i = 2; i < CONVERT; i++)
            if ((site->word[i] & 0xffc003e0u) == 0xbd400100u)   /* ldr s<n>, [x8, #imm] */
                memcpy(m.base + ((site->at + 4) & ~0xfffULL) + (uint64_t)(pages * 4096) + (site->word[i] >> 10 & 0xfff) * 4, &bias, 4);
        if ((word_at(last) & 0xfc000000u) == 0x94000000u) {
            const uint64_t callee = (uint64_t)branch_target(last), target = (uintptr_t)take;
            put_at(callee, 0x58000050); put_at(callee + 4, 0xd61f0200);   /* ldr x16, #8; br x16 */
            memcpy(m.base + callee + 8, &target, 8);
        }
    }
    for (unsigned i = 0; i < 64; i++) functions[i] = (void *)take;
    void **table = functions;
    memcpy(world_fields, &table, sizeof table);
}
static int run_site(const Site *site, int count, float ratio) {
    memcpy(time_fields + (site->word[0] >> 10 & 0xfff) * 4, &count, 4);   /* ldr s<n>, [x<time>, #imm] */
    memcpy(time_fields + (site->word[2] >> 10 & 0xfff) * 4, &ratio, 4);
    takes = 0; taken_steps = -1;
    enter_site(world_fields, time_fields, m.base + site->at);
    CHECK(takes == 1, "the count was handed over %d times", takes);
    const uint32_t store = site->word[CONVERT + 1];
    if ((store & 0xffc0001fu) == 0xb9000001u) {   /* str w1, [x0, #imm]: the world keeps it too */
        int kept; memcpy(&kept, world_fields + (store >> 10 & 0xfff) * 4, 4);
        CHECK(kept == taken_steps, "the world keeps %d, the call got %d", kept, taken_steps);
    }
    return taken_steps;
}
/* The game's own arithmetic: trunc(count * ratio + 0.001), one rounding (fmadd) or two (fmul, fadd). */
static int shipped_steps(int count, float ratio) {
    if (FUSED) return (int)fmaf((float)count, ratio, 0.001f);
    volatile float product = (float)count * ratio;
    volatile float sum = product + 0.001f;
    return (int)sum;
}
static void run_all(int least) {
    static const int counts[] = {COUNT, 1, 2, 4, 16};
    double longest_zero = 0;
    for (unsigned s = 0; s < 2; s++)
        for (unsigned c = 0; c < sizeof counts / sizeof *counts; c++)
            for (int us = 1000; us <= 70000; us += 10) {
                const float seconds = (float)(us / 1e6), ratio = seconds * (float)FPS;
                const int shipped = shipped_steps(counts[c], ratio), want = shipped < least ? least : shipped;
                const int got = run_site(&SITES[s], counts[c], ratio);
                CHECK(got == want, "site main+%#llx, count %d, %.2f ms: %d steps, want %d", (unsigned long long)SITES[s].at,
                      counts[c], us / 1000.0, got, want);
                if (!got && c == 0 && us / 1000.0 > longest_zero) longest_zero = us / 1000.0;
            }
    printf("no step up to %.2f ms\n", longest_zero);
}
static void check_words(int patched) {
    for (unsigned s = 0; s < 2; s++)
        for (unsigned i = 0; i < SITES[s].words; i++) {
            const uint64_t at = SITES[s].at + 4 * i;
            if (patched && i == CONVERT) {
                CHECK((word_at(at) & 0xfc000000u) == 0x94000000u && branch_target(at) == VENEER,
                      "main+%#llx: %08x is not a call to the veneer at main+%#x", (unsigned long long)at, word_at(at), VENEER);
            } else CHECK(word_at(at) == SITES[s].word[i], "main+%#llx changed to %08x", (unsigned long long)at, word_at(at));
        }
    unsigned used = 0;
    for (int64_t i = VENEER - 64; i < VENEER + 64; i += 4) {
        const int inside = i >= VENEER && i < VENEER + 16;
        if (inside) used += word_at((uint64_t)i) != 0;
        else CHECK(!word_at((uint64_t)i), "a word outside the veneer at main+%#llx", (unsigned long long)i);
    }
    CHECK(used == (patched ? 4u : 0u), "the veneer holds %u words", used);
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patched";
    unsigned site = 0, word = 0;
    m.name = "main";
    m.file_size = FILE_SIZE; m.size = ((FILE_SIZE + 0x3fffULL) & ~0x3fffULL) + 0x4000;
    m.text_end = TEXT_END; m.ro_off = RO_OFF; m.key_off = KEY_OFF; m.patch_off = PATCH_OFF;
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) return 2;
    place_sites();
    if (sscanf(mode, "mismatch-%u-%u", &site, &word) == 2) {
        if (site > 1 || word >= SITES[site].words) return 2;
        put_at(SITES[site].at + 4 * word, 0x1e201821);
    }
    if (!strcmp(mode, "space")) m.base[VENEER + 13] = 1;
    if (strcmp(mode, "shipped")) patch(&m);
    const int patched = !strcmp(mode, "patched");
    check_words(patched);
    place_surroundings();
    /* read and execute, as the game's loader leaves a module's code */
    if (mprotect(m.base, m.size, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 2; }
    for (unsigned s = 0; s < 2; s++) sys_icache_invalidate(m.base + SITES[s].at, 64);
    sys_icache_invalidate(m.base + VENEER, 16);
    run_all(patched ? 1 : 0);
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
