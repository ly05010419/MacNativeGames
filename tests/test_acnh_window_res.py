"""Animal Crossing's 自适应窗口分辨率 (user 2026-12-09: "想塞尔达 一样 添加 自适应分辨率"), as Tears of the Kingdom's
(tests/test_window_res.py) and Ocarina of Time's (tests/test_oot_window_res.py).

Part 1, the shape: on, the camera takes the window's shape through 3.0.3's three aspect sites (the step the phone always
uses, ASPECT_STEP_FIT), so there are no bars; the drawable's size reaches the aspect code on the Mac too; a start with it on
asks for that step before the guest has loaded main, and the stubs take it when they go in; off is the game's 16:9 again
(or TOTK_ASPECT's ratio). graphics-window-res.txt keeps it."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ACNH = ROOT / 'games/acnh/runtime'


def body(text, start):
    part = text[text.index(start):]
    return part[:part.index('\n}\n')]


class AcnhWindowRes(unittest.TestCase):
    def setUp(self):
        self.panel = (ACNH / 'settings_game.h').read_text()
        self.aspect = (ACNH / 'aspect_patch.h').read_text()

    def test_row_on_the_display_page(self):
        rows = body(self.panel, 'static NSArray<TOTKSettingRow *> *settings_rows(void) {')
        display = rows[:rows.index('NSUInteger display=rows.count;')]
        self.assertIn('settings_window_res_row()', display)
        row = body(self.panel, 'static TOTKSettingRow *settings_window_res_row(void) {')
        self.assertIn('settings_text("自适应窗口分辨率","Resolution follows the window")', row)
        self.assertIn('runtime_setting_save("graphics-window-res.txt",v?"on":"off"', row)
        self.assertIn('getenv("TOTK_ASPECT")', row)   # the environment decides first, as the other rows

    def test_start_with_it_on(self):
        start = body(self.panel, 'static void settings_restore_start(void) {')
        self.assertIn('runtime_setting_word("graphics-window-res.txt",word,sizeof word)&&!strncmp(word,"on",2)', start)
        self.assertIn('runtime_aspect_fit(1)', start)

    def test_the_window_drives_the_shape(self):
        front = (ACNH / 'frontend.m').read_text()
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
        self.assertIn('int runtime_aspect_fit(int on);', (ACNH / 'runtime.h').read_text())


class AcnhResolutionRows(unittest.TestCase):
    """The other display rows (user 2026-12-09: "其他 分辨率 设置 也加上"): 分辨率, one entry of the game's own resolution
    table set at the start (the next launch), and 画面比例, at once, the window taking the shape."""
    def setUp(self):
        self.panel = (ACNH / 'settings_game.h').read_text()
        self.patches = (ACNH / 'game_patches.c').read_text()

    def test_rows_on_the_display_page(self):
        rows = body(self.panel, 'static NSArray<TOTKSettingRow *> *settings_rows(void) {')
        display = rows[:rows.index('NSUInteger display=rows.count;')]
        for row in ('settings_resolution_row()', 'settings_window_res_row()', 'settings_aspect_row()'):
            self.assertIn(row, display)

    def test_resolution_is_the_games_table(self):
        install = body(self.patches, 'static void acnh_resolution_install(Module *m) {')
        # every site checked to be the original before any is written
        self.assertLess(install.index('if (got != sites[i].was)'), install.index('memcpy(m->base + sites[i].at, &sites[i].now, 4);'))
        for at in ('0x5c9b78', '0x5c9b7c', '0x5cdd14', '0x5cdd18', '0x5cdcc0', '0x5cdcc4', '0x31cee58', '0x31cee60', '0x31cee98', '0x31cee9c', '0x1527ec0'):
            self.assertIn(at, install)
        self.assertIn('{960, 540}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}', self.patches)
        wanted = body(self.patches, 'static int acnh_res_wanted(void) {')
        self.assertLess(wanted.index('getenv("ACNH_RESOLUTION")'), wanted.index('"graphics-resolution.txt"'))   # the environment first
        row = body(self.panel, 'static TOTKSettingRow *settings_resolution_row(void) {')
        self.assertIn('（下次启动生效）', row)
        self.assertIn('settings_save_int("graphics-resolution.txt",v,"resolution")', row)

    def test_floating_test_window(self):
        # A covered window presents nothing (macOS stops its display link): test scripts float it, as Zelda's front end does.
        front = (ROOT / 'games/acnh/runtime/frontend.m').read_text()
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
        self.assertIn('acnh_res_sizes[acnh_res_entry][1] << 32 | acnh_res_sizes[acnh_res_entry][0]', self.patches)

    def test_aspect_at_once_and_restored(self):
        row = body(self.panel, 'static TOTKSettingRow *settings_aspect_row(void) {')
        self.assertIn('runtime_aspect_set_ratio(r)', row)
        self.assertIn('runtime_front_resize_aspect(r)', row)
        self.assertIn('runtime_setting_save("graphics-aspect.txt"', row)
        self.assertIn('row.enabled=^BOOL{return !settings_window_res_on();}', row)   # greyed while the window decides
        start = body(self.panel, 'static void settings_restore_start(void) {')
        self.assertIn('else settings_aspect_restore();', start)
        self.assertIn('void runtime_front_resize_aspect(double ratio){', (ACNH / 'frontend.m').read_text())


if __name__ == '__main__':
    unittest.main()
