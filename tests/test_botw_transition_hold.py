"""#2138 (2026-12-04): Breath of the Wild's frames between the world's last picture and the next menu's first, drawn
4 to 6 times at about 150 fps inside one 30 Hz game frame (the HUD alone over a cleared picture: the issue's flash), are
not presented (games/totk/third_party/d2r_gfx/gfx/nvn/botw_transition_hold.h; a patch on the presentation, the header
says why and what the root fix would be). The cases below are the measured ones (scratch/runs/2026-12/botw-2138:
frames.tsv and pass dumps of r6 r8 r11): at 152.5 fps (6.56 ms steps) the layout came 5 to 7 frames after the last world
frame; at 30 fps 1 or 2. A world frame is never left out, nor anything with no world before it."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GFX = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'

PROBE = r'''
#include <stdio.h>
#include "botw_transition_hold.h"
/* one frame per character: W world (depth clear + compute), w world without either (600 draws), h HUD only (53 draws),
   m the menu (186 draws, no depth, no compute), L the loading screen's computing frame (40 draws); prints 1 for each
   frame left out */
static void run(const char *frames, double step) {
    botw_th_state s = {0};
    for (const char *f = frames; *f; f++) {
        unsigned d = *f == 'W', c = *f == 'W' || *f == 'L';
        uint64_t draws = *f == 'W' ? 1500 : *f == 'w' ? 600 : *f == 'h' ? 53 : *f == 'L' ? 40 : 186;
        putchar('0' + botw_th_decide(&s, d, c, draws, step));
    }
    putchar('\n');
}
int main(void) {
    run("WWhhhhmmmmm", 0.00656);    /* 4 black, the menu at the 5th */
    run("WWhhhhhhmmmm", 0.00656);   /* 6 black (the longest measured) */
    run("Whmmm", 1.0 / 30);         /* 30 fps: one cleared frame */
    run("Wmmm", 1.0 / 30);          /* 30 fps: the menu at once */
    run("Whmmm", 1.0 / 60);         /* 60 fps (NS2 native): one cleared frame (1/60 s), menu at 2nd */
    run("Whhmmm", 1.0 / 60);        /* 60 fps (NS2 native): two cleared frames (1/30 s UI step) */
    run("Wmmm", 1.0 / 60);          /* 60 fps (NS2 native): menu at once, at most 2 frames (1/30 s) held */
    run("Whhmmmm", 1.0 / 120);      /* 120 fps (NS2 uncapped): 2 cleared frames (1/60 s), window ends at 4 frames (1/30 s) */
    run("Whhhhmmmm", 1.0 / 120);    /* 120 fps (NS2 uncapped): 4 cleared frames (1/30 s UI step) */
    run("WwWwWWw", 1.0 / 60);       /* 60 fps: world frames without depth or compute are never left out */
    run("WwWwWWw", 0.00656);        /* the world without depth or compute: never left out */
    run("mmmmmmm", 0.00656);        /* title or loading, no world before it */
    run("Whhhh", 0);                /* the real-time step off */
    run("Whhhhhhhhhhhhhhhhhhhhhhhh", 0.0001);   /* never more than BOTW_TH_MAX_RUN in a row */
    run("LhhhLhhhLhhh", 0.00656);   /* the loading screen (r13 F1593..F1763 lost 4 frames in 10 when L counted as the world) */
    run("WLhhh", 0.00656);          /* a computing frame with few draws ends the transition */
    return 0;
}
'''

NS2_STEP_PROBE = r'''
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Noreturn void runtime_fail(const char *msg) { fprintf(stderr, "FAIL: %s\n", msg); exit(3); }
#define EDITION_NAME "Breath of the Wild NS2"
#include "ns2_edition_patches.h"
int main(void) {
    if (runtime_frame_step_seconds() != 0.0) { puts("FAIL before start"); return 1; }
    static uint8_t buf[0x8000];
    Module m = {.name = "main", .base = buf, .size = sizeof buf, .file_size = 0x4000};
    edition_frame_step_start(&m, 0x4000);
    double s0 = runtime_frame_step_seconds();
    if (fabs(s0 - 1.0 / 60.0) > 1e-6) { printf("FAIL initial %.9f\n", s0); return 1; }
    edition_frame_step_update(1000000000ull);
    edition_frame_step_update(1008333333ull);   /* 120 fps = 8.333 ms */
    double s1 = runtime_frame_step_seconds();
    if (fabs(s1 - 1.0 / 120.0) > 1e-5) { printf("FAIL measured %.9f\n", s1); return 1; }
    edition_frame_step_pin(16.0);
    double s2 = runtime_frame_step_seconds();
    if (fabs(s2 - 0.016) > 1e-5) { printf("FAIL pinned %.9f\n", s2); return 1; }
    puts("PASS");
    return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'Mac C probe')
class TransitionHold(unittest.TestCase):
    def test_measured_cases(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = Path(d) / 'probe.c', Path(d) / 'probe'
            src.write_text(PROBE)
            built = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I' + str(GFX), str(src), '-o', str(exe)],
                                   capture_output=True, text=True, timeout=90)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30).stdout.split()
        self.assertEqual(out[0], '00111111000')     # the 4 cleared frames and the menu's first two (inside 1/30 s + a step)
        self.assertEqual(out[1], '001111110000')    # all 6 cleared frames
        self.assertEqual(out[2], '01000')           # 30 fps: the one cleared frame
        self.assertEqual(out[3], '0100')            # 30 fps: the menu one frame later at most
        self.assertEqual(out[4], '01100')           # 60 fps: cleared frame + 1 menu frame (1/30 s total)
        self.assertEqual(out[5], '011000')          # 60 fps: both cleared frames held, menu presented at 3rd
        self.assertEqual(out[6], '0110')            # 60 fps: at most 2 frames (1/30 s) held
        self.assertEqual(out[7], '0111100')         # 120 fps: 4 frames (1/30 s) held, 5th presented
        self.assertEqual(out[8], '011110000')       # 120 fps: all 4 cleared frames held, menu presented immediately after
        self.assertEqual(out[9], '0000000')         # 60 fps: world frames never left out
        self.assertEqual(out[10], '0000000')
        self.assertEqual(out[11], '0000000')
        self.assertEqual(out[12], '00000')
        self.assertEqual(out[13].count('1'), 16)
        self.assertEqual(out[14], '000000000000')
        self.assertEqual(out[15], '00000')

    def test_ns2_runtime_frame_step_seconds_probe(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = Path(d) / 'step_probe.c', Path(d) / 'step_probe'
            src.write_text(NS2_STEP_PROBE)
            built = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                    '-I' + str(ROOT / 'games/totk/runtime'), str(src), '-o', str(exe)],
                                   capture_output=True, text=True, timeout=90)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertEqual(ran.stdout.strip(), 'PASS')

    def test_the_layer_counts_the_world_and_decides_at_each_present(self):
        src = (GFX / 'nvn_mtl.m').read_text()
        self.assertIn('#if defined(GAME_BOTW) || defined(GAME_BOTW2)   /* #2138:', src)
        self.assertIn('#include "botw_transition_hold.h"', src)
        self.assertIn('if (R.rt.depth && clear_only != 2 && (R.clear_d || R.clear_s)) BOTW_TH_NOTE_DEPTH();', src)
        self.assertRegex(src, r'static void clear_ds_quad\(const p_clear_ds \*c\) \{\n    BOTW_TH_NOTE_DEPTH\(\);')
        self.assertRegex(src, r'static void dispatch\(const p_dispatch \*dp\) \{\n    BOTW_TH_NOTE_DISPATCH\(\);')
        self.assertIn('#if defined(GAME_BOTW) || defined(GAME_BOTW2)\n    if (botw_th_present(!discard && t && !mfx_enabled())) discard = 2;', src)
        present = src[src.index('if (botw_th_present(!discard'):]
        self.assertLess(present.index('if (botw_th_present'), present.index('if (discard) { atomic_fetch_add_explicit(&g_present_skipped, 1, memory_order_relaxed); return 0; }'))   # left out = not queued (and counted: the frame record stays aligned)
        self.assertIn('getenv("TOTK_TRANSITION_HOLD")', src)
        patches = (ROOT / 'games/totk/runtime/game_patches_botw.c').read_text()
        self.assertTrue(re.search(r'double runtime_frame_step_seconds\(void\) \{', patches))
        ns2_patches = (ROOT / 'games/totk/runtime/ns2_edition_patches.h').read_text()
        self.assertTrue(re.search(r'double runtime_frame_step_seconds\(void\) \{', ns2_patches))


if __name__ == '__main__':
    unittest.main()
