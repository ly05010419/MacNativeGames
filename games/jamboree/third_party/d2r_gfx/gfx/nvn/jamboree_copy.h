/* Keep the format pairs narrow. The sRGB source needs linear-light filtering. */
static int jamboree_copy_formats(MTLPixelFormat src, MTLPixelFormat dst) {
    return (src == MTLPixelFormatRGBA8Unorm && dst == MTLPixelFormatRGBA8Unorm) ||
           (src == MTLPixelFormatRGBA16Float && dst == MTLPixelFormatRGBA16Float) ||
           (src == MTLPixelFormatRG11B10Float && dst == MTLPixelFormatRG11B10Float) ||
           (src == MTLPixelFormatRGBA8Unorm_sRGB && dst == MTLPixelFormatRG11B10Float);
}

static id<MTLComputePipelineState> jamboree_filter(id<MTLDevice> device, NSError **error) {
    NSString *source =
        @"#include <metal_stdlib>\nusing namespace metal;\n"
        "kernel void downsample(texture2d<float> src [[texture(0)]],"
        "                       texture2d<float, access::write> dst [[texture(1)]],"
        "                       constant uint4 *rect [[buffer(0)]], uint2 xy [[thread_position_in_grid]]) {"
        "   if (any(xy >= rect[1].zw)) return;"
        "   constexpr sampler linear_filter(coord::normalized, address::clamp_to_edge, filter::linear);"
        "   float2 pos = float2(rect[0].xy) + (float2(xy) + 0.5f) * float2(rect[0].zw) / float2(rect[1].zw);"
        "   float2 uv = pos / float2(src.get_width(), src.get_height());"
        "   float4 pixel = rect[2].x ? src.sample(linear_filter, uv, level(0.0f)) : src.read(uint2(pos));"
        "   dst.write(pixel, rect[1].xy + xy);"
        "}";
    id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:error];
    id<MTLFunction> f = [lib newFunctionWithName:@"downsample"];
    return f ? [device newComputePipelineStateWithFunction:f error:error] : nil;
}

static id<MTLTexture> jamboree_level(id<MTLTexture> texture, unsigned level, const uint32_t *rect) {
    if (texture.textureType != MTLTextureType2D || level >= texture.mipmapLevelCount ||
        !rect[2] || !rect[3] || (uint64_t)rect[0] + rect[2] > MAX(1ul, texture.width >> level) ||
        (uint64_t)rect[1] + rect[3] > MAX(1ul, texture.height >> level)) return nil;
    if (texture.mipmapLevelCount == 1) return texture;
    return [texture newTextureViewWithPixelFormat:texture.pixelFormat textureType:MTLTextureType2D
                                          levels:NSMakeRange(level, 1) slices:NSMakeRange(0, 1)];
}
