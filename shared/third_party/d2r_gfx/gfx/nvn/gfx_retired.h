#pragma once
/* Objects a pass replaced (textures, scalers, pipelines), kept for the frames the GPU may still read them in (Metal 4
   command buffers retain nothing), then released and taken out of the pass's residency set. One thread uses a list.
   No limit on how many: the fixed table this replaces dropped what did not fit, and a dropped texture stayed in the
   residency set for good (2026-12-25, reports 1661-1663: Breath of the Wild to 24 GB, about 2 GB more after each video).
   gfx_retired_sweep runs at every frame's end, so the last ones go too when nothing more is replaced. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
typedef struct { NSMutableArray *objs; NSMutableArray<NSNumber *> *frames; } gfx_retired;   // in frame order
static void gfx_retired_add(gfx_retired *r, id obj, uint64_t frame) {
    if (!obj) return;
    if (!r->objs) { r->objs = [NSMutableArray array]; r->frames = [NSMutableArray array]; }
    [r->objs addObject:obj]; [r->frames addObject:@(frame)];
}
static void gfx_retired_sweep(gfx_retired *r, id<MTLResidencySet> rs, uint64_t frame, uint64_t keep) {   // what was replaced `keep` frames ago or longer goes
    NSUInteger n = 0; int dropped = 0;
    while (n < r->objs.count && frame - r->frames[n].unsignedLongLongValue >= keep) {
        id obj = r->objs[n++];
        if ([obj conformsToProtocol:@protocol(MTLAllocation)]) { [rs removeAllocation:obj]; dropped = 1; }
    }
    if (!n) return;
    if (dropped) [rs commit];
    [r->objs removeObjectsInRange:NSMakeRange(0, n)]; [r->frames removeObjectsInRange:NSMakeRange(0, n)];
}
