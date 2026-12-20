#!/usr/bin/env python3
"""The app icon from the game's own control data: the control NCA in the XCI or NSP carries
icon_<language>.dat (a 256x256 JPEG), and a Nintendo Switch 2 game's .nup carries the same picture in its package table's
meta block (TLV ICON); either becomes build/AppIcon.icns (sips and iconutil, both part of macOS).
usage: extract_app_icon.py <game.xci|game.nsp> --keys <prod.keys> [--title 0100f2c0115b6000] [--output build/AppIcon.icns]
       extract_app_icon.py <game.nup> --nup-lib <the reader's folder> [--output build/AppIcon.icns]"""
import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from extract_exefs import read_at, require, container_entries, common_tickets, nca_inventory
from extract_romfs import index_romfs
from extract_shared_fonts import Slice, load_keys, nca_romfs

LANGUAGES = ['AmericanEnglish', 'BritishEnglish', 'Japanese', 'French', 'German', 'LatinAmericanSpanish', 'Spanish',
             'Italian', 'Dutch', 'CanadianFrench', 'Portuguese', 'Russian', 'Korean', 'TraditionalChinese', 'SimplifiedChinese']


def control_nca(game, keys, title):
    with game.open('rb') as f:
        _, entries = container_entries(f, game.stat().st_size)
        tickets = common_tickets(f, entries)
        records = nca_inventory(f, entries, keys)
        controls = [r for r, _ in records if r['content_type'] == 2 and r['title_id'].lower() == title.lower()]
        require(controls, 'Expected a control NCA for this title in the game file')
        if len(controls) > 1:
            # a card image holding the base game and its update (Breath of the Wild) has a control NCA for each: the
            # update's follows its Program NCA (the one with a BKTR section) in the file; else the last one
            bktr = [i for i, (r, h) in enumerate(records) if r['content_type'] == 0 and r['title_id'].lower() == title.lower()
                    and any(h[0x400 + s * 512 + 4] == 4 for s in range(4))]
            later = [r for i, (r, _) in enumerate(records) if r in controls and bktr and i > bktr[0]]
            controls = later[:1] or controls[-1:]
        return controls[0]['nca_offset'], tickets


def write_icon(image, output):
    with tempfile.TemporaryDirectory() as tmp:
        iconset = Path(tmp) / 'AppIcon.iconset'
        iconset.mkdir()
        for size in (16, 32, 128, 256, 512):
            for scale in (1, 2):
                px = size * scale
                name = f'icon_{size}x{size}{"@2x" if scale == 2 else ""}.png'
                subprocess.run(['sips', '-s', 'format', 'png', '-z', str(px), str(px), image, '--out', iconset / name],
                               check=True, capture_output=True)
        output.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['iconutil', '-c', 'icns', iconset, '-o', output], check=True)


def nup_icon(game, nup_lib):
    """The icon a .nup carries in its package table's meta block: TLV ICON, a JPEG, the picture a card image's control NCA
    holds for a Switch 1 game (TLV NACP, the 16 KiB block before it, is not one). The blocks Nintendo's tools write number
    their TLVs as the format does (NPDM 1, NACP 2, ICON 3), one above the reader's enum, so both numbers are read and the
    payload's own JPEG or PNG header decides; an add-on package's block carries none. None when no package has one."""
    sys.path.insert(0, str(nup_lib))
    from nup.read import NupReader
    from nup import access, format as F
    with NupReader(str(game)) as reader:
        for pkg in reader.packages:   # the base package first: an add-on's block carries no icon
            meta = access.app_meta(reader, pkg)
            for tlv in (F.TLV_ICON, F.TLV_ICON + 1):
                icon = meta.get(tlv)
                if icon and (icon[:3] == b'\xff\xd8\xff' or icon[:4] == b'\x89PNG'):
                    return icon
    return None


# An original icon for a dump without Control data (a Switch 2 game: Ocarina of Time, Donkey Kong Bananza, Pokopia):
# the game's name on its two colours, drawn with macOS's AppKit (osascript; nothing to install), no picture of the game's
# (user 2026-12-01: "开源部分 不要有侵权资源", "生成原创图标"; until then Nintendo's store image, fetched while building and
# carried in the released Launcher). The colours are the Launcher's cases' (GameStrings.swift gameColors).
ORIGINAL_JS = r"""
ObjC.import('AppKit');
function run(argv) {
  var title = argv[0], out = argv[3], n = 1024;
  function colour(hex) {
    var v = parseInt(hex.replace('#', ''), 16);
    return $.NSColor.colorWithSRGBRedGreenBlueAlpha(((v >> 16) & 255) / 255, ((v >> 8) & 255) / 255, (v & 255) / 255, 1);
  }
  var rep = $.NSBitmapImageRep.alloc.initWithBitmapDataPlanesPixelsWidePixelsHighBitsPerSampleSamplesPerPixelHasAlphaIsPlanarColorSpaceNameBytesPerRowBitsPerPixel(
    null, n, n, 8, 4, true, false, $.NSDeviceRGBColorSpace, 0, 0);
  rep.size = $.NSMakeSize(n, n);
  var context = $.NSGraphicsContext.graphicsContextWithBitmapImageRep(rep);
  $.NSGraphicsContext.saveGraphicsState;
  $.NSGraphicsContext.setCurrentContext(context);
  // macOS's icon grid: an 824 px rounded square in the 1024 px canvas
  var shape = $.NSBezierPath.bezierPathWithRoundedRectXRadiusYRadius($.NSMakeRect(100, 100, 824, 824), 185, 185);
  $.NSGradient.alloc.initWithStartingColorEndingColor(colour(argv[1]), colour(argv[2])).drawInBezierPathAngle(shape, -90);
  var style = $.NSMutableParagraphStyle.alloc.init;
  style.setAlignment(1);   // NSTextAlignmentCenter on Apple silicon (iOS values; JXA names the Intel 2, right here)
  style.setLineBreakMode(0);   // NSLineBreakByWordWrapping
  var attributes = $.NSMutableDictionary.alloc.init;
  attributes.setObjectForKey($.NSFont.systemFontOfSizeWeight(118, $.NSFontWeightHeavy), $.NSFontAttributeName);
  attributes.setObjectForKey($.NSColor.whiteColor, $.NSForegroundColorAttributeName);
  attributes.setObjectForKey(style, $.NSParagraphStyleAttributeName);
  var text = $.NSString.alloc.initWithUTF8String(title);
  var box = $.NSMakeRect(150, 150, 724, 724);
  var used = text.boundingRectWithSizeOptionsAttributes($.NSMakeSize(724, 724), $.NSStringDrawingUsesLineFragmentOrigin, attributes);
  text.drawWithRectOptionsAttributes($.NSMakeRect(150, 150 + (724 - used.size.height) / 2, 724, used.size.height),
                                     $.NSStringDrawingUsesLineFragmentOrigin, attributes);
  context.flushGraphics;
  $.NSGraphicsContext.restoreGraphicsState;
  var data = rep.representationUsingTypeProperties($.NSBitmapImageFileTypePNG, $());
  if (!data.writeToFileAtomically(out, false)) throw new Error('cannot write ' + out);
  return '';
}
"""


def original_icon(spec, output):
    """build/AppIcon.icns from an original picture (assets/app-icon-original.json: title, two colours), no download."""
    source = json.loads(spec.read_text())
    title, colours = source['title'], source['colors']
    if not isinstance(title, str) or not title or len(colours) != 2:
        raise ValueError(f'{spec}: needs a title and two colours')
    receipt = output.with_suffix('.source.json')
    want = dict(original=dict(title=title, colors=colours))
    if output.is_file() and receipt.is_file() and json.loads(receipt.read_text()).get('original') == want['original']:
        return
    with tempfile.TemporaryDirectory() as tmp:
        script, picture = Path(tmp) / 'original_icon.js', Path(tmp) / 'icon.png'
        script.write_text(ORIGINAL_JS)
        subprocess.run(['/usr/bin/osascript', '-l', 'JavaScript', script, title, colours[0], colours[1], picture],
                       check=True, capture_output=True)
        write_icon(picture, output)
    receipt.write_text(json.dumps(want, indent=2) + '\n')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('game', type=Path, nargs='?')
    ap.add_argument('--keys', type=Path)
    ap.add_argument('--nup-lib', type=Path, help='the folder of the .nup reader (games/oot/third_party/nup); a .nup needs it')
    ap.add_argument('--original', type=Path, help='an original icon (title, two colours) for a dump without Control data')
    ap.add_argument('--title', default='0100f2c0115b6000')
    ap.add_argument('--output', type=Path, default=Path('build/AppIcon.icns'))
    a = ap.parse_args()
    if a.original:
        original_icon(a.original, a.output)
        return
    if a.game is None:
        ap.error('a game (or --original) is required')
    if a.game.suffix.lower() == '.nup':
        if a.nup_lib is None:
            ap.error(f'{a.game}: a .nup needs --nup-lib (the folder of the .nup reader, games/oot/third_party/nup)')
        icon = nup_icon(a.game, a.nup_lib)
        require(icon is not None, f'{a.game.name}: its package table carries no icon')
        with tempfile.TemporaryDirectory() as t:
            image = Path(t) / 'icon.jpg'
            image.write_bytes(icon)
            write_icon(image, a.output)
        print(f'{a.output}')
        return
    if a.keys is None:
        ap.error('--keys is required for a card image')
    keys = load_keys(a.keys)
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        image = t / 'control.romfs'
        offset, tickets = control_nca(a.game, keys, a.title)
        nca_romfs(Slice(a.game, offset), keys, image, tickets)
        entries = {e['path']: e for e in index_romfs(image)}
        icon = next((entries[f'icon_{lang}.dat'] for lang in LANGUAGES if f'icon_{lang}.dat' in entries), None)
        require(icon is not None, 'no icon in the control data')
        with image.open('rb') as f:
            (t / 'icon.jpg').write_bytes(read_at(f, icon['offset'], icon['size']))
        write_icon(t / 'icon.jpg', a.output)
    print(f'{a.output}')


if __name__ == '__main__':
    main()
