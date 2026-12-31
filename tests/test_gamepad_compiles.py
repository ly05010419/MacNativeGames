"""The shared controller file (shared/runtime/gamepad.m) compiles for every game that has it, without an unused function.

A function that only mouse mode calls went into the shared code on 2026-12-29 (9683b1d73). Echoes of Wisdom has no mouse mode
and compiles its runtime with -Werror: nobody could package it from the code update after that (nine reports of the site,
2257 to 2336), and no test compiled the file for a game but the Zelda ones."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]


def game_defines(game):
    line = re.search(r'^GAME_DEFINE\s*:?=\s*([^#\n]*)', (game / 'Makefile').read_text(), re.M)
    return line.group(1).split() if line else None


def compile_gamepad(game):
    done = subprocess.run(['xcrun', 'clang', *game_defines(game), '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                           '-Wno-deprecated-declarations', '-Ithird_party/d2r_gfx/gfx/nvn/include', '-Iruntime', '-fsyntax-only',
                           'runtime/gamepad.m'], cwd=game, capture_output=True, text=True)
    return game.name, done.returncode, [l for l in done.stderr.splitlines() if 'error:' in l]


@unittest.skipUnless(sys.platform == 'darwin', 'needs the Mac frameworks')
class EveryGame(unittest.TestCase):
    def test_the_shared_controller_file_compiles(self):
        games = [p.parent.parent for p in sorted((ROOT / 'games').glob('*/runtime/gamepad.m')) if (p.parent.parent / 'Makefile').is_file()]
        self.assertGreater(len(games), 25)
        self.assertEqual([g.name for g in games if not game_defines(g)], [])
        with ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
            failed = {name: errors[:3] for name, code, errors in pool.map(compile_gamepad, games) if code}
        self.assertEqual(failed, {})


if __name__ == '__main__':
    unittest.main()
