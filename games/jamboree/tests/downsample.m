/* Exercise the port's format checks and filtering kernel with synthetic textures. */
#import <Metal/Metal.h>
#import "jamboree_copy.h"
#include <assert.h>

static id<MTLTexture> texture(id<MTLDevice> device, MTLPixelFormat format, BOOL mip) {
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                  width:4 height:4 mipmapped:mip];
    desc.storageMode = MTLStorageModeShared;
    desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    return [device newTextureWithDescriptor:desc];
}

static void filter(id<MTLComputePipelineState> ps, id<MTLTexture> src, id<MTLTexture> dst,
                   unsigned dl, const uint32_t *rect) {
    assert(jamboree_copy_formats(src.pixelFormat, dst.pixelFormat));
    id<MTLCommandQueue> queue = [ps.device newCommandQueue];
    id<MTLCommandBuffer> cmd = [queue commandBuffer];
    id<MTLComputeCommandEncoder> enc = [cmd computeCommandEncoder];
    [enc setComputePipelineState:ps];
    [enc setTexture:jamboree_level(src, 0, rect) atIndex:0];
    [enc setTexture:jamboree_level(dst, dl, rect + 4) atIndex:1];
    [enc setBytes:rect length:12 * sizeof(uint32_t) atIndex:0];
    [enc dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
    [enc endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    assert(cmd.status == MTLCommandBufferStatusCompleted);
}

int main(void) {
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) return 77;
        NSError *error = nil;
        id<MTLComputePipelineState> ps = jamboree_filter(device, &error);
        if (!ps) { NSLog(@"%@", error); return 1; }
        MTLRegion full = MTLRegionMake2D(0, 0, 4, 4);
        id<MTLTexture> hdr = texture(device, MTLPixelFormatRGBA16Float, YES);
        _Float16 src[16][4] = {0}, dst[4][4] = {0};
        for (int i = 0; i < 16; i++) { src[i][0] = i; src[i][3] = 1; }
        [hdr replaceRegion:full mipmapLevel:0 withBytes:src bytesPerRow:32];
        const uint32_t mip[12] = {0, 0, 4, 4, 0, 0, 2, 2, 1};
        assert(!jamboree_level(hdr, 1, mip) && !jamboree_level(hdr, 3, mip));
        filter(ps, hdr, hdr, 1, mip);
        [hdr getBytes:dst bytesPerRow:16 fromRegion:MTLRegionMake2D(0, 0, 2, 2) mipmapLevel:1];
        for (int i = 0; i < 4; i++) {
            assert(dst[i][0] == 2.5f + 2 * (i % 2) + 8 * (i / 2));
            assert(dst[i][3] == 1);
        }
        id<MTLTexture> color = texture(device, MTLPixelFormatRGBA8Unorm_sRGB, NO);
        id<MTLTexture> packed = texture(device, MTLPixelFormatRG11B10Float, NO);
        uint32_t input[16] = {0}, output[16] = {0};
        input[5] = input[6] = input[9] = input[10] = 0xff00ff80;
        [color replaceRegion:full mipmapLevel:0 withBytes:input bytesPerRow:16];
        [packed replaceRegion:full mipmapLevel:0 withBytes:output bytesPerRow:16];
        const uint32_t sub[12] = {1, 1, 2, 2, 2, 3, 1, 1, 1};
        filter(ps, color, packed, 0, sub);
        [packed getBytes:output bytesPerRow:16 fromRegion:full mipmapLevel:0];
        for (int i = 0; i < 16; i++) {
            if (i != 14) assert(output[i] == 0);
            else {
                assert((output[i] >> 11) == 0x3c0);  /* green = 1, blue = 0 */
                unsigned red = output[i] & 2047;
                assert(red >= 813 && red <= 816);  /* sRGB 128 -> linear 0.216 */
            }
        }
        /* Packed HDR to packed HDR. One nonzero pixel per 2x2 square.
           Channels are R11, G11 and B10 in increasing bit order. */
        id<MTLTexture> halfSize = texture(device, MTLPixelFormatRG11B10Float, YES);
        const uint32_t lights[16] = {
            [0] = 0x3c0u, [3] = 0x400u << 11, [12] = 0x220u << 22,
            [15] = 0x3c0u | (0x400u << 11) | (0x220u << 22)  /* 1, 2, 4 */
        };
        [packed replaceRegion:full mipmapLevel:0 withBytes:lights bytesPerRow:16];
        filter(ps, packed, halfSize, 1, mip);
        [halfSize getBytes:output bytesPerRow:8 fromRegion:MTLRegionMake2D(0, 0, 2, 2) mipmapLevel:1];
        assert(output[0] == 0x340u && output[1] == (0x380u << 11) && output[2] == (0x1e0u << 22));
        assert(output[3] == (output[0] | output[1] | output[2]));  /* 0.25, 0.5, 1 */
        assert(!jamboree_copy_formats(MTLPixelFormatRG11B10Float, MTLPixelFormatRGBA8Unorm_sRGB));
        assert(!jamboree_copy_formats(MTLPixelFormatR32Uint, MTLPixelFormatR32Uint));
        id<MTLTexture> rgba = texture(device, MTLPixelFormatRGBA8Unorm, NO);
        id<MTLTexture> small = texture(device, MTLPixelFormatRGBA8Unorm, NO);
        for (int i = 0; i < 16; ++i) input[i] = 0xff000000 + i;
        [rgba replaceRegion:full mipmapLevel:0 withBytes:input bytesPerRow:16];
        const uint32_t nearest[12] = {0, 0, 4, 4, 0, 0, 3, 3, 0};
        filter(ps, rgba, small, 0, nearest);
        [small getBytes:output bytesPerRow:16 fromRegion:full mipmapLevel:0];
        assert(output[0] == input[0] && output[2] == input[3] && output[10] == input[15]);
    }
    return 0;
}
