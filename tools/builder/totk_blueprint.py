"""Blueprints (.cai) into Tears of the Kingdom's Autobuild history, for the 蓝图 page (user 2026-12-05: "设置里支持 导入cai
文件，我要导入我做的 cai文件"). Our own MIT code; the save layout is totk_save.py's.

A blueprint (CombinedActorInfo, magic "CmbAct") is 6688 bytes in the history. Files come in three sizes: 6688 (the history
form), 6712 (that plus the preview camera's position and target, 2 x 3 floats: the savegame editors' export) and 7840 (the
game's own schematics, Game/BluePrint/CombinedActorInfo/*.cai, whose first 6688 bytes are the same form). Inside: u8
version 2 at 0x8, u8 parts (<= 21) at 0x9, u8 bonds (<= 21) at 0xA; 21 part records of 0x118 bytes from 0xC, the actor
name at +0x98 (128 bytes, NUL-ended); the bounding box (6 floats) at 0x1800.

The history is 30 entries of the save's AutoBuilder.Draft.Content (names checked against the save's hashes):
  progress.sav  CombinedActorInfo (BinaryArray) the blueprint; Index (IntArray) 0 = newest, -1 = unused;
                CameraPos, CameraAt (Vector3Array) the preview camera; IsFavorite (BoolArray); 121274663 (BoolArray,
                name unknown, false in every entry seen); 1388727046 (Int) a running count, +1 per new entry.
  direct_file_save_related.sav  1079518842 (IntArray) the entry's picture number (profile/cache/0/icon/Draft_<n>.png,
                shared by every slot: a number that has a picture shows that picture), 2982606130 (BoolArray) in use.

An import goes into the newest slot (the one whose caption.sav was written last: the title's 继续 and the restart's
autoload load it; nothing here writes caption.sav, so the order stays). A free entry is used and every other entry gets
one older; when all 30 are in use, the entry the player picked is replaced (by default the oldest that is not a
favourite) and only the entries newer than it get one older. The new entry gets a picture number no slot uses and no
cached picture has, so the game draws its own. Before writing, the slot's two files are copied to the backup folder; they
are written through a temporary file and a rename, read back, and every item but the ones above must be unchanged."""
from dataclasses import dataclass, field
import hashlib
import math
import os
from pathlib import Path
import re
import shutil
import struct
import time
import zlib

from tools.builder.totk_save import Save, SaveError, changed_items, name_hash

MAGIC = b'CmbAct'
SIZE, CAMERA_SIZE, SCHEMATIC_SIZE = 6688, 6712, 7840
MAX_PARTS = 21
PART, PART_START, NAME_AT = 0x118, 0xC, 0x98
BOX_AT = 0x1800
ENTRIES = 30

BLOB = name_hash('AutoBuilder.Draft.Content.CombinedActorInfo')
ORDER = name_hash('AutoBuilder.Draft.Content.Index')
CAMERA_POS = name_hash('AutoBuilder.Draft.Content.CameraPos')
CAMERA_AT = name_hash('AutoBuilder.Draft.Content.CameraAt')
FAVORITE = name_hash('AutoBuilder.Draft.Content.IsFavorite')
FLAG_B = 121274663
COUNTER = 1388727046
PICTURE = 1079518842
IN_USE = 2982606130
# caption.sav's save time (names unknown; values matched to the save times): year, month, day, hour, minute, second
SAVED_AT = (2551292919, 3755491539, 3175543941, 603182942, 663043063, 1592069101)
PROGRESS_ITEMS = (BLOB, ORDER, CAMERA_POS, CAMERA_AT, FAVORITE, FLAG_B, COUNTER)
DIRECT_ITEMS = (PICTURE, IN_USE)
# The preview camera of a 3.05 m blueprint in a save of this Mac (slot_02 entry 0): used, scaled to the blueprint's size,
# when the file brings none and the history has no entry to take one from.
REFERENCE_CAMERA = ((0.0, 26.23, 46.83), (0.0, 23.49, 41.93), 3.05)
SLOT = re.compile(r'^slot_\d\d$')
UID = re.compile(r'^[0-9a-f]{32}$')
PICTURE_FILE = re.compile(r'^Draft_(\d+)\.png$')


class BlueprintError(ValueError):
    """A file that is not a blueprint, a save that cannot take it, or a write that did not check out."""


@dataclass(frozen=True)
class Blueprint:
    blob: bytes                       # the 6688-byte history form
    camera: tuple = None              # (position, target) when the file brings one

    @property
    def parts(self):
        return [self.blob[PART_START + PART * i + NAME_AT:PART_START + PART * i + NAME_AT + 128].split(b'\0')[0]
                .decode('ascii', 'replace') for i in range(self.blob[9])]

    @property
    def bonds(self):
        return self.blob[10]

    @property
    def radius(self):
        box = struct.unpack_from('<6f', self.blob, BOX_AT)
        return math.dist(box[:3], box[3:]) / 2

    def summary(self):
        counts = {}
        for name in self.parts:
            counts[name] = counts.get(name, 0) + 1
        return {'parts': len(self.parts), 'bonds': self.bonds, 'size_m': round(self.radius * 2, 2),
                'actors': [{'actor': a, 'count': n} for a, n in counts.items()]}


def parse_blueprint(data):
    """A blueprint from a file's bytes (6688, 6712 or 7840 bytes), checked."""
    data = bytes(data)
    if data[:6] != MAGIC:
        raise BlueprintError('not a blueprint (a .cai file starts with CmbAct)')
    if len(data) not in (SIZE, CAMERA_SIZE, SCHEMATIC_SIZE):
        raise BlueprintError(f'a blueprint is {SIZE}, {CAMERA_SIZE} or {SCHEMATIC_SIZE} bytes, this one {len(data)}')
    blob = data[:SIZE]
    if blob[8] != 2 or not 1 <= blob[9] <= MAX_PARTS or blob[10] > MAX_PARTS:
        raise BlueprintError(f'not a blueprint this game builds (version {blob[8]}, {blob[9]} parts, {blob[10]} bonds)')
    camera = None
    if len(data) == CAMERA_SIZE:
        values = struct.unpack_from('<6f', data, SIZE)
        camera = (values[:3], values[3:])
    found = Blueprint(blob, camera)
    if any(not name or not name.isprintable() for name in found.parts):
        raise BlueprintError('a part of this blueprint has no actor name')
    if not all(math.isfinite(v) for v in struct.unpack_from('<6f', blob, BOX_AT)):
        raise BlueprintError('the blueprint\'s size is not a number')
    return found


def read_blueprint(path):
    path = Path(path)
    try:
        return parse_blueprint(path.read_bytes())
    except OSError as e:
        raise BlueprintError(f'{path.name}: {e.strerror or e}') from None


def blueprint_files(folder):
    """The .cai files in a folder, newest first: {name, path, mtime, and the summary or the error}."""
    folder = Path(folder)
    out = []
    for path in sorted(folder.glob('*.cai') if folder.is_dir() else (), key=lambda p: p.stat().st_mtime, reverse=True):
        row = {'name': path.name, 'path': str(path), 'mtime': path.stat().st_mtime}
        try:
            row.update(read_blueprint(path).summary())
        except BlueprintError as e:
            row['error'] = str(e)
        out.append(row)
    return out


# --- the save
def account_dir(profile):
    """profile/save/<user>: the user users.txt marks with * (the one the game plays as: '*<uid>\\t<name>'), else the
    only one."""
    saves = Path(profile) / 'save'
    try:
        lines = (Path(profile) / 'users.txt').read_text(errors='replace').splitlines()
    except OSError:
        lines = []
    named = next((line[1:].split('\t')[0].strip().lower() for line in lines if line.startswith('*')), '')
    if named and (saves / named).is_dir():
        return saves / named
    users = [p for p in saves.iterdir() if UID.match(p.name) and p.is_dir()] if saves.is_dir() else []
    if len(users) != 1:
        raise BlueprintError(f'{saves}: {len(users)} user folders, cannot tell whose save to use')
    return users[0]


def saved_at(slot):
    """When the game saved a slot, from its caption.sav: (year, month, day, hour, minute, second), or None. The game
    writes the time with every save (checked on this Mac's six slots against the files' times, 2026-12-05)."""
    try:
        caption = Save.read((Path(slot) / 'caption.sav').read_bytes())
        return tuple(caption.inline(h) for h in SAVED_AT)
    except (OSError, SaveError):
        return None


def slots(account):
    """The slots with a save, newest first: by the time in caption.sav, which the game's 继续 loads by, else the time
    progress.sav was written."""
    found = [p for p in Path(account).iterdir() if SLOT.match(p.name) and (p / 'progress.sav').is_file()
             and (p / 'direct_file_save_related.sav').is_file()]

    def written(p):
        when = saved_at(p)
        return (1, when, 0) if when else (0, (), (p / 'progress.sav').stat().st_mtime_ns)
    return sorted(found, key=written, reverse=True)


@dataclass(frozen=True)
class Slot:
    path: Path
    progress: Save
    direct: Save

    @classmethod
    def open(cls, path):
        path = Path(path)
        try:
            progress = Save.read((path / 'progress.sav').read_bytes())
            direct = Save.read((path / 'direct_file_save_related.sav').read_bytes())
            for h in PROGRESS_ITEMS:
                progress.item(h)
            for h in DIRECT_ITEMS:
                direct.item(h)
        except (OSError, SaveError) as e:
            raise BlueprintError(f'{path.name}: {e}') from None
        if len(progress.array(BLOB)) != ENTRIES:
            raise BlueprintError(f'{path.name}: the Autobuild history has {len(progress.array(BLOB))} entries, not {ENTRIES}')
        return cls(path, progress, direct)

    def history(self, icons=None):
        """Every entry: {index, order (0 newest, -1 unused), favorite, picture, and the summary when it holds one, with
        sha256 (of its 6688 bytes: what the sharing site knows it by) and, given the account's icons folder,
        picture_file (the game's own picture of it, when there is one)}."""
        blobs, order = self.progress.array(BLOB), places(self.progress.array(ORDER))
        favorite, picture = self.progress.array(FAVORITE), self.direct.array(PICTURE)
        out = []
        for i in range(ENTRIES):
            row = {'index': i, 'order': order[i], 'favorite': favorite[i], 'picture': picture[i]}
            if order[i] >= 0 and blobs[i][:6] == MAGIC:
                try:
                    row.update(parse_blueprint(blobs[i]).summary())
                    row['sha256'] = hashlib.sha256(blobs[i]).hexdigest()
                except BlueprintError as e:
                    row['error'] = str(e)
                found = picture_file(icons, picture[i]) if icons else None
                if found:
                    row['picture_file'] = str(found)
            out.append(row)
        return out

    def entry(self, index):
        """The blueprint the entry holds (a used, readable one), else BlueprintError."""
        if not (isinstance(index, int) and not isinstance(index, bool) and 0 <= index < ENTRIES):
            raise BlueprintError(f'the Autobuild history has entries 0 to {ENTRIES - 1}, not {index!r}')
        if self.progress.array(ORDER)[index] < 0:
            raise BlueprintError(f'entry {index} of the Autobuild history is empty')
        return parse_blueprint(self.progress.array(BLOB)[index])

    def free(self):
        return free_entry(self.progress.array(ORDER))

    def default_replace(self):
        return oldest_plain(places(self.progress.array(ORDER)), self.progress.array(FAVORITE))


# The import's rules on the history's arrays, shared by the save (plan_import) and the running game (totk_blueprint_live).
def places(order):
    """Every entry's place in the history, 0 the newest, -1 unused. The game's own are 0, 1, 2 ...; a player's history had
    one 0 and 999 in the others (issue 2634: shown as "第 1000 个" each, and no import went through): entries with the same
    number follow one another as they lie in the array."""
    used = sorted((value, i) for i, value in enumerate(order) if value >= 0)
    place = {i: at for at, (_, i) in enumerate(used)}
    return [place.get(i, -1) for i in range(len(order))]


def free_entry(order):
    """The first unused entry, or None."""
    return next((i for i in range(ENTRIES) if order[i] < 0), None)


def oldest_plain(order, favorite):
    """The oldest entry that is not a favourite (the page's default when the history is full), else the oldest."""
    used = [i for i in range(ENTRIES) if order[i] >= 0]
    plain = [i for i in used if not favorite[i]] or used
    return max(plain, key=lambda i: order[i]) if plain else None


def choose_entry(order, favorite, replace=None):
    """(index, replacing, newest): in place of entry `replace` keeping its place, else a free entry, else in place of the
    oldest that is not a favourite; newest: the import becomes entry 0 of the order."""
    if replace is not None:
        if isinstance(replace, bool) or not isinstance(replace, int) or not 0 <= replace < ENTRIES:
            raise BlueprintError(f'the entry to replace must be 0 to {ENTRIES - 1}')
        if order[replace] < 0:
            raise BlueprintError(f'entry {replace} is empty: nothing to replace')
        return replace, True, False
    free = free_entry(order)
    if free is not None:
        return free, False, True
    return oldest_plain(order, favorite), True, True


def order_after(order, index, newest):
    """The order with entry `index` as the newest (the ones newer than it one older), or unchanged."""
    if not newest:
        return list(order)
    older_than = order[index] if order[index] >= 0 else None
    return [0 if i == index else value + 1 if value >= 0 and (older_than is None or value < older_than) else value
            for i, value in enumerate(order)]


def camera_from(blueprint, order, camera_pos, camera_at, blobs):
    """The file's camera, else the newest entry's scaled to this blueprint's size, else the reference one scaled."""
    if blueprint.camera:
        return blueprint.camera
    newest = next((i for i in range(ENTRIES) if order[i] == 0), None)
    if newest is not None:
        try:
            pos, at, radius = camera_pos[newest], camera_at[newest], parse_blueprint(blobs[newest]).radius
        except BlueprintError:
            pos, at, radius = REFERENCE_CAMERA
    else:
        pos, at, radius = REFERENCE_CAMERA
    scale = blueprint.radius / radius if radius > 0 and blueprint.radius > 0 else 1.0
    return tuple(v * scale for v in pos), tuple(v * scale for v in at)


def next_picture(counter, taken):
    """A picture number no slot uses and no cached picture has (the game draws its own for it), from the counter on."""
    picture = max(counter, max(taken, default=-1) + 1)
    while picture in taken:
        picture += 1
    return picture


def icons_of(profile):
    """The game's picture cache of the profile (cache storage 0, shared by every slot)."""
    return Path(profile) / 'cache/0/icon'


def picture_file(icons, number):
    """The game's picture number `number` in the icons folder, when it is there (Draft_002.png; 3 digits at least) and
    the game drew something in it: it also writes empty ones (2026-12-06, Draft_007.png of a 1-part entry: 320 x 180,
    every pixel 0), which the 蓝图 page shows as no picture and never shares."""
    if not isinstance(number, int) or number < 0:
        return None
    path = Path(icons) / f'Draft_{number:03d}.png'
    return path if path.is_file() and drawn(path) else None


def drawn(path):
    """Whether a PNG has a pixel that is not 0: its pixel data (after zlib) is not all zero bytes. All zero bytes are
    rows with no filter and every pixel 0 (transparent black), whatever the colour type. False when it is not a PNG."""
    try:
        data = Path(path).read_bytes()
        if data[:8] != b'\x89PNG\r\n\x1a\n':
            return False
        at, pixels = 8, zlib.decompressobj()
        while at + 8 <= len(data):
            size, kind = struct.unpack_from('>I4s', data, at)
            if kind == b'IDAT':
                chunk = pixels.decompress(data[at + 8:at + 8 + size])
                if chunk.count(0) != len(chunk):
                    return True
            elif kind == b'IEND':
                break
            at += 12 + size
        return False
    except (OSError, zlib.error, struct.error):
        return False


def pictures_in_use(account, icons):
    """Picture numbers any slot of the account uses, and the ones with a cached picture."""
    used = set()
    for path in slots(account):
        try:
            used |= {n for n in Save.read((path / 'direct_file_save_related.sav').read_bytes()).array(PICTURE) if n >= 0}
        except (OSError, SaveError):
            continue
    cached = {int(m.group(1)) for p in (Path(icons).iterdir() if Path(icons).is_dir() else ())
              if (m := PICTURE_FILE.match(p.name))}
    return used | cached


def camera_for(slot, blueprint):
    """camera_from on the slot's history."""
    progress = slot.progress
    return camera_from(blueprint, progress.array(ORDER), progress.array(CAMERA_POS), progress.array(CAMERA_AT),
                       progress.array(BLOB))


@dataclass(frozen=True)
class Plan:
    slot: Slot
    index: int
    replaced: dict                     # the entry replaced, or None when a free one is used
    picture: int
    progress: Save
    direct: Save
    changed: tuple = field(default=())


def plan_import(account, slot, blueprint, replace=None, icons=None):
    """The slot's two saves with the blueprint in the history, checked, not written. replace: the entry it takes the place
    of, keeping that entry's place in the history (the 蓝图 page's 导入到 第 N 个; user 2026-12-06: "用户可以选择 导入都哪里
    比如第一个蓝图"). None: a free entry, else the oldest that is not a favourite, and it becomes the newest."""
    stored = slot.progress.array(ORDER)
    order = places(stored)
    index, replacing, newest = choose_entry(order, slot.progress.array(FAVORITE), replace)
    replaced = slot.history()[index] if replacing else None
    taken = pictures_in_use(account, icons or Path(account).parent.parent / 'cache/0/icon')
    picture = next_picture(slot.progress.inline(COUNTER), taken)
    position, target = camera_for(slot, blueprint)

    progress = slot.progress.with_binary(BLOB, index, blueprint.blob)
    for i, (old, new) in enumerate(zip(stored, order_after(order, index, newest))):
        if old != new:
            progress = progress.with_element(ORDER, i, new)
    progress = (progress.with_element(CAMERA_POS, index, position)
                .with_element(CAMERA_AT, index, target).with_element(FAVORITE, index, False)
                .with_element(FLAG_B, index, False).with_inline(COUNTER, slot.progress.inline(COUNTER) + 1))
    direct = slot.direct.with_element(PICTURE, index, picture).with_element(IN_USE, index, True)

    if progress.array(BLOB)[index] != blueprint.blob:
        raise BlueprintError('the new entry does not read back')
    if sorted(v for v in progress.array(ORDER) if v >= 0) != list(range(sum(v >= 0 for v in progress.array(ORDER)))):
        raise BlueprintError('the history\'s order is not 0, 1, 2 ... after the import')
    changed = tuple(changed_items(slot.progress, progress)) + tuple(changed_items(slot.direct, direct))
    stray = set(changed) - set(PROGRESS_ITEMS) - set(DIRECT_ITEMS)
    if stray:
        raise BlueprintError(f'the import would change other items of the save: {sorted(stray)}')
    return Plan(slot, index, replaced, picture, progress, direct, changed)


def _replace_file(path, data):
    """Through a temporary file and a rename: a hard link to the old file keeps the old bytes."""
    tmp = path.with_name(path.name + '.blueprint-tmp')
    tmp.write_bytes(data)
    os.replace(tmp, path)


def write_plan(plan, backups):
    """Back the slot's two files up into backups/<time>/<slot>, write the plan, read it back. Returns the backup folder."""
    stamp = time.strftime('blueprint-%Y%m%d-%H%M%S')
    for n in range(1, 1000):                                                         # two imports in one second: -2, -3 ...
        folder = Path(backups) / (stamp if n == 1 else f'{stamp}-{n}') / plan.slot.path.name
        try:
            folder.mkdir(parents=True, exist_ok=False)
            break
        except FileExistsError:
            continue
    else:
        raise BlueprintError(f'no free backup folder for {stamp}')
    names = ('progress.sav', 'direct_file_save_related.sav')
    for name in names:
        shutil.copy2(plan.slot.path / name, folder / name)
    _replace_file(plan.slot.path / 'progress.sav', plan.progress.buf)
    _replace_file(plan.slot.path / 'direct_file_save_related.sav', plan.direct.buf)
    again = Slot.open(plan.slot.path)
    if again.progress.buf != plan.progress.buf or again.direct.buf != plan.direct.buf:
        raise BlueprintError(f'the save does not read back as written: the backup is in {folder}')
    return folder


def newest_slot(profile):
    account = account_dir(profile)
    found = slots(account)
    if not found:
        raise BlueprintError('there is no save yet: save in the game first')
    return account, Slot.open(found[0])
