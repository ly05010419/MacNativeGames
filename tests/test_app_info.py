"""tools/app_info.py: an app's Info.plist is written whatever characters the recorded paths hold (reports 857 and 893)."""
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools import app_info  # noqa: E402


class AppInfo(unittest.TestCase):
    def test_a_plain_path_stays_xml(self):
        info = {'MNGWorkFolder': '/Volumes/游戏/build', 'LSSupportsGameMode': True}
        self.assertEqual(app_info.dumps(info), plistlib.dumps(info))

    def test_a_control_character_in_a_path(self):
        info = {'CFBundleIdentifier': 'org.example.game', 'MNGWorkFolder': '/Volumes/Games\x03/build/totk'}
        made = app_info.dumps(info)
        self.assertEqual(plistlib.loads(made), info)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'Info.plist'
            path.write_bytes(made)
            said = subprocess.run(['/usr/bin/plutil', '-extract', 'CFBundleIdentifier', 'raw', path], capture_output=True, text=True)
            self.assertEqual(said.stdout.strip(), 'org.example.game')

    def test_every_writer_of_an_app_uses_it(self):
        for name in ('build_app.py', 'update_runtime.py', 'tools/port_app/bundle.py', 'games/oot/build.py', 'games/fefw/build.py'):
            with self.subTest(name=name):
                text = (ROOT / name).read_text()
                self.assertIn('app_info.dumps(info)', text)
                self.assertIsNone(re.search(r'plistlib\.dumps\(info\)', text))


if __name__ == '__main__':
    unittest.main()
