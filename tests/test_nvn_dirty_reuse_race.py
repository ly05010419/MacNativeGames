"""The dirty-page tracker (nvn_dirty.c, nvn_dirty_reg.inc) against a pool that ends while it is being asked about.

A player's Tears of the Kingdom crashed in nvn_dirty_since (December 2026): the game finalized the pool on another thread
between the function's two lookups. tests/nvn_dirty_reuse_race.c stops every function of the tracker at each of its atomic
operations in turn, finalizes the pool there (and gives its slot to another pool, or registers the memory again), and
checks the answer, the pages' protection and that nothing stays held; then the same at random moments. A write that
faulted just before the pool ended, or before its memory was registered again, must not end the game (found by this test,
failing once in many runs). Built against every different text the tracker has in some game: each game's copy with the
switches of its Makefile. Runs on macOS with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1]
TRACKER = 'third_party/d2r_gfx/gfx/nvn/nvn_dirty.c'
HARNESS = Path(__file__).with_name('nvn_dirty_reuse_race.c')
CLANG = ['xcrun', 'clang', '-std=gnu11']


def preprocessed(tracker, switches):
    return subprocess.run([*CLANG, '-E', '-P', *switches, str(tracker)], check=True, capture_output=True, text=True).stdout


def switch_sets(makefile):
    """The switches the tracker is compiled with. games/totk builds several games: none, or each of its switches."""
    found = sorted(set(re.findall(r'-DGAME_\w+=1', makefile.read_text(encoding='utf-8'))))
    return [[], *([s] for s in found)] if makefile.parent.name == 'totk' else [found]


def variants(pool):
    """[(tracker, switches, what the preprocessor makes of it, names of the games with that text)], one for each text."""
    found = [(m.parent / TRACKER, s) for m in sorted(REPO.glob('games/*/Makefile')) if (m.parent / TRACKER).exists()
             for s in switch_sets(m)]
    different = {}
    for (tracker, switches), text in zip(found, pool.map(lambda v: preprocessed(*v), found)):
        game = ' '.join([str(tracker.relative_to(REPO / 'games')).split('/')[0], *switches])
        different.setdefault(text, (tracker, switches, text, []))[3].append(game)
    return list(different.values())


def run_race(tracker, switches, text, seconds=0.5):
    """(exit code, output) of the harness built against that tracker."""
    has = [f'-D{macro}' for macro, function in (('HAS_RUNS', 'nvn_dirty_runs_since'), ('HAS_MARK', 'nvn_dirty_mark'))
           if re.search(rf'\b{function}\([^;{{]*\)\s*\{{', text)]
    out = Path(tempfile.mkdtemp())
    try:
        exe = out / 'race'
        built = subprocess.run([*CLANG, '-O1', '-g', '-Wall', '-Werror', f'-DDIRTY_C="{tracker}"', f'-DRANDOM_SECONDS={seconds}',
                                *has, *switches, str(HARNESS), '-o', str(exe)], capture_output=True, text=True)
        if built.returncode:
            return built.returncode, built.stderr
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr
    finally:
        shutil.rmtree(out, ignore_errors=True)


@unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS with clang')
class ReuseRace(unittest.TestCase):
    def test_every_tracker_at_every_moment(self):
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            tested = variants(pool)
            results = list(pool.map(lambda v: run_race(*v[:3]), tested))
        self.assertGreaterEqual(len(tested), 3, 'the copies of games/totk, games/cp77 and shared')
        for (_, _, _, games), (code, out) in zip(tested, results):
            with self.subTest(games=', '.join(games)):
                self.assertEqual(code, 0, out[-2000:])
                self.assertRegex(out, r'(?m)^ok: \d{4,} runs; \d+ calls and \d+ writes while the pool was finalized \d+ times$')


if __name__ == '__main__':
    unittest.main()
