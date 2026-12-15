// tests/test_xlate_hmma_matrix.py's probe: kernel hmma_check (in <lib.metallib>) runs the translator's per-lane HMMA helper
// (hmma_orig) and TensorMsl.cs's matrix-unit body (hmma_new) on the same fragments, random halves then arbitrary half bit
// patterns (no NaN inputs), and this prints how many result halves differ. Exit 77: no Metal 4 GPU.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 2) { fprintf(stderr, "usage: xlate_hmma_probe <lib.metallib>\n"); return 2; }
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev || ![dev supportsFamily:MTLGPUFamilyMetal4]) return 77;
    NSError *e = nil;
    id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&e];
    id<MTLFunction> fn = [lib newFunctionWithName:@"hmma_check"];
    id<MTLComputePipelineState> ps = fn ? [dev newComputePipelineStateWithFunction:fn error:&e] : nil;
    if (!ps) { fprintf(stderr, "no pipeline: %s\n", e.description.UTF8String); return 2; }
    id<MTLCommandQueue> q = [dev newCommandQueue];
    const uint32_t n = 128 * 4096;
    id<MTLBuffer> in = [dev newBufferWithLength:n * 32 options:MTLResourceStorageModeShared];
    id<MTLBuffer> out = [dev newBufferWithLength:n * 16 options:MTLResourceStorageModeShared];
    uint64_t total = 0, differ = 0;
    for (int pass = 0; pass < 2; pass++) {
        uint16_t *h = in.contents; srand(11 + pass);
        for (uint32_t i = 0; i < n * 16; i++) {
            if (!pass) { __fp16 x = (__fp16)(((rand() % 20001) - 10000) / 2500.0f); memcpy(&h[i], &x, 2); }
            else { uint16_t x; do x = (uint16_t)(rand() & 0xffff); while ((x & 0x7c00) == 0x7c00 && (x & 0x3ff)); h[i] = x; }
        }
        id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
        [ce setComputePipelineState:ps]; [ce setBuffer:in offset:0 atIndex:0]; [ce setBuffer:out offset:0 atIndex:1];
        [ce dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(128, 1, 1)];
        [ce endEncoding]; [cb commit]; [cb waitUntilCompleted];
        if (cb.error) { fprintf(stderr, "GPU: %s\n", cb.error.description.UTF8String); return 2; }
        const uint16_t *o = out.contents;
        for (uint32_t i = 0; i < n; i++) for (int k = 0; k < 4; k++) { total++; differ += o[i * 8 + k] != o[i * 8 + 4 + k]; }
    }
    printf("%llu halves, %llu differ\n", (unsigned long long)total, (unsigned long long)differ);
    return differ ? 1 : 0;
} }
