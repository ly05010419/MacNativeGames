/* The headphone route of spatial audio (macOS; audio_route.h): the mixer's 5.1 float mix through
   AVSampleBufferAudioRenderer + AVSampleBufferRenderSynchronizer. A Core Audio unit is not eligible for the system's
   Spatial Audio; this renderer is, for multichannel audio with a channel layout (WWDC21 10265; nxnative issue #2650 measured it
   with TotK on AirPods Pro: positions right, head tracking, the Sound menu active). No entitlement is needed.

   A feeder thread (not the real-time thread) keeps the renderer about TOTK_SPATIAL_LEAD_MS (default 150; #2650: 100 and
   80 stutter) ahead of the synchronizer's clock: it reads 5-ms blocks from the mixer's ring (the read callback zero-fills
   an underrun, so the timeline never breaks), wraps each in a CMSampleBuffer with the MPEG 5.1 A layout (L R C LFE Ls Rs
   = the Switch's FL FR C LFE RL RR) and enqueues it. The synchronizer is anchored once; a late feeder or an automatic
   flush (output configuration change) moves the timestamps forward instead of re-anchoring (re-anchoring made start-up
   unlistenable in #2650). The renderer follows the default output device by itself (audioOutputDeviceUniqueID nil). */
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_spatial.h"

#ifdef AUDIO_SPATIAL_TEST
static Class g_test_renderer_class, g_test_sync_class;
void audio_system_spatial_test_set_classes(Class renderer_cls, Class sync_cls) {
    g_test_renderer_class = renderer_cls;
    g_test_sync_class = sync_cls;
}
#endif

@interface TOTKSystemSpatial : NSObject {
@public
    AVSampleBufferAudioRenderer *renderer;
    AVSampleBufferRenderSynchronizer *sync;
    id flushObserver;
    CMAudioFormatDescriptionRef format;
    int rate, channels; unsigned block; int64_t leadFrames; float gain;
    AudioSpatialRead read; AudioSpatialFailed on_fail; void *ctx;
    float *buf;
    int64_t enqueued;                  /* frames enqueued so far = the next block's timestamp, in frames */
    _Atomic int stop, flushed, gaveUp;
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
    return (__bridge void *)s->renderer;
}
#endif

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
/* (Re)creates the renderer and anchors the synchronizer at 0 after one lead of silence: at the start, and after the
   renderer failed (an output it cannot play any more). */
static int start_renderer(TOTKSystemSpatial *s) {
    if (s->renderer) {
        clear_flush_observer(s);
        [s->sync setRate:0];
        [s->renderer flush];
        [s->sync removeRenderer:s->renderer atTime:kCMTimeInvalid completionHandler:nil];
        s->renderer = nil;
    }
    Class rcls = [AVSampleBufferAudioRenderer class];
#ifdef AUDIO_SPATIAL_TEST
    if (g_test_renderer_class) rcls = g_test_renderer_class;
#endif
    s->renderer = [[rcls alloc] init];
    if (!s->renderer) return 0;
    if (@available(macOS 12.0, *)) s->renderer.allowedAudioSpatializationFormats = AVAudioSpatializationFormatMonoStereoAndMultichannel;
    [s->sync addRenderer:s->renderer];
    __weak TOTKSystemSpatial *weak = s;
    s->flushObserver = [NSNotificationCenter.defaultCenter addObserverForName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
        object:s->renderer queue:nil usingBlock:^(NSNotification *note) {
            (void)note;
            TOTKSystemSpatial *strong = weak;
            if (strong) atomic_store_explicit(&strong->flushed, 1, memory_order_release);
        }];
    s->enqueued = 0;
    memset(s->buf, 0, (size_t)s->block * (size_t)s->channels * sizeof(float));
    while (s->enqueued < s->leadFrames) if (!enqueue_block(s, s->buf, s->block)) return 0;
    [s->sync setRate:1.0 time:kCMTimeZero];
    return 1;
}
static void *feeder(void *p) {
    TOTKSystemSpatial *s = (__bridge TOTKSystemSpatial *)p;
    pthread_setname_np("totk-audio-spatial");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    const struct timespec tick = {0, 2000000};   /* 2 ms */
    int gave_up = 0;
    while (!atomic_load(&s->stop)) {
        @autoreleasepool {
            if (s->renderer.status == AVQueuedSampleBufferRenderingStatusFailed) {
                s->failures++;
                s->consecutiveFailures++;
                fprintf(stderr, "[totk-audio] spatial renderer failed (%s): starting it again (%u/20, %llu total)\n",
                        s->renderer.error.localizedDescription.UTF8String ?: "?", s->consecutiveFailures, s->failures);
                if (s->consecutiveFailures >= 20 || !start_renderer(s)) {
                    fprintf(stderr, "[totk-audio] 【红】spatial renderer gave up after %u consecutive failures: falling back to stereo\n",
                            s->consecutiveFailures);
                    gave_up = 1;
                    break;
                }
            } else {
                int64_t now = clock_frames(s);
                if (now > 0 && s->renderer.status == AVQueuedSampleBufferRenderingStatusRendering)
                    s->consecutiveFailures = 0;
                /* After an automatic flush (the header's advice: go on from the timebase's current time) or a late feeder,
                   the next block starts one lead minus one block ahead of the clock: the gap plays as silence, the anchor
                   stays, and the ring is read at the device's pace again at once (no burst of reads that would underrun it). */
                if (atomic_exchange_explicit(&s->flushed, 0, memory_order_acquire)) { s->flushes++; s->enqueued = now + s->leadFrames - s->block; }
                else if (s->enqueued < now) { s->late++; s->enqueued = now + s->leadFrames - s->block; }
                int n = 0;
                while (s->enqueued - now < s->leadFrames && s->renderer.isReadyForMoreMediaData && n++ < 64) {
                    unsigned got = s->read(s->ctx, s->buf, s->block);
                    (void)got;
                    if (s->gain != 1.0f) {
                        size_t k = (size_t)s->block * (size_t)s->channels;
                        for (size_t i = 0; i < k; i++) { float x = s->buf[i] * s->gain; s->buf[i] = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x; }
                    }
                    if (!enqueue_block(s, s->buf, s->block)) break;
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
        s->read = read; s->on_fail = on_fail; s->ctx = ctx;
        s->leadFrames = (int64_t)rate * lead_ms / 1000;
        if (s->leadFrames < (int64_t)block) s->leadFrames = (int64_t)block;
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
            free(s->buf); return NULL;
        }
        Class scls = [AVSampleBufferRenderSynchronizer class];
#ifdef AUDIO_SPATIAL_TEST
        if (g_test_sync_class) scls = g_test_sync_class;
#endif
        s->sync = [[scls alloc] init];
        if (!s->sync || !start_renderer(s)) {
            fprintf(stderr, "[totk-audio] 【红】spatial renderer could not start\n");
            clear_flush_observer(s);
            if (s->renderer) { [s->sync setRate:0]; [s->renderer flush]; s->renderer = nil; }
            s->sync = nil;
            CFRelease(s->format); s->format = NULL; free(s->buf); s->buf = NULL; return NULL;
        }
        void *handle = (void *)CFBridgingRetain(s);
        if (pthread_create(&s->thread, NULL, feeder, handle)) {
            clear_flush_observer(s);
            [s->sync setRate:0]; [s->renderer flush];
            s->renderer = nil; s->sync = nil;
            CFRelease(s->format); s->format = NULL; free(s->buf); s->buf = NULL; CFBridgingRelease(handle); return NULL;
        }
        s->threadStarted = 1;
        return handle;
    }
}

void audio_system_spatial_close(void *handle) {
    if (!handle) return;
    @autoreleasepool {
        TOTKSystemSpatial *s = CFBridgingRelease(handle);
        atomic_store(&s->stop, 1);
        if (s->threadStarted) pthread_join(s->thread, NULL);
        clear_flush_observer(s);
        [s->sync setRate:0];
        if (s->renderer) {
            [s->renderer flush];
            [s->sync removeRenderer:s->renderer atTime:kCMTimeInvalid completionHandler:nil];
        }
        fprintf(stderr, "[totk-audio] spatial renderer closed: %llu blocks, %llu late, %llu automatic flushes, %llu failures\n",
                s->blocks, s->late, s->flushes, s->failures);
        s->renderer = nil; s->sync = nil;
        if (s->format) CFRelease(s->format);
        s->format = NULL;
        free(s->buf); s->buf = NULL;
    }
}
#else
typedef int audio_spatial_ios_unused_;
#endif
