"""What an interrupted build leaves behind never stops the next one (2026-12-15, two reports of players).

A seed's <out>.partial: deleting it in place can leave the folder behind, and mkdir then failed ("File exists").
An app's .<app>.ready: the build refused to go on while one was there, so every later build of the app ended the same.
"""
import importlib.util
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
import build_app  # noqa: E402

SEED_SCRIPTS = [f'games/{game}/scripts/prepare_ns2_seed.py' for game in ('totk', 'oot', 'fefw')]


def load(rel):
    for name in ('prepare_shader_seed', 'ns2_shader_corpus', 'shader_list'):   # each game has its own
        sys.modules.pop(name, None)
    spec = importlib.util.spec_from_file_location('seed_of_' + rel.split('/')[1], REPO / rel)
    module = importlib.util.module_from_spec(spec)
    path = list(sys.path)
    try:
        spec.loader.exec_module(module)
    finally:
        sys.path[:] = path
        for name in ('prepare_shader_seed', 'ns2_shader_corpus', 'shader_list'):
            sys.modules.pop(name, None)
    return module


class SeedStaging(unittest.TestCase):
    def test_a_leftover_is_moved_aside_never_emptied_in_place(self):
        for rel in SEED_SCRIPTS:
            with self.subTest(script=rel), tempfile.TemporaryDirectory() as tmp:
                module = load(rel)
                out = Path(tmp) / 'shader-seed/tk2'
                left = out.with_name('tk2.partial')
                left.mkdir(parents=True)
                (left / 'old.metal').write_text('x')
                # a folder that cannot be emptied: rm does nothing here, as when Finder keeps putting .DS_Store back
                with mock.patch.object(module.subprocess, 'Popen') as removed, \
                        mock.patch.object(module.shutil, 'rmtree', side_effect=AssertionError('emptied in place')):
                    staging = module.new_staging(out)
                self.assertEqual((staging, list(staging.iterdir())), (left, []))
                aside = Path(removed.call_args[0][0][-1])
                self.assertEqual((aside.parent, (aside / 'old.metal').read_text()), (out.parent, 'x'))
                self.assertFalse(aside.name.endswith('.partial'))

    def test_the_first_run_has_nothing_to_move(self):
        for rel in SEED_SCRIPTS:
            with self.subTest(script=rel), tempfile.TemporaryDirectory() as tmp:
                module = load(rel)
                with mock.patch.object(module.subprocess, 'Popen') as removed:
                    self.assertTrue(module.new_staging(Path(tmp) / 'a/b').is_dir())
                removed.assert_not_called()


class AppStaging(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.out = Path(self.tmp.name) / 'Game.app'

    def test_a_leftover_goes_only_after_the_new_app_is_in_place(self):
        left = self.out.with_name('.Game.app.ready')
        (left / 'Contents/Helpers').mkdir(parents=True)
        (left / 'Contents/Helpers/data').write_text('the installed app\'s')
        staging = build_app.new_app_staging(self.out)
        self.assertEqual(staging, left)
        self.assertFalse(staging.exists())
        aside = next(self.out.parent.glob('Game.app.replaced-*'))
        self.assertEqual((aside / 'Contents/Helpers/data').read_text(), 'the installed app\'s')
        (staging / 'Contents').mkdir(parents=True)
        removed = []
        build_app.install_app(staging, self.out, verify=lambda app: True, remove=removed.append)
        self.assertTrue((self.out / 'Contents').is_dir())
        self.assertEqual(removed, [aside])

    def test_one_that_cannot_be_moved_is_said_in_words(self):
        self.out.with_name('.Game.app.ready').mkdir()
        with mock.patch.object(Path, 'rename', side_effect=PermissionError(1, 'Operation not permitted')), \
                self.assertRaisesRegex(build_app.BuildError, 'delete .*ready in Finder'):
            build_app.new_app_staging(self.out)

    def test_both_games_that_stage_this_way_use_it(self):
        for game in ('oot', 'fefw'):
            source = (REPO / f'games/{game}/build.py').read_text()
            self.assertIn('build_helpers().new_app_staging(out)', source)
            self.assertNotIn('left untouched: ', source)


if __name__ == '__main__':
    unittest.main()
