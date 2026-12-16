"""Every compile of a game's own code carries the game's identity macro on the command line (unification, 2026-12-10).

Files several games share (links to shared/) keep each game's own lines behind #if defined(GAME_<X>); a conditional can
come before game_version.h (which also defines the macro) is included, so the macro has to be there from the first line
of every compile, on the Mac (games/<g>/Makefile: GAME_DEFINE := -DGAME_<X>=1, in every clang command) and on iOS
(the port's define in its ios/tools build script, passed as -D<define>=1 by games/totk/ios/tools/build_port_ipa.py).
A game's tests/ compiles are left out: they build their own small programs.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAMES = ROOT / 'games'
SHARED_MACROS = {'GAME_BOTW', 'GAME_TOTK', 'GAME_NS2', 'GAME_LOADS_NRO'}   # games/totk's family (set per build by its own Makefile) and its feature switches
CLANG = re.compile(r'(xcrun clang|\$\(CLANG\))(?!\+\+)(?=\s)')


# every game has one now (games/totk's names the folder, GAME_TOTK_RT: it builds TotK, BotW, Bananza and Pokopia, each
# with its own GAME_BOTW / GAME_TOTK / GAME_NS2 ... besides); a new game without one fails, it is not added here
NOT_YET = set()


def identity(game):
    """The -D flags of the game's Makefile GAME_DEFINE as one string ('-DGAME_X=1' or several), None without one."""
    mk = game / 'Makefile'
    m = re.search(r'^GAME_DEFINE := ([^#\n]*?)\s*(#|$)', mk.read_text(), re.M) if mk.is_file() else None
    return m.group(1) if m else None


def version_macro(game):
    """The one GAME_<X> the game's runtime/game_version.h defines that is not games/totk's family, if any."""
    gv = game / 'runtime/game_version.h'
    if not gv.is_file():
        return None
    own = set(re.findall(r'^#define (GAME_[A-Z0-9_]+) 1\b', gv.read_text(), re.M)) - SHARED_MACROS
    return own.pop() if len(own) == 1 else None


def records(text):
    out, cur = [], ''
    for line in text.split('\n'):
        cur += line
        if line.endswith('\\'):
            cur = cur[:-1] + ' '
            continue
        out.append(cur)
        cur = ''
    return out


def variables(text):
    found = {}
    for rec in records(text):
        m = re.match(r'^([A-Za-z_]+)\s*[:?]?=\s*(.*)', rec)
        if m:
            found[m.group(1)] = m.group(2)
    return found


def expand(text, found, depth=0):
    if depth > 6:
        return text
    return re.sub(r'\$\(([A-Za-z_]+)\)', lambda m: expand(found.get(m.group(1), ''), found, depth + 1), text)


def compiles(text):
    found = variables(text)
    return [(rec, expand(rec, found)) for rec in records(text)
            if rec.startswith('\t') and 'tests/' not in rec and (CLANG.search(rec) or CLANG.search(expand(rec, found)))]


def games_with_identity():
    return [(g, identity(g)) for g in sorted(GAMES.iterdir()) if (g / 'Makefile').is_file() and identity(g)]


class GameDefine(unittest.TestCase):
    def test_every_game_has_one(self):
        for game in sorted(GAMES.iterdir()):
            if not (game / 'Makefile').is_file() or game.name in NOT_YET:
                continue
            with self.subTest(game=game.name):
                defines = identity(game)
                self.assertTrue(defines, f'{game.name}/Makefile: add GAME_DEFINE := -DGAME_<X>=1 as its first assignment')
                self.assertRegex(defines, r'^-DGAME_[A-Z0-9_]+=1( -DGAME_[A-Z0-9_]+=1)*$')
                macro = version_macro(game)
                if macro:
                    self.assertIn(f'-D{macro}=1', defines, f'{game.name}: game_version.h defines {macro}')
        for name in NOT_YET:
            self.assertIsNone(identity(GAMES / name), f'{name} has its GAME_DEFINE now: take it off NOT_YET')

    def test_every_compile_carries_the_identity_macro(self):
        games = games_with_identity()
        self.assertGreaterEqual(len(games), 25)
        for game, defines in games:
            text = (game / 'Makefile').read_text()
            with self.subTest(game=game.name):
                found = compiles(text)
                self.assertTrue(found, f'{game.name}/Makefile: no clang command found')
                for rec, expanded in found:
                    self.assertIn(defines, expanded,
                                  f'{game.name}/Makefile: this compile lacks $(GAME_DEFINE): {rec.strip()[:120]}')

    def test_ios_ports_define_the_same_macro(self):
        seen = 0
        for game, macro in games_with_identity():
            for script in sorted((game / 'ios/tools').glob('*.py')):
                for _name, define in re.findall(r"game='([a-z0-9]+)', define='(GAME_[A-Z0-9_]+)'", script.read_text()):
                    seen += 1
                    with self.subTest(game=game.name):
                        self.assertIn(f'-D{define}=1', macro.split(), f'{script.relative_to(ROOT)}: iOS defines '
                                                                      f'{define}, the Mac {macro}')
        self.assertGreaterEqual(seen, 5)

    def test_the_rule_catches_a_compile_without_it(self):
        text = ('GAME_DEFINE := -DGAME_X=1\nFLAGS := -O2\n'
                'a.o: a.c\n\txcrun clang $(FLAGS) -c a.c -o a.o\n'
                'b.o: b.c\n\txcrun clang $(GAME_DEFINE) -c b.c -o b.o\n')
        missing = [rec for rec, expanded in compiles(text) if '-DGAME_X=1' not in expanded]
        self.assertEqual(len(missing), 1)
        self.assertIn('a.c', missing[0])


if __name__ == '__main__':
    unittest.main()
