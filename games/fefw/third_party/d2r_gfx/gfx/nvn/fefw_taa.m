// TOTK: MetalFX temporal anti-aliasing (TOTK_TAA=1; not in D2R).
// The game renders without anti-aliasing of its own beyond FXAA after tone mapping, so edges stair-step at the scene
// size. A MetalFX temporal scaler at 1:1 (input and output the scene size) runs on the linear HDR scene just before the
// game's compose shader 0ac9a549 (tone mapping and bloom) samples it; the replay then binds our output instead (as
// MFXUP_SCENE does with the spatial scaler).
//  - Jitter: every frame the geometry drawn into the G-buffer depth has its viewport moved by a sub-pixel offset
//    (Halton 2, 3; no shader changes; full-screen triangles and quads stay put). MetalFX gets the same offset.
//  - The settings panel (key 1, runtime/frontend.m) turns it on and off while playing; TOTK_TAA=1 starts it on.
//  - Motion vectors: from the camera only, as for frame interpolation (fefw_mfx.m): the G-buffer depth reprojected with
//    this and the previous frame's view-projection. What moves on its own (Link, enemies) gets the camera's motion;
//    MetalFX rejects what does not match, at the cost of less smoothing there. The game keeps no motion vectors of its
//    own (the scene-size R32Float target its G-buffer passes write, a4eb9e94, is linear depth).
//  - Reactive mask (TOTK_TAA_REACTIVE=0 turns it off): MetalFX's colour clamp alone let walking characters leave trails.
//    The same kernel keeps the depth of each frame and checks the surface the camera motion points to: when last frame's
//    depth there is not the depth that surface should have had (nearest of 3x3, so edges and jitter still pass), something
//    moved in or out of that pixel, and MetalFX is told to take the current frame there instead of the history.
//  - Reset: the first frame, a size change and a camera cut (more than 8 units or 25 degrees in one frame).
//  - Fast resolve (TOTK_TAA_FAST=1, flag taa_fast, graphics-taa-mode.txt "fast"): on macOS 27 the 1:1 temporal scaler is a
//    neural network (BRNet) that cost an M3 Pro about 4 ms of GPU a frame at 1920x1080 (Breath of the Wild 1.9.0, a
//    shrine: 98.6 FPS with key 5 against 144 without), part of it on the Neural Engine with ~1 ms of CPU at each commit.
//    The fast mode keeps the same jitter, motion vectors and reactive mask and resolves them with one compute pass
//    (taa_resolve below): the current frame's 3x3 neighbourhood in YCoCg of a tone-mapped colour (c / (1 + max(c))), the
//    history (our previous output, ping-pong) fetched at the reprojected position with a 5-tap Catmull-Rom filter and
//    clipped toward the neighbourhood's mean within gamma standard deviations (variance clipping), then blended with
//    alpha 0.1 (TOTK_TAA_FAST_ALPHA), raised by the reactive mask, by fast motion and to 1 off screen or on a reset. The
//    jittered sample is not moved back: its Halton offsets average over the pixel, which is the anti-aliasing.
// Temporal upscaling (TOTK_MFX_TEMPORAL=1 or flag mfx_temporal; experimental, off by default): the same jitter, camera,
// motion vectors and reactive mask, but the scaler goes from the scene size to the canvas, at the game's own upscale draw
// (EASU ac58fc18, the draw MetalFX spatial upscaling replaces, nvn_mtl.m tup_dock) instead of the compose draw:
//  - Input: the composed picture (tone mapping and bloom done, display values) before the game's FXAA pass 22a61cb1,
//    whose blur of the jittered edges would only hide what the scaler resolves; the FXAA output when the compose output
//    is not at hand. The picture, the G-buffer depth and our motion texture share the scene's pixel grid.
//  - Output: RGBA16Float at the canvas size, drawn into the canvas before the UI (the UI stays at full resolution, and
//    frame interpolation takes this picture as its scene). One temporal pass per frame: it replaces key 5's while the
//    game draws an upscale it can take (a scene as large as the canvas, or the handheld chain, keep key 5's).
//  - Jitter: ceil(8 x scale^2) Halton phases (21 for 1600x896 -> 2560x1440) rather than 16.
//  - Sharpening: the copy into the canvas applies FSR 1's RCAS (TOTK_MFX_TEMPORAL_SHARPEN, default 0.5; see up_sharpen).
//  - Scalers are built on a background queue, where the system may compile MetalFX's network first (seconds once), and
//    kept per size (the game's dynamic resolution reallocates the scene); meanwhile the caller keeps its own upscale.
//  - On M5 Pro / M5 Max (macOS 27) the scaler runs its network on the Neural Engine: that work is on the command buffer's
//    timeline (the GPU waits for it) but not on the GPU's cores.
#import <MetalFX/MetalFX.h>
#include "gfx_retired.h"
#include "nvn_counted.h"
#include <dispatch/dispatch.h>
#include <math.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fefw_taa.h"
#include <TargetConditionals.h>

#if TARGET_OS_VISION
/* visionOS has no MetalFX temporal scaler: anti-aliasing stays off there (it is off by default everywhere, key 5). */
int taa_enabled(void) { return 0; }
int taa_fast_enabled(void) { return 0; }
void taa_set_fast(int on) { (void)on; }
int taa_active(void) { return 0; }
int taa_ready(void) { return 0; }
void taa_set(int on) { (void)on; }
int taa_pass(MTL4RenderPassDescriptor *pd) { (void)pd; return 0; }
int taa_jittered(void) { return 0; }
void taa_jitter(double *x, double *y) { *x = 0; *y = 0; }
void taa_note_camera(const float *cam, int n) { (void)cam; (void)n; }
id<MTLTexture> taa_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> scene) { (void)cb; (void)scene; return nil; }
id<MTLResidencySet> taa_residency(void) { return nil; }
void taa_frame_end(void) {}
void taa_stats(char *out, size_t n) { snprintf(out, n, "not available on visionOS"); }
int tup_enabled(void) { return 0; }
void tup_set(int on) { (void)on; }
float tup_mip_bias(void) { return 0; }
int tup_ready(id<MTLTexture> color, NSUInteger cw, NSUInteger ch, id<MTLTexture> dst) { (void)color; (void)cw; (void)ch; (void)dst; return 0; }
int tup_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> color, NSUInteger cw, NSUInteger ch, id<MTLTexture> dst, void (^mark)(char kind)) {
    (void)cb; (void)color; (void)cw; (void)ch; (void)dst; (void)mark; return 0;
}
void tup_stats(char *out, size_t n) { snprintf(out, n, "not available on visionOS"); }
void tup_log_frames(long n) { (void)n; }
void tup_note_site(void) {}
int tup_active(void) { return 0; }
int dlss_mfx_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> color, id<MTLTexture> depth, id<MTLTexture> motion,
                    id<MTLTexture> bias, id<MTLTexture> exposure, id<MTLTexture> output, const dlss_mfx_args *a) {
    (void)cb; (void)color; (void)depth; (void)motion; (void)bias; (void)exposure; (void)output; (void)a; return 0;
}
#else

#define TLOG(...) do { fprintf(stderr, "[dm] [nvn-mtl] [taa] " __VA_ARGS__); fputc('\n', stderr); } while (0)
/* Per-frame parameter buffers and argument tables: the replay can encode several frames before the GPU runs the first
   one, and a slot rewritten too early gives MetalFX the wrong camera for that frame (the history then lands beside
   itself; it showed as a purple shimmer on hazy rocks that faded whenever a screenshot waited for the GPU). */
#define TAA_SLOTS 16
#define TAA_OLD TAA_SLOTS   // replaced scalers and textures are kept as long (Metal 4 command buffers do not retain)

static struct {
    id<MTLDevice> dev; id<MTL4Compiler> comp; id<MTLResidencySet> rs; id<MTLFence> fence;
    id<MTL4FXTemporalScaler> sc; NSUInteger w, h; MTLPixelFormat fmt;
    id<MTLTexture> out, mv, react, dh[2]; int dh_i;   // dh: the depth of this and of the last frame (reactive mask)
    id<MTLComputePipelineState> mv_ps; id<MTL4ArgumentTable> args[TAA_SLOTS]; id<MTLBuffer> par[TAA_SLOTS]; int slot;
    /* Held until the frame's end (taa_frame_end): the game's textures are given back when the submissions that used them
       complete, not when the frame does, and a slow frame has many submissions (crash report 2165, 2026-12-31: the scene
       depth was freed within the frame, -[NvProg width] at the next pass). */
    id<MTLTexture> depth;   // this frame's G-buffer depth (the game's texture)
    double cam[84], prev[84]; int cam_ok, prev_ok, jit_pass, failed;
    int active, jit_ok, jit_used;   // active: latched from key 5 at frame end; jit_ok: this frame may jitter (see taa_frame_end)
    int up;                         // latched with active: this frame's temporal pass is the upscale (tup_encode), not key 5's
    uint64_t retry_at;              // a scaler that could not be built is tried again from this frame on
    unsigned jit_i, phases; double jx, jy;   // phases: of the Halton jitter, 16 for key 5, ceil(8 x scale^2) when upscaling
    id<MTLTexture> last_src; uint64_t frame, encoded_frame;   // last_src: the scene encoded last, held as depth is, to the end of the next frame
    uint64_t done, resets, missing;
    /* The fast resolve (see the header): its pipeline and argument tables, its two outputs (each frame reads the other as
       its history), the size they have, and the output of the frame encoded last (the compose shader may come twice). */
    int fast, fast_failed; id<MTLComputePipelineState> rs_ps; id<MTL4ArgumentTable> rargs[TAA_SLOTS];
    id<MTLTexture> fo[2], last_out; int fo_i; NSUInteger fw, fh; uint64_t fast_done;
    gfx_retired old;   // replaced scalers, textures and pipelines, alive for the in-flight frames (gfx_retired.h)
} g;
static void keep_old(id obj) { gfx_retired_add(&g.old, obj, g.frame); }   // released TAA_OLD frames later, at a frame's end, when the GPU is done with it

static _Atomic int g_on = -1;
/* Frames anti-aliased so far: the panel shows key 5 as on but not in effect while none is (a game version whose compose
   draw TAA_COMPOSE does not know, or no world frame yet). */
int taa_effective(void) { return g.done > 0; }
int taa_enabled(void) {
    int on = atomic_load_explicit(&g_on, memory_order_relaxed);
    if (on < 0) {
        const char *e = getenv("TOTK_TAA"); on = e && strcmp(e, "0");
        atomic_store(&g_on, on);
        TLOG("MetalFX temporal anti-aliasing (TOTK_TAA, key 5): %s", on ? "on" : "off");
    }
    return on;
}
/* The settings panel: on / off while playing (the main thread). The replay takes it at the next frame end, so a frame is
   either jittered in every pass on the G-buffer depth or in none (foliage drawn twice with an equal depth test needs both
   alike). */
void taa_set(int on) {
    on = !!on;
    if (on == taa_enabled()) return;
    atomic_store(&g_on, on);
    TLOG("settings: temporal anti-aliasing %s", on ? "on" : "off");
}
/* The resolve key 5 uses: MetalFX (0, default) or the fast one (1). Taken by the replay at the next frame end, which
   starts the other one's history afresh. */
static _Atomic int g_fast_on = -1;
int taa_fast_enabled(void) {
    int on = atomic_load_explicit(&g_fast_on, memory_order_relaxed);
    if (on < 0) {
        const char *e = getenv("TOTK_TAA_FAST"); on = e && *e && strcmp(e, "0");
        atomic_store(&g_fast_on, on);
        if (on) TLOG("edge smoothing resolve: fast (TOTK_TAA_FAST)");
    }
    return on;
}
void taa_set_fast(int on) {
    on = !!on;
    if (on == taa_fast_enabled()) return;
    atomic_store(&g_fast_on, on);
    TLOG("edge smoothing resolve: %s", on ? "fast" : "MetalFX");
}
static float env_float(const char *name, float def, float lo, float hi) {
    const char *e = getenv(name); if (!e || !*e) return def;
    char *end; float v = strtof(e, &end);
    return end != e && !*end && v >= lo && v <= hi ? v : def;
}
/* The fast resolve's history weight (TOTK_TAA_FAST_ALPHA, the current frame's share, default 0.1) and clip width
   (TOTK_TAA_FAST_GAMMA, standard deviations of the neighbourhood, default 1.25), read once. */
static float fast_alpha(void) { static float v = -1; if (v < 0) v = env_float("TOTK_TAA_FAST_ALPHA", 0.1f, 0.02f, 1.0f); return v; }
static float fast_gamma(void) { static float v = -1; if (v < 0) v = env_float("TOTK_TAA_FAST_GAMMA", 1.25f, 0.5f, 4.0f); return v; }
int taa_active(void) { return g.active; }
int taa_ready(void) { return g.active && !g.up && !g.failed && g.frame >= g.retry_at && g.depth && g.cam_ok; }
static double halton(unsigned i, unsigned b) { double f = 1, r = 0; while (i) { f /= b; r += f * (i % b); i /= b; } return r; }

static int up_known(NSUInteger w, NSUInteger h);
int taa_pass(MTL4RenderPassDescriptor *pd) {
    if (!g.active) return 0;
    id<MTLTexture> c0 = pd.colorAttachments[0].texture, dt = pd.depthAttachment.texture;
    if (!g.depth && dt && c0 && dt.pixelFormat == MTLPixelFormatDepth32Float && dt.textureType == MTLTextureType2D &&
        dt.width == c0.width && dt.height == c0.height && dt.width >= 320) {
        int nc = 0; for (int i = 0; i < 8; i++) nc += pd.colorAttachments[i].texture != nil;
        if (nc >= 3) {
            if (g.up && !up_known(dt.width, dt.height)) g.jit_ok = 0;   // a new scene size: its scaler is built in the background, the frame goes without
            g.depth = dt; g.jit_pass = g.jit_ok; return 2;
        }
    }
    g.jit_pass = g.jit_ok && dt && dt == g.depth;
    return g.jit_pass;
}
int taa_jittered(void) { return g.jit_pass; }
void taa_jitter(double *x, double *y) { *x = g.jx; *y = g.jy; g.jit_used = 1; }
void taa_note_camera(const float *c, int n) {
    if (n < 84) return;
    for (int i = 0; i < 84; i++) g.cam[i] = c[i];
    g.cam_ok = c[56] > 0 && c[57] > c[56] && c[62] > 0 && c[70] > 0;
}
id<MTLResidencySet> taa_residency(void) { return g.rs; }

static int setup(id<MTLDevice> dev) {
    if (g.dev) return 1;
    if (g.failed) return 0;
    NSError *e = nil;
    g.comp = [dev newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&e];
    MTLResidencySetDescriptor *rd = [MTLResidencySetDescriptor new]; rd.label = @"TOTK TAA";
    g.rs = [dev newResidencySetWithDescriptor:rd error:&e];
    static const char *src =
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "struct P { float4x4 reproj; float2 size; float2 inv_size; float prev_valid; };\n"
        // view distance up to the near plane's factor: the depth has an infinite far plane (distance = near / (1 - depth))
        "static float lin(float z) { return 1.0 / max(1.0 - z, 1e-7); }\n"
        // camera motion of each depth pixel: where it was in the previous frame, in pixels of this texture; this frame's
        // depth for the next one; and the reactive mask (see the header)
        "kernel void taa_mv(depth2d<float, access::read> d [[texture(0)]], texture2d<float, access::write> mv [[texture(1)]],\n"
        "                   texture2d<float, access::read> pd [[texture(2)]], texture2d<float, access::write> cd [[texture(3)]],\n"
        "                   texture2d<float, access::write> rm [[texture(4)]],\n"
        "                   constant P &p [[buffer(0)]], uint2 g [[thread_position_in_grid]]) {\n"
        "  if (g.x >= uint(p.size.x) || g.y >= uint(p.size.y)) return;\n"
        "  float z = d.read(g);\n"
        "  float2 uv = (float2(g) + 0.5) * p.inv_size;\n"
        "  float4 c = p.reproj * float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, z * 2.0 - 1.0, 1.0);\n"
        "  float2 m = 0.0; float r = 0.0;\n"
        "  if (c.w > 1e-7) {\n"
        "    float3 n = c.xyz / c.w; float2 puv = float2(n.x * 0.5 + 0.5, 0.5 - 0.5 * n.y);\n"
        "    m = (puv - uv) * p.size;\n"
        "    if (p.prev_valid > 0.5 && z < 1.0 && all(puv >= 0.0) && all(puv < 1.0)) {\n"
        "      float le = lin(n.z * 0.5 + 0.5), best = 1e9; int2 q = int2(puv * p.size), hi = int2(p.size) - 1;\n"
        "      for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)\n"
        "        best = min(best, abs(lin(pd.read(uint2(clamp(q + int2(x, y), int2(0), hi))).x) - le) / le);\n"
        "      r = saturate((best - 0.04) / 0.06);\n"   // 4 % apart starts it, 10 % is the current frame only
        "    }\n"
        "  }\n"
        "  if (any(isnan(m)) || any(isinf(m))) m = 0.0;\n"
        "  if (isnan(r)) r = 0.0;\n"
        "  mv.write(float4(m, 0.0, 0.0), g); cd.write(float4(z, 0.0, 0.0, 0.0), g); rm.write(float4(r, 0.0, 0.0, 0.0), g);\n"
        "}\n";
    MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;
    id<MTLLibrary> lib = mtl_counted_library(dev, @(src), o, &e);
    id<MTLFunction> fn = lib ? [lib newFunctionWithName:@"taa_mv"] : nil;
    g.mv_ps = fn ? mtl_counted_compute(dev, fn, &e) : nil;
    MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new]; ad.maxBufferBindCount = 1; ad.maxTextureBindCount = 5;
    for (int i = 0; i < TAA_SLOTS && g.rs; i++) {
        g.args[i] = [dev newArgumentTableWithDescriptor:ad error:&e];
        g.par[i] = [dev newBufferWithLength:256 options:MTLResourceStorageModeShared];
        if (g.par[i]) [g.rs addAllocation:g.par[i]];
    }
    if (!g.comp || !g.rs || !g.mv_ps || !g.args[TAA_SLOTS - 1] || !g.par[TAA_SLOTS - 1]) {
        TLOG("not available: %s", e ? e.localizedDescription.UTF8String : "MetalFX / Metal 4 objects");
        g.failed = 1; return 0;
    }
    [g.rs commit];
    g.fence = [dev newFence];
    g.dev = dev;
    return 1;
}
static int reactive_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_TAA_REACTIVE"); v = !(e && !strcmp(e, "0")); } return v; }
static id<MTLTexture> mk(MTLPixelFormat f, NSUInteger w, NSUInteger h, MTLTextureUsage u) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
    d.usage = u; d.storageMode = MTLStorageModePrivate;
    id<MTLTexture> t = [g.dev newTextureWithDescriptor:d];
    if (t) [g.rs addAllocation:t];
    return t;
}
static MTLTextureUsage react_usage(id<MTLFXTemporalScalerBase> sc) {   // what MetalFX needs of the mask: renamed reactiveMaskTextureUsage in the 27 SDKs, older SDKs lack it
#if defined(__MAC_27_0)
    if (@available(macOS 27.0, iOS 27.0, *)) return sc.reactiveMaskTextureUsage;
#endif
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return sc.reactiveTextureUsage;
#pragma clang diagnostic pop
}
static int ensure_scaler(id<MTLTexture> src) {
    if (g.sc && g.w == src.width && g.h == src.height && g.fmt == src.pixelFormat) return 1;
    if (![MTLFXTemporalScalerDescriptor supportsMetal4FX:g.dev]) { g.failed = 1; TLOG("this GPU has no Metal 4 MetalFX temporal scaler"); return 0; }
    MTLFXTemporalScalerDescriptor *d = [MTLFXTemporalScalerDescriptor new];
    /* The output is RGBA16Float, not the scene's RG11B10Float: written back into 11 / 11 / 10 bits, red and blue rounded
       differently from frame to frame (the hazy distance flickered purple: red / blue flicker 3.9 / 4.0 against green 3.0;
       with RGBA16Float 3.1 / 2.9 against 2.6, below the game's own 3.8 / 3.2 / 3.0 without anti-aliasing). */
    MTLPixelFormat of = MTLPixelFormatRGBA16Float;
    d.colorTextureFormat = src.pixelFormat; d.outputTextureFormat = of;
    d.depthTextureFormat = MTLPixelFormatDepth32Float; d.motionTextureFormat = MTLPixelFormatRG16Float;
    d.inputWidth = d.outputWidth = src.width; d.inputHeight = d.outputHeight = src.height;
    /* No auto exposure: MetalFX's own estimate jumped now and then (after a few minutes of play, worst at dusk and at
       night), and the game's tone mapping turned that into a different tint of the whole frame for a moment: the sky
       went from (28, 98, 122) to (46, 83, 76) between two captures and hazy rocks seemed to glow. With the exposure
       left at 1 the same five minutes stayed smooth and flickered less than without anti-aliasing. */
    d.autoExposureEnabled = NO;
    d.reactiveMaskTextureEnabled = YES; d.reactiveMaskTextureFormat = MTLPixelFormatR16Float;   // all zero with TOTK_TAA_REACTIVE=0
    id<MTL4FXTemporalScaler> sc = [d newTemporalScalerWithDevice:g.dev compiler:g.comp];
    if (!sc) { g.retry_at = g.frame + 300; TLOG("temporal scaler %lux%lu (format %lu) not created; trying again in 300 frames", (unsigned long)src.width, (unsigned long)src.height, (unsigned long)src.pixelFormat); return 0; }
    keep_old(g.out); keep_old(g.mv); keep_old(g.react); keep_old(g.dh[0]); keep_old(g.dh[1]);
    keep_old(g.sc);
    MTLTextureUsage ru = react_usage(sc);
    g.out = mk(of, src.width, src.height, sc.outputTextureUsage | MTLTextureUsageShaderRead);
    g.mv = mk(MTLPixelFormatRG16Float, src.width, src.height, sc.motionTextureUsage | MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead);
    g.react = mk(MTLPixelFormatR16Float, src.width, src.height, ru | MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead);
    for (int i = 0; i < 2; i++) g.dh[i] = mk(MTLPixelFormatR32Float, src.width, src.height, MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead);
    [g.rs commit];
    if (!g.out || !g.mv || !g.react || !g.dh[0] || !g.dh[1]) { g.sc = nil; g.retry_at = g.frame + 300; TLOG("textures for %lux%lu not created; trying again in 300 frames", (unsigned long)src.width, (unsigned long)src.height); return 0; }
    g.sc = sc; g.w = src.width; g.h = src.height; g.fmt = src.pixelFormat; g.prev_ok = 0;
    TLOG("temporal scaler %lux%lu, scene format %lu, output RGBA16Float, 1:1 with jitter, reactive mask from depth %s", (unsigned long)g.w, (unsigned long)g.h, (unsigned long)g.fmt,
         reactive_on() ? "on" : "off (TOTK_TAA_REACTIVE=0)");
    return 1;
}
/* ---- The fast resolve (TOTK_TAA_FAST; see the header) ---- */
static const char *g_resolve_src =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    "struct R { float2 size; float2 inv_size; float alpha; float reset; float gamma; float motion; };\n"
    "static float mx3(float3 c) { return max(c.r, max(c.g, c.b)); }\n"
    // a tone-mapped colour for the clip and the blend, so a bright outlier weighs no more than a white one; and back
    "static float3 tm(float3 c) { return c / (1.0 + mx3(c)); }\n"
    "static float3 itm(float3 c) { return c / max(1.0 - mx3(c), 1e-3); }\n"
    "static float3 ycocg(float3 c) { return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0.0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25))); }\n"
    "static float3 rgb(float3 c) { return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }\n"
    "static float3 fin(float3 c) { return select(float3(0.0), c, isfinite(c)); }\n"
    // the history at a reprojected position: Catmull-Rom over 4x4 texels in five bilinear fetches (corners left out)
    "static float3 catmull(texture2d<float, access::sample> t, float2 uv, float2 size, float2 inv) {\n"
    "  constexpr sampler s(coord::normalized, filter::linear, address::clamp_to_edge);\n"
    "  float2 pos = uv * size, t1 = floor(pos - 0.5) + 0.5, f = pos - t1;\n"
    "  float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);\n"
    "  float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);\n"
    "  float2 w12 = w1 + w2, t0 = (t1 - 1.0) * inv, t3 = (t1 + 2.0) * inv, t12 = (t1 + w2 / w12) * inv;\n"
    "  float3 r = t.sample(s, float2(t12.x, t0.y)).rgb * (w12.x * w0.y) + t.sample(s, float2(t0.x, t12.y)).rgb * (w0.x * w12.y)\n"
    "           + t.sample(s, t12).rgb * (w12.x * w12.y) + t.sample(s, float2(t3.x, t12.y)).rgb * (w3.x * w12.y)\n"
    "           + t.sample(s, float2(t12.x, t3.y)).rgb * (w12.x * w3.y);\n"
    "  float w = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;\n"
    "  return max(r / max(w, 1e-4), 0.0);\n"
    "}\n"
    "kernel void taa_resolve(texture2d<float, access::read> cur [[texture(0)]], texture2d<float, access::read> mv [[texture(1)]],\n"
    "                        texture2d<float, access::read> rm [[texture(2)]], texture2d<float, access::sample> hist [[texture(3)]],\n"
    "                        texture2d<float, access::write> out [[texture(4)]], constant R &p [[buffer(0)]],\n"
    "                        uint2 g [[thread_position_in_grid]]) {\n"
    "  if (g.x >= uint(p.size.x) || g.y >= uint(p.size.y)) return;\n"
    "  int2 hi = int2(p.size) - 1; float3 m1 = 0.0, m2 = 0.0, c0 = 0.0;\n"
    "  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {\n"
    "    float3 c = ycocg(tm(max(fin(cur.read(uint2(clamp(int2(g) + int2(x, y), int2(0), hi))).rgb), 0.0)));\n"
    "    m1 += c; m2 += c * c; if (x == 0 && y == 0) c0 = c;\n"
    "  }\n"
    "  float3 mean = m1 / 9.0, sd = sqrt(max(m2 / 9.0 - mean * mean, 0.0));\n"
    // the taa_mv kernel's motion: pixels from here to where this surface was in the previous frame
    "  float2 v = fin(float3(mv.read(g).xy, 0.0)).xy, puv = (float2(g) + 0.5 + v) * p.inv_size;\n"
    "  float3 o = c0;\n"
    "  if (p.reset < 0.5 && all(puv >= 0.0) && all(puv <= 1.0)) {\n"
    "    float3 h = ycocg(tm(fin(catmull(hist, puv, p.size, p.inv_size))));\n"
    // variance clipping: the history keeps its colour only as far as this frame's neighbourhood spreads, toward the mean
    "    float3 e = p.gamma * sd + 1e-4, d = h - mean, a = abs(d / e); float k = max(a.x, max(a.y, a.z));\n"
    "    if (k > 1.0) h = mean + d / k;\n"
    "    float alpha = max(p.alpha, saturate(rm.read(g).x));\n"   // something moved in or out of this pixel: the current frame
    "    alpha = max(alpha, saturate(length(v) * p.motion));\n"    // fast motion: less history, less smear
    "    o = mix(h, c0, alpha);\n"
    "  }\n"
    "  out.write(float4(fin(itm(saturate(rgb(o)))), 1.0), g);\n"
    "}\n";
static int ensure_fast(id<MTLTexture> src) {
    NSUInteger w = src.width, h = src.height;
    if (g.fast_failed) return 0;
    if (!g.rs_ps) {   // compiled once, the first time the fast mode runs (tens of milliseconds on the replay thread)
        NSError *e = nil;
        MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;
        id<MTLLibrary> lib = mtl_counted_library(g.dev, @(g_resolve_src), o, &e);
        id<MTLFunction> fn = lib ? [lib newFunctionWithName:@"taa_resolve"] : nil;
        g.rs_ps = fn ? mtl_counted_compute(g.dev, fn, &e) : nil;
        MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new]; ad.maxBufferBindCount = 1; ad.maxTextureBindCount = 5;
        for (int i = 0; i < TAA_SLOTS && g.rs_ps; i++) g.rargs[i] = [g.dev newArgumentTableWithDescriptor:ad error:&e];
        if (!g.rs_ps || !g.rargs[TAA_SLOTS - 1]) {
            g.fast_failed = 1; g.rs_ps = nil;
            TLOG("fast resolve not available (%s): edge smoothing stays with MetalFX", e ? e.localizedDescription.UTF8String : "pipeline");
            return 0;
        }
    }
    int inputs = g.mv && g.mv.width == w && g.mv.height == h;
    if (inputs && g.fo[0] && g.fw == w && g.fh == h) return 1;
    if (!inputs) {   // motion, mask and depth history at this size; a MetalFX scaler of the old size is built again when needed
        keep_old(g.mv); keep_old(g.react); keep_old(g.dh[0]); keep_old(g.dh[1]); keep_old(g.out); keep_old(g.sc);
        g.sc = nil; g.out = nil;
        MTLTextureUsage rw = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        g.mv = mk(MTLPixelFormatRG16Float, w, h, rw); g.react = mk(MTLPixelFormatR16Float, w, h, rw);
        for (int i = 0; i < 2; i++) g.dh[i] = mk(MTLPixelFormatR32Float, w, h, rw);
    }
    keep_old(g.fo[0]); keep_old(g.fo[1]);
    for (int i = 0; i < 2; i++) g.fo[i] = mk(MTLPixelFormatRGBA16Float, w, h, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    [g.rs commit];
    if (!g.mv || !g.react || !g.dh[0] || !g.dh[1] || !g.fo[0] || !g.fo[1]) {
        g.fo[0] = g.fo[1] = nil; g.fw = g.fh = 0; g.retry_at = g.frame + 300;
        TLOG("fast resolve: textures for %lux%lu not created; trying again in 300 frames", (unsigned long)w, (unsigned long)h);
        return 0;
    }
    g.fw = w; g.fh = h; g.prev_ok = 0;
    TLOG("fast resolve %lux%lu: one compute pass, alpha %.2f, gamma %.2f, reactive mask from depth %s", (unsigned long)w, (unsigned long)h,
         fast_alpha(), fast_gamma(), reactive_on() ? "on" : "off");
    return 1;
}
// 4x4 inverse (Gauss-Jordan, partial pivoting) and product, row-major, in double (world coordinates in the thousands).
static int inv4(const double a_[16], double r[16]) {
    double a[16]; memcpy(a, a_, sizeof a);
    for (int i = 0; i < 16; i++) r[i] = i % 5 == 0;
    for (int c = 0; c < 4; c++) {
        int p = c; for (int k = c + 1; k < 4; k++) if (fabs(a[k * 4 + c]) > fabs(a[p * 4 + c])) p = k;
        if (fabs(a[p * 4 + c]) < 1e-12) return 0;
        if (p != c) for (int k = 0; k < 4; k++) { double t = a[c * 4 + k]; a[c * 4 + k] = a[p * 4 + k]; a[p * 4 + k] = t; t = r[c * 4 + k]; r[c * 4 + k] = r[p * 4 + k]; r[p * 4 + k] = t; }
        double s = 1.0 / a[c * 4 + c];
        for (int k = 0; k < 4; k++) { a[c * 4 + k] *= s; r[c * 4 + k] *= s; }
        for (int q = 0; q < 4; q++) if (q != c) { double f = a[q * 4 + c]; if (f != 0) for (int k = 0; k < 4; k++) { a[q * 4 + k] -= f * a[c * 4 + k]; r[q * 4 + k] -= f * r[c * 4 + k]; } }
    }
    return 1;
}
static void mul4(const double a[16], const double b[16], double r[16]) {
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { double s = 0; for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; r[i * 4 + j] = s; }
}
static int camera_cut(void) {
    double dx = g.cam[47] - g.prev[47], dy = g.cam[51] - g.prev[51], dz = g.cam[55] - g.prev[55];
    double f = g.cam[8] * g.prev[8] + g.cam[9] * g.prev[9] + g.cam[10] * g.prev[10];   // view z axes
    return sqrt(dx * dx + dy * dy + dz * dz) > 8.0 || f < cos(25.0 * M_PI / 180.0);
}

id<MTLTexture> taa_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> src) {
    if (!g.active || g.up || g.frame < g.retry_at || !cb || !src || src.textureType != MTLTextureType2D) return nil;
    if (g.encoded_frame == g.frame + 1 && src == g.last_src) return g.last_out;   // the compose shader again in the same frame
    /* One scene a frame, the one the G-buffer depth belongs to. A second compose draw in the frame reads a picture the first
       one made (for some frames after a video, and when a menu opens; with HDR on it has another format, and the scaler was built
       again twice a frame): it is anti-aliased already. The temporal upscale has the same rule. */
    if (g.encoded_frame == g.frame + 1) return nil;
    id<MTLTexture> depth = g.depth;
    if (!depth || !g.cam_ok || depth.width != src.width || depth.height != src.height) { g.missing++; g.prev_ok = 0; return nil; }
    int fast = g.fast && !g.fast_failed;
    if (!setup(src.device) || !(fast ? ensure_fast(src) : ensure_scaler(src))) return nil;
    int reset = !g.prev_ok || g.encoded_frame != g.frame || camera_cut();   // also after a frame without anti-aliasing (menus, loading)
    double vc[16], vp[16], ic[16], m[16];
    for (int i = 0; i < 16; i++) { vc[i] = g.cam[12 + i]; vp[i] = reset ? g.cam[12 + i] : g.prev[12 + i]; }
    if (!inv4(vc, ic)) { g.missing++; g.prev_ok = 0; return nil; }
    mul4(vp, ic, m);
    int s = g.slot = (g.slot + 1) % TAA_SLOTS;
    float *par = g.par[s].contents;
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) par[c * 4 + r] = (float)m[r * 4 + c];   // float4x4 is column-major
    par[16] = (float)src.width; par[17] = (float)src.height; par[18] = 1.0f / src.width; par[19] = 1.0f / src.height;
    par[20] = !reset && reactive_on() ? 1.0f : 0.0f;   // last frame's depth (dh[dh_i ^ 1]) belongs to this history
    [g.args[s] setTexture:depth.gpuResourceID atIndex:0]; [g.args[s] setTexture:g.mv.gpuResourceID atIndex:1]; [g.args[s] setAddress:g.par[s].gpuAddress atIndex:0];
    [g.args[s] setTexture:g.dh[g.dh_i ^ 1].gpuResourceID atIndex:2]; [g.args[s] setTexture:g.dh[g.dh_i].gpuResourceID atIndex:3];
    [g.args[s] setTexture:g.react.gpuResourceID atIndex:4];
    g.dh_i ^= 1;
    id<MTL4ComputeCommandEncoder> e = [cb computeCommandEncoder];
    [e barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageDispatch visibilityOptions:MTL4VisibilityOptionDevice];   // the scene and depth are done
    [e setComputePipelineState:g.mv_ps]; [e setArgumentTable:g.args[s]];
    [e dispatchThreads:MTLSizeMake(src.width, src.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    id<MTLTexture> out = g.out;
    if (fast) {   // the resolve reads the motion and mask just written, and last frame's output as its history
        id<MTLTexture> hist = g.fo[g.fo_i]; out = g.fo[g.fo_i ^ 1]; g.fo_i ^= 1;
        float *rp = (float *)((char *)g.par[s].contents + 128);   // after taa_mv's parameters (96 bytes)
        rp[0] = (float)src.width; rp[1] = (float)src.height; rp[2] = 1.0f / src.width; rp[3] = 1.0f / src.height;
        rp[4] = fast_alpha(); rp[5] = reset ? 1.0f : 0.0f;
        rp[6] = fast_gamma(); rp[7] = 1.0f / 64.0f;   // 64 px a frame: the current frame only
        id<MTL4ArgumentTable> ra = g.rargs[s];
        [ra setTexture:src.gpuResourceID atIndex:0]; [ra setTexture:g.mv.gpuResourceID atIndex:1]; [ra setTexture:g.react.gpuResourceID atIndex:2];
        [ra setTexture:hist.gpuResourceID atIndex:3]; [ra setTexture:out.gpuResourceID atIndex:4]; [ra setAddress:g.par[s].gpuAddress + 128 atIndex:0];
        [e barrierAfterEncoderStages:MTLStageDispatch beforeEncoderStages:MTLStageDispatch visibilityOptions:MTL4VisibilityOptionDevice];
        [e setComputePipelineState:g.rs_ps]; [e setArgumentTable:ra];
        [e dispatchThreads:MTLSizeMake(src.width, src.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    }
    [e updateFence:g.fence afterEncoderStages:MTLStageDispatch];
    [e endEncoding];
    if (!fast) {
        g.sc.colorTexture = src; g.sc.depthTexture = depth; g.sc.motionTexture = g.mv; g.sc.outputTexture = g.out; g.sc.reactiveMaskTexture = g.react;
        g.sc.inputContentWidth = src.width; g.sc.inputContentHeight = src.height;
        g.sc.jitterOffsetX = g.jit_used ? (float)g.jx : 0; g.sc.jitterOffsetY = g.jit_used ? (float)g.jy : 0;   // what the geometry got
        g.sc.motionVectorScaleX = 1; g.sc.motionVectorScaleY = 1; g.sc.depthReversed = NO; g.sc.reset = reset; g.sc.fence = g.fence;
        [g.sc encodeToCommandBuffer:cb];
        g.sc.colorTexture = nil; g.sc.depthTexture = nil; g.sc.motionTexture = nil; g.sc.outputTexture = nil; g.sc.reactiveMaskTexture = nil;
    } else g.fast_done++;
    memcpy(g.prev, g.cam, sizeof g.cam); g.prev_ok = 1;
    g.resets += reset; g.done++;
    g.last_src = src; g.last_out = out; g.encoded_frame = g.frame + 1;
    return out;
}
/* ---- Temporal upscaling (TOTK_MFX_TEMPORAL; see the header) ---- */
#define UP_CACHE 3   // scalers kept with their outputs, by size: a dynamic-resolution level that comes back needs no build
typedef struct { id<MTL4FXTemporalScaler> sc; id<MTLTexture> out; NSUInteger w, h, ow, oh; MTLPixelFormat fmt; uint64_t used, enc_ns; double ms, warm_ms; } up_t;
static struct {
    up_t cache[UP_CACHE]; int ncache, cur;                          // the replay thread's; cur: the scaler in use, -1 none
    id<MTLTexture> mv, react, dh[2]; NSUInteger iw, ih; int dh_i;   // at the scene's size, shared by the kept scalers
    id<MTLRenderPipelineState> copy_ps[2]; MTLPixelFormat copy_fmt[2]; id<MTL4ArgumentTable> cargs[TAA_SLOTS];
    NSUInteger cw, ch;                                              // the content of the last frame upscaled
    const char *reset_why;                                          // why the history is gone, for the next frame's log line
    uint64_t done, resets, missing, waited, declined, switches, builds, rewarms, bad_until_ms;
    uint64_t site_frame; int site_seen;                             // the last frame the replay found an upscale draw it could take
    up_t bad;                                                       // the size of a build that failed: not tried again for a while
} u = {.cur = -1};
#define UP_COLD_NS 1000000000ull   // a kept scaler idle this long is encoded again in the background before its next frame (up_rewarm)
static os_unfair_lock u_lock = OS_UNFAIR_LOCK_INIT;
static struct { int busy, has; up_t b; const char *why; } u_pend;   // the background build and its result (u_lock)
static struct { int busy; const void *sc; uint64_t done_ns; double ms; } u_warm;   // the background warm-up of a kept scaler (u_lock)
static _Atomic int g_up_on = -1;
static uint64_t up_now_ms(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000; }

int tup_enabled(void) {
    int on = atomic_load_explicit(&g_up_on, memory_order_relaxed);
    if (on < 0) {
        const char *e = getenv("TOTK_MFX_TEMPORAL"); on = e && strcmp(e, "0");
#ifdef GAME_BOTW
        if (on) TLOG("MetalFX temporal upscaling (TOTK_MFX_TEMPORAL) is wired for Tears of the Kingdom's upscale draw only");
        on = 0;
#endif
        atomic_store(&g_up_on, on);
        TLOG("MetalFX temporal upscaling (TOTK_MFX_TEMPORAL, flag mfx_temporal; experimental): %s", on ? "on" : "off");
    }
    return on;
}
/* flag mfx_temporal: taken at the next frame end, like key 5 (a frame is jittered for one temporal pass or none). */
void tup_set(int on) {
    (void)tup_enabled();
#ifdef GAME_BOTW
    on = 0;
#endif
    atomic_store(&g_up_on, !!on); TLOG("[flag] mfx_temporal = %d", !!on);
}
/* TOTK_MFX_TEMPORAL_MIPBIAS=<lod> (-4..0, with TOTK_MFX_TEMPORAL=1 at launch): added to the level of detail of the
   material samplers (nvn_mtl.m samp_by_id, the ones TOTK_ANISO raises), so that a scene rendered below the output samples
   the finer mip levels the output needs; the scaler resolves the extra aliasing over its jitter phases. Read as the
   samplers are made: a launch setting, which flag mfx_temporal does not change. */
float tup_mip_bias(void) {
    static float b = NAN;
    if (isnan(b)) {
        const char *e = getenv("TOTK_MFX_TEMPORAL_MIPBIAS"), *on = getenv("TOTK_MFX_TEMPORAL"); float v = e ? strtof(e, NULL) : 0;
        b = on && strcmp(on, "0") && tup_enabled() && v >= -4 && v <= 0 ? v : 0;   // with the upscale on at launch only (never Breath of the Wild)
        if (e) TLOG("material samplers' mip bias (TOTK_MFX_TEMPORAL_MIPBIAS): %.2f%s", b, b != v ? " (needs TOTK_MFX_TEMPORAL=1 at launch)" : "");
    }
    return b;
}
static MTLFXTemporalScalerDescriptor *up_desc(NSUInteger w, NSUInteger h, MTLPixelFormat f, NSUInteger ow, NSUInteger oh) {
    MTLFXTemporalScalerDescriptor *d = [MTLFXTemporalScalerDescriptor new];
    d.colorTextureFormat = f; d.outputTextureFormat = MTLPixelFormatRGBA16Float;
    d.depthTextureFormat = MTLPixelFormatDepth32Float; d.motionTextureFormat = MTLPixelFormatRG16Float;
    d.inputWidth = w; d.inputHeight = h; d.outputWidth = ow; d.outputHeight = oh;
    d.autoExposureEnabled = NO;   // display values after tone mapping; key 5's reasons too (ensure_scaler)
    d.reactiveMaskTextureEnabled = YES; d.reactiveMaskTextureFormat = MTLPixelFormatR16Float;
    /* The content may be smaller than the texture (a scene texture kept over a size change, PR #42's case). The largest
       scale stays at 2 where it can: MetalFX sizes its network for the smallest content it is told of (twice that, 2026-10-26
       probe), so a wider range would cost detail in every frame. */
    float sx = (float)ow / w, sy = (float)oh / h;
    float lo = fmaxf(fminf(sx, sy), [MTLFXTemporalScalerDescriptor supportedInputContentMinScaleForDevice:g.dev]);
    float hi = fminf(fmaxf(fmaxf(sx, sy), 2.0f), [MTLFXTemporalScalerDescriptor supportedInputContentMaxScaleForDevice:g.dev]);
    d.inputContentPropertiesEnabled = YES; d.inputContentMinScale = lo; d.inputContentMaxScale = hi > lo ? hi : lo;
    d.requiresSynchronousInitialization = YES;   // built off the frame path: what is handed over runs at full speed at once
    return d;
}
/* Background queue: one encode of a new scaler on a command buffer of its own, waited for. MetalFX finishes setting a
   scaler up at its first encode (about 14 ms of CPU on the encoding thread, 2026-10-26 probe): done here, that is not
   the replay's (a size change showed one 33 ms frame with 16 ms of submit time without it). The textures are throwaway;
   the first real frame resets the history anyway. */
static double up_warm(id<MTL4FXTemporalScaler> sc, id<MTLTexture> out, NSUInteger w, NSUInteger h, MTLPixelFormat f,
                      id<MTLTexture> mv, id<MTLTexture> react) {   // mv, react: the replay's own, when not in use (up_rewarm)
    static id<MTL4CommandQueue> q; static id<MTL4CommandAllocator> al;
    if (!q) { q = [g.dev newMTL4CommandQueue]; al = [g.dev newCommandAllocator]; }
    id<MTLResidencySet> rs = [g.dev newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    MTLPixelFormat fs[4] = {f, MTLPixelFormatDepth32Float, MTLPixelFormatRG16Float, MTLPixelFormatR16Float};
    MTLTextureUsage us[4] = {sc.colorTextureUsage, sc.depthTextureUsage, sc.motionTextureUsage, react_usage(sc)};
    id<MTLTexture> t[4] = {nil, nil, mv, react};
    for (int i = 0; i < 4; i++) {
        if (t[i]) { [rs addAllocation:t[i]]; continue; }
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fs[i] width:w height:h mipmapped:NO];
        td.usage = us[i] | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
        if (!(t[i] = [g.dev newTextureWithDescriptor:td])) return -1;
        [rs addAllocation:t[i]];
    }
    if (!q || !al || !rs) return -1;
    [rs addAllocation:out]; [rs commit];
    uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    [al reset];
    id<MTL4CommandBuffer> cb = [g.dev newCommandBuffer];
    [cb beginCommandBufferWithAllocator:al]; [cb useResidencySet:rs];
    sc.colorTexture = t[0]; sc.depthTexture = t[1]; sc.motionTexture = t[2]; sc.reactiveMaskTexture = t[3]; sc.outputTexture = out;
    /* content a real frame can have: within the scaler's scale range (a scene texture taller or wider than the canvas) */
    sc.inputContentWidth = MIN(w, (NSUInteger)(out.width / sc.inputContentMinScale));
    sc.inputContentHeight = MIN(h, (NSUInteger)(out.height / sc.inputContentMinScale));
    sc.jitterOffsetX = 0; sc.jitterOffsetY = 0;
    sc.motionVectorScaleX = 1; sc.motionVectorScaleY = 1; sc.depthReversed = NO; sc.reset = YES; sc.fence = nil;
    [sc encodeToCommandBuffer:cb];
    sc.colorTexture = nil; sc.depthTexture = nil; sc.motionTexture = nil; sc.reactiveMaskTexture = nil; sc.outputTexture = nil;
    [cb endCommandBuffer];
    double enc = (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e6;
    dispatch_semaphore_t done = dispatch_semaphore_create(0); __block int bad = 0;
    MTL4CommitOptions *o = [MTL4CommitOptions new];
    [o addFeedbackHandler:^(id<MTL4CommitFeedback> fb) { bad = fb.error != nil; dispatch_semaphore_signal(done); }];
    [q commit:&cb count:1 options:o];
    /* However long it takes: the throwaway textures, the residency set and the allocator may go or be reused only then, and the
       scaler and its output go to the replay after it. Only the next build waits on this queue (the game's path meanwhile). */
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    return bad ? -1 : enc;
}
/* Background queue: one scaler and its output texture (the residency set is the replay thread's: up_adopt adds it). */
static void up_build(up_t b) {
    uint64_t t0 = up_now_ms(); const char *why = NULL;
    @autoreleasepool {
        b.sc = [up_desc(b.w, b.h, b.fmt, b.ow, b.oh) newTemporalScalerWithDevice:g.dev compiler:g.comp];
        if (!b.sc) why = "scaler not created";
        else {
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:b.ow height:b.oh mipmapped:NO];
            td.usage = b.sc.outputTextureUsage | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
            b.out = [g.dev newTextureWithDescriptor:td];
            if (!b.out) why = "output texture not created";
            else if ((b.warm_ms = up_warm(b.sc, b.out, b.w, b.h, b.fmt, nil, nil)) < 0) why = "first encode failed";
        }
    }
    b.ms = (double)(up_now_ms() - t0);
    if (why) { b.sc = nil; b.out = nil; }
    os_unfair_lock_lock(&u_lock); u_pend.b = b; u_pend.why = why; u_pend.has = 1; u_pend.busy = 0; os_unfair_lock_unlock(&u_lock);
}
static int up_rewarm_on(void) {   // TOTK_MFX_TEMPORAL_REWARM=0: a kept scaler comes back without the warm-up (up_rewarm), for comparisons
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_MFX_TEMPORAL_REWARM"); v = !(e && !strcmp(e, "0")); if (!v) TLOG("temporal upscale: kept scalers come back without a warm-up (TOTK_MFX_TEMPORAL_REWARM=0)"); }
    return v;
}
static int up_cold(const up_t *e) { return up_rewarm_on() && e->enc_ns && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - e->enc_ns > UP_COLD_NS; }
static int up_known(NSUInteger w, NSUInteger h) {   // a kept scaler takes a scene of this size, now (taa_pass: no jitter for one that does not)
    for (int i = 0; i < u.ncache; i++) if (u.cache[i].w == w && u.cache[i].h == h) return !up_cold(&u.cache[i]);
    return 0;
}
static int up_same(const up_t *e, NSUInteger w, NSUInteger h, MTLPixelFormat f, NSUInteger ow, NSUInteger oh) {
    return e->w == w && e->h == h && e->fmt == f && e->ow == ow && e->oh == oh;
}
static void up_adopt(void) {   // a finished build goes into the kept scalers (the least recently used one other than the current makes room)
    up_t b; const char *why; int has;
    os_unfair_lock_lock(&u_lock); has = u_pend.has; b = u_pend.b; why = u_pend.why; u_pend.has = 0; u_pend.b = (up_t){0}; os_unfair_lock_unlock(&u_lock);
    if (!has) return;
    if (why) {
        u.bad = b; u.bad_until_ms = up_now_ms() + 10000;
        TLOG("temporal upscaler %lux%lu (format %lu) -> %lux%lu: %s after %.0f ms; the game's own upscale stays, trying again in 10 s",
             (unsigned long)b.w, (unsigned long)b.h, (unsigned long)b.fmt, (unsigned long)b.ow, (unsigned long)b.oh, why, b.ms);
        return;
    }
    [g.rs addAllocation:b.out]; [g.rs commit];
    int slot = u.ncache;
    if (slot == UP_CACHE) {
        slot = -1;
        for (int i = 0; i < UP_CACHE; i++) if (i != u.cur && (slot < 0 || u.cache[i].used < u.cache[slot].used)) slot = i;
        os_unfair_lock_lock(&u_lock);
        if (u_warm.sc == (__bridge const void *)u.cache[slot].sc) u_warm.sc = NULL;   // a warm-up done for it is not the new one's
        os_unfair_lock_unlock(&u_lock);
        keep_old(u.cache[slot].sc); keep_old(u.cache[slot].out);   // the GPU may still use them for TAA_OLD frames
    } else u.ncache++;
    b.used = g.frame; u.cache[slot] = b; u.builds++;
    TLOG("temporal upscaler %lux%lu (format %lu) -> %lux%lu RGBA16Float, built in the background in %.0f ms (first encode there %.1f ms) (%s): "
         "content scale %.3f..%.3f, camera motion vectors in input pixels (scale 1), depth not reversed, exposure 1, reactive mask %s",
         (unsigned long)b.w, (unsigned long)b.h, (unsigned long)b.fmt, (unsigned long)b.ow, (unsigned long)b.oh, b.ms, b.warm_ms,
         NSStringFromClass([b.sc class]).UTF8String, b.sc.inputContentMinScale, b.sc.inputContentMaxScale,
         reactive_on() ? "from depth" : "off (TOTK_TAA_REACTIVE=0)");
}
static dispatch_queue_t up_queue(void) {   // the background builds and warm-ups, one at a time
    static dispatch_queue_t q;
    if (!q) q = dispatch_queue_create("totk.taa.upscaler", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    return q;
}
/* A kept scaler that has not run for UP_COLD_NS (a menu, the other canvas size). Its first frame back cost the game 17-38 ms
   (2026-10-27, prologue: after 10 s menus and 5 s at the other canvas size, MetalFX's Neural Engine and GPU networks alike;
   none after 2 s menus): the replay waited in the submission, or the GPU on the queue, while the GPU work itself was as
   usual. A new scaler, whose first encode is made in the background, has no such frame. So a cold one is encoded once more
   in the background first, with the replay's motion and mask textures when they fit (they idled as long); the game's own
   path draws meanwhile, a few frames whose history would be reset anyway. 1 when it is warm again. */
static int up_rewarm(int i) {
    up_t e = u.cache[i]; const void *key = (__bridge const void *)e.sc; uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    os_unfair_lock_lock(&u_lock);
    int busy = u_warm.busy, warm = u_warm.sc == key && u_warm.done_ns && now - u_warm.done_ns < UP_COLD_NS; double ms = u_warm.ms;
    if (!busy && !warm) { u_warm.busy = 1; u_warm.sc = key; u_warm.done_ns = 0; }
    os_unfair_lock_unlock(&u_lock);
    if (warm) {   // this scaler, encoded in the background a moment ago
        u.cache[i].enc_ns = now; u.rewarms++;
        if (u.rewarms <= 20) TLOG("temporal upscaler %lux%lu -> %lux%lu warm again at frame %llu (the background encode took %.1f ms)",
                                  (unsigned long)e.w, (unsigned long)e.h, (unsigned long)e.ow, (unsigned long)e.oh, (unsigned long long)g.frame, ms);
        return 1;
    }
    if (busy) return 0;
    id<MTLTexture> mv = u.mv && u.iw == e.w && u.ih == e.h ? u.mv : nil, react = mv ? u.react : nil;
    if (u.rewarms < 20) TLOG("temporal upscaler %lux%lu -> %lux%lu idle %.0f ms: encoding it again in the background from frame %llu; the game's own upscale meanwhile",
                             (unsigned long)e.w, (unsigned long)e.h, (unsigned long)e.ow, (unsigned long)e.oh,
                             (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - e.enc_ns) / 1e6, (unsigned long long)g.frame);
    dispatch_async(up_queue(), ^{
        up_warm(e.sc, e.out, e.w, e.h, e.fmt, mv, react);   // a failed one only leaves the slow frame
        uint64_t end = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        os_unfair_lock_lock(&u_lock); u_warm.busy = 0; u_warm.done_ns = end; u_warm.ms = (end - now) / 1e6; os_unfair_lock_unlock(&u_lock);
    });
    return 0;
}
/* 1 when the scaler for this input and canvas is current; otherwise it is built (or warmed) in the background (0 meanwhile). */
static int ensure_up(id<MTLTexture> src, id<MTLTexture> dst) {
    NSUInteger w = src.width, h = src.height, ow = dst.width, oh = dst.height; MTLPixelFormat f = src.pixelFormat;
    if (u.cur >= 0 && up_same(&u.cache[u.cur], w, h, f, ow, oh)) {
        if (up_cold(&u.cache[u.cur]) && !up_rewarm(u.cur)) return 0;
        u.cache[u.cur].used = g.frame; return 1;
    }
    up_adopt();
    for (int i = 0; i < u.ncache; i++) if (up_same(&u.cache[i], w, h, f, ow, oh)) {
        if (up_cold(&u.cache[i]) && !up_rewarm(i)) return 0;
        if (u.cur >= 0) {
            u.switches++;
            if (u.switches <= 20) TLOG("temporal upscaler: back to the kept %lux%lu -> %lux%lu scaler at frame %llu (history reset)",
                                       (unsigned long)w, (unsigned long)h, (unsigned long)ow, (unsigned long)oh, (unsigned long long)g.frame);
        }
        u.cur = i; u.cache[i].used = g.frame; g.prev_ok = 0; u.reset_why = "another scaler (a size change)";
        return 1;
    }
    if (u.bad_until_ms && up_now_ms() < u.bad_until_ms && up_same(&u.bad, w, h, f, ow, oh)) return 0;
    if (![MTLFXTemporalScalerDescriptor supportsMetal4FX:g.dev]) { g.failed = 1; TLOG("this GPU has no Metal 4 MetalFX temporal scaler"); return 0; }
    os_unfair_lock_lock(&u_lock); int start = !u_pend.busy && !u_pend.has; if (start) u_pend.busy = 1; os_unfair_lock_unlock(&u_lock);
    if (start) {   // a build for another size still running ends first; the next frame asks again
        up_t b = {.w = w, .h = h, .ow = ow, .oh = oh, .fmt = f};
        TLOG("temporal upscaler %lux%lu -> %lux%lu: building in the background from frame %llu; the game's own upscale (or MetalFX spatial) meanwhile",
             (unsigned long)w, (unsigned long)h, (unsigned long)ow, (unsigned long)oh, (unsigned long long)g.frame);
        dispatch_async(up_queue(), ^{ up_build(b); });
    }
    return 0;
}
static int up_inputs(id<MTL4FXTemporalScaler> sc, NSUInteger w, NSUInteger h) {   // motion, mask and depth history at the scene's size
    MTLTextureUsage mu = sc.motionTextureUsage, ru = react_usage(sc);
    if (u.mv && u.iw == w && u.ih == h && (u.mv.usage & mu) == mu && (u.react.usage & ru) == ru) return 1;
    keep_old(u.mv); keep_old(u.react); keep_old(u.dh[0]); keep_old(u.dh[1]);
    MTLTextureUsage rw = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead;
    u.mv = mk(MTLPixelFormatRG16Float, w, h, mu | rw); u.react = mk(MTLPixelFormatR16Float, w, h, ru | rw);
    for (int i = 0; i < 2; i++) u.dh[i] = mk(MTLPixelFormatR32Float, w, h, rw);
    [g.rs commit];
    if (!u.mv || !u.react || !u.dh[0] || !u.dh[1]) {   // what was made goes at the next call (keep_old above); not tried again for a while
        u.iw = u.ih = 0; g.retry_at = g.frame + 300;
        TLOG("temporal upscale: textures for %lux%lu not created; trying again in 300 frames", (unsigned long)w, (unsigned long)h); return 0;
    }
    u.iw = w; u.ih = h; g.prev_ok = 0; u.reset_why = "new input textures (a size change)";
    return 1;
}
/* TOTK_MFX_TEMPORAL_SHARPEN=<0..1> (default 0.5): the copy into the canvas sharpens with FSR 1's robust contrast-adaptive
   sharpening (RCAS: a cross of 5 texels, the negative lobe limited so that the result does not clip out of [0, 1]), at that
   share of its full strength; 0 copies texel for texel. MetalFX's temporal scaler has no sharpening of its own, and from
   1600x896 to 2560x1440 its picture came out softer than the game's EASU and the spatial scaler, which both sharpen.
   Against native 2560x1440 (2026-10-26, prologue ruins, world frozen, whole picture): PSNR 37.5 / 38.5 / 36.5 dB and SSIM
   0.949 / 0.957 / 0.955 at 0 / 0.5 / 1 (spatial 36.5 dB / 0.941, EASU 36.8 dB / 0.949); 1 sharpens still surfaces to native's
   edge contrast but Link's hair and outline lose most of their match. A launch setting. */
static float up_sharpen(void) {
    static float v = NAN;
    if (isnan(v)) { const char *e = getenv("TOTK_MFX_TEMPORAL_SHARPEN"); float x = e ? strtof(e, NULL) : 0.5f; v = x > 0 && x <= 1 ? x : 0;
                    TLOG("temporal upscale: RCAS sharpening %.2f (TOTK_MFX_TEMPORAL_SHARPEN)", v); }
    return v;
}
static id<MTLRenderPipelineState> up_copy_ps(MTLPixelFormat f) {   // our output into the canvas, texel for texel (or sharpened)
    for (int i = 0; i < 2; i++) if (u.copy_ps[i] && u.copy_fmt[i] == f) return u.copy_ps[i];
    static id<MTLLibrary> lib; NSError *e = nil;
    if (!lib) {
        char src[2400];
        snprintf(src, sizeof src,
            "#include <metal_stdlib>\nusing namespace metal;\n"
            "struct V { float4 p [[position]]; };\n"
            "vertex V tup_vs(uint id [[vertex_id]]) { float2 uv = float2((id << 1) & 2, id & 2); V o; o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
            "constant float SHARP = %.4f;\n"
            "fragment float4 tup_fs(V in [[stage_in]], texture2d<float, access::read> t [[texture(0)]]) {\n"
            "  uint2 p = uint2(in.p.xy); float4 c = t.read(p);\n"
            "  if (SHARP <= 0.0) return c;\n"
            "  uint2 hi = uint2(t.get_width() - 1, t.get_height() - 1);\n"
            "  float3 b = t.read(uint2(p.x, p.y > 0 ? p.y - 1 : 0)).rgb, d = t.read(uint2(p.x > 0 ? p.x - 1 : 0, p.y)).rgb;\n"
            "  float3 f = t.read(uint2(min(p.x + 1, hi.x), p.y)).rgb, h = t.read(uint2(p.x, min(p.y + 1, hi.y))).rgb, e = c.rgb;\n"
            "  if (!all(isfinite(b + d + f + h))) return c;\n"   // a NaN / Inf neighbour stays its own pixel (0 * Inf in the lobe)
            // FSR 1 RCAS (FsrRcasF; MIT, games/fefw/third_party/licenses/AMD-FidelityFX-MIT.txt): the strongest negative lobe for which the cross (centre included) does not clip out of [0, 1]
            "  float3 mn = saturate(min(min(b, d), min(f, h))), mx = saturate(max(max(b, d), max(f, h))), ec = saturate(e);\n"
            "  float3 lo = max(-(min(mn, ec) / max(4.0 * mx, 1e-4)), (1.0 - max(mx, ec)) / min(4.0 * mn - 4.0, -1e-4));\n"
            "  float lobe = max(-0.1875, min(max(lo.r, max(lo.g, lo.b)), 0.0)) * SHARP;\n"
            "  return float4((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), c.a);\n"
            "}\n", up_sharpen());
        MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;   // isfinite must not be folded away
        lib = mtl_counted_library(g.dev, @(src), o, &e);
        if (!lib) { TLOG("temporal upscale: copy shader not compiled: %s", e.localizedDescription.UTF8String); return nil; }
    }
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"tup_vs"]; pd.fragmentFunction = [lib newFunctionWithName:@"tup_fs"];
    pd.colorAttachments[0].pixelFormat = f;
    id<MTLRenderPipelineState> ps = mtl_counted_render(g.dev, pd, &e);
    if (!ps) { TLOG("temporal upscale: copy pipeline for format %lu not created: %s", (unsigned long)f, e.localizedDescription.UTF8String); return nil; }
    int i = !u.copy_ps[0] ? 0 : 1;
    keep_old(u.copy_ps[i]);   // a copy pass of the last frames may still use it
    u.copy_ps[i] = ps; u.copy_fmt[i] = f;
    return ps;
}
int tup_ready(id<MTLTexture> color, NSUInteger cw, NSUInteger ch, id<MTLTexture> dst) {
    if (!g.active || !g.up || g.failed || g.frame < g.retry_at) return 0;
    if (g.encoded_frame == g.frame + 1) { u.declined++; return 0; }   // a second upscale draw in one frame: the game's own
    if (!color || !dst || color.textureType != MTLTextureType2D || dst.textureType != MTLTextureType2D || !cw || !ch ||
        cw > color.width || ch > color.height || cw > dst.width || ch > dst.height || (cw == dst.width && ch == dst.height)) { u.declined++; return 0; }   // nothing to upscale
    id<MTLTexture> depth = g.depth;
    if (!depth || !g.cam_ok || depth.width != color.width || depth.height != color.height) {
        u.missing++; g.prev_ok = 0; u.reset_why = "a frame without the G-buffer depth or camera"; return 0;
    }
    if (!setup(color.device) || !ensure_up(color, dst)) { u.waited++; return 0; }
    up_t *e = &u.cache[u.cur];
    if (fmaxf((float)dst.width / cw, (float)dst.height / ch) > e->sc.inputContentMaxScale + 1e-3f) { u.declined++; return 0; }   // content too small for this scaler
    if (!up_inputs(e->sc, color.width, color.height) || !up_copy_ps(dst.pixelFormat)) { u.declined++; return 0; }
    MTL4ArgumentTableDescriptor *ad = nil; NSError *err = nil;
    for (int i = 0; i < TAA_SLOTS; i++) if (!u.cargs[i]) {
        if (!ad) { ad = [MTL4ArgumentTableDescriptor new]; ad.maxTextureBindCount = 1; }
        if (!(u.cargs[i] = [g.dev newArgumentTableWithDescriptor:ad error:&err])) { u.declined++; return 0; }
    }
    return 1;
}
/* The replay found an upscale draw the temporal upscale can take (nvn_mtl.m tup_dock): the temporal pass is the upscale's
   while such draws come (taa_frame_end), key 5's otherwise (a scene as large as the canvas, the handheld chain). */
void tup_note_site(void) { u.site_seen = 1; u.site_frame = g.frame; }
int tup_active(void) { return g.active && g.up; }
static _Atomic long g_up_log;   // flag tup_log <frames>: one line per upscaled frame (jitter, scale, reset, camera motion)
void tup_log_frames(long n) { atomic_store(&g_up_log, n); TLOG("[flag] tup_log: the next %ld upscaled frames", n); }

int tup_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> color, NSUInteger cw, NSUInteger ch, id<MTLTexture> dst, void (^mark)(char kind)) {
    if (u.cur < 0 || !u.mv || !cb || !g.depth) return 0;   // tup_ready first
    up_t *e = &u.cache[u.cur];
    const char *why = !g.prev_ok ? (u.reset_why ? u.reset_why : "the first frame") : g.encoded_frame != g.frame ?
                      "a frame without the upscale before (menu, loading, scaler being built)" : camera_cut() ? "a camera cut" : NULL;
    int reset = why != NULL, content = cw != u.cw || ch != u.ch;
    if (reset) u.resets++;
    if (content) TLOG("temporal upscale: content %lux%lu of the %lux%lu scene -> %lux%lu at frame %llu", (unsigned long)cw, (unsigned long)ch,
                      (unsigned long)color.width, (unsigned long)color.height, (unsigned long)dst.width, (unsigned long)dst.height, (unsigned long long)g.frame);
    u.reset_why = NULL;
    double vc[16], vp[16], ic[16], m[16];
    for (int i = 0; i < 16; i++) { vc[i] = g.cam[12 + i]; vp[i] = reset ? g.cam[12 + i] : g.prev[12 + i]; }
    if (!inv4(vc, ic)) { u.missing++; g.prev_ok = 0; return 0; }
    mul4(vp, ic, m);
    /* Motion and mask as for key 5, over the content (at the texture's origin): input pixels, pointing to the previous
       position. The depth history only belongs to this one when nothing about the input changed. */
    int s = g.slot = (g.slot + 1) % TAA_SLOTS;
    float *par = g.par[s].contents;
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) par[c * 4 + r] = (float)m[r * 4 + c];
    par[16] = (float)cw; par[17] = (float)ch; par[18] = 1.0f / cw; par[19] = 1.0f / ch;
    par[20] = !reset && !content && reactive_on() ? 1.0f : 0.0f;
    id<MTL4ArgumentTable> a = g.args[s];
    [a setTexture:g.depth.gpuResourceID atIndex:0]; [a setTexture:u.mv.gpuResourceID atIndex:1]; [a setAddress:g.par[s].gpuAddress atIndex:0];
    [a setTexture:u.dh[u.dh_i ^ 1].gpuResourceID atIndex:2]; [a setTexture:u.dh[u.dh_i].gpuResourceID atIndex:3];
    [a setTexture:u.react.gpuResourceID atIndex:4];
    u.dh_i ^= 1;
    if (mark) mark('T');
    id<MTL4ComputeCommandEncoder> ce = [cb computeCommandEncoder];
    [ce barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageDispatch visibilityOptions:MTL4VisibilityOptionDevice];   // the picture and depth are done
    [ce setComputePipelineState:g.mv_ps]; [ce setArgumentTable:a];
    [ce dispatchThreads:MTLSizeMake(cw, ch, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    [ce updateFence:g.fence afterEncoderStages:MTLStageDispatch];
    [ce endEncoding];
    if (mark) mark('X');
    float jx = g.jit_used ? (float)g.jx : 0, jy = g.jit_used ? (float)g.jy : 0;   // what the geometry got
    id<MTL4FXTemporalScaler> sc = e->sc;
    sc.colorTexture = color; sc.depthTexture = g.depth; sc.motionTexture = u.mv; sc.outputTexture = e->out; sc.reactiveMaskTexture = u.react;
    sc.inputContentWidth = cw; sc.inputContentHeight = ch;
    sc.jitterOffsetX = jx; sc.jitterOffsetY = jy;
    sc.motionVectorScaleX = 1; sc.motionVectorScaleY = 1; sc.depthReversed = NO; sc.reset = reset; sc.fence = g.fence;
    uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    [sc encodeToCommandBuffer:cb];
    uint64_t t1 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    sc.colorTexture = nil; sc.depthTexture = nil; sc.motionTexture = nil; sc.outputTexture = nil; sc.reactiveMaskTexture = nil;
    if (mark) mark('Y');
    if (reset && u.resets <= 40)
        TLOG("temporal upscale: history reset at frame %llu: %s (encode %.2f ms CPU, this scaler idle %.0f ms)", (unsigned long long)g.frame, why,
             (t1 - t0) / 1e6, e->enc_ns ? (t0 - e->enc_ns) / 1e6 : -1.0);
    e->enc_ns = t1;
    /* Into the canvas, every pixel (the game's upscale draw would have written them all; the UI comes after). The pass
       starts after the scaler's work; the replay's next encoder starts with a queue barrier of its own. */
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = dst; rp.colorAttachments[0].loadAction = MTLLoadActionDontCare; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTL4RenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
    [re barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice];
    [u.cargs[s] setTexture:e->out.gpuResourceID atIndex:0];
    [re setArgumentTable:u.cargs[s] atStages:MTLRenderStageFragment];
    [re setViewport:(MTLViewport){0, 0, (double)dst.width, (double)dst.height, 0, 1}];
    [re setRenderPipelineState:up_copy_ps(dst.pixelFormat)];
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];
    /* Jitter phases for the scale: ceil(8 x scale^2) (the GPTK MetalFX guide), from the next frame on. */
    double k = fmax((double)dst.width / cw, (double)dst.height / ch); unsigned ph = (unsigned)ceil(8 * k * k);
    ph = ph < 8 ? 8 : ph > 72 ? 72 : ph;
    if (ph != g.phases) TLOG("temporal upscale: scale %.3f, jitter Halton (2, 3) over %u phases", k, ph);
    g.phases = ph;
    long lg = atomic_load_explicit(&g_up_log, memory_order_relaxed);
    if (lg > 0) {
        atomic_store(&g_up_log, lg - 1);
        double mx = 0; for (int i = 0; i < 16; i++) mx = fmax(mx, fabs(m[i] - (i % 5 == 0)));   // 0 when the camera did not move
        TLOG("[tup-log] frame %llu: content %lux%lu -> %lux%lu, phase %u/%u jitter %+.4f %+.4f px (to MetalFX %+.4f %+.4f, geometry %s), "
             "motion scale 1, depth reversed 0, reset %d, camera reprojection off identity by %.3g",
             (unsigned long long)g.frame, (unsigned long)cw, (unsigned long)ch, (unsigned long)dst.width, (unsigned long)dst.height,
             g.jit_i, ph, g.jx, g.jy, jx, jy, g.jit_used ? "jittered" : "not jittered", reset, mx);
    }
    memcpy(g.prev, g.cam, sizeof g.cam); g.prev_ok = 1;
    u.done++; u.cw = cw; u.ch = ch;
    g.encoded_frame = g.frame + 1;
    return 1;
}
void tup_stats(char *out, size_t n) {
    const up_t *e = u.cur >= 0 ? &u.cache[u.cur] : NULL;
    snprintf(out, n, "frame %llu: temporally upscaled %llu (%lux%lu -> %lux%lu), history resets %llu, without depth or camera %llu, "
             "waiting for a scaler %llu, declined %llu, scalers built %llu, switches between kept scalers %llu, warmed again %llu",
             (unsigned long long)g.frame, (unsigned long long)u.done, (unsigned long)u.cw, (unsigned long)u.ch, (unsigned long)(e ? e->ow : 0),
             (unsigned long)(e ? e->oh : 0), (unsigned long long)u.resets, (unsigned long long)u.missing, (unsigned long long)u.waited,
             (unsigned long long)u.declined, (unsigned long long)u.builds, (unsigned long long)u.switches, (unsigned long long)u.rewarms);
}

void taa_frame_end(void) {
    int up = tup_enabled() && u.site_seen && g.frame - u.site_frame < 120, want = taa_enabled() || up, sw = want != g.active || up != g.up;
    if (sw) { g.active = want; g.up = up; g.prev_ok = 0; u.reset_why = "switched on"; }
    int fast = taa_fast_enabled();
    if (fast != g.fast) { g.fast = fast; g.prev_ok = 0; }   // the other resolve starts its history afresh
    g.frame++; gfx_retired_sweep(&g.old, g.rs, g.frame, TAA_OLD); g.depth = nil; g.cam_ok = 0; g.jit_pass = 0; g.jit_used = 0;
    if (g.encoded_frame != g.frame) g.last_src = nil;   // nothing was encoded in the frame that ended
    /* The geometry is jittered only after a frame MetalFX took: when it cannot run (no Metal 4 temporal scaler, a scaler
       not built yet, no camera), a moved picture with nothing to smooth it would shake. */
    g.jit_ok = !sw && g.active && !g.failed && g.frame >= g.retry_at && g.encoded_frame == g.frame;   // nor right after a switch: the other pass may not run yet
    g.jit_i = g.jit_i % (g.up && g.phases ? g.phases : 16) + 1;   // Halton 2, 3 over 16 frames (upscaling: more), centred on the pixel
    g.jx = halton(g.jit_i, 2) - 0.5; g.jy = halton(g.jit_i, 3) - 0.5;
    if (g.frame % 1800 == 0 && (taa_enabled() || g.up)) { char b[300]; if (g.up) tup_stats(b, sizeof b); else taa_stats(b, sizeof b); TLOG("%s", b); }
}
void taa_stats(char *out, size_t n) {
    snprintf(out, n, "frame %llu: anti-aliased %llu (fast resolve %llu, now %s), history resets %llu, without depth or camera %llu",
             (unsigned long long)g.frame, (unsigned long long)g.done, (unsigned long long)g.fast_done, g.fast && !g.fast_failed ? "fast" : "MetalFX",
             (unsigned long long)g.resets, (unsigned long long)g.missing);
}

/* ---- NVN2 DLSS via Metal 4 MTL4FXTemporalScaler (nvn_mtl.m dlss_eval) ---- */
#define DLSS_MFX_CACHE 4
typedef struct {
    id<MTL4FXTemporalScaler> sc;
    id<MTLTexture> out;            // intermediate output when dst lacks usage/format/origin match
    id<MTLTexture> depth_tmp;      // R32Float extraction when depth is combined Depth32Float_Stencil8
    id<MTLTexture> col_tmp, mv_tmp, bias_tmp;   // subrect/usage staging when needed
    uint64_t net, used;
    NSUInteger in_w, in_h, out_w, out_h;
    MTLPixelFormat cf, df, mf, bf, of;
    int use_bias, use_exp, depth_extract;
} dlss_mfx_ent;

typedef struct {
    id<MTLTexture> hist[2];
    uint64_t net, used, calls;
    NSUInteger w, h;
    int hi;
} dlss_fast_ent;

static struct {
    dlss_mfx_ent c[DLSS_MFX_CACHE];
    int n, failed;
    id<MTLComputePipelineState> depth_ps;
    id<MTL4ArgumentTable> dargs[TAA_SLOTS];
    id<MTLRenderPipelineState> copy_ps[2];
    MTLPixelFormat copy_fmt[2];
    id<MTL4ArgumentTable> cargs[TAA_SLOTS];
    int slot;
    uint64_t calls;
    // 1:1 native fast GPU temporal AA resolve (avoids macOS 27 BRNet ANE stall when iw==ow && ih==oh)
    dlss_fast_ent fc[DLSS_MFX_CACHE];
    int fn, fast_failed;
    id<MTLComputePipelineState> fast_ps;
    id<MTL4ArgumentTable> fargs[TAA_SLOTS];
    id<MTLBuffer> fpar[TAA_SLOTS];
    int fslot;
} g_dm;

static int dlss_fast_on(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("TOTK_DLSS_FAST");
#if defined(GAME_FEFW) && !TARGET_OS_IPHONE
        v = !(e && !strcmp(e, "0"));
#else
        v = e && *e && strcmp(e, "0");
#endif
        if (v) TLOG("DLSS 1:1 native resolve: fast GPU TAA (TOTK_DLSS_FAST=0 restores MetalFX BRNet)");
    }
    return v;
}

static const char *g_dlss_fast_src =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    "struct DP {\n"
    "  uint2 size; int2 base_c; int2 base_m; int2 base_b; int2 base_o;\n"
    "  float2 inv_size; float2 mv_scale;\n"
    "  float alpha; float reset; float gamma; float motion_k; float pre_exp; uint flags;\n"
    "};\n"
    "static inline half mx3(half3 c) { return max(c.r, max(c.g, c.b)); }\n"
    "static inline half3 tm(half3 c) { return c / (1.0h + mx3(c)); }\n"
    "static inline half3 itm(half3 c) { return c / max(1.0h - mx3(c), 1e-4h); }\n"
    "static inline half3 ycocg(half3 c) { return half3(dot(c, half3(0.25h, 0.5h, 0.25h)), dot(c, half3(0.5h, 0.0h, -0.5h)), dot(c, half3(-0.25h, 0.5h, -0.25h))); }\n"
    "static inline half3 rgb(half3 c) { return half3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }\n"
    "static inline half3 safe_h3(half3 c) { return clamp(c, half3(0.0h), half3(65504.0h)); }\n"
    "static inline half3 catmull(texture2d<half, access::sample> t, float2 uv, float2 size, float2 inv) {\n"
    "  constexpr sampler s(coord::normalized, filter::linear, address::clamp_to_edge);\n"
    "  float2 pos = uv * size, t1 = floor(pos - 0.5f) + 0.5f, f = pos - t1;\n"
    "  float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f)), w1 = 1.0f + f * f * (-2.5f + 1.5f * f);\n"
    "  float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f)), w3 = f * f * (-0.5f + 0.5f * f);\n"
    "  float2 w12 = w1 + w2, t0 = (t1 - 1.0f) * inv, t3 = (t1 + 2.0f) * inv, t12 = (t1 + w2 / w12) * inv;\n"
    "  half w_top = half(w12.x * w0.y), w_left = half(w0.x * w12.y), w_mid = half(w12.x * w12.y);\n"
    "  half w_right = half(w3.x * w12.y), w_bot = half(w12.x * w3.y);\n"
    "  half3 r = t.sample(s, float2(t12.x, t0.y)).rgb * w_top + t.sample(s, float2(t0.x, t12.y)).rgb * w_left\n"
    "          + t.sample(s, t12).rgb * w_mid + t.sample(s, float2(t3.x, t12.y)).rgb * w_right\n"
    "          + t.sample(s, float2(t12.x, t3.y)).rgb * w_bot;\n"
    "  half w = w_top + w_left + w_mid + w_right + w_bot;\n"
    "  return max(r / max(w, 1e-4h), half3(0.0h));\n"
    "}\n"
    "kernel void dlss_taa_resolve(texture2d<half, access::read> cur [[texture(0)]],\n"
    "                             texture2d<float, access::read> mv [[texture(1)]],\n"
    "                             texture2d<half, access::read> rm [[texture(2)]],\n"
    "                             texture2d<half, access::sample> hist [[texture(3)]],\n"
    "                             texture2d<half, access::write> hist_out [[texture(4)]],\n"
    "                             texture2d<half, access::write> dst [[texture(5)]],\n"
    "                             texture2d<float, access::read> exp_tex [[texture(6)]],\n"
    "                             constant DP &p [[buffer(0)]],\n"
    "                             uint2 g [[thread_position_in_grid]],\n"
    "                             uint2 lid [[thread_position_in_threadgroup]],\n"
    "                             uint2 tgid [[threadgroup_position_in_grid]]) {\n"
    "  threadgroup half3 tile[10][10];\n"
    "  half exp_s = half(p.pre_exp * ((p.flags & 2u) ? max(exp_tex.read(uint2(0, 0)).x, 1e-4f) : 1.0f));\n"
    "  int2 lo_c = p.base_c, hi_c = p.base_c + int2(p.size) - 1;\n"
    "  int2 origin = int2(tgid) * 8 - int2(1);\n"
    "  uint tid = lid.y * 8u + lid.x;\n"
    "  for (uint k = tid; k < 100u; k += 64u) {\n"
    "    uint ty = k / 10u, tx = k - ty * 10u;\n"
    "    int2 sc = clamp(p.base_c + origin + int2(tx, ty), lo_c, hi_c);\n"
    "    tile[ty][tx] = ycocg(tm(safe_h3(cur.read(uint2(sc)).rgb * exp_s)));\n"
    "  }\n"
    "  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    "  if (g.x >= p.size.x || g.y >= p.size.y) return;\n"
    "  half3 m1 = 0.0h, m2 = 0.0h;\n"
    "  uint cy = lid.y + 1u, cx = lid.x + 1u;\n"
    "  half3 c0 = tile[cy][cx];\n"
    "  for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {\n"
    "    half3 c = tile[cy + dy][cx + dx];\n"
    "    m1 += c; m2 += c * c;\n"
    "  }\n"
    "  half3 mean = m1 * (1.0h / 9.0h), sd = sqrt(max(m2 * (1.0h / 9.0h) - mean * mean, half3(0.0h)));\n"
    "  float2 v = mv.read(uint2(p.base_m + int2(g))).xy * p.mv_scale;\n"
    "  float2 puv = (float2(g) + 0.5f + v) * p.inv_size;\n"
    "  half3 o = c0;\n"
    "  if (p.reset < 0.5f && all(puv >= 0.0f) && all(puv <= 1.0f)) {\n"
    "    half3 h = ycocg(tm(safe_h3(catmull(hist, puv, float2(p.size), p.inv_size) * exp_s)));\n"
    "    half3 e = half(p.gamma) * sd + 1e-4h, d = h - mean, a = abs(d / e); half k = max(a.x, max(a.y, a.z));\n"
    "    if (k > 1.0h) h = mean + d / k;\n"
    "    half alpha = half(p.alpha);\n"
    "    if (p.flags & 1u) alpha = max(alpha, saturate(rm.read(uint2(p.base_b + int2(g))).x));\n"
    "    alpha = max(alpha, half(saturate(length(v) * p.motion_k)));\n"
    "    o = mix(h, c0, alpha);\n"
    "  }\n"
    "  half3 out_rgb = safe_h3(itm(clamp(rgb(o), half3(0.0h), half3(0.9995h))) / max(exp_s, 1e-4h));\n"
    "  half4 out_val = half4(out_rgb, 1.0h);\n"
    "  hist_out.write(out_val, g);\n"
    "  if (p.flags & 4u) dst.write(out_val, uint2(p.base_o + int2(g)));\n"
    "}\n";

static int dlss_fast_setup(void) {
    if (g_dm.fast_ps) return 1;
    if (g_dm.fast_failed) return 0;
    NSError *e = nil;
    MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeFast;
    id<MTLLibrary> lib = mtl_counted_library(g.dev, @(g_dlss_fast_src), o, &e);
    id<MTLFunction> fn = lib ? [lib newFunctionWithName:@"dlss_taa_resolve"] : nil;
    g_dm.fast_ps = fn ? mtl_counted_compute(g.dev, fn, &e) : nil;
    MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new]; ad.maxBufferBindCount = 1; ad.maxTextureBindCount = 7;
    int rs_dirty = 0;
    for (int i = 0; i < TAA_SLOTS && g_dm.fast_ps; i++) {
        g_dm.fargs[i] = [g.dev newArgumentTableWithDescriptor:ad error:&e];
        g_dm.fpar[i] = [g.dev newBufferWithLength:256 options:MTLResourceStorageModeShared];
        if (g_dm.fpar[i]) { [g.rs addAllocation:g_dm.fpar[i]]; rs_dirty = 1; }
    }
    if (rs_dirty) [g.rs commit];
    if (!g_dm.fast_ps || !g_dm.fargs[TAA_SLOTS - 1] || !g_dm.fpar[TAA_SLOTS - 1]) {
        g_dm.fast_failed = 1; g_dm.fast_ps = nil;
        TLOG("DLSS 1:1 fast TAA setup failed (%s): falling back to MetalFX BRNet", e ? e.localizedDescription.UTF8String : "pipeline");
        return 0;
    }
    return 1;
}

static dlss_fast_ent *dlss_fast_get(uint64_t net, NSUInteger w, NSUInteger h) {
    for (int i = 0; i < g_dm.fn; i++) {
        dlss_fast_ent *e = &g_dm.fc[i];
        if (e->net == net && e->w == w && e->h == h) { e->used = g_dm.calls; return e; }
    }
    int slot = g_dm.fn;
    if (slot == DLSS_MFX_CACHE) {
        slot = 0;
        for (int i = 1; i < DLSS_MFX_CACHE; i++) if (g_dm.fc[i].used < g_dm.fc[slot].used) slot = i;
        keep_old(g_dm.fc[slot].hist[0]); keep_old(g_dm.fc[slot].hist[1]);
    } else g_dm.fn++;
    dlss_fast_ent *e = &g_dm.fc[slot];
    *e = (dlss_fast_ent){0};
    MTLTextureUsage rw = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    e->hist[0] = mk(MTLPixelFormatRGBA16Float, w, h, rw);
    e->hist[1] = mk(MTLPixelFormatRGBA16Float, w, h, rw);
    [g.rs commit];
    if (!e->hist[0] || !e->hist[1]) { e->hist[0] = nil; e->hist[1] = nil; return NULL; }
    e->net = net; e->w = w; e->h = h; e->used = g_dm.calls;
    TLOG("DLSS -> 1:1 fast GPU TAA: net=%#llx %lux%lu (RGBA16Float ping-pong history)", (unsigned long long)net, (unsigned long)w, (unsigned long)h);
    return e;
}

static id<MTLRenderPipelineState> dlss_copy_ps(MTLPixelFormat f);
static int dlss_fast_encode(id<MTL4CommandBuffer> cb,
                            id<MTLTexture> color, id<MTLTexture> motion,
                            id<MTLTexture> bias, id<MTLTexture> exposure, id<MTLTexture> output,
                            const dlss_mfx_args *a, NSUInteger iw, NSUInteger ih,
                            float mx, float my) {
    if (!dlss_fast_setup()) return 0;
    dlss_fast_ent *e = dlss_fast_get(a->net, iw, ih);
    if (!e) return 0;
    int direct_write = (output.usage & MTLTextureUsageShaderWrite) != 0;
    int want_bias = bias && bias.textureType == MTLTextureType2D && bias.width >= iw && bias.height >= ih;
    int want_exp = exposure && exposure.textureType == MTLTextureType2D && exposure.width == 1 && exposure.height == 1 &&
                   (exposure.pixelFormat == MTLPixelFormatR16Float || exposure.pixelFormat == MTLPixelFormatR32Float);
    id<MTLTexture> hist_in = e->hist[e->hi];
    e->hi ^= 1;
    id<MTLTexture> hist_out = e->hist[e->hi];

    typedef struct {
        uint32_t size[2]; int32_t base_c[2]; int32_t base_m[2]; int32_t base_b[2]; int32_t base_o[2];
        float inv_size[2]; float mv_scale[2];
        float alpha, reset, gamma, motion_k, pre_exp; uint32_t flags;
    } dlss_fast_par;
    int s = g_dm.fslot = (g_dm.fslot + 1) % TAA_SLOTS;
    dlss_fast_par par = {
        .size = {(uint32_t)iw, (uint32_t)ih},
        .base_c = {a->base_c[0], a->base_c[1]},
        .base_m = {a->base_m[0], a->base_m[1]},
        .base_b = {a->base_b[0], a->base_b[1]},
        .base_o = {a->base_o[0], a->base_o[1]},
        .inv_size = {1.0f / (float)iw, 1.0f / (float)ih},
        .mv_scale = {mx, my},
        .alpha = fast_alpha(),
        .reset = (a->reset || e->calls == 0) ? 1.0f : 0.0f,
        .gamma = fast_gamma(),
        .motion_k = 0.015f,
        .pre_exp = a->pre_exposure > 0.0f ? a->pre_exposure : 1.0f,
        .flags = (want_bias ? 1u : 0u) | (want_exp ? 2u : 0u) | (direct_write ? 4u : 0u),
    };
    memcpy(g_dm.fpar[s].contents, &par, sizeof par);
    id<MTL4ArgumentTable> at = g_dm.fargs[s];
    [at setAddress:g_dm.fpar[s].gpuAddress atIndex:0];
    [at setTexture:color.gpuResourceID atIndex:0];
    [at setTexture:motion.gpuResourceID atIndex:1];
    [at setTexture:(want_bias ? bias : color).gpuResourceID atIndex:2];
    [at setTexture:hist_in.gpuResourceID atIndex:3];
    [at setTexture:hist_out.gpuResourceID atIndex:4];
    [at setTexture:(direct_write ? output : hist_out).gpuResourceID atIndex:5];
    [at setTexture:(want_exp ? exposure : color).gpuResourceID atIndex:6];

    id<MTL4ComputeCommandEncoder> ce = [cb computeCommandEncoder];
    [ce barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageDispatch visibilityOptions:MTL4VisibilityOptionDevice];
    [ce setComputePipelineState:g_dm.fast_ps];
    [ce setArgumentTable:at];
    [ce dispatchThreadgroups:MTLSizeMake((iw + 7) / 8, (ih + 7) / 8, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
    if (!direct_write && hist_out.pixelFormat == output.pixelFormat) {
        [ce barrierAfterEncoderStages:MTLStageDispatch beforeEncoderStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
        [ce copyFromTexture:hist_out sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                 sourceSize:MTLSizeMake(iw, ih, 1) toTexture:output destinationSlice:0 destinationLevel:0
          destinationOrigin:MTLOriginMake(a->base_o[0], a->base_o[1], 0)];
        [ce barrierAfterStages:MTLStageBlit beforeQueueStages:MTLStageAll visibilityOptions:MTL4VisibilityOptionDevice];
        [ce endEncoding];
    } else {
        [ce barrierAfterStages:MTLStageDispatch beforeQueueStages:MTLStageAll visibilityOptions:MTL4VisibilityOptionDevice];
        [ce endEncoding];
        if (!direct_write) {
            id<MTLRenderPipelineState> ps = dlss_copy_ps(output.pixelFormat);
            if (!ps) return 0;
            int cs = g_dm.slot = (g_dm.slot + 1) % TAA_SLOTS;
            [g_dm.cargs[cs] setTexture:hist_out.gpuResourceID atIndex:0];
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = output;
            rp.colorAttachments[0].loadAction = (a->base_o[0] == 0 && a->base_o[1] == 0 && iw == output.width && ih == output.height)
                ? MTLLoadActionDontCare : MTLLoadActionLoad;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTL4RenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
            [re barrierAfterQueueStages:MTLStageDispatch | MTLStageBlit beforeStages:MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice];
            [re setViewport:(MTLViewport){(double)a->base_o[0], (double)a->base_o[1], (double)iw, (double)ih, 0.0, 1.0}];
            [re setRenderPipelineState:ps];
            [re setArgumentTable:g_dm.cargs[cs] atStages:MTLRenderStageFragment];
            [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [re barrierAfterStages:MTLStageFragment beforeQueueStages:MTLStageAll visibilityOptions:MTL4VisibilityOptionDevice];
            [re endEncoding];
        }
    }
    e->calls++;
    g_dm.calls++;
    return 1;
}

static int dlss_depth_extract_setup(void) {
    if (g_dm.depth_ps) return 1;
    static const char *src =
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "kernel void dlss_depth_copy(depth2d<float, access::read> d [[texture(0)]],\n"
        "                            texture2d<float, access::write> o [[texture(1)]],\n"
        "                            uint2 p [[thread_position_in_grid]]) {\n"
        "  if (p.x < o.get_width() && p.y < o.get_height()) o.write(float4(d.read(p), 0.0, 0.0, 0.0), p);\n"
        "}\n";
    NSError *e = nil;
    MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;
    id<MTLLibrary> lib = mtl_counted_library(g.dev, @(src), o, &e);
    id<MTLFunction> fn = lib ? [lib newFunctionWithName:@"dlss_depth_copy"] : nil;
    g_dm.depth_ps = fn ? mtl_counted_compute(g.dev, fn, &e) : nil;
    MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new]; ad.maxTextureBindCount = 2;
    for (int i = 0; i < TAA_SLOTS && g_dm.depth_ps; i++) g_dm.dargs[i] = [g.dev newArgumentTableWithDescriptor:ad error:&e];
    return g_dm.depth_ps && g_dm.dargs[TAA_SLOTS - 1];
}

static id<MTLRenderPipelineState> dlss_copy_ps(MTLPixelFormat f) {
    for (int i = 0; i < 2; i++) if (g_dm.copy_ps[i] && g_dm.copy_fmt[i] == f) return g_dm.copy_ps[i];
    static id<MTLLibrary> lib;
    if (!lib) {
        static const char *src =
            "#include <metal_stdlib>\nusing namespace metal;\n"
            "struct V { float4 p [[position]]; float2 u; };\n"
            "vertex V dlss_vs(uint i [[vertex_id]]) { float2 q = float2((i << 1) & 2, i & 2); return {float4(q * 2.0 - 1.0, 0.0, 1.0), float2(q.x, 1.0 - q.y)}; }\n"
            "fragment float4 dlss_fs(V v [[stage_in]], texture2d<float> t [[texture(0)]]) {\n"
            "  constexpr sampler s(coord::normalized, filter::nearest, address::clamp_to_edge);\n"
            "  return t.sample(s, v.u);\n"
            "}\n";
        NSError *e = nil;
        lib = mtl_counted_library(g.dev, @(src), [MTLCompileOptions new], &e);
        if (!lib) return nil;
    }
    NSError *e = nil;
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"dlss_vs"];
    pd.fragmentFunction = [lib newFunctionWithName:@"dlss_fs"];
    pd.colorAttachments[0].pixelFormat = f;
    id<MTLRenderPipelineState> ps = mtl_counted_render(g.dev, pd, &e);
    if (!ps) return nil;
    MTL4ArgumentTableDescriptor *ad = nil;
    for (int i = 0; i < TAA_SLOTS; i++) if (!g_dm.cargs[i]) {
        if (!ad) { ad = [MTL4ArgumentTableDescriptor new]; ad.maxTextureBindCount = 1; }
        if (!(g_dm.cargs[i] = [g.dev newArgumentTableWithDescriptor:ad error:&e])) return nil;
    }
    int slot = !g_dm.copy_ps[0] ? 0 : 1;
    keep_old(g_dm.copy_ps[slot]);
    g_dm.copy_ps[slot] = ps; g_dm.copy_fmt[slot] = f;
    return ps;
}

static int dlss_depth_needs_extract(MTLPixelFormat f) {
    return f == MTLPixelFormatDepth32Float_Stencil8 || f == MTLPixelFormatX32_Stencil8
#if TARGET_OS_OSX
        || f == MTLPixelFormatDepth24Unorm_Stencil8 || f == MTLPixelFormatX24_Stencil8
#endif
    ;
}

static dlss_mfx_ent *dlss_mfx_get(uint64_t net, NSUInteger in_w, NSUInteger in_h,
                                  NSUInteger out_w, NSUInteger out_h,
                                  MTLPixelFormat cf, MTLPixelFormat df, MTLPixelFormat mf,
                                  MTLPixelFormat bf, int want_bias, int want_exp,
                                  MTLPixelFormat of) {
    int depth_extract = dlss_depth_needs_extract(df);
    MTLPixelFormat sc_df = depth_extract ? MTLPixelFormatR32Float : df;
    for (int i = 0; i < g_dm.n; i++) {
        dlss_mfx_ent *e = &g_dm.c[i];
        if (e->net == net && e->in_w == in_w && e->in_h == in_h && e->out_w == out_w && e->out_h == out_h &&
            e->cf == cf && e->df == sc_df && e->mf == mf && e->use_bias == want_bias &&
            (!want_bias || e->bf == bf) && e->use_exp == want_exp &&
            (e->of == of || (e->out && e->of == MTLPixelFormatRGBA16Float))) {
            e->used = g_dm.calls;
            return e;
        }
    }
    if (![MTLFXTemporalScalerDescriptor supportsMetal4FX:g.dev]) {
        g_dm.failed = 1; TLOG("DLSS MetalFX: GPU has no Metal 4 MTLFXTemporalScaler"); return NULL;
    }
    id<MTL4FXTemporalScaler> sc = nil;
    MTLPixelFormat chosen_of = of;
    int used_bias = want_bias;
    for (int attempt = 0; attempt < 3 && !sc; attempt++) {
        if (attempt == 1) chosen_of = MTLPixelFormatRGBA16Float;
        if (attempt == 2) used_bias = 0;
        MTLFXTemporalScalerDescriptor *d = [MTLFXTemporalScalerDescriptor new];
        d.colorTextureFormat = cf;
        d.depthTextureFormat = sc_df;
        d.motionTextureFormat = mf;
        d.outputTextureFormat = chosen_of;
        d.inputWidth = in_w; d.inputHeight = in_h;
        d.outputWidth = out_w; d.outputHeight = out_h;
        d.autoExposureEnabled = NO;
        d.reactiveMaskTextureEnabled = used_bias ? YES : NO;
        if (used_bias) d.reactiveMaskTextureFormat = bf;
        float sx = (float)out_w / (float)in_w, sy = (float)out_h / (float)in_h;
        float min_s = [MTLFXTemporalScalerDescriptor supportedInputContentMinScaleForDevice:g.dev];
        float max_s = [MTLFXTemporalScalerDescriptor supportedInputContentMaxScaleForDevice:g.dev];
        float lo = fmaxf(fminf(sx, sy), min_s);
        float hi = fminf(fmaxf(fmaxf(sx, sy), 2.0f), max_s);
        d.inputContentPropertiesEnabled = YES;
        d.inputContentMinScale = lo;
        d.inputContentMaxScale = hi > lo ? hi : lo;
        d.requiresSynchronousInitialization = YES;
        sc = [d newTemporalScalerWithDevice:g.dev compiler:g.comp];
    }
    if (!sc) {
        TLOG("DLSS MetalFX: scaler %lux%lu (cf=%lu df=%lu mf=%lu) -> %lux%lu (of=%lu) creation failed",
             (unsigned long)in_w, (unsigned long)in_h, (unsigned long)cf, (unsigned long)sc_df,
             (unsigned long)mf, (unsigned long)out_w, (unsigned long)out_h, (unsigned long)of);
        return NULL;
    }
    int slot = g_dm.n;
    if (slot == DLSS_MFX_CACHE) {
        slot = 0;
        for (int i = 1; i < DLSS_MFX_CACHE; i++) if (g_dm.c[i].used < g_dm.c[slot].used) slot = i;
        keep_old(g_dm.c[slot].sc); keep_old(g_dm.c[slot].out); keep_old(g_dm.c[slot].depth_tmp);
        keep_old(g_dm.c[slot].col_tmp); keep_old(g_dm.c[slot].mv_tmp); keep_old(g_dm.c[slot].bias_tmp);
    } else g_dm.n++;
    dlss_mfx_ent *e = &g_dm.c[slot];
    *e = (dlss_mfx_ent){0};
    e->sc = sc; e->net = net; e->used = g_dm.calls;
    e->in_w = in_w; e->in_h = in_h; e->out_w = out_w; e->out_h = out_h;
    e->cf = cf; e->df = sc_df; e->mf = mf; e->bf = bf; e->of = chosen_of;
    e->use_bias = used_bias; e->use_exp = want_exp; e->depth_extract = depth_extract;
    TLOG("DLSS -> MetalFX temporal scaler: net=%#llx %lux%lu -> %lux%lu (cf=%lu df=%lu%s mf=%lu of=%lu bias=%d exp=%d scale=%.2f..%.2f)",
         (unsigned long long)net, (unsigned long)in_w, (unsigned long)in_h, (unsigned long)out_w, (unsigned long)out_h,
         (unsigned long)cf, (unsigned long)sc_df, depth_extract ? "(extracted)" : "", (unsigned long)mf,
         (unsigned long)chosen_of, used_bias, want_exp, sc.inputContentMinScale, sc.inputContentMaxScale);
    return e;
}

int dlss_mfx_encode(id<MTL4CommandBuffer> cb,
                    id<MTLTexture> color, id<MTLTexture> depth, id<MTLTexture> motion,
                    id<MTLTexture> bias, id<MTLTexture> exposure, id<MTLTexture> output,
                    const dlss_mfx_args *a) {
    if (g_dm.failed || !cb || !color || !depth || !motion || !output || !a) return 0;
    if (color.textureType != MTLTextureType2D || depth.textureType != MTLTextureType2D ||
        motion.textureType != MTLTextureType2D || output.textureType != MTLTextureType2D) return 0;
    if (!setup(color.device)) return 0;

    NSUInteger iw = a->iw > 0 ? (NSUInteger)a->iw : color.width;
    NSUInteger ih = a->ih > 0 ? (NSUInteger)a->ih : color.height;
    NSUInteger ow = a->ow > 0 ? (NSUInteger)a->ow : output.width;
    NSUInteger oh = a->oh > 0 ? (NSUInteger)a->oh : output.height;
    if (!iw || !ih || !ow || !oh) return 0;

    static int log_on = -1, jit_sign = 0, mv_sign = 0, depth_rev_ovr = -2;
    if (log_on < 0) {
        log_on = getenv("TOTK_DLSS_LOG") != NULL;
        const char *js = getenv("TOTK_DLSS_JITTER_SIGN"); jit_sign = js ? atoi(js) : 1; if (!jit_sign) jit_sign = 1;
        const char *ms = getenv("TOTK_DLSS_MV_SIGN"); mv_sign = ms ? atoi(ms) : 1; if (!mv_sign) mv_sign = 1;
        const char *dr = getenv("TOTK_DLSS_DEPTH_REV"); depth_rev_ovr = dr ? atoi(dr) : -1;
    }

    if (dlss_fast_on() && iw == ow && ih == oh &&
        dlss_fast_encode(cb, color, motion, bias, exposure, output, a, iw, ih,
                         a->mv_x * (float)mv_sign, a->mv_y * (float)mv_sign))
        return 1;

    int need_c_stage = (a->base_c[0] != 0 || a->base_c[1] != 0);
    int need_d_stage = (a->base_d[0] != 0 || a->base_d[1] != 0);
    int need_m_stage = (a->base_m[0] != 0 || a->base_m[1] != 0);
    NSUInteger in_w = need_c_stage ? iw : color.width;
    NSUInteger in_h = need_c_stage ? ih : color.height;
    // Depth and motion must match input texture dimensions for MetalFX; if larger/offset, stage to (in_w, in_h).
    if (depth.width != in_w || depth.height != in_h) need_d_stage = 1;
    if (motion.width != in_w || motion.height != in_h) need_m_stage = 1;

    int want_bias = bias && bias.textureType == MTLTextureType2D && bias.width >= iw && bias.height >= ih;
    int want_exp = exposure && exposure.textureType == MTLTextureType2D && exposure.width == 1 && exposure.height == 1 &&
                   (exposure.pixelFormat == MTLPixelFormatR16Float || exposure.pixelFormat == MTLPixelFormatR32Float);

    dlss_mfx_ent *e = dlss_mfx_get(a->net, in_w, in_h, ow, oh,
                                   color.pixelFormat, depth.pixelFormat, motion.pixelFormat,
                                   want_bias ? bias.pixelFormat : MTLPixelFormatInvalid,
                                   want_bias, want_exp, output.pixelFormat);
    if (!e) return 0;

    id<MTL4FXTemporalScaler> sc = e->sc;
    if (iw > in_w || ih > in_h ||
        fmaxf((float)ow / (float)iw, (float)oh / (float)ih) > sc.inputContentMaxScale + 1e-3f ||
        fminf((float)ow / (float)iw, (float)oh / (float)ih) < sc.inputContentMinScale - 1e-3f) return 0;

    if ((color.usage & sc.colorTextureUsage) != sc.colorTextureUsage) need_c_stage = 1;
    if (!e->depth_extract && (depth.usage & sc.depthTextureUsage) != sc.depthTextureUsage) need_d_stage = 1;
    if ((motion.usage & sc.motionTextureUsage) != sc.motionTextureUsage) need_m_stage = 1;
    int need_b_stage = e->use_bias && (a->base_b[0] != 0 || a->base_b[1] != 0 || bias.width != in_w || bias.height != in_h ||
                                       (bias.usage & react_usage(sc)) != react_usage(sc));
    int direct_out = (output.pixelFormat == e->of) && (output.width == ow) && (output.height == oh) &&
                     (a->base_o[0] == 0 && a->base_o[1] == 0) &&
                     ((output.usage & sc.outputTextureUsage) == sc.outputTextureUsage);

    int rs_dirty = 0;
    if (!direct_out && !e->out) { e->out = mk(e->of, ow, oh, sc.outputTextureUsage | MTLTextureUsageShaderRead); rs_dirty = 1; }
    if (e->depth_extract && !e->depth_tmp) { e->depth_tmp = mk(MTLPixelFormatR32Float, in_w, in_h, sc.depthTextureUsage | MTLTextureUsageShaderWrite); rs_dirty = 1; }
    if (need_c_stage && !e->col_tmp) { e->col_tmp = mk(color.pixelFormat, in_w, in_h, sc.colorTextureUsage | MTLTextureUsageShaderRead); rs_dirty = 1; }
    if (!e->depth_extract && need_d_stage && !e->depth_tmp) { e->depth_tmp = mk(depth.pixelFormat, in_w, in_h, sc.depthTextureUsage | MTLTextureUsageShaderRead); rs_dirty = 1; }
    if (need_m_stage && !e->mv_tmp) { e->mv_tmp = mk(motion.pixelFormat, in_w, in_h, sc.motionTextureUsage | MTLTextureUsageShaderRead); rs_dirty = 1; }
    if (need_b_stage && !e->bias_tmp) { e->bias_tmp = mk(bias.pixelFormat, in_w, in_h, react_usage(sc) | MTLTextureUsageShaderRead); rs_dirty = 1; }
    if (rs_dirty) [g.rs commit];
    if ((!direct_out && !e->out) || (e->depth_extract && (!e->depth_tmp || !dlss_depth_extract_setup())) ||
        (need_c_stage && !e->col_tmp) || (!e->depth_extract && need_d_stage && !e->depth_tmp) ||
        (need_m_stage && !e->mv_tmp) || (need_b_stage && !e->bias_tmp)) return 0;

    // Barrier + optional input staging + fence for MetalFX
    id<MTL4ComputeCommandEncoder> ce = [cb computeCommandEncoder];
    MTLStages pre_before = (need_c_stage || need_d_stage || need_m_stage || need_b_stage ? MTLStageBlit : 0) |
                           (e->depth_extract ? MTLStageDispatch : 0);
    if (!pre_before) pre_before = MTLStageDispatch;
    [ce barrierAfterQueueStages:MTLStageFragment | MTLStageDispatch | MTLStageBlit
                   beforeStages:pre_before
              visibilityOptions:MTL4VisibilityOptionDevice];
    if (need_c_stage)
        [ce copyFromTexture:color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(a->base_c[0], a->base_c[1], 0)
                 sourceSize:MTLSizeMake(iw, ih, 1) toTexture:e->col_tmp destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    if (e->depth_extract) {
        int s = g_dm.slot = (g_dm.slot + 1) % TAA_SLOTS;
        id<MTL4ArgumentTable> da = g_dm.dargs[s];
        [da setTexture:depth.gpuResourceID atIndex:0];
        [da setTexture:e->depth_tmp.gpuResourceID atIndex:1];
        [ce setComputePipelineState:g_dm.depth_ps]; [ce setArgumentTable:da];
        [ce dispatchThreads:MTLSizeMake(iw, ih, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    } else if (need_d_stage) {
        [ce copyFromTexture:depth sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(a->base_d[0], a->base_d[1], 0)
                 sourceSize:MTLSizeMake(iw, ih, 1) toTexture:e->depth_tmp destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    }
    if (need_m_stage)
        [ce copyFromTexture:motion sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(a->base_m[0], a->base_m[1], 0)
                 sourceSize:MTLSizeMake(iw, ih, 1) toTexture:e->mv_tmp destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    if (need_b_stage)
        [ce copyFromTexture:bias sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(a->base_b[0], a->base_b[1], 0)
                 sourceSize:MTLSizeMake(iw, ih, 1) toTexture:e->bias_tmp destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [ce updateFence:g.fence afterEncoderStages:MTLStageDispatch | MTLStageBlit];
    [ce endEncoding];

    id<MTLTexture> sc_col = need_c_stage ? e->col_tmp : color;
    id<MTLTexture> sc_dep = (e->depth_extract || need_d_stage) ? e->depth_tmp : depth;
    id<MTLTexture> sc_mv  = need_m_stage ? e->mv_tmp : motion;
    id<MTLTexture> sc_out = direct_out ? output : e->out;
    id<MTLTexture> sc_bias = e->use_bias ? (need_b_stage ? e->bias_tmp : bias) : nil;

    // NVN2 / NGX DLSS flags: bit 3 (0x8) = DepthInverted (reversed depth)
    int depth_rev = depth_rev_ovr >= 0 ? (depth_rev_ovr != 0) : ((a->flags & 0x8u) != 0);
    float jx = a->jit_x * (float)jit_sign, jy = a->jit_y * (float)jit_sign;
    float mx = a->mv_x * (float)mv_sign,   my = a->mv_y * (float)mv_sign;

    if (log_on && g_dm.calls < 24) {
        TLOG("[dlss] #%llu net=%#llx in=%lux%lu(%lux%lu pf=%lu u=%#lx base=%d,%d) dep=(%lux%lu pf=%lu u=%#lx) "
             "mv=(%lux%lu pf=%lu scale=%.3f,%.3f) out=%lux%lu(%lux%lu pf=%lu u=%#lx direct=%d) "
             "jit=(%+.4f,%+.4f) flags=%#x drev=%d preExp=%.3f reset=%u bias=%p exp=%p",
             (unsigned long long)g_dm.calls, (unsigned long long)a->net,
             (unsigned long)iw, (unsigned long)ih, (unsigned long)color.width, (unsigned long)color.height,
             (unsigned long)color.pixelFormat, (unsigned long)color.usage, a->base_c[0], a->base_c[1],
             (unsigned long)depth.width, (unsigned long)depth.height, (unsigned long)depth.pixelFormat, (unsigned long)depth.usage,
             (unsigned long)motion.width, (unsigned long)motion.height, (unsigned long)motion.pixelFormat, mx, my,
             (unsigned long)ow, (unsigned long)oh, (unsigned long)output.width, (unsigned long)output.height,
             (unsigned long)output.pixelFormat, (unsigned long)output.usage, direct_out,
             jx, jy, a->flags, depth_rev, a->pre_exposure, a->reset, (__bridge void *)bias, (__bridge void *)exposure);
    }

    sc.colorTexture = sc_col;
    sc.depthTexture = sc_dep;
    sc.motionTexture = sc_mv;
    sc.outputTexture = sc_out;
    sc.reactiveMaskTexture = sc_bias;
    sc.exposureTexture = e->use_exp ? exposure : nil;
    sc.inputContentWidth = iw;
    sc.inputContentHeight = ih;
    sc.jitterOffsetX = jx;
    sc.jitterOffsetY = jy;
    sc.motionVectorScaleX = mx;
    sc.motionVectorScaleY = my;
    sc.depthReversed = depth_rev ? YES : NO;
    sc.preExposure = a->pre_exposure > 0.0f ? a->pre_exposure : 1.0f;
    sc.reset = (a->reset || g_dm.calls == 0) ? YES : NO;
    sc.fence = g.fence;
    [sc encodeToCommandBuffer:cb];
    sc.colorTexture = nil; sc.depthTexture = nil; sc.motionTexture = nil;
    sc.outputTexture = nil; sc.reactiveMaskTexture = nil; sc.exposureTexture = nil;

    if (!direct_out) {
        if (sc_out.pixelFormat == output.pixelFormat) {
            id<MTL4ComputeCommandEncoder> c2 = [cb computeCommandEncoder];
            [c2 barrierAfterQueueStages:MTLStageDispatch | MTLStageBlit beforeStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
            [c2 copyFromTexture:sc_out sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                     sourceSize:MTLSizeMake(ow, oh, 1) toTexture:output destinationSlice:0 destinationLevel:0
              destinationOrigin:MTLOriginMake(a->base_o[0], a->base_o[1], 0)];
            [c2 endEncoding];
        } else {
            id<MTLRenderPipelineState> ps = dlss_copy_ps(output.pixelFormat);
            if (!ps) return 0;
            int s = g_dm.slot = (g_dm.slot + 1) % TAA_SLOTS;
            [g_dm.cargs[s] setTexture:sc_out.gpuResourceID atIndex:0];
            MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
            rp.colorAttachments[0].texture = output;
            rp.colorAttachments[0].loadAction = (a->base_o[0] == 0 && a->base_o[1] == 0 && ow == output.width && oh == output.height)
                ? MTLLoadActionDontCare : MTLLoadActionLoad;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTL4RenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
            [re barrierAfterQueueStages:MTLStageDispatch | MTLStageBlit beforeStages:MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice];
            [re setViewport:(MTLViewport){(double)a->base_o[0], (double)a->base_o[1], (double)ow, (double)oh, 0.0, 1.0}];
            [re setRenderPipelineState:ps];
            [re setArgumentTable:g_dm.cargs[s] atStages:MTLRenderStageFragment];
            [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [re endEncoding];
        }
    }

    g_dm.calls++;
    return 1;
}

#endif   // TARGET_OS_VISION
