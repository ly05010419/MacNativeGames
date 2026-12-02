#!/usr/bin/env python3
"""The app icon from the player's own game file: the control NCA of TMNT Shredder's Revenge in the XCI or NSP carries
icon_<language>.dat (a 256x256 JPEG); it becomes AppIcon.icns (sips and iconutil, both part of macOS).

MNG Launcher draws the game's case from this icon (launcher/Sources/MNGBuilder/HomePage.swift picturePath). No game
art is in the repository: the icon exists only in the player's work folder and app. The NCA FS header and all six IVFC
levels of the control RomFS are verified; keys stay in memory; nothing is downloaded.
usage: extract_app_icon.py <game.xci|game.nsp> --keys <prod.keys> --output <AppIcon.icns>"""
import argparse
import hashlib
import os
import struct
import subprocess
import tempfile
from pathlib import Path

from extract_exefs import (REPO, TITLE, decrypt, read_at, require, load_keys, container_entries, common_tickets,
                           nca_inventory, nca_ctr_key)

CONTROL = 2   # NCA content type: control data (title names and icons)
LANGUAGES = ['AmericanEnglish', 'BritishEnglish', 'Japanese', 'French', 'German', 'LatinAmericanSpanish', 'Spanish',
             'Italian', 'Dutch', 'CanadianFrench', 'Portuguese', 'Russian', 'Korean', 'TraditionalChinese', 'SimplifiedChinese']
MAX_CONTROL_ROMFS = 64 * 1024 * 1024   # a control RomFS holds icons and names: a few hundred KiB
MAX_ICON = 4 * 1024 * 1024
SIZES = (16, 32, 128, 256, 512)


def valid_icon(path):
    """An icns file whose header names its own length (a cut-short or foreign file is not reused)."""
    try:
        path = Path(path)
        if path.is_symlink() or not path.is_file():
            return False
        size = path.stat().st_size
        with path.open('rb') as f:
            head = f.read(8)
        return size > 8 and head[:4] == b'icns' and struct.unpack('>I', head[4:8])[0] == size
    except OSError:
        return False


def control_record(records):
    """The one control NCA of TMNT in the package (record, decrypted header)."""
    controls = [(r, h) for r, h in records if r['content_type'] == CONTROL and r['title_id'] == TITLE]
    require(len(controls) == 1, f'Expected one control NCA for {TITLE} in the game file, found {len(controls)}')
    return controls[0]


def control_romfs(f, record, hdr, keys, tickets):
    """The verified RomFS image of the control NCA, in memory (it is small)."""
    from cryptography.hazmat.primitives.ciphers import modes
    ctr_key = nca_ctr_key(hdr, keys, tickets)
    for i in range(4):
        start, end = struct.unpack_from('<II', hdr, 0x240 + i * 16)
        if not start:
            continue
        fs = hdr[0x400 + 512 * i:0x600 + 512 * i]
        require(hashlib.sha256(fs).digest() == hdr[0x280 + 32 * i:0x2a0 + 32 * i], 'Control NCA FS header hash mismatch')
        if fs[2:5] != bytes([0, 3, 3]):   # RomFS, IVFC hashes, AES-CTR
            continue
        require(fs[8:12] == b'IVFC' and struct.unpack_from('<III', fs, 12) == (0x20000, 32, 7), 'Unsupported IVFC layout')
        levels = [struct.unpack_from('<QQII', fs, 0x18 + j * 24) for j in range(6)]
        require(sum(size for _, size, _, _ in levels) <= MAX_CONTROL_ROMFS, 'Control RomFS is unexpectedly large')

        def read(relative, size):
            require(0 <= relative <= relative + size <= (end - start) * 512, 'Control RomFS read out of bounds')
            absolute = start * 512 + relative
            aligned = absolute & ~15
            skip = absolute - aligned
            iv = fs[0x140:0x148][::-1] + (aligned // 16).to_bytes(8, 'big')
            return decrypt(ctr_key, modes.CTR(iv), read_at(f, record['nca_offset'] + aligned, size + skip))[skip:]

        parent = fs[0xc8:0xe8]
        for level, (offset, size, power, reserved) in enumerate(levels):
            require(12 <= power <= 24 and reserved == 0, 'IVFC block size')
            block = 1 << power
            data = read(offset, size)
            require(len(parent) >= (size + block - 1) // block * 32, 'IVFC parent size')
            for index, j in enumerate(range(0, len(data), block)):
                payload = data[j:j + block]
                require(hashlib.sha256(payload + bytes(block - len(payload))).digest() == parent[index * 32:index * 32 + 32],
                        f'IVFC level {level} block {index} failed')
            parent = data
        return parent
    raise ValueError('No RomFS in the control NCA')


def icon_jpeg(game, keys):
    """The JPEG of the first language that has an icon, read from the player's game file."""
    with game.open('rb') as f:
        _, entries = container_entries(f, game.stat().st_size)
        tickets = common_tickets(f, entries)
        record, hdr = control_record(nca_inventory(f, entries, keys))
        return icon_in_romfs(control_romfs(f, record, hdr, keys, tickets))


def icon_in_romfs(image):
    """icon_<language>.dat of the control RomFS image, the languages in LANGUAGES' order."""
    from extract_romfs import index_romfs   # imports cryptography; valid_icon (build.py, package_private.py) needs none
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / 'control.romfs'
        path.write_bytes(image)
        files = {e['path']: e for e in index_romfs(path)}
    icon = next((files[f'icon_{lang}.dat'] for lang in LANGUAGES if f'icon_{lang}.dat' in files), None)
    require(icon is not None, 'No icon in the control data')
    require(0 < icon['size'] <= MAX_ICON, 'Icon size out of range')
    data = image[icon['offset']:icon['offset'] + icon['size']]
    require(data[:3] == b'\xff\xd8\xff', 'Icon is not a JPEG')
    return data


def write_icns(jpeg, output):
    """The iconset (16 to 512 points, 1x and 2x) and its icns, published whole: a failed run leaves no file."""
    with tempfile.TemporaryDirectory() as temp:
        temp = Path(temp)
        source = temp / 'icon.jpg'
        source.write_bytes(jpeg)
        iconset = temp / 'AppIcon.iconset'
        iconset.mkdir()
        for size in SIZES:
            for scale in (1, 2):
                px = size * scale
                name = f'icon_{size}x{size}{"@2x" if scale == 2 else ""}.png'
                subprocess.run(['sips', '-s', 'format', 'png', '-z', str(px), str(px), str(source), '--out', str(iconset / name)],
                               check=True, capture_output=True)
        made = temp / 'AppIcon.icns'
        subprocess.run(['iconutil', '-c', 'icns', str(iconset), '-o', str(made)], check=True)
        require(valid_icon(made), 'iconutil did not make an icns file')
        output.parent.mkdir(parents=True, exist_ok=True)
        staged = output.with_name(f'.{output.name}.partial')
        staged.write_bytes(made.read_bytes())
        os.replace(staged, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('game', type=Path, help='base game (.xci or .nsp)')
    parser.add_argument('--keys', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    require(output != REPO and not output.is_relative_to(REPO), 'The icon is game art: write it outside the repository')
    write_icns(icon_jpeg(args.game, load_keys(args.keys)), output)
    print(output)


if __name__ == '__main__':
    main()
