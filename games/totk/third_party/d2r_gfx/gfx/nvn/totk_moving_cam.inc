/* Breath of the Wild 1.9.0, Mac: the cameras of the G-buffer passes (TOTK_MFX_CAM_PICK=0: the first draw's only).
   mfx_take_camera takes the camera block (vertex uniform MFX_CAM_SLOT, MFX_CAM_SIZE bytes) of the G-buffer pass's first
   draw. Inside a Divine Beast that is not the camera the rooms are drawn with: while Vah Naboris walks, it moved 15-20 m
   and turned a few degrees every half second with Link standing still, the rooms' own uniform blocks did not change, and
   frame interpolation showed the rooms at two heights at once. So every camera block drawn with on the G-buffer depth is
   noted with the vertices drawn through it, and when those passes end the camera with the most vertices after the first
   draw's goes to the two motion kernels next to it (totk_moving.h), which choose per pixel. Choosing one camera for the
   whole frame fixed only about half the frames (looking out through an opening, the world camera drew more). With one
   camera (outside) nothing is handed over. The moving objects are found on the same draws (totk_moving_obj.inc).
   Nothing is read while neither frame interpolation nor edge smoothing is on.
   Ocarina of Time (Mac): a forward renderer, so there is no G-buffer pass to know the scene by. Its scene draws are the ones
   whose camera block (vertex uniform 0 or 9) is a perspective view rendered at the size of the pass's depth, as
   mfx_take_camera finds it; the scene's passes use two depth textures of that size. They are over when the picture is
   composed or copied, not at the first pass on another depth. Only the moving objects are used: no place with a second
   camera is known, and more than one is only logged. */
#ifdef GAME_OOT
#define MCAM_MAX 32   // the shadows' views are in the list too, marked not ok
static float g_mcam_w, g_mcam_h;   // the size of this pass's depth
#else
#define MCAM_MAX 8
#endif
typedef struct { uint64_t addr; uint64_t nv; uint32_t draws; float cam[84]; int ok; } mcam_t;
static mcam_t g_mcam[MCAM_MAX]; static int g_mcam_n, g_mcam_last = -1, g_mcam_in, g_mcam_seen, g_mcam_done; static uintptr_t g_mcam_depth;
static struct { uint64_t frames, multi, picked, distinct_max; } g_mcam_st;
static void mobj_finish(const int *camrep, int ncam); static void mobj_frame_end(int finished);   // totk_moving_obj.inc
static int mcam_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MFX_CAM_PICK"); v = !(e && !strcmp(e, "0")); } return v; }
#ifdef GAME_OOT
static int mcam_second(void) { return 0; }
#else
static int mcam_second(void) { return mcam_on(); }
#endif
static int mcam_same(const float *a, const float *b) {   // the same view and projection (two blocks may hold copies of one camera)
    for (int i = 0; i < 44; i++) if (fabsf(a[i] - b[i]) > 1e-4f * (1 + fabsf(a[i]))) return 0;
    return 1;
}
static void mcam_pos(const float *c, float p[3]) { for (int j = 0; j < 3; j++) p[j] = -(c[j] * c[3] + c[4 + j] * c[7] + c[8 + j] * c[11]); }
/* When the G-buffer passes are over (a pass on another depth, or the scene copy for interpolation): pick the camera. */
static void mcam_finish(void) {
    if (g_mcam_done || !g_mcam_seen) return;
    g_mcam_done = 1; g_mcam_st.frames++;
    int distinct = 0, first = -1, best = -1, rep[MCAM_MAX]; uint64_t bestv = 0;
    for (int i = 0; i < g_mcam_n; i++) {
        rep[i] = g_mcam[i].ok ? i : -1;
        if (!g_mcam[i].ok) continue;
        if (first < 0) first = i;
        int dup = 0;   // fold the vertices of a copy into the first block with the same camera
        for (int j = 0; j < i && !dup; j++) if (g_mcam[j].ok && mcam_same(g_mcam[j].cam, g_mcam[i].cam)) { g_mcam[j].nv += g_mcam[i].nv; g_mcam[j].draws += g_mcam[i].draws; g_mcam[i].ok = 0; rep[i] = j; dup = 1; }
        if (!dup) distinct++;
    }
    for (int i = 0; i < g_mcam_n; i++) if (g_mcam[i].ok && i != first && g_mcam[i].nv > bestv) { bestv = g_mcam[i].nv; best = i; }   // the second camera
    if ((uint64_t)distinct > g_mcam_st.distinct_max) g_mcam_st.distinct_max = (uint64_t)distinct;
    {   // the moving objects (totk_moving_obj.inc): which of the two cameras each camera block holds
        int camrep[MCAM_MAX]; for (int i = 0; i < g_mcam_n; i++) camrep[i] = rep[i] >= 0 && rep[i] == first ? 0 : rep[i] >= 0 && rep[i] == best && distinct >= 2 && mcam_second() ? 1 : -1;
        mobj_finish(camrep, g_mcam_n);
    }
    if (distinct < 2 || best < 0) return;
    g_mcam_st.multi++;
    static uint64_t logged;
    if (logged < 4) {   // the first few frames with several cameras
        logged++; char line[600]; size_t w = 0; line[0] = 0;
        for (int i = 0; i < g_mcam_n && w + 120 < sizeof line; i++) { if (!g_mcam[i].ok) continue; float p[3]; mcam_pos(g_mcam[i].cam, p);
            w += (size_t)snprintf(line + w, sizeof line - w, " | camera %d%s: %u draws, %llu vertices, at %.2f %.2f %.2f, yaw %.2f", i, i == best ? " (second)" : i == first ? " (first draw's)" : "",
                                  g_mcam[i].draws, (unsigned long long)g_mcam[i].nv, p[0], p[1], p[2], atan2f(g_mcam[i].cam[2], g_mcam[i].cam[0]) * 180 / (float)M_PI); }
        MLOG("[mfx-cam] frame %llu: %d cameras in the G-buffer passes%s", (unsigned long long)atomic_load(&g_cur_frame), distinct, line);
    }
    if (!mcam_second()) return;
    g_mcam_st.picked++;
    mfx_note_camera_alt(g_mcam[best].cam);
    taa_note_camera_alt(g_mcam[best].cam);
}
static void mcam_pass(MTL4RenderPassDescriptor *pd) {
    if (g_mcam_done || !(mfx_enabled() || taa_active())) { g_mcam_in = 0; return; }
    id<MTLTexture> c0 = pd.colorAttachments[0].texture, dt = pd.depthAttachment.texture;
#ifdef GAME_OOT
    (void)c0;
    g_mcam_in = dt && dt.pixelFormat == MTLPixelFormatDepth32Float && dt.textureType == MTLTextureType2D && dt.width >= 320;
    if (g_mcam_in) { g_mcam_w = (float)dt.width; g_mcam_h = (float)dt.height; }
#else
    uintptr_t d = dt ? (uintptr_t)(__bridge void *)dt : 0;
    if (!g_mcam_depth && dt && c0 && dt.pixelFormat == MTLPixelFormatDepth32Float && dt.textureType == MTLTextureType2D &&
        dt.width == c0.width && dt.height == c0.height && dt.width >= 320) {
        int nc = 0; for (int i = 0; i < 8; i++) nc += pd.colorAttachments[i].texture != nil;
        if (nc >= 3) g_mcam_depth = d;
    }
    g_mcam_in = g_mcam_depth && d == g_mcam_depth;
    if (!g_mcam_in && g_mcam_seen) mcam_finish();   // the first pass not on the G-buffer depth after the G-buffer ones (shadows come before)
#endif
}
static void mobj_draw(NvProg *pr, const p_draw *dw, const p_draw_idx *di, unsigned nv, int k);
#ifdef GAME_OOT
static void mobj_skip(int why);
#endif
static void mcam_draw(NvProg *pr, const p_draw *dw, const p_draw_idx *di, unsigned nv) {
    if (!g_mcam_in || g_mcam_done || nv <= 6) return;
#ifdef GAME_OOT
    if (!pr || !pr->sh[0]) { mobj_skip(0); return; }   // a mesh shader's draw: scenery
    if (!S.ds.dt || !S.ds.dw) return;                  // the motion is of what the depth shows
    const p_bind_buf *u = &S.ubo[0][0]; if (!u->addr || u->size != MFX_CAM_SIZE) u = &S.ubo[0][9];
#else
    const p_bind_buf *u = &S.ubo[0][MFX_CAM_SLOT];
#endif
    if (!u->addr || u->size != MFX_CAM_SIZE) return;
    int k = g_mcam_last >= 0 && g_mcam[g_mcam_last].addr == u->addr ? g_mcam_last : -1;
    for (int i = 0; i < g_mcam_n && k < 0; i++) if (g_mcam[i].addr == u->addr) k = i;
    if (k < 0) {
        if (g_mcam_n >= MCAM_MAX) return;
        k = g_mcam_n++; mcam_t *m = &g_mcam[k]; m->addr = u->addr; m->nv = 0; m->draws = 0;
        pend_materialize(u->addr, (uint8_t *)m->cam, sizeof m->cam, 0);   // the bytes this draw sees, as mfx_take_camera reads them
        const float *c = m->cam; m->ok = c[56] > 0 && c[57] > c[56] && c[62] > 0 && c[70] > 0;   // a perspective camera (mfx_note_camera's test)
    }
#ifdef GAME_OOT
    if (!g_mcam[k].ok || fabsf(g_mcam[k].cam[72] - g_mcam_w) >= 0.5f || fabsf(g_mcam[k].cam[73] - g_mcam_h) >= 0.5f) { g_mcam_last = k; return; }   // a shadow's view, or one of another size
#endif
    g_mcam_last = k; g_mcam[k].nv += nv; g_mcam[k].draws++; g_mcam_seen = 1;
    mobj_draw(pr, dw, di, nv, k);
}
static void mcam_frame_end(void) {
    mobj_frame_end(g_mcam_seen);
    mcam_finish();
    if (g_mcam_st.frames && g_mcam_st.frames % 1800 == 0)
        MLOG("[mfx-cam] after %llu frames: %llu with several cameras in the G-buffer passes (at most %llu), %llu gave MetalFX the second camera%s",
             (unsigned long long)g_mcam_st.frames, (unsigned long long)g_mcam_st.multi, (unsigned long long)g_mcam_st.distinct_max, (unsigned long long)g_mcam_st.picked,
             mcam_second() ? "" : " (logged only)");
    g_mcam_n = 0; g_mcam_last = -1; g_mcam_in = 0; g_mcam_seen = 0; g_mcam_done = 0; g_mcam_depth = 0;
}
