#!/usr/bin/env python3
"""The 模型选择 page's character list (Ocarina of Time, 2026-12-04, user: "放在 设置里 新tab 叫 模型选择 点击选中 实时换").

OoT Character Select (snaildev99, MIT) adds its own picker to the − menu. A slot of the picker and the number it stores
in the GameData Int CharacterMenu_SelectedCharacter are two things (its build.py Picker.number: number 1, Retro Link,
is not offered and its model is not shipped; Dark Link 100 and Skull Kid 101 close the first sheet), so the list holds
both, slot by slot:
  names    LayoutMsg/CharacterMenu_00.msbt in Mals/USen.Product.110.sarc.zs, label T_Slot_<slot>
  numbers  Sequence/CharacterMenu.module.ainb: its SeqOneShotSetNonStructGameDataInt nodes whose GameDataFullName is
           CharacterMenu_SelectedCharacter, one per slot, in slot order; their Int input Value is what the picker's A
           stores (read 2026-12-04: 115 nodes, 115 different values, 0 and 2..115 with 100 and 101 after 16; every
           slot's number gives the model Model/Player_Child_C<number-2> by the mod's own model hook, and that model's
           source in the mod's recipes.json is the slot's character: Saria = 2 = C000 = Npc_Kokiri_WC_Saria)
Storing the slot instead asked for number 1's model, which no file has: the swap waited for it under a black screen.
When the Launcher's Mods page applies the mods, this writes model-names.json in the mods folder, beside manifest.tsv
(the game loads only the manifest's files, so the list is just a file the settings page reads:
games/oot/runtime/settings_game.h settings_oot_model_names). Nothing is shipped: all of it comes from the mod the player
added, decompressed with the game's own zstd dictionaries (Pack/ZsDic.pack.zs, read from the app's RomFS image) and
Python's own compression.zstd (3.14). No message file, a graph this reader does not know, or numbers that do not match
the names one for one: no list (any old one is removed), so the page never stores a number it was not sure of.

usage: model_names.py <mods folder> <Ocarina of Time.app>
"""
import json
import struct
import sys
from pathlib import Path

LIST = 'model-names.json'
MESSAGES = ('Mals/USen.Product.110.sarc.zs', 'Mals/EUen.Product.110.sarc.zs')
MENU = 'LayoutMsg/CharacterMenu_00.msbt'
PICKER = 'Sequence/CharacterMenu.module.ainb'
FLAG = 'CharacterMenu_SelectedCharacter'
ZSTD_MAGIC = b'\x28\xb5\x2f\xfd'


def read_index(path):
    """RomFS path -> (offset, size) from the app's runtime-index.bin (scripts/prepare_romfs_backend.py writes it)."""
    data = Path(path).read_bytes()
    magic, count, strings = struct.unpack_from('<8sQQ', data, 0)
    if magic != b'TOTKRFS1':
        raise ValueError(f'{path}: not a RomFS index')
    files = {}
    for i in range(count):
        offset, size, name, length = struct.unpack_from('<QQII', data, 24 + i * 24)
        files[data[strings + name:strings + name + length - 1].decode()] = (offset, size)
    return files


def sarc_files(data):
    """A SARC archive's members by name."""
    if data[:4] != b'SARC':
        raise ValueError('not a SARC archive')
    e = '<' if data[6:8] == b'\xff\xfe' else '>'
    data_off = struct.unpack_from(e + 'I', data, 0x0C)[0]
    count = struct.unpack_from(e + 'H', data, 0x1A)[0]
    names_at = 0x14 + 12 + count * 16
    out = {}
    for i in range(count):
        _, attr, start, end = struct.unpack_from(e + 'IIII', data, 0x20 + i * 16)
        at = names_at + 8 + (attr & 0xFFFF) * 4
        out[data[at:data.index(b'\0', at)].decode()] = data[data_off + start:data_off + end]
    return out


def frame_dict_id(raw):
    """The dictionary id a zstd frame names (0 = none), or None when it is not a zstd frame."""
    if raw[:4] != ZSTD_MAGIC:
        return None
    fhd = raw[4]
    at = 5 + (0 if fhd & 0x20 else 1)
    size = (0, 1, 2, 4)[fhd & 3]
    return int.from_bytes(raw[at:at + size], 'little') if size else 0


class GameZstd:
    """Decompression with the game's own dictionaries, as the game reads its .zs files."""

    def __init__(self, app):
        from compression import zstd
        self.zstd = zstd
        romfs = Path(app) / 'Contents/Resources/totk/extracted/oot/romfs'
        offset, size = read_index(romfs / 'runtime-index.bin')['Pack/ZsDic.pack.zs']
        with (romfs / 'romfs.bin').open('rb') as image:
            image.seek(offset)
            packed = image.read(size)
        self.dicts = {}
        for blob in sarc_files(zstd.decompress(packed)).values():
            d = zstd.ZstdDict(blob)
            self.dicts[d.dict_id] = d

    def read(self, raw):
        did = frame_dict_id(raw)
        if did is None:
            return raw
        return self.zstd.decompress(raw, zstd_dict=self.dicts[did]) if did else self.zstd.decompress(raw)


def msbt_strings(data):
    """label -> text of an MSBT message file (LBL1 and TXT2; UTF-8 or UTF-16 by its header)."""
    if data[:8] != b'MsgStdBn':
        raise ValueError('not an MSBT file')
    e = '<' if data[8:10] == b'\xff\xfe' else '>'
    utf16 = data[0xC] != 0
    sections, at = {}, 0x20
    for _ in range(struct.unpack_from(e + 'H', data, 0xE)[0]):
        magic, size = data[at:at + 4], struct.unpack_from(e + 'I', data, at + 4)[0]
        sections[magic] = data[at + 16:at + 16 + size]
        at = (at + 16 + size + 15) & ~15
    labels, lbl = {}, sections[b'LBL1']
    for group in range(struct.unpack_from(e + 'I', lbl, 0)[0]):
        count, offset = struct.unpack_from(e + 'II', lbl, 4 + 8 * group)
        for _ in range(count):
            length = lbl[offset]
            name = lbl[offset + 1:offset + 1 + length].decode()
            labels[struct.unpack_from(e + 'I', lbl, offset + 1 + length)[0]] = name
            offset += 1 + length + 4
    txt = sections[b'TXT2']
    count = struct.unpack_from(e + 'I', txt, 0)[0]
    offsets = [struct.unpack_from(e + 'I', txt, 4 + 4 * i)[0] for i in range(count)] + [len(txt)]
    out = {}
    for index, name in labels.items():
        raw = txt[offsets[index]:offsets[index + 1]]
        if utf16:
            text = raw[:len(raw) & ~1].decode('utf-16-le' if e == '<' else 'utf-16-be', 'replace')
        else:
            text = raw.decode('utf-8', 'replace')
        out[name] = text.split('\0')[0]
    return out


def picker_numbers(data):
    """The number each slot of the picker stores, slot by slot, from its AINB graph (version 0x408 as the mod ships
    it; anything else raises). Layout, checked on the mod's file: header u32s from 0x0c (commands, nodes, ...; the
    string pool at 0x24, the input / output parameter table at 0x34), commands 0x18 bytes each from 0x74, then nodes
    0x3c bytes each (name +0x08, body +0x14). A body's twelve (first, count) pairs from +0x30 index the twelve arrays of
    the parameter table, whose entries are 16 bytes: name, source, flags, default (the Int Value; a string's offset)."""
    u32 = lambda o: struct.unpack_from('<I', data, o)[0]                       # noqa: E731
    if data[:4] != b'AIB ' or u32(4) != 0x408:
        raise ValueError(f'{PICKER}: not the AINB 0x408 graph this reads')
    commands, nodes, pool, params = u32(0x0c), u32(0x10), u32(0x24), u32(0x34)

    def text(off):
        end = data.index(b'\0', pool + off)
        return data[pool + off:end].decode('utf-8', 'replace')

    arrays = [u32(params + 4 * k) for k in range(12)]
    numbers = []
    for i in range(nodes):
        node = 0x74 + commands * 0x18 + i * 0x3c
        if text(u32(node + 8)) != 'SeqOneShotSetNonStructGameDataInt':
            continue
        body, flag, value = u32(node + 0x14), [], []
        for k in range(12):
            first, count = struct.unpack_from('<II', data, body + 0x30 + 8 * k)
            for j in range(first, first + count):
                entry = arrays[k] + 16 * j
                name = text(u32(entry))
                if name == 'GameDataFullName':
                    flag.append(text(u32(entry + 12)))
                elif name == 'Value' and k == 0:
                    value.append(struct.unpack_from('<i', data, entry + 12)[0])
        if flag == [FLAG]:
            if len(value) != 1:
                raise ValueError(f'{PICKER}: a store of {FLAG} without one Int Value')
            numbers.append(value[0])
    return numbers


def names(folder, app):
    """[name of slot 0, 1, ...] from the mods folder's message file, or [] when it has none."""
    folder = Path(folder)
    source = next((folder / m for m in MESSAGES if (folder / m).is_file()), None)
    if source is None:
        return []
    members = sarc_files(GameZstd(app).read(source.read_bytes()))
    if MENU not in members:
        return []
    slots = {}
    for label, text in msbt_strings(members[MENU]).items():
        if label.startswith('T_Slot_') and label[7:].isdigit() and text:
            slots[int(label[7:])] = ' '.join(text.split())       # a name set on two lines in the picker's cell
    return [slots.get(i, f'#{i}') for i in range(max(slots) + 1)] if slots else []


def characters(folder, app):
    """(names, numbers) slot by slot, or ([], []) when the mod is not there or they do not match one for one."""
    found = names(folder, app)
    graph = Path(folder) / PICKER
    if not found or not graph.is_file():
        return [], []
    numbers = picker_numbers(graph.read_bytes())
    if len(numbers) != len(found) or len(set(numbers)) != len(numbers) or numbers[:1] != [0]:
        raise ValueError(f'{PICKER}: {len(numbers)} stored numbers for {len(found)} names')
    return found, numbers


def write(folder, app):
    """Write (or remove) <folder>/model-names.json; the number of characters. Raises (after removing an old list)
    when the mod is there but its names and numbers cannot be read as above."""
    path = Path(folder) / LIST
    path.unlink(missing_ok=True)
    found, numbers = characters(folder, app)
    if not found:
        return 0
    path.write_text(json.dumps({'source': f'OoT Character Select ({MENU}, {PICKER})', 'names': found, 'numbers': numbers},
                               ensure_ascii=False, indent=1) + '\n')
    return len(found)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip().splitlines()[-1])
    print(f'{write(sys.argv[1], sys.argv[2])} character names')
