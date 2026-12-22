/* TK2 VP9 playback. Reuse the upload/dispatch tracker, leaving the game's
   subtitles and subsequent composition in place. Replay thread only. */
extern int tk2_movie_active(void);
static int cine_ready;
// Prewarm common 1080p to 1440p targets. Playback uses the actual texture sizes.
static void cine_warm(void) {
    static int tried;
    static id<MTLTexture> a, b, c;
    if (tried >= 40 || !g_dev)
        return;
    uint64_t frame = atomic_load(&g_cur_frame);
    static uint64_t last;
    if (frame < 180 || frame <= last + 4)
        return;
    last = frame;
    tried++;
    if (!a || !b || !c) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                      width:1920
                                                                                     height:1080
                                                                                  mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
        td.storageMode = MTLStorageModePrivate;
        a = [g_dev newTextureWithDescriptor:td];
        td.pixelFormat = MTLPixelFormatRGBA8Unorm;
        td.width = 2560;
        td.height = 1440;
        b = [g_dev newTextureWithDescriptor:td];
        td.pixelFormat = MTLPixelFormatRGB10A2Unorm;
        c = [g_dev newTextureWithDescriptor:td];
    }
    if (a && b && c && mfxup_prepare(MFXUP_DOCKED, a, c, 2560, 1440, MFXUP_PERCEPTUAL) &&
        mfxup_prepare(MFXUP_SCENE, a, b, 2560, 1440, MFXUP_PERCEPTUAL)) {
        cine_ready = 1;
    }
    if (cine_ready || tried == 40) {
        a = nil;
        b = nil;
        c = nil;
    }
}

static inline void netbp_note_draw(void) {
    if (!cine_ready && mfxup_enabled())
        cine_warm();
}

static int netbp_tid(int slot, int image) {
    return image ? (slot < 32 ? (int)(S.img[5][slot] & 0xfffff) : 0)
                 : (slot < 128 ? (int)(S.tex[5][slot] & 0xfffff) : 0);
}
/* The texture table (g_treg) is reallocated when a game thread registers a texture past its end (mtl_reg_tex, under
   g_rmu): these run on the replay thread, so every read takes the lock (as TOTK's tex_fast_lk, 9280ef3f; g_rmu is
   reentrant). */
static id<MTLTexture> netbp_tex(int tid, int image) {
    void *tv = NULL;
    if (tid) {
        if (image) {
            registry_lock();
            (void)image_fast_rid(tid, &tv);
            registry_unlock();
        } else
            (void)tex_fast_rid_lk(tid, &tv);
    }
    return (__bridge id<MTLTexture>)tv;
}
static uint64_t netbp_serial(int tid) {
    registry_lock();
    uint64_t s = tid > 0 && tid < g_ntreg ? g_treg[tid].t.serial : 0;
    registry_unlock();
    return s;
}
#include "oot_movie_bypass.h"
static mvbp g_mv;
static int g_mv_init; // replay thread only
static mvbp *netbp_mv(void) {
    if (!g_mv_init) {
        mvbp_init(&g_mv);
        g_mv_init = 1;
    }
    return &g_mv;
}
/* copy_b2t: a buffer copy filled this texture in this frame (the decoded planes of a movie picture). */
static void netbp_note_upload(uint64_t serial) {
    if (!serial || !tk2_movie_active())
        return;
    mvbp_note_upload(netbp_mv(), atomic_load(&g_cur_frame), serial);
}
static void netbp_size(int tid, uint32_t *w, uint32_t *h) {
    registry_lock();
    if (tid > 0 && tid < g_ntreg) {
        *w = g_treg[tid].t.d.width;
        *h = g_treg[tid].t.d.height;
    } else
        *w = *h = 0;
    registry_unlock();
}
static int copy_t2t_draw(const tex_t *, id<MTLTexture>, id<MTLTexture>, unsigned, unsigned, unsigned, unsigned,
                         const NVNcopyRegion *, const NVNcopyRegion *, int);
static int netbp_movie_upscale(NvShader *cs, mvbp *m, int slot, uint64_t frame) {
    prepare_shader_images(cs, 5);
    int tid = netbp_tid(slot, 1);
    id<MTLTexture> t = netbp_tex(mvbp_t_tid(m), 0), o = netbp_tex(tid, 1);
    if (!t || !o || t.textureType != MTLTextureType2D || o.textureType != MTLTextureType2D || t.width != m->t_w ||
        t.height != m->t_h || t == o || !(o.usage & MTLTextureUsageRenderTarget)) {
        mvbp_failed(m);
        MLOG("[cine] incompatible target %llu", (unsigned long long)frame);
        return 0;
    }
    int same = t.width == o.width && t.height == o.height;
    int fx = mfxup_enabled() && o.width > t.width && o.height > t.height;
    int ctx = o.pixelFormat == MTLPixelFormatRGBA8Unorm ? MFXUP_SCENE : MFXUP_DOCKED;
    int prepared = fx && mfxup_prepare(ctx, t, o, o.width, o.height, MFXUP_PERCEPTUAL);
    if (!mvbp_ready(m)) {
        if ((m->ncand == 12 || m->ncand == 13) && !strncmp(m->cand[0], "2f6f90d37b0af553", 16))
            mvbp_learned(m);
        return 0;
    }
    // If no learned pass matched, let the original final dispatch run and learn afresh.
    if (!m->idx) {
        mvbp_off(m);
        return 0;
    }
    rp_end();
    blit_close();
    rs_sync();
    int ok = 0;
    if (prepared) {
        ok = mfxup_encode_ex(ctx, g_cb, t, t.width, t.height, o, o.width, o.height, MFXUP_PERCEPTUAL) != nil;
        mfxup_queue_residency();
    }
    if (!ok) {
        tex_t dt = {0};
        registry_lock();
        if (tid > 0 && tid < g_ntreg)
            dt = g_treg[tid].t;
        registry_unlock();
        NVNcopyRegion src = {.width = (int)t.width, .height = (int)t.height, .depth = 1};
        NVNcopyRegion dst = {.width = (int)o.width, .height = (int)o.height, .depth = 1};
        if (dt.serial)
            ok = copy_t2t_draw(&dt, t, o, 0, 0, 0, 0, &src, &dst, !same);
        if (fx)
            MLOG("[cine] linear fallback frame %llu", (unsigned long long)frame);
    }
    if (!ok) {
        mvbp_failed(m);
        MLOG("[cine] copy failed %llu", (unsigned long long)frame);
        return 0;
    }
    if (m->idx != m->nchain)
        mvbp_off(m);
    return 1;
}
static int netbp_movie(NvShader *cs) {
    mvbp *m = netbp_mv();
    uint64_t f = atomic_load(&g_cur_frame);

    if (m->up_frame != f && m->frame != f)
        return -1; // no movie picture in this frame
    int img_slot = -1;
    mv_disp d = {cs->key, 0, 0, 0, 0, 0};
    for (int i = 0; i < cs->rf.nb; i++) {
        const nvn_rbind *b = &cs->rf.b[i];
        if (b->kind == NVN_RB_TEX) {
            int tid = netbp_tid(b->reg, 0);
            if (tid && mvbp_uploaded(m, f, netbp_serial(tid)))
                d.reads_upload = 1;
        } else if (b->kind == NVN_RB_IMG && img_slot < 0)
            img_slot = b->reg;
    }
    int o_tid = img_slot >= 0 ? netbp_tid(img_slot, 1) : 0;
    if (o_tid) {
        d.image_serial = netbp_serial(o_tid);
        d.image_tid = o_tid;
        netbp_size(o_tid, &d.img_w, &d.img_h);
    }

    int convert = !strncmp(cs->key, "0725426369eff871", 16);
    int final = !strncmp(cs->key, "49a0be07dd72f891", 16);
    /* Verify the YUV conversion and final pass before substituting the scaler. */
    if (d.reads_upload && d.image_serial && (!convert || !d.img_w || !d.img_h))
        return -1;
    if (convert && d.reads_upload && (m->t_w != d.img_w || m->t_h != d.img_h))
        mvbp_off(m);
    int r;
    if (final && m->frame == f && d.image_serial && d.image_serial != m->t) {
        m->frame = UINT64_MAX;
        if (m->ready && m->idx != m->nchain)
            m->mismatched++;
        r = MV_UPSCALE;
    } else {
        if (!convert)
            d.image_serial = 0;
        r = mvbp_step(m, f, &d);
    }
    if (r == MV_NONE)
        return -1;
    return r == MV_UPSCALE ? netbp_movie_upscale(cs, m, img_slot, f) : r;
}

static inline int netbp_dispatch(NvShader *cs) { return tk2_movie_active() && netbp_movie(cs) > 0; }
