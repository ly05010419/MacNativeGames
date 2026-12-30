"""main's own mod tools, used by the Mods tab (S5.2): whether a version's mods are supported, validating a mod against
the built app, and re-checking the load folder after a build. The model: no Tk.

Each game's own make_mod_manifest.py and mod_folder.py (standard library only) are imported and called in-process, so the
builder validates exactly as main installs: games/totk/scripts for Tears of the Kingdom and Breath of the Wild,
games/oot/scripts for Ocarina of Time (version oot, 2026-12-04; SCRIPTS), each loaded under its own module name.
- supported: by behaviour (O5): the version is in make_mod_manifest.APP_VERSIONS and mod_folder.mods_folder(version)
  is that game's own folder. BotW 1.9.0 turns on by itself when main's tools know it.
- validate: make_mod_manifest.manifest() on the mod's romfs/ against the app's RomFS, with the app's own overlays and
  the merges main()'s --check would do. Not valid when a path is misspelt (wrong case), or when it replaces no file of
  the game: it only adds files (a folder one level off, or another game), or everything it changes the app already
  replaces (that needs a build with this mod). The heap table is not one of those: a mod's own heap sizes go to the load
  folder's .heap, which the game loads in place of the app's (make_mod_manifest heap_tables, #2551). A code part
  (exefs/) is only marked: each .pchtxt's @nsobid (and an .ips named after a build id) compared on its first 32 hex
  digits with 1.4.3's main key in the repo's own table
  (third_party/d2r/patch_nso.py, under "added in TOTK 1.4.3"), the same comparison mod_exefs makes with a 16-byte id.
- recheck: the load folder's manifest.tsv, .heap and .texture-pack compared with what make_mod_manifest would write for the
  current app and the player's installed texture pack.
- S5.5 C1: a mod made for another version. A family is a RomFS name with its Product.<n> replaced by Product.*; when the
  mod holds a family the app has, with other numbers and none of the app's, it is not valid (other_version, the versions
  named); when it holds the app's number too, the other ones are only noted (other_ignored). RULES stamps each stored
  validation, so mods checked by older rules are checked again (controller_mods)."""
from dataclasses import dataclass
import hashlib
import inspect
import os
from pathlib import Path
import re
import stat
import sys

SCRIPTS = 'games/totk/scripts'     # Tears of the Kingdom and Breath of the Wild
GAME_SCRIPTS = {'oot': 'games/oot/scripts',          # a game whose mod tools are its own copy, by version (its RomFS folder)
                'acnh121': 'games/acnh/scripts', 'acnh301': 'games/acnh/scripts', 'acnh303': 'games/acnh/scripts'}
ACNH_VERSIONS = ('acnh121', 'acnh301', 'acnh303')
RULES = 3                           # S5.5: the validation rules a stored validation was made with (3, 2026-12-14:
                                    # a mod's own heap table counts as a file it replaces, not as one the app takes)
PRODUCT = re.compile(r'\.Product\.(\d{3})(?=\.)')
VERSION_NAMES = {'100': '1.0.0', '110': '1.1.0', '111': '1.1.1', '112': '1.1.2', '120': '1.2.0', '121': '1.2.1',
                 '140': '1.4.0', '141': '1.4.1', '142': '1.4.2', '143': '1.4.3'}
KEY_SOURCE = 'games/totk/third_party/d2r/patch_nso.py'
# Another game's main build id, from its pinned version file (Ocarina of Time: the verified retail main's NSO header)
KEY_FILES = {'oot': 'games/oot/assets/expected-v131072.json', 'tk2': 'games/totk2/assets/expected-v1.4.3.json'}
KEY_COMMENT = 'Signed 32-bit offset tables added in TOTK 1.4.3'


# The Nintendo Switch 2 Edition (tk2) reads its own platform's files: its main names
# System/Resource/ResourceSizeTable.%s.%s.Nin_Ounce_NVN2.rsizetable (and Pack/Bootup.Nin_Ounce_NVN2.pack, ...), never the
# Switch 1 game's Nin_NX_NVN ones, though its RomFS holds them too (its 1.4.3 NX table is the Switch 1 game's, record for
# record: 379,283 hash records; its own has 379,228, 363,192 of the 377,580 both have the same size, 13,996 larger).
PLATFORMS = {'tk2': ('.Nin_NX_NVN.', '.Nin_Ounce_NVN2.')}   # version: (the platform the mods are made for, the one it reads)


TABLE = re.compile(r'^System/Resource/ResourceSizeTable\.Product\.[^/]*\.rsizetable\.zs$')   # restbl_merge.TABLE


def unread_on(version, index, paths):
    """The mod paths a game does not read (PLATFORMS): the mods' platform's files whose twin of the game's own platform is
    in its RomFS index. Size tables are carried (restbl_merge.carry_into), never unread."""
    if version not in PLATFORMS:
        return []
    made_for, reads = PLATFORMS[version]
    return [p for p in paths if made_for in p and not TABLE.match(p) and p.replace(made_for, reads) in index]


@dataclass(frozen=True)
class Validation:
    valid: bool
    reason: str = ''        # '' or: misspelt, other_version, only_adds, all_taken, all_unread, no_romfs, no_app_romfs
    replaced: int = 0
    added: int = 0
    taken: tuple = ()       # paths the app replaces itself: they need a build with this mod
    misspelt: tuple = ()
    code: str = 'none'      # none, ok, other_build, unchecked, whole_module
    versions: tuple = ()    # S5.5: the other versions its versioned files are for ('1.1.0', ...)
    other_ignored: bool = False     # S5.5: it also holds files for other versions, which the game ignores
    rules: int = 0
    unread: tuple = ()      # files the game does not read (unread_on: the Nintendo Switch 2 Edition's twins)          # RULES when it was made; 0 for a validation stored before S5.5


def game_tree(repo, version=''):
    """The game folder whose scripts serve version (the mod folder's install runs its make_mod_manifest.py there)."""
    return Path(repo) / Path(GAME_SCRIPTS.get(version, SCRIPTS)).parent


_LOADED = {}


def tools(repo, version=''):
    """make_mod_manifest and mod_folder of the game version's own scripts (imported once each). Tears of the Kingdom's
    keep their plain module names (other tools import them so); another game's are loaded from its folder under
    <game>_make_mod_manifest / <game>_mod_folder, so the two copies never shadow each other."""
    folder = GAME_SCRIPTS.get(version)
    if folder is None:
        scripts = str(Path(repo) / SCRIPTS)
        if scripts not in sys.path:
            sys.path.insert(0, scripts)
        import make_mod_manifest
        import mod_folder
        return make_mod_manifest, mod_folder
    key = (str(Path(repo).resolve()), folder)
    if key not in _LOADED:
        import importlib.util
        game = Path(folder).parent.name
        modules = []
        for name in ('make_mod_manifest', 'mod_folder'):
            spec = importlib.util.spec_from_file_location(f'{game}_{name}', Path(repo) / folder / f'{name}.py')
            module = importlib.util.module_from_spec(spec)
            sys.modules[spec.name] = module
            spec.loader.exec_module(module)
            modules.append(module)
        _LOADED[key] = tuple(modules)
    return _LOADED[key]


def supported(repo, spec, version):
    manifest_tool, folder_tool = tools(repo, version)
    own = Path.home() / 'Library/Application Support/MacNativeGames' / spec.data_folder / 'mods' / version
    return version in manifest_tool.APP_VERSIONS and Path(folder_tool.mods_folder(version)) == own


def main_key(repo):
    """1.4.3's main build id as the repository keeps it: 32 hex digits, the first 16 bytes of the 20."""
    text = (Path(repo) / KEY_SOURCE).read_text()
    found = re.search(re.escape(KEY_COMMENT) + r'.*?SIGNED_TABLES = \{\s*\'([0-9a-f]{32})\'', text, re.S)
    return found[1] if found else None


def other_key(repo, version):
    """The first 32 hex digits of main's build id from the game's pinned version file (main_build_id), or None."""
    import json
    source = KEY_FILES.get(version)
    if not source:
        return None
    try:
        found = json.loads((Path(repo) / source).read_text()).get('main_build_id', '')
    except (OSError, ValueError):
        return None
    return found[:32] if re.fullmatch(r'[0-9a-f]{40}', found or '') else None


def _build_id(raw):
    value = raw.strip().lower()
    if len(value) == 64 and value.endswith('0' * 24):
        value = value[:40]                           # some tools pad the 20-byte id with zeros to 32 bytes
    return value if re.fullmatch(r'[0-9a-f]{32}([0-9a-f]{8})?', value) else None


def code_check(repo, version, exefs):
    """'none' without exefs/, 'other_build' when a patch names another main, 'ok' when every named one is this version's
    (1.4.3's from the rewriter's table, Ocarina of Time's from its version file),
    'unchecked' when none names its build (an .ips called main) or the version has no key here; 'not_for_game' for
    Breath of the Wild (S9.2: its exefs/ is never used). The Nintendo Switch 2 Edition's main is another program than
    the Switch 1 game's: a 1.4.3 patch names 1.4.3's build and is 'other_build' there (2026-12-13: merged as 1.4.3's,
    build_app.step_code_ns2)."""
    exefs = Path(exefs)
    if not exefs.is_dir():
        return 'none'
    if version.startswith('botw') or version == 'bw2' or version in ACNH_VERSIONS:
        return 'not_for_game'                        # S9.2: code mods are merged for Tears of the Kingdom and OoT only
    if (exefs / 'main').is_file():
        return 'whole_module'                        # S5.4 R3: mod_exefs refuses a whole replacement main
    key = main_key(repo) if version == 'v143' else other_key(repo, version)
    ids = []
    for path in sorted(exefs.iterdir()):
        if path.suffix == '.pchtxt':
            line = next((ln for ln in path.read_text(errors='replace').splitlines() if ln.startswith('@nsobid-')), '')
            ids.append(_build_id(line[len('@nsobid-'):]) if line else None)
        elif path.suffix in ('.ips', '.ips32') and path.stem.lower() != 'main':
            ids.append(_build_id(path.stem))
    named = [i for i in ids if i]
    if key is None or not named:
        return 'unchecked'
    return 'ok' if all(i[:32] == key for i in named) else 'other_build'


_AOC_SHA_CACHE = {}   # (st_dev, st_ino, st_ctime_ns, st_mtime_ns, st_size) -> sha256_hex


def _file_sha256_cached(path):
    with open(path, 'rb') as f:
        before = os.fstat(f.fileno())
        if not stat.S_ISREG(before.st_mode):
            raise ValueError(f'{path} is not a regular file')
        key = (before.st_dev, before.st_ino, before.st_ctime_ns, before.st_mtime_ns, before.st_size)
        cached = _AOC_SHA_CACHE.get(key)
        if cached is not None:
            return cached
        digest = hashlib.sha256()
        for block in iter(lambda: f.read(8 << 20), b''):
            digest.update(block)
        after = os.fstat(f.fileno())
        after_key = (after.st_dev, after.st_ino, after.st_ctime_ns, after.st_mtime_ns, after.st_size)
        if after_key != key:
            raise ValueError(f'{path} changed while verifying SHA-256')
    out = digest.hexdigest()
    if len(_AOC_SHA_CACHE) > 32:
        _AOC_SHA_CACHE.clear()
    _AOC_SHA_CACHE[key] = out
    return out


def verify_aocup(manifest_tool, app, version, required=True):
    """Shared bw2 Upgrade Pack (aoc/3) validator used by both mod_botw and mod_tools: verifies index/image pair,
    non-empty files, required build/game-data/bw2/aoc-config.txt presence, AOC3_IMAGE_SIZE, AOC3_INDEX_SHA256,
    AOC3_IMAGE_SHA256 (cached by mtime+size), and strict RomFS index bounds against image_size."""
    if version != 'bw2':
        return None
    aocup = Path(app) / 'Contents/Resources/totk/extracted' / version / 'aoc/3'
    idx_path, img_path = aocup / 'runtime-index.bin', aocup / 'romfs.bin'
    if not idx_path.is_file() or not img_path.is_file():
        if not required and not idx_path.exists() and not img_path.exists():
            return None
        raise ValueError('the app has no complete Upgrade Pack (aoc/3) to merge with')
    idx_size, img_size = idx_path.stat().st_size, img_path.stat().st_size
    if idx_size == 0 or img_size == 0:
        raise ValueError('the Upgrade Pack (aoc/3) index or image is empty')
    cfg_path = Path(app) / 'Contents/Resources/totk/build/game-data' / version / 'aoc-config.txt'
    if not cfg_path.is_file():
        raise ValueError('the Upgrade Pack (aoc/3) config (aoc-config.txt) is missing')
    kv = {}
    for line in cfg_path.read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        parts = line.split(None, 1)
        if len(parts) != 2:
            raise ValueError('malformed aoc-config.txt line')
        kv[parts[0]] = parts[1].strip()
    try:
        mask = int(kv['AOC_PRESENT_MASK'], 0)
        want_size = int(kv['AOC3_IMAGE_SIZE'], 0)
        want_idx_sha = kv['AOC3_INDEX_SHA256']
        want_img_sha = kv['AOC3_IMAGE_SHA256']
    except (KeyError, ValueError) as e:
        raise ValueError(f'incomplete aoc-config.txt ({e})') from None
    if not ((mask >> 2) & 1):
        raise ValueError('aoc-config.txt does not list Upgrade Pack (aoc/3)')
    if not re.fullmatch(r'[0-9a-f]{64}', want_idx_sha) or not re.fullmatch(r'[0-9a-f]{64}', want_img_sha):
        raise ValueError('aoc-config.txt has invalid AOC3 SHA-256 record')
    if img_size != want_size:
        raise ValueError(f'the Upgrade Pack (aoc/3) image size ({img_size}) does not match aoc-config.txt ({want_size})')
    if _file_sha256_cached(idx_path) != want_idx_sha:
        raise ValueError('the Upgrade Pack (aoc/3) index does not match aoc-config.txt')
    if _file_sha256_cached(img_path) != want_img_sha:
        raise ValueError('the Upgrade Pack (aoc/3) image SHA-256 does not match aoc-config.txt')
    return manifest_tool.read_index(idx_path, image_size=img_size), img_path


def _call_read_index(manifest_tool, index_path, image_size=None):
    params = inspect.signature(manifest_tool.read_index).parameters
    if 'image_size' in params:
        return manifest_tool.read_index(index_path, image_size=image_size)
    return manifest_tool.read_index(index_path)


def _read_volume_index(manifest_tool, index_path):
    img = index_path.with_name('romfs.bin')
    img_size = img.stat().st_size if img.is_file() else None
    return _call_read_index(manifest_tool, index_path, image_size=img_size)


def _read_aocup_index(manifest_tool, app, version):
    """Read bw2's Upgrade Pack (aoc/3) index through the shared pairing validator."""
    verified = verify_aocup(manifest_tool, app, version, required=False)
    return verified[0] if verified is not None else None


def _all_names(repo, app, version):
    """Every path known to the app's read-only volumes (base RomFS plus bw2's aocup: Upgrade Pack)."""
    manifest_tool, _ = tools(repo, version)
    index = _app_romfs(app, version) / 'runtime-index.bin'
    names = set(_read_volume_index(manifest_tool, index)) if index.is_file() else set()
    aocup_idx = _read_aocup_index(manifest_tool, app, version)
    if aocup_idx is not None:
        names |= set(aocup_idx)
    return names


def top_folders(repo, app, version):
    """The app RomFS's top-level folder names (S5.4 C1: what a flat RomFS mod may hold), from its index."""
    return {name.split('/', 1)[0] for name in _all_names(repo, app, version)}


def _app_romfs(app, version):
    if version in ACNH_VERSIONS:
        return Path(app) / 'Contents/Resources/game/romfs'
    return Path(app) / 'Contents/Resources/totk/extracted' / version / 'romfs'


def app_index(app, version):
    """The app's RomFS index (runtime-index.bin); validating needs it."""
    return _app_romfs(app, version) / 'runtime-index.bin'


def _found(repo, app, version, folder):
    """make_mod_manifest's Manifest for folder against the app, built as its main() does for --check."""
    manifest_tool, _ = tools(repo, version)
    romfs = _app_romfs(app, version)
    index = _read_volume_index(manifest_tool, romfs / 'runtime-index.bin')
    replaced = manifest_tool.app_overlays(Path(app), version)
    _, patches = manifest_tool.build_patches(romfs)
    merged = {}
    for name, build_sha in patches.items():
        present = (folder / name).is_file() or (folder / (name + manifest_tool.KEPT)).is_file()
        if name in index and present and manifest_tool.changes_original(name, folder, romfs, index):
            merged[name] = build_sha
    heap = getattr(manifest_tool, 'app_heap_table', None)   # a mod's own heap table goes to .heap (#2551)
    if heap is None:
        return manifest_tool.manifest(folder, romfs, [], replaced, merged)
    return manifest_tool.manifest(folder, romfs, [], replaced, merged, heap(Path(app), version))


def other_versions(mod_romfs, app_names):
    """(the other versions, sorted; whether files for other versions sit beside the app's) for a mod's RomFS (B4)."""
    def families(names):
        found = {}
        for name in names:
            match = PRODUCT.search(name)
            if match:
                found.setdefault(PRODUCT.sub('.Product.*', name, count=1), set()).add(match[1])
        return found
    app = families(app_names)
    mod = families(p.relative_to(mod_romfs).as_posix() for p in Path(mod_romfs).rglob('*') if p.is_file())
    other, ignored = set(), False
    for family, numbers in mod.items():
        if family not in app or not numbers - app[family]:
            continue
        if numbers & app[family]:
            ignored = True
        else:
            other |= numbers - app[family]
    if other:                                   # the range: its other versioned files too (older names differ, such
        for family, numbers in mod.items():     # as a size table without .Nin_NX_NVN)
            if family not in app:
                other |= numbers
    return tuple(VERSION_NAMES.get(n, n) for n in sorted(other)), ignored


def _case_rename(path, name):
    """path renamed to name in its folder, through a temporary name: on a case-insensitive disk a rename that changes
    only the case is otherwise a no-op."""
    temporary = path.with_name(path.name + '.case')
    path.rename(temporary)
    temporary.rename(path.with_name(name))


def _spell_folders(root, parts):
    """The folders root/parts[0]/parts[1]/..., made or renamed to exactly this spelling."""
    folder = root
    for part in parts:
        same = [p for p in folder.iterdir() if p.name.lower() == part.lower() and p.is_dir()] if folder.is_dir() else []
        if same and same[0].name != part and not (folder / part).is_symlink():
            if len(same) == 1:
                _case_rename(same[0], part)
        folder = folder / part
        folder.mkdir(exist_ok=True)


SPELLING_FIXED = re.compile(r'^(v\d{3}|botw\d{3}|bw2)$')   # Tears of the Kingdom; Breath of the Wild (user 2026-12-05) and NS2 Edition


def spelling_fixed(version):
    """The games whose mods are renamed to the game's spelling when added: no two of their files differ only in case
    (Tears of the Kingdom 1.4.3: 0 of 304,243; Breath of the Wild 1.9.0: 0 of 41,062; GameBanana's Golden Wolf for BotW
    has model/ for the game's Model/)."""
    return bool(SPELLING_FIXED.match(version))


def game_spelling(repo, app, version, mod_romfs):
    """Rename the mod's files whose path differs from a game file's only in upper / lower case to the game's spelling
    (user 2026-12-04, GameBanana's second most liked character mod has TexToGo/Armor_200_Lower_spm.txtg for the game's
    _Spm): on the console the mod sits on a case-insensitive SD card and on a PC emulator on a case-insensitive disk,
    so the game reads it as its own file there; here the runtime looks paths up exactly. Unambiguous: the game has no
    two files differing only in case (Tears of the Kingdom 1.4.3: 0 of 304,243; such a name is left as it is). The
    (old, new) paths renamed."""
    mod_romfs = Path(mod_romfs)
    index = _all_names(repo, app, version)
    folded = {}
    for name in index:
        folded.setdefault(name.lower(), []).append(name)
    renamed = []
    for file in sorted(p for p in mod_romfs.rglob('*') if p.is_file() and not p.is_symlink()):
        name = file.relative_to(mod_romfs).as_posix()
        game = folded.get(name.lower(), [])
        if name in index or len(game) != 1:
            continue
        target = mod_romfs / game[0]
        if target.exists() and not target.samefile(file):
            continue                                   # both spellings came with the mod: left for the check to name
        _spell_folders(mod_romfs, Path(game[0]).parent.parts)
        moved = target.parent / file.name               # the folder renamed above may have moved it
        if not moved.exists():
            file.rename(moved)
        if moved.name != target.name:
            _case_rename(moved, target.name)
        renamed.append((name, game[0]))
    for folder in sorted((p for p in mod_romfs.rglob('*') if p.is_dir()), key=lambda p: len(p.parts), reverse=True):
        if not any(folder.iterdir()):
            folder.rmdir()                             # a wrongly spelt folder emptied by the renames
    return renamed


def validate(repo, app, version, mod_dir):
    code = code_check(repo, version, Path(mod_dir) / 'exefs')
    romfs = Path(mod_dir) / 'romfs'
    if not romfs.is_dir():
        return Validation(False, 'no_romfs', code=code, rules=RULES)
    index = _app_romfs(app, version) / 'runtime-index.bin'
    if not index.is_file():
        return Validation(False, 'no_app_romfs', code=code, rules=RULES)
    found = _found(repo, app, version, romfs)
    # the heap table a mod changes counts as a file it replaces: the game loads its sizes (make_mod_manifest heap_tables)
    manifest_tool = tools(repo, version)[0]
    names = _read_volume_index(manifest_tool, index)
    aocup_idx = _read_aocup_index(manifest_tool, app, version)
    aocup_names = set(aocup_idx) if aocup_idx is not None else set()
    aocup_folded = {}
    for p in aocup_names:
        aocup_folded.setdefault(p.lower(), []).append(p)
    aocup_replaced = sum(1 for p in found.added if p in aocup_names)
    aocup_misspelt = [p for p in found.added if p not in aocup_names and p.lower() in aocup_folded]
    added = len(found.added) - aocup_replaced - len(aocup_misspelt)
    replaced = len(found.lines) - len(found.added) + aocup_replaced + bool(getattr(found, 'heap', None))
    taken = tuple(sorted(found.taken))
    misspelt = tuple(name for name, _ in found.misspelt) + tuple(aocup_misspelt)
    versions, ignored = other_versions(romfs, names)
    unread = tuple(unread_on(version, names, (line.split('\t', 1)[0] for line in found.lines
                                              if line.split('\t', 1)[0] not in found.added)))
    replaced -= len(unread)
    if misspelt:
        reason = 'misspelt'
    elif versions:
        reason = 'other_version'
    elif replaced == 0:
        reason = 'all_unread' if unread else 'all_taken' if taken else 'only_adds'
    else:
        reason = ''
    return Validation(not reason, reason, replaced, added, taken, misspelt, code, versions, ignored, RULES, unread)


def recheck(repo, app, version, load):
    """True when the load folder's manifest.tsv, or the tables beside it, are no longer what make_mod_manifest would write
    for this app: the app's output overlays the heap tables (.heap) were made from changed with a build, the mods were
    applied before the memory their fonts need was counted, or the player installed another texture pack than the one the
    tables of .texture-pack were merged with."""
    manifest_tool, _ = tools(repo, version)
    written = Path(load) / 'manifest.tsv'
    if not written.is_file():
        return False
    found = _found(repo, app, version, Path(load))
    if manifest_tool.manifest_text(found) != written.read_text():
        return True
    if not hasattr(manifest_tool, 'heap_tables_held'):
        return False
    load, romfs = Path(load), _app_romfs(app, version)
    try:
        heap = manifest_tool.app_heap_table(Path(app), version)
        fonts, _ = manifest_tool.font_growth(load, romfs, found, heap, version)
        want = manifest_tool.heap_tables(load, Path(app), version, romfs, found, heap, fonts)
        return want != manifest_tool.heap_tables_held(load) or \
            manifest_tool.pack_tables_stale(load, found, manifest_tool.installed_pack(version), want, heap)
    except (OSError, ValueError):
        return True                             # Apply says why
