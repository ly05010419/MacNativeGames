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
Apply's merge of several. A mod made for an older version of the game plays this way."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

PACKAGES = 'tkmm'                    # <library>/<mod>/tkmm/<package>.tkcl
SOURCE = 'source'                    # <library>/<mod>/source/romfs: a plain mod as it came, before TkSharp read it
CACHE, APPLY = '.tkmm-cache', '.tkmm-apply'
PROGRAM = 'tools/tkmm/prebuilt/macos-arm64/tkmm_merge'
TOTK = re.compile(r'^v\d{3}$')       # Tears of the Kingdom's versions (v143); TKMM is for no other game
MAX_DEPTH = 4
MERGE_S = 1800.0


class MergeFailed(RuntimeError):
    pass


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


def merge(repo, app, version, packages, out, cache):
    """packages merged together (a later one wins) into the new folder out; tkmm_merge's summary (dict)."""
    folder, image = romfs_of(repo, app, version)
    out = Path(out)
    shutil.rmtree(out, ignore_errors=True)
    argv = [str(program(repo)), '--romfs', str(folder), '--image', str(image), '--cache', str(cache), '--out', str(out),
            *[str(p) for p in packages]]
    try:
        done = subprocess.run(argv, capture_output=True, text=True, timeout=MERGE_S)
    except subprocess.TimeoutExpired:
        shutil.rmtree(out, ignore_errors=True)
        raise MergeFailed('merging took too long') from None
    if done.returncode != 0:
        shutil.rmtree(out, ignore_errors=True)
        lines = [line.removeprefix('tkmm_merge: ') for line in done.stderr.splitlines() if line.startswith('tkmm_merge: ')]
        raise MergeFailed(lines[-1] if lines else (done.stderr.strip()[-300:] or f'exit status {done.returncode}'))
    try:
        return json.loads(done.stdout.strip().splitlines()[-1])
    except (IndexError, ValueError):
        raise MergeFailed('tkmm_merge gave no summary') from None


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
    included. The note mod_add gives it: 'tkmm_imported', or on MergeFailed 'tkmm_not_imported' with the mod put back as
    it came."""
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
        return 'tkmm_not_imported'
    if (scratch / 'romfs').is_dir():
        (scratch / 'romfs').rename(romfs)
    else:
        romfs.mkdir()                                   # nothing differed from the game's files
    shutil.rmtree(scratch, ignore_errors=True)
    return 'tkmm_imported'


def romfs_sources(repo, app, version, library, enabled):
    """The romfs/ folders Apply composes, in order (the later wins on a shared path): each enabled mod's own, except that
    two or more TKMM mods are merged together once, into <library>/.tkmm-apply, which stands where the last of them is.
    MergeFailed when that merge fails."""
    tkmm = [mod_id for mod_id in enabled if mod_inputs(library.path(mod_id))]
    if len(tkmm) < 2:
        return [library.path(mod_id) / 'romfs' for mod_id in enabled]
    together = library.root / APPLY
    merge(repo, app, version, [p for mod_id in tkmm for p in mod_inputs(library.path(mod_id))], together,
          library.root / CACHE)
    return [together / 'romfs' if mod_id == tkmm[-1] else library.path(mod_id) / 'romfs'
            for mod_id in enabled if mod_id not in tkmm[:-1]]
