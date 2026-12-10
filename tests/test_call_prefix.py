"""The instruction before a blr x18, which the call window replays in its patch block (games/totk/third_party/d2r:
call_window.py movable_store when rewriting, structck.py call_prefix_safe when checking the rewritten module on its own).

A non-writeback access to the SP / FP stack frame (all of Tears of the Kingdom 1.4.3's eight), or a move between general
registers or of an immediate (its Nintendo Switch 2 Edition, main: mov x25, x1 at 0x5ff094 and mov w23, w17 at
0x10ee038). Neither depends on its own address nor touches x18 (kept in a thread slot), sp or the red-zone spill below
sp, so it does the same in the patch block. Both checks take and refuse the same words. Needs only capstone; the
differential execution of these words is in games/totk/scripts/test_call_window.py (Unicorn, requirements-dev.txt)."""
import ast
from pathlib import Path
import re
import struct
import sys
import unittest

from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
from capstone.arm64 import ARM64_OP_IMM, ARM64_OP_MEM, ARM64_OP_REG

D2R = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r'
sys.path.insert(0, str(D2R))
import call_window  # noqa: E402

# structck.py runs as a script (its checks are top-level code): take call_prefix_safe and what it reads out of its source
tree = ast.parse((D2R / 'structck.py').read_text())
body = [n for n in tree.body if (isinstance(n, ast.FunctionDef) and n.name == 'call_prefix_safe')
        or (isinstance(n, ast.Assign) and any(getattr(t, 'id', None) in ('RX18', 'CALL_PREFIX_GPR') for t in n.targets))]
scope = {'re': re, 'ARM64_OP_IMM': ARM64_OP_IMM, 'ARM64_OP_MEM': ARM64_OP_MEM, 'ARM64_OP_REG': ARM64_OP_REG}
exec(compile(ast.Module(body=body, type_ignores=[]), str(D2R / 'structck.py'), 'exec'), scope)
MD = Cs(CS_ARCH_ARM64, CS_MODE_ARM); MD.detail = True

TAKEN = {
    0xF85E83A0: 'ldur x0, [x29, #-0x18]: 1.4.3',
    0xB81F83AF: 'stur w15, [x29, #-8]: 1.4.3',
    0xA901BFF1: 'stp x17, x15, [sp, #0x18]',
    0xAA0103F9: 'mov x25, x1: the Switch 2 Edition, 0x5ff094',
    0x2A1103F7: 'mov w23, w17: the Switch 2 Edition, 0x10ee038',
    0xAA1E03E1: 'mov x1, x30: read before the window sets x30',
    0xD2800A60: 'mov x0, #0x53',
}
REFUSED = {
    0xD65F03C0: 'ret',
    0x910043FF: 'add sp, sp, #0x10',
    0x58000000: 'ldr x0, <literal>: reads at its own address',
    0x10000020: 'adr x0, #4: its own address',
    0xA9BF7BFD: 'stp x29, x30, [sp, #-0x10]!: writeback',
    0xAA0103F2: 'mov x18, x1',
    0xAA1203E1: 'mov x1, x18',
    0x9100003F: 'mov sp, x1',
    0x910003E1: 'mov x1, sp',
    0x4EA11C20: 'mov v0.16b, v1.16b',
}


def rewriter_takes(word):
    try:
        call_window.movable_store(word, 0x1000)
        return True
    except ValueError:
        return False


def checker_takes(word):
    return bool(scope['call_prefix_safe'](next(MD.disasm(struct.pack('<I', word), 0x1000), None)))


class CallPrefix(unittest.TestCase):
    def test_taken(self):
        for word, what in TAKEN.items():
            with self.subTest(what):
                self.assertTrue(rewriter_takes(word), 'call_window.movable_store')
                self.assertTrue(checker_takes(word), 'structck.call_prefix_safe')

    def test_refused(self):
        for word, what in REFUSED.items():
            with self.subTest(what):
                self.assertFalse(rewriter_takes(word), 'call_window.movable_store')
                self.assertFalse(checker_takes(word), 'structck.call_prefix_safe')

    def test_a_window_with_a_move_replays_it_first(self):
        block = call_window.prepare_call(0xAA0103F9, 0x1000, 0x1004, 0x8000, 0xC000, 0)
        self.assertEqual(struct.unpack_from('<I', block, 0)[0], 0xAA0103F9)
        self.assertEqual(len(block), 36)


if __name__ == '__main__':
    unittest.main()
