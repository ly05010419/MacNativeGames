"""Breath of the Wild's two lists that are cut into numbered files, both inside Pack/Bootup.pack: the flags
(GameData/gamedata.ssarc, *.bgdata, one kind a file) and what its save files hold (GameData/savedataformat.ssarc,
*.bgsvdata). Merged entry by entry: flags by name, save entries by hash.

The game reads the first 32 files of each archive, in the archive's order, and leaves the rest out without a word (1.9.0
main+0x112bf40 and main+0x115acf4: cmp #0x1f; b.hi). Its own flags are 27 files. A mod manager writes the whole list
again, cut at other places and under other names (every true / false flag in bool_data_N, none in revival_bool_data_N), so
the two merged file by file were 36: four were never read, the save list named a flag none of the others had, and the game
stopped at every start (website crash reports 1448-1482, 2026-12-23: the numbers in their memory are exactly that merge's).

Our own code (MIT); the names and the cuts are the game's own."""
from tools.builder import botw_byml as B, botw_formats as F

FILES_READ = 32
FLAGS_A_FILE, SAVES_A_FILE = 4096, 8192
FLAGS, SAVES = '.bgdata', '.bgsvdata'
SAVE_FILE = 'game_data.sav'
NEW_ALIGN = 8


def _holds(archive, suffix):
    return bool(archive.files) and all(name.endswith(suffix) for name in archive.files)


def _numbered(name):
    stem = name.rsplit('.', 1)[0]
    base, _, number = stem.rpartition('_')
    return (base, int(number)) if number.isdigit() else (stem, -1)


def _written(archive, files):
    if len(files) > FILES_READ:
        raise F.FormatError(f'{len(files)} files of one list, more than the {FILES_READ} the game reads')
    return F.Sarc(files, {n: archive.align.get(n, NEW_ALIGN) for n in files}, archive.big_endian)


def _cut(rows, size):
    return [rows[i:i + size] for i in range(0, len(rows), size)] or [[]]


# --- the flags --------------------------------------------------------------------------------------------------------

def read_flags(archive):
    """{kind: {flag's name: entry}} of a flag archive, a kind's files put together in their numbers' order."""
    kinds = {}
    for name in sorted(archive.files, key=_numbered):
        for kind, entries in B.byml_read(archive.files[name]).items():
            kinds.setdefault(kind, {}).update((e['DataName'], e) for e in entries)
    return kinds


def with_flags(archive, changed):
    """archive with the changed kinds ({kind: {name: entry}}) written again; every other kind keeps its files (the game's
    hold one kind each; when one holds several, every kind is written again)."""
    held = {n: set(B.byml_read(d)) for n, d in archive.files.items()}
    if any(len(kinds) > 1 for kinds in held.values()):
        changed = {**read_flags(archive), **changed}
    files = {n: d for n, d in archive.files.items() if not held[n] & set(changed)}
    for kind, entries in changed.items():
        for i, rows in enumerate(_cut(list(entries.values()), FLAGS_A_FILE)):
            files[f'/{kind}_{i}{FLAGS}'] = B.byml_write({kind: rows})
    return _written(archive, files)


def _merged_flags(old, new):
    game, mod = read_flags(old), read_flags(new)
    both = {kind: {**game.get(kind, {}), **mod.get(kind, {})} for kind in [*game, *(k for k in mod if k not in game)]}
    if both == mod and len(new.files) <= FILES_READ:
        return new
    return with_flags(old, {kind: entries for kind, entries in both.items() if entries != game.get(kind)})


# --- what the save files hold -----------------------------------------------------------------------------------------

def read_saves(archive):
    """{save file's name: (its first tree, {hash: entry})} of a save list, in its files' order."""
    saves = {}
    for name in sorted(archive.files, key=_numbered):
        tree = B.byml_read(archive.files[name])
        head, entries = tree['file_list'][:2]
        saves.setdefault(head.get('file_name'), (tree, {}))[1].update((int(e['HashValue']), e) for e in entries)
    return saves


def with_saves(archive, saves):
    """A save list with these entries: game_data.sav's sorted by hash in files of 8192, then the other save files'."""
    files = {}
    for name, (tree, entries) in sorted(saves.items(), key=lambda item: item[0] != SAVE_FILE):
        rows = [entries[h] for h in sorted(entries)] if name == SAVE_FILE else list(entries.values())
        for chunk in _cut(rows, SAVES_A_FILE):
            files[f'/saveformat_{len(files)}{SAVES}'] = B.byml_write({**tree, 'file_list': [tree['file_list'][0], chunk]})
    return _written(archive, files)


def _merged_saves(old, new):
    game, mod = read_saves(old), read_saves(new)
    both = {name: (game.get(name, mod.get(name))[0], {**game.get(name, (None, {}))[1], **mod.get(name, (None, {}))[1]})
            for name in [*game, *(n for n in mod if n not in game)]}
    if {n: e for n, (_, e) in both.items()} == {n: e for n, (_, e) in mod.items()} and len(new.files) <= FILES_READ:
        return new
    return with_saves(old, both)


def merged(old, new):
    """The archive (F.Sarc) of old's list with new's entries over it, or None when they are not one of the two lists.
    new itself when it lacks nothing of old's."""
    for suffix, merge in ((FLAGS, _merged_flags), (SAVES, _merged_saves)):
        if _holds(old, suffix) and _holds(new, suffix):
            return merge(old, new)
    return None
