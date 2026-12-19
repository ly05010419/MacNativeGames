#pragma once
#import <Foundation/Foundation.h>
#include <CommonCrypto/CommonDigest.h>

/* Two v65536 compute shaders unroll a walk into nested tail conditions.
   Xcode raises the parser limit offline, but newLibraryWithSource stops
   at 256 levels. The two walks reach 259. In each, collapse levels 32–39
   into a single scope. A false condition skips the rest of that walk, and
   the stores after the walk still run. The source digests below pin the
   exact control flow (no else, break or continue) and formatting. */
static NSString *splr_shallow_walks(NSString *source) {
    enum { first = 32, count = 8, spaces = 4 };
    NSMutableArray<NSString *> *lines = [[source componentsSeparatedByString:@"\n"] mutableCopy];
    NSCharacterSet *space = NSCharacterSet.whitespaceCharacterSet;
    unsigned opens = 0, closes = 0;
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSString *line = lines[i];
        if (line.length <= first * spaces) continue;
        NSString *text = [line stringByTrimmingCharactersInSet:space];
        NSUInteger indent = line.length - text.length;
        if (indent < first * spaces || indent >= (first + count) * spaces || indent % spaces) continue;
        BOOL outer = indent == first * spaces;
        if ([text hasPrefix:@"if (!"] && [text hasSuffix:@")"]) {
            if (i + 1 >= lines.count || ![[lines[i+1] stringByTrimmingCharactersInSet:space] isEqualToString:@"{"]) return nil;
            NSString *stop = [text substringWithRange:NSMakeRange(5, text.length - 6)];
            lines[i] = [NSString stringWithFormat:@"%@if (%@) break;", outer ? @"do { " : @"", stop];
            lines[++i] = @"";
            opens++;
        } else if ([text isEqualToString:@"}"]) {
            lines[i] = outer ? @"} while (false);" : @"";
            closes++;
        }
    }
    return opens == 2 * count && opens == closes ? [lines componentsJoinedByString:@"\n"] : nil;
}

static NSString *splr_compute_retry(NSString *source) {
    unsigned char md[CC_SHA256_DIGEST_LENGTH];
    NSData *data = [source dataUsingEncoding:NSUTF8StringEncoding];
    CC_SHA256(data.bytes, (CC_LONG)data.length, md);
    NSMutableString *hex = [NSMutableString string];
    for (unsigned i = 0; i < sizeof md; i++) [hex appendFormat:@"%02x", md[i]];
    if (![hex isEqualToString:@"f091dade3981224b385679b4ab5d2104a54e291038d63832661fcf4f838a4a19"] &&
        ![hex isEqualToString:@"53c5b6eee1241728072231ddf0e446f1dec8109034b4d8f685e367bdbe6b92b0"]) return nil;
    return splr_shallow_walks(source);
}
