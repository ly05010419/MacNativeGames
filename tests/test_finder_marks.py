"""An app in a folder iCloud Drive syncs (the Desktop) is marked by Finder, and codesign refuses a marked app: the builds
take the mark off before signing and installing, and sign again when it came back (a player's update, 2026-12-15)."""
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
import build_app  # noqa: E402
from tools import finder_marks  # noqa: E402
from tools.port_app import bundle as port_bundle  # noqa: E402

MARK = '00' * 8 + '20' + '00' * 23


def mark(folder):
    subprocess.run(['/usr/bin/xattr', '-wx', 'com.apple.FinderInfo', MARK, folder], check=True)


class FinderMarks(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.app = self.root / 'Game.app.partial'
        helper = self.app / 'Contents/Helpers/GameData-v0.bundle'
        (helper / 'Contents/Resources').mkdir(parents=True)
        (helper / 'Contents/Resources/romfs.bin').write_bytes(b'x' * 1000)
        (helper / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(CFBundleIdentifier='org.test.data', CFBundlePackageType='BNDL')))
        subprocess.run(['codesign', '--force', '--sign', '-', helper], check=True, capture_output=True)   # nested: not the app
        (self.app / 'Contents/MacOS').mkdir(parents=True)
        shutil.copy('/usr/bin/true', self.app / 'Contents/MacOS/Game')
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(CFBundleExecutable='Game', CFBundleIdentifier='org.test.game',
                                                                          CFBundlePackageType='APPL')))
        self.helper = helper

    def test_codesign_refuses_a_marked_app(self):
        mark(self.app)
        said = subprocess.run(['codesign', '--force', '--sign', '-', self.app], capture_output=True, text=True).stderr   # nested: not the app
        self.assertTrue(finder_marks.refused(said), said)

    def test_the_builds_sign_and_install_it(self):
        for name, sign, install in (
                ('build_app', lambda app: build_app.sign_app(app, self.root), build_app.install_app),
                ('port_app', lambda app: port_bundle.sign(app, 'org.test.game', deep=False),
                 lambda new, out: port_bundle.install_app(new, out, check=True))):
            with self.subTest(packager=name):
                new, out = self.root / f'{name}.app.partial', self.root / f'{name}.app'
                shutil.copytree(self.app, new)
                mark(new); mark(new / 'Contents/Helpers/GameData-v0.bundle')
                sign(new)
                mark(new); mark(new / 'Contents/Helpers/GameData-v0.bundle')   # again before it is installed
                install(new, out)
                self.assertIsNone(build_app.seal_problem(out))

    def test_a_bundle_kept_from_a_marked_app_does_not_stop_the_update(self):
        """The installed app's signed data moves into the new app, and Finder had marked it too: 17 updates of apps in
        Documents or on the Desktop ended with "the new app's seal did not verify with it" (the site, 2026-12-20 to 25)."""
        for name, sign, install in (
                ('build_app', lambda app: build_app.sign_app(app, self.root), build_app.install_app),
                ('port_app', lambda app: port_bundle.sign(app, 'org.test.game', deep=False),
                 lambda new, out: port_bundle.install_app(new, out, check=True))):
            with self.subTest(packager=name):
                new, out = self.root / f'{name}2.app.partial', self.root / f'{name}2.app'
                shutil.copytree(self.app, new)
                sign(new)
                shutil.copytree(new, out)
                kept = (out / 'Contents/Helpers/GameData-v0.bundle/Contents/Resources/romfs.bin').stat().st_ino
                mark(out); mark(out / 'Contents/Helpers/GameData-v0.bundle')
                install(new, out)
                self.assertIsNone(build_app.seal_problem(out))
                self.assertEqual((out / 'Contents/Helpers/GameData-v0.bundle/Contents/Resources/romfs.bin').stat().st_ino, kept)

    def test_a_mark_that_came_back_is_taken_off_again(self):
        said = iter([('first', 'x: resource fork, Finder information, or similar detritus not allowed'), ('second', '')])
        with mock.patch.object(finder_marks, 'clear') as clear:
            self.assertEqual(finder_marks.without(self.app, lambda: next(said)), 'second')
        self.assertEqual(clear.call_count, 2)

    def test_marks_that_keep_coming_back(self):
        """Report 2387 (2027-01-01, an app on the Desktop): three tries at once were all refused. The later ones wait, and
        when none helps the error says where to put the app."""
        said = 'x: resource fork, Finder information, or similar detritus not allowed'
        waits = []
        with mock.patch.object(finder_marks.time, 'sleep', waits.append):
            self.assertEqual(finder_marks.without(self.app, lambda: ('failed', said)), 'failed')
        self.assertEqual(waits[:2], [0, 0])
        self.assertGreater(sum(waits), 5)
        for problem, name in ((build_app, 'build_app'), (port_bundle, 'port_app')):
            with self.subTest(packager=name), mock.patch.object(problem, 'seal_problem', return_value=said):
                new = self.root / f'{name}3.app.partial'
                shutil.copytree(self.app, new)
                install = (lambda out: build_app.install_app(new, out, verify=lambda app: False)) if name == 'build_app' else (
                    lambda out: port_bundle.install_app(new, out, check=True, verify=lambda app: False))
                with self.assertRaisesRegex((build_app.BuildError, ValueError), 'outside iCloud Drive'):
                    install(self.root / f'{name}3.app')
        self.assertEqual(finder_marks.advice('a sealed resource is missing or invalid'), '')

    def test_another_failure_is_not_tried_again(self):
        attempt = mock.Mock(return_value=('failed', 'no identity found'))
        self.assertEqual(finder_marks.without(self.app, attempt), 'failed')
        attempt.assert_called_once()


if __name__ == '__main__':
    unittest.main()
