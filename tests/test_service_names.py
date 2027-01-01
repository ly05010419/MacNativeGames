"""A service a console refuses a game is refused, not the end of the game (shared/runtime/ipc.c sm).

Newer SDKs' socket library asks the service manager for the system's bsd:s, then bsd:a, and takes bsd:u when it is told no. No
game's access list (main.npdm) has the first two: 12 games read on 2026-12-23, each has bsd:u alone. Our service manager ended
the game at the first name (website crash report 1363: Animal Crossing 3.0.3, turning its network on). Any other name nobody
answers still ends the game with the name in its log.

The libraries ask in one of two ways, CMIF and TIPC; a TIPC client reads the session and the result at fixed places of the
answer, so a refusal keeps the session's place, with no session in it. The refusal of 2026-12-23 was tested in CMIF's words
only: Animal Crossing 3.0.3 asks in TIPC's, took it for "given, session 0" and ended as it closed that (reports 2406, 2407).

Each game's real ipc.c is built with that game's switches and asked in the library's own words.
macOS on Apple silicon with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_file_handles import GAMES, GENERATED, game_define, includes  # noqa: E402
from test_play_report import games  # noqa: E402
from test_writeback_pool_end import MISSING, clang, stand_ins  # noqa: E402

HARNESS = Path(__file__).resolve().parent / 'service_names.c'
REFUSED = '0x1015 none'    # sm: module 21, description 8, not allowed


def asked(game):
    """(name, what a game's service manager answered to the library's three names, to a name nobody has)."""
    name, folder, defines = game
    with tempfile.TemporaryDirectory() as out:
        out = Path(out)
        for header, text in GENERATED.items():
            (out / header).write_text(text)
        switches = ['-std=gnu11', '-O0', '-w', *map(str, defines), *includes(folder), f'-I{out}', f"-I{folder / 'runtime'}"]
        objects = []
        for source in (HARNESS, folder / 'runtime/ipc.c'):
            objects.append(out / f'{len(objects)}.o')
            made = clang(*switches, '-c', source, '-o', objects[-1])
            if made.returncode:
                return name, f'{source.name}: {made.stderr[-1500:]}', ''
        exe = out / 'names'
        missing = set(MISSING.findall(clang(*objects, '-o', exe).stderr))
        (out / 'rest.s').write_text(stand_ins(missing, objects))   # the other parts of the runtime: they answer nothing
        clang('-c', out / 'rest.s', '-o', out / 'rest.o')
        linked = clang(*objects, out / 'rest.o', '-o', exe)
        if linked.returncode:
            return name, linked.stderr[-1500:], ''
        run = [subprocess.run([str(exe), *names], capture_output=True, text=True, timeout=60)
               for names in (('bsd:s', 'bsd:a', 'bsd:u'), ('zzz:u',))]
    return name, run[0].stdout, run[1].stdout + run[1].stderr


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'needs macOS on Apple silicon')
class NamesAConsoleRefuses(unittest.TestCase):
    def test_every_game(self):
        every = games() + [('mj2013', GAMES / 'mj2013', game_define('mj2013'))]
        self.assertEqual({folder.name for _, folder, _ in every}, {p.parent.parent.name for p in GAMES.glob('*/runtime/ipc.c')})
        with ThreadPoolExecutor(8) as pool:
            for name, sockets, unknown in pool.map(asked, every):
                with self.subTest(game=name):
                    self.assertEqual(sockets.splitlines(), [f'bsd:s {REFUSED}', f'bsd:s tipc {REFUSED}', f'bsd:a {REFUSED}', f'bsd:a tipc {REFUSED}',
                                                            'bsd:u 0 given', 'bsd:u tipc 0 given'])
                    self.assertIn('the game ends: IPC service not implemented', unknown)
                    self.assertIn('"zzz:u" not implemented', unknown)


if __name__ == '__main__':
    unittest.main()
