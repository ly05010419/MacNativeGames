"""Offline unit & native ARM64 ABI tests for Tears of the Kingdom NS2 (GAME_TOTK2) direct mouse camera
(games/totk/runtime/tk2_mouse_camera.h, tk2_patches.h, runtime.h, shared/runtime/gamepad_mouse.h)."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
SWITCHES = ('TOTK_REALTIME', 'TOTK_HIGHFPS_FIX', 'TOTK_FADE_FIX', 'TOTK_EXCL_ACQUIRE', 'TOTK_OUTPUT_RES',
            'TOTK_ROMFS_PATCHES_OUT', 'TOTK_ASPECT', 'TOTK_ASPECT_VERT', 'TOTK_LOD_SCALE', 'TOTK_FAR_SCALE',
            'TOTK_FOV_SCALE', 'TOTK_SHADOW_SCALE', 'TOTK_EXPORT_IOS', 'TOTK_VR_HEADLOOK', 'TOTK_VR_CONTROL',
            'TOTK_CAMERA_SETTINGS', 'TOTK_MOUSE_DIRECT')


@unittest.skipUnless(sys.platform == 'darwin', 'the native ARM64 harness builds and runs on macOS')
class Tk2MouseCameraTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the mouse camera harness')
        cls.compiler = compiler
        cls.directory = tempfile.TemporaryDirectory()
        cls.executable = Path(cls.directory.name) / 'test-tk2-mouse-camera'
        build = subprocess.run(
            [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_TOTK2=1', '-DGAME_NS2=1', '-I' + str(TOTK / 'runtime'),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(ROOT / 'tests/test_tk2_mouse_camera.c'), str(TOTK / 'runtime/game_patches_ns2.c'),
             '-o', str(cls.executable)],
            capture_output=True, text=True)
        if build.returncode:
            cls.directory.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_mode(self, mode, **env):
        environment = {k: v for k, v in os.environ.items() if k not in SWITCHES}
        environment.update(env)
        return subprocess.run([str(self.executable), mode], capture_output=True, text=True,
                              env=environment, timeout=60, cwd=self.directory.name)

    def test_native_veneers_abi_poison_and_state_machine(self):
        result = self.run_mode('run')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; run', result.stdout)
        self.assertIn('Tears of the Kingdom NS2: direct mouse camera installed (data +0x200', result.stderr)

    def test_works_with_realtime_disabled(self):
        result = self.run_mode('run', TOTK_REALTIME='0')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; run', result.stdout)

    def test_env_opt_out_leaves_code_untouched(self):
        result = self.run_mode('opt-out', TOTK_MOUSE_DIRECT='0')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; opt-out', result.stdout)
        self.assertIn('direct mouse camera off (TOTK_MOUSE_DIRECT=0)', result.stderr)

    def test_all_zero_image_is_rejected(self):
        result = self.run_mode('all-zero')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('direct mouse camera code differs from verified 1.4.3', result.stdout)

    def test_truncated_text_is_rejected(self):
        result = self.run_mode('truncated-text')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('differs from verified 1.4.3', result.stdout)

    def test_bad_data_page_layout_rejected(self):
        result = self.run_mode('bad-page-layout', TOTK_REALTIME='0', TOTK_OUTPUT_RES='0')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('direct mouse camera data page layout', result.stdout)

    def test_guard_mismatch_rejected_for_every_site(self):
        for idx in range(25):
            with self.subTest(site_index=idx):
                result = self.run_mode(f'corrupt:{idx}')
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn('direct mouse camera code differs from verified 1.4.3', result.stdout)

    def test_occupied_veneer_space_rejected(self):
        result = self.run_mode('veneer-in-use')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('direct mouse camera veneer space in use', result.stdout)

    def test_occupied_data_page_slot_rejected(self):
        result = self.run_mode('data-in-use')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('direct mouse camera data-page slot in use', result.stdout)

    def test_production_header_has_no_weak_runtime_stubs(self):
        header = (TOTK / 'runtime/tk2_mouse_camera.h').read_text()
        self.assertNotIn('__attribute__((weak))', header)
        self.assertNotIn('__attribute__((weak_import))', header)

    def test_gamepad_mouse_routing_weak_import_and_l_wheel_guard(self):
        """Compile shared/runtime/gamepad_mouse.h under GAME_TOTK2 both standalone (unlinked weak_import)
        and linked against direct camera hooks; verify active routing, focus-loss reset, and L-button
        ability-wheel fallback (gamepad_game_mouse_points)."""
        probe_src = Path(self.directory.name) / 'gamepad_mouse_probe.m'
        probe_src.write_text(r'''
#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int connected; uint64_t buttons; int32_t lx, ly, rx, ry; } RuntimeGamepadState;
enum { CONTROLLER_MOUSE_BUTTONS = 5, CONTROLLER_MOUSE_FIRST = 17 };
static pthread_mutex_t gamepadLock = PTHREAD_MUTEX_INITIALIZER;
static int32_t stronger_axis(int32_t a, int32_t b) { return abs(b) > abs(a) ? b : a; }
static int setting_read(const char *n, char *w, size_t s, char *p, size_t ps) { (void)n;(void)w;(void)s;(void)p;(void)ps; return 0; }
static void setting_write(const char *n, const char *w, const char *what) { (void)n;(void)w;(void)what; }
static int runtime_gyro_enabled(void) { return 0; }
static void runtime_motion_mouse(int on) { (void)on; }
static void runtime_motion_feed_mouse(const double a[3], const double g[3], uint64_t t) { (void)a;(void)g;(void)t; }
uint64_t runtime_now_ns(void) { return 1000000000ULL; }
static void runtime_input_mouse(int b, int d) { (void)b;(void)d; }
static void refresh_gamepads(void) {}
static void gamepad_game_mouse_mode(int on) { (void)on; }
static void gamepad_game_mouse_moved(void) {}
static int g_pointing = 0;
static int gamepad_game_mouse_points(void) { return g_pointing; }
void runtime_mouse_release(void);
#ifdef LINK_REAL_PATCHES
void runtime_auto_attach_install(void *m, uint64_t stub) { (void)m; (void)stub; }
void runtime_survey_init(void *m) { (void)m; }
uint8_t *runtime_bench_cam;
_Noreturn void runtime_fail(const char *m) { fprintf(stderr, "fail: %s\n", m); exit(3); }
void *runtime_symbol(const char *n) { (void)n; return NULL; }
void *runtime_hle_wrap_named(void *fn, const char *n) { (void)n; return fn; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *n, int v) { (void)n; (void)v; }
void totk_prompt_set_atlas(const uint8_t *m, unsigned w, unsigned h, size_t s, const void *r, unsigned c) {
    (void)m;(void)w;(void)h;(void)s;(void)r;(void)c;
}
void runtime_player_init(void *m) { (void)m; }
int vr_link_views(void) { return 0; }
int vr_resolution(unsigned *w, unsigned *h) { (void)w;(void)h; return 0; }
#endif

#define GAMEPAD_MOUSE_MODE 1
int runtime_gamepad_type(int *detected) { if (detected) *detected = -1; return 0; }
static uint64_t dsuAt;   /* dsu_client.h */
static int hid_pad_gamecontroller_attached(void) { return 0; }   /* gamepad_hid_pad.h */
#include "gamepad_mouse.h"

#ifdef LINK_DIRECT
static int g_active = 0;
static int g_move_calls = 0;
static int g_reset_calls = 0;
static double g_last_dx = 0, g_last_dy = 0;
int runtime_tk2_mouse_camera_active(void) { return g_active; }
int runtime_tk2_mouse_camera_move(double dx, double dy, int sens, int inv) {
    (void)sens; (void)inv;
    if (!g_active) return 0;
    g_move_calls++; g_last_dx = dx; g_last_dy = dy;
    return 1;
}
void runtime_tk2_mouse_camera_reset(void) { g_reset_calls++; g_active = 0; }
#endif

int main(void) {
    (void)mouse_auto_start;   /* gamepad_core.h starts it; tests/test_mouse.py checks it */
    (void)mouse_physical; (void)mouse_reset_locked; (void)mouse_start;
    mouseTicksByHand = 1;
    runtime_mouse_set(1);
#ifdef LINK_DIRECT
    /* Active, L not held: direct camera consumes move, suppresses virtual right stick, keeps physical stick. */
    g_active = 1; g_pointing = 0;
    runtime_mouse_move(12.0, -4.0);
    mouse_tick();
    RuntimeGamepadState pad = {.rx = 5000, .ry = -4000};
    pthread_mutex_lock(&gamepadLock);
    mouse_stick_merge_locked(&pad);
    pthread_mutex_unlock(&gamepadLock);
    if (g_move_calls != 1 || g_last_dx != 12.0 || g_last_dy != -4.0) { printf("FAIL active move\n"); return 1; }
    if (mouseRX != 0 || mouseRY != 0) { printf("FAIL virtual stick not zeroed\n"); return 1; }
    if (pad.rx != 5000 || pad.ry != -4000) { printf("FAIL physical stick altered\n"); return 1; }

    /* L held (ability wheel): direct camera MUST yield to mouse_look pointing and reset! */
    g_pointing = 1;
    int prev_moves = g_move_calls, prev_resets = g_reset_calls;
    mouse_tick();
    runtime_mouse_move(25.0, 0.0);
    mouse_tick();
    RuntimeGamepadState wheel = {.rx = 0, .ry = 0};
    pthread_mutex_lock(&gamepadLock);
    mouse_stick_merge_locked(&wheel);
    pthread_mutex_unlock(&gamepadLock);
    if (g_move_calls != prev_moves) { printf("FAIL L-wheel move went to direct camera\n"); return 1; }
    if (g_reset_calls <= prev_resets) { printf("FAIL L-wheel did not reset direct camera\n"); return 1; }
    if (wheel.rx == 0) { printf("FAIL L-wheel did not merge virtual stick (rx=%d)\n", wheel.rx); return 1; }

    /* Focus loss calls runtime_tk2_mouse_camera_reset(). */
    g_pointing = 0; g_active = 1;
    prev_resets = g_reset_calls;
    runtime_mouse_release();
    if (g_reset_calls != prev_resets + 1 || g_active != 0) { printf("FAIL focus-loss reset\n"); return 1; }
    printf("OK linked\n");
#elif defined(LINK_REAL_PATCHES)
    /* Real-link GAME_TOTK2 against production game_patches_ns2.c (NO -U / dynamic_lookup):
       weak_import symbols resolve to production definitions; starts inactive and falls back to stick emulation. */
    if (&runtime_tk2_mouse_camera_active == NULL || &runtime_tk2_mouse_camera_move == NULL ||
        &runtime_tk2_mouse_camera_reset == NULL) { printf("FAIL real-link symbols NULL\n"); return 1; }
    if (runtime_tk2_mouse_camera_active() != 0) { printf("FAIL expected inactive before patches\n"); return 1; }
    runtime_mouse_move(20.0, 0.0);
    mouse_tick();
    RuntimeGamepadState pad = {0};
    pthread_mutex_lock(&gamepadLock);
    mouse_stick_merge_locked(&pad);
    pthread_mutex_unlock(&gamepadLock);
    if (pad.rx == 0) { printf("FAIL real-link fallback stick zero\n"); return 1; }
    runtime_mouse_release();
    printf("OK real-tk2\n");
#elif defined(NON_TK2_TARGET)
    /* Real-link non-TK2 target (v143 / bw2) with NO -U / dynamic_lookup:
       compiles and links with zero missing-symbol errors and routes mouse to stick emulation. */
    runtime_mouse_move(20.0, 0.0);
    mouse_tick();
    RuntimeGamepadState pad = {0};
    pthread_mutex_lock(&gamepadLock);
    mouse_stick_merge_locked(&pad);
    pthread_mutex_unlock(&gamepadLock);
    if (pad.rx == 0) { printf("FAIL non-tk2 stick zero\n"); return 1; }
    runtime_mouse_release();
    printf("OK non-tk2\n");
#else
    /* Standalone unlinked build: weak_import symbols are NULL; falls back cleanly to stick emulation. */
    if (&runtime_tk2_mouse_camera_active != NULL || &runtime_tk2_mouse_camera_move != NULL ||
        &runtime_tk2_mouse_camera_reset != NULL) { printf("FAIL weak_import not NULL\n"); return 1; }
    runtime_mouse_move(20.0, 0.0);
    mouse_tick();
    RuntimeGamepadState pad = {0};
    pthread_mutex_lock(&gamepadLock);
    mouse_stick_merge_locked(&pad);
    pthread_mutex_unlock(&gamepadLock);
    if (pad.rx == 0) { printf("FAIL standalone fallback stick zero\n"); return 1; }
    runtime_mouse_release();
    printf("OK standalone\n");
#endif
    return 0;
}
''')
        standalone_flags = [
            '-Wl,-U,_runtime_tk2_mouse_camera_active',
            '-Wl,-U,_runtime_tk2_mouse_camera_move',
            '-Wl,-U,_runtime_tk2_mouse_camera_reset',
        ]
        configs = [
            ('standalone', 'OK standalone',
             ['-DGAME_TOTK2=1', '-DGAME_NS2=1', *standalone_flags]),
            ('linked', 'OK linked',
             ['-DGAME_TOTK2=1', '-DGAME_NS2=1', '-DLINK_DIRECT=1']),
            ('real-tk2', 'OK real-tk2',
             ['-DGAME_TOTK2=1', '-DGAME_NS2=1', '-DLINK_REAL_PATCHES=1',
              '-I' + str(TOTK / 'runtime'),
              '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
              str(TOTK / 'runtime/game_patches_ns2.c')]),
            ('non-tk2-v143', 'OK non-tk2',
             ['-DGAME_TOTK_RT=1', '-DNON_TK2_TARGET=1']),
            ('non-tk2-bw2', 'OK non-tk2',
             ['-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1', '-DNON_TK2_TARGET=1',
              *(f'-Wl,-U,_runtime_botw_mouse_camera_{n}' for n in ('active', 'move', 'reset'))]),
        ]
        for label, expected, extra in configs:
            with self.subTest(config=label):
                exe = Path(self.directory.name) / f'probe-{label}'
                build = subprocess.run(
                    [self.compiler, '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                     '-I' + str(ROOT / 'shared/runtime'), str(probe_src),
                     '-framework', 'Foundation', '-o', str(exe), *extra],
                    capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, f'{label} build failed:\n{build.stdout}\n{build.stderr}')
                run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, f'{label} run failed:\n{run.stdout}\n{run.stderr}')
                self.assertIn(expected, run.stdout)


if __name__ == '__main__':
    unittest.main()
