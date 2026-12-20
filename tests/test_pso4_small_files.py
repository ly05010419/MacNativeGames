"""Packaging's pass over the rows kept before the title (Ocarina of Time, Metal 4 pipeline archive, nvn_pso4_build.h) compiles
a key that sits in a large file again into a small file, so a start reads that file before the title instead of parts of
nearly every large one. A small file is one whose name counts PAR4_SMALL (1024) pipelines or fewer (par4_in_small_file).

Until 2026-12-07 that pass wrote periods of par4_period_max() (2,000), counted when a pipeline was captured, so the
compiles already under way went in too: files of 2,007 and 1,190 pipelines, large ones by the same rule, and every express
update compiled the same 3,197 pipelines again (328 s; user: "oot 更新 为什么重新预热"). Now a period's cap is counted as
compiles are let in (par4_enter), and in that pass it is PAR4_SMALL. Source checks; the packaging itself shows it: a second
update after the first logs "标题前常驻的 … 行放进小文件（新编 0 条".
"""
from pathlib import Path
import re
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import without  # noqa: E402  a file as a game compiles it (unification)

NVN = Path(__file__).resolve().parents[1]/'games/totk/third_party/d2r_gfx/gfx/nvn'
PSO4 = without(NVN/'nvn_pso4.h', 'fefw')   # as games/totk and games/oot compile it
BUILD = without(NVN/'nvn_pso4_build.h', 'fefw')


def body(source, signature):
    start = source.index(signature)
    depth, i = 0, source.index('{', start)
    for j in range(i, len(source)):
        depth += {'{': 1, '}': -1}.get(source[j], 0)
        if not depth:
            return source[i:j+1]
    raise AssertionError(signature)


class BeforeTitleFilesAreSmall(unittest.TestCase):
    def test_the_before_title_pass_caps_a_period_at_the_small_file_size(self):
        cap = body(PSO4, 'static NSUInteger par4_period_cap(void)')
        self.assertIn('g_par4_compact ? MIN((NSUInteger)PAR4_SMALL, par4_period_max())', cap)
        small = body(BUILD, 'static int par4_in_small_file(NSString *key)')
        self.assertIn('n <= PAR4_SMALL', small)   # the same limit tells a small file when the next packaging reads it

    def test_the_cap_is_counted_as_compiles_are_let_in(self):
        enter = body(PSO4, 'static Par4Period *par4_enter(id<MTLDevice> dev)')
        self.assertIn('if (++p->entered >= par4_period_cap()) { g_par4_period = nil; full = YES; }', enter)
        self.assertLess(enter.index('dispatch_group_enter(p->busy)'), enter.index('++p->entered'))
        self.assertIn('par4_write(p)', enter)
        write = body(PSO4, 'static void par4_write(Par4Period *p) {')
        self.assertLess(write.index('dispatch_group_wait(p->busy'), write.index('par4_publish('))   # waits for those compiles

    def test_the_flag_is_set_only_around_the_before_title_pass(self):
        self.assertEqual(len(re.findall(r'^static int g_par4_compact;', PSO4, re.M)), 1)
        self.assertNotIn('static int g_par4_compact;', BUILD)
        mtl = without(NVN/'nvn_mtl.m', 'fefw')
        on, off = mtl.index('g_par4_compact = 1;'), mtl.index('g_par4_compact = 0;')
        self.assertLess(on, mtl.index('par4_flush(1, 0);', on))   # its last period is written while the cap still holds
        self.assertLess(mtl.index('par4_flush(1, 0);', on), off)


if __name__ == '__main__':
    unittest.main()
