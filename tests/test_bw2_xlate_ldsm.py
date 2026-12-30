"""Breath of the Wild NS2 (bw2) port of PR #2622 (#2573): Ampere LDSM shared-memory barriers (patch 0024) and
register-resident HMMA.16816 matrix parts (patch 0025 + TensorMsl.cs InRegisters).

Checked here specifically for games/botw2/prebuilt/macos-arm64/totk_xlate:
- recipe check: bw2 includes 0020, 0021, 0024, 0025 in sorted order while the shared games/totk translator has neither 0024 nor 0025;
- patch 0024: shared-memory barrier order around LDSM reads across straight code, loops, guest barriers, multi-warp branches and no-store-before;
- patch 0025 + TensorMsl.cs: register-resident dmsh_hmma16816_f16_fragments (no simdgroup_barrier inside the helper), plain shared-memory
  access barriers, VOTE fallback, volatile dmsh_hold[80], cached guest pool lookup, and bit-exact GPU execution via tests/xlate_warp_probe.m;
- non-regression of bw2-specific patches 0020 (guard band cull 0x80d) and 0021 (64-bit integer conversions / IMAD carries)."""
import json
import platform
import random
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'games/totk/scripts'), str(ROOT / 'tests')]
from dev.game_slot import GameSlot  # noqa: E402
from test_translator_recipes import (  # noqa: E402
    GUARD_FIX,
    SHARED,
    WIDE_FIX,
    WIDE_RESULT,
    guard_fixture,
    inst,
    mov,
    recipe,
    translate as translate_ps,
    wide_fixture,
)

BW2 = ROOT / 'games/botw2/prebuilt/macos-arm64'
LDSM_FIX = '0024-ampere-shared-matrix-load-waits-for-the-warps-stores.patch'
REG_FIX = '0025-ampere-matrix-parts-stay-in-registers.patch'

PT = 7 << 23                                                # predicate input: true
RZ = 255
WORD = 4 << 9                                               # 32-bit memory access
LESS = 1 << 12 | 1 << 9 | 7 << 20 | PT                      # ISETP: P0 = Ra < b
EXIT = inst(0x94d, c=PT)
BAR = inst(0xb1d)
STS = inst(0x988, ra=1, b=0, c=WORD)                        # [R1] = R0
LDSM = inst(0x83b, 2, 1)                                    # R2 = this lane's part of 8x8 halves at rows R1
SAVE = inst(0x988, ra=1, b=2, c=WORD)                       # [R1] = R2
TWO = LDSM + inst(0x83b, 3, 1, b=512 << 8) + SAVE + inst(0x988, ra=1, b=3 | 512 << 8, c=WORD)
START = inst(0x919, 0, c=33 << 8) + inst(0x824, 1, 0, b=16, c=255 | 7 << 17) + mov(5, 0) + mov(6, 1)


def branch(code, back=False):
    """@P0 BRA over code, or back to its start."""
    offset = -(len(code) + 16) if back else len(code)
    return inst(0x947, b=offset & 0xffffffff, c=PT | (0x3ffff if back else 0), pred=0)


def jump(over):
    """BRA over code no thread runs."""
    return inst(0x947, b=len(over), c=PT) + over


def loop(body):
    """Run body four times."""
    code = body + inst(0x824, 5, 5, b=1, c=6 | 7 << 17) + inst(0x80c, ra=5, b=4, c=LESS)
    return code + branch(code, back=True)


def skipped_by_half(body):
    """Run body only for threads >= 32."""
    return inst(0x80c, ra=0, b=32, c=LESS) + branch(body) + body


LDSM_SHADERS = {
    'straight': (32, STS + LDSM + SAVE + LDSM + SAVE, 'WBRBWBRBW', 'WRWRW'),
    'loop-store-last': (32, loop(LDSM + SAVE), '(BRBW)', '(RW)'),
    'loop-store-first': (32, STS + loop(SAVE + LDSM), 'W(WBRB)', 'W(WR)'),
    'guest-barriers': (64, STS + BAR + LDSM + BAR + SAVE, 'WBRBW', 'WBRBW'),
    'guest-barrier-in-a-loop': (64, STS + loop(STS + BAR + LDSM + SAVE), 'W(WBRBW)', 'W(WBRW)'),
    'jump-over-padding': (64, STS + jump(EXIT) + LDSM + SAVE, 'WBRBW', 'WRW'),
    'one-warp-of-two': (64, STS + LDSM + skipped_by_half(SAVE + LDSM + SAVE), 'WBRB(WSRSW)', 'WR(WRW)'),
    'no-store-before': (32, TWO, 'RRBWW', 'RRWW'),
}

MULTIPLY = inst(0x23c, 8, 8, b=12, c=RZ | 1 << 11)
STORE, LOAD = inst(0x988, ra=1, b=8, c=WORD), inst(0x984, 2, 1, c=WORD)
SOME_LEAVE = inst(0x80c, ra=0, b=32, c=LESS) + inst(0x94d, c=PT, pred=0)
VOTE = inst(0x806, 8, c=7 << 17 | PT)

PLAIN_SHADERS = {
    'straight': (STORE + LOAD + SAVE, 'WBRBW'),
    'after-a-branch': (STORE + skipped_by_half(mov(8, 1)) + LOAD + SAVE, 'WBRBW'),
    'in-a-branch': (STORE + skipped_by_half(LOAD + SAVE), 'W(RW)'),
    'after-some-left': (STORE + SOME_LEAVE + LOAD + SAVE, 'WRW'),
    'in-a-loop': (STORE + loop(LOAD + SAVE), 'W(RW)'),
    'in-a-loop-with-a-barrier': (STORE + loop(BAR + LOAD + SAVE), 'W(BRBW)'),
}


def access_order(msl):
    shared = re.search(r'\n    threadgroup spvUnsafeArray<uint, \d+> (\w+);', msl)[1] + '['
    out = ''
    for line in msl[msl.index('\nkernel void main0('):].split('\n{\n', 1)[1].split('\n}', 1)[0].splitlines():
        line = line.strip()
        out += ('B' if line.startswith('threadgroup_barrier(mem_flags::mem_threadgroup)')
                else 'S' if line.startswith('simdgroup_barrier(mem_flags::mem_threadgroup)')
                else 'W' if line.startswith(shared)
                else 'R' if shared in line
                else '(' if line == '{'
                else ')' if line.startswith('}')
                else '')
    while '()' in out:
        out = out.replace('()', '')
    return out


class Warp:
    """32 lanes: per-lane registers, warp shared memory, and shared global memory pools."""

    def __init__(self, group, index, pools):
        self.group, self.first, self.pools, self.shared = group, 32 * index, pools, bytearray(4096)
        self.r = {RZ: [0] * 32, RZ + 1: [0] * 32}

    def address(self, ra, n):
        return self.r[ra][n] | self.r[ra + 1][n] << 32

    def place(self, address):
        return next(((pool, address - start) for start, pool in self.pools.items()
                     if start <= address < start + len(pool)), (bytearray(4), 0))


class Program:
    """Ampere compute instructions together with a warp-synchronous reference model."""

    def __init__(self):
        self.code, self.effects = b'', []

    def add(self, code, effect):
        self.code += code
        self.effects.append(effect)

    def run(self, s):
        for effect in self.effects:
            effect(s)

    def each(self, code, rd, value):
        def effect(s):
            s.r[rd] = [value(s, n) & 0xffffffff for n in range(32)]
        self.add(code, effect)

    def mov(self, rd, value):
        self.each(mov(rd, value), rd, lambda s, n: value)

    def copy(self, rd, ra):
        self.each(inst(0x202, rd, b=ra, c=0xf00), rd, lambda s, n: s.r[ra][n])

    def ids(self, thread, lane, group):
        self.each(inst(0x919, thread, c=33 << 8), thread, lambda s, n: s.first + n)
        self.each(inst(0x919, lane), lane, lambda s, n: n)
        self.each(inst(0x919, group, c=37 << 8), group, lambda s, n: s.group)

    def mad(self, rd, ra, times, rc=RZ):
        self.each(inst(0x824, rd, ra, b=times, c=rc | 7 << 17), rd, lambda s, n: s.r[ra][n] * times + s.r[rc][n])

    def bits(self, rd, ra, mask):
        self.each(inst(0x812, rd, ra, b=mask, c=RZ | 0xc0 << 8 | 7 << 17 | PT), rd, lambda s, n: s.r[ra][n] & mask)

    def wide(self, rd, ra, times, rc):
        def effect(s):
            sums = [s.r[ra][n] * times + s.address(rc, n) for n in range(32)]
            s.r[rd], s.r[rd + 1] = [x & 0xffffffff for x in sums], [x >> 32 for x in sums]
        self.add(inst(0x825, rd, ra, b=times, c=rc | 7 << 17), effect)

    def select(self, rd, ra, below, yes, no):
        self.each(inst(0x80c, ra=ra, b=below, c=LESS) + inst(0x207, rd, yes, b=no),
                  rd, lambda s, n: s.r[yes if s.r[ra][n] < below else no][n])

    def shuffle(self, rd, ra, lane):
        self.each(inst(0x589, rd, ra, b=lane | 0x1f << 8, c=7 << 17), rd, lambda s, n: s.r[ra][s.r[lane][n]])

    def load(self, rd, ra, offset):
        def value(s, n):
            pool, at = s.place(s.address(ra, n) + offset)
            return int.from_bytes(pool[at:at + 4], 'little')
        self.each(inst(0x381, rd, ra, b=offset << 8 & 0xffffffff, c=1 << 8 | WORD), rd, value)

    def store(self, ra, offset, rb):
        def effect(s):
            for n in range(32):
                pool, at = s.place(s.address(ra, n) + offset)
                pool[at:at + 4] = s.r[rb][n].to_bytes(4, 'little')
        self.add(inst(0x386, ra=ra, b=rb | offset << 8, c=1 << 8 | WORD), effect)

    def share(self, ra, offset, rb):
        def effect(s):
            for n in range(32):
                at = s.r[ra][n] + offset
                s.shared[at:at + 4] = s.r[rb][n].to_bytes(4, 'little')
        self.add(inst(0x988, ra=ra, b=rb | offset << 8, c=WORD), effect)

    def shared(self, rd, ra, offset):
        def value(s, n):
            at = s.r[ra][n] + offset & 0xffffffff
            return int.from_bytes(s.shared[at:at + 4], 'little')
        self.each(inst(0x984, rd, ra, b=offset << 8, c=WORD), rd, value)

    def barrier(self):
        self.add(BAR, lambda s: None)

    def matrices(self, rd, ra, offset, transposed):
        def half(s, row, column):
            at = s.r[ra][row] + offset + 2 * column
            return int.from_bytes(s.shared[at:at + 2], 'little')

        def part(s, n, m):
            line, k = n >> 2, 2 * (n & 3)
            low, high = ((k + m, line), (k + 1 + m, line)) if transposed else ((line + m, k), (line + m, k + 1))
            return half(s, *low) | half(s, *high) << 16

        def effect(s):
            s.r[rd], s.r[rd + 1] = ([part(s, n, m) for n in range(32)] for m in (0, 8))
        self.add(inst(0x83b, rd, ra, b=offset << 8, c=1 << 8 | transposed << 14), effect)

    def transpose(self, rd, ra):
        def half(s, row, column):
            return s.r[ra][4 * row + (column >> 1)] >> 16 * (column & 1) & 0xffff
        self.each(inst(0x23a, rd, ra), rd, lambda s, n: half(s, 2 * (n & 3), n >> 2) | half(s, 2 * (n & 3) + 1, n >> 2) << 16)

    def multiply(self, rd, ra, rb, rc):
        def effect(s):
            def halves(r, n):
                return struct.unpack('<2e', s.r[r][n].to_bytes(4, 'little'))
            a = [[x for r in (0, 2) for n in range(4) for x in halves(ra + (row >> 3) + r, 4 * (row & 7) + n)] for row in range(16)]
            b = [[x for r in (0, 1) for n in range(4) for x in halves(rb + r, 4 * column + n)] for column in range(8)]

            def word(r, n):
                sums = [c + sum(x * y for x, y in zip(a[(n >> 2) + 8 * r], b[2 * (n & 3) + j])) for j, c in enumerate(halves(rc + r, n))]
                assert max(map(abs, sums)) <= 2048
                return int.from_bytes(struct.pack('<2e', *sums), 'little')
            s.r[rd], s.r[rd + 1] = ([word(r, n) for n in range(32)] for r in (0, 1))
        self.add(inst(0x23c, rd, ra, b=rb, c=rc | 1 << 11), effect)

    def loop(self, times, counter, body):
        def effect(s):
            for k in range(times):
                body.run(s)
                s.r[counter] = [k + 1] * 32
        self.mov(counter, 0)
        code = body.code + inst(0x810, counter, counter, b=1, c=RZ | 7 << 17 | 7 << 20 | PT) + inst(0x80c, ra=counter, b=times, c=LESS)
        self.add(code + branch(code, back=True), effect)


THREADS, GROUPS, BLOCKS = 64, 3, 8
IN, INPUTS = 0x1ffffe000, 120
END = IN + GROUPS * INPUTS * THREADS * 4
GAP, HEAD, OUTPUTS = 64, 256, 32


def matrices_program():
    p = Program()
    p.ids(0, 1, 2)
    for r, start, outs in ((4, IN, INPUTS), (8, END + GAP + HEAD, OUTPUTS)):
        p.mov(6, start & 0xffffffff), p.mov(7, start >> 32)
        p.wide(r, 2, outs * THREADS * 4, 6), p.wide(r, 0, 4, r)
    p.bits(12, 0, 0xffffffe0), p.mad(13, 12, BLOCKS * 4)
    p.mad(10, 1, 4, 13), p.mad(11, 1, 16, 13)

    def word(k):
        return 4 * THREADS * k

    for k in range(0, 64, 8):
        for m in range(8):
            p.load(20 + m, 4, word(k + m)), p.share(10, 128 * m, 20 + m)
        for m in range(0, 8, 2):
            p.matrices(40 + k + m, 11, 128 * m, transposed=k < 48)
    for r in range(88, 104):
        p.transpose(r, r)
    p.bits(14, 1, 1)
    for m in range(8):
        p.load(104 + m, 4, word(64 + m))
        p.select(112 + m, 14, 1, 40 + m, 104 + m)
    p.matrices(120, 11, 0, False), p.matrices(122, 11, 256, False)
    p.mad(15, 14, 0xfffffff8, 10)
    for m in range(4):
        p.load(124 + m, 4, word(72 + m)), p.share(10, 128 * m, 124 + m), p.shared(128 + m, 15, 128 * m + 4)
    for m in range(8):
        p.load(132 + m, 4, word(76 + m))
    p.copy(140, 40), p.copy(141, 41)

    body = Program()
    for k in range(40):
        body.multiply(132 + k % 4 * 2, 120 + k % 3 * 4, 40 + 2 * k, 132 + k % 4 * 2)
    body.wide(16, 3, word(2), 4), body.load(18, 16, word(84)), body.load(19, 16, word(85))
    body.multiply(132, 120, 18, 132)
    body.multiply(134, 124, 140, 134)
    body.copy(140, 18), body.copy(141, 19)
    body.share(10, 0, 18), body.share(10, 128, 19), body.barrier()
    body.matrices(142, 11, 0, True), body.barrier()
    body.multiply(136, 128, 142, 136)
    p.loop(3, 3, body)
    p.multiply(144, 124, 44, RZ)
    for r, half in zip(range(160, 168), (0x3000, 0x3000, 0xdc00, 0xdc00, 0x3c00, 0x3c00, 0x6800, 0x6800)):
        p.mov(r, half | half << 16)
    p.multiply(168, 160, 164, 166)

    p.mad(146, 1, 13, 14), p.bits(146, 146, 31), p.shuffle(146, 41, 146)
    p.mov(148, END - 4 & 0xffffffff), p.mov(149, END >> 32)
    p.store(148, 4, 0)
    for k, offset in enumerate((0, 4, GAP, 4 + GAP, IN - END, IN - END + 4)):
        p.load(150 + k, 148, offset)
    for k, r in enumerate((*range(132, 140), 144, 145, *range(112, 120), 146, *range(150, 156), 168, 169)):
        p.store(8, word(k), r)
    p.code += EXIT
    return p


def translate_cs(folder, out, items):
    """Translate compute shaders through folder/totk_xlate --service; items is [(name, threads, shared, code), ...]."""
    service = subprocess.Popen(
        [str(folder / 'totk_xlate'), '--service', '--spirv-cross', '/usr/bin/true', '--out', str(out), '--chain', 'bw2-ldsm-test'],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
    )
    replies = {}
    try:
        for name, threads, shared, code in items:
            (out / f'{name}.code').write_bytes(code)
            req = dict(variant=name, stage='cs', arch='sm86', code=str(out / f'{name}.code'), c1='',
                       local=[threads, 1, 1], depth_minus_w=False)
            if shared:
                req['shared'] = shared
            service.stdin.write(json.dumps(req) + '\n')
            service.stdin.flush()
            replies[name] = json.loads(service.stdout.readline())
    finally:
        service.stdin.close()
        service.wait(timeout=120)
        service.stdout.close()
    return replies


class Bw2Recipe(unittest.TestCase):
    def test_bw2_recipe_includes_0020_0021_0024_0025_in_order(self):
        bw2_patches = recipe(BW2)
        self.assertEqual(bw2_patches, sorted(set(bw2_patches)))
        for patch in (GUARD_FIX, WIDE_FIX, LDSM_FIX, REG_FIX):
            self.assertIn(patch, bw2_patches)
        positions = [bw2_patches.index(p) for p in (GUARD_FIX, WIDE_FIX, LDSM_FIX, REG_FIX)]
        self.assertEqual(positions, sorted(positions))
        shared_patches = recipe(SHARED)
        self.assertNotIn(LDSM_FIX, shared_patches)
        self.assertNotIn(REG_FIX, shared_patches)

    @unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'requires macOS arm64 nm')
    def test_bw2_translator_avoids_macos27_only_symbols(self):
        """A Homebrew dotnet@10 bottle built on macOS 27 links libSystem.Native.a against _pipe2 (macos 27.0+),
        which aborts on macOS 12-26 runners and Macs. Require official Microsoft SDK compatibility."""
        out = subprocess.check_output(['nm', '-u', str(BW2 / 'totk_xlate')], text=True)
        syms = {line.strip() for line in out.splitlines() if line.strip()}
        self.assertNotIn('_pipe2', syms)
        self.assertNotIn('_dup3', syms)


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the translators are macOS arm64 programs')
class Bw2LdsmAndMatrixRegisters(unittest.TestCase):
    def test_0024_ldsm_barriers_on_bw2_and_not_shared(self):
        items = [(name, threads, 0, START + code + EXIT) for name, (threads, code, _, _) in LDSM_SHADERS.items()]
        for folder, want_idx in ((BW2, 2), (SHARED, 3)):
            with tempfile.TemporaryDirectory() as work:
                out = Path(work)
                replies = translate_cs(folder, out, items)
                for name, spec in LDSM_SHADERS.items():
                    with self.subTest(translator=str(folder.relative_to(ROOT)), shader=name):
                        self.assertTrue(replies[name]['ok'], replies[name])
                        self.assertEqual(access_order((out / f'{name}_b.metal').read_text()), spec[want_idx])

    def test_0025_plain_accesses_and_vote_fallback(self):
        items = [(name, THREADS, 4096, START + MULTIPLY + code + EXIT) for name, (code, _) in PLAIN_SHADERS.items()]
        items.append(('vote-fallback', THREADS, 4096, START + MULTIPLY + STORE + VOTE + LOAD + SAVE + STORE + EXIT))
        with tempfile.TemporaryDirectory() as work:
            out = Path(work)
            replies = translate_cs(BW2, out, items)
            for name, (_, want) in PLAIN_SHADERS.items():
                with self.subTest(shader=name):
                    self.assertTrue(replies[name]['ok'], replies[name])
                    msl = (out / f'{name}_b.metal').read_text()
                    self.assertIn('\nint dmsh_hmma16816_f16_fragments(', msl)
                    helper = msl[msl.index('\nint dmsh_hmma16816_f16_fragments('):].split('\n}\n', 1)[0]
                    self.assertNotIn('simdgroup_barrier', helper)
                    self.assertNotIn('threadgroup_barrier', helper)
                    self.assertEqual(access_order(msl), want)
            self.assertTrue(replies['vote-fallback']['ok'], replies['vote-fallback'])
            vote_msl = (out / 'vote-fallback_b.metal').read_text()
            self.assertIn('\nint dmsh_hmma16816_f16(', vote_msl)
            self.assertNotIn('dmsh_lane_in', vote_msl)

    def test_0025_register_hmma_bit_exact_on_gpu(self):
        rng, program = random.Random(2573), matrices_program()
        inputs = b''.join(struct.pack('<2e', rng.randint(-2, 2), rng.randint(-2, 2)) for _ in range((END - IN) // 4))
        outputs = bytes(rng.randrange(256) for _ in range(HEAD + GROUPS * OUTPUTS * THREADS * 4))
        pools = {IN: bytearray(inputs), END + GAP: bytearray(outputs)}
        for warp in range(GROUPS * THREADS // 32):
            program.run(Warp(*divmod(warp, THREADS // 32), pools))
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            replies = translate_cs(BW2, work, [('program', THREADS, 4096, program.code)])
            self.assertTrue(replies['program']['ok'], replies['program'])
            text = (work / 'program_b.metal').read_text()
            bindings = json.loads((work / 'program_b.json').read_text())['bindings']
            self.assertIn('\nint dmsh_hmma16816_f16_fragments(', text)
            helper = text[text.index('\nint dmsh_hmma16816_f16_fragments('):].split('\n}\n', 1)[0]
            self.assertNotIn('simdgroup_barrier', helper)
            self.assertIn('volatile uint dmsh_hold[80];', text)
            searches = re.findall(r'(if \(!\w+\)\s+\{\s+)?int \w+ = 0 \+ 2048;', text)
            self.assertTrue(searches and all(searches), 'guest pool lookup was not guarded by last-pool cache')
            order_of_lanes = '((l & 6u) << 1) | ((l & 8u) >> 2)'
            self.assertIn(order_of_lanes, text)
            subprocess.run(['xcrun', 'clang', '-O1', '-fobjc-arc', str(ROOT / 'tests/xlate_warp_probe.m'),
                            '-framework', 'Foundation', '-framework', 'Metal', '-o', str(work / 'probe')], check=True)
            for name, source in (('right', text), ('wrong', text.replace(order_of_lanes, '(l & 14u)'))):
                (work / 'program.metal').write_text(source)
                (work / 'in').write_bytes(inputs)
                (work / 'out').write_bytes(outputs)
                with GameSlot(owner='tests', purpose=f'bw2 matrix parts in registers ({name})', expect_seconds=60) as slot:
                    p = slot.popen([str(work / 'probe'), str(work / 'program.metal'),
                                    ''.join('l' if b['rw'] else 't' for b in bindings), str(THREADS), str(GROUPS),
                                    f'{IN:#x}={work}/in', f'{END + GAP:#x}={work}/out'], stderr=subprocess.PIPE, text=True)
                    try:
                        _, err = p.communicate(timeout=60)
                    finally:
                        if p.poll() is None:
                            p.kill()
                            p.wait(timeout=5)
                if p.returncode == 77:
                    self.skipTest('needs Metal 4')
                self.assertEqual(p.returncode, 0, err)
                self.assertEqual((work / 'in').read_bytes(), inputs)
                (self.assertEqual if name == 'right' else self.assertNotEqual)((work / 'out').read_bytes(), bytes(pools[END + GAP]))

    def test_0020_and_0021_non_regression(self):
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            replies = translate_ps(BW2 / 'totk_xlate', work, (('guard', guard_fixture()), ('wide', wide_fixture())))
            self.assertTrue(replies['guard']['ok'], replies['guard'])
            self.assertTrue(replies['wide']['ok'], replies['wide'])
            probe = work / 'msl_fragment_probe'
            subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/msl_fragment_probe.m'), '-framework', 'Foundation', '-framework', 'Metal',
                            '-o', str(probe)], check=True)
            for name, want in (('guard', [1.0, 0.0, 0.0, 0.0]), ('wide', [float(v) for v in WIDE_RESULT])):
                with self.subTest(shader=name):
                    res = subprocess.run([str(probe), str(work / f'{name}_b.metal')], capture_output=True, text=True, timeout=120)
                    if res.returncode == 3:
                        self.skipTest('no Metal device')
                    self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                    self.assertEqual([float(v) for v in res.stdout.split()], want)


if __name__ == '__main__':
    unittest.main()
