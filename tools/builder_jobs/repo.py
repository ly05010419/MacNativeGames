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
    'botw': 'Breath of the Wild',
    'oot': 'Ocarina of Time',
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
}
OOT_TITLE = '0400486024DEC000'   # build_app.main_ns2
# The base title IDs of the ports added 2026-12-01 (their updates and add-ons are told by build_app.title_kind)
PORT_TITLES = {'010074F013262000': 'xc3',      # games/xc3/game.json title_id
               '01004D300C5AE000': 'kirby',    # games/kirby/scripts/build_kirby.py TITLE_ID
               '0100B99019412000': 'mvdk',     # games/mvdk/assets/expected-v1.0.1.json title_id
               '010015100B514000': 'wonder',   # games/wonder/assets/expected-v1.0.0.json title_id
               '01006A800016E000': 'ssbu',     # games/ssbu/assets/expected-v13.0.2.json title_id
               '01005270232F2000': 'ot0',      # games/ot0/assets/expected-v1.0.5.json title_id
               '010061D00DB74000': 'ori'}      # games/ori/scripts/build_ori.py TITLE

# The games/ folders each game's Mac build reads (Breath of the Wild: Tears of the Kingdom's code and its own shader list;
# Bananza and Pokopia: Tears of the Kingdom's code and their own assets). tools/launcher_source.py carries these alone.
GAME_FOLDERS = {'totk': ('totk',), 'botw': ('totk', 'botw'), 'oot': ('oot', 'totk'), 'dkb': ('totk', 'dkb'),
                'pkp': ('totk', 'pokopia'), 'dread': ('dread',), 'tmnt': ('tmnt',), 'acnh': ('acnh',), 'eow': ('eow',),
                'odyssey': ('odyssey',), 'xc3': ('xc3',), 'kirby': ('kirby',), 'mvdk': ('mvdk',), 'wonder': ('wonder',),
                'ssbu': ('ssbu',), 'ot0': ('ot0',), 'ori': ('ori',)}

# Games this repository builds from the command line (games/<folder>/build.py) that the Launcher does not (user
# 2026-11-22: "去掉 WORLDEND SYNDROME", only from the Launcher; "去掉 塞尔达传说 御天之剑 HD"). Both ran .NET programs,
# which a Launcher, carrying no .NET SDK, cannot build. A file of one is named and left out, not taken for another game.
NOT_IN_LAUNCHER = {'01002DA013484000': ('The Legend of Zelda: Skyward Sword HD', '塞尔达传说 御天之剑 HD', 'games/ss'),
                   '010048900CF64000': ('WORLDEND SYNDROME', 'WORLDEND SYNDROME', 'games/worldend')}


def game_of_title(title):
    """'totk', 'botw', 'oot', 'dkb', 'pkp', 'acnh' (and the other community ports) or None for a title ID (16 hex digits) of a base, update or add-on."""
    b = build_app()
    title = title.upper()
    if title == OOT_TITLE:
        return 'oot'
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
    if application in PORT_TITLES:
        return PORT_TITLES[application]
    return b.TITLES.get(application)
