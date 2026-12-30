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
void *audio_system_spatial_test_renderer(void *handle);
void *audio_system_spatial_test_sync(void *handle);
void audio_system_spatial_test_stats(void *handle, unsigned long long *flushes, unsigned long long *failures,
                                     unsigned *consecutive_failures);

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
            if (fl >= 1 && atomic_load(&g_sync_inits) > s_inits_before) break;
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
            r2.allowedAudioSpatializationFormats != AVAudioSpatializationFormatMonoStereoAndMultichannel ||
            atomic_load(&g_drain_calls) == 0) {
            fprintf(stderr, "case 4 did not cleanly rebuild both renderer and sync\n");
            return 1;
        }
        /* Advance new sync clock and verify feeding resumes on the rebuilt renderer. */
        int reads_before = atomic_load(&g_audio_read_calls);
        int enq_before = atomic_load(&g_enqueued_count);
        atomic_store(&g_clock_frames, 480);
        for (int i = 0; i < 100 && atomic_load(&g_audio_read_calls) <= reads_before; i++) {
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
        /* Rapid burst of 6 notifications within 15 ms -> must coalesce into a single rebuild. */
        for (int b = 0; b < 6; b++) {
            [NSNotificationCenter.defaultCenter
                postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                              object:r1];
            struct timespec gap = {0, 3000000};   /* 3 ms */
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
        [NSNotificationCenter.defaultCenter
            postNotificationName:AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification
                          object:r2];
        for (int i = 0; i < 100; i++) {
            audio_system_spatial_test_stats(sh, &fl, &fail, &cf);
            if (fl >= 2) break;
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
                 '-o', str(executable)],
                capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('spatial feeder 20-failure fallback ok', run.stdout)
            self.assertIn('spatial renderer flushed automatically (#1): rebuilding renderer', run.stderr)


if __name__ == '__main__':
    unittest.main()
