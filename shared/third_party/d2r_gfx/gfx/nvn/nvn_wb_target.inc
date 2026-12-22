/* Where a rendering that is written back lands. Included by nvn_mtl.m after wb_ent, wb_ent_free and g_wb; one text for
   every game.

   On hardware a rendering is in its memory pool once the GPU is done. Here it stays in the Metal texture until the game
   asks for it (wb_note, wb_write_list), and in between the game can finalize the pool on another thread. The game's heap
   then gives the address to something else, an object or another pool, and a rendering that still lands there is a crash
   later (#764: after a warp, a sead heap block header and an NVN pool allocator node held pixel bytes). mtl_pool_del
   drops the renderings noted until then (wb_drop_range). For those a write-back has already taken out of g_wb:

   - The bytes are compared and written with g_mu held, which mtl_pool_del takes too: the pool cannot end in the middle.
   - They go only into a pool that was registered when the rendering was noted (pools: pidx_births at that moment) and
     still is. One registered later is new memory of the game's, at the same address or around it. Any live pool that
     held the texture used to do, and the old picture went into the new one.

   Order: wait for the GPU, then g_mu, then claim the tracked pages. A completion handler takes g_mu, so nobody waits for
   the GPU with g_mu held; and a thread that claims pages before it asks for g_mu can meet one that has g_mu and waits
   for those pages. */

#ifndef WB_TARGET_HELD   // g_mu is held and pool memory is about to change, though no page will be marked as written
#define WB_TARGET_HELD()
#endif
#ifndef WB_READ_BACK_DONE   // the GPU has copied texture t out
#define WB_READ_BACK_DONE(t)
#endif

enum { WB_POOL_GONE = -2 };   // botw_wb_from_stage's -1 is "not staged"
static _Atomic uint64_t g_wb_pool_gone;   // the game's threads and the completion handlers

/* 1 with g_mu held when the whole texture lies in a live pool that was registered by the time `pools` was read; 0,
   counted and logged, when not. */
static int wb_target_lock(const tex_t *t, uint64_t pools) {
    pthread_mutex_lock(&g_mu);
    if (pidx_held_since(&g_pools, (uintptr_t)t->mem, t->L.size, pools)) { WB_TARGET_HELD(); return 1; }
    pthread_mutex_unlock(&g_mu);
    uint64_t gone = atomic_fetch_add(&g_wb_pool_gone, 1) + 1;
    if (gone <= 8 || gone % 500 == 0)
        MLOG("[writeback] skipped (its memory pool was finalized during the read-back, or the texture runs past its pool) ser=%llu %ux%u at %p size %#llx (%llu so far)",
             (unsigned long long)t->serial, t->d.width, t->d.height, (void *)t->mem, (unsigned long long)t->L.size, (unsigned long long)gone);
    return 0;
}
/* Between wb_target_lock and the write. The GPU's bytes are not a CPU write: with dm_guest_write_prepare the page this
   texture shares with a neighbour counted as written, and the neighbour's own write-back was skipped as "CPU wrote since". */
static void *wb_target_claim(const tex_t *t) {
    void *tok = nvn_dirty_tracked(t->mem, t->L.size) ? nvn_dirty_gpu_write_begin(t->mem, t->L.size) : NULL;
    if (!tok) dm_guest_write_prepare(t->mem, t->L.size);
    return tok;
}
static int wb_target_begin(const tex_t *t, uint64_t pools, void **tok) {
    if (!wb_target_lock(t, pools)) return 0;
    *tok = wb_target_claim(t);
    return 1;
}
static void wb_target_end(void *tok) {   // NULL: nothing was claimed
    nvn_dirty_gpu_write_end(tok);
    pthread_mutex_unlock(&g_mu);
}

/* A page of the texture was written since the rendering: are the texture's own bytes still those of the copy taken then
   (snap, n bytes, or NULL)? 0 also when its pool is gone: the bytes are not the texture's any more, or not readable. */
static inline int wb_own_bytes_same(const tex_t *t, uint64_t pools, const void *snap, uint64_t n) {
    if (!snap || n != t->L.size) return 0;
    pthread_mutex_lock(&g_mu);
    int same = pidx_held_since(&g_pools, (uintptr_t)t->mem, n, pools) && !memcmp(snap, t->mem, n);
    pthread_mutex_unlock(&g_mu);
    return same;
}

/* A rendering copied out by the GPU is rows, NVN-linear as nvn_swizzle reads them: every layer of level 0, then of level
   1... The size, pitch and extent of one layer of a level. */
static size_t wb_level_size(const tex_t *t, unsigned level, size_t *pitch, uint32_t *w, uint32_t *h) {
    int bw, bh, bpb = nvn_fmt_bpb(t->d.format, &bw, &bh);
    uint32_t lw = MAX(t->d.width >> level, 1u), lh = MAX(t->d.height >> level, 1u);
    size_t lp = (size_t)((lw + bw - 1) / bw) * bpb, lr = (lh + bh - 1) / bh;
    if (pitch) *pitch = lp;
    if (w) *w = lw;
    if (h) *h = lh;
    return lp * lr;
}
/* Between wb_target_begin and wb_target_end: the rows into the texture's memory. The bytes written, 0: unsupported layout. */
static size_t wb_rows_write(const tex_t *t, const uint8_t *rows, unsigned levels) {
    unsigned layers = t->L.layers ? t->L.layers : 1;
    size_t off = 0;
    for (unsigned l = 0; l < levels; l++) for (unsigned y = 0; y < layers; y++) {
        size_t pitch, n = wb_level_size(t, l, &pitch, NULL, NULL);
        if (nvn_swizzle(&t->d, l, y, rows + off, pitch, t->mem)) return 0;
        off += n;
    }
    return off;
}
static int wb_rows_land(const tex_t *t, uint64_t pools, const uint8_t *rows, unsigned levels) {   // 1 written, 0 failed, WB_POOL_GONE
    void *tok;
    if (!wb_target_begin(t, pools, &tok)) return WB_POOL_GONE;
    size_t n = wb_rows_write(t, rows, levels);
    wb_target_end(tok);
    g_wb_bytes += n;
    return n != 0;
}

/* Reads a texture back from the GPU into its memory. One command buffer and one wait for every level and layer: one blit
   per level and layer waited for the GPU each time, 24 round trips (about 3.7 ms on the game's thread) for the 64x64
   cubemap with four levels that Breath of the Wild reads back every 10 frames (1.6.0, Kakariko, 2026-10-28). */
static int wb_tex_back(const tex_t *t, uint64_t pools, id<MTLTexture> mt) {   // 1 written, 0 failed, WB_POOL_GONE
    unsigned layers = t->L.layers ? t->L.layers : 1, levels = (unsigned)MIN((NSUInteger)t->d.levels, mt.mipmapLevelCount);
    size_t total = 0, off = 0;
    for (unsigned l = 0; l < levels; l++) total += wb_level_size(t, l, NULL, NULL, NULL) * layers;
    /* This runs on the game's thread (nvnMemoryPoolInvalidateMappedRange), which has no autorelease pool: without one the
       autoreleased command buffer kept its blit encoder and this read-back buffer for ever (one 16 KiB buffer and one
       blit context per written-back level: Breath of the Wild writes back about 130 a second, 3.7 GB of GPU memory in 30
       minutes; TOTK's AGXG16GFamilyBuffer / BlitContext pairs growing by the thousands per lap were the same). */
    @autoreleasepool {
        id<MTLBuffer> buf = total ? [g_dev newBufferWithLength:total options:MTLResourceStorageModeShared] : nil;
        if (!buf) return 0;
        id<MTLCommandBuffer> cb = q_cb(); id<MTLBlitCommandEncoder> b = enc_b_begin(cb);
        for (unsigned l = 0; l < levels; l++) for (unsigned y = 0; y < layers; y++) {
            uint32_t w, h; size_t pitch, n = wb_level_size(t, l, &pitch, &w, &h);
            [b copyFromTexture:mt sourceSlice:y sourceLevel:l sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                      toBuffer:buf destinationOffset:off destinationBytesPerRow:pitch destinationBytesPerImage:n];
            off += n;
        }
        enc_b_end(b); cb_commit(cb); cb_wait(cb);
        if (cb.error) {   // the copy may not have run: the buffer holds no picture, and the memory keeps what it has
            static _Atomic unsigned said;
            if (atomic_fetch_add(&said, 1) < 8) MLOG("【红】[writeback] the copy out of ser=%llu %ux%u failed: %s", (unsigned long long)t->serial, t->d.width, t->d.height, cb.error.description.UTF8String);
            return 0;
        }
        WB_READ_BACK_DONE(t)
        return wb_rows_land(t, pools, (const uint8_t *)buf.contents, levels);
    }
}

/* A memory pool is finalized: the renderings noted for its bytes are dropped, with the texture objects they keep alive
   (soak-60-a, 23 October: some 96 textures, 55 MB, for one film in Odyssey). The game has given the range back to its
   allocator, which hands it to something else (a sead heap object, another pool); a later invalidate over that address
   would write GPU pixels into the new owner (2026-10-24: warping to a shrine with write-back on crashed in the sead heap
   block factory with a pixel pattern 0x7a7a7a7b7b7a7774 where a free-list pointer belongs). On hardware the rendering
   already reached memory; here there is nobody left to write it for. */
static void wb_drop_range(uintptr_t lo, uintptr_t hi) {
    uint64_t dropped = 0, bytes = 0;
    for (;;) {
        wb_ent *list[64]; int nl = 0;
        pthread_mutex_lock(&g_smu);
        for (uint32_t i = 0; g_wb.n && g_wb.vals && i < g_wb.cap && nl < 64; i++) {
            wb_ent *e = g_wb.vals[i];
            if (!e || (uintptr_t)e->t.mem >= hi || (uintptr_t)e->t.mem + e->t.L.size <= lo) continue;
            uint64_t k = e->t.serial; nvn_hm_del(&g_wb, &k); list[nl++] = e; i = (uint32_t)-1;   // deletion shifts entries: rescan
        }
        pthread_mutex_unlock(&g_smu);
        for (int i = 0; i < nl; i++) { bytes += list[i]->t.L.size; wb_ent_free(list[i]); }
        dropped += (uint64_t)nl;
        if (nl < 64) break;
    }
    static _Atomic unsigned shown;
    if (dropped && atomic_fetch_add(&shown, 1) < 16)
        MLOG("[writeback] pool freed: dropped %llu pending write-back records (%llu MB)", (unsigned long long)dropped, (unsigned long long)(bytes >> 20));
}
