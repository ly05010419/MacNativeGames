"""模型选择 (Ocarina of Time, 2026-12-04): games/oot/runtime/oot_model_select.h finds OoT Character Select's GameData
flags the way the game does (murmur3 of the name, the manager's Int / Bool maps) and picks a character as the mod's own
picker does, then opens and closes the − menu, where the mod swaps the field Link. Compiled on its own against a fake
GameData manager laid out as the mod's notes give it; the hashes are those of the mod's own tools/gamedata.py
(murmur3_32, seed 0; "a" is the standard 0x3c2569b2)."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/oot/runtime'

PROBE = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
typedef struct Module Module;
uint8_t *runtime_module_base(const char *name);
static unsigned presses[16]; static volatile int npress;
void runtime_input_key_synthetic(unsigned code, int down) { if (npress < 16) presses[npress++] = code * 2 + (unsigned)down; }
int oot_model_swap_request(int child) { (void)child; return -1; }   /* no frame-step hooks here: the menu path */
#define RUNTIME_H_STUB
#include "oot_model_select.h"
static uint8_t *manager_holder;
uint8_t *runtime_module_base(const char *name) { (void)name; return manager_holder - OOT_GAMEDATA_VAR; }
int main(int argc, char **argv) {
    (void)argc; (void)argv;
    printf("%08x %08x %08x %08x\n", oot_murmur3("CharacterMenu_SelectedCharacter"), oot_murmur3("CharacterMenu_FieldSwapPending"),
           oot_murmur3("a"), oot_murmur3("abcd"));
    static uint8_t mgr[0x200]; static uint64_t int_map[8], bool_map[8]; static uint8_t int_recs[3 * 0x28], bool_recs[2 * 0x18];
    uint8_t *mp = mgr; manager_holder = malloc(8); memcpy(manager_holder, &mp, 8);
    printf("%d\n", oot_model_current());                         /* no maps yet: the mod is not merged */
    uint64_t p = (uint64_t)(uintptr_t)int_map; memcpy(mgr + 0xe0, &p, 8); uint32_t cap = 8; memcpy(mgr + 0xec, &cap, 4);
    p = (uint64_t)(uintptr_t)int_recs; memcpy(mgr + 0xd8, &p, 8); uint32_t cnt = 3; memcpy(mgr + 0xd0, &cnt, 4);
    p = (uint64_t)(uintptr_t)bool_map; memcpy(mgr + 0x20, &p, 8); memcpy(mgr + 0x2c, &cap, 4);
    p = (uint64_t)(uintptr_t)bool_recs; memcpy(mgr + 0x18, &p, 8); cnt = 2; memcpy(mgr + 0x10, &cnt, 4);
    printf("%d\n", oot_model_current());                         /* maps, but not the mod's flag */
    uint32_t h = oot_murmur3("CharacterMenu_SelectedCharacter"); int_map[(h % 8 + 1) % 8] = 0x1234;   /* another flag first */
    int_map[h % 8] = 0x99999999u;                                 /* a collision: the probe goes on */
    int_map[(h % 8 + 2) % 8] = (uint64_t)h | (2ull << 32);        /* record 2 */
    int32_t seven = 7; memcpy(int_recs + 2 * 0x28 + 0x1c, &seven, 4);
    uint32_t hb = oot_murmur3("CharacterMenu_FieldSwapPending"); bool_map[hb % 8] = (uint64_t)hb | (1ull << 32);
    printf("%d\n", oot_model_current());
    printf("%d %d %d\n", oot_model_pick(12), *(int32_t *)(void *)(int_recs + 2 * 0x28 + 0x1c), bool_recs[0x18 + 0x16]);
    for (int i = 0; i < 2000 && npress < 4; i++) usleep(10 * 1000);   /* the menu thread: two presses of −, up to 20 s on a busy Mac */
    usleep(200 * 1000);                                           /* and no more than two */
    for (int i = 0; i < npress; i++) printf("%u%s", presses[i], i + 1 < npress ? " " : "\n");
    printf("%d\n", oot_model_pick(-1));
    return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'Mac C probe')
class ModelSelect(unittest.TestCase):
    def test_flags_and_the_pick(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'runtime.h').write_text('#pragma once\n#include <stdint.h>\nuint8_t *runtime_module_base(const char *name);\n')
            src, exe = Path(d) / 'probe.c', Path(d) / 'probe'
            src.write_text(PROBE)
            (Path(d) / 'oot_model_select.h').write_text((RUNTIME / 'oot_model_select.h').read_text())
            made = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I' + d, str(src), '-o', str(exe)],
                                  capture_output=True, text=True)
            self.assertEqual(made.returncode, 0, made.stderr)
            out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30).stdout.splitlines()
        self.assertEqual(out[0], 'd6b580ea 52456f9b 3c2569b2 43ed676a')   # the mod's tools/gamedata.py murmur3_32
        self.assertEqual(out[1:4], ['-1', '-1', '7'])
        self.assertEqual(out[4], '0 12 1')                                 # the character stored, the swap pending
        self.assertEqual(out[5], '97 96 97 96')                            # key 48 (−) down, up, down, up
        self.assertEqual(out[6], '-1')



def sarc(members):
    """A little-endian SARC with these members (names sorted, as the game's are)."""
    import struct
    names = sorted(members)
    table, blob = b'', b''
    sfnt = b''
    for name in names:
        offset = len(sfnt) // 4
        sfnt += name.encode() + b'\0'
        sfnt += b'\0' * (-len(sfnt) % 4)
        start = len(blob)
        blob += members[name]
        table += struct.pack('<IIII', 0, 0x01000000 | offset, start, len(blob))
        blob += b'\0' * (-len(blob) % 8)
    header_len = 0x14 + 12 + len(table) + 8 + len(sfnt)
    data_off = (header_len + 7) & ~7
    out = b'SARC' + struct.pack('<HHIIHH', 0x14, 0xFEFF, data_off + len(blob), data_off, 0x100, 0)
    out += b'SFAT' + struct.pack('<HHI', 12, len(names), 0x65) + table + b'SFNT' + struct.pack('<HH', 8, 0) + sfnt
    return out + b'\0' * (data_off - len(out)) + blob


def msbt(labels):
    """A UTF-8 MSBT holding label -> text."""
    import struct
    names = list(labels)
    lbl = struct.pack('<I', 1) + struct.pack('<II', len(names), 12)
    for i, name in enumerate(names):
        lbl += bytes([len(name)]) + name.encode() + struct.pack('<I', i)
    texts = [labels[n].encode() + b'\0' for n in names]
    txt = struct.pack('<I', len(names))
    at = 4 + 4 * len(names)
    for raw in texts:
        txt += struct.pack('<I', at)
        at += len(raw)
    txt += b''.join(texts)
    def section(magic, body):
        out = magic + struct.pack('<I', len(body)) + b'\0' * 8 + body
        return out + b'\xab' * (-len(out) % 16)
    body = section(b'LBL1', lbl) + section(b'TXT2', txt)
    return b'MsgStdBn' + b'\xff\xfe' + b'\0\0' + bytes([0, 3]) + struct.pack('<H', 2) + b'\0\0' + struct.pack('<I', 0x20 + len(body)) + b'\0' * 10 + body


def ainb(stores):
    """An AINB 0x408 graph holding SeqOneShotSetNonStructGameDataInt nodes: (flag, value) each, in this order."""
    import struct
    pool = b''
    def text(s):
        nonlocal pool
        at = pool.find(b'\0' + s.encode() + b'\0')
        if at >= 0:
            return at + 1
        if not pool:
            pool = b'\0'
        at = len(pool)
        pool += s.encode() + b'\0'
        return at
    ints, strings = [], []                       # parameter entries: name, source, flags, default
    for flag, value in stores:
        ints += [(text('GameDataIndex'), 0xffff, 0x01800000, 0xffffffff), (text('Value'), 0xffff, 0x00800000, value & 0xffffffff)]
        strings.append((text('GameDataFullName'), 0xffff, 0x00800000, text(flag)))
    name = text('SeqOneShotSetNonStructGameDataInt')
    nodes_at = 0x74
    bodies_at = nodes_at + 0x3c * len(stores)
    params_at = bodies_at + 0xa4 * len(stores)
    arrays_at = params_at + 48
    int_at, str_at = arrays_at, arrays_at + 16 * len(ints)
    pool_at = str_at + 16 * len(strings)
    out = bytearray(pool_at + len(pool))
    out[0:8] = b'AIB ' + struct.pack('<I', 0x408)
    struct.pack_into('<II', out, 0x0c, 0, len(stores))
    struct.pack_into('<I', out, 0x24, pool_at)
    struct.pack_into('<I', out, 0x34, params_at)
    for i in range(len(stores)):
        node, body = nodes_at + 0x3c * i, bodies_at + 0xa4 * i
        struct.pack_into('<I', out, node + 8, name)
        struct.pack_into('<I', out, node + 0x14, body)
        struct.pack_into('<II', out, body + 0x30, 2 * i, 2)              # array 0: the Int inputs
        struct.pack_into('<II', out, body + 0x30 + 8 * 6, i, 1)          # array 6: the flag's name
    for k in range(12):
        struct.pack_into('<I', out, params_at + 4 * k, int_at if k < 6 else str_at)
    for j, e in enumerate(ints):
        struct.pack_into('<IIII', out, int_at + 16 * j, *e)
    for j, e in enumerate(strings):
        struct.pack_into('<IIII', out, str_at + 16 * j, *e)
    out[pool_at:] = pool
    return bytes(out)


class ModelNames(unittest.TestCase):
    """games/oot/scripts/model_names.py: the Mods page's Apply writes OoT Character Select's names (T_Slot_<n> of its
    CharacterMenu_00.msbt) to model-names.json for the 模型选择 page; without the mod, no list."""

    def test_names_by_number(self):
        import importlib.util, json, struct
        try:
            from compression import zstd
        except ImportError:
            self.skipTest('Python 3.14 compression.zstd')
        spec = importlib.util.spec_from_file_location('oot_model_names_test', ROOT / 'games/oot/scripts/model_names.py')
        model_names = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(model_names)
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            romfs = d / 'app/Contents/Resources/totk/extracted/oot/romfs'
            romfs.mkdir(parents=True)
            pack = zstd.compress(sarc({}))                                    # the game's dictionaries: none needed here
            (romfs / 'romfs.bin').write_bytes(pack)
            name = b'Pack/ZsDic.pack.zs\0'
            (romfs / 'runtime-index.bin').write_bytes(struct.pack('<8sQQ', b'TOTKRFS1', 1, 48) +
                                                      struct.pack('<QQII', 0, len(pack), 0, len(name)) + name)
            mods = d / 'mods'
            (mods / 'Mals').mkdir(parents=True)
            menu = msbt({'T_Slot_002': 'Saria', 'T_Title_00': 'Character Select', 'T_Slot_000': 'Link', 'T_Slot_001': 'Dark\nLink'})
            (mods / 'Mals/USen.Product.110.sarc.zs').write_bytes(zstd.compress(sarc({'LayoutMsg/CharacterMenu_00.msbt': menu})))
            (mods / 'Sequence').mkdir()
            graph = mods / 'Sequence/CharacterMenu.module.ainb'
            flag = 'CharacterMenu_SelectedCharacter'
            # a slot is not its stored number (the mod's picker: 1 hidden, Dark Link 100 on the first sheet)
            graph.write_bytes(ainb([(flag, 0), ('CharacterMenu_CustomHair', 7), (flag, 100), (flag, 2)]))
            self.assertEqual(model_names.write(mods, d / 'app'), 3)
            listed = json.loads((mods / 'model-names.json').read_text())
            self.assertEqual((listed['names'], listed['numbers']), (['Link', 'Dark Link', 'Saria'], [0, 100, 2]))
            graph.write_bytes(ainb([(flag, 0), (flag, 2)]))                   # numbers and names do not match
            with self.assertRaises(ValueError):
                model_names.write(mods, d / 'app')
            self.assertFalse((mods / 'model-names.json').exists())           # never a list it was not sure of
            (mods / 'Mals/USen.Product.110.sarc.zs').unlink()
            self.assertEqual(model_names.write(mods, d / 'app'), 0)            # another mod: the old list goes
            self.assertFalse((mods / 'model-names.json').exists())

    def test_the_page_reads_the_list_and_picks(self):
        game = (RUNTIME / 'settings_game.h').read_text()
        self.assertIn('#define SETTINGS_HAS_MODELS 1', game)
        self.assertIn('@"model-names.json"', game)
        self.assertIn('settings_row(settings_text("角色","Character"),names,numbers,', game)   # the slot's number is stored
        self.assertIn('if(oot_model_pick(v)==0)settings_show(0);', game)    # the panel closes: the game gets the − menu
        self.assertIn('rows[i].page=SETTINGS_PAGE_MODELS', game)
        folder = (ROOT / 'games/oot/scripts/mod_folder.py').read_text()
        self.assertIn("model_names.write(staged, app)", folder)               # Apply writes the list beside the manifest


if __name__ == '__main__':
    unittest.main()
