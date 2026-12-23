"""A path means the same in every game as on the console (shared/runtime/fs_path.h, 2026-12-22).

The console's own library cleans up the path of every nn::fs call before a file system sees it: "\\" is "/", "//" is "/",
"." goes and ".." climbs. Games join a mount and a folder without looking at the slashes, and five of them had been given
a remedy each, for their RomFS alone. Pokopia writes such a path to its save ("save://G00/STGDAT01.BIN") when it copies
one place of it to another; the runtime called the path invalid, and the game closed a handle it had never been given
(reports 707 and 802).

tests/test_fs_path.c has the library's own answers. tests/fs_path_calls.c asks every game's fs_host.c and romfs.c, and its
reader of add-on content, through the calls the game makes, against three files in place of its RomFS.
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from test_file_handles import ADD_ON_GAMES, GAMES, GENERATED, TOTK_GAMES, build, compiler, includes, run, runtimes
from test_writeback_pool_end import ALSO

ROOT = Path(__file__).resolve().parents[1]
CALLS, DATA = ROOT / 'tests/fs_path_calls.c', ROOT / 'tests/fs_path_data.c'
# These stop the game at OpenDirectory("rom:/...") and say so, as games/totk does; the others list the folder.
NO_LISTING = {'lm3', 'mvdk', 'tomodachi', 'wonder'}
# GetEntryType("rom:/") is a folder on the console. The other games' romfs.c still answers "not found".
ROOT_IS_FOLDER = {'cp77', 'oot'}


def games():
    """(name, game folder, defines) for every game with a fs_host.c."""
    return runtimes() + [(name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *defines]) for name, defines in ALSO.items()]


def ask(job):
    """What went wrong for one game, or what it passed."""
    name, game_folder, defines = job
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        generated, profile = folder / 'generated', folder / 'profile'
        generated.mkdir()
        profile.mkdir()
        for header, text in GENERATED.items():
            (generated / header).write_text(text)
        runtime = game_folder / 'runtime'
        add_on = {'ark': ('ark_aoc.c', '-DTEST_ARK_ADD_ON=1')}.get(
            name, ('aoc_romfs.c', '-DTEST_ADD_ON=1') if name in (*ADD_ON_GAMES, 'botw ns2') else None)
        sources = [(CALLS, ['-DTEST_ADD_ON=1'] if add_on else []), (runtime / 'fs_host.c', []),
                   (DATA, [f'-DDATA_SOURCE="{runtime / "romfs.c"}"'])]
        if add_on:
            sources.append((DATA, [f'-DDATA_SOURCE="{runtime / add_on[0]}"', add_on[1]]))
        exe, problem = build(folder, 'test', sources, [*defines, *includes(game_folder), f'-I{generated}'])
        if not exe:
            return f'{name}: {problem}'
        env = {**os.environ, 'TOTK_PROFILE_DIR': str(profile), 'PSV_PROFILE_DIR': str(profile)}
        ran = run([exe], env=env, stdin=subprocess.DEVNULL, timeout=60)
        if ran.returncode or 'pass:' not in ran.stdout:
            wrong = '\n'.join(line[:300] for line in ran.stderr.splitlines() if 'FAIL' in line)
            return f'{name}: exit {ran.returncode}: {wrong or (ran.stdout + ran.stderr)[-3000:]}'
        outside = [str(p.relative_to(folder)) for p in folder.rglob('out.bin*')]
        return f'{name}: a file outside its mount: {outside}' if outside else ran.stdout.strip()


class ConsolePaths(unittest.TestCase):
    def test_the_answers_are_the_library_s(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'test-fs-path'
            made = run([compiler(), '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                        '-fno-sanitize-recover=all', ROOT / 'tests/test_fs_path.c', '-o', exe])
            self.assertEqual(made.returncode, 0, made.stderr)
            ran = run([exe], timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('PASS: 60 paths', ran.stdout)

    def test_every_game_reads_its_paths_so(self):
        jobs = games()
        with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
            answers = dict(zip([name for name, _, _ in jobs], pool.map(ask, jobs)))
        self.assertGreater(len(answers), 35)
        for name, answer in answers.items():
            with self.subTest(game=name):
                self.assertTrue(answer.startswith('pass: '), answer)
        silent = {name for name, _, _ in jobs if name not in TOTK_GAMES and name not in ALSO and 'folders listed' not in answers[name]}
        self.assertEqual(silent, NO_LISTING)
        self.assertEqual({name for name, answer in answers.items() if 'root a folder' in answer}, ROOT_IS_FOLDER)

    def test_no_game_reads_paths_in_a_way_of_its_own(self):
        """One fs_path.h and one romfs_path.h, in every game; nothing in them for one game alone."""
        for header in ('fs_path.h', 'romfs_path.h'):
            shared = ROOT / 'shared/runtime' / header
            self.assertNotRegex(shared.read_text(), r'#\s*if', header)
            for fs_host in sorted(GAMES.glob('*/runtime/fs_host.c')):
                with self.subTest(game=fs_host.parents[1].name, header=header):
                    self.assertEqual((fs_host.parent / header).resolve(), shared.resolve())
        for fs_host in {p.resolve() for p in GAMES.glob('*/runtime/fs_host.c')}:
            self.assertEqual(len(re.findall(r'\bfs_path_in_folder\(', fs_host.read_text())), 1, fs_host)


if __name__ == '__main__':
    unittest.main()
