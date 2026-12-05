"""Run HWDE's own tests from ordinary repository discovery, in a process of their own.

Until story S2 they were pytest and nothing in this repository ran them — the gate is
`unittest discover -s tests` — so the 48 tests that hold the ABI gate shut were outside the usual check.
They are unittest now, and this runs them.

The child process is for the same reason TMNT's is (tests/test_tmnt_source.py): HWDE's tests import its
scripts by module name (`abi_gate`, `abi_report`, `support`), and games/aoc ships the same host with
scripts of the same names, so in one process the first copy loaded wins. A child also keeps HWDE's
`sys.path.insert` out of the root suite.

Three of HWDE's tests read the game's own `main` and need capstone; they skip unless HWDE_MAIN points at
the decompressed image (runtime/tools/nso.py). The rest, including every negative test of the gate, run
anywhere.
"""
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
TESTS = ROOT / 'games/hwde/tests'


def run_child(tests_dir, extra=()):
    return subprocess.run([sys.executable, '-m', 'unittest', 'discover', '-s', str(tests_dir),
                           '-t', str(tests_dir), *extra],
                          cwd=ROOT, capture_output=True, text=True, timeout=900)


@unittest.skipUnless(TESTS.is_dir(), 'games/hwde is not in this checkout')
class HwdeTests(unittest.TestCase):
    def test_hwde_tests_pass_in_their_own_process(self):
        run = run_child(TESTS)
        self.assertEqual(run.returncode, 0, run.stdout[-4000:] + run.stderr[-8000:])
        self.assertRegex(run.stderr, r'Ran [1-9]\d* tests?')     # something ran, not an empty discovery

    def test_the_child_reports_a_failure_instead_of_swallowing_it(self):
        """The bridge is only worth having if a broken test inside it fails the root suite. This copies
        HWDE's tests, breaks one assertion in the copy, and checks this test's own mechanism goes red."""
        import shutil
        import tempfile
        work = ROOT / 'games/hwde/tests'
        tmp = tempfile.TemporaryDirectory()     # not enterContext(): this repo's python3 is 3.9, which has none
        self.addCleanup(tmp.cleanup)
        copy = Path(tmp.name) / 'tests'
        shutil.copytree(work, copy, ignore=shutil.ignore_patterns('__pycache__'))
        broken = copy / 'test_s1_gate.py'
        text = broken.read_text()
        marker = "    def test_the_donor_profile_folder_was_not_copied(self):"
        self.assertIn(marker, text)
        broken.write_text(text.replace(
            marker, marker + "\n        raise AssertionError('deliberate break, to prove the bridge reports')", 1))
        run = run_child(copy)
        self.assertNotEqual(run.returncode, 0, 'a broken test inside the child passed the bridge')
        self.assertIn('deliberate break, to prove the bridge reports', run.stderr)

    def test_hwde_writes_unittest_like_every_other_game_here(self):
        """What this file exists for: pytest-only tests cannot join `unittest discover`."""
        files = sorted(p for p in TESTS.glob('test_*.py'))
        self.assertTrue(files)
        for path in files:
            text = path.read_text()
            self.assertNotIn('import pytest', text, f'{path.name} is pytest again: the gate would skip it')
            self.assertIn('unittest', text, path.name)


if __name__ == '__main__':
    unittest.main()
