/* The third-person camera distance / VR head look on the NS2 Edition (runtime/totk_vr_headlook.h through tk2_patches.h,
   2026-12-13): the camera update's hook at main+0x6e0664 (ldr x9, [x19, #0x20]) and the view-set setter main+0x2b8d7c
   (pacibsp), called for view 0 from main+0x2b84b8. Both veneers sit in the patch-area tail's top 64 bytes. Besides the
   encoded words, the real path runs here: tk2_cam_entry -> the shared hook -> tk2_cam_back, with the game's continuation
   replaced by a landing that records x8 / x9 / x20. Included by test_tk2_patches.c. */
#include "world_survey.h"
#include "../zeldaVR/gfx/totk_vr_link.h"
#include "../zeldaVR/runtime/vr_camera.h"
void runtime_player_init(Module *main_module) { (void)main_module; }   /* world_survey.c (its tk2 branch reads the Player; not linked here) */
void runtime_survey_init(Module *main_module) { (void)main_module; }   /* world_survey.c (checked in test_tk2_world_survey.py) */
uint8_t *runtime_bench_cam;                                            /* world_survey.c */
int vr_link_views(vr_views *out) { (void)out; return 0; }            /* the VR link (totk_vr_link.c): no headset */
void vr_resolution(int *w, int *h) { *w = *h = 0; }                 /* the VR settings (settings_game.h): no eye size */
extern vr_cam_state g_vr_cam;
extern uint64_t tk2_cam_resume;
extern void tk2_cam_entry(void), tk2_cam_back(void), vr_cam_owner_hook(void), vr_view0_hook(void);

enum { CAM_SITE = 0x6e0664, CAM_CALL = 0x2b84b8, CAM_SETTER = 0x2b8d7c,
       HEADLOOK_V1 = (DATA_PAGE - 64) & ~15, HEADLOOK_V2 = HEADLOOK_V1 + 32 };
static const struct { uint64_t off; uint32_t word; } HEADLOOK_WORDS[] = {
    {CAM_SITE, 0xf9401269},                                            /* ldr x9, [x19, #0x20] */
    {CAM_CALL, 0x94000000u | ((CAM_SETTER - CAM_CALL) / 4)},           /* bl main+0x2b8d7c */
    {CAM_SETTER, 0xd503237f},                                          /* pacibsp */
    /* checked only with VR (TOTK_VR_CONTROL): mov x2, x3; the projection calculator; the camera owner loads */
    {0x2b8dd0, 0xaa0303e2}, {0x28b268c, 0xbd409800},
    {0x6e0394, 0xf9400e68}, {0x6e03a4, 0xf9400508}, {0x6e06e8, 0xf9400e68}, {0x6e06f8, 0xf9400914},
};
static void place_headlook_words(void) {
    for (unsigned i = 0; i < sizeof HEADLOOK_WORDS / sizeof *HEADLOOK_WORDS; i++)
        memcpy(m.base + HEADLOOK_WORDS[i].off, &HEADLOOK_WORDS[i].word, 4);
    /* PerspectiveProjection's vtable as the loader leaves it: +0 the type's first method, +0x58 the calculator */
    uint64_t type = (uintptr_t)m.base + 0x2cf840, calc = (uintptr_t)m.base + 0x28b268c;
    memcpy(m.base + 0x3a47428, &type, 8); memcpy(m.base + 0x3a47428 + 0x58, &calc, 8);
}

/* x0 the controller, x1 the camera, x2 three words out: x8, x9 and x20 at the game's continuation. x20 holds a marker
   on the way in (the game's x20 is dead at the site), x9 a different one (the replaced load writes it). */
extern void tk2_run_cam_hook(uint64_t controller, uint64_t camera, uint64_t out[3]);
extern void tk2_cam_landing(void);
__asm__(".text\n.p2align 4\n.globl _tk2_run_cam_hook\n_tk2_run_cam_hook:\n"
        "  stp x29, x30, [sp, #-48]!\n  mov x29, sp\n  stp x19, x20, [sp, #16]\n  str x2, [sp, #32]\n"
        "  mov x19, x0\n  mov x8, x1\n  movz x20, #0x5a5a\n  movz x9, #0x7777\n"
        "  b _tk2_cam_entry\n"
        ".globl _tk2_cam_landing\n_tk2_cam_landing:\n"
        "  ldr x2, [sp, #32]\n  stp x8, x9, [x2]\n  str x20, [x2, #16]\n"
        "  ldp x19, x20, [sp, #16]\n  ldp x29, x30, [sp], #48\n  ret\n");

static void check_headlook_words(void) {
    CHECK(b_target(CAM_SITE) == HEADLOOK_V1, "camera site main+%#x: %#x is not a branch to the veneer", CAM_SITE, word_at(CAM_SITE));
    CHECK(b_target(CAM_SETTER) == HEADLOOK_V2, "setter main+%#x: %#x is not a branch to the veneer", CAM_SETTER, word_at(CAM_SETTER));
    CHECK(word_at(CAM_CALL) == HEADLOOK_WORDS[1].word, "the view-0 call was changed");
    uint64_t to1, to2; memcpy(&to1, m.base + HEADLOOK_V1 + 8, 8); memcpy(&to2, m.base + HEADLOOK_V2 + 8, 8);
    CHECK(word_at(HEADLOOK_V1) == 0x58000050u && word_at(HEADLOOK_V1 + 4) == 0xd61f0200u && to1 == (uintptr_t)tk2_cam_entry,
          "camera veneer: %#x %#x %#llx", word_at(HEADLOOK_V1), word_at(HEADLOOK_V1 + 4), (unsigned long long)to1);
    CHECK(word_at(HEADLOOK_V2) == 0x58000050u && word_at(HEADLOOK_V2 + 4) == 0xd61f0200u && to2 == (uintptr_t)vr_view0_hook,
          "setter veneer: %#x %#x %#llx", word_at(HEADLOOK_V2), word_at(HEADLOOK_V2 + 4), (unsigned long long)to2);
    /* the original setter, as the hook calls it: pacibsp replayed (so its retab checks what it signed), then setter + 4 */
    CHECK(word_at(HEADLOOK_V2 + 16) == 0xd503237fu && b_target(HEADLOOK_V2 + 20) == CAM_SETTER + 4,
          "setter replay: %#x, then to %#llx", word_at(HEADLOOK_V2 + 16), (long long)b_target(HEADLOOK_V2 + 20));
    CHECK(g_vr_cam.callee == (uintptr_t)m.base + HEADLOOK_V2 + 16, "the hook's setter is not the replay");
    CHECK(g_vr_cam.ret == (uintptr_t)tk2_cam_back && tk2_cam_resume == (uintptr_t)m.base + CAM_SITE + 4,
          "returns: shared hook to %#llx, back to %#llx", (unsigned long long)g_vr_cam.ret, (unsigned long long)tk2_cam_resume);
    CHECK(empty(HEADLOOK_V1 + 24, HEADLOOK_V2) && empty(HEADLOOK_V2 + 24, DATA_PAGE), "the head-look veneers spill");
    CHECK(runtime_camera_distance_available(), "the settings panel's camera distance row is off");
}

/* The view as the game leaves it: rows of [R | t] at camera+8, +0x18 ... (3 x 4 floats), here a turned camera. */
static void check_headlook_run(void) {
    _Alignas(16) uint8_t camera[0x40] = {0}, controller[0x40] = {0};
    const float rows[12] = {0.8f, 0, -0.6f, 1.5f,  0, 1, 0, -2.0f,  0.6f, 0, 0.8f, 7.25f};
    const uint64_t marker = 0x1122334455667788ULL;
    memcpy(controller + 0x20, &marker, 8);
    uint64_t out[3];
    const uint64_t resume = tk2_cam_resume;
    tk2_cam_resume = (uintptr_t)tk2_cam_landing;
    /* not the main camera yet (the view-0 call names it): the rows stay */
    memcpy(camera + 8, rows, sizeof rows);
    runtime_camera_distance_set(300);
    tk2_run_cam_hook((uintptr_t)controller, (uintptr_t)camera, out);
    CHECK(out[0] == (uintptr_t)camera && out[1] == marker, "unknown camera: x8 %#llx (camera %p), x9 %#llx",
          (unsigned long long)out[0], (void *)camera, (unsigned long long)out[1]);
    CHECK(!memcmp(camera + 8, rows, sizeof rows), "an unknown camera was moved");
    /* the main camera, 3 m further back: the same rotation, its z translation 3 smaller */
    g_vr_cam.cam = (uintptr_t)camera;
    tk2_run_cam_hook((uintptr_t)controller, (uintptr_t)camera, out);
    float got[12]; memcpy(got, camera + 8, sizeof got);
    CHECK(out[0] == (uintptr_t)camera && out[1] == marker && out[2] == (uintptr_t)camera,
          "main camera: x8 %#llx x9 %#llx x20 %#llx", (unsigned long long)out[0], (unsigned long long)out[1], (unsigned long long)out[2]);
    int same = 1;
    for (unsigned i = 0; i < 12; i++) if (i != 11 && !near(got[i], rows[i])) same = 0;
    CHECK(same && near(got[11], 7.25 - 3.0), "camera 3 m back: row 2 is %g %g %g %g", got[8], got[9], got[10], got[11]);
    runtime_camera_distance_set(0);
    memcpy(camera + 8, rows, sizeof rows);
    tk2_run_cam_hook((uintptr_t)controller, (uintptr_t)camera, out);
    CHECK(!memcmp(camera + 8, rows, sizeof rows), "the default distance moved the camera");
    g_vr_cam.cam = 0;
    tk2_cam_resume = resume;
}
