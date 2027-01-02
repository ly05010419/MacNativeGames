#!/usr/bin/env python3
"""live.tsv beside the 16:10 layouts: what runtime/layouts_live.h changes in the running game to go from the game's own
layouts to them and back. Made from the two Common.Product archives make_romfs_patches.py wrote (without and with
--aspect), which differ only in 32-bit words, and from tall_layout.py's lists.

S <hex>                      the archive's first 64 bytes (it lies in the game's memory once, decompressed)
A <offset> <own> <tall>      a word of the archive
L <layout> <root y> <root scale y> <names...>   a screen: its panes' names, and what its root pane becomes (0 and 1 for the
                             boot and title archives' layouts, which stay)
E <layout|*> <pane> <y|sy|h|Y> <own> <tall> [siblings...]   a pane; *: a part's, wherever a screen uses the part, known by the
                             panes beside it (no other part has the pane beside these, or it is changed the same way); a
                             screen that lists such a pane itself is left out

Y is a y an animation's last key holds: set only where the pane has exactly the old value.

usage: live_layouts.py <own romfs-patches> <tall romfs-patches> --version v143|tk2"""
import argparse, json, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import compression.zstd as zstd
import make_romfs_patches as m
import tall_layout as tall

def part(name): return name[:2] == 'Pa' and name[2:3].isupper()
def names(blarc, span): return tall.panes(blarc, *span)
def families(blarc, lo):
    """pane name -> the names under the same parent, for the BFLYT at lo."""
    pos = lo + struct.unpack_from('<H', blarc, lo + 6)[0]; open_, last, out = [[]], None, {}
    for _ in range(struct.unpack_from('<H', blarc, lo + 0x10)[0]):
        magic, size = bytes(blarc[pos:pos + 4]), struct.unpack_from('<I', blarc, pos + 4)[0]
        if magic == b'pas1': open_.append([])
        elif magic == b'pae1': open_.pop()
        elif magic in tall.PANE_MAGICS:
            name = bytes(blarc[pos + 12:pos + 36]).split(b'\0')[0].decode(); open_[-1].append(name); out.setdefault(name, open_[-1])
        pos += size
    return out
def lines(own, new, k, others=()):
    """The file's lines for the archives own and new (k: tall_layout's)."""
    assert len(own) == len(new)
    members = m.sarc_members(own); out = ['S\t' + own[:64].hex()]
    for i in range(0, len(own), 4):
        if own[i:i + 4] != new[i:i + 4]: out.append(f'A\t{i}\t{own[i:i+4].hex()}\t{new[i:i+4].hex()}')
    layouts = {n[5:-6]: names(own, s) for n, s in members.items() if n.startswith('blyt/')}
    beside_of = {n[5:-6]: families(own, s[0]) for n, s in members.items() if n.startswith('blyt/')}
    def f(blarc, at): return struct.unpack_from('<f', blarc, at)[0]
    moved = {(e[0], e[1], e[2]) for e in tall.edits(k)} | {(l, p, f_) for l, p, *_ in tall.LIST_EXTENSION for f_ in ('h', 'y')}
    for layout, panes in sorted(layouts.items()):
        if part(layout): continue
        root = panes['RootPane']
        out.append('\t'.join(['L', layout, repr(f(new, root + tall.FIELD['y']) - f(own, root + tall.FIELD['y'])), repr(f(new, root + tall.FIELD['sy']) / f(own, root + tall.FIELD['sy'])), *panes]))
    # two layouts with the same panes: the one that moves first (InstantTips_00 is built at boot, InstantTipsAppMenu_00 is not)
    moves = [x for x in out if x[0] == 'L']; out = [x for x in out if x[0] != 'L'] + sorted(moves, key=lambda x: float(x.split('\t')[2]) == 0)
    for blarc in others:   # the boot and title archives: as the game has them
        for n, span in sorted(m.sarc_members(blarc).items()):
            if n.startswith('blyt/') and not part(n[5:]): out.append('\t'.join(['L', n[5:-6], '0.0', '1.0', *names(blarc, span)]))
    for layout, pane, field in sorted(moved):
        at = layouts[layout][pane] + tall.FIELD[field]; a, b = f(own, at), f(new, at)
        if a == b: continue
        where, beside = layout, []
        if part(layout):
            where, beside = '*', beside_of[layout][pane]
            for other, fam in beside_of.items():
                if other == layout or not part(other) or not set(beside) <= set(fam.get(pane, [])): continue
                o = layouts[other][pane] + tall.FIELD[field]
                if (f(own, o), f(new, o)) != (a, b): raise SystemExit(f'{layout} {pane}: {other} has the same panes beside it')
        line = f'E\t{where}\t{pane}\t{field}\t{a!r}\t{b!r}' + ''.join('\t' + n for n in beside)
        if line not in out: out.append(line)
    # the minimap's slide-in ended long ago and holds these panes where its last key put them
    for pane in ('N_Cut_00', 'N_Cut_01', 'N_Cut_02', 'N_Cut_03'):
        assert pane in layouts['AppMap_00']
        own_y, tall_y = next((s, v) for a, s, v, _ in tall.anim_edits(k) if a == 'AppMap_00_MiniMap')
        out.append(f'E\tAppMap_00\t{pane}\tY\t{own_y!r}\t{tall_y!r}')
    return out

def other_archive_paths(files, version):
    """Boot and Title layout archive paths matching `version`'s platform (Nin_NX_NVN or Nin_Ounce_NVN2)."""
    suffix = f'.{m.PLATFORM.get(version, "Nin_NX_NVN")}.blarc.zs'
    return [path for path in sorted(files)
            if path.startswith(('UI/LayoutArchive/Boot.Product.', 'UI/LayoutArchive/Title.Product.')) and path.endswith(suffix)]


def main():
    ap = argparse.ArgumentParser(description=__doc__); ap.add_argument('own', type=Path); ap.add_argument('tall', type=Path)
    ap.add_argument('--version', choices=tuple(m.COMMON), default='v143')
    ap.add_argument('--romfs', type=Path, help='IVFC-verified RomFS folder holding index.json and romfs.bin (default: extracted/<version>/romfs)')
    a = ap.parse_args()
    romfs_dir = a.romfs or (m.root / f'extracted/{a.version}/romfs')
    files = {f['path']: f for f in json.loads((romfs_dir / 'index.json').read_text())['files']}
    with (romfs_dir / 'romfs.bin').open('rb') as image:
        f = files['Pack/ZsDic.pack.zs']; image.seek(f['offset']); pack = zstd.decompress(image.read(f['size']))
    dictionaries = {d.dict_id: d for d in (zstd.ZstdDict(pack[lo:hi]) for lo, hi in m.sarc_members(pack).values())}
    def read(folder):
        raw = (folder / m.common_archive(a.version)).read_bytes(); return zstd.decompress(raw, zstd_dict=dictionaries[zstd.get_frame_info(raw).dictionary_id])
    others = []
    with (romfs_dir / 'romfs.bin').open('rb') as image:
        for path in other_archive_paths(files, a.version):
            image.seek(files[path]['offset']); raw = image.read(files[path]['size']); others.append(zstd.decompress(raw, zstd_dict=dictionaries[zstd.get_frame_info(raw).dictionary_id]))
    assert len(others) == 2
    out = lines(read(a.own), read(a.tall), 0.9, others)
    (a.tall / 'live.tsv').write_text('\n'.join(out) + '\n'); print(json.dumps(dict(status='pass', lines=len(out))))

if __name__ == '__main__': main()
