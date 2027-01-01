// The launcher inside the packaged app. It is part of the game binary, which build_app.py places as Contents/MacOS/TOTK
// (and, for tools, as Contents/Resources/totk/build/totk-native): started from Contents/MacOS, runtime/loader.c main runs
// runtime_app_launch first and then boots the game in the same process. One process on purpose: an app that execs another
// binary after it started is left out of the Cmd+Tab switcher (macOS 27; the Dock still shows it).
// Everything the game writes goes to the player's own folders:
//   ~/Library/Application Support/MacNativeGames/TOTK/   profile (account, saves), shader cache, game slot, RomFS proof (BotW/ for Breath of the Wild)
//   ~/Library/Logs/MacNativeGames/totk.log             this run, only with the debug log on (totk.previous.log: the one before; botw.log for Breath of the Wild)
// If the game is already running, the launcher only brings it to the front.
#import <AppKit/AppKit.h>
#import <AVFAudio/AVFAudio.h>
#import <GameController/GameController.h>
#include <IOKit/hid/IOHIDManager.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../third_party/d2r_gfx/gfx/nvn/dmsh_chain.h"
#include "../runtime/game_version.h"
#include "../runtime/controller_map.h"
#include "../runtime/runtime.h"
#include "../third_party/d2r_gfx/gfx/nvn/include/totk_ui_lang.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_shader_contrib.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_contrib_upload.h"

/* The microphone (runtime/audio_input.h; Ocarina of Time's "Ocarina Mic Input", user 2026-11-20 "只做 mac"): on when the
   settings panel's switch wrote "1" to microphone.txt (or OOT_MIC=1). macOS asks for permission here, the first time it is
   on, before the game starts and never during play; refused, the game starts without it (nothing is listed). */
static void microphone_setting(NSString *data) {
    if (!getenv("OOT_MIC")) {
        NSString *word = [[NSString stringWithContentsOfFile:[data stringByAppendingPathComponent:@"microphone.txt"] encoding:NSUTF8StringEncoding error:nil]
                          stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if ([word isEqualToString:@"1"]) setenv("OOT_MIC", "1", 1);
    }
    const char *on = getenv("OOT_MIC");
    if (!on || strcmp(on, "1") || getenv("OOT_MIC_FILE")) return;   // the test feed needs no permission
    AVAudioApplication *audio = AVAudioApplication.sharedInstance;
    if (audio.recordPermission != AVAudioApplicationRecordPermissionUndetermined) {
        if (audio.recordPermission != AVAudioApplicationRecordPermissionGranted) fprintf(stderr, "[ns2-audio] audio input: the microphone is on, but macOS access is refused (System Settings > Privacy & Security > Microphone)\n");
        return;
    }
    __block int answered = 0;
    [NSApplication sharedApplication]; [NSApp activateIgnoringOtherApps:YES];
    [AVAudioApplication requestRecordPermissionWithCompletionHandler:^(BOOL granted) {
        fprintf(stderr, "[ns2-audio] audio input: macOS access %s\n", granted ? "granted" : "refused");
        answered = 1;
    }];
    for (NSDate *until = [NSDate dateWithTimeIntervalSinceNow:120]; !answered && until.timeIntervalSinceNow > 0;)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
}

static void show_error(NSString *detail) {
    NSAlert *alert = [NSAlert new];
    alert.messageText = @"The game could not start";
    alert.informativeText = detail;
    [alert runModal];
}

/* Whether a game controller is connected: a HID joystick / gamepad (DualSense, Pro Controller, Xbox over Bluetooth),
   or one the GameController framework adopts (Xbox over USB), which it reports a moment after the first run loop turns. */
static BOOL controller_connected(void) {
    IOHIDManagerRef hid = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    NSMutableArray *matching = [NSMutableArray array];
    for (NSNumber *usage in @[@(kHIDUsage_GD_Joystick), @(kHIDUsage_GD_GamePad), @(kHIDUsage_GD_MultiAxisController)])
        [matching addObject:@{@kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: usage}];
    IOHIDManagerSetDeviceMatchingMultiple(hid, (__bridge CFArrayRef)matching);
    CFSetRef devices = IOHIDManagerCopyDevices(hid);
    BOOL found = devices && CFSetGetCount(devices) > 0;
    if (devices) CFRelease(devices);
    CFRelease(hid);
    for (int i = 0; !found && i < 10; i++) {
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad) found = YES;
        if (!found) [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    }
    return found;
}

static NSDictionary<NSString *, NSString *> *kv_read(NSString *path) {
    NSMutableDictionary *out = [NSMutableDictionary dictionary];
    NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    for (NSString *line in [text componentsSeparatedByString:@"\n"]) {
        NSRange eq = [line rangeOfString:@"="];
        if (eq.location == NSNotFound) continue;
        NSString *key = [line substringToIndex:eq.location];
        if (!out[key]) out[key] = [line substringFromIndex:eq.location + 1];
    }
    return out;
}

static uint64_t pid_start(pid_t pid) {   // 0 if gone or a zombie; with the pid it names one process exactly
    struct proc_bsdinfo bi;
    if (pid <= 0 || proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bi, sizeof bi) != (int)sizeof bi || bi.pbi_status == SZOMB) return 0;
    return bi.pbi_start_tvsec;
}

/* The game slot (runtime/game_slot.c): the running game holds an exclusive lock on <slot>/lock and names itself in
   <slot>/holder. Returns the running game's pid, or 0. */
static pid_t running_game(NSString *slot) {
    int fd = open([slot stringByAppendingPathComponent:@"lock"].fileSystemRepresentation, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    int held = flock(fd, LOCK_EX | LOCK_NB) != 0;
    close(fd);
    if (!held) return 0;
    NSDictionary *h = kv_read([slot stringByAppendingPathComponent:@"holder"]);
    /* A player launch must reach runtime/game_slot.c to preempt an agent's
       test. Only an existing player game (or another test for a test request)
       is brought forward here. */
    const char *requestOwner = getenv("TOTK_SLOT_OWNER");
    if (![h[@"owner"] isEqualToString:@"user"] &&
        (!requestOwner || !*requestOwner || !strcmp(requestOwner, "user"))) return 0;
    pid_t pid = [h[@"game_pid"] intValue];
    return pid > 0 && pid_start(pid) == (uint64_t)[h[@"game_start"] longLongValue] ? pid : 0;
}

static void note(NSString *text) {
    NSAlert *alert = [NSAlert new];
    alert.messageText = text;
    [alert runModal];
}

/* Saves sync (runtime/cloud_save.m): a start with no sync folder offers to choose one, before the game reads its save, so
   it syncs from this start. "Not now" asks again at the next start; "Don't ask again" (or Stop Syncing in the app menu,
   runtime/frontend.m) never. Returns the folder chosen now, or nil. */
static NSString *cloud_folder_offer(NSUserDefaults *sync) {
    if ([sync boolForKey:@"TOTK_CLOUD_SAVE_ASKED"]) return nil;
    [NSApplication sharedApplication]; [NSApp activateIgnoringOtherApps:YES];
    NSAlert *alert = [NSAlert new];
    alert.messageText = @(TOTK_UI("要和其他设备同步存档吗？", "Sync saves with your other devices?"));
    alert.informativeText = @(TOTK_UI("选择一个每台设备都能看到的文件夹，例如 iCloud 云盘里的文件夹（也可以是和另一个 Apple ID 共享的文件夹）。存档仍保存在这台 Mac 上，只把副本放进这个文件夹，其他设备在那里接续。以后也可以在应用菜单 › 存档同步里更改。",
                                      "Choose a folder every device can see, such as a folder in iCloud Drive (one shared with another Apple ID works too). Saves stay on this Mac; a copy goes to the folder, and your other devices carry on from there. You can change it later in the app menu › Save Sync."));
    [alert addButtonWithTitle:@(TOTK_UI("选择文件夹…", "Choose Folder…"))];
    [alert addButtonWithTitle:@(TOTK_UI("以后再说", "Not Now"))];
    [alert addButtonWithTitle:@(TOTK_UI("不要再问", "Don't Ask Again"))];
    NSModalResponse choice = [alert runModal];
    if (choice == NSAlertThirdButtonReturn) [sync setBool:YES forKey:@"TOTK_CLOUD_SAVE_ASKED"];
    if (choice != NSAlertFirstButtonReturn) return nil;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = NO; panel.canChooseDirectories = YES; panel.canCreateDirectories = YES; panel.allowsMultipleSelection = NO;
    panel.message = @(TOTK_UI("选择每台设备都能看到的文件夹（例如 iCloud 云盘里共享的文件夹）。", "Choose a folder every device can see (e.g. a shared folder in iCloud Drive)."));
    panel.prompt = @(TOTK_UI("选择", "Choose"));
    panel.directoryURL = [NSURL fileURLWithPath:[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Mobile Documents/com~apple~CloudDocs"] isDirectory:YES];
    if ([panel runModal] != NSModalResponseOK || !panel.URL) return nil;   // cancelled: asked again at the next start
    [sync setObject:panel.URL.path forKey:@"TOTK_CLOUD_SAVE_FOLDER"];
    return panel.URL.path;
}

/* The one question about the shader contribution (totk_contrib_upload.h, the same as Tears of the Kingdom's), before the
   game starts, at the first start where the player has not chosen yet (no row threshold, user 2026-11-10). */
static void contrib_ask(NSString *path) {
    NSUInteger rows = totk_inbox_should_ask(path);
    if (!rows) return;
    [NSApplication sharedApplication]; [NSApp activateIgnoringOtherApps:YES];
    NSAlert *alert = [NSAlert new];
    alert.messageText = totk_inbox_prompt_title();
    alert.informativeText = totk_inbox_prompt_text();
    for (NSString *answer in totk_inbox_prompt_answers()) [alert addButtonWithTitle:answer];
    NSModalResponse choice = [alert runModal];
    totk_inbox_answer(path, choice == NSAlertFirstButtonReturn ? TOTK_INBOX_AUTO : TOTK_INBOX_NEVER);
}

/* 诊断模式: MNG Launcher's card switch (user 2026-11-16: "诊断模式 也改成 CheckBox， 正常启动 可以带上 诊断模式") writes "on"
   into diagnostics.txt in the data folder, next to controls.txt (tools/builder_jobs/memory_saver.py SWITCHES); no file
   or any other word is off. Read at every start, so it counts from the next one. */
static BOOL diagnostics_switch(NSString *data) {
    NSString *word = [NSString stringWithContentsOfFile:[data stringByAppendingPathComponent:@"diagnostics.txt"] encoding:NSUTF8StringEncoding error:nil];
    return [[word stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] isEqualToString:@"on"];
}

/* Every switch of a debug session (keep/tools/oot-debug/play.sh: the game log, long-frame detail, wait statistics, the
   per-pipeline log, the per-frame record), for a quick App (the test build, user 2026-11-15: "去掉诊断模式 快速启动 默认带诊断")
   and for any App while 诊断模式 is on (diagnostics_switch). A choice already in the environment is kept (a test start
   names its own record). The per-frame record goes to a run folder of this start; the newest DIAG_RUNS stay. A full App
   with the switch off starts with none of them (the player's: user 2026-11-13). tests/test_oot_quick_start.py
   QuickStartCarriesDiagnostics. */
static void start_diagnostics(NSString *home, const char *why) {
    enum { DIAG_RUNS = 5 };
    NSString *runs = [home stringByAppendingPathComponent:@"Library/Logs/MacNativeGames/diagnostics"];
    NSDateFormatter *stamp = [NSDateFormatter new]; stamp.dateFormat = @"yyyyMMdd-HHmmss";
    stamp.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    NSString *run = [runs stringByAppendingPathComponent:[@"oot-" stringByAppendingString:[stamp stringFromDate:NSDate.date]]];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray<NSString *> *earlier = [[[fm contentsOfDirectoryAtPath:runs error:nil] ?: @[]
        filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"SELF BEGINSWITH 'oot-'"]] sortedArrayUsingSelector:@selector(compare:)];
    for (NSUInteger i = 0; i + DIAG_RUNS <= earlier.count; i++)   // with this one, DIAG_RUNS are left
        [fm removeItemAtPath:[runs stringByAppendingPathComponent:earlier[i]] error:nil];
    BOOL made = [fm createDirectoryAtPath:run withIntermediateDirectories:YES attributes:nil error:nil];
    setenv("TOTK_DEBUG_LOG", "1", 0);
    setenv("TOTK_LONGFRAME_DETAIL", "1", 0);
    setenv("TOTK_SVC_STATS", "1", 0);
    setenv("TOTK_SURVEY_SHADER_LOG", "1", 0);
    if (made) setenv("DM_NVN_TSV", [run stringByAppendingPathComponent:@"frames.tsv"].fileSystemRepresentation, 0);
    setenv("DM_NVN_UPTIME", "2", 0);
    /* every event on the terrain tile normal maps (260x260 RG8: upload, GPU render, write-back; nvn_mtl.m tilelog_match),
       so a ground that turns to crossed streaks in play is traced in that very game: 2026-12-02 one was left empty in
       the GPU until a reload (user: "这个调试 设置成默认 我以后玩游戏 自动打开") */
    setenv("DM_NVN_TILELOG", "260x260", 0);
    /* the window server's view of the game's menus and full screens (shared/runtime/window_diag.h): 2026-12-08 the
       settings panel's drop-down menus were made but not shown and the first full screen stayed black until a full
       screen round trip (user: "加上下拉问题的日志 以后遇到 可以看看 默认加入 debug模式里") */
    setenv("TOTK_WINDOW_DIAG", "1", 0);
    fprintf(stderr, "[launcher] %s: diagnostics on (game log, long frames, per-frame record in %s)\n", why,
            getenv("DM_NVN_TSV") ?: "nowhere: the run folder could not be made");
}

/* The contribution file: in the project folder the app was built from, <clone>/shader-list-contribution/shader-list-contribution.txt
   (MNGContributionFolder in Info.plist, build_app.py), where players look and where the iPhone / iPad copies go too; the
   data folder when that folder is gone (user 2026-10-22: nobody found the file in ~/Library). The file that was in the data
   folder moves there once, with its reminder state. */
static NSString *contrib_file(NSString *data) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *old = [data stringByAppendingPathComponent:@"shader-list-contribution.txt"];
    NSString *folder = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MNGContributionFolder"];
    if (![folder isKindOfClass:NSString.class] || !folder.length || ![fm fileExistsAtPath:folder.stringByDeletingLastPathComponent]) return old;
    if (![fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil]) return old;
    // the Mac's file (an iPhone / iPad contributes its own, totk_contrib_upload.h): the rows are the same
    // for every platform. Each game has a list of its own and so a file of its own in the folder: Tears of the Kingdom's
    // without a suffix, Breath of the Wild's -botw, every other game's -<TOTK_GAME_DIR>.
    // Ocarina of Time's used to be -botw's (user 2026-11-10: "要统一")
    NSString *mine = [folder stringByAppendingPathComponent:!strcmp(GAME_FOLDER, "TOTK") ? @"shader-list-contribution.txt"
                      : !strcmp(GAME_FOLDER, "BotW") ? @"shader-list-contribution-botw.txt"
                      : [NSString stringWithFormat:@"shader-list-contribution-%s.txt", TOTK_GAME_DIR]];
    if (![fm fileExistsAtPath:mine] && [fm fileExistsAtPath:old]) {
        [fm moveItemAtPath:old toPath:mine error:nil];
        NSString *state = [old stringByAppendingString:@".reminded"];   // where the state was kept before (totk_contrib_state)
        if ([fm fileExistsAtPath:state]) [fm moveItemAtPath:state toPath:totk_contrib_state(mine) error:nil];
    }
    totk_inbox_carry_choice(old, mine);   // and the answer to the one question, when this folder has none
    return mine;
}

static BOOL make_dir(NSString *path) {
    return [NSFileManager.defaultManager createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:nil];
}

static BOOL path_is_inside_bundle(const char *path, const char *bundle) {
    size_t len = strlen(bundle);
    return !strncmp(path, bundle, len) && (!path[len] || path[len] == '/');
}

static BOOL prepare_external_save(BOOL *active, NSString **errorOut) {
    *active = NO;
    const char *raw = getenv("DM_SAVE");
    if (!raw || !*raw) return YES;
    if (raw[0] != '/') {
        if (errorOut) *errorOut = @"DM_SAVE must be an absolute directory path.";
        return NO;
    }
    char normalized[1024];
    if (snprintf(normalized, sizeof normalized, "%s", raw) >= 1016) {
        if (errorOut) *errorOut = @"DM_SAVE path is too long.";
        return NO;
    }
    size_t len = strlen(normalized);
    while (len > 1 && normalized[len - 1] == '/') normalized[--len] = 0;
    for (const char *p = normalized + 1; *p;) {
        const char *slash = strchr(p, '/');
        size_t seg = slash ? (size_t)(slash - p) : strlen(p);
        if (seg == 2 && p[0] == '.' && p[1] == '.') {
            if (errorOut) *errorOut = @"DM_SAVE must not contain '..' path segments.";
            return NO;
        }
        p = slash ? slash + 1 : p + seg;
    }
    char bundleResolved[PATH_MAX];
    const char *bundlePath = NSBundle.mainBundle.bundlePath.fileSystemRepresentation;
    const char *bundle = (bundlePath && realpath(bundlePath, bundleResolved)) ? bundleResolved : bundlePath;
    if (bundle && path_is_inside_bundle(normalized, bundle)) {
        if (errorOut) *errorOut = @"DM_SAVE must be outside the app bundle.";
        return NO;
    }
    char probe[1024], resolved[PATH_MAX];
    memcpy(probe, normalized, len + 1);
    for (;;) {
        if (realpath(probe, resolved)) {
            if (bundle && path_is_inside_bundle(resolved, bundle)) {
                if (errorOut) *errorOut = @"DM_SAVE must be outside the app bundle.";
                return NO;
            }
            break;
        }
        char *slash = strrchr(probe, '/');
        if (!slash || slash == probe) break;
        *slash = 0;
    }
    setenv("DM_SAVE", normalized, 1);
    *active = YES;
    return YES;
}

/* build_app.py --mac-game-data library: the app carries no RomFS image. A folder holds it when its romfs.bin (in it, or in
   <folder>/<version>) has the size the build pinned (romfs-config.txt) and a romfs.sha256 beside it, if any, names the
   pinned image: the build copies to romfs.bin.partial first, so a romfs.bin of the full size is a complete copy. Its hash
   is checked by the runtime at the first start (TOTK_ROMFS_PROOF_DIR). Returns the folder of the image, or nil. */
static NSString *game_data_in(NSString *folder, unsigned long long size, NSString *sha) {
    if (!folder.length) return nil;
    for (NSString *place in @[[folder stringByAppendingPathComponent:@TOTK_GAME_DIR], folder]) {
        /* Only the size is needed (every version). Foundation also queries extended attributes, which can block on a
           large image on a removable volume before any UI (after PR #1473). */
        struct stat image;
        if (stat([place stringByAppendingPathComponent:@"romfs.bin"].fileSystemRepresentation, &image) ||
            !S_ISREG(image.st_mode) || image.st_size < 0 || (uint64_t)image.st_size != size) continue;
        NSString *mark = [NSString stringWithContentsOfFile:[place stringByAppendingPathComponent:@"romfs.sha256"] encoding:NSUTF8StringEncoding error:nil];
        mark = [mark stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if (!mark.length || [mark caseInsensitiveCompare:sha] == NSOrderedSame) return place;
    }
    return nil;
}

/* No folder holds the image (the app copied to another Mac, or its disk not connected): ask where it is, and keep the
   answer for the next starts (defaults MNGGameDataFolder.<version>). The image is read where it is, never moved or
   copied. Returns its folder, or nil to quit. */
static NSString *game_data_ask(NSArray<NSString *> *looked, unsigned long long size, NSString *sha) {
    [NSApplication sharedApplication]; [NSApp activateIgnoringOtherApps:YES];
    for (;;) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = @(TOTK_UI("游戏数据在哪里？", "Where is the game data?"));
        alert.informativeText = [NSString stringWithFormat:@(TOTK_UI("这个 App 不包含游戏数据（romfs.bin，%.1f GB），在 %@ 里没有找到。如果它在没有连接的磁盘上，请连接后点“重试”；否则请选择存放它的文件夹。游戏会在原处读取它，不会移动或复制。",
                                                                    "This app keeps its game data (romfs.bin, %.1f GB) outside the app, and it is not in %@. If it is on a disk that is not connected, connect it and choose Try Again; otherwise choose the folder it is in. The game reads it where it is, without moving or copying it.")),
                                     size / 1e9, [looked componentsJoinedByString:@(TOTK_UI("、", ", "))]];
        [alert addButtonWithTitle:@(TOTK_UI("选择文件夹…", "Choose Folder…"))];
        [alert addButtonWithTitle:@(TOTK_UI("重试", "Try Again"))];
        [alert addButtonWithTitle:@(TOTK_UI("退出", "Quit"))];
        NSModalResponse choice = [alert runModal];
        if (choice == NSAlertThirdButtonReturn) return nil;
        if (choice == NSAlertSecondButtonReturn) {
            for (NSString *folder in looked) { NSString *found = game_data_in(folder, size, sha); if (found) return found; }
            continue;
        }
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = NO; panel.canChooseDirectories = YES; panel.allowsMultipleSelection = NO;
        panel.message = @(TOTK_UI("选择存放 romfs.bin 的文件夹（或它上一层、以版本命名的文件夹所在的文件夹）。",
                                  "Choose the folder that holds romfs.bin (or the folder that holds its " TOTK_GAME_DIR " folder)."));
        panel.prompt = @(TOTK_UI("选择", "Choose"));
        if ([panel runModal] != NSModalResponseOK || !panel.URL) continue;
        NSString *found = game_data_in(panel.URL.path, size, sha);
        if (found) {
            [NSUserDefaults.standardUserDefaults setObject:found forKey:@"MNGGameDataFolder." TOTK_GAME_DIR];
            return found;
        }
        note([NSString stringWithFormat:@(TOTK_UI("%@ 里没有这个版本的 romfs.bin（应为 %llu 字节）。", "%@ holds no romfs.bin of this version (%llu bytes).")),
              panel.URL.path, size]);
    }
}

/* Returns -1 with *boot set to the arguments the game boots with (rewritten folder, "boot"), or the status to exit with. */
int runtime_app_launch(int argc, char **argv, char ***boot) {
    @autoreleasepool {
        NSString *root = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"totk"];
        NSString *binary = [root stringByAppendingPathComponent:@"rewritten/" TOTK_GAME_DIR "/main.patched.bin"];   // the game's code
        /* --check (build_app.py, once after packaging): only look that the game is there and exit. The first run of a new
           app is when macOS scans the whole bundle (minutes for 16 GB, with nothing on screen); doing it during the build
           makes the player's first start immediate. */
        if (argc > 1 && !strcmp(argv[1], "--check")) {
            int ok = access(binary.fileSystemRepresentation, R_OK) == 0;
            NSString *declared = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
            ok = ok && [declared isEqualToString:@TOTK_GAME_VERSION];
            printf("%s: game version %s\n", ok ? "ok" : "missing game files or version mismatch", TOTK_GAME_VERSION);
            return ok ? 0 : 1;
        }
        if (access(binary.fileSystemRepresentation, R_OK) != 0) {
            show_error(@"The game files are missing from this app. Build it again with build_app.py.");
            return 1;
        }
        NSString *home = NSHomeDirectory();
        NSString *data = [home stringByAppendingPathComponent:@"Library/Application Support/MacNativeGames/" GAME_FOLDER];   /* game_version.h: TOTK, BotW */
        NSString *logs = [home stringByAppendingPathComponent:@"Library/Logs/MacNativeGames"];
        /* Folders the environment already names are kept (open --env TOTK_PROFILE_DIR=... runs a test on a save copy,
           TOTK_GAME_SLOT_DIR shares one game slot with another build of the game: one game at a time on the Mac). */
        NSString *(^env_or)(const char *, NSString *) = ^NSString *(const char *name, NSString *fallback) {
            const char *v = getenv(name); return v && *v ? @(v) : fallback; };
        NSString *profile = env_or("TOTK_PROFILE_DIR", [data stringByAppendingPathComponent:@"profile"]);
        /* its own slot (was TOTK/game-slot until 2026-12-13: Tears of the Kingdom open, this one only brought it to the front;
           user: "允许 同时启动多个游戏"). Test scripts keep theirs (scripts/dev/game_slot.py, TOTK_GAME_SLOT_DIR). */
        NSString *slot = env_or("TOTK_GAME_SLOT_DIR", [data stringByAppendingPathComponent:@"game-slot"]);
        /* One cache per prepared seed, as totk_shader_rt.m totk_rt_dir names it: its translations are another translator's
           otherwise. (Until 61e7c86d the cache's variants also came before the seed's.) The pipeline archive and the
           collected list are not lost with the folder: a new one takes them over (totk_rt_carry.h, 2026-11-16). */
        NSString *cacheChain = @DMSH_CHAIN;
        NSData *seedManifest = [NSData dataWithContentsOfFile:[root stringByAppendingPathComponent:@"build/shader-seed/seed-manifest.json"]];
        NSDictionary *seedMetadata = seedManifest ? [NSJSONSerialization JSONObjectWithData:seedManifest options:0 error:nil] : nil;
        NSString *seedContext = [seedMetadata isKindOfClass:NSDictionary.class] ? seedMetadata[@"translation_context_sha256"] : nil;
        if ([seedContext isKindOfClass:NSString.class] && seedContext.length == 64 &&
            [seedContext rangeOfCharacterFromSet:[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet]].location == NSNotFound)
            cacheChain = [cacheChain stringByAppendingFormat:@"-%@", seedContext];
        NSString *cache = env_or("TOTK_SHADER_CACHE", [data stringByAppendingPathComponent:[NSString stringWithFormat:@"shader-cache/rt-%@", cacheChain]]);
        NSString *proof = env_or("TOTK_ROMFS_PROOF_DIR", data);
        if (!proof.isAbsolutePath) proof = [NSURL fileURLWithPath:proof].path;   // pinned before chdir(root) below
        if (!make_dir(data) || !make_dir(profile) || !make_dir(slot) || !make_dir(cache) || !make_dir(proof) || !make_dir(logs)) {
            show_error([NSString stringWithFormat:@"Cannot create %@.", data]);
            return 1;
        }
        pid_t running = running_game(slot);
        if (running) {
            [[NSRunningApplication runningApplicationWithProcessIdentifier:running] activateWithOptions:NSApplicationActivateAllWindows];
            return 0;
        }
#if defined(TOTK_GAME_V121) || defined(TOTK_GAME_V143)
        NSString *backup = [profile stringByAppendingFormat:@"-before-%s", TOTK_GAME_VERSION];
        NSFileManager *fm = NSFileManager.defaultManager;
        if (![fm fileExistsAtPath:backup]) {
            NSString *temporary = [backup stringByAppendingFormat:@".copy-%d", getpid()];
            NSError *error = nil;
            if (![fm copyItemAtPath:profile toPath:temporary error:&error] ||
                ![fm moveItemAtPath:temporary toPath:backup error:&error]) {
                [fm removeItemAtPath:temporary error:nil];
                show_error([@"Cannot back up saves before upgrading: " stringByAppendingString:error.localizedDescription ?: @"unknown error"]);
                return 1;
            }
        }
#endif
        BOOL hasExternalSave = NO;
        NSString *saveError = nil;
        if (!prepare_external_save(&hasExternalSave, &saveError)) {
            show_error(saveError);
            return 1;
        }
        if (chdir(root.fileSystemRepresentation) != 0) {   // the game reads its data relative to this folder
            show_error(@"Cannot open the game folder inside the app.");
            return 1;
        }
        /* The player's controller layout (runtime/controller_map.h), checked here: a bad line shows this alert instead of
           the game closing at start. */
        NSString *controls = env_or("TOTK_CONTROLS", [data stringByAppendingPathComponent:@"controls.txt"]);
        NSData *layout = [NSData dataWithContentsOfFile:controls];
        if (layout) {
            NSString *text = layout.length < 16384 ? [[NSString alloc] initWithData:layout encoding:NSUTF8StringEncoding] : nil;
            uint16_t map[CONTROLLER_BUTTONS]; uint8_t modes[CONTROLLER_BUTTONS]; controller_map_default(map, modes);
            const char *problem = layout.length < 16384 ? "not UTF-8 text" : "larger than 16 KB";
            int line = text ? controller_map_parse(text.UTF8String, map, modes, &problem) : 1;
            if (line) { show_error([NSString stringWithFormat:@"%@, line %d: %s", controls, line, problem]); return 1; }
        }
        setenv("TOTK_CONTROLS", controls.fileSystemRepresentation, 1);
        microphone_setting(data);
        /* key 3's picture mode, kept between runs (runtime/game_patches_v143.c picture_mode_save / _restore) */
        setenv("TOTK_PICTURE_MODE", env_or("TOTK_PICTURE_MODE", [data stringByAppendingPathComponent:@"picture-mode.txt"]).fileSystemRepresentation, 1);
        setenv("TOTK_PROFILE_DIR", profile.fileSystemRepresentation, 1);
        setenv("TOTK_SHADER_CACHE", cache.fileSystemRepresentation, 1);
        setenv("TOTK_GAME_SLOT_DIR", slot.fileSystemRepresentation, 1);
        setenv("TOTK_ROMFS_PROOF_DIR", proof.fileSystemRepresentation, 1);   // the app bundle stays read-only
        /* build_app.py --mac-game-data library: the app carries no RomFS image, so a new build is a few hundred MB and
           copies to another Mac without it. It is looked for in the folder chosen at an earlier start (game_data_ask), the
           folder the build put it in (Info.plist MNGGameDataFolder, e.g. on another disk), and <data>/GameData; with none
           holding it, the player is asked. An app with its own image uses that. */
        NSFileManager *files = NSFileManager.defaultManager;
        if (![files fileExistsAtPath:@"extracted/" TOTK_GAME_DIR "/romfs/romfs.bin"]) {
            NSString *pins = [NSString stringWithContentsOfFile:@"build/game-data/" TOTK_GAME_DIR "/romfs-config.txt" encoding:NSUTF8StringEncoding error:nil];
            unsigned long long size = 0; NSString *sha = @"";
            for (NSString *line in [pins componentsSeparatedByString:@"\n"]) {
                NSArray<NSString *> *kv = [line componentsSeparatedByString:@" "];
                if (kv.count != 2) continue;
                if ([kv[0] isEqualToString:@"ROMFS_IMAGE_SIZE"]) size = strtoull(kv[1].UTF8String, NULL, 10);
                if ([kv[0] isEqualToString:@"ROMFS_IMAGE_SHA256"]) sha = kv[1];
            }
            if (!size) { show_error(@"The game files are missing from this app. Build it again with build_app.py."); return 1; }
            NSMutableArray<NSString *> *places = [NSMutableArray array];
            for (id place in @[[NSUserDefaults.standardUserDefaults stringForKey:@"MNGGameDataFolder." TOTK_GAME_DIR] ?: @"",
                               [NSBundle.mainBundle objectForInfoDictionaryKey:@"MNGGameDataFolder"] ?: @"",
                               [data stringByAppendingPathComponent:@"GameData"]])
                if ([place isKindOfClass:NSString.class] && [place length] && ![places containsObject:place]) [places addObject:place];
            NSString *library = nil;
            for (NSString *place in places) if ((library = game_data_in(place, size, sha))) break;
            if (!library && !(library = game_data_ask(places, size, sha))) return 0;
            setenv("TOTK_ROMFS_DATA", library.fileSystemRepresentation, 1);   // runtime/romfs.c
        }
        setenv("TOTK_SHARED_FONTS", "extracted/firmware/shared-fonts", 1);
        /* The folder the game binary's own files are in (shader-service, shader-seed, shader-libs, pso lists: totk_shader_rt.m
           root_dir, nvn_mtl.m exe_rel), which is no longer the folder of the running executable (Contents/MacOS). */
        setenv("TOTK_NATIVE_DIR", [root stringByAppendingPathComponent:@"build"].fileSystemRepresentation, 1);
        /* Save sync (runtime/cloud_save.m): the folder the player chose in the app menu (runtime/frontend.m) or in
           cloud_folder_offer, which asks at a start that has none. TOTK_CLOUD_SAVE_DIR wins over it; 0 = off. */
        if (!hasExternalSave) {
            NSUserDefaults *sync = [[NSUserDefaults alloc] initWithSuiteName:@RUNTIME_SAVE_SYNC_DEFAULTS];
            NSString *chosen = [sync stringForKey:@"TOTK_CLOUD_SAVE_FOLDER"];
            if (!getenv("TOTK_CLOUD_SAVE_DIR") && !getenv("TOTK_CLOUD_SAVE_FOLDER") && !chosen.length) chosen = cloud_folder_offer(sync);
            if (!getenv("TOTK_CLOUD_SAVE_DIR") && chosen.length) setenv("TOTK_CLOUD_SAVE_FOLDER", chosen.fileSystemRepresentation, 0);
        }
        /* Player mods (runtime/romfs.c): <data>/mods/<version>/manifest.tsv, when present. With no controller connected at
           start, <data>/mods/<version>-keyboard takes its place when it holds a manifest (keyboard key icons in the prompts:
           scripts/make_button_icons.py --style keyboard or azerty). The fonts are read once, so it holds for the session. */
        NSString *mods = [data stringByAppendingPathComponent:@"mods/" TOTK_GAME_DIR];
        NSString *keyboardMods = [mods stringByAppendingString:@"-keyboard"];
        if (!getenv("TOTK_ROMFS_MODS") && [NSFileManager.defaultManager fileExistsAtPath:[keyboardMods stringByAppendingPathComponent:@"manifest.tsv"]] &&
            !controller_connected())
            mods = keyboardMods;
        setenv("TOTK_ROMFS_MODS", mods.fileSystemRepresentation, 0);
        /* The game's language (runtime/services.c): the app's first preferred language, which also follows a per-app
           language (defaults write org.macnativegames.totk AppleLanguages -array pt-BR). TOTK_LANG still overrides it. */
        NSString *preferred = NSLocale.preferredLanguages.firstObject;
        if (preferred) setenv("TOTK_LOCALE", preferred.UTF8String, 1);
        setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1);
        setenv("TOTK_GPU_WIDEN", "1", 1);
        setenv("TOTK_GPU_BLOCKRT", "1", 1);
        setenv("TOTK_GPU_MIDCLEAR", "1", 1);
        setenv("TOTK_SLOT_OWNER", "user", 0);
        setenv("TOTK_SLOT_PURPOSE", "player", 0);
        /* The commit the app was built from (build_app.py MNGSourceCommit): the HUD box shows it (runtime/frontend.m). */
        NSString *commit = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MNGSourceCommit"];
        if ([commit isKindOfClass:NSString.class] && commit.length) setenv("TOTK_SOURCE_COMMIT", commit.UTF8String, 1);
        /* The MNG Launcher that built or last updated the app (build_app.py MNGLauncherVersion): before the commit in the
           HUD box's build line (shared/runtime/hud_box.h hud_build_text). */
        NSString *builder = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MNGLauncherVersion"];
        if ([builder isKindOfClass:NSString.class] && builder.length) setenv("TOTK_LAUNCHER_VERSION", builder.UTF8String, 1);
        /* A quick App (games/oot/build.py shader_mode 'title', MNGShaders) contributes nothing: its warm-up lists hold only
           the title's rows, so every pipeline it met would look new and go to the inbox (2026-11-13: one session of the
           quick copy wrote 165 of the list's own pipelines and 120 of its variants), as a run without the seed would
           (totk_contrib_path). Once filled in (MNG Launcher's 补全着色器: MNGShaders 'full') it contributes again. */
        NSString *shaders = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MNGShaders"];
        BOOL quick = [shaders isKindOfClass:NSString.class] && [shaders isEqualToString:@"title"];
        setenv("TOTK_BOARD_DIR", data.fileSystemRepresentation, 0);   // the leaderboard's folder (runtime/board_upload.h); a test run keeps its own;
        //   named first: the uploads below send the board's id with the rows (totk_inbox_board_id)
        /* An App with every shader (MNGShaders 'full') loads the libraries of a program's shaders when the game sets them,
           on background threads (nvn_mtl.m mtl_prog_prefetch), not one after another in the frame that first draws them.
           With the memory saver (the default) that frame loaded about 200 on entering Hyrule Field: 252-288 ms, with this
           131-141 ms (M4 Max, three runs each, 2026-12-27); about 180 MB more in memory. Only where the libraries are in
           the App, 2 ms each: a quick App would compile them from source, about 145 ms each (#186), ahead of the ones its
           draws wait for (docs/pipeline-prediction-stalls.md). TOTK_SHADER_PREFETCH=0 turns it off. */
        if ([shaders isKindOfClass:NSString.class] && [shaders isEqualToString:@"full"]) setenv("TOTK_SHADER_PREFETCH", "1", 0);
        // a quick App always, any App while 诊断模式 is on (MNG Launcher's card switch, diagnostics.txt)
        if (quick) start_diagnostics(home, "quick App");
        else if (diagnostics_switch(data)) start_diagnostics(home, "诊断模式 (diagnostics.txt)");
        if (quick) {
            unsetenv("TOTK_SHADER_CONTRIB");
            fprintf(stderr, "[launcher] quick App (only the title's shaders): no shader contribution until it is filled in\n");
        } else {
            NSString *contrib = totk_inbox_claim(env_or("TOTK_SHADER_CONTRIB", contrib_file(data)));   // this game's file only
            setenv("TOTK_SHADER_CONTRIB", contrib.fileSystemRepresentation, 1);
            { const char *seed = getenv("TOTK_SHADER_SEED_DIR");   // what this app serves leaves the file before the reminder counts it
              NSString *build = [root stringByAppendingPathComponent:@"build"];
              totk_contrib_prune(contrib, seed ? @(seed) : [build stringByAppendingPathComponent:@"shader-seed"], build); }
            contrib_ask(contrib);
            totk_inbox_start(contrib, @"mac");   // the player chose "Contribute shaders": sent while playing
        }
        unsetenv("TOTK_AUTOLOAD");   // the game starts at its title screen, as on the console
        /* runtime command channel (runtime/input.c): echo "shot ~/Desktop/shot.png" >> "<data>/input.txt" */
        { NSString *cmds = env_or("TOTK_INPUT_FILE", [data stringByAppendingPathComponent:@"input.txt"]);
          FILE *cf = fopen(cmds.fileSystemRepresentation, "w"); if (cf) fclose(cf);
          setenv("TOTK_INPUT_FILE", cmds.fileSystemRepresentation, 1); }
        /* VR (stage 1, totk_vr.m): the control file of `basalt-streamer --wired --runtime <file>`, from
           defaults write org.macnativegames.totk TOTK_VR_CONTROL <file> or the environment, which wins. */
        { NSString *vr = [NSUserDefaults.standardUserDefaults stringForKey:@"TOTK_VR_CONTROL"];
          if (vr.length) setenv("TOTK_VR_CONTROL", vr.fileSystemRepresentation, 0);
          /* VR settings: the game runs the streamer (defaults TOTK_VR_STREAMER <basalt-streamer>) and keeps the per-eye
             size picked in the settings panel in <data>/vr.txt */
          NSString *st = [NSUserDefaults.standardUserDefaults stringForKey:@"TOTK_VR_STREAMER"];
          if (st.length) setenv("TOTK_VR_STREAMER", st.fileSystemRepresentation, 0);
          setenv("TOTK_VR_SETTINGS", [data stringByAppendingPathComponent:@"vr.txt"].fileSystemRepresentation, 0);
          setenv("TOTK_CAMERA_SETTINGS", [data stringByAppendingPathComponent:@"camera.txt"].fileSystemRepresentation, 0);   /* third-person distance */
          setenv("TOTK_HEAD_SETTINGS", [data stringByAppendingPathComponent:@"head.txt"].fileSystemRepresentation, 0);   /* Link's head shown / hidden */
          setenv("TOTK_VR_OFFSET", [data stringByAppendingPathComponent:@"vr-offset.txt"].fileSystemRepresentation, 0);   /* the camera's offset (VR page) */
          setenv("TOTK_VR_OPTIONS", [data stringByAppendingPathComponent:@"vr-options.txt"].fileSystemRepresentation, 0); }   /* the VR page's switches: Mac screen, 6DoF, snap turning */   /* the camera's offset (VR page) */   /* Link's head shown / hidden */

        { /* Internal 1280x720 as a switch (user 2026-11-09: a switch first, the default stays docked 1536x864):
             defaults write org.macnativegames.oot TOTK_OPERATION_MODE handheld  runs the game in the Switch's handheld
             mode (runtime/services.c handheld_mode), measured 58-61 fps against 49-50 docked; `defaults delete` or the
             value "docked" restores the default. The environment wins (the test tools pass it). */
          NSString *om = [NSUserDefaults.standardUserDefaults stringForKey:@"TOTK_OPERATION_MODE"];
          if (om.length) setenv("TOTK_OPERATION_MODE", om.UTF8String, 0); }
        /* The log is written only with debug on, as on the iPhone: defaults write org.macnativegames.totk TOTK_DEBUG_LOG
           -bool YES (org.macnativegames.botw for Breath of the Wild), or TOTK_DEBUG_LOG=1 in the environment, which wins
           (the test tools pass it). Off, the game's output goes to /dev/null and the logs of earlier runs are removed. */
        const char *debugEnv = getenv("TOTK_DEBUG_LOG");
        BOOL debugLog = debugEnv ? (*debugEnv && strcmp(debugEnv, "0")) : [NSUserDefaults.standardUserDefaults boolForKey:@"TOTK_DEBUG_LOG"];
        NSString *log = [logs stringByAppendingPathComponent:@GAME_LOG ".log"];
        // Failure-only evidence survives even when normal debug output is off (#2112).
        setenv("OOT_GPU_ERROR_LOG", [logs stringByAppendingPathComponent:@GAME_LOG ".gpu-error.log"].fileSystemRepresentation, 0);
        NSString *previous = [logs stringByAppendingPathComponent:@GAME_LOG ".previous.log"];
        [NSFileManager.defaultManager removeItemAtPath:previous error:nil];
        if (debugLog) [NSFileManager.defaultManager moveItemAtPath:log toPath:previous error:nil];
        else [NSFileManager.defaultManager removeItemAtPath:log error:nil];
        FILE *lf = fopen(debugLog ? log.fileSystemRepresentation : "/dev/null", "w");
        if (lf) {
            dup2(fileno(lf), STDOUT_FILENO);
            dup2(fileno(lf), STDERR_FILENO);
            fclose(lf);
        }
        static char *arguments[4] = {NULL, "rewritten/" TOTK_GAME_DIR, "boot", NULL};
        arguments[0] = argv[0];
        *boot = arguments;
        return -1;
    }
}
