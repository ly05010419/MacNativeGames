"""The replay thread waits for a slow encode stage and gives up only on one that does not move (nvn_encode_fifo.h).

In four player reports of December 2026 (770, 861, 862, 1121) the game ended itself because the encode stage had not caught
up within 2 s. In one of them it had taken 1.2 s for one packet shortly before, and come back by itself.

tests/encode_wait.m is built with each game's whole nvn_mtl.m; the encoder and the clock are stand-ins, so the minutes that
pass here take a moment. macOS with clang and a Metal 4 SDK; skipped elsewhere."""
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
from test_writeback_pool_end import build, games, metal4_sdk  # noqa: E402

HARNESS = Path(__file__).with_name('encode_wait.m')
GAVE_UP = 42   # the harness's exit code
COMES_BACK = {'slow': 'one call of 20 s', 'stopped': 'the whole process stands still for 1,000 s meanwhile', 'steady': '40 calls of 5 s'}


def run(program, case, home):
    r = subprocess.run([str(program), case], capture_output=True, text=True, errors='replace', timeout=60, env={**os.environ, 'HOME': str(home)})
    return r.returncode, r.stdout + r.stderr[-1500:]


def results(game, out):
    """{case: (exit code, output)}, or {'build': …} when it does not build."""
    code, program = build(game, out, HARNESS)
    return {case: run(program, case, out) for case in (*COMES_BACK, 'stuck')} if code == 0 else {'build': (code, program)}


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64' and shutil.which('xcrun') and metal4_sdk(),
                     'macOS on Apple silicon with a Metal 4 SDK')
class SlowEncodeStage(unittest.TestCase):
    def test_every_game(self):
        tested = games()
        self.assertGreaterEqual(len(tested), 38)
        with tempfile.TemporaryDirectory() as out, ThreadPoolExecutor(os.cpu_count()) as pool:
            found = list(pool.map(lambda game: results(game, out), tested))
        for (name, _, _), result in zip(tested, found):
            for case, (code, output) in result.items():
                with self.subTest(game=name, case=case):
                    if case == 'stuck':
                        self.assertEqual(code, GAVE_UP, output[-1500:])
                        self.assertIn('the encode stage has been closing a pass', output)
                        self.assertIn('for 30 s', output)
                        continue
                    self.assertEqual(code, 0, output[-1500:])
                    self.assertRegex(output, r'(?m)^ok: (\d+) of \1 calls, ')
                    # one line in the log says what took so long, however often the wait looks
                    self.assertEqual(output.count('for 2 s; waiting'), 0 if case == 'stopped' else 1, output[-1500:])


if __name__ == '__main__':
    unittest.main()
