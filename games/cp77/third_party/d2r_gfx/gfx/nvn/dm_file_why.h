#pragma once
#ifdef __OBJC__
#import <Foundation/Foundation.h>
#include <string.h>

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
