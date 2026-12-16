// Anti-aliasing and sharpening (Mac, Breath of the Wild 1.9.0; the effects page's rows, as 1.4.3's totk_finish.h).
// Game-specific and never needed to run the game; included by nvn_mtl.m right after totk_finish.h, on GAME_BOTW190 only.
// The game's FXAA bd7ffdd4 (FXAA 3.11, as TOTK's 22a61cb1) is also its upscale: the one draw reads the finished picture
// and writes the canvas (RGB only, mask 0x7), and the UI is drawn into the canvas after it. With MetalFX upscaling on and
// a picture smaller than the canvas, mfxup_dock replaces the whole draw (MetalFX anti-aliases instead); at the native
// sizes the picture is the canvas's size and the game's FXAA runs. So, unlike TOTK's, both act around that one draw:
// - FXAA off: the draw is not encoded; our pass draws its source into the canvas instead, texel for texel when the sizes
//   are equal, bilinear when they differ, RGB only (the alpha stays, as the game's mask leaves it; a clear still pending
//   for the canvas is done by the pass). Only a plain full-canvas draw is taken (one colour target, no blending, RGB
//   written and alpha not, the whole viewport and scissor); anything else keeps the game's own and is logged once.
// - SMAA / FXAA Quality (1.4.3's totk_smaa.h / totk_fxaa_quality.h, unchanged): on the picture at its own size into a
//   scratch image of its size and format, which the FXAA-off pass above then draws into the canvas. So the canvas's
//   mask, pending clear and size are the pass's, as with FXAA off. Everything is prepared before the game's draw is
//   dropped: a failed prepare keeps the game's FXAA, a failed encode draws the picture as FXAA off does.
// - Sharpening: FSR 1's RCAS (totk_finish.h fin_pass) at 25 to 100 % on the canvas, once per frame, after the scene is
//   in it (the draw above, ours, or MetalFX) and before the next draw that writes or reads the canvas: the first UI draw,
//   or in a frame without UI the copy to the screen. So the UI is not sharpened, and key 2's scene copy, taken at that
//   same UI draw, is the sharpened scene. Through a scratch image of the canvas's size, copied back.
// All read totk_aa_config.h's and totk_finish.h's switches (dm_gfx_aa_method_*, dm_gfx_*_quality_*, dm_gfx_sharpen_*;
// "flag aa_method", "flag smaa_quality", "flag fxaa_quality", "flag fxaa_off", "flag sharpen_pct").
static struct {
    int pending; uint64_t frame, canvas_ser, replaced_frame;
    id<MTLTexture> canvas, scratch, aa;
    id<MTLRenderPipelineState> ps[4]; MTLPixelFormat ps_fmt[4]; int ps_scale[4];
    id<MTL4ArgumentTable> args[3]; int slot;
    uint64_t off_n, sharp_n, declined, aa_n[2], aa_declined;
} g_bfin;

// - Colour filter (user 2026-12-10: a player's .cube for this game, "暮野鎏金"): a .cube 3D lookup table (cube_lut.h) on
//   the canvas at the sharpening's place and time, before it (the filter, then RCAS on its result), so the UI keeps its
//   colours. The file is color-filter.cube in the game's settings folder (next to controls.txt; TOTK_LUT=<path> for a
//   test), read once at the first switch-on; graphics-lut.txt holds the strength (0 off, 50 / 75 / 100 % mixed with the
//   game's colour; "flag lut_pct <0..100>"). The table is looked up with the colour as the screen shows it: on an _sRGB
//   canvas (whose reads are linear) the colour is sRGB-encoded first and decoded after; a float canvas (HDR) is not
//   filtered and logged once, as its values are not the screen's 0..1.
#include "cube_lut.h"
static _Atomic int g_lut_pct, g_lut_state;   // state: 0 not read, 2 reading, 1 read, -1 refused (the reason logged)
static cube_lut g_lut_data;                  // written once before g_lut_state turns 1, read only after
static struct {
    id<MTLTexture> tex; int tex_failed;
    id<MTLRenderPipelineState> ps[4]; MTLPixelFormat ps_fmt[4]; int ps_pct[4];
    id<MTL4ArgumentTable> args[3]; int slot;
    uint64_t n, declined;
} g_blut;
static void blut_read(void) {
    int z = 0; if (!atomic_compare_exchange_strong(&g_lut_state, &z, 2)) return;
    char path[4096] = "", err[256] = "";
    const char *env = getenv("TOTK_LUT"), *controls = getenv("TOTK_CONTROLS"), *slash = controls ? strrchr(controls, '/') : NULL;
    if (env && *env) snprintf(path, sizeof path, "%s", env);
    else if (slash) snprintf(path, sizeof path, "%.*s/color-filter.cube", (int)(slash - controls), controls);
    cube_lut l; int ok = *path && cube_load(path, &l, err, sizeof err);
    if (ok) { g_lut_data = l; MLOG("[lut] 调色滤镜：读入 %s（%d^3，范围 %g..%g）", path, l.size, l.dmin[0], l.dmax[0]); }
    else MLOG("【红】[lut] 调色滤镜：%s，不调色", *path ? err : "没有设置文件夹（TOTK_CONTROLS）");
    atomic_store(&g_lut_state, ok ? 1 : -1);
}
void dm_gfx_lut_set(int pct) {
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    if (pct) blut_read();
    atomic_store(&g_lut_pct, pct); MLOG("[lut] colour filter %d%%", pct);
}
int dm_gfx_lut(void) { return atomic_load(&g_lut_pct); }
/* The settings row: 1 when the filter file is there and read (reading it now if not yet), -1 when not. */
int dm_gfx_lut_file(void) { blut_read(); return atomic_load(&g_lut_state) == 1 ? 1 : -1; }
static int blut_pct(void) { int p = atomic_load_explicit(&g_lut_pct, memory_order_relaxed); return p && atomic_load(&g_lut_state) == 1 && !g_blut.tex_failed ? p : 0; }
/* How the canvas's colour is read: 1 linear (an _sRGB format: encoded before the lookup), 0 as the screen shows it,
   -1 not filtered (float / HDR or a format not listed). */
static int blut_format(MTLPixelFormat f) {
    switch (f) {
    case MTLPixelFormatRGBA8Unorm_sRGB: case MTLPixelFormatBGRA8Unorm_sRGB: return 1;
    case MTLPixelFormatRGBA8Unorm: case MTLPixelFormatBGRA8Unorm: case MTLPixelFormatRGB10A2Unorm: case MTLPixelFormatBGR10A2Unorm: return 0;
    default: return -1;
    }
}
/* The table as a 3D texture (half floats, x = red, y = green, z = blue: the file's order), made once on first use. */
static id<MTLTexture> blut_tex(void) {
    if (g_blut.tex || g_blut.tex_failed) return g_blut.tex;
    int n = g_lut_data.size; size_t cells = (size_t)n * n * n;
    __fp16 *h = malloc(cells * 4 * sizeof(__fp16));
    MTLTextureDescriptor *d = [MTLTextureDescriptor new]; d.textureType = MTLTextureType3D; d.pixelFormat = MTLPixelFormatRGBA16Float;
    d.width = d.height = d.depth = (NSUInteger)n; d.usage = MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = h ? [g_dev newTextureWithDescriptor:d] : nil;
    if (!t) { free(h); g_blut.tex_failed = 1; MLOG("【红】[lut] 调色滤镜：%d^3 的表建不出，不调色", n); return nil; }
    for (size_t i = 0; i < cells; i++) { for (int c = 0; c < 3; c++) h[i * 4 + c] = (__fp16)g_lut_data.rgb[i * 3 + c]; h[i * 4 + 3] = (__fp16)1.0f; }
    [t replaceRegion:MTLRegionMake3D(0, 0, 0, n, n, n) mipmapLevel:0 slice:0 withBytes:h bytesPerRow:(NSUInteger)n * 8 bytesPerImage:(NSUInteger)n * n * 8];
    free(h); res_add(t); g_blut.tex = t;
    return t;
}
/* The filter at pct % into format f (srgb: blut_format's 1); kept for the run. */
static id<MTLRenderPipelineState> blut_ps(MTLPixelFormat f, int srgb, int pct) {
    for (int i = 0; i < 4; i++) if (g_blut.ps[i] && g_blut.ps_fmt[i] == f && g_blut.ps_pct[i] == pct) return g_blut.ps[i];
    int slot = -1; for (int i = 0; i < 4 && slot < 0; i++) if (!g_blut.ps[i]) slot = i;
    if (slot < 0) { slot = 0; g_blut.ps[0] = nil; }   // a fifth strength in one run: the oldest makes room
    const float *lo = g_lut_data.dmin, *hi = g_lut_data.dmax;
    char src[2400];
    snprintf(src, sizeof src,
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "struct V { float4 p [[position]]; };\n"
        "vertex V blut_vs(uint id [[vertex_id]]) { float2 uv = float2((id << 1) & 2, id & 2); V o; o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
        "constant float K = %.4f; constant bool SRGB = %d;\n"
        "constant float3 DMIN = float3(%.9g, %.9g, %.9g), DMAX = float3(%.9g, %.9g, %.9g);\n"
        "static float3 enc(float3 c) { return select(1.055 * pow(c, 1.0 / 2.4) - 0.055, 12.92 * c, c <= 0.0031308); }\n"
        "static float3 dec(float3 c) { return select(pow((c + 0.055) / 1.055, 2.4), c / 12.92, c <= 0.04045); }\n"
        "fragment float4 blut_fs(V in [[stage_in]], texture2d<float, access::read> t [[texture(0)]], texture3d<float> lut [[texture(1)]]) {\n"
        "  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
        "  float4 c = t.read(uint2(in.p.xy)); float3 v = saturate(c.rgb); if (SRGB) v = enc(v);\n"
        "  float n = float(lut.get_width()); float3 u = saturate((v - DMIN) / (DMAX - DMIN));\n"
        "  float3 g = saturate(lut.sample(s, (u * (n - 1.0) + 0.5) / n).rgb); if (SRGB) g = dec(g);\n"
        "  return float4(mix(c.rgb, g, K), c.a);\n"
        "}\n", pct / 100.0, srgb, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    NSError *e = nil; id<MTLLibrary> lib = mtl_counted_library(g_dev, @(src), nil, &e);
    if (!lib) { RED_ONCE(127, "[lut] 调色滤镜通道编译失败：%s", e.localizedDescription.UTF8String); return nil; }
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"blut_vs"]; pd.fragmentFunction = [lib newFunctionWithName:@"blut_fs"];
    pd.colorAttachments[0].pixelFormat = f;
    id<MTLRenderPipelineState> ps = mtl_counted_render(g_dev, pd, &e);
    if (!ps) { RED_ONCE(128, "[lut] 调色滤镜管线建不出（格式 %lu）：%s", (unsigned long)f, e.localizedDescription.UTF8String); return nil; }
    g_blut.ps[slot] = ps; g_blut.ps_fmt[slot] = f; g_blut.ps_pct[slot] = pct;
    return ps;
}
/* in (the canvas) filtered into out (the scratch image, its whole area): 1 encoded. */
static int blut_pass(id<MTLTexture> in, id<MTLTexture> out, int pct) {
    int srgb = blut_format(in.pixelFormat);
    if (srgb < 0) { if (!g_blut.declined++) MLOG("【红】[lut] 调色滤镜：画布格式 %lu 不是屏幕的 0..1 颜色（HDR 或没列出的格式），不调色", (unsigned long)in.pixelFormat); return 0; }
    id<MTLTexture> lut = blut_tex(); if (!lut) return 0;
    id<MTLRenderPipelineState> ps = blut_ps(out.pixelFormat, srgb, pct); if (!ps) return 0;
    int s = g_blut.slot = (g_blut.slot + 1) % 3;
    if (!g_blut.args[s]) { MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new]; ad.maxTextureBindCount = 2; NSError *e = nil;
                           if (!(g_blut.args[s] = [g_dev newArgumentTableWithDescriptor:ad error:&e])) return 0; }
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = out; rp.colorAttachments[0].loadAction = MTLLoadActionDontCare; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTL4RenderCommandEncoder> re = [g_cb renderCommandEncoderWithDescriptor:rp];
    [re barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice];
    [g_blut.args[s] setTexture:in.gpuResourceID atIndex:0];
    [g_blut.args[s] setTexture:lut.gpuResourceID atIndex:1];
    [re setArgumentTable:g_blut.args[s] atStages:MTLRenderStageFragment];
    [re setViewport:(MTLViewport){0, 0, (double)out.width, (double)out.height, 0, 1}];
    [re setRenderPipelineState:ps];
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];
    if (!g_blut.n++ || g_blut.n % 3600 == 0)
        MLOG("[lut] 调色滤镜 %d%%：画布 %lux%lu 格式 %lu（%s）（%llu 帧）", pct, (unsigned long)in.width, (unsigned long)in.height, (unsigned long)in.pixelFormat,
             srgb ? "sRGB 格式，读出线性值，查表前编码" : "按屏幕颜色直接查表", (unsigned long long)g_blut.n);
    return 1;
}

/* The game's draw writes RGB and not alpha (mask 0x7, the first target's four bits): our pass writes RGB only, so only
   such a draw is replaced; one that also writes alpha (0xf) keeps the game's own. */
static inline int bfin_mask_rgb_only(uint32_t mask) { return (mask & 0xf) == 0x7; }
/* The FXAA-off pass into format f: texel for texel (scale 0) or bilinear (scale 1), RGB written only. */
static id<MTLRenderPipelineState> bfin_ps(MTLPixelFormat f, int scale) {
    for (int i = 0; i < 4; i++) if (g_bfin.ps[i] && g_bfin.ps_fmt[i] == f && g_bfin.ps_scale[i] == scale) return g_bfin.ps[i];
    int slot = -1; for (int i = 0; i < 4 && slot < 0; i++) if (!g_bfin.ps[i]) slot = i;
    if (slot < 0) return nil;
    static const char src[] =
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "struct V { float4 p [[position]]; float2 uv; };\n"
        "vertex V bfin_vs(uint id [[vertex_id]]) { float2 uv = float2((id << 1) & 2, id & 2); V o; o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = uv; return o; }\n"
        "fragment float4 bfin_copy(V in [[stage_in]], texture2d<float, access::read> t [[texture(0)]]) { return t.read(uint2(in.p.xy)); }\n"
        "fragment float4 bfin_scale(V in [[stage_in]], texture2d<float> t [[texture(0)]]) {\n"
        "  constexpr sampler s(filter::linear, address::clamp_to_edge); return t.sample(s, in.uv); }\n";
    NSError *e = nil; id<MTLLibrary> lib = mtl_counted_library(g_dev, @(src), nil, &e);
    if (!lib) { RED_ONCE(125, "BotW FXAA 关的通道编译失败：%s", e.localizedDescription.UTF8String); return nil; }
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"bfin_vs"]; pd.fragmentFunction = [lib newFunctionWithName:scale ? @"bfin_scale" : @"bfin_copy"];
    pd.colorAttachments[0].pixelFormat = f;
    pd.colorAttachments[0].writeMask = MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue;
    id<MTLRenderPipelineState> ps = mtl_counted_render(g_dev, pd, &e);
    if (!ps) { RED_ONCE(126, "BotW FXAA 关的管线建不出（格式 %lu）：%s", (unsigned long)f, e.localizedDescription.UTF8String); return nil; }
    g_bfin.ps[slot] = ps; g_bfin.ps_fmt[slot] = f; g_bfin.ps_scale[slot] = scale;
    return ps;
}
/* The game's FXAA replaced: src into the canvas (its whole area), RGB only; clear: the canvas's pending clear, done first. */
static int bfin_pass(id<MTLTexture> src, id<MTLTexture> dst, int clear, MTLClearColor cc) {
    int scale = src.width != dst.width || src.height != dst.height;
    id<MTLRenderPipelineState> ps = bfin_ps(dst.pixelFormat, scale); if (!ps) return 0;
    int s = g_bfin.slot = (g_bfin.slot + 1) % 3;
    if (!g_bfin.args[s]) { MTL4ArgumentTableDescriptor *ad = [MTL4ArgumentTableDescriptor new]; ad.maxTextureBindCount = 1; NSError *e = nil;
                           if (!(g_bfin.args[s] = [g_dev newArgumentTableWithDescriptor:ad error:&e])) return 0; }
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = dst; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].loadAction = clear ? MTLLoadActionClear : MTLLoadActionLoad; rp.colorAttachments[0].clearColor = cc;
    id<MTL4RenderCommandEncoder> re = [g_cb renderCommandEncoderWithDescriptor:rp];
    [re barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice];
    [g_bfin.args[s] setTexture:src.gpuResourceID atIndex:0];
    [re setArgumentTable:g_bfin.args[s] atStages:MTLRenderStageFragment];
    [re setViewport:(MTLViewport){0, 0, (double)dst.width, (double)dst.height, 0, 1}];
    [re setRenderPipelineState:ps];
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];
    return 1;
}
/* The picture's anti-aliased copy (SMAA, or FXAA Quality): a scratch image of the picture's size and format, kept for
   the run and made again when either changes; nil when it cannot be made or the method's prepare fails. */
static id<MTLTexture> bfin_aa_prepare(id<MTLTexture> src, int smaa, unsigned slot) {
    id<MTLTexture> t = g_bfin.aa;
    if (!t || t.width != src.width || t.height != src.height || t.pixelFormat != src.pixelFormat) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:src.pixelFormat width:src.width height:src.height mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
        if (!(t = [g_dev newTextureWithDescriptor:td])) return nil;
        res_add(t); if (g_bfin.aa) defer_obj_release(g_bfin.aa); g_bfin.aa = t;
    }
    return (smaa ? smaa_prepare(src, t, slot) : fxaa_quality_prepare(src, t, slot)) ? t : nil;
}
/* At the FXAA / upscale draw (mfxup_draw): notes the canvas for the sharpening and, with the draw not replaced by
   MetalFX (replaced 0) and a method other than the game's own FXAA (off, SMAA, FXAA Quality), draws our passes instead.
   Returns 1 when the draw is not to be encoded. */
static int botw_fin_upscale(__unsafe_unretained NvShader *fs, int replaced) {
    if (strncmp(fs->key, BOTW_MFXUP_KEY, 65)) return 0;
    uint64_t frame = atomic_load(&g_cur_frame);
    int off = atomic_load_explicit(&g_fin_fxaa_off, memory_order_relaxed), pct = atomic_load_explicit(&g_fin_sharpen, memory_order_relaxed);
    int smaa = atomic_load_explicit(&g_fin_smaa, memory_order_relaxed);   // SMAA wins over FXAA off, as dm_gfx_aa_method and 1.4.3's fin_draw
    int quality = !off && !smaa && atomic_load_explicit(&g_fin_fxaa_quality, memory_order_relaxed);
    int ours = off || smaa || quality;   // 0: the game's own FXAA
    if (replaced) g_bfin.replaced_frame = frame;
    g_bfin.pending = 0; g_bfin.canvas = nil;
    int post = pct || blut_pct();   // sharpening or the colour filter: done on the canvas before the UI (botw_fin_before)
    if (!post && (replaced || !ours)) return 0;
    const view_t *cv = &R.rt.cview[0]; int hv = R.rt.has_cview[0];
    id<MTLTexture> dst = R.rt.n == 1 && R.rt.color[0] ? attachment_texture(R.rt.color[0], cv, hv) : nil;
    if (!dst || dst.textureType != MTLTextureType2D) return 0;
    if (post) { g_bfin.pending = 1; g_bfin.frame = frame; g_bfin.canvas_ser = R.rt.color[0]->serial; g_bfin.canvas = dst; }
    if (replaced || !ours) return 0;
    int tid = (int)(S.tex[1][0] & 0xfffff);
    id<MTLTexture> src = tid > 0 ? (__bridge id<MTLTexture>)tex_fast_lk(tid) : nil;
    int ok = src && src.textureType == MTLTextureType2D && src != dst && !(S.color.blend_en & 1) && bfin_mask_rgb_only(S.chmask.mask) &&
             !(hv && ((cv->set_levels && cv->base_level) || (cv->set_layers && cv->min_layer))) &&
             !(S.has_vp && !(S.vp[0][0] == 0 && S.vp[0][1] == 0 && S.vp[0][2] == (float)dst.width && S.vp[0][3] == (float)dst.height)) &&
             scissor_full(R.rt.color[0], cv, hv);
    if (!ok) { if (!g_bfin.declined++) MLOG("[fxaa] BotW: the FXAA draw is not a plain full-canvas draw (source %lux%lu -> canvas %lux%lu, blend %#x, mask %#x): the game's own kept",
                                         (unsigned long)src.width, (unsigned long)src.height, (unsigned long)dst.width, (unsigned long)dst.height, (unsigned)S.color.blend_en, S.chmask.mask);
               return 0; }
    unsigned slot = (unsigned)(frame % 3);
    id<MTLTexture> aa = smaa || quality ? bfin_aa_prepare(src, smaa, slot) : nil;
    if ((smaa || quality) && !aa) {   // nothing encoded yet: the game's FXAA stands in
        if (!g_bfin.aa_declined++) MLOG("[aa] BotW: %s could not be prepared (picture %lux%lu, format %lu): the game's FXAA kept",
                                        smaa ? "SMAA" : "FXAA Quality", (unsigned long)src.width, (unsigned long)src.height, (unsigned long)src.pixelFormat);
        return 0;
    }
    rp_end(); blit_close(); rs_sync();
    pt_mark(g_cb, 'F', nil);
    int smoothed = aa && (smaa ? smaa_encode(g_cb, src, aa, slot) : fxaa_quality_encode(g_cb, src, aa, slot));
    if (!bfin_pass(smoothed ? aa : src, dst, R.clear_c[0], R.cc[0])) return 0;   // a failed encode: the picture as with FXAA off
    R.clear_c[0] = 0;   // done by the pass: still pending, it would wipe the picture when the UI opens the canvas's pass
    /* The canvas holds the scene now, as after the game's upscale draw or MetalFX's (BOTW_MFXUP_DOCK_KEY): frame
       interpolation copies it before the first UI draw. Without this the draw that marks it never ran, every frame
       missed its scene and 60+60 fell to 60 with SMAA, FXAA Quality or FXAA off (#2485). */
    botw_mfx_scene_ready();
    if (smoothed) {
        if (!g_bfin.aa_n[smaa]++) MLOG("[aa] BotW: %s on the picture %lux%lu (format %lu), drawn into the canvas %lux%lu %s", smaa ? "SMAA" : "FXAA Quality",
                                       (unsigned long)src.width, (unsigned long)src.height, (unsigned long)src.pixelFormat, (unsigned long)dst.width, (unsigned long)dst.height,
                                       src.width == dst.width && src.height == dst.height ? "texel for texel" : "bilinear");
    } else if (!g_bfin.off_n++) MLOG("[fxaa] BotW: FXAA off, the picture %lux%lu drawn into the canvas %lux%lu %s", (unsigned long)src.width, (unsigned long)src.height,
                              (unsigned long)dst.width, (unsigned long)dst.height, src.width == dst.width && src.height == dst.height ? "texel for texel" : "bilinear");
    return 1;
}
/* Before every draw (mfxup_draw): the first draw after the scene that writes or reads the canvas has the canvas sharpened
   first. The FXAA / upscale draw itself only notes the scene (botw_fin_upscale). */
static void botw_fin_before(__unsafe_unretained NvShader *fs) {
    if (!g_bfin.pending) return;
    if (g_bfin.frame != atomic_load(&g_cur_frame)) { g_bfin.pending = 0; g_bfin.canvas = nil; return; }   // no such draw came: nothing owed
    if (!strncmp(fs->key, BOTW_MFXUP_KEY, 65)) return;
    uint64_t h = fin_frag_tex(fs);
    int writes = R.rt.n > 0 && R.rt.color[0] && R.rt.color[0]->serial == g_bfin.canvas_ser, reads = h && h_ser(h) == g_bfin.canvas_ser;
    if (!writes && !reads) return;
    int pct = atomic_load_explicit(&g_fin_sharpen, memory_order_relaxed), lut = blut_pct();
    id<MTLTexture> c = g_bfin.canvas; g_bfin.pending = 0; g_bfin.canvas = nil;
    if ((!pct && !lut) || !c) return;
    if (!g_bfin.scratch || g_bfin.scratch.width != c.width || g_bfin.scratch.height != c.height || g_bfin.scratch.pixelFormat != c.pixelFormat) {
        if (g_bfin.scratch) defer_obj_release(g_bfin.scratch);
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:c.pixelFormat width:c.width height:c.height mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
        g_bfin.scratch = [g_dev newTextureWithDescriptor:td]; if (g_bfin.scratch) res_add(g_bfin.scratch);
    }
    if (!g_bfin.scratch) return;
    rp_end(); blit_close(); rs_sync();
    pt_mark(g_cb, 'F', nil);
    if (lut && blut_pass(c, g_bfin.scratch, lut)) {   // the filtered canvas in the scratch image: sharpened back into the canvas, or copied
        if (!pct || !fin_pass(g_bfin.scratch, c, pct)) {
            id<MTL4ComputeCommandEncoder> b = blit();
            enc_b_copy_texture(b, g_bfin.scratch, 0, 0, MTLOriginMake(0, 0, 0), MTLSizeMake(c.width, c.height, 1), c, 0, 0, MTLOriginMake(0, 0, 0));
            blit_close();
        }
        return;
    }
    if (!pct) return;   // the filter could not be drawn (logged): the canvas as the game made it
    if (!fin_pass(c, g_bfin.scratch, pct)) return;
    id<MTL4ComputeCommandEncoder> b = blit();
    enc_b_copy_texture(b, g_bfin.scratch, 0, 0, MTLOriginMake(0, 0, 0), MTLSizeMake(c.width, c.height, 1), c, 0, 0, MTLOriginMake(0, 0, 0));
    blit_close();
    if (!g_bfin.sharp_n++ || g_bfin.sharp_n % 3600 == 0)
        MLOG("[fxaa] BotW: sharpening %d%% on the canvas %lux%lu before the %s (%llu frames)", pct, (unsigned long)c.width, (unsigned long)c.height,
             writes ? "first UI draw" : "copy to the screen", (unsigned long long)g_bfin.sharp_n);
}
/* The settings panel: 1 while MetalFX replaces the FXAA / upscale draw (in the last two seconds of frames), so the
   anti-aliasing rows say they are not used. */
int dm_gfx_botw_fxaa_replaced(void) {
    uint64_t f = g_bfin.replaced_frame;
    return f && atomic_load(&g_cur_frame) - f < 120;
}
