"""Run the slow AppKit settings probe separately, preserving normal unittest discovery; and the games' own tests
(games/<game>/tests), each from its game's folder in a process of its own, as their READMEs run them."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
# The games whose own tests CI runs (the group "games"). Ocarina of Time's since 2026-12-07: three of them had failed on
# main for three weeks unseen (32fd23c9), because nothing ran games/oot/tests.
GAME_TESTS = ('oot', 'dave', 'jamboree', 'cp77')
# The core tests are shared out over jobs that run side by side: all 493 files in one job took 20 to 25 minutes, by how fast
# GitHub's Mac was, and one run was cut off at its limit after the last test had passed (2026-12-15).
CORE_GROUPS = ('core-1', 'core-2')
GROUPS = (*CORE_GROUPS, 'settings', 'games')


def group_of(module):
    """The group a test module runs in: by its name alone, so a new test file needs no list and is in one group only."""
    if module == 'test_settings_panel':
        return 'settings'
    return CORE_GROUPS[zlib.crc32(module.encode()) % len(CORE_GROUPS)]


def select(suite, group):
    selected = unittest.TestSuite()
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            selected.addTest(select(test, group))
        elif group_of(type(test).__module__) == group:
            selected.addTest(test)
    return selected


def run_games():
    """Each listed game's tests from its folder, a process each (their module names repeat the root suite's)."""
    failed = []
    for game in GAME_TESTS:
        print(f'== games/{game}/tests', flush=True)
        env = {**os.environ, 'PYTHONPATH': str(ROOT)}
        done = subprocess.run([sys.executable, '-B', '-m', 'unittest', 'discover', '-s', 'tests', '-v'],
                              cwd=ROOT / 'games' / game, env=env)
        if done.returncode:
            failed.append(game)
    if failed:
        sys.exit('failed: ' + ', '.join(failed))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('group', choices=GROUPS)
    args = parser.parse_args()
    if args.group == 'games':
        run_games()
        sys.exit(0)
    suite = select(unittest.defaultTestLoader.discover(str(ROOT/'tests')), args.group)
    if not suite.countTestCases():
        sys.exit('No tests selected')
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    sys.exit(not result.wasSuccessful())
