"""The adapter the MNG Launcher would call: it refuses what does not fit this game instead of dropping it.

The launcher hands every port the same arguments. Two of them do not fit a merged 1G+1U card whose build writes its
own font, and dropping either silently would build something other than what was asked for: a separate update file
would be ignored, and a fonts folder would hide that the launcher and the port disagree about this game.
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
BUILD = GAME / 'build.py'


def run(*args):
    with tempfile.TemporaryDirectory() as d:
        return subprocess.run([sys.executable, str(BUILD), 'card.xci', '--work', d, '-o', f'{d}/x.app', *args],
                              capture_output=True, text=True)


class Adapter(unittest.TestCase):
    def test_a_separate_update_is_refused_with_its_reason(self):
        r = run('-k', 'prod.keys', '--update', 'u.nsp')
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('merged card', r.stderr + r.stdout)

    def test_fonts_are_refused_because_this_build_reads_none(self):
        for flag in ('--firmware', '--shared-fonts'):
            r = run('-k', 'prod.keys', flag, 'somewhere')
            self.assertNotEqual(r.returncode, 0, flag)
            self.assertIn('NO_FONTS_PASSED', r.stderr + r.stdout, flag)

    def test_without_keys_it_says_so_before_doing_anything(self):
        r = run()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('prod.keys', r.stderr + r.stdout)

    def test_it_never_reads_the_keys_itself(self):
        """Keys travel as a path to scripts/extract_hwde.py, which keeps them in memory in nx_extract. The adapter
        opening the file would be a copy of somebody's keys in a place nobody asked for."""
        text = BUILD.read_text()
        self.assertNotIn('read_text', text)
        self.assertNotIn('read_bytes', text)
        self.assertNotIn('open(', text)

    def test_the_two_halves_stay_apart_in_the_work_folder(self):
        text = BUILD.read_text()
        self.assertIn("work / 'extract', work / 'build'", text)
        self.assertIn('extract_hwde.py', text)
        self.assertIn('build_hwde.py', text)


if __name__ == '__main__':
    unittest.main()
