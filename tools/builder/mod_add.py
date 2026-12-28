"""Add mod (S5.2 M2; S5.4 C1-C2; S5.5 C2-C3): find the mods in what the player picks, clone each into the library and
validate it. The model: no Tk. Moved out of mod_library.py in S5.5 to keep it under 300 lines.

A folder, or an archive extracted by mod_archive into <library>/.unzip (removed in every case), is searched by mod_find.
One candidate becomes one mod named after what was picked; a pack of several becomes one mod each, named "<picked> /
<its folder>", all off. The Add is atomic: every id is reserved first, every candidate cloned and validated, and
library.json saved once at the end; any exception removes every folder this Add made and puts the library's state back
as it was. Links are refused (the validation would not follow them, the composition would).

A TKMM package (.tkcl, picked or in the archive or folder, Tears of the Kingdom only) is merged with the player's game
files first (mod_tkmm), and the merged folder is what gets added; the package is kept in the mod's tkmm/ folder, so Apply
can merge several TKMM mods together. A BCML package (.bnp, picked, extracted or the one in the archive or folder;
Breath of the Wild only) becomes one mod the same way (mod_botw): kept as it came in source/, romfs/ its merge with the
player's files; mod_botw.MergeFailed is refused as bnp_failed (bnp_not_yet: a change not merged here yet). A plain Breath of the Wild mod is read as mod_botw reads
one (mod_botw.import_plain), the folder as it came kept in source/.

For Tears of the Kingdom and Breath of the Wild, a path that differs from a game file's only in upper / lower case is
renamed to the game's spelling in the library's copy (mod_tools.game_spelling), as a console's SD card or a PC's disk
finds it without caring for case (the other games still refuse it as misspelt: their owners' call). Its romfs/ is then read as TKMM imports a
plain mod (mod_tkmm.import_plain): merged with the player's files, this version's size table made, the folder as it came
kept in source/."""
import copy
from pathlib import Path
import shutil

from tools.builder import mod_archive, mod_botw, mod_find, mod_library, mod_tkmm, mod_tools

UNZIP, MERGED, INNER = '.unzip', '.tkmm-merge', '.unzip-bnp'


def contents(repo, app, version, library, source, cancel=None):
    """The mods in a folder or an archive, to choose from (mod_find.candidates; [''] when it is one mod, a TKMM or BCML
    package included); mod_find.Refused says why when nothing usable is there. Nothing is added."""
    source, unzip = Path(source), library.root / UNZIP
    try:
        if source.is_file() and source.suffix.lower() != '.tkcl':
            shutil.rmtree(unzip, ignore_errors=True)
            source = mod_archive.extract(source, unzip, cancel, bnp=mod_botw.supported(version))
        if source.is_file() or (mod_botw.supported(version) and
                                (mod_botw.package_root(source) is not None or mod_botw.packages_in(source))):
            return ['']
        try:
            return mod_find.candidates(source, mod_tools.top_folders(repo, app, version),
                                       mod_library.TITLE_IDS.get(version, ''))
        except mod_find.Refused as refused:
            if refused.reason == 'tkmm_package' and mod_tkmm.supported(version):
                return ['']
            raise
    finally:
        shutil.rmtree(unzip, ignore_errors=True)


def add(runner, repo, app, version, library, source, name=None, cancel=None, pick=None):
    """The ids added, in order; mod_find.Refused says why when nothing usable is there. pick: which of contents' names
    to add, in that order (mod_find.find), all of them up to MAX_PACK when None."""
    source, unzip, merged = Path(source), library.root / UNZIP, library.root / MERGED
    name = name or (source.stem if source.is_file() else source.name)
    before, made, packages = copy.deepcopy(library.state), [], []
    botw = mod_botw.supported(version)
    try:
        if source.is_file() and source.suffix.lower() != '.tkcl':
            shutil.rmtree(unzip, ignore_errors=True)
            source = mod_archive.extract(source, unzip, cancel, bnp=botw)
        package = _bcml_package(source, library.root / INNER, cancel) if botw else None
        if package is not None:
            made.append(_add_package(repo, app, version, library, package, name, merged))
            mod_library.revalidate(repo, app, version, library, made)
            mod_library.save(library)
            return tuple(made)
        try:
            tops = mod_tools.top_folders(repo, app, version)
        except (OSError, ValueError) as e:
            if botw:
                raise mod_find.Refused('bnp_failed', str(e)) from None
            raise
        title_id = mod_library.TITLE_IDS.get(version, '')
        try:
            if source.is_file():
                raise mod_find.Refused('tkmm_package', source.name)
            found = mod_find.find(source, tops, title_id, pick)
        except mod_find.Refused as refused:
            if refused.reason != 'tkmm_package' or not mod_tkmm.supported(version):
                raise
            packages = mod_tkmm.packages_in(source)
            try:
                mod_tkmm.merge(repo, app, version, packages, merged, library.root / mod_tkmm.CACHE)
            except mod_tkmm.MergeFailed as e:
                raise mod_find.Refused('tkmm_failed', str(e)) from None
            found = mod_find.find(merged, tops, title_id)[:1]
        for candidate in found:
            parts = [part for part in (candidate.romfs, candidate.exefs) if part]
            links = [p for part in parts for p in part.rglob('*') if p.is_symlink()]
            if links:
                raise mod_find.Refused('links', links[0].name)
        for candidate in found:
            label = f'{name} / {candidate.name}' if len(found) > 1 and candidate.name else name
            mod_id = mod_library._new_id(library, label)
            library.state['order'].append(mod_id)              # reserved: the next id differs
            made.append(mod_id)
            library.state['names'][mod_id] = label
            library.state['notes'][mod_id] = list(candidate.notes)
            for part, folder in (('romfs', candidate.romfs), ('exefs', candidate.exefs)):
                if folder:
                    mod_library.clone(runner, folder, library.path(mod_id) / part)
            if candidate.romfs and mod_tools.spelling_fixed(version):
                try:
                    fixed = mod_tools.game_spelling(repo, app, version, library.path(mod_id) / 'romfs')
                except (OSError, ValueError) as e:
                    if botw:
                        raise mod_find.Refused('bnp_failed', str(e)) from None
                    raise
                if fixed:
                    library.state['notes'][mod_id].append('case_fixed')   # as the console's SD card reads it
            if candidate.romfs and botw:                       # merged with the player's files, as a package is
                shutil.rmtree(merged, ignore_errors=True)
                try:
                    note = mod_botw.import_plain(repo, app, version, library.path(mod_id), merged)
                except mod_botw.MergeFailed as e:
                    raise mod_find.Refused('bnp_failed', str(e)) from None
                library.state['notes'][mod_id].append(note)
            if candidate.romfs and mod_tkmm.supported(version) and not packages:      # read as TKMM imports it
                shutil.rmtree(merged, ignore_errors=True)
                note = mod_tkmm.import_plain(repo, app, version, library.path(mod_id), merged, library.root / mod_tkmm.CACHE)
                if note:
                    library.state['notes'][mod_id].append(note)
            if packages:                                       # kept for Apply's merge of several TKMM mods
                (library.path(mod_id) / mod_tkmm.PACKAGES).mkdir(parents=True)
                for package in packages:
                    shutil.copy2(package, library.path(mod_id) / mod_tkmm.PACKAGES / package.name)
                mod_tkmm.stamp(library.path(mod_id))
        mod_library.revalidate(repo, app, version, library, made)
        mod_library.save(library)
    except BaseException:
        for mod_id in made:
            shutil.rmtree(library.path(mod_id), ignore_errors=True)   # no half copy left in the library
        library.state.clear()
        library.state.update(before)
        raise
    finally:
        shutil.rmtree(unzip, ignore_errors=True)
        shutil.rmtree(merged, ignore_errors=True)
        shutil.rmtree(library.root / INNER, ignore_errors=True)
    return tuple(made)


def reimport(repo, app, version, library, mod_id):
    """A plain mod that was not read as TKMM reads one for want of TkSharp's tables (mod_tkmm.RETRY), read again now
    (2026-12-06: Nayru Water Dress, made for 1.1, was added before the tables were downloaded and stayed "made for
    1.1.0-1.1.1" though it reads with them): its note and validation renewed, the library saved. Whether it was read."""
    notes = library.state['notes'].get(mod_id) or []
    folder = library.path(mod_id)
    if not mod_tkmm.supported(version) or not set(notes) & set(mod_tkmm.RETRY) or not (folder / 'romfs').is_dir() \
            or (folder / mod_tkmm.SOURCE).exists():
        return False
    merged = library.root / MERGED
    shutil.rmtree(merged, ignore_errors=True)
    try:
        note = mod_tkmm.import_plain(repo, app, version, folder, merged, library.root / mod_tkmm.CACHE)
    finally:
        shutil.rmtree(merged, ignore_errors=True)
    library.state['notes'][mod_id] = [n for n in notes if n not in mod_tkmm.RETRY] + [note]
    mod_library.revalidate(repo, app, version, library, [mod_id])
    mod_library.save(library)
    return note == 'tkmm_imported'


def _bcml_package(source, inner, cancel):
    """The BCML package folder in what was picked: an extracted one, or the one .bnp file in the folder (extracted into
    inner); None when there is none. Several .bnp files are refused as several."""
    root = mod_botw.package_root(source)
    if root is not None:
        return root
    found = mod_botw.packages_in(source)
    if len(found) > 1:
        raise mod_find.Refused('several', ', '.join(p.name for p in found[:4]))
    if not found:
        return None
    shutil.rmtree(inner, ignore_errors=True)
    root = mod_botw.package_root(mod_archive.extract(found[0], inner, cancel, bnp=True))
    if root is None:
        raise mod_find.Refused('bnp_failed', f'{found[0].name} holds no BCML package')
    return root


def _add_package(repo, app, version, library, root, name, scratch):
    """One mod made from a BCML package (the caller's try puts the library back on any failure)."""
    for link in (p for p in root.rglob('*') if p.is_symlink()):
        raise mod_find.Refused('links', link.name)
    mod_id = mod_library._new_id(library, name)
    library.state['order'].append(mod_id)
    library.state['names'][mod_id] = name
    library.state['notes'][mod_id] = []
    library.path(mod_id).mkdir(parents=True)
    try:
        notes = mod_botw.import_package(repo, app, version, library.path(mod_id), root, scratch)
    except mod_botw.MergeFailed as e:
        shutil.rmtree(library.path(mod_id), ignore_errors=True)
        raise mod_find.Refused('bnp_not_yet' if isinstance(e, mod_botw.NotYet) else 'bnp_failed', str(e)) from None
    except BaseException:
        shutil.rmtree(library.path(mod_id), ignore_errors=True)    # not in made yet: add() would not remove it
        raise
    library.state['notes'][mod_id] = notes
    return mod_id
