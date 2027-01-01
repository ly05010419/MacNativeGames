/* Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 (GAME_BOTW2): zeldaVR / Labo same-frame stereo installation.
   Included once, by bw2_patches.h, after ns2_edition_patches.h and the BW2_VR_CAMERA / BW2_VR_PROJ veneer slots.
   Mac only (TARGET_OS_OSX). Shares state, runtime hooks and pure view/projection/head algorithms with Switch 1 BotW
   (botw_vr_camera.h, botw_vr_projection.h, botw_vr_head.h, botw_stereo.h); keeps all BW2 retail-word anchors and
   patch-area tail veneer installers here.

   Verified against unmodified bw2 main.elf:
   1. Stereo display mode (botw_stereo.h):
      - Display mode request loop: main+0xf3d444..0xf3d450 (mov w8, #0x11bd; add x22, x0, x8), +0xf3d524..0xf3d534
        (pending at graphics+0x11bd, current at +0x11be); display mode queue setter main+0xf39ab0..0xf39abc.
      - Graphics singleton & config owner: main+0x9f1150..0x9f115c ([main+0x1f31520] -> graphics, [graphics+0x380]
        -> config), option getter main+0xf3870c (ldrb w0, [x0, #0x10]).
   2. Main camera LookAt head controller (botw_vr_camera.h, veneer at patch-area tail BW2_VR_CAMERA = 1280..1407):
      - LookAt virtual update call: main+0xdb5778..0xdb5788 (blr x8 -> BL veneer).
      - Native half-IPD owner: [main+0x1f22ef8] (+0x40 count, +0x48 array, entry+0x3f8; main+0xf3888c..0xf388e8).
      - Selected camera manager: [main+0x1f26c30] (UW_CAMERA_SINGLETON; +0x28+0xd0 = +0xf8 selector, +0xc index,
        +0x10+8*index; main+0xdb6adc -> main+0xdb6e34 -> main+0xdb706c).
   3. Per-eye projection preparation (botw_vr_projection.h, veneer at patch-area tail BW2_VR_PROJ = 1408..1535):
      - Native stereo view conversion: main+0xba9260..0xba9494 (holder in x22, embedded PerspectiveProjection at
        holder+0x288 stored to holder+0x220, source camera at holder+0x80, right-eye bit 0x1000 in holder+0x90,
        virtual LookAt update call at main+0xba9490 blr x8 -> BL veneer).
      - PerspectiveProjection vtable main+0x1dc3978 (UW_PERSPECTIVE_VTABLE), getters main+0xb6d3c4..0xb6d3d4,
        doUpdateMatrix main+0xb6d3e8 (near/far +0x98, fovy..offset +0xa0..+0xb8, dirty +0x8).
   4. First-person head/headgear hiding & live player position (botw_vr_head.h, world_survey.c):
      - PlayerInfo::sInstance at main+0x1efd308 (main+0x961418..0x96141c), live Player* at +0x60 (main+0x96167c),
        contiguous float[3] Player::mPos at +0x1788 written alongside Actor::mMtx (+0x3a4/+0x3b4/+0x3c4) every frame
        in Player::postCalc (main+0x96e170..0x96e184), BaseProc::mName at +0x10 (main+0x13c3d04), actor model at +0x4e0
        (SetMaterialVisible::oneShot_ main+0x3a4be8), unit count +0x38 and array +0x40 (Model::searchMaterialIndex
        main+0xc34af4), unit vtable searchMaterialIndex +0xc0 and setMaterialVisible +0x1b0, unit resource +0xe0 ->
        materials ResDic +0x48 (main+0xf3f354..0xf3f358), sead::SafeStringBase<char> vtable at main+0x1c7bd90 (GOT
        main+0x1e8a818 -> 0x1c7bd80 + 0x10).

   When TOTK_VR_CONTROL is unset, vr_labo_enabled() is 0 and bw2_vr_install() returns immediately without checking or
   writing any game code or veneer slot. When TOTK_VR_CONTROL is set, bw2_vr_pchtxt_reserved() additionally reserves
   every VR anchor site against TOTK_PCHTXT before bw2_vr_install() runs edition_check. */
#pragma once
#include <TargetConditionals.h>
#include "pchtxt.h"

#if TARGET_OS_OSX
#include "world_survey.h"
#include "../zeldaVR/runtime/vr_camera.h"
#include "../zeldaVR/gfx/totk_vr_link.h"
#include "../zeldaVR/gfx/vr_labo.h"

/* Weak defaults for standalone runtime unit tests that compile game_patches_ns2.c without zeldaVR/gfx or nvn_mtl.m.
   In build/totk-native-bw2, the strong definitions in vr_labo.c, totk_vr.m, totk_vr_link.c, world_survey.c and nvn_mtl.m
   override these. None of these are vr_camera.h's optional hooks (those stay strongly defined in botw_vr_camera.h). */
static _Atomic int bw2_vr_weak_active;
__attribute__((weak)) vr_cam_state *g_vr_headlook;
__attribute__((weak)) _Atomic unsigned g_vr_quest_trace;
__attribute__((weak)) _Atomic int g_vr_quest_fov_on = 1;
__attribute__((weak)) int vr_labo_enabled(void) {
    if (getenv("TOTK_EXPORT_IOS")) return 0;
    const char *control = getenv("TOTK_VR_CONTROL");
    return control && *control;
}
__attribute__((weak)) unsigned char vr_labo_option_permitted(unsigned char show_error) { (void)show_error; return 0; }
__attribute__((weak)) int vr_labo_active(void) { return atomic_load(&bw2_vr_weak_active) && vr_labo_enabled(); }
__attribute__((weak)) void vr_labo_begin(void) { atomic_store(&bw2_vr_weak_active, vr_labo_enabled()); }
__attribute__((weak)) void vr_labo_end(void) { atomic_store(&bw2_vr_weak_active, 0); }
__attribute__((weak)) void vr_camera_control_read(vr_cam_state *out) {
    memset(out, 0, sizeof *out);
    if (g_vr_headlook) *out = *g_vr_headlook;
}
__attribute__((weak)) int vr_link_views(vr_views *out) { (void)out; return 0; }
__attribute__((weak)) int vr_ipd_pct(void) { return 100; }
__attribute__((weak)) void runtime_player_init(Module *m) { (void)m; }
__attribute__((weak)) uintptr_t runtime_player_pos_address(void) { return 0; }

#include "botw_vr_camera.h"
#include "botw_vr_projection.h"
#include "botw_stereo.h"

_Static_assert(BW2_VR_CAMERA_WORDS == 18, "bw2 VR camera veneer word count");
_Static_assert(BW2_VR_PROJ_WORDS == 16, "bw2 VR projection veneer word count");

static void bw2_vr_stereo_install(Module *m) {
    const EditionWord words[] = {
        /* Display-mode request loop (main+0xf3d444) and queued/current bytes (+0x11bd / +0x11be) */
        {0xf3d444, 0x528237a8u /* mov w8, #0x11bd */,      0x528237a8u},
        {0xf3d448, 0x1e204008u /* fmov s8, s0 */,          0x1e204008u},
        {0xf3d44c, 0xaa0003f3u /* mov x19, x0 */,          0xaa0003f3u},
        {0xf3d450, 0x8b080016u /* add x22, x0, x8 */,      0x8b080016u},
        {0xf3d524, 0x394002c8u /* ldrb w8, [x22] */,       0x394002c8u},
        {0xf3d528, 0x7103fd1fu /* cmp w8, #0xff */,        0x7103fd1fu},
        {0xf3d534, 0x390006c8u /* strb w8, [x22, #0x1] */, 0x390006c8u},
        /* Display-mode queue setter (main+0xf39ab0) */
        {0xf39ab0, 0x528237a8u /* mov w8, #0x11bd */,      0x528237a8u},
        {0xf39abc, 0x38286a93u /* strb w19, [x20, x8] */,  0x38286a93u},
        /* Graphics singleton (main+0x1f31520) -> config (+0x380) -> Labo option (+0x10) */
        {0x9f1150, 0x9000aa08u /* adrp x8, main+0x1f31000 */, 0x9000aa08u},
        {0x9f1154, 0x91148108u /* add x8, x8, #0x520 */,      0x91148108u},
        {0x9f1158, 0xf9400108u /* ldr x8, [x8] */,            0xf9400108u},
        {0x9f115c, 0xf941c100u /* ldr x0, [x8, #0x380] */,    0xf941c100u},
        {0xf3870c, 0x39404000u /* ldrb w0, [x0, #0x10] */,    0x39404000u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": VR stereo display request differs from verified 1.9.0");
    botw_stereo_main = m->base;
    fprintf(stderr, "[vr] " EDITION_NAME ": same-frame stereo renderer enabled independently of the game option\n");
}

static void bw2_vr_camera_install(Module *m, uint64_t stub) {
    enum { BW2_VR_CAM_SITE = 0xdb5788u };
    const EditionWord words[] = {
        /* LookAt camera virtual update (main+0xdb5778..0xdb5788) */
        {0xdb5778, 0xaa1303e1u /* mov x1, x19 */,          0xaa1303e1u},
        {0xdb577c, 0xaa1303e0u /* mov x0, x19 */,          0xaa1303e0u},
        {0xdb5780, 0xf8408428u /* ldr x8, [x1], #8 */,     0xf8408428u},
        {0xdb5784, 0xf9401108u /* ldr x8, [x8, #0x20] */,  0xf9401108u},
        {BW2_VR_CAM_SITE, 0xd63f0100u /* blr x8 */,        edition_branch(BW2_VR_CAM_SITE, stub) | 0x80000000u},
        /* Native half-IPD owner ([main+0x1f22ef8] -> +0x40/+0x48 -> entry+0x3f8) */
        {0xf3888c, 0xd0007f55u /* adrp x21, main+0x1f22000 */, 0xd0007f55u},
        {0xf38890, 0x913be2b5u /* add x21, x21, #0xef8 */,     0x913be2b5u},
        {0xf388d0, 0xb9404109u /* ldr w9, [x8, #0x40] */,      0xb9404109u},
        {0xf388d4, 0xf9402508u /* ldr x8, [x8, #0x48] */,      0xf9402508u},
        {0xf388e8, 0xbd43f900u /* ldr s0, [x8, #0x3f8] */,     0xbd43f900u},
        /* Selected camera manager ([main+0x1f26c30] + 0x28 + 0xd0 = +0xf8, index +0xc) */
        {0xdb6adc, 0x9100a000u /* add x0, x0, #0x28 */,    0x9100a000u},
        {0xdb6e34, 0x91034000u /* add x0, x0, #0xd0 */,    0x91034000u},
        {0xdb706c, 0xb9400c08u /* ldr w8, [x0, #0xc] */,   0xb9400c08u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": VR camera update differs from verified 1.9.0");
    uint32_t code[BW2_VR_CAMERA_WORDS] = {
        0xa9be07e0u, 0xa9017be8u, 0xaa1303e0u, 0x52800001u, 0x58000190u, 0xd63f0200u,
        0xa94007e0u, 0xf9400be8u, 0xd63f0100u, 0xaa1303e0u, 0x52800021u, 0x580000b0u,
        0xd63f0200u, 0xf9400ffeu, 0x910083ffu, 0xd65f03c0u, 0u, 0u,
    };
    uintptr_t host = (uintptr_t)runtime_hle_wrap_named((void *)botw_vr_camera_update, "BW2 VR world-camera controller");
    memcpy(code + 16, &host, sizeof host);
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": VR camera veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    botw_vr_camera_state_init(m);
    fprintf(stderr, "[vr] " EDITION_NAME ": camera controller installed at main+%#x, veneer +%#llx\n",
            BW2_VR_CAM_SITE, (unsigned long long)stub);
}

static void bw2_vr_projection_install(Module *m, uint64_t stub) {
    enum { BW2_VR_PROJ_SITE = 0xba9490u };
    const EditionWord words[] = {
        /* Per-eye projection conversion (holder in x22, embedded PerspectiveProjection at +0x288) */
        {0xba9260, 0x910a22d9u /* add x25, x22, #0x288 */,     0x910a22d9u},
        {0xba9300, 0xbd033ac2u /* str s2, [x22, #0x338] */,    0xbd033ac2u},
        {0xba9304, 0x390a42cau /* strb w10, [x22, #0x290] */,  0x390a42cau},
        {0xba937c, 0xf90112d9u /* str x25, [x22, #0x220] */,   0xf90112d9u},
        {0xba9380, 0xf94042c9u /* ldr x9, [x22, #0x80] */,     0xf94042c9u},
        {0xba9438, 0x794122c8u /* ldrh w8, [x22, #0x90] */,    0x794122c8u},
        {0xba943c, 0x7214011fu /* tst w8, #0x1000 */,          0x7214011fu},
        {0xba948c, 0xf9401108u /* ldr x8, [x8, #0x20] */,      0xf9401108u},
        {BW2_VR_PROJ_SITE, 0xd63f0100u /* blr x8 */,           edition_branch(BW2_VR_PROJ_SITE, stub) | 0x80000000u},
        {0xba9494, 0xf9010ed8u /* str x24, [x22, #0x218] */,   0xf9010ed8u},
        /* PerspectiveProjection getters & doUpdateMatrix (vtable main+0x1dc3978) */
        {0xb6d3c4, 0xbd40a000u /* ldr s0, [x0, #0xa0] */,      0xbd40a000u},
        {0xb6d3cc, 0xbd40b000u /* ldr s0, [x0, #0xb0] */,      0xbd40b000u},
        {0xb6d3d4, 0xbd40b400u /* ldr s0, [x0, #0xb4] */,      0xbd40b400u},
        {0xb6d3e8, 0xbd409800u /* ldr s0, [x0, #0x98] */,      0xbd409800u},
        {0xb6d3f4, 0x2d558801u /* ldp s1, s2, [x0, #0xac] */,  0x2d558801u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": VR projection conversion differs from verified 1.9.0");
    uint32_t code[BW2_VR_PROJ_WORDS] = {
        0xd10083ffu, 0xf9000ffeu, 0xd63f0100u, 0xf9000be0u, 0xaa1603e0u, 0xd503201fu,
        0xd503201fu, 0x580000f0u, 0xd63f0200u, 0xf9400be0u, 0xf9400ffeu, 0x910083ffu,
        0xd65f03c0u, 0xd503201fu, 0u, 0u,
    };
    uintptr_t host = (uintptr_t)runtime_hle_wrap_named((void *)botw_vr_projection_prepare, "BW2 VR per-eye projection");
    memcpy(code + 14, &host, sizeof host);
    edition_place(m, stub, code, sizeof code, EDITION_NAME ": VR projection veneer space in use");
    edition_write(m, words, BW2_COUNT(words));
    fprintf(stderr, "[vr] " EDITION_NAME ": per-eye projection hook at main+%#x, veneer +%#llx\n",
            BW2_VR_PROJ_SITE, (unsigned long long)stub);
}

static void bw2_vr_head_check(Module *m) {
    const EditionWord words[] = {
        /* SetMaterialVisible::oneShot_ (actor+0x4e0 -> model, +0x40 units, vtable+0x1b0 setMaterialVisible) */
        {0x3a4be8, 0xf9427114u /* ldr x20, [x8, #0x4e0] */,  0xf9427114u},
        {0x3a4c40, 0xf9402288u /* ldr x8, [x20, #0x40] */,   0xf9402288u},
        {0x3a4c54, 0xf940d929u /* ldr x9, [x9, #0x1b0] */,   0xf940d929u},
        /* Model::searchMaterialIndex (+0x38 unit count, vtable+0xc0 searchMaterialIndex) */
        {0xc34af4, 0xb9803808u /* ldrsw x8, [x0, #0x38] */,  0xb9803808u},
        {0xc34b1c, 0xf9406108u /* ldr x8, [x8, #0xc0] */,    0xf9406108u},
        /* Model unit resource (+0xe0) -> materials ResDic (+0x48) */
        {0xf3f354, 0xf94072e8u /* ldr x8, [x23, #0xe0] */,   0xf94072e8u},
        {0xf3f358, 0xf9402500u /* ldr x0, [x8, #0x48] */,    0xf9402500u},
        /* PlayerInfo::sInstance (main+0x1efd308), PlayerInfo::getPlayer (+0x60), Player::postCalc mPos (+0x1788..+0x1790
           written alongside Actor::mMtx +0x3a4/+0x3b4/+0x3c4) & BaseProc::mName (+0x10 after vtable at +0x8) */
        {0x961418, 0x9000acf6u /* adrp x22, main+0x1efd000 */, 0x9000acf6u},
        {0x96141c, 0xf94186d3u /* ldr x19, [x22, #0x308] */,   0xf94186d3u},
        {0x96167c, 0xf9403001u /* ldr x1, [x0, #0x60] */,      0xf9403001u},
        {0x96e170, 0xbd178a60u /* str s0, [x19, #0x1788] */,   0xbd178a60u},
        {0x96e174, 0xbd178e61u /* str s1, [x19, #0x178c] */,   0xbd178e61u},
        {0x96e178, 0xbd179262u /* str s2, [x19, #0x1790] */,   0xbd179262u},
        {0x96e17c, 0xbd03a660u /* str s0, [x19, #0x3a4] */,    0xbd03a660u},
        {0x96e180, 0xbd03b661u /* str s1, [x19, #0x3b4] */,    0xbd03b661u},
        {0x96e184, 0xbd03c662u /* str s2, [x19, #0x3c4] */,    0xbd03c662u},
        {0x13c3d04, 0xf9000668u /* str x8, [x19, #0x8] */,     0xf9000668u},
    };
    edition_check(m, words, BW2_COUNT(words), EDITION_NAME ": VR head visibility code differs from verified 1.9.0");
}

/* Conditional TOTK_PCHTXT reservation for all 59 BW2 VR anchor sites when TOTK_VR_CONTROL is enabled.
   Kept separate from bw2_pchtxt_sites.h (non-VR unconditional sites) so VR-off mod runs remain unaffected and
   bw2_pchtxt_sites.h / bw2_runtime_sites.txt stay synced cleanly with test_bw2_mod_sites.py. */
static const PchtxtSite bw2_vr_pchtxt_sites[] = {
    {0x3a4be8, 0x4}, {0x3a4c40, 0x4}, {0x3a4c54, 0x4},
    {0x961418, 0x4}, {0x96141c, 0x4}, {0x96167c, 0x4},
    {0x96e170, 0x4}, {0x96e174, 0x4}, {0x96e178, 0x4}, {0x96e17c, 0x4}, {0x96e180, 0x4}, {0x96e184, 0x4},
    {0x9f1150, 0x4}, {0x9f1154, 0x4}, {0x9f1158, 0x4}, {0x9f115c, 0x4},
    {0xb6d3c4, 0x4}, {0xb6d3cc, 0x4}, {0xb6d3d4, 0x4}, {0xb6d3e8, 0x4}, {0xb6d3f4, 0x4},
    {0xba9260, 0x4}, {0xba9300, 0x4}, {0xba9304, 0x4}, {0xba937c, 0x4}, {0xba9380, 0x4},
    {0xba9438, 0x4}, {0xba943c, 0x4}, {0xba948c, 0x4}, {0xba9490, 0x4}, {0xba9494, 0x4},
    {0xc34af4, 0x4}, {0xc34b1c, 0x4},
    {0xdb5778, 0x4}, {0xdb577c, 0x4}, {0xdb5780, 0x4}, {0xdb5784, 0x4}, {0xdb5788, 0x4},
    {0xdb6adc, 0x4}, {0xdb6e34, 0x4}, {0xdb706c, 0x4},
    {0xf3870c, 0x4}, {0xf3888c, 0x4}, {0xf38890, 0x4}, {0xf388d0, 0x4}, {0xf388d4, 0x4}, {0xf388e8, 0x4},
    {0xf39ab0, 0x4}, {0xf39abc, 0x4},
    {0xf3d444, 0x4}, {0xf3d448, 0x4}, {0xf3d44c, 0x4}, {0xf3d450, 0x4}, {0xf3d524, 0x4}, {0xf3d528, 0x4}, {0xf3d534, 0x4},
    {0xf3f354, 0x4}, {0xf3f358, 0x4},
    {0x13c3d04, 0x4},
};

static inline const PchtxtSite *bw2_vr_pchtxt_reserved(size_t *out_count) {
    if (!vr_labo_enabled()) { *out_count = 0; return NULL; }
    *out_count = sizeof bw2_vr_pchtxt_sites / sizeof *bw2_vr_pchtxt_sites;
    return bw2_vr_pchtxt_sites;
}

static void bw2_vr_install(Module *m, uint64_t block) {
    if (!vr_labo_enabled()) return;
    bw2_vr_stereo_install(m);
    bw2_vr_camera_install(m, block + BW2_VR_CAMERA);
    bw2_vr_projection_install(m, block + BW2_VR_PROJ);
    bw2_vr_head_check(m);
}

/* Hook per-present stereo tick into game_patches_ns2.c's runtime_frame_step_update(now_ns) without touching
   game_patches_ns2.c. Zero cost when VR is disabled (botw_stereo_main == NULL). */
static inline void bw2_frame_step_and_vr_tick(uint64_t now_ns) {
    edition_frame_step_update(now_ns);
    botw_stereo_tick(now_ns);
}
#define edition_frame_step_update(now_ns) bw2_frame_step_and_vr_tick(now_ns)
#else
static inline const PchtxtSite *bw2_vr_pchtxt_reserved(size_t *out_count) { *out_count = 0; return NULL; }
static inline void bw2_vr_install(Module *m, uint64_t block) { (void)m; (void)block; }
#endif
