"""#2560: the Switch 2 translators of Tears of the Kingdom (Switch 2 Edition) and Donkey Kong Bananza write HMMA.16816 on
the GPU's matrix unit (games/totk/tools/totk_xlate/TensorMsl.cs) and write the raw write log, which the host never reads,
only when it asks (patch 0019, as Ocarina of Time's 0022). Their movies went 15.5 -> about 51 fps.

Checked here: TensorMsl.cs's body, put in the translator's per-lane helper (tests/xlate_hmma_reference.py) the way
TensorMsl.Rewrite does, gives the helper's results bit for bit on the GPU (tests/xlate_hmma_probe.m), and a body that
rounds one result differently is caught; the service calls it for compute shaders; 0019 skips the log on the host's word 1025 before any
of it and is in those two games' recipes only (the shared translator's players translate nothing again); and the two prebuilt translators
carry the body while the shared one does not."""
import ast
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
from dev.game_slot import GameSlot

SOURCE = ROOT / 'games/totk/tools/totk_xlate'
TENSOR = (SOURCE / 'TensorMsl.cs').read_text()
LOG_FIX = '0019-optional-unconsumed-raw-write-log.patch'
OWN = ('games/totk2', 'games/dkb', 'games/botw2', 'games/splr')


def constant(path, name):
    tree = ast.parse(path.read_text())
    return next(ast.literal_eval(n.value) for n in tree.body if isinstance(n, ast.Assign) and n.targets[0].id == name)


HEAD = constant(ROOT / 'tests/hmma_reference.py', 'HEAD')
HELPER = constant(ROOT / 'tests/xlate_hmma_reference.py', 'HELPER')
INLINE = 'static inline __attribute__((always_inline))\n'
CHECK = '''
kernel void hmma_check(device const uint *in [[buffer(0)]], device uint *out [[buffer(1)]], uint gid [[thread_position_in_grid]],
                       uint lane [[thread_index_in_simdgroup]], uint sg [[simdgroup_index_in_threadgroup]])
{
    threadgroup spvUnsafeArray<uint, 1024> _34, _35;   // each body its own: the smaller layout puts a subgroup's words elsewhere
    int l = int(lane), b = int(sg) * 256, a[8];
    for (int i = 0; i < 8; i++) a[i] = int(in[gid * 8 + i]);
    int d1o, d1n;
    int d0o = hmma_orig(l, b, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], d1o, _34);
    int d0n = hmma_new(l, b, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], d1n, _35);
    out[gid * 4 + 0] = uint(d0o); out[gid * 4 + 1] = uint(d1o); out[gid * 4 + 2] = uint(d0n); out[gid * 4 + 3] = uint(d1n);
}
'''


def tensor_rewrite(helper, small=False):
    """TensorMsl.Rewrite on one helper: its body (Body, or SmallBody() for a shader over Metal's threadgroup memory),
    placeholders (Keys) and their order (Longest), from the C# file."""
    body = re.search(r'const string Body = """\n(.*?)\n""";', TENSOR, re.S)[1]
    if small:
        after = re.search(r'const string AfterStage = "(.*?)\\n";', TENSOR)[1]
        stage = re.search(r'const string SmallStage = """\n(.*?)\n""";', TENSOR, re.S)[1]
        body = stage + body[body.index(after):].replace('&S[B]', '&S[B >> 1]')
    keys = re.findall(r'"(\w+)"', re.search(r'string\[\] Keys = \{([^}]*)\}', TENSOR)[1])
    longest = [int(x) for x in re.search(r'int\[\] Longest = \{([^}]*)\}', TENSOR)[1].split(',')]
    head = r'\nint dmsh_hmma16816_f16\(' + r'thread const int& (\w+), ' * 10 + r'thread int& (\w+), threadgroup spvUnsafeArray<uint, \d+>& (\w+)\)\n\{\n'
    names = re.search(head, '\n' + helper).groups()
    for i in longest:
        body = re.sub(r'(?<![A-Za-z0-9_])' + keys[i] + r'(?![A-Za-z0-9_])', names[i], body)
    return helper[:helper.index('\n{\n') + 1] + body


class TensorBody(unittest.TestCase):
    def test_every_placeholder_once_in_order(self):
        keys = re.findall(r'"(\w+)"', re.search(r'string\[\] Keys = \{([^}]*)\}', TENSOR)[1])
        longest = [int(x) for x in re.search(r'int\[\] Longest = \{([^}]*)\}', TENSOR)[1].split(',')]
        self.assertEqual(sorted(longest), list(range(len(keys))))
        lengths = [len(keys[i]) for i in longest]
        self.assertEqual(lengths, sorted(lengths, reverse=True))

    def test_the_service_lowers_compute_shaders(self):
        service = (SOURCE / 'Service.cs').read_text()
        self.assertRegex(service, r'if \(stage == "cs"\) src = TensorMsl\.Rewrite\(src\);[^\n]*\n\s*src = PostProcess\(src, depthSlots\);')

    @unittest.skipUnless(sys.platform == 'darwin', 'needs Metal')
    def test_the_gpu_gives_the_helpers_halves(self):
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            probe = work / 'probe'
            subprocess.run(['xcrun', 'clang', '-O1', '-fobjc-arc', str(ROOT / 'tests/xlate_hmma_probe.m'), '-framework', 'Foundation',
                            '-framework', 'Metal', '-o', str(probe)], check=True)
            new = tensor_rewrite(HELPER)
            self.assertIn('simdgroup_multiply_accumulate', new)
            wrong = new.replace('return int(as_type<uint>(half2(r0)));', 'return int(as_type<uint>(half2(r0))) ^ 1;')
            self.assertNotEqual(wrong, new)
            small = tensor_rewrite(HELPER, small=True)
            self.assertNotIn('+ 192 +', small)
            swapped = small.replace('h + 128, 8, ulong2(0, 8)', 'h + 128, 8, ulong2(0, 0)')
            self.assertNotEqual(swapped, small)
            for name, body, want in (('right', new, (0, ' 0 differ')), ('wrong', wrong, (1, None)),
                                     ('small', small, (0, ' 0 differ')), ('small-wrong', swapped, (1, None))):
                src = HEAD + INLINE + HELPER.replace('dmsh_hmma16816_f16(', 'hmma_orig(') + '\n' + INLINE + \
                    body.replace('dmsh_hmma16816_f16(', 'hmma_new(') + '\n' + CHECK
                (work / f'{name}.metal').write_text(src)
                subprocess.run(['xcrun', '-sdk', 'macosx', 'metal', '-fmetal-math-mode=safe', '-c', str(work / f'{name}.metal'),
                                '-o', str(work / f'{name}.air')], check=True)
                subprocess.run(['xcrun', '-sdk', 'macosx', 'metallib', str(work / f'{name}.air'), '-o', str(work / f'{name}.metallib')], check=True)
                with GameSlot(owner='tests', purpose=f'TensorMsl HMMA identity ({name})', expect_seconds=60) as slot:
                    p = slot.popen([str(probe), str(work / f'{name}.metallib')], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                    try:
                        out, err = p.communicate(timeout=40)
                    finally:
                        if p.poll() is None:
                            p.kill()
                            p.wait(timeout=5)
                if p.returncode == 77:
                    self.skipTest('needs Metal 4')
                self.assertEqual(p.returncode, want[0], f'{name}: {out}{err}')
                if want[1]:
                    self.assertIn('4194304 halves,' + want[1], out)   # random halves, then arbitrary bit patterns


def recipe(folder, name='totk_xlate.patches'):
    return [l.strip() for l in (ROOT / folder / name).read_text().splitlines() if l.strip() and not l.startswith('#')]


class WriteLog(unittest.TestCase):
    def test_the_log_is_skipped_unless_the_host_asks(self):
        code = [l[1:].strip() for l in (SOURCE / 'patches' / LOG_FIX).read_text().splitlines()
                if l[:1] in ' +' and not l.startswith('+++') and l[1:].strip() and not l[1:].strip().startswith('//')]   # the patched lines
        word = next(i for i, l in enumerate(code) if 'logBinding, Const(0), Const((1 << GmemLogLog2) + 1)' in l)
        self.assertIn('BranchIfTrue(lblLogged, context.ICompareEqual(logEnabled, Const(0)))', code[word + 1])
        self.assertLess(word, next(i for i, l in enumerate(code) if 'for (int probe = 0;' in l))
        # the word the patch reads is the one the host writes: 0 unless OOT_RAW_WRITE_LOG=1 or a capture
        host = (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
        self.assertIn('#define GML_CONTROL_WORD ((1u << 10) + 1u)', host)
        self.assertIn('((uint32_t *)cpu)[GML_CONTROL_WORD] = (uint32_t)raw_write_log_on();', host)
        self.assertRegex(host, r'const char \*e=getenv\("OOT_RAW_WRITE_LOG"\);v=e\?atoi\(e\)!=0:0;')

    def test_only_the_switch_2_games_own_translators(self):
        for folder in OWN:
            self.assertIn(LOG_FIX, recipe(folder + '/prebuilt/macos-arm64'), folder)
        self.assertIn(LOG_FIX, recipe('games/totk2/prebuilt/ios-arm64', 'libtotk_xlate.patches'))
        self.assertIn(LOG_FIX, recipe('games/botw2/prebuilt/ios-arm64', 'libtotk_xlate.patches'))
        self.assertNotIn(LOG_FIX, recipe('games/totk/prebuilt/macos-arm64'))
        self.assertNotIn(LOG_FIX, recipe('games/totk/prebuilt/ios-arm64', 'libtotk_xlate.patches'))

    def test_the_prebuilt_translators_carry_the_matrix_body(self):
        marker = 'simdgroup_float8x8 d0, d1;'.encode('utf-16-le')
        for folder in OWN:
            self.assertIn(marker, (ROOT / folder / 'prebuilt/macos-arm64/totk_xlate').read_bytes(), folder)
        self.assertIn(marker, (ROOT / 'games/totk2/prebuilt/ios-arm64/libtotk_xlate.a').read_bytes(), 'games/totk2 ios')
        self.assertIn(marker, (ROOT / 'games/botw2/prebuilt/ios-arm64/libtotk_xlate.a').read_bytes(), 'games/botw2 ios')
        self.assertNotIn(marker, (ROOT / 'games/totk/prebuilt/macos-arm64/totk_xlate').read_bytes(), 'the shared translator stays as it was')
        self.assertNotIn(marker, (ROOT / 'games/totk/prebuilt/ios-arm64/libtotk_xlate.a').read_bytes(), 'the shared iOS translator stays as it was')


if __name__ == '__main__':
    unittest.main()
