"""The ERROR line of a failed step says why it failed (tools/failure_reason.py; the site's reports 1745, 1760, 1772)."""
import contextlib
import importlib.util
import io
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
import build_app  # noqa: E402
from tools.builder_jobs.build_job import _FULL_OUTPUT  # noqa: E402
from tools.failure_reason import LONGEST, failure_reason, last_lines, macos_refused  # noqa: E402
from tools.port_app import adapter  # noqa: E402

STOPS = 'raise ValueError("not enough disk space: need 24.4 GiB plus reserve")'
# Scripts that run in a copy in the work folder, without tools/ beside them, and tools that are not Python
WITHOUT = {'games/ori/scripts/build_ori.py', 'games/tmnt/scripts/tmnt_pipelines.py'}


class Reason(unittest.TestCase):
    def test_the_last_error(self):
        self.assertEqual(failure_reason(['Traceback (most recent call last):', '  File "x.py", line 3', 'ValueError: corrupt ExeFS: exefs/main']),
                         ': corrupt ExeFS: exefs/main')
        self.assertEqual(failure_reason(["PermissionError: [Errno 1] Operation not permitted: 'a'"]),
                         ": PermissionError: [Errno 1] Operation not permitted: 'a'")
        self.assertEqual(failure_reason(['ValueError: the cause', "subprocess.CalledProcessError: Command '['x']' returned non-zero exit status 1."]),
                         ': the cause')

    def test_nothing_to_say(self):
        self.assertEqual(failure_reason([]), '')
        self.assertEqual(failure_reason(['make: *** [all] Error 1', 'KeyboardInterrupt']), '')
        self.assertEqual(failure_reason(['ValueError: x failed (full output: /w/a.log)']), '')   # the outer log stays the one sent

    def test_a_long_one_is_cut(self):
        self.assertEqual(len(failure_reason(['ValueError: ' + 'x' * 5000])), LONGEST + 2)


class Refused(unittest.TestCase):
    """Reports 1775, 1785, 1786, 1789: a folder macOS keeps from the app that runs the build."""

    def test_the_words(self):
        self.assertIn('/v/x.app.partial', macos_refused(PermissionError(1, 'Operation not permitted', '/v/x.app.partial')))
        self.assertEqual(macos_refused(PermissionError(13, 'Permission denied', '/v')), '')

    def test_both_scripts_end_with_them(self):
        for script in ('build_app.py', 'update_runtime.py'):
            text = (REPO / script).read_text()
            end = text[text.rindex("if __name__ == '__main__':"):]
            code = ('import sys; sys.path.insert(0, sys.argv[1]); sys.argv[1:] = []\n'
                    f'import {script[:-3]} as script\n'
                    'def main(argv): raise PermissionError(1, "Operation not permitted", "/v/x.app.partial")\n'
                    'space = dict(vars(script), main=main, __name__="__main__")\n'
                    f'exec({end!r}, space)')
            run = subprocess.run([sys.executable, '-B', '-c', code, str(REPO)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 1, run.stderr)
            self.assertIn('Traceback', run.stderr)
            self.assertRegex(run.stderr.splitlines()[-1], r'^ERROR: macOS did not let this build use /v/x\.app\.partial')


class Steps(unittest.TestCase):
    def first_line(self, start):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / 'logs/step.log'
            with self.assertRaises((ValueError, build_app.BuildError)) as stopped:
                start([sys.executable, '-c', STOPS], log)
            line = str(stopped.exception).splitlines()[0]
            self.assertEqual(_FULL_OUTPUT.search(line)[1], str(log))   # MNG Launcher still finds the log
            return line

    def test_a_firmware_the_keys_do_not_fit_is_said(self):
        """Reports 2346 to 2348: "extracting the Mii parts failed (exit 1; its output is above)", three times over."""
        text = (REPO / 'games/mk8dx/scripts/extract_mii_model.py').read_text()
        said = re.search(r"raise SystemExit\(f'(ERROR: the console\\'s Mii parts cannot be read[^']*)'", text)
        self.assertIsNotNone(said)
        self.assertIn('Mii parts cannot be read', failure_reason([said[1].replace("\\'", "'")]))

    def test_a_damaged_game_file_is_said(self):
        """Reports 2060 and 2061: "merging the RomFS failed (its output is above)", and above only a block number."""
        said = failure_reason(['ValueError: IVFC level 5 block 37673 failed'])
        for words in ('block 37673', 'damaged', 'dump both again', '重新导出'):
            self.assertIn(words, said)
        self.assertNotIn('damaged', failure_reason(['ValueError: corrupt ExeFS']))

    def test_a_log_that_is_gone_does_not_hide_the_failure(self):   # report 2050, a Kirby update on an external disk
        self.assertIn('disk', failure_reason(last_lines(Path('/nowhere/step.log'), 12)))
        spec = importlib.util.spec_from_file_location('build_kirby_reason', REPO / 'games/kirby/scripts/build_kirby.py')
        kirby = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(kirby)
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / 'logs/step.log'
            with self.assertRaisesRegex(kirby.BuildError, r'failed \(exit 3\).*disk'):
                kirby.run(['/bin/sh', '-c', f'rm -r "{log.parent}"; exit 3'], log)

    def test_a_step_shown_as_it_runs_says_why_too(self):
        with contextlib.redirect_stdout(io.StringIO()) as shown, self.assertRaisesRegex(ValueError, 'need 24.4 GiB'):
            adapter.run_shown([sys.executable, '-c', STOPS], 'step')
        self.assertIn('24.4', shown.getvalue())
        for name in ('mk8dx', 'p5r'):
            self.assertIn('adapter.run_shown(', (REPO / f'games/{name}/scripts/build_{name}.py').read_text())

    def test_build_app(self):
        self.assertIn('need 24.4 GiB', self.first_line(build_app.run))

    def test_a_work_folder_deleted_during_the_build(self):
        """The site's report 1926: the ERROR was the traceback of a log file that was gone with its folder."""
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / 'logs/step.log'
            with self.assertRaisesRegex(build_app.BuildError, 'work folder was moved or deleted'):
                build_app.run(['/bin/sh', '-c', f'rm -r "{log.parent}"; exit 1'], log)

    def test_every_ports_steps(self):
        self.assertIn('need 24.4 GiB', self.first_line(lambda cmd, log: adapter.run_to_log(cmd, log, 'step')))

    def test_no_build_script_leaves_it_out(self):
        for path in [REPO / 'build_app.py', *REPO.glob('tools/**/*.py'), *REPO.glob('games/*/build.py'), *REPO.glob('games/*/scripts/*.py')]:
            name = str(path.relative_to(REPO))
            for line in path.read_text(errors='replace').splitlines():
                if name not in WITHOUT and re.search(r"full output: \{log\}", line):
                    self.assertIn('failure_reason(', line, name)


if __name__ == '__main__':
    unittest.main()
