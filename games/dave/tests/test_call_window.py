"""Execute original and rewritten BLR x18 windows in Unicorn, not game code.

This verifies only the call-window transformation, not a whole Dave rewrite.
Run with .venv/bin/python -I tests/test_call_window.py.
"""
import importlib.util
import random
import struct
import sys
import unittest
from pathlib import Path

# unicorn is games/dave/requirements.txt's, not the Launcher's test environment: asked first, imported by the tests
# (tests/test_tests_environment.py)
HAVE_UNICORN = importlib.util.find_spec('unicorn') is not None

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'third_party/d2r'))
from call_window import BLR_X18, BLR_X30, branch, prepare_call

PREFIX = 0x100000
CALL = PREFIX + 4
TARGET = 0x130000
TSD = 0x200000
KEY = 0x210000
STACK = 0x300000
SP = STACK + 0x8000
SLOT = 0x80
FCSEL_S0_S10_S0_VS = 0x1E206D40
STR_W9_SP = 0xB90003E9


def run_window(prefix_word, flags, seed, patch_address=None, mutate=False):
    rng = random.Random(seed)
    u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    for base in (0xF0000, 0x100000, 0x120000, TARGET, TSD, KEY, STACK):
        u.mem_map(base, 0x10000)
    for register in GP:
        u.reg_write(register, rng.getrandbits(64))
    for register in SIMD:
        u.reg_write(register, rng.getrandbits(128))
    u.reg_write(reg.UC_ARM64_REG_SP, SP)
    u.reg_write(reg.UC_ARM64_REG_NZCV, flags << 28)
    u.reg_write(reg.UC_ARM64_REG_TPIDRRO_EL0, TSD)
    u.mem_write(KEY + 2 * 8, struct.pack('<Q', SLOT))
    u.mem_write(TSD + SLOT, struct.pack('<Q', TARGET))
    if patch_address is None:
        u.reg_write(reg.UC_ARM64_REG_X18, TARGET)
        code = struct.pack('<II', prefix_word, BLR_X18)
    else:
        # Physical x18 is deliberately unrelated to the guest's virtual value.
        u.reg_write(reg.UC_ARM64_REG_X18, 0xDEADBEEF)
        block = prepare_call(prefix_word, PREFIX, CALL, patch_address, KEY, 2)
        if mutate:
            block = struct.pack('<I', 0xD503201F) + block[4:]
        u.mem_write(patch_address, block)
        code = struct.pack('<II', branch(PREFIX, patch_address), BLR_X30)
    u.mem_write(PREFIX, code)
    u.emu_start(PREFIX, TARGET, count=32)
    gp = [u.reg_read(register) for register in GP]
    if patch_address is not None:
        gp[18] = struct.unpack('<Q', u.mem_read(TSD + SLOT, 8))[0]
    return {
        'gp': gp,
        'simd': [u.reg_read(register) for register in SIMD],
        'sp': u.reg_read(reg.UC_ARM64_REG_SP),
        'nzcv': u.reg_read(reg.UC_ARM64_REG_NZCV),
        'fpsr': u.reg_read(reg.UC_ARM64_REG_FPSR),
        'fpcr': u.reg_read(reg.UC_ARM64_REG_FPCR),
        'pc': u.reg_read(reg.UC_ARM64_REG_PC),
        # Scratch writes below SP are the established Apple red-zone convention.
        'live_stack': bytes(u.mem_read(SP, 128)),
        'thread_slot': bytes(u.mem_read(TSD + SLOT, 8)),
    }


@unittest.skipUnless(HAVE_UNICORN, 'needs the unicorn package (games/dave/requirements.txt)')
class CallWindowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        global Uc, UC_ARCH_ARM64, UC_MODE_ARM, reg, GP, SIMD
        from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
        from unicorn import arm64_const as reg
        GP = [getattr(reg, f'UC_ARM64_REG_X{i}') for i in range(31)]
        SIMD = [getattr(reg, f'UC_ARM64_REG_Q{i}') for i in range(32)]

    def test_fcsel_all_flags_and_patch_directions(self):
        for patch in (0xF0000, 0x120000):
            for flags in range(16):
                for seed in range(4):
                    with self.subTest(patch=patch, flags=flags, seed=seed):
                        expected = run_window(FCSEL_S0_S10_S0_VS, flags, seed)
                        actual = run_window(FCSEL_S0_S10_S0_VS, flags, seed, patch)
                        self.assertEqual(actual, expected)
                        self.assertEqual(actual['gp'][30], CALL + 4)
                        self.assertEqual(actual['pc'], TARGET)

    def test_original_stack_prefix_still_equivalent(self):
        self.assertEqual(run_window(STR_W9_SP, 0, 42),
                         run_window(STR_W9_SP, 0, 42, 0xF0000))

    def test_skipping_fcsel_is_detected(self):
        expected = run_window(FCSEL_S0_S10_S0_VS, 1, 42)
        mutant = run_window(FCSEL_S0_S10_S0_VS, 1, 42, 0x120000, mutate=True)
        self.assertNotEqual(expected['simd'], mutant['simd'])

    def test_unsafe_prefixes_still_rejected(self):
        # ADRP, branch, BLR, pre-indexed stack write and undecodable word.
        for word in (0x90000000, 0x14000000, BLR_X18, 0xA9BF7BFD, 0xFFFFFFFF):
            with self.subTest(word=hex(word)), self.assertRaises(ValueError):
                prepare_call(word, PREFIX, CALL, 0x120000, KEY, 2)


if __name__ == '__main__':
    unittest.main()
