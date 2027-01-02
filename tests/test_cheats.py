"""The 金手指 and 角色替换 pages (user 2026-12-04) and the cheat engine behind the first (games/totk/runtime/cheats.c,
with PR #22's interpreter cheat_vm.c): what each part promises, checked in the source. The interpreter's own behaviour
is its probe (make -C games/totk probe-cheat-vm), the rewrite record's tests/test_rewritten_words.py."""
import re
import subprocess
import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]
PANEL = ROOT/'shared/runtime/settings_panel.h'
CHEATS = ROOT/'games/totk/runtime/cheats.c'
MAKEFILE = ROOT/'games/totk/Makefile'


class EveryPageIsRegistered(unittest.TestCase):
    """A page in the enum has its tab name, its 'present' answer and its place in self.pages: a page missing one of
    them moves every later tab onto the wrong page."""

    def setUp(self):
        self.panel = game_text(PANEL)
        enum = re.search(r'enum \{ (SETTINGS_PAGE_DISPLAY[^}]*) \};', self.panel).group(1)
        self.pages = [p.strip() for p in enum.split(',') if p.strip() != 'SETTINGS_PAGES']

    def test_one_tab_name_per_page(self):
        names = re.search(r'pageNames=@\[(.*?)\];', self.panel).group(1)
        count = len(re.findall(r'settings_text\(|@"VR"', names))
        self.assertEqual(count, len(self.pages))

    def test_optional_pages_answer_present(self):
        for page, flag in (('SETTINGS_PAGE_CHEATS', 'SETTINGS_HAS_CHEATS'), ('SETTINGS_PAGE_CHARACTERS', 'SETTINGS_HAS_CHARACTERS')):
            self.assertIn(f'#ifndef {flag}\n#define {flag} 0\n#endif', self.panel)   # off for every other game
        self.assertIn('case SETTINGS_PAGE_CHEATS:return SETTINGS_HAS_CHEATS;', self.panel)

    def test_the_character_tab_is_hidden(self):
        """User 2026-12-06: "先 隐藏 角色替换 tab吧 太难用了": the page is made and tested, not among the tabs, in both
        games; SETTINGS_SHOW_CHARACTERS 1 shows it again."""
        self.assertIn('case SETTINGS_PAGE_CHARACTERS:return SETTINGS_HAS_CHARACTERS&&SETTINGS_SHOW_CHARACTERS;', self.panel)
        self.assertRegex(self.panel, r'#ifndef SETTINGS_SHOW_CHARACTERS\n/\*[^*]*?\*/\n#define SETTINGS_SHOW_CHARACTERS 0\n#endif')
        self.assertNotIn('SETTINGS_SHOW_CHARACTERS', game_text((ROOT/'games/totk/runtime/settings_game.h')))

    def test_pages_keep_their_place(self):
        """Each page from 着色器贡献 on adds a view or a placeholder, in enum order."""
        body = self.panel[self.panel.index('NSView *bindings=drawings?'):self.panel.index(' self.pages=pages;')]
        order = [m.group(1) for m in re.finditer(r'#if (SETTINGS_HAS_\w+)', body)]
        self.assertEqual(order, ['SETTINGS_HAS_CONTRIB', 'SETTINGS_HAS_BOARD', 'SETTINGS_HAS_SHOTS', 'SETTINGS_HAS_CHEATS',
                                 'SETTINGS_HAS_CHARACTERS', 'SETTINGS_HAS_MODELS', 'SETTINGS_HAS_OCARINA', 'SETTINGS_HAS_CLARITY', 'SETTINGS_HAS_BLUEPRINTS',
                                 'SETTINGS_HAS_TRAVEL', 'SETTINGS_HAS_MMD', 'SETTINGS_HAS_VR'])
        self.assertEqual(self.pages[self.pages.index('SETTINGS_PAGE_CONTRIB'):],
                         ['SETTINGS_PAGE_CONTRIB', 'SETTINGS_PAGE_BOARD', 'SETTINGS_PAGE_SHOTS', 'SETTINGS_PAGE_CHEATS',
                          'SETTINGS_PAGE_CHARACTERS', 'SETTINGS_PAGE_MODELS', 'SETTINGS_PAGE_OCARINA', 'SETTINGS_PAGE_CLARITY', 'SETTINGS_PAGE_BLUEPRINTS',
                          'SETTINGS_PAGE_TRAVEL', 'SETTINGS_PAGE_MMD', 'SETTINGS_PAGE_VR'])

    def test_refreshed_and_reachable_by_a_controller(self):
        for name in ('Cheats', 'Characters'):
            self.assertEqual(self.panel.count(f'[self refresh{name}Page]'), 2)   # on showing the page and on the tick
            self.assertIn(f'[self {name.lower()}PageTargets]', self.panel)


class TheTwoZeldaGames(unittest.TestCase):
    """Tears of the Kingdom (user 2026-12-04) and Breath of the Wild 1.6.0 / 1.9.0 (user 2026-12-05: "旷野 也是同样要求"):
    the two games of this runtime that run their own main (Bananza and Pokopia, GAME_NS2, have no cheat engine)."""
    GAME = ROOT/'games/totk/runtime/settings_game.h'

    def block(self, opening):
        game = game_text(self.GAME)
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
            if other.parent.parent.name not in ('totk', 'oot'):
                self.assertNotIn('SETTINGS_HAS_CHEATS', game_text(other), other)
        self.assertIn('#define SETTINGS_HAS_CHEATS 1', game_text(ROOT/'games/oot/runtime/settings_game.h'))

    def test_the_download_names_the_build(self):
        """One source per binary: the build id once, every other % doubled; Breath of the Wild's name the binary's version."""
        sources = re.findall(r'#define SETTINGS_CHEATS_SOURCE "([^"]+)"', game_text(self.GAME))
        self.assertEqual(len(sources), 5)                              # Tears of the Kingdom, BotW 1.9.0, BotW 1.6.0, TotK NS2, BotW NS2
        for source in sources:
            self.assertEqual(source.count('%s'), 1)
            self.assertEqual(len(re.findall(r'%(?!%|s)', source.replace('%%', ''))), 0)
        self.assertIn('v1.9.0_', sources[1])
        self.assertIn('v1.6.0_', sources[2])
        self.assertEqual(sources[3], sources[0])   # the TotK NS2 Edition asks the same collection for its own build
        self.assertEqual(sources[4], sources[1])   # the BotW NS2 Edition asks the same collection as 1.9.0 for its own build

    def test_built_into_the_zelda_binaries_only(self):
        lines = [l for l in game_text(MAKEFILE).splitlines() if l.startswith('\txcrun clang') and '$(RUNTIME_SRC)' in l]
        with_cheats = [l for l in lines if 'runtime/cheats.c runtime/cheat_vm.c' in l]
        self.assertEqual(len(lines), 10)                               # every program of games/totk/Makefile
        self.assertRegex(game_text(MAKEFILE), r'(?m)^SOME_PROGRAMS := .*\bcheats\.c cheat_vm\.c\b')   # not in $(RUNTIME_SRC): only where named
        self.assertEqual(len(with_cheats), 7)                          # 1.0.0 / 1.2.1 / 1.4.3, BotW 1.6.0 / 1.9.0, TotK NS2, BotW NS2
        self.assertEqual(sum('GAME_BOTW=1' in l for l in with_cheats), 2)
        ns2 = [l for l in with_cheats if 'GAME_NS2' in l]
        self.assertEqual(len(ns2), 2)                                  # of the Switch 2 games only the two Zelda Editions (no Bananza, Pokopia, Splatoon)
        self.assertTrue(any('-DGAME_TOTK2=1' in l for l in ns2))
        self.assertTrue(any('-DGAME_BOTW2=1' in l for l in ns2))

    def test_the_rewrite_record_for_both(self):
        build = game_text((ROOT/'build_app.py'))
        self.assertIn("if game not in ('totk', 'botw', 'tk2', 'bw2'):", build[build.index('def write_rewritten_words('):])

    def test_no_pop_up_menu_on_the_pages(self):
        """A pop-up menu runs its own loop on the main thread: the window's close waited for a mouse pick (2026-12-05,
        Breath of the Wild, a mod with two files), and a controller cannot pick. A mod's files are buttons on the page."""
        for name in ('cheat_tab.h', 'character_tab.h'):
            src = game_text((ROOT/'shared/runtime'/name))
            self.assertNotIn('popUpMenu', src, name)
            self.assertNotIn('runModal', src, name)
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        self.assertIn('if(self.choice)return [self.choiceButtons copy];', page)   # the files are what a controller reaches

    def test_shared_pages_are_links(self):
        for name in ('cheat_tab.h', 'character_tab.h', 'character_parts.h', 'character_library.h', 'character_gamebanana.h'):
            link = ROOT/'games/totk/runtime'/name
            self.assertTrue(link.is_symlink())
            self.assertEqual(link.resolve(), (ROOT/'shared/runtime'/name).resolve())


class TheEngine(unittest.TestCase):
    def setUp(self):
        self.src = game_text(CHEATS)

    def test_mac_only(self):
        """An iPhone's code is a signed file's shared pages: no cheat may write it (loader.c)."""
        self.assertIn('#if !TARGET_OS_IPHONE', self.src.split('\n#include "runtime.h"')[0])
        loader = game_text((ROOT/'games/totk/runtime/loader.c'))
        self.assertEqual(loader.count('#if (defined(GAME_TOTK) || defined(GAME_BOTW) || defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE'), 2)

    def test_the_runtime_patches_are_seen_around_them(self):
        loader = game_text((ROOT/'games/totk/runtime/loader.c'))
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
        shared = game_text((ROOT/'shared/runtime/input_file.h'))
        self.assertIn('sscanf(line, "cheat %u %u %n"', shared)
        call = shared[shared.index('sscanf(line, "cheat %u %u %n"'):]
        self.assertLess(call.index('#if (defined(GAME_TOTK) || defined(GAME_BOTW) || defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE'),
                        call.index('runtime_cheats_set('))   # every other game: none
        self.assertNotIn('__attribute__((weak)) int runtime_cheats_set', shared)   # a definition here clashes with the probes' stubs

    def test_an_express_update_writes_the_build_id_too(self):
        """An app packed before main.build-id existed (c48f10a8) has none: the cheats would be off without a word. The
        express update writes it with the rewrite record, and the engine says why it is off."""
        update = game_text((ROOT/'update_runtime.py'))
        self.assertLess(update.index('build_app.write_main_build_id(retail_main'), update.index('build_app.write_rewritten_words(retail_main'))
        self.assertIn('[cheats] off: no extracted/%s/exefs/main.build-id', self.src)

    def test_the_runtimes_veneers_leave_mains_padding_to_the_cheats(self):
        """1.4.3's runtime veneers sit in the patch area's tail, not in main's text padding (main+0x2bb9c00..0x2bba000),
        the code cave the cheat files use: there, "Inf. Health" and three more were refused (run r2, 2026-12-04)."""
        pad = game_text((ROOT/'games/totk/runtime/text_padding_v143.h'))
        self.assertIn('#define PAD_V143_BASE(m) (((((m)->file_size + 0x3fff) & ~0x3fffULL) - PAD_V143_VR_TOP - PAD_V143_SIZE))', pad)
        for name in ('game_patches_v143.c', 'prompt_cache_v143.h'):
            text = game_text((ROOT/'games/totk/runtime'/name))
            self.assertNotRegex(text, r'text_end\s*\+\s*15\)\s*&\s*~15ULL\)\s*\+\s*PAD_V143_', name)
            self.assertIn('PAD_V143_BASE(m)', text, name)
        self.assertNotIn('m->ro_off) runtime_fail("prompt cache', game_text((ROOT/'games/totk/runtime/prompt_cache_v143.h')))
        self.assertIn('main_size = m->key_off;', self.src)   # cheats reach the game's image, never the runtime's veneers

    def test_profile_copied_before_the_first_cheat(self):
        self.assertIn('-before-cheats', self.src)
        self.assertIn('runtime_fs_save_busy()', self.src)

    @unittest.skipUnless(sys.platform == 'darwin', 'the probe is built with Xcode')
    def test_a_cheat_for_the_switchs_module_layout_is_refused_whole(self):
        """A cheat file names main+offset as the Switch lays the modules out: a store past main's image, or a branch
        written into main's code that leaves the code, aims at the next module there and at something else here. Such a
        cheat is refused before it runs, none of it written. Before, its stores inside main went in and the rest were
        "tried again": BotW 1.9.0's "武器耐久度不减" left a branch to main+0x21a1bd0 at main+0xb95424 with its code cave
        unwritten, and three threads crashed in another module's code there (crash reports 10 and 11, 2026-12-14). The
        probe chooses every cheat of a made-up file and checks every word of memory after one run; with the engine as
        it was, 10 of its checks fail (main+0x100 holds the branch, as the players' main+0xb95424 did)."""
        out = subprocess.run(['make', '-s', '-C', str(ROOT/'games/totk'), 'probe-cheat-engine'], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn('"probe":"cheat-engine","status":"pass"', out.stdout)
        self.assertIn('"failures":0}', out.stdout)
        classify = self.src[self.src.index('static int classify('):self.src.index('static int conflict(')]
        self.assertIn('if (off + t > main_size) {', classify)   # checked when the file is read, not when the cheat runs
        self.assertIn('to >= main_rx', classify)

    def test_the_interpreters_reasons_print_no_null(self):
        """set_err hands each format two numbers: a "%s" in one printed "(null)" in the players' logs ("write refused
        at word 6(null)", crash report 11)."""
        for path in (ROOT/'games/totk/runtime/cheat_vm.c', ROOT/'shared/runtime/cheat_vm.c'):
            formats = re.findall(r'set_err\(err, errn, ("(?:[^"\\]|\\.)*")', path.read_text())
            self.assertGreater(len(formats), 10, path)
            for fmt in formats:
                self.assertNotIn('%s', fmt, path)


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
        rows = re.findall(r'\{V143, "((?:[^"\\]|\\.)*)", "', game_text((ROOT/'games/totk/runtime/cheat_names_zh.h')))
        self.assertGreater(len(rows), 70)
        self.assertEqual(len(rows), len(set(rows)))

    def test_the_page_uses_them(self):
        page = game_text((ROOT/'shared/runtime/cheat_tab.h'))
        self.assertIn('runtime_cheats_name_zh(i)', page)
        self.assertIn('cheat_tab_chinese()&&zhName', page)


class CharactersPage(unittest.TestCase):
    def test_lists_only_what_gamebanana_shows_by_default(self):
        """No adult content (user 2026-12-04: "去掉 成人 内容"): only what GameBanana shows by default ("show"), with no
        content rating, no NSFW word in its name, not obsolete. The Models list's top 60 had 7 rated ones (2026-12-04)."""
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        self.assertIn('&&character_tab_shown(r))[p.records addObject:r];', page)
        records = game_text((ROOT/'shared/runtime/character_gamebanana.h'))   # moved there 2026-12-05 (the page's 800 lines)
        shown = records[records.index('static BOOL character_tab_shown(NSDictionary *r) {'):]
        shown = shown[:shown.index('\n}\n')]
        for need in ('r[@"_sInitialVisibility"]', 'r[@"_bHasContentRatings"]', 'r[@"_bIsObsolete"]', '![seen isEqualToString:@"show"]',
                     'if([rated isKindOfClass:NSNumber.class]&&[rated boolValue])return NO;', '@"nsfw"', '@"nude"'):
            self.assertIn(need, shown)


    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_a_download_unlike_gamebanana_is_not_installed(self):
        """A cut-off or damaged download is not handed to the mod tool: character_tab_unlike (taken from the page as it is)
        against GameBanana's size and MD5. 2026-12-04: a 160.5 MB file stopped at 148.8 MB still looked like a zip."""
        import tempfile
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        records = game_text((ROOT/'shared/runtime/character_gamebanana.h'))
        fn = records[records.index('static NSString *character_tab_unlike(NSString *path,NSDictionary *file) {'):]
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

    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_a_download_says_how_far_it_is(self):
        """The download's line moves while it runs (user 2026-12-05: "没有下载进度？？？": a 119 MB file said only 正在下载 until
        it was in and the mod tool had answered): character_tab_progress (taken from the page as it is) from the task's own
        counts every half second, the size GameBanana gave when the server sends none; then 正在检查并安装 while the mod
        tool works."""
        import tempfile
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        fn = page[page.index('static NSString *character_tab_amount(int64_t got, int64_t total) {'):]
        fn = fn[:fn.index('\n}\n', fn.index('static NSString *character_tab_progress(')) + 3]
        src = ('#import <Foundation/Foundation.h>\n'
               'static NSString *settings_text(const char *zh, const char *en) { (void)en; return @(zh); }\n' + fn + r"""
int main(void) {
    printf("%s\n%s\n%s\n%s\n", character_tab_progress(@"a.zip", 0, 119051131).UTF8String,
           character_tab_progress(@"a.zip", 45200000, 119051131).UTF8String,
           character_tab_progress(@"a.zip", 119051131, 119051131).UTF8String,
           character_tab_progress(@"a.zip", 3400000, 0).UTF8String);
    return 0;
}
""")
        with tempfile.TemporaryDirectory() as d:
            m = Path(d)/'t.m'; m.write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-framework', 'Foundation', str(m), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t')], capture_output=True, text=True)
        self.assertEqual(run.stdout.splitlines(), ['正在下载 a.zip：0.0 / 119.1 MB（0%）', '正在下载 a.zip：45.2 / 119.1 MB（37%）',
                                                   '正在下载 a.zip：119.1 / 119.1 MB（100%）', '正在下载 a.zip：已下载 3.4 MB'])
        fetch = page[page.index('-(void)fetchFile:(NSDictionary *)file mod:(NSNumber *)mod{'):]
        fetch = fetch[:fetch.index('\n}\n')]
        for need in ('[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES', 'task.state!=NSURLSessionTaskStateRunning||p.download!=task){[timer invalidate];',
                     '[p say:character_tab_progress(name,got,total)];', '[p updateDownloadRow];', '[p installDownloaded:target mod:mod];',
                     'self.download=task;self.downloadMod=mod;', '[self showDownloadRow];',
                     'error.code==NSURLErrorCancelled)line=settings_text("已取消下载"', '[weakSelf endDownloadRow];'):
            self.assertIn(need, fetch)
        installing = page[page.index('-(void)installDownloaded:(NSString *)target mod:(NSNumber *)mod{'):]
        self.assertLess(installing.index('正在检查并安装'), installing.index('line=character_tab_add(target,nil,&added);'))

    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_one_in_use_per_category_from_the_data(self):
        """character_library.h (user 2026-12-05: "只能激活一个", "b": one playable character and one model) on the player's
        library of that evening: Rico's (a playable character) on, Linkle (a playable character) twice, the older off,
        three wolf Link parts (a playable character) off, a model on; the game's folder lists every path of the ones on.
        States, the merge of the two Linkles, 使用 switching the others of its category off and never a model, 停用, the
        当前 line and the version warning."""
        import json, tempfile
        CH, MO = 36350, 22388
        src = '#import <Foundation/Foundation.h>\n#include "' + str(ROOT/'shared/runtime/character_library.h') + '"\n' + r"""
static id plain(id x) {   /* NSNumber keys as strings, for JSON */
    if ([x isKindOfClass:NSDictionary.class]) { NSMutableDictionary *d = [NSMutableDictionary dictionary]; for (id k in x) d[[k description]] = plain(x[k]); return d; }
    if ([x isKindOfClass:NSArray.class]) { NSMutableArray *a = [NSMutableArray array]; for (id v in x) [a addObject:plain(v)]; return a; }
    return x;
}
int main(int argc, char **argv) {
    NSDictionary *downloads = character_library_downloads(@(argv[1]));
    NSArray *mods = @[@{@"id": @"trl-ricosfiercedeity", @"name": @"trl-ricosfiercedeity", @"enabled": @YES},
                      @{@"id": @"linkle", @"name": @"white_knight_over_chosen_hero_-_linkle", @"enabled": @NO},
                      @{@"id": @"linkle-2", @"name": @"white_knight_over_chosen_hero_-_linkle", @"enabled": @YES},
                      @{@"id": @"w1", @"name": @"kepa_-_wolflink_ver32_ch / Std/WolfLink Ver3.2", @"enabled": @NO},
                      @{@"id": @"w2", @"name": @"kepa_-_wolflink_ver32_ch / Std/WolfLink【必要配置2】褐", @"enabled": @NO},
                      @{@"id": @"froggy", @"name": @"froggy_outfit", @"enabled": @YES},
                      @{@"id": @"x", @"name": @"trl-ricosfiercedeity-v2", @"enabled": @YES},
                      @{@"id": @"builder-clarity", @"name": @"画面清晰度", @"enabled": @YES},
                      @{@"id": @"nayru", @"name": @"nayru_water_dress", @"enabled": @NO, @"valid": @NO, @"retry": @NO, @"why": @"给游戏 1.1.0–1.1.1 做的，没能转换成 1.4.3：用不了"},
                      @{@"id": @"zonai", @"name": @"zonai_link", @"enabled": @NO, @"valid": @NO, @"retry": @YES, @"why": @"点“使用”会转换"}];
    NSDictionary *live = @{@"trl-ricosfiercedeity": @{@"files": @56, @"in_game": @56, @"wear": @"穿上：海利亚兜帽、旷野之勇者帽子、卓拉头盔 等 44 件"},
                           @"linkle-2": @{@"files": @30, @"in_game": @30, @"wear": @"穿上：皇家护卫帽子"}, @"linkle": @{@"wear": @"穿上：不该出现"},
                           @"froggy": @{@"files": @4, @"in_game": @3}};
    NSDictionary *lib = character_library_state(downloads, mods, live, NO);
    NSDictionary *out = @{@"downloads": downloads, @"state": lib,
                          @"pending": character_library_state(downloads, mods, live, YES),
                          @"use_wolf": character_library_switch(downloads, lib, @452172, YES),
                          @"use_linkle": character_library_switch(downloads, lib, @685011, YES),
                          @"stop_rico": character_library_switch(downloads, lib, @447366, NO),
                          @"current": @[character_library_current(downloads, lib, @36350) ?: @0, character_library_current(downloads, lib, @22388) ?: @0, character_library_current(downloads, lib, @1) ?: @0],
                          @"fits": @[@(character_library_fits(@{@"_aTags": @[@"Game Version: Version 1.1.1", @"Game Version: Version 1.4.2"]}, @"1.4.3")),
                                     @(character_library_fits(@{@"_aTags": @[@"Game Version: Version 1.4.3"]}, @"1.4.3")),
                                     @(character_library_fits(@{@"_aTags": @[@"Game Version: Version 1.10.0"]}, @"1.4.3")),
                                     @(character_library_fits(@{}, @"1.4.3"))]};
    printf("%s\n", [[NSString alloc] initWithData:[NSJSONSerialization dataWithJSONObject:plain(out) options:NSJSONWritingSortedKeys error:NULL] encoding:NSUTF8StringEncoding].UTF8String);
    (void)argc; return 0;
}
"""
        with tempfile.TemporaryDirectory() as d:
            data = Path(d)/'data'
            for gb, f, cat in (('447366', 'trl-ricosfiercedeity.zip', CH), ('685011', 'white_knight_over_chosen_hero_-_linkle.zip', CH),
                               ('452172', 'kepa_-_wolflink_ver32_ch.zip', CH), ('500', 'froggy_outfit.zip', MO), ('600', 'never_added.zip', None),
                               ('697284', 'nayru_water_dress.rar', CH), ('800', 'zonai_link.zip', CH)):
                (data/'mod-downloads'/gb).mkdir(parents=True); (data/'mod-downloads'/gb/f).write_bytes(b'x')
                if cat:
                    (data/'mod-downloads'/gb/'.mng.json').write_text(json.dumps({'_idRow': int(gb), '_sName': f, 'category': cat}))
            (data/'mod-downloads'/'notanid').mkdir(); (data/'mod-downloads'/'999').mkdir()     # neither is a download
            m = Path(d)/'t.m'; m.write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-Wno-unused-function', '-framework', 'Foundation', str(m), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t'), str(data)], capture_output=True, text=True)
        out = json.loads(run.stdout)
        self.assertEqual(sorted(out['downloads']), ['447366', '452172', '500', '600', '685011', '697284', '800'])
        self.assertEqual(out['downloads']['600']['meta'], None)
        st = {gb: (v['state'], v['on'], v['keep'], v['dupes']) for gb, v in out['state'].items()}
        self.assertEqual({gb: v['wear'] for gb, v in out['state'].items()},   # the newest copy's (mod_outfits.wear), none for the rest
                         {'447366': '穿上：海利亚兜帽、旷野之勇者帽子、卓拉头盔 等 44 件', '685011': '穿上：皇家护卫帽子', '452172': '', '500': '', '600': '',
                          '697284': '', '800': ''})
        DOWNLOADED, OFF, PENDING, LIVE, UNUSABLE = 1, 2, 3, 4, 5
        # 2026-12-06 (user: "为什么？"): a mod the tool cannot switch on is UNUSABLE with its line (no 使用); one it reads
        # again when switched on stays OFF (使用) with its line
        self.assertEqual({gb: v['why'] for gb, v in out['state'].items() if v['why']},
                         {'697284': '给游戏 1.1.0–1.1.1 做的，没能转换成 1.4.3：用不了', '800': '点“使用”会转换'})
        self.assertEqual(st, {'447366': (LIVE, ['trl-ricosfiercedeity'], ['trl-ricosfiercedeity'], []),
                              '685011': (LIVE, ['linkle-2'], ['linkle-2'], ['linkle']),
                              '452172': (OFF, [], ['w1', 'w2'], []),
                              '500': (PENDING, ['froggy'], ['froggy'], []),        # a path of it not in the game's folder
                              '600': (DOWNLOADED, [], [], []),
                              '697284': (UNUSABLE, [], ['nayru'], []), '800': (OFF, [], ['zonai'], [])})
        self.assertEqual({gb: v['state'] for gb, v in out['pending'].items()},
                         {'447366': PENDING, '685011': PENDING, '452172': OFF, '500': PENDING, '600': DOWNLOADED,
                          '697284': UNUSABLE, '800': OFF})
        self.assertEqual(out['use_wolf'], {'on': ['w1', 'w2'], 'off': ['trl-ricosfiercedeity', 'linkle-2']})   # never the model
        self.assertEqual(out['use_linkle'], {'on': [], 'off': ['trl-ricosfiercedeity']})
        self.assertEqual(out['stop_rico'], {'on': [], 'off': ['trl-ricosfiercedeity']})
        self.assertEqual(out['current'], [447366, 500, 0])
        self.assertEqual(out['fits'], [False, True, True, True])

    def test_use_switches_the_new_one_on_before_the_others_off(self):
        """2026-12-06: 使用 on Nayru Water Dress (refused: made for 1.1) had already switched Rico's off. The new one goes
        on first; a refusal switches back what it had switched on and leaves the one in use."""
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        use = page[page.index('static NSString *character_tab_use('):page.index('-(void)switchUse:')]
        self.assertLess(use.index('for(NSString *mod in change[@"on"])'), use.index('for(NSString *mod in change[@"off"])'))
        self.assertIn('for(NSString *back in done)character_tab_tool(@"enable",@{@"mod":back,@"on":@NO},&error);', use)

    def test_a_failed_or_stopped_download_continues(self):
        """A download that fails or is stopped continues where it was (user 2026-12-05: "下载失败 也不能 续传 … 必须支持
        续传"): the session's resume data kept in <gb>/.resume with the file and how much had come; 取消 keeps it; 继续下载
        (and 下载 on such a row) asks for the rest; resume data the session cannot use starts the file again, once.
        GameBanana's servers answer ranges: scratch/runs/2026-12/resume (206, the rest only, the MD5 GameBanana's)."""
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        fetch = page[page.index('-(void)fetchFile:(NSDictionary *)file mod:(NSNumber *)mod resume:(NSData *)resume{'):]
        fetch = fetch[:fetch.index('\n}\n')]
        for need in ('NSData *again=error.userInfo[NSURLSessionDownloadTaskResumeData];',
                     '[again writeToFile:character_tab_resume_path(mod,@".resume") atomically:YES];',
                     '@{@"file":file,@"got":@(got)}', 'downloadTaskWithResumeData:resume completionHandler:done',
                     'character_tab_forget_resume(mod);', '[p fetchFile:file mod:mod resume:nil];', '(code!=200&&code!=206)'):
            self.assertIn(need, fetch)
        self.assertLess(fetch.index('if(error&&again.length){'), fetch.index('if(resume&&error&&!again.length'))
        self.assertIn('[self.download cancelByProducingResumeData:', page)
        self.assertNotIn('[self.download cancel];', page)
        self.assertIn('if(character_tab_paused(mod)){[self resumeDownload:button];return;}', page)   # never the whole file again

    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_the_category_is_the_page_s_not_a_sub_category(self):
        """The category kept for a download is one of the page's two (2026-12-05: Linkle's GameBanana record says
        "Linkle Port Add-ons" 40593 with Playable Characters 36350 above it; kept as 40593 it was never one with Rico's and
        both stayed in use). The records are GameBanana's ProfilePage answers of that evening (category fields only)."""
        src = '#import <Foundation/Foundation.h>\n#include "' + str(ROOT/'shared/runtime/character_library.h') + '"\n' + r"""
int main(void) {
    NSSet *tops = [NSSet setWithObjects:@36350, @22388, nil];
    NSDictionary *linkle = @{@"_aCategory": @{@"_idRow": @40593, @"_sName": @"Linkle Port Add-ons"}, @"_aSuperCategory": @{@"_idRow": @36350}};
    NSDictionary *rico = @{@"_aCategory": @{@"_idRow": @36350}};
    NSDictionary *listed = @{@"_aRootCategory": @{@"_idRow": @22388}};
    NSDictionary *deep = @{@"_aCategory": @{@"_idRow": @99}, @"_aSuperCategory": @{@"_idRow": @98}};
    printf("%s %s %s %s %d %d\n", [character_library_top(linkle, tops) description].UTF8String, [character_library_top(rico, tops) description].UTF8String,
           [character_library_top(listed, tops) description].UTF8String, [character_library_top(deep, tops) description].UTF8String ?: "nil",
           character_library_known(@{@"meta": @{@"category": @40593}}, tops), character_library_known(@{@"meta": @{@"category": @36350}}, tops));
    return 0;
}
"""
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            m = Path(d)/'t.m'; m.write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-Wno-unused-function', '-framework', 'Foundation', str(m), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t')], capture_output=True, text=True)
        self.assertEqual(run.stdout.split(), ['36350', '36350', '22388', 'nil', '0', '1'])
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        self.assertIn('if(!character_library_known(downloads[gb],character_tab_tops()))character_tab_keep_record(', page)   # a wrong one is read again
        self.assertIn('meta[@"category"]=category?:character_tab_top_category(record)?:@0;', page)
        self.assertNotIn('record[@"_aCategory"][@"_idRow"]:nil;\n meta[@"category"]', page)

    def test_a_download_of_several_mods_offers_its_parts(self):
        """A download with several mods (2026-12-05: a GameBanana wolf Link of 47 folders, refused as several) is asked
        what is in it first (tab mods contents); more than one is offered to choose from (offerParts), the chosen go to
        add as pick. The mod tool speaks the page's language (MNG_LANG)."""
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
        fetch = page[page.index('-(void)installDownloaded:(NSString *)target mod:(NSNumber *)mod{'):]
        fetch = fetch[:fetch.index('\n}\n')]
        order = [fetch.index(x) for x in ('character_tab_tool(@"contents",@{@"path":target},&why)', 'if(parts.count>1){',
                                          '[p offerParts:parts target:target mod:mod];', 'line=character_tab_add(target,nil,&added);')]
        self.assertEqual(order, sorted(order))
        install = page[page.index('-(void)installParts:(id)sender{'):]
        install = install[:install.index('\n}\n')]
        for need in ('character_parts_pick(self.choiceParts,self.chosen)', 'character_parts_missing(self.choiceParts,self.chosen)',
                     'character_tab_add(target,pick,&added)', 'if(added)[p installedMod:mod];'):
            self.assertIn(need, install)
        self.assertIn('pick?@{@"path":file,@"pick":pick}:@{@"path":file}', page)
        self.assertIn('env[@"MNG_LANG"]=@(TOTK_UI("zh","en"));task.environment=env;', page)
        self.assertIn('#include "character_parts.h"', page)

    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_the_parts_rules_on_a_real_package(self):
        """character_parts.h on the folder names of KePa WolfLink 3.2 (GameBanana 452172, 2026-12-05; names only): one
        folder at a time, one item of each 必要配置 group, every group filled before it can go in, the list's order, and
        short names on the page."""
        import json, tempfile
        top = 'KePa - WolfLink Ver3.2_Ch'
        parts = ['免配置版本(用于排查运行失败的原因)', 'KePa - WolfLink Ver3.2', 'KePa - WolfLink【可选功能】隐藏电池',
                 'KePa - WolfLink【可选功能】隐藏箭袋', 'KePa - WolfLink【必要配置1】补丁_开始新游戏时', 'KePa - WolfLink【必要配置1】补丁_获得大师之剑后',
                 'KePa - WolfLink【必要配置2】身体毛色_绿', 'KePa - WolfLink【必要配置2】身体毛色_褐', 'KePa - WolfLink【必要配置3】手脚肉垫的颜色_粉',
                 'KePa - WolfLink【必要配置3】手脚肉垫的颜色_褐']
        names = [f'{top}/{parts[0]}'] + [f'{top}/{v}/{p}' for v in ('标准头部版本', '较小的头部版本') for p in parts[1:]]
        src = ('#import <Foundation/Foundation.h>\n#include "' + str(ROOT/'shared/runtime/character_parts.h') + '"\n' + r'''
static NSArray<NSString *> *sorted(NSSet<NSString *> *s){return [s.allObjects sortedArrayUsingSelector:@selector(compare:)];}
int main(int argc, char **argv) {
    NSArray<NSString *> *names = [NSJSONSerialization JSONObjectWithData:[@(argv[1]) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:NULL];
    NSMutableDictionary *out = [NSMutableDictionary dictionary];
    out[@"labels"] = @[character_parts_label(names, names[0]), character_parts_label(names, names[1]), character_parts_label(names, names[6])];
    out[@"groups"] = @[character_parts_group(names[1]) ?: @"-", character_parts_group(names[4]) ?: @"-"];
    NSMutableSet<NSString *> *chosen = [NSMutableSet set];
    character_parts_toggle(chosen, names[0]);                       // 免配置版本
    out[@"free"] = @[sorted(chosen), character_parts_missing(names, chosen) ?: @"-"];
    character_parts_toggle(chosen, names[1]);                       // 标准 body: another folder, 免配置 goes
    character_parts_toggle(chosen, names[4]);                       // 必要配置1 开始新游戏
    out[@"body"] = @[sorted(chosen), character_parts_missing(names, chosen) ?: @"-"];
    character_parts_toggle(chosen, names[5]);                       // 必要配置1 the other one: replaces it
    character_parts_toggle(chosen, names[7]); character_parts_toggle(chosen, names[8]); character_parts_toggle(chosen, names[3]);
    out[@"full"] = @[character_parts_pick(names, chosen), character_parts_missing(names, chosen) ?: @"-"];
    character_parts_toggle(chosen, names[3]);                       // pressed again: out
    character_parts_toggle(chosen, names[10]);                      // 较小的头部版本's body: the 标准 ones go
    out[@"other"] = @[sorted(chosen), character_parts_missing(names, chosen) ?: @"-"];
    printf("%s\n", [[NSString alloc] initWithData:[NSJSONSerialization dataWithJSONObject:out options:0 error:NULL] encoding:NSUTF8StringEncoding].UTF8String);
    (void)argc; return 0;
}
''')
        with tempfile.TemporaryDirectory() as d:
            m = Path(d)/'t.m'; m.write_text(src)
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-framework', 'Foundation', str(m), '-o', str(Path(d)/'t')], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(Path(d)/'t'), json.dumps(names, ensure_ascii=False)], capture_output=True, text=True)
        out = json.loads(run.stdout)
        std = f'{top}/标准头部版本'
        self.assertEqual(out['labels'], ['免配置版本(用于排查运行失败的原因)', 'Ver3.2', '【必要配置2】身体毛色_绿'])
        self.assertEqual(out['groups'], ['-', f'{std}#1'])
        self.assertEqual(out['free'], [[names[0]], '-'])
        self.assertEqual(out['body'], [[names[1], names[4]], '2、3'])
        self.assertEqual(out['full'], [[names[1], names[3], names[5], names[7], names[8]], '-'])
        self.assertEqual(out['other'], [[names[10]], '1、2、3'])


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
        launcher = game_text((ROOT/'games/totk/app/launcher.m'))
        self.assertIn('runtime_autoload_marker([profile.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"autoload-once"].fileSystemRepresentation);', launcher)
        self.assertLess(launcher.index('unsetenv("TOTK_AUTOLOAD");'), launcher.index('runtime_autoload_marker('))

    def test_the_script_marks_only_a_good_apply(self):
        import os, stat, tempfile
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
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
                self.assertEqual(game_text((d/'opened')).strip(), '--env TOTK_PROFILE_DIR=/Data/profile /Apps/Game.app')
                self.assertEqual((d/'autoload-once').exists(), ok)
                self.assertIn('"message": "m"', game_text((d/'apply.log')))

    def test_the_page_says_how_the_apply_went(self):
        import json, tempfile
        page = game_text((ROOT/'shared/runtime/character_tab.h'))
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


class TheAppsOwnCheats(unittest.TestCase):
    """MacNativeGames' own 1.4.3 cheats (user 2026-12-11: "金手指 做完"): written by scripts/make_mng_cheats.py into
    runtime/cheats_mng.h, listed before the player's file, each one's writes checked by its probe."""
    SCRIPT = ROOT/'games/totk/scripts/make_mng_cheats.py'

    def test_the_header_is_what_the_script_writes(self):
        out = subprocess.run([sys.executable, '-B', str(self.SCRIPT), '--check'], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)

    def test_listed_first_and_named_in_chinese(self):
        text = CHEATS.read_text()
        self.assertIn('#include "cheats_mng.h"', text)
        load = text[text.index('static int load_file(void)'):]
        self.assertLess(load.index('mng_cheats_text'), load.index('cheats + own'))   # the app's own, then the file
        self.assertIn('mng_cheat_names_zh', text)

    def test_only_for_1_4_3(self):
        self.assertIn("BID = '277178B7DBA1B6D4'", self.SCRIPT.read_text())
        self.assertIn('!strcmp(build_id, MNG_CHEATS_BID)', CHEATS.read_text())

    def test_code_written_only_over_the_retail_word(self):
        out = subprocess.run([sys.executable, '-B', str(self.SCRIPT), '--text'], capture_output=True, text=True)
        words = out.stdout.split()
        for i, w in enumerate(words):   # every code write (04000000 <offset> <word>) follows its check (1405 0000 <offset> <retail word>)
            if w == '04000000':
                self.assertEqual(words[i - 3:i - 1], ['14050000', words[i + 1]], f'code write at word {i} without its check')

    def test_each_cheat_fits_the_interpreter(self):
        limit = int(re.search(r'CHEAT_MAX_WORDS = (0x[0-9a-f]+)', (ROOT/'games/totk/runtime/cheat_vm.h').read_text())[1], 16)
        self.assertEqual(limit, 0x400)   # Atmosphère's own limit: the app's cheats are split to fit, never the limit raised
        out = subprocess.run([sys.executable, '-B', str(self.SCRIPT), '--text'], capture_output=True, text=True)
        for section in out.stdout.split('[')[1:]:
            name, body = section.split(']', 1)
            self.assertLessEqual(len(body.split()), limit, name)

    @unittest.skipUnless(sys.platform == 'darwin', 'the probe is built with Xcode')
    def test_probe(self):
        out = subprocess.run(['make', '-s', '-C', str(ROOT/'games/totk'), 'probe-mng-cheats'], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        for build in ('277178B7DBA1B6D4', '6FC84352F8FF2990'):   # 1.4.3, then the NS2 Edition (GAME_TOTK2)
            self.assertIn(f'"build":"{build}","cheats":26,', out.stdout)
        self.assertIn('"probe":"botw190-durability","build":"CD57B23FA4BBAD65"', out.stdout)   # Breath of the Wild 1.9.0 (GAME_BOTW190)
        self.assertIn('"probe":"botw2-durability","build":"417ADA05F4C747CD"', out.stdout)     # Breath of the Wild NS2 Edition (GAME_BOTW2)
        self.assertEqual(out.stdout.count('"failures":0'), 4)


class TheNintendoSwitch2EditionsCheats(unittest.TestCase):
    """The 金手指 page on the NS2 Edition (user 2026-12-12: "ns2的 王国 要和ns1一样都有"): its own build's cheats (BUILDS['tk2'],
    addresses matched from 1.4.3's code and read in its running game), under GAME_TOTK2 in the same header; its runtime
    links the engine; its app gets the rewrite record (build_app.write_rewritten_words, carried in games/totk2)."""
    SCRIPT = ROOT/'games/totk/scripts/make_mng_cheats.py'

    def text(self, build):
        out = subprocess.run([sys.executable, '-B', str(self.SCRIPT), '--text', '--build', build], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stderr)
        return out.stdout

    def test_its_own_addresses_and_words(self):
        tk2, v143 = self.text('tk2'), self.text('v143')
        self.assertNotEqual(tk2, v143)
        self.assertEqual(re.findall(r'^\[(.*)\]$', tk2, re.M), re.findall(r'^\[(.*)\]$', v143, re.M))
        words = tk2.split()
        self.assertIn('03C21540', words)   # GameData manager
        self.assertIn('03C253C0', words)   # PlayerComponent list head
        self.assertNotIn('03AD66B0', words)
        self.assertNotIn('03ADA4E0', words)
        for site, retail in (('006A6684', 'B9404808'), ('01DBEB94', '940DE2F6'), ('01D7C610', '979270B4'), ('02226D64', '977FC6DF'),
                             ('007C6068', '97E94A1E')):   # each code write behind its own retail word
            i = words.index(site, words.index('14050000'))
            self.assertEqual(words[i + 1], retail, site)
        for i, w in enumerate(words):
            if w == '04000000':
                self.assertEqual(words[i - 3:i - 1], ['14050000', words[i + 1]], f'code write at word {i} without its check')

    def test_the_header_picks_the_build(self):
        header = (ROOT/'games/totk/runtime/cheats_mng.h').read_text()
        tk2 = header.index('#if defined(GAME_TOTK2)')
        self.assertLess(tk2, header.index('#define MNG_CHEATS_BID "6FC84352F8FF2990"'))
        self.assertLess(header.index('#define MNG_CHEATS_BID "6FC84352F8FF2990"'), header.index('#else'))
        self.assertLess(header.index('#else'), header.index('#define MNG_CHEATS_BID "277178B7DBA1B6D4"'))

    def test_breath_of_the_wild_s_own_needs_no_cave(self):
        """Issue 2652: the collection's durability cheats need a code cave, one on the app's own words, one past main. Only the
        wear of equipment in use is changed: the code every life shares (main+0xb952b8) also cuts tree trunks into wood."""
        header = (ROOT/'games/totk/runtime/cheats_mng.h').read_text()
        self.assertLess(header.index('#elif defined(GAME_BOTW190)'), header.index('#define MNG_CHEATS_BID "CD57B23FA4BBAD65"'))
        self.assertLess(header.index('#elif defined(GAME_BOTW2)'), header.index('#define MNG_CHEATS_BID "417ADA05F4C747CD"'))
        for build, expected in (('botw190', [0x7b09e4, 0x7b09f8]), ('bw2', [0x428b84, 0x428b98])):
            body = next(s.split(']', 1)[1] for s in self.text(build).split('[')[1:] if s.startswith('MNG: Equipment Never Wears Out]'))
            words = body.split()
            checks = [int(words[i + 1], 16) for i, w in enumerate(words) if w == '14050000']
            stores = [int(words[i + 1], 16) for i, w in enumerate(words) if w == '04000000']
            ends = [i for i, w in enumerate(words) if w == '20000000']
            self.assertEqual(checks, expected, build)
            self.assertEqual(stores, expected, build)
            # Atomic guard: every original-word check must precede every code write, closed by matching end blocks.
            first_store = words.index('04000000')
            last_check = max(i for i, w in enumerate(words) if w == '14050000')
            self.assertLess(last_check, first_store, f'{build}: checks must all precede stores')
            self.assertEqual(len(ends), len(expected), build)
            self.assertTrue(all(e > first_store for e in ends), f'{build}: ends must close after all stores')

    def test_breath_of_the_wild_lists_its_four_own_cheats(self):
        """Breath of the Wild 1.9.0's own set: equipment never wears out, then invincible including ice water, infinite
        stamina and infinite arrows. Each new write is the site of the downloaded 1.9.0 file, behind its retail-word check,
        and stays in main's code."""
        text = self.text('botw190')
        self.assertEqual(re.findall(r'^\[(.*)\]$', text, re.M), [
            'MacNativeGames',
            'MNG: Equipment Never Wears Out',
            'MNG: Invincible (Including Ice Water)',
            'MNG: Infinite Stamina',
            'MNG: Infinite Arrows',
        ])
        want = {
            'MNG: Invincible (Including Ice Water)': [
                (0xcc7174, 0xb9000013, 0xd503201f),
                (0xcc4e70, 0xb90002b9, 0xd503201f),
                (0xcc4e50, 0x97fb411a, 0xd503201f),
            ],
            'MNG: Infinite Stamina': [(0xcc7430, 0xbd00a668, 0xd503201f)],
            'MNG: Infinite Arrows': [(0xd939c0, 0x4b160128, 0x51000128)],
        }
        sections = {s.split(']', 1)[0]: s.split(']', 1)[1].split() for s in text.split('[')[1:]}
        code_end = 0x15a01a0   # nn::swkbd::ShowKeyboard, still in 1.9.0 main's code (game_version.h)
        for name, sites in want.items():
            words = sections[name]
            got = []
            for i, w in enumerate(words):
                if w != '04000000':
                    continue
                off, new, retail = int(words[i + 1], 16), int(words[i + 2], 16), int(words[i - 1], 16)
                self.assertEqual(words[i - 3:i], ['14050000', words[i + 1], f'{retail:08X}'], name)
                self.assertEqual(off % 4, 0, name)
                self.assertLess(off + 4, code_end, f'{name}: write at {off:#x} outside main\'s code')
                self.assertNotEqual(new & 0x7c000000, 0x14000000, f'{name}: branch into a cave')
                got.append((off, retail, new))
            self.assertEqual(got, sites, name)
            self.assertNotIn('08000000', words, name)
        header = (ROOT/'games/totk/runtime/cheats_mng.h').read_text()
        zh_table = header[header.index('mng_cheat_names_zh[] = {'):]
        botw190_zh_start = zh_table.index('defined(GAME_BOTW190)')
        botw190_zh = zh_table[botw190_zh_start:zh_table.index('#else', botw190_zh_start)]
        for chinese in ('武器、弓和盾的耐久不减', '生命不减（含冰水）', '无限耐力', '箭矢不减'):
            self.assertIn(chinese, botw190_zh)

    def test_breath_of_the_wild_ns2_lists_its_four_own_cheats(self):
        """Breath of the Wild NS2 Edition's own set: equipment never wears out, then invincible including ice water,
        infinite stamina and infinite arrows. Each write is behind its retail-word check, stays in bw2 main's text,
        uses no code cave, and avoids every runtime patch site in bw2_runtime_sites.txt."""
        text = self.text('bw2')
        self.assertEqual(re.findall(r'^\[(.*)\]$', text, re.M), [
            'MacNativeGames',
            'MNG: Equipment Never Wears Out',
            'MNG: Invincible (Including Ice Water)',
            'MNG: Infinite Stamina',
            'MNG: Infinite Arrows',
            'MNG: Master Sword Never Loses Energy',
            'MNG: Instant Champion Abilities',
            'MNG: Items & Materials Never Decrease',
            'MNG: Rupees Never Decrease',
            'MNG: One-Hit Kill',
            'MNG: Move Speed 1.5x',
            'MNG: Moon Jump',
            'MNG: Freeze Time of Day',
        ])
        want = {
            'MNG: Invincible (Including Ice Water)': [
                (0x96183c, 0xb9000013, 0xd503201f),
                (0x95f3e8, 0xb90002b9, 0xd503201f),
                (0x95f3c8, 0x97fb236b, 0xd503201f),
            ],
            'MNG: Infinite Stamina': [(0x961b20, 0xbd00a668, 0xd503201f)],
            'MNG: Infinite Arrows': [(0xa3c544, 0x4b160128, 0x51000128)],
        }
        rt_sites = {int(l.strip(), 16) for l in (ROOT/'games/totk/scripts/bw2_runtime_sites.txt').read_text().splitlines()
                    if l.strip() and not l.startswith('#')}
        sections = {s.split(']', 1)[0]: s.split(']', 1)[1].split() for s in text.split('[')[1:]}
        code_end = 0x16627f0   # bw2 main.elf .text end
        for name, sites in want.items():
            words = sections[name]
            got = []
            for i, w in enumerate(words):
                if w != '04000000':
                    continue
                off, new, retail = int(words[i + 1], 16), int(words[i + 2], 16), int(words[i - 1], 16)
                self.assertEqual(words[i - 3:i], ['14050000', words[i + 1], f'{retail:08X}'], name)
                self.assertEqual(off % 4, 0, name)
                self.assertLess(off + 4, code_end, f'{name}: write at {off:#x} outside main\'s code')
                self.assertNotIn(off, rt_sites, f'{name}: write at {off:#x} collides with bw2_runtime_sites.txt')
                self.assertNotEqual(new & 0x7c000000, 0x14000000, f'{name}: branch into a cave')
                got.append((off, retail, new))
            self.assertEqual(got, sites, name)
            self.assertNotIn('08000000', words, name)
        header = (ROOT/'games/totk/runtime/cheats_mng.h').read_text()
        zh_table = header[header.index('mng_cheat_names_zh[] = {'):]
        bw2_zh_start = zh_table.index('defined(GAME_BOTW2)')
        bw2_zh = zh_table[bw2_zh_start:zh_table.index('#else', bw2_zh_start)]
        for chinese in ('武器、弓和盾的耐久不减', '生命不减（含冰水）', '无限耐力', '箭矢不减'):
            self.assertIn(chinese, bw2_zh)

    def test_the_runtime_page_and_record(self):
        make = (ROOT/'games/totk/Makefile').read_text()
        for define in ('-DGAME_TOTK2=1 -DGAME_NS2=1 -Ibuild', '-DGAME_BOTW2=1 -DGAME_NS2=1 -Ibuild'):
            link = next(l for l in make.splitlines() if define in l and '$(RUNTIME_SRC)' in l)
            self.assertIn('runtime/cheats.c runtime/cheat_vm.c', link, define)
        settings = (ROOT/'games/totk/runtime/settings_game.h').read_text()
        for guard_head in ('#if defined(GAME_TOTK2) && !TARGET_OS_IPHONE', '#if defined(GAME_BOTW2) && !TARGET_OS_IPHONE'):
            block = settings[settings.index(guard_head):]
            block = block[:block.index('#endif')]
            self.assertIn('#define SETTINGS_HAS_CHEATS 1', block, guard_head)
            self.assertIn('#define SETTINGS_CHEATS_SOURCE', block, guard_head)
        import build_app
        self.assertEqual(build_app.carried_rewritten_words('tk2'), ROOT/'games/totk2/assets/rewritten-words/tk2.bin')
        self.assertEqual(build_app.carried_rewritten_words('bw2'), ROOT/'games/botw2/assets/rewritten-words/bw2.bin')
        src = (ROOT/'build_app.py').read_text()
        self.assertIn("if game not in ('totk', 'botw', 'tk2', 'bw2'):", src)
        # the loader starts the engine (and the input file's "cheat" command reaches it) on the Editions too: a GAME_NS2 build
        # leaves GAME_TOTK and GAME_BOTW unset (run k2-cheats, 2026-12-12: linked but never started, no "[cheats]" line)
        guard = '#if (defined(GAME_TOTK) || defined(GAME_BOTW) || defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE'
        loader = (ROOT/'games/totk/runtime/loader.c').read_text()
        self.assertIn(guard + '\n /* cheats.c:', loader)
        self.assertIn(guard + '\n if(!strcmp(argv[2],"boot"))runtime_cheats_start();', loader)
        self.assertIn(guard + '\n            runtime_cheats_set(', (ROOT/'games/totk/runtime/input_file.h').read_text())

    @unittest.skipUnless(sys.platform == 'darwin', 'built with Xcode')
    def test_bw2_packaging_and_classify_roundtrip(self):
        """End-to-end bw2 packaging (build_app.write_main_build_id + write_rewritten_words) into real cheats.c
        classify() and ro_write(): matching record accepts and applies durability patch; missing record (no retail main),
        mismatched digest, and conflicting app-owned durability word all refuse writes with zero bytes modified."""
        import hashlib, struct, tempfile
        from unittest import mock
        sys.path.insert(0, str(ROOT))
        sys.path.insert(0, str(ROOT/'games/totk/scripts'))
        import build_app
        import rewritten_words

        # Minimal uncompressed NSO whose text spans past bw2's durability site (0x428b80..0x428b9c).
        text_size = 0x429000
        ro_off = 0x429000
        data_off = 0x42a000
        image_size = 0x42b000
        text = bytearray(b'\x1f\x20\x03\xd5' * (text_size // 4))
        retail_words = (0xf94002a8, 0xaa0003e1, 0xaa1503e0, 0xf9403d08, 0xd63f0100, 0xf9400288, 0x2a0003f5)
        for idx, word in enumerate(retail_words):
            struct.pack_into('<I', text, 0x428b80 + idx * 4, word)
        ro = bytearray(0x1000)
        data = bytearray(0x1000)
        hdr = bytearray(0x100)
        hdr[0:4] = b'NSO0'
        hdr[0x40:0x54] = bytes.fromhex('417ADA05F4C747CD9A2B408FF581A52600000000')
        struct.pack_into('<III', hdr, 0x10, 0x100, 0, len(text))
        struct.pack_into('<III', hdr, 0x20, 0x100 + len(text), ro_off, len(ro))
        struct.pack_into('<III', hdr, 0x30, 0x100 + len(text) + len(ro), data_off, len(data))
        struct.pack_into('<III', hdr, 0x60, len(text), len(ro), len(data))
        retail_nso = bytes(hdr) + bytes(text) + bytes(ro) + bytes(data)

        harness_src = r'''
#include "cheats.c"
#include <sys/mman.h>
static uint32_t heap[16];
void runtime_guest_regions(uint64_t base[3], uint64_t size[3]) {
    for (int i = 0; i < 3; i++) base[i] = size[i] = 0;
    base[0] = (uintptr_t)heap; size[0] = sizeof heap;
}
uint64_t mtl_world_frame(void) { return 0; }
uint64_t dm_nvn_frame_count(void) { return 0; }
uint64_t runtime_input_buttons(void) { return 0; }
int runtime_fs_save_busy(void) { return 0; }

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    const char *work = argv[1], *digest = argv[2];
    int expect_ok = atoi(argv[3]);
    if (chdir(work) != 0) return 3;
    char profile[1024];
    snprintf(profile, sizeof profile, "%s/data/profile", work);
    setenv("TOTK_PROFILE_DIR", profile, 1);

    const uint64_t text_end = 0x429000, ro = 0x429000, data = 0x42a000, image = 0x42b000, total = 0x42c000;
    uint8_t *mem = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (mem == MAP_FAILED) return 4;
    const uint32_t retail[7] = {0xf94002a8u, 0xaa0003e1u, 0xaa1503e0u, 0xf9403d08u, 0xd63f0100u, 0xf9400288u, 0x2a0003f5u};
    const uint32_t patched[7] = {0xf94002a8u, 0x910023e1u, 0xaa1503e0u, 0xf9403d08u, 0xd63f0100u, 0xf9400288u, 0x2a1f03f5u};
    for (uint64_t off = 0; off < text_end; off += 4) { uint32_t nop = 0xd503201fu; memcpy(mem + off, &nop, 4); }
    memcpy(mem + 0x428b80, retail, sizeof retail);
    Module m = {.name = "main", .digest = digest, .file_size = total, .size = total, .text_end = text_end,
                .ro_off = ro, .data_off = data, .patch_off = image, .key_off = image, .base = mem};
    runtime_cheats_snapshot(&m);
    runtime_cheats_patched(&m);
    runtime_cheats_start();
    if (runtime_cheats_count() < 2) return 5;
    int st = runtime_cheats_set(1, 1);
    pthread_mutex_lock(&mu);
    run_all();
    pthread_mutex_unlock(&mu);
    char prob[PROBLEM] = "";
    runtime_cheats_problem(1, prob, sizeof prob);
    if (expect_ok) {
        if (!runtime_cheats_code_ok() || (st & CHEAT_REFUSED) || !(st & CHEAT_ON) || prob[0]) return 10;
        if (memcmp(mem + 0x428b80, patched, sizeof patched) != 0) return 11;
    } else {
        if (!(st & CHEAT_REFUSED) || (st & CHEAT_ON) || !prob[0]) return 12;
        if (memcmp(mem + 0x428b80, retail, sizeof retail) != 0) return 13;
    }
    printf("ok:%d:%d:%s\n", runtime_cheats_code_ok(), (st & CHEAT_REFUSED) != 0, prob);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            c_path = d/'bw2_classify_harness.c'
            exe = d/'bw2_classify_harness'
            c_path.write_text(harness_src)
            build = subprocess.run(
                ['xcrun', 'clang', '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-I', str(ROOT/'games/totk/runtime'), str(c_path), str(ROOT/'games/totk/runtime/cheat_vm.c'), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)

            def run_case(name, patched_bytes, with_retail=True, override_record=None):
                work = d/name
                res = work
                (res/'rewritten/bw2').mkdir(parents=True)
                (res/'data/profile').mkdir(parents=True)
                (res/'data/cheats').mkdir(parents=True)
                (res/'rewritten/bw2/main.patched.bin').write_bytes(patched_bytes)
                retail_path = work/'retail/main'
                if with_retail:
                    retail_path.parent.mkdir(parents=True)
                    retail_path.write_bytes(retail_nso)
                build_app.write_main_build_id(retail_path if with_retail else d/'missing_nso', res/'extracted/bw2/exefs/main.build-id')
                if not with_retail:
                    (res/'extracted/bw2/exefs').mkdir(parents=True, exist_ok=True)
                    (res/'extracted/bw2/exefs/main.build-id').write_text('417ADA05F4C747CD9A2B408FF581A52600000000\n')
                with mock.patch.object(build_app, 'say'):
                    build_app.write_rewritten_words(retail_path, res, 'bw2', 'bw2', sys.executable, work/'logs')
                rec_path = res/'extracted/bw2/exefs/main.rewritten-words'
                if override_record is not None:
                    rec_path.parent.mkdir(parents=True, exist_ok=True)
                    rec_path.write_bytes(override_record)
                digest = hashlib.sha256(patched_bytes).hexdigest()
                return work, rec_path, digest

            # 1. Full build with retail main (unrelated word at 0x10 rewritten) -> accepted & patched.
            patched_ok = bytearray(text) + bytearray(ro) + bytearray(data) + bytearray(0x100)
            struct.pack_into('<I', patched_ok, 0x10, 0x14000040)
            work, rec, digest = run_case('matching', bytes(patched_ok), with_retail=True)
            self.assertTrue(rec.is_file())
            self.assertEqual(rewritten_words.decode(rec.read_bytes()), (digest, [0x10]))
            run = subprocess.run([str(exe), str(work), digest, '1'], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

            # 2. No-retail-main update path (missing carried record) -> no record written, classify refuses, 0 bytes written.
            work, rec, digest = run_case('no_retail', bytes(patched_ok), with_retail=False)
            self.assertFalse(rec.exists())
            run = subprocess.run([str(exe), str(work), digest, '0'], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

            # 3. Mismatched record digest -> classify refuses, 0 bytes written.
            bad_rec = rewritten_words.encode('0' * 64, [0x10])
            work, rec, digest = run_case('bad_digest', bytes(patched_ok), with_retail=False, override_record=bad_rec)
            run = subprocess.run([str(exe), str(work), digest, '0'], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

            # 4. Conflicting record (durability site 0x428b84 marked app-owned) -> classify refuses, 0 bytes written.
            conflict_rec = rewritten_words.encode(digest, [0x428b84])
            work, rec, digest = run_case('conflict', bytes(patched_ok), with_retail=False, override_record=conflict_rec)
            run = subprocess.run([str(exe), str(work), digest, '0'], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('main+0x428b84', run.stdout)


class Totk2CharactersTab(unittest.TestCase):
    """The 角色替换 page on Tears of the Kingdom NS2 Edition (GAME_TOTK2, macOS only): matches Switch 1 GAME_TOTK
    (GameBanana 7617: Playable Characters 36350, Models 22388), stays disabled on iOS (TARGET_OS_IPHONE=1), and aligns
    with the Launcher's tk2 mod tooling."""
    RUNTIME = ROOT / 'games/totk/runtime'

    def test_settings_game_tk2_macros_and_builder_alignment(self):
        settings = game_text(self.RUNTIME / 'settings_game.h')
        block = settings[settings.index('#if defined(GAME_TOTK2) && !TARGET_OS_IPHONE'):]
        block = block[:block.index('#endif')]
        for define in (
            '#define SETTINGS_HAS_CHARACTERS 1',
            '#define SETTINGS_GAMEBANANA_GAME 7617',
            '#define SETTINGS_GAMEBANANA_CHARACTERS 36350',
            '#define SETTINGS_GAMEBANANA_MODELS 22388',
        ):
            self.assertIn(define, block)
        self.assertNotIn('SETTINGS_SHOW_CHARACTERS', block)
        if str(ROOT) not in sys.path:
            sys.path.insert(0, str(ROOT))
        from tools.builder import controller_mods, games, mod_library, mod_tkmm
        self.assertIn('mods', games.PAGES['tk2'])
        self.assertEqual(controller_mods.LATEST['tk2'], 'tk2')
        self.assertEqual(mod_library.TITLE_IDS['tk2'], '0100F2C0115B6000')
        self.assertIsNotNone(mod_tkmm.TOTK.match('tk2'))

    @unittest.skipUnless(sys.platform == 'darwin', 'clang required')
    def test_settings_game_enables_gamebanana_7617_on_macos_and_disables_on_ios(self):
        import shutil, tempfile
        cc = shutil.which('clang')
        if not cc:
            self.skipTest('clang is required')
        hdr = (self.RUNTIME / 'settings_game.h').read_text()
        part1_macros = hdr[:hdr.index('#include "totk_fps_limit.h"')]
        mac_check = (
            '#include <TargetConditionals.h>\n'
            '#define SETTINGS_GAME_PART 1\n'
            '#include "game_version.h"\n'
            + part1_macros + '\n#endif\n'
            '#if !defined(SETTINGS_HAS_CHARACTERS) || SETTINGS_HAS_CHARACTERS != 1\n'
            '#error "SETTINGS_HAS_CHARACTERS must be 1 on macOS"\n#endif\n'
            '#if SETTINGS_GAMEBANANA_GAME != 7617 || SETTINGS_GAMEBANANA_CHARACTERS != 36350 || SETTINGS_GAMEBANANA_MODELS != 22388\n'
            '#error "GameBanana 7617 IDs mismatch"\n#endif\n'
            'int ok = 1;\n'
        )
        ios_check = (
            '#include <TargetConditionals.h>\n'
            '#ifdef FORCE_IOS_GUARD\n'
            '#undef TARGET_OS_IPHONE\n'
            '#define TARGET_OS_IPHONE 1\n'
            '#endif\n'
            '#define SETTINGS_GAME_PART 1\n'
            '#include "game_version.h"\n'
            + part1_macros + '\n#endif\n'
            '#if defined(SETTINGS_HAS_CHARACTERS)\n'
            '#error "SETTINGS_HAS_CHARACTERS must stay disabled on iOS"\n#endif\n'
            '#if defined(SETTINGS_GAMEBANANA_GAME) || defined(SETTINGS_GAMEBANANA_CHARACTERS) || defined(SETTINGS_GAMEBANANA_MODELS)\n'
            '#error "GameBanana macros must stay undefined on iOS"\n#endif\n'
            'int ok = 1;\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            mac_c = Path(tmp) / 'check_mac.c'
            ios_c = Path(tmp) / 'check_ios.c'
            mac_c.write_text(mac_check)
            ios_c.write_text(ios_check)
            for label, flags in (
                ('tk2_mac', ['-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1']),
                ('totk_v143_mac', ['-DGAME_TOTK_RT=1', '-DGAME_TOTK=1', '-DTOTK_GAME_V143=1']),
            ):
                with self.subTest(case=label):
                    res = subprocess.run(
                        [cc, '-fsyntax-only', '-std=c11', '-Wall', '-Wextra', '-Werror',
                         *flags, f'-I{self.RUNTIME}', str(mac_c)],
                        capture_output=True, text=True, timeout=30,
                    )
                    self.assertEqual(res.returncode, 0, res.stderr)
            with self.subTest(case='tk2_ios_forced'):
                res = subprocess.run(
                    [cc, '-fsyntax-only', '-std=c11', '-Wall', '-Wextra', '-Werror',
                     '-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1', '-DFORCE_IOS_GUARD=1',
                     f'-I{self.RUNTIME}', str(ios_c)],
                    capture_output=True, text=True, timeout=30,
                )
                self.assertEqual(res.returncode, 0, res.stderr)
            sdk = subprocess.run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'],
                                 capture_output=True, text=True, timeout=15)
            if sdk.returncode == 0 and sdk.stdout.strip():
                with self.subTest(case='tk2_iphoneos_sdk'):
                    res = subprocess.run(
                        ['xcrun', '--sdk', 'iphoneos', 'clang', '-target', 'arm64-apple-ios17.0',
                         '-fsyntax-only', '-std=c11', '-Wall', '-Wextra', '-Werror',
                         '-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                         f'-I{self.RUNTIME}', str(ios_c)],
                        capture_output=True, text=True, timeout=30,
                    )
                    self.assertEqual(res.returncode, 0, res.stderr)

    @unittest.skipUnless(sys.platform == 'darwin', 'AppKit requires macOS')
    def test_tk2_characters_page_probe(self):
        """Instantiate production TOTKCharactersPage compiled with GAME_TOTK2 and verify GameBanana 7617 categories
        and 1.4.3 version-fit matching without opening a visible window."""
        import shutil, tempfile
        cc = shutil.which('clang')
        if not cc:
            self.skipTest('clang is required')
        hdr = (self.RUNTIME / 'settings_game.h').read_text()
        part1_macros = hdr[:hdr.index('#include "totk_fps_limit.h"')]
        probe_src = (
            '#import <Cocoa/Cocoa.h>\n'
            '#include <assert.h>\n'
            '#include <stdio.h>\n'
            '#include <string.h>\n'
            '#define SETTINGS_GAME_PART 1\n'
            '#include "game_version.h"\n'
            + part1_macros + '\n#endif\n'
            '#define SETTINGS_GAME_VERSION TOTK_GAME_VERSION\n'
            '#define TOTK_UI(zh, en) (en)\n'
            'static NSString *settings_text(const char *zh, const char *en) { (void)zh; return @(en); }\n'
            'static void settings_show(int open) { (void)open; }\n'
            'void runtime_front_request_close(void) {}\n'
            'enum { SETTINGS_PAGE_CHARACTERS = 0 };\n'
            '@interface TOTKPageScroll : NSScrollView @end\n'
            '@implementation TOTKPageScroll @end\n'
            '@interface TOTKRowBand : NSView @end\n'
            '@implementation TOTKRowBand @end\n'
            '@interface TOTKSettingsPanel : NSView\n'
            '@property NSInteger page;\n'
            '@property(strong) NSArray<NSView *> *pages;\n'
            '-(void)updateTargets;\n'
            '@end\n'
            '@implementation TOTKSettingsPanel\n'
            '-(void)updateTargets {}\n'
            '@end\n'
            '#include "character_tab.h"\n'
            'int main(void) { @autoreleasepool {\n'
            '    assert(SETTINGS_HAS_CHARACTERS == 1);\n'
            '    assert(SETTINGS_GAMEBANANA_GAME == 7617);\n'
            '    assert(SETTINGS_GAMEBANANA_CHARACTERS == 36350);\n'
            '    assert(SETTINGS_GAMEBANANA_MODELS == 22388);\n'
            '    assert(strcmp(SETTINGS_GAME_VERSION, "1.4.3") == 0);\n'
            '    NSSet<NSNumber *> *tops = character_tab_tops();\n'
            '    assert([tops isEqualToSet:([NSSet setWithObjects:@36350, @22388, nil])]);\n'
            '    TOTKCharactersPage *page = [[TOTKCharactersPage alloc] initWithFrame:NSMakeRect(0, 0, 640, 420)];\n'
            '    assert(page != nil);\n'
            '    assert([page category] == 36350 && !page.mine);\n'
            '    page.kind.selectedSegment = 1;\n'
            '    assert([page category] == 22388 && !page.mine);\n'
            '    page.kind.selectedSegment = 2;\n'
            '    assert(page.mine);\n'
            '    assert(character_library_fits(@{@"_aTags": @[@"Game Version: Version 1.4.3"]}, @SETTINGS_GAME_VERSION));\n'
            '    assert(!character_library_fits(@{@"_aTags": @[@"Game Version: Version 1.2.1"]}, @SETTINGS_GAME_VERSION));\n'
            '    puts("PASS: tk2 characters page");\n'
            '    return 0;\n'
            '} }\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            m_path = Path(tmp) / 'tk2_chars_probe.m'
            exe = Path(tmp) / 'tk2_chars_probe'
            m_path.write_text(probe_src)
            build = subprocess.run(
                [cc, '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                 '-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                 f'-I{self.RUNTIME}', str(m_path), '-framework', 'Cocoa', '-o', str(exe)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS: tk2 characters page', run.stdout)


if __name__ == '__main__':
    unittest.main()
