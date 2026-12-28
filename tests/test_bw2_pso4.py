"""Breath of the Wild NS2 (GAME_BOTW2) Metal 4 pipeline archive (PSO4_BUILT) and legacy fallback regression suite.

Compiles and runs real Objective-C probes directly against nvn_pso4_fn.h, totk_pipeline_archive.h, nvn_pso4.h, and
nvn_pso4_build.h under -DGAME_BOTW2=1 -DGAME_NS2=1:
  1. PSO4_BUILT macro matrix across bw2/oot/tk2/botw190/totk + iOS !TARGET_OS_IPHONE guard.
  2. P1 (TOTK_PSO_MTL4=0): App index m4- entries never shadow own legacy archives and never pollute g_par_have, so
     launch 1 writes local legacy archives (render + compute) and launch 2 hits them.
  3. P2 (concurrent hit attribution + dispatch_once): par4_make returns per-call out_hit so concurrent render archive
     hits never misattribute a compute miss; par4_on() and TOTK_PSO4_TEST_DEATH init are thread-safe.
  4. Late miss reopening after par_close_all (render + compute) and corrupt/missing file fallback (Metal 4 + legacy).
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
SHARED_NVN = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'

MATRIX_PROBE = r'''#import <Foundation/Foundation.h>
#include "nvn_pso4_fn.h"
#include <stdio.h>

@interface FakeFn : NSObject
@property(copy) NSString *name;
@end
@implementation FakeFn
@end

@interface FakeLib : NSObject
@end
@implementation FakeLib
- (id<MTLFunction>)newFunctionWithName:(NSString *)name {
    FakeFn *f = [FakeFn new];
    f.name = name;
    return (id<MTLFunction>)f;
}
@end

int main(void) { @autoreleasepool {
#ifdef PSO4_BUILT
    FakeLib *lib = [FakeLib new];
    id<MTLFunction> fn = lib_fn((id<MTLLibrary>)lib, @"main0");
    MTL4FunctionDescriptor *d = fn4_of(fn);
    if (![d isKindOfClass:MTL4LibraryFunctionDescriptor.class]) { puts("FAIL no descriptor"); return 1; }
    MTL4LibraryFunctionDescriptor *ld = (MTL4LibraryFunctionDescriptor *)d;
    if ((id)ld.library != (id)lib || ![ld.name isEqualToString:@"main0"]) { puts("FAIL mismatch"); return 1; }
    puts("PSO4=1");
#else
    puts("PSO4=0");
#endif
    return 0;
} }
'''

RUNTIME_PROBE = r'''#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MLOG(...) do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
static uint64_t bp_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static NSString *g_probe_cache_dir;
static NSString *g_probe_app_pipelines_dir;
NSString *totk_rt_dir(void) { return g_probe_cache_dir; }
static NSString *exe_rel(const char *sub) {
    if (!strcmp(sub, "pipelines") && g_probe_app_pipelines_dir) return g_probe_app_pipelines_dir;
    return [g_probe_cache_dir stringByAppendingPathComponent:@(sub)];
}

enum { PAR_RENDER, PAR_COMPUTE, PAR_MESH };
static int g_compute_archive_tool;
static _Atomic uint64_t g_probe_par_hits, g_probe_par_misses;
static void par_count(int hit) { atomic_fetch_add(hit ? &g_probe_par_hits : &g_probe_par_misses, 1); }
static void par_lookup_note(int kind, NSString *key, int had_file, int hit, NSError *why) {
    (void)kind; (void)key; (void)had_file; (void)hit; (void)why;
}
static id<MTLDevice> g_dev;

#include "nvn_pso4_fn.h"
#include "totk_pipeline_archive.h"
#include "nvn_pso4.h"
#include "nvn_pso4_build.h"

/* ---- Fake Metal objects for deterministic headless testing ---- */
@interface FakeArch : NSObject
@property(copy) NSString *name;
@end
@implementation FakeArch
@end

@interface FakeLegacyArchive : NSObject
@property(copy) NSURL *url;
@property(strong) NSMutableArray *added;
@end
@implementation FakeLegacyArchive
- (instancetype)init { self = [super init]; if (self) _added = [NSMutableArray array]; return self; }
- (BOOL)addRenderPipelineFunctionsWithDescriptor:(MTLRenderPipelineDescriptor *)d error:(NSError **)e {
    (void)e; [self.added addObject:d.label ?: @"r"]; return YES;
}
- (BOOL)addComputePipelineFunctionsWithDescriptor:(MTLComputePipelineDescriptor *)d error:(NSError **)e {
    (void)e; [self.added addObject:d.label ?: @"c"]; return YES;
}
- (BOOL)serializeToURL:(NSURL *)url error:(NSError **)e {
    NSData *data = [[self.added componentsJoinedByString:@","] dataUsingEncoding:NSUTF8StringEncoding];
    return [data writeToURL:url options:0 error:e];
}
@end

@interface FakeArchive4 : NSObject
@property(copy) NSURL *url;
@property(strong) NSSet<NSString *> *hitLabels;
@end
@implementation FakeArchive4
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTL4RenderPipelineDescriptor *)d error:(NSError **)e {
    (void)e;
    if ([self.hitLabels containsObject:d.label ?: @""]) return (id<MTLRenderPipelineState>)[NSString stringWithFormat:@"hit4-r:%@", d.label];
    return nil;
}
- (id<MTLComputePipelineState>)newComputePipelineStateWithDescriptor:(MTL4ComputePipelineDescriptor *)d error:(NSError **)e {
    (void)e;
    if ([self.hitLabels containsObject:d.label ?: @""]) return (id<MTLComputePipelineState>)[NSString stringWithFormat:@"hit4-c:%@", d.label];
    return nil;
}
@end

@interface FakeSerializer4 : NSObject
@end
@implementation FakeSerializer4
- (BOOL)serializeAsArchiveAndFlushToURL:(NSURL *)url error:(NSError **)e {
    return [@"M4OK" writeToURL:url atomically:NO encoding:NSUTF8StringEncoding error:e];
}
@end

static dispatch_semaphore_t g_compute_entered;
static dispatch_semaphore_t g_compute_release;

@interface FakeCompiler4 : NSObject
@end
@implementation FakeCompiler4
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTL4RenderPipelineDescriptor *)d
                                               compilerTaskOptions:(id)opts error:(NSError **)e {
    (void)opts; (void)e;
    return (id<MTLRenderPipelineState>)[NSString stringWithFormat:@"comp4-r:%@", d.label];
}
- (id<MTLComputePipelineState>)newComputePipelineStateWithDescriptor:(MTL4ComputePipelineDescriptor *)d
                                                 compilerTaskOptions:(id)opts error:(NSError **)e {
    (void)opts; (void)e;
    if (g_compute_entered && [d.label isEqualToString:@"c-slow-miss"]) {
        dispatch_semaphore_signal(g_compute_entered);
        dispatch_semaphore_wait(g_compute_release, DISPATCH_TIME_FOREVER);
    }
    return (id<MTLComputePipelineState>)[NSString stringWithFormat:@"comp4-c:%@", d.label];
}
@end

@interface FakeDevice : NSObject
@property(copy) NSString *name;
@property(strong) FakeArch *architecture;
@property(strong) NSSet<NSString *> *hit4Labels;
@end
@implementation FakeDevice
- (id<MTLBinaryArchive>)newBinaryArchiveWithDescriptor:(MTLBinaryArchiveDescriptor *)d error:(NSError **)e {
    if (d.url) {
        NSData *raw = [NSData dataWithContentsOfURL:d.url];
        if (!raw || [raw isEqualToData:[@"CORRUPT" dataUsingEncoding:NSUTF8StringEncoding]]) {
            if (e) *e = [NSError errorWithDomain:@"probe" code:1 userInfo:@{NSLocalizedDescriptionKey: @"corrupt legacy archive"}];
            return nil;
        }
    }
    FakeLegacyArchive *a = [FakeLegacyArchive new];
    a.url = d.url;
    return (id<MTLBinaryArchive>)a;
}
- (id<MTL4Archive>)newArchiveWithURL:(NSURL *)url error:(NSError **)e {
    NSData *raw = [NSData dataWithContentsOfURL:url];
    if (!raw || [raw isEqualToData:[@"CORRUPT" dataUsingEncoding:NSUTF8StringEncoding]]) {
        if (e) *e = [NSError errorWithDomain:@"probe" code:2 userInfo:@{NSLocalizedDescriptionKey: @"corrupt mtl4 archive"}];
        return nil;
    }
    FakeArchive4 *a = [FakeArchive4 new];
    a.url = url;
    a.hitLabels = self.hit4Labels ?: [NSSet set];
    return (id<MTL4Archive>)a;
}
- (id<MTL4PipelineDataSetSerializer>)newPipelineDataSetSerializerWithDescriptor:(MTL4PipelineDataSetSerializerDescriptor *)d {
    (void)d;
    return (id<MTL4PipelineDataSetSerializer>)[FakeSerializer4 new];
}
- (id<MTL4Compiler>)newCompilerWithDescriptor:(MTL4CompilerDescriptor *)d error:(NSError **)e {
    (void)d; (void)e;
    return (id<MTL4Compiler>)[FakeCompiler4 new];
}
@end

static void setup_env(const char *root_c) {
    NSString *root = @(root_c);
    g_probe_cache_dir = [root stringByAppendingPathComponent:@"cache"];
    g_probe_app_pipelines_dir = [root stringByAppendingPathComponent:@"app-pipelines"];
    NSString *ga_own = [root stringByAppendingPathComponent:@"ga-own/com.apple.gpuarchiver"];
    [NSFileManager.defaultManager createDirectoryAtPath:g_probe_cache_dir withIntermediateDirectories:YES attributes:nil error:nil];
    [NSFileManager.defaultManager createDirectoryAtPath:ga_own withIntermediateDirectories:YES attributes:nil error:nil];
    g_par_probe_ga_dirs = @[@{@"path": ga_own, @"own": @YES}];
    FakeDevice *d = [FakeDevice new];
    d.name = @"Apple M3 Pro";
    FakeArch *arch = [FakeArch new];
    arch.name = @"applegpu_g15s";
    d.architecture = arch;
    g_dev = (id<MTLDevice>)d;
}

static void write_identity(NSString *dir) {
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSData *d = [NSJSONSerialization dataWithJSONObject:par_identity(g_dev) options:NSJSONWritingSortedKeys error:nil];
    [d writeToFile:[dir stringByAppendingPathComponent:@"identity.json"] atomically:YES];
}

static void write_app_index(NSString *tsv) {
    [NSFileManager.defaultManager createDirectoryAtPath:g_probe_app_pipelines_dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSDictionary *stamp = @{@"schema": @PAR_SCHEMA, @"chain": @DMSH_CHAIN, @"arch": @"applegpu_g15s", @"pipelines": @2};
    NSData *jd = [NSJSONSerialization dataWithJSONObject:stamp options:NSJSONWritingSortedKeys error:nil];
    [jd writeToFile:[g_probe_app_pipelines_dir stringByAppendingPathComponent:@"pipelines-applegpu_g15s.json"] atomically:YES];
    [tsv writeToFile:[g_probe_app_pipelines_dir stringByAppendingPathComponent:@"pipelines-applegpu_g15s.tsv"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

static void write_legacy_batch(NSString *dir, NSString *stem, NSString *body, NSString *keys) {
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    [body writeToFile:[dir stringByAppendingFormat:@"/%@.metalarchive", stem] atomically:YES encoding:NSUTF8StringEncoding error:nil];
    [keys writeToFile:[dir stringByAppendingFormat:@"/%@.keys", stem] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc < 3) { puts("FAIL usage"); return 1; }
    const char *mode = argv[1], *root_c = argv[2];
    setup_env(root_c);

    if (!strcmp(mode, "mtl4_off_own_legacy")) {
        // Case 1a: same-key own legacy + app m4- under TOTK_PSO_MTL4=0 -> must keep own legacy for render + compute.
        NSString *rkey = @"1111111111111111111111111111111111111111";
        NSString *ckey = @"c2222222222222222222222222222222222222222";
        write_identity(par_dir());
        write_legacy_batch(par_dir(), @"ownbatch-2", @"OWN_OK", [NSString stringWithFormat:@"%@\n%@\n", rkey, ckey]);
        write_app_index([NSString stringWithFormat:@"%@\tm4-appbatch\n%@\tm4-appbatch\n", rkey, ckey]);
        if (par4_on()) { puts("FAIL par4_on should be 0"); return 1; }
        par_open_dir(g_dev);
        if (![g_par_where[rkey] isEqualToString:@"ownbatch-2"] || ![g_par_where[ckey] isEqualToString:@"ownbatch-2"]) {
            printf("FAIL shadowed where r=%s c=%s\n", [g_par_where[rkey] UTF8String], [g_par_where[ckey] UTF8String]);
            return 1;
        }
        id<MTLBinaryArchive> ra = par_archive_for(g_dev, rkey);
        int rpre = par_last_pre;
        id<MTLBinaryArchive> ca = par_archive_for(g_dev, ckey);
        int cpre = par_last_pre;
        if (!ra || !ca || rpre || cpre) { puts("FAIL legacy archive lookup failed"); return 1; }
        puts("PASS mtl4_off_own_legacy");
        return 0;
    }

    if (!strcmp(mode, "mtl4_off_app_m4_only_launch1")) {
        // Case 1b Launch 1: app m4--only under TOTK_PSO_MTL4=0 -> must NOT pollute g_par_have; warm write persists legacy.
        NSString *rkey = @"3333333333333333333333333333333333333333";
        NSString *ckey = @"c4444444444444444444444444444444444444444";
        write_app_index([NSString stringWithFormat:@"%@\tm4-appbatch\n%@\tm4-appbatch\n", rkey, ckey]);
        if (par4_on()) { puts("FAIL par4_on should be 0"); return 1; }
        par_open_dir(g_dev);
        if (g_par_valid || [g_par_have containsObject:rkey] || [g_par_have containsObject:ckey]) {
            puts("FAIL app m4- polluted g_par_have"); return 1;
        }
        if (par_archive_for(g_dev, rkey) || par_archive_for(g_dev, ckey)) {
            puts("FAIL unexpected archive hit before write"); return 1;
        }
        par_write_in_place = 1;
        MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new]; rd.label = @"r-only";
        MTLComputePipelineDescriptor *cd = [MTLComputePipelineDescriptor new]; cd.label = @"c-only";
        par_add(g_dev, rkey, rd);
        par_add(g_dev, ckey, cd);
        par_flush_thread();
        par_write_in_place = 0;
        if (atomic_load(&g_par_written) != 2 || ![g_par_have containsObject:rkey] || ![g_par_have containsObject:ckey]) {
            printf("FAIL warm write did not persist legacy written=%llu\n", (unsigned long long)atomic_load(&g_par_written));
            return 1;
        }
        puts("PASS mtl4_off_app_m4_only_launch1");
        return 0;
    }

    if (!strcmp(mode, "mtl4_off_app_m4_only_launch2")) {
        // Case 1b Launch 2: fresh process with TOTK_PSO_MTL4=0 -> hits the local legacy archive written on launch 1.
        NSString *rkey = @"3333333333333333333333333333333333333333";
        NSString *ckey = @"c4444444444444444444444444444444444444444";
        if (par4_on()) { puts("FAIL par4_on should be 0"); return 1; }
        par_open_dir(g_dev);
        if (!g_par_valid || ![g_par_have containsObject:rkey] || ![g_par_have containsObject:ckey]) {
            puts("FAIL launch 2 did not load local legacy"); return 1;
        }
        if (par4_name(g_par_where[rkey]) || par4_name(g_par_where[ckey])) {
            puts("FAIL launch 2 resolved to m4-"); return 1;
        }
        id<MTLBinaryArchive> ra = par_archive_for(g_dev, rkey);
        int rpre = par_last_pre;
        id<MTLBinaryArchive> ca = par_archive_for(g_dev, ckey);
        int cpre = par_last_pre;
        if (!ra || !ca || rpre || cpre) { puts("FAIL launch 2 legacy lookup missed"); return 1; }
        puts("PASS mtl4_off_app_m4_only_launch2");
        return 0;
    }

    if (!strcmp(mode, "concurrent_hit_attribution")) {
        // Case 2a: concurrent render hits during a compute miss must NOT flip compute's out_hit to 1.
        NSString *rkey = @"5555555555555555555555555555555555555555";
        NSString *chit_key = @"c6666666666666666666666666666666666666666";
        NSString *cmiss_key = @"c7777777777777777777777777777777777777777";
        FakeDevice *fd = (FakeDevice *)g_dev;
        fd.hit4Labels = [NSSet setWithObjects:@"r-hit", @"c-hit", nil];
        write_identity(par_dir());
        write_identity(par4_dir());
        NSString *m4file = [par4_dir() stringByAppendingPathComponent:@"ownm4-2.mtl4a"];
        NSString *m4keys = [par4_dir() stringByAppendingPathComponent:@"ownm4-2.keys"];
        [@"M4OK" writeToFile:m4file atomically:YES encoding:NSUTF8StringEncoding error:nil];
        [[NSString stringWithFormat:@"%@\n%@\n", rkey, chit_key] writeToFile:m4keys atomically:YES encoding:NSUTF8StringEncoding error:nil];

        // Thread-safe par4_on() check across 8 threads
        __block _Atomic int on_mismatch = 0;
        dispatch_apply(8, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t i) {
            (void)i;
            if (!par4_on()) atomic_fetch_add(&on_mismatch, 1);
        });
        if (atomic_load(&on_mismatch)) { puts("FAIL par4_on race"); return 1; }

        par_open_dir(g_dev);
        g_compute_entered = dispatch_semaphore_create(0);
        g_compute_release = dispatch_semaphore_create(0);

        MTL4ComputePipelineDescriptor *cmiss_desc = [MTL4ComputePipelineDescriptor new];
        cmiss_desc.label = @"c-slow-miss";
        __block id cmiss_ps = nil;
        __block int cmiss_hit = -1;
        dispatch_group_t grp = dispatch_group_create();
        dispatch_group_async(grp, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            cmiss_ps = par4_make(PAR_COMPUTE, cmiss_desc, cmiss_key, &cmiss_hit);
        });
        dispatch_semaphore_wait(g_compute_entered, DISPATCH_TIME_FOREVER);

        // While compute miss is in flight inside par4_make, hammer render hits on 4 threads.
        uint64_t hits_before = atomic_load(&g_par4_hits);
        __block _Atomic int bad_rhits = 0;
        dispatch_apply(4, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t w) {
            (void)w;
            for (int k = 0; k < 50; k++) {
                MTL4RenderPipelineDescriptor *rd = [MTL4RenderPipelineDescriptor new];
                rd.label = @"r-hit";
                int rhit = 0;
                id rps = par4_make(PAR_RENDER, rd, rkey, &rhit);
                if (!rps || rhit != 1) atomic_fetch_add(&bad_rhits, 1);
            }
        });
        uint64_t hits_after = atomic_load(&g_par4_hits);
        dispatch_semaphore_signal(g_compute_release);
        dispatch_group_wait(grp, DISPATCH_TIME_FOREVER);

        if (hits_after - hits_before < 200 || atomic_load(&bad_rhits)) {
            printf("FAIL render hits delta=%llu bad=%d\n", (unsigned long long)(hits_after - hits_before), atomic_load(&bad_rhits));
            return 1;
        }
        if (!cmiss_ps || cmiss_hit != 0) {
            printf("FAIL compute miss misattributed hit=%d ps=%d\n", cmiss_hit, cmiss_ps != nil);
            return 1;
        }
        // Now verify an actual compute hit reports out_hit == 1.
        MTL4ComputePipelineDescriptor *chit_desc = [MTL4ComputePipelineDescriptor new];
        chit_desc.label = @"c-hit";
        int chit = 0;
        id chit_ps = par4_make(PAR_COMPUTE, chit_desc, chit_key, &chit);
        if (!chit_ps || chit != 1) { puts("FAIL compute hit not reported"); return 1; }
        par4_flush(1, 5);
        puts("PASS concurrent_hit_attribution");
        return 0;
    }

    if (!strcmp(mode, "close_reopen_and_corrupt_fallback")) {
        // Case 2b: late miss after par_close_all (render + compute) reopens legacy file cleanly.
        NSString *rkey = @"8888888888888888888888888888888888888888";
        NSString *ckey = @"c9999999999999999999999999999999999999999";
        NSString *bad_legacy_key = @"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        write_identity(par_dir());
        write_legacy_batch(par_dir(), @"good-2", @"GOOD", [NSString stringWithFormat:@"%@\n%@\n", rkey, ckey]);
        write_legacy_batch(par_dir(), @"bad-1", @"CORRUPT", [NSString stringWithFormat:@"%@\n", bad_legacy_key]);
        par_open_dir(g_dev);
        if (!par_archive_for(g_dev, rkey) || !par_archive_for(g_dev, ckey)) { puts("FAIL initial open"); return 1; }
        par_close_all("warmup-end");
        pthread_mutex_lock(&g_par_mu);
        NSUInteger open_after_close = g_par_open.count;
        int lru_live = g_par_lru_live;
        pthread_mutex_unlock(&g_par_mu);
        if (open_after_close != 0 || !lru_live) { puts("FAIL par_close_all did not close files"); return 1; }
        // Reopen both render and compute after close:
        if (!par_archive_for(g_dev, rkey) || !par_archive_for(g_dev, ckey)) { puts("FAIL reopen after close"); return 1; }
        // Corrupt legacy file fallback: returns nil, forgets key, removes corrupt device file.
        if (par_archive_for(g_dev, bad_legacy_key) != nil) { puts("FAIL corrupt legacy did not fail"); return 1; }
        if ([g_par_have containsObject:bad_legacy_key]) { puts("FAIL corrupt legacy key not forgotten"); return 1; }
        if ([NSFileManager.defaultManager fileExistsAtPath:par_file(@"bad-1")]) { puts("FAIL corrupt legacy file not removed"); return 1; }
        puts("PASS close_reopen_and_corrupt_fallback");
        return 0;
    }

    if (!strcmp(mode, "corrupt_mtl4_fallback")) {
        // Case 2c: corrupt/missing Metal 4 archive falls back to compile with out_hit == 0 and forgets bad entry.
        NSString *bad_m4_key = @"cbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
        write_identity(par_dir());
        write_identity(par4_dir());
        [@"CORRUPT" writeToFile:[par4_dir() stringByAppendingPathComponent:@"corrupt-1.mtl4a"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        [[bad_m4_key stringByAppendingString:@"\n"] writeToFile:[par4_dir() stringByAppendingPathComponent:@"corrupt-1.keys"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        par_open_dir(g_dev);
        MTL4ComputePipelineDescriptor *cd = [MTL4ComputePipelineDescriptor new];
        cd.label = @"c-fallback";
        int hit = -1;
        id ps = par4_make(PAR_COMPUTE, cd, bad_m4_key, &hit);
        if (!ps || hit != 0 || atomic_load(&g_par4_failed) == 0) {
            printf("FAIL corrupt mtl4 fallback ps=%d hit=%d failed=%llu\n", ps != nil, hit, (unsigned long long)atomic_load(&g_par4_failed));
            return 1;
        }
        par4_flush(1, 5);
        puts("PASS corrupt_mtl4_fallback");
        return 0;
    }

    puts("FAIL unknown mode");
    return 1;
} }
'''


class Botw2Pso4(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'darwin', 'needs clang and Metal headers')
    def test_pso4_built_matrix_and_lib_fn_note(self):
        cases = [
            ('bw2 mac', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], 'PSO4=1'),
            ('oot mac', ['-DGAME_OOT=1', '-DGAME_NS2=1'], 'PSO4=1'),
            ('tk2 mac', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], 'PSO4=1'),
            ('botw190 mac', ['-DGAME_BOTW190=1'], 'PSO4=0'),
            ('totk mac', [], 'PSO4=0'),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'probe.m'
            src.write_text(MATRIX_PROBE)
            for label, defines, want in cases:
                with self.subTest(label):
                    exe = Path(tmp) / label.replace(' ', '_')
                    built = subprocess.run(
                        ['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-I', str(SHARED_NVN),
                         *defines, str(src), '-framework', 'Foundation', '-framework', 'Metal', '-o', str(exe)],
                        capture_output=True, text=True, timeout=60)
                    self.assertEqual(built.returncode, 0, built.stderr)
                    ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
                    self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
                    self.assertEqual(ran.stdout.strip(), want)

    @unittest.skipUnless(sys.platform == 'darwin', 'needs clang preprocessor')
    def test_ios_guard_disables_pso4_built_for_bw2(self):
        header = (SHARED_NVN / 'nvn_pso4_fn.h').read_text()
        self.assertIn('#if (defined(GAME_OOT) || defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE\n#define PSO4_BUILT 1', header)
        snippet = '#define TARGET_OS_IPHONE 1\n' + '\n'.join(
            l for l in header.splitlines() if l.startswith(('#if', '#define PSO4_BUILT', '#endif')))
        snippet += '\n#ifdef PSO4_BUILT\nIOS_PSO4_ON\n#else\nIOS_PSO4_OFF\n#endif\n'
        r = subprocess.run(['xcrun', 'clang', '-E', '-P', '-DGAME_BOTW2=1', '-DGAME_NS2=1', '-x', 'c', '-'],
                           input=snippet, capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('IOS_PSO4_OFF', r.stdout)
        self.assertNotIn('IOS_PSO4_ON', r.stdout)

    def test_bw2_edge_cases_and_mtl4_fallback(self):
        pso4 = (NVN / 'nvn_pso4.h').read_text()
        build = (NVN / 'nvn_pso4_build.h').read_text()
        mtl = (NVN / 'nvn_mtl.m').read_text()
        par = (SHARED_NVN / 'totk_pipeline_archive.h').read_text()
        # Thread-safe dispatch_once init for par4_on() and TOTK_PSO4_TEST_DEATH.
        self.assertIn('dispatch_once(&once, ^{', pso4[pso4.index('static int par4_on('):pso4.index('static NSString *par4_dir')])
        self.assertIn('dispatch_once(&once, ^{ const char *t = getenv("TOTK_PSO4_TEST_DEATH");', build)
        # App index filters out m4- entries when !par4_on() (TOTK_PSO_MTL4=0).
        self.assertIn('if (par4_name(c[1]) && !par4_on()) continue;', par)
        # Per-call hit attribution passed directly from par4_make instead of comparing global g_par4_hits.
        self.assertIn('par4_make(PAR_COMPUTE, cs4_desc(d), key, &hit)', mtl)
        self.assertIn('par4_make(PAR_RENDER, pso4_desc(d), key, NULL)', mtl)
        self.assertNotIn('hits0 = atomic_load(&g_par4_hits)', mtl)
        # Variant / compute / quad-discard functions route through lib_fn; depth-only falls back to legacy path.
        self.assertIn('fn = lib_fn(totk_msl_library(text, &e), entry_name);', mtl)
        self.assertIn('fn = lib_fn(lib, fs->fn.name);', mtl)
        self.assertIn('f = lib_fn(lib, fs->fn.name);', mtl)
        self.assertIn('o->fn=lib_fn(lib, j[@"entry"]);', mtl)
        self.assertIn('if (!d.vertexFunction || (d.rasterizationEnabled && !d.fragmentFunction)) return nil;', build)


@unittest.skipUnless(sys.platform == 'darwin', 'needs clang and Metal headers')
class Botw2Pso4RuntimeProbe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        src = Path(cls.work.name) / 'runtime_probe.m'
        cls.exe = Path(cls.work.name) / 'runtime_probe'
        src.write_text(RUNTIME_PROBE)
        built = subprocess.run(
            ['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
             '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
             '-I', str(NVN), '-I', str(SHARED_NVN), str(src),
             '-framework', 'Foundation', '-framework', 'Metal', '-o', str(cls.exe)],
            capture_output=True, text=True, timeout=120)
        if built.returncode:
            cls.work.cleanup()
            raise AssertionError(built.stdout + built.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def run_mode(self, mode, root, extra_env=None):
        env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
        if extra_env:
            env.update(extra_env)
        r = subprocess.run([str(self.exe), mode, str(root)], env=env, capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.strip()

    def test_mtl4_off_preserves_own_legacy_against_app_m4_index(self):
        with tempfile.TemporaryDirectory() as root:
            out = self.run_mode('mtl4_off_own_legacy', root, {'TOTK_PSO_MTL4': '0'})
            self.assertEqual(out, 'PASS mtl4_off_own_legacy')

    def test_mtl4_off_app_m4_only_writes_legacy_on_launch1_and_hits_on_launch2(self):
        with tempfile.TemporaryDirectory() as root:
            out1 = self.run_mode('mtl4_off_app_m4_only_launch1', root, {'TOTK_PSO_MTL4': '0'})
            self.assertEqual(out1, 'PASS mtl4_off_app_m4_only_launch1')
            out2 = self.run_mode('mtl4_off_app_m4_only_launch2', root, {'TOTK_PSO_MTL4': '0'})
            self.assertEqual(out2, 'PASS mtl4_off_app_m4_only_launch2')

    def test_concurrent_par4_make_compute_miss_not_misattributed_by_render_hits(self):
        with tempfile.TemporaryDirectory() as root:
            out = self.run_mode('concurrent_hit_attribution', root)
            self.assertEqual(out, 'PASS concurrent_hit_attribution')

    def test_late_miss_after_par_close_all_reopens_and_corrupt_legacy_falls_back(self):
        with tempfile.TemporaryDirectory() as root:
            out = self.run_mode('close_reopen_and_corrupt_fallback', root, {'TOTK_PSO_MTL4': '0'})
            self.assertEqual(out, 'PASS close_reopen_and_corrupt_fallback')

    def test_corrupt_mtl4_archive_falls_back_to_compile(self):
        with tempfile.TemporaryDirectory() as root:
            out = self.run_mode('corrupt_mtl4_fallback', root)
            self.assertEqual(out, 'PASS corrupt_mtl4_fallback')


if __name__ == '__main__':
    unittest.main()
