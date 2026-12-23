"""A game's program is compiled from the content of its sources, not by their times (tools/port_app/sources.mk).

2026-12-23: the code MNG Launcher carries has the time it was committed at. A player who had built a game after that with the
Launcher before pressed the update button of the new one, and make found every object newer than the new code: the runtime was
compiled (its tables are written at each build), the graphics layer's objects stayed those of the old code. The app said the
new commit and ran a mix of two. Shown on this repository's own Persona 5 Royal work folder: 49 source files differed and
`make -n runtime` compiled none of them.

The compiler here is a stand-in that writes what it is asked for, so make's own decisions are tested, for every game."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
#: Compiled by content another way: these two compare the digest of the sources in build.py and run make -B
#: (runtime_source_digest), totk's build_app.prepare_work gives a file whose content changed the time of its copy, and dave is
#: compiled by hand in its own folder (it is in no Launcher).
OTHERWISE = {'cp77': 'build.py', 'dave': 'by hand', 'fefw': 'build.py', 'oot': 'build.py', 'totk': 'prepare_work'}
#: What a rule makes of the checkout's files for the app: objects, the program, its launcher, the translator's copy, the exported
#: pipeline lists. Not the headers and tables made of the game's files, test programs, SPIRV-Cross (its own pinned sources).
MADE = re.compile(r'^((?:\$\((?:OUT|VOUT|GFX_OUT)\)|build)/[^:=\n]*|\$\(BINARY\))\s*:(?!=)(?!\s*export\b)([^\n]*)$', re.M)
PART = re.compile(r'%\.o$|-native(?:-\$\(VERSION\))?$|\$\(BINARY\)$|/launcher$|_xlate$|/pso_manifest\.tsv$')
GIVEN = re.compile(r'(?:\$\((?:OUT|VOUT)\)|build)(?:/\$\(\w+\))?/[\w-]+\.h\b')   # the headers made of the game's files
STAND_IN = '''#!/bin/sh
# what xcrun clang / clang would write (the file after -o), and python's shader_list.py export (its last two)
if [ "$2" = export ]; then echo made > "$4"; echo made > "$5"; fi
while [ $# -gt 0 ]; do
  if [ "$1" = -o ]; then mkdir -p "$(dirname "$2")"; echo made > "$2"; fi
  shift
done
'''
CONTENT = 'source-content.sha256'


def made_in(folder):
    """The files in a build folder with their times, but the one sources.mk keeps and a game's mark of which version it was made for."""
    return {str(p.relative_to(folder)): p.stat().st_mtime_ns for p in folder.rglob('*')
            if p.is_file() and p.name != CONTENT and not p.name.startswith('version-')}


def age(folder, seconds=2):
    """Everything in the folder that much older than it is: make may see whole seconds only."""
    for p in folder.rglob('*'):
        if p.is_file():
            st = p.stat()
            os.utime(p, ns=(st.st_atime_ns - seconds * 10**9, st.st_mtime_ns - seconds * 10**9))


def makefiles():
    """Every game with a Makefile but those above: a new one is asked too."""
    return [m.parent for m in sorted((ROOT / 'games').glob('*/Makefile')) if m.parent.name not in OTHERWISE]


def rules(game):
    """(target, prerequisites) of each rule of the game's Makefile that makes a part of the app from the checkout's files."""
    return [(t.strip(), p) for t, p in MADE.findall((game / 'Makefile').read_text())
            if PART.search(t.strip()) and 'spirv-cross' not in t]


class Compile:
    """make over a game's own Makefile, with a stand-in for the compiler and a folder that has only what the packaging makes of
    the game's files (empty here). Most games compile from the checkout into WORK; the others are copied into the work folder
    and compile there, into their build/: for those a folder of links to the game's."""
    def __init__(self, game, folder):
        self.game, self.work, self.here = game, folder / 'work', game
        self.build = self.work / 'build'
        self.build.mkdir(parents=True)
        text = (game / 'Makefile').read_text()
        if not re.search(r'^OUT := \$\(WORK\)/build$', text, re.M):
            self.here = self.work
            for entry in game.iterdir():
                if entry.name not in ('.venv', 'analysis', 'build', 'extracted', 'rewritten', 'tooling', 'user-data', 'work'):
                    (self.work / entry.name).symlink_to(entry)
        tools = folder / 'bin'
        tools.mkdir()
        for name in ('xcrun', 'clang', 'dsymutil', 'py', 'python3'):
            (tools / name).write_text(STAND_IN)
            (tools / name).chmod(0o755)
        self.env = {**os.environ, 'PATH': f'{tools}:/usr/bin:/bin', 'PYTHONDONTWRITEBYTECODE': '1'}
        ask, self.given = folder / 'ask.mk', []
        targets = [t for t, _ in rules(game) if '%' not in t]
        ask.write_text('what-is-made:\n\t@echo ' + ' '.join(targets) + '\nwhat-is-given:\n\t@echo '
                       + ' '.join(sorted(set(GIVEN.findall(text)))) + '\n')
        self.targets = self.make('-f', 'Makefile', '-f', ask, 'what-is-made').split()
        for header in self.make('-f', 'Makefile', '-f', ask, 'what-is-given').split():
            (self.here / header).parent.mkdir(parents=True, exist_ok=True)
            (self.here / header).write_text('/* the game\'s */\n')
            self.given += ['-o', header]   # there, and not to be made: the rules that do read the game's files

    def make(self, *arguments):
        done = subprocess.run(['make', *map(str, arguments), f'WORK={self.work}', 'PY=py', 'CLANG=clang', 'CODEC_ARCHIVES=',
                               *(f'{name}=/deps' for name in ('OPUS_PREFIX', 'VPX_PREFIX', 'OGG_PREFIX', 'VORBIS_PREFIX', 'OPUS', 'LIBVPX'))],
                              cwd=self.here, capture_output=True, text=True, env=self.env)
        if done.returncode:
            raise AssertionError(f'{self.game.name}: {(done.stdout + done.stderr)[-1500:]}')
        return done.stdout

    def run(self):
        """What this make made, as paths in the build folder."""
        before = made_in(self.build)
        self.make('-j8', *self.given, *self.targets)
        return sorted(p for p, t in made_in(self.build).items() if before.get(p) != t)


@unittest.skipUnless(shutil.which('make') and shutil.which('shasum'), 'no make or shasum')
class EveryGame(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = Path(tempfile.mkdtemp(prefix='sources-'))
        cls.addClassCleanup(shutil.rmtree, cls.folder, ignore_errors=True)
        cls.games = makefiles()

    def three_builds(self, game):
        """What is compiled into an empty folder, again at once, and when the folder was made from other sources than these,
        all of which are older than what is in it."""
        build = Compile(game, self.folder / game.name)
        first, again = build.run(), build.run()
        content = build.build / CONTENT
        if content.is_file():
            content.write_text('of the code before\n')
        age(build.build)
        return first, again, build.run()

    def test_other_sources_are_compiled_whatever_their_times(self):
        self.assertGreater(len(self.games), 27)
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            done = list(pool.map(self.three_builds, self.games))
        for game, (first, again, other) in zip(self.games, done):
            with self.subTest(game=game.name):
                self.assertTrue(any('-native' in p for p in first), 'the program')
                self.assertTrue(any(p.endswith('.o') for p in first) or game.name == 'mj2013', 'the graphics layer')
                self.assertEqual(again, [], 'the same sources: nothing is compiled a second time')
                self.assertEqual(other, first, 'other sources: all of it')


class Rules(unittest.TestCase):
    def test_each_rule_that_makes_something_of_the_checkout_goes_by_content(self):
        for game in makefiles():
            for target, needs in rules(game):
                with self.subTest(game=game.name, rule=target):
                    self.assertIn('$(SOURCE_CONTENT)', needs.split('|')[0])

    def test_every_game_takes_the_rule_by_a_link_of_its_own(self):
        """Named by its path in tools/ it would be no part of the game's code (tools/game_code.py goes by the links in games/),
        and a change to it would offer no update; and a game copied into its work folder has no ../../tools beside the copy."""
        for game in makefiles():
            with self.subTest(game=game.name):
                self.assertRegex((game / 'Makefile').read_text(), r'(?m)^include sources\.mk\b')
                self.assertTrue((game / 'sources.mk').is_symlink(), 'one rule, not a second copy of it')
                self.assertEqual(os.readlink(game / 'sources.mk'), '../../tools/port_app/sources.mk')

    def test_the_three_that_do_it_in_build_py_do(self):
        for name in (g for g, how in OTHERWISE.items() if how == 'build.py'):
            text = (ROOT / 'games' / name / 'build.py').read_text()
            with self.subTest(game=name):
                self.assertIn('def runtime_source_digest(', text)
                self.assertRegex(text, r"cmd\.append\('-B'\)")


@unittest.skipUnless(shutil.which('make') and shutil.which('shasum'), 'no make or shasum')
class Content(unittest.TestCase):
    """sources.mk by itself, over a small game: what counts as a source, and what does not."""
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='content-'))
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)
        self.game = self.root / 'games/small'
        (self.root / 'tools/port_app').mkdir(parents=True)
        shutil.copy(ROOT / 'tools/port_app/sources.mk', self.root / 'tools/port_app/sources.mk')
        for name in ('runtime/main.c', 'third_party/layer/draw.inc', 'app/launcher.m', 'prebuilt/xlate.sha256', 'tests/test.c', 'README.md'):
            (self.game / name).parent.mkdir(parents=True, exist_ok=True)
            (self.game / name).write_text(f'{name}\n')
        (self.root / 'shared').mkdir()
        (self.root / 'shared/loader.c').write_text('shared\n')
        (self.game / 'runtime/loader.c').symlink_to('../../../shared/loader.c')
        (self.game / 'sources.mk').symlink_to('../../tools/port_app/sources.mk')
        (self.game / 'Makefile').write_text(
            'OUT := $(WORK)/build\ninclude sources.mk\nall: $(OUT)/program\n'
            '$(OUT)/program: runtime/main.c $(SOURCE_CONTENT)\n\t@test -z "$(STOP)" && echo compiled && echo made > "$@"\n')
        for f in self.root.rglob('*'):   # all of it committed long ago
            if f.is_file():
                os.utime(f, (1, 1))

    def make(self, *more):
        done = subprocess.run(['make', f'WORK={self.root / "work"}', *more], cwd=self.game, capture_output=True, text=True)
        age(self.root / 'work/build')
        return done

    def compiled(self):
        done = self.make()
        self.assertEqual(done.returncode, 0, done.stderr)
        return 'compiled' in done.stdout

    def change(self, path):
        """Other content under an old time, as in code that was committed before the game was built."""
        path.write_text(path.read_text() + 'changed\n')
        os.utime(path, (1, 1))

    def test_a_first_make_makes_the_first_rule_after_the_include(self):
        self.assertTrue(self.compiled())
        self.assertTrue((self.root / 'work/build/program').is_file())
        self.assertFalse(self.compiled())

    def test_a_source_with_other_content_and_an_old_time(self):
        self.compiled()
        for name in ('runtime/main.c', 'third_party/layer/draw.inc', 'app/launcher.m', 'prebuilt/xlate.sha256', '../../shared/loader.c'):
            with self.subTest(source=name):
                self.change(self.game / name)
                self.assertTrue(self.compiled())
                self.assertFalse(self.compiled())

    def test_a_source_added_and_one_taken_away(self):
        self.compiled()
        (self.game / 'runtime/new.c').write_text('new\n')
        self.assertTrue(self.compiled())
        (self.game / 'runtime/new.c').unlink()
        self.assertTrue(self.compiled())
        self.assertFalse(self.compiled())

    def test_what_is_not_compiled_does_not_count(self):
        self.compiled()
        for name in ('tests/test.c', 'README.md'):
            self.change(self.game / name)
        (self.game / 'runtime/.DS_Store').write_text('the Finder\'s\n')
        (self.game / 'third_party/__pycache__').mkdir()
        (self.game / 'third_party/__pycache__/x.pyc').write_text('Python\'s\n')
        for f in (self.game / 'runtime').iterdir():   # the same content with today's time, as after a new clone
            os.utime(f)
        os.utime(self.root / 'work/build/program', (time.time() + 60,) * 2)
        self.assertFalse(self.compiled())

    def test_a_make_that_stopped_half_way_is_taken_up_by_the_next(self):
        self.compiled()
        self.change(self.game / 'runtime/main.c')
        self.assertNotEqual(self.make('STOP=1').returncode, 0)
        self.assertTrue(self.compiled(), 'the program is still that of the sources before')
        self.assertFalse(self.compiled())


if __name__ == '__main__':
    unittest.main()
