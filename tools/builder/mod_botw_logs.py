"""The rest of a BCML package's logs, merged into the player's own game files (user 2026-12-05: "做 2"): what mod_botw
leaves to this module. Our own code (MIT); what each log means follows BCML's mergers, read for their rules only.

- actorinfo.yml: actor info entries by the CRC32 of the actor's name, merged into Actor/ActorInfo.product.sbyml (a new
  actor added, a known one's fields replaced; of several mods the largest instSize);
- gamedata.yml / savedata.yml: game data flags added or removed by name (GameData/gamedata.ssarc, files of 4096 per
  kind) and save file entries by hash (GameData/savedataformat.ssarc, files of 8192), both inside Pack/Bootup.pack;
- eventinfo.yml: events replaced whole (Event/EventInfo.product.sbyml in Bootup.pack);
- mainstatic.yml: the main field's start positions and the like, by rounded position and name, "remove" taking one out
  (Map/MainField/Static.smubin in Bootup.pack);
- map.yml: map units' objects and rails added, changed or removed by HashId (a Static unit inside Pack/TitleBG.pack,
  a Dynamic one loose);
- shop.aamp: items added to or removed from a shop's tables (.bshop inside an actor pack);
- texts.json: messages replaced or added per language; every language of the app gets the package's nearest one (the
  same, the same language of another region, English, any), so a new item has a name whatever the game's language.

A later mod wins over an earlier one, as in BCML."""
import json
import math
from pathlib import Path
import zlib

from tools.builder import botw_byml as B, botw_formats as F, botw_msbt as M

HANDLED = {'actorinfo.yml', 'gamedata.yml', 'savedata.yml', 'eventinfo.yml', 'mainstatic.yml', 'map.yml',
           'shop.aamp', 'texts.json'}
ACTORINFO = ('Actor/ActorInfo.product.sbyml',)
BOOTUP, TITLEBG = 'Pack/Bootup.pack', 'Pack/TitleBG.pack'
GAMEDATA = (BOOTUP, 'GameData/gamedata.ssarc')
SAVEDATA = (BOOTUP, 'GameData/savedataformat.ssarc')
EVENTINFO = (BOOTUP, 'Event/EventInfo.product.sbyml')
MAINSTATIC = (BOOTUP, 'Map/MainField/Static.smubin')
GAMEDATA_CHUNK, SAVEDATA_CHUNK = 4096, 8192
SAVE_FILE = 'game_data.sav'
NEW_ALIGN = 8
SHOP_KEYS = ('ItemName', 'ItemNum', 'ItemAdjustPrice', 'ItemLookGetFlg', 'ItemAmount')
INT, STRING64 = 2, 8
MAX_ITEMS = 999


def merged(base, other, extend=False):
    """other written into base (a new dict): dicts merged all the way down, lists replaced (or extended)."""
    out = dict(base)
    for key, value in other.items():
        old = out.get(key)
        if isinstance(old, dict) and isinstance(value, dict):
            out[key] = merged(old, value, extend)
        elif extend and isinstance(old, list) and isinstance(value, list):
            out[key] = old + value
        else:
            out[key] = value
    return out


def _packed(raw, like):
    return F.yaz0_compress(raw, F.yaz0_alignment(like)) if like is not None and F.is_yaz0(like) else raw


def _tree(data):
    return B.byml_read(F.yaz0_decompress(data))


def _u32(n):
    return int(n) & 0xFFFFFFFF


# --- files inside archives --------------------------------------------------------------------------------------------

def read_nested(merge, chain):
    data = merge.current(chain[0])
    for name in chain[1:]:
        if data is None:
            return None
        data = F.sarc_read(F.yaz0_decompress(data)).files.get(name)
    return data


def _replace(container, rest, data):
    if not rest:
        return data
    archive = F.sarc_read(F.yaz0_decompress(container))
    files, align = dict(archive.files), dict(archive.align)
    files[rest[0]] = _replace(files.get(rest[0]), rest[1:], data)
    align.setdefault(rest[0], NEW_ALIGN)
    return _packed(F.sarc_write(F.Sarc(files, align, archive.big_endian)), container)


def put_nested(merge, chain, data):
    if len(chain) > 1 and merge.current(chain[0]) is None:
        raise F.FormatError(f'{chain[0]} is not in the game')
    merge.files[chain[0]] = _replace(merge.current(chain[0]), list(chain[1:]), data)


# --- the logs of every mod, in order ----------------------------------------------------------------------------------

class Logs:
    def __init__(self):
        self.actors, self.inst_sizes = {}, {}
        self.gamedata, self.save_add, self.save_del = {}, {}, set()
        self.events, self.mainstatic, self.maps = {}, {}, {}
        self.shops, self.texts = {}, {}
        self.dlc = False

    def add(self, logs):
        """The logs this module merges, read from a logs/ folder."""
        logs = Path(logs)

        def text(name):
            path = logs / name
            return path.read_text(encoding='utf-8-sig') if path.is_file() else ''

        if text('actorinfo.yml').strip():
            self.add_actors(B.byml_from_text(text('actorinfo.yml')))
        if text('gamedata.yml').strip():
            self.add_gamedata(B.byml_from_text(text('gamedata.yml')))
        if text('savedata.yml').strip():
            self.add_savedata(B.byml_from_text(text('savedata.yml')))
        if text('eventinfo.yml').strip():
            self.events.update(B.byml_from_text(text('eventinfo.yml')))
        if text('mainstatic.yml').strip():
            self.mainstatic = merged(self.mainstatic, B.byml_from_text(text('mainstatic.yml')), extend=True)
        if text('map.yml').strip():
            self.add_maps(B.byml_from_text(text('map.yml')))
        if (logs / 'shop.aamp').is_file() and (logs / 'shop.aamp').stat().st_size:
            self.add_shops(F.aamp_read((logs / 'shop.aamp').read_bytes()))
        if text('texts.json').strip():
            for lang, files in json.loads(text('texts.json')).items():
                mine = self.texts.setdefault(lang, {})
                for file, entries in files.items():
                    mine.setdefault(file, {}).update(entries)

    def add_actors(self, diff):
        for key, actor in diff.items():
            old = self.actors.get(key)
            self.actors[key] = merged(old, actor) if isinstance(old, dict) and isinstance(actor, dict) else actor
            if isinstance(actor, dict) and 'instSize' in actor:
                self.inst_sizes[key] = max(self.inst_sizes.get(key, 0), int(actor['instSize']))

    def add_gamedata(self, diff):
        for kind, change in diff.items():
            mine = self.gamedata.setdefault(kind, {'add': {}, 'del': set()})
            mine['add'].update(change.get('add') or {})
            mine['del'].update(change.get('del') or [])

    def add_savedata(self, diff):
        for entry in diff.get('add') or []:
            self.save_add.setdefault(int(entry['HashValue']), entry)
        self.save_del.update(int(h) for h in diff.get('del') or [])

    def add_maps(self, diff):
        for unit, parts in diff.items():
            mine = self.maps.setdefault(unit, {})
            for part, change in parts.items():
                have = mine.setdefault(part, {'add': [], 'del': set(), 'mod': {}})
                known = {_u32(e['HashId']) for e in have['add']}
                have['add'] += [e for e in change.get('add') or [] if _u32(e['HashId']) not in known]
                have['del'].update(_u32(h) for h in change.get('del') or [])
                have['mod'].update({_u32(k): v for k, v in (change.get('mod') or {}).items()})

    def add_shops(self, log):
        table = log.root.objects.get(F.name_hash('Filenames'))
        for param in (table.params.values() if table else ()):
            path = F.aamp_string(param)
            title, _, inner = path.partition('/romfs/')
            diff = log.root.lists.get(F.name_hash(path))
            if diff is None:
                continue
            if title != '01007EF00011E000':
                self.dlc = True
                continue
            self.shops.setdefault(tuple(inner.split('//')), []).append(diff)

    def empty(self):
        return not any((self.actors, self.gamedata, self.save_add, self.save_del, self.events, self.mainstatic,
                        self.maps, self.shops, self.texts))

    # --- into the game's files ----------------------------------------------------------------------------------------

    def apply(self, merge):
        """Everything merged into merge's files; the number of changes whose file the game does not have."""
        missing = 0
        steps = ((self.actors, self.apply_actors), (self.gamedata, self.apply_gamedata),
                 (self.save_add or self.save_del, self.apply_savedata), (self.events, self.apply_events),
                 (self.mainstatic, self.apply_mainstatic), (self.maps, self.apply_maps),
                 (self.shops, self.apply_shops), (self.texts, self.apply_texts))
        for wanted, step in steps:
            if wanted:
                missing += step(merge) or 0
        return missing

    def apply_actors(self, merge):
        data = read_nested(merge, ACTORINFO)
        if data is None:
            return len(self.actors)
        info = _tree(data)
        actors = {zlib.crc32(a['name'].encode()): a for a in info['Actors']}
        for key, diff in self.actors.items():
            h = int(key)
            actor = merged(actors[h], diff) if h in actors and isinstance(diff, dict) else diff
            if key in self.inst_sizes:
                actor = {**actor, 'instSize': self.inst_sizes[key]}
            actors[h] = actor
        order = sorted(actors)
        tree = {**info, 'Actors': [actors[h] for h in order],
                'Hashes': [h if h < 2**31 else B.U32(h) for h in order]}
        put_nested(merge, ACTORINFO, _packed(B.byml_write(tree, B.byml_big_endian(F.yaz0_decompress(data, 2))), data))

    def apply_gamedata(self, merge):
        data = read_nested(merge, GAMEDATA)
        if data is None:
            return len(self.gamedata)
        archive = F.sarc_read(F.yaz0_decompress(data))
        files, align = dict(archive.files), dict(archive.align)
        kinds = {}
        for name in sorted(files, key=_numbered):
            (kind, entries), = B.byml_read(files[name]).items()
            kinds.setdefault(kind, []).append((name, entries))
        for kind, change in self.gamedata.items():
            if kind not in kinds or not (change['add'] or change['del']):
                continue
            entries = {e['DataName']: e for _, chunk in kinds[kind] for e in chunk}
            entries.update(change['add'])
            for name in change['del']:
                entries.pop(name, None)
            for name, _ in kinds[kind]:
                files.pop(name)
            values = list(entries.values())
            for i in range(max(1, math.ceil(len(values) / GAMEDATA_CHUNK))):
                name = f'/{kind}_{i}.bgdata'
                files[name] = B.byml_write({kind: values[i * GAMEDATA_CHUNK:(i + 1) * GAMEDATA_CHUNK]})
                align.setdefault(name, NEW_ALIGN)
        out = F.sarc_write(F.Sarc(files, {n: align[n] for n in files}, archive.big_endian))
        put_nested(merge, GAMEDATA, _packed(out, data))

    def apply_savedata(self, merge):
        data = read_nested(merge, SAVEDATA)
        if data is None:
            return 1
        archive = F.sarc_read(F.yaz0_decompress(data))
        saves, others = [], []
        for name in sorted(archive.files, key=_numbered):
            tree = B.byml_read(archive.files[name])
            (saves if tree['file_list'][0].get('file_name') == SAVE_FILE else others).append(tree)
        if not saves:
            return 1
        entries = {int(e['HashValue']): e for tree in saves for e in tree['file_list'][1]}
        for h, entry in self.save_add.items():
            entries.setdefault(h, entry)
        for h in self.save_del:
            entries.pop(h, None)
        values = [entries[h] for h in sorted(entries)]
        head, info = saves[0]['file_list'][0], saves[0].get('save_info')
        files, align = {}, {}
        chunks = [values[i:i + SAVEDATA_CHUNK] for i in range(0, len(values), SAVEDATA_CHUNK)] or [[]]
        trees = [{'file_list': [head, chunk], **({'save_info': info} if info is not None else {})} for chunk in chunks]
        for i, tree in enumerate(trees + others):
            name = f'/saveformat_{i}.bgsvdata'
            files[name] = B.byml_write(tree)
            align[name] = archive.align.get(name, NEW_ALIGN)
        put_nested(merge, SAVEDATA, _packed(F.sarc_write(F.Sarc(files, align, archive.big_endian)), data))

    def apply_events(self, merge):
        data = read_nested(merge, EVENTINFO)
        if data is None:
            return len(self.events)
        tree = {**_tree(data), **self.events}
        put_nested(merge, EVENTINFO, _packed(B.byml_write(tree), data))

    def apply_mainstatic(self, merge):
        data = read_nested(merge, MAINSTATIC)
        if data is None:
            return len(self.mainstatic)
        tree = dict(_tree(data))
        for category, diff in self.mainstatic.items():
            if category not in tree:
                continue
            items = {_static_id(item): item for item in tree[category]}
            for key, change in diff.items():
                items[key] = merged(items[key], change, extend=True) if key in items else change
            tree[category] = [item for item in items.values() if 'remove' not in item]
        put_nested(merge, MAINSTATIC, _packed(B.byml_write(tree), data))

    def apply_maps(self, merge):
        missing = 0
        for unit, parts in self.maps.items():
            chain = _map_chain(unit)
            data = read_nested(merge, chain) if chain else None
            if data is None:
                missing += 1
                continue
            tree = dict(_tree(data))
            for part, change in parts.items():
                if isinstance(tree.get(part), list):
                    tree[part] = _map_entries(tree[part], change)
            put_nested(merge, chain, _packed(B.byml_write(tree), data))
        return missing

    def apply_shops(self, merge):
        missing = 0
        for chain, diffs in self.shops.items():
            data = read_nested(merge, chain)
            if data is None:
                missing += 1
                continue
            raw = F.yaz0_decompress(data)
            pio = F.aamp_read(raw)
            tables = _shop_tables(pio)
            for diff in diffs:
                tables = _shop_merged(tables, diff)
            out = F.aamp_write(F.Aamp(_shop_root(tables), pio.root_name, pio.kind, pio.pio_version))
            put_nested(merge, chain, _packed(out, data))
        return missing

    def apply_texts(self, merge):
        languages = sorted(p[len('Pack/Bootup_'):-len('.pack')] for p in merge.game.index
                           if p.startswith('Pack/Bootup_') and p.endswith('.pack') and len(p) == len('Pack/Bootup_XXxx.pack'))
        for lang in languages:
            source = nearest_language(lang, list(self.texts))
            if source is None:
                continue
            chain = (f'Pack/Bootup_{lang}.pack', f'Message/Msg_{lang}.product.ssarc')
            data = read_nested(merge, chain)
            if data is None:
                continue
            archive = F.sarc_read(F.yaz0_decompress(data))
            files, align = dict(archive.files), dict(archive.align)
            for file, entries in self.texts[source].items():
                name = file[:-len('.msyt')] + '.msbt' if file.endswith('.msyt') else file
                files[name] = _messages(files.get(name), entries)
                align.setdefault(name, NEW_ALIGN)
            put_nested(merge, chain, _packed(F.sarc_write(F.Sarc(files, align, archive.big_endian)), data))


def nearest_language(lang, have):
    """The package's language a language of the game takes its messages from: the same, the same language of another
    region (USfr for EUfr), English, any; None when the package has none."""
    if not have:
        return None
    if lang in have:
        return lang
    for options in ([l for l in have if l[2:] == lang[2:]], [l for l in have if l[2:] == 'en'], sorted(have)):
        if options:
            return sorted(options)[0]
    return None


def _numbered(name):
    stem = name.rsplit('.', 1)[0]
    base, _, number = stem.rpartition('_')
    return (base, int(number)) if number.isdigit() else (stem, -1)


def _static_id(item):
    """BCML's key of a main field entry: its rounded-up position and the first field whose name says name."""
    t = item.get('Translate') or {}
    position = ''.join(str(math.ceil(t.get(axis, 0.0))) for axis in ('X', 'Y', 'Z'))
    name = next((item[k] for k in sorted(item) if 'name' in k.lower()), '')
    return position + (name if isinstance(name, str) else str(name))


def _map_chain(unit):
    base, _, kind = unit.rpartition('_')
    if kind == 'Static':
        return (TITLEBG, f'Map/MainField/{base}/{unit}.smubin')
    if kind == 'Dynamic':
        return (f'Map/MainField/{base}/{unit}.smubin',)
    return None


def _map_entries(entries, change):
    stock = [_u32(e['HashId']) for e in entries]
    out, orphans = list(entries), []
    for h, entry in change['mod'].items():
        if h in stock:
            out[stock.index(h)] = entry
        else:
            orphans.append(entry)
    out = [e for e in out if _u32(e['HashId']) not in change['del']]
    out += [e for e in change['add'] + orphans if _u32(e['HashId']) not in stock]
    return sorted(out, key=lambda e: _u32(e['HashId']))


def _messages(data, entries):
    """A message file with entries (label -> msyt JSON) written in: the game's own messages kept."""
    if data is not None:
        msbt = M.msbt_read(data)
    else:
        with_attributes = any(e.get('attributes') is not None for e in entries.values())
        msbt = M.Msbt({}, groups=max(1, len(entries)), atr_size=4 if with_attributes else 0)
    out = dict(msbt.entries)
    for label, entry in entries.items():
        old = out.get(label)
        attributes = entry.get('attributes', old.attributes if old else None)
        out[label] = M.Entry(M.contents_text(entry.get('contents') or [], msbt.big_endian), attributes)
    return M.msbt_write(M.Msbt(out, msbt.groups, msbt.atr_size, msbt.big_endian, msbt.extra))


# --- shops ------------------------------------------------------------------------------------------------------------

def _int(n):
    return (INT, int(n).to_bytes(4, 'little', signed=True))


def _string64(text):
    return (STRING64, text.encode())


def _shop_tables(pio):
    """A shop file as {table name: {item name: {key: parameter}}}, in the file's order."""
    header = pio.root.objects.get(F.name_hash('Header'))
    if header is None:
        raise F.FormatError('shop: no Header')
    names = [F.aamp_string(p) for p in header.params.values() if p[0] in F.STRING_TYPES]
    numbers = {F.name_hash(f'ItemName{n:03d}'): n for n in range(1, MAX_ITEMS + 1)}
    tables = {}
    for table in names:
        obj = pio.root.objects.get(F.name_hash(table))
        items = {}
        for key, param in (obj.params.items() if obj else ()):
            if key in numbers and param[0] in F.STRING_TYPES:
                n = numbers[key]
                items[F.aamp_string(param)] = {k: obj.params[F.name_hash(f'{k}{n:03d}')] for k in SHOP_KEYS}
        tables[table] = items
    return tables


def _shop_merged(tables, diff):
    """A shop diff (Removals, then Additions; tables and items by name hash) applied: a new dict."""
    out = {table: dict(items) for table, items in tables.items()}
    by_hash = {F.name_hash(t): t for t in out}
    removals = diff.lists.get(F.name_hash('Removals'))
    for table_hash, plist in (removals.lists.items() if removals else ()):
        table = by_hash.get(table_hash)
        if table is not None:
            gone = set(plist.objects)
            out[table] = {name: item for name, item in out[table].items() if F.name_hash(name) not in gone}
    additions = diff.lists.get(F.name_hash('Additions'))
    if additions is None:
        return out
    names = additions.objects.get(F.name_hash('TableNames'))
    for param in (names.params.values() if names else ()):
        table = F.aamp_string(param)
        if table not in out:
            out[table] = {}
            by_hash[F.name_hash(table)] = table
    key_names = {F.name_hash(k): k for k in SHOP_KEYS}
    for table_hash, plist in additions.lists.items():
        table = by_hash.get(table_hash)
        if table is None:
            continue
        items = out[table]
        known = {F.name_hash(name): name for name in items}
        for item_hash, obj in plist.objects.items():
            params = {key_names[k]: v for k, v in obj.params.items() if k in key_names}
            name = known.get(item_hash) or (F.aamp_string(params['ItemName']) if 'ItemName' in params else None)
            if name is None:
                continue
            items[name] = {**items.get(name, {}), **params}
    return out


def _shop_root(tables):
    header = F.PObject({F.name_hash('TableNum'): _int(len(tables))})
    root = F.PList({}, {F.name_hash('Header'): header})
    for i, (table, items) in enumerate(tables.items(), 1):
        header.params[F.name_hash(f'Table{i:02d}')] = _string64(table)
        obj = F.PObject({F.name_hash('ColumnNum'): _int(len(items))})
        for j, item in enumerate(items.values(), 1):
            obj.params[F.name_hash(f'ItemSort{j:03d}')] = _int(j - 1)
            for key in SHOP_KEYS:
                if key not in item:
                    raise F.FormatError(f'shop: {table} item {j} has no {key}')
                obj.params[F.name_hash(f'{key}{j:03d}')] = item[key]
        root.objects[F.name_hash(table)] = obj
    return root
