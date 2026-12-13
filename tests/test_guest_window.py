"""The guest's stack + heap block and alias region placed apart, in either order (shared/runtime/guest_window.h), and
every runtime that places them (games/totk, games/oot, and the ports' shared/runtime/services.c) taking either order
in GetInfo and QueryMemory."""
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIMES = (ROOT / 'games/totk/runtime/services.c', ROOT / 'games/oot/runtime/services.c',
            ROOT / 'shared/runtime/services.c')
SHARED_SERVICES = ROOT / 'shared/runtime/services.c'


class GuestWindowTests(unittest.TestCase):
    def test_plans_and_live_reservations(self):
        compiler = shutil.which('cc')
        if not compiler or platform.system() != 'Darwin':
            self.skipTest('a C compiler on macOS is required')
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'test-guest-window'
            build = subprocess.run([compiler, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                    '-fsanitize=undefined', '-fno-sanitize-recover=all',
                                    str(ROOT / 'tests/test_guest_window.c'), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pass: guest_window', run.stdout)

    def test_runtimes_take_either_order(self):
        for path in RUNTIMES:
            src = path.read_text()
            blocks = src.split('static void memory_init(void) {')[1:]
            self.assertTrue(blocks, path)
            with self.subTest(runtime=str(path.relative_to(ROOT))):
                self.assertIn('#include "guest_window.h"', src)
                self.assertNotIn('separate_low', src)
                # GetInfo's ASLR region starts at the lower block; QueryMemory's host space lies between the two
                self.assertNotIn('#define ASLR_START ((uintptr_t)low_space)', src)
                self.assertEqual(src.count('#define ASLR_START guest_first(low_space,alias_space)'), len(blocks))
                self.assertNotIn('-(uintptr_t)low_space)', src)
                self.assertIn('guest_between(addr,(uintptr_t)low_space,LOW_SIZE,ALIAS_START,ALIAS_SIZE,&base,&size)', src)
                self.assertNotIn('addr>=(uintptr_t)low_space+LOW_SIZE&&addr<ALIAS_START', src)
            for k, block in enumerate(blocks):
                with self.subTest(runtime=str(path.relative_to(ROOT)), memory_init=k):
                    # below 2^39 on macOS: the last way before failing places the two apart, in either order
                    block = block[:block.index('\n}\n')]
                    self.assertIn('int order=place&&!strcmp(place,"below")?GUEST_ALIAS_BELOW:GUEST_ALIAS_EITHER;', block)
                    self.assertIn('guest_place_apart(LOW_SEARCH_FROM,GUEST_ADDRESS_LIMIT,LOW_SIZE,want,least,4ULL<<30,'
                                  'order,&low_space,&alias_space,&alias_len)', block)
                    self.assertIn('guest_window_map(LOW_SEARCH_FROM,GUEST_ADDRESS_LIMIT,"no room")', block)
                    self.assertIn('if(!alias_space)alias_space=low_space+LOW_SIZE;', block)

    def test_every_port_links_the_header(self):
        """A game whose runtime/services.c is the shared one finds guest_window.h beside it."""
        for services in sorted(ROOT.glob('games/*/runtime/services.c')):
            if not services.is_symlink() or services.resolve() != SHARED_SERVICES.resolve():
                continue
            header = services.parent / 'guest_window.h'
            with self.subTest(game=services.parent.parent.name):
                self.assertTrue(header.is_symlink(), header)
                self.assertEqual(header.resolve(), (ROOT / 'shared/runtime/guest_window.h').resolve())

if __name__ == '__main__':
    unittest.main()
