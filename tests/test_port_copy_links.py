"""A port that builds in a copy of its folder in the work folder (Ori, Mario vs. Donkey Kong, Wonder) gets every file its
links name: since 3964c8a2 (2026-11-22) runtime/movie_pace.h and others are links into the repository's shared/, and
rsync -l copied them as links that point nowhere in the copy (2026-12-01: found by Luigi's Mansion 3's copy, then shown
for Ori's). tools/port_app/adapter.resolve_outside_links puts their files in."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from tools.port_app import adapter  # noqa: E402

COPIED = ('ori', 'mvdk', 'wonder')   # the ports that build in a copy of their folder


def outside_links(game):
    root = (REPO / 'games' / game).resolve()
    found = []
    for top, dirs, files in os.walk(root):
        for name in dirs + files:
            path = Path(top) / name
            if path.is_symlink() and root not in path.resolve().parents:
                found.append(path.relative_to(root))
    return found


class CopyLinks(unittest.TestCase):
    def copy(self, game, tree):
        subprocess.run(['rsync', '-rlpD', '--checksum', '--exclude=__pycache__', '--exclude=/build', '--exclude=/extracted',
                        '--exclude=/rewritten', f'{REPO / "games" / game}/', f'{tree}/'], check=True)
        return adapter.resolve_outside_links(REPO / 'games' / game, tree,
                                             skip=('build', 'extracted', 'rewritten', '.venv', 'tooling', 'analysis'))

    def test_every_copied_port_gets_the_files_its_links_name(self):
        for game in COPIED:
            links = outside_links(game)
            self.assertTrue(links, f'{game}: no link into shared/ any more? then this test can name another case')
            with tempfile.TemporaryDirectory() as t, self.subTest(game):
                tree = Path(t) / game
                resolved = self.copy(game, tree)
                self.assertEqual(sorted(resolved), sorted(p.as_posix() for p in links))
                for rel in links:
                    copied = tree / rel
                    self.assertFalse(copied.is_symlink(), rel)
                    self.assertEqual(copied.read_bytes(), (REPO / 'games' / game / rel).read_bytes(), rel)

    def test_a_second_copy_keeps_the_files_time(self):
        with tempfile.TemporaryDirectory() as t:
            tree = Path(t) / 'ori'
            self.copy('ori', tree)
            first = (tree / 'runtime/movie_pace.h').stat().st_mtime_ns
            self.copy('ori', tree)   # rsync puts the link back; the file returns with the same time
            self.assertEqual((tree / 'runtime/movie_pace.h').stat().st_mtime_ns, first)

    def test_without_it_the_copy_points_nowhere(self):
        with tempfile.TemporaryDirectory() as t:
            tree = Path(t) / 'ori'
            subprocess.run(['rsync', '-rlpD', f'{REPO / "games/ori"}/runtime/', f'{tree}/runtime/'], check=True)
            self.assertFalse((tree / 'runtime/movie_pace.h').exists())   # dangling: what the builds had

    def test_the_copying_builds_call_it(self):
        self.assertIn('adapter.resolve_outside_links(source, tree, skip=GENERATED)', (REPO / 'games/ori/build.py').read_text())
        for game in ('mvdk', 'wonder'):
            self.assertIn('resolve_outside_links(GAME_DIR, tree,', (REPO / f'games/{game}/scripts/build_{game}.py').read_text())


if __name__ == '__main__':
    unittest.main()
