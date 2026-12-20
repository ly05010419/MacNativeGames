"""third_party/d2r's jump-table recognition (patch_nso.ldrsw_table), widened for this game's GLSLC and movie modules.

Hyrule Warriors: Definitive Edition's subsdk0 (GLSLC) and subsdk1 (NintendoSDK_movie 3.5.1) dispatch through `br x18`
in four shapes d2r did not recognize, each measured from the owner's own extraction and written up in CHANGELOG.md:

  far base       the adrp/add that sets the table base is hoisted out of the loop (subsdk0+0x2b7e24: 86 instructions back)
  intervening    an instruction stands between the add that forms the target and the br (subsdk0+0x2b7e48: mov w8, #4)
  copied bound   the bound is proven on the register the index was copied from, before the cmp (subsdk0+0x72c56c)
  masked bound   the index is source & mask, the bound is proven on the same source under the same mask (subsdk0+0x44cafc)

The assertion in patch_nso stays: a dispatch that is not one of the recognized shapes still stops the rewrite. These
tests exercise the recognizer on real instructions -- the cases are assembled with clang and disassembled with capstone,
no game file needed -- and each accepted shape is paired with rejections: a bound on a different mask, a source written
between two equal masks (a false positive the audit found in the first version), a bound on a register that was
overwritten, no bound at all, and a table whose targets leave the function or are not 4-aligned. These rejections
passing does not prove nothing else was loosened; it is the battery of holes that is known about, and it grows when
another is found.

The recognizer is read out of patch_nso.py by source: importing that file runs it as a script.
"""
import ast
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

HERE = Path(__file__).resolve().parents[1]
PATCH_NSO = HERE / 'third_party/d2r/patch_nso.py'
CODE = 0x100000          # where the assembled case is placed in the fake image
IMG_SIZE = 0x400000


def recognizer():
    """ldrsw_table, num and FLAG_SETTERS lifted out of patch_nso.py's source into a namespace of their own."""
    tree = ast.parse(game_text(PATCH_NSO))
    want = {'ldrsw_table', 'num'}
    pieces = [n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name in want]
    flags = [n for n in tree.body if isinstance(n, ast.Assign)
             and any(getattr(t, 'id', None) == 'FLAG_SETTERS' for t in n.targets)]
    if len(pieces) != len(want) or not flags:
        raise unittest.SkipTest('patch_nso.py no longer defines ldrsw_table, num and FLAG_SETTERS at module level')
    ns = {'re': re, 'struct': struct}
    exec(compile(ast.Module(body=flags + pieces, type_ignores=[]), str(PATCH_NSO), 'exec'), ns)
    return ns


def assemble(text):
    """The instruction bytes of an arm64 snippet, assembled by clang (numeric adrp included)."""
    with tempfile.TemporaryDirectory() as d:
        src, obj = Path(d) / 'case.s', Path(d) / 'case.o'
        src.write_text(text)
        made = subprocess.run(['xcrun', 'clang', '-c', '-target', 'arm64-apple-macos', '-o', str(obj), str(src)],
                              capture_output=True, text=True)
        if made.returncode:
            raise unittest.SkipTest(f'clang cannot assemble the case: {made.stderr.strip()[:200]}')
        dump = subprocess.run(['xcrun', 'otool', '-t', str(obj)], capture_output=True, text=True, check=True).stdout
    out = bytearray()
    for line in dump.splitlines():
        words = line.split()
        if len(words) < 2 or not re.fullmatch(r'[0-9a-f]{16}', words[0]):
            continue
        for w in words[1:]:
            if re.fullmatch(r'[0-9a-f]{8}', w):
                out += struct.pack('<I', int(w, 16))
    if not out:
        raise unittest.SkipTest('otool printed no __text bytes')
    return bytes(out)


class JumpTables(unittest.TestCase):
    """Each case is a whole function: the bound, the table base, the entry load, the target add and the br."""

    @classmethod
    def setUpClass(cls):
        try:
            import capstone
        except ImportError as e:
            raise unittest.SkipTest(f'capstone: {e}')
        cls.md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
        cls.md.detail = True     # the recognizer reads .operands, as patch_nso's own scan does
        cls.ns = recognizer()

    def run_case(self, text, targets_off=(0, 4, 8), entries=None, table_shift=0):
        """Assemble text, lay a signed-offset table where its adrp/add point, and return ldrsw_table's answer.

        targets_off are the targets as offsets from CODE; the table holds each one as a signed offset from the table.
        """
        code = assemble(text)
        img = bytearray(IMG_SIZE)
        img[CODE:CODE + len(code)] = code
        insl = list(self.md.disasm(code, CODE))
        adrp = next(i for i in insl if i.mnemonic == 'adrp')
        add = next(i for i in insl if i.mnemonic == 'add' and i.op_str.startswith(f'{adrp.op_str.split(",")[0]}, ')
                   and '#' in i.op_str)
        table = adrp.operands[1].imm + int(add.op_str.split('#')[1], 0) + table_shift
        self.assertLess(table + 4 * 64, IMG_SIZE, 'the table must fall inside the fake image')
        rows = entries if entries is not None else [CODE + off - table for off in targets_off]
        struct.pack_into('<' + 'i' * len(rows), img, table, *rows)
        self.ns['IMG'] = img
        j = next(k for k, i in enumerate(insl) if i.mnemonic == 'br')
        return self.ns['ldrsw_table'](insl, j, CODE, CODE + len(code)), table, insl

    # --- the shapes that must be recognized ------------------------------------------------------------------

    def test_far_base_is_found_outside_the_48_instruction_window(self):
        """subsdk0+0x2b7e24's shape: the base is set long before the dispatch, so the near window never sees it."""
        filler = '\n'.join(['mov w9, #1'] * 60)
        got, table, insl = self.run_case(f"""
            adrp x11, #0x200000
            add x11, x11, #0x40
            {filler}
            sub w18, w18, #0x18
            cmp w18, #2
            b.hi .Lout
            ldrsw x18, [x11, x18, lsl #2]
            add x18, x18, x11
            br x18
        .Lout:
            ret
        """)
        self.assertIsNotNone(got, 'the far base must be found')
        base, width = got
        self.assertEqual(CODE, base)
        self.assertEqual(3, width, 'cmp #2 with b.hi bounds the index at 3 entries')

    def test_an_instruction_may_stand_between_the_add_and_the_br(self):
        """subsdk0+0x2b7e48's shape: mov w8, #4 sits there. It does not write x18, so the target still holds."""
        got, _, _ = self.run_case("""
            adrp x12, #0x200000
            add x12, x12, #0x40
            sub w18, w18, #0x46
            cmp w18, #2
            b.hi .Lout
            ldrsw x18, [x12, x18, lsl #2]
            add x18, x18, x12
            mov w8, #4
            br x18
        .Lout:
            ret
        """)
        self.assertIsNotNone(got, 'an intervening instruction that does not write x18 must be allowed')

    def test_the_bound_may_be_proven_on_the_register_the_index_was_copied_from(self):
        """subsdk0+0x72c56c's shape: mov w1, w17 ; cmp w17, #n ; b.hi ; ldrsw x18, [x16, x1, lsl #2]."""
        got, _, _ = self.run_case("""
            adrp x16, #0x200000
            add x16, x16, #0x40
            mov w1, w17
            cmp w17, #2
            b.hi .Lout
            ldrsw x18, [x16, x1, lsl #2]
            add x18, x18, x16
            br x18
        .Lout:
            ret
        """)
        self.assertIsNotNone(got, 'a bound proven on the copied-from register must be accepted')

    def test_the_bound_may_be_proven_on_the_same_source_under_the_same_mask(self):
        """subsdk0+0x44cafc's shape: and w16, w18, #0x3f ; cmp w16, #n ; b.hi ; and x18, x18, #0x3f ; ldrsw ..."""
        got, _, _ = self.run_case("""
            adrp x15, #0x200000
            add x15, x15, #0x40
            and w16, w18, #0x3f
            cmp w16, #2
            b.hi .Lout
            and x18, x18, #0x3f
            ldrsw x18, [x15, x18, lsl #2]
            add x18, x18, x15
            br x18
        .Lout:
            ret
        """)
        self.assertIsNotNone(got, 'the same source under the same mask proves the bound for the index')

    # --- and the rejections that keep it from accepting any br x18 -------------------------------------------

    def test_a_different_mask_leaves_the_bound_unproven(self):
        """The compared value is source & 0x3f but the index is source & 0xff: nothing bounds the index at n."""
        got, _, _ = self.run_case("""
            adrp x15, #0x200000
            add x15, x15, #0x40
            and w16, w18, #0x3f
            cmp w16, #2
            b.hi .Lout
            and x18, x18, #0xff
            ldrsw x18, [x15, x18, lsl #2]
            add x18, x18, x15
            br x18
        .Lout:
            ret
        """)
        self.assertIsNone(got, 'a bound on another mask must be refused')

    def test_the_masked_source_written_between_the_two_ands_is_refused(self):
        """The audit's own case: mask and register agree, but w18 is set to 63 between them.

        Both `and`s read w18 and mask with 0x3f, so the register-and-mask check is satisfied; the value they read is
        not the same one, and the index that reaches the load can be 63 while the table holds three entries.
        """
        got, _, _ = self.run_case("""
            adrp x15, #0x200000
            add x15, x15, #0x40
            and w16, w18, #0x3f
            mov w18, #63
            cmp w16, #2
            b.hi .Lout
            and x18, x18, #0x3f
            ldrsw x18, [x15, x18, lsl #2]
            add x18, x18, x15
            br x18
        .Lout:
            ret
        """)
        self.assertIsNone(got, 'a source written between the two masks must be refused')

    def test_a_source_written_after_the_bound_is_refused(self):
        """The bound is proven on w17, then w17 is written again before the index is copied from it."""
        got, _, _ = self.run_case("""
            adrp x16, #0x200000
            add x16, x16, #0x40
            cmp w17, #2
            b.hi .Lout
            add w17, w17, #0x20
            mov w1, w17
            ldrsw x18, [x16, x1, lsl #2]
            add x18, x18, x16
            br x18
        .Lout:
            ret
        """)
        self.assertIsNone(got, 'a bound on a register that was written again must be refused')

    def test_no_bound_at_all_is_refused(self):
        got, _, _ = self.run_case("""
            adrp x11, #0x200000
            add x11, x11, #0x40
            ldrsw x18, [x11, x18, lsl #2]
            add x18, x18, x11
            br x18
        """)
        self.assertIsNone(got, 'an unbounded index must be refused')

    def test_x18_written_between_the_add_and_the_br_is_refused(self):
        got, _, _ = self.run_case("""
            adrp x11, #0x200000
            add x11, x11, #0x40
            cmp w18, #2
            b.hi .Lout
            ldrsw x18, [x11, x18, lsl #2]
            add x18, x18, x11
            mov x18, x9
            br x18
        .Lout:
            ret
        """)
        self.assertIsNone(got, 'the br must read the value the add wrote')

    def test_a_target_outside_the_function_is_an_error_not_a_silent_pass(self):
        """The existing guarantee: a table whose targets leave the function asserts rather than being accepted."""
        with self.assertRaises(AssertionError):
            self.run_case("""
                adrp x11, #0x200000
                add x11, x11, #0x40
                cmp w18, #2
                b.hi .Lout
                ldrsw x18, [x11, x18, lsl #2]
                add x18, x18, x11
                br x18
            .Lout:
                ret
            """, entries=[0, 4, 0x20000])    # the third target is far past the end of this function

    def test_an_unaligned_target_is_an_error(self):
        with self.assertRaises(AssertionError):
            self.run_case("""
                adrp x11, #0x200000
                add x11, x11, #0x40
                cmp w18, #2
                b.hi .Lout
                ldrsw x18, [x11, x18, lsl #2]
                add x18, x18, x11
                br x18
            .Lout:
                ret
            """, targets_off=(0, 4, 6))      # 6 is not an instruction boundary


if __name__ == '__main__':
    unittest.main()
