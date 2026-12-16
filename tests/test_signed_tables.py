"""patch_nso.py's registered signed jump tables (SIGNED_TABLES) on hand-made images, without game files.

A registered dispatch is checked from its adr to its br x18: in Tears of the Kingdom 1.4.3 the adr is at most 16 bytes
before the br, in its Nintendo Switch 2 Edition up to 28 (loads the compiler put between the add and the br), and an adr
outside the bytes checked would let a changed base through. Every entry is also checked against its own bytes here: one
adr x18 to itself at the registered base, the br x18 last."""
import ast
from pathlib import Path
import struct
import unittest

TOOLS = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r'
# patch_nso.py is a command-line program whose top level loads and rewrites an image: compile only the check and its table
tree = ast.parse((TOOLS / 'patch_nso.py').read_text())
body = [n for n in tree.body if (isinstance(n, ast.FunctionDef) and n.name == 'signed_table')
        or (isinstance(n, ast.Assign) and any(getattr(t, 'id', None) == 'SIGNED_TABLES' for t in n.targets))]

ADR_X18 = 0x10000012          # adr x18, #0 (the dispatch's own address)
BR_X18 = 0xd61f0240
NS2_BUILD = '6fc84352f8ff29908d3e708f11be183a'      # Tears of the Kingdom, Nintendo Switch 2 Edition, main
V143_BUILD = '277178b7dba1b6d4949a84778d4abc58'     # Tears of the Kingdom 1.4.3, main


def scope(img, build_id='aa' * 16, tables=None):
    s = {'struct': struct, 'IMG': bytearray(img), 'BUILD_ID': build_id, 'TEXT_END': len(img)}
    exec(compile(ast.Module(body=body, type_ignores=[]), str(TOOLS / 'patch_nso.py'), 'exec'), s)
    if tables is not None:
        s['SIGNED_TABLES'] = tables
    return s


def words(*ws):
    return struct.pack('<' + 'I' * len(ws), *ws)


# adr x18, #0 ; ldrsw x0, [x17, x16, lsl #2] ; add x18, x18, x0 ; ldr x7, [x7, #0x1a0] ; ldr x30, [sp, #0x48] ; br x18
DISPATCH = words(ADR_X18, 0xb8b07a20, 0x8b000252, 0xf940d0e7, 0xf94027fe, BR_X18)
ADR, BR, TABLE = 0x100, 0x114, 0x200
OFFSETS = (24, 32, -8, 40)


def image(dispatch=DISPATCH, offsets=OFFSETS):
    img = bytearray(0x400)
    img[ADR:ADR + len(dispatch)] = dispatch
    img[TABLE:TABLE + 4 * len(offsets)] = struct.pack('<' + 'i' * len(offsets), *offsets)
    return img


def registered(build_id='aa' * 16):
    return {build_id: {BR: (ADR, TABLE, OFFSETS, DISPATCH.hex())}}


class Check(unittest.TestCase):
    def test_a_dispatch_from_its_adr_to_its_br(self):
        s = scope(image(), tables=registered())
        self.assertEqual(s['signed_table'](BR), (ADR - 8, (ADR + 40 - (ADR - 8)) // 4 + 1))

    def test_a_changed_adr_stops_the_rewrite(self):
        # the adr is 20 bytes before the br: outside the 16 bytes the check used to cover
        changed = bytearray(DISPATCH); changed[0:4] = struct.pack('<I', ADR_X18 | 1 << 5)      # adr x18, #4
        s = scope(image(dispatch=bytes(changed)), tables=registered())
        with self.assertRaisesRegex(AssertionError, 'signed-table dispatch 114'):
            s['signed_table'](BR)

    def test_a_changed_entry_stops_the_rewrite(self):
        s = scope(image(offsets=(24, 32, -8, 44)), tables=registered())
        with self.assertRaisesRegex(AssertionError, 'signed-table entries 114'):
            s['signed_table'](BR)

    def test_only_its_build_and_address(self):
        self.assertIsNone(scope(image(), tables=registered('bb' * 16))['signed_table'](BR))
        self.assertIsNone(scope(image(), tables=registered())['signed_table'](BR + 4))


class Registered(unittest.TestCase):
    TABLES = scope(bytes(16))['SIGNED_TABLES']

    def test_every_entry_matches_its_own_bytes(self):
        for build, entries in self.TABLES.items():
            for br, (adrbase, table, offsets, dispatch) in entries.items():
                with self.subTest(build=build, br=hex(br)):
                    code = bytes.fromhex(dispatch)
                    self.assertEqual(len(code) % 4, 0)
                    ws = struct.unpack('<' + 'I' * (len(code) // 4), code)
                    self.assertEqual(ws[-1], BR_X18, 'the bytes end with the br x18 itself')
                    self.assertEqual(ws.count(ADR_X18), 1, 'one adr x18 to its own address')
                    first = br + 4 - len(code)
                    self.assertEqual(adrbase, first + 4 * ws.index(ADR_X18), 'the base is that adr')
                    self.assertTrue(offsets and table % 4 == 0)

    def test_the_switch_2_editions_five_tables(self):
        # games/totk2: the five dispatches 1.4.3 registers, compiled again (patch_nso.py comment above SIGNED_TABLES)
        self.assertEqual(sorted(self.TABLES[NS2_BUILD]), [0x5e93c, 0x60f90, 0x463794, 0x4f6894, 0x644414])
        self.assertEqual(self.TABLES[NS2_BUILD][0x463794][1:3], (0x2e8bd00, (772, 264, 252, 20, 84, 1036)))

    def test_1_4_3_still_checks_the_same_20_bytes(self):
        # its rewrite is pinned (expected-v1.4.3.json): the bytes the check reads for it must not move
        self.assertEqual(len(self.TABLES[V143_BUILD]), 5)
        for br, entry in self.TABLES[V143_BUILD].items():
            self.assertEqual(len(entry[3]), 40, hex(br))


if __name__ == '__main__':
    unittest.main()
