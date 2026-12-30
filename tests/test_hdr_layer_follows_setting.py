"""The HDR layer follows the HDR setting, not each frame (#2419). A frame with no HDR picture (Tears of the Kingdom paused behind
the ability wheel or a quick selector composes none) is drawn into the HDR layer as SDR; switching the CAMetalLayer to SDR and
back for those frames made macOS composite the window again each time, and the screen flashed while L or the D-pad was held.
The HDR copy (fshdr) takes linear input, so only an FP16 picture uses it; an SDR picture into an FP16 drawable goes through fs,
which decodes it."""
import re
import unittest
from pathlib import Path

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'
FRONTEND = Path(__file__).resolve().parents[1] / 'games/totk/runtime/frontend.m'


class HdrLayerFollowsSetting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = NVN.read_text(errors='replace')
        cls.frontend = FRONTEND.read_text(errors='replace')

    def test_the_layer_mode_is_the_setting(self):
        self.assertNotIn('front_hdr_present_mode(hdrFrame)', self.text)
        self.assertNotIn('want=hdrFrame?', self.text)
        self.assertIn('const BOOL hdrLayer=totk_hdr_active() && !atomic_load(&g_hdr_shader_failed);', self.text)
        self.assertIn('front_hdr_present_mode(hdrLayer)', self.text)

    def test_the_hdr_copy_only_for_an_fp16_picture(self):
        choices = re.findall(
            r'setRenderPipelineState:[^\n;]*?\(g_blit_hdr_pso && ([^?]+)\? g_blit_hdr_pso : g_blit_pso\)',
            self.text,
        )
        self.assertEqual(len(choices), 2, choices)
        for choice in choices:
            self.assertIn('pixelFormat==MTLPixelFormatRGBA16Float', choice)
            self.assertNotIn('dst.', choice, 'an SDR picture into an FP16 drawable must take fs, not fshdr (#2419)')
        # Every render-pipeline selection that can pick fshdr must be guarded by that FP16 source check.
        all_hdr_selects = re.findall(r'setRenderPipelineState:[^\n;]*g_blit_hdr_pso[^\n;]*', self.text)
        self.assertEqual(len(all_hdr_selects), 2, all_hdr_selects)

    def test_tk2_hdr_stubs_and_headroom_tracking(self):
        # Non-GAME_TOTK2 and non-macOS builds must stub all TK2 present helpers cleanly.
        else_block = re.search(
            r'#if defined\(GAME_TOTK2\) && TARGET_OS_OSX.*?#else(.*?)#endif',
            self.text,
            re.DOTALL,
        )
        self.assertIsNotNone(else_block)
        for helper in (
            'present_pq_game_white(void)',
            'present_pq_highlight_boost(void)',
            'present_vi_hdr_now(void)',
            'present_edr_now(void)',
            'present_pq_source(',
            'present_sdr8_source(',
            'present_itm_source(',
        ):
            self.assertIn(helper, else_block.group(1))
        # present_now() must drive front_hdr_present_headroom for TK2 PQ/BT.2446 HDR frames too, without touching SDR frames.
        self.assertIn(
            'tk2HdrFrame=present_pq_source(src.pixelFormat,frame_vi_hdr) || present_itm_source(src.pixelFormat,frame_edr);',
            self.text,
        )
        self.assertIn('if((hdrFrame || tk2HdrFrame) && front_hdr_present_headroom)', self.text)
        # ProMotion frame repeat must carry the frame's captured VI/EDR mode so BT.2446/PQ frames do not flash to SDR.
        self.assertIn('present_encode_m4(cb, src, dr.texture, crop, alloc_i, vi_hdr, edr)', self.text)

    def test_tk2_startup_log_does_not_claim_renodx(self):
        match = re.search(r'#ifdef GAME_TOTK2\s+fprintf\(stderr,"\[hdr\] ([^"]+)"', self.frontend)
        self.assertIsNotNone(match, 'GAME_TOTK2 startup log branch missing in frontend.m')
        self.assertIn('TOTK NS2', match.group(1))
        self.assertNotIn('TOTK 1.4.3', match.group(1))
        self.assertNotIn('RenoDX', match.group(1))


if __name__ == '__main__':
    unittest.main()
