/* The production edge-smoothing file on a real Metal 4 device, no game content (reports 1661-1663, 2026-12-25: 24 GB after
   Breath of the Wild's videos). TAA_FILE is the game's copy of it.
   1. Objects replaced faster than the frames in flight end: every one leaves the residency set, none before its time,
      and without waiting for another replacement.
   2. The compose draw a second time in one frame, on the picture the first one made (another format with HDR on): one
      anti-aliased scene a frame, so no scaler is built again. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include TAA_FILE

id<MTLLibrary> mtl_counted_library(id<MTLDevice> d, NSString *s, MTLCompileOptions *o, NSError **e) { return [d newLibraryWithSource:s options:o error:e]; }
id<MTLComputePipelineState> mtl_counted_compute(id<MTLDevice> d, id<MTLFunction> f, NSError **e) { return [d newComputePipelineStateWithFunction:f error:e]; }
id<MTLRenderPipelineState> mtl_counted_render(id<MTLDevice> d, MTLRenderPipelineDescriptor *p, NSError **e) { return [d newRenderPipelineStateWithDescriptor:p error:e]; }

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL " __VA_ARGS__); printf("\n"); return 1; } } while (0)
static id<MTLTexture> tex(id<MTLDevice> d, MTLPixelFormat f, unsigned w, unsigned h) {
    MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
    t.storageMode = MTLStorageModePrivate; t.usage = MTLTextureUsageShaderRead; return [d newTextureWithDescriptor:t];
}
static int retire(id<MTLDevice> d) {
    enum { PER_FRAME = 12, FRAMES = 45 };   // two rebuilds a frame, as long as after a video
    NSUInteger before = g.rs.allocationCount;
    __weak id<MTLTexture> first[PER_FRAME];
    for (int f = 0; f < FRAMES; f++) { @autoreleasepool {
        for (int i = 0; i < PER_FRAME; i++) {
            id<MTLTexture> t = tex(d, MTLPixelFormatR8Unorm, 16, 16);
            [g.rs addAllocation:t]; if (!f) first[i] = t;
            keep_old(t);
        }
        taa_frame_end();
        if (f < TAA_OLD - 1) for (int i = 0; i < PER_FRAME; i++) CHECK(first[i], "object %d gone after %d frames", i, f + 1);
    } }
    for (int f = 0; f <= TAA_OLD; f++) @autoreleasepool { taa_frame_end(); }
    CHECK(g.rs.allocationCount == before, "%lu replaced textures are still resident", (unsigned long)(g.rs.allocationCount - before));
    for (int i = 0; i < PER_FRAME; i++) CHECK(!first[i], "replaced texture %d was never released", i);
    return 0;
}
#ifdef TAA_COMPOSED_TWICE
static int composed_twice(id<MTLDevice> d) {
    enum { W = 640, H = 360 };
    id<MTLTexture> scene = tex(d, MTLPixelFormatRG11B10Float, W, H), again = tex(d, MTLPixelFormatRGBA16Float, W, H), depth = tex(d, MTLPixelFormatDepth32Float, W, H);
    taa_set(1); taa_set_fast(0); taa_frame_end();
    if (![MTLFXTemporalScalerDescriptor supportsMetal4FX:d]) return 0;
    id kept = nil; NSUInteger count = 0;
    for (int f = 0; f < 24; f++) { @autoreleasepool {
        float cam[84] = {0};
        cam[0] = cam[5] = cam[10] = 1; for (int j = 0; j < 4; j++) cam[12 + j * 5] = 1;
        cam[56] = .2; cam[57] = 2000; cam[62] = 16. / 9; cam[70] = 1; cam[72] = W; cam[73] = H;
        taa_note_camera(cam, 84); g.depth = depth;
        id<MTL4CommandAllocator> a = [d newCommandAllocator]; id<MTL4CommandBuffer> cb = [d newCommandBuffer];
        [cb beginCommandBufferWithAllocator:a];
        id<MTLTexture> out = taa_encode(cb, scene);
        CHECK(out, "frame %d: the scene was not anti-aliased", f);
        CHECK(taa_encode(cb, scene) == out, "frame %d: the same scene again gives another picture", f);
        CHECK(!taa_encode(cb, again), "frame %d: the composed picture was anti-aliased as a second scene", f);
        CHECK(taa_encode(cb, scene) == out, "frame %d: the scene after the second picture", f);
        [cb endCommandBuffer];
        if (!f) { kept = g.sc; count = g.rs.allocationCount; }
        CHECK(g.sc == kept && g.rs.allocationCount == count, "frame %d: the scaler was built again", f);
        taa_frame_end();
    } }
    CHECK(g.done == 24 && g.resets == 1, "%llu frames, %llu histories started over", (unsigned long long)g.done, (unsigned long long)g.resets);
    return 0;
}
#endif
int main(void) { @autoreleasepool {
    id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    if (!d || ![d supportsFamily:MTLGPUFamilyMetal4]) return 77;
    CHECK(setup(d), "setup");
#ifdef TAA_COMPOSED_TWICE
    if (composed_twice(d)) return 1;
#endif
    if (retire(d)) return 1;
    puts("ok"); return 0;
} }
