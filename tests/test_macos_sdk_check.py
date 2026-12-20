"""The developer tools' macOS SDK must have Metal 4 (macOS 26 SDK or later): an older Xcode on macOS 26+ passed every
check, and the build stopped minutes later at "cannot find protocol declaration for 'MTL4CommandBuffer'" (#2250)."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

import build_app  # noqa: E402
from tools.builder_jobs import checks  # noqa: E402


def tools(sdk, *, macosx_sdk=None, sdk_path='', seen=None):
    """subprocess.run as the developer tools answer it, with `sdk` as xcrun --show-sdk-version."""
    def run(cmd, **kw):
        if seen is not None:
            seen.append((cmd, kw))
        rc, out = 0, ''
        if cmd[:2] == ['xcrun', '--show-sdk-version']:
            if sdk is None:
                rc = 1
            else:
                out = sdk
        elif cmd[:4] == ['xcrun', '--sdk', 'macosx', '--show-sdk-version']:
            if macosx_sdk is None:
                rc = 1
            else:
                out = macosx_sdk
        elif cmd[:4] == ['xcrun', '--sdk', 'macosx', '--show-sdk-path']:
            out = sdk_path
        return mock.Mock(returncode=rc, stdout=out if kw.get('text') else out.encode(), stderr='')
    return run


class SdkCheck(unittest.TestCase):
    def sdk_check(self, sdk):
        with mock.patch.object(checks.subprocess, 'run', side_effect=tools(sdk)):
            return next(c for c in checks.checks(tempfile.gettempdir()) if c['id'] == 'sdk')

    def test_the_window_says_an_old_sdk_before_the_build(self):
        c = self.sdk_check('15.5\n')
        self.assertFalse(c['ok'])
        self.assertIn('15.5', c['text'])
        self.assertTrue(c['fix'])

    def test_a_metal_4_sdk_passes(self):
        for sdk in ('26.0', '27.2\n'):
            self.assertTrue(self.sdk_check(sdk)['ok'], sdk)

    def test_the_build_stops_at_once_on_an_old_sdk(self):
        args = mock.Mock(platform='macos')
        with mock.patch.object(build_app.subprocess, 'run', side_effect=tools('15.5')), \
             mock.patch.object(build_app.shutil, 'which', return_value='/usr/bin/x'), \
             mock.patch.object(build_app, 'codec_libraries'):
            with self.assertRaises(build_app.BuildError) as e:
                build_app.prerequisites(args)
        self.assertIn('15.5', str(e.exception))
        self.assertIn('Metal 4', str(e.exception))

    def test_the_window_falls_back_to_macosx_sdk_when_bare_xcrun_fails(self):
        seen = []
        sdk_path = '/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX27.2.sdk'
        clean_env = {k: v for k, v in os.environ.items() if k != 'SDKROOT'}
        with mock.patch.dict(checks.os.environ, clean_env, clear=True), \
             mock.patch.object(checks, 'compile_free', return_value=False), \
             mock.patch.object(checks.subprocess, 'run', side_effect=tools(None, macosx_sdk='27.2\n', sdk_path=sdk_path + '\n', seen=seen)):
            all_checks = {c['id']: c for c in checks.checks(tempfile.gettempdir())}
        self.assertTrue(all_checks['sdk']['ok'])
        self.assertIn('27.2', all_checks['sdk']['text'])
        cxx_calls = [kw for cmd, kw in seen if cmd[:2] == ['xcrun', 'clang++']]
        self.assertEqual(cxx_calls[0]['env']['SDKROOT'], sdk_path)

    def test_the_window_still_rejects_an_old_sdk_from_macosx_fallback(self):
        with mock.patch.object(checks, 'compile_free', return_value=False), \
             mock.patch.object(checks.subprocess, 'run', side_effect=tools(None, macosx_sdk='15.5\n')):
            sdk_item = next(c for c in checks.checks(tempfile.gettempdir()) if c['id'] == 'sdk')
        self.assertFalse(sdk_item['ok'])
        self.assertIn('15.5', sdk_item['text'])

    def test_macos_build_falls_back_to_macosx_sdk_and_exports_sdkroot(self):
        args = mock.Mock(platform='macos')
        sdk_path = '/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX27.2.sdk'
        clean_env = {k: v for k, v in os.environ.items() if k != 'SDKROOT'}
        with mock.patch.dict(build_app.os.environ, clean_env, clear=True), \
             mock.patch.object(build_app, 'compile_free', return_value=False), \
             mock.patch.object(build_app.subprocess, 'run', side_effect=tools(None, macosx_sdk='27.2\n', sdk_path=sdk_path + '\n')), \
             mock.patch.object(build_app.shutil, 'which', return_value='/usr/bin/x'), \
             mock.patch.object(build_app, 'codec_libraries'):
            build_app.prerequisites(args)
            self.assertEqual(build_app.os.environ.get('SDKROOT'), sdk_path)

    def test_ios_build_falls_back_without_leaking_macos_sdkroot(self):
        args = mock.Mock(platform='ios')
        seen = []
        sdk_path = '/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX27.2.sdk'
        clean_env = {k: v for k, v in os.environ.items() if k != 'SDKROOT'}
        with mock.patch.dict(build_app.os.environ, clean_env, clear=True), \
             mock.patch.object(build_app, 'compile_free', return_value=False), \
             mock.patch.object(build_app.subprocess, 'run', side_effect=tools(None, macosx_sdk='27.2\n', sdk_path=sdk_path + '\n', seen=seen)), \
             mock.patch.object(build_app.shutil, 'which', return_value='/usr/bin/x'), \
             mock.patch.object(build_app, 'codec_libraries'):
            build_app.prerequisites(args)
            self.assertNotIn('SDKROOT', build_app.os.environ)
        cxx_calls = [kw for cmd, kw in seen if cmd[:2] == ['xcrun', 'clang++']]
        self.assertEqual(cxx_calls[0]['env']['SDKROOT'], sdk_path)

    def test_the_build_still_stops_on_an_old_sdk_from_macosx_fallback(self):
        args = mock.Mock(platform='macos')
        clean_env = {k: v for k, v in os.environ.items() if k != 'SDKROOT'}
        with mock.patch.dict(build_app.os.environ, clean_env, clear=True), \
             mock.patch.object(build_app, 'compile_free', return_value=False), \
             mock.patch.object(build_app.subprocess, 'run', side_effect=tools(None, macosx_sdk='15.5')), \
             mock.patch.object(build_app.shutil, 'which', return_value='/usr/bin/x'), \
             mock.patch.object(build_app, 'codec_libraries'):
            with self.assertRaises(build_app.BuildError) as e:
                build_app.prerequisites(args)
        self.assertIn('15.5', str(e.exception))
        self.assertIn('Metal 4', str(e.exception))


if __name__ == '__main__':
    unittest.main()
