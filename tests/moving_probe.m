// GPU probe: the motion of what the first draw's camera does not explain (games/totk/third_party/d2r_gfx/gfx/nvn/totk_moving.h)
// for frame interpolation (mfx_mv_moving) and edge smoothing (taa_mv_moving), on a synthetic scene: a wall about 40 m away and a
// square 10 m away in front of it. totk_mfx.m's own kernel source is passed in (argv[1]), taa_kernels.h is included, so the
// probe runs what the game runs. Prints "<case> ok|FAIL <value>"; exit 0 all ok, 1 a failure, 77 no Metal device.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>
#include "taa_kernels.h"
#include "totk_moving.h"

enum { N = 128 };
static id<MTLDevice> dev; static id<MTLCommandQueue> q; static int failures;
static id<MTLComputePipelineState> mfx_old, mfx_new, taa_old, taa_new;
static void check(const char *name, int ok, double v) { printf("%s %s %g\n", name, ok ? "ok" : "FAIL", v); failures += !ok; }

/* A camera block as the game's (row-major view-projection at 12, view position at 47/51/55, near, far, aspect, field of
   view), at x looking down -z, 90 degrees, infinite far plane: depth = 1 - near / distance after z * 0.5 + 0.5. */
static void camera(double *c, double x) {
    const double near = 0.1; memset(c, 0, MOV_CAM * sizeof *c);
    c[10] = 1;                                           // view z axis
    double *m = c + 12; m[0] = 1; m[3] = -x; m[5] = 1; m[10] = -1; m[11] = -2 * near; m[14] = -1;
    c[47] = x; c[56] = near; c[57] = 1000; c[62] = 1; c[70] = M_PI / 2;
}
static float depth_at(double dist) { return (float)(1 - 0.1 / dist); }
/* What the camera at cx sees: the wall (40 m away at x = 0, slope metres farther per metre to the right), and the square of
   2 m around sx, 10 m away. */
static void scene(float *z, double cx, double sx, double slope) {
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        double wx = ((x + 0.5) / N * 2 - 1) * 10 + cx, wy = (1 - (y + 0.5) / N * 2) * 10;
        z[y * N + x] = depth_at(fabs(wx - sx) < 1 && fabs(wy) < 1 ? 10 : (40 + slope * cx) / (1 - slope * ((x + 0.5) / N * 2 - 1)));
    }
}
static id<MTLTexture> tex(MTLPixelFormat f, const float *z) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:N height:N mipmapped:NO];
    d.usage = f == MTLPixelFormatDepth32Float ? MTLTextureUsageShaderRead : MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    d.storageMode = f == MTLPixelFormatDepth32Float ? MTLStorageModePrivate : MTLStorageModeShared;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    if (!z) return t;
    id<MTLBuffer> b = [dev newBufferWithBytes:z length:N * N * 4 options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLBlitCommandEncoder> e = [cb blitCommandEncoder];
    [e copyFromBuffer:b sourceOffset:0 sourceBytesPerRow:N * 4 sourceBytesPerImage:N * N * 4 sourceSize:MTLSizeMake(N, N, 1) toTexture:t destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [e endEncoding]; [cb commit]; [cb waitUntilCompleted];
    return t;
}
static float mv[N * N * 2], mask[N * N];
/* One kernel over this frame's and the previous depth. par: struct P (the first 20 floats are the same in both). */
static void run(id<MTLComputePipelineState> ps, int taa, const float *z, const float *pz, const double *cam, const double *prev, const float *x) {
    double ic[16], m[16]; float par[24] = {0};
    mov_inv4(cam + 12, ic); mov_mul4(prev + 12, ic, m);
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) par[c * 4 + r] = (float)m[r * 4 + c];
    par[16] = par[17] = N; par[18] = par[19] = 1.0f / N; par[20] = 1; par[21] = 1;   // taa: prev_valid; mfx: yflip, dyn
    id<MTLTexture> out = tex(MTLPixelFormatRG32Float, NULL), cd = tex(MTLPixelFormatR32Float, NULL), rm = tex(MTLPixelFormatR32Float, NULL);
    id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
    [e setComputePipelineState:ps]; [e setTexture:tex(MTLPixelFormatDepth32Float, z) atIndex:0]; [e setTexture:out atIndex:1];
    if (taa) {
        id<MTLTexture> pd = tex(MTLPixelFormatR32Float, NULL); [pd replaceRegion:MTLRegionMake2D(0, 0, N, N) mipmapLevel:0 withBytes:pz bytesPerRow:N * 4];
        [e setTexture:pd atIndex:2]; [e setTexture:cd atIndex:3]; [e setTexture:rm atIndex:4];
    } else [e setTexture:tex(MTLPixelFormatDepth32Float, pz) atIndex:2];
    [e setBytes:par length:sizeof par atIndex:0]; [e setBytes:x length:MOV_FLOATS * sizeof *x atIndex:1];
    [e dispatchThreads:MTLSizeMake(N, N, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)]; [e endEncoding]; [cb commit]; [cb waitUntilCompleted];
    [out getBytes:mv bytesPerRow:N * 8 fromRegion:MTLRegionMake2D(0, 0, N, N) mipmapLevel:0];
    if (taa) [rm getBytes:mask bytesPerRow:N * 4 fromRegion:MTLRegionMake2D(0, 0, N, N) mipmapLevel:0];
}
static float mvx(int x, int y) { return mv[(y * N + x) * 2]; }

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2) return 2;
        dev = MTLCreateSystemDefaultDevice(); if (!dev) return 77;
        q = [dev newCommandQueue];
        NSError *err = nil; MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;
        NSString *src = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:&err];
        id<MTLLibrary> a = [dev newLibraryWithSource:[src stringByAppendingString:@(mfx_moving_msl)] options:o error:&err];
        id<MTLLibrary> b = a ? [dev newLibraryWithSource:[@(taa_kernels_msl) stringByAppendingString:@(taa_moving_msl)] options:o error:&err] : nil;
        if (!b) { fprintf(stderr, "%s\n", err.localizedDescription.UTF8String); return 1; }
        id<MTLComputePipelineState> (^ps)(id<MTLLibrary>, NSString *) = ^(id<MTLLibrary> l, NSString *n) { return [dev newComputePipelineStateWithFunction:[l newFunctionWithName:n] error:NULL]; };
        mfx_old = ps(a, @"mfx_mv"); mfx_new = ps(a, @"mfx_mv_moving"); taa_old = ps(b, @"taa_mv"); taa_new = ps(b, @"taa_mv_moving");
        if (!mfx_old || !mfx_new || !taa_old || !taa_new) { fprintf(stderr, "pipelines failed\n"); return 1; }

        static float z[N * N], pz[N * N], was[N * N * 2], wasmask[N * N], x[MOV_FLOATS]; mov_state v; double cam[MOV_CAM], prev[MOV_CAM];
        const double step[16] = {1, 0, 0, -0.5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   // previous = current - 0.5 m in x
        const double at[3] = {1.5, 0, -10}; const int first = 0, second = 1, mid = N / 2;
        const int sq = (int)((1.5 / 10 + 1) / 2 * N);   // the square's middle column

        /* Link walks half a metre sideways past a still wall, the camera still: 0.5 m at 10 m is N / 40 pixels. */
        camera(cam, 0); camera(prev, 0); scene(z, 0, 1.5, 0); scene(pz, 0, 1.0, 0); memset(&v, 0, sizeof v);
        mov_note_objects(&v, step, &first, at, at, 1);
        check("object_is_offered", mov_fill(x, &v, cam, prev, 1) == 1 && x[0] == 0 && x[1] == 1, x[1]);
        const float want = -N / 40.0f; int edge = sq + 5;   // a column of the square whose old place the square did not cover
        run(mfx_new, 0, z, pz, cam, prev, x);
        check("interp_object_moves", fabsf(mvx(edge, mid) - want) < 0.01f, mvx(edge, mid));
        check("interp_wall_stays", mvx(10, mid) == 0 && mvx(mid, 10) == 0, mvx(10, mid));
        run(mfx_old, 0, z, pz, cam, prev, x); check("interp_object_was_still", mvx(edge, mid) == 0, mvx(edge, mid));
        run(taa_old, 1, z, pz, cam, prev, x); float before = mask[mid * N + edge];
        run(taa_new, 1, z, pz, cam, prev, x);
        check("smooth_object_moves", fabsf(mvx(edge, mid) - want) < 0.01f, mvx(edge, mid));
        check("smooth_object_keeps_history", before > 0.99f && mask[mid * N + edge] == 0, mask[mid * N + edge]);

        /* A Divine Beast: the first draw's camera moves 2 m, the room (all of the picture) was drawn with a still one. */
        camera(cam, 2); camera(prev, 0); camera(v.cam, 0); camera(v.prev, 0); v.cam_ok = v.prev_ok = 1; v.n = 0;
        scene(z, 0, 1.5, 0.5); scene(pz, 0, 1.5, 0.5);
        check("second_camera_is_offered", mov_fill(x, &v, cam, prev, 1) == 1 && x[0] == 1, x[0]);
        run(taa_old, 1, z, pz, cam, prev, x); check("smooth_room_slid", fabsf(mvx(mid, 10)) > 2, mvx(mid, 10));
        run(mfx_new, 0, z, pz, cam, prev, x); check("interp_room_stays", fabsf(mvx(mid, 10)) < 0.01f && fabsf(mvx(30, mid)) < 0.01f, mvx(mid, 10));
        run(taa_new, 1, z, pz, cam, prev, x); check("smooth_room_stays", fabsf(mvx(mid, 10)) < 0.01f && mask[10 * N + mid] == 0, mvx(mid, 10));
        /* A known limit: along a flat wall that faces both cameras, a camera sliding sideways predicts the same depth as a
           still one. Depth cannot tell them apart there, and the first draw's camera is kept. */
        static float fz[N * N]; scene(fz, 0, 1.5, 0);
        run(mfx_new, 0, fz, fz, cam, prev, x); check("flat_wall_sideways_known_limit", fabsf(mvx(mid, 10)) > 2, mvx(mid, 10));

        /* Link in that room, drawn with the second camera. */
        scene(pz, 0, 1.0, 0.5); mov_note_objects(&v, step, &second, at, at, 1); mov_fill(x, &v, cam, prev, 1);
        run(mfx_new, 0, z, pz, cam, prev, x); check("object_in_the_room", fabsf(mvx(edge, mid) - want) < 0.01f, mvx(edge, mid));
        camera(v.prev, -20); mov_fill(x, &v, cam, prev, 1);   // that camera jumped: neither it nor what it drew is used
        check("jumped_camera_is_not_used", x[0] == 0 && x[1] == 0, x[1]);

        /* Nothing noted: the old kernels run (mov_fill 0), and the new ones would give the same. */
        memset(&v, 0, sizeof v); camera(cam, 0.5); camera(prev, 0); scene(z, 0.5, 1.5, 0.5); scene(pz, 0, 1.0, 0.5);
        check("nothing_to_try", mov_fill(x, &v, cam, prev, 1) == 0, x[0]);
        run(mfx_old, 0, z, pz, cam, prev, x); memcpy(was, mv, sizeof mv); run(mfx_new, 0, z, pz, cam, prev, x);
        check("interp_same_without_extras", !memcmp(was, mv, sizeof mv), 0);
        run(taa_old, 1, z, pz, cam, prev, x); memcpy(was, mv, sizeof mv); memcpy(wasmask, mask, sizeof mask); run(taa_new, 1, z, pz, cam, prev, x);
        check("smooth_same_without_extras", !memcmp(was, mv, sizeof mv) && !memcmp(wasmask, mask, sizeof mask), 0);

        /* An object off screen is left out; one the camera stands in is tried everywhere. */
        const double off[3] = {100, 0, -10}, here[3] = {0, 0, 0}; camera(cam, 0);
        mov_note_objects(&v, step, &first, off, off, 1); check("off_screen_left_out", mov_fill(x, &v, cam, prev, 1) == 0, x[1]);
        mov_note_objects(&v, step, &first, here, here, 1); mov_fill(x, &v, cam, prev, 1);
        check("around_the_camera_everywhere", x[1] == 1 && x[148] == 0 && x[149] == 0 && x[150] == 1 && x[151] == 1, x[150]);
        return failures ? 1 : 0;
    }
}
