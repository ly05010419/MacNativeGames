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
REAL = Path.home() / 'MacNativeGames-work/hwde/s5-clean'
DONOR = GAME / 'third_party/nxnative/build_ipa_from_nsp.py'
TABLE = GAME / 'runtime/games/0100AE00096EA000/glslc_capture.tsv'
sys.path.insert(0, str(GAME / 'scripts'))
NAMES = [l.strip() for l in (GAME / 'runtime/games/0100AE00096EA000/glslc_capture.tsv').read_text().splitlines()
         if l.strip() and not l.startswith('#')]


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

    def world(self, root, contents, keys_in_map, extra_other=0):
        """A work folder the guard can be pointed at: the profile, a stub reader, a capture folder and a
        map. The reader is a stub so the test runs anywhere -- the real GLSLC outputs are derived game
        content and are not in the checkout -- and the test below pins the guard against the real ones
        when a build is on this machine."""
        source, build = root / 'source', root / 'build'
        profile = source / 'dm/games/0100AE00096EA000'
        profile.mkdir(parents=True)
        (profile / 'glslc_capture.tsv').write_text('\n'.join(NAMES) + '\n')
        tools = source / 'dm/gfx/tools'; tools.mkdir(parents=True)
        (tools / 'shader_split.py').write_text(
            'import hashlib\n'
            'def glslc_shaders(d, label, need=True): return [(label, "pixel", d, b"")] if d else []\n'
            'def skey(ctl, code): return hashlib.sha256(ctl + code).hexdigest()[:16]\n')
        cap = build / 'extract/v65536/glslc_capture'; cap.mkdir(parents=True)
        for name, body in contents.items(): (cap / name).write_bytes(body)
        head = '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\n'
        own = ''.join(f'vs_data.bin\t{i}\tvertex\town{i}\n' for i in range(20))
        other = ''.join(f'ps_other.bin\t{i}\tpixel\t{k}\n' for i, k in enumerate(keys_in_map))
        other += ''.join(f'ps_other.bin\t9{i}\tpixel\tspare{i}\n' for i in range(extra_other))
        (profile / 'shader_map.tsv').write_text(head + own + other)
        return source, build

    def test_the_guard_passes_when_every_captured_key_is_in_the_map(self):
        import build_hwde, tempfile, hashlib
        with tempfile.TemporaryDirectory() as d:
            bodies = {n: f'shader-{n}'.encode() for n in NAMES}
            keys = [hashlib.sha256(b).hexdigest()[:16] for b in bodies.values()]
            source, build = self.world(Path(d), bodies, keys)
            build_hwde.check_captures_reached_the_map(source, build)

    def test_one_substituted_key_fails_and_the_error_names_its_capture(self):
        """The control the audit asked for. Before this, names and a row count were all the guard looked
        at, so seven empty files against a map of seven wrong keys went through."""
        import build_hwde, tempfile, hashlib
        with tempfile.TemporaryDirectory() as d:
            bodies = {n: f'shader-{n}'.encode() for n in NAMES}
            keys = [hashlib.sha256(b).hexdigest()[:16] for b in bodies.values()]
            keys[3] = 'deadbeefdeadbeef'
            source, build = self.world(Path(d), bodies, keys)
            with self.assertRaises(ValueError) as caught:
                build_hwde.check_captures_reached_the_map(source, build)
            self.assertIn(NAMES[3], str(caught.exception), 'the error does not name the capture left out')

    def test_empty_files_with_the_right_names_are_not_captures(self):
        import build_hwde, tempfile
        with tempfile.TemporaryDirectory() as d:
            source, build = self.world(Path(d), {n: b'' for n in NAMES}, ['x' * 16] * 7)
            with self.assertRaises(ValueError) as caught:
                build_hwde.check_captures_reached_the_map(source, build)
            self.assertIn('hold no GLSLC output', str(caught.exception))

    def test_a_capture_missing_from_the_folder_fails_by_name(self):
        import build_hwde, tempfile, hashlib
        with tempfile.TemporaryDirectory() as d:
            bodies = {n: f'shader-{n}'.encode() for n in NAMES[:-1]}
            keys = [hashlib.sha256(f'shader-{n}'.encode()).hexdigest()[:16] for n in NAMES]
            source, build = self.world(Path(d), bodies, keys)
            with self.assertRaises(ValueError) as caught:
                build_hwde.check_captures_reached_the_map(source, build)
            self.assertIn(NAMES[-1], str(caught.exception))

    def test_more_capture_rows_than_captures_fails(self):
        """The count is the secondary check and it is still made: a map with a spare *_other.bin row holds
        a shader the capture did not put there."""
        import build_hwde, tempfile, hashlib
        with tempfile.TemporaryDirectory() as d:
            bodies = {n: f'shader-{n}'.encode() for n in NAMES}
            keys = [hashlib.sha256(b).hexdigest()[:16] for b in bodies.values()]
            source, build = self.world(Path(d), bodies, keys, extra_other=1)
            with self.assertRaises(ValueError):
                build_hwde.check_captures_reached_the_map(source, build)

    def test_no_map_at_all_fails(self):
        import build_hwde, tempfile, hashlib
        with tempfile.TemporaryDirectory() as d:
            bodies = {n: f'shader-{n}'.encode() for n in NAMES}
            keys = [hashlib.sha256(b).hexdigest()[:16] for b in bodies.values()]
            source, build = self.world(Path(d), bodies, keys)
            (source / 'dm/games/0100AE00096EA000/shader_map.tsv').unlink()
            with self.assertRaises(ValueError):
                build_hwde.check_captures_reached_the_map(source, build)

    @unittest.skipUnless(REAL.is_dir(), f'needs a built work folder at {REAL}')
    def test_the_guard_agrees_with_a_real_build(self):
        """The stub above proves the logic; this proves the logic is pointed at the real thing. It reads
        the actual GLSLC outputs with the build's own shader_split and the map that build wrote."""
        import build_hwde
        build_hwde.check_captures_reached_the_map(REAL / 'source', REAL / 'build')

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
