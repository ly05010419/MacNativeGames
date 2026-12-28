"""Ocarina of Time's frame interpolation has a picture in every frame, with or without UI (2026-12-27: 790 of 2,400 frames
of a stand in Castle Town had none). The scene is copied at the first UI draw into the canvas; Link standing still hides the
UI, so then the canvas is the scene when it is put on the screen. The canvas is the one the upscaler network wrote in this
frame: after a frame without UI the last frame's candidate is another texture, a new one every frame."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define atomic_load(p) (*(p))
#define NB_MIX_KEY "0123456789abcdef"
#define NB_C_SLOT 0
typedef struct { const char *key; } NvShader;
typedef struct { uint64_t serial; } tex_t;
static struct { tex_t t; } g_treg[8]; static int g_ntreg = 8;
static struct { uint64_t tex[6][4]; } S;
static void registry_lock(void) {}
static void registry_unlock(void) {}
static int mfx_enabled(void) { return 1; }
static struct { struct { int n; const tex_t *color[8]; } rt; } R;
static struct { uint64_t canvas, swap[4]; int nswap, scene_done; } g_mfx;
static uint64_t g_cur_frame, c_serial, o_serial;
static int netbp_tid(int slot, int image) { (void)image; return slot + 1; }
static uint64_t netbp_serial(int tid) { return tid == 1 ? c_serial : o_serial; }
static int netbp_is_network_c(NvShader *cs, int *o_slot, uint64_t c) { *o_slot = 7; return !strcmp(cs->key, "network") && c == c_serial; }
CODE
static int whole;   /* the canvas taken as the scene, the UI layer cleared */
static void mfx_scene_without_ui(const tex_t *canvas) { assert(canvas->serial == o_serial); g_mfx.scene_done = 1; whole++; }
PRESENT
/* the condition of the scene copy, as nvn_mtl.m has it */
static int copies_scene(void) { return CONDITION; }
int main(void) {
    NvShader mix = { NB_MIX_KEY "-rest" }, network = { "network" };
    tex_t screen = { 3 };
    int with_ui = 0;
    g_mfx.nswap = 1; g_mfx.swap[0] = screen.serial;
    for (uint64_t f = 1; f <= 100; f++) {
        int ui = f % 3 == 0;   /* a speech bubble now and then */
        g_cur_frame = f; c_serial = 1000 + f; o_serial = 4297;
        tex_t canvas = { o_serial }, tonemapped = { 5000 + f };
        g_mfx.scene_done = 0;
        g_treg[5].t = canvas; g_treg[6].t = tonemapped;
        netbp_note_ui(&mix);
        R.rt.n = 1; R.rt.color[0] = &canvas;
        assert(!copies_scene());   /* drawn before the network: still the scene */
        netbp_note_ui(&network);
        R.rt.color[0] = &tonemapped;
        S.tex[1][0] = 5;
        oot_mfx_no_ui_scene();
        assert(!copies_scene() && !g_mfx.scene_done);   /* another target: neither UI nor the screen */
        if (ui) { R.rt.color[0] = &canvas; if (copies_scene()) { g_mfx.scene_done = 1; with_ui++; } }
        R.rt.color[0] = &screen;
        S.tex[1][0] = 6;
        int before = whole;
        oot_mfx_no_ui_scene();
        assert(whole == before);   /* a screen draw of another picture */
        S.tex[1][0] = 5;
        oot_mfx_no_ui_scene();
        assert(!ui || whole == before || !with_ui);   /* a frame with UI has its copy already */
        g_mfx.canvas = ui ? canvas.serial : tonemapped.serial;   /* canvas_learn, at the present */
    }
    printf("%d %d\n", with_ui, whole);
    return 0;
}
'''


def scenes(code):
    """Of 100 frames, 33 with UI: (scenes copied before the UI, canvases taken whole)."""
    def cut(text, first, last):
        start = text.index(first)
        return text[start:text.index('\n}\n', text.index(last, start)) + 3]
    source = (NVN / 'nvn_mtl.m').read_text()
    condition = re.search(r'if \((!g_mfx\.scene_done && .*) && pr && pr->sh\[0\] && MFX_UI_DRAW\(pr\) && mfx_enabled\(\)\)',
                          source)[1]
    present = (cut(source, 'static const tex_t *mfx_present_source(', '{') +
               cut(source, 'void oot_mfx_no_ui_scene(void) {', '{'))
    text = (HARNESS.replace('CODE', cut(code, 'static uint64_t g_ui_mix_frame', 'static void netbp_note_ui('))
            .replace('PRESENT', present).replace('CONDITION', condition + ' && oot_ui_draw()'))
    with tempfile.TemporaryDirectory() as directory:
        file, program = Path(directory) / 'canvas.c', Path(directory) / 'canvas'
        file.write_text(text)
        build = subprocess.run([shutil.which('cc'), '-std=gnu11', '-O1', str(file), '-o', str(program)],
                               capture_output=True, text=True)
        if build.returncode:
            raise AssertionError(build.stderr)
        run = subprocess.run([str(program)], capture_output=True, text=True)
        if run.returncode:
            raise AssertionError(run.stderr)
        return tuple(map(int, run.stdout.split()))


@unittest.skipUnless(shutil.which('cc'), 'a C compiler is required')
class OotMfxCanvas(unittest.TestCase):
    def setUp(self):
        self.code = (NVN / 'oot_net_bypass.inc').read_text()

    def test_every_frame_has_a_scene(self):
        self.assertEqual(scenes(self.code), (33, 67))

    def test_the_last_frames_canvas_alone_misses_the_ui_after_a_frame_without(self):
        """Control: without this frame's canvas the UI is copied as part of the scene."""
        before = self.code.replace(' g_mfx.canvas = canvas;', '')
        self.assertNotEqual(before, self.code)
        self.assertEqual(scenes(before), (0, 100))

    def test_ocarina_asks_before_every_draw(self):
        """Control for the frames without UI: the hook was empty in Ocarina of Time."""
        header = (NVN / 'nvn_obj.h').read_text()
        self.assertRegex(header, r'#ifdef GAME_OOT\n[^#]*#define BOTW_MFX_NO_UI_SCENE\(\) oot_mfx_no_ui_scene\(\);')
        self.assertIn('BOTW_MFX_NO_UI_SCENE()', (NVN / 'nvn_mtl.m').read_text())


if __name__ == '__main__':
    unittest.main()
