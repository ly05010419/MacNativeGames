"""#2573: an Ampere LDSM reads shared memory rows that the other lanes of its warp stored (STS), and an NVIDIA warp does
those accesses in order. Metal orders them only at a barrier, and on an M1 or M2 the movie upscaler of Tears of the
Kingdom (Switch 2 Edition) drew the pre-rendered cutscenes as rows of broken pixels. Patch 0024 puts a barrier before the
reads where a store can reach them and after the reads where a store can follow, loop back edges included.

Checked here: the order of stores (W), loads (R), thread group barriers (B) and SIMD-group barriers (S) in the Metal text
each translator makes of small compute shaders, ( and ) around a loop or a branch."""
import json
import platform
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from test_translator_recipes import built_here, inst, mov, recipe  # noqa: E402

FIX = '0024-ampere-shared-matrix-load-waits-for-the-warps-stores.patch'
PT = 7 << 23                                                # predicate input: true
EXIT = inst(0x94d, c=PT)
BAR = inst(0xb1d)
STS = inst(0x988, ra=1, b=0, c=4 << 9)                      # [R1] = R0, 32 bits
LDSM = inst(0x83b, 2, 1)                                    # R2 = this lane's part of the 8 x 8 halves at the rows' addresses R1
SAVE = inst(0x988, ra=1, b=2, c=4 << 9)                     # [R1] = R2
TWO = LDSM + inst(0x83b, 3, 1, b=512 << 8) + SAVE + inst(0x988, ra=1, b=3 | 512 << 8, c=4 << 9)   # R2, R3 = two matrices; stores of both
START = inst(0x919, 0, c=33 << 8) + inst(0x824, 1, 0, b=16, c=255 | 7 << 17) + mov(5, 0) + mov(6, 1)   # R0 = thread x, R1 = 16 R0


def branch(code, back=False):
    """@P0 BRA over code, or back to its start"""
    offset = -(len(code) + 16) if back else len(code)
    return inst(0x947, b=offset & 0xffffffff, c=PT | (0x3ffff if back else 0), pred=0)


def jump(over):
    """BRA over code no thread runs"""
    return inst(0x947, b=len(over), c=PT) + over


def loop(body):
    """body, four times"""
    code = body + inst(0x824, 5, 5, b=1, c=6 | 7 << 17) + inst(0x80c, ra=5, b=4, c=1 << 12 | 1 << 9 | 7 << 20 | PT)   # R5 += 1; P0 = R5 < 4
    return code + branch(code, back=True)


def skipped_by_half(body):
    """body, only for the threads from 32 on"""
    return inst(0x80c, ra=0, b=32, c=1 << 12 | 1 << 9 | 7 << 20 | PT) + branch(body) + body


# name: threads of the group, code, the order with 0024 and without
SHADERS = {
    'straight': (32, STS + LDSM + SAVE + LDSM + SAVE, 'WBRBWBRBW', 'WRWRW'),
    'loop-store-last': (32, loop(LDSM + SAVE), '(BRBW)', '(RW)'),
    'loop-store-first': (32, STS + loop(SAVE + LDSM), 'W(WBRB)', 'W(WR)'),   # only the back edge leads from the reads to a store
    'guest-barriers': (64, STS + BAR + LDSM + BAR + SAVE, 'WBRBW', 'WBRBW'),
    'guest-barrier-in-a-loop': (64, STS + loop(STS + BAR + LDSM + SAVE), 'W(WBRBW)', 'W(WBRW)'),
    'jump-over-padding': (64, STS + jump(EXIT) + LDSM + SAVE, 'WBRBW', 'WRW'),   # every thread of both warps still arrives
    'one-warp-of-two': (64, STS + LDSM + skipped_by_half(SAVE + LDSM + SAVE), 'WBRB(WSRSW)', 'WR(WRW)'),
    'no-store-before': (32, TWO, 'RRBWW', 'RRWW'),
}


def order(msl):
    shared = re.search(r'\n    threadgroup spvUnsafeArray<uint, \d+> (\w+);', msl)[1] + '['
    out = ''
    for line in msl[msl.index('\nkernel void main0('):].split('\n{\n', 1)[1].split('\n}', 1)[0].splitlines():
        line = line.strip()
        new = ('B' if line.startswith('threadgroup_barrier(mem_flags::mem_threadgroup)') else 'S' if line.startswith('simdgroup_barrier(mem_flags::mem_threadgroup)')
               else 'W' if line.startswith(shared) else 'R' if shared in line else '(' if line == '{' else ')' if line.startswith('}') else '')
        out += new
    while '()' in out:   # a branch or loop with no access
        out = out.replace('()', '')
    return out


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the translators are macOS arm64 programs')
class LdsmBarriers(unittest.TestCase):
    def translate(self, folder, out):
        service = subprocess.Popen([str(folder / 'totk_xlate'), '--service', '--spirv-cross', '/usr/bin/true', '--out', str(out),
                                    '--chain', 'ldsm-barriers-test'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        try:
            for name, (threads, code, _, _) in SHADERS.items():
                (out / (name + '.code')).write_bytes(START + code + EXIT)
                service.stdin.write(json.dumps(dict(variant=name, stage='cs', arch='sm86', code=str(out / (name + '.code')), c1='',
                                                    local=[threads, 1, 1], depth_minus_w=False)) + '\n')
                service.stdin.flush()
                reply = json.loads(service.stdout.readline())
                self.assertTrue(reply['ok'], (name, reply))
        finally:
            service.stdin.close()
            service.wait(timeout=120)
            service.stdout.close()

    def test_the_order_of_shared_memory_accesses(self):
        fixed = []
        for folder in built_here():
            with tempfile.TemporaryDirectory() as out:
                self.translate(folder, Path(out))
                has = FIX in recipe(folder)
                fixed += [folder] * has
                for name, (_, _, want, plain) in SHADERS.items():
                    with self.subTest(translator=str(folder.relative_to(ROOT)), shader=name):
                        self.assertEqual(order((Path(out) / f'{name}_b.metal').read_text()), want if has else plain)
        self.assertTrue(fixed)


if __name__ == '__main__':
    unittest.main()
