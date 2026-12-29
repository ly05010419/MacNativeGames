// tests/test_patched_ahead.py: reads a pack as the game does and prints what it would compile.
#include "nvn_patched_ahead.h"
#include <stdio.h>
int main(int argc, char **argv) { (void)argc; @autoreleasepool {
    NSArray<NSData *> *t = patched_pack_texts([NSData dataWithContentsOfFile:@(argv[1])]);
    if (!t) { puts("unreadable"); return 0; }
    NSMutableArray *seen = [NSMutableArray array];
    size_t bad = patched_compile_all(t, 4, ^BOOL(NSString *s) { @synchronized (seen) { [seen addObject:s]; } return ![s hasPrefix:@"bad"]; }, nil);
    for (NSString *s in [seen sortedArrayUsingSelector:@selector(compare:)]) printf("%s\n", s.UTF8String);
    printf("failed %zu\n", bad);
} return 0; }
