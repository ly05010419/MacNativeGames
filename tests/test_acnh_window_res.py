"""Animal Crossing's 自适应窗口分辨率 (user 2026-12-09: "想塞尔达 一样 添加 自适应分辨率"), as Tears of the Kingdom's
(tests/test_window_res.py) and Ocarina of Time's (tests/test_oot_window_res.py).

Part 1, the shape: on, the camera takes the window's shape through 3.0.3's three aspect sites (the step the phone always
uses, ASPECT_STEP_FIT), so there are no bars; the drawable's size reaches the aspect code on the Mac too; a start with it on
asks for that step before the guest has loaded main, and the stubs take it when they go in; off is the game's 16:9 again
(or TOTK_ASPECT's ratio). graphics-window-res.txt keeps it.

Part 2, the size (user 2026-12-09: "自适应 为什么 是拉伸？？？", "做 记住 要一致"): the game's canvas follows the window
while it runs, every part as Zelda's (games/totk/runtime/settings_game.h settings_window_res_*): a 16:9 multiple of 32x18
covering the window's pixels both ways, at most the start's framebuffers, half a second after the window stops, MetalFX off,
Resolution / Aspect / Picture greyed, off back to the saved picks. The game's own per-frame pick (main+0x1527ebc) reads the
size from a writable copy of its resolution table (run live1: canvas 1920x1080 / 1280x720 / 2560x1440 in 2560x1440
framebuffers, internal followed each, the picture whole)."""
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]
ACNH = ROOT / 'games/acnh/runtime'


def body(text, start):
    part = text[text.index(start):]
    return part[:part.index('\n}\n')]


class AcnhWindowRes(unittest.TestCase):
    def setUp(self):
        self.panel = game_text((ACNH / 'settings_game.h'))
        self.aspect = game_text((ACNH / 'aspect_patch.h'))

    def test_row_on_the_display_page(self):
        rows = body(self.panel, 'static NSArray<TOTKSettingRow *> *settings_rows(void) {')
        display = rows[:rows.index('NSUInteger display=rows.count;')]
        self.assertIn('settings_window_res_row()', display)
        row = body(self.panel, 'static TOTKSettingRow *settings_window_res_row(void) {')
        self.assertIn('settings_text("自适应窗口分辨率","Resolution follows the window")', row)
        self.assertIn('settings_window_res_set(v)', row)
        setter = body(self.panel, 'static void settings_window_res_set(int on){')
        self.assertIn('runtime_setting_save("graphics-window-res.txt",on?"on":"off"', setter)
        self.assertIn('getenv("TOTK_ASPECT")', row)   # the environment decides first, as the other rows

    def test_start_with_it_on(self):
        start = body(self.panel, 'static void settings_restore_start(void) {')
        self.assertIn('runtime_setting_word("graphics-window-res.txt",word,sizeof word)&&!strncmp(word,"on",2)', start)
        self.assertIn('runtime_aspect_fit(1)', start)

    def test_the_window_drives_the_shape(self):
        front = game_text((ACNH / 'frontend.m'))
        sync = body(front, 'static void front_sync_drawable(void){')
        self.assertIn('runtime_aspect_view(px.width,px.height);', sync)
        # before the early return: a start reports the first drawable even when its size did not change
        self.assertLess(sync.index('runtime_aspect_view(px.width,px.height);'), sync.index('CGSizeEqualToSize(metalLayer.drawableSize,px))return;'))

    def test_fit_on_the_mac(self):
        fit = body(self.aspect, 'int runtime_aspect_fit(int on) {')
        self.assertIn('atomic_store(&g_aspect_fit_wanted, on != 0);', fit)
        self.assertIn('ASPECT_STEP_FIT', fit)
        self.assertIn('g_aspect_named ? ASPECT_STEP_WIDE : ASPECT_STEP_GAME', fit)   # off: TOTK_ASPECT's ratio or 16:9
        self.assertIn('aspect_apply();', fit)
        mac = self.aspect[self.aspect.index('#else\n    double req = aspect_requested();'):]
        self.assertIn('atomic_load(&g_aspect_fit_wanted) ? ASPECT_STEP_FIT : req > 0 ? ASPECT_STEP_WIDE : ASPECT_STEP_GAME', mac)

    def test_declared(self):
        self.assertIn('int runtime_aspect_fit(int on);', game_text((ACNH / 'runtime.h')))


class AcnhResolutionRows(unittest.TestCase):
    """The other display rows (user 2026-12-09: "其他 分辨率 设置 也加上"): 分辨率, one entry of the game's own resolution
    table set at the start (the next launch), and 画面比例, at once, the window taking the shape."""
    def setUp(self):
        self.panel = game_text((ACNH / 'settings_game.h'))
        self.patches = game_text((ACNH / 'game_patches.c'))

    def test_rows_on_the_display_page(self):
        rows = body(self.panel, 'static NSArray<TOTKSettingRow *> *settings_rows(void) {')
        display = rows[:rows.index('NSUInteger display=rows.count;')]
        for row in ('settings_resolution_row()', 'settings_window_res_row()', 'settings_aspect_row()'):
            self.assertIn(row, display)

    def test_resolution_is_the_games_table(self):
        install = body(self.patches, 'static void acnh_resolution_install(Module *m) {')
        # every site checked to be the original before any is written
        self.assertLess(install.index('if (got != sites[i].was)'), install.index('memcpy(m->base + sites[i].at, &sites[i].now, 4);'))
        for at in ('0x5c9b78', '0x5c9b7c', '0x5cdd14', '0x5cdd18', '0x5cdcc0', '0x5cdcc4', '0x31cee58', '0x31cee60', '0x31cee98', '0x31cee9c'):
            self.assertIn(at, install)
        # the per-frame pick keeps the console mode's entry 3: its index also picks the 2048 shadow map (main+0x1527fa8
        # cmp w9,#3); another index gives the handheld 1536. The size comes from entry 3 of the table copy instead.
        self.assertNotIn('0x1527ec0', self.patches)
        self.assertIn('{960, 540}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}', self.patches)
        wanted = body(self.patches, 'static int acnh_res_pick(void) {')
        self.assertLess(wanted.index('getenv("ACNH_RESOLUTION")'), wanted.index('"graphics-resolution.txt"'))   # the environment first
        row = body(self.panel, 'static TOTKSettingRow *settings_resolution_row(void) {')
        self.assertIn('（下次启动生效）', row)
        self.assertIn('settings_save_int("graphics-resolution.txt",v,"resolution")', row)

    def test_floating_test_window(self):
        # A covered window presents nothing (macOS stops its display link): test scripts float it, as Zelda's front end does.
        front = game_text((ROOT / 'games/acnh/runtime/frontend.m'))
        self.assertIn('NSApplicationActivationPolicyAccessory:NSApplicationActivationPolicyRegular', front)
        self.assertIn('window.level=NSFloatingWindowLevel', front)
        self.assertIn('if(window.level!=NSFloatingWindowLevel)window.collectionBehavior|=NSWindowCollectionBehaviorFullScreenPrimary', front)

    def test_memory_grows_with_the_pixels(self):
        # 2K crashed twice at 1920x1080's budgets: AppSysHeap left with 0x1d58 bytes (cSys) and the render-target pool's
        # allocator returning 0 (create arg +0xa8). Both grow with the pixels, the memory reported to the game by the same.
        install = body(self.patches, 'static void acnh_resolution_install(Module *m) {')
        self.assertIn('{0x5c9b90, 0x52a0980a, 0x52a0000au | acnh_res_rt_pool(k) >> 16 << 5}', install)
        self.assertIn('was[0] != 0xa8df000 || was[1] != 0x9900000', install)   # the heap size table checked before it is written
        self.assertIn('uint64_t now[2] = {0xa8df000 + grow, 0x9900000 + rt_grow}; memcpy(m->base + 0x404d658, now, 16);', install)
        grow = body(self.patches, 'static uint64_t acnh_res_grow(int k) {')
        self.assertIn('(px - base) * 64 / 5', grow)   # 12.8 bytes a pixel: 0x1950000 at 1080p, 0x2d00000 at 1440p
        self.assertIn('acnh_res_grow(k) + acnh_res_rt_pool(k) - 0x4c00000ull', self.patches)   # runtime_output_res_extra_bytes
        self.assertNotIn('ACNH_STATIC_HEAP_EXTRA_MB', self.patches)   # the disproved probe is gone

    def test_resolution_reaches_the_canvas_size(self):
        now = body(self.patches, 'uint64_t runtime_output_size_current(void) {')
        self.assertIn('acnh_res_table + 6', now)   # the canvas now: entry 3 of the copy

    def test_aspect_at_once_and_restored(self):
        row = body(self.panel, 'static TOTKSettingRow *settings_aspect_row(void) {')
        self.assertIn('runtime_aspect_set_ratio(r)', row)
        self.assertIn('runtime_front_resize_aspect(r)', row)
        self.assertIn('runtime_setting_save("graphics-aspect.txt"', row)
        self.assertIn('row.enabled=^BOOL{return !settings_window_res_on();}', row)   # greyed while the window decides
        start = body(self.panel, 'static void settings_restore_start(void) {')
        self.assertIn('else settings_aspect_restore();', start)
        self.assertIn('void runtime_front_resize_aspect(double ratio){', game_text((ACNH / 'frontend.m')))


class AcnhLiveCanvas(unittest.TestCase):
    def setUp(self):
        self.panel = game_text((ACNH / 'settings_game.h'))
        self.patches = game_text((ACNH / 'game_patches.c'))
        self.zelda = game_text((ROOT / 'games/totk/runtime/settings_game.h'))

    def test_table_copy_and_readers(self):
        install = body(self.patches, 'static int acnh_res_table_install(Module *m, int k) {')
        # the three readers' original words, checked (and re-encoded by the same encoder) before any is changed
        for site in ('{0x5c9b58, 0xb001d569, 9}', '{0x5cdcf4, 0xb001d549, 9}', '{0x1527ecc, 0xf0015a6b, 11}'):
            self.assertIn(site, install)
        self.assertIn('adrp_to(readers[i].rd, readers[i].at, 0x4076728) != a', install)
        self.assertLess(install.index('return 0; }'), install.index('memcpy(m->base + readers[i].at, w, 8);'))
        self.assertIn('copy[6] = (float)acnh_res_sizes[k][0]; copy[7] = (float)acnh_res_sizes[k][1];', install)
        self.assertIn('#define ACNH_RES_TABLE_SLOT 0x100', self.patches)   # after aspect_math.h's data slots

    def test_canvas_never_above_the_framebuffers(self):
        put = body(self.patches, 'int runtime_acnh_canvas_set(unsigned w, unsigned h, int message) {')
        self.assertIn('w < 640 || h < 360 || w > acnh_res_max_w || h > acnh_res_max_h) return 0;', put)
        self.assertIn('atomic_store((_Atomic uint64_t *)(void *)(acnh_res_table + 6), pair);', put)

    def test_start_covers_the_screen(self):
        wanted = body(self.patches, 'static int acnh_res_wanted(void) {')
        self.assertIn('"graphics-window-res.txt"', wanted)
        self.assertIn('runtime_display_max_px(&sw, &sh)', wanted)
        self.assertIn('need = sh > sw * 9.0 / 16 ? sh : sw * 9.0 / 16', wanted)
        self.assertIn('if (c > k)', wanted)   # never below the Resolution row's pick

    def test_fit_as_zelda(self):
        ours = body(self.panel, 'static int settings_window_res_fit(double pw,double ph,unsigned *w,unsigned *h){')
        zelda = body(self.zelda, 'static int settings_window_res_fit(')
        for line in ('fmin(fmax(ph,pw*9.0/16)', 'if(u<20)return 0;', '*w=u*32;*h=u*18;return 1;'):
            self.assertIn(line, ours)
        self.assertIn('u<20', zelda)
        self.assertIn('runtime_acnh_canvas_max(&mw,&mh)', ours)

    def test_half_second_after_the_window(self):
        view = body(self.panel, 'static void settings_window_res_view(void){')
        self.assertIn('500*NSEC_PER_MSEC', view)
        self.assertIn('g==settingsWindowResGen', view)
        sync = body(game_text((ACNH / 'frontend.m')), 'static void front_sync_drawable(void){')
        self.assertIn('settings_window_res_view();', sync)

    def test_metalfx_off_and_rows_greyed(self):
        apply = body(self.panel, 'static void settings_window_res_apply(void){')
        self.assertIn('mfxup_set(0);mfxup_output_set(0);', apply)
        self.assertIn('runtime_acnh_canvas_set(w,h,0)', apply)
        for start in ('static TOTKSettingRow *settings_resolution_row(void) {', 'static TOTKSettingRow *settings_aspect_row(void) {'):
            self.assertIn('row.enabled=^BOOL{return !settings_window_res_on();}', body(self.panel, start))
        effects = body(self.panel, 'static void settings_effect_rows(NSMutableArray<TOTKSettingRow *> *rows) {')
        self.assertIn('row.enabled=^BOOL{return !settings_window_res_on();}', effects)   # Picture (MetalFX)

    def test_off_restores(self):
        setter = body(self.panel, 'static void settings_window_res_set(int on){')
        off = setter[setter.index('if(on){settings_window_res_apply();return;}'):]
        for line in ('settings_aspect_restore();', 'runtime_acnh_canvas_reset();', 'settings_read_int("graphics-output.txt",&v)'):
            self.assertIn(line, off)

    def test_declared(self):
        h = game_text((ACNH / 'runtime.h'))
        for decl in ('int runtime_acnh_canvas_set(unsigned w, unsigned h, int message);', 'int runtime_acnh_canvas_max(unsigned *w, unsigned *h);',
                     'int runtime_acnh_canvas_reset(void);', 'int runtime_display_max_px(unsigned *w, unsigned *h);'):
            self.assertIn(decl, h)


class AcnhLiveCameras(unittest.TestCase):
    """2026-12-09: the window 4.88:1, the title's and the island's 3D stayed 16:9 (stretched). The aspect sites run only
    when a scene makes its views (ACNH_ASPECT_TRACE), so a new ratio is handed to the cameras already made, from the
    game's own layer list, on every change and again when the window rests."""
    def setUp(self):
        self.patches = game_text((ACNH / 'game_patches.c'))
        self.panel = game_text((ACNH / 'settings_game.h'))
        self.shared = game_text((ROOT / 'shared/runtime/aspect_patch.h'))

    def test_layers_get_the_ratio_and_dirty(self):
        told = body(self.patches, 'void runtime_aspect_changed(float a) {')
        self.assertIn('acnh_main + 0x4abdb78', told)            # agl's layer renderer, as every site reads it
        self.assertIn('acnh_main + 0x4abd858', told)            # the perspective projection's vtable
        self.assertIn('renderer + 0x20', told)
        self.assertIn('renderer + 0x28', told)
        self.assertIn('layer + 0x80', told)
        self.assertIn('pvt != vt + 0x10', told)                 # only perspective projections
        self.assertIn('(r[2] - r[0]) / (r[3] - r[1])', told)    # 0 = the layer's own viewport shape
        self.assertLess(told.index('proj + 0xb0'), told.index('atomic_store_explicit(dirty, 1, memory_order_release)'))
        self.assertIn('acnh_main = m->base;', self.patches)

    def test_called_on_change_and_at_rest(self):
        self.assertIn('#ifdef ASPECT_CHANGED_HOOK', self.shared)
        apply = body(self.shared, 'static void aspect_apply(void) {')
        self.assertIn('runtime_aspect_changed(a);', apply)
        self.assertTrue(self.patches.startswith('#include "game_patches.h"\n#define ASPECT_CHANGED_HOOK'))
        rest = body(self.panel, 'static void settings_window_res_apply(void){')
        self.assertIn('runtime_aspect_changed(runtime_aspect_now());', rest)

    def test_trace_is_off_by_default(self):
        trace = body(self.patches, 'static void acnh_aspect_trace_install(Module *m) {')
        self.assertIn('if (!e || strcmp(e, "1")) return;', trace)


if __name__ == '__main__':
    unittest.main()
