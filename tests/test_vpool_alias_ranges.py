"""Virtual pool aliases turn optimisations off only for the buffers in an aliased range (2026-12-05).

Ocarina of Time maps its 686 MB physical pool (flags 0x18c: CPU-cached, GPU no access) whole into a virtual pool
(0x2a1: GPU, CPU no access). Write tracking is by host address, so a CPU write through the physical pool is not seen
on the virtual addresses the GPU bindings name: there, address-only tracking is not enough. Elsewhere it stays exact.
The old answer was global (totk_vpool_aliases_used): once the one mapping succeeded (with the community mod OoT
Character Select the pool's storage happened to be 16 KiB aligned, without it the mapping failed), descriptor demand
proofs (0 proved, 1,245,891 calls excluded, reason 3), mesh batches and indirect mesh conversions were off for every
buffer, and each pool validation went through all 28,000 registered texture IDs (19.2 ms a frame against 14.7 at
2560x1440). Now each source is asked about its own range (totk_vpool_range_aliased, the virtual side only).
"""
from pathlib import Path
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import without  # noqa: E402  a file as a game compiles it (unification)

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'
VPOOL = Path(__file__).resolve().parents[1] / 'shared/third_party/d2r_gfx/gfx/nvn/totk_vpool.c'


class AliasRanges(unittest.TestCase):
    def test_demand_proofs_ask_per_source(self):
        src = without(NVN / 'nvn_mtl.m', 'fefw')
        gate = src[src.index('static void pool_demand_prepare(NvShader *sh) {'):][:2600]
        self.assertNotIn('totk_vpool_aliases_used()', gate, 'a global alias answer must not exclude every proof')
        self.assertIn('totk_vpool_range_aliased(u->addr,u->size)?6:0', gate)

    def test_mesh_paths_ask_per_source(self):
        batch = without(NVN / 'nvn_mesh_batch.inc', 'fefw')
        self.assertIn('!totk_vpool_range_aliased(source,8)&&nvn_dirty_tracked', batch)
        context = batch[batch.index('static void mesh_batch_context(void) {'):][:300]
        self.assertNotIn('totk_vpool_aliases_used()', context)
        self.assertIn('!totk_vpool_range_aliased(source,8) &&', without(NVN / 'nvn_mesh_indirect.inc', 'fefw'))

    def test_only_the_virtual_side_is_noted(self):
        src = VPOOL.read_text()
        apply = src[src.index('static int apply_request('):src.index('int totk_vpool_map(')]
        self.assertEqual(apply.count('alias_note('), 1)
        self.assertIn('alias_note((uint64_t)(uintptr_t)(v->mem + r->virtual_offset), r->size);', apply)


if __name__ == '__main__':
    unittest.main()
