/* NVN compares colour 0's source alpha before blending. Buffer 27 is free in
   translated fragments (0 = descriptors, 28-30 = blend guard, trace, HDR).
   Keep the reference and compare op dynamic so animated thresholds cannot
   grow the pipeline cache. Only the presence of this epilogue affects the PSO. */
#pragma once
#define SPLR_ALPHA_BUFFER 27
#define SPLR_ALPHA_PSO (1u << 8)

typedef struct { float ref; uint32_t func; } splr_alpha_params;

static NSString *splr_alpha_source(NSString *src) {
    if (!src || [src containsString:@"[[early_fragment_tests]]"] ||
        [src containsString:@"[[buffer(27)]]"]) return nil;
    NSRegularExpression *color = [NSRegularExpression regularExpressionWithPattern:
        @"\\b(?:half|float)4\\s+(\\w+)\\s*\\[\\[color\\(0\\)\\]\\]" options:0 error:nil];
    NSTextCheckingResult *m = [color firstMatchInString:src options:0 range:NSMakeRange(0, src.length)];
    NSRange entry = [src rangeOfString:@"fragment main0_out main0("];
    if (!m || entry.location == NSNotFound) return nil;
    NSString *field = [src substringWithRange:[m rangeAtIndex:1]];
    NSUInteger start = NSMaxRange(entry);
    NSString *args = [NSString stringWithFormat:@"constant uint2& splr_test [[buffer(%d)]]%@",
                       SPLR_ALPHA_BUFFER, [src characterAtIndex:start] == ')' ? @"" : @", "];
    NSString *test = [NSString stringWithFormat:
        @"{ float a = float(out.%@.w), r = as_type<float>(splr_test.x); bool pass = true;\n"
         "  switch (splr_test.y) {\n"
         "  case 1: pass = false; break; case 2: pass = a < r; break; case 3: pass = a == r; break;\n"
         "  case 4: pass = a <= r; break; case 5: pass = a > r; break; case 6: pass = a != r; break;\n"
         "  case 7: pass = a >= r; break; }\n"
         "  if (!pass) discard_fragment(); return out; }", field];
    NSMutableString *patched = [src mutableCopy];
    [patched insertString:args atIndex:start];
    if (![patched replaceOccurrencesOfString:@"return out;" withString:test options:0
                                      range:NSMakeRange(start, patched.length - start)]) return nil;
    return patched;
}
