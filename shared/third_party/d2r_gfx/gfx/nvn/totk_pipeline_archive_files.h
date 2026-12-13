// TOTK: which pipeline archive file holds each key (par_load_dir). Included by totk_pipeline_archive.h after its globals and file names; MLOG comes from its includer.
#pragma once
/* The keys of the files in the folder (g_par_have, g_par_where); removes what a write cut short left, the files none of
   whose keys are theirs any more (every key is listed by a newer file), and the keys a newer file lists from the other
   files' lists (par_pub_prune, 2026-12-13; before, only packaging removed whole files, and a player's folder kept every
   one), unless another process is publishing (totk_pipeline_archive_publish.h).
   Returns the files' bytes. A key in two files is the newest file's: the later modification time of its key list, then the
   larger name, so it does not depend on the order the folder is listed in. */
static uint64_t par_load_dir(NSUInteger *files) {
    NSFileManager *fm = NSFileManager.defaultManager;
    g_par_have = [NSMutableSet set]; g_par_where = [NSMutableDictionary dictionary]; g_par_pending = [NSMutableSet set];
    g_par_open = [NSMutableDictionary dictionary]; uint64_t bytes = 0; *files = 0;
    NSArray<NSString *> *bases = par_pub_scan(par_dir(), par_lock_file(), YES, [NSSet setWithObjects:@"identity.json", @"float-rmw-lowered.txt", nil]);   // oldest first
    NSMutableDictionary<NSString *, NSArray<NSString *> *> *lists = [NSMutableDictionary dictionary];
    for (NSString *base in bases) {
        NSArray<NSString *> *keys = par_pub_keys(par_dir(), base);
        if (!keys) continue;   // unreadable: kept, and gives no key
        lists[base] = keys;
        for (NSString *key in keys) { [g_par_have addObject:key]; g_par_where[key] = base; }
    }
    uint64_t gone_bytes = 0; NSUInteger unlisted = 0;
    NSSet<NSString *> *gone = par_pub_prune(par_dir(), par_lock_file(), bases, lists, @"metalarchive", &gone_bytes, &unlisted);
    if (gone.count || unlisted)
        MLOG("管线存档：删掉 %lu 个旧文件（%.1f MB）：它们的每条管线都有更新的文件；另从别的文件的键表去掉 %lu 条更新的文件也有的",
             (unsigned long)gone.count, gone_bytes / 1048576.0, (unsigned long)unlisted);
    for (NSString *base in bases) if (![gone containsObject:base]) { bytes += [[fm attributesOfItemAtPath:par_file(base) error:nil] fileSize]; ++*files; }
    return bytes;
}
/* Packaging (g_par_recheck), after the fill: the files none of whose keys they still hold (every key written again into a
   newer file by par_stale), and the files none of whose keys this run used (g_par_used: pipelines the lists no longer
   have, such as the old keys of shaders a translator change rewrote), are removed, so a package carries no file only
   older runtimes or lists could use. Returns how many. */
static NSUInteger par_prune_superseded(void) {
    NSFileManager *fm = NSFileManager.defaultManager; NSUInteger removed = 0;
    for (NSString *name in [fm contentsOfDirectoryAtPath:par_dir() error:nil] ?: @[]) {
        if (![name hasSuffix:@".keys"]) continue;
        NSString *base = [name stringByDeletingPathExtension];
        NSString *list = [NSString stringWithContentsOfFile:par_keys_file(base) encoding:NSUTF8StringEncoding error:nil];
        BOOL holds = NO;
        pthread_mutex_lock(&g_par_mu);
        for (NSString *key in [list componentsSeparatedByString:@"\n"]) if (key.length && [g_par_where[key] isEqualToString:base] && (!g_par_used || [g_par_used containsObject:key])) { holds = YES; break; }
        pthread_mutex_unlock(&g_par_mu);
        if (holds || !list) continue;
        [fm removeItemAtPath:par_file(base) error:nil]; [fm removeItemAtPath:par_keys_file(base) error:nil]; removed++;
    }
    return removed;
}
