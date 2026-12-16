/* Shared server-side audio renderer state (audio_renderer.c) and the mixer interface (audio_mixer.c). */
#pragma once
#include "audio_renderer.h"
#include "ipc.h"
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <pthread.h>

/* A voice reaching the end of an end-of-stream buffer: plays on into the next queued one in the same frame (Breath of
   the Wild, 2b6fb60), or stops for the rest of the frame (Tears of the Kingdom, as before 2b6fb60: playing on left 1.1.2
   silent after the title). audio_renderer.c advance_voice and the mixer's walk follow it alike. */
#ifdef GAME_BOTW
#define AUDIO_EOS_PLAYS_ON 1
#else
#define AUDIO_EOS_PLAYS_ON 0
#endif
#elif defined(GAME_TOMODACHI)
#include <pthread.h>
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_DREAD)

/* A voice reaching the end of an end-of-stream buffer plays on into the next queued one in the same frame, as the DSP
   does (Ryujinx; games/mkw/runtime/audio_mixer.h AUDIO_EOS_PLAYS_ON, Breath of the Wild 2b6fb60). Metroid Dread marks
   every buffer of its streamed music and movie audio end of stream (14,336 samples at 44.1 kHz) with three more queued:
   stopping for the rest of the frame left a gap of up to 5 ms every 325 ms, the tick in the movie and the music
   (2026-11-13). audio_renderer.c advance_voice and the mixer's walk follow it alike. */
#define AUDIO_EOS_PLAYS_ON 1
#endif
#endif
#endif
#include <pthread.h>
#endif

typedef struct {
    AudrenVoiceIn in;
    AudrenBiquadFloat float_biquads[2]; uint8_t use_float_biquads;
    AudrenWaveBuffer buffers[4]; uint8_t valid[4];
    uint8_t pending[4];            /* sent while the voice was not playing: valid once it plays (the DSP's IsSendToAudioProcessor) */
    uint8_t state;                 /* server play state (SV_*): the client's Start / Stop / Pause, plus Stopping until the next render frame */
    uint32_t flush, flush_from;    /* FlushWaveBuffers requested since the last render frame, from the client's current buffer */
    unsigned index; uint64_t offset; double fraction; int32_t loops_done;
    uint64_t played; uint32_t consumed, drops;
#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    uint64_t dry_at;               /* diagnostic: render frame + 1 when a playing stream ran out of samples, 0 while it has some */
#endif
#endif
#endif
    struct { int16_t history[2]; int32_t buffer; uint64_t at; } adpcm;   /* DSP-ADPCM decode cursor (buffer slot, next sample) and history */
    float biquad_state[2][6][2];   /* filter, channel, transposed direct-form II delays */
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
    /* Volume ramps and depop, as the DSP does them (audio_mixer.c, voice_ramp_mix): the volume the last frame ended at,
       whether the voice was playing in the last frame, and the last sample it added to each buffer of its mix. */
    float prev_volume; uint8_t ramp_ready, was_started, fade_in; float last[6][24];   /* fade_in: a new voice that starts over a kept tail ramps up from 0 */
#endif
#elif defined(GAME_TOMODACHI)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    /* Volume ramps and depop, as the DSP does them (audio_mixer.c, voice_ramp_mix): the volume the last frame ended at,
       whether the voice was playing in the last frame, and the last sample it added to each buffer of its mix. */
    float prev_volume; uint8_t ramp_ready, was_started, fade_in; float last[6][24];   /* fade_in: a new voice that starts over a kept tail ramps up from 0 */
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_DREAD)
#elif defined(GAME_EOW)
    /* Volume ramps and depop (audio_mixer.c), as the Switch's renderer: volume and mix volumes move linearly from the
       last frame's values across each frame, and a voice that stops or runs out leaves its last sample decaying into
       the mix it fed instead of a step to zero. */
    uint8_t ramp_valid; float prev_volume, prev_mix[6][24];
    float tail[6]; int32_t tail_mix; float tail_vol[6][24];
    float diag_last[6]; uint32_t diag_index; uint64_t diag_offset;   /* TOTK_AUDIO_STEP_TRACE */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    /* Volume ramps and depop, as the DSP does them (audio_mixer.c, voice_ramp_mix): the volume the last frame ended at,
       whether the voice was playing in the last frame, and the last sample it added to each buffer of its mix. */
    float prev_volume; uint8_t ramp_ready, was_started, fade_in; float last[6][24];   /* fade_in: a new voice that starts over a kept tail ramps up from 0 */
#endif
#endif
#endif
#endif
#endif
} ServerVoice;

enum { SV_STOPPED, SV_STARTED, SV_PAUSED, SV_STOPPING };
typedef struct AudioRenderer {
    AudrenParameter param;
    pthread_mutex_t lock; pthread_t thread; int running;
    uint32_t state, revision, time_limit, event; int logged;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
    float voice_drop; int voice_drop_set;   /* SetVoiceDropParameter (15.0.0+, Breath of the Wild 1.9.0): kept, never used */
#endif
#elif defined(GAME_TOMODACHI)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    float voice_drop; int voice_drop_set;   /* SetVoiceDropParameter (15.0.0+, Breath of the Wild 1.9.0): kept, never used */
#endif
#endif
#endif
    uint64_t behavior_flags, elapsed_frames;
#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    uint64_t gaps, gap_frames;   /* diagnostic: a started stream ran dry and got its next buffer later (an audible gap), frames it was dry */
#endif
#endif
#endif
    uint64_t stop_released, empty_played, flushed, logged_released;   /* wave buffers given back by Stop / without samples / by FlushWaveBuffers */
    ServerVoice *voices; AudrenPoolIn *pools; AudrenMixIn *mixes; AudrenSinkIn *sinks; AudrenEffectIn *effects; AudrenChannelIn *channels;
    void *mixer;
} AudioRenderer;

void audio_mixer_open(AudioRenderer *r);
#if defined(GAME_TOMODACHI)
#else
void audio_mixer_set_running(AudioRenderer *r, int running);
#endif
void audio_mixer_close(AudioRenderer *r);
void audio_mixer_update_routing(AudioRenderer *r, const uint8_t *splitters, uint32_t splitter_bytes, const uint8_t *mixes, uint32_t mix_bytes, int mix_count);
void audio_mixer_update_effects(AudioRenderer *r);
void audio_mixer_effect_result(AudioRenderer *r, int id, void *output, unsigned size);
#if defined(GAME_TOMODACHI)
#else
uint32_t audio_mixer_sink_written(AudioRenderer *r, int id);
#endif
void audio_mixer_render(AudioRenderer *r, double seconds);   /* called with r->lock held, after audio_voices_prepare, before voices advance */
void audio_voices_prepare(AudioRenderer *r);                 /* audio_renderer.c: each render frame's voice state changes (flush, stop, start) */
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
int audio_mixer_voice_release(AudioRenderer *r, ServerVoice *v);   /* queues the tail of a stopped or paused voice before audio_renderer.c resets it; 1 if it did */
#endif
#elif defined(GAME_TOMODACHI)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
int audio_mixer_voice_release(AudioRenderer *r, ServerVoice *v);   /* queues the tail of a stopped or paused voice before audio_renderer.c resets it; 1 if it did */
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_DREAD) || defined(GAME_EOW)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
int audio_mixer_voice_release(AudioRenderer *r, ServerVoice *v);   /* queues the tail of a stopped or paused voice before audio_renderer.c resets it; 1 if it did */
#endif
#endif
#endif
#endif
#endif
int audio_buffer_empty(const AudrenWaveBuffer *b);           /* no samples to decode: played as soon as it is reached */
void audio_device_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs);
