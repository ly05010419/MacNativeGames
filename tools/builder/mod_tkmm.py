"""TKMM packages (.tkcl) for Tears of the Kingdom (user 2026-12-04: "1 用方案1 在玩家mac上生成"). The model: no Tk.

A .tkcl holds a mod as changes to the game's files (TKMM's changelogs), not the files themselves, so it is merged with the
player's own game files by TKMM's own merger: tools/tkmm/prebuilt/macos-arm64/tkmm_merge (TkSharp, MIT; tools/tkmm), which
reads the app's RomFS image in place and writes an ordinary mod folder (romfs/, exefs/ only for a package with code
patches). The table it needs of which pack holds which file is made from the player's packs the first time and kept in
<library>/.tkmm-cache; nothing made from the game is in the repository or the program.

Adding a package (mod_add) merges it alone into the library mod's romfs/ and keeps the package beside it in tkmm/;
Apply (mod_library) merges the packages of every enabled TKMM mod together when there are several, so their changes to
one file (the resource size table always) are combined instead of the later one replacing the rest.

A plain mod (romfs/) is read the same way when it is added (import_plain), as TKMM imports one: what it changes, merged
with the player's files of this version, with this version's size table; the mod as it came is kept in source/ for
Apply's merge of several. A mod made for an older version of the game plays this way.

TkSharp's tables made from the game's files (TABLES: its resource database rows and game data list of every version, the
delta between the 1.1.0 and 1.4.0 game data lists, the material changes of the 1.4 models; user 2026-12-06 "做": of the
773 mods of GameBanana's Playable Characters and Models, 135 change a game data list or resource database and could not
be read without them, 27 of the 100 most liked) are not in the repository or the program: tables() downloads them on
the player's Mac from TkSharp's repository at the commit tools/deps/pins.py pins (DEV_SOURCES 'tksharp'), each checked by
its size and SHA-256, into the cache folder, and merge() passes them (tkmm_merge --tables). Without the network (GitHub
is out of reach in China) a merge goes on without them, as before: a mod that needs them is not read ('tkmm_no_tables'),
and switching it on reads it again (mod_add.reimport)."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

MERGED_BY = '.tkmm-merged-by'       # <library>/<mod>/.tkmm-merged-by: the SHA-256 of the tkmm_merge that made its romfs/
PACKAGES = 'tkmm'                    # <library>/<mod>/tkmm/<package>.tkcl
SOURCE = 'source'                    # <library>/<mod>/source/romfs: a plain mod as it came, before TkSharp read it
CACHE, APPLY = '.tkmm-cache', '.tkmm-apply'
PROGRAM = 'tools/tkmm/prebuilt/macos-arm64/tkmm_merge'
TOTK = re.compile(r'^(v\d{3}|tk2)$')   # Tears of the Kingdom's versions (v143) and its Nintendo Switch 2 Edition's 1.4.3 data (tk2);
                                     # TKMM is for no other game
MAX_DEPTH = 4
MERGE_S = 1800.0
RETRY = ('tkmm_not_imported', 'tkmm_no_tables')   # import_plain's notes of a read that may pass now
TABLES_URL = 'https://raw.githubusercontent.com/TKMM-Team/TkSharp/{commit}/{path}'
TABLES = (   # (path in TkSharp at the pinned commit, bytes, SHA-256)
    ('TkSharp.Merging/Resources/RsdbIndex.bpcc', 620896,
     'f5b526da5f85926837bfc86f8aec7fd5187b75339e50b04b1afcaac2bf0a5d35'),
    ('TkSharp.Merging/Resources/RsdbCache.bpcc', 22110968,
     '51064d02c1bb2dabe192d4a3d20fd7cab94a98cffb354d89e77931bd0f522de0'),
    ('TkSharp.Merging/Resources/GameDataIndex.bpclt', 3697344,
     'c8cdd9d8e70af7c1257873bc54d285e5fd29660bbeb91e08e2984c39d3608ee9'),
    ('TkSharp.Merging/Resources/MaterialDiff.json', 4709,
     'c6f96454ee844902ce5b6e163a71073dedaec7260f4463234d6d574fb20ab948'),
    ('TkSharp.Merging/Resources/GameDataDelta/GameDataDelta.110-140.gdldelta', 362452,
     '703a838dd69bb8fe5227574d3dbc544c945f11d56de689e36d0e5bf234417d26'),
    ('TkSharp.Merging/Resources/GameDataDelta/GameDataDelta.140-110.gdldelta', 641245,
     'fdc93f0d5dcf92f2400a7254d29da338efb0403f00b6172c3a1021d94cec8ef2'),
)
TABLES_CONNECT_S, TABLES_S = 10, 600


class MergeFailed(RuntimeError):
    def __init__(self, message, tables=True):
        super().__init__(message)
        self.tables = tables            # whether TkSharp's tables were there (a failure without them may pass with them)


def supported(version):
    return bool(TOTK.match(version))


def packages_in(source):
    """The .tkcl files of what the player picked: the file itself, or those in the folder up to MAX_DEPTH levels down."""
    source = Path(source)
    if source.is_file():
        return [source] if source.suffix.lower() == '.tkcl' else []
    found, frontier = [], [(source, 0)]
    while frontier:
        folder, depth = frontier.pop(0)
        for child in sorted(folder.iterdir()):
            if child.is_symlink() or child.name == '__MACOSX':
                continue
            if child.is_file() and child.suffix.lower() == '.tkcl':
                found.append(child)
            elif child.is_dir() and depth + 1 < MAX_DEPTH:
                frontier.append((child, depth + 1))
    return found


def program(repo):
    """The prebuilt merger, checked against its recorded SHA-256 (tools/tkmm/build.py writes both)."""
    path = Path(repo) / PROGRAM
    recorded = path.with_name(path.name + '.sha256')
    if not path.is_file() or not recorded.is_file():
        raise MergeFailed(f'{PROGRAM} is missing')
    if hashlib.sha256(path.read_bytes()).hexdigest() != recorded.read_text().split()[0]:
        raise MergeFailed(f'{PROGRAM} does not match {recorded.name}')
    return path


def romfs_of(repo, app, version):
    """(the app's RomFS folder with runtime-index.bin, romfs.bin) as make_mod_manifest finds them."""
    import importlib
    from tools.builder import mod_tools
    mod_tools.tools(repo, version)                        # puts games/totk/scripts on the path
    manifest = importlib.import_module('make_mod_manifest')
    folder = Path(app) / 'Contents/Resources/totk/extracted' / version / 'romfs'
    image = folder / 'romfs.bin'
    if not image.is_file():
        image = manifest.app_image_dir(Path(app), version) / 'romfs.bin'
    if not (folder / 'runtime-index.bin').is_file() or not image.is_file():
        raise MergeFailed(f'the app has no RomFS of {version} to merge with')
    return folder, image


def table_name(path):
    """The name TkSharp gives a table as its resource (MngTables.cs reads the file of that name)."""
    return 'TkSharp.Merging.' + path.removeprefix('TkSharp.Merging/').replace('/', '.')


def _sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def tables(cache):
    """The folder of TkSharp's tables in cache, every one there and checked (downloaded the first time); None when one
    cannot be had (no network, GitHub out of reach, a file that is not the pinned one), said on stderr."""
    from tools.deps.pins import DEV_SOURCES
    commit = DEV_SOURCES['tksharp'][2]
    folder = Path(cache) / f'tksharp-tables-{commit[:12]}'
    folder.mkdir(parents=True, exist_ok=True)
    for path, size, sha256 in TABLES:
        target = folder / table_name(path)
        if target.is_file() and target.stat().st_size == size and _sha256(target) == sha256:
            continue
        part = target.with_name(target.name + '.part')
        got = subprocess.run(['/usr/bin/curl', '-fsSL', '--connect-timeout', str(TABLES_CONNECT_S), '-m', str(TABLES_S),
                              '-o', str(part), TABLES_URL.format(commit=commit, path=path)], capture_output=True, text=True)
        if got.returncode != 0 or not part.is_file() or part.stat().st_size != size or _sha256(part) != sha256:
            part.unlink(missing_ok=True)
            why = got.stderr.strip().splitlines()[-1] if got.returncode and got.stderr.strip() else 'not the pinned file'
            print(f'tkmm: TkSharp table {Path(path).name} not downloaded: {why}', file=sys.stderr)
            return None
        part.replace(target)
    return folder


def needs_tables(packages):
    """Whether TkSharp reads one of its tables for these: only its changelog builders do, for a plain mod's game data
    list (GameData/), resource database rows (RSDB/) or models (.bfres.mc, MaterialDiff); a package (.tkcl) is changes
    already, merged without them."""
    for package in map(Path, packages):
        romfs = package / 'romfs'
        if package.is_dir() and romfs.is_dir() and ((romfs / 'GameData').is_dir() or (romfs / 'RSDB').is_dir()
                                                     or any(romfs.rglob('*.bfres.mc'))):
            return True
    return False


def merge(repo, app, version, packages, out, cache):
    """packages merged together (a later one wins) into the new folder out, with TkSharp's tables when they need them
    and they can be had; tkmm_merge's summary (dict). MergeFailed says whether they were there (or not needed)."""
    folder, image = romfs_of(repo, app, version)
    out = Path(out)
    shutil.rmtree(out, ignore_errors=True)
    needed = needs_tables(packages)
    found = tables(cache) if needed else None
    argv = [str(program(repo)), '--romfs', str(folder), '--image', str(image), '--cache', str(cache), '--out', str(out),
            *(['--tables', str(found)] if found else []), *[str(p) for p in packages]]
    try:
        done = subprocess.run(argv, capture_output=True, text=True, timeout=MERGE_S)
    except subprocess.TimeoutExpired:
        shutil.rmtree(out, ignore_errors=True)
        raise MergeFailed('merging took too long', found is not None or not needed) from None
    if done.returncode != 0:
        shutil.rmtree(out, ignore_errors=True)
        lines = [line.removeprefix('tkmm_merge: ') for line in done.stderr.splitlines() if line.startswith('tkmm_merge: ')]
        raise MergeFailed(lines[-1] if lines else (done.stderr.strip()[-300:] or f'exit status {done.returncode}'),
                          found is not None or not needed)
    try:
        return json.loads(done.stdout.strip().splitlines()[-1])
    except (IndexError, ValueError):
        raise MergeFailed('tkmm_merge gave no summary') from None


def merger_sha256():
    """The SHA-256 the repository records for its tkmm_merge (tools/tkmm/build.py writes it beside the program)."""
    recorded = Path(__file__).resolve().parents[2] / (PROGRAM + '.sha256')
    return recorded.read_text().split()[0] if recorded.is_file() else ''


def stamp(mod_folder):
    """Records that this tkmm_merge made the mod's romfs/."""
    (Path(mod_folder) / MERGED_BY).write_text(merger_sha256() + '\n')


def stale(mod_folder, version):
    """Whether a TKMM mod's romfs/ was made by another tkmm_merge than the repository's (or before that was recorded):
    a newer one reads more (2026-12-06: TkSharp's tables, the game's every language), so Apply merges it again
    (refresh) and the applied key says it is not applied until then (mod_applied)."""
    recorded = Path(mod_folder) / MERGED_BY
    return supported(version) and bool(mod_inputs(mod_folder)) and (not recorded.is_file() or recorded.read_text().strip() != merger_sha256())


def refresh(repo, app, version, library, enabled):
    """Each enabled TKMM mod whose romfs/ another tkmm_merge made, merged again from what it came as (its packages or
    source/), its romfs/ replaced; one that fails now keeps the romfs/ it has (said on stderr). The ids made again."""
    made = []
    for mod_id in enabled:
        folder = library.path(mod_id)
        if not stale(folder, version):
            continue
        scratch = library.root / f'{APPLY}-{mod_id}'
        try:
            merge(repo, app, version, mod_inputs(folder), scratch, library.root / CACHE)
        except MergeFailed as e:
            print(f'tkmm: {mod_id} kept as it was merged before: {e}', file=sys.stderr)
            shutil.rmtree(scratch, ignore_errors=True)
            continue
        old = folder / 'romfs.old'
        shutil.rmtree(old, ignore_errors=True)
        if (folder / 'romfs').is_dir():
            (folder / 'romfs').rename(old)
        if (scratch / 'romfs').is_dir():
            (scratch / 'romfs').rename(folder / 'romfs')
        else:
            (folder / 'romfs').mkdir()
        shutil.rmtree(old, ignore_errors=True)
        shutil.rmtree(scratch, ignore_errors=True)
        stamp(folder)
        made.append(mod_id)
    return made


def mod_packages(mod_folder):
    """The packages a library mod keeps (empty for a mod that did not come as TKMM packages)."""
    return sorted((Path(mod_folder) / PACKAGES).glob('*.tkcl'))


def mod_inputs(mod_folder):
    """What tkmm_merge reads for a library mod: its packages, or the plain mod it came as (source/); empty for a mod added
    before plain mods were read this way, which Apply composes as it is."""
    source = Path(mod_folder) / SOURCE
    return mod_packages(mod_folder) + ([source] if (source / 'romfs').is_dir() else [])


def import_plain(repo, app, version, mod_folder, scratch, cache):
    """A plain mod's romfs/ read as TKMM imports one (user 2026-12-04, "查到底": GameBanana's Rikuu mod, made with 1.2,
    crashes 1.4.3 as it is, stops at a black screen with only a 1.4.3 size table, and plays read this way): the folder
    moves to source/romfs and romfs/ becomes its changes merged with the player's files, the size table of this version
    included. The note mod_add gives it: 'tkmm_imported', or on MergeFailed, with the mod put back as it came,
    'tkmm_no_tables' (TkSharp's tables could not be had: reading it again may pass) or 'tkmm_failed'. ('tkmm_not_imported'
    is the note of a mod read before the tables were downloaded, so it may pass again too: RETRY.)"""
    mod_folder, scratch = Path(mod_folder), Path(scratch)
    romfs, source = mod_folder / 'romfs', mod_folder / SOURCE
    source.mkdir()
    romfs.rename(source / 'romfs')
    try:
        merge(repo, app, version, [source], scratch, cache)
    except MergeFailed as e:
        (source / 'romfs').rename(romfs)
        source.rmdir()
        print(f'tkmm: {mod_folder.name} used as it came: {e}', file=sys.stderr)
        return 'tkmm_failed' if e.tables else 'tkmm_no_tables'
    if (scratch / 'romfs').is_dir():
        (scratch / 'romfs').rename(romfs)
    else:
        romfs.mkdir()                                   # nothing differed from the game's files
    shutil.rmtree(scratch, ignore_errors=True)
    stamp(mod_folder)
    return 'tkmm_imported'


def romfs_sources(repo, app, version, library, enabled):
    """The romfs/ folders Apply composes, in order (the later wins on a shared path): each enabled mod's own, except that
    two or more TKMM mods are merged together once, into <library>/.tkmm-apply, which stands where the last of them is.
    MergeFailed when that merge fails. A mod another tkmm_merge made is merged again first (refresh)."""
    refresh(repo, app, version, library, enabled)
    tkmm = [mod_id for mod_id in enabled if mod_inputs(library.path(mod_id))]
    if len(tkmm) < 2:
        return [library.path(mod_id) / 'romfs' for mod_id in enabled]
    together = library.root / APPLY
    merge(repo, app, version, [p for mod_id in tkmm for p in mod_inputs(library.path(mod_id))], together,
          library.root / CACHE)
    return [together / 'romfs' if mod_id == tkmm[-1] else library.path(mod_id) / 'romfs'
            for mod_id in enabled if mod_id not in tkmm[:-1]]
