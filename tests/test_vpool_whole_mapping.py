"""A virtual pool mapped whole onto one physical pool takes that pool's storage (2026-12-05, user: "2 修 看看那nxnative").

Ocarina of Time and Tears of the Kingdom make a CPU-visible physical pool (flags 0x18c) on game storage that is only
4 KiB aligned, and map it whole into a virtual pool (0x2a1) of the same size with one request (v+0 <- p+0). Darwin
remaps only 16 KiB host pages, so the physical pool failed to initialise ("not 0x4000 aligned; cannot alias"), the
mapping was refused ("is not a physical pool") and the virtual pool kept storage of its own: the GPU read memory the
CPU never wrote (oot-route/user-base4, dead-check/totk). With the community mod OoT Character Select the storage
happened to be aligned and the remap worked (user-cs4).

As nxnative does (5180ebe0 dm/gfx/nvn/hle_nvn.c MapVirtual, MIT), the first mapping of a virtual pool decides: whole,
from one physical pool at one base, and no address of the pool's own storage given out yet -> the virtual pool's
storage becomes the physical pool's (no remap, one set of pages, nothing for write tracking to miss). The probe
(`<binary> <modules> probe-vpool`, runtime/vpool_probe.m whole_mapping_checks) checks the behaviour on CPU and GPU.
"""
from pathlib import Path
import unittest
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]
VPOOL = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/totk_vpool.c'
HLE = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c'


class WholeMapping(unittest.TestCase):
    def setUp(self):
        self.src = game_text(VPOOL)
        self.hle = game_text(HLE)

    def test_misaligned_cpu_visible_physical_pools_initialise(self):
        init = self.src[self.src.index('int totk_vpool_init(pool_t *o) {'):self.src.index('int totk_vpool_fini(pool_t *o) {')]
        self.assertNotIn('cannot alias', init, 'a 4 KiB aligned CPU-visible physical pool must initialise (the game gets it on the device)')

    def test_the_first_whole_mapping_points_the_storage(self):
        point = self.src[self.src.index('static int point_at(pool_t *v, int count, const totk_mapping_request *r) {'):]
        self.assertIn("r[0].virtual_offset == 0 && r[0].size == v->size", point)
        self.assertIn('if (same && !t->taken) {', point)
        self.assertIn('v->mem = base;', point)
        mp = self.src[self.src.index('int totk_vpool_map('):]
        # decided before any remap, and a shared pool never marks aliases (write tracking stays exact)
        self.assertLess(mp.index('point_at(v, count, r)'), mp.index('__atomic_store_n(&g_aliases_used, 1'))
        self.assertLess(mp.index('check_remap('), mp.index('apply_request('))

    def test_remap_needs_host_pages_and_fails_softly(self):
        remap = self.src[self.src.index('static int check_remap('):][:700]
        self.assertIn('(src | dst) % host_page()', remap)
        self.assertIn('return 0;', remap)

    def test_every_given_out_address_is_noted(self):
        for entry in ('NVN(nvnBufferInitialize', 'NVN(nvnBufferGetAddress', 'NVN(nvnMemoryPoolGetBufferAddress',
                      'NVN(nvnTexturePoolInitialize', 'NVN(nvnSamplerPoolInitialize', 'NVN(nvnTextureInitialize',
                      'NVN(nvnEventInitialize', 'NVN(nvnCommandBufferAddCommandMemory'):
            body = self.hle[self.hle.index(entry):][:1400]
            self.assertIn('totk_vpool_note_taken(', body, entry)
        self.assertIn('totk_vpool_track(o);', self.hle[self.hle.index('NVN(nvnMemoryPoolInitialize'):][:800])

    def test_only_tracked_pools_change(self):
        # the other games compile this file with their own NVN layer, which never calls totk_vpool_track
        point = self.src[self.src.index('static int point_at('):][:300]
        self.assertIn('if (!t) return -1;', point)

    def test_the_probe_covers_it(self):
        for game in ('totk', 'oot'):
            probe = game_text((ROOT / f'games/{game}/runtime/vpool_probe.m'))
            self.assertIn('whole_mapping_checks(size);', probe)
            self.assertIn('"the virtual pool\'s storage is the physical pool\'s"', probe)


if __name__ == '__main__':
    unittest.main()
