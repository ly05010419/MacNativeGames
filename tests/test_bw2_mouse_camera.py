"""Offline ARM64 unit tests for Breath of the Wild NS2 (GAME_BOTW2) direct mouse camera patches
(games/totk/runtime/botw_mouse_camera.h, games/totk/runtime/bw2_patches.h, shared/runtime/gamepad_mouse.h)."""
from pathlib import Path
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'

# All 18 verified instruction words in bw2_patch_mouse_camera() (all 15 PR #2231 counterparts + pacibsp + 2 getters).
VERIFIED_OFFSETS = (
    '13cc998', '9ff660', '9ff664', '9ff668',
    '88a34c', '88a350', '8b0398', '8b039c', '8b8184', '8b8188',
    '885b0c', '885b1c', '887b94', '887b9c',
    '9bc7bc', '9bc7d4', '9db650', '9db670',
)


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64',
                     'executes patched ARM64 veneers natively on Apple Silicon')
class Bw2MouseCameraTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the ARM64 patch probe')
        cls.tmp = tempfile.TemporaryDirectory()
        cls.probe = Path(cls.tmp.name) / 'test-bw2-mouse-camera'
        build = subprocess.run(
            [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_BOTW2=1', '-DGAME_NS2=1',
             '-I' + str(TOTK / 'runtime'),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(ROOT / 'tests/test_bw2_mouse_camera.c'),
             str(TOTK / 'runtime/game_patches_ns2.c'),
             '-o', str(cls.probe)],
            capture_output=True, text=True)
        if build.returncode:
            cls.tmp.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_probe(self, *args, **env):
        clean_env = {k: v for k, v in os.environ.items()
                     if k not in ('TOTK_MOUSE_DIRECT', 'TOTK_REALTIME', 'TOTK_OUTPUT_RES')}
        clean_env.update(env)
        return subprocess.run([str(self.probe), *args], capture_output=True, text=True,
                              env=clean_env, timeout=60, cwd=self.tmp.name)

    def test_native_veneers_and_zero_delta_passthrough(self):
        result = self.run_probe('run')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; run (9 mouse sites patched)', result.stdout)

    def test_works_with_realtime_disabled(self):
        result = self.run_probe('no-realtime', TOTK_REALTIME='0')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; no-realtime (9 mouse sites patched)', result.stdout)

    def test_env_opt_out_leaves_code_untouched(self):
        result = self.run_probe('disabled', TOTK_MOUSE_DIRECT='0')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; disabled (0 mouse sites patched)', result.stdout)

    def test_guard_mismatch_rejected_for_every_site(self):
        for off in VERIFIED_OFFSETS:
            for bad in ('12345678', '0'):
                with self.subTest(off=off, bad=bad):
                    result = self.run_probe('mismatch', off, bad)
                    self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                    self.assertIn('direct mouse camera code differs', result.stdout)

    def test_occupied_veneer_space_rejected(self):
        for at in (0, 39, 75, 160, 280, 335):
            with self.subTest(at=at):
                result = self.run_probe('tail-in-use', str(at))
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn('direct mouse camera veneer space in use', result.stdout)

    def test_occupied_data_page_slot_rejected(self):
        for at in (0, 8, 12, 16, 20, 23):
            with self.subTest(at=at):
                result = self.run_probe('data-in-use', str(at))
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn('direct mouse camera data-page slot in use', result.stdout)

    def test_gamepad_mouse_routing_for_botw2_and_botw190(self):
        """Verify shared/runtime/gamepad_mouse.h routes mouse motion to direct camera when active
        and falls back to stick panning when inactive, for both GAME_BOTW2 and GAME_BOTW190."""
        compiler = shutil.which('xcrun')
        if not compiler:
            self.skipTest('xcrun required for Objective-C gamepad probe')
        probe_src = Path(self.tmp.name) / 'gamepad_route_probe.m'
        probe_src.write_text('''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "input_prompts.h"

static int g_direct_active = 0;
static int g_direct_moves = 0;
static int g_direct_resets = 0;
static double g_last_dx = 0, g_last_dy = 0;
static int g_last_sens = 0, g_last_inv = 0;

int runtime_botw_mouse_camera_active(void) { return g_direct_active; }
int runtime_botw_mouse_camera_move(double dx, double dy, int sens, int inv) {
    if (!g_direct_active) return 0;
    g_direct_moves++; g_last_dx = dx; g_last_dy = dy; g_last_sens = sens; g_last_inv = inv;
    return 1;
}
void runtime_botw_mouse_camera_reset(void) { g_direct_resets++; }

#include "gamepad.m"
#include "dsu/motion_stubs.h"

/* Stubs required by gamepad.m */
static uint64_t g_now = 1000000000ULL;
uint64_t runtime_now_ns(void) { return g_now; }
_Noreturn void runtime_fail(const char *msg) { fprintf(stderr, "fail: %s\\n", msg); exit(3); }
void runtime_feedback_attach(GCController *controller) { (void)controller; }
void runtime_feedback_detach(GCController *controller) { (void)controller; }
void runtime_feedback_quiet(void) {}
void runtime_input_mouse(int button, int down) { (void)button; (void)down; }
uint64_t runtime_keyboard_buttons(void) { return 0; }
int runtime_gyro_enabled(void) { return 0; }
void runtime_motion_mouse(int on) { (void)on; }
void runtime_motion_feed_mouse(const double acc[3], const double gyro[3], uint64_t ns) { (void)acc; (void)gyro; (void)ns; }
void runtime_prompt_note_input(PromptDevice device) { (void)device; }
void runtime_prompt_mouse_mode(int enabled) { (void)enabled; }
void runtime_prompt_controller(const uint16_t *map) { (void)map; }

int main(int argc, char **argv) {
    (void)argc;
    char controls[1024];
    snprintf(controls, sizeof controls, "%s/controls.txt", argv[1]);
    setenv("TOTK_CONTROLS", controls, 1);
    mouseTicksByHand = 1;
    runtime_mouse_set(1);

    /* 1. Direct camera inactive -> falls back to right-stick panning. */
    g_direct_active = 0;
    runtime_mouse_move(15.0, -5.0);
    mouse_tick();
    RuntimeGamepadState st = {0};
    runtime_gamepad_read(&st);
    assert(g_direct_moves == 0);
    assert(st.rx != 0 || st.ry != 0);

    /* 2. Direct camera active -> routes move to direct camera and suppresses mouseRX/mouseRY on stick. */
    g_direct_active = 1;
    runtime_mouse_move(12.0, 4.0);
    assert(g_direct_moves == 1 && g_last_dx == 12.0 && g_last_dy == 4.0 && g_last_sens == 50 && g_last_inv == 0);
    mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    assert(st.rx == 0 && st.ry == 0);

    /* 3. Release resets direct mouse camera. */
    runtime_mouse_release();
    assert(g_direct_resets == 1);

    printf("OK\\n");
    return 0;
}
''')
        for label, defs in (('bw2', ['-DGAME_BOTW2=1', '-DGAME_NS2=1']),
                            ('botw190', ['-DGAME_BOTW190=1', '-DGAME_BOTW=1'])):
            with self.subTest(target=label):
                bin_path = Path(self.tmp.name) / f'gamepad-route-{label}'
                data_dir = Path(self.tmp.name) / f'data-{label}'
                data_dir.mkdir(exist_ok=True)
                build = subprocess.run(
                    ['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                     '-Wno-deprecated-declarations', '-Wno-unused-function', '-DGAME_TOTK_RT=1', *defs,
                     '-I' + str(TOTK / 'runtime'),
                     '-I' + str(TOTK / 'tests'),
                     '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                     str(probe_src),
                     '-framework', 'Foundation', '-framework', 'GameController', '-framework', 'IOKit',
                     '-o', str(bin_path)],
                    capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                run = subprocess.run([str(bin_path), str(data_dir)], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertEqual(run.stdout.strip(), 'OK')


if __name__ == '__main__':
    unittest.main()
