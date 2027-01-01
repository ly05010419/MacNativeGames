#!/usr/bin/env python3
"""MacNativeGames: turn your own XCI or NSP into a native Mac app or iPhone/iPad IPA.

    python3 build_app.py <game.xci|game.nsp> -k <prod.keys> [--platform macos|ios|visionos] [-o <output>] [--work <folder>]
                         [--update <update.nsp>] [--dlc <dlc.nsp> ...] [--mod <mod folder> [--install-mod-romfs]]

Supported: TOTK base 1.0.0 (0100F2C0115B6000), XCI or NSP; optional --update with a supported cumulative update.
Also Breath of the Wild (01007EF00011E000, games/botw), in two forms: 1.6.0 as one card image holding the base game, the update
and the add-on content, which needs --shared-fonts (the six .bfttf files a Tears of the Kingdom build extracted into its work
folder, extracted/firmware/shared-fonts); or 1.9.0 as a base NSP with --update <the 1.9.0 update NSP> and fonts from --firmware
or --shared-fonts as for a Tears of the Kingdom NSP. A card image may also hold the 1.9.0 update (PR #682): the version is
then told by its verified ExeFS hashes. With a separate update (1.9.0, or the 1.6.0 update NSP) the add-on content
(DLC) comes from --dlc <pack.nsp>, repeated for the two packs (01007EF00011F001, 01007EF00011F002), each one optional and
checked against its pin; a card image brings its own. Its startup shaders come from its game data and its own shared shader list
(games/botw/assets/shader_list.tsv). The game is recognised by the title IDs in the file, never by the file name.
NSPs need common tickets (unless rights-free) and a separate shared-font source. iOS builds are unsigned IPAs for sideloading and require Xcode 26+ and network access to fetch pinned tools and build device libraries.
Nothing from the game is in this repository; everything is made from your files on your Mac. Key values are never printed.

Steps (each one checked against games/totk/assets/expected-v<version>.json, so a damaged dump or another version stops the
build at the first wrong file; a different dump of the same version is accepted — main.npdm by Nintendo's ACID
signature, or signed again by a dump tool once all four code modules match, shared fonts by valid BFTTF structure):
  1. code: ExeFS out of the XCI or NSP, a mod's main-module code patches merged when --mod is given
     (games/totk/scripts/mod_exefs.py, after checking them against the sites the app patches itself,
     games/totk/scripts/patch_sites.py), the three code modules rewritten for Apple silicon
     (games/totk/third_party/d2r)
  2. data: RomFS (17 GB), the system shared fonts (from XCI firmware or an explicit font source), the RomFS overlays
  3. shaders: SPIRV-Cross (fetched at a pinned commit, compiled with clang) and the shader translator, which ships
     ready-made as a native program (games/totk/prebuilt/macos-arm64: vendor/ryujinx + patches + Service.cs, made with
     games/totk/tools/totk_xlate/publish_native.sh); startup shaders are extracted from your selected RomFS and
     translated into a bundled seed, ready for GPU warm-up even with an empty cache on the first launch
  4. the game binary and either a macOS app bundle or an unsigned iPhone/iPad IPA (large game data is cloned when possible);
     for the Mac the startup shaders are then compiled once into this Mac's Metal cache (about 12 minutes for 1.4.3 on an M4 Max), so the
     first start does not compile them in the background (games/totk/tools/warm_metal_cache.m); with --mod
     --install-mod-romfs the player's mod folder for this version is replaced by the mod's RomFS files and its manifest
     (games/totk/scripts/mod_folder.py, games/totk/scripts/make_mod_manifest.py), so the build is playable with the mod as
     it stands - the flag is required because that folder may hold files of the player's own (they are kept next to it
     as <version>.backup-<date>-<time>)

Every intermediate file is in the work folder (default: the one the app at -o records, else
<the folder above the apps folder>/MacNativeGames-work/<game>, as MNG Launcher uses; default_work); a second run reuses
what is already done and correct. A newer runtime from this repository goes into an app this script made without its game files:
update_runtime.py "<the app>". Mac saves, shader cache and logs go to the user's Library folders; iOS keeps saves
and the writable shader cache in the app's Documents container.

Needs for Mac: macOS 26 or later on Apple silicon, the Xcode command line tools and Python 3.14 (python.org's installer,
    or Homebrew's python@3.14). opus, libvpx and dav1d are built from pinned sources by the build itself.
For iPhone/iPad: Xcode 26+ with iOS/Metal toolchains (XcodeGen, CMake and Ninja are pinned downloads of the build).
Optional: Xcode's Metal toolchain (xcodebuild -downloadComponent MetalToolchain) compiles the startup shaders into the
app, so moving or rebuilding it does not repeat that work at launch.
"""
import os, sys
# No bytecode from this command or from any Python it starts: a work folder's environment can run the Python inside the
# signed MNG Launcher.app, and a .pyc file written there breaks the app's seal (tests/test_python_no_bytecode.py).
sys.dont_write_bytecode, os.environ['PYTHONDONTWRITEBYTECODE'] = True, '1'
import argparse, concurrent.futures, contextlib, ctypes, errno, glob, hashlib, itertools, json, platform, plistlib, re, shutil, stat, struct, subprocess, threading, time, traceback
from pathlib import Path

REPO = Path(__file__).resolve().parent
GAME = REPO / 'games/totk'
sys.path.insert(0, str(GAME/'scripts'))
import mod_folder                  # noqa: E402  the player's RomFS mod folder: replaced only when --install-mod-romfs is given
EXPECTED = json.loads((GAME / 'assets/expected-v1.0.0.json').read_text())
UPDATED121 = json.loads((GAME / 'assets/expected-v1.2.1.json').read_text())
UPDATED143 = json.loads((GAME / 'assets/expected-v1.4.3.json').read_text())
VERSIONS = {'v0': EXPECTED, 'v121': UPDATED121, 'v143': UPDATED143}   # 1.1.2 (v112) removed 2026-11-02
UPDATES = ('v121', 'v143')
# Breath of the Wild (games/botw; botw.md in the Tears of the Kingdom project): 1.6.0 as one card image with the base game, the
# update and the add-on content; 1.9.0 as a base NSP plus the 1.9.0 update NSP, or a card image holding that update. The game is
# chosen by the title IDs of the NCAs in the game file, never by its name.
BOTW = REPO / 'games/botw'
BOTW160 = json.loads((BOTW / 'assets/expected-v1.6.0.json').read_text())
BOTW190 = json.loads((BOTW / 'assets/expected-v1.9.0.json').read_text())
BOTW_LIST = BOTW / 'assets/shader_list.tsv'   # the game's shared shader list (docs/shader-list.md)
VERSIONS['botw160'] = BOTW160
VERSIONS['botw190'] = BOTW190
TITLES = {'0100F2C0115B6000': 'totk', '01007EF00011E000': 'botw'}
# Per game: app name, bundle identifier, executable name (= the player's data folder under
# ~/Library/Application Support/MacNativeGames, games/totk/runtime/game_version.h GAME_FOLDER)
APPS = {'totk': ('Tears of the Kingdom', 'org.macnativegames.totk', 'TOTK'), 'botw': ('Breath of the Wild', 'org.macnativegames.botw', 'BotW')}
# Switch 2 games (docs/ns2-port.md), built from a dump folder (base/, updates/<version>/ with exefs/ and romfs/, as Switch 2
# dumpers write it; no keys): the title ID in its main.npdm picks the game. Per game: the work folder name of its version
# (runtime/game_version.h TOTK_GAME_DIR), its repository folder (expected values, shared shader list) and the defines
# its launcher is compiled with. The app's executable is the player's data folder name (game_version.h GAME_FOLDER).
# own_translator: the game's shaders are translated by its own translator, prebuilt/macos-arm64/totk_xlate in its repository
# folder (game_translator; built by games/totk/tools/totk_xlate/publish_native.sh with that folder's totk_xlate.patches),
# not by games/totk's, so a fix only its shaders need makes no other game's players translate theirs again (2026-12-11).
# own_device_translator: the same for the iPhone / iPad on-device translator static library (prebuilt/ios-arm64/libtotk_xlate.a,
# game_device_translator; built by games/totk/tools/totk_xlate/publish_ios_lib.sh with that folder's libtotk_xlate.patches).
POKOPIA = REPO / 'games/pokopia'
NS2 = {'0400A3A01EE4C000': dict(version='pkp', folder=POKOPIA, update='655360', expected='expected-v2.0.1.json',
                                depth_mode='zero', defines=['-DGAME_POKOPIA=1', '-DGAME_NS2=1']),
       '040074A01BF12000': dict(version='dkb', folder=REPO / 'games/dkb', update='458752', expected='expected-v458752.json',
                                depth_mode='minus-w', defines=['-DGAME_DKB=1', '-DGAME_NS2=1'], own_translator=True),
       # Tears of the Kingdom, Nintendo Switch 2 Edition 1.4.3: its .nup has one program package (0400F2C0115B6001, version
       # 0) whose RomFS already holds the upgrade pack's files (add-on 0100F2C0115B7001, every file the same), so no add-on
       # is imported. The key is the application (program ID & ~0xFFF), as tools/nup_title.py reads a .nup.
       # Its depth mode is the one its device setup sets: the game log's "[nvn] 深度模式 近=-w（GL）" (two boots, 2026-12-10).
       '0400F2C0115B6000': dict(version='tk2', folder=REPO / 'games/totk2', update='0', expected='expected-v1.4.3.json',
                                depth_mode='minus-w', defines=['-DGAME_TOTK2=1', '-DGAME_NS2=1'],
                                own_translator=True, own_device_translator=True),
       # Breath of the Wild, Nintendo Switch 2 Edition 1.9.0: program 04007EF00011E001. Its add-on packs keep the Switch 1
       # game's title IDs (aoc_title): the two expansion pass packs and the upgrade pack, which the game cannot do without.
       # Its depth mode is NVN's default: it never calls nvnDeviceSetDepthMode (no "[nvn] 深度模式" in a game log that
       # reaches the Shrine of Resurrection, 2026-12-16).
       '04007EF00011E000': dict(version='bw2', folder=REPO / 'games/botw2', update='1114112', expected='expected-v1.9.0.json',
                                aoc_title='01007EF00011E000',
                                depth_mode='minus-w', defines=['-DGAME_BOTW2=1', '-DGAME_NS2=1'],
                                own_translator=True, own_device_translator=True),
       '0400380020056000': dict(version='splr', folder=REPO / 'games/splr', update='65536', expected='expected-v65536.json',
                                depth_mode='minus-w', defines=['-DGAME_SPLR=1', '-DGAME_NS2=1'], own_translator=True)}
for _g in NS2.values():
    VERSIONS[_g['version']] = json.loads((_g['folder'] / 'assets' / _g['expected']).read_text())
# The heap overlays of a Switch 2 game's larger canvases (scripts/make_output_res_overlay.py --version <v> <size>):
# Bananza's 2K and 4K; the NS2 Edition's 4K only, its own heaps hold 2560x1440 (games/totk/runtime/tk2_canvas.h).
NS2_OUTPUT_OVERLAYS = {'dkb': ('2560x1440', '3840x2160'), 'tk2': ('3840x2160',)}
# Switch 2 games whose build ships RomFS patches (scripts/make_romfs_patches.py --version <v>): quick-menu capture
# timing on Common.Product.140.Nin_Ounce_NVN2.blarc.zs and DmF_SY_GameOver.bfevfl.zs.
NS2_ROMFS_PATCHES = ('tk2',)


def ios_ns2_output_overlays(sizes):
    """Filter macOS-only 4K/5K heap overlays on iOS while keeping required smaller tables (DKB 2560x1440)."""
    return tuple(s for s in sizes if s not in ('3840x2160', '5120x2880'))
APPS['pkp'] = ('Pokémon Pokopia', 'org.macnativegames.pokopia', 'Pokopia')
APPS['dkb'] = ('Donkey Kong Bananza', 'org.macnativegames.bananza', 'Bananza')
APPS['tk2'] = ('Tears of the Kingdom NS2', 'org.macnativegames.totk2', 'TOTK2')   # its own app and data: never the Switch 1 app's
APPS['bw2'] = ('Breath of the Wild NS2', 'org.macnativegames.botw2', 'BotW2')   # as above
APPS['splr'] = ('Splatoon Raiders', 'org.macnativegames.splatoonraiders', 'SplatoonRaiders')
PLAYER_CHEAT_BUILDS = frozenset({
    ('totk', 'v0'), ('totk', 'v121'), ('totk', 'v143'),
    ('botw', 'botw160'), ('botw', 'botw190'), ('tk2', 'tk2'), ('oot', 'oot'),
})


def ns2_game(version):
    """The Switch 2 game of a version folder name, or None."""
    return next((g for g in NS2.values() if g['version'] == version), None)


def game_translator(tree, version=None):
    """The shader translator that translates a version's shaders: a Switch 2 game with its own (NS2 own_translator) has it
    in its repository folder, every other game uses games/totk's. tree: a work folder's games/totk copy (prepare_work puts
    the Switch 2 folders next to it) or GAME for the repository's own."""
    g = ns2_game(version) if version else None
    folder = tree.parent / g['folder'].name if g and g.get('own_translator') else tree
    return folder / 'prebuilt/macos-arm64/totk_xlate'


def game_device_translator(tree, version=None):
    """The iPhone / iPad shader translator static library for a version: a Switch 2 game with its own
    (NS2 own_device_translator) has it in its repository folder, every other game uses games/totk's. tree: a work
    folder's games/totk copy (prepare_work puts the Switch 2 folders next to it) or GAME for the repository's own."""
    g = ns2_game(version) if version else None
    folder = tree.parent / g['folder'].name if g and g.get('own_device_translator') else tree
    return folder / 'prebuilt/ios-arm64/libtotk_xlate.a'


def game_translator_code(version):
    """The code SHA-256 of the repository's translator for a version's shaders, as a Switch 2 seed records the translator
    it was made with (prepare_ns2_seed.py translator_code_sha256; tools/translator_code.py: any signature the same)."""
    return translator_code.code_sha256(game_translator(GAME, version))
HACTOOL = ('https://github.com/SciresM/hactool.git', '1d64a83450e025622f3468c28fc4164dad2c5ef6')
APP_NAME = 'Tears of the Kingdom'
IOS_APP_NAME = 'TOTK'   # the iPhone / iPad home screen name: "Tears of the Kingdom" was cut to "Tears of the…" (user 2026-10-22)
BUNDLE_ID = 'org.macnativegames.totk'
# The languages the runtime gives the game (games/totk/runtime/services.c desired_language), as Info.plist
# CFBundleLocalizations: macOS offers a per-app language in System Settings only for an app that lists them.
# pt-BR only where the RomFS has the official USpt text (the 1.4.3 build, its Switch 2 Edition, Breath of the Wild 1.9.0 and its Switch 2 Edition).
GAME_LANGUAGES = ('en', 'ja', 'fr', 'de', 'es', 'it', 'nl', 'ru', 'ko', 'zh-Hans', 'zh-Hant')


def bundle_localizations(version):
    """Info.plist CFBundleLocalizations: macOS offers a per-app language in System Settings only for languages listed here."""
    return list(GAME_LANGUAGES) + (['pt-BR'] if version in ('v143', 'tk2', 'botw190', 'bw2') else [])
LSREGISTER = '/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister'
# Pinned upstream sources fetched at build time (repository, commit)
SPIRV_CROSS = ('https://github.com/KhronosGroup/SPIRV-Cross.git', 'aa217aeb6c9f0ace7a0ab233b28807edf45eb165')
# The spirv-cross program: the sources and flags of SPIRV-Cross's own CMake Release build of it, so no cmake is needed
SPIRV_CROSS_SOURCES = ('main.cpp', 'spirv_cfg.cpp', 'spirv_cpp.cpp', 'spirv_cross.cpp', 'spirv_cross_parsed_ir.cpp',
                       'spirv_cross_util.cpp', 'spirv_glsl.cpp', 'spirv_hlsl.cpp', 'spirv_msl.cpp', 'spirv_parser.cpp',
                       'spirv_reflect.cpp')
SPIRV_CROSS_FLAGS = ('-O3', '-DNDEBUG', '-std=c++11', '-arch', 'arm64', '-Wno-deprecated-declarations')
# Homebrew first; then the folder of the running interpreter (the Python uv selected, or an activated virtual environment),
# last so that a system Python's /usr/bin never shadows the Homebrew tools for the build's subprocesses.
TOOL_PATHS = ['/opt/homebrew/bin', '/usr/local/bin', str(Path(sys.executable).parent)]


def contrib_folder():
    """<clone>/shader-list-contribution (MNG_CONTRIB_FOLDER overrides): the Mac's contribution file (app/launcher.m
    contrib_file), which the game contributes over HTTPS when the player lets it. Made at build time if missing."""
    folder = Path(os.environ.get('MNG_CONTRIB_FOLDER') or REPO / 'shader-list-contribution')
    folder.mkdir(parents=True, exist_ok=True)
    return folder


# The Mac agent an iOS build installed until 2026-11-10 (ios/tools/shader_contrib_watch.py): while an iPhone / iPad was
# connected it asked to send the device's shaders in a GitHub issue. The devices contribute over HTTPS on their own now
# (totk_contrib_upload.h), and the script is gone, so a build takes the agent off.
DEVICE_REMINDER_LABEL = 'org.macnativegames.totk.ios-shader-contrib'
DEVICE_REMINDER = Path.home() / f'Library/LaunchAgents/{DEVICE_REMINDER_LABEL}.plist'


def remove_device_reminder():
    if not DEVICE_REMINDER.exists():
        return
    subprocess.run(['launchctl', 'bootout', f'gui/{os.getuid()}/{DEVICE_REMINDER_LABEL}'], capture_output=True)
    DEVICE_REMINDER.unlink(missing_ok=True)
    say('   removed the old Mac reminder for iPhone / iPad shader contributions: the devices contribute on their own now')


# Nintendo's public ACID signing key (generation 0): a dump's main.npdm is genuine when this key verifies
# its ACID signature, which is the check the Horizon loader itself makes before it starts a title
# (Atmosphere libraries/libstratosphere/source/fssystem/fssystem_crypto_configuration.cpp).
NINTENDO_ACID_MODULUS = bytes.fromhex(
    'DDC8DDF24E6DF0CA9EC75DC77BADFE7D238969B6F206A20288E15591ABCB4D50'
    '2EFC9D9476D64CD8FF10FA5E930AB457AC51C71666F41A54C2C5043D1BFE3020'
    '8AAC6F6FF5C7B668B8C9406B42AD1121E78BE9750186E4489B0A0AF87FE887F2'
    '8201E6A30FE466AE833F4E9F5E0130A400B99AAE5F03CC1860E5EF3B5E1516FE'
    '1C8278B52F477C0666885D35A2672010E76C4368D3E45A682A5AE26D73B03153'
    '1C200944F51A9D22BE12A17711E2A1CD409AA28B609BEFA0D34863A2F8A32C08'
    '56522E6019675AA79FDC3F3F692B316AB7884A148480333C9D44B73F4CE175EA'
    '37EAE81E7C77B7C61AA2F09F1061CD7B5B324C37EFB17168530AED517D3522FD'
)


class BuildError(Exception):
    pass


def say(msg):
    print(f'[{time.strftime("%H:%M:%S")}] {msg}', flush=True)


def run(cmd, log, cwd=None, env=None, quiet=True):
    """Run a step with its whole output in log; on failure show the end of it. quiet: a line a minute instead of the output."""
    cmd = [str(c) for c in cmd]
    log.parent.mkdir(parents=True, exist_ok=True)
    done = threading.Event()

    def beat():
        t0 = time.time()
        while not done.wait(60):
            say(f'   ... still running ({(time.time() - t0) / 60:.0f} min)')
    if quiet:
        threading.Thread(target=beat, daemon=True).start()
    def once():
        with open(log, 'w') as f:
            return subprocess.run(cmd, cwd=cwd, env=env, stdout=f, stderr=subprocess.STDOUT)

    def sign():
        done = once()
        return done, log.read_text(errors='replace') if done.returncode else ''
    try:
        p = finder_marks.without(cmd[-1], sign) if cmd[0] == 'codesign' else once()
    finally:
        done.set()
    if p.returncode:
        if not log.exists():   # the site's report 1926 was the traceback of this read
            raise BuildError(f'{command_name(cmd)} failed: the work folder was moved or deleted while the app was being built ({log} is gone); start the build again')
        tail = last_lines(log, 25)
        raise BuildError(f'{command_name(cmd)} failed (exit {p.returncode}){failure_reason(tail)}; full output: {log}\n' + '\n'.join(tail))


def command_name(cmd):
    """The script a Python command runs, else the program: what an ERROR line names."""
    cmd = [str(c) for c in cmd] if isinstance(cmd, (list, tuple)) else str(cmd).split()
    if not cmd:
        return 'a command'
    return Path(cmd[1] if len(cmd) > 1 and Path(cmd[0]).name.startswith('python') else cmd[0]).name


@contextlib.contextmanager
def port_errors():
    """A port that carries its own build.py (Ocarina of Time, Fire Emblem: Fortune's Weave; their build and their update)
    stops with a ValueError whose words say what stopped it (#2070), or with a command that failed: both become a
    BuildError, the ERROR line the player and MNG Launcher read, never a Python traceback (reports 32-34 of 2026-12-14
    said only that import_nup.py "returned non-zero exit status")."""
    try:
        yield
    except ValueError as e:
        raise BuildError(str(e)) from e
    except subprocess.CalledProcessError as e:
        raise BuildError(f'{command_name(e.cmd)} failed (exit {e.returncode}); its output is above') from e


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
    return h.hexdigest()


def seed_digests(seed):
    """name -> SHA-256 for the seed files whose identity (device, inode, size, modification and change time) is still the
    one prepare_shader_seed.py recorded when it checked them (<seed>.verified.json, its verified_digests). Hashing all
    65,436 files in each packaging took tens of seconds (2026-10-21); a changed file is hashed as before."""
    try:
        record = json.loads(seed.with_name(seed.name + '.verified.json').read_text())
        if record.get('schema') != 1:
            return {}
        known = {}
        for name, entry in record['files'].items():
            try:
                s = os.stat(seed / name)
            except OSError:
                continue
            if Path(name).name == name and entry[:-1] == [s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_ctime_ns]:
                known[name] = entry[-1]
        return known
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}


def seed_sha256(seed, name, known):
    return known.get(name) or sha256(seed / name)


def check(what, got, want):
    if got != want:
        raise BuildError(f'{what}: SHA-256 {got[:16]}... is not the expected {want[:16]}... '
                         f'(is this the supported game version, and the dump complete?)')




# ---- genuine dumps ----
def _mgf1_sha256(seed, length):
    blocks = b''
    for counter in range((length + 31) // 32):
        blocks += hashlib.sha256(seed + counter.to_bytes(4, 'big')).digest()
    return blocks[:length]


def _pss_sha256_valid(signature, modulus, message):
    """RSA-2048 PSS/SHA-256 (32-byte salt, MGF1-SHA256), the scheme of an ACID block's signature."""
    size = len(modulus)
    if size < 256 or len(signature) != size:
        return False
    modulus_number = int.from_bytes(modulus, 'big')
    number = int.from_bytes(signature, 'big')
    if number >= modulus_number:
        return False
    encoded = pow(number, 0x10001, modulus_number).to_bytes(size, 'big')
    if encoded[-1] != 0xBC:
        return False
    hashed, mask = encoded[size - 33:size - 1], _mgf1_sha256(encoded[size - 33:size - 1], size - 33)
    db = bytes([(encoded[0] ^ mask[0]) & 0x7F]) + bytes(a ^ b for a, b in zip(encoded[1:size - 33], mask[1:]))
    if db[:-33].strip(b'\x00') or db[-33] != 0x01:
        return False
    return hashlib.sha256(b'\x00' * 8 + hashlib.sha256(message).digest() + db[-32:]).digest() == hashed


def npdm_signed(path):
    """True when the npdm's ACID block carries a valid Nintendo signature over its own access control.

    The pinned SHA-256 identifies the reference dump; the signature identifies every genuine dump of the
    version, which is why this is the one ExeFS file that does not have to match byte for byte.
    """
    data = path.read_bytes()
    if len(data) < 0x80 or data[:4] != b'META' or int.from_bytes(data[0x04:0x08], 'little') != 0:
        return False
    acid, acid_size = struct.unpack_from('<II', data, 0x78)
    if acid_size < 0x200 or acid + acid_size > len(data) or data[acid + 0x200:acid + 0x204] != b'ACID':
        return False
    size = struct.unpack_from('<I', data, acid + 0x204)[0]
    if size < 0x100 or acid + 0x100 + size > len(data):
        return False
    return _pss_sha256_valid(data[acid:acid + 0x100], NINTENDO_ACID_MODULUS, data[acid + 0x100:acid + 0x100 + size])


def npdm_program_id(path):
    """The program ID in a well-formed npdm's ACI0 block (16 upper-case hex digits), else None."""
    data = path.read_bytes()
    if len(data) < 0x80 or data[:4] != b'META':
        return None
    aci, aci_size = struct.unpack_from('<II', data, 0x70)
    if aci_size < 0x20 or aci + aci_size > len(data) or data[aci:aci + 4] != b'ACI0':
        return None
    return f'{struct.unpack_from("<Q", data, aci + 0x10)[0]:016X}'


def npdm_kind(path, title):
    """How a main.npdm that is not the reference dump's file is accepted: 'signed' (Nintendo's ACID signature: another
    genuine dump), 'resigned' (a well-formed npdm of this title whose ACID a dump tool signed again, as tools that change
    an NCA's key generation do), else None. The game never reads main.npdm here, and the code modules are checked by
    hash, so a re-signed one is accepted only alongside matching code (exefs_matches, step_code)."""
    if npdm_signed(path):
        return 'signed'
    return 'resigned' if npdm_program_id(path) == title.upper() else None


def exefs_matches(exefs, expected, title):
    """True when the extracted ExeFS holds the expected code modules and a main.npdm of this version (npdm_kind)."""
    for name, digest in expected.items():
        if name != 'main.npdm' and (not (exefs / name).is_file() or sha256(exefs / name) != digest):
            return False
    npdm = exefs / 'main.npdm'
    return 'main.npdm' not in expected or (npdm.is_file() and (sha256(npdm) == expected['main.npdm'] or npdm_kind(npdm, title) is not None))


def _bfttf_valid(path):
    """A structurally valid shared font, by the same size check scripts/extract_shared_fonts.py makes."""
    data = path.read_bytes()
    if len(data) < 12:
        return False
    magic, size = struct.unpack_from('>II', data)
    key = magic ^ 0x7f9a0218
    if (size ^ key) + 8 != len(data):
        return False
    return struct.unpack_from('>I', data, 8)[0] ^ key in (0x00010000, 0x4F54544F)


# ---- prerequisites ----
def prerequisites(args):
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        raise BuildError('needs a Mac with Apple silicon')
    major = int(platform.mac_ver()[0].split('.')[0] or 0)
    if major < 26:
        raise BuildError(f'needs macOS 26 or later (Metal 4); this is macOS {platform.mac_ver()[0]}')
    if compile_free(args):
        say('   this source has the release\'s prebuilt programs (tools/prebuilt.py): no developer tools needed')
    else:
        developer_tools(args)
    py = next((p for p in (shutil.which(n, path=os.pathsep.join(TOOL_PATHS)) for n in ('python3.14', 'python3.15')) if p), None)
    if not py:
        raise BuildError('Python 3.14 not found (the build reads zstd with the standard library): install it from '
                         'https://www.python.org/downloads/macos/ (or brew install python@3.14)')
    return Path(py)


def compile_free(args):
    """A Mac build of this source compiles nothing (tools/prebuilt.py: every program is the release's): it needs no
    command line tools, and none of their programs (xcrun, git, make) is run, since on a Mac without them each asks to
    install them."""
    return getattr(args, 'platform', 'macos') == 'macos' and prebuilt.complete(REPO)


def developer_tools(args):
    """The command line tools a build that compiles needs, and the codec libraries it links."""
    if subprocess.run(['xcrun', '--find', 'clang'], capture_output=True).returncode:
        raise BuildError('the Xcode command line tools are missing: xcode-select --install')
    # Metal 4 and MetalFX frame interpolation come with the macOS 26 SDK: an older Xcode on macOS 26 passes the checks
    # here and the build stops minutes later at "cannot find protocol declaration for 'MTL4CommandBuffer'" (#2250). The
    # SDK is the one MNG Launcher's checks and build job take (tools/macos_sdk.py): a Mac build gets the DEVELOPER_DIR or
    # SDKROOT it needs for it (PR #2555: SDKROOT from `xcrun --sdk macosx` when a bare xcrun names none); a build for
    # iPhone or iPad keeps the folder xcode-select names, with its iOS SDK, and gets no macOS SDKROOT.
    mac = getattr(args, 'platform', 'macos') == 'macos'
    sdk, changes = macos_sdk.sdk(dict(os.environ), None if mac else ())
    if changes is None:
        raise BuildError(f'the developer tools {macos_sdk.unusable(sdk)[0]}. '
                         'Update Xcode from the App Store, or use the command line tools: sudo xcode-select -s '
                         '/Library/Developer/CommandLineTools (if they are old too: sudo rm -rf /Library/Developer/CommandLineTools '
                         '&& xcode-select --install). xcode-select -p and xcrun --show-sdk-version show what is used')
    for name, value in changes.items() if mac else ():
        os.environ[name] = value
        say(f'   {name}={value}: the macOS {sdk} SDK, which the developer tools xcode-select names do not give by themselves')
    # SPIRV-Cross is C++: without the SDK's libc++ headers the build stops much later at "'string' file not found" (#41)
    cxx_kw = {'env': {**os.environ, **changes}} if changes and not mac else {}
    cxx = subprocess.run(['xcrun', 'clang++', '-std=c++11', '-x', 'c++', '-fsyntax-only', '-'], input='#include <string>\n',
                         capture_output=True, text=True, **cxx_kw)
    if cxx.returncode:
        raise BuildError('clang++ finds no C++ standard library headers, so the developer tools or their SDK are incomplete. '
                         'With Xcode: sudo xcode-select -s /Applications/Xcode.app/Contents/Developer; with the command line '
                         'tools only: sudo rm -rf /Library/Developer/CommandLineTools && xcode-select --install '
                         f'(xcode-select -p and xcrun --show-sdk-path show what is used). clang++ said: {cxx.stderr.strip()[:300]}')
    if not shutil.which('git', path=os.pathsep.join(TOOL_PATHS + ['/usr/bin'])):
        raise BuildError('git not found: xcode-select --install')
    # update_runtime.py passes its own arguments, which have no --platform: a Mac update (fa394da8 read args.platform and
    # every express update of Tears of the Kingdom and Breath of the Wild stopped with AttributeError)
    codec_libraries(getattr(args, 'platform', 'macos'))


# The runtime links opus (the games' audio), libvpx (VP8 / VP9 videos) and, for Ocarina of Time, dav1d statically. The
# repository's tools/deps makes them from pinned sources once per Mac (pins in tools/deps/pins.py), the same for every
# game, so a build needs no Homebrew (user 2026-11-12: "玩家完全不用装 Homebrew", "全部 24 款，用共用的 tools/deps").
sys.path.insert(0, str(REPO))
import tools.deps as deps  # noqa: E402
import tools.macos_sdk as macos_sdk  # noqa: E402   the SDK a compiling build uses, as the Launcher sees it
import tools.prebuilt as prebuilt  # noqa: E402   the release's programs of this source: no compiler needed for them
import tools.translator_code as translator_code  # noqa: E402   a translator is its code: another signature is the same one
from tools.app_seal import seal_problem  # noqa: E402   an app's own signature, and codesign's words about it
import tools.app_strays as app_strays  # noqa: E402   a file somebody put beside an app's Contents
import tools.work_env as work_env  # noqa: E402   whether a work folder's Python can be used
import tools.finder_marks as finder_marks  # noqa: E402   what Finder puts on an app's folder and codesign refuses
import tools.app_info as app_info  # noqa: E402   an app's Info.plist, whatever its paths hold
import tools.code_number as code_number  # noqa: E402   which code this source is
import tools.first_start as first_start  # noqa: E402   macOS reading a new app, done before the player opens it
import tools.folder_check as folder_check  # noqa: E402   the disks of the work folder and of the app can hold the build
from tools.failure_reason import failure_reason, last_lines, macos_refused  # noqa: E402  the last error of a failed step, on its ERROR line
import tools.mac_memory as mac_memory  # noqa: E402   a game whose largest block of memory this Mac's GPU can never hold


def codec_libraries(target='macos'):
    """OPUS_PREFIX, VPX_PREFIX and DAV1D_PREFIX (installed static libraries and headers) in this process's environment,
    where every make of the build and of update_runtime.py reads them (games/totk/Makefile, games/oot/Makefile), and the
    pinned build tools first on its PATH (cmake too for an iPhone / iPad build, whose build_deps.py runs them). Made by
    tools/deps the first time (about two minutes), under its lock so two builds do not make them at once."""
    try:
        with deps.locked():
            tools = deps.build_tools(('meson', 'ninja') if target == 'macos' else ('meson', 'ninja', 'cmake'))
            os.environ.update(deps.env('opus', 'libvpx', 'dav1d'))
    except deps.DepsError as e:
        raise BuildError(str(e)) from None
    path = os.environ.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin').split(os.pathsep)
    os.environ['PATH'] = os.pathsep.join([str(tools)] + [part for part in path if part != str(tools)])
    return Path(os.environ['OPUS_PREFIX']), Path(os.environ['VPX_PREFIX'])


# ---- work folder ----
def git_fetch(url, commit, dst, log):
    if (dst / '.git').is_dir() and subprocess.run(['git', '-C', dst, 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip() == commit:
        return
    if dst.is_symlink():
        dst.unlink()   # replace only the cache link, never its external target
    elif dst.exists():
        shutil.rmtree(dst)
    dst.mkdir(parents=True)
    run(['git', '-C', dst, 'init', '-q'], log)
    run(['git', '-C', dst, '-c', 'http.version=HTTP/1.1', 'fetch', '-q', '--depth', '1', url, commit], log)
    run(['git', '-C', dst, 'checkout', '-q', 'FETCH_HEAD'], log)


def link(path, target):
    if path.is_symlink() or path.exists():
        if path.is_symlink() and path.resolve() == Path(target).resolve():
            return
        path.unlink() if path.is_symlink() else shutil.rmtree(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.symlink_to(target)


# Game containers and keys a player keeps in a game folder of the checkout (games/botw/botw.xci, games/totk/prod.keys):
# the copy into the work folder leaves them out. They are read from where they are given, never from the copy, and a
# copy of a card image is 16 GB more on the disk and 16 GB more to checksum on every build. The extensions of the
# commit guard (.githooks), less the code modules.
GAME_FILE_SUFFIXES = ('.keys', '.nsp', '.nsz', '.xci', '.xcz', '.nca', '.ncz', '.tik')
# The build's own output in the work folder copy, which the source sync (prepare_work, rsync --delete) must leave alone:
# ios/Gen and the generated Xcode project are the iOS build's (ios/tools/build_ipa.py: its shader seed, the compiled
# library cache and the deps; 2026-11-13: deleted at every sync, so every iOS build compiled all its libraries again).
WORK_COPY_SKIP = ('extracted', 'rewritten', 'build', 'analysis', '.venv', 'tooling', 'user-data', 'zeldaVR',
                  'ios/Gen', 'ios/project.generated.yml', 'ios/TOTKIOS.xcodeproj')


def game_file_excludes():
    """rsync patterns for GAME_FILE_SUFFIXES in any folder and any case (rsync matches case-sensitively)."""
    return [f'--exclude=*.{"".join(f"[{c.lower()}{c.upper()}]" for c in suffix[1:])}' for suffix in GAME_FILE_SUFFIXES]


def left_game_files(copy):
    """Game containers and keys in a work-folder copy, left there by a build before the copy skipped them."""
    found = []
    for root, dirs, files in os.walk(copy):
        if Path(root) == copy:
            dirs[:] = [d for d in dirs if d not in WORK_COPY_SKIP]   # the build's own output, not copied from the checkout
        found += [Path(root) / f for f in files if f.lower().endswith(GAME_FILE_SUFFIXES)]
    return sorted(found)


def say_left_game_files(copy):
    left = left_game_files(copy)
    if left:
        size = sum(p.stat().st_size for p in left) / 2**30
        say(f'note: {copy} holds {len(left)} game file(s), {size:.1f} GB, that an earlier build copied there '
            f'({", ".join(p.name for p in left[:4])}{", ..." if len(left) > 4 else ""}). The build no longer copies them '
            'and reads the game files from where you pass them, so these copies can be deleted (unless you pass them from there).')


def outside_links(folder):
    """The files in folder (relative paths) that are links to a file outside it, as the checkout's shared/ (b7048211)."""
    inside, found = folder.resolve(), []
    for root, dirs, files in os.walk(folder):
        if Path(root) == folder:
            dirs[:] = [d for d in dirs if d not in WORK_COPY_SKIP]   # the build's own output, never copied
        for name in files:
            path = Path(root) / name
            if path.is_symlink() and path.is_file() and not path.resolve().is_relative_to(inside):
                found.append(path.relative_to(folder))
    return found


def sync_folder(source, copy, excludes, log):
    """copy mirrors source (prepare_work). A link out of source arrives as the file it names: from the work folder its
    relative path points beside it (#2270, 19 links into shared/ dangled and every build and express update stopped
    at the runtime's make). rsync leaves those paths alone, as macOS's rsync (openrsync) cannot follow a link while it
    compares by --checksum ("Too many levels of symbolic links", for --copy-unsafe-links and -L alike); they are
    written here by the same rule: a changed file gets the time of this copy, an unchanged one keeps its own."""
    links = outside_links(source)
    run(['rsync', '-rlpD', '--checksum', '--delete', *excludes, *(f'--exclude=/{rel}' for rel in links),
         f'{source}/', f'{copy}/'], log)
    for rel in links:
        data, out = (source / rel).read_bytes(), copy / rel
        if out.is_symlink() or not out.is_file() or out.read_bytes() != data:
            out.unlink(missing_ok=True)
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(data)


def prepare_work(work, py, logs):
    """work/totk: the game folder of this repository with the generated files inside it (the build scripts write
    extracted/, rewritten/, build/ and analysis/ next to themselves); its tooling/ points at the fetched sources."""
    tree = work / 'totk'
    tree.mkdir(parents=True, exist_ok=True)
    # Match both directories AND symlinks to directories. A trailing slash
    # allows rsync -a to copy a tooling symlink from a development checkout.
    excludes = [f'--exclude=/{name}' for name in WORK_COPY_SKIP] + game_file_excludes()
    # Files are compared by content and a changed file gets the time of this copy, not its own: make decides by times, and
    # a checkout older than the objects of the last build (another branch built in this folder after it was checked out)
    # would otherwise keep the stale objects. 2026-10-25: nvn_mtl.m.o of one branch linked with nvn_refl.m.o of another
    # (different nvn_rbind layouts) aborted every start in the shader warm-up ("参数块布局异常"). Unchanged files keep
    # their times, so nothing is rebuilt needlessly.
    # --delete: the tree mirrors the checkout. A source file this checkout does not have (deleted since, or another branch's
    # that built here before) was compiled by the Makefile's wildcards with this checkout's headers (2026-11-13: an express
    # update from main stopped on a branch's nvn_pool_sources.m). The excluded folders (WORK_COPY_SKIP: the build's own
    # output) and game files are never deleted: rsync leaves excluded paths alone.
    sync_folder(GAME, tree, excludes, logs / 'sources.log')
    # zeldaVR's modules (games/totk/zeldaVR links to them in the repository): into the tree, where the Makefile and the
    # iOS project take them; VR stays off unless TOTK_VR_CONTROL is set
    sync_folder(REPO / 'zeldaVR', tree / 'zeldaVR', excludes, logs / 'sources-zeldavr.log')
    # games/botw: its scripts find the shared ones at ../totk/scripts (work/botw next to work/totk)
    sync_folder(BOTW, work / 'botw', excludes, logs / 'sources-botw.log')
    for g in NS2.values():   # the Switch 2 games' expected values and shared lists (games/totk/Makefile: ../pokopia/assets/...)
        sync_folder(g['folder'], work / g['folder'].name, excludes, logs / f'sources-{g["folder"].name}.log')
    for copy in (tree, work / 'botw', *(work / g['folder'].name for g in NS2.values())):
        say_left_game_files(copy)
    tooling = tree / 'tooling'
    # Migrate a work folder made by the old copier before writing child links:
    # link(tooling/spirv-cross, ...) must not traverse into a shared checkout.
    if tooling.is_symlink():
        tooling.unlink()
    tooling.mkdir(exist_ok=True)
    if prebuilt.program(REPO, 'spirv-cross') is None:   # the release's program needs no sources (tools/prebuilt.py)
        spirv_cross_sources(tree, logs)
    venv = work / 'venv'
    if not work_env.usable(venv):
        say('Python environment for the build tools')
        run([py, '-m', 'venv', '--clear', venv], logs / 'venv.log')   # --clear: its Python can be gone (a Launcher moved away), and venv stops at such a link
    run([venv / 'bin/python', '-m', 'pip', 'install', '-q', '-r', tree / 'requirements.txt'], logs / 'pip.log')
    link(tree / '.venv', venv)
    (tree / 'analysis').mkdir(exist_ok=True)
    (tree / 'build').mkdir(exist_ok=True)
    return tree


def register_app(app, logs):
    """Tell macOS about the app (its icon and version in the Finder). The app is built: a Mac where the registration
    fails (one without its services running) keeps it all the same, and the Finder registers it when it is opened."""
    logs.mkdir(parents=True, exist_ok=True)
    with open(logs / 'register-app.log', 'w') as log:
        done = subprocess.run([LSREGISTER, '-f', app], stdout=log, stderr=subprocess.STDOUT)
    if done.returncode:
        say(f'   macOS did not register the app now (exit {done.returncode}); it does when the app is first opened')


# ---- steps ----
def input_kind(game):
    with game.open('rb') as f:
        if f.read(4) == b'PFS0':
            return 'nsz' if game.suffix.lower() == '.nsz' else 'nsp'
        f.seek(0x100)
        if f.read(4) == b'HEAD':
            return 'xci'
    raise BuildError('expected an XCI or NSP (PFS0) game file, or a supported NSZ update')


def source_matches(manifest, game):
    try:
        data = json.loads(manifest.read_text())
        stat = game.stat()
        return (data['source'] == str(game.resolve()) and data['source_size'] == stat.st_size
                and data['source_mtime_ns'] == stat.st_mtime_ns)
    except (OSError, ValueError, KeyError):
        return False


def source_mismatch(manifest, game):
    """Why the extraction recorded in manifest was not made from game, in words for the log, or None when it was
    (source_matches). A long step that is done again says why (2026-11-11: a work folder that had only seen express
    updates extracted and translated everything again, and nothing in the log said it had nothing to reuse)."""
    try:
        data = json.loads(manifest.read_text())
    except FileNotFoundError:
        return 'nothing was extracted in this work folder yet'
    except (OSError, ValueError):
        return f'its record ({manifest.name}) cannot be read'
    try:
        stat = game.stat()
    except OSError as e:
        return f'{game} cannot be read ({e.strerror})'
    if data.get('source') != str(game.resolve()):
        return f'the last extraction was made from {data.get("source")}, this build reads {game.resolve()}'
    if data.get('source_size') != stat.st_size:
        return f'{game.name} changed size since the last extraction ({data.get("source_size")} -> {stat.st_size} bytes)'
    if data.get('source_mtime_ns') != stat.st_mtime_ns:
        return f'{game.name} was modified since the last extraction'
    return None


def romfs_mismatch(folder, expected, *, need_pass=False):
    """Why the RomFS image in folder (romfs.bin and its index.json) is not the verified one of expected, or None."""
    index, image = folder / 'index.json', folder / 'romfs.bin'
    if not index.is_file() or not image.is_file():
        return 'there is no extracted image in this work folder'
    try:
        report = json.loads(index.read_text())
    except (OSError, ValueError):
        return 'its index.json cannot be read'
    if need_pass and report.get('status') != 'pass':
        return 'the last extraction did not finish'
    if report.get('romfs_sha256') != expected['romfs']['sha256']:
        return 'the image there is another version (its SHA-256 differs)'
    if image.stat().st_size != expected['romfs']['size']:
        return 'the image there has another size'
    return None


def data_bundle_name(version, pack=None):
    """The signed bundle of the game's RomFS image, or with pack of that add-on pack's image (data_bundle). Every one is a
    GameData-*.bundle with the image at Contents/Resources/romfs.bin: keep_game_data moves them from app to app alike."""
    return f'GameData-{version}{f"-aoc{pack}" if pack else ""}.bundle'


def app_game_data(app, version, pack=None):
    """Where the app at `app` carries the data bundle of version, or of its add-on pack (data_bundle); None without an app."""
    return Path(app) / 'Contents/Helpers' / data_bundle_name(version, pack) if app else None


def adopt_game_data(tree, app, version, folder, logs, *, index=None, expected_romfs=None):
    """The verified RomFS image of version taken from the app this build replaces (-o), instead of extracting it from the
    game file again: the app carries it in Contents/Helpers/GameData-<version>.bundle. Taken only when its size and SHA-256
    are the verified ones (expected-<version>.json), so folder ends with the image an extraction makes; it is indexed by
    scripts/index_romfs.py, which records where it came from, so data_bundle can take the app's signed bundle too.
    Returns True when folder holds it. 2026-11-11: a work folder that had only seen express updates extracted 17 GB and
    merged the update again (9.5 min on the external disk) although the app it replaced carried the same image.
    index(image, digest, source): the command that writes the staged image's index.json in its game's format; by default
    scripts/index_romfs.py (a RomFS: Tears of the Kingdom, Breath of the Wild); a Switch 2 dump's packed image is indexed
    by import_dump.py from the dump folder's listing."""
    bundle = app_game_data(app, version)
    image = bundle / 'Contents/Resources/romfs.bin' if bundle else None
    want = expected_romfs or VERSIONS[version]['romfs']
    try:
        if image is None or not image.is_file() or image.stat().st_size != want['size']:
            return False
    except OSError:
        return False
    say(f'2/4 data: {Path(app).name} already carries this version\'s game data: checking its SHA-256 (17 GB read, '
        'instead of extracting it again)')
    t1 = time.time()
    with image.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    if digest != want['sha256']:
        say(f'2/4 data: the game data in {Path(app).name} is not the verified image, so it is extracted from the game file')
        return False
    staging = folder.with_name(folder.name + '.adopt')
    if staging.exists():
        shutil.rmtree(staging)
    clone(image, staging / 'romfs.bin')
    run(index(staging / 'romfs.bin', digest, image) if index else
        [tree / '.venv/bin/python', 'scripts/index_romfs.py', staging / 'romfs.bin', '--sha256', digest, '--source', image],
        logs / f'adopt-romfs-{version}.log', cwd=tree)
    if folder.exists():
        shutil.rmtree(folder)
    staging.rename(folder)
    say(f'   the verified image, taken in {time.time() - t1:.0f} s')
    return True


def installed_image(app, version):
    """The RomFS image of an installed app: in its game data bundle, or in the game library its Info.plist names (Ocarina
    of Time and Fire Emblem built with --mac-game-data library). None when it has neither."""
    if not app:
        return None
    places = [app_game_data(app, version) / 'Contents/Resources/romfs.bin']
    try:
        folder = plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes()).get('MNGGameDataFolder')
        if folder:
            places.append(Path(folder).expanduser() / version / 'romfs.bin')
    except (OSError, ValueError):
        pass
    return next((p for p in places if p.is_file()), None)


def image_blocker(tree, version, app):
    """Why an update cannot have the RomFS image ('' when it can): the work folder's, else the one the app carries of the
    size the work folder's index.json records (restore_image takes it). Reports 476 and 477 (2026-12-17): a player's work
    folder had lost its 26 GB romfs.bin and every update ran three minutes before a traceback."""
    folder = Path(tree) / f'extracted/{version}/romfs'
    if (folder / 'romfs.bin').is_file():
        return ''
    image = installed_image(app, version)
    try:
        if image and image.stat().st_size == json.loads((folder / 'index.json').read_text())['romfs_size']:
            return ''
    except (OSError, ValueError, KeyError):
        pass
    return f'{folder / "romfs.bin"} is missing and the app carries no copy of it: run the full build once with this work folder'


def restore_image(tree, version, app):
    """Put the RomFS image back into a work folder that lost it, from the app being updated: a clone (no extra space on
    the same volume), kept only when its SHA-256 is the one index.json records. Returns whether it was put back."""
    folder = Path(tree) / f'extracted/{version}/romfs'
    if (folder / 'romfs.bin').is_file():
        return False
    why = image_blocker(tree, version, app)
    if why:
        raise BuildError(why)
    say('the work folder lost the game data image: taking it back from the app (its SHA-256 is checked)')
    partial = folder / 'romfs.bin.partial'
    clone(installed_image(app, version), partial)
    with partial.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    if digest != json.loads((folder / 'index.json').read_text())['romfs_sha256']:
        partial.unlink()
        raise BuildError(f'the game data image in {Path(app).name} is not the one this work folder was built from: run the full build')
    partial.replace(folder / 'romfs.bin')
    return True


def prepare_update_container(tree, game, keys, logs):
    """Expand and cache a compressed update using NSZ's hash-verified NCA conversion."""
    if game.suffix.lower() != '.nsz':
        return game
    folder = tree / 'extracted/containers'
    output = folder / f'{game.stem}.nsp'
    manifest = folder / f'{game.stem}.json'
    if source_matches(manifest, game) and output.is_file():
        return output
    folder.mkdir(parents=True, exist_ok=True)
    if output.exists():
        output.unlink()
    if manifest.exists():
        manifest.unlink()
    say('1/4 code: decompressing the NSZ update and verifying its NCA hashes')
    run([tree / '.venv/bin/nsz', '-D', '--keys', keys, '-o', folder, game],
        logs / f'decompress-{game.stem}.log', cwd=tree)
    generated = folder / f'{game.stem}.nsp'
    if not generated.is_file():
        raise BuildError(f'NSZ decompressor did not produce an NSP: {generated}')
    if generated != output:
        generated.replace(output)
    stat = game.stat()
    manifest.write_text(json.dumps(dict(source=str(game.resolve()), source_size=stat.st_size,
                                        source_mtime_ns=stat.st_mtime_ns), indent=2) + '\n')
    return output


def update_version(tree, source, keys, logs):
    """The version of the update in source (its package, or a file that holds the base game too), by verified module bytes,
    never by the file name; None for one this does not build. Its ExeFS is kept: step_code reuses it."""
    for version in UPDATES:
        exefs = tree / f'extracted/{version}/exefs'
        if source_matches(exefs.parent / 'extraction-manifest.json', source) and exefs_matches(
                exefs, VERSIONS[version]['exefs_sha256'], VERSIONS[version]['title_id']):
            return version
    staging = tree / 'extracted/update-detection'
    if staging.exists(): shutil.rmtree(staging)
    run([tree / '.venv/bin/python', 'scripts/extract_exefs.py', source, '--keys', keys,
         '--update', '--output', staging / 'exefs'], logs / 'identify-update.log', cwd=tree)
    version = next((version for version in UPDATES
                    if exefs_matches(staging / 'exefs', VERSIONS[version]['exefs_sha256'], VERSIONS[version]['title_id'])), None)
    if version is None:
        shutil.rmtree(staging)
        return None
    target = tree / f'extracted/{version}'
    target.mkdir(parents=True, exist_ok=True)
    if (target / 'exefs').exists(): shutil.rmtree(target / 'exefs')
    (staging / 'exefs').rename(target / 'exefs')
    (staging / 'extraction-manifest.json').replace(target / 'extraction-manifest.json')
    staging.rmdir()
    say(f'update identified by verified ExeFS hashes: {VERSIONS[version]["display_version"]}')
    return version


def identify_update(tree, game, keys, logs):
    """Choose the runtime by the update given with --update (or the game file that holds it: update_in_game)."""
    source = prepare_update_container(tree, game, keys, logs)
    version = update_version(tree, source, keys, logs)
    if version is None:
        raise BuildError('unsupported update module hashes; expected 1.2.1 or 1.4.3 (the file name is not used to choose a version)')
    return version, source


def update_in_game(tree, game, keys, logs):
    """The game file itself when it holds an update this builds beside the base game (a card image of both, "1G+1U"): the
    build goes on as with that file given as --update too, each reader taking its own Program from it. None when it holds
    no update, or one of another version, which is said: the base game in it is whole and is built (#2629: until 2026-12-23
    either was built as 1.0.0 without a word). identify_game has read the file: its report tells whether there is one."""
    report = last_json(logs / 'identify-game.log') or {}
    if not any(nca['content_type'] == 0 and nca['bktr'] for nca in report.get('ncas', [])):
        return None
    version = update_version(tree, game, keys, logs)
    if version is None:
        say('the game file also holds an update, but not one this builds (1.2.1 or 1.4.3): building 1.0.0. For 1.4.3, give '
            'its update package too (--update)')
        return None
    say(f'the game file also holds the {VERSIONS[version]["display_version"]} update: building {VERSIONS[version]["display_version"]}')
    return game


def identify_botw_update(tree, update, keys, logs):
    """Breath of the Wild 1.6.0 or 1.9.0, by the verified ExeFS hashes of the update (never by the file name)."""
    for version in ('botw160', 'botw190'):
        exefs = tree / f'extracted/{version}/exefs'
        if source_matches(exefs.parent / 'extraction-manifest.json', update) and exefs_matches(
                exefs, VERSIONS[version]['exefs_sha256'], VERSIONS[version]['title_id']):
            return version
    staging = tree / 'extracted/update-detection-botw'
    if staging.exists(): shutil.rmtree(staging)
    run([tree / '.venv/bin/python', tree.parent / 'botw/scripts/extract_exefs.py', update, '--keys', keys,
         '--output', staging / 'exefs'], logs / 'identify-update-botw.log', cwd=tree)
    version = next((version for version in ('botw160', 'botw190')
                    if exefs_matches(staging / 'exefs', VERSIONS[version]['exefs_sha256'], VERSIONS[version]['title_id'])), None)
    if version is None:
        shutil.rmtree(staging)
        raise BuildError('unsupported Breath of the Wild update module hashes; expected 1.6.0 or 1.9.0 (the file name is not used to choose a version)')
    target = tree / f'extracted/{version}'   # the verified ExeFS is kept, as identify_update does: step_code_botw reuses it
    target.mkdir(parents=True, exist_ok=True)
    if (target / 'exefs').exists(): shutil.rmtree(target / 'exefs')
    (staging / 'exefs').rename(target / 'exefs')
    (staging / 'extraction-manifest.json').replace(target / 'extraction-manifest.json')
    staging.rmdir()
    say(f'update identified by verified ExeFS hashes: Breath of the Wild {VERSIONS[version]["display_version"]}')
    return version


def identify_botw_card(tree, game, keys, logs):
    """Breath of the Wild 1.6.0 or 1.9.0 from a combined card image, by the verified ExeFS hashes of its update Program NCA
    (the one with a BKTR section; never by the file name)."""
    for version in ('botw160', 'botw190'):
        exefs = tree / f'extracted/{version}/exefs'
        if source_matches(exefs.parent / 'extraction-manifest.json', game) and exefs_matches(
                exefs, VERSIONS[version]['exefs_sha256'], VERSIONS[version]['title_id']):
            return version
    staging = tree / 'extracted/update-detection-botw'
    if staging.exists(): shutil.rmtree(staging)
    run([tree / '.venv/bin/python', tree.parent / 'botw/scripts/extract_exefs.py', game, '--keys', keys,
         '--output', staging / 'exefs'], logs / 'identify-card-botw.log', cwd=tree)
    version = next((version for version in ('botw160', 'botw190')
                    if exefs_matches(staging / 'exefs', VERSIONS[version]['exefs_sha256'], VERSIONS[version]['title_id'])), None)
    if version is None:
        shutil.rmtree(staging)
        raise BuildError('unsupported Breath of the Wild card module hashes; expected 1.6.0 or 1.9.0 (the file name is not used to choose a version)')
    target = tree / f'extracted/{version}'   # the verified ExeFS is kept, as identify_update does: step_code_botw reuses it
    target.mkdir(parents=True, exist_ok=True)
    if (target / 'exefs').exists(): shutil.rmtree(target / 'exefs')
    (staging / 'exefs').rename(target / 'exefs')
    (staging / 'extraction-manifest.json').replace(target / 'extraction-manifest.json')
    staging.rmdir()
    say(f'card image identified by verified ExeFS hashes: Breath of the Wild {VERSIONS[version]["display_version"]}')
    return version


def font_report(folder):
    """The fonts bound into the runtime: the pinned hashes identify the reference dump, and a valid font from
    another firmware version is bound by the SHA-256 of its actual bytes (the manifest keeps that value, so
    scripts/prepare_shared_fonts.py writes the real bytes into the runtime)."""
    rows = []
    for kind, (name, expected) in enumerate(EXPECTED['shared_fonts_sha256'].items()):
        path = folder / f'{kind}-{name}.bfttf'
        if not path.is_file():
            raise BuildError(f'missing shared font: {path}')
        digest = sha256(path)
        if digest != expected:
            if not _bfttf_valid(path):
                raise BuildError(f'shared font {name}: not the expected bytes and not a valid BFTTF font '
                                 f'(SHA-256 {digest[:16]}...)')
            say(f'2/4 data: shared font {name} comes from another firmware version; its bytes are bound instead')
        size = path.stat().st_size
        rows.append(dict(type=kind, name=name, bfttf_bytes=size, font_bytes=size - 8, sha256=digest))
    return dict(status='pass', integrity='Each shared font is a valid BFTTF; the reference dump matches its pinned SHA-256',
                fonts=rows)


def validate_fonts(folder):
    report = font_report(folder)
    try:
        manifest = json.loads((folder / 'manifest.json').read_text())
        rows = manifest['fonts']
        if manifest['status'] != 'pass' or len(rows) != 6 or any(
                any(row.get(k) != value for k, value in expected.items())
                for row, expected in zip(rows, report['fonts'])):
            raise ValueError('font manifest differs from its files')
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as e:
        raise BuildError(f'invalid shared-font manifest in {folder}: {e}') from None


def fonts_valid(folder):
    try:
        validate_fonts(folder)
        return True
    except (BuildError, OSError):
        return False


def merge_mod_exefs(tree, mod, version, logs, *, subsdk_runtime=False):
    """Merge a mod's main-module code patches into a copy of the verified retail main (scripts/mod_exefs.py): the
    game's own patch sites are checked first, and the merged module is what the rewrite and the app are built from.
    The retail extracted/<version>/exefs is never touched, so version identification and its pinned hashes stay put."""
    py = tree / '.venv/bin/python'
    staged = tree / f'extracted/{version}/mod-exefs'
    if staged.exists():
        shutil.rmtree(staged)
    main, report_path = staged / 'main', tree / f'extracted/{version}/mod-exefs.json'
    previous = {}                      # the report of the last build: the same patches keep the same rewrite
    if report_path.is_file():
        try:
            previous = json.loads(report_path.read_text())
        except ValueError:
            previous = {}
    run([py, 'scripts/mod_exefs.py', 'apply', '--exefs', tree / f'extracted/{version}/exefs', '--mod', mod,
         '--version', version, '--output', main, '--report', report_path,
         *(['--subsdk-runtime'] if subsdk_runtime else [])],
        logs / f'mod-exefs-{version}.log', cwd=tree)
    merged = json.loads(report_path.read_text())
    if merged.get('status') == 'skipped':           # an exefs/ with nothing to merge into main (a code module the app
        for note in merged.get('notes', []):        # does not load, a main.npdm): the romfs/ half still goes in
            say(f'1/4 code: {note}')
        say(f'1/4 code: nothing to merge for {mod.name}; {version} is built from the retail main')
        return None, None
    if merged.get('status') != 'pass' or merged.get('version') != version:
        raise BuildError(f'{report_path} is not a merge report for {version}')
    # The rewrite of the merged module is cached on the patched module's hash, and on the rewriter itself: a changed
    # patch_nso.py (a new GAME_ADDR patch, a new cut) makes a different rewrite out of the same bytes. patch_nso.py
    # records the same digest in build_src.sha256 next to each image.
    rewriter = sha256(tree/'third_party/d2r/patch_nso.py')
    if previous.get('patched_main_sha256') == merged['patched_main_sha256'] \
            and previous.get('subsdk_runtime') == merged.get('subsdk_runtime') \
            and previous.get('rewritten_main_sha256') and previous.get('rewriter_sha256') == rewriter:
        merged['rewritten_main_sha256'] = previous['rewritten_main_sha256']     # same patches: the rewrite still holds
    merged['rewriter_sha256'] = rewriter
    report_path.write_text(json.dumps(merged, indent=2) + '\n')
    edits = sum(p['edit_count'] for p in merged['patches'])
    say(f"1/4 code: merging {mod.name}'s main-module patch ({edits} edits, {merged['edit_bytes']} bytes of main) "
        f"before the rewrite")
    for note in merged.get('notes', []):
        say(f'   {note}')
    return merged, report_path


def plugin_args(merged, mod):
    plugin = merged.get('subsdk_runtime') if merged else None
    if plugin and 'plugins' in plugin:
        extra = ['--subsdk-group']
        for item in plugin['plugins']:
            extra.extend([mod/'exefs'/item['slot'],item['sha256'],item['profile']])
    else:
        extra = []
    return extra


def step_code(tree, game, keys, env, logs, *, version="v0", mod=None, subsdk_runtime=False):
    expected = VERSIONS[version]
    update_args = [] if version == "v0" else ["--update"]
    py = tree / '.venv/bin/python'
    exefs = tree / f'extracted/{version}/exefs'
    want = expected['exefs_sha256']
    manifest = exefs.parent / 'extraction-manifest.json'
    why = source_mismatch(manifest, game) or (None if exefs_matches(exefs, want, expected['title_id']) else
                                               'the extracted ExeFS is not the verified one')
    if why:
        say(f'1/4 code: extracting the ExeFS from the game file ({why})')
        if exefs.exists():
            shutil.rmtree(exefs)
        source = prepare_update_container(tree, game, keys, logs) if update_args else game
        run([py, 'scripts/extract_exefs.py', source, '--keys', keys, '--output', exefs, *update_args], logs / f'extract_exefs-{version}.log', cwd=tree)
    for n, h in want.items():
        if not (exefs / n).is_file():
            raise BuildError(f'ExeFS {n} is missing; not the supported version')
        got = sha256(exefs / n)
        if got == h:
            continue
        kind = npdm_kind(exefs / n, expected['title_id']) if n == 'main.npdm' else None
        if kind == 'signed':
            say(f"1/4 code: main.npdm is a Nintendo-signed {expected['display_version']} file from another dump; using it")
            continue
        if kind == 'resigned':   # the code modules are checked in this same loop: any mismatch there still stops the build
            say(f"1/4 code: main.npdm of this dump was signed again by a dump tool (not Nintendo's signature, e.g. a changed "
                f"key generation); the game does not use it and the code must match {expected['display_version']}; using it")
            continue
        check(f'ExeFS {n}', got, h)
    merged, merged_path = merge_mod_exefs(tree, mod, version, logs, subsdk_runtime=subsdk_runtime) if mod else (None, None)
    if not (tree / f'extracted/{version}/elf/main-inventory.json').exists():
        run([py, 'scripts/prepare_modules.py', exefs, '--output', tree / f'extracted/{version}/elf'], logs / 'prepare_modules.log', cwd=tree)
    out = tree / f'rewritten/{version}'
    out.mkdir(parents=True, exist_ok=True)
    for name in ('sdk', 'subsdk0', 'main'):
        image = out / f'{name}.patched.bin'
        modded = merged is not None and name == 'main'
        source = tree / f'extracted/{version}/mod-exefs/main' if modded else exefs / name
        target = merged['rewritten_main_sha256'] if modded else expected['rewritten_sha256'][f'{name}.patched.bin']
        if image.exists() and target and sha256(image) == target:
            continue
        say(f'1/4 code: rewriting {name} for Apple silicon' + (' (the big one: about a minute)' if name == 'main' else ''))
        extra = plugin_args(merged if modded else None, mod)
        run([py, 'third_party/d2r/patch_nso.py', source, out, name, *extra], logs / f'rewrite_{version}_{name}.log', cwd=tree,
            env=dict(env, DM_RULESET='native', DM_PRIVATE_GATES='0'))
        if modded:
            # The rewrite of the merged module is not the verified retail rewrite any more: the mod's own edits are
            # bound by the module's hash instead (the report says so, and the loader binds itself to this digest).
            merged['rewritten_main_sha256'] = sha256(image)
            merged_path.write_text(json.dumps(merged, indent=2) + '\n')
        else:
            check(f'rewritten {name}', sha256(image), target)
    # The loader binds itself to these images (scripts/prepare_runtime.py): they are the same bytes as the rewrite that
    # was verified site by site (python3 games/totk/scripts/verify_rewrites.py re-runs that verification, hours) unless
    # --mod merged a patch into main, which the report records.
    digests = {f'{name}.patched.bin': sha256(out / f'{name}.patched.bin') for name in ('main', 'sdk', 'subsdk0')}
    scope = f'hash match with verified {expected["display_version"]} rewrite'
    if merged:
        scope = (f'verified {expected["display_version"]} rewrite, with the main-module patches of {merged["folder"]} '
                 f'merged before it ({merged["patched_main_sha256"][:16]}...); the mod\u2019s bytes are bound by hash')
    report = dict(format=1, status='pass', rom_version=version, scope=scope,
                  module_file_sha256={**{f'extracted/{version}/exefs/{n}': want[n] for n in ('main', 'sdk', 'subsdk0')},
                                      **{f'rewritten/{version}/{n}': digests[n] for n in digests}},
                  **({'mod_exefs': {key: merged[key] for key in
                                    ('folder', 'folder_sha256', 'build_id', 'patches', 'edit_bytes', 'reserved_sites',
                                     'retail_main_sha256', 'patched_main_sha256', 'rewritten_main_sha256',
                                     'rewriter_sha256', 'notes')}} if merged else {}))
    if merged and merged.get('subsdk_runtime'):
        report['mod_exefs']['subsdk_runtime'] = merged['subsdk_runtime']
    report_path = tree / ('analysis/phase12-validation.json' if version == 'v0' else f'analysis/{version}-port/phase12-validation.json')
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2) + '\n')


HEAPDEF = 'System/HeapSize/Product.Nin_NX_NVN.HeapDef.byml.zs'
HEAPDEF_NS2 = 'System/HeapSize/Product.Nin_Ounce_NVN2.HeapDef.byml.zs'


def version_heapdef(version=None):
    """The heap-size table path for `version`: Switch 2 TOTK reads Product.Nin_Ounce_NVN2, Switch 1 reads Product.Nin_NX_NVN."""
    return HEAPDEF_NS2 if version == 'tk2' else HEAPDEF


def mod_heapdef(mod, version=None):
    """The mod's replacement of the heap-size table, when it has one: the 2K/4K overlay is then built on top of it, so the
    mod's own heap sizes and the scaled texture heaps both hold. The player's manifest must leave that file to the app."""
    path = mod / 'romfs' / version_heapdef(version) if mod else None
    return path if path and path.is_file() else None


def mergeable_overlays(version):
    """The app's own overlay files a mod's copy is merged with instead of being left out (scripts/make_mod_manifest.py,
    merge_build_patch): the UI archive whose quick-menu edit the build applies to the mod's own copy (#73)."""
    try:
        from make_romfs_patches import common_archive
        return {common_archive(version)}
    except (ImportError, KeyError):
        return set()


def check_mod_overlays(tree, mod, version):
    """A mod folder may hold files the app replaces itself. They are not a build problem - the player's manifest leaves
    such paths out by itself (games/totk/scripts/make_mod_manifest.py), so the app's version is the one loaded - but say
    so, instead of leaving somebody wondering why the mod's version of a file does nothing. The heap table is the one the
    build folds in (see mod_heapdef), so it is not reported."""
    if not (mod and (mod / 'romfs').is_dir()):
        return []
    replaced = set()
    folders = [tree / f'extracted/{version}/romfs-patches']
    folders += sorted(p for p in (tree / f'extracted/{version}/romfs-patches-out').glob('*') if p.is_dir())
    for folder in folders:
        manifest = folder / 'manifest.tsv'
        if manifest.is_file():
            for line in manifest.read_text().splitlines():
                name = line.split('\t', 1)[0]
                if name and not name.startswith('#'):
                    replaced.add(name)
    mergeable = mergeable_overlays(version)
    heapdef_name = version_heapdef(version)
    clashes = sorted(name for name in replaced
                     if name != heapdef_name and name not in mergeable and (mod / 'romfs' / name).is_file())
    folded = sorted(name for name in replaced if name in mergeable and (mod / 'romfs' / name).is_file())
    if folded:
        say(f"1/4 code: {mod.name}/romfs also holds {folded[0]}, which the app replaces itself: the build's edit is "
            f"merged into the mod's copy, so both apply (#73)")
    if clashes:
        say(f"1/4 code: {mod.name}/romfs also holds {clashes[0]}, which the app replaces itself; a player's manifest "
            f"leaves it out, so the app's version of it is the one loaded")
    return clashes


OVERLAY_RECORD = 'overlay.json'
# The bigger outputs whose heap overlays the app carries: the settings panel's 2K. The game sizes its swapchain and heaps
# for the largest one present and starts at 1080p. Not 4K yet: its heaps need one memory pool above the graphics layer's
# 1 GiB zero-copy limit (games/totk/runtime/game_patches_v143.c, 2026-10-25: the game stopped at the start).
OUTPUT_SIZES = ('2560x1440',)
# The UI laid out for a 16:10 picture, beside the build's other RomFS patches; the launcher picks them by the saved ratio.
TALL_LAYOUT_VERSION, TALL_LAYOUTS = 'v143', 'romfs-patches-16x10'
VR_BIG_SIZES = ('3056x2720', '4576x4080', '4096x4416')   # zeldaVR (--vr): VR native 4K / 4K + MetalFX / native 6K (runtime/game_patches_v143.c vr_big_mode)


def overlay_record(path):
    """The record a 2K output overlay leaves next to its manifest (scripts/make_output_res_overlay.py), or {}: what it
    was built from."""
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return {}


def overlay_stale(out_dir, heapdef, tree):
    """Why the 2K output overlay has to be built again, '' when the one there is current: it is missing, it has no
    record, it was made from another heap table (a --mod build chains the mod's sizes into that table, so without this a
    later build without --mod kept the mod's heap sizes), or the overlay script itself changed."""
    if not (out_dir/'manifest.tsv').is_file():
        return 'missing'
    record = overlay_record(out_dir/OVERLAY_RECORD)
    if not record:
        return 'no record of what it was built from'
    if record.get('heapdef_sha256') != (sha256(heapdef) if heapdef else None):
        return 'built from another heap table'
    if record.get('script_sha256') != sha256(tree/'scripts/make_output_res_overlay.py'):
        return 'built by another version of scripts/make_output_res_overlay.py'
    return ''


def install_mod_romfs(mod, tree, version, out, py, logs):
    """--mod --install-mod-romfs: replace the player's mod folder for this version with the mod's RomFS files, and write
    its manifest against the app just built (games/totk/scripts/mod_folder.py). The replacement is copied and given its
    manifest in a folder next to the player's first, so the player's files are only moved aside for a copy that is
    complete - and not at all when the mod would replace nothing the game loads. They are kept as a backup next to the
    folder, never deleted. The manifest leaves out the paths the
    app replaces itself, the heap table included: mod_heapdef (see above) folded its sizes into the 2K overlay."""
    log = logs / f'mod-manifest-{version}.log'
    try:
        installed = mod_folder.install(mod, version, out, py, tree, say=say)
    except mod_folder.InstallError as e:
        log.write_text(e.output + '\n')
        for line in e.output.splitlines()[-3:]:
            say(f'   {line}')
        raise BuildError(f'the app itself is built, but {mod_folder.mods_folder(version)} was not replaced: {e} '
                         f'(it holds what it held before; fix {mod.name}/romfs, then write the manifest again with '
                         f'scripts/make_mod_manifest.py)') from None
    if installed is None:
        return None
    log.write_text('\n'.join(installed.manifest) + '\n')
    say(f'4/4 app: {installed.folder} holds {installed.copied} files from {mod.name}/romfs now'
        + (f' (what it held before: {installed.backup}; delete that folder once you no longer need it)'
           if installed.backup else ''))
    for line in installed.manifest:                 # the notes and the summary; a mod's notes are a handful
        say(f'   {line}')
    return installed.folder


def say_mod_copy_steps(mod, tree, version, out):
    """--mod without --install-mod-romfs: the version's mod folder is the player's own, so the build leaves it alone and
    only says how to fill it."""
    if not (mod/'romfs').is_dir():
        say(f'4/4 app: {mod.name} has no romfs/: its code patches are in the app, and there is no data half to copy')
        return
    folder = mod_folder.mods_folder(version)
    say(f'4/4 app: {mod.name}/romfs was not installed: {folder} is your folder, and a build only replaces it when you '
        f'pass --install-mod-romfs (which keeps what it held as a backup next to it). To do it by hand:')
    say(f'   rsync -a --exclude=\'.DS_Store\' --exclude=\'manifest.tsv\' "{mod}/romfs/" "{folder}/"')
    # the checkout's script, not the work folder's copy: it merges a texture pack's size table with tools/builder
    say(f'   "{tree / ".venv/bin/python"}" "{REPO}/games/totk/scripts/make_mod_manifest.py" "{folder}" --app "{out}" '
        f'--version {version}')


def copy_shared_fonts(shared_fonts, fonts):
    """A previously extracted shared-font folder into the work folder: the actual bytes are checked, not just its manifest."""
    report = font_report(shared_fonts)
    if shared_fonts.resolve() != fonts.resolve():
        if fonts.exists():
            shutil.rmtree(fonts)
        fonts.mkdir(parents=True)
        for f in report['fonts']:
            name = f"{f['type']}-{f['name']}.bfttf"
            shutil.copy2(shared_fonts / name, fonts / name)
    (fonts / 'manifest.json').write_text(json.dumps(report, indent=2) + '\n')


def step_data(tree, game, keys, logs, *, firmware=None, shared_fonts=None, mod=None, update=False, app=None):
    """1.0.0's RomFS, the shared fonts and 1.0.0's overlays. An update build needs only the fonts: its merge reads the base
    game file itself (extract_update_romfs.py without --base-romfs) and its overlays are made from the merged image
    (step_update_data); 1.0.0's image and overlays were 4.5 minutes and 17 GB of nothing in each fresh 1.4.3 build."""
    py = tree / '.venv/bin/python'
    romfs = tree / 'extracted/v0/romfs'
    why = None if update else romfs_mismatch(romfs, EXPECTED)
    if update:
        say('2/4 data: the 1.0.0 RomFS is not extracted: the update\'s merge reads the base game file itself')
    if why and not adopt_game_data(tree, app, 'v0', romfs, logs):
        say(f'2/4 data: extracting and verifying the RomFS (17 GB, a minute or two): {why}')
        if romfs.exists():
            shutil.rmtree(romfs)
        run([py, 'scripts/extract_romfs.py', '--keys', keys], logs / 'extract_romfs.log', cwd=tree)
        r = json.loads((romfs / 'index.json').read_text())
        check('RomFS', r['romfs_sha256'], EXPECTED['romfs']['sha256'])
    fonts = tree / 'extracted/firmware/shared-fonts'
    if not fonts_valid(fonts):
        if shared_fonts:
            copy_shared_fonts(shared_fonts, fonts)
        else:
            if not firmware and input_kind(game) == 'nsp':
                raise BuildError('NSP needs --firmware or --shared-fonts because no valid shared fonts are cached')
            say('2/4 data: extracting the system shared fonts')
            if fonts.exists():
                shutil.rmtree(fonts)
            source_args = ['--firmware', firmware] if firmware else ['--xci', game]
            run([py, 'scripts/extract_shared_fonts.py', '--keys', keys, *source_args, '--output', fonts],
                logs / 'shared_fonts.log', cwd=tree)
        validate_fonts(fonts)
    if update:
        return
    if not (tree / 'extracted/v0/romfs-patches/manifest.tsv').exists():
        say('2/4 data: RomFS overlays (quick-menu capture timing, game-over retry)')
        run([py, 'scripts/make_romfs_patches.py'], logs / 'romfs_patches.log', cwd=tree)
    heapdef = mod_heapdef(mod)
    for size in OUTPUT_SIZES:   # the game takes the largest one present (runtime/game_patches.c output_res_auto)
        overlay = tree / f'extracted/v0/romfs-patches-out/{size}'
        why = overlay_stale(overlay, heapdef, tree)
        if why:
            say(f'2/4 data: RomFS overlay for the {size} output (the settings panel\'s resolution): {why}'
                + ('; built on top of the mod\'s heap sizes' if heapdef else ''))
            run([py, 'scripts/make_output_res_overlay.py', size, *(['--heapdef', heapdef] if heapdef else [])],
                logs / f'output_res_overlay-{size}.log', cwd=tree)


def build_hactool(tree, logs):
    placed = tree.parent / 'src/hactool-prebuilt/hactool'
    if prebuilt.place(REPO, 'hactool', placed):   # the release's, from the same pinned commit and hooks (tools/prebuilt.py)
        return placed
    prebuilt.compiler_needed('hactool')
    source = tree.parent / 'src/hactool'
    git_fetch(*HACTOOL, source, logs/'fetch-hactool.log')
    # Add an explicit private title-key file, so base NSP and update tickets do not
    # need command-line keys or changes to the player's HOME/.switch files.
    main = source/'main.c'
    text = main.read_text()
    old = 'FILE *titlekeyfile = open_key_file("title");'
    new = 'FILE *titlekeyfile = getenv("MNG_TITLE_KEYS") ? fopen(getenv("MNG_TITLE_KEYS"), "rb") : open_key_file("title");'
    if new not in text:
        if text.count(old) != 1:
            raise BuildError('pinned hactool title-key hook changed')
        main.write_text(text.replace(old, new))
    # Expose only the bounded Program NCA inside the original XCI/NSP as a
    # seekable FILE. This avoids a second 17 GB base copy during BKTR merging.
    text = main.read_text()
    if '#define _DARWIN_C_SOURCE 1' not in text:
        text = '#define _DARWIN_C_SOURCE 1\n' + text
        main.write_text(text)
    hook = 'static FILE *mng_open_base(const char *path)'
    if hook not in text:
        helper = r'''
typedef struct { FILE *file; off_t start, size, position; } mng_base_range;
static int mng_base_read(void *cookie, char *buffer, int count) {
    mng_base_range *range = cookie;
    off_t left = range->size - range->position;
    if (left < count) count = (int)left;
    if (!count) return 0;
    if (fseeko(range->file, range->start + range->position, SEEK_SET)) return -1;
    int got = (int)fread(buffer, 1, count, range->file);
    if (!got && ferror(range->file)) return -1;
    range->position += got;
    return got;
}
static fpos_t mng_base_seek(void *cookie, fpos_t offset, int whence) {
    mng_base_range *range = cookie;
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? range->position : whence == SEEK_END ? range->size : -1;
    if (base < 0 || offset < -base || offset > range->size - base) return (fpos_t)-1;
    return (fpos_t)(range->position = base + offset);
}
static int mng_base_close(void *cookie) {
    mng_base_range *range = cookie;
    int result = fclose(range->file); free(range); return result;
}
static FILE *mng_open_base(const char *path) {
    const char *start = getenv("MNG_BASE_RANGE_OFFSET"), *size = getenv("MNG_BASE_RANGE_SIZE");
    if (!start && !size) return fopen(path, "rb");
    if (!start || !size) return NULL;
    char *end1, *end2;
    unsigned long long a = strtoull(start, &end1, 10), n = strtoull(size, &end2, 10);
    if (!*start || !*size || *end1 || *end2 || a > INT64_MAX || !n || n > INT64_MAX - a) return NULL;
    mng_base_range *range = calloc(1, sizeof(*range));
    if (!range) return NULL;
    range->file = fopen(path, "rb"); range->start = (off_t)a; range->size = (off_t)n;
    if (!range->file) { free(range); return NULL; }
    if (fseeko(range->file, 0, SEEK_END) || ftello(range->file) < (off_t)(a + n)) { mng_base_close(range); return NULL; }
    FILE *view = funopen(range, mng_base_read, NULL, mng_base_seek, mng_base_close);
    if (!view) mng_base_close(range);
    return view;
}
'''
        marker = 'int main(int argc, char **argv)'
        if text.count(marker) != 1 or text.count('nca_ctx.tool_ctx->base_file = fopen(optarg, "rb")') != 2:
            raise BuildError('pinned hactool bounded base-file hook changed')
        text = text.replace(marker, helper + '\n' + marker)
        text = text.replace('nca_ctx.tool_ctx->base_file = fopen(optarg, "rb")',
                            'nca_ctx.tool_ctx->base_file = mng_open_base(optarg)')
        main.write_text(text)
    # Some newer cumulative update NCAs leave sector-aligned padding after the
    # BKTR subsection table. The relocation and subsection tables still have to
    # be contiguous and remain inside the section; IVFC verification below
    # validates the reconstructed RomFS data. Keep hactool's strict default for
    # the table boundary and permit only this unused trailing section space.
    nca = source/'nca.c'
    text = nca.read_text()
    old = ('sb->relocation_header.offset + sb->relocation_header.size != sb->subsection_header.offset ||\n'
           '            sb->subsection_header.offset + sb->subsection_header.size != ctx->size')
    new = ('sb->relocation_header.offset + sb->relocation_header.size != sb->subsection_header.offset ||\n'
           '            sb->subsection_header.offset + sb->subsection_header.size > ctx->size ||\n'
           '            (ctx->size - (sb->subsection_header.offset + sb->subsection_header.size)) % 0x200 != 0')
    if new not in text:
        if text.count(old) != 1:
            raise BuildError('pinned hactool BKTR layout check changed')
        nca.write_text(text.replace(old, new))
    text = nca.read_text()
    old = 'if (ctx->bktr_ctx.subsection_block->total_size != sb->subsection_header.offset) {'
    new = ('if (ctx->bktr_ctx.subsection_block->total_size != sb->subsection_header.offset &&\n'
           '            (sb->relocation_header.size > sb->subsection_header.offset ||\n'
           '             ctx->bktr_ctx.subsection_block->total_size != sb->subsection_header.offset - sb->relocation_header.size)) {')
    if new not in text:
        if text.count(old) != 1:
            raise BuildError('pinned hactool BKTR total-size check changed')
        nca.write_text(text.replace(old, new))
    config = source/'config.mk'
    if not config.exists():
        shutil.copy2(source/'config.mk.template', config)
    run(['make', '-j2', 'CC=clang'], logs/'hactool-build.log', cwd=source)
    return source/'hactool'


def remove_large_output_overlays(tree, version):
    """The 4K and 5K canvas overlays (with or without a scene size) left by an earlier build are removed before each
    build: without either option the runtime keeps 2560x1440 as its largest output size (its swapchain and heaps;
    runtime/game_patches_v143.c), with the options the build makes the current set again."""
    for folder in (tree / f'extracted/{version}/romfs-patches-out').glob('*'):
        if not folder.name.startswith(('3840x2160', '5120x2880', *VR_BIG_SIZES)):   # VR's: only a --vr build makes them
            continue
        if folder.is_dir():
            shutil.rmtree(folder)


NATIVE_4K_MEMORY = 16 << 30   # a Mac with this much memory or more builds native 4K by default (user 2026-10-30)


def native_4k_default(memory=None):
    """Native 4K unless asked otherwise: on a Mac with 16 GB of memory or more (the build runs on the Mac that plays).
    A native 4K app reserves its heaps for a 3840x2160 scene: about 1.4 GiB more than a 2K one, whatever is shown."""
    if memory is None:
        try:
            memory = int(subprocess.check_output(['sysctl', '-n', 'hw.memsize'], text=True).strip())
        except (OSError, subprocess.CalledProcessError, ValueError):
            return False
    return memory >= NATIVE_4K_MEMORY - (256 << 20)   # 16 GB Macs report exactly 16 GiB; a little slack


NATIVE_5K_MEMORY = 32 << 30   # default 5K on 32 GB-plus Macs; an explicit --native-5k still works below this


def native_5k_default(memory=None):
    """Include the 5K canvas on 32 GB-plus Macs; unknown memory keeps the smaller build."""
    if memory is None:
        try:
            memory = int(subprocess.check_output(['sysctl', '-n', 'hw.memsize'], text=True).strip())
        except (OSError, subprocess.CalledProcessError, ValueError):
            return False
    return memory >= NATIVE_5K_MEMORY - (256 << 20)


def native_5k_enabled(platform, version, requested=None, native_4k=None):
    """The build's capability, not its selected resolution. Explicit choices take priority over memory."""
    if platform != 'macos' or version not in ('v143', 'botw160', 'botw190', 'tk2', 'bw2'):   # tk2, bw2: the NS2 Editions (main_ns2)
        return False
    if requested is not None:
        return requested
    return native_4k is not False and native_5k_default()


def native_5k_roomy(memory=None):
    """Whether this Mac has the memory native 5K is meant for (a 5120x2880 canvas and scene, opt-in)."""
    if memory is None:
        try:
            memory = int(subprocess.check_output(['sysctl', '-n', 'hw.memsize'], text=True).strip())
        except (OSError, subprocess.CalledProcessError, ValueError):
            return True   # unknown: no warning
    return memory >= NATIVE_5K_MEMORY - (256 << 20)


def large_output_overlay_args(native_4k=False, native_5k=False):
    """The canvas/scene resource sets shared by a full build and a 5K runtime-update promotion."""
    steps = []
    for canvas, scenes, enabled in (
            ('3840x2160', ('1920x1080', '2560x1440', '3840x2160'), native_4k or native_5k),
            ('5120x2880', ('1920x1080', '2560x1440', '3840x2160', '5120x2880'), native_5k)):
        if enabled:
            steps.append([canvas])
            steps.extend([canvas, '--scene', scene] for scene in scenes)
    return steps


def tall_layout_steps(tree, version):
    """(script, arguments) that make TALL_LAYOUTS from the work folder's RomFS, once make_romfs_patches.py has run."""
    data = tree/f'extracted/{version}'
    return [('make_romfs_patches.py', ['--aspect', '2560x1600', '--output-dir', data/TALL_LAYOUTS]),
            ('live_layouts.py', [data/'romfs-patches', data/TALL_LAYOUTS])]


def step_update_data(tree, game, update, keys, logs, *, version, mod=None, native_4k=False, native_5k=False, vr=False, app=None):
    expected = VERSIONS[version]
    folder = tree/f'extracted/{version}/romfs'
    index = folder/'index.json'
    why = romfs_mismatch(folder, expected, need_pass=True)
    if why and not adopt_game_data(tree, app, version, folder, logs):
        hactool = build_hactool(tree, logs)
        if folder.exists():
            shutil.rmtree(folder)
        say(f'2/4 update: merging base + {expected["display_version"]} and verifying all IVFC levels: {why}')
        run([tree/'.venv/bin/python', 'scripts/extract_update_romfs.py', game, update,
             '--keys', keys, '--hactool', hactool, '--output', folder], logs/'update-romfs.log', cwd=tree)
        report = json.loads(index.read_text())
        check(f'{expected["display_version"]} RomFS', report['romfs_sha256'], expected['romfs']['sha256'])
        check(f'{expected["display_version"]} RomFS size', report['romfs_size'], expected['romfs']['size'])
    heapdef = mod_heapdef(mod)
    if heapdef:
        say(f'2/4 update: the overlays are built on the mod\'s heap sizes ({heapdef})')
    steps = [('make_romfs_patches.py', [])] + [('make_output_res_overlay.py', [size]) for size in OUTPUT_SIZES]
    if version in ('v143', 'v121'):   # a TOTK_RENDER_RES scene above 1600x900 grows the same heaps (runtime/game_patches*.c)
        steps += [('make_output_res_overlay.py', [canvas, '--scene', scene])
                  for canvas in ('1920x1080', *OUTPUT_SIZES) for scene in ('1920x1080', *OUTPUT_SIZES)]
    remove_large_output_overlays(tree, version)   # remove stale 4K/5K overlays even when a later build disables them
    steps += [('make_output_res_overlay.py', args) for args in large_output_overlay_args(native_4k, native_5k)]
    if vr:   # zeldaVR (--vr): the headset-shaped canvases of VR native 4K / 4K + MetalFX / native 6K
        steps += [('make_output_res_overlay.py', [size, '--scene', size]) for size in VR_BIG_SIZES]
    if version == TALL_LAYOUT_VERSION:   # the Mac's 16:10 UI layouts (runtime/ui_layouts.h), and what changes them in the running game
        steps += tall_layout_steps(tree, version)
    for i, (script, arguments) in enumerate(steps):
        if heapdef and script == 'make_output_res_overlay.py':   # every variant of the file keeps the mod's heap sizes
            arguments = [*arguments, '--heapdef', heapdef]
        run([tree/'.venv/bin/python', 'scripts/'+script, *arguments, '--version', version],
            logs/(version+'-'+script+(f'-{i}' if i > 1 else '')+'.log'), cwd=tree)


def spirv_cross_sources(tree, logs):
    """The pinned SPIRV-Cross sources at tree/tooling/spirv-cross (git; for compiling the program, or an iPhone / iPad
    build's in-app translator)."""
    if (tree / 'tooling/spirv-cross').exists():
        return
    (tree / 'tooling').mkdir(exist_ok=True)
    say('fetching the pinned SPIRV-Cross sources')
    git_fetch(*SPIRV_CROSS, tree.parent / 'src/SPIRV-Cross', logs / 'fetch-spirv-cross.log')
    link(tree / 'tooling/spirv-cross', tree.parent / 'src/SPIRV-Cross')


def build_spirv_cross(tree, logs):
    """The spirv-cross program with clang (the sources and flags of SPIRV-Cross's CMake Release build of it), or the
    release's prebuilt one of this source (tools/prebuilt.py)."""
    if prebuilt.place(REPO, 'spirv-cross', tree / 'build/spirv-cross/spirv-cross'):
        return
    prebuilt.compiler_needed('SPIRV-Cross')
    spirv_cross_sources(tree, logs)
    src, out = tree / 'tooling/spirv-cross', tree / 'build/spirv-cross'
    objs = out / 'obj'
    objs.mkdir(parents=True, exist_ok=True)

    def compile_one(name):
        run(['xcrun', 'clang++', *SPIRV_CROSS_FLAGS, '-c', src / name, '-o', objs / (name + '.o')],
            logs / 'spirv-cross' / (name + '.log'), quiet=False)
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        list(pool.map(compile_one, SPIRV_CROSS_SOURCES))
    run(['xcrun', 'clang++', '-arch', 'arm64', *[objs / (n + '.o') for n in SPIRV_CROSS_SOURCES], '-o', out / 'spirv-cross'],
        logs / 'spirv-cross' / 'link.log', quiet=False)


def build_device_translator(tree, logs, version=None):
    """The iPhone / iPad app's shader translator (totk_shader_rt.m DEVICE_XLATE): the game's totk_xlate service as a
    NativeAOT static library from this repository (game_device_translator: prebuilt/ios-arm64/libtotk_xlate.a, made by
    tools/totk_xlate/publish_ios_lib.sh, checked against its .sha256) and SPIRV-Cross for the device from the pinned
    sources (the program's sources without main.cpp, and spirv_cross_inproc.cpp, which includes it). build_ipa.py links
    both from build/ios-xlate when they are there; the app then translates a variant its startup shaders lack in the
    background instead of skipping its draws until the Mac fills it in."""
    lib_dir = game_device_translator(tree, version).parent
    prebuilt = [lib_dir / name for name in ('libtotk_xlate.a', 'libtotk_xlate_bootstrap.o')]
    for lib in prebuilt:
        want = (lib.parent / (lib.name + '.sha256')).read_text().split()[0]
        if not lib.is_file() or sha256(lib) != want:
            raise BuildError(f'{lib}: not the file this repository ships (its SHA-256 differs from {lib.name}.sha256); '
                             f'check it out again, or rebuild both with games/totk/tools/totk_xlate/publish_ios_lib.sh '
                             f'(with its folder, whose libtotk_xlate.patches names its patches)')
    spirv_cross_sources(tree, logs)
    src, out = tree / 'tooling/spirv-cross', tree / 'build/ios-xlate'
    objs = out / 'obj'
    objs.mkdir(parents=True, exist_ok=True)
    flags = [*SPIRV_CROSS_FLAGS, '-target', 'arm64-apple-ios26.0']
    jobs = [(src / n, objs / (n + '.o'), []) for n in SPIRV_CROSS_SOURCES if n != 'main.cpp']
    jobs.append((tree / 'tools/totk_xlate/spirv_cross_inproc.cpp', objs / 'spirv_cross_inproc.o', ['-I', src]))

    def compile_one(job):
        source, obj, extra = job
        run(['xcrun', '--sdk', 'iphoneos', 'clang++', *flags, *extra, '-c', source, '-o', obj],
            logs / 'ios-spirv-cross' / (obj.name + '.log'), quiet=False)
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        list(pool.map(compile_one, jobs))
    (out / 'libtotk_spirv_cross.a').unlink(missing_ok=True)
    run(['xcrun', 'ar', 'rcs', out / 'libtotk_spirv_cross.a', *[obj for _, obj, _ in jobs]], logs / 'ios-spirv-cross' / 'ar.log', quiet=False)
    for lib in prebuilt:
        clone(lib, out / lib.name)


def check_translator(tree, version=None):
    """The shader translation service of a version (game_translator): a native program in this repository (no .NET
    needed to build or to play)."""
    translator = game_translator(tree, version)
    want = (translator.parent / 'totk_xlate.sha256').read_text().split()[0]
    if not translator.is_file() or sha256(translator) != want:
        raise BuildError(f'{translator}: not the shader translator this repository ships (its SHA-256 differs from '
                         f'totk_xlate.sha256); check it out again, or rebuild it with games/totk/tools/totk_xlate/publish_native.sh '
                         f'(with its folder, whose totk_xlate.patches names its patches)')
    return translator


def step_shaders(tree, logs, *, version='v0', shader_list=None):
    """shader_list: another shared list than the work folder's games/totk/assets copy (shader_update.py: the newest from
    GitHub)."""
    if not (tree / 'build/spirv-cross/spirv-cross').exists():
        say('3/4 shaders: building SPIRV-Cross with clang')
        build_spirv_cross(tree, logs)
    translator = check_translator(tree)
    say('3/4 shaders: discovering and translating startup shaders from your game data')
    run([tree/'.venv/bin/python', 'scripts/prepare_shader_seed.py',
         '--romfs', tree/f'extracted/{version}/romfs', '--output', tree/f'build/shader-seed/{version}',
         '--translator', translator, '--spirv-cross', tree/'build/spirv-cross/spirv-cross',
         '--version', version, '--modules', tree/f'rewritten/{version}', *(['--shader-list', shader_list] if shader_list else [])],
        logs/'prepare-shader-seed.log', cwd=tree)


def xcodes_on_volumes(volumes):
    """Xcode*.app at the top of each volume or one folder down. Symlinks are skipped: 'Macintosh HD' links to /, where
    one folder down is /home, an automount whose open can block forever."""
    disks = [v for v in sorted(volumes.iterdir()) if not v.is_symlink()] if volumes.is_dir() else []
    return [p for pattern in ('Xcode*.app', '*/Xcode*.app') for v in disks for p in sorted(v.glob(pattern))]


def developer_dirs():
    """Developer folders that may hold the Metal toolchain: DEVELOPER_DIR, the one xcode-select points at, Xcode*.app in
    /Applications, then any Xcode Spotlight knows (one kept outside /Applications, for example next to the game)."""
    found = [os.environ['DEVELOPER_DIR']] if os.environ.get('DEVELOPER_DIR') else []
    try:
        found.append(subprocess.check_output(['xcode-select', '-p'], text=True, stderr=subprocess.DEVNULL).strip())
    except (OSError, subprocess.CalledProcessError):
        pass
    found += [str(p / 'Contents/Developer') for p in sorted(Path('/Applications').glob('Xcode*.app'))]
    found += [str(p / 'Contents/Developer') for p in sorted(Path.home().glob('Applications/Xcode*.app'))]
    # An Xcode kept on another volume, at its top or one folder down (Spotlight may not index it)
    found += [str(p / 'Contents/Developer') for p in xcodes_on_volumes(Path('/Volumes'))]
    try:
        spotlight = subprocess.check_output(['mdfind', "kMDItemCFBundleIdentifier == 'com.apple.dt.Xcode'"], text=True,
                                            stderr=subprocess.DEVNULL)
        found += [line + '/Contents/Developer' for line in spotlight.splitlines() if line.endswith('.app')]
    except (OSError, subprocess.CalledProcessError):
        pass
    return list(dict.fromkeys(d for d in found if d))


def metal_compiler():
    """(compiler, its version, the environment to run it with), or None. Apple's offline shader compiler comes with an
    Xcode's optional Metal toolchain, not the command line tools, so when the selected folder has none the other Xcodes
    on this Mac are tried."""
    for developer in developer_dirs():
        env = dict(os.environ, DEVELOPER_DIR=developer)
        found = subprocess.run(['xcrun', '--find', 'metal'], capture_output=True, text=True, env=env)
        metal = found.stdout.strip()
        if found.returncode or not metal:
            continue
        version = subprocess.run([metal, '--version'], capture_output=True, text=True, env=env)
        if not version.returncode and version.stdout:
            return metal, version.stdout.splitlines()[0], env
    return None


def llvm_objdump():
    """The disassembler of the rewrite check (third_party/d2r/structck.py LLVM_OBJDUMP), or None. Xcode and the command line
    tools both have it. The folder xcode-select points at may not (the site's reports 2170-2173: Ocarina of Time stopped at
    the check although an Xcode with the Metal compiler was there), so every developer folder of this Mac is asked."""
    if os.environ.get('LLVM_OBJDUMP'):
        return os.environ['LLVM_OBJDUMP']
    for developer in [*developer_dirs(), '/Library/Developer/CommandLineTools']:
        found = subprocess.run(['xcrun', '--find', 'llvm-objdump'], capture_output=True, text=True,
                               env=dict(os.environ, DEVELOPER_DIR=developer))
        tool = found.stdout.strip()
        if not found.returncode and tool and os.access(tool, os.X_OK):
            return tool
    return None


def with_objdump(command):
    """The command of a rewrite check, told which disassembler to use (LLVM_OBJDUMP)."""
    tool = llvm_objdump()
    if not tool:
        raise BuildError('no llvm-objdump was found, which the check of the rewritten code needs: it comes with Xcode and with '
                         'the command line tools (xcode-select --install)')
    return ['/usr/bin/env', f'LLVM_OBJDUMP={tool}', *command]


# The options of totk_precise_opts() in nvn_mtl.m: the translated shaders need exactly rounded float arithmetic.
METAL_FLAGS = ['-fmetal-math-mode=safe']
# Adapted from stan69b/nxnative oot-clean 56b73f21 (seedds, MIT); see THIRD_PARTY_NOTICES.md.
METAL_BRACKET_LIMIT = 256
_BRACKETS = bytes.maketrans(b'([{)]}', b'((()))')
_NOT_BRACKETS = bytes(c for c in range(256) if c not in b'([{)]}')


def bracket_depth(msl):
    """Count the combined nesting of all three bracket kinds in generated MSL."""
    # shortcut: comments/literals count too; use a lexer if this accepts arbitrary handwritten MSL.
    marks = Path(msl).read_bytes().translate(_BRACKETS, _NOT_BRACKETS)
    return max(itertools.accumulate(1 if c == 0x28 else -1 for c in marks), default=0)


def metal_flags(msl):
    """Raise the parser limit only for deeply nested generated sources (unrolled early-exit loops)."""
    # A higher parser limit changes no code generation: keep it out of METAL_FLAGS and the shared cache stamp.
    if bracket_depth(msl) > METAL_BRACKET_LIMIT:
        return [*METAL_FLAGS, '-fbracket-depth=1024']
    return METAL_FLAGS


def shader_chain():
    """The translation chain of this repository's runtime (DMSH_CHAIN in dmsh_chain.h)."""
    text = (GAME / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: totk\b', text).group(1)


def variant_folder(game):
    """Where the game keeps the source of each patched shader variant it compiled while it was played (nvn_mtl.m
    variant_library: sampler border colours, missing varyings, the layer index, no depth output, MetalFX roles), named by
    its SHA-256: the player's shader cache, ~/Library/Application Support/MacNativeGames/<game>/shader-cache/rt-<chain>."""
    return Path.home()/'Library/Application Support/MacNativeGames'/APPS[game][2]/f'shader-cache/rt-{shader_chain()}/variants'


def variant_sources_in(folder):
    """Recorded variant sources in `folder` whose name is their SHA-256 (non-regular entries and mismatches left out)."""
    folder = Path(folder)
    try:
        entries = sorted(folder.iterdir())
    except (FileNotFoundError, NotADirectoryError):
        return []
    out = []
    for p in entries:
        if p.suffix != '.metal' or len(p.stem) != 64:
            continue
        try:
            if not stat.S_ISREG(p.stat().st_mode):
                continue
            digest = sha256(p)
        except FileNotFoundError:
            continue
        if digest == p.stem:
            out.append(p)
    return out


def variant_sources(game, extra_folders=()):
    """The recorded variant sources whose name is their SHA-256 (anything else is left out). Compiled ahead with the
    startup shaders, they are loaded by the game instead of compiled when a draw first needs them: 80-225 ms each on the
    submit thread with a cold Metal cache, and most of those draws cannot be deferred (2026-10-22)."""
    seen = {}
    for folder in (variant_folder(game), *(Path(p) for p in extra_folders)):
        for p in variant_sources_in(folder):
            seen.setdefault(p.stem, p)
    return [seen[k] for k in sorted(seen)]


NO_METAL_COMPILER = ('no Metal shader compiler was found: it comes with an Xcode\'s Metal toolchain (Xcode > Settings > '
                     'Components > Metal Toolchain, or xcodebuild -downloadComponent MetalToolchain), not with the command '
                     'line tools xcode-select may point at; with an Xcode elsewhere, run with '
                     'DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer (its path)')


REFUSED_LIBS = 'refused.json'   # build/shader-libs/: the digests the compiler of compiler.txt did not compile


def shader_lib_options(identity):
    """The compile options a compiler.txt names (its words that start with '-'): what the libraries' code depends on."""
    return [word for word in identity.split() if word.startswith('-')]


def shader_libs_restart(stamp, options):
    """Why the libraries beside compiler.txt `stamp` must all be compiled again, or None. Only other compile options
    (`options`: what this run compiles with) change what a library's code does. Another Metal compiler does not: each
    library is named by its source's SHA-256, compiled once and kept, as the translator that wrote that source is never
    upgraded day to day (user 2026-12-13: "ns1游戏的翻译器不允许升级 为什么要重新编译着色器？？？"). Until then a new compiler
    compiled all of them again, which changes only their bytes, and new bytes make every pipeline archive entry made with
    the old ones miss: Breath of the Wild 1.9's update that day added one shader and compiled all 15,500 (5.5 min) because
    the Mac's compiler had gone from 32023.883 to 32023.922.4; the app's archive was made again (93 s) and the player's
    own missed at the next start. Libraries of an older compiler work on a newer macOS: a second Tears of the Kingdom copy
    made its pipelines from 28,058 libraries of 32023.864 on macOS 27.2.1 that day.
    compiler.txt names the compiler of the last run (refused.json is its), not of every library. To compile them all
    again with the Mac's compiler on purpose, remove the folder."""
    try:
        was = shader_lib_options(Path(stamp).read_text())
    except OSError:
        return None
    if was != list(options):
        return f'the compile options changed ({" ".join(was) or "none"} -> {" ".join(options) or "none"})'
    return None


def refused_shader_libs(tree, compiler):
    """The startup shaders (by their source's SHA-256) the Metal compiler `compiler` (metal_compiler()'s second item)
    refused in the work folder's last step_shader_libs; empty when another compiler made those libraries or none did."""
    libs = tree/'build/shader-libs'
    try:
        if (libs/'compiler.txt').read_text() != ' '.join([compiler, *METAL_FLAGS]):
            return frozenset()
        return frozenset(json.loads((libs/REFUSED_LIBS).read_text()))
    except (OSError, ValueError, TypeError):
        return frozenset()


def step_shader_libs(tree, logs, *, version='v0', required=False, seed=None, patched_variants=True, stage='3/4 shaders'):
    """Compile the startup shaders ahead of time. Metal's own cache of shaders compiled at launch does not follow the
    app to a folder whose path has another length (step_warm_metal); these files go inside the app. Each is named by the
    SHA-256 of its source, so the game loads only an exact match, and a rebuild reuses every shader that did not change.
    required: no compiler is an error (update_runtime.py --seed / --shader-libs), not a skip. A new seed without its
    libraries leaves the game compiling its shaders from source at every cold start: an app updated that way had
    libraries for 1,890 of the 17,884 shaders its warm-up loads (2026-11-18).
    Another game's packaging takes the same step (not a copy) for its own seed: seed, its folder; patched_variants=False,
    none of Tears of the Kingdom's / Breath of the Wild's patched variants; stage, the progress lines' stage of its own
    build (tools/builder/progress.py reads 'i/N word:' lines as stages; Animal Crossing, 2026-12-12)."""
    seed = Path(seed) if seed else tree/f'build/shader-seed/{version}'
    sources = sorted(seed.glob('*.metal'))
    found = metal_compiler()
    if not found:
        if required:
            raise BuildError(f'{NO_METAL_COMPILER}; the app was not changed')
        say(f'{stage}: WARNING: no Metal toolchain (xcodebuild -downloadComponent MetalToolchain), so the startup shaders '
            "go into Metal's cache for the app's location at the end of the build instead; moving the app makes them cold again")
        return
    metal, compiler, metal_env = found
    libs = tree/'build/shader-libs'
    stamp = libs/'compiler.txt'
    identity = ' '.join([compiler, *METAL_FLAGS])
    restart = shader_libs_restart(stamp, METAL_FLAGS)
    if restart:
        say(f'{stage}: compiling every startup shader again: {restart}')
        shutil.rmtree(libs)
    elif stamp.is_file() and stamp.read_text() != identity:
        say(f'{stage}: the Mac has another Metal compiler ({compiler}); the libraries already compiled are kept and only '
            'shaders without one are compiled (shader_libs_restart)')
    libs.mkdir(parents=True, exist_ok=True)
    stamp.write_text(identity)
    todo = {}
    known = seed_digests(seed)   # the digests the seed's preparation checked
    for src in sources:
        digest = seed_sha256(src.parent, src.name, known)
        if not (libs/f'{digest}.metallib').is_file():
            todo.setdefault(digest, src)
    variants = []
    if patched_variants:
        ns2 = ns2_game(version)
        if ns2:
            if version not in APPS:
                raise BuildError(f'unknown Switch 2 game version for patched variants: {version}')
            game = version
        else:
            game = 'botw' if version.startswith('botw') else 'totk'
        extra = (tree/f'build/mac-pipelines/{version}/cache/variants',) if ns2 else ()
        variants = variant_sources(game, extra)
    for src in variants:
        if not (libs/f'{src.stem}.metallib').is_file():
            todo.setdefault(src.stem, src)
    patched = f' and {len(variants)} patched variants' if patched_variants else ''
    say(f'{stage}: compiling {len(todo)} of {len(sources)} startup shaders{patched} ahead of time')

    def compile_one(item):
        digest, src = item
        partial = libs/f'{digest}.partial'
        flags = metal_flags(src) if ns2_game(version) else METAL_FLAGS
        r = subprocess.run([metal, *flags, '-o', partial, src], capture_output=True, text=True, env=metal_env)
        if r.returncode:
            partial.unlink(missing_ok=True)
            return digest, f'{src.name}\n{r.stdout}{r.stderr}'
        partial.replace(libs/f'{digest}.metallib')
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        refused = [f for f in pool.map(compile_one, todo.items()) if f]
    failed = [text for _, text in refused]
    # the sources this compiler (compiler.txt) refused: update_runtime.py does not count them as libraries to complete,
    # so one shader the compiler cannot take does not send every later express update through the completion
    (libs/REFUSED_LIBS).write_text(json.dumps(sorted(digest for digest, _ in refused)))
    log = logs/'shader-libs.log'
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text('\n'.join(failed))
    if patched_variants:
        (libs/f'variants-{version}.json').write_text(json.dumps([p.stem for p in variants if (libs/f'{p.stem}.metallib').is_file()]))
    if failed:   # the game compiles these from source at launch, as before
        say(f'   {len(failed)} shaders did not compile ahead of time; they are compiled at launch ({log})')


def build_launcher(tree, version, logs, env):
    """Compatibility entry for runtime updates: the launcher now links into the game binary."""
    binary = tree / ('build/totk-native' if version == 'v0' else f'build/totk-native-{version}')
    if not binary.is_file():
        raise BuildError(f'{binary}: build the runtime before placing its embedded launcher')


def build_warm_tool(tree, logs, env):
    """build/warm-metal-cache: used only while packaging (step_warm_metal); not part of the app. The release's prebuilt
    one of this source when there is one (tools/prebuilt.py)."""
    if prebuilt.place(REPO, 'warm-metal-cache', tree / 'build/warm-metal-cache'):
        return
    prebuilt.compiler_needed('the warm-up tool')
    run(['xcrun', 'clang', '-fobjc-arc', '-O2', '-Wall', '-Wextra', 'tools/warm_metal_cache.m', '-framework', 'Metal',
         '-framework', 'Foundation', '-o', 'build/warm-metal-cache'], logs / 'warm-metal-cache-build.log', cwd=tree, env=env)


# games/totk/Makefile's SHADER_LIST ?= of each version (the list its pso_manifest.tsv / pso_title.tsv come from)
SHADER_LISTS = {'botw160': '../botw/assets/shader_list.tsv', 'botw190': '../botw/assets/shader_list.tsv',
                'dkb': '../dkb/assets/shader_list.tsv', 'pkp': '../pokopia/assets/shader_list.tsv',
                'tk2': '../totk2/assets/shader_list.tsv', 'bw2': '../botw2/assets/shader_list.tsv',
                'splr': '../splr/assets/shader_list.tsv'}


def make_game_data(tree, version, logs, env):
    """make game-data-<version> (games/totk/Makefile GAME_DATA, and Breath of the Wild's aoc-config.txt rule): its Python
    steps, so no make is needed (tests/test_prebuilt.py checks them against the Makefile for every version)."""
    py = tree / '.venv/bin/python'
    steps = [('prepare_runtime.py',), ('prepare_romfs_backend.py',), ('prepare_shared_fonts.py',)]
    if 'aoc-config.txt' in game_data_files(version) + game_data_optional(version):   # the add-on content volumes, none given or not
        steps.append(('prepare_romfs_backend.py', '--aoc'))
    for script, *extra in steps:
        log = logs / f'game-data-{script[:-3]}{"".join(extra).replace("--", "-")}.log'
        run([py, f'scripts/{script}', '--version', version, *extra], log, cwd=tree, env=env)


def make_runtime(tree, version, logs, env, *, data=True):
    """make runtime-<version> (data) or binary-<version>: the game binary and its pso lists (and the game data folder).
    The binary is the release's prebuilt one of this source when there is one (tools/prebuilt.py: a player needs no
    command line tools); the rest are Python steps, run here without make then."""
    name = prebuilt.runtime_name(version)
    if not prebuilt.place(REPO, name, tree / 'build' / name):
        prebuilt.compiler_needed(f'the {version} runtime')
        target = ('runtime' if data else 'binary') + ('' if version == 'v0' else f'-{version}')
        run(['make', f'-j{os.cpu_count() or 4}', target], logs / 'runtime.log', cwd=tree, env=env)
        return
    shader_list = (env or {}).get('SHADER_LIST') or SHADER_LISTS.get(version, 'assets/shader_list.tsv')
    run([tree / '.venv/bin/python', 'scripts/shader_list.py', 'export', shader_list, 'build/pso_manifest.tsv',
         'build/pso_title.tsv'], logs / 'pso-lists.log', cwd=tree, env=env)
    if data:
        make_game_data(tree, version, logs, env)


def step_binary(tree, game, keys, env, logs, *, version="v0", title='0100f2c0115b6000'):
    say('4/4 app: building the game binary (the launcher, app/launcher.m, is part of it)')
    make_runtime(tree, version, logs, env)
    build_warm_tool(tree, logs, env)
    if game is not None and not (tree / 'build/AppIcon.icns').exists():   # the game's own icon from its control data; optional (none from a dump folder yet)
        try:
            run([tree / '.venv/bin/python', 'scripts/extract_app_icon.py', game, '--keys', keys, '--title', title, '--output', 'build/AppIcon.icns'],
                logs / 'app_icon.log', cwd=tree)
        except BuildError as e:
            say(f'   no app icon, the app gets the default one ({str(e).splitlines()[0]})')


_libc = None


def clonefile(src, dst):
    """macOS clonefile(2): an APFS clone of a file or a whole folder (no extra space) in one call, without starting a
    program for it (an app holds about 50,000 shader files per version: one cp each took minutes, 2026-10-19). False
    when it cannot: another volume or file system, or dst exists."""
    global _libc
    if _libc is None:
        import ctypes
        _libc = ctypes.CDLL(None, use_errno=True)
        _libc.clonefile.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32]
    return _libc.clonefile(os.fsencode(src), os.fsencode(dst), 0) == 0


def clone(src, dst):
    """APFS clone when on the same volume (no extra space), else a copy; an existing dst is replaced."""
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists() or dst.is_symlink():
        dst.unlink()
    if not clonefile(src, dst):
        shutil.copy2(src, dst)


def copy_tree(src, dst):
    """The files and folders of src in dst: one clone of the whole folder when dst does not exist yet, else file by file. An
    empty folder too: without Metal's compiler the ShaderData bundle's shader-libs is empty, and on a disk that cannot
    clone (HFS+) it was left out, so the app's link to it led nowhere and codesign --verify --strict refused the app
    ("No such file or directory", every Breath of the Wild build of that Mac, 2026-12-15). A link stays a link, as in the
    clone: an express update on such a disk copied the 17 GB image again in place of the app's link to it, and left out
    the links to the startup shaders' folders (2026-12-23)."""
    if not dst.exists():
        dst.parent.mkdir(parents=True, exist_ok=True)
        if clonefile(src, dst):
            return
    dst.mkdir(parents=True, exist_ok=True)
    for p in sorted(src.rglob('*')):
        target = dst / p.relative_to(src)
        if p.is_symlink():
            target.parent.mkdir(parents=True, exist_ok=True)
            target.unlink(missing_ok=True)
            target.symlink_to(os.readlink(p))
        elif p.is_dir():
            target.mkdir(parents=True, exist_ok=True)
        else:
            clone(p, target)


class run_outside_bundle:
    """A program of an app being assembled, run without running anything inside that app: its first program run makes macOS
    check the whole bundle once (Gatekeeper / XProtect read all 17 GB, 237 s measured 2026-11-03; the check stays with
    the folder, which is why install_app keeps the installed one), and the app being assembled is a new folder
    (update_runtime.py's .partial clone, a build's work copy) whose check is thrown away with it. The program is cloned
    to `outside` (a folder of the work tree, in no bundle) and run through a link at `link` inside the app: it finds its
    neighbours by the path it was started by (nvn_mtl.m exe_rel: shader-libs, the shader map), while macOS assesses the
    file the link points to. The link and the clone go once the run is over; nothing of it stays in the app or its seal.
        with run_outside_bundle(src, link, outside) as program: run([program, ...], ...)"""
    def __init__(self, src, link, outside):
        self.src, self.link, self.real = Path(src), Path(link), Path(outside) / Path(link).name   # the same name: the process's
    def __enter__(self):                                                                          # (game_slot.c pid_is_game)
        self.real.parent.mkdir(parents=True, exist_ok=True)
        clone(self.src, self.real)
        self.link.unlink(missing_ok=True)
        self.link.symlink_to(self.real)
        return self.link
    def __exit__(self, *exc):
        self.link.unlink(missing_ok=True)
        self.real.unlink(missing_ok=True)
        return False


def remove_tree(path):
    """Remove a bundle. Finder can put .DS_Store back while it is being deleted, which makes the last rmdir fail."""
    for _ in range(5):
        try:
            shutil.rmtree(path)
            return
        except OSError as error:
            if error.errno != 66 or not path.exists():
                raise
            time.sleep(0.2)
    shutil.rmtree(path)


def data_bundle_info(bundle_id, version, display_version=None, pack=None):
    """The Info.plist of a game data bundle, as data_bundle writes it (an adopted bundle must have the same)."""
    return plistlib.dumps(dict(
        CFBundleIdentifier=f'{bundle_id}.data.{version}{f".aoc{pack}" if pack else ""}',
        CFBundleName=f'Add-on content {pack}' if pack else 'Game data', CFBundlePackageType='BNDL',
        CFBundleShortVersionString=display_version or VERSIONS[version]['display_version'], CFBundleVersion='1'))


def adoptable_bundle(image, app, version, info, pack=None):
    """The app's signed game data bundle when the work folder's image was taken from it (adopt_game_data recorded where
    from, its size and modification time) and the bundle is unchanged since and has this build's Info.plist, else None."""
    source = app_game_data(app, version, pack)
    if source is None:
        return None
    try:
        report = json.loads((image.parent / 'index.json').read_text())
        st = (source / 'Contents/Resources/romfs.bin').stat()
        if (report.get('adopted_from') == str(source / 'Contents/Resources/romfs.bin')
                and report.get('adopted_size') == st.st_size and report.get('adopted_mtime_ns') == st.st_mtime_ns
                and (source / 'Contents/_CodeSignature/CodeResources').is_file()
                and (source / 'Contents/Info.plist').read_bytes() == info):
            return source
    except (OSError, ValueError):
        pass
    return None


def seal_data_bundle(bundle, info, logs, name):
    """Sign the data bundle whose image is in its place, and check it once, here where the image is hashed anyway: an app
    carrying it checks only its own seal (which records this bundle's signature), not --deep (55 s on each packaging,
    2026-10-21)."""
    (bundle / 'Contents/Info.plist').write_bytes(info)
    run(['codesign', '--force', '--sign', '-', bundle], logs / f'sign-data-{name}.log')   # nested: not the app
    run(['codesign', '--verify', '--strict', bundle], logs / f'verify-data-{name}.log')


def data_bundle(tree, version, logs, *, bundle_id=BUNDLE_ID, display_version=None, app=None, pack=None):
    """The RomFS image (16 GB) as a bundle of its own, signed once and kept in the work folder (build/data-bundles). The
    app carries a clone of it in Contents/Helpers, and the app's seal records only its signature: sealing the image
    inside the app hashed all 16 GB on every packaging (88 s on an M4 Mac mini, 2026-10-20), now only when the image
    changed (the stamp names the image: size, mtime and the SHA-256 the extraction verified, extracted/<version>/romfs/
    index.json). Not its inode, which an APFS clone of the work folder changes: a clone signed all 16 GB again (8 min on
    the external disk, 2026-10-22). The game opens the image through a link at its usual place,
    extracted/<version>/romfs/romfs.bin, and checks its SHA-256 itself as before (runtime/romfs.c).
    pack: that pack of the add-on content instead (extracted/<version>/aoc/<pack>/romfs.bin, runtime/aoc_romfs.c), in a
    bundle of its own. Breath of the Wild NS2's lay loose in the app: 11 GB, 132-142 s of each express update (2026-12-23)."""
    image = tree / f'extracted/{version}' / (f'aoc/{pack}' if pack else 'romfs') / 'romfs.bin'
    bundle = tree / 'build/data-bundles' / data_bundle_name(version, pack)
    what = f'add-on content {pack}' if pack else 'game data'
    stamp = bundle.with_name(bundle.name + '.json')
    st = image.stat()
    try:
        sha = json.loads((image.parent / 'index.json').read_text()).get('romfs_sha256')
    except (OSError, ValueError):
        sha = None
    want = dict(format=2, size=st.st_size, mtime_ns=st.st_mtime_ns, sha256=sha) if sha else \
        dict(format=1, size=st.st_size, mtime_ns=st.st_mtime_ns, inode=st.st_ino)
    try:
        have = json.loads(stamp.read_text())
        if (bundle / 'Contents/_CodeSignature/CodeResources').is_file():
            if have == want:
                return bundle
            if (want['format'] == 2 and have.get('format') == 1 and have.get('size') == st.st_size
                    and have.get('mtime_ns') == st.st_mtime_ns):   # an older stamp (or a clone's: other inode, same file)
                stamp.write_text(json.dumps(want))
                return bundle
    except (OSError, ValueError):
        pass
    info = data_bundle_info(bundle_id, version, display_version, pack)
    tmp = bundle.with_name(bundle.name + '.partial')
    if tmp.exists():
        shutil.rmtree(tmp)
    source = adoptable_bundle(image, app, version, info, pack)
    if source:   # the image came from this bundle and is the verified one: its signature is this image's
        say(f'4/4 app: the game data bundle is the one {Path(app).name} carries, signed for this same image: not signed again')
        copy_tree(source, tmp)
    else:
        why = (f'there is no signed {what} bundle in this work folder' if not bundle.exists() else
               'the image changed since the bundle was signed (it was extracted again)')
        size = '' if pack else 'a minute or two; '
        say(f'4/4 app: signing the {what} once ({size}later builds reuse it): {why}')
        clone(image, tmp / 'Contents/Resources/romfs.bin')
        seal_data_bundle(tmp, info, logs, f'{version}-aoc{pack}' if pack else version)
    stamp.unlink(missing_ok=True)
    if bundle.exists():
        shutil.rmtree(bundle)
    tmp.rename(bundle)
    write_stamp = stamp.with_name(stamp.name + '.tmp')
    write_stamp.write_text(json.dumps(want))
    write_stamp.replace(stamp)
    return bundle


GAME_DATA = ('runtime-tables.bin', 'romfs-config.txt', 'shared-fonts.txt', 'rewriter.txt')   # games/totk/runtime/game_data.h


def game_data_files(version):
    return GAME_DATA + (('aoc-config.txt',) if version.startswith('botw') or version == 'bw2' else ()) + \
        (('process.txt',) if ns2_game(version) else ()) + \
        (('nro.txt',) if VERSIONS[version].get('nro') else ())   # the NRO rewrites runtime/ro_host.c checks (prepare_runtime.py)


def game_data_optional(version):
    """Game data files an app may lack: Bananza's add-on configuration, which an app packed before 2026-11-23 does not have
    (runtime/aoc_romfs.c then lists no add-on), so its express update still needs no full rebuild."""
    return ('aoc-config.txt',) if version == 'dkb' else ()


def place_game_data(tree, res, version):
    """build/game-data/<version>: what the runtime reads from the player's files at start instead of having it compiled in
    (module tables, RomFS / add-on content / font sizes and hashes; games/totk/runtime/game_data.h), at the same place in
    the app."""
    data, dst = tree / f'build/game-data/{version}', res / f'build/game-data/{version}'
    missing = [name for name in game_data_files(version) if not (data / name).is_file()]
    if missing:
        raise BuildError(f'{data}: {", ".join(missing)} missing (games/totk/Makefile game-data-{version})')
    for name in game_data_files(version) + tuple(n for n in game_data_optional(version) if (data / n).is_file()):
        clone(data / name, dst / name)


def resolve_lists(tree, res, game, logs, shared=None):
    """The warm-up lists of the app (build/pso_manifest.tsv, pso_title.tsv): the shared shader list's rows of this game
    version, each variant named as the app's seed serves its bind state (shader_list.py resolve). shared: another list
    than the work folder's copy (update_runtime.py: the newest from GitHub)."""
    ns2 = ns2_game(game)
    shared = shared or (tree.parent / 'botw/assets/shader_list.tsv' if game == 'botw' else
                        tree.parent / ns2['folder'].name / 'assets/shader_list.tsv' if ns2 else tree / 'assets/shader_list.tsv')
    run([tree/'.venv/bin/python', 'scripts/shader_list.py', 'resolve', res/'build/shader-seed', shared,
         res/'build/pso_manifest.tsv', res/'build/pso_title.tsv'], logs/'shader-list-resolve.log', cwd=tree)


def romfs_runtime_index(tree, version, logs):
    """extracted/<version>/romfs/runtime-index.bin, the runtime's index of the image, made from its index.json by
    scripts/prepare_romfs_backend.py as make game-data makes it: again when it is missing or older than index.json. True
    when the folder then holds romfs.bin, index.json and that index. #2303: an image an express update took from the app
    (adopt_game_data, which writes romfs.bin and index.json) had no index, and prepare_prompt_hud.py stopped on it."""
    folder = tree / f'extracted/{version}/romfs'
    image, listing, index = folder / 'romfs.bin', folder / 'index.json', folder / 'runtime-index.bin'
    if not image.is_file() or not listing.is_file():
        return False
    if not index.is_file() or index.stat().st_mtime_ns < listing.stat().st_mtime_ns:
        say(f'   the work folder\'s {version} game data has no runtime index of its own yet: made from its index.json')
        run([tree / '.venv/bin/python', 'scripts/prepare_romfs_backend.py', '--version', version],
            logs / f'romfs-index-{version}.log', cwd=tree)
    return index.is_file()


def prepare_prompt_assets(tree, app, version, logs, *, prompt_app=None):
    """Bind the live HUD masks to this player's verified game image, without packaging pixels."""
    res = app / 'Contents/Resources/totk'
    if version in ('v143', 'tk2'):   # the NS2 Edition's eight HUD masks are 1.4.3's (runtime/tk2_patches.h)
        # A fresh app has not received its GameData bundle yet. Runtime updates
        # can instead read the installed app when no extraction cache is kept.
        # The work folder's image is read only with its runtime index (#2303).
        romfs = tree / f'extracted/{version}/romfs'
        source = ['--romfs', romfs] if romfs_runtime_index(tree, version, logs) else ['--app', prompt_app or app]
        run([tree / '.venv/bin/python', tree / 'scripts/prepare_prompt_hud.py', *source,   # Python 3.14: compression.zstd (#2099)
             '--version', version, '--output', res / 'build/prompt-hud.tsv'], logs / 'prompt-hud.log')


def place_runtime(tree, app, version, logs, *, game='totk', lists=True, prompt_app=None, shared=None):
    """The parts of the app made from this repository alone, which update_runtime.py replaces in an installed app: the
    game binary, the launcher, the shader tools and the warm-up lists exported from the shared shader list. Everything
    else in the app comes from the player's game files (place_game_data, the rewritten modules, the RomFS, the seed).
    lists=False keeps the app's warm-up lists (update_runtime.py, when the app's seed predates its shader-keys.json);
    else resolve_lists makes them anew, from shared when given (update_runtime.py: the newest list)."""
    res = app / 'Contents/Resources/totk'   # the launcher's game folder, for both games (app/launcher.m)
    # The FXAA reference requires its notice in binary distributions; runtime updates use this same packaging path.
    for name in ('fxaa', 'smaa'):
        notice = tree / f'third_party/{name}/LICENSE.txt'
        if notice.is_file():
            clone(notice, res / f'licenses/{name}.txt')
    clone(tree / ('build/totk-native' if version == 'v0' else f'build/totk-native-{version}'), res / 'build/totk-native')
    clone(tree / 'build/spirv-cross/spirv-cross', res / 'build/spirv-cross/spirv-cross')
    clone(game_translator(tree, version), res / 'build/shader-service/totk_xlate')   # where totk_shader_rt.m looks for it
    prepare_prompt_assets(tree, app, version, logs, prompt_app=prompt_app)
    if lists:
        resolve_lists(tree, res, game, logs, shared=shared)
    clone(res / 'build/totk-native', app / f'Contents/MacOS/{APPS[game][2]}')


def place_data_bundle(bundle, app, res, version, pack=None):
    """The signed game data in the app (Contents/Helpers), and the link the game opens it by. pack: an add-on pack's."""
    copy_tree(bundle, app / 'Contents/Helpers' / bundle.name)
    link_data_bundle(app, res, version, pack)


def link_data_bundle(app, res, version, pack=None):
    """The image's usual place in the app's game folder, a link into the bundle in Contents/Helpers that holds it."""
    link = res / f'extracted/{version}' / (f'aoc/{pack}' if pack else 'romfs') / 'romfs.bin'
    link.parent.mkdir(parents=True, exist_ok=True)
    link.symlink_to(os.path.relpath(app_game_data(app, version, pack) / 'Contents/Resources/romfs.bin', link.parent))


def drop_pack_bundles(tree, version, packs):
    """The work folder's signed bundles of this version's add-on packs that are not among packs, which the app carries: the
    import took their files away, and the bundle would hold as much on (9.9 GB for Breath of the Wild NS2's upgrade pack)."""
    kept = {data_bundle_name(version, pack) for pack in packs}
    for bundle in (tree / 'build/data-bundles').glob(data_bundle_name(version, '*')):
        if bundle.name not in kept:
            shutil.rmtree(bundle)
            bundle.with_name(bundle.name + '.json').unlink(missing_ok=True)


def bundle_loose_packs(app, version, logs, *, bundle_id=BUNDLE_ID):
    """The add-on content of an app packed before 2026-12-23, loose in its Resources, into signed bundles as step_app makes
    them. For update_runtime.py, on its own copy of the app and before that is signed: the images are moved, not copied.
    Once for an app: its later updates move the bundles over (keep_game_data) and read none of it. Returns the packs."""
    res = app / 'Contents/Resources/totk'
    loose = {p.parent.name: p for p in (res / f'extracted/{version}/aoc').glob('*/romfs.bin') if not p.is_symlink()}
    if not loose:
        return []
    size, t = sum(p.stat().st_size for p in loose.values()), time.time()
    say(f'   signing the add-on content once, in bundles of its own ({size / 1e9:.1f} GB; later updates do not read it)')
    for pack, image in sorted(loose.items()):
        bundle = app_game_data(app, version, pack)
        if bundle.exists():
            remove_tree(bundle)
        (bundle / 'Contents/Resources').mkdir(parents=True)
        image.rename(bundle / 'Contents/Resources/romfs.bin')
        seal_data_bundle(bundle, data_bundle_info(bundle_id, version, pack=pack), logs, f'{version}-aoc{pack}')
        link_data_bundle(app, res, version, pack)
    say(f'   signed the add-on content ({time.time() - t:.0f} s)')
    return sorted(loose)


def library_game_data(game, version, base=None):
    """--mac-game-data library: where the launcher looks for the RomFS image of an app that carries none (app/launcher.m):
    <base>/<version>, base being the folder --mac-game-data-folder names (the app's Info.plist MNGGameDataFolder), else the
    game's data folder's GameData. One base can hold both games: their versions are named apart."""
    base = base or Path.home() / 'Library/Application Support/MacNativeGames' / APPS[game][2] / 'GameData'
    return base / version


def place_library_image(tree, game, version, base=None, *, expected_romfs=None):
    """--mac-game-data library: the RomFS image in library_game_data instead of the app, put there once per image (an APFS
    clone when the work folder is on the same volume, else a 16 GB copy). romfs.sha256 is written last, so the launcher
    never takes a half-copied image; the image is not hashed here (the extraction checked it against the pin, and the
    runtime checks it once more at its first start). Returns whether it was put there now."""
    image, sha = tree / f'extracted/{version}/romfs/romfs.bin', (expected_romfs or VERSIONS[version]['romfs'])['sha256']
    folder = library_game_data(game, version, base)
    target, mark = folder / 'romfs.bin', folder / 'romfs.sha256'
    try:
        if mark.read_text().strip() == sha and target.stat().st_size == image.stat().st_size:
            return False
    except OSError:
        pass
    mark.unlink(missing_ok=True)
    partial = folder / 'romfs.bin.partial'
    clone(image, partial)
    partial.replace(target)
    written = mark.with_name(mark.name + '.tmp')
    written.write_text(sha + '\n')
    written.replace(mark)
    return True


def app_seal_valid(app):
    """The app's own seal, which records each helper bundle's signature (not --deep: that hashes the 16 GB image)."""
    return seal_problem(app) is None


class _AppMoves:
    """Keep rename inverses until publication finishes; do not discard the fresh data before then."""
    def __init__(self):
        self.done = []
        self.discard = []
        self.recovery_failed = False

    def move(self, source, target):
        source.rename(target)
        self.done.append((source, target))

    def restore(self, checkpoint=0, cause=None):   # cause: the error that ends the update, said with one of this
        while len(self.done) > checkpoint:
            source, target = self.done[-1]
            try:
                if source.exists() or source.is_symlink():
                    raise OSError(f'recovery destination already exists: {source}')
                target.rename(source)
            except OSError as error:
                self.recovery_failed = True
                raise BuildError(f'App update rollback could not restore {target} to {source}: {error}. '
                                 'Files have been retained; recover them before rebuilding.'
                                 + (f' The update had stopped at: {cause}' if cause else '')) from error
            self.done.pop()

    def __enter__(self):
        return self

    def __exit__(self, kind, error, traceback):
        if kind is not None and not self.recovery_failed:
            self.restore(cause=error)
        elif kind is None:
            for path in self.discard:
                try:
                    remove_tree(path)
                except OSError as cleanup_error:
                    say(f'Could not remove temporary game data {path}: {cleanup_error}')
        return False


def keep_game_data(new, old, *, verify=app_seal_valid, _moves=None):
    """When the app being replaced carries the same signed game data as the new one (the same signature, which names the
    image's SHA-256, the same Info.plist and image size), move its data bundle into the new app in place of the fresh
    clone. The image keeps its inode and times, so the runtime's RomFS verification record (runtime/romfs.c, keyed by
    them) still matches and the first start after a packaging does not hash 16 GB again (19.5 s, 2026-10-21). An image
    changed since keeps nothing either: its modification time moved, so the runtime hashes it and refuses it. Called when
    the old app no longer runs, just before it is replaced; if the new app's seal does not verify, the clone goes back."""
    if _moves is None:
        with _AppMoves() as moves:
            return keep_game_data(new, old, verify=verify, _moves=moves)
    image = 'Contents/Resources/romfs.bin'
    swapped, start, why = [], len(_moves.done), {}   # why: a bundle that stayed, and the reason (report 663 had none)
    helpers = new / 'Contents/Helpers'
    for bundle in sorted([*helpers.glob('GameData-*.bundle'), *helpers.glob('ShaderData-*.bundle'), *helpers.glob('Pipelines-*.bundle')]):
        # ShaderData (shader_bundle) the same way: 117,000 files moved instead of cloned, sealed and deleted (2026-11-03);
        # in update_runtime.py's new app it is only its signature (Info.plist, _CodeSignature), what the app's seal records.
        # Pipelines: Ocarina of Time's pipeline archive (games/oot/build.py pipeline_bundle, 6.8 GB), the same way (2026-11-16)
        before = old / 'Contents/Helpers' / bundle.name
        if not before.is_dir():
            why[bundle.name] = 'the installed app has no such bundle'
            continue
        differs = [rel for rel in ('Contents/_CodeSignature/CodeResources', 'Contents/Info.plist')
                   if not (before / rel).is_file() or (before / rel).read_bytes() != (bundle / rel).read_bytes()]
        if differs:
            why[bundle.name] = f'the installed app\'s copy is not the one this build signed ({", ".join(differs)} differs)'
            continue
        if bundle.name.startswith('GameData-'):
            if not (before / image).is_file() or (before / image).stat().st_size != (bundle / image).stat().st_size:
                continue
        fresh = new.with_name(f'{new.name}.{bundle.name}.fresh')   # outside the app: anything extra in it fails the seal
        if fresh.exists():
            remove_tree(fresh)
        checkpoint = len(_moves.done)
        _moves.move(bundle, fresh)
        try:
            _moves.move(before, bundle)
        except OSError as e:
            _moves.restore(checkpoint)
            why[bundle.name] = f'moving it failed: {e}'
            continue
        swapped.append((bundle, fresh))
    if swapped and not verify(new):   # one check of the seal for every bundle moved (16 s each)
        said = seal_problem(new) or 'it verified when asked again'   # codesign's words, before the bundles go back
        _moves.restore(start)
        why.update((bundle.name, f'the new app\'s seal did not verify with it: {said}') for bundle, _ in swapped)
        swapped = []
    _moves.discard.extend(fresh for _, fresh in swapped)
    for bundle in [*helpers.glob('ShaderData-*.bundle'), *helpers.glob('Pipelines-*.bundle')]:   # a signature-only bundle must have been replaced
        if not (bundle / 'Contents/Resources').is_dir():
            raise BuildError(f'{bundle.name}: the installed app\'s {"pipeline archive" if bundle.name.startswith("Pipelines-") else "shader data"} could not be moved into the new app ({why.get(bundle.name, "no reason recorded")}); the installed app is unchanged')
    return any(bundle.name.startswith('GameData-') for bundle, _ in swapped)


def sign_app(app, logs):
    # Seal the bundle, including Info.plist and game resources. Copied helper
    # executables keep their existing signatures and byte identity. Checked once by install_app.
    # The designated requirement is the bundle ID alone, not the ad-hoc default (this build's code hash): macOS keeps what
    # the player allowed the app (Privacy & Security: a removable volume or Documents, where the checkout may be) by
    # that requirement, so a grant survives the next build or update instead of
    # being asked again (user 2026-10-31).
    bundle_id = plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes()).get('CFBundleIdentifier')
    requirement = [f'-r=designated => identifier "{bundle_id}"'] if bundle_id else []
    run(['codesign', '--force', '--sign', '-', *requirement, app], logs / 'sign-app.log')


def remove_in_background(path):
    """Delete a replaced app after the new one is in place, without waiting: its 90,000 shader files took 25 s."""
    subprocess.Popen(['rm', '-rf', str(path)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                     stderr=subprocess.DEVNULL, start_new_session=True)


def new_app_staging(out):
    """The free path .<app>.ready the new app is put together in (install_app then moves it in). One left by a build that was
    stopped, or whose installing failed, is moved aside to a .replaced- name: it may hold bundles of the installed app, so
    nothing is deleted until install_app has the new app in place, and then it goes with the other leftovers. 2026-12-15:
    it was refused ("left untouched"), so after one failed update every later build of that app ended here."""
    staging = out.with_name(f'.{out.name}.ready')
    if staging.exists() or staging.is_symlink():
        aside = out.with_name(f'{out.name}.replaced-ready-{os.getpid()}-{time.time_ns()}')
        try:
            staging.rename(aside)
        except OSError as error:
            raise BuildError(f'an unfinished app of an earlier build is in the way and macOS did not let it be moved '
                             f'({error.strerror}): delete {staging} in Finder (Command-Shift-. shows it) and run this again')
    return staging


def install_app(new, out, *, verify=None, remove=None):
    """Put the signed app `new` at `out`. Its seal is checked once, before the installed app is touched: by keep_game_data
    when the installed game data is kept, else here (a seal that does not verify stops the build and leaves the installed
    app as it is). The installed .app folder stays and takes the new contents; the replaced contents go to a folder whose
    name is not an app's, deleted in the background with any left by an earlier packaging. Returns whether the installed
    game data was kept."""
    verify, remove = verify or app_seal_valid, remove or remove_in_background
    finder_marks.clear(new)   # signed a while ago (wait_until_closed): Finder may have marked it since
    with _AppMoves() as moves:
        kept = out.exists() and keep_game_data(new, out, verify=verify, _moves=moves)
        if not kept and not verify(new):
            said = seal_problem(new) or 'it verified when asked again'
            raise BuildError(f'{new}: the new app\'s signature does not verify (codesign --verify --strict: {said}); '
                             f'the installed app is unchanged{finder_marks.advice(said)}')
        leftovers = sorted(out.parent.glob(f'{glob.escape(out.name)}.replaced-*'))
        if out.exists():
            # The .app folder itself stays: macOS keeps its first-run check of an app (Gatekeeper / XProtect read the whole
            # bundle, 185-200 s for the 17 GB one) with the folder. A new folder with the same contents was scanned again,
            # new Contents in the same folder were not (2026-10-22). Everything in it moves out, the new Contents move in.
            old = out.with_name(f'{out.name}.replaced-{os.getpid()}')
            if old.exists():
                remove_tree(old)
            old.mkdir()
            for entry in list(out.iterdir()):
                moves.move(entry, old / entry.name)
            for entry in list(new.iterdir()):
                moves.move(entry, out / entry.name)
            new.rmdir()
            leftovers.append(old)
        else:
            old = None
            moves.move(new, out)
    if old:
        app_strays.move_out(out, replaced=old)   # the rest of it is deleted here, and those are not the app's
    for path in leftovers:
        remove(path)
    return kept


def restore_replaced(app, replaced):
    """Put the replaced app back after the updated one failed its check: the replaced Contents return to the same folder,
    with the game data bundle the update kept (keep_game_data moved it into the new Contents). Returns the failed app's
    folder, outside the app."""
    failed = app.with_name(f'{app.name}.failed-{os.getpid()}')
    if failed.exists():
        remove_tree(failed)
    failed.mkdir()
    for entry in list(app.iterdir()):
        entry.rename(failed / entry.name)
    for entry in list(replaced.iterdir()):
        entry.rename(app / entry.name)
    replaced.rmdir()
    helpers = app / 'Contents/Helpers'
    seal = app / 'Contents/_CodeSignature/CodeResources'
    sealed = seal.read_bytes() if seal.is_file() else b''
    for bundle in sorted([*(failed / 'Contents/Helpers').glob('GameData-*.bundle'), *(failed / 'Contents/Helpers').glob('ShaderData-*.bundle'),
                          *(failed / 'Contents/Helpers').glob('Pipelines-*.bundle')]):
        # the bundles the restored app's seal names (an app made before the shader data bundle names none of those)
        if not (helpers / bundle.name).exists() and f'Helpers/{bundle.name}'.encode() in sealed:
            helpers.mkdir(parents=True, exist_ok=True)
            bundle.rename(helpers / bundle.name)
    return failed


def settle_replaced(app, logs, replaced, *, ready):
    """The folders install_app left (remove=replaced.append): deleted when the new app is ready, and when it is not, the app
    that was there before goes back first. Returns whether one went back."""
    mine = app.with_name(f'{app.name}.replaced-{os.getpid()}')
    back = not ready and mine in replaced and mine.is_dir()
    if back:
        remove_in_background(restore_replaced(app, mine))
        register_app(app, logs)
    for path in replaced:
        if not back or path != mine:
            remove_in_background(path)
    return back


def check_installed(app, logs, replaced, label='   '):
    """The end of every packaging and update that puts an app in place with install_app, which got remove=replaced.append:
    macOS is told about the app, and its launcher is asked once (tools/first_start.py). What the app replaced is deleted only when
    it is ready; when it is not, the app that was there before goes back. label: how the line that explains the wait begins."""
    t = time.time()
    register_app(app, logs)
    say(f'   registered with macOS ({time.time() - t:.0f} s)')
    say(f'{label}macOS checks the app once (seconds when this app folder was checked before, a few minutes for a new one)')
    t = time.time()
    try:
        problem = first_start.ask_launcher(app)
    except BaseException:   # the player stopped it: the app is what it was before
        settle_replaced(app, logs, replaced, ready=False)
        raise
    say(f'   checked in {time.time() - t:.0f} s')
    back = settle_replaced(app, logs, replaced, ready=not problem)
    if problem:
        raise BuildError(f'the new app does not start ({problem}); the previous app was put back' if back else
                         f'the app does not start: {problem}')


def check_seed(tree, version, *, game='totk'):
    """The prepared startup shader seed (version, translation chain, size, every file's SHA-256); its manifest."""
    seed = tree/f'build/shader-seed/{version}'
    if not (seed/'seed-manifest.json').is_file():
        raise BuildError('startup shader seed was not prepared; refusing an app without first-launch warm-up data')
    try:
        report = json.loads((seed/'seed-manifest.json').read_text())
        known = seed_digests(seed)
        if (report['version'] != version or report['chain'] != shader_chain() or
                report['shaders'] < (8000 if game == 'totk' else 2000) or not report['files'] or any(
                    Path(name).name != name or seed_sha256(seed, name, known) != digest for name, digest in report['files'].items())):
            raise ValueError('version, translation chain or file hash differs')
    except (ValueError, KeyError, OSError, TypeError) as error:
        raise BuildError(f'invalid prepared startup shader seed: {error}') from None
    return report


def app_seed_manifest(app):
    """The seed manifest an app carries in its shader data bundle, or None: which translator and chain its shaders are of."""
    return next(iter(sorted(Path(app).glob('Contents/Helpers/ShaderData-*.bundle/Contents/Resources/shader-seed/seed-manifest.json'))), None)


def shader_libs_of(tree, version, report):
    """The compiled libraries the app carries: the startup shaders' (step_shader_libs, named in the seed's manifest) and
    the recorded variants' (variants-<version>.json)."""
    libs = []
    for src in sorted((tree/f'build/shader-seed/{version}').glob('*.metal')):   # each named in the manifest, its hash checked
        lib = tree/f'build/shader-libs/{report["files"][src.name]}.metallib'
        if lib.is_file():
            libs.append(lib)
    listed = tree/f'build/shader-libs/variants-{version}.json'
    for digest in json.loads(listed.read_text()) if listed.is_file() else []:
        lib = tree/f'build/shader-libs/{digest}.metallib'
        if len(digest) == 64 and all(c in '0123456789abcdef' for c in digest) and lib.is_file() and lib not in libs:
            libs.append(lib)
    return libs


SHADER_DATA = ('shader-seed', 'shader-libs')   # build/<name> in the app: links into its ShaderData-<version>.bundle


def shader_bundle(tree, version, logs, *, game='totk', bundle_id=BUNDLE_ID):
    """The startup shader seed (about 85,000 files) and the compiled libraries (about 29,000) as a bundle of their own,
    signed once and kept in the work folder (build/shader-bundles), like the game data (data_bundle): the app carries it
    in Contents/Helpers and its seal records only the bundle's signature. Inside the app the 117,000 files were cloned,
    sealed (54 s), and deleted again on every packaging (2026-11-03); update_runtime.py now moves the installed app's
    bundle into the new app instead (keep_game_data). The game reads them through links at their usual places
    (build/shader-seed, build/shader-libs; place_shader_bundle), and still reads the seed in place: the bundle is inside a
    sealed app (totk_shader_seed.h totk_seed_sealed). The Mac's pipeline files, which every new game binary makes again,
    are not in it (build/pipelines, mac_pipelines). Made again when a file of the seed or the list of libraries changed."""
    report = check_seed(tree, version, game=game)
    seed, libs = tree/f'build/shader-seed/{version}', shader_libs_of(tree, version, report)
    bundle = tree/f'build/shader-bundles/ShaderData-{version}.bundle'
    stamp = bundle.with_name(bundle.name + '.json')
    files = sorted(p for p in seed.iterdir() if p.is_file())
    want = dict(format=1, seed=hashlib.sha256(''.join(f'{p.name} {p.stat().st_size} {p.stat().st_mtime_ns}\n' for p in files).encode()).hexdigest(),
                libs=hashlib.sha256(''.join(f'{p.name} {sha256(p)}\n' for p in libs).encode()).hexdigest())
    try:
        have = json.loads(stamp.read_text()) if (bundle / 'Contents/_CodeSignature/CodeResources').is_file() else None
    except (OSError, ValueError):
        have = None
    if have == want:
        return bundle
    say('4/4 app: the shader data bundle is made again: ' + (
        'there is none in this work folder' if have is None else
        'files of the startup shader seed changed' if have.get('seed') != want['seed'] else
        'the list of shader libraries changed' if have.get('libs') != want['libs'] else 'its record is of another format'))
    stamp.unlink(missing_ok=True)
    seal_shader_bundle(bundle, seed, libs, version, logs, bundle_id)
    stamp.write_text(json.dumps(want))
    return bundle


def seal_shader_bundle(bundle, seed, libs, version, logs, bundle_id):
    """A ShaderData bundle at `bundle` from the seed folder and the library files, signed and checked. The Mac's pipeline
    files an older app kept in its seed (pipelines-*) stay out: build/pipelines holds them now."""
    say('4/4 app: signing the startup shaders once (about a minute; later builds and updates reuse them)')
    tmp = bundle.with_name(bundle.name + '.partial')
    if tmp.exists():
        shutil.rmtree(tmp)
    res = tmp / 'Contents/Resources'
    copy_tree(seed, res / 'shader-seed')
    for old in (res / 'shader-seed').glob('pipelines-*'):
        old.unlink()
    (res / 'shader-libs').mkdir(parents=True, exist_ok=True)
    for lib in libs:
        clone(lib, res / 'shader-libs' / lib.name)
    import plistlib
    (tmp / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier=f'{bundle_id}.shaders.{version}', CFBundleName='Startup shaders', CFBundlePackageType='BNDL',
        CFBundleShortVersionString=VERSIONS[version]['display_version'], CFBundleVersion='1')))
    run(['codesign', '--force', '--sign', '-', tmp], logs / f'sign-shaders-{version}.log')   # nested: not the app
    run(['codesign', '--verify', '--strict', tmp], logs / f'verify-shaders-{version}.log')
    if bundle.exists():
        shutil.rmtree(bundle)
    tmp.rename(bundle)
    return bundle


def app_shader_bundle(app, version):
    """The app's ShaderData bundle (shader_bundle), or None for an app made before it (seed and libraries in build/)."""
    bundle = Path(app) / f'Contents/Helpers/ShaderData-{version}.bundle'
    return bundle if (bundle / 'Contents/Resources/shader-seed').is_dir() and not bundle.is_symlink() else None


def clone_app_except(src, dst, skip):
    """src cloned to dst as copy_tree does, but for `skip` (a folder inside src, or several), which becomes a link to
    src's: what update_runtime.py assembles beside the installed app, with the installed shader data and pipeline archive
    read through the link (the probe, the pipeline tool) instead of 117,000 files cloned (31 s) and deleted again."""
    skips = (skip,) if isinstance(skip, (str, os.PathLike)) else tuple(skip)
    dst.mkdir(parents=True)
    for child in src.iterdir():
        target = dst / child.name
        if child in skips:
            target.symlink_to(child.resolve())
        elif child.is_symlink():
            target.symlink_to(os.readlink(child))
        elif child.is_dir() and any(s.is_relative_to(child) for s in skips):
            clone_app_except(child, target, skips)
        elif child.is_dir():
            copy_tree(child, target)
        else:
            clone(child, target)


def app_pipeline_bundle(app, version):
    """The app's Pipelines bundle (pipeline_bundle), or None for an app made before it (build/pipelines in its Resources)."""
    bundle = Path(app) / f'Contents/Helpers/Pipelines-{version}.bundle'
    return bundle if (bundle / 'Contents/Resources/pipelines').is_dir() and not bundle.is_symlink() else None


HELPER_SIGNATURE = ('Contents/_CodeSignature/CodeResources', 'Contents/Info.plist')


def pipeline_files_stamp(folder):
    """What an app's pipeline archive is (pipeline_bundle): each pipelines-* file's name and size, an archive file also by
    its modification time (mac_pipeline_files clones it, keeping the time of the file the tool wrote, so an archive the
    tool did not write again keeps its stamp), the small index files by their bytes (written on every packaging)."""
    h = hashlib.sha256()
    for p in sorted(p for p in Path(folder).iterdir() if p.is_file() and p.name.startswith('pipelines-')):
        st = p.stat()
        h.update(f'{p.name} {st.st_size} {st.st_mtime_ns if p.suffix in (".metalarchive", ".mtl4a") else sha256(p)}\n'.encode())
    return h.hexdigest()


def pipeline_bundle(files, bundle, bundle_id, logs):
    """The Mac's pipeline archive (mac_pipelines; the files mac_pipeline_files wrote into `files`) as a signed bundle of its
    own at `bundle` in the work folder, like the shader data (shader_bundle), signed again only when an archive file
    changed. In the app's Resources it was sealed on every update: Ocarina of Time's 6.8 GB took 59 of its 69 s of
    signing and 10.5 s of every seal check, Tears of the Kingdom's 2.3 GB 25 s (2026-11-16,
    scratch/runs/2026-11/express-speed). The app reads it through build/pipelines (link_pipelines)."""
    stamp = bundle.with_name(bundle.name + '.json')
    want = {'format': 1, 'files': pipeline_files_stamp(files)}
    try:
        have = json.loads(stamp.read_text()) if (bundle / 'Contents/_CodeSignature/CodeResources').is_file() else None
    except (OSError, ValueError):
        have = None
    if have == want:
        return bundle
    say('   the pipeline archive bundle is signed again (' + ('none in this work folder' if have is None else 'an archive file changed') + ')')
    tmp = bundle.with_name(bundle.name + f'.partial-{os.getpid()}')
    if tmp.exists():
        remove_tree(tmp)
    dest = tmp / 'Contents/Resources/pipelines'
    dest.mkdir(parents=True)
    for p in sorted(Path(files).iterdir()):
        if p.is_file() and p.name.startswith('pipelines-'):
            clone(p, dest / p.name)
    import plistlib
    (tmp / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier=bundle_id, CFBundleName='Pipelines', CFBundlePackageType='BNDL',
        CFBundleShortVersionString='1', CFBundleVersion='1')))
    run(['codesign', '--force', '--sign', '-', tmp], logs / 'sign-pipelines.log')   # nested: not the app
    run(['codesign', '--verify', '--strict', tmp], logs / 'verify-pipelines.log')
    stamp.unlink(missing_ok=True)
    if bundle.exists():
        remove_tree(bundle)
    tmp.rename(bundle)
    stamp.write_text(json.dumps(want) + '\n')
    return bundle


def place_helper(bundle, app, installed):
    """A signed helper bundle (shader data, pipelines) in the new app's Contents/Helpers. When the installed app
    (`installed`, or None) carries the same one (the same signature and Info.plist), only its signature goes in and
    install_app moves the installed bundle in (keep_game_data), as update_runtime.py does for the shader data
    (shader_signature_only); else the whole bundle is cloned. Whatever was at its place (a link clone_app_except left, an
    older copy) is replaced. Returns whether only the signature went in."""
    target = Path(app) / 'Contents/Helpers' / bundle.name
    before = Path(installed) / 'Contents/Helpers' / bundle.name if installed else None
    same = before is not None and not before.is_symlink() and all(
        (before / rel).is_file() and (before / rel).read_bytes() == (bundle / rel).read_bytes() for rel in HELPER_SIGNATURE)
    if target.is_symlink():
        target.unlink()
    elif target.exists():
        remove_tree(target)
    if same:
        shader_signature_only(app, bundle)
    else:
        copy_tree(bundle, target)
    return same


def link_pipelines(app, res, name):
    """build/pipelines: a link to the app's Pipelines bundle (relative: the app moves), where the game reads its archive
    (totk_pipeline_archive.h par_load_prebuilt, exe_rel("pipelines")). An older app's own folder goes out of the app and
    is deleted later, as link_shader_data does."""
    link = res / 'build/pipelines'
    link.parent.mkdir(parents=True, exist_ok=True)
    if link.is_symlink() or link.is_file():
        link.unlink()
    elif link.is_dir():
        aside = app.with_name(f'{app.name}.pipelines.old')
        if aside.exists():
            remove_tree(aside)
        link.rename(aside)
        remove_in_background(aside)
    link.symlink_to(os.path.relpath(app / 'Contents/Helpers' / name / 'Contents/Resources/pipelines', link.parent))


def shader_signature_only(app, installed):
    """In place of the link clone_app_except left, the installed ShaderData bundle's signature alone (Info.plist and
    _CodeSignature): the app's seal records only that (2026-11-03: a seal made so verifies once the whole bundle is moved
    in), and install_app moves the installed bundle in (keep_game_data), which refuses an app it could not complete."""
    bundle = Path(app) / 'Contents/Helpers' / installed.name
    if bundle.is_symlink():
        bundle.unlink()
    (bundle / 'Contents').mkdir(parents=True)
    clone(installed / 'Contents/Info.plist', bundle / 'Contents/Info.plist')
    copy_tree(installed / 'Contents/_CodeSignature', bundle / 'Contents/_CodeSignature')


def link_shader_data(app, res, name):
    """build/shader-seed and build/shader-libs: links to the app's ShaderData bundle (relative: the app moves)."""
    target = app / 'Contents/Helpers' / name / 'Contents/Resources'
    for rel in SHADER_DATA:
        link = res / 'build' / rel
        link.parent.mkdir(parents=True, exist_ok=True)
        if link.is_symlink() or link.is_file():
            link.unlink()
        elif link.is_dir():   # an older app's own folder (update_runtime.py migrate_shader_data): out of the app, deleted later
            aside = app.with_name(f'{app.name}.{rel}.old')
            if aside.exists():
                remove_tree(aside)
            link.rename(aside)
            remove_in_background(aside)
        link.symlink_to(os.path.relpath(target / rel, link.parent))


def place_shader_bundle(bundle, app, res):
    """The signed shader data in the app (Contents/Helpers), and the links the game reads it by."""
    copy_tree(bundle, app / 'Contents/Helpers' / bundle.name)
    link_shader_data(app, res, bundle.name)


def place_seed(tree, app, res, version, logs, *, game='totk', bundle_id=BUNDLE_ID):
    """The startup shader seed, checked, with the libraries step_shader_libs compiled for it and for the recorded variants,
    as the app's shader data bundle (shader_bundle). Also update_runtime.py --seed."""
    place_shader_bundle(shader_bundle(tree, version, logs, game=game, bundle_id=bundle_id), app, res)


_LIBPROC = None


def _libproc():
    global _LIBPROC
    if _LIBPROC is None:
        lib = ctypes.CDLL('/usr/lib/libproc.dylib', use_errno=True)
        lib.proc_listallpids.argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.proc_pidpath.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32]
        _LIBPROC = lib
    return _LIBPROC


def running_executables():
    """(pid, executable path) of the processes this user can see. Not through ps: /bin/ps is setuid and cannot run under
    this machine's storage guard (2026-11-15: "Operation not permitted: 'ps'"); games/oot/scripts/dev/game_slot.py reads
    processes the same way. A failed listing raises, so a query error is never taken for "no game running"."""
    lib = _libproc()
    n = lib.proc_listallpids(None, 0)
    if n <= 0:
        raise OSError(ctypes.get_errno(), 'cannot list processes')
    cap = n + 64
    pids = (ctypes.c_int * cap)()
    n = lib.proc_listallpids(pids, ctypes.sizeof(pids))
    if n <= 0:
        raise OSError(ctypes.get_errno(), 'cannot list processes')
    found, path = [], ctypes.create_string_buffer(4096)
    for pid in pids[:min(n, cap)]:
        if pid > 0 and lib.proc_pidpath(pid, path, 4096) > 0:
            found.append((pid, path.value.decode(errors='replace')))
    return found


def process_args(pid):
    """A process's command line (its arguments joined by spaces, as ps -o args prints them), or None when it has exited.
    sysctl KERN_PROCARGS2: an int argc, the executable path, padding zeros, then argv. Any other failure raises."""
    libc = ctypes.CDLL(None, use_errno=True)
    mib = (ctypes.c_int * 3)(1, 49, pid)   # CTL_KERN, KERN_PROCARGS2
    size = ctypes.c_size_t(0)
    for buf in (None, True):
        if buf:
            buf = ctypes.create_string_buffer(size.value)
        if libc.sysctl(mib, 3, buf, ctypes.byref(size), None, 0) != 0:
            error = ctypes.get_errno()
            if error in (errno.ESRCH, errno.EINVAL):
                return None   # gone (EINVAL is what the kernel answers for a pid that has exited)
            raise OSError(error, f'cannot read the arguments of process {pid}')
    raw = buf.raw[:size.value]
    argc, rest = int.from_bytes(raw[:4], 'little'), raw[4:]
    start = rest.find(b'\0')
    while 0 <= start < len(rest) and rest[start] == 0:
        start += 1
    return ' '.join(a.decode(errors='replace') for a in rest[start:].split(b'\0')[:argc])


def wait_until_closed(out, prefix=''):
    """Preparing/signing a replacement is safe while playing; replacing the resources of an active game is not. Wait
    without closing the player."""
    old_binaries = [out/'Contents/Resources/totk/build/totk-native'] + [out/f'Contents/MacOS/{a[2]}' for a in APPS.values()]
    old_binaries = [b for b in old_binaries if b.is_file()]   # the game runs as the app's executable (Contents/MacOS)
    notified = 0
    while old_binaries:
        binaries = {str(b.resolve()) for b in old_binaries}
        running = False
        for pid, binary in running_executables():
            if binary not in binaries:
                continue
            command = process_args(pid)
            if command is None:
                continue   # the process exited between the two queries
            options = command[len(binary) + 1:].split() if command.startswith(binary + ' ') else []
            # The update window of an app built before 13 November 2026 (the settings panel's Update page, removed
            # since: updates go through MNG Launcher) uses the game's executable and waits for this installer.
            if options == ['--update-check'] or (len(options) == 2 and options[0] == '--update-install'
                                                and options[1].isdigit() and int(options[1]) > 0):
                continue
            running = True
            break
        if not running:
            break
        if time.monotonic()-notified >= 60:
            say(f'{prefix}replacement is ready; waiting for the running game to close before updating it')
            notified = time.monotonic()
        time.sleep(2)


def record_update_source(info, work):
    """Where an update (MNG Launcher, update_runtime.py) finds what made the app: this checkout, the work folder
    (update_runtime.py --work) and the Python that runs update_runtime.py. update_runtime.py writes them again."""
    info['MNGSourceRepo'] = str(REPO)
    info['MNGWorkFolder'] = str(Path(work).resolve())
    info['MNGBuildPython'] = sys.executable
    commit = source_commit()
    if commit:   # a crash report, the HUD box and MNG Launcher's update button read it
        info['MNGSourceCommit'] = commit
    number = code_number.number_of(REPO)
    if number:   # the settings panel shows it (shared/runtime/settings_panel.h settings_version_text)
        info['MNGCodeNumber'] = str(number)
    else:   # not the number of the code an earlier build had
        info.pop('MNGCodeNumber', None)


OLD_WORK_GAMES = {'OcarinaOfTime_build': 'oot', 'FortunesWeave_build': 'fefw'}   # recorded_work_folder's names of the games not in APPS
WORK_FOLDERS = 'MacNativeGames-work'   # docs/install.md, Folders; MNG Launcher (tools/builder_jobs) uses the same


def check_folders(work, out):
    """The disk of the work folder and of the app's folder (out; None for a device app) do what the build does there
    (tools/folder_check.py: hard links, extended attributes kept with the file), said before the build starts: on an
    exFAT disk three builds of 2026-12-14 stopped a minute into the shader seed (reports 64-66)."""
    found = folder_check.problems(work, out)
    if found:
        raise BuildError('\n'.join(en for en, _ in found))


def check_memory(game):
    """This Mac's GPU can hold the game's largest block of memory (tools/mac_memory.py): on a Mac with 8 GB of memory
    Tears of the Kingdom NS2 and Pokopia never start, which 31 reports of December 2026 said after the build."""
    found = mac_memory.problem(game)
    if found:
        raise BuildError(f'{found[0]} To build it here for such a Mac: {mac_memory.ANOTHER_MAC}=1')


def can_make(folder):
    """Whether this user can write in a folder, or make it when it does not exist: the nearest folder above it that does
    exist takes new entries."""
    nearest = next((place for place in (Path(folder), *Path(folder).parents) if place.is_dir()), None)
    return nearest is not None and os.access(nearest, os.W_OK | os.X_OK)


def new_work_folder(out, game):
    """Where the work folder of an app that has none goes: <the folder above the apps folder>/MacNativeGames-work/<game>,
    or ~/MacNativeGames-work/<game> when that folder cannot be written (the apps in /Applications)."""
    base = Path(out).parent.parent
    if base == Path(base.anchor) or not os.access(base, os.W_OK):
        base = Path.home()
    return base / WORK_FOLDERS / game


def default_work(out, game):
    """The work folder of a build run without --work, and why, one rule for build_app.py, update_runtime.py and MNG Launcher
    (user 2026-11-12: "目录规范要和 launcher 统一"): the one the app at out records, when there is one (a rebuild then
    reuses that build's files, and an express update finds them); else <the folder above the apps folder>/MacNativeGames-work/
    <game>, on the app's volume (the game data is cloned, not copied) and outside the folder that holds the apps; with the
    apps in a folder whose parent cannot be written (/Applications), ~/MacNativeGames-work/<game>. Until then the default
    was a TOTK_build next to the game file, and the Launcher used a third place."""
    out = Path(out)
    try:
        recorded = plistlib.loads((out / 'Contents/Info.plist').read_bytes()).get('MNGWorkFolder')
    except (OSError, ValueError, plistlib.InvalidFileException, AttributeError):
        recorded = None
    if isinstance(recorded, str) and recorded and Path(recorded).parent.is_dir() and can_make(recorded):
        return Path(recorded), f'recorded by {out.name}'
    return new_work_folder(out, game), f'{WORK_FOLDERS}/{game} beside the folder of the app'


def recorded_work_folder(app, name, volumes=Path('/Volumes'), mounted=os.path.ismount):
    """The work folder of an update run without --work, and why: the one the app records (record_update_source), so the
    update reuses the files of the build that made the app. Only an app that records none (built before 31 October 2026)
    falls back to <name> next to the app. A recorded folder that was deleted is made again where it was: an app that
    carries its game data needs none of its old files, and one that does says so later (game_data); so is one deleted
    together with the folder it was in, while its disk is connected. A recorded folder on a volume that is not mounted
    (a disk not connected, a volume deleted) is an error naming both ways out, never a new folder next to the app and
    never a folder made under the volume's name on the system disk. 2026-11-11: the fallback was the only default, and an update of an app built with --work
    made a second 2.2 GB work folder in the folder that holds the apps, which the updated app then recorded.
    A recorded folder this user cannot write or make (an app copied from another Mac or another user's account: the path is
    in a home folder that is not theirs) is not used: the work folder goes where a new one goes (new_work_folder), and the
    updated app records it. 2026-12-15: six updates of one player's app ended in mkdir's PermissionError."""
    app = Path(app)
    try:
        recorded = plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('MNGWorkFolder')
    except (OSError, ValueError, plistlib.InvalidFileException, AttributeError):
        recorded = None
    fallback = app.parent / name
    if isinstance(recorded, str) and recorded:
        def elsewhere():
            game = next((key for key, names in APPS.items() if f'{names[2]}_build' == name), OLD_WORK_GAMES.get(name, name))
            return new_work_folder(app, game), (f'the app records {recorded}, where this user cannot write (the app was made on '
                                                'another Mac or by another user); its updates work here from now on')
        if Path(recorded).is_dir():
            return (Path(recorded).resolve(), 'recorded by the app') if can_make(recorded) else elsewhere()
        if Path(recorded).parent.is_dir():
            return (Path(recorded), 'recorded by the app; it was deleted, so it is made again there') if can_make(recorded) else elsewhere()
        # The folder it was in is gone too. On a disk that is connected that is only a larger deletion, and the folder is
        # made again where it was (2026-11-25: <drive>/app/build/oot, deleted with build/ while the disk stayed
        # connected, was taken for a disk that is not connected and the Launcher could not update the game). Only a
        # path on a volume that is not mounted is the error: making it would put a folder on the system disk under the
        # volume's name.
        parts = Path(recorded).parts[:len(Path(volumes).parts) + 1]
        volume = Path(*parts) if len(parts) > len(Path(volumes).parts) and Path(*parts[:-1]) == Path(volumes) else None
        if volume is None or mounted(volume):
            if not can_make(recorded):
                return elsewhere()
            return Path(recorded), 'recorded by the app; it and the folder it was in were deleted, so it is made again there'
        raise BuildError(f'the work folder {app.name} records, {recorded}, cannot be found, nor the folder it was in: it is on '
                         f'{volume}, a disk that is not connected: connect that disk and run the same command again, or pass '
                         f'--work <a folder of your choice> (docs/install.md, Folders); the app then records it')
    return fallback, f'the app records no work folder; using {name} next to the app'


def source_commit():
    """The short hash of the commit this checkout is on (user 2026-10-25: the HUD shows it, to tell which commit an app
    was built from; uncommitted changes are not shown), or '' outside a git checkout."""
    # GitHub Release launchers use a verified source snapshot, with no .git directory.
    marker = REPO / '.mng-source-commit'
    if marker.is_file():
        return marker.read_text().strip()[:7]
    result = subprocess.run(['git', '-C', REPO, 'rev-parse', '--short=7', 'HEAD'], capture_output=True, text=True)
    return result.stdout.strip() if result.returncode == 0 else ''


LAUNCHER_BUNDLE_ID = 'org.macnativegames.launcher'


def launcher_app():
    """The MNG Launcher that runs this build, or None: the app bundled_job.py names (MNG_LAUNCHER_APP), else the one
    whose bundled Python runs this script (an express update started from a terminal with the Python an app recorded)."""
    named = os.environ.get('MNG_LAUNCHER_APP')
    candidates = [Path(named)] if named else []
    for python in (Path(sys.executable).absolute(), Path(sys.executable).resolve()):   # a virtual environment's links to it
        candidates += [folder for folder in python.parents if folder.suffix == '.app']
    for app in candidates:
        try:
            info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
        except (OSError, plistlib.InvalidFileException, ValueError):
            continue
        if info.get('CFBundleIdentifier') == LAUNCHER_BUNDLE_ID:
            return info
    return None


def launcher_version():
    """For the HUD's build line (user 2026-11-18: "版本号 旁边 显示 launcher的版本号（launcher版本号放第一）"): the version of
    the released MNG Launcher that runs this build (it carries its source archive, as the Launcher's own isRelease).
    'dev' for a development build: a Launcher made from a checkout runs it (its version string is a placeholder, and the
    Launcher's own label says 开发版 there), or it is run from a git checkout without a Launcher. '' otherwise."""
    info = launcher_app()
    if info is not None and isinstance(info.get('MNGSourceArchiveSHA256'), str):
        return str(info.get('CFBundleShortVersionString') or '')
    return 'dev' if info is not None or (REPO / '.git').exists() else ''


def record_launcher_version(info):
    """MNGLauncherVersion in an app's Info.plist (app/launcher.m -> TOTK_LAUNCHER_VERSION, shared/runtime/hud_box.h):
    the Launcher of this build, not of an earlier one."""
    version = launcher_version()
    if version:
        info['MNGLauncherVersion'] = version
    else:
        info.pop('MNGLauncherVersion', None)


def write_main_build_id(nso, target):
    if not nso.is_file():
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(main_build_id(nso) + '\n')


def main_build_id(nso):
    try:
        with nso.open('rb') as f:
            f.seek(0x40)
            build_id = f.read(20)
    except OSError as error:
        raise BuildError(f'{nso}: cannot read main build ID: {error}') from None
    if len(build_id) != 20:
        raise BuildError(f'{nso}: too short to hold a build ID')
    return build_id.hex().upper()


def select_player_cheats(path, build_id):
    """Select the Atmosphère file for this build; never use another version's file."""
    build_id = build_id[:16].upper()
    if not re.fullmatch(r'[0-9A-F]{16}', build_id):
        raise BuildError(f'invalid main build ID: {build_id}')
    if path.is_dir():
        try:
            found = [p for p in path.iterdir() if p.is_file() and p.name.upper() == f'{build_id}.TXT']
        except OSError as error:
            raise BuildError(f'--cheats: cannot read folder {path}: {error}') from None
        if not found:
            raise BuildError(f'--cheats: no {build_id}.txt (the build ID of the selected game version) in {path}')
        if len(found) > 1:
            raise BuildError(f'--cheats: more than one file for build ID {build_id} in {path}')
        path = found[0]
    elif not path.is_file():
        raise BuildError(f'--cheats: not a file or folder: {path}')
    elif path.suffix.lower() != '.txt' or path.stem.upper() != build_id:
        raise BuildError(f'--cheats: {path.name} is not for this game version; its file must be named {build_id}.txt')
    try:
        if path.stat().st_size > 1 << 20:
            raise BuildError(f'--cheats: {path} is larger than 1 MiB')
        text = path.read_text(encoding='utf-8')
    except BuildError:
        raise
    except (OSError, UnicodeDecodeError) as error:
        raise BuildError(f'--cheats: cannot read {path}: {error}') from None
    count = sum(line.strip().startswith('[') and line.strip().endswith(']') for line in text.splitlines())
    if not count:
        raise BuildError(f'--cheats: {path} has no [cheat name] sections')
    return path, count


def validate_player_cheats_target(path, game, version, platform):
    if path is None:
        return
    if platform != 'macos':
        raise BuildError('--cheats is only supported for Mac builds')
    if (game, version) not in PLAYER_CHEAT_BUILDS:
        raise BuildError('--cheats is supported for Ocarina of Time, Tears of the Kingdom, Breath of the Wild, and the '
                         'Tears of the Kingdom Nintendo Switch 2 Edition Mac builds; this game has no compatible cheat runtime')


def install_player_cheats(path, main, game, home=None):
    if path is None:
        return None
    build_id = main_build_id(main)[:16]
    source, count = select_player_cheats(path, build_id)
    try:
        data = source.read_bytes()
    except OSError as error:
        raise BuildError(f'--cheats: cannot read {source}: {error}') from None
    app_data = 'OcarinaOfTime' if game == 'oot' else APPS[game][2]   # Ocarina of Time builds itself (games/oot/build.py): not in APPS
    folder = Path(home or Path.home()) / 'Library/Application Support/MacNativeGames' / app_data / 'cheats'
    try:
        folder.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        raise BuildError(f'--cheats: cannot create game data folder {folder}: {error}') from None
    target = folder / f'{build_id}.txt'
    try:
        if target.is_file() and not target.is_symlink() and target.read_bytes() == data:
            say(f'player cheats: already installed {count} entries for {build_id}')
            return target
    except OSError as error:
        raise BuildError(f'--cheats: cannot read the existing file {target}: {error}') from None
    if target.exists() and not target.is_file() and not target.is_symlink():
        raise BuildError(f'--cheats: cannot replace non-file {target}')
    import tempfile
    temporary = None
    backup = None
    try:
        fd, temporary_name = tempfile.mkstemp(prefix=f'.{build_id}.', suffix='.tmp', dir=folder)
        temporary = Path(temporary_name)
        with os.fdopen(fd, 'wb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        if target.exists() or target.is_symlink():
            stamp = time.time_ns()
            backup = target.with_name(f'{target.name}.before-build-{stamp}')
            while backup.exists() or backup.is_symlink():
                stamp += 1
                backup = target.with_name(f'{target.name}.before-build-{stamp}')
            os.replace(target, backup)
        try:
            os.replace(temporary, target)
        except OSError:
            if backup is not None:
                os.replace(backup, target)
                backup = None
            raise
    except OSError as error:
        raise BuildError(f'--cheats: could not install {source} at {target}: {error}') from None
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
    if backup is not None:
        say(f'player cheats: previous file preserved as {backup.name}')
    say(f'player cheats: installed {count} entries for {build_id} at {target}')
    return target


def carried_rewritten_words(version):
    """The record of this version's rewrite of main the repository carries (the word offsets and the rewritten image's
    SHA-256, no game code): every player's rewrite is the same image (rewritten_sha256), so an app whose work folder no
    longer has the retail main still gets its record (user 2026-12-06: "如果用户删除了 原版main 也没事"). Made with
    games/totk/scripts/rewritten_words.py from the verified retail and rewritten mains; tests/test_rewritten_words.py
    checks each against expected-*.json, so a rewriter that changes the image asks for them again."""
    ns2 = next((g['folder'] for g in NS2.values() if g['version'] == version), None)   # the NS2 Edition: games/totk2
    return (ns2 or (BOTW if version.startswith('botw') else GAME)) / f'assets/rewritten-words/{version}.bin'


def write_rewritten_words(retail, res, version, game, python, logs):
    """The cheats' record of the words of main the app changed (scripts/rewritten_words.py, read by runtime/cheats.c: a
    cheat writes main's code only over retail words). Tears of the Kingdom and Breath of the Wild, the games with the 金手指
    page. retail: the verified retail main of the work folder, compared with the app's own rewritten image; without it
    (a work folder made again from the app), the carried record of the same image (carried_rewritten_words).
    python: the work folder's environment (prepare_work: requirements.txt), which reads the retail main's LZ4-compressed
    segments; this process may be MNG Launcher's own Python, standard library only: reading it here stopped every update
    and build of both games on Launcher 1.2.2 and 1.2.3 (#2516, tests/test_rewritten_words.py WithTheLaunchersPython)."""
    if game not in ('totk', 'botw', 'tk2', 'bw2'):   # tk2, bw2: the NS2 Editions' own cheats (make_mng_cheats.py)
        return
    import rewritten_words
    patched = res / f'rewritten/{version}/main.patched.bin'
    out = res / f'extracted/{version}/exefs/main.rewritten-words'
    if not patched.is_file():
        say(f'   no {patched}: no cheat record, so cheats will not change main\'s code')
        return
    if retail.is_file():
        run([python, GAME / 'scripts/rewritten_words.py', retail, patched, out], logs / 'rewritten-words.log')
        count = len(rewritten_words.decode(out.read_bytes())[1])
        say(f'   cheats: {count} words of main are the app\'s own (main.rewritten-words)')
        return
    carried = carried_rewritten_words(version)
    record = carried.read_bytes() if carried.is_file() else b''
    digest, words = rewritten_words.decode(record) if record else (None, [])
    if digest != sha256(patched):
        say(f'   no {retail}, and the app\'s main is not the rewrite {carried.name} records (an ExeFS mod?): no cheat record, '
            'so cheats will not change main\'s code (a full update with the game file makes it)')
        return
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(out.name + '.tmp')
    tmp.write_bytes(record)
    tmp.replace(out)
    say(f'   cheats: {len(words)} words of main are the app\'s own (main.rewritten-words, the record this repository carries '
        f'for {version}: no retail main needed)')


def app_modules(version):
    """The rewritten modules an app of this version carries: the ones its verified values name (rewritten_sha256), which the
    rewrite made and checked. Not a fixed main / sdk / subsdk0: Bananza has no subsdk0 (2026-11-12: its first app build
    stopped copying rewritten/dkb/subsdk0.patched.bin). With them the NRO modules the game loads through nn::ro, as
    scripts/prepare_nro.py rewrote and checked them (rewritten/<version>/nro; runtime/ro_host.c maps them)."""
    nro = VERSIONS[version].get('nro', {}).get('modules', {})
    return [f'rewritten/{version}/{name}' for name in sorted(VERSIONS[version]['rewritten_sha256'])] + \
        [f'rewritten/{version}/nro/{digest}.{suffix}' for digest in sorted(nro) for suffix in sorted(nro[digest]['rewritten_sha256'])]


def record_controller_access(info, game):
    """Why the app asks for Bluetooth: the Switch 2 Pro Controller of the Zelda games (games/totk/Makefile SWITCH2_PRO,
    shared/runtime/switch2_pro.m), which stays off in an app that does not say it. Packages and runtime updates both write it."""
    if game in ('totk', 'botw', 'tk2', 'bw2', 'oot'):
        info['NSBluetoothAlwaysUsageDescription'] = 'Connect a Switch 2 Pro Controller over Bluetooth for buttons, sticks, motion and rumble.'


def step_app(tree, out, logs, *, version="v0", game='totk', game_data='app', game_data_folder=None, native_4k=False, native_5k=None):
    expected = VERSIONS[version]
    app_name, bundle_id, executable = APPS[game]
    tmp = out.with_name(out.name + '.partial')
    if tmp.exists():
        remove_tree(tmp)
    res = tmp / 'Contents/Resources/totk'   # the launcher's game folder, for both games (app/launcher.m)
    packs = [index for index in expected.get('aoc', {})   # Only installed, verified expansion pass volumes.
             if (tree / f'extracted/{version}/aoc/{index}/index.json').is_file()]
    files = app_modules(version) + [f'extracted/{version}/{folder}/runtime-index.bin'   # romfs.bin: data_bundle
                                    for folder in ('romfs', *(f'aoc/{index}' for index in packs))]
    for rel in files:
        clone(tree / rel, res / rel)
    write_main_build_id(tree / f'extracted/{version}/exefs/main', res / f'extracted/{version}/exefs/main.build-id')
    write_rewritten_words(tree / f'extracted/{version}/exefs/main', res, version, game, tree / '.venv/bin/python', logs)
    for rel in (f'extracted/{version}/romfs-patches', f'extracted/{version}/romfs-patches-out', f'extracted/{version}/{TALL_LAYOUTS}', 'extracted/firmware/shared-fonts'):
        if (tree / rel).is_dir():   # Breath of the Wild has no RomFS overlays
            copy_tree(tree / rel, res / rel)
    botw_5k = game == 'botw' and native_5k_enabled('macos', version, native_5k, native_4k)
    if game == 'botw' and (native_4k or botw_5k):   # the runtime sizes the code-owned heaps for this capability
        (res / f'extracted/{version}/native-4k').write_text('3840x2160\n')   # game_patches_botw.c native_4k_app
    if botw_5k:
        (res / f'extracted/{version}/native-5k').write_text('5120x2880\n')
    if version == 'bw2' and native_5k_enabled('macos', version, native_5k):   # bw2_canvas.h: 4K always, 5K with this mark
        for name, size in (('native-4k', '3840x2160'), ('native-5k', '5120x2880')):   # both, as an update leaves them
            (res / f'extracted/{version}' / name).write_text(size + '\n')
    place_seed(tree, tmp, res, version, logs, game=game, bundle_id=bundle_id)
    # after the checks above: signing it is slow
    place_game_data(tree, res, version)
    place_runtime(tree, tmp, version, logs, game=game)
    mac_pipelines(tree, res, version, logs, installed=out if out.exists() else None)   # before the seal: the Pipelines bundle (build/pipelines)
    if game_data == 'library':
        folder = library_game_data(game, version, game_data_folder)
        say(f'4/4 app: the game data goes to {folder}, not into the app (put there once; later builds reuse it)')
        place_library_image(tree, game, version, game_data_folder)
    else:
        place_data_bundle(data_bundle(tree, version, logs, bundle_id=bundle_id, app=out), tmp, res, version)
    for index in packs:   # in the app with --mac-game-data library too
        place_data_bundle(data_bundle(tree, version, logs, bundle_id=bundle_id, app=out, pack=index), tmp, res, version, index)
    drop_pack_bundles(tree, version, packs)
    info = dict(CFBundleDevelopmentRegion='en', CFBundleExecutable=executable, CFBundleIdentifier=bundle_id, CFBundleName=app_name,
                CFBundleDisplayName=app_name, CFBundlePackageType='APPL', CFBundleShortVersionString=expected['display_version'],
                CFBundleVersion=str(expected['version'] + 1), LSMinimumSystemVersion='26.0', NSHighResolutionCapable=True,
                LSApplicationCategoryType='public.app-category.action-games', LSSupportsGameMode=True,
                GCSupportsControllerUserInteraction=True,
                # full screen around the notch (games/totk/runtime/frontend.m; PR #2281 by @oxyp1e): a window over the
                # camera housing must not put the display into its compatibility mode (a letterboxed panel)
                NSPrefersDisplaySafeAreaCompatibilityMode=False,
                CFBundleLocalizations=bundle_localizations(version))
    record_controller_access(info, game)
    icon = tree / 'build/AppIcon.icns'
    if icon.exists():
        clone(icon, tmp / 'Contents/Resources/AppIcon.icns')
        info['CFBundleIconFile'] = 'AppIcon'
    info['MNGContributionFolder'] = str(contrib_folder())   # app/launcher.m contrib_file: where players find it
    if game_data == 'library' and game_data_folder:
        info['MNGGameDataFolder'] = str(game_data_folder)   # app/launcher.m: where the image is, before the data folder's GameData
    commit = source_commit()
    if commit:
        info['MNGSourceCommit'] = commit   # app/launcher.m -> TOTK_SOURCE_COMMIT: the HUD box shows which commit the app is
    record_launcher_version(info)          # and, before it, the Launcher that built it
    record_update_source(info, tree.parent)
    if version in ('v143', 'tk2', 'botw160', 'botw190', 'bw2') and native_5k is not None:
        info['MNGNative5K'] = native_5k   # explicit on/off survives runtime updates; absent means automatic
    import plistlib
    (tmp / 'Contents/Info.plist').write_bytes(app_info.dumps(info))
    (tmp / 'Contents/PkgInfo').write_bytes(b'APPL????')
    sign_app(tmp, logs)  # A failed seal must not remove the previous working app.
    wait_until_closed(out, '4/4 app: ')
    replaced = []   # deleted only once the new app passes its check (check_installed)
    if install_app(tmp, out, remove=replaced.append):
        say('4/4 app: the game data is unchanged; kept the installed copy, so the first start need not verify it again')
    return replaced


PAR_SCHEMA = 6   # games/totk/third_party/d2r_gfx/gfx/nvn/totk_pipeline_archive.h PAR_SCHEMA


def mac_pipeline_files(made, seed, arch, chain):
    """The pipeline-archive mode's files (<name>.metalarchive + <name>.keys) into the app's build/pipelines (`seed`; the
    app's seed until 2026-11-03, now in the shader data bundle, which they would change on every build) as the runtime
    reads them (totk_pipeline_archive.h par_load_prebuilt): pipelines-<arch>-<name>.metalarchive, pipelines-<arch>.tsv
    ("<key>\\t<name>") and pipelines-<arch>.json (schema, chain, arch). The last build's files go first. Returns how many
    pipelines."""
    seed.mkdir(parents=True, exist_ok=True)
    for old in seed.glob('pipelines-*'):
        old.unlink()
    # Each key belongs to one file: the one the tool itself takes (totk_pipeline_archive_publish.h par_pub_scan: the key
    # lists oldest first by modification time, then by name; a later file wins a key both list). A pipeline written again
    # (par_stale) stays listed in its old file, which keeps its other keys; until 2026-11-15 the index listed such a key
    # twice, the old file first by name, and the game takes a key's first row (par_load_prebuilt): it used the stale
    # pipeline, which Metal refused (14 of a quick App's 124 mesh pipelines compiled again at every start).
    # Ocarina of Time on the Mac also writes Metal 4 files (nvn_pso4.h: <made>/../pipelines-mtl4/<name>.mtl4a + .keys, GPU
    # code only, up to 2,000 pipelines a file): named m4-<name> in the App (pipelines-<arch>-m4-<name>.mtl4a), which tells
    # the runtime which API opens them. A key in both kinds goes to the newer file, as between two old files.
    def kind(folder, ext, prefix):
        return [(k, ext, prefix + k.stem) for k in (p.with_suffix('.keys') for p in folder.glob(f'*.{ext}')) if k.is_file()]
    mtl4 = os.environ.get('TOTK_PSO_MTL4') != '0'
    batches = sorted(kind(made, 'metalarchive', '') + (kind(made.parent / 'pipelines-mtl4', 'mtl4a', 'm4-') if mtl4 else []),
                     key=lambda b: (b[0].stat().st_mtime, b[2]))
    owner = {}
    for keys, _, name in batches:
        for key in keys.read_text().split('\n'):
            if key:
                owner[key] = name
    index = []
    for keys, ext, name in batches:
        mine = [key for key in keys.read_text().split('\n') if key and owner.get(key) == name]
        if not mine:
            continue   # every key it lists was written again later: the App does not carry it
        mine = list(dict.fromkeys(mine))
        clone(keys.with_suffix('.' + ext), seed / f'pipelines-{arch}-{name}.{ext}')
        index += [f'{key}\t{name}' for key in mine]
    if not index:
        return 0
    # #2070: the compute shaders this GPU's Metal compiler built only with their float adds lowered (nvn_float_rmw.h): the
    # app takes the lowered form at once instead of crashing the compiler service on the native one at its first start.
    lowered = made / 'float-rmw-lowered.txt'
    keys = sorted({c[1] for c in (line.split('\t') for line in lowered.read_text().splitlines()) if len(c) == 2 and c[0] == arch and c[1]}
                  ) if lowered.is_file() else []
    if keys:
        (seed / f'pipelines-{arch}-lowered.txt').write_text('\n'.join(keys) + '\n')
    (seed / f'pipelines-{arch}.tsv').write_text('\n'.join(index) + '\n')
    (seed / f'pipelines-{arch}.json').write_text(json.dumps({'schema': PAR_SCHEMA, 'chain': chain, 'arch': arch,
                                                             'pipelines': len(index)}, indent=1) + '\n')
    return len(index)


def mac_pipelines_archive_mode(version, env=None):
    """The pipeline archive format mac_pipelines builds for this version ('pso4' or 'legacy')."""
    e = os.environ if env is None else env
    if version == 'bw2' and e.get('TOTK_PSO_MTL4') != '0':
        return 'pso4'
    return 'legacy'


def mac_pipelines(tree, res, version, logs, installed=None):
    """The Mac's pipeline archive, made while packaging (user 2026-10-29: "mac的 管线 预热 和iPhone 一样 放在打包阶段做 不在app里做了"):
    the game binary's pipeline-archive mode (TOTK_PIPELINE_ARCHIVE_HOST=1) makes every pipeline of the warm-up lists from
    the libraries the game itself loads (the app's shader-libs) on this Mac's GPU, so the first start takes them from the
    app instead of filling its archive before the title (par_load_prebuilt). They are kept in build/mac-pipelines/<version>;
    when the lists, the seed or the game binary changed, every listed pipeline is made against them (TOTK_PAR_RECHECK=1:
    Metal compares the functions and state), so only the ones described otherwise now are compiled and written again
    (nvn_mtl.m mtl_pipeline_archive_tool, par_stale; user 2026-11-11: "如何让 快速更新 不要这么容易失效"). Until then any
    such change threw them all away. The tool runs from the app's build folder
    (where the game finds shader-libs and the seed) under its own name: the game lock takes any totk-native* process for
    a game (runtime/game_slot.c pid_is_game). On another Mac's GPU the files are not used and that Mac fills its own, as
    before; nothing here can make the build fail."""
    build = res / 'build'
    seed = build / 'shader-seed'
    lists = [p for p in (build / 'pso_title.tsv', build / 'pso_manifest.tsv', seed / 'pso_manifest.tsv') if p.is_file()]
    manifest = seed / 'seed-manifest.json'
    if not lists or not manifest.is_file():
        say('4/4 app: no warm-up lists or no seed, so the first start fills the pipeline archive itself')
        return
    work = tree / f'build/mac-pipelines/{version}'
    # The compiled libraries the tool loads (shader-libs, named by their source's SHA-256) are inputs too: pipelines made
    # while a shader was compiled from source or against different compiled library bytes may not match the function its
    # offline library holds (a wrong file is a miss, totk_pipeline_archive.h), so any library set or content change checks
    # the archive against them (TOTK_PAR_RECHECK). For PSO4-capable games (bw2), the archive mode (pso4 vs legacy via
    # TOTK_PSO_MTL4=0) is also part of the fingerprint so toggling modes never serves a stale archive.
    libs = ''.join(f'{p.name} {sha256(p)}\n' for p in sorted((build / 'shader-libs').glob('*.metallib'))).encode()
    mode = f'archive_mode={mac_pipelines_archive_mode(version)}\n'.encode() if version == 'bw2' else b''
    want = hashlib.sha256(b''.join(p.read_bytes() for p in [manifest, *lists, build / 'totk-native']) + libs + mode).hexdigest()
    stamp = work / 'inputs.txt'
    was = stamp.read_text().split() if stamp.is_file() else []
    kept = was == [want]
    recheck = was[:1] != [want]   # other shaders, lists or binary: checked against the archive, not thrown away
    work.mkdir(parents=True, exist_ok=True)
    tool = build / 'mac-pipeline-archive'
    tool.unlink(missing_ok=True)   # left by an interrupted build (a link since 2026-11-03, a copy before)
    say("4/4 app: making the pipeline archive for this Mac's GPU, so the first start needs no warm-up before the title"
        + (' (kept from the last build)' if kept else ' (checking the last build\'s against this one)' if (work / 'cache/pipelines').is_dir()
           else ' (a few minutes the first time)'))
    t0 = time.time()
    try:
        with run_outside_bundle(build / 'totk-native', tool, tree / 'build/outside-bundle') as program:
            run([program, f'rewritten/{version}', 'pipeline-archive', *lists], logs / 'mac-pipelines.log', cwd=res,
                env=dict(os.environ, TOTK_SHADER_CACHE=str(work / 'cache'), TOTK_SHADER_SEED_DIR=str(seed),
                         TOTK_PIPELINE_ARCHIVE_HOST='1', TOTK_DEBUG_LOG='1', TOTK_PAR_RECHECK='1' if recheck else '0'))
    except (BuildError, OSError) as e:
        report = last_json(logs / 'mac-pipelines.log') or {}
        if not any(report.get(k) for k in ('render', 'compute', 'mesh', 'kept')):
            say(f'   not done, the first start fills it instead: {str(e).splitlines()[0]}')
            return
        # Some files could not be written (another program removed Metal's work folder, 2026-10-29: 21 of 3,400): the
        # rest go in, the first start makes the missing ones, the next build retries them (the stamp says partial). The
        # same for listed pipelines that could not be made: they threw 30,614 finished ones away (report 2334).
        say(f"   {report.get('write_failed', 0)} archive files not written and {report.get('failed', 0)} pipelines not made: "
            'the first start makes those')
        stamp.write_text(want + ' partial\n')
    else:
        stamp.write_text(want + '\n')
        report = last_json(logs / 'mac-pipelines.log') or {}
    finally:
        tool.unlink(missing_ok=True)
    arch, chain = report.get('arch'), json.loads(manifest.read_text()).get('chain')
    if not arch or not chain:
        say(f'   no GPU architecture or chain in the report, the first start fills it instead (see {logs / "mac-pipelines.log"})')
        return
    # Into the work folder, then the app as a signed bundle of its own (pipeline_bundle), read through build/pipelines
    # (link_pipelines): unchanged, it goes in as its signature and the installed app's bundle is moved in (place_helper,
    # install_app). `installed`: the app being replaced (update_runtime.py, shader_update.py, a rebuild over it), or None.
    files = work / 'files'
    n = mac_pipeline_files(work / 'cache/pipelines', files, arch, chain)
    app = res.parents[2]
    if not n:   # no archive: none in the app either, as before (its build/pipelines held no pipelines-* then)
        for old in (app / 'Contents/Helpers').glob('Pipelines-*.bundle'):
            old.unlink() if old.is_symlink() else remove_tree(old)
        if (build / 'pipelines').is_symlink():
            (build / 'pipelines').unlink()
    else:
        bundle = pipeline_bundle(files, tree / f'build/pipeline-bundles/Pipelines-{version}.bundle',
                                 f'org.macnativegames.pipelines.{version}', logs)
        kept = place_helper(bundle, app, installed)
        link_pipelines(app, res, bundle.name)
        say('   pipeline archive: ' + ('unchanged, the installed app\'s bundle is moved in' if kept else 'its bundle goes into the app'))
    say(f"   {n:,} pipelines for {arch} in {time.time() - t0:.0f} s ({report.get('failed', 0)} failed); "
        "another Mac's GPU fills its own on the first start")


def say_device_pipelines(logs):
    """What build_ipa.py did about the device's pipeline archive (its "pipelines:" lines), for the player."""
    log = logs / 'build-ipa.log'
    for line in log.read_text(errors='replace').splitlines() if log.is_file() else []:
        if line.startswith('pipelines: '):
            say('   ' + line)


def last_json(log):
    """The tool's report: its last line that is a JSON object."""
    for line in reversed(log.read_text(errors='replace').splitlines()):
        if line.startswith('{'):
            try: return json.loads(line)
            except ValueError: pass
    return None


def metal_cache_users():
    """Programs that have the Metal library cache of programs without an app bundle open, as 'name (pid)'. Whatever a
    program compiles there while another program that opened it first is running is lost when that other program quits
    (2026-10-18: 20 new libraries found while it ran, 2 after it quit; a packaging run with a short-lived probe running at
    its start kept 1 of 64)."""
    try:
        cache = subprocess.run(['getconf', 'DARWIN_USER_CACHE_DIR'], capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return []
    files = sorted(str(f) for f in Path(cache, 'com.apple.metal').glob('*/libraries.*'))
    if not files:
        return []
    try:
        listed = subprocess.run(['lsof', '-F', 'pc', '--', *files], capture_output=True, text=True).stdout
    except OSError:
        return []
    users, pid = set(), None
    for line in listed.splitlines():
        if line.startswith('p'):
            pid = line[1:]
        elif line.startswith('c') and pid:
            users.add(f'{line[1:]} ({pid})')
    return sorted(users)


def step_warm_metal(tree, out, logs):
    """Compile the app's startup shaders once into this Mac's Metal cache (2026-10-18). The game compiles each of them from
    source when it first meets it, and Metal keeps the result keyed by the source text, the compile options and the length
    of the path of the compiling program's folder (only its length: another folder with a path as long finds them too);
    on a Mac that has never compiled them (a new Mac, after the system purged its cache, or after the app moved) the game's
    background warm-up spends about 3 minutes (M4, 8 threads) compiling them, and the world stutters if the player goes
    in before it is done. The tool (games/totk/tools/warm_metal_cache.m) compiles the same files with the same options from
    the game binary's own folder, and is removed again afterwards (the app's signature seals that folder). It runs only
    while no other program has Metal's cache open (what it compiled would be lost when that program quits), and the
    result is checked in a new process. Nothing here can make the build fail: without it the game compiles the shaders
    itself, as before."""
    build = out / 'Contents/Resources/totk/build'
    seed = build / 'shader-seed'
    tool = build / 'warm-metal-cache'   # next to the game binary: Metal matches the length of the program's folder path
    tool.unlink(missing_ok=True)        # left by an interrupted build
    sources = sorted(seed.glob('*_b.metal'))
    if not sources:
        return
    if all((build / 'shader-libs' / f'{sha256(src)}.metallib').is_file() for src in sources):
        say('4/4 app: the startup shaders are compiled into the app (step_shader_libs), so Metal\'s cache needs no warming')
        return
    users = metal_cache_users()
    if users or subprocess.run(['pgrep', '-q', 'totk-native']).returncode == 0 or \
            subprocess.run(['pgrep', '-qf', '/Contents/MacOS/(TOTK|BotW)$']).returncode == 0:
        who = ', '.join(users) if users else 'a game'
        say(f"4/4 app: {who} has Metal's shader cache open, so the startup shaders are compiled on the first start instead "
            '(what this build compiled now would be lost when that program quits)')
        return
    # about 46 a second on an M4 Max (#410: 1.4.3's 33,266 in 720 s); 8 GB Macs swap and take much longer
    say(f"4/4 app: compiling the {len(sources):,} prepared shaders for this Mac's GPU once (about {max(1, round(len(sources) / 46 / 60))} "
        "minutes on an M4 Max, much longer on an 8 GB Mac; saved on the first start)")
    t0 = time.time()
    try:
        clone(tree / 'build/warm-metal-cache', tool)
        run([tool, seed], logs / 'warm-metal-cache.log')
        run([tool, seed, '--verify', '64'], logs / 'warm-metal-cache-verify.log', quiet=False)
    except (BuildError, OSError) as e:
        say(f'   not done, the first start compiles them instead: {str(e).splitlines()[0]}')
        return
    finally:
        tool.unlink(missing_ok=True)
    done, sample = last_json(logs / 'warm-metal-cache.log'), last_json(logs / 'warm-metal-cache-verify.log')
    if not done or not sample:
        say(f'   no report from the tool, the first start compiles them instead (see {logs / "warm-metal-cache.log"})')
        return
    if done.get('failed'):
        say(f"   {done['failed']} shaders do not compile on this Mac (the game reports them in its log too); see {logs / 'warm-metal-cache.log'}")
    if sample['sampled'] and sample['hits'] * 10 >= sample['sampled'] * 9:
        say(f"   {done['compiled']} shaders compiled in {time.time() - t0:.0f} s; a new program finds them in Metal's cache "
            f"({sample['hits']} of {sample['sampled']} sampled, median {sample['median_ms']:.1f} ms). Moving the app makes them "
            f"cold again.")
    else:
        users = metal_cache_users()
        why = (f"{', '.join(users)} has Metal's cache open now" if users else
               'another program probably used Metal\'s cache meanwhile; build again with no other program running to retry')
        say(f"   compiled, but Metal did not keep them ({sample['hits']} of {sample['sampled']} sampled found, median "
            f"{sample['median_ms']:.0f} ms; {why}); the first start compiles them instead")


# ---- Switch 2 games from a dump folder (docs/ns2-port.md) ----
def ns2_dump_exefs(dump, update=None):
    """The ExeFS folder of a dump: updates/<update>/exefs (the highest update when none is named), else base/exefs."""
    updates = dump / 'updates'
    found = sorted((p for p in updates.iterdir() if p.is_dir() and p.name.isdigit()), key=lambda p: int(p.name)) if updates.is_dir() else []
    if update:
        found = [p for p in found if p.name == update]
    return (found[-1] if found else dump / 'base') / 'exefs'


def ns2_holds_update(source, update):
    """Whether a Switch 2 source holds the update this repository builds of its game (NS2[title]['update']): a dump folder
    its updates/<update>/exefs, which main_ns2 refuses one without; a .nup is only taken when it is that version
    (check_nup, tools/builder_jobs/classify.py _nup). The Launcher asks it too, to tell files of an installed app's
    version (tools/builder_jobs/build_job.py same_version)."""
    return source.is_file() or (source / 'updates' / update / 'exefs').is_dir()


def ns2_source_title(source):
    """The application a Switch 2 source holds: a .nup's package table, a dump folder's NPDM; None when it has neither."""
    if source.is_file():
        from tools import nup_title
        return nup_title.read(source)[0]
    exefs = ns2_dump_exefs(source)
    return npdm_program_id(exefs / 'main.npdm') if (exefs / 'main.npdm').is_file() else None


def ns2_source_args(source):
    """What import_dump.py needs for this source: the .nup reader, which the work folder (a copy of games/totk) does not hold."""
    return ['--nup-lib', REPO / 'games/oot/third_party/nup'] if source.is_file() else []


def step_aoc_ns2(tree, source, g, logs):
    """The add-on content of a Switch 2 game, from its .nup or its dump folder's dlc/, into extracted/<version>/aoc/<index>
    for runtime/aoc_romfs.c. A pack goes in only when it is the one this version pins; any other leaves the build going
    without it, as a dump folder's dlc/ was ignored before 2026-11-23, unless the pin says the game needs it ("required":
    Breath of the Wild NS2's upgrade pack). A pack the source no longer holds is removed."""
    v = g['version']
    pins = VERSIONS[v].get('aoc') or {}
    if not pins:
        return
    py, aoc = tree / '.venv/bin/python', tree / f'extracted/{v}/aoc'
    title = g.get('aoc_title') or next(t for t, x in NS2.items() if x['version'] == v)
    source_args = [*ns2_source_args(source), '--title', title]
    log = logs / f'addons-{v}.log'
    run([py, 'scripts/import_dump.py', source, '--list-addons', *source_args], log, cwd=tree)
    held = (last_json(log) or {}).get('addons', {})
    staging, keep = aoc.with_name('aoc-import'), set()
    for index, pack in sorted(held.items()):
        pin = pins.get(index)
        if pin is None or pack['title_id'] != pin['title_id']:
            say(f'2/4 data: add-on content {pack["title_id"]} is not a pack of this version: left out')
        elif dlc_pack_valid(aoc / index, pin):
            keep.add(index)
        elif ns2_import_addon(py, tree, source, source_args, index, pin, aoc, staging, logs / f'addon-{v}-{index}.log'):
            keep.add(index)
    stale = [p for p in aoc.iterdir() if p.name not in keep] if aoc.is_dir() else []
    for p in stale:
        shutil.rmtree(p) if p.is_dir() else p.unlink()
    if stale:   # the Makefile only sees packs that appear, so the old mask goes with the pack
        (tree / 'build/game-data' / v / 'aoc-config.txt').unlink(missing_ok=True)
    lacking = [pins[i]['title_id'] for i in sorted(pins) if pins[i].get('required') and i not in keep]
    if lacking:
        raise BuildError(f'{APPS[v][0]} cannot run without its upgrade pack {", ".join(lacking)}, and {source.name} does not '
                         'hold the verified one: use a game file that contains it')


def ns2_import_addon(py, tree, source, source_args, index, pin, aoc, staging, log):
    """One add-on pack through staging into aoc/<index>; False (and said) when it is not the pinned one."""
    say(f'2/4 data: importing the add-on content {pin["title_id"]} ({pin["size"] / 2**30:.1f} GB)')
    shutil.rmtree(staging, ignore_errors=True)
    try:
        run([py, 'scripts/import_dump.py', source, '--addons', staging, '--only', index, *source_args], log, cwd=tree)
        report = json.loads((staging / index / 'index.json').read_text())
        if report['romfs_sha256'] != pin['sha256'] or report['romfs_size'] != pin['size']:
            say(f'2/4 data: add-on content {pin["title_id"]} is not the verified one '
                f'(SHA-256 {report["romfs_sha256"][:12]}…): the app is built without it')
            return False
        shutil.rmtree(aoc / index, ignore_errors=True)
        aoc.mkdir(parents=True, exist_ok=True)
        (staging / index).rename(aoc / index)
        return True
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def ns2_leave_out(expected):
    """import_dump.py's arguments for the RomFS file this build writes itself (prepare_nro.py add_nrr): the package may hold
    one or not, and the verified image is the one without it."""
    nro = expected.get('nro', {})
    return ['--leave-out', nro['nrr']] if nro.get('nrr_absent') else []


def step_code_ns2(tree, dump, g, env, logs, app=None, mod=None):
    """The dump's ExeFS and RomFS into the work folder (import_dump.py), checked against the verified values, and the code
    rewritten for Apple silicon as for Tears of the Kingdom, the result checked against the verified rewrite. With mod
    (Tears of the Kingdom NS2 and Breath of the Wild NS2), its main-module code patches are merged first, as 1.4.3's
    (merge_mod_exefs): the rewrite of the merged main is then bound by its hash instead."""
    v = g['version']; expected = VERSIONS[v]
    py = tree / '.venv/bin/python'
    exefs, romfs = tree / f'extracted/{v}/exefs', tree / f'extracted/{v}/romfs'
    def imported():
        try:
            index = json.loads((romfs / 'index.json').read_text())
        except (OSError, ValueError):
            return False
        return (index.get('romfs_sha256') == expected['romfs']['sha256'] and (romfs / 'romfs.bin').is_file() and
                (romfs / 'romfs.bin').stat().st_size == expected['romfs']['size'] and
                all((exefs / n).is_file() and sha256(exefs / n) == h for n, h in expected['exefs_sha256'].items()))
    if not imported() and not adopt_game_data(
            tree, app, v, romfs, logs, index=lambda image, digest, source: [
                py, 'scripts/import_dump.py', dump, '--output', tree / f'extracted/{v}', '--update', g['update'],
                *ns2_source_args(dump), *ns2_leave_out(expected), '--adopted-image', source, '--sha256', digest, '--romfs-output', image.parent]):
        say(f'1/4 code: importing the dump (its code and the {expected["romfs"]["size"] / 2**30:.1f} GB of game data; a few minutes)'
            + ('' if romfs_mismatch(romfs, expected) is None else f': {romfs_mismatch(romfs, expected)}'))
        shutil.rmtree(exefs, ignore_errors=True)   # of an import that was stopped after its code: import_dump.py would refuse
        run([py, 'scripts/import_dump.py', dump, '--output', tree / f'extracted/{v}', '--update', g['update'],
             *ns2_source_args(dump), *ns2_leave_out(expected)], logs / f'import_dump-{v}.log', cwd=tree)
    for n, h in expected['exefs_sha256'].items():
        if not (exefs / n).is_file():
            raise BuildError(f'ExeFS {n} is missing from the dump; not the supported version')
        check(f'ExeFS {n}', sha256(exefs / n), h)
    index = json.loads((romfs / 'index.json').read_text())
    check('RomFS', index.get('romfs_sha256'), expected['romfs']['sha256'])
    merged, merged_path = merge_mod_exefs(tree, mod, v, logs) if mod else (None, None)
    if not (tree / f'extracted/{v}/elf/main-inventory.json').exists():
        run([py, 'scripts/prepare_modules.py', exefs, '--output', tree / f'extracted/{v}/elf'], logs / f'prepare_modules-{v}.log', cwd=tree)
    out = tree / f'rewritten/{v}'
    out.mkdir(parents=True, exist_ok=True)
    names = sorted(n.removesuffix('.patched.bin') for n in expected['rewritten_sha256'])
    for name in names:
        modded = merged is not None and name == 'main'
        source = tree / f'extracted/{v}/mod-exefs/main' if modded else exefs / name
        image = out / f'{name}.patched.bin'
        target = merged['rewritten_main_sha256'] if modded else expected['rewritten_sha256'][f'{name}.patched.bin']
        if image.exists() and target and sha256(image) == target:
            continue
        say(f'1/4 code: rewriting {name} for Apple silicon' + (' (the big one: about a minute)' if name == 'main' else ''))
        run([py, 'third_party/d2r/patch_nso.py', source, out, name], logs / f'rewrite_{v}_{name}.log', cwd=tree,
            env=dict(env, DM_RULESET='native', DM_PRIVATE_GATES='0'))
        if modded:   # not the verified retail rewrite any more: the mod's edits are bound by the module's hash
            merged['rewritten_main_sha256'] = sha256(image)
            merged_path.write_text(json.dumps(merged, indent=2) + '\n')
        else:
            check(f'rewritten {name}', sha256(image), target)
    nro = expected.get('nro', {}).get('modules', {})
    if nro:   # the modules main loads through nn::ro (Tears of the Kingdom NS2: its online services library)
        run([py, 'scripts/prepare_nro.py', '--version', v, '--expected', g['folder'] / 'assets' / g['expected']],
            logs / f'prepare_nro-{v}.log', cwd=tree, env=env)
    digests = {f'{n}.patched.bin': sha256(out / f'{n}.patched.bin') for n in names}
    scope = f'hash match with verified {expected["display_version"]} rewrite'
    if merged:
        scope = (f'verified {expected["display_version"]} rewrite, with the main-module patches of {merged["folder"]} '
                 f'merged before it ({merged["patched_main_sha256"][:16]}...); the mod\u2019s bytes are bound by hash')
    report = dict(format=1, status='pass', rom_version=v, scope=scope,
                  module_file_sha256={**{f'extracted/{v}/exefs/{n}': expected['exefs_sha256'][n] for n in names},
                                      **{f'rewritten/{v}/{n}': digests[n] for n in digests},
                                      **{f'rewritten/{v}/nro/{d}.{s}': sha256(out / f'nro/{d}.{s}')
                                         for d in sorted(nro) for s in sorted(nro[d]['rewritten_sha256'])}},
                  **({'mod_exefs': {key: merged[key] for key in
                                    ('folder', 'folder_sha256', 'build_id', 'patches', 'edit_bytes', 'reserved_sites',
                                     'retail_main_sha256', 'patched_main_sha256', 'rewritten_main_sha256',
                                     'rewriter_sha256', 'notes')}} if merged else {}))
    for rel, h in report['module_file_sha256'].items():
        if '/nro/' in rel:
            d, s = rel.rsplit('/', 1)[1].split('.', 1)
            check(f'rewritten NRO {d[:16]} {s}', h, nro[d]['rewritten_sha256'][s])
    path = tree / f'analysis/{v}-port/phase12-validation.json'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(report, indent=2) + '\n')


def step_shaders_ns2(tree, g, logs, *, shader_list=None):
    """The game's shader seed (scripts/prepare_ns2_seed.py: every shader it ships, translated by its own binary for the
    default bind state and for the bind states its shared list names). Needs the game binary, so it runs after make.
    shader_list: another shared list than the work folder's copy (update_runtime.py: the newest from GitHub)."""
    v = g['version']
    if g['depth_mode'] not in ('minus-w', 'zero'):   # docs/ns2-port.md "Offline shader depth mode": never a guess
        raise BuildError(f'{APPS[v][0]}: its NVN depth mode is not recorded yet (NS2 depth_mode): run build/totk-native-{v} '
                         'once with TOTK_DEBUG_LOG=1 and read its "[nvn] 深度模式" line (none before the first frame: minus-w)')
    if not (tree / 'build/spirv-cross/spirv-cross').exists():
        say('3/4 shaders: building SPIRV-Cross with clang')
        build_spirv_cross(tree, logs)
    translator = check_translator(tree, v)
    say('3/4 shaders: finding and translating every shader of the game (a minute or two)')
    list_path = Path(shader_list).resolve() if shader_list else tree.parent / g['folder'].name / 'assets/shader_list.tsv'
    run([tree / '.venv/bin/python', 'scripts/prepare_ns2_seed.py', '--version', v, '--binary', f'build/totk-native-{v}',
         '--depth-mode', g['depth_mode'], '--list', list_path, '--logs', logs,
         '--translator', translator], logs / f'prepare-ns2-seed-{v}.log', cwd=tree)


def record_ns2_device_build(tree, out, g, args):
    """Bind the new NS2 device path to its inputs, exact build sources, options and exported signed-code sections."""
    v = g['version']
    roots = ('runtime', 'ios/Sources', 'ios/tools', 'scripts', 'tools/totk_xlate', 'third_party/d2r',
             'third_party/d2r_gfx/gfx')
    suffixes = {'.c', '.h', '.m', '.S', '.inc', '.py', '.cs', '.csproj', '.cpp', '.patch'}
    sources = [p for root in roots for p in (tree / root).rglob('*') if p.is_file() and p.suffix in suffixes]
    sources += [tree / 'Makefile', tree / 'ios/project.yml', tree / 'ios/project.generated.yml',
                game_device_translator(tree, v), game_translator(tree, v)]
    def rel_source(p):
        return str(p.relative_to(tree)) if p.is_relative_to(tree) else os.path.relpath(p, tree)
    if args.platform == 'macos':
        import plistlib
        app_info = plistlib.loads((out / 'Contents/Info.plist').read_bytes())
        sources = [p for p in sources + [tree / 'build.py', tree / 'tools/build_shader_service.py',
                   tree / 'tools/shader_pins.py', tree / 'tools/totk_xlate/publish_native.sh'] if p.is_file()]
        outputs = [out / 'Contents/MacOS' / g['executable'], out / 'Contents/Info.plist',
                   out / 'Contents/_CodeSignature/CodeResources']
        outputs += list((tree / f'build/game-data/{v}').glob('*'))
        outputs += list((tree / f'rewritten/{v}').glob('*.patched.bin'))
        record = dict(schema=1, game=v, platform='macos', input=g['expected'],
                      options=dict(nvn_depth_mode=g['depth_mode'], cpu_execution='static-arm64-native',
                                   shader_chain=g['shader_chain'],
                                   mac_game_data='library' if app_info.get('MNGGameDataFolder') else 'app',
                                   game_data_folder=app_info.get('MNGGameDataFolder')),
                      build_app_sha256=sha256(Path(__file__)),
                      source_sha256={rel_source(p): sha256(p) for p in sorted(set(sources))},
                      output_sha256={str(p): sha256(p) for p in sorted(outputs) if p.is_file()})
        out.with_name(out.stem + '-build-record.json').write_text(json.dumps(record, indent=2) + '\n')
        return
    seed = tree / f'build/shader-seed/{v}/seed-manifest.json'
    outputs = [p for p in out.rglob('*') if p.is_file()] if out.is_dir() else [out]
    outputs += [p for p in (tree / 'ios/Gen/modules').glob('*.bin')]
    outputs += [tree / 'ios/Gen/ios_embed.h', seed]
    device_seed = out.with_name(out.stem + '-shader-seed') if args.ios_game_data == 'documents' else tree / 'ios/Gen/totk/shader-seed'
    outputs += [p for p in device_seed.iterdir() if p.is_file()]
    record = dict(schema=1, game=v, platform=args.platform, input=VERSIONS.get(v) or g['expected'],
                  options=dict(ios_game_data=args.ios_game_data, device_gpu=args.device_gpu or ['auto'],
                               nvn_depth_mode=g['depth_mode']),
                  build_app_sha256=sha256(Path(__file__)),
                  source_sha256={rel_source(p): sha256(p) for p in sorted(sources) if p.is_file()},
                  output_sha256={str(p): sha256(p) for p in sorted(set(outputs))})
    icon_spec, icon = g['folder'] / 'assets/app-icon-original.json', tree / 'build/AppIcon.icns'
    if icon.is_file():
        if icon_spec.is_file() and (tree / 'build/AppIcon.source.json').is_file():   # drawn on this Mac
            record['app_icon'] = dict(original=json.loads(icon_spec.read_text()), source_spec_sha256=sha256(icon_spec),
                                      icns_sha256=sha256(icon))
        else:   # the game's own, out of the .nup's package table (icon TLV)
            record['app_icon'] = dict(source='the .nup icon TLV', icns_sha256=sha256(icon))
    out.with_name(out.stem + '-build-record.json').write_text(json.dumps(record, indent=2) + '\n')


def ns2_shared_fonts(fonts, shared_fonts=None, make=None):
    """The six shared fonts of a Switch 2 game's work folder (a dump holds none): the given folder (--shared-fonts), else
    the valid ones already there, else the open-source stand-ins of tools/deps/open_fonts.py (make stands in for it in the
    tests), as Ocarina of Time does (games/oot/build.py prepare_fonts; user 2026-11-16: "一样处理"). In this Mac's 18 Bananza
    and 4 Pokopia game logs the game never called nn::pl's font functions (games/totk/runtime/shared_font.c loads them at
    the first call and logs "shared fonts loaded"). Returns which fonts it used."""
    if shared_fonts:
        copy_shared_fonts(shared_fonts, fonts)
        used = f'the given folder {shared_fonts}'
    elif fonts_valid(fonts):
        used = f'kept in the work folder ({fonts})'
    else:
        if make is None:
            from tools.deps.open_fonts import open_fonts as make
        made = Path(make())
        validate_fonts(made)
        if fonts.exists():
            shutil.rmtree(fonts)
        shutil.copytree(made, fonts)
        used = (f'none given: open-source Noto fonts (SIL OFL 1.1) from {made}; --shared-fonts <the shared-fonts folder of '
                'a Tears of the Kingdom or Breath of the Wild build> uses those instead')
    validate_fonts(fonts)
    say(f'shared fonts: {used}')
    return used


def main_ns2(args, dump):
    """A Mac app of a Switch 2 game from its dump folder (no keys: the dump holds the decrypted ExeFS and RomFS)."""
    cheats = getattr(args, 'cheats', None)
    if args.platform == 'visionos':
        raise BuildError('Switch 2 games currently support macOS and iOS')
    device_app = args.platform == 'ios'
    if args.update or args.dlc:
        raise BuildError('a Switch 2 dump folder holds its update itself: leave out --update and --dlc')
    title = ns2_source_title(dump)
    if title == '0400486024DEC000':
        return build_oot(args, dump)        # --mod: Ocarina of Time merges a mod's code patches (games/oot/build.py)
    if args.mod and NS2.get(title or '', {}).get('version') not in ('tk2', 'bw2'):   # tk2, bw2: merged below, as 1.4.3's (merge_mod_exefs)
        raise BuildError('--mod (code patches) is for Tears of the Kingdom, Breath of the Wild and Ocarina of Time; leave it out for this game')
    if args.install_mod_romfs and NS2.get(title or '', {}).get('version') != 'tk2':
        raise BuildError('--install-mod-romfs is for Tears of the Kingdom (1.4.3 and Nintendo Switch 2 Edition): put '
                         'another Switch 2 game\'s data mods on the Mods page of MNG Launcher')
    if title == '04007EF01F8AE000':
        return build_fefw(args, dump)
    g = NS2.get(title or '')
    if not g:
        raise BuildError(f'{dump}: not a supported Switch 2 dump (title {title or "unknown"}); supported: '
                         + ', '.join(f'{APPS[x["version"]][0]} ({t}, update {x["update"]})' for t, x in NS2.items()))
    validate_player_cheats_target(cheats, g['version'], g['version'], args.platform)
    if dump.is_dir() and not ns2_holds_update(dump, g['update']):
        held = ', '.join(p.name for p in sorted((dump / 'updates').glob('*'))) or 'no updates/'
        raise BuildError(f'{dump}: needs updates/{g["update"]} ({VERSIONS[g["version"]]["display_version"]}); this dump has {held}')
    v = g['version']; app_name, bundle_id, executable = APPS[v]
    mod = args.mod.expanduser().resolve() if args.mod else None
    if mod and not ((mod / 'exefs').is_dir() or (mod / 'romfs').is_dir()):
        raise BuildError(f'--mod expects a mod folder prepared before the build (its files under exefs/ and/or romfs/): '
                         f'{mod} has neither. See docs/mods.md.')
    if args.install_mod_romfs and not mod:
        raise BuildError('--install-mod-romfs fills the player\'s mod folder from a mod\'s romfs/, so it needs --mod '
                         '<mod folder>; nothing was written')
    if args.install_mod_romfs and not (mod / 'romfs').is_dir():
        raise BuildError(f'--install-mod-romfs installs {mod.name}/romfs into the player\'s mod folder, and this mod has '
                         f'none; leave the flag out to merge its code patches only')
    if args.install_mod_romfs and device_app:
        raise BuildError('an iPhone / iPad / Vision Pro build loads no player mod folder, so --install-mod-romfs has nothing to fill: '
                         'build the Mac app (leave out --platform ios) to install a mod\'s RomFS')
    out = args.out.expanduser().resolve() if args.out else dump.parent / f'{app_name}.{"ipa" if device_app else "app"}'
    work, why = (args.work.expanduser().resolve(), 'given with --work') if args.work else default_work(out, v)
    if out.suffix.lower() not in (('.app', '.ipa') if device_app else ('.app',)):
        raise BuildError('the output must end in .app' + (' or .ipa' if device_app else '') + f': {out}')
    shared_fonts = args.shared_fonts.expanduser().resolve() if args.shared_fonts else None
    check_folders(work, None if device_app else out)
    if not device_app:
        check_memory(v)
    py = prerequisites(args)
    logs = work / 'logs'
    env = dict(os.environ, PATH=os.pathsep.join(TOOL_PATHS + [os.environ.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin')]))
    t0 = time.time()
    tree = prepare_work(work, py, logs)
    say(f'{app_name} {VERSIONS[v]["display_version"]} from {dump}; work folder {work} ({why})')
    if mod and args.install_mod_romfs:      # said before the long steps, so a mistake can still be stopped with Ctrl-C
        say(f'--install-mod-romfs: the player\'s mod folder for {v} ({mod_folder.mods_folder(v)}) will be REPLACED by '
            f'{mod.name}/romfs (and its manifest.tsv) when the build ends; what it holds now is moved next to it as '
            f'<folder>.backup-<date>-<time>, not deleted. Without the flag the build leaves the folder alone.')
    ns2_shared_fonts(tree / 'extracted/firmware/shared-fonts', shared_fonts)
    step_aoc_ns2(tree, dump, g, logs)   # before the code: Breath of the Wild NS2's online library is in a pack (prepare_nro.py)
    step_code_ns2(tree, dump, g, env, logs, app=out if out.suffix == '.app' else None,
                  mod=mod if mod and (mod / 'exefs').is_dir() else None)
    if cheats:
        select_player_cheats(cheats, main_build_id(tree / f'extracted/{v}/exefs/main'))
    sizes = NS2_OUTPUT_OVERLAYS.get(v, ())
    if v == 'tk2':   # native 5K as on 1.4.3 (tk2_canvas.h): with --native-5k, or by default on 32 GB-plus Macs
        remove_large_output_overlays(tree, v)   # an earlier build's 5K overlay would still be read without the option
        if native_5k_enabled(args.platform, v, args.native_5k):
            sizes += ('5120x2880',)
        say('native 5K: ' + ('on (a 5120x2880 canvas)' if '5120x2880' in sizes else 'off')
            + (' (automatic with 32 GB or more; --native-5k / --no-native-5k decide)' if args.native_5k is None else ''))
    elif args.native_5k and v != 'bw2':   # Breath of the Wild NS2's heaps are in its code: step_app leaves a mark
        raise BuildError(f'--native-5k is not available for {app_name}')
    heapdef = mod_heapdef(mod, v) if v == 'tk2' else None
    if device_app:
        if args.native_5k:
            raise BuildError('--native-5k is for macOS only')
        sizes = ios_ns2_output_overlays(sizes)   # iOS skips macOS 4K/5K overlays while keeping DKB 2560x1440
    for size in sizes:
        run([py, 'scripts/make_output_res_overlay.py', size, '--version', v,
             *(['--heapdef', str(heapdef)] if heapdef else [])],
            logs / f'output_res_overlay-{v}-{size}.log', cwd=tree, env=env)
    if v in NS2_ROMFS_PATCHES:
        say('2/4 data: RomFS overlays (quick-menu capture timing, game-over retry)')
        run([py, 'scripts/make_romfs_patches.py', '--version', v],
            logs / f'romfs_patches-{v}.log', cwd=tree, env=env)
    if mod:
        check_mod_overlays(tree, mod, v)
    # A .nup carries its game's own icon in its package table's meta block (TLV ICON, a JPEG, the picture a card image's
    # control NCA holds), so a Switch 2 game built from one takes that icon, as the Switch 1 app takes the control data's.
    # A dump folder has no Control data: an original icon, the game's name on its colours, never Nintendo's image (user
    # 2026-12-01: "开源部分 不要有侵权资源", "生成原创图标").
    icon, receipt = tree / 'build/AppIcon.icns', tree / 'build/AppIcon.source.json'
    from_nup = False
    if dump.is_file() and dump.suffix.lower() == '.nup':
        # the work tree's Python: extract_app_icon imports extract_exefs, which needs cryptography (only in the venv)
        try:   # optional, as the drawn icon: an icon that cannot be read only costs the icon
            run([tree / '.venv/bin/python', 'scripts/extract_app_icon.py', str(dump), '--nup-lib', REPO / 'games/oot/third_party/nup',
                 '--output', 'build/AppIcon.icns'], logs / 'app_icon.log', cwd=tree, env=env)
            receipt.unlink(missing_ok=True)   # no longer the drawn one: its receipt would describe another icon
            from_nup = True
        except BuildError as e:
            say(f'   no app icon in {dump.name}, the app gets an original one ({str(e).splitlines()[0]})')
    if not from_nup and (not icon.is_file() or not receipt.is_file()):
        icon_spec = g['folder'] / 'assets/app-icon-original.json'
        if icon_spec.is_file():
            try:   # optional, as above: an icon that cannot be drawn only costs the icon
                run([tree / '.venv/bin/python', 'scripts/extract_app_icon.py', '--original', icon_spec, '--output', 'build/AppIcon.icns'],
                    logs / 'app_icon.log', cwd=tree, env=env)
            except BuildError as e:
                say(f'   no app icon, the app gets the default one ({str(e).splitlines()[0]})')
    say('2/4 data and 4/4 binary: building the game binary, its tables and the launcher')
    step_binary(tree, None, None, {**env, 'SHADER_LIST': f'../{g["folder"].name}/assets/shader_list.tsv'}, logs, version=v)
    step_shaders_ns2(tree, g, logs)
    if device_app:
        build_device_translator(tree, logs, v)
        run([py, 'ios/tools/build_ipa.py', '--tree', tree, '--out', out, '--version', v,
             '--logs', logs, '--app-name', executable, '--bundle-id', bundle_id,
             *(['--image-outside'] if args.ios_game_data == 'documents' else []),
             *[x for gpu in args.device_gpu or [] for x in ('--device-gpu', gpu)]], logs / 'build-ipa.log', cwd=tree, env=env)
        say_device_pipelines(logs)
        record_ns2_device_build(tree, out, g, args)
        if mod:
            say('4/4 app: an iPhone / iPad / Vision Pro build loads no player mod folder, so --mod merged its code patches only')
        say(f'done in {(time.time() - t0) / 60:.0f} min: {out}; unsigned, install with ios/tools/install_device.py')
        return
    step_shader_libs(tree, logs, version=v)
    replaced = step_app(tree, out, logs, version=v, game=v, game_data=args.mac_game_data or 'app', native_5k=args.native_5k if v in ('tk2', 'bw2') else None)
    check_installed(out, logs, replaced, '4/4 app: ')
    step_warm_metal(tree, out, logs)
    if mod and v == 'bw2':
        if (mod / 'romfs').is_dir():
            say(f'4/4 app: {mod.name}/romfs was not installed (a build leaves the player\'s mod folder alone): copy Switch 1 '
                f'base RomFS mods (conorig:) into ~/Library/Application Support/MacNativeGames/{executable}/mods/{v} with '
                'manifest.tsv (docs/mods.md; Upgrade Pack aocup: / AOC 3 files have no runtime overlay yet)')
    elif mod and args.install_mod_romfs:
        install_mod_romfs(mod, tree, v, out, py, logs)   # --install-mod-romfs: <data>/mods/<version> + its manifest
    elif mod:
        say_mod_copy_steps(mod, tree, v, out)            # the folder is the player's: only say how to fill it
    install_player_cheats(cheats, tree / f'extracted/{v}/exefs/main', v)
    say(f'done in {(time.time() - t0) / 60:.0f} min: {out}')
    say(f'Open it from Finder. Saves, the shader cache and the log go to ~/Library/Application Support/MacNativeGames/{executable} '
        f'and ~/Library/Logs/MacNativeGames/. Experimental: docs/ns2-port.md says what works.')


# ---- Breath of the Wild (games/botw) ----
def identify_game(tree, game, keys, logs):
    """'totk' or 'botw' from the title IDs of the NCAs in the game file (scripts/identify_game.py); the name is not used."""
    log = logs / 'identify-game.log'
    run([tree / '.venv/bin/python', 'scripts/identify_game.py', game, '--keys', keys], log, cwd=tree, quiet=False)
    report = last_json(log)
    if not report:
        raise BuildError(f'could not read the game file (see {log})')
    found = sorted({TITLES[t] for t in report['titles'] if t in TITLES})
    if not found:
        for title_id in ticket_title_ids(game):
            application, kind = title_kind(title_id)
            if kind == 'dlc' and application in TITLES:
                raise BuildError(f'{game.name} is {APPS[TITLES[application]][0]} add-on content (DLC), not the game' +
                                 (': pass the base NSP as the game file with --update <update.nsp>, and this file with --dlc'
                                  if TITLES[application] == 'botw' else ', which this build does not support'))
    if len(found) != 1:
        raise BuildError(f'the game file holds {report["titles"]}: expected Tears of the Kingdom (0100F2C0115B6000) or '
                         f'Breath of the Wild (01007EF00011E000)')
    return found[0]


# Ticket body offsets by signature type, as common_tickets in games/totk/scripts/extract_exefs.py (little-endian type:
# RSA-4096, RSA-2048, ECDSA with SHA-1 at 0x10000-0x10002, the same three with SHA-256 at 0x10003-0x10005). Only the rights ID is read here, never the title key.
TICKET_BODIES = {0x10000: 0x240, 0x10001: 0x140, 0x10002: 0x80, 0x10003: 0x240, 0x10004: 0x140, 0x10005: 0x80}


def ticket_title_ids(path):
    """The title IDs (16 hex digits, uppercase) in the rights IDs of the .tik files of a PFS0 package; [] for an XCI,
    a package without tickets and a file that is not readable as PFS0."""
    ids = []
    try:
        with path.open('rb') as f:
            head = f.read(16)
            if len(head) < 16 or head[:4] != b'PFS0':
                return []
            count, strings_size = struct.unpack_from('<II', head, 4)
            table = f.read(count * 24)
            strings = f.read(strings_size)
            if len(table) < count * 24 or len(strings) < strings_size:
                return []
            data_start = 16 + count * 24 + strings_size
            for i in range(count):
                offset, size, name_at, _ = struct.unpack_from('<QQII', table, i * 24)
                name = strings[name_at:strings.find(b'\0', name_at)] if name_at < len(strings) else b''
                if not name.lower().endswith(b'.tik') or size < 4:
                    continue
                f.seek(data_start + offset)
                sig = f.read(4)
                body = TICKET_BODIES.get(struct.unpack('<I', sig)[0]) if len(sig) == 4 else None
                if body is None or size < body + 0x168:
                    continue
                f.seek(data_start + offset + body + 0x160)
                rights = f.read(8)
                if len(rights) == 8:
                    ids.append(rights.hex().upper())
    except (OSError, struct.error):
        return []
    return ids


def title_kind(title_id):
    """(application ID, 'base' | 'update' | 'dlc') of a title ID: base ends in 000, update in 800, DLC is the rest
    and belongs to the application 0x1000 below its 4096-title block."""
    value = int(title_id, 16)
    low = value & 0xFFF
    if low == 0x000:
        return f'{value:016X}', 'base'
    if low == 0x800:
        return f'{value & ~0xFFF:016X}', 'update'
    return f'{(value & ~0xFFF) - 0x1000:016X}', 'dlc'


def check_package(path, game, role):
    """Stop early when a ticketed package is of the other game or of another kind than its role ('base' or 'update').
    An XCI, a rights-free package and a title of no known game pass: the NCA checks of the extraction scripts follow."""
    flags = {'base': 'the game file', 'update': '--update', 'dlc': '--dlc'}   # where each kind belongs on the command line
    for title_id in ticket_title_ids(path):
        application, kind = title_kind(title_id)
        owner = TITLES.get(application)
        if owner is None:
            continue
        if owner != game:
            raise BuildError(f'{path.name} is {APPS[owner][0]} ({kind}), but this build is for {APPS[game][0]}: use the files of one game')
        if kind != role:
            raise BuildError(f'{path.name} is {APPS[game][0]} {kind} content, not the {role}: pass it as {flags[kind]}')


def check_dlc(paths, expected):
    """Stop early when a --dlc package is not an add-on pack this version pins, or when two files are the same pack."""
    pins = {pack['title_id']: i for i, pack in expected['aoc'].items()}
    owner = {}
    for path in paths:
        check_package(path, 'botw', 'dlc')
        for title_id in ticket_title_ids(path):
            if title_id not in pins:
                raise BuildError(f'{path.name} is add-on content {title_id}, but the packs of this version are {", ".join(pins)}')
            if owner.setdefault(title_id, path) != path:
                raise BuildError(f'{owner[title_id].name} and {path.name} are the same DLC pack ({title_id}): pass one of them')


def dlc_pack_valid(folder, pin):
    try:
        report = json.loads((folder / 'index.json').read_text())
        return (isinstance(report, dict) and report.get('status') == 'pass' and report['romfs_sha256'] == pin['sha256']
                and (folder / 'runtime-index.bin').is_file() and (folder / 'romfs.bin').stat().st_size == pin['size'])
    except (OSError, ValueError, KeyError):
        return False


def step_dlc_botw(tree, botw, dlc, keys, logs, pins, aoc):
    """Add-on content of a base game with its separate 1.6.0 or 1.9.0 update: import each --dlc NSP (games/botw/scripts/extract_dlc.py) into aoc/<index> and check it against its
    pin. A valid pack from an earlier run is reused; a pack that is not given this time is removed, so the app holds the given
    packs only (the runtime takes the packs it finds: AOC_PRESENT_MASK)."""
    titles = {pack['title_id']: i for i, pack in pins.items()}
    staging = aoc.with_name('aoc-import')
    keep = set()
    for nsp in dlc:
        index = next((titles[t] for t in ticket_title_ids(nsp) if t in titles), None)
        if index is not None and dlc_pack_valid(aoc / index, pins[index]):
            keep.add(index)
            continue
        say(f'2/4 data: importing the add-on content {nsp.name}')
        shutil.rmtree(staging, ignore_errors=True)
        try:
            run([tree / '.venv/bin/python', botw / 'scripts/extract_dlc.py', nsp, '--keys', keys, '--output', staging], logs / f'botw-dlc-{nsp.stem}.log', cwd=tree)
            (pack,) = list(staging.iterdir())
            report = json.loads((pack / 'index.json').read_text())
            index = str(report['index'])
            check(f'add-on content {index}', report['romfs_sha256'], pins[index]['sha256'])
            if report['romfs_size'] != pins[index]['size']:
                raise BuildError(f'add-on content {index}: size {report["romfs_size"]} is not the expected {pins[index]["size"]}')
            shutil.rmtree(aoc / index, ignore_errors=True)
            aoc.mkdir(parents=True, exist_ok=True)
            pack.rename(aoc / index)
        finally:
            shutil.rmtree(staging, ignore_errors=True)
        keep.add(index)
    stale = [p for p in aoc.iterdir() if p.name not in keep] if aoc.is_dir() else []
    if stale:
        say(f'2/4 data: removing the add-on content not given with --dlc this time ({", ".join(sorted(p.name for p in stale))})')
    for p in stale:
        shutil.rmtree(p) if p.is_dir() else p.unlink()
    if stale:   # the Makefile only sees packs that appear, so the old mask goes with the pack
        (tree / 'build/game-data' / aoc.parent.name / 'aoc-config.txt').unlink(missing_ok=True)


def step_code_botw(tree, botw, game, keys, env, logs, *, version='botw160', mod=None):
    """The ExeFS of the card image or of the separate 1.6.0 or 1.9.0 update given as game (games/botw/scripts/extract_exefs.py
    reads the update's Program NCA, the one with a BKTR section), the three modules rewritten with the same rewriter as Tears of the Kingdom (it learnt
    this game's jump tables), each file checked against expected-v<version>.json. With a mod (1.9.0 or 1.6.0), its main-module
    code patches are merged into a copy of the verified main first (merge_mod_exefs) and that copy is what main is rewritten from."""
    expected = VERSIONS[version]
    py = tree / '.venv/bin/python'
    exefs = tree / f'extracted/{version}/exefs'
    want = expected['exefs_sha256']
    manifest = exefs.parent / 'extraction-manifest.json'
    if not source_matches(manifest, game) or not all((exefs / n).is_file() and sha256(exefs / n) == h for n, h in want.items()):
        say(f'1/4 code: extracting the {expected["display_version"]} ExeFS from the game file')
        if exefs.exists():
            shutil.rmtree(exefs)
        run([py, botw / 'scripts/extract_exefs.py', game, '--keys', keys, '--output', exefs], logs / f'extract_exefs-{version}.log', cwd=tree)
    for n, h in want.items():
        if not (exefs / n).is_file():
            raise BuildError(f'ExeFS {n} is missing; not Breath of the Wild {expected["display_version"]}')
        check(f'ExeFS {n}', sha256(exefs / n), h)
    merged, merged_path = merge_mod_exefs(tree, mod, version, logs) if mod else (None, None)
    if not (tree / f'extracted/{version}/elf/main-inventory.json').exists():
        run([py, 'scripts/prepare_modules.py', exefs, '--output', tree / f'extracted/{version}/elf'], logs / f'prepare_modules-{version}.log', cwd=tree)
    out = tree / f'rewritten/{version}'
    out.mkdir(parents=True, exist_ok=True)
    for name in ('sdk', 'subsdk0', 'main'):
        image, h = out / f'{name}.patched.bin', expected['rewritten_sha256'][f'{name}.patched.bin']
        modded = merged is not None and name == 'main'
        if modded:      # the rewrite of the merged module is bound by its own hash (step_code does the same for Tears of the Kingdom)
            h = merged['rewritten_main_sha256']
        if image.exists() and h and sha256(image) == h:
            continue
        say(f'1/4 code: rewriting {name} for Apple silicon' + (' (the big one: about a minute)' if name == 'main' else ''))
        run([py, 'third_party/d2r/patch_nso.py', tree / f'extracted/{version}/mod-exefs/main' if modded else exefs / name, out, name],
            logs / f'rewrite_{version}_{name}.log', cwd=tree, env=dict(env, DM_RULESET='native', DM_PRIVATE_GATES='0'))
        if modded:
            merged['rewritten_main_sha256'] = sha256(image)
            merged_path.write_text(json.dumps(merged, indent=2) + '\n')
        else:
            check(f'rewritten {name}', sha256(image), h)
    # scripts/prepare_runtime.py binds the loader to these images (verify_rewrites.py --version <version> re-runs the site-by-site check)
    scope = f'hash match with verified {expected["display_version"]} rewrite'
    digests = {n: sha256(out / f'{n}.patched.bin') if merged and n == 'main' else expected['rewritten_sha256'][f'{n}.patched.bin']
               for n in ('main', 'sdk', 'subsdk0')}
    if merged:
        scope = (f'verified {expected["display_version"]} rewrite, with the main-module patches of {merged["folder"]} '
                 f'merged before it ({merged["patched_main_sha256"][:16]}...); the mod\u2019s bytes are bound by hash')
    report = dict(format=1, status='pass', rom_version=version, scope=scope,
                  module_file_sha256={**{f'extracted/{version}/exefs/{n}': want[n] for n in ('main', 'sdk', 'subsdk0')},
                                      **{f'rewritten/{version}/{n}.patched.bin': digests[n] for n in digests}},
                  **({'mod_exefs': {key: merged[key] for key in
                                    ('folder', 'folder_sha256', 'build_id', 'patches', 'edit_bytes', 'reserved_sites',
                                     'retail_main_sha256', 'patched_main_sha256', 'rewritten_main_sha256',
                                     'rewriter_sha256', 'notes')}} if merged else {}))
    report_path = tree / f'analysis/{version}-port/phase12-validation.json'
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2) + '\n')


def step_data_botw(tree, botw, game, keys, logs, *, version='botw160', update=None, dlc=(), firmware=None, shared_fonts=None, app=None):
    """The base + update RomFS merged from the card image, or from a base game and its separate 1.6.0 or 1.9.0 update
    (games/botw/scripts/extract_romfs.py, hactool BKTR); the add-on content: the card image's volumes (extract_aoc_romfs.py),
    or with a separate 1.6.0 or 1.9.0 update the packs of the --dlc NSPs (extract_dlc.py; none is needed); and the shared fonts: neither the card's system update
    partition nor an NSP holds them, so they come from --shared-fonts, from --firmware or from a previous build in
    the work folder."""
    expected = VERSIONS[version]
    py = tree / '.venv/bin/python'
    folder = tree / f'extracted/{version}/romfs'
    index = folder / 'index.json'
    why = romfs_mismatch(folder, expected, need_pass=True)
    hactool = None
    if why and not adopt_game_data(tree, app, version, folder, logs):
        hactool = build_hactool(tree, logs)
        if folder.exists():
            shutil.rmtree(folder)
        say(f'2/4 data: merging the base RomFS with the {expected["display_version"]} update and verifying all IVFC levels (15 GB, about 5 minutes): {why}')
        run([py, botw / 'scripts/extract_romfs.py', game, *(['--update', update] if update else []), '--keys', keys, '--hactool', hactool, '--output', folder], logs / 'botw-romfs.log', cwd=tree)
        report = json.loads(index.read_text())
        check(f'{expected["display_version"]} RomFS', report['romfs_sha256'], expected['romfs']['sha256'])
        check(f'{expected["display_version"]} RomFS size', report['romfs_size'], expected['romfs']['size'])
    aoc = tree / f'extracted/{version}/aoc'
    if update:   # a separate update: add-on content comes from the --dlc NSPs, and only from them (cached card packs go)
        step_dlc_botw(tree, botw, dlc, keys, logs, expected['aoc'], aoc)
    else:
        aoc_valid = True
        for i, want in expected['aoc'].items():
            try:
                report = json.loads((aoc / i / 'index.json').read_text())
                aoc_valid = aoc_valid and report.get('status') == 'pass' and report['romfs_sha256'] == want['sha256'] and \
                    (aoc / i / 'romfs.bin').stat().st_size == want['size']
            except (OSError, ValueError, KeyError):
                aoc_valid = False
        if not aoc_valid:
            hactool = hactool or build_hactool(tree, logs)
            if aoc.exists():
                shutil.rmtree(aoc)
            say('2/4 data: extracting the add-on content the game file holds (the expansion pass, 1.4 GB)')
            run([py, botw / 'scripts/extract_aoc_romfs.py', game, '--keys', keys, '--hactool', hactool, '--output', aoc,
                 '--expected', botw / 'assets/expected-v1.6.0.json'], logs / 'botw-aoc.log', cwd=tree)
            held = [i for i in expected['aoc'] if (aoc / i / 'index.json').is_file()]
            for i in held:
                report = json.loads((aoc / i / 'index.json').read_text())
                check(f'add-on content {i}', report['romfs_sha256'], expected['aoc'][i]['sha256'])
            lacking = [pin['title_id'] for i, pin in expected['aoc'].items() if i not in held]
            if lacking:   # the game runs without them, as from a base game with its separate update and no --dlc
                say(f'2/4 data: the game file does not hold the add-on content {", ".join(lacking)}'
                    + ('' if dlc and not held else ': the app is built without it'))
                # the Makefile only sees packs that appear, so an earlier build's mask goes with its packs
                (tree / f'build/game-data/{version}/aoc-config.txt').unlink(missing_ok=True)
            if dlc and not held:
                step_dlc_botw(tree, botw, dlc, keys, logs, expected['aoc'], aoc)
    fonts = tree / 'extracted/firmware/shared-fonts'
    if not fonts_valid(fonts):
        if shared_fonts:
            report = font_report(shared_fonts)
            if shared_fonts.resolve() != fonts.resolve():
                if fonts.exists():
                    shutil.rmtree(fonts)
                fonts.mkdir(parents=True)
                for f in report['fonts']:
                    name = f"{f['type']}-{f['name']}.bfttf"
                    shutil.copy2(shared_fonts / name, fonts / name)
            (fonts / 'manifest.json').write_text(json.dumps(report, indent=2) + '\n')
        elif firmware:
            say('2/4 data: extracting the system shared fonts from the firmware')
            if fonts.exists():
                shutil.rmtree(fonts)
            run([py, 'scripts/extract_shared_fonts.py', '--keys', keys, '--firmware', firmware, '--output', fonts],
                logs / 'shared_fonts.log', cwd=tree)
        else:
            raise BuildError('Breath of the Wild needs --firmware <unpacked firmware NCA directory> or --shared-fonts <folder with '
                             'the six verified .bfttf files> (a Tears of the Kingdom build extracts them into its work folder, '
                             'extracted/firmware/shared-fonts); this card has no system update partition to take them from')
        validate_fonts(fonts)


def step_shaders_botw(tree, botw, logs, *, version='botw160', shader_list=None):
    """SPIRV-Cross and the translator as for Tears of the Kingdom; the startup seed from this game's archives and its
    shared shader list (games/botw/scripts/prepare_shader_seed.py, games/botw/assets/shader_list.tsv, or shader_list:
    shader_update.py's download)."""
    if not (tree / 'build/spirv-cross/spirv-cross').exists():
        say('3/4 shaders: building SPIRV-Cross with clang')
        build_spirv_cross(tree, logs)
    translator = tree / 'prebuilt/macos-arm64/totk_xlate'
    want = (translator.parent / 'totk_xlate.sha256').read_text().split()[0]
    if not translator.is_file() or sha256(translator) != want:
        raise BuildError(f'{translator}: not the shader translator this repository ships (its SHA-256 differs from '
                         f'totk_xlate.sha256); check it out again, or rebuild it with games/totk/tools/totk_xlate/publish_native.sh')
    seed = tree / f'build/shader-seed/{version}'
    say('3/4 shaders: preparing the startup shaders from the game data and the shared shader list (a few minutes)')
    run([tree / '.venv/bin/python', botw / 'scripts/prepare_shader_seed.py', '--romfs', tree / f'extracted/{version}/romfs',
         '--output', seed, '--translator', translator, '--spirv-cross', tree / 'build/spirv-cross/spirv-cross',
         '--version', version, '--modules', tree / f'rewritten/{version}', '--shader-list', shader_list or BOTW_LIST],
        logs / 'prepare-shader-seed-botw.log', cwd=tree)


def mac_game_data(args, device_app):
    """--mac-game-data and --mac-game-data-folder: 'app' or 'library', and the folder the image goes in (None: the default,
    library_game_data). Naming the folder is enough for 'library'."""
    folder = args.mac_game_data_folder.expanduser().resolve() if args.mac_game_data_folder else None
    mode = 'library' if folder else args.mac_game_data
    if mode != 'app' and device_app:
        raise BuildError('--mac-game-data is for the Mac app; an iPhone / iPad build keeps its game data outside the app with '
                         '--ios-game-data documents')
    if folder and not (folder.is_dir() or folder.parent.is_dir()):
        raise BuildError(f'--mac-game-data-folder {folder}: neither it nor the folder it would be made in is there '
                         f'(a disk that is not connected?)')
    return mode, folder


def parse_args(argv):
    ap = argparse.ArgumentParser(description='Build a native Mac app or unsigned iPhone/iPad IPA from TOTK base 1.0.0 (XCI/NSP), optionally with the separate 1.2.1 or 1.4.3 update; or a Mac app from Breath of the Wild: a combined 1.6.0 card image, or a base NSP with its separate 1.6.0 or 1.9.0 update NSP and optional add-on content NSPs (--dlc).',
                                 epilog='example: python3 build_app.py ~/Games/totk.xci -k ~/keys/prod.keys')
    ap.add_argument('game', type=Path, help='the game file (.xci or .nsp), base game 1.0.0 (Breath of the Wild: the 1.6.0 card image, or the base NSP with --update); '
                    'or a Switch 2 dump folder (base/, updates/<version>/ with exefs/ and romfs/: Pokemon Pokopia 2.0.1)')
    ap.add_argument('--update', type=Path, help='separate supported cumulative update NSP/NSZ; outputs the same single app (Breath of the Wild: the 1.9.0 update NSP, not for a card image)')
    ap.add_argument('--dlc', type=Path, action='append', metavar='DLC.nsp', help='Breath of the Wild with a separate 1.6.0 or 1.9.0 --update: an add-on content (DLC) NSP; repeat for the second pack (01007EF00011F001, 01007EF00011F002); each is optional, and a pack left out is not in the app; such a build takes its packs from --dlc only, also when the game file is a card image')
    ap.add_argument('--platform', choices=('macos','ios','visionos'), default='macos', help='build a macOS app (default), unsigned iPhone/iPad IPA, or native Vision Pro IPA')
    ap.add_argument('--ios-game-data', choices=('app', 'documents'), default='app',
                    help='iOS: carry the 17 GB RomFS image in the IPA (default), or leave it out for the app\'s Documents/GameData '
                         '(ios/tools/install_device.py --game-data copies it there once; later builds install in minutes)')
    ap.add_argument('--device-gpu', action='append', metavar='ARCH',
                    help='iOS: compile the pipeline archive on this Mac for this GPU (applegpu_g14p for an iPhone 14; repeat for '
                         'more; none: no archive). Default: the GPUs of the iPhones / iPads on the cable. The first start then '
                         'needs no fill before the title (about 10 minutes on an iPhone 14); the app is about 430 MB larger per GPU')
    ap.add_argument('--mac-game-data', choices=('app', 'library'), default='app',
                    help='Mac: carry the 16 GB RomFS image in the app (default), or keep it in ~/Library/Application Support/'
                         'MacNativeGames/<TOTK|BotW>/GameData/<version>, put there once (the app is then a few hundred MB, '
                         'and copies to another Mac without it)')
    ap.add_argument('--mac-game-data-folder', type=Path, metavar='FOLDER',
                    help='Mac: keep the RomFS image in FOLDER/<version> instead (implies --mac-game-data library), for example '
                         'on another disk; the app remembers the folder, and the launcher falls back to the default one '
                         '(on another Mac, say) when FOLDER has no complete image')
    ap.add_argument('-k', '--keys', type=Path, help='your prod.keys (an XCI or NSP; a Switch 2 dump folder needs none)')
    ap.add_argument('-o', '--out', type=Path, help='the app or IPA to write (default depends on --platform; next to the game file)')
    ap.add_argument('--work', type=Path, help='work folder (default: the one the app at -o records, else '
                    '<the folder above the apps folder>/MacNativeGames-work/<game>; docs/install.md, Folders)')
    ap.add_argument('--mod', type=Path, metavar='FOLDER',
                    help='a mod folder prepared before the build: its exefs/ IPS / IPS32 / pchtxt patches for the main '
                         'module are merged into the code before it is rewritten (its romfs/ goes in with '
                         '--install-mod-romfs; docs/mods.md)')
    ap.add_argument('--cheats', type=Path, metavar='FILE_OR_FOLDER',
                    help='Mac, supported Zelda builds: install the player-provided <main build ID>.txt into this game\'s '
                         'Application Support cheat folder; a folder selects the matching file')
    ap.add_argument('--subsdk-runtime', action='store_true', help='run trusted native plugins on macOS TotK 1.4.3')
    ap.add_argument('--install-mod-romfs', action='store_true',
                    help='with --mod: at the end of the build, replace <data>/mods/<version> with the mod\'s romfs/ '
                         'and its manifest.tsv, so the app plays with the mod. That folder is the player\'s: what it '
                         'held is moved next to it as <version>.backup-<date>-<time>, not deleted. Without this flag '
                         'the build leaves the folder alone and prints the two commands that fill it by hand')
    ap.add_argument('--shader-cache', type=Path, help=argparse.SUPPRESS)   # removed: the seed comes from the game data and the shared list
    ap.add_argument('--no-shader-reminder', action='store_true', help='no longer used (2026-11-10: the devices contribute their shaders on their own); kept so older commands still run')
    ap.add_argument('--native-4k', action=argparse.BooleanOptionalAction, default=None,
                    help='Mac, Tears of the Kingdom 1.4.3 / 1.2.1 and Breath of the Wild: the settings panel also offers native 4K (a 3840x2160 canvas, UI and scene); the game then '
                         'reserves its swapchain and texture heaps for 4K (about 1.4 GiB more memory, whatever is shown). '
                         'On by default on a Mac with 16 GB of memory or more; --no-native-4k turns it off')
    ap.add_argument('--native-5k', action=argparse.BooleanOptionalAction, default=None,
                    help='Mac, Tears of the Kingdom 1.4.3 (and its Nintendo Switch 2 Edition) and Breath of the Wild 1.6.0 / 1.9.0 (and its Nintendo Switch 2 Edition): include native 5120x2880 canvas, UI and scene, plus the 4K modes; '
                         'on by default with 32 GB of memory or more. --no-native-5k leaves it out. '
                         'Reserves the larger game heaps at every start, whatever resolution is selected')
    ap.add_argument('--vr', action='store_true',
                    help='Mac VR: Tears of the Kingdom 1.4.3 with native 4K, or our Breath of the Wild stereo renderer (zeldaVR/install_vr.sh passes it)')
    fonts = ap.add_mutually_exclusive_group()
    fonts.add_argument('--firmware', type=Path, help='unpacked firmware NCA directory providing the six expected shared fonts (needed for NSP unless --shared-fonts or valid cached fonts are available; Breath of the Wild 1.9.0 too)')
    fonts.add_argument('--shared-fonts', type=Path, help='previously extracted shared-font directory containing the six verified .bfttf files')
    return ap.parse_args(argv)


def need_metal_compiler():
    """Stops a build whose shaders are compiled into Metal libraries at its end, before its first step. Report 2107 (Ocarina of
    Time, 2026-12-28) said it after 17 minutes, with the game's files imported and 42,959 shaders translated."""
    if metal_compiler() is None:
        raise BuildError("this game's shaders are compiled with Xcode's Metal compiler, which this Mac does not have: install the "
                         'full Xcode and its Metal toolchain (Xcode > Settings > Components > Metal Toolchain, or xcodebuild '
                         '-downloadComponent MetalToolchain), then build again. '
                         '（这个游戏要用 Xcode 的 Metal 编译器编着色器，这台 Mac 上没有：请安装完整的 Xcode 和它的 Metal 工具链'
                         '（Xcode › 设置 › 组件 › Metal Toolchain），再重新打包。）')


def _build_standalone_ns2(args, source, version, executable, depth_mode):
    import importlib.util
    folder = REPO / f'games/{version}'
    spec = importlib.util.spec_from_file_location(f'{version}_build', folder / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with port_errors():   # the port's checks say what stopped it; the player reads it on the ERROR line (#2070)
        if args.platform == 'macos' and module.shader_mode() != 'none':
            need_metal_compiler()
        codec_libraries(args.platform)   # its Makefile links opus, libvpx and dav1d; an iOS build's build_deps.py runs cmake
        out, tree, expected, shader_chain = module.build(args, source)
    record_ns2_device_build(tree, out, dict(version=version, expected=expected, folder=folder,
                           executable=executable, depth_mode=depth_mode,
                           shader_chain=shader_chain), args)
    cheats = getattr(args, 'cheats', None)
    if cheats:
        install_player_cheats(cheats, tree / f'extracted/{version}/exefs/main', version)


def build_oot(args, source):
    validate_player_cheats_target(args.cheats, 'oot', 'oot', args.platform)
    # OOT carries its own runtime, GPU backend, rewriter and build inputs.
    return _build_standalone_ns2(args, source, 'oot', 'OcarinaOfTime', 'runtime-device-state')


def build_fefw(args, source):
    validate_player_cheats_target(args.cheats, 'fefw', 'fefw', args.platform)
    # Fire Emblem: Fortune's Weave carries its own runtime, GPU backend, rewriter and build inputs.
    return _build_standalone_ns2(args, source, 'fefw', 'FortunesWeave', 'zero')


def build_cp77(args, source):
    validate_player_cheats_target(args.cheats, 'cp77', 'cp77', args.platform)
    # Cyberpunk 2077 carries its own runtime, GPU backend, rewriter and build inputs. Depth mode is zero (near = 0).
    return _build_standalone_ns2(args, source, 'cp77', 'Cyberpunk2077', 'zero')


def check_nup(source):
    """The game of a .nup, from its package table (#2333); Ocarina of Time 2.0.0, Bananza 3.2.0, Fortune's Weave 1.1.1 and Cyberpunk 2077 v262144 are built from one."""
    from tools import nup_title
    try:
        title, versions = nup_title.read(source)
    except nup_title.READ_ERRORS as e:
        raise BuildError(f'{source.name}: cannot read this .nup: {e}') from e
    if not nup_title.builds(title, versions):
        have = ', '.join(nup_title.version_name(v, title) for v in versions)
        raise BuildError(f'{source.name}: title {title} version {have}; only Ocarina of Time '
                         f'{nup_title.version_name(nup_title.OOT_VERSION)}, Donkey Kong Bananza 3.2.0 '
                         f'(v{nup_title.BANANZA_VERSION}), Fire Emblem: Fortune\'s Weave 1.1.1 '
                         f'(v{nup_title.FEFW_VERSION}), Tears of the Kingdom, Nintendo Switch 2 Edition 1.4.3 '
                         f'(v{nup_title.TOTK2_VERSION}), Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 '
                         f'(v{nup_title.BOTW2_VERSION}), Splatoon Raiders 1.1.0 '
                         f'(v{nup_title.SPLR_VERSION}) and Cyberpunk 2077 '
                         f'(v{nup_title.CP77_VERSION}) are built from a .nup')
    return title


def main(argv):
    args = parse_args(argv)
    if args.cheats:
        args.cheats = args.cheats.expanduser().resolve()
        if not args.cheats.is_file() and not args.cheats.is_dir():
            raise BuildError(f'--cheats needs an existing .txt file or folder: {args.cheats}')
        if args.platform != 'macos':
            raise BuildError('--cheats is only supported for Mac builds')
    ns2_source = args.game.suffix.lower() == '.nup' or args.game.expanduser().is_dir()
    if args.subsdk_runtime and (args.platform != 'macos' or ns2_source or not args.mod or not args.update or not (args.mod.expanduser()/'exefs').is_dir()):
        raise BuildError('--subsdk-runtime requires macOS TotK 1.4.3 with --mod containing exefs/ and a Switch 1 update')
    if args.game.suffix.lower() == '.nup':
        from tools import nup_title
        source = args.game.expanduser().resolve()
        title = check_nup(source)
        if title == nup_title.OOT_TITLE:
            return build_oot(args, source)
        if title == nup_title.FEFW_TITLE:
            return build_fefw(args, source)
        if title == nup_title.CP77_TITLE:
            return build_cp77(args, source)
        return main_ns2(args, source)
    if args.game.expanduser().is_dir():   # a Switch 2 dump folder
        return main_ns2(args, args.game.expanduser().resolve())
    if not args.keys:
        raise BuildError('-k / --keys <your prod.keys> is needed for an XCI or NSP')
    device_app = args.platform in ('ios', 'visionos')
    game, keys = args.game.expanduser().resolve(), args.keys.expanduser().resolve()
    if not game.is_file():
        raise BuildError(f'no such file: {game}')
    if not keys.is_file():
        raise BuildError(f'no such file: {keys}')
    out = (args.out.expanduser().resolve() if args.out else game.parent / (f'{APP_NAME}.ipa' if device_app else f'{APP_NAME}.app'))
    work, why = (args.work.expanduser().resolve(), 'given with --work') if args.work else default_work(out, 'totk')
    if out.suffix.lower() not in (('.ipa', '.app') if device_app else ('.app',)):   # iOS .app: unsigned folder for install_device.py
        raise BuildError(f'the {args.platform} output must end in {".ipa or .app" if device_app else ".app"}: {out}')
    kind = input_kind(game)
    if kind not in ('xci', 'nsp'):
        raise BuildError('the base game must be an uncompressed XCI or NSP; NSZ is supported for update packages')
    update = args.update.expanduser().resolve() if args.update else None
    if update and (not update.is_file() or input_kind(update) not in ('nsp', 'nsz')):
        raise BuildError('--update must be a separate cumulative NSP or NSZ')
    mod = args.mod.expanduser().resolve() if args.mod else None
    if mod and not ((mod / 'exefs').is_dir() or (mod / 'romfs').is_dir()):
        raise BuildError(f'--mod expects a mod folder prepared before the build (its files under exefs/ and/or romfs/): '
                         f'{mod} has neither. See docs/mods.md.')
    if args.install_mod_romfs and not mod:
        raise BuildError('--install-mod-romfs fills the player\'s mod folder from a mod\'s romfs/, so it needs --mod '
                         '<mod folder>; nothing was written')
    if args.install_mod_romfs and not (mod / 'romfs').is_dir():
        raise BuildError(f'--install-mod-romfs installs {mod.name}/romfs into the player\'s mod folder, and this mod has '
                         f'none; leave the flag out to merge its code patches only')
    args.mac_game_data, game_data_folder = mac_game_data(args, device_app)
    if args.install_mod_romfs and device_app:
        raise BuildError('an iPhone / iPad / Vision Pro build loads no player mod folder, so --install-mod-romfs has nothing to fill: '
                         'build the Mac app (leave out --platform ios) to install a mod\'s RomFS')
    code_mod = mod if mod and (mod / 'exefs').is_dir() else None   # a data-only mod has no code to merge
    dlcs = list(dict.fromkeys(d.expanduser().resolve() for d in args.dlc or []))
    for dlc in dlcs:
        if not dlc.is_file() or input_kind(dlc) != 'nsp':
            raise BuildError(f'--dlc must be an add-on content NSP: {dlc}')
    version = 'v0'
    firmware = args.firmware.expanduser().resolve() if args.firmware else None
    shared_fonts = args.shared_fonts.expanduser().resolve() if args.shared_fonts else None
    if firmware and not firmware.is_dir():
        raise BuildError(f'no firmware directory: {firmware}')
    if shared_fonts:
        font_report(shared_fonts)
    no_fonts = BuildError('NSP files do not include system shared fonts. Supply --firmware <unpacked firmware NCA directory> '
                          'or --shared-fonts <previously extracted font directory>; valid fonts in --work are also reused.')
    fonts_given = firmware or shared_fonts or fonts_valid(work / 'totk/extracted/firmware/shared-fonts')
    check_folders(work, None if device_app else out)
    if kind == 'nsp' and not (fonts_given or (not args.work and fonts_valid(default_work(out if args.out else game.parent / f'{APPS["botw"][0]}.app', 'botw')[0] / 'totk/extracted/firmware/shared-fonts'))):   # Breath of the Wild's default work folder
        raise no_fonts
    py = prerequisites(args)
    def existing_volume_path(path):
        path=path.resolve()
        while not path.exists(): path=path.parent
        return path
    logs = work / 'logs'
    env = dict(os.environ, PATH=os.pathsep.join(TOOL_PATHS + [os.environ.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin')]))
    t0 = time.time()
    fresh_work = not work.exists()
    # The game decides the platforms, the work folder and the disk space needed, so it is identified before those checks.
    tree = prepare_work(work, py, logs)
    which = identify_game(tree, game, keys, logs)
    if args.subsdk_runtime and which != 'totk':
        raise BuildError('--subsdk-runtime supports only Tears of the Kingdom on Switch 1')
    if args.native_5k and which not in ('totk', 'botw'):
        raise BuildError('--native-5k is only available for Tears of the Kingdom 1.4.3 and Breath of the Wild on Mac')
    if kind == 'nsp' and which != 'botw' and not fonts_given:   # only Breath of the Wild's fonts passed the check above
        raise no_fonts
    if dlcs and which != 'botw':
        raise BuildError(f'{APPS[which][0]} has no DLC support: leave out --dlc')
    if which == 'botw':
        if args.vr and args.platform != 'macos':
            raise BuildError('--vr needs a Mac build')
        if args.platform == 'visionos':
            raise BuildError('Breath of the Wild has no native Vision Pro build yet: use --platform macos or ios')
        if not args.out:
            out = game.parent / f'{APPS["botw"][0]}.{"ipa" if args.platform == "ios" else "app"}'
        if fresh_work and not args.work:   # the default work folder of Breath of the Wild, not of Tears of the Kingdom
            shutil.rmtree(work)
        if args.install_mod_romfs:
            raise BuildError('--install-mod-romfs is only wired for Tears of the Kingdom so far: copy a Breath of the Wild mod\'s '
                             'RomFS files into ~/Library/Application Support/MacNativeGames/BotW/mods/botw190 (botw160 for 1.6.0) and write its '
                             'manifest.tsv (docs/mods.md)')
        if not args.work:
            work, why = default_work(out, 'botw')
            logs = work / 'logs'
            tree = prepare_work(work, py, logs)
        check_package(game, 'botw', 'base')
        if update:
            check_package(update, 'botw', 'update')
        elif kind != 'xci':
            raise BuildError('Breath of the Wild from a base NSP needs the 1.9.0 update (or the 1.6.0 update): pass it with '
                             '--update <update.nsp> (a card image already holds its update)')
        check_dlc(dlcs, BOTW190)   # the files first; the packs are the same for both versions
        if update:   # the base game (NSP or XCI) with the separate 1.6.0 or 1.9.0 update
            update = prepare_update_container(tree, update, keys, logs)
            version = identify_botw_update(tree, update, keys, logs)
        else:   # a combined card image: base, its 1.6.0 or 1.9.0 update and add-on content (PR #682)
            version = identify_botw_card(tree, game, keys, logs)
        validate_player_cheats_target(args.cheats, 'botw', version, args.platform)
        if dlcs and not update:
            raise BuildError('a Breath of the Wild card image holds its own add-on content, so leave out --dlc (or pass the base NSP '
                             'as the game file with --update <update.nsp>)')
        expected = VERSIONS[version]
        if shutil.disk_usage(existing_volume_path(work.parent if work.parent.exists() else game.parent)).free / 2**30 < 22 and \
                not (work / f'totk/extracted/{version}/romfs/romfs.bin').exists():
            raise BuildError('needs about 22 GB free for the work folder (the app itself is an APFS clone of it when on the same volume)')
        if args.shader_cache:
            say('--shader-cache is no longer needed: the startup shaders come from the game data and the shared shader list (games/botw/assets/shader_list.tsv)')
        botw = work / 'botw'
        say(f'Breath of the Wild {expected["display_version"]}; work folder {work}')
        if args.native_4k and args.platform != 'macos':
            raise BuildError('--native-4k is for a Mac build (iPhone / iPad have no 4K output)')
        if args.native_5k and args.platform != 'macos':
            raise BuildError('--native-5k needs a Mac build')
        if args.native_5k and args.native_4k is False:
            raise BuildError('--native-5k includes native 4K; omit --no-native-4k')
        native_5k = native_5k_enabled(args.platform, version, args.native_5k, args.native_4k)
        native_4k = True if native_5k else args.native_4k if args.native_4k is not None else args.platform == 'macos' and native_4k_default()
        if args.platform == 'macos':   # as Tears of the Kingdom (user 2026-11-01): the heaps are sized for 4K at every start
            say('native 4K: ' + ('on' if native_4k else 'off') + ('' if args.native_4k is not None else
                ' (this Mac has ' + ('16 GB or more' if native_4k else 'less than 16 GB') + ' of memory; --native-4k / --no-native-4k decide)'))
            say('native 5K: ' + ('on (5120x2880 canvas and scene)' if native_5k else 'off'))
        step_code_botw(tree, botw, update or game, keys, env, logs, version=version, mod=code_mod)
        if args.cheats:
            select_player_cheats(args.cheats, main_build_id(tree / f'extracted/{version}/exefs/main'))
        step_data_botw(tree, botw, game, keys, logs, version=version, update=update, dlc=dlcs, firmware=firmware, shared_fonts=shared_fonts,
                       app=out if out.suffix == '.app' else None)
        step_shaders_botw(tree, botw, logs, version=version)
        if not device_app:   # the Mac app's metallibs; build_ipa.py compiles the device's own (6 of a 21-minute iPhone build, 2026-10-28)
            step_shader_libs(tree, logs, version=version)
        # The work folder's copy of games/botw (prepare_work), relative: make splits a path with spaces into several targets
        step_binary(tree, game, keys, {**env, 'SHADER_LIST': '../botw/assets/shader_list.tsv'}, logs, version=version, title='01007ef00011e000')
        say(f'4/4 app: assembling {out}')
        if device_app:   # the same IPA tooling as Tears of the Kingdom (ios/tools/build_ipa.py --version botw160 / botw190)
            build_device_translator(tree, logs)
            run([py, 'ios/tools/build_ipa.py', '--tree', tree, '--out', out, '--version', version,
                 '--logs', logs, '--app-name', APPS['botw'][2], '--bundle-id', APPS['botw'][1],
                 *(['--image-outside'] if args.ios_game_data == 'documents' else []),
                 *[x for g in args.device_gpu or [] for x in ('--device-gpu', g)]], logs / 'build-ipa.log', cwd=tree, env=env)
            say_device_pipelines(logs)
            say(f'done in {(time.time() - t0) / 60:.0f} min: {out}')
            say('Install it with games/totk/ios/tools/install_device.py' + (f' --game-data {tree}/extracted/{version}/romfs/romfs.bin'
                if args.ios_game_data == 'documents' else '') + '; saves and the shader cache stay in the app\'s Documents.')
            return
        replaced = step_app(tree, out, logs, version=version, game='botw', game_data=args.mac_game_data, game_data_folder=game_data_folder,
                            native_4k=native_4k, native_5k=native_5k if args.native_5k is not None else (False if args.native_4k is False else None))
        check_installed(out, logs, replaced, '4/4 app: ')
        step_warm_metal(tree, out, logs)
        install_player_cheats(args.cheats, tree / f'extracted/{version}/exefs/main', 'botw')
        if mod and (mod / 'romfs').is_dir():
            say(f'4/4 app: {mod.name}/romfs was not installed (a build leaves the player\'s mod folder alone): copy it into '
                f'~/Library/Application Support/MacNativeGames/BotW/mods/{version} and write its manifest.tsv (docs/mods.md)')
        say(f'done in {(time.time() - t0) / 60:.0f} min: {out}')
        say('Open it from Finder. The first start verifies the game data and any installed add-on content and keeps a record; '
            'saves, the shader cache and the log go to ~/Library/Application Support/MacNativeGames/BotW and ~/Library/Logs/MacNativeGames/botw.log.')
        return
    if not update:   # before the disk space is checked: an update needs more
        update = update_in_game(tree, game, keys, logs)
    work_volume=existing_volume_path(work.parent if work.parent.exists() else game.parent)
    output_volume=existing_volume_path(out.parent if out.parent.exists() else game.parent)
    free=shutil.disk_usage(work_volume).free/2**30
    output_free=shutil.disk_usage(output_volume).free/2**30
    same_volume=os.stat(work_volume).st_dev==os.stat(output_volume).st_dev
    base_cached=(work/'totk/extracted/v0/romfs/romfs.bin').exists()
    say(f'work folder {work} ({why}; {free:.0f} GB free on its volume)')
    if device_app:
        if same_volume:
            required=(60 if update else 45) if not base_cached else (40 if update else 18)
        else:
            required=(40 if update else 25) if not base_cached else (25 if update else 18)
        if args.ios_game_data=='documents' and base_cached:
            required=10   # the IPA carries no 17 GB image
        if free<required:
            raise BuildError(f'iOS build needs about {required} GB free on the work/output volume for the IPA archive')
        if not same_volume and output_free<18:
            raise BuildError('the output volume needs about 18 GB free for the iOS IPA')
    else:
        if update and free<40 and not base_cached:
            raise BuildError('needs about 40 GB free for a fresh base + update build (19 GB extra with base data cached)')
        if free<25 and not base_cached:
            raise BuildError('needs about 25 GB free for the work folder (the app itself is an APFS clone of it when on the same volume)')
    if mod and args.install_mod_romfs:      # said before the long steps, so a mistake can still be stopped with Ctrl-C
        say(f'--install-mod-romfs: the player\'s mod folder for the version this build makes will be REPLACED by '
            f'{mod.name}/romfs (and its manifest.tsv) when the build ends; what it holds now is moved next to it as '
            f'<folder>.backup-<date>-<time>, not deleted. Without the flag the build leaves the folder alone.')
    if update:
        version, update = identify_update(tree, update, keys, logs)
    validate_player_cheats_target(args.cheats, 'totk', version, args.platform)
    if args.subsdk_runtime and version != 'v143':
        raise BuildError('--subsdk-runtime requires the 1.4.3 update')
    if args.native_4k and (args.platform != 'macos' or version not in ('v143', 'v121')):
        raise BuildError('--native-4k needs 1.2.1 or the 1.4.3 update and a Mac build (the other versions and iPhone / iPad have no 4K output)')
    if args.native_5k and (args.platform != 'macos' or version != 'v143'):
        raise BuildError('--native-5k needs the 1.4.3 update and a Mac build')
    if args.vr and (args.platform != 'macos' or version != 'v143' or args.native_4k is False):
        raise BuildError('--vr needs the 1.4.3 update, a Mac build and native 4K')
    if args.native_5k and args.native_4k is False:
        raise BuildError('--native-5k includes native 4K; omit --no-native-4k')
    native_5k = native_5k_enabled(args.platform, version, args.native_5k, args.native_4k)
    native_4k = True if native_5k else args.native_4k
    if native_4k is None:
        native_4k = args.platform == 'macos' and version in ('v143', 'v121') and native_4k_default()
    if version in ('v143', 'v121') and args.platform == 'macos':
        say('native 4K: ' + ('on' if native_4k else 'off') + ('' if args.native_4k is not None else
            ' (this Mac has ' + ('16 GB or more' if native_4k else 'less than 16 GB') + ' of memory; --native-4k / --no-native-4k decide)'))
    if args.platform == 'macos' and version == 'v143':
        say('native 5K: ' + ('on (5120x2880 canvas and scene)' if native_5k else 'off') +
            (' (automatic with 32 GB or more; --native-5k / --no-native-5k decide)' if args.native_5k is None and args.native_4k is not False else '') +
            ('' if not native_5k or native_5k_roomy() else
            '. Note: this Mac has less than 32 GB of memory; a native 5K app reserves about 2.7 GiB more than a 4K one at'
            ' every start, whatever is shown'))
    step_code(tree, game, keys, env, logs, mod=None if update else code_mod)
    if update:
        step_code(tree, update, keys, env, logs, version=version,
                  mod=code_mod, subsdk_runtime=args.subsdk_runtime)   # a mod is for the updated main, not for 1.0.0
    if args.cheats:
        select_player_cheats(args.cheats, main_build_id(tree / f'extracted/{version}/exefs/main'))
    step_data(tree, game, keys, logs, firmware=firmware, shared_fonts=shared_fonts, mod=None if update else mod,
              update=bool(update), app=out if out.suffix == '.app' else None)
    if update:
        step_update_data(tree, game, update, keys, logs, version=version, mod=mod, native_4k=native_4k, native_5k=native_5k, vr=args.vr,
                         app=out if out.suffix == '.app' else None)
    if mod:
        check_mod_overlays(tree, mod, version)
    step_shaders(tree, logs, version=version)
    if not device_app:   # the Mac app's metallibs; build_ipa.py compiles the device's own
        step_shader_libs(tree, logs, version=version)
    step_binary(tree, game, keys, env, logs, version=version)
    say(f'4/4 app: assembling {out}')
    remove_device_reminder()
    if device_app:
        if args.platform == 'ios':   # visionOS keeps the startup shaders only
            build_device_translator(tree, logs)
        run([py, 'ios/tools/build_ipa.py', '--tree', tree, '--out', out, '--version', version,
             '--logs', logs, '--app-name', IOS_APP_NAME, '--bundle-id', BUNDLE_ID, '--platform', args.platform,
             *(['--image-outside'] if args.ios_game_data == 'documents' else []),
             *[x for g in args.device_gpu or [] for x in ('--device-gpu', g)]], logs/'build-ipa.log', cwd=tree, env=env)
        say_device_pipelines(logs)
    else:
        replaced = step_app(tree, out, logs, version=version, game_data=args.mac_game_data, game_data_folder=game_data_folder,
                            native_5k=False if args.native_4k is False else args.native_5k)
    if args.platform=='macos':
        # Refresh an existing app's version, executable and signing identity before
        # the next Finder launch; the desktop alias keeps pointing to this bundle.
        check_installed(out, logs, replaced, '4/4 app: ')
        step_warm_metal(tree, out, logs)
        install_player_cheats(args.cheats, tree / f'extracted/{version}/exefs/main', 'totk')
        if mod and args.install_mod_romfs:
            install_mod_romfs(mod, tree, version, out, py, logs)   # --install-mod-romfs: <data>/mods/<version> + its manifest
        elif mod:
            say_mod_copy_steps(mod, tree, version, out)            # the folder is the player's: only say how to fill it
    elif mod:
        say('4/4 app: an iPhone / iPad / Vision Pro build loads no player mod folder, so --mod merged its code patches only')
    say(f'done in {(time.time() - t0) / 60:.0f} min: {out}')
    if args.platform=='macos':
        say('Open it from Finder. Moving it afterwards (also to /Applications) keeps the macOS check when it stays on the same '
            'volume, but Metal then compiles the startup shaders again in the background on the next start (a few minutes): '
            'pass -o with the final location instead. The first start verifies the game data and loads the prepared startup '
            'shaders. Additional scene/binding variants are translated and cached as they appear.')
    else: say('Sign and install the unsigned app with games/totk/ios/tools/install_device.py. Requires iOS/iPadOS 26 or visionOS 26 and a supported game controller; verify gameplay on your device.')


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except BuildError as e:
        print(f'\nERROR: {e}', file=sys.stderr)
        sys.exit(1)
    except PermissionError as e:   # its traceback stays in the log, then what the player can do
        words = macos_refused(e)
        if not words:
            raise
        traceback.print_exc()
        print(f'\nERROR: {words}', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)
