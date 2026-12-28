"""An update that does not merge says why (shared/scripts/merge_failure.py): the site's 19 reports up to 2026-12-25 said
only "BKTR verification failed", and hactool's own words stayed on the player's Mac."""
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'shared/scripts'))
import merge_failure  # noqa: E402

GOOD = ''.join(f'        Level {i} (GOOD):\n' for i in range(5))
SIGNATURES = 'Fixed-Key Signature (FAIL):\nNPDM Signature (FAIL):\n'


class Why(unittest.TestCase):
    def test_the_level_that_failed_is_named(self):
        said = merge_failure.why(SIGNATURES + GOOD + '        Level 5 (FAIL):\n', 0)
        self.assertIn('hactool exit 0: Level 5 (FAIL):)', said)
        self.assertNotIn('Signature', said)                 # always printed, never the reason
        self.assertIn('dump both again', said)
        self.assertIn('重新导出', said)

    def test_a_program_that_ended_without_a_reason_gives_its_last_words(self):
        self.assertIn('hactool exit 1: one; two)', merge_failure.why('zero\none\n\ntwo\n', 1))
        self.assertIn('hactool exit -9: no output)', merge_failure.why('', -9))

    def test_no_key_and_no_flood(self):
        said = merge_failure.why('Error: ' + 'ab' * 16 + '\n' + ''.join(f'Error: {i}\n' for i in range(50)), 1)
        self.assertNotIn('ab' * 16, said)
        self.assertLess(len(said), 600)

    def test_every_script_that_merges_an_update_says_it(self):
        found = [p for p in sorted(ROOT.glob('games/*/*/*.py')) if '--basenca=' in p.read_text(errors='replace')]
        self.assertGreaterEqual(len(found), 6)
        for path in found:
            with self.subTest(path=str(path.relative_to(ROOT))):
                text = path.read_text()
                self.assertIn('merge_failure.why(', text)
                self.assertNotIn("'BKTR verification failed'", text)


if __name__ == '__main__':
    unittest.main()
