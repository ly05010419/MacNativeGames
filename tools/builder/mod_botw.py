"""BCML packages (.bnp) and plain mods for Breath of the Wild, merged with the player's own game files (user 2026-12-05:
"旷野 也是同样要求", then "a": our own MIT merger, no BCML / UKMM). The model: no Tk. Formats: botw_formats.

A BCML package is a mod as BCML keeps it: 01007EF00011E000/romfs/ with only what differs from the game (a pack holds
only the files the mod changed, a pack whose only change is in a parameter file is left out), logs/ with the rest
(rstb.json: the resource sizes; deepmerge.aamp / aslist.aamp: the parameters the mod changes, per file inside packs), and
options/<folder>/ the same way for each optional part (info.json names them; the author's defaults are installed: every
"multi" option marked default, the first choice of a required "single" group). So it is merged here:

- every file of the mod over the game's (or an earlier mod's): an archive (SARC) present on both sides is merged file by
  file, all the way down, the game's files the mod left out kept (one that left nothing out stays byte for byte as it
  came); the flags and the save list, each one list cut into numbered files, entry by entry (botw_lists); anything else
  replaced;
- each parameter change written into the file it names (the game's when the mod left the file out);
- the resource size table: the game's own, with every changed resource's size the largest of the game's, the package's
  log, a plain mod's own table and the game's size scaled by how much the file grew; a size the log gives as 0 removes
  the entry (BCML's way for a size it could not compute), except for animation sequence lists (.bas, .baslist), which
  zeldamods.org says must keep one.

The other logs BCML writes (texts.json, actorinfo.yml, gamedata.yml, savedata.yml, eventinfo.yml, mainstatic.yml,
map.yml, shop.aamp) are merged by mod_botw_logs, after every mod's files; a log neither knows is refused: NotYet names
it. The DLC's part (01007EF00011F001) is left out: the app has no DLC. A plain mod (romfs/) is read the same way when added
(import_plain), so one made for 1.6.0 keeps 1.9.0's own files in the packs it replaces. Adding keeps the mod as it came in
source/; Apply merges the sources of every enabled mod together when there are several (romfs_sources), and merges a mod
again whose romfs/ was made by other rules than this code's (stale, as mod_tkmm's)."""
import hashlib
import json
import math
from pathlib import Path
import re
import shutil
import struct
import sys

from tools.builder import botw_formats as F, botw_layouts, botw_lists, mod_botw_logs

BOTW = re.compile(r'^(botw\d{3}|bw2)$')
GAME_TITLE, DLC_TITLE = '01007EF00011E000', '01007EF00011F001'
SOURCE, CHOSEN, APPLY = 'source', 'options.json', '.botw-apply'
MERGED_BY = '.botw-merged-by'       # <library>/<mod>/.botw-merged-by: rules_sha256 of the code that made its romfs/
RULES = ('mod_botw.py', 'mod_botw_logs.py', 'botw_lists.py', 'botw_layouts.py', 'botw_formats.py', 'botw_byml.py', 'botw_msbt.py')
RSTB_PATH = 'System/Resource/ResourceSizeTable.product.srsizetable'
MERGED_LOGS = {'packs.json', 'rstb.json', 'deepmerge.aamp', 'aslist.aamp'} | mod_botw_logs.HANDLED
KEEP_SIZE = ('.bas', '.baslist')
MAX_DEPTH = 3
# Breath of the Wild NS2 (bw2) Upgrade Pack (aocup:, AOC index 3) files that Switch 1 mods must never replace:
# Pack/Bootup_Graphics.pack holds all 10 NVN2 shader archives (.sbfsha) and 3 Nin_Ounce_NVN2 system archives.
PROTECTED_NS2_SEGMENTS = frozenset({'.nrr', '.nro'})
PROTECTED_NS2_PATHS = frozenset({'pack/bootup_graphics.pack', 'system/aocupgradeversion.txt', 'system/version.txt'})
PROTECTED_NS2_SUFFIXES = ('.nro', '.snro', '.nrr', '.snrr', '.sharcb', '.sbfsha', '.bfsha', '.bnsh', '.sharc')
SARC_SUFFIXES = ('.pack', '.sarc', '.ssarc', '.blarc', '.sblarc', '.bactorpack', '.sbactorpack', '.beventpack', '.sbeventpack', '.sbmapopen')
YAZ0_SUFFIXES = ('.szs', '.sbfres', '.sbitemico')
ZSTD_MAGIC = b'\x28\xb5\x2f\xfd'
MAX_NS2_NODES = 65536
MAX_NS2_DECOMPRESSED = 512 << 20


def is_protected_ns2(path):
    norm = path.replace('\\', '/').lower()
    if not norm or norm in PROTECTED_NS2_PATHS or 'nin_ounce_nvn2' in norm:
        return True
    if any(seg in PROTECTED_NS2_SEGMENTS for seg in norm.split('/')):
        return True
    return norm.endswith(PROTECTED_NS2_SUFFIXES)


def _unpack_ns2_payload(path, data, budget):
    """Unpack Yaz0/SARC payloads on bw2 with cumulative budget enforcement and fail-closed archive validation."""
    low = path.lower()
    need_sarc = low.endswith(SARC_SUFFIXES)
    need_yaz0 = low.endswith(YAZ0_SUFFIXES)
    raw = data
    if F.is_yaz0(data):
        try:
            unpacked_size = F.yaz0_size(data)
            if unpacked_size > MAX_NS2_DECOMPRESSED or budget[1] + unpacked_size > MAX_NS2_DECOMPRESSED:
                raise MergeFailed(f'{path}: archive exceeds decompression budget')
            budget[1] += unpacked_size
            raw = F.yaz0_decompress(data)
        except F.FormatError as e:
            raise MergeFailed(f'{path}: unreadable Yaz0 archive ({e})') from None
    elif need_yaz0 and not F.is_sarc(data):
        if low.endswith('.sbfres') and len(data) >= 8 and data[:4] == ZSTD_MAGIC:
            return None
        raise MergeFailed(f'{path}: corrupt or unrecognized archive asset')
    if F.is_sarc(raw) or need_sarc:
        try:
            return F.sarc_read(raw)
        except F.FormatError as e:
            raise MergeFailed(f'{path}: unreadable SARC archive ({e})') from None
    return None


def _check_ns2_archive(path, data, depth=0, budget=None):
    """Recursively inspect Yaz0/SARC mod payloads on bw2, failing closed on corrupt archives, protected members, or budget exhaustion."""
    if depth > 8:
        raise MergeFailed(f'{path}: archive nested too deeply')
    if budget is None:
        budget = [0, 0]
    sarc = _unpack_ns2_payload(path, data, budget)
    if sarc is None:
        return
    for member, mdata in sarc.files.items():
        budget[0] += 1
        if budget[0] > MAX_NS2_NODES:
            raise MergeFailed(f'{path}: archive exceeds inspection node budget')
        if is_protected_ns2(member):
            raise MergeFailed(f'{path}: archive contains protected NS2 file {member}')
        _check_ns2_archive(f'{path}//{member}', mdata, depth + 1, budget)


def _check_ns2_diff(path, new_data, old_data, depth=0, budget=None):
    """Recursively verify every added or modified file/SARC member on bw2 after all merges and log edits,
    rejecting any protected NS2 path while preserving unmodified original pack members."""
    if old_data is not None and new_data == old_data:
        return
    if depth > 8:
        raise MergeFailed(f'{path}: archive nested too deeply')
    if depth == 0 and is_protected_ns2(path):
        raise MergeFailed(f'{path}: protected NS2 file cannot be added or modified')
    if budget is None:
        budget = [0, 0]
    new_sarc = _unpack_ns2_payload(path, new_data, budget)
    if new_sarc is None:
        return
    if old_data is not None and _sarc_pair(old_data, new_data):
        old_files = F.sarc_read(F.yaz0_decompress(old_data)).files
    else:
        old_files = {}
    for member, mdata in new_sarc.files.items():
        budget[0] += 1
        if budget[0] > MAX_NS2_NODES:
            raise MergeFailed(f'{path}: archive exceeds inspection node budget')
        prev = old_files.get(member)
        if prev is not None and mdata == prev:
            continue
        if is_protected_ns2(member):
            raise MergeFailed(f'{path}: archive adds or modifies protected NS2 file {member}')
        _check_ns2_diff(f'{path}//{member}', mdata, prev, depth + 1, budget)


def _check_aoc3_config(app, version, idx_path, img_path):
    """When build/game-data/<version>/aoc-config.txt exists in the app bundle, verify AOC3 presence, exact image size,
    and exact index SHA-256 so a mismatched or truncated Upgrade Pack pair fails closed."""
    cfg_path = Path(app) / 'Contents/Resources/totk/build/game-data' / version / 'aoc-config.txt'
    if not cfg_path.is_file():
        return
    kv = {}
    try:
        for line in cfg_path.read_text(encoding='utf-8').splitlines():
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            parts = line.split(None, 1)
            if len(parts) != 2:
                raise ValueError('malformed aoc-config.txt line')
            kv[parts[0]] = parts[1].strip()
        mask = int(kv['AOC_PRESENT_MASK'], 0)
        want_size = int(kv['AOC3_IMAGE_SIZE'], 0)
        want_idx_sha = kv['AOC3_INDEX_SHA256']
        want_img_sha = kv['AOC3_IMAGE_SHA256']
    except (OSError, KeyError, ValueError) as e:
        raise MergeFailed(f'the Upgrade Pack (aoc/3) config cannot be read ({e})') from None
    if not ((mask >> 2) & 1):
        raise MergeFailed('aoc-config.txt does not list Upgrade Pack (aoc/3)')
    if not re.fullmatch(r'[0-9a-f]{64}', want_idx_sha) or not re.fullmatch(r'[0-9a-f]{64}', want_img_sha):
        raise MergeFailed('aoc-config.txt has invalid AOC3 SHA-256 record')
    actual_size = img_path.stat().st_size
    if actual_size != want_size:
        raise MergeFailed(f'the Upgrade Pack (aoc/3) image size ({actual_size}) does not match aoc-config.txt ({want_size})')
    actual_idx_sha = hashlib.sha256(idx_path.read_bytes()).hexdigest()
    if actual_idx_sha != want_idx_sha:
        raise MergeFailed('the Upgrade Pack (aoc/3) index does not match aoc-config.txt')


class MergeFailed(RuntimeError):
    pass


class NotYet(MergeFailed):
    """The package also changes what is not merged here yet; the log's name (texts.json...) is the message."""


def supported(version):
    return bool(BOTW.match(version))


# --- what the player picked ------------------------------------------------------------------------------------------

def is_package(folder):
    folder = Path(folder)
    return (folder / 'info.json').is_file() and any((folder / n).is_dir() for n in (GAME_TITLE, DLC_TITLE, 'logs', 'options'))


def package_root(source):
    """The BCML package folder in what the player picked (itself or up to MAX_DEPTH levels down), or None."""
    if not Path(source).is_dir():
        return None
    frontier = [(Path(source), 0)]
    while frontier:
        folder, depth = frontier.pop(0)
        if is_package(folder):
            return folder
        if depth < MAX_DEPTH:
            frontier += [(c, depth + 1) for c in sorted(folder.iterdir()) if c.is_dir() and not c.is_symlink()
                         and c.name != '__MACOSX']
    return None


def packages_in(source):
    """The .bnp files in a folder, up to MAX_DEPTH levels down."""
    if not Path(source).is_dir():
        return []
    found, frontier = [], [(Path(source), 0)]
    while frontier:
        folder, depth = frontier.pop(0)
        for child in sorted(folder.iterdir()):
            if child.is_symlink() or child.name == '__MACOSX':
                continue
            if child.is_file() and child.suffix.lower() == '.bnp':
                found.append(child)
            elif child.is_dir() and depth < MAX_DEPTH:
                frontier.append((child, depth + 1))
    return found


def _info(root):
    try:
        info = json.loads((root / 'info.json').read_text(encoding='utf-8-sig'))
    except (OSError, ValueError) as e:
        raise MergeFailed(f'its info.json cannot be read ({e})') from None
    if str(info.get('platform', 'switch')).lower() not in ('switch', 'nx'):
        raise MergeFailed('it is made for the Wii U version')
    return info


def default_options(info):
    """The option folders the author's defaults choose."""
    options = info.get('options') or {}
    chosen = [o['folder'] for o in options.get('multi') or [] if o.get('default') and o.get('folder')]
    for group in options.get('single') or []:
        choices = [o['folder'] for o in group.get('options') or [] if o.get('folder')]
        if group.get('required') and choices:
            chosen.append(choices[0])
    return chosen


def parts(source):
    """(romfs folder or None, logs folder or None, has the DLC's part) of a mod's source: a package and its chosen options
    in order, or a plain mod's romfs/."""
    source = Path(source)
    if not is_package(source):
        return [(source / 'romfs', None, False)]
    chosen = json.loads((source / CHOSEN).read_text()) if (source / CHOSEN).is_file() else default_options(_info(source))
    found = []
    for part in [source] + [source / 'options' / name for name in chosen]:
        romfs, logs = part / GAME_TITLE / 'romfs', part / 'logs'
        found.append((romfs if romfs.is_dir() else None, logs if logs.is_dir() else None, (part / DLC_TITLE).is_dir()))
    return found


# --- the game's files ------------------------------------------------------------------------------------------------

class Game:
    """The app's RomFS (its own replacements first, then bw2's aocup: Upgrade Pack over conorig:), read in place."""
    def __init__(self, repo, app, version):
        from tools.builder import mod_tkmm, mod_tools
        try:
            folder, image = mod_tkmm.romfs_of(repo, app, version)
        except mod_tkmm.MergeFailed as e:
            raise MergeFailed(str(e)) from None
        manifest_tool = mod_tools.tools(repo, version)[0]
        self.version = version
        try:
            self.index = manifest_tool.read_index(folder / 'runtime-index.bin', image_size=image.stat().st_size)
        except (OSError, ValueError, struct.error) as e:
            raise MergeFailed(f'the app RomFS index cannot be read ({e})') from None
        self.replaced = manifest_tool.app_overlays(Path(app), version)
        self.image = image
        self.aocup_index, self.aocup_image = {}, None
        if version == 'bw2':
            aocup = folder.parent / 'aoc/3'
            idx_path, img_path = aocup / 'runtime-index.bin', aocup / 'romfs.bin'
            if not idx_path.is_file() or not img_path.is_file() or idx_path.stat().st_size == 0 or img_path.stat().st_size == 0:
                raise MergeFailed('the app has no complete Upgrade Pack (aoc/3) to merge with')
            _check_aoc3_config(app, version, idx_path, img_path)
            try:
                self.aocup_index = manifest_tool.read_index(idx_path, image_size=img_path.stat().st_size)
            except (OSError, ValueError, struct.error) as e:
                raise MergeFailed(f'the Upgrade Pack (aoc/3) index cannot be read ({e})') from None
            if RSTB_PATH not in self.aocup_index:
                raise MergeFailed('the Upgrade Pack (aoc/3) has no resource size table')
            self.aocup_image = img_path
            rstb_off, rstb_sz = self.aocup_index[RSTB_PATH]
            try:
                F.rstb_read(self._read_slice(img_path, rstb_off, rstb_sz, RSTB_PATH))
            except F.FormatError as e:
                raise MergeFailed(f'the Upgrade Pack (aoc/3) resource size table is corrupt ({e})') from None

    def _read_slice(self, image_path, offset, size, path):
        try:
            with open(image_path, 'rb') as f:
                f.seek(offset)
                data = f.read(size)
        except OSError as e:
            raise MergeFailed(f'{path}: image read failed ({e})') from None
        if len(data) != size:
            raise MergeFailed(f'{path}: truncated image read ({len(data)} of {size} bytes)')
        return data

    def read(self, path):
        if path in self.replaced:
            return Path(self.replaced[path]).read_bytes()
        if path in self.aocup_index:
            offset, size = self.aocup_index[path]
            return self._read_slice(self.aocup_image, offset, size, path)
        if path not in self.index:
            return None
        offset, size = self.index[path]
        return self._read_slice(self.image, offset, size, path)


def _sarc_pair(old, new):
    peek = 0x10
    return F.is_sarc(F.yaz0_decompress(old, peek)) and F.is_sarc(F.yaz0_decompress(new, peek))


def _packed(raw, like):
    return F.yaz0_compress(raw, F.yaz0_alignment(like)) if F.is_yaz0(like) else raw


def _file_by_file(a, b):
    files, align = dict(a.files), dict(a.align)
    for name, data in b.files.items():
        files[name] = merge_file(files.get(name), data)
        align[name] = max(align.get(name, 4), b.align[name])
    files, screens = botw_layouts.whole(a.files, files)
    if screens:
        print(f'botw: made for another version, the game\'s own used: {", ".join(screens)}', file=sys.stderr)
    return F.Sarc(files, {name: align[name] for name in files}, a.big_endian)


def merge_file(old, new):
    """new over old: two archives merged file by file (old's files new leaves out kept), the two lists that are cut into
    numbered files entry by entry (botw_lists), anything else new. An archive that leaves nothing of old's out is new's
    own bytes, compressed as it came (ours is stored: a pack of 32 MB came out as 78)."""
    if old is None or not _sarc_pair(old, new):
        return new
    a, b = F.sarc_read(F.yaz0_decompress(old)), F.sarc_read(F.yaz0_decompress(new))
    both = botw_lists.merged(a, b) or _file_by_file(a, b)
    if both.files == b.files and (F.is_yaz0(old), a.big_endian) == (F.is_yaz0(new), b.big_endian):
        return new
    return _packed(F.sarc_write(both), old if F.is_yaz0(old) else new)


def merge_params(base, diff):
    """diff's lists, objects and parameters written into base (a new PList)."""
    out = F.PList(dict(base.lists), dict(base.objects))
    for key, plist in diff.lists.items():
        out.lists[key] = merge_params(out.lists[key], plist) if key in out.lists else plist
    for key, obj in diff.objects.items():
        out.objects[key] = F.PObject({**out.objects[key].params, **obj.params}) if key in out.objects else obj
    return out


def _edit(data, edits):
    """edits ([names inside, parameter diff]) applied to data: an AAMP file, or an archive down to one."""
    raw = F.yaz0_decompress(data)
    if all(not chain for chain, _ in edits):
        pio = F.aamp_read(raw)
        root = pio.root
        for _, diff in edits:
            root = merge_params(root, diff)
        return _packed(F.aamp_write(F.Aamp(root, pio.root_name, pio.kind, pio.pio_version)), data), 0
    archive, missing, groups = F.sarc_read(raw), 0, {}
    for chain, diff in edits:
        groups.setdefault(chain[0], []).append((chain[1:], diff))
    files = dict(archive.files)
    for name, sub in groups.items():
        if name not in files:
            missing += len(sub)
            continue
        files[name], lost = _edit(files[name], sub)
        missing += lost
    return _packed(F.sarc_write(F.Sarc(files, archive.align, archive.big_endian)), data), missing


# --- the merge -------------------------------------------------------------------------------------------------------

class Merge:
    def __init__(self, game):
        self.game, self.files, self.logged, self.tables = game, {}, {}, []
        self.missing, self.dlc = 0, False
        self.logs = mod_botw_logs.Logs()

    def current(self, path):
        return self.files[path] if path in self.files else self.game.read(path)

    def add_romfs(self, romfs):
        for file in sorted(p for p in Path(romfs).rglob('*') if p.is_file() and not p.is_symlink()):
            path, data = file.relative_to(romfs).as_posix(), file.read_bytes()
            if self.game.version == 'bw2' and is_protected_ns2(path):
                print(f'botw2: skipping protected NS2 file {path}', file=sys.stderr)
                continue
            if path == RSTB_PATH:                           # a mod's own table: its sizes, never the table
                try:
                    self.tables.append(F.rstb_read(data))
                except F.FormatError:
                    pass                                    # a Wii U table some Switch packages carry: no Switch sizes
                continue
            if self.game.version == 'bw2':
                _check_ns2_archive(path, data)
            self.files[path] = merge_file(self.current(path), data)

    def add_logs(self, logs):
        for log in sorted(p for p in Path(logs).iterdir() if p.is_file()):
            if log.name in MERGED_LOGS:
                continue
            if log.stat().st_size and log.read_bytes().strip() not in (b'{}', b''):
                raise NotYet(log.name)
        self.logs.add(logs)
        if (logs / 'rstb.json').is_file():
            for path, size in json.loads((logs / 'rstb.json').read_text()).items():
                self.logged.setdefault(path, []).append(int(size))
        for name in ('deepmerge.aamp', 'aslist.aamp'):
            if (logs / name).is_file():
                self.add_params(F.aamp_read((logs / name).read_bytes()))

    def add_params(self, log):
        table = log.root.objects.get(F.name_hash('FileTable'))
        edits = {}
        for param in (table.params.values() if table else ()):
            path = F.aamp_string(param)
            diff = log.root.lists.get(F.name_hash(path))
            title, _, inner = path.partition('/romfs/')
            if diff is None:
                continue
            if title != GAME_TITLE:
                self.dlc = True
                continue
            chain = inner.split('//')
            if self.game.version == 'bw2' and any(is_protected_ns2(part) for part in chain):
                raise MergeFailed(f'{inner}: parameter edit targets protected NS2 file')
            edits.setdefault(chain[0], []).append((chain[1:], diff))
        for top, sub in edits.items():
            if self.game.version == 'bw2' and is_protected_ns2(top):
                print(f'botw2: skipping protected NS2 file {top}', file=sys.stderr)
                continue
            data = self.current(top)
            if data is None:
                self.missing += len(sub)
                continue
            self.files[top], lost = _edit(data, sub)
            self.missing += lost

    def sizes(self):
        """(canonical path, new size, the game's size or None) of every resource the merge changed, at any depth."""
        out = []

        def walk(path, new, old):
            if old is not None and new == old:
                return
            out.append((F.canonical(path, new), F.yaz0_size(new), None if old is None else F.yaz0_size(old)))
            if F.is_sarc(F.yaz0_decompress(new, 0x10)):
                inner = F.sarc_read(F.yaz0_decompress(new)).files
                before = F.sarc_read(F.yaz0_decompress(old)).files if old is not None and _sarc_pair(old, new) else {}
                for name, data in inner.items():
                    walk(name, data, before.get(name))

        for path, data in self.files.items():
            walk(path, data, self.game.read(path))
        return out

    def table(self):
        """The game's resource size table with this merge's sizes, or None when no size changes (or the game has none)."""
        own = self.game.read(RSTB_PATH)
        if own is None:
            return None
        table, changed = F.rstb_read(own), False
        for path, new, old in self.sizes():
            game = table.get(path)
            logged = self.logged.get(path, [])
            if logged and not any(logged) and not path.endswith(KEEP_SIZE) and game is not None:
                table.delete(path)
                changed = True
                continue
            grown = math.ceil(game * new / old) if game and old and new > old else 0
            size = max([game or 0, grown, *logged, *[t.get(path) or 0 for t in self.tables]])
            if size and size != game:
                table.set(path, size)
                changed = True
        return table if changed else None

    def finish(self):
        """The logs every mod brought, merged into the files (once, after all the mods' files)."""
        self.missing += self.logs.apply(self)
        self.dlc |= self.logs.dlc
        if self.game.version == 'bw2':
            for path, data in self.files.items():
                _check_ns2_diff(path, data, self.game.read(path))

    def write(self, out):
        out = Path(out)
        written = 0
        for path, data in self.files.items():
            if data == self.game.read(path):
                continue                                    # the game's own bytes: nothing to load
            target = out / 'romfs' / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            written += 1
        table = self.table()
        if table is not None:
            target = out / 'romfs' / RSTB_PATH
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(_packed(F.rstb_write(table), self.game.read(RSTB_PATH)))
        return {'files': written, 'size_table': table is not None, 'missing': self.missing, 'dlc': self.dlc}


def merge(repo, app, version, sources, out):
    """The mods' sources merged with the game's files (a later one wins) into the new folder out; a summary (dict)."""
    out = Path(out)
    shutil.rmtree(out, ignore_errors=True)
    try:
        job = Merge(Game(repo, app, version))
        for source in sources:
            for romfs, logs, dlc in parts(source):
                job.dlc |= dlc
                if romfs:
                    job.add_romfs(romfs)
                if logs:
                    job.add_logs(logs)
        job.finish()
        summary = job.write(out)
    except (F.FormatError, struct.error, UnicodeDecodeError) as e:
        shutil.rmtree(out, ignore_errors=True)
        raise MergeFailed(str(e)) from None
    except BaseException:
        shutil.rmtree(out, ignore_errors=True)
        raise
    return summary


# --- the library ------------------------------------------------------------------------------------------------------

def rules_sha256():
    """The SHA-256 of the code a merge rests on (RULES)."""
    here = Path(__file__).resolve().parent
    return hashlib.sha256(b''.join((here / name).read_bytes() for name in RULES)).hexdigest()


def stamp(mod_folder):
    """Records that this code made the mod's romfs/."""
    (Path(mod_folder) / MERGED_BY).write_text(rules_sha256() + '\n')


def stale(mod_folder, version):
    """Whether a merged mod's romfs/ was made by other rules than this code's (or before that was recorded): Apply merges
    it again (refresh), and until then the page says the mods are not applied (mod_applied). 2026-12-23: a mod added
    under the old rules stopped the game at every start, and nothing but adding it again would have mended it."""
    recorded = Path(mod_folder) / MERGED_BY
    return supported(version) and (Path(mod_folder) / SOURCE).is_dir() and (
        not recorded.is_file() or recorded.read_text().strip() != rules_sha256())


def refresh(repo, app, version, library, enabled):
    """Each enabled mod that is stale, merged again from its source/, its romfs/ replaced; one that fails now keeps the
    romfs/ it has (said on stderr). The ids made again."""
    made = []
    for mod_id in enabled:
        folder, scratch = library.path(mod_id), library.root / f'{APPLY}-{mod_id}'
        if not stale(folder, version):
            continue
        try:
            merge(repo, app, version, [folder / SOURCE], scratch)
        except MergeFailed as e:
            if version == 'bw2':
                raise
            print(f'botw: {mod_id} kept as it was merged before: {e}', file=sys.stderr)
            continue
        old = folder / 'romfs.old'
        shutil.rmtree(old, ignore_errors=True)
        if (folder / 'romfs').is_dir():
            (folder / 'romfs').rename(old)
        _take(scratch, folder)
        shutil.rmtree(old, ignore_errors=True)
        made.append(mod_id)
    return made


def import_package(repo, app, version, mod_folder, root, scratch):
    """A BCML package added: kept as it came in source/ (with the options chosen), romfs/ its merge with the game's
    files. Its notes."""
    mod_folder, scratch = Path(mod_folder), Path(scratch)
    info = _info(root)
    shutil.copytree(root, mod_folder / SOURCE, symlinks=True)
    chosen = default_options(info)
    (mod_folder / SOURCE / CHOSEN).write_text(json.dumps(chosen) + '\n')
    summary = merge(repo, app, version, [mod_folder / SOURCE], scratch)
    _take(scratch, mod_folder)
    notes = ['bnp_merged']
    if (info.get('options') or {}).get('multi') or (info.get('options') or {}).get('single'):
        notes.append('bnp_options')
    if summary['dlc']:
        notes.append('dlc_skipped')
    return notes


def import_plain(repo, app, version, mod_folder, scratch):
    """A plain mod's romfs/ merged with the game's files (its old packs keep this version's other files, its sizes go
    into this version's table); the folder as it came moves to source/romfs. 'botw_imported', or on MergeFailed
    'botw_not_imported' with the mod put back as it came."""
    mod_folder = Path(mod_folder)
    romfs, source = mod_folder / 'romfs', mod_folder / SOURCE
    source.mkdir()
    romfs.rename(source / 'romfs')
    try:
        merge(repo, app, version, [source], scratch)
    except MergeFailed as e:
        (source / 'romfs').rename(romfs)
        source.rmdir()
        if version == 'bw2':
            raise
        print(f'botw: {mod_folder.name} used as it came: {e}', file=sys.stderr)
        return 'botw_not_imported'
    _take(scratch, mod_folder)
    return 'botw_imported'


def _take(scratch, mod_folder):
    if (Path(scratch) / 'romfs').is_dir():
        (Path(scratch) / 'romfs').rename(Path(mod_folder) / 'romfs')
    else:
        (Path(mod_folder) / 'romfs').mkdir()                # nothing differed from the game's files
    shutil.rmtree(scratch, ignore_errors=True)
    stamp(mod_folder)


def romfs_sources(repo, app, version, library, enabled):
    """The romfs/ folders Apply composes, in order: each enabled mod's own, except that two or more mods with a source/
    are merged together once, into <library>/.botw-apply, which stands where the last of them is. A mod other rules
    merged is merged again first (refresh). On bw2, always merge enabled mods against the current Upgrade Pack (aoc/3)
    so single-source or pre-existing mods never bypass AOC3 RSTB/SARC checks."""
    refresh(repo, app, version, library, enabled)
    if version == 'bw2':
        sources = [library.path(m) / SOURCE if (library.path(m) / SOURCE).is_dir() else library.path(m)
                   for m in enabled]
        together = library.root / APPLY
        merge(repo, app, version, sources, together)
        if not (together / 'romfs').is_dir():
            (together / 'romfs').mkdir(parents=True)
        return [together / 'romfs']
    merged = [m for m in enabled if (library.path(m) / SOURCE).is_dir()]
    if len(merged) < 2:
        return [library.path(m) / 'romfs' for m in enabled]
    together = library.root / APPLY
    merge(repo, app, version, [library.path(m) / SOURCE for m in merged], together)
    if not (together / 'romfs').is_dir():
        (together / 'romfs').mkdir(parents=True)
    return [together / 'romfs' if m == merged[-1] else library.path(m) / 'romfs' for m in enabled if m not in merged[:-1]]
