"""PR #1741 (seedds/nxnative 37f076a5, MIT): inline scalar uint/int spvMulExtended via 64-bit product halves."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402

HELPER = (
    'template<typename T, typename U, typename V>\n'
    '[[clang::optnone]] T spvMulExtended(V l, V r)\n'
    '{\n'
    '    return T{U(l * r), U(mulhi(l, r))};\n'
    '}\n'
)


def load_oot_shader_libs():
    spec = importlib.util.spec_from_file_location('oot_build_shader_libs', ROOT / 'games/oot/scripts/build_shader_libs.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class OotMulExtendedTransformTest(unittest.TestCase):
    def setUp(self):
        self.tool = load_oot_shader_libs()

    def test_rewrites_exact_helper_and_is_idempotent(self):
        src = '#include <metal_stdlib>\nusing namespace metal;\n' + HELPER + 'fragment float4 main0() { return float4(0); }\n'
        patched = self.tool.mul_extended(src)
        self.assertNotEqual(patched, src)
        self.assertIn('spvMulExtended(uint l, uint r)', patched)
        self.assertIn('ulong p = ulong(l) * ulong(r);', patched)
        self.assertIn('spvMulExtended(int l, int r)', patched)
        self.assertIn('long p = long(l) * long(r);', patched)
        # Original optnone template remains for vector calls.
        self.assertIn('[[clang::optnone]] T spvMulExtended(V l, V r)', patched)
        self.assertEqual(self.tool.mul_extended(patched), patched)

    def test_leaves_unrelated_or_nonstandard_sources_unchanged(self):
        plain = '#include <metal_stdlib>\nfragment float4 main0() { return float4(1); }\n'
        self.assertEqual(self.tool.mul_extended(plain), plain)
        custom = HELPER.replace('mulhi(l, r)', 'custom_mulhi(l, r)')
        self.assertEqual(self.tool.mul_extended(custom), custom)
        dup = HELPER + HELPER
        self.assertEqual(self.tool.mul_extended(dup), dup)

    def test_selective_recompile_from_legacy_manifest_and_reuse(self):
        with tempfile.TemporaryDirectory(prefix='mng-mul-ext-') as tmp:
            root = Path(tmp)
            cache, out = root / 'cache', root / 'out'
            cache.mkdir()
            out.mkdir()
            mul_src = '#include <metal_stdlib>\nusing namespace metal;\n' + HELPER + 'kernel void main0() {}\n'
            plain_src = '#include <metal_stdlib>\nusing namespace metal;\nkernel void main0() {}\n'
            (cache / 'aaa_b.metal').write_text(mul_src)
            (cache / 'bbb_b.metal').write_text(plain_src)
            mul_sha = hashlib.sha256(mul_src.encode()).hexdigest()
            plain_sha = hashlib.sha256(plain_src.encode()).hexdigest()

            identity = ' '.join(['fake 1', *self.tool.METAL_FLAGS])
            (out / 'compiler.txt').write_text(identity)
            (out / f'{mul_sha}.metallib').write_bytes(b'old-mul-lib')
            (out / f'{plain_sha}.metallib').write_bytes(b'old-plain-lib')
            legacy_manifest = {
                'schema': 1,
                'compiler': identity,
                'complete': True,
                'subset': False,
                'sources': {'aaa_b.metal': mul_sha, 'bbb_b.metal': plain_sha},
                'files': {
                    f'{mul_sha}.metallib': hashlib.sha256(b'old-mul-lib').hexdigest(),
                    f'{plain_sha}.metallib': hashlib.sha256(b'old-plain-lib').hexdigest(),
                },
                'parser_depths': {},
            }
            (out / 'libraries-manifest.json').write_text(json.dumps(legacy_manifest))

            compiled = []

            def fake_metal(args, **kwargs):
                src_path = Path(args[-1])
                compiled.append((src_path.name, src_path.read_text()))
                Path(args[args.index('-o') + 1]).write_bytes(b'new-mul-lib')
                return subprocess.CompletedProcess(args, 0, stdout='', stderr='')

            with patch.object(self.tool, 'metal_compiler', return_value=('metal', 'fake 1', None)), \
                    patch.object(self.tool.subprocess, 'run', side_effect=fake_metal), \
                    patch('builtins.print'), \
                    patch.object(sys, 'argv', ['build_shader_libs.py', '--cache', str(cache), '--out', str(out)]):
                with self.assertRaises(SystemExit) as r1:
                    self.tool.main()
                self.assertEqual(r1.exception.code, 0)

                # Only the spvMulExtended shader recompiled, with patched MSL, under the unpatched SHA-256 name.
                self.assertEqual(len(compiled), 1)
                self.assertIn('spvMulExtended(uint l, uint r)', compiled[0][1])
                self.assertEqual((out / f'{mul_sha}.metallib').read_bytes(), b'new-mul-lib')
                self.assertEqual((out / f'{plain_sha}.metallib').read_bytes(), b'old-plain-lib')
                self.assertEqual(list(out.glob('*.patched.metal')), [])

                manifest = json.loads((out / 'libraries-manifest.json').read_text())
                self.assertEqual(manifest['msl_transform'], self.tool.MSL_TRANSFORM_VERSION)
                self.assertEqual(manifest['msl_transformed'], [f'{mul_sha}.metallib'])

                # Second run compiles nothing.
                compiled.clear()
                with self.assertRaises(SystemExit) as r2:
                    self.tool.main()
                self.assertEqual(r2.exception.code, 0)
                self.assertEqual(compiled, [])

    def test_runtime_nvn_mtl_wires_msl_fix_mul_extended(self):
        mtl = (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
        self.assertIn('static NSString *msl_fix_mul_extended(NSString *src)', mtl)
        self.assertIn('msl_fix_mul_extended(msl_fix_depth_gather(source))', mtl)

    def test_real_metal_gpu_extended_multiply_exact(self):
        found = build_app.metal_compiler()
        if not found:
            self.skipTest('requires the macOS Metal toolchain')
        metal, _, env = found
        kernel_msl = (
            '#include <metal_stdlib>\n'
            'using namespace metal;\n'
            + HELPER +
            'struct URes { uint _m0; uint _m1; };\n'
            'struct IRes { int _m0; int _m1; };\n'
            'struct U2Res { uint2 _m0; uint2 _m1; };\n'
            'kernel void k(device const uint* ua [[buffer(0)]], device const uint* ub [[buffer(1)]],\n'
            '              device uint* uout [[buffer(2)]], device int* iout [[buffer(3)]],\n'
            '              device uint2* vout [[buffer(4)]], uint id [[thread_position_in_grid]]) {\n'
            '    uint a = ua[id], b = ub[id];\n'
            '    URes u_var = spvMulExtended<URes, uint>(a, b);\n'
            '    URes u_pow2 = spvMulExtended<URes, uint>(a, 16u);\n'
            '    URes u_nonp2 = spvMulExtended<URes, uint>(a, 0xAAAAAAABu);\n'
            '    uout[id * 6 + 0] = u_var._m0;   uout[id * 6 + 1] = u_var._m1;\n'
            '    uout[id * 6 + 2] = u_pow2._m0;  uout[id * 6 + 3] = u_pow2._m1;\n'
            '    uout[id * 6 + 4] = u_nonp2._m0; uout[id * 6 + 5] = u_nonp2._m1;\n'
            '    int sa = as_type<int>(a), sb = as_type<int>(b);\n'
            '    IRes i_var = spvMulExtended<IRes, int>(sa, sb);\n'
            '    IRes i_lit = spvMulExtended<IRes, int>(sa, -1431655765);\n'
            '    iout[id * 4 + 0] = i_var._m0; iout[id * 4 + 1] = i_var._m1;\n'
            '    iout[id * 4 + 2] = i_lit._m0; iout[id * 4 + 3] = i_lit._m1;\n'
            '    U2Res v = spvMulExtended<U2Res, uint2>(uint2(a, b), uint2(b, 16u));\n'
            '    vout[id * 2 + 0] = v._m0; vout[id * 2 + 1] = v._m1;\n'
            '}\n'
        )
        patched = self.tool.mul_extended(kernel_msl)
        self.assertNotEqual(patched, kernel_msl)
        runner_objc = r'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdint.h>
#include <stdio.h>
int main(int argc, char **argv) {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) { fprintf(stderr, "no metal device\n"); return 2; }
        NSError *err = nil;
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
        id<MTLLibrary> lib = [dev newLibraryWithURL:url error:&err];
        if (!lib) { fprintf(stderr, "lib: %s\n", err.localizedDescription.UTF8String); return 3; }
        id<MTLFunction> fn = [lib newFunctionWithName:@"k"];
        id<MTLComputePipelineState> pso = [dev newComputePipelineStateWithFunction:fn error:&err];
        if (!pso) { fprintf(stderr, "pso: %s\n", err.localizedDescription.UTF8String); return 4; }
        NSData *aData = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[2]]];
        NSData *bData = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[3]]];
        NSUInteger n = aData.length / sizeof(uint32_t);
        id<MTLBuffer> ba = [dev newBufferWithBytes:aData.bytes length:aData.length options:MTLResourceStorageModeShared];
        id<MTLBuffer> bb = [dev newBufferWithBytes:bData.bytes length:bData.length options:MTLResourceStorageModeShared];
        id<MTLBuffer> bu = [dev newBufferWithLength:n * 6 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
        id<MTLBuffer> bi = [dev newBufferWithLength:n * 4 * sizeof(int32_t) options:MTLResourceStorageModeShared];
        id<MTLBuffer> bv = [dev newBufferWithLength:n * 4 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
        id<MTLCommandQueue> q = [dev newCommandQueue];
        id<MTLCommandBuffer> cb = [q commandBuffer];
        id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
        [enc setComputePipelineState:pso];
        [enc setBuffer:ba offset:0 atIndex:0];
        [enc setBuffer:bb offset:0 atIndex:1];
        [enc setBuffer:bu offset:0 atIndex:2];
        [enc setBuffer:bi offset:0 atIndex:3];
        [enc setBuffer:bv offset:0 atIndex:4];
        [enc dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(MIN(n, (NSUInteger)64), 1, 1)];
        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.error) { fprintf(stderr, "cb: %s\n", cb.error.localizedDescription.UTF8String); return 5; }
        [[NSData dataWithBytes:bu.contents length:bu.length] writeToFile:[NSString stringWithUTF8String:argv[4]] atomically:YES];
        [[NSData dataWithBytes:bi.contents length:bi.length] writeToFile:[NSString stringWithUTF8String:argv[5]] atomically:YES];
        [[NSData dataWithBytes:bv.contents length:bv.length] writeToFile:[NSString stringWithUTF8String:argv[6]] atomically:YES];
        return 0;
    }
}
'''
        with tempfile.TemporaryDirectory(prefix='mng-mul-gpu-') as tmp:
            root = Path(tmp)
            src = root / 'k.metal'
            lib = root / 'k.metallib'
            src.write_text(patched)
            r = subprocess.run([metal, *self.tool.METAL_FLAGS, '-o', lib, src], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

            runner_m = root / 'run.m'
            runner_bin = root / 'run'
            runner_m.write_text(runner_objc)
            c = subprocess.run(['clang', '-fobjc-arc', '-framework', 'Foundation', '-framework', 'Metal',
                                str(runner_m), '-o', str(runner_bin)], capture_output=True, text=True, timeout=60)
            self.assertEqual(c.returncode, 0, c.stdout + c.stderr)

            vals = [0, 1, 2, 3, 7, 15, 16, 17, 0x10000, 0x7FFFFFFE, 0x7FFFFFFF,
                    0x80000000, 0x80000001, 0xAAAAAAAB, 0xFFFFFFFE, 0xFFFFFFFF]
            pairs_a, pairs_b = [], []
            for x in vals:
                for y in vals:
                    pairs_a.append(x)
                    pairs_b.append(y)
            fa, fb = root / 'a.bin', root / 'b.bin'
            fu, fi, fv = root / 'u.bin', root / 'i.bin', root / 'v.bin'
            fa.write_bytes(struct.pack(f'<{len(pairs_a)}I', *pairs_a))
            fb.write_bytes(struct.pack(f'<{len(pairs_b)}I', *pairs_b))
            run = subprocess.run([str(runner_bin), str(lib), str(fa), str(fb), str(fu), str(fi), str(fv)],
                                 capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

            uout = struct.unpack(f'<{len(pairs_a) * 6}I', fu.read_bytes())
            iout = struct.unpack(f'<{len(pairs_a) * 4}i', fi.read_bytes())
            vout = struct.unpack(f'<{len(pairs_a) * 4}I', fv.read_bytes())

            def s32(v):
                v &= 0xFFFFFFFF
                return v - 0x100000000 if v >= 0x80000000 else v

            for idx, (a, b) in enumerate(zip(pairs_a, pairs_b)):
                for off, rhs in ((0, b), (2, 16), (4, 0xAAAAAAAB)):
                    p = a * rhs
                    self.assertEqual((uout[idx * 6 + off], uout[idx * 6 + off + 1]), (p & 0xFFFFFFFF, (p >> 32) & 0xFFFFFFFF))
                sa, sb = s32(a), s32(b)
                for off, rhs in ((0, sb), (2, -1431655765)):
                    p = sa * rhs
                    self.assertEqual((iout[idx * 4 + off], iout[idx * 4 + off + 1]), (s32(p), s32(p >> 32)))
                p0, p1 = a * b, b * 16
                self.assertEqual(vout[idx * 4:idx * 4 + 4],
                                 (p0 & 0xFFFFFFFF, p1 & 0xFFFFFFFF, (p0 >> 32) & 0xFFFFFFFF, (p1 >> 32) & 0xFFFFFFFF))


if __name__ == '__main__':
    unittest.main()
