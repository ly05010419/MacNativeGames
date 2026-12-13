// tests/test_archive_prune.py: par_load_dir and par_prune_superseded (totk_pipeline_archive_files.h) on a folder of key
// lists, with the archive's globals and file names as totk_pipeline_archive.h has them and its publishing
// (totk_pipeline_archive_publish.h). Prints "FAIL ..." lines and "done <failures>".
#import <Foundation/Foundation.h>
#include <pthread.h>
#include <stdint.h>
#include "totk_pipeline_archive_publish.h"

#define MLOG(...) ((void)0)
static pthread_mutex_t g_par_mu = PTHREAD_MUTEX_INITIALIZER;
static NSMutableSet<NSString *> *g_par_have, *g_par_pending, *g_par_used;
static NSMutableDictionary<NSString *, NSString *> *g_par_where;
static NSMutableDictionary *g_par_open;
static NSString *g_dir;
static NSString *par_dir(void) { return g_dir; }
static NSString *par_file(NSString *name) { return [par_dir() stringByAppendingFormat:@"/%@.metalarchive", name]; }
static NSString *par_keys_file(NSString *name) { return [par_dir() stringByAppendingFormat:@"/%@.keys", name]; }
static NSString *par_lock_file(void) { return [g_dir stringByAppendingPathComponent:@"pipelines.lock"]; }
#include "totk_pipeline_archive_files.h"

static int failures;
static void file(NSString *name, NSArray<NSString *> *keys) {   // written one after another: the later one is newer
    [@"x" writeToFile:par_file(name) atomically:NO encoding:NSUTF8StringEncoding error:nil];
    [[keys componentsJoinedByString:@"\n"] writeToFile:par_keys_file(name) atomically:NO encoding:NSUTF8StringEncoding error:nil];
    usleep(20000);
}
static void expect(NSString *name, BOOL present, const char *why) {
    BOOL there = [NSFileManager.defaultManager fileExistsAtPath:par_file(name)] && [NSFileManager.defaultManager fileExistsAtPath:par_keys_file(name)];
    if (there != present) { failures++; printf("FAIL %s: %s %s\n", why, name.UTF8String, there ? "kept" : "removed"); }
}
static void fresh(NSString *root, NSString *sub) {
    g_dir = [root stringByAppendingPathComponent:sub];
    [NSFileManager.defaultManager createDirectoryAtPath:g_dir withIntermediateDirectories:YES attributes:nil error:nil];
}

int main(void) {
    @autoreleasepool {
        // TMPDIR first: NSTemporaryDirectory() is the system disk's per-user folder, which this machine's storage guard
        // does not let tests write (archive_map_probe.m does the same)
        const char *tmp = getenv("TMPDIR");
        NSString *base = tmp && *tmp ? @(tmp) : NSTemporaryDirectory();
        NSString *root = [base stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        // A start (2026-12-13): the files whose keys all moved to newer files go at once, the others stay and give their keys,
        // and lose from their lists the keys a newer file lists.
        fresh(root, @"start");
        file(@"a", @[@"k1", @"k2"]); file(@"b", @[@"k3"]); file(@"a-old", @[@"k4"]); file(@"z-new", @[@"k4"]); file(@"mixed", @[@"k5", @"k1"]);
        NSUInteger n = 0; uint64_t bytes = par_load_dir(&n); g_par_used = nil;
        expect(@"a", YES, "start: k2 is its own"); expect(@"b", YES, "start"); expect(@"z-new", YES, "start"); expect(@"mixed", YES, "start");
        expect(@"a-old", NO, "start: k4 is the newer file's");
        if (n != 4 || bytes != 4) { failures++; printf("FAIL start: %lu files, %llu bytes counted (want 4, 4)\n", (unsigned long)n, (unsigned long long)bytes); }
        if (![g_par_where[@"k1"] isEqualToString:@"mixed"] || ![g_par_where[@"k2"] isEqualToString:@"a"] || ![g_par_where[@"k4"] isEqualToString:@"z-new"] || g_par_have.count != 5)
            { failures++; printf("FAIL start: the keys' files\n"); }
        if (par_prune_superseded() != 0) { failures++; printf("FAIL start: packaging's prune found more\n"); }
        // k1 is mixed's: a's list keeps only k2, so no later start finds k1 in a (one key, one file of the device's own)
        NSString *a_list = [NSString stringWithContentsOfFile:par_keys_file(@"a") encoding:NSUTF8StringEncoding error:nil];
        if (![a_list isEqualToString:@"k2"]) { failures++; printf("FAIL start: a lists %s (want k2)\n", a_list.UTF8String ?: "nothing"); }
        // While another process publishes (the shared lock), a start removes nothing.
        fresh(root, @"busy");
        file(@"a-old", @[@"k4"]); file(@"z-new", @[@"k4"]);
        int busy = par_pub_lock(par_lock_file(), LOCK_SH);
        par_load_dir(&n);
        expect(@"a-old", YES, "busy: someone publishes");
        if (![g_par_where[@"k4"] isEqualToString:@"z-new"]) { failures++; printf("FAIL busy: k4 is not the newer file's\n"); }
        par_pub_unlock(busy);
        par_load_dir(&n);
        expect(@"a-old", NO, "busy: removed at the next start"); expect(@"z-new", YES, "busy");
        // Packaging (a recheck): a file holding none of the keys the run used holds pipelines the lists no longer have.
        fresh(root, @"recheck");
        file(@"a", @[@"k1", @"k2"]); file(@"b", @[@"k3"]); file(@"c", @[@"k5", @"k6"]); file(@"a-old", @[@"k4"]); file(@"z-new", @[@"k4"]);
        par_load_dir(&n); g_par_used = [NSMutableSet setWithArray:@[@"k1", @"k4", @"k6"]];
        expect(@"a-old", NO, "recheck: k4 is the newer file's, removed by the start");
        if (par_prune_superseded() != 1) { failures++; printf("FAIL recheck: removed count\n"); }
        expect(@"a", YES, "recheck: k1 used"); expect(@"c", YES, "recheck: k6 used"); expect(@"z-new", YES, "recheck: k4 used");
        expect(@"b", NO, "recheck: k3 no longer listed");
        [NSFileManager.defaultManager removeItemAtPath:root error:nil];
        printf("done %d\n", failures);
    }
    return failures ? 1 : 0;
}
