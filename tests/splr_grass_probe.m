#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "splr_grass.h"

/* Exercise the generated pair with an argument buffer, a nonzero initial count,
   and flags on either side of the instance count, as in an indexed draw. */
int main(void) { @autoreleasepool {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev) return 77;
    NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Args { uint _m0[5]; };\n"
        "struct spvDescriptorSetBuffer0 { device Args *cp_s0 [[id(0)]]; };\n"
        "kernel void main0(constant spvDescriptorSetBuffer0& spvDescriptorSet0 [[buffer(0)]],"
        " uint i [[thread_position_in_grid]]) {"
        " if (!i) { (*spvDescriptorSet0.cp_s0)._m0[1] = 0u; }"
        " if ((i & 3u) == 2u) atomic_fetch_add_explicit((device atomic_uint*)&(*spvDescriptorSet0.cp_s0)._m0[1], 1u, memory_order_relaxed); }";
    NSString *pair = splr_foliage_source(source);
    if (!pair || splr_foliage_source(nil) || splr_foliage_source(@"kernel void main0() {}") ||
        splr_foliage_source([source stringByAppendingString:source])) return 2;
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:pair options:nil error:&err];
    if (!lib) { NSLog(@"%@", err); return 3; }
    id<MTLFunction> fn = [lib newFunctionWithName:@"main0"];
    id<MTLComputePipelineState> append = [dev newComputePipelineStateWithFunction:fn error:&err];
    id<MTLComputePipelineState> clear = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"splr_reset_count"] error:&err];
    if (!append || !clear) { NSLog(@"%@", err); return 4; }
    id<MTLArgumentEncoder> ae = [fn newArgumentEncoderWithBufferIndex:0];
    id<MTLBuffer> args = [dev newBufferWithLength:ae.encodedLength options:MTLResourceStorageModeShared];
    id<MTLBuffer> draw = [dev newBufferWithLength:20 options:MTLResourceStorageModeShared];
    [ae setArgumentBuffer:args offset:0];
    [ae setBuffer:draw offset:0 atIndex:0];
    uint32_t *out = draw.contents;
    for (int i = 0; i < 5; i++) out[i] = 100 + i;
    id<MTLCommandQueue> q = [dev newCommandQueue];
    for (unsigned n = 2; n <= 64; n *= 2) {
        id<MTLCommandBuffer> cb = [q commandBuffer];
        id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
        [ce setBuffer:args offset:0 atIndex:0];
        [ce useResource:draw usage:MTLResourceUsageRead | MTLResourceUsageWrite];
        [ce setComputePipelineState:clear];
        [ce dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
        [ce memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [ce setComputePipelineState:append];
        [ce dispatchThreadgroups:MTLSizeMake(n,1,1) threadsPerThreadgroup:MTLSizeMake(32,1,1)];
        [ce endEncoding]; [cb commit]; [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) return 5;
        for (unsigned i = 0; i < 5; i++) if (out[i] != (i == 1 ? n * 8 : 100 + i)) return 6;
    }
    puts("6 instance count checks passed");
    return 0;
} }
