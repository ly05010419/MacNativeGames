/* The system Spatial Audio output (audio_spatial.m, macOS): AVSampleBufferAudioRenderer fed from the mixer's ring. */
#pragma once

/* Fills dst with `frames` interleaved frames (zero-filled on an underrun); called on the feeder thread.
   When frames == 0 (dst is non-NULL), the renderer is spinning up or rebuilding after an automatic flush: the callback
   may smoothly trim stale transition backlog from its ring without consuming audio. */
typedef unsigned (*AudioSpatialRead)(void *ctx, float *dst, unsigned frames);
/* Called once on the feeder thread when the renderer gives up after repeated consecutive failures (never when closed by
   the caller); must not call audio_system_spatial_close synchronously from the feeder thread. */
typedef void (*AudioSpatialFailed)(void *ctx);
/* NULL when the renderer is unavailable or could not start. channels must be 6 (MPEG 5.1 A layout); block is the frames
   per CMSampleBuffer, lead_ms is an explicit lead in ms (60..500) or <= 0 for automatic dynamic lead computed from the
   active output device's hardware latency (audio_spatial_effective_lead_ms), gain a linear make-up gain (clipped). */
void *audio_system_spatial_open(int rate, int channels, unsigned block, int lead_ms, float gain,
                                AudioSpatialRead read, AudioSpatialFailed on_fail, void *ctx);
/* Signals the feeder thread that the active output device changed while staying on the system-spatial route, so it
   re-queries hardware latency and refreshes leadFrames (rebuilding cleanly when a larger lead is needed). */
void audio_system_spatial_device_changed(void *handle);
void audio_system_spatial_close(void *handle);   /* stops the feeder; read and on_fail are not called after it returns */
void audio_system_spatial_set_paused(void *handle, int paused);   /* pauses/resumes cleanly across iOS background/interruption */
int audio_system_spatial_available(void);
