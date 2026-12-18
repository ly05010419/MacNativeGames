"""Graphics memory in a crash file (shared/runtime/crash_log.h crash_put_graphics_memory; user 2026-12-18 "只做1"):
Tears of the Kingdom's physics read a stale record seven times (reports 69, 722, 730, 742, 747, 751, 752), in the game's heap,
and the report could not tell whether that memory had been a memory pool, given back while the GPU might still write to it.

The graphics layer's own code (games/totk's nvn_mtl.m, the block that keeps the finalised pools and answers the crash) is
taken out of the file and built into a program that crashes on a bad pointer read out of an object in a finalised pool,
with another register on a live one: the crash file must name both, with the frame and fences of the pool's end."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/builder_jobs'))
import error_reports as er

NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
MTL = NVN / 'nvn_mtl.m'
START = '#if TARGET_OS_IPHONE\nstatic void pool_gone_note('


def graphics_block():
    """The block of nvn_mtl.m from its '#if TARGET_OS_IPHONE' to the matching '#endif'."""
    src = MTL.read_text()
    at = src.index(START)
    depth, i = 0, at
    for line in src[at:].splitlines(keepends=True):
        word = line.strip()
        if word.startswith('#if'):
            depth += 1
        elif word.startswith('#endif'):
            depth -= 1
            if not depth:
                return src[at:i + len(line)]
        i += len(line)
    raise AssertionError('no #endif for the crash block')


GRAPHICS = r'''
#include <TargetConditionals.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include "nvn_pool_index.h"
static pidx g_pools;
static uint64_t g_fence, g_done;
static _Atomic uint64_t g_cur_frame;
BLOCK
void t_add(uint8_t *mem, size_t size) {
  pidx_ent e; memset(&e, 0, sizeof e); e.lo = (uintptr_t)mem; e.hi = (uintptr_t)mem + size; e.key = mem;
  pidx_insert(&g_pools, &e);
}
void t_finalise(uint8_t *mem, size_t size) { pidx_remove(&g_pools, mem, NULL); pool_gone_note((uintptr_t)mem, (uintptr_t)mem + size); }
void t_gpu(uint64_t frame, uint64_t fence, uint64_t done) { atomic_store(&g_cur_frame, frame); g_fence = fence; g_done = done; }
'''

PROGRAM = r'''
#include "crash_log.h"
#include <signal.h>
void t_add(uint8_t *mem, size_t size), t_finalise(uint8_t *mem, size_t size), t_gpu(uint64_t frame, uint64_t fence, uint64_t done);
static void handler(int num, siginfo_t *info, void *context) {
  (void)info; (void)num;
  crash_log_begin("signal");
  const char m[] = "[totk] signal=0x000000000000000b\n"; write(2, m, sizeof m - 1);
  crash_put_memory(context); crash_log_end();
  mng_exit_signal(139, "exit-crash", "a crash: the report above");
}
int main(void) {
  crash_log_start();
  struct sigaction a; memset(&a, 0, sizeof a); a.sa_sigaction = handler; a.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &a, NULL); sigaction(SIGBUS, &a, NULL);
  uint8_t *gone = calloc(1, 0x10000), *live = calloc(1, 0x8000), *other = calloc(1, 0x4000);
  for (int i = 0; i < 40; i++) t_add(calloc(1, 0x1000), 0x1000);   /* pools that stay, elsewhere */
  t_add(live, 0x8000);
  /* a pool finalised at frame 1234 while the GPU had completed 880 of 900 submissions, then two more */
  t_add(gone, 0x10000); t_gpu(1234, 900, 880); t_finalise(gone, 0x10000);
  t_gpu(1240, 905, 904);
  for (int i = 0; i < 2; i++) { t_add(other + 0x1000 * i, 0x1000); t_finalise(other + 0x1000 * i, 0x1000); }
  t_gpu(5000, 950, 949);
  uint64_t *object = (uint64_t *)(gone + 0x2000);   /* the heap reused the finalised pool's memory */
  object[3] = 0xff14220418020114ull;
  register uint64_t *x19 __asm__("x19") = object; register uint8_t *x20 __asm__("x20") = live + 0x100;
  __asm__ volatile("ldr x21, [%0, #24]\n ldr x22, [x21]\n" :: "r"(x19), "r"(x20) : "x21", "x22", "memory");
  return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'the crash log is for macOS')
class CrashGraphicsMemory(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.tmp = Path(tmp.name)
        (cls.tmp / 'crash.c').write_text(PROGRAM)
        (cls.tmp / 'graphics.c').write_text(GRAPHICS.replace('BLOCK', graphics_block()))   # its own unit, as nvn_mtl.m is
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        f'-I{ROOT / "shared/runtime"}', f'-I{NVN}', str(cls.tmp / 'crash.c'), str(cls.tmp / 'graphics.c'),
                        '-o', str(cls.tmp / 'Crasher')], check=True)
        home = Path(tempfile.mkdtemp(dir=cls.tmp))
        done = subprocess.run([str(cls.tmp / 'Crasher')], env={'HOME': str(home), 'PATH': '/usr/bin:/bin'}, timeout=60)
        assert done.returncode == 139, done.returncode
        (path,) = (home / 'Library/Logs/MacNativeGames/crashes').iterdir()
        _, _, cls.report = er.parse_crash(path.read_text())
        cls.section = re.search(r'^--- graphics memory ---\n(.*?)^--- end of graphics memory ---\n', cls.report,
                                re.M | re.S).group(1)

    def test_the_gpu_at_the_crash(self):
        self.assertIn('frame 5000, fences submitted 950, completed 949', self.section)

    def test_the_object_in_a_finalised_pool_says_when_and_the_fences(self):
        line = next(l for l in self.section.splitlines() if l.startswith('x19 '))
        self.assertRegex(line, r'^x19 0x[0-9a-f]+: in a memory pool finalised at frame 1234 \(2 pools finalised after it; '
                               r'fences then: submitted 900, completed 880\) 0x[0-9a-f]+\+0x10000$')

    def test_a_register_in_a_live_pool(self):
        self.assertRegex(self.section, r'(?m)^x20 0x[0-9a-f]+: in a live memory pool 0x[0-9a-f]+\+0x8000$')

    def test_the_memory_shown_is_checked_too(self):
        self.assertRegex(self.section, r'(?m)^shown 0x[0-9a-f]+-0x[0-9a-f]+: in a memory pool finalised at frame 1234 ')

    def test_finalised_pools_come_before_live_ones(self):
        shown = [l for l in self.section.splitlines() if l.startswith('shown ')]
        kinds = ['finalised' in l for l in shown]
        self.assertEqual(kinds, sorted(kinds, reverse=True))
        self.assertIn(True, kinds)
        self.assertIn(False, kinds)

    def test_the_summary_keeps_it(self):
        self.assertIn('--- graphics memory ---', er.without_memory(self.report))

    def test_without_a_graphics_layer_there_is_none(self):
        self.assertNotIn('graphics memory', (ROOT / 'tests/test_crash_memory.py').read_text())  # that crasher defines no hooks
        src = (ROOT / 'shared/runtime/crash_log.h').read_text()
        self.assertIn('__attribute__((weak)) int mng_crash_gpu_state(uint64_t v[3]) { (void)v; return 0; }', src)
        self.assertIn('if (!mng_crash_gpu_state(v)) return;', src)

    def test_the_zelda_line_notes_each_finalised_pool(self):
        src = MTL.read_text()
        body = src[src.index('void mtl_pool_del(const void *mem) {'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('pool_gone_note(lo, hi);', body)
        self.assertLess(body.index('pidx_remove(&g_pools, mem, &ent)'), body.index('pool_gone_note(lo, hi);'))


if __name__ == '__main__':
    unittest.main()
