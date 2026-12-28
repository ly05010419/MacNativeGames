/* Tears of the Kingdom NS2, Mac (ported from PR #2650 by @Enokine): objects that move on their own, for the motion
   kernels (totk_moving.h; TOTK_MFX_OBJ=0 turns it off). Motion made from the cameras alone puts Link walking, enemies,
   horses and Zonai devices where the land behind them was, so they smear.
   Per frame: each single-instance G-buffer draw's identity (shaders, vertex buffer, index range, instances) and its
   world-space 3x4 affine matrix (rows, translation in words 3, 7, 11).
   In TOTK NS2 (ModuleSystem / gsys):
   - skinned meshes bind a 48-byte-stride 3x4 bone palette at vertex UBO reg 2 (vp_c5, bone 0 at offset 0);
   - rigid meshes bind their 3x4 model matrix at vertex UBO reg 4 (vp_c7[0..2], offset 0);
   - origin-shifted shaders (983/983 audited G-buffer VS reading vp_c7[7]: 95.3% of skinned VS, 63.1% of rigid VS) add
     the 10 m grid cell origin at vertex UBO reg 4 offset 112 (vp_c7._m0[7].xyz) to convert cell-local translations into
     world space, ensuring continuous steps across 10 m cell boundaries, accurate world-space rotation pivots, and correct
     screen-space bounding boxes.
   When the G-buffer passes end the draws are matched to the previous frame's (a mesh drawn several times: the mutual
   unique nearest matrix), the matrices that stepped give each draw's step in world space (previous = step * current),
   the draws whose steps agree are one object, and the eight with the most vertices are handed over with the camera they
   were drawn with and the box of their pieces' origins. One rigid step per object: arms and legs swinging are not followed. */
#define MOBJ_MAXD 4096
#define MOBJ_MAXG 16
#ifndef MOBJ_CALLOC
#define MOBJ_CALLOC calloc
#endif
#ifndef MOBJ_FREE
#define MOBJ_FREE free
#endif
typedef struct { uint64_t key; float m[12]; uint32_t nv; int16_t camk; } mobj_t;
static mobj_t *g_mobj[2]; static int g_mobj_n[2], g_mobj_cur, g_mobj_failed;
static struct { uint64_t frames, with, objects, matched, stepped; } g_mobj_st;
static int mobj_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MFX_OBJ"); v = !(e && !strcmp(e, "0")); } return v; }
static int mobj_log_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MFX_MOVING_LOG"); v = e && atoi(e) > 0; } return v; }
static int mobj_ensure(void) {
    if (g_mobj[0] && g_mobj[1]) return 1;
    if (g_mobj_failed) return 0;
    mobj_t *a = MOBJ_CALLOC(MOBJ_MAXD, sizeof(mobj_t));
    mobj_t *b = a ? MOBJ_CALLOC(MOBJ_MAXD, sizeof(mobj_t)) : NULL;
    if (!a || !b) {
        MOBJ_FREE(a); MOBJ_FREE(b);
        g_mobj_failed = 1;
        return 0;
    }
    g_mobj[0] = a; g_mobj[1] = b;
    return 1;
}
static int mobj_affine(const float *f) {   // a rotation (possibly scaled) with a finite translation
    for (int i = 0; i < 12; i++) if (!isfinite(f[i])) return 0;
    float n[3];
    for (int r = 0; r < 3; r++) { const float *q = f + 4 * r; n[r] = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); if (n[r] < 0.01f || n[r] > 100) return 0; }
    float d01 = f[0] * f[4] + f[1] * f[5] + f[2] * f[6];
    float d02 = f[0] * f[8] + f[1] * f[9] + f[2] * f[10];
    float d12 = f[4] * f[8] + f[5] * f[9] + f[6] * f[10];
    if (fabsf(d01) > 0.1f * n[0] * n[1] || fabsf(d02) > 0.1f * n[0] * n[2] || fabsf(d12) > 0.1f * n[1] * n[2]) return 0;
    return fabsf(f[3]) < 1e5f && fabsf(f[7]) < 1e5f && fabsf(f[11]) < 1e5f;
}
#ifdef GAME_TOTK2
/* Compose a 10 m grid cell origin (vp_c7._m0[7].xyz, reg 4 offset 112) onto a cell-local 3x4 affine matrix. */
static int mobj_apply_origin(float f[12], const float org[3]) {
    for (int i = 0; i < 3; i++) if (!isfinite(org[i]) || fabsf(org[i]) >= 1e5f) return 0;
    float tx = f[3] + org[0], ty = f[7] + org[1], tz = f[11] + org[2];
    if (!isfinite(tx) || !isfinite(ty) || !isfinite(tz) ||
        fabsf(tx) >= 1e5f || fabsf(ty) >= 1e5f || fabsf(tz) >= 1e5f) return 0;
    f[3] = tx; f[7] = ty; f[11] = tz;
    return 1;
}
#endif
/* One draw on the G-buffer depth, drawn through camera block k of totk_moving_cam.inc. */
static void mobj_draw(NvProg *pr, const p_draw *dw, const p_draw_idx *di, unsigned nv, int k) {
    if (!mobj_on() || !pr || !pr->sh[0] || !mobj_ensure()) return;
    int s = g_mobj_cur; if (g_mobj_n[s] >= MOBJ_MAXD) return;
    NvShader *v = pr->sh[0];
    float f[12]; int found = 0;
#ifdef GAME_TOTK2
    /* Multi-instance draws read per-instance transforms from vp_c15 (reg 12), not a single rigid object transform. */
    if ((di && di->instances > 1) || (dw && dw->instances > 1)) return;
    /* Require explicit load-time MSL classification of reg 4 offset 112 origin usage; never guess on unknown VS. */
    if (v->mov_origin == MOV_ORIGIN_UNKNOWN) return;
    int has_r2 = 0, has_r4 = 0;
    for (int i = 0; i < v->rf.nb; i++) {
        const nvn_rbind *b = &v->rf.b[i];
        if (b->kind != NVN_RB_CBUF) continue;
        if (b->reg == 2) has_r2 = 1;
        else if (b->reg == 4) has_r4 = 1;
    }
    if (v->mov_origin == MOV_ORIGIN_REG4_112) {
        /* Origin-shifted VS MUST bind a >= 124-byte reg 4 UBO; skip rather than treating local coords as world coords. */
        if (!has_r4 || !S.ubo[0][4].addr || S.ubo[0][4].size < 124) return;
    }
    if (has_r2) {
        const p_bind_buf *u = &S.ubo[0][2];
        if (u->addr && u->size >= 48) {
            pend_materialize(u->addr, (uint8_t *)f, sizeof f, 0);
            found = mobj_affine(f);
        }
    }
    if (!found && has_r4) {
        const p_bind_buf *u = &S.ubo[0][4];
        if (u->addr && u->size >= 48) {
            pend_materialize(u->addr, (uint8_t *)f, sizeof f, 0);
            found = mobj_affine(f);
        }
    }
    if (!found) return;
    if (v->mov_origin == MOV_ORIGIN_REG4_112) {
        const p_bind_buf *u4 = &S.ubo[0][4];
        float org[3];
        pend_materialize(u4->addr + 112, (uint8_t *)org, sizeof org, 0);
        if (!mobj_apply_origin(f, org)) return;
    }
#else
    for (int i = 0; i < v->rf.nb && !found; i++) {
        const nvn_rbind *b = &v->rf.b[i];
        if (b->kind != NVN_RB_CBUF || b->reg >= 16 || b->reg == MFX_CAM_SLOT) continue;
        const p_bind_buf *u = &S.ubo[0][b->reg]; if (!u->addr || u->size < 48) continue;
        pend_materialize(u->addr, (uint8_t *)f, sizeof f, 0);
        found = mobj_affine(f);
    }
    if (!found) return;
#endif
    uint64_t h = 1469598103934665603ull;
#define MOBJ_MIX(x) (h = (h ^ (uint64_t)(x)) * 1099511628211ull)
    MOBJ_MIX((uintptr_t)(__bridge void *)v); MOBJ_MIX(pr->sh[1] ? (uintptr_t)(__bridge void *)pr->sh[1] : 0); MOBJ_MIX(S.vbuf[0].address);
    if (di) { MOBJ_MIX(di->ibuf); MOBJ_MIX(di->count); MOBJ_MIX(di->base_vertex); MOBJ_MIX(di->prim); MOBJ_MIX(di->instances); }
    else if (dw) { MOBJ_MIX(dw->first); MOBJ_MIX(dw->count); MOBJ_MIX(dw->prim); MOBJ_MIX(dw->instances); }
#undef MOBJ_MIX
    mobj_t *o = &g_mobj[s][g_mobj_n[s]++]; o->key = h; memcpy(o->m, f, sizeof f); o->nv = nv; o->camk = (int16_t)k;
}
static int mobj_cmp(const void *a, const void *b) { uint64_t x = ((const mobj_t *)a)->key, y = ((const mobj_t *)b)->key; return x < y ? -1 : x > y; }
static double mobj_dist(const mobj_t *a, const mobj_t *b) { double x = a->m[3] - b->m[3], y = a->m[7] - b->m[7], z = a->m[11] - b->m[11]; return sqrt(x * x + y * y + z * z); }
static void mobj_m4(const float *m, double r[16]) { for (int i = 0; i < 12; i++) r[i] = m[i]; r[12] = r[13] = r[14] = 0; r[15] = 1; }
/* When the G-buffer passes end: camrep[k] is 0 for the blocks holding the first draw's camera, 1 for the second camera's,
   -1 for others (totk_moving_cam.inc mcam_finish). */
typedef struct { double d[16]; int cam; uint32_t draws; uint64_t nv; double lo[3], hi[3]; } mobj_grp;
static void mobj_finish(const int *camrep, int ncam) {
    if (!mobj_on() || !g_mobj[0] || !g_mobj[1]) return;
    int s = g_mobj_cur, p = s ^ 1; mobj_t *B = g_mobj[s], *A = g_mobj[p]; int nb = g_mobj_n[s], na = g_mobj_n[p];
    g_mobj_st.frames++;
    qsort(B, (size_t)nb, sizeof *B, mobj_cmp);   // A was sorted last frame
    mobj_grp gr[MOBJ_MAXG]; int ng = 0;
    int ia = 0;
    for (int ib = 0; ib < nb; ) {
        int eb = ib; while (eb < nb && B[eb].key == B[ib].key) eb++;
        while (ia < na && A[ia].key < B[ib].key) ia++;
        int ea = ia; while (ea < na && A[ea].key == B[ib].key) ea++;
        for (int j = ib; j < eb; j++) {
            const mobj_t *b = &B[j], *a = NULL;
            if (ea - ia == 1 && eb - ib == 1) a = &A[ia];
            else if (ea > ia) {   // one mesh drawn several times: mutual unique nearest matrix (no duplicate matching of A[q])
                double d1 = INFINITY, d2 = INFINITY; int best = -1;
                for (int q = ia; q < ea; q++) { double d = mobj_dist(b, &A[q]); if (d < d1) { d2 = d1; d1 = d; best = q; } else if (d < d2) d2 = d; }
                if (best >= 0 && d1 < 1.0 && d2 >= 2 * d1 + 0.05) {
                    double bd1 = INFINITY, bd2 = INFINITY; int best_b = -1;
                    for (int r = ib; r < eb; r++) { double d = mobj_dist(&B[r], &A[best]); if (d < bd1) { bd2 = bd1; bd1 = d; best_b = r; } else if (d < bd2) bd2 = d; }
                    if (best_b == j && bd2 >= 2 * bd1 + 0.05) a = &A[best];
                }
            }
            if (!a) continue;
            g_mobj_st.matched++;
            double step = mobj_dist(b, a), rot = 0;
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) { double x = fabs((double)b->m[r * 4 + c] - a->m[r * 4 + c]); if (x > rot) rot = x; }
            if (step < 0.002 && rot < 0.001) continue;   // did not move (2 mm, about 0.06 degrees)
            if (step > 10) continue;                      // a jump, not a step (teleport, a reused draw)
            int cam = b->camk >= 0 && b->camk < ncam ? camrep[b->camk] : -1; if (cam < 0) continue;
            g_mobj_st.stepped++;
            double mc[16], mp[16], ic[16], d[16];
            mobj_m4(b->m, mc); mobj_m4(a->m, mp);
            if (!mov_inv4(mc, ic)) continue;
            mov_mul4(mp, ic, d);   // previous = d * current, in the camera's world
            int g = -1;
            for (int q = 0; q < ng && g < 0; q++) {
                if (gr[q].cam != cam) continue;
                double tl = sqrt(d[3] * d[3] + d[7] * d[7] + d[11] * d[11]), dt = 0, dr = 0;
                for (int r = 0; r < 3; r++) { double x = d[r * 4 + 3] - gr[q].d[r * 4 + 3]; dt += x * x; for (int c = 0; c < 3; c++) { double y = fabs(d[r * 4 + c] - gr[q].d[r * 4 + c]); if (y > dr) dr = y; } }
                if (sqrt(dt) < 0.01 + 0.02 * tl && dr < 0.002) g = q;
            }
            if (g < 0) {
                if (ng < MOBJ_MAXG) { g = ng++; memcpy(gr[g].d, d, sizeof d); gr[g].cam = cam; gr[g].draws = 0; gr[g].nv = 0;
                                      gr[g].lo[0] = gr[g].hi[0] = b->m[3]; gr[g].lo[1] = gr[g].hi[1] = b->m[7]; gr[g].lo[2] = gr[g].hi[2] = b->m[11]; }
                else continue;
            }
            gr[g].draws++; gr[g].nv += b->nv;
            const double t3[3] = {b->m[3], b->m[7], b->m[11]};
            for (int c = 0; c < 3; c++) { if (t3[c] < gr[g].lo[c]) gr[g].lo[c] = t3[c]; if (t3[c] > gr[g].hi[c]) gr[g].hi[c] = t3[c]; }
        }
        ia = ea; ib = eb;
    }
    for (int i = 0; i < ng; i++) for (int j = i + 1; j < ng; j++) if (gr[j].nv > gr[i].nv) { mobj_grp t = gr[i]; gr[i] = gr[j]; gr[j] = t; }
    int n = ng < MOV_OBJECTS ? ng : MOV_OBJECTS;
    double d[MOV_OBJECTS * 16], lo[MOV_OBJECTS * 3], hi[MOV_OBJECTS * 3]; int cam[MOV_OBJECTS];
    for (int i = 0; i < n; i++) { memcpy(d + 16 * i, gr[i].d, sizeof gr[i].d); cam[i] = gr[i].cam; memcpy(lo + 3 * i, gr[i].lo, sizeof gr[i].lo); memcpy(hi + 3 * i, gr[i].hi, sizeof gr[i].hi); }
    mfx_note_objects(d, cam, lo, hi, n);
    taa_note_objects(d, cam, lo, hi, n);
    if (n) { g_mobj_st.with++; g_mobj_st.objects += (uint64_t)n; }
    static uint64_t logged;
    if (mobj_log_on() && n && logged < 4) {   // the first few frames with moving objects (diagnostic: TOTK_MFX_MOVING_LOG=1)
        logged++; char line[600]; size_t w = 0; line[0] = 0;
        for (int i = 0; i < n && i < 4 && w + 140 < sizeof line; i++) {
            double tl = sqrt(gr[i].d[3] * gr[i].d[3] + gr[i].d[7] * gr[i].d[7] + gr[i].d[11] * gr[i].d[11]);
            w += (size_t)snprintf(line + w, sizeof line - w, " | object %d: %u draws, %llu vertices, camera %d, step %.3f m, origins %.1f..%.1f %.1f..%.1f %.1f..%.1f", i + 1, gr[i].draws,
                                  (unsigned long long)gr[i].nv, gr[i].cam, tl, gr[i].lo[0], gr[i].hi[0], gr[i].lo[1], gr[i].hi[1], gr[i].lo[2], gr[i].hi[2]);
        }
        MLOG("[mfx-obj] frame %llu: %d moving objects (%d draws on the G-buffer depth, %d the frame before)%s", (unsigned long long)atomic_load(&g_cur_frame), n, nb, na, line);
    }
    if (mobj_log_on() && g_mobj_st.frames % 1800 == 0)
        MLOG("[mfx-obj] after %llu frames: %llu with moving objects (%.1f on average), %llu draws matched, %llu stepped",
             (unsigned long long)g_mobj_st.frames, (unsigned long long)g_mobj_st.with, g_mobj_st.with ? (double)g_mobj_st.objects / (double)g_mobj_st.with : 0.0,
             (unsigned long long)g_mobj_st.matched, (unsigned long long)g_mobj_st.stepped);
    g_mobj_cur = p; g_mobj_n[p] = 0;   // this frame's draws become the previous frame's (B stays sorted)
}
/* A frame without G-buffer passes (menus): nothing to compare with next frame. */
static void mobj_frame_end(int finished) { if (!finished && g_mobj[0] && g_mobj[1]) { g_mobj_n[g_mobj_cur] = 0; g_mobj_n[g_mobj_cur ^ 1] = 0; } }
