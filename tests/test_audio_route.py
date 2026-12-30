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

static _Atomic int g_force_fail;
static _Atomic int g_ready_media;
static _Atomic int g_enqueued_count;
static _Atomic int64_t g_clock_frames;

@interface FakeSpatialRenderer : NSObject
@property (nonatomic) AVAudioSpatializationFormats allowedAudioSpatializationFormats;
@end
@implementation FakeSpatialRenderer
- (AVQueuedSampleBufferRenderingStatus)status {
    return atomic_load(&g_force_fail) ? AVQueuedSampleBufferRenderingStatusFailed
                                      : AVQueuedSampleBufferRenderingStatusRendering;
}
- (NSError *)error {
    return [NSError errorWithDomain:@"totk.test" code:-1 userInfo:@{NSLocalizedDescriptionKey: @"simulated failure"}];
}
- (BOOL)isReadyForMoreMediaData { return atomic_load(&g_ready_media) != 0; }
- (void)enqueueSampleBuffer:(CMSampleBufferRef)sb { (void)sb; atomic_fetch_add(&g_enqueued_count, 1); }
- (void)flush {}
@end

@interface FakeSpatialSync : NSObject
@end
@implementation FakeSpatialSync
- (CMTime)currentTime { return CMTimeMake(atomic_load(&g_clock_frames), 48000); }
- (void)setRate:(float)rate { (void)rate; }
- (void)setRate:(float)rate time:(CMTime)time { (void)rate; (void)time; }
- (void)addRenderer:(id)r { (void)r; }
- (void)removeRenderer:(id)r atTime:(CMTime)t completionHandler:(void (^)(BOOL))h { (void)r; (void)t; if (h) h(YES); }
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
        atomic_store(&dead, 0);
        atomic_store(&g_enqueued_count, 0);
        void *sh = audio_system_spatial_open(48000, 6, 240, 60, 1.0f, dummy_read, on_spatial_fail, &dead);
        if (!sh) { fprintf(stderr, "observer stress open failed at %d\n", iter); return 1; }
        id retained_renderer = (__bridge id)audio_system_spatial_test_renderer(sh);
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
    atomic_store_explicit(&g_notify_stop, 1, memory_order_release);
    for (int t = 0; t < 2; t++) pthread_join(nt[t], NULL);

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


if __name__ == '__main__':
    unittest.main()
