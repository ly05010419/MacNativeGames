/* Tears of the Kingdom NS2's game-code patches (games/totk/runtime/tk2_patches.h, through game_patches_ns2.c with
   GAME_TOTK2): patch a module image laid out as the verified NS2 main (its runtime tables' sizes) that holds the
   verified words at every site, and check what the game's code then runs and reads. Branches are decoded here, not
   with the patch's own encoder. argv[1]: patch (default), as-shipped (the caller sets TOTK_REALTIME=0 and
   TOTK_HIGHFPS_FIX=0), realtime-only (TOTK_HIGHFPS_FIX=0), no-fade (TOTK_FADE_FIX=0), overlay (the caller names a
   3840x2160 tk2 heap overlay in TOTK_ROMFS_PATCHES_OUT), no-canvas (TOTK_OUTPUT_RES=0), aspect-start (the caller sets
   TOTK_ASPECT=21:9), or a refusal: mismatch-step, mismatch-bounce, mismatch-fade, mismatch-canvas, mismatch-setter,
   mismatch-aspect, mismatch-effects, mismatch-lod, mismatch-sale, mismatch-sale-count,
   tail-in-use, canvas-tail-in-use, aspect-tail-in-use,
   effects-tail-in-use, mismatch-prompt, prompt-tail-in-use, mismatch-physics, physics-tail-in-use, mismatch-swapchain (and
   TOTK_ASPECT=wide in any mode);
   overlay5k (a 5120x2880 overlay as well), or sites: every text offset whose word a patch checks (it is non-zero in the
   image laid out here) or writes, one per line, for scripts/tk2_runtime_sites.txt (what a code mod may not change). */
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
/* The aspect patch asks for the game's tanf / atanf only for Vert+ (TOTK_ASPECT_VERT=1, VR). */
static int test_allow_vert_symbols;
void *runtime_symbol(const char *name) {
    if (!test_allow_vert_symbols && !getenv("TOTK_VR_CONTROL")) return NULL;
    if (!strcmp(name, "tanf")) return (void *)(uintptr_t)tanf;
    if (!strcmp(name, "atanf")) return (void *)(uintptr_t)atanf;
    return NULL;
}
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }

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
    /* canvas (tk2_canvas.h): the three words it branches, then the words the veneers rely on */
    {0x6104c0, 0x91004008}, {0x60f0a0, 0x37a80da8}, {0x60f344, 0xd360fc64},
    {0x6104c4, 0x52800189}, {0x6104f4, 0xf900014b}, {0x60f348, 0xf9028663}, {0x60f34c, 0x9001a4a8},
    {0x60f0d4, 0x37a81388}, {0x60f260, 0xf9400a63}, {0x6104e8, 0x320b016b}, {0x610418, 0x29158801},
    /* aspect ratio (tk2_patches.h patch_aspect): the four sites it branches, then each one's store to the projection's
       ratio two words on (str s0, [x<n>, #0xb0]), which stays */
    {0x6e0748, 0xbd414260}, {0xc3d56c, 0xbd406ac0}, {0x2085338, 0x1e211800}, {0x25fd2ac, 0x1e211800},
    {0x6e0750, 0xbd00b280}, {0xc3d574, 0xbd00b2e0}, {0x208533c, 0xbd00b100}, {0x25fd2b0, 0xbd00b100},
    /* the swapchain's size (tk2_canvas.h patch_canvas): mov x8, #3840; movk x8, #2160, lsl #32; the store it feeds */
    {0xc0b22c, 0xd281e008}, {0xc0b230, 0xf2c10e08}, {0xc0b234, 0xf8014288},
    /* the physics world's step count, at both places (patch_physics_steps): the sum, the conversion it calls the veneer
       in place of, and the three words up to the call (what the code does is run in tests/test_physics_steps.c) */
    {0x3a32a4, 0x1f000820}, {0x3a32a8, 0x1e380001}, {0x3a32ac, 0xb902d001}, {0x3a32b0, 0xf9403d08}, {0x3a32b4, 0xd63f0100},
    {0x2a7e79c, 0x1f000820}, {0x2a7e7a0, 0x1e380001}, {0x2a7e7a4, 0xb902d001}, {0x2a7e7a8, 0xf9403d08}, {0x2a7e7ac, 0xd63f0100},
    /* fixed resolution (patch_fixed_res): DRS controller epilogue mov w9, w23 -> mov w9, #0x3f800000 and kept neighbours */
    {0x6b8b8c, 0x2a1703e9}, {0x6b8b94, 0xaa090100}, {0x6b8ba0, 0xd65f0fff},
    /* manual render resolution (patch_render_res): mode setup 0x6bb420..0x6bb438 and per-frame scale sync 0x6b7178..0x6b71fc */
    {0x6bb420, 0x1e220100}, {0x6bb424, 0xbd0e1660}, {0x6bb428, 0x1e220140}, {0x6bb42c, 0xf946c668},
    {0x6bb430, 0xbd0e1a60}, {0x6bb434, 0x1e220120}, {0x6bb438, 0xbd0e1260},
    {0x6b7178, 0x3977c268}, {0x6b717c, 0x37180348}, {0x6b71e4, 0x1e270000}, {0x6b71e8, 0xbd4e1661},
    {0x6b71ec, 0x1e200820}, {0x6b71f0, 0xbd4e1261}, {0x6b71f8, 0x1e211800}, {0x6b71fc, 0xbd0e1e60},
    /* resource memory (patch_resource_memory): mov w4, #0x43400000; bl 0xca7218; callee's mov x19, x4 */
    {0xca7140, 0x52a86804}, {0xca714c, 0x94000033}, {0xca724c, 0xaa0403f3},
    /* the for-sale list (patch_sale_list): the count's call, cmp w0, #1 and b.lt, then the words they rely on */
    {0x21d8374, 0x9428361b}, {0x21d8378, 0x7100041f}, {0x21d837c, 0x54000c4b},
    {0x21d8334, 0x97ffff92}, {0x21d8338, 0xaa0003f5}, {0x21d8364, 0xaa1503e1}, {0x21d8504, 0xd10083a0}, {0x2be5be0, 0xaa0003e8}, {0x2be5be4, 0xb940f42b},
};
enum { STEP_SITES = 12, BOUNCE_SITES = 3, FADE_SITES = 8, CANVAS_SITES = 11, CANVAS_BRANCHES = 3, ASPECT_SITES = 8,
       ASPECT_BRANCHES = 4, FADE_VENEER = BLOCK + 32, CANVAS_OWN = BLOCK + 112, CANVAS_CHECK = BLOCK + 144,
       CANVAS_PUBLISH = BLOCK + 208, CANVAS_END = BLOCK + 256, ASPECT_STUBS = BLOCK + 256, ASPECT_STUB_BYTES = 32,
       ASPECT_RATIO = 56 /* the ratio's float on the data page */ };
enum { CANVAS_FROM = STEP_SITES + BOUNCE_SITES + FADE_SITES, ASPECT_FROM = CANVAS_FROM + CANVAS_SITES,
       SWAP_FROM = ASPECT_FROM + ASPECT_SITES, SWAP_SITES = 3, PHYSICS_FROM = SWAP_FROM + SWAP_SITES, PHYSICS_SITES = 10,
       FIXED_RES_FROM = PHYSICS_FROM + PHYSICS_SITES, FIXED_RES_SITES = 3,
       RENDER_RES_FROM = FIXED_RES_FROM + FIXED_RES_SITES, RENDER_RES_SITES = 15,
       RESOURCE_FROM = RENDER_RES_FROM + RENDER_RES_SITES, RESOURCE_SITES = 3,
       SALE_FROM = RESOURCE_FROM + RESOURCE_SITES, SALE_BRANCHES = 3, SALE_SITES = 9,
       PHYSICS_VENEER = BLOCK + 1424, RENDER_RES_VENEER = BLOCK + 1440, MOUSE_VENEER = BLOCK + 1504,
       VENEERS_END = BLOCK + 1760,
       BENCH_CAM_SITE = 0x6e04e8, BENCH_CAM_WORD = 0xb0019eaau, BENCH_CAM_STUB = BLOCK + 2048, BENCH_CAM_WORDS = 27 };

/* The graphics layer's MetalFX flags (nvn_mtl.m), which the resolution modes set. */
static int mfx_output_flag, mfx_upscale_flag, mfx_target_flag;
int mfxup_output_enabled(void) { return mfx_output_flag; }
void dm_gfx_set_flag(const char *name, int v) {
    if (!strcmp(name, "mfx_output")) mfx_output_flag = v;
    else if (!strcmp(name, "mfx_upscale")) mfx_upscale_flag = v;
    else if (!strcmp(name, "mfx_target")) mfx_target_flag = v;   /* 4K + MetalFX to 5K: 5120 << 16 | 2880 */
}
enum { TARGET_5K = 5120 << 16 | 2880 };   /* mfx_target_pack(5120, 2880) */

static Module m;
static const struct { uint64_t off; uint32_t original; } MOUSE_SITES[] = {
    {0x359688, 0xaa0003f3}, {0x35968c, 0x1e220801}, {0x359694, 0xbd001001}, {0x359698, 0x1e240864},
    {0x8dd550, 0x91124260}, {0x8dd570, 0x14000055}, {0x8ddefc, 0xbd0c9e60},
    {0x8dd6f8, 0x37080b08}, {0x8dd6fc, 0x37000f55}, {0x8dd760, 0xbd042289}, {0x8dd764, 0xbd04268a},
    {0x8dd7c8, 0x3945228a}, {0x8dd7cc, 0xb9041a89},
    {0x335928, 0x1e200801}, {0x33592c, 0x1e208802}, {0x335930, 0x1e202008}, {0x335934, 0x1e22cc2d},
    {0x2480b50, 0x1e200801}, {0x2480b54, 0x1e208802}, {0x2480b58, 0x1e202008}, {0x2480b60, 0x1e22cc28},
    {0x248b364, 0x1e200801}, {0x248b368, 0x1e208802}, {0x248b36c, 0x1e202008}, {0x248b374, 0x1e22cc28},
};
static void place_mouse_camera_words(void) {
    for (unsigned i = 0; i < sizeof MOUSE_SITES / sizeof *MOUSE_SITES; i++)
        memcpy(m.base + MOUSE_SITES[i].off, &MOUSE_SITES[i].original, 4);
}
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
/* The target of a CBZ / CBNZ / TBZ / TBNZ / B.cond at off, or -1; *bit: a TBZ / TBNZ's bit, else -1. */
static int64_t cond_target(uint64_t off, int *bit) {
    uint32_t w = word_at(off);
    int64_t imm;
    *bit = -1;
    if ((w & 0x7e000000u) == 0x34000000u || (w & 0xff000010u) == 0x54000000u) {   /* CBZ / CBNZ, B.cond: imm19 */
        imm = (w >> 5) & 0x7ffff;
        if (imm & (1 << 18)) imm -= 1 << 19;
    } else if ((w & 0x7e000000u) == 0x36000000u) {                                 /* TBZ / TBNZ: imm14 */
        imm = (w >> 5) & 0x3fff;
        if (imm & (1 << 13)) imm -= 1 << 14;
        *bit = (int)((w >> 31) << 5 | ((w >> 19) & 31));
    } else return -1;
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
    for (uint64_t i = v + 80; i < CANVAS_OWN; i++) if (m.base[i]) { CHECK(0, "a byte past the fade veneer at main+%#llx", (unsigned long long)i); break; }
}

static int empty(uint64_t from, uint64_t to) {
    for (uint64_t i = from; i < to; i++) if (m.base[i]) return 0;
    return 1;
}
/* At least one physics step a frame (shared/runtime/physics_steps.h): both conversions are a BL to the veneer (a B's word
   with bit 31), the words around them stay, the veneer is the four words test_physics_steps.py checks. */
static void check_physics_steps(void) {
    static const uint64_t sites[2] = {0x3a32a8, 0x2a7e7a0};
    static const uint32_t body[4] = {0x1e380001, 0x7100043f, 0x1a9fc421, 0xd65f03c0};
    for (unsigned i = 0; i < 2; i++) {
        const uint32_t w = word_at(sites[i]);
        int64_t imm = w & 0x3ffffff;
        if (imm & (1 << 25)) imm -= 1 << 26;
        CHECK((w & 0xfc000000u) == 0x94000000u && (int64_t)sites[i] + imm * 4 == PHYSICS_VENEER, "physics step site main+%#llx: %#x",
              (unsigned long long)sites[i], w);
    }
    for (unsigned i = PHYSICS_FROM; i < PHYSICS_FROM + PHYSICS_SITES; i++)
        if (SITES[i].off != sites[0] && SITES[i].off != sites[1]) check_unchanged(i, i + 1, "physics steps");
    for (unsigned i = 0; i < 4; i++) CHECK(word_at(PHYSICS_VENEER + 4 * i) == body[i], "physics step veneer word %u: %#x", i, word_at(PHYSICS_VENEER + 4 * i));
}
static void check_no_physics_steps(const char *what) {
    check_unchanged(PHYSICS_FROM, PHYSICS_FROM + PHYSICS_SITES, what);
    CHECK(empty(PHYSICS_VENEER, RENDER_RES_VENEER), "%s: the physics-step veneer was written", what);
}
static void check_fixed_res(void) {
    CHECK(word_at(0x6b8b8c) == 0x52a7f009u, "fixed-res word at main+0x6b8b8c: %#x", word_at(0x6b8b8c));
    check_unchanged(FIXED_RES_FROM + 1, FIXED_RES_FROM + FIXED_RES_SITES, "fixed-res neighbours");
}
static void check_no_fixed_res(const char *what) {
    check_unchanged(FIXED_RES_FROM, FIXED_RES_FROM + FIXED_RES_SITES, what);
}
static void check_no_render_res(const char *what) {
    check_unchanged(RENDER_RES_FROM, RENDER_RES_FROM + RENDER_RES_SITES, what);
    CHECK(empty(RENDER_RES_VENEER, MOUSE_VENEER), "%s: the render-resolution veneer was written", what);
    float d[2]; memcpy(d, m.base + DATA_PAGE + 16, sizeof d);
    CHECK(d[0] == 0 && d[1] == 0, "%s: data page +16 was written (%g, %g)", what, d[0], d[1]);
}
static _Alignas(16) uint8_t fake_renderer[0xf00];
static int render_mem_ok(uint64_t a, unsigned n) {
    const uintptr_t page = (uintptr_t)m.base + DATA_PAGE;
    return (a >= page && a + n <= page + 0x4000) ||
           (a >= (uintptr_t)fake_renderer && a + n <= (uintptr_t)fake_renderer + sizeof fake_renderer);
}
/* Small AArch64 interpreter for the render-resolution canvas-sync veneer at RENDER_RES_VENEER: runs from its first word
   until a B leaves it, checking that only x8..x10 / s0..s1 change and x0 / x19 / callee-saved stay untouched. */
static int64_t run_render_sync(uint64_t x[32], float s[32]) {
    uint64_t pc = (uintptr_t)m.base + RENDER_RES_VENEER;
    int z = 0, c_flag = 0;
    for (unsigned step = 0; step < 32; step++) {
        const uint64_t off = pc - (uintptr_t)m.base;
        if (off < RENDER_RES_VENEER || off >= VENEERS_END) { CHECK(0, "render-res veneer ran outside its block at main+%#llx", (unsigned long long)off); return -1; }
        const uint32_t w = word_at(off);
        const unsigned rd = w & 31, rn = w >> 5 & 31, rm = w >> 16 & 31;
        uint64_t next = pc + 4;
        if ((w & 0xfc000000u) == 0x14000000u) {   /* b */
            const int64_t to = b_target(off);
            if (to < RENDER_RES_VENEER || to >= VENEERS_END) return to;
            next = (uintptr_t)m.base + (uint64_t)to;
        } else if ((w & 0x9f000000u) == 0x90000000u) {   /* adrp */
            unsigned reg; x[rd] = (uintptr_t)m.base + (uint64_t)adrp_page(off, &reg);
        } else if ((w & 0xffc00000u) == 0xf9400000u && rn != 31) {   /* ldr x, [xn, #imm] */
            const uint64_t a = x[rn] + (uint64_t)(w >> 10 & 0xfff) * 8;
            if (!render_mem_ok(a, 8)) { CHECK(0, "render-res veneer ldr x reached %#llx", (unsigned long long)a); return -1; }
            if (rd != 31) memcpy(&x[rd], (void *)(uintptr_t)a, 8);
        } else if (((w & 0xffc00000u) == 0xb9400000u || (w & 0xffc00000u) == 0xb9000000u) && rn != 31) {   /* ldr/str w, [xn, #imm] */
            const uint64_t a = x[rn] + (uint64_t)(w >> 10 & 0xfff) * 4;
            if (!render_mem_ok(a, 4)) { CHECK(0, "render-res veneer w mem reached %#llx", (unsigned long long)a); return -1; }
            if (w & 0x00400000u) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); if (rd != 31) x[rd] = v; }
            else { uint32_t v = (uint32_t)x[rd]; memcpy((void *)(uintptr_t)a, &v, 4); }
        } else if ((w & 0xffc00000u) == 0x39400000u && rn != 31) {   /* ldrb w, [xn, #imm] */
            const uint64_t a = x[rn] + (uint64_t)(w >> 10 & 0xfff);
            if (!render_mem_ok(a, 1)) { CHECK(0, "render-res veneer ldrb reached %#llx", (unsigned long long)a); return -1; }
            uint8_t v = *(uint8_t *)(uintptr_t)a;
            if (rd != 31) x[rd] = v;
        } else if (((w & 0xffc00000u) == 0xbd400000u || (w & 0xffc00000u) == 0xbd000000u) && rn != 31) {   /* ldr/str s, [xn, #imm] */
            const uint64_t a = x[rn] + (uint64_t)(w >> 10 & 0xfff) * 4;
            if (!render_mem_ok(a, 4)) { CHECK(0, "render-res veneer s mem reached %#llx", (unsigned long long)a); return -1; }
            if (w & 0x00400000u) memcpy(&s[rd], (void *)(uintptr_t)a, 4);
            else memcpy((void *)(uintptr_t)a, &s[rd], 4);
        } else if ((w & 0xffc0001fu) == 0xf100001fu) {   /* cmp xn, #imm */
            uint64_t imm = w >> 10 & 0xfff;
            z = x[rn] == imm; c_flag = x[rn] >= imm;
        } else if ((w & 0xfffffc00u) == 0x1e230000u) {   /* ucvtf sd, wn */
            s[rd] = (float)(uint32_t)x[rn];
        } else if ((w & 0xffe0fc1fu) == 0x1e202000u) {   /* fcmp sn, sm */
            z = s[rn] == s[rm]; c_flag = s[rn] >= s[rm];
        } else if ((w & 0xff800000u) == 0x32000000u && rd != 31) {   /* orr wd, wn, #8 */
            CHECK(w == 0x321d014au, "render-res veneer unexpected orr %#x", w);
            x[rd] = (uint32_t)x[rn] | 8u;
        } else if ((w & 0x7e000000u) == 0x34000000u || (w & 0xff000010u) == 0x54000000u) {   /* cbz/cbnz/b.cond */
            int bit; const int64_t to = cond_target(off, &bit);
            int take = 0;
            if ((w & 0x7e000000u) == 0x34000000u) {
                const uint64_t v = w >> 31 ? x[rd] : (uint32_t)x[rd];
                take = (w >> 24 & 1) ? v != 0 : v == 0;
            } else {
                const unsigned cond = w & 15;
                if (cond == 0) take = z;                /* b.eq */
                else if (cond == 8) take = c_flag && !z; /* b.hi */
                else { CHECK(0, "render-res veneer cond %u", cond); return -1; }
            }
            if (take) next = (uintptr_t)m.base + (uint64_t)to;
        } else { CHECK(0, "render-res veneer unexpected instruction %#x at main+%#llx", w, (unsigned long long)off); return -1; }
        x[31] = 0;
        pc = next;
    }
    CHECK(0, "render-res veneer exceeded 32 steps");
    return -1;
}
static float r_f32(unsigned off) { float v; memcpy(&v, fake_renderer + off, 4); return v; }
static void r_set_f32(unsigned off, float v) { memcpy(fake_renderer + off, &v, 4); }
static uint32_t r_u32(unsigned off) { uint32_t v; memcpy(&v, fake_renderer + off, 4); return v; }
static void r_set_u32(unsigned off, uint32_t v) { memcpy(fake_renderer + off, &v, 4); }
static void check_render_res_step(unsigned canvas_w, unsigned canvas_h, unsigned want_w, unsigned want_h, float drs_scale,
                                  int expect_bit3, unsigned expect_base_w, const char *what) {
    uint64_t x[32], before[32]; float s[32];
    for (unsigned i = 0; i < 32; i++) { x[i] = i < 31 ? 0x5a5a5a5a00000000ULL + i : 0; s[i] = -99.0f; }
    uint32_t scale_bits; memcpy(&scale_bits, &drs_scale, 4);
    x[0] = 0x200000000ULL | scale_bits;   /* DRS controller return: status=2 (unchanged) + scale bits in w0 */
    x[19] = (uintptr_t)fake_renderer;
    memcpy(before, x, sizeof before);
    CHECK(run_render_sync(x, s) == 0x6b717c, "%s: veneer did not return to 0x6b717c", what);
    for (unsigned i = 0; i < 31; i++)
        if (!(1u << i & (1u << 8 | 1u << 9 | 1u << 10))) CHECK(x[i] == before[i], "%s: veneer clobbered x%u", what, i);
    const int bit3 = (x[8] >> 3) & 1;
    CHECK(bit3 == expect_bit3, "%s: bit3 %d, want %d", what, bit3, expect_bit3);
    CHECK(near(r_f32(0xe10), (double)expect_base_w), "%s: +0xe10 = %g, want %u", what, r_f32(0xe10), expect_base_w);
    if (bit3) {
        /* 0x6b71e4..0x6b71fc: +0xe1c = (+0xe14 * drs_scale) / (+0xe10), then 0x6b6ee8 clears bit 3 */
        float scale = (r_f32(0xe14) * drs_scale) / r_f32(0xe10);
        r_set_f32(0xe1c, scale);
        r_set_u32(0xdf0, r_u32(0xdf0) & ~8u);
    }
    const float got_w = (float)canvas_w * r_f32(0xe1c);
    const float got_h = (float)canvas_h * r_f32(0xe1c);
    const float quant_w = floorf(got_w / 8.0f) * 8.0f;
    const float quant_h = floorf(got_h / 8.0f) * 8.0f;
    const float exp_quant_w = floorf(((float)want_w * drs_scale) / 8.0f) * 8.0f;
    const float exp_quant_h = floorf(((float)want_h * drs_scale) / 8.0f) * 8.0f;
    CHECK(near(got_w, (double)want_w * drs_scale) && near(got_h, (double)want_h * drs_scale) &&
          quant_w == exp_quant_w && quant_h == exp_quant_h,
          "%s: rendered %.1fx%.1f (quant %.0fx%.0f) on %ux%u canvas, want %.1fx%.1f (quant %.0fx%.0f, scale=%g)",
          what, got_w, got_h, quant_w, quant_h, canvas_w, canvas_h, want_w * drs_scale, want_h * drs_scale,
          exp_quant_w, exp_quant_h, r_f32(0xe1c));
}
static void check_render_res_quantization(void) {
    /* Exhaustively check all 40 valid 16:9 8px-aligned sizes (128x72..5120x2880, including 1664x936, 2688x1512,
       3328x1872) across every preset canvas in strict single-precision IEEE-754 arithmetic. */
    static const unsigned canvases[][2] = {{1280, 720}, {2048, 1152}, {2560, 1440}, {3840, 2160}, {5120, 2880}};
    for (unsigned k = 1; k <= 40; k++) {
        const unsigned w = 128 * k, h = 72 * k;
        volatile float dw = nextafterf((float)w, INFINITY);
        CHECK((int)dw == (int)w, "nextafterf(%u) truncates to %d", w, (int)dw);
        for (unsigned c = 0; c < sizeof canvases / sizeof *canvases; c++) {
            volatile float cw = (float)canvases[c][0], ch = (float)canvases[c][1];
            volatile float scale = dw / cw;
            volatile float gw = cw * scale, gh = ch * scale;
            const float qw = floorf(gw / 8.0f) * 8.0f, qh = floorf(gh / 8.0f) * 8.0f;
            CHECK(qw == (float)w && qh == (float)h,
                  "quantization mismatch for %ux%u on %ux%u canvas: got %.0fx%.0f (raw %.6fx%.6f)",
                  w, h, canvases[c][0], canvases[c][1], qw, qh, (double)gw, (double)gh);
        }
    }
}
static void check_render_res(unsigned want_w, unsigned want_h, int with_canvas, float drs_scale) {
    unsigned reg = 99;
    float d[2]; memcpy(d, m.base + DATA_PAGE + 16, sizeof d);
    CHECK(d[0] == nextafterf((float)want_w, INFINITY) && (int)d[0] == (int)want_w && d[1] == (float)want_h,
          "render-res data page: %.6fx%.6f, want nextafter(%u)x%u", (double)d[0], (double)d[1], want_w, want_h);
    CHECK(adrp_page(0x6bb420, &reg) == DATA_PAGE && reg == 3, "render-res adrp: %#x", word_at(0x6bb420));
    CHECK(word_at(0x6bb424) == 0x2d420460u && word_at(0x6bb428) == 0xbd0e1660u && word_at(0x6bb430) == 0xbd0e1a61u,
          "render-res setup words: %#x %#x %#x", word_at(0x6bb424), word_at(0x6bb428), word_at(0x6bb430));
    CHECK(word_at(0x6bb42c) == 0xf946c668u && word_at(0x6bb434) == 0x1e220120u && word_at(0x6bb438) == 0xbd0e1260u,
          "render-res kept words changed");
    CHECK(b_target(0x6b7178) == RENDER_RES_VENEER, "render-res sync branch at 0x6b7178: %#x", word_at(0x6b7178));
    check_unchanged(RENDER_RES_FROM + 8, RENDER_RES_FROM + RENDER_RES_SITES, "render-res sync neighbours");
    reg = 99;
    CHECK(adrp_page(RENDER_RES_VENEER, &reg) == DATA_PAGE && reg == 8, "render-res veneer adrp: %#x", word_at(RENDER_RES_VENEER));
    CHECK(b_target(RENDER_RES_VENEER + 60) == 0x6b717c, "render-res veneer returns to %#llx", (long long)b_target(RENDER_RES_VENEER + 60));

    /* Simulate 0x6bb420..0x6bb438 (loads d[0], d[1] from data+16, stores +0xe14/+0xe18, game's w9 -> +0xe10, sets bit 3) */
    memset(fake_renderer, 0, sizeof fake_renderer);
    r_set_f32(0xe14, d[0]); r_set_f32(0xe18, d[1]);
    r_set_f32(0xe10, with_canvas ? 2560.0f : 2048.0f);   /* deliberately start with 2560 when canvas is on: veneer must sync to 2048 */
    r_set_u32(0xdf0, 9u);

    if (!with_canvas) {
        /* TOTK_OUTPUT_RES=0: data+32 and data+48 are both 0; veneer leaves +0xe10 as the game's 2048 */
        check_render_res_step(2048, 1152, want_w, want_h, drs_scale, 1, 2048, "TOTK_OUTPUT_RES=0 first frame");
        check_render_res_step(2048, 1152, want_w, want_h, drs_scale, 0, 2048, "TOTK_OUTPUT_RES=0 steady frame");
        return;
    }
    /* Canvas on: own = 2048x1152 (data+48), request = 0 (data+32) */
    uint64_t own = (1152ULL << 32) | 2048ULL, req = 0;
    memcpy(m.base + DATA_PAGE + 32, &req, 8);
    memcpy(m.base + DATA_PAGE + 48, &own, 8);
    check_render_res_step(2048, 1152, want_w, want_h, drs_scale, 1, 2048, "startup sync 2560 -> 2048");
    check_render_res_step(2048, 1152, want_w, want_h, drs_scale, 0, 2048, "steady on 2048x1152");
    /* Live switch to 4K (3840x2160) */
    req = (2160ULL << 32) | 3840ULL; memcpy(m.base + DATA_PAGE + 32, &req, 8);
    check_render_res_step(3840, 2160, want_w, want_h, drs_scale, 1, 3840, "live switch to 4K");
    check_render_res_step(3840, 2160, want_w, want_h, drs_scale, 0, 3840, "steady on 4K");
    /* Live switch to 2K (2560x1440) */
    req = (1440ULL << 32) | 2560ULL; memcpy(m.base + DATA_PAGE + 32, &req, 8);
    check_render_res_step(2560, 1440, want_w, want_h, drs_scale, 1, 2560, "live switch to 2K");
    /* Live switch to 720p (1280x720) */
    req = (720ULL << 32) | 1280ULL; memcpy(m.base + DATA_PAGE + 32, &req, 8);
    check_render_res_step(1280, 720, want_w, want_h, drs_scale, 1, 1280, "live switch to 720p");
    /* Live switch to 5K (5120x2880) */
    req = (2880ULL << 32) | 5120ULL; memcpy(m.base + DATA_PAGE + 32, &req, 8);
    check_render_res_step(5120, 2880, want_w, want_h, drs_scale, 1, 5120, "live switch to 5K");
    /* Live switch back to game's own (request == 1 -> uses data+48 = 2048x1152) */
    req = 1; memcpy(m.base + DATA_PAGE + 32, &req, 8);
    check_render_res_step(2048, 1152, want_w, want_h, drs_scale, 1, 2048, "live switch back to own");
    check_render_res_step(2048, 1152, want_w, want_h, drs_scale, 0, 2048, "steady back on own");
}
/* The canvas veneers (tk2_canvas.h patch_canvas): the setter's entry main+0x6104c0, the game's "publish?" test
   main+0x60f0a0 and its publication main+0x60f344 go through them, each veneer's adrp names the data page, and every
   other word they rely on stays. What they do is run below (game_set_canvas, game_frame). */
static void check_canvas(void) {
    static const struct { uint64_t site, veneer; unsigned adrp_at, reg; uint64_t back, end; } V[] = {
        {0x6104c0, CANVAS_OWN, 12, 10, 0x6104c4, CANVAS_OWN + 24},
        {0x60f0a0, CANVAS_CHECK, 0, 9, 0x60f0a4, CANVAS_CHECK + 60},
        {0x60f344, CANVAS_PUBLISH, 0, 9, 0x60f34c, CANVAS_PUBLISH + 48},
    };
    for (unsigned i = 0; i < 3; i++) {
        unsigned reg = 99;
        CHECK(b_target(V[i].site) == (int64_t)V[i].veneer, "main+%#llx: %#x is not a B to its veneer", (unsigned long long)V[i].site, word_at(V[i].site));
        CHECK(adrp_page(V[i].veneer + V[i].adrp_at, &reg) == DATA_PAGE && reg == V[i].reg, "veneer at main+%#llx: adrp %#x",
              (unsigned long long)V[i].veneer, word_at(V[i].veneer + V[i].adrp_at));
        CHECK(b_target(V[i].end - 4) == (int64_t)V[i].back, "veneer at main+%#llx ends with a B to %#llx", (unsigned long long)V[i].veneer,
              (long long)b_target(V[i].end - 4));
        CHECK(empty(V[i].end, i < 2 ? V[i + 1].veneer : CANVAS_END), "a byte past the veneer at main+%#llx", (unsigned long long)V[i].veneer);
    }
    check_unchanged(CANVAS_FROM + CANVAS_BRANCHES, CANVAS_FROM + CANVAS_SITES, "canvas");
}

static uint64_t pack(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
static uint64_t page_u64(unsigned off) { uint64_t v; memcpy(&v, m.base + DATA_PAGE + off, 8); return v; }
static _Alignas(16) uint8_t display_config[0x600];   /* the game's display configuration (the graphics system's +0xd8) */
static _Alignas(16) uint32_t setter_arg[2];          /* what the game hands its setter in x1: {w, h} */

/* A small AArch64 interpreter for the canvas veneers: only the instructions they use, anything else fails the test. It
   runs from a veneer's first word until a B leaves the veneer block and gives that target (a main offset). Loads and
   stores reach only the data page, the display configuration and the setter's argument. */
typedef struct { uint64_t x[32]; int z; } Cpu;   /* x[31] reads as zero (xzr); the veneers use no sp */
static void cpu_fill(Cpu *c) { for (unsigned i = 0; i < 32; i++) c->x[i] = i < 31 ? 0x5a5a5a5a00000000ULL + i : 0; c->z = 0; }
static int mem_ok(uint64_t a, unsigned n) {
    const uintptr_t page = (uintptr_t)m.base + DATA_PAGE;
    return (a >= page && a + n <= page + 0x4000) || (a >= (uintptr_t)display_config && a + n <= (uintptr_t)display_config + sizeof display_config) ||
           (a >= (uintptr_t)setter_arg && a + n <= (uintptr_t)setter_arg + sizeof setter_arg);
}
static int bitmask32(uint32_t w, uint32_t *mask) {   /* a 32-bit logical immediate (N = 0) */
    unsigned n = w >> 22 & 1, immr = w >> 16 & 63, imms = w >> 10 & 63, not_imms = ~imms & 63;
    int len = -1;
    for (int i = 5; i >= 0; i--) if (not_imms >> i & 1) { len = i; break; }
    if (n || len < 1) return 0;
    unsigned esize = 1u << len, levels = esize - 1, sbits = imms & levels, r = immr & levels;
    if (sbits == levels) return 0;
    uint64_t emask = esize == 64 ? ~0ULL : (1ULL << esize) - 1, elem = (1ULL << (sbits + 1)) - 1;
    elem = (elem >> r | elem << (esize - r)) & emask;
    uint32_t out = 0;
    for (unsigned at = 0; at < 32; at += esize) out |= (uint32_t)(elem << at);
    *mask = out; return 1;
}
static int64_t run_veneer(Cpu *c, int64_t from) {
    uint64_t pc = (uintptr_t)m.base + (uint64_t)from;
    for (unsigned step = 0; step < 64; step++) {
        const uint64_t off = pc - (uintptr_t)m.base;
        if (off < CANVAS_OWN || off >= CANVAS_END) { CHECK(0, "a canvas veneer ran outside its block at main+%#llx", (unsigned long long)off); return -1; }
        const uint32_t w = word_at(off);
        const unsigned rd = w & 31, rn = w >> 5 & 31, rm = w >> 16 & 31;
        uint64_t next = pc + 4;
        if ((w & 0xfc000000u) == 0x14000000u) {                                   /* b */
            const int64_t to = b_target(off);
            if (to < CANVAS_OWN || to >= CANVAS_END) return to;
            next = (uintptr_t)m.base + (uint64_t)to;
        } else if ((w & 0x9f000000u) == 0x90000000u) {                            /* adrp */
            unsigned reg; c->x[rd] = (uintptr_t)m.base + (uint64_t)adrp_page(off, &reg);
        } else if ((w & 0xffc00000u) == 0x91000000u && rn != 31 && rd != 31) {    /* add xd, xn, #imm */
            c->x[rd] = c->x[rn] + (w >> 10 & 0xfff);
        } else if (((w & 0xffc00000u) == 0xf9400000u || (w & 0xffc00000u) == 0xf9000000u) && rn != 31) {   /* ldr / str x, [xn, #imm] */
            const uint64_t a = c->x[rn] + (uint64_t)(w >> 10 & 0xfff) * 8;
            if (!mem_ok(a, 8)) { CHECK(0, "a canvas veneer reached %#llx at main+%#llx", (unsigned long long)a, (unsigned long long)off); return -1; }
            if (w & 0x00400000u) { if (rd != 31) memcpy(&c->x[rd], (void *)(uintptr_t)a, 8); }
            else memcpy((void *)(uintptr_t)a, &c->x[rd], 8);
        } else if ((w & 0x7e000000u) == 0x34000000u || (w & 0x7e000000u) == 0x36000000u || (w & 0xff000010u) == 0x54000000u) {
            int bit; const int64_t to = cond_target(off, &bit);
            int take;
            if ((w & 0x7e000000u) == 0x34000000u) {                                /* cbz / cbnz */
                const uint64_t v = w >> 31 ? c->x[rd] : (uint32_t)c->x[rd];
                take = (w >> 24 & 1) ? v != 0 : v == 0;
            } else if ((w & 0x7e000000u) == 0x36000000u) {                         /* tbz / tbnz */
                take = (int)(c->x[rd] >> bit & 1) == (int)(w >> 24 & 1);
            } else {                                                               /* b.eq / b.ne */
                if ((w & 15) > 1) { CHECK(0, "condition %u at main+%#llx", w & 15, (unsigned long long)off); return -1; }
                take = (w & 15) ? !c->z : c->z;
            }
            if (take) next = (uintptr_t)m.base + (uint64_t)to;
        } else if ((w & 0xffc0001fu) == 0xf100001fu) {                            /* cmp xn, #imm */
            c->z = c->x[rn] == (w >> 10 & 0xfff);
        } else if ((w & 0xffe0fc1fu) == 0xeb00001fu) {                            /* cmp xn, xm */
            c->z = c->x[rn] == c->x[rm];
        } else if ((w & 0xff800000u) == 0x32000000u && rd != 31) {                /* orr wd, wn, #imm */
            uint32_t mask;
            if (!bitmask32(w, &mask)) { CHECK(0, "logical immediate %#x", w); return -1; }
            c->x[rd] = (uint32_t)c->x[rn] | mask;
        } else if ((w & 0xffe00000u) == 0xaa000000u) {                            /* orr xd, xn, xm, lsl #s (mov) */
            const uint64_t v = (rn == 31 ? 0 : c->x[rn]) | c->x[rm] << (w >> 10 & 63);
            if (rd != 31) c->x[rd] = v;
        } else if ((w & 0xffc0fc00u) == 0xd340fc00u) {                            /* lsr xd, xn, #s (ubfm, imms 63) */
            c->x[rd] = c->x[rn] >> (w >> 16 & 63);
        } else { CHECK(0, "an instruction the canvas veneers do not use: %#x at main+%#llx", w, (unsigned long long)off); return -1; }
        c->x[31] = 0;
        pc = next;
    }
    CHECK(0, "a canvas veneer ran 64 instructions from main+%#llx", (unsigned long long)from);
    return -1;
}
static void only_changed(const Cpu *before, const Cpu *after, uint32_t allowed, const char *what) {
    for (unsigned i = 0; i < 31; i++)
        if (!(allowed >> i & 1)) CHECK(before->x[i] == after->x[i], "%s changed x%u", what, i);
}

/* The game's side of its display configuration, as main+0x6104c0 and main+0x60f000 do it (the words SITES holds); each
   part goes through the veneer the patch put at its word, or runs the game's own word where there is none. */
static uint64_t cfg_u64(unsigned off) { uint64_t v; memcpy(&v, display_config + off, 8); return v; }
static void cfg_set(unsigned off, uint64_t v) { memcpy(display_config + off, &v, 8); }
static uint32_t cfg_flags(void) { uint32_t f; memcpy(&f, display_config + 8, 4); return f; }
static void cfg_flags_set(uint32_t f) { memcpy(display_config + 8, &f, 4); }
static uint32_t crop_w, crop_h;
static unsigned publications;

/* main+0x6104c0 (x0 the configuration, x1 -> {w, h}, w2 = 0: display 0), as its two callers call it. */
static void game_set_canvas(unsigned w, unsigned h) {
    setter_arg[0] = w; setter_arg[1] = h;
    if (b_target(0x6104c0) >= 0) {
        Cpu c; cpu_fill(&c);
        c.x[0] = (uintptr_t)display_config; c.x[1] = (uintptr_t)setter_arg; c.x[2] = 0;
        const Cpu before = c;
        CHECK(run_veneer(&c, b_target(0x6104c0)) == 0x6104c4, "the own veneer does not return to the setter");
        CHECK(c.x[8] == (uintptr_t)display_config + 0x10, "the own veneer's add x8, x0, #0x10: %#llx", (unsigned long long)c.x[8]);
        only_changed(&before, &c, 1u << 8 | 1u << 9 | 1u << 10, "the own veneer");
    }
    const uint64_t size = pack(w, h);
    if (cfg_u64(0x10) != size) { cfg_set(0x10, size); cfg_flags_set(cfg_flags() | 1u << 21); }   /* 0x6104d4..0x6104f4 */
}
/* One frame of main+0x60f000 from its "publish?" test on: main+0x60f0a0, the publication part (0x60f254, 0x60f0d0,
   0x60f0d4, 0x60f344 or the scaled output 0x60f400) and the crop it hands main+0x610404. */
static void game_frame(void) {
    uint32_t w8 = cfg_flags();
    int64_t next;
    if (b_target(0x60f0a0) >= 0) {
        Cpu c; cpu_fill(&c);
        c.x[8] = w8; c.x[19] = (uintptr_t)display_config;
        const Cpu before = c;
        next = run_veneer(&c, b_target(0x60f0a0));
        only_changed(&before, &c, 1u << 8 | 1u << 9 | 1u << 10 | 1u << 11, "the check veneer");
        CHECK((c.x[8] | 1u << 21) == (w8 | 1u << 21), "the check veneer changed flags other than bit 21: %#llx from %#x", (unsigned long long)c.x[8], w8);
        w8 = (uint32_t)c.x[8];
    } else next = w8 >> 21 & 1 ? 0x60f254 : 0x60f0a4;
    uint64_t x3; uint32_t w9;
    if (next == 0x60f254) {
        w9 = w8 & ~(1u << 21); cfg_flags_set(w9);
        CHECK(!(w8 >> 20 & 1), "the per-display path (bit 20) is not modelled");
        x3 = cfg_u64(0x10);
    } else { CHECK(next == 0x60f0a4, "the check veneer went to %#llx", (long long)next); x3 = 0; w9 = w8; }
    if (w9 >> 4 & 1) {   /* the scaled output: +0x518, past the publication veneer (it enters at 0x60f348) */
        x3 = cfg_u64(0x518); cfg_set(0x508, x3);
        crop_w = (uint32_t)x3; crop_h = (uint32_t)(x3 >> 32); publications++;
        return;
    }
    if (!(w8 >> 21 & 1)) return;
    uint64_t x4;
    if (b_target(0x60f344) >= 0) {
        Cpu c; cpu_fill(&c);
        c.x[3] = x3; c.x[19] = (uintptr_t)display_config;
        const Cpu before = c;
        CHECK(run_veneer(&c, b_target(0x60f344)) == 0x60f34c, "the publication veneer does not return to main+0x60f34c");
        only_changed(&before, &c, 1u << 3 | 1u << 4 | 1u << 9 | 1u << 10, "the publication veneer");
        x3 = c.x[3]; x4 = c.x[4];
        CHECK(cfg_u64(0x508) == x3, "published %#llx, crop %#llx", (unsigned long long)cfg_u64(0x508), (unsigned long long)x3);
    } else { x4 = x3 >> 32; cfg_set(0x508, x3); }
    crop_w = (uint32_t)x3; crop_h = (uint32_t)x4; publications++;
}
/* A frame, then what the game draws at (+0x10), publishes (+0x508) and crops to; a second frame publishes nothing. */
static void expect_frame(unsigned w, unsigned h, int publishes, const char *what) {
    const unsigned before = publications;
    game_frame();
    CHECK(publications == before + (unsigned)publishes, "%s: %u publications", what, publications - before);
    CHECK(cfg_u64(0x10) == pack(w, h), "%s: display 0 draws at %ux%u", what, (unsigned)cfg_u64(0x10), (unsigned)(cfg_u64(0x10) >> 32));
    if (publishes) CHECK(cfg_u64(0x508) == pack(w, h) && crop_w == w && crop_h == h, "%s: published %ux%u, crop %ux%u", what,
                         (unsigned)cfg_u64(0x508), (unsigned)(cfg_u64(0x508) >> 32), crop_w, crop_h);
    game_frame();
    CHECK(publications == before + (unsigned)publishes, "%s: the next frame published again", what);
}
static void expect_mode(int mode, unsigned own_w, unsigned own_h, const char *what) {
    unsigned w = 0, h = 0;
    CHECK(runtime_output_mode() == mode, "%s: mode %d, want %d", what, runtime_output_mode(), mode);
    CHECK(runtime_output_native(OUTPUT_MODE_OFF, &w, &h) && w == own_w && h == own_h, "%s: the game's own size %ux%u", what, w, h);
}

/* The settings panel's side (runtime.h) with the game running through the veneers: nothing before the game has set its
   canvas; then its own size, 720p, 2K and, with the 4K heap overlay, 4K, each with MetalFX where 1.4.3 has it, and the
   window's size up to the heaps'. Back to the game's own size after other sizes gives the size the game set (run
   r1-res gave the previous request, 3840x2160); a size the game sets itself later is followed when its own is picked
   and kept underneath a picked size. */
static void check_resolution(int big) {   /* 0: the game's own heaps; 1: the 3840x2160 heap overlay; 2: the 5120x2880 one (native 5K) */
    const int four_k = big >= 1, five_k = big == 2;
    unsigned w = 0, h = 0, mw = 0, mh = 0;
    CHECK(runtime_output_modes() == 0, "modes before the game set its canvas: %#x", runtime_output_modes());
    CHECK(!runtime_output_mode_set(OUTPUT_MODE_NATIVE) && !runtime_output_mode_set(OUTPUT_MODE_OFF), "a mode set before the game set its canvas");
    CHECK(page_u64(32) == 0, "a request before the game set its canvas");
    cfg_flags_set(0x2c43);   /* the flags of the field save (i4-canvas) */
    game_set_canvas(2048, 1152);   /* the configuration's start (main+0x94e320) */
    CHECK(page_u64(48) == pack(2048, 1152), "the game's own size on the data page: %#llx", (unsigned long long)page_u64(48));
    expect_frame(2048, 1152, 1, "the game publishes its own canvas");
    CHECK(runtime_output_size_current() == pack(2048, 1152), "current %#llx", (unsigned long long)runtime_output_size_current());
    expect_mode(OUTPUT_MODE_OFF, 2048, 1152, "nothing picked");
    const int want = 1 << OUTPUT_MODE_OFF | 1 << OUTPUT_MODE_METALFX | 1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_720P_METALFX |
                     1 << OUTPUT_MODE_NATIVE | 1 << OUTPUT_MODE_NATIVE_METALFX |
                     (four_k ? 1 << OUTPUT_MODE_NATIVE_4K | 1 << OUTPUT_MODE_4K_TO_5K_METALFX : 0) | (five_k ? 1 << OUTPUT_MODE_NATIVE_5K : 0);
    CHECK(runtime_output_modes() == want, "modes %#x, want %#x", runtime_output_modes(), want);

    CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE) && page_u64(32) == pack(2560, 1440) && !mfx_output_flag && !mfx_upscale_flag,
          "2K: request %#llx, MetalFX %d %d", (unsigned long long)page_u64(32), mfx_output_flag, mfx_upscale_flag);
    expect_frame(2560, 1440, 1, "2K");
    expect_mode(OUTPUT_MODE_NATIVE, 2048, 1152, "2K");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE_METALFX) && mfx_output_flag && mfx_upscale_flag, "2K + MetalFX: MetalFX %d %d",
          mfx_output_flag, mfx_upscale_flag);
    expect_frame(2560, 1440, 0, "2K + MetalFX");
    expect_mode(OUTPUT_MODE_NATIVE_METALFX, 2048, 1152, "2K + MetalFX");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_METALFX) && page_u64(32) == 1, "the game's own + MetalFX: request %#llx", (unsigned long long)page_u64(32));
    expect_frame(2048, 1152, 1, "the game's own + MetalFX");
    expect_mode(OUTPUT_MODE_METALFX, 2048, 1152, "the game's own + MetalFX");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_720P) && page_u64(32) == pack(1280, 720) && !mfx_output_flag, "720p");
    expect_frame(1280, 720, 1, "720p");
    expect_mode(OUTPUT_MODE_720P, 2048, 1152, "720p");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE_4K) == four_k, "4K offered: %d", !four_k);
    if (four_k) { expect_frame(3840, 2160, 1, "4K"); expect_mode(OUTPUT_MODE_NATIVE_4K, 2048, 1152, "4K"); }
    /* 4K + MetalFX to 5K (1.4.3's picture_4k_to_5k): the 4K canvas, MetalFX to a fixed 5120x2880, its window-scaler flags off */
    CHECK(runtime_output_mode_set(OUTPUT_MODE_4K_TO_5K_METALFX) == four_k, "4K to 5K offered: %d", !four_k);
    if (four_k) {
        CHECK(page_u64(32) == pack(3840, 2160) && mfx_target_flag == TARGET_5K && !mfx_output_flag && !mfx_upscale_flag,
              "4K to 5K: request %#llx, target %#x, MetalFX %d %d", (unsigned long long)page_u64(32), mfx_target_flag,
              mfx_output_flag, mfx_upscale_flag);
        expect_frame(3840, 2160, 0, "4K to 5K, the canvas already 4K");
        expect_mode(OUTPUT_MODE_4K_TO_5K_METALFX, 2048, 1152, "4K to 5K");
        CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE_4K) && !mfx_target_flag, "native 4K again: target %#x", mfx_target_flag);
        expect_mode(OUTPUT_MODE_NATIVE_4K, 2048, 1152, "native 4K after 4K to 5K");
        CHECK(runtime_output_mode_set(OUTPUT_MODE_4K_TO_5K_METALFX) && mfx_target_flag == TARGET_5K, "4K to 5K again");
    }
    CHECK(runtime_output_mode_set(OUTPUT_MODE_OFF) && page_u64(32) == 1 && !mfx_output_flag && !mfx_upscale_flag, "back to the game's own");
    expect_frame(2048, 1152, 1, "back to the game's own after other sizes (r1-res)");
    expect_mode(OUTPUT_MODE_OFF, 2048, 1152, "back to the game's own");
    CHECK(!mfx_target_flag, "the game's own after 4K to 5K: target %#x", mfx_target_flag);
    /* the swapchain is made 5120x2880 only with the 5K overlay, as 1.4.3's patch_output_res; else it stays the game's */
    if (five_k) CHECK(word_at(0xc0b22c) == 0xd2828008 && word_at(0xc0b230) == 0xf2c16808 && word_at(0xc0b234) == 0xf8014288,
                      "swapchain words %08x %08x", word_at(0xc0b22c), word_at(0xc0b230));
    else check_unchanged(SWAP_FROM, SWAP_FROM + SWAP_SITES, "the swapchain");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE_5K) == five_k, "native 5K offered: %d", !five_k);
    if (five_k) {
        CHECK(page_u64(32) == pack(5120, 2880) && !mfx_target_flag && !mfx_output_flag, "native 5K: request %#llx", (unsigned long long)page_u64(32));
        expect_frame(5120, 2880, 1, "native 5K");
        expect_mode(OUTPUT_MODE_NATIVE_5K, 2048, 1152, "native 5K");
        CHECK(runtime_output_mode_set(OUTPUT_MODE_OFF), "the game's own after native 5K");
        expect_frame(2048, 1152, 1, "the game's own after native 5K");
    }

    game_set_canvas(1920, 1080);   /* the game's mode change (main+0x60f2fc) while its own size is picked */
    expect_frame(1920, 1080, 1, "a size the game sets itself, its own picked");
    expect_mode(OUTPUT_MODE_OFF, 1920, 1080, "the game's new own size");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE), "2K again");
    expect_frame(2560, 1440, 1, "2K again");
    game_set_canvas(1920, 1080);   /* the same own size set again: the setter changes display 0 back, the pick stays */
    expect_frame(2560, 1440, 1, "the game's own size set again under 2K");
    expect_mode(OUTPUT_MODE_NATIVE, 1920, 1080, "2K over the game's own");
    game_set_canvas(2560, 1440);   /* the game's own size now equal to the pick: nothing to publish */
    expect_frame(2560, 1440, 0, "the game's own size equal to the pick");
    expect_mode(OUTPUT_MODE_NATIVE, 2560, 1440, "2K picked, the game's own the same size");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_OFF), "the game's own, now 2560x1440");
    expect_frame(2560, 1440, 0, "the game's own equal to what it draws");
    expect_mode(OUTPUT_MODE_OFF, 2560, 1440, "the game's own, 2560x1440");

    /* the scaled output (flags bit 4, main+0x60f400, relative to display 0): the game's own publication. Under a size
       already drawn at it stays, as without a pick; a pick made meanwhile comes once the bit is clear. */
    CHECK(runtime_output_mode_set(OUTPUT_MODE_720P), "720p before the scaled output");
    expect_frame(1280, 720, 1, "720p before the scaled output");
    cfg_set(0x518, pack(960, 540)); cfg_flags_set(cfg_flags() | 1u << 4);
    unsigned before = publications;
    game_frame();
    CHECK(publications == before + 1 && crop_w == 960 && crop_h == 540 && cfg_u64(0x10) == pack(1280, 720),
          "the scaled output: crop %ux%u, display 0 %#llx", crop_w, crop_h, (unsigned long long)cfg_u64(0x10));
    cfg_flags_set(cfg_flags() & ~(1u << 4));
    expect_frame(1280, 720, 0, "the game's scaled output under 720p");
    CHECK(crop_w == 960 && crop_h == 540, "the game's scaled output replaced: crop %ux%u", crop_w, crop_h);
    cfg_flags_set(cfg_flags() | 1u << 4);
    CHECK(runtime_output_mode_set(OUTPUT_MODE_NATIVE), "2K during the scaled output");
    before = publications;
    game_frame();
    CHECK(publications == before + 1 && crop_w == 960 && cfg_u64(0x10) == pack(1280, 720), "a pick during the scaled output went in");
    cfg_flags_set(cfg_flags() & ~(1u << 4));
    expect_frame(2560, 1440, 1, "2K once the scaled output is over");

    CHECK(runtime_output_canvas_max(&mw, &mh) && mw == (five_k ? 5120u : four_k ? 3840u : 2560u) && mh == (five_k ? 2880u : four_k ? 2160u : 1440u),
          "window canvas at most %ux%u", mw, mh);
    CHECK(runtime_output_canvas_set(1600, 900) && page_u64(32) == pack(1600, 900) && !mfx_output_flag, "the window's 1600x900");
    expect_frame(1600, 900, 1, "the window's 1600x900");
    CHECK(runtime_output_mode() == -1, "the window's 1600x900: mode %d", runtime_output_mode());
    CHECK(!runtime_output_canvas_set(mw + 16, mh) && !runtime_output_canvas_set(320, 180), "a canvas outside 640x360..%ux%u", mw, mh);
    CHECK(runtime_output_res(&w, &h) && w == mw && h == mh, "capacity %ux%u", w, h);
    const char *kib = getenv("TK2_TEST_EXTRA_KIB");   /* the overlay.json's extra_kib the test wrote */
    CHECK(runtime_output_res_extra_bytes() == (four_k ? strtoull(kib ? kib : "536576", NULL, 10) << 10 : 0), "pool grows by %llu bytes",
          (unsigned long long)runtime_output_res_extra_bytes());
}

/* TOTK_OUTPUT_RES=0: the game's own words run, and the panel offers nothing. */
static void check_no_canvas(void) {
    unsigned w = 0, h = 0;
    cfg_flags_set(0x2c43);
    game_set_canvas(2048, 1152);
    expect_frame(2048, 1152, 1, "the game's own words");
    CHECK(page_u64(48) == 0 && runtime_output_modes() == 0 && !runtime_output_res(&w, &h) && !runtime_output_canvas_max(&w, &h) &&
          runtime_output_res_extra_bytes() == 0 && !runtime_output_mode_set(OUTPUT_MODE_NATIVE), "TOTK_OUTPUT_RES=0 offers a resolution");
}

/* The aspect ratio's stubs (tk2_patches.h patch_aspect through aspect_patch.h, as 1.4.3's): each site is a B to its
   stub, which runs the game's own instruction, then while the data page's ratio (+56) is set puts that in its place
   (str x10 / adrp x10 to the data page / ldr w10 from +56 / cbz w10 past the fmov / fmov s<d>, w10 / ldr x10 back), and
   branches back past the site; the store two words on stays, and nothing is written after the four stubs (no Vert+
   without TOTK_ASPECT_VERT=1). want: the ratio expected on the page (0 = the game's own 16:9). Decoded here. */
#include "test_tk2_headlook.h"   /* the camera distance / VR head look (totk_vr_headlook.h) */
static float page_ratio(void) { float v; memcpy(&v, m.base + DATA_PAGE + ASPECT_RATIO, 4); return v; }
static void check_aspect(float want) {
    for (unsigned i = 0; i < ASPECT_BRANCHES; i++) {
        const uint64_t site = SITES[ASPECT_FROM + i].off, stub = ASPECT_STUBS + ASPECT_STUB_BYTES * i;
        const uint32_t ins = SITES[ASPECT_FROM + i].original, ldr = word_at(stub + 12), cbz = word_at(stub + 16);
        unsigned reg = 99;
        int bit;
        CHECK(b_target(site) == (int64_t)stub, "aspect site main+%#llx: %#x is not a B to its stub", (unsigned long long)site, word_at(site));
        CHECK(word_at(stub) == ins, "aspect stub %u: %#x is not the game's instruction %#x", i, word_at(stub), ins);
        CHECK(word_at(stub + 4) == 0xf81f0fea, "aspect stub %u: %#x is not str x10, [sp, #-16]!", i, word_at(stub + 4));
        CHECK(adrp_page(stub + 8, &reg) == DATA_PAGE && reg == 10, "aspect stub %u: adrp %#x", i, word_at(stub + 8));
        CHECK((ldr & 0xffc00000u) == 0xb9400000u && ((ldr >> 5) & 31) == 10 && (ldr & 31) == 10 && ((ldr >> 10) & 0xfff) * 4 == ASPECT_RATIO,
              "aspect stub %u: %#x is not ldr w10, [x10, #56]", i, ldr);
        CHECK((cbz & 0xff00001fu) == 0x3400000au && cond_target(stub + 16, &bit) == (int64_t)(stub + 24),
              "aspect stub %u: %#x is not cbz w10 past the fmov", i, cbz);
        CHECK(word_at(stub + 20) == (0x1e270000u | 10u << 5 | (ins & 31)), "aspect stub %u: %#x is not fmov s%u, w10", i, word_at(stub + 20), ins & 31);
        CHECK(word_at(stub + 24) == 0xf84107ea, "aspect stub %u: %#x is not ldr x10, [sp], #16", i, word_at(stub + 24));
        CHECK(b_target(stub + 28) == (int64_t)(site + 4), "aspect stub %u ends with a B to %#llx", i, (long long)b_target(stub + 28));
    }
    check_unchanged(ASPECT_FROM + ASPECT_BRANCHES, ASPECT_FROM + ASPECT_SITES, "aspect stores");
    /* then the Vert+ stubs' room (unused here) and the effects page's 404 bytes of stubs (test_tk2_effects.h) at +992 */
    CHECK(empty(ASPECT_STUBS + ASPECT_STUB_BYTES * ASPECT_BRANCHES, BLOCK + 992) && empty(BLOCK + 992 + 404, BLOCK + 1408) &&
          empty(BLOCK + 2048, HEADLOOK_V1), "a byte past the aspect stubs");   /* +1408: the button prompts' veneer, +1424: the physics steps' */
    CHECK(page_ratio() == want, "aspect ratio on the data page %g, want %g", page_ratio(), want);
}
/* The settings panel's ratios (runtime_aspect_set_ratio, settings_game.h), as on 1.4.3: Auto (PR #2280: the screen's
   shape in full screen, 16:9 in a window), 16:10, 21:9, 32:9 and a window's own shape (自适应窗口分辨率) go on the
   data page as they are, 16:9 puts 0 (the game's own), a ratio outside 0.5..8 is refused and changes nothing; the frame
   step, the canvas request and the game's own size beside it stay. */
static void check_aspect_ratios(void) {
    uint8_t before[ASPECT_RATIO];
    memcpy(before, m.base + DATA_PAGE, sizeof before);
    CHECK(runtime_aspect_auto_available() && !runtime_aspect_auto(), "GAME_TOTK2 starts on 16:9, Auto only offered");
    CHECK(near(runtime_aspect_ratio(), 16.0 / 9) && runtime_aspect_now() == 0 && runtime_aspect_start() == 0,
          "aspect at the start: ratio %g, now %g, start %g", runtime_aspect_ratio(), runtime_aspect_now(), runtime_aspect_start());
    runtime_aspect_view(1600, 1000); runtime_aspect_fullscreen(1);
    CHECK(page_ratio() == 0 && runtime_aspect_now() == 0, "nothing picked: full screen stays 16:9, not %g", page_ratio());
    runtime_aspect_fullscreen(0);
    CHECK(runtime_aspect_set_auto() == 1 && runtime_aspect_auto(), "Auto picked");
    /* Auto: in a window it stays 16:9 whatever the window's shape; in full screen it takes the screen's shape (and 0 on 16:9). */
    runtime_aspect_view(1600, 1000);
    CHECK(page_ratio() == 0 && runtime_aspect_now() == 0 && near(runtime_aspect_ratio(), 16.0 / 9), "Auto in a 16:10 window must stay 16:9");
    runtime_aspect_fullscreen(1);
    CHECK(near(page_ratio(), 1.6) && near(runtime_aspect_now(), 1.6) && near(runtime_aspect_ratio(), 1.6), "Auto in 16:10 full screen: %g", page_ratio());
    runtime_aspect_view(3024, 1964);   /* 14" MacBook Pro full panel around the notch */
    CHECK(near(page_ratio(), 3024.0 / 1964) && near(runtime_aspect_now(), 3024.0 / 1964), "Auto on notched panel: %g", page_ratio());
    runtime_aspect_view(1920, 1080);   /* 16:9 display: the game's own */
    CHECK(page_ratio() == 0 && runtime_aspect_now() == 0 && near(runtime_aspect_ratio(), 16.0 / 9), "Auto on 16:9 display: %g", page_ratio());
    runtime_aspect_view(1600, 1000);
    CHECK(near(page_ratio(), 1.6), "Auto back on 16:10 display: %g", page_ratio());
    runtime_aspect_fullscreen(0);
    CHECK(page_ratio() == 0 && runtime_aspect_now() == 0 && runtime_aspect_auto(), "Auto back to window: %g", page_ratio());
    static const double ratios[] = {16.0 / 10, 21.0 / 9, 32.0 / 9, 2311.0 / 1300, 2560.0 / 1080, 16.0 / 9};
    for (unsigned i = 0; i < sizeof ratios / sizeof *ratios; i++) {
        const float want = fabs(ratios[i] / (16.0 / 9) - 1) < 0.01 ? 0 : (float)ratios[i];
        CHECK(runtime_aspect_set_ratio((float)ratios[i]) == 1, "ratio %g refused", ratios[i]);
        CHECK(!runtime_aspect_auto(), "picking ratio %g leaves Auto", ratios[i]);
        CHECK(page_ratio() == want && runtime_aspect_now() == want, "ratio %g: page %g, now %g, want %g", ratios[i], page_ratio(), runtime_aspect_now(), want);
        CHECK(near(runtime_aspect_ratio(), want ? want : 16.0 / 9), "ratio %g: the panel reads %g", ratios[i], runtime_aspect_ratio());
    }
    /* Fixed 16:9 picked: entering full screen does not follow the screen. */
    runtime_aspect_fullscreen(1);
    CHECK(page_ratio() == 0 && !runtime_aspect_auto(), "fixed 16:9 in full screen changed: %g", page_ratio());
    CHECK(runtime_aspect_set_auto() == 1 && runtime_aspect_auto() && near(page_ratio(), 1.6), "set_auto in full screen: %g", page_ratio());
    runtime_aspect_fullscreen(0);
    CHECK(page_ratio() == 0 && runtime_aspect_auto(), "set_auto back to window: %g", page_ratio());
    CHECK(runtime_aspect_set_ratio(21.0f / 9) == 1 && runtime_aspect_set_ratio(0.3f) == 0 && runtime_aspect_set_ratio(9.0f) == 0 &&
          page_ratio() == 21.0f / 9, "an out-of-range ratio changed the page: %g", page_ratio());
    CHECK(!memcmp(before, m.base + DATA_PAGE, sizeof before), "an aspect ratio changed the data page below +56");
    runtime_aspect_set_ratio(16.0f / 9);
    CHECK(page_ratio() == 0, "back to 16:9: %g", page_ratio());
}

#include "test_tk2_effects.h"   /* the effects page's patches (effects_patch.h) */
#include "../games/totk/runtime/auto_attach_sites.h"
int runtime_front_game_input(void){return 0;}
int runtime_setting_word(const char *name,char *word,size_t size){(void)name;(void)word;(void)size;return 0;}
void runtime_setting_save(const char *name,const char *word,const char *what){(void)name;(void)word;(void)what;}
#include "test_tk2_prompts.h"   /* the button prompts' hook (prompt_cache.h) */

static void check_bench_cam(void) {
    CHECK(b_target(BENCH_CAM_SITE) == BENCH_CAM_STUB, "bench cam site: %#x", word_at(BENCH_CAM_SITE));
    CHECK(runtime_bench_cam == m.base + DATA_PAGE + 0x100, "runtime_bench_cam pointer mismatch");
    unsigned reg = 99;
    CHECK(word_at(BENCH_CAM_STUB) == 0xf81f0febu, "bench cam push x11: %#x", word_at(BENCH_CAM_STUB));
    CHECK(adrp_page(BENCH_CAM_STUB + 4, &reg) == DATA_PAGE && reg == 10, "bench cam data adrp: %#x", word_at(BENCH_CAM_STUB + 4));
    CHECK(word_at(BENCH_CAM_STUB + 8) == 0x9104014au && word_at(BENCH_CAM_STUB + 12) == 0xb940014bu, "bench cam block load");
    int bit = -1;
    CHECK(cond_target(BENCH_CAM_STUB + 16, &bit) == BENCH_CAM_STUB + 24 * 4, "bench cam cbz target");
    CHECK(word_at(BENCH_CAM_STUB + 24 * 4) == 0xf84107ebu, "bench cam pop x11: %#x", word_at(BENCH_CAM_STUB + 24 * 4));
    reg = 99;
    CHECK(adrp_page(BENCH_CAM_STUB + 25 * 4, &reg) == 0x3ab5000 && reg == 10, "bench cam replayed adrp: %#x", word_at(BENCH_CAM_STUB + 25 * 4));
    CHECK(b_target(BENCH_CAM_STUB + 26 * 4) == BENCH_CAM_SITE + 4, "bench cam branch back: %#llx", (long long)b_target(BENCH_CAM_STUB + 26 * 4));
    CHECK(empty(BENCH_CAM_STUB + BENCH_CAM_WORDS * 4, HEADLOOK_V1), "bench cam stub spills");
    for (unsigned i = 0; i < 112; i++) if (runtime_bench_cam[i]) { CHECK(0, "bench cam block not zeroed at +%u", i); break; }
}

/* The for-sale list: x21 (the link, null without one) is looked at before the call, and w0 = 0 leaves the same way. */
static void check_sale_list(void) {
    int bit;
    CHECK((word_at(0x21d8374) & 0xff00001fu) == (0xb4000000u | 21) && cond_target(0x21d8374, &bit) == 0x21d8504, "no link: cbz x21, main+0x21d8504: %#x", word_at(0x21d8374));
    CHECK(bl_target(0x21d8378) == 0x2be5be0, "the count's call: %#x", word_at(0x21d8378));
    CHECK((word_at(0x21d837c) & 0xff00001fu) == 0x34000000u && cond_target(0x21d837c, &bit) == 0x21d8504, "no items: cbz w0, main+0x21d8504: %#x", word_at(0x21d837c));
    check_unchanged(SALE_FROM + SALE_BRANCHES, SALE_FROM + SALE_SITES, "for-sale list");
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
    for(unsigned i=0;i<sizeof auto_attach_guards/sizeof *auto_attach_guards;i++)
        memcpy(m.base+auto_attach_guards[i].off,&auto_attach_guards[i].word,4);
    place_effect_words();
    place_prompt_words();
    place_mouse_camera_words();
    place_headlook_words();
    { uint32_t w = BENCH_CAM_WORD; memcpy(m.base + BENCH_CAM_SITE, &w, 4); }
    uint32_t odd = 0x1e201821;
    if (!strcmp(mode, "mismatch-step")) memcpy(m.base + 0x35845c, &odd, 4);
    if (!strcmp(mode, "mismatch-bounce")) memcpy(m.base + 0x44c518, &odd, 4);
    if (!strcmp(mode, "mismatch-fade")) memcpy(m.base + 0x9f6830, &odd, 4);
    if (!strcmp(mode, "mismatch-canvas")) memcpy(m.base + 0x60f260, &odd, 4);
    if (!strcmp(mode, "tail-in-use")) m.base[BLOCK + 40] = 1;
    if (!strcmp(mode, "canvas-tail-in-use")) m.base[CANVAS_PUBLISH + 20] = 1;
    if (!strcmp(mode, "mismatch-setter")) memcpy(m.base + 0x6104f4, &odd, 4);
    if (!strcmp(mode, "mismatch-swapchain")) memcpy(m.base + 0xc0b230, &odd, 4);
    if (!strcmp(mode, "mismatch-aspect")) memcpy(m.base + 0x208533c, &odd, 4);
    if (!strcmp(mode, "aspect-tail-in-use")) m.base[ASPECT_STUBS + 3 * ASPECT_STUB_BYTES + 8] = 1;
    if (!strcmp(mode, "mismatch-effects")) memcpy(m.base + EFFECT_SUN, &odd, 4);
    if (!strcmp(mode, "mismatch-lod")) memcpy(m.base + EFFECT_LOD[6] + 4, &odd, 4);
    if (!strcmp(mode, "effects-tail-in-use")) m.base[EFFECT_STUBS + 300] = 1;
    if (!strcmp(mode, "mismatch-prompt")) memcpy(m.base + PROMPT_CALLS[1], &odd, 4);
    if (!strcmp(mode, "prompt-tail-in-use")) m.base[PROMPT_VENEER + 12] = 1;
    if (!strcmp(mode, "mismatch-physics")) memcpy(m.base + 0x2a7e7ac, &odd, 4);
    if (!strcmp(mode, "physics-tail-in-use")) m.base[PHYSICS_VENEER + 9] = 1;
    if (!strcmp(mode, "mismatch-fixed-res")) memcpy(m.base + 0x6b8b8c, &odd, 4);
    if (!strcmp(mode, "mismatch-render-res")) memcpy(m.base + 0x6bb428, &odd, 4);
    if (!strcmp(mode, "mismatch-render-sync")) memcpy(m.base + 0x6b71f8, &odd, 4);
    if (!strcmp(mode, "render-res-tail-in-use")) m.base[RENDER_RES_VENEER + 12] = 1;
    if (!strcmp(mode, "mismatch-mouse")) memcpy(m.base + 0x8dd7cc, &odd, 4);
    if (!strcmp(mode, "mouse-tail-in-use")) m.base[MOUSE_VENEER + 12] = 1;
    if (!strcmp(mode, "mismatch-headlook")) memcpy(m.base + CAM_SITE, &odd, 4);
    if (!strcmp(mode, "headlook-tail-in-use")) m.base[HEADLOOK_V2 + 4] = 1;
    if (!strcmp(mode, "mismatch-sale")) memcpy(m.base + 0x21d837c, &odd, 4);
    if (!strcmp(mode, "mismatch-sale-count")) memcpy(m.base + 0x2be5be4, &odd, 4);
    if (!strcmp(mode, "mismatch-resource")) memcpy(m.base + 0xca7140, &odd, 4);
    if (!strcmp(mode, "mismatch-resource-callee")) memcpy(m.base + 0xca724c, &odd, 4);
    if (!strcmp(mode, "mismatch-bench-cam")) memcpy(m.base + BENCH_CAM_SITE, &odd, 4);
    if (!strcmp(mode, "bench-cam-tail-in-use")) m.base[BENCH_CAM_STUB + 12] = 1;
    /* sites: every word of main's text the patches check (the verified words this harness places, which every patch
       compares before it writes) or write, one "0x<offset>" a line: games/totk/scripts/tk2_runtime_sites.txt, the sites
       a code mod may not change (scripts/patch_sites.py). The caller names the 5K heap overlay, so every patch is in. */
    uint32_t *before = NULL;
    if (!strcmp(mode, "sites")) {
        before = malloc(TEXT_END);
        if (!before) return 2;
        memcpy(before, m.base, TEXT_END);
    }
    if (!strcmp(mode, "aspect-vr-hold")) {
        /* the tangent store before 0x6e0748 (str s0, [x20, #0xac]): lets aspect_vert_reg install the Vert+ stub */
        uint32_t str_tan = 0xbd00ae80; memcpy(m.base + 0x6e0744, &str_tan, 4);
        test_allow_vert_symbols = 1;
    }
    runtime_game_patches(&m);
    CHECK(runtime_auto_attach_available() && auto_attach_wrapped==2, "auto-attach callbacks not installed exactly once");
    CHECK(bl_target(0x1da18e0)==BLOCK+1760 && bl_target(0xe53284)==BLOCK+1760+224, "auto-attach call targets");
    if (before) {
        for (uint64_t off = 0; off < TEXT_END; off += 4)
            if (before[off / 4] || word_at(off) != before[off / 4]) printf("%#llx\n", (unsigned long long)off);
        free(before);
        return 0;
    }

    if (!strcmp(mode, "as-shipped")) {
        /* the aspect stubs stay in, as on 1.4.3: with no ratio picked they keep the game's own value */
        check_unchanged(0, ASPECT_FROM, "as shipped");
        check_no_physics_steps("as shipped");
        check_no_fixed_res("as shipped");
        check_no_render_res("as shipped");
        CHECK(empty(FILE_SIZE, ASPECT_STUBS), "the patch-area tail was written");
        check_aspect(0);
        runtime_frame_step_update(1000000000ULL); runtime_frame_step_update(1010000000ULL);
        float v[3]; data_floats(v);
        CHECK(v[0] == 0 && v[1] == 0 && v[2] == 0, "the data page was written");
    } else if (!strcmp(mode, "realtime-only")) {
        check_frame_step();
        check_unchanged(STEP_SITES, CANVAS_FROM, "TOTK_HIGHFPS_FIX=0");
        CHECK(empty(BLOCK, CANVAS_OWN), "TOTK_HIGHFPS_FIX=0 wrote the high-FPS veneers");
        check_no_physics_steps("TOTK_HIGHFPS_FIX=0");
        check_canvas();
        check_fixed_res();
        check_no_render_res("TOTK_HIGHFPS_FIX=0");
        check_aspect(0);
    } else if (!strcmp(mode, "no-fade")) {
        check_frame_step();
        check_bounce();
        check_unchanged(STEP_SITES + BOUNCE_SITES, CANVAS_FROM, "TOTK_FADE_FIX=0");
        CHECK(empty(FADE_VENEER, CANVAS_OWN), "TOTK_FADE_FIX=0 wrote the fade veneer");
        check_physics_steps();
        check_canvas();
        check_fixed_res();
        check_no_render_res("TOTK_FADE_FIX=0");
        check_aspect(0);
    } else if (!strcmp(mode, "no-canvas")) {
        check_frame_step();
        check_bounce();
        check_fade();
        check_unchanged(CANVAS_FROM, ASPECT_FROM, "TOTK_OUTPUT_RES=0");
        CHECK(empty(CANVAS_OWN, ASPECT_STUBS), "TOTK_OUTPUT_RES=0 wrote the canvas veneers");
        check_no_canvas();
        check_fixed_res();
        check_no_render_res("TOTK_OUTPUT_RES=0");
        check_aspect(0);
        check_aspect_ratios();
    } else if (!strcmp(mode, "no-fixed-res")) {
        check_frame_step();
        check_no_fixed_res("TOTK_FIXED_RES=0");
        check_no_render_res("TOTK_FIXED_RES=0");
    } else if (!strcmp(mode, "render-res")) {
        check_frame_step();
        check_fixed_res();
        check_render_res_quantization();
        check_render_res(1280, 720, 1, 1.0f);
    } else if (!strcmp(mode, "render-res-1664")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(1664, 936, 1, 1.0f);
    } else if (!strcmp(mode, "render-res-2688")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(2688, 1512, 1, 1.0f);
    } else if (!strcmp(mode, "render-res-3328")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(3328, 1872, 1, 1.0f);
    } else if (!strcmp(mode, "render-res-no-canvas")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(1280, 720, 0, 1.0f);
    } else if (!strcmp(mode, "render-res-no-canvas-2k")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(2560, 1440, 0, 1.0f);
    } else if (!strcmp(mode, "render-res-4k")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(3840, 2160, 1, 1.0f);
    } else if (!strcmp(mode, "render-res-5k")) {
        check_frame_step();
        check_fixed_res();
        check_render_res(5120, 2880, 1, 1.0f);
    } else if (!strcmp(mode, "render-res-drs")) {
        check_frame_step();
        check_no_fixed_res("TOTK_FIXED_RES=0 with TOTK_RENDER_RES");
        check_render_res(1280, 720, 1, 0.8f);
    } else if (!strcmp(mode, "render-res-vr")) {
        check_frame_step();
        check_fixed_res();
        check_no_render_res("VR active");
    } else if (!strcmp(mode, "aspect-start")) {
        check_canvas();
        check_fixed_res();
        check_no_render_res("aspect-start");
        check_aspect(21.0f / 9);
        CHECK(!runtime_aspect_auto() && near(runtime_aspect_start(), 21.0 / 9) && near(runtime_aspect_ratio(), 21.0 / 9) && runtime_aspect_now() == 21.0f / 9,
              "TOTK_ASPECT=21:9: auto %d, start %g, ratio %g, now %g", runtime_aspect_auto(), runtime_aspect_start(), runtime_aspect_ratio(), runtime_aspect_now());
        CHECK(runtime_aspect_set_ratio(1.6f) == 1 && near(runtime_aspect_start(), 21.0 / 9),
              "picking another ratio overwrote runtime_aspect_start(): %g", runtime_aspect_start());
    } else if (!strcmp(mode, "aspect-zero")) {
        check_canvas();
        check_aspect(0);
        CHECK(!runtime_aspect_auto() && runtime_aspect_start() == 0 && runtime_aspect_now() == 0,
              "TOTK_ASPECT=0 starts in 16:9: auto %d", runtime_aspect_auto());
        runtime_aspect_view(1600, 1000); runtime_aspect_fullscreen(1);
        CHECK(page_ratio() == 0 && runtime_aspect_now() == 0, "TOTK_ASPECT=0 stays 16:9 in full screen: %g", page_ratio());
    } else if (!strcmp(mode, "aspect-vr-hold")) {
        /* VR (runtime_aspect_vr) holds the slot across Auto's screen / full-screen changes; 0 gives it back to Auto. */
        extern int runtime_aspect_vr(float a, float k);
        float vert_val = 0;
        CHECK(runtime_aspect_set_auto() == 1 && runtime_aspect_auto(), "VR hold starts with Auto");
        CHECK(runtime_aspect_vr(0.95f, -1.1f) == 1, "runtime_aspect_vr refused");
        runtime_aspect_view(1600, 1000); runtime_aspect_fullscreen(1);
        memcpy(&vert_val, m.base + DATA_PAGE + 60, 4);
        CHECK(near(page_ratio(), 0.95) && near(vert_val, -1.1), "Auto overwrote VR slot: ratio %g, vert %g", page_ratio(), vert_val);
        CHECK(runtime_aspect_vr(0, 0) == 1, "runtime_aspect_vr(0, 0) refused");
        CHECK(near(page_ratio(), 1.6) && runtime_aspect_auto(), "Auto did not reclaim slot after VR: %g", page_ratio());
    } else if (!strcmp(mode, "resource")) {
        /* TOTK_RESOURCE_EXTRA_MB=1024: 0x43400000 + 1024 MiB = 0x83400000 -> mov w4, #0x83400000 (0x52b06804) */
        CHECK(word_at(0xca7140) == 0x52b06804u, "resource memory word: %#x", word_at(0xca7140));
        CHECK(word_at(0xca714c) == 0x94000033u && word_at(0xca724c) == 0xaa0403f3u, "resource memory guard words changed");
    } else if (!strcmp(mode, "bench-cam")) {
        check_bench_cam();
        check_headlook_words();
    } else {
        check_frame_step();
        check_bounce();
        check_fade();
        check_physics_steps();
        check_unchanged(RESOURCE_FROM, RESOURCE_FROM + RESOURCE_SITES, "resource memory without mods");
        check_sale_list();
        check_canvas();
        check_fixed_res();
        check_no_render_res(mode);
        check_resolution(!strcmp(mode, "overlay5k") ? 2 : !strcmp(mode, "overlay"));
        check_aspect(0);
        check_aspect_ratios();
        check_effects();
        check_prompts();
        CHECK(word_at(BENCH_CAM_SITE) == BENCH_CAM_WORD && !runtime_bench_cam, "bench cam must stay off without TOTK_SURVEY=1");
        if (!strcmp(mode, "mismatch-headlook") || !strcmp(mode, "headlook-tail-in-use") || !strcmp(mode, "no-headlook")) {
            /* switched off, the game's code as it was (the panel's row left out) */
            CHECK(word_at(CAM_SITE) == (!strcmp(mode, "mismatch-headlook") ? odd : HEADLOOK_WORDS[0].word) &&
                  word_at(CAM_SETTER) == HEADLOOK_WORDS[2].word, "a refused head look wrote the game's code");
            CHECK(!runtime_camera_distance_available(), "a refused head look left the camera distance row on");
        } else {
            check_headlook_words();
            check_headlook_run();
        }
    }
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
