"""A discarded pixel goes on for its neighbours (PR #2630, 2026-12-23: the grey-blue steps where Tears of the Kingdom's clouds
met what stood in front of them, Switch 2 Edition). A Switch 2 shader ends a discarded pixel at once and asks for texture
levels afterwards; the GPU takes a level from a group of four pixels, so the ones beside it got a level wrong by whole steps.
shared/third_party/d2r_gfx/gfx/nvn/msl_quad_discard.h lets the return wait until the whole group is discarded. Checked here:
which sources the rule changes and that it changes nothing else, that the case comes out right on this Mac's GPU (and wrong
without the rule), and that the graphics layer applies it."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

HEADER = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/msl_quad_discard.h'
LAYER = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'

# Laid out as SPIRV-Cross writes a translated shader; made up for this test. A pixel is kept where the first texture's w
# says so; the level is asked for at a place read from that texture after the return, which a pixel that ended never read.
# What its neighbours get then depends on what its registers were left with: here (Apple M6) all of them get a wrong level,
# with a few more lines after the return none did.
SHADER = '''#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct main0_in
{
    float2 m_1 [[user(locn0)]];
};

struct main0_out
{
    float4 m_2 [[color(0)]];
};

fragment main0_out main0(main0_in in [[stage_in]], texture2d<float> places [[texture(0)]], texture2d<float> picture [[texture(1)]], sampler near [[sampler(0)]], sampler far [[sampler(1)]])
{
    main0_out out = {};
    bool _7 = places.sample(near, in.m_1, level(0.0)).w > 0.5;
    if (!_7)
    {
        discard_fragment();
    }
    if (!_7)
    {
        out.m_2.x = 0.0;
        out.m_2.y = 0.0;
        out.m_2.z = 0.0;
        out.m_2.w = 0.0;
        return out;
    }
    float2 _9 = places.sample(near, in.m_1, level(0.0)).xy;
    float2 _10 = _9 * float2(3.0);
    out.m_2.x = picture.calculate_clamped_lod(far, _10);
    out.m_2.y = picture.sample(far, _10).x;
    out.m_2.z = _10.x;
    out.m_2.w = 1.0;
    return out;
}
'''
RETURN = '''    if (!_7)
    {
        out.m_2.x = 0.0;
        out.m_2.y = 0.0;
        out.m_2.z = 0.0;
        out.m_2.w = 0.0;
        return out;
    }
'''
WAITS = RETURN.replace('if (!_7)', 'if (quad_all(!_7))')
LEVEL = '    out.m_2.x = picture.calculate_clamped_lod(far, _10);\n'

# argv: a folder. For each <name>.metal there: <name>.out with the changed source, when the rule changes it. With "draw" as
# well: a.metal, b.metal ... are drawn with the same input and each kept pixel is compared with nobody.metal's.
PROBE = r'''
#import <Metal/Metal.h>
#include "msl_quad_discard.h"
enum { SIZE = 256 };
static NSString *read_text(NSString *p) { return [NSString stringWithContentsOfFile:p encoding:NSUTF8StringEncoding error:nil]; }
static id<MTLTexture> made(id<MTLDevice> dev, int size, int levels, MTLTextureUsage usage) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:size height:size mipmapped:levels > 1];
    d.mipmapLevelCount = levels; d.usage = usage; d.storageMode = MTLStorageModeShared; return [dev newTextureWithDescriptor:d]; }
int main(int argc, char **argv) { @autoreleasepool {
    NSString *dir = @(argv[1]);
    if (argc == 2) {
        for (NSString *n in [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:nil]) if ([n hasSuffix:@".metal"]) {
            NSString *p = [dir stringByAppendingPathComponent:n];
            [msl_quad_discard(read_text(p)) writeToFile:[p.stringByDeletingPathExtension stringByAppendingString:@".out"] atomically:NO encoding:NSUTF8StringEncoding error:nil]; }
        return 0; }
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev || ![dev supportsFamily:MTLGPUFamilyApple7]) { puts("no GPU of the kind the games need"); return 0; }
    static float place[SIZE * SIZE][4], got[8][SIZE * SIZE][4];
    for (int y = 0; y < SIZE; y++) for (int x = 0; x < SIZE; x++) { float *p = place[y * SIZE + x];
        p[0] = (x + 0.5f) / SIZE; p[1] = (y + 0.5f) / SIZE; p[3] = (x * 5 + y * 3) % 37 >= 18; }
    id<MTLTexture> places = made(dev, SIZE, 1, MTLTextureUsageShaderRead), picture = made(dev, SIZE, 9, MTLTextureUsageShaderRead);
    [places replaceRegion:MTLRegionMake2D(0, 0, SIZE, SIZE) mipmapLevel:0 withBytes:place bytesPerRow:SIZE * 16];
    for (int l = 0; l < 9; l++) { int s = SIZE >> l; float *px = calloc((size_t)(s * s), 16); for (int i = 0; i < s * s; i++) px[i * 4] = l;   // each level its own number
        [picture replaceRegion:MTLRegionMake2D(0, 0, s, s) mipmapLevel:l withBytes:px bytesPerRow:s * 16]; free(px); }
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new]; id<MTLSamplerState> near = [dev newSamplerStateWithDescriptor:sd];
    sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeRepeat; sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear; sd.mipFilter = MTLSamplerMipFilterLinear;
    id<MTLSamplerState> far = [dev newSamplerStateWithDescriptor:sd];
    NSString *vs = @"#include <metal_stdlib>\nusing namespace metal;\nstruct V { float4 p [[position]]; float2 uv [[user(locn0)]]; };\n"
                    "vertex V v(uint i [[vertex_id]]) { float2 c = float2(float((i << 1) & 2), float(i & 2)); V o; o.p = float4(c * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = c; return o; }\n";
    NSError *e = nil; id<MTLFunction> vf = [[dev newLibraryWithSource:vs options:nil error:&e] newFunctionWithName:@"v"];
    id<MTLCommandQueue> q = [dev newCommandQueue]; MTLCompileOptions *opts = [MTLCompileOptions new]; opts.mathMode = MTLMathModeSafe;
    NSArray *names = @[@"nobody", @"written", @"rule"];
    for (NSUInteger n = 0; n < names.count; n++) {
        id<MTLLibrary> lib = [dev newLibraryWithSource:read_text([dir stringByAppendingFormat:@"/%@.metal", names[n]]) options:opts error:&e];
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = vf; d.fragmentFunction = [lib newFunctionWithName:@"main0"];
        d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        id<MTLRenderPipelineState> ps = lib ? [dev newRenderPipelineStateWithDescriptor:d error:&e] : nil;
        if (!ps) { fprintf(stderr, "%s: %s\n", [names[n] UTF8String], e.localizedDescription.UTF8String); return 1; }
        id<MTLTexture> target = made(dev, SIZE, 1, MTLTextureUsageRenderTarget);
        MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new]; rp.colorAttachments[0].texture = target; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
        id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
        [enc setRenderPipelineState:ps]; [enc setFragmentTexture:places atIndex:0]; [enc setFragmentTexture:picture atIndex:1];
        [enc setFragmentSamplerState:near atIndex:0]; [enc setFragmentSamplerState:far atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [enc endEncoding]; [cb commit]; [cb waitUntilCompleted];
        if (cb.error) { fprintf(stderr, "%s: %s\n", [names[n] UTF8String], cb.error.localizedDescription.UTF8String); return 1; }
        [target getBytes:got[n] bytesPerRow:SIZE * 16 fromRegion:MTLRegionMake2D(0, 0, SIZE, SIZE) mipmapLevel:0]; }
    int beside = 0, wrong[3] = {0}, whole[3] = {0}, drawn[3] = {0};
    for (int y = 0; y < SIZE; y++) for (int x = 0; x < SIZE; x++) { int i = y * SIZE + x, x0 = x & ~1, y0 = y & ~1, kept = place[i][3] > 0.5f, all = 1;
        for (int k = 0; k < 4; k++) all &= place[(y0 + (k >> 1)) * SIZE + x0 + (k & 1)][3] > 0.5f;
        beside += kept && !all;
        for (int n = 1; n < 3; n++) { if (!kept) { drawn[n] += got[n][i][3] != 0; continue; }
            int off = fabsf(got[n][i][0] - got[0][i][0]) > 0.01f || fabsf(got[n][i][1] - got[0][i][1]) > 0.01f; if (all) whole[n] += off; else wrong[n] += off; } }
    printf("beside %d written %d rule %d whole %d %d drawn %d %d\n", beside, wrong[1], wrong[2], whole[1], whole[2], drawn[1], drawn[2]);
    return 0; } }
'''


@unittest.skipUnless(sys.platform == 'darwin', 'Foundation and Metal')
class QuadDiscard(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.folder = Path(cls.temporary.name)
        cls.addClassCleanup(cls.temporary.cleanup)
        (cls.folder / 'probe.m').write_text(PROBE)
        cls.probe = cls.folder / 'probe'
        build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-I', str(HEADER.parent),
                                str(cls.folder / 'probe.m'), '-framework', 'Foundation', '-framework', 'Metal', '-o', str(cls.probe)],
                               capture_output=True, text=True)
        assert build.returncode == 0, build.stderr[-3000:]

    def changed(self, **sources):
        """The rule's source for each, None where it leaves the shader as it is."""
        with tempfile.TemporaryDirectory() as d:
            for name, text in sources.items():
                (Path(d) / f'{name}.metal').write_text(text)
            subprocess.run([str(self.probe), d], check=True)
            return {name: (Path(d) / f'{name}.out').read_text() if (Path(d) / f'{name}.out').is_file() else None for name in sources}

    def test_the_return_waits_for_the_group_and_nothing_else_changes(self):
        later = SHADER.replace(RETURN, '    float _8 = in.m_1.x;\n    if (_8 > 2.0)\n    {\n        _8 = 2.0;\n    }\n' + RETURN)
        named = SHADER.replace('_7', '_301').replace('m_2', 'm_58')
        spelled = SHADER.replace('!_7', 'in.m_1.x < 0.25')
        got = self.changed(plain=SHADER, later=later, named=named, spelled=spelled)
        self.assertEqual(got['plain'], SHADER.replace(RETURN, WAITS))
        self.assertEqual(got['later'], later.replace(RETURN, WAITS), 'the return some lines after the discard')
        self.assertEqual(got['named'], named.replace('    if (!_301)\n    {\n        out', '    if (quad_all(!_301))\n    {\n        out'),
                         'a new translator gives other names')
        self.assertEqual(got['spelled'].count('    if (quad_all(in.m_1.x < 0.25))\n'), 1)

    def test_each_discard_of_a_shader(self):
        second = SHADER.replace(LEVEL, SHADER[SHADER.index('    if (!_7)\n    {\n        discard'):SHADER.index('    float2 _9')].replace('!_7', '_10.x > 9.0') + LEVEL)
        got = self.changed(two=second)['two']
        self.assertEqual(re.findall(r'quad_all\((.*?)\)\)\n', got), ['!_7', '_10.x > 9.0'])
        self.assertEqual(got.count('discard_fragment();'), 2)

    def test_what_it_leaves_alone(self):
        inside = re.sub(r'(?m)^(?=.)', '    ', SHADER[SHADER.index('    if (!_7)'):SHADER.index('    float2 _9')])
        kept = {
            'no_level_after': SHADER.replace(LEVEL, ''),
            'level_only_before': SHADER.replace(LEVEL, '').replace('    if (!_7)\n    {\n        discard', LEVEL.replace('_10', 'in.m_1') + '    if (!_7)\n    {\n        discard'),
            'loop_after': SHADER.replace(LEVEL, '    for (int i = 0; i < int(_10.x); i++)\n    {\n        _10 += float2(0.1);\n    }\n' + LEVEL),
            'do_after': SHADER.replace(LEVEL, '    do\n    {\n        _10 += float2(0.1);\n    } while (_10.x < 1.0);\n' + LEVEL),
            'store_after': SHADER.replace(LEVEL, LEVEL + '    (*spvDescriptorSet0.fp_s1)._m0[2] = 1u;\n'),
            'write_after': SHADER.replace(LEVEL, LEVEL + '    spvDescriptorSet0.fp_i1.write(float4(1.0), uint2(0u));\n'),
            'atomic_after': SHADER.replace(LEVEL, LEVEL + '    uint _11 = atomic_fetch_add_explicit(count, 1u, memory_order_relaxed);\n'),
            'other_condition': SHADER.replace(RETURN, RETURN.replace('!_7', '_7')),
            'new_value_between': SHADER.replace(RETURN, '    _7 = in.m_1.x > 0.5;\n' + RETURN),
            'inside_a_branch': SHADER.replace(SHADER[SHADER.index('    if (!_7)'):SHADER.index('    float2 _9')], '    if (in.m_1.y > 0.1)\n    {\n' + inside + '    }\n'),
            'no_return': SHADER.replace(RETURN, ''),
            'no_discard': SHADER.replace('discard_fragment();', 'out.m_2.x = 0.0;'),
            'already_waits': SHADER.replace(RETURN, WAITS),
        }
        for name, text in kept.items():
            self.assertNotEqual(text, SHADER, name)
        self.assertEqual({n for n, text in self.changed(**kept).items() if text is not None}, set())

    def test_a_kept_pixel_gets_its_level_on_the_gpu(self):
        nobody = SHADER.replace(SHADER[SHADER.index('    if (!_7)'):SHADER.index('    float2 _9')], '')
        with tempfile.TemporaryDirectory() as d:
            for name, text in (('nobody', nobody), ('written', SHADER), ('rule', self.changed(a=SHADER)['a'])):
                (Path(d) / f'{name}.metal').write_text(text)
            r = subprocess.run([str(self.probe), d, 'draw'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        if r.stdout.startswith('no GPU'):
            self.skipTest(r.stdout.strip())
        beside, written, rule, *whole = map(int, re.findall(r'\d+', r.stdout))
        self.assertGreater(beside, 10000)
        self.assertEqual(rule, 0, 'a pixel beside a discarded one has the level it has with nobody discarded')
        self.assertEqual(whole, [0, 0, 0, 0], 'groups nobody left are the same either way, and a discarded pixel draws nothing')
        if not written:
            self.skipTest('this GPU gives the right level without the rule too')
        self.assertGreater(written, beside // 2, 'without the rule the levels are wrong: the test sees the fault it is for')


class Wiring(unittest.TestCase):
    def test_the_layer_applies_it(self):
        text = game_text(LAYER)
        self.assertIn('#if defined(GAME_NS2) && !TARGET_OS_IPHONE\n    if (stage == 1) full = quad_discard_load(o, full, j[@"entry"]);', text)
        load = text[text.index('static NSString *quad_discard_load('):]
        load = load[:load.index('\n}\n')]
        for part in ('TOTK_QUAD_DISCARD', 'shader_device_libs()', 'msl_quad_discard(src)', 'o->fn = fn; o->quad_discard = 1;', 'return text;'):
            self.assertIn(part, load)
        self.assertRegex(text, r'if \(keep_src \|\| [^\n]*o->quad_discard\) o->src = full;')   # its variants start from it
        key = text[text.index('static NSString *pso_archive_key('):]
        self.assertIn('if (fs && fs->quad_discard) tail = ', key[:key.index('\n}\n')])   # and its pipelines have keys of their own

    def test_by_the_shape_of_the_code_and_not_by_a_shaders_key(self):
        self.assertNotRegex(game_text(HEADER), r'[0-9a-f]{16}')


if __name__ == '__main__':
    unittest.main()
