"""A release runs on macOS 26 whatever Mac makes it (user 2026-11-26: "用测试保证 以后不准错 哪怕我用这个新机器打包 26依然支持";
"除了 代码 一切不能和 1.1.4 保持不变").

Launcher 1.1.5 was made on a macOS 27 Mac: its game runtimes (.prebuilt), the offline store's libraries, zstd and
spirv-cross said minos 27.2, and macOS 26 refused the games (#2395). make_app.py now builds the store first and passes
it and the recorded spirv-cross to the porting code's tools/prebuilt.py, checks the folder (reused ones too), and
refuses an app in which anything needs a macOS newer than its LSMinimumSystemVersion (the porting code's
tools/macho_minos.py; its tests/test_macos_minimum.py covers the compiles)."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest import mock

from _repos import MAC, LREPO, PORTING

sys.path.insert(0, str(MAC))
import make_app  # noqa: E402

HAS_CLANG = shutil.which('xcrun') is not None and subprocess.run(['xcrun', '--find', 'clang'],
                                                                 capture_output=True).returncode == 0


def tiny(out, minimum):
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    src = out.with_name(out.name + '.c')
    src.write_text('int main(void){return 0;}\n')
    subprocess.run(['xcrun', 'clang', f'-mmacosx-version-min={minimum}', str(src), '-o', str(out)], check=True)
    src.unlink()
    return out


@unittest.skipUnless(HAS_CLANG, 'needs Xcode command line tools')
class WholeApp(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.app = self.tmp / 'MNG Launcher.app'
        tiny(self.app / 'Contents/MacOS/MNGLauncher', '15.0')
        tiny(self.app / 'Contents/Resources/python/bin/python3.14', '11.0')

    def carry(self, name, minimum):
        program = tiny(self.tmp / 'parts' / name, minimum)
        resources = self.app / 'Contents/Resources'
        with tarfile.open(resources / 'offline.tar', 'w') as t:
            t.add(program, arcname=f'offline/built/zstd-1.5.7/bin/{name}')
        with tarfile.open(resources / 'source.tar.gz', 'w:gz') as t:
            t.add(program, arcname=f'.prebuilt/{name}')

    def test_an_app_for_macos_26_passes(self):
        self.carry('zstd', '26.0')
        make_app.check_macos_min(PORTING, self.app, '26.0')

    def test_a_program_for_a_newer_macos_in_a_carried_archive_stops_the_release(self):
        self.carry('zstd', '27.2')
        with self.assertRaises(SystemExit) as stopped:
            make_app.check_macos_min(PORTING, self.app, '26.0')
        message = str(stopped.exception)
        self.assertIn('offline.tar!offline/built/zstd-1.5.7/bin/zstd', message)
        self.assertIn('source.tar.gz!.prebuilt/zstd', message)
        self.assertIn('27.2', message)

    def test_the_launcher_itself_is_checked(self):
        tiny(self.app / 'Contents/MacOS/MNGLauncher', '27.0')
        with self.assertRaisesRegex(SystemExit, 'MNGLauncher'):
            make_app.check_macos_min(PORTING, self.app, '26.0')


class ReleaseSteps(unittest.TestCase):
    def test_a_release_checks_the_app_against_its_minimum(self):
        source = (MAC / 'make_app.py').read_text()
        self.assertIn("check_macos_min(REPO, stage, plist['LSMinimumSystemVersion'])", source)

    def test_a_portable_build_needs_the_recorded_spirv_cross(self):
        with self.assertRaisesRegex(SystemExit, '--prebuilt-reference'):
            make_app.main(['--portable', '--version', '9.9.9', '--porting-repo', str(PORTING),
                           '-o', str(Path(tempfile.gettempdir()) / 'never' / 'MNG Launcher.app')])

    def test_the_store_comes_first_and_both_reach_prebuilt(self):
        """The runtimes link the store's libraries (Launcher 1.1.4's), so the store is made before them."""
        source = (MAC / 'make_app.py').read_text()
        self.assertLess(source.index("plist['MNGOfflineStoreSHA256'] = offline_store("),
                        source.index("programs = prebuilt_programs("))
        ran = []
        with tempfile.TemporaryDirectory() as t, \
                mock.patch.object(make_app, 'run', side_effect=lambda cmd, **kw: ran.append(kw.get('env') or {})), \
                mock.patch.object(make_app, 'build_python', return_value='/python'), \
                mock.patch.object(make_app, 'check_prebuilt'):
            with self.assertRaises(SystemExit):   # nothing is made by the stand-in run
                make_app.prebuilt_programs(PORTING, 'HEAD', Path(t), Path('/the/store'), Path('/the/reference'))
        self.assertEqual(ran[0].get('MNG_OFFLINE_STORE'), '/the/store')
        self.assertEqual(ran[0].get('MNG_PREBUILT_REFERENCE'), '/the/reference')

    @unittest.skipUnless(HAS_CLANG, 'needs Xcode command line tools')
    def test_a_reused_folder_made_for_a_newer_macos_is_refused(self):
        """A folder from an earlier run on the macOS 27 Mac (1.1.5's) is never carried again."""
        with tempfile.TemporaryDirectory() as t:
            folder = Path(t) / '.prebuilt'
            tiny(folder / 'totk-native', '27.2')
            with self.assertRaisesRegex(SystemExit, 'newer than 26.0'):
                make_app.check_prebuilt(PORTING, folder)


if __name__ == '__main__':
    unittest.main()
