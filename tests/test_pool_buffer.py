"""A memory pool's zero-copy Metal buffer is made in one place, nvn_pool_buffer.inc, for every copy of nvn_mtl.m.

Metal keeps the page protection it finds when it makes such a buffer: with one read-only page in the range the GPU writes
nothing into any of it, mostly without an error. The dirty-page tracking makes pages read-only, and a new pool shares its
first and last page with its neighbours. Seven players' logs of December 2026 have the GPU errors that follow; three
copies of nvn_mtl.m had each found the cause and worked around it in their own way, the others had not.

Before that, four reports of Tears of the Kingdom NS2 on an 8 GB M1 ended at a 4.4 GiB pool after eight retries that
could not help (Metal makes no buffer longer than the device's maxBufferLength), with a message that gave only the pool's
address and size.

tests/pool_buffer.m asks for buffers with a stand-in for Metal; the rest looks at the sources: every copy uses that one
file, and nothing else makes a zero-copy buffer over the game's memory, but for the GPU only to read. That each game's
pools behave: test_writeback_pool_end.py."""
import platform
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = 'third_party/d2r_gfx/gfx/nvn'
MAKER = ROOT / 'shared' / NVN / 'nvn_pool_buffer.inc'
ZERO_COPY = '[g_dev newBufferWithBytesNoCopy:'
READ_ONLY_USES = (   # the GPU only reads these: an upload's source, and a region read back (texels_storage_buffer)
    re.compile(r'// It only reads them: [^\n]*\(nvn_pool_buffer\.inc\)\.\n +id<MTLBuffer> source=\[g_dev newBufferWithBytesNoCopy:'),
    re.compile(r'id<MTLBuffer> buf = gpu_writes \? pool_buffer_new\(a, b, why\) : \[g_dev newBufferWithBytesNoCopy:'))


def sources():
    """Every Metal source of the games and of what they share, links left out."""
    return [p for top in ('games', 'shared') for kind in ('*.m', '*.mm', '*.h', '*.inc') for p in sorted((ROOT / top).rglob(kind))
            if p.is_file() and p.resolve() == p]


def others(text):
    """Zero-copy buffers in a source that are none of the read-only uses."""
    return text.count(ZERO_COPY) - sum(len(use.findall(text)) for use in READ_ONLY_USES)


class PoolBuffer(unittest.TestCase):
    @unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS with clang')
    def test_what_it_asks_of_metal_and_what_it_says(self):
        nvn = ROOT / 'games/totk' / NVN
        with tempfile.TemporaryDirectory() as out:
            for limit in ([], ['-DLIMIT=1048576']):   # POOL_BUFFER_MAX, which some copies set
                with self.subTest(limit=limit):
                    subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-O1', *limit, f'-I{nvn}', f'-I{nvn}/include',
                                    '-framework', 'Foundation', '-framework', 'Metal', str(ROOT / 'tests/pool_buffer.m'), '-o', f'{out}/pool'], check=True)
                    ran = subprocess.run([f'{out}/pool'], capture_output=True, text=True, errors='replace', timeout=60)
                    self.assertEqual(ran.returncode, 0, ran.stdout)
                    self.assertRegex(ran.stdout, r'^ok: \d+ checks, 0 wrong$')

    def test_every_renderer_uses_it(self):
        folders = [p.parent for p in sorted(ROOT.glob(f'games/*/{NVN}/nvn_mtl.m'))]
        self.assertGreater(len(folders), 30)
        for folder in folders:
            self.assertEqual((folder / MAKER.name).resolve(), MAKER, folder)
        for path in sorted({(folder / 'nvn_mtl.m').resolve() for folder in folders}):
            text = path.read_text()
            pools = text.count('\nvoid mtl_pool_add(const void *mem, uint64_t size) {')
            self.assertGreater(pools, 0, path)
            self.assertEqual(text.count(f'\n#include "{MAKER.name}"\n'), pools, path)

    def test_nothing_else_makes_a_zero_copy_buffer(self):
        found = {}
        for path in sources():
            text = path.read_text(errors='replace')
            if ZERO_COPY in text and not path.name.endswith('_probe.h'):   # a probe's memory is its own
                found[str(path.relative_to(ROOT))] = others(text)
        self.assertEqual(found.pop(str(MAKER.relative_to(ROOT))), 1)
        self.assertGreaterEqual(len(found), 5)
        self.assertEqual({path: n for path, n in found.items() if n}, {},
                         'made over read-only pages it takes none of the GPU\'s writes: use pool_buffer_new (nvn_pool_buffer.inc)')

    def test_another_one_is_caught(self):
        self.assertEqual(others('    id<MTLBuffer> buf = [g_dev newBufferWithBytesNoCopy:(void *)a length:b - a options:0 deallocator:nil];\n'), 1)


if __name__ == '__main__':
    unittest.main()
