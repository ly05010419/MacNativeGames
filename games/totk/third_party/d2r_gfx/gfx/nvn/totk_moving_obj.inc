/* Breath of the Wild 1.9.0, Mac: objects that move on their own, for the motion kernels (totk_moving.h; TOTK_MFX_OBJ=0
   turns it off). Motion made from the cameras alone puts Link walking, enemies and horses where the land behind them was,
   so they smear. The draws on the G-buffer depth are single draws (no instancing), about 97 % of them are the same draw in
   the next frame, and each one's position is a 3x4 matrix (rows, translation in words 3, 7, 11) at the start of one of its
   vertex uniform blocks (c1, the object's 256 bytes, or c3, a skeleton's bone palette whose first bone is the root).
   Per frame: each such draw's identity (shaders, vertex buffer, index range, instances) and that matrix. When the G-buffer
   passes end the draws are matched to the previous frame's (a mesh drawn several times: the nearest matrix, when that is
   unambiguous), the matrices that stepped give each draw's step in world space (previous = step * current), the draws whose
   steps agree are one object (Link's 30-odd pieces share his root), and the eight with the most vertices are handed over
   with the camera they were drawn with and the box of their pieces' origins. One rigid step per object: arms and legs
   swinging are not followed.
   Ocarina of Time (Mac): every model has a palette of 3x4 matrices (vertex uniform 3 or 4, by shader; one matrix for a rigid
   model), in the model's own offset space: world = matrix + words 16-18 of vertex uniform 1 (as zeldaVR's oot_vr_props.inc
   reads them). Its depth-writing draws only. Mesh shaders draw scenery and are left to the camera's motion.
   TOTK_MFX_OBJLOG=1 (diagnostic): what was found, every 120 frames, and what finding it costs. */
#define MOBJ_MAXD 4096
#define MOBJ_MAXG 16
typedef struct { uint64_t key; float m[12]; uint32_t nv; int16_t camk; } mobj_t;
static mobj_t *g_mobj[2]; static int g_mobj_n[2], g_mobj_cur;
static struct { uint64_t frames, with, objects, matched, stepped; } g_mobj_st;
static _Atomic int g_mobj_on = -1;   // flag mfx_obj 0 / 1 switches it while the game runs
static int mobj_on(void) { int v = atomic_load(&g_mobj_on); if (v < 0) { const char *e = getenv("TOTK_MFX_OBJ"); v = !(e && !strcmp(e, "0")); atomic_store(&g_mobj_on, v); } return v; }
void mobj_set(int on) { atomic_store(&g_mobj_on, on != 0); MLOG("[flag] mfx_obj = %d", on != 0); }
#ifdef GAME_OOT
static uint64_t g_mobj_no[4], g_mobj_ns, g_mobj_seen, g_mobj_inst;   // draws not followed: [0] mesh shaders, [1] no palette, [2] no offset block, [3] not a rotation
static int mobj_log(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MFX_OBJLOG"); v = e && atoi(e) > 0; } return v; }
static void mobj_skip(int why) { g_mobj_no[why]++; }
#endif
static int mobj_affine(const float *f) {   // a rotation (possibly scaled) with a finite translation
    for (int i = 0; i < 12; i++) if (!isfinite(f[i])) return 0;
    float n[3];
    for (int r = 0; r < 3; r++) { const float *q = f + 4 * r; n[r] = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); if (n[r] < 0.01f || n[r] > 100) return 0; }
    float d01 = f[0] * f[4] + f[1] * f[5] + f[2] * f[6], d02 = f[0] * f[8] + f[1] * f[9] + f[2] * f[10];
    if (fabsf(d01) > 0.1f * n[0] * n[1] || fabsf(d02) > 0.1f * n[0] * n[2]) return 0;
    return fabsf(f[3]) < 1e5f && fabsf(f[7]) < 1e5f && fabsf(f[11]) < 1e5f;
}
/* One draw on the G-buffer depth, drawn through camera block k of totk_moving_cam.inc. */
static void mobj_draw(NvProg *pr, const p_draw *dw, const p_draw_idx *di, unsigned nv, int k) {
    if (!mobj_on() || !pr || !pr->sh[0]) return;
    if (!g_mobj[0]) { g_mobj[0] = calloc(MOBJ_MAXD, sizeof(mobj_t)); g_mobj[1] = calloc(MOBJ_MAXD, sizeof(mobj_t)); if (!g_mobj[0] || !g_mobj[1]) return; }
    int s = g_mobj_cur; if (g_mobj_n[s] >= MOBJ_MAXD) return;
    NvShader *v = pr->sh[0];
    float f[12]; int found = 0;
#ifdef GAME_OOT
    const uint64_t t0 = mobj_log() ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
    g_mobj_seen++; if ((di ? di->instances : dw ? dw->instances : 0) > 1) g_mobj_inst++;
    int reg = -1;
    for (int i = 0; i < v->rf.nb && reg < 0; i++) {
        const nvn_rbind *b = &v->rf.b[i]; if (b->kind != NVN_RB_CBUF || (b->reg != 3 && b->reg != 4)) continue;
        const p_bind_buf *u = &S.ubo[0][b->reg]; if (u->addr && u->size >= 48 && u->size <= 48 * 512 && u->size % 48 == 0) reg = b->reg;
    }
    if (reg < 0) { mobj_skip(1); return; }
    if (!S.ubo[0][1].addr || S.ubo[0][1].size < 76) { mobj_skip(2); return; }
    float off[3];
    pend_materialize(S.ubo[0][reg].addr, (uint8_t *)f, sizeof f, 0);
    pend_materialize(S.ubo[0][1].addr + 64, (uint8_t *)off, sizeof off, 0);
    f[3] += off[0]; f[7] += off[1]; f[11] += off[2];
    found = mobj_affine(f);
    if (t0) g_mobj_ns += clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0;
    if (!found) { mobj_skip(3); return; }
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
    if (!mobj_on() || !g_mobj[0]) return;
    int s = g_mobj_cur, p = s ^ 1; mobj_t *B = g_mobj[s], *A = g_mobj[p]; int nb = g_mobj_n[s], na = g_mobj_n[p];
    g_mobj_st.frames++;
#ifdef GAME_OOT
    const uint64_t f0 = mobj_log() ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0, matched0 = g_mobj_st.matched, stepped0 = g_mobj_st.stepped;
#endif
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
            else if (ea > ia) {   // one mesh drawn several times: the nearest previous matrix, when clearly the nearest
                double d1 = INFINITY, d2 = INFINITY; int best = -1;
                for (int q = ia; q < ea; q++) { double d = mobj_dist(b, &A[q]); if (d < d1) { d2 = d1; d1 = d; best = q; } else if (d < d2) d2 = d; }
                if (best >= 0 && d1 < 1.0 && d2 >= 2 * d1 + 0.05) a = &A[best];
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
#ifdef GAME_OOT
    if (f0) {
        g_mobj_ns += clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - f0;
        if (g_mobj_st.frames % 120 == 0) {
            MLOG("[mfx-obj] F%llu: scene draws %llu a frame (instanced %llu, mesh %llu), without a palette %llu, offset %llu, rotation %llu; this frame followed %d (before %d), matched %llu, stepped %llu, groups %d, objects %d; %.3f ms a frame",
                 (unsigned long long)atomic_load(&g_cur_frame), (unsigned long long)g_mobj_seen / 120, (unsigned long long)g_mobj_inst / 120, (unsigned long long)g_mobj_no[0] / 120,
                 (unsigned long long)g_mobj_no[1] / 120, (unsigned long long)g_mobj_no[2] / 120, (unsigned long long)g_mobj_no[3] / 120, nb, na,
                 (unsigned long long)(g_mobj_st.matched - matched0), (unsigned long long)(g_mobj_st.stepped - stepped0), ng, n, (double)g_mobj_ns / 120 / 1e6);
            for (int i = 0; i < n; i++)
                MLOG("[mfx-obj]   object %d: %u draws, %llu vertices, step %.4f %.4f %.4f, at %.2f %.2f %.2f", i + 1, gr[i].draws, (unsigned long long)gr[i].nv,
                     gr[i].d[3], gr[i].d[7], gr[i].d[11], gr[i].lo[0], gr[i].lo[1], gr[i].lo[2]);
            g_mobj_ns = g_mobj_seen = g_mobj_inst = 0; memset(g_mobj_no, 0, sizeof g_mobj_no);
        }
    }
#endif
    if (n && logged < 4) {   // the first few frames with moving objects
        logged++; char line[600]; size_t w = 0; line[0] = 0;
        for (int i = 0; i < n && i < 4 && w + 140 < sizeof line; i++) {
            double tl = sqrt(gr[i].d[3] * gr[i].d[3] + gr[i].d[7] * gr[i].d[7] + gr[i].d[11] * gr[i].d[11]);
            w += (size_t)snprintf(line + w, sizeof line - w, " | object %d: %u draws, %llu vertices, camera %d, step %.3f m, origins %.1f..%.1f %.1f..%.1f %.1f..%.1f", i + 1, gr[i].draws,
                                  (unsigned long long)gr[i].nv, gr[i].cam, tl, gr[i].lo[0], gr[i].hi[0], gr[i].lo[1], gr[i].hi[1], gr[i].lo[2], gr[i].hi[2]);
        }
        MLOG("[mfx-obj] frame %llu: %d moving objects (%d draws followed, %d the frame before)%s", (unsigned long long)atomic_load(&g_cur_frame), n, nb, na, line);
    }
    if (g_mobj_st.frames % 1800 == 0)
        MLOG("[mfx-obj] after %llu frames: %llu with moving objects (%.1f on average), %llu draws matched, %llu stepped",
             (unsigned long long)g_mobj_st.frames, (unsigned long long)g_mobj_st.with, g_mobj_st.with ? (double)g_mobj_st.objects / (double)g_mobj_st.with : 0.0,
             (unsigned long long)g_mobj_st.matched, (unsigned long long)g_mobj_st.stepped);
    g_mobj_cur = p; g_mobj_n[p] = 0;   // this frame's draws become the previous frame's (B stays sorted)
}
/* A frame without G-buffer passes (menus): nothing to compare with next frame. */
static void mobj_frame_end(int finished) { if (!finished && g_mobj[0]) { g_mobj_n[g_mobj_cur] = 0; g_mobj_n[g_mobj_cur ^ 1] = 0; } }
