"""PR-2B: OOT iOS ProMotion 120 Hz, real-time VFR (oot_timestep.h), water & physics substeps.

Verifies:
1. Pure-C oot_ios_frame_env_build matrix across 30/40/60/120/invalid/NULL on 60 Hz and 120 Hz displays.
2. W^X export of input/logic/water/physics_steps veneers alongside PR-2A's 4 veneers with zero overlap,
   exact ARM64 encodings, 1/30 s Havok cap, and zero data-page writes at export time.
3. iOS runtime binding (oot_ios_timestep_bind): binds oot_step_pin, verifies runtime_frame_step_pin writes
   data page +0, rejects tampered branch/stub in input/logic/water/physics_steps when 40/120/OOT_REALTIME=1
   is requested (strict C11 setjmp), and warns cleanly at 30/60 fps when veneers are absent.
4. Settings.bundle oot_pane() TOTK_PHONE_FPS values ['30','40','60','120'] + French localization,
   frontend_ios.m dynamic ProMotion CADisplayLink, start_screen/advanced_view wiring, and #ifdef GAME_OOT isolation.
"""
import importlib.util
import json
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / 'games/oot/ios'
TOOLS = IOS / 'tools'
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define, game_view  # noqa: E402

spec = importlib.util.spec_from_file_location('oot_build_ipa_promotion', TOOLS / 'build_ipa.py')
build_ipa = importlib.util.module_from_spec(spec)
_shared = sys.modules.pop('compile_seed', None)
try:
    spec.loader.exec_module(build_ipa)
finally:
    sys.modules.pop('compile_seed', None)
    if _shared is not None:
        sys.modules['compile_seed'] = _shared


FRAME_ENV_HARNESS = r'''
#include "settings_map.h"
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FRAME FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    static const struct {
        const char *pick;
        int screen_max_hz;
        int link_hz, phone_fps, fps_lock;
        const char *env_phone_fps;
        int effective_fps;
    } cases[] = {
        /* 60 Hz display: 40 and 120 safely clamp to 60 */
        {"30",  60,  60,  30, 0,  "30", 30},
        {"40",  60,  60,  60, 0,  NULL, 60},
        {"60",  60,  60,  60, 0,  NULL, 60},
        {"120", 60,  60,  60, 0,  NULL, 60},
        /* < 120 Hz display (e.g. 90 Hz / 0 fallback): 40 and 120 clamp to 60 */
        {"40",  90,  60,  60, 0,  NULL, 60},
        {"120", 90,  60,  60, 0,  NULL, 60},
        {"120", 0,   60,  60, 0,  NULL, 60},
        /* 120 Hz ProMotion display */
        {"30",  120, 60,  30, 0,  "30", 30},
        {"40",  120, 120, 60, 40, NULL, 40},
        {"60",  120, 60,  60, 0,  NULL, 60},
        {"120", 120, 120, 60, 0,  NULL, 120},
        /* Higher refresh rate (>= 120) behaves as ProMotion 120 */
        {"40",  144, 120, 60, 40, NULL, 40},
        {"120", 144, 120, 60, 0,  NULL, 120},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        oot_ios_frame_env e;
        memset(&e, 0xaa, sizeof e);
        CHECK(oot_ios_frame_env_build(cases[i].pick, cases[i].screen_max_hz, &e) == 1);
        CHECK(e.link_hz == cases[i].link_hz);
        CHECK(e.phone_fps == cases[i].phone_fps);
        CHECK(e.fps_lock == cases[i].fps_lock);
        if (cases[i].env_phone_fps) CHECK(e.env_phone_fps && !strcmp(e.env_phone_fps, cases[i].env_phone_fps));
        else CHECK(e.env_phone_fps == NULL);
        CHECK(e.effective_fps == cases[i].effective_fps);
    }
    static const char *bad[] = {"", "0", "24", "45", "90", "240", "60fps", "abc", "-30"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        oot_ios_frame_env e;
        CHECK(oot_ios_frame_env_build(bad[i], 60, &e) == 0);
        CHECK(oot_ios_frame_env_build(bad[i], 120, &e) == 0);
    }
    oot_ios_frame_env e;
    CHECK(oot_ios_frame_env_build(NULL, 120, &e) == 0);
    CHECK(oot_ios_frame_env_build("60", 120, NULL) == 0);
    puts("frame env ok");
    return 0;
}
'''


VFR_EXPORT_HARNESS = r'''
#include "game_patches.h"
#include "physics_steps.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "VFR EXPORT FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

void *g_vr_headlook;
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "unexpected runtime_fail: %s\n", message); exit(2); }
int runtime_handheld_mode(void) { return 1; }
void dm_gfx_set_flag(const char *name, int value) { (void)name; (void)value; }
void runtime_operation_mode_report(int docked) { (void)docked; }
int runtime_operation_mode_docked(void) { return 0; }
int runtime_oot_touchpad_active(void) { return 0; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t enc_b(uint64_t from, uint64_t to) {
    int64_t d = ((int64_t)to - (int64_t)from) / 4;
    return 0x14000000u | ((uint32_t)d & 0x03ffffffu);
}

int main(int argc, char **argv) {
    const uint64_t text_end = 0x3c461d0, ro_off = 0x3c47000, file_size = 0x4ea0000, page = 0x4ea0000, map_size = page + 0x4000;
    uint8_t *base = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED);

    /* Populate PR-2A sites */
    uint32_t w;
    w = 0x360041e8u; memcpy(base + 0x805bd0, &w, 4);
    w = 0x52a7f009u; memcpy(base + 0x806420, &w, 4);
    w = 0xbd414260u; memcpy(base + 0x4c5334, &w, 4);
    w = 0xd3609c08u; memcpy(base + 0x31d3ee4, &w, 4);
    w = 0x290227e8u; memcpy(base + 0x6505fc, &w, 4);

    /* Populate PR-2B update 131072 timestep, water, and physics-step contexts */
    static const uint32_t input_ctx[] = {
        0xbd42ca60u,0x52a84e08u,0x910be260u,0x1e270101u,0xf0008f88u,
        0x913f2108u,0x5e21d800u,0x1e201820u,0xbd000100u
    };
    static const uint32_t logic_ctx[] = {
        0xbd42caa0u,0xf9400114u,0x39493ea8u,0xb94d3a69u,0x5e21d800u,
        0x7200011fu,0x52a84e08u,0x1e270101u,0x9134e268u,0xb82a1108u,
        0x1e220c21u,0x1e201828u
    };
    static const uint32_t water_ctx[] = {
        0xb9404e68u,0x1e380009u,0xf00261dbu,0xd0026238u,0xf946b37bu,
        0xf9455718u,0x1b097d08u,0xb90037e8u,0x7100051fu,0x5400f94bu
    };
    static const uint32_t phys_ctx[] = {
        0x1f010800u,0x1e380001u,0xb902c801u,0xf9404508u,0xd63f0100u
    };
    memcpy(base + 0x3b4eadc, input_ctx, sizeof input_ctx);
    memcpy(base + 0x6e6c98, logic_ctx, sizeof logic_ctx);
    memcpy(base + 0x475f4, water_ctx, sizeof water_ctx);
    memcpy(base + 0x38aebf4 - 4, phys_ctx, sizeof phys_ctx);
    memcpy(base + 0x38afd20 - 4, phys_ctx, sizeof phys_ctx);

    Module m = {0};
    m.name = "main"; m.base = base; m.size = map_size; m.file_size = file_size;
    m.text_end = text_end; m.ro_off = ro_off; m.patch_off = file_size;

    setenv("TOTK_EXPORT_IOS", "1", 1);
    setenv("TOTK_EXCL_ACQUIRE", "0", 1);
    /* Ensure macOS diagnostic env vars never perturb the deterministic iOS export */
    setenv("OOT_REALTIME", "0", 1);
    setenv("OOT_REALTIME_MAX_MS", "500", 1);
    setenv("OOT_PHYSICS_STEPS", "0", 1);
    runtime_game_patches(&m);

    const uint64_t pad = (text_end + 15) & ~15ULL;

    /* Exact non-overlapping text-padding layout:
       +0..+104   input (26 words)
       +104..+248 logic (36 words)
       +248..+256 zero gap
       +256..+268 fixed_res (3 words)
       +268..+272 zero gap
       +272..+296 aspect (6 words)
       +296..+344 scale_live (12 words)
       +344..+372 output_size (7 words)
       +372..+384 zero gap
       +384..+416 water (8 words)
       +416..+432 physics_steps (4 words)
       +432..+512 zero gap (before VR hooks at +512) */
    for (uint64_t k = 248; k < 256; k++) CHECK(base[pad + k] == 0);
    for (uint64_t k = 268; k < 272; k++) CHECK(base[pad + k] == 0);
    for (uint64_t k = 372; k < 384; k++) CHECK(base[pad + k] == 0);
    for (uint64_t k = 432; k < 512; k++) CHECK(base[pad + k] == 0);

    /* Branch instructions at every site */
    CHECK(rd32(base + 0x3b4eaf8) == enc_b(0x3b4eaf8, pad));
    CHECK(rd32(base + 0x6e6cc4)  == enc_b(0x6e6cc4, pad + 104));
    CHECK(rd32(base + 0x4760c)   == enc_b(0x4760c, pad + 384));
    CHECK(rd32(base + 0x38aebf4) == (enc_b(0x38aebf4, pad + 416) | PHYSICS_STEPS_BL));
    CHECK(rd32(base + 0x38afd20) == (enc_b(0x38afd20, pad + 416) | PHYSICS_STEPS_BL));

    /* Return branches & exact Havok 1/30 s cap (0x3d088889) */
    float cap = 1.0f / 30.0f;
    uint32_t cap_bits;
    memcpy(&cap_bits, &cap, 4);
    CHECK(rd32(base + pad + 21 * 4) == enc_b(pad + 21 * 4, 0x3b4eaf8 + 4));
    CHECK(rd32(base + pad + 23 * 4) == cap_bits);
    CHECK(rd32(base + pad + 104 + 30 * 4) == enc_b(pad + 104 + 30 * 4, 0x6e6cc4 + 4));
    CHECK(rd32(base + pad + 104 + 32 * 4) == cap_bits);
    CHECK(rd32(base + pad + 384 + 7 * 4) == enc_b(pad + 384 + 7 * 4, 0x47610));
    CHECK(memcmp(base + pad + 416, physics_steps_code, sizeof physics_steps_code) == 0);

    /* W^X invariant: export-ios NEVER writes the data page */
    for (unsigned k = 0; k < 128; k++) CHECK(base[page + k] == 0);

    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        CHECK(f != NULL);
        uint32_t sites[10] = {
            rd32(base + 0x805bd0), rd32(base + 0x806420),
            rd32(base + 0x4c5334), rd32(base + 0x31d3ee4), rd32(base + 0x6505fc),
            rd32(base + 0x3b4eaf8), rd32(base + 0x6e6cc4), rd32(base + 0x4760c),
            rd32(base + 0x38aebf4), rd32(base + 0x38afd20),
        };
        CHECK(fwrite(sites, sizeof sites, 1, f) == 1);
        CHECK(fwrite(base + pad, 512, 1, f) == 1);
        fclose(f);
    }
    munmap(base, map_size);
    puts("vfr export ok");
    return 0;
}
'''


VFR_IOS_BIND_HARNESS = r'''
#include "game_patches.h"
#include "runtime.h"
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "VFR IOS BIND FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static jmp_buf fail_jmp;
static int expect_fail;
static char last_fail[256];
_Noreturn void runtime_fail(const char *message) {
    snprintf(last_fail, sizeof last_fail, "%s", message ? message : "");
    if (expect_fail) longjmp(fail_jmp, 1);
    fprintf(stderr, "unexpected runtime_fail: %s\n", last_fail);
    exit(2);
}

void dm_gfx_set_flag(const char *name, int value) { (void)name; (void)value; }

static uint32_t g_sites[10];
static uint8_t g_pad[512];

static void load_blob(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(g_sites, sizeof g_sites, 1, f) != 1 || fread(g_pad, sizeof g_pad, 1, f) != 1) {
        fprintf(stderr, "failed to load blob %s\n", path);
        exit(3);
    }
    fclose(f);
}

static void restore(uint8_t *base, uint64_t pad, uint64_t page) {
    static const uint64_t offs[10] = {
        0x805bd0, 0x806420, 0x4c5334, 0x31d3ee4, 0x6505fc,
        0x3b4eaf8, 0x6e6cc4, 0x4760c, 0x38aebf4, 0x38afd20
    };
    for (unsigned i = 0; i < 10; i++) memcpy(base + offs[i], &g_sites[i], 4);
    memcpy(base + pad, g_pad, sizeof g_pad);
    memset(base + page, 0, 128);
}

static float rd_f32(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static uint32_t rd_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static void restore_clean_unpatched(uint8_t *base, uint64_t pad, uint64_t page) {
    restore(base, pad, page);
    uint32_t orig_in = 0x1e201820u, orig_log = 0x1e201828u, orig_wat = 0x1b097d08u, orig_phys = 0x1e380001u;
    memcpy(base + 0x3b4eaf8, &orig_in, 4);
    memcpy(base + 0x6e6cc4, &orig_log, 4);
    memcpy(base + 0x4760c, &orig_wat, 4);
    memcpy(base + 0x38aebf4, &orig_phys, 4);
    memcpy(base + 0x38afd20, &orig_phys, 4);
    memset(base + pad, 0, 248);
    memset(base + pad + 384, 0, 48);
}

static int expect_patch_fail(Module *m, const char *needle) {
    expect_fail = 1;
    int caught = 0;
    if (setjmp(fail_jmp) == 0) {
        runtime_game_patches(m);
    } else {
        caught = 1;
    }
    expect_fail = 0;
    return caught && strstr(last_fail, needle) != NULL;
}

int main(int argc, char **argv) {
    CHECK(argc > 1);
    load_blob(argv[1]);

    const uint64_t text_end = 0x3c461d0, ro_off = 0x3c47000, file_size = 0x4ea0000, page = 0x4ea0000, map_size = page + 0x4000;
    const uint64_t pad = (text_end + 15) & ~15ULL;
    uint8_t *base = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED);

    Module m = {0};
    m.name = "main"; m.base = base; m.size = map_size; m.file_size = file_size;
    m.text_end = text_end; m.ro_off = ro_off; m.patch_off = file_size;

    setenv("OOT_FIXED_RES", "0.75", 1);
    setenv("OOT_ASPECT", "0", 1);
    unsetenv("OOT_OUTPUT_SIZE");
    unsetenv("TOTK_PHONE_FPS");
    unsetenv("OOT_IOS_LINK_HZ");
    unsetenv("OOT_REALTIME");

    /* 1. Happy path: all exported veneers present -> binds oot_step_pin and runtime_frame_step_pin writes page+0 */
    restore(base, pad, page);
    runtime_game_patches(&m);
    CHECK(rd_u32(base + page) == 0u);
    runtime_frame_step_pin(16.666);
    CHECK(fabsf(rd_f32(base + page) - 0.016666f) < 1e-6f);
    uint32_t pinned_bits = rd_u32(base + page);
    CHECK(pinned_bits != 0u);
    /* Invalid negative and non-finite pins are ignored without modifying the pin cell */
    runtime_frame_step_pin(-1.0);
    CHECK(rd_u32(base + page) == pinned_bits);
    runtime_frame_step_pin((double)NAN);
    CHECK(rd_u32(base + page) == pinned_bits);
    runtime_frame_step_pin((double)INFINITY);
    CHECK(rd_u32(base + page) == pinned_bits);
    runtime_frame_step_pin((double)-INFINITY);
    CHECK(rd_u32(base + page) == pinned_bits);
    /* -0.0 normalizes strictly to 0x00000000 (not 0x80000000) so cbnz w16 restores live ticks */
    runtime_frame_step_pin(-0.0);
    CHECK(rd_u32(base + page) == 0u);
    runtime_frame_step_pin(16.666);
    CHECK(rd_u32(base + page) == pinned_bits);
    runtime_frame_step_pin(0.0);
    CHECK(rd_u32(base + page) == 0u);

    /* 2. Non-zero byte anywhere in data page +0..+39 fails cleanly */
    restore(base, pad, page);
    base[page + 39] = 1;
    CHECK(expect_patch_fail(&m, "data page already in use"));

    /* 3. Tampered branch or stub in input, logic, water, or physics_steps fails fast at BOTH 30/60 and 40/120 */
    static const struct { const char *var, *val; } triggers[] = {
        {"TOTK_PHONE_FPS", "120"},
        {"TOTK_PHONE_FPS", "40"},
        {"OOT_IOS_LINK_HZ", "120"},
        {"OOT_REALTIME", "1"},
        {"TOTK_PHONE_FPS", "60"},
        {"TOTK_PHONE_FPS", "30"},
    };
    const uint64_t tamper_offs[] = {
        0x3b4eaf8, pad + 16,           /* input branch, input stub */
        0x6e6cc4,  pad + 104 + 24,     /* logic branch, logic stub */
        0x4760c,   pad + 384 + 12,     /* water branch, water stub */
        0x38aebf4, 0x38afd20, pad + 416 + 4, /* physics_steps site 0, site 1, stub */
    };
    for (unsigned t = 0; t < sizeof triggers / sizeof *triggers; t++) {
        unsetenv("TOTK_PHONE_FPS");
        unsetenv("OOT_IOS_LINK_HZ");
        unsetenv("OOT_REALTIME");
        setenv(triggers[t].var, triggers[t].val, 1);
        for (unsigned k = 0; k < sizeof tamper_offs / sizeof *tamper_offs; k++) {
            restore(base, pad, page);
            base[tamper_offs[k]] ^= 0x01u;
            CHECK(expect_patch_fail(&m, "incomplete or tampered"));
        }
    }

    /* Partial export: unpatched branches with stray non-zero stub byte ALSO fails fast at 60 fps */
    unsetenv("OOT_REALTIME");
    setenv("TOTK_PHONE_FPS", "60", 1);
    setenv("OOT_IOS_LINK_HZ", "60", 1);
    restore_clean_unpatched(base, pad, page);
    base[pad + 416] = 0x01u;
    CHECK(expect_patch_fail(&m, "incomplete or tampered"));

    /* 4. Clean unpatched pre-PR-2B binary: falls back cleanly at 60/30 fps and unbinds oot_step_pin */
    restore_clean_unpatched(base, pad, page);
    runtime_game_patches(&m);
    runtime_frame_step_pin(8.333);
    CHECK(rd_u32(base + page) == 0u);   /* unbound: no write to data page +0 */

    setenv("TOTK_PHONE_FPS", "30", 1);
    restore_clean_unpatched(base, pad, page);
    runtime_game_patches(&m);
    runtime_frame_step_pin(8.333);
    CHECK(rd_u32(base + page) == 0u);

    /* 5. Clean unpatched pre-PR-2B binary fails fast when 40/120/OOT_REALTIME=1 is requested */
    for (unsigned t = 0; t < 4; t++) {
        unsetenv("TOTK_PHONE_FPS");
        unsetenv("OOT_IOS_LINK_HZ");
        unsetenv("OOT_REALTIME");
        setenv(triggers[t].var, triggers[t].val, 1);
        restore_clean_unpatched(base, pad, page);
        CHECK(expect_patch_fail(&m, "no real-time VFR / physics-step veneers"));
    }

    munmap(base, map_size);
    puts("vfr ios bind ok");
    return 0;
}
'''


class OOTPromotionAndVFR(unittest.TestCase):
    def test_frame_env_build_matrix(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp) / 'frame_env.c', Path(tmp) / 'frame_env'
            src.write_text(FRAME_ENV_HARNESS)
            build = subprocess.run(
                [compiler, *game_define('oot'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-I', str(IOS / 'Sources'), str(src), str(IOS / 'Sources/settings_map.c'), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('frame env ok', run.stdout)

    def test_vfr_wx_export_and_ios_bind(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        oot_rt = ROOT / 'games/oot/runtime'
        nvn_inc = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            # 1. macOS TOTK_EXPORT_IOS exports input, logic, water, physics_steps + PR-2A veneers with zero overlap
            exp_src, exp_exe = tmp_path / 'vfr_export.c', tmp_path / 'vfr_export'
            exp_src.write_text(VFR_EXPORT_HARNESS)
            build_exp = subprocess.run(
                [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra',
                 '-DGAME_OOT=1', '-DGAME_NS2=1',
                 '-I', str(oot_rt), '-I', str(nvn_inc), '-I', str(nvn_inc / 'include'),
                 str(exp_src), str(oot_rt / 'game_patches_ns2.c'), '-lm',
                 '-Wl,-undefined,dynamic_lookup', '-o', str(exp_exe)],
                capture_output=True, text=True)
            self.assertEqual(build_exp.returncode, 0, build_exp.stdout + build_exp.stderr)
            blob = tmp_path / 'vfr_veneers.bin'
            run_exp = subprocess.run([str(exp_exe), str(blob)], capture_output=True, text=True)
            self.assertEqual(run_exp.returncode, 0, run_exp.stdout + run_exp.stderr)
            self.assertIn('vfr export ok', run_exp.stdout)

            # 2. iOS TARGET_OS_IPHONE=1 verifies exact veneers, binds oot_step_pin, rejects tampering
            ios_inc = tmp_path / 'ios_inc'
            ios_inc.mkdir()
            (ios_inc / 'TargetConditionals.h').write_text(
                '#pragma once\n#undef TARGET_OS_IPHONE\n#define TARGET_OS_IPHONE 1\n'
                '#undef TARGET_OS_OSX\n#define TARGET_OS_OSX 0\n')
            bind_src, bind_exe = tmp_path / 'vfr_ios_bind.c', tmp_path / 'vfr_ios_bind'
            bind_src.write_text(VFR_IOS_BIND_HARNESS)
            build_bind = subprocess.run(
                [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_OOT=1', '-DGAME_NS2=1',
                 '-I', str(ios_inc), '-I', str(oot_rt), '-I', str(nvn_inc), '-I', str(nvn_inc / 'include'),
                 str(bind_src), str(oot_rt / 'game_patches_ns2.c'), '-lm', '-o', str(bind_exe)],
                capture_output=True, text=True)
            self.assertEqual(build_bind.returncode, 0, build_bind.stdout + build_bind.stderr)
            run_bind = subprocess.run([str(bind_exe), str(blob)], capture_output=True, text=True)
            self.assertEqual(run_bind.returncode, 0, run_bind.stdout + run_bind.stderr)
            self.assertIn('vfr ios bind ok', run_bind.stdout)
            self.assertIn('[oot] native VFR uses framework elapsed ticks (iOS); input, logic, water and physics substeps',
                          run_bind.stderr)
            self.assertIn('[oot] embedded OOT code has no real-time VFR veneers (rebuild export-ios)',
                          run_bind.stderr)

    def test_oot_pane_fps_values_and_localization(self):
        import settings_strings
        root = plistlib.loads((IOS / 'Settings.bundle/Root.plist').read_bytes())
        pane = build_ipa.oot_pane(root)
        rows = {s['Key']: s for s in pane['PreferenceSpecifiers'] if 'Key' in s}
        fps = rows['TOTK_PHONE_FPS']
        self.assertEqual(fps['Values'], ['30', '40', '60', '120'])
        self.assertEqual(fps['DefaultValue'], '60')
        self.assertEqual(len(fps['Titles']), 4)
        self.assertIn('40 fps（ProMotion）', fps['Titles'][1])
        self.assertIn('120 fps（ProMotion）', fps['Titles'][3])
        fr = json.loads((TOOLS / 'settings_fr.json').read_text())
        tables = settings_strings.tables(pane, fr)
        for text in settings_strings.texts(pane):
            if not settings_strings.CJK.search(text) or (settings_strings.split(text) is None and text in ('繁體中文', '简体中文', '日本語')):
                continue
            self.assertIn(text, tables['en'])
            en = tables['en'][text]
            self.assertIn(en, fr, f'missing French translation for {en!r}')
            self.assertNotRegex(tables['fr'][text], settings_strings.CJK)

    def test_frontend_ios_promotion_link_rate_and_shared_isolation(self):
        frontend = (ROOT / 'games/oot/runtime/frontend_ios.m').read_text()
        self.assertNotIn('#define TOTK_IOS_LINK_HZ 60', frontend)
        self.assertIn('static _Atomic int g_ios_link_hz = 60;', frontend)
        self.assertIn('int runtime_ios_screen_max_hz(void)', frontend)
        self.assertIn('void runtime_ios_set_link_hz(int hz)', frontend)
        self.assertIn('return atomic_load(&g_ios_link_hz);', frontend)
        self.assertIn('CAFrameRateRangeMake(effective, effective, effective)', frontend)
        self.assertIn('CAFrameRateRangeMake(linkHz,linkHz,linkHz)', frontend)

        sources = ROOT / 'games/totk/ios/Sources'
        oot_only_tokens = (
            'oot_ios_frame_env_build',
            'ootFpsFromEnvironment',
            'oot_ios_env_fps',
            'oot_ios_env_resolution',
            'oot_ios_env_operation_mode',
            'runtime_ios_set_link_hz',
            'runtime_ios_screen_max_hz',
            '_ootFpsValues',
            'ootFpsChanged',
            'syncOotFpsSegment',
            '_ootFps',
            'oot_touch_active_fps',
        )
        for game in ('totk', 'botw', 'dkb', 'pkp'):
            for name in ('main.m', 'start_screen.m', 'advanced_view.m', 'settings_map.c', 'touch_pad.m'):
                view = game_view(game, sources / name)
                for token in oot_only_tokens:
                    self.assertNotIn(token, view, f'{game}/{name} must not pull in OOT-only token {token}')

        oot_main = game_view('oot', sources / 'main.m')
        for token in ('ootFpsFromEnvironment', 'oot_ios_env_fps', 'oot_ios_env_resolution',
                      'oot_ios_env_operation_mode', 'oot_ios_frame_env_build', 'runtime_ios_set_link_hz',
                      'nvn_fps_lock_set', 'OOT_IOS_LINK_HZ'):
            self.assertIn(token, oot_main)
        oot_start = game_view('oot', sources / 'start_screen.m')
        for token in ('_ootFpsValues', '@"40 fps"', '@"120 fps"', 'ootFpsChanged', 'syncOotFpsSegment',
                      'apportionsSegmentWidthsByContent = YES', 'oot_ios_env_fps()', 'oot_ios_env_resolution()',
                      'oot_ios_env_operation_mode()', 'getenv("OOT_ASPECT")', '（环境变量）', ' (env)'):
            self.assertIn(token, oot_start)
        oot_adv = game_view('oot', sources / 'advanced_view.m')
        for token in ('_ootFps', '_ootFpsValues', 'ootFpsChanged', '40 fps', '120 fps'):
            self.assertIn(token, oot_adv)

        # Atomic publication of oot_step_pin_addr with release/acquire ordering
        ts = (ROOT / 'games/oot/runtime/oot_timestep.h').read_text()
        self.assertIn('static _Atomic uintptr_t oot_step_pin_addr;', ts)
        self.assertIn('memory_order_release', ts)
        self.assertIn('memory_order_acquire', ts)
        self.assertNotIn('static _Atomic uint32_t *oot_step_pin;', ts)

    def test_touch_pad_oot_active_fps_and_preserves_saved_defaults(self):
        sources = ROOT / 'games/totk/ios/Sources'
        oot_pad = game_view('oot', sources / 'touch_pad.m')
        self.assertIn('oot_touch_active_fps(void)', oot_pad)
        self.assertIn('nvn_fps_lock() == 40', oot_pad)
        self.assertIn('front_display_link_hz() >= 120', oot_pad)
        self.assertIn('[NSString stringWithFormat:@"%d", oot_touch_active_fps()]', oot_pad)
        switch_body = oot_pad[oot_pad.index('- (void)switchFrameRate {'):]
        switch_body = switch_body[:switch_body.index('\n}\n')]
        self.assertNotIn('TOTK_PHONE_FPS', switch_body,
                         'OOT in-game frame button must toggle session only without overwriting 40/120 defaults')
        # Non-OOT NS2 games (DKB, Pokopia) keep saving TOTK_PHONE_FPS in switchFrameRate; TOTK/BotW keep session-only
        for game in ('dkb', 'pkp'):
            pad = game_view(game, sources / 'touch_pad.m')
            body = pad[pad.index('- (void)switchFrameRate {'):]
            body = body[:body.index('\n}\n')]
            self.assertIn('forKey:@"TOTK_PHONE_FPS"', body, f'{game} must keep saving TOTK_PHONE_FPS')
            self.assertNotIn('nvn_fps_lock', pad)
            self.assertNotIn('front_display_link_hz', pad)
        for game in ('totk', 'botw'):
            pad = game_view(game, sources / 'touch_pad.m')
            body = pad[pad.index('- (void)switchFrameRate {'):]
            body = body[:body.index('\n}\n')]
            self.assertIn('#ifdef GAME_NS2', body)
            self.assertNotIn('GAME_OOT', pad)
            self.assertNotIn('nvn_fps_lock', pad)
            self.assertNotIn('front_display_link_hz', pad)
        # Verify exact C logic of oot_touch_active_fps across all pacing states
        compiler = shutil.which('cc')
        if compiler:
            touch_src = (sources / 'touch_pad.m').read_text()
            fn_start = touch_src.index('static int oot_touch_active_fps(void)')
            fn_body = touch_src[fn_start:touch_src.index('\n}\n', fn_start) + 3]
            harness = (
                '#include <stdio.h>\n'
                'static int g_phone, g_lock, g_link;\n'
                'static int runtime_phone_fps(void) { return g_phone; }\n'
                'static int nvn_fps_lock(void) { return g_lock; }\n'
                'static int front_display_link_hz(void) { return g_link; }\n'
                + fn_body +
                'int main(void) {\n'
                '  static const struct { int p, l, hz, want; } c[] = {\n'
                '    {30, 0, 60, 30}, {30, 40, 120, 30}, {30, 0, 120, 30},\n'
                '    {60, 40, 120, 40}, {60, 0, 60, 60}, {60, 0, 120, 120},\n'
                '  };\n'
                '  for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {\n'
                '    g_phone = c[i].p; g_lock = c[i].l; g_link = c[i].hz;\n'
                '    if (oot_touch_active_fps() != c[i].want) return (int)i + 1;\n'
                '  }\n'
                '  puts("touch active fps ok");\n'
                '  return 0;\n'
                '}\n'
            )
            with tempfile.TemporaryDirectory() as tmp:
                s, e = Path(tmp) / 't.c', Path(tmp) / 't'
                s.write_text(harness)
                b = subprocess.run([compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', str(s), '-o', str(e)],
                                   capture_output=True, text=True)
                self.assertEqual(b.returncode, 0, b.stdout + b.stderr)
                r = subprocess.run([str(e)], capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn('touch active fps ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
