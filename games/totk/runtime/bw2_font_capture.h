/* Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 (GAME_BOTW2): high-resolution CJK font rasterization
   (TOTK_FONT_RES) and sharp UI capture textures (TOTK_CAPTURE_RES), ported from 1.9.0's game_patches_botw.c
   (patch_font_size, patch_font_typing, patch_capture_res). Included once by bw2_patches.h.

   Verified against retail bw2 1.9.0 main.elf:
   1. Font raster size (TOTK_FONT_RES):
      - The NS2 Edition ships with 2x scalable CJK font sizes for its native 2560x1440 canvas (languages 13, 14, 15, 17):
        four 4-row tables at main+0x1e29518..0x1e29618 (picked by the relative table at main+0x17ffd00 from main+0x12900f0)
        holding {Special_00: 160, Caption_00: 36, NormalS_00: 40, Normal_00: 60} (2x NS1's {80, 18, 20, 30}).
      - For canvas height h <= 1440 (shipped 1440p or TOTK_OUTPUT_RES=0) or TOTK_FONT_RES=0, nothing is patched (zero
        overhead on the native 1440p canvas). Above 1440p, each size scales by k = h / 1440.0 (4K 2160p -> 1.5x:
        {240, 54, 60, 90}; 5K 2880p -> 2.0x: {255 clamped to u8, 72, 80, 120}). ScalableFont::Initialize (main+0x23040)
        stores the size into u8 fields at +0x2d/+0x2e, so sizes clamp to 255 and step away from bitmap font widths.
      - TextBox's constructor (main+0xc23e44) halves the layout text size for the 4 CJK scalable fonts, and the reference
        resizer (main+0x1296260) computes (textSize / refSize) * font->GetWidth/Height using the 1x reference table at
        main+0x1e2ab88 ({31,39}, {24,30}, {19,22}, {92,110}). Scaling those 8 entries by big[f] / fs[f] as floats and
        patching scvtf at main+0x12963f0/0x12963f8 to nop / fmov keeps every layout text box at its exact shipped size.
      - Unlike NS1 1.9.0, NS2's TextScaleOn handler (main+0xc24820, vtable+0x160 at main+0xc24994) saves and restores
        TextBox's own textSize.x at +0x184 instead of computing font->GetWidth() * TextScaleOn[1], so TextScaleOn needs no
        code patch.
      - Glyph cache: TextureCache::InitializeArg (main+0x1290770/0x1290778) ships at 4096x8192 R8 (32 MiB) inside the
        'scfont' ExpHeap of 0x028eb851 (40.92 MiB, main+0x1290048/0x1290060). Above 1440p, cache height doubles to 16384
        (4096x16384 = 64 MiB, within Metal's 16384 max dimension) and scfont grows by +32 MiB to 0x048eb851 (72.92 MiB).
      - Typewriter speed: NS2's setSpeed (main+0xc12064) already doubles speed (fadd s0, s0, s0) for 2x fonts, and the
        typewriter update (main+0xc116fc, speed load at main+0xc11760) advances by GetCharWidth (vtable +0x80) plus the
        box's unscaled mCharSpace at [box, #0x10c] (main+0xc11a40/0xc11a44, e.g. +2.0f in talk windows). Calling the
        typing veneer at BW2_FONT_TYPING multiplies speed by (W + mCharSpace) / (table[W] + mCharSpace) (from data page
        +0x1000), conserving exact per-glyph reveal timing for scaled CJK fonts while leaving bitmap fonts at 1.0x.

   2. Sharp UI captures (TOTK_CAPTURE_RES):
      - UI layouts remain in 1280x720 layout units (main+0xc2b5c4/0xc2b5e0). Both the kept texture creator
        (main+0xc15f14..0xc15fb4, CaptureScale at main+0x16a9dd6, site A at main+0xc15f50) and the capture pass render
        target (main+0xc16854..0xc16918, site B at main+0xc168b4) use 720p layout units directly with no built-in 2x
        multiplier (bit-4 CaptureOriginalSize panes already size their pass target to canvas_h / 720.0f at main+0xc168c4,
        leaving their kept texture at 720p).
      - Above 1440p (4K/5K, where bw2_patch_canvas has grown the GPU heap), stubs A and B at BW2_CAPTURE scale eligible
        panes (width >= 150 layout units via TOTK_CAPTURE_MIN_W, area < 230400 = quarter of 1280x720) by k = h / 720.0f
        (4K -> 3.0x, 5K -> 4.0x), matching bit-4 panes 1:1. For h <= 1440 or TOTK_CAPTURE_RES=0, nothing is patched. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    BW2_FONT_TABLE = 0x1000, BW2_FONT_TABLE_N = 3072,   /* 12 KiB float table at data page +0x1000..+0x3fff */
    BW2_FONT_TYPE_SITE = 0xc11760u,
    BW2_FONT_TYPE_ADRP = 11,
    BW2_CAPTURE_SITE_A = 0xc15f50u,
    BW2_CAPTURE_SITE_B = 0xc168b4u,
    BW2_CAPTURE_STUB_B_AT = 14,
    BW2_CAPTURE_MIN_W = 31,
    BW2_CAPTURE_K = 32,
};
_Static_assert(BW2_FONT_TABLE >= MOUSE_CAMERA_PAGE_OFFSET + sizeof(BotwMouseCameraPage) &&
               BW2_FONT_TABLE >= BOTW_PHYS_TICK_TABLE + BOTW_PHYS_WORLDS * sizeof(BotwPhysTickSlot) &&
               BW2_FONT_TABLE >= FOV_GAME_SLOT + sizeof(float) &&
               BW2_FONT_TABLE >= BW2_PAGE_ASPECT + 4 &&
               (BW2_FONT_TABLE & 0xfff) == 0 &&
               BW2_FONT_TABLE + BW2_FONT_TABLE_N * sizeof(float) <= 0x4000,
               "bw2 font table must sit on its own 4 KiB-aligned region of the 16 KiB data page");
_Static_assert(BW2_FONT_TABLE_N == 3072, "the typing stub's cmp w9, #3071 is BW2_FONT_TABLE_N - 1");

typedef struct { uint32_t off, original; } Bw2DataWord;

/* Relative offset table in .rodata (main+0x17ffd00 -> 0x1e29518, 558, 598, 518, 5d8). */
static const Bw2DataWord g_bw2_font_rel[] = {
    {0x17ffd00u, 0x00629818u}, {0x17ffd04u, 0x00629858u}, {0x17ffd08u, 0x00629898u},
    {0x17ffd0cu, 0x00629818u}, {0x17ffd10u, 0x006298d8u},
};
/* Four CJK font tables in .data (main+0x1e29518..0x1e29618): {size at +8, face at +0xc} per row. */
static const Bw2DataWord g_bw2_font_row[] = {
    {0x1e29520u, 160u}, {0x1e29524u, 0u}, {0x1e29530u, 36u}, {0x1e29534u, 1u},
    {0x1e29540u,  40u}, {0x1e29544u, 2u}, {0x1e29550u, 60u}, {0x1e29554u, 3u},
    {0x1e29560u, 160u}, {0x1e29564u, 0u}, {0x1e29570u, 36u}, {0x1e29574u, 1u},
    {0x1e29580u,  40u}, {0x1e29584u, 2u}, {0x1e29590u, 60u}, {0x1e29594u, 3u},
    {0x1e295a0u, 160u}, {0x1e295a4u, 0u}, {0x1e295b0u, 36u}, {0x1e295b4u, 1u},
    {0x1e295c0u,  40u}, {0x1e295c4u, 2u}, {0x1e295d0u, 60u}, {0x1e295d4u, 3u},
    {0x1e295e0u, 160u}, {0x1e295e4u, 0u}, {0x1e295f0u, 36u}, {0x1e295f4u, 1u},
    {0x1e29600u,  40u}, {0x1e29604u, 2u}, {0x1e29610u, 60u}, {0x1e29614u, 3u},
};
/* Reference sizes in .data (main+0x1e2ab88): {width, height} of Normal_00, NormalS_00, Caption_00, Special_00. */
static const Bw2DataWord g_bw2_font_ref[] = {
    {0x1e2ab90u, 31u}, {0x1e2ab94u,  39u}, {0x1e2aba0u, 24u}, {0x1e2aba4u,  30u},
    {0x1e2abb0u, 19u}, {0x1e2abb4u,  22u}, {0x1e2abc0u, 92u}, {0x1e2abc4u, 110u},
};

static const uint32_t g_bw2_font_type_stub[BW2_FONT_TYPING_WORDS] = {
    0xa9be7be2u, 0xbd0013e0u,                             /* stp x2, x30, [sp, #-32]! / str s0, [sp, #16] */
    0xf9401668u, 0xf9407d00u,                             /* ldr x8, [x19, #0x28] / ldr x0, [x8, #0xf8]: the box's font */
    0xf9400008u, 0xf9401108u, 0xd63f0100u,                /* ldr x8, [x0] / ldr x8, [x8, #0x20] / blr x8: W = GetWidth() */
    0xbd404261u,                                          /* ldr s1, [x19, #0x40]: the speed */
    0x51000409u, 0x712ffd3fu, 0x540001c2u,                /* sub w9, w0, #1 / cmp w9, #3071 / b.hs done */
    0x90000008u,                                          /* adrp x8, data_page + BW2_FONT_TABLE (set at patch time) */
    0xbc605902u,                                          /* ldr s2, [x8, w0, uxtw #2]: the shipped width */
    0x1e230003u, 0x1e222060u, 0x54000120u,                /* ucvtf s3, w0 / fcmp s3, s2 / b.eq done (bitmap: exact 1.0x) */
    0xf9401668u, 0xbd410d04u,                             /* ldr x8, [x19, #0x28] / ldr s4, [x8, #0x10c]: box->mCharSpace */
    0x1e242863u, 0x1e242842u,                             /* fadd s3, s3, s4 (W + c) / fadd s2, s2, s4 (W_shipped + c) */
    0x1e202048u, 0x5400006du,                             /* fcmp s2, #0.0 / b.le done (guard non-positive denominator) */
    0x1e221863u, 0x1e230821u,                             /* fdiv s3, s3, s2 / fmul s1, s1, s3 */
    0xbd4013e0u, 0xa8c27be2u, 0xd65f03c0u,                /* done: ldr s0, [sp, #16] / ldp x2, x30, [sp], #32 / ret */
};

static const uint32_t g_bw2_capture_stub[BW2_CAPTURE_WORDS] = {
    /* A (words 0..13): x19 = pane, s9 / s8 = kept texture width / height; ends with the fcmp it replaces */
    0xbd405260u, 0x1c0003c1u, 0x1e212000u, 0x5400012bu,   /* ldr s0, [x19, #0x50] / ldr s1, minw / fcmp s0, s1 / b.lt A+0x30 */
    0x2d4a0660u, 0x1e210800u,                             /* ldp s0, s1, [x19, #0x50] / fmul s0, s0, s1: pane area */
    0x1c000301u, 0x1e212000u, 0x5400008au,                /* ldr s1, area / fcmp s0, s1 / b.ge A+0x30 */
    0x1c0002e0u, 0x1e200929u, 0x1e200908u,                /* ldr s0, k / fmul s9, s9, s0 / fmul s8, s8, s0 */
    0x1e202128u, 0xd65f03c0u,                             /* fcmp s9, #0.0 / ret */
    /* B (words 14..29): x24 = pane, s8 / s9 = pass width / height -> s11 / s10 */
    0x1e20412au, 0x1e20410bu,                             /* fmov s10, s9 / fmov s11, s8 (as shipped) */
    0xbd405300u, 0x1c0001c1u, 0x1e212000u, 0x5400014bu,   /* ldr s0, [x24, #0x50] / ldr s1, minw / fcmp s0, s1 / b.lt ret */
    0x2d4a0700u, 0x1e210800u,                             /* ldp s0, s1, [x24, #0x50] / fmul s0, s0, s1: pane area */
    0x1c000101u, 0x1e212000u, 0x540000aau,                /* ldr s1, area / fcmp s0, s1 / b.ge ret */
    0x1c0000e0u, 0x1e2c1001u,                             /* ldr s0, k / fmov s1, #0.5 */
    0x1f00052au, 0x1f00050bu,                             /* fmadd s10, s9, s0, s1 / fmadd s11, s8, s0, s1 */
    0xd65f03c0u,                                          /* ret */
    0x48610000u,                                          /* word 30: area = 230400.0f (quarter of 1280x720) */
    0x43160000u,                                          /* word 31: minw = 150.0f (set below) */
    0x3f800000u,                                          /* word 32: k (set below) */
};
_Static_assert(sizeof g_bw2_capture_stub / 4 == 33, "the literal offsets in g_bw2_capture_stub assume 33 words");

static void bw2_check_data_words(const Module *m, const Bw2DataWord *w, unsigned n, const char *failure) {
    for (unsigned i = 0; i < n; i++) {
        uint32_t word;
        if ((uint64_t)w[i].off + 4 > m->file_size) runtime_fail(failure);
        memcpy(&word, m->base + w[i].off, 4);
        if (word != w[i].original) {
            fprintf(stderr, "[totk] " EDITION_NAME ": main+%#x is %08x where the verified program has %08x\n",
                    w[i].off, word, w[i].original);
            runtime_fail(failure);
        }
    }
}

static void bw2_patch_font_size(Module *m, uint64_t page, uint64_t stub) {
    if (bw2_off("TOTK_FONT_RES")) {
        fprintf(stderr, "[totk] " EDITION_NAME ": font raster size as shipped, 1440p (TOTK_FONT_RES=0)\n");
        return;
    }
    unsigned w = 0, h = 0;
    if (!runtime_output_res(&w, &h)) h = BW2_OWN_H;
    if (h <= BW2_OWN_H) {
        fprintf(stderr, "[totk] " EDITION_NAME ": font raster size as shipped for %up canvas (<= 1440p)\n", h);
        return;
    }
    const EditionWord words[] = {
        /* scfont ExpHeap creation (0x028eb851 -> 0x048eb851, +32 MiB) and language table lookup */
        {0x1290048u, 0x52970a20u /* mov w0, #0xb851 */, 0x52970a20u},
        {0x1290060u, 0x72a051c0u /* movk w0, #0x28e, lsl #16 */, 0x72a091c0u /* movk w0, #0x48e, lsl #16 */},
        {0x12900d4u, 0x510036e8u /* sub w8, w23, #0xd */, 0x510036e8u},
        {0x12900f0u, 0xf0002b69u /* adrp x9, main+0x17ff000 */, 0xf0002b69u},
        {0x12900f4u, 0x91340129u /* add x9, x9, #0xd00 */, 0x91340129u},
        {0x12900f8u, 0xb8a8d928u /* ldrsw x8, [x9, w8, sxtw #2] */, 0xb8a8d928u},
        {0x12900fcu, 0x8b080128u /* add x8, x9, x8 */, 0x8b080128u},
        /* TextureCache::InitializeArg (4096x8192 -> 4096x16384) */
        {0x1290770u, 0xd2820009u /* mov x9, #0x1000 */, 0xd2820009u},
        {0x1290778u, 0xf2c40009u /* movk x9, #0x2000, lsl #32 */, 0xf2c80009u /* movk x9, #0x4000, lsl #32 */},
        {0x1290780u, 0xf9000269u /* str x9, [x19] */, 0xf9000269u},
        /* reference size reader (main+0x1296260): int -> float */
        {0x12963d0u, 0x90005ca8u /* adrp x8, main+0x1e2a000 */, 0x90005ca8u},
        {0x12963d4u, 0x912e2108u /* add x8, x8, #0xb88 */, 0x912e2108u},
        {0x12963e4u, 0x2d410901u /* ldp s1, s2, [x8, #0x8] */, 0x2d410901u},
        {0x12963f0u, 0x5e21d821u /* scvtf s1, s1 */, BW2_NOP},
        {0x12963f4u, 0x1e211808u /* fdiv s8, s0, s1 */, 0x1e211808u},
        {0x12963f8u, 0x5e21d841u /* scvtf s1, s2 */, 0x1e204041u /* fmov s1, s2 */},
        {0x12963fcu, 0xbd410660u /* ldr s0, [x19, #0x104] */, 0xbd410660u},
        {0x1296400u, 0x1e211809u /* fdiv s9, s0, s1 */, 0x1e211809u},
        /* typewriter update (main+0xc116fc), NS2 2x setSpeed (main+0xc12064) and TextBox::GetFont (main+0x340a0) */
        {0xc116fcu, 0xaa0003f3u /* mov x19, x0 */, 0xaa0003f3u},
        {0xc11724u, 0xf9401660u /* ldr x0, [x19, #0x28] */, 0xf9401660u},
        {0xc11750u, 0x7940ba62u /* ldrh w2, [x19, #0x5c] */, 0x7940ba62u},
        {BW2_FONT_TYPE_SITE, 0xbd404261u /* ldr s1, [x19, #0x40] */, edition_branch(BW2_FONT_TYPE_SITE, stub) | 0x80000000u},
        {0xc11774u, 0x1f000820u /* fmadd s0, s1, s0, s2 */, 0x1f000820u},
        {0xc11a40u, 0xbd410d01u /* ldr s1, [x8, #0x10c]: box->mCharSpace */, 0xbd410d01u},
        {0xc11a44u, 0x1e202820u /* fadd s0, s1, s0: advance = charW + mCharSpace */, 0x1e202820u},
        {0xc12064u, 0x1e202800u /* fadd s0, s0, s0 */, 0x1e202800u},
        {0x340a0u, 0xf9407c00u /* ldr x0, [x0, #0xf8] */, 0xf9407c00u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": font raster code differs from verified 1.9.0");
    bw2_check_data_words(m, g_bw2_font_rel, BW2_COUNT(g_bw2_font_rel), EDITION_NAME ": font table relocations differ from verified 1.9.0");
    bw2_check_data_words(m, g_bw2_font_row, BW2_COUNT(g_bw2_font_row), EDITION_NAME ": font size tables differ from verified 1.9.0");
    bw2_check_data_words(m, g_bw2_font_ref, BW2_COUNT(g_bw2_font_ref), EDITION_NAME ": font reference table differs from verified 1.9.0");
    for (size_t i = 0; i < BW2_FONT_TABLE_N * sizeof(float); i++)
        if (m->base[page + BW2_FONT_TABLE + i]) runtime_fail(EDITION_NAME ": font typing data-page table in use");

    /* Shipped NS2 1440p sizes: Special 160, Caption 36, NormalS 40, Normal 60. Avoid both 1x and 2x bitmap widths. */
    static const uint32_t fs[4] = {160u, 36u, 40u, 60u};
    static const uint32_t bitmap[] = {14u, 19u, 24u, 28u, 31u, 38u, 48u, 50u, 62u, 92u, 100u, 184u};
    uint32_t big[4];
    for (int i = 0; i < 4; i++) {
        long v = lround((double)fs[i] * (double)h / (double)BW2_OWN_H);
        big[i] = (uint32_t)(v > 255 ? 255 : v < 1 ? 1 : v);   /* ScalableFont stores u8 width at +0x2d/+0x2e */
        int step = 1;
        for (int clash = 1; clash; ) {
            clash = 0;
            for (size_t j = 0; j < sizeof bitmap / sizeof *bitmap; j++) clash |= big[i] == bitmap[j];
            for (int j = 0; j < i; j++) clash |= big[i] == big[j];
            if (clash) {
                if (step > 0 && big[i] == 255u) step = -1;
                big[i] = (uint32_t)((int)big[i] + step);
            }
        }
    }

    uint32_t code[BW2_FONT_TYPING_WORDS];
    memcpy(code, g_bw2_font_type_stub, sizeof code);
    code[BW2_FONT_TYPE_ADRP] = edition_adrp(8, (uintptr_t)m->base + stub + 4 * BW2_FONT_TYPE_ADRP,
                                            (uintptr_t)m->base + page + BW2_FONT_TABLE);
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": font typing veneer space in use");

    float *table = (float *)(void *)(m->base + page + BW2_FONT_TABLE);
    for (unsigned i = 0; i < BW2_FONT_TABLE_N; i++) table[i] = (float)i;
    for (int i = 0; i < 4; i++) table[big[i]] = (float)fs[i];

    for (size_t i = 0; i < BW2_COUNT(g_bw2_font_row); i += 2) {
        int f = 0;
        while (fs[f] != g_bw2_font_row[i].original) f++;
        memcpy(m->base + g_bw2_font_row[i].off, &big[f], 4);
    }
    static const int ref_font[4] = {3, 2, 1, 0};   /* Normal_00 60, NormalS_00 40, Caption_00 36, Special_00 160 */
    for (size_t i = 0; i < BW2_COUNT(g_bw2_font_ref); i++) {
        int f = ref_font[i / 2];
        float v = (float)((double)g_bw2_font_ref[i].original * (double)big[f] / (double)fs[f]);
        memcpy(m->base + g_bw2_font_ref[i].off, &v, 4);
    }
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": font raster x%.2f for %up canvas (36->%u, 40->%u, 60->%u, 160->%u), "
            "glyph cache 4096x16384 (scfont 0x48eb851), typing veneer +%#llx (TOTK_FONT_RES=0 keeps 1440p)\n",
            (double)h / (double)BW2_OWN_H, h, big[1], big[2], big[3], big[0], (unsigned long long)stub);
}

static void bw2_patch_capture_res(Module *m, uint64_t stub) {
    if (bw2_off("TOTK_CAPTURE_RES")) {
        fprintf(stderr, "[totk] " EDITION_NAME ": UI capture textures as shipped (TOTK_CAPTURE_RES=0)\n");
        return;
    }
    unsigned w = 0, h = 0;
    if (!runtime_output_res(&w, &h)) h = BW2_OWN_H;
    if (h <= BW2_OWN_H) {
        fprintf(stderr, "[totk] " EDITION_NAME ": UI capture textures as shipped for %up canvas (<= 1440p)\n", h);
        return;
    }
    const EditionWord words[] = {
        {0xc15f14u, 0x2d4a2269u /* ldp s9, s8, [x19, #0x50]: pane width/height */, 0x2d4a2269u},
        {0xc15f48u, 0x1e200929u /* fmul s9, s9, s0: x CaptureScale */, 0x1e200929u},
        {BW2_CAPTURE_SITE_A, 0x1e202128u /* fcmp s9, #0.0 (site A) */, edition_branch(BW2_CAPTURE_SITE_A, stub) | 0x80000000u},
        {0xc15f54u, 0x1e3c1000u /* fmov s0, #-0.5 */, 0x1e3c1000u},
        {0xc15facu, 0x1e380044u /* fcvtzs w4, s2: kept texture width */, 0x1e380044u},
        {0xc15fb0u, 0x1e380005u /* fcvtzs w5, s0: kept texture height */, 0x1e380005u},
        {0xc16854u, 0x2d4a2408u /* ldp s8, s9, [x0, #0x50]: pass pane size */, 0x2d4a2408u},
        {0xc1686cu, 0xaa0003f8u /* mov x24, x0: pane */, 0xaa0003f8u},
        {BW2_CAPTURE_SITE_B, 0x1e20412au /* fmov s10, s9 (site B) */,
         edition_branch(BW2_CAPTURE_SITE_B, stub + 4 * BW2_CAPTURE_STUB_B_AT) | 0x80000000u},
        {BW2_CAPTURE_SITE_B + 4, 0x1e20410bu /* fmov s11, s8 */, BW2_NOP},
        {0xc168c0u, 0x36200188u /* tbz w8, #4: screen-sized target replaces s10/s11 */, 0x36200188u},
        {0xc16900u, 0x1e390164u /* fcvtzu w4, s11: render target width */, 0x1e390164u},
        {0xc16914u, 0x1e390145u /* fcvtzu w5, s10: render target height */, 0x1e390145u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": UI capture code differs from verified 1.9.0");
    uint32_t code[BW2_CAPTURE_WORDS];
    memcpy(code, g_bw2_capture_stub, sizeof code);
    const float k = (float)h / 720.0f;
    memcpy(&code[BW2_CAPTURE_K], &k, 4);
    const char *mw = getenv("TOTK_CAPTURE_MIN_W");
    const float min_w = mw && *mw ? (float)atof(mw) : 150.0f;
    memcpy(&code[BW2_CAPTURE_MIN_W], &min_w, 4);
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": UI capture veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[totk] " EDITION_NAME ": UI capture textures x%.2f for %up canvas (panes >= %.0f layout units wide, "
            "< quarter of 1280x720; stubs at +%#llx; TOTK_CAPTURE_RES=0 keeps shipped)\n",
            k, h, min_w, (unsigned long long)stub);
}
