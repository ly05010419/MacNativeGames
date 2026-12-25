"""games/botw/scripts/extract_aoc_romfs.py: what stopped hactool is in the error (the site's reports 957-960)."""
from pathlib import Path
import subprocess
import sys
import unittest

SCRIPTS = Path(__file__).resolve().parents[1] / 'games/botw/scripts'
ASK = 'import sys; sys.path.insert(0, sys.argv[1]); from extract_aoc_romfs import failure; print(failure(sys.argv[2], 1))'


class Failure(unittest.TestCase):
    def said(self, text):
        run = subprocess.run([sys.executable, '-B', '-c', ASK, str(SCRIPTS), text], capture_output=True, text=True, cwd=SCRIPTS)
        self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout.strip()

    def test_hactools_words(self):
        text = 'NCA:\nFixed-Key Signature (FAIL): AB\n    Hash Tree Level 3 (FAIL)\n    Key ' + 'A1' * 16 + '\nError: section 0 is corrupted!\n'
        self.assertEqual(self.said(text), 'Hash Tree Level 3 (FAIL); Error: section 0 is corrupted!')

    def test_no_key_is_shown(self):
        self.assertEqual(self.said('Failed to match key ' + 'a1' * 16), 'Failed to match key <hex removed>')

    def test_the_last_line_or_the_exit_code(self):
        self.assertEqual(self.said('one\nthe last\n'), 'the last')
        self.assertEqual(self.said(''), 'exit 1, no output')


if __name__ == '__main__':
    unittest.main()
