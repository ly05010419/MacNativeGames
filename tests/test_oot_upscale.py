"""Ocarina of Time's Resolution and "Upscale to" rows (games/oot/runtime/oot_upscale.h): what each render size offers, the
canvas of a pick (the window's own pixels, so nothing is stretched after MetalFX), and the saved files, those of an older
version included. The header is compiled as it is."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OOT = ROOT / 'games/oot/runtime'

PROBE = r'''
#include "oot_upscale.h"
#define P(w, h) mfx_target_pack(w, h)
#define CHECK(c) do { if (!(c)) { printf("fail: line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static int canvas(int r, uint32_t t, double dw, double dh, double a, unsigned ew, unsigned eh) {
    unsigned w, h; oot_up_canvas(r, t, dw, dh, a, &w, &h);
    if (w != ew || h != eh) printf("canvas %ux%u, not %ux%u\n", w, h, ew, eh);
    return w == ew && h == eh && !((w | h) & 1) && w <= 3840 && h <= 2160;
}
int main(void) {
    uint32_t s[OOT_UP_STOPS];
    CHECK(oot_up_stops(0, s) == 5 && s[0] == OOT_UP_WINDOW && s[1] == P(1280, 720) && s[4] == P(3840, 2160));   /* 480p: never off */
    CHECK(oot_up_stops(2, s) == 4 && s[0] == OOT_UP_OFF && s[1] == OOT_UP_WINDOW && s[2] == P(2560, 1440) && s[3] == P(3840, 2160));
    CHECK(oot_up_stops(4, s) == 1 && s[0] == OOT_UP_OFF);
    CHECK(oot_up_valid(3, P(1920, 1080)) == OOT_UP_WINDOW);      /* the render size raised past its target */
    CHECK(oot_up_valid(4, OOT_UP_WINDOW) == OOT_UP_OFF && oot_up_valid(0, OOT_UP_OFF) == OOT_UP_WINDOW);
    CHECK(oot_up_valid(2, P(3840, 2160)) == P(3840, 2160));

    const double a = 16.0 / 9;
    CHECK(canvas(2, OOT_UP_WINDOW, 3024, 1964, a, 3024, 1700));  /* a 14-inch MacBook Pro in full screen */
    CHECK(canvas(2, OOT_UP_WINDOW, 3456, 2234, a, 3456, 1944));  /* a 16-inch one */
    CHECK(canvas(1, OOT_UP_WINDOW, 1920, 1080, a, 1920, 1080));
    CHECK(canvas(2, OOT_UP_WINDOW, 5120, 2880, a, 3840, 2160));  /* the window textures' limit */
    CHECK(canvas(2, OOT_UP_WINDOW, 3440, 1440, 21.0 / 9, 3360, 1890));   /* 21:9 squeezed into 16:9: both ways covered */
    CHECK(canvas(2, OOT_UP_WINDOW, 1280, 720, a, 1920, 1080));   /* a window under the render size: no upscale */
    CHECK(canvas(2, OOT_UP_WINDOW, 0, 0, 0, 1920, 1080));        /* no window yet */
    CHECK(canvas(0, OOT_UP_WINDOW, 0, 0, 0, 1280, 720));
    CHECK(canvas(2, OOT_UP_OFF, 3024, 1964, a, 1920, 1080));
    CHECK(canvas(2, P(2560, 1440), 3024, 1964, a, 2560, 1440));

    /* the numbers of the old list: the same render size and canvas as before, and back to the same number */
    static const unsigned old[8][2] = {{480,720},{720,720},{720,1080},{1080,1080},{1080,1440},{1440,1440},{1440,2160},{2160,2160}};
    for (int i = 0; i < 8; i++) { int r; uint32_t t; unsigned w, h; oot_up_from_number(i, &r, &t); oot_up_canvas(r, t, 3024, 1964, a, &w, &h);
        CHECK(oot_up_renders[r].h == old[i][0] && h == old[i][1] && oot_up_valid(r, t) == t && oot_up_number(r, t) == i); }
    { int r; uint32_t t; oot_up_from_number(8, &r, &t); CHECK(r == 0); oot_up_from_number(9, &r, &t); CHECK(r == 1 && t == OOT_UP_OFF); oot_up_from_number(-1, &r, &t); CHECK(r == 1); }
    CHECK(oot_up_number(2, OOT_UP_WINDOW) == 3);                 /* an older version shows 1080p native */

    /* every pick is read back as it was saved */
    for (int r = 0; r < OOT_UP_RENDERS; r++) { unsigned n = oot_up_stops(r, s);
        for (unsigned i = 0; i < n; i++) { char word[32]; uint32_t t = 99; oot_up_word(s[i], word, sizeof word); CHECK(oot_up_read(word, &t) && t == s[i]); } }
    uint32_t t; CHECK(!oot_up_read("5120x2880", &t) && !oot_up_read("1920x1080x", &t) && !oot_up_read("", &t));
    puts("pass");
    return 0;
}
'''


class OotUpscale(unittest.TestCase):
    def test_sizes_canvas_and_saved_picks(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'probe.c', Path(folder) / 'probe'
            source.write_text(PROBE, encoding='utf-8')
            done = subprocess.run([compiler, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I' + str(OOT), str(source), '-lm', '-o', str(program)],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)
            done = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout), (0, 'pass\n'))

    def test_the_canvas_follows_the_window_only_when_asked(self):
        panel = (OOT / 'settings_game.h').read_text(encoding='utf-8')
        view = panel[panel.index('static void settings_window_res_view(void){'):]
        view = view[:view.index('\n}\n')]
        self.assertIn('if(!settingsWindowRes&&settingsOotTarget!=OOT_UP_WINDOW)return;', view)
        self.assertIn('else if(settingsOotTarget==OOT_UP_WINDOW)settings_oot_apply(1);', view)

    def test_a_pick_leaves_vr_and_the_second_upscale_alone(self):
        patches = (OOT / 'game_patches_ns2.c').read_text(encoding='utf-8')
        body = patches[patches.index('int runtime_oot_upscale_set('):]
        body = body[:body.index('\n}\n')]
        self.assertIn('if (atomic_load(&oot_vr_canvas))', body)
        self.assertIn('dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);', body)
        self.assertIn('!= size && live) oot_canvas_relayout();', body)      # a new scale alone needs no new layout


if __name__ == '__main__':
    unittest.main()
