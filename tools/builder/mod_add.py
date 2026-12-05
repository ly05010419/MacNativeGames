"""Add mod (S5.2 M2; S5.4 C1-C2; S5.5 C2-C3): find the mods in what the player picks, clone each into the library and
validate it. The model: no Tk. Moved out of mod_library.py in S5.5 to keep it under 300 lines.

A folder, or an archive extracted by mod_archive into <library>/.unzip (removed in every case), is searched by mod_find.
One candidate becomes one mod named after what was picked; a pack of several becomes one mod each, named "<picked> /
<its folder>", all off. The Add is atomic: every id is reserved first, every candidate cloned and validated, and
library.json saved once at the end; any exception removes every folder this Add made and puts the library's state back
as it was. Links are refused (the validation would not follow them, the composition would).

A TKMM package (.tkcl, picked or in the archive or folder, Tears of the Kingdom only) is merged with the player's game
files first (mod_tkmm), and the merged folder is what gets added; the package is kept in the mod's tkmm/ folder, so Apply
can merge several TKMM mods together.

For Tears of the Kingdom, a path that differs from a game file's only in upper / lower case is renamed to the game's
spelling in the library's copy (mod_tools.game_spelling), as a console's SD card or a PC's disk finds it without caring
for case (the other games still refuse it as misspelt: their owners' call). Its romfs/ is then read as TKMM imports a
plain mod (mod_tkmm.import_plain): merged with the player's files, this version's size table made, the folder as it came
kept in source/."""
import copy
from pathlib import Path
import shutil

from tools.builder import mod_archive, mod_find, mod_library, mod_tkmm, mod_tools

UNZIP, MERGED = '.unzip', '.tkmm-merge'


def add(runner, repo, app, version, library, source, name=None, cancel=None):
    """The ids added, in order; mod_find.Refused says why when nothing usable is there."""
    source, unzip, merged = Path(source), library.root / UNZIP, library.root / MERGED
    name = name or (source.stem if source.is_file() else source.name)
    before, made, packages = copy.deepcopy(library.state), [], []
    try:
        if source.is_file() and source.suffix.lower() != '.tkcl':
            shutil.rmtree(unzip, ignore_errors=True)
            source = mod_archive.extract(source, unzip, cancel)
        tops, title_id = mod_tools.top_folders(repo, app, version), mod_library.TITLE_IDS.get(version, '')
        try:
            if source.is_file():
                raise mod_find.Refused('tkmm_package', source.name)
            found = mod_find.find(source, tops, title_id)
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
            if candidate.romfs and mod_tkmm.supported(version) and \
                    mod_tools.game_spelling(repo, app, version, library.path(mod_id) / 'romfs'):   # Tears of the Kingdom so far
                library.state['notes'][mod_id].append('case_fixed')   # as the console's SD card reads it
            if candidate.romfs and mod_tkmm.supported(version) and not packages:      # read as TKMM imports it
                shutil.rmtree(merged, ignore_errors=True)
                note = mod_tkmm.import_plain(repo, app, version, library.path(mod_id), merged, library.root / mod_tkmm.CACHE)
                if note:
                    library.state['notes'][mod_id].append(note)
            if packages:                                       # kept for Apply's merge of several TKMM mods
                (library.path(mod_id) / mod_tkmm.PACKAGES).mkdir(parents=True)
                for package in packages:
                    shutil.copy2(package, library.path(mod_id) / mod_tkmm.PACKAGES / package.name)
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
    return tuple(made)
