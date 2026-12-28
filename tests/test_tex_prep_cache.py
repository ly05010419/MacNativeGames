"""Exercise the production draw preparation loop with CPU-only registry and encoder doubles."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / "games/totk/third_party/d2r_gfx/gfx/nvn"
SOURCE = (NVN / "nvn_mtl.m").read_text()


def section(start, end):
    a = SOURCE.index(start)
    return SOURCE[a:SOURCE.index(end, a)]


STUBS = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "nvn_texture_plan.h"
#define __unsafe_unretained
#define __bridge
#define TOTK_PROMPT_ICONS_ON 1
#define MNG_UI_PACK 1
#define MDIE(...) exit(73)
"""

STATE = r"""
typedef struct {
    nvn_refl rf;
    uint16_t texture_slots[NVN_REFL_MAXB];
    uint8_t texture_count, texture_plan_ready, texture_prep_unsafe;
} NvShader;
typedef struct { NvShader *sh[2]; tex_prep_cache prep; } NvProg;
typedef struct { int ok, dead_pending, view_pkg; void *view; uint64_t view_ser, view_dirty; } treg_t;
static treg_t g_treg[8];
static int g_ntreg = 8, active = 1, planned = 1, split, mutate, locked, calls, ends, writes, pools;
static int dump, hdr, diag, nan_on, life, g_ui_pack, g_res_check_on, g_use, g_up_via;
enum { USE_REC = 1 };
static int g_tex_prepare_split, g_tex_preparing;
static _Atomic int g_texture_plan_check = 1;
static unsigned g_texture_plan_verified, g_texture_plan_total, g_texture_plan_selected;
static struct { uint64_t serial; } g_pass;
static struct { uint64_t tex[2][128], img[2][32]; } S;
static uint64_t g_arena_epoch, g_sub_serial, g_descriptor_revision, g_csnap_tid, g_csnap_ser, g_dsnap_ser;
static _Atomic uint64_t g_reg_gen, g_ser_gen, g_owned_gen, g_pool_gen, dirty, prompt;
static int capacity = 8;
#define nvn_dirty_now() dirty
#define totk_prompt_revision() prompt
#define bound_tex_pool_n() capacity
#define rp_active() active
#define hdr_shadow_enabled() hdr
#define passdump() dump
#define tex_slots_diagnostics() diag
#define nan_trace_prefix() nan_on
#define totk_life_on() life
static int texture_plan_on(void) { return planned; }
#define treg_stamp(kind) dirty
static void registry_lock(void) { assert(!locked); locked = 1; }
static void registry_unlock(void) { assert(locked); locked = 0; }
static void rp_end(void) { assert(!locked); ends++; active = 0; }
static void *tex_fast(int tid) {
    assert(locked && g_tex_preparing && g_up_via == 1);
    calls++;
    if (split) { split = 0; g_tex_prepare_split = 1; }
    /* Inject the interleaving after the cache lookup, inside CHECK's replay. */
    if (mutate == 2) { g_ser_gen++; g_treg[tid].view = &g_treg[0]; }
    else if (mutate) dirty++;
    mutate = 0;
    g_treg[tid].view_ser = g_ser_gen;
    return g_treg[tid].view;
}
static void prepare_shader_images(NvShader *sh, int stage) {
    if (sh) for (int i = 0; i < sh->rf.nb; ++i)
        if (sh->rf.b[i].kind == NVN_RB_IMG && sh->rf.b[i].rw && S.img[stage][0]) writes++;
}
"""

POOL_STUB = r"""
static void prepare_shader_pools(NvShader *sh) { if (shader_uses_pool(sh)) pools++; }
"""

CASES = r"""
int main(int argc, char **argv) {
    NvShader vs = {0}, fs = {0};
    NvProg p = {.sh = {&vs, &fs}};
    vs.rf.nb = fs.rf.nb = 1;
    vs.rf.b[0].kind = NVN_RB_TBUF;
    fs.rf.b[0].kind = NVN_RB_TEX;
    S.tex[0][0] = 1; S.tex[1][0] = 2;
    for (int i = 1; i < 8; i++) { g_treg[i].ok = 1; g_treg[i].view = &g_treg[i]; }
#define DRAW(expected) do { int before = calls; prepare_draw_textures(&p); \
    assert(calls - before == (expected) && !locked && !g_tex_preparing && !g_up_via); } while (0)
    DRAW(2);
    if (argc > 1) {
        if (!strcmp(argv[1], "race")) {
            mutate = 2; DRAW(2);
            assert(!p.prep.count && !g_tex_prep_hits && !g_tex_prep_verified && g_tex_prep_misses == 2);
            DRAW(2);  /* refill before a dirty fault requests an encoder split */
            mutate = split = 1; DRAW(3);
            assert(ends == 1 && !p.prep.count && !g_tex_prep_hits && !g_tex_prep_verified && g_tex_prep_misses == 4);
            active = 1; DRAW(2); DRAW(2);
            assert(g_tex_prep_hits == 1 && g_tex_prep_verified == 1);
            return 0;
        }
        if (!strcmp(argv[1], "stale") || !strcmp(argv[1], "stable-split")) {
            if (!strcmp(argv[1], "stale")) p.prep.views[1] = NULL;
            else split = 1;
            DRAW(2);
            return 1;
        }
        DRAW(2);
        if (!strcmp(argv[1], "check")) assert(g_tex_prep_verified == 1 && g_tex_prep_hits == 1);
        else assert(!g_tex_prep_hits && !p.prep.count);
        return 0;
    }
    DRAW(0);
    assert(g_tex_prep_hits == 1 && g_tex_prep_misses == 1);
#define CHANGE(field) do { field++; DRAW(2); DRAW(0); } while (0)
    CHANGE(g_pass.serial); CHANGE(g_reg_gen); CHANGE(g_ser_gen); CHANGE(dirty);
    CHANGE(g_owned_gen); CHANGE(g_pool_gen); CHANGE(g_descriptor_revision);
    CHANGE(g_csnap_tid); CHANGE(g_csnap_ser); CHANGE(g_dsnap_ser); CHANGE(prompt);
    CHANGE(g_arena_epoch); CHANGE(g_sub_serial); CHANGE(capacity);
    CHANGE(S.tex[1][0]); CHANGE(S.tex[0][0]);
    S.tex[1][0] |= 1ULL << 24; DRAW(0);
#define BYPASS(flag) do { flag = 1; DRAW(2); DRAW(2); flag = 0; DRAW(2); DRAW(0); } while (0)
    BYPASS(dump); BYPASS(g_res_check_on); BYPASS(g_use); BYPASS(diag); BYPASS(nan_on);
    BYPASS(life); BYPASS(hdr); BYPASS(g_ui_pack); dirty++; BYPASS(g_treg[2].dead_pending);
    active = 0; DRAW(2); active = 1; DRAW(2);
    planned = 0; DRAW(2); planned = 1; DRAW(2);
    g_tex_prepare_split = 1; DRAW(2); DRAW(2);
    dirty++; mutate = 1; DRAW(2); DRAW(2); DRAW(0);
    dirty++; split = 1; DRAW(3); assert(ends == 1 && !p.prep.count);
    active = 1; DRAW(2); DRAW(0);
    S.tex[0][0] = 0; DRAW(1); DRAW(0);
    S.tex[0][0] = 2; g_treg[2].view = NULL; DRAW(2); DRAW(2);
    g_treg[2].view = &g_treg[2]; DRAW(2); DRAW(0);
    NvShader alternate = fs;
    p.sh[1] = &alternate; DRAW(2); DRAW(0);
    NvShader unsafe = fs;
    p.sh[1] = &unsafe;
    unsafe.texture_plan_ready = 0; unsafe.rf.nb = 2;
    unsafe.rf.b[1].kind = NVN_RB_IMG; unsafe.rf.b[1].rw = 1; S.img[1][0] = 4;
    DRAW(3); DRAW(3); assert(writes == 2);
    unsafe.texture_plan_ready = 0; unsafe.rf.b[1].kind = NVN_RB_TEXP;
    DRAW(2); DRAW(2); assert(pools == 2);
    unsafe.texture_plan_ready = 0; unsafe.rf.b[1].kind = NVN_RB_SAMPP;
    DRAW(2); DRAW(2); assert(pools == 4);
    unsafe.texture_plan_ready = 0; unsafe.rf.nb = TEX_PREP_MAX;
    for (int i = 0; i < unsafe.rf.nb; i++) unsafe.rf.b[i].kind = NVN_RB_TEX;
    DRAW(33); DRAW(33);
    unsafe.texture_plan_ready = 0; unsafe.rf.nb--;
    DRAW(32); DRAW(0);
    return 0;
}
"""


class TexturePreparation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.bin = Path(cls.tmp.name) / "prep"
        code = "".join((STUBS, section("enum { TEX_PREP_MAX", "static _Atomic int g_vertex_streams_on"),
                        STATE, section("static int shader_uses_pool(NvShader *sh) {", "/* Caller holds registry lock."),
                        POOL_STUB, section("static tex_prep_key tex_prep_current", "/* TOTK_MFX: the camera"), CASES))
        subprocess.run(["cc", "-xc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all", "-I", str(NVN),
                        "-", "-o", str(cls.bin)], input=code, text=True, check=True)

    def run_case(self, *args, expected=0, **flags):
        env = {k: v for k, v in os.environ.items()
               if k not in ("OOT_WATCH_TEX", "OOT_TEX_SLOW_STATS") and not k.startswith("TOTK_TEX_PREP_CACHE")}
        result = subprocess.run([self.bin, *args], env={**env, **flags}, timeout=15)
        self.assertEqual(result.returncode, expected)

    def test_publication_guard(self):
        for counter in ("g_reg_gen", "g_ser_gen", "g_owned_gen", "g_pool_gen"):
            self.assertIn("_Atomic uint64_t " + counter, SOURCE)
        loop = section("static void prepare_draw_textures(NvProg *pr) {", "/* TOTK_MFX: the camera")
        self.assertLess(loop.index("registry_lock();"), loop.index("tex_prep_current()"))
        self.assertLess(loop.index("tex_prep_matches("), loop.index("registry_unlock();"))

    def test_hits_invalidations_and_split_retry(self):
        self.run_case()

    def test_bypass(self):
        self.run_case("off", TOTK_TEX_PREP_CACHE="0", TOTK_TEX_PREP_CACHE_CHECK="1")
        self.run_case("watch", OOT_WATCH_TEX="42")

    def test_generation_change_during_verification(self):
        self.run_case("race", TOTK_TEX_PREP_CACHE_CHECK="1")

    def test_differential_and_negative_control(self):
        self.run_case("check", TOTK_TEX_PREP_CACHE_CHECK="1")
        self.run_case("stale", TOTK_TEX_PREP_CACHE_CHECK="1", expected=73)
        self.run_case("stable-split", TOTK_TEX_PREP_CACHE_CHECK="1", expected=73)


if __name__ == "__main__":
    unittest.main()
