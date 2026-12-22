"""The stack of a new thread (svcMapMemory), in every game: taken from any memory the console's kernel allows.

nn::os::CreateThread maps the stack a game hands it into the stack region. A game may declare that stack as a static array,
which lies in the program's own writable data. Until 2026-12-22 twenty-five of forty-one runtimes knew only the heap and the
alias region: nn::os tried its 64 places, gave up and stopped the game with "original SDK Break" (a player's report, 708:
Echoes of Wisdom when it started its amiibo reader). The other sixteen had each learnt it on their own.

Each game's real services.c is built with that game's switches and driven by tests/stack_moves.c.
macOS on Apple silicon with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from test_file_handles import GAMES, GENERATED, game_define, includes  # noqa: E402
from test_play_report import games  # noqa: E402
from test_writeback_pool_end import MISSING, clang, stand_ins  # noqa: E402

HARNESS = ROOT / 'tests/stack_moves.c'
#: What games/mj2013/scripts/prepare_mj2013.py writes for that program, as far as its svc_memory.c reads it.
TABLES = {'runtime_tables.h': '#define GAME_TITLE_ID 0ULL\n'}


def every_game():
    """[(name, the file with its svcMapMemory, clang switches)]"""
    found = [(name, folder / 'runtime/services.c', [*map(str, defines), *includes(folder)]) for name, folder, defines in games()]
    # a program written with libnx: the same calls in a file of its own
    folder = GAMES / 'mj2013'
    return [*found, ('mj2013', folder / 'runtime/svc_memory.c', [*game_define('mj2013'), *includes(folder), '-DSVC_MEMORY'])]


def loads_modules(source, switches):
    """How many arguments this game's runtime_ro_query takes; 0 when it loads no modules while it runs."""
    text = clang('-E', '-P', *switches, source).stdout
    call = re.search(r'\bif\s*\(\s*runtime_ro_query\s*\(([^()]*)\)', text)
    return len(call.group(1).split(',')) if call else 0


def build_and_run(game):
    """(exit code, output) of the harness with that game's system calls."""
    name, source, switches = game
    with tempfile.TemporaryDirectory() as out:
        out = Path(out)
        for header, text in {**GENERATED, **TABLES}.items():
            (out / header).write_text(text)
        switches = ['-std=gnu11', '-O0', '-w', *switches, f'-I{out}']
        arguments = loads_modules(source, switches)
        objects = []
        for file, more in ((source, []), (HARNESS, [f'-DLOADED_MODULES={arguments}'] if arguments else [])):
            objects.append(out / f'{file.stem}.o')
            made = clang(*switches, *more, '-c', file, '-o', objects[-1])
            if made.returncode:
                return made.returncode, f'{file.name}: {made.stderr[-1500:]}'
        libraries, exe = ['-framework', 'CoreFoundation'], out / 'harness'
        missing = set(MISSING.findall(clang(*objects, *libraries, '-o', exe).stderr))
        (out / 'rest.s').write_text(stand_ins(missing, objects))   # the other parts of the runtime: they answer nothing
        linked = clang(*objects, out / 'rest.s', *libraries, '-o', exe)
        if linked.returncode:
            return linked.returncode, linked.stderr[-1500:]
        ran = subprocess.run([str(exe)], capture_output=True, text=True, errors='replace', timeout=60)
        return ran.returncode, ran.stdout + ran.stderr


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class ThreadStacks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            cls.games = every_game()
            cls.results = list(pool.map(build_and_run, cls.games))

    def test_every_game(self):
        self.assertGreater(len(self.games), 40)
        for (name, _, _), (code, output) in zip(self.games, self.results):
            with self.subTest(game=name):
                self.assertEqual(code, 0, output[:1500])
                self.assertRegex(output, r'(?m)^ok: \d{3,} checks, 0 wrong$')

    def test_a_refusal_is_named_once(self):
        """nn::os stops the game without a word about the memory; the log says which stack it was, once for its 64 tries."""
        for (name, _, _), (_, output) in zip(self.games, self.results):
            with self.subTest(game=name):
                named = re.findall(r"a thread's stack cannot be mapped from (\S+)", output)
                self.assertIn('main+0x0', named)   # its code
                self.assertIn('main+0x8000', named)   # its locked data
                self.assertEqual(len(named), len(set(named)))


if __name__ == '__main__':
    unittest.main()
