"""A new NVN texture over memory an earlier texture rendered into must see that rendering (Ocarina of Time terrain tiles, 2026-11-09)."""
import re
import unittest
from pathlib import Path

GFX = Path(__file__).resolve().parents[1] / 'games/oot/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless((GFX / 'nvn_mtl.m').is_file(), 'a branch without this game')
class StorageReuse(unittest.TestCase):
    def test_initializing_a_texture_writes_back_earlier_renderings(self):
        source = (GFX / 'hle_nvn.c').read_text(errors='replace')
        init = re.search(r'NVN\(nvnTextureInitialize,.*?\n\}', source, re.S).group(0)
        self.assertIn('mtl_wb_storage_reused(', init)

    def test_only_finished_same_sized_renderings_are_written_back(self):
        source = (GFX / 'nvn_mtl.m').read_text(errors='replace')
        body = re.search(r'void mtl_wb_storage_reused\(.*?\n\}', source, re.S).group(0)
        for needed in ('n > WB_SNAP_MAX', 'e->t.L.size != n', 'e->fence > done'):
            self.assertIn(needed, body)
        self.assertRegex(body, r'wb_(?:write_list\(list, nl, 0\)|run_list_fly\(list, nl, 0, &fly\))')
        if 'wb_run_list_fly(' in body:
            helper = re.search(r'static void wb_run_list_fly\(.*?\n\}', source, re.S).group(0)
            self.assertIn('wb_write_list(', helper)

    def test_a_finalized_texture_made_again_takes_its_pending_rendering(self):
        # 2026-12-03 (user-tile-1: ser=605922 rendered at f20253, finalized, made again at f74683 from pool bytes the render
        # never reached): a texture made for a finalized serial takes the GPU rendering still waiting for write-back over the
        # same memory and layout, not the stale pool bytes; adopted, it is marked owned so NvPkg never recycles it.
        # Fire Emblem: Fortune's Weave's own copy of the layer carries it too (after PR #2471)
        for gfx in (GFX, GFX.parents[4] / 'fefw/third_party/d2r_gfx/gfx/nvn'):
            with self.subTest(layer=str(gfx)):
                source = (gfx / 'nvn_mtl.m').read_text(errors='replace')
                body = re.search(r'static id<MTLTexture> wb_pending_render\(.*?\n\}', source, re.S).group(0)
                for needed in ('serial_is_dead(t->serial)', 'nvn_dirty_since(', 'memcmp(', 'mipmapLevelCount'):
                    self.assertIn(needed, body)
                first = source.index('TILELOG(t, "first upload from the pool bytes")')
                adopt = source.index('wb_pending_render(t, ')
                self.assertLess(adopt, first, 'the pending rendering is looked for before the upload from the pool bytes')
                self.assertIn('pk->owned = 1', source[adopt:first])

    def test_quiet_snapshotted_renderings_write_back_after_fence_completion(self):
        # Ocarina of Time terrain defragmentation moves GPU-rendered 260x260 RG8 9-level normal maps (214,528 bytes)
        # with CPU memcpy without invalidating the pool. Writing back completed targets up to WB_SNAP_MAX once they
        # stay quiet for WB_FENCE_QUIET_FRAMES populates guest memory before defragmentation without reading back
        # per-frame transient targets.
        source = (GFX / 'nvn_mtl.m').read_text(errors='replace')
        body = re.search(r'void mtl_wb_fence_done\(.*?\n\}', source, re.S).group(0)
        for needed in ('e->fence > done', 'WB_FENCE_SMALL_MAX', 'WB_SNAP_MAX', 'WB_FENCE_QUIET_FRAMES'):
            self.assertIn(needed, body)
        self.assertRegex(body, r'wb_(?:write_list\(list, nl, 0\)|run_list_fly\(list, nl, 0, &fly\))')
        if 'wb_run_list_fly(' in body:
            helper = re.search(r'static void wb_run_list_fly\(.*?\n\}', source, re.S).group(0)
            self.assertIn('wb_write_list(', helper)
        note = re.search(r'static void wb_note\(.*?\n\}', source, re.S).group(0)
        self.assertIn('e->frame = frame', note)


if __name__ == '__main__':
    unittest.main()
