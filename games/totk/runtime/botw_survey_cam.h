/* Breath of the Wild 1.9.0 benchmark camera (survey sessions only, TOTK_SURVEY=1, macOS only), mirroring TOTK 1.4.3 /
   NS2 patch_bench_cam: CameraManager's unconditional world-camera update (main+0xc2db70..0xc2dbe0) copies pos (+0x38),
   at (+0x44), up (+0x50), and vertical FOV (+0x74) into the main LookAtCamera* ([x19, #0x1088]) and calls
   LookAtCamera::update (main+0x10ec4f0) at main+0xc2dbe0. When TOTK_SURVEY=1, main+0xc2dbe0 branches through a 16-byte
   jump pad in main's free text-end padding (STUB_BASE + 0x000..+0x00f, before FOV at +0x20) to a leaf ARM64 trampoline
   that checks the 112-byte benchmark camera block on the trailing data page (+0x200, after mouse camera +0x100..+0x117
   and before FONT_TABLE +0x1000). While active (block[+0] != 0), it writes eye/at/up/fov into LookAtCamera* and
   tail-branches to main+0x10ec4f0 so the game's own LookAtCamera::update rebuilds the 3x4 view matrix and
   PerspectiveProjection::setFovy; once inactive, the next frame restores the gameplay camera from CameraManager
   untouched. Kept in a dedicated header so patch_sites.py / g_pchtxt_reserved[] stay untouched when TOTK_SURVEY is off;
   patch_pchtxt() appends g_botw190_survey_pchtxt_reserved[] only when TOTK_SURVEY=1. Zero changes when TOTK_SURVEY is
   unset or not "1". */
#pragma once

#if defined(GAME_BOTW190) && !TARGET_OS_IPHONE && defined(__aarch64__)
enum {
    BOTW190_BENCH_CAM_SITE      = 0xc2dbe0u,   /* bl main+0x10ec4f0 (LookAtCamera::update) */
    BOTW190_BENCH_CAM_TARGET    = 0x10ec4f0u,  /* LookAtCamera::update */
    BOTW190_BENCH_CAM_STUB_SKIP = 0u,          /* STUB_BASE + 0x000..+0x00f (16 B jump pad) */
    BOTW190_BENCH_CAM_DATA      = 0x200u,      /* data page +0x200..+0x26f (112 B, world_survey.c layout) */
    BOTW190_BENCH_CAM_BYTES     = 112u,
};
_Static_assert(BOTW190_BENCH_CAM_STUB_SKIP + 16u <= FOV_STUB_SKIP,
               "botw190 benchmark camera jump pad overlaps FOV stub");
_Static_assert(BOTW190_BENCH_CAM_DATA >= MOUSE_CAMERA_PAGE_OFFSET + sizeof(BotwMouseCameraPage),
               "botw190 benchmark camera data block overlaps mouse camera");
_Static_assert(BOTW190_BENCH_CAM_DATA + BOTW190_BENCH_CAM_BYTES <= 0x1000u,
               "botw190 benchmark camera data block overlaps FONT_TABLE");

/* Reserved for TOTK_PCHTXT only when TOTK_SURVEY=1: the 5 verified benchmark camera sites plus the 5-word (20-byte)
   Actor::setMtx prologue verified by runtime_survey_init(). */
static const PchtxtSite g_botw190_survey_pchtxt_reserved[] = {
    {0xc2dbbcu, 0x4u},
    {0xc2dbdcu, 0x4u},
    {0xc2dbe0u, 0x4u},
    {0xc2dbe4u, 0x4u},
    {0x10ec4f0u, 0x4u},
    {BOTW190_SET_MTX, 0x14u},
};

typedef struct {
    uint8_t *block;     /* +0: data_off + 0x200 (112 B, runtime_bench_cam) */
    uint64_t target;    /* +8: (uintptr_t)m->base + 0x10ec4f0 */
} Botw190BenchCamTable;
Botw190BenchCamTable g_botw190_bench_cam;
_Static_assert(offsetof(Botw190BenchCamTable, block) == 0 &&
               offsetof(Botw190BenchCamTable, target) == 8, "g_botw190_bench_cam layout");

__attribute__((naked)) static void botw190_bench_cam_enter(void) {
    __asm__(
        "cbz  x0, 1f\n"
        "adrp x16, _g_botw190_bench_cam@PAGE\n"
        "add  x16, x16, _g_botw190_bench_cam@PAGEOFF\n"
        "ldr  x16, [x16, #0]\n"          /* x16 = benchmark camera block */
        "cbz  x16, 1f\n"
        "ldar w17, [x16]\n"              /* acquire-load active flag (pairs with cam_set release store) */
        "cbz  w17, 1f\n"
        /* float eye[3] at block+72 -> LookAtCamera+0x38 */
        "ldr  w17, [x16, #72]\n str w17, [x0, #0x38]\n"
        "ldr  w17, [x16, #76]\n str w17, [x0, #0x3c]\n"
        "ldr  w17, [x16, #80]\n str w17, [x0, #0x40]\n"
        /* float target[3] at block+84 -> LookAtCamera+0x44 */
        "ldr  w17, [x16, #84]\n str w17, [x0, #0x44]\n"
        "ldr  w17, [x16, #88]\n str w17, [x0, #0x48]\n"
        "ldr  w17, [x16, #92]\n str w17, [x0, #0x4c]\n"
        /* float up[3] at block+56 -> LookAtCamera+0x50 */
        "ldr  w17, [x16, #56]\n str w17, [x0, #0x50]\n"
        "ldr  w17, [x16, #60]\n str w17, [x0, #0x54]\n"
        "ldr  w17, [x16, #64]\n str w17, [x0, #0x58]\n"
        /* float fovy (radians) at block+96 -> LookAtCamera+0x74 */
        "ldr  w17, [x16, #96]\n str w17, [x0, #0x74]\n"
        "1:\n"
        "adrp x16, _g_botw190_bench_cam@PAGE\n"
        "add  x16, x16, _g_botw190_bench_cam@PAGEOFF\n"
        "ldr  x16, [x16, #8]\n"          /* x16 = main + 0x10ec4f0 (LookAtCamera::update) */
        "br   x16\n"
    );
}

static void patch_bench_cam(Module *m) {
    const char *survey = getenv("TOTK_SURVEY");
    if (ios_code() || !survey || strcmp(survey, "1")) return;
    static const struct { uint32_t off, original; } check[] = {
        {0xc2dbbcu, 0xbd007500u},   /* str s0, [x8, #0x74]: camera vertical FOV */
        {0xc2dbdcu, 0xf9484660u},   /* ldr x0, [x19, #0x1088]: main LookAtCamera* */
        {0xc2dbe0u, 0x9412fa44u},   /* bl main+0x10ec4f0: LookAtCamera::update */
        {0xc2dbe4u, 0xf9484660u},   /* ldr x0, [x19, #0x1088]: post-update camera read */
        {0x10ec4f0u, 0xa9be7bfdu},  /* stp x29, x30, [sp, #-0x20]!: LookAtCamera::update entry */
    };
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        if (check[i].off + 4u > m->text_end) runtime_fail("BotW 1.9.0 benchmark camera: site outside text");
        uint32_t have; memcpy(&have, m->base + check[i].off, 4);
        if (have != check[i].original) {
            fprintf(stderr, "[botw] benchmark camera main+%#x: found %08x expected %08x\n", check[i].off, have, check[i].original);
            runtime_fail("BotW 1.9.0 benchmark camera requires the 1.9.0 camera update instructions");
        }
    }
    const uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    const uint64_t stub = ((m->text_end + 15) & ~15ULL) + BOTW190_BENCH_CAM_STUB_SKIP;
    if (data_off + 0x4000 != m->size || (data_off & 0xfff) ||
        stub + 16 > ((m->text_end + 0xfff) & ~0xfffULL) ||
        data_off + BOTW190_BENCH_CAM_DATA + BOTW190_BENCH_CAM_BYTES > m->size)
        runtime_fail("BotW 1.9.0 benchmark camera layout");
    for (size_t i = 0; i < 16; i++)
        if (m->base[stub + i]) runtime_fail("BotW 1.9.0 benchmark camera jump-pad padding not empty");
    for (size_t i = 0; i < BOTW190_BENCH_CAM_BYTES; i++)
        if (m->base[data_off + BOTW190_BENCH_CAM_DATA + i]) runtime_fail("BotW 1.9.0 benchmark camera data slot not empty");

    uint8_t *block = m->base + data_off + BOTW190_BENCH_CAM_DATA;
    memset(block, 0, BOTW190_BENCH_CAM_BYTES);
    g_botw190_bench_cam.block = block;
    g_botw190_bench_cam.target = (uint64_t)(uintptr_t)(m->base + BOTW190_BENCH_CAM_TARGET);

    const uint64_t to = (uintptr_t)botw190_bench_cam_enter;
    const uint32_t pad[4] = {0x58000050u, 0xd61f0200u, (uint32_t)to, (uint32_t)(to >> 32)};   /* ldr x16, .+8 / br x16 */
    put_words(m, stub, pad, 4, "benchmark camera jump");
    put_word(m, BOTW190_BENCH_CAM_SITE, branch_to(BOTW190_BENCH_CAM_SITE, stub) | 0x80000000u, "benchmark camera");
    runtime_bench_cam = block;
    fprintf(stderr, "[botw] benchmark camera: look-at and FOV override at main+0xc2dbe0 (HUD not hidden yet), jump +%#llx, data +%#x\n",
            (unsigned long long)stub, BOTW190_BENCH_CAM_DATA);
}
#endif
