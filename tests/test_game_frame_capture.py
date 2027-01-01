"""Execute production capture dequeue/early-return code, source-region checks and the saved picture's shape."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT/'games/totk/third_party/d2r_gfx/gfx/nvn'

@unittest.skipUnless(sys.platform == 'darwin', 'Objective-C blocks')
class Capture(unittest.TestCase):
    def test_failure_callbacks_and_source_regions(self):
        source = (NVN/'nvn_mtl.m').read_text()
        start = source.index('    void (^grab)(CGImageRef) = nil; void (^grab_game)')
        body = source[start:source.index('    int alloc_i =', start)]
        probe = r'''
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#include <pthread.h>
#include <assert.h>
#include <limits.h>
#include "nvn_capture_region.h"
static void (^g_grab_cb)(CGImageRef), (^g_grab_game_cb)(CGImageRef);
static char g_grab_src_path[1024];
static pthread_mutex_t g_shotq_mu = PTHREAD_MUTEX_INITIALIZER, g_pq_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_pq_cv = PTHREAD_COND_INITIALIZER;
static uint64_t g_pq_done, g_drawable_ns, g_drawable_tk, g_drawable_drop;
static int mode;
#define MLOG(...) ((void)0)
static int nogpu(void) { return mode == 1; }
static uint64_t now_ns(void) { return 0; }
static void grab_present(void (^cb)(CGImageRef), id src, const int *crop, CGSize size) {
    (void)src; (void)crop; (void)size; cb(NULL);
}
@interface Layer : NSObject
@property CGSize drawableSize;
- (id<CAMetalDrawable>)nextDrawable;
@end
@implementation Layer
- (id<CAMetalDrawable>)nextDrawable { return mode == 3 ? nil : (id<CAMetalDrawable>)[NSObject new]; }
@end
static int present(Layer *layer, int interp) {
    id<CAMetalDrawable> supplied = nil;
    id src = nil; const int *crop = NULL; uint64_t ticket = 9;
    BODY
    return 2;
}
int main(int argc, char **argv) { @autoreleasepool {
    assert(argc == 2); mode = atoi(argv[1]);
    __block int a = 0, b = 0;
    g_grab_cb = ^(CGImageRef image) { assert(!image); a++; };
    g_grab_game_cb = ^(CGImageRef image) { assert(!image); b++; };
    Layer *layer = [Layer new];
    int rc = present(layer, mode == 4 ? 0 : -1);
    if (mode == 4) { assert(rc == 2 && a == 0 && b == 0 && g_grab_cb && g_grab_game_cb); }
    else {
        assert(rc == (mode == 3 ? 0 : 1));
        assert(a == 1 && b == 1 && !g_grab_cb && !g_grab_game_cb);
        present(layer, -1); assert(a == 1 && b == 1);
    }
    nvn_capture_region r;
    assert(nvn_capture_source_region(2560, 1440, NULL, &r) && r.w == 2560 && r.h == 1440);
    int crop[] = {128, 80, 1920, 1080};
    assert(nvn_capture_source_region(2560, 1440, crop, &r) && r.x == 128 && r.y == 80 && r.w == 1920 && r.h == 1080);
    int bad[][4] = {{-1,0,10,10},{0,-1,10,10},{0,0,0,10},{0,0,10,0},{0,0,-1,10},
        {0,0,2561,1440},{0,0,2560,1441},{2500,0,100,10},{0,1400,10,100},{INT_MAX,0,INT_MAX,10}};
    for (unsigned i=0;i<sizeof bad/sizeof bad[0];i++) assert(!nvn_capture_source_region(2560,1440,bad[i],&r));
    assert(!nvn_capture_source_region(SIZE_MAX,4,NULL,&r));
    assert(!nvn_capture_source_region(0,4,NULL,&r));
    /* the saved picture's shape: the one the present shows the frame in (16:10 in the settings panel saved 2560x1440) */
    size_t sw, sh;
    assert(!nvn_capture_shown_size(2560, 1440, 0, &sw, &sh) && sw == 2560 && sh == 1440);            /* the game's own 16:9 */
    assert(!nvn_capture_shown_size(2560, 1440, 16.0 / 9, &sw, &sh) && sw == 2560 && sh == 1440);
    assert(nvn_capture_shown_size(2560, 1440, 1.6, &sw, &sh) && sw == 2560 && sh == 1600);           /* 16:10: taller */
    assert(nvn_capture_shown_size(1920, 1080, 1.6, &sw, &sh) && sw == 1920 && sh == 1200);
    assert(nvn_capture_shown_size(2560, 1440, 21.0 / 9, &sw, &sh) && sw == 3360 && sh == 1440);      /* 21:9: wider */
    assert(nvn_capture_shown_size(1920, 1080, 32.0 / 9, &sw, &sh) && sw == 3840 && sh == 1080);
    assert(!nvn_capture_shown_size(3440, 1440, 3440.0 / 1440, &sw, &sh) && sw == 3440 && sh == 1440);   /* a canvas of the screen's own shape */
    assert(!nvn_capture_shown_size(1952, 900, 2868.0 / 1320, &sw, &sh) && sw == 1952 && sh == 900);     /* within 1%: the present fills too */
    assert(!nvn_capture_shown_size(2560, 1440, 0.0 / 0.0, &sw, &sh) && sw == 2560 && sh == 1440);       /* no ratio */
    assert(!nvn_capture_shown_size(2560, 1440, -1.6, &sw, &sh) && !nvn_capture_shown_size(2560, 1440, 1e9, &sw, &sh));
    assert(!nvn_capture_shown_size(0, 1440, 1.6, &sw, &sh) && !nvn_capture_shown_size(2560, 0, 1.6, &sw, &sh));
    assert(!nvn_capture_shown_size(15360, 8640, 32.0 / 9, &sw, &sh) && sw == 15360 && sh == 8640);      /* no texture is that large */
    /* the hand-over itself: a 320x180 frame, left half white, given as it is or redrawn */
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, 320, 180, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillRect(c, CGRectMake(0, 0, 160, 180));
    CGImageRef frame = CGBitmapContextCreateImage(c);
    const double ratio[] = {0, 1.6, 21.0 / 9};
    const size_t want[][2] = {{320, 180}, {320, 200}, {420, 180}};
    for (int i = 0; i < 3; i++) {
        dispatch_semaphore_t given = dispatch_semaphore_create(0);
        __block size_t gw = 0, gh = 0; __block int left = -1, right = -1;
        nvn_capture_give(frame, ratio[i], ^(CGImageRef img) {
            gw = CGImageGetWidth(img); gh = CGImageGetHeight(img);
            NSData *d = CFBridgingRelease(CGDataProviderCopyData(CGImageGetDataProvider(img)));
            const uint8_t *row = (const uint8_t *)d.bytes + CGImageGetBytesPerRow(img) * (gh / 2);
            left = row[4 * (gw / 4)]; right = row[4 * (gw * 3 / 4)];
            dispatch_semaphore_signal(given); });
        assert(!dispatch_semaphore_wait(given, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
        assert(gw == want[i][0] && gh == want[i][1] && left == 255 && right == 0);   /* the whole picture, not a crop */
    }
    __block int failed = 0;
    nvn_capture_give(NULL, 1.6, ^(CGImageRef img) { failed = img == NULL; });   /* a failed capture is told at once */
    assert(failed);
    CGImageRelease(frame); CGContextRelease(c); CGColorSpaceRelease(cs);
    puts("PASS capture callbacks, original source regions and the shown shape");
}}
'''.replace('    BODY', body)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp); (path/'probe.m').write_text(probe)
            subprocess.run(['xcrun','clang','-fobjc-arc','-fsanitize=address,undefined','-g',
                '-I'+str(NVN),'-framework','Foundation','-framework','CoreGraphics','-framework','QuartzCore',str(path/'probe.m'),'-o',str(path/'probe')],check=True)
            for mode in (1,2,3,4):
                env = dict(os.environ); env.pop('TOTK_PRESENT_SKIP',None)
                if mode == 2: env['TOTK_PRESENT_SKIP']='1'
                out = subprocess.run([str(path/'probe'),str(mode)],env=env,capture_output=True,text=True,timeout=15)
                self.assertEqual(out.returncode,0,out.stdout+out.stderr)
                self.assertIn('PASS capture',out.stdout)

class EverySavedFrameTakesTheShownShape(unittest.TestCase):
    def test_each_back_end_hands_its_game_frame_over_in_the_shown_shape(self):
        """2026-12-17 (after PR #2587): the shared back end and Fire Emblem's saved a 16:10 or 21:9 game squeezed still."""
        head = '    if (game_buf) { void (^g)(CGImageRef) = grab_game;'
        sites = 0
        for path in sorted({p.resolve() for p in ROOT.glob('**/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')}):
            source = path.read_text()
            for part in source.split(head)[1:]:
                part = part[:part.index('    if (grab_buf) {')]
                sites += 1
                self.assertIn('double shown_as = runtime_aspect_now ? runtime_aspect_now() : 0;', part, path)
                self.assertIn('nvn_capture_give(img, shown_as, g);', part, path)
                self.assertNotIn(' g(img);', part, path)
        self.assertGreaterEqual(sites, 6)


if __name__ == '__main__': unittest.main()
