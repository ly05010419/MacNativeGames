"""Execute the production warm-up policy; no game data or Metal GPU required."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'requires macOS Foundation')
class WarmPolicyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.binary = Path(cls.tmp.name) / 'probe'
        cls.compile(NVN, cls.binary)

    @staticmethod
    def compile(include, binary):
        subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Werror', '-Wno-deprecated-declarations',
                        f'-I{include}', f'-I{NVN}', f'-I{NVN / "include"}',
                        str(ROOT / 'tests/warm_policy_probe.m'), '-framework', 'Foundation', '-o', str(binary)],
                       check=True, capture_output=True, text=True)

    def test_low_memory_list_roles(self):
        result = subprocess.run([self.binary, 'lists'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_archive_hits_are_filtered_before_loading(self):
        result = subprocess.run([self.binary, 'fill'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_resident_modes_and_kind_rows(self):
        result = subprocess.run([self.binary, 'resident'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_played_list_rows(self):   # user 2026-11-17: "行" (the saver keeps what the player used)
        result = subprocess.run([self.binary, 'played'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_saver_records_play_and_keeps_it_next_start(self):
        source = (NVN / 'nvn_mtl.m').read_text()
        record = source[source.index('static void pso_played_record(const char *line) {'):source.index('static void pso_user_record(')]
        self.assertIn('warm_resident_mode() != WARM_RESIDENT_TITLE_KINDS', record)   # the saver only
        self.assertIn('dispatch_async(q,', record)                                    # never a file write on the submit thread
        user = source[source.index('static void pso_user_record('):]
        self.assertLess(user.index('pso_played_record(line);'), user.index('if (!g_pso_shared) return;'))   # before the App-list filter
        start = source[source.index('static void warm_start(void) {'):]
        kinds = start[start.index('if (kinds && archive.count) {'):start.index('g_warm_pipelines_only = 1;')]
        self.assertIn('warm_played_rows(played, WARM_PLAYED_MAX)', kinds)
        # 2026-11-18 (user: "好 这样改吧"): kept as before, but built after the title, behind the menu; the title waits only
        # for the title list and the kinds, and the first world frame waits for the played list (mtl_warm_wait)
        self.assertIn('if (prow.count) g_warm_after_title = played;', kinds)
        self.assertNotIn('arrayByAddingObject:played', kinds)
        at = start.index('if (g_warm_after_title) {')
        after = start[at:start.index('play_base_take();', at)]
        self.assertIn('atomic_store(&g_warm_running, 1);', after)   # hle_nvn.c mtl_warm_wait waits for it before the world
        self.assertIn('warm_worker(after,', after)
        self.assertLess(start.index('while (atomic_load(&g_warm_running)) usleep(5000);'), start.index('if (g_warm_after_title) {'))

    def test_oot_mac_saves_memory_unless_switched_off(self):   # user 2026-11-16: "开启省内存模式"; night: "目标 12g"
        source = (NVN / 'nvn_mtl.m').read_text()
        mode = source[source.index('static int warm_resident_mode(void)'):source.index('static int warm_shared(void)')]
        iphone, oot, other = mode.index('#if TARGET_OS_IPHONE'), mode.index('#elif defined(GAME_OOT)'), mode.index('#else')
        # Breath of the Wild 1.9.0, its NS2 Edition and Tears of the Kingdom's on the Mac take the same switch;
        # 1.6.0 and the Switch 1 game's 1.4.3 were not measured and keep every list
        self.assertIn('#elif defined(GAME_OOT) || defined(GAME_BOTW190) || defined(GAME_BOTW2) || defined(GAME_TOTK2)\n', mode)
        self.assertIn('WARM_RESIDENT_TITLE_LOCAL', mode[iphone:oot])
        self.assertIn('#define WARM_SAVER_DEFAULT 1', (NVN / 'nvn_warm_resident.h').read_text())
        # no file: the default, on (every list kept was 12.4-13.1 GB on the user's route, the saver 10.5-11.6)
        self.assertIn('runtime_setting_word(WARM_SAVER_FILE, word, sizeof word) ? warm_saver_word(word) : WARM_SAVER_DEFAULT', mode[oot:other])
        self.assertIn('saver = WARM_SAVER_DEFAULT; }', mode[oot:other])   # an unknown word: the default too
        self.assertIn('const int fallback = saver > 0 ? WARM_RESIDENT_TITLE_KINDS : WARM_RESIDENT_ALL;', mode[oot:other])
        self.assertIn('WARM_RESIDENT_ALL', mode[other:mode.index('#endif')])
        # the Launcher writes the file the runtime reads
        sys.path.insert(0, str(ROOT))
        from tools.builder_jobs import memory_saver
        self.assertIn(f'#define WARM_SAVER_FILE "{memory_saver.FILE}"', (NVN / 'nvn_warm_resident.h').read_text())
        start = source[source.index('static void warm_start(void) {'):]
        self.assertIn('warm_resident_lists(paths, title, kinds ? nil : user, g_par_valid, warm_shared(), &archive)', start)
        self.assertLess(start.index('warm_kind_rows(app_lists)'), start.index('warm_plan(paths,'))
        kinds = start[start.index('NSMutableArray<NSString *> *app_lists'):start.index('warm_kind_rows(app_lists)')]
        self.assertIn('![p isEqualToString:user]', kinds)              # the device's lists are not App lists
        self.assertIn('![p isEqualToString:pso_shared_path()]', kinds)

    def test_reverse_controls_detect_both_regressions(self):
        source = (NVN / 'nvn_warm_policy.h').read_text()
        cases = [
            ('lists', 'BOOL resident = (valid && shared) || [path isEqualToString:title] || (valid && [path isEqualToString:user]);',
             'BOOL resident = valid ? (shared || ![path.lastPathComponent isEqualToString:@"pso_list.tsv"]) : [path isEqualToString:title];'),
            ('fill', 'if (!recheck && have(key)) ++*hits;', 'if (NO) ++*hits;'),
        ]
        for mode, before, after in cases:
            with self.subTest(mode=mode):
                self.assertEqual(source.count(before), 1)
                folder = Path(self.tmp.name) / mode
                folder.mkdir()
                (folder / 'nvn_warm_policy.h').write_text(source.replace(before, after))
                binary = folder / 'probe'
                self.compile(folder, binary)
                result = subprocess.run([binary, mode], capture_output=True, text=True)
                self.assertEqual(result.returncode, 1, 'regression was not detected: ' + result.stdout)
                self.assertIn('FAIL:', result.stderr)

    def test_runtime_filters_before_multithreaded_preload_and_waits(self):
        source = (NVN / 'nvn_mtl.m').read_text()
        fill = source[source.index('static void warm_fill_archive('):source.index('static void offline_depth_mode(')]
        self.assertLess(fill.index('block = warm_fill_pending('), fill.index('warm_load_rows(block, dict)'))
        self.assertIn('at + processed', fill)  # filtered rows still advance startup progress
        start = source[source.index('static void warm_start(void) {'):]
        self.assertIn('warm_resident_lists(paths, title, kinds ? nil : user, g_par_valid, warm_shared(), &archive)', start)
        self.assertIn('g_par_fill_lists = archive ?: @[]', start)
        self.assertLess(start.index('dispatch_semaphore_wait(d, DISPATCH_TIME_FOREVER)'), start.index('runtime_warm_title()'))


if __name__ == '__main__':
    unittest.main()
