"""Ocarina of Time's 自适应窗口分辨率 (user 2026-12-08: "自适应在哪？"), as Tears of the Kingdom's (tests/test_window_res.py):
the switch on the Display page, Resolution and Aspect ratio greyed while it is on, the window's pixels driving the canvas
and the aspect ratio, a start with it on taking the window instead of the saved picks, and the runtime's canvas setter."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OOT = ROOT / 'games/oot/runtime'


class OotWindowRes(unittest.TestCase):
    def setUp(self):
        self.panel = (OOT / 'settings_game.h').read_text()

    def test_rows(self):
        self.assertIn('settings_row(settings_text("自适应窗口分辨率","Resolution follows the window"),nil,nil,^int{return settingsWindowRes;}', self.panel)
        rows = self.panel[self.panel.index('static void settings_oot_picture_rows('):]
        self.assertEqual(rows[:rows.index('\n}\n')].count('.enabled=^BOOL{return !settingsWindowRes;}'), 2)   # Resolution and Upscale to
        self.assertIn('rows.lastObject.enabled=^BOOL{return !settingsWindowRes;};   /* 自适应窗口分辨率 on: the window\'s shape */', self.panel)

    def test_fit_covers_the_window(self):
        fit = self.panel[self.panel.index('static int settings_window_res_fit('):]
        fit = fit[:fit.index('\n}\n')]
        self.assertIn('fmin(fmax(ph,pw*9.0/16),fmin((double)mh,mw*9.0/16))', fit)   # 16:9, both ways covered, at most the limit
        self.assertIn('*w=u*32;*h=u*18;', fit)

    def test_window_drives_it(self):
        front = (OOT / 'frontend.m').read_text()
        sync = front[front.index('static void front_sync_drawable(void){'):]
        self.assertIn('settings_window_res_view();', sync[:sync.index('\n}\n')])
        self.assertIn('runtime_aspect_set_ratio(r)', self.panel)
        self.assertIn('float r=(float)fmin(8,fmax(0.5,px.width/px.height));', self.panel)   # "放宽": 0.5..8, as Tears of the Kingdom
        self.assertIn('r<0.5f||r>8)return 0;', (OOT / 'game_patches_ns2.c').read_text())
        self.assertIn('runtime_oot_window_canvas(w,h)', self.panel)

    def test_start_with_it_on(self):
        self.assertRegex(self.panel, r'graphics-window-res\.txt",word,sizeof word\)&&!strncmp\(word,"on",2\)\)\{settingsWindowRes=1;settingsPendingWindowRes=1;\}')
        self.assertIn('if(settingsWindowRes)settingsPendingAspect=0;', self.panel)

    def test_runtime_canvas(self):
        patches = (OOT / 'game_patches_ns2.c').read_text()
        body = patches[patches.index('int runtime_oot_window_canvas(unsigned w, unsigned h) {'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('atomic_load(&oot_vr_canvas) || w < 640 || h < 360 || w > 3840 || h > 2160', body)   # not over VR, the textures' size
        self.assertIn('runtime_oot_scale_set(1);', body)
        self.assertIn('dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);', body)
        self.assertIn('oot_canvas_relayout();', body)


if __name__ == '__main__':
    unittest.main()
