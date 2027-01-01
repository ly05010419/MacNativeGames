/* The headphone route of spatial audio (macOS; audio_route.h): the mixer's 5.1 float mix through
   AVSampleBufferAudioRenderer + AVSampleBufferRenderSynchronizer. A Core Audio unit is not eligible for the system's
   Spatial Audio; this renderer is, for multichannel audio with a channel layout (WWDC21 10265; nxnative issue #2650 measured it
   with TotK on AirPods Pro: positions right, head tracking, the Sound menu active). No entitlement is needed.

   A feeder thread (not the real-time thread) keeps the renderer ahead of the synchronizer's clock by the effective lead
   (TOTK_SPATIAL_LEAD_MS in [60, 500] when explicitly set; otherwise computed dynamically from the default CoreAudio
   output device's HAL latency via audio_spatial_effective_lead_ms, e.g. 150 ms for wired headphones and ~230 ms for
   AirPods): it reads 5-ms blocks from the mixer's ring (the read callback zero-fills an underrun, so the timeline never
   breaks), wraps each in a CMSampleBuffer with the MPEG 5.1 A layout (L R C LFE Ls Rs = the Switch's FL FR C LFE RL RR)
   and enqueues it. On an automatic flush (e.g., toggling Spatial Audio Off / Fixed / Head Tracked in macOS Control
   Center) macOS can leave a reused renderer+synchronizer silent even while status stays Rendering, so both renderer and
   synchronizer are torn down and rebuilt cleanly after a brief burst debounce. A late feeder advances timestamps without
   re-anchoring (re-anchoring made start-up unlistenable in #2650). The renderer follows the default output device by
   itself (audioOutputDeviceUniqueID nil), and audio_system_spatial_device_changed() refreshes leadFrames on device
   hot-switches within the system-spatial route. */
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
#import <AVFoundation/AVFoundation.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreMedia/CoreMedia.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_route.h"
#include "audio_spatial.h"

#define FLUSH_DEBOUNCE_NS 20000000ull    /* 20 ms settle window to coalesce rapid Control Center toggles */
#define FLUSH_MAX_WAIT_NS 80000000ull    /* 80 ms cap so continuous flush storms still trigger a rebuild */

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

#ifdef AUDIO_SPATIAL_TEST
static Class g_test_renderer_class, g_test_sync_class;
static int g_test_device_latency_override;
static double g_test_device_latency_ms;
static pthread_mutex_t g_test_mu = PTHREAD_MUTEX_INITIALIZER;
void audio_system_spatial_test_set_classes(Class renderer_cls, Class sync_cls) {
    g_test_renderer_class = renderer_cls;
    g_test_sync_class = sync_cls;
}
void audio_system_spatial_test_set_device_latency_ms(double ms) {
    pthread_mutex_lock(&g_test_mu);
    g_test_device_latency_ms = ms;
    g_test_device_latency_override = 1;
    pthread_mutex_unlock(&g_test_mu);
}
#endif

@interface TOTKSystemSpatial : NSObject {
@public
    AVSampleBufferAudioRenderer *renderer;
    AVSampleBufferRenderSynchronizer *sync;
    id flushObserver;
    CMAudioFormatDescriptionRef format;
    int rate, channels; unsigned block;
    int explicitLeadMs, leadMs;
    int64_t leadFrames;
    double devLatMs;
    float gain;
    AudioSpatialRead read; AudioSpatialFailed on_fail; void *ctx;
    float *buf;
    int64_t enqueued;                  /* frames enqueued so far = the next block's timestamp, in frames */
    int priming;                       /* 1 after start_renderer until the first real block is read */
    _Atomic int stop, flushed, deviceChanged, gaveUp;
    _Atomic uint64_t flushTimeNs;
    pthread_t thread; int threadStarted;
    unsigned consecutiveFailures;
    unsigned long long late, flushes, failures, blocks;
}
@end
static void clear_flush_observer(TOTKSystemSpatial *s) {
    id obs = s->flushObserver;
    s->flushObserver = nil;
    if (obs) [NSNotificationCenter.defaultCenter removeObserver:obs];
}
static void stop_renderer(TOTKSystemSpatial *s) {
    clear_flush_observer(s);
#ifdef AUDIO_SPATIAL_TEST
    pthread_mutex_lock(&g_test_mu);
#endif
    AVSampleBufferRenderSynchronizer *old_sync = s->sync;
    AVSampleBufferAudioRenderer *old_renderer = s->renderer;
    s->renderer = nil;
    s->sync = nil;
#ifdef AUDIO_SPATIAL_TEST
    pthread_mutex_unlock(&g_test_mu);
#endif
    if (old_sync) [old_sync setRate:0];
    if (old_renderer) {
        [old_renderer flush];
        if (old_sync) [old_sync removeRenderer:old_renderer atTime:kCMTimeInvalid completionHandler:nil];
    }
}
@implementation TOTKSystemSpatial
- (void)dealloc {
    clear_flush_observer(self);
    if (format) { CFRelease(format); format = NULL; }
    free(buf); buf = NULL;
}
@end

#ifdef AUDIO_SPATIAL_TEST
void *audio_system_spatial_test_renderer(void *handle) {
    if (!handle) return NULL;
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)handle;
    pthread_mutex_lock(&g_test_mu);
    id r = s->renderer;
    pthread_mutex_unlock(&g_test_mu);
    return (void *)CFBridgingRetain(r);
}
void *audio_system_spatial_test_sync(void *handle) {
    if (!handle) return NULL;
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)handle;
    pthread_mutex_lock(&g_test_mu);
    id sy = s->sync;
    pthread_mutex_unlock(&g_test_mu);
    return (void *)CFBridgingRetain(sy);
}
void audio_system_spatial_test_stats(void *handle, unsigned long long *flushes, unsigned long long *failures,
                                     unsigned *consecutive_failures) {
    if (!handle) return;
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)handle;
    pthread_mutex_lock(&g_test_mu);
    if (flushes) *flushes = s->flushes;
    if (failures) *failures = s->failures;
    if (consecutive_failures) *consecutive_failures = s->consecutiveFailures;
    pthread_mutex_unlock(&g_test_mu);
}
void audio_system_spatial_test_lead(void *handle, int *lead_ms, int64_t *lead_frames, double *dev_lat_ms) {
    if (!handle) return;
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)handle;
    pthread_mutex_lock(&g_test_mu);
    if (lead_ms) *lead_ms = s->leadMs;
    if (lead_frames) *lead_frames = s->leadFrames;
    if (dev_lat_ms) *dev_lat_ms = s->devLatMs;
    pthread_mutex_unlock(&g_test_mu);
}
#endif

static int spatial_hal_get(AudioObjectID o, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope, void *data, UInt32 size) {
    AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain};
    UInt32 n = size;
    return AudioObjectGetPropertyData(o, &a, 0, NULL, &n, data) == noErr && n == size;
}

static double query_default_device_latency_ms(int fallback_rate) {
#ifdef AUDIO_SPATIAL_TEST
    pthread_mutex_lock(&g_test_mu);
    int use_mock = g_test_device_latency_override;
    double mock_ms = g_test_device_latency_ms;
    pthread_mutex_unlock(&g_test_mu);
    if (use_mock) return mock_ms;
#endif
    AudioObjectID dev = 0;
    if (!spatial_hal_get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice,
                         kAudioObjectPropertyScopeGlobal, &dev, sizeof dev) || !dev)
        return 0.0;
    UInt32 lat = 0, safety = 0;
    (void)spatial_hal_get(dev, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput, &lat, sizeof lat);
    (void)spatial_hal_get(dev, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput, &safety, sizeof safety);
    Float64 sr = 0.0;
    if (!spatial_hal_get(dev, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, &sr, sizeof sr) || !(sr > 0.0)) {
        if (!spatial_hal_get(dev, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeOutput, &sr, sizeof sr) || !(sr > 0.0))
            sr = (Float64)fallback_rate;
    }
    return audio_spatial_device_latency_ms(lat, safety, (double)sr);
}

static void compute_lead(TOTKSystemSpatial *s, int *out_lead_ms, int64_t *out_lead_frames, double *out_dev_lat_ms) {
    double dev_lat_ms = query_default_device_latency_ms(s->rate);
    int lead_ms = audio_spatial_effective_lead_ms(s->explicitLeadMs, dev_lat_ms);
    int64_t lead_frames = (int64_t)s->rate * lead_ms / 1000;
    if (lead_frames < (int64_t)s->block) lead_frames = (int64_t)s->block;
    if (out_lead_ms) *out_lead_ms = lead_ms;
    if (out_lead_frames) *out_lead_frames = lead_frames;
    if (out_dev_lat_ms) *out_dev_lat_ms = dev_lat_ms;
}

int audio_system_spatial_available(void) {
#ifdef AUDIO_SPATIAL_TEST
    if (g_test_renderer_class) return 1;
#endif
    if (@available(macOS 12.0, *)) return NSClassFromString(@"AVSampleBufferAudioRenderer") != nil;
    return 0;
}

static int enqueue_block(TOTKSystemSpatial *s, const float *data, unsigned frames) {
    size_t bytes = (size_t)frames * (size_t)s->channels * sizeof(float);
    CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
    OSStatus err = CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, NULL, bytes, kCFAllocatorDefault, NULL, 0, bytes,
                                                      kCMBlockBufferAssureMemoryNowFlag, &block);
    if (!err) err = CMBlockBufferReplaceDataBytes(data, block, 0, bytes);
    if (!err) err = CMAudioSampleBufferCreateReadyWithPacketDescriptions(kCFAllocatorDefault, block, s->format, (CMItemCount)frames,
                                                                         CMTimeMake(s->enqueued, s->rate), NULL, &sample);
    if (!err) { [s->renderer enqueueSampleBuffer:sample]; s->enqueued += frames; s->blocks++; }
    if (sample) CFRelease(sample);
    if (block) CFRelease(block);
    return err == noErr;
}
static int64_t clock_frames(TOTKSystemSpatial *s) {
    CMTime t = [s->sync currentTime];
    if (!CMTIME_IS_NUMERIC(t)) return 0;
    return (int64_t)(CMTimeGetSeconds(t) * s->rate);
}
/* (Re)creates BOTH the synchronizer and renderer and anchors at 0 after one lead of silence: at start-up, after an
   automatic flush (Control Center Spatial Audio mode toggle), after a device hot-switch requiring a larger lead, and
   after the renderer fails. */
static int start_renderer(TOTKSystemSpatial *s) {
    stop_renderer(s);
    atomic_store_explicit(&s->flushed, 0, memory_order_relaxed);
    atomic_store_explicit(&s->deviceChanged, 0, memory_order_relaxed);
    int lead_ms = 0; int64_t lead_frames = 0; double dev_lat_ms = 0.0;
    compute_lead(s, &lead_ms, &lead_frames, &dev_lat_ms);
    Class scls = [AVSampleBufferRenderSynchronizer class];
    Class rcls = [AVSampleBufferAudioRenderer class];
#ifdef AUDIO_SPATIAL_TEST
    if (g_test_sync_class) scls = g_test_sync_class;
    if (g_test_renderer_class) rcls = g_test_renderer_class;
#endif
    AVSampleBufferRenderSynchronizer *new_sync = [[scls alloc] init];
    if (!new_sync) return 0;
    AVSampleBufferAudioRenderer *new_renderer = [[rcls alloc] init];
    if (!new_renderer) return 0;
    if (@available(macOS 12.0, *)) new_renderer.allowedAudioSpatializationFormats = AVAudioSpatializationFormatMultichannel;
    [new_sync addRenderer:new_renderer];
#ifdef AUDIO_SPATIAL_TEST
    pthread_mutex_lock(&g_test_mu);
#endif
    s->sync = new_sync;
    s->renderer = new_renderer;
    s->leadMs = lead_ms;
    s->leadFrames = lead_frames;
    s->devLatMs = dev_lat_ms;
#ifdef AUDIO_SPATIAL_TEST
    pthread_mutex_unlock(&g_test_mu);
#endif
    __weak TOTKSystemSpatial *weak = s;
    s->flushObserver = [NSNotificationCenter.defaultCenter addObserverForName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
        object:s->renderer queue:nil usingBlock:^(NSNotification *note) {
            (void)note;
            TOTKSystemSpatial *strong = weak;
            if (strong) {
                atomic_store_explicit(&strong->flushTimeNs, monotonic_ns(), memory_order_relaxed);
                atomic_store_explicit(&strong->flushed, 1, memory_order_release);
            }
        }];
    s->enqueued = 0;
    s->priming = 1;
    memset(s->buf, 0, (size_t)s->block * (size_t)s->channels * sizeof(float));
    while (s->enqueued < s->leadFrames) {
        if (!enqueue_block(s, s->buf, s->block)) {
            stop_renderer(s);
            return 0;
        }
    }
    [s->sync setRate:1.0 time:kCMTimeZero];
    fprintf(stderr, "[totk-audio] spatial renderer started: lead %d ms (%lld frames, %s, devLat %.1f ms)\n",
            lead_ms, (long long)lead_frames, s->explicitLeadMs > 0 ? "explicit" : "auto", dev_lat_ms);
    return 1;
}
static void *feeder(void *p) {
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)p;
    pthread_setname_np("totk-audio-spatial");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    const struct timespec tick = {0, 2000000};   /* 2 ms */
    int gave_up = 0;
    uint64_t flush_seen_ns = 0;
    while (!atomic_load(&s->stop)) {
        @autoreleasepool {
            if (!s->renderer || !s->sync) {
                flush_seen_ns = 0;
                (void)s->read(s->ctx, s->buf, 0);
                if (!start_renderer(s)) {
#ifdef AUDIO_SPATIAL_TEST
                    pthread_mutex_lock(&g_test_mu);
#endif
                    s->failures++;
                    s->consecutiveFailures++;
                    unsigned cf = s->consecutiveFailures;
                    unsigned long long tot = s->failures;
#ifdef AUDIO_SPATIAL_TEST
                    pthread_mutex_unlock(&g_test_mu);
#endif
                    fprintf(stderr, "[totk-audio] spatial renderer rebuild failed: retrying (%u/20, %llu total)\n", cf, tot);
                    if (cf >= 20) {
                        fprintf(stderr, "[totk-audio] 【红】spatial renderer gave up after %u consecutive failures: falling back to stereo\n", cf);
                        gave_up = 1;
                        break;
                    }
                } else {
                    (void)s->read(s->ctx, s->buf, 0);
                }
            } else if (s->renderer.status == AVQueuedSampleBufferRenderingStatusFailed) {
                flush_seen_ns = 0;
#ifdef AUDIO_SPATIAL_TEST
                pthread_mutex_lock(&g_test_mu);
#endif
                s->failures++;
                s->consecutiveFailures++;
                unsigned cf = s->consecutiveFailures;
                unsigned long long tot = s->failures;
#ifdef AUDIO_SPATIAL_TEST
                pthread_mutex_unlock(&g_test_mu);
#endif
                fprintf(stderr, "[totk-audio] spatial renderer failed (%s): starting it again (%u/20, %llu total)\n",
                        s->renderer.error.localizedDescription.UTF8String ?: "?", cf, tot);
                if (cf >= 20) {
                    fprintf(stderr, "[totk-audio] 【红】spatial renderer gave up after %u consecutive failures: falling back to stereo\n", cf);
                    gave_up = 1;
                    break;
                }
                (void)s->read(s->ctx, s->buf, 0);
                if (start_renderer(s)) (void)s->read(s->ctx, s->buf, 0);
            } else if (atomic_load_explicit(&s->flushed, memory_order_acquire)) {
                uint64_t now_ns = monotonic_ns();
                if (!flush_seen_ns) flush_seen_ns = now_ns;
                uint64_t last_ns = atomic_load_explicit(&s->flushTimeNs, memory_order_acquire);
                int quiet = now_ns >= last_ns && (now_ns - last_ns) >= FLUSH_DEBOUNCE_NS;
                int expired = now_ns >= flush_seen_ns && (now_ns - flush_seen_ns) >= FLUSH_MAX_WAIT_NS;
                (void)s->read(s->ctx, s->buf, 0);
                if ((quiet || expired) && atomic_exchange_explicit(&s->flushed, 0, memory_order_acquire)) {
                    flush_seen_ns = 0;
#ifdef AUDIO_SPATIAL_TEST
                    pthread_mutex_lock(&g_test_mu);
#endif
                    s->flushes++;
                    unsigned long long fl = s->flushes;
#ifdef AUDIO_SPATIAL_TEST
                    pthread_mutex_unlock(&g_test_mu);
#endif
                    fprintf(stderr, "[totk-audio] spatial renderer flushed automatically (#%llu): rebuilding renderer\n", fl);
                    if (!start_renderer(s)) {
#ifdef AUDIO_SPATIAL_TEST
                        pthread_mutex_lock(&g_test_mu);
#endif
                        s->failures++;
                        s->consecutiveFailures++;
                        unsigned cf = s->consecutiveFailures;
                        unsigned long long tot = s->failures;
#ifdef AUDIO_SPATIAL_TEST
                        pthread_mutex_unlock(&g_test_mu);
#endif
                        fprintf(stderr, "[totk-audio] spatial renderer rebuild after flush failed (%u/20, %llu total)\n", cf, tot);
                        if (cf >= 20) {
                            fprintf(stderr, "[totk-audio] 【红】spatial renderer gave up after %u consecutive failures: falling back to stereo\n", cf);
                            gave_up = 1;
                            break;
                        }
                    } else {
                        (void)s->read(s->ctx, s->buf, 0);
                    }
                }
            } else {
                flush_seen_ns = 0;
                int rebuilt_for_device = 0;
                if (atomic_exchange_explicit(&s->deviceChanged, 0, memory_order_acquire)) {
                    int new_lead_ms = 0; int64_t new_lead_frames = 0; double new_dev_lat_ms = 0.0;
                    compute_lead(s, &new_lead_ms, &new_lead_frames, &new_dev_lat_ms);
                    int64_t old_lead_frames = s->leadFrames;
                    int old_lead_ms = s->leadMs;
                    if (new_lead_frames > old_lead_frames) {
                        rebuilt_for_device = 1;
                        fprintf(stderr, "[totk-audio] spatial output device changed: lead %d -> %d ms (devLat %.1f ms), rebuilding renderer\n",
                                old_lead_ms, new_lead_ms, new_dev_lat_ms);
                        (void)s->read(s->ctx, s->buf, 0);
                        if (!start_renderer(s)) {
#ifdef AUDIO_SPATIAL_TEST
                            pthread_mutex_lock(&g_test_mu);
#endif
                            s->failures++;
                            s->consecutiveFailures++;
                            unsigned cf = s->consecutiveFailures;
                            unsigned long long tot = s->failures;
#ifdef AUDIO_SPATIAL_TEST
                            pthread_mutex_unlock(&g_test_mu);
#endif
                            fprintf(stderr, "[totk-audio] spatial renderer rebuild after device change failed (%u/20, %llu total)\n", cf, tot);
                            if (cf >= 20) {
                                fprintf(stderr, "[totk-audio] 【红】spatial renderer gave up after %u consecutive failures: falling back to stereo\n", cf);
                                gave_up = 1;
                                break;
                            }
                        } else {
                            (void)s->read(s->ctx, s->buf, 0);
                        }
                    } else {
#ifdef AUDIO_SPATIAL_TEST
                        pthread_mutex_lock(&g_test_mu);
#endif
                        s->leadMs = new_lead_ms;
                        s->leadFrames = new_lead_frames;
                        s->devLatMs = new_dev_lat_ms;
#ifdef AUDIO_SPATIAL_TEST
                        pthread_mutex_unlock(&g_test_mu);
#endif
                        /* When lead shrinks (e.g. AirPods 230 ms -> wired 150 ms), the renderer already holds
                           old_lead - new_lead of queued audio so the feeder pauses consuming until the excess drains;
                           enter priming so the tick loop drains transition backlog smoothly with 0 trims/overruns. */
                        if (new_lead_frames < old_lead_frames) s->priming = 1;
                        fprintf(stderr, "[totk-audio] spatial output device changed: lead %d -> %d ms (%lld frames, %s, devLat %.1f ms)\n",
                                old_lead_ms, new_lead_ms, (long long)new_lead_frames, s->explicitLeadMs > 0 ? "explicit" : "auto", new_dev_lat_ms);
                    }
                }
                if (!rebuilt_for_device) {
                    int64_t now = clock_frames(s);
                    if (now > 0 && s->renderer.status == AVQueuedSampleBufferRenderingStatusRendering) {
#ifdef AUDIO_SPATIAL_TEST
                        pthread_mutex_lock(&g_test_mu);
#endif
                        s->consecutiveFailures = 0;
#ifdef AUDIO_SPATIAL_TEST
                        pthread_mutex_unlock(&g_test_mu);
#endif
                    }
                    if (s->enqueued < now) { s->late++; s->enqueued = now + s->leadFrames - s->block; }
                    int n = 0;
                    while (s->enqueued - now < s->leadFrames && s->renderer.isReadyForMoreMediaData && n++ < 64) {
                        s->priming = 0;
                        unsigned got = s->read(s->ctx, s->buf, s->block);
                        (void)got;
                        if (s->gain != 1.0f) {
                            size_t k = (size_t)s->block * (size_t)s->channels;
                            for (size_t i = 0; i < k; i++) { float x = s->buf[i] * s->gain; s->buf[i] = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x; }
                        }
                        if (!enqueue_block(s, s->buf, s->block)) break;
                    }
                    if (s->priming) (void)s->read(s->ctx, s->buf, 0);
                }
            }
        }
        nanosleep(&tick, NULL);
    }
    if (gave_up && !atomic_load(&s->stop)) {
        atomic_store(&s->gaveUp, 1);
        if (s->on_fail) s->on_fail(s->ctx);
    }
    return NULL;
}

void *audio_system_spatial_open(int rate, int channels, unsigned block, int lead_ms, float gain,
                                AudioSpatialRead read, AudioSpatialFailed on_fail, void *ctx) {
    if (!audio_system_spatial_available() || channels != 6 || rate <= 0 || !block || !read) return NULL;
    @autoreleasepool {
        TOTKSystemSpatial *s = [TOTKSystemSpatial new];
        s->rate = rate; s->channels = channels; s->block = block; s->gain = gain;
        s->explicitLeadMs = lead_ms;
        s->read = read; s->on_fail = on_fail; s->ctx = ctx;
        s->buf = calloc((size_t)block * (size_t)channels, sizeof(float));
        if (!s->buf) return NULL;
        AudioStreamBasicDescription asbd = {
            .mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM,
            .mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
            .mBytesPerPacket = (UInt32)(4 * channels), .mFramesPerPacket = 1, .mBytesPerFrame = (UInt32)(4 * channels),
            .mChannelsPerFrame = (UInt32)channels, .mBitsPerChannel = 32,
        };
        AudioChannelLayout layout = {.mChannelLayoutTag = kAudioChannelLayoutTag_MPEG_5_1_A};
        if (CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &asbd, sizeof layout, &layout, 0, NULL, NULL, &s->format) != noErr) {
            return NULL;   /* ARC dealloc frees s->buf and clears observer/format once */
        }
        if (!start_renderer(s)) {
            fprintf(stderr, "[totk-audio] 【红】spatial renderer could not start\n");
            stop_renderer(s);
            return NULL;   /* ARC dealloc releases s->format and frees s->buf once */
        }
        (void)s->read(s->ctx, s->buf, 0);
        void *handle = (void *)CFBridgingRetain(s);
        if (pthread_create(&s->thread, NULL, feeder, handle)) {
            stop_renderer(s);
            CFBridgingRelease(handle);
            return NULL;   /* ARC dealloc releases s->format and frees s->buf once */
        }
        s->threadStarted = 1;
        return handle;
    }
}

void audio_system_spatial_device_changed(void *handle) {
    if (!handle) return;
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)handle;
    atomic_store_explicit(&s->deviceChanged, 1, memory_order_release);
}

void audio_system_spatial_close(void *handle) {
    if (!handle) return;
    @autoreleasepool {
        TOTKSystemSpatial *s = CFBridgingRelease(handle);
        atomic_store(&s->stop, 1);
        if (s->threadStarted) pthread_join(s->thread, NULL);
        stop_renderer(s);
        fprintf(stderr, "[totk-audio] spatial renderer closed: %llu blocks, %llu late, %llu automatic flushes, %llu failures\n",
                s->blocks, s->late, s->flushes, s->failures);
        if (s->format) CFRelease(s->format);
        s->format = NULL;
        free(s->buf); s->buf = NULL;
    }
}
#else
typedef int audio_spatial_ios_unused_;
#endif
