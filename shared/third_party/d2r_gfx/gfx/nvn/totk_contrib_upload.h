#if defined(GAME_MVDK)
// TOTK: the contribution file sent over HTTPS to the shader inbox (a separate project, MacNativeGamesWeb/shader-inbox,
// live at mac-native-games.com). One question, the same on the Mac (app/launcher.m) and the
// iPhone / iPad (ios/Sources/main.m), asked before the game starts once the file holds TOTK_CONTRIB_STEP new rows and the
// player has not chosen (user 2026-11-10: one dialog, not three; two answers): "Contribute shaders" / "Don't
// contribute" (totk_inbox_prompt, totk_inbox_answer). The choice is kept beside the file (.<name>.upload: "auto" or
// "off"). This game has no settings panel, so the question does not mention one. With "auto", a background queue sends the rows the file
// holds shortly after the game starts and then every TOTK_INBOX_EVERY seconds, at most TOTK_INBOX_CHUNK per request; the
// rows the inbox took leave the file for its done file (totk_contrib_retire), so each row is sent once. A row the inbox
// did not take (no network, a server error, too many requests) stays and goes with the next try. What is sent: the game,
// its version, the app's build, mac or ios, the device's model identifier (hw.model / hw.machine: "Mac16,1",
// "iPhone17,1") and system version, a random install id (.<name>.install, made here) and the rows, which hold shader and pipeline identifiers only. The launcher and the iOS app boot the game in their own
// process, so the queue lives as long as the game. Mac and iOS (Foundation only). Uses totk_shader_contrib.h and
// game_version.h (GAME_INBOX_ID).
#elif defined(GAME_LM3)
// Luigi's Mansion 3's identity at mac-native-games.com (taken from games/eow's, after PR #2353; that one came from games/acnh's totk_contrib_upload.h (itself the part of
// games/odyssey's that these pages need, 2026-11-17)): what the settings panel's 性能排行榜 and 截图分享 pages need
// (shared/runtime/board_upload.h, shot_upload.h, settings_panel.h): the game's id there (GAME_INBOX_ID), the app's build,
// the device model and the system version that a board record carries, and where the board's random id is kept. Nothing
// here sends shaders: this game's shader list (assets/shader_list.tsv) grows by hand from a work folder's cache
// (README.md, Shaders), not from players' contributions, so the panel has no 着色器贡献 page (runtime/settings_game.h
// SETTINGS_HAS_CONTRIB 0) and the launcher names no contribution file (totk_shader_contrib.h). Mac only (Foundation).
#elif defined(GAME_WONDER)
// TOTK: the contribution file sent over HTTPS to the shader inbox (a separate project, MacNativeGamesWeb/shader-inbox,
// live at mac-native-games.com). One question, the same on the Mac (app/launcher.m) and the
// iPhone / iPad (ios/Sources/main.m), asked before the game starts once the file holds TOTK_CONTRIB_STEP new rows and the
// player has not chosen (user 2026-11-10: one dialog, not three; two answers): "Contribute shaders" / "Don't
// contribute" (totk_inbox_prompt, totk_inbox_answer). The choice is kept beside the file (.<name>.upload: "auto" or
// "off"); the Settings switch changes it at any time (Mac: runtime/settings_panel.h; iOS: Settings.bundle, ios/Sources/main.m). With "auto", a background queue sends the rows the file
// holds shortly after the game starts and then every TOTK_INBOX_EVERY seconds, at most TOTK_INBOX_CHUNK per request; the
// rows the inbox took leave the file for its done file (totk_contrib_retire), so each row is sent once. A row the inbox
// did not take (no network, a server error, too many requests) stays and goes with the next try. What is sent: the game,
// its version, the app's build, mac or ios, the device's model identifier (hw.model / hw.machine: "Mac16,1",
// "iPhone17,1") and system version, a random install id (.<name>.install, made here) and the rows, which hold shader and pipeline identifiers only. The launcher and the iOS app boot the game in their own
// process, so the queue lives as long as the game. Mac and iOS (Foundation only). Uses totk_shader_contrib.h and
// game_version.h (GAME_INBOX_ID).
#else
#if defined(GAME_PLA)
// The shared iPhone / iPad app's main.m includes this header for the shader inbox (games/totk/ios/Sources). Pokémon Legends:
// Arceus has none on the phone, as Animal Crossing (main.m GAME_PLA: its contribution rows stay in Documents,
// totk_shader_contrib.h), and no settings panel that sends records, so nothing else is needed here. Without this file the
// app's include would reach Tears of the Kingdom's copy (the build's -idirafter), whose own totk_shader_contrib.h clashes
// with this graphics layer's.
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
// TOTK: the contribution file sent over HTTPS to the shader inbox (a separate project, MacNativeGamesWeb/shader-inbox,
// live at mac-native-games.com). One question, the same on the Mac (app/launcher.m) and the
// iPhone / iPad (ios/Sources/main.m), asked before the game starts once the file holds TOTK_CONTRIB_STEP new rows and the
// player has not chosen (user 2026-11-10: one dialog, not three; two answers): "Contribute shaders" / "Don't
// contribute" (totk_inbox_prompt, totk_inbox_answer). The choice is kept beside the file (.<name>.upload: "auto" or
// "off"); the Settings switch changes it at any time (Mac: runtime/settings_panel.h; iOS: Settings.bundle, ios/Sources/main.m). With "auto", a background queue sends the rows the file
// holds shortly after the game starts and then every TOTK_INBOX_EVERY seconds, at most TOTK_INBOX_CHUNK per request; the
// rows the inbox took leave the file for its done file (totk_contrib_retire), so each row is sent once. A row the inbox
// did not take (no network, a server error, too many requests) stays and goes with the next try. What is sent: the game,
// its version, the app's build, mac or ios, the device's model identifier (hw.model / hw.machine: "Mac16,1",
// "iPhone17,1") and system version, a random install id (.<name>.install, made here) and the rows, which hold shader and pipeline identifiers only. The launcher and the iOS app boot the game in their own
// process, so the queue lives as long as the game. Mac and iOS (Foundation only). Uses totk_shader_contrib.h and
// game_version.h (GAME_INBOX_ID).
#else
#if defined(GAME_EOW)
// Echoes of Wisdom's identity at mac-native-games.com, copied from games/acnh's totk_contrib_upload.h (itself the part of
// games/odyssey's that these pages need, 2026-11-17): what the settings panel's 性能排行榜 and 截图分享 pages need
// (shared/runtime/board_upload.h, shot_upload.h, settings_panel.h): the game's id there (GAME_INBOX_ID), the app's build,
// the device model and the system version that a board record carries, and where the board's random id is kept. Nothing
// here sends shaders: this game's shader list (assets/shader_list.tsv) grows by hand from a work folder's cache
// (README.md, Shaders), not from players' contributions, so the panel has no 着色器贡献 page (runtime/settings_game.h
// SETTINGS_HAS_CONTRIB 0) and the launcher names no contribution file (totk_shader_contrib.h). Mac only (Foundation).
#else
// TOTK: the contribution file sent over HTTPS to the shader inbox (a separate project, MacNativeGamesWeb/shader-inbox,
// live at mac-native-games.com). One question, the same on the Mac (app/launcher.m) and the
// iPhone / iPad (ios/Sources/main.m), asked before the game starts once the file holds TOTK_CONTRIB_STEP new rows and the
// player has not chosen (user 2026-11-10: one dialog, not three; two answers): "Contribute shaders" / "Don't
// contribute" (totk_inbox_prompt, totk_inbox_answer). The choice is kept beside the file (.<name>.upload: "auto" or
// "off"). Super Mario Odyssey asks no question (its launcher is a plain C program): the settings panel's switch sets it. With "auto", a background queue sends the rows the file
// holds shortly after the game starts and then every TOTK_INBOX_EVERY seconds, at most TOTK_INBOX_CHUNK per request; the
// rows the inbox took leave the file for its done file (totk_contrib_retire), so each row is sent once. A row the inbox
// did not take (no network, a server error, too many requests) stays and goes with the next try. What is sent: the game,
// its version, the app's build, mac or ios, the device's model identifier (hw.model / hw.machine: "Mac16,1",
// "iPhone17,1") and system version, a random install id (.<name>.install, made here) and the rows, which hold shader and pipeline identifiers only. The launcher and the iOS app boot the game in their own
// process, so the queue lives as long as the game. Mac and iOS (Foundation only). Uses totk_shader_contrib.h and
// game_version.h (GAME_INBOX_ID).
#endif
#endif
#endif
#pragma once
#if defined(GAME_MVDK)
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <sys/sysctl.h>
#include <TargetConditionals.h>
#include "totk_shader_contrib.h"   /* totk_contrib_read, _side, _retire, _due, _reminded, _never */
#include "include/totk_ui_lang.h"   /* TOTK_UI */

#ifndef TOTK_CONTRIB_INBOX
#define TOTK_CONTRIB_INBOX "https://mac-native-games.com/v1/contrib"   /* empty: nothing is sent and nothing is asked */
#endif
#ifndef GAME_INBOX_ID
#define GAME_INBOX_ID "mvdk"    /* the game's id in the inbox (its lib/validate.js GAMES) */
#endif
#define TOTK_INBOX_CHUNK 2000           /* rows per request (the inbox takes 5,000; a row is about 1.2 KB at most) */
#define TOTK_INBOX_FIRST 20             /* seconds after start: the game's own start-up goes first */
#define TOTK_INBOX_EVERY (60 * 60)      /* then every hour, for the rows play adds (user 2026-11-10) */
#define TOTK_INBOX_TIMEOUT 60.0

static inline BOOL totk_inbox_configured(void) { return TOTK_CONTRIB_INBOX[0] != 0; }

/* The player's choice: @"auto", @"off", or nil when not asked yet. */
static inline NSString *totk_inbox_choice(NSString *path) {
    if (!path) return nil;
    NSString *v = [[NSString stringWithContentsOfFile:totk_contrib_side(path, @"upload") encoding:NSUTF8StringEncoding error:nil]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return [v isEqualToString:@"auto"] || [v isEqualToString:@"off"] ? v : nil;
}
static inline void totk_inbox_choose(NSString *path, BOOL on) {
    if (!path) return;
    NSError *error = nil;
    if (![(on ? @"auto\n" : @"off\n") writeToFile:totk_contrib_side(path, @"upload") atomically:YES encoding:NSUTF8StringEncoding error:&error])
        fprintf(stderr, "[shader-inbox] cannot keep the choice: %s\n", error.localizedDescription.UTF8String);
}
/* The answer goes along when the contribution file changes folders (the launcher's contrib_file: MNG Launcher's folder, a
   checkout's, or the data folder while that one is gone): it lies beside the file, so a player who had answered was asked
   again (2026-12-31). An answer given in the new folder stays. */
static inline void totk_inbox_carry_choice(NSString *from, NSString *to) {
    NSString *choice = totk_inbox_choice(to) ? nil : totk_inbox_choice(from);
    if (choice && to) totk_inbox_choose(to, [choice isEqualToString:@"auto"]);
}

/* The one question, Mac and iOS alike: title, text and the answers in order (auto, never). */
typedef enum { TOTK_INBOX_AUTO = 0, TOTK_INBOX_NEVER = 1 } totk_inbox_answer_t;
static inline NSString *totk_inbox_prompt_title(void) {
    return @(TOTK_UI("期待你的贡献！", "We would love your contribution!"));
}
static inline NSString *totk_inbox_prompt_text(void) {
    return @(TOTK_UI(
        "选“贡献着色器”后，游戏会自动贡献着色器，不再打扰游玩体验。只发送着色器和管线的标识、游戏和 App 版本、设备型号和系统版本号，以及一个随机编号，不含游戏内容、存档或个人信息。",
        "With \"Contribute shaders\" the game contributes new shaders on its own and never interrupts your play. Only shader and pipeline identifiers, the game and app versions, the device model and system version, and a random id are sent: no game data, saves or personal information."));
}
static inline NSArray<NSString *> *totk_inbox_prompt_answers(void) {
    return @[@(TOTK_UI("贡献着色器", "Contribute shaders")), @(TOTK_UI("不贡献", "Don't contribute"))];
}

/* Whether the question is due: at the first start that has not chosen yet, whatever the file holds (user 2026-11-10: it
   waited for TOTK_CONTRIB_STEP rows before, so a player whose game met few new shaders was never asked and the Settings
   switch stayed off with nothing to show). 0 when nothing is to be asked: no contribution file path, no inbox, already
   chosen, or "never" from the older reminder ("Don't remind me again", totk_contrib_never). */
static inline NSUInteger totk_inbox_should_ask(NSString *path) {
    if (!path || !totk_inbox_configured() || totk_inbox_choice(path)) return 0;
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
    return [last hasPrefix:@"never"] ? 0 : 1;
}

/* Keeps the player's answer, either way never asked again: auto uploads from now on; never uploads nothing. */
static inline void totk_inbox_answer(NSString *path, totk_inbox_answer_t answer) {
    totk_inbox_choose(path, answer == TOTK_INBOX_AUTO);
    if (answer == TOTK_INBOX_NEVER) totk_contrib_never(path);
}

/* A random id for this contribution file, made once: the inbox counts a row once per install. Nothing about the device. */
static inline NSString *totk_inbox_install(NSString *path) {
    NSString *file = totk_contrib_side(path, @"install");
    NSString *id_ = [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil]
                     stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (id_.length == 36) return id_;
    id_ = NSUUID.UUID.UUIDString.lowercaseString;
    return [id_ writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil] ? id_ : nil;
}

/* The app's build as the inbox records it: the commit it was built from (build_app.py MNGSourceCommit), else its
   CFBundleVersion, else "dev"; in the characters the inbox takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}

/* How many rows the inbox has taken from this file (.<name>.sent, a count kept by totk_inbox_send): the settings page shows
   it as what the player has contributed. Rows the app itself serves also leave the file (the done file), so that file is
   not this number. */
static inline NSUInteger totk_inbox_sent(NSString *path) {
    NSString *v = path ? [NSString stringWithContentsOfFile:totk_contrib_side(path, @"sent") encoding:NSUTF8StringEncoding error:nil] : nil;
    return v ? (NSUInteger)strtoull(v.UTF8String, NULL, 10) : 0;
}
static inline void totk_inbox_count_sent(NSString *path, NSUInteger rows) {
    if (!path || !rows) return;
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)(totk_inbox_sent(path) + rows)]
        writeToFile:totk_contrib_side(path, @"sent") atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

/* Claims the contribution file for this game before the game starts (the launcher, the iPhone / iPad app): the game gets
   the id (TOTK_CONTRIB_GAME_ID) and writes only to a file of it, the upload sends only such a file (totk_contrib_owner). A
   file there of another game, or of none (written before 2026-11-12, when a file could hold several games' rows), moves
   aside to <file>.of-<game>-<time> / <file>.unclaimed-<time> with its done and pruned files, never sent; the game starts a
   new one. Returns the path. */
static inline NSString *totk_inbox_claim(NSString *path) {
    setenv("TOTK_CONTRIB_GAME_ID", GAME_INBOX_ID, 1);
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!path || ![fm fileExistsAtPath:path]) return path;
    NSString *owner = totk_contrib_owner(path);
    if ([owner isEqualToString:@GAME_INBOX_ID]) return path;
    NSDateFormatter *time = [NSDateFormatter new];
    time.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    time.dateFormat = @"yyyyMMdd-HHmmss";
    NSString *aside = [NSString stringWithFormat:@"%@.%@-%@", path, owner.length ? [@"of-" stringByAppendingString:owner] : @"unclaimed",
                       [time stringFromDate:NSDate.date]];
    NSError *error = nil;
    if (![fm moveItemAtPath:path toPath:aside error:&error]) {   /* still never written to nor sent: its id is not this game's */
        fprintf(stderr, "[shader-contrib] %s is not " GAME_INBOX_ID "'s and could not be moved aside: %s\n", path.UTF8String,
                error.localizedDescription.UTF8String);
        return path;
    }
    for (NSString *ext in @[@"done", @"pruned"]) {
        NSString *side = totk_contrib_side(path, ext);
        if ([fm fileExistsAtPath:side]) [fm moveItemAtPath:side toPath:totk_contrib_side(aside, ext) error:nil];
    }
    fprintf(stderr, "[shader-contrib] %s was %s: moved to %s, never sent; " GAME_INBOX_ID " starts a new one\n", path.UTF8String,
            owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's", aside.lastPathComponent.UTF8String);
    return path;
}

/* One request: the HTTP status, or 0 when none came (no network, timeout). */
static inline NSInteger totk_inbox_post(NSDictionary *body) {
    NSData *json = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    if (!json) return 0;
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@TOTK_CONTRIB_INBOX]
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:TOTK_INBOX_TIMEOUT];
    request.HTTPMethod = @"POST";
    request.HTTPBody = json;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    __block NSInteger status = 0;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) fprintf(stderr, "[shader-inbox] not sent: %s\n", error.localizedDescription.UTF8String);
        else status = [(NSHTTPURLResponse *)response statusCode];
        if (status && status != 200)
            fprintf(stderr, "[shader-inbox] HTTP %ld: %.*s\n", (long)status, (int)MIN(data.length, (NSUInteger)300), (const char *)data.bytes);
        dispatch_semaphore_signal(done);
    }] resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);   // the task's own timeout ends it
    return status;
}

/* Sends what the file holds, a chunk at a time; returns the rows the inbox took. Stops at the first chunk not taken. */
static inline NSUInteger totk_inbox_send(NSString *path, NSString *platform) {
    if (!path || !totk_inbox_configured()) return 0;
    NSString *owner = totk_contrib_owner(path);   /* only this game's file (totk_inbox_claim): never another game's rows */
    if (![owner isEqualToString:@GAME_INBOX_ID]) {
        if ([NSFileManager.defaultManager fileExistsAtPath:path])
            fprintf(stderr, "[shader-inbox] %s is %s, not " GAME_INBOX_ID "'s: not sent\n", path.UTF8String,
                    owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's");
        return 0;
    }
    NSArray<NSString *> *rows = [totk_contrib_read(path).allObjects sortedArrayUsingSelector:@selector(compare:)];
    NSString *install = rows.count ? totk_inbox_install(path) : nil;
    if (!install) return 0;
    NSUInteger taken = 0;
    for (NSUInteger at = 0; at < rows.count; at += TOTK_INBOX_CHUNK) {
        NSArray<NSString *> *chunk = [rows subarrayWithRange:NSMakeRange(at, MIN((NSUInteger)TOTK_INBOX_CHUNK, rows.count - at))];
        NSMutableDictionary *body = [@{@"schema": @1, @"game": @GAME_INBOX_ID, @"install": install,
                                       @"game_version": @TOTK_GAME_VERSION, @"app_build": totk_inbox_build(),
                                       @"platform": platform, @"os": totk_inbox_os(), @"rows": chunk} mutableCopy];
        NSString *device = totk_inbox_device();
        if (device) body[@"device"] = device;
        NSInteger status = totk_inbox_post(body);
        if (status != 200) break;
        taken += totk_contrib_retire(path, [NSSet setWithArray:chunk]);   // malformed rows too: the inbox never takes them
    }
    if (taken) { totk_inbox_count_sent(path, taken); fprintf(stderr, "[shader-inbox] sent %lu rows\n", (unsigned long)taken); }
    return taken;
}

/* Starts the sending, once per process, when the player chose "auto" (platform: @"mac" or @"ios"); called again when the
   Settings switch turns it on during play. Each round checks the choice, so turning it off stops the sending. */
/* One timer for the whole process: the launcher and the settings panel (two files including this header) share it. */
__attribute__((weak)) dispatch_source_t totk_inbox_timer;
static inline void totk_inbox_start(NSString *path, NSString *platform) {
    if (totk_inbox_timer || !path || !totk_inbox_configured() || ![totk_inbox_choice(path) isEqualToString:@"auto"]) return;
    dispatch_queue_t queue = dispatch_queue_create("org.macnativegames.shader-inbox",
                                                   dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    NSString *file = [path copy], *where = [platform copy];
    dispatch_source_set_event_handler(timer, ^{ @autoreleasepool {   /* the Settings switch may have turned it off since */
        if ([totk_inbox_choice(file) isEqualToString:@"auto"]) totk_inbox_send(file, where); } });
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)TOTK_INBOX_FIRST * NSEC_PER_SEC),
                              (uint64_t)TOTK_INBOX_EVERY * NSEC_PER_SEC, 60ull * NSEC_PER_SEC);
    totk_inbox_timer = timer;
    dispatch_resume(timer);
}
#elif defined(GAME_LM3)
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <TargetConditionals.h>
#include "totk_shader_contrib.h"    /* totk_contrib_path: the settings panel's 访问主页 asks it (none here: no pseudonym) */
#include "include/totk_ui_lang.h"   /* TOTK_UI */

#ifndef GAME_INBOX_ID
#define GAME_INBOX_ID "lm3"   /* the game's id at the site: MNG Launcher's and the inbox's (lib/validate.js GAMES) */
#endif

/* Where the board's random id is kept (games/totk): MacNativeGames/leaderboard-id.txt, the folder above the game's
   (TOTK_BOARD_DIR, which the launcher names; runtime/board_upload.h totk_board_id makes and moves it). nil without that
   folder (a development run). */
static inline NSString *totk_leaderboard_id_file(void) {
    const char *e = getenv("TOTK_BOARD_DIR");
    return e && *e ? [@(e).stringByDeletingLastPathComponent stringByAppendingPathComponent:@"leaderboard-id.txt"] : nil;
}

/* The app's build as the site records it: the commit it was built from (MNGSourceCommit), else its CFBundleVersion, else
   "dev"; in the characters the site takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}
#elif defined(GAME_WONDER)
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <sys/sysctl.h>
#include <TargetConditionals.h>
#include "totk_shader_contrib.h"   /* totk_contrib_read, _side, _retire, _due, _reminded, _never */
#include "include/totk_ui_lang.h"   /* TOTK_UI */

#ifndef TOTK_CONTRIB_INBOX
#define TOTK_CONTRIB_INBOX "https://mac-native-games.com/v1/contrib"   /* empty: nothing is sent and nothing is asked */
#endif
#ifndef GAME_INBOX_ID
#define GAME_INBOX_ID "wonder"    /* the game's id in the inbox (its lib/validate.js GAMES) */
#endif
#define TOTK_INBOX_CHUNK 2000           /* rows per request (the inbox takes 5,000; a row is about 1.2 KB at most) */
#define TOTK_INBOX_FIRST 20             /* seconds after start: the game's own start-up goes first */
#define TOTK_INBOX_EVERY (60 * 60)      /* then every hour, for the rows play adds (user 2026-11-10) */
#define TOTK_INBOX_TIMEOUT 60.0

static inline BOOL totk_inbox_configured(void) { return TOTK_CONTRIB_INBOX[0] != 0; }

/* The player's choice: @"auto", @"off", or nil when not asked yet. */
static inline NSString *totk_inbox_choice(NSString *path) {
    if (!path) return nil;
    NSString *v = [[NSString stringWithContentsOfFile:totk_contrib_side(path, @"upload") encoding:NSUTF8StringEncoding error:nil]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return [v isEqualToString:@"auto"] || [v isEqualToString:@"off"] ? v : nil;
}
static inline void totk_inbox_choose(NSString *path, BOOL on) {
    if (!path) return;
    NSError *error = nil;
    if (![(on ? @"auto\n" : @"off\n") writeToFile:totk_contrib_side(path, @"upload") atomically:YES encoding:NSUTF8StringEncoding error:&error])
        fprintf(stderr, "[shader-inbox] cannot keep the choice: %s\n", error.localizedDescription.UTF8String);
}
/* The answer goes along when the contribution file changes folders (the launcher's contrib_file: MNG Launcher's folder, a
   checkout's, or the data folder while that one is gone): it lies beside the file, so a player who had answered was asked
   again (2026-12-31). An answer given in the new folder stays. */
static inline void totk_inbox_carry_choice(NSString *from, NSString *to) {
    NSString *choice = totk_inbox_choice(to) ? nil : totk_inbox_choice(from);
    if (choice && to) totk_inbox_choose(to, [choice isEqualToString:@"auto"]);
}

/* The one question, Mac and iOS alike: title, text and the answers in order (auto, never). */
typedef enum { TOTK_INBOX_AUTO = 0, TOTK_INBOX_NEVER = 1 } totk_inbox_answer_t;
static inline NSString *totk_inbox_prompt_title(void) {
    return @(TOTK_UI("期待你的贡献！", "We would love your contribution!"));
}
static inline NSString *totk_inbox_prompt_text(void) {
    return @(TOTK_UI(
        "选“贡献着色器”后，游戏会自动贡献着色器，不再打扰游玩体验。只发送着色器和管线的标识、游戏和 App 版本、设备型号和系统版本号，以及一个随机编号，不含游戏内容、存档或个人信息。随时可以在“设置”里关闭。",
        "With \"Contribute shaders\" the game contributes new shaders on its own and never interrupts your play. Only shader and pipeline identifiers, the game and app versions, the device model and system version, and a random id are sent: no game data, saves or personal information. You can turn it off in Settings at any time."));
}
static inline NSArray<NSString *> *totk_inbox_prompt_answers(void) {
    return @[@(TOTK_UI("贡献着色器", "Contribute shaders")), @(TOTK_UI("不贡献", "Don't contribute"))];
}

/* Whether the question is due: at the first start that has not chosen yet, whatever the file holds (user 2026-11-10: it
   waited for TOTK_CONTRIB_STEP rows before, so a player whose game met few new shaders was never asked and the Settings
   switch stayed off with nothing to show). 0 when nothing is to be asked: no contribution file path, no inbox, already
   chosen, or "never" from the older reminder ("Don't remind me again", totk_contrib_never). */
static inline NSUInteger totk_inbox_should_ask(NSString *path) {
    if (!path || !totk_inbox_configured() || totk_inbox_choice(path)) return 0;
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
    return [last hasPrefix:@"never"] ? 0 : 1;
}

/* Keeps the player's answer, either way never asked again: auto uploads from now on; never uploads nothing. */
static inline void totk_inbox_answer(NSString *path, totk_inbox_answer_t answer) {
    totk_inbox_choose(path, answer == TOTK_INBOX_AUTO);
    if (answer == TOTK_INBOX_NEVER) totk_contrib_never(path);
}

/* A random id for this contribution file, made once: the inbox counts a row once per install. Nothing about the device. */
static inline NSString *totk_inbox_install(NSString *path) {
    NSString *file = totk_contrib_side(path, @"install");
    NSString *id_ = [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil]
                     stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (id_.length == 36) return id_;
    id_ = NSUUID.UUID.UUIDString.lowercaseString;
    return [id_ writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil] ? id_ : nil;
}

/* The app's build as the inbox records it: the commit it was built from (build_app.py MNGSourceCommit), else its
   CFBundleVersion, else "dev"; in the characters the inbox takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}

/* How many rows the inbox has taken from this file (.<name>.sent, a count kept by totk_inbox_send): the settings page shows
   it as what the player has contributed. Rows the app itself serves also leave the file (the done file), so that file is
   not this number. */
static inline NSUInteger totk_inbox_sent(NSString *path) {
    NSString *v = path ? [NSString stringWithContentsOfFile:totk_contrib_side(path, @"sent") encoding:NSUTF8StringEncoding error:nil] : nil;
    return v ? (NSUInteger)strtoull(v.UTF8String, NULL, 10) : 0;
}
static inline void totk_inbox_count_sent(NSString *path, NSUInteger rows) {
    if (!path || !rows) return;
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)(totk_inbox_sent(path) + rows)]
        writeToFile:totk_contrib_side(path, @"sent") atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

/* Claims the contribution file for this game before the game starts (the launcher, the iPhone / iPad app): the game gets
   the id (TOTK_CONTRIB_GAME_ID) and writes only to a file of it, the upload sends only such a file (totk_contrib_owner). A
   file there of another game, or of none (written before 2026-11-12, when a file could hold several games' rows), moves
   aside to <file>.of-<game>-<time> / <file>.unclaimed-<time> with its done and pruned files, never sent; the game starts a
   new one. Returns the path. */
static inline NSString *totk_inbox_claim(NSString *path) {
    setenv("TOTK_CONTRIB_GAME_ID", GAME_INBOX_ID, 1);
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!path || ![fm fileExistsAtPath:path]) return path;
    NSString *owner = totk_contrib_owner(path);
    if ([owner isEqualToString:@GAME_INBOX_ID]) return path;
    NSDateFormatter *time = [NSDateFormatter new];
    time.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    time.dateFormat = @"yyyyMMdd-HHmmss";
    NSString *aside = [NSString stringWithFormat:@"%@.%@-%@", path, owner.length ? [@"of-" stringByAppendingString:owner] : @"unclaimed",
                       [time stringFromDate:NSDate.date]];
    NSError *error = nil;
    if (![fm moveItemAtPath:path toPath:aside error:&error]) {   /* still never written to nor sent: its id is not this game's */
        fprintf(stderr, "[shader-contrib] %s is not " GAME_INBOX_ID "'s and could not be moved aside: %s\n", path.UTF8String,
                error.localizedDescription.UTF8String);
        return path;
    }
    for (NSString *ext in @[@"done", @"pruned"]) {
        NSString *side = totk_contrib_side(path, ext);
        if ([fm fileExistsAtPath:side]) [fm moveItemAtPath:side toPath:totk_contrib_side(aside, ext) error:nil];
    }
    fprintf(stderr, "[shader-contrib] %s was %s: moved to %s, never sent; " GAME_INBOX_ID " starts a new one\n", path.UTF8String,
            owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's", aside.lastPathComponent.UTF8String);
    return path;
}

/* One request: the HTTP status, or 0 when none came (no network, timeout). */
static inline NSInteger totk_inbox_post(NSDictionary *body) {
    NSData *json = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    if (!json) return 0;
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@TOTK_CONTRIB_INBOX]
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:TOTK_INBOX_TIMEOUT];
    request.HTTPMethod = @"POST";
    request.HTTPBody = json;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    __block NSInteger status = 0;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) fprintf(stderr, "[shader-inbox] not sent: %s\n", error.localizedDescription.UTF8String);
        else status = [(NSHTTPURLResponse *)response statusCode];
        if (status && status != 200)
            fprintf(stderr, "[shader-inbox] HTTP %ld: %.*s\n", (long)status, (int)MIN(data.length, (NSUInteger)300), (const char *)data.bytes);
        dispatch_semaphore_signal(done);
    }] resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);   // the task's own timeout ends it
    return status;
}

/* Sends what the file holds, a chunk at a time; returns the rows the inbox took. Stops at the first chunk not taken. */
static inline NSUInteger totk_inbox_send(NSString *path, NSString *platform) {
    if (!path || !totk_inbox_configured()) return 0;
    NSString *owner = totk_contrib_owner(path);   /* only this game's file (totk_inbox_claim): never another game's rows */
    if (![owner isEqualToString:@GAME_INBOX_ID]) {
        if ([NSFileManager.defaultManager fileExistsAtPath:path])
            fprintf(stderr, "[shader-inbox] %s is %s, not " GAME_INBOX_ID "'s: not sent\n", path.UTF8String,
                    owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's");
        return 0;
    }
    NSArray<NSString *> *rows = [totk_contrib_read(path).allObjects sortedArrayUsingSelector:@selector(compare:)];
    NSString *install = rows.count ? totk_inbox_install(path) : nil;
    if (!install) return 0;
    NSUInteger taken = 0;
    for (NSUInteger at = 0; at < rows.count; at += TOTK_INBOX_CHUNK) {
        NSArray<NSString *> *chunk = [rows subarrayWithRange:NSMakeRange(at, MIN((NSUInteger)TOTK_INBOX_CHUNK, rows.count - at))];
        NSMutableDictionary *body = [@{@"schema": @1, @"game": @GAME_INBOX_ID, @"install": install,
                                       @"game_version": @TOTK_GAME_VERSION, @"app_build": totk_inbox_build(),
                                       @"platform": platform, @"os": totk_inbox_os(), @"rows": chunk} mutableCopy];
        NSString *device = totk_inbox_device();
        if (device) body[@"device"] = device;
        NSInteger status = totk_inbox_post(body);
        if (status != 200) break;
        taken += totk_contrib_retire(path, [NSSet setWithArray:chunk]);   // malformed rows too: the inbox never takes them
    }
    if (taken) { totk_inbox_count_sent(path, taken); fprintf(stderr, "[shader-inbox] sent %lu rows\n", (unsigned long)taken); }
    return taken;
}

/* Starts the sending, once per process, when the player chose "auto" (platform: @"mac" or @"ios"); called again when the
   Settings switch turns it on during play. Each round checks the choice, so turning it off stops the sending. */
/* One timer for the whole process: the launcher and the settings panel (two files including this header) share it. */
__attribute__((weak)) dispatch_source_t totk_inbox_timer;
static inline void totk_inbox_start(NSString *path, NSString *platform) {
    if (totk_inbox_timer || !path || !totk_inbox_configured() || ![totk_inbox_choice(path) isEqualToString:@"auto"]) return;
    dispatch_queue_t queue = dispatch_queue_create("org.macnativegames.shader-inbox",
                                                   dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    NSString *file = [path copy], *where = [platform copy];
    dispatch_source_set_event_handler(timer, ^{ @autoreleasepool {   /* the Settings switch may have turned it off since */
        if ([totk_inbox_choice(file) isEqualToString:@"auto"]) totk_inbox_send(file, where); } });
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)TOTK_INBOX_FIRST * NSEC_PER_SEC),
                              (uint64_t)TOTK_INBOX_EVERY * NSEC_PER_SEC, 60ull * NSEC_PER_SEC);
    totk_inbox_timer = timer;
    dispatch_resume(timer);
}
#else
#if defined(GAME_PLA)
#include "totk_shader_contrib.h"
#elif defined(GAME_SSBU)
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <sys/sysctl.h>
#include <TargetConditionals.h>
#include "totk_shader_contrib.h"   /* totk_contrib_read, _side, _retire, _due, _reminded, _never */
#include "include/totk_ui_lang.h"   /* TOTK_UI */

#ifndef TOTK_CONTRIB_INBOX
#define TOTK_CONTRIB_INBOX "https://mac-native-games.com/v1/contrib"   /* empty: nothing is sent and nothing is asked */
#endif
#ifndef GAME_INBOX_ID
#define GAME_INBOX_ID "ssbu"    /* the game's id in the inbox (its lib/validate.js GAMES) */
#endif
#define TOTK_INBOX_CHUNK 2000           /* rows per request (the inbox takes 5,000; a row is about 1.2 KB at most) */
#define TOTK_INBOX_FIRST 20             /* seconds after start: the game's own start-up goes first */
#define TOTK_INBOX_EVERY (60 * 60)      /* then every hour, for the rows play adds (user 2026-11-10) */
#define TOTK_INBOX_TIMEOUT 60.0

static inline BOOL totk_inbox_configured(void) { return TOTK_CONTRIB_INBOX[0] != 0; }

/* The player's choice: @"auto", @"off", or nil when not asked yet. */
static inline NSString *totk_inbox_choice(NSString *path) {
    if (!path) return nil;
    NSString *v = [[NSString stringWithContentsOfFile:totk_contrib_side(path, @"upload") encoding:NSUTF8StringEncoding error:nil]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return [v isEqualToString:@"auto"] || [v isEqualToString:@"off"] ? v : nil;
}
static inline void totk_inbox_choose(NSString *path, BOOL on) {
    if (!path) return;
    NSError *error = nil;
    if (![(on ? @"auto\n" : @"off\n") writeToFile:totk_contrib_side(path, @"upload") atomically:YES encoding:NSUTF8StringEncoding error:&error])
        fprintf(stderr, "[shader-inbox] cannot keep the choice: %s\n", error.localizedDescription.UTF8String);
}
/* The answer goes along when the contribution file changes folders (the launcher's contrib_file: MNG Launcher's folder, a
   checkout's, or the data folder while that one is gone): it lies beside the file, so a player who had answered was asked
   again (2026-12-31). An answer given in the new folder stays. */
static inline void totk_inbox_carry_choice(NSString *from, NSString *to) {
    NSString *choice = totk_inbox_choice(to) ? nil : totk_inbox_choice(from);
    if (choice && to) totk_inbox_choose(to, [choice isEqualToString:@"auto"]);
}

/* The one question, Mac and iOS alike: title, text and the answers in order (auto, never). */
typedef enum { TOTK_INBOX_AUTO = 0, TOTK_INBOX_NEVER = 1 } totk_inbox_answer_t;
static inline NSString *totk_inbox_prompt_title(void) {
    return @(TOTK_UI("期待你的贡献！", "We would love your contribution!"));
}
static inline NSString *totk_inbox_prompt_text(void) {
    return @(TOTK_UI(
        "选“贡献着色器”后，游戏会自动贡献着色器，不再打扰游玩体验。只发送着色器和管线的标识、游戏和 App 版本、设备型号和系统版本号，以及一个随机编号，不含游戏内容、存档或个人信息。随时可以在“设置”里关闭。",
        "With \"Contribute shaders\" the game contributes new shaders on its own and never interrupts your play. Only shader and pipeline identifiers, the game and app versions, the device model and system version, and a random id are sent: no game data, saves or personal information. You can turn it off in Settings at any time."));
}
static inline NSArray<NSString *> *totk_inbox_prompt_answers(void) {
    return @[@(TOTK_UI("贡献着色器", "Contribute shaders")), @(TOTK_UI("不贡献", "Don't contribute"))];
}

/* Whether the question is due: at the first start that has not chosen yet, whatever the file holds (user 2026-11-10: it
   waited for TOTK_CONTRIB_STEP rows before, so a player whose game met few new shaders was never asked and the Settings
   switch stayed off with nothing to show). 0 when nothing is to be asked: no contribution file path, no inbox, already
   chosen, or "never" from the older reminder ("Don't remind me again", totk_contrib_never). */
static inline NSUInteger totk_inbox_should_ask(NSString *path) {
    if (!path || !totk_inbox_configured() || totk_inbox_choice(path)) return 0;
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
    return [last hasPrefix:@"never"] ? 0 : 1;
}

/* Keeps the player's answer, either way never asked again: auto uploads from now on; never uploads nothing. */
static inline void totk_inbox_answer(NSString *path, totk_inbox_answer_t answer) {
    totk_inbox_choose(path, answer == TOTK_INBOX_AUTO);
    if (answer == TOTK_INBOX_NEVER) totk_contrib_never(path);
}

/* A random id for this contribution file, made once: the inbox counts a row once per install. Nothing about the device. */
static inline NSString *totk_inbox_install(NSString *path) {
    NSString *file = totk_contrib_side(path, @"install");
    NSString *id_ = [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil]
                     stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (id_.length == 36) return id_;
    id_ = NSUUID.UUID.UUIDString.lowercaseString;
    return [id_ writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil] ? id_ : nil;
}

/* The app's build as the inbox records it: the commit it was built from (build_app.py MNGSourceCommit), else its
   CFBundleVersion, else "dev"; in the characters the inbox takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}

/* How many rows the inbox has taken from this file (.<name>.sent, a count kept by totk_inbox_send): the settings page shows
   it as what the player has contributed. Rows the app itself serves also leave the file (the done file), so that file is
   not this number. */
static inline NSUInteger totk_inbox_sent(NSString *path) {
    NSString *v = path ? [NSString stringWithContentsOfFile:totk_contrib_side(path, @"sent") encoding:NSUTF8StringEncoding error:nil] : nil;
    return v ? (NSUInteger)strtoull(v.UTF8String, NULL, 10) : 0;
}
static inline void totk_inbox_count_sent(NSString *path, NSUInteger rows) {
    if (!path || !rows) return;
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)(totk_inbox_sent(path) + rows)]
        writeToFile:totk_contrib_side(path, @"sent") atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

/* Claims the contribution file for this game before the game starts (the launcher, the iPhone / iPad app): the game gets
   the id (TOTK_CONTRIB_GAME_ID) and writes only to a file of it, the upload sends only such a file (totk_contrib_owner). A
   file there of another game, or of none (written before 2026-11-12, when a file could hold several games' rows), moves
   aside to <file>.of-<game>-<time> / <file>.unclaimed-<time> with its done and pruned files, never sent; the game starts a
   new one. Returns the path. */
static inline NSString *totk_inbox_claim(NSString *path) {
    setenv("TOTK_CONTRIB_GAME_ID", GAME_INBOX_ID, 1);
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!path || ![fm fileExistsAtPath:path]) return path;
    NSString *owner = totk_contrib_owner(path);
    if ([owner isEqualToString:@GAME_INBOX_ID]) return path;
    NSDateFormatter *time = [NSDateFormatter new];
    time.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    time.dateFormat = @"yyyyMMdd-HHmmss";
    NSString *aside = [NSString stringWithFormat:@"%@.%@-%@", path, owner.length ? [@"of-" stringByAppendingString:owner] : @"unclaimed",
                       [time stringFromDate:NSDate.date]];
    NSError *error = nil;
    if (![fm moveItemAtPath:path toPath:aside error:&error]) {   /* still never written to nor sent: its id is not this game's */
        fprintf(stderr, "[shader-contrib] %s is not " GAME_INBOX_ID "'s and could not be moved aside: %s\n", path.UTF8String,
                error.localizedDescription.UTF8String);
        return path;
    }
    for (NSString *ext in @[@"done", @"pruned"]) {
        NSString *side = totk_contrib_side(path, ext);
        if ([fm fileExistsAtPath:side]) [fm moveItemAtPath:side toPath:totk_contrib_side(aside, ext) error:nil];
    }
    fprintf(stderr, "[shader-contrib] %s was %s: moved to %s, never sent; " GAME_INBOX_ID " starts a new one\n", path.UTF8String,
            owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's", aside.lastPathComponent.UTF8String);
    return path;
}

/* One request: the HTTP status, or 0 when none came (no network, timeout). */
static inline NSInteger totk_inbox_post(NSDictionary *body) {
    NSData *json = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    if (!json) return 0;
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@TOTK_CONTRIB_INBOX]
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:TOTK_INBOX_TIMEOUT];
    request.HTTPMethod = @"POST";
    request.HTTPBody = json;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    __block NSInteger status = 0;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) fprintf(stderr, "[shader-inbox] not sent: %s\n", error.localizedDescription.UTF8String);
        else status = [(NSHTTPURLResponse *)response statusCode];
        if (status && status != 200)
            fprintf(stderr, "[shader-inbox] HTTP %ld: %.*s\n", (long)status, (int)MIN(data.length, (NSUInteger)300), (const char *)data.bytes);
        dispatch_semaphore_signal(done);
    }] resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);   // the task's own timeout ends it
    return status;
}

/* Sends what the file holds, a chunk at a time; returns the rows the inbox took. Stops at the first chunk not taken. */
static inline NSUInteger totk_inbox_send(NSString *path, NSString *platform) {
    if (!path || !totk_inbox_configured()) return 0;
    NSString *owner = totk_contrib_owner(path);   /* only this game's file (totk_inbox_claim): never another game's rows */
    if (![owner isEqualToString:@GAME_INBOX_ID]) {
        if ([NSFileManager.defaultManager fileExistsAtPath:path])
            fprintf(stderr, "[shader-inbox] %s is %s, not " GAME_INBOX_ID "'s: not sent\n", path.UTF8String,
                    owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's");
        return 0;
    }
    NSArray<NSString *> *rows = [totk_contrib_read(path).allObjects sortedArrayUsingSelector:@selector(compare:)];
    NSString *install = rows.count ? totk_inbox_install(path) : nil;
    if (!install) return 0;
    NSUInteger taken = 0;
    for (NSUInteger at = 0; at < rows.count; at += TOTK_INBOX_CHUNK) {
        NSArray<NSString *> *chunk = [rows subarrayWithRange:NSMakeRange(at, MIN((NSUInteger)TOTK_INBOX_CHUNK, rows.count - at))];
        NSMutableDictionary *body = [@{@"schema": @1, @"game": @GAME_INBOX_ID, @"install": install,
                                       @"game_version": @TOTK_GAME_VERSION, @"app_build": totk_inbox_build(),
                                       @"platform": platform, @"os": totk_inbox_os(), @"rows": chunk} mutableCopy];
        NSString *device = totk_inbox_device();
        if (device) body[@"device"] = device;
        NSInteger status = totk_inbox_post(body);
        if (status != 200) break;
        taken += totk_contrib_retire(path, [NSSet setWithArray:chunk]);   // malformed rows too: the inbox never takes them
    }
    if (taken) { totk_inbox_count_sent(path, taken); fprintf(stderr, "[shader-inbox] sent %lu rows\n", (unsigned long)taken); }
    return taken;
}

/* Starts the sending, once per process, when the player chose "auto" (platform: @"mac" or @"ios"); called again when the
   Settings switch turns it on during play. Each round checks the choice, so turning it off stops the sending. */
/* One timer for the whole process: the launcher and the settings panel (two files including this header) share it. */
__attribute__((weak)) dispatch_source_t totk_inbox_timer;
static inline void totk_inbox_start(NSString *path, NSString *platform) {
    if (totk_inbox_timer || !path || !totk_inbox_configured() || ![totk_inbox_choice(path) isEqualToString:@"auto"]) return;
    dispatch_queue_t queue = dispatch_queue_create("org.macnativegames.shader-inbox",
                                                   dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    NSString *file = [path copy], *where = [platform copy];
    dispatch_source_set_event_handler(timer, ^{ @autoreleasepool {   /* the Settings switch may have turned it off since */
        if ([totk_inbox_choice(file) isEqualToString:@"auto"]) totk_inbox_send(file, where); } });
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)TOTK_INBOX_FIRST * NSEC_PER_SEC),
                              (uint64_t)TOTK_INBOX_EVERY * NSEC_PER_SEC, 60ull * NSEC_PER_SEC);
    totk_inbox_timer = timer;
    dispatch_resume(timer);
}
#elif defined(GAME_TMNT)
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <sys/sysctl.h>
#include <TargetConditionals.h>
#include "totk_shader_contrib.h"   /* totk_contrib_read, _side, _retire, _due, _reminded, _never */
#include "include/totk_ui_lang.h"   /* TOTK_UI */

#ifndef TOTK_CONTRIB_INBOX
#define TOTK_CONTRIB_INBOX "" /* Enable only after the website registers tmnt. */   /* empty: nothing is sent and nothing is asked */
#endif
#ifndef GAME_INBOX_ID
#define GAME_INBOX_ID "tmnt"    /* the game's id in the inbox (its lib/validate.js GAMES) */
#endif
#define TOTK_INBOX_CHUNK 2000           /* rows per request (the inbox takes 5,000; a row is about 1.2 KB at most) */
#define TOTK_INBOX_FIRST 20             /* seconds after start: the game's own start-up goes first */
#define TOTK_INBOX_EVERY (60 * 60)      /* then every hour, for the rows play adds (user 2026-11-10) */
#define TOTK_INBOX_TIMEOUT 60.0

static inline BOOL totk_inbox_configured(void) { return TOTK_CONTRIB_INBOX[0] != 0; }

/* The player's choice: @"auto", @"off", or nil when not asked yet. */
static inline NSString *totk_inbox_choice(NSString *path) {
    if (!path) return nil;
    NSString *v = [[NSString stringWithContentsOfFile:totk_contrib_side(path, @"upload") encoding:NSUTF8StringEncoding error:nil]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return [v isEqualToString:@"auto"] || [v isEqualToString:@"off"] ? v : nil;
}
static inline void totk_inbox_choose(NSString *path, BOOL on) {
    if (!path) return;
    NSError *error = nil;
    if (![(on ? @"auto\n" : @"off\n") writeToFile:totk_contrib_side(path, @"upload") atomically:YES encoding:NSUTF8StringEncoding error:&error])
        fprintf(stderr, "[shader-inbox] cannot keep the choice: %s\n", error.localizedDescription.UTF8String);
}
/* The answer goes along when the contribution file changes folders (the launcher's contrib_file: MNG Launcher's folder, a
   checkout's, or the data folder while that one is gone): it lies beside the file, so a player who had answered was asked
   again (2026-12-31). An answer given in the new folder stays. */
static inline void totk_inbox_carry_choice(NSString *from, NSString *to) {
    NSString *choice = totk_inbox_choice(to) ? nil : totk_inbox_choice(from);
    if (choice && to) totk_inbox_choose(to, [choice isEqualToString:@"auto"]);
}

/* The one question, Mac and iOS alike: title, text and the answers in order (auto, never). */
typedef enum { TOTK_INBOX_AUTO = 0, TOTK_INBOX_NEVER = 1 } totk_inbox_answer_t;
static inline NSString *totk_inbox_prompt_title(void) {
    return @(TOTK_UI("期待你的贡献！", "We would love your contribution!"));
}
static inline NSString *totk_inbox_prompt_text(void) {
    return @(TOTK_UI(
        "选“贡献着色器”后，游戏会自动贡献着色器，不再打扰游玩体验。只发送着色器和管线的标识、游戏和 App 版本、设备型号和系统版本号，以及一个随机编号，不含游戏内容、存档或个人信息。随时可以在“设置”里关闭。",
        "With \"Contribute shaders\" the game contributes new shaders on its own and never interrupts your play. Only shader and pipeline identifiers, the game and app versions, the device model and system version, and a random id are sent: no game data, saves or personal information. You can turn it off in Settings at any time."));
}
static inline NSArray<NSString *> *totk_inbox_prompt_answers(void) {
    return @[@(TOTK_UI("贡献着色器", "Contribute shaders")), @(TOTK_UI("不贡献", "Don't contribute"))];
}

/* Whether the question is due: at the first start that has not chosen yet, whatever the file holds (user 2026-11-10: it
   waited for TOTK_CONTRIB_STEP rows before, so a player whose game met few new shaders was never asked and the Settings
   switch stayed off with nothing to show). 0 when nothing is to be asked: no contribution file path, no inbox, already
   chosen, or "never" from the older reminder ("Don't remind me again", totk_contrib_never). */
static inline NSUInteger totk_inbox_should_ask(NSString *path) {
    if (!path || !totk_inbox_configured() || totk_inbox_choice(path)) return 0;
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
    return [last hasPrefix:@"never"] ? 0 : 1;
}

/* Keeps the player's answer, either way never asked again: auto uploads from now on; never uploads nothing. */
static inline void totk_inbox_answer(NSString *path, totk_inbox_answer_t answer) {
    totk_inbox_choose(path, answer == TOTK_INBOX_AUTO);
    if (answer == TOTK_INBOX_NEVER) totk_contrib_never(path);
}

/* A random id for this contribution file, made once: the inbox counts a row once per install. Nothing about the device. */
static inline NSString *totk_inbox_install(NSString *path) {
    NSString *file = totk_contrib_side(path, @"install");
    NSString *id_ = [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil]
                     stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (id_.length == 36) return id_;
    id_ = NSUUID.UUID.UUIDString.lowercaseString;
    return [id_ writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil] ? id_ : nil;
}

/* The app's build as the inbox records it: the commit it was built from (build_app.py MNGSourceCommit), else its
   CFBundleVersion, else "dev"; in the characters the inbox takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}

/* How many rows the inbox has taken from this file (.<name>.sent, a count kept by totk_inbox_send): the settings page shows
   it as what the player has contributed. Rows the app itself serves also leave the file (the done file), so that file is
   not this number. */
static inline NSUInteger totk_inbox_sent(NSString *path) {
    NSString *v = path ? [NSString stringWithContentsOfFile:totk_contrib_side(path, @"sent") encoding:NSUTF8StringEncoding error:nil] : nil;
    return v ? (NSUInteger)strtoull(v.UTF8String, NULL, 10) : 0;
}
static inline void totk_inbox_count_sent(NSString *path, NSUInteger rows) {
    if (!path || !rows) return;
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)(totk_inbox_sent(path) + rows)]
        writeToFile:totk_contrib_side(path, @"sent") atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

/* Claims the contribution file for this game before the game starts (the launcher, the iPhone / iPad app): the game gets
   the id (TOTK_CONTRIB_GAME_ID) and writes only to a file of it, the upload sends only such a file (totk_contrib_owner). A
   file there of another game, or of none (written before 2026-11-12, when a file could hold several games' rows), moves
   aside to <file>.of-<game>-<time> / <file>.unclaimed-<time> with its done and pruned files, never sent; the game starts a
   new one. Returns the path. */
static inline NSString *totk_inbox_claim(NSString *path) {
    setenv("TOTK_CONTRIB_GAME_ID", GAME_INBOX_ID, 1);
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!path || ![fm fileExistsAtPath:path]) return path;
    NSString *owner = totk_contrib_owner(path);
    if ([owner isEqualToString:@GAME_INBOX_ID]) return path;
    NSDateFormatter *time = [NSDateFormatter new];
    time.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    time.dateFormat = @"yyyyMMdd-HHmmss";
    NSString *aside = [NSString stringWithFormat:@"%@.%@-%@", path, owner.length ? [@"of-" stringByAppendingString:owner] : @"unclaimed",
                       [time stringFromDate:NSDate.date]];
    NSError *error = nil;
    if (![fm moveItemAtPath:path toPath:aside error:&error]) {   /* still never written to nor sent: its id is not this game's */
        fprintf(stderr, "[shader-contrib] %s is not " GAME_INBOX_ID "'s and could not be moved aside: %s\n", path.UTF8String,
                error.localizedDescription.UTF8String);
        return path;
    }
    for (NSString *ext in @[@"done", @"pruned"]) {
        NSString *side = totk_contrib_side(path, ext);
        if ([fm fileExistsAtPath:side]) [fm moveItemAtPath:side toPath:totk_contrib_side(aside, ext) error:nil];
    }
    fprintf(stderr, "[shader-contrib] %s was %s: moved to %s, never sent; " GAME_INBOX_ID " starts a new one\n", path.UTF8String,
            owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's", aside.lastPathComponent.UTF8String);
    return path;
}

/* One request: the HTTP status, or 0 when none came (no network, timeout). */
static inline NSInteger totk_inbox_post(NSDictionary *body) {
    NSData *json = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    if (!json) return 0;
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@TOTK_CONTRIB_INBOX]
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:TOTK_INBOX_TIMEOUT];
    request.HTTPMethod = @"POST";
    request.HTTPBody = json;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    __block NSInteger status = 0;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) fprintf(stderr, "[shader-inbox] not sent: %s\n", error.localizedDescription.UTF8String);
        else status = [(NSHTTPURLResponse *)response statusCode];
        if (status && status != 200)
            fprintf(stderr, "[shader-inbox] HTTP %ld: %.*s\n", (long)status, (int)MIN(data.length, (NSUInteger)300), (const char *)data.bytes);
        dispatch_semaphore_signal(done);
    }] resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);   // the task's own timeout ends it
    return status;
}

/* Sends what the file holds, a chunk at a time; returns the rows the inbox took. Stops at the first chunk not taken. */
static inline NSUInteger totk_inbox_send(NSString *path, NSString *platform) {
    if (!path || !totk_inbox_configured()) return 0;
    NSString *owner = totk_contrib_owner(path);   /* only this game's file (totk_inbox_claim): never another game's rows */
    if (![owner isEqualToString:@GAME_INBOX_ID]) {
        if ([NSFileManager.defaultManager fileExistsAtPath:path])
            fprintf(stderr, "[shader-inbox] %s is %s, not " GAME_INBOX_ID "'s: not sent\n", path.UTF8String,
                    owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's");
        return 0;
    }
    NSArray<NSString *> *rows = [totk_contrib_read(path).allObjects sortedArrayUsingSelector:@selector(compare:)];
    NSString *install = rows.count ? totk_inbox_install(path) : nil;
    if (!install) return 0;
    NSUInteger taken = 0;
    for (NSUInteger at = 0; at < rows.count; at += TOTK_INBOX_CHUNK) {
        NSArray<NSString *> *chunk = [rows subarrayWithRange:NSMakeRange(at, MIN((NSUInteger)TOTK_INBOX_CHUNK, rows.count - at))];
        NSMutableDictionary *body = [@{@"schema": @1, @"game": @GAME_INBOX_ID, @"install": install,
                                       @"game_version": @TOTK_GAME_VERSION, @"app_build": totk_inbox_build(),
                                       @"platform": platform, @"os": totk_inbox_os(), @"rows": chunk} mutableCopy];
        NSString *device = totk_inbox_device();
        if (device) body[@"device"] = device;
        NSInteger status = totk_inbox_post(body);
        if (status != 200) break;
        taken += totk_contrib_retire(path, [NSSet setWithArray:chunk]);   // malformed rows too: the inbox never takes them
    }
    if (taken) { totk_inbox_count_sent(path, taken); fprintf(stderr, "[shader-inbox] sent %lu rows\n", (unsigned long)taken); }
    return taken;
}

/* Starts the sending, once per process, when the player chose "auto" (platform: @"mac" or @"ios"); called again when the
   Settings switch turns it on during play. Each round checks the choice, so turning it off stops the sending. */
/* One timer for the whole process: the launcher and the settings panel (two files including this header) share it. */
__attribute__((weak)) dispatch_source_t totk_inbox_timer;
static inline void totk_inbox_start(NSString *path, NSString *platform) {
    if (totk_inbox_timer || !path || !totk_inbox_configured() || ![totk_inbox_choice(path) isEqualToString:@"auto"]) return;
    dispatch_queue_t queue = dispatch_queue_create("org.macnativegames.shader-inbox",
                                                   dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    NSString *file = [path copy], *where = [platform copy];
    dispatch_source_set_event_handler(timer, ^{ @autoreleasepool {   /* the Settings switch may have turned it off since */
        if ([totk_inbox_choice(file) isEqualToString:@"auto"]) totk_inbox_send(file, where); } });
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)TOTK_INBOX_FIRST * NSEC_PER_SEC),
                              (uint64_t)TOTK_INBOX_EVERY * NSEC_PER_SEC, 60ull * NSEC_PER_SEC);
    totk_inbox_timer = timer;
    dispatch_resume(timer);
}
#else
#import <Foundation/Foundation.h>
#include <stdio.h>
#if defined(GAME_EOW)
#include <stdlib.h>
#endif
#include <sys/sysctl.h>
#include <TargetConditionals.h>
#if defined(GAME_EOW)
#include "totk_shader_contrib.h"    /* totk_contrib_path: the settings panel's 访问主页 asks it (none here: no pseudonym) */
#else
#include "totk_shader_contrib.h"   /* totk_contrib_read, _side, _retire, _due, _reminded, _never */
#endif
#include "include/totk_ui_lang.h"   /* TOTK_UI */

#if defined(GAME_EOW)
#ifndef GAME_INBOX_ID
#define GAME_INBOX_ID "eow"   /* the game's id at the site: MNG Launcher's (tools/builder/games.py EOW.id) */
#endif
#else
#ifndef TOTK_CONTRIB_INBOX
#define TOTK_CONTRIB_INBOX "https://mac-native-games.com/v1/contrib"   /* empty: nothing is sent and nothing is asked */
#endif
#ifndef GAME_INBOX_ID
#if defined(GAME_ACNH)
#define GAME_INBOX_ID "acnh"       /* the game's id in the inbox (its lib/validate.js GAMES) */
#else
#if defined(GAME_ODYSSEY)
#define GAME_INBOX_ID "odyssey"    /* the game's id in the inbox (its lib/validate.js GAMES) */
#elif defined(GAME_MK8DX)
#define GAME_INBOX_ID "mk8dx"      /* the game's id in the inbox (its lib/validate.js GAMES) */
#else
#if defined(GAME_P5R)
#define GAME_INBOX_ID "p5r"        /* the game's id in the inbox (its lib/validate.js GAMES) */
#elif defined(GAME_W3)
#define GAME_INBOX_ID "w3"         /* the game's id in the inbox (its lib/validate.js GAMES) */
#else
#if defined(GAME_HWDEX)
#define GAME_INBOX_ID "hwdex"       /* the game's id in the inbox (its lib/validate.js GAMES) */
#else
#if defined(GAME_JAMBOREE)
#define GAME_INBOX_ID "jamboree"
#else
#define GAME_INBOX_ID "aocx"       /* the game's id in the inbox (its lib/validate.js GAMES) */
#endif
#endif
#endif
#endif
#endif
#endif
#define TOTK_INBOX_CHUNK 2000           /* rows per request (the inbox takes 5,000; a row is about 1.2 KB at most) */
#define TOTK_INBOX_FIRST 20             /* seconds after start: the game's own start-up goes first */
#define TOTK_INBOX_EVERY (60 * 60)      /* then every hour, for the rows play adds (user 2026-11-10) */
#define TOTK_INBOX_TIMEOUT 60.0

static inline BOOL totk_inbox_configured(void) { return TOTK_CONTRIB_INBOX[0] != 0; }

/* The player's choice: @"auto", @"off", or nil when not asked yet. */
static inline NSString *totk_inbox_choice(NSString *path) {
    if (!path) return nil;
    NSString *v = [[NSString stringWithContentsOfFile:totk_contrib_side(path, @"upload") encoding:NSUTF8StringEncoding error:nil]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return [v isEqualToString:@"auto"] || [v isEqualToString:@"off"] ? v : nil;
}
static inline void totk_inbox_choose(NSString *path, BOOL on) {
    if (!path) return;
    NSError *error = nil;
    if (![(on ? @"auto\n" : @"off\n") writeToFile:totk_contrib_side(path, @"upload") atomically:YES encoding:NSUTF8StringEncoding error:&error])
        fprintf(stderr, "[shader-inbox] cannot keep the choice: %s\n", error.localizedDescription.UTF8String);
}
/* The answer goes along when the contribution file changes folders (the launcher's contrib_file: MNG Launcher's folder, a
   checkout's, or the data folder while that one is gone): it lies beside the file, so a player who had answered was asked
   again (2026-12-31). An answer given in the new folder stays. */
static inline void totk_inbox_carry_choice(NSString *from, NSString *to) {
    NSString *choice = totk_inbox_choice(to) ? nil : totk_inbox_choice(from);
    if (choice && to) totk_inbox_choose(to, [choice isEqualToString:@"auto"]);
}

/* The one question, Mac and iOS alike: title, text and the answers in order (auto, never). */
typedef enum { TOTK_INBOX_AUTO = 0, TOTK_INBOX_NEVER = 1 } totk_inbox_answer_t;
static inline NSString *totk_inbox_prompt_title(void) {
    return @(TOTK_UI("期待你的贡献！", "We would love your contribution!"));
}
static inline NSString *totk_inbox_prompt_text(void) {
    return @(TOTK_UI(
        "选“贡献着色器”后，游戏会自动贡献着色器，不再打扰游玩体验。只发送着色器和管线的标识、游戏和 App 版本、设备型号和系统版本号，以及一个随机编号，不含游戏内容、存档或个人信息。随时可以在“设置”里关闭。",
        "With \"Contribute shaders\" the game contributes new shaders on its own and never interrupts your play. Only shader and pipeline identifiers, the game and app versions, the device model and system version, and a random id are sent: no game data, saves or personal information. You can turn it off in Settings at any time."));
}
static inline NSArray<NSString *> *totk_inbox_prompt_answers(void) {
    return @[@(TOTK_UI("贡献着色器", "Contribute shaders")), @(TOTK_UI("不贡献", "Don't contribute"))];
}

/* Whether the question is due: at the first start that has not chosen yet, whatever the file holds (user 2026-11-10: it
   waited for TOTK_CONTRIB_STEP rows before, so a player whose game met few new shaders was never asked and the Settings
   switch stayed off with nothing to show). 0 when nothing is to be asked: no contribution file path, no inbox, already
   chosen, or "never" from the older reminder ("Don't remind me again", totk_contrib_never). */
static inline NSUInteger totk_inbox_should_ask(NSString *path) {
    if (!path || !totk_inbox_configured() || totk_inbox_choice(path)) return 0;
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
    return [last hasPrefix:@"never"] ? 0 : 1;
}

/* Keeps the player's answer, either way never asked again: auto uploads from now on; never uploads nothing. */
static inline void totk_inbox_answer(NSString *path, totk_inbox_answer_t answer) {
    totk_inbox_choose(path, answer == TOTK_INBOX_AUTO);
    if (answer == TOTK_INBOX_NEVER) totk_contrib_never(path);
}
#endif

#if defined(GAME_EOW)
/* Where the board's random id is kept (games/totk): MacNativeGames/leaderboard-id.txt, the folder above the game's
   (TOTK_BOARD_DIR, which the launcher names; runtime/board_upload.h totk_board_id makes and moves it). nil without that
   folder (a development run). */
static inline NSString *totk_leaderboard_id_file(void) {
    const char *e = getenv("TOTK_BOARD_DIR");
    return e && *e ? [@(e).stringByDeletingLastPathComponent stringByAppendingPathComponent:@"leaderboard-id.txt"] : nil;
}

/* The app's build as the site records it: the commit it was built from (MNGSourceCommit), else its CFBundleVersion, else
   "dev"; in the characters the site takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}
#else
/* Where the board's random id is kept (games/totk): MacNativeGames/leaderboard-id.txt, the folder above the game's
   (TOTK_BOARD_DIR, which the launcher names; runtime/board_upload.h totk_board_id makes and moves it). nil without that
   folder (a development run). The shader rows do not carry it here: Odyssey's upload sends what it sent before. */
static inline NSString *totk_leaderboard_id_file(void) {
    const char *e = getenv("TOTK_BOARD_DIR");
    return e && *e ? [@(e).stringByDeletingLastPathComponent stringByAppendingPathComponent:@"leaderboard-id.txt"] : nil;
}

/* A random id for this contribution file, made once: the inbox counts a row once per install. Nothing about the device. */
static inline NSString *totk_inbox_install(NSString *path) {
    NSString *file = totk_contrib_side(path, @"install");
    NSString *id_ = [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil]
                     stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (id_.length == 36) return id_;
    id_ = NSUUID.UUID.UUIDString.lowercaseString;
    return [id_ writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil] ? id_ : nil;
}

/* The app's build as the inbox records it: the commit it was built from (build_app.py MNGSourceCommit), else its
   CFBundleVersion, else "dev"; in the characters the inbox takes. */
static inline NSString *totk_inbox_build(void) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSString *v = [info[@"MNGSourceCommit"] isKindOfClass:NSString.class] ? info[@"MNGSourceCommit"] : nil;
    if (!v.length && [info[@"CFBundleVersion"] isKindOfClass:NSString.class]) v = info[@"CFBundleVersion"];
    NSString *clean = [[(v.length ? v : @"dev") componentsSeparatedByCharactersInSet:
                        [NSCharacterSet characterSetWithCharactersInString:
                         @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-"].invertedSet] componentsJoinedByString:@""];
    return clean.length ? [clean substringToIndex:MIN(clean.length, (NSUInteger)64)] : @"dev";
}

/* The device's model identifier: "Mac16,1" (hw.model) on a Mac, "iPhone17,1" / "iPad16,3" (hw.machine) on iOS; nil if
   unknown. A model, not the device: every Mac of that model reports the same. */
static inline NSString *totk_inbox_device(void) {
#if TARGET_OS_IPHONE
    const char *name = "hw.machine";
#else
    const char *name = "hw.model";
#endif
    char value[64] = {0}; size_t size = sizeof value - 1;
    return sysctlbyname(name, value, &size, NULL, 0) == 0 && value[0] ? @(value) : nil;
}

/* "macOS 26.5.2", "iOS 26.1" or "iPadOS 26.1". */
static inline NSString *totk_inbox_os(void) {
    NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
#if TARGET_OS_IPHONE
    NSString *device = totk_inbox_device();
    NSString *system = [device hasPrefix:@"iPad"] ? @"iPadOS" : @"iOS";
#else
    NSString *system = @"macOS";
#endif
    return [NSString stringWithFormat:@"%@ %ld.%ld.%ld", system, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion];
}

/* How many rows the inbox has taken from this file (.<name>.sent, a count kept by totk_inbox_send): the settings page shows
   it as what the player has contributed. Rows the app itself serves also leave the file (the done file), so that file is
   not this number. */
static inline NSUInteger totk_inbox_sent(NSString *path) {
    NSString *v = path ? [NSString stringWithContentsOfFile:totk_contrib_side(path, @"sent") encoding:NSUTF8StringEncoding error:nil] : nil;
    return v ? (NSUInteger)strtoull(v.UTF8String, NULL, 10) : 0;
}
static inline void totk_inbox_count_sent(NSString *path, NSUInteger rows) {
    if (!path || !rows) return;
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)(totk_inbox_sent(path) + rows)]
        writeToFile:totk_contrib_side(path, @"sent") atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

/* Claims the contribution file for this game before the game starts (the launcher, the iPhone / iPad app): the game gets
   the id (TOTK_CONTRIB_GAME_ID) and writes only to a file of it, the upload sends only such a file (totk_contrib_owner). A
   file there of another game, or of none (written before 2026-11-12, when a file could hold several games' rows), moves
   aside to <file>.of-<game>-<time> / <file>.unclaimed-<time> with its done and pruned files, never sent; the game starts a
   new one. Returns the path. */
static inline NSString *totk_inbox_claim(NSString *path) {
    setenv("TOTK_CONTRIB_GAME_ID", GAME_INBOX_ID, 1);
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!path || ![fm fileExistsAtPath:path]) return path;
    NSString *owner = totk_contrib_owner(path);
    if ([owner isEqualToString:@GAME_INBOX_ID]) return path;
    NSDateFormatter *time = [NSDateFormatter new];
    time.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    time.dateFormat = @"yyyyMMdd-HHmmss";
    NSString *aside = [NSString stringWithFormat:@"%@.%@-%@", path, owner.length ? [@"of-" stringByAppendingString:owner] : @"unclaimed",
                       [time stringFromDate:NSDate.date]];
    NSError *error = nil;
    if (![fm moveItemAtPath:path toPath:aside error:&error]) {   /* still never written to nor sent: its id is not this game's */
        fprintf(stderr, "[shader-contrib] %s is not " GAME_INBOX_ID "'s and could not be moved aside: %s\n", path.UTF8String,
                error.localizedDescription.UTF8String);
        return path;
    }
    for (NSString *ext in @[@"done", @"pruned"]) {
        NSString *side = totk_contrib_side(path, ext);
        if ([fm fileExistsAtPath:side]) [fm moveItemAtPath:side toPath:totk_contrib_side(aside, ext) error:nil];
    }
    fprintf(stderr, "[shader-contrib] %s was %s: moved to %s, never sent; " GAME_INBOX_ID " starts a new one\n", path.UTF8String,
            owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's", aside.lastPathComponent.UTF8String);
    return path;
}

/* One request: the HTTP status, or 0 when none came (no network, timeout). */
static inline NSInteger totk_inbox_post(NSDictionary *body) {
    NSData *json = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    if (!json) return 0;
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@TOTK_CONTRIB_INBOX]
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:TOTK_INBOX_TIMEOUT];
    request.HTTPMethod = @"POST";
    request.HTTPBody = json;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    __block NSInteger status = 0;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) fprintf(stderr, "[shader-inbox] not sent: %s\n", error.localizedDescription.UTF8String);
        else status = [(NSHTTPURLResponse *)response statusCode];
        if (status && status != 200)
            fprintf(stderr, "[shader-inbox] HTTP %ld: %.*s\n", (long)status, (int)MIN(data.length, (NSUInteger)300), (const char *)data.bytes);
        dispatch_semaphore_signal(done);
    }] resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);   // the task's own timeout ends it
    return status;
}

/* Sends what the file holds, a chunk at a time; returns the rows the inbox took. Stops at the first chunk not taken. */
static inline NSUInteger totk_inbox_send(NSString *path, NSString *platform) {
    if (!path || !totk_inbox_configured()) return 0;
    NSString *owner = totk_contrib_owner(path);   /* only this game's file (totk_inbox_claim): never another game's rows */
    if (![owner isEqualToString:@GAME_INBOX_ID]) {
        if ([NSFileManager.defaultManager fileExistsAtPath:path])
            fprintf(stderr, "[shader-inbox] %s is %s, not " GAME_INBOX_ID "'s: not sent\n", path.UTF8String,
                    owner.length ? [NSString stringWithFormat:@"%@'s", owner].UTF8String : "no game's");
        return 0;
    }
    NSArray<NSString *> *rows = [totk_contrib_read(path).allObjects sortedArrayUsingSelector:@selector(compare:)];
    NSString *install = rows.count ? totk_inbox_install(path) : nil;
    if (!install) return 0;
    NSUInteger taken = 0;
    for (NSUInteger at = 0; at < rows.count; at += TOTK_INBOX_CHUNK) {
        NSArray<NSString *> *chunk = [rows subarrayWithRange:NSMakeRange(at, MIN((NSUInteger)TOTK_INBOX_CHUNK, rows.count - at))];
        NSMutableDictionary *body = [@{@"schema": @1, @"game": @GAME_INBOX_ID, @"install": install,
                                       @"game_version": @TOTK_GAME_VERSION, @"app_build": totk_inbox_build(),
                                       @"platform": platform, @"os": totk_inbox_os(), @"rows": chunk} mutableCopy];
        NSString *device = totk_inbox_device();
        if (device) body[@"device"] = device;
        NSInteger status = totk_inbox_post(body);
        if (status != 200) break;
        taken += totk_contrib_retire(path, [NSSet setWithArray:chunk]);   // malformed rows too: the inbox never takes them
    }
    if (taken) { totk_inbox_count_sent(path, taken); fprintf(stderr, "[shader-inbox] sent %lu rows\n", (unsigned long)taken); }
    return taken;
}

/* Starts the sending, once per process, when the player chose "auto" (platform: @"mac" or @"ios"); called again when the
   Settings switch turns it on during play. Each round checks the choice, so turning it off stops the sending. */
/* One timer for the whole process: the launcher and the settings panel (two files including this header) share it. */
__attribute__((weak)) dispatch_source_t totk_inbox_timer;
static inline void totk_inbox_start(NSString *path, NSString *platform) {
    if (totk_inbox_timer || !path || !totk_inbox_configured() || ![totk_inbox_choice(path) isEqualToString:@"auto"]) return;
    dispatch_queue_t queue = dispatch_queue_create("org.macnativegames.shader-inbox",
                                                   dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    NSString *file = [path copy], *where = [platform copy];
    dispatch_source_set_event_handler(timer, ^{ @autoreleasepool {   /* the Settings switch may have turned it off since */
        if ([totk_inbox_choice(file) isEqualToString:@"auto"]) totk_inbox_send(file, where); } });
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)TOTK_INBOX_FIRST * NSEC_PER_SEC),
                              (uint64_t)TOTK_INBOX_EVERY * NSEC_PER_SEC, 60ull * NSEC_PER_SEC);
    totk_inbox_timer = timer;
    dispatch_resume(timer);
}
#endif
#endif
#endif
