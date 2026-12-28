/* The allocators of a submission's later parts (nvn_alloc_parts.h), against a device that only counts: which one each part
   gets, when one is reset, and that none is reset while the GPU still reads it. Built and read by test_alloc_parts.py. */
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#define MDIE(...) do { printf(__VA_ARGS__); puts(""); exit(3); } while (0)

@interface MTL4CommandAllocatorDescriptor : NSObject @end
@implementation MTL4CommandAllocatorDescriptor @end
@protocol MTL4CommandAllocator <NSObject> - (void)reset; - (uint64_t)allocatedSize; @end
@interface Allocator : NSObject <MTL4CommandAllocator> @property int number, resets; @end
@implementation Allocator - (void)reset { _resets++; } - (uint64_t)allocatedSize { return 1000 + (uint64_t)_number; } @end
@interface Device : NSObject @property int made; @end
@implementation Device
- (id<MTL4CommandAllocator>)newCommandAllocatorWithDescriptor:(id)d error:(NSError **)e { (void)d; (void)e; Allocator *a = [Allocator new]; a.number = _made++; return a; }
@end
static Device *g_dev;
#include "nvn_alloc_parts.h"

#define NEED(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static Allocator *part(uint64_t done) { return (Allocator *)alloc_parts_next(done); }
int main(void) { @autoreleasepool {
    g_dev = [Device new];
    alloc_parts_end(1); NEED(g_dev.made == 0);                               /* a submission of one part takes none */
    Allocator *a = part(0); NEED(part(0) == a && part(0) == a && g_dev.made == 1);   /* all later parts share one */
    alloc_parts_end(2);
    Allocator *b = part(1); NEED(b != a && a.resets == 0); alloc_parts_end(3);       /* a is still read: another one */
    NEED(part(2) == a && a.resets == 1 && b.resets == 0); alloc_parts_end(4);        /* the GPU is done with a: reset, once */
    NEED(part(2) != a); alloc_parts_end(5);
    for (uint64_t f = 6; f < 40; f++) {                                              /* nothing finishes any more */
        Allocator *c = part(2); NEED(g_dev.made <= ALLOC_PARTS);
        if (g_dev.made == ALLOC_PARTS && f > 5 + ALLOC_PARTS) NEED(c.number == ALLOC_PARTS - 1 && c.resets == 0);   /* on in the last one, as it is */
        alloc_parts_end(f);
    }
    NEED(g_dev.made == ALLOC_PARTS && a.resets == 1 && b.resets == 0);
    NEED(part(3) == b && b.resets == 1); alloc_parts_end(40);                        /* the first that is finished with */
    NEED(alloc_parts_bytes() == ALLOC_PARTS * 1000 + ALLOC_PARTS * (ALLOC_PARTS - 1) / 2);
    puts("ok"); return 0;
} }
