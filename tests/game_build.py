"""How a game compiles a source file it shares with other games (unification, 2026-12-10).

Shared files (links to shared/) keep each game's own lines behind #if defined(GAME_<X>). A test that compiles such a
file passes the game's macros, as its Makefile does (game_define); a test that reads one reads the game's view of it
(game_view): the file with its own macro defined and every other game's identity macro undefined, resolved by unifdef.
"""
import functools
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAMES = ROOT / 'games'
FAMILY = {'GAME_BOTW', 'GAME_TOTK', 'GAME_NS2'}   # games/totk's builds set these themselves
C_FAMILY = {'.c', '.h', '.m', '.mm', '.S', '.s', '.inc', '.metal', '.cpp', '.hpp'}   # what the preprocessor reads


@functools.lru_cache(maxsize=None)
def game_define(game):
    """The -D flags of games/<game>/Makefile's GAME_DEFINE (tests/test_game_define.py), [] without one."""
    mk = GAMES / game / 'Makefile'
    m = re.search(r'^GAME_DEFINE := ([^#\n]*)', mk.read_text(), re.M) if mk.is_file() else None
    return m.group(1).split() if m else []


@functools.lru_cache(maxsize=None)
def identity_macros():
    """Every game's identity macro: the ones its Makefile's GAME_DEFINE passes, and the one GAME_<X> a game_version.h
    defines that is not games/totk's family."""
    found = set()
    for gv in GAMES.glob('*/runtime/game_version.h'):
        own = set(re.findall(r'^#define (GAME_[A-Z0-9_]+) 1\b', gv.read_text(), re.M)) - FAMILY
        if len(own) == 1:
            found |= own
    for mk in GAMES.glob('*/Makefile'):
        found |= {f[2:].split('=')[0] for f in game_define(mk.parent.name) if f.startswith('-D')}
    return frozenset(found - FAMILY)


def game_view(game, path):
    """The text of path as games/<game> compiles it (game None: as a game with no branch of its own in it)."""
    own = [f[2:].split('=')[0] for f in game_define(game) if f.startswith('-D')] if game else []
    others = sorted(identity_macros() - set(own))
    args = ['unifdef'] + [f'-D{m}=1' for m in own] + [f'-U{m}' for m in others] + [str(path)]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode not in (0, 1):
        raise RuntimeError(f'unifdef {path}: {r.stderr.strip()}')
    return r.stdout


def game_text(path):
    """A file's text as it is compiled: a game's file (games/<game>/...) as that game compiles it; a file of shared/ as
    the games without a branch of their own in it compile it (every game's identity macro undefined); any other as it is."""
    path = Path(path).absolute()
    if path.suffix not in C_FAMILY:
        return path.read_text()
    for top, game in ((GAMES, True), (ROOT / 'shared', False)):
        try:
            rel = path.relative_to(top)
        except ValueError:
            continue
        return game_view(rel.parts[0] if game else None, path)
    return path.read_text()


def without(path, *games):
    """path's text with the named games' own branches taken out (their identity macros undefined) and every other
    conditional left as it is: a file of games/totk that games/oot compiles too, read without games/fefw's lines."""
    macros = [f[2:].split('=')[0] for g in games for f in game_define(g) if f.startswith('-D')]
    if not macros or Path(path).suffix not in C_FAMILY:
        return Path(path).read_text()
    r = subprocess.run(['unifdef', *[f'-U{m}' for m in macros], str(path)], capture_output=True, text=True)
    if r.returncode not in (0, 1):
        raise RuntimeError(f'unifdef {path}: {r.stderr}')
    return r.stdout
