/* Synthetic inputs only. The GPU test uses no attachments or fragment function. */
#import <Metal/Metal.h>
#import "jamboree_vertex.h"
#import "nvn_refl.h"
#include <assert.h>

static nvn_refl reflection;
static int parse(NSArray *bindings, NSString *stage, NSArray *missing) {
    char why[256] = {0};
    NSDictionary *json = @{@"route": @"B", @"stage": stage, @"bindings": bindings,
                           @"drv_unfillable": missing};
    int rc = nvn_refl_from_json(json, &reflection, why, sizeof why);
    if (rc) assert(why[0]);
    return rc;
}

static void check_reflection(void) {
    NSMutableDictionary *tex = [@{@"msl_name": @"fp_tcube_cb12_0", @"msl_type": @"array<texturecube<float>, 32>",
                                  @"arg_id": @37, @"kind": @"tex", @"reg": NSNull.null} mutableCopy];
    NSDictionary *sampler = @{@"msl_name": @"fp_tcube_cb12_0Smplr", @"msl_type": @"array<sampler, 32>",
                              @"arg_id": @69, @"kind": @"samp_tex"};
    NSDictionary *storage = @{@"msl_name": @"buffer", @"msl_type": @"device uint*", @"arg_id": @101,
                              @"kind": @"sbuf", @"reg": @2, @"rw": @YES};
    assert(!parse((@[tex, sampler, storage]), @"ps", @[]));
    assert(reflection.nb == 65);
    for (int i = 0; i < 64; ++i) {
        nvn_rbind r = reflection.b[i];
        assert(r.aid == 37 + i && r.reg == 9 && r.off == 8 * (i % 32));
        if (i < 32) assert(r.kind == NVN_RB_TEXU && r.dtt == MTLTextureTypeCube);
        else assert(r.kind == NVN_RB_SAMPU);
    }
    assert(reflection.b[64].rw && reflection.b[64].aid == 101);
    assert(parse((@[tex, tex]), @"ps", @[]));
    assert(parse(@[NSNull.null], @"ps", @[]));
    assert(parse(@[@{}], @"ps", @[]));
    assert(!parse(@[], @"vs", @[@"c0+0x644"]));
    assert(parse(@[], @"ps", @[@"c0+0x644"]));
    assert(parse(@[], @"vs", @[@"c0+0x648"]));
    for (id number in @[@(-1), @224, @256, @4294967297LL, @1.5, NSNull.null]) {
        tex[@"arg_id"] = number;
        assert(parse(@[tex], @"ps", @[]));
    }
    tex[@"arg_id"] = @0;
    for (id name in @[@"fp_tcube_cb2_0", @"fp_tcube_cb17_0", @"fp_tcube_cb12_3fc1",
                      @"fp_tcube_cb12_", @"fp_tcube_cb12_0Smplr", NSNull.null]) {
        tex[@"msl_name"] = name;
        assert(parse(@[tex], @"ps", @[]));
    }
    tex[@"msl_name"] = @"fp_t2d_cb16_3fc0";
    tex[@"msl_type"] = @"array<texture2d<float>, 32>";
    assert(!parse(@[tex], @"ps", @[]));
    assert(reflection.b[31].off == 65528 && reflection.b[31].dtt == MTLTextureType2D);
    for (id type in @[@"array<sampler, 32>", @"array<texture2d<float>, 32xyz>",
                      @"array<texture2d<float>, 0>", @"array<texture2d<float>, 33>", NSNull.null]) {
        tex[@"msl_type"] = type;
        assert(parse(@[tex], @"ps", @[]));
    }
}

static int check_vertex(void) {
    uint32_t slots = 1u | (1u << 14) | (1u << 30);
    MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
    for (unsigned i = 0; i < 16; ++i) {
        unsigned slot = jamboree_stream_slot(i);
        assert(slot < 31 && !(slots & (1u << slot)));
        slots |= 1u << slot;
        vd.attributes[i].bufferIndex = slot;
        vd.attributes[i].format = MTLVertexFormatUInt;
        vd.layouts[slot].stride = 4;
    }
    NSString *input = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct main0_out { float4 pos [[position]]; };\n"
        "struct Inputs { uint a [[attribute(14)]]; uint b [[attribute(15)]]; };\n"
        "vertex main0_out main0(Inputs in [[stage_in]], device uint *dst [[buffer(0)]], uint id [[vertex_id]], uint i [[instance_id]]) {\n"
        "    main0_out out = {}; if (id == 2) { return out; }\n"
        "    dst[4*i+id] = 100*i + in.a + in.b + 1; return out; }\n"
        "inline int after() { int out = 7; return out; }\n";
    NSString *source = jamboree_vertex_only(input);
    assert([source containsString:@"vertex void main0("] && [source containsString:@"int out = 7; return out;"]);
    assert([source isEqual:jamboree_vertex_only(source)]);
    assert(!jamboree_vertex_only(@"vertex main0_out main0() { return out;"));
    assert(!jamboree_vertex_only(@"vertex main0_out main0() { return {}; }"));
    assert(!jamboree_vertex_only(@"fragment void main0() {}"));
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return 77;
    NSError *error = nil;
    id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:&error];
    MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
    desc.vertexFunction = [lib newFunctionWithName:@"main0"];
    desc.rasterizationEnabled = NO;
    desc.vertexDescriptor = vd;
    if (!desc.vertexFunction) { NSLog(@"%@", error); return 1; }
    id<MTLRenderPipelineState> pipeline = [device newRenderPipelineStateWithDescriptor:desc error:&error];
    if (!pipeline) { NSLog(@"%@", error); return 1; }
    id<MTLBuffer> buffer = [device newBufferWithLength:12 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
    memset(buffer.contents, 0, buffer.length);
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLCommandBuffer> cmd = [queue commandBuffer];
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor new];
    pass.renderTargetWidth = pass.renderTargetHeight = pass.defaultRasterSampleCount = 1;
    id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:pipeline];
    [enc setVertexBuffer:buffer offset:0 atIndex:0];
    uint32_t a[] = {0, 1, 2, 3}, b[] = {7, 8, 9, 10};
    [enc setVertexBytes:a length:sizeof a atIndex:jamboree_stream_slot(14)];
    [enc setVertexBytes:b length:sizeof b atIndex:jamboree_stream_slot(15)];
    [enc drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:4 instanceCount:2 baseInstance:1];
    [enc endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    assert(cmd.status == MTLCommandBufferStatusCompleted);
    const uint32_t *data = buffer.contents;
    for (int i = 0; i < 3; ++i) for (int id = 0; id < 4; ++id)
        assert(data[4*i+id] == (!i || id == 2 ? 0 : 100*i + a[id] + b[id] + 1));
    return 0;
}

int main(void) {
    @autoreleasepool {
        check_reflection();
        return check_vertex();
    }
}
