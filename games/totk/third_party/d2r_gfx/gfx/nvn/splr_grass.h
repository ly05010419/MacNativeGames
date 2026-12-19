#pragma once

/* The v65536 foliage kernel clears the draw count in invocation zero, then
   appends surviving instances from every group. Metal may run group 1 first.
   A threadgroup barrier cannot order those two groups. Keep the original
   descriptor layout and move ONLY the reset to a preceding dispatch. */
#define SPLR_FOLIAGE_CS "071a160002588bbc946e1d0f8d24b09a6fa65bbded29a95b7f9337a0c6026810-c01aef5801d5_b"
static NSString *splr_foliage_source(NSString *src) {
    NSString *reset = @"(*spvDescriptorSet0.cp_s0)._m0[1] = 0u;";
    if (!src || ![src containsString:@"atomic_fetch_add_explicit((device atomic_uint*)&(*spvDescriptorSet0.cp_s0)._m0[1],"] ||
        ![src containsString:@"kernel void main0("]) return nil;
    NSMutableString *out = [src mutableCopy];
    if ([out replaceOccurrencesOfString:reset withString:@"" options:0 range:NSMakeRange(0, src.length)] != 1)
        return nil;
    [out appendFormat:@"\nkernel void splr_reset_count(constant spvDescriptorSetBuffer0& spvDescriptorSet0 [[buffer(0)]]) { %@ }\n", reset];
    return out;
}
