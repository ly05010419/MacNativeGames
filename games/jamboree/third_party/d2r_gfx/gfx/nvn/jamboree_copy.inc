#include "jamboree_copy.h"

static int jamboree_downsample(const p_copy_t2t *c, id<MTLTexture> s, id<MTLTexture> d, unsigned sl, unsigned dl) {
    if ((c->flags & ~NVN_COPY_FLAGS_LINEAR_FILTER_BIT) || c->sr.zoffset || c->dr.zoffset ||
        (c->dr.depth && c->dr.depth != 1) || c->sr.width < c->dr.width || c->sr.height < c->dr.height ||
        (c->sr.width == c->dr.width && c->sr.height == c->dr.height) || (s == d && sl == dl) ||
        !(s.usage & MTLTextureUsageShaderRead) || !(d.usage & MTLTextureUsageShaderWrite) ||
        (c->has_sv && c->sv.set_format && c->sv.format != c->src->d.format) ||
        (c->has_dv && c->dv.set_format && c->dv.format != c->dst->d.format)) return 0;
    if (!(s.pixelFormat == MTLPixelFormatRGBA8Unorm && d.pixelFormat == MTLPixelFormatRGBA8Unorm) &&
        !(s.pixelFormat == MTLPixelFormatRGBA16Float && d.pixelFormat == MTLPixelFormatRGBA16Float) &&
        !(s.pixelFormat == MTLPixelFormatRGBA8Unorm_sRGB && d.pixelFormat == MTLPixelFormatRG11B10Float)) return 0;

    const uint32_t rect[] = {c->sr.xoffset, c->sr.yoffset, c->sr.width, c->sr.height,
                             c->dr.xoffset, c->dr.yoffset, c->dr.width, c->dr.height, c->flags, 0, 0, 0};
    id<MTLTexture> src = jamboree_level(s, sl, rect), dst = jamboree_level(d, dl, rect + 4);
    if (!src || !dst) return 0;
    static id<MTLComputePipelineState> ps;
    static id<MTL4ArgumentTable> table;
    static int failed;
    if (failed) return 0;
    if (!ps) {
        NSError *error = nil;
        ps = jamboree_filter(g_dev, &error);
        MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new];
        ad.maxTextureBindCount = 2;
        ad.maxBufferBindCount = 1;
        if (ps) table = [g_dev newArgumentTableWithDescriptor:ad error:&error];
        if (!ps || !table) {
            MLOG("[jamboree] downsample: %s", error.localizedDescription.UTF8String);
            failed = 1;
            return 0;
        }
    }
    rp_end();
    id<MTLBuffer> params;
    size_t offset = arena_alloc(sizeof rect, &params);
    memcpy((uint8_t *)params.contents + offset, rect, sizeof rect);
    id<MTL4ComputeCommandEncoder> encoder = enc_c_begin(NULL);
    [encoder setArgumentTable:table];
    [table setTexture:src.gpuResourceID atIndex:0];
    [table setTexture:dst.gpuResourceID atIndex:1];
    [table setAddress:params.gpuAddress + offset atIndex:0];
    enc_c_pso(encoder, ps);
    enc_c_dispatch(encoder, MTLSizeMake((rect[6] + 7) / 8, (rect[7] + 7) / 8, 1), MTLSizeMake(8, 8, 1));
    enc_c_end(encoder);
    args_dirty_all();
    if (src != s) defer_obj_unref(src);
    if (dst != d) defer_obj_unref(dst);
    return 1;
}
