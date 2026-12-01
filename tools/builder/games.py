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
# and tests/builder_buildapp_source.py compare with build_app.py). MNG Launcher's game pages serve it (PAGES). Its launcher
# takes the game slot in TOTK/ (games/oot/app/launcher.m: TOTK_GAME_SLOT_DIR's default), its other files are in its own
# folder as TOTK's are: profile/, shader-cache/, controls.txt (same app/launcher.m).
OOT = GameSpec(
    id='oot',
    display_name='Ocarina of Time',
    title_id='0400486024DEC000',
    app_name='Ocarina of Time',
    bundle_id='org.macnativegames.oot',
    data_folder='OcarinaOfTime',
    assets_dir='games/oot/assets',
    versions=(VersionSpec('v131072', 'v131072', 'expected-v131072.json'),),
    slot_folder='TOTK',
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

# The games MNG Launcher's game pages serve, and which pages each has (tools/builder_jobs/tabs.py TABS; the window shows
# these only: launcher/ Model.swift gamePages). Ocarina of Time (user 2026-11-13): Controls, Storage and Saves;
# its Settings and Mods are not written for it yet.
PAGE_GAMES = {**GAMES, OOT.id: OOT, ACNH.id: ACNH, EOW.id: EOW, ODYSSEY.id: ODYSSEY, XC3.id: XC3, MVDK.id: MVDK,
              WONDER.id: WONDER, SSBU.id: SSBU, OT0.id: OT0, ORI.id: ORI}
# 诊断模式 (2026-11-13) was removed 2026-11-15 (user: "去掉诊断模式 快速启动 默认带诊断"): a quick App starts with its
# diagnostics itself (games/oot/app/launcher.m).
PAGES = {'totk': ('settings', 'mods', 'controls', 'storage', 'saves'),
         'botw': ('settings', 'mods', 'controls', 'storage', 'saves'),
         'oot': ('controls', 'storage', 'saves'),
         'acnh': ('controls', 'storage', 'saves'),
         'eow': ('controls', 'storage', 'saves'),
         'odyssey': ('controls', 'storage', 'saves'),
         'xc3': ('controls', 'storage', 'saves'),
         'mvdk': ('storage', 'saves'),
         'wonder': ('storage', 'saves'),
         'ssbu': ('storage', 'saves'),
         'ot0': ('storage', 'saves'),
         'ori': ('storage', 'saves')}
