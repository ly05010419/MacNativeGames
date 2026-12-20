#include "jamboree_vertex.h"

/* Discard stops rasterization, not vertex execution. A character morph pass
   stores positions in a buffer that is later bound as a vertex stream. It has
   no fragment stage or transform-feedback binding. Do not share the ordinary
   pipeline cache, PSO archive or a pass with the consumer of those writes. */
static id<MTLRenderPipelineState> jamboree_vertex_pipeline(NvShader *vs) {
    static nvn_hmap cache = {.klen = sizeof(pso_key)};
    pso_key k;
    pso_key_fill(&k, vs, nil, (uint32_t[8]){0}, 0, 0, 1, 0);
    k.a2c = k.chmask = k.blend_en = 0;
    id<MTLRenderPipelineState> ps = hm_get_id(&cache, &k);
    if (ps) return ps;
    NSString *src = jamboree_vertex_only(sh_src(vs));
    if (!src) MDIE("vertex-only entry unavailable for %s", vs->key);
    NSError *err = nil;
    id<MTLLibrary> lib = totk_msl_library(src, &err);
    id<MTLFunction> fn = [lib newFunctionWithName:@"main0"];
    if (!fn) MDIE("vertex-only shader %s: %s", vs->key, err.localizedDescription.UTF8String);
    MTLRenderPipelineDescriptor *d = pso_desc(&k, vs, nil, nil, 0);
    d.vertexFunction = fn;
    d.rasterizationEnabled = NO;
    ps = [g_dev newRenderPipelineStateWithDescriptor:d error:&err];
    if (!ps) MDIE("vertex-only pipeline %s: %s", vs->key, err.localizedDescription.UTF8String);
    hm_put_id(&cache, &k, ps);
    return ps;
}

static void jamboree_discard(NvProg *pr, const p_draw *dw, const p_draw_idx *di) {
    if (!pr || !pr->sh[0]) return;
    NvShader *vs = pr->sh[0];
    int writes = 0;
    for (int i = 0; i < vs->rf.nb; i++) writes |= vs->rf.b[i].rw;
    if (!writes) return;
    int count = dw ? dw->count : di->count;
    int inst = dw ? dw->instances : di->instances;
    int base = dw ? dw->base_instance : di->base_instance;
    if (count <= 0 || inst < 0) return;
    if (!inst) inst = 1;  /* NVN DrawArrays / DrawElements */
    rp_flush();
    id<MTLRenderPipelineState> ps = jamboree_vertex_pipeline(vs);
    MTL4RenderPassDescriptor *pd = [MTL4RenderPassDescriptor new];
    pd.renderTargetWidth = pd.renderTargetHeight = pd.defaultRasterSampleCount = 1;
    id<MTL4RenderCommandEncoder> en = enc_r_begin(pd);
    g_pass.serial++;
    args_dirty_all();
    enc_r_pso(en, ps);
    bind_vertex_streams(en, vs);
    encode_args((id<MTLCommandEncoder>)en, vs, 0, 1);
    /* A point per invocation, including incomplete primitives. */
    if (dw) {
        enc_r_draw_instanced(en, MTLPrimitiveTypePoint, dw->first, count, inst, base);
    } else {
        void *mb;
        uint64_t offset, gpu;
        if (di->itype != 1 && di->itype != 2) MDIE("vertex-only index type %d", di->itype);
        size_t bytes = (size_t)count * (di->itype == 1 ? 2 : 4);
        if (!mtl_gpu_addr(di->ibuf, bytes, &mb, &offset, &gpu)) MDIE("vertex-only index buffer");
        enc_r_draw_indexed(en, MTLPrimitiveTypePoint, count, di->itype == 1 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32,
                           gpu, bytes, inst, di->base_vertex, base);
    }
    /* The shared render encoder's end/start barriers publish the stores.
       Vertex streams use GPU addresses directly, including a subsequent bind. */
    enc_r_end(en);
    args_dirty_all();
    g_pso_dirty = g_dss_dirty = 1;
    g_stat_draw++;
}
