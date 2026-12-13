// TOTK: publishing pipeline archive files when several processes share one pipelines/ folder (the game, the build's
// pipeline-archive mode, a second copy), and reading it back. No Metal: the folder and the lock file are arguments, so
// tests/test_pipeline_archive_publish.py checks it with real processes. Used by totk_pipeline_archive.h.
/* A batch is two files: <name>.metalarchive and its key list <name>.keys, written after it; a file without its pair is a
   write cut short. Until 2026-11-04 a writer named its batch from its first key, wrote <name>.metalarchive.tmp and renamed
   it over <name>: two writers with one name shared the temp file and replaced each other's files, a failed write removed
   the name another writer had published, and a start that read the folder while a writer was between its two files
   removed the half as a write cut short.
   Now:
   - temp files are reserved (mkstemps), so no writer, and no remnant of an earlier run, shares one;
   - a file is published with renamex_np(RENAME_EXCL), which never replaces a file: a name taken goes to <name>-2, -3, ...;
   - a writer removes only its own temp files and what it published itself;
   - the lock file <cache>/pipelines.lock (beside pipelines/, so wiping the folder never replaces it) is held shared by
     each publication on its own open file description (flock locks per description: a thread that finishes cannot
     release another's), from its temp files until both files are published;
   - removing what writes cut short, and wiping the folder for another identity, take the lock exclusively without
     waiting: while anyone publishes, nothing is removed (the half-published batch is complete by the next start).
   Without the lock nothing is published (no unguarded files) and nothing is removed. The lock file is never removed. */
#pragma once
#import <Foundation/Foundation.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static int par_pub_lock(NSString *lock, int op) {   // a new open of the lock file holding op (LOCK_SH, LOCK_EX | LOCK_NB), or -1
    if (!lock) return -1;
    int fd = open(lock.fileSystemRepresentation, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int r; while ((r = flock(fd, op)) < 0 && errno == EINTR) {}
    if (r) { close(fd); return -1; }
    return fd;
}
static void par_pub_unlock(int fd) { if (fd >= 0) close(fd); }   // closing this description releases its lock only

static NSString *par_pub_temp(NSString *dir) {   // a reserved, empty temp file in dir, or nil
    char path[PATH_MAX];
    if (snprintf(path, sizeof path, "%s/tmp-XXXXXXXX.tmp", dir.fileSystemRepresentation) >= (int)sizeof path) return nil;
    int fd = mkstemps(path, 4);
    if (fd < 0) return nil;
    close(fd);
    return @(path);
}

/* Publishes one batch under base (or base-2, -3, ... when taken): write(temp) fills the archive file, keys its key list.
   Returns the name published, or nil with nothing of this writer left in dir. between (tests only, else NULL) runs after
   the archive file is published and before its key list; NO from it abandons the batch. */
static NSString *par_pub_batch_ext(NSString *dir, NSString *lock, NSString *base, NSString *ext, BOOL (^write)(NSString *temp),
                                   NSString *keys, BOOL (^between)(NSString *name)) {
    int fd = par_pub_lock(lock, LOCK_SH);
    if (fd < 0) return nil;
    NSString *ta = par_pub_temp(dir), *tl = par_pub_temp(dir), *name = nil, *archive = nil;
    BOOL ok = ta && tl && write(ta) && [keys writeToFile:tl atomically:NO encoding:NSUTF8StringEncoding error:nil];
    for (int i = 1; ok && !name && i < 1000; i++) {
        NSString *n = i == 1 ? base : [base stringByAppendingFormat:@"-%d", i];
        NSString *a = [dir stringByAppendingPathComponent:[n stringByAppendingPathExtension:ext]];
        NSString *l = [dir stringByAppendingPathComponent:[n stringByAppendingPathExtension:@"keys"]];
        if (renamex_np(ta.fileSystemRepresentation, a.fileSystemRepresentation, RENAME_EXCL)) { ok = errno == EEXIST; continue; }
        archive = a;
        if (between && !between(n)) { ok = NO; break; }
        if (renamex_np(tl.fileSystemRepresentation, l.fileSystemRepresentation, RENAME_EXCL) == 0) { name = n; break; }
        ok = errno == EEXIST;   // a key list left without its file: put the archive back and try the next name
        if (ok && renamex_np(a.fileSystemRepresentation, ta.fileSystemRepresentation, RENAME_EXCL)) ok = NO;
        if (ok) archive = nil;
    }
    if (!name) {   // only this writer's files
        if (archive) unlink(archive.fileSystemRepresentation);
        if (ta) unlink(ta.fileSystemRepresentation);
        if (tl) unlink(tl.fileSystemRepresentation);
    }
    par_pub_unlock(fd);
    return name;
}
static NSString *par_pub_batch(NSString *dir, NSString *lock, NSString *base, BOOL (^write)(NSString *temp), NSString *keys,
                               BOOL (^between)(NSString *name)) {   // the old archive's files (<name>.metalarchive)
    return par_pub_batch_ext(dir, lock, base, @"metalarchive", write, keys, between);
}

/* The folder's complete batches, oldest first (the key list's modification time, then the name: a later batch wins a
   key both list). With clean, files that are no complete batch (writes cut short, temp files) are removed, but only
   when no one publishes (the exclusive lock, not waited for); keep: names never removed (identity.json). */
static NSArray<NSString *> *par_pub_scan_ext(NSString *dir, NSString *lock, BOOL clean, NSSet<NSString *> *keep, NSString *want) {
    NSFileManager *fm = NSFileManager.defaultManager;
    int fd = clean ? par_pub_lock(lock, LOCK_EX | LOCK_NB) : -1;   // before listing: a batch seen half-published while
    NSArray<NSString *> *names = [fm contentsOfDirectoryAtPath:dir error:nil] ?: @[];   // unlocked may be complete by now
    NSSet<NSString *> *present = [NSSet setWithArray:names];
    NSMutableArray<NSString *> *bases = [NSMutableArray array], *junk = [NSMutableArray array];
    NSMutableDictionary<NSString *, NSDate *> *when = [NSMutableDictionary dictionary];
    for (NSString *name in names) {
        NSString *base = name.stringByDeletingPathExtension, *ext = name.pathExtension;
        if ([ext isEqualToString:@"keys"] && [present containsObject:[base stringByAppendingPathExtension:want]]) {
            [bases addObject:base];
            when[base] = [[fm attributesOfItemAtPath:[dir stringByAppendingPathComponent:name] error:nil] fileModificationDate] ?: NSDate.distantPast;
        } else if (!([ext isEqualToString:want] && [present containsObject:[base stringByAppendingPathExtension:@"keys"]]) && ![keep containsObject:name])
            [junk addObject:name];
    }
    if (fd >= 0) for (NSString *name in junk) [fm removeItemAtPath:[dir stringByAppendingPathComponent:name] error:nil];
    par_pub_unlock(fd);
    [bases sortUsingComparator:^NSComparisonResult(NSString *x, NSString *y) {
        NSComparisonResult r = [when[x] compare:when[y]];
        return r != NSOrderedSame ? r : [x compare:y];
    }];
    return bases;
}
static NSArray<NSString *> *par_pub_scan(NSString *dir, NSString *lock, BOOL clean, NSSet<NSString *> *keep) {
    return par_pub_scan_ext(dir, lock, clean, keep, @"metalarchive");
}

/* The keys batch base lists, in order; nil when its key list cannot be read. */
static NSArray<NSString *> *par_pub_keys(NSString *dir, NSString *base) {
    NSString *list = [NSString stringWithContentsOfFile:[dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:@"keys"]]
                                               encoding:NSUTF8StringEncoding error:nil];
    if (!list) return nil;
    NSMutableArray<NSString *> *keys = [NSMutableArray array];
    for (NSString *k in [list componentsSeparatedByString:@"\n"]) if (k.length) [keys addObject:k];
    return keys;
}

/* With the exclusive lock held: batch base's key list becomes left, keeping the list's modification time (st: its stat),
   so par_pub_scan_ext orders the batch as before and every key it still lists belongs where it did; with left empty the
   batch goes, its list first (an archive left without it is a remnant the next scan removes). NO when the list could not
   be written or removed. */
static BOOL par_pub_relist(NSString *dir, NSString *base, const struct stat *st, NSArray<NSString *> *left, NSString *ext) {
    NSString *list = [dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:@"keys"]];
    if (!left.count) {
        if (unlink(list.fileSystemRepresentation)) return NO;
        unlink([dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:ext]].fileSystemRepresentation);
        return YES;
    }
    NSString *temp = par_pub_temp(dir);
    struct timespec times[2] = {st->st_atimespec, st->st_mtimespec};
    BOOL ok = temp && [[left componentsJoinedByString:@"\n"] writeToFile:temp atomically:NO encoding:NSUTF8StringEncoding error:nil] &&
              !utimensat(AT_FDCWD, temp.fileSystemRepresentation, times, 0) && !rename(temp.fileSystemRepresentation, list.fileSystemRepresentation);
    if (!ok && temp) unlink(temp.fileSystemRepresentation);
    return ok;
}

/* Each key only in the batch that holds it, the last of bases (oldest first, as par_pub_scan_ext gives them) to list it:
   the batches none of whose keys are theirs any more go, and the others' lists lose the keys a later batch lists. Until
   2026-12-13 only packaging removed whole batches (par_prune_superseded) and no list lost a key: a player's own folder
   kept every batch, and the Tears of the Kingdom folder had 6,376 of its 7,695 files (2.7 GB of 3.3 GB) with no key of
   their own, Breath of the Wild's 2,696 of 5,758; of the 1,319 TotK files left, 330 still listed 1,874 keys a later file
   held (up to 6 files a key). When the later file's pipeline was refused and the key taken out of its list
   (par_app_retry), the start after found the key in the next older file, refused again: one layer a start (988 keys on
   the second start that day). lists: each base's keys as the caller read them (par_load_dir), nil to read them here; a
   base without a list is kept. Under the lock a changed list is read again: lists only lose keys, so the keys read
   before still decide whose a key is, and a key another start took out is not written back. Only with the exclusive
   lock, not waited for: nothing changes while anyone publishes. Returns the bases removed; adds their archives' bytes to
   *bytes and the keys taken out of the lists that stay to *unlisted. */
__attribute__((unused)) static NSSet<NSString *> *par_pub_prune(NSString *dir, NSString *lock, NSArray<NSString *> *bases,
                                                                NSDictionary<NSString *, NSArray<NSString *> *> *lists, NSString *ext,
                                                                uint64_t *bytes, NSUInteger *unlisted) {
    NSMutableSet<NSString *> *removed = [NSMutableSet set];
    int fd = par_pub_lock(lock, LOCK_EX | LOCK_NB);
    if (fd < 0) return removed;
    NSDictionary<NSString *, NSArray<NSString *> *> *read = lists;
    if (!read) {
        NSMutableDictionary<NSString *, NSArray<NSString *> *> *got = [NSMutableDictionary dictionary];
        for (NSString *base in bases) { NSArray<NSString *> *keys = par_pub_keys(dir, base); if (keys) got[base] = keys; }
        read = got;
    }
    NSMutableDictionary<NSString *, NSString *> *owner = [NSMutableDictionary dictionary];
    for (NSString *base in bases) for (NSString *k in read[base]) owner[k] = base;
    for (NSString *base in bases) {
        NSArray<NSString *> *keys = read[base];
        if (!keys) continue;   // unreadable: kept
        NSUInteger own = 0;
        for (NSString *k in keys) if ([owner[k] isEqualToString:base]) own++;
        if (own == keys.count) continue;
        NSString *list = [dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:@"keys"]];
        struct stat st;
        if (stat(list.fileSystemRepresentation, &st)) continue;
        NSArray<NSString *> *now = par_pub_keys(dir, base);
        if (!now) continue;
        NSMutableArray<NSString *> *left = [NSMutableArray array];
        for (NSString *k in now) if ([owner[k] isEqualToString:base]) [left addObject:k];
        if (left.count == now.count) continue;
        struct stat ast;
        NSString *archive = [dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:ext]];
        uint64_t size = 0;
        if (!left.count && !stat(archive.fileSystemRepresentation, &ast)) size = (uint64_t)ast.st_size;
        if (!par_pub_relist(dir, base, &st, left, ext)) continue;
        if (left.count) { if (unlisted) *unlisted += now.count - left.count; continue; }
        [removed addObject:base];
        if (bytes) *bytes += size;
    }
    par_pub_unlock(fd);
    return removed;
}

/* Takes the keys drop out of batch base's key list (par_pub_relist: its place in the order kept; a batch left with no
   key goes). Only with the exclusive lock, not waited for: NO, and nothing changed, while anyone publishes or when the
   list cannot be read or written; YES also when the batch is gone already (removed by another start's par_pub_prune). */
__attribute__((unused)) static BOOL par_pub_drop(NSString *dir, NSString *lock, NSString *base, NSSet<NSString *> *drop, NSString *ext) {
    int fd = par_pub_lock(lock, LOCK_EX | LOCK_NB);
    if (fd < 0) return NO;
    NSString *list = [dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:@"keys"]];
    struct stat st;
    BOOL gone = stat(list.fileSystemRepresentation, &st) != 0 && errno == ENOENT;
    NSArray<NSString *> *keys = gone ? nil : par_pub_keys(dir, base);
    BOOL ok = gone || (keys && !stat(list.fileSystemRepresentation, &st));
    if (ok && !gone) {
        NSMutableArray<NSString *> *left = [NSMutableArray array];
        for (NSString *k in keys) if (![drop containsObject:k]) [left addObject:k];
        if (left.count != keys.count) ok = par_pub_relist(dir, base, &st, left, ext);
    }
    par_pub_unlock(fd);
    return ok;
}

/* Removes dir (its files are another identity's) unless someone publishes there now: YES when it is gone. */
static BOOL par_pub_wipe(NSString *dir, NSString *lock) {
    int fd = par_pub_lock(lock, LOCK_EX | LOCK_NB);
    if (fd < 0) return NO;
    [NSFileManager.defaultManager removeItemAtPath:dir error:nil];
    BOOL gone = ![NSFileManager.defaultManager fileExistsAtPath:dir];
    par_pub_unlock(fd);
    return gone;
}
