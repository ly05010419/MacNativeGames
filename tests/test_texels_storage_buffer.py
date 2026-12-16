"""ReadTexels / WriteTexels convert a region on the GPU through a buffer over the texture's own storage, never through
its pool's buffer, in every copy of nvn_mtl.m that has the conversion (games/*/third_party/d2r_gfx/gfx/nvn and
shared/third_party/d2r_gfx/gfx/nvn; Ocarina of Time and Breath of the Wild build from Zelda's copy; a file shared by
several games has one conversion per GAME_ section, and every one is checked).

2026-12-11, Tears of the Kingdom NS2 Edition: looking the pool up for that conversion (mtl_addr -> pool_lookup ->
pool_res) put the whole 4,512 MB texture pool into the queues' residency set for good at the first ReadTexels of a load,
and the GPU driver wires each allocation of that set whole at every submission. In the shrine the driver then let go of
some 5 GB and wired it again every 5-10 s with 0.1 GB free, the GPU idle meanwhile. A buffer bound to one command buffer
is resident for that one alone. Made over read-only pages (the write tracking's) a buffer takes none of the GPU's writes
without an error, so for a write it is made with the tracked pages writable.

The behaviour is checked by each game's GPU probe (make probe-gpu-texels-region, nvn_texels_region_probe.h: the pool
stays out of the residency set; a write over protected pages arrives; a span the tracking does not hold is written by
the CPU), which needs a game's code and data; this test keeps every copy on that path where CI can run it.
"""
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]
SOURCES = ('games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', 'shared/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')
ZELDA = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'
CLOSING = re.compile(r'^\}', re.M)


def functions(source, head):
    """Every function of source that starts with head, each to its closing brace at the start of a line."""
    found, start = [], source.find(head)
    while start >= 0:
        end = CLOSING.search(source, start)
        found.append(source[start:end.end()] if end else source[start:])
        start = source.find(head, start + len(head))
    return found


def copies():
    """(path, text) of each distinct file (links followed once) that has the conversion."""
    seen, found = set(), []
    for pattern in SOURCES:
        for mtl in sorted(ROOT.glob(pattern)):
            real = mtl.resolve()
            if real in seen:
                continue
            seen.add(real)
            text = mtl.read_text(encoding='utf-8')
            if 'static int texels_gpu_region(' in text:
                found.append((mtl.relative_to(ROOT), text))
    return found


class TexelsStorageBuffer(unittest.TestCase):
    def test_zeldas_copy_is_checked(self):
        self.assertIn(ZELDA.resolve(), {(ROOT / path).resolve() for path, _ in copies()})

    def test_the_conversion_binds_the_storage_not_the_pool(self):
        for path, text in copies():
            for n, body in enumerate(functions(text, 'static int texels_gpu_region(')):
                with self.subTest(path=str(path), definition=n):
                    # the pool's buffer only under TOTK_TEXELS_POOL_BUFFER=1, for a comparison
                    self.assertEqual(len(re.findall(r'mtl_addr\(\(uint64_t\)t->mem,t->L\.size,', body)), 1,
                                     'one lookup of the pool, the comparison one')
                    self.assertIn('if(texels_pool_buffer()){if(!mtl_addr((uint64_t)t->mem,t->L.size,&mb,&mo))return 0;', body)
                    self.assertIn('if(!mtl_addr_known((uint64_t)t->mem,t->L.size)||!(storage=texels_storage_buffer(t,!to_linear,&mo,&failed))){', body)
                    self.assertIn('ok=nvn_texels_gpu_encode(ce,storage,mo,', body)
                    self.assertNotIn('(__bridge id<MTLBuffer>)mb,mo', body)

    def test_finding_the_pool_does_not_make_it_resident(self):
        for path, text in copies():
            found = functions(text, 'static int mtl_addr_known(uint64_t addr,uint64_t len) {')
            with self.subTest(path=str(path)):
                self.assertTrue(found)
            for n, known in enumerate(found):
                with self.subTest(path=str(path), definition=n):
                    self.assertNotIn('pool_res', known)
                    self.assertNotIn('res_add', known)

    def test_a_write_is_made_over_writable_pages_or_left_to_the_cpu(self):
        for path, text in copies():
            found = functions(text, 'static id<MTLBuffer> texels_storage_buffer(const tex_t *t, int gpu_writes, uint64_t *off, int *failed) {')
            with self.subTest(path=str(path)):
                self.assertTrue(found)
            for n, make in enumerate(found):
                with self.subTest(path=str(path), definition=n):
                    self.assertIn('if (gpu_writes && (!nvn_dirty_tracked((void *)a, b - a) || !(tok = nvn_dirty_gpu_write_begin((void *)a, b - a)))) {', make)
                    self.assertIn('atomic_fetch_add(&g_texels_gpu_cpu_writes, 1);', make)
                    made = make.index('newBufferWithBytesNoCopy:(void *)a length:b - a')
                    self.assertLess(make.index('nvn_dirty_gpu_write_begin'), made)
                    self.assertGreater(make.index('nvn_dirty_gpu_write_end(tok);'), made, 'the pages go back after the buffer is made')

    def test_each_probe_checks_the_residency_and_the_protected_write(self):
        for path, text in copies():
            if '#include "nvn_texels_region_probe.h"' not in text:
                continue
            probe = (ROOT / path).resolve().parent / 'nvn_texels_region_probe.h'
            with self.subTest(probe=str(probe)):
                self.assertTrue(probe.is_file())
                checks = probe.read_text(encoding='utf-8')
                self.assertIn('mtl_pool_res_stats(res0);', checks)
                self.assertIn('put the pool into the residency set', checks)
                self.assertIn('a GPU write over read-only tracked pages did not arrive', checks)
                self.assertIn('the GPU wrote a span the write tracking does not hold', checks)


if __name__ == '__main__':
    unittest.main()
