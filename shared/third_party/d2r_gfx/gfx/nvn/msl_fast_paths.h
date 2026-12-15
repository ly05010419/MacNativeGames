/* Faster Metal for two pieces of the Switch 2 translator's output (#2560), made where the runtime compiles MSL
   (totk_msl_library), so the translator and every player's translation cache stay as they are. Each piece is replaced
   only in the exact form checked here, by code that gives the GPU the same results:

   - dmsh_hmma16816_f16, the translator's HMMA.16816 (f16) helper: it emulates the matrix multiply lane by lane through
     threadgroup memory (64 loads and 64 FMAs a lane). The same fragments go through the GPU's 8x8 matrix unit here, with
     float accumulators as before, then rounded to half once. Tears of the Kingdom (Switch 2 Edition)'s movie upscaler
     network (241 calls) took 20.3 ms a frame this way and takes 3.6 ms; the results are bit-identical
     (tests/test_msl_fast_paths.py, 2,097,152 halves of random fragments and of arbitrary bit patterns). The helper owns
     the 256 words of scratch it is given, and the kernel uses that array for nothing else (the translator's
     TensorPass), so what it leaves there is not seen. Only the body whose names-normalized SHA-256 is HMMA_FORM is
     replaced (the one form in tk2 and Donkey Kong Bananza, 2026-12-15, with a scratch array of 256 or 1024 words).
   - SPIRV-Cross's compare-and-swap with expected value 0, relaxed, on device memory (the translator's written-page log
     does 8 of these for every store to global memory): a load first, and the swap only when the word holds 0. A swap
     that fails is a read of the word, so a non-zero load is what the swap would have returned. The page log stopped
     costing 20 of the movie's 64 ms a frame (in game, 138 frames: 63.6 -> 43.1 ms).

   A source this changes is never taken from the app's prebuilt libraries (compiled from the source as it is).
   TOTK_MSL_FAST=0 turns both off. */
#pragma once
#import <Foundation/Foundation.h>
#include <CommonCrypto/CommonDigest.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* SHA-256 of the translator's helper, from "int dmsh_hmma16816_f16(" to its closing "\n}", as msl_fast_form writes it. */
#define HMMA_FORM "f06f2f330eda622fc5394173728a70e1b5d1f88634303a7f81f0b18f489f38f9"

static _Atomic uint64_t g_msl_fast_hmma, g_msl_fast_cas;

static int msl_fast_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("TOTK_MSL_FAST"); on = !(e && !strcmp(e, "0")); }
    return on;
}

static NSRegularExpression *msl_fast_names(void) {
    static NSRegularExpression *re; static dispatch_once_t once;
    dispatch_once(&once, ^{ re = [NSRegularExpression regularExpressionWithPattern:@"(?<![A-Za-z0-9_])_[0-9]+(?![A-Za-z0-9_])" options:0 error:nil]; });
    return re;
}

/* The hex SHA-256 of text with its _<digits> names renamed in order of first use and the scratch array's length written
   N (256 words a simdgroup: 256 for one, 1024 for four; the helper touches base..base+255 either way); names gets the
   names in that order. */
static NSString *msl_fast_form(NSString *helper, NSMutableArray<NSString *> *names) {
    static NSRegularExpression *len; static dispatch_once_t once;
    dispatch_once(&once, ^{ len = [NSRegularExpression regularExpressionWithPattern:@"spvUnsafeArray<uint, [0-9]+>&" options:0 error:nil]; });
    NSString *text = [len stringByReplacingMatchesInString:helper options:0 range:NSMakeRange(0, helper.length) withTemplate:@"spvUnsafeArray<uint, N>&"];
    NSMutableString *out = [NSMutableString stringWithCapacity:text.length];
    NSMutableDictionary<NSString *, NSString *> *seen = [NSMutableDictionary dictionary];
    __block NSUInteger at = 0;
    [msl_fast_names() enumerateMatchesInString:text options:0 range:NSMakeRange(0, text.length)
                                    usingBlock:^(NSTextCheckingResult *m, NSMatchingFlags f, BOOL *stop) {
        NSString *name = [text substringWithRange:m.range], *to = seen[name];
        if (!to) { to = [NSString stringWithFormat:@"_n%lu", (unsigned long)seen.count]; seen[name] = to; [names addObject:name]; }
        [out appendString:[text substringWithRange:NSMakeRange(at, m.range.location - at)]]; [out appendString:to];
        at = NSMaxRange(m.range);
    }];
    [out appendString:[text substringFromIndex:at]];
    NSData *d = [out dataUsingEncoding:NSUTF8StringEncoding];
    unsigned char md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    char hex[2 * sizeof md + 1]; for (size_t i = 0; i < sizeof md; i++) snprintf(hex + 2 * i, 3, "%02x", md[i]);
    return @(hex);
}

/* The helper's body through the matrix unit. Names: lane, base, a0..a3, b0, b1, c0, c1, d1, scratch (the signature's
   order). A: rows of 16 halves at words 0..127, B: columns of 16 halves at 128..191, C: rows of 8 halves at 192..255. */
static NSString *msl_fast_hmma_body(NSArray<NSString *> *n) {
    NSString *body =
        @"{\n"
        "    int g = L >> 2, t = L & 3;\n"
        "    S[B + (g << 3) + t] = uint(A0); S[B + ((g + 8) << 3) + t] = uint(A1);\n"
        "    S[B + (g << 3) + t + 4] = uint(A2); S[B + ((g + 8) << 3) + t + 4] = uint(A3);\n"
        "    S[B + 128 + (g << 3) + t] = uint(B0); S[B + 128 + (g << 3) + t + 4] = uint(B1);\n"
        "    S[B + 192 + (g << 2) + t] = uint(C0); S[B + 192 + ((g + 8) << 2) + t] = uint(C1);\n"
        "    simdgroup_barrier(mem_flags::mem_threadgroup);\n"
        "    threadgroup half *h = (threadgroup half *)&S[B];\n"
        "    simdgroup_half8x8 a00, a01, a10, a11, b0, b1, c0, c1;\n"
        "    simdgroup_load(a00, h, 16, ulong2(0, 0)); simdgroup_load(a01, h, 16, ulong2(8, 0));\n"
        "    simdgroup_load(a10, h, 16, ulong2(0, 8)); simdgroup_load(a11, h, 16, ulong2(8, 8));\n"
        "    simdgroup_load(b0, h + 256, 16, ulong2(0, 0), true); simdgroup_load(b1, h + 256, 16, ulong2(8, 0), true);\n"
        "    simdgroup_load(c0, h + 384, 8, ulong2(0, 0)); simdgroup_load(c1, h + 384, 8, ulong2(0, 8));\n"
        "    simdgroup_float8x8 d0, d1;\n"   // float accumulators, as the helper's FMAs: the C fragments widened
        "    d0.thread_elements()[0] = float(c0.thread_elements()[0]); d0.thread_elements()[1] = float(c0.thread_elements()[1]);\n"
        "    d1.thread_elements()[0] = float(c1.thread_elements()[0]); d1.thread_elements()[1] = float(c1.thread_elements()[1]);\n"
        "    simdgroup_multiply_accumulate(d0, a00, b0, d0); simdgroup_multiply_accumulate(d0, a01, b1, d0);\n"
        "    simdgroup_multiply_accumulate(d1, a10, b0, d1); simdgroup_multiply_accumulate(d1, a11, b1, d1);\n"
        "    simdgroup_barrier(mem_flags::mem_threadgroup);\n"
        "    threadgroup float *o = (threadgroup float *)&S[B];\n"   // A's words, read into the matrices above
        "    simdgroup_store(d0, o, 8, ulong2(0, 0)); simdgroup_store(d1, o, 8, ulong2(0, 8));\n"
        "    simdgroup_barrier(mem_flags::mem_threadgroup);\n"
        "    float2 r0 = float2(o[g * 8 + 2 * t], o[g * 8 + 2 * t + 1]), r1 = float2(o[(g + 8) * 8 + 2 * t], o[(g + 8) * 8 + 2 * t + 1]);\n"
        "    simdgroup_barrier(mem_flags::mem_threadgroup);\n"
        "    D1 = int(as_type<uint>(half2(r1)));\n"
        "    return int(as_type<uint>(half2(r0)));\n"
        "}";
    NSArray *keys = @[@"L", @"B", @"A0", @"A1", @"A2", @"A3", @"B0", @"B1", @"C0", @"C1", @"D1", @"S"];
    NSMutableString *out = [body mutableCopy];
    /* the placeholders as whole words, longest first so B is not taken out of B0 / B1 */
    NSArray *order = [keys sortedArrayUsingComparator:^NSComparisonResult(NSString *x, NSString *y) { return x.length < y.length ? NSOrderedDescending : x.length > y.length ? NSOrderedAscending : NSOrderedSame; }];
    for (NSString *k in order) {
        NSString *pat = [NSString stringWithFormat:@"(?<![A-Za-z0-9_])%@(?![A-Za-z0-9_])", k];
        NSString *to = [NSRegularExpression escapedTemplateForString:n[[keys indexOfObject:k]]];
        [[NSRegularExpression regularExpressionWithPattern:pat options:0 error:nil] replaceMatchesInString:out options:0 range:NSMakeRange(0, out.length) withTemplate:to];
    }
    return out;
}

static NSString *msl_fast_hmma(NSString *src, int count) {
    NSRange sig = [src rangeOfString:@"\nint dmsh_hmma16816_f16("];
    if (sig.location == NSNotFound) return src;
    NSUInteger start = sig.location + 1;
    NSRange close = [src rangeOfString:@"\n}\n" options:0 range:NSMakeRange(start, src.length - start)];
    if (close.location == NSNotFound) return src;
    NSString *helper = [src substringWithRange:NSMakeRange(start, close.location + 2 - start)];
    NSMutableArray<NSString *> *names = [NSMutableArray array];
    if (![msl_fast_form(helper, names) isEqualToString:@HMMA_FORM] || names.count < 12) return src;
    NSRange brace = [helper rangeOfString:@"\n{\n"];
    if (brace.location == NSNotFound) return src;
    NSString *head = [helper substringToIndex:brace.location + 1];   // the signature, as it was
    if (count) atomic_fetch_add_explicit(&g_msl_fast_hmma, 1, memory_order_relaxed);
    return [src stringByReplacingCharactersInRange:NSMakeRange(start, helper.length)
                                        withString:[head stringByAppendingString:msl_fast_hmma_body([names subarrayWithRange:NSMakeRange(0, 12)])]];
}

static NSString *msl_fast_cas(NSString *src, int count) {
    if (![src containsString:@"atomic_compare_exchange_weak_explicit"]) return src;
    static NSRegularExpression *re; static dispatch_once_t once;
    dispatch_once(&once, ^{
        re = [NSRegularExpression regularExpressionWithPattern:
              @"([ \\t]*)uint (_[0-9]+);\\n\\1do\\n\\1\\{\\n\\1    \\2 = 0u;\\n"
              "\\1\\} while \\(!atomic_compare_exchange_weak_explicit\\(\\(device atomic_uint\\*\\)&([^,\\n]+\\[_[0-9]+\\]), &\\2, ([^,\\n]+), "
              "memory_order_relaxed, memory_order_relaxed\\) && \\2 == 0u\\);\\n" options:0 error:nil];
    });
    NSMutableString *out = [src mutableCopy];
    NSUInteger n = [re replaceMatchesInString:out options:0 range:NSMakeRange(0, out.length) withTemplate:
        @"$1uint $2 = atomic_load_explicit((device atomic_uint*)&$3, memory_order_relaxed);\n"
         "$1if ($2 == 0u)\n$1{\n"
         "$1    do\n$1    {\n$1        $2 = 0u;\n"
         "$1    } while (!atomic_compare_exchange_weak_explicit((device atomic_uint*)&$3, &$2, $4, memory_order_relaxed, memory_order_relaxed) && $2 == 0u);\n"
         "$1}\n"];
    if (!n) return src;
    if (count) atomic_fetch_add_explicit(&g_msl_fast_cas, n, memory_order_relaxed);
    return out;
}

/* The source with both pieces replaced (the same object when neither is there); counted (msl_fast_count) when count. */
static NSString *msl_fast_rewrite(NSString *src, int count) {
    if (!src || !msl_fast_on()) return src;
    return msl_fast_cas(msl_fast_hmma(src, count), count);
}
static NSString *msl_fast_paths(NSString *src) { return msl_fast_rewrite(src, 1); }
static void msl_fast_count(uint64_t *hmma, uint64_t *cas) { *hmma = atomic_load(&g_msl_fast_hmma); *cas = atomic_load(&g_msl_fast_cas); }

/* Whether msl_fast_paths changes this source (a prebuilt library of it would be the slower code). */
static int msl_fast_paths_change(NSData *raw) {
    if (!raw || !msl_fast_on()) return 0;
    if (!memmem(raw.bytes, raw.length, "dmsh_hmma16816_f16(", 19) && !memmem(raw.bytes, raw.length, "atomic_compare_exchange_weak_explicit", 37)) return 0;
    NSString *src = [[NSString alloc] initWithData:raw encoding:NSUTF8StringEncoding];
    return src && msl_fast_rewrite(src, 0) != src;   // counted when compiled, not here
}
