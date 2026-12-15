"""shared/third_party/d2r_gfx/gfx/nvn/msl_fast_paths.h (#2560): the runtime replaces the Switch 2 translator's HMMA helper
(the checked form only) and SPIR-V's relaxed compare-and-swap with expected 0 before compiling, and the GPU gives the same
results. The probe is tests/msl_fast_paths_probe.m; the helper is tests/msl_fast_paths_reference.py."""
import ast
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
from dev.game_slot import GameSlot

HEADER = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/msl_fast_paths.h'


def constants(path, names):
    tree = ast.parse(path.read_text())
    return {n.targets[0].id: ast.literal_eval(n.value) for n in tree.body
            if isinstance(n, ast.Assign) and isinstance(n.targets[0], ast.Name) and n.targets[0].id in names}


HEAD = constants(ROOT / 'tests/hmma_reference.py', ('HEAD',))['HEAD']
HELPER = constants(ROOT / 'tests/msl_fast_paths_reference.py', ('HELPER',))['HELPER']
INLINE = 'static inline __attribute__((always_inline))\n'
CALLER = '''
kernel void hmma_caller(device uint *out [[buffer(0)]], uint lane [[thread_index_in_simdgroup]], uint sg [[simdgroup_index_in_threadgroup]])
{
    threadgroup spvUnsafeArray<uint, 1024> _34;
    int l = int(lane), b = int(sg) * 256, z = 0, d1;
    out[lane] = uint(dmsh_hmma16816_f16(l, b, z, z, z, z, z, z, z, z, d1, _34)) + uint(d1);
}
'''
CHECK = '''
kernel void hmma_check(device const uint *in [[buffer(0)]], device uint *out [[buffer(1)]], uint gid [[thread_position_in_grid]],
                       uint lane [[thread_index_in_simdgroup]], uint sg [[simdgroup_index_in_threadgroup]])
{
    threadgroup spvUnsafeArray<uint, 1024> _34;
    int l = int(lane), b = int(sg) * 256, a[8];
    for (int i = 0; i < 8; i++) a[i] = int(in[gid * 8 + i]);
    int d1o, d1n;
    int d0o = hmma_orig(l, b, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], d1o, _34);
    int d0n = hmma_new(l, b, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], d1n, _34);
    out[gid * 4 + 0] = uint(d0o); out[gid * 4 + 1] = uint(d1o); out[gid * 4 + 2] = uint(d0n); out[gid * 4 + 3] = uint(d1n);
}
'''
CAS_HEAD = '''#include <metal_stdlib>
#include <metal_atomic>
using namespace metal;
struct _21
{
    uint _m0[1];
};
'''


def cas_kernel(name, expected='0u', order='memory_order_relaxed'):
    """SPIRV-Cross's form of OpAtomicCompareExchange (as the translator's written-page log comes out)."""
    return f'''
kernel void {name}(device _21& cp_s4 [[buffer(0)]], device uint *o [[buffer(1)]], uint gid [[thread_position_in_grid]])
{{
    int _10 = int(gid);
    uint _11 = gid + 100u;
    uint _12;
    do
    {{
        _12 = {expected};
    }} while (!atomic_compare_exchange_weak_explicit((device atomic_uint*)&cp_s4._m0[_10], &_12, uint(_11), {order}, {order}) && _12 == {expected});
    o[gid] = _12;
}}
'''


def helper_of(text):
    start = text.index('int dmsh_hmma16816_f16(')
    return text[start:text.index('\n}\n', start) + 2]


@unittest.skipUnless(sys.platform == 'darwin', 'needs the macOS toolchain')
class MslFastPaths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.work.name)
        cls.probe = cls.dir / 'probe'
        subprocess.run(['xcrun', 'clang', '-O1', '-fobjc-arc', str(ROOT / 'tests/msl_fast_paths_probe.m'), '-framework', 'Foundation',
                        '-framework', 'Metal', '-o', str(cls.probe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def rewrite(self, text, env=None):
        src, out = self.dir / 'in.metal', self.dir / 'out.metal'
        src.write_text(text)
        r = subprocess.run([str(self.probe), 'rewrite', str(src), str(out)], capture_output=True, text=True,
                           env={**os.environ, **(env or {})}, timeout=60)
        self.assertEqual(r.returncode, 0, r.stderr)
        counts = dict(zip(*[iter(r.stdout.split())] * 2))
        return {k: int(v) for k, v in counts.items()}, out.read_text()

    def compile(self, text, name):
        src, air, lib = self.dir / f'{name}.metal', self.dir / f'{name}.air', self.dir / f'{name}.metallib'
        src.write_text(text)
        subprocess.run(['xcrun', '-sdk', 'macosx', 'metal', '-fmetal-math-mode=safe', '-c', str(src), '-o', str(air)], check=True)
        subprocess.run(['xcrun', '-sdk', 'macosx', 'metallib', str(air), '-o', str(lib)], check=True)
        return lib

    def gpu(self, mode, lib, purpose):
        with GameSlot(owner='tests', purpose=purpose, expect_seconds=60) as slot:
            p = slot.popen([str(self.probe), mode, str(lib)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            try:
                out, err = p.communicate(timeout=40)
            finally:
                if p.poll() is None:
                    p.kill()
                    p.wait(timeout=5)
        if p.returncode == 77:
            self.skipTest('needs Metal 4')
        return p.returncode, out + err

    def test_the_checked_helper_is_replaced_for_both_scratch_lengths(self):
        for length in (1024, 256):
            helper = HELPER.replace('spvUnsafeArray<uint, 1024>&', f'spvUnsafeArray<uint, {length}>&')
            counts, out = self.rewrite(HEAD + INLINE + helper + '\n' + CALLER)
            self.assertEqual(counts, {'hmma': 1, 'cas': 0, 'change': 1}, length)
            new = helper_of(out)
            self.assertIn('simdgroup_multiply_accumulate', new)
            self.assertTrue(new.startswith(helper.split('\n{\n')[0] + '\n{\n'), 'the signature stays as the translator wrote it')
            self.assertIn(CALLER.strip(), out)

    def test_any_other_helper_is_left_alone(self):
        for change in (lambda h: h.replace('128 + ', '129 + ', 1), lambda h: h.replace('fma(', 'fma(-', 1),
                       lambda h: h.replace('int dmsh_hmma16816_f16(', 'int dmsh_hmma16816_f32(')):
            self.assertNotEqual(change(HELPER), HELPER)
            text = HEAD + INLINE + change(HELPER) + '\n' + CALLER.replace('dmsh_hmma16816_f16', 'dmsh_hmma16816_f32')
            counts, out = self.rewrite(text)
            self.assertEqual(counts, {'hmma': 0, 'cas': 0, 'change': 0})
            self.assertEqual(out, text)

    def test_only_relaxed_swaps_expecting_zero_are_replaced(self):
        text = CAS_HEAD + cas_kernel('a') + cas_kernel('b', expected='1u') + cas_kernel('c', order='memory_order_seq_cst')
        counts, out = self.rewrite(text)
        self.assertEqual(counts, {'hmma': 0, 'cas': 1, 'change': 1})
        self.assertIn('atomic_load_explicit', out.split('kernel void b')[0])
        self.assertNotIn('atomic_load_explicit', out.split('kernel void b')[1])

    def test_off_switch(self):
        text = HEAD + INLINE + HELPER + '\n' + CALLER + cas_kernel('a').replace('_21&', 'spvUnsafeArray<uint, 1>&')
        counts, out = self.rewrite(text, {'TOTK_MSL_FAST': '0'})
        self.assertEqual(counts, {'hmma': 0, 'cas': 0, 'change': 0})
        self.assertEqual(out, text)

    def test_the_gpu_gives_the_same_halves(self):
        _, out = self.rewrite(HEAD + INLINE + HELPER + '\n' + CALLER)
        orig = HELPER.replace('dmsh_hmma16816_f16(', 'hmma_orig(')
        new = helper_of(out).replace('dmsh_hmma16816_f16(', 'hmma_new(')
        lib = self.compile(HEAD + INLINE + orig + '\n' + INLINE + new + '\n' + CHECK, 'hmma')
        rc, text = self.gpu('hmma', lib, 'msl_fast_paths HMMA identity')
        self.assertEqual(rc, 0, text)
        self.assertIn('4194304 halves, 0 differ', text)   # random halves, then arbitrary bit patterns
        # the check sees a difference: a helper that rounds one result differently
        wrong = new.replace('return int(as_type<uint>(half2(r0)));', 'return int(as_type<uint>(half2(r0))) ^ 1;')
        lib = self.compile(HEAD + INLINE + orig + '\n' + INLINE + wrong + '\n' + CHECK, 'hmma-wrong')
        rc, text = self.gpu('hmma', lib, 'msl_fast_paths HMMA identity (negative)')
        self.assertEqual(rc, 1, text)

    def test_the_gpu_swaps_the_same(self):
        _, out = self.rewrite(CAS_HEAD + cas_kernel('cas_new'))
        self.assertIn('atomic_load_explicit', out)
        lib = self.compile(out + cas_kernel('cas_orig'), 'cas')
        rc, text = self.gpu('cas', lib, 'msl_fast_paths CAS identity')
        self.assertEqual(rc, 0, text)
        self.assertIn('cas results same, original as expected yes', text)


class Wiring(unittest.TestCase):
    def test_every_compile_and_no_stale_prebuilt_library(self):
        nvn = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
        link = nvn / 'msl_fast_paths.h'
        self.assertTrue(link.is_symlink())
        self.assertEqual(link.resolve(), HEADER.resolve())
        src = (nvn / 'nvn_mtl.m').read_text()
        library = re.search(r'static id<MTLLibrary> totk_msl_library\(NSString \*source, NSError \*\*err\) \{(.*?)\n\}', src, re.S)[1]
        self.assertIn('msl_fast_paths(source)', library)
        self.assertRegex(library, r'msl_fix_depth_gather\(fast\)')
        prebuilt = re.search(r'static NSString \*shader_lib_prebuilt_path\(NSData \*src\) \{(.*?)\n\}', src, re.S)[1]
        self.assertIn('if (msl_fast_paths_change(src)) return nil;', prebuilt)


if __name__ == '__main__':
    unittest.main()
