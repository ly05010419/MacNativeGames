/* The controller's capture button takes a picture of the game's own frame (a Nintendo controller's square button below the
   D-pad, macOS's Share button, and the joypad gamepad.m's HID fallback reads): the next frame the renderer presents is
   copied on the present thread and saved off the main thread, so the picture is the game picture -- not the boot screen's
   text, the FPS box or the settings panel, none of which the game draws -- and the game never stops for it. The frame is
   the game's own, at the game's render resolution and without the letterbox bars; the window picture (bars and boxes
   included) stays with the diagnostics (wshot). Where it goes depends on the platform:
     - iPhone and iPad: the system photo library (Photos), in the album named after the game, the way a console's Capture
       button does;
     - a desktop (macOS, Windows, Linux): a folder, the Desktop until the settings panel's folder chooser names another
       one; TOTK_SCREENSHOT_DIR names one for a launch.
   Until the game shows a picture the request saves nothing and the note says so; a frame that never comes (a paused or
   hidden window presents nothing) gives the button back after SHOT_PENDING_MS, with a note of its own. The folder, its
   checks, the file name and the album's name are plain C, so tests/test_screenshot.c covers them without a window.
   frontend.m includes this before settings_panel.h, so the note sits above the game's own views. */
#pragma once
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "game_version.h"   /* GAME_NAME: the game whose frame it is (game_version.h is per binary) */

#if defined(GAME_FEFW)
/* The panel's texts follow the Mac's language (fefw_ui_lang.h), which this header is included after. */
#else
/* The panel's texts follow the Mac's language (totk_ui_lang.h), which this header is included after. */
#endif
#ifndef TOTK_UI
#define TOTK_UI(zh, en) (en)
#endif

/* The album the pictures join in the photo library (a phone), and the file the settings panel keeps its folder in on a
   desktop, next to controls.txt. The album is the running game's own name -- GAME_NAME, "Tears of the Kingdom" or
   "Breath of the Wild" -- so one definition names it for the library, the note and the panel's row. */
#define TOTK_SCREENSHOT_ALBUM GAME_NAME
#define TOTK_SCREENSHOT_SETTING "screenshot-dir.txt"
static char screenshot_folder_from_env[PATH_MAX];   /* a desktop's TOTK_SCREENSHOT_DIR, while it names one */

/* ---- The saved folder (a desktop) ----
   One word next to controls.txt, read and written through the runtime's own helpers (runtime.h's runtime_setting_word,
   runtime_setting_save and runtime_setting_remove, implemented in gamepad.m), which know the folder from TOTK_CONTROLS: a
   relative path in the file is from that settings folder, not from whatever folder the process was started in. A probe
   or a test that links this header without the runtime offers its own; the declarations are weak, so a build that lacks
   them links too and simply has no saved folder. */
extern int runtime_setting_word(const char *name, char *word, size_t size) __attribute__((weak));
extern void runtime_setting_save(const char *name, const char *word, const char *what) __attribute__((weak));
extern void runtime_setting_remove(const char *name) __attribute__((weak));

/* The saved folder, without the blanks and newline around it: 1 read, 0 none. */
__attribute__((unused)) static int screenshot_setting(char *out, size_t size) {
    if (!runtime_setting_word || !runtime_setting_word(TOTK_SCREENSHOT_SETTING, out, size)) return 0;
    size_t n = strlen(out);
    while (n && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ' || out[n - 1] == '\t')) out[--n] = 0;
    size_t skip = 0;
    while (out[skip] == ' ' || out[skip] == '\t') skip++;
    if (skip) memmove(out, out + skip, n - skip + 1);
    return 1;
}

/* The folder controls.txt lives in (TOTK_CONTROLS), where a relative path in the setting starts: 1 and the folder, 0 when
   there is none (a run started without the launcher has no settings folder, and no setting file either). */
__attribute__((unused)) static int screenshot_settings_folder(char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    if (!slash) { snprintf(out, size, "."); return 1; }   /* controls.txt in the working folder */
    if (slash == controls) { snprintf(out, size, "/"); return 1; }
    snprintf(out, size, "%.*s", (int)(slash - controls), controls);
    return 1;
}

/* A folder as typed: ~ is the home folder, an absolute path stands as it is, a relative one is from base. out holds
   PATH_MAX. */
__attribute__((unused)) static void screenshot_folder_expand(const char *set, const char *base, char *out, size_t size) {
    const char *home = getenv("HOME");
    if (set[0] == '~' && (set[1] == '/' || !set[1])) snprintf(out, size, "%s%s", home && *home ? home : "", set + 1);
    else if (set[0] == '/') snprintf(out, size, "%s", set);
    else snprintf(out, size, "%s/%s", base && *base ? base : ".", set);
}

/* ---- The folder in force (a desktop) ----
   TOTK_SCREENSHOT_DIR first (a leading ~ is the home folder), then the saved setting (a relative path there is from the
   settings folder), then the Desktop. out must hold PATH_MAX. */
__attribute__((unused)) static const char *screenshot_folder(char *out, size_t size) {
    char text[PATH_MAX], base[PATH_MAX];
    const char *set = getenv("TOTK_SCREENSHOT_DIR");
    if (set && *set) {   /* this launch's environment: it still decides first */
        snprintf(screenshot_folder_from_env, sizeof screenshot_folder_from_env, "%s", set);
        screenshot_folder_expand(set, getenv("HOME"), out, size);
        return out;
    }
    if (screenshot_setting(text, sizeof text) && text[0]) {
        screenshot_folder_expand(text, screenshot_settings_folder(base, sizeof base) ? base : getenv("HOME"), out, size);
        return out;
    }
    const char *home = getenv("HOME");
    snprintf(out, size, "%s/Desktop", home && *home ? home : ".");
    return out;
}

/* The folder the settings panel shows. */
__attribute__((unused)) static const char *screenshot_directory(char *out, size_t size) {
    return screenshot_folder(out, size);
}

/* ---- Why a picture cannot be saved ----
   The ordinary ways a save fails are told apart, each with its own short reason: the folder went away (an external disk
   unplugged, the folder renamed or deleted), a file sits at the path, the folder is not writable (a read-only disk,
   another account's folder, a sandbox that says no), the path is impossible, there is no room; and on a phone, no
   permission for the photo library, or a frame too large to store. The checks run before the write, and the write's own
   failure is reported too, because a folder that looks well can still refuse. */
enum {
    SHOT_OK = 0,
    SHOT_NO_FOLDER,     /* the folder is gone */
    SHOT_NOT_FOLDER,    /* a file of that name is in the way */
    SHOT_NO_PERMISSION, /* not writable by this account, or the sandbox refuses it */
    SHOT_PATH_LONG,     /* the path does not fit */
    SHOT_FULL,          /* no room */
    SHOT_NO_PHOTOS,     /* a phone: the photo library was not allowed */
    SHOT_TOO_LARGE,     /* a picture too large to save */
};

/* The reason, one short line; "" for SHOT_OK. The folder's own path is added by the caller. */
static const char *screenshot_problem_text(int problem) {
    switch (problem) {
    case SHOT_OK: return "";
    case SHOT_NO_FOLDER: return TOTK_UI("目录不存在", "folder not found");
    case SHOT_NOT_FOLDER: return TOTK_UI("所选路径不是文件夹", "not a folder");
    case SHOT_NO_PERMISSION: return TOTK_UI("没有写入权限", "no write permission");
    case SHOT_PATH_LONG: return TOTK_UI("路径过长", "path too long");
    case SHOT_FULL: return TOTK_UI("空间不足", "not enough space");
    case SHOT_NO_PHOTOS: return TOTK_UI("没有访问照片的权限", "no access to Photos");
    case SHOT_TOO_LARGE: return TOTK_UI("画面尺寸超出上限", "picture too large");
    default: return TOTK_UI("未知错误", "unknown error");
    }
}

/* Can a picture be written into folder under name (NULL when only the folder is judged)? 1 and the free bytes, or 0 and
   which of SHOT_* says why. */
static int screenshot_problem(const char *folder, const char *name, int *problem, uint64_t *free_bytes) {
    struct stat st;
    *problem = SHOT_OK;
    if (free_bytes) *free_bytes = 0;
    if (!folder || !*folder) { *problem = SHOT_NO_FOLDER; return 0; }
    if (strlen(folder) >= PATH_MAX - 200 || (name && strlen(folder) + strlen(name) + 2 >= PATH_MAX)) { *problem = SHOT_PATH_LONG; return 0; }
    if (stat(folder, &st) != 0) {
        *problem = errno == ENOTDIR ? SHOT_NOT_FOLDER : errno == EACCES ? SHOT_NO_PERMISSION : SHOT_NO_FOLDER;
        return 0;
    }
    if (!S_ISDIR(st.st_mode)) { *problem = SHOT_NOT_FOLDER; return 0; }
    if (access(folder, R_OK | X_OK | W_OK) != 0) { *problem = SHOT_NO_PERMISSION; return 0; }
    /* A folder this account owns but did not open to itself is refused: the mode bits are what the token then honours. An
       ACL or the sandbox is only found out by writing (screenshot_save reports that failure too). */
    if (st.st_uid == geteuid() && ((st.st_mode & 0700) != 0700)) { *problem = SHOT_NO_PERMISSION; return 0; }
    if (free_bytes) {
        struct statvfs vfs;
        *free_bytes = statvfs(folder, &vfs) == 0 ? (uint64_t)vfs.f_bavail * (uint64_t)vfs.f_frsize : 0;
        if (*free_bytes && *free_bytes < 256u * 1024u) { *problem = SHOT_FULL; return 0; }
    }
    return 1;
}

/* 1 with the folder kept, 0 with why not: *problem is the SHOT_* the folder fails (SHOT_OK when only the setting could not
   be saved), *free_bytes the room on it. The folder is checked with screenshot_problem first, so the chooser refuses a
   read-only disk or another account's folder while the player is looking at it, not at the next capture. An empty folder
   forgets the choice, back to the Desktop. */
__attribute__((unused)) static int screenshot_directory_set(const char *typed, const char **why, int *problem, uint64_t *free_bytes) {
    char folder[PATH_MAX] = {0};
    *problem = SHOT_OK;
    if (free_bytes) *free_bytes = 0;
    if (typed && *typed) {
        if (strlen(typed) >= sizeof folder) { *problem = SHOT_PATH_LONG; *why = screenshot_problem_text(*problem); return 0; }
        char room[PATH_MAX];
        const char *home = getenv("HOME");
        if (typed[0] == '~' && (typed[1] == '/' || !typed[1])) snprintf(room, sizeof room, "%s%s", home && *home ? home : "", typed + 1);
        else if (typed[0] == '/') snprintf(room, sizeof room, "%s", typed);
        else snprintf(room, sizeof room, "%s/%s", home && *home ? home : ".", typed);
        struct stat st;
        if (stat(room, &st) != 0) {
            /* Made when it is missing, its parents too (Finder's New Folder). The chooser makes the folder itself, so this
               is for a path from a script. */
            char parent[PATH_MAX];
            snprintf(parent, sizeof parent, "%s", room);
            for (char *slash = strrchr(parent, '/'); slash && slash != parent; slash = strrchr(parent, '/')) {
                *slash = 0;
                if (stat(parent, &st) == 0) break;
                if (mkdir(parent, 0755) != 0) break;
            }
            if (mkdir(room, 0755) != 0) {
                *problem = errno == ENOSPC ? SHOT_FULL : errno == EACCES || errno == EROFS ? SHOT_NO_PERMISSION : SHOT_NO_FOLDER;
                *why = screenshot_problem_text(*problem);
                return 0;
            }
        } else if (!S_ISDIR(st.st_mode)) { *problem = SHOT_NOT_FOLDER; *why = screenshot_problem_text(*problem); return 0; }
        if (!screenshot_problem(room, NULL, problem, free_bytes)) { *why = screenshot_problem_text(*problem); return 0; }
        snprintf(folder, sizeof folder, "%s", room);
    }
    if (!folder[0]) {   /* emptied: back to the Desktop */
        if (runtime_setting_remove) runtime_setting_remove(TOTK_SCREENSHOT_SETTING);
        char back[PATH_MAX];
        if (screenshot_setting(back, sizeof back) && back[0]) { *why = TOTK_UI("无法删除设置", "setting not removed"); return 0; }
        return 1;
    }
    if (!runtime_setting_save) { *why = TOTK_UI("无法保存设置", "setting not saved"); return 0; }
    runtime_setting_save(TOTK_SCREENSHOT_SETTING, folder, "screenshot folder");
    char back[PATH_MAX];
    if (!screenshot_setting(back, sizeof back) || strcmp(back, folder)) { *why = TOTK_UI("无法保存设置", "setting not saved"); return 0; }
    /* TOTK_SCREENSHOT_DIR decides before the file, so a launch with one would hide what the player just chose: this
       launch's environment then names the folder the file does, and both reads agree at once. */
    const char *now = getenv("TOTK_SCREENSHOT_DIR");   /* an empty one is no folder, and hides nothing */
    if (now && *now && strcmp(screenshot_folder_from_env, folder)) setenv("TOTK_SCREENSHOT_DIR", folder, 1);
    return 1;
}

/* ---- The name ----
   <game> 2026-10-30 at 14.05.32.png (or .jpg for an HDR screenshot), and (2), (3) ... when that second already has one.
   The photo library keeps the same stem for the album's copy, without the extension. */
__attribute__((unused)) static void screenshot_name_ext(const char *game, const struct tm *local, const char *ext, char *out, size_t size) {
    snprintf(out, size, "%s %04d-%02d-%02d at %02d.%02d.%02d%s", game, local->tm_year + 1900, local->tm_mon + 1, local->tm_mday,
             local->tm_hour, local->tm_min, local->tm_sec, ext);
}
__attribute__((unused)) static void screenshot_name(const char *game, const struct tm *local, char *out, size_t size) {
    screenshot_name_ext(game, local, ".png", out, size);
}

/* <folder>/ followed by the first name of that second not taken yet; out must hold PATH_MAX, NULL when every name up to the
   999th is taken or the path does not fit. */
__attribute__((unused)) static char *screenshot_path_ext(const char *folder, const char *game, const struct tm *local, const char *ext, char *out, size_t size) {
    int year = local->tm_year + 1900, month = local->tm_mon + 1, day = local->tm_mday;
    int hour = local->tm_hour, minute = local->tm_min, second = local->tm_sec;
    for (unsigned n = 0; n < 1000; n++) {
        int head = snprintf(out, size, "%s/%s %04d-%02d-%02d at %02d.%02d.%02d", folder, game, year, month, day, hour, minute, second);
        if (head < 0 || (size_t)head >= size) return NULL;
        int length = n == 0 ? snprintf(out + head, size - (size_t)head, "%s", ext)
                            : snprintf(out + head, size - (size_t)head, " (%u)%s", n + 1, ext);
        if (length < 0 || (size_t)(head + length) >= size) return NULL;
        if (access(out, F_OK) != 0) return out;
    }
    return NULL;
}
__attribute__((unused)) static char *screenshot_path(const char *folder, const char *game, const struct tm *local, char *out, size_t size) {
    return screenshot_path_ext(folder, game, local, ".png", out, size);
}

/* ---- The notice over the game (macOS's window, the iPhone's view) ---- */
#if defined(TOTK_SCREENSHOT_WINDOW) || defined(TOTK_SCREENSHOT_VIEW)
#if defined(TOTK_SCREENSHOT_WINDOW)
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#else
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#endif

enum { SHOT_PENDING_MS = 3000, SHOT_NOTE_MS = 3000 };
/* The renderer's next frame: the runtime binary answers with one picture, handed over by the present thread whenever it
   has one (frontend.m and frontend_ios.m: mtl_grab_next_present); a probe that links this file without the renderer answers
   with one of its own (TOTK_SCREENSHOT_PICTURE, defined before this header) or with none, which reads as no picture. Weak,
   so that a build without the renderer links. */
#ifndef TOTK_SCREENSHOT_PICTURE
#define TOTK_SCREENSHOT_PICTURE NULL
#endif
void (*totk_screenshot_picture)(void (^cb)(CGImageRef img)) __attribute__((weak)) = TOTK_SCREENSHOT_PICTURE;
/* Screenshot sharing (shot_upload.h, Mac only): the Mac front end points this at totk_shot_queue. Called on the screenshot
   queue with a picture just saved, before it is released; 1 when it will be shared (the 截图分享 switch is on), which the
   note then says. NULL -- the iPhone app, a probe -- shares nothing. Weak, so a build without it links. */
int (*totk_screenshot_shared)(CGImageRef img) __attribute__((weak)) = NULL;
/* A program without ImageIO (a probe) or with another place to save (the iPhone app's photo library) defines
   TOTK_SCREENSHOT_WRITE 0 and offers its own screenshot_save. */
#ifndef TOTK_SCREENSHOT_WRITE
#define TOTK_SCREENSHOT_WRITE 1
#endif
/* What saves a picture: the folder below, or the program's own (a phone's photo library, a probe's). Runs on the
   screenshot queue, never the main queue. */
#ifndef TOTK_SCREENSHOT_SAVE
#define TOTK_SCREENSHOT_SAVE screenshot_save
#endif
static uint64_t shotPendingAt;   /* main queue only, ns: a picture is on its way */
static uint64_t shotRequest;     /* monotonically increasing generation; never reset on completion */
static uint64_t shotPendingRequest; /* main queue only: the active generation, or zero */
static dispatch_queue_t shotWrites;
#if !TOTK_SCREENSHOT_WRITE
/* A phone's save (frontend_ios.m: the photo library) and a probe's, in place of the folder below. */
static int TOTK_SCREENSHOT_SAVE(CGImageRef img, const char *game, char *path, size_t size, const char **why, int *problem,
                                char *album, size_t album_size);
#endif

/* Asks for the renderer's next frame: it answers from the present thread, once the frame is drawn, and not at all when
   none is drawn (a paused or hidden window). Nothing waits for it. */
static void screenshot_grab(void (^cb)(CGImageRef img)) {
    if (totk_screenshot_picture) totk_screenshot_picture(cb);
    else cb(NULL);   /* no renderer here: said as no picture, which the note explains */
}

/* The line the player sees: what was saved and where, or why nothing was. Fades after SHOT_NOTE_MS, above the game's
   views. A failure wraps instead of being cut, since its reason names where the picture should have gone. */
#if defined(TOTK_SCREENSHOT_WINDOW)
static void screenshot_note(NSString *text, BOOL bad) {
    if (!window) return;
    NSTextField *line = [NSTextField labelWithString:text];
    line.font = [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightMedium];
    line.lineBreakMode = bad ? NSLineBreakByWordWrapping : NSLineBreakByTruncatingMiddle;
    line.maximumNumberOfLines = bad ? 3 : 1;
    line.textColor = bad ? [NSColor colorWithCalibratedRed:1 green:0.45 blue:0.4 alpha:1]
                         : [NSColor colorWithCalibratedRed:80 / 255.0 green:1 blue:120 / 255.0 alpha:1];
    NSView *content = window.contentView;
    CGFloat room = fmax(160, content.bounds.size.width - 40);
    NSSize want = bad ? [line sizeThatFits:NSMakeSize(room - 28, CGFLOAT_MAX)] : [line sizeThatFits:NSMakeSize(CGFLOAT_MAX, CGFLOAT_MAX)];
    CGFloat width = fmin(ceil(want.width) + 28, room), height = ceil(want.height) + 14;
    NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(floor((content.bounds.size.width - width) / 2), 24, width, height)];
    box.wantsLayer = YES; box.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMaxYMargin;
    box.layer.backgroundColor = [NSColor colorWithCalibratedWhite:0.04 alpha:0.78].CGColor;
    box.layer.cornerRadius = 8; box.layer.borderWidth = 1;
    box.layer.borderColor = [NSColor colorWithCalibratedWhite:1 alpha:0.14].CGColor;
    line.frame = NSMakeRect(14, 7, width - 28, ceil(want.height));
    [box addSubview:line]; [content addSubview:box];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)SHOT_NOTE_MS * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext *context) { context.duration = 0.4; box.animator.alphaValue = 0; }
                            completionHandler:nil];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 450 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ [box removeFromSuperview]; });
    });
}
#else
/* The iPhone and iPad: a label near the bottom of the game view, inside the safe area. */
static void screenshot_note(NSString *text, BOOL bad) {
    UIView *host = bootOverlay.superview;
    if (!host) return;
    UILabel *line = [[UILabel alloc] initWithFrame:CGRectZero];
    line.text = text; line.numberOfLines = bad ? 3 : 1; line.textAlignment = NSTextAlignmentCenter;
    line.font = [UIFont monospacedSystemFontOfSize:12 weight:UIFontWeightMedium];
    line.textColor = bad ? [UIColor colorWithRed:1 green:0.45 blue:0.4 alpha:1] : [UIColor colorWithRed:80 / 255.0 green:1 blue:120 / 255.0 alpha:1];
    UIEdgeInsets safe = host.safeAreaInsets;
    CGFloat room = MAX(160, host.bounds.size.width - 40 - safe.left - safe.right);
    CGSize want = [line sizeThatFits:CGSizeMake(room - 28, CGFLOAT_MAX)];
    CGFloat width = MIN(ceil(want.width) + 28, room), height = ceil(want.height) + 14;
    line.frame = CGRectMake(14, 7, width - 28, ceil(want.height));
    UIView *box = [[UIView alloc] initWithFrame:CGRectMake(floor((host.bounds.size.width - width) / 2), safe.bottom + 24, width, height)];
    box.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin | UIViewAutoresizingFlexibleTopMargin;
    box.backgroundColor = [UIColor colorWithWhite:0.04 alpha:0.78]; box.layer.cornerRadius = 8;
    box.layer.borderWidth = 1; box.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.14].CGColor;
    [box addSubview:line]; [host addSubview:box];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)SHOT_NOTE_MS * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [UIView animateWithDuration:0.4 animations:^{ box.alpha = 0; } completion:^(BOOL finished) { (void)finished; [box removeFromSuperview]; }];
    });
}
#endif

#if defined(TOTK_SCREENSHOT_WINDOW) && TOTK_SCREENSHOT_WRITE
/* ---- Dual-metadata Ultra HDR JPEG (Google Ultra HDR XMP + ISO 21496-1) ----
   Keeps an unmodified hue-preserving SDR base (0..1 -> 0..255) and a single-channel log2 gain map for highlights above
   SDR white. Embeds both Google's Container:Directory / hdrgm XMP (Android 14+ / Google Photos / Aves) and ISO 21496-1
   + MPF (Android 15+ / macOS / iOS / Chrome), using only ImageIO and CoreGraphics. */
static float screenshot_image_headroom(CGImageRef img) {
    if (!img || CGImageGetBitsPerComponent(img) < 16) return 1.0f;
    if (@available(macOS 15.0, *)) return CGImageGetContentHeadroom(img);
    return 1.0f;
}
static uint8_t screenshot_linear_to_srgb8(float x) {
    if (!(x > 0.0f)) return 0;
    if (x > 1.0f) x = 1.0f;
    float e = x <= 0.0031308f ? 12.92f * x : 1.055f * powf(x, 1.0f / 2.4f) - 0.055f;
    if (!(e > 0.0f)) return 0;
    if (e > 1.0f) e = 1.0f;
    return (uint8_t)lrintf(e * 255.0f);
}
static void screenshot_append_u16be(NSMutableData *d, uint16_t v) {
    uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)(v & 0xFF)};
    [d appendBytes:b length:2];
}
static void screenshot_append_u32be(NSMutableData *d, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)((v >> 16) & 0xFF),
                    (uint8_t)((v >> 8) & 0xFF), (uint8_t)(v & 0xFF)};
    [d appendBytes:b length:4];
}
static NSData *screenshot_app_segment(uint8_t marker, NSData *payload) {
    if (payload.length + 2 > 0xFFFF) return nil;
    NSMutableData *seg = [NSMutableData dataWithCapacity:payload.length + 4];
    uint8_t head[2] = {0xFF, marker};
    [seg appendBytes:head length:2];
    screenshot_append_u16be(seg, (uint16_t)(payload.length + 2));
    [seg appendData:payload];
    return seg;
}
static NSData *screenshot_xmp_segment(NSString *xml) {
    static const char prefix[] = "http://ns.adobe.com/xap/1.0/";
    NSMutableData *payload = [NSMutableData dataWithBytes:prefix length:sizeof(prefix)];
    NSData *body = [xml dataUsingEncoding:NSUTF8StringEncoding];
    if (!body) return nil;
    [payload appendData:body];
    return screenshot_app_segment(0xE1, payload);
}
static NSData *screenshot_iso_primary_segment(void) {
    static const char urn[] = "urn:iso:std:iso:ts:21496:-1";
    NSMutableData *payload = [NSMutableData dataWithBytes:urn length:sizeof(urn)];
    screenshot_append_u16be(payload, 0);   /* min_version */
    screenshot_append_u16be(payload, 0);   /* writer_version */
    return screenshot_app_segment(0xE2, payload);
}
static NSData *screenshot_iso_secondary_segment(int32_t maxLog2Num, uint32_t maxLog2Den) {
    static const char urn[] = "urn:iso:std:iso:ts:21496:-1";
    NSMutableData *payload = [NSMutableData dataWithBytes:urn length:sizeof(urn)];
    screenshot_append_u16be(payload, 0);   /* min_version */
    screenshot_append_u16be(payload, 0);   /* writer_version */
    uint8_t flags = 0x40;                  /* use_base_colour_space = 1, single-channel */
    [payload appendBytes:&flags length:1];
    screenshot_append_u32be(payload, 0); screenshot_append_u32be(payload, 1);                       /* base_hdr_headroom */
    screenshot_append_u32be(payload, (uint32_t)maxLog2Num); screenshot_append_u32be(payload, maxLog2Den); /* alt_hdr_headroom */
    screenshot_append_u32be(payload, 0); screenshot_append_u32be(payload, 1);                       /* gain_map_min */
    screenshot_append_u32be(payload, (uint32_t)maxLog2Num); screenshot_append_u32be(payload, maxLog2Den); /* gain_map_max */
    screenshot_append_u32be(payload, 1); screenshot_append_u32be(payload, 1);                       /* gamma */
    screenshot_append_u32be(payload, 1); screenshot_append_u32be(payload, 1024);                    /* base_offset */
    screenshot_append_u32be(payload, 1); screenshot_append_u32be(payload, 1024);                    /* alt_offset */
    return screenshot_app_segment(0xE2, payload);
}
static NSData *screenshot_mpf_segment(uint32_t primaryLen, uint32_t secondaryLen, uint32_t mpfTiffOffset) {
    static const char id[] = "MPF";
    NSMutableData *payload = [NSMutableData dataWithBytes:id length:sizeof(id)];
    const uint8_t tiff[8] = {'M', 'M', 0x00, 0x2A, 0x00, 0x00, 0x00, 0x08};
    [payload appendBytes:tiff length:8];
    screenshot_append_u16be(payload, 3);   /* IFD0 entry count */
    screenshot_append_u16be(payload, 0xB000); screenshot_append_u16be(payload, 7); screenshot_append_u32be(payload, 4);
    [payload appendBytes:"0100" length:4];
    screenshot_append_u16be(payload, 0xB001); screenshot_append_u16be(payload, 4); screenshot_append_u32be(payload, 1);
    screenshot_append_u32be(payload, 2);
    screenshot_append_u16be(payload, 0xB002); screenshot_append_u16be(payload, 7); screenshot_append_u32be(payload, 32);
    screenshot_append_u32be(payload, 50);
    screenshot_append_u32be(payload, 0);   /* next IFD */
    screenshot_append_u32be(payload, 0x03000000u); screenshot_append_u32be(payload, primaryLen);
    screenshot_append_u32be(payload, 0); screenshot_append_u16be(payload, 0); screenshot_append_u16be(payload, 0);
    screenshot_append_u32be(payload, 0u); screenshot_append_u32be(payload, secondaryLen);
    screenshot_append_u32be(payload, primaryLen - mpfTiffOffset);
    screenshot_append_u16be(payload, 0); screenshot_append_u16be(payload, 0);
    return screenshot_app_segment(0xE2, payload);
}
static size_t screenshot_jpeg_insert_offset(NSData *jpeg, BOOL skipApp0) {
    const uint8_t *b = (const uint8_t *)jpeg.bytes;
    size_t n = jpeg.length;
    if (n < 4 || b[0] != 0xFF || b[1] != 0xD8) return 0;
    size_t off = 2;
    if (skipApp0 && off + 4 <= n && b[off] == 0xFF && b[off + 1] == 0xE0) {
        uint16_t len = (uint16_t)((b[off + 2] << 8) | b[off + 3]);
        if (off + 2 + len <= n) off += 2 + len;
    }
    return off;
}
static NSData *screenshot_encode_jpeg(CGImageRef img, double quality) {
    NSString *jpeg = UTTypeJPEG ? UTTypeJPEG.identifier : nil;
    if (!jpeg) return nil;
    NSMutableData *out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out, (__bridge CFStringRef)jpeg, 1, NULL);
    if (!dst) return nil;
    NSDictionary *props = @{(__bridge NSString *)kCGImageDestinationLossyCompressionQuality: @(quality)};
    CGImageDestinationAddImage(dst, img, (__bridge CFDictionaryRef)props);
    int ok = CGImageDestinationFinalize(dst);
    CFRelease(dst);
    return ok ? out : nil;
}
static NSData *screenshot_extract_hdr_fp16(CGImageRef img, size_t w, size_t h) {
    if (!w || !h || w > SIZE_MAX / 8 || h > SIZE_MAX / (w * 8)) return nil;
    size_t row = w * 8, total = row * h;
    NSMutableData *buf = [NSMutableData dataWithLength:total];
    if (!buf) return nil;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
    CGBitmapInfo bi = (CGBitmapInfo)kCGImageAlphaPremultipliedLast |
                      (CGBitmapInfo)kCGImageByteOrder16Little |
                      (CGBitmapInfo)kCGImageComponentFloat;
    CGContextRef ctx = cs ? CGBitmapContextCreate(buf.mutableBytes, w, h, 16, row, cs, bi) : NULL;
    if (ctx) {
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), img);
        CGContextRelease(ctx);
    }
    if (cs) CGColorSpaceRelease(cs);
    return ctx ? buf : nil;
}
__attribute__((unused)) static NSData *screenshot_encode_ultrahdr_jpeg(CGImageRef img, float headroom) {
    size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
    if (!w || !h || w > 16384 || h > 16384) return nil;
    NSData *fp16Data = screenshot_extract_hdr_fp16(img, w, h);
    if (!fp16Data) return nil;
    size_t n = w * h;
    const __fp16 *px = (const __fp16 *)fp16Data.bytes;
    float actualMax = 1.0f;
    for (size_t i = 0; i < n; i++) {
        float r = (float)px[i * 4 + 0], g = (float)px[i * 4 + 1], b = (float)px[i * 4 + 2];
        if (!isfinite(r) || r < 0.0f) r = 0.0f;
        if (!isfinite(g) || g < 0.0f) g = 0.0f;
        if (!isfinite(b) || b < 0.0f) b = 0.0f;
        float p = fmaxf(r, fmaxf(g, b));
        if (p > actualMax) actualMax = p;
    }
    float hdrMax = fminf(fmaxf(fmaxf(headroom, actualMax), 1.01f), 16.0f);
    double maxLog2 = log2((double)hdrMax);
    int32_t maxLog2Num = (int32_t)llround(maxLog2 * 1000000.0);
    uint32_t maxLog2Den = 1000000u;
    if (maxLog2Num <= 0) return nil;

    NSMutableData *sdrData = [NSMutableData dataWithLength:n * 4];
    NSMutableData *gmData = [NSMutableData dataWithLength:n];
    if (!sdrData || !gmData) return nil;
    uint8_t *sdr = (uint8_t *)sdrData.mutableBytes;
    uint8_t *gm = (uint8_t *)gmData.mutableBytes;
    const float k = 1.0f / 1024.0f;
    for (size_t i = 0; i < n; i++) {
        float r = (float)px[i * 4 + 0], g = (float)px[i * 4 + 1], b = (float)px[i * 4 + 2];
        if (!isfinite(r) || r < 0.0f) r = 0.0f;
        if (!isfinite(g) || g < 0.0f) g = 0.0f;
        if (!isfinite(b) || b < 0.0f) b = 0.0f;
        float peak = fmaxf(r, fmaxf(g, b));
        float scale = peak > 1.0f ? (1.0f / peak) : 1.0f;
        sdr[i * 4 + 0] = screenshot_linear_to_srgb8(r * scale);
        sdr[i * 4 + 1] = screenshot_linear_to_srgb8(g * scale);
        sdr[i * 4 + 2] = screenshot_linear_to_srgb8(b * scale);
        sdr[i * 4 + 3] = 255;
        float ratio = (peak + k) / (peak * scale + k);
        float frac = ratio > 1.0f ? (float)(log2((double)ratio) / maxLog2) : 0.0f;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        gm[i] = (uint8_t)lrintf(frac * 255.0f);
    }

    CGColorSpaceRef srgbCS = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef sdrProv = CGDataProviderCreateWithCFData((__bridge CFDataRef)sdrData);
    CGImageRef sdrImg = (srgbCS && sdrProv) ? CGImageCreate(w, h, 8, 32, w * 4, srgbCS,
        (CGBitmapInfo)kCGImageAlphaNoneSkipLast | (CGBitmapInfo)kCGBitmapByteOrderDefault,
        sdrProv, NULL, false, kCGRenderingIntentDefault) : NULL;
    if (sdrProv) CGDataProviderRelease(sdrProv);
    if (srgbCS) CGColorSpaceRelease(srgbCS);

    CGColorSpaceRef grayCS = CGColorSpaceCreateDeviceGray();
    CGDataProviderRef gmProv = CGDataProviderCreateWithCFData((__bridge CFDataRef)gmData);
    CGImageRef gmImg = (grayCS && gmProv) ? CGImageCreate(w, h, 8, 8, w, grayCS,
        (CGBitmapInfo)kCGImageAlphaNone, gmProv, NULL, false, kCGRenderingIntentDefault) : NULL;
    if (gmProv) CGDataProviderRelease(gmProv);
    if (grayCS) CGColorSpaceRelease(grayCS);

    NSData *rawPrimary = sdrImg ? screenshot_encode_jpeg(sdrImg, 0.95) : nil;
    NSData *rawGainMap = gmImg ? screenshot_encode_jpeg(gmImg, 0.95) : nil;
    if (sdrImg) CGImageRelease(sdrImg);
    if (gmImg) CGImageRelease(gmImg);
    if (!rawPrimary || !rawGainMap) return nil;

    NSString *secXMP = [NSString stringWithFormat:
        @"<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Adobe XMP Core 5.1.2\">\n"
         "  <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
         "    <rdf:Description rdf:about=\"\"\n"
         "      xmlns:hdrgm=\"http://ns.adobe.com/hdr-gain-map/1.0/\"\n"
         "      hdrgm:Version=\"1.0\"\n"
         "      hdrgm:BaseRenditionIsSDR=\"True\"\n"
         "      hdrgm:GainMapMin=\"0\"\n"
         "      hdrgm:GainMapMax=\"%.6f\"\n"
         "      hdrgm:Gamma=\"1\"\n"
         "      hdrgm:OffsetSDR=\"0.0009765625\"\n"
         "      hdrgm:OffsetHDR=\"0.0009765625\"\n"
         "      hdrgm:HDRCapacityMin=\"0\"\n"
         "      hdrgm:HDRCapacityMax=\"%.6f\"/>\n"
         "  </rdf:RDF>\n"
         "</x:xmpmeta>", maxLog2, maxLog2];
    NSData *secXMPSeg = screenshot_xmp_segment(secXMP);
    NSData *secISOSeg = screenshot_iso_secondary_segment(maxLog2Num, maxLog2Den);
    size_t secInsert = screenshot_jpeg_insert_offset(rawGainMap, NO);
    if (!secXMPSeg || !secISOSeg || !secInsert) return nil;

    NSMutableData *secondaryJpeg = [NSMutableData dataWithCapacity:rawGainMap.length + secXMPSeg.length + secISOSeg.length];
    [secondaryJpeg appendData:[rawGainMap subdataWithRange:NSMakeRange(0, secInsert)]];
    [secondaryJpeg appendData:secXMPSeg];
    [secondaryJpeg appendData:secISOSeg];
    [secondaryJpeg appendData:[rawGainMap subdataWithRange:NSMakeRange(secInsert, rawGainMap.length - secInsert)]];
    if (secondaryJpeg.length > UINT32_MAX) return nil;
    uint32_t secondaryLen = (uint32_t)secondaryJpeg.length;

    NSString *priXMP = [NSString stringWithFormat:
        @"<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Adobe XMP Core 5.1.2\">\n"
         "  <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
         "    <rdf:Description rdf:about=\"\"\n"
         "      xmlns:hdrgm=\"http://ns.adobe.com/hdr-gain-map/1.0/\"\n"
         "      xmlns:Container=\"http://ns.google.com/photos/1.0/container/\"\n"
         "      xmlns:Item=\"http://ns.google.com/photos/1.0/container/item/\"\n"
         "      hdrgm:Version=\"1.0\">\n"
         "      <Container:Directory>\n"
         "        <rdf:Seq>\n"
         "          <rdf:li rdf:parseType=\"Resource\">\n"
         "            <Container:Item\n"
         "              Item:Semantic=\"Primary\"\n"
         "              Item:Mime=\"image/jpeg\"/>\n"
         "          </rdf:li>\n"
         "          <rdf:li rdf:parseType=\"Resource\">\n"
         "            <Container:Item\n"
         "              Item:Semantic=\"GainMap\"\n"
         "              Item:Mime=\"image/jpeg\"\n"
         "              Item:Length=\"%u\"/>\n"
         "          </rdf:li>\n"
         "        </rdf:Seq>\n"
         "      </Container:Directory>\n"
         "    </rdf:Description>\n"
         "  </rdf:RDF>\n"
         "</x:xmpmeta>", secondaryLen];
    NSData *priXMPSeg = screenshot_xmp_segment(priXMP);
    NSData *priISOSeg = screenshot_iso_primary_segment();
    size_t priInsert = screenshot_jpeg_insert_offset(rawPrimary, YES);
    if (!priXMPSeg || !priISOSeg || !priInsert) return nil;

    uint32_t mpfSegStart = (uint32_t)(priInsert + priXMPSeg.length + priISOSeg.length);
    uint32_t mpfTiffOffset = mpfSegStart + 8;   /* FF E2 LL LL "MPF\0" -> 'M','M' */
    NSData *dummyMPF = screenshot_mpf_segment(0, 0, 0);
    if (!dummyMPF || rawPrimary.length + priXMPSeg.length + priISOSeg.length + dummyMPF.length > UINT32_MAX) return nil;
    uint32_t primaryLen = (uint32_t)(rawPrimary.length + priXMPSeg.length + priISOSeg.length + dummyMPF.length);
    NSData *mpfSeg = screenshot_mpf_segment(primaryLen, secondaryLen, mpfTiffOffset);
    if (!mpfSeg) return nil;

    NSMutableData *result = [NSMutableData dataWithCapacity:(size_t)primaryLen + (size_t)secondaryLen];
    [result appendData:[rawPrimary subdataWithRange:NSMakeRange(0, priInsert)]];
    [result appendData:priXMPSeg];
    [result appendData:priISOSeg];
    [result appendData:mpfSeg];
    [result appendData:[rawPrimary subdataWithRange:NSMakeRange(priInsert, rawPrimary.length - priInsert)]];
    [result appendData:secondaryJpeg];
    return result;
}

/* Saves img and says where: a dual-metadata Ultra HDR JPEG for HDR frames, or a PNG for SDR frames, in the screenshot
   folder. Returns 1 and the path written, or 0 and the reason. */
__attribute__((unused)) static int screenshot_save(CGImageRef img, const char *game, char *path, size_t size, const char **why, int *problem,
                           char *album, size_t album_size) {
    (void)album; (void)album_size;   /* a desktop has no album */
    char folder[PATH_MAX];
    const char *chosen = screenshot_folder(folder, sizeof folder);
    *problem = SHOT_PATH_LONG;
    *why = screenshot_problem_text(*problem);
    if (!chosen || !*chosen) return 0;
    if (!img) { *why = TOTK_UI("没有画面", "no picture"); return 0; }
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    float headroom = screenshot_image_headroom(img);
    NSData *hdrJpeg = headroom > 1.001f ? screenshot_encode_ultrahdr_jpeg(img, headroom) : nil;
    const char *ext = hdrJpeg ? ".jpg" : ".png";
    char name[NAME_MAX + 1];
    screenshot_name_ext(game, &local, ext, name, sizeof name);
    if (!screenshot_problem(folder, name, problem, NULL)) { *why = screenshot_problem_text(*problem); return 0; }
    if (!screenshot_path_ext(folder, game, &local, ext, path, size)) { *problem = SHOT_PATH_LONG; *why = screenshot_problem_text(*problem); return 0; }
    if (hdrJpeg) {
        FILE *file = fopen(path, "wb");
        if (!file) {
            *problem = errno == ENOSPC ? SHOT_FULL : SHOT_NO_PERMISSION;
            *why = screenshot_problem_text(*problem);
            fprintf(stderr, "[totk] screenshot: opening %s for writing failed (errno %d)\n", path, errno);
            return 0;
        }
        size_t written = fwrite(hdrJpeg.bytes, 1, hdrJpeg.length, file);
        int closed = fclose(file);
        if (written != hdrJpeg.length || closed != 0) {
            int err = errno;
            unlink(path);
            *problem = err == ENOSPC ? SHOT_FULL : SHOT_NO_PERMISSION;
            *why = screenshot_problem_text(*problem);
            fprintf(stderr, "[totk] screenshot: writing %s failed (errno %d)\n", path, err);
            return 0;
        }
        return 1;
    }
    NSURL *url = [NSURL fileURLWithPath:@(path) isDirectory:NO];
    NSString *png = UTTypePNG ? UTTypePNG.identifier : nil;
    CGImageDestinationRef destination = png ? CGImageDestinationCreateWithURL((__bridge CFURLRef)url, (__bridge CFStringRef)png, 1, NULL) : NULL;
    if (!destination) {   /* the folder looked well and still refused: the sandbox, an ACL, a read-only volume ... */
        *problem = errno == ENOSPC ? SHOT_FULL : SHOT_NO_PERMISSION;
        *why = screenshot_problem_text(*problem);
        fprintf(stderr, "[totk] screenshot: opening %s for writing failed (errno %d)\n", path, errno);
        return 0;
    }
    CGImageDestinationAddImage(destination, img, NULL);
    int ok = CGImageDestinationFinalize(destination);
    CFRelease(destination);
    if (!ok) {
        *problem = errno == ENOSPC ? SHOT_FULL : SHOT_NO_PERMISSION;
        *why = screenshot_problem_text(*problem);
        fprintf(stderr, "[totk] screenshot: writing %s failed (errno %d)\n", path, errno);
        return 0;
    }
    return 1;
}
#endif

/* The request itself, on the main queue: ask for the next frame and return. The frame is saved on the screenshot queue, so
   neither the main thread nor the present thread carries the PNG. */
static void screenshot_take(void) {
    uint64_t now = runtime_now_ns();
    if (shotPendingAt && now - shotPendingAt < (uint64_t)SHOT_PENDING_MS * 1000000ull) {
        fprintf(stderr, "[totk] screenshot: the last one is still on its way\n");
        return;
    }
    if (!totk_screenshot_picture || (bootOverlay && !bootOverlay.hidden)) {
        fprintf(stderr, "[totk] screenshot: the game has not shown a picture yet\n");
        screenshot_note(@(TOTK_UI("游戏画面尚未显示，未保存截图", "the game has not shown a picture yet; nothing saved")), YES);
        return;
    }
    if (!shotWrites) shotWrites = dispatch_queue_create("totk.screenshot", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_t writes = shotWrites;
    uint64_t request = ++shotRequest;
    if (!request) request = ++shotRequest;
    shotPendingRequest = request;
    shotPendingAt = now;
#if defined(TOTK_SCREENSHOT_WINDOW)
    char folder[PATH_MAX];
    screenshot_folder(folder, sizeof folder);
    NSString *place = @(folder);   /* the object the block captures: an array cannot cross into one */
    fprintf(stderr, "[totk] screenshot: taking the next frame into %s\n", folder);
#else
    NSString *place = @(TOTK_UI("照片", "Photos"));   /* the photo library */
#endif
    /* A frame that never arrives -- a paused or hidden window presents nothing -- must not leave the button dead for good:
       the request gives up after SHOT_PENDING_MS and says so. A newer request owns the button by then (shotRequest). */
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)SHOT_PENDING_MS * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        if (shotPendingRequest != request) return;
        shotPendingRequest = 0;
        shotPendingAt = 0;
        NSString *text = [NSString stringWithFormat:@(TOTK_UI("游戏画面没有出现，未保存截图（%@）", "the game's picture did not come; nothing saved (%@)")), place];
        fprintf(stderr, "[totk] screenshot: %s\n", text.UTF8String);
        screenshot_note(text, YES);
    });
    screenshot_grab(^(CGImageRef img) {   /* the present thread: the frame, or NULL when it could not be drawn */
        CGImageRef taken = img ? CGImageRetain(img) : NULL;
        dispatch_async(dispatch_get_main_queue(), ^{
            if (shotPendingRequest != request) { if (taken) CGImageRelease(taken); return; }   /* given up before it came */
            shotPendingRequest = 0;
            shotPendingAt = 0;
            dispatch_async(writes, ^{
                char written[PATH_MAX] = {0};
                char album[NAME_MAX + 1] = {0};
                const char *why = NULL;
                int problem = SHOT_OK;
                int ok = TOTK_SCREENSHOT_SAVE(taken, GAME_NAME, written, sizeof written, &why, &problem, album, sizeof album);
                int shared = ok && taken && totk_screenshot_shared ? totk_screenshot_shared(taken) : 0;   /* 截图分享 (shot_upload.h) */
                NSString *text = ok
                    ? (album[0] ? [NSString stringWithFormat:@(TOTK_UI("截图已存入「照片」：%@", "Screenshot saved to Photos: %@")), @(album)]
                                : [NSString stringWithFormat:@(TOTK_UI("截图已保存：%@", "Screenshot saved: %@")), @(written)])
                    : [NSString stringWithFormat:@(TOTK_UI("未保存截图：%@（%@）", "Screenshot not saved: %@ (%@)")), @(why ?: "?"), place];
                if (shared) text = [text stringByAppendingString:@(TOTK_UI("，已分享", ", shared"))];
                if (taken) CGImageRelease(taken);
                dispatch_async(dispatch_get_main_queue(), ^{
                    fprintf(stderr, "[totk] screenshot: %s\n", text.UTF8String);
                    screenshot_note(text, !ok);
                });
            });
        });
    });
}

/* gamepad.m's capture button (any queue): after the present in progress, so the request never holds the controller's
   report. */
static void screenshot_request(void) { dispatch_async(dispatch_get_main_queue(), ^{ screenshot_take(); }); }
#endif   /* TOTK_SCREENSHOT_WINDOW || TOTK_SCREENSHOT_VIEW */
