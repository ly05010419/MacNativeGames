"""Every file in a game's runtime/ folder is compiled into its program, or its Makefile says by name that it is not.

Five Makefiles (games/totk with ten programs, oot, ark, cp77, fefw) listed the runtime's files one by one. A service added to
shared/runtime and linked into every game's folder was therefore in the other games only: the photo service (7b5ea13a,
2026-12-22) had tests that passed for every game, and was missing from the programs of Tears of the Kingdom, Breath of the
Wild and Ocarina of Time. The Makefiles now take the folder's contents, as the other games' did.

make is asked what it would do (make -n: printed, nothing is made)."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = re.compile(r'(?<![\w/])runtime/([\w.]+\.(?:c|m|S))\b')
#: Where a Makefile names the files that are not in its program, or not in every one.
NAMES = re.compile(r'^(?:RUNTIME_SRC|NOT_IN_IT|SOME_PROGRAMS)\s*:?=((?:[^\n]*\\\n)*[^\n]*)', re.M)
PREFIXES = [f'{name}_PREFIX=/deps/{name.lower()}' for name in ('OPUS', 'VPX', 'DAV1D')]
IPHONE = 'frontend_ios.m'


def sources(folder):
    return {f.name for f in folder.iterdir() if f.suffix in ('.c', '.m', '.S')}


def commands(game, target):
    """What make would run for the target, with every table there that the packaging makes from the player's files."""
    absent = []
    with tempfile.TemporaryDirectory() as work:
        while True:
            done = subprocess.run(['make', '-n', '-B', '-k', target, f'WORK={work}', 'PY=python3', *PREFIXES,
                                   *(a for x in absent for a in ('-o', x))], cwd=game, capture_output=True, text=True,
                                  env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1'})
            if not done.returncode: return done.stdout.replace('\\\n', ' ').split('\n')
            more = set(re.findall(r"No rule to make target [`']([^']+)'", done.stderr)) - set(absent)
            if not more: raise AssertionError(f'{game.name} {target}: {done.stderr[-2000:]}')
            absent += sorted(more)


def program(game, target):
    """The runtime files in the target's program: those of the command that names loader.c, or, where each file is compiled
    by itself, of all those commands."""
    clang = [c for c in commands(game, target) if 'clang' in c and SOURCE.search(c)]
    main = [c for c in clang if 'loader.c' in SOURCE.findall(c)]
    if len(main) != 1: raise AssertionError(f'{game.name} {target}: {len(main)} commands name loader.c')
    alone = re.search(r'\s-c\s', main[0])
    return [f for c in (clang if alone else main) if not alone or re.search(r'\s-c\s', c) for f in SOURCE.findall(c)]


def targets(game):
    """games/totk makes a program for each of its games, the others one."""
    text = (game / 'Makefile').read_text()
    return sorted(set(re.findall(r'^(build/totk-native[\w-]*):', text, re.M))) or ['runtime' if re.search(r'^runtime:', text, re.M) else 'all']


@unittest.skipUnless(shutil.which('make'), 'no make')
class RuntimeSources(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.games = [g for g in sorted((ROOT / 'games').iterdir()) if (g / 'Makefile').is_file() and (g / 'runtime/loader.c').exists()]
        jobs = [(g, t) for g in cls.games for t in targets(g)]
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool: cls.programs = list(zip(jobs, pool.map(lambda job: program(*job), jobs)))
        cls.folder = {g: sources(g / 'runtime') for g in cls.games}

    def test_each_program_has_the_whole_folder_but_what_is_named(self):
        self.assertGreater(len(self.programs), 40)
        for (game, target), files in self.programs:
            named = set(re.findall(r'[\w.]+\.(?:c|m|S)\b', ' '.join(NAMES.findall((game / 'Makefile').read_text()))))
            with self.subTest(game=game.name, program=target):
                self.assertEqual(len(files), len(set(files)), 'a file twice')
                self.assertEqual(self.folder[game] - set(files) - named, set(), 'in runtime/, not in the program, not named in the Makefile')

    def test_what_every_game_has_is_in_every_program(self):
        common = {f for f in sources(ROOT / 'shared/runtime') if sum(f in self.folder[g] for g in self.games) >= len(self.games) - 1} - {IPHONE}
        self.assertLessEqual({'account_defaults.c', 'album_service.c', 'console_pages.c', 'ipc.c'}, common)
        for (game, target), files in self.programs:
            with self.subTest(game=game.name, program=target): self.assertEqual((common & self.folder[game]) - set(files), set())


if __name__ == '__main__':
    unittest.main()
