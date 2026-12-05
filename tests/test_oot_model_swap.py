"""模型选择 without the − menu (Ocarina of Time, 2026-12-05, user: "选模型时闪地图的问题，根治").

games/oot/runtime/oot_model_swap.h runs OoT Character Select's own swap routines from a hook on the game framework's
frame step, instead of opening and closing the − menu (which showed the map page). Measured (swap-cs): Link -> Saria in
52 frames, back in 36, no menu. These checks keep its shape: the two hook sites and the words they replace, the steps
in the mod's order, the pause always released (also on a timeout or a failed step), the screen held while the residents
are paused and let go on every way out, the scene checked before use, on by default on the Mac.
"""
from pathlib import Path
import re
import unittest

RUNTIME = Path(__file__).resolve().parents[1] / 'games/oot/runtime'


class ModelSwap(unittest.TestCase):
    def setUp(self):
        self.src = (RUNTIME / 'oot_model_swap.h').read_text()

    def test_sites_are_checked_words(self):
        self.assertIn('{ 0x346c7ec, 0xf9008268u, 0,', self.src)   # the frame step: str x8, [x19, #0x100]
        self.assertIn('{ 0x945110, 0xf9400408u, 0,', self.src)    # RESIDENT_HOLDER's entry: ldr x8, [x0, #8]
        self.assertIn('if (have != h->word)', self.src)            # a different word: left alone, the menu path stays

    def test_steps_in_the_mods_order(self):
        order = [self.src.index(f'case {s}:') for s in ('MS_IDLE', 'MS_MGR', 'MS_DELETE', 'MS_CREATE', 'MS_SETTLE', 'MS_WAKE')]
        self.assertEqual(order, sorted(order))
        for routine in ('OOT_MS_RESIDENT_MGR = 0x945170', 'OOT_MS_DELETE_ADULT = 0x9454c0', 'OOT_MS_DELETE_CHILD = 0x32ab8d0',
                        'OOT_MS_CREATE = 0x945610', 'OOT_MS_WAKE = 0x943550'):
            self.assertIn(routine, self.src)

    def test_the_pause_is_always_released(self):
        abort = self.src[self.src.index('static oot_guest_call *oot_ms_abort('):][:400]
        self.assertIn('if (oot_ms_paused) { oot_ms_paused = 0; return oot_ms_pause(0); }', abort)
        self.assertIn('return oot_ms_abort("no answer within 600 frames")', self.src)
        self.assertIn('OOT_MS_TIMEOUT = 600', self.src)

    def test_the_screen_is_held_and_let_go(self):
        self.assertEqual(self.src.count('mtl_present_hold(1);'), 1)
        self.assertEqual(self.src.count('mtl_present_hold(0);'), 2)   # swapped, and every abort
        abort = self.src[self.src.index('static oot_guest_call *oot_ms_abort('):][:400]
        self.assertIn('mtl_present_hold(0);', abort)

    def test_the_picture_waits_for_calm_frames(self):
        # swap-cs2: after the wake 8 frames of 128-159 ms in the next second; the picture comes back only after
        # OOT_MS_CALM frames under OOT_MS_CALM_NS in a row, OOT_MS_SHOW_MAX at most
        show = self.src[self.src.index('    case MS_SHOW: {'):][:700]
        self.assertIn('oot_ms_calm >= OOT_MS_CALM || oot_ms_frames_in >= OOT_MS_SHOW_MAX', show)
        self.assertIn('mtl_present_hold(0);', show)
        self.assertIn('OOT_MS_CALM = 6, OOT_MS_SHOW_MAX = 60', self.src)

    def test_left_out_presents_keep_the_frame_record_aligned(self):
        # swap-cs3 / swap-cs5: after one left-out present the record had no @presented_ms for the rest of the session
        # (the n-th present was no longer the n-th ticket); now the record counts tickets as presents - skipped
        nvn = (RUNTIME.parents[1] / 'totk/third_party/d2r_gfx/gfx/nvn')
        mtl = (nvn / 'nvn_mtl.m').read_text()
        self.assertIn('if (discard) { atomic_fetch_add_explicit(&g_present_skipped, 1, memory_order_relaxed); return 0; }', mtl)
        self.assertIn('void mtl_present_hold(int on)', mtl)
        hle = (nvn / 'hle_nvn.c').read_text()
        self.assertIn('const uint64_t skipped = mtl_present_skipped(), tickets = o->presents - skipped;', hle)
        self.assertIn('if (tickets > 9 && !left_out) { uint64_t n = tickets - 8;', hle)   # a left-out present writes no row

    def test_the_scene_is_checked_before_use(self):
        self.assertIn('oot_ms_u64(scene + 0x1f0) != oot_ms_checked_holder', self.src)
        self.assertIn('the scene has no resident actor manager', self.src)

    def test_on_by_default_on_the_mac(self):
        self.assertIn("oot_ms_swap_on = !(s && *s == '0');", self.src)
        self.assertIn('oot_pad_in_text()) return;', self.src)              # not in the iOS export
        patches = (RUNTIME / 'game_patches_ns2.c').read_text()
        self.assertRegex(patches, r'oot_vr_install\(m\);\n\s+oot_model_swap_install\(m\);')

    def test_the_page_uses_it_and_never_sets_the_pending_flag_then(self):
        pick = (RUNTIME / 'oot_model_select.h').read_text()
        body = pick[pick.index('static inline int oot_model_pick(int index) {'):]
        swap = body.index('oot_model_swap_request(')
        pending = body.index('__atomic_store_n(pending, 1')
        self.assertLess(swap, pending)
        self.assertTrue(re.search(r'oot_model_swap_request\(child \? \*child : 0\) == 0\) \{[^}]*return 0;', body))


if __name__ == '__main__':
    unittest.main()
