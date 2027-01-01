// TOTK: MetalFX frame interpolation (not in D2R). See totk_mfx.m.
#pragma once
#import <Metal/Metal.h>
#include <TargetConditionals.h>

/* Frame interpolation modes (the settings panel; user 2026-10-25: 30+30, 40+40, 50+50, uncapped):
   MFX_30 / MFX_40 / MFX_50 / MFX_60  the game renders 30 / 40 / 50 / 60 frames a second, MetalFX makes the frame between ("30+30" ...),
            each shown half a game period before the game's own (by display ticks, or our own clock where the display's
            rate is not a multiple: 40 and 30 at 100 Hz);
   MFX_MAX  the game is not paced (uncapped) and every frame gets one in between; the screen still shows one picture per
            refresh, so above half the refresh rate some game frames are replaced by interpolated ones.
   TOTK_MFX=interp30 | interp40 | interp50 | interp60 | interpmax starts in that mode (interp: 50+50, half of a 100 Hz display, the
   old "half the refresh rate"); flag mfx_interp <0..5> sets it, -1 cycles. A change takes effect at the next game frame
   boundary (mfx_latch at the present), so a frame is never half on. */
#include "totk_mfx_mode.h"
const char *mfx_mode_name(int mode);
void mfx_set(int mode);
void mfx_set_mv_dyn(int on);   // flag mfx_mv_dyn (default on): pixels that are not still world get no camera motion  // mode < 0 cycles the requested mode
int mfx_latch(void);     // at the game's present, after this frame's interpolation: take the requested mode; 1 = it changed
// Per game frame, from the replay: the scene copy (the canvas copied before the first UI draw, in the canvas format;
// hdr: the canvas's FP16 HDR companion, and the output is RGBA16F), the UI layer (colour attachment 7 of the later
// canvas passes), the G-buffer depth and the camera block (84 floats of the 2368-byte block at vertex uniform 1).
id<MTLTexture> mfx_scene_target(id<MTLDevice> dev, NSUInteger w, NSUInteger h, MTLPixelFormat format, int hdr);
id<MTLTexture> mfx_ui_target(id<MTLDevice> dev, NSUInteger w, NSUInteger h);
void mfx_note_scene(void);
void mfx_note_depth(id<MTLTexture> depth);
void mfx_note_camera(const float *cam, int n);
#if (defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
/* Tears of the Kingdom NS2 and Breath of the Wild NS2 on the Mac (totk_moving.h): this frame's second camera, and the objects that moved on their own. */
void mfx_note_camera_alt(const float *cam);
void mfx_note_objects(const double *step, const int *cam, const double *lo, const double *hi, int n);
#endif
id<MTLResidencySet> mfx_residency(void);   // our textures; the queue adds it once
// At the game's present. prepare: checks this frame's inputs and returns the output slot of the interpolated frame
// between the previous and this frame, or -1 (first frame, missing input, scene cut; state already advanced). frame_s:
// the pacing period (two display refreshes; 0 in unpaced measurement runs). encode: motion vectors and the interpolation into cb (Metal 4, own command buffer, GPU order after this
// frame). abort: a prepared frame that cannot be encoded (no free command buffer); drops the history.
int mfx_frame_prepare(double frame_s);
// Keep the returned resources alive until this command buffer's GPU completion.
// Cached interpolators drop their public texture bindings after encoding.
NSArray *mfx_frame_encode(id<MTL4CommandBuffer> cb, int slot, id<MTL4CounterHeap> heap, NSUInteger stamp);   // heap: timestamps at stamp / stamp+1 around MetalFX (may be nil)
void mfx_note_gpu(double ms);   // GPU time of one interpolation, for the statistics line
void mfx_frame_abort(void);
#if (defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
void mfx_slot_release(int slot);         // called when slot's interpolation CB completes
void mfx_slot_present_pin(int slot);     // pin output slot while referenced by a queued or in-flight present ticket
void mfx_slot_present_unpin(int slot);   // unpin output slot once the present ticket is dropped or its CB completes
#endif
id<MTLTexture> mfx_output(int slot);   // RGBA8Unorm view of the sRGB output, like the swapchain textures; with HDR the RGBA16F output itself
void mfx_stats(char *out, size_t n);
void mfx_mv_log(void);
int mfx_dump_due(void);
void mfx_dump(long frame, id<MTLTexture> swap_prev, id<MTLTexture> swap_cur);   // TOTK_MFX_DUMP=<dir>: scenes, depth, motion and output of three frames while the camera turns (diagnostic)   // TOTK_MFX_MVLOG=<n>: motion texture median every n interpolated frames (diagnostic)
