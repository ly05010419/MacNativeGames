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
            self.assertIn('40 RomFS mount cases', result.stdout)

    def test_the_mods_own_heap_tables(self):
        """#2551: a mods folder that changes the heap table carries .heap (scripts/make_mod_manifest.py heap_tables); the
        game uses its table of the player's output size only while it was made from the app's overlay of that size."""
        compiler = shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
        if not compiler:
            self.skipTest('A C compiler is required for the native heap table regression')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'test-romfs-heap'
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                 str(ROOT / 'tests/test_romfs_heap.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            work = Path(directory) / 'work'
            work.mkdir()
            result = subprocess.run([str(executable), str(work)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('18 RomFS heap cases, 0 failed', result.stdout)

    def test_romfs_c_loads_the_mods_heap_tables_in_place_of_the_apps(self):
        source = (ROOT / 'games/totk/runtime/romfs.c').read_text()
        self.assertIn('#include "romfs_heap.h"', source)
        init = source[source.index('static void overlay_init(void) {'):]
        init = init[:init.index('\n}\n')]
        # the mods' table of this size, checked against the app's overlay it replaces, is loaded instead of it
        self.assertIn('int why=romfs_heap_mode(mine,d);', init)
        self.assertLess(init.index('int why=romfs_heap_mode(mine,d);'), init.index('overlay_load(mine,1,0);'))
        self.assertIn('else overlay_load(d,1,0);', init)
        self.assertIn('snprintf(d,sizeof d,"%s/heap-default",heap)', init)          # no output overlay: the mods' table
        self.assertIn('runtime_fail("the texture pack and the mods both change the heap table', init)
        # the mods themselves still load last
        self.assertLess(init.index('heap-default",heap)'), init.index('overlay_load(mods,0,1);'))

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
