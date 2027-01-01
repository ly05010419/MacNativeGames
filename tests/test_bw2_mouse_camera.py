"""Offline ARM64 unit tests for Breath of the Wild NS2 (GAME_BOTW2) & 1.9.0 (GAME_BOTW190) direct mouse camera
(games/totk/runtime/botw_mouse_camera.h, bw2_patches.h, gamepad_game.h, shared/runtime/gamepad_mouse.h)."""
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

# All 20 verified instruction words in bw2_patch_mouse_camera()
# (15 PR #2231 counterparts + pacibsp entry + 2 reverse getters + 2 pause-state instructions).
VERIFIED_OFFSETS = (
    '13cc998', '9ff660', '9ff664', '9ff668',
    '88a34c', '88a350', '8b0398', '8b039c', '8b8184', '8b8188',
    '885b0c', '885b1c', '887b94', '887b9c',
    '9bc7bc', '9bc7d4', '9db650', '9db670',
    '9eca74', '9eca78',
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
             '-framework', 'CoreFoundation',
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
                     if k not in ('TOTK_MOUSE_DIRECT', 'TOTK_REALTIME', 'TOTK_OUTPUT_RES', 'TOTK_PICKED',
                                  'TOTK_FONT_RES', 'TOTK_CAPTURE_RES')}
        clean_env['TOTK_FONT_RES'] = '0'
        clean_env['TOTK_CAPTURE_RES'] = '0'
        clean_env['TOTK_PICKED'] = '0'   # non-picked patch fixture; picked object is tested in test_bw2_picked.py
        clean_env.update(env)
        return subprocess.run([str(self.probe), *args], capture_output=True, text=True,
                              env=clean_env, timeout=60, cwd=self.tmp.name)

    def test_native_veneers_abi_poison_and_zero_delta_passthrough(self):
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

    def test_all_zero_image_is_rejected(self):
        result = self.run_probe('all-zero')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('direct mouse camera code differs', result.stdout)

    def test_truncated_text_is_rejected(self):
        # 0x13cc998 lies past canvas/aspect/pouch patches and cuts off MOUSE_FRAME specifically.
        result = self.run_probe('truncated', '13cc998')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('direct mouse camera code differs', result.stdout)
        # Earlier truncations must also fail cleanly (never silently skip).
        for limit in ('9eca74', '88a350'):
            with self.subTest(text_end=limit):
                res = self.run_probe('truncated', limit)
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn('differs from verified 1.9.0', res.stdout)

    def test_bad_pause_state_bounds_rejected(self):
        for mode in ('bad-pause-lo', 'bad-pause-hi'):
            with self.subTest(mode=mode):
                result = self.run_probe(mode)
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn('pause state outside module BSS', result.stdout)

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

    def test_production_header_has_no_weak_runtime_stubs(self):
        """Linking game_patches_ns2.c without runtime_mouse_enabled / runtime_now_ns / runtime_hle_wrap_named
        must fail at link time (no silent production weak stubs)."""
        stub_src = Path(self.tmp.name) / 'missing_syms.c'
        stub_src.write_text('''
#include "runtime.h"
#include "game_patches.h"
#include <stdlib.h>
_Noreturn void runtime_fail(const char *m) { (void)m; exit(3); }
void *runtime_symbol(const char *n) { (void)n; return NULL; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *n, int v) { (void)n; (void)v; }
int main(void) { Module m = {0}; runtime_game_patches(&m); return 0; }
''')
        build = subprocess.run(
            ['xcrun', 'clang', '-std=c11', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
             '-I' + str(TOTK / 'runtime'), '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(stub_src), str(TOTK / 'runtime/game_patches_ns2.c'),
             '-o', str(Path(self.tmp.name) / 'missing-syms')],
            capture_output=True, text=True)
        self.assertNotEqual(build.returncode, 0, 'linking without required runtime symbols should fail')
        for sym in ('_runtime_mouse_enabled', '_runtime_now_ns', '_runtime_hle_wrap_named'):
            self.assertIn(sym, build.stderr)

    def test_botw190_strict_mismatch_and_trampoline_abi(self):
        """Verify BotW 1.9.0 botw_mouse_camera_install fails on all-zero, truncated, and single-word-corrupt images,
        and that its mid-function VFR trampoline preserves volatile GPRs, q0..q31, and NZCV when poisoned."""
        probe_src = Path(self.tmp.name) / 'botw190_mc_probe.c'
        probe_src.write_text('''
#include "runtime.h"
#include "game_patches.h"
#include "botw_fov.h"
#include "botw_phys_tick.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *m) { printf("runtime_fail: %s\\n", m); exit(3); }
static int g_mouse_on = 0;
int runtime_mouse_enabled(void) { return g_mouse_on; }
uint64_t runtime_now_ns(void) { return 1000000000ULL; }

void *g_real_fn;
extern void poison_hle(void);
__asm__(
    ".text\\n.p2align 2\\n.globl _poison_hle\\n_poison_hle:\\n"
    "  stp x29, x30, [sp, #-16]!\\n  mov x29, sp\\n"
    "  adrp x16, _g_real_fn@PAGE\\n  ldr x16, [x16, _g_real_fn@PAGEOFF]\\n  blr x16\\n"
    "  movz x0, #0x1000\\n  movk x0, #0xdead, lsl #16\\n  movk x0, #0xbeef, lsl #32\\n  movk x0, #0xbaad, lsl #48\\n"
    "  add x1, x0, #1\\n   add x2, x0, #2\\n   add x3, x0, #3\\n   add x4, x0, #4\\n"
    "  add x5, x0, #5\\n   add x6, x0, #6\\n   add x7, x0, #7\\n   add x8, x0, #8\\n"
    "  add x9, x0, #9\\n   add x10, x0, #10\\n add x11, x0, #11\\n add x12, x0, #12\\n"
    "  add x13, x0, #13\\n add x14, x0, #14\\n add x15, x0, #15\\n add x16, x0, #16\\n add x17, x0, #17\\n"
    "  dup v0.2d, x0\\n   dup v1.2d, x1\\n   dup v2.2d, x2\\n   dup v3.2d, x3\\n"
    "  dup v4.2d, x4\\n   dup v5.2d, x5\\n   dup v6.2d, x6\\n   dup v7.2d, x7\\n"
    "  dup v8.2d, x8\\n   dup v9.2d, x9\\n   dup v10.2d, x10\\n dup v11.2d, x11\\n"
    "  dup v12.2d, x12\\n dup v13.2d, x13\\n dup v14.2d, x14\\n dup v15.2d, x15\\n"
    "  dup v16.2d, x16\\n dup v17.2d, x17\\n dup v18.2d, x0\\n  dup v19.2d, x1\\n"
    "  dup v20.2d, x2\\n  dup v21.2d, x3\\n  dup v22.2d, x4\\n  dup v23.2d, x5\\n"
    "  dup v24.2d, x6\\n  dup v25.2d, x7\\n  dup v26.2d, x8\\n  dup v27.2d, x9\\n"
    "  dup v28.2d, x10\\n dup v29.2d, x11\\n dup v30.2d, x12\\n dup v31.2d, x13\\n"
    "  movz x10, #0xf000, lsl #16\\n  msr nzcv, x10\\n"
    "  ldp x29, x30, [sp], #16\\n  ret\\n"
);
void *runtime_hle_wrap_named(void *fn, const char *n) { (void)n; g_real_fn = fn; return (void *)poison_hle; }

typedef struct { uint64_t x[18], x19, nzcv, q[32][2]; } AbiState;
extern void run_abi(AbiState *st, void *entry);
__asm__(
    ".text\\n.p2align 2\\n.globl _run_abi\\n_run_abi:\\n"
    "  stp x29, x30, [sp, #-144]!\\n  stp x19, x20, [sp, #16]\\n  stp x21, x22, [sp, #32]\\n"
    "  stp x27, x28, [sp, #48]\\n  stp d8, d9, [sp, #64]\\n  stp d10, d11, [sp, #80]\\n"
    "  stp d12, d13, [sp, #96]\\n  stp d14, d15, [sp, #112]\\n  str x0, [sp, #128]\\n"
    "  mov x20, x1\\n  mov x21, x0\\n  ldr x19, [x21, #144]\\n  ldr x22, [x21, #152]\\n  msr nzcv, x22\\n"
    "  add x22, x21, #160\\n"
    "  ldp q0, q1, [x22, #0]\\n    ldp q2, q3, [x22, #32]\\n   ldp q4, q5, [x22, #64]\\n   ldp q6, q7, [x22, #96]\\n"
    "  ldp q8, q9, [x22, #128]\\n  ldp q10, q11, [x22, #160]\\n ldp q12, q13, [x22, #192]\\n ldp q14, q15, [x22, #224]\\n"
    "  ldp q16, q17, [x22, #256]\\n ldp q18, q19, [x22, #288]\\n ldp q20, q21, [x22, #320]\\n ldp q22, q23, [x22, #352]\\n"
    "  ldp q24, q25, [x22, #384]\\n ldp q26, q27, [x22, #416]\\n ldp q28, q29, [x22, #448]\\n ldp q30, q31, [x22, #480]\\n"
    "  ldp x0, x1, [x21, #0]\\n    ldp x2, x3, [x21, #16]\\n   ldp x4, x5, [x21, #32]\\n   ldp x6, x7, [x21, #48]\\n"
    "  ldp x8, x9, [x21, #64]\\n   ldp x10, x11, [x21, #80]\\n ldp x12, x13, [x21, #96]\\n ldp x14, x15, [x21, #112]\\n"
    "  ldp x16, x17, [x21, #128]\\n adr x28, 1f\\n  blr x20\\n1:\\n"
    "  ldr x21, [sp, #128]\\n"
    "  stp x0, x1, [x21, #0]\\n    stp x2, x3, [x21, #16]\\n   stp x4, x5, [x21, #32]\\n   stp x6, x7, [x21, #48]\\n"
    "  stp x8, x9, [x21, #64]\\n   stp x10, x11, [x21, #80]\\n stp x12, x13, [x21, #96]\\n stp x14, x15, [x21, #112]\\n"
    "  stp x16, x17, [x21, #128]\\n str x19, [x21, #144]\\n  mrs x22, nzcv\\n  str x22, [x21, #152]\\n"
    "  add x22, x21, #160\\n"
    "  stp q0, q1, [x22, #0]\\n    stp q2, q3, [x22, #32]\\n   stp q4, q5, [x22, #64]\\n   stp q6, q7, [x22, #96]\\n"
    "  stp q8, q9, [x22, #128]\\n  stp q10, q11, [x22, #160]\\n stp q12, q13, [x22, #192]\\n stp q14, q15, [x22, #224]\\n"
    "  stp q16, q17, [x22, #256]\\n stp q18, q19, [x22, #288]\\n stp q20, q21, [x22, #320]\\n stp q22, q23, [x22, #352]\\n"
    "  stp q24, q25, [x22, #384]\\n stp q26, q27, [x22, #416]\\n stp q28, q29, [x22, #448]\\n stp q30, q31, [x22, #480]\\n"
    "  ldp d14, d15, [sp, #112]\\n ldp d12, d13, [sp, #96]\\n  ldp d10, d11, [sp, #80]\\n  ldp d8, d9, [sp, #64]\\n"
    "  ldp x27, x28, [sp, #48]\\n  ldp x21, x22, [sp, #32]\\n  ldp x19, x20, [sp, #16]\\n  ldp x29, x30, [sp], #144\\n  ret\\n"
);

static int ios_code(void) { return 0; }
static int vr_labo_enabled(void) { return 0; }
static uint32_t adrp_reg(unsigned rd, uint64_t site, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(site >> 12);
    uint32_t imm = (uint32_t)pages & 0x1fffffu;
    return 0x90000000u | ((imm & 3u) << 29) | ((imm >> 2) << 5) | (rd & 31u);
}
static uint32_t branch_to(uint64_t site, uint64_t target) {
    int64_t delta = (int64_t)target - (int64_t)site;
    return 0x14000000u | ((uint32_t)(delta >> 2) & 0x3ffffffu);
}
static void put_words(Module *m, uint64_t off, const uint32_t *w, size_t n, const char *what) {
    (void)what; memcpy(m->base + off, w, 4 * n);
}
static void put_word(Module *m, uint64_t off, uint32_t w, const char *what) { put_words(m, off, &w, 1, what); }

#include "botw_mouse_camera.h"

int main(int argc, char **argv) {
    enum { TEXT_END = 0x15a1c64u, DATA_OFF = 0x1c00000u, KEY_OFF = 0x1f00000u,
           PATCH_OFF = 0x1f10000u, FILE_SIZE = 0x20a7dd4u, DATA = 0x20a8000u, SIZE = DATA + 0x4000u };
    const char *mode = argc > 1 ? argv[1] : "ok";
    uint8_t *img = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    Module m = {.name = "main", .base = img, .size = SIZE, .file_size = FILE_SIZE,
                .text_end = TEXT_END, .data_off = DATA_OFF, .key_off = KEY_OFF, .patch_off = PATCH_OFF};
    if (strcmp(mode, "all-zero") != 0) {
        for (size_t i = 0; i < sizeof botw190_mouse_camera_sites / sizeof *botw190_mouse_camera_sites; i++)
            memcpy(img + botw190_mouse_camera_sites[i].off, &botw190_mouse_camera_sites[i].original, 4);
    }
    if (!strcmp(mode, "corrupt")) {
        uint32_t bad = 0x12345678u;
        memcpy(img + botw190_mouse_camera_sites[4].off, &bad, 4);
    } else if (!strcmp(mode, "truncated")) {
        m.text_end = 0x151d494u;
    }
    botw_mouse_camera_install(&m);

    if (!strcmp(mode, "ok")) {
        uint32_t br_x28 = 0xd61f0380u;
        memcpy(img + 0x151d498u, &br_x28, 4);
        size_t text_rx = (TEXT_END + 0x3fffu) & ~0x3fffULL;
        assert(mprotect(img, text_rx, PROT_READ | PROT_EXEC) == 0);
        assert(mprotect(img + PATCH_OFF, DATA - PATCH_OFF, PROT_READ | PROT_EXEC) == 0);
        sys_icache_invalidate(img, text_rx);
        sys_icache_invalidate(img + PATCH_OFF, DATA - PATCH_OFF);

        for (int on = 0; on <= 1; on++) {
            g_mouse_on = on;
            uint8_t vfr[0x100] = {0};
            float ratio = 0.5f; uint32_t exp_78 = 0x1234u + (uint32_t)on;
            memcpy(vfr + 0x3c, &ratio, 4);
            memcpy(vfr + 0x78, &exp_78, 4);
            AbiState before, after;
            for (unsigned i = 0; i < 18; i++) before.x[i] = 0x2222000033330000ULL + i * 0x0101010101010101ULL;
            before.x19 = (uintptr_t)vfr;
            before.nzcv = 0x50000000ULL;
            for (unsigned i = 0; i < 32; i++) {
                before.q[i][0] = 0x1100220033004400ULL ^ (i * 0x123456789abcdef0ULL);
                before.q[i][1] = 0x9900aa00bb00cc00ULL ^ ((i + 1) * 0x0fedcba987654321ULL);
            }
            after = before;
            run_abi(&after, img + 0x151d494u);
            assert(after.x[8] == exp_78);
            for (unsigned i = 0; i < 18; i++) if (i != 8) assert(after.x[i] == before.x[i]);
            assert(after.x19 == before.x19);
            assert(after.nzcv == before.nzcv);
            for (unsigned i = 0; i < 32; i++)
                assert(after.q[i][0] == before.q[i][0] && after.q[i][1] == before.q[i][1]);
        }
    }
    printf("OK\\n");
    return 0;
}
''')
        bin_path = Path(self.tmp.name) / 'botw190-mc-probe'
        build = subprocess.run(
            ['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-Wno-unused-function', '-DGAME_BOTW=1', '-DGAME_BOTW190=1',
             '-I' + str(TOTK / 'runtime'), '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(probe_src), '-o', str(bin_path)],
            capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, build.stdout + build.stderr)

        clean_env = {k: v for k, v in os.environ.items() if k != 'TOTK_MOUSE_DIRECT'}
        ok = subprocess.run([str(bin_path), 'ok'], capture_output=True, text=True, env=clean_env)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertEqual(ok.stdout.strip(), 'OK')

        off = subprocess.run([str(bin_path), 'all-zero'], capture_output=True, text=True,
                             env={**clean_env, 'TOTK_MOUSE_DIRECT': '0'})
        self.assertEqual(off.returncode, 0, off.stdout + off.stderr)

        for bad_mode in ('all-zero', 'corrupt', 'truncated'):
            with self.subTest(mode=bad_mode):
                res = subprocess.run([str(bin_path), bad_mode], capture_output=True, text=True, env=clean_env)
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn('requires the 1.9.0 camera instructions', res.stdout)

    def test_gamepad_mouse_routing_and_weak_import_and_l_button(self):
        """Verify shared/runtime/gamepad_mouse.h + gamepad_game.h for both GAME_BOTW2 and GAME_BOTW190:
        1) Standalone WITHOUT game_patches (-Wl,-undefined,dynamic_lookup): weak_import guards fall back cleanly without SIGSEGV.
        2) Linked WITH real game_patches_ns2.c (bw2) and botw_mouse_camera.h TU (botw190), NO dynamic_lookup: strong binding works.
        3) Active routing mode: runtime_botw_mouse_camera_move() consumes deltas, suppresses stick rx/ry, and release() calls reset().
        4) Holding L (bit 6) on GAME_BOTW2 / GAME_BOTW190 does NOT engage TotK ability-wheel pointing mode (stick decays to 0)."""
        if not shutil.which('xcrun'):
            self.skipTest('xcrun required for Objective-C gamepad probe')

        probe_linked = Path(self.tmp.name) / 'gamepad_linked_probe.m'
        probe_linked.write_text('''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "input_prompts.h"

#include "gamepad.m"
#include "dsu/motion_stubs.h"

static uint64_t g_now = 1000000000ULL;
uint64_t runtime_now_ns(void) { return g_now; }
_Noreturn void runtime_fail(const char *msg) { fprintf(stderr, "fail: %s\\n", msg); exit(3); }
void runtime_feedback_attach(GCController *controller) { (void)controller; }
void runtime_feedback_detach(GCController *controller) { (void)controller; }
void runtime_feedback_quiet(void) {}
void runtime_input_mouse(int button, int down) { (void)button; (void)down; }
static uint64_t g_kb_buttons = 0;
uint64_t runtime_keyboard_buttons(void) { return g_kb_buttons; }
int runtime_gyro_enabled(void) { return 0; }
void runtime_motion_mouse(int on) { (void)on; }
int runtime_motion_controller_live(void) { return 0; }
int runtime_motion_read(RuntimeMotionState *out, int max) { (void)out; (void)max; return 0; }
void runtime_motion_tilt(int on) { (void)on; }
void runtime_motion_feed_tilt(const double acc[3], const double gyro[3], uint64_t ns) { (void)acc; (void)gyro; (void)ns; }
void runtime_motion_feed_mouse(const double acc[3], const double gyro[3], uint64_t ns) { (void)acc; (void)gyro; (void)ns; }
void runtime_prompt_note_input(PromptDevice device) { (void)device; }
void runtime_prompt_mouse_mode(int enabled) { (void)enabled; }
void runtime_prompt_controller(const uint16_t *map) { (void)map; }

#ifdef WITH_REAL_PATCHES
void *runtime_symbol(const char *n) { (void)n; return NULL; }
void *runtime_hle_wrap_named(void *fn, const char *n) { (void)n; return fn; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *n, int v) { (void)n; (void)v; }
#endif

#ifdef WITH_ACTIVE_MOCK
static int g_mock_active = 0, g_mock_moves = 0, g_mock_resets = 0;
static double g_mock_dx = 0, g_mock_dy = 0;
int runtime_botw_mouse_camera_active(void) { return g_mock_active; }
int runtime_botw_mouse_camera_move(double dx, double dy, int sens, int inv) {
    (void)sens; (void)inv;
    if (!g_mock_active) return 0;
    g_mock_moves++; g_mock_dx += dx; g_mock_dy += dy;
    return 1;
}
void runtime_botw_mouse_camera_reset(void) { g_mock_resets++; }
#endif

int main(int argc, char **argv) {
    (void)argc;
    char controls[1024];
    snprintf(controls, sizeof controls, "%s/controls.txt", argv[1]);
    setenv("TOTK_CONTROLS", controls, 1);
    mouseTicksByHand = 1;
    runtime_mouse_set(1);

#if defined(GAME_BOTW190) || defined(GAME_BOTW2)
#if defined(WITH_REAL_PATCHES) || defined(WITH_ACTIVE_MOCK)
    assert(&runtime_botw_mouse_camera_active != NULL);
    assert(&runtime_botw_mouse_camera_move != NULL);
    assert(&runtime_botw_mouse_camera_reset != NULL);
    assert(runtime_botw_mouse_camera_active() == 0);
#else
    assert(&runtime_botw_mouse_camera_active == NULL);
    assert(&runtime_botw_mouse_camera_move == NULL);
    assert(&runtime_botw_mouse_camera_reset == NULL);
#endif
#endif

    /* Stick fallback works cleanly when inactive or weak_import is NULL. */
    runtime_mouse_move(15.0, -5.0);
    mouse_tick();
    RuntimeGamepadState st = {0};
    runtime_gamepad_read(&st);
    assert(st.rx != 0 || st.ry != 0);

    /* Holding L (bit 6) on BotW / BotW NS2 must NOT engage TotK ability-wheel pointing mode:
       gamepad_game_mouse_points() must be 0, and stick deflection must decay back to 0 when mouse stops. */
    runtime_mouse_release();
    g_kb_buttons = 1ULL << 6;
#ifdef EXPECT_L_WHEEL
    assert(gamepad_game_mouse_points() == 1);
    mouse_tick(); /* enter pointing mode */
    runtime_mouse_move(10.0, 0.0);
    mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    int32_t held = st.rx;
    assert(held > 0);
    for (int i = 0; i < 20; i++) mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    assert(st.rx == held); /* TotK pointing mode holds deflection without decaying */
#else
    assert(gamepad_game_mouse_points() == 0);
    runtime_mouse_move(10.0, 0.0);
    mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    int32_t peak = st.rx;
    assert(peak > 0);
    mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    assert(st.rx < peak); /* decays immediately (pointing mode would hold peak!) */
    for (int i = 0; i < 250; i++) mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    assert(st.rx == 0 && st.ry == 0);
#endif
    g_kb_buttons = 0;

#ifdef WITH_ACTIVE_MOCK
    /* Active direct-camera routing: deltas go to camera, right stick stays suppressed at 0, release calls reset. */
    int resets_before = g_mock_resets;
    g_mock_active = 1;
    runtime_mouse_move(12.5, -4.0);
    assert(g_mock_moves == 1 && fabs(g_mock_dx - 12.5) < 1e-9 && fabs(g_mock_dy + 4.0) < 1e-9);
    mouse_tick();
    memset(&st, 0, sizeof st);
    runtime_gamepad_read(&st);
    assert(st.rx == 0 && st.ry == 0);
    runtime_mouse_release();
    assert(g_mock_resets == resets_before + 1);
#else
    runtime_mouse_release();
#endif

    printf("OK\\n");
    return 0;
}
''')
        # 1) Standalone (no game_patches) with -Wl,-undefined,dynamic_lookup -> verifies weak_import NULL guards!
        for label, defs in (('bw2-standalone', ['-DGAME_BOTW2=1', '-DGAME_NS2=1']),
                            ('botw190-standalone', ['-DGAME_BOTW190=1', '-DGAME_BOTW=1'])):
            with self.subTest(mode=label):
                bin_path = Path(self.tmp.name) / f'probe-{label}'
                data_dir = Path(self.tmp.name) / f'data-{label}'
                data_dir.mkdir(exist_ok=True)
                build = subprocess.run(
                    ['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                     '-Wno-deprecated-declarations', '-Wno-unused-function', '-DGAME_TOTK_RT=1', *defs,
                     '-I' + str(TOTK / 'runtime'), '-I' + str(TOTK / 'tests'),
                     '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                     '-Wl,-undefined,dynamic_lookup',
                     str(probe_linked),
                     '-framework', 'Foundation', '-framework', 'GameController', '-framework', 'IOKit',
                     '-o', str(bin_path)],
                    capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                run = subprocess.run([str(bin_path), str(data_dir)], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertEqual(run.stdout.strip(), 'OK')

        # 2) Linked WITH real game_patches_ns2.c (NO dynamic_lookup!) -> verifies strong binding + L-wheel exclusion!
        with self.subTest(mode='bw2-with-game-patches'):
            bin_path = Path(self.tmp.name) / 'probe-bw2-linked'
            data_dir = Path(self.tmp.name) / 'data-bw2-linked'
            data_dir.mkdir(exist_ok=True)
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-Wno-unused-function',
                 '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1', '-DWITH_REAL_PATCHES=1',
                 '-I' + str(TOTK / 'runtime'), '-I' + str(TOTK / 'tests'),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 str(probe_linked), str(TOTK / 'runtime/game_patches_ns2.c'),
                 '-framework', 'Foundation', '-framework', 'GameController', '-framework', 'IOKit',
                 '-o', str(bin_path)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(bin_path), str(data_dir)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), 'OK')

        # 3) Active direct-camera routing check for both GAME_BOTW2 and GAME_BOTW190 (NO dynamic_lookup).
        for label, defs in (('bw2-active-routing', ['-DGAME_BOTW2=1', '-DGAME_NS2=1']),
                            ('botw190-active-routing', ['-DGAME_BOTW190=1', '-DGAME_BOTW=1'])):
            with self.subTest(mode=label):
                bin_path = Path(self.tmp.name) / f'probe-{label}'
                data_dir = Path(self.tmp.name) / f'data-{label}'
                data_dir.mkdir(exist_ok=True)
                build = subprocess.run(
                    ['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                     '-Wno-deprecated-declarations', '-Wno-unused-function',
                     '-DGAME_TOTK_RT=1', '-DWITH_ACTIVE_MOCK=1', *defs,
                     '-I' + str(TOTK / 'runtime'), '-I' + str(TOTK / 'tests'),
                     '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                     str(probe_linked),
                     '-framework', 'Foundation', '-framework', 'GameController', '-framework', 'IOKit',
                     '-o', str(bin_path)],
                    capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                run = subprocess.run([str(bin_path), str(data_dir)], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertEqual(run.stdout.strip(), 'OK')


        # 4) TotK control check: holding L on TotK STILL engages ability-wheel pointing mode (contrast with bw2/botw190).
        with self.subTest(mode='totk-l-wheel-control'):
            bin_path = Path(self.tmp.name) / 'probe-totk-lwheel'
            data_dir = Path(self.tmp.name) / 'data-totk-lwheel'
            data_dir.mkdir(exist_ok=True)
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-Wno-unused-function',
                 '-DGAME_TOTK_RT=1', '-DEXPECT_L_WHEEL=1',
                 '-I' + str(TOTK / 'runtime'), '-I' + str(TOTK / 'tests'),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 str(probe_linked),
                 '-framework', 'Foundation', '-framework', 'GameController', '-framework', 'IOKit',
                 '-o', str(bin_path)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(bin_path), str(data_dir)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), 'OK')


if __name__ == '__main__':
    unittest.main()
