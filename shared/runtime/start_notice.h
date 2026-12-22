/* A start that ends over the player's own files: the reason names the file, and the player reads it on the screen.

   Why: one player started Breath of the Wild 20 times in five minutes with a mods folder that no longer matched its
   manifest (crash reports 1080-1099, 2026-12-21), another one Tears of the Kingdom twice (1137, 1138). The app was gone
   after 0.4 s; the reason, "RomFS overlay file missing or wrong size", was only in the log, which players have off, and
   named no file.

   overlay_file_check(): one file of an overlay folder against its line in manifest.tsv, for every copy of romfs.c.

   start_notice_on(zh, en) ... start_notice_off(): around the code that reads files the player put there (the mods
   folder, TOTK_PCHTXT). An end of the process inside it (runtime_fail, mng_fail) first leaves its reason in the log as
   every end does (exit_reason.h), then shows macOS's own notice: what the player can do, then the reason. macOS draws it
   from another process, so it stays on the screen after the game has ended. Only for the thread that switched it on, and
   only in a game the player opened (the app's launcher sets TOTK_SLOT_OWNER=user): a test run, a tool or a probe shows
   nothing. iOS has no such notice: there the reason is in the log only. */
#ifndef MNG_START_NOTICE_H
#define MNG_START_NOTICE_H
#include <CoreFoundation/CoreFoundation.h>
#include <TargetConditionals.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "exit_reason.h"

_Noreturn void runtime_fail(const char *message);

static const char *start_notice_advice[2];   /* what the player can do: Chinese, English */
static pthread_t start_notice_thread;

/* the host's own text is Chinese on a Mac in Chinese (totk_ui_lang.h and its copies, one name per game) */
static inline int start_notice_chinese(void) {
    const char *set = getenv("TOTK_UI_LANG");
    if (!set || !*set) set = getenv("PSV_UI_LANG");
    if (set && *set) return !strncmp(set, "zh", 2);
    char language[16] = {0};
    CFLocaleRef locale = CFLocaleCopyCurrent();
    CFStringRef value = (CFStringRef)CFLocaleGetValue(locale, kCFLocaleLanguageCode);
    if (value) CFStringGetCString(value, language, sizeof language, kCFStringEncodingUTF8);
    CFRelease(locale);
    return !strcmp(language, "zh");
}

/* mng_exit_notice_hook: the reason is on the disk, the process is about to end (nothing here is released) */
static inline void start_notice_show(const char *reason) {
    const char *owner = getenv("TOTK_SLOT_OWNER");
    if (!owner || strcmp(owner, "user") || !pthread_equal(pthread_self(), start_notice_thread)) return;
#if !TARGET_OS_IPHONE
    int zh = start_notice_chinese();
    CFBundleRef app = CFBundleGetMainBundle();
    CFTypeRef name = app ? CFBundleGetValueForInfoDictionaryKey(app, CFSTR("CFBundleDisplayName")) : NULL;
    if (app && !name) name = CFBundleGetValueForInfoDictionaryKey(app, kCFBundleNameKey);
    if (!name || CFGetTypeID(name) != CFStringGetTypeID()) name = CFStringCreateWithCString(NULL, getprogname(), kCFStringEncodingUTF8);
    CFStringRef advice = CFStringCreateWithCString(NULL, start_notice_advice[!zh], kCFStringEncodingUTF8);
    CFStringRef why = CFStringCreateWithCString(NULL, reason, kCFStringEncodingUTF8);
    CFStringRef title = CFStringCreateWithFormat(NULL, NULL, zh ? CFSTR("“%@”没能启动") : CFSTR("“%@” could not start"), name ? name : CFSTR("MacNativeGames"));
    CFStringRef text = CFStringCreateWithFormat(NULL, NULL, zh ? CFSTR("%@\n\n原因：%@") : CFSTR("%@\n\nReason: %@"), advice ? advice : CFSTR(""), why ? why : CFSTR("?"));
    SInt32 failed = title && text ? CFUserNotificationDisplayNotice(0, kCFUserNotificationStopAlertLevel, NULL, NULL, NULL, title, text, NULL) : -1;
    if (failed) fprintf(stderr, "[start-notice] macOS did not show the notice (%d)\n", (int)failed);
#else
    (void)reason;
#endif
}

static inline void start_notice_on(const char *zh, const char *en) {
    start_notice_advice[0] = zh; start_notice_advice[1] = en;
    start_notice_thread = pthread_self();
    __atomic_store_n(&mng_exit_notice_hook, start_notice_show, __ATOMIC_RELEASE);
}
static inline void start_notice_off(void) { __atomic_store_n(&mng_exit_notice_hook, NULL, __ATOMIC_RELEASE); }

/* The player's mods folder: put in place by the Launcher's Mods page, or by hand with its manifest.tsv (docs/mods.md). */
static inline void start_notice_mods(const char *folder) {
    static char zh[1600], en[1600];
    snprintf(zh, sizeof zh,
             "游戏读取模组时停下了：模组文件夹和游戏现在的样子对不上。\n\n"
             "· 在 MNG Launcher 里装的模组：打开这个游戏的“模组”页，再点一次“应用模组”。\n"
             "· 自己放进去的文件：重新生成清单（manifest.tsv）。\n"
             "· 不用模组：把下面这个文件夹移走。\n\n%s", folder);
    snprintf(en, sizeof en,
             "The game stopped while it read your mods: the mods folder does not fit the game as it is now.\n\n"
             "• Mods from MNG Launcher: open this game's Mods page and click Apply mods again.\n"
             "• Files you put there yourself: make the list (manifest.tsv) again.\n"
             "• To play without mods: move this folder away.\n\n%s", folder);
    start_notice_on(zh, en);
}

/* One file of an overlay folder, open and of the size its line in manifest.tsv says; anything else ends the start with a
   reason that names it. */
static inline int overlay_file_check(const char *path, uint64_t size, struct stat *st) {
    char reason[900];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || fstat(fd, st)) snprintf(reason, sizeof reason, "RomFS overlay file missing or wrong size: %s cannot be opened (%s)", path, strerror(errno));
    else if ((uint64_t)st->st_size == size) return fd;
    else snprintf(reason, sizeof reason, "RomFS overlay file missing or wrong size: %s has %lld bytes, its manifest.tsv says %llu", path, (long long)st->st_size, (unsigned long long)size);
    if (fd >= 0) close(fd);
    runtime_fail(reason);
}
/* Its content is not the one of the manifest's SHA-256; what: the file, or "original" (the game's own, which the overlay
   was made for). */
_Noreturn static inline void overlay_content_fail(const char *what) {
    char reason[900];
    snprintf(reason, sizeof reason, "RomFS overlay integrity mismatch: %s has other content than its manifest.tsv says", what);
    runtime_fail(reason);
}
/* Two overlay folders (the app's and the player's) replace one file of the game. */
_Noreturn static inline void overlay_same_file_fail(const char *name, const char *first, const char *second) {
    char reason[900];
    snprintf(reason, sizeof reason, "RomFS overlay: two overlays replace the same file %s: %s and %s", name, first, second);
    runtime_fail(reason);
}
#endif
