// TOTK: MetalFX frame interpolation (not in D2R). See totk_mfx.m.
#pragma once
#import <Metal/Metal.h>
#if defined(GAME_TOMODACHI)
#include "m3_compat.h"   // DM_NVN_M3：Metal 3 兼容层
#endif

#if defined(GAME_MVDK) || defined(GAME_TOMODACHI)
/* Frame interpolation modes (user, 2026-10-16 night: key 2 cycles off -> 30+30 -> 50+50 -> uncapped -> off):
   MFX_30   the game renders 30 frames a second, MetalFX makes the frame between ("30+30");
   MFX_HALF the game renders every second display refresh ("50+50" on a 100 Hz display, 30+30 at 60 Hz);
   MFX_MAX  the game is not paced (uncapped) and every frame gets one in between; the screen still shows one picture per
            refresh, so above half the refresh rate some game frames are replaced by interpolated ones.
   TOTK_MFX=interp30 | interp | interpmax starts in that mode; flag mfx_interp <0..3> sets it, -1 (key 2) cycles. A change
   takes effect at the next game frame boundary (mfx_latch at the present), so a frame is never half on. */
#elif defined(GAME_WONDER)
/* Frame interpolation modes (the settings panel; user 2026-10-25: 30+30, 40+40, 50+50, uncapped):
   MFX_30 / MFX_40 / MFX_50  the game renders 30 / 40 / 50 frames a second, MetalFX makes the frame between ("30+30" ...),
            each shown half a game period before the game's own (by display ticks, or our own clock where the display's
            rate is not a multiple: 40 and 30 at 100 Hz);
   MFX_MAX  the game is not paced (uncapped) and every frame gets one in between; the screen still shows one picture per
            refresh, so above half the refresh rate some game frames are replaced by interpolated ones.
   TOTK_MFX=interp30 | interp40 | interp50 | interpmax starts in that mode (interp: 50+50, half of a 100 Hz display, the
   old "half the refresh rate"); flag mfx_interp <0..4> sets it, -1 cycles. A change takes effect at the next game frame
   boundary (mfx_latch at the present), so a frame is never half on. */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Odyssey supports off / 60+60 only, at a nominal 120 Hz window-screen rate.
   Key 2 toggles the request; nonzero legacy modes map to the same 60+60 request.
   The request survives unsupported screen rates, while generation is suspended.
   mfx_latch applies the effective mode at a game-frame boundary. */
#else
#if defined(GAME_PLA)
/* Frame interpolation modes (user, 2026-10-16 night: key 2 cycles off -> 30+30 -> 50+50 -> uncapped -> off):
   MFX_30   the game renders 30 frames a second, MetalFX makes the frame between ("30+30");
   MFX_HALF the game renders every second display refresh ("50+50" on a 100 Hz display, 30+30 at 60 Hz);
   MFX_MAX  the game is not paced (uncapped) and every frame gets one in between; the screen still shows one picture per
            refresh, so above half the refresh rate some game frames are replaced by interpolated ones.
   TOTK_MFX=interp30 | interp | interpmax starts in that mode; flag mfx_interp <0..3> sets it, -1 (key 2) cycles. A change
   takes effect at the next game frame boundary (mfx_latch at the present), so a frame is never half on. */
#else
#if defined(GAME_ALC)
/* Frame interpolation modes (user, 2026-10-16 night: key 2 cycles off -> 30+30 -> 50+50 -> uncapped -> off):
   MFX_30   the game renders 30 frames a second, MetalFX makes the frame between ("30+30");
   MFX_HALF the game renders every second display refresh ("50+50" on a 100 Hz display, 30+30 at 60 Hz);
   MFX_MAX  the game is not paced (uncapped) and every frame gets one in between; the screen still shows one picture per
            refresh, so above half the refresh rate some game frames are replaced by interpolated ones.
   TOTK_MFX=interp30 | interp | interpmax starts in that mode; flag mfx_interp <0..3> sets it, -1 (key 2) cycles. A change
   takes effect at the next game frame boundary (mfx_latch at the present), so a frame is never half on. */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Odyssey supports off / 60+60 only, at a nominal 120 Hz window-screen rate.
   Key 2 toggles the request; nonzero legacy modes map to the same 60+60 request.
   The request survives unsupported screen rates, while generation is suspended.
   mfx_latch applies the effective mode at a game-frame boundary. */
#else
/* Frame interpolation modes (user, 2026-10-16 night: key 2 cycles off -> 30+30 -> 50+50 -> uncapped -> off):
   MFX_30   the game renders 30 frames a second, MetalFX makes the frame between ("30+30");
   MFX_HALF the game renders every second display refresh ("50+50" on a 100 Hz display, 30+30 at 60 Hz);
   MFX_MAX  the game is not paced (uncapped) and every frame gets one in between; the screen still shows one picture per
            refresh, so above half the refresh rate some game frames are replaced by interpolated ones.
   TOTK_MFX=interp30 | interp | interpmax starts in that mode; flag mfx_interp <0..3> sets it, -1 (key 2) cycles. A change
   takes effect at the next game frame boundary (mfx_latch at the present), so a frame is never half on. */
#endif
#endif
#endif
#endif
#endif
#include "totk_mfx_mode.h"
const char *mfx_mode_name(int mode);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
void mfx_set(int mode);
void mfx_set_mv_dyn(int on);   // flag mfx_mv_dyn (default on): pixels that are not still world get no camera motion  // mode < 0 cycles the requested mode
#elif defined(GAME_TOMODACHI)
void mfx_set(int mode);  // mode < 0 cycles the requested mode
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
void mfx_set(int mode);  // mode < 0 cycles the requested mode
#else
#if defined(GAME_PLA)
void mfx_set(int mode);  // mode < 0 cycles the requested mode
#else
#if defined(GAME_ALC)
void mfx_set(int mode);
int mfx_requested(void);   // the mode the player picked (the settings panel)  // mode < 0 cycles the requested mode
#else
void mfx_set(int mode);  // mode < 0 cycles the requested mode
#endif
#endif
#endif
#endif
int mfx_latch(void);     // at the game's present, after this frame's interpolation: take the requested mode; 1 = it changed
// Per game frame, from the replay: the scene copy (the canvas copied before the first UI draw, in the canvas format),
// the UI layer (colour attachment 7 of the later canvas passes), the G-buffer depth and the camera block (84 floats of
// the 2368-byte block at vertex uniform 1).
id<MTLTexture> mfx_scene_target(id<MTLDevice> dev, NSUInteger w, NSUInteger h, MTLPixelFormat format);
id<MTLTexture> mfx_ui_target(id<MTLDevice> dev, NSUInteger w, NSUInteger h);
void mfx_note_scene(void);
void mfx_note_depth(id<MTLTexture> depth);
void mfx_note_camera(const float *cam, int n);
#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#else
#if defined(GAME_PLA)
/* PLA: the depth buffer is reversed (1 at the near plane, 0 at the far plane, clip z in 0..1), so the motion-vector kernel
   must not map the depth texel from 0..1 to -1..1 and MetalFX has to be told the reversed range. TOTK keeps (2, -1, not
   reversed) unless this is called; called once by the PLA camera hook in nvn_mtl.m. */
void mfx_set_depth_convention(double zscale, double zoff, int reversed);
#endif
#endif
#endif
id<MTLResidencySet> mfx_residency(void);   // our textures; the queue adds it once
// At the game's present. prepare: checks this frame's inputs and returns the output slot of the interpolated frame
// between the previous and this frame, or -1 (first frame, missing input, scene cut; state already advanced). frame_s:
// the pacing period (two display refreshes; 0 in unpaced measurement runs). encode: motion vectors and the interpolation into cb (Metal 4, own command buffer, GPU order after this
// frame). abort: a prepared frame that cannot be encoded (no free command buffer); drops the history.
int mfx_frame_prepare(double frame_s);
// Keep the returned resources alive until this command buffer's GPU completion.
// Cached interpolators drop their public texture bindings after encoding.
#if defined(GAME_TOMODACHI)
#if DM_NVN_M3
/* Metal 3 build: frame interpolation is not implemented (the stub in totk_mfx.m), so there is no resource payload. */
void mfx_frame_encode(id<MTL4CommandBuffer> cb, int slot, id<MTL4CounterHeap> heap, NSUInteger stamp);
#else
NSArray *mfx_frame_encode(id<MTL4CommandBuffer> cb, int slot, id<MTL4CounterHeap> heap, NSUInteger stamp);   // heap: timestamps at stamp / stamp+1 around MetalFX (may be nil)
#endif
#else
NSArray *mfx_frame_encode(id<MTL4CommandBuffer> cb, int slot, id<MTL4CounterHeap> heap, NSUInteger stamp);   // heap: timestamps at stamp / stamp+1 around MetalFX (may be nil)
#endif
void mfx_note_gpu(double ms);   // GPU time of one interpolation, for the statistics line
void mfx_frame_abort(void);
id<MTLTexture> mfx_output(int slot);   // RGBA8Unorm view of the sRGB output, like the swapchain textures
void mfx_stats(char *out, size_t n);
void mfx_mv_log(void);
int mfx_dump_due(void);
void mfx_dump(long frame, id<MTLTexture> swap_prev, id<MTLTexture> swap_cur);   // TOTK_MFX_DUMP=<dir>: scenes, depth, motion and output of three frames while the camera turns (diagnostic)   // TOTK_MFX_MVLOG=<n>: motion texture median every n interpolated frames (diagnostic)
