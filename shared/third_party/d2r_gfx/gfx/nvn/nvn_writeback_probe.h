#if defined(GAME_MVDK)
/* Production write-back regression: fake-shared pages must not discard a terrain normal map; the CPU's own changes
   must still win. BotW additionally exercises the tiny-target completion path on real GPU clears, without an invalidate.
   No game data. Included after the production helpers, as the sampler-border and texel-region probes are. */
int mtl_probe_writeback(void) {
    int checked = 0;
    wb_ent *entry = calloc(1, sizeof *entry);
    uint8_t *memory = calloc(1, 512 * 1024);
    if (!entry || !memory) MDIE("writeback probe allocation");
    entry->t.mem = memory; entry->t.L.size = 214528;   // independently sized 260x260 RG8 mip chain
    wb_snap(entry);
    if (!entry->snap || entry->snap_n != entry->t.L.size) MDIE("terrain writeback probe: no exact snapshot");
    checked++;
    memory[entry->snap_n + 7] = 42;
    if (memcmp(entry->snap, memory, entry->snap_n)) MDIE("writeback probe: neighbour affected snapshot");
    checked++;
    memory[entry->snap_n - 1] = 23;
    if (!memcmp(entry->snap, memory, entry->snap_n)) MDIE("writeback probe: missed CPU write at end of texture");
    checked++;
    wb_snap(entry);
    if (memcmp(entry->snap, memory, entry->snap_n)) MDIE("writeback probe: repeated render kept an old snapshot");
    checked++;
    entry->t.L.size = WB_SNAP_MAX + 1;
    wb_snap(entry);
    if (entry->snap || entry->snap_n) MDIE("writeback probe: oversized target kept a snapshot");
    checked++;
    wb_ent_free(entry); free(memory);
    /* Exercise pool retirement itself: stale GPU renderings must not reach the next owner of its bytes. */
    if (g_wb.n) MDIE("writeback lifetime probe needs an empty table");
    mtl_init();
    size_t page = (size_t)getpagesize();
    uint8_t *backing = mmap(NULL, page * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (backing == MAP_FAILED) MDIE("writeback lifetime probe mmap");
    uintptr_t lo = (uintptr_t)backing + page, hi = lo + page;
    mtl_pool_add((void *)lo, page);
    const uintptr_t starts[] = {lo - 16, lo + page / 2, hi - 16, lo - 32, hi, hi + 32};
    uint64_t keys[6];
    for (unsigned i = 0; i < 6; i++) {
        wb_ent *e = calloc(1, sizeof *e); if (!e) MDIE("writeback lifetime probe allocation");
        keys[i] = 0xfffffff0ull + i;
        e->t.serial = keys[i]; e->t.mem = (uint8_t *)starts[i]; e->t.L.size = 32;
        nvn_hm_put(&g_wb, &keys[i], e);
    }
    mtl_pool_del((void *)lo);
    if (g_wb.n != 3) MDIE("writeback lifetime probe: wrong survivors after pool retirement");
    for (unsigned i = 0; i < 6; i++) {
        if ((nvn_hm_get(&g_wb, &keys[i]) != NULL) != (i >= 3)) MDIE("writeback lifetime probe: overlap/boundary case %u", i);
        checked++;
    }
    mtl_pool_del((void *)lo);
    if (g_wb.n != 3) MDIE("writeback lifetime probe: repeated retirement changed neighbours");
    checked++;
    dm_gfx_set_flag("writeback", 0);
    if (g_wb.n) MDIE("writeback lifetime probe: disabling retained stale entries");
    checked++;
    dm_gfx_set_flag("writeback", 1);
    if (g_wb.n) MDIE("writeback lifetime probe: re-enabling restored stale entries");
    checked++;
    mtl_finish(); munmap(backing, page * 3);
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    mtl_init();
    tex_t t = {.serial = 0xffffffa9, .d = {.width = 1, .height = 1, .depth = 1, .levels = 1,
        .target = 1, .format = NVN_FORMAT_RGBA32F, .flags = 0x40, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&t.d, &t.L);
    size_t bytes = (t.L.size + getpagesize() - 1) & ~((size_t)getpagesize() - 1);
    uint8_t *mem = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) MDIE("tiny writeback probe mmap");
    pool_t pool = {.mem = mem, .size = bytes, .flags = 0x24}; t.mem = mem; t.pool = &pool;
    mtl_pool_add(mem, bytes); nvn_dirty_add_range(mem, bytes);
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
    d.storageMode = MTLStorageModePrivate; d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> target = [g_dev newTextureWithDescriptor:d]; if (!target) MDIE("tiny writeback probe texture"); res_add(target);
    for (int scenario = 0; scenario < 3; scenario++) {
        dm_guest_write_prepare(mem, bytes); memset(mem, 0, bytes);
        mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
        MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
        rp.colorAttachments[0].texture = target; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, .5, .75, 1);
        rp.renderTargetWidth = rp.renderTargetHeight = 1;
        id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
        botw_tiny_note(&t, (__bridge const void *)target);
        if (scenario == 1) { dm_guest_write_prepare(mem, bytes); ((float *)mem)[0] = .875f; }
        if (scenario == 2) botw_tiny_note(&t, (__bridge const void *)target);   // re-rendering the same serial is coalesced
        mtl_sub_commit(); mtl_finish();
        const float want[4] = {.25f, .5f, .75f, 1};
        for (int c = 0; c < 4; c++) {
            float expected = scenario == 1 ? (c == 0 ? .875f : 0) : want[c];
            if (((float *)mem)[c] != expected) MDIE("tiny writeback probe scenario %d channel %d: %g != %g", scenario, c, ((float *)mem)[c], expected);
            checked++;
        }
        for (size_t i = 16; i < bytes; i++) { if (mem[i]) MDIE("tiny writeback probe wrote padding"); checked++; }
    }
    res_remove(target); nvn_dirty_remove_range(mem); mtl_pool_del(mem); munmap(mem, bytes);

    /* Exercise the public flush entry with the two CPU-read grass-mask layouts. A tiny requested range must make
       its rendered texture coherent; empty/unrelated ranges must not, and a later CPU write must still win. */
    extern void *nvn_slot_fn(const char *name);
    void (*flush)(const NVNmemoryPool *, ptrdiff_t, size_t) = nvn_slot_fn("nvnMemoryPoolFlushMappedRange");
    for (int layout = 0; layout < 2; layout++) {
        unsigned side = layout ? 512 : 256, bpp = layout ? 4 : 2;
        tex_t mask = {.serial = 0xffffffaa + layout, .d = {.width = side, .height = side, .depth = 1, .levels = 1,
            .target = 1, .format = layout ? NVN_FORMAT_RGBA8 : NVN_FORMAT_RG8, .flags = 0x40,
            .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&mask.d, &mask.L);
        size_t span = (mask.L.size + getpagesize() * 2 - 1) & ~((size_t)getpagesize() - 1);
        uint8_t *backing = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (backing == MAP_FAILED) MDIE("mapped flush probe mmap");
        pool_t cached = {.magic = MAGIC('P','O','O','L'), .mem = backing, .size = span, .flags = 0x24};
        mask.mem = backing; mask.pool = &cached;
        mtl_pool_add(backing, span); nvn_dirty_add_range(backing, span);
        MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:layout ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatRG8Unorm width:side height:side mipmapped:NO];
        md.storageMode = MTLStorageModePrivate; md.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        id<MTLTexture> rendered = [g_dev newTextureWithDescriptor:md];
        if (!rendered) MDIE("mapped flush probe texture");
        res_add(rendered); serial_put(mask.serial, rendered);
        for (int scenario = 0; scenario < 3; scenario++) {
            dm_guest_write_prepare(backing, span); memset(backing, 0, span);
            mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
            rp.renderTargetWidth = rp.renderTargetHeight = side;
            id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
            wb_note(&mask); mtl_sub_commit();
            if (scenario == 1) { dm_guest_write_prepare(backing, span); backing[mask.L.size - 1] = 77; }
            if (scenario == 2) {
                flush((const NVNmemoryPool *)&cached, 1, 0);
                flush((const NVNmemoryPool *)&cached, mask.L.size + 8, 2);
                if (backing[1]) MDIE("mapped flush probe wrote back an empty/unrelated range");
                checked++;
            }
            flush((const NVNmemoryPool *)&cached, 1, 2);
            for (size_t i = 0; i < (size_t)side * side; i++) {
                uint8_t want = scenario == 1 ? 0 : 255;
                if (scenario == 1 && i * bpp + 1 == mask.L.size - 1) want = 77;
                if (backing[i * bpp + 1] != want) MDIE("mapped flush probe layout %d scenario %d pixel %zu: %u != %u", layout, scenario, i, backing[i * bpp + 1], want);
                checked++;
            }
            if (scenario == 1 && backing[mask.L.size - 1] != 77) MDIE("mapped flush probe lost a later CPU write");
        }
        if (!layout) {   /* a rendering is written back only into a live pool that holds all of it (wb_target_lock, #764) */
            nvn_dirty_remove_range(backing); mtl_pool_del(backing);
            mtl_pool_add(backing, mask.L.size / 2); nvn_dirty_add_range(backing, span);
            dm_guest_write_prepare(backing, span); memset(backing, 0, span);
            mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
            rp.renderTargetWidth = rp.renderTargetHeight = side;
            id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
            wb_note(&mask); mtl_sub_commit();
            flush((const NVNmemoryPool *)&cached, 1, 2);
            for (size_t i = 0; i < mask.L.size; i++) if (backing[i]) MDIE("mapped flush probe wrote back a texture that runs past its pool (byte %zu)", i);
            checked++;
        }
        mtl_finish(); serial_del(mask.serial); defer_obj_release(rendered);
        nvn_dirty_remove_range(backing); mtl_pool_del(backing); munmap(backing, span);
    }
#endif
    return checked;
}
#else
#ifdef NVN_PROBE_TEXTURE_COPY
/* A GPU copy into a mapped download texture must reach CPU memory after its
   fence, including the render-based scaling/format-conversion paths. */
static int probe_texture_copy_writeback(void) {
    int checked = 0, saved_small = wb_fence_small_on();
    dm_gfx_set_flag("wb_fence_small", 1);
    for (int scenario = 0; scenario < 4; scenario++) {
        unsigned side = scenario == 1 ? 32 : 64;
        tex_t src = {.serial = 0xffffef00 + scenario * 2, .d = {.width = side, .height = side, .depth = 1,
            .levels = 1, .target = 1, .format = scenario == 2 ? NVN_FORMAT_RGBA8 : NVN_FORMAT_RGBA16F,
            .flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        tex_t dst = {.serial = src.serial + 1, .d = {.width = 64, .height = 64, .depth = 1,
            .levels = 1, .target = 1, .format = NVN_FORMAT_RGBA16F, .flags = NVN_TEXTURE_FLAGS_LINEAR,
            .stride = 64 * 8, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&src.d, &src.L); nvn_tex_layout(&dst.d, &dst.L);
        size_t page = (size_t)getpagesize();
        size_t sb = (src.L.size + page - 1) & ~(page - 1), db = ((dst.L.size + page - 1) & ~(page - 1)) + page;
        uint8_t *sm = mmap(NULL, sb, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        uint8_t *dm = mmap(NULL, db, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (sm == MAP_FAILED || dm == MAP_FAILED) MDIE("texture copy writeback probe mmap");
        memset(dm, 0xa5, db); memset(dm, 0x11, dst.L.size);
        pool_t sp = {.magic = MAGIC('P','O','O','L'), .mem = sm, .size = sb, .flags = 0x24};
        pool_t dp = {.magic = MAGIC('P','O','O','L'), .mem = dm, .size = db, .flags = 0x24};
        src.mem = sm; src.pool = &sp; dst.mem = dm; dst.pool = &dp;
        mtl_pool_add(sm, sb); mtl_pool_add(dm, db); nvn_dirty_add_range(sm, sb); nvn_dirty_add_range(dm, db);
        mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
        id<MTLTexture> source = tex_mtl(&src);
        if (!source || !tex_mtl(&dst)) MDIE("texture copy writeback probe textures");
        if (g_blit) { enc_b_end(g_blit); g_blit = nil; }
        MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
        rp.colorAttachments[0].texture = source; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
        rp.renderTargetWidth = rp.renderTargetHeight = side;
        id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en); gpu_owned_mark(src.serial);
        p_copy_t2t copy = {.src = &src, .dst = &dst,
            .sr = {.width = (int)side, .height = (int)side, .depth = 1},
            .dr = {.width = 64, .height = 64, .depth = 1}};
        copy_t2t(&copy);
        if (scenario == 3) { dm_guest_write_prepare(dm, db); ((uint16_t *)dm)[dst.L.size / 2 - 1] = 0x1234; }
        mtl_sub_commit(); mtl_finish(); mtl_wb_fence_done();
        const uint16_t want[4] = {0, 0x3c00, 0, 0x3c00};
        for (size_t i = 0; i < dst.L.size / 2; i++) {
            uint16_t expected = scenario == 3 ? (i == dst.L.size / 2 - 1 ? 0x1234 : 0x1111) : want[i % 4];
            if (((uint16_t *)dm)[i] != expected) MDIE("texture copy writeback scenario %d word %zu: %#x != %#x", scenario, i, ((uint16_t *)dm)[i], expected);
            checked++;
        }
        for (size_t i = dst.L.size; i < db; i++) { if (dm[i] != 0xa5) MDIE("texture copy writeback wrote pool padding"); checked++; }
        serial_del(src.serial); serial_del(dst.serial); mtl_finish();
        nvn_dirty_remove_range(sm); nvn_dirty_remove_range(dm); mtl_pool_del(sm); mtl_pool_del(dm);
        munmap(sm, sb); munmap(dm, db);
    }
    dm_gfx_set_flag("wb_fence_small", saved_small);
    return checked;
}
#endif
#ifdef GAME_SPLR
/* A subrange invalidate may start in the last mip. Replay the same three Metal
   clears both through the submission's staged buffer and through normal readback.
   A neighbouring CPU write on the same page must survive both paths. */
static int splr_probe_mips(void) {
    int checked = 0, saved_stage = splr_wb_stage_on(), saved_small = wb_fence_small_on();
    dm_gfx_set_flag("wb_fence_small", 0);
    for (int stage = 0; stage <= 1; ++stage) {
        splr_wb_stage_set(stage);
        tex_t t = {.serial = 0xffffee10u + stage, .d = {.target = 1, .format = NVN_FORMAT_RGBA8,
            .width = 32, .height = 32, .depth = 1, .levels = 3,
            .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&t.d, &t.L);
        size_t page = getpagesize(), bytes = (t.L.size / page + 1) * page;
        uint8_t *mem = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (mem == MAP_FAILED) MDIE("mip probe allocation");
        pool_t pool = {.magic = MAGIC('P','O','O','L'), .mem = mem, .size = bytes, .flags = 0x24};
        t.mem = mem; t.pool = &pool;
        mtl_pool_add(mem, bytes); nvn_dirty_add_range(mem, bytes);
        mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
        id<MTLTexture> mt = tex_mtl(&t);
        if (!mt || mt.mipmapLevelCount != 3) MDIE("mip probe missing levels");
        if (g_blit) { enc_b_end(g_blit); g_blit = nil; }
        for (unsigned l = 0; l < 3; ++l) {
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = mt; rp.colorAttachments[0].level = l;
            rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(l == 0, l == 1, l == 2, 1);
            rp.renderTargetWidth = rp.renderTargetHeight = 32 >> l;
            id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
        }
        gpu_owned_mark(t.serial); wb_note(&t);
        dm_guest_write_prepare(mem + t.L.size, 1); mem[t.L.size] = 0xa5;
        uint64_t landed = splr_wb_landed;
        mtl_sub_commit(); mtl_finish();
        size_t off = nvn_tex_level_offset(&t.d, 2);
        mtl_pool_invalidate(&pool, off, 0);
        if (mem[0] || !nvn_hm_get(&g_wb, &t.serial)) MDIE("empty invalidation consumed the mip chain");
        mtl_pool_invalidate(&pool, off, 4);
        if (mem[t.L.size] != 0xa5 || splr_wb_landed != landed + stage) MDIE("mip guard or staging mismatch");
        for (unsigned l = 0; l < 3; ++l) {
            uint8_t linear[32 * 32 * 4]; size_t w = 32 >> l;
            if (nvn_deswizzle(&t.d, l, 0, mem, linear, w * 4)) MDIE("mip probe deswizzle");
            for (size_t i = 0; i < w*w*4; ++i) {
                if (linear[i] != ((i % 4 == l || i % 4 == 3) ? 255 : 0)) MDIE("mip %u byte %zu mismatch (stage %d)", l, i, stage);
                checked++;
            }
        }
        serial_del(t.serial); mtl_finish();
        nvn_dirty_remove_range(mem); mtl_pool_del(mem); munmap(mem, bytes);
    }
    splr_wb_stage_set(saved_stage); dm_gfx_set_flag("wb_fence_small", saved_small);
    return checked;
}
#endif

/* A pool that ends while a rendering into it is on its way back (nvn_wb_target.inc). Its memory is the game's heap's
   again: a new pool at the same address is somebody else's, and without one the bytes may not even be readable. Each
   way a rendering comes back is run with the pool left alone (it has to land), with a new pool in its place, and with
   the memory gone. The write-back at an invalidate has taken its record out of g_wb by then, so mtl_pool_del cannot
   drop it; the ones that land on completion have no record there at all.
   TOTK_PROBE_WB_CASE=<way * 3 + fate> runs a single one. */
typedef struct { tex_t t; pool_t pool; uint8_t *mem; size_t span; id<MTLTexture> target; } probe_wb_case;
enum { PROBE_POOL_STAYS, PROBE_POOL_REPLACED, PROBE_POOL_GONE, PROBE_POOL_FATES };
static const char *const probe_wb_fate[] = {"kept", "replaced", "gone"};
static int probe_wb_runs(int way, int fate) {
    const char *only = getenv("TOTK_PROBE_WB_CASE");
    return !only || atoi(only) == way * PROBE_POOL_FATES + fate;
}
static void probe_wb_open(probe_wb_case *c, uint64_t serial, unsigned side, uint32_t format, MTLPixelFormat pixels) {
    size_t page = (size_t)getpagesize();
    c->t = (tex_t){.serial = serial, .d = {.width = side, .height = side, .depth = 1, .levels = 1, .target = 1, .format = format,
        .flags = 0x40, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&c->t.d, &c->t.L);
    c->span = (c->t.L.size + page - 1) & ~(page - 1);
    c->mem = mmap(NULL, c->span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (c->mem == MAP_FAILED) MDIE("ended pool probe mmap");
    c->pool = (pool_t){.magic = MAGIC('P','O','O','L'), .mem = c->mem, .size = c->span, .flags = 0x24};
    c->t.mem = c->mem; c->t.pool = &c->pool;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:pixels width:side height:side mipmapped:NO];
    d.storageMode = MTLStorageModePrivate; d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    c->target = [g_dev newTextureWithDescriptor:d]; if (!c->target) MDIE("ended pool probe texture");
    res_add(c->target); serial_put(serial, c->target);
}
static void probe_wb_pool(probe_wb_case *c, int live) {   // as nvnMemoryPoolInitialize and nvnMemoryPoolFinalize
    if (live) { mtl_pool_add(c->mem, c->span); nvn_dirty_add_range(c->mem, c->span); }
    else { nvn_dirty_remove_range(c->mem); mtl_pool_del(c->mem); }
}
static void probe_wb_clear(probe_wb_case *c) {   // a new submission renders 1.0 into every channel
    dm_guest_write_prepare(c->mem, c->span); memset(c->mem, 0, c->span);
    mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = c->target; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore; rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 1, 1, 1);
    rp.renderTargetWidth = rp.renderTargetHeight = c->t.d.width;
    id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
}
static void probe_wb_end_pool(probe_wb_case *c, int fate) {
    if (fate == PROBE_POOL_STAYS) return;
    probe_wb_pool(c, 0);
    if (fate == PROBE_POOL_REPLACED) probe_wb_pool(c, 1);
    else if (mprotect(c->mem, c->span, PROT_NONE)) MDIE("ended pool probe mprotect");
}
static int probe_wb_landed(probe_wb_case *c, int fate, const char *what) {
    if (fate == PROBE_POOL_GONE && mprotect(c->mem, c->span, PROT_READ | PROT_WRITE)) MDIE("ended pool probe mprotect");
    size_t written = 0;
    for (size_t i = 0; i < c->t.L.size; i++) written += c->mem[i] != 0;
    size_t pixel = c->t.d.format == NVN_FORMAT_RGBA32F ? 8 : 4;   // the bytes of (1, 1, 1, 1) that are not 0: 1.0f has two
    size_t want = fate == PROBE_POOL_STAYS ? (size_t)c->t.d.width * c->t.d.height * pixel : 0;
    if (written != want) MDIE("%s, pool %s: %zu bytes of the rendering in its memory, not %zu", what, probe_wb_fate[fate], written, want);
    if (fate != PROBE_POOL_GONE) probe_wb_pool(c, 0);
    return 1;
}
static void probe_wb_close(probe_wb_case *c) {
    mtl_finish(); serial_del(c->t.serial); defer_obj_release(c->target); c->target = nil; munmap(c->mem, c->span);
}
static int probe_writeback_ended_pool(void) {
    static const struct { const char *what; unsigned side; } sizes[] = {
        {"written back from the submission's own copy", 16}, {"read back at the invalidate", 512}};
    int checked = 0;
    for (unsigned s = 0; s < sizeof sizes / sizeof *sizes; s++) {
        probe_wb_case c; probe_wb_open(&c, 0xffffed00u + s, sizes[s].side, NVN_FORMAT_RGBA8, MTLPixelFormatRGBA8Unorm);
        for (int fate = 0; fate < PROBE_POOL_FATES; fate++) {
            if (!probe_wb_runs((int)s, fate)) continue;
            probe_wb_pool(&c, 1); probe_wb_clear(&c); wb_note(&c.t); mtl_sub_commit();
            pthread_mutex_lock(&g_smu);   // mtl_pool_invalidate up to its write
            wb_ent *e = nvn_hm_get(&g_wb, &c.t.serial); if (e) nvn_hm_del(&g_wb, &c.t.serial);
            pthread_mutex_unlock(&g_smu);
            if (!e) MDIE("%s: the rendering was not noted", sizes[s].what);
            probe_wb_end_pool(&c, fate);
            wb_write_list(&e, 1, 0);
            checked += probe_wb_landed(&c, fate, sizes[s].what);
        }
        probe_wb_close(&c);
    }
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    static const struct { const char *what; unsigned side; int learned; } landings[] = {
        {"a tiny target landing on completion", 1, 0}, {"a learned mask landing on completion", 512, 1},
        {"a learned mask under a page landing on completion", 16, 1}};
    for (unsigned s = 0; s < sizeof landings / sizeof *landings; s++) {
        const char *what = landings[s].what; int learned = landings[s].learned;
        probe_wb_case c; probe_wb_open(&c, 0xffffed10u + s, landings[s].side, learned ? NVN_FORMAT_RGBA8 : NVN_FORMAT_RGBA32F,
                                       learned ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatRGBA32Float);
        for (int k = 0; learned && k < LATE_LEARN; k++) late_count(c.t.serial);
        if (learned && late_ring(c.t.serial) < 0) MDIE("%s: not learned", what);
        for (int fate = 0; fate < PROBE_POOL_FATES; fate++) {
            if (!probe_wb_runs(2 + (int)s, fate)) continue;
            probe_wb_pool(&c, 1); probe_wb_clear(&c);
            if (learned) wb_note(&c.t); else botw_tiny_note(&c.t, (__bridge const void *)c.target);
            probe_wb_end_pool(&c, fate);
            mtl_sub_commit(); mtl_finish();   // the commit blocks have run
            checked += probe_wb_landed(&c, fate, what);
        }
        probe_wb_close(&c);
    }
#endif
    return checked;
}

/* Production write-back regression: fake-shared pages must not discard a terrain normal map; the CPU's own changes
   must still win. BotW additionally exercises the tiny-target completion path on real GPU clears, without an invalidate,
   and the grass masks that land on completion once learned.
   No game data. Included after the production helpers, as the sampler-border and texel-region probes are. */
int mtl_probe_writeback(void) {
    int checked = 0;
    wb_ent *entry = calloc(1, sizeof *entry);
    uint8_t *memory = calloc(1, 512 * 1024);
    if (!entry || !memory) MDIE("writeback probe allocation");
    entry->t.mem = memory; entry->t.L.size = 214528;   // independently sized 260x260 RG8 mip chain
    wb_snap(entry);
    if (!entry->snap || entry->snap_n != entry->t.L.size) MDIE("terrain writeback probe: no exact snapshot");
    checked++;
    memory[entry->snap_n + 7] = 42;
    if (memcmp(entry->snap, memory, entry->snap_n)) MDIE("writeback probe: neighbour affected snapshot");
    checked++;
    memory[entry->snap_n - 1] = 23;
    if (!memcmp(entry->snap, memory, entry->snap_n)) MDIE("writeback probe: missed CPU write at end of texture");
    checked++;
    wb_snap(entry);
    if (memcmp(entry->snap, memory, entry->snap_n)) MDIE("writeback probe: repeated render kept an old snapshot");
    checked++;
    entry->t.L.size = WB_SNAP_MAX + 1;
    wb_snap(entry);
    if (entry->snap || entry->snap_n) MDIE("writeback probe: oversized target kept a snapshot");
    checked++;
    wb_ent_free(entry); free(memory);
    /* Exercise pool retirement itself: stale GPU renderings must not reach the next owner of its bytes. */
    if (g_wb.n) MDIE("writeback lifetime probe needs an empty table");
    mtl_init();
    size_t page = (size_t)getpagesize();
    uint8_t *backing = mmap(NULL, page * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (backing == MAP_FAILED) MDIE("writeback lifetime probe mmap");
    uintptr_t lo = (uintptr_t)backing + page, hi = lo + page;
    mtl_pool_add((void *)lo, page);
    const uintptr_t starts[] = {lo - 16, lo + page / 2, hi - 16, lo - 32, hi, hi + 32};
    uint64_t keys[6];
    for (unsigned i = 0; i < 6; i++) {
        wb_ent *e = calloc(1, sizeof *e); if (!e) MDIE("writeback lifetime probe allocation");
        keys[i] = 0xfffffff0ull + i;
        e->t.serial = keys[i]; e->t.mem = (uint8_t *)starts[i]; e->t.L.size = 32;
        nvn_hm_put(&g_wb, &keys[i], e);
    }
    mtl_pool_del((void *)lo);
    if (g_wb.n != 3) MDIE("writeback lifetime probe: wrong survivors after pool retirement");
    for (unsigned i = 0; i < 6; i++) {
        if ((nvn_hm_get(&g_wb, &keys[i]) != NULL) != (i >= 3)) MDIE("writeback lifetime probe: overlap/boundary case %u", i);
        checked++;
    }
    mtl_pool_del((void *)lo);
    if (g_wb.n != 3) MDIE("writeback lifetime probe: repeated retirement changed neighbours");
    checked++;
    dm_gfx_set_flag("writeback", 0);
    if (g_wb.n) MDIE("writeback lifetime probe: disabling retained stale entries");
    checked++;
    dm_gfx_set_flag("writeback", 1);
    if (g_wb.n) MDIE("writeback lifetime probe: re-enabling restored stale entries");
    checked++;
    mtl_finish(); munmap(backing, page * 3);
    checked += probe_writeback_ended_pool();
#ifdef NVN_PROBE_TEXTURE_COPY
    checked += probe_texture_copy_writeback();
#endif
#ifdef GAME_SPLR
    checked += splr_probe_mips();
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    mtl_init();
    tex_t t = {.serial = 0xffffffa9, .d = {.width = 1, .height = 1, .depth = 1, .levels = 1,
        .target = 1, .format = NVN_FORMAT_RGBA32F, .flags = 0x40, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&t.d, &t.L);
    size_t bytes = (t.L.size + getpagesize() - 1) & ~((size_t)getpagesize() - 1);
    uint8_t *mem = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) MDIE("tiny writeback probe mmap");
    pool_t pool = {.mem = mem, .size = bytes, .flags = 0x24}; t.mem = mem; t.pool = &pool;
    mtl_pool_add(mem, bytes); nvn_dirty_add_range(mem, bytes);
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
    d.storageMode = MTLStorageModePrivate; d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> target = [g_dev newTextureWithDescriptor:d]; if (!target) MDIE("tiny writeback probe texture"); res_add(target);
    for (int scenario = 0; scenario < 3; scenario++) {
        dm_guest_write_prepare(mem, bytes); memset(mem, 0, bytes);
        mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
        MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
        rp.colorAttachments[0].texture = target; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, .5, .75, 1);
        rp.renderTargetWidth = rp.renderTargetHeight = 1;
        id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
        botw_tiny_note(&t, (__bridge const void *)target);
        if (scenario == 1) { dm_guest_write_prepare(mem, bytes); ((float *)mem)[0] = .875f; }
        if (scenario == 2) botw_tiny_note(&t, (__bridge const void *)target);   // re-rendering the same serial is coalesced
        mtl_sub_commit(); mtl_finish();
        const float want[4] = {.25f, .5f, .75f, 1};
        for (int c = 0; c < 4; c++) {
            float expected = scenario == 1 ? (c == 0 ? .875f : 0) : want[c];
            if (((float *)mem)[c] != expected) MDIE("tiny writeback probe scenario %d channel %d: %g != %g", scenario, c, ((float *)mem)[c], expected);
            checked++;
        }
        for (size_t i = 16; i < bytes; i++) { if (mem[i]) MDIE("tiny writeback probe wrote padding"); checked++; }
    }
    res_remove(target); nvn_dirty_remove_range(mem); mtl_pool_del(mem); munmap(mem, bytes);

    /* Exercise the public flush entry with the two CPU-read grass-mask layouts. A tiny requested range must make
       its rendered texture coherent; empty/unrelated ranges must not, and a later CPU write must still win. */
    extern void *nvn_slot_fn(const char *name);
    void (*flush)(const NVNmemoryPool *, ptrdiff_t, size_t) = nvn_slot_fn("nvnMemoryPoolFlushMappedRange");
    for (int layout = 0; layout < 2; layout++) {
        unsigned side = layout ? 512 : 256, bpp = layout ? 4 : 2;
        tex_t mask = {.serial = 0xffffffaa + layout, .d = {.width = side, .height = side, .depth = 1, .levels = 1,
            .target = 1, .format = layout ? NVN_FORMAT_RGBA8 : NVN_FORMAT_RG8, .flags = 0x40,
            .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&mask.d, &mask.L);
        size_t span = (mask.L.size + getpagesize() * 2 - 1) & ~((size_t)getpagesize() - 1);
        uint8_t *backing = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (backing == MAP_FAILED) MDIE("mapped flush probe mmap");
        pool_t cached = {.magic = MAGIC('P','O','O','L'), .mem = backing, .size = span, .flags = 0x24};
        mask.mem = backing; mask.pool = &cached;
        mtl_pool_add(backing, span); nvn_dirty_add_range(backing, span);
        MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:layout ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatRG8Unorm width:side height:side mipmapped:NO];
        md.storageMode = MTLStorageModePrivate; md.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        id<MTLTexture> rendered = [g_dev newTextureWithDescriptor:md];
        if (!rendered) MDIE("mapped flush probe texture");
        res_add(rendered); serial_put(mask.serial, rendered);
        for (int scenario = 0; scenario < 3; scenario++) {
            dm_guest_write_prepare(backing, span); memset(backing, 0, span);
            mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
            rp.renderTargetWidth = rp.renderTargetHeight = side;
            id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
            wb_note(&mask); mtl_sub_commit();
            if (scenario == 1) { dm_guest_write_prepare(backing, span); backing[mask.L.size - 1] = 77; }
            if (scenario == 2) {
                flush((const NVNmemoryPool *)&cached, 1, 0);
                flush((const NVNmemoryPool *)&cached, mask.L.size + 8, 2);
                if (backing[1]) MDIE("mapped flush probe wrote back an empty/unrelated range");
                checked++;
            }
            flush((const NVNmemoryPool *)&cached, 1, 2);
            for (size_t i = 0; i < (size_t)side * side; i++) {
                uint8_t want = scenario == 1 ? 0 : 255;
                if (scenario == 1 && i * bpp + 1 == mask.L.size - 1) want = 77;
                if (backing[i * bpp + 1] != want) MDIE("mapped flush probe layout %d scenario %d pixel %zu: %u != %u", layout, scenario, i, backing[i * bpp + 1], want);
                checked++;
            }
            if (scenario == 1 && backing[mask.L.size - 1] != 77) MDIE("mapped flush probe lost a later CPU write");
        }
        if (!layout) {   /* a rendering is written back only into a live pool that holds all of it (wb_target_lock, #764) */
            nvn_dirty_remove_range(backing); mtl_pool_del(backing);
            mtl_pool_add(backing, mask.L.size / 2); nvn_dirty_add_range(backing, span);
            dm_guest_write_prepare(backing, span); memset(backing, 0, span);
            mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
            rp.renderTargetWidth = rp.renderTargetHeight = side;
            id<MTLRenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
            wb_note(&mask); mtl_sub_commit();
            flush((const NVNmemoryPool *)&cached, 1, 2);
            for (size_t i = 0; i < mask.L.size; i++) if (backing[i]) MDIE("mapped flush probe wrote back a texture that runs past its pool (byte %zu)", i);
            checked++;
        }
        if (layout) {   /* Grass masks landing on completion (botw_late_*): once learned, the flush frees the record without waiting and
                           the submission's completion writes the rendering. As in the game, the mask starts 4 KiB into a page, so its
                           first and last pages hold neighbour bytes the CPU writes; only its own bytes count there. */
            size_t off = 4096; uint8_t *lm = backing + off; size_t pg = (size_t)getpagesize();
            mask.mem = lm;
            for (int k = 0; k < LATE_LEARN; k++) late_count(mask.serial);
            if (late_ring(mask.serial) < 0) MDIE("late write-back probe: the mask was not learned");
            checked++;
            for (int scenario = 0; scenario < 4; scenario++) {   /* 0 plain, 1 neighbours on the edge pages written, 2 an own byte on an edge page, 3 an own byte on a full page */
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
                MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
                rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
                rp.renderTargetWidth = rp.renderTargetHeight = side;
                id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
                wb_note(&mask);   /* the CPU writes below come after the rendering and before its submission can complete */
                size_t own = scenario == 2 ? 1 : scenario == 3 ? pg * 4 + 1 : 0;
                if (scenario == 1) { dm_guest_write_prepare(backing, 1); backing[0] = 11; dm_guest_write_prepare(lm + mask.L.size + 5, 1); lm[mask.L.size + 5] = 12; }
                if (own) { dm_guest_write_prepare(lm + own, 1); lm[own] = 77; }
                mtl_sub_commit();
                uint64_t freed = atomic_load(&g_late_freed);
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                if (atomic_load(&g_late_freed) != freed + 1) MDIE("late write-back probe scenario %d: the flush did not hand the rendering to its completion", scenario);
                mtl_finish();   /* the commit blocks have run */
                for (size_t i = 0; i < (size_t)side * side; i++) {
                    uint8_t want = own ? (i * bpp + 1 == own ? 77 : 0) : 255;
                    if (lm[i * bpp + 1] != want) MDIE("late write-back probe scenario %d pixel %zu: %u != %u", scenario, i, lm[i * bpp + 1], want);
                    checked++;
                }
                if (own && lm[own] != 77) MDIE("late write-back probe scenario %d lost the CPU's own write", scenario);
                if (scenario == 1 && (backing[0] != 11 || lm[mask.L.size + 5] != 12)) MDIE("late write-back probe overwrote a neighbour byte");
                checked++;
            }
            {   /* a learned mask that no live pool holds whole is not written (wb_target_lock, #764) */
                nvn_dirty_remove_range(backing); mtl_pool_del(backing);
                mtl_pool_add(backing, off + mask.L.size / 2); nvn_dirty_add_range(backing, span);
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
                MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
                rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
                rp.renderTargetWidth = rp.renderTargetHeight = side;
                id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
                wb_note(&mask); mtl_sub_commit();
                uint64_t freed = atomic_load(&g_late_freed), gone = atomic_load(&g_wb_pool_gone);
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                if (atomic_load(&g_late_freed) != freed + 1) MDIE("late write-back probe: the flush did not hand the rendering to its completion (short pool)");
                mtl_finish();
                for (size_t i = 0; i < mask.L.size; i++) if (lm[i]) MDIE("late write-back probe wrote a mask that runs past its pool (byte %zu)", i);
                if (atomic_load(&g_wb_pool_gone) != gone + 1) MDIE("late write-back probe: the refused landing was not counted");
                checked++;
                nvn_dirty_remove_range(backing); mtl_pool_del(backing); mtl_pool_add(backing, span); nvn_dirty_add_range(backing, span);
            }
            {   /* Cross-frame two-color FlushMappedRange -> InvalidateMappedRange in-flight check:
                   Frame 1 renders green=64 and lands. Frame 2 renders green=192, FlushMappedRange unlinks g_wb
                   without waiting, then mtl_pool_invalidate (nvnMemoryPoolInvalidateMappedRange) locates and
                   awaits the unlinked in-flight late job via botw_late_wait_range without needing mtl_finish(). */
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                /* Frame 1: solid green=64 */
                mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
                MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
                rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 64.0 / 255.0, 0, 1);
                rp.renderTargetWidth = rp.renderTargetHeight = side;
                id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
                wb_note(&mask); mtl_sub_commit();
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                mtl_finish();
                for (size_t i = 0; i < (size_t)side * side; i++) {
                    if (lm[i * bpp + 1] != 64) MDIE("cross-frame probe Frame 1 pixel %zu: %u != 64", i, lm[i * bpp + 1]);
                    checked++;
                }
                /* Frame 2: solid green=192; FlushMappedRange unlinks g_wb, then explicit mtl_pool_invalidate awaits it. */
                rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 192.0 / 255.0, 0, 1);
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                id<MTL4RenderCommandEncoder> en2 = enc_r_begin(rp); enc_r_end(en2);
                wb_note(&mask); mtl_sub_commit();
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                mtl_pool_invalidate(&cached, off + 1, 2);
                for (size_t i = 0; i < (size_t)side * side; i++) {
                    if (lm[i * bpp + 1] != 192) MDIE("cross-frame InvalidateMappedRange pixel %zu: %u != 192 (torn or stale)", i, lm[i * bpp + 1]);
                    checked++;
                }
            }
            {   /* Render-alias generation safety (interleaved Frame F / F+1 on same memory), real tex_mtl sampling,
                   and immediate alias removal on GPU-copy cancellation. */
                MTLTextureDescriptor *md2 = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:side height:side mipmapped:NO];
                md2.storageMode = MTLStorageModePrivate; md2.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                id<MTLTexture> rendered2 = [g_dev newTextureWithDescriptor:md2];
                if (!rendered2) MDIE("render-alias probe texture 2");
                res_add(rendered2);
                tex_t mask2 = mask; mask2.serial = mask.serial + 2;
                serial_put(mask2.serial, rendered2);
                tex_t sampled = mask; sampled.serial = mask.serial + 0x100;
                uint64_t gen0 = botw_wb_gen();

                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                /* Frame F renders into mask (rendered). */
                mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
                MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
                rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
                rp.renderTargetWidth = rp.renderTargetHeight = side;
                id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
                wb_note(&mask);
                if (botw_render_alias(&sampled, (__bridge const void *)rendered) != (__bridge void *)rendered)
                    MDIE("render-alias probe: sampled object did not alias Frame F rendering");
                if (botw_render_alias(&mask, (__bridge const void *)rendered) != NULL)
                    MDIE("render-alias probe: same serial aliased itself");
                mtl_sub_commit();
                flush((const NVNmemoryPool *)&cached, off + 1, 2);   // hands Frame F to completion (do NOT mtl_finish yet)

                /* Frame F+1 renders into mask2 (rendered2) over the SAME memory BEFORE Frame F finishes! */
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                rp.colorAttachments[0].texture = rendered2;
                id<MTL4RenderCommandEncoder> en_next = enc_r_begin(rp); enc_r_end(en_next);
                wb_note(&mask2);
                /* Let Frame F's late_land complete now; Frame F+1 is NOT yet committed/landed! */
                mtl_finish();
                /* Frame F completing MUST advance wb_gen AND MUST NOT delete Frame F+1's newer alias! */
                if (!botw_wb_newer(mask.mem, gen0)) MDIE("render-alias probe: Frame F landing did not advance wb generation");
                if (botw_render_alias(&sampled, (__bridge const void *)rendered) != (__bridge void *)rendered2)
                    MDIE("render-alias probe: Frame F completion deleted Frame F+1 newer alias");
                /* Exercise real texture lookup (tex_mtl -> NvPkg -> BOTW_PKG_RENDER_ALIAS) sampling Frame F+1. */
                id<MTLTexture> resolved = tex_mtl(&sampled);
                if (resolved != rendered2) MDIE("render-alias probe: real tex_mtl(&sampled) did not resolve to Frame F+1 texture");
                checked += 5;

                /* GPU copy over mask2's memory supersedes Frame F+1 and MUST drop its alias immediately. */
                id<MTLBuffer> copy_buf = [g_dev newBufferWithBytesNoCopy:backing length:span options:MTLResourceStorageModeShared deallocator:nil];
                if (!copy_buf) MDIE("gpu-copy-supersedes probe buffer");
                botw_gpu_copy_supersedes((__bridge const void *)copy_buf, off, mask.L.size);
                if (botw_render_alias(&sampled, (__bridge const void *)rendered) != NULL)
                    MDIE("render-alias probe: canceled Frame F+1 alias remained active after GPU copy");
                mtl_sub_commit(); mtl_finish();
                checked++;

                /* Full-cover GPU copy over a learned late-slot render prevents landing from overwriting copy bytes. */
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                rp.colorAttachments[0].texture = rendered;
                id<MTL4RenderCommandEncoder> en_full = enc_r_begin(rp); enc_r_end(en_full);
                wb_note(&mask);
                botw_gpu_copy_supersedes((__bridge const void *)copy_buf, off, mask.L.size);
                mtl_sub_commit(); mtl_finish();
                for (size_t i = 0; i < mask.L.size; i++) if (lm[i]) MDIE("full-cover gpu-copy-supersedes overwrote byte %zu", i);
                checked++;

                /* Partial-range GPU copy over first half [0, half) via production mtl_sub_copy preserves first half
                   AND lands uncovered second half with zero heap allocation in wb_rows_write_masked! */
                size_t half = mask.L.size / 2;
                size_t src_span = (half + pg - 1) & ~(pg - 1);
                uint8_t *copy_src = mmap(NULL, src_span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
                if (copy_src == MAP_FAILED) MDIE("partial gpu-copy src mmap");
                mtl_pool_add(copy_src, src_span); nvn_dirty_add_range(copy_src, src_span);
                dm_guest_write_prepare(copy_src, src_span); memset(copy_src, 0x33, half);
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                rp.colorAttachments[0].texture = rendered;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
                id<MTL4RenderCommandEncoder> en_part = enc_r_begin(rp); enc_r_end(en_part);
                wb_note(&mask);
                /* Production mtl_sub_copy (OP_COPY_B2B path) writing 0x33 into the first half of lm. */
                mtl_sub_copy((uint64_t)(uintptr_t)copy_src, (uint64_t)(uintptr_t)lm, half);
                mtl_sub_commit();
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                mtl_finish();
                for (size_t i = 0; i < half; i++) {
                    if (lm[i] != 0x33) MDIE("partial mtl_sub_copy overwrote covered byte %zu: %u != 0x33", i, lm[i]);
                    checked++;
                }
                for (size_t i = half / bpp; i < (size_t)side * side; i++) {
                    if (lm[i * bpp + 1] != 255) MDIE("partial mtl_sub_copy dropped uncovered pixel %zu: %u != 255", i, lm[i * bpp + 1]);
                    checked++;
                }

                /* Lossless >4 disjoint partial-cover ranges via production mtl_sub_copy:
                   [0,4), [8,12), [16,20), [24,28), [32,36) MUST preserve every uncovered gap including [28,32)! */
                dm_guest_write_prepare(copy_src, 64); memset(copy_src, 0x5A, 64);
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                rp.colorAttachments[0].texture = rendered;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
                id<MTL4RenderCommandEncoder> en_5rng = enc_r_begin(rp); enc_r_end(en_5rng);
                wb_note(&mask);
                const size_t rng5[5][2] = {{0, 4}, {8, 12}, {16, 20}, {24, 28}, {32, 36}};
                for (int ri = 0; ri < 5; ri++)
                    mtl_sub_copy((uint64_t)(uintptr_t)copy_src, (uint64_t)(uintptr_t)(lm + rng5[ri][0]), rng5[ri][1] - rng5[ri][0]);
                mtl_sub_commit();
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                mtl_finish();
                for (size_t b = 0; b < 40; b++) {
                    int covered = (b < 4) || (b >= 8 && b < 12) || (b >= 16 && b < 20) || (b >= 24 && b < 28) || (b >= 32 && b < 36);
                    if (covered) {
                        if (lm[b] != 0x5A) MDIE("5-range partial copy overwrote covered byte %zu: %u != 0x5A", b, lm[b]);
                    } else if ((b % 4) == 1) {
                        if (lm[b] != 255) MDIE("5-range partial copy lost uncovered gap byte %zu (e.g. [28,32)): %u != 255", b, lm[b]);
                    }
                    checked++;
                }

                /* Strided copy_t2b via production copy_t2b entry: 4x4 RGBA8 (packed_row=16) copied with row_stride=64
                   MUST preserve written [y*64, y*64+16) red pixels AND MUST NOT cancel unwritten inter-row padding [y*64+16, y*64+64)! */
                tex_t tsrc = {.serial = 0xffffffad, .d = {.width = 4, .height = 4, .depth = 1, .levels = 1,
                    .target = 1, .format = NVN_FORMAT_RGBA8, .flags = 0x40,
                    .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
                nvn_tex_layout(&tsrc.d, &tsrc.L);
                MTLTextureDescriptor *sd4 = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:4 height:4 mipmapped:NO];
                sd4.storageMode = MTLStorageModePrivate; sd4.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                id<MTLTexture> tsrc_mtl = [g_dev newTextureWithDescriptor:sd4];
                if (!tsrc_mtl) MDIE("strided copy_t2b source texture");
                res_add(tsrc_mtl); serial_put(tsrc.serial, tsrc_mtl);
                dm_guest_write_prepare(backing, span); memset(backing, 0, span);
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                /* Render red (255,0,0,255) into 4x4 tsrc and green (0,255,0,255) into 512x512 mask. */
                MTL4RenderPassDescriptor *rp_red = [MTL4RenderPassDescriptor new];
                rp_red.colorAttachments[0].texture = tsrc_mtl; rp_red.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp_red.colorAttachments[0].storeAction = MTLStoreActionStore;
                rp_red.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
                rp_red.renderTargetWidth = rp_red.renderTargetHeight = 4;
                id<MTL4RenderCommandEncoder> en_red = enc_r_begin(rp_red); enc_r_end(en_red);
                rp.colorAttachments[0].texture = rendered;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
                id<MTL4RenderCommandEncoder> en_str = enc_r_begin(rp); enc_r_end(en_str);
                wb_note(&mask);
                /* Production copy_t2b with row_stride=64 (> packed_row=16) into lm. */
                uint32_t saved_cs = S.copy_stride, saved_cis = S.copy_image_stride;
                S.copy_stride = 64; S.copy_image_stride = 0;
                p_copy_b2t t2b_cmd = {.src = (uint64_t)(uintptr_t)lm, .tex = &tsrc, .r = {.xoffset = 0, .yoffset = 0, .zoffset = 0, .width = 4, .height = 4, .depth = 1}};
                copy_t2b(&t2b_cmd);
                S.copy_stride = saved_cs; S.copy_image_stride = saved_cis;
                mtl_sub_commit();
                flush((const NVNmemoryPool *)&cached, off + 1, 2);
                mtl_finish();
                for (size_t row_y = 0; row_y < 4; row_y++) {
                    size_t rbase = row_y * 64;
                    for (size_t bx = 0; bx < 16; bx += 4) {
                        if (lm[rbase + bx] != 255 || lm[rbase + bx + 1] != 0)
                            MDIE("strided copy_t2b overwrote written red pixel row %zu x %zu: (%u,%u)", row_y, bx, lm[rbase + bx], lm[rbase + bx + 1]);
                        checked++;
                    }
                    for (size_t bx = 16; bx < 64; bx += 4) {
                        if (lm[rbase + bx] != 0 || lm[rbase + bx + 1] != 255)
                            MDIE("strided copy_t2b canceled unwritten inter-row padding row %zu x %zu: (%u,%u)", row_y, bx, lm[rbase + bx], lm[rbase + bx + 1]);
                        checked++;
                    }
                }
                serial_del(tsrc.serial); res_remove(tsrc_mtl); defer_obj_release(tsrc_mtl);

                /* Tiny render + same-submission production mtl_sub_copy of zeros: stale tiny color MUST NOT overwrite zeros. */
                dm_guest_write_prepare(copy_src, 64); memset(copy_src, 0, 64);
                tex_t tiny2 = {.serial = 0xffffffac, .d = {.width = 1, .height = 1, .depth = 1, .levels = 1,
                    .target = 1, .format = NVN_FORMAT_RGBA32F, .flags = 0x40,
                    .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
                nvn_tex_layout(&tiny2.d, &tiny2.L);
                tiny2.mem = lm; tiny2.pool = &cached;
                MTLTextureDescriptor *td2 = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
                td2.storageMode = MTLStorageModePrivate; td2.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                id<MTLTexture> ttex2 = [g_dev newTextureWithDescriptor:td2];
                if (!ttex2) MDIE("tiny supersede probe texture");
                res_add(ttex2);
                dm_guest_write_prepare(backing, span); memset(lm, 0, tiny2.L.size);
                mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
                MTL4RenderPassDescriptor *trp2 = [MTL4RenderPassDescriptor new];
                trp2.colorAttachments[0].texture = ttex2; trp2.colorAttachments[0].loadAction = MTLLoadActionClear;
                trp2.colorAttachments[0].storeAction = MTLStoreActionStore;
                trp2.colorAttachments[0].clearColor = MTLClearColorMake(.25, .5, .75, 1);
                trp2.renderTargetWidth = trp2.renderTargetHeight = 1;
                id<MTL4RenderCommandEncoder> ten2 = enc_r_begin(trp2); enc_r_end(ten2);
                botw_tiny_note(&tiny2, (__bridge const void *)ttex2);
                /* Production mtl_sub_copy of zeros back over tiny2's address: MUST cancel tiny2! */
                mtl_sub_copy((uint64_t)(uintptr_t)copy_src, (uint64_t)(uintptr_t)lm, tiny2.L.size);
                mtl_sub_commit(); mtl_finish();
                for (int c = 0; c < 4; c++) {
                    if (((float *)lm)[c] != 0.0f) MDIE("tiny mtl_sub_copy overwrote zero channel %d with %g", c, ((float *)lm)[c]);
                    checked++;
                }
                res_remove(ttex2);
                nvn_dirty_remove_range(copy_src); mtl_pool_del(copy_src); munmap(copy_src, src_span);
                serial_del(sampled.serial); serial_del(mask2.serial); defer_obj_release(rendered2); mtl_finish();
            }
            mask.mem = backing;
        }
        mtl_finish(); serial_del(mask.serial); defer_obj_release(rendered);
        nvn_dirty_remove_range(backing); mtl_pool_del(backing); munmap(backing, span);
    }
#ifdef GAME_BOTW2
    {   /* GAME_BOTW2 recurring small staged target (128x128 RGBA8, 64 KiB <= WB_STAGE_MAX):
           1. Before learning, mtl_pool_invalidate strictly waits and lands green=111 synchronously.
           2. After STAGED_ASYNC_LEARN waits, wb_note pre-reserves late_pending + late_inv_ok,
              mtl_pool_invalidate hands off to completion without GPU wait, preserving edge-page
              neighbours, CPU-newer skip, partial GPU-copy superseding, and render-alias.
           3. A learned tiny target (1x1 RGBA32F) skips duplicate botw_tiny_note queuing. */
        unsigned side = 128, bpp = 4;
        tex_t st = {.serial = 0xffffffb0, .d = {.width = side, .height = side, .depth = 1, .levels = 1,
            .target = 1, .format = NVN_FORMAT_RGBA8, .flags = 0x40,
            .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&st.d, &st.L);
        size_t pg = (size_t)getpagesize(), off = 4096;
        size_t span = (off + st.L.size + pg * 2 - 1) & ~(pg - 1);
        uint8_t *backing = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (backing == MAP_FAILED) MDIE("staged async probe mmap");
        uint8_t *sm = backing + off;
        pool_t pool = {.magic = MAGIC('P','O','O','L'), .mem = backing, .size = span, .flags = 0x24};
        st.mem = sm; st.pool = &pool;
        mtl_pool_add(backing, span); nvn_dirty_add_range(backing, span);
        MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:side height:side mipmapped:NO];
        sd.storageMode = MTLStorageModePrivate; sd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        id<MTLTexture> st_tex = [g_dev newTextureWithDescriptor:sd];
        if (!st_tex) MDIE("staged async probe texture");
        res_add(st_tex); serial_put(st.serial, st_tex);
        op_hdr end = {OP_END, 8};

        /* 1. Unlearned: mtl_pool_invalidate strictly waits and lands green=111 without mtl_finish(). */
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
        rp.colorAttachments[0].texture = st_tex; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 111.0 / 255.0, 0, 1);
        rp.renderTargetWidth = rp.renderTargetHeight = side;
        id<MTL4RenderCommandEncoder> en0 = enc_r_begin(rp); enc_r_end(en0);
        wb_note(&st); mtl_sub_commit();
        mtl_pool_invalidate(&pool, off + 1, 2);
        for (size_t i = 0; i < (size_t)side * side; i++) {
            if (sm[i * bpp + 1] != 111) MDIE("staged async probe unlearned pixel %zu: %u != 111", i, sm[i * bpp + 1]);
            checked++;
        }

        /* 2. Learn staged async invalidate and verify completion handoff, neighbour preservation, and CPU-newer skip. */
        for (int k = 0; k < STAGED_ASYNC_LEARN; k++) botw_staged_async_count(st.serial);
        int sr = late_ring(st.serial);
        if (sr < 0 || !g_late_allow_inv[sr]) MDIE("staged async probe: target was not learned with allow_inv");
        checked++;
        for (int scen = 0; scen < 2; scen++) {   /* 0: neighbour write preserved + green=222 lands; 1: own CPU write=77 wins */
            dm_guest_write_prepare(backing, span); memset(backing, 0, span);
            uint64_t g0 = botw_wb_gen();
            mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
            rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 222.0 / 255.0, 0, 1);
            id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
            wb_note(&st);
            pthread_mutex_lock(&g_smu);
            wb_ent *e = nvn_hm_get(&g_wb, &st.serial);
            int ok_res = e && WB_LATE_PENDING(e) && WB_LATE_INV_OK(e);
            pthread_mutex_unlock(&g_smu);
            if (!ok_res) MDIE("staged async probe scenario %d: wb_note did not reserve late_inv_ok", scen);
            tex_t alias_s = st; alias_s.serial = st.serial + 0x100;
            if (botw_render_alias(&alias_s, (__bridge const void *)st_tex) != (__bridge void *)st_tex)
                MDIE("staged async probe scenario %d: missing render alias", scen);
            if (scen == 0) { dm_guest_write_prepare(backing, 1); backing[0] = 33; dm_guest_write_prepare(sm + st.L.size + 3, 1); sm[st.L.size + 3] = 44; }
            else { dm_guest_write_prepare(sm + 1, 1); sm[1] = 77; }
            mtl_sub_commit();
            uint64_t freed0 = atomic_load(&g_late_freed);
            mtl_pool_invalidate(&pool, off + 1, 2);
            if (atomic_load(&g_late_freed) != freed0 + 1) MDIE("staged async probe scenario %d: invalidate did not hand off", scen);
            mtl_finish();
            for (size_t i = 0; i < (size_t)side * side; i++) {
                uint8_t want = scen == 0 ? 222 : (i == 0 ? 77 : 0);
                if (sm[i * bpp + 1] != want) MDIE("staged async probe scenario %d pixel %zu: %u != %u", scen, i, sm[i * bpp + 1], want);
                checked++;
            }
            if (scen == 0 && (backing[0] != 33 || sm[st.L.size + 3] != 44 || !botw_wb_newer(st.mem, g0)))
                MDIE("staged async probe scenario 0: neighbour or wb_gen mismatch");
            checked++;
        }

        /* 3. Partial GPU copy superseding on learned staged async target. */
        size_t half = st.L.size / 2;
        size_t cspan = (half + pg - 1) & ~(pg - 1);
        uint8_t *csrc = mmap(NULL, cspan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (csrc == MAP_FAILED) MDIE("staged async copy src mmap");
        mtl_pool_add(csrc, cspan); nvn_dirty_add_range(csrc, cspan);
        dm_guest_write_prepare(csrc, cspan); memset(csrc, 0x66, half);
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 222.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_p = enc_r_begin(rp); enc_r_end(en_p);
        wb_note(&st);
        mtl_sub_copy((uint64_t)(uintptr_t)csrc, (uint64_t)(uintptr_t)sm, half);
        mtl_sub_commit();
        mtl_pool_invalidate(&pool, off + 1, 2);
        mtl_finish();
        for (size_t i = 0; i < half; i++) { if (sm[i] != 0x66) MDIE("staged async partial copy overwrote %zu", i); checked++; }
        for (size_t i = half / bpp; i < (size_t)side * side; i++) { if (sm[i * bpp + 1] != 222) MDIE("staged async partial copy dropped %zu", i); checked++; }
        nvn_dirty_remove_range(csrc); mtl_pool_del(csrc); munmap(csrc, cspan);

        /* 4. Learned tiny target (1x1 RGBA32F) skips duplicate botw_tiny_note queuing. */
        tex_t tiny_l = {.serial = 0xffffffb1, .d = {.width = 1, .height = 1, .depth = 1, .levels = 1,
            .target = 1, .format = NVN_FORMAT_RGBA32F, .flags = 0x40,
            .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&tiny_l.d, &tiny_l.L);
        tiny_l.mem = sm; tiny_l.pool = &pool;
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
        td.storageMode = MTLStorageModePrivate; td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        id<MTLTexture> t_tex = [g_dev newTextureWithDescriptor:td];
        if (!t_tex) MDIE("staged async tiny texture");
        res_add(t_tex); serial_put(tiny_l.serial, t_tex);
        for (int k = 0; k < STAGED_ASYNC_LEARN; k++) botw_staged_async_count(tiny_l.serial);
        dm_guest_write_prepare(backing, span); memset(sm, 0, tiny_l.L.size);
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        MTL4RenderPassDescriptor *trp = [MTL4RenderPassDescriptor new];
        trp.colorAttachments[0].texture = t_tex; trp.colorAttachments[0].loadAction = MTLLoadActionClear;
        trp.colorAttachments[0].storeAction = MTLStoreActionStore;
        trp.colorAttachments[0].clearColor = MTLClearColorMake(.25, .5, .75, 1);
        trp.renderTargetWidth = trp.renderTargetHeight = 1;
        id<MTL4RenderCommandEncoder> ten = enc_r_begin(trp); enc_r_end(ten);
        wb_note(&tiny_l);
        if (g_ntiny != 0) MDIE("learned tiny target queued duplicate botw_tiny_note (g_ntiny=%d)", g_ntiny);
        mtl_sub_commit();
        mtl_pool_invalidate(&pool, off, tiny_l.L.size);
        mtl_finish();
        const float twant[4] = {.25f, .5f, .75f, 1.0f};
        for (int c = 0; c < 4; c++) { if (((float *)sm)[c] != twant[c]) MDIE("learned tiny channel %d mismatch", c); checked++; }
        serial_del(tiny_l.serial); defer_obj_release(t_tex);

        mtl_finish(); serial_del(st.serial); defer_obj_release(st_tex);
        nvn_dirty_remove_range(backing); mtl_pool_del(backing); munmap(backing, span);
    }
#endif
#endif
    return checked;
}
#endif
