"""A memory pool's zero-copy buffer (mtl_pool_add) is one Metal buffer over the whole pool, and Metal makes none longer
than the device's maxBufferLength (an M6 with 16 GiB: 8.88 GiB; exactly that length made a buffer, 64 KiB more none).
Four reports of Tears of the Kingdom NS2 on an 8 GB M1 (2026-12-14) ended at a 4.4 GiB pool after eight retries that
could not help, with a message giving only the pool's address and size. Every copy that retries now skips the retries
for a pool over the limit, and its failure says this Mac's limits (maxBufferLength, the recommended working set, what
is allocated, the memory), so a report tells which it was."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RETRY = re.compile(r'for \(int k = 0; !buf[^\n]*k < 8; k\+\+\) \{\n\s*void \*tok = nvn_dirty_tracked')
LIMITS = ('g_dev.maxBufferLength', 'g_dev.recommendedMaxWorkingSetSize', 'g_dev.currentAllocatedSize',
          'NSProcessInfo.processInfo.physicalMemory')


def copies():
    """Every nvn_mtl.m that holds the pool buffer's retry loop (games/*, shared/)."""
    return [p for p in sorted(ROOT.glob('*/**/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'))
            if not p.is_symlink() and RETRY.search(p.read_text(errors='replace'))]


def problems(text):
    """What a copy's retry loops miss: the skip for a pool over the limit, and the limits in the failure after them."""
    found = []
    for match in RETRY.finditer(text):
        head = text[max(0, match.start() - 400):match.start()]
        tail = text[match.start():match.start() + 2400]
        if 'int too_long = !buf && b - a > g_dev.maxBufferLength;' not in head or '!too_long' not in match.group(0):
            found.append(f'a retry loop at {match.start()} retries a pool over maxBufferLength')
        failure = tail[tail.find('if (!buf) MDIE('):]
        failure = failure[:failure.find(';\n') + 1]
        missing = [name for name in LIMITS if name not in failure]
        if not failure.startswith('if (!buf) MDIE(') or missing:
            found.append(f'the failure after the retry loop at {match.start()} does not say {", ".join(missing) or "why"}')
    return found


class PoolBufferLimit(unittest.TestCase):
    def test_the_copies_are_found(self):
        names = {str(p.relative_to(ROOT)) for p in copies()}
        for name in ('games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', 'games/fefw/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m',
                     'shared/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'):
            self.assertIn(name, names)

    def test_every_retry_loop_skips_a_pool_over_the_limit_and_says_the_limits(self):
        for path in copies():
            with self.subTest(path=str(path.relative_to(ROOT))):
                self.assertEqual(problems(path.read_text(errors='replace')), [])

    def test_the_old_loop_is_caught(self):
        old = ('    id<MTLBuffer> buf = [g_dev newBufferWithBytesNoCopy:(void *)a length:b - a options:0 deallocator:nil];\n'
               '    for (int k = 0; !buf && k < 8; k++) {\n'
               '        void *tok = nvn_dirty_tracked((void *)a, b - a) ? NULL : NULL;\n'
               '    }\n'
               '    if (!buf) MDIE("pool %p+%#llx failed", mem, (unsigned long long)size);\n')
        self.assertEqual(len(problems(old)), 2)


if __name__ == '__main__':
    unittest.main()
