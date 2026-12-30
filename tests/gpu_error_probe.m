#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdatomic.h>
#include <pthread.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#define MLOG(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
/* The end of the game, the notice before it and what a renderer adds about its last work: written down, in this order */
static jmp_buf g_ends; static char g_end[1200], g_order[64]; static int g_notice;
static void note(const char *what) { strlcat(g_order, what, sizeof g_order); }
#define MDIE(...) do { snprintf(g_end, sizeof g_end, __VA_ARGS__); note("end"); longjmp(g_ends, 1); } while (0)
static void stop_notice_gpu(int out_of_memory) { g_notice = out_of_memory; note("notice "); }
static void details(int n) { char s[24]; snprintf(s, sizeof s, "details%d ", n); note(s); }
#define GPU_HANG_DETAILS(n) details(n)
#include "nvn_gpu_error.h"
static int guard_ends(NSError *error) {
    g_notice = -1; *g_end = *g_order = 0;
    if (setjmp(g_ends)) return 1;
    gpu_hang_guard(error);
    return 0;
}
static int waiter_ends(void) {
    g_notice = -1; *g_end = *g_order = 0;
    if (setjmp(g_ends)) return 1;
    gpu_failure_stop("descriptor input writer");
    return 0;
}

#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
static NSError *err(NSString *domain, NSInteger code) {
    return [NSError errorWithDomain:domain code:code userInfo:@{NSLocalizedDescriptionKey:@"synthetic failure"}];
}
int main(int argc, char **argv) { @autoreleasepool {
    unsigned checks = 0;
    if (argc != 2) return 2;
    if (!strcmp(argv[1], "--trace-on")) {   // the bind trace's default and TOTK_GPU_TRACE, then "flag gpu_trace" the other way
        int on = gpu_trace_on(); gpu_trace_set(!on);
        printf("trace=%d switched=%d\n", on, gpu_trace_on()); return 0;
    }
    if (!strcmp(argv[1], "--guard")) {   // in a process of its own: it counts by the Mac's clock
        NSError *timeout = err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorTimeout);
        NSError *full = [NSError errorWithDomain:MTL4CommandQueueErrorDomain code:MTL4CommandQueueErrorTimeout
            userInfo:@{NSUnderlyingErrorKey:err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorOutOfMemory)}];
        CHECK(!guard_ends(nil) && !*g_order);
        CHECK(!guard_ends(err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorNotPermitted)) && !*g_order);   // no hang
        CHECK(!guard_ends(full) && !strcmp(g_order, "details1 "));   // the first one: the game goes on
        CHECK(guard_ends(full) && g_notice == 1 && !strcmp(g_order, "details2 notice end"));
        CHECK(strstr(g_end, "GPU 内存不足") && strstr(g_end, " MB，这台 Mac 共 "));
        CHECK(guard_ends(timeout) && g_notice == 0 && !strcmp(g_order, "details3 notice end"));
        CHECK(strstr(g_end, "GPU 连续超时") && !strstr(g_end, "内存不足"));
        printf("guard: %u checks passed\n", checks); return 0;
    }
    if (!strcmp(argv[1], "--waiter")) {   // reports 2143, 2150, 2151: a thread that waits for the failed work ends the game first
        NSError *timeout = err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorTimeout);
        NSError *full = [NSError errorWithDomain:MTL4CommandQueueErrorDomain code:MTL4CommandQueueErrorTimeout
            userInfo:@{NSUnderlyingErrorKey:err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorOutOfMemory)}];
        gpu_trace_pipeline(@"pipeline=r0");
        CHECK(waiter_ends() && g_notice == -1 && strstr(g_end, "descriptor input writer") && strstr(g_end, "no error kept"));
        gpu_error_report(err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorNotPermitted), gpu_trace_take(1, 1, 0, @"main-mid"), 0, 0, nil);
        gpu_error_report(timeout, gpu_trace_take(1, 1, 0, @"main-mid"), 0, 0, nil);   // the first one stays
        CHECK(waiter_ends() && g_notice == -1 && strstr(g_end, "GPU 提交失败") && !strstr(g_end, "内存不足"));
        gpu_error_report(full, gpu_trace_take(1, 1, 1, @"main-mid"), 0, 0, nil);      // but no memory left is the reason
        gpu_error_report(timeout, gpu_trace_take(1, 1, 2, @"main-final"), 0, 0, nil);
        CHECK(waiter_ends() && g_notice == 1 && !strcmp(g_order, "notice end"));
        CHECK(strstr(g_end, "GPU 内存不足") && strstr(g_end, " MB，这台 Mac 共 ") && strstr(g_end, "descriptor input writer"));
        printf("waiter: %u checks passed\n", checks); return 0;
    }
    setenv("OOT_GPU_ERROR_LOG", argv[1], 1);
    CHECK(gpu_error_is_hang(err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorTimeout)));
    CHECK(!gpu_error_is_hang(err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorNotPermitted)));
    CHECK(!gpu_error_is_hang(err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorOutOfMemory)));
    CHECK(gpu_error_is_hang(err(MTLCommandBufferErrorDomain, MTLCommandBufferErrorTimeout)));
    CHECK(!gpu_error_is_hang(err(@"unrelated", MTLCommandBufferErrorTimeout)));
    CHECK(!gpu_error_is_hang(nil));
    NSError *nested = [NSError errorWithDomain:MTL4CommandQueueErrorDomain code:MTL4CommandQueueErrorInternal
        userInfo:@{NSUnderlyingErrorKey:err(MTLCommandBufferErrorDomain, MTLCommandBufferErrorTimeout)}];
    CHECK(gpu_error_is_hang(nested));
    CHECK(gpu_error_is_hang([NSError errorWithDomain:@"IOGPU" code:0 userInfo:@{NSLocalizedDescriptionKey:@"InnocentVictim"}]));
    // Report 77 (2026-12-14): a timeout whose errors underneath, several, are OutOfMemory with IOGPU's under each
    NSError *iogpu = [NSError errorWithDomain:@"IOGPUCommandQueueErrorDomain" code:8 userInfo:nil];
    NSError *oom = [NSError errorWithDomain:MTL4CommandQueueErrorDomain code:MTL4CommandQueueErrorOutOfMemory
        userInfo:@{NSLocalizedDescriptionKey:@"Insufficient Memory (00000008:kIOGPUCommandBufferCallbackErrorOutOfMemory)",
                   NSUnderlyingErrorKey:iogpu}];
    NSError *timedOut = [NSError errorWithDomain:MTL4CommandQueueErrorDomain code:MTL4CommandQueueErrorTimeout
        userInfo:@{NSMultipleUnderlyingErrorsKey:@[oom, oom], NSUnderlyingErrorKey:oom}];
    CHECK(gpu_error_is_hang(timedOut));            // the game still stops at the second
    CHECK(gpu_error_is_out_of_memory(timedOut));   // and says why
    CHECK(gpu_error_is_out_of_memory([NSError errorWithDomain:MTL4CommandQueueErrorDomain code:MTL4CommandQueueErrorTimeout
        userInfo:@{NSMultipleUnderlyingErrorsKey:@[err(@"other", 1), oom]}]));   // not only the first of several
    CHECK(gpu_error_is_out_of_memory(err(MTLCommandBufferErrorDomain, MTLCommandBufferErrorOutOfMemory)));
    CHECK(gpu_error_is_out_of_memory([NSError errorWithDomain:@"IOGPU" code:0 userInfo:@{NSLocalizedDescriptionKey:
        @"(00000008:kIOGPUCommandBufferCallbackErrorOutOfMemory)"}]));
    CHECK(!gpu_error_is_out_of_memory(err(MTL4CommandQueueErrorDomain, MTL4CommandQueueErrorTimeout)));
    CHECK(!gpu_error_is_out_of_memory(nested));
    CHECK(!gpu_error_is_out_of_memory(nil));
    CHECK([gpu_memory_words() containsString:@" MB"] && [gpu_memory_words() containsString:@" GB"]);
    // The guard ends the game at the second hang in a row (--guard above): two errors far apart are not in a row
    #define AT(s) gpu_hangs_in_a_row((uint64_t)((s) * 1e9))
    CHECK(AT(1000) == 1);                         // the first
    CHECK(AT(1004) == 2 && AT(1004.5) == 3);      // report 400: 4 s apart
    CHECK(AT(1003.75) == 4);                      // two queues' reports out of order
    CHECK(AT(1064.5) == 5 && AT(1124.75) == 1);   // a minute after the last one, and longer
    CHECK(AT(1762.75) == 1);                      // report 903: normal play for 638 s
    CHECK(AT(1763) == 2);
    gpu_trace_pipeline(@"pipeline=m0123 task=taskA mesh=meshA fs=fsA");
    NVNGPUErrorTrace *first = gpu_trace_take(42, 9, 0, @"main-mid");
    for (unsigned i = 0; i < GPU_TRACE_PIPELINES + 7; i++) gpu_trace_pipeline([NSString stringWithFormat:@"pipeline=r%u", i]);
    NVNGPUErrorTrace *second = gpu_trace_take(42, 9, 1, @"main-final");
    CHECK(first->sequence != second->sequence); // Same frame/fence, distinct submissions.
    CHECK(first->pipelines.count == 1 && [first->pipelines[0] containsString:@"meshA"]);
    CHECK(second->binds == GPU_TRACE_PIPELINES + 7);
    CHECK(second->pipelines.count == GPU_TRACE_PIPELINES);
    CHECK([second->pipelines[0] isEqualToString:@"pipeline=r7"]);
    CHECK([second->pipelines.lastObject isEqualToString:@"pipeline=r102"]);
    CHECK(gpu_trace_take(43, 10, 0, @"main-final")->pipelines.count == 0);
    // A label with the names a game's pipelines have (nvn_mtl.m cs_new_, the mesh pipelines' label)
    #define CODE "786d8a765ae71125a4b8a662321367f426704b5f493036058c8af4ee770595d9"
    gpu_trace_pipeline(@"pipeline=c2df59daf004c90430811bd688236cc16e5eed62b-tg512 cs=" CODE "-b7530f698e76_b");
    NVNGPUErrorTrace *named = gpu_trace_take(44, 11, 0, @"main-final");
    // Simulate late, out-of-order feedback after the next frame has begun.
    gpu_error_report(nested, second, 1, 2, @"second context");
    gpu_error_report(err(MTL4CommandQueueErrorDomain, 3), first, 0, 0, @"first context");
    gpu_error_report(err(MTL4CommandQueueErrorDomain, 3), named, 0, 0, nil);
    gpu_compile_error(err(@"compiler", 1), @"pipeline=mcompile task=taskB mesh=meshB fs=fsB");
    gpu_compile_error(err(@"compiler", 1), @"pipeline=m2df59daf004c90430811bd688236cc16e5eed62b task=none mesh=" CODE "-b7530f698e76_b");
    gpu_compile_error(err(@"compiler", 1), nil);   // a pipeline without a label is still reported
    NSString *text = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:nil];
    CHECK([text containsString:@"frame=42 fence=9 chunk=0 role=main-mid"]);
    CHECK([text containsString:@"frame=42 fence=9 chunk=1 role=main-final"]);
    CHECK([text containsString:@"omitted=7"]);
    CHECK([text containsString:@"pipeline=m0123 task=taskA mesh=meshA fs=fsA"]);
    CHECK([text containsString:@"[gpu-compile-error] pipeline=pipeline=mcompile"]);
    CHECK([text containsString:MTL4CommandQueueErrorDomain]);
    // 16 digits of each name: enough to find the shader, and what is left of the report when it is sent (test_gpu_error.py)
    CHECK([text containsString:@"  bind[0] pipeline=c2df59daf004c904-tg512 cs=786d8a765ae71125-b7530f698e76_b\n"]);
    CHECK([text containsString:@"pipeline=pipeline=m2df59daf004c9043 task=none mesh=786d8a765ae71125-b7530f698e76_b domain=compiler"]);
    CHECK([text containsString:@"[gpu-compile-error] pipeline=(null) domain=compiler"]);
    // Error storms remain bounded; the first failure is never overwritten.
    for (unsigned i = 0; i < 100; i++) gpu_error_report(nested, second, 1, 2, @"storm");
    text = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:nil];
    CHECK([text componentsSeparatedByString:@"[gpu-error]"].count == 9);
    CHECK([text containsString:@"first context"]);
    printf("gpu-error: %u checks passed\n", checks);
    return 0;
} }
