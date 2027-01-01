#import <UIKit/UIKit.h>
#include "../../runtime/exit_reason.h"   /* every way out says why */
#import <AVFAudio/AVFAudio.h>
#import <QuartzCore/CAMetalLayer.h>
#import <GameController/GameController.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <TargetConditionals.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <math.h>
#include "runtime.h"
#include "game_version.h"   // GAME_FOLDER and TOTK_GAME_VERSION of this build (build_ipa.py's -D flags)
#include "dmsh_chain.h"
#include "settings_map.h"
#include "picture_settings.h"
#include "port_features.h"
#include "ns2_resolution.h"
#include "totk_shader_contrib.h"   // totk_contrib_prune
#import "mng_active.h"            // the day's report of active players
#include "totk_contrib_upload.h"   // the shader inbox: asked once, sent while playing
#import "touch_pad.h"
#import "start_screen.h"

int totk_host_main(int argc, char **argv);
void runtime_ios_attach_layer(CAMetalLayer *layer, UIView *host);
void runtime_ios_sync_drawable(UIView *host);
void runtime_ios_sync_safe_area(UIView *host);
static char *host_argv[3];
static BOOL outputResolutionFromEnvironment;
static NSString *g_no_game_data;   // set when there is no RomFS image to play from (didFinishLaunching)
static NSString *g_seed_pack, *g_seed_unpack_to;   // a pushed shader pack to unpack before the game starts (seed_unpack)
static NSString *g_seed_dir;       // the startup shaders' folder (game_data_ready): the app's own, or the one pushed
static BOOL g_wait_for_data;       // the game data or the shaders are being copied (or not there yet): checked every second
static uint64_t g_copy_done, g_copy_total;   // what of them is on the device so far (bytes), for the boot screen's bar
static NSString *g_contrib;        // this game's shader contribution file (didFinishLaunching), pruned again once ready

/* Bytes of the files in `folder` whose names start with one of `prefixes` and that changed since `since` (nil: any). */
static uint64_t folder_bytes(NSString *folder, NSArray<NSString *> *prefixes, NSDate *since) {
    NSFileManager *fm = NSFileManager.defaultManager; uint64_t sum = 0;
    for (NSString *name in [fm contentsOfDirectoryAtPath:folder error:nil] ?: @[]) {
        BOOL match = NO; for (NSString *p in prefixes) if ([name hasPrefix:p] || [name containsString:p]) { match = YES; break; }
        if (!match) continue;
        NSDictionary *a = [fm attributesOfItemAtPath:[folder stringByAppendingPathComponent:name] error:nil];
        if (since && [a.fileModificationDate compare:since] == NSOrderedAscending) continue;
        sum += a.fileSize;
    }
    return sum;
}

/* Read expected image size and SHA-256 for add-on content `pack` from bundled GameData/game-data/aoc-config.txt. */
static int aoc_config_lookup(const char *cfg_path, const char *pack, uint64_t *out_size, char out_sha[65]) {
    if (!cfg_path || !pack || !*pack || !out_size || !out_sha) return 0;
    for (const char *p = pack; *p; p++) if (*p < '0' || *p > '9') return 0;
    FILE *f = fopen(cfg_path, "r");
    if (!f) return 0;
    char size_key[64], sha_key[64], line[512];
    if (snprintf(size_key, sizeof size_key, "AOC%s_IMAGE_SIZE", pack) >= (int)sizeof size_key ||
        snprintf(sha_key, sizeof sha_key, "AOC%s_IMAGE_SHA256", pack) >= (int)sizeof sha_key) { fclose(f); return 0; }
    int got_size = 0, got_sha = 0;
    while (fgets(line, sizeof line, f)) {
        char k[64], val[128];
        if (sscanf(line, "%63s %127s", k, val) != 2) continue;
        if (!strcmp(k, size_key)) {
            char *end = NULL; unsigned long long sz = strtoull(val, &end, 10);
            if (end && *end == '\0' && sz > 0) { *out_size = (uint64_t)sz; got_size = 1; }
        } else if (!strcmp(k, sha_key) && strlen(val) == 64) {
            memcpy(out_sha, val, 65); got_sha = 1;
        }
    }
    fclose(f);
    return got_size && got_sha;
}

/* Check whether any split part fragment (romfs.bin.<digits>) exists in `dir`. */
static int has_split_fragment(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int found = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "romfs.bin.", 10)) continue;
        const char *p = de->d_name + 10;
        if (!*p) continue;
        int digits = 1;
        for (; *p; p++) if (*p < '0' || *p > '9') { digits = 0; break; }
        if (digits) { found = 1; break; }
    }
    closedir(d);
    return found;
}

/* Validate Documents/GameData/aoc/<pack> against bundled aoc-config.txt before letting startup proceed into aoc_romfs.c. */
static int aoc_external_pack_ready(const char *doc_pack, uint64_t expected_size, const char *expected_sha, int *out_copying) {
    if (out_copying) *out_copying = 0;
    if (!doc_pack || !*doc_pack || expected_size == 0 || !expected_sha || strlen(expected_sha) != 64) return 0;
    char path[4200], mark[257] = "";
    int marker_exists = 0, has_mark = 0, mark_matches = 0, copying = 0;
    if (snprintf(path, sizeof path, "%s/romfs.sha256", doc_pack) < (int)sizeof path) {
        int fd = open(path, O_RDONLY | O_NOFOLLOW);
        if (fd >= 0) {
            marker_exists = 1;
            struct stat st;
            if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 256) {
                ssize_t n = read(fd, mark, sizeof mark - 1);
                if (n > 0) {
                    mark[n] = '\0';
                    while (n > 0 && (mark[n - 1] == '\n' || mark[n - 1] == '\r' || mark[n - 1] == ' ' || mark[n - 1] == '\t'))
                        mark[--n] = '\0';
                    has_mark = n > 0;
                }
            }
            close(fd);
        }
    }
    if (has_mark) {
        if (strlen(mark) != 64) copying = 1;
        else if (!strcmp(mark, expected_sha)) mark_matches = 1;
    }
    if (out_copying) *out_copying = copying;
    if (copying) return 0;
    /* Committed split parts: require romfs.sha256 == expected_sha, contiguous non-empty parts with uniform interior
       chunk size and exact total == expected_size (matching aoc_romfs.c open_split_image). If romfs.bin.000 exists with
       a matching marker but incomplete/invalid parts, fail closed instead of falling back to a stale monolithic file. */
    if (mark_matches) {
        uint64_t total = 0, chunk_size = 0;
        unsigned nchunks = 0;
        int split_bad = 0;
        for (unsigned i = 0; i < 64 && total < expected_size; i++) {
            if (snprintf(path, sizeof path, "%s/romfs.bin.%03u", doc_pack, i) >= (int)sizeof path) { split_bad = 1; break; }
            struct stat st;
            if (stat(path, &st) != 0) break;
            if (!S_ISREG(st.st_mode) || st.st_size <= 0) { split_bad = 1; break; }
            uint64_t sz = (uint64_t)st.st_size;
            if (i == 0) chunk_size = sz;
            else if (sz > chunk_size) { split_bad = 1; break; }
            if (total > expected_size - sz) { split_bad = 1; break; }
            if (i > 0 && total != (uint64_t)i * chunk_size) { split_bad = 1; break; }
            total += sz;
            nchunks++;
        }
        if (!split_bad && nchunks > 0 && total == expected_size) return 1;
        if (nchunks > 0 || split_bad) return 0;
    }
    /* Never fall back to a stale monolithic romfs.bin when any split fragment (e.g. stray .001 without .000) exists. */
    if (has_split_fragment(doc_pack)) return 0;
    /* Monolithic external romfs.bin: allowed when exact expected_size and no mismatched/corrupt marker is present. */
    if ((!marker_exists || mark_matches) && snprintf(path, sizeof path, "%s/romfs.bin", doc_pack) < (int)sizeof path) {
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size == expected_size) return 1;
    }
    return 0;
}

/* The game data and the startup shaders, in the app or in Documents/GameData (install_device.py --game-data and the
   seed push put them there, writing their markers last): applied to the environment when both are there, and nil
   returned; else what the boot screen says. While install_device.py is copying them (its markers say so) or before it
   has begun, g_wait_for_data is set and g_copy_done / g_copy_total say how far the copy is: the boot screen asks again
   every second and starts the game as soon as both are there (user 2026-11-19: "必须 能自己刷新 而且 传输的时候 有进度";
   until then the screen said "still being copied" and stayed so, the game had to be closed and opened again). */
static NSString *game_data_ready(NSString *docs, NSString *res) {
    NSFileManager *fm = NSFileManager.defaultManager;
    BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    NSString *app = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?: @"TOTK";   // the Files app's folder name
    NSString *gameData = [docs stringByAppendingPathComponent:@"GameData"];
    g_wait_for_data = NO; g_copy_done = g_copy_total = 0;
    /* The 17 GB image may live in Documents/GameData instead of the app (romfs.bin or romfs.bin.000, ...; ios/tools/
       install_device.py --game-data puts it there): a new build then installs without it, and reinstalling keeps it.
       Excluded from iCloud backups. The runtime still hashes it once against the build's pin (TOTK_ROMFS_PROOF_DIR). */
    BOOL image = [fm fileExistsAtPath:[gameData stringByAppendingPathComponent:@"romfs.bin"]] ||
                 [fm fileExistsAtPath:[gameData stringByAppendingPathComponent:@"romfs.bin.000"]];
    NSString *mark = [[NSString stringWithContentsOfFile:[gameData stringByAppendingPathComponent:@"romfs.sha256"] encoding:NSUTF8StringEncoding error:nil]
                      stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    BOOL copying = mark && mark.length != 64;   // install_device.py writes "copying <sha256> <bytes>", the hash alone last
    BOOL inApp = [fm fileExistsAtPath:[res stringByAppendingPathComponent:@"romfs/romfs.bin"]];
    if (image && !copying) {
        [[NSURL fileURLWithPath:gameData isDirectory:YES] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
        setenv("TOTK_ROMFS_DATA",gameData.fileSystemRepresentation,1);
    } else if (!inApp) {
        /* No image to play from yet: said on the screen instead of the game ending at once (runtime_fail exits), and
           waited for: the copy's progress from its parts' sizes against the size the marker names. */
        g_wait_for_data = YES;
        NSArray<NSString *> *words = [mark componentsSeparatedByString:@" "];
        g_copy_total = words.count >= 3 ? strtoull(words[2].UTF8String, NULL, 10) : 0;
        g_copy_done = folder_bytes(gameData, @[@"romfs.bin."], nil);
        return copying || image
            ? [NSString stringWithFormat:(zh ? @"游戏数据正在复制到“文件 › 我的 iPhone › %@ › GameData”，复制完会自动开始。"
                                             : @"The game data is being copied to Files › On My iPhone › %@ › GameData. The game starts when it is done."), app]
            : [NSString stringWithFormat:(zh ? @"没有游戏数据。请在 Mac 上用 ios/tools/install_device.py --game-data 把它复制到“文件 › 我的 iPhone › %@ › GameData”，复制完会自动开始。"
                                             : @"No game data. On the Mac, copy it to Files › On My iPhone › %@ › GameData with ios/tools/install_device.py --game-data; the game starts when it is there."), app];
    }
    /* Add-on content packs (Breath of the Wild DLC and NS2 upgrade pack): with --ios-game-data documents the app keeps
       each pack's runtime-index.bin in GameData/aoc/<index>/ while its image parts live in Documents/GameData/aoc/<index>/. */
    NSString *aocRes = [res stringByAppendingPathComponent:@"aoc"];
    NSString *aocData = [gameData stringByAppendingPathComponent:@"aoc"];
    NSString *aocCfg = [res stringByAppendingPathComponent:@"game-data/aoc-config.txt"];
    BOOL needExternalAoc = NO;
    for (NSString *pack in [[fm contentsOfDirectoryAtPath:aocRes error:nil] sortedArrayUsingSelector:@selector(compare:)] ?: @[]) {
        NSString *resPack = [aocRes stringByAppendingPathComponent:pack];
        if (![fm fileExistsAtPath:[resPack stringByAppendingPathComponent:@"runtime-index.bin"]]) continue;
        if ([fm fileExistsAtPath:[resPack stringByAppendingPathComponent:@"romfs.bin"]]) continue;
        needExternalAoc = YES;
        NSString *docPack = [aocData stringByAppendingPathComponent:pack];
        uint64_t expectedSize = 0; char expectedSha[65] = "";
        int haveCfg = aoc_config_lookup(aocCfg.fileSystemRepresentation, pack.UTF8String, &expectedSize, expectedSha);
        int packCopying = 0;
        int packReady = haveCfg && aoc_external_pack_ready(docPack.fileSystemRepresentation, expectedSize, expectedSha, &packCopying);
        if (!packReady) {
            g_wait_for_data = YES;
            NSString *packMark = [[NSString stringWithContentsOfFile:[docPack stringByAppendingPathComponent:@"romfs.sha256"] encoding:NSUTF8StringEncoding error:nil]
                                  stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
            NSArray<NSString *> *words = [packMark componentsSeparatedByString:@" "];
            g_copy_total = packCopying && words.count >= 3 ? strtoull(words[2].UTF8String, NULL, 10) : expectedSize;
            g_copy_done = folder_bytes(docPack, @[@"romfs.bin."], nil);
            return packCopying
                ? [NSString stringWithFormat:(zh ? @"追加内容 %@ 正在复制到“文件 › 我的 iPhone › %@ › GameData”，复制完会自动开始。"
                                                 : @"Add-on content %@ is being copied to Files › On My iPhone › %@ › GameData. The game starts when it is done."), pack, app]
                : [NSString stringWithFormat:(zh ? @"缺少追加内容 %@。请在 Mac 上用 ios/tools/install_device.py --aoc-data 把它复制到“文件 › 我的 iPhone › %@ › GameData”，复制完会自动开始。"
                                                 : @"Missing add-on content %@. On the Mac, copy it with ios/tools/install_device.py --aoc-data; the game starts when it is there."), pack, app];
        }
    }
    if (needExternalAoc) {
        [[NSURL fileURLWithPath:aocData isDirectory:YES] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
        setenv("TOTK_AOC_DATA", aocData.fileSystemRepresentation, 1);
    }
    /* The startup shaders likewise (build_app.py --ios-game-data documents): install_device.py puts the seed into its own
       folder in Documents/GameData once per content and writes shader-seed.txt last ("<folder>\n<fingerprint>"; while
       copying "stale <bytes>"), so the app carries none and a new build installs in seconds. Read in place like the app's
       own (totk_shader_seed.h); folders of earlier seeds are removed in the background. */
    NSString *seedDir = [res stringByAppendingPathComponent:@"shader-seed"];
    NSString *seedTxt = [gameData stringByAppendingPathComponent:@"shader-seed.txt"];
    NSArray<NSString *> *seedMark = [[NSString stringWithContentsOfFile:seedTxt encoding:NSUTF8StringEncoding error:nil] componentsSeparatedByString:@"\n"];
    NSString *pushedName = seedMark.count >= 2 && seedMark[1].length == 64 && [seedMark[0] hasPrefix:@"shader-seed-"] && ![seedMark[0] containsString:@"/"] ? seedMark[0] : nil;
    NSString *pushed = pushedName ? [gameData stringByAppendingPathComponent:pushedName] : nil;
    BOOL packed = pushed && ![fm fileExistsAtPath:[pushed stringByAppendingPathComponent:@"seed-manifest.json"]] &&
                  [fm fileExistsAtPath:[pushed stringByAppendingString:@".pack.000"]];
    if (pushed && (packed || [fm fileExistsAtPath:[pushed stringByAppendingPathComponent:@"seed-manifest.json"]])) {
        if (packed) { g_seed_pack = [pushed stringByAppendingString:@".pack"]; g_seed_unpack_to = pushed; }   // unpacked in viewDidAppear
        seedDir = pushed; setenv("TOTK_SHADER_SEED_PUSHED", pushed.fileSystemRepresentation, 1);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
            NSFileManager *files = [NSFileManager new];
            for (NSString *name in [files contentsOfDirectoryAtPath:gameData error:nil] ?: @[])
                if ([name hasPrefix:@"shader-seed-"] && ![name hasPrefix:pushedName]) [files removeItemAtPath:[gameData stringByAppendingPathComponent:name] error:nil];
        });
    } else if (![fm fileExistsAtPath:[seedDir stringByAppendingPathComponent:@"seed-manifest.json"]]) {
        /* The shaders are being copied (after the game data) or not there yet: waited for, with the parts written since
           the marker said so against the size it names. */
        g_wait_for_data = YES;
        NSArray<NSString *> *words = [seedMark.firstObject componentsSeparatedByString:@" "];
        BOOL copyingSeed = [words.firstObject isEqualToString:@"stale"];
        g_copy_total = copyingSeed && words.count >= 2 ? strtoull(words[1].UTF8String, NULL, 10) : 0;
        g_copy_done = copyingSeed ? folder_bytes(gameData, @[@".img.", @".pack."],
                                                 [fm attributesOfItemAtPath:seedTxt error:nil].fileModificationDate) : 0;
        return copyingSeed
            ? (zh ? @"着色器正在复制到手机，复制完会自动开始。" : @"The shaders are being copied to the device. The game starts when they are there.")
            : (zh ? @"没有着色器。请在 Mac 上用 ios/tools/install_device.py 重新安装（会把着色器复制到手机上），复制完会自动开始。"
                  : @"No shaders. Install the game again from the Mac with ios/tools/install_device.py (it copies them to the device); the game starts when they are there.");
    }
    g_seed_dir = seedDir;
    setenv("TOTK_SHADER_SEED_DIR",seedDir.fileSystemRepresentation,1);
    setenv("DM_NVN_SHMAP",[seedDir stringByAppendingPathComponent:@"shader_map.tsv"].fileSystemRepresentation,1);
    setenv("DM_MSL_DIR",seedDir.fileSystemRepresentation,1);
    return nil;
}

/* The startup shaders arrive as one stream cut into 1 GiB parts (<folder>.pack.000, .001, ...; ios/tools/install_device.py
   push_seed): devicectl stops after ~25,000 of the seed's 128,000 files when it copies a folder (2026-10-23). Stream:
   "TOTKPACK1", then per file a little-endian u16 name length, the name, a u64 size and the bytes; a zero name length
   ends it. Unpacked into <folder>.tmp, renamed to <folder> when complete, the parts removed. Returns nil or the reason. */
static NSString *seed_unpack(NSString *base, NSString *dest, void (^progress)(uint64_t done, uint64_t total)) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *parts = [NSMutableArray array]; uint64_t total = 0;
    for (int i = 0;; i++) {
        NSString *p = [base stringByAppendingFormat:@".%03d", i];
        NSDictionary *a = [fm attributesOfItemAtPath:p error:nil]; if (!a) break;
        [parts addObject:p]; total += a.fileSize;
    }
    if (!parts.count) return @"no pack";
    __block NSUInteger at = 0; __block FILE *f = fopen(parts[0].fileSystemRepresentation, "rb"); __block uint64_t done = 0;
    BOOL (^take)(void *, size_t) = ^BOOL(void *out, size_t n) {   // n bytes of the stream, across part boundaries
        uint8_t *o = out;
        while (n) {
            if (!f) return NO;
            size_t got = fread(o, 1, n, f); o += got; n -= got; done += got;
            if (n) { fclose(f); f = ++at < parts.count ? fopen(parts[at].fileSystemRepresentation, "rb") : NULL; }
        }
        return YES;
    };
    NSString *tmp = [dest stringByAppendingString:@".tmp"]; [fm removeItemAtPath:tmp error:nil];
    if (![fm createDirectoryAtPath:tmp withIntermediateDirectories:YES attributes:nil error:nil]) { if (f) fclose(f); return @"cannot make the folder"; }
    char magic[9]; NSString *why = nil; size_t cap = 1 << 20; uint8_t *buf = malloc(cap); uint64_t files = 0, last = 0;
    if (!buf) { if (f) fclose(f); [fm removeItemAtPath:tmp error:nil]; return @"not enough memory to unpack"; }
    if (!take(magic, 9) || memcmp(magic, "TOTKPACK1", 9)) why = @"not a shader pack";
    while (!why) {
        uint16_t nl; if (!take(&nl, 2)) { why = @"truncated"; break; }
        if (!nl) break;
        char name[256]; uint64_t size;
        if (nl >= sizeof name || !take(name, nl)) { why = @"bad name"; break; }
        name[nl] = 0;
        if (strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..") || !take(&size, 8)) { why = @"bad entry"; break; }
        FILE *o = fopen([tmp stringByAppendingPathComponent:@(name)].fileSystemRepresentation, "wb"); if (!o) { why = @"cannot write"; break; }
        while (size && !why) { size_t n = size < cap ? (size_t)size : cap; if (!take(buf, n) || fwrite(buf, 1, n, o) != n) why = @"truncated or disk full"; size -= n; }
        // Buffered writes can report success until fclose flushes the final bytes (for example, ENOSPC).
        if (fclose(o) != 0 && !why) why = @"cannot finish writing the shader file";
        files++;
        if (progress && done - last > (32u << 20)) { last = done; progress(done, total); }
    }
    free(buf); if (f) fclose(f);
    if (why) { [fm removeItemAtPath:tmp error:nil]; return why; }
    [fm removeItemAtPath:dest error:nil];
    if (![fm moveItemAtPath:tmp toPath:dest error:nil]) return @"cannot rename";
    for (NSString *p in parts) [fm removeItemAtPath:p error:nil];
    fprintf(stderr, "[totk] shader pack unpacked: %llu files, %.0f MB\n", (unsigned long long)files, total / 1048576.0);
    return nil;
}
#if SHELL_PORT
/* A port (games/totk/ios/tools/build_port_ipa.py): the shaders its Mac app translated while playing come in the app
   (GameData/shader-cache) and are copied into the cache in Documents, on the game thread: thousands of files take longer
   than the 20 s iOS gives a launch (0x8badf00d, 2026-11-20). A .variants index gains only the rows it lacks. */
static NSString *g_mac_shaders, *g_shader_cache;
static NSArray *variant_rows(NSString *path) {
    NSData *d = [NSData dataWithContentsOfFile:path]; id a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    return [a isKindOfClass:NSArray.class] ? a : nil;
}
static unsigned long import_mac_shaders(NSString *from, NSString *to) {
    NSFileManager *fm = NSFileManager.defaultManager; unsigned long copied = 0;
    for (NSString *name in [fm contentsOfDirectoryAtPath:from error:nil] ?: @[]) {
        NSString *src = [from stringByAppendingPathComponent:name], *dst = [to stringByAppendingPathComponent:name];
        if ([name hasSuffix:@".variants"] && [fm fileExistsAtPath:dst]) {
            NSArray *add = variant_rows(src); NSMutableArray *have = [variant_rows(dst) mutableCopy];
            if (!add || !have) continue;
            NSMutableSet *known = [NSMutableSet set];
            for (id row in have) if ([row isKindOfClass:NSDictionary.class] && row[@"variant"]) [known addObject:row[@"variant"]];
            BOOL changed = NO;
            for (id row in add) if ([row isKindOfClass:NSDictionary.class] && row[@"variant"] && ![known containsObject:row[@"variant"]]) { [have addObject:row]; changed = YES; }
            NSData *data = changed ? [NSJSONSerialization dataWithJSONObject:have options:NSJSONWritingSortedKeys error:nil] : nil;
            if (data && [data writeToFile:dst atomically:YES]) copied++;
            continue;
        }
        if (![fm fileExistsAtPath:dst] && [fm copyItemAtPath:src toPath:dst error:nil]) copied++;
    }
    return copied;
}
#endif
static void *run_host(void *unused) {
    (void)unused;
#if SHELL_PORT
    if (g_mac_shaders) {
        BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
        runtime_boot_status(zh ? "正在准备着色器" : "Preparing shaders", zh ? "复制 Mac 上翻译好的着色器（只在第一次）" : "copying the shaders translated on the Mac (first start only)");
        unsigned long n = import_mac_shaders(g_mac_shaders, g_shader_cache);
        fprintf(stderr, "[acnh] shaders: %lu files from the Mac's cache imported into %s\n", n, g_shader_cache.fileSystemRepresentation);
    }
#endif
    return (void *)(intptr_t)totk_host_main(3, host_argv);
}
/* Save sync (runtime/cloud_save.m): a folder the player chose, e.g. an iCloud Drive folder shared with the Mac or with
   another Apple ID. Chosen in the system folder picker, opened at start when the Settings app's "Choose folder" switch is
   on or from the Home Screen icon's menu ("save-sync-folder", project.yml); remembered as a security-scoped bookmark and
   opened for the app's life before the game starts. Settings › "Stop syncing" forgets it. The saves stay in Documents/save.
   A start with no folder offers to choose one (offerCloudFolderThen); "Don't ask again" or "Stop syncing" ends that. */
static NSString *const CloudBookmark = @"TOTK_CLOUD_SAVE_BOOKMARK", *const CloudName = @"TOTK_CLOUD_SAVE_FOLDER_NAME";
static NSString *const CloudShortcut = @"save-sync-folder";
static BOOL g_pick_cloud_folder;   // the app was opened from the Home Screen icon's "Save sync folder"
static void cloud_folder_forget_if_asked(void) {
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    if (![d boolForKey:@"TOTK_CLOUD_SAVE_STOP"]) return;
    [d removeObjectForKey:CloudBookmark]; [d removeObjectForKey:CloudName]; [d setBool:NO forKey:@"TOTK_CLOUD_SAVE_STOP"];
    [d setBool:YES forKey:@"TOTK_CLOUD_SAVE_ASKED"];   // and no offer at start
    fprintf(stderr, "[cloud-save] the sync folder is forgotten (Settings › Stop syncing)\n");
}
static void cloud_folder_apply(void) {
    if (getenv("TOTK_CLOUD_SAVE_DIR") || getenv("TOTK_CLOUD_SAVE_FOLDER")) return;   // devicectl --environment-variables wins
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    NSData *bookmark = [d dataForKey:CloudBookmark]; if (!bookmark) return;
    BOOL stale = NO; NSError *err = nil;
    NSURL *url = [NSURL URLByResolvingBookmarkData:bookmark options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:&err];
    if (!url || ![url startAccessingSecurityScopedResource]) {   // never stopped: the game reads and writes it until it quits
        fprintf(stderr, "[cloud-save] the sync folder cannot be opened: %s\n", err ? err.localizedDescription.UTF8String : "no access");
        return;
    }
    if (stale) { NSData *fresh = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil]; if (fresh) [d setObject:fresh forKey:CloudBookmark]; }
    setenv("TOTK_CLOUD_SAVE_FOLDER", url.path.fileSystemRepresentation, 1);
}
/* Key 1's settings panel is Mac only (runtime/frontend.m). */
void runtime_settings_toggle(void) {}
void runtime_settings_page(int page) { (void)page; }
void runtime_settings_press(int n) { (void)n; }
#if !TARGET_OS_VISION
static void apply_display_settings(void);   // below, next to the pane helpers it uses
#endif

@interface TOTKMetalView : UIView @end
@implementation TOTKMetalView
+ (Class)layerClass { return CAMetalLayer.class; }
#if TARGET_OS_VISION
- (void)layoutSubviews { [super layoutSubviews]; runtime_ios_sync_drawable(self); }
#endif
- (void)safeAreaInsetsDidChange { [super safeAreaInsetsDidChange]; runtime_ios_sync_safe_area(self); }   // the HUD boxes keep out of the notch
@end

@interface TOTKGameController : UIViewController <UIDocumentPickerDelegate>
@property(nonatomic,strong) TOTKMetalView *gameView;
@property(nonatomic,copy) void (^afterCloudPick)(void);   // the rest of the start, when the picker was opened before it
- (void)pickCloudFolderThen:(void (^)(void))then;
@end
@implementation TOTKGameController
- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.blackColor;
    self.gameView = [[TOTKMetalView alloc] initWithFrame:self.view.bounds];
    self.gameView.autoresizingMask = UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
#if TARGET_OS_VISION
    // Keep gamepad actions in GameController instead of visionOS converting them to pinch events.
    GCEventInteraction *controllerInput = [GCEventInteraction new];
    controllerInput.handledEventTypes = GCUIEventTypeGamepad;
    [self.gameView addInteraction:controllerInput];
#endif
    [self.view addSubview:self.gameView];
    runtime_ios_attach_layer((CAMetalLayer *)self.gameView.layer, self.gameView);
    TOTKTouchPad *pad=[[TOTKTouchPad alloc] initWithFrame:self.view.bounds];pad.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;[self.view addSubview:pad];
}
- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    static BOOL started; if (started) return; started = YES;
    /* What happens before the game starts is said on the boot screen (runtime/frontend_ios.m), not on a label of its own:
       one laid over it showed both texts on top of each other (2026-10-23). */
    BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];   // the same rule as the boot screen (totk_ui_lang.h)
    if (g_no_game_data) {
        runtime_boot_status(zh ? "无法开始游戏" : "Cannot start the game", g_no_game_data.UTF8String);
        if (g_wait_for_data) [self waitForGameData];
        return;
    }
    [self startAfterChecks];
}
/* The game data or the shaders are being copied from the Mac (or not there yet): asked again every second, the copy's
   progress on the boot screen (its bar and "x / y GB"), and the game started as soon as both are there (user 2026-11-19:
   "必须 能自己刷新 而且 传输的时候 有进度"). */
- (void)waitForGameData {
    BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory,NSUserDomainMask,YES).firstObject;
    NSString *res = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"GameData"];
    __weak TOTKGameController *weakSelf = self;
    [NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer *timer) {
        NSString *missing = game_data_ready(docs, res);
        if (missing) {
            if (g_copy_total) {
                static char stage[512];
                snprintf(stage, sizeof stage, "%s", missing.UTF8String);
                runtime_boot_progress(stage, MIN(g_copy_done, g_copy_total), g_copy_total);
            } else {
                runtime_boot_status(zh ? "等待游戏数据" : "Waiting for the game data", missing.UTF8String);
            }
            return;
        }
        [timer invalidate];
        g_no_game_data = nil;
        fprintf(stderr, "[totk] the game data and the shaders are there: starting\n");
    #if !defined(GAME_AOCX) && !defined(GAME_ACNH) && !defined(GAME_ODYSSEY) && !defined(GAME_PLA) && !defined(GAME_MK8DX) && !defined(GAME_RDR)   /* their contribution headers have no prune (it only trims rows the seed serves) */
    if (g_contrib) totk_contrib_prune(g_contrib, g_seed_dir, g_seed_dir);
#endif
        runtime_boot_status(zh ? "正在启动" : "Starting", NULL);
        [weakSelf startAfterChecks];
    }];
}
/* What follows the game data's check before the game starts: the save folder question, the shader question, then the
   start itself (prepareAndStart). */
- (void)startAfterChecks {
#if !SHELL_SAVE_SYNC   // those ports' file systems keep the saves in Documents only (no sync folder): no question about one
    if ([self offerShaderUpload]) return;
    [self prepareAndStart];
    return;
#endif
    cloud_folder_forget_if_asked();
    if (g_pick_cloud_folder || [NSUserDefaults.standardUserDefaults boolForKey:@"TOTK_CLOUD_SAVE_PICK"]) {
        __weak TOTKGameController *weakSelf = self;
        [self pickCloudFolderThen:^{ [weakSelf prepareAndStart]; }];
        return;
    }
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    if (![d dataForKey:CloudBookmark] && ![d boolForKey:@"TOTK_CLOUD_SAVE_ASKED"] && !getenv("TOTK_CLOUD_SAVE_DIR") && !getenv("TOTK_CLOUD_SAVE_FOLDER")) {
        [self offerCloudFolder];
        return;
    }
    if ([self offerShaderUpload]) return;
    [self prepareAndStart];
}
/* The Settings switch "自动贡献着色器" (Settings.bundle TOTK_CONTRIBUTE_SHADERS) and the start-up question share one
   choice (totk_contrib_upload.h): once the switch has a value, it decides; an answer to the question sets the switch. */
static NSString *const ContributeKey = @"TOTK_CONTRIBUTE_SHADERS";
static void contrib_settings_sync(NSString *contrib) {
#if defined(GAME_ACNH) || defined(GAME_PLA) || defined(GAME_MK8DX) || defined(GAME_RDR) || defined(GAME_AOCX)   // no shader inbox (Pokémon Legends: Arceus, Mario Kart 8 Deluxe, Red Dead Redemption and Age of Calamity: their rows stay in Documents, as Animal Crossing's) (games/acnh/third_party/COPIES.md: its totk_contrib_upload.h keeps the identity part only)
    (void)contrib;
#else
    id v = [NSUserDefaults.standardUserDefaults objectForKey:ContributeKey];
    if (!v) return;
    BOOL on = [v boolValue];
    NSString *now = totk_inbox_choice(contrib);
    if (!now || [now isEqualToString:@"auto"] != on) totk_inbox_choose(contrib, on);
#endif
}
/* The one question about the shader contribution (totk_contrib_upload.h, the same as the Mac's app/launcher.m
   contrib_ask), before the game starts, at the first start where
   the player has not chosen yet (no row threshold, user 2026-11-10). The game starts after the answer. NO when there is nothing to ask. (The file is pruned of
   what the app serves in prepareAndStart, so the first count after a new build can be a little high.) */
- (BOOL)offerShaderUpload {
#if defined(GAME_ACNH) || defined(GAME_PLA) || defined(GAME_MK8DX) || defined(GAME_RDR) || defined(GAME_AOCX)
    return NO;
#else
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    NSString *contrib = [docs stringByAppendingPathComponent:@"shader-list-contribution.txt"];
    contrib_settings_sync(contrib);
    NSUInteger rows = totk_inbox_should_ask(contrib);
    if (!rows) return NO;
    UIAlertController *a = [UIAlertController alertControllerWithTitle:totk_inbox_prompt_title()
        message:totk_inbox_prompt_text() preferredStyle:UIAlertControllerStyleAlert];
    __weak TOTKGameController *weakSelf = self;
    NSArray<NSString *> *answers = totk_inbox_prompt_answers();
    for (NSUInteger i = 0; i < answers.count; i++)
        [a addAction:[UIAlertAction actionWithTitle:answers[i] style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
            (void)x; totk_inbox_answer(contrib, (totk_inbox_answer_t)i);
            [NSUserDefaults.standardUserDefaults setBool:i == TOTK_INBOX_AUTO forKey:ContributeKey];   // the Settings switch shows it
            [weakSelf prepareAndStart]; }]];
    [self presentViewController:a animated:YES completion:nil];
    return YES;
#endif
}
/* No sync folder yet: offer one before the game reads its save, so it syncs from this start. "Not now" asks again at the
   next start (as does cancelling the picker); "Don't ask again" never (Settings › Choose folder still works). */
- (void)offerCloudFolder {
    BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    UIAlertController *a = [UIAlertController alertControllerWithTitle:(zh ? @"要和其他设备同步存档吗？" : @"Sync saves with your other devices?")
        message:(zh ? @"选择一个每台设备都能看到的文件夹，例如 iCloud 云盘里的文件夹（也可以是和另一个 Apple ID 共享的文件夹）。存档仍保存在这台设备上，只把副本放进这个文件夹。以后也可以在“设置”App 里更改。"
                    : @"Choose a folder every device can see, such as a folder in iCloud Drive (one shared with another Apple ID works too). Saves stay on this device; a copy goes to the folder. You can change it later in the Settings app.")
        preferredStyle:UIAlertControllerStyleAlert];
    __weak TOTKGameController *weakSelf = self;
    [a addAction:[UIAlertAction actionWithTitle:(zh ? @"选择文件夹…" : @"Choose Folder…") style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
        (void)x; [weakSelf pickCloudFolderThen:^{ [weakSelf prepareAndStart]; }]; }]];
    [a addAction:[UIAlertAction actionWithTitle:(zh ? @"以后再说" : @"Not Now") style:UIAlertActionStyleCancel handler:^(UIAlertAction *x) {
        (void)x; [weakSelf prepareAndStart]; }]];
    [a addAction:[UIAlertAction actionWithTitle:(zh ? @"不要再问" : @"Don't Ask Again") style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
        (void)x; [NSUserDefaults.standardUserDefaults setBool:YES forKey:@"TOTK_CLOUD_SAVE_ASKED"]; [weakSelf prepareAndStart]; }]];
    [self presentViewController:a animated:YES completion:nil];
}
/* The folder picker (cloud_folder_apply above). Before the game starts, `then` continues the start; while it runs (the
   Home Screen menu of a running game), the new folder is used from the next start. */
- (void)pickCloudFolderThen:(void (^)(void))then {
    g_pick_cloud_folder = NO; [NSUserDefaults.standardUserDefaults setBool:NO forKey:@"TOTK_CLOUD_SAVE_PICK"];
    if (self.presentedViewController) { if (then) then(); return; }
    self.afterCloudPick = then;
    UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeFolder] asCopy:NO];
    picker.delegate = self; picker.allowsMultipleSelection = NO;
    [self presentViewController:picker animated:YES completion:nil];
}
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    (void)controller;
    NSURL *url = urls.firstObject; NSData *bookmark = nil;
    if (url && [url startAccessingSecurityScopedResource]) {
        bookmark = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
        [url stopAccessingSecurityScopedResource];
    }
    if (bookmark) {
        [NSUserDefaults.standardUserDefaults setObject:bookmark forKey:CloudBookmark];
        [NSUserDefaults.standardUserDefaults setObject:url.lastPathComponent forKey:CloudName];
        fprintf(stderr, "[cloud-save] sync folder chosen: %s\n", url.path.UTF8String);
    } else fprintf(stderr, "[cloud-save] the chosen folder gave no access: %s\n", url.path.UTF8String ?: "?");
    [self finishCloudPick:bookmark ? url.lastPathComponent : nil];
}
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller { (void)controller; [self finishCloudPick:nil]; }
- (void)finishCloudPick:(NSString *)chosen {
    void (^then)(void) = self.afterCloudPick; self.afterCloudPick = nil;
    if (then) { then(); return; }
    if (!chosen) return;
    BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    UIAlertController *a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:(zh ? @"存档会同步到“%@”" : @"Saves will sync through “%@”"), chosen]
                                                               message:(zh ? @"下次打开游戏时生效。" : @"Takes effect the next time the game opens.") preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}
- (void)prepareAndStart {
#if TARGET_OS_VISION
    [self boot];
#else
    __weak TOTKGameController *weak = self;
    void (^start)(void) = ^{
        apply_display_settings();
        // The 60/30 button was drawn before Play; it shows the frame rate the picture holds now.
        for (UIView *v in weak.view.subviews) if ([v isKindOfClass:TOTKTouchPad.class]) [v setNeedsDisplay];
        runtime_ios_sync_drawable(weak.gameView);   // the drawable follows the chosen picture (TOTK_IOS_DRAWABLE_H)
        [weak boot];
    };
    /* A run started by a script skips the start screen, which would wait for a tap: devicectl ... --environment-variables
       '{"TOTK_START_SCREEN":"0"}'. The Settings app's choices apply as they are (after PR #1174). */
    const char *screen = getenv("TOTK_START_SCREEN");
    if (screen && !strcmp(screen, "0")) start();
    else [self.view addSubview:[[TOTKStartView alloc] initWithFrame:self.view.bounds onStart:start]];
#endif
}
- (void)boot {
    BOOL zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    if (g_seed_pack) {   // shaders installed as a pack: unpack once, on screen, then start (not on the main thread: a long launch is killed)
        static const char *stage_zh = "正在准备着色器（更新后只做一次）", *stage_en = "Preparing the shaders (once after an update)";
        const char *stage = zh ? stage_zh : stage_en;
        runtime_boot_progress(stage, 0, 0);
        NSString *pack = g_seed_pack, *to = g_seed_unpack_to; g_seed_pack = nil;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            CFAbsoluteTime t0 = CFAbsoluteTimeGetCurrent();
            NSString *why = seed_unpack(pack, to, ^(uint64_t done, uint64_t total) { runtime_boot_progress(stage, done, total); });
            fprintf(stderr, "[totk] shader pack: %s in %.1f s\n", why ? why.UTF8String : "ready", CFAbsoluteTimeGetCurrent() - t0);
            dispatch_async(dispatch_get_main_queue(), ^{
                if (why) { runtime_boot_status(zh ? "着色器准备失败" : "Could not prepare the shaders", (zh
                               ? [NSString stringWithFormat:@"%@。请在 Mac 上用 ios/tools/install_device.py 重新安装。", why]
                               : [NSString stringWithFormat:@"%@. Install again from the Mac with ios/tools/install_device.py.", why]).UTF8String); return; }
                [self startGame];
            });
        });
        return;
    }
    [self startGame];
}
- (void)startGame {
    cloud_folder_apply();   // before the game thread: fs_host.c init reads TOTK_CLOUD_SAVE_FOLDER
    /* Playback category (PR #97): plays with the ring / silent switch off and routes to the speaker. Without an active
       session the game's CoreAudio output stays on a null sink on iOS 27 ("no device sink in use"); activating it in
       didFinishLaunching blocked the main thread before the log file was opened. Interruptions: audio_observe. */
    AVAudioSession *audio = AVAudioSession.sharedInstance;
    NSError *catErr = nil, *actErr = nil;
    [audio setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&catErr];
    BOOL activated = [audio setActive:YES error:&actErr];
    fprintf(stderr, "[totk-audio] audio session category=%s active=%d route=%s err=%s%s\n",
            audio.category.UTF8String ?: "?", (int)activated, audio.currentRoute.outputs.firstObject.portType.UTF8String ?: "?",
            catErr ? catErr.localizedDescription.UTF8String : "none", actErr ? actErr.localizedDescription.UTF8String : "");
    pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setstacksize(&attr, 64u << 20);
    pthread_t thread; pthread_create(&thread, &attr, run_host, NULL);
    pthread_detach(thread); pthread_attr_destroy(&attr);
}
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
@end

/* iOS 27 ends apps linked against its SDK that keep the window in the app delegate (UIKit traps in
   _UIApplicationEvaluateRuntimeIssueForNoSceneLifecycleAdoption at launch), so the window belongs to a window scene. */
@interface TOTKSceneDelegate : UIResponder <UIWindowSceneDelegate> @property(nonatomic,strong) UIWindow *window; @end
@implementation TOTKSceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    (void)session; (void)options;
    if (![scene isKindOfClass:UIWindowScene.class]) return;
    if ([options.shortcutItem.type isEqualToString:CloudShortcut]) g_pick_cloud_folder = YES;   // opened from the Home Screen menu
    self.window =[[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = [TOTKGameController new]; [self.window makeKeyAndVisible];
#if TARGET_OS_VISION
    UIWindowSceneGeometryPreferencesVision *prefs = [[UIWindowSceneGeometryPreferencesVision alloc] initWithSize:CGSizeMake(1280, 720)];
    prefs.resizingRestrictions = UIWindowSceneResizingRestrictionsUniform;
    [(UIWindowScene *)scene requestGeometryUpdateWithPreferences:prefs errorHandler:^(NSError *error) {
        fprintf(stderr, "[totk] 16:9 window refused: %s\n", error.localizedDescription.UTF8String);
    }];
#endif
}
/* The Home Screen menu while the app is already open. */
- (void)windowScene:(UIWindowScene *)scene performActionForShortcutItem:(UIApplicationShortcutItem *)item completionHandler:(void (^)(BOOL))done {
    (void)scene;
    BOOL ours = [item.type isEqualToString:CloudShortcut];
    if (ours) [(TOTKGameController *)self.window.rootViewController pickCloudFolderThen:nil];
    done(ours);
}
@end

/* Game audio after interruptions (from nxnative b301431). A call, Siri or an alarm takes the audio session and the
   system stops the game's output unit; a media services reset invalidates it. Nothing started it again, so the game
   stayed silent. When an interruption ends the session is made active again and the output started
   (runtime_audio_output_restart); a reset rebuilds the output. Becoming active does the same, for an interruption
   whose "ended" never came. Becoming active also turns the idle timer off again. */
static BOOL g_audio_interrupted;
static void audio_resume(int recreate, const char *why) {
    NSError *err = nil;
    if (![AVAudioSession.sharedInstance setActive:YES error:&err]) fprintf(stderr,"[totk-audio] audio session not active again (%s): %s\n",why,err.localizedDescription.UTF8String);
    g_audio_interrupted = NO; runtime_audio_output_restart(recreate);
}
static void audio_observe(void) {
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter; NSOperationQueue *main = NSOperationQueue.mainQueue;
    [nc addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:main usingBlock:^(NSNotification *n) {
        NSUInteger type = [n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
        fprintf(stderr,"[totk-audio] audio session interruption %s\n",type == AVAudioSessionInterruptionTypeBegan ? "began" : "ended");
        if (type == AVAudioSessionInterruptionTypeBegan) g_audio_interrupted = YES; else audio_resume(0,"interruption ended");
    }];
    [nc addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:main usingBlock:^(NSNotification *n) {
        (void)n; fprintf(stderr,"[totk-audio] media services were reset\n"); audio_resume(1,"media services reset");
    }];
    [nc addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:main usingBlock:^(NSNotification *n) {
        (void)n; UIApplication.sharedApplication.idleTimerDisabled = YES;
        if (g_audio_interrupted) audio_resume(0,"became active during an interruption");
    }];
}

#if !TARGET_OS_VISION && defined(GAME_NS2)
/* apply_settings runs before the window scene exists, so there is no scene screen to ask yet. */
static NSDictionary *pref_row(NSDictionary *root, NSString *key) {
    for (NSDictionary *item in root[@"PreferenceSpecifiers"] ?: @[])
        if ([item[@"Key"] isEqual:key]) return item;
    return nil;
}
#endif
#ifdef GAME_NS2
/* Bananza's and Pokopia's presets hand their operation mode and frame pacing over through these two. */
static void apply_operation_mode(const char *mode) {
    setenv("TOTK_OPERATION_MODE", mode, 1);
}
/* overwrite: the custom layer owns its keys (1); the presets keep a devicectl value in place (0) and never clear. */
static void apply_frame_env(const totk_frame_env *e, int overwrite) {
    if (e->present_hz) setenv("DM_PRESENT_HZ", e->present_hz, overwrite);
    else if (overwrite) unsetenv("DM_PRESENT_HZ");
    if (e->phone_fps) setenv("TOTK_PHONE_FPS", e->phone_fps, overwrite);
    else if (overwrite) unsetenv("TOTK_PHONE_FPS");
}
#endif

#if !TARGET_OS_VISION
/* The picture and frame rate, applied once, just before the game thread starts, so the start screen's pick counts (after
   PR #433: applying them in didFinishLaunching as well left a 1080 drawable behind when the start screen then turned
   Full HD off). Tears of the Kingdom and Breath of the Wild: the picture profile, MetalFX and the custom combination
   (picture_settings.m, picture_profile.c; user 2026-11-17). Bananza and Pokopia: their presets
   (settings_map.c). Every key keeps a devicectl value (overwrite=0). */
static void apply_display_settings(void) {
#ifdef GAME_NS2
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
#endif
#ifdef GAME_DKB
    if (!outputResolutionFromEnvironment) {
        NSString *size=[d stringForKey:@"TOTK_OUTPUT_RES"] ?: @"960x540";
        unsigned w,h;
        if(!ns2_parse_resolution(size.UTF8String,&w,&h)) {
            size=@"960x540";[d setObject:size forKey:@"TOTK_OUTPUT_RES"];
            ns2_parse_resolution(size.UTF8String,&w,&h);
            fprintf(stderr,"[totk] invalid saved resolution; using 960x540\n");
        }
        setenv("TOTK_OUTPUT_RES",size.UTF8String,1);
        char height[16];snprintf(height,sizeof height,"%u",h);setenv("TOTK_IOS_DRAWABLE_H",height,0);
    }
#endif
#ifndef GAME_NS2
    pp_profile profile; pp_metalfx mfx;
    pp_picture pic = totk_current_picture(&profile, &mfx);
    pp_env env;
    pp_env_build(&pic, mfx, PP_THIS_GAME, &env);   /* Breath of the Wild, Tears of the Kingdom 1.4.3, or 1.0 / 1.2.1 */
    for (int i = 0; i < env.n; i++) if (env.v[i].value) setenv(env.v[i].name, env.v[i].value, 0);
    fprintf(stderr, "[totk] picture: profile %s, metalfx %s; %s, scene %s, taa %s, %s fps, drawable %s\n",
            pp_profile_key(profile), pp_metalfx_key(mfx), getenv("TOTK_OPERATION_MODE") ?: "?", getenv("TOTK_RENDER_RES") ?: "?",
            getenv("TOTK_TAA") ?: "?", pic.fps == 30 ? "30" : "60", getenv("TOTK_IOS_DRAWABLE_H") ?: "default");
#else
    totk_preset_env prenv;
    totk_preset_env_build([d boolForKey:@"TOTK_DOCKED"], &prenv);
    if (prenv.drawable) setenv("TOTK_IOS_DRAWABLE_H", prenv.drawable, 0);
    if (prenv.scene)   // docked Tears of the Kingdom: the Switch's 1600x900 or HD 1920x1080 (the pane's TOTK_DOCKED_SCENE row)
        setenv("TOTK_RENDER_RES", totk_docked_scene([d stringForKey:@"TOTK_DOCKED_SCENE"].UTF8String), 0);
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
    if (!outputResolutionFromEnvironment)
        setenv("TOTK_OUTPUT_RES", [d boolForKey:@"TOTK_DOCKED"] ? "1920x1080" : "1280x720", 0);
#endif
    setenv("TOTK_MFX_OUTPUT", prenv.output_upscale, 0);
    apply_operation_mode(prenv.operation);
    /* Breath of the Wild's docked scene (its pane's TOTK_BOTW_SCENE row; the start screen's 1080p original / HD), set
       again here as the frame rate is, so the start screen's pick counts. Tears of the Kingdom's is TOTK_DOCKED_SCENE, above. */
    NSString *scene = [d stringForKey:@"TOTK_BOTW_SCENE"];
    if (scene) setenv("TOTK_BOTW_SCENE", scene.UTF8String, 1);
    // Frame rate: Settings.bundle › TOTK_PHONE_FPS, or the 60 / 30 button of the touch controls, which saves it here too.
    NSString *fps = [d stringForKey:@"TOTK_PHONE_FPS"] ?: @"60";
    totk_frame_env fe;
    if (totk_preset_frame_env_build(fps.UTF8String, &fe)) apply_frame_env(&fe, 1);
#endif
    /* The touch controls drew their 60 / 30 button before Play, and the runtime kept the hold it read then (hle_nvn.c
       phone_holds_30 reads TOTK_PHONE_FPS once): every game takes the hold from the environment just handed over (iPad
       A16 2026-11-18: Economy ran at 60; Bananza's and Pokopia's start-screen frame rate was lost the same way; after
       PR #2287). */
    const char *phone_fps = getenv("TOTK_PHONE_FPS");
    runtime_phone_fps_set(phone_fps && atoi(phone_fps) == 30 ? 30 : 60);
}
#endif

/* The Settings app pane is the single source of defaults: every TOTK_* row with a DefaultValue is registered, so the
   game sees the same defaults before the player changes anything, then handed to the runtime as an environment
   variable (overwrite=0, so devicectl can still supply a plain key). The picture itself goes when the game starts
   (apply_display_settings). visionOS is the exception: its platform defaults own the picture and frame keys (the
   pane's rows describe a phone display). */
static void apply_settings(void) {
    NSBundle *settings = [NSBundle bundleWithPath:[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Settings.bundle"]];
    NSString *path = [settings pathForResource:@"Root" ofType:@"plist"];
    NSDictionary *root = path ? [NSDictionary dictionaryWithContentsOfFile:path] : nil;
    NSMutableDictionary *defaults = [NSMutableDictionary dictionary], *pad = [NSMutableDictionary dictionary];
    for (NSDictionary *item in root[@"PreferenceSpecifiers"] ?: @[]) {
        NSString *key = item[@"Key"]; id value = item[@"DefaultValue"];
        if (!key.length || ![key hasPrefix:@"TOTK_"] || !value) continue;
#if TARGET_OS_VISION
        /* Rows marked TOTKPhone describe a phone or tablet display. On visionOS the platform's own defaults
           (didFinishLaunching, below) own those keys: the window is not a 60 Hz panel, and its scene size comes from
           the headset rather than from a phone's list. Handing the pane's values over would silently replace them.
           The mark sits on the row itself (Root.plist), so a new display row needs no second list here. */
        if ([item[@"TOTKPhone"] boolValue]) continue;
#endif
        /* DefaultValuePad: the row's default on an iPad (TOTK_DOCKED: the iPad starts docked with the Switch's 1080p
           settings, the iPhone handheld at 720p; user 2026-11-01). */
        if (item[@"DefaultValuePad"] && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) {
            value = item[@"DefaultValuePad"]; pad[key] = value;
        }
        defaults[key] = value;
    }
    /* A package without the pane is broken; do not keep a second, hand-copied copy of the defaults here. Each
       consumer falls back to its own documented default (the picture and frame maps have theirs). */
    if (!defaults.count) fprintf(stderr, "[totk] settings: no Settings.bundle defaults; using the runtime defaults\n");
    fprintf(stderr, "[totk] settings: %lu defaults from %s\n", (unsigned long)defaults.count, path.UTF8String ?: "no Settings.bundle");
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    [d registerDefaults:defaults];
    /* The Settings app shows a row's DefaultValue until the player changes it, so an iPad default the player never
       changed is stored once: the pane then shows what the game uses. */
    NSDictionary *stored = [d persistentDomainForName:NSBundle.mainBundle.bundleIdentifier] ?: @{};
    for (NSString *key in pad) if (!stored[key]) [d setObject:pad[key] forKey:key];
#if !TARGET_OS_VISION && !defined(GAME_NS2)
    /* The picture rows of before the profiles become the custom profile, once (picture_settings.m). */
    totk_migrate_picture_rows();
#endif
    for (NSString *key in defaults) {
        id value = [d objectForKey:key];
        if ([value isKindOfClass:NSNumber.class]) {
            setenv(key.UTF8String, [value boolValue] ? "1" : "0", 0);
        } else if ([value isKindOfClass:NSString.class] && [value length] && [value length] < 64) {
            /* services.c takes a language code of up to 7 bytes and runtime_fails on a longer one. */
            if ([key isEqualToString:@"TOTK_LANG"] && [value length] > 7) continue;
            /* The pane offers "" (fill the screen, never handed over) and "0" (16:9). Anything else - the old
               "display" default, another platform's ratio - would reach aspect_install, whose phone branch treats every
               value but "0"/"16:9" as fill without saying so. */
            if ([key isEqualToString:@"TOTK_ASPECT"] && ![value isEqualToString:@"0"] && ![value isEqualToString:@"16:9"]) {
                fprintf(stderr, "[totk] settings: aspect ratio \"%s\" is not a pane value; filling the screen\n", [value UTF8String]);
                continue;
            }
            setenv(key.UTF8String, [value UTF8String], 0);
        }
        /* overwrite=0: a devicectl value for a plain key still wins. */
    }
#if !TARGET_OS_VISION
    NSString *layer;
#ifdef GAME_NS2
    /* The presets: the Full HD switch owns the drawable and the scene, the frame row owns the pacing. Their picture
       is handed over by apply_display_settings when the game starts, after the start screen; here only the frame row
       goes (overwrite 0) and is checked, and apply_display_settings sets it again. */
    /* The row's own default, so the pane stays the only place it is written (the literal only covers a pane that
       lost the row). */
    NSDictionary *fps_row = pref_row(root, @"TOTK_PHONE_FPS");
    NSString *preset_fps = [d stringForKey:@"TOTK_PHONE_FPS"] ?: fps_row[@"DefaultValue"] ?: @"60";
    totk_frame_env pfenv;
    if (!totk_preset_frame_env_build(preset_fps.UTF8String, &pfenv)) {
        fprintf(stderr, "[totk] settings: preset frame rate \"%s\" is not a pane value; using 60\n", preset_fps.UTF8String);
        preset_fps = @"60";
        totk_preset_frame_env_build(preset_fps.UTF8String, &pfenv);
    }
    apply_frame_env(&pfenv, 0);
    layer = [NSString stringWithFormat:@"presets (%@, %@ fps)",
             [d boolForKey:@"TOTK_DOCKED"] ? @"Full HD docked" : @"handheld", preset_fps];
#else
    layer = @"picture profile (handed over at game start)";
#endif
    /* The pane's rows are handed over as they are. Two overlays are their own switches (the runtime reads them
       independently, gfx/nvn/fps_overlay.c); they come through this loop with every other row, so a pane that is
       missing leaves the runtime's own default (on) in place. */
    fprintf(stderr, "[totk] settings: %s; drawable %s, scene %s, hz %s, phone %s, overlays %s/%s, taa %d, mfx %s/%s\n",
            layer.UTF8String,
            getenv("TOTK_IOS_DRAWABLE_H") ?: "default",
            getenv("TOTK_RENDER_RES") ?: "default",
            getenv("DM_PRESENT_HZ") ?: "-", getenv("TOTK_PHONE_FPS") ?: "-",
            getenv("TOTK_FPS_OVERLAY") ?: "1", getenv("TOTK_SHADER_OVERLAY") ?: "1",
            (int)[d boolForKey:@"TOTK_TAA"],
            getenv("TOTK_MFX_UPSCALE") ?: "1", getenv("TOTK_MFX_OUTPUT") ?: "0");
#endif
}

@interface TOTKApp : UIResponder <UIApplicationDelegate> @end
@implementation TOTKApp
- (UISceneConfiguration *)application:(UIApplication *)application configurationForConnectingSceneSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    (void)application; (void)options;
    UISceneConfiguration *c = [[UISceneConfiguration alloc] initWithName:@"Default" sessionRole:session.role];
    c.delegateClass = TOTKSceneDelegate.class; return c;
}
- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)options {
    (void)options;
    // Controller input does not reset the idle timer; auto-lock would suspend the game mid-play or mid shader import.
    application.idleTimerDisabled = YES;
    audio_observe();
#ifdef GAME_INBOX_ID   /* the day's report of active players (mng_active.h; off in the Settings app's pane) */
    mng_active_start(@GAME_INBOX_ID, mng_active_version());
#elif defined(GAME_ACNH)
    mng_active_start(@"acnh", mng_active_version());
#elif defined(GAME_ODYSSEY)
    mng_active_start(@"odyssey", mng_active_version());
#elif defined(GAME_PLA)
    mng_active_start(@"pla", mng_active_version());    /* the id of its Mac app (games/pla/app/launcher.m) */
#else
    mng_active_start(@"totk", mng_active_version());
#endif
    /* The Mac launcher passes the preferred language as TOTK_LOCALE (PR #97); "zh-Hans-CN" maps to zh-Hans in services.c. */
    NSString *preferred = NSLocale.preferredLanguages.firstObject;
    if (preferred.length) setenv("TOTK_LOCALE", preferred.UTF8String, 1);
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory,NSUserDomainMask,YES).firstObject;
    NSString *res = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"GameData"];
    for (NSString *name in @[@"save", @"temp", @"shader-cache", @"game-slot"]) [fm createDirectoryAtPath:[docs stringByAppendingPathComponent:name] withIntermediateDirectories:YES attributes:nil error:nil];
    /* The log is written only with debug on: the Settings app (Settings.bundle › TOTK_DEBUG_LOG) or TOTK_DEBUG_LOG=1 from
       devicectl (it wins over the setting). Off, stderr goes to /dev/null fully buffered, so nothing reaches the phone's
       storage (a line per write had stalled the game in bursts), and an old log.txt is removed. */
    NSString *log = [docs stringByAppendingPathComponent:@"log.txt"];
    const char *debugEnv = getenv("TOTK_DEBUG_LOG");
    BOOL debugLog = debugEnv ? (*debugEnv && strcmp(debugEnv,"0")) : [NSUserDefaults.standardUserDefaults boolForKey:@"TOTK_DEBUG_LOG"];
    if (debugLog) { if (freopen(log.fileSystemRepresentation,"w",stderr)) setvbuf(stderr,NULL,_IOLBF,0); setenv("TOTK_UW_CATALOG","1",0); }
    else { [fm removeItemAtPath:log error:nil]; if (freopen("/dev/null","w",stderr)) setvbuf(stderr,NULL,_IOFBF,1<<16); }
    outputResolutionFromEnvironment=getenv("TOTK_OUTPUT_RES")!=NULL;
    apply_settings();
    setenv("TOTK_ROMFS",[res stringByAppendingPathComponent:@"romfs"].fileSystemRepresentation,1);
    setenv("TOTK_GAME_DATA",[res stringByAppendingPathComponent:@"game-data"].fileSystemRepresentation,1);   // runtime/game_data.h
    /* The 17 GB image may live in Documents/GameData instead of the app (romfs.bin or romfs.bin.000, ...; ios/tools/
       install_device.py --game-data puts it there): a new build then installs without it, and reinstalling keeps it.
       Excluded from iCloud backups. The runtime still hashes it once against the build's pin (TOTK_ROMFS_PROOF_DIR). */
    g_no_game_data = game_data_ready(docs, res);   // the game data and the shaders, or what is missing (and waited for)
    if (g_no_game_data) fprintf(stderr, "[totk] not ready to start: %s\n", g_no_game_data.UTF8String);
    NSString *seedDir = g_seed_dir ?: [res stringByAppendingPathComponent:@"shader-seed"];   // set again once ready
#if TARGET_OS_VISION
    setenv("TOTK_OPERATION_MODE","docked",1);
    setenv("TOTK_IOS_DRAWABLE_H","1080",0);
    setenv("TOTK_RENDER_RES","1600x900",0);   // avoid the iPhone's default 960x540 in 1.4.3
    setenv("TOTK_MFX_UPSCALE","0",0);
    setenv("TOTK_FPS_OVERLAY","0",0);
#else
    /* The picture and frame rate are applied when the game starts (apply_display_settings), after the start screen. */
#endif
    // Game language: the Settings app (Settings.bundle › TOTK_LANG) stores the choice in our defaults; empty means the
    // system language, which is what the runtime already follows. iOS 27 does not honour Info.plist LSEnvironment, so
    // the value must be applied here. overwrite=0 keeps devicectl --environment-variables winning when testing from the Mac.
    NSString *lang = [NSUserDefaults.standardUserDefaults stringForKey:@"TOTK_LANG"];
    if (lang.length>0&&lang.length<8) setenv("TOTK_LANG",lang.UTF8String,0);
    setenv("TOTK_ROMFS_PATCHES",[res stringByAppendingPathComponent:@"romfs-patches"].fileSystemRepresentation,1);
    setenv("TOTK_ROMFS_PATCHES_OUT",[res stringByAppendingPathComponent:@"romfs-patches-out"].fileSystemRepresentation,1);
    setenv("TOTK_SHARED_FONTS",[res stringByAppendingPathComponent:@"shared-fonts"].fileSystemRepresentation,1);
    NSString *aoc = [res stringByAppendingPathComponent:@"aoc"];   // Breath of the Wild's add-on content packs (build_ipa.py; runtime/aoc_romfs.c)
    if ([fm fileExistsAtPath:aoc]) setenv("TOTK_AOC",aoc.fileSystemRepresentation,1);
    setenv("TOTK_SHADER_SEED_DIR",seedDir.fileSystemRepresentation,1);
    /* One folder per translation chain, as on the Mac: the runtime refuses translations of another chain, and the seed
       import keeps files that are already there. Builds before the v5 chain (2026-10-20) kept them directly in
       shader-cache; those, and other chains' folders, are only cache and are removed in the background. */
    NSString *cacheRoot = [docs stringByAppendingPathComponent:@"shader-cache"], *chainDir = @"rt-" DMSH_CHAIN;
    NSString *cache = [cacheRoot stringByAppendingPathComponent:chainDir];
    /* Test launches (devicectl --environment-variables '{"TOTK_SHADER_CACHE":"cache-test/1"}') can name another folder
       in Documents, e.g. an empty one to time a first start; it lies outside shader-cache, so the cleanup leaves it. */
    const char *testCache = getenv("TOTK_SHADER_CACHE");
    if (testCache && *testCache && !strstr(testCache, "..")) cache = [docs stringByAppendingPathComponent:@(testCache)];
    [fm createDirectoryAtPath:cache withIntermediateDirectories:YES attributes:nil error:nil];
    setenv("TOTK_SHADER_CACHE",cache.fileSystemRepresentation,1);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        NSFileManager *files = [NSFileManager new]; NSUInteger removed = 0;
        for (NSString *name in [files contentsOfDirectoryAtPath:cacheRoot error:nil] ?: @[]) {
            if ([name isEqualToString:chainDir]) continue;
            if ([files removeItemAtPath:[cacheRoot stringByAppendingPathComponent:name] error:nil]) removed++;
        }
        if (removed) fprintf(stderr,"[shader-cache] removed %lu entries of earlier translation chains\n",(unsigned long)removed);
    });
    // Shaders the shared list lacks (totk_shader_contrib.h), in the Files app for players who want to send them; only the Mac asks.
    // What this app's seed and warm lists (beside the seed: DM_NVN_SHMAP) serve leaves it first, so the Mac sends only the rest.
#if defined(GAME_ACNH) || defined(GAME_PLA) || defined(GAME_MK8DX) || defined(GAME_RDR) || defined(GAME_AOCX)   // the rows the device lacks stay in Documents, as on its Mac (no inbox)
    NSString *contrib = [docs stringByAppendingPathComponent:@"shader-list-contribution.txt"];
    setenv("TOTK_SHADER_CONTRIB",contrib.fileSystemRepresentation,1);
#else
    NSString *contrib = totk_inbox_claim([docs stringByAppendingPathComponent:@"shader-list-contribution.txt"]);   // this game's file only
    g_contrib = contrib;
#ifndef GAME_ODYSSEY   /* its contribution header has no prune (it only trims rows the seed serves) */
    if (!g_no_game_data) totk_contrib_prune(contrib, seedDir, seedDir);   // else once the shaders are there (waitForGameData)
#endif
    setenv("TOTK_SHADER_CONTRIB",contrib.fileSystemRepresentation,1);
    contrib_settings_sync(contrib);
    totk_inbox_start(contrib, @"ios");   // the player chose "Contribute shaders" (offerShaderUpload): sent while playing
    // The Settings switch turned while the game runs (the app comes back from Settings): on starts, off stops the sending.
    [NSNotificationCenter.defaultCenter addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:nil
        usingBlock:^(NSNotification *n) { (void)n; contrib_settings_sync(contrib); totk_inbox_start(contrib, @"ios"); }];
#endif
    // ... with the game and version it came from, so the file names them
    setenv("TOTK_CONTRIB_GAME",GAME_FOLDER " " TOTK_GAME_VERSION,1);
    setenv("DM_NVN_SHMAP",[seedDir stringByAppendingPathComponent:@"shader_map.tsv"].fileSystemRepresentation,1);
    setenv("DM_MSL_DIR",seedDir.fileSystemRepresentation,1);
    NSString *font = [res stringByAppendingPathComponent:@"font"]; setenv("TOTK_FONT_DIR",font.fileSystemRepresentation,1);
    // Same player environment as the Mac launcher (app/launcher.m); the bundle is read-only, so state goes to Documents.
    setenv("TOTK_PROFILE_DIR",[docs stringByAppendingPathComponent:@"save"].fileSystemRepresentation,1);
    // the button map and the controller type (controls.txt, controller-type.txt beside it: shared/runtime/gamepad_core.h,
    // gamepad_settings.h), as the Mac launcher sets it (app/launcher.m); without it both were ignored (issue #2459)
    setenv("TOTK_CONTROLS",[docs stringByAppendingPathComponent:@"controls.txt"].fileSystemRepresentation,0);
    setenv("TOTK_GAME_SLOT_DIR",[docs stringByAppendingPathComponent:@"game-slot"].fileSystemRepresentation,1);
    setenv("TOTK_ROMFS_PROOF_DIR",docs.fileSystemRepresentation,1);   // hash the 17 GB RomFS once, not on every launch
    for (NSString *name in @[@"TOTK_GPU_ALLOW_SUBMIT",@"TOTK_GPU_WIDEN",@"TOTK_GPU_BLOCKRT",@"TOTK_GPU_MIDCLEAR"]) setenv(name.UTF8String,"1",1);
    setenv("TOTK_SLOT_OWNER","user",0); setenv("TOTK_SLOT_PURPOSE","player",0);
    /* Settings › Controller rumble / Controller gyro: the runtime reads TOTK_RUMBLE / TOTK_GYRO (runtime/feedback_settings.h,
       on unless "0"); a switch the player turned off is passed on, an explicit devicectl variable still wins (after PR #432). */
    for (NSString *key in @[@"TOTK_RUMBLE", @"TOTK_GYRO"]) {
        id saved = [NSUserDefaults.standardUserDefaults objectForKey:key];
        if (saved && ![saved boolValue]) setenv(key.UTF8String, "0", 0);
    }
    /* Settings › Use a hardware keyboard (on by default) and Keep touch with a keyboard (off by default): gamepad.m and
       touch_pad.m read TOTK_KEYBOARD ("0" off) and TOTK_TOUCH_WITH_KEYBOARD ("1" on) (after PR #431). */
    id keyboard = [NSUserDefaults.standardUserDefaults objectForKey:@"TOTK_KEYBOARD"];
    if (keyboard && ![keyboard boolValue]) setenv("TOTK_KEYBOARD", "0", 0);
    if ([NSUserDefaults.standardUserDefaults boolForKey:@"TOTK_TOUCH_WITH_KEYBOARD"]) setenv("TOTK_TOUCH_WITH_KEYBOARD", "1", 0);
#ifdef GAME_ACNH
    /* Animal Crossing's own (scripts/acnh_app_launcher.c, the Mac app's): its saves stay in Documents/profile (the folder
       its first iPhone builds used), its add-ons, the 60 FPS mod's files (frame_rate.c; the frame rate itself comes with
       the picture, apply_display_settings), no RomFS overlay unless that mod's, and its NVN settings. */
    NSString *profile = [docs stringByAppendingPathComponent:@"profile"];
    [fm createDirectoryAtPath:profile withIntermediateDirectories:YES attributes:nil error:nil];
    setenv("TOTK_PROFILE_DIR", profile.fileSystemRepresentation, 1);
    setenv("ACNH_DLC_DIR", [res stringByAppendingPathComponent:@"dlc"].fileSystemRepresentation, 1);
    NSString *fps60 = [res stringByAppendingPathComponent:@"fps60"];
    if ([fm fileExistsAtPath:[fps60 stringByAppendingPathComponent:@"manifest.json"]]) setenv("ACNH_FPS_ASSETS", fps60.fileSystemRepresentation, 1);
    unsetenv("ACNH_FPS120_ASSETS");   // the display link runs at 60 Hz
    setenv("TOTK_ROMFS_PATCHES", "0", 1); setenv("TOTK_ROMFS_MODS", "0", 1);
    setenv("DM_PRESERVE_INVARIANCE", "1", 1);
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 1);
    setenv("TOTK_UNCAPPED", "0", 1);
    setenv("TOTK_MOVIE_PACE", "0", 1);
    setenv("TOTK_SHADER_ASYNC", "0", 0);
#endif
#ifdef GAME_ODYSSEY
    /* Super Mario Odyssey's own (scripts/odyssey_app_launcher.c, the Mac app's): no render-size overlay (its docked size
       is a code patch the phone cannot make), the version it was built from, its freeze watchdog and graphics file. */
    setenv("TOTK_ROMFS_PATCHES", "0", 1);
    setenv("ODYSSEY_GAME_VERSION", "1.3.0", 0);
    setenv("ODYSSEY_FREEZE_WATCHDOG", "15", 0);
    setenv("ODYSSEY_GFX_SETTINGS", [docs stringByAppendingPathComponent:@"graphics.txt"].fileSystemRepresentation, 0);
#endif
#ifdef GAME_PLA
    /* Pokémon Legends: Arceus's own (games/pla/app/launcher.m, the Mac app's): the game's own 30 fps step (its 60 fps track
       runs the game too fast and rewrites code), none of the Mac's exefs patches or RomFS mods, the HUD drawn on the game
       picture, and the one plain TrueType font it hands the game for every shared-font type (runtime/shared_font.c: the Mac
       reads macOS's Arial Unicode; the app carries the same file, games/pla/ios/tools/build_ipa.py). Its saves stay in
       Documents/save. */
    setenv("PLA_REALTIME", "0", 1); unsetenv("PLA_PATCHES");
    setenv("TOTK_ROMFS_PATCHES", "0", 1); setenv("TOTK_ROMFS_MODS", "0", 1);
    setenv("PLA_HUD_RENDER", "1", 0);
    NSString *plaFont = [res stringByAppendingPathComponent:@"shared-fonts/stand-in.ttf"];
    if ([fm fileExistsAtPath:plaFont]) setenv("PLA_SHARED_FONT_TTF", plaFont.fileSystemRepresentation, 0);
#endif
#ifdef GAME_MK8DX
    /* Mario Kart 8 Deluxe's own (games/mk8dx/README.md, the Mac host's run): no RomFS overlay or mods (its picture is the
       game's own 1920x1080), the Mii parts of the player's firmware (runtime/mii_model.c; the game cannot run without
       them) and the Booster Course Pass's files (runtime/fs_host.c), both carried in GameData by
       games/mk8dx/ios/tools/build_ipa.py. Its saves stay in Documents/save (the device save in save/device). Its active
       players' id is GAME_INBOX_ID, "mk8dx" (its runtime/game_version.h). */
    setenv("TOTK_ROMFS_PATCHES", "0", 1); setenv("TOTK_ROMFS_MODS", "0", 1);
    setenv("TOTK_MII_MODEL", [res stringByAppendingPathComponent:@"mii-model"].fileSystemRepresentation, 1);
    setenv("TOTK_AOC_DIR", [res stringByAppendingPathComponent:@"aoc"].fileSystemRepresentation, 1);
#endif
#ifdef GAME_RDR
    /* Red Dead Redemption's own (games/rdr/README.md, the Mac host's run): no RomFS overlay or mods (its picture is the
       game's own 1920x1080 layer). It needs nothing else in GameData: main decodes its Bink movies itself, it asks for no
       system font and has no add-on content. Its saves stay in Documents/save (PREBOOT.SAV keeps the agreements). Its
       active players' id is GAME_INBOX_ID, "rdr" (its runtime/game_version.h). */
    setenv("TOTK_ROMFS_PATCHES", "0", 1); setenv("TOTK_ROMFS_MODS", "0", 1);
#endif
#ifdef GAME_AOCX
    /* Hyrule Warriors: Age of Calamity's own (games/aocx/README.md, the Mac host's run): no RomFS overlay or mods (its
       picture is the game's own 1920x1080 layer) and the add-on content's files (runtime/fs_host.c), carried in GameData by
       games/aocx/ios/tools/build_ipa.py. It draws with its own fonts (no system font) and its VP9 movies are decoded by
       the host (libvpx, runtime/movie_host.c). Its saves stay in Documents/save. Its active players' id is GAME_INBOX_ID,
       "aocx" (its runtime/game_version.h). */
    setenv("TOTK_ROMFS_PATCHES", "0", 1); setenv("TOTK_ROMFS_MODS", "0", 1);
    setenv("TOTK_AOC_DIR", [res stringByAppendingPathComponent:@"aoc"].fileSystemRepresentation, 1);
#endif
#if SHELL_PORT
    NSString *macShaders = [res stringByAppendingPathComponent:@"shader-cache"];
    if ([fm fileExistsAtPath:macShaders]) { g_mac_shaders = macShaders; g_shader_cache = cache; }
#endif
    unsetenv("TOTK_AUTOLOAD");
    chdir(docs.fileSystemRepresentation);
    const char *probe = getenv("TOTK_IOS_PROBE");
    if (probe && strncmp(probe, "probe", 5)) { mng_abort("exit-ios-probe", "an invalid TOTK_IOS_PROBE: %s", probe); }
    host_argv[0] = strdup("TOTK"); host_argv[1] = strdup(res.fileSystemRepresentation); host_argv[2] = strdup(probe ? probe : "boot");
    return YES;   // the window is made when the window scene connects (TOTKSceneDelegate)
}
@end

int main(int argc, char **argv) { @autoreleasepool { return UIApplicationMain(argc, argv, nil, NSStringFromClass(TOTKApp.class)); } }
