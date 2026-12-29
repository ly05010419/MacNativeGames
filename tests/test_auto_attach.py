"""Optional arrow repeat callbacks, tested on fake objects without game files."""
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))   # standalone tests.test_auto_attach and discovery use the same helpers


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class AutoAttachTests(unittest.TestCase):
    def compile_run(self, source, *flags):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'auto-attach'
            build = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all', *flags,
                                    str(ROOT / source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=15)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS', run.stdout)

    def test_callbacks(self):
        self.compile_run('tests/test_auto_attach.c')

    def test_installer(self):
        self.compile_run('tests/test_auto_attach_install.c')

    @unittest.skipUnless(platform.machine() == "arm64", "native ARM64 veneer probe")
    def test_native_veneer(self):
        self.compile_run('tests/test_auto_attach_veneer.c')

    def test_settings_row(self):
        from test_settings_panel import build_probe
        for version, flags, fixture_flags in (('base', (), ()),
                                               ('tk2', ('-DGAME_TOTK2=1',), ('-DTOTK_GAME_V143=1',)),
                                               ('bw2', ('-DGAME_BOTW2=1',), ())):
            with self.subTest(version=version), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / 'settings'
                build = build_probe(shutil.which('clang'), exe, extra_flags=flags, fixture_flags=fixture_flags)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                run = subprocess.run([str(exe), 'auto-attach-rows'], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn('PASS: auto-attach rows', run.stdout)
                if version == 'tk2':
                    self.assertIn('mode=0 input=16', run.stdout)
                    self.assertIn('mode=1 input=17', run.stdout)
                    self.assertIn('mode=2 input=17', run.stdout)
                elif version == 'bw2':
                    self.assertIn('mode=0 input=15', run.stdout)
                    self.assertNotIn('mode=1', run.stdout)

    def test_other_builds_are_inert(self):
        self.compile_run('tests/test_auto_attach_inert.c')


class AutoAttachStateTests(unittest.TestCase):
    def test_portable_state(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('a C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'state'
            subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                            '-fno-sanitize-recover=all', str(ROOT / 'tests/test_auto_attach_state.c'), '-o', str(exe)], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=15)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS', run.stdout)
