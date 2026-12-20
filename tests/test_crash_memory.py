"""The memory near a crash in its crash file (shared/runtime/crash_log.h crash_put_memory; user 2026-12-15 "加上"): four
crashes of one player showed a bad pointer in a register, and nothing of the data it was read from. A real program loads a
bad pointer out of an object on its heap and dies of it; its crash file must show that object, and no name a player typed."""
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/builder_jobs'))
import error_reports as er

PROGRAM = r'''
#include "crash_log.h"
#include <signal.h>
#include <sys/mman.h>
static void handler(int num, siginfo_t *info, void *context) {
  (void)info; (void)num;
  crash_log_begin("signal");
  const char m[] = "[totk] signal=0x000000000000000b\nmain offset=0x00000000001a2b3c\n"; write(2, m, sizeof m - 1);
  crash_put_memory(context); crash_log_end();
  mng_exit_signal(139, "exit-crash", "a crash: the report above");
}
int main(int argc, char **argv) {
  int f = open(argc > 1 ? argv[1] : "/dev/null", O_WRONLY | O_CREAT | O_APPEND, 0644); dup2(f, 1); dup2(f, 2); close(f);
  crash_log_start();
  struct sigaction a; memset(&a, 0, sizeof a); a.sa_sigaction = handler; a.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &a, NULL); sigaction(SIGBUS, &a, NULL);
  uint64_t *inner = calloc(1, 4096), *object = calloc(1, 4096), *other = calloc(1, 4096);
  inner[16] = 0x1111222233334444ull; inner[17] = 0xff14220418020114ull;   /* the bad pointer, at inner + 0x88 */
  inner = (uint64_t *)((uintptr_t)inner + 0x80);
  object[3] = (uint64_t)(uintptr_t)inner; object[4] = 0x505060607070808ull;
  float v[8] = {0.7f, -0.6f, -0.6f, -0.3f, 1.5f, -1234.567f, 0.0001f, -0.8f}; memcpy(object + 8, v, sizeof v); object[12] = 2;
  /* a page whose address ends in letters, as a fifth of a game's heap addresses do: "lyx" */
  void *page = mmap((void *)0x78796c0000ull, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
  object[13] = page == MAP_FAILED ? 0 : 0x78796c0010ull;
  other[0] = 0x9999aaaabbbbccccull;
  strcpy((char *)(other + 2), "Zoltan Q");
  strcpy((char *)(other + 6), "\xe6\x9d\x8e\xe5\x8b\x87");                  /* two Chinese characters, UTF-8 */
  uint16_t wide[] = {0x674e, 0x52c7, 0}, latin[] = {'Z', 'o', 'l', 't', 0}; /* the same and a name, UTF-16 */
  memcpy(other + 10, wide, sizeof wide); memcpy(other + 12, latin, sizeof latin);
  strcpy((char *)other + 0x13c, "Zoltan Q");                                /* across the edge of what is shown */
  register uint64_t *x19 __asm__("x19") = object, *x20 __asm__("x20") = other;
  __asm__ volatile("ldr x21, [%0, #24]\n ldr x22, [x21, #8]\n ldr x23, [x22]\n" :: "r"(x19), "r"(x20) : "x21", "x22", "x23", "memory");
  return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'the crash log is for macOS')
class CrashMemory(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.tmp = Path(tmp.name)
        source = cls.tmp / 'crash.c'
        source.write_text(PROGRAM)
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "shared/runtime"}',
                        str(source), '-o', str(cls.tmp / 'Crasher')], check=True)

    def crash(self, *args):
        home = Path(tempfile.mkdtemp(dir=self.tmp))
        done = subprocess.run([str(self.tmp / 'Crasher'), *args], env={'HOME': str(home), 'PATH': '/usr/bin:/bin'}, timeout=60)
        self.assertEqual(done.returncode, 139)
        (path,) = (home / 'Library/Logs/MacNativeGames/crashes').iterdir()
        return path

    def check(self, path):
        _, _, report = er.parse_crash(path.read_text())
        memory = re.search(r'^--- memory ---\n(.*?)^--- end of memory ---\n', report, re.M | re.S).group(1)
        words = {}
        for line in memory.splitlines():
            if (m := re.fullmatch(r'0x([0-9a-f]+): (\S+) (\S+) (\S+) (\S+)', line)):
                for i in range(4):
                    self.assertNotIn(int(m.group(1), 16) + 8 * i, words, 'shown twice')
                    words[int(m.group(1), 16) + 8 * i] = m.group(2 + i)
        at = {value: address for address, value in words.items()}
        # the bad pointer, beside its neighbour, in the object a register points at
        self.assertEqual(at['0xff14220418020114'], at['0x1111222233334444'] + 8)
        # and the object that held the pointer to it
        self.assertEqual(words[at['0x505060607070808'] - 8], hex(at['0x1111222233334444']))
        v = struct.unpack('<4Q', struct.pack('<8f', 0.7, -0.6, -0.6, -0.3, 1.5, -1234.567, 0.0001, -0.8))
        base = at['0x505060607070808'] + 0x20
        self.assertEqual([words[base + 8 * i] for i in range(4)], [hex(x) for x in v])   # numbers are not taken for text
        self.assertEqual(words[base + 40], '0x78796c0010')   # a pointer, though its bytes read "lyx"
        # text is masked: a name in ASCII, Chinese in UTF-8, both in UTF-16, and one cut by the edge of the window
        other = at['0x9999aaaabbbbcccc']
        for offset in (0x10, 0x30, 0x50, 0x60, 0x138):
            self.assertEqual(words[other + offset], 'text', hex(offset))
        raw = b''.join(int(w, 16).to_bytes(8, 'little') for w in words.values() if w != 'text')
        for name in ('Zolt', 'ltan', '李勇'):
            self.assertNotIn(name.encode(), raw)
            self.assertNotIn(name.encode('utf-16-le'), raw)
        self.assertIn('exit-crash', report[report.index('--- end of memory ---'):])
        self.assertLess(len(memory), 400_000)
        return report

    def test_the_data_behind_the_bad_pointer_is_shown_and_names_are_not(self):
        self.check(self.crash())

    def test_with_the_log_on(self):
        self.check(self.crash(str(self.tmp / 'game.log')))

    def test_the_summary_leaves_the_memory_to_the_whole_log(self):
        path = self.crash()
        report = self.check(path)
        short = er.without_memory(report)
        self.assertNotIn('memory ---', short)
        self.assertNotIn('0xff14220418020114', short)
        self.assertIn('main offset=', short)
        self.assertIn('exit-crash', short)
        self.assertEqual(er.without_memory('a\n--- memory ---\nb\n'), 'a\n')   # the game was stopped while it wrote
        body = er.crash_body(path, folder=self.tmp)
        self.assertNotIn('memory ---', body['detail'])
        import base64, gzip
        self.assertIn('0xff14220418020114', gzip.decompress(base64.b64decode(body['log_gz'])).decode())

    def test_every_crash_handler_writes_it(self):
        for loader in sorted(ROOT.glob('games/*/runtime/loader.c')):
            with self.subTest(game=loader.parent.parent.name):
                src = loader.read_text()
                ends = src.count('mng_exit_signal(128 + num, "exit-crash"')
                self.assertGreater(ends, 0)
                self.assertEqual(src.count('crash_put_memory(context); mng_exit_signal(128 + num, "exit-crash"'), ends)


if __name__ == '__main__':
    unittest.main()
