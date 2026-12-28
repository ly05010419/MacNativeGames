/* nvn_alloc_parts.h: the command allocators of a submission's later parts.
 *
 * An allocator that may be released must never have two command buffers in flight. mtl_sub_begin releases the allocators
 * a burst of submissions left idle, and Metal ends the process when it lets one go whose memory it has miscounted:
 *     Assertion failed: (_allocatedSize == 0), function -[IOGPUMetalDeviceShmemPool dealloc]
 * It adds to that count without the pool's lock when the command buffer being encoded outgrows its memory, and takes from
 * it on another thread when the GPU has finished another command buffer of the same allocator (IOGPU of macOS 27.2.1,
 * read 2026-12-23): of two at once, one is lost. The parts of a submission (mtl_sub_split_done) all began on its one
 * allocator. Website crash reports 198 and 1527: Ocarina of Time, macOS 27.2.1 and 26.7.2, after 16 and 40 minutes; the
 * second had released over 128 allocators. A small program with that pattern ended the same way in two of three runs of
 * 28 to 40 s, once at the 5,535th release; with the later parts on allocators that stay, 25,541 releases and none.
 *
 * So the first part has the submission's allocator to itself and the later ones share one of these, which are never
 * released. A submission takes one the GPU has finished with, or a new one; with ALLOC_PARTS of them busy it goes on in
 * the one used last, behind what the GPU still reads there. Submit thread only. */
#ifndef NVN_ALLOC_PARTS_H
#define NVN_ALLOC_PARTS_H

#define ALLOC_PARTS 8
static id<MTL4CommandAllocator> g_parts4[ALLOC_PARTS];
static uint64_t g_parts_fence[ALLOC_PARTS];
static int g_parts_n, g_parts_cur = -1;   // made so far; the one of the submission being recorded, -1 before its second part

/* The allocator the next part begins on: the same one until alloc_parts_end. done: the last fence the GPU has raised. */
static id<MTL4CommandAllocator> alloc_parts_next(uint64_t done) {
    if (g_parts_cur >= 0) return g_parts4[g_parts_cur];
    int pick = -1, last = 0;
    for (int i = 0; i < g_parts_n && pick < 0; i++) {
        if (g_parts_fence[i] <= done) pick = i;
        else if (g_parts_fence[i] > g_parts_fence[last]) last = i;
    }
    if (pick >= 0) [g_parts4[pick] reset];
    else if (g_parts_n < ALLOC_PARTS) {
        NSError *e = nil;
        g_parts4[g_parts_n] = [g_dev newCommandAllocatorWithDescriptor:[MTL4CommandAllocatorDescriptor new] error:&e];
        if (!g_parts4[g_parts_n]) MDIE("新建 MTL4CommandAllocator（后几段）失败：%s", e.localizedDescription.UTF8String);
        pick = g_parts_n++;
    } else pick = last;
    g_parts_cur = pick;
    return g_parts4[pick];
}
/* The submission is committed; the GPU raises fence when it has finished with it. */
static void alloc_parts_end(uint64_t fence) {
    if (g_parts_cur >= 0) g_parts_fence[g_parts_cur] = fence;
    g_parts_cur = -1;
}
static uint64_t alloc_parts_bytes(void) {
    uint64_t n = 0;
    for (int i = 0; i < g_parts_n; i++) n += (uint64_t)[g_parts4[i] allocatedSize];
    return n;
}
#endif
