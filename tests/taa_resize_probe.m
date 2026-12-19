/* Run the production TAA encoder on real Metal 4 textures. Alternating sizes must
   retain history, while a camera cut must still discard it. No game content. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#include "totk_taa.m"

id<MTLLibrary> mtl_counted_library(id<MTLDevice> d, NSString *s, MTLCompileOptions *o, NSError **e) {
    return [d newLibraryWithSource:s options:o error:e];
}
id<MTLComputePipelineState> mtl_counted_compute(id<MTLDevice> d, id<MTLFunction> f, NSError **e) {
    return [d newComputePipelineStateWithFunction:f error:e];
}
id<MTLRenderPipelineState> mtl_counted_render(id<MTLDevice> d, MTLRenderPipelineDescriptor *p, NSError **e) {
    return [d newRenderPipelineStateWithDescriptor:p error:e];
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc == 2 && !strcmp(argv[1], "defaults")) {
        printf("%d %d\n", taa_enabled(), taa_fast_enabled()); return 0;
    }
    id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    if (!d || ![d supportsFamily:MTLGPUFamilyMetal4]) return 77;
    assert(setup(d));
    NSError *err = nil;
    id<MTL4CommandQueue> q = [d newMTL4CommandQueueWithDescriptor:[MTL4CommandQueueDescriptor new] error:&err];
    [q addResidencySet:g.rs];
    id<MTLCommandQueue> upload = [d newCommandQueue];
    id<MTLSharedEvent> event = [d newSharedEvent];
    taa_set(1); taa_set_fast(1); taa_frame_end();

#ifdef GAME_SPLR
    // Feed identical scenes to both encoders in fresh processes, including
    // subpixel motion, changing depth, history resizes and a camera cut.
    assert(argc == 3);
    taa_fuse_set(atoi(argv[1]));
    FILE *pixels = fopen(argv[2], "wb");
    assert(pixels);
#endif
    for (int i = 0; i < 24; i++) { @autoreleasepool {
        unsigned w = i % 2 ? 96 : 64, h = i % 2 ? 54 : 36;
        MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                   width:w height:h mipmapped:NO];
        sd.storageMode = MTLStorageModeShared; sd.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> src = [d newTextureWithDescriptor:sd];
        __fp16 colors[w * h * 4];
        for (unsigned k = 0; k < w * h * 4; k++) colors[k] = k % 4 == 3 ? 1 : ((k * 53 + i * 19) % 211) / 100.f;
        [src replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:colors bytesPerRow:w * 8];

        sd.pixelFormat = MTLPixelFormatDepth32Float; sd.storageMode = MTLStorageModePrivate;
        id<MTLTexture> depth = [d newTextureWithDescriptor:sd];
        float z[w * h]; for (unsigned k = 0; k < w * h; k++) z[k] = (k + i) % 7 ? .75f : (k % 101) / 100.f;
        id<MTLBuffer> b = [d newBufferWithBytes:z length:sizeof z options:MTLResourceStorageModeShared];
        id<MTLCommandBuffer> uc = [upload commandBuffer];
        id<MTLBlitCommandEncoder> blit = [uc blitCommandEncoder];
        [blit copyFromBuffer:b sourceOffset:0 sourceBytesPerRow:w * 4 sourceBytesPerImage:w * h * 4
                 sourceSize:MTLSizeMake(w, h, 1) toTexture:depth destinationSlice:0 destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding]; [uc commit]; [uc waitUntilCompleted];
        [g.rs addAllocation:src]; [g.rs addAllocation:depth]; [g.rs commit];

        float cam[84] = {0};
        cam[0] = cam[5] = cam[10] = 1;
        for (int j = 0; j < 4; j++) cam[12 + j * 5] = 1;
        cam[15] = (i % 5) * .014733f;
        cam[19] = (i % 3) * .000311f;
        cam[56] = .2; cam[57] = 2000; cam[62] = 16. / 9; cam[70] = 1; cam[72] = w; cam[73] = h;
        if (i >= 20) cam[47] = 20;   // one camera cut; no cut on the following three frames
        taa_note_camera(cam, 84); g.depth = depth;
        id<MTL4CommandAllocator> a = [d newCommandAllocator];
        id<MTL4CommandBuffer> cb = [d newCommandBuffer];
        [cb beginCommandBufferWithAllocator:a]; [cb useResidencySet:g.rs];
        id<MTLTexture> out = taa_encode(cb, src);
        assert(out && out.width == w && out.height == h);
        [cb endCommandBuffer];
        id<MTL4CommandBuffer> cs[] = {cb};
        [q commit:cs count:1]; [q signalEvent:event value:i + 1];
        assert([event waitUntilSignaledValue:i + 1 timeoutMS:10000]);
        assert(g.resets == (uint64_t)(i >= 20 ? 2 : 1));
        assert(g.done == (uint64_t)(i + 1));
#ifdef GAME_SPLR
        assert(g_splr_fused_ps && g_min_first && g.rs_tile_ps && !g.layer_ok && g.fast_done == g.done);
        id<MTLCommandBuffer> read = [upload commandBuffer];
        id<MTLBlitCommandEncoder> copy = [read blitCommandEncoder];
        id<MTLBuffer> raw = [d newBufferWithLength:w * h * 12 options:MTLResourceStorageModeShared];
        for (unsigned j = 0; j < 2; j++) {
            unsigned row = w * (j ? 4 : 8);
            [copy copyFromTexture:j ? g.dh[g.dh_i ^ 1] : out sourceSlice:0 sourceLevel:0
                     sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                         toBuffer:raw destinationOffset:j * w * h * 8 destinationBytesPerRow:row
              destinationBytesPerImage:row * h];
        }
        [copy endEncoding]; [read commit]; [read waitUntilCompleted];
        assert(read.status == MTLCommandBufferStatusCompleted);
        assert(fwrite(raw.contents, 1, raw.length, pixels) == raw.length);
#endif
        [g.rs removeAllocation:src]; [g.rs removeAllocation:depth]; [g.rs commit];
        taa_frame_end();
    }}
#ifdef GAME_SPLR
    assert(fclose(pixels) == 0);
#endif
    puts("resized history preserved; camera cut resets; 24 GPU frames passed"); return 0;
}}
