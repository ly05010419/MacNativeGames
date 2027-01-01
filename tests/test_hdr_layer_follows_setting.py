"""The HDR layer follows the HDR setting, not each frame (#2419). A frame with no HDR picture (Tears of the Kingdom paused behind
the ability wheel or a quick selector composes none) is drawn into the HDR layer as SDR; switching the CAMetalLayer to SDR and
back for those frames made macOS composite the window again each time, and the screen flashed while L or the D-pad was held.
The HDR copy (fshdr) takes linear input, so only an FP16 picture uses it; an SDR picture into an FP16 drawable goes through fs,
which decodes it."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'
PRESENT_H = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/totk_hdr_present.h'
FRONTEND = ROOT / 'games/totk/runtime/frontend.m'

TK2_PQ_SHADER_PROBE = r'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "@PRESENT_H@"

static id<MTLDevice> D;
static id<MTLCommandQueue> Q;
static id<MTLSamplerState> S;

static float pq_oetf(float nits) {
    const double m1 = 0.1593017578125, m2 = 78.84375;
    const double c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    double y = pow((double)nits / 10000.0, m1);
    return (float)pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}

static uint32_t pack_rgb10a2(float v) {
    uint32_t q = (uint32_t)lroundf(fminf(fmaxf(v, 0.0f), 1.0f) * 1023.0f);
    return q | (q << 10) | (q << 20) | (3u << 30);
}

static id<MTLRenderPipelineState> make_pso(MTLPixelFormat dst, BOOL hdr, NSString *fn) {
    unsetenv("TOTK_PRESENT_BOX");
    NSError *e = nil;
    id<MTLLibrary> lib = [D newLibraryWithSource:totk_hdr_present_source(dst, hdr) options:nil error:&e];
    if (!lib) { fprintf(stderr, "compile failed: %s\n", e.localizedDescription.UTF8String); exit(2); }
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"vs"];
    pd.fragmentFunction = [lib newFunctionWithName:fn];
    pd.colorAttachments[0].pixelFormat = dst;
    id<MTLRenderPipelineState> pso = [D newRenderPipelineStateWithDescriptor:pd error:&e];
    if (!pso) { fprintf(stderr, "pso failed: %s\n", e.localizedDescription.UTF8String); exit(2); }
    return pso;
}

static id<MTLTexture> make_pq_tex(int w, int h, float (^nits_at)(int, int)) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGB10A2Unorm width:w height:h mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [D newTextureWithDescriptor:td];
    uint32_t *px = malloc((size_t)w * h * sizeof(uint32_t));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            px[(size_t)y * w + x] = pack_rgb10a2(pq_oetf(nits_at(x, y)));
    [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)w * 4];
    free(px);
    return t;
}

static id<MTLTexture> make_dst(int w, int h, MTLPixelFormat fmt) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    return [D newTextureWithDescriptor:td];
}

static void render_hdr(id<MTLRenderPipelineState> pso, id<MTLTexture> src, id<MTLTexture> dst,
                       float headroom, float uiWhite, float boost) {
    float W = (float)src.width, H = (float)src.height;
    float uv[12] = {0, 0, 1, 1, 0.5f / W, 0.5f / H, (W - 0.5f) / W, (H - 0.5f) / H, headroom, uiWhite, boost, 0};
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = dst;
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLCommandBuffer> cb = [Q commandBuffer];
    id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
    [en setViewport:(MTLViewport){0, 0, (double)dst.width, (double)dst.height, 0, 1}];
    [en setRenderPipelineState:pso];
    [en setFragmentTexture:src atIndex:0];
    [en setFragmentSamplerState:S atIndex:0];
    [en setFragmentBytes:uv length:sizeof uv atIndex:0];
    [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [en endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
}

int main(void) { @autoreleasepool {
    D = MTLCreateSystemDefaultDevice();
    if (!D) { puts("no-device"); return 0; }
    Q = [D newCommandQueue];
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
    S = [D newSamplerStateWithDescriptor:sd];

    id<MTLRenderPipelineState> pqFp16 = make_pso(MTLPixelFormatRGBA16Float, YES, @"fspq");
    id<MTLRenderPipelineState> pqBgra8 = make_pso(MTLPixelFormatBGRA8Unorm, YES, @"fspq");
    id<MTLRenderPipelineState> hdrBgra8 = make_pso(MTLPixelFormatBGRA8Unorm, YES, @"fshdr");

    /* 1. Finding 3: 2x downscale of 0-nit / 203-nit PQ checker must average in linear light (~0.50 SDR white = 101.5 nits,
       not ~0.044 = 8.87 nits from raw PQ averaging). */
    {
        id<MTLTexture> src = make_pq_tex(256, 256, ^float(int x, int y) { return ((x + y) & 1) ? 203.0f : 0.0f; });
        id<MTLTexture> dst = make_dst(128, 128, MTLPixelFormatRGBA16Float);
        render_hdr(pqFp16, src, dst, 4.0f, 1.0f, 1.0f);
        size_t n = 128 * 128;
        __fp16 *px = malloc(n * 8);
        [dst getBytes:px bytesPerRow:128 * 8 fromRegion:MTLRegionMake2D(0, 0, 128, 128) mipmapLevel:0];
        double lo = 1e9, hi = -1e9, sum = 0;
        for (size_t i = 0; i < n; i++) {
            double v = (double)px[i * 4];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            sum += v;
        }
        free(px);
        printf("pq_2x_min=%.4f\npq_2x_max=%.4f\npq_2x_mean=%.4f\n", lo, hi, sum / n);
    }

    /* 2. Finding 3: 1.5x downscale of 1-in-3 203-nit stripes must keep 1/3 linear light (~0.333). */
    {
        id<MTLTexture> src = make_pq_tex(384, 216, ^float(int x, int y) { (void)y; return (x % 3 == 0) ? 203.0f : 0.0f; });
        id<MTLTexture> dst = make_dst(256, 144, MTLPixelFormatRGBA16Float);
        render_hdr(pqFp16, src, dst, 4.0f, 1.0f, 1.0f);
        size_t n = 256 * 144;
        __fp16 *px = malloc(n * 8);
        [dst getBytes:px bytesPerRow:256 * 8 fromRegion:MTLRegionMake2D(0, 0, 256, 144) mipmapLevel:0];
        double sum = 0;
        for (size_t i = 0; i < n; i++) sum += (double)px[i * 4];
        free(px);
        printf("pq_150_mean=%.4f\n", sum / n);
    }

    /* 3. Finding 2: PQ source (0, 50, 203, 812 nits) into FP16 EDR, FP16 SDR (headroom=1), and BGRA8 SDR (sRGB-encoded). */
    {
        id<MTLTexture> src = make_pq_tex(64, 16, ^float(int x, int y) {
            (void)y;
            if (x < 16) return 0.0f;
            if (x < 32) return 50.0f;
            if (x < 48) return 203.0f;
            return 812.0f;
        });
        id<MTLTexture> edrDst = make_dst(64, 16, MTLPixelFormatRGBA16Float);
        render_hdr(pqFp16, src, edrDst, 4.0f, 1.0f, 1.0f);
        __fp16 *ep = malloc(64 * 16 * 8);
        [edrDst getBytes:ep bytesPerRow:64 * 8 fromRegion:MTLRegionMake2D(0, 0, 64, 16) mipmapLevel:0];
        printf("pq_edr_bands=%.4f,%.4f,%.4f,%.4f\n",
               (double)ep[(8 * 64 + 8) * 4], (double)ep[(8 * 64 + 24) * 4],
               (double)ep[(8 * 64 + 40) * 4], (double)ep[(8 * 64 + 56) * 4]);
        free(ep);

        id<MTLTexture> sdrFp16Dst = make_dst(64, 16, MTLPixelFormatRGBA16Float);
        render_hdr(pqFp16, src, sdrFp16Dst, 1.0f, 1.0f, 1.0f);
        __fp16 *sp = malloc(64 * 16 * 8);
        [sdrFp16Dst getBytes:sp bytesPerRow:64 * 8 fromRegion:MTLRegionMake2D(0, 0, 64, 16) mipmapLevel:0];
        printf("pq_sdr_fp16_bands=%.4f,%.4f,%.4f,%.4f\n",
               (double)sp[(8 * 64 + 8) * 4], (double)sp[(8 * 64 + 24) * 4],
               (double)sp[(8 * 64 + 40) * 4], (double)sp[(8 * 64 + 56) * 4]);
        free(sp);

        id<MTLTexture> sdr8Dst = make_dst(64, 16, MTLPixelFormatBGRA8Unorm);
        render_hdr(pqBgra8, src, sdr8Dst, 1.0f, 1.0f, 1.0f);
        uint8_t *bp = malloc(64 * 16 * 4);
        [sdr8Dst getBytes:bp bytesPerRow:64 * 4 fromRegion:MTLRegionMake2D(0, 0, 64, 16) mipmapLevel:0];
        printf("pq_sdr_bgra8_bands=%u,%u,%u,%u\n",
               bp[(8 * 64 + 8) * 4 + 2], bp[(8 * 64 + 24) * 4 + 2],
               bp[(8 * 64 + 40) * 4 + 2], bp[(8 * 64 + 56) * 4 + 2]);
        free(bp);
    }

    /* 4. Finding 1: FP16 linear source into BGRA8 SDR target through fshdr must sRGB-encode (0.2463 -> ~136, not ~63). */
    {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:16 height:16 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> src = [D newTextureWithDescriptor:td];
        __fp16 *fp = malloc(16 * 16 * 8);
        for (int i = 0; i < 16 * 16; i++) {
            fp[i * 4 + 0] = fp[i * 4 + 1] = fp[i * 4 + 2] = (__fp16)(50.0f / 203.0f);
            fp[i * 4 + 3] = (__fp16)1.0f;
        }
        [src replaceRegion:MTLRegionMake2D(0, 0, 16, 16) mipmapLevel:0 withBytes:fp bytesPerRow:16 * 8];
        free(fp);
        id<MTLTexture> dst = make_dst(16, 16, MTLPixelFormatBGRA8Unorm);
        render_hdr(hdrBgra8, src, dst, 1.0f, 1.0f, 1.0f);
        uint8_t *bp = malloc(16 * 16 * 4);
        [dst getBytes:bp bytesPerRow:16 * 4 fromRegion:MTLRegionMake2D(0, 0, 16, 16) mipmapLevel:0];
        printf("fp16_to_bgra8_mid=%u\n", bp[(8 * 16 + 8) * 4 + 2]);
        free(bp);
    }
    return 0;
} }
'''


class HdrLayerFollowsSetting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = NVN.read_text(errors='replace')
        cls.frontend = FRONTEND.read_text(errors='replace')

    def test_the_layer_mode_is_the_setting(self):
        self.assertNotIn('front_hdr_present_mode(hdrFrame)', self.text)
        self.assertNotIn('want=hdrFrame?', self.text)
        self.assertIn('const BOOL hdrLayer=totk_hdr_active() && !atomic_load(&g_hdr_shader_failed);', self.text)
        self.assertIn('front_hdr_present_mode(hdrLayer)', self.text)

    def test_the_hdr_copy_only_for_an_fp16_picture(self):
        choices = re.findall(
            r'setRenderPipelineState:[^\n;]*?\(g_blit_hdr_pso && ([^?]+)\? g_blit_hdr_pso : g_blit_pso\)',
            self.text,
        )
        self.assertEqual(len(choices), 2, choices)
        for choice in choices:
            self.assertIn('pixelFormat==MTLPixelFormatRGBA16Float', choice)
            self.assertNotIn('dst.', choice, 'an SDR picture into an FP16 drawable must take fs, not fshdr (#2419)')
        # Every render-pipeline selection that can pick fshdr must be guarded by that FP16 source check.
        all_hdr_selects = re.findall(r'setRenderPipelineState:[^\n;]*g_blit_hdr_pso[^\n;]*', self.text)
        self.assertEqual(len(all_hdr_selects), 2, all_hdr_selects)

    def test_fp16_to_sdr_preserves_fshdr_pipeline(self):
        # Finding 1: present_pipeline() must not gate FP16 source fshdr compilation on dst.pixelFormat==MTLPixelFormatRGBA16Float.
        self.assertNotIn('present_pipeline(dst.pixelFormat,dst.pixelFormat==MTLPixelFormatRGBA16Float', self.text)
        calls = re.findall(
            r'present_pipeline\(dst\.pixelFormat,src\.pixelFormat==MTLPixelFormatRGBA16Float \|\| pqSource \|\| itmSource \|\| sdrLinear\);',
            self.text,
        )
        self.assertEqual(len(calls), 2, 'both present_encode and present_encode_m4 must compile fshdr for FP16->BGRA8')

    def test_tk2_hdr_stubs_and_headroom_tracking(self):
        # Non-GAME_TOTK2 and non-macOS builds must stub all TK2 present helpers cleanly.
        else_block = re.search(
            r'#if defined\(GAME_TOTK2\) && TARGET_OS_OSX.*?#else(.*?)#endif',
            self.text,
            re.DOTALL,
        )
        self.assertIsNotNone(else_block)
        for helper in (
            'present_pq_game_white(void)',
            'present_pq_highlight_boost(void)',
            'present_vi_hdr_now(void)',
            'present_edr_now(void)',
            'present_pq_source(',
            'present_sdr8_source(',
            'present_itm_source(',
        ):
            self.assertIn(helper, else_block.group(1))
        # Finding 2: PQ decoding follows VI's boot-time HDR reply, decoupled from front_hdr_native_enabled().
        self.assertIn('static int present_vi_hdr_now(void) { return ns2_hdr_output_active(); }', self.text)
        self.assertEqual(
            len(re.findall(r'BOOL pqSource=present_pq_source\(src\.pixelFormat,frame_vi_hdr\);', self.text)),
            2,
            'pqSource must follow source format even when outputting PQ to an SDR BGRA8 target',
        )
        self.assertEqual(
            len(re.findall(r'BOOL pqEdr=frame_edr && dst\.pixelFormat==MTLPixelFormatRGBA16Float;', self.text)),
            2,
            'PQ EDR headroom/white/boost must follow current EDR output setting and drawable format',
        )
        # present_now() must drive front_hdr_present_headroom only when outputting EDR (not PQ->SDR or plain SDR).
        self.assertIn('pqFrame=present_pq_source(src.pixelFormat,frame_vi_hdr);', self.text)
        self.assertIn('tk2HdrFrame=(pqFrame && frame_edr) || present_itm_source(src.pixelFormat,frame_edr);', self.text)
        self.assertIn('if((hdrFrame || tk2HdrFrame) && front_hdr_present_headroom)', self.text)
        # Finding 4: repeat_fits() must check per-frame HDR state instead of global hdr_on().
        fits = self.text[self.text.index('static int repeat_fits('):self.text.index('static void present_again(')]
        self.assertIn('repeat_fits(double period, int hdr_frame)', fits)
        self.assertIn('hdr_frame', fits)
        self.assertNotIn('hdr_on()', fits)
        self.assertIn('int frame_hdr_swap = t && hdr_swap_texture(t->serial, cur_frame, NULL, NULL) != nil;', self.text)
        # ProMotion frame repeat must carry the frame's captured VI/EDR mode so BT.2446/PQ frames do not flash to SDR.
        self.assertIn('present_encode_m4(cb, src, dr.texture, crop, alloc_i, vi_hdr, edr)', self.text)

    def test_tk2_startup_log_does_not_claim_renodx(self):
        match = re.search(r'#ifdef GAME_TOTK2\s+fprintf\(stderr,"\[hdr\] ([^"]+)"', self.frontend)
        self.assertIsNotNone(match, 'GAME_TOTK2 startup log branch missing in frontend.m')
        self.assertIn('TOTK NS2', match.group(1))
        self.assertNotIn('TOTK 1.4.3', match.group(1))
        self.assertNotIn('RenoDX', match.group(1))

    @unittest.skipUnless(sys.platform == 'darwin', 'Metal GPU shader probe')
    def test_tk2_pq_downscale_linear_light_and_sdr_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'pq_probe.m'
            exe = Path(tmp) / 'pq_probe'
            src.write_text(TK2_PQ_SHADER_PROBE.replace('@PRESENT_H@', str(PRESENT_H)))
            build = subprocess.run(
                [
                    'xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-function', '-DGAME_TOTK2=1',
                    '-framework', 'Foundation', '-framework', 'Metal',
                    str(src), '-o', str(exe),
                ],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            if 'no-device' in run.stdout:
                self.skipTest('no Metal device')
            # Finding 3: 2x PQ downscale of 0-nit + 203-nit checker averages in linear light (~0.50, not ~0.044).
            pq_2x_min = float(re.search(r'^pq_2x_min=([\d.]+)$', run.stdout, re.M).group(1))
            pq_2x_max = float(re.search(r'^pq_2x_max=([\d.]+)$', run.stdout, re.M).group(1))
            pq_150_mean = float(re.search(r'^pq_150_mean=([\d.]+)$', run.stdout, re.M).group(1))
            self.assertGreaterEqual(pq_2x_min, 0.48, run.stdout)
            self.assertLessEqual(pq_2x_max, 0.52, run.stdout)
            self.assertAlmostEqual(pq_150_mean, 1.0 / 3.0, delta=0.01, msg=run.stdout)
            # Finding 2: PQ -> FP16 EDR preserves 812 nits (~4.0), while PQ -> FP16 SDR cleanly clamps to 1.0.
            edr_bands = [float(x) for x in re.search(r'^pq_edr_bands=([^\n]+)$', run.stdout, re.M).group(1).split(',')]
            self.assertAlmostEqual(edr_bands[0], 0.0, delta=0.005, msg=run.stdout)
            self.assertAlmostEqual(edr_bands[1], 50.0 / 203.0, delta=0.01, msg=run.stdout)
            self.assertAlmostEqual(edr_bands[2], 1.0, delta=0.02, msg=run.stdout)
            self.assertAlmostEqual(edr_bands[3], 4.0, delta=0.05, msg=run.stdout)
            sdr_fp16 = [float(x) for x in re.search(r'^pq_sdr_fp16_bands=([^\n]+)$', run.stdout, re.M).group(1).split(',')]
            self.assertAlmostEqual(sdr_fp16[0], 0.0, delta=0.005, msg=run.stdout)
            self.assertAlmostEqual(sdr_fp16[1], 50.0 / 203.0, delta=0.01, msg=run.stdout)
            self.assertAlmostEqual(sdr_fp16[2], 1.0, delta=0.02, msg=run.stdout)
            self.assertAlmostEqual(sdr_fp16[3], 1.0, delta=0.005, msg=run.stdout)
            # Finding 2: PQ -> BGRA8 SDR sRGB-encodes cleanly (50/203 linear -> ~136, not raw linear ~63).
            sdr_bgra8 = [int(x) for x in re.search(r'^pq_sdr_bgra8_bands=([^\n]+)$', run.stdout, re.M).group(1).split(',')]
            self.assertEqual(sdr_bgra8[0], 0, run.stdout)
            self.assertTrue(133 <= sdr_bgra8[1] <= 139, run.stdout)
            self.assertGreaterEqual(sdr_bgra8[2], 254, run.stdout)
            self.assertEqual(sdr_bgra8[3], 255, run.stdout)
            # Finding 1: FP16 -> BGRA8 through fshdr sRGB-encodes linear 50/203 to ~136.
            fp16_mid = int(re.search(r'^fp16_to_bgra8_mid=(\d+)$', run.stdout, re.M).group(1))
            self.assertTrue(133 <= fp16_mid <= 139, run.stdout)


if __name__ == '__main__':
    unittest.main()
