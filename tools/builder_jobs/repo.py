"""build_app.py imported once, as the one source of what the games are and how their files are read (title IDs, the
Switch 2 dump layout, the shared fonts check). Importing it reads its expected-value files and runs nothing else."""
import importlib.util
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
BUILD_APP = REPO / 'build_app.py'
UPDATE_RUNTIME = REPO / 'update_runtime.py'
SHADER_UPDATE = REPO / 'shader_update.py'

_module = None


def build_app():
    global _module
    if _module is None:
        spec = importlib.util.spec_from_file_location('mng_build_app', BUILD_APP)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        _module = module
    return _module


# The app each game builds into: the names build_app.py gives them (APPS; Ocarina of Time in games/oot/build.py).
GAMES = {
    'totk': 'Tears of the Kingdom',
    'tk2': 'Tears of the Kingdom NS2',   # build_app.py APPS['tk2']: the Nintendo Switch 2 Edition, from its .nup (2026-12-11)
    'bw2': 'Breath of the Wild NS2',   # APPS['bw2']: the Nintendo Switch 2 Edition, from its .nup (2026-12-16)
    'botw': 'Breath of the Wild',
    'oot': 'Ocarina of Time',
    'fefw': "Fire Emblem Fortune's Weave",   # games/fefw/build.py APP_BUNDLE_NAME (no ':' in .app or backup folder names)
    'dkb': 'Donkey Kong Bananza',
    'pkp': 'Pokémon Pokopia',
    'dread': 'Metroid Dread',
    'tmnt': "TMNT Shredder's Revenge",
    'acnh': 'Animal Crossing New Horizons',   # games/acnh/build.py APP_NAME
    'eow': 'The Legend of Zelda Echoes of Wisdom',   # games/eow/build.py APP_NAME
    'odyssey': 'Super Mario Odyssey',   # games/odyssey/build.py APP_NAME
    # The first four of the community ports the Launcher builds besides those (user 2026-12-01: "加入 建议第一批"), each
    # through its own games/<game>/build.py
    'xc3': 'Xenoblade Chronicles 3',   # games/xc3/game.json name (build.py APP_NAME)
    'kirby': 'Kirby and the Forgotten Land',   # games/kirby/build.py APP_NAME (scripts/package_native_app.py's display name)
    'mvdk': 'Mario vs. Donkey Kong',   # games/mvdk/build.py APP_NAME (scripts/build_mvdk.py)
    'wonder': 'Super Mario Bros. Wonder',   # games/wonder/build.py APP_NAME (scripts/build_wonder.py)
    # The second batch (user 2026-12-01: "第一档 加入"), each through its own games/<game>/build.py
    'ssbu': 'Super Smash Bros. Ultimate',   # games/ssbu/build.py APP_NAME (scripts/build_ssbu.py)
    'ot0': 'Octopath Traveler 0',   # games/ot0/build.py APP_NAME (scripts/build_ot0.py)
    'ori': 'Ori and the Blind Forest',   # games/ori/build.py APP_NAME (scripts/build_ori.py: the app's name)
    # The third batch (2026-12-01), each through its own games/<game>/build.py, which runs the README's steps
    'pokesv': 'Pokemon Violet',   # games/pokesv/build.py APP_NAME (Makefile APP)
    'pla': 'Pokemon Legends Arceus',   # games/pla/build.py APP_NAME (Makefile APP)
    'unicorn': 'Unicorn Overlord',   # games/unicorn/build.py APP_NAME (app/Info.plist CFBundleExecutable)
    'by3': 'Bayonetta 3',   # games/by3/build.py APP_NAME (Makefile APP)
    'alc': 'Astral Chain',   # games/alc/build.py APP_NAME (Makefile APP)
    'lm3': "Luigi's Mansion 3",   # games/lm3/build.py APP_NAME (Makefile CFBundleName)
    'p5r': 'Persona 5 Royal',   # games/p5r/build.py APP_NAME (scripts/package_app.py NAME)
    'mk8dx': 'Mario Kart 8 Deluxe',   # games/mk8dx/build.py APP_NAME (scripts/package_app.py NAME), 2026-12-09
    'splr': 'Splatoon Raiders',   # build_app.py APPS['splr'], from its .nup or dump folder (PR #2598, 2026-12-21)
    'jamboree': 'Super Mario Party Jamboree',   # games/jamboree/build.py APP_NAME
    'ark': 'ARK Survival Evolved',   # games/ark/runtime/game_version.h GAME_NAME (games/ark/build.py APP_NAME)
}
OOT_TITLE = '0400486024DEC000'   # build_app.main_ns2
FEFW_TITLE = '04007EF01F8AE000'
CP77_TITLE = '0400DDB020648000'   # games/cp77; not in GAMES until the launcher catalog lists it
# The base title IDs of the ports added 2026-12-01 (their updates and add-ons are told by build_app.title_kind)
PORT_TITLES = {'010074F013262000': 'xc3',      # games/xc3/game.json title_id
               '01004D300C5AE000': 'kirby',    # games/kirby/scripts/build_kirby.py TITLE_ID
               '0100B99019412000': 'mvdk',     # games/mvdk/assets/expected-v1.0.1.json title_id
               '010015100B514000': 'wonder',   # games/wonder/assets/expected-v1.0.0.json title_id
               '01006A800016E000': 'ssbu',     # games/ssbu/assets/expected-v13.0.2.json title_id
               '01005270232F2000': 'ot0',      # games/ot0/assets/expected-v1.0.5.json title_id
               '010061D00DB74000': 'ori',      # games/ori/scripts/build_ori.py TITLE
               '01008F6008C5E000': 'pokesv',   # games/pokesv/assets/expected-v4.0.0.json title_id (Violet)
               '01001F5010DFA000': 'pla',      # games/pla/assets/expected-v1.1.1.json title_id
               '010054B01AD92000': 'unicorn',  # games/unicorn/assets/expected-v1.05.json title_id (Asia)
               '01004A4010FEA000': 'by3',      # games/by3/assets/expected-v1.2.0.json title_id
               '01007300020FA000': 'alc',      # games/alc/assets/expected-v1.0.1.json title_id
               '0100DCA0064A6000': 'lm3',      # games/lm3/build.py TITLE (scripts/extract_exefs.py BASE_TITLE)
               '01004B10157F2000': 'p5r',      # games/p5r/build.py RELEASES: Asia / Europe (the pins' release)
               '01005CA01580E000': 'p5r',      # and America (the same main, games/p5r/README.md)
               '0100965017338000': 'jamboree',  # games/jamboree/assets/expected-2.3.0.json title_id
               '0100D4A00B284000': 'ark'}      # games/ark/runtime/game_version.h GAME_TITLE_ID

# The games/ folders each game's Mac build reads (Breath of the Wild: Tears of the Kingdom's code and its own shader list;
# Bananza, Pokopia and the Nintendo Switch 2 Editions of the two: Tears of the Kingdom's code and their own
# assets). tools/launcher_source.py carries every game's folders (the union), so the expected file build_app.py reads of
# every Switch 2 game when it is imported, games/totk2/assets/expected-v1.4.3.json among them, is always there.
GAME_FOLDERS = {'totk': ('totk',), 'tk2': ('totk', 'totk2'), 'bw2': ('totk', 'botw2'), 'botw': ('totk', 'botw'), 'oot': ('oot', 'totk'), 'fefw': ('fefw',), 'dkb': ('totk', 'dkb'),
                'pkp': ('totk', 'pokopia'), 'dread': ('dread',), 'tmnt': ('tmnt',), 'acnh': ('acnh',), 'eow': ('eow',),
                'odyssey': ('odyssey',), 'xc3': ('xc3',), 'kirby': ('kirby',), 'mvdk': ('mvdk',), 'wonder': ('wonder',),
                'ssbu': ('ssbu',), 'ot0': ('ot0',), 'ori': ('ori',),
                'pokesv': ('pokesv',), 'pla': ('pla',), 'unicorn': ('unicorn',), 'by3': ('by3',), 'alc': ('alc',),
                'lm3': ('lm3',),
                # Persona 5 Royal's scripts/build_p5r.py runs Arceus's extract_exefs.py and extract_app_icon.py
                # (PLA_SCRIPTS) and Echoes of Wisdom's merge_romfs.py (EOW_SCRIPTS)
                'p5r': ('p5r', 'pla', 'eow'),
                # Mario Kart 8 Deluxe's scripts/build_mk8dx.py runs Arceus's extract_exefs.py, extract_shared_fonts.py
                # and extract_app_icon.py (its RomFS merge imports Arceus's merge_romfs.py) and Odyssey's shader seed tool
                # and library precompiler
                'mk8dx': ('mk8dx', 'pla', 'odyssey'),
                'ark': ('ark',),
                'splr': ('totk', 'splr'),
                # Super Mario Party Jamboree's build.py reads the game file with Super Mario Bros. Wonder's scripts; its
                # totk_shader_rt.h is a link into games/aocx (its port notes, third_party/COPIES.md)
                'jamboree': ('jamboree', 'wonder', 'aocx')}


def game_of_title(title):
    """'totk', 'botw', 'oot', 'dkb', 'pkp', 'acnh' (and the other community ports) or None for a title ID (16 hex digits) of a base, update or add-on."""
    b = build_app()
    title = title.upper()
    if title == OOT_TITLE:
        return 'oot'
    if title == FEFW_TITLE:
        return 'fefw'
    if title == CP77_TITLE:
        return 'cp77'
    if title in b.NS2:
        return b.NS2[title]['version']
    application, _ = b.title_kind(title)
    if application == '0100FE701475A000':
        return 'tmnt'
    if application == '010093801237C000':
        return 'dread'
    if application == '01006F8002326000':
        return 'acnh'
    if application == '01008CF01BAAC000':
        return 'eow'
    if application == '0100000000010000':
        return 'odyssey'
    if application == '0100152000022000':   # games/mk8dx/assets/expected-4.0.1.json title_id
        return 'mk8dx'
    if application in PORT_TITLES:
        return PORT_TITLES[application]
    return b.TITLES.get(application)
