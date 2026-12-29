"""The Mods page's model calls (S5.2): read the library, add, remove, order, enable, Apply, install the made icons
mod, and remove the player's own backups when asked. MNG Launcher's Mods page (tools/builder_jobs/tab_mods.py) and
Controls page (tab_controls.py) call these, one writer of library.json at a time (the page holds a lock).

Only the latest version of each game, and only when main's tools support it (mod_tools.supported). S5.4: a picked
folder or .zip is searched for the mod (a refusal comes back in the state, with its reason); code mods are toggled for
the next build, which composes them (tools/builder_jobs/code_mods.py over mod_code) and records them on success. S5.5:
an archive's extraction stops when its cancel Event is set; a full read checks again the mods validated by older rules
(mod_tools.RULES), names the enabled ones that became not valid and so were switched off, and removes a .unzip a crash
left."""
from dataclasses import dataclass, replace
import os
from pathlib import Path
import shutil

from tools.builder import clarity_mod, game_state, icons_mod, mod_add, mod_applied, mod_code, mod_find, mod_library, mod_outfits, mod_tools

LATEST = {'totk': 'v143', 'botw': 'botw190', 'oot': 'oot',   # oot: Ocarina of Time's RomFS folder (update 131072)
          'tk2': 'tk2', 'bw2': 'bw2', 'acnh': 'acnh303'}   # acnh303: Animal Crossing 3.0.3 (ACNH-3.0.3/mods/acnh303)
LABELS = {'oot': '1.1.1', 'acnh121': '1.2.1', 'acnh301': '3.0.1', 'acnh303': '3.0.3'}
CLARITY_GAMES = ('totk', 'tk2')   # the 画面清晰度 page (clarity)         # a version whose folder name is not one of the spec's version keys


@dataclass(frozen=True)
class ModsState:
    game: str
    name: str
    version_label: str
    app: Path | None
    reason: str = ''                # '' or: no_game_file, no_app, not_latest, not_supported
    mods: tuple = ()
    changed: bool = False           # O4/F4: the load folder's manifest no longer matches this app: Apply again
    player_backups: tuple = ()      # names of backups the builder will never remove by itself
    imported: bool = False          # M5 happened on this reading
    checked: bool = True            # the full reading (import and re-check) ran; a quick one after a change does not
    code_next: tuple = ()           # S5.4: names of the mods whose code the next build includes
    code_pending: bool = False      # S5.4: the app was built with other code than the toggles now: build again
    refused: tuple = ()             # S5.4: (reason, detail) of an Add that found nothing usable
    added: tuple = ()               # S5.5: (what was picked, how many mods it gave) after an Add
    switched_off: tuple = ()        # S5.5 C1b: (name, versions) of enabled mods the new rules made not valid
    outdated: tuple = ()            # E6 S6.3: the icons mod, when it no longer matches the layout or the size tables
    not_applied: bool = False       # S7.3 N2: the game holds other mods than the library (Apply again; mod_applied)


def _label(spec, version):
    return next((v.display for v in spec.versions if v.key == version), LABELS.get(version, ''))


def read_state(repo, spec, app, data_dir, full=True):
    """The tab's state; full also imports a hand-copied folder (M5) and re-checks the load folder (F4), which hashes
    it: on opening the tab, after Apply and after a build, not on every toggle."""
    base = dict(game=spec.id, name=spec.display_name, version_label=_label(spec, LATEST[spec.id]), app=app)
    if app is None:
        return ModsState(**base, reason='no_game_file')
    if not mod_tools.supported(repo, spec, LATEST[spec.id]):
        return ModsState(**base, reason='not_supported')
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    if full:
        shutil.rmtree(library.root / mod_add.UNZIP, ignore_errors=True)   # one a crash left (B2)
    names = tuple(library.state['names'].get(m, m) for m in mod_code.included(library))
    if not Path(app).is_dir():                  # S5.4: a build with the update still merges the code mods switched on
        return ModsState(**base, reason='no_app', code_next=names)
    version = game_state.app_version(app)
    if version != LATEST[spec.id]:
        return ModsState(**base, reason='not_latest', code_next=names)
    imported = full and mod_library.import_existing(repo, app, version, library)
    switched_off = _recheck(repo, app, version, library) if full else ()
    changed = full and (library.load / mod_library.MARKER).exists() and mod_tools.recheck(repo, app, version,
                                                                                          library.load)
    if full:
        mod_library.record_same(library)        # identical shared files are no conflict (mod_shared)
    _, theirs = mod_library.backups(library)
    return ModsState(**base, mods=mod_library.mods(library), changed=changed,
                     player_backups=tuple(p.name for p in theirs), imported=imported, checked=full,
                     code_next=names, code_pending=mod_code.pending(library, app), switched_off=switched_off,
                     outdated=_outdated(repo, spec, app, version, library, data_dir),
                     not_applied=mod_applied.not_applied(library))


def _outdated(repo, spec, app, version, library, data_dir):
    if mod_library.ICONS not in library.state['order']:
        return ()
    now = icons_mod.current(repo, app, version, library, Path(data_dir) / spec.data_folder,
                            Path(data_dir) / 'Builder/controls-tab.json', spec.id)
    return (mod_library.ICONS,) if icons_mod.status(library, now) == 'outdated' else ()


def _recheck(repo, app, version, library):
    """C1b: the mods validated by older rules, checked again once; the enabled ones it switched off."""
    stale = [m for m in library.state['order'] if mod_library.validation(library, m).rules != mod_tools.RULES]
    if not stale or not mod_tools.app_index(app, version).is_file():
        return ()                           # no index (an app being replaced): the next full read checks them
    enabled = list(library.state['enabled'])
    mod_library.revalidate(repo, app, version, library, stale)
    mod_library.save(library)
    return tuple((library.state['names'].get(m, m), mod_library.validation(library, m).versions)
                 for m in enabled if m not in library.state['enabled'])


def _library(repo, spec, version, data_dir):
    _, folder_tool = mod_tools.tools(repo, version)
    return mod_library.open_library(Path(data_dir) / spec.data_folder, version, folder_tool.mods_folder(version))


def change(repo, spec, app, data_dir, action, *args):
    """One library change, then the new state."""
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    if action == 'add':
        runner, folder, cancel, *pick = args
        try:
            made = mod_add.add(runner, repo, app, LATEST[spec.id], library, folder, cancel=cancel,
                               pick=pick[0] if pick else None)
        except mod_find.Refused as refused:
            return replace(read_state(repo, spec, app, data_dir, full=False), refused=(refused.reason, refused.detail))
        picked = Path(folder).stem if Path(folder).is_file() else Path(folder).name
        return replace(read_state(repo, spec, app, data_dir, full=False), added=(picked, len(made)))
    elif action == 'code':
        mod_id, on = args
        mod_code.set_code(library, mod_id, on, mod_library.validation(library, mod_id))
        mod_library.save(library)
    elif action == 'remove':
        mod_library.remove(library, *args)
    elif action == 'enable':
        mod_id, on = args
        if on and not mod_library.validation(library, mod_id).valid:      # one TKMM could not read before may read now
            mod_add.reimport(repo, app, LATEST[spec.id], library, mod_id)
        mod_library.set_enabled(library, mod_id, on)
    elif action == 'move':
        mod_library.move(library, *args)
    elif action == 'remove_backups':
        mod_library.remove_backups(library, *args)
    else:
        raise ValueError(f'unknown mods action {action!r}')
    return read_state(repo, spec, app, data_dir, full=False)


def live(repo, spec, app, data_dir, outfits=False):
    """{mod id: {'files', 'in_game'}}: each library mod's files (romfs/ and exefs/) and how many of their paths the folder
    the game reads lists in its manifest (the 角色替换 page's "已生效": every one of them there, 2026-12-05). A path
    present may hold a merge of several mods (the size table, a TKMM merge), so in_game says it is there, not whose."""
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    listed = set()
    manifest = Path(library.load) / 'manifest.tsv'
    if manifest.is_file():
        for line in manifest.read_text(encoding='utf-8', errors='replace').splitlines():
            if line and not line.startswith('#'):
                listed.add(line.split('\t', 1)[0])
    out = {}
    reader = mod_outfits.text_reader(repo, app, LATEST[spec.id]) if outfits else None
    named = mod_outfits.names(repo, app, LATEST[spec.id], reader) if outfits else {}
    chinese = os.environ.get('MNG_LANG', '').startswith('zh')
    for mod_id in library.state['order']:
        files = in_game = 0
        for part in ('romfs', 'exefs'):
            root = library.path(mod_id) / part
            for path in (p for p in root.rglob('*') if p.is_file()) if root.is_dir() else ():
                files += 1
                in_game += (path.relative_to(root).as_posix() if part == 'romfs' else f'exefs/{path.relative_to(root).as_posix()}') in listed
        out[mod_id] = {'files': files, 'in_game': in_game}
        if outfits:                                         # what to wear to see it (mod_outfits)
            romfs = library.path(mod_id) / 'romfs'
            out[mod_id]['wear'] = mod_outfits.wear(mod_outfits.pieces(romfs), named, chinese,
                                                   mod_outfits.mod_names(romfs, reader[1]))
    return out


def contents(repo, spec, app, data_dir, folder):
    """The mods in a folder or an archive to choose from (mod_add.contents); mod_find.Refused when none is usable."""
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    return mod_add.contents(repo, app, LATEST[spec.id], library, folder)


def apply(repo, spec, app, data_dir):
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    return mod_applied.apply_and_record(repo, spec, app, LATEST[spec.id], library, data_dir)


def stage_apply(repo, spec, app, data_dir):
    """Apply's work before the swap, while the game plays (mod_library.apply stage; Ocarina of Time's in-game install)."""
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    return mod_applied.apply_and_record(repo, spec, app, LATEST[spec.id], library, data_dir, stage=True)


@dataclass(frozen=True)
class IconsResult:
    ok: bool
    reason: str = ''                # '' or: running, invalid, a build or venv step (icons_mod, icons_env), apply's
    detail: str = ''
    applied: object = None          # mod_library.ApplyResult


def install_icons(repo, spec, app, data_dir, work, made_from, switch_off):
    """E6 S6.3 B5: the made icons mod into the library (the caller holds the Mods page's lock), then Apply."""
    if game_state.game_running(Path(data_dir) / spec.data_folder):
        shutil.rmtree(work, ignore_errors=True)
        return IconsResult(False, 'running')
    library = _library(repo, spec, LATEST[spec.id], data_dir)
    v = icons_mod.install(repo, app, LATEST[spec.id], library, Path(work), made_from, switch_off)
    if not v.valid:
        return IconsResult(False, 'invalid', v.reason)
    r = mod_applied.apply_and_record(repo, spec, app, LATEST[spec.id], library, data_dir)
    return IconsResult(r.ok, r.reason, '', r)


@dataclass(frozen=True)
class ClarityResult:
    ok: bool
    reason: str = ''                # '' or: not_supported, running, invalid, build, apply's (mod_library.ApplyResult)
    detail: str = ''
    applied: object = None          # mod_library.ApplyResult
    report: dict | None = None      # clarity_mod.build's {pack: {palettes, changed, inherited}}


def clarity(repo, spec, app, data_dir, preset, caves):
    """The 画面清晰度 page's choice (the caller holds the Mods page's lock): preset None (原版) takes the clarity mod out,
    a preset makes it from this app's game files into the library (clarity_mod), then Apply. Tears of the Kingdom 1.4.3 and
    its Nintendo Switch 2 Edition, whose three packs (Pack/ZsDic, EnvPalette, CavePalette .pack.zs) are 1.4.3's byte for
    byte (2026-12-12: the same sizes and SHA-256 read from both apps; no NVN2 palette pack in its RomFS)."""
    version = LATEST[spec.id]
    if spec.id not in CLARITY_GAMES or game_state.app_version(app) != version:
        return ClarityResult(False, 'not_supported')
    if game_state.game_running(Path(data_dir) / spec.data_folder):
        return ClarityResult(False, 'running')
    library = _library(repo, spec, version, data_dir)
    report = None
    if preset is None:
        clarity_mod.remove(library)
    else:
        try:
            work, report = clarity_mod.build(repo, app, version, library, preset, caves)
        except clarity_mod.ClarityError as e:
            return ClarityResult(False, 'build', str(e))
        v = clarity_mod.install(repo, app, version, library, work, preset, caves)
        if not v.valid:
            return ClarityResult(False, 'invalid', v.reason)
    r = mod_applied.apply_and_record(repo, spec, app, version, library, data_dir)
    return ClarityResult(r.ok, r.reason, '', r, report)


def clarity_state(repo, spec, app, data_dir):
    """{'preset', 'caves'} of the clarity mod in force, or None (原版)."""
    return clarity_mod.current(_library(repo, spec, LATEST[spec.id], data_dir))
