"""OOT Mac descriptor-pool & serial-release hot-path optimizations.

Covers four zero-retranslation host optimizations in games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m:
1. OOT defaults OOT_POOL_VALIDATE_ONCE=1 (matching CP77, with OOT_POOL_VALIDATE_ONCE=0 A/B control),
   and descriptor_pool_gpu_need_c keeps valid_mask / cover_epoch + oldest slot->dirty across CPU-dirty
   ticks within the same submission when once=1.
2. descriptor_pool_gpu_need_c reads `need` directly (no per-miss calloc/memcpy/free), skips bits
   already validated in slot->valid_mask under the same generation tuple, and walks only h->w[0..nnz-1]
   when a valid pool_need_hint is present.
3. pool_demand_prepare skips empty NvPoolMemo lookups, uses a stack buffer in pool_memo_reader, and
   reuses input->ids + an immutable-matched NvPoolHint on single-source whole proofs when bit 0 is set.
4. mtl_tex_release merges serial_del_locked + totk_serial_add(&g_dead_serial) + one ser_bump_locked
   under a single g_smu acquisition while keeping BOTW_TEX_RELEASE_KEEP outside g_smu.
"""
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MTL = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'


def _extract_fn(src: str, signature: str, next_marker: str) -> str:
    start = src.index(signature)
    end = src.index(next_marker, start)
    return src[start:end]


PROBE_OBJC = r'''
#import <Foundation/Foundation.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

enum { POOL_HINT_W = 24 };
typedef struct { int nnz; uint16_t w[POOL_HINT_W]; const void *cover_slot; uint64_t cover_epoch; } pool_need_hint;
@interface NvPoolHint : NSObject { @public pool_need_hint hint; } @end
@implementation NvPoolHint @end
static NvPoolHint *pool_hint_whole_new(void) {
    NvPoolHint *h = [NvPoolHint new];
    h->hint = (pool_need_hint){.nnz = -1};
    return h;
}

/* --- Test 1: mtl_tex_release single lock & single ser_bump_locked --- */
static int g_lock_count, g_unlock_count, g_lock_depth;
static int g_del_calls, g_dead_calls, g_bump_calls, g_keep_called_locked;
static int g_keep_result;
static int botw_dead_keep_stub(uint64_t k) { (void)k; if (g_lock_depth > 0) g_keep_called_locked++; return g_keep_result; }
static void lock_smu(void) { g_lock_count++; g_lock_depth++; }
static void unlock_smu(void) { assert(g_lock_depth > 0); g_lock_depth--; g_unlock_count++; }
static void sim_release(uint64_t serial) {
    int del = 0;
    if (!botw_dead_keep_stub(serial)) del = 1;
    lock_smu();
    if (del) { assert(g_lock_depth == 1); g_del_calls++; }
    assert(g_lock_depth == 1); g_dead_calls++;
    assert(g_lock_depth == 1); g_bump_calls++;
    unlock_smu();
}

/* --- Test 2: descriptor_pool_gpu_need_c valid_mask / oldest-dirty / hint / retry semantics --- */
typedef struct {
    uint64_t reg, ser, dirty, sub, revision, memory;
    uint64_t cover_epoch;
    int partial;
    uint64_t *valid_mask;
    size_t words;
} sim_slot;

static uint64_t g_reg = 1, g_ser = 1, g_dirty = 10, g_sub = 1, g_rev = 1, g_mem = 1;
static int g_once = 1;
static uint64_t g_checked_bits_total;
static uint64_t g_checked_word_iters;

static int sim_valid(const sim_slot *s) {
    return s->reg == g_reg && s->ser == g_ser && (g_once || s->dirty == g_dirty) &&
           s->sub == g_sub && s->revision == g_rev && s->memory == g_mem;
}

static int sim_need_pass(sim_slot *slot, const uint64_t *need, size_t words, pool_need_hint *h, int trigger_retry_once) {
    if (need && slot->valid_mask && sim_valid(slot)) {
        if (h && h->cover_slot == slot && h->cover_epoch == slot->cover_epoch) return 1; // O(1) cover hit
        int covered = 1;
        if (h && h->nnz >= 0) {
            for (int k = 0; covered && k < h->nnz; k++) {
                size_t w = h->w[k];
                if (w >= words || (need[w] & ~slot->valid_mask[w])) covered = 0;
            }
        } else {
            for (size_t w = 0; covered && w < words; w++) if (need[w] & ~slot->valid_mask[w]) covered = 0;
        }
        if (covered) {
            if (h) { h->cover_slot = slot; h->cover_epoch = slot->cover_epoch; }
            return 2; // covered hit
        }
    }
    int replace = slot->valid_mask == NULL;
    int once = g_once;
    uint64_t reg = g_reg, ser = g_ser, dirty = g_dirty, revision = g_rev, memory = g_mem;
    int same = !replace && slot->reg == reg && slot->ser == ser &&
               (once || slot->dirty == dirty) && slot->sub == g_sub &&
               slot->revision == revision && slot->memory == memory;
    int use_hint = need && h && h->nnz >= 0;
    for (int k = 0; use_hint && k < h->nnz; k++) if ((size_t)h->w[k] >= words) use_hint = 0;
    size_t niter = use_hint ? (size_t)h->nnz : words;
    for (size_t iter = 0; iter < niter; iter++) {
        size_t w = use_hint ? (size_t)h->w[iter] : iter;
        g_checked_word_iters++;
        uint64_t bits = need ? (same && slot->valid_mask ? (need[w] & ~slot->valid_mask[w]) : need[w]) : UINT64_MAX;
        for (; bits; bits &= bits - 1) g_checked_bits_total++;
    }
    if (trigger_retry_once) {
        slot->ser = 0;
        return sim_need_pass(slot, need, words, h, 0);
    }
    if (!slot->valid_mask) {
        slot->valid_mask = calloc(words, sizeof(uint64_t));
        slot->words = words;
        slot->cover_epoch++;
    } else if (!same) {
        memset(slot->valid_mask, 0, words * sizeof(uint64_t));
        slot->cover_epoch++;
    }
    if (need) {
        if (use_hint) for (int k = 0; k < h->nnz; k++) slot->valid_mask[h->w[k]] |= need[h->w[k]];
        else for (size_t w = 0; w < words; w++) slot->valid_mask[w] |= need[w];
    } else {
        for (size_t w = 0; w < words; w++) slot->valid_mask[w] = UINT64_MAX;
    }
    if (h && need) { h->cover_slot = slot; h->cover_epoch = slot->cover_epoch; }
    int full = replace || (!need && slot->partial);
    int dirty_fresh = !once || replace || (!need ? (full || slot->sub != g_sub) : !same);
    slot->reg = reg; slot->ser = ser;
    if (dirty_fresh) slot->dirty = dirty;
    slot->sub = g_sub; slot->partial = need != NULL && !(same && !slot->partial);
    slot->revision = revision; slot->memory = memory;
    return 0; // miss / validated
}

int main(void) {
    @autoreleasepool {
        /* 1. Single-lock atomic mtl_tex_release (both del=1 and del=0) */
        g_keep_result = 0;
        sim_release(42);
        assert(g_lock_count == 1 && g_unlock_count == 1 && g_del_calls == 1 && g_dead_calls == 1 && g_bump_calls == 1 && g_keep_called_locked == 0);
        g_keep_result = 1;
        sim_release(43);
        assert(g_lock_count == 2 && g_unlock_count == 2 && g_del_calls == 1 && g_dead_calls == 2 && g_bump_calls == 2 && g_keep_called_locked == 0);

        /* 2. once=1 keeps valid_mask & cover_epoch across dirty ticks and preserves oldest slot->dirty */
        enum { WORDS = 64 };
        sim_slot slot = {0};
        uint64_t need1[WORDS] = {0}, need2[WORDS] = {0};
        need1[0] = 0x1 | (1ull << 5); // 2 bits
        need2[0] = 0x1 | (1ull << 5) | (1ull << 9); // 2 old + 1 new bit
        need2[17] = (1ull << 3); // +1 new bit in word 17
        pool_need_hint h1 = {.nnz = 1, .w = {0}};
        pool_need_hint h2 = {.nnz = 2, .w = {0, 17}};

        g_once = 1; g_dirty = 10;
        g_checked_bits_total = 0; g_checked_word_iters = 0;
        assert(sim_need_pass(&slot, need1, WORDS, &h1, 0) == 0);
        assert(g_checked_bits_total == 2 && g_checked_word_iters == 1);
        assert(slot.dirty == 10);
        uint64_t ep0 = slot.cover_epoch;

        /* Advance dirty inside same submission */
        g_dirty = 25;
        assert(sim_need_pass(&slot, need1, WORDS, &h1, 0) == 1); // O(1) cover hit!

        /* Second demand set with 2 old + 2 new bits: only checks 2 new bits, keeps cover_epoch and oldest dirty=10! */
        g_checked_bits_total = 0; g_checked_word_iters = 0;
        assert(sim_need_pass(&slot, need2, WORDS, &h2, 0) == 0);
        assert(g_checked_bits_total == 2); // skipped the 2 already-validated bits!
        assert(g_checked_word_iters == 2); // hint-guided: only 2 words, not 64!
        assert(slot.cover_epoch == ep0);   // did not invalidate h1's cover_epoch!
        assert(slot.dirty == 10);          // oldest dirty preserved!
        assert(sim_need_pass(&slot, need1, WORDS, &h1, 0) == 1); // h1 STILL O(1) covered!

        /* Flip once=0 at dirty=25: slot.dirty (10) != g_dirty (25), MUST immediately invalidate! */
        g_once = 0;
        g_checked_bits_total = 0;
        assert(sim_need_pass(&slot, need1, WORDS, &h1, 0) == 0);
        assert(g_checked_bits_total == 2);
        assert(slot.cover_epoch == ep0 + 1);
        assert(slot.dirty == 25);

        /* 2b. Whole-table incremental refresh (!need, !full, same sub) with once=1 + unrelated reg bump
           must NOT advance slot.dirty (cpu_mask was skipped), so once 1->0 later still invalidates! */
        g_once = 1; g_sub++; g_dirty = 40;
        assert(sim_need_pass(&slot, NULL, WORDS, NULL, 0) == 0); // full refresh at sub+1 -> dirty=40
        assert(slot.dirty == 40 && !slot.partial);
        g_rev++; g_dirty = 55; // unrelated registration + CPU dirty in same submission
        assert(sim_need_pass(&slot, NULL, WORDS, NULL, 0) == 0); // incremental (!full, !need, same sub)
        assert(slot.dirty == 40); // MUST retain older dirty=40!
        g_once = 0;
        assert(!sim_valid(&slot)); // once 1->0 immediately sees dirty 40 != 55!
        assert(sim_need_pass(&slot, NULL, WORDS, NULL, 0) == 0);
        assert(slot.dirty == 55);

        /* 3. storage_revision retry resets slot->ser=0 so all bits are rechecked */
        g_once = 1; g_sub++;
        assert(sim_need_pass(&slot, need1, WORDS, &h1, 0) == 0);
        g_checked_bits_total = 0;
        assert(sim_need_pass(&slot, need2, WORDS, &h2, 1) == 0);
        // First pass checked 2 new bits, retry cleared slot->ser=0 and checked all 4 bits -> 6 total
        assert(g_checked_bits_total == 6);
        assert((slot.valid_mask[0] & need2[0]) == need2[0] && (slot.valid_mask[17] & need2[17]) == need2[17]);

        /* 4. NvPoolHint shared whole-table cover & invalidation on table mutation */
        NSMutableData *ids = [NSMutableData dataWithLength:WORDS * 8];
        uint64_t *ib = ids.mutableBytes;
        ib[0] = 0x7; ib[3] = 0x10;
        NvPoolHint *wh = pool_hint_whole_new();
        assert(wh->hint.nnz == -1 && (ib[0] & 1));
        assert(sim_need_pass(&slot, ib, WORDS, &wh->hint, 0) == 0);
        // Second shader sharing the same NvPoolHint hits O(1) cover!
        assert(sim_need_pass(&slot, ib, WORDS, &wh->hint, 0) == 1);
        // Table mutation creates a new NvPoolHint: cover_slot is NULL -> must validate new bit
        NSMutableData *ids2 = [ids mutableCopy];
        ((uint64_t *)ids2.mutableBytes)[4] = 0x2;
        NvPoolHint *wh2 = pool_hint_whole_new();
        assert(wh2->hint.cover_slot == NULL);
        assert(sim_need_pass(&slot, ids2.bytes, WORDS, &wh2->hint, 0) == 0);
        assert(sim_need_pass(&slot, ids2.bytes, WORDS, &wh2->hint, 0) == 1);

        /* 5. Out-of-bounds hint word safely falls back to full scan */
        pool_need_hint bad_h = {.nnz = 1, .w = {WORDS + 5}};
        g_sub++;
        g_checked_bits_total = 0; g_checked_word_iters = 0;
        assert(sim_need_pass(&slot, need1, WORDS, &bad_h, 0) == 0);
        assert(g_checked_word_iters == WORDS && g_checked_bits_total == 2);

        free(slot.valid_mask);
    }
    return 0;
}
'''


class OotPoolHotpath(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.src = MTL.read_text()

    def test_oot_pool_validate_once_default_and_override(self):
        fn = _extract_fn(
            self.src,
            'static int descriptor_pool_once(void) {',
            'static int descriptor_pool_matches(',
        )
        self.assertIn('#ifdef GAME_OOT', fn)
        self.assertIn('v=e?atoi(e)!=0:1;', fn)
        self.assertIn('#else', fn)
        self.assertIn('v=e?atoi(e)!=0:0;', fn)
        self.assertIn('return v&&tex_check_once();', fn)

    def test_mtl_tex_release_single_lock_and_single_bump(self):
        fn = _extract_fn(
            self.src,
            'void mtl_tex_release(tex_t *t) {',
            '/* TOTK (2026-10-17):',
        )
        self.assertEqual(fn.count('pthread_mutex_lock(&g_smu)'), 1)
        self.assertEqual(fn.count('pthread_mutex_unlock(&g_smu)'), 1)
        self.assertEqual(fn.count('ser_bump_locked(t->serial)'), 1)
        self.assertIn('if (del) serial_del_locked(t->serial);', fn)
        self.assertIn('totk_serial_add(&g_dead_serial, t->serial);', fn)
        # BOTW_TEX_RELEASE_KEEP must stay outside g_smu
        self.assertLess(fn.index('BOTW_TEX_RELEASE_KEEP(t->serial)'), fn.index('pthread_mutex_lock(&g_smu)'))
        self.assertNotIn('serial_del(t->serial)', fn)

    def test_descriptor_pool_need_zero_alloc_and_valid_mask_skip(self):
        fn = _extract_fn(
            self.src,
            'static uint64_t descriptor_pool_gpu_need_c(',
            'static uint64_t descriptor_pool_gpu(',
        )
        self.assertIn('uint64_t *changed=need?NULL:calloc(words,sizeof *changed)', fn)
        self.assertNotIn('memcpy(changed,need', fn)
        self.assertIn('int same=!replace&&slot->reg==reg&&slot->ser==ser&&(once||slot->dirty==dirty)', fn)
        self.assertIn('g_descriptor_pool_reasons[4]+=!replace&&!samp&&!once&&slot->dirty!=dirty;', fn)
        self.assertIn('need?(same&&slot->valid_mask?(need[w]&~slot->valid_mask[w]):need[w]):changed[w]', fn)
        self.assertIn('int dirty_fresh=!once||replace||(!need?(full||slot->sub!=g_sub_serial):!same);', fn)
        self.assertIn('if(dirty_fresh)slot->dirty=dirty;', fn)
        self.assertIn('slot->partial=need!=NULL&&!(same&&!slot->partial);', fn)
        self.assertIn('int use_hint=need&&h&&h->nnz>=0;', fn)

    def test_pool_demand_prepare_zero_alloc_whole_and_lazy_memo(self):
        fn = _extract_fn(
            self.src,
            'static void pool_demand_prepare(NvShader *sh) {',
            'static const uint64_t *pool_demand_for(',
        )
        self.assertIn('int hitw=(memo_ok&&memo&&memo->clock)?pool_memo_lookup(', fn)
        self.assertIn('if(!memo)sh->pool_memo[k]=memo=[NvPoolMemo new];', fn)
        self.assertIn('(((const uint64_t *)input->ids.bytes)[0]&1)', fn)
        self.assertIn('sh->pool_hint_hold[b->aid]=shared_hint;', fn)
        self.assertIn('sh->pool_hint[b->aid]=&shared_hint->hint;', fn)
        self.assertIn('pool_memo_reader reader={.shader=sh,.n=0,.want=memo_ok,.valid=1};', fn)
        self.assertNotIn('[NSMutableData data]', fn)

    def test_pool_ids_hint_invalidation(self):
        fn = _extract_fn(
            self.src,
            'static void pool_input_ids(pool_input *p,const p_bind_buf *u,int n) {',
            '/* OOT (2026-11-08): captures of a handle table',
        )
        self.assertIn('if(changed)m->ids_hint=pool_hint_whole_new();', fn)
        # Union (!exact) in-place update must NOT attach a shared NvPoolHint (mutable bitmap)
        self.assertIn('m->ids_hint=nil;p->ids=m->ids;p->ids_hint=nil;', fn)
        self.assertIn('p->ids=d;p->ids_hint=exact?pool_hint_whole_new():nil;p->n=n;', fn)
        self.assertIn(',[d mutableCopy],nil,nil,nil};p->ids=m->ids;p->ids_hint=nil;', fn)

    @unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS with clang')
    def test_compiled_behavioral_probe_asan_ubsan(self):
        with tempfile.TemporaryDirectory() as folder:
            src_path = Path(folder) / 'probe.m'
            bin_path = Path(folder) / 'probe'
            src_path.write_text(PROBE_OBJC)
            subprocess.run(
                [
                    'xcrun', 'clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fobjc-arc', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-framework', 'Foundation', str(src_path), '-o', str(bin_path),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            res = subprocess.run([str(bin_path)], capture_output=True, text=True, timeout=30)
            self.assertEqual(res.returncode, 0, res.stderr)


if __name__ == '__main__':
    unittest.main()
