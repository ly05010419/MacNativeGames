/* Tears of the Kingdom NS2's game-code patches (games/totk/runtime/tk2_patches.h, through game_patches_ns2.c with
   GAME_TOTK2): patch a module image laid out as the verified NS2 main (its runtime tables' sizes) that holds the
   verified words at every site, and check what the game's code then runs and reads. Branches are decoded here, not
   with the patch's own encoder. argv[1]: patch (default), as-shipped (the caller sets TOTK_REALTIME=0 and
   TOTK_HIGHFPS_FIX=0), realtime-only (TOTK_HIGHFPS_FIX=0), no-fade (TOTK_FADE_FIX=0), or a refusal: mismatch-step,
   mismatch-bounce, mismatch-fade, tail-in-use. */
#include "runtime.h"
#include "game_patches.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

_Noreturn void runtime_fail(const char *message) {
    printf("runtime_fail: %s\n", message);
    exit(3);
}

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The NS2 main's layout (runtime-tables.bin of the 1.4.3 NS2 app, 2026-12-10). */
enum { FILE_SIZE = 0x44b819c, TEXT_END = 0x2c9b3a0, RO_OFF = 0x2c9c000, DATA_OFF = 0x36a4000, KEY_OFF = 0x3c30000,
       PATCH_OFF = 0x3c40000, DATA_PAGE = 0x44bc000, BLOCK = 0x44b81a0 };
#define NOP 0xd503201fu
static const struct { uint64_t off; uint32_t original; } SITES[] = {
    /* frame step: producer and second path, with the neighbours that stay */
    {0x358438, 0x52a84e08}, {0x35843c, 0x1e270101}, {0x35845c, 0x1e201820}, {0x358460, 0x1e2c1001},
    {0x358464, 0x1e210c41}, {0x358468, 0x1e210808}, {0x2c1dcd8, 0xbd42a260}, {0x2c1dcdc, 0x52a84e08},
    {0x2c1dcf0, 0x5e21d800}, {0x2c1dcf4, 0x1e201820}, {0x2c1dcf8, 0x1e2c1001}, {0x2c1dcfc, 0x1e210800},
    /* trampoline check */
    {0x44c510, 0xbd402900}, {0x44c514, 0x52a85908}, {0x44c518, 0x1e270101},
    /* fade counters */
    {0x2a536c, 0x1e380008}, {0x2a5370, 0x3942792a}, {0x2a5374, 0x0b080148}, {0x2a5378, 0x39027928},
    {0x9f682c, 0x1e380008}, {0x9f6830, 0x0b080128}, {0x73b7b4, 0x1e38000a}, {0x73b840, 0x1e38000a},
};
enum { STEP_SITES = 12, BOUNCE_SITES = 3 };

static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static uint32_t original_at(uint64_t off) {
    for (unsigned i = 0; i < sizeof SITES / sizeof *SITES; i++) if (SITES[i].off == off) return SITES[i].original;
    return 0;
}
/* The target of a B at off, or -1 when the word is not a B (BL included: it must stay a B). */
static int64_t b_target(uint64_t off) {
    uint32_t w = word_at(off);
    if ((w & 0xfc000000u) != 0x14000000u) return -1;
    int64_t imm = w & 0x3ffffff;
    if (imm & (1 << 25)) imm -= 1 << 26;
    return (int64_t)off + imm * 4;
}
static int64_t adrp_page(uint64_t off, unsigned *reg) {
    uint32_t w = word_at(off);
    if ((w & 0x9f000000u) != 0x90000000u) return -1;
    int64_t imm = (int64_t)((((w >> 5) & 0x7ffff) << 2) | ((w >> 29) & 3));
    if (imm & (1 << 20)) imm -= 1 << 21;
    *reg = w & 31;
    return (int64_t)((((uintptr_t)m.base + off) & ~0xfffULL) - (uintptr_t)m.base) + imm * 4096;
}
static void data_floats(float out[3]) { memcpy(out, m.base + DATA_PAGE, 12); }
static int near(float a, double b) { return fabs((double)a - b) <= 1e-6 * (fabs(b) > 1 ? fabs(b) : 1); }
static int tail_empty(void) {
    for (uint64_t i = FILE_SIZE; i < DATA_PAGE; i++) if (m.base[i]) return 0;
    return 1;
}

static void check_unchanged(unsigned from, unsigned to, const char *what) {
    for (unsigned i = from; i < to; i++)
        CHECK(word_at(SITES[i].off) == SITES[i].original, "%s: main+%#llx changed", what, (unsigned long long)SITES[i].off);
}

static void check_frame_step(void) {
    unsigned reg = 99;
    CHECK(adrp_page(0x358438, &reg) == DATA_PAGE && reg == 8, "producer adrp: %#x", word_at(0x358438));
    CHECK(word_at(0x35843c) == 0xbd400901, "producer load: %#x", word_at(0x35843c));
    CHECK(word_at(0x35845c) == 0x1e204020, "producer move: %#x", word_at(0x35845c));
    CHECK(word_at(0x358460) == original_at(0x358460) && word_at(0x358464) == original_at(0x358464) &&
          word_at(0x358468) == original_at(0x358468), "the selector and its fmul changed");
    reg = 99;
    CHECK(adrp_page(0x2c1dcd8, &reg) == DATA_PAGE && reg == 9, "second path adrp: %#x", word_at(0x2c1dcd8));
    CHECK(word_at(0x2c1dcdc) == 0xbd400120, "second path load: %#x", word_at(0x2c1dcdc));
    CHECK(word_at(0x2c1dcf0) == NOP && word_at(0x2c1dcf4) == NOP && word_at(0x2c1dcfc) == NOP, "second path nops");
    CHECK(word_at(0x2c1dcf8) == 0x1e2c1001, "second path fmov s1, #0.5 changed");

    float v[3];
    data_floats(v);   /* before the first present: 1/60 s */
    CHECK(near(v[0], 0.5) && near(v[1], 1.0 / 60) && near(v[2], 1.0), "initial %g %g %g", v[0], v[1], v[2]);
    runtime_frame_step_update(1000000000ULL);   /* the first present only starts the clock */
    runtime_frame_step_update(1010000000ULL);   /* 10 ms */
    data_floats(v);
    CHECK(near(v[0], 0.3) && near(v[1], 0.01) && near(v[2], 0.6), "after 10 ms: %g %g %g", v[0], v[1], v[2]);
    runtime_frame_step_update(1030000000ULL);   /* 20 ms: the mean of 10 and 20 */
    data_floats(v);
    CHECK(near(v[1], 0.015) && near(v[0], 0.45) && near(v[2], 0.9), "mean of two: %g %g %g", v[0], v[1], v[2]);
    for (int i = 0; i < 5; i++) runtime_frame_step_update(1030000000ULL + (uint64_t)(i + 1) * 8000000ULL);   /* five 8 ms */
    data_floats(v);
    CHECK(near(v[1], 0.008), "five 8 ms intervals: %g", v[1]);
    runtime_frame_step_update(1070000000ULL + 200000000ULL);   /* a 0.2 s hitch: cut at 1/15 s in the mean */
    data_floats(v);
    CHECK(near(v[1], (4 * 0.008 + 1.0 / 15) / 5), "hitch cut: %g", v[1]);
    float kept = v[1];
    runtime_frame_step_update(1270000000ULL + 400000000ULL);   /* a 0.4 s gap starts the mean again, the step kept */
    data_floats(v);
    CHECK(v[1] == kept, "a gap over 0.25 s changed the step: %g", v[1]);
    runtime_frame_step_update(1670000000ULL + 5000000ULL);   /* 5 ms: the only sample now */
    data_floats(v);
    CHECK(near(v[1], 0.005) && near(v[0], 0.15), "after the gap: %g %g", v[0], v[1]);
    runtime_frame_step_pin(16.667);   /* "framestep 16.667" */
    runtime_frame_step_update(1675000000ULL + 3000000ULL);
    data_floats(v);
    CHECK(near(v[1], 0.016667) && near(v[0], 0.50001), "pinned: %g %g", v[0], v[1]);
    runtime_frame_step_pin(0);
}

static void check_bounce(void) {
    CHECK(b_target(0x44c510) == BLOCK, "trampoline site: %#x is not a B to the block", word_at(0x44c510));
    CHECK(word_at(0x44c514) == 0x52a85908 && word_at(0x44c518) == 0x1e270101, "trampoline: the mov / fmov changed");
    static const uint32_t body[] = {0xbd402900, 0xbd403901, 0x1e210800, 0x1e202800, 0x52a85908};
    for (unsigned i = 0; i < 5; i++) CHECK(word_at(BLOCK + 4 * i) == body[i], "trampoline veneer word %u: %#x", i, word_at(BLOCK + 4 * i));
    CHECK(b_target(BLOCK + 20) == 0x44c518, "trampoline veneer returns to %#llx", (long long)b_target(BLOCK + 20));
}

static void check_fade(void) {
    const uint64_t v = BLOCK + 32;
    CHECK(b_target(0x2a536c) == (int64_t)v, "mesh fade 1 site");
    CHECK(word_at(0x2a5370) == NOP && word_at(0x2a5374) == NOP && word_at(0x2a5378) == NOP, "mesh fade 1 nops");
    CHECK(b_target(0x9f682c) == (int64_t)(v + 28) && word_at(0x9f6830) == NOP, "mesh fade 2 site");
    CHECK(b_target(0x73b7b4) == (int64_t)(v + 48), "actor fade 1 site");
    CHECK(b_target(0x73b840) == (int64_t)(v + 64), "actor fade 2 site");
    static const uint32_t mesh1[] = {0x1e380008, 0x7100011f, 0x1a9f1508, 0x3942792a, 0x0b080148, 0x39027928};
    static const uint32_t mesh2[] = {0x1e380008, 0x7100011f, 0x1a9f1508, 0x0b080128};
    static const uint32_t actor[] = {0x1e38000a, 0x7100015f, 0x1a9f154a};
    for (unsigned i = 0; i < 6; i++) CHECK(word_at(v + 4 * i) == mesh1[i], "mesh fade 1 veneer word %u", i);
    for (unsigned i = 0; i < 4; i++) CHECK(word_at(v + 28 + 4 * i) == mesh2[i], "mesh fade 2 veneer word %u", i);
    for (unsigned i = 0; i < 3; i++) CHECK(word_at(v + 48 + 4 * i) == actor[i] && word_at(v + 64 + 4 * i) == actor[i], "actor veneer word %u", i);
    CHECK(b_target(v + 24) == 0x2a537c, "mesh fade 1 returns to %#llx", (long long)b_target(v + 24));
    CHECK(b_target(v + 44) == 0x9f6834, "mesh fade 2 returns to %#llx", (long long)b_target(v + 44));
    CHECK(b_target(v + 60) == 0x73b7b8, "actor fade 1 returns to %#llx", (long long)b_target(v + 60));
    CHECK(b_target(v + 76) == 0x73b844, "actor fade 2 returns to %#llx", (long long)b_target(v + 76));
    for (uint64_t i = v + 80; i < DATA_PAGE; i++) if (m.base[i]) { CHECK(0, "a byte past the veneers at main+%#llx", (unsigned long long)i); break; }
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patch";
    m.name = "main";
    m.file_size = FILE_SIZE; m.size = DATA_PAGE + 0x4000;
    m.text_end = TEXT_END; m.ro_off = RO_OFF; m.data_off = DATA_OFF; m.key_off = KEY_OFF; m.patch_off = PATCH_OFF;
    /* page-aligned, as loader.c maps a module: the patch's adrp names the data page itself */
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) return 2;
    for (unsigned i = 0; i < sizeof SITES / sizeof *SITES; i++) memcpy(m.base + SITES[i].off, &SITES[i].original, 4);
    uint32_t odd = 0x1e201821;
    if (!strcmp(mode, "mismatch-step")) memcpy(m.base + 0x35845c, &odd, 4);
    if (!strcmp(mode, "mismatch-bounce")) memcpy(m.base + 0x44c518, &odd, 4);
    if (!strcmp(mode, "mismatch-fade")) memcpy(m.base + 0x9f6830, &odd, 4);
    if (!strcmp(mode, "tail-in-use")) m.base[BLOCK + 40] = 1;
    runtime_game_patches(&m);

    if (!strcmp(mode, "as-shipped")) {
        check_unchanged(0, sizeof SITES / sizeof *SITES, "as shipped");
        CHECK(tail_empty(), "the patch-area tail was written");
        runtime_frame_step_update(1000000000ULL); runtime_frame_step_update(1010000000ULL);
        float v[3]; data_floats(v);
        CHECK(v[0] == 0 && v[1] == 0 && v[2] == 0, "the data page was written");
    } else if (!strcmp(mode, "realtime-only")) {
        check_frame_step();
        check_unchanged(STEP_SITES, sizeof SITES / sizeof *SITES, "TOTK_HIGHFPS_FIX=0");
        CHECK(tail_empty(), "TOTK_HIGHFPS_FIX=0 wrote veneers");
    } else if (!strcmp(mode, "no-fade")) {
        check_frame_step();
        check_bounce();
        check_unchanged(STEP_SITES + BOUNCE_SITES, sizeof SITES / sizeof *SITES, "TOTK_FADE_FIX=0");
        for (uint64_t i = BLOCK + 32; i < DATA_PAGE; i++) if (m.base[i]) { CHECK(0, "TOTK_FADE_FIX=0 wrote the fade veneer"); break; }
    } else {
        check_frame_step();
        check_bounce();
        check_fade();
    }
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
