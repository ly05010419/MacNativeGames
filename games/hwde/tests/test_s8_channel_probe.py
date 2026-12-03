"""S8: can one of our pipelines and one compute shader cross into the shared channel's formats and come back
meaning the same thing? Local only - nothing is uploaded and the runtime is untouched.

The bar is not that the channel's merger accepts our rows (that is an intermediate result): it is that the
original meaning comes back. So every test here either compares bytes or demands a refusal, and three of
them are controls that must fail when the conversion loses something.

The starting pair is deliberately the smallest one that exercises both differences (2026-12-03): the first R
row of the shipped seed, and the one compute shader whose answers are unique among this game's 29.
"""
import binascii
import json
import sys
import tempfile
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parents[1]
SEED = GAME / 'runtime/games/0100AE00096EA000/pso_manifest.tsv'
sys.path.insert(0, str(GAME / 'scripts'))
import channel_probe as cp  # noqa: E402

# The compute shader of the starting pair and its answers, as shader_split.py's answer table writes them.
COMPUTE_KEY = '2ed34e646a3702fe'
COMPUTE_ANSWERS = '{"local":[64,1,1],"shared":5168}'


def seed_pipelines():
    return [cp.unhex(p[0]) for kind, p in cp.rows(SEED.read_text()) if kind == 'R']


def pretend_keymap(blobs):
    """A correspondence of the right shape for these rows: a 64-hex digest whose first 16 are the real short
    key. The port ships no correspondence (shader_map.tsv keeps only the short key), and narrowing reads
    nothing but the prefix, so this is enough to measure whether the conversion is reversible."""
    out = {}
    for blob in blobs:
        for name in cp.split_ours(blob)[:2]:
            m = cp.OURS_KEY.match(name)
            if m:
                out[m.group(1)] = m.group(1) + 'f' * 48
    return out


class Shape(unittest.TestCase):
    def test_the_tail_is_the_same_size_in_both_formats(self):
        """Only the two names differ in width; everything after them is carried byte for byte."""
        self.assertEqual(cp.OURS_ROW, 432)
        self.assertEqual(cp.THEIRS_ROW, 544)
        self.assertEqual(cp.THEIRS_ROW - cp.OURS_ROW, 2 * (cp.THEIRS_NAME - cp.OURS_NAME))

    def test_our_default_suffix_is_the_one_their_code_computes(self):
        """Taken from their script, not from our reading of it."""
        sys.path.insert(0, str(REPO / 'games/totk/scripts'))
        from shader_list import DEFAULT_SUFFIX
        self.assertEqual(cp.DEFAULT_SUFFIX, DEFAULT_SUFFIX)

    def test_the_seed_row_of_the_starting_pair_is_the_shape_we_measured(self):
        row = seed_pipelines()[0]
        vs, fs, tail = cp.split_ours(row)
        self.assertEqual((vs, fs), ('8f8eab868b7515ae_b', '325f8767a56be739_b'))
        self.assertEqual(len(tail), cp.TAIL)
        self.assertEqual(cp.stages(row), (0, 1, 0, 0))


class PipelineRoundTrip(unittest.TestCase):
    def test_the_starting_pipeline_comes_back_byte_for_byte(self):
        row = seed_pipelines()[0]
        back = cp.round_trip(row, pretend_keymap([row]))
        self.assertEqual(binascii.hexlify(back), binascii.hexlify(row))

    def test_every_pipeline_of_the_shipped_seed_comes_back_byte_for_byte(self):
        rows = seed_pipelines()
        self.assertGreater(len(rows), 100, 'the seed has no pipelines to convert')
        keymap = pretend_keymap(rows)
        bad = [n for n, row in enumerate(rows, 1) if cp.round_trip(row, keymap) != row]
        self.assertEqual(bad, [], 'these seed rows did not survive the round trip')

    def test_the_channel_row_keeps_the_stages_and_the_whole_tail(self):
        row = seed_pipelines()[0]
        wide = cp.to_channel(row, pretend_keymap([row]))
        self.assertEqual(len(wide), cp.THEIRS_ROW)
        self.assertEqual(cp.stages(wide), cp.stages(row))
        self.assertEqual(cp.split_theirs(wide)[2], cp.split_ours(row)[2])

    def test_widening_is_refused_when_the_correspondence_is_missing(self):
        """The port ships no 16 -> 64 correspondence, so this is the state a build is in today."""
        row = seed_pipelines()[0]
        with self.assertRaises(cp.NotRepresentable) as e:
            cp.to_channel(row, {})
        self.assertIn('no full digest known', str(e.exception))


class RefusedRatherThanLost(unittest.TestCase):
    def test_a_non_default_suffix_is_refused_instead_of_truncated(self):
        """Their own header records what truncating these names cost them; we refuse instead."""
        row = seed_pipelines()[0]
        wide = cp.to_channel(row, pretend_keymap([row]))
        other = cp.split_theirs(wide)[0].replace(cp.DEFAULT_SUFFIX, 'a' * 12)
        forged = cp._name(other, cp.THEIRS_NAME) + wide[cp.THEIRS_NAME:]
        with self.assertRaises(cp.NotRepresentable) as e:
            cp.to_ours(forged)
        self.assertIn('no room for the suffix', str(e.exception))

    def test_the_compute_answers_are_refused_and_the_message_names_what_would_be_lost(self):
        with self.assertRaises(cp.NotRepresentable) as e:
            cp.compute_answers_to_channel(COMPUTE_ANSWERS)
        said = str(e.exception)
        self.assertIn('shared', said)
        self.assertIn('5168', said, 'the refusal has to name the value it will not carry')


def loud_row():
    """A row of our shape whose tail has no zero byte in it. The real seed rows end in a long run of zeros
    (pso_key leaves unused state cleared), so a conversion that truncated or zeroed the end of the tail went
    through every byte-for-byte check here unnoticed - sabotage D, 2026-12-03. Measured against a tail that
    is loud everywhere, the same sabotage is caught."""
    vs = cp._name('8f8eab868b7515ae_b', cp.OURS_NAME)
    fs = cp._name('325f8767a56be739_b', cp.OURS_NAME)
    return vs + fs + bytes((i % 251) + 1 for i in range(cp.TAIL))


class NegativeControls(unittest.TestCase):
    """A conversion that loses or changes something must fail. Without these, a green run proves nothing."""

    def test_a_tail_with_no_zero_byte_comes_back_whole(self):
        row = loud_row()
        self.assertNotIn(0, cp.split_ours(row)[2], 'the control row has a zero byte, so it is not loud')
        self.assertEqual(cp.round_trip(row, pretend_keymap([row])), row)

    def test_every_byte_of_the_tail_is_watched(self):
        """Changing any one byte of the tail has to come back different. This is what makes the byte-for-byte
        comparison mean something across the whole 384, not only where the real rows happen to carry data."""
        row, keymap = loud_row(), pretend_keymap([loud_row()])
        blind = []
        for i in range(cp.TAIL):
            bad = bytearray(row)
            bad[2 * cp.OURS_NAME + i] ^= 0xff
            if cp.round_trip(bytes(bad), keymap) == row:
                blind.append(i)
        self.assertEqual(blind, [], 'these tail offsets are not compared')

    def test_a_corrupted_tail_is_caught_by_the_comparison(self):
        row = seed_pipelines()[0]
        keymap = pretend_keymap([row])
        wide = bytearray(cp.to_channel(row, keymap))
        wide[2 * cp.THEIRS_NAME + 40] ^= 1          # one bit of the tail, inside pso_key
        self.assertNotEqual(cp.to_ours(bytes(wide)), row, 'a changed tail came back as the original row')

    def test_a_correspondence_that_does_not_match_the_short_key_is_caught(self):
        row = seed_pipelines()[0]
        short = cp.split_ours(row)[0][:16]
        with self.assertRaises(ValueError):
            cp.to_channel(row, {short: '0' * 64})

    def test_carrying_the_compute_answers_as_default_would_lose_shared(self):
        """The control for criterion 2: show that the quiet conversion really does lose the value, so the
        refusal above is not decoration."""
        ours = json.loads(COMPUTE_ANSWERS)
        quiet = {k: v for k, v in ours.items() if k in json.loads(cp.DEFAULT_ANSWERS)}
        self.assertNotIn('shared', quiet)
        self.assertEqual(quiet, {}, 'none of our compute answers survives the channel schema')
        self.assertEqual(ours['shared'], 5168)


def forge_suffix(line, suffix='a' * 12):
    """The same contribution line with another answers suffix. An R row carries its two names inside a hex
    blob, so a plain string replace leaves it untouched - which is how a first version of the control below
    passed while 182 pipelines sailed through (2026-12-03)."""
    kind, _, rest = line.partition('\t')
    if kind != 'R':
        return line.replace(cp.DEFAULT_SUFFIX, suffix)
    blob = cp.unhex(rest)
    vs, fs, tail = cp.split_theirs(blob)
    swap = lambda n: n.replace(cp.DEFAULT_SUFFIX, suffix) if n else n
    return 'R\t' + cp.hexed(cp._name(swap(vs), cp.THEIRS_NAME) + cp._name(swap(fs), cp.THEIRS_NAME) + tail)


class ThroughTheRealMerger(unittest.TestCase):
    """Chaining to_channel and to_ours only proves the two halves undo each other (auditor, 2026-12-03).
    These write a contribution file the way a player's app would and make the channel's own
    ShaderList.add_rows take it, then convert what it kept back and compare the sets."""

    def setUp(self):
        sys.path.insert(0, str(REPO / 'games/totk/scripts'))
        # The merger is in this repository, so an import error is a breakage here, not a missing tool:
        # skipping it would hide the one thing these tests are for (the same reading the audit applied to
        # the panel probe on 2026-12-03). Only its absence is a skip.
        if not (REPO / 'games/totk/scripts/shader_list.py').exists():
            self.skipTest('games/totk/scripts/shader_list.py is not in this checkout')
        from shader_list import ShaderList
        self.ShaderList = ShaderList
        self.seed = SEED.read_text()
        self.keymap = pretend_keymap(seed_pipelines())
        for kind, part in cp.rows(self.seed):         # the S rows name shaders the R rows may not
            if kind == 'S':
                m = cp.OURS_KEY.match(part[0])
                if m:
                    self.keymap.setdefault(m.group(1), m.group(1) + 'f' * 48)

    def merge(self, lines):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'shader-list-contribution.txt'
            path.write_text(''.join(l + '\n' for l in lines))
            lst = self.ShaderList()
            lst.add_rows(path, 'm')
            return lst

    def test_the_merger_takes_every_row_and_gives_the_same_set_back(self):
        lines = cp.contribution(self.seed, self.keymap)
        lst = self.merge(lines)
        self.assertEqual(lst.refused, 0, 'the merger refused rows')
        self.assertEqual(lst.renamed, 0, 'the merger had to rename variants')
        original = [part[0] for kind, part in cp.rows(self.seed) if kind == 'R']
        kept = cp.merged_pipelines(lst)
        self.assertEqual(len(kept), len(original), 'the merger lost or merged pipelines')
        back = [cp.hexed(cp.to_ours(cp.unhex(k))) for k in kept]
        self.assertEqual(sorted(back), sorted(original))
        self.assertEqual(len(set(back)), len(original), 'two rows became one')

    def test_the_merger_keeps_every_shader_row_with_its_stage(self):
        """Counting the rows is not enough: the stage is a field of its own, and a conversion that wrote the
        same stage for all of them passed an earlier version of this test (sabotage G, 2026-12-03)."""
        lst = self.merge(cp.contribution(self.seed, self.keymap))
        ours = {(cp.OURS_KEY.match(part[0]).group(1), part[1])
                for kind, part in cp.rows(self.seed) if kind == 'S'}
        kept = {(cp.THEIRS_KEY.match(row[1]).group(1)[:16], row[2]) for row in lst.warm if row[0] == 'S'}
        self.assertEqual(kept, ours, 'a shader row came back with another stage, or not at all')
        self.assertEqual(len(lst.variants), len(ours), 'a shader was declared twice or not at all')
        self.assertGreater(len({stage for _, stage in ours}), 1, 'all our S rows share one stage, so this '
                                                                 'comparison could not tell them apart')

    def test_the_default_answers_need_no_declaration_at_all(self):
        """Measured, not assumed (2026-12-03): I wrote this expecting the merger to refuse pipelines whose
        shaders no V row declared, and it accepted all 182. Its gate is `knows()`, which takes the default
        suffix as known without any declaration - and every shader of this game is translated for the
        default answers. So "the merger accepted our rows" is a weaker signal than it looks: for us its
        gate never bites. Kept as a test so the day that changes is the day this goes red."""
        lines = [l for l in cp.contribution(self.seed, self.keymap) if not l.startswith('V\t')]
        lst = self.merge(lines)
        self.assertEqual(lst.refused, 0)
        self.assertEqual(len(cp.merged_pipelines(lst)), 182)
        self.assertEqual(len(lst.variants), 0, 'nothing was declared, yet the rows went in')

    def test_the_merger_does_refuse_answers_it_does_not_know(self):
        """The control that the route really passes through a gate: the same rows with a suffix that is
        neither the default nor declared are turned away, every one of them."""
        lines = [l for l in cp.contribution(self.seed, self.keymap) if not l.startswith('V\t')]
        lst = self.merge([forge_suffix(l) for l in lines])
        self.assertEqual(cp.merged_pipelines(lst), [])
        self.assertEqual(sum(1 for row in lst.warm if row[0] == 'S'), 0)
        self.assertEqual(lst.refused, len(lines), 'some row with unknown answers still went in')

    def test_a_changed_tail_does_not_survive_the_merger_route(self):
        """The negative control on this route, not only on the converter."""
        rows_in = [part[0] for kind, part in cp.rows(self.seed) if kind == 'R']
        blob = bytearray(cp.unhex(rows_in[0]))
        blob[2 * cp.OURS_NAME + 40] ^= 0xff
        seed = '\n'.join(['S\t' + n + '\t0' for n in cp.split_ours(bytes(blob))[:2]]
                         + ['R\t' + cp.hexed(bytes(blob))])
        lst = self.merge(cp.contribution(seed, self.keymap))
        kept = cp.merged_pipelines(lst)
        self.assertEqual(len(kept), 1)
        self.assertNotEqual(cp.hexed(cp.to_ours(cp.unhex(kept[0]))), rows_in[0],
                            'a changed tail came back through the merger as the original row')

    def test_a_compute_row_is_refused_before_it_reaches_the_merger(self):
        with self.assertRaises(cp.NotRepresentable) as e:
            cp.contribution('C\t' + COMPUTE_KEY + '_b', self.keymap)
        self.assertIn('compute', str(e.exception))


class RealCorrespondence(unittest.TestCase):
    """The correspondence built from the game's own shaders, when a build's capture folder is at hand. The
    port ships none, so this is the piece a conversion needs and the only piece it is missing."""

    def capture(self):
        import os
        for base in filter(None, [os.environ.get('HWDE_CAPTURE'),
                                  str(Path.home() / 'MacNativeGames-work/hwde/s7-adapter/build/build/extract/v65536/glslc_capture')]):
            if Path(base).is_dir() and any(Path(base).glob('*.glslc')):
                return base
        self.skipTest('no GLSLC capture folder at hand (HWDE_CAPTURE)')

    def test_every_full_digest_begins_with_the_short_key_we_ship(self):
        keymap = cp.keymap_from_capture(self.capture())
        self.assertTrue(keymap, 'the capture folder yielded no shaders')
        self.assertEqual([k for k, v in keymap.items() if v[:16] != k], [])
        self.assertEqual([k for k in keymap if not cp.OURS_KEY.match(k + '_b')], [])

    def test_a_seed_pipeline_named_by_captured_shaders_round_trips_with_the_real_digests(self):
        keymap = cp.keymap_from_capture(self.capture())
        rows = [r for r in seed_pipelines()
                if all(cp.OURS_KEY.match(n).group(1) in keymap for n in cp.split_ours(r)[:2] if n)]
        if not rows:
            self.skipTest('no seed pipeline is named only by captured shaders')
        for row in rows:
            self.assertEqual(cp.round_trip(row, keymap), row)


if __name__ == '__main__':
    unittest.main()
