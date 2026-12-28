"""Test direct HDR game-frame capture: FP16 aspect scaling, dual-metadata Ultra HDR JPEG output, SDR PNG fallback,
and hue-preserving SDR scaling for screenshot sharing."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
SHARED_RT = ROOT / 'shared/runtime'
TOTK_RT = ROOT / 'games/totk/runtime'


@unittest.skipUnless(sys.platform == 'darwin', 'CoreGraphics / ImageIO on macOS')
class HdrScreenshotTests(unittest.TestCase):
    def test_hdr_scaling_ultrahdr_jpeg_and_shot_share_tonemap(self):
        probe = r'''
#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOTK_SCREENSHOT_WINDOW 1
#define TOTK_SCREENSHOT_WRITE 1
#define GAME_NAME "Breath of the Wild"
#define GAME_BOTW 1
static NSWindow *window = nil;
static NSView *bootOverlay = nil;
static uint64_t runtime_now_ns(void) { return 0; }
#include "totk_ui_lang.h"
#include "nvn_capture_region.h"
#include "screenshot.h"
#include "SHOT_UPLOAD_HEADER"
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void nvn_board_pacing(int *lock, int *interp) { *lock = *interp = 0; }
void mtl_board_view(int *ow, int *oh, int *sw, int *sh, int *mfx) { *ow = *oh = *sw = *sh = *mfx = 0; }
int mtl_display_hz(void) { return 0; }
void fps_board_start(void) {}
void fps_board_reset(void) {}
int fps_board_counting(void) { return 0; }
int fps_board_snapshot(fps_board_stats *s) { (void)s; return 0; }

static CGImageRef make_hdr_test_image(size_t w, size_t h, float headroom) {
    size_t n = w * h;
    NSMutableData *data = [NSMutableData dataWithLength:n * 8];
    __fp16 *p = (__fp16 *)data.mutableBytes;
    for (size_t y = 0; y < h; y++) {
        for (size_t x = 0; x < w; x++) {
            float r, g, b;
            if (x < w / 3) {
                r = 1.0f; g = 1.0f; b = 1.0f;       /* SDR pure white */
            } else if (x < 2 * w / 3) {
                r = 4.0f; g = 4.0f; b = 4.0f;       /* HDR 4.0x neutral highlight */
            } else {
                r = 4.0f; g = 2.0f; b = 1.0f;       /* HDR 4.0x warm colored highlight */
            }
            size_t i = (y * w + x) * 4;
            p[i + 0] = (__fp16)r; p[i + 1] = (__fp16)g; p[i + 2] = (__fp16)b; p[i + 3] = (__fp16)1.0f;
        }
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
    CGDataProviderRef prov = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGBitmapInfo bi = (CGBitmapInfo)kCGImageAlphaPremultipliedLast |
                      (CGBitmapInfo)kCGImageByteOrder16Little |
                      (CGBitmapInfo)kCGImageComponentFloat;
    CGImageRef img = NULL;
    if (@available(macOS 15.0, *)) {
        img = CGImageCreateWithContentHeadroom(headroom, w, h, 16, 64, w * 8, cs, bi, prov, NULL, false, kCGRenderingIntentDefault);
    } else {
        img = CGImageCreate(w, h, 16, 64, w * 8, cs, bi, prov, NULL, false, kCGRenderingIntentDefault);
    }
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);
    return img;
}

static CGImageRef make_sdr_test_image(size_t w, size_t h) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGContextSetRGBFillColor(ctx, 0.2, 0.6, 0.9, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h));
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    return img;
}

static uint32_t read_u32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int main(int argc, char **argv) { @autoreleasepool {
    (void)screenshot_request;
    assert(argc == 2);
    setenv("TOTK_SCREENSHOT_DIR", argv[1], 1);

    /* 1. Aspect-ratio scaling preserves HDR headroom and FP16 values (> 1.0) */
    CGImageRef hdr = make_hdr_test_image(320, 180, 4.0f);
    assert(hdr != NULL);
    const double ratios[] = {0.0, 1.6, 21.0 / 9.0};
    const size_t want[][2] = {{320, 180}, {320, 200}, {420, 180}};
    for (int i = 0; i < 3; i++) {
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block size_t gw = 0, gh = 0, bpc = 0;
        __block float hr = 0.0f, midR = 0.0f, leftR = 0.0f;
        nvn_capture_give(hdr, ratios[i], ^(CGImageRef img) {
            assert(img != NULL);
            gw = CGImageGetWidth(img); gh = CGImageGetHeight(img);
            bpc = CGImageGetBitsPerComponent(img);
            if (@available(macOS 15.0, *)) hr = CGImageGetContentHeadroom(img);
            NSData *raw = CFBridgingRelease(CGDataProviderCopyData(CGImageGetDataProvider(img)));
            size_t bpr = CGImageGetBytesPerRow(img);
            const __fp16 *row = (const __fp16 *)((const uint8_t *)raw.bytes + bpr * (gh / 2));
            leftR = (float)row[(gw / 6) * 4];
            midR = (float)row[(gw / 2) * 4];
            dispatch_semaphore_signal(done);
        });
        assert(!dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
        assert(gw == want[i][0] && gh == want[i][1]);
        assert(bpc == 16 && fabsf(hr - 4.0f) < 0.01f);
        assert(fabsf(leftR - 1.0f) < 0.05f && midR > 3.8f);
    }

    /* 2. SDR screenshot still saves as PNG */
    CGImageRef sdr = make_sdr_test_image(64, 48);
    char path[PATH_MAX] = {0}, album[NAME_MAX + 1] = {0};
    const char *why = NULL; int problem = SHOT_OK;
    assert(screenshot_save(sdr, "Breath of the Wild", path, sizeof path, &why, &problem, album, sizeof album) == 1);
    assert(strstr(path, ".png") != NULL);
    NSData *pngBytes = [NSData dataWithContentsOfFile:@(path)];
    assert(pngBytes.length > 8 && memcmp(pngBytes.bytes, "\x89PNG\r\n\x1a\n", 8) == 0);
    CGImageRelease(sdr);

    /* 3. HDR screenshot saves as dual-metadata Ultra HDR JPEG, counting up on duplicate second */
    char jpg1[PATH_MAX] = {0}, jpg2[PATH_MAX] = {0};
    assert(screenshot_save(hdr, "Breath of the Wild", jpg1, sizeof jpg1, &why, &problem, album, sizeof album) == 1);
    assert(screenshot_save(hdr, "Breath of the Wild", jpg2, sizeof jpg2, &why, &problem, album, sizeof album) == 1);
    assert(strlen(jpg1) > 4 && !strcmp(jpg1 + strlen(jpg1) - 4, ".jpg"));
    assert(strlen(jpg2) > 4 && !strcmp(jpg2 + strlen(jpg2) - 4, ".jpg"));
    assert(strcmp(jpg1, jpg2) != 0);

    NSData *jpgData = [NSData dataWithContentsOfFile:@(jpg1)];
    assert(jpgData.length > 1000);
    const uint8_t *jb = (const uint8_t *)jpgData.bytes;
    assert(jb[0] == 0xFF && jb[1] == 0xD8);
    assert(memmem(jb, jpgData.length, "Container:Directory", 19) != NULL);
    assert(memmem(jb, jpgData.length, "Item:Semantic=\"GainMap\"", 23) != NULL);
    assert(memmem(jb, jpgData.length, "hdrgm:Version=\"1.0\"", 19) != NULL);
    assert(memmem(jb, jpgData.length, "urn:iso:std:iso:ts:21496:-1", 27) != NULL);

    /* Verify MPF offset points exactly to the secondary JPEG SOI and size matches EOF */
    const uint8_t *mpf = (const uint8_t *)memmem(jb, jpgData.length, "MPF\0MM\0*\0\0\0\x08", 12);
    assert(mpf != NULL);
    const uint8_t *tiff = mpf + 4;
    uint32_t mpfTiffOffset = (uint32_t)(tiff - jb);
    const uint8_t *entry1 = tiff + 50 + 16;
    uint32_t secSize = read_u32be(entry1 + 4);
    uint32_t secRel = read_u32be(entry1 + 8);
    uint32_t secStart = mpfTiffOffset + secRel;
    assert(secStart + 2 <= jpgData.length && jb[secStart] == 0xFF && jb[secStart + 1] == 0xD8);
    assert(secStart + secSize == jpgData.length);

    /* Verify ImageIO reads back the primary image and ISO gain map cleanly */
    NSURL *jpgURL = [NSURL fileURLWithPath:@(jpg1) isDirectory:NO];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)jpgURL, NULL);
    assert(src != NULL);
    CGImageRef base = CGImageSourceCreateImageAtIndex(src, 0, NULL);
    assert(base != NULL && CGImageGetWidth(base) == 320 && CGImageGetHeight(base) == 180);
    NSDictionary *isoAux = CFBridgingRelease(CGImageSourceCopyAuxiliaryDataInfoAtIndex(src, 0, kCGImageAuxiliaryDataTypeISOGainMap));
    assert(isoAux != NULL);
    NSData *gmRaw = isoAux[(__bridge NSString *)kCGImageAuxiliaryDataInfoData];
    NSDictionary *gmDesc = isoAux[(__bridge NSString *)kCGImageAuxiliaryDataInfoDataDescription];
    assert(gmRaw.length > 0);
    size_t gw = [gmDesc[@"Width"] unsignedLongValue], gh = [gmDesc[@"Height"] unsignedLongValue];
    size_t gbpr = [gmDesc[@"BytesPerRow"] unsignedLongValue];
    const uint8_t *gmb = (const uint8_t *)gmRaw.bytes;
    uint8_t gmSdr = gmb[(gh / 2) * gbpr + (gw / 6)];
    uint8_t gmHdr = gmb[(gh / 2) * gbpr + (gw / 2)];
    assert(gmSdr <= 2 && gmHdr >= 253);

    CGColorSpaceRef srgbCS = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    uint8_t basePx[320 * 180 * 4];
    CGContextRef bctx = CGBitmapContextCreate(basePx, 320, 180, 8, 320 * 4, srgbCS, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGContextDrawImage(bctx, CGRectMake(0, 0, 320, 180), base);
    size_t sdrOff = (90 * 320 + 50) * 4;
    assert(basePx[sdrOff] >= 252 && basePx[sdrOff + 1] >= 252 && basePx[sdrOff + 2] >= 252);
    CGContextRelease(bctx);
    CGColorSpaceRelease(srgbCS);
    CGImageRelease(base);
    CFRelease(src);

    /* 4. Screenshot sharing scaler preserves hue of HDR highlights instead of clipping to white */
    CGImageRef shared = totk_shot_scaled(hdr, 160);
    assert(shared != NULL && CGImageGetWidth(shared) == 160 && CGImageGetHeight(shared) == 90);
    NSData *sharedRaw = CFBridgingRelease(CGDataProviderCopyData(CGImageGetDataProvider(shared)));
    size_t sbpr = CGImageGetBytesPerRow(shared);
    const uint8_t *sp = (const uint8_t *)sharedRaw.bytes + sbpr * 45 + (135 * 4);
    assert(sp[0] >= 250 && sp[0] > sp[1] + 40 && sp[1] > sp[2] + 30);
    CGImageRelease(shared);

    CGImageRelease(hdr);
    puts("PASS hdr screenshot: scaling, PNG fallback, dual-metadata Ultra HDR JPEG and shot_upload hue preservation");
    return 0;
}}
'''
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            src = t / 'probe.m'
            exe = t / 'probe'
            shots = t / 'shots'
            shots.mkdir()
            src.write_text(probe.replace('SHOT_UPLOAD_HEADER', str(TOTK_RT / 'shot_upload.h')))
            subprocess.run([
                'xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=undefined', '-g',
                '-I' + str(NVN), '-I' + str(NVN / 'include'),
                '-I' + str(SHARED_RT), '-I' + str(TOTK_RT),
                '-framework', 'Foundation', '-framework', 'AppKit',
                '-framework', 'CoreGraphics', '-framework', 'ImageIO',
                '-framework', 'UniformTypeIdentifiers', '-framework', 'IOKit',
                str(src), '-o', str(exe),
            ], check=True)
            out = subprocess.run([str(exe), str(shots)], capture_output=True, text=True, timeout=30)
            self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
            self.assertIn('PASS hdr screenshot', out.stdout)

    def test_totk_renderer_captures_hdr_source_directly(self):
        source = (NVN / 'nvn_mtl.m').read_text(encoding='utf-8')
        self.assertIn('BOOL game_hdr = grab_game && hdrFrame && src.pixelFormat == MTLPixelFormatRGBA16Float;', source)
        self.assertIn('hdr_capture_display_bound(r, g0, b0, hdr_peak, rgb);', source)
        self.assertIn('CGImageCreateWithContentHeadroom(hdr_peak, w, h, 16, 64, w * 8,', source)

    def test_tk2_diagnostic_pngs_leave_the_feedback_queue(self):
        source = (NVN / 'nvn_mtl.m').read_text(encoding='utf-8')
        helper = source.split('static void window_shot_dispatch_save(', 1)[1].split('\nstatic void window_shot_request_async(', 1)[0]
        self.assertIn('DISPATCH_QUEUE_SERIAL', helper)
        self.assertIn('atomic_fetch_add(&pending, 1) < 2', helper)
        self.assertLess(helper.index('CGImageRetain(img)'), helper.index('dispatch_async(q,'))
        self.assertLess(helper.index('dispatch_async(q,'), helper.index('save_fn(img, p);'))
        self.assertLess(helper.index('save_fn(img, p);'), helper.index('CGImageRelease(img)'))
        self.assertIn('dispatch_sync(q,', helper)
        for function in ('static void window_shot_tick(', 'void dm_gfx_window_shot('):
            body = source.split(function, 1)[1].split('\n}', 1)[0]
            self.assertIn('defined(GAME_TOTK2) && !TARGET_OS_IPHONE', body)
            self.assertIn('window_shot_request_async(p)', body)

        # Behavioral probe: extract the exact production window_shot_dispatch_save body
        # and verify 3 back-to-back same-path writes (including overload >= 2) always
        # publish strictly in FIFO order (1 -> 2 -> 3) with final file holding frame 3.
        body_with_sig = 'static void window_shot_dispatch_save(' + helper
        with tempfile.TemporaryDirectory() as tmp:
            probe_m = Path(tmp) / 'probe_fifo.m'
            exe = Path(tmp) / 'probe_fifo'
            out_file = Path(tmp) / 'same.txt'
            probe_m.write_text(f"""
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>

static int g_order[4];
static int g_count = 0;

static CGImageRef make_img(unsigned char tag) {{
    unsigned char px[4] = {{ tag, 0, 0, 255 }};
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px, 1, 1, 8, 4, cs, kCGImageAlphaPremultipliedLast);
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    return img;
}}

static void fake_save(CGImageRef img, NSString *path) {{
    unsigned char px[4] = {{0}};
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px, 1, 1, 8, 4, cs, kCGImageAlphaPremultipliedLast);
    CGContextDrawImage(ctx, CGRectMake(0, 0, 1, 1), img);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    int tag = (int)px[0];
    if (tag == 1) usleep(60000);
    else if (tag == 2) usleep(20000);
    g_order[g_count++] = tag;
    FILE *f = fopen(path.UTF8String, "wb");
    if (f) {{ fprintf(f, "%d\\n", tag); fclose(f); }}
}}

{body_with_sig}

int main(int argc, char **argv) {{ @autoreleasepool {{
    NSString *p = @(argv[1]);
    CGImageRef i1 = make_img(1);
    CGImageRef i2 = make_img(2);
    CGImageRef i3 = make_img(3);
    window_shot_dispatch_save(i1, p, fake_save);
    window_shot_dispatch_save(i2, p, fake_save);
    // 3rd call hits overload (pending >= 2) while #1 is sleeping 60ms:
    // dispatch_sync on the serial queue must wait for #1 and #2 before writing #3.
    window_shot_dispatch_save(i3, p, fake_save);
    CGImageRelease(i1);
    CGImageRelease(i2);
    CGImageRelease(i3);
    if (g_count != 3 || g_order[0] != 1 || g_order[1] != 2 || g_order[2] != 3) {{
        fprintf(stderr, "FAIL order: count=%d [%d,%d,%d]\\n", g_count, g_order[0], g_order[1], g_order[2]);
        return 1;
    }}
    FILE *f = fopen(argv[1], "rb");
    int final_tag = 0;
    if (f) {{ fscanf(f, "%d", &final_tag); fclose(f); }}
    if (final_tag != 3) {{
        fprintf(stderr, "FAIL final_tag=%d\\n", final_tag);
        return 1;
    }}
    printf("PASS fifo overload order\\n");
    return 0;
}} }}
""", encoding='utf-8')
            subprocess.run([
                'xcrun', 'clang', '-O2', '-fobjc-arc',
                '-framework', 'Foundation', '-framework', 'CoreGraphics',
                str(probe_m), '-o', str(exe),
            ], check=True)
            out = subprocess.run([str(exe), str(out_file)], capture_output=True, text=True, timeout=30)
            self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
            self.assertIn('PASS fifo overload order', out.stdout)

    def test_the_picture_is_made_off_the_feedback_queue(self):
        # That queue is serial: 44 ms of a 4K HDR picture on it holds back every later frame's completion.
        source = (NVN / 'nvn_mtl.m').read_text(encoding='utf-8')
        start = source.index('void (^g)(CGImageRef) = grab_game; id<MTLBuffer> buf = game_buf;')
        handler = source[source.index('addFeedbackHandler', start):source.index('hdr_capture_display_bound(r, g0', start)]
        self.assertIn('dispatch_async(dispatch_get_global_queue(', handler)


if __name__ == '__main__':
    unittest.main()
