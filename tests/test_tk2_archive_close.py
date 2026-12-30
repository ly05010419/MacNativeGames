"""Tears of the Kingdom NS2 (GAME_TOTK2) and Breath of the Wild NS2 (GAME_BOTW2) close their pipeline archive files when
the start-up warm-up ends.

The warm-up keeps every archive file it opens. When it ends, par_close_all closes them all and starts the open-file limit
of totk_pipeline_archive.h (TOTK_PAR_OPEN_MAX). The packaging tool, which writes the archive, keeps its files."""
import re
import unittest
from pathlib import Path

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'
GUARD = '#if defined(GAME_TOTK2) || defined(GAME_BOTW2)'


def body(text, head):
    start = text.index(head)
    return text[start:text.index('\n}\n', start)]


def last_directive(text):
    return [line for line in text.splitlines() if line.startswith('#')][-1]


class Tk2ArchiveClose(unittest.TestCase):
    def test_the_limit_starts_when_the_warm_up_files_close(self):
        par = (NVN / 'totk_pipeline_archive.h').read_text()
        note = body(par, 'static void par_open_note(NSString *name) {')
        self.assertTrue(note.split('\n', 1)[1].startswith(f'{GUARD}\n    if (!g_par_lru_live) return;\n#endif\n'), note)
        close = body(par, 'static void par_close_all(const char *why) {')
        self.assertIn('if (par_close_off()) return;', close)
        # only the first call closes the files; later ones find the limit running
        self.assertIn('if (g_par_lru_live) { pthread_mutex_unlock(&g_par_mu); return; }', close)
        locked = close[close.index('pthread_mutex_lock(&g_par_mu);'):close.rindex('pthread_mutex_unlock(&g_par_mu);')]
        self.assertIn('g_par_open = [NSMutableDictionary dictionary];', locked)
        self.assertIn('g_par_lru_live = 1;', locked)
        # the old archives are released after the unlock
        self.assertGreater(close.index('old = nil;'), close.rindex('pthread_mutex_unlock(&g_par_mu);'))
        self.assertEqual(last_directive(par[:par.index('static void par_close_all(')]), GUARD)

    def test_every_end_of_the_warm_up_closes_the_files(self):
        mtl = (NVN / 'nvn_mtl.m').read_text()
        self.assertEqual(mtl.count('par_close_all('), 3)
        call = re.compile(re.escape(GUARD) + r'\n *if \(!g_compute_archive_tool\) par_close_all\("[^"\n]+"\);[^\n]*\n#endif\n')
        worker, fill, start = (body(mtl, head) for head in ('static void warm_worker(', 'static void warm_fill_archive(', 'static void warm_start(void) {'))
        for stage in (worker, fill, start):
            self.assertEqual(len(call.findall(stage)), 1, stage[:60])
        # the warm-up closes them before it reports its end; with the lists off, they close before warm_light makes pipelines
        self.assertLess(call.search(worker).start(), worker.index('atomic_store(&g_warm_running, 0);'))
        self.assertLess(call.search(start).start(), start.index('warm_light();'))


if __name__ == '__main__':
    unittest.main()
