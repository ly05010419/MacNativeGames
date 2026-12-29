"""The display link asks for the refresh rate of the display the window is on, also after the window moved to another
(link_sync, nvn_mtl.m): moved from 60 to 120 Hz it kept 60 calls a second, and a 60 fps lock ran at 30 (2026-12-20)."""
import re, subprocess, sys, tempfile, unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
# The graphics layers whose hle_nvn.c sets its pacing again for a new rate (present_cfg, g_cfg_scr). The others read the
# rate once, for the link and the pacing alike.
GAMES = ('totk', 'fefw', 'ark', 'cp77')
def layer(game, name): return (ROOT / 'games' / game / 'third_party/d2r_gfx/gfx/nvn' / name).read_text()

PROBE = r'''
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
typedef struct { int preferredFrameRateRange; int sets; } Link;
static Link the_link, *g_link; static int hz = 60, fps = 60;
static int g_dm_present_link = 1, g_link_mode = 1, g_link_started, g_rescue_mode; static uint64_t g_rescue_back_at, g_rescue_back_ns, g_stall_t0, g_link_tick_ns;
static _Atomic uint64_t g_cur_frame; static pthread_mutex_t g_pq_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_pq_cv = PTHREAD_COND_INITIALIZER;
static uint64_t now_ns(void) { return 1; }
static int mtl_display_hz(void) { return hz; }
static int mtl_link_hz(void) { return hz; }
static int visible = 1; static int runtime_front_window_visible(void) { return visible; }
static int mtl_fps_target(void) { return fps; }
static void *front_metal_layer(void) { return &the_link; }
static int link_range(int mode) { the_link.sets++; return mode == 3 ? 30 : hz; }
static void *link_main(void *a) { return a; }
static _Atomic int g_direct; static int go_direct, restarts; static int direct_wanted(void) { return go_direct; } static void line_restart(void) { restarts++; }   /* straight to the display (Ocarina of Time) */
#define MLOG(...) ((void)0)
#define MDIE(...) return
#define CAMetalDisplayLink Link
%s
int main(void) {
    link_sync(); g_link = &the_link;                      /* made on the 60 Hz display */
    link_sync(); if (the_link.preferredFrameRateRange != 60) return 1;
    int sets = the_link.sets; link_sync(); link_sync(); if (the_link.sets != sets) return 2;   /* not every frame */
    hz = 120; link_sync(); if (the_link.preferredFrameRateRange != 120) return 3;
    sets = the_link.sets; link_sync(); if (the_link.sets != sets) return 4;
    hz = 60; link_sync(); if (the_link.preferredFrameRateRange != 60) return 5;
    fps = 30; link_sync(); if (the_link.preferredFrameRateRange != 30) return 6;   /* power saving stays at 30 */
    hz = 120; link_sync(); if (the_link.preferredFrameRateRange != 30) return 7;
    fps = 60; link_sync(); if (the_link.preferredFrameRateRange != 120) return 8;
    if (RESCUE_ENDS) {   /* the link fell silent under a covered window: visible again, it is tried at once, not after the doubled interval */
        visible = 0; link_sync(); g_rescue_mode = 1; g_dm_present_link = 0; g_rescue_back_at = 96000000000ull; g_rescue_back_ns = 96000000000ull;
        link_sync(); if (!g_rescue_mode) return 9;                       /* still covered: the rescue goes on */
        visible = 1; link_sync(); if (g_rescue_mode || g_dm_present_link != 1 || g_rescue_back_ns != 3000000000ull) return 10;
        g_rescue_mode = 1; g_dm_present_link = 0; g_rescue_back_at = 96000000000ull; link_sync(); if (!g_rescue_mode) return 11;   /* silent though visible: waits as before */
    }
    if (DIRECT) {   /* straight to the display and back; a link started for a window covered only a moment is stopped too */
        g_rescue_mode = 0; g_dm_present_link = 1; link_sync();
        go_direct = 1; link_sync(); if (g_link_mode != 0 || restarts != 1) return 12;
        g_link = 0; g_link_mode = 9; link_sync(); if (g_link_mode != 9) return 13;              /* no link: nothing to do */
        g_link = &the_link; link_sync(); if (g_link_mode != 0 || restarts != 1) return 14;      /* one is running, never matched to a mode */
        go_direct = 0; link_sync(); if (g_link_mode != 1 || restarts != 2) return 15;
    }
    return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'clang')
class DisplayLinkRate(unittest.TestCase):
    def test_the_link_follows_the_display(self):
        for game in GAMES:
            with self.subTest(game): self.check(layer(game, 'nvn_mtl.m'))

    def test_every_layer_whose_pacing_follows_is_listed(self):
        follow = {p.with_name('nvn_mtl.m').resolve() for p in ROOT.glob('games/*/third_party/d2r_gfx/gfx/nvn/hle_nvn.c')
                  if re.search(r'mtl_(display|link)_hz\(\) == g_cfg_scr', p.read_text())}
        self.assertEqual(follow, {(ROOT / 'games' / game / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').resolve() for game in GAMES})

    def check(self, source):
        start = source.index('static void link_sync(void) {'); body = source[start:source.index('\n}\n', start) + 3]
        lines = [line for line in body.split('\n') if 'CFRunLoopPerformBlock' not in line]   # switching the link off: not looked at here
        body = '\n'.join(lines).replace('link.preferredFrameRateRange', 'link->preferredFrameRateRange')
        with tempfile.TemporaryDirectory() as tmp:
            source, probe = Path(tmp) / 'probe.c', Path(tmp) / 'probe'; source.write_text(PROBE.replace('%s', body).replace('RESCUE_ENDS', str(int('runtime_front_window_visible' in body))).replace('DIRECT)', f"{int('direct_wanted' in body)})"))
            built = subprocess.run(['xcrun', 'clang', '-w', str(source), '-o', str(probe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            self.assertEqual(subprocess.run([str(probe)], timeout=20).returncode, 0)


if __name__ == '__main__':
    unittest.main()
