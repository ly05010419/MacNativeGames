"""Compile and exercise the runtime's path parser without game files or keys."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class RomfsPaths(unittest.TestCase):
    def test_native_path_parser(self):
        compiler = shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
        if not compiler:
            self.skipTest('A C compiler is required for the native path regression')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'test-romfs-paths'
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                 str(ROOT / 'tests/test_romfs_paths.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('27 RomFS path cases', result.stdout)

    def test_the_romfs_under_several_names(self):
        """nn::fs::MountRom under a second name mounts the same RomFS again (Tears of the Kingdom NS2's porter NRO); Unmount
        removes one name (runtime/romfs_mounts.h, used by romfs.c)."""
        compiler = shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
        if not compiler:
            self.skipTest('A C compiler is required for the native mount regression')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'test-romfs-mounts'
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                 str(ROOT / 'tests/test_romfs_mounts.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('30 RomFS mount cases', result.stdout)

    def test_romfs_c_keeps_its_names_in_the_table(self):
        source = (ROOT / 'games/totk/runtime/romfs.c').read_text()
        self.assertIn('#include "romfs_mounts.h"', source)
        self.assertNotIn('second RomFS mount not implemented', source)
        self.assertNotIn('static char mount_name[', source)
        host = (ROOT / 'games/totk/runtime/fs_host.c').read_text()
        # a name RomFS does not own either still fails (after a line naming it, 12-13)
        tail = host[host.index('if (!runtime_romfs_unmount(name)) {'):]
        self.assertIn('runtime_fail("unmount of unknown fs mount");', tail[:tail.index('\n    }\n')])


if __name__ == '__main__':
    unittest.main()
