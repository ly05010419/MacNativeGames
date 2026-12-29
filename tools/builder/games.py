"""The games the builder can build: data only, mirroring build_app.py (REPO/GAME/BOTW, VERSIONS, TITLES, APPS).

build_app.py loads its versions explicitly, so they are declared here too and never discovered from the assets
folder. tests/test_builder_games.py compares these associations with build_app.py's source."""
from dataclasses import dataclass


@dataclass(frozen=True)
class VersionSpec:
    key: str        # build_app.py's VERSIONS key, also the player's mods folder name (v0, v121, ...)
    display: str    # the manifest's display_version
    manifest: str   # file name in the game's assets folder


@dataclass(frozen=True)
class GameSpec:
    id: str
    display_name: str
    title_id: str
    app_name: str
    bundle_id: str
    data_folder: str        # ~/Library/Application Support/MacNativeGames/<data_folder>
    assets_dir: str         # relative to the repository
    versions: tuple[VersionSpec, ...]
    slot_folder: str = ''   # the data folder whose game-slot the game takes, when not its own (game_state.slot_dir)


TOTK = GameSpec(
    id='totk',
    display_name='Tears of the Kingdom',
    title_id='0100F2C0115B6000',
    app_name='Tears of the Kingdom',
    bundle_id='org.macnativegames.totk',
    data_folder='TOTK',
    assets_dir='games/totk/assets',
    versions=(
        VersionSpec('v0', '1.0.0', 'expected-v1.0.0.json'),
        VersionSpec('v121', '1.2.1', 'expected-v1.2.1.json'),
        VersionSpec('v143', '1.4.3', 'expected-v1.4.3.json'),
    ),
)

BOTW = GameSpec(
    id='botw',
    display_name='Breath of the Wild',
    title_id='01007EF00011E000',
    app_name='Breath of the Wild',
    bundle_id='org.macnativegames.botw',
    data_folder='BotW',
    assets_dir='games/botw/assets',
    versions=(
        VersionSpec('botw160', '1.6.0', 'expected-v1.6.0.json'),
        VersionSpec('botw190', '1.9.0', 'expected-v1.9.0.json'),   # base + the 1.9.0 update; --dlc not in the builder yet
    ),
)

GAMES = {spec.id: spec for spec in (TOTK, BOTW)}

# Ocarina of Time (Switch 2): built by games/oot/build.py, not build_app.py, so not in GAMES (the catalog the build pages
# and tests/builder_buildapp_source.py compare with build_app.py). MNG Launcher's game pages serve it (PAGES). Its files
# are in its own folder as TOTK's are: profile/, shader-cache/, controls.txt, and since 2026-12-13 game-slot/ too (it
# took TOTK's until then, so the two never ran at once; user: "允许 同时启动多个游戏").
OOT = GameSpec(
    id='oot',
    display_name='Ocarina of Time',
    title_id='0400486024DEC000',
    app_name='Ocarina of Time',
    bundle_id='org.macnativegames.oot',
    data_folder='OcarinaOfTime',
    assets_dir='games/oot/assets',
    versions=(VersionSpec('v131072', 'v131072', 'expected-v131072.json'),),
)

# Tears of the Kingdom, Nintendo Switch 2 Edition (2026-12-12, user: "ns2的 王国 要和ns1一样都有"): built by build_app.py from
# the .nup package (APPS['tk2']), the Switch 1 game's runtime with GAME_TOTK2 (games/totk/app/launcher.m), so its pages
# are the Switch 1 game's: its data in TOTK2/ (runtime/game_version.h GAME_FOLDER; never the Switch 1 app's TOTK), its own
# game slot there, the profile and shader cache through TOTK_PROFILE_DIR / TOTK_SHADER_CACHE, controls.txt and the panel's
# graphics-*.txt beside them. Not in GAMES: build_app.py builds it from the package, not from the versions GAMES lists.
TK2 = GameSpec(
    id='tk2',
    display_name='Tears of the Kingdom – Nintendo Switch 2 Edition',
    title_id='0400F2C0115B6001',   # runtime/game_version.h GAME_TITLE_ID (its save data is the Switch 1 game's: GAME_SAVE_OWNER_ID)
    app_name='Tears of the Kingdom NS2',
    bundle_id='org.macnativegames.totk2',
    data_folder='TOTK2',
    assets_dir='games/totk2/assets',
    versions=(VersionSpec('tk2', '1.4.3', 'expected-v1.4.3.json'),),   # its app's extracted/tk2 (build_app.py VERSIONS)
)

# Breath of the Wild, Nintendo Switch 2 Edition (2026-12-16, user: "支持 ns2的旷野"): as TK2, from its .nup (APPS['bw2'],
# GAME_BOTW2), its data in BotW2/.
BW2 = GameSpec(
    id='bw2',
    display_name='Breath of the Wild – Nintendo Switch 2 Edition',
    title_id='04007EF00011E001',   # runtime/game_version.h GAME_TITLE_ID
    app_name='Breath of the Wild NS2',
    bundle_id='org.macnativegames.botw2',
    data_folder='BotW2',
    assets_dir='games/botw2/assets',
    versions=(VersionSpec('bw2', '1.9.0', 'expected-v1.9.0.json'),),   # its app's extracted/bw2 (build_app.py VERSIONS)
)

# Splatoon Raiders (PR #2598; a Launcher game since 2026-12-21): as BW2, from its .nup or dump folder (APPS['splr'], GAME_SPLR),
# its data in SplatoonRaiders/. Its settings live in the game's own panel (key 1).
SPLR = GameSpec(
    id='splr',
    display_name='Splatoon Raiders',
    title_id='0400380020056000',   # runtime/game_version.h GAME_TITLE_ID
    app_name='Splatoon Raiders',
    bundle_id='org.macnativegames.splatoonraiders',
    data_folder='SplatoonRaiders',
    assets_dir='games/splr/assets',
    versions=(VersionSpec('splr', '1.1.0', 'expected-v65536.json'),),   # its app's extracted/splr (build_app.py VERSIONS)
)

# Animal Crossing: New Horizons (community port): built by games/acnh/build.py. Its launcher keeps one data folder per game
# version (games/acnh/scripts/acnh_app_launcher.c ACNH_DATA_FOLDER); the Launcher's pages serve 3.0.3, the version it
# builds by default. Its settings live in the game's own panel (key 1), so it has no Settings or Mods page here.
ACNH = GameSpec(
    id='acnh',
    display_name='Animal Crossing: New Horizons',
    title_id='01006F8002326000',
    app_name='Animal Crossing New Horizons',
    bundle_id='org.macnativegames.acnh',
    data_folder='ACNH-3.0.3',
    assets_dir='games/acnh/assets',
    versions=(VersionSpec('v2228224', '3.0.3', 'expected-v2228224.json'),),
)

# The Legend of Zelda: Echoes of Wisdom (community port): built by games/eow/build.py; its launcher (games/eow/app/launcher.c)
# keeps its data in EoW/, controls.txt there. Controls (2026-11-17: its runtime has the settings panel's key bindings and its own
# runtime/keyboard_map.h, which the page's key test reads), Storage and Saves pages.
EOW = GameSpec(
    id='eow',
    display_name='The Legend of Zelda: Echoes of Wisdom',
    title_id='01008CF01BAAC000',
    app_name='The Legend of Zelda Echoes of Wisdom',
    bundle_id='org.macnativegames.eow',
    data_folder='EoW',
    assets_dir='games/eow/assets',
    versions=(VersionSpec('v196608', '1.1.0', 'expected-v1.1.0.json'),),
)

# Super Mario Odyssey (community port): built by games/odyssey/build.py (scripts/build_odyssey.py); its launcher
# (scripts/odyssey_app_launcher.c) keeps its data in Odyssey/, controls.txt there.
ODYSSEY = GameSpec(
    id='odyssey',
    display_name='Super Mario Odyssey',
    title_id='0100000000010000',
    app_name='Super Mario Odyssey',
    bundle_id='org.macnativegames.odyssey',
    data_folder='Odyssey',
    assets_dir='games/odyssey/assets',
    versions=(VersionSpec('v262144', '1.3.0', 'expected-local-update.json'),),
)

FEFW = GameSpec(
    id='fefw',
    display_name="Fire Emblem: Fortune's Weave",
    title_id='04007EF01F8AE000',
    app_name="Fire Emblem Fortune's Weave",
    bundle_id='org.macnativegames.fortunesweave',
    data_folder='FortunesWeave',
    assets_dir='games/fefw/assets',
    versions=(VersionSpec('v131072', '1.1.1', 'expected-v131072.json'),),
)

# Xenoblade Chronicles 3 (community port, in the Launcher since 2026-12-01): built by games/xc3/build.py; its launcher
# (games/xc3/app/launcher.m) keeps its data in XC3/ (profile/, shader-cache/, controls.txt and keyboard.txt there) and its
# runtime has the settings panel's key bindings and its own runtime/keyboard_map.h (its GAME_XC3 default table). The
# versions are its mods folders (build.py: Application Support/MacNativeGames/XC3/mods/<v100 | v221>).
XC3 = GameSpec(
    id='xc3',
    display_name='Xenoblade Chronicles 3',
    title_id='010074F013262000',
    app_name='Xenoblade Chronicles 3',
    bundle_id='org.macnativegames.xc3',
    data_folder='XC3',
    assets_dir='games/xc3/assets',
    versions=(VersionSpec('v100', '1.0.0', 'expected-v1.0.0.json'), VersionSpec('v221', '2.2.1', 'expected-v2.2.1.json')),
)

# Mario vs. Donkey Kong and Super Mario Bros. Wonder (community ports, in the Launcher since 2026-12-01): built by
# games/<game>/build.py (scripts/build_mvdk.py, scripts/build_wonder.py); their launcher (app/launcher.m) keeps the
# profile and shader cache in MvDK/ and Wonder/ (runtime/game_version.h GAME_FOLDER), read through TOTK_PROFILE_DIR and
# TOTK_SHADER_CACHE. Storage and Saves only: their runtimes have no keyboard_map.h of their own for the key test, so no
# Controls page. Kirby (games/kirby) has no pages: its launcher keeps its data in "Kirby Data" next to the app.
MVDK = GameSpec(
    id='mvdk',
    display_name='Mario vs. Donkey Kong',
    title_id='0100B99019412000',
    app_name='Mario vs. Donkey Kong',
    bundle_id='org.macnativegames.mvdk',
    data_folder='MvDK',
    assets_dir='games/mvdk/assets',
    versions=(VersionSpec('mvdk101', '1.0.1', 'expected-v1.0.1.json'),),
)
WONDER = GameSpec(
    id='wonder',
    display_name='Super Mario Bros. Wonder',
    title_id='010015100B514000',
    app_name='Super Mario Bros. Wonder',
    bundle_id='org.macnativegames.wonder',
    data_folder='Wonder',
    assets_dir='games/wonder/assets',
    versions=(VersionSpec('wonder', '1.0.0', 'expected-v1.0.0.json'), VersionSpec('wonder121', '1.2.1', 'expected-v1.2.1.json')),
)

# Super Smash Bros. Ultimate, Octopath Traveler 0 and Ori and the Blind Forest (community ports, in the Launcher since
# 2026-12-01, user: "第一档 加入"): built by games/<game>/build.py. Their launchers keep the profile and shader cache in
# SSBU/ (games/ssbu/app/launcher.m, runtime/game_version.h GAME_FOLDER), OT0/ (games/ot0/app/launcher.m) and Ori/
# (scripts/build_ori.py make_app: the app's launcher script), read through TOTK_PROFILE_DIR and TOTK_SHADER_CACHE. Storage
# and Saves only: none of their runtimes has a keyboard_map.h of its own for the key test, so no Controls page. The
# versions are their mods folders (TOTK_ROMFS_MODS <data>/mods/<TOTK_GAME_DIR>).
SSBU = GameSpec(
    id='ssbu',
    display_name='Super Smash Bros. Ultimate',
    title_id='01006A800016E000',
    app_name='Super Smash Bros. Ultimate',
    bundle_id='org.macnativegames.ssbu',
    data_folder='SSBU',
    assets_dir='games/ssbu/assets',
    versions=(VersionSpec('v1302', '13.0.2', 'expected-v13.0.2.json'), VersionSpec('v1305', '13.0.5', 'expected-v13.0.5.json')),
)
OT0 = GameSpec(
    id='ot0',
    display_name='Octopath Traveler 0',
    title_id='01005270232F2000',
    app_name='Octopath Traveler 0',
    bundle_id='org.macnativegames.ot0',
    data_folder='OT0',
    assets_dir='games/ot0/assets',
    versions=(VersionSpec('v103', '1.0.3', 'expected-v1.0.3.json'), VersionSpec('v104', '1.0.4', 'expected-v1.0.4.json'),
              VersionSpec('v105', '1.0.5', 'expected-v1.0.5.json')),
)
ORI = GameSpec(
    id='ori',
    display_name='Ori and the Blind Forest: Definitive Edition',
    title_id='010061D00DB74000',
    app_name='Ori and the Blind Forest',
    bundle_id='org.macnativegames.ori',
    data_folder='Ori',
    assets_dir='games/ori/assets',
    versions=(VersionSpec('v101', '1.0.1', 'expected-v101.json'),),
)

# The third batch (2026-12-01), each built by games/<game>/build.py; the pages only where they fit. No Controls page for
# any: Astral Chain's and Persona 5 Royal's runtimes have a keyboard_map.h of their own, but their launchers set no
# TOTK_CONTROLS (games/alc/app/launcher.m, games/p5r/app/launcher.c); Luigi's Mansion 3's sets it (its Makefile's app
# script) but its runtime has no keyboard_map.h for the key test; the others have neither.
# - Pokémon Violet: Storage and Saves. Its launcher (games/pokesv/app/launcher.m) keeps profile/ and shader-cache/ in PSV/,
#   read through PSV_PROFILE_DIR and PSV_SHADER_CACHE; the app carries the game, so its work folder is only the build's.
# - Astral Chain (ALC/, games/alc/app/launcher.m), Luigi's Mansion 3 (LM3/, games/lm3/Makefile's app script) and Persona 5
#   Royal (P5R/, games/p5r/app/launcher.c through shared/app/app_launcher.h launcher_common_env): Storage and Saves, the
#   profile and shader cache read through TOTK_PROFILE_DIR and TOTK_SHADER_CACHE; each app carries its game.
# - Arceus: Saves only. Its saves are in PLA/profile (TOTK_PROFILE_DIR, games/pla/app/launcher.m), but its shader cache is
#   inside the app (Contents/Resources/Work/build/shader-cache), which the Storage page would show as a missing PLA/ folder.
# - Bayonetta 3: Saves only (BY3/profile, TOTK_PROFILE_DIR). Its app is thin: it runs the game from the work folder it
#   names (BY3WorkFolder, games/by3/app/launcher.m), where its shader cache is too, so the Storage page's work folder (move
#   it, or clean it from the command line) would take the game from the app.
# - Unicorn Overlord: no pages, as Kirby. Its app runs the game from the work folder (UnicornWorkFolder), which holds its
#   saves (user-data/save) and shader cache as well; nothing is in Application Support/MacNativeGames.
# The versions are each game's one version folder (runtime/game_version.h TOTK_GAME_DIR, build.py VERSION).
POKESV = GameSpec(
    id='pokesv',
    display_name='Pokémon Violet',
    title_id='01008F6008C5E000',
    app_name='Pokemon Violet',
    bundle_id='org.macnativegames.pokesv',
    data_folder='PSV',
    assets_dir='games/pokesv/assets',
    versions=(VersionSpec('v400', '4.0.0', 'expected-v4.0.0.json'),),   # PSV/mods/<PSVVersion> (the Makefile's VERSION)
)
PLA = GameSpec(
    id='pla',
    display_name='Pokémon Legends: Arceus',
    title_id='01001F5010DFA000',
    app_name='Pokemon Legends Arceus',
    bundle_id='org.macnativegames.pla',
    data_folder='PLA',
    assets_dir='games/pla/assets',
    versions=(VersionSpec('v1101', '1.1.1', 'expected-v1.1.1.json'),),
)
BY3 = GameSpec(
    id='by3',
    display_name='Bayonetta 3',
    title_id='01004A4010FEA000',
    app_name='Bayonetta 3',
    bundle_id='org.macnativegames.by3',
    data_folder='BY3',
    assets_dir='games/by3/assets',
    versions=(VersionSpec('v120', '1.2.0', 'expected-v1.2.0.json'),),
)
ALC = GameSpec(
    id='alc',
    display_name='Astral Chain',
    title_id='01007300020FA000',
    app_name='Astral Chain',
    bundle_id='org.macnativegames.alc',
    data_folder='ALC',
    assets_dir='games/alc/assets',
    versions=(VersionSpec('v101', '1.0.1', 'expected-v1.0.1.json'),),
)
LM3 = GameSpec(
    id='lm3',
    display_name="Luigi's Mansion 3",
    title_id='0100DCA0064A6000',
    app_name="Luigi's Mansion 3",
    bundle_id='org.macnativegames.lm3',
    data_folder='LM3',
    assets_dir='games/lm3/assets',   # it has none: its pins are main's SHA-256s (scripts/prepare_runtime.py MAIN)
    versions=(VersionSpec('v120', '1.2.0', ''), VersionSpec('v140', '1.4.0', '')),   # 1.4.0: PR #2353
)
P5R = GameSpec(
    id='p5r',
    display_name='Persona 5 Royal',
    title_id='01004B10157F2000',   # the Asian / European release the pins were made from; the American one is 01005CA01580E000
    app_name='Persona 5 Royal',
    bundle_id='org.macnativegames.p5r',
    data_folder='P5R',
    assets_dir='games/p5r/assets',
    versions=(VersionSpec('local', '1.0.2', 'expected-1.0.2.json'),),   # runtime/game_version.h TOTK_GAME_DIR
)
ARK = GameSpec(
    id='ark',
    display_name='ARK: Survival Evolved',
    title_id='0100D4A00B284000',
    app_name='ARK Survival Evolved',
    bundle_id='org.macnativegames.ark',
    data_folder='ARK',   # runtime/game_version.h GAME_FOLDER
    assets_dir='games/ark/assets',
    versions=(VersionSpec('v1114112', '2.0.15', 'expected-v2.0.15.json'),),
)
# Super Mario Party Jamboree (PR #2604; in the Launcher since 2026-12-21), built by games/jamboree/build.py as 2.3.0: its
# launcher (games/jamboree/app/launcher.c, shared/app/app_launcher.h) keeps its data in Jamboree/, controls.txt there
JAMBOREE = GameSpec(
    id='jamboree',
    display_name='Super Mario Party Jamboree',
    title_id='0100965017338000',
    app_name='Super Mario Party Jamboree',
    bundle_id='org.macnativegames.jamboree',
    data_folder='Jamboree',   # runtime/game_version.h GAME_FOLDER
    assets_dir='games/jamboree/assets',
    versions=(VersionSpec('local', '2.3.0', 'expected-2.3.0.json'),),   # runtime/game_version.h TOTK_GAME_DIR
)

# Mario Kart 8 Deluxe (2026-12-09), built by games/mk8dx/build.py as 4.0.1: its launcher (games/mk8dx/app/launcher.c
# through shared/app/app_launcher.h launcher_common_env) keeps its data in MK8DX/ (runtime/game_version.h GAME_FOLDER),
# the profile and shader cache read through TOTK_PROFILE_DIR and TOTK_SHADER_CACHE, controls.txt there (TOTK_CONTROLS).
# Controls, Storage and Saves: its runtime is Odyssey's, with the settings panel's key bindings and a keyboard_map.h the
# same as Odyssey's but for the game's name (the key test reads it); the buttons' uses are not confirmed in play yet.
MK8DX = GameSpec(
    id='mk8dx',
    display_name='Mario Kart 8 Deluxe',
    title_id='0100152000022000',
    app_name='Mario Kart 8 Deluxe',
    bundle_id='org.macnativegames.mk8dx',
    data_folder='MK8DX',
    assets_dir='games/mk8dx/assets',
    versions=(VersionSpec('local', '4.0.1', 'expected-4.0.1.json'),),   # runtime/game_version.h TOTK_GAME_DIR
)

# The games MNG Launcher's game pages serve, and which pages each has (tools/builder_jobs/tabs.py TABS; the window shows
# these only: launcher/ Model.swift gamePages). Ocarina of Time (user 2026-11-13): Controls, Storage and Saves; Mods
# since 2026-12-04 (d70cf8f2); its Settings are not written for it yet.
PAGE_GAMES = {**GAMES, OOT.id: OOT, TK2.id: TK2, BW2.id: BW2, SPLR.id: SPLR, FEFW.id: FEFW, ACNH.id: ACNH, EOW.id: EOW, ODYSSEY.id: ODYSSEY, XC3.id: XC3, MVDK.id: MVDK,
              WONDER.id: WONDER, SSBU.id: SSBU, OT0.id: OT0, ORI.id: ORI,
              POKESV.id: POKESV, PLA.id: PLA, BY3.id: BY3, ALC.id: ALC, LM3.id: LM3, P5R.id: P5R, MK8DX.id: MK8DX, ARK.id: ARK, JAMBOREE.id: JAMBOREE}
# 诊断模式 (2026-11-13) was removed 2026-11-15 (user: "去掉诊断模式 快速启动 默认带诊断"): a quick App starts with its
# diagnostics itself (games/oot/app/launcher.m).
PAGES = {'totk': ('settings', 'mods', 'controls', 'storage', 'saves'),
         'botw': ('settings', 'mods', 'controls', 'storage', 'saves'),
         'tk2': ('settings', 'mods', 'controls', 'storage', 'saves'),   # the Switch 1 game's pages (2026-12-12)
         'bw2': ('mods', 'controls', 'storage', 'saves'),   # Mods (2026-12-28); Settings once its panel has been checked in play
         'oot': ('mods', 'controls', 'storage', 'saves'),   # Mods: RomFS mods and code patches (2026-12-04)
         'fefw': ('controls', 'storage', 'saves'),
         'acnh': ('mods', 'controls', 'storage', 'saves'),   # Mods: RomFS mods on the Mods page (acnh303)
         'eow': ('controls', 'storage', 'saves'),
         'odyssey': ('controls', 'storage', 'saves'),
         'xc3': ('controls', 'storage', 'saves'),
         'mvdk': ('storage', 'saves'),
         'wonder': ('storage', 'saves'),
         'ssbu': ('storage', 'saves'),
         'ot0': ('storage', 'saves'),
         'ori': ('storage', 'saves'),
         'pokesv': ('storage', 'saves'),
         'pla': ('saves',),
         'by3': ('saves',),
         'alc': ('storage', 'saves'),
         'lm3': ('controls', 'storage', 'saves'),   # key bindings since PR #2353 (runtime/keyboard_map.h)
         'p5r': ('storage', 'saves'),
         'mk8dx': ('controls', 'storage', 'saves'),
         'ark': ('controls', 'storage', 'saves'),
         'splr': ('controls', 'storage', 'saves'),
         'jamboree': ('controls', 'storage', 'saves')}
