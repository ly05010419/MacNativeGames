"""update_runtime.py record_commit reads the staged app's Info.plist right after the installed app was cloned beside it
(<app>.partial). A player's express update of Tears of the Kingdom NS2 (2026-12-14, Launcher 1.2.5) stopped there with
FileNotFoundError: the Info.plist was gone about a second after the clone, and nothing in the log said why. The error now
says what was there instead: whether the staged app is, what its Contents holds, whether the installed app still has its
Info.plist, and the other processes that name the app."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import update_runtime  # noqa: E402
from build_app import BuildError  # noqa: E402


class MissingInfo(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root)
        self.app = self.root / 'Game.app'
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(b'')
        self.tmp = self.root / 'Game.app.partial'

    def error(self, ps=''):
        """record_commit's error, with `ps` as what ps lists."""
        listed = subprocess.CompletedProcess(['ps'], 0, stdout=ps, stderr='')
        with mock.patch.object(update_runtime.subprocess, 'run', return_value=listed):
            with self.assertRaises(BuildError) as raised:
                update_runtime.record_commit(self.tmp, self.root / 'work')
        return str(raised.exception)

    def test_a_staged_app_without_its_info_says_what_it_holds(self):
        for name in ('MacOS', 'Resources'):
            (self.tmp / 'Contents' / name).mkdir(parents=True)
        message = self.error()
        self.assertIn('Game.app.partial/Contents/Info.plist is missing', message)
        self.assertIn('Contents: MacOS, Resources', message)
        self.assertIn("the installed app's Info.plist is there", message)
        self.assertIn('other processes naming Game.app: none', message)

    def test_a_gone_staged_app_and_another_process_are_named(self):
        (self.app / 'Contents/Info.plist').unlink()
        ps = (f'  {os.getpid()} python3 update_runtime.py {self.app}\n'
              f' 4242 python3 update_runtime.py {self.app}\n'
              f' 4343 /usr/bin/true\n')
        message = self.error(ps)
        self.assertIn('Game.app.partial is gone', message)
        self.assertIn("the installed app's Info.plist is gone too", message)
        self.assertIn('4242 python3 update_runtime.py', message)
        self.assertNotIn(f'{os.getpid()} python3', message)
        self.assertNotIn('/usr/bin/true', message)


if __name__ == '__main__':
    unittest.main()
