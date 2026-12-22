"""The Python in the signed app writes nothing into it, however it is started. The environment of a work folder the
Launcher made runs that Python; the Launcher's own jobs tell it not to write bytecode, a build typed by hand does not.
On 2026-12-22 one update_runtime.py left three .pyc files in MNG Launcher.app 1.3.0 and `codesign --verify --strict`
refused the app. make_app.keep_sealed makes the Python say it itself, and stops a Launcher build whose Python writes."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from _repos import MAC

sys.path.insert(0, str(MAC))
import make_app  # noqa: E402


def dated(folder):
    return {p.relative_to(folder).as_posix(): p.stat().st_mtime_ns for p in folder.rglob('*') if p.is_file()}


class CarriedPython(unittest.TestCase):
    """With the pinned Python itself, on a Mac that has built a Launcher (make_app.build_python unpacks it once)."""
    def setUp(self):
        unpacked = make_app.CACHE / f'build-python-{make_app.PYTHON_SHA256[:16]}/python'
        if not (unpacked / 'bin/python3.14').is_file():
            self.skipTest('no Launcher was built on this Mac: its pinned Python is not in the cache')
        self.tmp = Path(tempfile.mkdtemp(prefix='launcher-python-sealed-'))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.python = self.tmp / 'python'
        subprocess.run(['/bin/cp', '-c', '-R', unpacked, self.python], check=True)
        patcher = mock.patch.object(make_app, 'say')
        patcher.start()
        self.addCleanup(patcher.stop)

    def written_by_starts(self):
        """The files that starts without -B, each importing a module no earlier one did, add to the Python or change."""
        env = {k: v for k, v in os.environ.items() if not k.startswith('PYTHON')}
        own, venv = self.python / 'bin/python3', self.tmp / 'venv'
        before = dated(self.python)
        for command in ([own, '-c', 'import tomllib'], [own, '-I', '-c', 'import imaplib'], [own, '-m', 'pip', '--version'],
                        [own, '-m', 'venv', '--clear', venv], [venv / 'bin/python', '-c', 'import multiprocessing.pool'],
                        [venv / 'bin/python', '-I', '-c', 'import ftplib'], [venv / 'bin/python', '-m', 'pip', '--version']):
            subprocess.run(command, check=True, env=env, stdout=subprocess.DEVNULL)
        return sorted(name for name, date in dated(self.python).items() if before.get(name) != date)

    def test_no_start_writes_into_it(self):
        make_app.keep_sealed(self.python)
        self.assertEqual(self.written_by_starts(), [])
        for path in self.python.rglob('*.py'):   # a copy of the app can carry other dates
            os.utime(path, (1, 1))
        self.assertEqual(self.written_by_starts(), [])

    def test_as_it_is_unpacked_it_does_write(self):
        self.assertTrue([name for name in self.written_by_starts() if name.endswith('.pyc')])

    def test_a_launcher_whose_python_writes_is_not_made(self):
        with mock.patch.object(make_app, 'NO_BYTECODE', 'import sys\n'), self.assertRaises(SystemExit) as stopped, \
             mock.patch.dict(os.environ, PYTHONDONTWRITEBYTECODE='1'):   # set by whoever builds it: the check still sees it
            make_app.keep_sealed(self.python)
        self.assertIn('.pyc', str(stopped.exception))

    def test_its_own_bytecode_is_there_before_the_app_is_signed(self):
        """Python writes a module's bytecode before it runs the module: without this the first start would add the file."""
        run = make_app.run
        with mock.patch.object(make_app, 'run', side_effect=lambda cmd, **kw: None if 'compileall' in cmd else run(cmd, **kw)), \
             self.assertRaises(SystemExit) as stopped:
            make_app.keep_sealed(self.python)
        self.assertIn('sitecustomize', str(stopped.exception))


class EveryLauncher(unittest.TestCase):
    def test_the_python_it_carries_goes_through_it(self):
        with tempfile.TemporaryDirectory() as folder:
            python = Path(folder) / 'python'
            for name in make_app.PYTHON_UNUSED:
                (python / name).mkdir(parents=True)
            with mock.patch.object(make_app, 'run'), mock.patch.object(make_app, 'keep_sealed') as sealed:
                make_app.trim_python(python)
            sealed.assert_called_once_with(python)


if __name__ == '__main__':
    unittest.main()
