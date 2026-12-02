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

    def test_it_never_opens_the_keys_file(self):
        """Keys travel as a path to scripts/extract_hwde.py, which keeps them in memory in nx_extract. The adapter
        reading them would put a copy of somebody's keys somewhere nobody asked for. (The first version of this test
        banned every file read in this file, which stopped being the right rule once the adapter had to fetch and
        verify the pinned LibHac package; what must never be read is the keys.)"""
        text = BUILD.read_text()
        for line in text.splitlines():
            if 'a.keys' in line:
                self.assertTrue('subprocess.run' in line or "'--keys'" in line or 'raise Refused' in line or 'if not a.keys' in line,
                                f'the keys are touched by something other than passing them on: {line.strip()}')

    def test_an_add_on_file_is_refused_rather_than_left_out(self):
        r = run('-k', 'prod.keys', '--dlc', 'addon.nsp')
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('--dlc', r.stderr + r.stdout)

    def test_the_extraction_goes_where_the_extractor_actually_writes(self):
        """scripts/extract_hwde.py writes <out>/extract and refuses a non-empty <out>, so the adapter gives it
        <work>/game and reads <work>/game/extract. The first version passed <work>/extract and then looked for
        <work>/extract/ExeFS, which the extractor never creates: the build would have been handed a path with no
        ExeFS in it, and the reuse check could never be true."""
        text = BUILD.read_text()
        self.assertIn("extract = game / 'extract'", text)
        self.assertIn("'--out', str(game)", text)
        self.assertRegex((GAME / 'scripts/extract_hwde.py').read_text(), r"destination = out / 'extract'")

    def test_a_half_finished_extraction_is_not_built_on_top_of(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'game').mkdir()
            (Path(d) / 'game/leftover').write_text('x')
            r = subprocess.run([sys.executable, str(BUILD), 'card.xci', '-k', 'k', '--work', d, '-o', f'{d}/x.app'],
                               capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn('half-finished', r.stderr + r.stdout)

    def test_libhac_comes_from_the_repository_pin_not_the_environment(self):
        """A launcher-driven build has nobody to set HWDE_LIBHAC by hand, and a URL and a digest copied into this
        file would be a second pin to keep in step with tools/deps/pins.py."""
        text = BUILD.read_text()
        self.assertIn('from tools.deps.pins import PACKAGES', text)
        import ast
        names = {n.attr for n in ast.walk(ast.parse(text)) if isinstance(n, ast.Attribute)}
        names |= {n.id for n in ast.walk(ast.parse(text)) if isinstance(n, ast.Name)}
        self.assertNotIn('environ', names, 'the adapter reads the environment for a dependency a launcher cannot set')
        self.assertNotIn('getenv', names, 'the adapter reads the environment for a dependency a launcher cannot set')
        sys.path.insert(0, str(GAME.parents[1]))
        from tools.deps.pins import PACKAGES
        name, url, want = PACKAGES['libhac']
        self.assertEqual(name, 'libhac.0.19.0.nupkg')
        self.assertEqual(len(want), 64)
        self.assertIn('nx_extract takes no online NuGet feed', (GAME / 'scripts/extract_hwde.py').read_text())


if __name__ == '__main__':
    unittest.main()
