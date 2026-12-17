"""Mesh pipelines are built before their first draw (user 2026-11-30: "游戏经常 卡 3秒" -> "最好的办法").

A mesh pipeline the archive lacked was compiled at its first draw on the submit thread, and the frame waited: Ocarina of
Time, 22 minutes of play, 40 such compiles, 67.3 s, 8 of a second or more (11.7 s the longest). The game sets a mesh
program's shaders 22-32 s before it draws it (TOTK_PROG_TIMING on the user's route), so nvn_mesh_ahead.inc builds the
pipeline then, on a background queue, through the warm-up's own path, and writes it into the pipeline archive; the draw
takes it from there. These checks keep that wiring: from the game's nvnProgramSetShaders, off the submit thread, the same
key and archive path the draw uses, written and flushed, off on the phone and with OOT_MESH_AHEAD=0."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'
AHEAD = (NVN / 'nvn_mesh_ahead.inc').read_text()
MTL = (NVN / 'nvn_mtl.m').read_text()
HLE = (NVN / 'hle_nvn.c').read_text()
TASKS = (NVN / 'nvn_mesh_tasks.inc').read_text()


def body(text, signature):
    """The text of the function whose definition starts with `signature`, to its closing brace at column 0."""
    start = text.index(signature)
    end = text.index('\n}\n', start)
    return text[start:end]


class MeshAhead(unittest.TestCase):
    def test_reached_from_the_games_set_shaders(self):
        self.assertIn('mtl_prog_prefetch(o);', body(HLE, 'NVN(nvnProgramSetShaders,'))
        prefetch = body(MTL, 'void mtl_prog_prefetch(const prog_t *p) {')
        first = prefetch.index('mtk_ahead_note(p);')
        self.assertLess(first, prefetch.index('return'), 'called before any early return of mtl_prog_prefetch')

    def test_included_after_the_mesh_pipeline_code_it_uses(self):
        self.assertLess(MTL.index('#include "nvn_mesh_tasks.inc"'), MTL.index('#include "nvn_mesh_ahead.inc"'))

    def test_built_off_the_games_thread(self):
        note = body(AHEAD, 'static void mtk_ahead_note(const prog_t *p) {')
        queued = 'dispatch_async(qs['
        self.assertIn(queued, note)
        self.assertNotIn('mtk_ahead_build(', note.split(queued)[0], 'the build runs only inside the queued block')
        self.assertIn('mtk_ahead_build(task, mesh, frag);', note.split(queued)[1])

    def test_no_dispatch_worker_is_held_waiting(self):
        """2026-11-30: blocks on a concurrent queue waiting on a semaphore held 63 dispatch workers (the process's limit)
        with 242 programs queued; the predicted libraries' queue got no thread and the submit thread waited forever in
        sync_ahead_rest (route replay frozen at frame 2051). Serial queues, nothing waiting inside a block."""
        note = body(AHEAD, 'static void mtk_ahead_note(const prog_t *p) {')
        self.assertNotIn('dispatch_semaphore_wait', AHEAD)
        self.assertNotIn('DISPATCH_QUEUE_CONCURRENT', AHEAD)
        self.assertIn('DISPATCH_QUEUE_SERIAL', note)
        self.assertRegex(note, r'enum \{ MTK_AHEAD_QUEUES = [1-4] \};', 'a few queues, each one thread')

    def test_same_key_and_archive_path_as_the_draw(self):
        build = body(AHEAD, 'static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {')
        self.assertIn('mtk_row_variant(&r, &base, &pack);', build, 'the draw\'s variant bits, from the one helper mtk_row_build uses too')
        self.assertIn('mtk_archive_key(r.ts, r.ms, r.fs, &r.key)', build)
        self.assertIn('mtk_build(r.ts, r.ms, r.fs, &r.key, base, pack, &error, &archived)', build)
        self.assertIn('r.key.task = (__bridge void *)(r.ts ? r.ts->fn : nil);', build, 'the task function, as mtk_pso keys it')
        self.assertIn('r.key.p.fsfn = NULL;', build)
        variant = body(TASKS, 'static void mtk_row_variant(')
        self.assertIn('r->key.variant=(*pack?4u:0u)|((uint64_t)selected<<3);', variant)
        self.assertIn('mtk_row_variant(r,&base,&pack);', body(TASKS, 'static id<MTLRenderPipelineState> mtk_row_build('))
        self.assertIn('key.variant=mtk_empty_export_on()|(g_mtk_geometry?2u:0u)|(pack?4u:0u)|((uint64_t)selected<<3);', TASKS)
        self.assertIn('if (g_mtk_geometry || mtk_empty_export_on() || mtk_translation_mode())', build,
                      'a diagnostic changes the draw\'s key: nothing is built ahead then')

    def test_fragment_shaders_own_states_first(self):
        """改123 #1: 53 of the device's 55 fragment shaders were recorded with one pass state; the most used ones only
        for a fragment shader no list names."""
        build = body(AHEAD, 'static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {')
        self.assertIn('NSArray<NSData *> *own = fv ? byfrag[fv] : nil, *states = own.count ? own : top;', build)
        states = body(AHEAD, 'static NSArray<NSData *> *mtk_ahead_states(')
        self.assertIn('warm_key(sk.fs, sizeof sk.fs)', states, 'keyed by the fragment variant, as mtk_ahead_variant names it')

    def test_draw_takes_the_pipeline_being_built(self):
        """改123 #2: a draw whose pipeline the background is compiling waits (bounded) and takes it."""
        build_fn = body(TASKS, 'static id<MTLRenderPipelineState> mtk_build(')
        wait = build_fn.index('mtk_ahead_wait(akey)')
        self.assertLess(build_fn.index('par_lookup_note(PAR_MESH'), wait, 'after the archive lookup')
        self.assertLess(wait, build_fn.index('newRenderPipelineStateWithMeshDescriptor:m options:MTLPipelineOptionNone'), 'before compiling')
        self.assertIn('if(akey&&!g_mtk_in_ahead)', build_fn, 'an ahead thread never waits for itself')
        ahead = body(AHEAD, 'static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {')
        self.assertLess(ahead.index('mtk_ahead_claim(akey)'), ahead.index('mtk_build('))
        self.assertLess(ahead.index('mtk_build('), ahead.index('mtk_ahead_release(akey, ps);'))
        self.assertIn('g_mtk_in_ahead = 1;', ahead)
        waiter = body(AHEAD, 'static id<MTLRenderPipelineState> mtk_ahead_wait(NSString *akey) {')
        self.assertIn('pthread_cond_timedwait', waiter, 'bounded: the draw compiles it itself after the timeout')
        self.assertIn('until.tv_sec += 15;', waiter)
        self.assertIn('pthread_cond_broadcast', body(AHEAD, 'static void mtk_ahead_release('))

    def test_archived_keys_are_passed_over(self):
        """改123 #3: 325 of 796 were built only to be dropped."""
        build = body(AHEAD, 'static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {')
        self.assertLess(build.index('mtk_ahead_archived(akey)'), build.index('mtk_build('))
        self.assertIn('[g_par_have containsObject:akey]', body(AHEAD, 'static int mtk_ahead_archived(NSString *akey) {'))

    def test_written_into_the_archive_and_flushed(self):
        build = body(AHEAD, 'static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {')
        self.assertLess(build.index('par_write_in_place = 1;'), build.index('mtk_build('))
        self.assertLess(build.index('mtk_build('), build.index('par_flush_thread(); par_write_in_place = 0;'),
                        'the batch is flushed on the thread that wrote it, and the flag reset for the queue\'s next job')
        self.assertIn('if(ps&&akey)par_add(g_dev,akey,m);', TASKS, 'mtk_build writes a compiled pipeline when par_write_in_place is set')

    def test_off_switch_and_the_phone(self):
        on = body(AHEAD, 'static int mtk_ahead_on(void) {')
        self.assertIn('getenv("OOT_MESH_AHEAD")', on)
        self.assertIn('mtk_device_compiles()', on, 'the phone compiles no mesh pipeline')
        self.assertIn('!mtk_ahead_on()', body(AHEAD, 'static void mtk_ahead_note(const prog_t *p) {'))

    def test_off_on_an_m1_or_m2_unless_asked_for(self):
        """#2582: on an M2 Pro the same build froze with it and played on without it."""
        self.assertIn('[g_dev supportsFamily:MTLGPUFamilyApple9]', body(AHEAD, 'static int mtk_ahead_on(void) {'))
        choice = re.search(r'static int mtk_ahead_choice\(.*\n', AHEAD).group(0)
        cases = ((None, 1, 1), (None, 0, 0), ('0', 1, 0), ('0', 0, 0), ('1', 0, 1), ('1', 1, 1), ('', 0, 0), ('', 1, 1))
        checks = ''.join(f'if (mtk_ahead_choice({"NULL" if asked is None else chr(34) + asked + chr(34)}, {new}) != {want}) return {i + 1};'
                         for i, (asked, new, want) in enumerate(cases))
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'choice.c'
            source.write_text('#include <stddef.h>\n#include <string.h>\n' + choice + 'int main(void) {' + checks + 'return 0;}')
            subprocess.run(['cc', '-Wall', '-Werror', str(source), '-o', f'{tmp}/choice'], check=True)
            self.assertEqual(subprocess.run([f'{tmp}/choice']).returncode, 0)

    def test_states_come_from_the_recorded_rows(self):
        states = body(AHEAD, 'static NSArray<NSData *> *mtk_ahead_states(')
        for name in ('pso_title.tsv', 'pso_manifest.tsv', 'device_list()', 'pso_skey_parse', 'NSCountedSet'):
            self.assertIn(name, states)
        self.assertIn('k.vs = k.fs = k.fsfn = NULL;', states, 'a state, not a pipeline: the shaders are the program\'s')

    def test_one_variant_per_shader_or_none(self):
        variant = body(AHEAD, 'static NSString *mtk_ahead_variant(NSString *shader) {')
        self.assertIn('v.count == 1', variant, 'a shader with more than one translation is left to its draw')


if __name__ == '__main__':
    unittest.main()


class BuiltAheadCountedOnTheirOwn(unittest.TestCase):
    """2026-12-12: the box said "现编 97 · 绘制时 没存过 97" in the user's session with no draw compiling a pipeline; a
    replay without the device's mesh archive gave [mesh-ahead] 244 built, the box 174 "at a draw" and 0 "[mesh] compiled
    ... at the draw". The background builds went through mtk_build on threads whose par_at was never set (PAR_AT_DRAW)."""
    GAMES = ('totk', 'fefw')

    def nvn(self, game, name):
        return (Path(__file__).resolve().parents[1] / f'games/{game}/third_party/d2r_gfx/gfx/nvn' / name).read_text()

    def test_the_background_build_is_its_own_place(self):
        for game in self.GAMES:
            with self.subTest(game=game):
                mtl, ahead = self.nvn(game, 'nvn_mtl.m'), self.nvn(game, 'nvn_mesh_ahead.inc')
                self.assertIn('enum { PAR_AT_DRAW, PAR_AT_APP_LIST, PAR_AT_USER_LIST, PAR_AT_AHEAD, PAR_AT_N };', mtl)
                build = body(ahead, 'static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {')
                start, end = build.index('par_at = PAR_AT_AHEAD;'), build.index('par_at = was_at;')
                self.assertLess(start, build.index('mtk_build(r.ts, r.ms, r.fs'), 'set before the first build')
                self.assertLess(build.index('mtk_build(r.ts, r.ms, r.fs'), end, 'restored after the last')
                self.assertNotIn('return', build[start:end], 'no way out of the loop leaves a dispatch worker marked ahead')

    def test_not_counted_as_built_in_play(self):
        for game in self.GAMES:
            with self.subTest(game=game):
                count = body(self.nvn(game, 'nvn_mtl.m'), 'static void par_count(int hit) {')
                self.assertIn('if (par_at == PAR_AT_AHEAD) return;', count.split('\n')[1])

    def test_the_box_shows_them(self):
        for game in self.GAMES:
            with self.subTest(game=game):
                self.assertIn('miss[PAR_AT_AHEAD][1] + miss[PAR_AT_AHEAD][2]);', self.nvn(game, 'nvn_mtl.m'))
                self.assertIn('后台预编 %s', self.nvn(game, 'fps_overlay.c'))
