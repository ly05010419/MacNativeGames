// Deterministic unit probe for totk_moving_cam.inc and totk_moving_obj.inc:
// - partial calloc failure (1st fails, 2nd fails): zero NULL deref, zero leak, camera-only MV stays intact;
// - 3rd-axis orthogonality check (row 1 vs row 2) in mobj_affine;
// - duplicate-match prevention across identical meshes (falls back to camera-only MV when ambiguous);
// - diagnostic log gating (TOTK_MFX_MOVING_LOG) and zero spam on paused/menu frames at frame 1800;
// - GAME_TOTK2 ModuleSystem/gsys specifics: 10 m grid cell origin vp_c7[7].xyz (reg 4 +112) composition for skinned
//   (reg 2 + reg 4) and rigid (reg 4) draws, smooth 10 m cell boundary crossing, world-space rotation pivot,
//   reg 2 / reg 4 priority over reg 8 / reg 12, multi-instance draw skip, and non-finite/out-of-range origin rejection.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvn_obj.h"
#include "nvn_refl.h"
#include "totk_moving.h"

static int g_fail_at = 0, g_alloc_calls = 0, g_alloc_outstanding = 0;
static void *test_calloc(size_t n, size_t sz) {
    g_alloc_calls++;
    if (g_fail_at > 0 && g_alloc_calls == g_fail_at) return NULL;
    void *p = calloc(n, sz);
    if (p) g_alloc_outstanding++;
    return p;
}
static void test_free(void *p) {
    if (p) { g_alloc_outstanding--; free(p); }
}
#define MOBJ_CALLOC test_calloc
#define MOBJ_FREE test_free

static int g_log_count;
#define MLOG(...) do { g_log_count++; } while (0)

@interface NvShader : NSObject { @public nvn_refl rf; uint8_t mov_origin; } @end
@implementation NvShader @end
@interface NvProg : NSObject { @public NvShader *sh[2]; } @end
@implementation NvProg @end

static struct { p_bind_buf ubo[6][16]; NVNbufferRange vbuf[16]; } S;
static _Atomic uint64_t g_cur_frame = 1;
static int mfx_enabled(void) { return 1; }
static int taa_active(void) { return 0; }
static void pend_materialize(uint64_t addr, uint8_t *dst, size_t n, int flag) {
    (void)flag;
    memcpy(dst, (const void *)(uintptr_t)addr, n);
}

static int g_cam_alt_calls, g_taa_cam_alt_calls, g_obj_calls, g_last_nobj;
static float g_last_mfx_cam_alt[84], g_last_taa_cam_alt[84];
static double g_last_step[MOV_OBJECTS][16], g_last_lo[MOV_OBJECTS][3], g_last_hi[MOV_OBJECTS][3];
static int g_last_cam[MOV_OBJECTS];
static void mfx_note_camera_alt(const float *cam) { memcpy(g_last_mfx_cam_alt, cam, sizeof g_last_mfx_cam_alt); g_cam_alt_calls++; }
static void taa_note_camera_alt(const float *cam) { memcpy(g_last_taa_cam_alt, cam, sizeof g_last_taa_cam_alt); g_taa_cam_alt_calls++; }
static void mfx_note_objects(const double *step, const int *cam, const double *lo, const double *hi, int n) {
    g_obj_calls++; g_last_nobj = n;
    for (int i = 0; i < n && i < MOV_OBJECTS; i++) {
        memcpy(g_last_step[i], step + 16 * i, sizeof g_last_step[i]);
        g_last_cam[i] = cam[i];
        memcpy(g_last_lo[i], lo + 3 * i, sizeof g_last_lo[i]);
        memcpy(g_last_hi[i], hi + 3 * i, sizeof g_last_hi[i]);
    }
}
static void taa_note_objects(const double *step, const int *cam, const double *lo, const double *hi, int n) {
    (void)step; (void)cam; (void)lo; (void)hi; (void)n;
}

#include "totk_moving_cam.inc"
#include "totk_moving_obj.inc"

static int g_failures;
static void check(const char *name, int ok, long long v) {
    printf("%s %s %lld\n", name, ok ? "ok" : "FAIL", v);
    g_failures += !ok;
}

static void make_cam(float c[84], float tx) {
    memset(c, 0, 84 * sizeof *c);
    c[0] = 1; c[3] = -tx; c[5] = 1; c[10] = 1;
    c[12] = 1; c[15] = -tx; c[17] = 1; c[22] = -1; c[23] = -0.2f; c[26] = -1;
    c[47] = tx; c[56] = 0.1f; c[57] = 1000.0f; c[62] = 1.0f; c[70] = (float)(M_PI / 2);
}
static void make_mat(float m[12], float x, float y, float z) {
    memset(m, 0, 12 * sizeof *m);
    m[0] = 1; m[3] = x; m[5] = 1; m[7] = y; m[10] = 1; m[11] = z;
}
static void make_shape_ubo(float u[40], const float m[12], float ox, float oy, float oz) {
    memset(u, 0, 40 * sizeof *u);
    if (m) memcpy(u, m, 12 * sizeof *m);
    u[28] = ox; u[29] = oy; u[30] = oz;   // vp_c7._m0[7].xyz (byte offset 112..124)
}

static void run_gbuf_frame(NvProg *pr, float cam0[84], float cam1[84], float shape[40]) {
    p_draw_idx di = { .prim = 4, .count = 300, .ibuf = 0x1000, .instances = 1 };
    g_mcam_in = 1;
    S.vbuf[0].address = 0x2000;
    S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)cam0, MFX_CAM_SIZE };
    S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)shape, 160 };
    mcam_draw(pr, NULL, &di, 300);
    if (cam1) {
        S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)cam1, MFX_CAM_SIZE };
        mcam_draw(pr, NULL, &di, 600);
    }
    mcam_frame_end();
    atomic_fetch_add(&g_cur_frame, 1);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2) return 2;
        const char *mode = argv[1];

        NvShader *vs = [NvShader new], *fs = [NvShader new];
        vs->rf.nb = 2;
        vs->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT };
        vs->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
        vs->mov_origin = MOV_ORIGIN_REG4_112;
        NvProg *pr = [NvProg new]; pr->sh[0] = vs; pr->sh[1] = fs;

        float cam0[84], cam1[84], mat[12], shape[40];
        make_cam(cam0, 0.0f); make_cam(cam1, 5.0f); make_mat(mat, 1.0f, 0.0f, -10.0f);
        make_shape_ubo(shape, mat, 0.0f, 0.0f, 0.0f);

        if (!strcmp(mode, "alloc_fail_1") || !strcmp(mode, "alloc_fail_2")) {
            g_fail_at = !strcmp(mode, "alloc_fail_1") ? 1 : 2;
            for (int f = 0; f < 3; f++) {
                shape[3] = 1.0f + 0.2f * f;
                run_gbuf_frame(pr, cam0, cam1, shape);
            }
            check("alloc_no_leak", g_alloc_outstanding == 0, g_alloc_outstanding);
            check("alloc_tables_null", g_mobj[0] == NULL && g_mobj[1] == NULL, g_mobj[0] != NULL);
            check("alloc_cam_alt_intact", g_cam_alt_calls == 3, g_cam_alt_calls);
            check("alloc_obj_disabled", g_obj_calls == 0, g_obj_calls);
            return g_failures ? 1 : 0;
        }

        if (!strcmp(mode, "match_and_logs")) {
            // 1. 3rd-axis orthogonality: row0=(1,0,0), row1=(0,1,0), row2=(0,1,0) -> d01=0, d02=0, d12=1 (singular!)
            float bad[12] = { 1, 0, 0, 1,   0, 1, 0, 2,   0, 1, 0, 3 };
            float good[12] = { 1, 0, 0, 1,   0, 1, 0, 2,   0, 0, 1, 3 };
            check("affine_rejects_bad_row12", mobj_affine(bad) == 0, mobj_affine(bad));
            check("affine_accepts_ortho", mobj_affine(good) == 1, mobj_affine(good));

            // 2. Duplicate match prevention (ambiguous): A[0]@0.0 vs B[0]@0.1 and B[1]@0.2 -> both rejected (camera-only MV)
            p_draw_idx di = { .prim = 4, .count = 300, .ibuf = 0x1000, .instances = 1 };
            S.vbuf[0].address = 0x2000;
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)cam0, MFX_CAM_SIZE };
            float sA[40], sB0[40], sB1[40], mA[12], mB0[12], mB1[12];
            make_mat(mA, 0.0f, 0.0f, -10.0f); make_shape_ubo(sA, mA, 0, 0, 0);
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sA, 160 };
            mcam_draw(pr, NULL, &di, 300); mcam_frame_end();

            make_mat(mB0, 0.1f, 0.0f, -10.0f); make_shape_ubo(sB0, mB0, 0, 0, 0);
            make_mat(mB1, 0.2f, 0.0f, -10.0f); make_shape_ubo(sB1, mB1, 0, 0, 0);
            g_mcam_in = 1;
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sB0, 160 }; mcam_draw(pr, NULL, &di, 300);
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sB1, 160 }; mcam_draw(pr, NULL, &di, 300);
            mcam_frame_end();
            check("ambiguous_dup_rejected", g_last_nobj == 0, g_last_nobj);

            // 3. One clear match + one farther duplicate: A[0]@0.0 vs B[0]@0.1 and B[1]@0.5 -> only B[0] matches A[0]
            mcam_frame_end();   // menu frame clears previous table cleanly
            g_mobj_st.matched = 0; g_mobj_st.stepped = 0;
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sA, 160 };
            mcam_draw(pr, NULL, &di, 300); mcam_frame_end();

            make_mat(mB0, 0.1f, 0.0f, -10.0f); make_shape_ubo(sB0, mB0, 0, 0, 0);
            make_mat(mB1, 0.5f, 0.0f, -10.0f); make_shape_ubo(sB1, mB1, 0, 0, 0);
            g_mcam_in = 1;
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sB0, 160 }; mcam_draw(pr, NULL, &di, 300);
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sB1, 160 }; mcam_draw(pr, NULL, &di, 300);
            mcam_frame_end();
            check("unique_match_only_once", g_last_nobj == 1 && g_mobj_st.matched == 1 && g_mobj_st.stepped == 1, (long long)g_mobj_st.matched);

            // 4. Default logs off across 1800 frames + 10 paused frames
            g_mcam_st.frames = 0; g_mobj_st.frames = 0; g_log_count = 0;
            for (int f = 0; f < 1800; f++) {
                shape[3] = 0.2f * (f % 10);
                run_gbuf_frame(pr, cam0, cam1, shape);
            }
            for (int f = 0; f < 10; f++) mcam_frame_end();   // paused/menu frames at frame 1800
            check("default_logs_silent", g_log_count == 0, g_log_count);
            return g_failures ? 1 : 0;
        }

        if (!strcmp(mode, "logs_enabled")) {
            g_mcam_st.frames = 0; g_mobj_st.frames = 0; g_log_count = 0;
            for (int f = 0; f < 1800; f++) {
                shape[3] = 0.2f * (f % 10);
                run_gbuf_frame(pr, cam0, cam1, shape);
            }
            int at_1800 = g_log_count;
            check("diag_logs_emit", at_1800 > 0, at_1800);
            for (int f = 0; f < 10; f++) mcam_frame_end();   // paused/menu frames at frame 1800
            check("pause_at_1800_no_spam", g_log_count == at_1800, g_log_count - at_1800);
            return g_failures ? 1 : 0;
        }

        if (!strcmp(mode, "main_cam_small_first")) {
            // Regression for R1 [P1]: draw sequence A6 -> B300 -> A600.
            // mfx_take_camera() captures A on A6 before mcam_draw() skips nv <= 6;
            // mcam_note_main() keeps A at slot 0 so B is selected as the secondary camera (A/B, never A/A)
            // and objects drawn under B/A keep their true camera indices (1/0).
            float camA[84], camB[84];
            make_cam(camA, 1.0f); make_cam(camB, 7.0f);
            p_draw_idx di6 = { .prim = 4, .count = 6, .ibuf = 0x5000, .instances = 1 };
            p_draw_idx di300 = { .prim = 4, .count = 300, .ibuf = 0x5100, .instances = 1 };
            p_draw_idx di600 = { .prim = 4, .count = 600, .ibuf = 0x5200, .instances = 1 };
            NvShader *vA = [NvShader new], *vB = [NvShader new];
            vA->rf.nb = 2; vA->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT }; vA->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
            vB->rf.nb = 2; vB->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT }; vB->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
            vA->mov_origin = MOV_ORIGIN_NONE; vB->mov_origin = MOV_ORIGIN_NONE;
            NvProg *pA = [NvProg new]; pA->sh[0] = vA; pA->sh[1] = fs;
            NvProg *pB = [NvProg new]; pB->sh[0] = vB; pB->sh[1] = fs;
            float mA0[12], mA1[12], mB0[12], mB1[12];
            make_mat(mA0, 0.0f, 0.0f, -10.0f); make_mat(mA1, 0.3f, 0.0f, -10.0f);
            make_mat(mB0, 0.0f, 0.0f, -12.0f); make_mat(mB1, 0.5f, 0.0f, -12.0f);
            S.vbuf[0].address = 0x6000;

            // Frame 0: A6 -> B300 -> A600
            g_cam_alt_calls = g_taa_cam_alt_calls = 0;
            g_mcam_in = 1;
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camA, MFX_CAM_SIZE };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)mA0, sizeof mA0 };
            mcam_note_main((uint64_t)(uintptr_t)camA, camA);
            mcam_draw(pA, NULL, &di6, 6);
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camB, MFX_CAM_SIZE };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)mB0, sizeof mB0 };
            mcam_draw(pB, NULL, &di300, 300);
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camA, MFX_CAM_SIZE };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)mA0, sizeof mA0 };
            mcam_draw(pA, NULL, &di600, 600);
            mcam_frame_end();
            check("a6_b300_a600_picks_b_f0",
                  g_cam_alt_calls == 1 && g_taa_cam_alt_calls == 1 &&
                  fabsf(g_last_mfx_cam_alt[47] - 7.0f) < 1e-4f &&
                  fabsf(g_last_taa_cam_alt[47] - 7.0f) < 1e-4f,
                  (long long)llround(g_last_mfx_cam_alt[47]));

            // Frame 1: same sequence with moving objects under A (nv=600) and B (nv=300)
            g_cam_alt_calls = g_taa_cam_alt_calls = g_last_nobj = 0;
            g_mcam_in = 1;
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camA, MFX_CAM_SIZE };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)mA1, sizeof mA1 };
            mcam_note_main((uint64_t)(uintptr_t)camA, camA);
            mcam_draw(pA, NULL, &di6, 6);
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camB, MFX_CAM_SIZE };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)mB1, sizeof mB1 };
            mcam_draw(pB, NULL, &di300, 300);
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camA, MFX_CAM_SIZE };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)mA1, sizeof mA1 };
            mcam_draw(pA, NULL, &di600, 600);
            mcam_frame_end();
            int cam_map_ok = g_last_nobj == 2 &&
                             ((g_last_cam[0] == 0 && fabs(g_last_step[0][3] - (-0.3)) < 1e-4 &&
                               g_last_cam[1] == 1 && fabs(g_last_step[1][3] - (-0.5)) < 1e-4) ||
                              (g_last_cam[1] == 0 && fabs(g_last_step[1][3] - (-0.3)) < 1e-4 &&
                               g_last_cam[0] == 1 && fabs(g_last_step[0][3] - (-0.5)) < 1e-4));
            check("a6_b300_a600_obj_cam_mapping", cam_map_ok, g_last_nobj);

            // A6 -> B300 (A never gets a >6-vertex draw): still reports B as secondary camera.
            g_cam_alt_calls = g_taa_cam_alt_calls = 0;
            memset(g_last_mfx_cam_alt, 0, sizeof g_last_mfx_cam_alt);
            memset(g_last_taa_cam_alt, 0, sizeof g_last_taa_cam_alt);
            g_mcam_in = 1;
            mcam_note_main((uint64_t)(uintptr_t)camA, camA);
            mcam_draw(pA, NULL, &di6, 6);
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camB, MFX_CAM_SIZE };
            mcam_draw(pB, NULL, &di300, 300);
            mcam_frame_end();
            check("a6_b300_only_picks_b",
                  g_cam_alt_calls == 1 && g_taa_cam_alt_calls == 1 &&
                  fabsf(g_last_mfx_cam_alt[47] - 7.0f) < 1e-4f,
                  g_cam_alt_calls);

            // A6 -> A300 (single camera): must NOT emit a secondary camera.
            g_cam_alt_calls = g_taa_cam_alt_calls = 0;
            g_mcam_in = 1;
            mcam_note_main((uint64_t)(uintptr_t)camA, camA);
            mcam_draw(pA, NULL, &di6, 6);
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)camA, MFX_CAM_SIZE };
            mcam_draw(pA, NULL, &di300, 300);
            mcam_frame_end();
            check("a6_a300_single_cam_no_alt", g_cam_alt_calls == 0 && g_taa_cam_alt_calls == 0, g_cam_alt_calls);
            return g_failures ? 1 : 0;
        }

#ifdef GAME_BOTW2
        if (!strcmp(mode, "bw2_obj_slots")) {
            // Regression for R1 [P2]: verify BW2 NVN_RB_CBUF scan produces correct displacements
            // across rigid slot 1 (vp_c4) and skinned bone-palette slots 2 and 3 while skipping MFX_CAM_SLOT (0).
            const struct { const char *name; int reg; int axis; float d; uintptr_t ibuf; } cases[] = {
                { "bw2_slot1_rigid_dx",   1, 0,  0.45f, 0x7100 },
                { "bw2_slot2_skinned_dy", 2, 1,  0.60f, 0x7200 },
                { "bw2_slot3_skinned_dz", 3, 2,  0.35f, 0x7300 },
            };
            S.vbuf[0].address = 0x7000;
            for (int c = 0; c < 3; c++) {
                mcam_frame_end();   // clear previous history
                NvShader *svs = [NvShader new];
                svs->rf.nb = 2;
                svs->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT };
                svs->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = cases[c].reg };
                NvProg *spr = [NvProg new]; spr->sh[0] = svs; spr->sh[1] = fs;
                p_draw_idx di = { .prim = 4, .count = 400, .ibuf = cases[c].ibuf, .instances = 1 };

                float c0[84], c1[84];
                make_cam(c0, 0.0f); make_cam(c1, 3.0f);   // moving cam at slot 0 MUST be skipped by mobj_draw
                float m0[12], m1[12];
                make_mat(m0, 1.0f, 2.0f, -10.0f);
                make_mat(m1,
                         1.0f + (cases[c].axis == 0 ? cases[c].d : 0.0f),
                         2.0f + (cases[c].axis == 1 ? cases[c].d : 0.0f),
                         -10.0f + (cases[c].axis == 2 ? cases[c].d : 0.0f));

                g_mcam_in = 1;
                S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)c0, MFX_CAM_SIZE };
                S.ubo[0][cases[c].reg] = (p_bind_buf){ 0, cases[c].reg, (uint64_t)(uintptr_t)m0, sizeof m0 };
                mcam_draw(spr, NULL, &di, 400); mcam_frame_end();

                g_mcam_in = 1;
                S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)c1, MFX_CAM_SIZE };
                S.ubo[0][cases[c].reg] = (p_bind_buf){ 0, cases[c].reg, (uint64_t)(uintptr_t)m1, sizeof m1 };
                mcam_draw(spr, NULL, &di, 400); mcam_frame_end();

                int idx = cases[c].axis == 0 ? 3 : cases[c].axis == 1 ? 7 : 11;
                int other1 = idx == 3 ? 7 : 3;
                int other2 = idx == 11 ? 7 : 11;
                int ok = g_last_nobj == 1 &&
                         fabs(g_last_step[0][idx] - (-(double)cases[c].d)) < 1e-4 &&
                         fabs(g_last_step[0][other1]) < 1e-4 &&
                         fabs(g_last_step[0][other2]) < 1e-4;
                check(cases[c].name, ok, (long long)llround(g_last_step[0][idx] * 1000));
            }
            return g_failures ? 1 : 0;
        }
#endif

#ifdef GAME_TOTK2
        if (!strcmp(mode, "tk2_origin_and_slots")) {
            p_draw_idx di = { .prim = 4, .count = 600, .ibuf = 0x3000, .instances = 1 };
            S.vbuf[0].address = 0x4000;
            S.ubo[0][MFX_CAM_SLOT] = (p_bind_buf){ 0, MFX_CAM_SLOT, (uint64_t)(uintptr_t)cam0, MFX_CAM_SIZE };

            // 1. Skinned draw (reg 2 bone palette + reg 4 shape UBO) crossing a 10 m grid cell boundary:
            //    Frame 0: org=(1000, 50, -200), bone0_t=(9.8, 0, -4.5)  -> world (1009.8, 50, -204.5)
            //    Frame 1: org=(1010, 50, -200), bone0_t=(0.3, 0, -4.5)  -> world (1010.3, 50, -204.5)
            //    Continuous step must be dx = -0.5 m (previous = step * current), world origin box at 1010.3!
            NvShader *svs = [NvShader new];
            svs->rf.nb = 3;
            svs->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 2 };
            svs->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
            svs->rf.b[2] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT };
            svs->mov_origin = MOV_ORIGIN_REG4_112;
            NvProg *spr = [NvProg new]; spr->sh[0] = svs; spr->sh[1] = fs;

            float bones0[24], bones1[24], sh0[40], sh1[40];
            make_mat(bones0, 9.8f, 0.0f, -4.5f); make_shape_ubo(sh0, NULL, 1000.0f, 50.0f, -200.0f);
            make_mat(bones1, 0.3f, 0.0f, -4.5f); make_shape_ubo(sh1, NULL, 1010.0f, 50.0f, -200.0f);

            g_mcam_in = 1;
            S.ubo[0][2] = (p_bind_buf){ 0, 2, (uint64_t)(uintptr_t)bones0, sizeof bones0 };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh0, sizeof sh0 };
            mcam_draw(spr, NULL, &di, 600); mcam_frame_end();

            g_mcam_in = 1;
            S.ubo[0][2] = (p_bind_buf){ 0, 2, (uint64_t)(uintptr_t)bones1, sizeof bones1 };
            S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh1, sizeof sh1 };
            mcam_draw(spr, NULL, &di, 600); mcam_frame_end();

            int cell_ok = g_last_nobj == 1 &&
                          fabs(g_last_step[0][3] - (-0.5)) < 1e-4 &&
                          fabs(g_last_step[0][7]) < 1e-4 &&
                          fabs(g_last_step[0][11]) < 1e-4 &&
                          fabs(g_last_lo[0][0] - 1010.3) < 1e-3 &&
                          fabs(g_last_lo[0][1] - 50.0) < 1e-3 &&
                          fabs(g_last_lo[0][2] - (-204.5)) < 1e-3;
            check("tk2_skinned_cell_boundary", cell_ok, (long long)llround(g_last_step[0][3] * 1000));

            // 2. Rigid rotating draw far from world origin: org=(1000, 0, -200), local_t=(2, 0, 0) -> pivot=(1002, 0, -200).
            //    Rotating 90 deg around Y must fix (1002, 0, -200) under step = M_prev * inv(M_cur).
            mcam_frame_end();   // clear history
            float rot0[12] = { 1, 0, 0, 2,   0, 1, 0, 0,   0, 0, 1, 0 };
            float rot1[12] = { 0, 0, 1, 2,   0, 1, 0, 0,  -1, 0, 0, 0 };
            make_shape_ubo(sh0, rot0, 1000.0f, 0.0f, -200.0f);
            make_shape_ubo(sh1, rot1, 1000.0f, 0.0f, -200.0f);
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh0, sizeof sh0 };
            mcam_draw(pr, NULL, &di, 600); mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh1, sizeof sh1 };
            mcam_draw(pr, NULL, &di, 600); mcam_frame_end();
            const double *st = g_last_step[0];
            double px = st[0] * 1002.0 + st[1] * 0.0 + st[2] * (-200.0) + st[3];
            double py = st[4] * 1002.0 + st[5] * 0.0 + st[6] * (-200.0) + st[7];
            double pz = st[8] * 1002.0 + st[9] * 0.0 + st[10] * (-200.0) + st[11];
            int pivot_ok = g_last_nobj == 1 && fabs(px - 1002.0) < 1e-3 && fabs(py) < 1e-3 && fabs(pz - (-200.0)) < 1e-3;
            check("tk2_rigid_world_rotation_pivot", pivot_ok, (long long)llround(px));

            // 3. Binding order: reg 12 and reg 8 appear BEFORE reg 4 in rf.b[], holding bogus moving affine matrices.
            //    GAME_TOTK2 must prefer reg 4 (step -0.4 m) and ignore reg 8 / reg 12 (step -3.0 m).
            mcam_frame_end();
            NvShader *ovs = [NvShader new];
            ovs->rf.nb = 4;
            ovs->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 12 };
            ovs->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 8 };
            ovs->rf.b[2] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
            ovs->rf.b[3] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT };
            ovs->mov_origin = MOV_ORIGIN_REG4_112;
            NvProg *opr = [NvProg new]; opr->sh[0] = ovs; opr->sh[1] = fs;
            float dec0[12], dec1[12], real0[12], real1[12];
            make_mat(dec0, 0.0f, 0.0f, -10.0f); make_mat(dec1, 3.0f, 0.0f, -10.0f);
            make_mat(real0, 0.0f, 0.0f, -10.0f); make_mat(real1, 0.4f, 0.0f, -10.0f);
            make_shape_ubo(sh0, real0, 0, 0, 0); make_shape_ubo(sh1, real1, 0, 0, 0);
            g_mcam_in = 1;
            S.ubo[0][12] = (p_bind_buf){ 0, 12, (uint64_t)(uintptr_t)dec0, 64 };
            S.ubo[0][8]  = (p_bind_buf){ 0, 8,  (uint64_t)(uintptr_t)dec0, 64 };
            S.ubo[0][4]  = (p_bind_buf){ 0, 4,  (uint64_t)(uintptr_t)sh0, sizeof sh0 };
            mcam_draw(opr, NULL, &di, 600); mcam_frame_end();
            g_mcam_in = 1;
            S.ubo[0][12] = (p_bind_buf){ 0, 12, (uint64_t)(uintptr_t)dec1, 64 };
            S.ubo[0][8]  = (p_bind_buf){ 0, 8,  (uint64_t)(uintptr_t)dec1, 64 };
            S.ubo[0][4]  = (p_bind_buf){ 0, 4,  (uint64_t)(uintptr_t)sh1, sizeof sh1 };
            mcam_draw(opr, NULL, &di, 600); mcam_frame_end();
            check("tk2_prefers_reg4_over_reg8_reg12", g_last_nobj == 1 && fabs(g_last_step[0][3] - (-0.4)) < 1e-4,
                  (long long)llround(g_last_step[0][3] * 1000));

            // 4. Multi-instance draw (instances == 4) must be skipped cleanly.
            mcam_frame_end();
            p_draw_idx di_inst = di; di_inst.instances = 4;
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh0, sizeof sh0 };
            mcam_draw(pr, NULL, &di_inst, 600); mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh1, sizeof sh1 };
            mcam_draw(pr, NULL, &di_inst, 600); mcam_frame_end();
            check("tk2_skips_multi_instance", g_last_nobj == 0, g_last_nobj);

            // 5. Non-finite / out-of-range vp_c7[7].xyz must be rejected cleanly.
            float test_f[12]; make_mat(test_f, 1.0f, 2.0f, 3.0f);
            const float bad_nan[3] = { NAN, 0, 0 }, bad_inf[3] = { 0, INFINITY, 0 }, bad_big[3] = { 2e5f, 0, 0 };
            check("tk2_rejects_bad_origin", !mobj_apply_origin(test_f, bad_nan) && !mobj_apply_origin(test_f, bad_inf) && !mobj_apply_origin(test_f, bad_big), 0);

            // 6. Non-origin VS (MOV_ORIGIN_NONE) with >= 124-byte reg 4 bound: changing offset 112 from 0 -> 1 m MUST NOT shift static object!
            mcam_frame_end();
            NvShader *novs = [NvShader new];
            novs->rf.nb = 2;
            novs->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT };
            novs->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
            novs->mov_origin = MOV_ORIGIN_NONE;
            NvProg *nopr = [NvProg new]; nopr->sh[0] = novs; nopr->sh[1] = fs;
            float static0[40], static1[40];
            make_shape_ubo(static0, real0, 0.0f, 0.0f, 0.0f);
            make_shape_ubo(static1, real0, 1.0f, 0.0f, 0.0f);   // offset 112 changed by 1 m, matrix at offset 0 unchanged
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)static0, sizeof static0 };
            mcam_draw(nopr, NULL, &di, 600); mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)static1, sizeof static1 };
            mcam_draw(nopr, NULL, &di, 600); mcam_frame_end();
            check("tk2_non_origin_vs_ignores_off112", g_last_nobj == 0, g_last_nobj);

            // 7. Non-origin VS (MOV_ORIGIN_NONE) with short reg 4 UBO (size 64 < 124) tracks rigid matrix cleanly.
            mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)real0, 64 };
            mcam_draw(nopr, NULL, &di, 600); mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)real1, 64 };
            mcam_draw(nopr, NULL, &di, 600); mcam_frame_end();
            check("tk2_non_origin_short_reg4_tracks", g_last_nobj == 1 && fabs(g_last_step[0][3] - (-0.4)) < 1e-4,
                  (long long)llround(g_last_step[0][3] * 1000));

            // 8. Origin-shifted VS (MOV_ORIGIN_REG4_112) with short (< 124 B) or unbound reg 4 MUST SKIP (never treat local coords as world coords).
            mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)real0, 64 };
            mcam_draw(pr, NULL, &di, 600); mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)real1, 64 };
            mcam_draw(pr, NULL, &di, 600); mcam_frame_end();
            check("tk2_origin_vs_short_reg4_skipped", g_last_nobj == 0, g_last_nobj);

            // 9. Unknown VS (MOV_ORIGIN_UNKNOWN) MUST SKIP cleanly rather than guessing.
            mcam_frame_end();
            NvShader *unkvs = [NvShader new];
            unkvs->rf.nb = 2;
            unkvs->rf.b[0] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = MFX_CAM_SLOT };
            unkvs->rf.b[1] = (nvn_rbind){ .kind = NVN_RB_CBUF, .reg = 4 };
            unkvs->mov_origin = MOV_ORIGIN_UNKNOWN;
            NvProg *unkpr = [NvProg new]; unkpr->sh[0] = unkvs; unkpr->sh[1] = fs;
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh0, sizeof sh0 };
            mcam_draw(unkpr, NULL, &di, 600); mcam_frame_end();
            g_mcam_in = 1; S.ubo[0][4] = (p_bind_buf){ 0, 4, (uint64_t)(uintptr_t)sh1, sizeof sh1 };
            mcam_draw(unkpr, NULL, &di, 600); mcam_frame_end();
            check("tk2_unknown_vs_skipped", g_last_nobj == 0, g_last_nobj);

            // 10. Direct unit test of mov_classify_origin_msl on real spirv-cross MSL shapes.
            const char *msl_origin = "float a = (*spvDescriptorSet0.vp_c7)._m0[0].x + (*spvDescriptorSet0.vp_c7)._m0[7].x;";
            const char *msl_no_origin = "float a = (*spvDescriptorSet0.vp_c7)._m0[0].x + (*spvDescriptorSet0.vp_c7)._m0[8].y;";
            const char *msl_dyn = "float a = (*spvDescriptorSet0.vp_c7)._m0[int(_i)].x;";
            const char *msl_bad_w = "float a = (*spvDescriptorSet0.vp_c7)._m0[7].w;";
            int cls_ok = mov_classify_origin_msl(NULL, "vp_c7") == MOV_ORIGIN_UNKNOWN &&
                         mov_classify_origin_msl(msl_no_origin, NULL) == MOV_ORIGIN_NONE &&
                         mov_classify_origin_msl(msl_no_origin, "vp_c7") == MOV_ORIGIN_NONE &&
                         mov_classify_origin_msl(msl_origin, "vp_c7") == MOV_ORIGIN_REG4_112 &&
                         mov_classify_origin_msl(msl_dyn, "vp_c7") == MOV_ORIGIN_UNKNOWN &&
                         mov_classify_origin_msl(msl_bad_w, "vp_c7") == MOV_ORIGIN_UNKNOWN;
            check("tk2_msl_origin_classifier", cls_ok, cls_ok);
            return g_failures ? 1 : 0;
        }
#endif

        return 2;
    }
}
