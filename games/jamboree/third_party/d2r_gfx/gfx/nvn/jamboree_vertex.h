/* The shared translator emits a single SPIRV-Cross entry. Metal requires a
   void vertex entry when rasterization is off. Keep its arguments, the local
   output struct, early exits, and all writes through device pointers. */
#pragma once
#import <Foundation/Foundation.h>

/* Preserve the usual slots for streams 0..13. Stream 14 would alias the
   absent-input constant at 30 and 15 would overflow Metal's 31 slots.
   The translator uses 0 for its argument buffer, and layered draws use 14. */
static inline unsigned jamboree_stream_slot(unsigned stream) {
    return stream < 14 ? 16 + stream : stream == 14 ? 13 : 15;
}

static NSString *jamboree_vertex_only(NSString *source) {
    if (!source.length) return nil;
    if ([source containsString:@"vertex void main0("]) return source;
    NSString *entry = @"vertex main0_out main0(";
    NSRange sig = [source rangeOfString:entry];
    if (sig.location == NSNotFound) return nil;
    NSRange rest = NSMakeRange(NSMaxRange(sig), source.length - NSMaxRange(sig));
    NSRange open = [source rangeOfString:@"{" options:0 range:rest];
    if (open.location == NSNotFound) return nil;
    NSUInteger start = NSMaxRange(open), end = start;
    unsigned level = 1;
    while (end < source.length && level) {
        unichar c = [source characterAtIndex:end++];
        if (c == '{') level++;
        if (c == '}') level--;
    }
    if (level) return nil;
    NSMutableString *variant = [source mutableCopy];
    if (![variant replaceOccurrencesOfString:@"return out;" withString:@"return;"
                                     options:0 range:NSMakeRange(start, end - start)]) return nil;
    [variant replaceCharactersInRange:sig withString:@"vertex void main0("];
    return variant;
}
