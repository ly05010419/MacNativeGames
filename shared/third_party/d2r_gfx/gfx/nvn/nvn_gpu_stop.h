/* When the GPU fails: what the error was, and the end of a game whose GPU no longer works, for every renderer.
   Needs MLOG, MDIE and start_notice.h before it. A renderer that knows more about its last work defines
   GPU_HANG_DETAILS(n) first, n being which hang in a row this one is. */
#include <mach/mach.h>   /* task_info: gpu_memory_words */
#include <pthread.h>
#include <time.h>
#ifndef GPU_HANG_DETAILS
#define GPU_HANG_DETAILS(n) ((void)0)
#endif
static int gpu_error_is_hang(NSError *error) {
    /* Metal 4 uses a different domain AND numbering. Code 2 means NotPermitted,
       not the old MTLCommandBufferErrorTimeout. Inspect nested errors too. */
    NSError *current = error;
    for (unsigned depth = 0; current && depth < 8; depth++) {
        if (([current.domain isEqualToString:MTL4CommandQueueErrorDomain] && current.code == MTL4CommandQueueErrorTimeout) ||
            ([current.domain isEqualToString:MTLCommandBufferErrorDomain] && current.code == MTLCommandBufferErrorTimeout)) return 1;
        NSString *d = current.description.lowercaseString;
        if ([d containsString:@"timeout"] || [d containsString:@"hang"] || [d containsString:@"innocentvictim"]) return 1;
        id underlying = current.userInfo[NSUnderlyingErrorKey];
        current = [underlying isKindOfClass:NSError.class] ? underlying : nil;
    }
    return 0;
}
/* How many submissions in a row have failed as a hang, the one at `now` (ns) among them: a minute without one, and the count
   starts again. It never did, and four players' games were stopped as hung twice (December 2026: 903, 1179, 1314, 1316)
   over two errors 10 minutes to half an hour apart, with normal play between them. What really hangs, or has no memory
   left, fails again within 4 seconds in all of that month's reports. */
enum { GPU_HANG_ROW_S = 60 };
static int gpu_hangs_in_a_row(uint64_t now) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;   // more than one queue can report
    static uint64_t last; static int row;
    pthread_mutex_lock(&lock);
    row = row && (now <= last || now - last <= GPU_HANG_ROW_S * 1000000000ull) ? row + 1 : 1;
    if (now > last) last = now;
    int n = row;
    pthread_mutex_unlock(&lock);
    return n;
}
/* Whether a failed submission ran out of GPU memory: Metal 4's MTL4CommandQueueErrorOutOfMemory, the old queue's
   MTLCommandBufferErrorOutOfMemory or IOGPU's kIOGPUCommandBufferCallbackErrorOutOfMemory, in the error itself or any error
   under it (NSUnderlyingErrorKey, NSMultipleUnderlyingErrorsKey). Report 77 of 2026-12-14 (Tears of the Kingdom's Switch 2
   Edition on a 24 GB Mac, the game at 24,532 MB): the outer error was MTL4CommandQueueErrorTimeout (code 1), every error
   under it OutOfMemory (code 3), so gpu_error_is_hang held and the stop said "GPU 连续超时 / 挂起". */
static int gpu_error_is_out_of_memory(NSError *error) {
    NSMutableArray<NSError *> *left = error ? [NSMutableArray arrayWithObject:error] : [NSMutableArray array];
    for (unsigned seen = 0; left.count && seen < 64; seen++) {
        NSError *current = left.firstObject;
        [left removeObjectAtIndex:0];
        if (([current.domain isEqualToString:MTL4CommandQueueErrorDomain] && current.code == MTL4CommandQueueErrorOutOfMemory) ||
            ([current.domain isEqualToString:MTLCommandBufferErrorDomain] && current.code == MTLCommandBufferErrorOutOfMemory) ||
            [current.localizedDescription containsString:@"kIOGPUCommandBufferCallbackErrorOutOfMemory"]) return 1;
        id under = current.userInfo[NSUnderlyingErrorKey];
        if ([under isKindOfClass:NSError.class]) [left addObject:under];
        id several = current.userInfo[NSMultipleUnderlyingErrorsKey];
        if ([several isKindOfClass:NSArray.class])
            for (id each in (NSArray *)several) if ([each isKindOfClass:NSError.class]) [left addObject:each];
    }
    return 0;
}
/* The memory the game holds and the Mac has, for the line that stops a game the GPU ran out of memory for */
static NSString *gpu_memory_words(void) {
    task_vm_info_data_t vm; mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    unsigned long long footprint = task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &count) == KERN_SUCCESS
        ? vm.phys_footprint >> 20 : 0;
    return [NSString stringWithFormat:@"游戏占用 %llu MB，这台 Mac 共 %llu GB", footprint,
            (unsigned long long)(NSProcessInfo.processInfo.physicalMemory >> 30)];
}
/* A GPU that stops answering (a shader that never ends, a hang) ends the game: the second command buffer in a row that fails
   with a timeout / hang error (gpu_hangs_in_a_row: within a minute) aborts the process, which lets the kernel tear the GPU
   context down. Left running, the game resubmits the same work every frame, WindowServer starves and the Mac kernel-panics
   through its watchdog (2026-11-07: a translated float-atomic loop that never terminated took the whole Mac down). An
   "InnocentVictim" error (our buffer was discarded because another one hung) counts too: with one game on the GPU, the
   hang is ours.
   Until 2026-12-22 only the renderers of Zelda and three more had this. The others wrote a line for every submission and
   went on with whatever the GPU had left undone, and had a limit of their own on the GPU's memory instead, which stopped
   games that ran well (gpu_budget_bytes). */
static void gpu_hang_guard(NSError *error) {
    NSString *d = error.description ?: @"";
    int hang = gpu_error_is_hang(error);
    if (!hang) return;
    /* A submission the GPU had no memory for fails as a timeout with OutOfMemory under it (report 77 of 2026-12-14): it
       stops the game the same way, said as what it is, with the memory the game held */
    int oom = gpu_error_is_out_of_memory(error);
    int n = gpu_hangs_in_a_row(clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
    if (oom) MLOG("【红】GPU 内存不足（连续第 %d 次，%s）：%s", n, gpu_memory_words().UTF8String, d.UTF8String);
    else MLOG("【红】GPU 超时 / 挂起（连续第 %d 次）：%s", n, d.UTF8String);
    GPU_HANG_DETAILS(n);
    if (n >= 2) stop_notice_gpu(oom);
    if (n >= 2 && oom) MDIE("GPU 内存不足（Metal：Insufficient Memory），停止游戏；%s：%s", gpu_memory_words().UTF8String, d.UTF8String);
    if (n >= 2) MDIE("GPU 连续超时 / 挂起，停止游戏以保护系统（WindowServer 看门狗会让整机重启）：%s", d.UTF8String);
}
/* The submission that failed, for a thread that waits for its results and stops the game because they never come. Metal
   says a failure on its own queue, and a waiter often ended the game before the guard above saw the second one: reports 2143,
   2150 and 2151 (December 2026, Ocarina of Time on Macs with 8 GB, the game at 9 GB) read "descriptor input writer failed", and
   the player got no notice, when the GPU had no memory left. gpu_error_report keeps the error (the first one, or the
   first that says there was no memory) before the flag a waiter looks at is set. */
static NSError *g_gpu_failure;
static pthread_mutex_t g_gpu_failure_lock = PTHREAD_MUTEX_INITIALIZER;
static inline void gpu_failure_keep(NSError *error) {
    if (!error) return;
    pthread_mutex_lock(&g_gpu_failure_lock);
    if (!g_gpu_failure || (gpu_error_is_out_of_memory(error) && !gpu_error_is_out_of_memory(g_gpu_failure))) g_gpu_failure = error;
    pthread_mutex_unlock(&g_gpu_failure_lock);
}
static inline void gpu_failure_stop(const char *waiting) {   // does not return
    pthread_mutex_lock(&g_gpu_failure_lock);
    NSError *error = g_gpu_failure;
    pthread_mutex_unlock(&g_gpu_failure_lock);
    int oom = gpu_error_is_out_of_memory(error);
    const char *d = error ? error.description.UTF8String : "no error kept";
    if (oom || gpu_error_is_hang(error)) stop_notice_gpu(oom);
    if (oom) MDIE("GPU 内存不足（Metal：Insufficient Memory），停止游戏；%s（%s）：%s", gpu_memory_words().UTF8String, waiting, d);
    MDIE("GPU 提交失败，停止游戏（%s）：%s", waiting, d);
}
