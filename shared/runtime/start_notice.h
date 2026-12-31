/* A start that ends over the player's own files, and an end over this Mac's memory or a GPU that stopped answering: the
   player reads on the screen what it was and what to do.

   Why: one player started Breath of the Wild 20 times in five minutes with a mods folder that no longer matched its
   manifest (crash reports 1080-1099, 2026-12-21), another one Tears of the Kingdom twice (1137, 1138). The app was gone
   after 0.4 s; the reason, "RomFS overlay file missing or wrong size", was only in the log, which players have off, and
   named no file.

   And the renderer's own ends (stop_notice_pool, stop_notice_gpu): 50 of the site's crash reports up to 2026-12-22 are a
   game that vanished because the Mac had no memory left for it (19) or can never give the block it asks for (31): one
   player opened Tears of the Kingdom NS2 seventeen times in twenty minutes on a Mac with 8 GB (1272-1282, 1284-1289).

   overlay_file_check(): one file of an overlay folder against its line in manifest.tsv, for every copy of romfs.c.

   start_notice_on(zh, en) ... start_notice_off(): around the code that reads files the player put there (the mods
   folder, a texture pack, TOTK_PCHTXT). An end of the process inside it (runtime_fail, mng_fail) first leaves its reason in
   the log as every end does (exit_reason.h), then shows macOS's own notice: what the player can do, then the reason. macOS draws it
   from another process, so it stays on the screen after the game has ended. Only for the thread that switched it on, and
   only in a game the player opened (the app's launcher sets TOTK_SLOT_OWNER=user): a test run, a tool or a probe shows
   nothing. iOS has no such notice: there the reason is in the log only.

   stop_notice_pool(bytes, longest), stop_notice_gpu(out_of_memory): right before the renderer's call that ends the
   process, on the same thread. Their words carry the numbers the player can act on; the log keeps the renderer's own. */
#ifndef MNG_START_NOTICE_H
#define MNG_START_NOTICE_H
#include <CoreFoundation/CoreFoundation.h>
#include <TargetConditionals.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include "exit_reason.h"

_Noreturn void runtime_fail(const char *message);

/* What this thread's end tells the player, NULL: nothing. Each thread has its own: another one can end the game while
   this one's crash report is still being written (the GPU watchdog, in the report of a stop for want of memory). */
enum { NOTICE_START_REASON, NOTICE_START, NOTICE_STOPPED };   /* could not start, with the log's reason or without; has stopped */
static _Thread_local struct { const char *zh, *en; int kind; } start_notice_now;
#ifndef NOTICE_SECONDS
#define NOTICE_SECONDS 5
#endif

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
    const char *owner = mng_slot_owner();
    if (!owner || strcmp(owner, "user") || !start_notice_now.zh) return;
#if !TARGET_OS_IPHONE
    int zh = start_notice_chinese(), kind = start_notice_now.kind;
    CFBundleRef app = CFBundleGetMainBundle();
    CFTypeRef name = app ? CFBundleGetValueForInfoDictionaryKey(app, CFSTR("CFBundleDisplayName")) : NULL;
    if (app && !name) name = CFBundleGetValueForInfoDictionaryKey(app, kCFBundleNameKey);
    if (!name || CFGetTypeID(name) != CFStringGetTypeID()) name = CFStringCreateWithCString(NULL, getprogname(), kCFStringEncodingUTF8);
    CFStringRef advice = CFStringCreateWithCString(NULL, zh ? start_notice_now.zh : start_notice_now.en, kCFStringEncodingUTF8);
    CFStringRef why = CFStringCreateWithCString(NULL, reason, kCFStringEncodingUTF8);
    CFStringRef title = CFStringCreateWithFormat(NULL, NULL, kind == NOTICE_STOPPED ? (zh ? CFSTR("“%@”停下了") : CFSTR("“%@” has stopped"))
                                                                                    : (zh ? CFSTR("“%@”没能启动") : CFSTR("“%@” could not start")),
                                                 name ? name : CFSTR("MacNativeGames"));
    CFStringRef text = kind != NOTICE_START_REASON ? advice
        : CFStringCreateWithFormat(NULL, NULL, zh ? CFSTR("%@\n\n原因：%@") : CFSTR("%@\n\nReason: %@"), advice ? advice : CFSTR(""), why ? why : CFSTR("?"));
    /* The process ends even if macOS never answers: the renderer stops a game whose GPU hangs so that the whole Mac does not. */
    signal(SIGALRM, SIG_DFL);
    alarm(NOTICE_SECONDS);
    SInt32 failed = title && text ? CFUserNotificationDisplayNotice(0, kCFUserNotificationStopAlertLevel, NULL, NULL, NULL, title, text, NULL) : -1;
    alarm(0);
    if (failed) fprintf(stderr, "[start-notice] macOS did not show the notice (%d)\n", (int)failed);
    else __atomic_store_n(&mng_exit_told, 1, __ATOMIC_RELEASE);   /* no abort() after it: macOS's own window would cover it */
#else
    (void)reason;
#endif
}

static inline void start_notice_say(int kind, const char *zh, const char *en) {
    start_notice_now.zh = zh; start_notice_now.en = en; start_notice_now.kind = kind;
    __atomic_store_n(&mng_exit_notice_hook, start_notice_show, __ATOMIC_RELEASE);
}
static inline void start_notice_on(const char *zh, const char *en) { start_notice_say(NOTICE_START_REASON, zh, en); }
static inline void start_notice_off(void) {
    start_notice_now.zh = NULL;
    __atomic_store_n(&mng_exit_notice_hook, NULL, __ATOMIC_RELEASE);
}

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

/* The player's texture pack (TOTK_TEXTURE_PACK=1, docs/mods.md "Large texture packs"): its folder, or the setting that names it. */
static inline void start_notice_pack(const char *folder) {
    static char zh[1600], en[1600];
    snprintf(zh, sizeof zh,
             "游戏读取材质包时停下了。\n\n"
             "· 材质包放在移动硬盘上：接好硬盘，再开游戏。\n"
             "· 换过材质包，或者重新打包过游戏：用 install_texture_pack.py 重新安装材质包。\n"
             "· 先不用材质包：打开游戏时去掉 TOTK_TEXTURE_PACK=1。\n\n%s", folder);
    snprintf(en, sizeof en,
             "The game stopped while it read your texture pack.\n\n"
             "• The texture pack is on another disk: connect it, then open the game.\n"
             "• You changed the pack, or built the game again: install the pack again with install_texture_pack.py.\n"
             "• To play without the pack: open the game without TOTK_TEXTURE_PACK=1.\n\n%s", folder);
    start_notice_on(zh, en);
}

/* This Mac's memory in GB, the game's own size in MB, and what the Mac has left in MB: free and inactive pages, the crash
   log's "Mac free". */
static inline unsigned start_notice_memory_gb(void) {
    uint64_t bytes = 0; size_t size = sizeof bytes;
    return sysctlbyname("hw.memsize", &bytes, &size, NULL, 0) ? 0 : (unsigned)((bytes + (1u << 29)) >> 30);
}
static inline unsigned start_notice_game_mb(void) {
    task_vm_info_data_t vm; mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &count) == KERN_SUCCESS ? (unsigned)(vm.phys_footprint >> 20) : 0;
}
static inline unsigned start_notice_free_mb(void) {
    vm_statistics64_data_t vs; mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vs, &count) != KERN_SUCCESS) return UINT32_MAX;
    return (unsigned)(((uint64_t)vs.free_count + vs.inactive_count) * vm_kernel_page_size >> 20);
}
#if defined(GAME_OOT) || defined(GAME_BOTW190) || defined(GAME_BOTW2) || defined(GAME_TOTK2)   /* the games with that switch on their card, on by default (tools/builder_jobs/memory_saver.py) */
#define NOTICE_SAVER_ZH "· 在 MNG Launcher 里关掉过“开启省内存模式”的，把它打开。\n"
#define NOTICE_SAVER_EN "• If you switched off “Memory saver mode” in MNG Launcher, switch it on again.\n"
#else
#define NOTICE_SAVER_ZH ""
#define NOTICE_SAVER_EN ""
#endif
static inline void stop_notice_no_memory(void) {
    static _Thread_local char zh[900], en[900];
    unsigned all = start_notice_memory_gb(), game = start_notice_game_mb();
    snprintf(zh, sizeof zh,
             "这台 Mac 的内存用完了，显卡没法继续工作，游戏只好停下（这台 Mac 共 %u GB，游戏用了 %u MB）。\n\n"
             "再开游戏之前：\n· 关掉别的程序，特别是浏览器。\n· 游戏的设置里有分辨率的，选低一些。\n" NOTICE_SAVER_ZH
             "\n从上次存档的地方接着玩。", all, game);
    snprintf(en, sizeof en,
             "This Mac ran out of memory, its GPU could not go on, and the game had to stop (this Mac has %u GB, the game used %u MB).\n\n"
             "Before you play again:\n• Close other apps, the browser above all.\n• If the game's settings have a resolution, choose a lower one.\n" NOTICE_SAVER_EN
             "\nThe game goes on from your last save.", all, game);
    start_notice_say(NOTICE_STOPPED, zh, en);
}
/* Metal made no buffer over a memory pool of this many bytes; longest: the longest one it makes on this Mac. A pool longer
   than that never gets one, so this game does not start on this Mac at all (tools/mac_memory.py says so before a build). */
static inline void stop_notice_pool(uint64_t bytes, uint64_t longest) {
    static _Thread_local char zh[700], en[700];
    if (bytes <= longest) { stop_notice_no_memory(); return; }
    unsigned all = start_notice_memory_gb();
    snprintf(zh, sizeof zh,
             "这台 Mac 的内存不够开这个游戏：它要一整块 %llu MB 的内存，这台 Mac（共 %u GB）的显卡一块最多用 %llu MB。\n\n"
             "关掉别的程序也没有用，要用内存更大的 Mac。", (unsigned long long)(bytes >> 20), all, (unsigned long long)(longest >> 20));
    snprintf(en, sizeof en,
             "This Mac does not have the memory this game needs: it asks for one block of %llu MB, and the GPU of this Mac (%u GB in all) can use at most %llu MB in one block.\n\n"
             "Closing other apps does not help; it takes a Mac with more memory.", (unsigned long long)(bytes >> 20), all, (unsigned long long)(longest >> 20));
    start_notice_say(NOTICE_START, zh, en);
}
/* The GPU stopped: Metal said for want of memory, or it no longer answered. Of the 22 reports of such stops, 19 came from a
   Mac with less than 1,110 MB left, whatever Metal called it; the other three had 2 to 15 GB. */
enum { NOTICE_LITTLE_MB = 1200 };
static inline void stop_notice_gpu(int out_of_memory) {
    if (out_of_memory || start_notice_free_mb() < NOTICE_LITTLE_MB) { stop_notice_no_memory(); return; }
    start_notice_say(NOTICE_STOPPED,
                     "显卡没有反应了。游戏停了下来，免得整台 Mac 跟着卡死。\n\n再开一次游戏，从上次存档的地方接着玩。",
                     "The GPU stopped answering. The game ended so that the whole Mac would not hang with it.\n\nOpen the game again; it goes on from your last save.");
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
