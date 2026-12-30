"""A command allocator that is released again has had one command buffer in flight at a time (nvn_alloc_parts.h).

Metal counts an allocator's memory and ends the process when it frees one whose count is off. The count goes wrong when a
command buffer is encoded on an allocator while the GPU finishes another one of it, as the parts of a submission did:
website crash reports 198 and 1527, Ocarina of Time after 16 and 40 minutes. The graphics layers that release idle
allocators give the first part the submission's allocator and the later parts one that is never released."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SHARED = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'
RELEASES = re.compile(r'g_alloc4\[[^\]]*\] = nil')
BEGINS = re.compile(r'beginCommandBufferWithAllocator:g_alloc4\[')


def layers():
    """Every graphics layer's source, each file once (games link to shared ones)."""
    return sorted({p.resolve() for p in [*ROOT.glob('games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'), SHARED / 'nvn_mtl.m']})


def function(text, start):
    """The text of a function from its first line to the closing brace in column 0."""
    at = text.index(start)
    return text[at:text.index('\n}', at)]


class OneCommandBufferPerReleasedAllocator(unittest.TestCase):
    def test_layers_that_release_allocators(self):
        releasing = [p for p in layers() if RELEASES.search(p.read_text())]
        self.assertGreaterEqual(len(releasing), 4, 'the layers that release allocators were not found')
        for path in releasing:
            with self.subTest(layer=str(path.relative_to(ROOT))):
                text = path.read_text()
                self.assertEqual(len(BEGINS.findall(text)), 1, "a second command buffer begins on a submission's own allocator")
                self.assertRegex(function(text, 'void mtl_sub_begin(void) {'), BEGINS)
                self.assertRegex(
                    function(text, 'static void mtl_sub_split_done('),
                    r'beginCommandBufferWithAllocator:alloc_parts_next\((?:g_done|__atomic_load_n\(&g_done, __ATOMIC_ACQUIRE\))\)\]',
                )
                self.assertRegex(text, r'g_alloc_fence\[g_alloc_cur\] = fence; alloc_parts_end\(fence\);')
                self.assertEqual((path.parent / 'nvn_alloc_parts.h').resolve(), SHARED / 'nvn_alloc_parts.h')

    @unittest.skipUnless(sys.platform == 'darwin', 'needs macOS')
    def test_which_allocator_a_part_gets(self):
        with tempfile.TemporaryDirectory() as out:
            exe = Path(out) / 'parts'
            subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-O1', '-Wall', '-Werror', '-Wno-objc-property-implicit-mismatch', f'-I{SHARED}',
                            '-framework', 'Foundation', str(ROOT / 'tests/alloc_parts.m'), '-o', str(exe)], check=True)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        self.assertEqual((ran.returncode, ran.stdout), (0, 'ok\n'))


if __name__ == '__main__':
    unittest.main()
