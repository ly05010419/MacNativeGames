/* nn::audio AudioOut on the host (GAME_NS2; Pokemon Pokopia streams PCM through it beside its audio renderer). The game
   appends PCM16 buffers; once a buffer has played, it goes to the released queue and the open call's event is signalled,
   as the audout service does. Played through an AudioQueue (AudioToolbox) per AudioOut.
   Layouts, from seedds/nxnative dm/host/hle_audio.c (MIT): the front of the guest AudioOut is what the SDK's open fills and
   the game reads directly: +0 sample rate, +4 channel count, +8 sample format, +0xc state (1 started, 0 stopped); the
   host writes the first 24 bytes of an AudioOutBuffer {data, capacity, size}; AudioOutParameter {int32 sample rate,
   uint16 channel count}, 0 = 48 kHz / 2 channels. */
#include "runtime.h"
#include "audio_input.h"
#include <AudioToolbox/AudioToolbox.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void hle_signal_system_event(void *event);
#define AO_MAX 8
#define AO_RELEASED 256
#define AO_PCM16 2

typedef struct { void *data; uint64_t cap, size; } GuestBuffer;
typedef struct {
    void *guest, *event; AudioQueueRef queue; int rate, channels, started;
    pthread_mutex_t mu; void *released[AO_RELEASED]; unsigned rhead, rcount;
} AudioOut;
static AudioOut g_ao[AO_MAX];
static pthread_mutex_t g_ao_mu = PTHREAD_MUTEX_INITIALIZER;

static AudioOut *ao_of(const void *guest) {
    for (int i = 0; i < AO_MAX; i++) if (g_ao[i].guest == guest) return &g_ao[i];
    runtime_fail("AudioOut not opened by the host");
}
static void ao_played(void *user, AudioQueueRef q, AudioQueueBufferRef b) {   /* AudioQueue's thread: the buffer has played */
    AudioOut *a = user; void *guest_buffer = b->mUserData;
    AudioQueueFreeBuffer(q, b);
    pthread_mutex_lock(&a->mu);
    if (a->rcount < AO_RELEASED) { a->released[(a->rhead + a->rcount) % AO_RELEASED] = guest_buffer; a->rcount++; }
    else fprintf(stderr, "[ns2-audio] [RED] AudioOut released queue full: a buffer is lost\n");
    pthread_mutex_unlock(&a->mu);
    if (a->event) hle_signal_system_event(a->event);
}
static void init_parameter(uint8_t *p) { memset(p, 0, 8); }
static uint32_t open_out(uint8_t *guest, void *event, const uint8_t *param) {
    int32_t rate; uint16_t ch; memcpy(&rate, param, 4); memcpy(&ch, param + 4, 2);
    if (!rate) rate = 48000;
    if (!ch) ch = 2;
    if (ch != 1 && ch != 2 && ch != 6) { fprintf(stderr, "[ns2-audio] [RED] AudioOut with %u channels\n", ch); return 0x199u; }
    pthread_mutex_lock(&g_ao_mu);
    AudioOut *a = NULL; for (int i = 0; i < AO_MAX && !a; i++) if (!g_ao[i].guest) a = &g_ao[i];
    if (!a) { pthread_mutex_unlock(&g_ao_mu); runtime_fail("more than 8 AudioOuts open"); }
    memset(a, 0, sizeof *a); a->guest = guest; a->rate = rate; a->channels = ch; pthread_mutex_init(&a->mu, NULL);
    pthread_mutex_unlock(&g_ao_mu);
    AudioStreamBasicDescription f = {.mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM, .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
        .mBytesPerPacket = 2u * ch, .mFramesPerPacket = 1, .mBytesPerFrame = 2u * ch, .mChannelsPerFrame = ch, .mBitsPerChannel = 16};
    OSStatus st = AudioQueueNewOutput(&f, ao_played, a, NULL, kCFRunLoopCommonModes, 0, &a->queue);
    if (st) { fprintf(stderr, "[ns2-audio] [RED] AudioQueueNewOutput failed (%d): the AudioOut is silent\n", (int)st); a->queue = NULL; }
    if (event) { a->event = event; hle_bind_system_event(event, 0); }
    int32_t front[4] = {rate, ch, AO_PCM16, 0}; memcpy(guest, front, sizeof front);
    fprintf(stderr, "[ns2-audio] AudioOut %d Hz x%d opened%s\n", rate, ch, a->queue ? "" : " (silent)");
    return 0;
}
static uint32_t open_default(uint8_t *guest, void *event, const uint8_t *param) { return open_out(guest, event, param); }
static uint32_t open_default_noevent(uint8_t *guest, const uint8_t *param) { return open_out(guest, NULL, param); }
static uint32_t start_out(uint8_t *guest) {
    AudioOut *a = ao_of(guest); a->started = 1; int32_t s = 1; memcpy(guest + 0xc, &s, 4);
    if (a->queue) AudioQueueStart(a->queue, NULL);
    return 0;
}
static void stop_out(uint8_t *guest) {
    AudioOut *a = ao_of(guest); a->started = 0; int32_t s = 0; memcpy(guest + 0xc, &s, 4);
    if (a->queue) AudioQueueStop(a->queue, true);   /* immediate: queued buffers come back through ao_played */
}
static void close_out(uint8_t *guest) {
    AudioOut *a = ao_of(guest);
    if (a->queue) { AudioQueueStop(a->queue, true); AudioQueueDispose(a->queue, true); }
    pthread_mutex_lock(&g_ao_mu); a->guest = NULL; pthread_mutex_unlock(&g_ao_mu);
    int32_t s = 0; memcpy(guest + 0xc, &s, 4);
}
static void set_buffer_info(GuestBuffer *b, void *data, uint64_t cap, uint64_t size) { b->data = data; b->cap = cap; b->size = size; }
static void *buffer_data(const GuestBuffer *b) { return b->data; }
static uint64_t buffer_size(const GuestBuffer *b) { return b->size; }
static uint32_t append_buffer(uint8_t *guest, GuestBuffer *b) {
    AudioOut *a = ao_of(guest);
    AudioQueueBufferRef qb = NULL;
    if (!a->queue || !b->size || AudioQueueAllocateBuffer(a->queue, (UInt32)b->size, &qb)) {   /* silent: released at once */
        pthread_mutex_lock(&a->mu);
        if (a->rcount < AO_RELEASED) { a->released[(a->rhead + a->rcount) % AO_RELEASED] = b; a->rcount++; }
        pthread_mutex_unlock(&a->mu);
        if (a->event) hle_signal_system_event(a->event);
        return 0;
    }
    memcpy(qb->mAudioData, b->data, b->size); qb->mAudioDataByteSize = (UInt32)b->size; qb->mUserData = b;
    if (AudioQueueEnqueueBuffer(a->queue, qb, 0, NULL)) { AudioQueueFreeBuffer(a->queue, qb); return 0x199u; }
    return 0;
}
static void *released_buffer(uint8_t *guest) {
    AudioOut *a = ao_of(guest); void *b = NULL;
    pthread_mutex_lock(&a->mu);
    if (a->rcount) { b = a->released[a->rhead]; a->rhead = (a->rhead + 1) % AO_RELEASED; a->rcount--; }
    pthread_mutex_unlock(&a->mu);
    return b;
}
static int sample_rate(const uint8_t *guest) { int32_t v; memcpy(&v, guest, 4); return v; }
static int channel_count(const uint8_t *guest) { int32_t v; memcpy(&v, guest + 4, 4); return v; }
static int sample_format(const uint8_t *guest) { int32_t v; memcpy(&v, guest + 8, 4); return v; }

/* The game's microphone (audio_input.h; the Mac only, off unless OOT_MIC=1, user 2026-11-20). The Legend of Zelda: Ocarina
   of Time lists the virtual input devices when its audio starts and opens its two microphone streams only when one is
   listed (seedds/nxnative docs/reference/audio.md, PR #1822, MIT); its "Ocarina Mic Input" option then plays the ocarina
   from what they capture. With the microphone off nothing is listed and every open fails, as before.
   The SDK forwards these calls to the stream's Impl pointer, null for a stream the host opened or one that never opened, and
   the Impl's first read is [Impl+0x340]; only GetInputStreamState answers a null Impl itself. The game purges its streams
   when they are not started (main+0x336ee7c, when a song is played; nxnative issue 1525, pull request 1527) and reads their
   statistics each update. So every input stream call the game imports (main.patched.bin: the eleven below) answers here,
   keyed by the guest object, which is never written. */
#define INPUT_STREAM_CLOSED 0
#define INPUT_STREAM_UNAVAILABLE 0x199u   /* the failure open_out returns */
typedef struct { int64_t value[3]; } InputStreamStatistics;   /* returned through x8: InputStreamImpl::GetStatistics zeroes 24 bytes */
typedef struct { int32_t format, channels, rate; } InputStreamFormat;   /* nn::audio::StreamFormat, 12 bytes */
#define INPUT_STREAMS 8
static struct { const void *guest; dm_audio_input_stream *stream; } g_input_streams[INPUT_STREAMS];
static pthread_mutex_t g_input_streams_mu = PTHREAD_MUTEX_INITIALIZER;
static dm_audio_input_stream *input_stream_of(const void *guest) {
    dm_audio_input_stream *s = NULL;
    pthread_mutex_lock(&g_input_streams_mu);
    for (int i = 0; i < INPUT_STREAMS && guest; i++) if (g_input_streams[i].guest == guest) { s = g_input_streams[i].stream; break; }
    pthread_mutex_unlock(&g_input_streams_mu);
    return s;
}
static int list_virtual_input(void *names, int capacity) {
    static _Atomic int calls;
    int n = atomic_fetch_add(&calls, 1) + 1;
    if (!names || capacity <= 0 || !dm_audio_input_available()) {
        if (n <= 4) fprintf(stderr, "[ns2-audio] audio input: ListVirtualInputDevices (call %d): none (the microphone is off: OOT_MIC=%s)\n", n, getenv("OOT_MIC") ?: "unset");
        return 0;
    }
    dm_audio_input_device_name(names);
    if (n <= 4) fprintf(stderr, "[ns2-audio] audio input: ListVirtualInputDevices (call %d): 1 device\n", n);
    return 1;
}
static void raw_input_device(char *name) {
    if (!name) return;
    if (dm_audio_input_available()) dm_audio_input_device_name(name);
    else memset(name, 0, DM_AUDIO_INPUT_NAME_SIZE);
}
static uint32_t input_open(void *stream, void *buffer, size_t size, const void *device, const void *format, int frames) {
    (void)buffer; (void)size;
    if (!stream || !device || !format || strncmp(device, DM_AUDIO_INPUT_DEVICE, sizeof DM_AUDIO_INPUT_DEVICE) || input_stream_of(stream)) return INPUT_STREAM_UNAVAILABLE;
    InputStreamFormat f; memcpy(&f, format, sizeof f);
    dm_audio_input_stream *s = dm_audio_input_open(f.format, f.channels, f.rate, frames);
    int slot = -1;
    pthread_mutex_lock(&g_input_streams_mu);
    for (int i = 0; s && i < INPUT_STREAMS; i++) if (!g_input_streams[i].guest) { g_input_streams[i].guest = stream; g_input_streams[i].stream = s; slot = i; break; }
    pthread_mutex_unlock(&g_input_streams_mu);
    if (s && slot < 0) { dm_audio_input_close(s); s = NULL; }
    fprintf(stderr, "[ns2-audio] audio input: OpenInputStream %s (format %d, %d channel(s), %d Hz, %d frames)\n", s ? "accepted" : "failed", f.format, f.channels, f.rate, frames);
    return s ? 0 : INPUT_STREAM_UNAVAILABLE;
}
static uint32_t input_start(void *stream) {
    dm_audio_input_stream *s = input_stream_of(stream);
    int r = s ? dm_audio_input_start(s) : -1;
    if (s) fprintf(stderr, "[ns2-audio] audio input: StartInputStream %s\n", r ? "failed: no capture" : "started");
    return r ? INPUT_STREAM_UNAVAILABLE : 0;
}
static void input_stop(void *stream) { dm_audio_input_stop(input_stream_of(stream)); }
static void input_close(void *stream) {
    dm_audio_input_stream *s = NULL;
    pthread_mutex_lock(&g_input_streams_mu);
    for (int i = 0; i < INPUT_STREAMS && stream; i++) if (g_input_streams[i].guest == stream) { s = g_input_streams[i].stream; g_input_streams[i].guest = NULL; g_input_streams[i].stream = NULL; break; }
    pthread_mutex_unlock(&g_input_streams_mu);
    if (s) dm_audio_input_close(s);
}
static void input_purge(void *stream) { dm_audio_input_purge(input_stream_of(stream)); }
static int input_read(void *stream, void *buffer, int frames) { return dm_audio_input_read(input_stream_of(stream), buffer, frames); }
static int input_state(const void *stream) { return dm_audio_input_state(input_stream_of(stream)); }
static InputStreamStatistics input_statistics(void *stream, _Bool reset) { (void)stream; (void)reset; return (InputStreamStatistics){{0, 0, 0}}; }
static int input_filled(const void *stream) { return dm_audio_input_filled(input_stream_of(stream)); }

/* OutputStream is the SDK 20/21 virtual-device path (used by Cyberpunk 2077 / Wwise via
   GetDefaultVirtualOutputDevice -> OpenOutputStream). Plays PCM16 or PCM Float32 (format 5)
   through an AudioQueue per stream, drains queued frame counts as blocks complete, signals
   the stream's event on completion, and returns the frame count written from WriteOutputStream. */
#define VDEV_NAME 0x100
#define OS_MAX 8
#define OS_MAX_BLKS 63
#define OS_FMT_PCM16 2
#define OS_FMT_FLOAT 5
static const char VDEV_OUT[] = "AudioVirtualOutput";
typedef struct {
    void *guest, *event;
    AudioQueueRef queue;
    int rate, channels, fmt, cap, queued, nblk, started;
    float gain;
    uint64_t frames_written, nonzero_blocks, off_last_ns;
    pthread_mutex_t mu;
} OutStream;
static OutStream g_os[OS_MAX];
static pthread_mutex_t g_os_mu = PTHREAD_MUTEX_INITIALIZER;
static int os_audio_off(void) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_AUDIO_OFF"); off = e && atoi(e) != 0; }
    return off;
}
static void os_off_drain_locked(OutStream *o) {
    if (o->queue || !o->started || o->queued <= 0) return;
    uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (!o->off_last_ns) { o->off_last_ns = now; return; }
    uint64_t dt_ns = now - o->off_last_ns;
    int drained = (int)((dt_ns * (uint64_t)o->rate) / 1000000000ull);
    if (drained > 0) {
        o->queued -= drained;
        if (o->queued < 0) o->queued = 0;
        o->off_last_ns = now;
        if (o->event) hle_signal_system_event(o->event);
    }
}
static void os_played(void *user, AudioQueueRef q, AudioQueueBufferRef b) {
    OutStream *o = user;
    int frames = (int)(intptr_t)b->mUserData;
    AudioQueueFreeBuffer(q, b);
    pthread_mutex_lock(&o->mu);
    o->queued -= frames;
    if (o->queued < 0) o->queued = 0;
    if (o->nblk > 0) o->nblk--;
    pthread_mutex_unlock(&o->mu);
    if (o->event) hle_signal_system_event(o->event);
}
static void default_virtual_output(char *name) {
    if (!name) runtime_fail("virtual output device name");
    memset(name, 0, VDEV_NAME);
    strlcpy(name, VDEV_OUT, VDEV_NAME);
    fprintf(stderr, "[ns2-audio] default virtual output %s\n", VDEV_OUT);
}
static OutStream *os_of(const void *guest) {
    for (int i = 0; i < OS_MAX; i++) if (g_os[i].guest == guest) return &g_os[i];
    fprintf(stderr, "[ns2-audio] OutputStream %p was not opened (host caller %p)\n", guest, __builtin_return_address(0));
    runtime_fail("OutputStream not opened by the host");
}
static uint32_t open_output_stream(void *guest, void *event, void *buf, uint64_t size, const char *dev, const int32_t *fmt, int frames, int threshold, uint32_t flags) {
    (void)buf; (void)size; (void)threshold; (void)flags;
    int fmt_id = fmt ? fmt[0] : OS_FMT_PCM16;
    int ch = fmt && fmt[1] ? fmt[1] : 2;
    int rate = fmt && fmt[2] ? fmt[2] : 48000;
    if (fmt_id != OS_FMT_PCM16 && fmt_id != OS_FMT_FLOAT) {
        fprintf(stderr, "[ns2-audio] [RED] OutputStream unsupported sample format %d\n", fmt_id);
        return 0x199u;
    }
    if (ch <= 0 || ch > 6 || rate <= 0) {
        fprintf(stderr, "[ns2-audio] [RED] OutputStream unsupported config %d Hz x%d\n", rate, ch);
        return 0x199u;
    }
    pthread_mutex_lock(&g_os_mu);
    OutStream *o = NULL; for (int i = 0; i < OS_MAX && !o; i++) if (!g_os[i].guest) o = &g_os[i];
    if (!o) { pthread_mutex_unlock(&g_os_mu); runtime_fail("more than 8 OutputStreams"); }
    memset(o, 0, sizeof *o);
    o->guest = guest; o->event = event; o->rate = rate; o->channels = ch;
    o->fmt = fmt_id; o->cap = frames > 0 ? frames : 2048; o->gain = 1.0f;
    pthread_mutex_init(&o->mu, NULL);
    pthread_mutex_unlock(&g_os_mu);
    if (!os_audio_off()) {
        AudioStreamBasicDescription f = {
            .mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM,
            .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            .mBytesPerPacket = 2u * (UInt32)ch, .mFramesPerPacket = 1,
            .mBytesPerFrame = 2u * (UInt32)ch, .mChannelsPerFrame = (UInt32)ch, .mBitsPerChannel = 16,
        };
        OSStatus st = AudioQueueNewOutput(&f, os_played, o, NULL, kCFRunLoopCommonModes, 0, &o->queue);
        if (st) {
            fprintf(stderr, "[ns2-audio] [RED] OutputStream AudioQueueNewOutput failed (%d): silent sink\n", (int)st);
            o->queue = NULL;
        }
    }
    if (event) hle_bind_system_event(event, 0);
    fprintf(stderr, "[ns2-audio] OpenOutputStream %p %d Hz x%d format %d, %d frames, %.32s%s\n",
            guest, rate, ch, fmt_id, o->cap, dev ? dev : "", o->queue ? "" : " (silent)");
    return 0;
}
static uint32_t open_output_stream_noevent(void *guest, void *buf, uint64_t size, const char *dev, const int32_t *fmt, int frames, uint32_t flags) {
    return open_output_stream(guest, NULL, buf, size, dev, fmt, frames, 0, flags);
}
static void set_output_gain(void *guest, float gain, int64_t fade) {
    (void)fade;
    OutStream *o = os_of(guest);
    float g = gain < 0.0f ? 0.0f : gain;
    o->gain = g;
    if (o->queue) AudioQueueSetParameter(o->queue, kAudioQueueParam_Volume, g);
    fprintf(stderr, "[ns2-audio] OutputStream gain %g\n", g);
}
static uint32_t start_output_stream(void *guest) {
    OutStream *o = os_of(guest);
    pthread_mutex_lock(&o->mu);
    o->started = 1;
    o->off_last_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_unlock(&o->mu);
    if (o->queue) AudioQueueStart(o->queue, NULL);
    if (o->event) hle_signal_system_event(o->event);
    fprintf(stderr, "[ns2-audio] OutputStream started\n");
    return 0;
}
static uint32_t start_output_streams(void *const *guests, int n) {
    for (int i = 0; i < n; i++) { uint32_t r = start_output_stream(guests[i]); if (r) return r; }
    return 0;
}
static uint32_t stop_output_stream(void *guest) {
    OutStream *o = os_of(guest);
    o->started = 0;
    if (o->queue) AudioQueueStop(o->queue, true);
    return 0;
}
static uint32_t purge_output_stream(void *guest) {
    OutStream *o = os_of(guest);
    if (o->queue) AudioQueueReset(o->queue);
    pthread_mutex_lock(&o->mu);
    o->queued = 0; o->nblk = 0;
    pthread_mutex_unlock(&o->mu);
    return 0;
}
static uint32_t close_output_stream(void *guest) {
    OutStream *o = os_of(guest);
    fprintf(stderr, "[ns2-audio] CloseOutputStream %p: %llu frames written, %llu non-silent blocks\n",
            guest, (unsigned long long)o->frames_written, (unsigned long long)o->nonzero_blocks);
    AudioQueueRef q = o->queue;
    o->queue = NULL;
    o->started = 0;
    if (q) { AudioQueueStop(q, true); AudioQueueDispose(q, true); }
    pthread_mutex_lock(&g_os_mu);
    o->guest = NULL;
    pthread_mutex_unlock(&g_os_mu);
    pthread_mutex_destroy(&o->mu);
    return 0;
}
static int output_stream_state(const void *guest) {
    /* 0 not open, 1 open and stopped, 2 started. A stream this host did not open reads as not open,
       which is what the SDK returns when the stream's inner pointer is null. */
    for (int i = 0; i < OS_MAX; i++) if (g_os[i].guest == guest) return g_os[i].started ? 2 : 1;
    return 0;
}
static int output_stream_free(const void *guest) {
    OutStream *o = os_of(guest);
    pthread_mutex_lock(&o->mu);
    os_off_drain_locked(o);
    int free_frames = o->nblk >= OS_MAX_BLKS ? 0 : o->cap - o->queued;
    pthread_mutex_unlock(&o->mu);
    return free_frames > 0 ? free_frames : 0;
}
static int write_output_stream(void *guest, const void *pcm, int frames) {
    OutStream *o = os_of(guest);
    if (!pcm || frames <= 0) return 0;
    pthread_mutex_lock(&o->mu);
    os_off_drain_locked(o);
    if (o->nblk >= OS_MAX_BLKS || frames > o->cap - o->queued) {
        pthread_mutex_unlock(&o->mu);
        return 0;
    }
    size_t n = (size_t)frames * (size_t)o->channels;
    int nonzero = 0;
    if (!o->queue) {
        if (o->fmt == OS_FMT_FLOAT) {
            const float *in = pcm;
            for (size_t i = 0; i < n; i++) if (in[i] != 0.0f) { nonzero = 1; break; }
        } else {
            const int16_t *in = pcm;
            for (size_t i = 0; i < n; i++) if (in[i] != 0) { nonzero = 1; break; }
        }
        o->queued += frames;
        o->frames_written += (uint64_t)frames;
        if (nonzero) o->nonzero_blocks++;
        uint64_t fw = o->frames_written, nzb = o->nonzero_blocks;
        int qd = o->queued, cap = o->cap;
        pthread_mutex_unlock(&o->mu);
        if (nonzero && (nzb == 1 || nzb % 1000 == 0))
            fprintf(stderr, "[ns2-audio] OutputStream %p (silent): %llu frames, %llu non-silent blocks (queued %d/%d)\n",
                    guest, (unsigned long long)fw, (unsigned long long)nzb, qd, cap);
        return frames;
    }
    pthread_mutex_unlock(&o->mu);
    UInt32 bytes = (UInt32)(n * sizeof(int16_t));
    AudioQueueBufferRef qb = NULL;
    if (AudioQueueAllocateBuffer(o->queue, bytes, &qb) || !qb) return 0;
    int16_t *dst = (int16_t *)qb->mAudioData;
    if (o->fmt == OS_FMT_FLOAT) {
        const float *in = pcm;
        for (size_t i = 0; i < n; i++) {
            float v = in[i] * 32767.0f;
            int16_t s = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
            dst[i] = s;
            if (s != 0) nonzero = 1;
        }
    } else {
        const int16_t *in = pcm;
        memcpy(dst, in, bytes);
        for (size_t i = 0; i < n; i++) if (in[i] != 0) { nonzero = 1; break; }
    }
    qb->mAudioDataByteSize = bytes;
    qb->mUserData = (void *)(intptr_t)frames;
    pthread_mutex_lock(&o->mu);
    o->queued += frames;
    o->nblk++;
    o->frames_written += (uint64_t)frames;
    if (nonzero) o->nonzero_blocks++;
    uint64_t fw = o->frames_written, nzb = o->nonzero_blocks;
    int qd = o->queued, cap = o->cap;
    pthread_mutex_unlock(&o->mu);
    if (AudioQueueEnqueueBuffer(o->queue, qb, 0, NULL)) {
        AudioQueueFreeBuffer(o->queue, qb);
        pthread_mutex_lock(&o->mu);
        o->queued -= frames;
        if (o->queued < 0) o->queued = 0;
        if (o->nblk > 0) o->nblk--;
        pthread_mutex_unlock(&o->mu);
        return 0;
    }
    if (nonzero && (nzb == 1 || nzb % 1000 == 0))
        fprintf(stderr, "[ns2-audio] OutputStream %p active: %llu frames written, %llu non-silent blocks (queued %d/%d)\n",
                guest, (unsigned long long)fw, (unsigned long long)nzb, qd, cap);
    return frames;
}
typedef struct { int64_t a, b, c; } OutputStreamStatistics;
static OutputStreamStatistics output_stream_statistics(void *guest, _Bool reset) {
    (void)guest; (void)reset; return (OutputStreamStatistics){0, 0, 0};
}

void *runtime_ns2_audio_out_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
        {"_ZN2nn5audio23ListVirtualInputDevicesEPNS0_15AudioDeviceNameEi", list_virtual_input},
        {"_ZN2nn5audio26GetTrueRawAudioInputDeviceEPNS0_15AudioDeviceNameE", raw_input_device},
        {"_ZN2nn5audio15OpenInputStreamEPNS0_15InputStreamTypeEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEi", input_open},
        {"_ZN2nn5audio16StartInputStreamEPNS0_15InputStreamTypeE", input_start}, {"_ZN2nn5audio15StopInputStreamEPNS0_15InputStreamTypeE", input_stop},
        {"_ZN2nn5audio16CloseInputStreamEPNS0_15InputStreamTypeE", input_close}, {"_ZN2nn5audio16PurgeInputStreamEPNS0_15InputStreamTypeE", input_purge},
        {"_ZN2nn5audio15ReadInputStreamEPNS0_15InputStreamTypeEPvi", input_read}, {"_ZN2nn5audio19GetInputStreamStateEPKNS0_15InputStreamTypeE", input_state},
        {"_ZN2nn5audio24GetInputStreamStatisticsEPNS0_15InputStreamTypeEb", input_statistics},
        {"_ZN2nn5audio30GetInputStreamFilledFrameCountEPKNS0_15InputStreamTypeE", input_filled},
        {"_ZN2nn5audio27InitializeAudioOutParameterEPNS0_17AudioOutParameterE", init_parameter},
        {"_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventERKNS0_17AudioOutParameterE", open_default},
        {"_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE", open_default_noevent},
        {"_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE", start_out}, {"_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE", stop_out},
        {"_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE", close_out},
        {"_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm", set_buffer_info},
        {"_ZN2nn5audio28GetAudioOutBufferDataPointerEPKNS0_14AudioOutBufferE", buffer_data},
        {"_ZN2nn5audio25GetAudioOutBufferDataSizeEPKNS0_14AudioOutBufferE", buffer_size},
        {"_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE", append_buffer},
        {"_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE", released_buffer},
        {"_ZN2nn5audio21GetAudioOutSampleRateEPKNS0_8AudioOutE", sample_rate},
        {"_ZN2nn5audio23GetAudioOutChannelCountEPKNS0_8AudioOutE", channel_count},
        {"_ZN2nn5audio23GetAudioOutSampleFormatEPKNS0_8AudioOutE", sample_format},
        {"_ZN2nn5audio29GetDefaultVirtualOutputDeviceEPNS0_15AudioDeviceNameE", default_virtual_output},
        {"_ZN2nn5audio16OpenOutputStreamEPNS0_16OutputStreamTypeEPNS_2os11SystemEventEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEiiNS_4util10BitFlagSetILi32ENS0_16OutputStreamFlagEEE", open_output_stream},
        {"_ZN2nn5audio16OpenOutputStreamEPNS0_16OutputStreamTypeEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEiNS_4util10BitFlagSetILi32ENS0_16OutputStreamFlagEEE", open_output_stream_noevent},
        {"_ZN2nn5audio19SetOutputStreamGainEPNS0_16OutputStreamTypeEfNS_8TimeSpanE", set_output_gain},
        {"_ZN2nn5audio17StartOutputStreamEPNS0_16OutputStreamTypeE", start_output_stream},
        {"_ZN2nn5audio18StartOutputStreamsEPKPNS0_16OutputStreamTypeEi", start_output_streams},
        {"_ZN2nn5audio16StopOutputStreamEPNS0_16OutputStreamTypeE", stop_output_stream},
        {"_ZN2nn5audio17PurgeOutputStreamEPNS0_16OutputStreamTypeE", purge_output_stream},
        {"_ZN2nn5audio17CloseOutputStreamEPNS0_16OutputStreamTypeE", close_output_stream},
        {"_ZN2nn5audio20GetOutputStreamStateEPKNS0_16OutputStreamTypeE", output_stream_state},
        {"_ZN2nn5audio29GetOutputStreamFreeFrameCountEPKNS0_16OutputStreamTypeE", output_stream_free},
        {"_ZN2nn5audio17WriteOutputStreamEPNS0_16OutputStreamTypeEPKvi", write_output_stream},
        {"_ZN2nn5audio25GetOutputStreamStatisticsEPNS0_16OutputStreamTypeEb", output_stream_statistics},
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) {
        if (strstr(name, "InputStream")) fprintf(stderr, "[ns2-audio] import answered by the host: %s\n", name);
        return map[i].fn;
    }
    return NULL;
}

_Static_assert(sizeof(InputStreamStatistics) == 24, "the 24 bytes the SDK's GetStatistics zeroes through x8");
/* Calls the statistics hook as the game does, with the destination in x8, whatever C type the hook is declared with. */
static void input_statistics_through_x8(void *hook, void *stream, int64_t *destination) {
    __asm__ volatile("mov x0, %[stream]\n\tmov w1, #1\n\tmov x8, %[destination]\n\tblr %[hook]"
        : : [stream] "r"(stream), [destination] "r"(destination), [hook] "r"(hook)
        : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x30", "cc", "memory",
          "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31");
}
/* probe-audio: every input stream call in the table must answer for a stream that never opened, and leave it alone. The names
   are checked against the game's real imports outside this probe (main-inventory.json) and by the "import answered" log lines. */
static void *input_stream_hook(const char *mangled) {
    void *fn = runtime_ns2_audio_out_override(mangled);
    if (!fn) { fprintf(stderr, "[ns2-audio] no hook for %s\n", mangled); runtime_fail("input stream probe: a listed call has no hook"); }
    return fn;
}
int runtime_ns2_input_stream_probe(void) {
    uint8_t stream[64] = {0}, blank[64] = {0}, pcm[16], pcm_before[16];
    memset(pcm, 0x5a, sizeof pcm); memcpy(pcm_before, pcm, sizeof pcm);
    uint32_t (*open_stream)(void *, void *, size_t, const void *, const void *, int) = input_stream_hook("_ZN2nn5audio15OpenInputStreamEPNS0_15InputStreamTypeEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEi");
    uint32_t (*start)(void *) = input_stream_hook("_ZN2nn5audio16StartInputStreamEPNS0_15InputStreamTypeE");
    void (*stop)(void *) = input_stream_hook("_ZN2nn5audio15StopInputStreamEPNS0_15InputStreamTypeE");
    void (*close_stream)(void *) = input_stream_hook("_ZN2nn5audio16CloseInputStreamEPNS0_15InputStreamTypeE");
    void (*purge)(void *) = input_stream_hook("_ZN2nn5audio16PurgeInputStreamEPNS0_15InputStreamTypeE");
    int (*read_stream)(void *, void *, int) = input_stream_hook("_ZN2nn5audio15ReadInputStreamEPNS0_15InputStreamTypeEPvi");
    int (*state)(const void *) = input_stream_hook("_ZN2nn5audio19GetInputStreamStateEPKNS0_15InputStreamTypeE");
    void *statistics = input_stream_hook("_ZN2nn5audio24GetInputStreamStatisticsEPNS0_15InputStreamTypeEb");
    int (*filled)(const void *) = input_stream_hook("_ZN2nn5audio30GetInputStreamFilledFrameCountEPKNS0_15InputStreamTypeE");
    int (*list)(void *, int) = input_stream_hook("_ZN2nn5audio23ListVirtualInputDevicesEPNS0_15AudioDeviceNameEi");
    void (*raw)(char *) = input_stream_hook("_ZN2nn5audio26GetTrueRawAudioInputDeviceEPNS0_15AudioDeviceNameE");
    int checked = 11;
    uint8_t device[32] = {0}, format[12] = {0};
    char names[DM_AUDIO_INPUT_NAME_SIZE];
    /* the microphone off (the default): nothing listed, every open fails, the guest object untouched */
    char *mic = getenv("OOT_MIC") ? strdup(getenv("OOT_MIC")) : NULL, *feed = getenv("OOT_MIC_FILE") ? strdup(getenv("OOT_MIC_FILE")) : NULL;
    unsetenv("OOT_MIC"); unsetenv("OOT_MIC_FILE");
    #define INPUT_STREAM_CHECK(ok, what) do { if (!(ok)) runtime_fail("input stream probe: " what); checked++; } while (0)
    memset(names, 0x5a, sizeof names);
    INPUT_STREAM_CHECK(list(names, 1) == 0, "no device is listed with the microphone off");
    raw(names); INPUT_STREAM_CHECK(!names[0], "no raw input device with the microphone off");
    INPUT_STREAM_CHECK(open_stream(stream, pcm, sizeof pcm, device, format, 16) != 0, "Open must fail without a microphone");
    INPUT_STREAM_CHECK(start(stream) != 0, "Start must fail on a stream that never opened");
    INPUT_STREAM_CHECK(state(stream) == INPUT_STREAM_CLOSED, "the state of a stream that never opened is closed");
    purge(stream); stop(stream); close_stream(stream);
    INPUT_STREAM_CHECK(read_stream(stream, pcm, 16) == 0, "Read returns no frames");
    INPUT_STREAM_CHECK(!memcmp(pcm, pcm_before, sizeof pcm), "Read must not write the buffer");
    INPUT_STREAM_CHECK(filled(stream) == 0, "no frames captured");
    int64_t through_x8[4] = {-1, -1, -1, 0x1234};
    input_statistics_through_x8(statistics, stream, through_x8);
    INPUT_STREAM_CHECK(!through_x8[0] && !through_x8[1] && !through_x8[2], "the statistics are zero in the destination x8 names");
    INPUT_STREAM_CHECK(through_x8[3] == 0x1234, "the statistics are 24 bytes, no more");
    INPUT_STREAM_CHECK(!memcmp(stream, blank, sizeof stream), "the guest stream object must be left alone");
#if TARGET_OS_OSX
    /* the microphone on, fed a 440 Hz tone (OOT_MIC_FILE, audio_input_mac.m) instead of a device: one device listed, the
       game's format opens, a started stream fills and reads back the tone, a stopped one reads nothing, a closed one is gone */
    setenv("OOT_MIC", "1", 1); setenv("OOT_MIC_FILE", "tone:440", 1);
    INPUT_STREAM_CHECK(list(names, 1) == 1 && !strcmp(names, DM_AUDIO_INPUT_DEVICE), "one device, AudioVirtualInput, with the microphone on");
    InputStreamFormat game_format = {DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE};
    INPUT_STREAM_CHECK(open_stream(stream, NULL, 0, names, &game_format, 4800) == 0, "Open succeeds on the listed device in the game's format");
    INPUT_STREAM_CHECK(open_stream(stream, NULL, 0, names, &game_format, 4800) != 0, "a stream object opens once");
    InputStreamFormat other = {DM_AUDIO_INPUT_PCM16, 2, DM_AUDIO_INPUT_RATE};
    uint8_t stream2[64] = {0};
    INPUT_STREAM_CHECK(open_stream(stream2, NULL, 0, names, &other, 4800) != 0, "only 48 kHz mono PCM16 opens");
    INPUT_STREAM_CHECK(start(stream) == 0 && state(stream) == 2, "Start captures: the state is started");
    int got = 0;
    for (int i = 0; i < 100 && (got = filled(stream)) < 960; i++) usleep(10000);
    INPUT_STREAM_CHECK(got >= 960, "a started stream fills from the feed within a second");
    int16_t tone[960]; int n = read_stream(stream, tone, 960), peak = 0, crossings = 0;
    for (int i = 0; i < n; i++) { int a = tone[i] < 0 ? -tone[i] : tone[i]; if (a > peak) peak = a; if (i && (tone[i - 1] < 0) != (tone[i] < 0)) crossings++; }
    INPUT_STREAM_CHECK(n == 960, "Read returns the frames asked for");
    INPUT_STREAM_CHECK(peak > 6000 && peak < 32767, "the tone arrives with the default gain (0.1 x 4), not clipped");
    INPUT_STREAM_CHECK(crossings >= 15 && crossings <= 19, "20 ms of 440 Hz crosses zero about 17 times");
    /* the 陶笛 page's song in place of the feed: one note of 587.33 Hz (C-up), and nothing of the feed's 440 Hz meanwhile */
    static const double up[1] = {587.33};
    INPUT_STREAM_CHECK(dm_audio_input_listening() == 1, "a started stream: the game is listening");
    INPUT_STREAM_CHECK(dm_audio_input_play_notes(up, 1, 0.4, 0) == 1 && dm_audio_input_play_notes(up, 1, 0.4, 0) == -1, "a song starts, a second waits for it");
    for (int i = 0; i < 100 && !dm_audio_input_playing(); i++) usleep(1000);
    usleep(50000); purge(stream);   // the frames of the feed from before the song are gone
    for (int i = 0; i < 100 && filled(stream) < 960; i++) usleep(10000);
    n = read_stream(stream, tone, 960); crossings = 0;
    for (int i = 1; i < n; i++) if ((tone[i - 1] < 0) != (tone[i] < 0)) crossings++;
    INPUT_STREAM_CHECK(n == 960 && crossings >= 21 && crossings <= 26, "20 ms of the song's 587 Hz crosses zero about 23 times, not the feed's 17");
    for (int i = 0; i < 200 && dm_audio_input_playing(); i++) usleep(10000);
    INPUT_STREAM_CHECK(!dm_audio_input_playing(), "the song ends by itself (0.4 s and half a second of silence)");
    stop(stream);
    INPUT_STREAM_CHECK(dm_audio_input_play_notes(up, 1, 0.4, 0) == 0, "no song while the game is not listening");
    INPUT_STREAM_CHECK(state(stream) == 1 && filled(stream) == 0 && read_stream(stream, tone, 16) == 0, "a stopped stream reads nothing");
    close_stream(stream);
    INPUT_STREAM_CHECK(state(stream) == INPUT_STREAM_CLOSED && start(stream) != 0, "a closed stream is gone");
    INPUT_STREAM_CHECK(!memcmp(stream, blank, sizeof stream), "the guest stream object is still left alone");
#endif
    if (mic) setenv("OOT_MIC", mic, 1); else unsetenv("OOT_MIC");
    if (feed) setenv("OOT_MIC_FILE", feed, 1); else unsetenv("OOT_MIC_FILE");
    free(mic); free(feed);
    #undef INPUT_STREAM_CHECK
    return checked;
}
