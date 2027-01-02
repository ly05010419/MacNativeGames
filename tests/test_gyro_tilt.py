"""Unit and integration tests for BotW / BotW NS2 gyro-less controller tilt mode (rebased from PR #1354 by @liafonx)."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
GFX = TOTK / 'third_party/d2r_gfx/gfx/nvn'
SHARED = ROOT / 'shared/runtime'

GAMEPAD_INTEGRATION_PROBE = textwrap.dedent(r"""
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#include "runtime.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fakeNow = 1000000000ull;
uint64_t runtime_now_ns(void) { return fakeNow; }
void runtime_fail(const char *reason) { fprintf(stderr, "runtime_fail: %s\n", reason); abort(); }
void runtime_feedback_attach(GCController *c) { (void)c; }
void runtime_feedback_detach(GCController *c) { (void)c; }
void runtime_feedback_quiet(void) {}
void runtime_feedback_motion_source_changed(void) {}
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *reads) { if (values) *values = 0; if (reads) *reads = 0; }
int runtime_handheld_mode(void) { return 0; }
void runtime_front_request_close(void) { abort(); }
void runtime_front_text_input_cancel(void) {}
int runtime_front_text_input(const RuntimeTextRequest *req, char *out, size_t size) { (void)req; (void)out; (void)size; return 0; }
void runtime_survey_cancel_user(void) {}
void runtime_autoload_user_input(void) {}
int runtime_survey_command(const char *line) { (void)line; return 0; }
int runtime_hid_feedback_flag(const char *name, int v) { (void)name; (void)v; return 0; }
void runtime_rumble_set(unsigned side, float al, float fl, float ah, float fh) { (void)side; (void)al; (void)fl; (void)ah; (void)fh; }
int runtime_output_modes(void) { return 0; }
int runtime_output_mode_set(int mode) { (void)mode; return 0; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
void runtime_front_capture_frame(const char *path) { (void)path; }
void runtime_front_resize_aspect(double r) { (void)r; }
float runtime_aspect_ratio(void) { return 0; }
int runtime_aspect_set_ratio(float r) { (void)r; return 0; }
int runtime_cheats_count(void) { return 0; }
const char *runtime_cheats_name(int i) { (void)i; return ""; }
int runtime_cheats_state(int i) { (void)i; return 0; }
int runtime_cheats_set(int i, int on) { (void)i; (void)on; return 0; }
void runtime_cheats_reload_async(void) {}

static int fakeGyroEnabled = 1;
int runtime_gyro_enabled(void) { return fakeGyroEnabled; }

#include "gamepad.m"

/* Exported helpers from input_probe_tu.c (separate TU, testing weak->strong link of runtime_tilt_active). */
void probe_input_setup(void);
void probe_input_read(int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry);

static void run_main_sync(void) {
    __block BOOL done = NO;
    dispatch_async(dispatch_get_main_queue(), ^{ done = YES; });
    NSDate *until = [NSDate dateWithTimeIntervalSinceNow:5];
    while (!done && until.timeIntervalSinceNow > 0)
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:until];
}

int main(int argc, const char **argv) { @autoreleasepool {
    const char *mode = argc > 1 ? argv[1] : "full";
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    assert(runtime_tilt_available() == 1);
    if (!strcmp(mode, "read-saved")) {
        /* Fresh process reads tilt.txt written by an earlier run. */
        assert(runtime_tilt_speed() == 180);
        assert(runtime_tilt_invert() == TILT_INVERT_LY);
        puts("pass: tilt.txt reload");
        return 0;
    }

    /* Persist speed + invert to tilt.txt next to TOTK_CONTROLS. */
    assert(runtime_tilt_speed() == 60);
    assert(runtime_tilt_invert() == 0);
    runtime_tilt_speed_set(180);
    runtime_tilt_invert_set(TILT_INVERT_LY);
    assert(runtime_tilt_speed() == 180);
    assert(runtime_tilt_invert() == TILT_INVERT_LY);
    /* Invalid values are ignored. */
    runtime_tilt_speed_set(45);
    runtime_tilt_invert_set(99);
    assert(runtime_tilt_speed() == 180);
    assert(runtime_tilt_invert() == TILT_INVERT_LY);

    /* Enable input.c Npad so pad_states returns real sticks. */
    probe_input_setup();

    /* Connect generic HID pad (no gyro) and push sticks before tilt mode: sticks pass through to input.c. */
    hidPad.present = 1;
    hidPad.lx = 20000; hidPad.ly = -15000; hidPad.rx = 12000; hidPad.ry = -8000;
    hidPad.buttons = 0;
    refresh_gamepads();
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    probe_input_read(&lx, &ly, &rx, &ry);
    assert(lx == 20000 && ly == -15000 && rx == 12000 && ry == -8000);
    assert(!runtime_tilt_active());

    /* LB (bit 6) then LT (bit 8) within 100 ms turns tilt mode ON, suppressing sticks in input.c. */
    fakeNow += 100000000ull;
    hidPad.buttons = 1ull << 6;
    refresh_gamepads();
    assert(!runtime_tilt_active());
    fakeNow += 100000000ull;
    hidPad.buttons = (1ull << 6) | (1ull << 8);
    refresh_gamepads();
    assert(runtime_tilt_active() == 1);

    /* While tilt mode is active, input.c zeroes all four stick axes while keeping buttons. */
    probe_input_read(&lx, &ly, &rx, &ry);
    assert(lx == 0 && ly == 0 && rx == 0 && ry == 0);

    /* Connecting a controller with real motion (runtime_motion_live(1)) turns tilt mode off when TOTK_GYRO_EMU is unset. */
    unsetenv("TOTK_GYRO_EMU");
    runtime_motion_live(1);
    assert(runtime_motion_controller_live() == 1);
    hidPad.buttons = 0;
    fakeNow += 200000000ull;
    refresh_gamepads();
    assert(!runtime_tilt_active());

    /* With real motion still live, LB+LT does nothing unless TOTK_GYRO_EMU=1; runtime_tilt_allowed matches. */
    assert(runtime_tilt_allowed() == 0);
    fakeNow += 200000000ull;
    hidPad.buttons = (1ull << 6) | (1ull << 8);
    refresh_gamepads();
    assert(!runtime_tilt_active());

    setenv("TOTK_GYRO_EMU", "1", 1);
    assert(runtime_tilt_allowed() == 1);
    hidPad.buttons = 0; fakeNow += 200000000ull; refresh_gamepads();
    hidPad.buttons = (1ull << 6) | (1ull << 8); fakeNow += 50000000ull; refresh_gamepads();
    assert(runtime_tilt_active() == 1);

    /* TOTK_GYRO_EMU=0 turns it off immediately on the next refresh and flips runtime_tilt_allowed to 0. */
    setenv("TOTK_GYRO_EMU", "0", 1);
    assert(runtime_tilt_allowed() == 0);
    hidPad.buttons = 0; fakeNow += 200000000ull; refresh_gamepads();
    assert(!runtime_tilt_active());

    /* Six-axis disabled: runtime_tilt_allowed is 0 even with TOTK_GYRO_EMU=1. */
    setenv("TOTK_GYRO_EMU", "1", 1);
    fakeGyroEnabled = 0;
    assert(runtime_tilt_allowed() == 0);
    fakeGyroEnabled = 1;

    /* Mouse-to-tilt sensor handoff isolation: stale mouse samples and mouse mode toggles cannot contaminate or
       steal fusion while tilt owns it, and mouse cleanly resumes after tilt ends. */
    unsetenv("TOTK_GYRO_EMU");
    runtime_motion_live(0);
    runtime_motion_mouse(1);
    {
        const double mouseAcc[3] = {0, 1, 0}, mouseGyro[3] = {4.0, -3.0, 2.0};
        fakeNow += 10000000ull;
        runtime_motion_feed_mouse(mouseAcc, mouseGyro, fakeNow);
        RuntimeMotionState ms = {0};
        assert(runtime_motion_read(&ms, 1) == 1);
        assert(fabs(ms.acc[1] - 1.0f) < 0.05f);   /* mouse sample active before tilt */
    }
    hidPad.buttons = (1ull << 6) | (1ull << 8); fakeNow += 200000000ull; refresh_gamepads();
    assert(runtime_tilt_active() == 1);
    {
        /* Stale in-flight mouse sample arriving after tilt took ownership MUST be discarded under fusion lock. */
        const double staleMouseAcc[3] = {1, 0, 0}, staleMouseGyro[3] = {9.0, 9.0, 9.0};
        fakeNow += 10000000ull;
        runtime_motion_feed_mouse(staleMouseAcc, staleMouseGyro, fakeNow);
        RuntimeMotionState s = {0};
        if (runtime_motion_read(&s, 1) == 1) {
            /* If the tilt timer already ticked, it must be flat (z = -1 G), never the stale mouse acc (x = 1 G). */
            assert(fabs(s.acc[0]) < 0.2f);
        }
        /* Toggling mouse mode off & back on during tilt mode must NOT reset or disrupt tilt ownership. */
        runtime_motion_mouse(0);
        runtime_motion_mouse(1);
        const double flatAcc[3] = {0, 0, -1}, zeroGyro[3] = {0, 0, 0};
        fakeNow += 10000000ull;
        runtime_motion_feed_tilt(flatAcc, zeroGyro, fakeNow);
        runtime_motion_feed_mouse(staleMouseAcc, staleMouseGyro, fakeNow + 1000000ull);
        assert(runtime_motion_read(&s, 1) == 1);
        assert(fabs(s.acc[2] - (-1.0f)) < 0.05f && fabs(s.gyro[0]) < 0.05f);
    }

    /* Rapid B-button reset deadline: a newer press at/before expiry must not be clobbered by CAS consume. */
    dispatch_sync(tiltQueue, ^{
        tiltHoming = 0;
        uint64_t d1 = fakeNow + TILT_RESET_NS;
        atomic_store(&tiltReset, d1);
        assert(gyro_tilt_reset_consume(&tiltReset, d1 - 1, &tiltHoming) == 1 && !tiltHoming);
        /* Simulate rapid second B press advancing the deadline before consumer runs at d1. */
        uint64_t d2 = d1 + TILT_RESET_NS;
        atomic_store(&tiltReset, d2);
        assert(gyro_tilt_reset_consume(&tiltReset, d1, &tiltHoming) == 1 && !tiltHoming && atomic_load(&tiltReset) == d2);
        assert(gyro_tilt_reset_consume(&tiltReset, d2, &tiltHoming) == 0 && tiltHoming == 1 && atomic_load(&tiltReset) == 0);
        tiltHoming = 0;
    });

    /* Turn tilt off via LB+LT: stale tilt sample is discarded and mouse mode cleanly regains fusion. */
    hidPad.buttons = 0; fakeNow += 200000000ull; refresh_gamepads();
    hidPad.buttons = (1ull << 6) | (1ull << 8); fakeNow += 50000000ull; refresh_gamepads();
    assert(!runtime_tilt_active());
    {
        const double staleTiltAcc[3] = {0, 0, 1}, staleTiltGyro[3] = {5.0, 0, 0};
        const double mouseAcc[3] = {0, 0, -1}, mouseGyro[3] = {0, 0, 0.5};
        fakeNow += 10000000ull;
        runtime_motion_feed_tilt(staleTiltAcc, staleTiltGyro, fakeNow);
        RuntimeMotionState s = {0};
        assert(runtime_motion_read(&s, 1) == 0);   /* stale tilt sample rejected after handoff */
        fakeNow += 10000000ull;
        runtime_motion_feed_mouse(mouseAcc, mouseGyro, fakeNow);
        assert(runtime_motion_read(&s, 1) == 1);
        assert(fabs(s.acc[2] - (-1.0f)) < 0.05f);
    }
    runtime_motion_mouse(0);

    /* Disconnecting the last controller turns tilt mode off. */
    hidPad.buttons = 0; fakeNow += 200000000ull; refresh_gamepads();
    hidPad.buttons = (1ull << 6) | (1ull << 8); fakeNow += 200000000ull; refresh_gamepads();
    assert(runtime_tilt_active() == 1);
    hidPad.present = 0; hidPad.buttons = 0; fakeNow += 200000000ull; refresh_gamepads();
    assert(!runtime_tilt_active());

    /* iOS on-screen touchpad tilt mode (no physical controller connected; phone gyro active):
       L (bit 6) + ZL (bit 8) toggles tilt ON, suppresses phone gyro and touch sticks, survives refresh_gamepads(),
       drives tilt pose from touch sticks, B triggers homing deadline, and L+ZL toggles tilt OFF. */
    runtime_motion_phone(1);
    {
        RuntimeGamepadState ts = {.connected = 1, .buttons = 1ull << 6};
        fakeNow += 200000000ull;
        runtime_touch_pad_set(&ts);
        assert(!runtime_tilt_active());
        ts.buttons = (1ull << 6) | (1ull << 8);
        fakeNow += 50000000ull;
        runtime_touch_pad_set(&ts);
        assert(runtime_tilt_active() == 1);

        /* refresh_gamepads with no physical pad must keep tilt ON while touch pad is connected. */
        refresh_gamepads();
        assert(runtime_tilt_active() == 1);

        /* Touch stick moves tilt pose via tilt_tick while input.c zeroes sticks sent to the game. */
        ts.buttons = 0; ts.lx = 32767; ts.ly = 0; ts.rx = 0; ts.ry = 0;
        fakeNow += 20000000ull;
        runtime_touch_pad_set(&ts);
        probe_input_read(&lx, &ly, &rx, &ry);
        assert(lx == 0 && ly == 0 && rx == 0 && ry == 0);
        dispatch_sync(tiltQueue, ^{
            fakeNow += TILT_TICK_NS;
            tilt_tick();
            fakeNow += TILT_TICK_NS;
            tilt_tick();
        });
        RuntimeMotionState s = {0};
        assert(runtime_motion_read(&s, 1) == 1);
        /* Phone gyro samples arriving while tilt owns fusion must be dropped. */
        const double phoneAcc[3] = {0, 1, 0}, phoneGyro[3] = {5.0, 0, 0};
        fakeNow += 10000000ull;
        runtime_motion_feed(phoneAcc, phoneGyro, fakeNow);
        RuntimeMotionState s2 = {0};
        assert(runtime_motion_read(&s2, 1) == 1 && fabs(s2.acc[1]) < 0.2f);

        /* B on touch pad sets reset deadline. */
        ts.lx = 0; ts.buttons = 2;
        fakeNow += 20000000ull;
        runtime_touch_pad_set(&ts);
        assert(atomic_load(&tiltReset) != 0);

        /* L + ZL on touch pad turns tilt OFF and releases sticks back to input.c. */
        ts.buttons = 0; fakeNow += 200000000ull; runtime_touch_pad_set(&ts);
        ts.buttons = (1ull << 6) | (1ull << 8); fakeNow += 50000000ull; runtime_touch_pad_set(&ts);
        assert(!runtime_tilt_active());
        ts = (RuntimeGamepadState){0};
        runtime_touch_pad_set(&ts);
    }
    runtime_motion_phone(0);

    /* After tilt mode is off, sticks reach input.c again. */
    hidPad.present = 1; hidPad.lx = 24000; hidPad.ly = 0; hidPad.rx = 0; hidPad.ry = 0;
    refresh_gamepads();
    probe_input_read(&lx, &ly, &rx, &ry);
    assert(lx == 24000);
    run_main_sync();
    puts("pass: tilt gamepad + input + motion_fusion integration");
#else
    /* Non-BotW builds (TOTK 1.4.3, TOTK NS2) do not compile tilt mode or call runtime_tilt_active in input.c. */
    probe_input_setup();
    hidPad.present = 1; hidPad.lx = 18000; hidPad.buttons = (1ull << 6) | (1ull << 8);
    refresh_gamepads();
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    probe_input_read(&lx, &ly, &rx, &ry);
    assert(lx == 18000);
    (void)mode;
    (void)run_main_sync;
    puts("pass: tilt disabled for non-BotW build");
#endif
    return 0;
}}
""")

INPUT_TU = textwrap.dedent(r"""
#include "input.c"
#include <assert.h>

void probe_input_setup(void) {
    uint32_t id = 0;
    initialize();
    supported_ids(&id, 1);
    supported_styles(1);
}

void probe_input_read(int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) {
    uint32_t id = 0;
    NpadState st = {0};
    assert(full_states(&st, 1, &id) == 1);
    *lx = st.lx; *ly = st.ly; *rx = st.rx; *ry = st.ry;
}
""")


class GyroTiltMathTests(unittest.TestCase):
    def test_pure_c_gyro_tilt_ubsan(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'test-gyro-tilt'
            cmd = [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=undefined', '-fno-sanitize-recover=all',
                   str(ROOT / 'tests/test_gyro_tilt.c'), '-o', str(exe)]
            res = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('gyro tilt: ok', run.stdout)

    def test_shared_header_and_totk_symlink(self):
        self.assertTrue((SHARED / 'gyro_tilt.h').is_file())
        link = TOTK / 'runtime/gyro_tilt.h'
        self.assertTrue(link.is_symlink())
        self.assertEqual(os.readlink(link), '../../../shared/runtime/gyro_tilt.h')
        self.assertEqual(link.resolve(), (SHARED / 'gyro_tilt.h').resolve())


@unittest.skipUnless(sys.platform == 'darwin', 'Objective-C runtime / AppKit tests require macOS')
class GyroTiltRuntimeAndPanelTests(unittest.TestCase):
    def _build_integration(self, tmp, name, extra_defines):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        src = Path(tmp) / f'{name}.m'
        src.write_text(GAMEPAD_INTEGRATION_PROBE)
        input_tu = Path(tmp) / f'{name}_input.c'
        input_tu.write_text(INPUT_TU)
        exe = Path(tmp) / name
        cmd = [
            compiler, '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
            '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1', *extra_defines,
            '-I' + str(TOTK / 'runtime'), '-I' + str(GFX / 'include'),
            '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip',
            str(src), str(input_tu), str(TOTK / 'runtime/motion_fusion.c'),
            str(TOTK / 'runtime/input_prompts.m'),
            '-framework', 'Foundation', '-framework', 'GameController', '-framework', 'IOKit',
            '-framework', 'CoreGraphics', '-framework', 'CoreText',
            '-o', str(exe),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        self.assertEqual(res.returncode, 0, f'{name} compile failed:\n{res.stdout}\n{res.stderr}')
        return exe

    def test_botw_and_botw2_tilt_integration_and_persistence(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name, defines in (
                ('botw190_tilt', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1']),
                ('bw2_tilt', ['-DGAME_BOTW2=1', '-DGAME_NS2=1']),
            ):
                with self.subTest(target=name):
                    exe = self._build_integration(tmp, name, defines)
                    cfg_dir = Path(tmp) / f'cfg_{name}'
                    cfg_dir.mkdir()
                    env = os.environ.copy()
                    env['TOTK_CONTROLS'] = str(cfg_dir / 'controls.txt')
                    env.pop('TOTK_GYRO_EMU', None)
                    run1 = subprocess.run([str(exe), 'full'], env=env, capture_output=True, text=True, timeout=30)
                    self.assertEqual(run1.returncode, 0, run1.stdout + run1.stderr)
                    self.assertIn('pass: tilt gamepad + input + motion_fusion integration', run1.stdout)
                    tilt_txt = cfg_dir / 'tilt.txt'
                    self.assertTrue(tilt_txt.is_file(), 'tilt.txt must be persisted next to controls.txt')
                    self.assertEqual(tilt_txt.read_text(), 'speed = 180\ninvert = ly\n')
                    # Fresh process reloads speed=180, invert=ly from tilt.txt
                    run2 = subprocess.run([str(exe), 'read-saved'], env=env, capture_output=True, text=True, timeout=30)
                    self.assertEqual(run2.returncode, 0, run2.stdout + run2.stderr)
                    self.assertIn('pass: tilt.txt reload', run2.stdout)

    def test_non_botw_builds_keep_tilt_disabled(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name, defines in (
                ('totk_v143_no_tilt', ['-DTOTK_GAME_V143=1']),
                ('tk2_no_tilt', ['-DGAME_TOTK2=1', '-DGAME_NS2=1']),
            ):
                with self.subTest(target=name):
                    exe = self._build_integration(tmp, name, defines)
                    # Verify non-BotW input.c emits zero runtime_tilt_active references/symbols.
                    nm = subprocess.run(['nm', '-m', str(exe)], capture_output=True, text=True, timeout=15)
                    self.assertEqual(nm.returncode, 0, nm.stderr)
                    self.assertNotIn('runtime_tilt_active', nm.stdout)
                    run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn('pass: tilt disabled for non-BotW build', run.stdout)

    def test_settings_panel_tilt_menus_probe(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'settings-panel-tilt-probe'
            cmd = [
                compiler, '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                '-Wno-deprecated-declarations', '-I' + str(GFX / 'include'),
                '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip',
                str(ROOT / 'tests/settings_panel_probe.m'),
                str(TOTK / 'runtime/input_prompts.m'),
                '-framework', 'CoreText', '-framework', 'CoreGraphics',
                str(ROOT / 'tests/settings_output_fixture.c'),
                *[str(GFX / f) for f in ('totk_mfx.m', 'totk_mfx_up.m', 'totk_taa.m', 'fps_overlay.c')],
                '-framework', 'Cocoa', '-framework', 'Metal', '-framework', 'MetalFX',
                '-framework', 'QuartzCore', '-framework', 'CoreVideo', '-framework', 'ImageIO',
                '-o', str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            run = subprocess.run([str(exe), 'tilt'], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pass: tilt mode settings menus', run.stdout)

    def test_iphoneos_arm64_syntax_checks(self):
        sdk = subprocess.run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], capture_output=True, text=True)
        if sdk.returncode != 0 or not sdk.stdout.strip():
            self.skipTest('iphoneos SDK not available')
        sdk_path = sdk.stdout.strip()
        common = [
            'xcrun', '--sdk', 'iphoneos', 'clang', '-arch', 'arm64', '-isysroot', sdk_path,
            '-mios-version-min=17.0', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
            '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1',
            '-I' + str(TOTK / 'runtime'), '-I' + str(GFX), '-I' + str(GFX / 'include'),
            '-fsyntax-only',
        ]
        targets = (
            ('bw2_input', ['-DGAME_BOTW2=1', '-DGAME_NS2=1', str(TOTK / 'runtime/input.c')]),
            ('bw2_gamepad', ['-fobjc-arc', '-DGAME_BOTW2=1', '-DGAME_NS2=1', str(TOTK / 'runtime/gamepad.m')]),
            ('bw2_motion', ['-DGAME_BOTW2=1', '-DGAME_NS2=1', str(TOTK / 'runtime/motion_fusion.c')]),
            ('botw190_input', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1', str(TOTK / 'runtime/input.c')]),
            ('botw190_gamepad', ['-fobjc-arc', '-DGAME_BOTW=1', '-DGAME_BOTW190=1', str(TOTK / 'runtime/gamepad.m')]),
            ('botw190_motion', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1', str(TOTK / 'runtime/motion_fusion.c')]),
        )
        for label, args in targets:
            with self.subTest(target=label):
                res = subprocess.run(common + args, capture_output=True, text=True, timeout=60)
                self.assertEqual(res.returncode, 0, f'{label} iphoneos syntax failed:\n{res.stdout}\n{res.stderr}')


if __name__ == '__main__':
    unittest.main()
