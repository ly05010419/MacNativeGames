"""When the renderer has to end the game, the player reads on the screen why and what to do (2026-12-22).

50 of the site's crash reports are a game that vanished with no word: 31 from Macs with 8 GB where Metal can never make
the one buffer the game asks for (one player opened Tears of the Kingdom NS2 seventeen times in twenty minutes), 19 where
the Mac had no memory left and the GPU stopped. The reason was in the crash report only.

shared/runtime/start_notice.h has the words (stop_notice_pool, stop_notice_gpu); every nvn_mtl.m calls them right before
the end itself. The first class runs the header's own functions, each case in a process that really ends through mng_abort
(tests/test_stop_notice.c; macOS's notice is replaced, nothing reaches the screen). The second reads the renderers."""
from pathlib import Path
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.builder_jobs import memory_saver  # noqa: E402
from tools.builder_jobs.repo import GAME_FOLDERS  # noqa: E402

RENDERERS = sorted({p.resolve() for p in ROOT.glob('*/**/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')})
POOLS = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/nvn_pool_buffer.inc'   # where every one of them gets a pool's buffer (tests/test_pool_buffer.py)
GUARD = POOLS.with_name('nvn_gpu_stop.h')   # ... and the end over a GPU that fails (tests/test_gpu_error.py)
POOL_END = 'MDIE("内存池 %p+%#llx 建零拷贝缓冲失败'
POOL_SAYS = 'if (!*why) stop_notice_pool(b - a, g_dev.maxBufferLength);'   # why: not Metal, but something wrong with the pool's pages
TOLD = 134      # mng_abort's own code: the player has read the reason, the process ends without abort()
ABORTED = 99    # test_stop_notice.c: the process ended through abort(): macOS puts up its "quit unexpectedly" window
GPU_ENDS = ('MDIE("GPU 内存不足', 'MDIE("GPU 连续超时')
WATCHDOG = 'MDIE("GPU 看门狗'


@unittest.skipUnless(sys.platform == 'darwin', "needs a Mac's compiler and CoreFoundation")
class Words(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.folder = Path(cls.tmp.name)
        cls.programs = {}
        for name, flags in (('other', []), ('oot', ['-DGAME_OOT=1']), ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1']),
                            ('bw2', ['-DGAME_BOTW2=1', '-DGAME_NS2=1']), ('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'])):
            cls.programs[name] = cls.folder / name
            built = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                    '-fsanitize=undefined', '-fno-sanitize-recover=undefined', *flags, f'-I{ROOT / "shared/runtime"}',
                                    str(ROOT / 'tests/test_stop_notice.c'), '-framework', 'CoreFoundation',
                                    '-o', str(cls.programs[name])], capture_output=True, text=True)
            if built.returncode:
                raise AssertionError(built.stderr[-3000:])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def end(self, case, lang='en', owner='user', program='other', named='TOTK_SLOT_OWNER'):
        """(what the player reads or None, the ended process) of one case, in a home folder of its own."""
        with tempfile.TemporaryDirectory(dir=self.folder) as home:
            notice = Path(home) / 'notice.txt'
            env = {k: v for k, v in os.environ.items() if not k.endswith('_SLOT_OWNER')}
            env.update(HOME=home, TOTK_UI_LANG=lang, **({named: owner} if owner else {}))
            start = time.monotonic()
            ran = subprocess.run([str(self.programs[program]), case, str(notice)], env=env, capture_output=True, text=True, timeout=30)
            ran.seconds = time.monotonic() - start
            ledger = Path(home) / 'Library/Logs/MacNativeGames/exits.log'
            ran.ledger = ledger.read_text() if ledger.exists() else ''
            return (notice.read_text() if notice.exists() else None), ran

    def said(self, case, *words, title, lang='en', program='other'):
        text, ran = self.end(case, lang, program=program)
        self.assertIsNotNone(text, f'{case}: the player is told nothing\n{ran.stderr}')
        self.assertEqual(text.count('TITLE '), 1, text)
        for word in words:
            self.assertIn(word, text, case)
        self.assertRegex(text, rf'^TITLE .*{title}\n')
        # the log's own words stay in the log, and the log has them before macOS is asked for anything
        shown, disk = text.split('ON THE DISK ')
        self.assertNotIn('内部原因', shown)
        self.assertNotIn('0x1234', shown)
        self.assertIn('exit-metal-fatal', disk)
        self.assertIn('内部原因 pool 0x1234', disk)
        self.assertEqual(ran.returncode, TOLD, ran.stderr)
        return shown

    def test_a_pool_no_buffer_on_this_mac_can_hold(self):
        en = self.said('pool-too-long', '4512 MB', '8 GB in all', '4096 MB', 'Closing other apps does not help',
                       'a Mac with more memory', title='could not start')
        self.assertNotIn('resolution', en)   # nothing the player sets changes it
        self.said('pool-too-long', '4512 MB', '共 8 GB', '4096 MB', '关掉别的程序也没有用', '内存更大的 Mac', title='没能启动', lang='zh-Hans')

    def test_a_pool_metal_makes_but_not_now(self):
        for case in ('pool-refused', 'pool-of-the-limit'):
            self.said(case, 'ran out of memory', 'this Mac has 8 GB', 'Close other apps', 'your last save', title='has stopped')

    def test_the_gpu_stops_for_want_of_memory(self):
        for case in ('gpu-no-memory', 'gpu-hang-full'):
            with self.subTest(case=case):
                en = self.said(case, 'ran out of memory', 'this Mac has 8 GB', 'Close other apps', 'a lower one', 'your last save', title='has stopped')
                used = int(re.search(r'the game used (\d+) MB', en).group(1))
                self.assertTrue(64 <= used < 500, en)   # the test program holds 64 MB
                self.said(case, '内存用完了', '共 8 GB', '关掉别的程序', '选低一些', '从上次存档的地方', title='停下了', lang='zh')

    def test_the_gpu_stops_with_memory_left(self):
        en = self.said('gpu-hang-free', 'stopped answering', 'your last save', title='has stopped')
        self.assertNotIn('memory', en)
        zh = self.said('gpu-hang-free', '显卡没有反应', '从上次存档的地方', title='停下了', lang='zh')
        self.assertNotIn('内存', zh)

    def test_the_memory_saver_is_named_where_the_card_has_it(self):
        self.assertEqual(memory_saver.SWITCHES['memory_saver'][1], ('oot', 'botw', 'bw2', 'tk2'))
        self.assertEqual(memory_saver.VERSIONS, {'botw': ('1.9.0',)})
        strings = (ROOT / 'launcher/Sources/MNGBuilder/Strings.swift').read_text()
        self.assertIn('static let memorySaver = s("Memory saver mode", "开启省内存模式")', strings)   # what the card calls it
        for program in ('oot', 'botw190', 'bw2', 'tk2'):
            self.said('gpu-no-memory', '“Memory saver mode” in MNG Launcher', title='has stopped', program=program)
            self.said('gpu-no-memory', '“开启省内存模式”', title='停下了', lang='zh', program=program)
        self.assertNotIn('saver', self.said('gpu-no-memory', title='has stopped'))

    def test_nobody_else_is_told(self):
        for owner in ('claude', None):   # a test run; a tool or a probe
            text, ran = self.end('gpu-no-memory', owner=owner)
            self.assertIsNone(text)
            self.assertIn('exit-metal-fatal', ran.ledger)
            self.assertEqual(ran.returncode, ABORTED)

    def test_pokemon_scarlet_and_violet(self):
        """Their launcher and runtime write PSV_ where the others write TOTK_, so their players were told nothing."""
        text, ran = self.end('gpu-no-memory', named='PSV_SLOT_OWNER')
        self.assertIn('ran out of memory', text or '')
        self.assertEqual(ran.returncode, TOLD, ran.stderr)
        self.assertIsNone(self.end('gpu-no-memory', owner='claude', named='PSV_SLOT_OWNER')[0])

    def test_every_launcher_says_that_the_player_opened_the_game(self):
        """... under a name the notice and the crash log ask for (exit_reason.h mng_slot_owner)."""
        asked = re.search(r'mng_slot_owner\(void\) \{(.*?)\n\}', (ROOT / 'shared/runtime/exit_reason.h').read_text(), re.S)
        names = re.findall(r'getenv\("(\w+)"\)', asked.group(1)) if asked else []
        self.assertEqual(names, ['TOTK_SLOT_OWNER', 'PSV_SLOT_OWNER'])
        says = re.compile(rf'(?:{"|".join(names)})(?:=user\b|"\s*,\s*"user")')
        catalog = (ROOT / 'launcher/Sources/MNGBuilder/GameStrings.swift').read_text()
        games = re.findall(r'"(\w+)"', re.search(r'static let all = \[(.*?)\]', catalog, re.S).group(1))
        self.assertGreater(len(games), 30)
        for game in games:
            with self.subTest(game=game):
                folder = ROOT / 'games' / GAME_FOLDERS.get(game, (game,))[0]
                starts = [*folder.glob('app/*.[mch]'), *folder.glob('scripts/*launcher.c'), *folder.glob('scripts/build_*.py'),
                          *folder.glob('scripts/package_*.py'), *folder.glob('Makefile')]
                text = '\n'.join(p.read_text(errors='replace') for p in starts)
                if 'app_launcher.h' in text:
                    text += (ROOT / 'shared/app/app_launcher.h').read_text()
                self.assertRegex(text, says)

    def test_an_end_without_a_notice_of_its_own_says_nothing(self):
        for case, reason in (('none', '内部原因'), ('another-thread', "the other thread's reason")):
            text, ran = self.end(case)
            self.assertIsNone(text, case)
            self.assertIn(reason, ran.ledger)
            self.assertEqual(ran.returncode, ABORTED, case)

    def test_macos_puts_no_window_of_its_own_over_the_notice(self):
        """2026-12-22, Tears of the Kingdom NS2 with Metal answering as on a Mac with 8 GB: 2.6 s after the notice macOS put
        "quit unexpectedly" with its Reopen button over it, the same size at the same place. It does so for a process
        that abort() ends. Where macOS did not show the notice, its own window is still better than nothing."""
        text, ran = self.end('gpu-no-memory')
        self.assertIn('ran out of memory', text)
        self.assertEqual(ran.returncode, TOLD, ran.stderr)
        text, ran = self.end('macos-refuses')
        self.assertIn('macOS did not show the notice', ran.stderr)
        self.assertEqual(ran.returncode, ABORTED, ran.stderr)

    def test_the_game_ends_even_if_macos_never_answers(self):
        """The renderer ends a game whose GPU hangs so that the whole Mac does not hang with it."""
        text, ran = self.end('no-answer')
        self.assertIn('ran out of memory', text)
        self.assertEqual(ran.returncode, -signal.SIGALRM, ran.stderr)
        self.assertLess(ran.seconds, 10)


class Renderers(unittest.TestCase):
    """Every end of the renderer over memory or a stopped GPU has the notice's call right before it, on the same path."""

    def code(self, path):
        return [line for line in path.read_text(errors='replace').splitlines() if line.strip() and not line.lstrip().startswith('//')]

    def test_the_renderers_are_found(self):
        names = [str(p.relative_to(ROOT)).split('/third_party')[0] for p in RENDERERS]
        self.assertEqual(names, ['games/ark', 'games/cp77', 'games/fefw', 'games/totk', 'shared'])

    def test_every_game_with_a_renderer_has_the_words(self):
        games = sorted({p.parents[4] for p in ROOT.glob('games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')})
        self.assertGreater(len(games), 30)
        for game in games:
            self.assertEqual((game / 'runtime/start_notice.h').resolve(), (ROOT / 'shared/runtime/start_notice.h').resolve(), game.name)
        for path in RENDERERS:   # by name where the build puts runtime/ on the path (tests/test_gfx_runtime_headers.py)
            name = '../../../../runtime/start_notice.h' if path.is_relative_to(ROOT / 'shared') else 'start_notice.h'
            self.assertEqual(path.read_text(errors='replace').count(f'\n#include "{name}"'), 1, path)

    def test_a_pool_without_a_buffer(self):
        """The one place for every game, and Pokemon Scarlet / Violet's own, longer wait for a buffer."""
        ends = {}
        for path in [POOLS, *RENDERERS]:
            code = self.code(path)
            for i, line in enumerate(code):
                if POOL_END in line:
                    ends[path] = ends.get(path, 0) + 1
                    self.assertEqual(code[i - 1].strip(), POOL_SAYS, f'{path}: {line.strip()[:80]}')
            self.assertEqual(sum(line.count('stop_notice_pool(') for line in code), ends.get(path, 0), path)
        self.assertEqual(ends, {POOLS: 1, ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m': 1})

    def test_a_gpu_that_stopped(self):
        """The one guard for every game, a waiter's end beside it, and the watchdog that four copies have."""
        text = GUARD.read_text()
        self.assertEqual(text.count('stop_notice_gpu('), 2)   # the guard, and a thread that waits for the failed work
        self.assertRegex(text, r'\n +if \(oom \|\| gpu_error_is_hang\(error\)\) stop_notice_gpu\(oom\);\n +if \(oom\) MDIE\("GPU 内存不足')
        self.assertRegex(text, r'\n +if \(n >= 2\) stop_notice_gpu\(oom\);\n +if \(n >= 2 && oom\) MDIE\("GPU 内存不足[^\n]*\n +if \(n >= 2\) MDIE\("GPU 连续超时')
        watched = 0
        for path in RENDERERS:
            text = path.read_text(errors='replace')
            self.assertEqual([end for end in GPU_ENDS if end in text], [], path)
            self.assertEqual(text.count('stop_notice_gpu('), text.count(WATCHDOG), path)
            watched += text.count(WATCHDOG)
            if WATCHDOG in text:
                self.assertRegex(text, r'\n +if \(stalled > limit\) stop_notice_gpu\(0\);\n +if \(stalled > limit\)\n +MDIE\("GPU 看门狗')
        self.assertEqual(watched, 4)


if __name__ == '__main__':
    unittest.main()
