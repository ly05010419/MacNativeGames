"""Random Miis come from the Mii library in the game's files, never from us.

A game asks nn::mii::Database::BuildRandom, which on a console is the mii:e service: the same library in another process.
Mario Kart 8 Deluxe's runtime answered it with its own random numbers and its own table of the values each field may have;
one number of the table was wrong, so the library refused one Mii in 25 and the title's demo race ended the game (a player's
report, 851). The game's own test did not see it: it checked the Miis against the same table.
shared/runtime/mii_library.h now lets the library make them, in every game that answers the call.

Each game's real runtime_override() is built with that game's switches (tests/mii_library.c). macOS on Apple silicon with
clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_play_report import games, with_lookup  # noqa: E402

PROGRAM = Path(__file__).with_name('mii_library.c')
#: The games whose library is asked for a random Mii; in the others the call would go to the mii:e service, which only
#: Tomodachi Life has (games/tomodachi/runtime/mii_host.c).
ANSWERED = ['mk8dx', 'ssbu', 'tmnt']


def ask(game):
    own = game[1] / 'runtime/mii_host.c'
    return game[0], with_lookup(game, PROGRAM, also=[own] if own.exists() else [])


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class RandomMiis(unittest.TestCase):
    def test_the_library_makes_them(self):
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            asked = dict(pool.map(ask, games()))
        self.assertGreater(len(asked), 35)
        for name, answer in asked.items():
            with self.subTest(game=name):
                self.assertEqual(answer, (0, 'made by the library\n' if name in ANSWERED else 'not answered\n'))


if __name__ == '__main__':
    unittest.main()
