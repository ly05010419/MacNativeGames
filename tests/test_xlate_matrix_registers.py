"""#2573: the movie upscaler of Tears of the Kingdom (Switch 2 Edition) has up to 544 matrix products in a shader, and the parts of
each went through shared memory: 71 ms of GPU time a frame on an M1 Pro, for movies of 30 frames a second. Patch 0025 and
TensorMsl.cs (InRegisters) keep the parts in registers, in the lane order of Metal's SIMD-group matrices: 23 ms.

Checked here, on small compute programs that the game's own translator translates:
- the GPU leaves the words that Program, which runs the same instructions one by one, expects (tests/xlate_warp_probe.m), and
  does not when the lane order is wrong;
- a plain store and a plain load of shared memory have a barrier between them in a block that every thread runs once or that
  has one already, and in no other;
- a program that asks which lanes run keeps the helper with the parts in shared memory."""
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
from test_translator_recipes import built_here, inst, mov, recipe  # noqa: E402
from test_xlate_ldsm_barriers import BAR, EXIT, PT, SAVE, START, branch, loop, order, skipped_by_half  # noqa: E402

FIX = '0025-ampere-matrix-parts-stay-in-registers.patch'
TRANSLATORS = [ROOT / f'games/{game}/prebuilt/macos-arm64' for game in ('totk2', 'botw2')]   # the two games with this network
RZ = 255
WORD = 4 << 9                                # the size of a memory access: 32 bits
LESS = 1 << 12 | 1 << 9 | 7 << 20 | PT       # ISETP: P0 = Ra < b


class Warp:
    """32 lanes: their registers (a word for each lane), the warp's own shared memory, and the pools of memory that all share"""

    def __init__(self, group, index, pools):
        self.group, self.first, self.pools, self.shared = group, 32 * index, pools, bytearray(4096)
        self.r = {RZ: [0] * 32, RZ + 1: [0] * 32}

    def address(self, ra, n):
        return self.r[ra][n] | self.r[ra + 1][n] << 32

    def place(self, address):
        """Where a global address is; outside every pool a load gives 0 and a store is dropped"""
        return next(((pool, address - start) for start, pool in self.pools.items() if start <= address < start + len(pool)), (bytearray(4), 0))


class Program:
    """Instructions as their code, and as what each does to the lanes of a warp, all of them before the next one starts"""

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
        """Rd, Rd + 1 = Ra * times + the 64 bits of Rc, Rc + 1"""
        def effect(s):
            sums = [s.r[ra][n] * times + s.address(rc, n) for n in range(32)]
            s.r[rd], s.r[rd + 1] = [x & 0xffffffff for x in sums], [x >> 32 for x in sums]
        self.add(inst(0x825, rd, ra, b=times, c=rc | 7 << 17), effect)

    def select(self, rd, ra, below, yes, no):
        """Rd = Ra < below ? yes : no"""
        self.each(inst(0x80c, ra=ra, b=below, c=LESS) + inst(0x207, rd, yes, b=no), rd, lambda s, n: s.r[yes if s.r[ra][n] < below else no][n])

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
        """LDSM.16.X2: Rd, Rd + 1 = this lane's parts of two 8x8 matrices, whose rows are where lanes 0 to 15 say"""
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
        """MOVM.16: the matrix the warp holds in Ra, transposed"""
        def half(s, row, column):
            return s.r[ra][4 * row + (column >> 1)] >> 16 * (column & 1) & 0xffff
        self.each(inst(0x23a, rd, ra), rd, lambda s, n: half(s, 2 * (n & 3), n >> 2) | half(s, 2 * (n & 3) + 1, n >> 2) << 16)

    def multiply(self, rd, ra, rb, rc):
        """HMMA.16816: D (16 x 8) = A (16 x 16) * B (16 x 8) + C. The sums of the whole numbers used here are exact in half precision"""
        def effect(s):
            def halves(r, n):
                return struct.unpack('<2e', s.r[r][n].to_bytes(4, 'little'))
            a = [[x for r in (0, 2) for n in range(4) for x in halves(ra + (row >> 3) + r, 4 * (row & 7) + n)] for row in range(16)]
            b = [[x for r in (0, 1) for n in range(4) for x in halves(rb + r, 4 * column + n)] for column in range(8)]

            def word(r, n):
                sums = [c + sum(x * y for x, y in zip(a[(n >> 2) + 8 * r], b[2 * (n & 3) + j])) for j, c in enumerate(halves(rc + r, n))]
                assert max(map(abs, sums)) <= 2048, 'a sum that a half does not hold'
                return int.from_bytes(struct.pack('<2e', *sums), 'little')
            s.r[rd], s.r[rd + 1] = ([word(r, n) for n in range(32)] for r in (0, 1))
        self.add(inst(0x23c, rd, ra, b=rb, c=rc | 1 << 11), effect)

    def loop(self, times, counter, body):
        """body, `times` times; the counter register holds the number of the round"""
        def effect(s):
            for k in range(times):
                body.run(s)
                s.r[counter] = [k + 1] * 32
        self.mov(counter, 0)
        code = body.code + inst(0x810, counter, counter, b=1, c=RZ | 7 << 17 | 7 << 20 | PT) + inst(0x80c, ra=counter, b=times, c=LESS)
        self.add(code + branch(code, back=True), effect)


THREADS, GROUPS, BLOCKS = 64, 3, 8       # two warps a group; matrices of a warp in shared memory
IN, INPUTS = 0x1ffffe000, 120            # the first pool: 120 words for each thread, across a multiple of 4 GB
END = IN + GROUPS * INPUTS * THREADS * 4
GAP, HEAD, OUTPUTS = 64, 256, 32         # no pool for 64 bytes, then the second one: 256 bytes that nobody writes, 32 words for each thread


def matrices_program():
    p = Program()
    p.ids(0, 1, 2)
    for r, start, outs in ((4, IN, INPUTS), (8, END + GAP + HEAD, OUTPUTS)):   # R4, R5 and R8, R9: this thread's first word
        p.mov(6, start & 0xffffffff), p.mov(7, start >> 32)
        p.wide(r, 2, outs * THREADS * 4, 6), p.wide(r, 0, 4, r)
    p.bits(12, 0, 0xffffffe0), p.mad(13, 12, BLOCKS * 4)
    p.mad(10, 1, 4, 13), p.mad(11, 1, 16, 13)                                  # this lane's word of a matrix in shared memory; its row

    def word(k):
        return 4 * THREADS * k

    # R40 .. R119: 80 B words that the loop reads, more than a Metal thread has registers for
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
        p.select(112 + m, 14, 1, 40 + m, 104 + m)                              # odd and even lanes have it from two places
    # R120 .. R131: A words, from the rows, from memory, and from the words of the lane beside
    p.matrices(120, 11, 0, False), p.matrices(122, 11, 256, False)
    p.mad(15, 14, 0xfffffff8, 10)
    for m in range(4):
        p.load(124 + m, 4, word(72 + m)), p.share(10, 128 * m, 124 + m), p.shared(128 + m, 15, 128 * m + 4)
    for m in range(8):
        p.load(132 + m, 4, word(76 + m))                                       # R132 .. R139: the sums
    p.copy(140, 40), p.copy(141, 41)

    body = Program()
    for k in range(40):
        body.multiply(132 + k % 4 * 2, 120 + k % 3 * 4, 40 + 2 * k, 132 + k % 4 * 2)
    body.wide(16, 3, word(2), 4), body.load(18, 16, word(84)), body.load(19, 16, word(85))
    body.multiply(132, 120, 18, 132)                                           # B from memory, made in the loop
    body.multiply(134, 124, 140, 134)                                          # B of the round before
    body.copy(140, 18), body.copy(141, 19)
    body.share(10, 0, 18), body.share(10, 128, 19), body.barrier()
    body.matrices(142, 11, 0, True), body.barrier()
    body.multiply(136, 128, 142, 136)
    p.loop(3, 3, body)
    p.multiply(144, 124, 44, RZ)
    # 2048 + 8 * (1/8 * 1) + 8 * (-256 * 1) = 1; a sum rounded to a half between the two products loses the 1
    for r, half in zip(range(160, 168), (0x3000, 0x3000, 0xdc00, 0xdc00, 0x3c00, 0x3c00, 0x6800, 0x6800)):
        p.mov(r, half | half << 16)
    p.multiply(168, 160, 164, 166)

    p.mad(146, 1, 13, 14), p.bits(146, 146, 31), p.shuffle(146, 41, 146)
    p.mov(148, END - 4 & 0xffffffff), p.mov(149, END >> 32)
    p.store(148, 4, 0)
    for k, offset in enumerate((0, 4, GAP, 4 + GAP, IN - END, IN - END + 4)):  # the last word of a pool, past its end, before and at the second one's start, ...
        p.load(150 + k, 148, offset)
    for k, r in enumerate((*range(132, 140), 144, 145, *range(112, 120), 146, *range(150, 156), 168, 169)):
        p.store(8, word(k), r)
    p.code += EXIT
    return p


# In a group of two warps, R0 = the thread and R1 = 16 R0
MULTIPLY = inst(0x23c, 8, 8, b=12, c=RZ | 1 << 11)
STORE, LOAD = inst(0x988, ra=1, b=8, c=WORD), inst(0x984, 2, 1, c=WORD)        # [R1] = R8, then R2 = [R1] and SAVE: [R1] = R2
SOME_LEAVE = inst(0x80c, ra=0, b=32, c=LESS) + inst(0x94d, c=PT, pred=0)
VOTE = inst(0x806, 8, c=7 << 17 | PT)                                          # R8 = the lanes that run

# name: code, the order of its stores (W), loads (R) and barriers (B) of shared memory, ( and ) around a loop or a branch
PLAIN = {
    'straight': (STORE + LOAD + SAVE, 'WBRBW'),
    'after-a-branch': (STORE + skipped_by_half(mov(8, 1)) + LOAD + SAVE, 'WBRBW'),
    'in-a-branch': (STORE + skipped_by_half(LOAD + SAVE), 'W(RW)'),
    'after-some-left': (STORE + SOME_LEAVE + LOAD + SAVE, 'WRW'),
    'in-a-loop': (STORE + loop(LOAD + SAVE), 'W(RW)'),
    'in-a-loop-with-a-barrier': (STORE + loop(BAR + LOAD + SAVE), 'W(BRBW)'),
}


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the translators are macOS arm64 programs')
class MatrixRegisters(unittest.TestCase):
    translator = TRANSLATORS[0]

    def translate(self, out, code, threads=THREADS):
        """The Metal text and the bindings that the game's translator makes of a program"""
        (out / 'program.code').write_bytes(code)
        request = dict(variant='program', stage='cs', arch='sm86', code=str(out / 'program.code'), c1='', local=[threads, 1, 1], shared=4096, depth_minus_w=False)
        done = subprocess.run([str(self.translator / 'totk_xlate'), '--service', '--spirv-cross', '/usr/bin/true', '--out', str(out), '--chain', 'matrix-registers-test'],
                              input=json.dumps(request) + '\n', capture_output=True, text=True, timeout=120)
        self.assertTrue(json.loads(done.stdout)['ok'], done.stdout + done.stderr)
        return (out / 'program_b.metal').read_text(), json.loads((out / 'program_b.json').read_text())['bindings']

    def test_only_these_games_translators(self):
        self.assertEqual([folder for folder in built_here() if FIX in recipe(folder)], TRANSLATORS)

    def test_where_plain_accesses_get_a_barrier(self):
        with tempfile.TemporaryDirectory() as work:
            for name, (code, want) in PLAIN.items():
                with self.subTest(shader=name):
                    text, _ = self.translate(Path(work), START + MULTIPLY + code + EXIT)
                    self.assertIn('\nint dmsh_hmma16816_f16_fragments(', text)
                    self.assertEqual(order(text), want)
            text, _ = self.translate(Path(work), START + MULTIPLY + STORE + VOTE + LOAD + SAVE + STORE + EXIT)
            self.assertIn('\nint dmsh_hmma16816_f16(', text)
            self.assertNotIn('dmsh_lane_in', text)

    def test_the_gpu_leaves_the_words_of_the_program(self):
        rng, program = random.Random(2573), matrices_program()
        inputs = b''.join(struct.pack('<2e', rng.randint(-2, 2), rng.randint(-2, 2)) for _ in range((END - IN) // 4))
        outputs = bytes(rng.randrange(256) for _ in range(HEAD + GROUPS * OUTPUTS * THREADS * 4))
        pools = {IN: bytearray(inputs), END + GAP: bytearray(outputs)}
        for warp in range(GROUPS * THREADS // 32):
            program.run(Warp(*divmod(warp, THREADS // 32), pools))
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            text, bindings = self.translate(work, program.code)
            self.assertIn('volatile uint dmsh_hold[80];', text)
            searches = re.findall(r'(if \(!\w+\)\s+\{\s+)?int \w+ = 0 \+ 2048;', text)     # the first step of a search in the table of guest memory
            self.assertTrue(searches and all(searches), 'a search that the entry found last does not save')
            order_of_lanes = '((l & 6u) << 1) | ((l & 8u) >> 2)'
            self.assertIn(order_of_lanes, text)
            subprocess.run(['xcrun', 'clang', '-O1', '-fobjc-arc', str(ROOT / 'tests/xlate_warp_probe.m'), '-framework', 'Foundation', '-framework', 'Metal',
                            '-o', str(work / 'probe')], check=True)
            for name, source in ('right', text), ('wrong', text.replace(order_of_lanes, '(l & 14u)')):
                (work / 'program.metal').write_text(source)
                (work / 'in').write_bytes(inputs), (work / 'out').write_bytes(outputs)
                with GameSlot(owner='tests', purpose=f'matrix parts in registers ({name})', expect_seconds=60) as slot:
                    p = slot.popen([str(work / 'probe'), str(work / 'program.metal'), ''.join('l' if b['rw'] else 't' for b in bindings), str(THREADS), str(GROUPS),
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


class BreathOfTheWildMatrixRegisters(MatrixRegisters):
    translator = TRANSLATORS[1]


if __name__ == '__main__':
    unittest.main()
