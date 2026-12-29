"""CPU differential test of the TK2 update log with Metal copies backed by RAM."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[1] / "games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m"


def replay_code():
    text = SOURCE.read_text()

    def section(start, end):
        pos = text.index(start)
        return text[pos:text.index(end, pos)]

    code = (
        section("static void pend_note(", "/* Submission start:")
        + section("typedef struct { uint64_t lo, hi, seq;", "static uint64_t g_sig_incr_n")
        + section("static int upd_fast_on(", "static int ub_rename_on(")
        + section("int g_ub_same = -1;", "/* The part of a uniform binding")
    )
    return (code.replace("__unsafe_unretained id<MTLBuffer>", "void *")
            .replace("id<MTL4ComputeCommandEncoder>", "void *")
            .replace("(__bridge id<MTLBuffer>)", ""))


STUBS = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#define GAME_TOTK2 1
#define TARGET_OS_IPHONE 0
#define MDIE(...) abort()
#define MLOG(...) ((void)0)
#define PEND_MAX 64
enum { N = 96, STEPS = 20 };
static uint8_t memory[N], arena[STEPS * 4][N];
static int used;
static uint64_t g_pend_lo[PEND_MAX], g_pend_hi[PEND_MAX], g_pend_fence[PEND_MAX];
static const void *g_pend_src[PEND_MAX];
static uint8_t g_pend_kind[PEND_MAX];
static int g_npend, g_usnap_pend_n;
static uint64_t g_pool_write_epoch, g_done, g_fence, g_pend_over_fence, g_eye_skip_fence;
#define pool_input_invalidate(a,n) ((void)0)
#define usnap_read_x(a,out,n,wait) memcpy(out, memory + (a), n)
#define usnap_drop(lo,n) ((void)0)
static void pend_overlay_x(uint64_t, uint8_t *, size_t, int, int);
static void *g_blit;
#define nil NULL
#define blit() (g_blit = memory)
#define enc_b_end(b) ((void)0)
#define enc_b_copy_buffer(b,s,o,d,p,n) memcpy((uint8_t *)(d)+(p), (uint8_t *)(s)+(o), n)
static int mtl_addr(uint64_t a, size_t n, void **db, uint64_t *off) {
    *db = memory; *off = a;
    return a+n <= N;
}
static size_t arena_alloc_u(size_t n, void **sb, uint8_t **cpu, uint64_t *gpu) {
    assert(n <= N && used < STEPS * 4);
    *sb = *cpu = arena[used++];
    if (gpu) *gpu = (uintptr_t)*cpu;
    return 0;
}
"""

HARNESS = r"""
static unsigned seed = 0x725ac31;
static unsigned rnd(void) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}

// Independent chronological log, never compacted or sorted.
static upd_ent history[STEPS];
static int count;
static uint8_t expected[N];
static const upd_ent *newest(unsigned lo, unsigned hi) {
    for (int i = count-1; i >= 0; --i)
        if (history[i].lo < hi && history[i].hi > lo) return &history[i];
    return NULL;
}
static void check(unsigned lo, unsigned hi) {
    const upd_ent *ref = newest(lo, hi), *got = upd_overlap_newest(lo, hi);
    uint64_t gpu = upd_shadow(lo, hi-lo);
    if (!ref) { assert(!got && !gpu); return; }
    assert(got && got->seq == ref->seq && got->lo == ref->lo && got->hi == ref->hi);
    assert(got->src == ref->src);
    assert(gpu && !memcmp((void *)(uintptr_t)gpu, expected+lo, hi-lo));
    assert(gpu == upd_shadow(lo, hi-lo));
    assert(upd_same(expected+lo, lo, hi-lo) == (ref->lo <= lo && hi <= ref->hi));
}
static void sequence(unsigned trial, int compact) {
    static const unsigned patterns[][6] = {
        {0,64, 16,32, 0,64}, {0,48, 32,64, 0,48},
        {0,16, 0,64, 0,16}, {0,64, 0,16, 0,64}, {0,64, 0,64, 0,64}
    };
    uint8_t data[STEPS][N];
    count = used = g_npend = 0;
    memset(memory, rnd(), N);
    memcpy(expected, memory, N);
    uint64_t seq = g_upd_seq, before = g_upd_compacted;
    int duplicates = 0;
    for (unsigned k = 0; k < STEPS; ++k) {
        unsigned lo = rnd()%N, hi = lo + 1 + rnd()%(N-lo);
        if (k < 3 && trial%6 < 5) {
            const unsigned *p = patterns[trial%6] + 2*k;
            lo = p[0]; hi = p[1];
        } else if (count && rnd()%3 == 0) {
            upd_ent prev = history[rnd()%count];
            lo = prev.lo; hi = prev.hi;
        }
        unsigned n = hi-lo;
        for (unsigned j = 0; j < n; ++j) data[k][j] = rnd();
        if (k >= 3 && rnd()%5 == 0) memcpy(data[k], expected+lo, n);
        const upd_ent *ref = newest(lo, hi);
        int same = ref && ref->lo <= lo && hi <= ref->hi &&
                   !memcmp(data[k], ref->src + (lo-ref->lo), n);
        assert(upd_same(data[k], lo, n) == same);
        if (!same) {
            for (int j = 0; j < count; j++)
                if (history[j].lo == lo && history[j].hi == hi) { duplicates++; break; }
            history[count++] = (upd_ent){lo, hi, ++seq, data[k]};
            pend_note(lo, n, data[k], 0);
            upd_insert(lo, hi, data[k]);
        }
        memcpy(expected+lo, data[k], n);
        assert(g_upd_seq == seq && g_npend == count);
        assert(g_nupd == count - compact*duplicates);
        assert(g_upd_compacted-before == (uint64_t)(compact*duplicates));
        uint64_t maxhi = 0;
        for (int j = 0; j < g_nupd; ++j) {
            assert(!j || g_upd[j-1].lo <= g_upd[j].lo);
            if (g_upd[j].hi > maxhi) maxhi = g_upd[j].hi;
            assert(g_upd_maxhi[j] == maxhi);
        }
        check(lo, hi);
        check(0, N);
        unsigned q = rnd()%N;
        check(q, q+1+rnd()%(N-q));
    }
    upd_flush();
    assert(!g_nupd && !g_nshadow && !memcmp(memory, expected, N));
    assert(fwrite(memory, 1, N, stdout) == N);
}
int main(int argc, char **argv) {
    assert(argc == 2);
    int compact = atoi(argv[1]);
    assert(upd_compact_on() == compact);
    g_ub_same = 1;
    for (unsigned i = 0; i < 100000; ++i) sequence(i, compact);
    assert((g_upd_compacted > 0) == compact);

    // Probe negative control deliberately sees the stale first covering update.
    uint8_t a[16] = {1}, b[16] = {2};
    g_upd_same_any = 1;
    upd_insert(0,16,a); upd_insert(0,16,b);
    assert(g_nupd == 2 && upd_same(a,0,16));
    g_upd_same_any = 0;
    assert(!upd_same(a,0,16));
    return 0;
}
"""


class UpdateCompaction(unittest.TestCase):
    def test_replay(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "replay"
            subprocess.run(["cc", "-std=c11", "-O2", "-x", "c", "-", "-o", exe],
                           input=STUBS + replay_code() + HARNESS, text=True, check=True)
            env = {k: v for k, v in os.environ.items() if not k.startswith("TOTK_")}
            default = subprocess.check_output([exe, "1"], env=env)
            baseline = subprocess.check_output([exe, "0"], env=dict(env, TOTK_UPD_COMPACT="0"))
            self.assertEqual(len(default), 100000 * 96)
            self.assertEqual(default, baseline)


if __name__ == "__main__":
    unittest.main()
