#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "splr_alpha.h"

/* Synthetic SPIRV-Cross output. Verify that rejected pixels leave both colour
   and depth untouched, including equality and changing references in one PSO. */
int main(void) { @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return 77;
    NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct main0_out { float4 m_40 [[color(0)]]; };\n"
        "vertex float4 vs(uint i [[vertex_id]]) { return float4(i==1?3.0:-1.0,i==2?3.0:-1.0,0.25,1); }\n"
        "fragment main0_out main0(float4 xy [[position]]) { main0_out out = {}; "
        "out.m_40=float4(1,0,0,0.5); if(xy.x<1) return out; return out; }";
    if (splr_alpha_source(@"fragment void main0() {}") || splr_alpha_source(splr_alpha_source(source))) return 2;
    NSError *err = nil;
    id<MTLLibrary> lib = [device newLibraryWithSource:splr_alpha_source(source) options:nil error:&err];
    if (!lib) { NSLog(@"%@", err); return 3; }
    MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
    desc.vertexFunction = [lib newFunctionWithName:@"vs"];
    desc.fragmentFunction = [lib newFunctionWithName:@"main0"];
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
    desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    id<MTLRenderPipelineState> ps = [device newRenderPipelineStateWithDescriptor:desc error:&err];
    if (!ps) { NSLog(@"%@", err); return 4; }
    MTLDepthStencilDescriptor *ds = [MTLDepthStencilDescriptor new];
    ds.depthCompareFunction = MTLCompareFunctionLess; ds.depthWriteEnabled = YES;
    MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:24 height:1 mipmapped:NO];
    t.usage = MTLTextureUsageRenderTarget; t.storageMode = MTLStorageModePrivate;
    id<MTLTexture> c = [device newTextureWithDescriptor:t];
    t.pixelFormat = MTLPixelFormatDepth32Float;
    id<MTLTexture> z = [device newTextureWithDescriptor:t];
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = c;
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.depthAttachment.texture = z; rp.depthAttachment.clearDepth = 1;
    rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.storeAction = MTLStoreActionStore;
    id<MTLCommandQueue> q = [device newCommandQueue];
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
    [en setRenderPipelineState:ps]; [en setDepthStencilState:[device newDepthStencilStateWithDescriptor:ds]];
    for (unsigned i = 0; i < 24; ++i) {
        splr_alpha_params p = {0.25f * (1 + i % 3), 1 + i / 3};
        [en setScissorRect:(MTLScissorRect){i,0,1,1}];
        [en setFragmentBytes:&p length:sizeof p atIndex:SPLR_ALPHA_BUFFER];
        [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }
    [en endEncoding];
    id<MTLBuffer> read = [device newBufferWithLength:512 options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
    for (int i = 0; i < 2; ++i)
        [blit copyFromTexture:i ? z : c sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                   sourceSize:MTLSizeMake(24,1,1) toBuffer:read destinationOffset:256*i destinationBytesPerRow:256 destinationBytesPerImage:256];
    [blit endEncoding]; [cb commit]; [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted) { NSLog(@"%@", cb.error); return 5; }
    const char *expected = "000" "001" "010" "011" "100" "101" "110" "111";
    for (int i = 0; i < 24; ++i) {
        BOOL pass = expected[i] == '1';
        if (((uint8_t *)read.contents)[4*i] != (pass ? 255 : 0) ||
            ((float *)read.contents)[64+i] != (pass ? 0.25f : 1.0f)) return 10+i;
    }
    puts("24 alpha colour/depth checks passed");
    return 0;
} }
