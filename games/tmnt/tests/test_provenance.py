"""Keep the reviewed inventory and digests in step with the TMNT source tree."""
import hashlib
import json
import subprocess
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
MANIFEST = 'third_party/tmnt-import.json'
SHARED = GAME.parents[1].resolve() / 'shared'


class ProvenanceTests(unittest.TestCase):
    def test_inventory_and_copies(self):
        record = json.loads((GAME / MANIFEST).read_text())
        copied = record['files']
        local = set(record['local_files'])
        tracked = set(subprocess.check_output(
            ['git', 'ls-files', '-z', '--', '.'], cwd=GAME).decode().strip('\0').split('\0'))
        self.assertFalse(local.intersection(copied))
        self.assertEqual(set(copied) | local | {MANIFEST}, tracked)
        for name, source in copied.items():
            with self.subTest(file=name):
                self.assertRegex(source['commit'], r'^[a-f0-9]{40}$')
                self.assertRegex(source['source_blob'], r'^[a-f0-9]{40}$')
                self.assertTrue(source['origin'])
                path = GAME / name
                if path.is_symlink() and SHARED in path.resolve().parents:
                    # unification (2026-12-10): no longer a copy but the one shared file, which holds each game's lines
                    # behind GAME_<X>; what TMNT compiles from it is checked by tests/test_no_copied_code.py's merges
                    continue
                self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), source['sha256'])
