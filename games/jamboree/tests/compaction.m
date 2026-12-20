/* Optional local test. Supply three Metal source paths from the private seed in
   radius, single-counter, distance order. All vertex and buffer inputs are synthetic. */
#import <Metal/Metal.h>
#import "jamboree_vertex.h"
#include <assert.h>

enum { Capacity = 320, Bins = 3, Words = 20, Prefix = 3 };
typedef struct { uint32_t word[Words]; } Record;

static uint32_t bits(float x) {
    uint32_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}

static void draw(id<MTLDevice> device, id<MTLCommandQueue> queue, id<MTLRenderPipelineState> pipeline,
                 id<MTLArgumentEncoder> arguments, int pass, int count, int mode) {
    id<MTLBuffer> buffers[6];
    for (int i = 0; i < 6; ++i) {
        size_t len = i == 5 ? Bins * Capacity * sizeof(Record) : 65536;
        buffers[i] = [device newBufferWithLength:len options:MTLResourceStorageModeShared];
        memset(buffers[i].contents, 0, len);
    }
    uint32_t *c4 = buffers[0].contents, *c5 = buffers[1].contents, *totals = buffers[4].contents;
    Record *src = buffers[3].contents, *dst = buffers[5].contents;
    c4[24] = c4[29] = c5[0] = c5[15] = bits(1);
    c4[33] = 1;  // visibility mask
    c5[28] = bits(64);
    c5[30] = Capacity;
    c5[33] = Bins - 1;
    for (int j = 16; j < 28; ++j) c5[j] = bits(pass == 2 ? 64 : 0);
    c5[16] = bits(0.5f);
    c5[17] = bits(1.5f);
    int target[Capacity], seen[Capacity] = {0};
    uint32_t expected[Bins] = {0};
    for (int i = 0; i < count; ++i) {
        int level = mode == 0 ? 0 : i % Bins;
        int keep = mode == 0 || (mode == 1 && i % 5 != 2);
        for (int j = 0; j < Words; ++j) src[i].word[j] = bits(32 * i + j + 1);
        src[i].word[3] = src[i].word[12] = bits(0.25f + level);
        src[i].word[14] = keep;
        src[i].word[19] = i + 1;
        target[i] = pass == 0 ? 2 - level : pass == 1 ? 0 : level;
        if (keep) expected[target[i]]++;
    }
    for (int b = 0; b < Bins; ++b) totals[b] = Prefix;
    memset(dst, 0xa5, buffers[5].length);
    id<MTLBuffer> table = [device newBufferWithLength:arguments.encodedLength options:MTLResourceStorageModeShared];
    [arguments setArgumentBuffer:table offset:0];
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new];
    rp.renderTargetWidth = rp.renderTargetHeight = rp.defaultRasterSampleCount = 1;
    id<MTLCommandBuffer> cmd = [queue commandBuffer];
    id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rp];
    [enc setRenderPipelineState:pipeline];
    for (int i = 0; i < 6; ++i) {
        [arguments setBuffer:buffers[i] offset:0 atIndex:i];
        [enc useResource:buffers[i] usage:MTLResourceUsageRead | (i >= 4 ? MTLResourceUsageWrite : 0) stages:MTLRenderStageVertex];
    }
    [enc setVertexBuffer:table offset:0 atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:count];
    [enc endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    assert(cmd.status == MTLCommandBufferStatusCompleted);
    for (int b = 0; b < Bins; ++b) {
        if (totals[b] != Prefix + expected[b])
            fprintf(stderr, "pass %d, count %d, mode %d, bucket %d, got %u expected %u\n",
                    pass, count, mode, b, totals[b], Prefix + expected[b]);
        assert(totals[b] == Prefix + expected[b]);
        for (unsigned i = 0; i < Capacity; ++i) {
            Record r = dst[b * Capacity + i];
            if (i < Prefix || i >= totals[b]) {
                for (int j = 0; j < Words; ++j) assert(r.word[j] == 0xa5a5a5a5);
                continue;
            }
            unsigned index = r.word[19] - 1;
            assert(index < (unsigned)count && target[index] == b && !seen[index]);
            assert(memcmp(&r, src + index, sizeof r) == 0);
            seen[index] = 1;
        }
    }
    for (int i = 0; i < count; ++i) assert((uint32_t)seen[i] == src[i].word[14]);
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc != 4) return 2;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) return 77;
        id<MTLCommandQueue> queue = [device newCommandQueue];
        int counts[] = {1, 31, 32, 33, 97, 129, 257};
        for (int pass = 0; pass < 3; ++pass) {
            NSError *error = nil;
            NSString *src = [NSString stringWithContentsOfFile:@(argv[pass + 1])
                                                     encoding:NSUTF8StringEncoding error:&error];
            if (!src) { NSLog(@"%@", error); return 1; }
            NSString *vertex = jamboree_vertex_only(src);
            if (!vertex) { fprintf(stderr, "Missing vertex entry in pass %d\n", pass); return 1; }
            id<MTLLibrary> lib = [device newLibraryWithSource:vertex options:nil error:&error];
            if (!lib) { NSLog(@"%@", error); return 1; }
            MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
            desc.vertexFunction = [lib newFunctionWithName:@"main0"];
            desc.rasterizationEnabled = NO;
            id<MTLRenderPipelineState> pipeline = [device newRenderPipelineStateWithDescriptor:desc error:&error];
            if (!pipeline) { NSLog(@"%@", error); return 1; }
            id<MTLArgumentEncoder> args = [desc.vertexFunction newArgumentEncoderWithBufferIndex:0];
            for (unsigned i = 0; i < sizeof counts / sizeof *counts; ++i)
                for (int mode = 0; mode < 3; ++mode) @autoreleasepool {
                    draw(device, queue, pipeline, args, pass, counts[i], mode);
                }
            printf("Vertex compaction pass %d OK\n", pass);
        }
        return 0;
    }
}
