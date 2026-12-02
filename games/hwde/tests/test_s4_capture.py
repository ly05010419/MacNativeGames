"""The run-time shader capture: it runs in the path this port uses, and its absence fails the build.

Written against a measured failure, not a worry. On 2026-12-02 a clean build in a fresh work folder made
997 shaders instead of 1,004, wrote the `[RED]` about the missing capture into `build/logs/shader_split.log`
where nothing reads it, signed the package and exited 0. The seven shaders this game compiles at run time
through its own GLSLC are in no game file: the build has to boot the game once to get them.
"""
import re
import sys
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
DONOR = GAME / 'third_party/nxnative/build_ipa_from_nsp.py'
TABLE = GAME / 'runtime/games/0100AE00096EA000/glslc_capture.tsv'
sys.path.insert(0, str(GAME / 'scripts'))


def body(text, name):
    """The source of one top-level function: from its `def` to the next one."""
    start = text.index(f'\ndef {name}(')
    end = text.find('\ndef ', start + 1)
    return text[start:end if end > 0 else len(text)]


def call_line(fn, call):
    """Where a call is made, counted in lines and ignoring comments. Matching raw text would match the
    comments that explain the call too, and those are written before it -- which once made this very test
    report the right code as wrong."""
    for i, line in enumerate(fn.splitlines()):
        code = line.split('#', 1)[0]
        if call in code: return i
    return None


class Capture(unittest.TestCase):
    def test_the_extracted_path_captures_before_it_splits(self):
        """The defect was one missing call. `extracted_main()` -- the `--extracted` path `build_hwde.py`
        runs -- went from `rewrite()` straight to `split_shaders()`, while `capture_glslc()` was reached
        only from the full NSP `main()`. Order matters as much as presence: the split reads the capture
        folder, so a capture after it would be read next time and never this time."""
        text = DONOR.read_text()
        fn = body(text, 'extracted_main')
        cap, split = call_line(fn, 'capture_glslc('), call_line(fn, 'split_shaders(')
        self.assertIsNotNone(cap, 'the extracted path does not capture the run-time shaders')
        self.assertIsNotNone(split, 'the extracted path does not split the shaders')
        self.assertLess(cap, split, 'the capture has to run before the split, which is what reads it')

    def test_the_capture_runs_only_for_a_game_that_names_what_it_wants(self):
        """Booting the game is not free and most games compile nothing at run time, so the call is gated
        on the profile naming the files it wants."""
        fn = body(DONOR.read_text(), 'extracted_main')
        line = fn.splitlines()[call_line(fn, 'capture_glslc(')]
        self.assertIn('glslc_wanted(g)', line, 'the capture is not gated on the profile wanting one')

    def test_what_is_wanted_comes_from_the_profile_before_the_map(self):
        """The shader map is an OUTPUT of the build. Asking it what the capture must hold works only on a
        work folder that has already been built once; on a clean one it can only answer "nothing", which
        is how a build could be seven shaders short and still succeed."""
        fn = body(DONOR.read_text(), 'glslc_wanted')
        self.assertLess(fn.index("glslc_capture.tsv"), fn.index("shader_map.tsv"),
                        "the profile's table has to be read before the shader map")

    def test_the_profile_names_this_game_s_seven(self):
        names = [l.strip() for l in TABLE.read_text().splitlines() if l.strip() and not l.startswith('#')]
        self.assertEqual(len(names), 7, f'the profile names {len(names)} captures, not seven')
        self.assertEqual(len(set(names)), 7, 'the profile repeats a capture')
        for n in names:
            self.assertRegex(n, r'^[0-9a-f]{16}\.glslc$', f'not a capture file name: {n}')

    def test_a_capture_missing_from_the_map_fails_the_build(self):
        """Not "did the folder get seven files" and not "does the map hold 1,004". The capture's shaders
        enter the map as the split's `*_other.bin` packages, so that is what is counted; the map names
        shaders by control-section hash and cannot be searched by capture file name. Measured on the real
        maps: the reference build and a clean one with the capture both carry 6 `ps_other.bin` + 1
        `vs_other.bin`, and the clean build without it carries neither package."""
        import build_hwde, tempfile
        names = [l.strip() for l in TABLE.read_text().splitlines() if l.strip() and not l.startswith('#')]
        with tempfile.TemporaryDirectory() as d:
            source = Path(d) / 'source'
            profile = source / 'dm/games/0100AE00096EA000'
            profile.mkdir(parents=True)
            (profile / 'glslc_capture.tsv').write_text('\n'.join(names) + '\n')
            head = '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\n'
            own = ''.join(f'vs_data.bin\t{i}\tvertex\tkey{i}\n' for i in range(20))
            seven = ''.join(f'ps_other.bin\t{i}\tpixel\tother{i}\n' for i in range(6)) + 'vs_other.bin\t0\tvertex\totherv\n'
            (profile / 'shader_map.tsv').write_text(head + own + seven)
            build_hwde.check_captures_reached_the_map(source)              # seven of them reached it: silent
            (profile / 'shader_map.tsv').write_text(head + own)
            with self.assertRaises(ValueError) as caught:
                build_hwde.check_captures_reached_the_map(source)
            self.assertIn('0 shaders from the run-time capture', str(caught.exception))
            (profile / 'shader_map.tsv').write_text(head + own + seven + 'ps_other.bin\t9\tpixel\textra\n')
            with self.assertRaises(ValueError):                            # one too many is wrong too
                build_hwde.check_captures_reached_the_map(source)
            (profile / 'shader_map.tsv').unlink()
            with self.assertRaises(ValueError):                            # no map at all is a failure
                build_hwde.check_captures_reached_the_map(source)

    def test_a_capture_missing_from_the_folder_fails_by_name(self):
        """The folder is where the names can be checked, and where "the seven we know" is decided."""
        import build_hwde, tempfile
        names = [l.strip() for l in TABLE.read_text().splitlines() if l.strip() and not l.startswith('#')]
        with tempfile.TemporaryDirectory() as d:
            root = Path(d); source, build = root / 'source', root / 'build'
            profile = source / 'dm/games/0100AE00096EA000'
            profile.mkdir(parents=True)
            (profile / 'glslc_capture.tsv').write_text('\n'.join(names) + '\n')
            head = '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\n'
            (profile / 'shader_map.tsv').write_text(
                head + ''.join(f'ps_other.bin\t{i}\tpixel\tk{i}\n' for i in range(6)) + 'vs_other.bin\t0\tvertex\tkv\n')
            cap = build / 'extract/v65536/glslc_capture'
            cap.mkdir(parents=True)
            for n in names[:-1]: (cap / n).write_bytes(b'')
            with self.assertRaises(ValueError) as caught:
                build_hwde.check_captures_reached_the_map(source, build)
            self.assertIn(names[-1], str(caught.exception), 'the error does not name the one that is missing')
            (cap / names[-1]).write_bytes(b'')
            build_hwde.check_captures_reached_the_map(source, build)       # all seven by name: silent

    def test_packaging_refuses_an_incomplete_map_on_its_own(self):
        """`--phase package` runs over a work folder built earlier, so the check after the shaders phase
        is not enough: every library the incomplete map names can be present while the map is short."""
        fn = body((GAME / 'scripts/build_hwde.py').read_text(), 'package')
        check = call_line(fn, 'check_captures_reached_the_map(')
        self.assertIsNotNone(check, 'packaging does not check the captures')
        self.assertLess(check, call_line(fn, "output.suffix"),
                        'the check has to come before anything else packaging does')


if __name__ == '__main__':
    unittest.main()
