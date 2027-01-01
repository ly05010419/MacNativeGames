"""#2070: a compute pipeline the Metal compiler of this Mac cannot build is named by its shader. It no longer stops the
package (2026-12-25, 13 reports: M5s with macOS 26 and single files Metal did not write), nor does it in Fire Emblem's. What
does stop one is on the "ERROR:" line build_app.py prints (the install docs send players there), not in a Python traceback."""
import hashlib
import importlib.util
from pathlib import Path
import sys
import unittest
from unittest import mock

GAME = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('oot_pipeline_gate', GAME / 'build.py')
build = importlib.util.module_from_spec(spec); spec.loader.exec_module(build)


def index_id(row):
    return 'c' + hashlib.sha256(row[2:].encode()).hexdigest()[:40]


class MissingComputeTests(unittest.TestCase):
    ROWS = ['C\t' + 'a' * 64 + '-b7530f698e76_b', 'C\t' + 'b' * 64 + '-b7530f698e76_b']

    def test_every_planned_pipeline_in_the_index_is_fine(self):
        self.assertEqual(build.missing_compute(self.ROWS, {index_id(r) for r in self.ROWS}), [])

    def test_the_missing_ones_are_named_by_their_shader(self):
        missing = build.missing_compute(self.ROWS, {index_id(self.ROWS[0])})
        self.assertEqual(missing, ['b' * 64 + '-b7530f698e76_b'])

    def test_the_message_names_the_shader_the_gpu_and_the_log(self):
        text = build.missing_compute_message(['b' * 64 + '-b7530f698e76_b'], 'applegpu_g17g', Path('/w/logs/compute-pipelines.log'))
        for part in ('1 compute pipeline', 'b' * 64 + '-b7530f698e76_b', 'applegpu_g17g', '/w/logs/compute-pipelines.log'):
            self.assertIn(part, text)


class ShortArchiveTests(unittest.TestCase):
    """compute_pipeline_archive of the three games that have it with a tool that reports what a player's Mac did."""
    ROWS = MissingComputeTests.ROWS

    def archive(self, game, report, indexed, killed=False):
        import json, tempfile
        spec = importlib.util.spec_from_file_location(f'{game}_short_archive', GAME.parent / game / 'build.py')
        port = importlib.util.module_from_spec(spec); spec.loader.exec_module(port)
        root = str(GAME.parents[1])
        for folder in (root, str(GAME.parent / game / 'scripts')):
            if folder not in sys.path: sys.path.insert(0, folder)
        import prepare_compute_pipelines
        from dev import game_slot
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp); tree = work / game
            seed, libraries, _ = port.shader_dirs(tree, 'full')
            for folder in (seed, libraries, work / 'build'): folder.mkdir(parents=True)
            (seed / 'seed-manifest.json').write_text('{"chain": "c"}')
            (work / f'build/{game}-native').write_bytes(b'tool')
            title = work / 'pso_title.tsv'; title.write_text('R\tx\n')

            def tool(command, stdout, **kwargs):
                if killed:   # the tool's log ends in the middle, without its report
                    return mock.Mock(returncode=-9)
                stdout.write(json.dumps({'render': 0, 'compute': 0, 'mesh': 0, 'kept': 0, 'failed': 0, 'write_failed': 0,
                                         'arch': 'applegpu_g17g', 'libs': str(libraries), **report}) + '\n')
                return mock.Mock(returncode=1)

            def index(source, target, arch, chain):
                target.mkdir(parents=True, exist_ok=True)
                (target / f'pipelines-{arch}.tsv').write_text(''.join(f'{i}\tf\n' for i in indexed))
                return len(indexed)
            said = []
            with mock.patch.object(prepare_compute_pipelines, 'compute_rows', return_value=self.ROWS), \
                 mock.patch.object(port, 'check_runtime_chain'), mock.patch.object(port, 'check_archive_libraries'), \
                 mock.patch.object(port, 'build_helpers', return_value=mock.Mock(mac_pipeline_files=index)), \
                 mock.patch.object(game_slot, 'GameSlot'), mock.patch.object(port.subprocess, 'run', side_effect=tool), \
                 mock.patch('builtins.print', side_effect=lambda *a, **k: said.append(' '.join(map(str, a)))):
                target = port.compute_pipeline_archive(work, tree, [title])
                return target and json.loads((target / 'compute-manifest.json').read_text()), '\n'.join(said)

    RENDER = 'd' * 40

    def test_a_compute_shader_the_compiler_dies_on_does_not_stop_the_package(self):
        for game in ('oot', 'fefw', 'cp77'):
            with self.subTest(game=game):
                made, said = self.archive(game, {'render': 1, 'compute': 1, 'failed': 1}, [self.RENDER, index_id(self.ROWS[0])])
                self.assertEqual(made['compute'], 1)
                self.assertIn('[RED] 1 compute pipeline could not be built on this Mac (applegpu_g17g): ' + self.ROWS[1][2:], said)

    def test_a_file_metal_did_not_write_does_not_stop_the_package(self):
        for game in ('oot', 'fefw', 'cp77'):
            with self.subTest(game=game):
                _, said = self.archive(game, {'render': 1, 'compute': 2, 'write_failed': 1}, [self.RENDER, *map(index_id, self.ROWS)])
                self.assertIn('[RED] 1 archive files were not written', said)

    def test_a_tool_that_was_killed_does_not_stop_the_package(self):
        """Report 2202 (SIGKILL): Tears of the Kingdom was packaged without the archive then, these three were not at all."""
        for game in ('oot', 'fefw', 'cp77'):
            with self.subTest(game=game):
                made, said = self.archive(game, {}, [], killed=True)
                self.assertIsNone(made)   # package_app: an app without an archive
                self.assertIn('ended by signal 9', said)

    def test_an_archive_with_nothing_in_it_does(self):
        for game in ('oot', 'fefw', 'cp77'):
            with self.subTest(game=game), self.assertRaisesRegex(ValueError, 'made none'):
                self.archive(game, {'failed': 3}, [])


class BuildErrorTests(unittest.TestCase):
    def test_build_app_turns_the_ports_errors_into_its_error_line(self):
        root = str(GAME.parents[1])
        if root not in sys.path:
            sys.path.insert(0, root)
        import build_app
        class Port:
            @staticmethod
            def build(args, source):
                raise ValueError('compute archive index omits planned pipelines')
        with mock.patch('importlib.util.module_from_spec', return_value=Port), \
             mock.patch('importlib.util.spec_from_file_location', return_value=mock.Mock(loader=mock.Mock())):
            with self.assertRaisesRegex(build_app.BuildError, 'compute archive index omits planned pipelines'):
                build_app.build_oot(mock.Mock(cheats=None), Path('/game.nup'))


if __name__ == '__main__':
    unittest.main()
