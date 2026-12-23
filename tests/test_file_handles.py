"""Closing file system handles (2026-12-14, after PR #2564), in every runtime copy and every game built from one.

A host file whose descriptor is 0 is a file like any other (fs_host.c keeps whether a slot is open, not "fd > 0"),
and every close checks its handle and frees the slot under one lock. A close of a handle that is not open still stops
the game: PR #2564 had it print a warning and go on, which leaves the game running with a file another close took away
and sends no report. The reason now says what the slot held and which threads closed it
(shared/runtime/handle_close.h), so a reported "close invalid file handle" names the double close.

tests/test_file_handles.c drives fs_host.c through the calls the game makes; tests/test_handle_close.c includes romfs.c
or aoc_romfs.c and closes their handles. Whatever else those files call is linked to stubs made here from the linker's
list of missing symbols, which stop the test if one is called.
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GAMES = ROOT / 'games'

# games/totk/Makefile: one runtime builds these games (GAME_TOTK_RT on every compile)
TOTK_GAMES = {
    'totk 1.2.1': ['-DTOTK_GAME_V121=1'], 'totk 1.4.3': ['-DTOTK_GAME_V143=1'],
    'botw 1.6.0': ['-DGAME_BOTW=1', '-DGAME_BOTW160=1'], 'botw 1.9.0': ['-DGAME_BOTW=1', '-DGAME_BOTW190=1'],
    'bananza': ['-DGAME_DKB=1', '-DGAME_NS2=1'], 'pokopia': ['-DGAME_POKOPIA=1', '-DGAME_NS2=1'],
    'totk ns2': ['-DGAME_TOTK2=1', '-DGAME_NS2=1'],
}
ADD_ON_GAMES = ('botw 1.6.0', 'botw 1.9.0', 'bananza')   # games/totk/runtime/aoc_romfs.c: GAME_BOTW or GAME_DKB
MISSING = re.compile(r'^\s+"_([A-Za-z_][A-Za-z0-9_]*)", referenced from:', re.M)
# Headers a port's build writes from the player's game (games/<game>/scripts/prepare_runtime.py), as stand-ins
GENERATED = {
    'romfs_config.h': '#define ROMFS_IMAGE_SIZE 0ULL\n#define ROMFS_IMAGE_SHA256 ""\n#define ROMFS_INDEX_SHA256 ""\n',
    'control_config.h': '#define GAME_SUPPORTED_LANGUAGES 0x1u\n#define GAME_SAVE_SIZE 0x100000LL\n'
                        '#define GAME_SAVE_JOURNAL_SIZE 0x100000LL\n',
    'xcx_version_config.h': '#define TOTK_GAME_VERSION "1.0.0"\n#define TOTK_GAME_DIR "v100"\n',
    'addons_config.h': '#define UNICORN_AOC_COUNT 0\n#define UNICORN_AOC_ROWS {0}\n',
}


def game_define(game):
    """Its Makefile's GAME_DEFINE (tests/test_game_define.py keeps one in every game's Makefile)."""
    found = re.search(r'^GAME_DEFINE\s*:?=\s*([^#\n]*)', (GAMES / game / 'Makefile').read_text(), re.M)
    return found.group(1).split() if found else []


def version_define(game):
    """The VERSION_DEFINE its Makefile makes for the newest of its VERSIONS (ot0, pokesv, xc3), when it has one."""
    text = (GAMES / game / 'Makefile').read_text()
    versions = re.search(r'^VERSIONS\s*:=\s*(.+)$', text, re.M)
    define = re.search(r'^VERSION_DEFINE\s*:=\s*-D(\w+?)_GAME_\$\(shell echo \$\(VERSION\)', text, re.M)
    return [f'-D{define.group(1)}_GAME_{versions.group(1).split()[-1].upper()}'] if versions and define else []


def runtimes():
    """(name, game folder, defines) for every game built from a runtime with fs_host.c and romfs.c."""
    out = [(name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *defines]) for name, defines in TOTK_GAMES.items()]
    out += [(game, GAMES / game, [*game_define(game), '-DGAME_NS2=1']) for game in ('oot', 'fefw', 'cp77')]
    out.append(('ark', GAMES / 'ark', game_define('ark')))
    for fs_host in sorted(GAMES.glob('*/runtime/fs_host.c')):
        game = fs_host.parent.parent.name
        if fs_host.is_symlink() and 'shared/runtime' in os.readlink(fs_host):
            out.append((game, GAMES / game, [*game_define(game), *version_define(game)]))
    return out


def compiler():
    return shutil.which('clang') or shutil.which('cc')


def run(args, **kw):
    return subprocess.run([str(a) for a in args], capture_output=True, text=True, **kw)


def build(folder, name, sources, flags, libraries=()):
    """Compiles and links sources; a symbol they need and do not define gets a stub that stops the program."""
    cc, objects = compiler(), []
    for i, (source, extra) in enumerate(sources):
        obj = folder / f'{name}-{i}.o'
        made = run([cc, '-c', '-std=c11', '-O0', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                    *flags, *extra, source, '-o', obj])
        if made.returncode:
            return None, f'compile {Path(source).name}: {made.stderr[-3000:]}'
        objects.append(obj)
    exe = folder / name
    linked = run([cc, *objects, *libraries, '-o', exe])
    if linked.returncode:
        missing = sorted(set(MISSING.findall(linked.stderr)))
        if not missing:
            return None, f'link: {linked.stderr[-3000:]}'
        stubs = folder / f'{name}-stubs.c'
        stubs.write_text('#include <stdio.h>\n#include <stdlib.h>\n' + ''.join(
            f'void {s}(void) {{ fputs("FAIL: the test called {s}, which it does not stub\\n", stderr); abort(); }}\n'
            for s in missing))
        made = run([cc, '-c', stubs, '-o', folder / f'{name}-stubs.o'])
        linked = run([cc, *objects, folder / f'{name}-stubs.o', *libraries, '-o', exe])
        if made.returncode or linked.returncode:
            return None, f'link with stubs: {made.stderr[-1500:]}{linked.stderr[-1500:]}'
    return exe, ''


def includes(game_folder):
    # not the game's build/ folder: a local build's headers would make the result differ from a clean checkout's
    found = [game_folder / 'runtime', game_folder / 'third_party/d2r_gfx/gfx/nvn/include']
    return [f'-I{p}' for p in found if p.is_dir()]


def check(job):
    """Builds and runs one test for one game: '' when it passes, else what went wrong."""
    kind, name, game_folder, defines = job
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        generated = folder / 'generated'
        generated.mkdir()
        for header, text in GENERATED.items():
            (generated / header).write_text(text)
        flags = [*defines, *includes(game_folder), f'-I{generated}']
        if kind == 'files':
            sources = [(ROOT / 'tests/test_file_handles.c', []), (game_folder / 'runtime/fs_host.c', [])]
        else:
            source = game_folder / 'runtime' / ('aoc_romfs.c' if kind == 'add-on' else 'romfs.c')
            sources = [(ROOT / 'tests/test_handle_close.c',
                        [f'-DHANDLE_SOURCE="{source}"', *(['-DTEST_AOC=1'] if kind == 'add-on' else [])])]
        exe, problem = build(folder, 'test', sources, flags)
        if not exe:
            return f'{kind} {name}: {problem}'
        profile = folder / 'profile'
        profile.mkdir()
        env = {**os.environ, 'TOTK_PROFILE_DIR': str(profile), 'PSV_PROFILE_DIR': str(profile)}
        ran = run([exe], env=env, stdin=subprocess.DEVNULL, timeout=60)
        if ran.returncode or 'pass:' not in ran.stdout:
            return f'{kind} {name}: exit {ran.returncode}: {(ran.stdout + ran.stderr)[-2000:]}'
    return ''


class CloseFileSystemHandles(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not compiler():
            raise unittest.SkipTest('A C compiler is required')

    def run_jobs(self, jobs):
        self.assertTrue(jobs)
        with ThreadPoolExecutor(max_workers=4) as pool:
            problems = [p for p in pool.map(check, jobs) if p]
        self.assertEqual(problems, [], '\n\n'.join(problems))

    def test_host_files_and_folders_in_every_game(self):
        self.run_jobs([('files', name, folder, defines) for name, folder, defines in runtimes()])

    def test_romfs_files_in_every_game(self):
        self.run_jobs([('romfs', name, folder, defines) for name, folder, defines in runtimes()])

    def test_add_on_content(self):
        self.run_jobs([('add-on', name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *TOTK_GAMES[name]]) for name in ADD_ON_GAMES])

    def test_the_list_covers_every_copy(self):
        """Every game folder whose runtime has its own fs_host.c, or links the shared one, is in runtimes()."""
        listed = {folder for _, folder, _ in runtimes()}
        for fs_host in GAMES.glob('*/runtime/fs_host.c'):
            self.assertIn(fs_host.parent.parent, listed, fs_host)

    def test_no_close_stops_without_saying_what_the_slot_held(self):
        """A close of a handle that is not open goes through handle_close_fail, in every copy (OoT's aoc_romfs.c too,
        which OoT does not build), and nothing turns it into a warning."""
        found = run(['git', '-C', ROOT, 'grep', '-n', '-e', 'runtime_fail("close invalid', '-e', 'runtime_warn_invalid_close',
                     '--', 'games', 'shared'])
        self.assertEqual(found.stdout, '')


if __name__ == '__main__':
    unittest.main()
