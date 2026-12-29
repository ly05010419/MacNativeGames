"""Xcode without its Metal toolchain: `xcrun -f metal` finds metal, and that metal prints nothing on stdout and exits
non-zero. Report 737 (2026-12-18, Echoes of Wisdom, MNG Launcher 1.2.8) stopped the shader seed on an IndexError from
`metal --version`, because the check before the build (tools/port_app/adapter.py metal_env) only asked xcrun. Now the
check runs metal, and the shader-library scripts that read its version say what is missing."""
import importlib.util
import os
from pathlib import Path
import stat
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.port_app import adapter  # noqa: E402

GAMES_WITH_COMPILER = ('eow', 'xc3', 'dread')   # the copies of build_shader_libs.compiler


def script(path, text):
    path.write_text('#!/bin/sh\n' + text)
    path.chmod(path.stat().st_mode | stat.S_IEXEC)
    return path


class FakeTools:
    """A folder on PATH with xcrun answering -f metal and a metal that works or is the toolchain-less one."""

    def __init__(self, works):
        self.dir = tempfile.TemporaryDirectory()
        d = Path(self.dir.name)
        self.metal = script(d / 'metal', 'echo "Apple metal version 32023.1 (metalfe-32023.1)"\n' if works else
                            'echo "error: cannot execute tool \'metal\' due to missing Metal Toolchain; use: '
                            'xcodebuild -downloadComponent MetalToolchain" >&2\nexit 1\n')
        script(d / 'xcrun', f'[ "$1" = "-f" ] || [ "$1" = "--find" ] && echo "{self.metal}" && exit 0\nexit 1\n')
        self.env = mock.patch.dict(os.environ, {'PATH': f'{d}:/usr/bin:/bin'})

    def __enter__(self):
        self.env.start()
        return self

    def __exit__(self, *exc):
        self.env.stop()
        self.dir.cleanup()


def compiler_module(game):
    spec = importlib.util.spec_from_file_location(f'{game}_build_shader_libs',
                                                  ROOT / 'games' / game / 'scripts/build_shader_libs.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class MetalEnv(unittest.TestCase):
    def test_toolchain_missing_is_said_before_the_build(self):
        with FakeTools(works=False), mock.patch.object(adapter, 'XCODE', Path('/nonexistent/Xcode.app/Contents/Developer')):
            self.assertFalse(adapter.metal_runs())
            with self.assertRaisesRegex(ValueError, 'MetalToolchain'):
                adapter.metal_env()

    def test_working_compiler_passes(self):
        with FakeTools(works=True):
            self.assertTrue(adapter.metal_runs())
            self.assertEqual(adapter.metal_env(), {})


class ShaderLibraryCompiler(unittest.TestCase):
    def test_toolchain_missing_raises_libs_error(self):
        for game in GAMES_WITH_COMPILER:
            with self.subTest(game=game), FakeTools(works=False) as tools:
                module = compiler_module(game)
                with self.assertRaisesRegex(module.LibsError, 'missing Metal Toolchain'):
                    module.compiler(str(tools.metal))
                self.assertEqual(module.compiler(str(tools.metal), required=False), (None, None))

    def test_working_compiler_gives_its_identity(self):
        for game in GAMES_WITH_COMPILER:
            with self.subTest(game=game), FakeTools(works=True) as tools:
                metal, identity = compiler_module(game).compiler(str(tools.metal))
                self.assertEqual(metal, str(tools.metal))
                self.assertTrue(identity.startswith('Apple metal version 32023.1'))


class BeforeTheFirstStep(unittest.TestCase):
    """Report 2107: Ocarina of Time said it after 17 minutes, with everything imported and translated."""

    def build(self, version, has, mode='full', platform='macos'):
        import types
        import build_app
        steps = []
        games = dict.fromkeys(('OOT_SHADERS', 'FEFW_SHADERS'), mode)
        with mock.patch.object(build_app, 'metal_compiler', lambda: ('metal', '1', {}) if has else None), \
                mock.patch.object(build_app, 'codec_libraries', lambda *_: steps.append('codecs') or self.stop()), \
                mock.patch.dict(os.environ, games):
            try:
                build_app._build_standalone_ns2(types.SimpleNamespace(platform=platform), Path('/nowhere'), version, 'x', 'zero')
            except build_app.BuildError as error:
                return steps, str(error)
            except InterruptedError:
                return steps, ''

    @staticmethod
    def stop():
        raise InterruptedError

    def test_a_mac_without_the_compiler_is_told_before_anything_is_done(self):
        for version in ('oot', 'fefw', 'cp77'):
            with self.subTest(version=version):
                steps, said = self.build(version, has=False)
                self.assertEqual(steps, [])
                self.assertIn('Metal Toolchain', said)
                self.assertIn('请安装完整的 Xcode', said)
                self.assertEqual(self.build(version, has=True), (['codecs'], ''))

    def test_a_build_that_compiles_no_shaders_does_not_need_it(self):
        self.assertEqual(self.build('oot', has=False, mode='none'), (['codecs'], ''))


if __name__ == '__main__':
    unittest.main()
