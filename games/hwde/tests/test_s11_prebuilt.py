"""The prebuilt programs this repository carries are the ones SHA256SUMS names, and the check that says so works.

S11 put two ahead-of-time compiled programs in prebuilt/macos-arm64/: nx_extract (2026-12-03) and the shader
translator (2026-12-04). build_hwde.verify_prebuilt() is what a build runs before staging either of them, and on
2026-12-03 it was left comparing the WHOLE of SHA256SUMS with the contents of dmsh_xlate/ alone -- so the moment
nx_extract got a line, the check failed on a correct tree. Nothing noticed for a day, because no test ran it and
no full build happened in between. These tests run it.
"""
import hashlib
import shutil
import sys
import unittest
from pathlib import Path

from support import GAME, Case


class Prebuilt(Case):
    def setUp(self):
        super().setUp()
        sys.path.insert(0, str(GAME / 'scripts'))
        import build_hwde
        self.build_hwde = build_hwde

    def test_the_tree_passes_its_own_check(self):
        """The real prebuilt folder, as committed: every digest right and no file unaccounted for."""
        self.build_hwde.verify_prebuilt()

    def test_every_listed_file_exists_and_is_outside_dmsh_xlate_too(self):
        """SHA256SUMS covers both programs, and the one that is not in dmsh_xlate/ is covered as well: that is
        the case the broken comparison could not express."""
        root = GAME / 'prebuilt/macos-arm64'
        listed = {rel for _, rel in (l.split('  ', 1) for l in (root / 'SHA256SUMS').read_text().splitlines())}
        self.assertIn('nx_extract', listed)
        self.assertIn('dmsh_xlate/dmsh_xlate', listed)
        for rel in listed:
            self.assertTrue((root / rel).is_file(), rel)

    def test_a_stray_file_in_the_translator_folder_is_caught(self):
        """What the set comparison is for: a file inside dmsh_xlate/ that SHA256SUMS does not name."""
        root = self.tmp / 'prebuilt/macos-arm64'
        shutil.copytree(GAME / 'prebuilt/macos-arm64', root)
        (root / 'dmsh_xlate/planted').write_bytes(b'x')
        self.patch(self.build_hwde, 'GAME', self.tmp)
        with self.assertRaises(ValueError) as raised:
            self.build_hwde.verify_prebuilt()
        self.assertIn('dmsh_xlate/planted', str(raised.exception))

    def test_a_changed_byte_is_caught(self):
        root = self.tmp / 'prebuilt/macos-arm64'
        shutil.copytree(GAME / 'prebuilt/macos-arm64', root)
        binary = root / 'dmsh_xlate/dmsh_xlate'
        data = bytearray(binary.read_bytes()); data[-1] ^= 1; binary.write_bytes(bytes(data))
        self.patch(self.build_hwde, 'GAME', self.tmp)
        with self.assertRaises(ValueError):
            self.build_hwde.verify_prebuilt()

    def test_the_translator_is_the_one_the_chain_locks(self):
        """The program in the tree is the one dmsh_chain.lock names, by its own digest and by its source."""
        root = GAME / 'prebuilt/macos-arm64'
        lock = dict(l.rstrip('\n').split('\t', 1)
                    for l in (GAME / 'runtime/gfx/tools/dmsh_chain.lock').read_text().splitlines()
                    if '\t' in l and not l.startswith('#'))
        digest = hashlib.sha256((root / 'dmsh_xlate/dmsh_xlate').read_bytes()).hexdigest()[:16]
        self.assertEqual(lock['dmsh_xlate'], digest)
        self.assertEqual(lock['xlate_source'], '5e6362881fe70ffc')


if __name__ == '__main__':
    unittest.main()
