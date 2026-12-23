/* Included only by nvn_mtl.m. Encode stage (TOTK_RENDER_STREAM=1, runtime `flag render_stream 0|1`): the Metal render
   encoder of every render pass is created, fed and ended by one persistent worker thread ("B"); the replay thread ("A")
   keeps the NVN state, the resource resolution, the argument-block writes, blits, dispatches and commits, and only
   joins B (rs_sync) where it must touch the command buffer itself. 2026-10-16, replacing the 2026-10-16 morning version
   (S017) that handed the encoder over from the 16th draw of a pass, woke the worker with a condition variable at every
   pass and joined it at every pass end: measured replay 4.90 -> 5.28 ms, i.e. the waits cost more than the driver calls
   they moved (analysis/s0a-*).
   - A sees a sentinel object as `g_enc` while B owns a pass; the enc_r_* wrappers turn calls on the sentinel into packets.
   - Packets travel through the single-producer / single-consumer FIFO; draws publish, so B sees whole draws.
   - B spins while packets keep coming and sleeps on a semaphore after RS_SPIN_NS of nothing; A signals it when it
     publishes to a sleeping B (store / fence / load on both sides, so a wake-up cannot be lost).
   - rs_sync() (A) waits until B consumed everything: before any encoder A opens on the command buffer itself, before a
     command buffer is ended / committed, and at the end of the submission. It spins; B is awake by then.
   - Objects: pipeline / depth-stencil states and the pass descriptor are retained for the packet and released by B
     after use (probes build pipeline states that go away right after the pass; the game's live in caches).
   No GPU ordering, resource retirement or uniform snapshot policy changes: B only encodes what A decided, in A's order. */
#include "nvn_encode_fifo.h"
#include <TargetConditionals.h>
#include <sched.h>
#include <dispatch/dispatch.h>

enum {
    RS_PSO, RS_DSS, RS_VIEWPORT, RS_SCISSOR, RS_CULL, RS_WINDING, RS_FILL,
    RS_BIAS, RS_CLIP, RS_STENCIL, RS_BLEND, RS_VISIBILITY, RS_ADDRESS,
    RS_MESH_TABLES, RS_OBJECT_ADDRESS, RS_DRAW_MESH, RS_DRAW_MESH_INDIRECT,
    RS_DRAW, RS_INSTANCED, RS_INDEXED, RS_STORE,
    RS_BEGIN,   /* u[0] = retained MTL4RenderPassDescriptor, u[1] = vertex table, u[2] = fragment table, u[3] = command buffer, u[4] = barrier at start, u[5] = visibility options */
    RS_END,     /* end the encoder (barrier at end if u[0], visibility options u[1]) */
    RS_INDEXED_INDIRECT,   /* u[0] primitive, u[1] index type, u[2] index buffer, u[3] its length, u[4] the indirect record */
    RS_INDIRECT,           /* u[0] primitive, u[1] the indirect record (non-indexed) */
    RS_MESH_TIMESTAMP,     /* bounded diagnostics: heap, entry, render stages */
};
/* B waits (wfe) this long on an empty queue before sleeping on the semaphore. During a replay A never pauses for that long,
   so B sleeps in the frame gap and wakes (~30 us) at the next submission. The waits are wfe / sev, not a hot spin: with a
   hot spin (2 ms yield loop) the visible-mode GPU time rose 8.9 -> 9.3 ms (analysis/rs3v-*, rs4v-* with 200 us): CPU power
   taken from the GPU's budget. TOTK_RS_SPIN_US overrides the 200 us (2026-11-08: Time Profiler showed B on a P-core 85% of
   every OOT frame in this wait while the frame's packets keep arriving under 200 us apart). */
static _Atomic uint64_t g_rs_spin_flag;   // "flag rs_spin_us <µs>": set while the game runs (0 = the default again)
static uint64_t rs_spin_ns(void) {
    uint64_t f = atomic_load_explicit(&g_rs_spin_flag, memory_order_relaxed); if (f) return f;
    static uint64_t v;
#if defined(GAME_OOT) || defined(GAME_BOTW) || !defined(GAME_NS2)   /* !GAME_NS2 and not Breath of the Wild: Tears of the Kingdom */
    /* Ocarina (2026-11-08): 200 us kept B on a P-core 77% of the frame; 20 us -> 48%, fps unchanged (cp1 52.4 vs j22 52.6).
       Breath of the Wild 1.9.0 (2026-11-14, M4 Max, Kakariko standing still, about 105 fps, no frame interpolation): B in
       this wait 62% -> 51% of its samples, package CPU power about 10.7 -> 10.3 W (powermetrics), frame p50 9.5 -> 9.25 ms. */
#if defined(GAME_OOT)
    /* Ocarina, 2026-11-24 (M6, field, 1080p, about 99 fps, 20 s each at one place, "flag rs_spin_us"): 20 us 326-327 % CPU
       of the process, 5 us 308 % at the same fps (99.2 against 98.6-100.1), 1 us 293 % but 97.4 fps. */
    enum { RS_SPIN_DEFAULT_US = 5 };
#else
    /* Tears of the Kingdom 1.4.3 (2026-11-24, M6, field at the save, about 1,910 draws a frame, 15 s each at one place,
       "flag rs_spin_us"): 200 us 153-155 % CPU of the process at 82.5-83.0 fps; 50 us 146 %; 20 us 143-145 % at
       82.3-83.6 fps; 5 and 1 us 143 % at 82.0-82.7 fps. */
    enum { RS_SPIN_DEFAULT_US = 20 };
#endif
#else
    enum { RS_SPIN_DEFAULT_US = 20 };   /* Bananza, Pokopia: 20 us as the others since 2026-11-24 (user's decision); not measured on them */
#endif
    if (!v) { const char *e = getenv("TOTK_RS_SPIN_US"); long us = e ? atol(e) : RS_SPIN_DEFAULT_US; v = (uint64_t)(us < 1 ? 1 : us) * 1000ull; if (e) MLOG("TOTK_RS_SPIN_US=%ld: the encode stage waits %ld us on an empty queue before sleeping", us, us); }
    return v;
}
static nvn_encode_fifo g_rs_fifo;
static _Atomic int g_rs_on = -1;
static _Atomic int g_rs_sleeping;          /* B announced it is about to sleep (seq_cst handshake with the publisher) */
static dispatch_semaphore_t g_rs_sem;
static int g_rs_created, g_rs_configured, g_rs_active;
static id g_rs_sentinel;                   /* what A sees as the encoder while B owns the pass */
static uint64_t g_rs_passes, g_rs_packets, g_rs_syncs, g_rs_sync_ns, g_rs_sync_max_ns, g_rs_full_waits, g_rs_full_ns, g_rs_subs;
static _Atomic uint64_t g_rs_b_sleeps, g_rs_b_passes, g_rs_b_busy_ns;   /* busy: from the first packet after an idle spell to the next idle spell */
static int g_rs_probe_negative;
static int tbdr_on(void);
static int enc_label_on(void);
int mfx_enabled(void);
static int rs_enabled(void) {
    int v = atomic_load_explicit(&g_rs_on, memory_order_relaxed);
    if (v < 0) {
        const char *e = getenv("TOTK_RENDER_STREAM"); int expected = -1;
        /* Mac default on (2026-10-16: replay -18%, frame -3..5%, 30-minute soak clean); iOS off (A15: two performance cores). */
        atomic_compare_exchange_strong(&g_rs_on, &expected, e ? !strcmp(e, "1") : !TARGET_OS_IPHONE);
        v = atomic_load_explicit(&g_rs_on, memory_order_relaxed);
    }
    return v;
}
static inline uint64_t rs_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
/* [rsstat] what the replayed passes actually ask the GPU to draw (FEFW: are the draws degenerate?) */
static _Atomic long g_rsd_n[4], g_rsd_zero[4], g_rsd_vert[4], g_rsd_vmin[4], g_rsd_vmax[4];
static _Atomic long g_rsa_n, g_rsa_ok, g_rsa_nz;
static void rs_stat_draw(int k, uint64_t n) { atomic_fetch_add(&g_rsd_n[k], 1);
    if (!n) atomic_fetch_add(&g_rsd_zero[k], 1); else { atomic_fetch_add(&g_rsd_vert[k], (long)n);
        long mx = atomic_load(&g_rsd_vmax[k]); while ((long)n > mx && !atomic_compare_exchange_weak(&g_rsd_vmax[k], &mx, (long)n)) { }
        long cur = atomic_load(&g_rsd_vmin[k]);
        while ((cur == 0 || (long)n < cur) && !atomic_compare_exchange_weak(&g_rsd_vmin[k], &cur, (long)n)) { } } }
static void rs_stat_line(void) { static long on = -1; if (on < 0) on = getenv("TOTK_RS_STAT") != NULL; if (!on) return;
    static unsigned long long lastf;
    unsigned long long fr = atomic_load(&g_cur_frame); if (fr == lastf) return; lastf = fr;
    MLOG("[rsstat] frame %llu: draw n=%ld vmin=%ld vmax=%ld | inst n=%ld vmin=%ld | idx n=%ld nmin=%ld nmax=%ld navg=%ld | idxind=%ld ind=%ld | pso null=%ld | addr set=%ld readable=%ld nz=%ld",
         fr, atomic_load(&g_rsd_n[0]), atomic_load(&g_rsd_vmin[0]), atomic_load(&g_rsd_vmax[0]),
         atomic_load(&g_rsd_n[1]), atomic_load(&g_rsd_vmin[1]),
         atomic_load(&g_rsd_n[2]), atomic_load(&g_rsd_vmin[2]), atomic_load(&g_rsd_vmax[2]),
         atomic_load(&g_rsd_n[2]) ? atomic_load(&g_rsd_vert[2]) / atomic_load(&g_rsd_n[2]) : 0,
         atomic_load(&g_rsd_n[3]), atomic_load(&g_rsd_n[4]), atomic_load(&g_rsd_zero[3]), atomic_load(&g_rsa_n), atomic_load(&g_rsa_ok), atomic_load(&g_rsa_nz)); }
/* [redfill] draw our own red fullscreen triangle into a replayed pass: proves whether the replayed encoder writes colour. */
static id<MTLRenderPipelineState> g_rs_red_pso;
static void *g_rs_red_tgt;
static long g_pd_draws;
static id<MTLDepthStencilState> g_rs_red_dss;
static int rs_red_want(void) { static int v = -1; if (v < 0) v = getenv("TOTK_RS_RED") != NULL; return v; }
static void rs_red_fill(id<MTL4RenderCommandEncoder> e, id<MTLTexture> tgt) {
    if (!tgt) return;
    if (!g_rs_red_pso) {
        const char *src =
            "#include <metal_stdlib>\nusing namespace metal;\n"
            "struct V { float4 p [[position]]; };\n"
            "vertex V vmain(uint vid [[vertex_id]]) { float2 q[3] = { float2(-1,-1), float2(3,-1), float2(-1,3) }; V o; o.p = float4(q[vid], 0.5, 1); return o; }\n"
            "fragment float4 fmain() { return float4(1, 0, 0, 1); }\n";
        NSError *err = nil; id<MTLLibrary> lib = [g_dev newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&err];
        if (!lib) { MLOG("[redfill] library failed: %s", err ? [[err localizedDescription] UTF8String] : "?"); return; }
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vmain"]; pd.fragmentFunction = [lib newFunctionWithName:@"fmain"];
        pd.colorAttachments[0].pixelFormat = tgt.pixelFormat;
        g_rs_red_pso = [g_dev newRenderPipelineStateWithDescriptor:pd error:&err];
        if (!g_rs_red_pso) { MLOG("[redfill] pso failed: %s", err ? [[err localizedDescription] UTF8String] : "?"); return; }
        MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = MTLCompareFunctionAlways; dd.depthWriteEnabled = NO;
        g_rs_red_dss = [g_dev newDepthStencilStateWithDescriptor:dd];
    }
    [e setRenderPipelineState:g_rs_red_pso]; if (g_rs_red_dss) [e setDepthStencilState:g_rs_red_dss];
    [e setCullMode:MTLCullModeNone]; [e setTriangleFillMode:MTLTriangleFillModeFill];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}
static void rs_red_fill_c(id<MTL4RenderCommandEncoder> e, id<MTLTexture> tgt, const float *c) {   /* [hue] one colour per pass index */
    if (!tgt) return;
    int k = 0; if (c[0] > 0.5f) k |= 1; if (c[1] > 0.5f) k |= 2; if (c[2] > 0.5f) k |= 4;
    static id<MTLRenderPipelineState> pso[8]; static id<MTLDepthStencilState> dss;
    if (!pso[k]) {
        char src[600]; snprintf(src, sizeof src,
            "#include <metal_stdlib>\nusing namespace metal;\n"
            "struct V { float4 p [[position]]; };\n"
            "vertex V vmain(uint vid [[vertex_id]]) { float2 q[3] = { float2(-1,-1), float2(3,-1), float2(-1,3) }; V o; o.p = float4(q[vid], 0.5, 1); return o; }\n"
            "fragment float4 fmain() { return float4(%d.0, %d.0, %d.0, 1.0); }\n", k & 1, (k >> 1) & 1, (k >> 2) & 1);
        NSError *err = nil; id<MTLLibrary> lib = [g_dev newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&err];
        if (!lib) { MLOG("[redfill] library failed: %s", err ? [[err localizedDescription] UTF8String] : "?"); return; }
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vmain"]; pd.fragmentFunction = [lib newFunctionWithName:@"fmain"];
        pd.colorAttachments[0].pixelFormat = tgt.pixelFormat;
        pso[k] = [g_dev newRenderPipelineStateWithDescriptor:pd error:&err];
        if (!pso[k]) { MLOG("[redfill] pso failed: %s", err ? [[err localizedDescription] UTF8String] : "?"); return; }
        if (!dss) { MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
            dd.depthCompareFunction = MTLCompareFunctionAlways; dd.depthWriteEnabled = NO;
            dss = [g_dev newDepthStencilStateWithDescriptor:dd]; }
        g_rs_red_dss = dss;
    }
    [e setRenderPipelineState:pso[k]]; if (g_rs_red_dss) [e setDepthStencilState:g_rs_red_dss];
    [e setCullMode:MTLCullModeNone]; [e setTriangleFillMode:MTLTriangleFillModeFill];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}
static void rs_apply(id<MTL4RenderCommandEncoder> *enc, id<MTL4ArgumentTable> *vt, id<MTL4ArgumentTable> *ft, const nvn_encode_packet *p) {
    const uint64_t *u = p->u; id<MTL4RenderCommandEncoder> e = *enc;
    if (p->op == RS_DRAW || p->op == RS_INSTANCED || p->op == RS_INDEXED || p->op == RS_INDEXED_INDIRECT || p->op == RS_INDIRECT) {
        static long pd_n = -1; if (pd_n < 0) pd_n = getenv("TOTK_PASSDUMP") != NULL;
        if (pd_n) { g_pd_draws++; }
    }
    {   static long sl = -1; if (sl < 0) sl = getenv("TOTK_SKIP_LAST") != NULL;
        if (sl && (long)g_stat_pass % 7 == 6 && (p->op == RS_DRAW || p->op == RS_INSTANCED || p->op == RS_INDEXED)) return; }
    { static long si = -1; if (si < 0) si = getenv("TOTK_SKIP_IDX") != NULL;
      if (si && p->op == RS_INDEXED) { static _Atomic long sn; atomic_fetch_add(&sn, 1); return; } }
    if (g_rs_probe_negative && (p->op == RS_DRAW || p->op == RS_INSTANCED || p->op == RS_INDEXED || p->op == RS_INDEXED_INDIRECT || p->op == RS_INDIRECT)) return;
    if (p->op != RS_BEGIN && !e) MDIE("render stream packet %llu without an encoder", (unsigned long long)p->op);
    switch (p->op) {
        case RS_BEGIN: {
            if (e) MDIE("render stream: pass begun while the previous one is open");
            MTL4RenderPassDescriptor *d = (__bridge MTL4RenderPassDescriptor *)(void *)(uintptr_t)u[0];
            id<MTL4CommandBuffer> cb = (__bridge id<MTL4CommandBuffer>)(void *)(uintptr_t)u[3];
            *vt = (__bridge id<MTL4ArgumentTable>)(void *)(uintptr_t)u[1]; *ft = (__bridge id<MTL4ArgumentTable>)(void *)(uintptr_t)u[2];
            {   static long pon = -1; if (pon < 0) pon = getenv("TOTK_PASS_ID") != NULL;
                static long pn; if (pon && pn < 14) { id<MTLTexture> c0 = d.colorAttachments[0].texture;
                    MTLClearColor cc = d.colorAttachments[0].clearColor;
                    MLOG("[passid] #%ld frame=%llu color0=%p %lux%lu fmt=%lu load=%lu store=%lu clear=%.3f,%.3f,%.3f,%.3f",
                         pn, (unsigned long long)atomic_load(&g_cur_frame), (__bridge void *)c0,
                         (unsigned long)(c0 ? [c0 width] : 0), (unsigned long)(c0 ? [c0 height] : 0), (unsigned long)(c0 ? [c0 pixelFormat] : 0),
                         (unsigned long)d.colorAttachments[0].loadAction, (unsigned long)d.colorAttachments[0].storeAction,
                         cc.red, cc.green, cc.blue, cc.alpha);
                    pn++; } }
            e = [cb renderCommandEncoderWithDescriptor:d];
            { static long hue0 = -1; if (hue0 < 0) hue0 = getenv("TOTK_RS_HUE") != NULL;
              if (rs_red_want() || hue0) g_rs_red_tgt = (__bridge void *)d.colorAttachments[0].texture; }
            if (!e) MDIE("render stream: renderCommandEncoderWithDescriptor failed");
            if (u[4] == 2) {   /* TOTK_BARRIER_NARROW: copies / compute order before every stage; earlier render work only before our fragment stage (the vertex stage overlaps the previous pass's fragment work) */
                [e barrierAfterQueueStages:MTLStageBlit | MTLStageDispatch beforeStages:MTLStageVertex | MTLStageFragment visibilityOptions:(MTL4VisibilityOptions)u[5]];
                [e barrierAfterQueueStages:MTLStageVertex | MTLStageFragment beforeStages:MTLStageFragment visibilityOptions:(MTL4VisibilityOptions)u[5]];
            } else if (u[4]) [e barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageAll visibilityOptions:(MTL4VisibilityOptions)u[5]];
            [e setArgumentTable:*vt atStages:MTLRenderStageVertex]; [e setArgumentTable:*ft atStages:MTLRenderStageFragment];
            CFRelease((CFTypeRef)(uintptr_t)u[0]);
            *enc = e; atomic_fetch_add_explicit(&g_rs_b_passes, 1, memory_order_relaxed);
            break; }
        case RS_END:
            if (u[0] == 3) [e barrierAfterStages:MTLStageVertex | MTLStageObject | MTLStageMesh | MTLStageFragment beforeQueueStages:MTLStageFragment | MTLStageDispatch | MTLStageBlit visibilityOptions:(MTL4VisibilityOptions)u[1]]; /* OOT: native draw dependencies; same policy as the direct encoder. */
            else if (u[0] == 2) [e barrierAfterStages:MTLStageVertex | MTLStageFragment beforeQueueStages:MTLStageFragment | MTLStageBlit | MTLStageDispatch visibilityOptions:(MTL4VisibilityOptions)u[1]];   /* TOTK_BARRIER_NARROW: later vertex stages do not wait */
            else if (u[0]) [e barrierAfterStages:MTLStageAll beforeQueueStages:MTLStageAll visibilityOptions:(MTL4VisibilityOptions)u[1]];
            {   static long hue = -1; if (hue < 0) hue = getenv("TOTK_RS_HUE") != NULL;
                if (hue && g_rs_red_tgt) { static const float hc[7][4] = {{1,0,0,1},{0,1,0,1},{0,0,1,1},{1,1,0,1},{1,0,1,1},{0,1,1,1},{1,1,1,1}};
                    int k = (int)(g_stat_pass % 7); rs_red_fill_c(e, (__bridge id<MTLTexture>)g_rs_red_tgt, hc[k]); g_rs_red_tgt = 0; } }
            {   static long pd = -1; if (pd < 0) pd = getenv("TOTK_PASSDUMP") != NULL;
                if (pd) { id<MTLTexture> tt = (__bridge id<MTLTexture>)g_rs_red_tgt;
                    MLOG("[passdump] pass#%d draws=%ld tgt=%p %lux%lu fmt=%lu", (int)g_stat_pass, g_pd_draws, (__bridge void *)tt,
                         (unsigned long)(tt ? [tt width] : 0), (unsigned long)(tt ? [tt height] : 0), (unsigned long)(tt ? [tt pixelFormat] : 0));
                    g_pd_draws = 0; } }
            if (rs_red_want() && g_rs_red_tgt) { rs_red_fill(e, (__bridge id<MTLTexture>)g_rs_red_tgt); g_rs_red_tgt = 0; }
            [e endEncoding]; *enc = nil; rs_stat_line(); break;
        case RS_PSO: if (!u[0]) atomic_fetch_add(&g_rsd_zero[3], 1); [e setRenderPipelineState:(__bridge id<MTLRenderPipelineState>)(void *)(uintptr_t)u[0]]; if (u[0]) CFRelease((CFTypeRef)(uintptr_t)u[0]); break;
        case RS_DSS: [e setDepthStencilState:(__bridge id<MTLDepthStencilState>)(void *)(uintptr_t)u[0]]; if (u[0]) CFRelease((CFTypeRef)(uintptr_t)u[0]); break;
        case RS_VIEWPORT: { MTLViewport v; memcpy(&v, u, sizeof v); [e setViewport:v]; break; }
        case RS_SCISSOR: { MTLScissorRect v; memcpy(&v, u, sizeof v); [e setScissorRect:v]; break; }
        case RS_CULL: [e setCullMode:(MTLCullMode)u[0]]; break;
        case RS_WINDING: [e setFrontFacingWinding:(MTLWinding)u[0]]; break;
        case RS_FILL: [e setTriangleFillMode:(MTLTriangleFillMode)u[0]]; break;
        case RS_BIAS: { float v[3]; memcpy(v, u, sizeof v); [e setDepthBias:v[0] slopeScale:v[1] clamp:v[2]]; break; }
        case RS_CLIP: [e setDepthClipMode:(MTLDepthClipMode)u[0]]; break;
        case RS_STENCIL: [e setStencilFrontReferenceValue:(uint32_t)u[0] backReferenceValue:(uint32_t)u[1]]; break;   /* front, back (enc_r_stencil_ref) */
        case RS_BLEND: { float v[4]; memcpy(v, u, sizeof v); [e setBlendColorRed:v[0] green:v[1] blue:v[2] alpha:v[3]]; break; }
        case RS_VISIBILITY: [e setVisibilityResultMode:(MTLVisibilityResultMode)u[0] offset:(NSUInteger)u[1]]; break;
        case RS_ADDRESS: if (!u[0]) { extern _Atomic uint64_t g_last_vaddr; atomic_store(&g_last_vaddr, u[2]); } [(u[0] ? *ft : *vt) setAddress:u[2] atIndex:(NSUInteger)u[1]];
            {   static long aon = -1; if (aon < 0) aon = getenv("TOTK_RS_ADDR") != NULL;
                if (aon && u[2]) { atomic_fetch_add(&g_rsa_n, 1); uint64_t v = 0; mach_vm_size_t got = 0;
                    if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)u[2], 8, (mach_vm_address_t)&v, &got) == KERN_SUCCESS && got == 8) {
                        atomic_fetch_add(&g_rsa_ok, 1); if (v) atomic_fetch_add(&g_rsa_nz, 1); } } }
            break;
        case RS_MESH_TIMESTAMP: [e writeTimestampWithGranularity:MTL4TimestampGranularityPrecise afterStage:(MTLRenderStages)u[2] intoHeap:(__bridge id<MTL4CounterHeap>)(void *)u[0] atIndex:(NSUInteger)u[1]]; break;
        case RS_MESH_TABLES: [e setArgumentTable:g_vt atStages:MTLRenderStageMesh]; if(u[0]) [e setArgumentTable:g_ot atStages:MTLRenderStageObject]; break;
        case RS_OBJECT_ADDRESS: [g_ot setAddress:u[1] atIndex:(NSUInteger)u[0]]; break;
        case RS_DRAW_MESH_INDIRECT: [e drawMeshThreadgroupsWithIndirectBuffer:u[0] threadsPerObjectThreadgroup:MTLSizeMake(u[1],1,1) threadsPerMeshThreadgroup:MTLSizeMake(u[2],1,1)]; break;
        case RS_DRAW_MESH: [e drawMeshThreadgroups:MTLSizeMake(u[0],1,1) threadsPerObjectThreadgroup:MTLSizeMake(u[1],1,1) threadsPerMeshThreadgroup:MTLSizeMake(u[2],1,1)]; break;
        case RS_DRAW: rs_stat_draw(0, u[2]); [e drawPrimitives:(MTLPrimitiveType)u[0] vertexStart:(NSUInteger)u[1] vertexCount:(NSUInteger)u[2]]; break;
        case RS_INSTANCED: rs_stat_draw(1, u[2]); [e drawPrimitives:(MTLPrimitiveType)u[0] vertexStart:(NSUInteger)u[1] vertexCount:(NSUInteger)u[2] instanceCount:(NSUInteger)u[3] baseInstance:(NSUInteger)u[4]]; break;
        case RS_INDEXED_INDIRECT: rs_stat_draw(3, 0); [e drawIndexedPrimitives:(MTLPrimitiveType)u[0] indexType:(MTLIndexType)u[1] indexBuffer:u[2] indexBufferLength:(NSUInteger)u[3] indirectBuffer:u[4]]; break;
        case RS_INDIRECT: rs_stat_draw(4, 0); [e drawPrimitives:(MTLPrimitiveType)u[0] indirectBuffer:u[1]]; break;
        case RS_INDEXED: rs_stat_draw(2, u[1]);
            { static long il = -1; if (il < 0) il = getenv("TOTK_IDX_LOG") != NULL;
              if (il) { extern _Atomic uint64_t g_last_vaddr; static int n; if (n < 24) { n++;
                  uint64_t va = atomic_load(&g_last_vaddr); uint32_t w[4] = {0,0,0,0}; mach_vm_size_t got = 0;
                  kern_return_t kr = KERN_FAILURE; if (va) kr = mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)va, sizeof w, (mach_vm_address_t)w, &got);
                  if (kr != KERN_SUCCESS) { memset(w, 0xAB, sizeof w); }
                  MLOG("[idxlog] #%d count=%llu iblen=%llu vaddr=%llx kr=%d got=%llu v0=%08x %08x %08x %08x", n - 1,
                       (unsigned long long)u[1], (unsigned long long)u[4], (unsigned long long)va, (int)kr, (unsigned long long)got, w[0], w[1], w[2], w[3]); } } } [e drawIndexedPrimitives:(MTLPrimitiveType)u[0] indexCount:(NSUInteger)u[1] indexType:(MTLIndexType)u[2] indexBuffer:u[3] indexBufferLength:(NSUInteger)u[4] instanceCount:(NSUInteger)u[5] baseVertex:(NSInteger)u[6] baseInstance:(NSUInteger)u[7]]; break;
        case RS_STORE:
            if (u[0] == 1) [e setDepthStoreAction:(MTLStoreAction)u[1]];
            else if (u[0] == 2) [e setStencilStoreAction:(MTLStoreAction)u[1]];
            else [e setColorStoreAction:(MTLStoreAction)u[1] atIndex:(NSUInteger)u[2]];
            break;
        default: MDIE("render stream invalid operation %llu", (unsigned long long)p->op);
    }
}
static void *rs_worker(void *unused) {
    (void)unused;
    pthread_setname_np("TOTK encode stage");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    id<MTL4RenderCommandEncoder> enc = nil; id<MTL4ArgumentTable> vt = nil, ft = nil;
    uint64_t idle_since = 0, busy_since = 0;
    for (;;) {
        const nvn_encode_packet *p = nvn_encode_fifo_peek(&g_rs_fifo);
        if (!p) {
            uint64_t now = rs_now();
            if (busy_since) { atomic_fetch_add_explicit(&g_rs_b_busy_ns, now - busy_since, memory_order_relaxed); busy_since = 0; }
            if (!idle_since) idle_since = now;
            if (now - idle_since < rs_spin_ns()) { __builtin_arm_wfe(); continue; }   /* low-power wait; A does sev after every publish */
            atomic_store_explicit(&g_rs_sleeping, 1, memory_order_seq_cst);
            atomic_thread_fence(memory_order_seq_cst);
            if (!nvn_encode_fifo_peek(&g_rs_fifo)) { dispatch_semaphore_wait(g_rs_sem, DISPATCH_TIME_FOREVER); atomic_fetch_add_explicit(&g_rs_b_sleeps, 1, memory_order_relaxed); }
            atomic_store_explicit(&g_rs_sleeping, 0, memory_order_seq_cst);
            idle_since = 0; continue;
        }
        if (!busy_since) busy_since = rs_now();
        idle_since = 0;
        @autoreleasepool { rs_apply(&enc, &vt, &ft, p); }
        nvn_encode_fifo_consume(&g_rs_fifo);
        __builtin_arm_sev();
    }
    return NULL;
}
/* Publish what A queued and wake B if it went to sleep (seq_cst store / fence / load pairs with B's sleep handshake). */
static inline void rs_publish(void) {
    nvn_encode_fifo_publish(&g_rs_fifo);
    atomic_thread_fence(memory_order_seq_cst);
    __builtin_arm_sev();
    if (atomic_load_explicit(&g_rs_sleeping, memory_order_seq_cst)) dispatch_semaphore_signal(g_rs_sem);
}
static void rs_put(nvn_encode_packet p, int publish) {
    if (!nvn_encode_fifo_push(&g_rs_fifo, &p)) {   /* ring full: B is behind; wait for it (counted: this is A time lost to B) */
        uint64_t t0 = rs_now(); g_rs_full_waits++;
        do { rs_publish(); __builtin_arm_wfe(); } while (!nvn_encode_fifo_push(&g_rs_fifo, &p));
        g_rs_full_ns += rs_now() - t0;
    }
    if (publish) rs_publish();
    g_rs_packets++;
}
static inline void rs_object(unsigned op, id object) { rs_put((nvn_encode_packet){.op = op, .u = {(uint64_t)(uintptr_t)(object ? CFBridgingRetain(object) : NULL)}}, 0); }
static void rs_copy(unsigned op, const void *data, size_t size) {
    nvn_encode_packet p = {.op = op};
    if (size > sizeof p.u) MDIE("render stream payload too large");
    memcpy(p.u, data, size); rs_put(p, 0);
}
/* A: wait until B has consumed everything queued so far. */
static void rs_sync(void) {
    if (!g_rs_created) return;
    if (g_rs_active) MDIE("render stream: sync inside a streamed pass");
    rs_publish();
    uint64_t t0 = rs_now(), produced = g_rs_fifo.produced, done;
    nvn_encode_wait wait = {.looked = t0}; int said = 0;
    while ((done = atomic_load_explicit(&g_rs_fifo.consumed, memory_order_acquire)) != produced) {
        __builtin_arm_wfe();
        uint64_t still = nvn_encode_wait_look(&wait, done, rs_now());
        if (still < NVN_ENCODE_SLOW_NS) continue;
        uint64_t op = nvn_encode_fifo_at(&g_rs_fifo, done);
        const char *at = op == RS_BEGIN ? "opening a pass" : op == RS_END ? "closing a pass" : "inside a pass";
        if (!said++) MLOG("[nvn] 编码线程 2 s 没有处理完一个包，继续等 | the encode stage has been %s (packet %llu) for 2 s; waiting", at, (unsigned long long)op);
        if (still > NVN_ENCODE_STUCK_NS) MDIE("render stream: the encode stage has been %s (packet %llu) for 30 s", at, (unsigned long long)op);
    }
    uint64_t dt = rs_now() - t0; g_rs_syncs++; g_rs_sync_ns += dt; if (dt > g_rs_sync_max_ns) g_rs_sync_max_ns = dt;
    if (totk_tl_on()) totk_tl(TL_RS_JOIN, dt, g_rs_syncs);
}
/* Whether the next render pass is encoded by B. Diagnostics that encode on the command buffer themselves, the TBDR
   rewrites and MetalFX stay on the replay thread. */
static int rs_stream_pass(void) {
    if (!rs_enabled() || pt_active() || tbdr_on() || enc_label_on() || mfx_enabled()) return 0;
    if (!g_rs_configured) {
        const char *negative = getenv("TOTK_PROBE_NEGATIVE");
        g_rs_probe_negative = negative && atoi(negative) == 17;
        g_rs_sentinel = [NSObject new];
        g_rs_sem = dispatch_semaphore_create(0);
        g_rs_configured = 1;
    }
    if (!g_rs_created) {
        nvn_encode_fifo_reset(&g_rs_fifo);
        pthread_t thread; pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setstacksize(&attr, 1 << 20);
        if (pthread_create(&thread, &attr, rs_worker, NULL)) MDIE("render stream worker creation failed");
        pthread_detach(thread); g_rs_created = 1;
        MLOG("[nvn] 编码线程：渲染通道的 Metal 编码在独立线程上（TOTK_RENDER_STREAM=1；flag render_stream 0 关）");
    }
    return 1;
}
/* A: hand a pass to B. Returns the sentinel the replay uses as its encoder. */
static id rs_pass_begin(MTL4RenderPassDescriptor *d, id<MTL4ArgumentTable> vt, id<MTL4ArgumentTable> ft, id<MTL4CommandBuffer> cb, int bar_start, uint64_t vis) {
    if (g_rs_active) MDIE("render stream: pass begun while another streamed pass is open");
    g_rs_active = 1; g_rs_passes++;
    rs_put((nvn_encode_packet){.op = RS_BEGIN, .u = {(uint64_t)(uintptr_t)CFBridgingRetain(d), (uint64_t)(uintptr_t)(__bridge void *)vt, (uint64_t)(uintptr_t)(__bridge void *)ft,
                                                     (uint64_t)(uintptr_t)(__bridge void *)cb, (uint64_t)bar_start, vis}}, 1);
    return g_rs_sentinel;
}
static int rs_using(id e) {
    if (!g_rs_active) return 0;
    if (e != g_rs_sentinel) MDIE("render stream encoder ownership mismatch");
    return 1;
}
static void rs_pass_end(id e, int bar_end, uint64_t vis) {
    if (!rs_using(e)) MDIE("render stream: ending a pass it does not own");
    rs_put((nvn_encode_packet){.op = RS_END, .u = {(uint64_t)bar_end, vis}}, 1);
    g_rs_active = 0;
}
/* End of a submission: B drained; a statistics line every 1800 submissions. */
static void rs_sub_end(void) {
    if (!g_rs_created) return;
    rs_sync();
    if (++g_rs_subs % 1800 == 0) {
        static uint64_t last_busy, last_full, last_packets, last_sync;
        uint64_t busy = atomic_load(&g_rs_b_busy_ns);
        MLOG("[nvn] 编码线程 至提交 %llu：通道 %llu，包 %llu（近 1800 次提交每次 %.0f 个），等待 %llu 次 / 平均 %.1f µs / 最长 %.1f µs / 近 1800 次每次 %.3f ms，"
             "环满 %llu 次 / 近 1800 次每次等 %.3f ms，线程入睡 %llu 次，编码线程忙 近 1800 次每次 %.3f ms",
             (unsigned long long)g_rs_subs, (unsigned long long)g_rs_passes, (unsigned long long)g_rs_packets, (double)(g_rs_packets - last_packets) / 1800.0,
             (unsigned long long)g_rs_syncs, g_rs_syncs ? (double)g_rs_sync_ns / (double)g_rs_syncs / 1e3 : 0.0, (double)g_rs_sync_max_ns / 1e3,
             (double)(g_rs_sync_ns - last_sync) / 1800.0 / 1e6, (unsigned long long)g_rs_full_waits, (double)(g_rs_full_ns - last_full) / 1800.0 / 1e6,
             (unsigned long long)atomic_load(&g_rs_b_sleeps), (double)(busy - last_busy) / 1800.0 / 1e6);
        last_busy = busy; last_full = g_rs_full_ns; last_packets = g_rs_packets; last_sync = g_rs_sync_ns;
        g_rs_sync_max_ns = 0;
    }
}
