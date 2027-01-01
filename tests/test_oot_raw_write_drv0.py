"""Direct-dispatch driver-bank c0 (NVN_RB_DRV0) raw-write proofs and per-grid retry cap.

Extracts and compiles the production guard/uniqueness/retry-tracking functions directly
from shared/third_party/d2r_gfx/gfx/nvn/nvn_raw_write_domain.inc and nvn_raw_write_auto.inc
under ASan+UBSan (-Wall -Wextra -Werror -fobjc-arc) to test:
1. NVN_RB_DRV0 guard matching: arena-frozen 0xA00 bank, strict arg_id match, direct-dispatch
   only, no collision with user cbuf reg==0, rejection of non-arena/indirect/OOB/missing-arg_id,
   and full-table arg_id uniqueness (rejecting duplicate arg_id bindings after NVN_RB_GMEML).
2. Per-grid consecutive identical-error retry cap backed by NSMapTable weakToStrongObjectsMapTable:
   interleaved Grid A / Grid B failures track independently without resetting each other,
   distinct errors reset only that grid's streak, success clears the streak, and shader
   deallocation drops the weak entry cleanly.
"""
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'
AUTO = NVN / 'nvn_raw_write_auto.inc'
DOMAIN = NVN / 'nvn_raw_write_domain.inc'


def _slice(src: str, start_marker: str, end_marker: str) -> str:
    start = src.index(start_marker)
    end = src.index(end_marker, start)
    return src[start:end]


PROBE_HEADER = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>

enum { NVN_RB_CBUF = 1, NVN_RB_UBOP = 2, NVN_RB_DRV0 = 3, NVN_REFL_MAXB = 64 };
typedef struct { uint8_t kind, reg, aid; } nvn_rbind;
typedef struct { int nb; nvn_rbind b[NVN_REFL_MAXB]; } nvn_refl;
typedef struct { uint64_t addr, size; } p_bind_buf;
typedef struct { p_bind_buf ubo[6][16]; } state_t;
typedef struct { id buffer; } indirect_t;

static state_t S;
static int g_dispatch_domain_direct = 1;
static indirect_t g_dispatch_indirect;

static uint8_t g_arena[0x2000];
static const uint64_t ARENA_GPU = 0x10000000ull;

static const uint8_t *bound_uniform_bytes(uint64_t gpu, size_t size, id original) {
    (void)original;
    if (gpu >= ARENA_GPU && gpu - ARENA_GPU <= sizeof(g_arena) && size <= sizeof(g_arena) - (gpu - ARENA_GPU))
        return g_arena + (gpu - ARENA_GPU);
    return NULL;
}

@interface NvShader : NSObject { @public nvn_refl rf; } @end
@implementation NvShader @end
'''

PROBE_MAIN = r'''
int main(void) {
    @autoreleasepool {
        memset(g_arena, 0, sizeof(g_arena));
        uint32_t ubo_val = 0x11223344u, drv_hi = 123u;
        memcpy(g_arena + 0x000, &ubo_val, 4);        // cbuf reg=0 at offset 0
        memcpy(g_arena + 0x400 + 0x314, &drv_hi, 4); // drv0 bank at offset 0x400, word at 0x314

        NvShader *sh = [NvShader new];
        sh->rf.nb = 2;
        sh->rf.b[0] = (nvn_rbind){.kind = NVN_RB_CBUF, .reg = 0, .aid = 1};
        sh->rf.b[1] = (nvn_rbind){.kind = NVN_RB_DRV0, .reg = 0, .aid = 5};
        S.ubo[5][0] = (p_bind_buf){.addr = 0x1000, .size = 64};
        uint64_t slots[NVN_REFL_MAXB] = {0};
        slots[1] = ARENA_GPU + 0x000;
        slots[5] = ARENA_GPU + 0x400;

        /* 1. Combined cbuf (reg=0, aid=1) + drv0 (reg=0, aid=5) must not collide and both must match */
        NSArray *guards = @[
            @{@"reg": @0, @"arg_id": @1, @"offset": @0, @"word": @(ubo_val)},
            @{@"reg": @0, @"arg_id": @5, @"offset": @0x314, @"word": @(drv_hi)},
        ];
        assert(raw_write_unique_aid(sh, 5) == 1);
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 1);

        /* 2. Duplicate arg_id AFTER resolved (e.g. after NVN_RB_GMEML) MUST reject DRV0 */
        sh->rf.nb = 3;
        sh->rf.b[2] = (nvn_rbind){.kind = NVN_RB_CBUF, .reg = 2, .aid = 5};
        assert(raw_write_unique_aid(sh, 5) == 0);
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        sh->rf.nb = 2;
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 1);

        /* 3. Mutating drv0 word rejects */
        uint32_t bad = 124u; memcpy(g_arena + 0x400 + 0x314, &bad, 4);
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        memcpy(g_arena + 0x400 + 0x314, &drv_hi, 4);

        /* 4. Indirect dispatch rejects drv0 */
        g_dispatch_domain_direct = 0;
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        g_dispatch_domain_direct = 1;
        g_dispatch_indirect.buffer = [NSObject new];
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        g_dispatch_indirect.buffer = nil;

        /* 5. Non-arena drv0 address (e.g. zero_bank / live pool) fails closed */
        slots[5] = 0x99990000ull;
        assert(raw_write_guards_match(sh, guards, 5, slots, 2) == 0);
        slots[5] = ARENA_GPU + 0x400;

        /* 6. Missing arg_id must never match drv0 */
        NSArray *no_arg = @[@{@"reg": @0, @"offset": @0x314, @"word": @(drv_hi)}];
        assert(raw_write_guards_match(sh, no_arg, 5, slots, 2) == 0);

        /* 7. Out-of-bounds offset (>= 0xA00) rejects drv0 */
        NSArray *oob = @[@{@"reg": @0, @"arg_id": @5, @"offset": @0xA00, @"word": @0}];
        assert(raw_write_guards_match(sh, oob, 5, slots, 2) == 0);

        /* 8. Real NSMapTable per-grid tracking: interleaved A/B/A/B blocks BOTH grids on their 2nd failure */
        NSArray *gA = @[@292, @1, @1], *gB = @[@512, @1, @1], *gC = @[@64, @1, @1];
        NSString *err1 = @"unbounded write address at call 19604 high=6855";
        NSString *err2 = @"other error";
        assert(raw_write_auto_grid_blocked(sh, gA) == 0);
        assert(raw_write_auto_note_result(sh, 0, err1, gA) == 0);
        assert(raw_write_auto_note_result(sh, 0, err1, gB) == 0);
        assert(raw_write_auto_grid_blocked(sh, gA) == 0 && raw_write_auto_grid_blocked(sh, gB) == 0);
        // Interleaved second failure for A blocks A without resetting B
        assert(raw_write_auto_note_result(sh, 0, err1, gA) == 2);
        assert(raw_write_auto_grid_blocked(sh, gA) == 1 && raw_write_auto_grid_blocked(sh, gB) == 0);
        // Interleaved second failure for B immediately blocks B too
        assert(raw_write_auto_note_result(sh, 0, err1, gB) == 2);
        assert(raw_write_auto_grid_blocked(sh, gB) == 1);

        /* 9. Distinct error or success resets only that grid's streak */
        assert(raw_write_auto_note_result(sh, 0, err1, gC) == 0);
        assert(raw_write_auto_note_result(sh, 0, err2, gC) == 0);
        assert(raw_write_auto_grid_blocked(sh, gC) == 0);
        assert(raw_write_auto_note_result(sh, 1, nil, gC) == 0);
        assert(raw_write_auto_note_result(sh, 0, err2, gC) == 0);
        assert(raw_write_auto_grid_blocked(sh, gC) == 0);
        assert(raw_write_auto_note_result(sh, 0, err2, gC) == 2);
        assert(raw_write_auto_grid_blocked(sh, gC) == 1);

        /* 10. Weak map drops deallocated shader cleanly */
        __weak NvShader *wtemp = nil;
        @autoreleasepool {
            NvShader *temp = [NvShader new];
            wtemp = temp;
            assert(raw_write_auto_note_result(temp, 0, err1, gA) == 0);
            assert(raw_write_auto_note_result(temp, 0, err1, gA) == 2);
            assert(raw_write_auto_grid_blocked(temp, gA) == 1);
            temp = nil;
        }
        assert(wtemp == nil);
        int live_keys = 0;
        for (NvShader *k in g_raw_write_auto_fails) { assert(k == sh); live_keys++; }
        assert(live_keys == 1);
        assert([g_raw_write_auto_fails objectForKey:sh] != nil);
    }
    return 0;
}
'''


class OotRawWriteDrv0(unittest.TestCase):
    def test_drv0_input_and_retry_cap_in_auto(self):
        src = AUTO.read_text()
        self.assertIn('if(!have_c0&&!g_dispatch_indirect.buffer){', src)
        self.assertIn('if(b->kind!=NVN_RB_DRV0||b->aid<0||b->aid>=NVN_REFL_MAXB||!raw_write_unique_aid(sh,b->aid))continue;', src)
        self.assertIn('bound_uniform_bytes(slots[b->aid],0xA00,nil)', src)
        self.assertIn('[NSMapTable weakToStrongObjectsMapTable]', src)
        self.assertIn('if(raw_write_auto_grid_blocked(sh,grid_key))return nil;', src)
        self.assertIn('int blocked=raw_write_auto_note_result(sh,0,err,grid);', src)

    def test_drv0_guard_matching_in_domain(self):
        src = DOMAIN.read_text()
        self.assertIn('static int raw_write_unique_aid(NvShader *sh,int aid)', src)
        self.assertIn('if(b->kind==NVN_RB_DRV0){', src)
        self.assertIn('if(stage!=5||!g_dispatch_domain_direct||g_dispatch_indirect.buffer||reg!=0||off+4>0xA00||!raw_write_unique_aid(sh,b->aid))continue;', src)
        self.assertIn('bound_uniform_bytes(slots[b->aid],0xA00,nil)', src)

    @unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS with clang')
    def test_compiled_production_functions_asan_ubsan(self):
        domain_src = DOMAIN.read_text()
        auto_src = AUTO.read_text()
        guard_fns = _slice(
            domain_src,
            'static int raw_write_unique_aid(',
            'static int raw_write_domain_match(',
        )
        fail_fns = _slice(
            auto_src,
            '@interface NvRawWriteAutoFail : NSObject',
            'static dispatch_queue_t raw_write_auto_queue(',
        )
        probe_src = PROBE_HEADER + '\n' + guard_fns + '\n' + fail_fns + '\n' + PROBE_MAIN
        with tempfile.TemporaryDirectory() as folder:
            src_path = Path(folder) / 'probe.m'
            bin_path = Path(folder) / 'probe'
            src_path.write_text(probe_src)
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
