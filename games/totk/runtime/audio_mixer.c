#include <TargetConditionals.h>
/* Audio renderer mixing stage and the IAudioDevice service.
   Per 5 ms frame (called by audio_renderer.c with the renderer lock held, before voices advance):
   voices are decoded (PCM8/16/32, float, Nintendo DSP-ADPCM) and resampled to the output rate with linear
   interpolation along exactly the sample path the voice clock consumes, scaled by voice volume and by the
   channel-resource or splitter-destination volumes into the buffers of their destination mix; submixes are
   folded into their destination in dependency order; the device sink's inputs (discrete 5.1 surround or
   downmixed to stereo) go to CoreAudio through a ring buffer. Splitter wire formats follow the public Ryujinx description (REV11: SNDH
   header, SNDI infos with 12 reserved bytes after the ids, SNDD destinations, 16-byte padded section).
   Two per-voice Q14 biquads run after resampling, before volume/routing. Delay, reverb, biquad, compressor, auxiliary/capture and limiter effects run on each completed mix in effect order.
   Effect algorithms/layouts follow Ryujinx.Audio (MIT; third_party/licenses/Ryujinx-Audio.txt). */
#if defined(MNG_AUDIO_SPATIAL) && MNG_AUDIO_SPATIAL && (TARGET_OS_IPHONE || (!defined(GAME_BOTW) && !defined(GAME_NS2)))
#define AUDIO_HAS_SPATIAL 1
#else
#define AUDIO_HAS_SPATIAL 0
#endif

#include "runtime.h"
#include "audio_mixer.h"
#include "audio_reverb.h"
#include "audio_effects.h"
#if AUDIO_HAS_SPATIAL
#include "audio_route.h"
#include "audio_spatial.h"
#if TARGET_OS_IPHONE
#include "audio_ios_route.h"
#endif
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
#include "audio_ramp.h"
#endif
#include <AudioToolbox/AudioToolbox.h>
#if AUDIO_HAS_SPATIAL
#if !TARGET_OS_IPHONE
#include <CoreAudio/CoreAudio.h>
#include <dispatch/dispatch.h>
#endif
#include <mach/mach.h>
#endif
#include <math.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAME 1024
#define RING_FRAMES 16384            /* audio frames, ~340 ms at 48 kHz */
#define MAX_SLICE 4096               /* the most frames one output callback asks for (AUSpatialMixer's input scratch) */
#define SPLITTER_UNUSED 0xffffffffu
enum {
    MIXER_TRANSITION_STEADY  = 0,    /* steady-state playback: full ring counts as overrun, excess backlog counts as trim */
    MIXER_TRANSITION_ACTIVE  = 1,    /* consumer spinning up / rebuilding: silent transition trim, wall-clock pacing */
    MIXER_TRANSITION_DROPPED = 2,    /* ACTIVE + output_push dropped on full ring: consumer must flush rd=wr before prefill */
};

typedef struct { float vol[24]; int32_t dest; uint8_t used; AudrenBiquadFloat biquads[2]; float state[2][2]; } SplitDest;
typedef struct { int32_t ndest; int32_t *ids; } SplitInfo;
typedef struct {
    Reverb3d *reverb; Reverb3dParam param; int pending;
    float *delay, detector[6], compression[6], peak[6], minimum[6]; int position[6], delay_max, channels;
    AudioEffectDsp *dsp; unsigned type; uint8_t wire[160];
    float biquad_z[6][2], numerator[3], denominator[2]; uint8_t biquad_channels;
} EffectState;
typedef struct Mixer {
    float *buf; int nbuf, frame;
    int *offset;                                   /* first mix buffer of each mix id */
    SplitInfo *split; int nsplit; SplitDest *dest; int ndest;
    AudioComponentInstance unit; int unit_ok, rate, channels;   /* channels: the mix and ring width (6 whenever spatial is on) */
    int out_ch; _Atomic int consumer; _Atomic unsigned push_inflight;
    _Atomic int transition;                        /* MIXER_TRANSITION_{STEADY,ACTIVE,DROPPED} */
    _Atomic float fold[3];
    float tap_scratch[MAX_SLICE * 2];
#if AUDIO_HAS_SPATIAL
    /* Spatial audio (audio_route.h): the route of the current output, the width it sends (out_ch; = channels when legacy),
       whether spatial routing owns this mixer (spatial_routing, fixed before any consumer starts), whether anything
       consumes the ring (an AudioUnit or the AVSampleBufferAudioRenderer feeder), the AUSpatialMixer of the speaker route,
       the system renderer of the headphone route, the game's downmix for the stereo fold. */
    int spatial_routing;
    AudioRoute route; uint32_t device; int spatial_blocked;
#if TARGET_OS_IPHONE
    int ios_paused;
#endif
    AudioComponentInstance spatial_unit; int spatial_ok; void *system_spatial;
    _Atomic int spatial_dead, tap_rebuilt;
    float slice_scratch[MAX_SLICE * 6];
    /* Device-paced mixing: the consumer wakes pace_sem only while the renderer thread is waiting (audio_mixer_pace). */
    int paced; _Atomic int pace_waiting; _Atomic uint32_t period; AudioPace pace;
    semaphore_t pace_sem; int pace_sem_ok;
#endif
    float ring[RING_FRAMES * 6]; _Atomic uint64_t wr, rd, underruns, overruns;
    _Atomic int playing; int ready; _Atomic uint64_t missing_frames, trims, trimmed_frames;
    _Atomic uint64_t flush_until; _Atomic unsigned stop_epoch; unsigned callback_epoch;
    _Atomic uint64_t callback_frames,callback_nonzero;
    EffectState *effect; int *effect_order; unsigned effect_reported;
    uint64_t *sink_address; uint32_t *sink_size, *sink_offset, *sink_old, *sink_written;
    unsigned reported;                             /* one-time reports */
    float voice_scratch[6][MAX_FRAME],filter_scratch[MAX_FRAME],output_scratch[MAX_FRAME * 6];
    double level_sum,level_peak;uint64_t level_count,level_frames;
    FILE *capture;float *capture_buf;uint64_t capture_frames,capture_limit,capture_skip;
    pthread_t capture_thread;pthread_mutex_t capture_lock;pthread_cond_t capture_cond;
    int capture_started,capture_done,capture_closing,capture_worker;
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    int ramp; float (*prev_mix)[24], *depop;   /* volume ramps and depop (voice_ramp_mix); TOTK_AUDIO_RAMP=0 turns them off */
#endif
} Mixer;

static _Atomic float device_volume = 1.0f;
static _Atomic int g_active_channels = 0;

#if AUDIO_HAS_SPATIAL
/* Spatial audio (audio_route.h): TOTK_SPATIAL_AUDIO, else the settings panel's audio-spatial.txt (written only when the
   row is changed, never here), else off by default (the output as before). TOTK_AUDIO_OFF (no device) keeps the output
   as before. Read once, before the first renderer opens: the channel count the game is told cannot change while it runs. */
#define AUDIO_SPATIAL_DEFAULT AUDIO_SPATIAL_OFF
static pthread_once_t g_spatial_mode_once = PTHREAD_ONCE_INIT;
static int g_spatial_mode = AUDIO_SPATIAL_OFF;
static void spatial_on_init_once(void) {
    const char *env = getenv("TOTK_SPATIAL_AUDIO");
    char word[32] = {0}, *w = word;
    if (runtime_setting_word("audio-spatial.txt", word, sizeof word)) {
        while (*w == ' ' || *w == '\t') w++;
        size_t n = strlen(w); while (n && (w[n - 1] == '\n' || w[n - 1] == '\r' || w[n - 1] == ' ' || w[n - 1] == '\t')) w[--n] = 0;
    }
    if (audio_spatial_parse(env) == AUDIO_SPATIAL_UNKNOWN) fprintf(stderr, "[totk-audio] 【红】TOTK_SPATIAL_AUDIO=%s is not auto or 0: ignored\n", env);
    if (audio_spatial_parse(w) == AUDIO_SPATIAL_UNKNOWN) fprintf(stderr, "[totk-audio] 【红】audio-spatial.txt says \"%s\", not auto or off: ignored\n", w);
    int mode = audio_spatial_mode(env, w, AUDIO_SPATIAL_DEFAULT);
    if (getenv("TOTK_AUDIO_OFF")) mode = AUDIO_SPATIAL_OFF;
    g_spatial_mode = mode;
    fprintf(stderr, "[audio] spatial audio %s (%s)\n", mode == AUDIO_SPATIAL_AUTO ? "auto" : "off",
            audio_spatial_parse(env) >= 0 ? "TOTK_SPATIAL_AUDIO" : audio_spatial_parse(w) >= 0 ? "audio-spatial.txt" :
            getenv("TOTK_AUDIO_OFF") ? "TOTK_AUDIO_OFF" : "default");
}
static int spatial_on(void) {
    pthread_once(&g_spatial_mode_once, spatial_on_init_once);
    return g_spatial_mode;
}
#endif

#if !TARGET_OS_IPHONE
/* Whether the output device's own channel layout has a centre and an LFE channel (after PR #1224): a channel count of 6
   or more alone also matches a recording interface or an 8-channel HDMI output wired to two speakers, where 5.1 would
   send the dialogue (centre) and the surrounds to channels nobody hears. A layout that cannot be read counts as stereo;
   TOTK_AUDIO_CHANNELS=6 forces 5.1. */
static int channel_layout_has_centre_and_lfe(const AudioChannelLayout *layout) {   /* the unit's or the device's */
    const AudioChannelLayout *use = layout; AudioChannelLayout *expanded = NULL;
    if (layout->mChannelLayoutTag == kAudioChannelLayoutTag_UseChannelBitmap)
        return (layout->mChannelBitmap & kAudioChannelBit_Center) && (layout->mChannelBitmap & kAudioChannelBit_LFEScreen);
    if (layout->mChannelLayoutTag != kAudioChannelLayoutTag_UseChannelDescriptions) {   /* a named layout: its channels */
        AudioChannelLayoutTag tag = layout->mChannelLayoutTag; UInt32 esize = 0;
        if (AudioFormatGetPropertyInfo(kAudioFormatProperty_ChannelLayoutForTag, sizeof tag, &tag, &esize) == noErr &&
            esize >= sizeof(AudioChannelLayout) && (expanded = malloc(esize)) &&
            AudioFormatGetProperty(kAudioFormatProperty_ChannelLayoutForTag, sizeof tag, &tag, &esize, expanded) == noErr) use = expanded;
        else { free(expanded); return 0; }
    }
    int centre = 0, lfe = 0;
    for (UInt32 i = 0; i < use->mNumberChannelDescriptions; i++) {
        centre |= use->mChannelDescriptions[i].mChannelLabel == kAudioChannelLabel_Center;
        lfe |= use->mChannelDescriptions[i].mChannelLabel == kAudioChannelLabel_LFEScreen;
    }
    free(expanded);
    return centre && lfe;
}
static int layout_has_centre_and_lfe(AudioComponentInstance unit) {
    UInt32 size = 0; Boolean writable = false;
    if (AudioUnitGetPropertyInfo(unit, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Output, 0, &size, &writable) != noErr ||
        size < sizeof(AudioChannelLayout)) return 0;
    AudioChannelLayout *layout = malloc(size);
    if (!layout || AudioUnitGetProperty(unit, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Output, 0, layout, &size) != noErr) {
        free(layout); return 0;
    }
    int found = channel_layout_has_centre_and_lfe(layout);
    free(layout);
    return found;
}
#endif

static int detect_output_channels(AudioComponentInstance unit) {
    const char *e = getenv("TOTK_AUDIO_CHANNELS");
    if (e && !strcmp(e, "6")) return 6;
    if (e && !strcmp(e, "2")) return 2;
#if !TARGET_OS_IPHONE
    if (unit) {
        AudioStreamBasicDescription hw_fmt = {0};
        UInt32 sz = sizeof(hw_fmt);
        if (AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &hw_fmt, &sz) == noErr &&
            hw_fmt.mChannelsPerFrame >= 6) {
            int surround = layout_has_centre_and_lfe(unit);
            fprintf(stderr, "[totk-audio] the output has %u channels, %s: %s\n", (unsigned)hw_fmt.mChannelsPerFrame,
                    surround ? "with a centre and an LFE channel" : "without a centre and an LFE channel in its layout",
                    surround ? "5.1" : "stereo (TOTK_AUDIO_CHANNELS=6 forces 5.1)");
            if (surround) return 6;
        }
    }
#else
    (void)unit;
#endif
    return 2;
}

static int detect_system_channels(void) {
    const char *e = getenv("TOTK_AUDIO_CHANNELS");
    if (e && !strcmp(e, "6")) return 6;
    if (e && !strcmp(e, "2")) return 2;
#if !TARGET_OS_IPHONE
    AudioComponentDescription d = {kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent c = AudioComponentFindNext(NULL, &d);
    if (c) {
        AudioComponentInstance probe_unit = NULL;
        if (AudioComponentInstanceNew(c, &probe_unit) == noErr && probe_unit) {
            int ch = detect_output_channels(probe_unit);
            AudioComponentInstanceDispose(probe_unit);
            return ch;
        }
    }
#endif
    return 2;
}

static int get_active_channel_count(void) {
    int cur = atomic_load(&g_active_channels);
    if (cur == 2 || cur == 6) return cur;
#if AUDIO_HAS_SPATIAL
    if (spatial_on()) {   /* the game renders 5.1 whatever the device; the output routes it (audio_route.h) */
        int n = audio_spatial_game_channels(getenv("TOTK_AUDIO_CHANNELS"));
        atomic_store(&g_active_channels, n);
        fprintf(stderr, "[totk-audio] Number of audio channel detected: %d (spatial audio: the game renders %s; fixed for this run)\n",
                n, n == 6 ? "5.1" : "stereo, TOTK_AUDIO_CHANNELS=2");
        return n;
    }
#endif
    int det = detect_system_channels();
    atomic_store(&g_active_channels, det);
    fprintf(stderr, "[totk-audio] Number of audio channel detected: %d\n", det);
    return det;
}

int audio_mixer_active_channels(void) {
    return get_active_channel_count();
}

int runtime_audio_spatial_enabled(void) {
#if AUDIO_HAS_SPATIAL
    return spatial_on() == AUDIO_SPATIAL_AUTO;
#else
    return 0;
#endif
}

static unsigned audio_revision(const AudioRenderer *r) { unsigned byte=r->revision>>24;return byte>='0'?byte-'0':0; }
static void report_once(Mixer *m, unsigned bit, const char *msg, int value) {
    if (m->reported & (1u << bit)) return;
    m->reported |= 1u << bit; fprintf(stderr, "[totk-audio] 【红】%s (%d)\n", msg, value);
}

/* Diagnostic recording is optional. The render thread only copies to pre-touched
   memory: filesystem writes and close/flush belong to this worker. */
static void *capture_write(void *ctx) {
    Mixer *m=ctx;
    pthread_setname_np("audio-capture");   /* flag thread_cpu reports it by this name */
    pthread_mutex_lock(&m->capture_lock);
    while(!m->capture_done && !m->capture_closing)pthread_cond_wait(&m->capture_cond,&m->capture_lock);
    uint64_t n=m->capture_frames;
    int ch = m->channels ? m->channels : 2;
    pthread_mutex_unlock(&m->capture_lock);
    int ok=fwrite(m->capture_buf,(size_t)ch*sizeof(float),(size_t)n,m->capture)==n;
    if(fclose(m->capture))ok=0;
    fprintf(stderr,"[totk-audio] diagnostic capture %s: %llu %s frames\n",ok?"complete":"write failed",(unsigned long long)n,ch==6?"5.1":"stereo");
    return NULL;
}
static void capture_copy(Mixer *m,const float *src,int frames) {
    if(!m->capture_worker || m->capture_done)return;
    int ch = m->channels ? m->channels : 2;
    if(!m->capture_started)for(int k=0;k<ch*frames;k++)if(src[k]!=0){m->capture_started=1;break;}
    if(!m->capture_started)return;
    uint64_t skip=m->capture_skip<(uint64_t)frames?m->capture_skip:(uint64_t)frames;m->capture_skip-=skip;
    uint64_t n=m->capture_limit-m->capture_frames;if(n>(uint64_t)frames-skip)n=(uint64_t)frames-skip;
    memcpy(m->capture_buf+(size_t)ch*m->capture_frames,src+(size_t)ch*skip,(size_t)n*(size_t)ch*sizeof(float));m->capture_frames+=n;
    if(m->capture_frames==m->capture_limit){
        pthread_mutex_lock(&m->capture_lock);m->capture_done=1;pthread_cond_signal(&m->capture_cond);pthread_mutex_unlock(&m->capture_lock);
    }
}

/* ---------- CoreAudio output ---------- */
/* How much audio the output waits for before it starts, and again after an underrun: TOTK_AUDIO_PREFILL_MS, rounded up
   to whole 5-ms render blocks (the renderer's period), default 20 ms = four blocks (the user, 2026-10-18 evening; it was
   40 ms that morning, and ten sessions at 0 / 20 / 40 ms had no underrun). The sound runs that much behind the picture.
   With the 512-frame (10.7 ms) device buffer, 20 ms leaves about 10 ms for a stall of the mixing thread (40 ms left about
   30 ms); 0 starts as soon as one device buffer is there.
   Returns -1 for a value that is not a number of milliseconds from 0 to 500. */
static int prefill_blocks_for(const char *e) {
    if (!e || !*e) return 4;
    char *end; double ms = strtod(e, &end);
    if (end == e || *end || !(ms >= 0) || ms > 500) return -1;
    return (int)ceil(ms / 5.0);
}
#ifdef AUDIO_MIXER_TEST_HOOKS
static int g_test_prefill_blocks = -1;
static void (*g_test_push_noconsumer_hook)(Mixer *m);
#endif
static int prefill_blocks(void) {   // read once before the device starts (audio_mixer_open); the callback only reads it
#ifdef AUDIO_MIXER_TEST_HOOKS
    if (g_test_prefill_blocks >= 0) return g_test_prefill_blocks;
#endif
    static int blocks = -2;
    if (blocks == -2) {
        const char *e = getenv("TOTK_AUDIO_PREFILL_MS"); int b = prefill_blocks_for(e);
        if (b < 0) { fprintf(stderr, "[totk-audio] 【红】TOTK_AUDIO_PREFILL_MS=%s is not 0..500 ms: using 20\n", e); b = 4; }
        fprintf(stderr, "[totk-audio] output starts after %d ms of queued audio (TOTK_AUDIO_PREFILL_MS%s)\n", b * 5, e && *e ? "" : ", default");
        blocks = b;
    }
    return blocks;
}
/* VR (zeldaVR): the headset's audio taps the mix here, on the CoreAudio thread (lock-free on its side); it may silence
   the Mac's output while the headset plays it. Set by third_party/d2r_gfx/gfx/nvn/totk_vr.m. */
typedef void (*RuntimeAudioTap)(float *out, unsigned frames, int rate);
_Atomic RuntimeAudioTap runtime_audio_tap;
/* Silent from the start until the shader warm-up is over (nvn_mtl.m warm_start releases it on every way out): the game
   runs before its first draw loads the shader map and during the warm-up that holds its first frame, and its producer,
   paced by the wall clock, fills the ring with the title's ambience, heard alone behind the start-up screen (iPhone,
   2026-10-29: water / wind in a loop under "shader cache ready" and "warming"). What it writes meanwhile is dropped. */
static _Atomic int g_audio_hold = 1;
void runtime_audio_hold(int on) { atomic_store_explicit(&g_audio_hold, on != 0, memory_order_seq_cst); }
static void pace_wake(Mixer *m) {
#if AUDIO_HAS_SPATIAL
    if (m->pace_sem_ok && atomic_exchange_explicit(&m->pace_waiting, 0, memory_order_seq_cst))
        semaphore_signal(m->pace_sem);
#else
    (void)m;
#endif
}
/* Serializes consumer startup/teardown against output_push()'s !consumer rd tracking: consumer_activate() publishes
   transition=ACTIVE before consumer=1 and drains any in-flight output_push() before resetting rd=wr and starting the
   new AudioUnit or spatial feeder thread, so an older output_push() that observed consumer==0 can never clobber rd
   afterwards, and any slow synchronous start_renderer() (>341 ms) never counts spurious ring overruns. */
static void consumer_activate(Mixer *m) {
    atomic_store_explicit(&m->transition, MIXER_TRANSITION_ACTIVE, memory_order_seq_cst);
    atomic_store_explicit(&m->consumer, 1, memory_order_seq_cst);
    while (atomic_load_explicit(&m->push_inflight, memory_order_seq_cst) != 0)
        sched_yield();
    m->ready = 0;
    atomic_store_explicit(&m->rd, atomic_load_explicit(&m->wr, memory_order_acquire), memory_order_seq_cst);
    pace_wake(m);
}
static void consumer_deactivate(Mixer *m) {
    m->ready = 0;
    atomic_store_explicit(&m->consumer, 0, memory_order_seq_cst);
    atomic_store_explicit(&m->transition, MIXER_TRANSITION_STEADY, memory_order_seq_cst);
}
/* Whole-block ring capacity: output_push() writes in m->frame chunks and rejects a push when wr + frame - rd >
   RING_FRAMES, so the ring can hold at most floor(RING_FRAMES / m->frame) * m->frame frames (16320 for 240f blocks).
   Clamping prefill and pace target to this cap ensures high TOTK_AUDIO_PREFILL_MS (up to 500 ms) still reaches ready. */
static inline uint64_t mixer_ring_cap(const Mixer *m) {
    return m->frame > 0 ? (RING_FRAMES / (uint64_t)m->frame) * (uint64_t)m->frame : RING_FRAMES;
}
/* Prefill upper bound for a consumer pulling `pull_frames`: leaves at least max(pull_frames + m->frame, 4 * m->frame)
   rounded up to whole m->frame blocks of headroom below mixer_ring_cap so multi-block callbacks (e.g. 512f pulling
   every 2-3 pushes of 240f) with high TOTK_AUDIO_PREFILL_MS (up to 500 ms) reach ready without overflowing the ring. */
static inline uint64_t mixer_prefill_cap(const Mixer *m, uint64_t pull_frames) {
    uint64_t ring_cap = mixer_ring_cap(m);
    uint64_t frame = m->frame > 0 ? (uint64_t)m->frame : 1u;
    uint64_t reserve = pull_frames + frame;
    if (reserve < frame * 4u) reserve = frame * 4u;
    reserve = ((reserve + frame - 1u) / frame) * frame;
    uint64_t cap = ring_cap > reserve ? ring_cap - reserve : ring_cap;
    if (cap < pull_frames) cap = pull_frames;
    if (cap > ring_cap) cap = ring_cap;
    return cap;
}
static void mixer_fold_coefs(Mixer *m, float coef[3]) {
    coef[0] = atomic_load_explicit(&m->fold[0], memory_order_relaxed);
    coef[1] = atomic_load_explicit(&m->fold[1], memory_order_relaxed);
    coef[2] = atomic_load_explicit(&m->fold[2], memory_order_relaxed);
    if (coef[0] == 0.0f && coef[1] == 0.0f && coef[2] == 0.0f) {
        coef[0] = 1.0f; coef[1] = 0.7071f; coef[2] = 0.7071f;
    }
}
static inline void fold_51_frame(const float *in, const float coef[3], float *l, float *r) {
#if AUDIO_HAS_SPATIAL
    audio_fold_51(in, coef, l, r);
#else
    float c = coef[1] * in[2];
    float a = coef[0] * in[0] + c + coef[2] * in[4], b = coef[0] * in[1] + c + coef[2] * in[5];
    *l = a > 1.0f ? 1.0f : a < -1.0f ? -1.0f : a;
    *r = b > 1.0f ? 1.0f : b < -1.0f ? -1.0f : b;
#endif
}
/* One read of the ring for whichever consumer the output has (the AudioUnit's callback, AUSpatialMixer's input, the
   AVSampleBufferAudioRenderer feeder): `frames` frames out_ch wide into out. The ring is m->channels wide: the same width
   is copied; 5.1 to stereo is folded with the game's downmix (audio_fold_51, the spatial stereo route). The start and
   re-start prefill, the backlog trim after a stall and the zero fill on an underrun are as before. Real-time safe
   (atomics only); it signals pace_sem only when the device-paced renderer thread is actively waiting. */
static void ring_read(Mixer *m, float *out, UInt32 frames, int out_ch) {
    int ch = m->channels ? m->channels : 2;
    atomic_fetch_add(&m->callback_frames,frames);
    unsigned epoch=atomic_load_explicit(&m->stop_epoch,memory_order_acquire);
    uint64_t rd = atomic_load(&m->rd), wr = atomic_load_explicit(&m->wr, memory_order_acquire), have = wr - rd;
    if(epoch!=m->callback_epoch){uint64_t until=atomic_load_explicit(&m->flush_until,memory_order_acquire);if(until>rd){rd=until<wr?until:wr;atomic_store_explicit(&m->rd,rd,memory_order_seq_cst);}have=wr-rd;m->callback_epoch=epoch;m->ready=0;}
    if(!atomic_load_explicit(&m->playing,memory_order_acquire)||atomic_load_explicit(&g_audio_hold,memory_order_acquire)){
        memset(out,0,(size_t)frames*(size_t)out_ch*sizeof(float));m->ready=0;atomic_store_explicit(&m->rd,wr,memory_order_seq_cst);
        int dropped = MIXER_TRANSITION_DROPPED;
        (void)atomic_compare_exchange_strong_explicit(&m->transition, &dropped, MIXER_TRANSITION_ACTIVE,
                                                      memory_order_seq_cst, memory_order_relaxed);
        pace_wake(m);
        return;
    }
    uint64_t prefill_cap = mixer_prefill_cap(m, frames);
#if AUDIO_HAS_SPATIAL
    uint64_t prefill = audio_prefill_frames((uint64_t)m->frame * (uint64_t)prefill_blocks(), frames, prefill_cap);
#else
    uint64_t prefill=(uint64_t)m->frame*(uint64_t)prefill_blocks();if(prefill<frames)prefill=frames;if(prefill>prefill_cap)prefill=prefill_cap;
#endif
    if(!m->ready){
        int tr = atomic_load_explicit(&m->transition, memory_order_acquire);
        /* If output_push silently dropped frames while the ring sat full during a slow transition (e.g. start_renderer
           blocking >341 ms), flush stale pre-drop frames and return to ACTIVE so playback waits cleanly for fresh prefill. */
        if (tr == MIXER_TRANSITION_DROPPED) {
            if (rd != wr) atomic_store_explicit(&m->rd, wr, memory_order_seq_cst);
            atomic_store_explicit(&m->transition, MIXER_TRANSITION_ACTIVE, memory_order_seq_cst);
            memset(out, 0, (size_t)frames * (size_t)out_ch * sizeof(float));
            pace_wake(m);
            return;
        }
        /* prefill_blocks() 5-ms blocks (default four, 20 ms) of scheduling headroom for the producer.
           A real underrun still counts and requires a fresh prefill. */
        if(have<prefill){memset(out,0,(size_t)frames*(size_t)out_ch*sizeof(float));return;}
        if (tr == MIXER_TRANSITION_ACTIVE) {
            if (!atomic_compare_exchange_strong_explicit(&m->transition, &tr, MIXER_TRANSITION_STEADY,
                                                         memory_order_acq_rel, memory_order_acquire)) {
                /* output_push flipped ACTIVE -> DROPPED concurrently on a full ring: flush stale frames and retry. */
                if (tr == MIXER_TRANSITION_DROPPED) {
                    if (rd != wr) atomic_store_explicit(&m->rd, wr, memory_order_seq_cst);
                    atomic_store_explicit(&m->transition, MIXER_TRANSITION_ACTIVE, memory_order_seq_cst);
                    memset(out, 0, (size_t)frames * (size_t)out_ch * sizeof(float));
                    pace_wake(m);
                    return;
                }
            } else if (have > prefill) {
                /* Smoothly drop stale transition backlog accumulated while a newly opened or rebuilt output was
                   spinning up, without recording it as a mid-playback stall trim. */
                rd = wr - prefill;
                have = prefill;
            }
        }
        m->ready=1;
    }
    /* After a device stall (Bluetooth, CoreAudio) the producer, paced by the wall clock, keeps the backlog it built up:
       drop all but the prefill once it passes prefill + 30 ms, so the delay does not stay (counted in the output level line).
       Device-paced, the backlog stays at the prefill plus one device period; the trim is then only for a stall the pacing
       did not absorb. */
    uint64_t headroom = (uint64_t)m->frame * 6u;
    if ((uint64_t)frames + (uint64_t)m->frame * 2u > headroom) headroom = (uint64_t)frames + (uint64_t)m->frame * 2u;
    uint64_t max_backlog = prefill + headroom;
    if (atomic_load_explicit(&m->consumer, memory_order_relaxed) && have > max_backlog) {
        atomic_fetch_add(&m->trims, 1); atomic_fetch_add(&m->trimmed_frames, have - prefill);
        rd = wr - prefill;
        have = prefill;
    }
    UInt32 n = frames < have ? frames : (UInt32)have;
    uint64_t nonzero=0;
    if (out_ch == ch) {
        for (UInt32 i = 0; i < n; i++) {
            uint64_t k = (rd + i) % RING_FRAMES;
            int frame_nz = 0;
            for (int c = 0; c < ch; c++) {
                float s = m->ring[ch * k + c];
                out[ch * i + c] = s;
                if (s != 0) frame_nz = 1;
            }
            if (frame_nz) nonzero++;
        }
    } else if (ch == 6 && out_ch == 2) {
        float coef[3]; mixer_fold_coefs(m, coef);
        for (UInt32 i = 0; i < n; i++) {
            const float *f = &m->ring[6 * ((rd + i) % RING_FRAMES)];
            fold_51_frame(f, coef, &out[2 * i], &out[2 * i + 1]);
            if (out[2 * i] != 0 || out[2 * i + 1] != 0) nonzero++;
        }
    } else {   /* any other pair of widths (not used by a route): the common channels, the rest silent */
        for (UInt32 i = 0; i < n; i++) {
            uint64_t k = (rd + i) % RING_FRAMES;
            for (int c = 0; c < out_ch; c++) out[out_ch * i + c] = c < ch ? m->ring[ch * k + c] : 0.0f;
        }
    }
    atomic_fetch_add(&m->callback_nonzero,nonzero);
    if (n < frames) { memset(out + (size_t)out_ch * n, 0, (size_t)(frames - n) * (size_t)out_ch * sizeof(float));atomic_fetch_add(&m->underruns,1);atomic_fetch_add(&m->missing_frames,frames-n);m->ready=0; }
    atomic_store_explicit(&m->rd, rd + n, memory_order_seq_cst);
    if (n > 0) pace_wake(m);
}
#if TARGET_OS_IPHONE
#define AUDIO_OUTPUT_SUBTYPE kAudioUnitSubType_RemoteIO
#else
#define AUDIO_OUTPUT_SUBTYPE kAudioUnitSubType_DefaultOutput
#endif
#if AUDIO_HAS_SPATIAL && !TARGET_OS_IPHONE
static dispatch_queue_t g_route_queue;
static void output_route_changed(void *unused);
#endif
/* 6-channel output (legacy 5.1 or a spatial 6-channel route) with a stereo VR tap (zeldaVR totk_vr.m): fold each 5.1
   frame to stereo for the tap, then apply retention or muting explicitly across all 6 active channels — if the tap left
   the stereo buffer untouched (headset disconnected or TOTK_VR_AUDIO_MAC=1), retain all 6 discrete channels intact
   (including LFE); if the tap zeroed the stereo buffer to mute the Mac, zero all 6 channels; if a custom tap rewrote
   the stereo samples, place them in FL/FR with C/LFE/RL/RR cleared. */
static void audio_tap_6ch(Mixer *m, float *buf6, UInt32 frames, RuntimeAudioTap tap) {
    float coef[3]; mixer_fold_coefs(m, coef);
    UInt32 done = 0;
    while (done < frames) {
        UInt32 chunk = frames - done;
        if (chunk > MAX_SLICE) chunk = MAX_SLICE;
        float *st = m->tap_scratch;
        for (UInt32 i = 0; i < chunk; i++)
            fold_51_frame(&buf6[6 * (done + i)], coef, &st[2 * i], &st[2 * i + 1]);
        uint32_t before0 = 0;
        if (chunk > 0) {
            memcpy(&before0, &st[0], sizeof before0);
            if (before0 == 0) {   /* -0.0f sentinel: compares/converts as 0.0f, overwritten to +0.0f by memset(st, 0, ...) */
                before0 = 0x80000000u;
                memcpy(&st[0], &before0, sizeof before0);
            }
        }
        tap(st, chunk, m->rate);
        if (chunk > 0) {
            uint32_t after0 = 0;
            memcpy(&after0, &st[0], sizeof after0);
            int all_pos_zero = (after0 == 0);
            for (UInt32 k = 1; all_pos_zero && k < chunk * 2; k++) {
                uint32_t b; memcpy(&b, &st[k], sizeof b);
                if (b != 0) all_pos_zero = 0;
            }
            if (all_pos_zero) {
                memset(&buf6[6 * done], 0, (size_t)chunk * 6 * sizeof(float));
            } else if (after0 != before0) {
                for (UInt32 i = 0; i < chunk; i++) {
                    float *f = &buf6[6 * (done + i)];
                    f[0] = st[2 * i]; f[1] = st[2 * i + 1];
                    f[2] = f[3] = f[4] = f[5] = 0.0f;
                }
            }
        }
        done += chunk;
    }
#if AUDIO_HAS_SPATIAL
    if (m->spatial_routing && !atomic_exchange_explicit(&m->tap_rebuilt, 1, memory_order_relaxed)) {
#if TARGET_OS_IPHONE
        audio_ios_route_dispatch(AUDIO_IOS_EVENT_ROUTE_CHANGED, "vr tap installed");
#else
        if (g_route_queue) dispatch_async_f(g_route_queue, NULL, output_route_changed);
#endif
    }
#endif
}
static OSStatus pull(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *io) {
    (void)flags; (void)ts; (void)bus;
    Mixer *m = ctx; float *out = io->mBuffers[0].mData;
    int out_ch = m->out_ch ? m->out_ch : m->channels ? m->channels : 2;
    ring_read(m, out, frames, out_ch);
    RuntimeAudioTap tap = atomic_load_explicit(&runtime_audio_tap, memory_order_acquire);
    if (tap) {
        if (out_ch == 2) tap(out, frames, m->rate);
        else if (out_ch == 6) audio_tap_6ch(m, out, frames, tap);
    }
    return noErr;
}
static void output_open_legacy(Mixer *m, int rate) {
    if (getenv("TOTK_AUDIO_OFF")) {
        const char *env = getenv("TOTK_AUDIO_CHANNELS");
        m->channels = (env && !strcmp(env, "6")) ? 6 : 2;
        fprintf(stderr, "[totk-audio] TOTK_AUDIO_OFF: mixing without a CoreAudio device (%d channels)\n", m->channels);
        return;
    }
    AudioComponentDescription d = {kAudioUnitType_Output, AUDIO_OUTPUT_SUBTYPE, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent c = AudioComponentFindNext(NULL, &d);
    if (!c || AudioComponentInstanceNew(c, &m->unit)) {
        m->channels = 2;
        fprintf(stderr, "[totk-audio] 【红】no default output device: mixing without sound\n");
        return;
    }

    int target_ch = detect_output_channels(m->unit);
    AURenderCallbackStruct cb = {pull, m};
    OSStatus err = -1;

    if (target_ch == 6) {
        AudioStreamBasicDescription f6 = {
            (Float64)rate, kAudioFormatLinearPCM,
            kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
            24, 1, 24, 6, 32, 0
        };
        m->channels = 6; m->out_ch = 6;
        consumer_activate(m);
        err = AudioUnitSetProperty(m->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f6, sizeof f6);
        if (!err) {
            AudioChannelLayout layout = {0};
            layout.mChannelLayoutTag = kAudioChannelLayoutTag_AudioUnit_5_1;
            (void)AudioUnitSetProperty(m->unit, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Input, 0, &layout, sizeof layout);
            err = AudioUnitSetProperty(m->unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
        }
        if (!err) err = AudioUnitInitialize(m->unit);
        if (!err) err = AudioOutputUnitStart(m->unit);

        if (err) {
            fprintf(stderr, "[totk-audio] 5.1 output setup failed (%d), falling back to stereo\n", (int)err);
            AudioOutputUnitStop(m->unit);
            AudioUnitUninitialize(m->unit);
            consumer_deactivate(m);
            target_ch = 2;
        }
    }

    if (target_ch == 2) {
        AudioStreamBasicDescription f2 = {
            (Float64)rate, kAudioFormatLinearPCM,
            kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
            8, 1, 8, 2, 32, 0
        };
        m->channels = 2; m->out_ch = 2;
        consumer_activate(m);
        err = AudioUnitSetProperty(m->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f2, sizeof f2);
        if (!err) err = AudioUnitSetProperty(m->unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
        if (!err) err = AudioUnitInitialize(m->unit);
        if (!err) err = AudioOutputUnitStart(m->unit);
    }

    if (err) {
        fprintf(stderr, "[totk-audio] 【红】CoreAudio output setup failed: mixing without sound\n");
        AudioComponentInstanceDispose(m->unit);
        m->unit = NULL;
        m->channels = 2; m->out_ch = 2;
        consumer_deactivate(m);
        return;
    }
    m->unit_ok = 1;
    atomic_store(&g_active_channels, m->channels);
    fprintf(stderr, "[totk-audio] CoreAudio output %d Hz %s (%d channels)\n", rate, m->channels == 6 ? "5.1 surround" : "stereo", m->channels);
}
static pthread_mutex_t g_out_mu = PTHREAD_MUTEX_INITIALIZER;
static Mixer *g_out[4];
/* ---------- Spatial audio routes (macOS & iOS/iPadOS; audio_route.h) ---------- */
#if AUDIO_HAS_SPATIAL
#ifdef AUDIO_MIXER_TEST_HOOKS
static int (*g_test_open_direct)(Mixer *m, int out_ch);
#endif
#if !TARGET_OS_IPHONE
static int hal_get(AudioObjectID o, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope, void *data, UInt32 size) {
    AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain}; UInt32 n = size;
    return AudioObjectGetPropertyData(o, &a, 0, NULL, &n, data) == noErr && n == size;
}
static void *hal_get_all(AudioObjectID o, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope, UInt32 *size) {
    AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain}; *size = 0;
    if (AudioObjectGetPropertyDataSize(o, &a, 0, NULL, size) != noErr || !*size) return NULL;
    void *d = malloc(*size);
    if (d && AudioObjectGetPropertyData(o, &a, 0, NULL, size, d) != noErr) { free(d); d = NULL; }
    return d;
}
/* The default output device and what the route decision needs (read-only HAL queries; no unit, no I/O). */
#ifdef AUDIO_MIXER_TEST_HOOKS
static int (*g_test_query_output)(AudioObjectID *id, char *name, size_t name_size, AudioDeviceInfo *out);
#endif
static AudioDeviceInfo query_default_output(AudioObjectID *id, char *name, size_t name_size) {
#ifdef AUDIO_MIXER_TEST_HOOKS
    if (g_test_query_output) { AudioDeviceInfo d = {0}; g_test_query_output(id, name, name_size, &d); return d; }
#endif
    AudioDeviceInfo info = {0}; *id = 0; snprintf(name, name_size, "?");
    if (!hal_get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, id, sizeof *id) || !*id) return info;
    info.present = 1;
    CFStringRef cf = NULL;
    if (hal_get(*id, kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, &cf, sizeof cf) && cf) {
        CFStringGetCString(cf, name, (CFIndex)name_size, kCFStringEncodingUTF8); CFRelease(cf);
    }
    UInt32 v = 0;
    if (hal_get(*id, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, &v, sizeof v)) info.transport = v;
    v = 0;
    if (hal_get(*id, kAudioDevicePropertyDataSource, kAudioObjectPropertyScopeOutput, &v, sizeof v)) info.data_source = v;
    UInt32 size = 0;
    AudioBufferList *config = hal_get_all(*id, kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeOutput, &size);
    if (config && size >= offsetof(AudioBufferList, mBuffers))
        for (UInt32 i = 0; i < config->mNumberBuffers && offsetof(AudioBufferList, mBuffers) + (i + 1) * sizeof(AudioBuffer) <= size; i++)
            info.channels += (int)config->mBuffers[i].mNumberChannels;
    free(config);
    AudioChannelLayout *layout = hal_get_all(*id, kAudioDevicePropertyPreferredChannelLayout, kAudioObjectPropertyScopeOutput, &size);
    if (layout && size >= sizeof(AudioChannelLayout) &&
        size >= offsetof(AudioChannelLayout, mChannelDescriptions) + layout->mNumberChannelDescriptions * sizeof(AudioChannelDescription))
        info.centre_lfe = channel_layout_has_centre_and_lfe(layout);
    free(layout);
    return info;
}
/* The device period: the renderer's frame (240 frames, 5 ms at 48 kHz) asked for, within the device's range; what the
   device took is what the pacing counts with (512, the usual default, if it cannot be read). */
static void set_buffer_frames(Mixer *m, AudioComponentInstance u) {
    AudioObjectID dev = 0; UInt32 sz = sizeof dev; AudioValueRange range = {0, 0};
    if (AudioUnitGetProperty(u, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &dev, &sz) == noErr && dev)
        (void)hal_get(dev, kAudioDevicePropertyBufferFrameSizeRange, kAudioObjectPropertyScopeGlobal, &range, sizeof range);
    UInt32 want = audio_buffer_frames((uint32_t)m->frame, range.mMinimum, range.mMaximum), got = 0;
    OSStatus err = AudioUnitSetProperty(u, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &want, sizeof want);
    sz = sizeof got;
    if (AudioUnitGetProperty(u, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &got, &sz) != noErr || !got) got = 512;
    if (err) fprintf(stderr, "[totk-audio] device buffer of %u frames not accepted (%d): %u\n", (unsigned)want, (int)err, (unsigned)got);
    atomic_store(&m->period, got);
}
#else
static uint32_t fnv1a_u32(const char *s) {
    if (!s || !*s) return 0;
    uint32_t h = 0x811c9dc5u;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint32_t)*p;
        h *= 0x01000193u;
    }
    return h ? h : 1u;
}
#endif
static void fourcc_text(uint32_t v, char out[5]) {
    for (int i = 0; i < 4; i++) { char c = (char)(v >> (24 - 8 * i)); out[i] = c >= 32 && c < 127 ? c : '.'; }
    out[4] = 0;
}
static AudioRoute route_for(Mixer *m, const AudioDeviceInfo *dev) {
    AudioRouteInputs in = {.spatial = AUDIO_SPATIAL_AUTO, .tap = atomic_load_explicit(&runtime_audio_tap, memory_order_acquire) != NULL,
                           .system_spatial_ok = !m->spatial_blocked && audio_system_spatial_available(),
                           .speaker_spatial_ok = 1};
    AudioRoute r = audio_route_decide(&in, dev);
    if (m->channels != 6 && r != AUDIO_ROUTE_NONE) r = AUDIO_ROUTE_STEREO;   /* TOTK_AUDIO_CHANNELS=2: a stereo mix */
    return r;
}
static int new_unit(AudioComponentInstance *u, OSType type, OSType subtype) {
    AudioComponentDescription d = {type, subtype, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent c = AudioComponentFindNext(NULL, &d);
    *u = NULL;
    return c && AudioComponentInstanceNew(c, u) == noErr && *u;
}
static void free_unit(AudioComponentInstance u, int initialized) {
    if (!u) return;
    if (initialized) { AudioOutputUnitStop(u); AudioUnitUninitialize(u); }
    AudioComponentInstanceDispose(u);
}
static int env_int(const char *name, int fallback, int lo, int hi) {
    const char *e = getenv(name); char *end;
    if (!e || !*e) return fallback;
    long v = strtol(e, &end, 10);
    if (*end || v < lo || v > hi) { fprintf(stderr, "[totk-audio] 【红】%s=%s is not %d..%d: using %d\n", name, e, lo, hi, fallback); return fallback; }
    return (int)v;
}
/* Explicit TOTK_SPATIAL_LEAD_MS in [60, 500], or 0 when unset/invalid so audio_spatial.m computes dynamic device lead. */
static int spatial_lead_env(void) {
    const char *e = getenv("TOTK_SPATIAL_LEAD_MS");
    if (!e || !*e) return 0;
    char *end = NULL;
    long v = strtol(e, &end, 10);
    if (end == e || *end || v < AUDIO_SPATIAL_LEAD_MIN_MS || v > AUDIO_SPATIAL_LEAD_MAX_MS) {
        fprintf(stderr, "[totk-audio] 【红】TOTK_SPATIAL_LEAD_MS=%s is not %d..%d: using auto\n",
                e, AUDIO_SPATIAL_LEAD_MIN_MS, AUDIO_SPATIAL_LEAD_MAX_MS);
        return 0;
    }
    return (int)v;
}
/* Stereo or 5.1 float, interleaved, straight to the default output (the stereo and surround routes). */
static int open_direct(Mixer *m, int out_ch) {
#ifdef AUDIO_MIXER_TEST_HOOKS
    if (g_test_open_direct) return g_test_open_direct(m, out_ch);
#endif
    AudioComponentInstance u;
    if (!new_unit(&u, kAudioUnitType_Output, AUDIO_OUTPUT_SUBTYPE)) return 0;
    AudioStreamBasicDescription f = {(Float64)m->rate, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
                                     (UInt32)(4 * out_ch), 1, (UInt32)(4 * out_ch), (UInt32)out_ch, 32, 0};
    AURenderCallbackStruct cb = {pull, m};
    OSStatus err = AudioUnitSetProperty(u, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f);
    if (!err && out_ch == 6) {
        AudioChannelLayout layout = {.mChannelLayoutTag = kAudioChannelLayoutTag_MPEG_5_1_A};   /* L R C LFE Ls Rs */
        (void)AudioUnitSetProperty(u, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Input, 0, &layout, sizeof layout);
    }
    if (!err) err = AudioUnitSetProperty(u, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
    if (!err) err = AudioUnitInitialize(u);
    if (err) { fprintf(stderr, "[totk-audio] %s output setup failed (%d)\n", out_ch == 6 ? "5.1" : "stereo", (int)err); free_unit(u, 0); return 0; }
#if !TARGET_OS_IPHONE
    set_buffer_frames(m, u);
#endif
    m->out_ch = out_ch; m->unit = u; m->unit_ok = 1;
    consumer_activate(m);
    if ((err = AudioOutputUnitStart(u))) {
        fprintf(stderr, "[totk-audio] %s output start failed (%d)\n", out_ch == 6 ? "5.1" : "stereo", (int)err);
        m->unit_ok = 0; m->unit = NULL; free_unit(u, 1);
        consumer_deactivate(m);
        return 0;
    }
    return 1;
}
/* AUSpatialMixer's input: the ring's 5.1 frames, de-interleaved into its six buffers. */
static OSStatus spatial_in_pull(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *io) {
    (void)flags; (void)ts; (void)bus;
    Mixer *m = ctx;
    if (frames > MAX_SLICE || io->mNumberBuffers != 6) {
        for (UInt32 b = 0; b < io->mNumberBuffers; b++) memset(io->mBuffers[b].mData, 0, io->mBuffers[b].mDataByteSize);
        return noErr;
    }
    ring_read(m, m->slice_scratch, frames, 6);
    RuntimeAudioTap tap = atomic_load_explicit(&runtime_audio_tap, memory_order_acquire);
    if (tap) audio_tap_6ch(m, m->slice_scratch, frames, tap);
    for (UInt32 c = 0; c < 6; c++) {
        float *dst = io->mBuffers[c].mData;
        for (UInt32 k = 0; k < frames; k++) dst[k] = m->slice_scratch[6 * k + c];
    }
    return noErr;
}
/* The output unit's input: AUSpatialMixer's stereo rendering of the 5.1 bed. */
static OSStatus spatial_out_render(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *io) {
    (void)bus;
    Mixer *m = ctx;
    if (AudioUnitRender(m->spatial_unit, flags, ts, 0, frames, io) != noErr)
        for (UInt32 b = 0; b < io->mNumberBuffers; b++) memset(io->mBuffers[b].mData, 0, io->mBuffers[b].mDataByteSize);
    return noErr;
}
/* The built-in speakers: AUSpatialMixer with one 5.1 input bus as an ambience bed (the layout gives the directions),
   rendered for the built-in speakers (Apple's speaker virtualization), then the default output in stereo. */
static int open_speaker_spatial(Mixer *m) {
    AudioComponentInstance sm, u;
    if (!new_unit(&sm, kAudioUnitType_Mixer, kAudioUnitSubType_SpatialMixer)) return 0;
    AudioStreamBasicDescription in = {(Float64)m->rate, kAudioFormatLinearPCM,
        kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved, 4, 1, 4, 6, 32, 0};
    AudioStreamBasicDescription out = in; out.mChannelsPerFrame = 2;
    AudioChannelLayout bed = {.mChannelLayoutTag = kAudioChannelLayoutTag_MPEG_5_1_A}, stereo = {.mChannelLayoutTag = kAudioChannelLayoutTag_Stereo};
    UInt32 one = 1, algorithm = kSpatializationAlgorithm_UseOutputType, mode = kSpatialMixerSourceMode_AmbienceBed,
           type = kSpatialMixerOutputType_BuiltInSpeakers, slice = MAX_SLICE;
    AURenderCallbackStruct cb = {spatial_in_pull, m};
    const char *step = "bus count";
    OSStatus err = AudioUnitSetProperty(sm, kAudioUnitProperty_ElementCount, kAudioUnitScope_Input, 0, &one, sizeof one);
    if (!err) { step = "input format"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &in, sizeof in); }
    if (!err) { step = "input layout"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Input, 0, &bed, sizeof bed); }
    if (!err) { step = "output format"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &out, sizeof out); }
    if (!err) (void)AudioUnitSetProperty(sm, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Output, 0, &stereo, sizeof stereo);
    if (!err) { step = "algorithm"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_SpatializationAlgorithm, kAudioUnitScope_Input, 0, &algorithm, sizeof algorithm); }
    if (!err) { step = "source mode"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_SpatialMixerSourceMode, kAudioUnitScope_Input, 0, &mode, sizeof mode); }
    if (!err) { step = "output type"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_SpatialMixerOutputType, kAudioUnitScope_Global, 0, &type, sizeof type); }
    if (!err) { step = "slice"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &slice, sizeof slice); }
    if (!err) { step = "input callback"; err = AudioUnitSetProperty(sm, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb); }
    if (!err) { step = "mixer initialize"; err = AudioUnitInitialize(sm); }
    if (err) { fprintf(stderr, "[totk-audio] AUSpatialMixer setup failed at %s (%d)\n", step, (int)err); AudioComponentInstanceDispose(sm); return 0; }
    int gain_db = env_int("TOTK_SPATIAL_GAIN_DB", 0, -12, 12);   /* the input bus gain in dB (0 by default; tune by ear) */
    if (gain_db) (void)AudioUnitSetParameter(sm, kSpatialMixerParam_Gain, kAudioUnitScope_Input, 0, (AudioUnitParameterValue)gain_db, 0);
    if (!new_unit(&u, kAudioUnitType_Output, AUDIO_OUTPUT_SUBTYPE)) { AudioUnitUninitialize(sm); AudioComponentInstanceDispose(sm); return 0; }
    AURenderCallbackStruct ocb = {spatial_out_render, m};
    step = "device format";
    err = AudioUnitSetProperty(u, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &out, sizeof out);
    if (!err) { step = "device callback"; err = AudioUnitSetProperty(u, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &ocb, sizeof ocb); }
    if (!err) { step = "device initialize"; err = AudioUnitInitialize(u); }
    if (err) {
        fprintf(stderr, "[totk-audio] AUSpatialMixer output setup failed at %s (%d)\n", step, (int)err);
        free_unit(u, 0); AudioUnitUninitialize(sm); AudioComponentInstanceDispose(sm); return 0;
    }
#if !TARGET_OS_IPHONE
    set_buffer_frames(m, u);
#endif
    m->spatial_unit = sm; m->spatial_ok = 1; m->out_ch = 6; m->unit = u; m->unit_ok = 1;
    consumer_activate(m);
    if ((err = AudioOutputUnitStart(u))) {
        fprintf(stderr, "[totk-audio] AUSpatialMixer output start failed (%d)\n", (int)err);
        m->unit_ok = 0; m->unit = NULL; free_unit(u, 1);
        m->spatial_ok = 0; m->spatial_unit = NULL; AudioUnitUninitialize(sm); AudioComponentInstanceDispose(sm);
        consumer_deactivate(m);
        return 0;
    }
    return 1;
}
/* Consumer-thread transition drain (called from the spatial feeder thread while spinning up, debouncing an automatic
   flush, or rebuilding): keeps at most prefill frames in the ring so output_push never overflows into overruns and
   playback resumes on fresh audio with no backlog trim burst, while m->transition keeps device pacing on wall-clock so
   the producer never fast-forwards. Strictly single-writer on m->rd (consumer thread owns m->rd while consumer == 1). */
static void ring_drain_transition(Mixer *m) {
    unsigned epoch = atomic_load_explicit(&m->stop_epoch, memory_order_acquire);
    uint64_t rd = atomic_load(&m->rd), wr = atomic_load_explicit(&m->wr, memory_order_acquire);
    if (epoch != m->callback_epoch) {
        uint64_t until = atomic_load_explicit(&m->flush_until, memory_order_acquire);
        if (until > rd) { rd = until < wr ? until : wr; atomic_store_explicit(&m->rd, rd, memory_order_seq_cst); }
        m->callback_epoch = epoch;
        m->ready = 0;
    }
    m->ready = 0;
    int tr = atomic_load_explicit(&m->transition, memory_order_acquire);
    if (tr == MIXER_TRANSITION_DROPPED || !atomic_load_explicit(&m->playing, memory_order_acquire) ||
        atomic_load_explicit(&g_audio_hold, memory_order_acquire)) {
        if (rd != wr) atomic_store_explicit(&m->rd, wr, memory_order_seq_cst);
        atomic_store_explicit(&m->transition, MIXER_TRANSITION_ACTIVE, memory_order_seq_cst);
        pace_wake(m);
        return;
    }
    int prev = atomic_exchange_explicit(&m->transition, MIXER_TRANSITION_ACTIVE, memory_order_seq_cst);
    if (prev == MIXER_TRANSITION_DROPPED) {
        if (rd != wr) atomic_store_explicit(&m->rd, wr, memory_order_seq_cst);
        pace_wake(m);
        return;
    }
    uint64_t prefill = audio_prefill_frames((uint64_t)m->frame * (uint64_t)prefill_blocks(), (uint64_t)m->frame,
                                            mixer_prefill_cap(m, (uint64_t)m->frame));
    if (wr - rd > prefill)
        atomic_store_explicit(&m->rd, wr - prefill, memory_order_seq_cst);
    pace_wake(m);
}
static unsigned system_spatial_read(void *ctx, float *dst, unsigned frames) {
    Mixer *m = ctx;
    if (frames == 0 || !dst) {
        ring_drain_transition(m);
        return 0;
    }
    ring_read(m, dst, frames, 6);
    RuntimeAudioTap tap = atomic_load_explicit(&runtime_audio_tap, memory_order_acquire);
    if (tap) audio_tap_6ch(m, dst, frames, tap);
    return frames;
}
static void system_spatial_failed(void *ctx) {
    Mixer *m = ctx;
    atomic_store_explicit(&m->spatial_dead, 1, memory_order_release);
#if TARGET_OS_IPHONE
    audio_ios_route_dispatch(AUDIO_IOS_EVENT_ROUTE_CHANGED, "spatial renderer failed");
#else
    if (g_route_queue) dispatch_async_f(g_route_queue, NULL, output_route_changed);
#endif
}
/* Headphones: the system renderer (audio_spatial.m). Its feeder takes one renderer frame per CMSampleBuffer. */
static int open_system_spatial(Mixer *m) {
    int lead = spatial_lead_env(), gain_db = env_int("TOTK_SPATIAL_GAIN_DB", 0, -12, 12);
    m->out_ch = 6;
    atomic_store_explicit(&m->spatial_dead, 0, memory_order_relaxed);
    atomic_store(&m->period, (uint32_t)m->frame);
    consumer_activate(m);
    m->system_spatial = audio_system_spatial_open(m->rate, 6, (unsigned)m->frame, lead, powf(10.0f, (float)gain_db / 20.0f),
                                                  system_spatial_read, system_spatial_failed, m);
    if (!m->system_spatial) {
        consumer_deactivate(m);
        return 0;
    }
    return 1;
}
/* Stops every live consumer (joins the spatial feeder thread, stops and uninitializes the AudioUnit) BEFORE clearing
   m->consumer, so output_push never sees !consumer while an active consumer is still advancing m->rd. */
static void output_close_route(Mixer *m) {
    if (m->system_spatial) { void *sp = m->system_spatial; m->system_spatial = NULL; audio_system_spatial_close(sp); }
    if (m->unit_ok) { AudioComponentInstance u = m->unit; m->unit_ok = 0; m->unit = NULL; free_unit(u, 1); }
    if (m->spatial_ok) { AudioComponentInstance sm = m->spatial_unit; m->spatial_ok = 0; m->spatial_unit = NULL; AudioUnitUninitialize(sm); AudioComponentInstanceDispose(sm); }
    atomic_store_explicit(&m->spatial_dead, 0, memory_order_relaxed);
    consumer_deactivate(m);
    pace_wake(m);
}
/* Decides and opens the route for the current default output; falls back to stereo, then to no sound. Called with
   g_out_mu held (audio_mixer_open, the default-device / iOS route listener). One [audio] line per decision. */
static void output_open_route(Mixer *m, const char *why) {
    char name[128] = "?";
#if TARGET_OS_IPHONE
    char uid[128] = "";
    uint32_t ios_period = 0;
    AudioDeviceInfo dev = audio_ios_query_output(m->rate, m->channels == 6, name, sizeof name, uid, sizeof uid, &ios_period);
    uint32_t id = dev.present ? fnv1a_u32(uid[0] ? uid : name) : 0;
    uint32_t dev_period = ios_period ? ios_period : 512u;
    atomic_store(&m->period, dev_period);
#else
    AudioObjectID id;
    AudioDeviceInfo dev = query_default_output(&id, name, sizeof name);
#endif
    m->spatial_routing = 1;   /* fixed before any consumer starts; immutable while callbacks or feeder run */
    atomic_store_explicit(&m->tap_rebuilt, atomic_load_explicit(&runtime_audio_tap, memory_order_acquire) != NULL, memory_order_relaxed);
    AudioRoute want = route_for(m, &dev), got = want;
    int ok = 0;
    switch (want) {
    case AUDIO_ROUTE_SYSTEM_SPATIAL: ok = open_system_spatial(m); break;
    case AUDIO_ROUTE_SPEAKER_SPATIAL: ok = open_speaker_spatial(m); break;
    case AUDIO_ROUTE_SURROUND: ok = open_direct(m, 6); break;
    case AUDIO_ROUTE_STEREO: ok = open_direct(m, 2); break;
    default: break;
    }
    if (!ok && want != AUDIO_ROUTE_STEREO && want != AUDIO_ROUTE_NONE) {
#if TARGET_OS_IPHONE
        atomic_store(&m->period, dev_period);
#endif
        got = AUDIO_ROUTE_STEREO;
        ok = open_direct(m, 2);
    }
    if (!ok) { got = AUDIO_ROUTE_NONE; m->out_ch = m->channels; consumer_deactivate(m); pace_wake(m); }
    m->route = got; m->device = id;
#if TARGET_OS_IPHONE
    {
        char label[192];
        const char *rlabel = got == AUDIO_ROUTE_SYSTEM_SPATIAL ? "5.1 Spatial" :
                             got == AUDIO_ROUTE_SPEAKER_SPATIAL ? "5.1 Speaker Spatial" :
                             got == AUDIO_ROUTE_SURROUND ? "5.1 Surround" :
                             got == AUDIO_ROUTE_STEREO ? "Stereo" : "No Output";
        if (got == AUDIO_ROUTE_NONE || !dev.present)
            snprintf(label, sizeof label, "%s", rlabel);
        else
            snprintf(label, sizeof label, "%s (%s)", rlabel, name);
        audio_ios_set_active_route_label(label);
    }
#endif
    char transport[5], source[5]; fourcc_text(dev.transport, transport); fourcc_text(dev.data_source, source);
    fprintf(stderr, "[audio] route %s%s%s for \"%s\" (%s; transport '%s', source '%s', %d ch%s): game %d ch, sent %d ch float %d Hz, "
            "device period %u frames, %s\n", audio_route_name(got), got != want ? " instead of " : "", got != want ? audio_route_name(want) : "",
            dev.present ? name : "no default output", why, transport, source, dev.channels, dev.centre_lfe ? " with C+LFE" : "",
            atomic_load(&g_active_channels), got == AUDIO_ROUTE_NONE ? 0 : m->out_ch, m->rate, (unsigned)atomic_load(&m->period),
            m->paced ? "mixing paced by the device" : "mixing paced by the wall clock");
}
#if TARGET_OS_IPHONE
static const char *ios_event_default_why(AudioIosEvent ev) {
    switch (ev) {
    case AUDIO_IOS_EVENT_ROUTE_CHANGED: return "iOS route changed";
    case AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED: return "iOS spatial capabilities changed";
    case AUDIO_IOS_EVENT_INTERRUPTION_BEGAN: return "iOS interruption began";
    case AUDIO_IOS_EVENT_INTERRUPTION_ENDED: return "iOS interruption ended";
    case AUDIO_IOS_EVENT_MEDIA_RESET: return "iOS media services reset";
    case AUDIO_IOS_EVENT_BACKGROUND: return "iOS entered background";
    case AUDIO_IOS_EVENT_FOREGROUND: return "iOS entered foreground";
    case AUDIO_IOS_EVENT_RETRY_ACTIVATE: return "iOS retry session activate";
    }
    return "iOS audio event";
}
/* Serialized solely on audio_ios_route.m's totk.audio.route queue: tracks independent background/interruption pause
   causes, foreground probe state, deferred route changes during pause, and generation-stamped bounded AVAudioSession
   activation retries. g_ios_pause_state and g_ios_init_deferred mirror pause/deferred-init state under g_out_mu so a
   mixer opened on the game thread while paused or awaiting initial activation never starts output prematurely. */
static int g_ios_bg_paused;
static int g_ios_interrupted;
static int g_ios_fg_probe_active;
static int g_ios_route_dirty;
static int g_ios_pending_resume;
static int g_ios_pending_media_reset;
static int g_ios_resume_retries;
static int g_ios_init_retry_armed;
static int g_ios_pause_state;
static int g_ios_init_deferred;
static const unsigned kIosResumeRetryMs[4] = {150u, 300u, 600u, 1000u};

static void ios_schedule_activation_retry(const char *reason) {
    if (g_ios_resume_retries < 4) {
        unsigned delay_ms = kIosResumeRetryMs[g_ios_resume_retries++];
        fprintf(stderr, "[audio] iOS audio session activation deferred (%s): retry %d/4 in %u ms\n",
                reason, g_ios_resume_retries, delay_ms);
        audio_ios_route_schedule_retry(delay_ms);
    } else {
        fprintf(stderr, "[audio] 【红】iOS audio session activation failed after retries (%s): waiting for next foreground/route event\n", reason);
    }
}

static void ios_pause_all_locked(void) {
    for (int i = 0; i < 4; i++) {
        Mixer *m = g_out[i];
        if (!m || !m->spatial_routing || m->ios_paused) continue;
        if (m->system_spatial) {
            audio_system_spatial_set_paused(m->system_spatial, 1);
            m->ios_paused = 1;
        } else if (m->unit_ok && m->unit) {
            AudioOutputUnitStop(m->unit);
            consumer_deactivate(m);
            atomic_store_explicit(&m->transition, MIXER_TRANSITION_ACTIVE, memory_order_seq_cst);
            m->ios_paused = 1;
        }
        pace_wake(m);
    }
}

static void ios_resume_all(int media_reset, int already_activated, const char *reason) {
    if (g_ios_bg_paused || g_ios_interrupted) {
        g_ios_pending_resume = 1;
        if (media_reset) g_ios_pending_media_reset = 1;
        return;
    }
    int do_reset = media_reset || g_ios_pending_media_reset;
    if (do_reset) audio_ios_session_configure(1);
    if (!already_activated && !audio_ios_session_activate(1, reason)) {
        g_ios_pending_resume = 1;
        if (do_reset) g_ios_pending_media_reset = 1;
        pthread_mutex_lock(&g_out_mu);
        g_ios_pause_state = 1;
        if (do_reset) ios_pause_all_locked();
        pthread_mutex_unlock(&g_out_mu);
        ios_schedule_activation_retry(reason);
        return;
    }
    audio_ios_route_cancel_retry();
    int dirty = g_ios_route_dirty;
    g_ios_pending_resume = 0;
    g_ios_pending_media_reset = 0;
    g_ios_resume_retries = 0;
    g_ios_init_retry_armed = 0;
    g_ios_route_dirty = 0;
    g_ios_fg_probe_active = 0;

    pthread_mutex_lock(&g_out_mu);
    g_ios_pause_state = 0;
    g_ios_init_deferred = 0;
    for (int i = 0; i < 4; i++) {
        Mixer *m = g_out[i];
        if (!m || !m->spatial_routing) continue;
        int dead = atomic_exchange_explicit(&m->spatial_dead, 0, memory_order_acquire);
        char name[128] = "?", uid[128] = "";
        uint32_t ios_period = 0;
        AudioDeviceInfo dev = audio_ios_query_output(m->rate, m->channels == 6, name, sizeof name, uid, sizeof uid, &ios_period);
        uint32_t id = dev.present ? fnv1a_u32(uid[0] ? uid : name) : 0;
        if (do_reset) {
            m->spatial_blocked = 0;
        } else {
            if (dead) m->spatial_blocked = 1;
            if (id != m->device) m->spatial_blocked = 0;
        }
        AudioRoute want = route_for(m, &dev);
        /* Already-running healthy route (e.g. DidBecomeActive after Control Center without background/interruption):
           leave the live consumer untouched so we never race m->ready / m->rd against an active RT callback. */
        if (!do_reset && !dirty && !dead && !m->ios_paused && id == m->device && want == m->route) {
            if (ios_period && m->route != AUDIO_ROUTE_SYSTEM_SPATIAL)
                atomic_store(&m->period, ios_period);
            continue;
        }
        if (!do_reset && !dirty && !dead && m->ios_paused && !m->system_spatial && m->unit_ok && m->unit &&
            id == m->device && want == m->route) {
            if (ios_period) atomic_store(&m->period, ios_period);
            consumer_activate(m);
            if (AudioOutputUnitStart(m->unit) == noErr) {
                m->ios_paused = 0;
                fprintf(stderr, "[audio] iOS RemoteIO output restarted (%s)\n", reason);
                continue;
            }
            consumer_deactivate(m);
        }
        m->ios_paused = 0;
        output_close_route(m);
        output_open_route(m, reason);
    }
    pthread_mutex_unlock(&g_out_mu);
}

static void ios_try_fg_probe(const char *reason) {
    /* iOS can omit InterruptionEnded (e.g., Siri or returning from another audio app): probe session activation on a
       genuine foreground transition with bounded backoff retries so a single transient failure cannot leave audio muted. */
    if (g_ios_pending_media_reset) audio_ios_session_configure(1);
    if (audio_ios_session_activate(1, "foreground probe during interruption")) {
        g_ios_interrupted = 0;
        g_ios_fg_probe_active = 0;
        ios_resume_all(0, 1, reason);
    } else {
        g_ios_pending_resume = 1;
        fprintf(stderr, "[audio] iOS foreground probe: interruption still active (%s)\n", reason);
        ios_schedule_activation_retry(reason);
    }
}

static void ios_route_event_cb(AudioIosEvent ev, const char *why, void *ctx) {
    (void)ctx;
    const char *reason = (why && *why) ? why : ios_event_default_why(ev);
    switch (ev) {
    case AUDIO_IOS_EVENT_BACKGROUND:
        g_ios_bg_paused = 1;
        g_ios_fg_probe_active = 0;
        g_ios_resume_retries = 0;
        audio_ios_route_cancel_retry();
        pthread_mutex_lock(&g_out_mu);
        g_ios_pause_state = 1;
        ios_pause_all_locked();
        pthread_mutex_unlock(&g_out_mu);
        return;
    case AUDIO_IOS_EVENT_INTERRUPTION_BEGAN:
        g_ios_interrupted = 1;
        g_ios_fg_probe_active = 0;
        g_ios_resume_retries = 0;
        audio_ios_route_cancel_retry();
        pthread_mutex_lock(&g_out_mu);
        g_ios_pause_state = 1;
        ios_pause_all_locked();
        pthread_mutex_unlock(&g_out_mu);
        return;
    case AUDIO_IOS_EVENT_FOREGROUND:
        g_ios_bg_paused = 0;
        g_ios_resume_retries = 0;
        audio_ios_route_cancel_retry();
        if (g_ios_interrupted) {
            g_ios_fg_probe_active = 1;
            ios_try_fg_probe(reason);
            return;
        }
        ios_resume_all(0, 0, reason);
        return;
    case AUDIO_IOS_EVENT_INTERRUPTION_ENDED:
        g_ios_interrupted = 0;
        g_ios_fg_probe_active = 0;
        g_ios_resume_retries = 0;
        audio_ios_route_cancel_retry();
        ios_resume_all(0, 0, reason);
        return;
    case AUDIO_IOS_EVENT_MEDIA_RESET:
        g_ios_pending_media_reset = 1;
        g_ios_resume_retries = 0;
        audio_ios_route_cancel_retry();
        if (g_ios_bg_paused || g_ios_interrupted) {
            g_ios_pending_resume = 1;
            pthread_mutex_lock(&g_out_mu);
            g_ios_pause_state = 1;
            ios_pause_all_locked();
            pthread_mutex_unlock(&g_out_mu);
            if (!g_ios_bg_paused && g_ios_interrupted && g_ios_fg_probe_active) {
                ios_try_fg_probe(reason);
                return;
            }
            fprintf(stderr, "[audio] iOS media reset deferred while paused/interrupted (%s)\n", reason);
            return;
        }
        ios_resume_all(1, 0, reason);
        return;
    case AUDIO_IOS_EVENT_RETRY_ACTIVATE: {
        int init_deferred = 0;
        pthread_mutex_lock(&g_out_mu);
        init_deferred = g_ios_init_deferred;
        pthread_mutex_unlock(&g_out_mu);
        if (init_deferred && !g_ios_init_retry_armed) {
            g_ios_init_retry_armed = 1;
            g_ios_pending_resume = 1;
            if (!g_ios_bg_paused && !g_ios_interrupted && g_ios_resume_retries == 0)
                ios_schedule_activation_retry(reason);
            return;
        }
        if (!g_ios_pending_resume || g_ios_bg_paused) return;
        if (g_ios_interrupted) {
            if (g_ios_fg_probe_active) ios_try_fg_probe(reason);
            return;
        }
        ios_resume_all(0, 0, reason);
        return;
    }
    case AUDIO_IOS_EVENT_ROUTE_CHANGED:
    case AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED: {
        if (g_ios_bg_paused) {
            g_ios_route_dirty = 1;
            fprintf(stderr, "[audio] iOS route update deferred while paused (%s)\n", reason);
            return;
        }
        if (g_ios_interrupted) {
            g_ios_route_dirty = 1;
            if (g_ios_fg_probe_active) {
                g_ios_resume_retries = 0;
                audio_ios_route_cancel_retry();
                ios_try_fg_probe(reason);
                return;
            }
            fprintf(stderr, "[audio] iOS route update deferred while interrupted (%s)\n", reason);
            return;
        }
        int init_deferred = 0;
        pthread_mutex_lock(&g_out_mu);
        init_deferred = g_ios_init_deferred;
        pthread_mutex_unlock(&g_out_mu);
        if (g_ios_pending_resume || init_deferred) {
            g_ios_route_dirty = 1;
            g_ios_resume_retries = 0;
            audio_ios_route_cancel_retry();
            ios_resume_all(0, 0, reason);
            return;
        }
        pthread_mutex_lock(&g_out_mu);
        for (int i = 0; i < 4; i++) {
            Mixer *m = g_out[i];
            if (!m || !m->spatial_routing) continue;
            int dead = atomic_exchange_explicit(&m->spatial_dead, 0, memory_order_acquire);
            char name[128] = "?", uid[128] = "";
            uint32_t ios_period = 0;
            AudioDeviceInfo dev = audio_ios_query_output(m->rate, m->channels == 6, name, sizeof name, uid, sizeof uid, &ios_period);
            uint32_t id = dev.present ? fnv1a_u32(uid[0] ? uid : name) : 0;
            if (dead) m->spatial_blocked = 1;
            if (id != m->device) m->spatial_blocked = 0;
            AudioRoute want = route_for(m, &dev);
            int caps_on_sys = (ev == AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED && m->route == AUDIO_ROUTE_SYSTEM_SPATIAL);
            if (!dead && !caps_on_sys && want == m->route && want == AUDIO_ROUTE_SYSTEM_SPATIAL && m->system_spatial) {
                m->device = id;
                if (dev.present) {
                    char label[192];
                    snprintf(label, sizeof label, "5.1 Spatial (%s)", name);
                    audio_ios_set_active_route_label(label);
                }
                audio_system_spatial_device_changed(m->system_spatial);
                fprintf(stderr, "[audio] route system-spatial kept for \"%s\" (%s; updating lead)\n",
                        dev.present ? name : "?", reason);
                continue;
            }
            if (!dead && !caps_on_sys && want == m->route && id == m->device) {
                if (ios_period && m->route != AUDIO_ROUTE_SYSTEM_SPATIAL)
                    atomic_store(&m->period, ios_period);
                continue;
            }
            m->ios_paused = 0;
            output_close_route(m);
            output_open_route(m, dead ? "spatial renderer failed" : reason);
        }
        pthread_mutex_unlock(&g_out_mu);
        return;
    }
    }
}
static pthread_once_t g_ios_route_once = PTHREAD_ONCE_INIT;
static void route_listener_install_ios_once(void) {
    audio_ios_session_configure(1);
    int activated = audio_ios_session_activate(1, "renderer opened");
    if (!activated) {
        pthread_mutex_lock(&g_out_mu);
        g_ios_init_deferred = 1;
        g_ios_pause_state = 1;
        pthread_mutex_unlock(&g_out_mu);
    }
    audio_ios_route_register(ios_route_event_cb, NULL);
    if (!activated) {
        audio_ios_route_dispatch(AUDIO_IOS_EVENT_RETRY_ACTIVATE, "initial activate failed");
    }
}
static void route_listener_install(void) {   /* once, for the process */
    pthread_once(&g_ios_route_once, route_listener_install_ios_once);
}
#else
/* The Mac's default output changed (AirPods connected, the Studio Display plugged in, chosen in the Sound menu), a VR tap
   was installed, or the system spatial feeder gave up after 20 consecutive failures: decide again and rebuild the outputs
   whose route or device changed. The system renderer follows the default device by itself only while healthy; a dead one
   is closed and downgraded to stereo (and a new output device gets a fresh try). Runs on its own serial queue. */
static void output_route_changed(void *unused) {
    (void)unused;
    pthread_mutex_lock(&g_out_mu);
    for (int i = 0; i < 4; i++) {
        Mixer *m = g_out[i];
        if (!m || !m->spatial_routing) continue;
        int dead = atomic_exchange_explicit(&m->spatial_dead, 0, memory_order_acquire);
        AudioObjectID id; char name[128];
        AudioDeviceInfo dev = query_default_output(&id, name, sizeof name);
        if (dead) m->spatial_blocked = 1;
        if (id != m->device) m->spatial_blocked = 0;
        AudioRoute want = route_for(m, &dev);
        if (!dead && want == m->route && id == m->device) continue;
        if (!dead && want == m->route && want == AUDIO_ROUTE_SYSTEM_SPATIAL && m->system_spatial) {
            m->device = id;
            audio_system_spatial_device_changed(m->system_spatial);
            fprintf(stderr, "[audio] route system-spatial kept for \"%s\" (default output changed; the renderer follows it)\n", name);
            continue;
        }
        output_close_route(m);
        output_open_route(m, dead ? "spatial renderer failed" : "default output changed");
    }
    pthread_mutex_unlock(&g_out_mu);
}
static OSStatus default_output_listener(AudioObjectID o, UInt32 n, const AudioObjectPropertyAddress *a, void *ctx) {
    (void)o; (void)n; (void)a; (void)ctx;
    if (g_route_queue) dispatch_async_f(g_route_queue, NULL, output_route_changed);
    return noErr;
}
static pthread_once_t g_mac_route_once = PTHREAD_ONCE_INIT;
static void route_listener_install_mac_once(void) {
    g_route_queue = dispatch_queue_create("org.macnativegames.totk.audio-route", DISPATCH_QUEUE_SERIAL);
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    OSStatus err = AudioObjectAddPropertyListener(kAudioObjectSystemObject, &a, default_output_listener, NULL);
    if (err) fprintf(stderr, "[totk-audio] 【红】default output listener not installed (%d): the route stays as opened\n", (int)err);
}
static void route_listener_install(void) {   /* once, for the process */
    pthread_once(&g_mac_route_once, route_listener_install_mac_once);
}
#endif
#endif
/* The output for a mixer: the spatial routes when spatial audio is on, else as before. */
static void output_open(Mixer *m, int rate) {
#if AUDIO_HAS_SPATIAL
    if (spatial_on()) {
        m->spatial_routing = 1; m->rate = rate;
#if TARGET_OS_IPHONE
        if (g_ios_pause_state || g_ios_init_deferred) {
            m->ios_paused = 1;
            m->route = AUDIO_ROUTE_NONE;
            m->out_ch = m->channels;
            consumer_deactivate(m);
            pace_wake(m);
            fprintf(stderr, "[audio] iOS output start deferred (%s)\n",
                    g_ios_init_deferred ? "session activate pending" : "paused");
            return;
        }
#else
        route_listener_install();
#endif
        output_open_route(m, "renderer opened");
        return;
    }
    m->spatial_routing = 0;
    m->route = AUDIO_ROUTE_LEGACY;
#endif
    output_open_legacy(m, rate);
}
static void output_close(Mixer *m) {
#if AUDIO_HAS_SPATIAL
    if (m->spatial_routing) { output_close_route(m); return; }
#endif
    if (m->unit_ok) { AudioComponentInstance u = m->unit; m->unit_ok = 0; m->unit = NULL; AudioOutputUnitStop(u); AudioUnitUninitialize(u); AudioComponentInstanceDispose(u); }
    consumer_deactivate(m);
    pace_wake(m);
}
/* iOS (from nxnative b301431): the system stops the RemoteIO unit when another app takes the audio session (a call,
   Siri, an alarm) and invalidates it when media services are reset. Nothing started it again, so the game stayed
   silent for the rest of the session. The app's session observers (ios/Sources/main.m) call this: start the open
   outputs again, or (recreate, and whenever a start fails) build them anew. Spatial-routed mixers on iOS delegate
   through audio_ios_route_dispatch() onto the serialized audio route queue without holding g_out_mu. */
void runtime_audio_output_restart(int recreate) {
#if AUDIO_HAS_SPATIAL && TARGET_OS_IPHONE
    int dispatch_spatial = 0;
#endif
    pthread_mutex_lock(&g_out_mu);
    for (int i = 0; i < 4; i++) {
        Mixer *m = g_out[i]; if (!m) continue;
#if AUDIO_HAS_SPATIAL && TARGET_OS_IPHONE
        if (m->spatial_routing) {
            dispatch_spatial = 1;
            continue;
        }
#endif
        if (m->unit_ok && !recreate && !AudioOutputUnitStart(m->unit)) { fprintf(stderr, "[totk-audio] output started again\n"); continue; }
        output_close(m);
        m->ready = 0; output_open(m, m->rate);
        fprintf(stderr, "[totk-audio] output rebuilt (%s): %s\n", recreate ? "media services reset" : "start failed", m->unit_ok ? "playing" : "no sound");
    }
    pthread_mutex_unlock(&g_out_mu);
#if AUDIO_HAS_SPATIAL && TARGET_OS_IPHONE
    if (dispatch_spatial) {
        audio_ios_route_dispatch(recreate ? AUDIO_IOS_EVENT_MEDIA_RESET : AUDIO_IOS_EVENT_INTERRUPTION_ENDED,
                                 recreate ? "media services reset" : "interruption ended");
    }
#endif
}
static void output_push(Mixer *m, const float *src, int frames) {
    int ch = m->channels ? m->channels : 2;
    atomic_fetch_add_explicit(&m->push_inflight, 1u, memory_order_seq_cst);
    int consumer = atomic_load_explicit(&m->consumer, memory_order_seq_cst);
    uint64_t wr = atomic_load(&m->wr), rd = atomic_load_explicit(&m->rd, memory_order_acquire);
    if (consumer && wr + (uint64_t)frames - rd > RING_FRAMES) {
        int tr = atomic_load_explicit(&m->transition, memory_order_acquire);
        while (tr == MIXER_TRANSITION_ACTIVE) {
            if (atomic_compare_exchange_weak_explicit(&m->transition, &tr, MIXER_TRANSITION_DROPPED,
                                                      memory_order_acq_rel, memory_order_acquire)) {
                tr = MIXER_TRANSITION_DROPPED;
                break;
            }
        }
        if (tr == MIXER_TRANSITION_STEADY) {
            /* Consumer may have just exited transition and advanced m->rd to free space; re-check before dropping. */
            rd = atomic_load_explicit(&m->rd, memory_order_acquire);
            if (wr + (uint64_t)frames - rd <= RING_FRAMES) goto write_ring;
            atomic_fetch_add(&m->overruns, 1);
        }
        atomic_fetch_sub_explicit(&m->push_inflight, 1u, memory_order_seq_cst);
        return;   /* device stalled (or transitioning): drop this frame */
    }
write_ring:
    for (int i = 0; i < frames; i++) {
        uint64_t k = (wr + (uint64_t)i) % RING_FRAMES;
        for (int c = 0; c < ch; c++) m->ring[ch * k + c] = src[ch * i + c];
    }
    atomic_store_explicit(&m->wr, wr + (uint64_t)frames, memory_order_release);
    if (!consumer) {
#ifdef AUDIO_MIXER_TEST_HOOKS
        if (g_test_push_noconsumer_hook) g_test_push_noconsumer_hook(m);
#endif
        if (!atomic_load_explicit(&m->consumer, memory_order_seq_cst))
            atomic_store_explicit(&m->rd, wr + (uint64_t)frames, memory_order_seq_cst);   /* no device: the ring only keeps the latest frames */
    }
    atomic_fetch_sub_explicit(&m->push_inflight, 1u, memory_order_seq_cst);
}

void audio_mixer_open(AudioRenderer *r) {
    Mixer *m = calloc(1, sizeof *m);
    if (!m) runtime_fail("audio mixer allocation");
    m->channels = get_active_channel_count();
    m->frame = r->param.sample_count; m->nbuf = r->param.mix_buffer_count;
    if (m->frame <= 0 || m->frame > MAX_FRAME || m->nbuf <= 0 || m->nbuf > 512) runtime_fail("audio mixer frame / buffer count");
    m->buf = calloc((size_t)m->nbuf * (size_t)m->frame, sizeof(float));
    m->offset = calloc((size_t)r->param.submix_count + 1, sizeof(int));
    m->nsplit = r->param.splitter_count; m->ndest = r->param.splitter_destination_count;
    m->split = calloc((size_t)(m->nsplit ? m->nsplit : 1), sizeof *m->split); m->dest = calloc((size_t)(m->ndest ? m->ndest : 1), sizeof *m->dest);
    if (!m->buf || !m->offset || !m->split || !m->dest) runtime_fail("audio mixer tables");
    m->effect = calloc((size_t)(r->param.effect_count ? r->param.effect_count : 1), sizeof *m->effect);
    m->effect_order = calloc((size_t)(r->param.effect_count ? r->param.effect_count : 1), sizeof *m->effect_order);
    if (!m->effect || !m->effect_order) runtime_fail("audio effect tables");
    size_t sinks=(size_t)r->param.sink_count;
    m->sink_address=calloc(sinks,sizeof(uint64_t));m->sink_size=calloc(sinks,sizeof(uint32_t));
    m->sink_offset=calloc(sinks,sizeof(uint32_t));m->sink_old=calloc(sinks,sizeof(uint32_t));m->sink_written=calloc(sinks,sizeof(uint32_t));
    if(!m->sink_address || !m->sink_size || !m->sink_offset || !m->sink_old || !m->sink_written)runtime_fail("audio sink state allocation");
    r->mixer = m;
    atomic_store(&m->playing, __atomic_load_n(&r->state, __ATOMIC_ACQUIRE) == 0);
    const char *capture=getenv("TOTK_AUDIO_CAPTURE");
    if(capture && *capture){m->capture=fopen(capture,"wbx");if(m->capture){
        const char *skip=getenv("TOTK_AUDIO_CAPTURE_DELAY_S");char *end=NULL;unsigned long seconds=skip?strtoul(skip,&end,10):0;
        if(skip && (!*skip || *end || seconds>600))runtime_fail("audio capture delay must be 0..600 seconds");
        m->capture_limit=(uint64_t)r->param.sample_rate*30;m->capture_skip=(uint64_t)r->param.sample_rate*seconds;
        size_t bytes=(size_t)m->capture_limit*(size_t)m->channels*sizeof(float);m->capture_buf=calloc(1,bytes);
        if(!m->capture_buf)runtime_fail("audio capture memory");
        for(size_t i=0;i<bytes;i+=4096)((volatile uint8_t *)m->capture_buf)[i]=0;
        if(pthread_mutex_init(&m->capture_lock,NULL) || pthread_cond_init(&m->capture_cond,NULL) || pthread_create(&m->capture_thread,NULL,capture_write,m))runtime_fail("audio capture worker");
        m->capture_worker=1;
        fprintf(stderr,"[totk-audio] diagnostic capture armed: %d Hz %s float32, 30 seconds after %lu-second delay from first nonzero frame\n",r->param.sample_rate,m->channels==6?"5.1":"stereo",seconds);
    }else fprintf(stderr,"[totk-audio] diagnostic capture unavailable (file exists or cannot be opened)\n");}
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    { const char *e=getenv("TOTK_AUDIO_RAMP"); m->ramp=!(e && !strcmp(e,"0"));
      m->prev_mix=calloc((size_t)r->param.voice_count*6,sizeof *m->prev_mix); m->depop=calloc((size_t)m->nbuf,sizeof(float));
      if(!m->prev_mix || !m->depop)runtime_fail("audio ramp tables");
      if(!m->ramp)fprintf(stderr,"[totk-audio] TOTK_AUDIO_RAMP=0: volume changes and voice stops are not smoothed (the old behaviour, for comparison)\n"); }
#endif
    prefill_blocks();   // decided before the device's callback can run
    atomic_store(&m->fold[0], 1.0f); atomic_store(&m->fold[1], 0.7071f); atomic_store(&m->fold[2], 0.7071f);
#if AUDIO_HAS_SPATIAL
    atomic_store(&m->period, 512u);
    /* Device-paced mixing with spatial audio on; TOTK_AUDIO_PACING=clock keeps the wall clock (for an A/B). */
    { const char *pacing = getenv("TOTK_AUDIO_PACING");
      if (spatial_on()) {
          route_listener_install();
          if (!(pacing && !strcmp(pacing, "clock")) &&
              semaphore_create(mach_task_self(), &m->pace_sem, SYNC_POLICY_FIFO, 0) == KERN_SUCCESS) m->pace_sem_ok = m->paced = 1;
      } }
#endif
    pthread_mutex_lock(&g_out_mu);
    for (int i = 0; i < 4; i++) if (!g_out[i]) { g_out[i] = m; break; }
    m->rate = r->param.sample_rate; output_open(m, m->rate);
    pthread_mutex_unlock(&g_out_mu);
}
void audio_mixer_set_running(AudioRenderer *r,int running){
    Mixer *m=r->mixer;if(!m)return;
    if(!running){atomic_store_explicit(&m->flush_until,atomic_load_explicit(&m->wr,memory_order_acquire),memory_order_release);atomic_fetch_add_explicit(&m->stop_epoch,1,memory_order_release);}
    atomic_store_explicit(&m->playing,running,memory_order_seq_cst);
    if(!running)pace_wake(m);
}
void audio_mixer_close(AudioRenderer *r) {
    Mixer *m = r->mixer; if (!m) return;
    pthread_mutex_lock(&g_out_mu);
    for (int i = 0; i < 4; i++) if (g_out[i] == m) g_out[i] = NULL;
    output_close(m);
    pthread_mutex_unlock(&g_out_mu);
#if AUDIO_HAS_SPATIAL
    if (m->pace_sem_ok) { m->pace_sem_ok = 0; semaphore_destroy(mach_task_self(), m->pace_sem); }
#endif
    if(m->capture_worker){
        pthread_mutex_lock(&m->capture_lock);m->capture_closing=1;pthread_cond_signal(&m->capture_cond);pthread_mutex_unlock(&m->capture_lock);
        pthread_join(m->capture_thread,NULL);pthread_cond_destroy(&m->capture_cond);pthread_mutex_destroy(&m->capture_lock);free(m->capture_buf);
    }
    for (int i = 0; i < m->nsplit; i++) free(m->split[i].ids);
    for (int i = 0; i < r->param.effect_count; i++) { audio_reverb_free(m->effect[i].reverb); audio_effect_free(m->effect[i].dsp); free(m->effect[i].delay); }
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    free(m->prev_mix);free(m->depop);
#endif
    free(m->sink_address);free(m->sink_size);free(m->sink_offset);free(m->sink_old);free(m->sink_written);
    free(m->effect); free(m->effect_order);
    free(m->buf); free(m->offset); free(m->split); free(m->dest); free(m); r->mixer = NULL;
}

/* ---------- routing input: splitters and mixes ---------- */
static void splitters_update(AudioRenderer *r, const uint8_t *p, uint32_t n) {
    Mixer *m = r->mixer;
    if (!n) return;
    uint32_t hdr[3];
    if (n < 0x20) runtime_fail("audio splitter section header");
    memcpy(hdr, p, 12);
    if (hdr[0] != 0x48444e53u) runtime_fail("audio splitter header magic (SNDH)");
    uint32_t ni = hdr[1], nd = hdr[2], at = 0x20;
    { static int dumped; if (!dumped++ && getenv("TOTK_AUDIO_DUMP")) { FILE *f = fopen("analysis/audio-splitter-section.bin", "wb"); if (f) { fwrite(p, 1, n, f); fclose(f); }
        fprintf(stderr, "[totk-audio] splitter section %u bytes, header infos %u destinations %u\n", n, ni, nd); } }
    for (uint32_t i = 0; i < ni; i++) {
        uint32_t h[4]; if (at + 16 > n) runtime_fail("audio splitter info overruns section");
        memcpy(h, p + at, 16); at += 16;
        if (h[0] != 0x49444e53u || h[1] >= (uint32_t)m->nsplit || h[3] > (uint32_t)m->ndest || at + 4u * h[3] > n) {
            FILE *f = fopen("analysis/audio-splitter-section-bad.bin", "wb"); if (f) { fwrite(p, 1, n, f); fclose(f); }
            fprintf(stderr, "[totk-audio] splitter info %u at %#x: %08x %08x %08x %08x (section %u bytes, infos %u, destinations %u)\n", i, at - 16, h[0], h[1], h[2], h[3], n, ni, nd);
            runtime_fail("audio splitter info (SNDI)");
        }
        SplitInfo *s = &m->split[h[1]]; free(s->ids);
        s->ndest = (int32_t)h[3]; s->ids = calloc(h[3] ? h[3] : 1, sizeof(int32_t));
        if (!s->ids) runtime_fail("audio splitter destinations");
        memcpy(s->ids, p + at, 4u * h[3]); at += 4u * h[3] + 12;   /* 12 reserved bytes follow the ids (measured, TOTK REV11) */
        if (at > n) runtime_fail("audio splitter info padding overruns section");
        for (uint32_t k = 0; k < h[3]; k++) if (s->ids[k] < 0 || s->ids[k] >= m->ndest) runtime_fail("audio splitter destination id");
    }
    for (uint32_t i = 0; i < nd; i++) {
        unsigned rev=(r->revision>>24)-'0',stride=rev>=15?0xa8:rev>=12?0x90:0x70;
        uint8_t e[0xa8]={0}; if (at>n||stride>n-at) runtime_fail("audio splitter destination overruns section");
        memcpy(e, p + at, stride); at += stride;
        uint32_t magic, id; int32_t dst; memcpy(&magic, e, 4); memcpy(&id, e + 4, 4); memcpy(&dst, e + 0x68, 4);
        if (magic != 0x44444e53u || id >= (uint32_t)m->ndest) runtime_fail("audio splitter destination (SNDD)");
        SplitDest *d = &m->dest[id]; memcpy(d->vol, e + 8, sizeof d->vol); d->dest = dst;
        d->used=e[rev>=15?0x9c:rev>=12?0x84:0x6c];
        for(unsigned f=0;f<2;f++){
            AudrenBiquadFloat b={0};
            if(rev>=15)memcpy(&b,e+0x6c+f*sizeof b,sizeof b);
            else if(rev>=12){AudrenBiquad q;memcpy(&q,e+0x6c+f*sizeof q,sizeof q);b.enable=q.enable;for(unsigned c=0;c<3;c++)b.numerator[c]=q.numerator[c]/16384.0f;for(unsigned c=0;c<2;c++)b.denominator[c]=q.denominator[c]/16384.0f;}
            if(b.enable){for(unsigned c=0;c<3;c++)if(!isfinite(b.numerator[c]))runtime_fail("audio splitter nonfinite numerator");for(unsigned c=0;c<2;c++)if(!isfinite(b.denominator[c]))runtime_fail("audio splitter nonfinite denominator");}
            if(!b.enable||!d->biquads[f].enable||!d->used)memset(d->state[f],0,sizeof d->state[f]);
            d->biquads[f]=b;
        }
    }
    if (at <= n && n - at < 16) at = n;   /* the section is padded to 16 bytes; the padding is not cleared by the game (measured) */
    if (at != n) { fprintf(stderr, "[totk-audio] splitter section %u bytes, parsed %u (infos %u, destinations %u)\n", n, at, ni, nd); runtime_fail("audio splitter section size"); }
}
void audio_mixer_update_routing(AudioRenderer *r, const uint8_t *splitters, uint32_t splitter_bytes, const uint8_t *mixes, uint32_t mix_bytes, int mix_count) {
    splitters_update(r, splitters, splitter_bytes);
    if (mix_bytes == (uint32_t)mix_count * sizeof(AudrenMixIn)) { memcpy(r->mixes, mixes, mix_bytes); return; }
    /* MixInParameterDirtyOnly: 0x20-byte header {u32 magic 0xCAFEBABE, u32 count, pad} followed by the dirty mixes */
    if (mix_bytes >= 0x20 && (mix_bytes - 0x20) % sizeof(AudrenMixIn) == 0) {
        uint32_t magic, n; memcpy(&magic, mixes, 4); memcpy(&n, mixes + 4, 4);
        if (magic != 0xcafebabeu || n * sizeof(AudrenMixIn) != mix_bytes - 0x20) runtime_fail("audio dirty mix header");
        for (uint32_t i = 0; i < n; i++) {
            AudrenMixIn m; memcpy(&m, mixes + 0x20 + i * sizeof m, sizeof m);
            if (m.mix_id < 0 || m.mix_id >= mix_count) runtime_fail("audio mix id");
            r->mixes[m.mix_id] = m;
        }
        return;
    }
    fprintf(stderr, "[totk-audio] mix section %u bytes for %d mixes\n", mix_bytes, mix_count);
    runtime_fail("audio mix section size");
}

/* Effect parameters arrive once per IPC update, while the DSP may process multiple frames. */
void audio_mixer_update_effects(AudioRenderer *r) {
    Mixer *m = r->mixer;
    for (int i=0;i<r->param.effect_count;i++) {
        const AudrenEffectIn *e=&r->effects[i]; EffectState *s=&m->effect[i];
        unsigned revision=audio_revision(r);
        int reset=e->is_new || s->type!=e->type;
        if(reset){audio_effect_free(s->dsp);s->dsp=NULL;memset(s->biquad_z,0,sizeof s->biquad_z);}
        if(e->type==3 || e->type==4 || e->type==9) {
            unsigned status,channels;int dimensions_changed=0;
            if(e->type==3){AudrenDelayParam p,old;memcpy(&p,e->specific,sizeof p);memcpy(&old,s->wire,sizeof old);status=p.status;channels=p.channels;dimensions_changed=p.channels!=old.channels || p.sample_rate!=old.sample_rate || p.delay_max!=old.delay_max;}
            else if(e->type==4){AudrenReverbParam p,old;memcpy(&p,e->specific,sizeof p);memcpy(&old,s->wire,sizeof old);status=p.status;channels=p.channels;dimensions_changed=p.channels!=old.channels || p.sample_rate!=old.sample_rate;}
            else {AudrenCompressorParam p,old;memcpy(&p,e->specific,sizeof p);memcpy(&old,s->wire,sizeof old);status=p.status;channels=p.channels;dimensions_changed=p.channels!=old.channels;}
            if(status==0 || dimensions_changed){audio_effect_free(s->dsp);s->dsp=NULL;}
            if(e->enabled && channels){if(!s->dsp)s->dsp=audio_effect_create(e->type,e->specific,revision);else audio_effect_update(s->dsp,e->specific);}
        } else if(s->dsp){audio_effect_free(s->dsp);s->dsp=NULL;}
        if(e->type==6){
            unsigned status;
            if(revision>=15){AudrenBiquadEffectV2 p;memcpy(&p,e->specific,sizeof p);s->biquad_channels=p.channels;status=p.status;memcpy(s->numerator,p.numerator,sizeof p.numerator);memcpy(s->denominator,p.denominator,sizeof p.denominator);}
            else {AudrenBiquadEffectV1 p;memcpy(&p,e->specific,sizeof p);s->biquad_channels=p.channels;status=p.status;for(int k=0;k<3;k++)s->numerator[k]=p.numerator[k]/16384.f;for(int k=0;k<2;k++)s->denominator[k]=p.denominator[k]/16384.f;}
            if(status==0 || (status==1 && revision<6))memset(s->biquad_z,0,sizeof s->biquad_z);
            if(e->enabled && (s->biquad_channels<1 || s->biquad_channels>6))runtime_fail("biquad effect channel count");
        }
        s->type=e->type;memcpy(s->wire,e->specific,sizeof s->wire);
        if(e->type!=5 || e->is_new) { audio_reverb_free(s->reverb); s->reverb=NULL; s->pending=1; }
        if(e->type==7) {
            AudrenLimiterParam p; memcpy(&p,e->specific,sizeof p);
            if(e->is_new || !s->delay || p.status==0 || p.channels!=s->channels || p.delay_max!=s->delay_max) {
                free(s->delay);s->delay=NULL;s->delay_max=p.delay_max;s->channels=p.channels;
                memset(s->detector,0,sizeof s->detector);memset(s->position,0,sizeof s->position);
                for(int c=0;c<6;c++)s->compression[c]=s->minimum[c]=1;
                memset(s->peak,0,sizeof s->peak);
                if(e->enabled) {
                    if(p.channels<1 || p.channels>6 || p.delay_max<1 || p.delay_max>192000)runtime_fail("limiter delay dimensions");
                    s->delay=calloc((size_t)p.channels*p.delay_max,sizeof(float));if(!s->delay)runtime_fail("limiter delay allocation");
                }
            }
            if(p.statistics_reset) { memset(s->peak,0,sizeof s->peak); for(int c=0;c<6;c++)s->minimum[c]=1; }
        } else if(s->delay) { free(s->delay);s->delay=NULL; }
        if(e->type!=5) continue;
        Reverb3dParam p; memcpy(&p,e->specific,sizeof p);
        if(s->reverb && p.sample_rate!=s->param.sample_rate) { audio_reverb_free(s->reverb); s->reverb=NULL; }
        if(memcmp(&p,&s->param,72) || p.status<2) s->pending=1;
        s->param=p;
    }
}

/* ---------- voice decoding along the voice clock's sample path ---------- */
typedef struct { ServerVoice *v; unsigned index; uint64_t offset; int32_t loops; uint8_t valid[4]; int ended; int16_t h1, h2; int32_t abuf; uint64_t aat; } Walk;
static int fmt_bytes(int f) { return f == FMT_PCM8 ? 1 : f == FMT_PCM16 ? 2 : f==FMT_PCM24?3:f == FMT_PCM32 || f == FMT_PCMF32 ? 4 : 0; }
/* DSP-ADPCM: 8-byte frames of a predictor/scale byte and 14 4-bit samples; the history runs across samples. */
static int16_t adpcm_next(Walk *w, const AudrenWaveBuffer *b, const int16_t *coef, uint64_t i) {
    const uint8_t *d = (const uint8_t *)(uintptr_t)b->address;
    uint64_t frame = i / 14, nib = i % 14;
    if ((frame + 1) * 8 > b->size) return 0;
    uint8_t ps = d[frame * 8]; int scale = 1 << (ps & 15), pred = (ps >> 4) & 7;
    int n = (d[frame * 8 + 1 + nib / 2] >> ((nib & 1) ? 0 : 4)) & 15; if (n >= 8) n -= 16;
    int64_t s = (int64_t)n * scale * 2048 + 1024 + (int64_t)coef[pred * 2] * w->h1 + (int64_t)coef[pred * 2 + 1] * w->h2;
    s >>= 11; if (s > 32767) s = 32767; if (s < -32768) s = -32768;
    w->h2 = w->h1; w->h1 = (int16_t)s; return (int16_t)s;
}
static float sample_at(Walk *w, int ch) {
    if (w->ended || !w->valid[w->index]) return 0;
    ServerVoice *v = w->v; const AudrenWaveBuffer *b = &v->buffers[w->index];
    uint64_t i = (uint64_t)b->start + w->offset; int f = v->in.sample_format, cc = (int)v->in.channel_count;
    if (f == FMT_ADPCM) {
        if (cc != 1 || !v->in.extra_address || v->in.extra_size < 32) return 0;
        const int16_t *coef = (const int16_t *)(uintptr_t)v->in.extra_address;
        if (w->abuf != (int32_t)w->index || w->aat > i + 1) {   /* (re)start this buffer: from its context, else from the frame boundary with carried history */
            w->abuf = (int32_t)w->index;
            if (b->context_address && b->context_size >= 6) { const int16_t *c = (const int16_t *)(uintptr_t)b->context_address; w->h1 = c[1]; w->h2 = c[2]; w->aat = (uint64_t)b->start; }
            else w->aat = (uint64_t)b->start - (uint64_t)b->start % 14;
            if (i < w->aat) w->aat = i;
        }
        while (w->aat <= i) adpcm_next(w, b, coef, w->aat++);
        return w->h1 / 32768.0f;
    }
    int bytes = fmt_bytes(f); if (!bytes || ch >= cc) return 0;
    uint64_t at = (i * (uint64_t)cc + (uint64_t)ch) * (uint64_t)bytes;
    if (at + (uint64_t)bytes > b->size) return 0;
    const uint8_t *p = (const uint8_t *)(uintptr_t)b->address + at;
    switch (f) {
    case FMT_PCM8: return (int8_t)p[0] / 128.0f;
    case FMT_PCM16: { int16_t s; memcpy(&s, p, 2); return s / 32768.0f; }
    case FMT_PCM24: {uint32_t word=(uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16;return ((int32_t)(word<<8)>>8)/8388608.f;}
    case FMT_PCM32: { int32_t s; memcpy(&s, p, 4); return (float)(s / 2147483648.0); }
    default: { float s; memcpy(&s, p, 4); return s; }
    }
}
static void walk_skip_empty(Walk *w) {   /* the same as skip_empty in audio_renderer.c: no samples, played on arrival */
    while (!w->ended && w->valid[w->index] && audio_buffer_empty(&w->v->buffers[w->index])) {
        const AudrenWaveBuffer *b = &w->v->buffers[w->index];
        if (b->loop && b->loop_count < 0) break;
        w->valid[w->index] = 0; w->offset = 0; w->loops = 0; w->index = (w->index + 1) & 3;
        if (b->end_of_stream && !AUDIO_EOS_PLAYS_ON) w->ended = 1;
    }
}
static void walk_step(Walk *w) {   /* the same transitions as advance_voice in audio_renderer.c */
    if (w->ended || !w->valid[w->index]) { w->ended = 1; return; }
    const AudrenWaveBuffer *b = &w->v->buffers[w->index];
    uint64_t length = (uint64_t)(b->end - b->start);
    if (++w->offset < length) return;
    if (b->loop && (b->loop_count < 0 || w->loops < b->loop_count)) { w->loops++; w->offset = b->loop_start > b->start && b->loop_start < b->end ? (uint64_t)(b->loop_start - b->start) : 0; return; }
    w->valid[w->index] = 0; w->offset = 0; w->loops = 0; w->index = (w->index + 1) & 3;   /* Breath of the Wild: on into the next queued buffer */
    if (b->end_of_stream && !AUDIO_EOS_PLAYS_ON) w->ended = 1;
    walk_skip_empty(w);
}
/* Decodes `frames` output samples per channel into out[c][k]; the renderer advances the voice afterwards by the same amount. */
static void voice_render(AudioRenderer *r, ServerVoice *v, float out[6][MAX_FRAME], int frames) {
    const double step = v->in.sample_rate * (v->in.pitch > 0 ? v->in.pitch : 1.0) / r->param.sample_rate;
    Walk w = {v, v->index, v->offset, v->loops_done, {0}, 0, v->adpcm.history[0], v->adpcm.history[1], v->adpcm.buffer, v->adpcm.at};
    memcpy(w.valid, v->valid, sizeof w.valid);
    walk_skip_empty(&w);
    int cc = (int)v->in.channel_count; double frac = v->fraction;
    for (int k = 0; k < frames; k++) {
        Walk next = w; walk_step(&next);
        for (int c = 0; c < cc; c++) { float s0 = sample_at(&w, c), s1 = sample_at(&next, c); out[c][k] = (float)(s0 + (s1 - s0) * frac); }
        frac += step;
        while (frac >= 1.0) { frac -= 1.0; walk_step(&w); }
    }
    v->adpcm.history[0] = w.h1; v->adpcm.history[1] = w.h2; v->adpcm.buffer = w.abuf; v->adpcm.at = w.aat;
}

/* ---------- mixing ---------- */
static float *mixbuf(Mixer *m, int i) { return m->buf + (size_t)i * (size_t)m->frame; }
static void accumulate(Mixer *m, int buffer, const float *src, float vol, int frames) {
    if (vol == 0 || buffer < 0 || buffer >= m->nbuf) return;
    float *d = mixbuf(m, buffer); for (int k = 0; k < frames; k++) d[k] += src[k] * vol;
}
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
/* The DSP never applies a new volume as a step: Breath of the Wild changes voice and channel volumes from one 5-ms
   frame to the next (fades, ducking the music under a menu or a scene change) and stops voices in the middle of
   their sound, and a step on a loud sample is a click. As Ryujinx.Audio does it (CommandGenerator.GenerateVoice):
   the voice volume ramps from the last frame's value (VolumeRamp), each channel's mix volume ramps from the last
   frame's value (MixRamp, which keeps the last sample it added to each buffer), and a voice that stopped or paused
   adds those last samples to a depop value that decays by 0.962189 per sample (48 kHz) in its mix (DepopPrepare,
   DepopForMixBuffers). A new voice starts at its volume; a voice that resumes ramps up from 0. */
static int mix_valid(AudioRenderer *r, int32_t id);
static void voice_ramp_mix(AudioRenderer *r, ServerVoice *v, float vs[6][MAX_FRAME], int cc, int frames) {
    Mixer *m = r->mixer; const float v0 = v->prev_volume, v1 = v->in.volume;
    for (int c = 0; c < cc; c++) ramp_gain(vs[c], v0, v1, frames);
    v->prev_volume = v1;
    const int mix = v->in.mix_id;
    for (int c = 0; c < cc; c++) {
        int32_t id = v->in.channel_ids[c]; if (id < 0 || id >= r->param.voice_count * 6) continue;
        const AudrenChannelIn *ch = &r->channels[id]; float *prev = m->prev_mix[id];
        for (int b = 0; b < r->mixes[mix].buffer_count && b < 24; b++) {
            int buffer = m->offset[mix] + b;
            if (buffer >= m->nbuf) continue;
            if (ch->mix[b] != 0 || prev[b] != 0) v->last[c][b] = ramp_mix(mixbuf(m, buffer), vs[c], prev[b], ch->mix[b], frames);
            else v->last[c][b] = 0;   /* a muted channel added nothing, so a later pause has no tail to fade */
        }
        memcpy(prev, ch->mix, sizeof ch->mix);
    }
}
static void voice_depop_prepare(AudioRenderer *r, ServerVoice *v) {
    Mixer *m = r->mixer; const int mix = v->in.mix_id;
    for (int c = 0; c < 6; c++) for (int b = 0; b < 24; b++) {
        if (v->last[c][b] != 0 && mix_valid(r, mix) && b < r->mixes[mix].buffer_count && m->offset[mix] + b < m->nbuf) m->depop[m->offset[mix] + b] += v->last[c][b];
        v->last[c][b] = 0;
    }
}
/* A voice that was stopped or paused but is released or reused before the next render frame (audio_renderer.c update_voice) still
   hands its tail to the depop, as the frame that sees the stop would. A voice freed while it is still started is cut. */
int audio_mixer_voice_release(AudioRenderer *r, ServerVoice *v) {
    Mixer *m = r->mixer; if (!m || !m->ramp || !v->was_started || v->state == SV_STARTED) return 0;
    voice_depop_prepare(r, v); return 1;
}
static void mix_depop(AudioRenderer *r, int mix) {
    Mixer *m = r->mixer; const float decay = r->param.sample_rate == 48000 ? 0.962189f : 0.943695f;
    for (int b = 0; b < r->mixes[mix].buffer_count; b++) {
        int i = m->offset[mix] + b; if (i >= m->nbuf || m->depop[i] == 0) continue;
        float value = depop_decay(mixbuf(m, i), m->depop[i], decay, m->frame);
        m->depop[i] = fabsf(value) < 1e-9f ? 0 : value;
    }
}
#endif
static int mix_valid(AudioRenderer *r, int32_t id) { return id >= 0 && id <= r->param.submix_count && r->mixes[id].in_use; }
static int mix_depth(AudioRenderer *r, int id, int depth[256], uint8_t visiting[256]) {
    if (!id) return 0;
    if (depth[id] >= 0) return depth[id];
    /* Valid routing graphs are acyclic; keep malformed cycles bounded too. */
    if (visiting[id]) return 0;
    visiting[id] = 1;
    Mixer *m = r->mixer;
    const AudrenMixIn *x = &r->mixes[id];
    int d = 1;
    if (x->dest_splitter_id != SPLITTER_UNUSED && x->dest_splitter_id < (uint32_t)m->nsplit) {
        const SplitInfo *s = &m->split[x->dest_splitter_id];
        for (int k = 0; k < s->ndest; k++) {
            const SplitDest *dest = &m->dest[s->ids[k]];
            if (!dest->used || !mix_valid(r, dest->dest)) continue;
            int next = 1 + mix_depth(r, dest->dest, depth, visiting);
            if (next > d) d = next;
        }
    } else if (mix_valid(r, x->dest_mix_id)) {
        d = 1 + mix_depth(r, x->dest_mix_id, depth, visiting);
    }
    visiting[id] = 0;
    return depth[id] = d;
}

/* Guest custom effects exchange int32 samples in two rings. Each ring has CPU and DSP
   0x40-byte headers followed by samples; only the DSP header's owned cursor is advanced. */
static void mix_aux(AudioRenderer *r, int mix, const AudrenEffectIn *e) {
    Mixer *m=r->mixer; AudrenAuxParam p; memcpy(&p,e->specific,sizeof p);
    if(!p.send_info || !p.return_info || !p.capacity || !p.channels) return;
    if(p.channels>24 || p.capacity>16*1024*1024)runtime_fail("auxiliary effect dimensions");
    uint8_t *send=ipc_guest(p.send_info,128+(uint64_t)p.capacity*4), *ret=ipc_guest(p.return_info,128+(uint64_t)p.capacity*4);
    uint32_t *sh=(uint32_t *)(send+64),*rh=(uint32_t *)(ret+64); int32_t *sd=(int32_t *)(send+128),*rd=(int32_t *)(ret+128);
    uint32_t wr=sh[1],read=rh[0],total=p.channels*(uint32_t)m->frame;
    for(unsigned c=0;c<p.channels;c++) {
        if(p.input[c]>=r->mixes[mix].buffer_count || p.output[c]>=r->mixes[mix].buffer_count)runtime_fail("auxiliary effect mix buffer");
        float *input=mixbuf(m,m->offset[mix]+p.input[c]),*output=mixbuf(m,m->offset[mix]+p.output[c]);
        if(!e->enabled) { if(input!=output)memmove(output,input,m->frame*sizeof(float)); continue; }
        uint64_t w=(uint64_t)wr+c*m->frame,at=(uint64_t)read+c*m->frame;
        for(int k=0;k<m->frame;k++) {
            double scaled=trunc((double)input[k]*32768); int32_t value=scaled>INT32_MAX?INT32_MAX:scaled<INT32_MIN?INT32_MIN:!isfinite(scaled)?0:(int32_t)scaled;
            input[k]=value/32768.f;
            if(w<=p.capacity)sd[(w+(unsigned)k)%p.capacity]=value;
        }
        for(int k=0;k<m->frame;k++)output[k]=at<=p.capacity?rd[(at+(unsigned)k)%p.capacity]/32768.f:0;
        if(c==p.channels-1) { if(w<=p.capacity)sh[1]=(wr+total)%p.capacity; if(at<=p.capacity)rh[0]=(read+total)%p.capacity; }
    }
    if(!e->enabled) { sh[0]=sh[1]=sh[3]=0; rh[0]=rh[1]=rh[3]=0; }
}

void audio_mixer_effect_result(AudioRenderer *r, int id, void *output, unsigned size) {
    Mixer *m=r->mixer;
    if(size>=48 && r->effects[id].type==7) { memcpy(output,m->effect[id].peak,24);memcpy((uint8_t *)output+24,m->effect[id].minimum,24); }
    if(r->effects[id].type==9)audio_effect_statistics(m->effect[id].dsp,output,size);
}
static void mix_limiter(AudioRenderer *r, int mix, int id) {
    Mixer *m=r->mixer; EffectState *s=&m->effect[id]; const AudrenEffectIn *e=&r->effects[id];
    AudrenLimiterParam p;memcpy(&p,e->specific,sizeof p);
    if(p.channels<1 || p.channels>6) { if(e->enabled)runtime_fail("limiter channel count");return; }
    if(e->enabled && (!s->delay || p.delay_min<1 || p.delay_min>p.delay_max || p.attack<0 || p.attack>1 || p.release<0 || p.release>1))runtime_fail("limiter parameters");
    for(int c=0;c<p.channels;c++) {
        if(p.input[c]>=r->mixes[mix].buffer_count || p.output[c]>=r->mixes[mix].buffer_count)runtime_fail("limiter mix buffer");
        float *input=mixbuf(m,m->offset[mix]+p.input[c]),*output=mixbuf(m,m->offset[mix]+p.output[c]);
        if(!e->enabled) { if(input!=output)memmove(output,input,m->frame*sizeof(float));continue; }
        for(int k=0;k<m->frame;k++) {
            float x=(input[k]*(32768.f/32767.f))*p.input_gain,level=fabsf(x);
            float coeff=level>s->detector[c]?p.attack:p.release;s->detector[c]+=coeff*(level-s->detector[c]);
            float attenuation=s->detector[c]>p.threshold?p.threshold/s->detector[c]:1;
            coeff=s->compression[c]>attenuation?p.attack:p.release;s->compression[c]+=coeff*(attenuation-s->compression[c]);
            int slot=c*p.delay_max+s->position[c];output[k]=s->delay[slot]*s->compression[c]*p.output_gain*(32767.f/32768.f);
            s->delay[slot]=x;s->position[c]=(s->position[c]+1)%p.delay_min;
            if(p.statistics_enabled) { s->peak[c]=fmaxf(s->peak[c],level);s->minimum[c]=fminf(s->minimum[c],s->compression[c]); }
        }
    }
}

static int32_t effect_integer(float value) {
    double x=trunc((double)value*32768);return !isfinite(x)?0:x>INT32_MAX?INT32_MAX:x<INT32_MIN?INT32_MIN:(int32_t)x;
}
static void prepare_ring_write(uint8_t *base,uint32_t size,uint32_t at,uint64_t bytes) {
    if(bytes>=size){dm_guest_write_prepare(base,size);return;}
    uint32_t first=(uint32_t)bytes;if(first>size-at)first=size-at;
    dm_guest_write_prepare(base+at,first);if(bytes>first)dm_guest_write_prepare(base,(size_t)bytes-first);
}
/* SDK SampleCounter::Add advances the producer counter itself, not the
   producer-consumer difference or the ring cursor. Saturate on diff overflow. */
static void effect_counter_add(uint32_t cpu,uint32_t *dsp,uint32_t count) {
    uint32_t previous=*dsp-cpu,next=*dsp+count;
    *dsp=next-cpu<previous?cpu-1:next;
}
static void mix_capture(AudioRenderer *r,int mix,const AudrenEffectIn *e) {
    Mixer *m=r->mixer;AudrenAuxParam p;memcpy(&p,e->specific,sizeof p);
    if(!p.send_info || !p.capacity || !p.channels)return;
    if(p.channels>24 || p.capacity>16*1024*1024)runtime_fail("capture effect dimensions");
    uint8_t *base=ipc_guest(p.send_info,128+(uint64_t)p.capacity*4);uint32_t *cpu=(uint32_t *)base,*dsp=(uint32_t *)(base+64);int32_t *data=(int32_t *)(base+128);
    dm_guest_write_prepare(base+64,64);
    if(!e->enabled){dsp[0]=dsp[1]=dsp[3]=0;return;}
    uint32_t wr=dsp[1],total=p.channels*(uint32_t)m->frame;
    for(unsigned c=0;c<p.channels;c++){
        if(p.input[c]>=r->mixes[mix].buffer_count)runtime_fail("capture effect input buffer");
        float *in=mixbuf(m,m->offset[mix]+p.input[c]);uint64_t at=(uint64_t)wr+c*m->frame;
        if(at<=p.capacity)prepare_ring_write((uint8_t *)data,p.capacity*4,(uint32_t)(at%p.capacity)*4,(uint64_t)m->frame*4);
        for(int k=0;k<m->frame;k++){int32_t value=effect_integer(in[k]);in[k]=value/32768.f;if(at<=p.capacity)data[(at+(unsigned)k)%p.capacity]=value;}
    }
    if((uint64_t)wr+(p.channels-1)*(uint32_t)m->frame<=p.capacity){
        uint32_t diff=dsp[3]-cpu[3];
        if(diff>=p.capacity)effect_counter_add(cpu[2],&dsp[2],total);
        dsp[1]=(wr+total)%p.capacity;effect_counter_add(cpu[3],&dsp[3],total);
    }
}
static void mix_simple_effect(AudioRenderer *r,int mix,int id) {
    Mixer *m=r->mixer;const AudrenEffectIn *e=&r->effects[id];EffectState *s=&m->effect[id];
    if(e->type==1){
        AudrenBufferMixParam p;memcpy(&p,e->specific,sizeof p);if(!e->enabled)return;
        if(p.count>24)runtime_fail("buffer-mix effect count");
        for(unsigned c=0;c<p.count;c++){
            if(p.input[c]>=r->mixes[mix].buffer_count || p.output[c]>=r->mixes[mix].buffer_count)runtime_fail("buffer-mix effect index");
            float *in=mixbuf(m,m->offset[mix]+p.input[c]),*out=mixbuf(m,m->offset[mix]+p.output[c]);
            for(int k=0;k<m->frame;k++)out[k]+=ceilf(in[k]*32768*p.volume[c])/32768;
        }return;
    }
    unsigned channels;if(e->type==6)channels=s->biquad_channels;else {uint16_t n;memcpy(&n,e->specific+14,2);channels=n;}
    if(channels<1 || channels>6){if(e->enabled)runtime_fail("audio DSP effect channels");return;}
    float *in[6]={0},*out[6]={0};unsigned revision=audio_revision(r);
    for(unsigned c=0;c<channels;c++){
        unsigned idx=c;
        if(channels==6 && ((e->type==3 && revision<11)||(e->type==4 && revision>=11))){static const unsigned map[6]={0,1,4,5,2,3};idx=map[c];}
        if(e->specific[idx]>=r->mixes[mix].buffer_count || e->specific[6+idx]>=r->mixes[mix].buffer_count)runtime_fail("audio DSP effect buffer index");
        in[c]=mixbuf(m,m->offset[mix]+e->specific[idx]);out[c]=mixbuf(m,m->offset[mix]+e->specific[6+idx]);
    }
    if(!e->enabled){for(unsigned c=0;c<channels;c++)if(in[c]!=out[c])memmove(out[c],in[c],(size_t)m->frame*sizeof(float));return;}
    if(e->type==6){
        for(unsigned c=0;c<channels;c++)for(int k=0;k<m->frame;k++){
            float x=in[c][k],y=s->numerator[0]*x+s->biquad_z[c][0];
            s->biquad_z[c][0]=s->numerator[1]*x+s->denominator[0]*y+s->biquad_z[c][1];s->biquad_z[c][1]=s->numerator[2]*x+s->denominator[1]*y;out[c][k]=y;
        }
    } else {if(!s->dsp)runtime_fail("audio DSP effect state missing");audio_effect_process(s->dsp,in,out,m->frame);}
}
static void mix_effects(AudioRenderer *r, int mix) {
    Mixer *m=r->mixer; int count=0;
    for(int i=0;i<r->param.effect_count;i++) if(r->effects[i].type && r->effects[i].mix_id==mix) {
        int j=count++; while(j>0 && r->effects[m->effect_order[j-1]].order>r->effects[i].order) { m->effect_order[j]=m->effect_order[j-1]; j--; } m->effect_order[j]=i;
    }
    for(int n=0;n<count;n++) {
        int id=m->effect_order[n]; const AudrenEffectIn *e=&r->effects[id]; EffectState *s=&m->effect[id];
        if(e->type==1 || e->type==3 || e->type==4 || e->type==6 || e->type==9){mix_simple_effect(r,mix,id);continue;}
        if(e->type==2) { mix_aux(r,mix,e); continue; }
        if(e->type==8) { mix_capture(r,mix,e);continue; }
        if(e->type==7) { mix_limiter(r,mix,id); continue; }
        if(e->type!=5) {
            if(e->enabled && e->type<32 && !(m->effect_reported&(1u<<e->type))) { m->effect_reported|=1u<<e->type; fprintf(stderr,"[totk-audio] 【红】effect type %u not implemented\n",e->type); }
            continue;
        }
        Reverb3dParam *p=&s->param; float *input[6]={0},*output[6]={0};
        if(p->channels!=1 && p->channels!=2 && p->channels!=4 && p->channels!=6) { if(e->enabled)runtime_fail("audio reverb channel count"); continue; }
        for(int c=0;c<p->channels;c++) {
            int idx=c; /* REV11+ channel resources use L,R,C,LFE,BL,BR; the reference DSP uses legacy order. */
            if(p->channels==6 && (r->revision>>24)>='0'+11) { static const int map[6]={0,1,4,5,2,3}; idx=map[c]; }
            if(p->input[idx]>=r->mixes[mix].buffer_count || p->output[idx]>=r->mixes[mix].buffer_count)runtime_fail("audio reverb buffer index");
            input[c]=mixbuf(m,m->offset[mix]+p->input[idx]); output[c]=mixbuf(m,m->offset[mix]+p->output[idx]);
        }
        if(!e->enabled) { for(int c=0;c<p->channels;c++)if(input[c]!=output[c])memmove(output[c],input[c],m->frame*sizeof(float)); continue; }
        if(!s->reverb)s->reverb=audio_reverb_create(p); else if(s->pending)audio_reverb_update(s->reverb,p);
        s->pending=0; audio_reverb_process(s->reverb,input,output,m->frame);
    }
}

static const float *splitter_filter(SplitDest *d,const float *input,float *output,int frames){
    if(!d->biquads[0].enable&&!d->biquads[1].enable)return input;
    memcpy(output,input,(size_t)frames*sizeof *output);
    for(unsigned f=0;f<2;f++)if(d->biquads[f].enable){
        const AudrenBiquadFloat *b=&d->biquads[f];float *z=d->state[f];
        for(int k=0;k<frames;k++){
            float x=output[k],y=b->numerator[0]*x+z[0];
            z[0]=b->numerator[1]*x+b->denominator[0]*y+z[1];
            z[1]=b->numerator[2]*x+b->denominator[1]*y;output[k]=y;
        }
    }
    return output;
}
typedef struct {
    uint64_t address;uint32_t size,channels,samples,last_read;
    uint8_t format,reserved[3],input[6],padding[2];
} CircularSinkParam;
_Static_assert(__builtin_offsetof(CircularSinkParam,input)==28,"circular sink wire layout");
static void mix_circular_sink(AudioRenderer *r,int id) {
    Mixer *m=r->mixer;CircularSinkParam p;memcpy(&p,r->sinks[id].name,sizeof p);
    if(!p.address || !p.size)return;
    if(p.channels<1 || p.channels>6 || p.format!=FMT_PCM16 || p.size>256*1024*1024 || p.size%2)runtime_fail("circular audio sink parameters");
    if(m->sink_address[id]!=p.address || m->sink_size[id]!=p.size){m->sink_address[id]=p.address;m->sink_size[id]=p.size;m->sink_offset[id]=m->sink_old[id]=m->sink_written[id]=0;}
    uint8_t *data=ipc_guest(p.address,p.size);uint32_t at=m->sink_offset[id];
    prepare_ring_write(data,p.size,at,(uint64_t)p.channels*m->frame*2);
    float gain=r->mixes[0].in_use?r->mixes[0].volume:1;
    for(unsigned c=0;c<p.channels;c++){
        if(p.input[c]>=m->nbuf)runtime_fail("circular audio sink input index");
        float *in=mixbuf(m,p.input[c]);
        for(int k=0;k<m->frame;k++){
            float scaled=in[k]*gain*32768;int16_t value=!isfinite(scaled)?0:scaled>=32767?32767:scaled<=-32768?-32768:(int16_t)scaled;
            memcpy(data+at,&value,2);at=(at+2)%p.size;
        }
    }
    m->sink_written[id]=m->sink_old[id];m->sink_old[id]=m->sink_offset[id];m->sink_offset[id]=at;
}
uint32_t audio_mixer_sink_written(AudioRenderer *r,int id) {Mixer *m=r->mixer;return m?m->sink_written[id]:0;}

void audio_mixer_render(AudioRenderer *r, double seconds) {
    (void)seconds;
    Mixer *m = r->mixer; if (!m) return;
    const int frames = m->frame, mc = r->param.submix_count + 1;
    memset(m->buf, 0, (size_t)m->nbuf * (size_t)frames * sizeof(float));
    int at = 0;
    for (int i = 0; i < mc; i++) { m->offset[i] = at; if (r->mixes[i].in_use) at += r->mixes[i].buffer_count; }
    if (at > m->nbuf) { fprintf(stderr, "[totk-audio] mixes use %d buffers, renderer has %d\n", at, m->nbuf); runtime_fail("audio mix buffer layout"); }

    float (*vs)[MAX_FRAME]=m->voice_scratch,*filtered=m->filter_scratch;
    for (int i = 0; i < r->param.voice_count; i++) {
        ServerVoice *v = &r->voices[i];
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
        const int fade_in = v->fade_in; v->fade_in = 0;   /* a tail was queued in this slot since the last frame */
        if (m->ramp && v->in.in_use) {
            if (!v->ramp_ready) {   /* new voice: no ramp from an older volume, unless it starts over a kept tail */
                v->prev_volume = fade_in && v->state == SV_STARTED ? 0 : v->in.volume; v->ramp_ready = 1;   /* over a kept tail it ramps up from 0 */
                for (unsigned c = 0; c < v->in.channel_count && c < 6; c++) { int32_t id = v->in.channel_ids[c]; if (id >= 0 && id < r->param.voice_count * 6) memcpy(m->prev_mix[id], r->channels[id].mix, sizeof m->prev_mix[id]); }
            }
            if (v->state != SV_STARTED) { if (v->was_started) { voice_depop_prepare(r, v); v->prev_volume = 0; } v->was_started = 0; continue; }
            v->was_started = 1;
        }
#endif
        if (!v->in.in_use || v->state != SV_STARTED || !v->in.sample_rate || !v->valid[v->index]) continue;
        int cc = (int)v->in.channel_count; if (cc < 1 || cc > 6) { report_once(m, 2, "voice channel count unsupported", cc); continue; }
        voice_render(r, v, vs, frames);
        for (int f = 0; f < 2; f++) if (v->in.biquads[f].enable) {
            const AudrenBiquad *b = &v->in.biquads[f];
            const AudrenBiquadFloat *bf=&v->float_biquads[f];
            const float a0 = v->use_float_biquads?bf->numerator[0]:b->numerator[0]/16384.0f;
            const float a1 = v->use_float_biquads?bf->numerator[1]:b->numerator[1]/16384.0f;
            const float a2 = v->use_float_biquads?bf->numerator[2]:b->numerator[2]/16384.0f;
            const float b1 = v->use_float_biquads?bf->denominator[0]:b->denominator[0]/16384.0f;
            const float b2 = v->use_float_biquads?bf->denominator[1]:b->denominator[1]/16384.0f;
            for (int c = 0; c < cc; c++) {
                float *z = v->biquad_state[f][c];
                for (int k = 0; k < frames; k++) {
                    float x = vs[c][k], y = a0 * x + z[0];
                    z[0] = a1 * x + b1 * y + z[1];
                    z[1] = a2 * x + b2 * y;
                    vs[c][k] = y;
                }
            }
        }
        if (v->in.splitter_id != SPLITTER_UNUSED && v->in.splitter_id < (uint32_t)m->nsplit) {
            const SplitInfo *s = &m->split[v->in.splitter_id];
            for (int c = 0; c < cc; c++) for (int k = c; k < s->ndest; k += cc) {
                SplitDest *d = &m->dest[s->ids[k]];
                if (!d->used || !mix_valid(r, d->dest)) continue;
                const float *source=splitter_filter(d,vs[c],filtered,frames);
                for (int b = 0; b < r->mixes[d->dest].buffer_count && b < 24; b++) accumulate(m, m->offset[d->dest] + b, source, d->vol[b] * v->in.volume, frames);
            }
        } else if (mix_valid(r, v->in.mix_id)) {
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
            if (m->ramp) { voice_ramp_mix(r, v, vs, cc, frames); continue; }
#endif
            for (int c = 0; c < cc; c++) {
                int32_t id = v->in.channel_ids[c]; if (id < 0 || id >= r->param.voice_count * 6) continue;
                const AudrenChannelIn *ch = &r->channels[id];
                for (int b = 0; b < r->mixes[v->in.mix_id].buffer_count && b < 24; b++) accumulate(m, m->offset[v->in.mix_id] + b, vs[c], ch->mix[b] * v->in.volume, frames);
            }
        }
    }
    /* Include every active splitter destination: processing a receiver before its source loses that audio. */
    int order[256], n = 0, depth[256]; uint8_t visiting[256] = {0};
    for (int i = 0; i < 256; i++) depth[i] = -1;
    for (int i = 1; i < mc && n < 256; i++) if (r->mixes[i].in_use) { mix_depth(r, i, depth, visiting); order[n++] = i; }
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++) if (depth[order[b]] > depth[order[a]]) { int t = order[a]; order[a] = order[b]; order[b] = t; }
    for (int a = 0; a < n; a++) {
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
        if (m->ramp) mix_depop(r, order[a]);
#endif
        mix_effects(r, order[a]);
        const AudrenMixIn *x = &r->mixes[order[a]]; int src = m->offset[order[a]];
        if (x->dest_splitter_id != SPLITTER_UNUSED && x->dest_splitter_id < (uint32_t)m->nsplit) {
            const SplitInfo *s = &m->split[x->dest_splitter_id];
            for (int c = 0; c < x->buffer_count && c < 24; c++) for (int k = c; k < s->ndest; k += x->buffer_count) {
                SplitDest *d = &m->dest[s->ids[k]];
                if (!d->used || !mix_valid(r, d->dest)) continue;
                const float *source=splitter_filter(d,mixbuf(m,src+c),filtered,frames);
                for (int b = 0; b < r->mixes[d->dest].buffer_count && b < 24; b++) accumulate(m, m->offset[d->dest] + b, source, d->vol[b] * x->volume, frames);
            }
        } else if (mix_valid(r, x->dest_mix_id)) {
            for (int c = 0; c < x->buffer_count && c < 24; c++)
                for (int b = 0; b < r->mixes[x->dest_mix_id].buffer_count && b < 24; b++) accumulate(m, m->offset[x->dest_mix_id] + b, mixbuf(m, src + c), x->mix[c][b] * x->volume, frames);
        }
    }
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    if (m->ramp && r->mixes[0].in_use) mix_depop(r, 0);
#endif
    if (r->mixes[0].in_use) mix_effects(r, 0);
    /* device sink */
    const AudrenSinkIn *sink = NULL;int circular=0;
    for (int i = 0; i < r->param.sink_count; i++) if (r->sinks[i].in_use) {
        if(r->sinks[i].type!=SINK_CIRCULAR){m->sink_address[i]=0;m->sink_size[i]=m->sink_offset[i]=m->sink_old[i]=m->sink_written[i]=0;}
        if (r->sinks[i].type == SINK_DEVICE && !sink) sink = &r->sinks[i];
        else if (r->sinks[i].type == SINK_CIRCULAR){mix_circular_sink(r,i);circular=1;}
    } else {m->sink_address[i]=0;m->sink_size[i]=m->sink_offset[i]=m->sink_old[i]=m->sink_written[i]=0;}
    float *out=m->output_scratch;
    int out_ch = m->channels ? m->channels : 2;
    memset(out, 0, sizeof(float) * (size_t)out_ch * (size_t)frames);
    if (sink && sink->input_count >= 1 && sink->input_count <= 6) {
        const float gain = atomic_load(&device_volume) * (r->mixes[0].in_use ? r->mixes[0].volume : 1.0f);
        const float *ch[6] = {0};
        for (uint32_t c = 0; c < sink->input_count; c++) if (sink->inputs[c] >= 0 && sink->inputs[c] < m->nbuf) ch[c] = mixbuf(m, sink->inputs[c]);
        {   /* the game's downmix, for the output's stereo fold of the 5.1 mix (spatial audio's stereo route) */
            int game = sink->input_count >= 6 && sink->downmix_enabled;
            atomic_store_explicit(&m->fold[0], game ? sink->downmix[0] : 1.0f, memory_order_relaxed);
            atomic_store_explicit(&m->fold[1], game ? sink->downmix[1] : 0.7071f, memory_order_relaxed);
            atomic_store_explicit(&m->fold[2], game ? sink->downmix[2] : 0.7071f, memory_order_relaxed);
        }
        if (out_ch == 6) {
            for (int k = 0; k < frames; k++) {
                for (int c = 0; c < 6; c++) {
                    /* a mono sink goes to both fronts, as the stereo branch below gives it to both sides (after PR #1224) */
                    int from = sink->input_count == 1 ? (c < 2 ? 0 : -1) : c;
                    float s = (from >= 0 && from < (int)sink->input_count && ch[from]) ? ch[from][k] : 0.0f;
                    s *= gain;
                    out[6 * k + c] = s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
                }
            }
        } else {
            for (int k = 0; k < frames; k++) {
                float l, rr;
                if (sink->input_count >= 6) {   /* FL FR C LFE RL RR -> stereo downmix */
                    float ff = sink->downmix_enabled ? sink->downmix[0] : 1.0f, cf = sink->downmix_enabled ? sink->downmix[1] : 0.7071f, sf = sink->downmix_enabled ? sink->downmix[2] : 0.7071f;
                    float C = ch[2] ? ch[2][k] : 0;
                    l = ff * (ch[0] ? ch[0][k] : 0) + cf * C + sf * (ch[4] ? ch[4][k] : 0);
                    rr = ff * (ch[1] ? ch[1][k] : 0) + cf * C + sf * (ch[5] ? ch[5][k] : 0);
                } else if (sink->input_count >= 2) { l = ch[0] ? ch[0][k] : 0; rr = ch[1] ? ch[1][k] : 0; }
                else l = rr = ch[0] ? ch[0][k] : 0;
                l *= gain; rr *= gain;
                out[2 * k] = l > 1.0f ? 1.0f : l < -1.0f ? -1.0f : l; out[2 * k + 1] = rr > 1.0f ? 1.0f : rr < -1.0f ? -1.0f : rr;
            }
        }
    } else if (!sink && !circular) report_once(m, 5, "no device sink in use", r->param.sink_count);
    { /* Per-renderer level report; independent renderers never share scratch or meter state. */
      int total_samples = out_ch * frames;
      for (int k = 0; k < total_samples; k++) { double x = out[k];m->level_sum+=x*x;if(fabs(x)>m->level_peak)m->level_peak=fabs(x); }
      m->level_count+=(uint64_t)total_samples;m->level_frames+=(uint64_t)frames;
      if (m->level_frames >= (uint64_t)r->param.sample_rate * 5) {
#if defined(GAME_FEFW)
          unsigned nuse=0,nstart=0,nvalid=0,nvol=0;
          for (int k = 0; k < r->param.voice_count; k++) {
              const ServerVoice *v = &r->voices[k];
              if (!v->in.in_use) continue;
              nuse++;
              if (v->state == SV_STARTED) nstart++;
              for (int i = 0; i < 4; i++) if (v->valid[i]) nvalid++;
              if (v->in.volume > 0.0001f) nvol++;
          }
          fprintf(stderr, "[totk-audio] output level: rms %.4f peak %.4f over %.1f s, underruns %llu, overruns %llu, missing frames %llu, backlog trims %llu (%llu frames), callback frames %llu / nonzero %llu, voices in_use=%u started=%u valid_buf=%u vol>0=%u\n", sqrt(m->level_sum/(double)m->level_count),m->level_peak,
                  m->level_frames/(double)r->param.sample_rate,(unsigned long long)atomic_load(&m->underruns),(unsigned long long)atomic_load(&m->overruns),(unsigned long long)atomic_load(&m->missing_frames),(unsigned long long)atomic_load(&m->trims),(unsigned long long)atomic_load(&m->trimmed_frames),(unsigned long long)atomic_load(&m->callback_frames),(unsigned long long)atomic_load(&m->callback_nonzero),
                  nuse,nstart,nvalid,nvol);
#else
          fprintf(stderr, "[totk-audio] output level: rms %.4f peak %.4f over %.1f s, underruns %llu, overruns %llu, missing frames %llu, backlog trims %llu (%llu frames), callback frames %llu / nonzero %llu\n", sqrt(m->level_sum/(double)m->level_count),m->level_peak,
                  m->level_frames/(double)r->param.sample_rate,(unsigned long long)atomic_load(&m->underruns),(unsigned long long)atomic_load(&m->overruns),(unsigned long long)atomic_load(&m->missing_frames),(unsigned long long)atomic_load(&m->trims),(unsigned long long)atomic_load(&m->trimmed_frames),(unsigned long long)atomic_load(&m->callback_frames),(unsigned long long)atomic_load(&m->callback_nonzero));
#endif
          m->level_sum=m->level_peak=0;m->level_count=m->level_frames=0;
      } }
    capture_copy(m,out,frames);
    output_push(m, out, frames);
}

/* Device-paced mixing (audio_route.h): called by the renderer thread before each frame. Waits until the ring has room
   for one more frame below the target (prefill + one device period), woken by the consumer's reads; 1: render now on
   the device's clock. 0: use the wall clock for this frame (spatial off, TOTK_AUDIO_PACING=clock, no output, paused,
   held during the shader warm-up, or a consumer that stopped moving: a stalled or rebuilding device). */
int audio_mixer_pace(AudioRenderer *r) {
#if !AUDIO_HAS_SPATIAL
    (void)r; return 0;
#else
    Mixer *m = r ? r->mixer : NULL;
    if (!m || !m->paced || !m->pace_sem_ok) return 0;
#define PACE_OFF() (!atomic_load_explicit(&m->consumer, memory_order_seq_cst) || \
                    atomic_load_explicit(&m->transition, memory_order_seq_cst) != MIXER_TRANSITION_STEADY || \
                    !atomic_load_explicit(&m->playing, memory_order_seq_cst) || \
                    atomic_load_explicit(&g_audio_hold, memory_order_seq_cst))
    if (PACE_OFF()) { m->pace.timeouts = 0; m->pace.stalled = 0; return 0; }
    uint64_t period = atomic_load(&m->period), frame = (uint64_t)m->frame;
    uint64_t prefill_req = frame * (uint64_t)prefill_blocks();
    uint64_t prefill_cap = mixer_prefill_cap(m, period);
    if (prefill_req > prefill_cap) prefill_req = prefill_cap;
    uint64_t target = audio_pace_target(prefill_req, period, frame, mixer_ring_cap(m));
    uint64_t timeout = audio_pace_timeout_ns(period, frame, m->rate);
    mach_timespec_t wait = {(unsigned)(timeout / 1000000000ull), (clock_res_t)(timeout % 1000000000ull)};
    mach_timespec_t poll = {0, 0};
    int timed_out = 0;
    for (int i = 0; i < 1024; i++) {
        AudioPaceStep step = audio_pace_step(&m->pace, atomic_load_explicit(&m->rd, memory_order_acquire), atomic_load(&m->wr), frame, target, timed_out);
        if (step == AUDIO_PACE_RENDER) return 1;
        if (step == AUDIO_PACE_CLOCK) return 0;
        while (semaphore_timedwait(m->pace_sem, poll) == KERN_SUCCESS) {}
        atomic_store_explicit(&m->pace_waiting, 1, memory_order_seq_cst);
        if (PACE_OFF()) {
            atomic_store_explicit(&m->pace_waiting, 0, memory_order_seq_cst);
            while (semaphore_timedwait(m->pace_sem, poll) == KERN_SUCCESS) {}
            m->pace.timeouts = 0; m->pace.stalled = 0;
            return 0;
        }
        uint64_t rd2 = atomic_load_explicit(&m->rd, memory_order_seq_cst);
        if (rd2 != m->pace.last_rd || atomic_load(&m->wr) - rd2 + frame <= target) {
            atomic_store_explicit(&m->pace_waiting, 0, memory_order_seq_cst);
            while (semaphore_timedwait(m->pace_sem, poll) == KERN_SUCCESS) {}
            timed_out = 0;
            continue;
        }
        timed_out = semaphore_timedwait(m->pace_sem, wait) == KERN_OPERATION_TIMED_OUT;
        atomic_store_explicit(&m->pace_waiting, 0, memory_order_seq_cst);
        if (PACE_OFF()) {
            while (semaphore_timedwait(m->pace_sem, poll) == KERN_SUCCESS) {}
            m->pace.timeouts = 0; m->pace.stalled = 0;
            return 0;
        }
    }
#undef PACE_OFF
    return 0;
#endif
}

/* Probe hook: the latest mixed frames. */
int audio_mixer_read(AudioRenderer *r, float *out, int frames) {
    Mixer *m = r->mixer; uint64_t wr = atomic_load(&m->wr); if ((uint64_t)frames > wr || frames > RING_FRAMES) return 0;
    int ch = m->channels ? m->channels : 2;
    for (int i = 0; i < frames; i++) {
        uint64_t k = (wr - (uint64_t)frames + (uint64_t)i) % RING_FRAMES;
        for (int c = 0; c < ch; c++) out[ch * i + c] = m->ring[ch * k + c];
    }
    return frames;
}

int audio_mixer_channels(AudioRenderer *r) {
    Mixer *m = r ? r->mixer : NULL;
    return m && m->channels ? m->channels : 2;
}

/* ---------- IAudioDevice: audio output device ---------- */
static const char device_name[] = "AudioTvOutput";
static void put_name(const IpcBuffer *b, IpcResponse *rs, int pointer) {
    if (!b->size) return;
    char *dst = ipc_guest(b->addr, b->size); size_t n = b->size < sizeof device_name ? b->size : sizeof device_name;
    memset(dst, 0, b->size); memcpy(dst, device_name, n);
    if (pointer) rs->xout[rs->nxout++] = (IpcBuffer){b->addr, b->size, b->index};
}
static IpcBuffer out_buffer(const IpcRequest *rq, int *pointer) {
    *pointer = !(rq->nb && rq->b[0].size) && rq->nc && rq->c[0].size;
    return *pointer ? rq->c[0] : rq->nb ? rq->b[0] : (IpcBuffer){0};
}
void audio_device_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    int pointer;
#if defined(GAME_FEFW)
    { static unsigned seen; if (seen < 24) { seen++; fprintf(stderr, "[totk-audio] IAudioDevice cmd %u (type %u, args %u bytes, %u copy in)\n", rq->cmd, rq->type, (unsigned)rq->data_size, rq->ncopy); } }
#endif
    switch (rq->cmd) {
    case 0: case 6: { IpcBuffer b = out_buffer(rq, &pointer); int32_t n = b.size >= 0x100 ? 1 : 0; if (n) put_name(&b, rs, pointer); IPC_OUT(rs, n); return; }   /* ListAudioDeviceName(Auto) */
    case 1: case 7: device_volume = IPC_ARG(rq, float, 0); return;                                    /* SetAudioDeviceOutputVolume(Auto) */
    case 2: case 8: {float volume=atomic_load(&device_volume);IPC_OUT(rs,volume);return;}             /* GetAudioDeviceOutputVolume(Auto) */
#if defined(GAME_FEFW)
    case 3: case 10: case 16: { IpcBuffer b = out_buffer(rq, &pointer); put_name(&b, rs, pointer); return; }  /* GetActiveAudioDeviceName(Auto); 16 = GetActiveAudioOutputDeviceName [SDK 20 client, vtable slot 16] */
#else
    case 3: case 10: { IpcBuffer b = out_buffer(rq, &pointer); put_name(&b, rs, pointer); return; }  /* GetActiveAudioDeviceName(Auto) */
#endif
    case 5: { int32_t n = get_active_channel_count(); IPC_OUT(rs, n);                                 /* GetActiveChannelCount */
              /* Whether the game asks again later (a device change it would follow): logged 1st, 2nd, 4th, 8th ... time. */
              static _Atomic unsigned asked; unsigned k = atomic_fetch_add(&asked, 1) + 1;
              if (!(k & (k - 1))) fprintf(stderr, "[totk-audio] the game asked the channel count (%u. time): %d\n", k, (int)n);
              return; }
#if defined(GAME_FEFW)
    case 13: { IpcBuffer b = out_buffer(rq, &pointer); put_name(&b, rs, pointer); return; }           /* GetActiveAudioOutputDeviceName [13.0.0+] */
#else
    case 13: { IpcBuffer b = out_buffer(rq, &pointer); put_name(&b, rs, pointer); return; }          /* GetActiveAudioOutputDeviceName [13.0.0+] */
#endif
    case 14: { IpcBuffer b = out_buffer(rq, &pointer); int32_t n = b.size >= 0x100 ? 1 : 0; if (n) put_name(&b, rs, pointer); IPC_OUT(rs, n); return; }   /* ListAudioOutputDeviceName [13.0.0+] */
#if defined(GAME_OOT)
    case 4: case 11: case 12: case 17: { static uint32_t ev; if (!ev) ev = runtime_event_new(); rs->copy[rs->ncopy++] = runtime_event_readable(ev); return; }   /* device change events: never signalled, the device does not change */
#elif defined(GAME_FEFW)
    /* 17 = QueryAudioDeviceSystemEvent [SDK 20 client]: FEFW's nn::audio::detail::DeviceSessionCoordinator
       sends it and attaches the returned copy handle into the game's device-notification SystemEvent
       (AttachReadableHandleToSystemEvent). Previously this slot answered a device NAME, so the guest
       attached handle 0 and every poll became a ResetSignal(0) storm that starved the audio monitor. */
    case 4: case 11: case 12: case 17: { static uint32_t ev; if (!ev) ev = runtime_event_new(); rs->copy[rs->ncopy++] = runtime_event_readable(ev); return; }   /* device change events: never signalled, the device does not change */
#else
    case 4: case 11: case 12: { static uint32_t ev; if (!ev) ev = runtime_event_new(); rs->copy[rs->ncopy++] = runtime_event_readable(ev); return; }   /* device change events: never signalled, the device does not change */
#endif
    default: ipc_unimplemented(s, rq);
    }
}
