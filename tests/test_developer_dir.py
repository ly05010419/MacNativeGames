"""The developer folder a port's build script hands make and the compilers (tools/port_app/adapter.py developer_dir).
Super Mario Odyssey's build took Xcode's path whatever was installed: six builds of 2026-12-14 (reports 68-75) on Macs
with only the command line tools stopped at "Xcode or the command line tools not found at
/Applications/Xcode.app/Contents/Developer". DEVELOPER_DIR when set, else Xcode's when it is installed, else what
xcode-select names."""
import os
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

from tools.port_app import adapter  # noqa: E402

TOOLS = '/Library/Developer/CommandLineTools'


class DeveloperDir(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.xcode = Path(self.tmp.name) / 'Xcode.app/Contents/Developer'
        environ = {k: v for k, v in os.environ.items() if k != 'DEVELOPER_DIR'}
        self.patches = [mock.patch.dict(os.environ, environ, clear=True), mock.patch.object(adapter, 'XCODE', self.xcode)]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in reversed(self.patches):
            p.stop()
        self.tmp.cleanup()

    def selected(self, stdout):
        return mock.patch.object(adapter.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0, stdout, ''))

    def test_developer_dir_given_wins(self):
        (self.xcode / 'usr/bin').mkdir(parents=True)
        with mock.patch.dict(os.environ, {'DEVELOPER_DIR': '/Somewhere/Developer'}):
            self.assertEqual(adapter.developer_dir(), '/Somewhere/Developer')

    def test_xcode_when_it_is_installed_whatever_is_selected(self):
        (self.xcode / 'usr/bin').mkdir(parents=True)
        with self.selected(TOOLS + '\n'):
            self.assertEqual(adapter.developer_dir(), str(self.xcode))

    def test_the_command_line_tools_on_a_mac_without_xcode(self):
        # reports 68-75: no /Applications/Xcode.app, the command line tools selected
        with self.selected(TOOLS + '\n'):
            self.assertEqual(adapter.developer_dir(), TOOLS)

    def test_nothing_selected_names_xcode_for_the_message(self):
        with self.selected(''):
            self.assertEqual(adapter.developer_dir(), str(self.xcode))
        with mock.patch.object(adapter.subprocess, 'run', side_effect=OSError('no xcode-select')):
            self.assertEqual(adapter.developer_dir(), str(self.xcode))


class Scripts(unittest.TestCase):
    """Every build script that has a developer folder of its own takes it from developer_dir, none from Xcode's path."""
    FILES = ('games/odyssey/scripts/build_odyssey.py', 'games/odyssey/build.py', 'games/aocx/scripts/build_aocx.py',
             'games/w3/scripts/build_w3.py')

    def test_no_build_script_defaults_to_xcodes_path(self):
        fixed = re.compile(r"""(default=|or )['"]/Applications/Xcode\.app/Contents/Developer['"]""")
        for name in self.FILES:
            text = (ROOT / name).read_text()
            self.assertIsNone(fixed.search(text), name)
            self.assertIn('developer_dir()', text, name)

    def test_odysseys_option_defaults_to_it(self):
        text = (ROOT / 'games/odyssey/scripts/build_odyssey.py').read_text()
        self.assertIn('p.add_argument("--developer-dir", default=developer_dir(),', text)
        self.assertIn('shader_seed(py, work, args.jobs, args.developer_dir, skip=args.skip_seed)', text)


if __name__ == '__main__':
    unittest.main()
