"""iOS working-set eviction limits, shader-code pool residency exclusion, and
shared open-archive LRU cap tests.

Verifies:
  1. games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m:
     - Enables NVN_FILE_WIRE, res_over_working_set, and multi-threaded iOS warm-up
       for TARGET_OS_IPHONE && GAME_TOTK_RT alongside GAME_OOT.
     - Preserves full mip chains on iOS for NS1 (mip_drop_of #elif TARGET_OS_IPHONE
       returns 0, no return 1).
     - Tunes res_over_working_set() (90% -> 82% on <6 GiB GAME_TOTK_RT, reporting
       actual live - cap excess), pkg_purge_idle() (60 submissions on <6 GiB), and
       pkg_evict_sweep() (low/high/crit thresholds, tighter residency idle age
       comparing live - cap excess against 128 MiB, invoking par_evict_pressure()).
     - Keeps macOS behavior untouched.
  2. games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c:
     - Extends shader-code pool residency exclusion in nvnMemoryPoolGetBufferAddress
       to TARGET_OS_IPHONE && GAME_TOTK_RT.
  3. shared/third_party/d2r_gfx/gfx/nvn/totk_pipeline_archive.h:
     - Adaptive iOS GAME_TOTK_RT open-archive LRU cap (<6 GiB -> 128, >=6 GiB -> 256,
       TOTK_PAR_OPEN_MAX still overrides; macOS stays 256).
     - Keeps open-archive LRU active during iOS NS2 warm-up (g_par_lru_live = 1)
       while honoring TOTK_PAR_CLOSE=0 in both par_open_note() and par_evict_pressure().
     - par_evict_pressure() trim helper (LRU eviction, releases outside g_par_mu,
       idempotent) and non-LRU no-op stub.
  4. Compiled ObjC behavioral probes executing the exact extracted production functions.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
SHARED_NVN = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'


def function_def(source: str, sig: str) -> str:
    """Return full function definition starting at sig through its matching closing brace."""
    pos = 0
    while True:
        idx = source.index(sig, pos)
        eol = source.index('\n', idx)
        if '{' in source[idx:eol]:
            break
        pos = eol + 1
    start = source.index('{', idx)
    depth = 0
    for i in range(start, len(source)):
        ch = source[i]
        if ch == '{':
            depth += 1
        elif ch == '}':
            depth -= 1
            if depth == 0:
                return source[idx:i + 1]
    raise AssertionError(f'unclosed function {sig}')


def function_body(source: str, sig: str) -> str:
    defn = function_def(source, sig)
    return defn[defn.index('{'):]


class IosWorkingSetArchiveLruSourceTests(unittest.TestCase):
    nvn_mtl = (NVN / 'nvn_mtl.m').read_text()
    hle_nvn = (NVN / 'hle_nvn.c').read_text()
    par = (SHARED_NVN / 'totk_pipeline_archive.h').read_text()

    def test_nvn_metal_and_archive_ios_hooks_enabled_for_totk_rt(self):
        self.assertIn(
            '#if TARGET_OS_IPHONE && (defined(GAME_OOT) || defined(GAME_TOTK_RT))\n#define NVN_FILE_WIRE 1',
            self.nvn_mtl,
        )
        cap = function_body(self.nvn_mtl, 'static uint64_t res_over_working_set(uint64_t *excess_out) {')
        self.assertIn('#if TARGET_OS_IPHONE && (defined(GAME_OOT) || defined(GAME_TOTK_RT))', cap)
        warm = function_body(self.nvn_mtl, 'static int warm_threads(void) {')
        self.assertIn('#if TARGET_OS_IPHONE && (defined(GAME_OOT) || defined(GAME_TOTK_RT))', warm)
        self.assertIn(
            '#if defined(GAME_OOT) || (TARGET_OS_IPHONE && defined(GAME_TOTK_RT))',
            self.hle_nvn,
        )
        self.assertIn(
            '#if defined(GAME_OOT) || defined(GAME_TOTK2) || defined(GAME_BOTW2) || (TARGET_OS_IPHONE && defined(GAME_TOTK_RT))',
            self.par,
        )
        self.assertIn('#if TARGET_OS_IPHONE\nstatic int g_par_lru_live = 1;', self.par)

    def test_pipeline_archive_adaptive_cap_and_pressure_trim(self):
        cap_ws = function_def(self.par, 'static NSUInteger par_open_cap_for_ws(uint64_t ws, const char *e) {')
        self.assertIn('#if TARGET_OS_IPHONE && defined(GAME_TOTK_RT)', cap_ws)
        self.assertIn('6ull << 30', cap_ws)
        self.assertIn('? 128 : 256', cap_ws)
        self.assertIn('const long dflt = 256;', cap_ws)

        cap_fn = function_def(self.par, 'static NSUInteger par_open_cap(void) {')
        self.assertIn('recommendedMaxWorkingSetSize', cap_fn)
        self.assertIn('getenv("TOTK_PAR_OPEN_MAX")', cap_fn)

        note = function_body(self.par, 'static void par_open_note(NSString *name) {')
        self.assertIn('par_open_cap()', note)
        self.assertIn('if (par_close_off()) return;', note)

        trim = function_def(self.par, '__attribute__((unused)) static NSUInteger par_evict_pressure(void) {')
        self.assertIn('pthread_mutex_lock(&g_par_mu);', trim)
        self.assertIn('pthread_mutex_unlock(&g_par_mu);', trim)
        self.assertIn('if (!g_par_lru_live || par_close_off()) { pthread_mutex_unlock(&g_par_mu); return 0; }', trim)
        self.assertIn('[g_par_open removeObjectForKey:old];', trim)
        # Releases MTLBinaryArchive references outside g_par_mu
        self.assertGreater(trim.rindex('dropped = nil;'), trim.rindex('pthread_mutex_unlock(&g_par_mu);'))
        # Non-LRU builds keep a clean no-op stub
        self.assertIn('__attribute__((unused)) static NSUInteger par_evict_pressure(void) { return 0; }', self.par)

    def test_nvn_mtl_preserves_full_mips_and_tunes_low_working_set(self):
        # Preserve full mip chains on iOS for NS1 Zelda
        mip = function_body(self.nvn_mtl, 'static unsigned mip_drop_of(const tex_t *t) {')
        ios_other = mip[mip.index('#elif TARGET_OS_IPHONE'):mip.index('#elif defined(GAME_OOT)')]
        self.assertIn('return 0;', ios_other)
        self.assertNotIn('return 1', ios_other)

        # res_over_working_set tunes <6 GiB GAME_TOTK_RT while preserving OOT/macOS invariants
        res = function_body(self.nvn_mtl, 'static uint64_t res_over_working_set(uint64_t *excess_out) {')
        ios_res, mac_res = res.split('#else', 1)
        self.assertIn('strtoull(e, NULL, 10) : 95;', ios_res)
        self.assertIn('#if defined(GAME_TOTK_RT)', ios_res)
        self.assertIn('ws < (6ull << 30)', ios_res)
        self.assertIn('pct = 90; gap = 8;', ios_res)
        self.assertIn('if (excess_out) *excess_out = live - cap;', ios_res)
        self.assertIn('return 0;', mac_res)

        # pkg_purge_idle lowers idle threshold to 60 on <6 GiB iOS GAME_TOTK_RT
        purge = function_body(self.nvn_mtl, 'static void pkg_purge_idle(void) {')
        self.assertIn('const uint64_t purge_idle = ios_low_working_set() ? 60u : PURGE_IDLE;', purge)
        self.assertIn('pk->used + purge_idle > g_sub_serial', purge)

        # pkg_evict_sweep tunes <6 GiB thresholds & idle ages and trims open archives when over working set
        sweep = function_body(self.nvn_mtl, 'static void pkg_evict_sweep(void) {')
        self.assertIn('over = res_over_working_set(&excess);', sweep)
        self.assertIn('if (over) par_evict_pressure();', sweep)
        self.assertIn('excess >= (128ull << 20) ? EVICT_IDLE_CRIT : 30u', sweep)
        self.assertIn('ios_low_working_set()', sweep)
        self.assertIn('low_ws ? 280 : 250', sweep)
        self.assertIn('low_ws ? 400 : 350', sweep)
        self.assertIn('low_ws ? 180 : 150', sweep)
        # par_evict_pressure is invoked before taking registry_lock / g_smu
        self.assertLess(sweep.index('par_evict_pressure()'), sweep.index('registry_lock();'))


class IosWorkingSetArchiveLruBehaviorTests(unittest.TestCase):
    par = (SHARED_NVN / 'totk_pipeline_archive.h').read_text()

    def test_pipeline_archive_cap_and_pressure_trim_probe(self):
        """Compile and run the exact extracted par_open_cap_for_ws / par_open_note / par_evict_pressure."""
        cap_ws = function_def(self.par, 'static NSUInteger par_open_cap_for_ws(uint64_t ws, const char *e) {')
        cap_fn = function_def(self.par, 'static NSUInteger par_open_cap(void) {')
        note_fn = function_def(self.par, 'static void par_open_note(NSString *name) {')
        trim_fn = function_def(self.par, '__attribute__((unused)) static NSUInteger par_evict_pressure(void) {')

        probe = f'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

@protocol MTLBinaryArchive <NSObject>
@end
@interface FakeArchive : NSObject <MTLBinaryArchive>
@end
@implementation FakeArchive
@end
@interface FakeDevice : NSObject
@property (nonatomic) uint64_t recommendedMaxWorkingSetSize;
@end
@implementation FakeDevice
@end

static FakeDevice *g_dev;
static pthread_mutex_t g_par_mu = PTHREAD_MUTEX_INITIALIZER;
static NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *g_par_open;
static NSMutableArray<NSString *> *g_par_open_lru;
static uint64_t g_par_open_closed;
static int g_par_on = 1;
static void mlog_sink(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mlog_sink(const char *fmt, ...) {{ (void)fmt; }}
#define MLOG(...) mlog_sink(__VA_ARGS__)

#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 1
#define GAME_TOTK_RT 1

{cap_ws}
{cap_fn}
{note_fn}
{trim_fn}

int main(void) {{
    @autoreleasepool {{
        /* 1. Adaptive cap by Metal recommendedMaxWorkingSetSize */
        assert(par_open_cap_for_ws(4ull << 30, NULL) == 128);
        assert(par_open_cap_for_ws((6ull << 30) - 1, NULL) == 128);
        assert(par_open_cap_for_ws(6ull << 30, NULL) == 256);
        assert(par_open_cap_for_ws(8ull << 30, NULL) == 256);
        assert(par_open_cap_for_ws(0, NULL) == 256);

        /* 2. TOTK_PAR_OPEN_MAX overrides */
        assert(par_open_cap_for_ws(4ull << 30, "64") == 64);
        assert(par_open_cap_for_ws(4ull << 30, "512") == 512);
        assert(par_open_cap_for_ws(4ull << 30, "0") == NSUIntegerMax);
        assert(par_open_cap_for_ws(4ull << 30, "3") == 8);

        /* 3. Live LRU cap = 128 on a 4 GiB device + par_evict_pressure() trim to 32 */
        unsetenv("TOTK_PAR_OPEN_MAX");
        g_dev = [FakeDevice new];
        g_dev.recommendedMaxWorkingSetSize = 4ull << 30;
        g_par_open = [NSMutableDictionary dictionary];

        pthread_mutex_lock(&g_par_mu);
        for (int i = 0; i < 140; i++) {{
            NSString *k = [NSString stringWithFormat:@"k%d", i];
            g_par_open[k] = [FakeArchive new];
            par_open_note(k);
        }}
        assert(g_par_open.count == 128);
        assert(g_par_open_lru.count == 128);
        assert(g_par_open[@"k0"] == nil);
        assert(g_par_open[@"k11"] == nil);
        assert(g_par_open[@"k12"] != nil);
        assert(g_par_open[@"k139"] != nil);
        pthread_mutex_unlock(&g_par_mu);

        /* Pressure trim drops 96 oldest (k12..k107), keeps 32 newest (k108..k139) */
        NSUInteger dropped = par_evict_pressure();
        assert(dropped == 96);
        assert(g_par_open.count == 32);
        assert(g_par_open_lru.count == 32);
        assert(g_par_open[@"k107"] == nil);
        assert(g_par_open[@"k108"] != nil);
        assert(g_par_open[@"k139"] != nil);

        /* Second immediate call is an idempotent no-op */
        assert(par_evict_pressure() == 0);
        assert(g_par_open.count == 32);

        printf("PASS\\n");
    }}
    return 0;
}}
'''
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'par_probe.m'
            exe = Path(tmp) / 'par_probe'
            src.write_text(probe)
            built = subprocess.run(
                ['xcrun', 'clang', '-fobjc-arc', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-framework', 'Foundation', str(src), '-o', str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(built.returncode, 0, built.stderr)
            res = subprocess.run([str(exe)], capture_output=True, text=True, timeout=15)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stdout.strip(), 'PASS')

    def test_ios_ns2_par_close_off_probe(self):
        """Verify TOTK_PAR_CLOSE=0 disables both par_open_note and par_evict_pressure on iOS NS2."""
        lru_decl_start = self.par.index('static NSMutableArray<NSString *> *g_par_open_lru;')
        lru_decl_end = self.par.index('static NSUInteger par_open_cap_for_ws(')
        lru_decls = self.par[lru_decl_start:lru_decl_end]
        cap_ws = function_def(self.par, 'static NSUInteger par_open_cap_for_ws(uint64_t ws, const char *e) {')
        cap_fn = function_def(self.par, 'static NSUInteger par_open_cap(void) {')
        note_fn = function_def(self.par, 'static void par_open_note(NSString *name) {')
        trim_fn = function_def(self.par, '__attribute__((unused)) static NSUInteger par_evict_pressure(void) {')

        probe = f'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

@protocol MTLBinaryArchive <NSObject>
@end
@interface FakeArchive : NSObject <MTLBinaryArchive>
@end
@implementation FakeArchive
@end

static pthread_mutex_t g_par_mu = PTHREAD_MUTEX_INITIALIZER;
static NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *g_par_open;
static int g_par_on = 1;
static void mlog_sink(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mlog_sink(const char *fmt, ...) {{ (void)fmt; }}
#define MLOG(...) mlog_sink(__VA_ARGS__)

#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 1
#define GAME_TOTK2 1

{lru_decls}
{cap_ws}
{cap_fn}
{note_fn}
{trim_fn}

int main(void) {{
    @autoreleasepool {{
        /* iOS NS2 initializes g_par_lru_live = 1 */
        assert(g_par_lru_live == 1);
        setenv("TOTK_PAR_OPEN_MAX", "16", 1);

        /* TOTK_PAR_CLOSE=0 disables eviction in par_open_note */
        setenv("TOTK_PAR_CLOSE", "0", 1);
        g_par_open = [NSMutableDictionary dictionary];
        pthread_mutex_lock(&g_par_mu);
        for (int i = 0; i < 32; i++) {{
            NSString *k = [NSString stringWithFormat:@"a%d", i];
            g_par_open[k] = [FakeArchive new];
            par_open_note(k);
        }}
        assert(g_par_open.count == 32);
        assert(g_par_open_lru == nil);
        pthread_mutex_unlock(&g_par_mu);
        assert(par_evict_pressure() == 0);
        assert(g_par_open.count == 32);

        /* Without TOTK_PAR_CLOSE=0, LRU cap (16) and pressure trim (to 8) run immediately */
        unsetenv("TOTK_PAR_CLOSE");
        g_par_open = [NSMutableDictionary dictionary];
        pthread_mutex_lock(&g_par_mu);
        for (int i = 0; i < 24; i++) {{
            NSString *k = [NSString stringWithFormat:@"b%d", i];
            g_par_open[k] = [FakeArchive new];
            par_open_note(k);
        }}
        assert(g_par_open.count == 16);
        assert(g_par_open_lru.count == 16);
        pthread_mutex_unlock(&g_par_mu);

        /* Re-enabling TOTK_PAR_CLOSE=0 blocks par_evict_pressure even with populated LRU */
        setenv("TOTK_PAR_CLOSE", "0", 1);
        assert(par_evict_pressure() == 0);
        assert(g_par_open.count == 16);

        /* Unsetting TOTK_PAR_CLOSE lets par_evict_pressure trim 16 -> 8 */
        unsetenv("TOTK_PAR_CLOSE");
        assert(par_evict_pressure() == 8);
        assert(g_par_open.count == 8);

        printf("PASS\\n");
    }}
    return 0;
}}
'''
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'par_ns2_probe.m'
            exe = Path(tmp) / 'par_ns2_probe'
            src.write_text(probe)
            built = subprocess.run(
                ['xcrun', 'clang', '-fobjc-arc', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-framework', 'Foundation', str(src), '-o', str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(built.returncode, 0, built.stderr)
            res = subprocess.run([str(exe)], capture_output=True, text=True, timeout=15)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stdout.strip(), 'PASS')


if __name__ == '__main__':
    unittest.main()
