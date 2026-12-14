#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "exit_reason.h"   /* every way out says why (die below) */
#if defined(GAME_PSV)
#define LOG(...) do {fprintf(stderr,"[psv-gfx] " __VA_ARGS__);fputc('\n',stderr);}while(0)
#else
#define LOG(...) do {fprintf(stderr,"[totk-gfx] " __VA_ARGS__);fputc('\n',stderr);}while(0)
#endif
#define die(...) do { char die_[600]; snprintf(die_, sizeof die_, __VA_ARGS__); LOG("%s", die_); mng_fail(2, "exit-die", "%s", die_); } while (0)
#ifdef __OBJC__
#import <Foundation/Foundation.h>
/* A file written whole (dm_write_file: NSDataWritingAtomic, as writeToFile:atomically:YES) or a folder made with its
   parents (dm_make_folder); NO when not, and then dm_file_why() is the reason the system gave on this thread: its POSIX
   error and number when there is one (NSUnderlyingErrorKey: Foundation's own text only says the file "couldn't be
   saved"), else the error's domain and code. The site's reports 83 and 85 (2026-12-14, Tears of the Kingdom Switch 2
   Edition's seed on an external volume) stopped on a bare "write shader code <path>": writeToFile:atomically: answers
   only NO, so why the write failed was thrown away. tests/test_file_write_reasons.py */
static __thread char dm_file_why_[160];
static inline void dm_file_failed_(NSError *e, const char *none) {
    NSError *posix = [e.domain isEqualToString:NSPOSIXErrorDomain] ? e : e.userInfo[NSUnderlyingErrorKey];
    char text[96];
    if ([posix isKindOfClass:NSError.class] && [posix.domain isEqualToString:NSPOSIXErrorDomain] &&
        strerror_r((int)posix.code, text, sizeof text) == 0)
        snprintf(dm_file_why_, sizeof dm_file_why_, "%s (errno %ld)", text, (long)posix.code);
    else if (e) snprintf(dm_file_why_, sizeof dm_file_why_, "%s %ld", e.domain.UTF8String ?: "", (long)e.code);
    else snprintf(dm_file_why_, sizeof dm_file_why_, "%s", none);
}
static inline BOOL dm_write_file(NSData *data, NSString *path) {
    NSError *e = nil;
    if (!data) { dm_file_failed_(nil, "no data to write"); return NO; }
    if ([data writeToFile:path options:NSDataWritingAtomic error:&e]) return YES;
    dm_file_failed_(e, "no reason given");
    return NO;
}
static inline BOOL dm_make_folder(NSString *path) {
    NSError *e = nil;
    if ([NSFileManager.defaultManager createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:&e]) return YES;
    dm_file_failed_(e, "no reason given");
    return NO;
}
static inline const char *dm_file_why(void) { return dm_file_why_; }
#endif
typedef struct {const char *name;uint8_t *base;size_t size;} module_t;
module_t *module_of(const void *p);
uint64_t now_ns(void);uint64_t guest_ns(void);
int dm_detclock_enabled(void);
void dm_fault_hook_register(int (*fn)(void *,int,void *));
void dm_guest_write_prep_register(void (*fn)(void *,size_t));
void dm_res_report_register(void (*fn)(uint32_t,const char *));
void dm_guest_write_prepare(void *addr,size_t n);
void crash_set_wait_dump(void (*fn)(void));
void dm_guest_frame_tick(void);
void dm_shot_written(const char *path,int ok);
