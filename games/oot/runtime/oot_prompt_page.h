/* Mac replay thread only. The System page is cached before the guide lines
   and text are composited. Overlay the current controller on a private copy
   at sampling time. Retain the original page for Switch and Off. */
#pragma once
#include "input_prompts.h"

static id<MTLTexture> oot_prompt_page_texture(const tex_t *t, id<MTLTexture> page) {
    static id<MTLComputePipelineState> pipeline;
    static id<MTL4ArgumentTable> args;
    static id<MTLTexture> shown;
    static uint64_t serial, generation;
    static uintptr_t source;
    static int unavailable;
    if (unavailable || runtime_prompt_off() || page.pixelFormat != MTLPixelFormatRGBA8Unorm ||
        page.width != 1706 || page.height != 906) return page;
    uintptr_t address = (uintptr_t)(__bridge void *)page;
    if (shown && serial == t->serial && source == address && generation == runtime_prompt_generation()) return shown;
    PromptBindings b;
    uint64_t revision = runtime_prompt_snapshot(&b);
    if (b.device != PROMPT_PLAYSTATION && b.device != PROMPT_XBOX) return page;
    /* The registry is locked while preparing textures. The caller ends
       the current pass outside the lock and retries before this dispatch. */
    if (rp_active()) {
        if (g_tex_preparing) g_tex_prepare_split = 1;
        return page;
    }
    if (!pipeline) {
        /* 1160 x 680 artwork, centred at (853,506) on the 1706 x 906
           parchment. The guide masks have their own layout transform. */
        NSString *code =
            @"#include <metal_stdlib>\nusing namespace metal;\n"
            "kernel void oot_pad(texture2d<float,access::read> page [[texture(0)]],"
            " texture2d<float> pad [[texture(1)]], texture2d<float,access::write> out [[texture(2)]],"
            " uint2 p [[thread_position_in_grid]]) {"
            " if (p.x >= out.get_width() || p.y >= out.get_height()) return;"
            " constexpr sampler s(coord::pixel, filter::linear, address::clamp_to_zero);"
            " float2 uv = (float2(p)+0.5-float2(853,506))*1.47+float2(580,340);"
            " float4 ink = pad.sample(s,uv);"
            " out.write(ink + (1-ink.a)*page.read(p),p); }";
        NSError *error = nil;
        id<MTLLibrary> library = mtl_counted_library(g_dev, code, nil, &error);
        id<MTLFunction> fn = [library newFunctionWithName:@"oot_pad"];
        if (fn) pipeline = mtl_counted_compute(g_dev, fn, &error);
        MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new];
        ad.maxTextureBindCount = 3;
        args = [g_dev newArgumentTableWithDescriptor:ad error:&error];
        if (!pipeline || !args) {
            MLOG("[prompt] cannot composite controls page: %s", error.localizedDescription.UTF8String);
            unavailable = 1;
            return page;
        }
    }
    NSMutableData *pixels = [NSMutableData dataWithLength:1160*680*4];
    if (!runtime_prompt_diagram(b.device, OOT_PAD_BODY, pixels.mutableBytes, 1160, 680)) return page;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm_sRGB
                                                                              width:1160 height:680 mipmapped:NO];
    d.storageMode = MTLStorageModeShared;
    d.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> pad = [g_dev newTextureWithDescriptor:d];
    d.pixelFormat = page.pixelFormat;
    d.width = page.width;
    d.height = page.height;
    d.storageMode = MTLStorageModePrivate;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsagePixelFormatView;
    id<MTLTexture> result = [g_dev newTextureWithDescriptor:d];
    if (!pad || !result) return page;
    [pad replaceRegion:MTLRegionMake2D(0, 0, 1160, 680) mipmapLevel:0 withBytes:pixels.bytes bytesPerRow:1160*4];
    res_add(pad);
    res_add(result);
    id<MTL4ComputeCommandEncoder> encoder = enc_c_begin(NULL);
    [encoder setArgumentTable:args];
    [args setTexture:page.gpuResourceID atIndex:0];
    [args setTexture:pad.gpuResourceID atIndex:1];
    [args setTexture:result.gpuResourceID atIndex:2];
    enc_c_pso(encoder, pipeline);
    enc_c_dispatch(encoder, MTLSizeMake((page.width+15)/16, (page.height+15)/16, 1), MTLSizeMake(16,16,1));
    enc_c_end(encoder);
    args_dirty_all();
    defer_obj_release(pad);
    if (shown) defer_obj_release(shown);
    shown = result;
    source = address;
    serial = t->serial;
    generation = revision;
    return shown;
}
