"""The spatial audio route decision, TOTK_SPATIAL_AUDIO, the 5.1 fold, device-paced mixing steps
(games/totk/runtime/audio_route.h), and the AVSampleBufferAudioRenderer feeder's 20-failure fallback
(games/totk/runtime/audio_spatial.m) without a device or game data."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

SPATIAL_FEEDER_HARNESS = r'''
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>
#include "audio_spatial.h"

void audio_system_spatial_test_set_classes(Class renderer_cls, Class sync_cls);
void audio_system_spatial_test_set_device_latency_ms(double ms);
void *audio_system_spatial_test_renderer(void *handle);
void *audio_system_spatial_test_sync(void *handle);
void audio_system_spatial_test_stats(void *handle, unsigned long long *flushes, unsigned long long *failures,
                                     unsigned *consecutive_failures);
void audio_system_spatial_test_lead(void *handle, int *lead_ms, int64_t *lead_frames, double *dev_lat_ms);

static _Atomic int g_force_fail;
static _Atomic int g_ready_media;
static _Atomic int g_enqueued_count;
static _Atomic int64_t g_clock_frames;
static _Atomic int g_fail_renderer_alloc;
static _Atomic int g_fail_sync_alloc_countdown;
static _Atomic int g_renderer_inits, g_renderer_deallocs, g_renderer_flushes;
static _Atomic int g_sync_inits, g_sync_deallocs, g_sync_add_count, g_sync_remove_count;
static _Atomic int g_sync_rate0_count, g_sync_rate1_zero_count;
static _Atomic int g_audio_read_calls, g_drain_calls;

@interface FakeSpatialRenderer : NSObject {
    BOOL _counted;
}
@property (nonatomic) AVAudioSpatializationFormats allowedAudioSpatializationFormats;
@end
@implementation FakeSpatialRenderer
- (instancetype)init {
    if (atomic_load(&g_fail_renderer_alloc)) return nil;
    self = [super init];
    if (self) { _counted = YES; atomic_fetch_add(&g_renderer_inits, 1); }
    return self;
}
- (void)dealloc {
    if (_counted) atomic_fetch_add(&g_renderer_deallocs, 1);
}
- (AVQueuedSampleBufferRenderingStatus)status {
    return atomic_load(&g_force_fail) ? AVQueuedSampleBufferRenderingStatusFailed
                                      : AVQueuedSampleBufferRenderingStatusRendering;
}
- (NSError *)error {
    return [NSError errorWithDomain:@"totk.test" code:-1 userInfo:@{NSLocalizedDescriptionKey: @"simulated failure"}];
}
- (BOOL)isReadyForMoreMediaData { return atomic_load(&g_ready_media) != 0; }
- (void)enqueueSampleBuffer:(CMSampleBufferRef)sb { (void)sb; atomic_fetch_add(&g_enqueued_count, 1); }
- (void)flush { atomic_fetch_add(&g_renderer_flushes, 1); }
@end

@interface FakeSpatialSync : NSObject {
    BOOL _counted;
}
@end
@implementation FakeSpatialSync
- (instancetype)init {
    int rem = atomic_load(&g_fail_sync_alloc_countdown);
    while (rem > 0) {
        if (atomic_compare_exchange_weak(&g_fail_sync_alloc_countdown, &rem, rem - 1)) return nil;
    }
    self = [super init];
    if (self) { _counted = YES; atomic_fetch_add(&g_sync_inits, 1); }
    return self;
}
- (void)dealloc {
    if (_counted) atomic_fetch_add(&g_sync_deallocs, 1);
}
- (CMTime)currentTime { return CMTimeMake(atomic_load(&g_clock_frames), 48000); }
- (void)setRate:(float)rate {
    if (rate == 0.0f) atomic_fetch_add(&g_sync_rate0_count, 1);
}
- (void)setRate:(float)rate time:(CMTime)time {
    if (rate == 1.0f && CMTIME_COMPARE_INLINE(time, ==, kCMTimeZero))
        atomic_fetch_add(&g_sync_rate1_zero_count, 1);
}
- (void)addRenderer:(id)r { (void)r; atomic_fetch_add(&g_sync_add_count, 1); }
- (void)removeRenderer:(id)r atTime:(CMTime)t completionHandler:(void (^)(BOOL))h {
    (void)r; (void)t;
    atomic_fetch_add(&g_sync_remove_count, 1);
    if (h) h(YES);
}
@end

static _Atomic int g_failed_cb_count;
static _Atomic int g_notify_stop;
static pthread_mutex_t g_target_mu = PTHREAD_MUTEX_INITIALIZER;
static id g_notify_target;

static void *flush_notifier_thread(void *arg) {
    (void)arg;
    while (!atomic_load_explicit(&g_notify_stop, memory_order_acquire)) {
        @autoreleasepool {
            pthread_mutex_lock(&g_target_mu);
            id target = g_notify_target;
            pthread_mutex_unlock(&g_target_mu);
            if (target) {
                [NSNotificationCenter.defaultCenter
                    postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                                  object:target];
            }
        }
    }
    return NULL;
}

static unsigned dummy_read(void *ctx, float *dst, unsigned frames) {
    (void)ctx;
    if (!frames || !dst) {
        atomic_fetch_add(&g_drain_calls, 1);
        return 0;
    }
    atomic_fetch_add(&g_audio_read_calls, 1);
    memset(dst, 0, (size_t)frames * 6 * sizeof(float));
    return frames;
}
static void on_spatial_fail(void *ctx) {
    _Atomic int *flag = ctx;
    atomic_fetch_add(&g_failed_cb_count, 1);
    atomic_store(flag, 1);
}

int main(void) {
    audio_system_spatial_test_set_classes([FakeSpatialRenderer class], [FakeSpatialSync class]);
    audio_system_spatial_test_set_device_latency_ms(0.0);

    /* Case 1: 20 consecutive failures must exit the feeder and invoke on_fail exactly once. */
    _Atomic int dead = 0;
    atomic_store(&g_failed_cb_count, 0);
    atomic_store(&g_clock_frames, 0);
    atomic_store(&g_force_fail, 1);
    void *h = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
    if (!h) { fprintf(stderr, "open failed\n"); return 1; }
    for (int i = 0; i < 400 && !atomic_load(&dead); i++) {
        struct timespec ts = {0, 5000000};   /* 5 ms (max 2 s) */
        nanosleep(&ts, NULL);
    }
    audio_system_spatial_close(h);
    if (!atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 1) {
        fprintf(stderr, "expected 1 failure callback after 20 consecutive failures, got dead=%d count=%d\n",
                atomic_load(&dead), atomic_load(&g_failed_cb_count));
        return 1;
    }

    /* Case 2: transient failures (< 20) followed by healthy rendering reset the consecutive counter. */
    atomic_store(&dead, 0);
    atomic_store(&g_failed_cb_count, 0);
    atomic_store(&g_force_fail, 0);
    atomic_store(&g_clock_frames, 4800);
    h = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
    if (!h) { fprintf(stderr, "open 2 failed\n"); return 1; }
    atomic_store(&g_force_fail, 1);
    struct timespec brief = {0, 16000000};   /* ~8 ticks (< 20) */
    nanosleep(&brief, NULL);
    atomic_store(&g_force_fail, 0);
    atomic_store(&g_clock_frames, 9600);
    nanosleep(&brief, NULL);                 /* healthy rendering resets consecutiveFailures */
    atomic_store(&g_force_fail, 1);
    nanosleep(&brief, NULL);                 /* another ~8 ticks (total > 12, consecutive < 20): must stay alive */
    atomic_store(&g_force_fail, 0);
    nanosleep(&brief, NULL);
    int spurious = atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0;
    audio_system_spatial_close(h);
    if (spurious) {
        fprintf(stderr, "transient failures triggered fallback prematurely\n");
        return 1;
    }

    /* Case 3: concurrent AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification delivery racing
       renderer restarts and audio_system_spatial_close teardown (__weak -> __strong observer lifetime). */
    atomic_store(&g_force_fail, 0);
    atomic_store(&g_ready_media, 1);
    atomic_store(&g_clock_frames, 48000);
    atomic_store(&g_notify_stop, 0);
    pthread_t nt[2];
    for (int t = 0; t < 2; t++) {
        if (pthread_create(&nt[t], NULL, flush_notifier_thread, NULL) != 0) return 1;
    }
    for (int iter = 0; iter < 30; iter++) {
        @autoreleasepool {
            atomic_store(&dead, 0);
            atomic_store(&g_enqueued_count, 0);
            void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
            if (!sh) { fprintf(stderr, "observer stress open failed at %d\n", iter); return 1; }
            id retained_renderer = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
            pthread_mutex_lock(&g_target_mu);
            g_notify_target = retained_renderer;
            pthread_mutex_unlock(&g_target_mu);
            struct timespec step = {0, 2500000};   /* 2.5 ms: feeder runs while flush notifications fire */
            nanosleep(&step, NULL);
            /* Close while notification threads still hold retained_renderer and keep posting to it during/after dealloc. */
            audio_system_spatial_close(sh);
            [NSNotificationCenter.defaultCenter
                postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                              object:retained_renderer];
            pthread_mutex_lock(&g_target_mu);
            g_notify_target = nil;
            pthread_mutex_unlock(&g_target_mu);
            retained_renderer = nil;
        }
    }
    atomic_store_explicit(&g_notify_stop, 1, memory_order_release);
    for (int t = 0; t < 2; t++) pthread_join(nt[t], NULL);

    /* Case 4: automatic flush triggers full renderer + sync rebuild without bumping consecutiveFailures,
       and resumes feeding cleanly on the new renderer + sync. */
    @autoreleasepool {
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_force_fail, 0);
        atomic_store(&g_fail_renderer_alloc, 0);
        atomic_store(&g_fail_sync_alloc_countdown, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 240);
        atomic_store(&g_audio_read_calls, 0);
        atomic_store(&g_drain_calls, 0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 4 open failed\n"); return 1; }
        for (int i = 0; i < 100 && atomic_load(&g_audio_read_calls) == 0; i++) {
            struct timespec ts = {0, 2000000};
            nanosleep(&ts, NULL);
        }
        if (atomic_load(&g_audio_read_calls) == 0) { fprintf(stderr, "case 4 never started feeding\n"); return 1; }
        FakeSpatialRenderer *r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        FakeSpatialSync *s1 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        int r_inits_before = atomic_load(&g_renderer_inits);
        int s_inits_before = atomic_load(&g_sync_inits);
        int s_rem_before = atomic_load(&g_sync_remove_count);
        int s_r0_before = atomic_load(&g_sync_rate0_count);
        int s_r1_before = atomic_load(&g_sync_rate1_zero_count);
        int r_flush_before = atomic_load(&g_renderer_flushes);
        atomic_store(&g_drain_calls, 0);
        atomic_store(&g_clock_frames, 0);   /* simulate fresh sync starting at 0 after rebuild */
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                          object:r1];
        unsigned long long fl = 0, fail = 0; unsigned cf = 99;
        for (int i = 0; i < 200; i++) {
            audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
            if (fl >= 1 && atomic_load(&g_sync_rate1_zero_count) > s_r1_before) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        FakeSpatialRenderer *r2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        FakeSpatialSync *s2 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        if (fl != 1 || fail != 0 || cf != 0 || atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "case 4 bad stats after flush rebuild: fl=%llu fail=%llu cf=%u dead=%d\n",
                    fl, fail, cf, atomic_load(&dead));
            return 1;
        }
        if (!r2 || !s2 || r2 == r1 || s2 == s1 ||
            atomic_load(&g_renderer_inits) != r_inits_before + 1 ||
            atomic_load(&g_sync_inits) != s_inits_before + 1 ||
            atomic_load(&g_sync_remove_count) != s_rem_before + 1 ||
            atomic_load(&g_sync_rate0_count) != s_r0_before + 1 ||
            atomic_load(&g_sync_rate1_zero_count) != s_r1_before + 1 ||
            atomic_load(&g_renderer_flushes) != r_flush_before + 1 ||
            r2.allowedAudioSpatializationFormats != AVAudioSpatializationFormatMultichannel ||
            atomic_load(&g_drain_calls) == 0) {
            fprintf(stderr, "case 4 did not cleanly rebuild both renderer and sync\n");
            return 1;
        }
        /* Advance new sync clock and verify feeding resumes on the rebuilt renderer. */
        int reads_before = atomic_load(&g_audio_read_calls);
        int enq_before = atomic_load(&g_enqueued_count);
        atomic_store(&g_clock_frames, 480);
        for (int i = 0; i < 100 && (atomic_load(&g_audio_read_calls) <= reads_before || atomic_load(&g_enqueued_count) <= enq_before); i++) {
            struct timespec ts = {0, 2000000};
            nanosleep(&ts, NULL);
        }
        if (atomic_load(&g_audio_read_calls) <= reads_before || atomic_load(&g_enqueued_count) <= enq_before) {
            fprintf(stderr, "case 4 did not resume feeding after flush rebuild\n");
            return 1;
        }
        r1 = nil; s1 = nil; r2 = nil; s2 = nil;
        audio_system_spatial_close(sh);
    }

    /* Case 5: rebuild failure on automatic flush feeds into 20-failure stereo fallback (and transient rebuild
       failure recovers cleanly without triggering fallback). */
    @autoreleasepool {
        /* 5a. Transient sync alloc failure (3 retries) recovers cleanly and resets consecutiveFailures. */
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_force_fail, 0);
        atomic_store(&g_fail_renderer_alloc, 0);
        atomic_store(&g_fail_sync_alloc_countdown, 0);
        atomic_store(&g_clock_frames, 240);
        atomic_store(&g_ready_media, 1);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 5a open failed\n"); return 1; }
        id r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        atomic_store(&g_fail_sync_alloc_countdown, 3);
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                          object:r1];
        unsigned long long fl = 0, fail = 0; unsigned cf = 99;
        for (int i = 0; i < 200; i++) {
            audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
            if (fl == 1 && fail == 3 && cf == 0) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        r1 = nil;
        audio_system_spatial_close(sh);
        if (fl != 1 || fail != 3 || cf != 0 || atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "case 5a transient flush rebuild failure failed: fl=%llu fail=%llu cf=%u dead=%d\n",
                    fl, fail, cf, atomic_load(&dead));
            return 1;
        }

        /* 5b. Persistent rebuild failure on automatic flush hits 20 consecutive failures and calls on_fail once. */
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_fail_renderer_alloc, 0);
        atomic_store(&g_fail_sync_alloc_countdown, 0);
        sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 5b open failed\n"); return 1; }
        r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        atomic_store(&g_fail_renderer_alloc, 1);
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                          object:r1];
        for (int i = 0; i < 400 && !atomic_load(&dead); i++) {
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        atomic_store(&g_fail_renderer_alloc, 0);
        r1 = nil;
        audio_system_spatial_close(sh);
        if (!atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 1 || fl != 1 || fail != 20 || cf != 20) {
            fprintf(stderr, "case 5b flush rebuild 20-failure fallback failed: dead=%d cb=%d fl=%llu fail=%llu cf=%u\n",
                    atomic_load(&dead), atomic_load(&g_failed_cb_count), fl, fail, cf);
            return 1;
        }
    }

    /* Case 6: rapid back-to-back flush notifications debounce cleanly into one rebuild without spinning,
       old-renderer notifications do not trigger spurious rebuilds (no leaked observers), a subsequent flush
       on the new renderer is never dropped, and all FakeSpatialRenderer/FakeSpatialSync instances deallocate. */
    @autoreleasepool {
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_force_fail, 0);
        atomic_store(&g_fail_renderer_alloc, 0);
        atomic_store(&g_fail_sync_alloc_countdown, 0);
        atomic_store(&g_clock_frames, 240);
        atomic_store(&g_ready_media, 1);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 6 open failed\n"); return 1; }
        id r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        int r_inits0 = atomic_load(&g_renderer_inits);
        int s_inits0 = atomic_load(&g_sync_inits);
        /* Rapid burst of 6 notifications within a few ms -> must coalesce into a single rebuild. */
        for (int b = 0; b < 6; b++) {
            [NSNotificationCenter.defaultCenter
                postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                              object:r1];
            struct timespec gap = {0, 1000000};   /* 1 ms */
            nanosleep(&gap, NULL);
        }
        unsigned long long fl = 0, fail = 0; unsigned cf = 99;
        for (int i = 0; i < 100; i++) {
            audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
            if (fl >= 1) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        struct timespec settle = {0, 40000000};   /* 40 ms */
        nanosleep(&settle, NULL);
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        if (fl != 1 || fail != 0 || cf != 0 ||
            atomic_load(&g_renderer_inits) != r_inits0 + 1 ||
            atomic_load(&g_sync_inits) != s_inits0 + 1) {
            fprintf(stderr, "case 6 burst did not coalesce cleanly: fl=%llu r_delta=%d s_delta=%d\n",
                    fl, atomic_load(&g_renderer_inits) - r_inits0, atomic_load(&g_sync_inits) - s_inits0);
            return 1;
        }
        /* Posting again to the old renderer r1 must be ignored (its observer was detached). */
        for (int b = 0; b < 3; b++) {
            [NSNotificationCenter.defaultCenter
                postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                              object:r1];
        }
        nanosleep(&settle, NULL);
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        if (fl != 1 || atomic_load(&g_renderer_inits) != r_inits0 + 1) {
            fprintf(stderr, "case 6 stale observer leaked on old renderer: fl=%llu\n", fl);
            return 1;
        }
        /* Final flush on the new renderer r2 must not be dropped. */
        id r2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        if (!r2 || r2 == r1) { fprintf(stderr, "case 6 missing rebuilt renderer\n"); return 1; }
        int r1_before_c6 = atomic_load(&g_sync_rate1_zero_count);
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                          object:r2];
        for (int i = 0; i < 100; i++) {
            audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
            if (fl >= 2 && atomic_load(&g_sync_rate1_zero_count) > r1_before_c6) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        id r3 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        if (fl != 2 || fail != 0 || cf != 0 || !r3 || r3 == r2 ||
            atomic_load(&g_renderer_inits) != r_inits0 + 2 ||
            atomic_load(&g_sync_inits) != s_inits0 + 2) {
            fprintf(stderr, "case 6 final flush rebuild dropped: fl=%llu r_delta=%d s_delta=%d\n",
                    fl, atomic_load(&g_renderer_inits) - r_inits0, atomic_load(&g_sync_inits) - s_inits0);
            return 1;
        }
        r1 = nil; r2 = nil; r3 = nil;
        audio_system_spatial_close(sh);
    }
    /* Case 7: dynamic HAL lead computation (160 ms -> 230 ms, 5 ms -> 150 ms), explicit override, and Multichannel format. */
    @autoreleasepool {
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_force_fail, 0);
        atomic_store(&g_fail_renderer_alloc, 0);
        atomic_store(&g_fail_sync_alloc_countdown, 0);
        atomic_store(&g_clock_frames, 0);
        atomic_store(&g_ready_media, 1);

        /* 7a. AirPods Pro 2 / AirPods Max (160 ms HAL latency) -> auto 230 ms (11040 frames = 46 blocks of 240). */
        audio_system_spatial_test_set_device_latency_ms(160.0);
        atomic_store(&g_enqueued_count, 0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 0, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 7a open failed\n"); return 1; }
        int lm = 0; int64_t lf = 0; double dlat = -1.0;
        audio_system_spatial_test_lead(sh, &lm, &lf, &dlat);
        FakeSpatialRenderer *r_ap = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        int pre_enq = atomic_load(&g_enqueued_count);
        audio_system_spatial_close(sh);
        if (lm != 230 || lf != 11040 || dlat < 159.9 || dlat > 160.1 || pre_enq < 46 ||
            r_ap.allowedAudioSpatializationFormats != AVAudioSpatializationFormatMultichannel) {
            fprintf(stderr, "case 7a AirPods auto lead failed: lm=%d lf=%lld dlat=%.1f pre_enq=%d fmt=%lu\n",
                    lm, (long long)lf, dlat, pre_enq, (unsigned long)r_ap.allowedAudioSpatializationFormats);
            return 1;
        }
        r_ap = nil;

        /* 7b. Wired headphones (5 ms HAL latency) -> auto 150 ms (7200 frames = 30 blocks of 240). */
        audio_system_spatial_test_set_device_latency_ms(5.0);
        atomic_store(&g_enqueued_count, 0);
        sh = audio_system_spatial_open(48000, 6, 240, 0, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 7b open failed\n"); return 1; }
        audio_system_spatial_test_lead(sh, &lm, &lf, &dlat);
        pre_enq = atomic_load(&g_enqueued_count);
        audio_system_spatial_close(sh);
        if (lm != 150 || lf != 7200 || dlat < 4.9 || dlat > 5.1 || pre_enq < 30) {
            fprintf(stderr, "case 7b wired auto lead failed: lm=%d lf=%lld dlat=%.1f pre_enq=%d\n",
                    lm, (long long)lf, dlat, pre_enq);
            return 1;
        }

        /* 7c. Explicit lead_ms=180 overrides 160 ms HAL latency. */
        audio_system_spatial_test_set_device_latency_ms(160.0);
        sh = audio_system_spatial_open(48000, 6, 240, 180, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 7c open failed\n"); return 1; }
        audio_system_spatial_test_lead(sh, &lm, &lf, &dlat);
        audio_system_spatial_close(sh);
        if (lm != 180 || lf != 8640 || dlat < 159.9 || dlat > 160.1) {
            fprintf(stderr, "case 7c explicit lead failed: lm=%d lf=%lld dlat=%.1f\n", lm, (long long)lf, dlat);
            return 1;
        }
    }

    /* Case 8: device hot-switch via audio_system_spatial_device_changed() refreshes leadFrames:
       - wired (5 ms -> 150 ms) -> AirPods (160 ms -> 230 ms) rebuilds cleanly with transition drain (no ring starvation);
       - AirPods (160 ms -> 230 ms) -> wired (5 ms -> 150 ms) refreshes leadFrames in place without teardown;
       - explicit lead stays unchanged across hot-switches without teardown. */
    @autoreleasepool {
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_force_fail, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 240);
        audio_system_spatial_test_set_device_latency_ms(5.0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 0, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 8 open failed\n"); return 1; }
        FakeSpatialRenderer *r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        FakeSpatialSync *s1 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        int r_inits0 = atomic_load(&g_renderer_inits);
        int s_inits0 = atomic_load(&g_sync_inits);
        atomic_store(&g_drain_calls, 0);

        /* Wired (5 ms) -> AirPods (160 ms): lead increases 150 -> 230 ms, triggers clean rebuild. */
        audio_system_spatial_test_set_device_latency_ms(160.0);
        audio_system_spatial_device_changed(sh);
        int lm = 0; int64_t lf = 0; double dlat = 0.0;
        for (int i = 0; i < 100; i++) {
            audio_system_spatial_test_lead(sh, &lm, &lf, &dlat);
            if (lm == 230 && lf == 11040) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        FakeSpatialRenderer *r2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        FakeSpatialSync *s2 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        unsigned long long fl = 0, fail = 0; unsigned cf = 99;
        audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
        if (lm != 230 || lf != 11040 || !r2 || !s2 || r2 == r1 || s2 == s1 ||
            atomic_load(&g_renderer_inits) != r_inits0 + 1 || atomic_load(&g_sync_inits) != s_inits0 + 1 ||
            atomic_load(&g_drain_calls) == 0 || fail != 0 || cf != 0) {
            fprintf(stderr, "case 8 wired->AirPods hot-switch failed: lm=%d lf=%lld r_delta=%d drain=%d fail=%llu\n",
                    lm, (long long)lf, atomic_load(&g_renderer_inits) - r_inits0, atomic_load(&g_drain_calls), fail);
            return 1;
        }

        /* AirPods (160 ms) -> wired (5 ms): lead decreases 230 -> 150 ms in place, no renderer teardown. */
        int r_inits1 = atomic_load(&g_renderer_inits);
        int s_inits1 = atomic_load(&g_sync_inits);
        audio_system_spatial_test_set_device_latency_ms(5.0);
        audio_system_spatial_device_changed(sh);
        for (int i = 0; i < 100; i++) {
            audio_system_spatial_test_lead(sh, &lm, &lf, &dlat);
            if (lm == 150 && lf == 7200) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        FakeSpatialRenderer *r3 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        FakeSpatialSync *s3 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        if (lm != 150 || lf != 7200 || r3 != r2 || s3 != s2 ||
            atomic_load(&g_renderer_inits) != r_inits1 || atomic_load(&g_sync_inits) != s_inits1) {
            fprintf(stderr, "case 8 AirPods->wired hot-switch failed: lm=%d lf=%lld r_delta=%d\n",
                    lm, (long long)lf, atomic_load(&g_renderer_inits) - r_inits1);
            return 1;
        }
        r1 = nil; s1 = nil; r2 = nil; s2 = nil; r3 = nil; s3 = nil;
        audio_system_spatial_close(sh);

        /* Explicit lead=200 stays fixed across wired->AirPods hot-switch without teardown. */
        audio_system_spatial_test_set_device_latency_ms(5.0);
        sh = audio_system_spatial_open(48000, 6, 240, 200, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "case 8 explicit open failed\n"); return 1; }
        id rx1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        int r_inits2 = atomic_load(&g_renderer_inits);
        audio_system_spatial_test_set_device_latency_ms(160.0);
        audio_system_spatial_device_changed(sh);
        for (int i = 0; i < 100; i++) {
            audio_system_spatial_test_lead(sh, &lm, &lf, &dlat);
            if (dlat > 159.0) break;
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
        }
        id rx2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        if (lm != 200 || lf != 9600 || dlat < 159.9 || rx2 != rx1 || atomic_load(&g_renderer_inits) != r_inits2) {
            fprintf(stderr, "case 8 explicit hot-switch failed: lm=%d lf=%lld dlat=%.1f r_delta=%d\n",
                    lm, (long long)lf, dlat, atomic_load(&g_renderer_inits) - r_inits2);
            return 1;
        }
        rx1 = nil; rx2 = nil;
        audio_system_spatial_close(sh);
    }

    if (atomic_load(&g_renderer_deallocs) != atomic_load(&g_renderer_inits) ||
        atomic_load(&g_sync_deallocs) != atomic_load(&g_sync_inits)) {
        fprintf(stderr, "object leak detected: renderer %d/%d sync %d/%d\n",
                atomic_load(&g_renderer_deallocs), atomic_load(&g_renderer_inits),
                atomic_load(&g_sync_deallocs), atomic_load(&g_sync_inits));
        return 1;
    }

    puts("spatial feeder 20-failure fallback ok");
    return 0;
}
'''

MIXER_SPATIAL_INTEGRATION_HARNESS = r'''
/* End-to-end integration harness linking real audio_mixer.c + real audio_spatial.m under UBSan without audio hardware:
   1. TOTK_SPATIAL_LEAD_MS explicit env override vs auto HAL latency (160 ms -> 230 ms, 5 ms -> 150 ms) and invalid env fallback;
   2. Same-route (system-spatial) device hot-switch via output_route_changed() (wired jack <-> AirPods);
   3. Slow synchronous start_renderer() (>400 ms) during startup, mid-playback flush rebuild, and startup failure -> stereo
      fallback, with concurrent 5 ms output_push() verifying 0 overruns, 0 trims, 0 underruns, and strict single-writer m->rd;
   4. Steady-state real stall (transition == 0) still counts overruns. */
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define AUDIO_MIXER_TEST_HOOKS 1
#define MNG_AUDIO_SPATIAL 1
#include "audio_mixer.c"

void audio_system_spatial_test_set_classes(Class renderer_cls, Class sync_cls);
void audio_system_spatial_test_set_device_latency_ms(double ms);
void *audio_system_spatial_test_renderer(void *handle);
void audio_system_spatial_test_lead(void *handle, int *lead_ms, int64_t *lead_frames, double *dev_lat_ms);
void audio_system_spatial_test_stats(void *handle, unsigned long long *flushes, unsigned long long *failures,
                                     unsigned *consecutive_failures);

_Noreturn void runtime_fail(const char *s) { fprintf(stderr, "integration failure: %s\n", s); exit(2); }
void *ipc_guest(uint64_t at, uint64_t n) { (void)n; return (void *)(uintptr_t)at; }
void dm_guest_write_prepare(void *p, size_t n) { (void)p; (void)n; }
int audio_buffer_empty(const AudrenWaveBuffer *b) { return !b->address || !b->size || b->end <= b->start; }
const void *ipc_arg(const IpcRequest *r, uint32_t a, uint32_t n) { (void)r; (void)a; (void)n; runtime_fail("unexpected IPC"); }
void ipc_out(IpcResponse *r, const void *p, uint32_t n) { (void)r; (void)p; (void)n; runtime_fail("unexpected IPC"); }
_Noreturn void ipc_unimplemented(const IpcSession *s, const IpcRequest *r) { (void)s; (void)r; runtime_fail("unexpected IPC"); }
uint32_t runtime_event_new(void) { return 1; }
uint32_t runtime_event_readable(uint32_t h) { return h; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }

static _Atomic int g_slow_start_ms;
static _Atomic int g_fail_alloc;
static _Atomic int g_ready_media;
static _Atomic int64_t g_clock_frames;
static _Atomic int g_enqueued;
static Mixer *g_rd_watch_mixer;
static _Atomic int g_rd_watch_armed;
static _Atomic int g_rd_watch_active;
static _Atomic uint64_t g_rd_watch_expected;
static _Atomic int g_rd_watch_changed;
static _Atomic int g_rd_watch_saw_dropped;

@interface SlowFakeRenderer : NSObject
@property (nonatomic) AVAudioSpatializationFormats allowedAudioSpatializationFormats;
@end
@implementation SlowFakeRenderer
- (instancetype)init {
    int delay_ms = atomic_load(&g_slow_start_ms);
    int watching = g_rd_watch_mixer != NULL &&
                   atomic_exchange_explicit(&g_rd_watch_armed, 0, memory_order_acq_rel) != 0;
    uint64_t rd0 = watching ? atomic_load_explicit(&g_rd_watch_mixer->rd, memory_order_seq_cst) : 0;
    if (watching) {
        atomic_store_explicit(&g_rd_watch_expected, rd0, memory_order_release);
        atomic_store_explicit(&g_rd_watch_active, 1, memory_order_seq_cst);
    }
    if (delay_ms > 0) {
        int elapsed = 0, post_drop_ms = 0;
        while (elapsed < delay_ms ||
               (watching && (!atomic_load_explicit(&g_rd_watch_saw_dropped, memory_order_acquire) || post_drop_ms < 20) &&
                elapsed < 4000)) {
            int chunk = 10;
            struct timespec ts = {0, (long)chunk * 1000000L};
            nanosleep(&ts, NULL);
            elapsed += chunk;
            if (watching) {
                if (atomic_load_explicit(&g_rd_watch_mixer->rd, memory_order_seq_cst) != rd0)
                    atomic_store_explicit(&g_rd_watch_changed, 1, memory_order_release);
                if (atomic_load_explicit(&g_rd_watch_mixer->transition, memory_order_acquire) == MIXER_TRANSITION_DROPPED) {
                    atomic_store_explicit(&g_rd_watch_saw_dropped, 1, memory_order_release);
                    post_drop_ms += chunk;
                }
            }
        }
    }
    if (watching) {
        if (atomic_load_explicit(&g_rd_watch_mixer->rd, memory_order_seq_cst) != rd0)
            atomic_store_explicit(&g_rd_watch_changed, 1, memory_order_release);
        if (atomic_load_explicit(&g_rd_watch_mixer->transition, memory_order_acquire) == MIXER_TRANSITION_DROPPED)
            atomic_store_explicit(&g_rd_watch_saw_dropped, 1, memory_order_release);
        /* Close the strict watch window BEFORE init returns and BEFORE start_renderer/open calls s->read(..., 0). */
        atomic_store_explicit(&g_rd_watch_active, 0, memory_order_seq_cst);
    }
    if (atomic_load(&g_fail_alloc)) return nil;
    return [super init];
}
- (AVQueuedSampleBufferRenderingStatus)status { return AVQueuedSampleBufferRenderingStatusRendering; }
- (NSError *)error { return nil; }
- (BOOL)isReadyForMoreMediaData { return atomic_load(&g_ready_media) != 0; }
- (void)enqueueSampleBuffer:(CMSampleBufferRef)sb { (void)sb; atomic_fetch_add(&g_enqueued, 1); }
- (void)flush {}
@end

@interface SlowFakeSync : NSObject
@end
@implementation SlowFakeSync
- (CMTime)currentTime { return CMTimeMake(atomic_load(&g_clock_frames), 48000); }
- (void)setRate:(float)rate { (void)rate; }
- (void)setRate:(float)rate time:(CMTime)time { (void)rate; (void)time; }
- (void)addRenderer:(id)r { (void)r; }
- (void)removeRenderer:(id)r atTime:(CMTime)t completionHandler:(void (^)(BOOL))h { (void)r; (void)t; if (h) h(YES); }
@end

static AudioObjectID g_mock_dev_id;
static AudioDeviceInfo g_mock_dev_info;
static int mock_query(AudioObjectID *id, char *name, size_t name_size, AudioDeviceInfo *out) {
    *id = g_mock_dev_id;
    snprintf(name, name_size, "MockAudio-%u", (unsigned)g_mock_dev_id);
    *out = g_mock_dev_info;
    return 1;
}
static int mock_direct(Mixer *m, int out_ch) {
    m->out_ch = out_ch;
    consumer_activate(m);
    return 1;
}

typedef struct {
    Mixer *m;
    _Atomic int stop;
    _Atomic int pushes;
    _Atomic float value;
    _Atomic int rd_violation;
} ProducerCtx;

static void *producer_thread(void *arg) {
    ProducerCtx *pc = arg;
    float block[240 * 6];
    const struct timespec step = {0, 5000000};   /* 5 ms = real-time 240f @ 48kHz */
    while (!atomic_load_explicit(&pc->stop, memory_order_acquire)) {
        float v = atomic_load_explicit(&pc->value, memory_order_relaxed);
        for (int i = 0; i < 240 * 6; i++) block[i] = v;
        int watch_before = atomic_load_explicit(&g_rd_watch_active, memory_order_seq_cst);
        uint64_t rd_before = atomic_load_explicit(&pc->m->rd, memory_order_seq_cst);
        int cons_before = atomic_load_explicit(&pc->m->consumer, memory_order_seq_cst);
        output_push(pc->m, block, 240);
        uint64_t rd_after = atomic_load_explicit(&pc->m->rd, memory_order_seq_cst);
        if (cons_before && atomic_load_explicit(&pc->m->consumer, memory_order_seq_cst)) {
            if (rd_after < rd_before) atomic_store(&pc->rd_violation, 1);
            if (watch_before && atomic_load_explicit(&g_rd_watch_active, memory_order_seq_cst) &&
                rd_after != atomic_load_explicit(&g_rd_watch_expected, memory_order_acquire))
                atomic_store(&pc->rd_violation, 1);
        }
        atomic_fetch_add_explicit(&pc->pushes, 1, memory_order_relaxed);
        nanosleep(&step, NULL);
    }
    return NULL;
}

/* Waits until producer_thread has queued at least `min_frames` (or timeout), then advances the fake clock
   incrementally until the feeder enters MIXER_TRANSITION_STEADY and reads non-zero audio. Immune to VM timer stretch
   where a single frozen clock tick could consume the only lead slot before producer prefill finishes. */
static int wait_steady_resume(Mixer *m, uint64_t min_frames, uint64_t *out_nz_before) {
    for (int i = 0; i < 400; i++) {
        uint64_t wr = atomic_load_explicit(&m->wr, memory_order_acquire);
        uint64_t rd = atomic_load_explicit(&m->rd, memory_order_acquire);
        if (wr >= rd && wr - rd >= min_frames) break;
        struct timespec ts = {0, 5000000};
        nanosleep(&ts, NULL);
    }
    uint64_t nz0 = atomic_load_explicit(&m->callback_nonzero, memory_order_acquire);
    if (out_nz_before) *out_nz_before = nz0;
    for (int i = 0; i < 400; i++) {
        if (atomic_load_explicit(&m->transition, memory_order_acquire) == MIXER_TRANSITION_STEADY &&
            atomic_load_explicit(&m->callback_nonzero, memory_order_acquire) > nz0)
            return 1;
        /* Advance fake clock by at most one 240f block per step while ring holds >= prefill so it never underruns
           and never deadlocks on a frozen clock tick. */
        uint64_t wr = atomic_load_explicit(&m->wr, memory_order_acquire);
        uint64_t rd = atomic_load_explicit(&m->rd, memory_order_acquire);
        if (wr >= rd && wr - rd >= min_frames) atomic_fetch_add(&g_clock_frames, 240);
        struct timespec ts = {0, 5000000};
        nanosleep(&ts, NULL);
    }
    return atomic_load_explicit(&m->transition, memory_order_acquire) == MIXER_TRANSITION_STEADY &&
           atomic_load_explicit(&m->callback_nonzero, memory_order_acquire) > nz0;
}

int main(void) {
    audio_system_spatial_test_set_classes([SlowFakeRenderer class], [SlowFakeSync class]);
    g_test_query_output = mock_query;
    g_test_open_direct = mock_direct;
    runtime_audio_hold(0);

    Mixer *m = calloc(1, sizeof *m);
    m->frame = 240; m->channels = 6; m->rate = 48000;
    atomic_store(&m->playing, 1);
    atomic_store(&m->fold[0], 1.0f); atomic_store(&m->fold[1], 0.7071f); atomic_store(&m->fold[2], 0.7071f);
    pthread_mutex_lock(&g_out_mu);
    g_out[0] = m;
    pthread_mutex_unlock(&g_out_mu);

    /* 1. TOTK_SPATIAL_LEAD_MS unset -> auto HAL lead (160 ms -> 230 ms, 5 ms -> 150 ms);
          explicit env override (210 ms) respected; invalid env ("999") falls back to auto. */
    atomic_store(&g_slow_start_ms, 0);
    atomic_store(&g_fail_alloc, 0);
    atomic_store(&g_ready_media, 1);
    atomic_store(&g_clock_frames, 0);
    g_mock_dev_id = 1001;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_TRANSPORT_BLUETOOTH, .channels = 2};

    unsetenv("TOTK_SPATIAL_LEAD_MS");
    audio_system_spatial_test_set_device_latency_ms(160.0);
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "env auto airpods");
    pthread_mutex_unlock(&g_out_mu);
    int lm = 0; int64_t lf = 0; double dlat = 0.0;
    audio_system_spatial_test_lead(m->system_spatial, &lm, &lf, &dlat);
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || lm != 230 || lf != 11040) {
        fprintf(stderr, "env auto airpods failed: route=%s lm=%d lf=%lld\n", audio_route_name(m->route), lm, (long long)lf);
        return 1;
    }
    pthread_mutex_lock(&g_out_mu); output_close_route(m); pthread_mutex_unlock(&g_out_mu);

    setenv("TOTK_SPATIAL_LEAD_MS", "210", 1);
    audio_system_spatial_test_set_device_latency_ms(160.0);
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "env explicit 210");
    pthread_mutex_unlock(&g_out_mu);
    audio_system_spatial_test_lead(m->system_spatial, &lm, &lf, &dlat);
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || lm != 210 || lf != 10080) {
        fprintf(stderr, "env explicit 210 failed: lm=%d lf=%lld\n", lm, (long long)lf);
        return 1;
    }
    pthread_mutex_lock(&g_out_mu); output_close_route(m); pthread_mutex_unlock(&g_out_mu);

    setenv("TOTK_SPATIAL_LEAD_MS", "999", 1);
    audio_system_spatial_test_set_device_latency_ms(160.0);
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "env invalid fallback auto");
    pthread_mutex_unlock(&g_out_mu);
    audio_system_spatial_test_lead(m->system_spatial, &lm, &lf, &dlat);
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || lm != 230 || lf != 11040) {
        fprintf(stderr, "env invalid fallback failed: lm=%d lf=%lld\n", lm, (long long)lf);
        return 1;
    }
    pthread_mutex_lock(&g_out_mu); output_close_route(m); pthread_mutex_unlock(&g_out_mu);
    unsetenv("TOTK_SPATIAL_LEAD_MS");

    /* 2. Same-route (system-spatial) device hot-switch via output_route_changed():
          wired jack (5 ms -> 150 ms) -> AirPods (160 ms -> 230 ms) -> wired jack (5 ms -> 150 ms) with continuous
          5 ms producer pushes verifying zero trims, zero overruns, and zero underruns during lead-shrink wait. */
    g_mock_dev_id = 2001;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_TRANSPORT_BUILTIN, .data_source = AUDIO_SOURCE_HEADPHONES, .channels = 2};
    audio_system_spatial_test_set_device_latency_ms(5.0);
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "wired jack");
    pthread_mutex_unlock(&g_out_mu);
    void *sp_handle = m->system_spatial;
    audio_system_spatial_test_lead(sp_handle, &lm, &lf, &dlat);
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || lm != 150 || lf != 7200) {
        fprintf(stderr, "wired jack open failed: lm=%d lf=%lld\n", lm, (long long)lf);
        return 1;
    }
    g_mock_dev_id = 2002;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_TRANSPORT_BLUETOOTH, .channels = 2};
    audio_system_spatial_test_set_device_latency_ms(160.0);
    output_route_changed(NULL);
    for (int i = 0; i < 100; i++) {
        audio_system_spatial_test_lead(m->system_spatial, &lm, &lf, &dlat);
        if (lm == 230 && lf == 11040) break;
        struct timespec ts = {0, 5000000};
        nanosleep(&ts, NULL);
    }
    if (m->system_spatial != sp_handle || m->device != 2002 || lm != 230 || lf != 11040 ||
        atomic_load(&m->overruns) != 0 || atomic_load(&m->underruns) != 0) {
        fprintf(stderr, "output_route_changed wired->AirPods failed: same_handle=%d dev=%u lm=%d lf=%lld over=%llu under=%llu\n",
                m->system_spatial == sp_handle, (unsigned)m->device, lm, (long long)lf,
                (unsigned long long)atomic_load(&m->overruns), (unsigned long long)atomic_load(&m->underruns));
        return 1;
    }
    /* Enter steady playback on AirPods (230 ms lead), then hot-switch back to wired (150 ms lead) while producer
       keeps pushing 240f/5ms during the 140 ms excess-lead drain window: must trigger 0 trims, 0 overruns, 0 underruns. */
    ProducerCtx pc2 = {.m = m};
    atomic_store(&pc2.stop, 0); atomic_store(&pc2.pushes, 0); atomic_store(&pc2.value, 0.5f); atomic_store(&pc2.rd_violation, 0);
    pthread_t pt2;
    if (pthread_create(&pt2, NULL, producer_thread, &pc2) != 0) runtime_fail("producer2 pthread");
    uint64_t nz_air = 0;
    if (!wait_steady_resume(m, 960, &nz_air)) {
        fprintf(stderr, "AirPods steady playback setup failed: trans=%d nz=%llu->%llu pushes=%d\n",
                atomic_load(&m->transition), (unsigned long long)nz_air,
                (unsigned long long)atomic_load(&m->callback_nonzero), atomic_load(&pc2.pushes));
        atomic_store(&pc2.stop, 1); pthread_join(pt2, NULL);
        return 1;
    }
    id r_before_shrink = CFBridgingRelease(audio_system_spatial_test_renderer(m->system_spatial));
    uint64_t trims_s0 = atomic_load(&m->trims), over_s0 = atomic_load(&m->overruns), under_s0 = atomic_load(&m->underruns);
    g_mock_dev_id = 2001;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_TRANSPORT_BUILTIN, .data_source = AUDIO_SOURCE_HEADPHONES, .channels = 2};
    audio_system_spatial_test_set_device_latency_ms(5.0);
    output_route_changed(NULL);
    for (int i = 0; i < 100; i++) {
        audio_system_spatial_test_lead(m->system_spatial, &lm, &lf, &dlat);
        if (lm == 150 && lf == 7200) break;
        struct timespec ts = {0, 5000000};
        nanosleep(&ts, NULL);
    }
    /* Hold clock steady for 140 ms (~28 pushes = 6720 frames > max_backlog) while renderer drains excess 80 ms lead. */
    { struct timespec ts = {0, 140000000}; nanosleep(&ts, NULL); }
    id r_after_shrink = CFBridgingRelease(audio_system_spatial_test_renderer(m->system_spatial));
    if (m->system_spatial != sp_handle || r_after_shrink != r_before_shrink || lm != 150 || lf != 7200 ||
        atomic_load_explicit(&m->transition, memory_order_acquire) != MIXER_TRANSITION_ACTIVE ||
        atomic_load(&m->trims) != trims_s0 || atomic_load(&m->overruns) != over_s0 || atomic_load(&m->underruns) != under_s0) {
        fprintf(stderr, "AirPods->wired lead-shrink drain failed: same_r=%d lm=%d trans=%d trims=%llu->%llu over=%llu->%llu under=%llu->%llu\n",
                r_after_shrink == r_before_shrink, lm, atomic_load(&m->transition),
                (unsigned long long)trims_s0, (unsigned long long)atomic_load(&m->trims),
                (unsigned long long)over_s0, (unsigned long long)atomic_load(&m->overruns),
                (unsigned long long)under_s0, (unsigned long long)atomic_load(&m->underruns));
        r_before_shrink = nil; r_after_shrink = nil;
        atomic_store(&pc2.stop, 1); pthread_join(pt2, NULL);
        return 1;
    }
    r_before_shrink = nil; r_after_shrink = nil;
    /* Advance clock past the drained 80 ms excess so feeder resumes steady consumption with 0 trims/overruns/underruns. */
    uint64_t nz_wired = 0;
    int wired_resumed = wait_steady_resume(m, 960, &nz_wired);
    atomic_store(&pc2.stop, 1);
    pthread_join(pt2, NULL);
    if (!wired_resumed ||
        atomic_load(&m->trims) != trims_s0 || atomic_load(&m->overruns) != over_s0 || atomic_load(&m->underruns) != under_s0) {
        fprintf(stderr, "AirPods->wired post-shrink resume failed: trans=%d nz=%llu->%llu trims=%llu over=%llu under=%llu\n",
                atomic_load(&m->transition), (unsigned long long)nz_wired, (unsigned long long)atomic_load(&m->callback_nonzero),
                (unsigned long long)atomic_load(&m->trims), (unsigned long long)atomic_load(&m->overruns),
                (unsigned long long)atomic_load(&m->underruns));
        return 1;
    }
    pthread_mutex_lock(&g_out_mu); output_close_route(m); pthread_mutex_unlock(&g_out_mu);

    /* 3a. Slow start_renderer() (>400 ms, here 450 ms) during startup with concurrent 5 ms producer pushes (>RING_FRAMES):
           must produce 0 overruns, 0 trims, 0 underruns, keep m->rd strictly unchanged while ring overflows into
           MIXER_TRANSITION_DROPPED (before feeder starts), and resume cleanly. */
    g_mock_dev_id = 2002;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_TRANSPORT_BLUETOOTH, .channels = 2};
    audio_system_spatial_test_set_device_latency_ms(160.0);
    ProducerCtx pc = {.m = m};
    atomic_store(&pc.stop, 0);
    atomic_store(&pc.pushes, 0);
    atomic_store(&pc.value, 0.25f);
    atomic_store(&pc.rd_violation, 0);
    atomic_store(&m->overruns, 0);
    atomic_store(&m->underruns, 0);
    atomic_store(&m->trims, 0);
    atomic_store(&m->trimmed_frames, 0);
    atomic_store(&g_slow_start_ms, 450);
    atomic_store(&g_fail_alloc, 0);
    atomic_store(&g_clock_frames, 0);
    g_rd_watch_mixer = m;
    atomic_store_explicit(&g_rd_watch_changed, 0, memory_order_release);
    atomic_store_explicit(&g_rd_watch_saw_dropped, 0, memory_order_release);
    pthread_t pt;
    if (pthread_create(&pt, NULL, producer_thread, &pc) != 0) runtime_fail("producer pthread");
    /* Let producer run briefly before open so ring starts warm. */
    { struct timespec ts = {0, 20000000}; nanosleep(&ts, NULL); }
    int pushes_before = atomic_load(&pc.pushes);
    atomic_store_explicit(&g_rd_watch_armed, 1, memory_order_release);
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "slow startup >400ms");
    pthread_mutex_unlock(&g_out_mu);
    atomic_store_explicit(&g_rd_watch_armed, 0, memory_order_release);
    int pushes_during = atomic_load(&pc.pushes) - pushes_before;
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || pushes_during < 69 ||
        !atomic_load_explicit(&g_rd_watch_saw_dropped, memory_order_acquire) ||
        atomic_load_explicit(&g_rd_watch_changed, memory_order_acquire) != 0 ||
        atomic_load(&m->overruns) != 0 || atomic_load(&m->trims) != 0 || atomic_load(&m->underruns) != 0 ||
        atomic_load(&pc.rd_violation) != 0) {
        fprintf(stderr, "slow startup >400ms failed: route=%s pushes=%d saw_drop=%d rd_chg=%d over=%llu trims=%llu under=%llu rd_viol=%d\n",
                audio_route_name(m->route), pushes_during,
                atomic_load(&g_rd_watch_saw_dropped), atomic_load(&g_rd_watch_changed),
                (unsigned long long)atomic_load(&m->overruns), (unsigned long long)atomic_load(&m->trims),
                (unsigned long long)atomic_load(&m->underruns), atomic_load(&pc.rd_violation));
        atomic_store(&pc.stop, 1); pthread_join(pt, NULL);
        return 1;
    }
    /* Wait for fresh prefill (>= 20 ms) and advance fake clock so feeder pulls real frames and exits transition.
       Use atomic callback_nonzero + transition == MIXER_TRANSITION_STEADY (never reading non-atomic m->ready cross-thread). */
    atomic_store(&pc.value, 0.75f);
    uint64_t nz_before_3a = 0;
    if (!wait_steady_resume(m, 960, &nz_before_3a) ||
        atomic_load(&m->overruns) != 0 || atomic_load(&m->trims) != 0 || atomic_load(&m->underruns) != 0) {
        fprintf(stderr, "post-slow-startup resume failed: trans=%d nz=%llu->%llu over=%llu trims=%llu under=%llu\n",
                atomic_load(&m->transition), (unsigned long long)nz_before_3a,
                (unsigned long long)atomic_load(&m->callback_nonzero),
                (unsigned long long)atomic_load(&m->overruns), (unsigned long long)atomic_load(&m->trims),
                (unsigned long long)atomic_load(&m->underruns));
        atomic_store(&pc.stop, 1); pthread_join(pt, NULL);
        return 1;
    }

    /* 3b. Slow mid-playback automatic flush rebuild (>400 ms) while producer keeps pushing every 5 ms: 0 overruns. */
    id r_mid = CFBridgingRelease(audio_system_spatial_test_renderer(m->system_spatial));
    atomic_store(&g_clock_frames, 0);
    [NSNotificationCenter.defaultCenter
        postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                      object:r_mid];
    unsigned long long fl = 0, fail = 0; unsigned cf = 99;
    for (int i = 0; i < 200; i++) {
        audio_system_spatial_test_stats(m->system_spatial, &fl, &fail, &cf);
        id r_now = CFBridgingRelease(audio_system_spatial_test_renderer(m->system_spatial));
        int rebuilt = (fl >= 1 && r_now != nil && r_now != r_mid);
        r_now = nil;
        if (rebuilt) break;
        struct timespec ts = {0, 10000000};
        nanosleep(&ts, NULL);
    }
    r_mid = nil;
    uint64_t nz_before_3b = 0;
    if (fl < 1 || !wait_steady_resume(m, 960, &nz_before_3b) ||
        atomic_load(&m->overruns) != 0 || atomic_load(&m->trims) != 0 || atomic_load(&m->underruns) != 0) {
        fprintf(stderr, "slow mid-playback flush rebuild failed: fl=%llu trans=%d nz=%llu->%llu over=%llu trims=%llu under=%llu\n",
                fl, atomic_load(&m->transition), (unsigned long long)nz_before_3b,
                (unsigned long long)atomic_load(&m->callback_nonzero),
                (unsigned long long)atomic_load(&m->overruns), (unsigned long long)atomic_load(&m->trims),
                (unsigned long long)atomic_load(&m->underruns));
        atomic_store(&pc.stop, 1); pthread_join(pt, NULL);
        return 1;
    }
    pthread_mutex_lock(&g_out_mu); output_close_route(m); pthread_mutex_unlock(&g_out_mu);

    /* 3c. Slow startup (>400 ms) that FAILS must still produce 0 overruns, keep m->rd unchanged, and fall back to stereo. */
    atomic_store(&g_slow_start_ms, 450);
    atomic_store(&g_fail_alloc, 1);
    atomic_store_explicit(&g_rd_watch_changed, 0, memory_order_release);
    atomic_store_explicit(&g_rd_watch_saw_dropped, 0, memory_order_release);
    atomic_store_explicit(&g_rd_watch_armed, 1, memory_order_release);
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "slow startup failure fallback");
    pthread_mutex_unlock(&g_out_mu);
    atomic_store_explicit(&g_rd_watch_armed, 0, memory_order_release);
    atomic_store(&pc.stop, 1);
    pthread_join(pt, NULL);
    if (m->route != AUDIO_ROUTE_STEREO || m->out_ch != 2 || m->system_spatial != NULL ||
        atomic_load_explicit(&g_rd_watch_changed, memory_order_acquire) != 0 ||
        atomic_load(&m->overruns) != 0) {
        fprintf(stderr, "slow startup failure fallback failed: route=%s out_ch=%d sp=%p rd_chg=%d over=%llu\n",
                audio_route_name(m->route), m->out_ch, m->system_spatial,
                atomic_load(&g_rd_watch_changed), (unsigned long long)atomic_load(&m->overruns));
        return 1;
    }

    /* 4. Steady-state real stall (transition == STEADY, consumer == 1) MUST still count overruns. */
    float dummy[240 * 6] = {0};
    float out[240 * 2] = {0};
    for (int i = 0; i < 4; i++) output_push(m, dummy, 240);
    ring_read(m, out, 240, 2);   /* enters steady state: m->ready = 1, m->transition = STEADY */
    if (!m->ready || atomic_load(&m->transition) != MIXER_TRANSITION_STEADY) {
        fprintf(stderr, "steady-state setup failed: ready=%d trans=%d\n", m->ready, atomic_load(&m->transition));
        return 1;
    }
    for (int i = 0; i < 80; i++) output_push(m, dummy, 240);   /* 19200 frames > RING_FRAMES (16384) */
    if (atomic_load(&m->overruns) == 0) {
        fprintf(stderr, "steady-state real stall failed to record overruns\n");
        return 1;
    }

    /* 5. High TOTK_AUDIO_PREFILL_MS=500 (> RING_FRAMES = 341.3 ms):
          (a) mixer_prefill_cap(m, 512) reserves headroom below whole-block ring_cap (15360 = 64 blocks), so a
              512-frame callback running every 3 pushes of 240f (720f) reliably reaches ready and plays audio with
              zero DROPPED clear-ring loops, zero overruns, and zero underruns;
          (b) device pacing with 500 ms prefill also respects mixer_prefill_cap and allows steady rendering. */
    pthread_mutex_lock(&g_out_mu); output_close_route(m); pthread_mutex_unlock(&g_out_mu);
    g_test_prefill_blocks = prefill_blocks_for("500");   /* 100 blocks = 24000 frames > RING_FRAMES */
    if (g_test_prefill_blocks != 100 || mixer_ring_cap(m) != 16320 || mixer_prefill_cap(m, 512) != 15360) {
        fprintf(stderr, "high prefill setup failed: blocks=%d cap=%llu pcap=%llu\n",
                g_test_prefill_blocks, (unsigned long long)mixer_ring_cap(m),
                (unsigned long long)mixer_prefill_cap(m, 512));
        return 1;
    }
    m->out_ch = 6;
    atomic_store(&m->overruns, 0);
    atomic_store(&m->underruns, 0);
    atomic_store(&m->trims, 0);
    consumer_activate(m);
    float tone6[240 * 6];
    for (int i = 0; i < 240 * 6; i++) tone6[i] = 0.5f;
    float out512[512 * 6] = {0};
    int became_ready = 0;
    for (int iter = 0; iter < 30; iter++) {
        for (int p = 0; p < 3; p++) output_push(m, tone6, 240);   /* 720f burst per 512f (~10.7 ms) callback */
        if (atomic_load_explicit(&m->transition, memory_order_acquire) == MIXER_TRANSITION_DROPPED) {
            fprintf(stderr, "TOTK_AUDIO_PREFILL_MS=500 512f burst triggered DROPPED loop at iter %d\n", iter);
            return 1;
        }
        ring_read(m, out512, 512, 6);
        if (m->ready) { became_ready = 1; break; }
    }
    if (!became_ready || atomic_load(&m->transition) != MIXER_TRANSITION_STEADY ||
        fabsf(out512[0] - 0.5f) > 1e-6f || atomic_load(&m->overruns) != 0 ||
        atomic_load(&m->underruns) != 0 || atomic_load(&m->trims) != 0) {
        fprintf(stderr, "TOTK_AUDIO_PREFILL_MS=500 512f callback failed: ready=%d trans=%d out0=%g over=%llu under=%llu trims=%llu\n",
                became_ready, atomic_load(&m->transition), out512[0],
                (unsigned long long)atomic_load(&m->overruns), (unsigned long long)atomic_load(&m->underruns),
                (unsigned long long)atomic_load(&m->trims));
        return 1;
    }
    /* Verify device pacing with 500 ms prefill also uses mixer_prefill_cap and renders when room opens. */
    if (semaphore_create(mach_task_self(), &m->pace_sem, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) runtime_fail("sem");
    m->pace_sem_ok = m->paced = 1;
    atomic_store(&m->period, 512u);
    AudioRenderer r500 = {.mixer = m};
    if (audio_mixer_pace(&r500) != 1) {   /* backlog is 15360 - 512 = 14848, + 240 <= 15872 target -> must render */
        fprintf(stderr, "TOTK_AUDIO_PREFILL_MS=500 pacing failed to allow fill up to target\n");
        return 1;
    }
    m->pace_sem_ok = m->paced = 0;
    semaphore_destroy(mach_task_self(), m->pace_sem);
    g_test_prefill_blocks = -1;

    pthread_mutex_lock(&g_out_mu);
    output_close_route(m);
    g_out[0] = NULL;
    pthread_mutex_unlock(&g_out_mu);
    free(m);
    puts("mixer spatial integration ok");
    return 0;
}
'''


SPATIAL_IOS_RESILIENCE_HARNESS = r'''
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "audio_spatial.h"

extern void audio_system_spatial_test_set_classes(Class renderer_cls, Class sync_cls);
extern void *audio_system_spatial_test_renderer(void *handle);
extern void *audio_system_spatial_test_sync(void *handle);
extern void audio_system_spatial_test_stats(void *handle, unsigned long long *flushes, unsigned long long *failures,
                                            unsigned *consecutive_failures);
extern void audio_system_spatial_test_set_stall_ns(uint64_t ns);
extern void audio_system_spatial_test_set_device_latency_ms(double ms);
extern void audio_system_spatial_test_lead(void *handle, int *lead_ms, int64_t *lead_frames, double *dev_lat_ms);

static _Atomic int g_ready_media;
static _Atomic int g_enqueued_count;
static _Atomic int64_t g_clock_frames;
static _Atomic int g_renderer_inits, g_renderer_deallocs, g_renderer_flushes;
static _Atomic int g_sync_inits, g_sync_deallocs, g_sync_add_count, g_sync_remove_count;
static _Atomic int g_sync_rate0_count, g_sync_rate1_zero_count;
static _Atomic int g_audio_read_calls, g_drain_calls, g_failed_cb_count;

@interface MockSpatialRenderer : NSObject {
    BOOL _counted;
}
@property (nonatomic) AVAudioSpatializationFormats allowedAudioSpatializationFormats;
@end
@implementation MockSpatialRenderer
- (instancetype)init {
    self = [super init];
    if (self) { _counted = YES; atomic_fetch_add(&g_renderer_inits, 1); }
    return self;
}
- (void)dealloc {
    if (_counted) atomic_fetch_add(&g_renderer_deallocs, 1);
}
- (AVQueuedSampleBufferRenderingStatus)status { return AVQueuedSampleBufferRenderingStatusRendering; }
- (NSError *)error { return nil; }
- (BOOL)isReadyForMoreMediaData { return atomic_load(&g_ready_media) != 0; }
- (void)enqueueSampleBuffer:(CMSampleBufferRef)sb { (void)sb; atomic_fetch_add(&g_enqueued_count, 1); }
- (void)flush { atomic_fetch_add(&g_renderer_flushes, 1); }
@end

@interface MockSpatialSync : NSObject {
    BOOL _counted;
    _Atomic float _rate;
}
@property (nonatomic) float rate;
- (void)simulateRate:(float)rate;
@end
@implementation MockSpatialSync
- (instancetype)init {
    self = [super init];
    if (self) { _counted = YES; atomic_store(&_rate, 0.0f); atomic_fetch_add(&g_sync_inits, 1); }
    return self;
}
- (void)dealloc {
    if (_counted) atomic_fetch_add(&g_sync_deallocs, 1);
}
- (CMTime)currentTime { return CMTimeMake(atomic_load(&g_clock_frames), 48000); }
- (float)rate { return atomic_load(&_rate); }
- (void)setRate:(float)rate {
    atomic_store(&_rate, rate);
    if (rate == 0.0f) atomic_fetch_add(&g_sync_rate0_count, 1);
}
- (void)simulateRate:(float)rate { atomic_store(&_rate, rate); }
- (void)setRate:(float)rate time:(CMTime)time {
    atomic_store(&_rate, rate);
    if (rate == 1.0f && CMTIME_COMPARE_INLINE(time, ==, kCMTimeZero))
        atomic_fetch_add(&g_sync_rate1_zero_count, 1);
}
- (void)addRenderer:(id)r { (void)r; atomic_fetch_add(&g_sync_add_count, 1); }
- (void)removeRenderer:(id)r atTime:(CMTime)t completionHandler:(void (^)(BOOL))h {
    (void)r; (void)t;
    atomic_fetch_add(&g_sync_remove_count, 1);
    if (h) h(YES);
}
@end

static unsigned mock_read(void *ctx, float *dst, unsigned frames) {
    (void)ctx;
    if (!frames || !dst) {
        atomic_fetch_add(&g_drain_calls, 1);
        return 0;
    }
    atomic_fetch_add(&g_audio_read_calls, 1);
    memset(dst, 0, (size_t)frames * 6 * sizeof(float));
    return frames;
}
static void on_fail_cb(void *ctx) {
    _Atomic int *flag = ctx;
    atomic_fetch_add(&g_failed_cb_count, 1);
    atomic_store(flag, 1);
}
static void sleep_ms(long ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

int main(void) {
    audio_system_spatial_test_set_classes([MockSpatialRenderer class], [MockSpatialSync class]);
    audio_system_spatial_test_set_stall_ns(0);

    /* (a) AVSampleBufferRenderSynchronizerRateDidChangeNotification with rate==0 triggers full renderer+sync rebuild,
       while rate==1 leaves the running renderer untouched and stale notifications on the old sync are ignored. */
    @autoreleasepool {
        _Atomic int dead = 0;
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 240);
        atomic_store(&g_audio_read_calls, 0);
        atomic_store(&g_drain_calls, 0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, mock_read, on_fail_cb, &dead);
        if (!sh) { fprintf(stderr, "rate-drop open failed\n"); return 1; }
        for (int i = 0; i < 100 && atomic_load(&g_audio_read_calls) == 0; i++) sleep_ms(2);
        if (atomic_load(&g_audio_read_calls) == 0) { fprintf(stderr, "rate-drop never fed\n"); return 1; }

        MockSpatialRenderer *r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        MockSpatialSync *s1 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        int r_inits0 = atomic_load(&g_renderer_inits);
        int s_inits0 = atomic_load(&g_sync_inits);
        int s_rem0 = atomic_load(&g_sync_remove_count);
        int s_r1_0 = atomic_load(&g_sync_rate1_zero_count);

        /* rate==1 notification must not trigger a rebuild. */
        [s1 simulateRate:1.0f];
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferRenderSynchronizerRateDidChangeNotification
                          object:s1];
        sleep_ms(40);
        if (atomic_load(&g_renderer_inits) != r_inits0 || atomic_load(&g_sync_inits) != s_inits0) {
            fprintf(stderr, "rate==1 triggered spurious rebuild\n");
            return 1;
        }

        /* rate==0 notification must trigger full renderer + sync rebuild. */
        atomic_store(&g_clock_frames, 0);
        [s1 simulateRate:0.0f];
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferRenderSynchronizerRateDidChangeNotification
                          object:s1];
        for (int i = 0; i < 200; i++) {
            if (atomic_load(&g_sync_rate1_zero_count) > s_r1_0) break;
            sleep_ms(5);
        }
        MockSpatialRenderer *r2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        MockSpatialSync *s2 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        if (!r2 || !s2 || r2 == r1 || s2 == s1 ||
            atomic_load(&g_renderer_inits) != r_inits0 + 1 ||
            atomic_load(&g_sync_inits) != s_inits0 + 1 ||
            atomic_load(&g_sync_remove_count) != s_rem0 + 1 ||
            atomic_load(&g_sync_rate1_zero_count) != s_r1_0 + 1 ||
            atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "rate==0 did not cleanly rebuild renderer+sync (r=%d s=%d dead=%d)\n",
                    atomic_load(&g_renderer_inits) - r_inits0, atomic_load(&g_sync_inits) - s_inits0, atomic_load(&dead));
            return 1;
        }

        /* Stale notification on old sync s1 must not cause a second rebuild. */
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferRenderSynchronizerRateDidChangeNotification
                          object:s1];
        sleep_ms(40);
        if (atomic_load(&g_renderer_inits) != r_inits0 + 1 || atomic_load(&g_sync_inits) != s_inits0 + 1) {
            fprintf(stderr, "stale sync observer triggered spurious rebuild\n");
            return 1;
        }

        /* Advancing the rebuilt sync clock resumes feeding. */
        int reads_before = atomic_load(&g_audio_read_calls);
        int enq_before = atomic_load(&g_enqueued_count);
        atomic_store(&g_clock_frames, 480);
        for (int i = 0; i < 100 && atomic_load(&g_audio_read_calls) <= reads_before; i++) sleep_ms(2);
        if (atomic_load(&g_audio_read_calls) <= reads_before || atomic_load(&g_enqueued_count) <= enq_before) {
            fprintf(stderr, "rate==0 rebuild did not resume feeding\n");
            return 1;
        }
        r1 = nil; s1 = nil; r2 = nil; s2 = nil;
        audio_system_spatial_close(sh);
    }

    /* (a2) Repeated rate==0 drops with zero clock progress must cap rebuilds and fall back to stereo via on_fail. */
    @autoreleasepool {
        _Atomic int dead = 0;
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 0);
        atomic_store(&g_audio_read_calls, 0);
        audio_system_spatial_test_set_stall_ns(0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, mock_read, on_fail_cb, &dead);
        if (!sh) { fprintf(stderr, "rate-drop cap open failed\n"); return 1; }
        for (int round = 0; round < 10 && !atomic_load(&dead); round++) {
            MockSpatialSync *cur = CFBridgingRelease(audio_system_spatial_test_sync(sh));
            int r1_before = atomic_load(&g_sync_rate1_zero_count);
            [cur simulateRate:0.0f];
            [NSNotificationCenter.defaultCenter
                postNotificationName:AVSampleBufferRenderSynchronizerRateDidChangeNotification
                              object:cur];
            for (int i = 0; i < 200 && !atomic_load(&dead) && atomic_load(&g_sync_rate1_zero_count) == r1_before; i++)
                sleep_ms(5);
            cur = nil;
        }
        for (int i = 0; i < 100 && !atomic_load(&dead); i++) sleep_ms(5);
        audio_system_spatial_close(sh);
        if (!atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 1) {
            fprintf(stderr, "repeated rate==0 without progress did not fall back: dead=%d cb=%d\n",
                    atomic_load(&dead), atomic_load(&g_failed_cb_count));
            return 1;
        }
    }

    /* (b) audio_system_spatial_set_paused(1/0): pausing stops feeding cleanly without triggering stall or fallback,
       and resuming rebuilds renderer+sync and resumes feeding. */
    @autoreleasepool {
        _Atomic int dead = 0;
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 240);
        atomic_store(&g_audio_read_calls, 0);
        atomic_store(&g_enqueued_count, 0);
        audio_system_spatial_test_set_stall_ns(40000000ull);   /* 40 ms: paused clock freeze must never trip watchdog */
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, mock_read, on_fail_cb, &dead);
        if (!sh) { fprintf(stderr, "pause/resume open failed\n"); return 1; }
        for (int i = 0; i < 100 && atomic_load(&g_audio_read_calls) == 0; i++) sleep_ms(2);
        MockSpatialRenderer *r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        MockSpatialSync *s1 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        int r0_before = atomic_load(&g_sync_rate0_count);

        audio_system_spatial_set_paused(sh, 1);
        sleep_ms(25);
        int enq_paused = atomic_load(&g_enqueued_count);
        sleep_ms(120);   /* > 3x stall threshold while paused: must stay alive and enqueue nothing */
        if (atomic_load(&g_sync_rate0_count) <= r0_before ||
            atomic_load(&g_enqueued_count) != enq_paused ||
            atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "paused state violated: r0=%d->%d enq=%d->%d dead=%d cb=%d\n",
                    r0_before, atomic_load(&g_sync_rate0_count), enq_paused, atomic_load(&g_enqueued_count),
                    atomic_load(&dead), atomic_load(&g_failed_cb_count));
            return 1;
        }

        int r_inits_before = atomic_load(&g_renderer_inits);
        int s_inits_before = atomic_load(&g_sync_inits);
        int s_r1_before = atomic_load(&g_sync_rate1_zero_count);
        int reads_before = atomic_load(&g_audio_read_calls);
        atomic_store(&g_clock_frames, 0);
        audio_system_spatial_test_set_stall_ns(0);
        audio_system_spatial_set_paused(sh, 0);
        for (int i = 0; i < 200; i++) {
            if (atomic_load(&g_sync_rate1_zero_count) > s_r1_before) break;
            sleep_ms(5);
        }
        MockSpatialRenderer *r2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        MockSpatialSync *s2 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        if (!r2 || !s2 || r2 == r1 || s2 == s1 ||
            atomic_load(&g_renderer_inits) <= r_inits_before ||
            atomic_load(&g_sync_inits) <= s_inits_before ||
            atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "resume did not rebuild renderer+sync cleanly (r_delta=%d s_delta=%d dead=%d)\n",
                    atomic_load(&g_renderer_inits) - r_inits_before, atomic_load(&g_sync_inits) - s_inits_before,
                    atomic_load(&dead));
            return 1;
        }
        atomic_store(&g_clock_frames, 480);
        for (int i = 0; i < 100 && atomic_load(&g_audio_read_calls) <= reads_before; i++) sleep_ms(2);
        if (atomic_load(&g_audio_read_calls) <= reads_before || atomic_load(&g_enqueued_count) <= enq_paused) {
            fprintf(stderr, "resume did not restart audio feeding\n");
            return 1;
        }
        r1 = nil; s1 = nil; r2 = nil; s2 = nil;
        audio_system_spatial_close(sh);
    }

    /* (a2) Repeated rate==0 drops with zero clock progress must cap rebuilds and fall back to stereo via on_fail. */
    @autoreleasepool {
        _Atomic int dead = 0;
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 0);
        atomic_store(&g_audio_read_calls, 0);
        audio_system_spatial_test_set_stall_ns(0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, mock_read, on_fail_cb, &dead);
        if (!sh) { fprintf(stderr, "rate-drop cap open failed\n"); return 1; }
        for (int round = 0; round < 10 && !atomic_load(&dead); round++) {
            MockSpatialSync *cur = CFBridgingRelease(audio_system_spatial_test_sync(sh));
            int r1_before = atomic_load(&g_sync_rate1_zero_count);
            [cur simulateRate:0.0f];
            [NSNotificationCenter.defaultCenter
                postNotificationName:AVSampleBufferRenderSynchronizerRateDidChangeNotification
                              object:cur];
            for (int i = 0; i < 200 && !atomic_load(&dead) && atomic_load(&g_sync_rate1_zero_count) == r1_before; i++)
                sleep_ms(5);
            cur = nil;
        }
        for (int i = 0; i < 100 && !atomic_load(&dead); i++) sleep_ms(5);
        audio_system_spatial_close(sh);
        if (!atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 1) {
            fprintf(stderr, "repeated rate==0 without progress did not fall back: dead=%d cb=%d\n",
                    atomic_load(&dead), atomic_load(&g_failed_cb_count));
            return 1;
        }
    }

    /* (c) Clock-stall watchdog: a single frozen-clock stall rebuilds cleanly and recovers when the clock advances;
       3 consecutive stalls give up and invoke on_fail once (stereo fallback). */
    @autoreleasepool {
        audio_system_spatial_test_set_stall_ns(60000000ull);   /* 60 ms */

        /* c1. Single stall triggers rebuild; advancing clock afterwards prevents fallback. */
        _Atomic int dead = 0;
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 240);
        atomic_store(&g_audio_read_calls, 0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, mock_read, on_fail_cb, &dead);
        if (!sh) { fprintf(stderr, "stall c1 open failed\n"); return 1; }
        MockSpatialRenderer *r1 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        MockSpatialSync *s1 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        int r_inits0 = atomic_load(&g_renderer_inits);
        int s_r1_0 = atomic_load(&g_sync_rate1_zero_count);
        for (int i = 0; i < 100; i++) {
            if (atomic_load(&g_sync_rate1_zero_count) > s_r1_0) break;
            sleep_ms(5);
        }
        MockSpatialRenderer *r2 = CFBridgingRelease(audio_system_spatial_test_renderer(sh));
        MockSpatialSync *s2 = CFBridgingRelease(audio_system_spatial_test_sync(sh));
        if (!r2 || !s2 || r2 == r1 || s2 == s1 || atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "stall c1 did not rebuild on single clock stall (r_delta=%d dead=%d)\n",
                    atomic_load(&g_renderer_inits) - r_inits0, atomic_load(&dead));
            return 1;
        }
        /* Keep clock moving for > 3x stall window: must remain alive with no fallback. */
        int64_t f = 480;
        for (int step = 0; step < 20; step++) {
            f += 480;
            atomic_store(&g_clock_frames, f);
            sleep_ms(10);
        }
        if (atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 0) {
            fprintf(stderr, "stall c1 fell back despite advancing clock\n");
            return 1;
        }
        r1 = nil; s1 = nil; r2 = nil; s2 = nil;
        audio_system_spatial_close(sh);

        /* c2. Persistent frozen clock trips 3 stalls and triggers stereo fallback (on_fail) once. */
        atomic_store(&dead, 0);
        atomic_store(&g_failed_cb_count, 0);
        atomic_store(&g_ready_media, 1);
        atomic_store(&g_clock_frames, 240);
        int r_inits_c2 = atomic_load(&g_renderer_inits);
        sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, mock_read, on_fail_cb, &dead);
        if (!sh) { fprintf(stderr, "stall c2 open failed\n"); return 1; }
        for (int i = 0; i < 400 && !atomic_load(&dead); i++) sleep_ms(5);
        audio_system_spatial_close(sh);
        int rebuilds_c2 = atomic_load(&g_renderer_inits) - r_inits_c2 - 1;
        if (!atomic_load(&dead) || atomic_load(&g_failed_cb_count) != 1 || rebuilds_c2 < 2) {
            fprintf(stderr, "stall c2 3-stall fallback failed: dead=%d cb=%d rebuilds=%d\n",
                    atomic_load(&dead), atomic_load(&g_failed_cb_count), rebuilds_c2);
            return 1;
        }
        audio_system_spatial_test_set_stall_ns(0);
    }

    /* (e) Dynamic device latency lead (160ms AirPods -> 230ms, 5ms wired -> 150ms, explicit 180ms override,
           and device hot-switch wired -> AirPods triggering clean rebuild + Multichannel spatial format). */
    _Atomic int dead_dyn = 0;
    atomic_store(&g_ready_media, 1);
    atomic_store(&g_clock_frames, 0);
    atomic_store(&g_failed_cb_count, 0);
    audio_system_spatial_test_set_stall_ns(0);
    audio_system_spatial_test_set_device_latency_ms(5.0);
    void *h_dyn = audio_system_spatial_open(48000, 6, 240, 0, 1.0f, mock_read, on_fail_cb, &dead_dyn);
    if (!h_dyn) { fprintf(stderr, "dynamic lead open failed\n"); return 1; }
    int lms = 0; int64_t lfr = 0; double dlat = -1.0;
    audio_system_spatial_test_lead(h_dyn, &lms, &lfr, &dlat);
    id r_wired = CFBridgingRelease(audio_system_spatial_test_renderer(h_dyn));
    if (lms != 150 || lfr != 7200 || ((MockSpatialRenderer *)r_wired).allowedAudioSpatializationFormats != AVAudioSpatializationFormatMultichannel) {
        fprintf(stderr, "wired auto lead/format mismatch: lms=%d lfr=%lld fmt=%lu\n",
                lms, (long long)lfr, (unsigned long)((MockSpatialRenderer *)r_wired).allowedAudioSpatializationFormats);
        audio_system_spatial_close(h_dyn);
        return 1;
    }
    int r1_before_swap = atomic_load(&g_sync_rate1_zero_count);
    audio_system_spatial_test_set_device_latency_ms(160.0);
    audio_system_spatial_device_changed(h_dyn);
    for (int i = 0; i < 100 && atomic_load(&g_sync_rate1_zero_count) <= r1_before_swap; i++) {
        struct timespec ts = {0, 5000000};
        nanosleep(&ts, NULL);
    }
    audio_system_spatial_test_lead(h_dyn, &lms, &lfr, &dlat);
    id r_airpods = CFBridgingRelease(audio_system_spatial_test_renderer(h_dyn));
    if (lms != 230 || lfr != 11040 || r_airpods == nil || r_airpods == r_wired) {
        fprintf(stderr, "wired->AirPods hot-switch failed: lms=%d lfr=%lld same=%d\n",
                lms, (long long)lfr, r_airpods == r_wired);
        audio_system_spatial_close(h_dyn);
        return 1;
    }
    r_wired = nil;
    r_airpods = nil;
    audio_system_spatial_close(h_dyn);

    /* Explicit override (180ms) must ignore 160ms device latency. */
    void *h_exp = audio_system_spatial_open(48000, 6, 240, 180, 1.0f, mock_read, on_fail_cb, &dead_dyn);
    if (!h_exp) { fprintf(stderr, "explicit lead open failed\n"); return 1; }
    audio_system_spatial_test_lead(h_exp, &lms, &lfr, &dlat);
    audio_system_spatial_close(h_exp);
    if (lms != 180 || lfr != 8640) {
        fprintf(stderr, "explicit lead override mismatch: lms=%d lfr=%lld\n", lms, (long long)lfr);
        return 1;
    }

    if (atomic_load(&g_renderer_deallocs) != atomic_load(&g_renderer_inits) ||
        atomic_load(&g_sync_deallocs) != atomic_load(&g_sync_inits)) {
        fprintf(stderr, "resilience object leak: renderer %d/%d sync %d/%d\n",
                atomic_load(&g_renderer_deallocs), atomic_load(&g_renderer_inits),
                atomic_load(&g_sync_deallocs), atomic_load(&g_sync_inits));
        return 1;
    }

    puts("spatial feeder rate-drop, pause/resume and clock-stall watchdog ok");
    return 0;
}
'''


class AudioRoute(unittest.TestCase):
    def test_route_setting_fold_and_pacing(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'audio-route'
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                 '-fno-sanitize-recover=all', str(ROOT / 'tests/test_audio_route.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('audio route ok', run.stdout)

    @unittest.skipUnless(sys.platform == 'darwin', 'AVSampleBufferAudioRenderer requires macOS')
    def test_spatial_feeder_consecutive_failure_fallback(self):
        if not shutil.which('xcrun'):
            self.skipTest('xcrun is required')
        with tempfile.TemporaryDirectory() as directory:
            harness = Path(directory) / 'feeder_probe.m'
            executable = Path(directory) / 'feeder-probe'
            harness.write_text(SPATIAL_FEEDER_HARNESS)
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-O1', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-DAUDIO_SPATIAL_TEST=1', '-I' + str(ROOT / 'games/totk/runtime'),
                 str(harness), str(ROOT / 'games/totk/runtime/audio_spatial.m'),
                 '-framework', 'Foundation', '-framework', 'AVFoundation', '-framework', 'CoreMedia',
                 '-framework', 'CoreAudio',
                 '-o', str(executable)],
                capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('spatial feeder 20-failure fallback ok', run.stdout)
            self.assertIn('spatial renderer flushed automatically (#1): rebuilding renderer', run.stderr)
            self.assertIn('lead 230 ms (11040 frames, auto, devLat 160.0 ms)', run.stderr)
            self.assertIn('lead 150 ms (7200 frames, auto, devLat 5.0 ms)', run.stderr)
            self.assertIn('lead 180 ms (8640 frames, explicit, devLat 160.0 ms)', run.stderr)

    @unittest.skipUnless(sys.platform == 'darwin', 'AVSampleBufferAudioRenderer requires macOS')
    def test_mixer_dynamic_lead_env_hotswitch_and_slow_start_zero_overrun(self):
        if not shutil.which('xcrun'):
            self.skipTest('xcrun is required')
        with tempfile.TemporaryDirectory() as directory:
            harness = Path(directory) / 'mixer_spatial_probe.m'
            executable = Path(directory) / 'mixer-spatial-probe'
            harness.write_text(MIXER_SPATIAL_INTEGRATION_HARNESS)
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-O1', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-DGAME_TOTK_RT=1', '-DAUDIO_SPATIAL_TEST=1',
                 '-I' + str(ROOT / 'games/totk/runtime'),
                 str(harness),
                 str(ROOT / 'games/totk/runtime/audio_spatial.m'),
                 str(ROOT / 'games/totk/runtime/audio_effects.c'),
                 str(ROOT / 'games/totk/runtime/audio_reverb.c'),
                 '-framework', 'Foundation', '-framework', 'AVFoundation', '-framework', 'CoreMedia',
                 '-framework', 'CoreAudio', '-framework', 'AudioToolbox', '-framework', 'CoreFoundation',
                 '-o', str(executable)],
                capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('mixer spatial integration ok', run.stdout)


    @unittest.skipUnless(sys.platform == 'darwin', 'AVSampleBufferAudioRenderer requires macOS')
    def test_spatial_feeder_rate_pause_and_stall_watchdog(self):
        if not shutil.which('xcrun'):
            self.skipTest('xcrun is required')
        with tempfile.TemporaryDirectory() as directory:
            harness = Path(directory) / 'resilience_probe.m'
            executable = Path(directory) / 'resilience-probe'
            harness.write_text(SPATIAL_IOS_RESILIENCE_HARNESS)
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-O1', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-DAUDIO_SPATIAL_TEST=1', '-I' + str(ROOT / 'games/totk/runtime'),
                 str(harness), str(ROOT / 'games/totk/runtime/audio_spatial.m'),
                 '-framework', 'Foundation', '-framework', 'AVFoundation', '-framework', 'CoreMedia',
                 '-framework', 'CoreAudio',
                 '-o', str(executable)],
                capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('spatial feeder rate-drop, pause/resume and clock-stall watchdog ok', run.stdout)
            self.assertIn('lead 150 ms (7200 frames, auto, devLat 5.0 ms)', run.stderr)
            self.assertIn('lead 230 ms (11040 frames, auto, devLat 160.0 ms)', run.stderr)
            self.assertIn('lead 180 ms (8640 frames, explicit, devLat 160.0 ms)', run.stderr)


if __name__ == '__main__':
    unittest.main()
