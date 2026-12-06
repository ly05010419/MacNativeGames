"""Which of the game's outfits a mod changes, in the player's words (2026-12-05, the 角色替换 page: a playable-character
mod showed "in use" and the player still saw Link, since it changes only the 初始之勇者 set; user: "1 做" — each row says
what to wear). The model: no Tk, no game data in the repository.

A mod's armor pieces come from its paths: Model/<set>.<piece>.bfres.mc (a piece may end in a variant, _A or _B) and
Pack/Actor/<piece>.pack.zs. Their names are the game's own: <piece>_Name in ActorMsg/PouchContent.msbt of the player's
game text (Mals/<language>.Product.<n>.sarc.zs, read from the app's RomFS like clarity_mod; Chinese when MNG_LANG says
so). wear() makes the page's line: "穿上：初始之勇者（帽子 / 服 / 裤子）", a few of many ("…等 25 件"), or '' when the mod
changes no armor piece the game names.

A mod may add armor the game does not have (2026-12-06, Nayru Water Dress: Armor_WDO, bought from Beedle; the player
saw Link unchanged and asked why): those pieces are named by the mod's own text (mod_names: its Mals of the job's
language, which tkmm_merge gives every language, MngMals.cs), and the line says they are new and have to be got first:
"新衣服：Nayru（Gerudo Crown / Water Dress / Water Leggings），先在游戏里买到或拿到再穿上"."""
import os
from pathlib import Path
import re
import struct

from tools.builder import clarity_mod

SHOWN = 3                                       # names on the line before "等 N 件"
PIECE = re.compile(r'^(Armor_[A-Za-z0-9]+_[A-Za-z0-9_]+?)(?:_[A-Z])?$')


def pieces(mod_root):
    """The armor piece actor names a mod's romfs/ changes, sorted (Armor_230_Head, Armor_Royal3_Upper ...)."""
    found, root = set(), Path(mod_root)
    for path in (p for p in root.rglob('*') if p.is_file()) if root.is_dir() else ():
        rel = path.relative_to(root).as_posix()
        if rel.startswith('Model/') and rel.count('.') >= 2:
            name = path.name.split('.')[1]
        elif rel.startswith('Pack/Actor/') and path.name.endswith('.pack.zs'):
            name = path.name[:-len('.pack.zs')]
        else:
            continue
        match = PIECE.match(name)
        if match:
            found.add(match.group(1))
    return sorted(found)


def msbt(data):
    """{label: text} of an MSBT (LBL1 labels, TXT2 texts in UTF-16LE, the text up to its first control or end)."""
    if data[:8] != b'MsgStdBn':
        raise ValueError('not an MSBT')
    sections, off, labels, texts = struct.unpack_from('<H', data, 0x0e)[0], 0x20, {}, []
    for _ in range(sections):
        magic, size = data[off:off + 4], struct.unpack_from('<I', data, off + 4)[0]
        body = data[off + 16:off + 16 + size]
        if magic == b'LBL1':
            for i in range(struct.unpack_from('<I', body, 0)[0]):
                count, at = struct.unpack_from('<II', body, 4 + i * 8)
                for _ in range(count):
                    length = body[at]
                    labels[body[at + 1:at + 1 + length].decode('ascii', 'replace')] = struct.unpack_from('<I', body, at + 1 + length)[0]
                    at += 1 + length + 4
        elif magic == b'TXT2':
            count = struct.unpack_from('<I', body, 0)[0]
            starts = [struct.unpack_from('<I', body, 4 + i * 4)[0] for i in range(count)] + [size]
            texts = [body[starts[i]:starts[i + 1]].decode('utf-16-le', 'replace').split('\x00')[0].split('\x0e')[0]
                     for i in range(count)]
        off = (off + 16 + size + 15) & ~15
    return {label: texts[i] for label, i in labels.items() if i < len(texts)}


def _language():
    return 'CNzh' if os.environ.get('MNG_LANG', '').startswith('zh') else 'USen'


def _pouch_names(data):
    """{piece: its name} of a decompressed Mals SARC's ActorMsg/PouchContent.msbt ({} without one)."""
    members = clarity_mod.sarc_members(data)
    if 'ActorMsg/PouchContent.msbt' not in members:
        return {}
    start, end = members['ActorMsg/PouchContent.msbt']
    return {label[:-len('_Name')]: value for label, value in msbt(bytes(data[start:end])).items() if label.endswith('_Name')}


def text_reader(repo, app, version):
    """(the game's Mals file of the job's language or None, a decompressor of Mals files with the game's dictionaries)."""
    language = _language()
    manifest_tool, _ = clarity_mod.mod_tools.tools(repo, version)
    index = manifest_tool.read_index(clarity_mod.mod_tools.app_index(app, version))
    text = next((p for p in sorted(index) if p.startswith(f'Mals/{language}.Product.') and p.endswith('.sarc.zs')), None)
    if text is None:                                        # a game without text of that language: nothing named
        return None, lambda data: None
    files = clarity_mod.read_game_files(repo, app, version, ['Pack/ZsDic.pack.zs', text])
    zstd, dictionaries = clarity_mod._zstd(), list(clarity_mod.dictionaries(files['Pack/ZsDic.pack.zs']).values())

    def decompress(data):
        for dictionary in dictionaries:
            try:
                return zstd.decompress(data, zstd_dict=dictionary)
            except Exception:                               # the next dictionary
                continue
        return None
    return files[text], decompress


def names(repo, app, version, reader=None):
    """{piece: its name} from the player's game text in the job's language."""
    text, decompress = reader or text_reader(repo, app, version)
    data = decompress(text) if text else None
    return _pouch_names(data) if data else {}


def mod_names(mod_root, decompress):
    """{piece: its name} from a mod's own text in the job's language (romfs/Mals/<language>.Product.*.sarc.zs)."""
    folder = Path(mod_root) / 'Mals'
    found = sorted(folder.glob(f'{_language()}.Product.*.sarc.zs')) if folder.is_dir() else []
    data = decompress(found[-1].read_bytes()) if found else None
    try:
        return _pouch_names(data) if data else {}
    except (clarity_mod.ClarityError, ValueError, struct.error, IndexError):   # not a text archive the game reads
        return {}


def _listed(found, named, chinese):
    """Named pieces as the page lists them: a shared start once ("初始之勇者（帽子 / 服 / 裤子）"), or a few of many."""
    order = {'Head': 0, 'Upper': 1, 'Lower': 2}            # as the game lists a set: head, body, legs
    found = sorted(found, key=lambda p: (p.rsplit('_', 1)[0], order.get(p.rsplit('_', 1)[-1], 3), p))
    shown = list(dict.fromkeys(named[p] for p in found if named.get(p)))   # pieces of one name said once (Zonai Link)
    if not shown:
        return ''
    head = os.path.commonprefix(shown) if len(shown) > 1 else ''
    if len(shown) <= SHOWN and len(head.strip()) >= 2 and all(len(s) > len(head) for s in shown):
        rest = [s[len(head):].strip() for s in shown]
        return f'{head.strip()}（{" / ".join(rest)}）' if chinese else f'{head.strip()} ({" / ".join(rest)})'
    listed = ('、' if chinese else ', ').join(shown[:SHOWN])
    if len(shown) > SHOWN:
        listed += f' 等 {len(shown)} 件' if chinese else f' and {len(shown) - SHOWN} more'
    return listed


def wear(found, named, chinese, own=None):
    """The page's line for a mod's pieces: those the game names ("穿上：…"), and those only the mod's own text names,
    new armor ("新衣服：…，先在游戏里买到或拿到再穿上"); '' when it has neither."""
    worn = _listed(found, named, chinese)
    new = _listed([p for p in found if not named.get(p)], own or {}, chinese)
    parts = [(f'穿上：{worn}' if chinese else f'Wear: {worn}')] if worn else []
    if new:
        parts.append(f'新衣服：{new}，先在游戏里买到或拿到再穿上' if chinese else f'New armor: {new}; get it in the game first, then wear it')
    return ' · '.join(parts)
