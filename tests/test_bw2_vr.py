"""Breath of the Wild NS2 (GAME_BOTW2) zeldaVR / Labo stereo rendering verification:
- Patch-area tail slot contract (BW2_VR_CAMERA=1280, BW2_VR_PROJ=1408, strictly in 1280..1535, disjoint from Track 2's 976..1263);
- Retail-word verification (edition_check) across all 4 VR subsystems (stereo display mode, LookAt head camera,
  per-eye projection preparation, and first-person head/headgear hiding);
- Native ARM64 execution of generated camera & projection veneers, stereo mode queueing, IPD propagation,
  per-eye overscan projection intrinsics, and head/headgear material visibility toggling;
- Zero intrusion on the default non-VR path (TOTK_VR_CONTROL unset) and TOTK_EXPORT_IOS=1;
- Mac GAME_BOTW2 compilation of zeldaVR/gfx (vr_labo.c, vr_labo_shader.m, totk_vr.m), iOS TARGET_OS_IPHONE
  syntax-check zero regression, and vr_fake_headset offline closed-loop selftest."""
from pathlib import Path
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
RUNTIME = TOTK / 'runtime'
ZELDAVR = ROOT / 'zeldaVR'

# All 59 verified BW2 retail instruction words in bw2_vr.h grouped by subsystem error fragment.
VR_ANCHORS = (
    # Subsystem 1: stereo display mode (14 words)
    ('f3d444', 'VR stereo display request'), ('f3d448', 'VR stereo display request'),
    ('f3d44c', 'VR stereo display request'), ('f3d450', 'VR stereo display request'),
    ('f3d524', 'VR stereo display request'), ('f3d528', 'VR stereo display request'),
    ('f3d534', 'VR stereo display request'), ('f39ab0', 'VR stereo display request'),
    ('f39abc', 'VR stereo display request'), ('9f1150', 'VR stereo display request'),
    ('9f1154', 'VR stereo display request'), ('9f1158', 'VR stereo display request'),
    ('9f115c', 'VR stereo display request'), ('f3870c', 'VR stereo display request'),
    # Subsystem 2: LookAt head camera + half-IPD + selector (13 words)
    ('db5778', 'VR camera update'), ('db577c', 'VR camera update'),
    ('db5780', 'VR camera update'), ('db5784', 'VR camera update'),
    ('db5788', 'VR camera update'), ('f3888c', 'VR camera update'),
    ('f38890', 'VR camera update'), ('f388d0', 'VR camera update'),
    ('f388d4', 'VR camera update'), ('f388e8', 'VR camera update'),
    ('db6adc', 'VR camera update'), ('db6e34', 'VR camera update'),
    ('db706c', 'VR camera update'),
    # Subsystem 3: per-eye projection conversion + PerspectiveProjection (15 words)
    ('ba9260', 'VR projection conversion'), ('ba9300', 'VR projection conversion'),
    ('ba9304', 'VR projection conversion'), ('ba937c', 'VR projection conversion'),
    ('ba9380', 'VR projection conversion'), ('ba9438', 'VR projection conversion'),
    ('ba943c', 'VR projection conversion'), ('ba948c', 'VR projection conversion'),
    ('ba9490', 'VR projection conversion'), ('ba9494', 'VR projection conversion'),
    ('b6d3c4', 'VR projection conversion'), ('b6d3cc', 'VR projection conversion'),
    ('b6d3d4', 'VR projection conversion'), ('b6d3e8', 'VR projection conversion'),
    ('b6d3f4', 'VR projection conversion'),
    # Subsystem 4: first-person head/headgear visibility & live Player+0x1788 position (17 words)
    ('3a4be8', 'VR head visibility code'), ('3a4c40', 'VR head visibility code'),
    ('3a4c54', 'VR head visibility code'), ('c34af4', 'VR head visibility code'),
    ('c34b1c', 'VR head visibility code'), ('f3f354', 'VR head visibility code'),
    ('f3f358', 'VR head visibility code'), ('961418', 'VR head visibility code'),
    ('96141c', 'VR head visibility code'), ('96167c', 'VR head visibility code'),
    ('96e170', 'VR head visibility code'), ('96e174', 'VR head visibility code'),
    ('96e178', 'VR head visibility code'), ('96e17c', 'VR head visibility code'),
    ('96e180', 'VR head visibility code'), ('96e184', 'VR head visibility code'),
    ('13c3d04', 'VR head visibility code'),
)

# Verified BW2 NVN2 shader keys (nvn2-ctl48-zero-08-20-30) in zeldaVR/gfx/vr_labo.c.
BW2_SHADER_PAIR = (
    '72636fadbfc93d18a70a0952bf68eb2ccde0b9c76f05658d5e74a72fcb35155a',
    'a2047493adbd566afca670cd8305c2a6bf52cec94c96cf258aeac267c21fcd5d',
)
BW2_LENS_PRIMARY = (
    'bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4',
    '6b6b84c96d1860daf15e6fe98af109cd2d58a3a69e004d7effbeb2bd470fc08e',
)
BW2_LENS_ALL = (
    BW2_LENS_PRIMARY,
    ('bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4',
     'd81c99a2cd2643d4164b07bcbc9f95ff6f1a32479a4bae2a0b25ada50d51370d'),
    ('bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4',
     'e1a6d73762b9897aa32987dceff63d4ce1a7e6ffc5fe61ab9dd96582836df9a9'),
    ('bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4',
     '1baae46b68bbc632539b38d01518bd13669f5dc23946844c9167d1f64d4b7c2c'),
)
BW2_MASK_PAIR = (
    '6567c551601f7e28de9b08f072e8173d8e1d690f115d4be89f794deab623076b',
    '807a5846ecde9a52d7c914fcbe3dcd5865cb5cd81d5d9afc5093cf13cb70763a',
)
BW2_PLAIN_MESH_VS = '6567c551601f7e28de9b08f072e8173d8e1d690f115d4be89f794deab623076b'
BW2_UI_WIDGET_VS = (
    'b903380d47275659348b84f4f5778b92b5641d112d95d90d76f4ff24a92a928e',
    '736cc3aa047d6dd95266490b26bd6a1819c4cef53bf26e56cd253015cf5b2c1e',
    'c31757da3e933c347e748665e4a039d94bbda216968b0a07a21660ca5a02fd51',
    '82ef8c1458c8d9386bcee06842a49bb198f7396cd79f8a102b446cdab4987a2e',
    'ea5e265d6fec4b028ae1b1f43109836707b9711f85dd7658f8224b0139b01a51',
    '34a15a46d389a8f56569673e91e04ca94f0919e29d13d0b82c23298c4d5effdd',
    '890f8af129df958aeb20fbcd26a2e9c7fb3ff2dcb2bd877d320a1bc7b120d75e',
    '8a37fd3f319378dc64f419da3c981e9e9081a15e9d8fe225f50ec42978eff7a6',
)
BW2_UI_TEXT_VS = (
    '3a52bbbb5ea8f23436065605db354f73c651ef308c2deb7829873b253dcddc3e',
    '720025a9d76c5c474fc0999b3e1042437fc63ab8e11c7b99f1ecad92d6ab9bb2',
)

PROBE_C = r'''
#include "runtime.h"
#include "game_patches.h"
#include "world_survey.h"
#include "../zeldaVR/runtime/vr_camera.h"
#include "../zeldaVR/runtime/vr_view_math.h"
#include "../zeldaVR/gfx/totk_vr_link.h"
#include "../zeldaVR/gfx/vr_labo.h"
#include "../zeldaVR/gfx/vr_projection.h"
#include <libkern/OSCacheControl.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

_Noreturn void runtime_fail(const char *message) {
    printf("runtime_fail: %s\n", message);
    exit(3);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 1000000000ULL; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }

/* Strong override of bw2_vr.h weak stub for deterministic headset views;
   runtime_player_init / runtime_player_pos_address come from the real world_survey.c. */
static vr_views g_test_views;
static int g_test_views_valid;
int vr_link_views(vr_views *out) {
    if (!g_test_views_valid) return 0;
    *out = g_test_views;
    return 1;
}

extern int runtime_camera_distance_available(void);
extern int runtime_camera_distance_cm(void);
extern void runtime_camera_distance_set(int cm);
extern int runtime_vr_base_view(float out[12]);

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum {
    FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000,
    KEY_OFF = 0x1fa0000, PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000,
    BLOCK = 0x23178b0,
    BW2_GFX = 0x1f31520, BW2_HALF_POOL = 0x1f22ef8, BW2_CAM_MGR = 0x1f26c30,
    BW2_PERSP_VT = 0x1dc3978, BW2_PLAYER_INFO = 0x1efd308, BW2_PLAYER_INFO_VT = 0x1d90670,
    BW2_PLAYER_VT = 0x1d90698, BW2_PLAYER_POS_OFF = 0x1788, BW2_SAFESTR_VT = 0x1c7bd90,
};

/* Base BW2 camera/aspect/pouch/fov sites needed when TOTK_REALTIME=0 TOTK_OUTPUT_RES=0 TOTK_MOUSE_DIRECT=0. */
static const struct { uint32_t off, word; } BASE_SITES[] = {
    {0xdb6de0, 0x39006276}, {0xdb6de4, 0xbd00ca60}, {0xdb6de8, 0xbd407680}, {0xdb6dec, 0x97f6d911}, {0xb6d248, 0xbd00a000},
    {0xdb6df0, 0xbd406e80}, {0xdb6df4, 0x39006276}, {0xdb6df8, 0xbd00aa60}, {0xdb6dfc, 0xbd407280}, {0xdb6e00, 0x39006276},
    {0xdb6e04, 0xbd00ae60}, {0xdb6e08, 0x2d4806a0}, {0xdb6e0c, 0x2d470ea2}, {0xdb6e10, 0x39006276}, {0xdb6e14, 0x1e233821},
    {0xdb6e18, 0x1e223800}, {0xdb6e1c, 0x1e211800}, {0xdb6e20, 0xbd00c260},
    {0x9e768c, 0x9406172e}, {0x9eac98, 0xa94a2269}, {0x9eac9c, 0xbd407920}, {0x9eaca0, 0xbd00b500}, {0x9eaca4, 0xbd407d20},
    {0x9eacac, 0x39002109}, {0x9eacb0, 0xbd00b900}, {0x9eacb4, 0xa94a0268}, {0x9eacbc, 0xbd407500}, {0x9eacc8, 0x1406095a},
};

static const struct { uint32_t off, word; } VR_SITES[] = {
    /* Stereo display request + setter + graphics/config owner */
    {0xf3d444, 0x528237a8}, {0xf3d448, 0x1e204008}, {0xf3d44c, 0xaa0003f3}, {0xf3d450, 0x8b080016},
    {0xf3d524, 0x394002c8}, {0xf3d528, 0x7103fd1f}, {0xf3d534, 0x390006c8},
    {0xf39ab0, 0x528237a8}, {0xf39abc, 0x38286a93},
    {0x9f1150, 0x9000aa08}, {0x9f1154, 0x91148108}, {0x9f1158, 0xf9400108}, {0x9f115c, 0xf941c100}, {0xf3870c, 0x39404000},
    /* Camera LookAt + half-IPD + selector */
    {0xdb5778, 0xaa1303e1}, {0xdb577c, 0xaa1303e0}, {0xdb5780, 0xf8408428}, {0xdb5784, 0xf9401108}, {0xdb5788, 0xd63f0100},
    {0xf3888c, 0xd0007f55}, {0xf38890, 0x913be2b5}, {0xf388d0, 0xb9404109}, {0xf388d4, 0xf9402508}, {0xf388e8, 0xbd43f900},
    {0xdb6adc, 0x9100a000}, {0xdb6e34, 0x91034000}, {0xdb706c, 0xb9400c08},
    /* Per-eye projection conversion + PerspectiveProjection */
    {0xba9260, 0x910a22d9}, {0xba9300, 0xbd033ac2}, {0xba9304, 0x390a42ca}, {0xba937c, 0xf90112d9},
    {0xba9380, 0xf94042c9}, {0xba9438, 0x794122c8}, {0xba943c, 0x7214011f}, {0xba948c, 0xf9401108},
    {0xba9490, 0xd63f0100}, {0xba9494, 0xf9010ed8},
    {0xb6d3c4, 0xbd40a000}, {0xb6d3cc, 0xbd40b000}, {0xb6d3d4, 0xbd40b400}, {0xb6d3e8, 0xbd409800}, {0xb6d3f4, 0x2d558801},
    /* Head / headgear material visibility & live Player+0x1788 position */
    {0x3a4be8, 0xf9427114}, {0x3a4c40, 0xf9402288}, {0x3a4c54, 0xf940d929},
    {0xc34af4, 0xb9803808}, {0xc34b1c, 0xf9406108},
    {0xf3f354, 0xf94072e8}, {0xf3f358, 0xf9402500},
    {0x961418, 0x9000acf6}, {0x96141c, 0xf94186d3}, {0x96167c, 0xf9403001},
    {0x96e170, 0xbd178a60}, {0x96e174, 0xbd178e61}, {0x96e178, 0xbd179262},
    {0x96e17c, 0xbd03a660}, {0x96e180, 0xbd03b661}, {0x96e184, 0xbd03c662},
    {0x13c3d04, 0xf9000668},
};

static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static void put(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }
static void put64(uint64_t off, uint64_t v) { memcpy(m.base + off, &v, 8); }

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

/* Helpers to invoke the patched BL at main+0xdb5788 (camera veneer) and main+0xba9490 (projection veneer).
   The instruction right after the BL holds br x28 (0xd61f0380) because BL overwrites x30 with site+4. */
extern void call_cam_site(void *site_bl, void *camera, void *mtx_out, void *do_update_fn);
extern uint64_t call_proj_site(void *site_bl, void *holder, void *orig_fn, uint64_t orig_arg0);
__asm__(
    ".text\n.p2align 2\n"
    ".globl _call_cam_site\n_call_cam_site:\n"
    "  stp x29, x30, [sp, #-32]!\n"
    "  stp x19, x28, [sp, #16]\n"
    "  mov x29, sp\n"
    "  mov x16, x0\n"
    "  mov x19, x1\n"
    "  mov x0, x1\n"
    "  mov x1, x2\n"
    "  mov x8, x3\n"
    "  adr x28, 1f\n"
    "  br x16\n"
    "1:\n"
    "  ldp x19, x28, [sp, #16]\n"
    "  ldp x29, x30, [sp], #32\n"
    "  ret\n"
    ".globl _call_proj_site\n_call_proj_site:\n"
    "  stp x29, x30, [sp, #-32]!\n"
    "  stp x22, x28, [sp, #16]\n"
    "  mov x29, sp\n"
    "  mov x16, x0\n"
    "  mov x22, x1\n"
    "  mov x8, x2\n"
    "  mov x0, x3\n"
    "  adr x28, 2f\n"
    "  br x16\n"
    "2:\n"
    "  ldp x22, x28, [sp, #16]\n"
    "  ldp x29, x30, [sp], #32\n"
    "  ret\n"
);

/* Fake LookAtCamera::doUpdateMatrix: builds an identity-rotation view matrix from pose at camera+0x38. */
static int g_do_update_calls;
static float g_seen_eye_on_entry[3];
static void fake_lookat_update(uint8_t *camera, float *mtx_out) {
    g_do_update_calls++;
    float pose[9];
    memcpy(pose, camera + 0x38, sizeof pose);
    memcpy(g_seen_eye_on_entry, pose, 12);
    float m34[12] = {
        1, 0, 0, -pose[0],
        0, 1, 0, -pose[1],
        0, 0, 1, -pose[2],
    };
    memcpy(mtx_out, m34, sizeof m34);
}

static int g_proj_orig_calls;
static uint64_t fake_proj_orig(uint64_t arg) {
    g_proj_orig_calls++;
    return arg ^ 0x55aaULL;
}

/* Fake head & headgear model units for botw_vr_head.h testing. */
static int g_head_search_calls, g_head_bad_vtable;
static int g_head_vis_state[6];      /* indices 0..4 for Link's head materials, 5 unused */
static int g_gear_vis_state[2];      /* 2 materials on Armor_Default_Head */
static uintptr_t g_link_unit_ptr, g_gear_unit_ptr;

typedef struct { const void *vtable; const char *text; } FakeSafeString;
static int32_t fake_search_material(void *unit, const FakeSafeString *name) {
    (void)unit;
    g_head_search_calls++;
    if ((uintptr_t)name->vtable != (uintptr_t)m.base + BW2_SAFESTR_VT) g_head_bad_vtable++;
    static const char *const kNames[5] = {"Mt_Face", "Mt_Head", "Mt_Eyeball_L", "Mt_Eyeball_R", "Mt_Eyelashes"};
    for (int i = 0; i < 5; i++) if (!strcmp(name->text, kNames[i])) return i;
    return -1;
}
static void fake_set_material_visible(void *unit, int32_t index, bool visible) {
    if ((uintptr_t)unit == g_link_unit_ptr && index >= 0 && index < 5) g_head_vis_state[index] = visible ? 1 : -1;
    if ((uintptr_t)unit == g_gear_unit_ptr && index >= 0 && index < 2) g_gear_vis_state[index] = visible ? 1 : -1;
}

static void run_functional_tests(void) {
    /* 1. Verify stereo display mode request, IPD propagation, and game-option refusal. */
    _Alignas(16) uint8_t gfx[0x1200] = {0};
    _Alignas(16) uint8_t cfg[0x40] = {0};
    uintptr_t cfg_p = (uintptr_t)cfg, gfx_p = (uintptr_t)gfx;
    memcpy(gfx + 0x380, &cfg_p, 8);
    gfx[0x11bd] = 0xff; /* pending = none */
    gfx[0x11be] = 0;    /* current = docked 2D */
    put64(BW2_GFX, gfx_p);

    _Alignas(16) uint8_t half_pool[0x80] = {0};
    _Alignas(16) uint8_t half_entry0[0x420] = {0};
    _Alignas(16) uint8_t half_entry1[0x420] = {0};
    uintptr_t half_arr[2] = {(uintptr_t)half_entry0, (uintptr_t)half_entry1};
    uint32_t half_count = 2;
    uintptr_t half_arr_p = (uintptr_t)half_arr;
    memcpy(half_pool + 0x40, &half_count, 4);
    memcpy(half_pool + 0x48, &half_arr_p, 8);
    put64(BW2_HALF_POOL, (uintptr_t)half_pool);

    g_test_views_valid = 1;
    g_test_views.ipd = 0.064f;
    float lf[4] = {-0.942f, 0.698f, 0.768f, -0.890f};
    float rf[4] = {-0.698f, 0.942f, 0.768f, -0.890f};
    memcpy(g_test_views.fov[0], lf, sizeof lf);
    memcpy(g_test_views.fov[1], rf, sizeof rf);

    /* Option unexpectedly set -> must refuse to queue stereo mode 2. */
    cfg[0x10] = 1;
    runtime_frame_step_update(1000000ULL);
    CHECK(gfx[0x11bd] == 0xff, "option=1 must not queue mode 2 (got %u)", gfx[0x11bd]);
    CHECK(!vr_labo_active(), "option=1 must keep vr_labo_active off");

    /* Option clear -> queues mode 2 without touching config+0x10. */
    cfg[0x10] = 0;
    runtime_frame_step_update(2000000ULL);
    CHECK(gfx[0x11bd] == 2 && cfg[0x10] == 0, "expected queued mode 2, got pending=%u option=%u", gfx[0x11bd], cfg[0x10]);
    CHECK(!vr_labo_active(), "vr_labo_active stays 0 until current>=2");

    /* Game applies mode 2 -> vr_labo_active becomes 1 and native half-IPD is written. */
    gfx[0x11bd] = 0xff;
    gfx[0x11be] = 2;
    runtime_frame_step_update(3000000ULL);
    CHECK(vr_labo_active() == 1, "vr_labo_active should be 1 when current==2");
    float got_half = 0;
    memcpy(&got_half, half_entry1 + 0x3f8, 4);
    CHECK(fabsf(got_half - 0.032f) < 1e-6f, "native half-IPD expected 0.032, got %g", got_half);

    /* Option becoming non-zero while active must immediately clear vr_labo_active (no stale active leak). */
    cfg[0x10] = 1;
    runtime_frame_step_update(3500000ULL);
    CHECK(vr_labo_active() == 0, "option=1 while active must clear vr_labo_active");
    cfg[0x10] = 0;
    runtime_frame_step_update(3600000ULL);
    CHECK(vr_labo_active() == 1, "clearing option with current==2 should re-enable vr_labo_active");

    /* Verify BW2 NVN2 Labo shader key matchers (with and without translator suffix) and reject Switch 1 hashes. */
    CHECK(vr_labo_shader_pair("72636fadbfc93d18a70a0952bf68eb2ccde0b9c76f05658d5e74a72fcb35155a-b7530f698e76_b",
                              "a2047493adbd566afca670cd8305c2a6bf52cec94c96cf258aeac267c21fcd5d-b7530f698e76_b") == 1,
          "BW2 FXAA shader pair must match");
    CHECK(vr_labo_shader_pair("5e9f57168d89a543a537832326b844bcba3255df655c10dc9359cb195304e897",
                              "bd7ffdd435c6c3bc997653d5fb9a0cc7f2f411dd51ce88c3cafe6574c8624908") == 0,
          "Switch 1 FXAA shader pair must not match BW2");
    static const char *const kLensFs[4] = {
        "6b6b84c96d1860daf15e6fe98af109cd2d58a3a69e004d7effbeb2bd470fc08e",
        "d81c99a2cd2643d4164b07bcbc9f95ff6f1a32479a4bae2a0b25ada50d51370d",
        "e1a6d73762b9897aa32987dceff63d4ce1a7e6ffc5fe61ab9dd96582836df9a9",
        "1baae46b68bbc632539b38d01518bd13669f5dc23946844c9167d1f64d4b7c2c",
    };
    for (int i = 0; i < 4; i++)
        CHECK(vr_labo_lens_pair("bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4-b7530f698e76_b",
                                kLensFs[i]) == 1, "BW2 lens pair %d must match", i);
    CHECK(vr_labo_lens_pair("4e08f0d81ca7280655a107f48dbba6363b0bdf6c5e07c9280c3447878a69675c",
                            "9c8053675febfbb451eb9a9d6abf807e7f7e43045b663c6fc4b4c0fe381403e6") == 0,
          "Switch 1 1.9.0 lens pair must not match BW2");
    CHECK(vr_labo_mask_pair("6567c551601f7e28de9b08f072e8173d8e1d690f115d4be89f794deab623076b-b7530f698e76_b",
                            "807a5846ecde9a52d7c914fcbe3dcd5865cb5cd81d5d9afc5093cf13cb70763a-b7530f698e76_b") == 1,
          "BW2 mask pair must match");
    CHECK(vr_labo_plain_mesh("6567c551601f7e28de9b08f072e8173d8e1d690f115d4be89f794deab623076b") == 1,
          "BW2 plain mesh VS must match");
    CHECK(vr_native_ui_vertex("b903380d47275659348b84f4f5778b92b5641d112d95d90d76f4ff24a92a928e") == 1 &&
          vr_native_ui_vertex("890f8af129df958aeb20fbcd26a2e9c7fb3ff2dcb2bd877d320a1bc7b120d75e") == 1 &&
          vr_native_ui_vertex("3a52bbbb5ea8f23436065605db354f73c651ef308c2deb7829873b253dcddc3e") == 1 &&
          vr_native_ui_text_vertex("3a52bbbb5ea8f23436065605db354f73c651ef308c2deb7829873b253dcddc3e") == 1 &&
          vr_native_ui_text_vertex("720025a9d76c5c474fc0999b3e1042437fc63ab8e11c7b99f1ecad92d6ab9bb2") == 1 &&
          vr_native_ui_text_vertex("b903380d47275659348b84f4f5778b92b5641d112d95d90d76f4ff24a92a928e") == 0,
          "BW2 UI widget / text VS matchers failed");

    /* 2. Build fake CameraManager, selected camera, unselected camera, and Link/headgear actors. */
    _Alignas(16) uint8_t cam_mgr[0x140] = {0};
    _Alignas(16) uint8_t cam_sel[0x80] = {0};
    _Alignas(16) uint8_t cam_other[0x80] = {0};
    int32_t sel_idx = 1;
    uintptr_t sel_p = (uintptr_t)cam_sel;
    uintptr_t mgr_persp_vt = (uintptr_t)m.base + BW2_PERSP_VT;
    memcpy(cam_mgr + 0x38, &mgr_persp_vt, 8); /* main view PerspectiveProjection vtable (botw_aspect_apply) */
    memcpy(cam_mgr + 0xf8 + 0xc, &sel_idx, 4);
    memcpy(cam_mgr + 0xf8 + 0x10 + 8, &sel_p, 8);
    put64(BW2_CAM_MGR, (uintptr_t)cam_mgr);

    /* Fake Link + Armor_Default_Head actors in heap memory for botw_vr_head.h and real world_survey.c player position. */
    uint8_t *player_info = calloc(1, 0x100);
    uint8_t *player_actor = calloc(1, 0x2000);
    uint8_t *gear_actor = calloc(1, 0x1000);
    uint8_t *link_model = calloc(1, 0x100);
    uint8_t *gear_model = calloc(1, 0x100);
    uint8_t *link_unit = calloc(1, 0x100);
    uint8_t *gear_unit = calloc(1, 0x100);
    uint8_t *gear_res = calloc(1, 0x100);
    uint8_t *gear_dic = calloc(1, 0x100);
    void **unit_vt = calloc(0x200 / 8, sizeof(void *));
    unit_vt[0xc0 / 8] = (void *)fake_search_material;
    unit_vt[0x1b0 / 8] = (void *)fake_set_material_visible;
    g_link_unit_ptr = (uintptr_t)link_unit;
    g_gear_unit_ptr = (uintptr_t)gear_unit;

    uintptr_t info_vt = (uintptr_t)m.base + BW2_PLAYER_INFO_VT;
    uintptr_t actor_vt = (uintptr_t)m.base + BW2_PLAYER_VT;
    const char *player_name = "Player";
    const char *gear_name = "Armor_Default_Head";
    memcpy(player_actor, &actor_vt, 8);
    memcpy(player_actor + 0x10, &player_name, 8);
    memcpy(player_actor + 0x4e0, &link_model, 8);
    memcpy(player_actor + 0x80, &gear_actor, 8); /* direct pointer from Link's actor to headgear */
    float live_pos[3] = {10.0f, 20.0f, 30.0f};
    memcpy(player_actor + BW2_PLAYER_POS_OFF, live_pos, sizeof live_pos);
    memcpy(gear_actor, &actor_vt, 8);
    memcpy(gear_actor + 0x10, &gear_name, 8);
    memcpy(gear_actor + 0x4e0, &gear_model, 8);

    void *link_unit_wrap = link_unit;
    void *link_units_arr[1] = {&link_unit_wrap};
    int32_t one_unit = 1;
    memcpy(link_model + 0x38, &one_unit, 4);
    uintptr_t link_arr_p = (uintptr_t)link_units_arr;
    memcpy(link_model + 0x40, &link_arr_p, 8);
    memcpy(link_unit, &unit_vt, 8);

    void *gear_unit_wrap = gear_unit;
    void *gear_units_arr[1] = {&gear_unit_wrap};
    memcpy(gear_model + 0x38, &one_unit, 4);
    uintptr_t gear_arr_p = (uintptr_t)gear_units_arr;
    memcpy(gear_model + 0x40, &gear_arr_p, 8);
    memcpy(gear_unit, &unit_vt, 8);
    memcpy(gear_unit + 0xe0, &gear_res, 8);
    memcpy(gear_res + 0x48, &gear_dic, 8);
    int32_t mat_count = 2;
    memcpy(gear_dic + 4, &mat_count, 4);
    struct { uint16_t len; char s[16]; } m0 = {7, "Mt_Hair"}, m1 = {8, "Mt_Cap_A"};
    uintptr_t m0p = (uintptr_t)&m0, m1p = (uintptr_t)&m1;
    memcpy(gear_dic + 0x18 + 8, &m0p, 8);
    memcpy(gear_dic + 0x18 + 16 + 8, &m1p, 8);

    /* Validate the REAL world_survey.c runtime_player_pos_address() against null, bad vtables, bad coords, and valid live Player+0x1788. */
    put64(BW2_PLAYER_INFO, 0);
    CHECK(runtime_player_pos_address() == 0, "null PlayerInfo must yield 0");
    memcpy(player_info + 0x60, &player_actor, 8);
    put64(BW2_PLAYER_INFO, (uintptr_t)player_info);
    CHECK(runtime_player_pos_address() == 0, "wrong PlayerInfo vtable must yield 0");
    memcpy(player_info, &info_vt, 8);
    uintptr_t bad_vt = (uintptr_t)m.base + 0x1234;
    memcpy(player_actor, &bad_vt, 8);
    CHECK(runtime_player_pos_address() == 0, "wrong Player vtable must yield 0");
    memcpy(player_actor, &actor_vt, 8);
    float oob_pos[3] = {99999.0f, 0.0f, 0.0f};
    memcpy(player_actor + BW2_PLAYER_POS_OFF, oob_pos, sizeof oob_pos);
    CHECK(runtime_player_pos_address() == 0, "out-of-bounds Player pos must yield 0");
    memcpy(player_actor + BW2_PLAYER_POS_OFF, live_pos, sizeof live_pos);
    CHECK(runtime_player_pos_address() == (uintptr_t)(player_actor + BW2_PLAYER_POS_OFF),
          "real runtime_player_pos_address() must resolve Player+0x1788");

    /* 3. Execute the REAL generated LookAt camera veneer (main+0xdb5788 -> block + 1280). */
    CHECK(runtime_camera_distance_available() == 1, "camera distance should be available");
    runtime_camera_distance_set(150);
    CHECK(runtime_camera_distance_cm() == 150, "camera distance cm=%d", runtime_camera_distance_cm());

    /* Set 90-degree yaw head rotation in g_vr_headlook and enable first-person. */
    CHECK(g_vr_headlook != NULL, "g_vr_headlook must be bound");
    memset(g_vr_headlook, 0, sizeof *g_vr_headlook);
    const float rot90[12] = {0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0};
    memcpy(g_vr_headlook->h, rot90, sizeof rot90);
    g_vr_headlook->on = 1;
    g_vr_headlook->seq = 7;
    g_vr_headlook->fp_pos = 1;
    g_vr_headlook->fp_blend = 1.0f;
    g_vr_headlook->fp_up[1] = 1.5f;

    float init_pose[9] = {1.0f, 2.0f, 3.0f, 1.0f, 2.0f, 2.0f, 0.0f, 1.0f, 0.0f};
    memcpy(cam_sel + 0x38, init_pose, sizeof init_pose);
    memcpy(cam_other + 0x38, init_pose, sizeof init_pose);

    /* Put br x28 right after main+0xdb5788 and main+0xba9490 so calling the BL executes the veneer and returns cleanly. */
    const uint32_t saved_after_cam = word_at(0xdb578c);
    const uint32_t saved_after_proj = word_at(0xba9494);
    put(0xdb578c, 0xd61f0380u); /* br x28 */
    put(0xba9494, 0xd61f0380u); /* br x28 */
    code_runs(1);

    /* Frame 1: selected camera goes through veneer, turns view, hides Link's head + headgear. */
    runtime_frame_step_update(4000000ULL); /* bump epoch so control is re-read */
    call_cam_site(m.base + 0xdb5788, cam_sel, cam_sel + 8, (void *)fake_lookat_update);
    CHECK(g_do_update_calls == 1, "doUpdateMatrix called %d times", g_do_update_calls);
    CHECK(g_vr_headlook->used == 7 && g_vr_headlook->calls == 1, "headlook used=%u calls=%u", g_vr_headlook->used, g_vr_headlook->calls);
    float base_view[12] = {0};
    CHECK(runtime_vr_base_view(base_view) == 1, "runtime_vr_base_view must succeed");
    CHECK(fabsf(base_view[3] - (-1.0f)) < 1e-5f && fabsf(base_view[7] - (-2.0f)) < 1e-5f, "base view translation mismatch");
    float turned[12];
    memcpy(turned, cam_sel + 8, sizeof turned);
    CHECK(fabsf(turned[8] - 1.0f) < 1e-5f && fabsf(turned[10]) < 1e-5f, "head rotation not applied to camera matrix");
    /* First-person ring position must match live Player+0x1788 (10, 20, 30) and eye must be placed at (10, 21.5, 30). */
    const float *ring_pos = g_vr_headlook->ring[1].pos;
    CHECK(fabsf(ring_pos[0] - 10.0f) < 1e-5f && fabsf(ring_pos[1] - 20.0f) < 1e-5f && fabsf(ring_pos[2] - 30.0f) < 1e-5f,
          "FP ring player pos mismatch: %g %g %g", ring_pos[0], ring_pos[1], ring_pos[2]);
    float fp_eye[3];
    memcpy(fp_eye, cam_sel + 0x38, sizeof fp_eye);
    CHECK(fabsf(fp_eye[0] - 10.0f) < 1e-5f && fabsf(fp_eye[1] - 21.5f) < 1e-5f && fabsf(fp_eye[2] - 30.0f) < 1e-5f,
          "FP eye pose mismatch: %g %g %g", fp_eye[0], fp_eye[1], fp_eye[2]);
    /* Head & headgear materials must be hidden! */
    CHECK(g_head_search_calls == 5 && g_head_bad_vtable == 0, "head search calls=%d bad_vt=%d", g_head_search_calls, g_head_bad_vtable);
    for (int i = 0; i < 5; i++) CHECK(g_head_vis_state[i] == -1, "Link head mat %d not hidden (%d)", i, g_head_vis_state[i]);
    for (int i = 0; i < 2; i++) CHECK(g_gear_vis_state[i] == -1, "Headgear mat %d not hidden (%d)", i, g_gear_vis_state[i]);

    /* Frame 2: stage 0 restores original game pose before doUpdateMatrix; turning FP off restores head visibility. */
    g_vr_headlook->fp_pos = 0;
    g_vr_headlook->fp_blend = 0.0f;
    runtime_frame_step_update(5000000ULL);
    call_cam_site(m.base + 0xdb5788, cam_sel, cam_sel + 8, (void *)fake_lookat_update);
    CHECK(fabsf(g_seen_eye_on_entry[0] - 1.0f) < 1e-5f && fabsf(g_seen_eye_on_entry[1] - 2.0f) < 1e-5f && fabsf(g_seen_eye_on_entry[2] - 3.0f) < 1e-5f,
          "stage 0 did not restore game-owned eye pose");
    for (int i = 0; i < 5; i++) CHECK(g_head_vis_state[i] == 1, "Link head mat %d not shown (%d)", i, g_head_vis_state[i]);
    for (int i = 0; i < 2; i++) CHECK(g_gear_vis_state[i] == 1, "Headgear mat %d not shown (%d)", i, g_gear_vis_state[i]);

    /* Non-selected camera must NOT be modified by VR headlook. */
    call_cam_site(m.base + 0xdb5788, cam_other, cam_other + 8, (void *)fake_lookat_update);
    float other_m[12];
    memcpy(other_m, cam_other + 8, sizeof other_m);
    CHECK(fabsf(other_m[0] - 1.0f) < 1e-5f && fabsf(other_m[10] - 1.0f) < 1e-5f, "unselected camera was modified");

    /* 4. Execute the REAL generated per-eye projection veneer (main+0xba9490 -> block + 1408). */
    _Alignas(16) uint8_t holder[0x400] = {0};
    uintptr_t proj_ptr = (uintptr_t)(holder + 0x288);
    uintptr_t persp_vt = (uintptr_t)m.base + BW2_PERSP_VT;
    memcpy(holder + 0x80, &sel_p, 8);
    memcpy(holder + 0x220, &proj_ptr, 8);
    memcpy(holder + 0x288, &persp_vt, 8);

    for (unsigned eye = 0; eye < 2; eye++) {
        uint16_t flags = eye ? 0x1000u : 0u;
        memcpy(holder + 0x90, &flags, 2);
        holder[0x288 + 8] = 0;
        memset(holder + 0x288 + 0xa0, 0, 28);
        uint64_t retv = call_proj_site(m.base + 0xba9490, holder, (void *)fake_proj_orig, 0x1234ULL + eye);
        CHECK(retv == ((0x1234ULL + eye) ^ 0x55aaULL), "projection veneer clobbered x0 return value");
        CHECK(holder[0x288 + 8] == 1, "eye %u projection dirty byte not set", eye);
        float want[4], got[7];
        CHECK(vr_eye_intrinsics_overscan(g_test_views.fov[eye], 1.06f, want), "overscan math failed");
        memcpy(got, holder + 0x288 + 0xa0, sizeof got);
        CHECK(fabsf(got[0] - want[0]) < 1e-6f && fabsf(got[4] - want[1]) < 1e-6f &&
              fabsf(got[5] - want[2]) < 1e-6f && fabsf(got[6] - want[3]) < 1e-6f,
              "eye %u projection intrinsics mismatch", eye);
    }
    CHECK(g_proj_orig_calls == 2, "projection original call count %d", g_proj_orig_calls);

    /* Unowned holder (wrong camera) must stay untouched. */
    uintptr_t other_p = (uintptr_t)cam_other;
    memcpy(holder + 0x80, &other_p, 8);
    holder[0x288 + 8] = 0;
    call_proj_site(m.base + 0xba9490, holder, (void *)fake_proj_orig, 0x99ULL);
    CHECK(holder[0x288 + 8] == 0, "unowned holder was modified");

    /* Ending stereo mode drops vr_labo_active back to 0. */
    code_runs(0);
    put(0xdb578c, saved_after_cam);
    put(0xba9494, saved_after_proj);
    gfx[0x11be] = 0;
    runtime_frame_step_update(6000000ULL);
    CHECK(!vr_labo_active(), "vr_labo_active must clear when current drops below 2");

    free(player_info); free(player_actor); free(gear_actor);
    free(link_model); free(gear_model); free(link_unit); free(gear_unit);
    free(gear_res); free(gear_dic); free(unit_vt);
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "vr-on";
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) { perror("mmap"); return 4; }
    m = (Module){.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END,
                 .ro_off = RO_OFF, .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};
    for (unsigned i = 0; i < sizeof BASE_SITES / sizeof *BASE_SITES; i++) put(BASE_SITES[i].off, BASE_SITES[i].word);
    if (strcmp(mode, "vr-off-zero")) {
        for (unsigned i = 0; i < sizeof VR_SITES / sizeof *VR_SITES; i++) put(VR_SITES[i].off, VR_SITES[i].word);
    }
    if (!strcmp(mode, "mismatch")) put(strtoul(argv[2], NULL, 16), 0x12345678u);
    if (!strcmp(mode, "tail-in-use")) m.base[BLOCK + strtoul(argv[2], NULL, 10)] = 1;

    runtime_game_patches(&m);

    unsigned vr_changed = 0;
    for (unsigned i = 0; i < sizeof VR_SITES / sizeof *VR_SITES; i++) {
        uint32_t expected = strcmp(mode, "vr-off-zero") ? VR_SITES[i].word : 0u;
        if (word_at(VR_SITES[i].off) != expected) vr_changed++;
    }
    /* Track 2 reserved patch-area tail (976..1263) must ALWAYS remain zero. */
    unsigned track2_dirty = 0;
    for (unsigned i = 976; i < 1264; i++) if (m.base[BLOCK + i]) track2_dirty++;
    CHECK(track2_dirty == 0, "Track 2 reserved tail 976..1263 had %u non-zero bytes", track2_dirty);

    if (!strcmp(mode, "vr-off") || !strcmp(mode, "vr-off-zero")) {
        unsigned vr_tail_dirty = 0;
        for (unsigned i = 1280; i < 1536; i++) if (m.base[BLOCK + i]) vr_tail_dirty++;
        CHECK(!vr_labo_enabled(), "vr_labo_enabled must be 0 when off");
        CHECK(vr_changed == 0 && vr_tail_dirty == 0, "non-VR touched %u text words and %u tail bytes", vr_changed, vr_tail_dirty);
        CHECK(!runtime_camera_distance_available(), "camera distance must be unavailable when VR is off");
        float bv[12];
        CHECK(!runtime_vr_base_view(bv), "base view must be unavailable when VR is off");
        printf("vr-off clean (0 text, 0 tail)\n");
    } else if (!strcmp(mode, "vr-on")) {
        CHECK(vr_labo_enabled() == 1, "vr_labo_enabled must be 1");
        CHECK(vr_labo_option_permitted(0) == 0 && vr_labo_option_permitted(1) == 0, "game option permission must stay 0");
        CHECK(vr_changed == 2, "expected exactly 2 VR text BL writes (0xdb5788 and 0xba9490), got %u", vr_changed);
        /* Verify BL opcodes at 0xdb5788 -> block+1280 and 0xba9490 -> block+1408. */
        uint32_t bl_cam = 0x94000000u | ((uint32_t)(((int64_t)(BLOCK + 1280) - (int64_t)0xdb5788) >> 2) & 0x3ffffffu);
        uint32_t bl_proj = 0x94000000u | ((uint32_t)(((int64_t)(BLOCK + 1408) - (int64_t)0xba9490) >> 2) & 0x3ffffffu);
        CHECK(word_at(0xdb5788) == bl_cam, "camera BL mismatch: %08x vs %08x", word_at(0xdb5788), bl_cam);
        CHECK(word_at(0xba9490) == bl_proj, "projection BL mismatch: %08x vs %08x", word_at(0xba9490), bl_proj);
        /* Veneer bounds: camera in 1280..1351, gap 1352..1407 zero, projection in 1408..1471, tail 1472..1535 zero. */
        unsigned gap_dirty = 0;
        for (unsigned i = 1352; i < 1408; i++) if (m.base[BLOCK + i]) gap_dirty++;
        for (unsigned i = 1472; i < 1536; i++) if (m.base[BLOCK + i]) gap_dirty++;
        CHECK(gap_dirty == 0, "unexpected bytes outside veneer slots (%u)", gap_dirty);
        run_functional_tests();
        printf("vr-on passed (%u VR sites checked, 2 BLs, 4 subsystems verified)\n",
               (unsigned)(sizeof VR_SITES / sizeof *VR_SITES));
    }
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
'''


class Bw2VrContracts(unittest.TestCase):
    def test_bw2_patches_reserves_vr_tail_slots_and_avoids_track2(self):
        text = (RUNTIME / 'bw2_patches.h').read_text()
        self.assertRegex(text, r'\bBW2_VR_CAMERA\s*=\s*1280\b')
        self.assertRegex(text, r'\bBW2_VR_PROJ\s*=\s*1408\b')
        self.assertIn('#include "bw2_vr.h"', text)
        self.assertIn('bw2_vr_install(m, block);', text)
        self.assertIn('BW2_VR_PROJ + BW2_VR_PROJ_WORDS * 4 <= 1536', text)

    def test_zeldavr_and_input_enable_bw2_on_macos_only(self):
        labo = (ZELDAVR / 'gfx/vr_labo.c').read_text()
        self.assertIn('(defined(GAME_BOTW) || defined(GAME_BOTW2)) && TARGET_OS_OSX', labo)
        shader = (ZELDAVR / 'gfx/vr_labo_shader.m').read_text()
        self.assertEqual(shader.count('(defined(GAME_BOTW) || defined(GAME_BOTW2)) && TARGET_OS_OSX'), 2)
        self.assertIn('texture2d<float> image [[id(3)]]; sampler image_s [[id(4)]]', shader)
        vr = (ZELDAVR / 'gfx/totk_vr.m').read_text()
        self.assertRegex(vr, r'#if defined\(GAME_BOTW\) \|\| defined\(GAME_BOTW2\)\s*\n#define BOTW_VR 1')
        self.assertIn('#if defined(GAME_BOTW190) || defined(GAME_BOTW2)', vr)
        inp = (RUNTIME / 'input.c').read_text()
        self.assertRegex(inp, r'#if defined\(GAME_BOTW160\) \|\| defined\(GAME_BOTW2\) \|\| defined\(TOTK_GAME_V143\) \|\| defined\(GAME_TOTK2\)\s*\n\s*\} else if \(!strncmp\(line,"vr_resolution ",14\)\)')
        loader = (RUNTIME / 'loader.c').read_text()
        self.assertRegex(loader, r'#if defined\(GAME_BOTW\) \|\| \(defined\(GAME_BOTW2\) && !TARGET_OS_IPHONE\)\s*\n\s*if\(!strcmp\(argv\[2\],"probe-quest-fov"\)\)')

    def test_bw2_vr_pchtxt_reserved_matches_all_edition_words(self):
        text = (RUNTIME / 'bw2_vr.h').read_text()
        consts = {m.group(1): int(m.group(2).rstrip('uU'), 16)
                  for m in re.finditer(r'\b(BW2_VR_[A-Z0-9_]+)\s*=\s*(0x[0-9a-fA-F]+u?)\b', text)}
        edition_offsets = set()
        for match in re.finditer(r'const EditionWord words\[\]\s*=\s*\{(.*?)\};', text, re.S):
            body = re.sub(r'/\*.*?\*/', '', match.group(1), flags=re.S)
            body = re.sub(r'//.*', '', body)
            for entry in re.findall(r'\{([^{}]+)\}', body):
                expr = entry.split(',')[0].strip()
                edition_offsets.add(consts[expr] if expr in consts else int(expr.rstrip('uU'), 16))
        tbl = re.search(r'bw2_vr_pchtxt_sites\[\]\s*=\s*\{(.*?)\};', text, re.S)
        self.assertIsNotNone(tbl)
        reserved_offsets = [int(off, 16) for off, sz in re.findall(r'\{(0x[0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+)\}', tbl.group(1))]
        self.assertEqual(reserved_offsets, sorted(set(reserved_offsets)), 'bw2_vr_pchtxt_sites must be strictly sorted and unique')
        self.assertEqual(set(reserved_offsets), edition_offsets, 'bw2_vr_pchtxt_sites must match bw2_vr.h EditionWord tables 1-to-1')
        self.assertEqual({int(off, 16) for off, _ in VR_ANCHORS}, edition_offsets)

    def test_bw2_labo_shader_keys_match_bw2_shader_list(self):
        tsv_lines = (ROOT / 'games/botw2/assets/shader_list.tsv').read_text().splitlines()
        self.assertIn('# Shader key rule: nvn2-ctl48-zero-08-20-30', tsv_lines[:10])
        v_keys = {line.split('\t')[1] for line in tsv_lines if line.startswith('V\t')}
        r_pairs = set()
        r_vs = set()
        for line in tsv_lines:
            if line.startswith('R\t'):
                parts = line.split('\t')[1].split(':')
                if len(parts) >= 2:
                    vs, fs = parts[0].split('-')[0], parts[1].split('-')[0]
                    r_pairs.add((vs, fs))
                    r_vs.add(vs)
        # Primary FXAA, lens LUT, comfort mask pairs must all appear verbatim in BW2's R pipelines.
        self.assertIn(BW2_SHADER_PAIR, r_pairs)
        self.assertIn(BW2_LENS_PRIMARY, r_pairs)
        self.assertIn(BW2_MASK_PAIR, r_pairs)
        self.assertIn(BW2_PLAIN_MESH_VS, r_vs)
        # All 8 nn::ui2d non-instanced widget VS keys must be in both V and R; both nn::font text VS keys in R.
        for key in BW2_UI_WIDGET_VS:
            self.assertIn(key, v_keys, f'BW2 UI widget VS missing from shader_list.tsv V rows: {key}')
            self.assertIn(key, r_vs, f'BW2 UI widget VS missing from shader_list.tsv R rows: {key}')
        for key in BW2_UI_TEXT_VS:
            self.assertIn(key, r_vs, f'BW2 UI text VS missing from shader_list.tsv R rows: {key}')
        # Confirm every key is present in vr_labo.c under GAME_BOTW2.
        labo = (ZELDAVR / 'gfx/vr_labo.c').read_text()
        for key in (*BW2_SHADER_PAIR, *(k for pair in BW2_LENS_ALL for k in pair),
                    *BW2_MASK_PAIR, BW2_PLAIN_MESH_VS, *BW2_UI_WIDGET_VS, *BW2_UI_TEXT_VS):
            self.assertIn(key, labo)

    def test_makefile_links_zeldavr_into_bw2(self):
        mk = (TOTK / 'Makefile').read_text()
        self.assertIn('$(wildcard zeldaVR/gfx/*.c zeldaVR/gfx/*.m)', mk)
        self.assertIn('GFX_OBJECTS_BW2 := $(addprefix build/gfx-bw2/,$(addsuffix .o,$(GFX_SRC)))', mk)
        self.assertIn('-DGAME_BOTW2=1 -DGAME_NS2=1', mk)


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64',
                     'executes patched ARM64 veneers natively on Apple Silicon')
class Bw2VrRuntimeProbe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the BW2 VR probe')
        cls.tmp = tempfile.TemporaryDirectory(prefix='mng-bw2-vr-')
        cls.probe = Path(cls.tmp.name) / 'test-bw2-vr'
        src = Path(cls.tmp.name) / 'probe.c'
        src.write_text(PROBE_C)
        build = subprocess.run(
            [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_BOTW2=1', '-DGAME_NS2=1',
             '-I' + str(RUNTIME),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(src), str(RUNTIME / 'game_patches_ns2.c'), str(RUNTIME / 'world_survey.c'),
             str(ZELDAVR / 'gfx/vr_labo.c'),
             '-framework', 'CoreFoundation', '-o', str(cls.probe)],
            capture_output=True, text=True)
        if build.returncode:
            cls.tmp.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_probe(self, *args, **env):
        clean_env = {k: v for k, v in os.environ.items()
                     if not k.startswith('TOTK_')}
        clean_env.update(TOTK_REALTIME='0', TOTK_OUTPUT_RES='0', TOTK_MOUSE_DIRECT='0', TOTK_PICKED='0')
        clean_env.update(env)
        return subprocess.run([str(self.probe), *args], capture_output=True, text=True,
                              env=clean_env, timeout=60, cwd=self.tmp.name)

    def test_non_vr_default_path_is_zero_intrusion(self):
        for mode, env in (('vr-off', {}),
                          ('vr-off-zero', {}),
                          ('vr-off-zero', {'TOTK_VR_CONTROL': 'fake-ctl', 'TOTK_EXPORT_IOS': '1'})):
            with self.subTest(mode=mode, env=env):
                res = self.run_probe(mode, **env)
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertIn('vr-off clean (0 text, 0 tail)', res.stdout)
                self.assertIn('0 failures;', res.stdout)

    def test_vr_on_all_four_subsystems_and_veneers(self):
        res = self.run_probe('vr-on', TOTK_VR_CONTROL='fake-ctl')
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('vr-on passed (59 VR sites checked, 2 BLs, 4 subsystems verified)', res.stdout)
        self.assertIn('0 failures; vr-on', res.stdout)

    def test_every_vr_anchor_mismatch_is_rejected(self):
        for offset, fragment in VR_ANCHORS:
            with self.subTest(offset=offset):
                res = self.run_probe('mismatch', offset, TOTK_VR_CONTROL='fake-ctl')
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn(f'runtime_fail: Breath of the Wild NS2: {fragment} differs', res.stdout)

    def test_vr_veneer_tail_in_use_is_rejected(self):
        for at, label in ((1280, 'VR camera'), (1351, 'VR camera'), (1408, 'VR projection'), (1471, 'VR projection')):
            with self.subTest(at=at):
                res = self.run_probe('tail-in-use', str(at), TOTK_VR_CONTROL='fake-ctl')
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn(f'{label} veneer space in use', res.stdout)


@unittest.skipUnless(sys.platform == 'darwin', 'Mac native VR & iOS syntax checks')
class Bw2VrBuildAndFakeHeadset(unittest.TestCase):
    def test_zeldavr_gfx_compiles_for_bw2_with_zero_warnings(self):
        with tempfile.TemporaryDirectory(prefix='mng-bw2-gfx-') as folder:
            base = ['xcrun', 'clang', '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                    '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter',
                    '-std=gnu11', '-fobjc-arc',
                    '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                    '-I' + str(RUNTIME), '-c']
            for rel in ('gfx/vr_labo.c', 'gfx/vr_labo_shader.m', 'gfx/totk_vr.m'):
                with self.subTest(rel):
                    out = Path(folder) / (Path(rel).name + '.o')
                    res = subprocess.run(base + [str(ZELDAVR / rel), '-o', str(out)],
                                         capture_output=True, text=True)
                    self.assertEqual(res.returncode, 0, res.stdout + res.stderr)

    def test_ios_syntax_zero_regression(self):
        sdk = subprocess.run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'],
                             capture_output=True, text=True)
        if sdk.returncode != 0 or not sdk.stdout.strip():
            self.skipTest('iPhoneOS SDK not installed')
        with tempfile.TemporaryDirectory(prefix='mng-ios-inc-') as incdir:
            (Path(incdir) / 'ios_embed.h').write_text(
                'typedef struct { const char *name, *x0, *w, *x1; } IosEmbed;\n'
                'static const IosEmbed ios_embed[1] = {{"", "", "", ""}};\n')
            base = ['xcrun', '--sdk', 'iphoneos', 'clang', '-arch', 'arm64', '-fsyntax-only',
                    '-DGAME_TOTK_RT=1', '-DGAME_BOTW=1', '-DGAME_BOTW190=1',
                    '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-deprecated-declarations',
                    '-I' + incdir,
                    '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                    '-I' + str(RUNTIME)]
            for src in (ZELDAVR / 'gfx/vr_labo.c', ZELDAVR / 'gfx/vr_labo_shader.m',
                        ZELDAVR / 'gfx/totk_vr.m', RUNTIME / 'input.c', RUNTIME / 'loader.c', RUNTIME / 'world_survey.c'):
                with self.subTest(src=src.name):
                    res = subprocess.run(base + [str(src)], capture_output=True, text=True)
                    self.assertEqual(res.returncode, 0, res.stdout + res.stderr)

    def test_vr_fake_headset_offline_selftest(self):
        with tempfile.TemporaryDirectory(prefix='mng-fake-headset-') as folder:
            exe = Path(folder) / 'vr_fake_headset'
            build = subprocess.run(
                ['xcrun', 'clang', '-DGAME_TOTK_RT=1', '-std=gnu11', '-O1', '-g',
                 '-Wall', '-Wextra', '-Werror', '-Wno-four-char-constants',
                 str(ZELDAVR / 'tests/fake_headset.c'), str(ZELDAVR / 'gfx/totk_vr_link.c'),
                 '-framework', 'IOSurface', '-framework', 'CoreFoundation',
                 '-framework', 'ApplicationServices', '-framework', 'ImageIO',
                 '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe), 'selftest'], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('vr link selftest: OK', run.stdout)


if __name__ == '__main__':
    unittest.main()
