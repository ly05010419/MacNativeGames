#!/usr/bin/env python3
"""Writes runtime/pad_speaker_sounds.h: how runtime/pad_speaker.c knows the sounds it also plays on a DualSense's speaker.

  make_pad_speaker_table.py <romfs folder with romfs.bin and runtime-index.bin> [--wav <folder>]

Every sound the game's renderer plays as DSP-ADPCM comes with the 16 decoder coefficients its encoder made for it, the
same in memory and streamed, and next to unique among the game's 32,789 sounds. The header holds a hash of them, the
group and a level for each; no game content, the sounds' names neither. The levels bring the sounds to about the same loudness on the small speaker.
--wav also writes each as the pad plays it, to listen to. Needs zstandard."""
import argparse
import array
import math
import re
import struct
import wave
from pathlib import Path

import zstandard

# What the Wii remote's speaker did: in Twilight Princess the bowstring and the arrow leaving, Midna and the chime of a
# solved riddle; in Skyward Sword also the sword's charge and dowsing. Here Navi is Midna and the Stone of Agony dowses.
GROUPS = {
    'bow': r'SE_Weapon_Range_Bow_(Draw|Release|Fire00).*|SE_Weapon_(Fire|Ice|Light)Arrow_Shoot\d+|SE_Weapon_Range_SlingShot_(Charge|Release).*',
    'hookshot': r'SE_Weapon_Range_HookShot_(ShotStart|LaunchChainLoop|ReturnChainLoop\d+|HookCatch)',
    'sword': r'SE_Player_(Child|Adult)_((Giant|Broken)_)?Attack(Swing|Woosh)_.*|SE_Weapon_Sword_\w+_(Equip|UnEquip)(_Shine)?\d+'
             r'|SE_ReactionHit_Mukou_SwordAdditional_.*|SE_ReactionHit_HitSword(\d+|Critical)|SE_Weapon_Hammer_(Attack|Jump)\w+',
    'charge': r'SE_Player_SwordCharge_.*|SE_Player_(Child|Adult)_ChargeAttackStart.*',
    'shield': r'SE_Player_Hit_Guard(Break)?_Shield_.*|SE_ReactionHit_Guard_Shield.*',
    'navi': r'SE_Navi_(LockOn|LockOnEnemy|Emote\d+)|NV_[A-Za-z]{4}_Custom_Navi_.*',
    'chime': r'BGM_ReadRiddle(_Small)?',
    'agony': r'SE_AgonyStone_(Far|Near)\d+',
    'fishing': r'SE_Weapon_FishingRod_.*',
    'boomerang': r'SE_Item_Boomerang_(Shoot|Catch)\d+',
}
# Other names of a sound above, so its coefficients are the same; any other sound that shares them keeps it out.
TWINS = {'SE_ReactionHit_HitBullet00', 'SE_Weapon_Range_HookShot_HookMoveEnd'}
PEAK, LOUD = 0.17, 0.05   # on the speaker: the highest sample, and the RMS of the loudest 50 ms; whichever is lower
HIGHPASS = 250            # Hz, as runtime/pad_speaker.c: the speaker can't play lower


def romfs(folder):
    index, files = (folder / 'runtime-index.bin').read_bytes(), {}
    count, names = struct.unpack_from('<QQ', index, 8)
    for i in range(count):
        at, size, name, length = struct.unpack_from('<QQII', index, 24 + 24 * i)
        files[index[names + name:names + name + length - 1].decode()] = at, size
    image = open(folder / 'romfs.bin', 'rb')

    def read(path, limit=None):
        at, size = files[path]
        image.seek(at)
        return image.read(size if limit is None else min(size, limit))
    return files, read


def decompressor(read):
    pack = zstandard.ZstdDecompressor().decompressobj().decompress(read('Pack/ZsDic.pack.zs'))
    data, dicts = struct.unpack_from('<I', pack, 0xc)[0], {}
    for i in range(struct.unpack_from('<H', pack, 0x1a)[0]):
        start, end = struct.unpack_from('<8xII', pack, 0x20 + 16 * i)
        one = zstandard.ZstdCompressionDict(pack[data + start:data + end])
        dicts[one.dict_id()] = one

    def run(b):
        key = zstandard.get_frame_parameters(b).dict_id
        return zstandard.ZstdDecompressor(dict_data=dicts.get(key)).decompressobj().decompress(b)
    return run


def sounds(files, read, unpack):
    """(name, bytes, offset of its BWAV) of every sound: the ones in memory, then the streamed files' headers."""
    for path in files:
        if re.fullmatch(r'(Sound|Voice)/Resource/[^/]+\.bars\.zs', path):
            b = unpack(read(path))
            count = struct.unpack_from('<I', b, 0xc)[0]
            for i in range(count):
                meta, wav = struct.unpack_from('<II', b, 0x10 + 4 * count + 8 * i)
                name = meta + 0x24 + struct.unpack_from('<I', b, meta + 0x24)[0]
                yield b[name:b.index(0, name)].decode(), b, wav
        elif re.fullmatch(r'(Sound|Voice)/Resource/Stream/.*\.bwav', path):
            yield path.rsplit('/', 1)[1][:-5], read(path, 0x400), 0


def channels(b, at):
    """Codec, rate, samples, coefficients and data offset of each channel."""
    for c in range(struct.unpack_from('<H', b, at + 0xe)[0]):
        o = at + 0x10 + 0x4c * c
        codec, _, rate, samples = struct.unpack_from('<HHII', b, o)
        yield codec, rate, samples, b[o + 0x10:o + 0x30], struct.unpack_from('<I', b, o + 0x30)[0]


def decode(b, at, samples, coefficients, start):
    coef, out, h1, h2 = struct.unpack('<16h', coefficients), array.array('f'), 0, 0
    for f in range((samples + 13) // 14):
        frame = b[at + start + 8 * f:at + start + 8 * f + 8]
        if len(frame) < 8:
            break
        scale, p = 2048 << (frame[0] & 15), (frame[0] >> 4 & 7) * 2
        for i in range(14):
            n = frame[1 + i // 2] >> (0 if i & 1 else 4) & 15
            s = ((n - 16 if n > 7 else n) * scale + 1024 + coef[p] * h1 + coef[p + 1] * h2) >> 11
            h1, h2 = max(-32768, min(32767, s)), h1
            out.append(h1 / 32768)
    return out[:samples]


def highpass(x, rate):
    w = math.tan(math.pi * HIGHPASS / rate)
    n = 1 / (1 + math.sqrt(2) * w + w * w)
    a1, a2, z1, z2, out = 2 * n * (w * w - 1), n * (1 - math.sqrt(2) * w + w * w), 0.0, 0.0, array.array('f')
    for v in x:
        y = n * v + z1
        z1, z2 = -2 * n * v - a1 * y + z2, n * v - a2 * y
        out.append(y)
    return out


def level(x, rate):
    size = rate // 20
    loud = max((math.sqrt(sum(v * v for v in x[i:i + size]) / size) for i in range(0, max(len(x) - size, 0) + 1, size)), default=0)
    peak = max(map(abs, x), default=0)
    return min(PEAK / peak if peak else 0, LOUD / loud if loud else 0)


def key(coefficients):   # pad_key in runtime/pad_speaker.c
    h = 0xcbf29ce484222325
    for word in struct.unpack('<4Q', coefficients):
        h = (h ^ word) * 0x9e3779b97f4a7c15 & 0xffffffffffffffff
        h ^= h >> 32
    return h


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('--wav', type=Path)
    args = parser.parse_args()
    files, read = romfs(args.romfs)
    group = lambda name: next((g for g, p in GROUPS.items() if re.fullmatch(p, name)), None)
    rows, others, names = {}, set(), {}
    for name, b, at in sounds(files, read, decompressor(read)):
        mine, parts = group(name), list(channels(b, at))
        if name in TWINS:
            continue
        if not mine:
            others.update(p[3] for p in parts if p[0] == 1)
            continue
        if name in names:
            continue
        if any(p[0] != 1 for p in parts):
            raise SystemExit(f'{name}: not ADPCM, so it cannot be recognized')
        stream = next((s for s in (f'{d}/Resource/Stream/{name}.bwav' for d in ('Sound', 'Voice')) if s in files), None)
        if stream:   # a bank may hold only the beginning of it
            b, at = read(stream), 0
            parts = list(channels(b, at))
        rate = parts[0][1]
        all_channels = [decode(b, at, min(p[2], 3 * rate), p[3], p[4]) for p in parts]
        mixed = highpass([sum(v) for v in zip(*all_channels)], rate)
        gain = min(level(mixed, rate), 8)
        names[name] = mine
        for p in parts:
            rows.setdefault(p[3], (mine, gain, name))
        if args.wav:
            args.wav.mkdir(parents=True, exist_ok=True)
            with wave.open(str(args.wav / f'{mine} {name}.wav'), 'wb') as w:
                w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
                w.writeframes(array.array('h', (int(max(-1, min(1, v * gain / PEAK * 0.67)) * 32767) for v in mixed)).tobytes())
    shared = [c for c in rows if c in others]
    for c in shared:
        print('left out, another sound has the same coefficients:', rows.pop(c)[2])
    order = list(GROUPS)
    table = sorted((key(c), order.index(g), gain, name) for c, (g, gain, name) in rows.items())
    assert len({t[0] for t in table}) == len(table)
    lines = ['/* Made by scripts/make_pad_speaker_table.py: a hash of each sound\'s ADPCM coefficients, its group and its level. */',
             '#pragma once', '#include <stdint.h>',
             '#define PAD_SPEAKER_GROUPS ' + ', '.join(f'"{g}"' for g in order),
             f'enum {{ PAD_SPEAKER_GROUP_COUNT = {len(order)} }};',
             'static const struct { uint64_t hash; uint8_t group; float gain; } padSounds[] = {   /* sorted by hash */']
    lines += [f'    {{0x{h:016x}, {g}, {gain:.3f}f}},' for h, g, gain, _ in table]
    out = Path(__file__).resolve().parents[1] / 'runtime/pad_speaker_sounds.h'
    out.write_text('\n'.join(lines + ['};', '']))
    print(f'{len(names)} sounds, {len(table)} coefficient sets:', {g: sum(v == g for v in names.values()) for g in order})


if __name__ == '__main__':
    main()
