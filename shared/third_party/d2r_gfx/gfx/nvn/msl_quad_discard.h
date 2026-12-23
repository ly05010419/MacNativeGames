/* A discarded pixel goes on for its neighbours (PR #2630, 2026-12-23).

   A GPU takes a texture's level from a group of four pixels: it compares their coordinates. A Switch 2 shader that
   discards a pixel ends it as well, in the same instruction pair or some lines later (KILL, then EXIT under the same
   condition), and may ask for a level after that. In MSL that is discard_fragment(), then "return out;" under the same
   condition: the pixels beside the ended one compare their coordinates with whatever it left in its registers and get a
   level that is wrong by whole steps. Tears of the Kingdom's clouds, drawn at a quarter of the resolution, showed it as
   grey-blue steps along everything in front of them: of 974,777 pixels beside a discarded one, every one had another level
   than with nobody discarded. The Switch 1 games' shaders never end the pixel.

   So the return waits until the whole group is discarded: quad_all(<condition>). Until then the discarded pixel goes on
   as a helper that keeps the coordinates its neighbours need. Metal's own words (Metal Shading Language Specification,
   "Fragment Functions - Flow Control", Metal 2.3 and later): discard_fragment "marks the fragment as terminated while
   continuing to execute in parallel and has no effect on whether derivatives are defined", and the fragment "will discard
   the fragment output and discard all writes to buffer or texture after discard_fragment". A group that is discarded
   whole ends where it did, which most of them do.

   The rule goes by how the translator writes it (SPIRV-Cross's layout), not by a shader's key:
     - "if (C)" with discard_fragment() alone, at the top of the function;
     - later "if (C)", the same C, at the top of the function, with "return out;" last;
     - after it a level is asked for (calculate_clamped_lod / calculate_unclamped_lod);
     - after it no loop (a discarded pixel would run one it never ran before) and no store.
   Of the translated shaders of the Switch 2 games it takes 17 of Tears of the Kingdom's and none of Breath of the Wild's,
   Donkey Kong Bananza's or Pokopia's. Ocarina of Time has 12 of the kind, all with loops after the return: they are left
   as they are. A plain .sample() after the return has the same trouble, one pixel along a cut-out edge; the translator is
   where that belongs.

   tests/test_msl_quad_discard.py checks the rule, and draws the case on the Mac's GPU. */
#pragma once
#import <Foundation/Foundation.h>

static inline NSRegularExpression *msl_quad_re(NSString *pattern) {
    return [NSRegularExpression regularExpressionWithPattern:pattern options:NSRegularExpressionAnchorsMatchLines error:nil];
}
static inline BOOL msl_quad_has(NSString *text, NSUInteger from, NSRegularExpression *re) {
    return [re firstMatchInString:text options:0 range:NSMakeRange(from, text.length - from)] != nil;
}
/* The condition's own names get no new value between the discard and the return. */
static inline BOOL msl_quad_same(NSString *condition, NSString *between) {
    for (NSTextCheckingResult *m in [msl_quad_re(@"[A-Za-z_]\\w*") matchesInString:condition options:0 range:NSMakeRange(0, condition.length)])
        if (msl_quad_has(between, 0, msl_quad_re([NSString stringWithFormat:@"^\\s*%@\\b[^\\n;=]*=[^=]", [condition substringWithRange:m.range]]))) return NO;
    return YES;
}
/* The source with those returns waiting for their group, or nil when it has none. */
static inline NSString *msl_quad_discard(NSString *src) {
    if (!src || [src rangeOfString:@"discard_fragment();" options:NSLiteralSearch].location == NSNotFound
             || [src rangeOfString:@"clamped_lod(" options:NSLiteralSearch].location == NSNotFound) return nil;   // nearly every shader
    static NSRegularExpression *discard, *level, *unsafe; static dispatch_once_t once;
    dispatch_once(&once, ^{
        discard = msl_quad_re(@"^    if \\(([^\\n]+)\\)\\n    \\{\\n        discard_fragment\\(\\);\\n    \\}\\n");
        level = msl_quad_re(@"\\bcalculate_(?:un)?clamped_lod\\(");
        unsafe = msl_quad_re(@"\\b(?:for|while) ?\\(|\\bdo\\b|\\.write\\(|\\batomic_|^\\s*\\(?\\*?\\(*(?:spvDescriptorSet|device\\b|reinterpret_cast<device)");
    });
    NSString *const end = @"\n    }\n", *const leave = @"\n        return out;";
    NSMutableArray<NSValue *> *found = [NSMutableArray array];
    for (NSTextCheckingResult *m in [discard matchesInString:src options:0 range:NSMakeRange(0, src.length)]) {
        NSString *c = [src substringWithRange:[m rangeAtIndex:1]], *open = [NSString stringWithFormat:@"\n    if (%@)\n    {\n", c];
        NSUInteger from = NSMaxRange(m.range) - 1;   // the line end the block that returns may start with
        NSRange head = [src rangeOfString:open options:NSLiteralSearch range:NSMakeRange(from, src.length - from)];
        if (head.location == NSNotFound) continue;
        NSUInteger body = NSMaxRange(head) - 1;
        NSRange close = [src rangeOfString:end options:NSLiteralSearch range:NSMakeRange(body, src.length - body)];
        if (close.location == NSNotFound || ![[src substringWithRange:NSMakeRange(body, close.location - body)] hasSuffix:leave]) continue;
        if (!msl_quad_same(c, [src substringWithRange:NSMakeRange(from, head.location - from)])) continue;
        NSUInteger after = NSMaxRange(close);
        if (!msl_quad_has(src, after, level) || msl_quad_has(src, after, unsafe)) continue;
        [found addObject:[NSValue valueWithRange:NSMakeRange(head.location + strlen("\n    if ("), c.length)]];
    }
    if (!found.count) return nil;
    NSMutableString *out = [src mutableCopy];
    for (NSValue *v in found.reverseObjectEnumerator) {   // from the last: the ranges before it stay true
        [out insertString:@")" atIndex:NSMaxRange(v.rangeValue)];
        [out insertString:@"quad_all(" atIndex:v.rangeValue.location];
    }
    return out;
}
