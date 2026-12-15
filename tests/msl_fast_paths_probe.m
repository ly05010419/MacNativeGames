// tests/test_msl_fast_paths.py's probe for shared/.../msl_fast_paths.h.
//   rewrite <in.metal> <out.metal>: msl_fast_paths on the file; prints "hmma N cas M change C" (C: msl_fast_paths_change).
//   hmma <lib.metallib>: kernel hmma_check runs the original helper (hmma_orig) and the rewritten one (hmma_new) on the
//     same fragments, random halves then arbitrary half bit patterns (no NaN inputs); prints the halves that differ.
//   cas <lib.metallib>: kernels cas_orig / cas_new swap 0 -> i + 100 in word i of a table whose odd words hold i + 7;
//     prints whether the returned values and the tables are the same.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
#include "../shared/third_party/d2r_gfx/gfx/nvn/msl_fast_paths.h"

static int rewrite(const char *in, const char *out) {
    NSString *src = [NSString stringWithContentsOfFile:@(in) encoding:NSUTF8StringEncoding error:nil];
    if (!src) { fprintf(stderr, "cannot read %s\n", in); return 2; }
    NSString *fast = msl_fast_paths(src); uint64_t hmma, cas; msl_fast_count(&hmma, &cas);
    int change = msl_fast_paths_change([src dataUsingEncoding:NSUTF8StringEncoding]);
    if (![fast writeToFile:@(out) atomically:NO encoding:NSUTF8StringEncoding error:nil]) { fprintf(stderr, "cannot write %s\n", out); return 2; }
    printf("hmma %llu cas %llu change %d\n", (unsigned long long)hmma, (unsigned long long)cas, change);
    return 0;
}

static id<MTLComputePipelineState> pipeline(id<MTLDevice> dev, id<MTLLibrary> lib, NSString *name) {
    NSError *e = nil; id<MTLFunction> fn = [lib newFunctionWithName:name];
    id<MTLComputePipelineState> ps = fn ? [dev newComputePipelineStateWithFunction:fn error:&e] : nil;
    if (!ps) { fprintf(stderr, "no pipeline for %s: %s\n", name.UTF8String, e.description.UTF8String); exit(2); }
    return ps;
}

static void run(id<MTLCommandQueue> q, id<MTLComputePipelineState> ps, NSArray<id<MTLBuffer>> *buffers, NSUInteger threads, NSUInteger group) {
    id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
    [ce setComputePipelineState:ps];
    for (NSUInteger i = 0; i < buffers.count; i++) [ce setBuffer:buffers[i] offset:0 atIndex:i];
    [ce dispatchThreads:MTLSizeMake(threads, 1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
    [ce endEncoding]; [cb commit]; [cb waitUntilCompleted];
    if (cb.error) { fprintf(stderr, "GPU: %s\n", cb.error.description.UTF8String); exit(2); }
}

static int hmma(id<MTLDevice> dev, id<MTLLibrary> lib) {
    id<MTLComputePipelineState> ps = pipeline(dev, lib, @"hmma_check");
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
        run(q, ps, @[in, out], n, 128);
        const uint16_t *o = out.contents;
        for (uint32_t i = 0; i < n; i++) for (int k = 0; k < 4; k++) { total++; differ += o[i * 8 + k] != o[i * 8 + 4 + k]; }
    }
    printf("%llu halves, %llu differ\n", (unsigned long long)total, (unsigned long long)differ);
    return differ ? 1 : 0;
}

static int cas(id<MTLDevice> dev, id<MTLLibrary> lib) {
    id<MTLCommandQueue> q = [dev newCommandQueue];
    const uint32_t n = 4096;
    uint32_t got[2][n], table[2][n];
    NSArray *names = @[@"cas_orig", @"cas_new"];
    for (int v = 0; v < 2; v++) {
        id<MTLBuffer> t = [dev newBufferWithLength:n * 4 options:MTLResourceStorageModeShared], o = [dev newBufferWithLength:n * 4 options:MTLResourceStorageModeShared];
        uint32_t *w = t.contents; for (uint32_t i = 0; i < n; i++) w[i] = i & 1 ? i + 7 : 0;
        run(q, pipeline(dev, lib, names[v]), @[t, o], n, 64);
        memcpy(got[v], o.contents, sizeof got[v]); memcpy(table[v], t.contents, sizeof table[v]);
    }
    int same = !memcmp(got[0], got[1], sizeof got[0]) && !memcmp(table[0], table[1], sizeof table[0]);
    int expected = 1; for (uint32_t i = 0; i < n; i++) expected &= got[0][i] == (i & 1 ? i + 7 : 0) && table[0][i] == (i & 1 ? i + 7 : i + 100);
    printf("cas results %s, original as expected %s\n", same ? "same" : "DIFFER", expected ? "yes" : "no");
    return same && expected ? 0 : 1;
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc == 4 && !strcmp(argv[1], "rewrite")) return rewrite(argv[2], argv[3]);
    if (argc != 3) { fprintf(stderr, "usage: rewrite <in> <out> | hmma <lib> | cas <lib>\n"); return 2; }
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev || ![dev supportsFamily:MTLGPUFamilyMetal4]) return 77;
    NSError *e = nil; id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[2])] error:&e];
    if (!lib) { fprintf(stderr, "library: %s\n", e.description.UTF8String); return 2; }
    if (!strcmp(argv[1], "hmma")) return hmma(dev, lib);
    if (!strcmp(argv[1], "cas")) return cas(dev, lib);
    return 2;
} }
