"""games/botw/scripts/extract_aoc_romfs.py: what stopped hactool is in the error (the site's reports 957-960)."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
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


class TitleKeys(unittest.TestCase):
    """hactool gets no title keys, so it never reads the player's own list, where an entry written twice stops it (the
    site's report 1921)."""

    def test_hactool_is_given_an_empty_list(self):
        ask = ('import sys; sys.path.insert(0, sys.argv[1]); import extract_aoc_romfs as x; from pathlib import Path; t = Path(sys.argv[2]); '
               'x.record_offset = lambda r: 0; '
               'x.extract_one(t / "game", dict(size=4, name="n"), 1, t / "hactool", t / "keys", t)')
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'game').write_bytes(b'data')
            (tmp / 'keys').write_text('')
            (tmp / 'hactool').write_text('#!/bin/sh\nprintf %s "${MNG_TITLE_KEYS-unset}" > "$HOME/given"\necho "Error: stop"\nexit 1\n')
            (tmp / 'hactool').chmod(0o755)
            run = subprocess.run([sys.executable, '-B', '-c', ask, str(SCRIPTS), str(tmp)], capture_output=True, text=True,
                                 env=dict(os.environ, HOME=str(tmp)))
            self.assertIn('Error: stop', run.stderr)
            self.assertEqual((tmp / 'given').read_text(), os.devnull)


if __name__ == '__main__':
    unittest.main()
