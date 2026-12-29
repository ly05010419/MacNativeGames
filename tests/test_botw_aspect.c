/* games/totk/runtime/botw_aspect.h without the game: Auto aspect ratio state machine on macOS (PR #2280) and
   phone behavior when compiled with -DBOTW_ASPECT_TEST_IOS=1. */
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef BOTW_ASPECT_TEST_IOS
#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 1
#else
#include <TargetConditionals.h>
#endif

typedef struct { uint8_t *base; } Module;
_Noreturn static void runtime_fail(const char *msg) { fprintf(stderr, "FAIL: %s\n", msg); exit(2); }

#define UW_CAMERA_SINGLETON 0x100
#define UW_PERSPECTIVE_VTABLE 0x200
#include "../games/totk/runtime/botw_aspect.h"

static _Atomic uint32_t g_test_word;
static void botw_aspect_writer(Module *m) { (void)m; g_uw_word = &g_test_word; }

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int near(double a, double b) { return fabs(a - b) < 1e-3; }
static float word_ratio(void) { return botw_aspect_bits_float(atomic_load(&g_test_word)); }

static uint8_t fake_main[0x400];
static uint8_t fake_cam[0x200];

static void setup_camera(float initial_aspect) {
    uint64_t cam = (uintptr_t)fake_cam, vt = (uintptr_t)fake_main + UW_PERSPECTIVE_VTABLE;
    memcpy(fake_main + UW_CAMERA_SINGLETON, &cam, 8);
    memcpy(fake_cam + 0x38, &vt, 8);
    memcpy(fake_cam + 0x38 + 0xb0, &initial_aspect, 4);
}

static void step_camera_frame(void) {
    /* Simulate the rewritten camera update: takes g_uw_word if non-zero, else 16:9. */
    float r = word_ratio();
    if (r == 0.0f) r = (float)ASPECT_GAME;
    memcpy(fake_cam + 0x38 + 0xb0, &r, 4);
    botw_aspect_apply();
}

int main(void) {
    unsetenv("TOTK_ASPECT");
#if TARGET_OS_IPHONE
    /* iOS: Auto is never available; wide phone drawable takes full screen. */
    CHECK(!runtime_aspect_auto_available() && !runtime_aspect_auto() && runtime_aspect_set_auto() == 0, "ios pre-install");
    runtime_aspect_view(2532, 1170);
    Module m = { .base = fake_main };
    botw_aspect_install(&m);
    setup_camera((float)ASPECT_GAME);
    CHECK(!runtime_aspect_auto_available() && !runtime_aspect_auto() && runtime_aspect_set_auto() == 0, "ios no auto");
    CHECK(near(word_ratio(), 2532.0 / 1170.0), "ios phone aspect: %g", word_ratio());
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 2532.0 / 1170.0), "ios effective: %g", runtime_aspect_now());
    runtime_aspect_fullscreen(0);
    CHECK(near(word_ratio(), 2532.0 / 1170.0), "ios fullscreen ignored");
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("botw_aspect ios ok\n");
    return 0;
#else
    /* Pre-install: Auto is not available, set_auto returns 0, fullscreen/view state is remembered. */
    CHECK(!runtime_aspect_auto_available() && !runtime_aspect_auto() && runtime_aspect_set_auto() == 0, "pre-install");
    runtime_aspect_view(1600, 1000);
    runtime_aspect_fullscreen(1);

    /* Install without TOTK_ASPECT: default start stays 16:9 (commit 66671520), Auto is offered but NOT active. */
    Module m = { .base = fake_main };
    botw_aspect_install(&m);
    setup_camera((float)ASPECT_GAME);
    CHECK(runtime_aspect_auto_available() && !runtime_aspect_auto(), "default start is 16:9, Auto offered");
    CHECK(word_ratio() == 0.0f && near(runtime_aspect_ratio(), ASPECT_GAME) && runtime_aspect_now() == 0.0f, "start 16:9");

    /* Picking Auto while already in fullscreen on a 16:10 display activates 1.6 immediately. */
    CHECK(runtime_aspect_set_auto() == 1 && runtime_aspect_auto(), "set_auto in fullscreen");
    CHECK(near(word_ratio(), 1.6) && near(runtime_aspect_ratio(), 1.6), "auto fullscreen 16:10: word=%g ratio=%g", word_ratio(), runtime_aspect_ratio());
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 1.6), "auto effective 16:10: %g", runtime_aspect_now());

    /* Exiting fullscreen drops back to 16:9 while staying in Auto. */
    runtime_aspect_fullscreen(0);
    CHECK(runtime_aspect_auto() && word_ratio() == 0.0f && near(runtime_aspect_ratio(), ASPECT_GAME) && runtime_aspect_now() == 0.0f, "auto windowed 16:9");
    step_camera_frame();
    CHECK(runtime_aspect_now() == 0.0f, "auto windowed effective 0");

    /* Resizing in windowed mode keeps 16:9. */
    runtime_aspect_view(2560, 1080);
    CHECK(runtime_aspect_auto() && word_ratio() == 0.0f && runtime_aspect_now() == 0.0f, "windowed resize stays 16:9");

    /* Re-entering fullscreen on 21:9 display switches to 2560/1080. */
    runtime_aspect_fullscreen(1);
    CHECK(near(word_ratio(), 2560.0 / 1080.0) && near(runtime_aspect_ratio(), 2560.0 / 1080.0), "auto fullscreen 21:9");
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 2560.0 / 1080.0), "auto effective 21:9");

    /* Switching fullscreen display to 16:9 reverts to 0 (game's own) while staying Auto. */
    runtime_aspect_view(1920, 1080);
    CHECK(runtime_aspect_auto() && word_ratio() == 0.0f && near(runtime_aspect_ratio(), ASPECT_GAME) && runtime_aspect_now() == 0.0f, "auto fullscreen 16:9");
    step_camera_frame();
    CHECK(runtime_aspect_now() == 0.0f, "auto fullscreen 16:9 effective 0");

    /* Switching back to 16:10 fullscreen restores 1.6. */
    runtime_aspect_view(3024, 1890);
    CHECK(near(word_ratio(), 1.6), "auto fullscreen 16:10 again");
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 1.6), "auto effective 16:10 again");

    /* Switching from one confirmed wide ratio (21:9) to another wide ratio (16:10) or Auto must NOT report the
       new target ratio via runtime_aspect_now() before botw_aspect_apply() confirms the camera actually wrote it. */
    CHECK(runtime_aspect_set_ratio((float)(21.0 / 9.0)) == 1 && !runtime_aspect_auto(), "set_ratio 21:9 leaves Auto");
    CHECK(near(word_ratio(), 21.0 / 9.0), "explicit 21:9");
    CHECK(runtime_aspect_now() == 0.0f, "21:9 not effective before camera frame: %g", runtime_aspect_now());
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 21.0 / 9.0), "21:9 effective after camera frame: %g", runtime_aspect_now());

    /* 21:9 -> explicit 16:10: runtime_aspect_now() must drop to 0 until botw_aspect_apply() confirms 16:10. */
    CHECK(runtime_aspect_set_ratio(1.6f) == 1 && !runtime_aspect_auto(), "switch 21:9 -> 16:10");
    CHECK(near(word_ratio(), 1.6), "word_ratio now 16:10");
    CHECK(runtime_aspect_now() == 0.0f, "16:10 must not report effective before botw_aspect_apply: %g", runtime_aspect_now());
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 1.6), "16:10 effective after botw_aspect_apply: %g", runtime_aspect_now());

    /* Re-confirm 21:9, then switch 21:9 -> Auto (fullscreen on 16:10 display): must drop to 0 until confirmed. */
    CHECK(runtime_aspect_set_ratio((float)(21.0 / 9.0)) == 1, "re-set 21:9");
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 21.0 / 9.0), "21:9 confirmed again");
    runtime_aspect_view(1600, 1000);
    runtime_aspect_fullscreen(1);
    CHECK(runtime_aspect_set_auto() == 1 && runtime_aspect_auto(), "switch 21:9 -> Auto (16:10 fullscreen)");
    CHECK(near(word_ratio(), 1.6), "auto target 16:10");
    CHECK(runtime_aspect_now() == 0.0f, "auto 16:10 must not report effective before botw_aspect_apply: %g", runtime_aspect_now());
    step_camera_frame();
    CHECK(near(runtime_aspect_now(), 1.6), "auto 16:10 effective after botw_aspect_apply: %g", runtime_aspect_now());

    /* Picking an explicit ratio (21:9 or 16:9) leaves Auto; fullscreen transitions no longer override it. */
    CHECK(runtime_aspect_set_ratio((float)(21.0 / 9.0)) == 1 && !runtime_aspect_auto(), "set_ratio 21:9 leaves Auto again");
    CHECK(near(word_ratio(), 21.0 / 9.0), "explicit 21:9 again");
    runtime_aspect_fullscreen(0);
    CHECK(near(word_ratio(), 21.0 / 9.0) && !runtime_aspect_auto(), "explicit 21:9 kept in window");
    CHECK(runtime_aspect_set_ratio((float)ASPECT_GAME) == 1 && !runtime_aspect_auto() && word_ratio() == 0.0f, "set_ratio 16:9");
    CHECK(runtime_aspect_now() == 0.0f, "16:9 not effective");
    runtime_aspect_fullscreen(1);
    CHECK(word_ratio() == 0.0f && !runtime_aspect_auto(), "explicit 16:9 stays 16:9 in fullscreen");

    /* TOTK_ASPECT startup: starts wide, Auto is off. */
    setenv("TOTK_ASPECT", "21:9", 1);
    botw_aspect_install(&m);
    CHECK(!runtime_aspect_auto() && near(runtime_aspect_start(), 21.0 / 9.0) && near(word_ratio(), 21.0 / 9.0), "TOTK_ASPECT=21:9");

    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("botw_aspect mac ok\n");
    return 0;
#endif
}
