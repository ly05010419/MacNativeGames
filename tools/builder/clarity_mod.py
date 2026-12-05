"""The 画面清晰度 mod: Tears of the Kingdom's fog, sky haze and bloom made lighter, from the player's own game files
(user 2026-12-05: "https://github.com/TromptZ/Zelda-Tears-of-the-Kingdom-Clarity-Patcher 添加这个支持 用新tab 在设置里").
The model: no Tk. Our own code (MIT); of that AGPL project only the published idea and numbers are used (its README:
the three presets, the cave multipliers and the rules below), none of its code.

What it changes: the environment palettes, Pack/EnvPalette.pack.zs (131 BYML v7 files in a SARC, zstd with the game's
dictionary) and, with caves on, Pack/CavePalette.pack.zs (19). Each value is a 32-bit float stored inside its BYML
dictionary entry, so every change is made in place: the files keep their size and layout, only those 4-byte values
differ (no resource size table entry changes). Only fields a palette already has are changed, none is added:
  surface (EnvPalette)  FogEnd x end, FogStart x start, YFogColor.A x sky (clamped to [0, 1]),
                        VolumeMaskIntensity x volume, BloomIntensity x bloom
  caves (CavePalette)   FogEnd x end, CalcVolumeMaskIntencity x volume, BloomIntencity x bloom (the game's spelling)
FogEnd stays at least 10 beyond the FogStart in force for that palette (its own, or the one its $parent chain gives, after
scaling); a FogStart of 0 stays 0. A palette whose FogEnd comes from its parent is not given one (counted as 'inherited').
The field names are the ones the 1.4.3 packs hold (checked 2026-12-05: FogEnd 89, FogStart 91, VolumeMaskIntensity 93,
BloomIntensity 82 surface palettes; every $parent resolves inside its own pack).

Why a mod and a restart, not a change in memory: the game reads both packs once at boot, and keeps each palette's BYML
in memory but plays from its own parsed copy (scratch/runs/2026-12/clarity live2: FogEnd of all 107 palettes rewritten in
memory, no change on screen in 30 s, no read of Morning2's FogEnd in 15 s). The settings page therefore applies a preset
through the Mods page's job and restarts into the save (shared/runtime: the restart of the 角色替换 page).

The mod has the reserved id 'builder-clarity' in the player's library (as the button-icons mod has its own): made from
the game's files, enabled, before the icons mod, its source/romfs kept so that Apply merges it with another TKMM or plain
mod that changes the same packs (mod_tkmm.romfs_sources) instead of one replacing the other. 原版 removes it."""
from dataclasses import dataclass
import os
from pathlib import Path
import shutil
import struct

from tools.builder import mod_library, mod_tools

CLARITY = mod_library.CLARITY
NAME = {'subtle': '画面清晰度 · 轻度 30% (Clarity: Subtle)', 'balanced': '画面清晰度 · 均衡 60% (Clarity: Balanced)',
        'crystal': '画面清晰度 · 极清 85% (Clarity: Crystal Clear)'}
ENV, CAVE, DICTS = 'Pack/EnvPalette.pack.zs', 'Pack/CavePalette.pack.zs', 'Pack/ZsDic.pack.zs'
MIN_GAP = 10.0


@dataclass(frozen=True)
class Preset:
    end: float
    start: float
    sky: float
    volume: float
    bloom: float
    cave_end: float
    cave_volume: float
    cave_bloom: float


# The Clarity Patcher README's tables (surface: fog end, fog start, sky fog alpha, volumetric fog, bloom; caves: fog end,
# volumetric fog, bloom).
PRESETS = {
    'subtle': Preset(1.8, 1.3, 0.70, 0.75, 0.75, 1.5, 0.75, 0.75),
    'balanced': Preset(3.0, 1.8, 0.40, 0.50, 0.50, 2.2, 0.50, 0.55),
    'crystal': Preset(5.0, 2.5, 0.15, 0.25, 0.35, 3.0, 0.30, 0.40),
}


class ClarityError(Exception):
    """The packs could not be read or written; the words say which and why."""


# --- SARC and BYML v7, as much as the palettes need ------------------------------------------------------------------

def sarc_members(data):
    """name -> (start, end) of each file of a little-endian SARC."""
    if data[:4] != b'SARC' or data[6:8] != b'\xff\xfe':
        raise ClarityError('not a little-endian SARC')
    header, size, start = struct.unpack_from('<HxxII', data, 4)
    if size != len(data) or data[header:header + 4] != b'SFAT':
        raise ClarityError('SARC size or SFAT does not match')
    count = struct.unpack_from('<H', data, header + 6)[0]
    names = header + 12 + count * 16
    if data[names:names + 4] != b'SFNT':
        raise ClarityError('SARC has no SFNT')
    names += 8
    out = {}
    for i in range(count):
        _, attribute, lo, hi = struct.unpack_from('<4I', data, header + 12 + i * 16)
        if not attribute >> 24:
            raise ClarityError('SARC file without a name')
        at = names + (attribute & 0xffffff) * 4
        out[data[at:data.index(0, at, start)].decode()] = (start + lo, start + hi)
    return out


DICT, STRING, FLOAT = 0xC1, 0xA0, 0xD2


class Byml:
    """A little-endian BYML (version 2-7) read for its dictionaries: fields() gives each float of the root dictionary
    and of the dictionaries directly in it, by path ('FogEnd', 'YFogColor/A'), as the offset of its 4 bytes, and the
    root's strings ('$parent')."""

    def __init__(self, data, base=0):
        self.data, self.base = data, base
        if data[base:base + 2] != b'YB' or not 2 <= struct.unpack_from('<H', data, base + 2)[0] <= 7:
            raise ClarityError('not a little-endian BYML v2-v7')
        keys, strings, self.root = struct.unpack_from('<III', data, base + 4)
        self.keys = self._table(keys)
        self.strings = self._table(strings) if strings else []

    def _table(self, at):
        d, b = self.data, self.base
        if d[b + at] != 0xC2:
            raise ClarityError('BYML string table missing')
        n = struct.unpack_from('<I', d, b + at)[0] >> 8
        offs = struct.unpack_from(f'<{n + 1}I', d, b + at + 4)
        return [d[b + at + o:d.index(0, b + at + o)].decode() for o in offs[:n]]

    def _dict(self, at):
        d, b = self.data, self.base
        if d[b + at] != DICT:
            raise ClarityError('BYML node is not a dictionary')
        n = struct.unpack_from('<I', d, b + at)[0] >> 8
        for i in range(n):
            e = b + at + 4 + i * 8
            word = struct.unpack_from('<I', d, e)[0]
            yield self.keys[word & 0xffffff], d[e + 3], e + 4

    def fields(self):
        """({path: absolute offset of a float}, {key: string}) of the root dictionary."""
        floats, strings = {}, {}
        if not self.root:
            return floats, strings
        for key, kind, at in self._dict(self.root):
            if kind == FLOAT:
                floats[key] = at
            elif kind == STRING:
                strings[key] = self.strings[struct.unpack_from('<I', self.data, at)[0]]
            elif kind == DICT:
                for sub, sub_kind, sub_at in self._dict(struct.unpack_from('<I', self.data, at)[0]):
                    if sub_kind == FLOAT:
                        floats[f'{key}/{sub}'] = sub_at
        return floats, strings


def _get(data, at):
    return struct.unpack_from('<f', data, at)[0]


def _put(data, at, value):
    struct.pack_into('<f', data, at, value)


def _member_of(parent):
    """The pack member a $parent names ('Work/WorldMgr/.../X.game__wm__ResEnvPalette.gyml' -> 'WorldMgr/.../X....bgyml')."""
    name = parent[5:] if parent.startswith('Work/') else parent
    return name[:-5] + '.bgyml' if name.endswith('.gyml') else name


# --- the change ------------------------------------------------------------------------------------------------------

def _scales(preset, cave):
    if cave:
        return {'FogEnd': preset.cave_end, 'CalcVolumeMaskIntencity': preset.cave_volume,
                'BloomIntencity': preset.cave_bloom}
    return {'FogEnd': preset.end, 'FogStart': preset.start, 'YFogColor/A': preset.sky,
            'VolumeMaskIntensity': preset.volume, 'BloomIntensity': preset.bloom}


def patch_pack(data, preset, cave):
    """The unpacked SARC with the preset applied in place (a new bytearray) and a report {palettes, changed, inherited}."""
    out = bytearray(data)
    members = sarc_members(out)
    read = {name: Byml(out, lo).fields() for name, (lo, _) in members.items()}
    scales = _scales(preset, cave)

    def scaled_start(name, seen=()):
        """The FogStart in force for a palette after the change: its own, or its parent's; None when none has one."""
        floats, strings = read[name]
        if 'FogStart' in floats:
            value = _get(out, floats['FogStart'])
            return value * scales.get('FogStart', 1.0)
        parent = strings.get('$parent')
        if parent is None or name in seen:
            return None
        parent = _member_of(parent)
        if parent not in read:
            raise ClarityError(f'{name}: its parent {parent} is not in the pack')
        return scaled_start(parent, seen + (name,))

    starts = {name: scaled_start(name) for name in read}       # from the original values, before any is written
    changed = inherited = 0
    for name, (floats, _) in read.items():
        for path, factor in scales.items():
            if path not in floats:
                continue
            value = _get(out, floats[path]) * factor
            if path == 'YFogColor/A':
                value = min(1.0, max(0.0, value))
            elif path == 'FogEnd' and starts[name] is not None:
                value = max(value, starts[name] + MIN_GAP)
            _put(out, floats[path], value)
            changed += 1
        if 'FogStart' in floats and 'FogEnd' not in floats:
            inherited += 1
    return out, {'palettes': len(read), 'changed': changed, 'inherited': inherited}


# --- the player's files ----------------------------------------------------------------------------------------------

def _zstd():
    try:
        import compression.zstd as zstd                 # Python 3.14
    except ImportError:
        raise ClarityError('this Python has no compression.zstd (3.14 is needed)') from None
    return zstd


def read_game_files(repo, app, version, paths):
    """{path: bytes} of RomFS files of the app (its runtime index and image)."""
    manifest_tool, _ = mod_tools.tools(repo, version)
    index_path = mod_tools.app_index(app, version)
    if not index_path.is_file():
        raise ClarityError(f'{app} has no RomFS index for {version}')
    index = manifest_tool.read_index(index_path)
    out = {}
    with (index_path.parent / 'romfs.bin').open('rb') as image:
        for path in paths:
            if path not in index:
                raise ClarityError(f'{path} is not in the game files')
            offset, size = index[path]
            image.seek(offset)
            out[path] = image.read(size)
            if len(out[path]) != size:
                raise ClarityError(f'{path}: the image ends early')
    return out


def dictionaries(pack):
    """{dictionary id: ZstdDict} of the game's Pack/ZsDic.pack.zs (compressed without a dictionary)."""
    zstd = _zstd()
    data = zstd.decompress(pack)
    found = {}
    for lo, hi in sarc_members(data).values():
        d = zstd.ZstdDict(data[lo:hi])
        found[d.dict_id] = d
    return found


def repack(raw, dicts, preset, cave):
    """A pack as the game has it (zstd) -> the changed pack compressed with the same dictionary, and the report."""
    zstd = _zstd()
    info = zstd.get_frame_info(raw)
    dictionary = dicts.get(info.dictionary_id) if info.dictionary_id else None
    if info.dictionary_id and dictionary is None:
        raise ClarityError(f'no zstd dictionary {info.dictionary_id}')
    data = zstd.decompress(raw, zstd_dict=dictionary) if dictionary else zstd.decompress(raw)
    changed, report = patch_pack(data, preset, cave)
    packed = zstd.compress(bytes(changed), level=19, zstd_dict=dictionary) if dictionary else zstd.compress(bytes(changed), level=19)
    check = zstd.decompress(packed, zstd_dict=dictionary) if dictionary else zstd.decompress(packed)
    if check != bytes(changed) or len(changed) != len(data):
        raise ClarityError('the repacked file does not read back the same')
    return packed, report


def build(repo, app, version, library, preset, caves):
    """<library>/.clarity-build holding romfs/ (the changed packs) and source/romfs (the same, for Apply's merge), and
    the report {pack: {palettes, changed, inherited}}. ClarityError with the reason."""
    if preset not in PRESETS:
        raise ClarityError(f'no preset {preset!r}: one of {", ".join(PRESETS)}')
    packs = [ENV] + ([CAVE] if caves else [])
    work = library.root / '.clarity-build'
    shutil.rmtree(work, ignore_errors=True)
    try:
        files = read_game_files(repo, app, version, [DICTS] + packs)
        dicts = dictionaries(files[DICTS])
        report = {}
        for path in packs:
            packed, report[path] = repack(files[path], dicts, PRESETS[preset], path == CAVE)
            for root in (work / 'romfs', work / 'source/romfs'):
                (root / path).parent.mkdir(parents=True, exist_ok=True)
                (root / path).write_bytes(packed)
    except BaseException:
        shutil.rmtree(work, ignore_errors=True)
        raise
    return work, report


# --- the library -----------------------------------------------------------------------------------------------------

def current(library):
    """{'preset', 'caves'} of the clarity mod in the library, or None (原版)."""
    record = library.state.get('clarity')
    return dict(record) if CLARITY in library.state['enabled'] and isinstance(record, dict) else None


def install(repo, app, version, library, work, preset, caves):
    """In the Mods page's job: the made folder becomes the clarity mod (replaced in place), enabled, before the icons
    mod; the record kept. The validation."""
    target = library.path(CLARITY)
    new, aside = target.with_name(target.name + '.new'), target.with_name(target.name + '.old')
    for stale in (new, aside):
        shutil.rmtree(stale, ignore_errors=True)
    os.replace(work, new)
    if target.exists():
        os.replace(target, aside)
    os.replace(new, target)
    shutil.rmtree(aside, ignore_errors=True)
    state = library.state
    if CLARITY not in state['order']:
        state['order'].append(CLARITY)
    state['names'][CLARITY] = NAME[preset]
    state['notes'][CLARITY] = []
    mod_library.revalidate(repo, app, version, library, [CLARITY])
    valid = mod_library.validation(library, CLARITY)
    if valid.valid:
        state['enabled'] = [m for m in state['order'] if m in state['enabled'] or m == CLARITY]
        state['clarity'] = {'preset': preset, 'caves': bool(caves)}
    else:
        state['enabled'] = [m for m in state['enabled'] if m != CLARITY]
        state.pop('clarity', None)
    mod_library.save(library)                       # keeps the icons mod last
    return valid


def remove(library):
    """原版: the clarity mod out of the library (nothing when there is none)."""
    if CLARITY in library.state['order']:
        mod_library.remove(library, CLARITY)
    library.state.pop('clarity', None)
    mod_library.save(library)
