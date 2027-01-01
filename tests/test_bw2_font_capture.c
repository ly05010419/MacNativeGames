/* Native ARM64 verification probe for Breath of the Wild NS2 (GAME_BOTW2) high-res font rasterization
   and UI capture texture scaling (games/totk/runtime/bw2_font_capture.h via game_patches_ns2.c).
   Compiles without any game files against a synthetic NS2 main image and runs the patched ARM64 code
   natively: 1440p passthrough, 4K (1.5x font / 3.0x capture), 5K (2.0x font w/ u8 clamp / 4.0x capture),
   typewriter speed conservation, TOTK_FONT_RES=0 / TOTK_CAPTURE_RES=0 switches, retail word mismatch and
   occupied veneer/data-page rejection, and Track 5 tail isolation (1280..1535). */
#include "runtime.h"
#include "game_patches.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Verified NS2 main layout (same as tests/test_bw2_patches.c). */
enum {
    FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000,
    KEY_OFF = 0x1fa0000, PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000,
    BLOCK = 0x23178b0, FONT_TYPING_OFF = 976, CAPTURE_OFF = 1088, FONT_TABLE_OFF = 0x1000,
    FONT_TABLE_N = 3072, BR_X28 = 0xd61f0380,
};

typedef struct { uint32_t off, word; } SiteWord;

/* Base sites required by bw2_patches() (realtime/mouse disabled by caller via env). */
static const SiteWord BASE_SITES[] = {
    /* canvas + heaps (bw2_canvas.h) */
    {0xf3da48, 0xd2a8a408}, {0xf3da4c, 0x910003e2}, {0xf3da50, 0x2a1f03e1}, {0xf3da54, 0xf2e8a408}, {0xf3da58, 0xf9090a68},
    {0xf3da5c, 0xd2814008}, {0xf3da60, 0xf2c0b408}, {0xf3da64, 0xf90003e8}, {0xf3da68, 0x90007f48}, {0xf3da6c, 0x913d0108},
    {0xf3da70, 0xf9400100}, {0xf3da74, 0x97f7bcd0}, {0xf3da78, 0xf0007a88}, {0xf3da7c, 0x2a1f03e1}, {0xf3da80, 0xf9450908},
    {0xf3da84, 0x2a1f03e2}, {0xf3da88, 0x52814003}, {0xf3da8c, 0xf9400100}, {0xf3da90, 0x5280b404}, {0xf3da94, 0x97f05868},
    {0xd2cdc0, 0xb9400048}, {0xd2cdc4, 0xb904c008},
    {0x8f9974, 0xd2814009}, {0x8f9980, 0xf2c0b409}, {0x8f99a8, 0xd2814009}, {0x8f99b4, 0xf2c0b409},
    {0xf39104, 0xd2814009}, {0xf39110, 0xf2c0b409},
    {0x8f990c, 0xd281e009}, {0x8f9918, 0xf2c10e09}, {0x8f9940, 0xd281e009}, {0x8f994c, 0xf2c10e09},
    {0xf38f4c, 0x52a3980a}, {0x8f9530, 0x52a18000}, {0x8f9194, 0xd2a53008}, {0x8f919c, 0xf2c00048},
    {0x1220, 0xd2a5b000}, {0x1224, 0xf2c00040},
    /* aspect + pouch + fov */
    {0xdb6de0, 0x39006276}, {0xdb6de4, 0xbd00ca60}, {0xdb6de8, 0xbd407680}, {0xdb6dec, 0x97f6d911}, {0xb6d248, 0xbd00a000},
    {0xdb6df0, 0xbd406e80}, {0xdb6df4, 0x39006276}, {0xdb6df8, 0xbd00aa60}, {0xdb6dfc, 0xbd407280}, {0xdb6e00, 0x39006276},
    {0xdb6e04, 0xbd00ae60}, {0xdb6e08, 0x2d4806a0}, {0xdb6e0c, 0x2d470ea2}, {0xdb6e10, 0x39006276}, {0xdb6e14, 0x1e233821},
    {0xdb6e18, 0x1e223800}, {0xdb6e1c, 0x1e211800}, {0xdb6e20, 0xbd00c260},
    {0x9e768c, 0x9406172e}, {0x9eac98, 0xa94a2269}, {0x9eac9c, 0xbd407920}, {0x9eaca0, 0xbd00b500}, {0x9eaca4, 0xbd407d20},
    {0x9eacac, 0x39002109}, {0x9eacb0, 0xbd00b900}, {0x9eacb4, 0xa94a0268}, {0x9eacbc, 0xbd407500}, {0x9eacc8, 0x1406095a},
};

/* Verified bw2_font_capture.h .text words (plus neighboring instructions executed by native probes). */
static const SiteWord FONT_TEXT_SITES[] = {
    /* scfont heap + language lookup */
    {0x1290048, 0x52970a20}, {0x1290060, 0x72a051c0}, {0x12900d4, 0x510036e8},
    {0x12900f0, 0xf0002b69}, {0x12900f4, 0x91340129}, {0x12900f8, 0xb8a8d928}, {0x12900fc, 0x8b080128},
    /* TextureCache 4096x8192 */
    {0x1290770, 0xd2820009}, {0x1290778, 0xf2c40009}, {0x1290780, 0xf9000269},
    /* font ref reader (0x12963d0..0x1296434) */
    {0x12963d0, 0x90005ca8}, {0x12963d4, 0x912e2108}, {0x12963d8, 0xbd410260}, {0x12963dc, 0x8b091108},
    {0x12963e0, 0xaa1403e0}, {0x12963e4, 0x2d410901}, {0x12963e8, 0xf9400288}, {0x12963ec, 0xf9401108},
    {0x12963f0, 0x5e21d821}, {0x12963f4, 0x1e211808}, {0x12963f8, 0x5e21d841}, {0x12963fc, 0xbd410660},
    {0x1296400, 0x1e211809}, {0x1296404, 0xd63f0100}, {0x1296408, 0x1e220000}, {0x129640c, 0xaa1403e0},
    {0x1296410, 0x1e200900}, {0x1296414, 0xbd001ba0}, {0x1296418, 0xf9400288}, {0x129641c, 0xf9401508},
    {0x1296420, 0xd63f0100}, {0x1296424, 0x1e220000}, {0x1296428, 0x910063a1}, {0x129642c, 0xaa1303e0},
    {0x1296430, 0x1e200920}, {0x1296434, 0xbd001fa0},
    /* typewriter (0xc11750..0xc1177c, 0xc11a20..0xc11a48) + setSpeed (0xc12064) + TextBox::GetFont (0x340a0..0x340a4) */
    {0xc116fc, 0xaa0003f3}, {0xc11724, 0xf9401660}, {0xc11750, 0x7940ba62},
    {0xc11754, 0x7940b275}, {0xc11758, 0x6b15005f}, {0xc1175c, 0x540037a9},
    {0xc11760, 0xbd404261}, {0xc11764, 0x1e2e1009}, {0xc11768, 0x9101a278}, {0xc1176c, 0xbd405662},
    {0xc11770, 0x91019279}, {0xc11774, 0x1f000820}, {0xc11778, 0xbd404a6a}, {0xc1177c, 0xbd005660},
    {0xc11a20, 0x97d089a0}, {0xc11a24, 0xf9400008}, {0xc11a28, 0x2a1403e1}, {0xc11a2c, 0xf9404108},
    {0xc11a30, 0xd63f0100}, {0xc11a34, 0x1e220000}, {0xc11a38, 0x2a1f03fc}, {0xc11a3c, 0xf9401668},
    {0xc11a40, 0xbd410d01}, {0xc11a44, 0x1e202820}, {0xc11a48, 0x1e20290a},
    {0xc12064, 0x1e202800}, {0x340a0, 0xf9407c00}, {0x340a4, 0xd65f03c0},
};

static const SiteWord CAPTURE_TEXT_SITES[] = {
    {0xc15f14, 0x2d4a2269}, {0xc15f48, 0x1e200929}, {0xc15f50, 0x1e202128}, {0xc15f54, 0x1e3c1000},
    {0xc15fac, 0x1e380044}, {0xc15fb0, 0x1e380005},
    {0xc16854, 0x2d4a2408}, {0xc1686c, 0xaa0003f8}, {0xc168b4, 0x1e20412a}, {0xc168b8, 0x1e20410b},
    {0xc168c0, 0x36200188}, {0xc16900, 0x1e390164}, {0xc16914, 0x1e390145},
};

static const SiteWord FONT_DATA_SITES[] = {
    /* .rodata rel table */
    {0x17ffd00, 0x00629818}, {0x17ffd04, 0x00629858}, {0x17ffd08, 0x00629898},
    {0x17ffd0c, 0x00629818}, {0x17ffd10, 0x006298d8},
    /* 4 CJK font tables */
    {0x1e29520, 160}, {0x1e29524, 0}, {0x1e29530, 36}, {0x1e29534, 1}, {0x1e29540, 40}, {0x1e29544, 2}, {0x1e29550, 60}, {0x1e29554, 3},
    {0x1e29560, 160}, {0x1e29564, 0}, {0x1e29570, 36}, {0x1e29574, 1}, {0x1e29580, 40}, {0x1e29584, 2}, {0x1e29590, 60}, {0x1e29594, 3},
    {0x1e295a0, 160}, {0x1e295a4, 0}, {0x1e295b0, 36}, {0x1e295b4, 1}, {0x1e295c0, 40}, {0x1e295c4, 2}, {0x1e295d0, 60}, {0x1e295d4, 3},
    {0x1e295e0, 160}, {0x1e295e4, 0}, {0x1e295f0, 36}, {0x1e295f4, 1}, {0x1e29600, 40}, {0x1e29604, 2}, {0x1e29610, 60}, {0x1e29614, 3},
    /* 1x reference table */
    {0x1e2ab90, 31}, {0x1e2ab94, 39}, {0x1e2aba0, 24}, {0x1e2aba4, 30},
    {0x1e2abb0, 19}, {0x1e2abb4, 22}, {0x1e2abc0, 92}, {0x1e2abc4, 110},
};

static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static float float_at(uint64_t off) { float v; memcpy(&v, m.base + off, 4); return v; }
static void put(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }
static int near_to(float a, float b) { return fabsf(a - b) <= 1e-5f * fmaxf(1.0f, fabsf(b)); }

/* Native ARM64 execution harness: enters main+from, returns at br x28 placed at main+to. */
typedef struct {
    uint64_t x[29];
    float s[12];
    uint64_t nzcv;
    uint64_t fp;   /* optional x29 frame base when non-zero (restored on return) */
} Regs;

extern void enter(Regs *r, void *at);
__asm__(
    ".text\n.p2align 2\n.globl _enter\n_enter:\n"
    "  stp x29, x30, [sp, #-208]!\n"
    "  stp x19, x20, [sp, #16]\n"
    "  stp x21, x22, [sp, #32]\n"
    "  stp x23, x24, [sp, #48]\n"
    "  stp x25, x26, [sp, #64]\n"
    "  stp x27, x28, [sp, #80]\n"
    "  stp d8,  d9,  [sp, #96]\n"
    "  stp d10, d11, [sp, #112]\n"
    "  str x0,  [sp, #128]\n"
    "  mov x16, x1\n"
    "  mov x17, x0\n"
    "  add x14, x17, #232\n"
    "  ldp s0,  s1,  [x14, #0]\n"
    "  ldp s2,  s3,  [x14, #8]\n"
    "  ldp s8,  s9,  [x14, #32]\n"
    "  ldp s10, s11, [x14, #40]\n"
    "  ldr x12, [x14, #48]\n"
    "  msr nzcv, x12\n"
    "  ldr x12, [x14, #56]\n"
    "  cbz x12, 0f\n"
    "  mov x29, x12\n"
    "0:\n"
    "  ldr x0,  [x17, #0]\n"
    "  ldr x2,  [x17, #16]\n"
    "  ldr x9,  [x17, #72]\n"
    "  ldp x19, x20, [x17, #152]\n"
    "  ldp x24, x25, [x17, #192]\n"
    "  adr x28, 1f\n"
    "  sub sp, sp, #64\n"
    "  blr x16\n"
    "1:\n"
    "  add sp, sp, #64\n"
    "  ldr x17, [sp, #128]\n"
    "  add x14, x17, #232\n"
    "  stp s0,  s1,  [x14, #0]\n"
    "  stp s2,  s3,  [x14, #8]\n"
    "  stp s8,  s9,  [x14, #32]\n"
    "  stp s10, s11, [x14, #40]\n"
    "  mrs x12, nzcv\n"
    "  str x12, [x14, #48]\n"
    "  str x2,  [x17, #16]\n"
    "  ldp x19, x20, [sp, #16]\n"
    "  ldp x21, x22, [sp, #32]\n"
    "  ldp x23, x24, [sp, #48]\n"
    "  ldp x25, x26, [sp, #64]\n"
    "  ldp x27, x28, [sp, #80]\n"
    "  ldp d8,  d9,  [sp, #96]\n"
    "  ldp d10, d11, [sp, #112]\n"
    "  ldp x29, x30, [sp], #208\n"
    "  ret\n"
);

static void code_runs(int on) {
    mprotect(m.base, DATA_PAGE, PROT_READ | PROT_WRITE);
    if (!on) return;
    if (mprotect(m.base, (TEXT_END + 0x3fff) & ~0x3fff, PROT_READ | PROT_EXEC) ||
        mprotect(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF, PROT_READ | PROT_EXEC)) {
        perror("mprotect");
        exit(4);
    }
    sys_icache_invalidate(m.base, (TEXT_END + 0x3fff) & ~0x3fff);
    sys_icache_invalidate(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF);
}

static void run(uint64_t from, uint64_t to, Regs *r) {
    const uint32_t was = word_at(to);
    code_runs(0); put(to, BR_X28);
    code_runs(1); enter(r, m.base + from);
    code_runs(0); put(to, was);
}

/* Fake Font object: vtable +0x20 GetWidth, +0x28 GetHeight, +0x80 GetCharWidth. */
typedef struct { void **vtable; uint32_t width, height; } FakeFont;
static uint32_t fake_get_width(FakeFont *f) { return f->width; }
static uint32_t fake_get_height(FakeFont *f) { return f->height; }
static uint32_t fake_get_char_width(FakeFont *f, uint32_t ch) { (void)ch; return f->width; }

/* Retail ScalableFont::Initialize (main+0x23084..0x230a0): height = (int32_t)(height_ratio * size + 0.5f). */
static uint32_t retail_scalable_height(uint32_t size, float height_ratio) {
    return (uint32_t)(int32_t)fmaf(height_ratio, (float)size, 0.5f);
}

/* Simulate a full multi-glyph typewriter reveal loop executing the real 0xc11750..0xc11780 (budget step)
   and 0xc11a20..0xc11a4c (GetCharWidth + mCharSpace per-glyph advance) instructions natively.
   Returns total frames needed to reveal n_chars full-width glyphs and mixes every glyph's reveal frame into *hash. */
static unsigned simulate_reveal_frames(uint32_t font_w, float char_space, float base_speed, float step,
                                       unsigned n_chars, uint64_t *hash) {
    uint8_t textbox[0x120]; memset(textbox, 0, sizeof textbox);
    uint8_t tw[0x80]; memset(tw, 0, sizeof tw);
    void *vt[20] = {0};
    vt[4] = (void *)fake_get_width;       /* vtable +0x20 */
    vt[5] = (void *)fake_get_height;      /* vtable +0x28 */
    vt[16] = (void *)fake_get_char_width; /* vtable +0x80 */
    FakeFont ff = {.vtable = vt, .width = font_w, .height = font_w};
    uint64_t tb_ptr = (uintptr_t)textbox, font_ptr = (uintptr_t)&ff;
    memcpy(tw + 0x28, &tb_ptr, 8);
    memcpy(textbox + 0xf8, &font_ptr, 8);
    memcpy(textbox + 0x10c, &char_space, 4);
    uint16_t char_count = (uint16_t)n_chars;
    memcpy(tw + 0x5c, &char_count, 2);
    memcpy(tw + 0x40, &base_speed, 4);

    const uint32_t w_upd = word_at(0xc11780), w_a1 = word_at(0xc11a38), w_a2 = word_at(0xc11a4c);
    code_runs(0);
    put(0xc11780, BR_X28); put(0xc11a38, BR_X28); put(0xc11a4c, BR_X28);
    code_runs(1);

    float budget = 0.0f, next_threshold = 0.0f;
    memcpy(tw + 0x54, &budget, 4);
    unsigned revealed = 0, frame = 0;
    uint64_t h = 1469598103934665603ULL;
    while (revealed < n_chars && frame < 10000) {
        frame++;
        Regs ru; memset(&ru, 0, sizeof ru);
        ru.x[19] = (uintptr_t)tw;
        ru.s[0] = step;
        enter(&ru, m.base + 0xc11750);
        memcpy(&budget, tw + 0x54, 4);
        while (revealed < n_chars) {
            Regs ra; memset(&ra, 0, sizeof ra);
            ra.x[0] = (uintptr_t)textbox;
            ra.x[19] = (uintptr_t)tw;
            ra.x[20] = 0x3042; /* full-width CJK char */
            ra.s[8] = next_threshold;
            /* 0xc11a38 clears w28 (our harness's return register), so step across it cleanly. */
            enter(&ra, m.base + 0xc11a20);
            enter(&ra, m.base + 0xc11a3c);
            float thresh = ra.s[10];
            if (budget > thresh) {
                next_threshold = thresh;
                revealed++;
                h = (h ^ frame) * 1099511628211ULL;
            } else {
                break;
            }
        }
    }
    code_runs(0);
    put(0xc11780, w_upd); put(0xc11a38, w_a1); put(0xc11a4c, w_a2);
    if (hash) *hash = h;
    return frame;
}

static void report_reveal_timing(const char *tag, const uint32_t widths[4]) {
    const float spaces[2] = {2.0f, 0.0f};
    /* Realistic non-integer-tie speed (31.4f at 60 fps step 0.5) so float32 ULP rounding never lands on
       an exact integer budget == threshold boundary; over 64 chars, uncompensated 60->120 with +2 spacing
       would drift by >4 frames (1.64%), whereas compensated reveal matches 1440p on every single glyph. */
    const float speed = 31.4f, step = 0.5f;
    for (int si = 0; si < 2; si++) {
        printf("reveal %s space=%.0f:", tag, spaces[si]);
        for (int f = 0; f < 4; f++) {
            uint64_t h = 0;
            unsigned frames = simulate_reveal_frames(widths[f], spaces[si], speed, step, 64, &h);
            printf(" f%d=%u/%016llx", f, frames, (unsigned long long)h);
        }
        printf("\n");
    }
}

static void verify_track5_tail_untouched(void) {
    /* Track 5 reserves 1280..1535; our veneers end at 1088 + 33*4 = 1220 <= 1264. */
    for (unsigned off = 1220; off < 1872; off++) {
        if (m.base[BLOCK + off] != 0) {
            CHECK(0, "veneer tail byte +%u is %#x (must stay 0 for Track 5)", off, m.base[BLOCK + off]);
            return;
        }
    }
}

static void verify_font_untouched(void) {
    for (unsigned i = 0; i < sizeof FONT_TEXT_SITES / sizeof *FONT_TEXT_SITES; i++)
        CHECK(word_at(FONT_TEXT_SITES[i].off) == FONT_TEXT_SITES[i].word,
              "font text main+%#x modified (%#x != %#x)", FONT_TEXT_SITES[i].off, word_at(FONT_TEXT_SITES[i].off), FONT_TEXT_SITES[i].word);
    for (unsigned i = 0; i < sizeof FONT_DATA_SITES / sizeof *FONT_DATA_SITES; i++)
        CHECK(word_at(FONT_DATA_SITES[i].off) == FONT_DATA_SITES[i].word,
              "font data main+%#x modified (%#x != %#x)", FONT_DATA_SITES[i].off, word_at(FONT_DATA_SITES[i].off), FONT_DATA_SITES[i].word);
    for (unsigned off = FONT_TYPING_OFF; off < CAPTURE_OFF; off++)
        CHECK(m.base[BLOCK + off] == 0, "font typing veneer +%u not zero", off);
    for (unsigned off = 0; off < FONT_TABLE_N * 4; off++)
        if (m.base[DATA_PAGE + FONT_TABLE_OFF + off] != 0) { CHECK(0, "font data-page table +%#x not zero", off); break; }
}

static void verify_capture_untouched(void) {
    for (unsigned i = 0; i < sizeof CAPTURE_TEXT_SITES / sizeof *CAPTURE_TEXT_SITES; i++)
        CHECK(word_at(CAPTURE_TEXT_SITES[i].off) == CAPTURE_TEXT_SITES[i].word,
              "capture text main+%#x modified (%#x != %#x)", CAPTURE_TEXT_SITES[i].off, word_at(CAPTURE_TEXT_SITES[i].off), CAPTURE_TEXT_SITES[i].word);
    for (unsigned off = CAPTURE_OFF; off < 1264; off++)
        CHECK(m.base[BLOCK + off] == 0, "capture veneer +%u not zero", off);
}

static void verify_font_scaled(const uint32_t want_big[4]) {
    static const uint32_t fs[4] = {160u, 36u, 40u, 60u};
    static const uint32_t ref_orig[8] = {31u, 39u, 24u, 30u, 19u, 22u, 92u, 110u};
    static const int ref_font[4] = {3, 2, 1, 0};

    /* 1. All 4 font tables rewritten, faces untouched. */
    for (unsigned t = 0; t < 4; t++) {
        uint32_t base = 0x1e29518u + t * 0x40u;
        for (unsigned r = 0; r < 4; r++) {
            CHECK(word_at(base + r * 16 + 8) == want_big[r],
                  "table %u row %u size=%u want=%u", t, r, word_at(base + r * 16 + 8), want_big[r]);
            CHECK(word_at(base + r * 16 + 12) == r,
                  "table %u row %u face=%u want=%u", t, r, word_at(base + r * 16 + 12), r);
        }
    }

    /* 2. Reference table rewritten to float * big[f]/fs[f], scvtf patched, native execution of 0x12963d0..0x1296438
       verifies both GetWidth() and the independently rounded retail GetHeight() ratio across realistic height metrics. */
    CHECK(word_at(0x12963f0) == 0xd503201fu, "scvtf #1 not NOP (%#x)", word_at(0x12963f0));
    CHECK(word_at(0x12963f8) == 0x1e204041u, "scvtf #2 not fmov s1, s2 (%#x)", word_at(0x12963f8));
    uint8_t textbox[0x120]; memset(textbox, 0, sizeof textbox);
    void *fake_vt[20] = {0};
    fake_vt[4] = (void *)fake_get_width;       /* vtable +0x20 */
    fake_vt[5] = (void *)fake_get_height;      /* vtable +0x28 */
    fake_vt[16] = (void *)fake_get_char_width; /* vtable +0x80 */
    FakeFont ff = {.vtable = fake_vt, .width = 0, .height = 0};
    static const float height_ratios[] = {1.15f, 1.23f, 1.3333334f};
    for (unsigned idx = 0; idx < 4; idx++) {
        int f = ref_font[idx];
        float want_rw = (float)((double)ref_orig[2 * idx] * (double)want_big[f] / (double)fs[f]);
        float want_rh = (float)((double)ref_orig[2 * idx + 1] * (double)want_big[f] / (double)fs[f]);
        CHECK(near_to(float_at(0x1e2ab90u + idx * 16), want_rw), "ref[%u].w=%g want=%g", idx, float_at(0x1e2ab90u + idx * 16), want_rw);
        CHECK(near_to(float_at(0x1e2ab94u + idx * 16), want_rh), "ref[%u].h=%g want=%g", idx, float_at(0x1e2ab94u + idx * 16), want_rh);

        for (unsigned hi = 0; hi < sizeof height_ratios / sizeof *height_ratios; hi++) {
            const float hr = height_ratios[hi];
            const uint32_t h_orig = retail_scalable_height(fs[f], hr);
            const uint32_t h_new = retail_scalable_height(want_big[f], hr);
            CHECK(h_new != want_big[f] && h_orig != fs[f], "non-unity height metric sanity");
            ff.width = want_big[f];
            ff.height = h_new;

            /* Run full 0x12963d0..0x1296438 natively: calls GetWidth (+0x20) and GetHeight (+0x28),
               stores {new_w, new_h} to [x29, #0x18] and [x29, #0x1c]. */
            float lay_w = 24.0f, lay_h = 30.0f;
            float out_frame[8] = {0};
            memcpy(textbox + 0x100, &lay_w, 4);
            memcpy(textbox + 0x104, &lay_h, 4);
            Regs reg; memset(&reg, 0, sizeof reg);
            reg.x[9] = idx;
            reg.x[19] = (uintptr_t)textbox;
            reg.x[20] = (uintptr_t)&ff;
            reg.fp = (uintptr_t)out_frame;
            run(0x12963d0, 0x1296438, &reg);
            float got_w = out_frame[6], got_h = out_frame[7];
            float orig_w = (lay_w / (float)ref_orig[2 * idx]) * (float)fs[f];
            float orig_h = (lay_h / (float)ref_orig[2 * idx + 1]) * (float)h_orig;
            float true_height_ratio = ((float)h_new / (float)want_big[f]) / ((float)h_orig / (float)fs[f]);
            float want_h = orig_h * true_height_ratio;
            float max_round_rel = 0.5f / (float)h_orig + 0.5f / (float)h_new + 1e-5f;
            CHECK(near_to(got_w, orig_w), "ref exec font %u hr=%g: got_w=%g want_w=%g", idx, hr, got_w, orig_w);
            CHECK(near_to(got_h, want_h),
                  "ref exec font %u hr=%g: got_h=%g want_h=%g (h_orig=%u h_new=%u)", idx, hr, got_h, want_h, h_orig, h_new);
            CHECK(fabsf(got_h - orig_h) <= orig_h * max_round_rel,
                  "ref exec font %u hr=%g: height drift |%g-%g| exceeds 0.5px rounding bound", idx, hr, got_h, orig_h);
        }
    }

    /* 3. Glyph cache height 8192 -> 16384 and scfont heap 0x028eb851 -> 0x048eb851 (+32 MiB). */
    CHECK(word_at(0x1290778) == 0xf2c80009u, "glyph cache height word %#x", word_at(0x1290778));
    CHECK(word_at(0x1290060) == 0x72a091c0u, "scfont heap word %#x", word_at(0x1290060));

    /* 4. Typewriter speed conservation with mCharSpace (+2.0f talk windows, 0.0f, and non-positive denom guard)
       via native execution of 0xc11750..0xc11780. */
    uint8_t tw[0x80]; memset(tw, 0, sizeof tw);
    uint64_t tb_ptr = (uintptr_t)textbox, font_ptr = (uintptr_t)&ff;
    memcpy(tw + 0x28, &tb_ptr, 8);
    memcpy(textbox + 0xf8, &font_ptr, 8);
    uint16_t char_count = 0x1234;
    memcpy(tw + 0x5c, &char_count, 2);
    float base_speed = 18.5f, init_budget = 3.25f, step = 0.5f;
    memcpy(tw + 0x40, &base_speed, 4);

    /* Scaled CJK fonts: budget advances by speed * ((big[f] + char_space) / (fs[f] + char_space)) * step. */
    static const float test_spaces[] = {0.0f, 2.0f, 4.0f};
    for (unsigned si = 0; si < sizeof test_spaces / sizeof *test_spaces; si++) {
        float cs = test_spaces[si];
        memcpy(textbox + 0x10c, &cs, 4);
        for (int f = 0; f < 4; f++) {
            ff.width = want_big[f];
            memcpy(tw + 0x54, &init_budget, 4);
            Regs reg; memset(&reg, 0, sizeof reg);
            reg.x[19] = (uintptr_t)tw;
            reg.s[0] = step;
            run(0xc11750, 0xc11780, &reg);
            float want_speed = base_speed * (((float)want_big[f] + cs) / ((float)fs[f] + cs));
            float want_budget = init_budget + want_speed * step;
            float got_budget; memcpy(&got_budget, tw + 0x54, 4);
            CHECK((reg.x[2] & 0xffffu) == char_count, "typewriter x2 clobbered: %#llx", (unsigned long long)reg.x[2]);
            CHECK(near_to(got_budget, want_budget),
                  "typewriter CJK f=%d (W=%u, cs=%g): budget=%g want=%g", f, want_big[f], cs, got_budget, want_budget);
        }
    }

    /* Non-positive denominator guard (mCharSpace = -100.0f <= -W_shipped): returns unscaled speed cleanly. */
    {
        float neg_cs = -100.0f;
        memcpy(textbox + 0x10c, &neg_cs, 4);
        ff.width = want_big[3]; /* Normal_00: W_shipped = 60, 60 + (-100) = -40 <= 0 */
        memcpy(tw + 0x54, &init_budget, 4);
        Regs reg; memset(&reg, 0, sizeof reg);
        reg.x[19] = (uintptr_t)tw;
        reg.s[0] = step;
        run(0xc11750, 0xc11780, &reg);
        float want_budget = init_budget + base_speed * step;
        float got_budget; memcpy(&got_budget, tw + 0x54, 4);
        CHECK(near_to(got_budget, want_budget), "typewriter non-positive denom guard: budget=%g want=%g", got_budget, want_budget);
    }

    /* Bitmap fonts & out-of-range widths (with mCharSpace = 2.0f): speed stays strictly 1.0x. */
    float talk_cs = 2.0f;
    memcpy(textbox + 0x10c, &talk_cs, 4);
    static const uint32_t passthrough_w[] = {0u, 14u, 19u, 24u, 28u, 31u, 38u, 48u, 50u, 62u, 92u, 100u, 184u, 3072u, 5000u};
    for (unsigned i = 0; i < sizeof passthrough_w / sizeof *passthrough_w; i++) {
        ff.width = passthrough_w[i];
        memcpy(tw + 0x54, &init_budget, 4);
        Regs reg; memset(&reg, 0, sizeof reg);
        reg.x[19] = (uintptr_t)tw;
        reg.s[0] = step;
        run(0xc11750, 0xc11780, &reg);
        float want_budget = init_budget + base_speed * step;
        float got_budget; memcpy(&got_budget, tw + 0x54, 4);
        CHECK((reg.x[2] & 0xffffu) == char_count, "typewriter bitmap x2 clobbered for W=%u", passthrough_w[i]);
        CHECK(near_to(got_budget, want_budget), "typewriter passthrough W=%u: budget=%g want=%g", passthrough_w[i], got_budget, want_budget);
    }
}

static void verify_capture_scaled(float want_k, float min_w) {
    CHECK(word_at(0xc168b8) == 0xd503201fu, "capture site B+4 not NOP (%#x)", word_at(0xc168b8));

    static const struct { float pw, ph, cap_scale; int should_scale; const char *name; } cases[] = {
        {700.0f, 114.0f, 1.0f, 1, "DemoName_00 (700x114)"},
        {500.0f, 200.0f, 0.5f, 1, "half-scale text (500x200 * 0.5)"},
        {150.0f, 100.0f, 1.0f, 1, "exact min_w boundary (150x100)"},
        {149.0f, 100.0f, 1.0f, 0, "below min_w (149x100)"},
        {80.0f,  80.0f,  1.0f, 0, "PaGanbariGauge_01 (80x80)"},
        {90.0f,  90.0f,  1.0f, 0, "PaGanbariGauge_01 (90x90)"},
        {640.0f, 360.0f, 1.0f, 0, "exact quarter-screen area (640x360 = 230400)"},
        {1280.0f, 720.0f, 1.0f, 0, "fullscreen blur (1280x720)"},
    };
    uint8_t pane[0x80];
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        memset(pane, 0, sizeof pane);
        memcpy(pane + 0x50, &cases[i].pw, 4);
        memcpy(pane + 0x54, &cases[i].ph, 4);
        int expect_scaled = (cases[i].pw >= min_w) && (cases[i].pw * cases[i].ph < 230400.0f);
        if (min_w == 150.0f) CHECK(expect_scaled == cases[i].should_scale, "test table mismatch for %s", cases[i].name);
        float mult = expect_scaled ? want_k : 1.0f;

        /* Site A (0xc15f50..0xc15f54): s9 = pw * cap_scale, s8 = ph * cap_scale */
        Regs ra; memset(&ra, 0, sizeof ra);
        ra.x[19] = (uintptr_t)pane;
        ra.s[9] = cases[i].pw * cases[i].cap_scale;
        ra.s[8] = cases[i].ph * cases[i].cap_scale;
        run(0xc15f50, 0xc15f54, &ra);
        CHECK(near_to(ra.s[9], cases[i].pw * cases[i].cap_scale * mult) &&
              near_to(ra.s[8], cases[i].ph * cases[i].cap_scale * mult),
              "capture A %s: got (%g,%g) want (%g,%g)", cases[i].name,
              ra.s[9], ra.s[8], cases[i].pw * cases[i].cap_scale * mult, cases[i].ph * cases[i].cap_scale * mult);
        /* Verify fcmp s9, #0.0 set NZCV (N=0, Z=0 for positive s9). */
        CHECK(((ra.nzcv >> 28) & 0xcu) == 0, "capture A NZCV wrong for positive s9: %#llx", (unsigned long long)ra.nzcv);

        /* Site B (0xc168b4..0xc168bc): x24 = pane, s8 = pass_w, s9 = pass_h -> s11 = out_w, s10 = out_h */
        Regs rb; memset(&rb, 0, sizeof rb);
        rb.x[24] = (uintptr_t)pane;
        rb.s[8] = cases[i].pw;
        rb.s[9] = cases[i].ph;
        run(0xc168b4, 0xc168bc, &rb);
        float want_w = expect_scaled ? cases[i].pw * want_k + 0.5f : cases[i].pw;
        float want_h = expect_scaled ? cases[i].ph * want_k + 0.5f : cases[i].ph;
        CHECK(near_to(rb.s[11], want_w) && near_to(rb.s[10], want_h),
              "capture B %s: got (%g,%g) want (%g,%g)", cases[i].name, rb.s[11], rb.s[10], want_w, want_h);
    }

    /* Site A negative s9 check: fcmp s9, #0.0 must set N=1 (bit 31). */
    memset(pane, 0, sizeof pane);
    float pw = 700.0f, ph = 114.0f;
    memcpy(pane + 0x50, &pw, 4); memcpy(pane + 0x54, &ph, 4);
    Regs rneg; memset(&rneg, 0, sizeof rneg);
    rneg.x[19] = (uintptr_t)pane; rneg.s[9] = -10.0f; rneg.s[8] = 20.0f;
    run(0xc15f50, 0xc15f54, &rneg);
    CHECK(((rneg.nzcv >> 31) & 1u) == 1u, "capture A NZCV N-bit not set for negative s9: %#llx", (unsigned long long)rneg.nzcv);
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "4k";
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) { perror("mmap"); return 4; }
    m = (Module){.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END,
                 .ro_off = RO_OFF, .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};

    for (unsigned i = 0; i < sizeof BASE_SITES / sizeof *BASE_SITES; i++) put(BASE_SITES[i].off, BASE_SITES[i].word);
    for (unsigned i = 0; i < sizeof FONT_TEXT_SITES / sizeof *FONT_TEXT_SITES; i++) put(FONT_TEXT_SITES[i].off, FONT_TEXT_SITES[i].word);
    for (unsigned i = 0; i < sizeof CAPTURE_TEXT_SITES / sizeof *CAPTURE_TEXT_SITES; i++) put(CAPTURE_TEXT_SITES[i].off, CAPTURE_TEXT_SITES[i].word);
    for (unsigned i = 0; i < sizeof FONT_DATA_SITES / sizeof *FONT_DATA_SITES; i++) put(FONT_DATA_SITES[i].off, FONT_DATA_SITES[i].word);

    if (!strcmp(mode, "mismatch")) {
        uint64_t off = strtoull(argv[2], NULL, 16);
        put(off, word_at(off) ^ 1u);
    } else if (!strcmp(mode, "tail-in-use")) {
        m.base[BLOCK + strtoul(argv[2], NULL, 10)] = 1;
    } else if (!strcmp(mode, "data-in-use")) {
        m.base[DATA_PAGE + FONT_TABLE_OFF + strtoul(argv[2], NULL, 10)] = 1;
    }

    runtime_game_patches(&m);
    verify_track5_tail_untouched();

    if (!strcmp(mode, "1440p")) {
        const uint32_t shipped[4] = {160u, 36u, 40u, 60u};
        verify_font_untouched();
        verify_capture_untouched();
        report_reveal_timing("1440p", shipped);
    } else if (!strcmp(mode, "4k")) {
        const uint32_t want[4] = {240u, 54u, 60u, 90u};
        verify_font_scaled(want);
        const char *mw = getenv("TOTK_CAPTURE_MIN_W");
        verify_capture_scaled(3.0f, mw && *mw ? (float)atof(mw) : 150.0f);
        report_reveal_timing("4k", want);
    } else if (!strcmp(mode, "5k")) {
        const uint32_t want[4] = {255u, 72u, 80u, 120u};
        verify_font_scaled(want);
        verify_capture_scaled(4.0f, 150.0f);
        report_reveal_timing("5k", want);
    } else if (!strcmp(mode, "font-off")) {
        verify_font_untouched();
        verify_capture_scaled(3.0f, 150.0f);
    } else if (!strcmp(mode, "capture-off")) {
        const uint32_t want[4] = {240u, 54u, 60u, 90u};
        verify_font_scaled(want);
        verify_capture_untouched();
    }

    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
