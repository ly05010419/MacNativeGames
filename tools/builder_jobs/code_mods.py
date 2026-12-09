"""The code patches of the player's mods in a full build, as the old window put them in (tools/builder/controller_mods
_build_library / _compose, S5.4): Tears of the Kingdom with an update file, and Ocarina of Time (2026-12-04), the mods whose code is switched on on the
Mods page composed into one --mod folder, and their record written only when the build succeeded (an empty set is
recorded too, so a build after the code was switched off clears it). The rules stay in tools/builder/mod_code.py."""
from functools import partial
from pathlib import Path

from tools.builder_jobs import repo


def compose(plan, home):
    """(['--mod', folder] or [], the writer to call with the app after a successful build, or None)."""
    from tools.builder import controller_mods, mod_code, mod_tools
    from tools.builder.games import PAGE_GAMES
    game = plan.get('game')
    if not ((game == 'totk' and plan.get('update')) or game in mod_code.CODE_GAMES):   # Ocarina of Time: its dump holds the update
        return [], None
    spec, version = PAGE_GAMES[game], controller_mods.LATEST[game]
    if not mod_tools.supported(repo.REPO, spec, version):
        return [], None
    library = controller_mods._library(repo.REPO, spec, version, Path(home) / 'Library/Application Support/MacNativeGames')
    folder, record = mod_code.compose(library, mod_code.planned(library, game, True))
    return (['--mod', str(folder)] if folder else []), partial(mod_code.write_record, library.root, record)


def pending(plan, home, app):
    """True when the app was built with other code mods than the Mods page switches on now (mod_code.pending): then dropped
    files make a full build, which merges them, not an express update, which keeps the app's code (2026-12-04: the Mods
    page said "build again" and the build page ran an express update of the same code)."""
    from tools.builder import controller_mods, mod_code, mod_tools
    from tools.builder.games import PAGE_GAMES
    game = plan.get('game')
    if not ((game == 'totk' and plan.get('update')) or game in mod_code.CODE_GAMES):
        return False
    spec, version = PAGE_GAMES[game], controller_mods.LATEST[game]
    if not mod_tools.supported(repo.REPO, spec, version):
        return False
    library = controller_mods._library(repo.REPO, spec, version, Path(home) / 'Library/Application Support/MacNativeGames')
    return mod_code.pending(library, Path(app))


# Games whose express update makes main again with other code mods (update_runtime.py --code-mod / --no-code-mod,
# games/oot/build.py code_steps; user 2026-12-07): switching a code mod on or off needs no full build there.
UPDATE_MERGES = ('oot',)


def update_arguments(game, home, app):
    """([update_runtime.py arguments], the writer to call with the app after a successful update) when the app was built
    with other code mods than the Mods page switches on now, else ([], None): --code-mod <the composed folder>, or
    --no-code-mod when none is on any more."""
    if game not in UPDATE_MERGES or not pending({'game': game}, home, app):
        return [], None
    extra, writer = compose({'game': game}, home)   # (['--mod', <folder>] or [], writer)
    return (['--code-mod', extra[1]] if extra else ['--no-code-mod']), writer

