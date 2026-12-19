"""Compare the replay index with applying every pending uniform write in order."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(shutil.which('cc'), 'C compiler')
class PendingWrites(unittest.TestCase):
    def test_partial_overlaps_copies_and_fences(self):
        source = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define PEND_MAX 16384
static uint64_t g_pend_lo[PEND_MAX], g_pend_hi[PEND_MAX], g_pend_fence[PEND_MAX];
static uint8_t g_pend_kind[PEND_MAX];
#include "splr_pending.h"

static void check(int end, unsigned done, unsigned skip) {
    int first = 0;
    while (first < end && g_pend_fence[first] <= done) ++first;
    int start = first;
    const uint16_t *order = splr_pending_order(end, &start);
    // A byte records the index of the last write that supplied it.
    int out[2][256] = {0};
    for (int compact = 0; compact <= 1; compact++) {
        int n = compact ? splr_pending_count : end;
        for (int j = compact ? start : first; j < n; j++) {
            int i = compact ? order[j] : j;
            assert(i >= first && i < end);
            if (compact && j) assert(order[j-1] < i);
            if (g_pend_fence[i] == skip) continue;
            for (unsigned x = g_pend_lo[i]; x < g_pend_hi[i]; ++x) out[compact][x] = i + 1;
        }
    }
    assert(!memcmp(out[0], out[1], sizeof out[0]));
    for (int i = 0, j = 0; i < end; i++) {
        if (!g_pend_kind[i]) continue;
        while (j < splr_pending_count && order[j] < i) ++j;
        assert(j < splr_pending_count && order[j] == i);
    }
}

int main(void) {
    uint32_t state = 0x1739;
    for (int round = 0; round < 3; round++) {
        splr_pending_reset();
        for (int i = 0; i < PEND_MAX; ++i) {
            state = state * 1664525u + 1013904223u;
            g_pend_lo[i] = round ? ((state >> 24) % 9) * 8 : (i % 7) * 16;
            g_pend_hi[i] = g_pend_lo[i] + (round ? 4u << ((state >> 20) % 5) : 16);
            g_pend_kind[i] = round == 2 && (state & 7) == 0;
            g_pend_fence[i] = round ? 1 + i / 117 : 1;
            if (i < 512 || !(i % 397) || i + 1 == PEND_MAX) {
                check(i + 1, 0, 0);
                check(i + 1, i / 234, i / 117);
                check(i + 1, g_pend_fence[i], 0);
            }
        }
        if (!round) assert(splr_pending_count == 7);
    }
}
'''
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'splr-pending'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2',
                            '-I', str(NVN), '-x', 'c', '-', '-o', str(binary)],
                           input=source, text=True, check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=30)
