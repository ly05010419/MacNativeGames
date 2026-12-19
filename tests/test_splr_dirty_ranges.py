"""Exercise the production texture range cache with colliding pages and recycled slots."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'macOS dirty tracking')
class DirtyRanges(unittest.TestCase):
    def test_collisions_retirement_and_reuse(self):
        source = r'''
#include <assert.h>
#include "nvn_dirty.c"
void dm_fault_hook_register(int (*fn)(void *, int, void *)) { (void)fn; }
void dm_guest_write_prep_register(void (*fn)(void *, size_t)) { (void)fn; }

int main(void) {
    // Twelve pages exceed the eight-entry recent list. Four collide
    // in each of three hash buckets. No page contents are accessed.
    g_shift = 14;
    uintptr_t addr[12];
    for (int i = 0; i < 12; i++) {
        unsigned high = 1 + i / 3;
        unsigned page = (high << 10) | (high ^ (17 + i % 3));
        addr[i] = (uintptr_t)page << g_shift;
        g_r[i].base = addr[i];
        g_r[i].end = addr[i] + (1u << g_shift);
        atomic_store(&g_r[i].live, 1);
    }
    atomic_store(&g_nr, 12);
    for (int j = 0; j < 10; j++)
        for (int i = 0; i < 12; i++) assert(find(addr[i] + 13) == &g_r[i]);
    assert(atomic_load(&g_find_scans) == 12);
    atomic_store(&g_r[0].live, 0);
    assert(!find(addr[0]));
    g_r[0].base += 1u << 26;
    g_r[0].end += 1u << 26;
    atomic_store(&g_r[0].live, 1);
    assert(!find(addr[0]));
    assert(find(g_r[0].base) == &g_r[0]);
    assert(!find(g_r[0].end));
    for (int i = 1; i < 12; i++) assert(find(addr[i]) == &g_r[i]);
}
'''
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'splr-dirty'
            subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O2', '-Wall', '-DGAME_SPLR=1',
                            '-I', str(NVN), '-x', 'c', '-', '-o', str(binary)],
                           input=source, text=True, check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=10)
