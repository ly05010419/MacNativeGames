// TOTK: MetalFX temporal anti-aliasing (TOTK_TAA=1; not in D2R). See totk_taa.m.
#pragma once
#import <Metal/Metal.h>
#include <TargetConditionals.h>

/* Splatoon Raiders' single-sample forward scene has no temporal edge smoothing.
   Its fast resolve keeps foliage coverage stable, including dynamic-resolution changes. */
#ifdef GAME_SPLR
#define TAA_DEFAULT_ENABLED 1
#define TAA_DEFAULT_FAST 1
#endif

int taa_enabled(void);                         // on in the settings panel (what it shows)
int taa_effective(void);                       // a frame has been anti-aliased
int taa_active(void);                          // the replay's state, latched from it at frame end
int taa_ready(void);                           // this frame has the depth and camera to anti-alias (cheap check before taa_encode)
void taa_set(int on);                          // the settings panel (key 1, runtime/frontend.m)
/* Edge smoothing's resolve: 0 the MetalFX temporal scaler, 1 a classic TAA resolve in one compute pass (about a
   tenth of the GPU time on an M3 Pro). TOTK_TAA_FAST=1 starts with it, flag taa_fast switches it while playing, the
   settings file graphics-taa-mode.txt ("fast" / "metalfx") keeps it (runtime/settings_panel.h). */
int taa_fast_enabled(void);
void taa_set_fast(int on);
#ifdef GAME_SPLR
void taa_tile_set(int on);   // diagnostic A/B of the identical FP32 neighbourhood cache
void taa_mask_min_set(int on);
#if !TARGET_OS_IPHONE
void taa_fuse_set(int on);   // diagnostic A/B of the single-dispatch fast resolve
#endif
#endif
/* Per render pass (before its encoder opens): finds this frame's G-buffer pass (D32F depth of the colour size, three or
   more colour attachments) and returns 1 for the passes that draw into its depth, which get this frame's jitter. */
int taa_pass(MTL4RenderPassDescriptor *pd);
int taa_jittered(void);                        // the current pass draws with the jitter
/* Transparents in the reactive mask (TOTK_TAA_LAYER=0 turns it off, TOTK_TAA_LAYER_THRESHOLD tunes it; see
   taa_kernels.h taa_layer). Per render pass, after taa_pass: the passes into the scene alone (the texture the compose draw
   samples) after the G-buffer pass are counted; the first with a draw blending into it was learned in an earlier frame,
   and at its opening this returns the texture to copy the scene into (nil otherwise): the caller copies before the pass.
   Two heuristics, fitted to BotW 1.9.0's passes:
   - The copy point is the Nth scene pass, learned from the last frame. A pass after it that adds light to the whole
     scene (TotK's full-screen composite with the torch light) puts that light into the layer, where its flicker is
     masked. A transparent drawn before it stays in the lit copy and can still trail. After a change of pass order,
     one frame copies at the old N.
   - The mask starts where the layer's tone-mapped luma leaves last frame's 3x3 range by 0.02, picked in the scenes
     tested. Lower masks noise, and still transparents lose their anti-aliasing. Higher lets faint particles trail.
   The root fix needs neither: a reactive mask written per draw identity (each transparent draw writes its own coverage
   into the mask as it is drawn), or per-object motion vectors (each draw's own last-frame transform, which would also
   cover foliage swaying at the same depth, which neither the depth test nor the layer sees). Neither is done here. */
id<MTLTexture> taa_lit_pass(MTL4RenderPassDescriptor *pd);
int taa_lit_watching(void);                    // the open pass is a scene pass and no blended draw has been seen this frame
void taa_lit_blend(void);                      // a draw of the open pass blends into the scene (colour attachment 0)
void taa_jitter(double *x, double *y);         // this frame's jitter in pixels (viewport origin offset)
void taa_note_camera(const float *cam, int n); // the G-buffer pass camera block (see mfx_take_camera)
#if (defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
/* Tears of the Kingdom NS2 and Breath of the Wild NS2 on the Mac (totk_moving.h): this frame's second camera, and the objects that moved on their own. */
void taa_note_camera_alt(const float *cam);
void taa_note_objects(const double *step, const int *cam, const double *lo, const double *hi, int n);
#endif
/* At the game's compose draw (0ac9a549, tone mapping of the linear HDR scene): the anti-aliased scene of the same size,
   or nil (no depth or camera this frame, scaler not available). Encodes into cb outside any encoder. */
id<MTLTexture> taa_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> scene);
id<MTLResidencySet> taa_residency(void);       // our textures and buffers; the queue adds it once
void taa_frame_end(void);                      // at the game's present
void taa_stats(char *out, size_t n);
/* TOTK_TAA_DUMP=<dir> (diagnostic): "flag taa_dump <n>" arms the next n anti-aliased frames (1: three); at each present
   after taa_frame_end, taa_dump_due says whether the frame just ended is one, and taa_dump (the caller has waited for the
   GPU) writes its compose input, depth, motion, mask and output as raw files, as TOTK_MFX_DUMP does. */
void taa_dump_arm(int frames);
int taa_dump_due(void);
void taa_dump(long frame);
/* MetalFX temporal upscaling (TOTK_MFX_TEMPORAL=1 / flag mfx_temporal; experimental, off by default): the scene size to the
   canvas at the game's own upscale draw, with key 5's jitter, depth, camera motion and mask; while the game draws an
   upscale it can take, it is the frame's one temporal pass (key 5's is not run). */
int tup_enabled(void);
void tup_set(int on);
float tup_mip_bias(void);                      // TOTK_MFX_TEMPORAL_MIPBIAS for the material samplers (0: none)
/* At the upscale draw: 1 when this frame can be upscaled from color (cw x ch at its origin, the scene's pixel grid) into
   dst (the canvas); 0 keeps the caller's own path (a scaler still being built in the background, no depth or camera). */
int tup_ready(id<MTLTexture> color, NSUInteger cw, NSUInteger ch, id<MTLTexture> dst);
/* After tup_ready, outside any encoder: motion vectors, the scaler and the copy into dst (all of dst); mark is called
   before each ('T', 'X', 'Y': TOTK_PASS_GPU entries). 1 when dst holds the upscaled picture. */
int tup_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> color, NSUInteger cw, NSUInteger ch, id<MTLTexture> dst, void (^mark)(char kind));
void tup_stats(char *out, size_t n);
void tup_log_frames(long n);                   // flag tup_log: a line per upscaled frame (jitter, scale, reset, camera motion)
void tup_note_site(void);                      // the replay found an upscale draw tup could take this frame
int tup_active(void);                          // latched at frame end: this frame's temporal pass is the upscale
