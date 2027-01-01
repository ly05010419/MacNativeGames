// TOTK: the pipeline archive (2026-10-20/21). Pipelines are compiled once into GPU code and kept in Metal binary archives
// in the translation cache; later pipeline creations take their code from them instead of compiling.
// Why: iOS warmed every prepared pipeline at start and kept them all (about 450 MB of a 3.84 GB footprint on an
// iPhone 14, whose limit is 4 GB), because a pipeline met for the first time in play compiles on the device (50-700 ms
// hitches), and the system's own shader cache is cleared by reboots and updates.
#if defined(GAME_MVDK)
// One file per pipeline, named by the pipeline's key (pipelines/<key>.metalarchive), and a pipeline is looked up only in
// its own file. Measured on an M4 (2026-10-21):
#elif defined(GAME_WONDER)
// Files of up to par_batch_size() pipelines (pipelines/<name>.metalarchive, the keys in <name>.keys), and a pipeline is looked
// up only in the file holding its key. Measured on an M4 (2026-10-21):
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
// One file per pipeline, named by the pipeline's key (pipelines/<key>.metalarchive), and a pipeline is looked up only in
// its own file. Measured on an M4 (2026-10-21):
#else
// Files of up to par_batch_size() pipelines (pipelines/<name>.metalarchive, the keys in <name>.keys), and a pipeline is looked
// up only in the file holding its key. Measured on an M4 (2026-10-21):
#endif
#endif
//  - one file holding many pipelines costs memory about quadratic in their number, never given back (32 per file 1 MB,
//    1,024 per file 777 MB: Metal clones every pipeline description into one flatbuffer when it opens the file);
//  - Metal searches every archive given to a pipeline (102 new pipelines with 142 files attached took 3.1 s);
//  - an archive opened from a file and written again keeps only what was added after opening;
//  - a one-pipeline file: 0.08 ms and about 35 KB to open, the pipeline from it 0.04 ms;
//  - every archive a pipeline is added to leaves a build folder in the user cache folder (com.apple.gpuarchiver/
//    gpuarchiver-*, about 380 KB, PersistentState and its parts) that Metal never removes, not even when the process exits:
//    432 folders in a one-minute first run, 65,536 folders and 25 GB overnight until no folder could be made any more
//    (reported by the other session, 2026-10-21). Nothing holds them open once the archive is written, so par_write
//    removes the one its own write made (par_ga_*). The folder sits under the app's bundle id when it has one
//    (iPhone 14, 2026-10-21: 239 folders left in Library/Caches/<bundle id>/com.apple.gpuarchiver while the first
//    version of this looked one level up).
#if defined(GAME_MVDK)
#elif defined(GAME_WONDER)
// Until 2026-10-26 each pipeline had its own file, and each write took the write lock, compiled the pipeline into a new
// archive, wrote it and listed the build folders twice: the warm-up built its pipelines one at a time (23,226 in 235 s
// on the first start, 10 ms each). Now the warm-up's threads each fill their own archive and write it every par_batch_size()
// pipelines; a build folder is made per archive, when its first pipeline is added (2026-10-26), and those that appeared
// are removed once no batch is open. Writing the file is most of the cost (Metal seems to compile the archive's code
// then: 315 s of 400 s summed over the threads), so the threads are what makes it quicker. TOTK 1.4.3, 23,226
// pipelines, M-series Mac, 8 threads, an empty cache, then a second start from it (2026-10-26; the old row ran from
// another app folder, whose system Metal cache was warmer):
//   per file   first start   second start   footprint in the world (second start)
//   1 (old)    248 s         28.3 s         7,427 MB      (one thread)
//   1          109.5 s       19.3 s         7,371 MB
//   8          62.0 / 83.0   11.4 / 11.5    7,249 / 7,414 MB  (the Mac's default)
//   32         75.2 / 71.4   12.1 / 11.8    7,903 / 8,201 MB
// Breath of the Wild 1.6.0 at 8 per file: 23.4 s first start (9,224 pipelines), 3.4 s second.
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
// Until 2026-10-26 each pipeline had its own file, and each write took the write lock, compiled the pipeline into a new
// archive, wrote it and listed the build folders twice: the warm-up built its pipelines one at a time (23,226 in 235 s
// on the first start, 10 ms each). Now the warm-up's threads each fill their own archive and write it every par_batch_size()
// pipelines; a build folder is made per archive, when its first pipeline is added (2026-10-26), and those that appeared
// are removed once no batch is open. Writing the file is most of the cost (Metal seems to compile the archive's code
// then: 315 s of 400 s summed over the threads), so the threads are what makes it quicker. TOTK 1.4.3, 23,226
// pipelines, M-series Mac, 8 threads, an empty cache, then a second start from it (2026-10-26; the old row ran from
// another app folder, whose system Metal cache was warmer):
//   per file   first start   second start   footprint in the world (second start)
//   1 (old)    248 s         28.3 s         7,427 MB      (one thread)
//   1          109.5 s       19.3 s         7,371 MB
//   8          62.0 / 83.0   11.4 / 11.5    7,249 / 7,414 MB  (the Mac's default)
//   32         75.2 / 71.4   12.1 / 11.8    7,903 / 8,201 MB
// Breath of the Wild 1.6.0 at 8 per file: 23.4 s first start (9,224 pipelines), 3.4 s second.
#endif
#endif
// The key only finds the file: Metal checks the functions and state, so a wrong file is a miss, never a wrong pipeline.
// On everywhere; TOTK_PIPELINE_ARCHIVE=0 turns it off. Valid for one OS version, GPU and translation chain
#if defined(GAME_MVDK) || defined(GAME_WONDER)
// (pipelines/identity.json); otherwise the folder is removed. Included by nvn_mtl.m after MLOG and g_dev.
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
// (pipelines/identity.json); otherwise the folder is removed. Included by nvn_mtl.m after MLOG and g_dev.
#else
// (pipelines/identity.json); otherwise the folder is removed (not while another process writes it: no archive that run). Included by nvn_mtl.m after MLOG and g_dev.
#endif
#endif
#pragma once
#import <Metal/Metal.h>
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdatomic.h>
#include "dmsh_chain.h"
#include "totk_shader_rt.h"
#if defined(GAME_MVDK)
#elif defined(GAME_WONDER)

#ifndef PAR_BATCH_MAC
#define PAR_BATCH_MAC 8
#endif
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#include "nvn_compiler_retry.h"   /* #2070: an add the compiler service dropped is tried again */
#include "nvn_archive_map.h"   /* an archive file is mapped, not read whole, from an external drive */

#ifndef PAR_BATCH_MAC
#define PAR_BATCH_MAC 8
#endif
#endif
#endif

static pthread_mutex_t g_par_mu = PTHREAD_MUTEX_INITIALIZER;
static NSMutableSet<NSString *> *g_par_have;                              // keys with a file
#if defined(GAME_MVDK)
static NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *g_par_open; // opened (kept: Metal keeps their memory anyway)
#elif defined(GAME_WONDER)
static NSMutableDictionary<NSString *, NSString *> *g_par_where;          // key -> the file (name) holding it
static NSMutableSet<NSString *> *g_par_pending;                           // keys in a batch not written yet
static NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *g_par_open; // opened files by name (kept: Metal keeps their memory anyway)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *g_par_open; // opened (kept: Metal keeps their memory anyway)
#else
static NSMutableDictionary<NSString *, NSString *> *g_par_where;          // key -> the file (name) holding it
static NSMutableSet<NSString *> *g_par_pending;                           // keys in a batch not written yet
static NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *g_par_open; // opened files by name (kept: Metal keeps their memory anyway)
#endif
#endif
static int g_par_on, g_par_valid;                                        // valid: files of this OS / GPU / chain exist
#if defined(GAME_MVDK)
static _Atomic uint64_t g_par_written, g_par_write_failed;
#elif defined(GAME_WONDER)
static _Atomic uint64_t g_par_written, g_par_write_failed, g_par_files, g_par_add_ns, g_par_flush_ns;
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static _Atomic uint64_t g_par_written, g_par_write_failed;
#else
static _Atomic uint64_t g_par_written, g_par_write_failed, g_par_files, g_par_add_ns, g_par_flush_ns;
#endif
#endif
static _Atomic int par_filling;                                          // the background fill (warm_fill_archive)
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static __thread int par_write_in_place;                                  // the fill's and the start-up warm-up's thread: they write at once
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static __thread int par_on_fill_thread;                                  // set on that fill's own thread: it writes in place
#else
/* Packaging (TOTK_PAR_RECHECK=1, mtl_pipeline_archive_tool): every listed pipeline is made against the archive, a key it has
   included, so one the runtime now describes otherwise is found missing and written again (par_stale); the files whose
   keys all moved go (par_prune_superseded). The archive is kept from one package to the next instead of thrown away
   whenever the runtime changed (user 2026-11-11: "如何让 快速更新 不要这么容易失效"). */
static int g_par_recheck;
/* The keys this packaging run looked up or wrote (par_archive_for, par_write): the lists' pipelines. A file holding none
   of them goes too (par_prune_superseded): its pipelines are no longer listed (2026-11-13, Ocarina of Time for an iPad:
   a translator change gave about half the shaders new keys, the old keys' files stayed, 0 removed, and the device archive
   was compiled with them). */
static NSMutableSet<NSString *> *g_par_used;
static _Atomic uint64_t g_par_stale;                                      // keys whose file missed their pipeline (par_stale)
static __thread int par_write_in_place;                                  // the fill's and the start-up warm-up's thread: they write at once
#endif
#endif

#if defined(GAME_MVDK)
#elif defined(GAME_WONDER)
/* Pipelines per file (see the top): TOTK_PIPELINE_ARCHIVE_BATCH=<1-256>, 8 on the Mac. iOS keeps one per file: it opens a
   file when a draw first needs one of its pipelines, so a bigger file would bring the others' descriptions into memory
   too, and the iPhone plays near its limit (not measured there). */
static int par_batch_size(void) {
    static int n; static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *e = getenv("TOTK_PIPELINE_ARCHIVE_BATCH");
        n = e && *e ? atoi(e) : TARGET_OS_IPHONE ? 1 : PAR_BATCH_MAC;
        if (n < 1) n = 1; if (n > 256) n = 256;
    });
    return n;
}
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
/* Pipelines per file (see the top): TOTK_PIPELINE_ARCHIVE_BATCH=<1-256>, 8 on the Mac. iOS keeps one per file: it opens a
   file when a draw first needs one of its pipelines, so a bigger file would bring the others' descriptions into memory
   too, and the iPhone plays near its limit (not measured there). */
static int par_batch_size(void) {
    static int n; static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *e = getenv("TOTK_PIPELINE_ARCHIVE_BATCH");
        n = e && *e ? atoi(e) : TARGET_OS_IPHONE ? 1 : PAR_BATCH_MAC;
        if (n < 1) n = 1; if (n > 256) n = 256;
    });
    return n;
}
#endif
#endif
static int par_enabled(void) {
    static int on; static dispatch_once_t once;
    dispatch_once(&once, ^{ const char *e = getenv("TOTK_PIPELINE_ARCHIVE"); on = !(e && !strcmp(e, "0")); });
    return on;
}
// The first run without valid archives: fill them in the background without keeping the pipelines (iOS; the full
// warm-up and the archive together passed the 4 GB limit). TOTK_PIPELINE_ARCHIVE_FILL=1 does the same on a Mac.
static int par_fill_light(void) {
#if TARGET_OS_IPHONE
    return 1;
#else
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    const char *e = getenv("TOTK_PIPELINE_ARCHIVE_FILL"); return e && !strcmp(e, "1");
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    const char *e = getenv("TOTK_PIPELINE_ARCHIVE_FILL"); return e && !strcmp(e, "1");
#else
    const char *e = getenv("TOTK_PIPELINE_ARCHIVE_FILL");
#ifdef GAME_OOT
    /* The complete OOT seed has over 42,000 shaders. On a fresh install, keep
       its precompiled libraries on disk and fill only recorded pipelines;
       loading every library defeats the seed's bounded memory use. */
    return !e || !strcmp(e, "1");
#else
    return e && !strcmp(e, "1");
#endif
#endif
#endif
#endif
}
static NSString *par_dir(void) { return [totk_rt_dir() stringByAppendingPathComponent:@"pipelines"]; }
#if defined(GAME_MVDK)
static NSString *par_file(NSString *key) { return [par_dir() stringByAppendingFormat:@"/%@.metalarchive", key]; }
#elif defined(GAME_WONDER)
static NSString *par_file(NSString *name) { return [par_dir() stringByAppendingFormat:@"/%@.metalarchive", name]; }
static NSString *par_keys_file(NSString *name) { return [par_dir() stringByAppendingFormat:@"/%@.keys", name]; }
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static NSString *par_file(NSString *key) { return [par_dir() stringByAppendingFormat:@"/%@.metalarchive", key]; }
#else
static NSString *par_file(NSString *name) { return [par_dir() stringByAppendingFormat:@"/%@.metalarchive", name]; }
static NSString *par_keys_file(NSString *name) { return [par_dir() stringByAppendingFormat:@"/%@.keys", name]; }
static NSString *par_lock_file(void) { return [totk_rt_dir() stringByAppendingPathComponent:@"pipelines.lock"]; }   // never removed
// 5 (2026-10-29): border and tile-read pipelines are keyed with their variant (nvn_mtl.m pso_archive_key); files of 4 held
// some under the plain pipeline's key, which then missed in every session.
#define PAR_SCHEMA 6   /* vertex fetches omit trailing lanes proven unused by the MSL */
/* What the folder's files are good for: the key format, the GPU and the OS. Not the translation chain (2026-11-15, user:
   "为什么要重建？这次必须重建吗？"): a new chain changes few shaders (v27 -> v28: 18 of 18,661 .metal files differ, the other
   18,643 byte-identical), and every pipeline taken from a file is made with MTLPipelineOptionFailOnBinaryArchiveMiss, which
   misses when its functions changed (par_stale writes it again). Throwing the folder away for the chain made the OOT iPad
   build compile all ~19,700 pipelines twice, and a player's first start after an update compile everything again. */
#endif
#endif
static NSDictionary *par_identity(id<MTLDevice> dev) {
#if defined(GAME_MVDK)
    return @{@"schema": @3, @"chain": @DMSH_CHAIN, @"gpu": dev.name ?: @"?",
#elif defined(GAME_WONDER)
    return @{@"schema": @4, @"chain": @DMSH_CHAIN, @"gpu": dev.name ?: @"?",
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    return @{@"schema": @3, @"chain": @DMSH_CHAIN, @"gpu": dev.name ?: @"?",
#else
    return @{@"schema": @PAR_SCHEMA, @"gpu": dev.name ?: @"?",
#endif
#endif
             @"os": NSProcessInfo.processInfo.operatingSystemVersionString ?: @"?"};
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
}
/* A stamp still carrying the chain (written before 2026-11-15) is the same identity when these three match. */
static BOOL par_same_identity(NSDictionary *stamp, NSDictionary *want) {
    if (![stamp isKindOfClass:NSDictionary.class]) return NO;
    for (NSString *k in want) if (![stamp[k] isEqual:want[k]]) return NO;
    return YES;
#endif
#endif
}
static NSString *par_hash(const void *bytes, size_t n) {
    uint8_t d[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(bytes, (CC_LONG)n, d);
    NSMutableString *s = [NSMutableString stringWithCapacity:40];
    for (int i = 0; i < 20; i++) [s appendFormat:@"%02x", d[i]];   // 160 bits name a file
    return s;
}
#if defined(GAME_MVDK)
/* The folder Metal's archive builder works in (see the top) is com.apple.gpuarchiver under a cache folder, inside a folder
   named after the bundle id when the program has one (iPhone 14: Library/Caches/<bundle id>/com.apple.gpuarchiver; a bare
   Mac binary such as build/totk-native-v143: <user cache folder>/com.apple.gpuarchiver; a packaged Mac app:
   <user cache folder>/<bundle id>/...). The first version took only confstr's user cache folder, which the iPhone app does
   not get, and removed nothing there (2026-10-21). So every candidate is watched: confstr's folder and the Caches folder,
   each with and without the bundle id. Folders under the bundle id are this app's own (own: 1); the others are shared with
   other programs. par_write removes only folders that appeared while it wrote, and writes one at a time (g_par_wmu), so a
   folder that appears then is its own. */
static pthread_mutex_t g_par_wmu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t g_par_ga_removed;
static NSArray<NSDictionary *> *par_ga_dirs(void) {   // @{path, own}
    static NSArray *dirs; static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSMutableArray *bases = [NSMutableArray array];
        char b[PATH_MAX]; if (confstr(_CS_DARWIN_USER_CACHE_DIR, b, sizeof b)) [bases addObject:@(b)];
        NSString *caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
        if (caches) [bases addObject:caches];
        NSString *bundle = NSBundle.mainBundle.bundleIdentifier;
        NSMutableArray *out = [NSMutableArray array]; NSMutableSet *seen = [NSMutableSet set];
        for (NSString *base in bases) for (int own = bundle.length ? 1 : 0; own >= 0; own--) {
            NSString *dir = [(own ? [base stringByAppendingPathComponent:bundle] : base) stringByAppendingPathComponent:@"com.apple.gpuarchiver"];
            dir = dir.stringByResolvingSymlinksInPath.stringByStandardizingPath;
            if (![seen containsObject:dir]) { [seen addObject:dir]; [out addObject:@{@"path": dir, @"own": @(own)}]; }
        }
        dirs = out;
    });
    return dirs;
#elif defined(GAME_WONDER)
/* The folder Metal's archive builder works in (see the top) is com.apple.gpuarchiver under a cache folder, inside a folder
   named after the bundle id when the program has one (iPhone 14: Library/Caches/<bundle id>/com.apple.gpuarchiver; a bare
   Mac binary such as build/totk-native-v143: <user cache folder>/com.apple.gpuarchiver; a packaged Mac app:
   <user cache folder>/<bundle id>/...). The first version took only confstr's user cache folder, which the iPhone app does
   not get, and removed nothing there (2026-10-21). So every candidate is watched: confstr's folder and the Caches folder,
   each with and without the bundle id. Folders under the bundle id are this app's own (own: 1); the others are shared with
   other programs. Removed: the folders that appeared while this program's batches were open (par_batch_begin / _end). */
static pthread_mutex_t g_par_wmu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t g_par_ga_removed;
static NSArray<NSDictionary *> *g_par_probe_ga_dirs;   // native archive probe only: isolated owned/shared folders
static NSArray<NSDictionary *> *par_ga_dirs(void) {   // @{path, own}
    if (g_par_probe_ga_dirs) return g_par_probe_ga_dirs;
    static NSArray *dirs; static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSMutableArray *bases = [NSMutableArray array];
        char b[PATH_MAX]; if (confstr(_CS_DARWIN_USER_CACHE_DIR, b, sizeof b)) [bases addObject:@(b)];
        NSString *caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
        if (caches) [bases addObject:caches];
        NSString *bundle = NSBundle.mainBundle.bundleIdentifier;
        NSMutableArray *out = [NSMutableArray array]; NSMutableSet *seen = [NSMutableSet set];
        for (NSString *base in bases) for (int own = bundle.length ? 1 : 0; own >= 0; own--) {
            NSString *dir = [(own ? [base stringByAppendingPathComponent:bundle] : base) stringByAppendingPathComponent:@"com.apple.gpuarchiver"];
            dir = dir.stringByResolvingSymlinksInPath.stringByStandardizingPath;
            if (![seen containsObject:dir]) { [seen addObject:dir]; [out addObject:@{@"path": dir, @"own": @(own)}]; }
        }
        dirs = out;
    });
    return dirs;
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* The folder Metal's archive builder works in (see the top) is com.apple.gpuarchiver under a cache folder, inside a folder
   named after the bundle id when the program has one (iPhone 14: Library/Caches/<bundle id>/com.apple.gpuarchiver; a bare
   Mac binary such as build/totk-native-v143: <user cache folder>/com.apple.gpuarchiver; a packaged Mac app:
   <user cache folder>/<bundle id>/...). The first version took only confstr's user cache folder, which the iPhone app does
   not get, and removed nothing there (2026-10-21). So every candidate is watched: confstr's folder and the Caches folder,
   each with and without the bundle id. Folders under the bundle id are this app's own (own: 1); the others are shared with
   other programs. par_write removes only folders that appeared while it wrote, and writes one at a time (g_par_wmu), so a
   folder that appears then is its own. */
static pthread_mutex_t g_par_wmu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t g_par_ga_removed;
static NSArray<NSDictionary *> *par_ga_dirs(void) {   // @{path, own}
    static NSArray *dirs; static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSMutableArray *bases = [NSMutableArray array];
        char b[PATH_MAX]; if (confstr(_CS_DARWIN_USER_CACHE_DIR, b, sizeof b)) [bases addObject:@(b)];
        NSString *caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
        if (caches) [bases addObject:caches];
        NSString *bundle = NSBundle.mainBundle.bundleIdentifier;
        NSMutableArray *out = [NSMutableArray array]; NSMutableSet *seen = [NSMutableSet set];
        for (NSString *base in bases) for (int own = bundle.length ? 1 : 0; own >= 0; own--) {
            NSString *dir = [(own ? [base stringByAppendingPathComponent:bundle] : base) stringByAppendingPathComponent:@"com.apple.gpuarchiver"];
            dir = dir.stringByResolvingSymlinksInPath.stringByStandardizingPath;
            if (![seen containsObject:dir]) { [seen addObject:dir]; [out addObject:@{@"path": dir, @"own": @(own)}]; }
        }
        dirs = out;
    });
    return dirs;
#else
#ifdef PSO4_BUILT
static int par4_on(void);                                              // nvn_pso4.h: off with TOTK_PSO_MTL4=0 or device libs
static NSUInteger par4_load_dir(id<MTLDevice> dev, uint64_t *bytes);   // nvn_pso4.h: the Metal 4 archive's own files
static BOOL par4_name(NSString *name);                                 // a Metal 4 file's name (m4:<base>, m4-<stem>)
static void par4_open_all(id<MTLDevice> dev);                          // every Metal 4 file opened in the background
#endif
#include "totk_pipeline_archive_folders.h"
/* The overlay's pipeline total (user 2026-11-03: "总计 直接显示 全部就行 不要增长"): every pipeline the archive holds
   (the app's prebuilt ones and this device's own), -1 without an archive. On iOS the warm-up leaves the shared list's
   pipelines in the archive instead of memory (576fdfd1), so the pipelines built this run only grow as play meets them. */
static int64_t par_total(void) {
    if (!g_par_on) return -1;
    pthread_mutex_lock(&g_par_mu); int64_t n = (int64_t)g_par_have.count; pthread_mutex_unlock(&g_par_mu);
    return n;
#endif
#endif
}
#if defined(GAME_MVDK)
static NSSet<NSString *> *par_ga_list(int own_only) {   // full paths of the build folders there now
    NSMutableSet *s = [NSMutableSet set];
    for (NSDictionary *d in par_ga_dirs()) {
        if (own_only && ![d[@"own"] boolValue]) continue;
        for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:d[@"path"] error:nil] ?: @[])
            if ([name hasPrefix:@"gpuarchiver-"]) [s addObject:[d[@"path"] stringByAppendingPathComponent:name]];
    }
    return s;
}
static void par_ga_remove_new(NSSet<NSString *> *before) {
    NSMutableSet<NSString *> *made = [par_ga_list(0) mutableCopy]; [made minusSet:before];
    for (NSString *path in made) {
        NSError *e = nil;
        if ([NSFileManager.defaultManager removeItemAtPath:path error:&e]) atomic_fetch_add(&g_par_ga_removed, 1);
        else { static _Atomic int said; if (atomic_fetch_add(&said, 1) < 4) MLOG("【红】管线存档：删不掉 Metal 留下的工作目录 %s（%s）", path.UTF8String, e.localizedDescription.UTF8String); }
    }
#elif defined(GAME_WONDER)
static NSSet<NSString *> *par_ga_list(int own_only) {   // full paths of the build folders there now
    NSMutableSet *s = [NSMutableSet set];
    for (NSDictionary *d in par_ga_dirs()) {
        if (own_only && ![d[@"own"] boolValue]) continue;
        for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:d[@"path"] error:nil] ?: @[])
            if ([name hasPrefix:@"gpuarchiver-"]) [s addObject:[d[@"path"] stringByAppendingPathComponent:name]];
    }
    return s;
}
static void par_ga_remove_new(NSSet<NSString *> *before) {
    NSMutableSet<NSString *> *made = [par_ga_list(0) mutableCopy]; [made minusSet:before];
    for (NSString *path in made) {
        NSError *e = nil;
        if ([NSFileManager.defaultManager removeItemAtPath:path error:&e]) atomic_fetch_add(&g_par_ga_removed, 1);
        else { static _Atomic int said; if (atomic_fetch_add(&said, 1) < 4) MLOG("【红】管线存档：删不掉 Metal 留下的工作目录 %s（%s）", path.UTF8String, e.localizedDescription.UTF8String); }
    }
}
static int g_par_startup_cleaned;   // g_par_wmu; startup deletion must never run again while batches are open
static void par_ga_cleanup_startup(void) {
    pthread_mutex_lock(&g_par_wmu);
    if (g_par_startup_cleaned) { pthread_mutex_unlock(&g_par_wmu); return; }
    NSUInteger n = 0;
    for (NSString *path in par_ga_list(1)) if ([NSFileManager.defaultManager removeItemAtPath:path error:nil]) n++;
    g_par_startup_cleaned = 1;
    pthread_mutex_unlock(&g_par_wmu);
    NSMutableArray *where = [NSMutableArray array];
    for (NSDictionary *d in par_ga_dirs()) [where addObject:[NSString stringWithFormat:@"%@（%@）", d[@"path"], [d[@"own"] boolValue] ? @"本 App 的" : @"共用"]];
    MLOG("管线存档：Metal 的工作目录查这些：%s；启动时删掉以前留下的 %lu 个", [where componentsJoinedByString:@"，"].UTF8String, (unsigned long)n);
}
/* The keys of the files in the folder (g_par_have, g_par_where); removes what a write cut short left. Returns the files' bytes. */
static uint64_t par_load_dir(NSUInteger *files) {
    NSFileManager *fm = NSFileManager.defaultManager;
    g_par_have = [NSMutableSet set]; g_par_where = [NSMutableDictionary dictionary]; g_par_pending = [NSMutableSet set];
    g_par_open = [NSMutableDictionary dictionary]; uint64_t bytes = 0; *files = 0;
    NSArray<NSString *> *names = [fm contentsOfDirectoryAtPath:par_dir() error:nil] ?: @[];
    NSSet<NSString *> *present = [NSSet setWithArray:names];
    for (NSString *name in names) {   // a file counts with its key list, written after it; the rest is a write cut short
        NSString *base = name.stringByDeletingPathExtension, *ext = name.pathExtension;
        if ([ext isEqualToString:@"keys"] && [present containsObject:[base stringByAppendingPathExtension:@"metalarchive"]]) {
            NSString *list = [NSString stringWithContentsOfFile:par_keys_file(base) encoding:NSUTF8StringEncoding error:nil];
            for (NSString *key in [list componentsSeparatedByString:@"\n"]) if (key.length) { [g_par_have addObject:key]; g_par_where[key] = base; }
            bytes += [[fm attributesOfItemAtPath:par_file(base) error:nil] fileSize]; ++*files;
        } else if ([ext isEqualToString:@"metalarchive"] ? ![present containsObject:[base stringByAppendingPathExtension:@"keys"]] : ![name isEqualToString:@"identity.json"])
            [fm removeItemAtPath:[par_dir() stringByAppendingPathComponent:name] error:nil];
    }
    return bytes;
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static NSSet<NSString *> *par_ga_list(int own_only) {   // full paths of the build folders there now
    NSMutableSet *s = [NSMutableSet set];
    for (NSDictionary *d in par_ga_dirs()) {
        if (own_only && ![d[@"own"] boolValue]) continue;
        for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:d[@"path"] error:nil] ?: @[])
            if ([name hasPrefix:@"gpuarchiver-"]) [s addObject:[d[@"path"] stringByAppendingPathComponent:name]];
    }
    return s;
}
static void par_ga_remove_new(NSSet<NSString *> *before) {
    NSMutableSet<NSString *> *made = [par_ga_list(0) mutableCopy]; [made minusSet:before];
    for (NSString *path in made) {
        NSError *e = nil;
        if ([NSFileManager.defaultManager removeItemAtPath:path error:&e]) atomic_fetch_add(&g_par_ga_removed, 1);
        else { static _Atomic int said; if (atomic_fetch_add(&said, 1) < 4) MLOG("【红】管线存档：删不掉 Metal 留下的工作目录 %s（%s）", path.UTF8String, e.localizedDescription.UTF8String); }
#else
#include "totk_pipeline_archive_publish.h"
#include "totk_pipeline_archive_files.h"
/* Pipelines the Mac compiled for this device's GPU while packaging (2026-10-29; ios/tools/device_pipelines.py, run by
   build_ipa.py): flat in the seed folder, since a pushed seed is one stream of files (install_device.py write_pack):
   pipelines-<GPU architecture>.json (schema, chain, arch), .tsv (key, file name) and pipelines-<arch>-<name>.metalarchive.
   Read where they are. A first start then takes the lists' pipelines from them and fills nothing, as a second start
   would (Breath of the Wild 1.6.0, iPhone 14: 12,453 pipelines filled in 567.8 s on the device). Only for the translation
   chain and the architecture they name (MTLDevice.architecture); the device's own files win. TOTK_PIPELINE_PREBUILT=0
   ignores them. Called under par_open_dir's once, after par_load_dir. Returns how many keys they added. */
static NSString *g_par_pre_base;              // <seed>/pipelines-<arch>-
static NSMutableSet<NSString *> *g_par_pre;   // their names in g_par_where and g_par_open (par_app_name; g_par_mu)
static NSMutableDictionary<NSString *, NSString *> *g_par_shadow;   // key -> its app file's name, for the keys a file of the
                                                                    // device's own holds (par_app_retry; g_par_mu)
static _Atomic uint64_t g_par_pre_hit, g_par_pre_miss;
static __thread int par_last_pre;             // par_archive_for's archive was one of them
/* An app file's name in g_par_where, g_par_pre and g_par_open: "app:<stem>", which no file of the device's own is called.
   Both are named <first key>-<count> (par_flush_thread), so the stem alone was also the name of a device file: on
   2026-12-13, 348 of Tears of the Kingdom's 7,695 own files and 353 of Breath of the Wild's 5,758 had the name of one of
   the app's files, 335 and 353 of them with other keys, and a key such a file held was looked up in the app's file of
   that name, missed, and was compiled and written into one more file. Metal 4 files keep their names ("m4-" the app's,
   "m4:" the device's own, nvn_pso4.h). */
static NSString *const k_par_app = @"app:";
static NSString *par_app_name(NSString *stem) {
#ifdef PSO4_BUILT
    if (par4_name(stem)) return stem;
#endif
    return [k_par_app stringByAppendingString:stem];
}
static NSString *par_pre_file(NSString *name) {
    NSString *stem = [name hasPrefix:k_par_app] ? [name substringFromIndex:k_par_app.length] : name;
    return [g_par_pre_base stringByAppendingFormat:@"%@.metalarchive", stem];
}
static NSUInteger par_load_prebuilt(id<MTLDevice> dev) {
    g_par_pre = [NSMutableSet set]; g_par_shadow = [NSMutableDictionary dictionary];
    const char *off = getenv("TOTK_PIPELINE_PREBUILT"), *seed = getenv("TOTK_SHADER_SEED_DIR");
    NSString *arch = dev.architecture.name, *dir = seed && *seed ? @(seed) : nil;
#if !TARGET_OS_IPHONE
    NSString *packaged = exe_rel("pipelines");
    if ([NSFileManager.defaultManager fileExistsAtPath:[packaged stringByAppendingFormat:@"/pipelines-%@.json", arch]]) dir = packaged;
    if (!dir) {   // the Mac app's own (build_app.py mac_pipelines; the launcher names no seed): build/pipelines since 2026-11-03,
        dir = exe_rel("pipelines");   // beside the shader data bundle, which they would change on every packaging; before, the seed
        if (![NSFileManager.defaultManager fileExistsAtPath:dir]) dir = exe_rel("shader-seed");
    }
#endif
    if ((off && !strcmp(off, "0")) || !dir.length || !arch.length) return 0;
    NSString *base = [dir stringByAppendingPathComponent:[@"pipelines-" stringByAppendingString:arch]];
    NSData *jd = [NSData dataWithContentsOfFile:[base stringByAppendingString:@".json"]];
    NSDictionary *stamp = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![stamp isKindOfClass:NSDictionary.class]) {
        NSMutableArray *other = [NSMutableArray array];
        for (NSString *n in [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:nil] ?: @[])
            if ([n hasPrefix:@"pipelines-"] && [n hasSuffix:@".json"]) [other addObject:[[n substringFromIndex:10] stringByDeletingPathExtension]];
        if (other.count) MLOG("管线存档：App 带的 Mac 编好的管线是给 %s 的，这台设备的 GPU 是 %s，首次启动照常在本机填充",
                              [other componentsJoinedByString:@"、"].UTF8String, arch.UTF8String);
        return 0;
#endif
    }
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
    if (![stamp[@"schema"] isEqual:@PAR_SCHEMA] || ![stamp[@"chain"] isEqual:@DMSH_CHAIN] || ![stamp[@"arch"] isEqual:arch]) {
        MLOG("【红】管线存档：App 带的 Mac 编好的管线不对（格式 %s / 翻译链 %s / GPU %s，本机 %d / %s / %s），不用", [[stamp[@"schema"] description] UTF8String],
             [[stamp[@"chain"] description] UTF8String], [[stamp[@"arch"] description] UTF8String], PAR_SCHEMA, DMSH_CHAIN, arch.UTF8String);
        return 0;
    }
    NSString *index = [NSString stringWithContentsOfFile:[base stringByAppendingString:@".tsv"] encoding:NSUTF8StringEncoding error:nil];
    NSUInteger n = 0, twice = 0; NSMutableSet<NSString *> *listed = [NSMutableSet set];
    for (NSString *line in [index componentsSeparatedByString:@"\n"]) {
        NSArray<NSString *> *c = [line componentsSeparatedByString:@"\t"];
        if (c.count != 2 || !c[0].length || !c[1].length || [c[1] containsString:@"/"]) continue;
#ifdef PSO4_BUILT
        /* TOTK_PSO_MTL4=0 (A/B): skip the app's Metal 4 entries before duplicate tracking so they neither shadow local
           legacy files, trigger false duplicate counts, nor stop par_write from filling the legacy archive on this run. */
        if (!par4_on() && par4_name(c[1])) continue;
#endif
        /* A key listed twice: the App's index must give each key one file (build_app.py mac_pipeline_files). 2026-11-15:
           a pipeline written again stayed listed in its old file too, the old row came first, and the game took that
           stale pipeline, which Metal refused (14 mesh pipelines compiled again at every start): red, so it is seen. */
        if ([listed containsObject:c[0]]) { twice++; continue; }
        [listed addObject:c[0]];
        /* Metal 4 entries (m4-<stem>) in the App's index cannot be opened by the legacy MTLBinaryArchive API: skip them
           whenever Metal 4 is not compiled in or disabled at runtime (TOTK_PSO_MTL4=0 / TOTK_SHADER_DEVICE_LIBS=1), so
           they never shadow a device's own legacy file or pollute g_par_have. */
#ifdef PSO4_BUILT
        if (par4_name(c[1]) && !par4_on()) continue;
#else
        if ([c[1] hasPrefix:@"m4-"]) continue;
#endif
        NSString *own = g_par_where[c[0]], *app = par_app_name(c[1]);
        /* The device's own file wins; the app's is asked when it misses (par_app_retry): it was written after one of the
           app's files missed (an older macOS took them), or by another app of the game (other libraries). */
#ifdef PSO4_BUILT
        if (own && !(par4_name(c[1]) && !par4_name(own))) {   // but not an old file over a Metal 4 one (nvn_pso4.h)
            if (!par4_name(c[1]) && !par4_name(own)) g_par_shadow[c[0]] = app;
            continue;
        }
#else
        if (own) { g_par_shadow[c[0]] = app; continue; }
#endif
        [g_par_have addObject:c[0]]; g_par_where[c[0]] = app; [g_par_pre addObject:app]; n++;
    }
    if (twice) MLOG("【红】管线存档：App 带的索引里有 %lu 个键重复（每个键应只对应一个文件；用的是先列的那个，可能是旧的），重新打包", (unsigned long)twice);
    g_par_pre_base = [base stringByAppendingString:@"-"];
    return n;
}
/* The folder for this OS version, GPU and chain: another identity's folder is removed (par_pub_wipe), identity.json is
   written under the shared lock (a start cleaning the folder must not take the stamp's temp file). 0: the archive stays
   off this run (another process of the app writes the folder for another identity, or the lock cannot be taken). */
static int par_open_identity(id<MTLDevice> dev) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *stamp_path = [par_dir() stringByAppendingPathComponent:@"identity.json"];
    NSData *sd = [NSData dataWithContentsOfFile:stamp_path];
    NSDictionary *stamp = sd ? [NSJSONSerialization JSONObjectWithData:sd options:0 error:nil] : nil;
    [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.metalarchive"] error:nil];   // layouts of earlier tests
    [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.json"] error:nil];
    if (par_same_identity(stamp, par_identity(dev)) && stamp[@"chain"] && ![stamp[@"chain"] isEqual:@DMSH_CHAIN])
        MLOG("管线存档：翻译链 %s → %s，存档保留；着色器变了的管线逐条重编", [[stamp[@"chain"] description] UTF8String], DMSH_CHAIN);
    if (!par_same_identity(stamp, par_identity(dev)) && [fm fileExistsAtPath:par_dir()]) {
        if (stamp) MLOG("管线存档：系统版本、GPU 或存档格式变了，删掉重建（翻译链变了不删：着色器变了的管线取存档时 Metal 认不出，逐条重编）");
        if (!par_pub_wipe(par_dir(), par_lock_file())) {   // totk_pipeline_archive_publish.h
            MLOG("【红】[pipeline-archive] another process of the app is writing %s for another system, GPU or chain: no archive this run", par_dir().UTF8String);
            return 0;
        }
    }
    [fm createDirectoryAtPath:par_dir() withIntermediateDirectories:YES attributes:nil error:nil];
    int lk = par_pub_lock(par_lock_file(), LOCK_SH);
    if (lk < 0) {   // nothing is written to the folder without the lock
        MLOG("【红】[pipeline-archive] cannot lock %s (%s): no archive this run", par_lock_file().UTF8String, strerror(errno));
        return 0;
    }
    NSMutableDictionary *written = [par_identity(dev) mutableCopy];
    written[@"chain"] = @DMSH_CHAIN;   // for the log line above only; par_same_identity does not compare it
    [[NSJSONSerialization dataWithJSONObject:written options:NSJSONWritingSortedKeys error:nil] writeToFile:stamp_path atomically:YES];
    par_pub_unlock(lk);
    return 1;
#endif
#endif
}
// Once: the folder of this OS version, GPU and chain, and the keys it has files for.
static void par_open_dir(id<MTLDevice> dev) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        if (!par_enabled()) return;
#if defined(GAME_MVDK)
        NSFileManager *fm = NSFileManager.defaultManager;
        /* The app's own folders (under its bundle id) hold only build folders left by earlier runs (a crash in a write;
           before par_ga_remove_new, every write). Removed in the background, holding the write lock so no write is under
           way. Shared folders (a bare binary's) keep everything but what par_write itself made. */
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            pthread_mutex_lock(&g_par_wmu); NSUInteger n = 0;
            for (NSString *path in par_ga_list(1)) if ([NSFileManager.defaultManager removeItemAtPath:path error:nil]) n++;
            pthread_mutex_unlock(&g_par_wmu);
            NSMutableArray *where = [NSMutableArray array];
            for (NSDictionary *d in par_ga_dirs()) [where addObject:[NSString stringWithFormat:@"%@（%@）", d[@"path"], [d[@"own"] boolValue] ? @"本 App 的" : @"共用"]];
            MLOG("管线存档：Metal 的工作目录查这些：%s；启动时删掉以前留下的 %lu 个", [where componentsJoinedByString:@"，"].UTF8String, (unsigned long)n);
        });
        NSString *stamp_path = [par_dir() stringByAppendingPathComponent:@"identity.json"];
        NSData *sd = [NSData dataWithContentsOfFile:stamp_path];
        NSDictionary *stamp = sd ? [NSJSONSerialization JSONObjectWithData:sd options:0 error:nil] : nil;
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.metalarchive"] error:nil];   // layouts of earlier tests
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.json"] error:nil];
        if (![stamp isEqual:par_identity(dev)] && [fm fileExistsAtPath:par_dir()]) {
            if (stamp) MLOG("管线存档：系统版本、GPU 或翻译链变了，删掉重建");
            [fm removeItemAtPath:par_dir() error:nil];
        }
        [fm createDirectoryAtPath:par_dir() withIntermediateDirectories:YES attributes:nil error:nil];
        [[NSJSONSerialization dataWithJSONObject:par_identity(dev) options:NSJSONWritingSortedKeys error:nil] writeToFile:stamp_path atomically:YES];
        g_par_have = [NSMutableSet set]; g_par_open = [NSMutableDictionary dictionary]; uint64_t bytes = 0;
        for (NSString *name in [fm contentsOfDirectoryAtPath:par_dir() error:nil] ?: @[]) if ([name hasSuffix:@".metalarchive"]) {
            [g_par_have addObject:name.stringByDeletingPathExtension];
            bytes += [[fm attributesOfItemAtPath:[par_dir() stringByAppendingPathComponent:name] error:nil] fileSize];
        }
#elif defined(GAME_WONDER)
        NSFileManager *fm = NSFileManager.defaultManager;
        /* Only earlier runs' owned folders may be removed. Finish before dispatch_once publishes the archive to any
           writer: batches no longer hold g_par_wmu while Metal uses their build folders. Shared folders stay intact. */
        par_ga_cleanup_startup();
        NSString *stamp_path = [par_dir() stringByAppendingPathComponent:@"identity.json"];
        NSData *sd = [NSData dataWithContentsOfFile:stamp_path];
        NSDictionary *stamp = sd ? [NSJSONSerialization JSONObjectWithData:sd options:0 error:nil] : nil;
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.metalarchive"] error:nil];   // layouts of earlier tests
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.json"] error:nil];
        if (![stamp isEqual:par_identity(dev)] && [fm fileExistsAtPath:par_dir()]) {
            if (stamp) MLOG("管线存档：系统版本、GPU 或翻译链变了，删掉重建");
            [fm removeItemAtPath:par_dir() error:nil];
        }
        [fm createDirectoryAtPath:par_dir() withIntermediateDirectories:YES attributes:nil error:nil];
        [[NSJSONSerialization dataWithJSONObject:par_identity(dev) options:NSJSONWritingSortedKeys error:nil] writeToFile:stamp_path atomically:YES];
        NSUInteger files = 0; uint64_t bytes = par_load_dir(&files);
#else
#if defined(GAME_SSBU)
        NSFileManager *fm = NSFileManager.defaultManager;
        /* The app's own folders (under its bundle id) hold only build folders left by earlier runs (a crash in a write;
           before par_ga_remove_new, every write). Removed in the background, holding the write lock so no write is under
           way. Shared folders (a bare binary's) keep everything but what par_write itself made. */
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            pthread_mutex_lock(&g_par_wmu); NSUInteger n = 0;
            for (NSString *path in par_ga_list(1)) if ([NSFileManager.defaultManager removeItemAtPath:path error:nil]) n++;
            pthread_mutex_unlock(&g_par_wmu);
            NSMutableArray *where = [NSMutableArray array];
            for (NSDictionary *d in par_ga_dirs()) [where addObject:[NSString stringWithFormat:@"%@（%@）", d[@"path"], [d[@"own"] boolValue] ? @"本 App 的" : @"共用"]];
            MLOG("管线存档：Metal 的工作目录查这些：%s；启动时删掉以前留下的 %lu 个", [where componentsJoinedByString:@"，"].UTF8String, (unsigned long)n);
        });
        NSString *stamp_path = [par_dir() stringByAppendingPathComponent:@"identity.json"];
        NSData *sd = [NSData dataWithContentsOfFile:stamp_path];
        NSDictionary *stamp = sd ? [NSJSONSerialization JSONObjectWithData:sd options:0 error:nil] : nil;
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.metalarchive"] error:nil];   // layouts of earlier tests
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.json"] error:nil];
        if (![stamp isEqual:par_identity(dev)] && [fm fileExistsAtPath:par_dir()]) {
            if (stamp) MLOG("管线存档：系统版本、GPU 或翻译链变了，删掉重建");
            [fm removeItemAtPath:par_dir() error:nil];
        }
        [fm createDirectoryAtPath:par_dir() withIntermediateDirectories:YES attributes:nil error:nil];
        [[NSJSONSerialization dataWithJSONObject:par_identity(dev) options:NSJSONWritingSortedKeys error:nil] writeToFile:stamp_path atomically:YES];
        g_par_have = [NSMutableSet set]; g_par_open = [NSMutableDictionary dictionary]; uint64_t bytes = 0;
        for (NSString *name in [fm contentsOfDirectoryAtPath:par_dir() error:nil] ?: @[]) if ([name hasSuffix:@".metalarchive"]) {
            [g_par_have addObject:name.stringByDeletingPathExtension];
            bytes += [[fm attributesOfItemAtPath:[par_dir() stringByAppendingPathComponent:name] error:nil] fileSize];
        }
#elif defined(GAME_TMNT)
        NSFileManager *fm = NSFileManager.defaultManager;
        /* The app's own folders (under its bundle id) hold only build folders left by earlier runs (a crash in a write;
           before par_ga_remove_new, every write). Removed in the background, holding the write lock so no write is under
           way. Shared folders (a bare binary's) keep everything but what par_write itself made. */
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            pthread_mutex_lock(&g_par_wmu); NSUInteger n = 0;
            for (NSString *path in par_ga_list(1)) if ([NSFileManager.defaultManager removeItemAtPath:path error:nil]) n++;
            pthread_mutex_unlock(&g_par_wmu);
            NSMutableArray *where = [NSMutableArray array];
            for (NSDictionary *d in par_ga_dirs()) [where addObject:[NSString stringWithFormat:@"%@（%@）", d[@"path"], [d[@"own"] boolValue] ? @"本 App 的" : @"共用"]];
            MLOG("管线存档：Metal 的工作目录查这些：%s；启动时删掉以前留下的 %lu 个", [where componentsJoinedByString:@"，"].UTF8String, (unsigned long)n);
        });
        NSString *stamp_path = [par_dir() stringByAppendingPathComponent:@"identity.json"];
        NSData *sd = [NSData dataWithContentsOfFile:stamp_path];
        NSDictionary *stamp = sd ? [NSJSONSerialization JSONObjectWithData:sd options:0 error:nil] : nil;
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.metalarchive"] error:nil];   // layouts of earlier tests
        [fm removeItemAtPath:[totk_rt_dir() stringByAppendingPathComponent:@"pipelines.json"] error:nil];
        if (![stamp isEqual:par_identity(dev)] && [fm fileExistsAtPath:par_dir()]) {
            if (stamp) MLOG("管线存档：系统版本、GPU 或翻译链变了，删掉重建");
            [fm removeItemAtPath:par_dir() error:nil];
        }
        [fm createDirectoryAtPath:par_dir() withIntermediateDirectories:YES attributes:nil error:nil];
        [[NSJSONSerialization dataWithJSONObject:par_identity(dev) options:NSJSONWritingSortedKeys error:nil] writeToFile:stamp_path atomically:YES];
        /* The package's archive is read-only. Import missing entries only when its
           GPU/OS/translation identity matches; other Macs build their own. */
        const char *prepared_path = getenv("TMNT_PIPELINE_ARCHIVE");
        if (prepared_path && *prepared_path) {
            NSString *prepared = @(prepared_path);
            NSData *data = [NSData dataWithContentsOfFile:[prepared stringByAppendingPathComponent:@"identity.json"]];
            NSDictionary *identity = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
            if ([identity isEqual:par_identity(dev)]) {
                for (NSString *name in [fm contentsOfDirectoryAtPath:prepared error:nil]) {
                    if (![name hasSuffix:@".metalarchive"]) continue;
                    NSString *destination = [par_dir() stringByAppendingPathComponent:name];
                    if (![fm fileExistsAtPath:destination])
                        [fm copyItemAtPath:[prepared stringByAppendingPathComponent:name] toPath:destination error:nil];
                }
            }
        }
        g_par_have = [NSMutableSet set]; g_par_open = [NSMutableDictionary dictionary]; uint64_t bytes = 0;
        for (NSString *name in [fm contentsOfDirectoryAtPath:par_dir() error:nil] ?: @[]) if ([name hasSuffix:@".metalarchive"]) {
            [g_par_have addObject:name.stringByDeletingPathExtension];
            bytes += [[fm attributesOfItemAtPath:[par_dir() stringByAppendingPathComponent:name] error:nil] fileSize];
        }
#else
        /* Only earlier runs' owned folders may be removed. Finish before dispatch_once publishes the archive to any
           writer: batches no longer hold g_par_wmu while Metal uses their build folders. Shared folders stay intact. */
        par_ga_cleanup_startup();
        if (!par_open_identity(dev)) return;
        NSUInteger files = 0; uint64_t bytes = par_load_dir(&files);
#ifdef PSO4_BUILT
        uint64_t bytes4 = 0; NSUInteger files4 = par4_load_dir(dev, &bytes4);   // after the old files: a key in both is the Metal 4 file's
        if (files4) MLOG("Metal 4 管线存档：本机 %lu 个文件（共 %.1f MB）", (unsigned long)files4, bytes4 / 1048576.0);
#endif
        uint64_t own = g_par_have.count, pre = par_load_prebuilt(dev);
#endif
#endif
        g_par_on = 1; g_par_valid = g_par_have.count > 0;
#if defined(GAME_MVDK)
        if (g_par_valid) MLOG("管线存档：%lu 条管线各有一个文件（共 %.1f MB），用到哪条才打开哪条", (unsigned long)g_par_have.count, bytes / 1048576.0);
        else MLOG("管线存档：还没有，这次%s", par_fill_light() ? "在后台把管线清单收进存档（不常驻）" : "边玩边收（游戏空闲时在后台写）");
#elif defined(GAME_WONDER)
        if (g_par_valid) MLOG("管线存档：%lu 条管线在 %lu 个文件里（共 %.1f MB），用到哪个才打开哪个", (unsigned long)g_par_have.count, (unsigned long)files, bytes / 1048576.0);
        else MLOG("管线存档：还没有，这次%s", par_fill_light() ? "在后台把管线清单收进存档（不常驻）" : "边玩边收（游戏空闲时在后台写）");
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
        if (g_par_valid) MLOG("管线存档：%lu 条管线各有一个文件（共 %.1f MB），用到哪条才打开哪条", (unsigned long)g_par_have.count, bytes / 1048576.0);
        else MLOG("管线存档：还没有，这次%s", par_fill_light() ? "在后台把管线清单收进存档（不常驻）" : "边玩边收（游戏空闲时在后台写）");
#else
#ifdef PSO4_BUILT
        par4_open_all(dev);   // the Metal 4 files, in the background (a first open from a USB drive took up to 0.8 s)
#endif
        if (pre) MLOG("管线存档：App 带了 Mac 为这台设备的 GPU（%s）编好的 %llu 条管线，首次启动不用填充；本机自己的 %llu 条", dev.architecture.name.UTF8String,
                      (unsigned long long)pre, (unsigned long long)own);
        if (g_par_valid && own) MLOG("管线存档：%llu 条管线在 %lu 个文件里（共 %.1f MB），用到哪个才打开哪个", (unsigned long long)own, (unsigned long)files, bytes / 1048576.0);
        else if (!g_par_valid) MLOG("管线存档：还没有，这次%s", par_fill_light() ? "在后台把管线清单收进存档（不常驻）" : "边玩边收（游戏空闲时在后台写）");
#endif
#endif
    });
}
// The archive with this pipeline's code, or nil (no file yet; off).
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_OOT) || defined(GAME_TOTK2) || defined(GAME_BOTW2) || (TARGET_OS_IPHONE && defined(GAME_TOTK_RT))
/* Ocarina of Time: at most TOTK_PAR_OPEN_MAX (256) archive files stay open, least recently used out first; 0 keeps every
   one (A/B). iOS: an open archive keeps its file mapped, one vnode each, and the iPad (A16) has about 11,400 for the whole
   device: with the device archive at one file per pipeline (19,750 files, 2026-11-13) the warm-up kept every one open and
   the system ended the game with jetsam reason vnode-limit (JetsamEvent-2026-11-13-090255, 735 MB resident). The Mac
   (2026-11-16): each open archive keeps about 116 KB of Metal's flatbuffers on the heap, 3,878 of them 452 MB after the
   warm-up opened the App's 3,800 files (heap with MallocStackLogging, scratch/runs/2026-11/oot-mem10g/msl-1). A pipeline
   already made does not need its archive; a later lookup in a closed file opens it again. Under g_par_mu.
   Tears of the Kingdom NS2 and Breath of the Wild NS2: the same limit, but only from the end of the start-up warm-up on.
   The warm-up keeps every file it opens, since its rows come back to the same files; then all of them close (par_close_all)
   and the limit starts. On iOS the other lists are filled into the archive after that, with the limit on: each open file
   holds a vnode there. TOTK_PAR_CLOSE=0 keeps every file (A/B). */
static NSMutableArray<NSString *> *g_par_open_lru; static uint64_t g_par_open_closed;
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
#if TARGET_OS_IPHONE
static int g_par_lru_live = 1;   // iOS vnode cap (~11,400 system-wide): keep open-archive LRU active during warm-up too
#else
static int g_par_lru_live;   // set by par_close_all; under g_par_mu
#endif
static int par_close_off(void) { const char *e = getenv("TOTK_PAR_CLOSE"); return e && !strcmp(e, "0"); }
#endif
/* Adaptive default open-archive LRU cap: on iOS GAME_TOTK_RT, devices with <6 GiB Metal working set (4-6 GB iPhones /
   base iPads) keep at most 128 archives open; >=6 GiB keeps 256. TOTK_PAR_OPEN_MAX still overrides (0 disables). */
static NSUInteger par_open_cap_for_ws(uint64_t ws, const char *e) {
#if TARGET_OS_IPHONE && defined(GAME_TOTK_RT)
    const long dflt = (ws > 0 && ws < (6ull << 30)) ? 128 : 256;
#else
    (void)ws;
    const long dflt = 256;
#endif
    long v = e && *e ? atol(e) : dflt;
    return v == 0 ? NSUIntegerMax : (NSUInteger)(v < 8 ? 8 : v);
}
static NSUInteger par_open_cap(void) {
    static NSUInteger cap; static dispatch_once_t once;
    dispatch_once(&once, ^{
#if TARGET_OS_IPHONE && defined(GAME_TOTK_RT)
        const uint64_t ws = g_dev ? (uint64_t)g_dev.recommendedMaxWorkingSetSize : 0;
#else
        const uint64_t ws = 0;
#endif
        cap = par_open_cap_for_ws(ws, getenv("TOTK_PAR_OPEN_MAX"));
    });
    return cap;
}
static void par_open_note(NSString *name) {
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
    if (!g_par_lru_live) return;
#endif
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
    if (par_close_off()) return;
#endif
    const NSUInteger cap = par_open_cap();
    if (cap == NSUIntegerMax) return;
    if (!g_par_open_lru) g_par_open_lru = [NSMutableArray array];
    [g_par_open_lru removeObject:name]; [g_par_open_lru addObject:name];   // most recent last
    while (g_par_open_lru.count > cap) {
        NSString *old = g_par_open_lru[0]; [g_par_open_lru removeObjectAtIndex:0];
        [g_par_open removeObjectForKey:old];
        if (g_par_open_closed++ % 2000 == 0)
            MLOG("pipeline archive: at most %lu files open at a time (vnodes): %llu closed so far", (unsigned long)cap, (unsigned long long)g_par_open_closed);
    }
}
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
/* Closes every open archive file and starts the limit: at the end of the warm-up, or at the start without one. The
   dictionary is swapped under g_par_mu and the old one released outside it. A lookup in flight holds its own reference, and a
   later miss opens its file again (g_par_where stays). A second call keeps the files: the limit already bounds them. */
static void par_close_all(const char *why) {
    if (par_close_off()) return;
    NSMutableDictionary<NSString *, id<MTLBinaryArchive>> *old;
    pthread_mutex_lock(&g_par_mu);
    if (g_par_lru_live) { pthread_mutex_unlock(&g_par_mu); return; }
    old = g_par_open; g_par_open = [NSMutableDictionary dictionary]; [g_par_open_lru removeAllObjects]; g_par_lru_live = 1;
    pthread_mutex_unlock(&g_par_mu);
    MLOG("[pipeline-archive] closed %lu archive files (%s); a later miss reopens its file", (unsigned long)old.count, why);
    old = nil;
}
#endif
/* Residency-pressure trim: drop least-recently-used open pipeline archive handles down to keep (cap/4, clamped to
   [8, 64] and < cap) and release the MTLBinaryArchive objects outside g_par_mu. Repeated calls while pressure persists
   are a no-op once open count is at or below keep. Respects TOTK_PAR_OPEN_MAX=0 (disabled). */
__attribute__((unused)) static NSUInteger par_evict_pressure(void) {
    if (!g_par_on) return 0;
    const NSUInteger cap = par_open_cap();
    if (cap == NSUIntegerMax) return 0;
    NSUInteger keep = cap / 4;
    if (keep < 8) keep = 8;
    if (keep > 64) keep = 64;
    if (keep >= cap) keep = cap / 2;
    NSMutableArray<id<MTLBinaryArchive>> *dropped = nil;
    NSUInteger closed = 0, left = 0;
    uint64_t total_closed = 0;
    pthread_mutex_lock(&g_par_mu);
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
    if (!g_par_lru_live || par_close_off()) { pthread_mutex_unlock(&g_par_mu); return 0; }
#endif
    if (g_par_open_lru && g_par_open_lru.count > keep) {
        dropped = [NSMutableArray arrayWithCapacity:g_par_open_lru.count - keep];
        while (g_par_open_lru.count > keep) {
            NSString *old = g_par_open_lru[0]; [g_par_open_lru removeObjectAtIndex:0];
            id<MTLBinaryArchive> a = g_par_open[old];
            if (a) [dropped addObject:a];
            [g_par_open removeObjectForKey:old];
            closed++;
            g_par_open_closed++;
        }
        left = g_par_open_lru.count;
        total_closed = g_par_open_closed;
    }
    pthread_mutex_unlock(&g_par_mu);
    dropped = nil;   // release Metal binary archive objects outside g_par_mu
    if (closed) {
        static uint64_t trim_logs;
        if (trim_logs++ < 8 || trim_logs % 50 == 0)
            MLOG("pipeline archive: pressure trim closed %lu files (%lu open left, %llu closed total)",
                 (unsigned long)closed, (unsigned long)left, (unsigned long long)total_closed);
    }
    return closed;
}
#define PAR_OPEN_NOTE(name) par_open_note(name)
#else
#define PAR_OPEN_NOTE(name) ((void)0)
__attribute__((unused)) static NSUInteger par_evict_pressure(void) { return 0; }
#endif
/* The file is opened outside g_par_mu: Metal reads an archive's header when it opens it, and with the lock held every other
   thread's lookup (fill_row's "is it there", pso_new) waited for it. The packaging's archive check opened its 3,791 files so,
   one at a time, while 7 of its 8 threads waited on the lock (2026-11-16, scratch/runs/2026-11/express-speed/profiles-1:
   12,000 of the busy samples in the lock). Two threads that open the same file at once keep the one registered first. */
/* Files actually opened by par_archive_for and the time it took (the frame record's @par_opens / @par_open_ms,
   hle_nvn.c): 2026-11-17, OOT with the memory saver built 366 pipelines in the world at 4 ms each, up to 63 ms. */
static _Atomic uint64_t g_par_opens, g_par_open_ns;
void mtl_par_open_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load(&g_par_opens); *ns = atomic_load(&g_par_open_ns); }
#endif
#endif
static id<MTLBinaryArchive> par_archive_for(id<MTLDevice> dev, NSString *key) {
    par_open_dir(dev);
    if (!g_par_on || !key) return nil;
    pthread_mutex_lock(&g_par_mu);
#if defined(GAME_MVDK)
    id<MTLBinaryArchive> a = g_par_open[key];
    if (!a && [g_par_have containsObject:key]) {
        MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new]; d.url = [NSURL fileURLWithPath:par_file(key)];
        NSError *e = nil; a = [dev newBinaryArchiveWithDescriptor:d error:&e];
        if (a) g_par_open[key] = a;
        else { [g_par_have removeObject:key]; [NSFileManager.defaultManager removeItemAtPath:par_file(key) error:nil]; }
    }
#elif defined(GAME_WONDER)
    NSString *name = g_par_where[key];
    id<MTLBinaryArchive> a = name ? g_par_open[name] : nil;
    if (!a && name) {
        MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new]; d.url = [NSURL fileURLWithPath:par_file(name)];
        NSError *e = nil; a = [dev newBinaryArchiveWithDescriptor:d error:&e];
        if (a) g_par_open[name] = a;
        else {   // unreadable: its pipelines are compiled again and written to new files
            for (NSString *k in [g_par_where allKeysForObject:name]) { [g_par_have removeObject:k]; [g_par_where removeObjectForKey:k]; }
            [NSFileManager.defaultManager removeItemAtPath:par_file(name) error:nil]; [NSFileManager.defaultManager removeItemAtPath:par_keys_file(name) error:nil];
        }
    }
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    id<MTLBinaryArchive> a = g_par_open[key];
    if (!a && [g_par_have containsObject:key]) {
        MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new]; d.url = [NSURL fileURLWithPath:par_file(key)];
        NSError *e = nil; a = [dev newBinaryArchiveWithDescriptor:d error:&e];
        if (a) g_par_open[key] = a;
        else { [g_par_have removeObject:key]; [NSFileManager.defaultManager removeItemAtPath:par_file(key) error:nil]; }
    }
#else
    if (g_par_recheck) { if (!g_par_used) g_par_used = [NSMutableSet set]; [g_par_used addObject:key]; }
    NSString *name = g_par_where[key];
#ifdef PSO4_BUILT
    if (name && par4_name(name)) { pthread_mutex_unlock(&g_par_mu); par_last_pre = 0; return nil; }   // a Metal 4 file (nvn_pso4.h): not this API's
#endif
    int pre = name && [g_par_pre containsObject:name];
    id<MTLBinaryArchive> a = name ? g_par_open[name] : nil;
    if (a) PAR_OPEN_NOTE(name);
    NSString *path = !a && name ? (pre ? par_pre_file(name) : par_file(name)) : nil;
#endif
#endif
    pthread_mutex_unlock(&g_par_mu);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
    if (path) {
        MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new]; d.url = [NSURL fileURLWithPath:path];
        uint64_t open_t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        NSError *e = nil; arch_map_begin(); id<MTLBinaryArchive> opened = [dev newBinaryArchiveWithDescriptor:d error:&e]; arch_map_end();   // mapped, not read whole, from an external drive (nvn_archive_map.h)
        uint64_t open_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - open_t0;
        atomic_fetch_add(&g_par_opens, 1); atomic_fetch_add(&g_par_open_ns, open_ns);
        if (open_ns >= 20000000ull) {   // which file, how big, how long (2026-11-17 OOT: one open took 210 ms in the world)
            struct stat st; long long bytes = stat(path.fileSystemRepresentation, &st) ? -1 : (long long)st.st_size;
            MLOG("管线存档：打开 %s（%lld KB）用了 %.1f ms", name.UTF8String, bytes / 1024, open_ns / 1e6);
        }
        pthread_mutex_lock(&g_par_mu);
        if ((a = g_par_open[name])) PAR_OPEN_NOTE(name);   // another thread opened it meanwhile
        else if (opened) { a = g_par_open[name] = opened; PAR_OPEN_NOTE(name); static int told; if (!told && arch_map_count()) { told = 1; MLOG("管线存档：文件按映射打开（App 在外置盘上也不整份读进内存，nvn_archive_map.h）"); } }
        else if ([g_par_where[key] isEqualToString:name]) {   // unreadable: its pipelines are compiled again and written to new files (the app's own files stay)
            for (NSString *k in [g_par_where allKeysForObject:name]) { [g_par_have removeObject:k]; [g_par_where removeObjectForKey:k]; }
            if (pre) [g_par_pre removeObject:name];
            else { [NSFileManager.defaultManager removeItemAtPath:par_file(name) error:nil]; [NSFileManager.defaultManager removeItemAtPath:par_keys_file(name) error:nil]; }
        }
        pthread_mutex_unlock(&g_par_mu);
    }
    par_last_pre = a && pre;
#endif
#endif
    return a;
}
#if defined(GAME_MVDK)
// One pipeline as its own file (a temporary name, then renamed). Adding compiles the pipeline once more, through the
// compiler service the game uses too, so only the fill and the start-up warm-up do it (par_add).
static void par_write(id<MTLDevice> dev, NSString *key, id desc) {
    pthread_mutex_lock(&g_par_mu); BOOL have = [g_par_have containsObject:key]; pthread_mutex_unlock(&g_par_mu);
    if (have) return;   // another variant under the same key: keep the first
    NSError *e = nil; BOOL ok;
    NSString *path = par_file(key), *temp = [path stringByAppendingString:@".tmp"];
    pthread_mutex_lock(&g_par_wmu);
    NSSet<NSString *> *before = par_ga_list(0);
    @autoreleasepool {
        id<MTLBinaryArchive> a = [dev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&e];
        ok = a && ([desc isKindOfClass:MTLRenderPipelineDescriptor.class] ? [a addRenderPipelineFunctionsWithDescriptor:desc error:&e]
                                                                          : [a addComputePipelineFunctionsWithDescriptor:desc error:&e]);
        if (ok) ok = [a serializeToURL:[NSURL fileURLWithPath:temp] error:&e] && rename(temp.fileSystemRepresentation, path.fileSystemRepresentation) == 0;
    }
    par_ga_remove_new(before);
    pthread_mutex_unlock(&g_par_wmu);
    if (!ok) { unlink(temp.fileSystemRepresentation);
               if (atomic_fetch_add(&g_par_write_failed, 1) < 4) MLOG("【红】管线存档：写不了（%s）", e ? e.localizedDescription.UTF8String : "改名失败"); return; }
    pthread_mutex_lock(&g_par_mu); [g_par_have addObject:key]; pthread_mutex_unlock(&g_par_mu);
    uint64_t n = atomic_fetch_add(&g_par_written, 1) + 1;
    if (n % 500 == 0) MLOG("管线存档：这次已写 %llu 条（删掉 Metal 留下的工作目录 %llu 个）", (unsigned long long)n, (unsigned long long)atomic_load(&g_par_ga_removed));
}
// Called after a pipeline the archive did not have was compiled. The warm-up writes it at once; one compiled in play is in
// pso_user.tsv, so the next start's warm-up builds it and writes it then.
static void par_add(id<MTLDevice> dev, NSString *key, id desc) {
    if (g_par_on && key && par_write_in_place) par_write(dev, key, desc);
}
#elif defined(GAME_WONDER)
/* The thread's batch: an archive being filled and its keys (par_write), written as one file by par_flush_thread. Kept in
   the thread's dictionary; every thread that writes (par_write_in_place) flushes before it does other work. Adding compiles
   the pipeline once more, through the compiler service the game uses too: 0.19 ms after the pipeline itself (12.6 ms
   cold, 2026-10-26), so only the fill and the start-up warm-up do it (par_add). */
@interface ParBatch : NSObject { @public id<MTLBinaryArchive> archive; NSMutableArray<NSString *> *keys; }
@end
@implementation ParBatch
@end
static int g_par_batches;                  // batches open (g_par_wmu)
static NSSet<NSString *> *g_par_ga_base;   // the build folders there when the first of them began
static void par_batch_begin(void) {
    pthread_mutex_lock(&g_par_wmu);
    if (g_par_batches++ == 0) g_par_ga_base = par_ga_list(0);
    pthread_mutex_unlock(&g_par_wmu);
}
static void par_batch_end(void) {   // the batch's archive is released: its build folder goes once no batch is open
    pthread_mutex_lock(&g_par_wmu);
    if (--g_par_batches == 0) { par_ga_remove_new(g_par_ga_base); g_par_ga_base = nil; }
    pthread_mutex_unlock(&g_par_wmu);
}
static NSString *const k_par_batch = @"totk.pipeline-archive.batch";
static void par_flush_thread(void) {
    NSMutableDictionary *td = NSThread.currentThread.threadDictionary;
    if (!td[k_par_batch]) return;
    NSArray<NSString *> *keys = nil; NSString *name = nil; NSError *e = nil; BOOL ok = YES; uint64_t t0 = bp_now();
    @autoreleasepool {
        ParBatch *b = td[k_par_batch]; [td removeObjectForKey:k_par_batch];
        keys = b->keys;
        if (keys.count) {
            name = [keys.firstObject stringByAppendingFormat:@"-%lu", (unsigned long)keys.count];
            NSString *path = par_file(name), *temp = [path stringByAppendingString:@".tmp"], *list = par_keys_file(name), *ltemp = [list stringByAppendingString:@".tmp"];
            ok = [b->archive serializeToURL:[NSURL fileURLWithPath:temp] error:&e] && rename(temp.fileSystemRepresentation, path.fileSystemRepresentation) == 0
              && [[keys componentsJoinedByString:@"\n"] writeToFile:ltemp atomically:NO encoding:NSUTF8StringEncoding error:&e]
              && rename(ltemp.fileSystemRepresentation, list.fileSystemRepresentation) == 0;
            if (!ok) { unlink(temp.fileSystemRepresentation); unlink(ltemp.fileSystemRepresentation); unlink(path.fileSystemRepresentation); }
        }
        b->archive = nil;
    }
    par_batch_end();
    pthread_mutex_lock(&g_par_mu);
    for (NSString *key in keys) { [g_par_pending removeObject:key]; if (ok) { [g_par_have addObject:key]; g_par_where[key] = name; } }
    pthread_mutex_unlock(&g_par_mu);
    atomic_fetch_add(&g_par_flush_ns, bp_now() - t0);
    if (!ok) { if (atomic_fetch_add(&g_par_write_failed, 1) < 4) MLOG("【红】管线存档：写不了（%s）", e ? e.localizedDescription.UTF8String : "改名失败"); return; }
    if (!keys.count) return;
    atomic_fetch_add(&g_par_files, 1);
    uint64_t n = atomic_fetch_add(&g_par_written, keys.count) + keys.count;
    if (n / 2000 != (n - keys.count) / 2000)
        MLOG("管线存档：这次已写 %llu 条、%llu 个文件（删掉 Metal 留下的工作目录 %llu 个）", (unsigned long long)n,
             (unsigned long long)atomic_load(&g_par_files), (unsigned long long)atomic_load(&g_par_ga_removed));
}
static void par_write(id<MTLDevice> dev, NSString *key, id desc) {
    pthread_mutex_lock(&g_par_mu);
    BOOL skip = [g_par_have containsObject:key] || [g_par_pending containsObject:key];
    if (!skip) [g_par_pending addObject:key];
    pthread_mutex_unlock(&g_par_mu);
    if (skip) return;   // another variant under the same key, or in another thread's batch: keep the first
    NSMutableDictionary *td = NSThread.currentThread.threadDictionary;
    ParBatch *b = td[k_par_batch];
    NSError *e = nil; uint64_t t0 = bp_now();
    if (!b) {
        par_batch_begin();
        b = [ParBatch new]; b->keys = [NSMutableArray array];
        b->archive = [dev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&e];
        td[k_par_batch] = b;   // also without an archive: par_flush_thread ends the batch
    }
    BOOL ok = b->archive && ([desc isKindOfClass:MTLRenderPipelineDescriptor.class] ? [b->archive addRenderPipelineFunctionsWithDescriptor:desc error:&e]
                                                                                  : [b->archive addComputePipelineFunctionsWithDescriptor:desc error:&e]);
    atomic_fetch_add(&g_par_add_ns, bp_now() - t0);
    if (ok) [b->keys addObject:key];
    else {
        pthread_mutex_lock(&g_par_mu); [g_par_pending removeObject:key]; pthread_mutex_unlock(&g_par_mu);
        if (atomic_fetch_add(&g_par_write_failed, 1) < 4) MLOG("【红】管线存档：加不进去（%s）", e ? e.localizedDescription.UTF8String : "建不了存档");
    }
    if (b->keys.count >= (NSUInteger)par_batch_size() || !b->archive) par_flush_thread();
}
// Called after a pipeline the archive did not have was compiled. The warm-up writes it at once; one compiled in play is in
// pso_user.tsv, so the next start's warm-up builds it and writes it then.
static void par_add(id<MTLDevice> dev, NSString *key, id desc) {
    if (g_par_on && key && par_write_in_place) par_write(dev, key, desc);
}
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
// One pipeline as its own file (a temporary name, then renamed). Adding compiles the pipeline once more, through the
// compiler service the game uses too, so outside the fill this runs only while the game is idle (par_drain).
static void par_write(id<MTLDevice> dev, NSString *key, id desc) {
    pthread_mutex_lock(&g_par_mu); BOOL have = [g_par_have containsObject:key]; pthread_mutex_unlock(&g_par_mu);
    if (have) return;   // another variant under the same key: keep the first
    NSError *e = nil; BOOL ok;
    NSString *path = par_file(key), *temp = [path stringByAppendingString:@".tmp"];
    pthread_mutex_lock(&g_par_wmu);
    NSSet<NSString *> *before = par_ga_list(0);
    @autoreleasepool {
        id<MTLBinaryArchive> a = [dev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&e];
        ok = a && ([desc isKindOfClass:MTLRenderPipelineDescriptor.class] ? [a addRenderPipelineFunctionsWithDescriptor:desc error:&e]
                                                                          : [a addComputePipelineFunctionsWithDescriptor:desc error:&e]);
        if (ok) ok = [a serializeToURL:[NSURL fileURLWithPath:temp] error:&e] && rename(temp.fileSystemRepresentation, path.fileSystemRepresentation) == 0;
    }
    par_ga_remove_new(before);
    pthread_mutex_unlock(&g_par_wmu);
    if (!ok) { unlink(temp.fileSystemRepresentation);
               if (atomic_fetch_add(&g_par_write_failed, 1) < 4) MLOG("【红】管线存档：写不了（%s）", e ? e.localizedDescription.UTF8String : "改名失败"); return; }
    pthread_mutex_lock(&g_par_mu); [g_par_have addObject:key]; pthread_mutex_unlock(&g_par_mu);
    uint64_t n = atomic_fetch_add(&g_par_written, 1) + 1;
    if (n % 500 == 0) MLOG("管线存档：这次已写 %llu 条（删掉 Metal 留下的工作目录 %llu 个）", (unsigned long long)n, (unsigned long long)atomic_load(&g_par_ga_removed));
#else
/* A pipeline from par_archive_for's file was found there (hit) or not: for the files the app brought (par_load_prebuilt). */
static void par_pre_note(int hit) {
    if (par_last_pre) atomic_fetch_add(hit ? &g_par_pre_hit : &g_par_pre_miss, 1);
#endif
}
#if defined(GAME_SSBU) || defined(GAME_TMNT)
enum { PAR_IDLE_NS = 3000000000u };
static _Atomic uint64_t g_par_last_compile_ns;   // set by pso_new / cs_new when they compiled
static int par_game_idle(void);                  // nvn_mtl.m: in the world, warm-up done, no compile for PAR_IDLE_NS
static NSMutableArray *g_par_pending;             // @[key, descriptor copy] waiting for an idle moment
static _Atomic int g_par_draining;
static dispatch_queue_t par_queue(void) {
    static dispatch_queue_t q; static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("dm.nvn.pipeline-archive", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_BACKGROUND, 0)); });
    return q;
}
// Every second while pipelines wait: when the game is idle, write one, then look again at once.
static void par_drain(id<MTLDevice> dev) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)NSEC_PER_SEC), par_queue(), ^{
        for (;;) {
            if (!par_game_idle()) { par_drain(dev); return; }
            NSArray *job = nil;
            pthread_mutex_lock(&g_par_mu);
            if (g_par_pending.count) { job = g_par_pending.firstObject; [g_par_pending removeObjectAtIndex:0]; }
            pthread_mutex_unlock(&g_par_mu);
            if (!job) { atomic_store(&g_par_draining, 0); return; }
            @autoreleasepool { par_write(dev, job[0], job[1]); }
        }
    });
}
// Called after a pipeline the archive did not have was compiled.
static void par_add(id<MTLDevice> dev, NSString *key, id desc) {
    if (!g_par_on || !key) return;
    if (par_on_fill_thread) { par_write(dev, key, desc); return; }
#else
/* Before a fill: if this system's Metal took less than half of what it looked up in the app's files (an iOS update whose
   compiler no longer takes their code; a wrong architecture is never loaded), they are dropped, so the fill builds those
   pipelines on the device and writes them into its own files, as without them. */
static void par_app_drops_flush(const char *when);
static void par_pre_check(void) {
    par_app_drops_flush(NULL);   // the ports call this when their warm-up has written its pipelines
    uint64_t hit = atomic_load(&g_par_pre_hit), miss = atomic_load(&g_par_pre_miss);
    if (miss < 16 || miss <= hit) return;
#endif
    pthread_mutex_lock(&g_par_mu);
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (!g_par_pending) g_par_pending = [NSMutableArray array];
    [g_par_pending addObject:@[key, [desc copy]]];
#else
    NSUInteger n = 0;
    for (NSString *k in g_par_where.allKeys) if ([g_par_pre containsObject:g_par_where[k]]) { [g_par_have removeObject:k]; [g_par_where removeObjectForKey:k]; n++; }
    for (NSString *name in g_par_pre) [g_par_open removeObjectForKey:name];
    [g_par_pre removeAllObjects]; [g_par_shadow removeAllObjects];   // no retry in them either (par_app_retry)
#endif
    pthread_mutex_unlock(&g_par_mu);
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (!atomic_exchange(&g_par_draining, 1)) par_drain(dev);
#else
    MLOG("【红】管线存档：App 带的 Mac 编好的管线这台设备的 Metal 不认（找到 %llu 条、没找到 %llu 条），丢掉这 %lu 条，改为在本机填充",
         (unsigned long long)hit, (unsigned long long)miss, (unsigned long)n);
#endif
}
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#else
/* The thread's batch: an archive being filled and its keys (par_write), written as one file by par_flush_thread. Kept in
   the thread's dictionary; every thread that writes (par_write_in_place) flushes before it does other work. Adding compiles
   the pipeline once more, through the compiler service the game uses too: 0.19 ms after the pipeline itself (12.6 ms
   cold, 2026-10-26), so only the fill and the start-up warm-up do it (par_add). */
@interface ParBatch : NSObject { @public id<MTLBinaryArchive> archive; NSMutableArray<NSString *> *keys; }
@end
@implementation ParBatch
@end
static NSString *const k_par_batch = @"totk.pipeline-archive.batch";
static void par_flush_thread(void) {
    NSMutableDictionary *td = NSThread.currentThread.threadDictionary;
    if (!td[k_par_batch]) return;
    NSArray<NSString *> *keys = nil; NSString *name = nil; __block NSError *e = nil; BOOL ok = YES; uint64_t t0 = bp_now();
    @autoreleasepool {
        ParBatch *b = td[k_par_batch]; [td removeObjectForKey:k_par_batch];
        keys = b->keys;
        if (keys.count) {
            /* Named after its first key; a name taken (another writer) goes to -2, -3, ...
               (totk_pipeline_archive_publish.h: reserved temp files, no file replaced, only its own files removed). */
            id<MTLBinaryArchive> archive = b->archive;
            name = par_pub_batch(par_dir(), par_lock_file(), [keys.firstObject stringByAppendingFormat:@"-%lu", (unsigned long)keys.count],
                ^BOOL(NSString *temp) { NSError *we = nil; BOOL r = [archive serializeToURL:[NSURL fileURLWithPath:temp] error:&we]; if (!r) e = we; return r; },
                [keys componentsJoinedByString:@"\n"], NULL);
            ok = name != nil;
        }
        b->archive = nil;
    }
    par_batch_end();
    pthread_mutex_lock(&g_par_mu);
    for (NSString *key in keys) { [g_par_pending removeObject:key]; if (ok) { [g_par_have addObject:key]; g_par_where[key] = name; } }
    pthread_mutex_unlock(&g_par_mu);
    atomic_fetch_add(&g_par_flush_ns, bp_now() - t0);
    if (!ok) { if (atomic_fetch_add(&g_par_write_failed, 1) < 4) MLOG("【红】管线存档：写不了（%s）", e ? e.localizedDescription.UTF8String : "no shared lock, or publishing failed"); return; }
    if (!keys.count) return;
    atomic_fetch_add(&g_par_files, 1);
    uint64_t n = atomic_fetch_add(&g_par_written, keys.count) + keys.count;
    if (n / 2000 != (n - keys.count) / 2000)
        MLOG("管线存档：这次已写 %llu 条、%llu 个文件（删掉 Metal 留下的工作目录 %llu 个）", (unsigned long long)n,
             (unsigned long long)atomic_load(&g_par_files), (unsigned long long)atomic_load(&g_par_ga_removed));
}
static void par_write(id<MTLDevice> dev, NSString *key, id desc) {
    pthread_mutex_lock(&g_par_mu);
    if (g_par_recheck) { if (!g_par_used) g_par_used = [NSMutableSet set]; [g_par_used addObject:key]; }
    BOOL skip = [g_par_have containsObject:key] || [g_par_pending containsObject:key];
    if (!skip) [g_par_pending addObject:key];
    pthread_mutex_unlock(&g_par_mu);
    if (skip) return;   // another variant under the same key, or in another thread's batch: keep the first
    NSMutableDictionary *td = NSThread.currentThread.threadDictionary;
    ParBatch *b = td[k_par_batch];
    NSError *e = nil; uint64_t t0 = bp_now();
    if (!b) {
        if (!par_batch_begin()) {   // no shared lock: Metal's build folder would be unguarded (totk_pipeline_archive_folders.h)
            pthread_mutex_lock(&g_par_mu); [g_par_pending removeObject:key]; pthread_mutex_unlock(&g_par_mu);
            return;
        }
        b = [ParBatch new]; b->keys = [NSMutableArray array];
        b->archive = [dev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&e];
        td[k_par_batch] = b;   // also without an archive: par_flush_thread ends the batch
    }
    // a mesh pipeline too (OOT 2026-11-11: its 124 listed mesh pipelines were compiled at every start, none archived)
    /* Adding compiles through the compiler service: when it went away (another thread's shader crashed it, #2070), the
       add is tried again once it is back, instead of losing the batch (nvn_compiler_retry.h). */
    id<MTLBinaryArchive> archive = b->archive;
    BOOL ok = archive && compiler_retry(&e, 100, ^BOOL(NSError **err) {
        return [desc isKindOfClass:MTLRenderPipelineDescriptor.class] ? [archive addRenderPipelineFunctionsWithDescriptor:desc error:err]
             : [desc isKindOfClass:MTLMeshRenderPipelineDescriptor.class] ? [archive addMeshRenderPipelineFunctionsWithDescriptor:desc error:err]
                                                                        : [archive addComputePipelineFunctionsWithDescriptor:desc error:err];
    });
    atomic_fetch_add(&g_par_add_ns, bp_now() - t0);
    if (ok) [b->keys addObject:key];
    else {
        pthread_mutex_lock(&g_par_mu); [g_par_pending removeObject:key]; pthread_mutex_unlock(&g_par_mu);
        if (atomic_fetch_add(&g_par_write_failed, 1) < 4) MLOG("【红】管线存档：加不进去（%s）", e ? e.localizedDescription.UTF8String : "建不了存档");
    }
    if (b->keys.count >= (NSUInteger)par_batch_size() || !b->archive) par_flush_thread();
}
/* A key whose file does not hold its pipeline (Metal checks the functions and state: the runtime that wrote the file
   described the pipeline otherwise): forgotten, so the pipeline compiled now is written into a new file, which then holds
   the key (par_load_dir takes a key's newest file). Before 2026-11-11 par_write kept the first, so such a pipeline was
   compiled at every start, and packaging threw the whole archive away whenever the runtime changed. */
static void par_stale(NSString *key) {
    if (!key) return;
    pthread_mutex_lock(&g_par_mu);
    if ([g_par_have containsObject:key] && ![g_par_pending containsObject:key]) {
        [g_par_have removeObject:key]; [g_par_where removeObjectForKey:key]; atomic_fetch_add(&g_par_stale, 1);
    }
    pthread_mutex_unlock(&g_par_mu);
}
static NSMutableDictionary<NSString *, NSMutableSet<NSString *> *> *g_par_drops;   // device file -> keys to take out (g_par_mu)
static _Atomic uint64_t g_par_app_took, g_par_app_dropped;
/* Takes the keys par_app_retry found in the app's files out of the key lists of the device's own files that missed them
   (par_pub_drop), when no process publishes. The start-up warm-up publishes nearly all the time, so this is called once
   it is done (nvn_mtl.m; the ports' par_pre_check); keys still waiting when the game ends are found again at the next
   start. when: log the counts. */
static void par_app_drops_flush(const char *when) {
    pthread_mutex_lock(&g_par_mu);
    NSDictionary<NSString *, NSMutableSet<NSString *> *> *todo = g_par_drops; g_par_drops = nil;
    pthread_mutex_unlock(&g_par_mu);
    NSMutableDictionary<NSString *, NSMutableSet<NSString *> *> *left = [NSMutableDictionary dictionary];
    for (NSString *base in todo) {
        if (par_pub_drop(par_dir(), par_lock_file(), base, todo[base], @"metalarchive")) atomic_fetch_add(&g_par_app_dropped, todo[base].count);
        else left[base] = todo[base];
    }
    NSUInteger waiting = 0;
    pthread_mutex_lock(&g_par_mu);
    if (left.count && !g_par_drops) g_par_drops = [NSMutableDictionary dictionary];
    for (NSString *base in left) { NSMutableSet<NSString *> *keys = g_par_drops[base]; if (keys) [keys unionSet:left[base]]; else g_par_drops[base] = left[base]; }
    for (NSString *base in g_par_drops) waiting += g_par_drops[base].count;
    pthread_mutex_unlock(&g_par_mu);
    if (when && atomic_load(&g_par_app_took))
        MLOG("管线存档（%s）：本机文件不认、改用 App 带的 %llu 条（不用现编），已从本机的键表去掉 %llu 条%s", when,
             (unsigned long long)atomic_load(&g_par_app_took), (unsigned long long)atomic_load(&g_par_app_dropped),
             waiting ? [NSString stringWithFormat:@"，还有 %lu 条等别的进程写完再去掉", (unsigned long)waiting].UTF8String : "");
}
/* The device's own file for key missed its pipeline (Metal took it from none of the file's entries): the app's file for
   the key, when the app has one (2026-12-13). The app's files were made and checked at packaging with the app's own shader
   libraries; a device file that misses was written with others, by another app of the game or before the app's libraries
   were compiled again: that day a second Tears of the Kingdom, its libraries compiled by an older Metal compiler, had
   written the files of 7,430 pipelines Metal then refused to the app on this drive, 7,146 of them in the app's files.
   Until then such a pipeline was compiled again and written into one more device file, and the app's file was never
   asked: the two apps took turns, each compiling what the other had written. Call it right after the miss (par_last_pre
   still says which file missed): make tries the pipeline with the archive (MTLPipelineOptionFailOnBinaryArchiveMiss) and
   returns it, or nil. When the app's file holds it, the key's file is the app's from then on (g_par_where) and the key
   goes from the device file's key list (par_app_drops_flush), so the next start takes it from the app's file at once.
   Returns the pipeline, or nil: the caller forgets the key (par_stale) and compiles it, as before. */
__attribute__((unused)) static id par_app_retry(id<MTLDevice> dev, NSString *key, id (^make)(id<MTLBinaryArchive> archive)) {
    if (!key || !g_par_on || par_last_pre) return nil;   // the file that missed was one of the app's
    pthread_mutex_lock(&g_par_mu);
    NSString *app = g_par_shadow[key], *own = g_par_where[key];
    if (app && own && ![g_par_pre containsObject:own]) { [g_par_shadow removeObjectForKey:key]; g_par_where[key] = app; [g_par_pre addObject:app]; }
    else own = nil;   // no app file for it, or another thread has pointed the key at it already
    pthread_mutex_unlock(&g_par_mu);
    id<MTLBinaryArchive> a = par_archive_for(dev, key);
    if (!a || !par_last_pre) return nil;
    id ps = make(a);
    par_pre_note(ps != nil);
    if (!ps) return nil;
    atomic_fetch_add(&g_par_app_took, 1);
    if (own) {
        pthread_mutex_lock(&g_par_mu);
        if (!g_par_drops) g_par_drops = [NSMutableDictionary dictionary];
        NSMutableSet<NSString *> *keys = g_par_drops[own];
        if (keys) [keys addObject:key]; else g_par_drops[own] = [NSMutableSet setWithObject:key];
        pthread_mutex_unlock(&g_par_mu);
    }
    return ps;
}
// Called after a pipeline the archive did not have was compiled. The warm-up writes it at once; one compiled in play is in
// the device's list (pso_collected.tsv), so the next start's warm-up builds it and writes it then.
static void par_add(id<MTLDevice> dev, NSString *key, id desc) {
    if (g_par_on && key && par_write_in_place) par_write(dev, key, desc);
}
#endif
#endif
