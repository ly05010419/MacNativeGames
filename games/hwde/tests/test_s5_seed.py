"""The prewarm seed that ships with the app: it exists, it is well formed, and it is this game's.

Until 2026-12-02 the seed was an empty placeholder, so a fresh install built every pipeline it met while
the player waited: the clean build's own session loaded 183 shader libraries and created 161 render
pipelines on the submit thread with `prewarmed and used: 0 / 0 / 0`. An empty seed is the state this
checks against, because it is the one the port actually shipped in.
"""
import re
import sys
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
SEED = GAME / 'runtime/games/0100AE00096EA000/pso_manifest.tsv'
sys.path.insert(0, str(GAME / 'scripts'))


def lines():
    return SEED.read_text().splitlines()


class Seed(unittest.TestCase):
    def test_the_seed_is_not_empty(self):
        rows = [l for l in lines() if l and not l.startswith('#')]
        self.assertGreater(len(rows), 100, 'the prewarm seed is empty or nearly so; a new install warms up nothing')

    def test_every_row_passes_the_seeder_s_own_check(self):
        """Checked with pso_seed's own validator rather than a second reading of the format: a row the
        host would skip without a word is exactly what the seeder refuses to write, and a seed edited by
        hand afterwards has to meet the same bar."""
        import pso_seed
        L = pso_seed.layout()
        for n, line in enumerate(lines(), 1):
            if not line or line.startswith('#'): continue
            wrong = pso_seed.check(line, L)          # returns what is wrong, or None
            if wrong: self.fail(f'{SEED.name} line {n}: {wrong}')

    def test_no_row_is_repeated(self):
        rows = [l for l in lines() if l and not l.startswith('#')]
        self.assertEqual(len(rows), len(set(rows)), 'the seed repeats a row, so the warm-up would build it twice')

    def test_the_header_names_every_source_with_its_digest(self):
        """A seed is merged from recorded sessions, and which ones has to be readable years later."""
        head = [l for l in lines() if l.startswith('# source ')]
        self.assertTrue(head, 'the seed does not say which recordings it was merged from')
        for l in head:
            self.assertRegex(l, r'^# source \d+ \S+ sha256 [0-9a-f]{64}$', f'source line without a digest: {l}')

    def test_the_seed_stays_under_the_limit_it_is_never_cut_to_fit(self):
        """pso_seed refuses to write more than --max-lines (1,500 by default) and never trims to fit, so a
        seed at the limit is a decision somebody has to take, not something that happens quietly."""
        self.assertLessEqual(len(lines()), 1500, 'the seed is over the default limit; raising it is a decision')

    def test_the_shader_rows_name_keys_of_this_game(self):
        rows = [l.split('\t') for l in lines() if l.startswith('S\t')]
        self.assertTrue(rows)
        for r in rows:
            self.assertRegex(r[1], r'^[0-9a-f]{16}_b$', f'not a shader key: {r[1]}')
            self.assertIn(r[2], [str(i) for i in range(6)], f'not a stage: {r[2]}')


if __name__ == '__main__':
    unittest.main()
