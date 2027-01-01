"""Direct-dispatch driver-bank c0 (NVN_RB_DRV0) raw-write proofs and same-grid retry cap.

Covers:
1. nvn_raw_write_auto.inc passes the immutable 0xA00 arena copy of NVN_RB_DRV0 ("cp_c0")
   for direct compute dispatches, keyed by its unique arg_id, allowing oot_write_proof.dylib
   to prove storage-table-backed raw-write shaders without shader retranslation.
2. nvn_raw_write_domain.inc raw_write_guards_match validates NVN_RB_DRV0 guards strictly
   when stage==5, g_dispatch_domain_direct, !g_dispatch_indirect.buffer, arg_id matches,
   reg==0, off+4<=0xA00, and slots[aid] is arena-frozen.
3. nvn_raw_write_auto.inc stops retrying a shader at the same dispatch grid after 2
   consecutive identical failure reasons (eliminating 16x background CPU retry storms on
   frame-varying uniform blocks), while still allowing distinct grids to be attempted.
"""
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
AUTO = NVN / 'nvn_raw_write_auto.inc'
DOMAIN = NVN / 'nvn_raw_write_domain.inc'
MTL = NVN / 'nvn_mtl.m'

PROBE_OBJC = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>

enum { NVN_RB_CBUF = 1, NVN_RB_UBOP = 2, NVN_RB_DRV0 = 3, NVN_REFL_MAXB = 64 };
typedef struct { int kind, reg, aid; } nvn_rbind;
typedef struct { uint64_t addr, size; } p_bind_buf;

static p_bind_buf S_ubo[6][16];
static int g_dispatch_domain_direct = 1;
static void *g_dispatch_indirect_buf = NULL;

static uint8_t g_arena[0x2000];
static const uint64_t ARENA_GPU = 0x10000000ull;

static const uint8_t *bound_uniform_bytes(uint64_t gpu, size_t size, id original) {
    (void)original;
    if (gpu >= ARENA_GPU && gpu - ARENA_GPU <= sizeof(g_arena) && size <= sizeof(g_arena) - (gpu - ARENA_GPU))
        return g_arena + (gpu - ARENA_GPU);
    return NULL;
}

@interface FakeShader : NSObject { @public
    int nb;
    nvn_rbind b[NVN_REFL_MAXB];
    NSString *last_err;
    NSArray *last_grid;
    int same_err;
    NSMutableSet *failed_grids;
} @end
@implementation FakeShader @end

static int raw_write_guards_match(FakeShader *sh, NSArray *guards, int stage, const uint64_t *slots, int resolved) {
    for (NSDictionary *g in guards) {
        uint64_t reg = [g[@"reg"] unsignedLongLongValue], off = [g[@"offset"] unsignedLongLongValue], word = [g[@"word"] unsignedLongLongValue];
        if (reg >= 16 || off > 65532 || off % 4 || word > UINT32_MAX) return 0;
        int matched = 0;
        NSNumber *arg = g[@"arg_id"];
        if (arg && arg.unsignedLongLongValue >= NVN_REFL_MAXB) return 0;
        for (int i = 0; i < resolved; i++) {
            const nvn_rbind *b = &sh->b[i];
            if (b->aid >= NVN_REFL_MAXB) continue;
            if (arg) {
                if ((uint64_t)b->aid != arg.unsignedLongLongValue) continue;
                if (b->kind == NVN_RB_DRV0) {
                    if (stage != 5 || !g_dispatch_domain_direct || g_dispatch_indirect_buf || reg != 0 || off + 4 > 0xA00) continue;
                    const uint8_t *bytes = bound_uniform_bytes(slots[b->aid], 0xA00, nil);
                    uint32_t actual = 0; if (!bytes) return 0; memcpy(&actual, bytes + off, 4); if (actual != word) return 0; matched = 1; continue;
                }
                if (b->kind != NVN_RB_CBUF || (uint64_t)b->reg != reg) continue;
            } else if ((uint64_t)b->reg != reg || (b->kind != NVN_RB_CBUF && b->kind != NVN_RB_UBOP)) continue;
            const p_bind_buf *u = &S_ubo[stage][reg]; if (u->size < off + 4 || u->size > 65536) return 0;
            const uint8_t *bytes = bound_uniform_bytes(slots[b->aid], (size_t)u->size, nil);
            uint32_t actual = 0; if (!bytes) return 0; memcpy(&actual, bytes + off, 4); if (actual != word) return 0; matched = 1;
        }
        if (!matched) return 0;
    }
    return 1;
}

static void record_failure(FakeShader *sh, NSString *err, NSArray *grid) {
    if ([err isEqualToString:sh->last_err] && [grid isEqualToArray:sh->last_grid]) sh->same_err++;
    else { sh->last_err = err; sh->last_grid = grid; sh->same_err = 1; }
    if (sh->same_err >= 2) {
        if (!sh->failed_grids) sh->failed_grids = [NSMutableSet set];
        [sh->failed_grids addObject:grid];
    }
}

int main(void) {
    @autoreleasepool {
        memset(g_arena, 0, sizeof(g_arena));
        uint32_t ubo_val = 0x11223344u, drv_hi = 123u;
        memcpy(g_arena + 0x000, &ubo_val, 4);        // cbuf reg=0 at offset 0
        memcpy(g_arena + 0x400 + 0x314, &drv_hi, 4); // drv0 bank at offset 0x400, word at 0x314

        FakeShader *sh = [FakeShader new];
        sh->nb = 2;
        sh->b[0] = (nvn_rbind){.kind = NVN_RB_CBUF, .reg = 0, .aid = 1};
        sh->b[1] = (nvn_rbind){.kind = NVN_RB_DRV0, .reg = 0, .aid = 5};
        S_ubo[5][0] = (p_bind_buf){.addr = 0x1000, .size = 64};
        uint64_t slots[NVN_REFL_MAXB] = {0};
        slots[1] = ARENA_GPU + 0x000;
        slots[5] = ARENA_GPU + 0x400;

        /* 1. Combined cbuf (reg=0, aid=1) + drv0 (reg=0, aid=5) must not collide and both must match */
        NSArray *guards = @[
            @{@"reg": @0, @"arg_id": @1, @"offset": @0, @"word": @(ubo_val)},
            @{@"reg": @0, @"arg_id": @5, @"offset": @0x314, @"word": @(drv_hi)},
        ];
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 1);

        /* 2. Mutating drv0 word rejects */
        uint32_t bad = 124u; memcpy(g_arena + 0x400 + 0x314, &bad, 4);
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        memcpy(g_arena + 0x400 + 0x314, &drv_hi, 4);

        /* 3. Indirect dispatch rejects drv0 */
        g_dispatch_domain_direct = 0;
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        g_dispatch_domain_direct = 1;
        g_dispatch_indirect_buf = (void *)1;
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        g_dispatch_indirect_buf = NULL;

        /* 4. Non-arena drv0 address (e.g. zero_bank / live pool) fails closed */
        slots[5] = 0x99990000ull;
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        slots[5] = ARENA_GPU + 0x400;

        /* 5. Missing arg_id must never match drv0 */
        NSArray *no_arg = @[@{@"reg": @0, @"offset": @0x314, @"word": @(drv_hi)}];
        assert(raw_write_guards_match(sh, no_arg, 5, slots, 2) == 0);

        /* 6. Out-of-bounds offset (> 0xA00) rejects drv0 */
        NSArray *oob = @[@{@"reg": @0, @"arg_id": @5, @"offset": @0xA00, @"word": @0}];
        assert(raw_write_guards_match(sh, oob, 5, slots, 2) == 0);

        /* 7. Same-grid consecutive identical failure cap stops retries on that grid but allows other grids */
        NSArray *g1 = @[@292, @1, @1], *g2 = @[@512, @1, @1];
        record_failure(sh, @"unbounded write address at call 19604 high=6855", g1);
        assert(![sh->failed_grids containsObject:g1]);
        record_failure(sh, @"unbounded write address at call 19604 high=6855", g1);
        assert([sh->failed_grids containsObject:g1]);
        assert(![sh->failed_grids containsObject:g2]);
        // Distinct error on g2 resets streak to 1 and does not immediately block g2
        record_failure(sh, @"unbounded write address at call 19604 high=6855", g2);
        assert(![sh->failed_grids containsObject:g2]);
        record_failure(sh, @"other error", g2);
        assert(![sh->failed_grids containsObject:g2]);
        record_failure(sh, @"other error", g2);
        assert([sh->failed_grids containsObject:g2]);
    }
    return 0;
}
'''


class OotRawWriteDrv0(unittest.TestCase):
    def test_drv0_input_and_retry_cap_in_auto(self):
        src = AUTO.read_text()
        self.assertIn('if(!have_c0&&!g_dispatch_indirect.buffer){', src)
        self.assertIn('if(b->kind!=NVN_RB_DRV0||b->aid<0||b->aid>=NVN_REFL_MAXB)continue;', src)
        self.assertIn('bound_uniform_bytes(slots[b->aid],0xA00,nil)', src)
        self.assertIn('[NSMapTable weakToStrongObjectsMapTable]', src)
        self.assertIn('if(fs&&[fs->failed_grids containsObject:grid_key])return nil;', src)
        self.assertIn('if(fs->same_err>=2){', src)

    def test_drv0_guard_matching_in_domain(self):
        src = DOMAIN.read_text()
        self.assertIn('if(b->kind==NVN_RB_DRV0){', src)
        self.assertIn('if(stage!=5||!g_dispatch_domain_direct||g_dispatch_indirect.buffer||reg!=0||off+4>0xA00)continue;', src)
        self.assertIn('bound_uniform_bytes(slots[b->aid],0xA00,nil)', src)

    def test_auto_fail_state_uses_weak_map_no_mtl_struct_coupling(self):
        src = AUTO.read_text()
        self.assertIn('@interface NvRawWriteAutoFail : NSObject', src)
        self.assertIn('NSMapTable<NvShader *, NvRawWriteAutoFail *> *g_raw_write_auto_fails;', src)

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
