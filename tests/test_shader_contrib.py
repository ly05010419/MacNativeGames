"""The player's contribution file (totk_shader_contrib.h): written by the runtime, merged by scripts/shader_list.py."""
import contextlib
import io
import json
import re
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import urllib.request
from unittest import mock
from pathlib import Path

TOTK = Path(__file__).resolve().parents[1] / 'games/totk'
sys.path.insert(0, str(TOTK / 'scripts'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define, game_text  # noqa: E402  each game's own macros (unification)
from shader_list import ShaderList, canonical  # noqa: E402
from prepare_shader_seed import answers_for, suffix  # noqa: E402


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class ContributionFileTests(unittest.TestCase):
    def test_probe_writes_rows_the_shared_list_merges(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp); probe = tmp / 'probe'; contrib = tmp / 'shader-list-contribution.txt'
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                    f'-I{TOTK}/third_party/d2r_gfx/gfx/nvn', str(TOTK / 'tests/shader_contrib/probe.m'),
                                    '-framework', 'Foundation', '-o', str(probe)], capture_output=True, text=True)
            if build.returncode:
                self.skipTest(f'clang could not build the probe: {build.stderr[-300:]}')
            run = subprocess.run([str(probe), str(contrib)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(json.loads(run.stdout)['status'], 'pass')
            rows = [line.split('\t') for line in game_text(contrib).splitlines() if line.startswith('V\t')]
            self.assertTrue(rows and all(canonical(json.loads(deps)) == deps for _, _, deps in rows), 'deps as canonical() writes them')
            shared = ShaderList()
            shared.add_rows(contrib, 'm')
            self.assertEqual(len(shared.variants), 2 * 100 + 60)   # TOTK_CONTRIB_STEP 100
            self.assertEqual([row[0] for row in shared.warm], ['R', 'B'])   # render pipelines merge with the shaders
            deps = {'tex': {'9': '*', '10': '*_depth', '3': 'cube'}, 'attr': {'6': 'uint'}, 'fout': {'0': 'float'}}
            self.assertEqual(json.loads(run.stdout)['listed'], f'{7:064x}-' + suffix(answers_for(deps)),
                             'a pipeline names its shaders as prepare_shader_seed.py names list rows')
            noseed = subprocess.run([str(probe), str(contrib), 'noseed'], capture_output=True, text=True)
            self.assertEqual(noseed.returncode, 0, noseed.stderr)
            self.assertEqual(json.loads(noseed.stdout)['status'], 'pass')
            self.assertFalse(contrib.exists(), 'a run without the seed writes no contribution file')
            game = subprocess.run([str(probe), str(contrib), 'game'], capture_output=True, text=True)   # the iPhone / iPad app's tag
            self.assertEqual(game.returncode, 0, game.stderr)
            self.assertEqual(json.loads(game.stdout)['status'], 'pass')
            self.assertIn('\n# Game: TOTK 1.4.3\n', game_text(contrib))
            prune = subprocess.run([str(probe), str(contrib), 'prune'], capture_output=True, text=True)   # served and sent rows leave
            self.assertEqual(prune.returncode, 0, prune.stderr)
            self.assertEqual(json.loads(prune.stdout)['status'], 'pass')


if __name__ == '__main__':
    unittest.main()


import collect_shaders  # noqa: E402
from collect_shaders import contribution_items, key_source, owner  # noqa: E402
from shader_list import DEFAULT_SUFFIX  # noqa: E402


def name(key):
    """A variant name of the default bind state (every list knows it)."""
    return f'{key}-{DEFAULT_SUFFIX}_b'


def pipeline(vs, fs, kind='R'):
    """A render pipeline row: its key leads with two NUL-padded 80-byte variant names."""
    pad = lambda k: (name(k).encode() if k else b'').ljust(80, b'\0')
    return (kind, (pad(vs) + pad(fs) + bytes(16)).hex())


def lists_for(games=None):
    """Empty lists of every game, each of the kind its merge uses (Ocarina of Time's own shader_list.py)."""
    with tempfile.TemporaryDirectory() as tmp:
        return {g: collect_shaders.load_list(g, Path(tmp) / f'{g}.tsv') for g in (games or collect_shaders.GAMES)}


class ContributionRowsTests(unittest.TestCase):
    KEY_A, KEY_B = 'a' * 64, 'b' * 64

    def test_only_shader_and_pipeline_rows_are_taken_once(self):
        text = '\n'.join([
            '# header', '',
            f'V\t{self.KEY_A}\t{{"tex":{{"9":"2d","10":"3d"}}}}',     # canonicalised
            f'V\t{self.KEY_A}\t{{"tex":{{"10":"3d","9":"2d"}}}}',     # the same row
            f'V\t{self.KEY_B}\t{{}}',
            f'S\t{self.KEY_A}-0123456789ab_b\t0\tm',                  # shader libraries are not taken from contributions
            f'L\t{self.KEY_A}\tShader/x.bnsh\t0\t880\t100',            # nor locators
            'R\tabcd', 'R\tabcd', 'B\tabcd\t-\t3:7:0x1p-1,0x1p-1,0x1p-1,0x1p-1;',   # render pipelines (a row once)
            'T\tabcd\t5:3;7:1;', 'T\tabcd\t5:9;',                   # and tile reads (an attachment past 7 is none)
            'R\tnot hex', 'B\tabcd\t-\t-',
            'V\tnot-a-key\t{}', f'V\t{self.KEY_B}\t{{"local":[1]}}', f'V\t{self.KEY_B}\tnot json'])
        items, dropped = contribution_items(text)
        self.assertEqual([item for _, item in items], [
            ('V', (self.KEY_A, '{"tex":{"10":"3d","9":"2d"}}')), ('V', (self.KEY_B, '{}')), ('P', ('R', 'abcd')),
            ('P', ('B', 'abcd', '-', '3:7:0x1p-1,0x1p-1,0x1p-1,0x1p-1;')), ('P', ('T', 'abcd', '5:3;7:1;'))])
        self.assertEqual(items[0][0], f'V\t{self.KEY_A}\t{{"tex":{{"9":"2d","10":"3d"}}}}', 'each item keeps the line it came from')
        self.assertEqual(dropped, 8)

    def test_shader_keys_come_from_a_seed_or_a_list(self):
        with tempfile.TemporaryDirectory() as tmp:
            for folder, version, game in (('botw160', 'botw160', 'botw'), ('oot', 'oot', 'oot'), ('v143', 'v143', 'totk')):
                seed = Path(tmp) / folder; seed.mkdir()
                (seed / 'shader-keys.json').write_text(json.dumps({'version': version, 'keys': [self.KEY_B]}))
                self.assertEqual(key_source(str(seed)), (game, {self.KEY_B}, True))
            listed = Path(tmp) / 'v121-keys.json'; listed.write_text(json.dumps([self.KEY_A]))
            self.assertEqual(key_source(f'totk={listed}'), ('totk', {self.KEY_A}, True))
            old = Path(tmp) / 'v0'; old.mkdir(); (old / f'{self.KEY_A}.variants').write_text('')
            with self.assertRaises(ValueError):   # an old seed names only its startup shaders: not every key of the game
                key_source(str(old))
            with self.assertRaises(ValueError):
                key_source(f'odyssey={listed}')


class SwitchTwoSeedTests(unittest.TestCase):
    """A Switch 2 game's seed (prepare_ns2_seed.py) names in shader-keys.json only the shaders it translated, in
    game-shader-keys.json every shader the game ships: only the second makes the game COMPLETE (user 2026-11-12: "做a")."""
    TRANSLATED, OTHER = 'a' * 64, 'b' * 64
    ROMFS = 'c' * 64

    def seed(self, tmp, version='pkp', identity=True, romfs=None, rule=collect_shaders.KEY_RULE):
        folder = Path(tmp) / version; folder.mkdir()
        (folder / 'seed-manifest.json').write_text(json.dumps({'shader_key_rule': rule} if rule else {}))
        (folder / 'shader-keys.json').write_text(json.dumps({'version': version, 'source_romfs_sha256': self.ROMFS,
                                                             'keys': [self.TRANSLATED]}))
        if identity:
            (folder / 'game-shader-keys.json').write_text(json.dumps({'version': version, 'source_romfs_sha256': romfs or self.ROMFS,
                                                                      'keys': [self.TRANSLATED, self.OTHER]}))
        return folder

    def test_every_shader_of_the_game_from_its_own_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(key_source(str(self.seed(tmp))), ('pokopia', {self.TRANSLATED, self.OTHER}, True))
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(key_source(str(self.seed(tmp, 'dkb'))), ('dkb', {self.TRANSLATED, self.OTHER}, True))

    def test_a_seed_without_it_is_not_every_shader(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(key_source(str(self.seed(tmp, identity=False))), ('pokopia', {self.TRANSLATED}, False))

    def test_it_must_name_the_shaders_by_the_lists_key_rule(self):
        # 2026-11-12: the Switch 2 key rule changed; a seed of the old one names no shader the lists name, and a full
        # seed's check would then take every row out of the game's list
        for rule in (None, 'nvn2-an-older-rule'):
            with tempfile.TemporaryDirectory() as tmp:
                with self.assertRaisesRegex(ValueError, 'shader key rule'):
                    key_source(str(self.seed(tmp, 'dkb', rule=rule)))
            # a seed made before it named every shader as well: its keys place inbox rows whatever app sent them
            # (held_under_the_rule), so keys of another rule would let that rule's rows into the list
            with tempfile.TemporaryDirectory() as tmp:
                with self.assertRaisesRegex(ValueError, 'shader key rule'):
                    key_source(str(self.seed(tmp, 'pkp', identity=False, rule=rule)))

    def test_it_must_be_of_the_same_game_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(ValueError, 'other game files'):
                key_source(str(self.seed(tmp, romfs='d' * 64)))

    def test_the_merge_will_not_run_with_a_seed_that_names_only_what_it_translated(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = subprocess.run([sys.executable, str(TOTK / 'scripts/collect_shaders.py'), '--inbox', 'https://inbox.test',
                                  '--seed', str(self.seed(tmp, 'dkb', identity=False))],
                                 capture_output=True, text=True, env={**os.environ, 'SHADER_INBOX_TOKEN': 't'})
            self.assertEqual(run.returncode, 2)
            self.assertIn('package dkb again', run.stderr)

    def test_bananza_is_complete_and_pokopia_not_yet(self):
        # Bananza: all 213 shader keys its installs sent were among its corpus's 22,854. Pokopia: 24 of 333 among its
        # 131,090 (2026-11-12): its corpus misses shaders the game uses, so its rows are not refused by it
        self.assertIn('dkb', collect_shaders.COMPLETE)
        self.assertNotIn('pokopia', collect_shaders.COMPLETE)


class OwnerTests(unittest.TestCase):
    """Which list a row goes to: what its shaders are, the app's game only as the default (user 2026-11-12: "根治")."""
    TOTK, BOTW, OOT, NEW = 'a' * 64, 'b' * 64, 'c' * 64, 'f' * 64

    def keys(self):
        keys = {g: set() for g in collect_shaders.GAMES}
        keys['totk'] = {self.TOTK, self.BOTW}; keys['botw'] = {self.BOTW}; keys['oot'] = {self.OOT}
        return keys

    def test_the_named_game_when_it_holds_the_shaders(self):
        self.assertEqual(owner([self.OOT], 'oot', self.keys()), ('oot', 'named'))
        self.assertEqual(owner([self.BOTW], 'totk', self.keys()), ('totk', 'named'), 'a shader both games have, sent by one')

    def test_another_game_when_only_it_holds_them(self):
        self.assertEqual(owner([self.TOTK, self.TOTK], 'oot', self.keys()), ('totk', 'other'))
        self.assertEqual(owner([self.TOTK], 'wonder', self.keys()), ('totk', 'other'))

    def test_left_out_when_several_other_games_hold_them(self):
        self.assertEqual(owner([self.BOTW], 'oot', self.keys()), (None, 'shared'))

    def test_a_new_shader_is_the_named_games_unless_its_seed_names_all_its_shaders(self):
        self.assertEqual(owner([self.NEW], 'totk', self.keys()), ('totk', 'named'))
        self.assertEqual(owner([self.NEW], 'wonder', self.keys()), ('wonder', 'named'))
        self.assertEqual(owner([self.NEW], 'oot', self.keys()), (None, 'outside'))
        self.assertEqual(owner([self.OOT, self.NEW], 'oot', self.keys()), (None, 'outside'))
        self.assertEqual(owner([], 'oot', self.keys()), (None, 'outside'))


class ShaderInboxTests(unittest.TestCase):
    """The rows the apps sent over HTTPS (the shader inbox), the only way contributions come in."""
    TOTK, BOTW, OOT, NEW = 'a' * 64, 'b' * 64, 'c' * 64, 'f' * 64

    @staticmethod
    def pending(rows):
        return [{'id': str(i + 1), 'kind': r[0], 'body': r, 'players': 1, 'versions': ['1.0.0'], 'platforms': ['mac'],
                 'aside': None} for i, r in enumerate(rows)]

    def keys(self):
        keys = {g: set() for g in collect_shaders.GAMES}
        keys['totk'] = {self.TOTK, self.BOTW}; keys['botw'] = {self.BOTW}; keys['oot'] = {self.OOT}
        return keys

    def merge(self, by_game, keys=None):
        keys = keys or self.keys()
        lists = lists_for()
        with mock.patch.object(collect_shaders, 'inbox_pending', lambda base, token, game: by_game.get(game, [])):
            done = collect_shaders.merge_inbox('https://inbox.test', 't', lists, keys, {})
        return lists, keys, {game: (line, ids, aside) for line, game, ids, aside in done}

    def test_another_games_pipelines_an_app_sent_go_to_that_game(self):
        # 2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines and they went into Ocarina of Time's list
        theirs = pipeline(self.TOTK, self.TOTK)
        body = ['\t'.join(theirs), f'V\t{self.OOT}\t{{}}', '\t'.join(pipeline(self.OOT, self.OOT))]
        lists, _, done = self.merge({'oot': self.pending(body)})
        self.assertIn(theirs, lists['totk'].warm)
        self.assertNotIn(theirs, lists['oot'].warm)
        self.assertEqual(lists['oot'].variants, {(self.OOT, '{}')})
        self.assertIn(pipeline(self.OOT, self.OOT), lists['oot'].warm)
        self.assertIn("1 rows of another game's shaders went to it", done['oot'][0])
        self.assertEqual(done['oot'][1], ['1', '2', '3'])

    def test_rows_outside_a_full_seed_no_game_has_stay_in_the_inbox(self):
        lists, _, done = self.merge({'oot': self.pending([f'V\t{self.NEW}\t{{}}', f'V\t{self.OOT}\t{{}}'])})
        self.assertEqual(lists['oot'].variants, {(self.OOT, '{}')})
        self.assertTrue(all(not s.variants for g, s in lists.items() if g != 'oot'))
        self.assertEqual(done['oot'][1], ['2'], 'the row nobody holds is not marked done')
        self.assertEqual(done['oot'][2], {'1': 'unrecognized'}, 'it is set aside, no longer waiting to merge')
        self.assertIn("1 rows of shaders no game here has and outside oot's full seed (set aside)", done['oot'][0])

    def test_rows_several_other_games_hold_are_left_out(self):
        lists, _, done = self.merge({'oot': self.pending([f'V\t{self.BOTW}\t{{}}'])})
        self.assertTrue(all(not s.variants for s in lists.values()))
        self.assertIn('1 rows several games share (set aside)', done['oot'][0])
        self.assertEqual(done['oot'][1], [], 'not merged: never marked done')
        self.assertEqual(done['oot'][2], {'1': 'shared'})

    def test_a_game_without_a_full_seed_takes_new_shaders_and_shared_ones(self):
        lists, keys, done = self.merge({'botw': self.pending([f'V\t{self.NEW}\t{{}}', f'V\t{self.BOTW}\t{{}}']),
                                        'wonder': self.pending([f'V\t{"e" * 64}\t{{}}'])})
        self.assertEqual(lists['botw'].variants, {(self.NEW, '{}'), (self.BOTW, '{}')})
        self.assertEqual(lists['totk'].variants, set())
        self.assertEqual(lists['wonder'].variants, {('e' * 64, '{}')})
        self.assertIn('e' * 64, keys['wonder'], 'what it merged names its shaders for later rows')
        self.assertEqual(done['botw'][1], ['1', '2'])

    def test_switch_2_rows_only_from_apps_of_the_current_key_rule(self):
        # an app made before the key rule (nvn_ctl.h NVN2_KEY_RULE) sends keys no list or seed names: never merged, set aside
        # as such; one this repository cannot place (a fork, a build outside git, an export without builds) is set aside too
        rows = self.pending([f'V\t{"1" * 64}\t{{}}', f'V\t{"2" * 64}\t{{}}', f'V\t{"3" * 64}\t{{}}', f'V\t{"4" * 64}\t{{}}'])
        for row, builds in zip(rows, (['old1', 'new1'], ['old1', 'old2'], ['fork1'], None)):
            if builds:
                row['builds'] = builds
        rule = {'new1': 'yes', 'old1': 'no', 'old2': 'no', 'fork1': 'unknown'}
        with mock.patch.object(collect_shaders, 'key_rule_commit', lambda: 'k' * 40), \
                mock.patch.object(collect_shaders, 'build_rule', lambda build, since: rule[build]):
            lists, _, done = self.merge({'pokopia': rows})
        self.assertEqual(lists['pokopia'].variants, {('1' * 64, '{}')})
        self.assertEqual(done['pokopia'][1], ['1'])
        self.assertEqual(done['pokopia'][2], {'2': 'old-key-rule', '3': 'unrecognized', '4': 'unrecognized'})
        self.assertIn('1 only from apps of an older shader key rule (set aside, not merged)', done['pokopia'][0])
        self.assertIn('2 from app builds not in this repository, of shaders no game here holds (set aside)',
                      done['pokopia'][0])

    def test_switch_2_rows_go_by_the_shaders_they_name_before_their_apps_build(self):
        # 2026-11-25: 1,812 Bananza and 157 Pokopia rows stayed in the inbox because their apps' build was no commit of this
        # repository: "458753" / "655361" (the CFBundleVersion an app without MNGSourceCommit reports), an iPhone's "1", two
        # forks' commits. 1,571 and 157 of them named only shaders the game's keys hold. A key is the shader's bytes under
        # the lists' key rule, so a row whose shaders a Switch 2 game of that rule holds is of the rule, whatever app sent
        # it; the build decides only for a row none of them holds.
        mine, mine2, theirs, new, new2 = '5' * 64, '6' * 64, '7' * 64, '8' * 64, '9' * 64
        keys = self.keys(); keys['dkb'] = {mine, mine2}; keys['pokopia'] = {theirs}
        dkb = self.pending([f'V\t{mine}\t{{}}', '\t'.join(pipeline(mine, mine)), f'V\t{new}\t{{}}',
                            '\t'.join(pipeline(mine, new)), f'V\t{mine2}\t{{}}', f'V\t{new2}\t{{}}'])
        for row, builds in zip(dkb, (['458753'], ['458753', '1'], ['1'], ['1'], ['old1'], ['old1'])):
            row['builds'] = builds
        pkp = self.pending([f'V\t{theirs}\t{{}}', f'V\t{new}\t{{}}', f'V\t{self.TOTK}\t{{}}'])
        for row in pkp:
            row['builds'] = ['655361']
        rule = {'458753': 'unknown', '655361': 'unknown', '1': 'unknown', 'old1': 'no'}
        with mock.patch.object(collect_shaders, 'key_rule_commit', lambda: 'k' * 40), \
                mock.patch.object(collect_shaders, 'build_rule', lambda build, since: rule[build]):
            lists, _, done = self.merge({'dkb': dkb, 'pokopia': pkp}, keys)
        self.assertEqual(lists['dkb'].variants, {(mine, '{}'), (mine2, '{}')})
        self.assertIn(pipeline(mine, mine), lists['dkb'].warm)
        self.assertNotIn(pipeline(mine, new), lists['dkb'].warm, 'one shader no game holds: not placed by what it names')
        self.assertEqual(done['dkb'][1], ['1', '2', '5'], 'the rows no game holds are not merged')
        self.assertEqual(done['dkb'][2], {'6': 'old-key-rule', '3': 'unrecognized', '4': 'unrecognized'})
        self.assertIn('3 placed by the shaders they name (their app builds are of an older key rule or not in this '
                      'repository)', done['dkb'][0])
        self.assertIn('1 only from apps of an older shader key rule (set aside, not merged)', done['dkb'][0])
        self.assertIn('2 from app builds not in this repository, of shaders no game here holds (set aside)',
                      done['dkb'][0])
        self.assertEqual(lists['pokopia'].variants, {(theirs, '{}')},
                         'a shader no game holds is not a new shader of the game on the word of a build no one can place')
        self.assertEqual(lists['totk'].variants, set(), 'keys of another rule (a Switch 1 game\'s) do not say the row\'s rule')
        self.assertEqual(done['pokopia'][1], ['1'])

    def test_only_a_switch_2_game_of_the_lists_rule_places_a_row_by_its_shaders(self):
        # Ocarina of Time's keys follow another rule (nvn_ctl.h "nvn2-ctl48-zero-30", the one Bananza and Pokopia left),
        # and its seed records none: a key it holds does not say the row is of the lists' rule
        mine, theirs = '5' * 64, '7' * 64
        keys = self.keys(); keys['dkb'] = {mine}; keys['pokopia'] = {theirs}
        held = lambda *lines: collect_shaders.held_under_the_rule('\n'.join(lines) + '\n', keys)
        self.assertTrue(held(f'V\t{mine}\t{{}}'))
        self.assertTrue(held('\t'.join(pipeline(theirs, theirs))), 'the other Switch 2 game holds it: owner() sends it there')
        self.assertFalse(held(f'V\t{self.OOT}\t{{}}'))
        self.assertFalse(held(f'V\t{self.TOTK}\t{{}}'))
        self.assertFalse(held('\t'.join(pipeline(mine, theirs))), 'one game must hold every shader of a pipeline')
        self.assertFalse(held('\t'.join(pipeline('', ''))), 'a pipeline naming no shader says nothing')
        self.assertFalse(held(f'V\t{mine}\tnot a bind state'), 'a line the merge cannot read')
        self.assertFalse(held(f'V\t{mine}\t{{}}', f'V\t{"8" * 64}\t{{}}'), 'every line of the row')
        self.assertFalse(held(''))

    def test_what_the_current_rules_apps_bring_names_the_shaders_for_the_rest_of_the_round(self):
        # Pokopia makes shaders at run time, so its keys grow with what current apps send. An older app's pipeline of
        # such a shader arrived first: it is taken in the same round, not marked done unmerged for good.
        made, other = '5' * 64, '6' * 64
        rows = self.pending(['\t'.join(pipeline(made, made)), f'V\t{made}\t{{}}', f'V\t{other}\t{{}}'])
        for row, builds in zip(rows, (['old1'], ['new1'], ['old1'])):
            row['builds'] = builds
        rule = {'new1': 'yes', 'old1': 'no'}
        with mock.patch.object(collect_shaders, 'key_rule_commit', lambda: 'k' * 40), \
                mock.patch.object(collect_shaders, 'build_rule', lambda build, since: rule[build]):
            lists, _, done = self.merge({'pokopia': rows})
        self.assertEqual(lists['pokopia'].variants, {(made, '{}')})
        self.assertIn(pipeline(made, made), lists['pokopia'].warm)
        self.assertEqual(done['pokopia'][1], ['1', '2'], 'the inbox\'s order; the third names nothing: set aside')
        self.assertEqual(done['pokopia'][2], {'3': 'old-key-rule'})
        self.assertIn('1 only from apps of an older shader key rule (set aside, not merged)', done['pokopia'][0])

    def test_a_sender_that_named_its_key_rule_is_placed_by_it_not_by_its_build(self):
        # Apps since 2026-11-25 name the rule their file was written with; the inbox's export pairs it with the build
        # (sources: [build, rule]). The build, a guess, places only a sender that named none.
        new = ['1' * 64, '2' * 64, '3' * 64, '4' * 64, '5' * 64]
        rows = self.pending([f'V\t{key}\t{{}}' for key in new])
        rows[0]['sources'] = [['458753', collect_shaders.KEY_RULE]]         # no commit, the current rule: taken
        rows[1]['sources'] = [['1', 'nvn2-ctl48-zero-30']]                  # an older rule by name: done, never merged
        rows[2]['sources'] = [['655361', None]]                             # says neither: set aside
        rows[3]['sources'] = [['new1', None], ['1', 'nvn2-ctl48-zero-30']]  # one sender of the current rule is enough
        # a rule this checkout does not know (a fork's, or the next one before the lists move to it) is not an older one:
        # the row is set aside, looked at again in the next merge
        rows[4]['sources'] = [['fork9', 'nvn2-a-rule-of-later']]
        self.assertIn('nvn2-ctl48-zero-30', collect_shaders.OLDER_KEY_RULES)
        self.assertNotIn(collect_shaders.KEY_RULE, collect_shaders.OLDER_KEY_RULES)
        for row in rows:
            row['builds'] = [build for build, _ in row['sources']]
        rule = {'655361': 'unknown', 'new1': 'yes'}   # git is not asked about a build whose app named its rule (KeyError)
        with mock.patch.object(collect_shaders, 'key_rule_commit', lambda: 'k' * 40), \
                mock.patch.object(collect_shaders, 'build_rule', lambda build, since: rule[build]):
            lists, _, done = self.merge({'pokopia': rows})
        self.assertEqual(lists['pokopia'].variants, {(new[0], '{}'), (new[3], '{}')})
        self.assertEqual(done['pokopia'][1], ['1', '4'])
        self.assertEqual(done['pokopia'][2], {'2': 'old-key-rule', '3': 'unrecognized', '5': 'unrecognized'})
        self.assertIn('1 only from apps of an older shader key rule (set aside, not merged)', done['pokopia'][0])
        self.assertIn('2 from app builds not in this repository, of shaders no game here holds (set aside)',
                      done['pokopia'][0])
        self.assertEqual(collect_shaders.sent_under(rows[0], None), {'yes'}, 'a named rule needs no commit of the rule')
        self.assertEqual(collect_shaders.sent_under({'builds': ['0123abc']}, None), {'unknown'}, 'an export without sources')

    def test_without_the_rules_commit_no_switch_2_row_is_placed(self):
        rows = self.pending([f'V\t{"1" * 64}\t{{}}'])
        rows[0]['builds'] = ['0123abc']
        with mock.patch.object(collect_shaders, 'key_rule_commit', lambda: None):
            lists, _, done = self.merge({'pokopia': rows})
        self.assertEqual(lists['pokopia'].variants, set())
        self.assertEqual(done['pokopia'][1], [])
        self.assertEqual(done['pokopia'][2], {'1': 'unrecognized'}, 'looked at again next round')

    def test_a_build_is_placed_by_git(self):
        head = subprocess.run(['git', '-C', str(TOTK), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
        first = subprocess.run(['git', '-C', str(TOTK), 'rev-list', '--max-parents=0', 'HEAD'], capture_output=True,
                               text=True).stdout.split()[0]
        self.assertEqual(collect_shaders.build_rule(head[:7], first), 'yes')
        self.assertEqual(collect_shaders.build_rule(first[:7], head), 'no' if first != head else 'yes')
        self.assertEqual(collect_shaders.build_rule('dev', head), 'unknown')
        self.assertEqual(collect_shaders.build_rule('0' * 12, head), 'unknown')
        self.assertEqual(collect_shaders.build_rule(head[:7], None), 'unknown')

    def test_a_failed_export_takes_nothing(self):
        def broken(base, token, game):
            raise ValueError('/v1/export: HTTP 401 unauthorized')
        lists = lists_for()
        with mock.patch.object(collect_shaders, 'inbox_pending', broken):
            done = collect_shaders.merge_inbox('https://inbox.test', 't', lists, self.keys(), {})
        self.assertTrue(done and all(ids == [] and aside == {} and 'HTTP 401' in line for line, _, ids, aside in done))

    def test_pending_follows_the_pages(self):
        # the new rows and the ones an earlier merge set aside (looked at again), in the inbox's order
        pages = {('new', 0): {'rows': [{'id': '1'}, {'id': '4'}], 'next': '4'}, ('new', 4): {'rows': [{'id': '5'}], 'next': None},
                 ('aside', 0): {'rows': [{'id': '3', 'aside': 'shared'}], 'next': None}}
        asked = []
        def call(base, token, path, payload=None):
            asked.append(path)
            status = path.split('status=')[1].split('&')[0]
            return pages[status, int(path.split('after=')[1].split('&')[0])]
        with mock.patch.object(collect_shaders, 'inbox_call', call):
            rows = collect_shaders.inbox_pending('https://inbox.test', 't', 'totk')
        self.assertEqual([r['id'] for r in rows], ['1', '3', '4', '5'])
        self.assertEqual(len(asked), 3)
        self.assertTrue(all(p.startswith('/v1/export?game=totk&') for p in asked))

    def test_an_inbox_that_returns_new_rows_for_any_status_gives_each_once(self):
        # an inbox from before rows could be set aside does not know status: it answers with the new rows again
        def call(base, token, path, payload=None):
            return {'rows': [{'id': '1'}, {'id': '2'}], 'next': None}
        with mock.patch.object(collect_shaders, 'inbox_call', call):
            rows = collect_shaders.inbox_pending('https://inbox.test', 't', 'totk')
        self.assertEqual([r['id'] for r in rows], ['1', '2'])

    def test_rows_set_aside_before_are_looked_at_again(self):
        rows = self.pending([f'V\t{self.OOT}\t{{}}', f'V\t{self.NEW}\t{{}}', f'V\t{"d" * 64}\t{{}}'])
        rows[0]['aside'] = 'unrecognized'   # its game holds it now: merged, marked done
        rows[1]['aside'] = 'unrecognized'   # still no game's: nothing to tell the inbox
        rows[2]['aside'] = 'shared'         # set aside for another reason now
        lists, _, done = self.merge({'oot': rows})
        self.assertEqual(lists['oot'].variants, {(self.OOT, '{}')})
        self.assertEqual(done['oot'][1], ['1'])
        self.assertEqual(done['oot'][2], {'3': 'unrecognized'})

    def test_an_inbox_that_cannot_set_rows_aside_is_not_asked_to(self):
        # its mark would take "aside" for "done": the rows would read as merged
        rows = self.pending([f'V\t{self.NEW}\t{{}}', f'V\t{self.OOT}\t{{}}'])
        for row in rows:
            del row['aside']
        lists, _, done = self.merge({'oot': rows})
        self.assertEqual(done['oot'][1], ['2'])
        self.assertEqual(done['oot'][2], {})
        self.assertIn('the inbox cannot set rows aside yet (deploy the site): 1 rows stay waiting', done['oot'][0])

    def test_rows_of_builds_that_keyed_a_game_by_another_games_rule_are_set_aside_as_such(self):
        # 2026-11-30: the 306 Ocarina of Time rows waiting since 2026-11-13 came from one install of d763c68: Ocarina of Time
        # built the shared graphics layer from f8b7dfbd and took Bananza's and Pokopia's key rule with it until 6dd9ab5c
        head = subprocess.run(['git', '-C', str(TOTK), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
        rows = self.pending([f'V\t{self.NEW}\t{{}}', f'V\t{"d" * 64}\t{{}}', f'V\t{"e" * 64}\t{{}}',
                             f'V\t{"9" * 64}\t{{}}'])
        for row, sources in zip(rows, ([['d763c68', None]], [[head[:7], None]], [['d763c68', None], ['dev', None]],
                                       [['d763c68', None], ['d763c68', 'nvn2-ctl48-zero-30']])):
            row['sources'] = sources
        lists, _, done = self.merge({'oot': rows})
        self.assertEqual(lists['oot'].variants, set())
        self.assertEqual(done['oot'][2], {'1': 'old-key-rule', '2': 'unrecognized', '3': 'unrecognized',
                                          '4': 'unrecognized'}, 'every sender must be such a build')
        self.assertIn('1 of them from builds that keyed oot\'s shaders by another game\'s rule', done['oot'][0])

    def test_a_switch_2_row_a_build_cannot_place_goes_by_the_keys_its_list_had_under_the_older_rule(self):
        # 2026-11-30: 239 Bananza rows from iPhones (build "1", no commit) waited since 2026-11-12: 235 keys, every one in
        # Bananza's list as it was before the lists moved to the current rule, none in it now
        since = collect_shaders.key_rule_commit()
        self.assertTrue(since, 'the rule is committed')
        older = collect_shaders.older_rule_keys('dkb')
        self.assertGreater(len(older), 1000, "Bananza's list before the rule's commit")
        old_key, new_key = sorted(older)[0], '9' * 64
        keys = self.keys(); keys['dkb'] = {'5' * 64}
        rows = self.pending([f'V\t{old_key}\t{{}}', f'V\t{new_key}\t{{}}'])
        for row in rows:
            row['builds'] = ['1']
        with mock.patch.object(collect_shaders, 'build_rule', lambda build, since: 'unknown'):
            lists, _, done = self.merge({'dkb': rows}, keys)
        self.assertEqual(lists['dkb'].variants, set())
        self.assertEqual(done['dkb'][2], {'1': 'old-key-rule', '2': 'unrecognized'})

    def test_the_mark_names_each_reason_rows_are_set_aside_for(self):
        sent = []
        def call(base, token, path, payload=None):
            sent.append((path, payload))
            return {'marked': len(payload['ids'])}
        inbox = [('line', 'oot', ['1', '2'], {'3': 'old-key-rule', '4': 'unrecognized', '5': 'old-key-rule'}),
                 ('line', 'dkb', [], {})]
        printed = io.StringIO()   # run.sh reads the tests' last line: nothing of this may follow it
        with mock.patch.object(collect_shaders, 'inbox_call', call), contextlib.redirect_stdout(printed):
            collect_shaders.mark_inbox('https://inbox.test', 't', inbox, 'abc1234')
        self.assertEqual(printed.getvalue().splitlines(), ['inbox oot: 2 rows marked done (abc1234)',
                                                           'inbox oot: 2 rows set aside (old-key-rule, abc1234)',
                                                           'inbox oot: 1 rows set aside (unrecognized, abc1234)'])
        self.assertEqual(sent, [('/v1/mark', {'game': 'oot', 'ids': ['1', '2'], 'ref': 'abc1234'}),
                                ('/v1/mark', {'game': 'oot', 'ids': ['3', '5'], 'ref': 'abc1234', 'aside': 'old-key-rule'}),
                                ('/v1/mark', {'game': 'oot', 'ids': ['4'], 'ref': 'abc1234', 'aside': 'unrecognized'})])

    def test_the_token_never_reaches_the_command_line(self):
        seen = {}
        def run(cmd, **kwargs):
            seen['cmd'] = cmd
            seen['header'] = Path(cmd[cmd.index('-H') + 1][1:]).read_text()
            seen['mode'] = Path(cmd[cmd.index('-H') + 1][1:]).stat().st_mode & 0o777
            return subprocess.CompletedProcess(cmd, 0, '{"success":true,"data":{"marked":2}}\n200', '')
        with mock.patch.object(collect_shaders.subprocess, 'run', run):
            data = collect_shaders.inbox_call('https://inbox.test', 'secret-token', '/v1/mark', {'ids': ['1']})
        self.assertEqual(data, {'marked': 2})
        self.assertEqual(seen['cmd'][0], '/usr/bin/curl')
        self.assertFalse(any('secret-token' in arg for arg in seen['cmd']))
        self.assertIn('Authorization: Bearer secret-token', seen['header'])
        self.assertEqual(seen['mode'], 0o600)

    def test_a_refused_answer_is_an_error(self):
        reply = subprocess.CompletedProcess([], 0, '{"success":false,"error":"unauthorized"}\n401', '')
        with mock.patch.object(collect_shaders.subprocess, 'run', lambda cmd, **kw: reply):
            with self.assertRaisesRegex(ValueError, 'HTTP 401 unauthorized'):
                collect_shaders.inbox_call('https://inbox.test', 't', '/v1/export?game=totk')

    def test_the_script_will_not_run_without_the_full_seed(self):
        run = subprocess.run([sys.executable, str(TOTK / 'scripts/collect_shaders.py'), '--inbox', 'https://inbox.test'],
                             capture_output=True, text=True, env={**os.environ, 'SHADER_INBOX_TOKEN': 't'})
        self.assertEqual(run.returncode, 2)
        self.assertIn('no seed of oot', run.stderr)


class MeshAndComputeRowsTests(unittest.TestCase):
    """2026-11-30: a player's Ocarina of Time session drew 3 mesh pipelines no list had (383, 265 and 69 ms each at their
    draw), and 97 of the 100 mesh rows this Mac had ever recorded were in no list: the runtime contributed no M or C row
    and this merge dropped them ("97 lines dropped"). An M row is ('M', task variant or '-', key), a C row ('C', variant)."""
    MESH, FRAG, TASK, COMPUTE = 'd' * 64, 'e' * 64, '9' * 64, '8' * 64

    def rows(self):
        key = pipeline(self.MESH, self.FRAG)[1]
        return f'M\t-\t{key}', f'M\t{name(self.TASK)}\t{key}', f'C\t{name(self.COMPUTE)}'

    def test_mesh_and_compute_rows_are_taken(self):
        plain, tasked, compute = self.rows()
        items, dropped = contribution_items('\n'.join(['# header', plain, tasked, compute, plain]) + '\n')
        self.assertEqual(dropped, 0)
        self.assertEqual([line for line, _ in items], [plain, tasked, compute], 'each once')
        shaders = [sorted(collect_shaders.item_shaders(item)) for _, item in items]
        self.assertEqual(shaders, [sorted([self.MESH, self.FRAG]), sorted([self.MESH, self.FRAG, self.TASK]), [self.COMPUTE]])

    def test_a_mesh_row_naming_a_shader_no_one_holds_stays_out_of_a_full_seed_game(self):
        lists = lists_for(('oot', 'totk'))
        _, tasked, _ = self.rows()
        keys = {'oot': {self.MESH, self.FRAG}, 'totk': set()}   # the task shader is no game's
        line, left = collect_shaders.merge_text('file', tasked + '\n', 'oot', lists, keys, {})
        self.assertEqual(lists['oot'].warm, set() if isinstance(lists['oot'].warm, set) else type(lists['oot'].warm)())
        self.assertEqual(left, {tasked: collect_shaders.UNRECOGNIZED})

    def test_mesh_rows_go_only_to_a_game_with_its_own_merge(self):
        # a mesh pipeline is Ocarina of Time's (the Switch 2 games of games/totk draw none); the shared shader_list.py
        # cannot keep an M row, so another game's list never gets one, whatever app sent it
        lists = lists_for(('pokopia',))
        plain, _, compute = self.rows()
        items, _ = contribution_items(plain + '\n' + compute + '\n')
        part = collect_shaders.merge_items('pokopia', items, lists, {})
        self.assertNotIn(('M',), {row[:1] for row in lists['pokopia'].warm})
        self.assertIn(('C', name(self.COMPUTE)), lists['pokopia'].warm, 'a compute row is any game\'s')
        self.assertIn('1 mesh rows left out (only a game with its own merge keeps them)', part)

    def test_the_runtime_contributes_the_mesh_and_compute_pipelines_it_builds(self):
        # every place that records an M or C row for this Mac (pso_user_record) also hands it to the contribution file
        nvn = TOTK / 'third_party/d2r_gfx/gfx/nvn'
        mesh = game_text((nvn / 'nvn_mesh_tasks.inc'))
        at = mesh.index('pso_user_record("M\\t%s\\t%s\\n"')
        self.assertIn('pso_contribute_mesh(', mesh[at:at + 200], 'a mesh pipeline built at its draw')
        mtl = game_text((nvn / 'nvn_mtl.m'))
        at = mtl.index('pso_user_record("C\\t%s\\n", cs->key)')
        self.assertIn('pso_contribute_compute(cs->key)', mtl[at:at + 120], 'a compute pipeline built at its dispatch')
        self.assertEqual(mtl.count('pso_user_record("C\\t'), 1, 'one place records compute pipelines')
        contrib = game_text((nvn / 'totk_shader_contrib.h'))
        self.assertIn('[line hasPrefix:@"M\\t"] || [line hasPrefix:@"C\\t"]', contrib, 'M and C rows are rows of the file')

    def test_every_copy_that_contributes_render_pipelines_contributes_compute_ones(self):
        # the other games carry their own copy of the graphics layer (2026-11-30: Wonder's and Mario Kart World's had the
        # same gap, ported from games/totk 68c61df4); a copy with no pso_contribute sends no pipeline at all
        copies = [p for p in sorted(TOTK.parent.glob('*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'))
                  if not p.parents[2].is_symlink() and 'static void pso_contribute(' in game_text(p)]
        self.assertGreaterEqual(len(copies), 3, [str(p) for p in copies])
        for mtl in copies:
            with self.subTest(game=mtl.parents[4].name):
                text = game_text(mtl)
                at = text.index('pso_user_record("C\\t%s\\n", cs->key)')
                self.assertIn('pso_contribute_compute(cs->key)', text[at:at + 120])
                # the header this copy includes: Fortune's Weave's is fefw_shader_contrib.h (after PR #2471)
                named = re.search(r'#include "(\w*shader_contrib\.h)"', text)
                header = named.group(1) if named else 'totk_shader_contrib.h'
                self.assertIn('[line hasPrefix:@"C\\t"]', game_text(mtl.parent / header))

    @unittest.skipUnless((TOTK.parent / 'oot/assets/shader_list.tsv').is_file(), 'needs the Ocarina of Time list')
    def test_a_new_mesh_row_merges_into_ocarina_of_times_list(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'shader_list.tsv'
            shutil.copy2(TOTK.parent / 'oot/assets/shader_list.tsv', path)
            shared = collect_shaders.load_list('oot', path)
            oot = collect_shaders.own_module('oot')
            listed = next(oot.warm_row(line.rstrip('\n').split('\t')) for line in game_text(path).splitlines() if line.startswith('M\t'))
            key = bytearray(bytes.fromhex(listed[2])); key[-1] ^= 0x01   # the same shaders (their bind states are known), another state
            row = f'M\t{listed[1]}\t{key.hex()}'
            meshes = sum(1 for r in shared.warm if r[0] == 'M')
            items, dropped = contribution_items(row + '\n')
            self.assertEqual(dropped, 0)
            part = collect_shaders.merge_items('oot', items, {'oot': shared}, {})
            self.assertEqual(part, 'oot 1 rows (1 new)')
            self.assertEqual(sum(1 for r in shared.warm if r[0] == 'M'), meshes + 1)


class OcarinaOfTimeListTests(unittest.TestCase):
    """Ocarina of Time's seed names every shader of its files (collect_shaders.COMPLETE): its list never keeps another's."""
    LIST = TOTK.parent / 'oot/assets/shader_list.tsv'
    TOTK_KEY, OOT_KEY = 'a' * 64, 'c' * 64

    def test_rows_outside_its_seed_leave_its_list_for_the_game_that_holds_them(self):
        lists = lists_for(('oot', 'totk', 'botw'))
        ours, theirs, tiles = pipeline(self.OOT_KEY, self.OOT_KEY), pipeline(self.TOTK_KEY, self.TOTK_KEY), \
            ('T', pipeline(self.TOTK_KEY, self.TOTK_KEY)[1], '5:3;')
        lists['oot'].add_variant(self.OOT_KEY, '{}')
        for row in (ours, theirs, tiles):
            lists['oot'].add_warm(row, 'm')
        keys = {'oot': {self.OOT_KEY}, 'totk': {self.TOTK_KEY}, 'botw': set()}
        line = collect_shaders.drop_foreign('oot', lists, keys, {self.OOT_KEY})
        self.assertEqual(list(lists['oot'].warm), [ours])
        self.assertEqual(set(lists['totk'].warm), {theirs, tiles})
        self.assertIn('0 variants and 2 pipeline rows', line)
        self.assertIn('2 new to the game that holds them', line)
        self.assertEqual(collect_shaders.foreign_rows('oot', lists['oot'], {self.OOT_KEY}), (set(), []))
        self.assertEqual(collect_shaders.drop_foreign('oot', lists, keys, {self.OOT_KEY}), '', 'clean: nothing to say')

    @unittest.skipUnless(LIST.is_file(), 'needs the Ocarina of Time list')
    def test_merged_by_its_own_script_keeping_mesh_rows(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'games/oot/assets/shader_list.tsv'; path.parent.mkdir(parents=True)
            shutil.copy2(self.LIST, path)
            meshes = sum(1 for line in game_text(path).splitlines() if line.startswith('M\t'))
            self.assertGreater(meshes, 0)
            shared = collect_shaders.load_list('oot', path)
            key = 'f' * 64
            items, _ = contribution_items(f'V\t{key}\t{{}}\n')
            part = collect_shaders.merge_items('oot', items, {'oot': shared}, {})
            self.assertEqual(part, 'oot 1 rows (1 new)')
            saved = collect_shaders.GAMES['oot']
            collect_shaders.GAMES['oot'] = path
            try:
                collect_shaders.save_list('oot', shared)
            finally:
                collect_shaders.GAMES['oot'] = saved
            text = game_text(path)
            self.assertTrue(text.startswith('# Ocarina of Time'), text[:60])
            self.assertEqual(sum(1 for line in text.splitlines() if line.startswith('M\t')), meshes)
            self.assertIn(f'V\t{key}\t{{}}', text)


class ListFileTests(unittest.TestCase):
    KEY_A, KEY_W = 'a' * 64, 'e' * 64

    def test_another_game_s_list_keeps_its_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'odyssey/assets/shader_list.tsv'
            saved = collect_shaders.GAMES['odyssey']
            collect_shaders.GAMES['odyssey'] = path
            try:
                shared = ShaderList(); shared.variants.add((self.KEY_W, '{}'))
                collect_shaders.save_list('odyssey', shared)   # a new list: a header naming the game
                self.assertTrue(game_text(path).startswith('# Super Mario Odyssey shader list v1'))
                path.write_text('# Odyssey list, chain v4\n' + game_text(path).split('\n', 2)[2])
                shared.variants.add((self.KEY_A, '{}'))
                collect_shaders.save_list('odyssey', shared)
                text = game_text(path)
                self.assertTrue(text.startswith('# Odyssey list, chain v4\nV\t'), text[:80])
                self.assertEqual(len(ShaderList.load(path).variants), 2)
            finally:
                collect_shaders.GAMES['odyssey'] = saved

    def test_a_pipeline_naming_a_bind_state_no_row_gives_is_not_merged(self):
        # 2026-11-11, #2020 / PR #2092: two such rows reached Pokopia's list, and packaging stopped in resolve
        deps = '{"tex":{"0":"cube"}}'
        named = f'{self.KEY_W}-{suffix(answers_for(json.loads(deps)))}_b'
        def key(vs, fs):
            return (vs.encode().ljust(80, b'\0') + fs.encode().ljust(80, b'\0') + b'\x07' * 40).hex()
        text = (f'V\t{self.KEY_W}\t{deps}\nR\t{key(named, named)}\n'
                f'R\t{key(self.KEY_W + "-" + "9" * 12 + "_b", named)}\n')   # an older game wrote no V row for this one
        for game in ('totk', 'wonder'):
            with self.subTest(game=game):
                lists = lists_for((game,))
                items, _ = contribution_items(text)
                part = collect_shaders.merge_items(game, items, lists, {})
                self.assertEqual(len(lists[game].warm), 1)
                self.assertIn('1 naming bind states the file does not give', part)


class FileInputTests(unittest.TestCase):
    """--file <game>=<path> (2026-11-18, user: "搜集 issue里的"): a contribution file at hand goes through the same merge as
    the inbox's rows; auto takes the game whose keys hold most of its shaders, and the rows still go by owner."""

    def rows(self, *keys):
        return ''.join(f'V\t{k}\t{{"attr":{{}},"fout":{{}},"img":{{}},"tex":{{}}}}\n' for k in keys)

    def test_auto_takes_the_game_holding_most_of_its_shaders(self):
        a, b, c = 'a' * 64, 'b' * 64, 'c' * 64
        keys = {'totk': {a, b}, 'botw': {c}}
        self.assertEqual(collect_shaders.file_game(self.rows(a, b, c), keys), 'totk')
        self.assertEqual(collect_shaders.file_game(self.rows(c), keys), 'botw')
        self.assertIsNone(collect_shaders.file_game(self.rows(a, c), keys))          # as many: no default
        self.assertIsNone(collect_shaders.file_game(self.rows('d' * 64), keys))      # no game holds any

    def test_a_file_merges_like_the_inbox_and_an_unknown_game_is_left_out(self):
        a = 'a' * 64
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'shader-list-contribution.txt'
            path.write_text('# a player\'s file\n' + self.rows(a))
            lists = lists_for(('totk', 'botw'))
            keys = {'totk': set(), 'botw': set()}
            with mock.patch.object(collect_shaders, 'GAMES', {g: collect_shaders.GAMES[g] for g in ('totk', 'botw')}):
                lines = collect_shaders.merge_files([f'totk={path}', f'nope={path}'], lists, keys, {})
        self.assertEqual(len(lists['totk'].variants), 1)
        self.assertEqual(len(lists['botw'].variants), 0)
        self.assertIn('(totk)', lines[0])
        self.assertIn('no game (nope): left out', lines[1])


class NoIssueRouteTests(unittest.TestCase):
    """User 2026-11-12: contributions come only through the apps' upload; nothing reads or asks for GitHub issues."""

    def test_the_collector_reads_no_issues(self):
        text = game_text((TOTK / 'scripts/collect_shaders.py'))
        for word in ('gh issue', "'gh'", 'issues/new', 'gist', '--close', 'reply'):
            self.assertNotIn(word, text)
        self.assertFalse((TOTK / 'scripts/collect_shader_issues.py').exists())


def upload_copies():
    """Every game's copy of the shader upload (totk_contrib_upload.h with totk_inbox_send). The files of that name in
    games/eow, lm3 and pla hold only the site's identity for their boards and screenshots: they send no shaders, so they
    are none of these (games/acnh's did until 2026-12-10)."""
    return [c for c in sorted(TOTK.parent.glob('*/third_party/d2r_gfx/gfx/nvn/totk_contrib_upload.h'))
            if 'totk_inbox_send(' in game_text(c)]


class ShaderInboxScheduleTests(unittest.TestCase):
    """Every game's copy of the upload (user 2026-11-10): the question has no row threshold, one upload at each start,
    then one an hour."""

    def test_every_copy_asks_without_rows_and_uploads_at_start_then_on_a_timer(self):
        # The three Zelda games (games/totk: TotK and BotW; games/oot) send every half hour (user 2026-11-11: "开机和半小时间隔"),
        # the other games every hour.
        copies = upload_copies()
        self.assertGreaterEqual(len(copies), 7)
        for copy in copies:
            text = game_text(copy)
            ask = text[text.index('static inline NSUInteger totk_inbox_should_ask'):]
            ask = ask[:ask.index('\n}\n')]
            self.assertNotIn('totk_contrib_due', ask, f'{copy}: the question waits for rows')
            zelda = copy.relative_to(TOTK.parent).parts[0] in ('totk', 'oot')
            every = '(30 * 60)' if zelda else '(60 * 60)'
            self.assertIn(f'#define TOTK_INBOX_EVERY {every}', text, f'{copy}: not every {"half hour" if zelda else "hour"}')
            self.assertIn('#define TOTK_INBOX_FIRST 20', text, f'{copy}: no upload at the start')


# The inbox is a project of its own (not in this repository): $SHADER_INBOX_DIR, else MacNativeGamesWeb/shader-inbox beside it.
INBOX = Path(os.environ.get('SHADER_INBOX_DIR') or TOTK.parents[2] / 'MacNativeGamesWeb/shader-inbox')


@unittest.skipUnless(shutil.which('xcrun') and shutil.which('node') and (INBOX / 'node_modules/@electric-sql/pglite').is_dir(),
                     'needs the Xcode command line tools, node and the shader inbox (SHADER_INBOX_DIR) with npm install')
class ShaderInboxUploadTests(unittest.TestCase):
    """The app's upload (totk_contrib_upload.h) against the inbox's own handlers on 127.0.0.1 (test/local-server.js)."""

    def build(self, tmp, url, headers=TOTK / 'third_party/d2r_gfx/gfx/nvn', defines=()):
        probe = tmp / f'probe-{len(list(tmp.iterdir()))}'
        build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', f'-DTOTK_CONTRIB_INBOX="{url}"',
                                *defines, f'-I{headers}', str(TOTK / 'tests/shader_contrib/inbox_probe.m'),
                                '-framework', 'Foundation', '-o', str(probe)], capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, build.stderr[-600:])
        return probe

    def test_every_copy_sends_rows_the_inbox_takes(self):
        # 2026-12-09: the copies games/odyssey's was made from (aocx, mk8dx, odyssey, p5r, w3) read the file's rows without
        # their kind ("V\t" cut off) and sent them so: the inbox refused every one ("unknown row kind", the answer still
        # 200) and none left the file, so the same rows went again every hour and none ever reached a list. Each copy's
        # upload, built as its game builds it, against the inbox's own handlers: a shader row and two pipeline rows taken.
        server = subprocess.Popen(['node', str(INBOX / 'test/local-server.js')], cwd=INBOX, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True)
        try:
            port = int(server.stdout.readline().split()[1])
            copies = upload_copies()
            self.assertGreaterEqual(len(copies), 7)
            for copy in copies:
                game = copy.relative_to(TOTK.parent).parts[0]
                with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                    tmp = Path(tmp)
                    probe = self.build(tmp, f'http://127.0.0.1:{port}/v1/contrib', copy.parent,
                                       ContributionOwnerTests.GAME_DEFINES.get(game, game_define(game)))
                    run = subprocess.run([str(probe), str(tmp / 'shader-list-contribution.txt'), 'up'], capture_output=True,
                                         text=True, timeout=120)
                    self.assertEqual(run.returncode, 0, run.stderr)
                    with urllib.request.urlopen(f'http://127.0.0.1:{port}/admin/rows?game={game}', timeout=30) as reply:
                        rows = json.loads(reply.read())['data']['rows']
                    self.assertEqual(sorted(r['kind'] for r in rows), ['B', 'R', 'V'], run.stderr[-600:])
        finally:
            server.stdin.close(); server.wait(timeout=30); server.stdout.close()

    def test_rows_go_to_the_inbox_once_and_leave_the_file(self):
        server = subprocess.Popen(['node', str(INBOX / 'test/local-server.js')], cwd=INBOX, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True)
        try:
            port = int(server.stdout.readline().split()[1])
            with tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                probe = self.build(tmp, f'http://127.0.0.1:{port}/v1/contrib')
                run = subprocess.run([str(probe), str(tmp / 'shader-list-contribution.txt'), 'up'], capture_output=True, text=True, timeout=120)
                self.assertEqual(run.returncode, 0, run.stderr)
                result = json.loads(run.stdout)
                self.assertEqual(result['status'], 'pass')
                with urllib.request.urlopen(f'http://127.0.0.1:{port}/admin/rows?game=totk', timeout=30) as reply:
                    rows = json.loads(reply.read())['data']['rows']
                self.assertEqual(sorted(r['kind'] for r in rows), ['B', 'R', 'V'])
                self.assertTrue(all(r['players'] == 1 and r['versions'] == ['1.4.3'] and r['platforms'] == ['mac'] for r in rows))
                with urllib.request.urlopen(f'http://127.0.0.1:{port}/admin/uploads?game=totk', timeout=30) as reply:
                    uploads = json.loads(reply.read())['data']
                model = subprocess.run(['sysctl', '-n', 'hw.model'], capture_output=True, text=True).stdout.strip()
                self.assertEqual([(u['install'], u['platform'], u['device'], u['game_version'], u['shaders_sent'], u['pipelines_sent'])
                                  for u in uploads], [(result['install'], 'mac', model, '1.4.3', 1, 2)],
                                 'one upload: this Mac\'s model, the rows by kind')
                self.assertRegex(uploads[0]['os'], r'^macOS \d+\.\d+\.\d+$')
        finally:
            server.stdin.close(); server.wait(timeout=30); server.stdout.close()

    def test_the_upload_names_the_key_rule_the_file_was_written_with(self):
        # 2026-11-25: the inbox had only the app's build to tell a Switch 2 row's key rule by, and 1,812 Bananza rows waited
        # there because the build was no commit. The file names the rule its rows were written with, the upload sends it,
        # and the inbox's export pairs it with the build (what the merge reads: collect_shaders.sent_under).
        with self.bananza() as (run, path, exported):
            self.assertEqual(run('claim-write').returncode, 0)
            self.assertIn(f'# Shader key rule: {collect_shaders.KEY_RULE}', game_text(path).splitlines(),
                          'the rule Bananza and Pokopia name their shaders by is the one the lists and seeds use')
            self.assertEqual(run('claim-send').stdout.strip(), '1')
            rows = exported()
            self.assertEqual([r['sources'] for r in rows], [[['dev', collect_shaders.KEY_RULE]]])
            self.assertEqual(collect_shaders.sent_under(rows[0], None), {'yes'}, 'placed without asking git about "dev"')

    def test_a_file_from_before_the_rule_line_names_its_rule_once_the_upload_has_emptied_it(self):
        # Every install had such a file when the line came. Its rows go without a rule (any app may have written them);
        # once the upload has taken them all, the rows this app writes from then on are of its rule, and say so.
        old, row = f'V\t{"a" * 64}\t{{}}', ContributionOwnerTests.ROW
        with self.bananza() as (run, path, exported):
            path.write_text(f'# header\n# Inbox game: dkb\n{old}\n')
            self.assertEqual(run('claim-send').stdout.strip(), '1')
            lines = game_text(path).splitlines()
            self.assertEqual(lines, ['# header', '# Inbox game: dkb', f'# Shader key rule: {collect_shaders.KEY_RULE}'])
            self.assertEqual(run('claim-write').returncode, 0)
            self.assertEqual(run('claim-send').stdout.strip(), '1')
            self.assertEqual(game_text(path).splitlines(), lines, 'named once, whatever is retired later')
            self.assertEqual({r['body']: r['sources'] for r in exported()},
                             {old: [['dev', None]], row: [['dev', collect_shaders.KEY_RULE]]})

    @contextlib.contextmanager
    def bananza(self):
        """The inbox on 127.0.0.1 and the upload built as Bananza's (a Switch 2 game: GAME_NS2, id dkb):
        (run(mode) of owner_probe on the file, the file, exported() = the rows the inbox would export)."""
        server = subprocess.Popen(['node', str(INBOX / 'test/local-server.js')], cwd=INBOX, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True)
        try:
            port = int(server.stdout.readline().split()[1])
            with tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                probe = tmp / 'owner-probe'
                build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-DGAME_NS2=1',
                                        '-DGAME_INBOX_ID="dkb"', '-DTOTK_GAME_VERSION="v458752"',
                                        f'-DTOTK_CONTRIB_INBOX="http://127.0.0.1:{port}/v1/contrib"',
                                        f'-I{TOTK}/third_party/d2r_gfx/gfx/nvn', str(TOTK / 'tests/shader_contrib/owner_probe.m'),
                                        '-framework', 'Foundation', '-o', str(probe)], capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stderr[-600:])
                path = tmp / 'shader-list-contribution.txt'
                env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}

                def exported():
                    with urllib.request.urlopen(f'http://127.0.0.1:{port}/admin/rows?game=dkb', timeout=30) as reply:
                        return json.loads(reply.read())['data']['rows']
                yield (lambda mode: subprocess.run([str(probe), mode, str(path)], capture_output=True, text=True, env=env,
                                                   timeout=120), path, exported)
        finally:
            server.stdin.close(); server.wait(timeout=30); server.stdout.close()

    def test_without_an_answer_the_rows_stay(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            probe = self.build(tmp, 'http://127.0.0.1:9/v1/contrib')   # the discard port: nothing listens
            run = subprocess.run([str(probe), str(tmp / 'shader-list-contribution.txt'), 'down'], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(json.loads(run.stdout)['status'], 'pass')


class OneContributionFilePerGameTests(unittest.TestCase):
    """Each game writes its own contribution file: an app sends its file naming its own game, so a file two games share
    sends one game's rows as the other's (2026-11-12: games/totk's launcher gave Breath of the Wild, Bananza and Pokopia one
    file; the inbox had 464 Pokopia rows sent as Breath of the Wild 1.6.0's)."""

    def test_the_totk_launcher_names_each_games_file(self):
        text = game_text((TOTK / 'app/launcher.m'))
        body = text[text.index('static NSString *contrib_file'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('!strcmp(GAME_FOLDER, "TOTK") ? @"shader-list-contribution.txt"', body)
        self.assertIn('!strcmp(GAME_FOLDER, "BotW") ? @"shader-list-contribution-botw.txt"', body)
        self.assertIn('@"shader-list-contribution-%s.txt", TOTK_GAME_DIR', body)

    def test_every_place_that_starts_the_upload_claims_the_file_first(self):
        # the game gets its id from the claim and writes only to a file of it (ContributionOwnerTests); a launcher or app that
        # set the file without claiming it would leave the game writing without the check
        starts = [p for p in sorted(TOTK.parent.glob('*/**/*.[mhc]'))
                  if 'third_party' not in p.parts and 'tests' not in p.parts and 'setenv("TOTK_SHADER_CONTRIB"' in game_text(p)
                  and 'totk_inbox_start' in game_text(p)]
        self.assertGreaterEqual(len(starts), 8)
        for path in starts:
            self.assertIn('totk_inbox_claim(', game_text(path), f'{path}: sets the contribution file without claiming it')
        odyssey = game_text((TOTK.parent / 'odyssey/runtime/settings_game.h'))   # its launcher is C: the panel's restore claims it
        self.assertIn('totk_inbox_start(totk_inbox_claim(totk_contrib_path())', odyssey)

    def test_no_launcher_gives_every_other_game_one_file(self):
        shared = re.compile(r'strcmp\(GAME_FOLDER, "\w+"\) \? @"shader-list-contribution[^"]*"\s*: @"shader-list-contribution')
        for launcher in sorted(TOTK.parent.glob('*/app/launcher.m')):
            self.assertIsNone(shared.search(game_text(launcher)), f'{launcher}: one contribution file for several games')


@unittest.skipUnless((INBOX / 'lib/validate.js').is_file(), 'needs the shader inbox checkout (SHADER_INBOX_DIR)')
class InboxKnowsEveryGameTests(unittest.TestCase):
    """The inbox takes a game's rows only under an id in its lib/validate.js GAMES ("unknown game", HTTP 400 otherwise), and
    the board and the screenshot wall check the same list. 2026-11-22: Mario Kart 8 Deluxe (games/mk8dx) and Red Dead
    Redemption (games/rdr) report as "mk8dx" / "rdr", which the inbox did not list, so every upload of theirs was refused;
    Shredder's Revenge ("tmnt") the same, so its export failed in each merge."""

    @staticmethod
    def inbox_games():
        text = game_text((INBOX / 'lib/validate.js'))
        body = re.search(r'export const GAMES = Object\.freeze\(new Set\(\[(.*?)\]\)\)', text, re.S)
        return set(re.findall(r"'(\w+)'", body.group(1)))

    def test_every_id_a_game_reports_is_one_the_inbox_takes(self):
        reported = {}
        for path in sorted(TOTK.parent.glob('*/runtime/game_version.h')) + upload_copies():
            for game in re.findall(r'#define GAME_INBOX_ID "(\w+)"', game_text(path)):
                reported.setdefault(game, path)
        self.assertGreaterEqual(len(reported), 8)
        known = self.inbox_games()
        for game, path in sorted(reported.items()):
            with self.subTest(game=game):
                self.assertIn(game, known, f'{path} reports as "{game}": add it to {INBOX}/lib/validate.js GAMES and deploy')

    def test_every_game_the_merge_reads_is_one_the_inbox_takes(self):
        sys.path.insert(0, str(TOTK / 'scripts'))
        import collect_shaders
        self.assertLessEqual(set(collect_shaders.TITLES), self.inbox_games())


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class ContributionOwnerTests(unittest.TestCase):
    """Every game writes and sends only a contribution file of its own (user 2026-11-12: "每个游戏的着色器都独立 … 上传独立"):
    the launcher claims the file (totk_inbox_claim), the game writes only to a file of its id, the upload sends only such a
    file. Each copy of the upload is built and run (games/<game>/tests/... has none of its own: one probe, every copy)."""
    PROBE = TOTK / 'tests/shader_contrib/owner_probe.m'
    ROW = f'V\t{7:064x}\t{{}}'

    # Each copy compiles with its game's own macros, as its Makefile does (图形层统一; tests/game_build.py game_define):
    # files several games share keep each game's lines behind #if defined(GAME_<X>).
    GAME_DEFINES = {'oot': ['-DGAME_OOT=1', '-DGAME_NS2=1'], 'cp77': ['-DGAME_CP77=1', '-DGAME_NS2=1']}

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.probes = {}
        for copy in upload_copies():
            game = copy.relative_to(TOTK.parent).parts[0]
            out = Path(cls.tmp.name) / f'probe-{game}'
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                    '-DTOTK_CONTRIB_INBOX="http://127.0.0.1:9/v1/contrib"', '-DTOTK_GAME_VERSION="1.0.0"',
                                    *cls.GAME_DEFINES.get(game, game_define(game)), f'-I{copy.parent}', str(cls.PROBE),
                                    '-framework', 'Foundation', '-o', str(out)], capture_output=True, text=True)
            cls.probes[game] = out if build.returncode == 0 else build.stderr[-800:]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_probe(self, game, *args, env=None):
        probe = self.probes[game]
        self.assertIsInstance(probe, Path, f'{game}: the probe did not build:\n{probe}')
        return subprocess.run([str(probe), *args], capture_output=True, text=True, timeout=120,
                              env={**{k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}, **(env or {})})

    def test_every_copy_with_an_upload_is_checked(self):
        self.assertGreaterEqual(len(self.probes), 7)
        for game in self.probes:
            with self.subTest(game=game):
                self.assertEqual(self.run_probe(game, 'id').stdout.strip(), game)   # each copy's GAME_INBOX_ID is its folder's

    def test_a_new_file_names_its_game(self):
        for game in self.probes:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'shader-list-contribution.txt'
                run = self.run_probe(game, 'claim-write', str(path))
                self.assertEqual(run.returncode, 0, run.stderr)
                lines = game_text(path).splitlines()
                self.assertIn(f'# Inbox game: {self.run_probe(game, "id").stdout.strip()}', lines)
                self.assertIn(self.ROW, lines)

    def test_another_games_file_and_an_unnamed_one_move_aside_unsent(self):
        for game in self.probes:
            for owner in ('someothergame', None):
                with self.subTest(game=game, owner=owner), tempfile.TemporaryDirectory() as tmp:
                    path = Path(tmp) / 'shader-list-contribution.txt'
                    path.write_text('# header\n' + (f'# Inbox game: {owner}\n' if owner else '') + f'V\t{"a" * 64}\t{{}}\n')
                    done = Path(tmp) / '.shader-list-contribution.txt.done'; done.write_text(f'V\t{"b" * 64}\t{{}}\n')
                    run = self.run_probe(game, 'claim-write', str(path))
                    self.assertEqual(run.returncode, 0, run.stderr)
                    aside = [p for p in Path(tmp).iterdir() if p.name.startswith('shader-list-contribution.txt.')]
                    self.assertEqual(len(aside), 1, sorted(p.name for p in Path(tmp).iterdir()))
                    self.assertIn(f'of-{owner}-' if owner else 'unclaimed-', aside[0].name)
                    self.assertIn('a' * 64, game_text(aside[0]))
                    self.assertTrue((Path(tmp) / f'.{aside[0].name}.done').is_file(), 'its done file goes with it')
                    self.assertNotIn('a' * 64, game_text(path), 'the new file holds only this game\'s rows')
                    self.assertFalse(done.exists())

    def test_the_game_writes_nothing_to_another_games_file(self):
        for game in self.probes:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'shader-list-contribution.txt'
                text = '# Inbox game: someothergame\n'
                path.write_text(text)
                own = self.run_probe(game, 'id').stdout.strip()
                run = self.run_probe(game, 'write', str(path), env={'TOTK_CONTRIB_GAME_ID': own})
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertEqual(game_text(path), text)
                self.assertIn('nothing is written', run.stderr)

    # The copies built as a Switch 2 game (GAME_NS2 in GAME_DEFINES): its shader keys follow a named rule (nvn_ctl.h
    # NVN2_KEY_RULE), and its file says which (user 2026-11-25: "123 做"). A row is written under the app's rule and may be
    # sent by a later app of another: only the file knows the rule of its rows.
    RULES = {'oot': 'nvn2-ctl48-zero-30', 'cp77': 'nvn2-ctl48-zero-08-20-30'}
    RULE_LINE = '# Shader key rule: '

    def test_a_new_file_names_the_rule_of_its_keys_when_the_rule_has_a_name(self):
        self.assertTrue(set(self.RULES) <= set(self.probes))
        for game in self.probes:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'shader-list-contribution.txt'
                self.assertEqual(self.run_probe(game, 'claim-write', str(path)).returncode, 0)
                named = [line for line in game_text(path).splitlines() if line.startswith(self.RULE_LINE)]
                self.assertEqual(named, [self.RULE_LINE + self.RULES[game]] if game in self.RULES else [])
            if game not in self.RULES:   # nor from the environment it was started in (a Switch 2 game's launcher before it)
                with self.subTest(game=game, inherited=True), tempfile.TemporaryDirectory() as tmp:
                    path = Path(tmp) / 'shader-list-contribution.txt'
                    run = self.run_probe(game, 'claim-write', str(path), env={'TOTK_CONTRIB_KEY_RULE': 'nvn2-of-another-game'})
                    self.assertEqual(run.returncode, 0, run.stderr)
                    self.assertNotIn(self.RULE_LINE, game_text(path))

    def test_a_file_of_another_key_rule_moves_aside_unsent(self):
        for game in self.RULES:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'shader-list-contribution.txt'
                path.write_text(f'# header\n# Inbox game: {game}\n{self.RULE_LINE}nvn2-an-older-rule\nV\t{"a" * 64}\t{{}}\n')
                done = Path(tmp) / '.shader-list-contribution.txt.done'; done.write_text(f'V\t{"b" * 64}\t{{}}\n')
                run = self.run_probe(game, 'claim-write', str(path))
                self.assertEqual(run.returncode, 0, run.stderr)
                aside = [p for p in Path(tmp).iterdir() if p.name.startswith('shader-list-contribution.txt.')]
                self.assertEqual([p.name.rsplit('-', 2)[0] for p in aside], ['shader-list-contribution.txt.rule-nvn2-an-older-rule'])
                self.assertIn('a' * 64, game_text(aside[0]))
                self.assertTrue((Path(tmp) / f'.{aside[0].name}.done').is_file(), 'its done file names the old rule\'s keys too')
                lines = game_text(path).splitlines()
                self.assertIn(self.RULE_LINE + self.RULES[game], lines)
                self.assertEqual([line for line in lines if not line.startswith('#')], [self.ROW])

    def test_a_file_from_before_the_rule_line_keeps_its_rows_and_takes_the_line_once_it_holds_none(self):
        for game in self.RULES:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'shader-list-contribution.txt'
                old = f'V\t{"a" * 64}\t{{}}'
                path.write_text(f'# header\n# Inbox game: {game}\n{old}\n')   # rows of a rule nothing names: they go without one
                self.assertEqual(self.run_probe(game, 'claim-write', str(path)).returncode, 0)
                lines = game_text(path).splitlines()
                self.assertEqual([line for line in lines if not line.startswith('#')], [old, self.ROW])
                self.assertFalse(any(line.startswith(self.RULE_LINE) for line in lines), 'not every row is of this rule')
                self.assertEqual([p.name for p in Path(tmp).iterdir()], [path.name], 'nothing moved aside')
                path.write_text(f'# header\n# Inbox game: {game}\n')   # every row sent since: the file is this rule's from now on
                self.assertEqual(self.run_probe(game, 'claim-write', str(path)).returncode, 0)
                lines = game_text(path).splitlines()
                self.assertEqual(lines.count(self.RULE_LINE + self.RULES[game]), 1)
                self.assertEqual([line for line in lines if not line.startswith('#')], [self.ROW])
                self.assertEqual(self.run_probe(game, 'claim', str(path)).returncode, 0)
                self.assertEqual(game_text(path).splitlines().count(self.RULE_LINE + self.RULES[game]), 1, 'named once')

    def test_the_game_writes_nothing_to_a_file_of_another_key_rule(self):
        for game in self.RULES:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'shader-list-contribution.txt'
                text = f'# Inbox game: {game}\n{self.RULE_LINE}nvn2-an-older-rule\n'
                path.write_text(text)
                run = self.run_probe(game, 'write', str(path), env={'TOTK_CONTRIB_GAME_ID': game,
                                                                    'TOTK_CONTRIB_KEY_RULE': self.RULES[game]})
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertEqual(game_text(path), text)
                self.assertIn('nothing is written', run.stderr)

    def test_the_upload_sends_no_other_games_file(self):
        for game in self.probes:
            for owner in ('someothergame', None):
                with self.subTest(game=game, owner=owner), tempfile.TemporaryDirectory() as tmp:
                    path = Path(tmp) / 'shader-list-contribution.txt'
                    text = (f'# Inbox game: {owner}\n' if owner else '') + f'V\t{"a" * 64}\t{{}}\n'
                    path.write_text(text)
                    run = self.run_probe(game, 'send', str(path))
                    self.assertEqual(run.returncode, 0, run.stderr)
                    self.assertEqual(run.stdout.strip(), '0')
                    self.assertIn('not sent', run.stderr)
                    self.assertEqual(game_text(path), text)


class CiHistoryTests(unittest.TestCase):
    """2026-12-01: two ShaderInboxTests read older commits (collect_shaders.older_rule_keys, the senders' builds) and failed on
    every CI run from 5a0c896f on, because actions/checkout takes one commit unless told otherwise. 2026-12-23: the Launcher's
    tests number the code by its commits (tools/game_code.py) and had one. Every job that runs Python tests takes the whole
    history."""

    def test_every_job_that_runs_python_tests_checks_out_the_whole_history(self):
        workflow = game_text((TOTK.parents[1] / '.github/workflows/tests.yml'))
        jobs = dict(re.findall(r'(?m)^  ([\w-]+):\n((?: {4,}[^\n]*\n|[ \t]*\n)+)', workflow.split('\njobs:\n', 1)[1]))
        running = {name: text for name, text in jobs.items() if 'run_source_tests.py' in text or '-m unittest' in text}
        self.assertLessEqual({'source', 'launcher-distribution'}, set(running))
        for name, text in running.items():
            checkouts = re.findall(r'- uses: actions/checkout@[^\n]*\n((?: {8,}[^\n]*\n)*)', text)
            self.assertTrue(checkouts, f'the {name} job checks the repository out')
            for step in checkouts:
                self.assertRegex(step, r'\n\s+fetch-depth: 0\n', f'the tests of the {name} job need older commits: fetch-depth: 0')
