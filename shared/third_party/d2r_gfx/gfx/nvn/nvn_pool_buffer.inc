/* The GPU's view of a memory pool: one zero-copy Metal buffer over the pool's pages. For every copy of nvn_mtl.m, which
   may limit its length first (#define POOL_BUFFER_MAX).

   Metal takes each page's protection from the CPU's page table at the moment it makes the buffer, and keeps it. One page
   that is read-only then makes the whole buffer read-only for the GPU: what shaders and copies write into it is lost
   without an error, and a copy out of a texture ends in a page fault, or as the "innocent victim" of one (M6, macOS
   27.2). To make a page read-only later does nothing to the buffer.

   The write tracking (nvn_dirty.c) makes pages read-only all the time, and a new pool shares its first and its last page
   with the pools beside it: the game counts in pages of 4 KiB, the Mac in pages of 16. Seven players' logs of December
   2026 have such errors (Macs with an M1, an M4 Max and an A18 Pro). So the tracking keeps every page writable while
   Metal makes the buffer (nvn_dirty_map_begin). A buffer the GPU only reads can be made over read-only pages. */
#include "mach_vm_compat.h"
enum { POOL_WHY = 160 };

/* The whole buffer becomes resident, so a range with a hole, or with pages the game itself cannot read and write (a
   sparse virtual pool), is not handed to the driver. */
static int pool_span_bad(uintptr_t a, uintptr_t b, char *why) {
    for (mach_vm_address_t at = a; at < b;) {
        mach_vm_address_t ra = at; mach_vm_size_t rs = 0; vm_region_basic_info_data_64_t ri; mach_msg_type_number_t rc = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t ro = MACH_PORT_NULL;
        if (mach_vm_region(mach_task_self(), &ra, &rs, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&ri, &rc, &ro) != KERN_SUCCESS || ra > at)
            return snprintf(why, POOL_WHY, "unmapped hole at %#llx", (unsigned long long)at);
        if ((ri.protection & (VM_PROT_READ | VM_PROT_WRITE)) != (VM_PROT_READ | VM_PROT_WRITE))
            return snprintf(why, POOL_WHY, "pages at %#llx+%#llx have protection %d", (unsigned long long)ra, (unsigned long long)rs, ri.protection);
        at = ra + rs;
    }
    return 0;
}

/* One try, for the whole pages [a, b). nil: why says what is wrong with them, or is empty: Metal refused. */
static id<MTLBuffer> pool_buffer_new(uintptr_t a, uintptr_t b, char *why) {
#ifdef POOL_BUFFER_MAX
    if (b - a > POOL_BUFFER_MAX) MDIE("memory pool pages %#llx+%#llx: %llu MiB zero-copy GPU buffer refused (limit %llu MiB)", (unsigned long long)a,
                                      (unsigned long long)(b - a), (unsigned long long)((b - a) >> 20), (unsigned long long)(POOL_BUFFER_MAX >> 20));
#endif
    size_t read_only; id<MTLBuffer> buf = nil; *why = 0;
    void *window = nvn_dirty_map_begin((const void *)a, b - a, &read_only);
    if (!window) snprintf(why, POOL_WHY, "no memory for the list of its pages");
    else if (!pool_span_bad(a, b, why)) buf = [g_dev newBufferWithBytesNoCopy:(void *)a length:b - a options:MTLResourceStorageModeShared deallocator:nil];
    nvn_dirty_map_end(window);
    static _Atomic unsigned made; unsigned n;
    if (buf && read_only && ((n = atomic_fetch_add(&made, 1) + 1) <= 4 || !(n & (n - 1))))
        MLOG("memory pool buffer %#llx+%#llx: %zu of its pages were read-only for the write tracking, writable while Metal made it (%u such buffers so far)",
             (unsigned long long)a, (unsigned long long)(b - a), read_only, n);
    return buf;
}

/* Metal also refuses a good range now and then, and takes it a moment later: up to `tries` tries, the second at once, then
   2, 4, 8... ms apart. Not for a range longer than any buffer of this Mac. nil: why is that of the last try. */
static id<MTLBuffer> pool_buffer_try(uintptr_t a, uintptr_t b, const void *mem, uint64_t size, int tries, char *why) {
    id<MTLBuffer> buf = pool_buffer_new(a, b, why);
    for (int k = 1; !buf && k < tries && b - a <= g_dev.maxBufferLength; k++) {
        if (k > 1) usleep(1000u << (k - 1));
        buf = pool_buffer_new(a, b, why);
        MLOG("【红】内存池 %p+%#llx 零拷贝缓冲第 %d 次重试%s%s", mem, (unsigned long long)size, k, buf ? "成功" : "失败：", buf ? "" : *why ? why : "Metal 拒绝");
    }
    return buf;
}

/* A pool the game cannot go on without: a buffer, or the end of the process, with the reason on the player's screen. */
__attribute__((unused)) static id<MTLBuffer> pool_buffer_make(uintptr_t a, uintptr_t b, const void *mem, uint64_t size) {
    char why[POOL_WHY]; id<MTLBuffer> buf = pool_buffer_try(a, b, mem, size, 9, why);
    if (buf) return buf;
    if (!*why) stop_notice_pool(b - a, g_dev.maxBufferLength);
    MDIE("内存池 %p+%#llx 建零拷贝缓冲失败：%s（这台 Mac：Metal 单个缓冲最多 %llu MiB，推荐工作集 %llu MiB，已分配 %llu MiB，内存 %llu MiB）",
         mem, (unsigned long long)size, *why ? why : b - a > g_dev.maxBufferLength ? "比 Metal 单个缓冲的上限还长" : "重试 8 次仍被拒绝",
         (unsigned long long)(g_dev.maxBufferLength >> 20), (unsigned long long)(g_dev.recommendedMaxWorkingSetSize >> 20),
         (unsigned long long)(g_dev.currentAllocatedSize >> 20), (unsigned long long)(NSProcessInfo.processInfo.physicalMemory >> 20));
}
