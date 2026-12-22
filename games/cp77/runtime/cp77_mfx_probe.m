// Offline MetalFX and Metal 4 instrumentation probes for the native 1080p path.
// This is a measurement harness; it is not linked into the game.
//
//   cp77-mfx-probe scale      broad scale range versus 1.00-1.00
//   cp77-mfx-probe jitter     jitteredMotionVectorsEnabled off versus on
//   cp77-mfx-probe passgpu    MTL4 render timestamps (none|relaxed|precise)
#import <Metal/Metal.h>
// The current SDK header supplies relaxed and precise. Keep an explicit local
// baseline tag so the harness can express the no-timestamp control cleanly.
#ifndef MTL4TimestampGranularityNone
typedef NS_ENUM(NSInteger, CP77ProbeTimestampGranularityHost) {
    CP77ProbeTimestampGranularityNone = -1
};
static const NSInteger MTL4TimestampGranularityNone = -1;
#endif

#import <MetalFX/MetalFX.h>
#import <Foundation/Foundation.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exit_reason.h"

enum {
    CP77_PROBE_WIDTH = 1920,
    CP77_PROBE_HEIGHT = 1080,
    CP77_PROBE_WARMUP = 10,
    CP77_PROBE_FRAMES = 80,
    CP77_PROBE_HEAP_ENTRIES = 8
};

static void fail(NSString *message) __attribute__((noreturn));
static void fail(NSString *message) {
    fprintf(stderr, "{\"status\":\"fail\",\"message\":\"%s\"}\n",
            message.UTF8String ? message.UTF8String : "unknown error");
    mng_fail(EXIT_FAILURE, "exit-probe", "%s", message.UTF8String ? message.UTF8String : "unknown error");
}

typedef struct {
    id<MTL4FXTemporalScaler> scaler;
    id<MTLTexture> output;
    id<MTLBuffer> host;
    double times[CP77_PROBE_FRAMES];
    uint64_t checksum;
} mfx_arm;

typedef struct {
    const char *a_name;
    const char *b_name;
    double a_p50, a_p95, b_p50, b_p95;
    double delta_p50;
    BOOL checksum_equal;
    uint64_t a_checksum, b_checksum;
} ab_result;

static id<MTLTexture> make_private(id<MTLDevice> device, MTLPixelFormat format,
                                   MTLTextureUsage usage) {
    MTLTextureDescriptor *desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:format width:CP77_PROBE_WIDTH
        height:CP77_PROBE_HEIGHT mipmapped:NO];
    desc.usage = usage;
    desc.storageMode = MTLStorageModePrivate;
    id<MTLTexture> texture = [device newTextureWithDescriptor:desc];
    if (!texture) fail(@"texture allocation failed");
    return texture;
}

static id<MTLTexture> make_shared(id<MTLDevice> device, MTLPixelFormat format,
                                  MTLTextureUsage usage) {
    MTLTextureDescriptor *desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:format width:CP77_PROBE_WIDTH
        height:CP77_PROBE_HEIGHT mipmapped:NO];
    desc.usage = usage;
    desc.storageMode = MTLStorageModeShared;
    id<MTLTexture> texture = [device newTextureWithDescriptor:desc];
    if (!texture) fail(@"texture allocation failed");
    return texture;
}

static id<MTLBuffer> make_host(id<MTLDevice> device) {
    id<MTLBuffer> buffer = [device
        newBufferWithLength:CP77_PROBE_WIDTH * CP77_PROBE_HEIGHT * 8
        options:MTLResourceStorageModeShared];
    if (!buffer) fail(@"host buffer allocation failed");
    return buffer;
}

static uint32_t next_hash(uint32_t *state) {
    uint32_t value = *state;
    value ^= value << 13; value ^= value >> 17; value ^= value << 5;
    *state = value;
    return value;
}

static void fill_inputs(id<MTLTexture> color, id<MTLTexture> depth,
                        id<MTLTexture> motion, id<MTLTexture> mask) {
    const NSUInteger count = CP77_PROBE_WIDTH * CP77_PROBE_HEIGHT;
    uint16_t *color_bytes = malloc(count * 8);
    float *depth_bytes = malloc(count * 4);
    uint16_t *motion_bytes = malloc(count * 4);
    uint8_t *mask_bytes = malloc(count);
    if (!color_bytes || !depth_bytes || !motion_bytes || !mask_bytes)
        fail(@"host staging failed");

    uint32_t state = 0x63443177u;
    for (NSUInteger y = 0; y < CP77_PROBE_HEIGHT; ++y) {
        for (NSUInteger x = 0; x < CP77_PROBE_WIDTH; ++x) {
            const NSUInteger at = y * CP77_PROBE_WIDTH + x;
            const float rf = 0.35f + 0.20f * (float)x / (float)(CP77_PROBE_WIDTH - 1);
            const float gf = 0.25f + 0.20f * (float)y / (float)(CP77_PROBE_HEIGHT - 1);
            const float bf = 0.20f + 0.02f * (float)(next_hash(&state) & 255) / 255.0f;
            uint16_t r, g, b, a;
            memcpy(&r, &rf, sizeof(r)); memcpy(&g, &gf, sizeof(g));
            memcpy(&b, &bf, sizeof(b));
            const float af = 1.0f; memcpy(&a, &af, sizeof(a));
            color_bytes[at * 4 + 0] = r; color_bytes[at * 4 + 1] = g;
            color_bytes[at * 4 + 2] = b; color_bytes[at * 4 + 3] = a;

            depth_bytes[at] = 0.05f + 0.92f * (float)(x + y) /
                              (float)(CP77_PROBE_WIDTH + CP77_PROBE_HEIGHT - 2);

            // Small, nonzero vectors make the jitter subtraction observable. The
            // guest supplies scale 1920,1080 in the observed CP77 native path.
            const float mx = ((float)(next_hash(&state) % 1001) - 500.0f) * 0.00002f;
            const float my = ((float)(next_hash(&state) % 1001) - 500.0f) * 0.00002f;
            memcpy(&motion_bytes[at * 2 + 0], &mx, sizeof(mx));
            memcpy(&motion_bytes[at * 2 + 1], &my, sizeof(my));
            mask_bytes[at] = (uint8_t)(next_hash(&state) & 255);
        }
    }

    [color replaceRegion:MTLRegionMake2D(0, 0, CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT)
            mipmapLevel:0 withBytes:color_bytes bytesPerRow:CP77_PROBE_WIDTH * 8];
    [depth replaceRegion:MTLRegionMake2D(0, 0, CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT)
            mipmapLevel:0 withBytes:depth_bytes bytesPerRow:CP77_PROBE_WIDTH * 4];
    [motion replaceRegion:MTLRegionMake2D(0, 0, CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT)
            mipmapLevel:0 withBytes:motion_bytes bytesPerRow:CP77_PROBE_WIDTH * 4];
    [mask replaceRegion:MTLRegionMake2D(0, 0, CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT)
            mipmapLevel:0 withBytes:mask_bytes bytesPerRow:CP77_PROBE_WIDTH];
    free(color_bytes); free(depth_bytes); free(motion_bytes); free(mask_bytes);
}

static void private_copy(id<MTLDevice> device, id<MTLCommandQueue> queue,
                         id<MTLResidencySet> residency, id<MTLTexture> source,
                         id<MTLTexture> destination) {
    (void)device;
    [residency addAllocation:source];
    [residency addAllocation:destination];
    [residency commit];
    id<MTLCommandBuffer> command = [queue commandBuffer];
    command.label = @"cp77 probe private copy";
    if (!command) fail(@"copy command allocation failed");
    id<MTLBlitCommandEncoder> encoder = [command blitCommandEncoder];
    [encoder copyFromTexture:source sourceSlice:0 sourceLevel:0
        sourceOrigin:MTLOriginMake(0, 0, 0)
        sourceSize:MTLSizeMake(CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT, 1)
        toTexture:destination destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    [encoder endEncoding];
    __block NSError *execution_error = nil;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [command addCompletedHandler:^(id<MTLCommandBuffer> completed) {
        execution_error = completed.error;
        dispatch_semaphore_signal(done);
    }];
    [command commit];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    if (execution_error) fail(execution_error.localizedDescription);
}

static uint64_t texture_checksum(id<MTLCommandQueue> queue,
                                 id<MTLResidencySet> residency,
                                 id<MTLTexture> source, id<MTLBuffer> destination) {
    [residency addAllocation:source];
    [residency addAllocation:destination];
    [residency commit];
    id<MTLCommandBuffer> command = [queue commandBuffer];
    if (!command) fail(@"checksum command allocation failed");
    id<MTLBlitCommandEncoder> encoder = [command blitCommandEncoder];
    [encoder copyFromTexture:source sourceSlice:0 sourceLevel:0
        sourceOrigin:MTLOriginMake(0, 0, 0)
        sourceSize:MTLSizeMake(CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT, 1)
        toBuffer:destination destinationOffset:0
        destinationBytesPerRow:CP77_PROBE_WIDTH * 8
        destinationBytesPerImage:CP77_PROBE_WIDTH * CP77_PROBE_HEIGHT * 8];
    [encoder endEncoding];
    __block NSError *execution_error = nil;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [command addCompletedHandler:^(id<MTLCommandBuffer> completed) {
        execution_error = completed.error;
        dispatch_semaphore_signal(done);
    }];
    [command commit];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    if (execution_error) fail(execution_error.localizedDescription);

    const uint64_t *pixels = (const uint64_t *)destination.contents;
    uint64_t checksum = 0;
    for (NSUInteger i = 0; i < CP77_PROBE_WIDTH * CP77_PROBE_HEIGHT; ++i)
        checksum += pixels[i];
    return checksum;
}

static void commit_and_wait(id<MTL4CommandQueue> queue,
                            id<MTL4CommandBuffer> command, double *gpu_ms);

static uint64_t mtl4_texture_checksum(id<MTL4CommandQueue> queue,
                                      id<MTLResidencySet> residency,
                                      id<MTLTexture> source,
                                      id<MTLBuffer> destination) {
    id<MTL4CommandBuffer> command = [queue.device newCommandBuffer];
    if (!command) fail(@"checksum command buffer failed");
    [command beginCommandBufferWithAllocator:[queue.device newCommandAllocatorWithDescriptor:
        [MTL4CommandAllocatorDescriptor new] error:nil]];
    [command useResidencySet:residency];
    id<MTL4ComputeCommandEncoder> encoder = [command computeCommandEncoder];
    if (!encoder) fail(@"checksum encoder failed");
    [encoder copyFromTexture:source sourceSlice:0 sourceLevel:0
        sourceOrigin:MTLOriginMake(0, 0, 0)
        sourceSize:MTLSizeMake(CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT, 1)
        toBuffer:destination destinationOffset:0
        destinationBytesPerRow:CP77_PROBE_WIDTH * 8
        destinationBytesPerImage:CP77_PROBE_WIDTH * CP77_PROBE_HEIGHT * 8];
    [encoder endEncoding];
    [command endCommandBuffer];
    commit_and_wait(queue, command, NULL);
    const uint64_t *pixels = (const uint64_t *)destination.contents;
    uint64_t checksum = 0;
    for (NSUInteger i = 0; i < CP77_PROBE_WIDTH * CP77_PROBE_HEIGHT; ++i)
        checksum += pixels[i];
    if (getenv("CP77_PROBE_DEBUG")) {
            fprintf(stderr, "first pixel raw=%08llx\n",
                (unsigned long long)pixels[0]);
    }
    return checksum;
}

static double percentile(double *values, NSUInteger count, double fraction) {
    double *copy = malloc(count * sizeof(*copy));
    if (!copy) fail(@"sort staging failed");
    memcpy(copy, values, count * sizeof(*copy));
    for (NSUInteger i = 1; i < count; ++i) {
        double value = copy[i];
        NSUInteger j = i;
        while (j > 0 && copy[j - 1] > value) { copy[j] = copy[j - 1]; --j; }
        copy[j] = value;
    }
    const double result = copy[(NSUInteger)(fraction * (double)(count - 1) + 0.5)];
    free(copy);
    return result;
}

static id<MTL4Compiler> make_compiler(id<MTLDevice> device) {
    NSError *error = nil;
    id<MTL4Compiler> compiler = [device newCompilerWithDescriptor:
        [MTL4CompilerDescriptor new] error:&error];
    if (!compiler) fail(error.localizedDescription ?: @"Metal 4 compiler failed");
    return compiler;
}

static id<MTL4FXTemporalScaler> make_scaler(id<MTLDevice> device,
                                            id<MTL4Compiler> compiler,
                                            BOOL lock_scale, BOOL jittered_motion,
                                            BOOL reactive_mask) {
    MTLFXTemporalScalerDescriptor *desc = [MTLFXTemporalScalerDescriptor new];
    desc.colorTextureFormat = MTLPixelFormatRGBA16Float;
    desc.depthTextureFormat = MTLPixelFormatDepth32Float;
    desc.motionTextureFormat = MTLPixelFormatRG16Float;
    desc.outputTextureFormat = MTLPixelFormatRGBA16Float;
    desc.inputWidth = CP77_PROBE_WIDTH;
    desc.inputHeight = CP77_PROBE_HEIGHT;
    desc.outputWidth = CP77_PROBE_WIDTH;
    desc.outputHeight = CP77_PROBE_HEIGHT;
    desc.autoExposureEnabled = NO;
    desc.requiresSynchronousInitialization = YES;
    desc.inputContentPropertiesEnabled = YES;
    desc.inputContentMinScale = lock_scale ? 1.0f : 1.0f;
    desc.inputContentMaxScale = lock_scale ? 1.0f :
        [MTLFXTemporalScalerDescriptor supportedInputContentMaxScaleForDevice:device];
    if (reactive_mask) {
        desc.reactiveMaskTextureEnabled = YES;
        desc.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
    }
#if defined(__MAC_27_0)   /* the SDK of macOS 26 has neither this nor the offsets below */
    if (@available(macOS 27.0, *))
        desc.jitteredMotionVectorsEnabled = jittered_motion;
#else
    (void)jittered_motion;
#endif
    NSError *error = nil;
    id<MTL4FXTemporalScaler> scaler = [desc newTemporalScalerWithDevice:device
                                                               compiler:compiler];
    if (!scaler) fail(error.localizedDescription ?: @"temporal scaler creation failed");
    return scaler;
}

static mfx_arm make_arm(id<MTLDevice> device, id<MTL4Compiler> compiler,
                        BOOL lock_scale, BOOL jittered_motion,
                        BOOL reactive_mask) {
    mfx_arm arm;
    arm.scaler = make_scaler(device, compiler, lock_scale, jittered_motion,
                             reactive_mask);
    arm.output = make_private(device, MTLPixelFormatRGBA16Float,
        MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead);
    arm.host = make_host(device);
    arm.checksum = 0;
    memset(arm.times, 0, sizeof(arm.times));
    return arm;
}

static void encode_arm(mfx_arm *arm, id<MTLTexture> color, id<MTLTexture> depth,
                       id<MTLTexture> motion, id<MTLTexture> mask,
                       NSUInteger frame,
                       id<MTL4CommandBuffer> command) {
    id<MTL4FXTemporalScaler> scaler = arm->scaler;
    scaler.colorTexture = color;
    scaler.depthTexture = depth;
    scaler.motionTexture = motion;
    scaler.reactiveMaskTexture = mask;
    scaler.outputTexture = arm->output;
    scaler.inputContentWidth = CP77_PROBE_WIDTH;
    scaler.inputContentHeight = CP77_PROBE_HEIGHT;
#if defined(__MAC_27_0)
    if (@available(macOS 27.0, *)) {
        scaler.outputOffsetX = 0;
        scaler.outputOffsetY = 0;
    }
#endif
    scaler.motionVectorScaleX = (float)CP77_PROBE_WIDTH;
    scaler.motionVectorScaleY = (float)CP77_PROBE_HEIGHT;
    scaler.jitterOffsetX = ((frame & 1) ? -0.00708008f : -0.109863f);
    scaler.jitterOffsetY = ((frame & 1) ? 0.398563f : -0.481812f);
    scaler.preExposure = 1.0f;
    scaler.depthReversed = YES;
    scaler.reset = frame == 0;
    [scaler encodeToCommandBuffer:command];
}

static void commit_and_wait(id<MTL4CommandQueue> queue,
                            id<MTL4CommandBuffer> command, double *gpu_ms) {
    MTL4CommitOptions *options = [MTL4CommitOptions new];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block NSError *execution_error = nil;
    __block double elapsed_ms = -1.0;
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        execution_error = feedback.error;
        if (feedback.GPUStartTime > 0 && feedback.GPUEndTime > 0)
            elapsed_ms = (feedback.GPUEndTime - feedback.GPUStartTime) * 1e3;
        dispatch_semaphore_signal(done);
    }];
    id<MTL4CommandBuffer> commands[1] = {command};
    [queue commit:commands count:1 options:options];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    if (execution_error) fail(execution_error.localizedDescription);
    if (gpu_ms) *gpu_ms = elapsed_ms;
}

static void run_ab(id<MTLDevice> device, id<MTL4CommandQueue> queue,
                   id<MTLCommandQueue> copy_queue,
                   id<MTLResidencySet> residency, mfx_arm *a, mfx_arm *b,
                   id<MTLTexture> color, id<MTLTexture> depth,
                   id<MTLTexture> motion, id<MTLTexture> mask) {
    id<MTL4CommandAllocator> allocator = [device newCommandAllocatorWithDescriptor:
        [MTL4CommandAllocatorDescriptor new] error:nil];
    if (!allocator) fail(@"command allocator failed");
    [residency addAllocation:a->output]; [residency addAllocation:a->host];
    [residency addAllocation:b->output]; [residency addAllocation:b->host];
    [residency commit];

    for (NSUInteger frame = 0; frame < CP77_PROBE_WARMUP + CP77_PROBE_FRAMES; ++frame) {
        for (int half = 0; half < 2; ++half) {
            const BOOL a_first = (frame & 1) == (NSUInteger)half;
            mfx_arm *arm = a_first ? a : b;
            [allocator reset];
            id<MTL4CommandBuffer> command = [device newCommandBuffer];
            if (!command) fail(@"command buffer failed");
            [command beginCommandBufferWithAllocator:allocator];
            [command useResidencySet:residency];
            encode_arm(arm, color, depth, motion, mask, frame, command);
            [command endCommandBuffer];
            double gpu_ms = -1.0;
            commit_and_wait(queue, command, &gpu_ms);
            const NSUInteger slot = frame - CP77_PROBE_WARMUP;
            if (frame >= CP77_PROBE_WARMUP) arm->times[slot] = gpu_ms;
        }
    }
    a->checksum = texture_checksum(copy_queue, residency, a->output, a->host);
    b->checksum = texture_checksum(copy_queue, residency, b->output, b->host);
}

static void print_ab(const char *probe, const ab_result *result) {
    printf("{\"status\":\"pass\",\"probe\":\"%s\",\"width\":%d,\"height\":%d,"
           "\"warmup_frames\":%d,\"measured_frames\":%d,"
           "\"a_name\":\"%s\",\"a_p50_ms\":%.4f,\"a_p95_ms\":%.4f,"
           "\"b_name\":\"%s\",\"b_p50_ms\":%.4f,\"b_p95_ms\":%.4f,"
           "\"delta_p50_ms\":%.4f,\"checksum_equal\":%s,"
           "\"a_checksum\":%llu,\"b_checksum\":%llu}\n",
           probe, CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT, CP77_PROBE_WARMUP,
           CP77_PROBE_FRAMES, result->a_name, result->a_p50, result->a_p95,
           result->b_name, result->b_p50, result->b_p95, result->delta_p50,
           result->checksum_equal ? "true" : "false",
           (unsigned long long)result->a_checksum,
           (unsigned long long)result->b_checksum);
}

static void run_scale_probe(id<MTLDevice> device, id<MTL4CommandQueue> queue,
                            id<MTLResidencySet> residency, id<MTLTexture> color,
                            id<MTLTexture> depth, id<MTLTexture> motion,
                            id<MTLTexture> mask, id<MTLCommandQueue> copy_queue) {
    id<MTL4Compiler> compiler = make_compiler(device);
    mfx_arm broad = make_arm(device, compiler, NO, NO, YES);
    mfx_arm locked = make_arm(device, compiler, YES, NO, YES);
    run_ab(device, queue, copy_queue, residency, &broad, &locked, color, depth, motion, mask);
    ab_result result = {
        .a_name = "range-1.00-3.00",
        .b_name = "range-1.00-1.00",
        .a_p50 = percentile(broad.times, CP77_PROBE_FRAMES, 0.50),
        .a_p95 = percentile(broad.times, CP77_PROBE_FRAMES, 0.95),
        .b_p50 = percentile(locked.times, CP77_PROBE_FRAMES, 0.50),
        .b_p95 = percentile(locked.times, CP77_PROBE_FRAMES, 0.95),
        .a_checksum = broad.checksum, .b_checksum = locked.checksum
    };
    result.delta_p50 = result.b_p50 - result.a_p50;
    result.checksum_equal = broad.checksum == locked.checksum;
    print_ab("cp77-mfx-scale-lock", &result);
}

static void run_jitter_probe(id<MTLDevice> device, id<MTL4CommandQueue> queue,
                             id<MTLResidencySet> residency, id<MTLTexture> color,
                             id<MTLTexture> depth, id<MTLTexture> motion,
                             id<MTLTexture> mask, id<MTLCommandQueue> copy_queue) {
    id<MTL4Compiler> compiler = make_compiler(device);
    mfx_arm direct = make_arm(device, compiler, YES, NO, YES);
    mfx_arm jittered = make_arm(device, compiler, YES, YES, YES);
    run_ab(device, queue, copy_queue, residency, &direct, &jittered, color, depth, motion, mask);
    ab_result result = {
        .a_name = "jittered-motion-vectors-off",
        .b_name = "jittered-motion-vectors-on",
        .a_p50 = percentile(direct.times, CP77_PROBE_FRAMES, 0.50),
        .a_p95 = percentile(direct.times, CP77_PROBE_FRAMES, 0.95),
        .b_p50 = percentile(jittered.times, CP77_PROBE_FRAMES, 0.50),
        .b_p95 = percentile(jittered.times, CP77_PROBE_FRAMES, 0.95),
        .a_checksum = direct.checksum, .b_checksum = jittered.checksum
    };
    result.delta_p50 = result.b_p50 - result.a_p50;
    result.checksum_equal = direct.checksum == jittered.checksum;
    print_ab("cp77-mfx-jitter", &result);
}

static NSString * const passgpu_source =
    @"#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "struct ProbeVertexOut {\n"
    "    float4 position [[position]];\n"
    "};\n"
    "vertex ProbeVertexOut probe_vertex(uint vertex_id [[vertex_id]]) {\n"
    "    const float2 positions[3] = {float2(-1.0, -1.0), float2(3.0, -1.0),\n"
    "                                 float2(-1.0, 3.0)};\n"
    "    ProbeVertexOut out;\n"
    "    out.position = float4(positions[vertex_id], 0.0, 1.0);\n"
    "    return out;\n"
    "}\n"
    "fragment half4 probe_fragment() {\n"
    "    return half4(half(0.25), half(0.5), half(0.75), half(1.0));\n"
    "}\n";

static id<MTLRenderPipelineState> make_render_pipeline(id<MTL4Compiler> compiler,
                                                       NSError **error) {
    MTL4LibraryDescriptor *library_descriptor = [MTL4LibraryDescriptor new];
    library_descriptor.source = passgpu_source;
    NSError *library_error = nil;
    id<MTLLibrary> library = [compiler newLibraryWithDescriptor:library_descriptor
                                                          error:&library_error];
    if (!library) fail(library_error.localizedDescription);
    MTL4LibraryFunctionDescriptor *vertex = [MTL4LibraryFunctionDescriptor new];
    vertex.name = @"probe_vertex"; vertex.library = library;
    MTL4LibraryFunctionDescriptor *fragment = [MTL4LibraryFunctionDescriptor new];
    fragment.name = @"probe_fragment"; fragment.library = library;
    MTL4RenderPipelineDescriptor *desc = [MTL4RenderPipelineDescriptor new];
    desc.vertexFunctionDescriptor = vertex;
    desc.fragmentFunctionDescriptor = fragment;
    desc.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
    id<MTLRenderPipelineState> pipeline = [compiler
        newRenderPipelineStateWithDescriptor:desc compilerTaskOptions:nil
                                       error:error];
    return pipeline;
}

static void run_passgpu_probe(id<MTLDevice> device, id<MTL4CommandQueue> queue,
                              id<MTLResidencySet> residency,
                              MTL4TimestampGranularity granularity) {
    id<MTL4Compiler> compiler = make_compiler(device);
    if (getenv("CP77_PROBE_DEBUG"))
        fprintf(stderr, "stage-boundary supported=%d timestamp-frequency=%llu\n",
                [device supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary],
                (unsigned long long)[device queryTimestampFrequency]);
    NSError *pipeline_error = nil;
    id<MTLRenderPipelineState> pipeline = make_render_pipeline(compiler,
                                                              &pipeline_error);
    if (!pipeline) fail(pipeline_error.localizedDescription);
    id<MTLTexture> output = make_private(device, MTLPixelFormatRGBA16Float,
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    id<MTLBuffer> host = make_host(device);
    MTL4CounterHeapDescriptor *heap_descriptor = [MTL4CounterHeapDescriptor new];
    heap_descriptor.type = MTL4CounterHeapTypeTimestamp;
    heap_descriptor.count = CP77_PROBE_HEAP_ENTRIES;
    NSError *heap_error = nil;
    id<MTL4CounterHeap> heap = nil;
    if (granularity != MTL4TimestampGranularityNone) {
        heap = [device newCounterHeapWithDescriptor:heap_descriptor
                                              error:&heap_error];
        if (!heap) fail(heap_error.localizedDescription);
    }
    [residency addAllocation:output];
    [residency addAllocation:host];
    [residency commit];
    [queue addResidencySet:residency];

    id<MTL4CommandAllocator> allocator = [device newCommandAllocatorWithDescriptor:
        [MTL4CommandAllocatorDescriptor new] error:nil];
    if (!allocator) fail(@"command allocator failed");
    double vertex_to_fragment[CP77_PROBE_FRAMES];
    double fragment_to_pass_end[CP77_PROBE_FRAMES];
    double heap_span[CP77_PROBE_FRAMES], command_gpu[CP77_PROBE_FRAMES];
    NSUInteger valid = 0;
    double frequency = (double)[device queryTimestampFrequency];

    for (NSUInteger frame = 0; frame < CP77_PROBE_WARMUP + CP77_PROBE_FRAMES; ++frame) {
        if (heap) [heap invalidateCounterRange:NSMakeRange(0, CP77_PROBE_HEAP_ENTRIES)];
        [allocator reset];
        id<MTL4CommandBuffer> command = [device newCommandBuffer];
        if (!command) fail(@"command buffer failed");
        [command beginCommandBufferWithAllocator:allocator];
        [command useResidencySet:residency];
        if (heap) [command writeTimestampIntoHeap:heap atIndex:0];
        MTL4RenderPassDescriptor *render = [MTL4RenderPassDescriptor new];
        render.colorAttachments[0].texture = output;
        render.colorAttachments[0].loadAction = MTLLoadActionClear;
        render.colorAttachments[0].storeAction = MTLStoreActionStore;
        render.colorAttachments[0].clearColor = MTLClearColorMake(0.1, 0.2, 0.3, 1.0);
        id<MTL4RenderCommandEncoder> encoder =
            [command renderCommandEncoderWithDescriptor:render];
        if (!encoder) fail(@"render encoder failed");
        if (heap) [encoder writeTimestampWithGranularity:granularity
            afterStage:MTLRenderStageVertex intoHeap:heap atIndex:1];
        [encoder setViewport:(MTLViewport){0.0, 0.0,
            (double)CP77_PROBE_WIDTH, (double)CP77_PROBE_HEIGHT, 0.0, 1.0}];
        [encoder setScissorRect:(MTLScissorRect){0, 0,
            (NSUInteger)CP77_PROBE_WIDTH, (NSUInteger)CP77_PROBE_HEIGHT}];
        [encoder setRenderPipelineState:pipeline];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        if (heap) [encoder writeTimestampWithGranularity:granularity
            afterStage:MTLRenderStageFragment intoHeap:heap atIndex:2];
        [encoder endEncoding];
        if (heap) [command writeTimestampIntoHeap:heap atIndex:3];
        [command endCommandBuffer];

        double gpu_ms = -1.0;
        commit_and_wait(queue, command, &gpu_ms);
        if (frame < CP77_PROBE_WARMUP) continue;
        const NSUInteger slot = frame - CP77_PROBE_WARMUP;
        if (!heap) {
            command_gpu[slot] = gpu_ms;
            ++valid;
            continue;
        }
        NSData *entries = [heap resolveCounterRange:NSMakeRange(0, 4)];
        const MTL4TimestampHeapEntry *timestamps = entries.bytes;
        if (!entries || entries.length < 4 * sizeof(*timestamps) || !timestamps)
            fail(@"timestamp resolve failed");
        const uint64_t t0 = timestamps[0].timestamp, t1 = timestamps[1].timestamp;
        const uint64_t t2 = timestamps[2].timestamp, t3 = timestamps[3].timestamp;
        if (getenv("CP77_PROBE_DEBUG"))
            fprintf(stderr, "timestamps %llu %llu %llu %llu\n",
                    (unsigned long long)t0, (unsigned long long)t1,
                    (unsigned long long)t2, (unsigned long long)t3);
        if (!t0 || !t1 || !t2 || !t3 || !(t2 >= t1) || !(t3 >= t2))
            continue;
        vertex_to_fragment[slot] = (double)(t2 - t1) / frequency * 1e3;
        fragment_to_pass_end[slot] = (double)(t3 - t2) / frequency * 1e3;
        heap_span[slot] = (double)(t3 - t0) / frequency * 1e3;
        command_gpu[slot] = gpu_ms;
        ++valid;
    }
    uint64_t checksum = mtl4_texture_checksum(queue, residency, output, host);
    if (!valid) fail(@"no valid render-pass timestamps");
    const char *granularity_name = heap ?
        (granularity == MTL4TimestampGranularityPrecise ? "precise" : "relaxed") :
        "none";
    printf("{\"status\":\"pass\",\"probe\":\"cp77-mtl4-passgpu\","
           "\"granularity\":\"%s\",\"width\":%d,\"height\":%d,"
           "\"warmup_frames\":%d,\"requested_frames\":%d,\"valid_frames\":%llu,"
           "\"vertex_to_fragment_p50_ms\":%.4f,\"vertex_to_fragment_p95_ms\":%.4f,"
           "\"fragment_to_pass_end_p50_ms\":%.4f,\"fragment_to_pass_end_p95_ms\":%.4f,"
           "\"heap_span_p50_ms\":%.4f,\"heap_span_p95_ms\":%.4f,"
           "\"command_gpu_p50_ms\":%.4f,\"command_gpu_p95_ms\":%.4f,"
           "\"checksum\":%llu}\n",
           granularity_name, CP77_PROBE_WIDTH, CP77_PROBE_HEIGHT,
           CP77_PROBE_WARMUP, CP77_PROBE_FRAMES, (unsigned long long)valid,
           percentile(vertex_to_fragment, valid, 0.50),
           percentile(vertex_to_fragment, valid, 0.95),
           percentile(fragment_to_pass_end, valid, 0.50),
           percentile(fragment_to_pass_end, valid, 0.95),
           percentile(heap_span, valid, 0.50),
           percentile(heap_span, valid, 0.95),
           percentile(command_gpu, valid, 0.50),
           percentile(command_gpu, valid, 0.95),
           (unsigned long long)checksum);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        const char *mode = argc > 1 ? argv[1] : "";
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) fail(@"no Metal device");
        NSError *residency_error = nil;
        id<MTLResidencySet> residency = [device newResidencySetWithDescriptor:
            [MTLResidencySetDescriptor new] error:&residency_error];
        if (!residency) fail(residency_error.localizedDescription);
        id<MTL4CommandQueue> queue = [device newMTL4CommandQueueWithDescriptor:
            [MTL4CommandQueueDescriptor new] error:nil];
        if (!queue) fail(@"Metal 4 queue failed");
        id<MTLCommandQueue> copy_queue = [device newCommandQueue];
        if (!copy_queue) fail(@"copy queue failed");
        MTLTextureUsage input = MTLTextureUsageShaderRead;
        id<MTLTexture> color_source = make_shared(device, MTLPixelFormatRGBA16Float, input);
        id<MTLTexture> depth_source = make_shared(device, MTLPixelFormatDepth32Float, input);
        id<MTLTexture> motion_source = make_shared(device, MTLPixelFormatRG16Float, input);
        id<MTLTexture> mask_source = make_shared(device, MTLPixelFormatR8Unorm, input);
        id<MTLTexture> color = make_private(device, MTLPixelFormatRGBA16Float, input);
        id<MTLTexture> depth = make_private(device, MTLPixelFormatDepth32Float, input);
        id<MTLTexture> motion = make_private(device, MTLPixelFormatRG16Float, input);
        id<MTLTexture> mask = make_private(device, MTLPixelFormatR8Unorm, input);
        fill_inputs(color_source, depth_source, motion_source, mask_source);
        private_copy(device, copy_queue, residency, color_source, color);
        private_copy(device, copy_queue, residency, depth_source, depth);
        private_copy(device, copy_queue, residency, motion_source, motion);
        private_copy(device, copy_queue, residency, mask_source, mask);
        [queue addResidencySet:residency];

        if (!strcmp(mode, "scale"))
            run_scale_probe(device, queue, residency, color, depth, motion, mask, copy_queue);
        else if (!strcmp(mode, "jitter"))
            run_jitter_probe(device, queue, residency, color, depth, motion, mask, copy_queue);
        else if (!strcmp(mode, "passgpu")) {
            MTL4TimestampGranularity granularity = MTL4TimestampGranularityRelaxed;
            if (argc > 2) {
                if (!strcmp(argv[2], "precise"))
                    granularity = MTL4TimestampGranularityPrecise;
                else if (!strcmp(argv[2], "none"))
                    granularity = (MTL4TimestampGranularity)MTL4TimestampGranularityNone;
                else if (strcmp(argv[2], "relaxed"))
                    fail(@"passgpu granularity must be none, relaxed, or precise");
            }
            run_passgpu_probe(device, queue, residency, granularity);
        } else fail(@"expected mode: scale|jitter|passgpu [none|relaxed|precise]");
    }
    return EXIT_SUCCESS;
}
