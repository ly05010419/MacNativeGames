"""Queue-full presents in mtl_present() delegate to mtl_present_wait() so a stalled CAMetalDisplayLink
still triggers the STALL_NS / LINK_RESCUE_NS fallback even when present_ring returned ticket 0, and
games/oot/app/launcher.m creates its data/proof directories and honours TOTK_ROMFS_PROOF_DIR."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
OOT_LAUNCHER = ROOT / 'games/oot/app/launcher.m'


class PresentQueueRescue(unittest.TestCase):
    def test_mtl_present_full_queue_uses_wait_and_rescue(self):
        mtl = (NVN / 'nvn_mtl.m').read_text()
        start = mtl.index('uint64_t mtl_present(const tex_t *t, double period, const int crop[4]) {')
        end = mtl.index('\n}\n', start)
        body = mtl[start:end]
        loop_m = re.search(r'while\s*\(g_pq_in - g_pq_done >= PQ && !atomic_load\(&g_present_discard\)\)\s*\{(.*?)\n    \}', body, re.S)
        self.assertIsNotNone(loop_m, 'mtl_present must guard g_pq_in - g_pq_done >= PQ with discard exit')
        loop = loop_m.group(1)
        self.assertNotIn('pthread_cond_wait(&g_pq_cv, &g_pq_mu)', loop,
                         'mtl_present must not block unboundedly without display-link stall rescue')
        self.assertIn('uint64_t need = g_pq_in - PQ + 1;', loop)
        self.assertIn('mtl_present_wait(need);', loop)
        self.assertIn('link_sync();', loop)
        after_loop = body[loop_m.end():body.index('pq_item *it = &g_pq[g_pq_in % PQ];')]
        self.assertIn('if (atomic_load(&g_present_discard))', after_loop)
        self.assertIn('if (ring >= 0) g_pring_tk[ring] = 0;', after_loop)
        self.assertIn('[g_native_eye_frames removeAllObjects];', after_loop)
        self.assertIn('atomic_fetch_add_explicit(&g_present_skipped, 1, memory_order_relaxed);', after_loop)

    def test_oot_launcher_creates_data_and_honours_romfs_proof_dir(self):
        src = OOT_LAUNCHER.read_text()
        self.assertIn('NSString *proof = env_or("TOTK_ROMFS_PROOF_DIR", data);', src)
        self.assertIn('if (!proof.isAbsolutePath) proof = [NSURL fileURLWithPath:proof].path;', src)
        self.assertIn('!make_dir(data)', src)
        self.assertIn('!make_dir(proof)', src)
        self.assertIn('setenv("TOTK_ROMFS_PROOF_DIR", proof.fileSystemRepresentation, 1);', src)


if __name__ == '__main__':
    unittest.main()
