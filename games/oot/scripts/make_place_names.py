#!/usr/bin/env python3
"""The game's own Chinese names for the 瞬移 page (user 2026-12-08: "瞬移 要支持中文"), made from the player's own RomFS
when the App is packaged, beside the VR item icons (games/oot/build.py package_app).

The page's areas and spots are Fast Travel's English (games/oot/runtime/oot_warp_places.h). In Chinese the page writes
them from our own templates (games/oot/runtime/oot_warp_zh.h), whose proper nouns are keys such as {L:KokiriForest} or
{P:Item_Stone_Forest_Name}: the place, item, song and character names the game itself shows, so the page says what the
game says. This takes exactly those names from the Simplified Chinese messages (Mals/CNzh.Product.110.sarc.zs):
  L:<label>  LocationMsg/Location.msbt   (the label is the area's GameBancParam name without _Child / _Adult)
  P:<label>  ActorMsg/PouchContent.msbt  (medallions, spiritual stones, songs)
  N:<label>  ActorMsg/Npc.msbt
  E:<label>  ActorMsg/Enemy.msbt
and writes extracted/oot/place-names.json {"format": 1, "names": {key: name}}. A name the game lacks, or one with a
control code in it, is left out, and the page writes that area or spot in English (warp_page.h). Generated game content
stays out of the checkout: only the keys are in the repository.

usage: make_place_names.py --romfs <work>/extracted/oot/romfs --output <file>
"""
import argparse
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_vr_rig import RomFS  # noqa: E402
from model_names import msbt_strings, sarc_files  # noqa: E402

MESSAGES = 'Mals/CNzh.Product.110.sarc.zs'
FILES = {'L': 'LocationMsg/Location.msbt', 'P': 'ActorMsg/PouchContent.msbt', 'N': 'ActorMsg/Npc.msbt',
         'E': 'ActorMsg/Enemy.msbt'}
RUNTIME = Path(__file__).resolve().parents[1] / 'runtime'
TEMPLATES = RUNTIME / 'oot_warp_zh.h'
PLACES = RUNTIME / 'oot_warp_places.h'
KEY = re.compile(r'\{([LPNE]:[A-Za-z0-9_]+)\}')
AREA = re.compile(r'^\s*\{"([A-Za-z0-9_]+)", "[^"]*", [01], \d+, \d+\},', re.M)   # oot_warp_areas: banc, title, adult, first, count
EXCEPTION = re.compile(r'^\s*\{"([A-Za-z0-9]+)", "[^"]*\{L:', re.M)               # oot_warp_area_zh's own templates


def area_place(banc):
    """The place an area is named after: its GameBancParam name without _Child / _Adult (warp_page.h does the same)"""
    return re.sub(r'_(Child|Adult)$', '', banc)


def wanted_keys(templates=TEMPLATES, places=PLACES):
    """Every {key} the page's Chinese templates use, and L:<place> of each area without a template of its own"""
    text = Path(templates).read_text()
    own = set(EXCEPTION.findall(text.split('oot_warp_area_zh')[-1]))
    areas = {'L:' + area_place(b) for b in AREA.findall(Path(places).read_text()) if area_place(b) not in own}
    return sorted(set(KEY.findall(text)) | areas)


def names_from(archive, keys):
    """{key: name} of the keys the archive's message files have, plain text only"""
    members = sarc_files(archive)
    tables = {}
    out = {}
    for key in keys:
        kind, label = key.split(':', 1)
        if kind not in tables:
            data = members.get(FILES[kind])
            tables[kind] = msbt_strings(data) if data else {}
        name = tables[kind].get(label, '').strip()
        if name and not any(ord(c) < 0x20 or c == '�' for c in name):
            out[key] = name
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--romfs', required=True)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    keys = wanted_keys()
    with RomFS(args.romfs) as romfs:
        if MESSAGES not in romfs.files:
            print(f'   瞬移: the game has no {MESSAGES}: the page stays in English', flush=True)
            return 1
        names = names_from(romfs.unpack(MESSAGES), keys)
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps({'format': 1, 'names': names}, ensure_ascii=False, indent=1, sort_keys=True) + '\n')
    missing = [k for k in keys if k not in names]
    print(f'   瞬移: {len(names)} of {len(keys)} Chinese names from the game'
          + (f' (not in it: {", ".join(missing)})' if missing else ''), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
