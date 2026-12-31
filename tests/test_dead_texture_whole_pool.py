"""Whole texture-pool validations give no texture for a finalised serial (2026-12-05, user: "根修").

The shared graphics layer (games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) validates a whole pool table entry by entry.
The game leaves the IDs of its per-frame render targets registered after re-registering each new one under another ID, so a
whole validation meets thousands of IDs whose texture was finalised. Making a texture for each and dropping it at the end of
the submission stepped the serial generation twice per texture, past SER_CHG_N, so the next validation was whole again: a
loop that never stopped once started. With the community mod OoT Character Select, Ocarina of Time made 2,795 such textures
a frame (4.4 GB) and a frame took 33-84 ms instead of 11.6 ms; with whole pool tables giving no texture (dead_dummy mask 4)
17.6 ms, picture unchanged within the noise of people walking (issues_lessons.md 2026-12-05).

Turning the default off again needs new data: OOT_DEAD_TEX=1 must show no textures made by whole pool tables in a session
with many registered IDs (the Character Select mod, or 28,000 IDs), and OOT_SER_BUMP_SITES=1 must show the serial
generation below SER_CHG_N between pool uses. The diagnostic switch OOT_SER_BUMP_SITES stays (user: "留成正式的诊断开关").
"""
from pathlib import Path
import re
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'


class WholePoolTables(unittest.TestCase):
    def setUp(self):
        self.src = NVN.read_text()

    def test_whole_pool_tables_skip_finalised_textures_by_default(self):
        self.assertRegex(self.src, r'static _Atomic int g_dead_dummy = 1 << DEAD_SRC_POOL_WHOLE;',
                         'whole pool tables must give no texture for a finalised serial by default (see this file\'s docstring)')
        self.assertRegex(self.src,
                         r'#ifdef GAME_OOT\s+static _Atomic int g_dead_dummy = \(1 << DEAD_SRC_POOL_WHOLE\) \| \(1 << DEAD_SRC_POOL_PROVED\);',
                         'OOT must also skip finalised textures in proved-demand pool tables by default (33 GB area-transition upload storm)')
        self.assertIn('enum { DEAD_SRC_BIND, DEAD_SRC_POOL_PROVED, DEAD_SRC_POOL_WHOLE,', self.src)   # bit 4 = whole tables

    def test_the_skip_comes_after_following_the_storage(self):
        # an ID whose storage holds a live texture of the same layout is still followed (per-frame render targets)
        follow = self.src.index('registration followed its storage from finalised serial')
        skip = self.src.index('{ g_dead_skipped[g_dead_src]++; return NULL; }')
        self.assertLess(follow, skip)
        guard = self.src[skip - 260:skip]
        self.assertRegex(guard, r'if \(dead && !rp->view && \(atomic_load_explicit\(&g_dead_dummy')
        self.assertIn('!wb_has_pending_render(&rp->t)', guard,
                      'proved-demand skips must still let pending GPU write-back renderings be adopted by wb_pending_render()')

    def test_the_old_behaviour_is_one_flag_away(self):
        self.assertIn('if (!strcmp(name, "dead_dummy")) { atomic_store(&g_dead_dummy, v);', self.src)

    def test_serial_step_sites_stay_a_diagnostic_switch(self):
        self.assertIn('getenv("OOT_SER_BUMP_SITES")', self.src)
        body = self.src[self.src.index('static __attribute__((noinline)) void ser_bump_locked(uint64_t serial) {'):][:400]
        self.assertIn('ser_bump_site_note(', body)
        note = self.src[self.src.index('static __attribute__((noinline)) void ser_bump_site_note('):][:300]
        self.assertTrue(re.search(r'if \(!on\) return;', note), 'off by default: one load of a static')


if __name__ == '__main__':
    unittest.main()
