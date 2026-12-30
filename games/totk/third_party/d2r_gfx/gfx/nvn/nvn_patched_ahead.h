/* The patched shader variants (nvn_mtl.m variant_library) compiled before the title instead of in play (2026-12-27).
   A draw that first needs one compiles it on the submit thread: 80-225 ms each when this Mac's Metal cache has not seen the
   source, which is every new install, and every variant whose text an update changed. Tears of the Kingdom and Breath of the
   Wild carry them as libraries (build_app.py variant_sources). Ocarina of Time's pipeline archive is made from the sources,
   and Metal takes an archived pipeline only with the very library it was made from, so its App carries the sources:
   build/patched-shaders.pack (games/oot/build.py patched_shaders), raw deflate of the texts with a zero byte after each.
   Compiling a text once is enough: the library is dropped, Metal's own cache answers the draw's compile in 0.1 ms. The
   same cache makes the next start's pass short, so nothing records that it was done (a record would outlive a cache macOS
   cleared). Before the title and not behind it: compiled in play on 4 threads they held up frames of about 100 ms.
   No file (the other games, iOS): nothing. TOTK_PATCHED_AHEAD=0: off. */
#pragma once
#include <Foundation/Foundation.h>
#include <stdatomic.h>

/* The texts of a pack, or nil when it is not one: every text ends with its zero byte. */
static NSArray<NSData *> *patched_pack_texts(NSData *pack) {
    NSData *all = pack.length ? [pack decompressedDataUsingAlgorithm:NSDataCompressionAlgorithmZlib error:nil] : nil;
    const char *p = all.bytes, *end = p + all.length;
    if (!all.length || end[-1]) return nil;
    NSMutableArray<NSData *> *texts = [NSMutableArray array];
    while (p < end) { size_t n = strlen(p); if (n) [texts addObject:[NSData dataWithBytes:p length:n]]; p += n + 1; }
    return texts;
}
/* Each text once, on `threads` threads; progress(done, total) now and then, on the calling thread's share only. Returns how
   many did not compile (the draw that needs one says why, as before). */
static size_t patched_compile_all(NSArray<NSData *> *texts, size_t threads, BOOL (^compile)(NSString *), void (^progress)(size_t, size_t)) {
    __block _Atomic size_t next = 0, done = 0, bad = 0;
    dispatch_apply(threads, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t w) {
        for (;;) @autoreleasepool {
            size_t i = atomic_fetch_add(&next, 1); if (i >= texts.count) break;
            NSString *src = [[NSString alloc] initWithData:texts[i] encoding:NSUTF8StringEncoding];
            if (!src || !compile(src)) atomic_fetch_add(&bad, 1);
            size_t n = atomic_fetch_add(&done, 1) + 1;
            if (!w && progress) progress(n, texts.count);
        }
    });
    return atomic_load(&bad);
}
