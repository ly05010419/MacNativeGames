"""A step of a port's own build that fails names itself and its log on the ERROR line, and MNG Launcher sends that log
with the error report. Reports 32-34 of 2026-12-14 (Ocarina of Time): import_nup.py failed, the player saw a Python
traceback ("returned non-zero exit status") and the report carried no log of the step, so why it failed never reached
us. games/oot/build.py and games/fefw/build.py ran each step with subprocess.run(check=True); they now run it through
tools/port_app/adapter.py (run_logged, run_to_log), and build_app.port_errors turns what is left into the ERROR line."""
import importlib.util
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

import build_app  # noqa: E402
from tools.builder import progress  # noqa: E402
from tools.builder_jobs import build_job  # noqa: E402


def port(game):
    spec = importlib.util.spec_from_file_location(f'{game}_build_step_errors', ROOT / f'games/{game}/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


FAILING = [sys.executable, '-I', '-c', 'import sys; print("reading the nup"); print("not a nup of this game"); sys.exit(3)']


class StepRunner(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.work = Path(self.tmp.name) / 'work folder'   # the Launcher's work folders have spaces
        self.work.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def launcher_reads(self, error):
        """What MNG Launcher makes of the ERROR line build_app.py prints for this error: the failure's words and the log
        it sends with the report (tools/builder_jobs/build_job.py)."""
        line = f'ERROR: {build_app.BuildError(str(error))}'.splitlines()[0]
        event = progress.parse_line(line)
        self.assertIsInstance(event, progress.Failure, line)
        found = build_job._FULL_OUTPUT.search(line)
        return event.text, found and found.group(1)

    def test_a_failed_step_names_itself_and_its_log(self):
        for game in ('oot', 'fefw'):
            with self.subTest(game=game):
                run = port(game).step_runner(self.work, None, self.work)
                with self.assertRaises(ValueError) as caught:
                    run(FAILING, 'import-original-nup')
                log = self.work / 'logs/import-original-nup.log'
                self.assertIn('not a nup of this game', log.read_text())
                self.assertIn('not a nup of this game', str(caught.exception))   # the log's last lines on the ERROR line
                words, sent = self.launcher_reads(caught.exception)
                self.assertTrue(words.startswith('import-original-nup failed'), words)
                self.assertEqual(sent, str(log))

    def test_a_step_that_works_keeps_its_output_and_says_nothing(self):
        for game in ('oot', 'fefw'):
            with self.subTest(game=game):
                port(game).step_runner(self.work, None, self.work)([sys.executable, '-I', '-c', 'print("done")'], 'fine')
                self.assertEqual((self.work / 'logs/fine.log').read_text().strip(), 'done')

    def test_a_failed_runtime_build_names_its_log(self):
        game = Path(self.tmp.name) / 'game'
        game.mkdir()
        (game / 'Makefile').write_text('all binaries:\n\t@echo "frontend.m:1: error: broken"; exit 2\n')
        for name in ('oot', 'fefw'):
            with self.subTest(game=name):
                module = port(name)
                log = self.work / 'logs/native-runtime.log'
                with mock.patch.object(module, 'GAME', game), mock.patch.object(module, 'prebuilt_runtime', return_value=False), \
                        mock.patch('tools.prebuilt.compiler_needed'), mock.patch.object(module, 'make_path', lambda work, g: work), \
                        mock.patch.object(module, 'runtime_source_digest', return_value='digest'):
                    with self.assertRaises(ValueError) as caught:
                        module.build_runtime(self.work, log, 1, None)
                self.assertIn('frontend.m:1: error: broken', str(caught.exception))
                words, sent = self.launcher_reads(caught.exception)
                self.assertTrue(words.startswith('native-runtime failed'), words)
                self.assertEqual(sent, str(log))

    def test_no_step_runs_with_check_true_into_a_log(self):
        # the shape that lost the log: a step's output written to a file by subprocess.run(..., check=True)
        shape = re.compile(r"open\('w'\)\s*as\s+\w+:\s*\n?\s*subprocess\.run\([^\n]*check=True")
        for game in ('oot', 'fefw'):
            text = (ROOT / f'games/{game}/build.py').read_text()
            self.assertIsNone(shape.search(text), game)
            self.assertEqual(text.count('def run('), 1, f'{game}: every step runner is step_runner')


class PortErrors(unittest.TestCase):
    def test_a_ports_words_become_the_error_line(self):
        with self.assertRaises(build_app.BuildError) as caught, build_app.port_errors():
            raise ValueError('the dump is damaged: dump the game again')
        self.assertEqual(str(caught.exception), 'the dump is damaged: dump the game again')

    def test_a_failed_command_becomes_the_error_line_not_a_traceback(self):
        cmd = ['/w/venv/bin/python', 'scripts/import_nup.py', '/v/game.nup', '--output', '/w/x']
        with self.assertRaises(build_app.BuildError) as caught, build_app.port_errors():
            raise subprocess.CalledProcessError(1, cmd)
        self.assertTrue(str(caught.exception).startswith('import_nup.py failed (exit 1)'), str(caught.exception))
        with self.assertRaises(build_app.BuildError) as caught, build_app.port_errors():
            raise subprocess.CalledProcessError(2, ['codesign', '--verify', '/w/a.app'])
        self.assertTrue(str(caught.exception).startswith('codesign failed (exit 2)'), str(caught.exception))

    def test_other_errors_keep_their_traceback(self):
        with self.assertRaises(KeyError), build_app.port_errors():
            raise KeyError('a bug, not a stop')

    def test_the_build_and_both_updates_go_through_it(self):
        build = (ROOT / 'build_app.py').read_text()
        start = build.index('def _build_standalone_ns2(')
        self.assertIn('with port_errors():', build[start:build.index('\ndef ', start + 1)])
        update = (ROOT / 'update_runtime.py').read_text()
        for name in ('def _update_standalone_ns2(', 'def update_ocarina('):
            start = update.index(name)
            self.assertIn('with build_app.port_errors():', update[start:update.index('\ndef ', start + 1)], name)


if __name__ == '__main__':
    unittest.main()
