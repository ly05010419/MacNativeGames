"""The dirty-page tracking's retirement race (nvn_dirty.c; nxnative af616f54): tests/nvn_dirty_retire_race.c compiled
against every different text nvn_dirty.c has in some game. A pool retired between nvn_dirty_protect's lookup and its
first page-state change must end untracked and writable. Where a pool has one range, the retirement must have been held
off by the slot mutex (the harness says which case it saw, with no timed sleep deciding it); where it can have several,
g_rdying is the guard and either case is right. Runs on macOS with clang (mach, Darwin's mprotect behaviour); skipped
elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_nvn_dirty_reuse_race import variants   # noqa: E402

HARNESS = Path(__file__).with_name('nvn_dirty_retire_race.c')


def run_race(dirty, *defines):
    """(exit code, output) of the harness built against dirty with defines."""
    out = Path(tempfile.mkdtemp())
    try:
        exe = out / 'race'
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-g', '-Wall', f'-DDIRTY_C="{dirty}"', *defines,
                        str(HARNESS), '-o', str(exe)], check=True, capture_output=True, text=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        return r.returncode, r.stdout + r.stderr
    finally:
        shutil.rmtree(out, ignore_errors=True)


@unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS with clang')
class RetireRace(unittest.TestCase):
    def test_every_tracker(self):
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            tested = variants(pool)
            results = list(pool.map(lambda v: run_race(v[0], *v[1]), tested))
        guarded_by_the_mutex = 0
        for (_, _, text, games), (code, out) in zip(tested, results):
            with self.subTest(games=', '.join(games)):
                self.assertEqual(code, 0, out)
                self.assertIn('ok', out.splitlines(), out)
                if 'g_rdying' not in text:
                    self.assertIn('the retirement was held off by the slot mutex', out.splitlines(), out)
                    guarded_by_the_mutex += 1
        self.assertGreaterEqual(guarded_by_the_mutex, 2, 'the trackers of games/totk and shared where a pool has one range')


if __name__ == '__main__':
    unittest.main()
