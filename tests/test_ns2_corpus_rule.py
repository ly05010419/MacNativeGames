"""A Switch 2 app's startup seed made before ns2_shader_corpus.py read all the game's shader files is made again by an
express update (#2570): the nine shaders of the movie upscaler in Tears of the Kingdom NS2 were in no seed, and the first
movie after every update stood still while they were compiled (27.3 s on an M6, 44.7 s on an M4 Max)."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'games/totk/scripts')]
import build_app   # noqa: E402
import ns2_shader_corpus as corpus   # noqa: E402
import update_runtime   # noqa: E402


class CorpusRule(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.app = Path(tmp.name) / 'Game.app'
        self.tree = Path(tmp.name) / 'work/totk'
        self.res = self.app / 'Contents/Resources/totk'
        (self.res / 'build/shader-seed').mkdir(parents=True)

    def seed(self, inputs):
        (self.res / 'build/shader-seed/seed-manifest.json').write_text(json.dumps({'inputs': inputs}))

    def test_a_seed_made_with_fewer_files_is_behind(self):
        self.assertEqual(corpus.corpus_rule('tk2'), 2)
        self.seed({})
        self.assertTrue(update_runtime.seed_corpus_behind(self.res, 'tk2'))
        self.seed({'corpus_rule': 1})
        self.assertTrue(update_runtime.seed_corpus_behind(self.res, 'tk2'))
        self.seed({'corpus_rule': corpus.corpus_rule('tk2')})
        self.assertFalse(update_runtime.seed_corpus_behind(self.res, 'tk2'), 'made once, not at every update')

    def test_other_games_seeds_stay(self):
        self.seed({})
        for version in ('v143', 'botw190', 'dkb', 'pkp', 'bw2'):
            self.assertFalse(update_runtime.seed_corpus_behind(self.res, version), version)

    def test_every_numbered_game_is_one_of_this_repository(self):
        for version in corpus.CORPUS_RULES:
            self.assertIsNotNone(build_app.ns2_game(version), version)

    def test_the_seed_records_the_rule_where_an_unchanged_seed_is_compared(self):
        """In inputs, which seed_unchanged compares: a manifest without it is never kept as it is, and the next update
        finds the number."""
        text = (ROOT / 'games/totk/scripts/prepare_ns2_seed.py').read_text()
        at = text.index("inputs['corpus_rule'] = corpus_rule(v)")
        self.assertLess(text.index('    inputs = dict(chain=CHAIN, shader_key_rule=KEY_RULE'), at)
        self.assertLess(at, text.index('if not indexes and seed_unchanged(out, files, inputs)'))
        self.assertIn('inputs=inputs', text)

    def adds(self, *, work_files=None, elf=True):
        if elf:
            (self.tree / 'extracted/tk2/elf').mkdir(parents=True, exist_ok=True)
            (self.tree / 'extracted/tk2/elf/main.elf').write_bytes(b'x')
        said = []
        with mock.patch.object(update_runtime, 'work_files_from_app') as taken, \
                mock.patch.object(update_runtime, 'check_work_files', side_effect=work_files), \
                mock.patch.object(update_runtime, 'say', said.append):
            return update_runtime.corpus_adds_shaders(self.app, 'tk2', self.tree, self.tree.parent / 'logs'), taken, ' '.join(said)

    def test_an_express_update_makes_it_again_when_the_work_folder_can(self):
        self.seed({})
        made, taken, _ = self.adds()
        self.assertTrue(made)
        taken.assert_called_once()

    def test_without_the_game_files_the_update_goes_on_with_the_seed_it_has(self):
        self.seed({})
        made, _, said = self.adds(work_files=build_app.BuildError('not the RomFS of the app'))
        self.assertFalse(made)
        self.assertIn('not the RomFS of the app', said)

    def test_without_the_games_modules_too(self):
        self.seed({})
        self.assertFalse(self.adds(elf=False)[0], 'their shaders would be missing from the new seed')

    def test_a_current_seed_costs_nothing(self):
        self.seed({'corpus_rule': corpus.corpus_rule('tk2')})
        made, taken, _ = self.adds()
        self.assertFalse(made)
        taken.assert_not_called()

    def test_the_update_asks(self):
        text = (ROOT / 'update_runtime.py').read_text()
        asks = text.index('translate = translate or corpus_adds_shaders(app, version, tree, logs)')
        self.assertLess(text.index('translate = args.seed or args.shader_libs or bool('), asks)
        self.assertLess(asks, text.index('make_seed(tree, work, game, version, logs, env, shader_list=listfile, app=app)\n    say('))


if __name__ == '__main__':
    unittest.main()
