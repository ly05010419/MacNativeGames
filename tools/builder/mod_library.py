"""The player's mod library and Apply (S5.2, M2-M6). The model: no Tk.

The player adds every mod (mod_add, since S5.5); the builder ships none. Each added mod is cloned into
<data>/mod-library/<version>/<id>/ (APFS clones: no extra space on the same volume) and validated (mod_tools.validate);
only a valid mod can be enabled. Apply composes the enabled ones in order (the later wins on a shared path) and hands
them to main's own mod_folder.install, which checks, writes the manifest, swaps the load folder atomically and keeps the
old one as a backup. Nothing enabled, or a composition that loads nothing, sets the load folder aside (kept). A folder
the builder installed carries `.made-by-builder` with the path, size and mtime of every file it holds (manifest.tsv
included, the marker itself excluded); an older backup is removed only when it is a real folder named <version>.backup-*
whose files still match its marker exactly, the newest builder backup kept. Anything else is the player's and is never
removed by the builder. Apply refuses while the game runs or the free space is short. A load folder found without a
marker is first imported as one mod, "Installed before the builder".

Staged Apply (stage=True; 2026-12-07, Ocarina of Time's in-game install, user "做 123"): everything up to the swap is done
while the game plays, by a folder tool that offers it (stage, staged, install_staged, app_key): the composition, the check,
the copy and the manifest in <load>.new, recorded with compose_key. The Apply after the game closed finds it and only
swaps it in when the key is still the same (the same enabled mods with the same files, the same App data); otherwise it
does the whole Apply as before."""
from dataclasses import dataclass, field
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from tools.builder import game_state, mod_botw, mod_shared, mod_tkmm, mod_tools, restbl_merge

MARKER, STATE, IMPORTED = '.made-by-builder', 'library.json', 'installed-before-the-builder'
ICONS = 'builder-button-icons'      # E6 S6.3: the builder's icons mod, reserved, always last (its size table wins)
CLARITY = 'builder-clarity'         # the 画面清晰度 mod (clarity_mod), reserved
# tk2 / bw2: the Nintendo Switch 2 Editions play the Switch 1 game's data, and the mods players have sit under its title
TITLE_IDS = {'v143': '0100F2C0115B6000', 'botw190': '01007EF00011E000', 'oot': '0400486024DEC000', 'tk2': '0100F2C0115B6000',
             'bw2': '01007EF00011E000',
             'acnh121': '01006F8002326000', 'acnh301': '01006F8002326000', 'acnh303': '01006F8002326000'}
MARGIN = 1 << 30                    # free space kept beyond the composed size
COPY_S = 1800.0


@dataclass(frozen=True)
class Mod:
    id: str
    name: str
    enabled: bool
    validation: mod_tools.Validation
    conflicts: tuple = ()           # paths another enabled mod also replaces
    code: bool = False              # S5.4: its code is included in the next build
    notes: tuple = ()               # S5.4: e.g. 'cheats_ignored'


@dataclass(frozen=True)
class ApplyResult:
    ok: bool
    reason: str = ''                # '' or: running, no_space, nothing, set_aside, install_failed, tkmm_failed,
                                    # botw_failed, staged (apply with stage)
    lines: tuple = ()
    removed_backups: int = 0


@dataclass(frozen=True)
class Library:
    root: Path                      # <data>/mod-library/<version>
    load: Path                      # main's mods_folder(version)
    state: dict = field(default_factory=dict)

    def path(self, mod_id):
        return self.root / mod_id


def open_library(data_dir, version, load):
    root = Path(data_dir) / 'mod-library' / version
    try:
        state = json.loads((root / STATE).read_text())
    except (OSError, ValueError):
        state = {}
    state.pop('format', None)                       # save writes it
    state = {**state,                               # keys another builder wrote are kept as they are
             'order': list(state.get('order', [])), 'enabled': list(state.get('enabled', [])),
             'names': dict(state.get('names', {})), 'validation': dict(state.get('validation', {})),
             'code': list(state.get('code', [])), 'notes': dict(state.get('notes', {})), 'icons': state.get('icons'),
             'applied': state.get('applied'), 'applied_failed': bool(state.get('applied_failed', False)),
             'same': dict(state.get('same', {}))}
    return Library(root, Path(load), state)


def save(library):
    for key in ('order', 'enabled'):                # E6 S6.3 B1: the icons mod last, whatever moved
        if ICONS in library.state[key]:
            library.state[key] = [m for m in library.state[key] if m != ICONS] + [ICONS]
    library.root.mkdir(parents=True, exist_ok=True)
    partial = library.root / (STATE + '.partial')
    partial.write_text(json.dumps({'format': 1, **library.state}, indent=2) + '\n')
    os.replace(partial, library.root / STATE)


def _files(folder):
    return sorted(p for p in Path(folder).rglob('*') if p.is_file())


def _size(folder):
    return sum(p.stat().st_size for p in _files(folder))


_CLONEFILE = []


def _clonefile(source, dest):
    """clonefile(2) of macOS: True when dest is now an APFS clone of source (it never replaces an existing dest)."""
    if not _CLONEFILE:
        try:
            call = ctypes.CDLL(None, use_errno=True).clonefile
            call.argtypes, call.restype = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32], ctypes.c_int
        except (OSError, AttributeError):
            call = None
        _CLONEFILE.append(call)
    return bool(_CLONEFILE[0]) and _CLONEFILE[0](os.fsencode(str(source)), os.fsencode(str(dest)), 0) == 0


def clone_file(source, dest):
    """One file as an APFS clone (clonefile(2) in this process: a cp -c per file took 28 s for OoT Character Select's
    6,904 files, 2026-12-07), else cp -c, else a plain copy. A file already at dest is replaced (the later mod wins)."""
    if os.path.lexists(dest) and not os.path.isdir(dest):
        os.unlink(dest)
    if _clonefile(source, dest):
        return dest
    if subprocess.run(['/bin/cp', '-c', str(source), str(dest)], capture_output=True).returncode != 0:
        shutil.copy2(source, dest)
    return dest


def clone(runner, source, dest):
    """source's content into dest: APFS clones (cp -c), a plain copy on another volume after a free-space check."""
    Path(dest).mkdir(parents=True, exist_ok=True)
    if os.stat(source).st_dev != os.stat(dest).st_dev and shutil.disk_usage(dest).free < _size(source) + MARGIN:
        raise OSError(f'not enough free space to copy {source}')
    result = runner.run(['/bin/cp', '-cR', f'{source}/.', str(dest)], timeout_s=COPY_S)
    if result.outcome.name != 'OK':
        raise OSError(f'copying {source} failed: {(result.stderr or result.outcome.name).strip()[-200:]}')


def _new_id(library, name):
    base = re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')[:40] or 'mod'
    mod_id, n = base, 2
    while library.path(mod_id).exists() or mod_id in library.state['order'] or mod_id in (ICONS, CLARITY):
        mod_id, n = f'{base}-{n}', n + 1
    return mod_id


def revalidate(repo, app, version, library, ids=None):
    for mod_id in ids or list(library.state['order']):
        v = mod_tools.validate(repo, app, version, library.path(mod_id))
        library.state['validation'][mod_id] = v.__dict__ | {'taken': list(v.taken), 'misspelt': list(v.misspelt),
                                                            'versions': list(v.versions), 'unread': list(v.unread)}
        if not v.valid and mod_id in library.state['enabled']:
            library.state['enabled'].remove(mod_id)


def validation(library, mod_id):
    data = dict(library.state['validation'].get(mod_id) or {'valid': False, 'reason': 'unchecked'})
    for key in ('taken', 'misspelt', 'versions', 'unread'):
        data[key] = tuple(data.get(key, ()))
    return mod_tools.Validation(**data)


def _shared(library):
    return mod_shared.owners(library, library.state['enabled'])


def record_same(library):
    """The full read notes which shared files are the same bytes (mod_shared); saved when that changes."""
    if mod_shared.record_same(library, _shared(library)):
        save(library)


def mods(library):
    """The player's mods. A path whose files are the same bytes in every mod that replaces it is no conflict
    (mod_shared)."""
    shared = mod_shared.conflicts(library, _shared(library))
    return tuple(Mod(m, library.state['names'].get(m, m), m in library.state['enabled'], validation(library, m),
                     tuple(sorted(p for p, ids in shared.items() if m in ids)), m in library.state['code'],
                     tuple(library.state['notes'].get(m, ()))) for m in library.state['order'])


def set_enabled(library, mod_id, on):
    if on and not validation(library, mod_id).valid:
        raise ValueError(f'{mod_id} is not valid for this app')
    enabled = [m for m in library.state['enabled'] if m != mod_id]
    library.state['enabled'] = [m for m in library.state['order'] if m in enabled or (on and m == mod_id)]
    save(library)


def move(library, mod_id, step):
    order = library.state['order']
    i = order.index(mod_id)
    j = max(0, min(len(order) - 1, i + step))
    order.insert(j, order.pop(i))
    library.state['enabled'] = [m for m in order if m in library.state['enabled']]
    save(library)


def remove(library, mod_id):
    """Deletes the builder's copy only; the folder the player chose stays."""
    shutil.rmtree(library.path(mod_id), ignore_errors=True)
    for key in ('order', 'enabled', 'code'):
        library.state[key] = [m for m in library.state[key] if m != mod_id]
    library.state['notes'].pop(mod_id, None)
    library.state['names'].pop(mod_id, None)
    library.state['validation'].pop(mod_id, None)
    save(library)


def import_existing(repo, app, version, library):
    """M5: a load folder without the marker is the player's; it becomes one enabled mod (its files cloned)."""
    load = library.load
    if not load.is_dir() or (load / MARKER).exists() or IMPORTED in library.state['order']:
        return False
    files = [p for p in _files(load) if p.name != 'manifest.tsv' and not any(s.startswith('.') for s in
                                                                             p.relative_to(load).parts)]
    if not files:
        return False
    dest = library.path(IMPORTED) / 'romfs'
    for file in files:
        target = dest / file.relative_to(load)
        target.parent.mkdir(parents=True, exist_ok=True)
        clone_file(file, target)
    library.state['order'].insert(0, IMPORTED)
    library.state['names'][IMPORTED] = 'Installed before the builder'
    revalidate(repo, app, version, library, [IMPORTED])
    if validation(library, IMPORTED).valid:
        library.state['enabled'].insert(0, IMPORTED)
    save(library)
    return True


def _listing(folder):
    return sorted([p.relative_to(folder).as_posix(), p.stat().st_size, p.stat().st_mtime_ns]
                  for p in _files(folder) if p.name != MARKER)


def _builder_made(folder):
    """A real folder whose files still match its marker exactly (path, size, mtime)."""
    marker = Path(folder) / MARKER
    if Path(folder).is_symlink() or not marker.is_file():
        return False
    try:
        return json.loads(marker.read_text()) == _listing(folder)
    except (OSError, ValueError):
        return False


def backups(library):
    """(builder-made, the player's) backups next to the load folder, oldest first."""
    found = sorted(p for p in library.load.parent.glob(f'{library.load.name}.backup-*') if p.is_dir())
    return [p for p in found if _builder_made(p)], [p for p in found if not _builder_made(p)]


def remove_backups(library, names):
    """M6: the player's own backups, removed only when the player asked for these (names), never a symlink."""
    _, theirs = backups(library)
    removed = 0
    for folder in theirs:
        if folder.name in names and not folder.is_symlink():
            shutil.rmtree(folder)
            removed += 1
    return removed


def _set_aside(library, folder_tool):
    if library.load.exists():
        library.load.rename(folder_tool.backup_name(library.load))


def stages(folder_tool):
    """Whether the game's folder tool can do Apply's work before the swap while the game plays (see the module's note)."""
    return all(hasattr(folder_tool, name) for name in ('stage', 'staged', 'install_staged', 'app_key'))


def stale(library, mod_id):
    """Whether Apply merges this mod again before it uses it: another tkmm_merge made its romfs/ (mod_tkmm), or other
    rules did (mod_botw). The library's folder is named after its version."""
    folder, version = library.path(mod_id), library.root.name
    return mod_tkmm.stale(folder, version) or mod_botw.stale(folder, version)


def compose_key(library, enabled, app, version, folder_tool):
    """What a staged Apply rests on: the version, the enabled mods in order with every file of each (path, size, mtime),
    whether one is merged again (stale), and what the folder tool's manifest reads of the App (app_key)."""
    items = [[m, _listing(library.path(m)), stale(library, m)] for m in enabled]
    return hashlib.sha256(json.dumps([version, items, folder_tool.app_key(Path(app), version)]).encode()).hexdigest()


def _installed(library, folder_tool, done, lines):
    """After the folder tool's install: the marker, and the older builder backups removed (the newest one stays)."""
    if done is None:                             # O1: nothing would load: no stale mods stay in place
        _set_aside(library, folder_tool)
        return ApplyResult(True, 'set_aside', tuple(lines))
    (library.load / MARKER).write_text(json.dumps(_listing(library.load)) + '\n')
    builder_made, _ = backups(library)
    for old in builder_made[:-1]:                # the newest builder backup stays
        shutil.rmtree(old)
    return ApplyResult(True, '', tuple(lines), max(0, len(builder_made) - 1))


def apply(repo, spec, app, version, library, data_dir, stage=False):
    """Apply. stage: only the work before the swap, while the game may play (the result's reason is staged, or nothing
    when there is nothing to stage); the next Apply swaps it in when compose_key still matches."""
    _, folder_tool = mod_tools.tools(repo, version)
    if stage and not stages(folder_tool):
        return ApplyResult(True, 'nothing')
    if not stage and game_state.game_running(Path(data_dir) / spec.data_folder):
        return ApplyResult(False, 'running')
    enabled = [m for m in library.state['enabled'] if validation(library, m).valid]
    if not enabled:
        if not stage:
            _set_aside(library, folder_tool)
        return ApplyResult(True, 'nothing')
    key = compose_key(library, enabled, app, version, folder_tool) if stages(folder_tool) else None
    if not stage and key and folder_tool.staged(version, key):
        lines = ['the mods were made ready while the game played: only swapped in']
        try:
            done = folder_tool.install_staged(version, say=lines.append)
        except folder_tool.InstallError as e:
            return ApplyResult(False, 'install_failed', tuple(lines) + (str(e), getattr(e, 'output', '') or ''))
        return _installed(library, folder_tool, done, lines)
    staging = library.root / '.compose'
    shutil.rmtree(staging, ignore_errors=True)
    try:
        if mod_botw.supported(version):                  # several Breath of the Wild mods: merged together
            sources = mod_botw.romfs_sources(repo, app, version, library, enabled)
        else:                                            # several TKMM mods: merged together
            sources = mod_tkmm.romfs_sources(repo, app, version, library, enabled)
    except mod_tkmm.MergeFailed as e:
        return ApplyResult(False, 'tkmm_failed', (str(e),))
    except mod_botw.MergeFailed as e:
        shutil.rmtree(library.root / mod_botw.APPLY, ignore_errors=True)
        return ApplyResult(False, 'botw_failed', (str(e),))
    for romfs in sources:                            # in order: the later mod's file wins on a shared path
        shutil.copytree(romfs, staging / 'romfs', dirs_exist_ok=True, copy_function=clone_file)
    try:
        lines = []
        if restbl_merge.GAMES.match(version):        # several size tables: one, merged (issue #2510)
            try:
                lines = restbl_merge.merge_into(repo, app, version, sources, staging / 'romfs')
                # the Nintendo Switch 2 Edition reads its own platform's table: the mods' changes carried into it
                lines += restbl_merge.carry_into(repo, app, version, staging / 'romfs')
                lines += restbl_merge.grow_into(repo, app, version, staging / 'romfs')   # files larger than the game's
            except restbl_merge.TableError as e:
                return ApplyResult(False, 'table_failed', (str(e),))
        library.load.parent.mkdir(parents=True, exist_ok=True)
        if shutil.disk_usage(library.load.parent).free < _size(staging) + MARGIN:
            return ApplyResult(False, 'no_space')
        if stage:
            try:
                done = folder_tool.stage(staging, version, Path(app), sys.executable,
                                         mod_tools.game_tree(repo, version), key, say=lines.append)
            except folder_tool.InstallError as e:
                return ApplyResult(False, 'install_failed', tuple(lines) + (str(e), getattr(e, 'output', '') or ''))
            return ApplyResult(True, 'staged' if done else 'nothing', tuple(lines))
        if game_state.game_running(Path(data_dir) / spec.data_folder):
            return ApplyResult(False, 'running')
        try:
            done = folder_tool.install(staging, version, Path(app), sys.executable, mod_tools.game_tree(repo, version),
                                       say=lines.append)
        except folder_tool.InstallError as e:
            return ApplyResult(False, 'install_failed', tuple(lines) + (str(e), getattr(e, 'output', '') or ''))
        return _installed(library, folder_tool, done, lines)
    finally:
        shutil.rmtree(staging, ignore_errors=True)
        shutil.rmtree(library.root / mod_tkmm.APPLY, ignore_errors=True)
        shutil.rmtree(library.root / mod_botw.APPLY, ignore_errors=True)
