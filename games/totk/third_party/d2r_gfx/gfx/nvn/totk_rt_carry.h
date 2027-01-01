// What a new device cache folder takes over from the last one (2026-11-16, user: "12 做").
// Pure filesystem (Foundation only), compiled straight out of this file by tests/test_rt_cache_carry.py.
//
// The device's cache folder is named after the translation chain and context (rt-<chain>[-<context>], the launchers and
// totk_rt_dir), so every new chain or context began with an empty one: this device's pipeline archive and its collected
// list were left behind, and its first start compiled again every pipeline it had met in play. The translations stay per
// folder (another translator may translate otherwise), but the pipeline archive is good across chains, as the archive's
// identity is (totk_pipeline_archive.h par_same_identity, 8c09c8e3): Metal takes a pipeline from a file only with the very
// functions it was made from, and par_stale compiles a changed one again. The collected list's rows are warmed only when
// their variants exist, and a superseded variant is put on the seed's (totk_variant_rows.h).
#pragma once
#import <Foundation/Foundation.h>
#include <stdio.h>

/* The other rt-* folders beside `dir` (earlier chains and contexts, and folders another translator wrote, set aside as
   <dir>-retired-...), the most recently changed first: where the variants a carried collected list names still have their
   indexes (.variants, with the deps a row is put on the app's variants by; totk_shader_rt.m totk_rt_row_prefer_seed).
   2026-11-16: the folder of 09:32 was set aside for another translator, the list came along and its 100 mesh rows named the
   task variant …-04ec2b7c22af, whose deps (the same as the seed's …-b7530f698e76) were only in the set-aside folder: the
   rows stayed as they were, built nothing a draw takes, and those pipelines were compiled at the draw (226 ms, 855 ms). */
__attribute__((unused)) static NSArray<NSString *> *totk_rt_siblings(NSString *dir) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *own = dir.lastPathComponent, *parent = dir.stringByDeletingLastPathComponent;
    NSMutableArray<NSArray *> *found = [NSMutableArray array];
    if (![own hasPrefix:@"rt-"]) return @[];
    for (NSString *name in [fm contentsOfDirectoryAtPath:parent.length ? parent : @"." error:nil] ?: @[]) {
        if (![name hasPrefix:@"rt-"] || [name isEqualToString:own]) continue;
        NSString *path = [parent stringByAppendingPathComponent:name];
        BOOL isDir = NO; if (![fm fileExistsAtPath:path isDirectory:&isDir] || !isDir) continue;
        NSDate *when = [fm attributesOfItemAtPath:path error:nil].fileModificationDate ?: NSDate.distantPast;
        [found addObject:@[when, path]];
    }
    [found sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) { return [b[0] compare:a[0]]; }];
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (NSArray *f in found) [out addObject:f[1]];
    return out;
}

/* The archive folders a cache folder holds: the pipeline archive, and Ocarina of Time's Metal 4 one (nvn_pso4.h). Each is
   good across chains: its identity is the OS, the GPU and the key format (par_same_identity, par4_open_identity), and
   Metal takes a pipeline from it only with the very functions it was made from. */
static NSArray<NSString *> *totk_rt_archive_folders(void) { return @[@"pipelines", @"pipelines-mtl4"]; }

/* For `dir` (a folder named rt-...): each archive folder (totk_rt_archive_folders), pso_collected.tsv and pso_played.tsv
   (the memory saver's played list: Ocarina of Time) it lacks is moved (renamed, the same volume) from the sibling rt-*
   folder whose copy changed last. Returns the paths moved from; nothing
   for another folder name. Until 2026-12-13 pipelines-mtl4 stayed behind: Ocarina of Time's folder of 11-25 began an
   empty one beside the old folders' 3.4 GB and 3.7 GB. Until 2027-01-01 the played list did: after the chain went v28
   -> v30 the first start made 357 pipelines in play (10 frames over 50 ms), every one of them in the old folder's list. */
static NSArray<NSString *> *totk_rt_carry_over(NSString *dir) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *moved = [NSMutableArray array];
    NSString *own = dir.lastPathComponent, *parent = dir.stringByDeletingLastPathComponent;
    if (![own hasPrefix:@"rt-"]) return moved;
    for (NSString *item in [totk_rt_archive_folders() arrayByAddingObjectsFromArray:@[@"pso_collected.tsv", @"pso_played.tsv"]]) {
        NSString *target = [dir stringByAppendingPathComponent:item];
        if ([fm fileExistsAtPath:target]) continue;
        NSString *best = nil; NSDate *latest = nil;
        for (NSString *name in [fm contentsOfDirectoryAtPath:parent.length ? parent : @"." error:nil] ?: @[]) {
            if (![name hasPrefix:@"rt-"] || [name isEqualToString:own]) continue;
            NSString *from = [[parent stringByAppendingPathComponent:name] stringByAppendingPathComponent:item];
            NSDate *when = [fm attributesOfItemAtPath:from error:nil].fileModificationDate;
            if (when && (!latest || [when compare:latest] == NSOrderedDescending)) { best = from; latest = when; }
        }
        if (best && rename(best.fileSystemRepresentation, target.fileSystemRepresentation) == 0) [moved addObject:best];
    }
    return moved;
}

/* For `dir` (a folder named rt-...), after totk_rt_carry_over: the archive folders of the sibling rt-* folders older than
   dir's own are removed. Nothing reads another folder's archive (totk_rt_siblings is for variant indexes) and none is
   carried while dir has its own, so they only grew: on 2026-12-13 two old Ocarina of Time folders kept 7.1 GB of Metal 4
   archives (25,114 and 25,110 keys) beside a current one of 8 MB. One changed after dir's own stays: another copy of the
   game wrote it last and reads it at its next start. Returns the folders removed; adds their files' bytes to *bytes. */
__attribute__((unused)) static NSArray<NSString *> *totk_rt_drop_stale_archives(NSString *dir, uint64_t *bytes) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *dropped = [NSMutableArray array];
    NSString *own = dir.lastPathComponent, *parent = dir.stringByDeletingLastPathComponent;
    if (![own hasPrefix:@"rt-"]) return dropped;
    NSArray<NSString *> *names = [fm contentsOfDirectoryAtPath:parent.length ? parent : @"." error:nil] ?: @[];
    for (NSString *item in totk_rt_archive_folders()) {
        NSDate *ours = [fm attributesOfItemAtPath:[dir stringByAppendingPathComponent:item] error:nil].fileModificationDate;
        if (!ours) continue;
        for (NSString *name in names) {
            if (![name hasPrefix:@"rt-"] || [name isEqualToString:own]) continue;
            NSString *theirs = [[parent stringByAppendingPathComponent:name] stringByAppendingPathComponent:item];
            NSDate *when = [fm attributesOfItemAtPath:theirs error:nil].fileModificationDate;
            if (!when || [when compare:ours] != NSOrderedAscending) continue;
            uint64_t size = 0;
            for (NSString *f in [fm contentsOfDirectoryAtPath:theirs error:nil] ?: @[])
                size += [[fm attributesOfItemAtPath:[theirs stringByAppendingPathComponent:f] error:nil] fileSize];
            if (![fm removeItemAtPath:theirs error:nil]) continue;
            [dropped addObject:theirs];
            if (bytes) *bytes += size;
        }
    }
    return dropped;
}
