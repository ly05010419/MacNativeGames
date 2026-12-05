"""The 金手指 and 角色替换 pages (user 2026-12-04) and the cheat engine behind the first (games/totk/runtime/cheats.c,
with PR #22's interpreter cheat_vm.c): what each part promises, checked in the source. The interpreter's own behaviour
is its probe (make -C games/totk probe-cheat-vm), the rewrite record's tests/test_rewritten_words.py."""
import re
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PANEL = ROOT/'shared/runtime/settings_panel.h'
CHEATS = ROOT/'games/totk/runtime/cheats.c'
MAKEFILE = ROOT/'games/totk/Makefile'


class EveryPageIsRegistered(unittest.TestCase):
    """A page in the enum has its tab name, its 'present' answer and its place in self.pages: a page missing one of
    them moves every later tab onto the wrong page."""

    def setUp(self):
        self.panel = PANEL.read_text()
        enum = re.search(r'enum \{ (SETTINGS_PAGE_DISPLAY[^}]*) \};', self.panel).group(1)
        self.pages = [p.strip() for p in enum.split(',') if p.strip() != 'SETTINGS_PAGES']

    def test_one_tab_name_per_page(self):
        names = re.search(r'pageNames=@\[(.*?)\];', self.panel).group(1)
        count = len(re.findall(r'settings_text\(|@"VR"', names))
        self.assertEqual(count, len(self.pages))

    def test_optional_pages_answer_present(self):
        for page, flag in (('SETTINGS_PAGE_CHEATS', 'SETTINGS_HAS_CHEATS'), ('SETTINGS_PAGE_CHARACTERS', 'SETTINGS_HAS_CHARACTERS')):
            self.assertIn(f'case {page}:return {flag};', self.panel)
            self.assertIn(f'#ifndef {flag}\n#define {flag} 0\n#endif', self.panel)   # off for every other game

    def test_pages_keep_their_place(self):
        """Each page from 着色器贡献 on adds a view or a placeholder, in enum order."""
        body = self.panel[self.panel.index('NSView *bindings=drawings?'):self.panel.index(' self.pages=pages;')]
        order = [m.group(1) for m in re.finditer(r'#if (SETTINGS_HAS_\w+)', body)]
        self.assertEqual(order, ['SETTINGS_HAS_CONTRIB', 'SETTINGS_HAS_BOARD', 'SETTINGS_HAS_SHOTS', 'SETTINGS_HAS_CHEATS',
                                 'SETTINGS_HAS_CHARACTERS', 'SETTINGS_HAS_MODELS', 'SETTINGS_HAS_OCARINA', 'SETTINGS_HAS_CLARITY', 'SETTINGS_HAS_BLUEPRINTS',
                                 'SETTINGS_HAS_VR'])
        self.assertEqual(self.pages[self.pages.index('SETTINGS_PAGE_CONTRIB'):],
                         ['SETTINGS_PAGE_CONTRIB', 'SETTINGS_PAGE_BOARD', 'SETTINGS_PAGE_SHOTS', 'SETTINGS_PAGE_CHEATS',
                          'SETTINGS_PAGE_CHARACTERS', 'SETTINGS_PAGE_MODELS', 'SETTINGS_PAGE_OCARINA', 'SETTINGS_PAGE_CLARITY', 'SETTINGS_PAGE_BLUEPRINTS',
                          'SETTINGS_PAGE_VR'])

    def test_refreshed_and_reachable_by_a_controller(self):
        for name in ('Cheats', 'Characters'):
            self.assertEqual(self.panel.count(f'[self refresh{name}Page]'), 2)   # on showing the page and on the tick
            self.assertIn(f'[self {name.lower()}PageTargets]', self.panel)


class TheTwoZeldaGames(unittest.TestCase):
    """Tears of the Kingdom (user 2026-12-04) and Breath of the Wild 1.6.0 / 1.9.0 (user 2026-12-05: "旷野 也是同样要求"):
    the two games of this runtime that run their own main (Bananza and Pokopia, GAME_NS2, have no cheat engine)."""
    GAME = ROOT/'games/totk/runtime/settings_game.h'

    def block(self, opening):
        game = self.GAME.read_text()
        block = game[game.index(opening):]
        return block[:block.index('#endif\n#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190)')]

    def test_pages_for_both_games(self):
        totk = self.block('#if defined(GAME_TOTK)\n/* Tears of the Kingdom: the 金手指 page')
        totk, botw = totk.split('#elif defined(GAME_BOTW)')
        for part in (totk, botw):
            for flag in ('SETTINGS_HAS_CHEATS 1', 'SETTINGS_HAS_CHARACTERS 1', 'SETTINGS_GAMEBANANA_GAME '):
                self.assertIn(flag, part)
        self.assertIn('SETTINGS_GAMEBANANA_GAME 6386', botw)              # the Switch game (5866 is Wii U)
        for other in ROOT.glob('games/*/runtime/settings_game.h'):
            if other.parent.parent.name != 'totk':
                self.assertNotIn('SETTINGS_HAS_CHEATS', other.read_text(), other)

    def test_the_download_names_the_build(self):
        """One source per binary: the build id once, every other % doubled; Breath of the Wild's name the binary's version."""
        sources = re.findall(r'#define SETTINGS_CHEATS_SOURCE "([^"]+)"', self.GAME.read_text())
        self.assertEqual(len(sources), 3)                              # Tears of the Kingdom, BotW 1.9.0, BotW 1.6.0
        for source in sources:
            self.assertEqual(source.count('%s'), 1)
            self.assertEqual(len(re.findall(r'%(?!%|s)', source.replace('%%', ''))), 0)
        self.assertIn('v1.9.0_', sources[1])
        self.assertIn('v1.6.0_', sources[2])

    def test_built_into_the_zelda_binaries_only(self):
        lines = [l for l in MAKEFILE.read_text().splitlines() if l.startswith('\txcrun clang') and 'runtime/loader.c' in l]
        with_cheats = [l for l in lines if 'runtime/cheats.c runtime/cheat_vm.c' in l]
        self.assertEqual(len(with_cheats), 5)                          # 1.0.0 / 1.2.1 / 1.4.3, BotW 1.6.0 / 1.9.0
        self.assertEqual(sum('GAME_BOTW=1' in l for l in with_cheats), 2)
        self.assertTrue(all('GAME_NS2' not in l for l in with_cheats))

    def test_the_rewrite_record_for_both(self):
        build = (ROOT/'build_app.py').read_text()
        self.assertIn("if game not in ('totk', 'botw'):", build[build.index('def write_rewritten_words('):])

    def test_no_pop_up_menu_on_the_pages(self):
        """A pop-up menu runs its own loop on the main thread: the window's close waited for a mouse pick (2026-12-05,
        Breath of the Wild, a mod with two files), and a controller cannot pick. A mod's files are buttons on the page."""
        for name in ('cheat_tab.h', 'character_tab.h'):
            src = (ROOT/'shared/runtime'/name).read_text()
            self.assertNotIn('popUpMenu', src, name)
            self.assertNotIn('runModal', src, name)
        page = (ROOT/'shared/runtime/character_tab.h').read_text()
        self.assertIn('if(self.choice)return [self.choiceButtons copy];', page)   # the files are what a controller reaches

    def test_shared_pages_are_links(self):
        for name in ('cheat_tab.h', 'character_tab.h'):
            link = ROOT/'games/totk/runtime'/name
            self.assertTrue(link.is_symlink())
            self.assertEqual(link.resolve(), (ROOT/'shared/runtime'/name).resolve())


class TheEngine(unittest.TestCase):
    def setUp(self):
        self.src = CHEATS.read_text()

    def test_mac_only(self):
        """An iPhone's code is a signed file's shared pages: no cheat may write it (loader.c)."""
        self.assertIn('#if !TARGET_OS_IPHONE', self.src.split('\n#include "runtime.h"')[0])
        loader = (ROOT/'games/totk/runtime/loader.c').read_text()
        self.assertEqual(loader.count('#if (defined(GAME_TOTK) || defined(GAME_BOTW)) && !TARGET_OS_IPHONE'), 2)

    def test_the_runtime_patches_are_seen_around_them(self):
        loader = (ROOT/'games/totk/runtime/loader.c').read_text()
        self.assertIn('runtime_cheats_snapshot(&modules[i]);runtime_game_patches(&modules[i]);if(!strcmp(argv[2],"boot"))runtime_cheats_patched(&modules[i]);', loader)

    def test_main_code_written_only_through_the_checked_writer(self):
        """Every write into main below its data goes through ro_write: the app's own words refused, the bytes logged to
        be put back, the instruction cache cleared."""
        self.assertEqual(self.src.count('memcpy(main_alias + '), 2)          # ro_write and restore
        ro = self.src[self.src.index('static int ro_write('):self.src.index('static int guest_write(')]
        for step in ('is_owned(w)', 'log_write(', 'sys_icache_invalidate('):
            self.assertIn(step, ro)
        self.assertIn('return ro_write(a - lo, in, n);', self.src)

    def test_guest_memory_bounded(self):
        """Reads and writes only into main, the heap and the alias region, through calls that fail instead of crashing."""
        self.assertIn('vm_read_overwrite(', self.src)
        self.assertIn('vm_write(', self.src)
        self.assertNotIn('*(uint64_t *)(uintptr_t)a', self.src)

    def test_headings_are_sections_that_do_nothing(self):
        """1.4.3's file opens and closes each group with "[Link]" / 20000000: a heading, never a switch."""
        self.assertIn('if (c->w[i] >> 28 != 2) return 0;', self.src)
        self.assertIn('if (heading(&cheats[k])) { atomic_fetch_or(&state[k], CHEAT_TITLE); continue; }', self.src)

    def test_only_the_apps_own_code_refuses_for_good(self):
        """A write outside the game's memory (a pointer the game has not set yet) is tried again; a write into code the
        app rewrote switches the cheat off for good."""
        run = self.src[self.src.index('static void run_all('):self.src.index('static void *cheat_thread(')]
        self.assertLess(run.index('if (!refused_now) {'), run.index('switch_off(k); atomic_fetch_or(&state[k], CHEAT_REFUSED)'))

    def test_scripts_switch_cheats_through_the_input_file(self):
        shared = (ROOT/'shared/runtime/input_file.h').read_text()
        self.assertIn('sscanf(line, "cheat %u %u %n"', shared)
        call = shared[shared.index('sscanf(line, "cheat %u %u %n"'):]
        self.assertLess(call.index('#if (defined(GAME_TOTK) || defined(GAME_BOTW)) && !TARGET_OS_IPHONE'), call.index('runtime_cheats_set('))   # every other game: none
        self.assertNotIn('__attribute__((weak)) int runtime_cheats_set', shared)   # a definition here clashes with the probes' stubs

    def test_an_express_update_writes_the_build_id_too(self):
        """An app packed before main.build-id existed (c48f10a8) has none: the cheats would be off without a word. The
        express update writes it with the rewrite record, and the engine says why it is off."""
        update = (ROOT/'update_runtime.py').read_text()
        self.assertLess(update.index('build_app.write_main_build_id(retail_main'), update.index('build_app.write_rewritten_words(retail_main'))
        self.assertIn('[cheats] off: no extracted/%s/exefs/main.build-id', self.src)

    def test_the_runtimes_veneers_leave_mains_padding_to_the_cheats(self):
        """1.4.3's runtime veneers sit in the patch area's tail, not in main's text padding (main+0x2bb9c00..0x2bba000),
        the code cave the cheat files use: there, "Inf. Health" and three more were refused (run r2, 2026-12-04)."""
        pad = (ROOT/'games/totk/runtime/text_padding_v143.h').read_text()
        self.assertIn('#define PAD_V143_BASE(m) (((((m)->file_size + 0x3fff) & ~0x3fffULL) - PAD_V143_VR_TOP - PAD_V143_SIZE))', pad)
        for name in ('game_patches_v143.c', 'prompt_cache_v143.h'):
            text = (ROOT/'games/totk/runtime'/name).read_text()
            self.assertNotRegex(text, r'text_end\s*\+\s*15\)\s*&\s*~15ULL\)\s*\+\s*PAD_V143_', name)
            self.assertIn('PAD_V143_BASE(m)', text, name)
        self.assertNotIn('m->ro_off) runtime_fail("prompt cache', (ROOT/'games/totk/runtime/prompt_cache_v143.h').read_text())
        self.assertIn('main_size = m->key_off;', self.src)   # cheats reach the game's image, never the runtime's veneers

    def test_profile_copied_before_the_first_cheat(self):
        self.assertIn('-before-cheats', self.src)
        self.assertIn('runtime_fs_save_busy()', self.src)


@unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
class ChineseNames(unittest.TestCase):
    """The 金手指 page's Chinese names (user 2026-12-04: "支持中文吗？"): found by the build id and the name without its
    number, none for another build or an unknown name; every row's name is one of the table's only once."""
    def test_lookup(self):
        import tempfile
        src = r'''
#include <stdio.h>
#include "cheat_names_zh.h"
int main(void) {
    const char *b = "277178B7DBA1B6D4";
    int ok = cheat_name_zh(b, "\xE2\x84\x96 1. Inf. Health") && !strcmp(cheat_name_zh(b, "\xE2\x84\x96 1. Inf. Health"), "无限血量")
          && !strcmp(cheat_name_zh(b, "\xE2\x84\x96" "17. Hold (X) Moon Jump"), "按住 X 一直往上跳")
          && !strcmp(cheat_name_zh(b, "Combat"), "战斗")
          && !cheat_name_zh("9B4E43650501A4D4", "\xE2\x84\x96 1. Inf. Health")
          && !cheat_name_zh(b, "Something new");
    puts(ok ? "pass" : "fail");
    return !ok;
}
'''
        with tempfile.TemporaryDirectory() as d:
            c = Path(d)/'t.c'; c.write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT/'games/totk/runtime'), str(c), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(run.stdout.strip(), 'pass')

    def test_rows_unique(self):
        rows = re.findall(r'\{V143, "((?:[^"\\]|\\.)*)", "', (ROOT/'games/totk/runtime/cheat_names_zh.h').read_text())
        self.assertGreater(len(rows), 70)
        self.assertEqual(len(rows), len(set(rows)))

    def test_the_page_uses_them(self):
        page = (ROOT/'shared/runtime/cheat_tab.h').read_text()
        self.assertIn('runtime_cheats_name_zh(i)', page)
        self.assertIn('cheat_tab_chinese()&&zhName', page)


class CharactersPage(unittest.TestCase):
    def test_lists_only_what_gamebanana_shows_by_default(self):
        """No adult content (user 2026-12-04: "去掉 成人 内容"): only what GameBanana shows by default ("show"), with no
        content rating, no NSFW word in its name, not obsolete. The Models list's top 60 had 7 rated ones (2026-12-04)."""
        page = (ROOT/'shared/runtime/character_tab.h').read_text()
        self.assertIn('&&character_tab_shown(r))[p.records addObject:r];', page)
        shown = page[page.index('static BOOL character_tab_shown(NSDictionary *r) {'):]
        shown = shown[:shown.index('\n}\n')]
        for need in ('r[@"_sInitialVisibility"]', 'r[@"_bHasContentRatings"]', 'r[@"_bIsObsolete"]', '![seen isEqualToString:@"show"]',
                     'if([rated isKindOfClass:NSNumber.class]&&[rated boolValue])return NO;', '@"nsfw"', '@"nude"'):
            self.assertIn(need, shown)


    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_a_download_unlike_gamebanana_is_not_installed(self):
        """A cut-off or damaged download is not handed to the mod tool: character_tab_unlike (taken from the page as it is)
        against GameBanana's size and MD5. 2026-12-04: a 160.5 MB file stopped at 148.8 MB still looked like a zip."""
        import tempfile
        page = (ROOT/'shared/runtime/character_tab.h').read_text()
        fn = page[page.index('static NSString *character_tab_unlike(NSString *path,NSDictionary *file) {'):]
        fn = fn[:fn.index('\n}\n') + 3]
        src = '#import <Foundation/Foundation.h>\n#include <CommonCrypto/CommonDigest.h>\n' + fn + r'''
int main(int argc, char **argv) {
    NSString *path = @(argv[1]);
    [@"hello world" writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    NSString *good = character_tab_unlike(path, @{@"_nFilesize": @11, @"_sMd5Checksum": @"5EB63BBBE01EEED093CB22BB8F5ACDC3"});
    NSString *cut = character_tab_unlike(path, @{@"_nFilesize": @12, @"_sMd5Checksum": @"5eb63bbbe01eeed093cb22bb8f5acdc3"});
    NSString *bad = character_tab_unlike(path, @{@"_nFilesize": @11, @"_sMd5Checksum": @"00000000000000000000000000000000"});
    NSString *bare = character_tab_unlike(path, @{});
    NSString *none = character_tab_unlike(@"/nonexistent/x", @{});
    printf("%s|%s|%s|%s|%s\n", good ? good.UTF8String : "-", cut ? cut.UTF8String : "-", bad ? bad.UTF8String : "-",
           bare ? bare.UTF8String : "-", none ? none.UTF8String : "-");
    (void)argc; return 0;
}
'''
        with tempfile.TemporaryDirectory() as d:
            m = Path(d)/'t.m'; m.write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-framework', 'Foundation', str(m), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t'), str(Path(d)/'f.zip')], capture_output=True, text=True)
            self.assertEqual(run.stdout.strip(), '-|0.0 / 0.0 MB|MD5|-|?')
        self.assertIn('NSString *wrong=character_tab_unlike(location.path,file);', page)
        self.assertIn('if(wrong){[fm removeItemAtURL:location error:NULL];', page)


def c_literals(text):
    """The C string a run of adjacent literals ("a" "b", across lines) makes."""
    return ''.join(bytes(m, 'utf-8').decode('unicode_escape') for m in re.findall(r'"((?:[^"\\]|\\.)*)"', text))


@unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
class RestartIntoTheSave(unittest.TestCase):
    """重启游戏 goes back into the newest save (user 2026-12-04 chose "1" over swapping mods in a running game): the script
    writes the one-load marker only when the apply worked and opens the app either way; the launcher hands the marker to
    runtime_autoload_marker, which removes it and loads only when it is fresh; the page says how the apply went."""

    def test_the_marker_loads_once_and_only_fresh(self):
        import os, tempfile, time
        src = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <utime.h>
#include <unistd.h>
#include "autoload.h"
void runtime_input_key_synthetic(unsigned code, int down) { (void)code; (void)down; }
uint64_t runtime_now_ns(void) { return 0; }
_Noreturn void runtime_fail(const char *m) { fprintf(stderr, "fail %s\n", m); exit(9); }
int runtime_app_mode(void) { return 1; }
static int there(const char *p) { return access(p, F_OK) == 0; }
int main(int argc, char **argv) {
    const char *p = argv[1]; (void)argc;
    FILE *f = fopen(p, "w"); fclose(f);
    struct utimbuf old = { time(NULL) - 3600, time(NULL) - 3600 }; utime(p, &old);
    int stale = runtime_autoload_marker(p), stale_gone = !there(p);
    int missing = runtime_autoload_marker(p);
    f = fopen(p, "w"); fclose(f);
    int fresh = runtime_autoload_marker(p), fresh_gone = !there(p);
    f = fopen(p, "w"); fclose(f);
    int again = runtime_autoload_marker(p);          /* one load a run */
    printf("%d %d %d %d %d %d\n", stale, stale_gone, missing, fresh, fresh_gone, again);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as d:
            c = Path(d)/'t.c'; c.write_text(src)
            rt = ROOT/'games/totk/runtime'
            build = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(rt), str(c), str(rt/'autoload.c'), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t'), str(Path(d)/'autoload-once')], capture_output=True, text=True, env={k: v for k, v in os.environ.items() if k != 'TOTK_INPUT_SCRIPT'})
            self.assertEqual(run.stdout.split(), ['0', '1', '0', '1', '1', '0'], run.stderr)
        launcher = (ROOT/'games/totk/app/launcher.m').read_text()
        self.assertIn('runtime_autoload_marker([profile.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"autoload-once"].fileSystemRepresentation);', launcher)
        self.assertLess(launcher.index('unsetenv("TOTK_AUTOLOAD");'), launcher.index('runtime_autoload_marker('))

    def test_the_script_marks_only_a_good_apply(self):
        import os, stat, tempfile
        page = (ROOT/'shared/runtime/character_tab.h').read_text()
        macro = page[page.index('#define CHARACTER_TAB_RESTART'):]
        script = c_literals(macro[:macro.index('\n\n')])
        self.assertIn('task.arguments=@[@"-c",@CHARACTER_TAB_RESTART,@"mng-apply-mods",', page)
        self.assertIn('[data stringByAppendingPathComponent:@"autoload-once"],@"/usr/bin/open",@(getenv("TOTK_PROFILE_DIR"))];', page)
        for ok in (True, False):
            with tempfile.TemporaryDirectory() as d:
                d = Path(d)
                py = d/'py'
                py.write_text('#!/bin/sh\nif [ "$1" = "-B" ]; then echo \'{"ok": true, "result": {"ok": %s, "message": "m"}}\'; exit 0; fi\nexec /usr/bin/python3 "$@"\n'
                              % ('true' if ok else 'false'))
                opener = d/'open'
                opener.write_text('#!/bin/sh\necho "$@" > "$(dirname "$0")/opened"\n')
                for f in (py, opener):
                    f.chmod(f.stat().st_mode | stat.S_IXUSR)
                dead = subprocess.Popen(['/usr/bin/true']); dead.wait()
                run = subprocess.run(['/bin/sh', '-c', script, 'mng-apply-mods', str(dead.pid), str(py), '/Apps/Game.app',
                                      str(d/'apply.log'), str(d/'autoload-once'), str(opener), '/Data/profile'], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertEqual((d/'opened').read_text().strip(), '--env TOTK_PROFILE_DIR=/Data/profile /Apps/Game.app')
                self.assertEqual((d/'autoload-once').exists(), ok)
                self.assertIn('"message": "m"', (d/'apply.log').read_text())

    def test_the_page_says_how_the_apply_went(self):
        import json, tempfile
        page = (ROOT/'shared/runtime/character_tab.h').read_text()
        fn = page[page.index('static NSString *character_tab_last_apply(NSString *data) {'):]
        fn = fn[:fn.index('\n}\n') + 3]
        src = ('#import <Foundation/Foundation.h>\n'
               'static NSString *settings_text(const char *zh, const char *en) { (void)en; return @(zh); }\n' + fn + r"""
int main(int argc, char **argv) {
    (void)argc; NSString *data = @(argv[1]);
    NSString *a = character_tab_last_apply(data);
    printf("%s\n", a ? a.UTF8String : "-");
    return 0;
}
""")
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d/'t.m').write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-framework', 'Foundation', str(d/'t.m'), '-o', str(d/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            data = d/'data'; (data/'mod-downloads').mkdir(parents=True)
            said = lambda: subprocess.run([str(d/'t'), str(data)], capture_output=True, text=True).stdout.strip()
            self.assertEqual(said(), '-')
            (data/'mod-downloads/apply.log').write_text(json.dumps({'ok': True, 'result': {'ok': True, 'message': '模组已正确应用。'}}))
            self.assertEqual(said(), '模组已应用')
            self.assertEqual(said(), '-')                                     # once
            self.assertTrue((data/'mod-downloads/apply-shown.log').is_file())
            (data/'mod-downloads/apply.log').write_text(json.dumps({'ok': True, 'result': {'ok': False, 'message': '两个模组替换同一个文件'}}))
            self.assertEqual(said(), '上次应用模组没有成功：两个模组替换同一个文件')
            (data/'mod-downloads/apply.log').write_text('Traceback (most recent call last):\nModuleNotFoundError: x')
            self.assertIn('上次应用模组没有成功：Traceback', said())


@unittest.skipUnless(sys.platform == 'darwin', 'the probe is built with Xcode')
class Interpreter(unittest.TestCase):
    def test_probe(self):
        out = subprocess.run(['make', '-s', '-C', str(ROOT/'games/totk'), 'probe-cheat-vm'], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn('"status":"pass"', out.stdout)


if __name__ == '__main__':
    unittest.main()
