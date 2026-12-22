#include <mach/mach.h>   /* task_info: gpu_memory_words */
/* CPU-side evidence for #2112. Only the replay thread records pipeline binds;
 * feedback owns an immutable copy, never the next submission's live state.
 * Labels identify candidates in a failed submission, not the guilty shader.
 * No GPU work, resources, waits or shader semantics are changed here. */
#define GPU_TRACE_PIPELINES 96
static NSString *g_gpu_trace_labels[GPU_TRACE_PIPELINES];
static uint64_t g_gpu_trace_binds;
static _Atomic uint64_t g_gpu_trace_sequence;

@interface NVNGPUErrorTrace : NSObject {
@public
    uint64_t sequence, frame, fence, binds;
    unsigned chunk;
    NSString *role;
    NSArray<NSString *> *pipelines;
}
@end
@implementation NVNGPUErrorTrace
@end

/* Whether the replay records pipeline binds for the report (gpu_trace_pipeline at enc_r_pso / enc_c_pso). Each record reads
 * the pipeline's label and stores it in the ring (an Objective-C call, a retain and a release per bind); Breath of the Wild
 * binds pipelines thousands of times a frame on the replay thread, its critical path. On by default in Ocarina of Time,
 * whose #2112 this evidence is for; off in the other games. TOTK_GPU_TRACE=1 turns it on and =0 off, in any game, and
 * "flag gpu_trace 0|1" (gpu_trace_set) switches it while the game runs (A/B). */
static _Atomic int g_gpu_trace_on = -1;
static int gpu_trace_on(void) {
    int v = atomic_load_explicit(&g_gpu_trace_on, memory_order_relaxed);
    if (v < 0) {
        const char *e = getenv("TOTK_GPU_TRACE");
#ifdef GAME_OOT
        v = !(e && *e && !atoi(e));
#else
        v = e && atoi(e);
#endif
        int unset = -1; atomic_compare_exchange_strong(&g_gpu_trace_on, &unset, v); v = atomic_load(&g_gpu_trace_on);
    }
    return v;
}
static inline void gpu_trace_set(int on) { atomic_store(&g_gpu_trace_on, on != 0); }
static void gpu_trace_pipeline(NSString *label) {
    g_gpu_trace_labels[g_gpu_trace_binds++ % GPU_TRACE_PIPELINES] = label ?: @"unlabelled helper pipeline";
}
static NVNGPUErrorTrace *gpu_trace_take(uint64_t frame, uint64_t fence, unsigned chunk, NSString *role) {
    NVNGPUErrorTrace *t = [NVNGPUErrorTrace new];
    t->sequence = atomic_fetch_add(&g_gpu_trace_sequence, 1) + 1;
    t->frame = frame; t->fence = fence; t->chunk = chunk; t->role = role; t->binds = g_gpu_trace_binds;
    NSMutableArray *labels = [NSMutableArray array];
    uint64_t start = t->binds > GPU_TRACE_PIPELINES ? t->binds - GPU_TRACE_PIPELINES : 0;
    for (uint64_t i = start; i < t->binds; i++) {
        unsigned slot = i % GPU_TRACE_PIPELINES;
        [labels addObject:g_gpu_trace_labels[slot]];
        g_gpu_trace_labels[slot] = nil;
    }
    t->pipelines = [labels copy]; g_gpu_trace_binds = 0;
    return t;
}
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
   under it (NSUnderlyingErrorKey, NSMultipleUnderlyingErrorsKey). */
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
static void gpu_error_write(NSString *text) {
    /* Separate, failure-only file: normal launcher stderr can be /dev/null.
       Preserve the previous run's report until a new failure occurs. Bound the
       number of reports at the callers; never persist shader source or inputs. */
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static int wrote;
    pthread_mutex_lock(&lock);
    MLOG("【红】%s", text.UTF8String);
    const char *path = getenv("OOT_GPU_ERROR_LOG");
    if (path && *path) {
        FILE *f = fopen(path, wrote ? "a" : "w");
        if (f) { fputs(text.UTF8String, f); fputc('\n', f); fflush(f); fclose(f); wrote = 1; }
        else MLOG("cannot save GPU error report: %s", strerror(errno));
    }
    fflush(stderr);
    pthread_mutex_unlock(&lock);
}
/* A label as the reports print it: 16 hex digits of each name, enough to find the shader and what the diagnostic flags
   take (skipfs_<16 digits>). A report that is sent loses every run of 32 or more, a key's length (build_errors.py clean),
   so whole names came out as "cs=<hex>": 1039-1042, an M1 Max hung in one of a few compute shaders, name none of them. */
static NSString *gpu_error_names(NSString *label) {
    return [label stringByReplacingOccurrencesOfString:@"([0-9a-f]{16})[0-9a-f]{16,}" withString:@"$1"
                                               options:NSRegularExpressionSearch range:NSMakeRange(0, label.length)];
}
static void gpu_error_report(NSError *error, NVNGPUErrorTrace *t, double start, double end, NSString *context) {
    static unsigned reports; // Metal feedback queue is serial.
    if (!error || reports++ >= 8) return;
    NSMutableString *s = [NSMutableString stringWithFormat:
        @"[gpu-error] submit=%llu frame=%llu fence=%llu chunk=%u role=%@ domain=%@ code=%ld GPU=%.9f..%.9f\n%@\n%@\n"
         "pipeline_binds=%llu retained=%lu omitted=%llu (CPU encoded candidates; not proof of GPU execution/fault)%s:",
        (unsigned long long)t->sequence, (unsigned long long)t->frame, (unsigned long long)t->fence, t->chunk, t->role,
        error.domain, (long)error.code, start, end, error.description, context ?: @"",
        (unsigned long long)t->binds, (unsigned long)t->pipelines.count, (unsigned long long)(t->binds - t->pipelines.count),
        !t->binds && !gpu_trace_on() ? " [pipeline trace off in this game: TOTK_GPU_TRACE=1 records it]" : ""];
    /* fault VA 实验（2026-12-13）：错误描述只含 localizedDescription；faulting VA 若在 userInfo 的其它键里
       （IOGPU 的 fault 地址常在 description 的括号码或独立键），这里原样转储一次（每次报告一条，上限 8 条）。 */
    NSString *ui = error.userInfo.description;
    if (ui.length) [s appendFormat:@"\nuserInfo: %@", ui.length > 2400 ? [ui substringToIndex:2400] : ui];
    NSUInteger i = 0;
    for (NSString *label in t->pipelines) [s appendFormat:@"\n  bind[%llu] %@", (unsigned long long)(t->binds - t->pipelines.count + i++), gpu_error_names(label)];
    gpu_error_write(s);
}
static void gpu_compile_error(NSError *error, NSString *label) {
    static _Atomic unsigned reports;
    if (error && atomic_fetch_add(&reports, 1) < 8)
        gpu_error_write([NSString stringWithFormat:@"[gpu-compile-error] pipeline=%@ domain=%@ code=%ld\n%@",
            gpu_error_names(label), error.domain, (long)error.code, error.description]);
}
