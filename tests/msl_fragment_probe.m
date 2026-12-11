// msl_fragment_probe <msl file> [entry]: draws one pixel of an RGBA32Float target with the fragment function of a
// translated MSL file (one that reads no buffer, texture or stage input, as a translator test's fixture) and prints its
// four values. The MSL is compiled with the options the runtime compiles translated shaders with (nvn_mtl.m
// totk_precise_opts: safe math, invariance kept). Used by tests/test_translator_recipes.py: a 64-bit float fixture's
// result computed on the GPU, not read from the MSL text.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>

static NSString *const kVertex =
    @"#include <metal_stdlib>\n"
     "using namespace metal;\n"
     "vertex float4 probe_vertex(uint i [[vertex_id]]) {\n"
     "    float2 q = float2(float((i << 1) & 2), float(i & 2));\n"
     "    return float4(q * 2.0 - 1.0, 0.0, 1.0);\n"
     "}\n";

static int fail(const char *what, NSError *error) {
    fprintf(stderr, "%s: %s\n", what, error ? error.localizedDescription.UTF8String : "failed");
    return 1;
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc < 2) {
            fprintf(stderr, "usage: %s <msl file> [entry]\n", argv[0]);
            return 2;
        }
        NSError *error = nil;
        NSString *source = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:&error];
        if (!source) return fail("read", error);
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) {
            fprintf(stderr, "no Metal device\n");
            return 3;
        }
        MTLCompileOptions *options = [MTLCompileOptions new];
        options.preserveInvariance = YES;
        options.mathMode = MTLMathModeSafe;   // macOS 26 only (Metal 4), as the runtime
        id<MTLLibrary> fragmentLibrary = [device newLibraryWithSource:source options:options error:&error];
        if (!fragmentLibrary) return fail("fragment library", error);
        id<MTLLibrary> vertexLibrary = [device newLibraryWithSource:kVertex options:options error:&error];
        if (!vertexLibrary) return fail("vertex library", error);
        MTLRenderPipelineDescriptor *pipelineDescriptor = [MTLRenderPipelineDescriptor new];
        pipelineDescriptor.vertexFunction = [vertexLibrary newFunctionWithName:@"probe_vertex"];
        pipelineDescriptor.fragmentFunction = [fragmentLibrary newFunctionWithName:@(argc > 2 ? argv[2] : "main0")];
        if (!pipelineDescriptor.fragmentFunction) return fail("no fragment function of that name", nil);
        pipelineDescriptor.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        id<MTLRenderPipelineState> pipeline = [device newRenderPipelineStateWithDescriptor:pipelineDescriptor error:&error];
        if (!pipeline) return fail("pipeline", error);
        MTLTextureDescriptor *targetDescriptor =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
        targetDescriptor.usage = MTLTextureUsageRenderTarget;
        targetDescriptor.storageMode = MTLStorageModePrivate;
        id<MTLTexture> target = [device newTextureWithDescriptor:targetDescriptor];
        id<MTLBuffer> readback = [device newBufferWithLength:16 options:MTLResourceStorageModeShared];
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = target;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(-1, -1, -1, -1);
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        id<MTLRenderCommandEncoder> draw = [commands renderCommandEncoderWithDescriptor:pass];
        [draw setRenderPipelineState:pipeline];
        [draw drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [draw endEncoding];
        id<MTLBlitCommandEncoder> copy = [commands blitCommandEncoder];
        [copy copyFromTexture:target sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(1, 1, 1) toBuffer:readback destinationOffset:0 destinationBytesPerRow:16
                   destinationBytesPerImage:16];
        [copy endEncoding];
        [commands commit];
        [commands waitUntilCompleted];
        if (commands.status != MTLCommandBufferStatusCompleted) return fail("GPU", commands.error);
        const float *value = readback.contents;
        printf("%.9g %.9g %.9g %.9g\n", value[0], value[1], value[2], value[3]);
    }
    return 0;
}
