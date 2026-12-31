// tests/test_xlate_matrix_registers.py's probe: runs kernel main0 of a translated compute shader once on pools of guest
// memory, <start address>=<file> each, and writes them back to their files. <arguments>: what each entry of the shader's
// argument buffer is, t the table of pools (nvn_mtl.m gmem_map_gpu) or l the raw write log. Exit 77: no Metal 4 GPU.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ENTRIES 4096   // of the table: start, end (exclusive), what turns a guest address into the GPU's, 0

int main(int argc, char **argv) { @autoreleasepool {
    if (argc < 6) { fprintf(stderr, "usage: xlate_warp_probe <shader.metal> <arguments> <threads> <groups> <start>=<file>...\n"); return 2; }
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev || ![dev supportsFamily:MTLGPUFamilyMetal4]) return 77;
    NSError *e = nil;
    MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;   // as the app compiles
    id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:&e] options:o error:&e];
    id<MTLFunction> fn = [lib newFunctionWithName:@"main0"];
    id<MTLComputePipelineState> ps = fn ? [dev newComputePipelineStateWithFunction:fn error:&e] : nil;
    if (!ps) { fprintf(stderr, "no pipeline: %s\n", e.description.UTF8String); return 2; }
    id<MTLBuffer> table = [dev newBufferWithLength:ENTRIES * 32 options:MTLResourceStorageModeShared];
    id<MTLBuffer> log = [dev newBufferWithLength:1026 * 4 options:MTLResourceStorageModeShared];
    id<MTLBuffer> args = [dev newBufferWithLength:64 * 8 options:MTLResourceStorageModeShared];
    uint64_t *t = table.contents;
    for (int i = 1; i < ENTRIES; i++) t[i * 4] = ~0ull;
    ((uint32_t *)t)[4] = ENTRIES;
    id<MTLCommandBuffer> cb = [[dev newCommandQueue] commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
    NSMutableDictionary<NSString *, id<MTLBuffer>> *pools = [NSMutableDictionary dictionary];
    for (int i = 5; i < argc; i++) {
        char *name; uint64_t start = strtoull(argv[i], &name, 0); NSString *path = @(name + 1);
        NSData *d = [NSData dataWithContentsOfFile:path];
        id<MTLBuffer> b = pools[path] = [dev newBufferWithBytes:d.bytes length:d.length options:MTLResourceStorageModeShared];
        memcpy(t + (i - 4) * 4, (uint64_t[]){start, start + d.length, b.gpuAddress - start}, 24);
        [ce useResource:b usage:MTLResourceUsageRead | MTLResourceUsageWrite];
    }
    for (int i = 0; argv[2][i]; i++) ((uint64_t *)args.contents)[i] = argv[2][i] == 't' ? table.gpuAddress : log.gpuAddress;
    [ce useResource:table usage:MTLResourceUsageRead]; [ce useResource:log usage:MTLResourceUsageRead | MTLResourceUsageWrite];
    [ce setComputePipelineState:ps]; [ce setBuffer:args offset:0 atIndex:0];
    [ce dispatchThreadgroups:MTLSizeMake(strtoul(argv[4], NULL, 0), 1, 1) threadsPerThreadgroup:MTLSizeMake(strtoul(argv[3], NULL, 0), 1, 1)];
    [ce endEncoding]; [cb commit]; [cb waitUntilCompleted];
    if (cb.error) { fprintf(stderr, "GPU: %s\n", cb.error.description.UTF8String); return 2; }
    for (NSString *path in pools) [[NSData dataWithBytes:pools[path].contents length:pools[path].length] writeToFile:path atomically:YES];
    return 0;
} }
