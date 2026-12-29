/* Adapted from pinned D2R Mobile host/hle_thread.c, MIT.
 * Game-specific diagnostics and optional timing accounting removed.
 * Core affinity is virtual bookkeeping; Darwin schedules pthreads. */
// Horizon 内核的线程与同步 SVC，原生实现：每个客体线程 = 一个宿主 pthread，跑在 SDK 给的客体栈上。
// SDK 的 nn::os 原样运行，只把它下面的「内核」换成宿主：
//   线程   0x08 CreateThread 0x09 StartThread 0x0A ExitThread 0x0B SleepThread 0x0C/0x0D 优先级 0x0E/0x0F 核掩码
//          0x10 GetCurrentProcessorNumber 0x25 GetThreadId 0x19 CancelSynchronization
//   锁     0x1A ArbitrateLock 0x1B ArbitrateUnlock（标签字 = 持有者句柄 | 0x40000000 有等待者）
//   条件   0x1C WaitProcessWideKeyAtomic 0x1D SignalProcessWideKey
//   地址   0x34 WaitForAddress 0x35 SignalToAddress
//   事件   0x45 CreateEvent 0x11 SignalEvent 0x12 ClearEvent 0x17 ResetSignal 0x18 WaitSynchronization 0x16 CloseHandle
// 语义按公开 Horizon 内核行为（Atmosphère mesosphère 的 KConditionVariable / KAddressArbiter / KSynchronization）。
// 所有等待挂在一把全局锁 G 上，每线程一个条件变量；先求正确，性能后量。
// Thread and synchronization SVCs of the Horizon kernel, implemented natively: each guest thread = one host pthread, running on the guest stack given by the SDK.
// The SDK's nn::os runs as is; only the "kernel" underneath it is replaced by the host:
//   Threads    0x08 CreateThread 0x09 StartThread 0x0A ExitThread 0x0B SleepThread 0x0C/0x0D priority 0x0E/0x0F core mask
//              0x10 GetCurrentProcessorNumber 0x25 GetThreadId 0x19 CancelSynchronization
//   Locks      0x1A ArbitrateLock 0x1B ArbitrateUnlock (tag word = owner handle | 0x40000000 has waiters)
//   Condition  0x1C WaitProcessWideKeyAtomic 0x1D SignalProcessWideKey
//   Address    0x34 WaitForAddress 0x35 SignalToAddress
//   Events     0x45 CreateEvent 0x11 SignalEvent 0x12 ClearEvent 0x17 ResetSignal 0x18 WaitSynchronization 0x16 CloseHandle
// Semantics follow the public Horizon kernel behavior (KConditionVariable / KAddressArbiter / KSynchronization of Atmosphère mesosphère).
// All waits hang on one global lock G, with one condition variable per thread; correctness first, performance to be measured later.
#include "thread_compat.h"
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include "dm_wait_stats.h"
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#include "dm_wait_stats.h"
#include "thread_cpu.h"   /* flag thread_cpu: every thread's CPU over a span */
#endif
#endif
#endif
#endif
#include "ipc.h"
#include <errno.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
#include <stdatomic.h>
/* Temporary stutter diagnostics: off unless PLA_TRIAGE=1, so a normal run logs nothing extra. */
static int triage_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("PLA_TRIAGE"); v = e && *e && *e != '0'; } return v; }
#endif
#endif
#include <sched.h>
#include <signal.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#include <stdatomic.h>
#include <sys/ucontext.h>
#endif
#endif
#endif
#endif
#include <sys/mman.h>
#include <time.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV)
#include <unistd.h>
#endif
#endif
#include <mach/mach.h>
#include <pthread/qos.h>
#include <dlfcn.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <TargetConditionals.h>
#elif defined(GAME_LM3) || defined(GAME_ORI)
#include <unistd.h>
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#include <TargetConditionals.h>
#include <Availability.h>
#if (defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 140400) || \
    (defined(__IPHONE_OS_VERSION_MIN_REQUIRED) && __IPHONE_OS_VERSION_MIN_REQUIRED >= 170400) || \
    (defined(__TV_OS_VERSION_MIN_REQUIRED) && __TV_OS_VERSION_MIN_REQUIRED >= 170400) || \
    (defined(__WATCH_OS_VERSION_MIN_REQUIRED) && __WATCH_OS_VERSION_MIN_REQUIRED >= 100400)
#include <os/os_sync_wait_on_address.h>
#define SCHED_OPT_SUPPORTED 1
#endif
#endif
#endif
#endif
#endif

#define R_TIMEOUT     0xEA01u   // 内核模块 1，描述 117 | Kernel module 1, description 117
#define R_CANCELLED   0xEC01u   // 118
#define R_BAD_HANDLE  0xE401u   // 114
#define R_BAD_STATE   0xFA01u   // 125
#define R_OUT_OF_RES  0xCE01u   // 103
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
#define R_BAD_CORE    0xE201u   // 113 InvalidCoreId
#define R_BAD_COMBO   0xE801u   // 116 InvalidCombination
/* Core ids as Horizon reads them (Atmosphere svc::CreateThread / SetThreadCoreMask, KThread::SetCoreMask): -1 = no ideal
   core (DontCare), -2 = the process's ideal core with only that core in the mask (UseProcessValue), -3 = keep the ideal
   core (NoUpdate). A new thread's mask is its ideal core alone; the kernel starts the main thread the same way on the
   process's default core (main.npdm META +0xf: core 0 for Breath of the Wild, cores 0-2 allowed). botw.md: with mask 0x7
   for core -2 (and for the main thread), threads the Switch keeps on core 0 with the main thread ran beside it on cores 1-2. */
#define PROCESS_IDEAL_CORE 0
#define PROCESS_CORE_MASK  7u
#endif
#elif defined(GAME_LM3) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#elif defined(GAME_ORI)
#define R_BAD_ENUM    0xF001u   // 120
#define R_BUSY        0xF401u   // 122
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#define R_BAD_CORE    0xE201u   // 113 InvalidCoreId
#define R_BAD_COMBO   0xE801u   // 116 InvalidCombination
/* Core ids as Horizon reads them (Atmosphere svc::CreateThread / SetThreadCoreMask, KThread::SetCoreMask): -1 = no ideal
   core (DontCare), -2 = the process's ideal core with only that core in the mask (UseProcessValue), -3 = keep the ideal
   core (NoUpdate). A new thread's mask is its ideal core alone; the kernel starts the main thread the same way on the
   process's default core (main.npdm META +0xf: core 0 for Breath of the Wild, cores 0-2 allowed). botw.md: with mask 0x7
   for core -2 (and for the main thread), threads the Switch keeps on core 0 with the main thread ran beside it on cores 1-2. */
#define PROCESS_IDEAL_CORE 0
#define PROCESS_CORE_MASK  7u
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#ifdef GAME_BOTW
#define R_BAD_CORE    0xE201u   // 113 InvalidCoreId
#define R_BAD_COMBO   0xE801u   // 116 InvalidCombination
/* Core ids as Horizon reads them (Atmosphere svc::CreateThread / SetThreadCoreMask, KThread::SetCoreMask): -1 = no ideal
   core (DontCare), -2 = the process's ideal core with only that core in the mask (UseProcessValue), -3 = keep the ideal
   core (NoUpdate). A new thread's mask is its ideal core alone; the kernel starts the main thread the same way on the
   process's default core (main.npdm META +0xf: core 0 for Breath of the Wild, cores 0-2 allowed). botw.md: with mask 0x7
   for core -2 (and for the main thread), threads the Switch keeps on core 0 with the main thread ran beside it on cores 1-2. */
#define PROCESS_IDEAL_CORE 0
#define PROCESS_CORE_MASK  7u
#endif
#endif
#endif
#endif
#endif
#define WAITERS_BIT   0x40000000u
#define H_CUR_THREAD  0xFFFF8000u

enum { O_FREE, O_THREAD, O_EVENT_R, O_EVENT_W, O_SESSION, O_TMEM };   // O_SESSION / O_TMEM: IPC objects owned by ipc.c
typedef struct event { int signaled; int refs; } event_t;
typedef struct thr {
    uint32_t handle; uint64_t id;
    uint64_t entry, arg, stack_top; uint64_t host_context[2]; int prio, core; uint64_t mask;
    uint64_t born_ns, exit_ns; uint32_t born_tick, exit_tick;   // 建立 / 退出的时刻与当时的游戏拍（现场导出用：作业工人是不是在卡住前退的） | Time of creation / exit and the game tick at that time (for the state dump: did the job worker exit before the stall)
    int started, exited, cancel;
    pthread_t pt; pthread_cond_t cv;
    // 当前等待：kind 0=无 1=锁 2=条件 3=地址 4=同步对象
    // Current wait: kind 0=none 1=lock 2=condition 3=address 4=synchronization object
    int wkind, woke; uint64_t waddr, wkey; uint32_t wtag; int64_t wres;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV)
    uint64_t wait_ns;          // when the current wait began (condition watchdog)
#endif
#endif
    uint64_t wseq;             // 登记等待的先后序号：同优先级先到先醒（与 Horizon 内核 KThread 等待树同序） | Sequence number of wait registration: at equal priority first come, first woken (same order as the Horizon kernel's KThread wait tree)
    struct thr *next;          // 等待链 | Wait chain
    struct thr *all;           // 全部线程链（现场导出用） | All-threads chain (for the state dump)
    int last_svc; uint64_t last_lr, last_fp;
    int closed;                // 句柄已关：与 exited 同时成立才释放对象（Horizon：线程对象随最后一个引用消失） | Handle closed: the object is freed only when this holds together with exited (Horizon: the thread object goes away with the last reference)
    uint64_t nsvc;             // SVC 次数（现场导出用） | SVC count (for the state dump)
    mach_port_t mport;         // 宿主线程端口（取 CPU 时间） | Host thread port (to get CPU time)
#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    uint32_t qos;
    int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    int preempt;               // a higher-priority thread waits for this thread's core
#elif defined(GAME_LM3) || defined(GAME_ORI)
    uint32_t qos;
    int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    int preempt;               // a higher-priority thread waits for this thread's core
    uint64_t preempt_ns; int kicked;   // when preempt was set; a preemption signal is pending (core_watch)
    uint64_t cwait_ns;         // when this thread started waiting for a core (anti-starvation)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    uint32_t qos;
    int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    int preempt;               // a higher-priority thread waits for this thread's core
#elif defined(GAME_PLA)
    uint32_t qos; uint64_t wake_ns; uint64_t wait_ns; uint64_t lock_acq, lock_addr, lock_owner;
    int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    int preempt;               // a higher-priority thread waits for this thread's core
#else
    uint32_t qos;
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    int preempt;               // a higher-priority thread waits for this thread's core
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    _Atomic int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    _Atomic int preempt;               // a higher-priority thread waits for this thread's core
    _Atomic int kicked;
    uint64_t preempt_ns, cwait_ns;
#else
    int cur_core;              // virtual core held while running guest code, -1 while blocked / not started
    int preempt;               // a higher-priority thread waits for this thread's core
#endif
#endif
#endif
#endif
    uint64_t cseq, core_since; struct thr *cnext;
    uint32_t wh[4]; int nwh;   // handles of the current WaitSynchronization (state dump)
    int last_hle;              // 1 + wrapper index of the last host call made while "hletrace" was on (state dump)
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    uint64_t yrun_ns, yrun_svc;   // the current run of yields: when it started, and nsvc at its last yield (yield_backoff_ns)
    uint64_t core_wait_ns, core_held_ns, core_nwait, core_stats_since;   // time in core_take waiting for a virtual core, time holding one, waits (core_table)
    uint64_t core_held_prev, core_wait_prev, core_nwait_prev, cpu_prev_ns;   // the same, and the host thread's CPU time, at the last table
    volatile uintptr_t *hle_slot;   // TOTK: this thread's host-stack TSD slot (0 while it runs a host function), read by core waiters (totk_kick)
    volatile uint16_t *tlr16;       // TOTK: its ThreadLocalRegion (+0x100 disable_count, +0x102 interrupt_flag)
    uint64_t ap_sig_ns;             // TOTK: when a core waiter last signalled it
#ifdef GAME_BOTW
    uint64_t cwait_ns;            // when it last queued for a virtual core (starvation rule, core_beats)
    uint64_t protect_until;       // given a core by the starvation rule: no priority preemption before this
    int cqueued;                  // in g_core_wait: queued by core_take, or by wake_queue the moment it was woken
#endif
#elif defined(GAME_LM3) || defined(GAME_UNICORN)
    uint64_t yrun_ns, yrun_svc;   // the current run of yields: when it started, and nsvc at its last yield (yield_backoff_ns)
#elif defined(GAME_ORI)
    uint64_t yrun_ns, yrun_svc;   // the current run of yields: when it started, and nsvc at its last yield (yield_backoff_ns)
    /* SetThreadActivity: pause requested; where the thread stopped (PARK_*); the gate registers of the SVC it is in
       (NULL in guest code), with the guest pc after the svc; its Darwin TSD base (guest x18 and TLS slots) */
    _Atomic int pause; int parked; uint64_t *_Atomic svc_regs; uint64_t svc_pc; uintptr_t tp;
    struct guest_ctx { uint64_t x[29], fp, lr, sp, pc; uint32_t pstate, pad; __uint128_t v[32]; uint32_t fpcr, fpsr; uint64_t tpidr; } ctx;   // svc::ThreadContext, filled when parked in guest code
#elif defined(GAME_TOMODACHI)
#else
    uint64_t yrun_ns, yrun_svc;   // the current run of yields: when it started, and nsvc at its last yield (yield_backoff_ns)
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    uint64_t cwait_ns;            // when it last queued for a virtual core (starvation rule, core_beats)
    uint64_t protect_until;       // given a core by the starvation rule: no priority preemption before this
    int cqueued;                  // in g_core_wait: queued by core_take, or by wake_queue the moment it was woken
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
    uint64_t core_wait_ns, core_held_ns, core_nwait, core_stats_since;   // time in core_take waiting for a virtual core, time holding one, waits (core_table)
    uint64_t core_held_prev, core_wait_prev, core_nwait_prev, cpu_prev_ns;   // the same, and the host thread's CPU time, at the last table
    volatile uintptr_t *hle_slot;   // this thread's host-stack TSD slot (0 while it runs a host function), read by core waiters (totk_kick, BotW's core_kick)
    volatile uint16_t *tlr16;       // TOTK: its ThreadLocalRegion (+0x100 disable_count, +0x102 interrupt_flag)
    uint64_t ap_sig_ns;             // TOTK: when a core waiter last signalled it; BotW: when the signal not yet handled was sent (0 once handled)
    int cqueued;                    // in g_core_wait: queued by core_take, wake_queue, or wait-to-core morphing
    uint32_t park_seq;              // odd = parked via os_sync_wait_on_address, even = ready (accessed atomically)
    int park_mode;                  // 0 = condvar/awake, 1 = block_and_unlock, 2 = core_take/morphed, 3 = WaitSynchronization
    int wake_refs;                  // lifetime guard for out-of-lock os_sync_wake_by_address_any (accessed atomically)
    int heap_owned;                 // 1 for CreateThread / svc_thread_main_init heap thr_t (0 for static test thr_t)
    uint32_t yrun_cnt;              // consecutive yields in the current run
    struct thr *wprev;              // doubly-linked g_wait for O(1) wait_unlink
    struct thr *bprev, *bnext;      // doubly-linked g_wbucket[b] for O(1) pick / lock_handoff
    int wbucket_p1;                 // 0 = not in a wait bucket, else bucket index + 1
#ifdef GAME_BOTW
    uint64_t cwait_ns;            // when it last queued for a virtual core (starvation rule, core_beats)
    uint64_t protect_until;       // given a core by the starvation rule: no priority preemption before this
#endif
#endif
#endif
#endif
#endif
} thr_t;
#if defined(GAME_ORI)
_Static_assert(sizeof(struct guest_ctx) == 0x320, "svc::ThreadContext layout");
#endif
static thr_t *g_all;

static pthread_mutex_t G = PTHREAD_MUTEX_INITIALIZER;
static int g_guest_start_blocked;
static pthread_cond_t g_guest_start_cv = PTHREAD_COND_INITIALIZER;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#define MAX_H 4096
#else
#if defined(GAME_PLA)
#define MAX_H 16384   /* PLA rebuilds its audio sink on every engine suspend/resume cycle and binds two notification events per open; 4096 filled in about four minutes of menu silence */
#else
#define MAX_H 4096
#endif
#endif
static struct { int type; void *obj; } g_h[MAX_H];
static pthread_key_t g_keythr;
static uint64_t g_next_id = 0x51;
static thr_t *g_wait;          // 全部在等的线程（锁 / 条件 / 地址 / 同步） | All waiting threads (lock / condition / address / synchronization)

#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
/* Handles as Horizon encodes them (Atmosphere KHandleTable): the slot in bits 0-14 and, in bits 15-29, a linear id that
   changes at every allocation, so a handle stays invalid after it is closed even when its slot is reused. Plain slot
   numbers (0x1000 + slot) let a stale handle -- a signal to or a wait on an event the game had already closed, a thread
   handle kept after the thread exited -- reach whatever object took the slot next (botw.md: Breath of the Wild reused
   thread handle 0x1029 within a minute). Bit 30 stays clear: mutex tags use it as the waiters bit. */
static uint16_t g_hlin[MAX_H];
static uint16_t g_next_lin = 1;
static uint32_t g_main_handle;
static uint32_t h_new(int type, void *obj) {     // caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) {
        uint16_t lin = g_next_lin++; if (g_next_lin > 0x7fff) g_next_lin = 1;
        g_h[i].type = type; g_h[i].obj = obj; g_hlin[i] = lin;
        return ((uint32_t)lin << 15) | (uint32_t)i;
    }
    die("句柄表满");
}
static uint64_t g_stale_handles;
static unsigned h_index(uint32_t h) {            // slot of a live handle, 0 when the value names none
    unsigned i = h & 0x7fff, lin = (h >> 15) & 0x7fff;
    if ((h >> 30) || i == 0 || i >= MAX_H || !g_h[i].type) return 0;
    if (g_hlin[i] != lin) {   // a closed handle whose slot now holds another object: the old encoding handed that object over
        if (g_stale_handles++ < 40) { thr_t *me = g_keythr ? pthread_getspecific(g_keythr) : NULL;
            fprintf(stderr, "[threads] stale handle %#x used by thread %#x: its slot now holds handle %#x (type %d)\n", h, me ? me->handle : 0, ((uint32_t)g_hlin[i] << 15) | i, g_h[i].type); }
        return 0;
    }
    return i;
}
#else
static uint32_t h_new(int type, void *obj) {     // 调用方持 G | Caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) { g_h[i].type = type; g_h[i].obj = obj; return 0x1000 + i; }
    die("句柄表满");
}
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
static uint32_t h_new(int type, void *obj) {     // 调用方持 G | Caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) { g_h[i].type = type; g_h[i].obj = obj; return 0x1000 + i; }
    die("句柄表满");
}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
static uint32_t h_new(int type, void *obj) {     // 调用方持 G | Caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) { g_h[i].type = type; g_h[i].obj = obj; return 0x1000 + i; }
    die("句柄表满");
}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Handles as Horizon encodes them (Atmosphere KHandleTable): the slot in bits 0-14 and, in bits 15-29, a linear id that
   changes at every allocation, so a handle stays invalid after it is closed even when its slot is reused. Plain slot
   numbers (0x1000 + slot) let a stale handle -- a signal to or a wait on an event the game had already closed, a thread
   handle kept after the thread exited -- reach whatever object took the slot next (botw.md: Breath of the Wild reused
   thread handle 0x1029 within a minute). Bit 30 stays clear: mutex tags use it as the waiters bit. */
static uint16_t g_hlin[MAX_H];
static uint16_t g_next_lin = 1;
static uint32_t g_main_handle;
static uint32_t h_new(int type, void *obj) {     // caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) {
        uint16_t lin = g_next_lin++; if (g_next_lin > 0x7fff) g_next_lin = 1;
        g_h[i].type = type; g_h[i].obj = obj; g_hlin[i] = lin;
        return ((uint32_t)lin << 15) | (uint32_t)i;
    }
    die("句柄表满");
}
static uint64_t g_stale_handles;
static unsigned h_index(uint32_t h) {            // slot of a live handle, 0 when the value names none
    unsigned i = h & 0x7fff, lin = (h >> 15) & 0x7fff;
    if ((h >> 30) || i == 0 || i >= MAX_H || !g_h[i].type) return 0;
    if (g_hlin[i] != lin) {   // a closed handle whose slot now holds another object: the old encoding handed that object over
        if (g_stale_handles++ < 40) { thr_t *me = g_keythr ? pthread_getspecific(g_keythr) : NULL;
            fprintf(stderr, "[threads] stale handle %#x used by thread %#x: its slot now holds handle %#x (type %d)\n", h, me ? me->handle : 0, ((uint32_t)g_hlin[i] << 15) | i, g_h[i].type); }
        return 0;
    }
    return i;
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
static uint32_t h_new(int type, void *obj) {     // 调用方持 G | Caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) { g_h[i].type = type; g_h[i].obj = obj; return 0x1000 + i; }
    die("句柄表满");
}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static uint32_t h_new(int type, void *obj) {     // 调用方持 G | Caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) { g_h[i].type = type; g_h[i].obj = obj; return 0x1000 + i; }
    die("句柄表满");
}
#else
#ifdef GAME_BOTW
/* Handles as Horizon encodes them (Atmosphere KHandleTable): the slot in bits 0-14 and, in bits 15-29, a linear id that
   changes at every allocation, so a handle stays invalid after it is closed even when its slot is reused. Plain slot
   numbers (0x1000 + slot) let a stale handle -- a signal to or a wait on an event the game had already closed, a thread
   handle kept after the thread exited -- reach whatever object took the slot next (botw.md: Breath of the Wild reused
   thread handle 0x1029 within a minute). Bit 30 stays clear: mutex tags use it as the waiters bit. */
static uint16_t g_hlin[MAX_H];
static uint16_t g_next_lin = 1;
static uint32_t g_main_handle;
static uint32_t h_new(int type, void *obj) {     // caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) {
        uint16_t lin = g_next_lin++; if (g_next_lin > 0x7fff) g_next_lin = 1;
        g_h[i].type = type; g_h[i].obj = obj; g_hlin[i] = lin;
        return ((uint32_t)lin << 15) | (uint32_t)i;
    }
    die("句柄表满");
}
static uint64_t g_stale_handles;
static unsigned h_index(uint32_t h) {            // slot of a live handle, 0 when the value names none
    unsigned i = h & 0x7fff, lin = (h >> 15) & 0x7fff;
    if ((h >> 30) || i == 0 || i >= MAX_H || !g_h[i].type) return 0;
    if (g_hlin[i] != lin) {   // a closed handle whose slot now holds another object: the old encoding handed that object over
        if (g_stale_handles++ < 40) { thr_t *me = g_keythr ? pthread_getspecific(g_keythr) : NULL;
            fprintf(stderr, "[threads] stale handle %#x used by thread %#x: its slot now holds handle %#x (type %d)\n", h, me ? me->handle : 0, ((uint32_t)g_hlin[i] << 15) | i, g_h[i].type); }
        return 0;
    }
    return i;
}
#else
static uint32_t h_new(int type, void *obj) {     // 调用方持 G | Caller holds G
    for (int i = 1; i < MAX_H; i++) if (!g_h[i].type) { g_h[i].type = type; g_h[i].obj = obj; return 0x1000 + i; }
    die("句柄表满");
}
#endif
#endif
#endif
#endif
#endif
static void *h_peek(uint32_t h, int type) {      // 只查不报 | Lookup only, no report
    if (h == H_CUR_THREAD && type == O_THREAD) return (g_keythr ? pthread_getspecific(g_keythr) : NULL);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
    unsigned i = h_index(h);
#else
    unsigned i = h - 0x1000;
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    unsigned i = h - 0x1000;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    unsigned i = h - 0x1000;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    unsigned i = h_index(h);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    unsigned i = h - 0x1000;
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    unsigned i = h - 0x1000;
#else
#ifdef GAME_BOTW
    unsigned i = h_index(h);
#else
    unsigned i = h - 0x1000;
#endif
#endif
#endif
#endif
#endif
    if (i == 0 || i >= MAX_H || g_h[i].type != type) return NULL;
    return g_h[i].obj;
}
static void *h_get(uint32_t h, int type) {       // 查不到即报（句柄错是真错误） | Reports if not found (a wrong handle is a real error)
    void *o = h_peek(h, type);
    if (!o) LOG("句柄无效 %#x（要类型 %d）", h, type);
    return o;
}
static thr_t *cur(void) {
    thr_t *t = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
    if (!t) die("非客体线程调用了线程 SVC");
    return t;
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#include "acnh_thread_diag.h"   /* Animal Crossing: ACNH_STACKCB=1 core-event diagnostics; no-ops otherwise */
#endif
#endif
#endif
#endif

// ---------- 等待原语（持 G 调用）----------
// ---------- Wait primitives (called holding G) ----------
#ifdef SCHED_OPT_SUPPORTED
#define WAIT_BUCKETS 64
static thr_t *g_wbucket[WAIT_BUCKETS];
static int g_lock_waiters;
static inline unsigned wait_hash(uint64_t a) { return (unsigned)((a >> 2) ^ (a >> 8) ^ (a >> 15)) & (WAIT_BUCKETS - 1); }
static void wait_bucket_link(thr_t *t, int kind) {   // holding G
    if (kind >= 1 && kind <= 3) {
        unsigned h = wait_hash(kind == 2 ? t->wkey : t->waddr);
        t->bprev = NULL; t->bnext = g_wbucket[h];
        if (g_wbucket[h]) g_wbucket[h]->bprev = t;
        g_wbucket[h] = t;
        t->wbucket_p1 = (int)h + 1;
    }
    if (kind == 1) g_lock_waiters++;
}
static void wait_bucket_unlink(thr_t *t) {   // holding G
    if (t->wbucket_p1) {
        unsigned h = (unsigned)(t->wbucket_p1 - 1);
        if (t->bprev) t->bprev->bnext = t->bnext; else g_wbucket[h] = t->bnext;
        if (t->bnext) t->bnext->bprev = t->bprev;
        t->bprev = t->bnext = NULL; t->wbucket_p1 = 0;
    }
    if (t->wkind == 1) g_lock_waiters--;
}
static uint64_t g_wseq;
static void wait_link(thr_t *t, int kind) {   // holding G
    t->wkind = kind; t->woke = 0; t->wseq = ++g_wseq;
    t->wprev = NULL; t->next = g_wait;
    if (g_wait) g_wait->wprev = t;
    g_wait = t;
    wait_bucket_link(t, kind);
}
static void wait_unlink(thr_t *t) {   // holding G
    wait_bucket_unlink(t);
    if (t->wprev) t->wprev->next = t->next;
    else if (g_wait == t) g_wait = t->next;
    if (t->next) t->next->wprev = t->wprev;
    t->wprev = t->next = NULL;
}
static thr_t *pick(int kind, uint64_t a) {
    thr_t *b = NULL;
    for (thr_t *t = g_wbucket[wait_hash(a)]; t; t = t->bnext) {
        if (t->wkind != kind || (kind == 2 ? t->wkey : t->waddr) != a) continue;
        if (!b || t->prio < b->prio || (t->prio == b->prio && t->wseq < b->wseq)) b = t;
    }
    return b;
}

/* Out-of-lock futex wake + wait-to-core morphing (TOTK_SCHED_OPT=0 reverts to legacy pthread_cond path for A/B). */
static _Atomic int g_sched_opt = -1;
static int sched_opt_on(void) {
    int v = atomic_load_explicit(&g_sched_opt, memory_order_relaxed);
    if (v < 0) {
        const char *e = getenv("TOTK_SCHED_OPT");
        v = !(e && !strcmp(e, "0"));
        if (!v) fprintf(stderr, "[threads] TOTK_SCHED_OPT=0: legacy condvar/lock scheduler path (A/B)\n");
        int unset = -1;
        atomic_compare_exchange_strong(&g_sched_opt, &unset, v);
        v = atomic_load_explicit(&g_sched_opt, memory_order_relaxed);
    }
    return v;
}
enum { WAKE_BATCH_CAP = 64 };
typedef struct { thr_t *t[WAKE_BATCH_CAP]; int n; } wake_batch_t;
static __thread wake_batch_t *g_wb_cur;
static void thr_release_ref(thr_t *t) {
    if (__atomic_sub_fetch(&t->wake_refs, 1, __ATOMIC_ACQ_REL) == 0 && t->heap_owned) {
        pthread_cond_destroy(&t->cv);
        free(t);
    }
}
static void wake_addr_one(thr_t *t) {
    int last_err = 0;
    for (int attempt = 0; attempt < 64; attempt++) {
        errno = 0;
        int rc = os_sync_wake_by_address_any(&t->park_seq, sizeof(uint32_t), OS_SYNC_WAKE_BY_ADDRESS_NONE);
        if (rc >= 0 || errno == ENOENT) return;
        last_err = errno;
        if (last_err == EINTR || last_err == EAGAIN) {
            if (attempt >= 8) sched_yield();
            continue;
        }
        die("os_sync_wake_by_address_any failed (errno=%d)", last_err);
    }
    die("os_sync_wake_by_address_any exhausted retries (errno=%d)", last_err);
}
static void wb_flush(wake_batch_t *wb) {
    for (int i = 0; i < wb->n; i++) {
        thr_t *t = wb->t[i];
        wake_addr_one(t);
        thr_release_ref(t);
    }
    wb->n = 0;
}
/* Flush any buffered out-of-lock futex wakes before entering a blocking pthread_cond_wait or
   dropping G for diagnostics, so no woken thread can ever stay trapped in wb across a sleep. Holding G. */
static void wb_flush_in_lock(void) {
    wake_batch_t *wb = g_wb_cur;
    if (!wb || !wb->n) return;
    wb_flush(wb);
}
static inline void sched_unpark(thr_t *t) {   // holding G; caller cleared t->park_mode = 0
    __atomic_fetch_add(&t->park_seq, 1, __ATOMIC_RELEASE);   // odd -> even
    wake_batch_t *wb = g_wb_cur;
    if (wb && wb->n < WAKE_BATCH_CAP) {
        __atomic_fetch_add(&t->wake_refs, 1, __ATOMIC_RELAXED);
        wb->t[wb->n++] = t;
    } else {
        wake_addr_one(t);
    }
}
static int park_wait(thr_t *t, uint32_t seq, int64_t timeout_ns) {
    if (timeout_ns < 0) {
        while (__atomic_load_n(&t->park_seq, __ATOMIC_ACQUIRE) == seq) {
            errno = 0;
            int rc = os_sync_wait_on_address(&t->park_seq, seq, sizeof(uint32_t), OS_SYNC_WAIT_ON_ADDRESS_NONE);
            if (rc < 0 && errno != EINTR && errno != EFAULT && errno != ENOMEM) {
                int err = errno;
                static _Atomic uint64_t inf_errs;
                if (atomic_fetch_add_explicit(&inf_errs, 1, memory_order_relaxed) < 8)
                    LOG("os_sync_wait_on_address failed (errno=%d)", err);
                return err ? err : EIO;
            }
        }
        return 0;
    }
    /* Finite wait in bounded chunks (<= 1 hour per syscall): preserves finite semantics up to INT64_MAX
       without deadline overflow and without turning large finite waits into infinite waits. */
    const uint64_t MAX_CHUNK = 3600000000000ULL;
    uint64_t remaining = (uint64_t)timeout_ns;
    while (__atomic_load_n(&t->park_seq, __ATOMIC_ACQUIRE) == seq) {
        if (remaining == 0) return ETIMEDOUT;
        uint64_t chunk = remaining > MAX_CHUNK ? MAX_CHUNK : remaining;
        uint64_t t0 = now_ns();
        errno = 0;
        int rc = os_sync_wait_on_address_with_timeout(&t->park_seq, seq, sizeof(uint32_t),
                                                      OS_SYNC_WAIT_ON_ADDRESS_NONE,
                                                      OS_CLOCK_MACH_ABSOLUTE_TIME, chunk);
        if (rc >= 0) {
            if (__atomic_load_n(&t->park_seq, __ATOMIC_ACQUIRE) != seq) return 0;
            uint64_t dt = now_ns() - t0;
            remaining = dt >= remaining ? 0 : remaining - dt;
            continue;
        }
        int err = errno;
        if (err == ETIMEDOUT) {
            uint64_t dt = now_ns() - t0;
            if (dt < chunk) dt = chunk;
            remaining = dt >= remaining ? 0 : remaining - dt;
            if (remaining == 0) return ETIMEDOUT;
            continue;
        }
        if (err == EINTR || err == EFAULT || err == ENOMEM) {
            uint64_t dt = now_ns() - t0;
            remaining = dt >= remaining ? 0 : remaining - dt;
            continue;
        }
        static _Atomic uint64_t to_errs;
        if (atomic_fetch_add_explicit(&to_errs, 1, memory_order_relaxed) < 8)
            LOG("os_sync_wait_on_address_with_timeout failed (errno=%d)", err);
        return err ? err : EIO;
    }
    return 0;
}
#else
static void wait_unlink(thr_t *t) {
    for (thr_t **p = &g_wait; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
    t->next = NULL;
}
// 按内核顺序挑等待者：优先级数值小者优先，同优先级先登记者优先（持 G）。kind 1 按锁地址、2 按条件键、3 按地址匹配
// Pick a waiter in kernel order: numerically lower priority first, at equal priority the earlier registered first (holding G). kind 1 matches by lock address, 2 by condition key, 3 by address
static uint64_t g_wseq;
static thr_t *pick(int kind, uint64_t a) {
    thr_t *b = NULL;
    for (thr_t *t = g_wait; t; t = t->next) {
        if (t->wkind != kind || (kind == 2 ? t->wkey : t->waddr) != a) continue;
        if (!b || t->prio < b->prio || (t->prio == b->prio && t->wseq < b->wseq)) b = t;
    }
    return b;
}
#endif
#if defined(GAME_MVDK)
#ifdef GAME_BOTW
static void wake_queue(thr_t *t);   /* below, with the virtual cores */
#endif
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv);
#ifdef GAME_BOTW
    wake_queue(t);
#endif
}
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv); }
#elif defined(GAME_WONDER)
#ifdef GAME_BOTW
static void wake_queue(thr_t *t);   /* below, with the virtual cores */
#endif
/* TOTK_TIMELINE (diagnostics, off by default): guest waits, wakes and core waits in the gfx timeline (totk_timeline.c,
   whose definitions replace these weak ones; the thread probes and tests link threads.c without it). */
__attribute__((weak)) int totk_tl_on(void) { return 0; }
__attribute__((weak)) void totk_tl(int kind, uint64_t a, uint64_t b) { (void)kind; (void)a; (void)b; }
enum { TLK_GW_IN = 19, TLK_GW_OUT, TLK_GWAKE, TLK_CW_IN, TLK_CW_OUT };   /* totk_timeline.h TL_GW_IN ... */
static int tl_on(void) { return totk_tl_on(); }
static void wake(thr_t *t, int64_t res) {
    if (tl_on()) { uint64_t id = 0; pthread_threadid_np(t->pt, &id); totk_tl(TLK_GWAKE, id, (uint64_t)t->wkind); }
    wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv);
#ifdef GAME_BOTW
    wake_queue(t);
#endif
}
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv); }
#elif defined(GAME_PLA)
static _Atomic uint64_t g_main_sig_lat_ns, g_main_sig_key;
static _Atomic uint64_t g_all_lat_ns, g_all_lat_n, g_all_lat_max;
static _Atomic uint64_t g_main_sig_from, g_main_sig_svc, g_main_sig_selfsvc;   // 唤醒主线程的 signaler：句柄 / 它当时的 last_svc / 主线程自己的 last_svc | who signals the main thread: handle / its last_svc then / the main thread's own last_svc   // 主线程从开始等到真正被 signal 的间隔（卡顿定位） | main thread: interval from starting to wait to really being signalled (stutter triage)
static thr_t *me_or_null(void);
static void wake(thr_t *t, int64_t res) { uint64_t w0 = now_ns(); wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; t->wake_ns = w0;
    if (t->handle == 0x1001 && t->wait_ns) { atomic_fetch_add(&g_main_sig_lat_ns, w0 - t->wait_ns); atomic_store(&g_main_sig_key, t->wkey);
        thr_t *sg = me_or_null(); if (sg) { atomic_store(&g_main_sig_from, sg->handle); atomic_store(&g_main_sig_svc, sg->last_svc); }
        atomic_store(&g_main_sig_selfsvc, t->last_svc); }
    pthread_cond_signal(&t->cv); }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static void wake_queue(thr_t *t);   /* below, with the virtual cores */
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv);
    wake_queue(t);
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv); }
#elif defined(GAME_DREAD)
static void core_reserve_for(thr_t *w);
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv); core_reserve_for(t); }
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static void wake(thr_t *t, int64_t res) { wait_unlink(t); t->wkind = 0; t->woke = 1; t->wres = res; pthread_cond_signal(&t->cv); }
#else
#ifdef GAME_BOTW
static void wake_queue(thr_t *t);   /* below, with the virtual cores */
#endif
#ifdef SCHED_OPT_SUPPORTED
static void wake_morph_or_signal(thr_t *t);   /* below, with the virtual cores */
#endif
/* TOTK_TIMELINE (diagnostics, off by default): guest waits, wakes and core waits in the gfx timeline (totk_timeline.c,
   whose definitions replace these weak ones; the thread probes and tests link threads.c without it). */
__attribute__((weak)) int totk_tl_on(void) { return 0; }
__attribute__((weak)) void totk_tl(int kind, uint64_t a, uint64_t b) { (void)kind; (void)a; (void)b; }
enum { TLK_GW_IN = 19, TLK_GW_OUT, TLK_GWAKE, TLK_CW_IN, TLK_CW_OUT };   /* totk_timeline.h TL_GW_IN ... */
static int tl_on(void) { return totk_tl_on(); }
static void wake(thr_t *t, int64_t res) {
    if (tl_on()) { uint64_t id = 0; pthread_threadid_np(t->pt, &id); totk_tl(TLK_GWAKE, id, (uint64_t)t->wkind); }
    wait_unlink(t); t->wkind = 0; t->wres = res;
    __atomic_store_n(&t->woke, 1, __ATOMIC_RELEASE);
#ifdef SCHED_OPT_SUPPORTED
    if (t->park_mode == 1) {
        wake_morph_or_signal(t);
    } else if (t->park_mode == 3) {
        t->park_mode = 0;
        sched_unpark(t);
#ifdef GAME_BOTW
        wake_queue(t);
#endif
    } else {
        pthread_cond_signal(&t->cv);
#ifdef GAME_BOTW
        wake_queue(t);
#endif
    }
#else
    pthread_cond_signal(&t->cv);
#ifdef GAME_BOTW
    wake_queue(t);
#endif
#endif
}
#endif
#endif
#endif
#endif
// 挂起直到被唤醒或超时（ns<0 无限、0 立即超时）；返回 wres 或 R_TIMEOUT
// Suspend until woken or timed out (ns<0 infinite, 0 immediate timeout); returns wres or R_TIMEOUT
static int64_t block_inner(thr_t *t, int kind, int64_t ns);
// ---------- Virtual cores ----------
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
// Horizon runs at most one thread per core, and TOTK keys per-core data (allocators, job queues) by
#else
#if defined(GAME_PSV)
// Horizon runs at most one thread per core, and the earlier port keys per-core data (allocators, job queues) by
#else
// Horizon runs at most one thread per core, and TOTK keys per-core data (allocators, job queues) by
#endif
#endif
// GetCurrentCoreNumber without locks. Guest threads therefore hold one of the three application cores while they
// run guest code; a core is given up only where Horizon would switch threads (waits, sleep, yield, exit, blocking
// host services) and handed to the best waiting thread (lowest priority value, then first come). A thread that a
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
// higher-priority waiter wants to preempt gives its core up at its next SVC. TOTK_FREE_CORES=1 disables this.
#define NCORE 3
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
// higher-priority waiter wants to preempt gives its core up at its next SVC. TOTK_FREE_CORES=1 disables this.
#define NCORE 3
#elif defined(GAME_PSV)
// higher-priority waiter wants to preempt gives its core up at its next SVC. PSV_FREE_CORES=1 disables this.
#define NCORE 3
#else
// higher-priority waiter wants to preempt gives its core up at its next SVC. TOTK_FREE_CORES=1 disables this.
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#define NCORE 3
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#define NCORE 3
#else
/* The application's cores: three on the Switch, six on the Switch 2 (Donkey Kong Bananza puts threads on core 5 by
   number). services.c GetInfo 0 (CoreMask) answers the same set. */
#ifdef GAME_NS2
#define NCORE 6
#else
#define NCORE 3
#endif
#define ALL_CORES ((1ull << NCORE) - 1)   /* 7 on the Switch, 0x3f on the Switch 2 */
#endif
#endif
#endif
#endif
#if defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER) || defined(GAME_XC3) || defined(GAME_XCX)
#else
/* CreateThread's core (w5): -3 to -1, or an application core, 0 to NCORE - 1. The games' own main.npdm allow cores 0-2
   on the Switch and 0-5 on the Switch 2 (kernel capability ThreadInfo: Tears of the Kingdom 1.4.3 0-2; its NS2 Edition,
   Donkey Kong Bananza, Pokopia and Ocarina of Time 0-5; read 2026-12-11). Until then every build refused cores 3-5,
   the Switch 2's too (the check came from the Switch 1 port); Fire Emblem's copy had it right (1b18f424). */
static int create_core_ok(int core) { return core >= -3 && core < NCORE; }
#endif
static thr_t *g_core_owner[NCORE];
static thr_t *g_core_wait;
/* A yield takes G only when a thread waits for a core (2026-12-11). Horizon's yield hands the core to a waiting thread of
   equal or higher priority and, with none waiting, does nothing; the game's workers poll with runs of yields (Tears of
   the Kingdom NS2: 12 workers, its main thread's first leaf function was __psynch_mutexwait), and every yield took G, the
   lock of every core hand-over, wait and wake. The look is racy, as the spin waits' (g_core_wait changes only under G): a
   waiter queued just after it is seen at the next yield, as one queued just after the lock was let go always was.
   TOTK_YIELD_LOCK=1 takes G at every yield again, to compare ("flag yield_lock 1" where the scheduler takes flags). */
static int g_yield_lock = -1;
static int yield_takes_lock(void) {
    int every = __atomic_load_n(&g_yield_lock, __ATOMIC_RELAXED);
    if (every < 0) {
        const char *e = getenv("TOTK_YIELD_LOCK");
        every = e && !strcmp(e, "1");
        if (every) fprintf(stderr, "[threads] TOTK_YIELD_LOCK=1: a yield takes the scheduler lock every time\n");
        __atomic_store_n(&g_yield_lock, every, __ATOMIC_RELAXED);
    }
    return every || __atomic_load_n(&g_core_wait, __ATOMIC_RELAXED) != NULL;
}
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */

#endif
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static uint64_t g_core_wait_all_ns, g_core_wait_all_n;   // all guest threads' waits in core_take (holding G; dm_core_wait_stats)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_DREAD)
/* Horizon preempts at wake time: a thread woken while a lower-priority thread holds its core runs before that thread
   returns to guest code. The host marks the holder (it gives the core up at its next SVC exit or entry) and reserves
   the core for the woken thread, so no thread of lower priority takes it before the woken one arrives. Metroid Dread's
   movie player hands work to a higher-priority worker on its own core and relies on it running first. */
static thr_t *g_core_reserved[NCORE];
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
static uint64_t g_core_wait_all_ns, g_core_wait_all_n;   // all guest threads' waits in core_take (holding G; dm_core_wait_stats)
#endif
#endif
#endif
#endif
static int g_cores_on = -1;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
static int cores_enabled(void) { if (g_cores_on < 0) g_cores_on = getenv("TOTK_FREE_CORES") ? 0 : 1; return g_cores_on; }
#else
#if defined(GAME_PSV)
static int cores_enabled(void) { if (g_cores_on < 0) g_cores_on = getenv("PSV_FREE_CORES") ? 0 : 1; return g_cores_on; }
#elif defined(GAME_PLA)
static int cores_enabled(void) { if (g_cores_on < 0) g_cores_on = getenv("TOTK_VIRTUAL_CORES") ? 1 : 0; return g_cores_on; }
/* Default changed 2026-11-04 (stutter fix, PLA): with the virtual cores on, the game's task graph stalls in 60 ms
   frames - the main thread waits ~24 times a frame for task condition variables, each ~2.5 ms, while the three
   virtual cores hand off between ten-odd guest threads (measured: 62.1 ms/frame; host scheduling instead 16.7 ms).
   The Mac has more cores than the Switch and nothing in this title keys data by core number without a lock in a
   way that the host scheduler breaks, so the host scheduler is the default; TOTK_VIRTUAL_CORES=1 brings the
   emulation back (kept for titles that do rely on per-core state). */
#else
static int cores_enabled(void) { if (g_cores_on < 0) g_cores_on = getenv("TOTK_FREE_CORES") ? 0 : 1; return g_cores_on; }
#endif
#endif
static int core_allowed(const thr_t *t, int c) { return (int)((t->mask >> c) & 1); }
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
/* Priority inheritance (Breath of the Wild, botw.md): a thread that owns a guest mutex runs, for the virtual cores, at
   the priority of the best thread blocked on that mutex, as Horizon raises a mutex owner. The owner is read from the
   mutex word, so it follows hand-offs. TOTK_PI_STEP=<n> (diagnostics) makes it n steps better than that waiter, and
   TOTK_STARVE=1 turns on the starvation rule below: both were tried against a hang at the Shrine of Resurrection
   (2026-10-19: the main thread, priority 44, blocked on a mutex handed to worker 0x1026, priority 45, which only runs on
   core 1, while worker 0x1009, 44, spun on core 1 waiting for the main thread), which came from the game's spin locks
   reading stale state on Apple cores (game_patches_botw.c, exclusive loads with acquire); with that fixed the game runs
   on Horizon's rules (session hz1). Holding G. */
static int g_pi_step = -1;      /* default 0: Horizon's inheritance */
static int g_starve_on = -1;    /* default off: Horizon has no starvation rule */
static void sched_knobs(void) {
    if (g_pi_step < 0) { const char *e = getenv("TOTK_PI_STEP"); g_pi_step = e ? atoi(e) : 0; }
    if (g_starve_on < 0) { const char *e = getenv("TOTK_STARVE"); g_starve_on = e && *e && strcmp(e, "0"); }
}
static int eff_prio(const thr_t *o) {
    sched_knobs();
    int p = o->prio;
    for (const thr_t *w = g_wait; w; w = w->next)
        if (w->wkind == 1 && w->waddr && (__atomic_load_n((const uint32_t *)(uintptr_t)w->waddr, __ATOMIC_RELAXED) & ~WAITERS_BIT) == o->handle && w->prio - g_pi_step < p) p = w->prio - g_pi_step;
    return p;
}
/* Starvation (TOTK_STARVE=1, diagnostics): a thread that waited STARVE_NS for a core whose owner held it STARVE_NS may
   take it, and then keeps it for at least PROTECT_NS. Horizon has no such rule (only priority 59 rotates), and a lower
   priority thread taking a core breaks per-core data the game keys by core (botw.md B3). Logged when it fires. */
#define STARVE_NS 100000000ull
#define PROTECT_NS 2000000ull
static uint64_t g_starve_grants;
static int starved(const thr_t *w, uint64_t now) { sched_knobs(); return g_starve_on && w->cwait_ns && now - w->cwait_ns >= STARVE_NS; }
#else
/* Horizon's priority inheritance for Tears of the Kingdom, as BotW's eff_prio above: a thread that owns a guest mutex
   counts, for the virtual cores, at the priority of the best thread blocked on that mutex (the owner is read from the
   mutex word, so it follows hand-offs). Used only with the asynchronous preemption (TOTK_ASYNC_PREEMPT, below): without
   it that preemption stopped the game at its first "Continue" (a better thread took the core from the low-priority
   owner of a mutex it then waited for). With the preemption off the scheduling is exactly as before. Holding G. */
static int eff_prio(const thr_t *o) {
    int p = o->prio;
    for (const thr_t *w = g_wait; w; w = w->next)
        if (w->wkind == 1 && w->waddr && (__atomic_load_n((const uint32_t *)(uintptr_t)w->waddr, __ATOMIC_RELAXED) & ~WAITERS_BIT) == o->handle && w->prio < p) p = w->prio;
    return p;
}
static int totk_ap_on(void);
#endif
/* Complete waits at the grant, including BotW threads queued by wake_queue before core_take.
   Holding G; core_since is already sampled by the scheduler, so disabled collection adds no clocks. */
static void core_wait_complete(thr_t *t, uint64_t granted_ns) {
    if (!t->core_stats_since) return;
    uint64_t elapsed = granted_ns - t->core_stats_since;
    t->core_stats_since = 0;
    t->core_wait_ns += elapsed; t->core_nwait++; g_core_wait_all_ns += elapsed; g_core_wait_all_n++;
}
#elif defined(GAME_LM3) || defined(GAME_ORI)
/* Anti-starvation (Luigi's Mansion 3): a thread that has waited CORE_STARVE_NS for a core gets the next free one before
   higher-priority waiters, and core_watch preempts an owner for it. Horizon has no such rule, but the guest's busier-than-
   hardware threads kept a priority-45 job worker off its only core while the main thread waited for its job. */
#define CORE_STARVE_NS 30000000
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Priority inheritance (Breath of the Wild, botw.md): a thread that owns a guest mutex runs, for the virtual cores, at
   the priority of the best thread blocked on that mutex, as Horizon raises a mutex owner. The owner is read from the
   mutex word, so it follows hand-offs. TOTK_PI_STEP=<n> (diagnostics) makes it n steps better than that waiter, and
   TOTK_STARVE=1 turns on the starvation rule below: both were tried against a hang at the Shrine of Resurrection
   (2026-10-19: the main thread, priority 44, blocked on a mutex handed to worker 0x1026, priority 45, which only runs on
   core 1, while worker 0x1009, 44, spun on core 1 waiting for the main thread), which came from the game's spin locks
   reading stale state on Apple cores (game_patches_botw.c, exclusive loads with acquire); with that fixed the game runs
   on Horizon's rules (session hz1). Holding G. */
static int g_pi_step = -1;      /* default 0: Horizon's inheritance */
static int g_starve_on = -1;    /* default off: Horizon has no starvation rule */
static void sched_knobs(void) {
    if (g_pi_step < 0) { const char *e = getenv("TOTK_PI_STEP"); g_pi_step = e ? atoi(e) : 0; }
    if (g_starve_on < 0) { const char *e = getenv("TOTK_STARVE"); g_starve_on = e && *e && strcmp(e, "0"); }
}
static int eff_prio(const thr_t *o) {
    sched_knobs();
    int p = o->prio;
    for (const thr_t *w = g_wait; w; w = w->next)
        if (w->wkind == 1 && w->waddr && (__atomic_load_n((const uint32_t *)(uintptr_t)w->waddr, __ATOMIC_RELAXED) & ~WAITERS_BIT) == o->handle && w->prio - g_pi_step < p) p = w->prio - g_pi_step;
    return p;
}
/* Starvation (TOTK_STARVE=1, diagnostics): a thread that waited STARVE_NS for a core whose owner held it STARVE_NS may
   take it, and then keeps it for at least PROTECT_NS. Horizon has no such rule (only priority 59 rotates), and a lower
   priority thread taking a core breaks per-core data the game keys by core (botw.md B3). Logged when it fires. */
#define STARVE_NS 100000000ull
#define PROTECT_NS 2000000ull
static uint64_t g_starve_grants;
static int starved(const thr_t *w, uint64_t now) { sched_knobs(); return g_starve_on && w->cwait_ns && now - w->cwait_ns >= STARVE_NS; }
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_DREAD)
static int core_held_back(int c, const thr_t *t) {   // holding G: core c is reserved for a thread of higher priority than t
    const thr_t *r = g_core_reserved[c]; return r && r != t && r->prio < t->prio;
}
static void core_grant(int c);
/* t has a core now: its other reservations go, and a reserved core left free goes to the best waiter (holding G) */
static void core_unreserve(const thr_t *t) {
    for (int c = 0; c < NCORE; c++) if (g_core_reserved[c] == t) { g_core_reserved[c] = NULL; if (!g_core_owner[c]) core_grant(c); }
}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* Adapted from the MIT LM3 port (#218, 714e4f3): bounded starvation and guest-only signal preemption.
   Anti-starvation (Odyssey): a thread that has waited CORE_STARVE_NS for a core gets the next free one before
   higher-priority waiters, and core_watch preempts an owner for it. Horizon has no such rule, but the guest's busier-than-
   hardware threads kept a priority-45 job worker off its only core while the main thread waited for its job. */
#define CORE_STARVE_NS 30000000
#else
static thr_t *me_or_null(void);
static int eff_prio(const thr_t *o);
/* Packed minimum effective waiter priority per virtual core (byte c = best eff_prio(w) allowed on core c, 127 = none).
   Lets SleepThread(0) yields skip G when the only core waiters have worse effective priority or disjoint masks. */
static uint64_t g_core_wait_prio = 0x7f7f7f7f7f7f7f7full;
static void core_wait_prio_refresh(void) {   // holding G
    uint8_t best[8] = {127, 127, 127, 127, 127, 127, 127, 127};
    for (const thr_t *w = g_core_wait; w; w = w->cnext) {
        int ep = eff_prio(w);
        uint8_t p = (uint8_t)(ep < 0 ? 0 : ep > 126 ? 126 : ep);
        uint64_t m = w->mask & ALL_CORES;
        while (m) {
            int c = __builtin_ctzll(m);
            if (p < best[c]) best[c] = p;
            m &= m - 1;
        }
    }
    uint64_t packed = 0;
    for (int c = 0; c < NCORE; c++) packed |= (uint64_t)best[c] << (c * 8);
    __atomic_store_n(&g_core_wait_prio, packed, __ATOMIC_RELEASE);
}
#ifdef SCHED_OPT_SUPPORTED
static inline int yield_waiter_eligible(const thr_t *me) {
    if (__atomic_load_n(&g_yield_lock, __ATOMIC_RELAXED) == 1) return 1;
    if (!me) return 0;
    int c = __atomic_load_n(&me->cur_core, __ATOMIC_RELAXED);
    if (c < 0 || c >= NCORE) return 0;
    uint64_t packed = __atomic_load_n(&g_core_wait_prio, __ATOMIC_RELAXED);
    return (int)((packed >> (c * 8)) & 0xffu) <= __atomic_load_n(&me->prio, __ATOMIC_RELAXED);
}
#endif
static void core_enqueue(thr_t *t) {   // holding G
    if (t->cqueued) return;
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1;
    core_wait_prio_refresh();
}
static void core_unqueue(thr_t *t) {   // holding G: out of the core wait queue, if it is in it
    if (!t->cqueued) return;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) if (*p == t) { *p = t->cnext; break; }
    t->cnext = NULL; t->cqueued = 0;
    core_wait_prio_refresh();
}
#ifdef SCHED_OPT_SUPPORTED
/* Remove a thread from g_core_wait and clear its core-wait bookkeeping before it re-enters a guest wait
   (e.g. BotW WaitSynchronization >4-handle spurious wake followed by 1->0 toggle into legacy block). Holding G. */
static inline void core_cancel_wait(thr_t *t) {
    if (!t->cqueued) return;
    core_unqueue(t);
#ifdef GAME_BOTW
    t->cwait_ns = 0;
#endif
    t->core_stats_since = 0;
}
#endif
#ifdef GAME_BOTW
/* Priority inheritance (Breath of the Wild, botw.md): a thread that owns a guest mutex runs, for the virtual cores, at
   the priority of the best thread blocked on that mutex, as Horizon raises a mutex owner. The owner is read from the
   mutex word, so it follows hand-offs. TOTK_PI_STEP=<n> (diagnostics) makes it n steps better than that waiter, and
   TOTK_STARVE=1 turns on the starvation rule below: both were tried against a hang at the Shrine of Resurrection
   (2026-10-19: the main thread, priority 44, blocked on a mutex handed to worker 0x1026, priority 45, which only runs on
   core 1, while worker 0x1009, 44, spun on core 1 waiting for the main thread), which came from the game's spin locks
   reading stale state on Apple cores (game_patches_botw.c, exclusive loads with acquire); with that fixed the game runs
   on Horizon's rules (session hz1). Holding G. */
static int g_pi_step = -1;      /* default 0: Horizon's inheritance */
static int g_starve_on = -1;    /* default off: Horizon has no starvation rule */
static void sched_knobs(void) {
    if (g_pi_step < 0) { const char *e = getenv("TOTK_PI_STEP"); g_pi_step = e ? atoi(e) : 0; }
    if (g_starve_on < 0) { const char *e = getenv("TOTK_STARVE"); g_starve_on = e && *e && strcmp(e, "0"); }
}
static int eff_prio(const thr_t *o) {
    sched_knobs();
    int p = o->prio;
#ifdef SCHED_OPT_SUPPORTED
    if (!g_lock_waiters) return p;
#endif
    for (const thr_t *w = g_wait; w; w = w->next)
        if (w->wkind == 1 && w->waddr && (__atomic_load_n((const uint32_t *)(uintptr_t)w->waddr, __ATOMIC_RELAXED) & ~WAITERS_BIT) == o->handle && w->prio - g_pi_step < p) p = w->prio - g_pi_step;
    return p;
}
/* Starvation (TOTK_STARVE=1, diagnostics): a thread that waited STARVE_NS for a core whose owner held it STARVE_NS may
   take it, and then keeps it for at least PROTECT_NS. Horizon has no such rule (only priority 59 rotates), and a lower
   priority thread taking a core breaks per-core data the game keys by core (botw.md B3). Logged when it fires. */
#define STARVE_NS 100000000ull
#define PROTECT_NS 2000000ull
static uint64_t g_starve_grants;
static int starved(const thr_t *w, uint64_t now) { sched_knobs(); return g_starve_on && w->cwait_ns && now - w->cwait_ns >= STARVE_NS; }
#else
/* Horizon's priority inheritance for Tears of the Kingdom, as BotW's eff_prio above: a thread that owns a guest mutex
   counts, for the virtual cores, at the priority of the best thread blocked on that mutex (the owner is read from the
   mutex word, so it follows hand-offs). Used only with the asynchronous preemption (TOTK_ASYNC_PREEMPT, below): without
   it that preemption stopped the game at its first "Continue" (a better thread took the core from the low-priority
   owner of a mutex it then waited for). With the preemption off the scheduling is exactly as before. Holding G. */
static int eff_prio(const thr_t *o) {
    int p = o->prio;
#ifdef SCHED_OPT_SUPPORTED
    if (!g_lock_waiters) return p;
#endif
    for (const thr_t *w = g_wait; w; w = w->next)
        if (w->wkind == 1 && w->waddr && (__atomic_load_n((const uint32_t *)(uintptr_t)w->waddr, __ATOMIC_RELAXED) & ~WAITERS_BIT) == o->handle && w->prio < p) p = w->prio;
    return p;
}
static int totk_ap_on(void);
#endif
/* Complete waits at the grant, including BotW threads queued by wake_queue before core_take.
   Holding G; core_since is already sampled by the scheduler, so disabled collection adds no clocks. */
static void core_wait_complete(thr_t *t, uint64_t granted_ns) {
    if (!t->core_stats_since) return;
    uint64_t elapsed = granted_ns - t->core_stats_since;
    t->core_stats_since = 0;
    t->core_wait_ns += elapsed; t->core_nwait++; g_core_wait_all_ns += elapsed; g_core_wait_all_n++;
}
/* Horizon moves a thread to an idle core it may run on when the core it holds has another thread ready to run there
   (KScheduler's migration of suggested threads to idle cores, Atmosphere kern_k_scheduler.cpp). Here a virtual core is
   only an entitlement, so moving its owner is bookkeeping: the owner keeps running, holding the free core instead, and
   the waiter gets the one it may use. Without it a thread allowed on one core only waited behind a better thread that
   kept that core while others stood idle: Pokemon Pokopia's 0x1009 (priority 44, core 1) behind 0x1023 (priority 30,
   cores 1-2) with cores 2-5 free, and the frame loop stopped (2026-11-03, at a different frame each run). Holding G. */
static uint64_t g_core_migrations;
static int core_migrate_on(void) {
    static int on = -1;
    int v = __atomic_load_n(&on, __ATOMIC_RELAXED);
    if (__builtin_expect(v < 0, 0)) {
        const char *e = getenv("TOTK_CORE_MIGRATE");
        v = !(e && !strcmp(e, "0"));
        __atomic_store_n(&on, v, __ATOMIC_RELAXED);
    }
    return v;
}
static int core_migrate(thr_t *w) {
    if (!core_migrate_on()) return 0;
    for (int c = 0; c < NCORE; c++) {
        thr_t *o = g_core_owner[c];
        if (!o || o == w || !core_allowed(w, c)) continue;
        for (int f = 0; f < NCORE; f++) {
            if (f == c || g_core_owner[f] || !core_allowed(o, f)) continue;
            __atomic_store_n(&o->cur_core, f, __ATOMIC_RELEASE); g_core_owner[f] = o;
            core_unqueue(w);
#ifdef GAME_BOTW
            w->cwait_ns = 0;
#endif
            __atomic_store_n(&w->cur_core, c, __ATOMIC_RELEASE); w->core_since = now_ns(); core_wait_complete(w, w->core_since); g_core_owner[c] = w;
#ifdef SCHED_OPT_SUPPORTED
            if (w->park_mode == 2) { w->park_mode = 0; sched_unpark(w); }
            else if (w != me_or_null()) pthread_cond_signal(&w->cv);
#else
            if (w != me_or_null()) pthread_cond_signal(&w->cv);
#endif
            if (g_core_migrations++ < 8) fprintf(stderr, "[threads] thread %#x moved from core %d to idle core %d for thread %#x (priority %d, mask %#llx)\n",
                                                  o->handle, c, f, w->handle, w->prio, (unsigned long long)w->mask);
            return 1;
        }
    }
    return 0;
}
#endif
#endif
#endif
#endif
static void core_grant(int c) {   // holding G: give free core c to the best waiter
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    thr_t *b = NULL, **bp = NULL;
#ifdef GAME_BOTW
    uint64_t now = now_ns(); int bpri = 0, bst = 0;   // starved waiters first, then by effective priority, then first come
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) {
        if (!core_allowed(*p, c)) continue;
        int st = starved(*p, now), pr = eff_prio(*p);
        if (!b || st > bst || (st == bst && (pr < bpri || (pr == bpri && (*p)->cseq < b->cseq)))) { b = *p; bp = p; bpri = pr; bst = st; }
    }
    if (b && bst) { b->protect_until = now + PROTECT_NS; if (g_starve_grants++ < 20) fprintf(stderr, "[threads] core %d to thread %#x (priority %d) after %.1f ms waiting: starvation rule\n", c, b->handle, b->prio, (now - b->cwait_ns) / 1e6); }
    if (b) b->cqueued = 0;
#else
    if (totk_ap_on()) {   // by effective priority (inheritance), then first come
        int bpri = 0;
        for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) {
            if (!core_allowed(*p, c)) continue;
            int pr = eff_prio(*p);
            if (!b || pr < bpri || (pr == bpri && (*p)->cseq < b->cseq)) { b = *p; bp = p; bpri = pr; }
        }
    } else
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
#endif
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); core_wait_complete(b, b->core_since); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#elif defined(GAME_LM3) || defined(GAME_ORI)
    thr_t *b = NULL, **bp = NULL; uint64_t now = now_ns();
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && now - (*p)->cwait_ns > CORE_STARVE_NS && (!b || (*p)->cwait_ns < b->cwait_ns)) { b = *p; bp = p; }
    if (!b) for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    thr_t *b = NULL, **bp = NULL;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    thr_t *b = NULL, **bp = NULL;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    thr_t *b = NULL, **bp = NULL;
    uint64_t now = now_ns(); int bpri = 0, bst = 0;   // starved waiters first, then by effective priority, then first come
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) {
        if (!core_allowed(*p, c)) continue;
        int st = starved(*p, now), pr = eff_prio(*p);
        if (!b || st > bst || (st == bst && (pr < bpri || (pr == bpri && (*p)->cseq < b->cseq)))) { b = *p; bp = p; bpri = pr; bst = st; }
    }
    if (b && bst) { b->protect_until = now + PROTECT_NS; if (g_starve_grants++ < 20) fprintf(stderr, "[threads] core %d to thread %#x (priority %d) after %.1f ms waiting: starvation rule\n", c, b->handle, b->prio, (now - b->cwait_ns) / 1e6); }
    if (b) b->cqueued = 0;
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
    thr_t *b = NULL, **bp = NULL;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#elif defined(GAME_DREAD)
    thr_t *b = NULL, **bp = NULL;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b || core_held_back(c, b)) return;   // a reserved core waits for its woken thread
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
    core_unreserve(b);
#else
#if defined(GAME_ACNH)
    thr_t *b = NULL, **bp = NULL; uint64_t now = now_ns();
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && now - (*p)->cwait_ns > CORE_STARVE_NS && (!b || (*p)->cwait_ns < b->cwait_ns)) { b = *p; bp = p; }
    char why = b ? 'S' : 'G'; (void)why;   /* ACNH_STACKCB: granted after starving, or by priority */
    if (!b) for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
    ACNH_CORE_EV(b, c, why);
#elif defined(GAME_KIRBY)
    thr_t *b = NULL, **bp = NULL; uint64_t now = now_ns();
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && now - (*p)->cwait_ns > CORE_STARVE_NS && (!b || (*p)->cwait_ns < b->cwait_ns)) { b = *p; bp = p; }
    if (!b) for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
    if (!b) return;
    *bp = b->cnext; b->cnext = NULL; b->cur_core = c; b->core_since = now_ns(); g_core_owner[c] = b; pthread_cond_signal(&b->cv);
#else
    thr_t *b = NULL, **bp = NULL;
#ifdef GAME_BOTW
    uint64_t now = now_ns(); int bpri = 0, bst = 0;   // starved waiters first, then by effective priority, then first come
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) {
        if (!core_allowed(*p, c)) continue;
        int st = starved(*p, now), pr = eff_prio(*p);
        if (!b || st > bst || (st == bst && (pr < bpri || (pr == bpri && (*p)->cseq < b->cseq)))) { b = *p; bp = p; bpri = pr; bst = st; }
    }
    if (b && bst) { b->protect_until = now + PROTECT_NS; if (g_starve_grants++ < 20) fprintf(stderr, "[threads] core %d to thread %#x (priority %d) after %.1f ms waiting: starvation rule\n", c, b->handle, b->prio, (now - b->cwait_ns) / 1e6); }
    if (b) b->cqueued = 0;
#else
    if (totk_ap_on()) {   // by effective priority (inheritance), then first come
        int bpri = 0;
        for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) {
            if (!core_allowed(*p, c)) continue;
            int pr = eff_prio(*p);
            if (!b || pr < bpri || (pr == bpri && (*p)->cseq < b->cseq)) { b = *p; bp = p; bpri = pr; }
        }
    } else
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext)
        if (core_allowed(*p, c) && (!b || (*p)->prio < b->prio || ((*p)->prio == b->prio && (*p)->cseq < b->cseq))) { b = *p; bp = p; }
#endif
    if (!b) { for (thr_t *w = g_core_wait; w; w = w->cnext) if (core_migrate(w)) break; return; }   // no waiter may use c: perhaps an owner may
    *bp = b->cnext; b->cnext = NULL; b->cqueued = 0;
    core_wait_prio_refresh();
#ifdef GAME_BOTW
    b->cwait_ns = 0;
#endif
    __atomic_store_n(&b->cur_core, c, __ATOMIC_RELEASE); b->core_since = now_ns(); core_wait_complete(b, b->core_since); g_core_owner[c] = b;
#ifdef SCHED_OPT_SUPPORTED
    if (b->park_mode == 2) { b->park_mode = 0; sched_unpark(b); }
    else pthread_cond_signal(&b->cv);
#else
    pthread_cond_signal(&b->cv);
#endif
#endif
#endif
#endif
#endif
}
static void core_put(thr_t *t) {   // holding G
    if (t->cur_core < 0) return;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (dm_core_diag_enabled() && t->core_since) t->core_held_ns += now_ns() - t->core_since;   // core_table
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; g_core_owner[c] = NULL; core_grant(c);
#elif defined(GAME_LM3) || defined(GAME_ORI)
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; t->kicked = 0; g_core_owner[c] = NULL; core_grant(c);
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; g_core_owner[c] = NULL; core_grant(c);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; g_core_owner[c] = NULL; core_grant(c);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; g_core_owner[c] = NULL; core_grant(c);
#else
#if defined(GAME_ACNH)
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; t->kicked = 0; g_core_owner[c] = NULL; ACNH_CORE_EV(t, c, 'P'); core_grant(c);
#elif defined(GAME_KIRBY)
    int c = t->cur_core; t->cur_core = -1; t->preempt = 0; t->kicked = 0; g_core_owner[c] = NULL; core_grant(c);
#else
    if (dm_core_diag_enabled() && t->core_since) t->core_held_ns += now_ns() - t->core_since;   // core_table
    int c = t->cur_core; __atomic_store_n(&t->cur_core, -1, __ATOMIC_RELEASE); __atomic_store_n(&t->preempt, 0, __ATOMIC_RELEASE); g_core_owner[c] = NULL; core_grant(c);
#endif
#endif
#endif
#endif
}
#if defined(GAME_MVDK)
#ifdef GAME_BOTW
/* Asynchronous preemption (Breath of the Wild, botw.md). Horizon switches a core to a better thread the moment that thread
   becomes ready, wherever the running one is. BotW's job workers spin on user-mode spinlocks without any SVC, so preempting
   only at SVC entry let spinning workers keep cores that better threads waited for, forever (2026-10-19: workers 0x1009 /
   0x100a at priority 44 spun at main+0x12c0e4c for minutes while threads at 30 / 32 / 43 waited for cores 1 and 2).
   A waiter therefore signals (SIGUSR2) each owner it may preempt, again every millisecond while it waits. The owner gives
   its core up in the handler only when it was interrupted in guest code at the top level: pc in a module's original code
   (not a rewritten window or a gate in the patch area) and its host-stack slot set (not inside a host function, nor in
   guest code that a host function called). It then holds no host lock and is not in libc, so waiting in the handler is
   like a kernel switch. Otherwise it keeps the core until its next SVC or the next signal. Who may preempt is Horizon's
   rule: a strictly better priority, or at priority 59 (Horizon rotates that priority on cores 0-2 every 10 ms) a waiter
   once the owner has held the core 10 ms. TOTK_ASYNC_PREEMPT=0 leaves only the preemption at SVC entry. */
#include <string.h>
#include <sys/ucontext.h>
static int g_async_preempt = -1;
static uint64_t g_preempt_kicks, g_preempt_async;   // signals sent / cores given up in the handler (state dump)
static int core_beats(const thr_t *w, const thr_t *o, uint64_t now) {   // holding G: may waiter w take running o's core?
    if (now < o->protect_until) return 0;
    int wp = eff_prio(w), op = eff_prio(o);
    return wp < op || (wp == op && op == 59 && now - o->core_since >= 10000000ull)
        || (starved(w, now) && now - o->core_since >= STARVE_NS);
}
static int core_should_yield(const thr_t *t) {   // holding G: does a waiter that may run on t's core beat t?
    uint64_t now = now_ns();
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && core_beats(w, t, now)) return 1;
    return 0;
}
static void preempt_signal(int sig, siginfo_t *si, void *context);
static int async_preempt_on(void) {   // holding G
    if (g_async_preempt < 0) {
        const char *e = getenv("TOTK_ASYNC_PREEMPT"); g_async_preempt = !(e && !strcmp(e, "0"));
        if (g_async_preempt) {
            struct sigaction a = {0}; a.sa_sigaction = preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_async_preempt = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores: %s\n", g_async_preempt ? "on" : "off (TOTK_ASYNC_PREEMPT=0)");
    }
    return g_async_preempt;
}
static int core_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t may preempt; returns how many
    int n = 0; uint64_t now = now_ns();
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i) || !core_beats(t, o, now)) continue;
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        if (async_preempt_on() && !pthread_kill(o->pt, SIGUSR2)) g_preempt_kicks++;
    }
    return n;
}
static void core_unqueue(thr_t *t) {   // holding G: out of the core wait queue, if it is in it
    if (!t->cqueued) return;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) if (*p == t) { *p = t->cnext; break; }
    t->cnext = NULL; t->cqueued = 0;
}
/* A woken thread competes for a core from the moment it is woken, as in Horizon, where it is ready at once: Horizon
   switches to it before the SVC that woke it returns when it beats the thread that woke it on that thread's core, and
   interrupts the owner of another core it beats. Here the woken host thread still has to be scheduled and reach
   core_take; until it did, the thread that woke it ran on, and a producer that hands a buffer to a better consumer on
   its own core could change the buffer before the consumer saw it. So it queues here (core_take finds it queued), the
   owners it beats are signalled, and runtime_svc's checkpoint after every SVC lets the waker give its core up.
   Holding G. */
static int g_wake_queue_on = -1;   /* TOTK_WAKE_QUEUE=0: a woken thread queues only when it reaches core_take (old) */
static void wake_queue(thr_t *t) {
    if (g_wake_queue_on < 0) { const char *e = getenv("TOTK_WAKE_QUEUE"); g_wake_queue_on = !(e && !strcmp(e, "0")); fprintf(stderr, "[threads] woken threads compete for a core at once: %s\n", g_wake_queue_on ? "on" : "off (TOTK_WAKE_QUEUE=0)"); }
    if (!g_wake_queue_on || !cores_enabled() || t->cur_core >= 0 || t->cqueued || !t->started || t->exited) return;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) return;   /* a free core: core_take takes it */
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1; t->cwait_ns = now_ns();
    if (dm_wait_stats_enabled()) t->core_stats_since = t->cwait_ns;
    core_kick(t);
}
#endif
void runtime_describe_address(uint64_t a, char *out, size_t n);
#define CORE_DIAG_NS 4000000L
static int core_diag_on(void) { return dm_core_diag_enabled(); }
static int g_core_reports;
/* Enter/return holding G. Snapshot retained Mach ports, then drop G before suspending or formatting:
   an owner may be in host code holding an allocator/dyld lock, or may next need the scheduler lock. */
static void core_wait_report(thr_t *w, uint64_t since) {
    if (g_core_reports++ >= 400) return;
    struct { mach_port_t port; uint32_t handle; int prio; uint64_t mask, held; int svc; } owners[NCORE] = {0};
    uint64_t now = now_ns(), mask = w->mask; uint32_t handle = w->handle; int prio = w->prio;
    for (int i=0;i<NCORE;i++) {
        thr_t *o = g_core_owner[i]; if (!o) continue;
        owners[i].handle=o->handle; owners[i].prio=o->prio; owners[i].mask=o->mask;
        owners[i].held=o->core_since ? now-o->core_since : 0; owners[i].svc=o->last_svc;
        if (o->mport && mach_port_mod_refs(mach_task_self(), o->mport, MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS) owners[i].port=o->mport;
    }
    pthread_mutex_unlock(&G);
    char pc[NCORE][96], lr[NCORE][96];
    for (int i=0;i<NCORE;i++) {
        strcpy(pc[i], "?"); strcpy(lr[i], "?"); mach_port_t port=owners[i].port;
        if (!port) continue;
        arm_thread_state64_t state; mach_msg_type_number_t count=ARM_THREAD_STATE64_COUNT; int ok=0;
        if (thread_suspend(port)==KERN_SUCCESS) {
            ok=thread_get_state(port, ARM_THREAD_STATE64, (thread_state_t)&state, &count)==KERN_SUCCESS;
            thread_resume(port);
        }
        mach_port_deallocate(mach_task_self(), port);
        if (ok) { runtime_describe_address(arm_thread_state64_get_pc(state), pc[i], sizeof pc[i]);
                  runtime_describe_address(arm_thread_state64_get_lr(state), lr[i], sizeof lr[i]); }
    }
    fprintf(stderr, "[core-wait] thread %#x (priority %d, mask %#llx) waited %.1f ms:", handle, prio, (unsigned long long)mask, (now-since)/1e6);
    for (int i=0;i<NCORE;i++) {
        if (!owners[i].handle) { fprintf(stderr, " core %d free;", i); continue; }
        fprintf(stderr, " core %d%s: %#x (priority %d, mask %#llx, held %.1f ms, last svc %#x) at %s <- %s;", i,
            (mask>>i&1) ? "" : " (not in mask)", owners[i].handle, owners[i].prio, (unsigned long long)owners[i].mask,
            owners[i].held/1e6, owners[i].svc, pc[i], lr[i]);
    }
    fputc('\n',stderr);
    pthread_mutex_lock(&G);
}
#ifndef GAME_BOTW
/* Asynchronous preemption for Tears of the Kingdom, as Breath of the Wild has (above, botw.md). Horizon
   gives a core to a strictly better thread the moment that thread is ready; here a better waiter only marked the owner,
   which gave the core up at its next SVC. Of the long core waits (2026-10-23) 58% were a better thread waiting for an
   owner running game code (median 4.5 ms). A waiter now signals (SIGUSR2) each owner it beats, again every millisecond
   while it waits, and the owner gives its core up in the handler only when interrupted in the game's own code at the
   top level (pc in a module's original code, host-stack slot set: no host lock held, not in libc), as in BotW. Who may
   preempt: a strictly better priority. Off by default (preemption at SVC entry only, as before); TOTK_ASYNC_PREEMPT=1 turns it on. */
#include <string.h>
#include <sys/ucontext.h>
extern uint64_t runtime_hle_tsd_off;   // hle_stack.c
int runtime_guest_code_pc(uint64_t pc);   // loader.c
static thr_t *me_or_null(void);
static void core_take(thr_t *t);
static int g_totk_ap = -1;
static uint64_t g_ap_kicks, g_ap_taken, g_ap_refused, g_ap_deferred;   // signals sent / cores given up in the handler / owner outside game code / owner with preemption disabled (SVC 0x36 later)
extern pthread_key_t runtime_keys[8];   // loader.c: [2] holds the game's thread-local region (its tpidrro)
static void totk_preempt_signal(int sig, siginfo_t *si, void *context);
static int totk_ap_on(void) {   // holding G
    if (g_totk_ap < 0) {
        /* On by default on the Mac since 2026-10-25 (user's choice; two short 1.4.3 runs at Lookout Landing: dropped
           refreshes 1.42% -> 0.84%, frame-time p95 15.2 -> 14.3 ms, too short to be conclusive; the author measured
           2.61% -> 0.93%). TOTK_ASYNC_PREEMPT=0 turns it off: the first thing to try when a hang, crash or new stutter
           shows up. Off on iPhone / iPad until it has run there (=1 turns it on). */
        const char *e = getenv("TOTK_ASYNC_PREEMPT");
#if TARGET_OS_IPHONE
        g_totk_ap = e && !strcmp(e, "1");
#else
        g_totk_ap = !(e && !strcmp(e, "0"));
#endif
        if (g_totk_ap) {
            struct sigaction a = {0}; a.sa_sigaction = totk_preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_totk_ap = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores (Horizon's rule): %s\n", g_totk_ap ? "on (TOTK_ASYNC_PREEMPT=0 turns it off)" : "off (TOTK_ASYNC_PREEMPT=1 turns it on)");
    }
    return g_totk_ap;
}
static int totk_should_yield(const thr_t *t) {   // holding G: does a better waiter that may run on t's core wait?
    if (t->cur_core < 0) return 0;
    int op = eff_prio(t);   // an owner that holds a mutex a better thread waits for is not preempted by worse ones
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && eff_prio(w) < op) return 1;
    return 0;
}
/* The owner's state is read before it is signalled (: 35% of 2 million signals reached an owner in a host
   function and changed nothing): in a host function (its host-stack slot is 0) it gives the core up at its next SVC
   anyway, so it is only marked; with preemption disabled (disable_count) the interrupt flag is set for it, as the
   kernel does, and the switch comes at its SVC 0x36. Only an owner in game code is signalled, and the same owner again
   at most every AP_RESIGNAL_NS. The handler still checks both itself (the owner may have moved meanwhile). */
#define AP_RESIGNAL_NS 2000000ull
static uint64_t g_ap_skip_host, g_ap_skip_disabled, g_ap_skip_recent;
static void totk_note_self(thr_t *t) {   // the calling thread, once its slots are set (guest_thread_init): for totk_kick
    if (t->hle_slot || !runtime_hle_tsd_off) return;
    void *tlr = pthread_getspecific(runtime_keys[2]); if (!tlr) return;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    t->tlr16 = tlr; __atomic_store_n(&t->hle_slot, (volatile uintptr_t *)(tp + runtime_hle_tsd_off), __ATOMIC_RELEASE);
}
static int totk_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t beats; returns how many
    int n = 0; uint64_t now = 0;
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i)) continue;
        if (totk_ap_on() ? eff_prio(o) <= eff_prio(t) : o->prio <= t->prio) continue;   // off: the raw priorities, exactly as before
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        if (!totk_ap_on()) continue;
        volatile uintptr_t *slot = __atomic_load_n(&o->hle_slot, __ATOMIC_ACQUIRE);
        if (slot && !*slot) { g_ap_skip_host++; continue; }   // in a host function: marked, it yields at its next SVC
        if (slot && o->tlr16 && o->tlr16[0x100 / 2]) { o->tlr16[0x102 / 2] = 1; g_ap_skip_disabled++; continue; }   // preemption disabled: SVC 0x36 switches
        if (!now) now = now_ns();
        if (o->ap_sig_ns && now - o->ap_sig_ns < AP_RESIGNAL_NS) { g_ap_skip_recent++; continue; }
        if (!pthread_kill(o->pt, SIGUSR2)) { g_ap_kicks++; o->ap_sig_ns = now; }
    }
    return n;
}
static void totk_preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || t->cur_core < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) {
        __atomic_fetch_add(&g_ap_refused, 1, __ATOMIC_RELAXED); return; }   // in a host function: its next SVC gives the core up
    /* Horizon's preemption disable (ThreadLocalRegion +0x100 disable_count, +0x102 interrupt_flag): the SDK's spin locks
       (sdk+0x1277e0 and siblings) set disable_count while they hold or try the lock word, and after clearing it call
       SynchronizePreemptionState (SVC 0x36) when interrupt_flag is set. The kernel does not preempt such a thread; it
       sets interrupt_flag and the switch happens at that SVC. Preempting it anyway made the game stop at its first
       "Continue" (2026-10-24): the lock holder lost its core to a better thread that then spun with wfe on the lock it
       held, on the same core. The TLR is the game's tpidrro, which the loader keeps in runtime_keys[2]. */
    { volatile uint16_t *tlr = *(uint16_t *volatile *)(tp + (uintptr_t)runtime_keys[2] * 8);
      if (tlr && tlr[0x100 / 2]) { tlr[0x102 / 2] = 1; __atomic_fetch_add(&g_ap_deferred, 1, __ATOMIC_RELAXED); return; } }
    int saved = errno;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && totk_should_yield(t)) { core_put(t); core_take(t); g_ap_taken++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    errno = saved;
}
#endif
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    uint64_t w0 = c < 0 && dm_wait_stats_enabled() ? now_ns() : 0;
    if (w0 && !t->core_stats_since) t->core_stats_since = w0;
#ifdef GAME_BOTW
    if (c >= 0) { core_unqueue(t); t->cur_core = c; t->core_since = now_ns(); core_wait_complete(t, t->core_since); g_core_owner[c] = t; return; }
    if (!t->cqueued) { t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1; t->cwait_ns = now_ns(); }
    int reported = 0;
    while (t->cur_core < 0) {   // kicked owners are signalled again every millisecond; otherwise look again every 20 ms (starvation, inheritance)
        struct timespec again = {0, core_kick(t) ? 1000000 : 20000000};
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && t->cur_core < 0 && t->cwait_ns && now_ns() - t->cwait_ns >= STARVE_NS) { if (core_diag_on()) core_wait_report(t, t->cwait_ns); reported = 1; }
    }
    t->cwait_ns = 0;
#else
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    int reported = 0;
    while (t->cur_core < 0) {   // the owners it beats are marked (and, with the asynchronous preemption, signalled again every millisecond)
        int kick = totk_kick(t) && totk_ap_on();
        if (!kick && (reported || !core_diag_on())) { pthread_cond_wait(&t->cv, &G); continue; }
        struct timespec again = {0, kick ? 1000000 : CORE_DIAG_NS};   // TOTK_CORE_DIAG: one look at the owners once a wait gets long
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && core_diag_on() && t->cur_core < 0 && now_ns() - w0 >= CORE_DIAG_NS) { core_wait_report(t, w0); reported = 1; }
    }
#endif
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
#ifdef GAME_BOTW
extern uint64_t runtime_hle_tsd_off;                 // hle_stack.c: host-stack slot, cleared while a host function runs
int runtime_guest_code_pc(uint64_t pc);              // loader.c
static void preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || t->cur_core < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) return;
    int saved = errno;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); g_preempt_async++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    errno = saved;
}
#endif
#elif defined(GAME_LM3)
static void core_watch_start(void);
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    core_watch_start();
    t->cseq = ++g_wseq; t->cwait_ns = now_ns(); t->cnext = g_core_wait; g_core_wait = t;
    /* Higher priority preempts; at equal priority a thread running away from its ideal core gives that core back to a
       waiter whose ideal core it is (Horizon migrates a thread only onto an idle core). Both at the owner's next SVC. */
    for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
        if (core_allowed(t, i) && o && !o->preempt && (o->prio > t->prio || (o->prio == t->prio && o->core != i && t->core == i))) { o->preempt = 1; o->preempt_ns = now_ns(); } }
    if (getenv("LM3_CORE_LOG")) {   /* diagnostic: who holds the cores when a thread waits more than 200 ms for one */
        uint64_t t0 = now_ns(); int said = 0;
        while (t->cur_core < 0) {
            struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl); dl.tv_nsec += 50000000; if (dl.tv_nsec >= 1000000000) { dl.tv_sec++; dl.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&t->cv, &G, &dl);
            if (t->cur_core < 0 && !said && now_ns() - t0 > 200000000) { said = 1;
                fprintf(stderr, "[core] thread %#x prio %d mask %#llx waits for a core:", t->handle, t->prio, (unsigned long long)t->mask);
                for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i]; if (o) fprintf(stderr, " core%d=%#x prio %d mask %#llx held %.0f ms svc %llu last svc %#x lr %#llx;", i, o->handle, o->prio, (unsigned long long)o->mask, (now_ns() - o->core_since) / 1e6, (unsigned long long)o->nsvc, o->last_svc, (unsigned long long)o->last_lr); }
                fputc('\n', stderr); }
        }
        return;
    }
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
/* Preemption of guest code that makes no SVC (Luigi's Mansion 3's job workers spin on a core while higher-priority
   threads, the renderer among them, wait for it). Horizon's scheduler preempts at once; here a watcher interrupts a
   core owner that a higher-priority waiter has been waiting on for 2 ms. The signal handler gives the core up only when
   the thread was interrupted in guest code (inside a loaded module), where it holds no host lock; elsewhere it gives it
   up at its next SVC as before. Guest threads run their handlers on their own signal stack (loader.c). */
#define CORE_PREEMPT_NS 2000000
#define CORE_PREEMPT_SIGNAL SIGUSR2
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
static void core_preempt_handler(int sig, siginfo_t *info, void *ctx) {
    (void)sig; (void)info; int saved = errno;
    thr_t *t = me_or_null(); const char *name; uint64_t off;
    uint64_t pc = ((ucontext_t *)ctx)->uc_mcontext->__ss.__pc;
    if (t && t->cur_core >= 0 && runtime_module_offset(pc, &name, &off)) {
        pthread_mutex_lock(&G); if (t->preempt && t->cur_core >= 0) { t->preempt = 0; core_put(t); core_take(t); } else t->kicked = 0; pthread_mutex_unlock(&G);
    } else if (t) t->kicked = 0;   /* host code: the next SVC checkpoint gives the core up */
    errno = saved;
}
static void *core_watch(void *arg) {
    (void)arg;
    for (;;) {
        struct timespec d = {0, 1000000}; nanosleep(&d, NULL);
        pthread_mutex_lock(&G); uint64_t now = now_ns();
        for (thr_t *w = g_core_wait; w; w = w->cnext) if (now - w->cwait_ns > CORE_STARVE_NS)   /* a starving waiter: preempt an owner of one of its cores */
            for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i]; if (o && core_allowed(w, i) && !o->preempt) { o->preempt = 1; o->preempt_ns = now - CORE_PREEMPT_NS - 1; break; } }
        for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
            if (o && o->preempt && !o->kicked && now - o->preempt_ns > CORE_PREEMPT_NS) { o->kicked = 1; int r = pthread_kill(o->pt, CORE_PREEMPT_SIGNAL);
                static int nk; if (getenv("LM3_CORE_LOG") && nk++ < 20) fprintf(stderr, "[core] kick %#x (prio %d, core %d) -> %d\n", o->handle, o->prio, i, r); } }
        pthread_mutex_unlock(&G);
    }
    return NULL;
}
static void core_watch_init(void) {
    struct sigaction a = {0}; a.sa_sigaction = core_preempt_handler; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART; sigemptyset(&a.sa_mask);
    if (sigaction(CORE_PREEMPT_SIGNAL, &a, NULL)) runtime_fail("core preemption signal");
    pthread_t w; if (pthread_create(&w, NULL, core_watch, NULL)) runtime_fail("core preemption watcher");
    pthread_detach(w);
}
static void core_watch_start(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, core_watch_init); }
#elif defined(GAME_ORI)
static void core_watch_start(void);
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    core_watch_start();
    t->cseq = ++g_wseq; t->cwait_ns = now_ns(); t->cnext = g_core_wait; g_core_wait = t;
    /* Higher priority preempts; at equal priority a thread running away from its ideal core gives that core back to a
       waiter whose ideal core it is (Horizon migrates a thread only onto an idle core). Both at the owner's next SVC. */
    for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
        if (core_allowed(t, i) && o && !o->preempt && (o->prio > t->prio || (o->prio == t->prio && o->core != i && t->core == i))) { o->preempt = 1; o->preempt_ns = now_ns(); } }
    if (getenv("LM3_CORE_LOG")) {   /* diagnostic: who holds the cores when a thread waits more than 200 ms for one */
        uint64_t t0 = now_ns(); int said = 0;
        while (t->cur_core < 0) {
            struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl); dl.tv_nsec += 50000000; if (dl.tv_nsec >= 1000000000) { dl.tv_sec++; dl.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&t->cv, &G, &dl);
            if (t->cur_core < 0 && !said && now_ns() - t0 > 200000000) { said = 1;
                fprintf(stderr, "[core] thread %#x prio %d mask %#llx waits for a core:", t->handle, t->prio, (unsigned long long)t->mask);
                for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i]; if (o) fprintf(stderr, " core%d=%#x prio %d mask %#llx held %.0f ms svc %llu last svc %#x lr %#llx;", i, o->handle, o->prio, (unsigned long long)o->mask, (now_ns() - o->core_since) / 1e6, (unsigned long long)o->nsvc, o->last_svc, (unsigned long long)o->last_lr); }
                fputc('\n', stderr); }
        }
        return;
    }
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
/* Preemption of guest code that makes no SVC (Luigi's Mansion 3's job workers spin on a core while higher-priority
   threads, the renderer among them, wait for it). Horizon's scheduler preempts at once; here a watcher interrupts a
   core owner that a higher-priority waiter has been waiting on for 2 ms. The signal handler gives the core up only when
   the thread was interrupted in guest code (inside a loaded module), where it holds no host lock; elsewhere it gives it
   up at its next SVC as before. Guest threads run their handlers on their own signal stack (loader.c). */
#define CORE_PREEMPT_NS 2000000
#define CORE_PREEMPT_SIGNAL SIGUSR2
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
static void park_in_guest(thr_t *t, ucontext_t *u);
static void core_preempt_handler(int sig, siginfo_t *info, void *ctx) {
    (void)sig; (void)info; int saved = errno;
    thr_t *t = me_or_null(); const char *name; uint64_t off;
    uint64_t pc = ((ucontext_t *)ctx)->uc_mcontext->__ss.__pc;
    if (t && (t->cur_core >= 0 || t->pause) && runtime_module_offset(pc, &name, &off)) {
        pthread_mutex_lock(&G);
        if (t->pause && !t->parked) park_in_guest(t, (ucontext_t *)ctx);
        if (t->preempt && t->cur_core >= 0) { t->preempt = 0; core_put(t); core_take(t); } else t->kicked = 0; pthread_mutex_unlock(&G);
    } else if (t) t->kicked = 0;   /* host code: the next SVC checkpoint gives the core up */
    errno = saved;
}
static void *core_watch(void *arg) {
    (void)arg;
    for (;;) {
        struct timespec d = {0, 1000000}; nanosleep(&d, NULL);
        pthread_mutex_lock(&G); uint64_t now = now_ns();
        for (thr_t *w = g_core_wait; w; w = w->cnext) if (now - w->cwait_ns > CORE_STARVE_NS)   /* a starving waiter: preempt an owner of one of its cores */
            for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i]; if (o && core_allowed(w, i) && !o->preempt) { o->preempt = 1; o->preempt_ns = now - CORE_PREEMPT_NS - 1; break; } }
        for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
            if (o && o->preempt && !o->kicked && now - o->preempt_ns > CORE_PREEMPT_NS) { o->kicked = 1; int r = pthread_kill(o->pt, CORE_PREEMPT_SIGNAL);
                static int nk; if (getenv("LM3_CORE_LOG") && nk++ < 20) fprintf(stderr, "[core] kick %#x (prio %d, core %d) -> %d\n", o->handle, o->prio, i, r); } }
        pthread_mutex_unlock(&G);
    }
    return NULL;
}
static void core_watch_init(void) {
    struct sigaction a = {0}; a.sa_sigaction = core_preempt_handler; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART; sigemptyset(&a.sa_mask);
    if (sigaction(CORE_PREEMPT_SIGNAL, &a, NULL)) runtime_fail("core preemption signal");
    pthread_t w; if (pthread_create(&w, NULL, core_watch, NULL)) runtime_fail("core preemption watcher");
    pthread_detach(w);
}
static void core_watch_start(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, core_watch_init); }
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && g_core_owner[i] && g_core_owner[i]->prio > t->prio) g_core_owner[i]->preempt = 1;
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
#elif defined(GAME_WONDER)
#ifdef GAME_BOTW
/* Asynchronous preemption (Breath of the Wild, botw.md). Horizon switches a core to a better thread the moment that thread
   becomes ready, wherever the running one is. BotW's job workers spin on user-mode spinlocks without any SVC, so preempting
   only at SVC entry let spinning workers keep cores that better threads waited for, forever (2026-10-19: workers 0x1009 /
   0x100a at priority 44 spun at main+0x12c0e4c for minutes while threads at 30 / 32 / 43 waited for cores 1 and 2).
   A waiter therefore signals (SIGUSR2) each owner it may preempt, again every millisecond while it waits. The owner gives
   its core up in the handler only when it was interrupted in guest code at the top level: pc in a module's original code
   (not a rewritten window or a gate in the patch area) and its host-stack slot set (not inside a host function, nor in
   guest code that a host function called). It then holds no host lock and is not in libc, so waiting in the handler is
   like a kernel switch. Otherwise it keeps the core until its next SVC or the next signal. Who may preempt is Horizon's
   rule: a strictly better priority, or at priority 59 (Horizon rotates that priority on cores 0-2 every 10 ms) a waiter
   once the owner has held the core 10 ms. TOTK_ASYNC_PREEMPT=0 leaves only the preemption at SVC entry. */
#include <string.h>
#include <sys/ucontext.h>
static int g_async_preempt = -1;
static uint64_t g_preempt_kicks, g_preempt_async;   // signals sent / cores given up in the handler (state dump)
static int core_beats(const thr_t *w, const thr_t *o, uint64_t now) {   // holding G: may waiter w take running o's core?
    if (now < o->protect_until) return 0;
    int wp = eff_prio(w), op = eff_prio(o);
    return wp < op || (wp == op && op == 59 && now - o->core_since >= 10000000ull)
        || (starved(w, now) && now - o->core_since >= STARVE_NS);
}
static int core_should_yield(const thr_t *t) {   // holding G: does a waiter that may run on t's core beat t?
    uint64_t now = now_ns();
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && core_beats(w, t, now)) return 1;
    return 0;
}
static void preempt_signal(int sig, siginfo_t *si, void *context);
static int async_preempt_on(void) {   // holding G
    if (g_async_preempt < 0) {
        const char *e = getenv("TOTK_ASYNC_PREEMPT"); g_async_preempt = !(e && !strcmp(e, "0"));
        if (g_async_preempt) {
            struct sigaction a = {0}; a.sa_sigaction = preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_async_preempt = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores: %s\n", g_async_preempt ? "on" : "off (TOTK_ASYNC_PREEMPT=0)");
    }
    return g_async_preempt;
}
static int core_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t may preempt; returns how many
    int n = 0; uint64_t now = now_ns();
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i) || !core_beats(t, o, now)) continue;
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        if (async_preempt_on() && !pthread_kill(o->pt, SIGUSR2)) g_preempt_kicks++;
    }
    return n;
}
static void core_unqueue(thr_t *t) {   // holding G: out of the core wait queue, if it is in it
    if (!t->cqueued) return;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) if (*p == t) { *p = t->cnext; break; }
    t->cnext = NULL; t->cqueued = 0;
}
/* A woken thread competes for a core from the moment it is woken, as in Horizon, where it is ready at once: Horizon
   switches to it before the SVC that woke it returns when it beats the thread that woke it on that thread's core, and
   interrupts the owner of another core it beats. Here the woken host thread still has to be scheduled and reach
   core_take; until it did, the thread that woke it ran on, and a producer that hands a buffer to a better consumer on
   its own core could change the buffer before the consumer saw it. So it queues here (core_take finds it queued), the
   owners it beats are signalled, and runtime_svc's checkpoint after every SVC lets the waker give its core up.
   Holding G. */
static int g_wake_queue_on = -1;   /* TOTK_WAKE_QUEUE=0: a woken thread queues only when it reaches core_take (old) */
static void wake_queue(thr_t *t) {
    if (g_wake_queue_on < 0) { const char *e = getenv("TOTK_WAKE_QUEUE"); g_wake_queue_on = !(e && !strcmp(e, "0")); fprintf(stderr, "[threads] woken threads compete for a core at once: %s\n", g_wake_queue_on ? "on" : "off (TOTK_WAKE_QUEUE=0)"); }
    if (!g_wake_queue_on || !cores_enabled() || t->cur_core >= 0 || t->cqueued || !t->started || t->exited) return;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) return;   /* a free core: core_take takes it */
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1; t->cwait_ns = now_ns();
    if (dm_wait_stats_enabled()) t->core_stats_since = t->cwait_ns;
    core_kick(t);
}
#endif
void runtime_describe_address(uint64_t a, char *out, size_t n);
#define CORE_DIAG_NS 4000000L
static int core_diag_on(void) { return dm_core_diag_enabled(); }
static int g_core_reports;
/* Enter/return holding G. Snapshot retained Mach ports, then drop G before suspending or formatting:
   an owner may be in host code holding an allocator/dyld lock, or may next need the scheduler lock. */
static void core_wait_report(thr_t *w, uint64_t since) {
    if (g_core_reports++ >= 400) return;
    struct { mach_port_t port; uint32_t handle; int prio; uint64_t mask, held; int svc; } owners[NCORE] = {0};
    uint64_t now = now_ns(), mask = w->mask; uint32_t handle = w->handle; int prio = w->prio;
    for (int i=0;i<NCORE;i++) {
        thr_t *o = g_core_owner[i]; if (!o) continue;
        owners[i].handle=o->handle; owners[i].prio=o->prio; owners[i].mask=o->mask;
        owners[i].held=o->core_since ? now-o->core_since : 0; owners[i].svc=o->last_svc;
        if (o->mport && mach_port_mod_refs(mach_task_self(), o->mport, MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS) owners[i].port=o->mport;
    }
    pthread_mutex_unlock(&G);
    char pc[NCORE][96], lr[NCORE][96];
    for (int i=0;i<NCORE;i++) {
        strcpy(pc[i], "?"); strcpy(lr[i], "?"); mach_port_t port=owners[i].port;
        if (!port) continue;
        arm_thread_state64_t state; mach_msg_type_number_t count=ARM_THREAD_STATE64_COUNT; int ok=0;
        if (thread_suspend(port)==KERN_SUCCESS) {
            ok=thread_get_state(port, ARM_THREAD_STATE64, (thread_state_t)&state, &count)==KERN_SUCCESS;
            thread_resume(port);
        }
        mach_port_deallocate(mach_task_self(), port);
        if (ok) { runtime_describe_address(arm_thread_state64_get_pc(state), pc[i], sizeof pc[i]);
                  runtime_describe_address(arm_thread_state64_get_lr(state), lr[i], sizeof lr[i]); }
    }
    fprintf(stderr, "[core-wait] thread %#x (priority %d, mask %#llx) waited %.1f ms:", handle, prio, (unsigned long long)mask, (now-since)/1e6);
    for (int i=0;i<NCORE;i++) {
        if (!owners[i].handle) { fprintf(stderr, " core %d free;", i); continue; }
        fprintf(stderr, " core %d%s: %#x (priority %d, mask %#llx, held %.1f ms, last svc %#x) at %s <- %s;", i,
            (mask>>i&1) ? "" : " (not in mask)", owners[i].handle, owners[i].prio, (unsigned long long)owners[i].mask,
            owners[i].held/1e6, owners[i].svc, pc[i], lr[i]);
    }
    fputc('\n',stderr);
    pthread_mutex_lock(&G);
}
#ifndef GAME_BOTW
/* Asynchronous preemption for Tears of the Kingdom, as Breath of the Wild has (above, botw.md). Horizon
   gives a core to a strictly better thread the moment that thread is ready; here a better waiter only marked the owner,
   which gave the core up at its next SVC. Of the long core waits (2026-10-23) 58% were a better thread waiting for an
   owner running game code (median 4.5 ms). A waiter now signals (SIGUSR2) each owner it beats, again every millisecond
   while it waits, and the owner gives its core up in the handler only when interrupted in the game's own code at the
   top level (pc in a module's original code, host-stack slot set: no host lock held, not in libc), as in BotW. Who may
   preempt: a strictly better priority. Off by default (preemption at SVC entry only, as before); TOTK_ASYNC_PREEMPT=1 turns it on. */
#include <string.h>
#include <sys/ucontext.h>
extern uint64_t runtime_hle_tsd_off;   // hle_stack.c
int runtime_guest_code_pc(uint64_t pc);   // loader.c
static thr_t *me_or_null(void);
static void core_take(thr_t *t);
static int g_totk_ap = -1;
static uint64_t g_ap_kicks, g_ap_taken, g_ap_refused, g_ap_deferred;   // signals sent / cores given up in the handler / owner outside game code / owner with preemption disabled (SVC 0x36 later)
extern pthread_key_t runtime_keys[8];   // loader.c: [2] holds the game's thread-local region (its tpidrro)
static void totk_preempt_signal(int sig, siginfo_t *si, void *context);
static int totk_ap_on(void) {   // holding G
    if (g_totk_ap < 0) {
        /* On by default on the Mac since 2026-10-25 (user's choice; two short 1.4.3 runs at Lookout Landing: dropped
           refreshes 1.42% -> 0.84%, frame-time p95 15.2 -> 14.3 ms, too short to be conclusive; the author measured
           2.61% -> 0.93%). TOTK_ASYNC_PREEMPT=0 turns it off: the first thing to try when a hang, crash or new stutter
           shows up. Off on iPhone / iPad until it has run there (=1 turns it on). */
        const char *e = getenv("TOTK_ASYNC_PREEMPT");
#if TARGET_OS_IPHONE
        g_totk_ap = e && !strcmp(e, "1");
#else
        g_totk_ap = !(e && !strcmp(e, "0"));
#endif
        if (g_totk_ap) {
            struct sigaction a = {0}; a.sa_sigaction = totk_preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_totk_ap = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores (Horizon's rule): %s\n", g_totk_ap ? "on (TOTK_ASYNC_PREEMPT=0 turns it off)" : "off (TOTK_ASYNC_PREEMPT=1 turns it on)");
    }
    return g_totk_ap;
}
static int totk_should_yield(const thr_t *t) {   // holding G: does a better waiter that may run on t's core wait?
    if (t->cur_core < 0) return 0;
    int op = eff_prio(t);   // an owner that holds a mutex a better thread waits for is not preempted by worse ones
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && eff_prio(w) < op) return 1;
    return 0;
}
/* The owner's state is read before it is signalled (: 35% of 2 million signals reached an owner in a host
   function and changed nothing): in a host function (its host-stack slot is 0) it gives the core up at its next SVC
   anyway, so it is only marked; with preemption disabled (disable_count) the interrupt flag is set for it, as the
   kernel does, and the switch comes at its SVC 0x36. Only an owner in game code is signalled, and the same owner again
   at most every AP_RESIGNAL_NS. The handler still checks both itself (the owner may have moved meanwhile). */
#define AP_RESIGNAL_NS 2000000ull
static uint64_t g_ap_skip_host, g_ap_skip_disabled, g_ap_skip_recent;
static void totk_note_self(thr_t *t) {   // the calling thread, once its slots are set (guest_thread_init): for totk_kick
    if (t->hle_slot || !runtime_hle_tsd_off) return;
    void *tlr = pthread_getspecific(runtime_keys[2]); if (!tlr) return;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    t->tlr16 = tlr; __atomic_store_n(&t->hle_slot, (volatile uintptr_t *)(tp + runtime_hle_tsd_off), __ATOMIC_RELEASE);
}
static int totk_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t beats; returns how many
    int n = 0; uint64_t now = 0;
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i)) continue;
        if (totk_ap_on() ? eff_prio(o) <= eff_prio(t) : o->prio <= t->prio) continue;   // off: the raw priorities, exactly as before
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        if (!totk_ap_on()) continue;
        volatile uintptr_t *slot = __atomic_load_n(&o->hle_slot, __ATOMIC_ACQUIRE);
        if (slot && !*slot) { g_ap_skip_host++; continue; }   // in a host function: marked, it yields at its next SVC
        if (slot && o->tlr16 && o->tlr16[0x100 / 2]) { o->tlr16[0x102 / 2] = 1; g_ap_skip_disabled++; continue; }   // preemption disabled: SVC 0x36 switches
        if (!now) now = now_ns();
        if (o->ap_sig_ns && now - o->ap_sig_ns < AP_RESIGNAL_NS) { g_ap_skip_recent++; continue; }
        if (!pthread_kill(o->pt, SIGUSR2)) { g_ap_kicks++; o->ap_sig_ns = now; }
    }
    return n;
}
static void totk_preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || t->cur_core < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) {
        __atomic_fetch_add(&g_ap_refused, 1, __ATOMIC_RELAXED); return; }   // in a host function: its next SVC gives the core up
    /* Horizon's preemption disable (ThreadLocalRegion +0x100 disable_count, +0x102 interrupt_flag): the SDK's spin locks
       (sdk+0x1277e0 and siblings) set disable_count while they hold or try the lock word, and after clearing it call
       SynchronizePreemptionState (SVC 0x36) when interrupt_flag is set. The kernel does not preempt such a thread; it
       sets interrupt_flag and the switch happens at that SVC. Preempting it anyway made the game stop at its first
       "Continue" (2026-10-24): the lock holder lost its core to a better thread that then spun with wfe on the lock it
       held, on the same core. The TLR is the game's tpidrro, which the loader keeps in runtime_keys[2]. */
    { volatile uint16_t *tlr = *(uint16_t *volatile *)(tp + (uintptr_t)runtime_keys[2] * 8);
      if (tlr && tlr[0x100 / 2]) { tlr[0x102 / 2] = 1; __atomic_fetch_add(&g_ap_deferred, 1, __ATOMIC_RELAXED); return; } }
    int saved = errno;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && totk_should_yield(t)) { core_put(t); core_take(t); g_ap_taken++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    errno = saved;
}
#endif
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    uint64_t w0 = c < 0 && dm_wait_stats_enabled() ? now_ns() : 0;
    if (w0 && !t->core_stats_since) t->core_stats_since = w0;
#ifdef GAME_BOTW
    if (c >= 0) { core_unqueue(t); t->cur_core = c; t->core_since = now_ns(); core_wait_complete(t, t->core_since); g_core_owner[c] = t; return; }
    if (!t->cqueued) { t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1; t->cwait_ns = now_ns(); }
    int reported = 0, tlc = tl_on();
    if (tlc) totk_tl(TLK_CW_IN, 0, 0);
    while (t->cur_core < 0) {   // kicked owners are signalled again every millisecond; otherwise look again every 20 ms (starvation, inheritance)
        struct timespec again = {0, core_kick(t) ? 1000000 : 20000000};
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && t->cur_core < 0 && t->cwait_ns && now_ns() - t->cwait_ns >= STARVE_NS) { if (core_diag_on()) core_wait_report(t, t->cwait_ns); reported = 1; }
    }
    t->cwait_ns = 0;
    if (tlc) totk_tl(TLK_CW_OUT, (uint64_t)t->cur_core, 0);
#else
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    int reported = 0;
    while (t->cur_core < 0) {   // the owners it beats are marked (and, with the asynchronous preemption, signalled again every millisecond)
        int kick = totk_kick(t) && totk_ap_on();
        if (!kick && (reported || !core_diag_on())) { pthread_cond_wait(&t->cv, &G); continue; }
        struct timespec again = {0, kick ? 1000000 : CORE_DIAG_NS};   // TOTK_CORE_DIAG: one look at the owners once a wait gets long
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && core_diag_on() && t->cur_core < 0 && now_ns() - w0 >= CORE_DIAG_NS) { core_wait_report(t, w0); reported = 1; }
    }
#endif
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
#ifdef GAME_BOTW
extern uint64_t runtime_hle_tsd_off;                 // hle_stack.c: host-stack slot, cleared while a host function runs
int runtime_guest_code_pc(uint64_t pc);              // loader.c
static void preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || t->cur_core < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) return;
    int saved = errno;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); g_preempt_async++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    errno = saved;
}
#endif
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && g_core_owner[i] && g_core_owner[i]->prio > t->prio) g_core_owner[i]->preempt = 1;
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
#elif defined(GAME_PLA)
static _Atomic uint64_t g_core_wait_ns, g_core_wait_n;   // 主线程等虚拟核的时长/次数（卡顿定位） | main thread waiting for a virtual core (stutter triage)
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && g_core_owner[i] && g_core_owner[i]->prio > t->prio) g_core_owner[i]->preempt = 1;
    uint64_t cw0 = now_ns();
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
    if (t->handle == 0x1001) { uint64_t w = now_ns() - cw0; uint64_t nn = atomic_fetch_add(&g_core_wait_ns, w) + w; uint64_t cnt = atomic_fetch_add(&g_core_wait_n, 1) + 1;
        if (cnt % 300 == 0 && triage_on()) fprintf(stderr, "[totk] core-wait: %llu waits, %.1f ms total, %.2f ms avg (main thread)\n", (unsigned long long)cnt, (double)nn / 1e6, (double)nn / (double)cnt / 1e6); }
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Asynchronous preemption (Breath of the Wild, botw.md). Horizon switches a core to a better thread the moment that thread
   becomes ready, wherever the running one is. BotW's job workers spin on user-mode spinlocks without any SVC, so preempting
   only at SVC entry let spinning workers keep cores that better threads waited for, forever (2026-10-19: workers 0x1009 /
   0x100a at priority 44 spun at main+0x12c0e4c for minutes while threads at 30 / 32 / 43 waited for cores 1 and 2).
   A waiter therefore signals (SIGUSR2) each owner it may preempt, again every millisecond while it waits. The owner gives
   its core up in the handler only when it was interrupted in guest code at the top level: pc in a module's original code
   (not a rewritten window or a gate in the patch area) and its host-stack slot set (not inside a host function, nor in
   guest code that a host function called). It then holds no host lock and is not in libc, so waiting in the handler is
   like a kernel switch. Otherwise it keeps the core until its next SVC or the next signal. Who may preempt is Horizon's
   rule: a strictly better priority, or at priority 59 (Horizon rotates that priority on cores 0-2 every 10 ms) a waiter
   once the owner has held the core 10 ms. TOTK_ASYNC_PREEMPT=0 leaves only the preemption at SVC entry. */
#include <string.h>
#include <sys/ucontext.h>
static int g_async_preempt = -1;
static uint64_t g_preempt_kicks, g_preempt_async;   // signals sent / cores given up in the handler (state dump)
static int core_beats(const thr_t *w, const thr_t *o, uint64_t now) {   // holding G: may waiter w take running o's core?
    if (now < o->protect_until) return 0;
    int wp = eff_prio(w), op = eff_prio(o);
    return wp < op || (wp == op && op == 59 && now - o->core_since >= 10000000ull)
        || (starved(w, now) && now - o->core_since >= STARVE_NS);
}
static int core_should_yield(const thr_t *t) {   // holding G: does a waiter that may run on t's core beat t?
    uint64_t now = now_ns();
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && core_beats(w, t, now)) return 1;
    return 0;
}
static void preempt_signal(int sig, siginfo_t *si, void *context);
static int async_preempt_on(void) {   // holding G
    if (g_async_preempt < 0) {
        const char *e = getenv("TOTK_ASYNC_PREEMPT"); g_async_preempt = !(e && !strcmp(e, "0"));
        if (g_async_preempt) {
            struct sigaction a = {0}; a.sa_sigaction = preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_async_preempt = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores: %s\n", g_async_preempt ? "on" : "off (TOTK_ASYNC_PREEMPT=0)");
    }
    return g_async_preempt;
}
static int core_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t may preempt; returns how many
    int n = 0; uint64_t now = now_ns();
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i) || !core_beats(t, o, now)) continue;
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        if (async_preempt_on() && !pthread_kill(o->pt, SIGUSR2)) g_preempt_kicks++;
    }
    return n;
}
static void core_unqueue(thr_t *t) {   // holding G: out of the core wait queue, if it is in it
    if (!t->cqueued) return;
    for (thr_t **p = &g_core_wait; *p; p = &(*p)->cnext) if (*p == t) { *p = t->cnext; break; }
    t->cnext = NULL; t->cqueued = 0;
}
/* A woken thread competes for a core from the moment it is woken, as in Horizon, where it is ready at once: Horizon
   switches to it before the SVC that woke it returns when it beats the thread that woke it on that thread's core, and
   interrupts the owner of another core it beats. Here the woken host thread still has to be scheduled and reach
   core_take; until it did, the thread that woke it ran on, and a producer that hands a buffer to a better consumer on
   its own core could change the buffer before the consumer saw it. So it queues here (core_take finds it queued), the
   owners it beats are signalled, and runtime_svc's checkpoint after every SVC lets the waker give its core up.
   Holding G. */
static int g_wake_queue_on = -1;   /* TOTK_WAKE_QUEUE=0: a woken thread queues only when it reaches core_take (old) */
static void wake_queue(thr_t *t) {
    if (g_wake_queue_on < 0) { const char *e = getenv("TOTK_WAKE_QUEUE"); g_wake_queue_on = !(e && !strcmp(e, "0")); fprintf(stderr, "[threads] woken threads compete for a core at once: %s\n", g_wake_queue_on ? "on" : "off (TOTK_WAKE_QUEUE=0)"); }
    if (!g_wake_queue_on || !cores_enabled() || t->cur_core >= 0 || t->cqueued || !t->started || t->exited) return;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) return;   /* a free core: core_take takes it */
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1; t->cwait_ns = now_ns();
    core_kick(t);
}
void runtime_describe_address(uint64_t a, char *out, size_t n);
/* Diagnostics: a thread that waited STARVE_NS for a core logs who holds the cores it may use and where they are (first 40
   waits; also with the starvation rule off, so a run on Horizon's rules shows what keeps the cores busy). Holding G. */
static int g_core_reports;
static void core_wait_report(const thr_t *w) {
    if (g_core_reports++ >= 40) return;
    uint64_t now = now_ns();
    fprintf(stderr, "[threads] thread %#x (priority %d, mask %#llx) has waited %.0f ms for a core:", w->handle, w->prio, (unsigned long long)w->mask, (now - w->cwait_ns) / 1e6);
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i]; if (!o || !core_allowed(w, i)) continue;
        char a[96] = "?", b[96] = "?";
        if (thread_suspend(o->mport) == KERN_SUCCESS) {
            arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
            if (thread_get_state(o->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt) == KERN_SUCCESS) {
                runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b); }
            thread_resume(o->mport);
        }
        fprintf(stderr, " core %d: %#x (priority %d, effective %d, held %.0f ms) at %s <- %s;", i, o->handle, o->prio, eff_prio(o), (now - o->core_since) / 1e6, a, b);
    }
    fprintf(stderr, "\n");
}
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { core_unqueue(t); t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    if (!t->cqueued) { t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t; t->cqueued = 1; t->cwait_ns = now_ns(); }
    int reported = 0;
    while (t->cur_core < 0) {   // kicked owners are signalled again every millisecond; otherwise look again every 20 ms (starvation, inheritance)
        struct timespec again = {0, core_kick(t) ? 1000000 : 20000000};
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && t->cur_core < 0 && t->cwait_ns && now_ns() - t->cwait_ns >= STARVE_NS) { core_wait_report(t); reported = 1; }
    }
    t->cwait_ns = 0;
}
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
extern uint64_t runtime_hle_tsd_off;                 // hle_stack.c: host-stack slot, cleared while a host function runs
int runtime_guest_code_pc(uint64_t pc);              // loader.c
static void preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || t->cur_core < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) return;
    int saved = errno;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); g_preempt_async++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    errno = saved;
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static void core_watch_start(void);
#else
#ifdef GAME_BOTW
/* Asynchronous preemption (Breath of the Wild, botw.md). Horizon switches a core to a better thread the moment that thread
   becomes ready, wherever the running one is. BotW's job workers spin on user-mode spinlocks without any SVC, so preempting
   only at SVC entry let spinning workers keep cores that better threads waited for, forever (2026-10-19: workers 0x1009 /
   0x100a at priority 44 spun at main+0x12c0e4c for minutes while threads at 30 / 32 / 43 waited for cores 1 and 2).
   A waiter therefore signals (SIGUSR2) each owner it may preempt, again every millisecond while it waits. The owner gives
   its core up in the handler only when it was interrupted in guest code at the top level: pc in a module's original code
   (not a rewritten window or a gate in the patch area) and its host-stack slot set (not inside a host function, nor in
   guest code that a host function called). It then holds no host lock and is not in libc, so waiting in the handler is
   like a kernel switch. Otherwise it keeps the core until its next SVC or the next signal. Who may preempt is Horizon's
   rule: a strictly better priority, or at priority 59 (Horizon rotates that priority on cores 0-2 every 10 ms) a waiter
   once the owner has held the core 10 ms. TOTK_ASYNC_PREEMPT=0 leaves only the preemption at SVC entry. */
#include <string.h>
#include <sys/ucontext.h>
static int g_async_preempt = -1;
static uint64_t g_preempt_kicks, g_preempt_async;   // signals sent / cores given up in the handler (state dump)
static int core_beats(const thr_t *w, const thr_t *o, uint64_t now) {   // holding G: may waiter w take running o's core?
    if (now < o->protect_until) return 0;
    int wp = eff_prio(w), op = eff_prio(o);
    return wp < op || (wp == op && op == 59 && now - o->core_since >= 10000000ull)
        || (starved(w, now) && now - o->core_since >= STARVE_NS);
}
static int core_should_yield(const thr_t *t) {   // holding G: does a waiter that may run on t's core beat t, or is t's core disallowed?
    if (t->cur_core < 0) return 0;
    if (!core_allowed(t, t->cur_core)) return 1;
    uint64_t now = now_ns();
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && core_beats(w, t, now)) return 1;
    return 0;
}
static void preempt_signal(int sig, siginfo_t *si, void *context);
static int async_preempt_on(void) {   // holding G
    if (g_async_preempt < 0) {
        const char *e = getenv("TOTK_ASYNC_PREEMPT"); g_async_preempt = !(e && !strcmp(e, "0"));
        if (g_async_preempt) {
            struct sigaction a = {0}; a.sa_sigaction = preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_async_preempt = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores: %s\n", g_async_preempt ? "on" : "off (TOTK_ASYNC_PREEMPT=0)");
    }
    return g_async_preempt;
}
/* Signals that cannot preempt are not sent (2026-11-14, Breath of the Wild 1.9.0 at Kakariko, `sample` of 20 s: 70% of the
   handler entries found the owner in host code -- waiting on a host lock or condition, in a host call -- and returned
   without doing anything, each one a kernel round trip on both sides and an interrupted wait; TOTK measured 35% of 2
   million and has filtered them since, totk_kick). An owner is still marked (preempt) in every case:
   - in a host function (its host-stack slot is 0, recorded at its first SVC): it gives the core up at its next SVC
     (runtime_core_checkpoint) or, back in game code, at the waiter's next kick, at most 1 ms later as before;
   - with a signal sent and not yet handled (ap_sig_ns, cleared on entry to the handler): a second one would be merged
     with it by the kernel, and the handler reads the queue under G when it runs, so it sees this waiter too. A signal
     still unhandled after KICK_PENDING_NS is sent again (a safety net; it does not happen in a normal run).
   TOTK_KICK_FILTER=0 sends every signal as before, and "flag kick_filter 0|1" (TOTK_INPUT_FILE) switches it while the game
   runs (A/B). Holding G. */
#define KICK_PENDING_NS 50000000ull
extern uint64_t runtime_hle_tsd_off;                 // hle_stack.c: host-stack slot, cleared while a host function runs
static uint64_t g_kick_skip_host, g_kick_skip_pending;
static _Atomic uint64_t g_preempt_refused;           // handler entries that found the owner outside game code
static _Atomic int g_kick_filter = -1;
static int kick_filter_on(void) {
    int v = atomic_load_explicit(&g_kick_filter, memory_order_relaxed);
    if (v < 0) { const char *e = getenv("TOTK_KICK_FILTER"); v = !(e && !strcmp(e, "0"));
                 if (!v) fprintf(stderr, "[threads] TOTK_KICK_FILTER=0: every preemption signal is sent (A/B)\n");
                 int unset = -1; atomic_compare_exchange_strong(&g_kick_filter, &unset, v); v = atomic_load(&g_kick_filter); }
    return v;
}
static void note_host_slot(thr_t *t) {   // the calling thread, once its slots are set (its first SVC): for core_kick
    if (t->hle_slot || !runtime_hle_tsd_off) return;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    __atomic_store_n(&t->hle_slot, (volatile uintptr_t *)(tp + runtime_hle_tsd_off), __ATOMIC_RELEASE);
}
static int core_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t may preempt (or on a disallowed core); returns how many
    int n = 0; uint64_t now = now_ns();
    thr_t *me = me_or_null();
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i) || (core_allowed(o, i) && !core_beats(t, o, now))) continue;
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        if (!async_preempt_on() || o == me) continue;
        if (kick_filter_on()) {
            volatile uintptr_t *slot = __atomic_load_n(&o->hle_slot, __ATOMIC_ACQUIRE);
            if (slot && !*slot) { g_kick_skip_host++; continue; }
            uint64_t sent = __atomic_load_n(&o->ap_sig_ns, __ATOMIC_ACQUIRE);
            if (sent && now - sent < KICK_PENDING_NS) { g_kick_skip_pending++; continue; }
        }
        __atomic_store_n(&o->ap_sig_ns, now, __ATOMIC_RELEASE);
        if (!pthread_kill(o->pt, SIGUSR2)) g_preempt_kicks++;
        else __atomic_store_n(&o->ap_sig_ns, 0, __ATOMIC_RELEASE);
    }
    return n;
}
/* A woken thread competes for a core from the moment it is woken, as in Horizon, where it is ready at once: Horizon
   switches to it before the SVC that woke it returns when it beats the thread that woke it on that thread's core, and
   interrupts the owner of another core it beats. Here the woken host thread still has to be scheduled and reach
   core_take; until it did, the thread that woke it ran on, and a producer that hands a buffer to a better consumer on
   its own core could change the buffer before the consumer saw it. So it queues here (core_take finds it queued), the
   owners it beats are signalled, and runtime_svc's checkpoint after every SVC lets the waker give its core up.
   Holding G. */
static int g_wake_queue_on = -1;   /* TOTK_WAKE_QUEUE=0: a woken thread queues only when it reaches core_take (old) */
static void wake_queue(thr_t *t) {
    if (g_wake_queue_on < 0) { const char *e = getenv("TOTK_WAKE_QUEUE"); g_wake_queue_on = !(e && !strcmp(e, "0")); fprintf(stderr, "[threads] woken threads compete for a core at once: %s\n", g_wake_queue_on ? "on" : "off (TOTK_WAKE_QUEUE=0)"); }
    if (!g_wake_queue_on || !cores_enabled() || t->cur_core >= 0 || t->cqueued || !t->started || t->exited) return;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) return;   /* a free core: core_take takes it */
    core_enqueue(t); t->cwait_ns = now_ns();
    if (dm_wait_stats_enabled()) t->core_stats_since = t->cwait_ns;
    core_kick(t);
}
#endif
void runtime_describe_address(uint64_t a, char *out, size_t n);
#define CORE_DIAG_NS 4000000L
static int core_diag_on(void) { return dm_core_diag_enabled(); }
static int g_core_reports;
/* Enter/return holding G. Snapshot retained Mach ports, then drop G before suspending or formatting:
   an owner may be in host code holding an allocator/dyld lock, or may next need the scheduler lock. */
static void core_wait_report(thr_t *w, uint64_t since) {
    if (g_core_reports++ >= 400) return;
    struct { mach_port_t port; uint32_t handle; int prio; uint64_t mask, held; int svc; } owners[NCORE] = {0};
    uint64_t now = now_ns(), mask = w->mask; uint32_t handle = w->handle; int prio = w->prio;
    for (int i=0;i<NCORE;i++) {
        thr_t *o = g_core_owner[i]; if (!o) continue;
        owners[i].handle=o->handle; owners[i].prio=o->prio; owners[i].mask=o->mask;
        owners[i].held=o->core_since ? now-o->core_since : 0; owners[i].svc=o->last_svc;
        if (o->mport && mach_port_mod_refs(mach_task_self(), o->mport, MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS) owners[i].port=o->mport;
    }
    pthread_mutex_unlock(&G);
    char pc[NCORE][96], lr[NCORE][96];
    for (int i=0;i<NCORE;i++) {
        strcpy(pc[i], "?"); strcpy(lr[i], "?"); mach_port_t port=owners[i].port;
        if (!port) continue;
        arm_thread_state64_t state; mach_msg_type_number_t count=ARM_THREAD_STATE64_COUNT; int ok=0;
        if (thread_suspend(port)==KERN_SUCCESS) {
            ok=thread_get_state(port, ARM_THREAD_STATE64, (thread_state_t)&state, &count)==KERN_SUCCESS;
            thread_resume(port);
        }
        mach_port_deallocate(mach_task_self(), port);
        if (ok) { runtime_describe_address(arm_thread_state64_get_pc(state), pc[i], sizeof pc[i]);
                  runtime_describe_address(arm_thread_state64_get_lr(state), lr[i], sizeof lr[i]); }
    }
    fprintf(stderr, "[core-wait] thread %#x (priority %d, mask %#llx) waited %.1f ms:", handle, prio, (unsigned long long)mask, (now-since)/1e6);
    for (int i=0;i<NCORE;i++) {
        if (!owners[i].handle) { fprintf(stderr, " core %d free;", i); continue; }
        fprintf(stderr, " core %d%s: %#x (priority %d, mask %#llx, held %.1f ms, last svc %#x) at %s <- %s;", i,
            (mask>>i&1) ? "" : " (not in mask)", owners[i].handle, owners[i].prio, (unsigned long long)owners[i].mask,
            owners[i].held/1e6, owners[i].svc, pc[i], lr[i]);
    }
    fputc('\n',stderr);
    pthread_mutex_lock(&G);
}
#ifndef GAME_BOTW
/* Asynchronous preemption for Tears of the Kingdom, as Breath of the Wild has (above, botw.md). Horizon
   gives a core to a strictly better thread the moment that thread is ready; here a better waiter only marked the owner,
   which gave the core up at its next SVC. Of the long core waits (2026-10-23) 58% were a better thread waiting for an
   owner running game code (median 4.5 ms). A waiter now signals (SIGUSR2) each owner it beats, again every millisecond
   while it waits, and the owner gives its core up in the handler only when interrupted in the game's own code at the
   top level (pc in a module's original code, host-stack slot set: no host lock held, not in libc), as in BotW. Who may
   preempt: a strictly better priority. Off by default (preemption at SVC entry only, as before); TOTK_ASYNC_PREEMPT=1 turns it on. */
#include <string.h>
#include <sys/ucontext.h>
extern uint64_t runtime_hle_tsd_off;   // hle_stack.c
int runtime_guest_code_pc(uint64_t pc);   // loader.c
static thr_t *me_or_null(void);
static void core_take(thr_t *t);
static int g_totk_ap = -1;
static uint64_t g_ap_kicks, g_ap_taken, g_ap_refused, g_ap_deferred;   // signals sent / cores given up in the handler / owner outside game code / owner with preemption disabled (SVC 0x36 later)
extern pthread_key_t runtime_keys[8];   // loader.c: [2] holds the game's thread-local region (its tpidrro)
static void totk_preempt_signal(int sig, siginfo_t *si, void *context);
static int totk_ap_on(void) {   // holding G
    if (g_totk_ap < 0) {
        /* On by default on the Mac since 2026-10-25 (user's choice; two short 1.4.3 runs at Lookout Landing: dropped
           refreshes 1.42% -> 0.84%, frame-time p95 15.2 -> 14.3 ms, too short to be conclusive; the author measured
           2.61% -> 0.93%). TOTK_ASYNC_PREEMPT=0 turns it off: the first thing to try when a hang, crash or new stutter
           shows up. Off on iPhone / iPad until it has run there (=1 turns it on). */
        const char *e = getenv("TOTK_ASYNC_PREEMPT");
        /* Super Mario Odyssey: on everywhere, as its own scheduler always preempted (a watcher sent SIGUSR2 after 2 ms): its
           audio thread spins on IsMemoryPoolAttached without an SVC while the renderer update that ends the wait waits for
           a core (runtime/threads.c before 2026-11-21, when Odyssey moved onto this shared scheduler). Mario Kart 8 Deluxe
           (games/mk8dx, Odyssey's runtime and audio renderer) likewise: the phone runs as its Mac runs, where its races
           were checked; Red Dead Redemption (games/rdr, Mario Kart 8 Deluxe's runtime), as on its Mac to Armadillo; and Age of
           Calamity (games/aocx, Red Dead Redemption's runtime), as on its Mac. */
#if TARGET_OS_IPHONE && !defined(GAME_ODYSSEY) && !defined(GAME_MK8DX) && !defined(GAME_RDR) && !defined(GAME_AOCX)
        g_totk_ap = e && !strcmp(e, "1");
#else
        g_totk_ap = !(e && !strcmp(e, "0"));
#endif
        if (g_totk_ap) {
            struct sigaction a = {0}; a.sa_sigaction = totk_preempt_signal; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
            sigemptyset(&a.sa_mask);
            if (sigaction(SIGUSR2, &a, NULL)) g_totk_ap = 0;
        }
        fprintf(stderr, "[threads] asynchronous preemption of virtual cores (Horizon's rule): %s\n", g_totk_ap ? "on (TOTK_ASYNC_PREEMPT=0 turns it off)" : "off (TOTK_ASYNC_PREEMPT=1 turns it on)");
    }
    return g_totk_ap;
}
static int totk_should_yield(const thr_t *t) {   // holding G: does a better waiter that may run on t's core wait, or is t's core disallowed?
    if (t->cur_core < 0) return 0;
    if (!core_allowed(t, t->cur_core)) return 1;
    int op = eff_prio(t);   // an owner that holds a mutex a better thread waits for is not preempted by worse ones
    for (const thr_t *w = g_core_wait; w; w = w->cnext) if (core_allowed(w, t->cur_core) && eff_prio(w) < op) return 1;
    return 0;
}
/* The owner's state is read before it is signalled (: 35% of 2 million signals reached an owner in a host
   function and changed nothing): in a host function (its host-stack slot is 0) it gives the core up at its next SVC
   anyway, so it is only marked; with preemption disabled (disable_count) the interrupt flag is set for it, as the
   kernel does, and the switch comes at its SVC 0x36. Only an owner in game code is signalled, and the same owner again
   at most every AP_RESIGNAL_NS. The handler still checks both itself (the owner may have moved meanwhile). */
#define AP_RESIGNAL_NS 2000000ull
static uint64_t g_ap_skip_host, g_ap_skip_disabled, g_ap_skip_recent;
static void totk_note_self(thr_t *t) {   // the calling thread, once its slots are set (guest_thread_init): for totk_kick
    if (t->hle_slot || !runtime_hle_tsd_off) return;
    void *tlr = pthread_getspecific(runtime_keys[2]); if (!tlr) return;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    __atomic_store_n(&t->tlr16, (volatile uint16_t *)tlr, __ATOMIC_RELEASE);
    __atomic_store_n(&t->hle_slot, (volatile uintptr_t *)(tp + runtime_hle_tsd_off), __ATOMIC_RELEASE);
}
static int totk_kick(thr_t *t) {   // holding G, t waiting: mark (and signal) the owners t beats (or on a disallowed core); returns how many
    int n = 0; uint64_t now = 0;
    int ap = totk_ap_on();
    thr_t *me = me_or_null();
    for (int i = 0; i < NCORE; i++) {
        thr_t *o = g_core_owner[i];
        if (!o || !core_allowed(t, i)) continue;
        if (core_allowed(o, i) && (ap ? eff_prio(o) <= eff_prio(t) : o->prio <= t->prio)) continue;   // off: the raw priorities, exactly as before
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE); n++;
        volatile uint16_t *tlr = __atomic_load_n(&o->tlr16, __ATOMIC_ACQUIRE);
        if (tlr && tlr[0x100 / 2]) { tlr[0x102 / 2] = 1; if (ap) g_ap_skip_disabled++; continue; }   // preemption disabled: SVC 0x36 switches (even when AP is off)
        if (!ap || o == me) continue;
        volatile uintptr_t *slot = __atomic_load_n(&o->hle_slot, __ATOMIC_ACQUIRE);
        if (slot && !*slot) { g_ap_skip_host++; continue; }   // in a host function: marked, it yields at its next SVC
        if (!now) now = now_ns();
        if (o->ap_sig_ns && now - o->ap_sig_ns < AP_RESIGNAL_NS) { g_ap_skip_recent++; continue; }
        if (!pthread_kill(o->pt, SIGUSR2)) { g_ap_kicks++; o->ap_sig_ns = now; }
    }
    return n;
}
#ifdef SCHED_OPT_SUPPORTED
static void core_take_and_unlock(thr_t *t, wake_batch_t *wb, wake_batch_t *prev_wb);
#endif
static void totk_preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || __atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE) < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) {
        __atomic_fetch_add(&g_ap_refused, 1, __ATOMIC_RELAXED); return; }   // in a host function: its next SVC gives the core up
    /* Horizon's preemption disable (ThreadLocalRegion +0x100 disable_count, +0x102 interrupt_flag): the SDK's spin locks
       (sdk+0x1277e0 and siblings) set disable_count while they hold or try the lock word, and after clearing it call
       SynchronizePreemptionState (SVC 0x36) when interrupt_flag is set. The kernel does not preempt such a thread; it
       sets interrupt_flag and the switch happens at that SVC. Preempting it anyway made the game stop at its first
       "Continue" (2026-10-24): the lock holder lost its core to a better thread that then spun with wfe on the lock it
       held, on the same core. The TLR is the game's tpidrro, which the loader keeps in runtime_keys[2]. */
    { volatile uint16_t *tlr = *(uint16_t *volatile *)(tp + (uintptr_t)runtime_keys[2] * 8);
      if (tlr && tlr[0x100 / 2]) { tlr[0x102 / 2] = 1; __atomic_fetch_add(&g_ap_deferred, 1, __ATOMIC_RELAXED); return; } }
    int saved = errno;
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    if (t->cur_core >= 0 && totk_should_yield(t)) {
        g_ap_taken++;
        core_put(t);
        core_take_and_unlock(t, &wb, prev_wb);
    } else {
        t->preempt = 0;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
    }
#else
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && totk_should_yield(t)) { core_put(t); core_take(t); g_ap_taken++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
#endif
    errno = saved;
}
#endif
#ifdef SCHED_OPT_SUPPORTED
/* Re-evaluate a thread already queued in g_core_wait after its priority, effective priority (PI), or
   core mask changed: refresh g_core_wait_prio, immediately grant a free/migrated core if now eligible,
   or kick beaten owners and wake an infinitely parked waiter so its kick timer runs. Holding G. */
static void core_waiter_recheck(thr_t *t) {
    core_wait_prio_refresh();
    if (!cores_enabled() || t->cur_core >= 0 || !t->cqueued) return;
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) {
        core_unqueue(t);
#ifdef GAME_BOTW
        t->cwait_ns = 0;
#endif
        __atomic_store_n(&t->cur_core, c, __ATOMIC_RELEASE);
        t->core_since = now_ns();
        core_wait_complete(t, t->core_since);
        g_core_owner[c] = t;
        if (t->park_mode == 2) { t->park_mode = 0; sched_unpark(t); }
        else pthread_cond_signal(&t->cv);
        return;
    }
    if (core_migrate(t)) return;
#ifdef GAME_BOTW
    int kick = core_kick(t);
#else
    int kick = totk_kick(t) && totk_ap_on();
#endif
    if (kick) {
        if (t->park_mode == 2) { t->park_mode = 0; sched_unpark(t); }
        else pthread_cond_signal(&t->cv);
    }
}
/* True when running core owner `t` should immediately yield `t->cur_core` (disallowed core or outranked by a waiter). Holding G. */
static int core_owner_beaten(const thr_t *t) {
    if (!cores_enabled() || t->cur_core < 0) return 0;
    if (!core_allowed(t, t->cur_core)) return 1;
#ifdef GAME_BOTW
    return core_should_yield(t);
#else
    if (totk_ap_on()) return totk_should_yield(t);
    for (const thr_t *w = g_core_wait; w; w = w->cnext)
        if (core_allowed(w, t->cur_core) && w->prio < t->prio) return 1;
    return 0;
#endif
}
/* Re-evaluate virtual core `o->cur_core` after running owner `o` changed priority, effective priority (PI),
   or core mask: migrate `o` to an idle allowed core so `core_grant` wakes the highest-priority waiter on
   `o->cur_core`, or preempt `o` and wake the best eligible waiter's kick timer. Holding G. */
static void core_owner_recheck(thr_t *o) {
    if (!cores_enabled() || o->cur_core < 0) return;
    int c = o->cur_core;
    int allowed = core_allowed(o, c);
    int has_waiter = 0;
    for (const thr_t *w = g_core_wait; w; w = w->cnext)
        if (core_allowed(w, c)) { has_waiter = 1; break; }
    if (!allowed || (has_waiter && core_migrate_on())) {
        int f = (o->core >= 0 && o->core < NCORE && o->core != c && core_allowed(o, o->core) && !g_core_owner[o->core]) ? o->core : -1;
        for (int i = 0; f < 0 && i < NCORE; i++)
            if (i != c && core_allowed(o, i) && !g_core_owner[i]) f = i;
        if (f >= 0) {
            __atomic_store_n(&o->cur_core, f, __ATOMIC_RELEASE);
            g_core_owner[f] = o;
            g_core_owner[c] = NULL;
            core_grant(c);
            if (has_waiter && g_core_owner[c] && g_core_migrations++ < 8)
                fprintf(stderr, "[threads] thread %#x moved from core %d to idle core %d for thread %#x (priority %d, mask %#llx)\n",
                        o->handle, c, f, g_core_owner[c]->handle, g_core_owner[c]->prio, (unsigned long long)g_core_owner[c]->mask);
            return;
        }
    }
#ifdef GAME_BOTW
    uint64_t now = now_ns();
    thr_t *b = NULL; int bpri = 0, bst = 0;
    for (thr_t *w = g_core_wait; w; w = w->cnext) {
        if (!core_allowed(w, c) || (allowed && !core_beats(w, o, now))) continue;
        int st = starved(w, now), pr = eff_prio(w);
        if (!b || st > bst || (st == bst && (pr < bpri || (pr == bpri && w->cseq < b->cseq)))) {
            b = w; bpri = pr; bst = st;
        }
    }
    if (b) {
        if (core_kick(b)) {
            if (b->park_mode == 2) { b->park_mode = 0; sched_unpark(b); }
            else pthread_cond_signal(&b->cv);
        }
        return;
    }
    if (!allowed) {
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE);
        if (async_preempt_on() && o != me_or_null()) {
            int send = 1;
            if (kick_filter_on()) {
                volatile uintptr_t *slot = __atomic_load_n(&o->hle_slot, __ATOMIC_ACQUIRE);
                uint64_t sent = __atomic_load_n(&o->ap_sig_ns, __ATOMIC_ACQUIRE);
                if (slot && !*slot) { g_kick_skip_host++; send = 0; }
                else if (sent && now - sent < KICK_PENDING_NS) { g_kick_skip_pending++; send = 0; }
            }
            if (send) {
                __atomic_store_n(&o->ap_sig_ns, now, __ATOMIC_RELEASE);
                if (!pthread_kill(o->pt, SIGUSR2)) g_preempt_kicks++;
                else __atomic_store_n(&o->ap_sig_ns, 0, __ATOMIC_RELEASE);
            }
        }
    }
#else
    int ap = totk_ap_on(), op = ap ? eff_prio(o) : o->prio;
    thr_t *b = NULL; int bpri = 0;
    for (thr_t *w = g_core_wait; w; w = w->cnext) {
        if (!core_allowed(w, c)) continue;
        int pr = ap ? eff_prio(w) : w->prio;
        if (allowed && pr >= op) continue;
        if (!b || pr < bpri || (pr == bpri && w->cseq < b->cseq)) { b = w; bpri = pr; }
    }
    if (b) {
        int kick = totk_kick(b) && ap;
        if (kick) {
            if (b->park_mode == 2) { b->park_mode = 0; sched_unpark(b); }
            else pthread_cond_signal(&b->cv);
        }
        return;
    }
    if (!allowed) {
        __atomic_store_n(&o->preempt, 1, __ATOMIC_RELEASE);
        volatile uint16_t *tlr = __atomic_load_n(&o->tlr16, __ATOMIC_ACQUIRE);
        if (tlr && tlr[0x100 / 2]) {
            tlr[0x102 / 2] = 1;
            if (ap) g_ap_skip_disabled++;
        } else if (ap && o != me_or_null()) {
            volatile uintptr_t *slot = __atomic_load_n(&o->hle_slot, __ATOMIC_ACQUIRE);
            if (slot && !*slot) g_ap_skip_host++;
            else {
                uint64_t now = now_ns();
                if (o->ap_sig_ns && now - o->ap_sig_ns < AP_RESIGNAL_NS) g_ap_skip_recent++;
                else if (!pthread_kill(o->pt, SIGUSR2)) { g_ap_kicks++; o->ap_sig_ns = now; }
            }
        }
    }
#endif
}
/* Re-evaluate the owner of guest mutex `addr` after a lock waiter attaches (0x1A or lock_acquire_for)
   or changes priority (0x0D): refreshes g_core_wait_prio with eff_prio, grants a free/migrated core if
   the owner is queued, or re-evaluates/preempts the owner if it currently holds a core. Holding G. */
static void pi_recheck_owner(uint64_t addr) {
    if (!addr || !cores_enabled()) return;
    uint32_t owner_h = __atomic_load_n((const uint32_t *)(uintptr_t)addr, __ATOMIC_RELAXED) & ~WAITERS_BIT;
    if (!owner_h) return;
    for (thr_t *o = g_core_wait; o; o = o->cnext) {
        if (o->handle == owner_h) { core_waiter_recheck(o); return; }
    }
    thr_t *me = me_or_null();
    for (int c = 0; c < NCORE; c++) {
        thr_t *o = g_core_owner[c];
        if (o && o->handle == owner_h) {
            volatile uint16_t *tlr = __atomic_load_n(&o->tlr16, __ATOMIC_ACQUIRE);
            if (o != me || (tlr && tlr[0x100 / 2])) core_owner_recheck(o);
            break;
        }
    }
    if (g_core_wait) core_wait_prio_refresh();
}
/* Called under G from wake() when t->park_mode == 1 (parked in block_and_unlock):
   hands t a free virtual core directly (or via migration), or morphs t into g_core_wait without waking its pthread
   until core_grant hands it a core (unless a higher-priority preemption/diag timer is needed). */
static void wake_morph_or_signal(thr_t *t) {
    if (!cores_enabled() || t->cur_core >= 0) {
        t->park_mode = 0;
        sched_unpark(t);
        return;
    }
#ifdef GAME_BOTW
    if (g_wake_queue_on < 0) { const char *e = getenv("TOTK_WAKE_QUEUE"); g_wake_queue_on = !(e && !strcmp(e, "0")); fprintf(stderr, "[threads] woken threads compete for a core at once: %s\n", g_wake_queue_on ? "on" : "off (TOTK_WAKE_QUEUE=0)"); }
    if (!g_wake_queue_on) {
        t->park_mode = 0;
        sched_unpark(t);
        return;
    }
#endif
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) {
        core_unqueue(t);
#ifdef GAME_BOTW
        t->cwait_ns = 0;
#endif
        __atomic_store_n(&t->cur_core, c, __ATOMIC_RELEASE);
        t->core_since = now_ns();
        core_wait_complete(t, t->core_since);
        g_core_owner[c] = t;
        t->park_mode = 0;
        sched_unpark(t);
        return;
    }
    t->park_mode = 2;
    core_enqueue(t);
    if (core_migrate(t)) return;
#ifdef GAME_BOTW
    t->cwait_ns = now_ns();
    if (dm_wait_stats_enabled() && !t->core_stats_since) t->core_stats_since = t->cwait_ns;
    (void)core_kick(t);
    /* BotW keeps a 20 ms periodic re-check in core_take_and_unlock (priority-59 rotation, starvation, user-mode
       lock-word PI updates), so never leave a BotW waiter in an infinite morphed park when all cores are busy. */
    int need_timer = 1;
#else
    if (dm_wait_stats_enabled() && !t->core_stats_since) t->core_stats_since = now_ns();
    int kick = totk_kick(t) && totk_ap_on();
    int need_timer = kick || (core_diag_on() && g_core_reports < 400);
#endif
    if (need_timer) {
        t->park_mode = 0;
        sched_unpark(t);
    }
}
#endif
#endif
#endif
static void core_take(thr_t *t) {   // holding G; waits until a core in t's mask is handed over
    if (!cores_enabled() || t->cur_core >= 0) return;
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && g_core_owner[i] && g_core_owner[i]->prio > t->prio) g_core_owner[i]->preempt = 1;
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
#elif defined(GAME_DREAD)
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] && !core_held_back(t->core, t) ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i] && !core_held_back(i, t)) c = i;
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; core_unreserve(t); return; }
    t->cseq = ++g_wseq; t->cnext = g_core_wait; g_core_wait = t;
    for (int i = 0; i < NCORE; i++) if (core_allowed(t, i) && g_core_owner[i] && g_core_owner[i]->prio > t->prio) g_core_owner[i]->preempt = 1;
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
}
static void core_reserve_for(thr_t *w) {   // holding G
    static int lazy = -1; if (lazy < 0) lazy = getenv("DREAD_LAZY_PREEMPT") != NULL;   /* A/B: preempt only at the holder's next SVC */
    if (lazy || !cores_enabled() || w->cur_core >= 0) return;
    /* A woken thread is runnable at once on Horizon: it competes for a core from now on, not from when its host thread
       reaches core_take. Reserve a core in its mask (a free one, its ideal core first; else the one held by the
       lowest-priority thread) so that no thread of lower priority takes it first; preempt the holder only if its
       priority is lower than the woken thread's. */
    int best = -1;
    if (w->core >= 0 && w->core < NCORE && core_allowed(w, w->core) && !g_core_owner[w->core]) best = w->core;
    for (int c = 0; best < 0 && c < NCORE; c++) if (core_allowed(w, c) && !g_core_owner[c]) best = c;
    for (int c = 0; best < 0 && c < NCORE; c++) if (core_allowed(w, c) && g_core_owner[c] && (best < 0 || g_core_owner[c]->prio > g_core_owner[best]->prio)) best = c;
    for (int c = 0; c < NCORE; c++) if (core_allowed(w, c) && g_core_owner[c] && g_core_owner[c]->prio > g_core_owner[best]->prio && g_core_owner[best]) best = c;
    if (best < 0) return;
    if (g_core_reserved[best] && g_core_reserved[best]->prio <= w->prio) return;   // an equal or higher-priority thread is ahead
    g_core_reserved[best] = w;
    if (g_core_owner[best] && g_core_owner[best]->prio > w->prio) g_core_owner[best]->preempt = 1;
#else
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
#if defined(GAME_ACNH)
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; ACNH_CORE_EV(t, c, 'T'); return; }
    core_watch_start();
    t->cseq = ++g_wseq; t->cwait_ns = now_ns(); t->cnext = g_core_wait; g_core_wait = t;
    /* Higher priority preempts; at equal priority a thread running away from its ideal core gives that core back to a
       waiter whose ideal core it is (Horizon migrates a thread only onto an idle core). Both at the owner's next SVC. */
    for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
        if (core_allowed(t, i) && o && !o->preempt && (o->prio > t->prio || (o->prio == t->prio && o->core != i && t->core == i))) { o->preempt = 1; o->preempt_ns = now_ns(); } }
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
#elif defined(GAME_KIRBY)
    if (c >= 0) { t->cur_core = c; t->core_since = now_ns(); g_core_owner[c] = t; return; }
    core_watch_start();
    t->cseq = ++g_wseq; t->cwait_ns = now_ns(); t->cnext = g_core_wait; g_core_wait = t;
    /* Higher priority preempts; at equal priority a thread running away from its ideal core gives that core back to a
       waiter whose ideal core it is (Horizon migrates a thread only onto an idle core). Both at the owner's next SVC. */
    for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
        if (core_allowed(t, i) && o && !o->preempt && (o->prio > t->prio || (o->prio == t->prio && o->core != i && t->core == i))) { o->preempt = 1; o->preempt_ns = now_ns(); } }
    while (t->cur_core < 0) pthread_cond_wait(&t->cv, &G);
#else
    uint64_t w0 = c < 0 && dm_wait_stats_enabled() ? now_ns() : 0;
    if (w0 && !t->core_stats_since) t->core_stats_since = w0;
#ifdef SCHED_OPT_SUPPORTED
    t->park_mode = 0;
#endif
#ifdef GAME_BOTW
    if (c >= 0) { core_unqueue(t); __atomic_store_n(&t->cur_core, c, __ATOMIC_RELEASE); t->core_since = now_ns(); core_wait_complete(t, t->core_since); g_core_owner[c] = t; return; }
    if (!t->cqueued) { core_enqueue(t); t->cwait_ns = now_ns(); }
    if (core_migrate(t)) { t->cwait_ns = 0; return; }
    int reported = 0, tlc = tl_on();
    if (tlc) totk_tl(TLK_CW_IN, 0, 0);
    while (t->cur_core < 0) {   // kicked owners are signalled again every millisecond; otherwise look again every 20 ms (starvation, inheritance)
        struct timespec again = {0, core_kick(t) ? 1000000 : 20000000};
#ifdef SCHED_OPT_SUPPORTED
        wb_flush_in_lock();
#endif
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && t->cur_core < 0 && t->cwait_ns && now_ns() - t->cwait_ns >= STARVE_NS) {
#ifdef SCHED_OPT_SUPPORTED
            wb_flush_in_lock();
#endif
            if (core_diag_on()) core_wait_report(t, t->cwait_ns);
            reported = 1;
        }
    }
    t->cwait_ns = 0;
    if (tlc) totk_tl(TLK_CW_OUT, (uint64_t)t->cur_core, 0);
#else
    if (c >= 0) { core_unqueue(t); __atomic_store_n(&t->cur_core, c, __ATOMIC_RELEASE); t->core_since = now_ns(); core_wait_complete(t, t->core_since); g_core_owner[c] = t; return; }
    core_enqueue(t);
    if (core_migrate(t)) return;
    int reported = 0;
    while (t->cur_core < 0) {   // the owners it beats are marked (and, with the asynchronous preemption, signalled again every millisecond)
        int kick = totk_kick(t) && totk_ap_on();
#ifdef SCHED_OPT_SUPPORTED
        wb_flush_in_lock();
#endif
        if (!kick && (reported || !core_diag_on())) { pthread_cond_wait(&t->cv, &G); continue; }
        struct timespec again = {0, kick ? 1000000 : CORE_DIAG_NS};   // TOTK_CORE_DIAG: one look at the owners once a wait gets long
        pthread_cond_timedwait_relative_np(&t->cv, &G, &again);
        if (!reported && core_diag_on() && t->cur_core < 0 && now_ns() - w0 >= CORE_DIAG_NS) {
#ifdef SCHED_OPT_SUPPORTED
            wb_flush_in_lock();
#endif
            core_wait_report(t, w0);
            reported = 1;
        }
    }
#endif
#endif
#endif
}
#ifdef SCHED_OPT_SUPPORTED
static void core_take_and_unlock(thr_t *t, wake_batch_t *wb, wake_batch_t *prev_wb) {
    /* Reset park_mode under G before branching so a live 1->0 sched_opt toggle or legacy fallback
       never enters pthread_cond_wait while park_mode != 0. */
    t->park_mode = 0;
    if (!sched_opt_on()) {
        wb_flush_in_lock();
        g_wb_cur = NULL;
        core_take(t);
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        return;
    }
    if (!cores_enabled() || t->cur_core >= 0) {
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb->n) wb_flush(wb);
        return;
    }
    if (!(t->mask & ((1u << NCORE) - 1))) die("thread %#x core mask %#llx has no application core", t->handle, (unsigned long long)t->mask);
    int c = t->core >= 0 && t->core < NCORE && core_allowed(t, t->core) && !g_core_owner[t->core] ? t->core : -1;
    for (int i = 0; c < 0 && i < NCORE; i++) if (core_allowed(t, i) && !g_core_owner[i]) c = i;
    uint64_t w0 = t->core_stats_since ? t->core_stats_since : (c < 0 && dm_wait_stats_enabled() ? now_ns() : 0);
    if (w0 && !t->core_stats_since) t->core_stats_since = w0;
    if (c >= 0) {
        core_unqueue(t);
#ifdef GAME_BOTW
        t->cwait_ns = 0;
#endif
        __atomic_store_n(&t->cur_core, c, __ATOMIC_RELEASE);
        t->core_since = now_ns();
        core_wait_complete(t, t->core_since);
        g_core_owner[c] = t;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb->n) wb_flush(wb);
        return;
    }
#ifdef GAME_BOTW
    if (!t->cqueued) { core_enqueue(t); t->cwait_ns = now_ns(); }
    if (core_migrate(t)) {
        t->cwait_ns = 0;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb->n) wb_flush(wb);
        return;
    }
    int reported = 0, tlc = tl_on();
    if (tlc) totk_tl(TLK_CW_IN, 0, 0);
    for (;;) {
        if (t->cur_core >= 0) {
            g_wb_cur = prev_wb;
            pthread_mutex_unlock(&G);
            if (wb->n) wb_flush(wb);
            if (tlc) totk_tl(TLK_CW_OUT, (uint64_t)t->cur_core, 0);
            return;
        }
        int kick = core_kick(t);
        int64_t wait_ns = kick ? 1000000LL : 20000000LL;
        uint32_t seq = (__atomic_load_n(&t->park_seq, __ATOMIC_RELAXED) + 1) | 1u;
        __atomic_store_n(&t->park_seq, seq, __ATOMIC_RELEASE);
        t->park_mode = 2;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb->n) wb_flush(wb);
        int prc = park_wait(t, seq, wait_ns);
        if (__atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE) >= 0) {
            if (tlc) totk_tl(TLK_CW_OUT, (uint64_t)__atomic_load_n(&t->cur_core, __ATOMIC_RELAXED), 0);
            return;
        }
        pthread_mutex_lock(&G);
        g_wb_cur = wb;
        t->park_mode = 0;
        if (t->cur_core >= 0) continue;
        if (!sched_opt_on() || (prc != 0 && prc != ETIMEDOUT)) {
            wb_flush_in_lock(); g_wb_cur = NULL; core_take(t); g_wb_cur = prev_wb; pthread_mutex_unlock(&G);
            if (tlc) totk_tl(TLK_CW_OUT, (uint64_t)__atomic_load_n(&t->cur_core, __ATOMIC_RELAXED), 0);
            return;
        }
        if (!reported && t->cwait_ns && now_ns() - t->cwait_ns >= STARVE_NS) {
            wb_flush_in_lock();
            g_wb_cur = prev_wb;
            if (core_diag_on()) core_wait_report(t, t->cwait_ns);
            g_wb_cur = wb;
            reported = 1;
        }
    }
#else
    core_enqueue(t);
    if (core_migrate(t)) {
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb->n) wb_flush(wb);
        return;
    }
    int reported = 0;
    for (;;) {
        if (t->cur_core >= 0) {
            g_wb_cur = prev_wb;
            pthread_mutex_unlock(&G);
            if (wb->n) wb_flush(wb);
            return;
        }
        int kick = totk_kick(t) && totk_ap_on();
        int64_t wait_ns = kick ? 1000000LL : (!reported && core_diag_on() && g_core_reports < 400) ? CORE_DIAG_NS : -1LL;
        uint32_t seq = (__atomic_load_n(&t->park_seq, __ATOMIC_RELAXED) + 1) | 1u;
        __atomic_store_n(&t->park_seq, seq, __ATOMIC_RELEASE);
        t->park_mode = 2;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb->n) wb_flush(wb);
        int prc = park_wait(t, seq, wait_ns);
        if (__atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE) >= 0) return;
        pthread_mutex_lock(&G);
        g_wb_cur = wb;
        t->park_mode = 0;
        if (t->cur_core >= 0) continue;
        if (!sched_opt_on() || (prc != 0 && prc != ETIMEDOUT)) {
            wb_flush_in_lock(); g_wb_cur = NULL; core_take(t); g_wb_cur = prev_wb; pthread_mutex_unlock(&G);
            return;
        }
        if (!reported && core_diag_on() && w0 && now_ns() - w0 >= CORE_DIAG_NS) {
            wb_flush_in_lock();
            g_wb_cur = prev_wb;
            core_wait_report(t, w0);
            g_wb_cur = wb;
            reported = 1;
        }
    }
#endif
}
#endif
static thr_t *me_or_null(void) { return g_keythr ? pthread_getspecific(g_keythr) : NULL; }
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
/* Odyssey's audio thread can spin on IsMemoryPoolAttached without an SVC while the renderer update that completes
   the detach waits for its virtual core. Horizon's scheduler preempts at once; here a watcher interrupts a
   core owner that a higher-priority waiter has been waiting on for 2 ms. The signal handler gives the core up only when
   the thread was interrupted in guest code (inside a loaded module), where it holds no host lock; elsewhere it gives it
   up at its next SVC as before. Guest threads run their handlers on their own signal stack (loader.c). */
#define CORE_PREEMPT_NS 2000000
#define CORE_PREEMPT_SIGNAL SIGUSR2
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
static void core_preempt_handler(int sig, siginfo_t *info, void *ctx) {
    (void)sig; (void)info; int saved = errno;
    thr_t *t = me_or_null(); const char *name; uint64_t off;
    uint64_t pc = arm_thread_state64_get_pc(((ucontext_t *)ctx)->uc_mcontext->__ss);
    if (t && t->cur_core >= 0 && runtime_module_offset(pc, &name, &off)) {
        pthread_mutex_lock(&G); if (t->preempt && t->cur_core >= 0) { ACNH_CORE_EV(t, t->cur_core, 'X'); t->preempt = 0; core_put(t); core_take(t); } else t->kicked = 0; pthread_mutex_unlock(&G);
    } else if (t) t->kicked = 0;   /* host code: the next SVC checkpoint gives the core up */
    errno = saved;
}
static void *core_watch(void *arg) {
    (void)arg;
    for (;;) {
        struct timespec d = {0, 1000000}; nanosleep(&d, NULL);
        pthread_mutex_lock(&G); uint64_t now = now_ns();
        for (thr_t *w = g_core_wait; w; w = w->cnext) if (now - w->cwait_ns > CORE_STARVE_NS)   /* a starving waiter: preempt an owner of one of its cores */
            for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i]; if (o && core_allowed(w, i) && !o->preempt) { o->preempt = 1; o->preempt_ns = now - CORE_PREEMPT_NS - 1; break; } }
        for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
            if (o && o->preempt && !o->kicked && now - o->preempt_ns > CORE_PREEMPT_NS) { o->kicked = 1; (void)pthread_kill(o->pt, CORE_PREEMPT_SIGNAL); } }
        pthread_mutex_unlock(&G);
    }
    return NULL;
#elif defined(GAME_KIRBY)
/* Odyssey's audio thread can spin on IsMemoryPoolAttached without an SVC while the renderer update that completes
   the detach waits for its virtual core. Horizon's scheduler preempts at once; here a watcher interrupts a
   core owner that a higher-priority waiter has been waiting on for 2 ms. The signal handler gives the core up only when
   the thread was interrupted in guest code (inside a loaded module), where it holds no host lock; elsewhere it gives it
   up at its next SVC as before. Guest threads run their handlers on their own signal stack (loader.c). */
#define CORE_PREEMPT_NS 2000000
#define CORE_PREEMPT_SIGNAL SIGUSR2
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
static void core_preempt_handler(int sig, siginfo_t *info, void *ctx) {
    (void)sig; (void)info; int saved = errno;
    thr_t *t = me_or_null(); const char *name; uint64_t off;
    uint64_t pc = arm_thread_state64_get_pc(((ucontext_t *)ctx)->uc_mcontext->__ss);
    if (t && t->cur_core >= 0 && runtime_module_offset(pc, &name, &off)) {
        pthread_mutex_lock(&G); if (t->preempt && t->cur_core >= 0) { t->preempt = 0; core_put(t); core_take(t); } else t->kicked = 0; pthread_mutex_unlock(&G);
    } else if (t) t->kicked = 0;   /* host code: the next SVC checkpoint gives the core up */
    errno = saved;
}
static void *core_watch(void *arg) {
    (void)arg;
    for (;;) {
        struct timespec d = {0, 1000000}; nanosleep(&d, NULL);
        pthread_mutex_lock(&G); uint64_t now = now_ns();
        for (thr_t *w = g_core_wait; w; w = w->cnext) if (now - w->cwait_ns > CORE_STARVE_NS)   /* a starving waiter: preempt an owner of one of its cores */
            for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i]; if (o && core_allowed(w, i) && !o->preempt) { o->preempt = 1; o->preempt_ns = now - CORE_PREEMPT_NS - 1; break; } }
        for (int i = 0; i < NCORE; i++) { thr_t *o = g_core_owner[i];
            if (o && o->preempt && !o->kicked && now - o->preempt_ns > CORE_PREEMPT_NS) { o->kicked = 1; (void)pthread_kill(o->pt, CORE_PREEMPT_SIGNAL); } }
        pthread_mutex_unlock(&G);
    }
    return NULL;
#else
#ifdef GAME_BOTW
int runtime_guest_code_pc(uint64_t pc);              // loader.c
static void preempt_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    thr_t *t = me_or_null();
    if (t) __atomic_store_n(&t->ap_sig_ns, 0, __ATOMIC_RELEASE);   // handled: core_kick may signal it again
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) || __atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE) < 0) return;
    uint64_t pc = (uint64_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    uintptr_t tp; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tp));
    if (!runtime_hle_tsd_off || !*(volatile uintptr_t *)(tp + runtime_hle_tsd_off) || !runtime_guest_code_pc(pc)) {
        atomic_fetch_add_explicit(&g_preempt_refused, 1, memory_order_relaxed); return; }
    int saved = errno;
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    if (t->cur_core >= 0 && core_should_yield(t)) {
        g_preempt_async++;
        core_put(t);
        core_take_and_unlock(t, &wb, prev_wb);
    } else {
        t->preempt = 0;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
    }
#else
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); g_preempt_async++; }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
#endif
    errno = saved;
}
#endif
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX) || defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
static void thread_cpu_start(int seconds);   /* below, after the module names (runtime_describe_address) */
static void cpu_profile_start(int seconds);
#endif
/* "flag <name> <v>" lines for the scheduler (input.c, TOTK_INPUT_FILE); 1 when the name is one of these. */
int runtime_thread_flag(const char *name, int v) {
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX) || defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
    if (!strcmp(name, "thread_cpu")) { thread_cpu_start(v); return 1; }   /* every thread's CPU over the next v s (thread_cpu.h) */
    if (!strcmp(name, "cpu_profile")) { cpu_profile_start(v); return 1; }   /* and the functions it went to (thread_cpu.h cprof_*) */
#endif
    if (!strcmp(name, "yield_lock")) {   /* 1: a yield takes G every time, as before 2026-12-11; 0: only when a thread waits for a core */
        __atomic_store_n(&g_yield_lock, v != 0, __ATOMIC_RELAXED);
        fprintf(stderr, "[threads] [flag] yield_lock = %d (a yield takes the scheduler lock %s)\n", v != 0,
                v ? "every time" : "only when a thread waits for a core");
        return 1;
    }
#ifdef SCHED_OPT_SUPPORTED
    if (!strcmp(name, "sched_opt")) {   /* 1: out-of-lock futex wake + core morphing + fast paths; 0: legacy condvar path */
        atomic_store_explicit(&g_sched_opt, v != 0, memory_order_relaxed);
        fprintf(stderr, "[threads] [flag] sched_opt = %d (out-of-lock futex wake and core morphing: %s)\n",
                v != 0, v ? "on" : "off");
        return 1;
    }
#endif
#ifdef GAME_BOTW
    if (!strcmp(name, "kick_filter")) {
        atomic_store(&g_kick_filter, v != 0);
        fprintf(stderr, "[threads] [flag] kick_filter = %d (preemption signals to owners in a host function or with one pending: %s)\n",
                v != 0, v ? "not sent" : "sent");
        return 1;
    }
#else
    (void)name; (void)v;
#endif
    return 0;
#endif
}
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static void core_watch_init(void) {
    struct sigaction a = {0}; a.sa_sigaction = core_preempt_handler; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART; sigemptyset(&a.sa_mask);
    if (sigaction(CORE_PREEMPT_SIGNAL, &a, NULL)) runtime_fail("core preemption signal");
    pthread_t w; if (pthread_create(&w, NULL, core_watch, NULL)) runtime_fail("core preemption watcher");
    pthread_detach(w);
}
static void core_watch_start(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, core_watch_init); }
#endif
#endif
#endif
#endif
void runtime_thread_note_hle(unsigned i) { thr_t *t = me_or_null(); if (t) t->last_hle = (int)i + 1; }   // hle_stack.c, while tracing
uint32_t runtime_thread_current_handle(void) { thr_t *t = me_or_null(); return t ? t->handle : 0; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_DREAD)
int runtime_thread_current_priority(void) { thr_t *t = me_or_null(); return t ? __atomic_load_n(&t->prio, __ATOMIC_RELAXED) : -1; }   /* crash report */
#endif
#endif
#endif
// Host services that wait for other threads or the GPU give the core up around the wait (no host locks held).
int runtime_core_away(void) {
    thr_t *t = me_or_null(); if (!t || t->cur_core < 0) return 0;
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    core_put(t);
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb.n) wb_flush(&wb);
    return 1;
#else
    pthread_mutex_lock(&G); core_put(t); pthread_mutex_unlock(&G); return 1;
#endif
}
void runtime_core_back(int *away) {
    thr_t *t = me_or_null(); if (!*away || !t) return;
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    core_take_and_unlock(t, &wb, prev_wb);
#else
    pthread_mutex_lock(&G); core_take(t); pthread_mutex_unlock(&G);
#endif
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* A pass of a gated spin wait (patch_nso.py "Spin waits", registered builds only): a guest loop that polls memory until
   another thread changes it. On the Switch it fills only its own core; here it holds a virtual core that the thread it
   waits for, or a thread that one waits for, may need (Breath of the Wild 1.9.0's job queue, issue #480: workers at
   priority 44 polled until the main thread took its item, while priority 45-48 threads waited for their cores). A wait
   is a run of passes through the same loop with no SVC and at most SPIN_GAP_NS between them. Once a run has lasted
   TOTK_SPIN_HANDOFF_US (default 50 us) and a thread is queued for a virtual core, each pass gives the core to the waiter,
   whatever its priority, yields the host CPU and takes a core again (the job-queue hook of PR #621 did that on every
   pass of that one loop). Shorter waits (a lock held for a moment) keep the core: handing it over there made the next
   pass wait for a lower-priority thread's next SVC. TOTK_SPIN=0 keeps the core always (the gate's own cost only, A/B). */
#define SPIN_GAP_NS 20000ull
static _Atomic uint64_t g_spin_passes, g_spin_handoffs;
static int spin_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_SPIN"); v = !(e && !strcmp(e, "0")); } return v; }
static uint64_t spin_handoff_ns(void) { static int64_t v = -1; if (v < 0) { const char *e = getenv("TOTK_SPIN_HANDOFF_US"); v = (e ? atoll(e) : 50) * 1000; } return (uint64_t)v; }
static __thread uint64_t sw_head, sw_t0, sw_last, sw_nsvc;
void runtime_spin_wait(unsigned module, uint64_t head) {
    atomic_fetch_add_explicit(&g_spin_passes, 1, memory_order_relaxed);
    if (!spin_on()) return;
    thr_t *t = me_or_null(); if (!t || t->cur_core < 0) return;
    uint64_t now = now_ns(), key = head ^ ((uint64_t)module << 56);
    if (key != sw_head || t->nsvc != sw_nsvc || now - sw_last > SPIN_GAP_NS) { sw_head = key; sw_t0 = now; sw_nsvc = t->nsvc; }
    sw_last = now;
    if (now - sw_t0 < spin_handoff_ns() || !__atomic_load_n(&g_core_wait, __ATOMIC_RELAXED)) return;   // a racy look: a waiter missed now is seen at the next pass
    atomic_fetch_add_explicit(&g_spin_handoffs, 1, memory_order_relaxed);
    int away = runtime_core_away();
    sched_yield();
    runtime_core_back(&away);
    sw_last = now_ns();
}
uint64_t runtime_spin_passes(void) { return atomic_load_explicit(&g_spin_passes, memory_order_relaxed); }
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
/* A pass of a gated spin wait (patch_nso.py "Spin waits", registered builds only): a guest loop that polls memory until
   another thread changes it. On the Switch it fills only its own core; here it holds a virtual core that the thread it
   waits for, or a thread that one waits for, may need (Breath of the Wild 1.9.0's job queue, issue #480: workers at
   priority 44 polled until the main thread took its item, while priority 45-48 threads waited for their cores). A wait
   is a run of passes through the same loop with no SVC and at most SPIN_GAP_NS between them. Once a run has lasted
   TOTK_SPIN_HANDOFF_US (default 50 us) and a thread is queued for a virtual core, each pass gives the core to the waiter,
   whatever its priority, yields the host CPU and takes a core again (the job-queue hook of PR #621 did that on every
   pass of that one loop). Shorter waits (a lock held for a moment) keep the core: handing it over there made the next
   pass wait for a lower-priority thread's next SVC. TOTK_SPIN=0 keeps the core always (the gate's own cost only, A/B). */
#define SPIN_GAP_NS 20000ull
static _Atomic uint64_t g_spin_passes, g_spin_handoffs;
static int spin_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_SPIN"); v = !(e && !strcmp(e, "0")); } return v; }
static uint64_t spin_handoff_ns(void) { static int64_t v = -1; if (v < 0) { const char *e = getenv("TOTK_SPIN_HANDOFF_US"); v = (e ? atoll(e) : 50) * 1000; } return (uint64_t)v; }
static __thread uint64_t sw_head, sw_t0, sw_last, sw_nsvc;
void runtime_spin_wait(unsigned module, uint64_t head) {
    atomic_fetch_add_explicit(&g_spin_passes, 1, memory_order_relaxed);
    if (!spin_on()) return;
    thr_t *t = me_or_null(); if (!t || t->cur_core < 0) return;
    uint64_t now = now_ns(), key = head ^ ((uint64_t)module << 56);
    if (key != sw_head || t->nsvc != sw_nsvc || now - sw_last > SPIN_GAP_NS) { sw_head = key; sw_t0 = now; sw_nsvc = t->nsvc; }
    sw_last = now;
    if (now - sw_t0 < spin_handoff_ns() || !__atomic_load_n(&g_core_wait, __ATOMIC_RELAXED)) return;   // a racy look: a waiter missed now is seen at the next pass
    atomic_fetch_add_explicit(&g_spin_handoffs, 1, memory_order_relaxed);
    int away = runtime_core_away();
    sched_yield();
    runtime_core_back(&away);
    sw_last = now_ns();
}
uint64_t runtime_spin_passes(void) { return atomic_load_explicit(&g_spin_passes, memory_order_relaxed); }
#endif
#endif
#endif
#endif
// Preemption point at SVC entry: a higher-priority thread waits for this core.
void runtime_core_checkpoint(void) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    thr_t *t = me_or_null();
#ifdef GAME_BOTW
    /* Breath of the Wild (botw.md): the preempt flag is set when a waiter queues up, but a waiter's mask or priority can
       change while it waits; so at every SVC a core owner also looks at the queue itself (core_should_yield: Horizon's
       rule, see core_beats). */
    if (!t || t->cur_core < 0 || (!t->preempt && !__atomic_load_n(&g_core_wait, __ATOMIC_RELAXED))) return;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    return;
#else
    if (t && !t->hle_slot) totk_note_self(t);   // once, at its first SVC (its slots are set by then)
#endif
    if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    thr_t *t = me_or_null(); if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    thr_t *t = me_or_null(); if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    thr_t *t = me_or_null();
    /* Breath of the Wild (botw.md): the preempt flag is set when a waiter queues up, but a waiter's mask or priority can
       change while it waits; so at every SVC a core owner also looks at the queue itself (core_should_yield: Horizon's
       rule, see core_beats). */
    if (!t || t->cur_core < 0 || (!t->preempt && !__atomic_load_n(&g_core_wait, __ATOMIC_RELAXED))) return;
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
    return;
    if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    thr_t *t = me_or_null(); if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#else
#if defined(GAME_ACNH)
    thr_t *t = me_or_null(); if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); ACNH_CORE_EV(t, t->cur_core, 'X'); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#elif defined(GAME_KIRBY)
    thr_t *t = me_or_null(); if (!t || !t->preempt) return;
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#else
    thr_t *t = me_or_null();
#ifdef GAME_BOTW
    /* Breath of the Wild (botw.md): the preempt flag is set when a waiter queues up, but a waiter's mask or priority can
       change while it waits; so at every SVC a core owner also looks at the queue itself (core_should_yield: Horizon's
       rule, see core_beats). */
    if (t && !t->hle_slot) note_host_slot(t);   // once, at its first SVC (its slots are set by then): for core_kick
    if (!t || __atomic_load_n(&t->cur_core, __ATOMIC_RELAXED) < 0 || (!__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE) && !__atomic_load_n(&g_core_wait, __ATOMIC_RELAXED))) return;
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    if (t->cur_core >= 0 && core_should_yield(t)) {
        core_put(t);
        core_take_and_unlock(t, &wb, prev_wb);
        return;
    }
    t->preempt = 0;
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb.n) wb_flush(&wb);
#else
    pthread_mutex_lock(&G);
    if (t->cur_core >= 0 && core_should_yield(t)) { core_put(t); core_take(t); }
    else t->preempt = 0;
    pthread_mutex_unlock(&G);
#endif
    return;
#else
    if (t && !t->hle_slot) totk_note_self(t);   // once, at its first SVC (its slots are set by then)
    if (!t || !__atomic_load_n(&t->preempt, __ATOMIC_ACQUIRE)) return;
#ifdef SCHED_OPT_SUPPORTED
    volatile uint16_t *tlr = __atomic_load_n(&t->tlr16, __ATOMIC_ACQUIRE);
    if (sched_opt_on() && tlr && tlr[0x100 / 2]) { tlr[0x102 / 2] = 1; return; }   // preemption disabled: SVC 0x36 switches
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    if (t->cur_core >= 0 && (!sched_opt_on() || !totk_ap_on() || totk_should_yield(t))) {
        t->preempt = 0;
        core_put(t);
        core_take_and_unlock(t, &wb, prev_wb);
        return;
    }
    t->preempt = 0;
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb.n) wb_flush(&wb);
#else
    pthread_mutex_lock(&G); t->preempt = 0; core_put(t); core_take(t); pthread_mutex_unlock(&G);
#endif
#endif
#endif
#endif
#endif
#endif
}
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
int runtime_current_core(void) { thr_t *t = me_or_null(); if (!t) return -1; int c = atomic_load_explicit(&t->cur_core, memory_order_acquire); return c >= 0 ? c : t->core; }
#else
int runtime_current_core(void) { thr_t *t = me_or_null(); if (!t) return -1; int c = __atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE); return c >= 0 ? c : t->core; }
#endif

static int64_t block(thr_t *t,int kind,int64_t ns) {
    if (ns == 0) return block_inner(t, kind, ns);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    core_put(t); int64_t r = block_inner(t, kind, ns); core_take(t); return r;
#elif defined(GAME_WONDER)
    int tl = tl_on();
    if (tl) { uint64_t k = kind == 2 ? t->wkey : kind == 4 ? t->wh[0] : t->waddr; totk_tl(TLK_GW_IN, (uint64_t)kind << 56 | (k & 0x00ffffffffffffffull), t->last_lr); }
    core_put(t); int64_t r = block_inner(t, kind, ns);
    if (tl) totk_tl(TLK_GW_OUT, (uint64_t)kind, (uint64_t)r);
    core_take(t); return r;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    core_put(t); int64_t r = block_inner(t, kind, ns); core_take(t); return r;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    core_put(t); int64_t r = block_inner(t, kind, ns); core_take(t); return r;
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    core_put(t); int64_t r = block_inner(t, kind, ns); core_take(t); return r;
#else
    int tl = tl_on();
    if (tl) { uint64_t k = kind == 2 ? t->wkey : kind == 4 ? t->wh[0] : t->waddr; totk_tl(TLK_GW_IN, (uint64_t)kind << 56 | (k & 0x00ffffffffffffffull), t->last_lr); }
    core_put(t); int64_t r = block_inner(t, kind, ns);
    if (tl) totk_tl(TLK_GW_OUT, (uint64_t)kind, (uint64_t)r);
    core_take(t); return r;
#endif
#endif
#endif
#endif
}
#ifdef SCHED_OPT_SUPPORTED
/* Fused core_put + wait + core_take: parks outside G on t->park_seq (os_sync_wait_on_address) and returns with G
   unlocked and t holding a virtual core. When wake() assigns a core directly or morphs t into g_core_wait and
   core_grant() hands t a core later, t returns straight to guest code without ever re-acquiring G. */
static int64_t block_and_unlock(thr_t *t, int kind, int64_t ns, wake_batch_t *wb, wake_batch_t *prev_wb) {
    t->park_mode = 0;
    if (!sched_opt_on() || ns == 0 || (ns > 0 && dm_detclock_enabled())) {
        wb_flush_in_lock();
        g_wb_cur = NULL;
        core_cancel_wait(t);
        int64_t r = block(t, kind, ns);
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        return r;
    }
    int tl = tl_on();
    if (tl) { uint64_t k = kind == 2 ? t->wkey : kind == 4 ? t->wh[0] : t->waddr; totk_tl(TLK_GW_IN, (uint64_t)kind << 56 | (k & 0x00ffffffffffffffull), t->last_lr); }
    wait_link(t, kind);
    if (kind == 1 && t->waddr) pi_recheck_owner(t->waddr);
    core_cancel_wait(t);
    core_put(t);
    uint32_t seq = (__atomic_load_n(&t->park_seq, __ATOMIC_RELAXED) + 1) | 1u;
    __atomic_store_n(&t->park_seq, seq, __ATOMIC_RELEASE);
    t->park_mode = 1;
    uint64_t t_start = ns > 0 ? now_ns() : 0;
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb->n) wb_flush(wb);

    int rc = park_wait(t, seq, ns);
    if (__atomic_load_n(&t->woke, __ATOMIC_ACQUIRE)) {
        int64_t r = t->wres;
        if (tl) totk_tl(TLK_GW_OUT, (uint64_t)kind, (uint64_t)r);
        if (!cores_enabled() || __atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE) >= 0) return r;
        pthread_mutex_lock(&G);
        g_wb_cur = wb;
        core_take_and_unlock(t, wb, prev_wb);
        return r;
    }
    pthread_mutex_lock(&G);
    g_wb_cur = wb;
    if (t->woke) {
        int64_t r = t->wres;
        if (tl) totk_tl(TLK_GW_OUT, (uint64_t)kind, (uint64_t)r);
        core_take_and_unlock(t, wb, prev_wb);
        return r;
    }
    int cur_kind = t->wkind ? t->wkind : kind;
    wait_unlink(t);
    t->wkind = 0;
    t->park_mode = 0;
    if (rc != ETIMEDOUT) {
        /* Unexpected futex wait error (not ETIMEDOUT): preserve current wait kind/address (which may have
           transitioned condvar -> mutex via lock_acquire_for) and remaining timeout budget on legacy fallback. */
        int64_t rem_ns = ns;
        if (ns > 0) {
            uint64_t elapsed = now_ns() - t_start;
            rem_ns = elapsed >= (uint64_t)ns ? 0 : (int64_t)((uint64_t)ns - elapsed);
        }
        if (ns > 0 && rem_ns == 0) {
            if (tl) totk_tl(TLK_GW_OUT, (uint64_t)cur_kind, (uint64_t)R_TIMEOUT);
            core_take_and_unlock(t, wb, prev_wb);
            return R_TIMEOUT;
        }
        wb_flush_in_lock();
        g_wb_cur = NULL;
        core_cancel_wait(t);
        int64_t r = block_inner(t, cur_kind, rem_ns);
        if (tl) totk_tl(TLK_GW_OUT, (uint64_t)cur_kind, (uint64_t)r);
        core_take(t);
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        return r;
    }
    if (tl) totk_tl(TLK_GW_OUT, (uint64_t)cur_kind, (uint64_t)R_TIMEOUT);
    core_take_and_unlock(t, wb, prev_wb);
    return R_TIMEOUT;
}
/* WaitSynchronization inner park: releases virtual core once, parks outside G until signaled or timed out, then
   re-locks G (still without a virtual core) so WaitSynchronization can re-check sig_obj before taking a core once. */
static int64_t block_sync_wait_relock(thr_t *t, int64_t ns, wake_batch_t *wb, wake_batch_t *prev_wb) {
    int tl = tl_on();
    if (tl) totk_tl(TLK_GW_IN, (uint64_t)4 << 56 | (t->wh[0] & 0x00ffffffffffffffull), t->last_lr);
    wait_link(t, 4);
    core_cancel_wait(t);
    core_put(t);
    uint32_t seq = (__atomic_load_n(&t->park_seq, __ATOMIC_RELAXED) + 1) | 1u;
    __atomic_store_n(&t->park_seq, seq, __ATOMIC_RELEASE);
    t->park_mode = 3;
    uint64_t t_start = ns > 0 ? now_ns() : 0;
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb->n) wb_flush(wb);

    int rc = park_wait(t, seq, ns);
    pthread_mutex_lock(&G);
    g_wb_cur = wb;
    if (t->woke) {
        int64_t r = t->wres;
        if (tl) totk_tl(TLK_GW_OUT, 4, (uint64_t)r);
        return r;
    }
    wait_unlink(t);
    t->wkind = 0;
    t->park_mode = 0;
    if (rc != ETIMEDOUT) {
        int64_t rem_ns = ns;
        if (ns > 0) {
            uint64_t elapsed = now_ns() - t_start;
            rem_ns = elapsed >= (uint64_t)ns ? 0 : (int64_t)((uint64_t)ns - elapsed);
        }
        if (ns > 0 && rem_ns == 0) {
            if (tl) totk_tl(TLK_GW_OUT, 4, (uint64_t)R_TIMEOUT);
            return R_TIMEOUT;
        }
        wb_flush_in_lock();
        g_wb_cur = NULL;
        core_cancel_wait(t);
        int64_t r = block_inner(t, 4, rem_ns);
        g_wb_cur = wb;
        if (tl) totk_tl(TLK_GW_OUT, 4, (uint64_t)r);
        return r;
    }
    if (tl) totk_tl(TLK_GW_OUT, 4, (uint64_t)R_TIMEOUT);
    return R_TIMEOUT;
}
#endif
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
static _Atomic uint64_t g_block_ns_tot, g_block_ns_svc[256];
static _Atomic uint64_t g_b2_ns, g_b2_n, g_b3_ns, g_b3_n;   // worker 0x1002 / 0x1003 每帧阻塞时长（卡顿定位） | per-frame blocked time of workers 0x1002 / 0x1003 (stutter triage)
static _Atomic uint64_t g_main_block_ns, g_main_block_cnt, g_main_block_key, g_main_block_kind;
static _Atomic uint64_t g_main_to_n, g_main_wake_n;
static _Atomic uint64_t g_main_wake_lat_ns;
static _Atomic uint64_t g_core_wait_ns, g_core_wait_n;   // 主线程等虚拟核的时长/次数（卡顿定位） | main thread waiting for a virtual core (stutter triage)   // 主线程被唤醒到真正返回的延迟 | delay from the main thread being woken to actually returning   // 主线程的条件变量等待：超时返回 vs 被唤醒返回 | main thread condition-variable waits: timeout vs woken
#endif
#endif
static int64_t block_inner(thr_t *t, int kind, int64_t ns) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    t->wkind = kind; t->woke = 0; t->next = g_wait; g_wait = t; t->wseq = ++g_wseq;
    if (ns == 0) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#else
#if defined(GAME_PSV)
    t->wkind = kind; t->woke = 0; t->next = g_wait; g_wait = t; t->wseq = ++g_wseq; t->wait_ns = now_ns();
    if (ns == 0) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#elif defined(GAME_PLA)
    t->wkind = kind; t->woke = 0; t->next = g_wait; g_wait = t; t->wseq = ++g_wseq; t->wait_ns = now_ns();
    if ((t->handle == 0x1001 || t->handle == 0x1002 || t->handle == 0x1003) && kind) { static _Atomic uint64_t nb; if ((atomic_fetch_add(&nb, 1) % 120) == 0)
        if (triage_on()) fprintf(stderr, "[totk] blk h=%#x kind=%d addr=%#llx key=%#llx holds_lock=%d\n", t->handle, kind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->lock_acq ? 1 : 0); }
    if (ns == 0) { wait_unlink(t); t->wkind = 0; if (t->handle == 0x1001) atomic_fetch_add(&g_main_to_n, 1); return R_TIMEOUT; }
#else
#ifdef SCHED_OPT_SUPPORTED
    wait_link(t, kind);
    if (kind == 1 && t->waddr) pi_recheck_owner(t->waddr);
#else
    t->wkind = kind; t->woke = 0; t->next = g_wait; g_wait = t; t->wseq = ++g_wseq;
#endif
    if (ns == 0) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#endif
#endif
    struct timespec dl;
    int det_wait = ns > 0 && dm_detclock_enabled();
    uint64_t guest_deadline = det_wait ? guest_ns() + (uint64_t)ns : 0;
    if (ns > 0 && !det_wait) { clock_gettime(CLOCK_REALTIME, &dl); dl.tv_sec += ns / 1000000000; dl.tv_nsec += ns % 1000000000;
                  if (dl.tv_nsec >= 1000000000) { dl.tv_sec++; dl.tv_nsec -= 1000000000; } }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
    uint64_t bt0 = now_ns();
#endif
#endif
    while (!t->woke) {
        int rc;
#ifdef SCHED_OPT_SUPPORTED
        wb_flush_in_lock();
#endif
        if (det_wait) {
            uint64_t now = guest_ns();
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
            if (now >= guest_deadline) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#else
#if defined(GAME_PLA)
            if (now >= guest_deadline) { wait_unlink(t); t->wkind = 0; if (t->handle == 0x1001) atomic_fetch_add(&g_main_to_n, 1); return R_TIMEOUT; }
#else
            if (now >= guest_deadline) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#endif
#endif
            (void)(guest_deadline - now);
            rc = pthread_cond_wait(&t->cv, &G);
        } else rc = ns > 0 ? pthread_cond_timedwait(&t->cv, &G, &dl) : pthread_cond_wait(&t->cv, &G);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
        if (rc == ETIMEDOUT && !t->woke && (!det_wait || guest_ns() >= guest_deadline)) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#else
#if defined(GAME_PLA)
        if (rc == ETIMEDOUT && !t->woke && (!det_wait || guest_ns() >= guest_deadline)) { wait_unlink(t); t->wkind = 0; if (t->handle == 0x1001) atomic_fetch_add(&g_main_to_n, 1); return R_TIMEOUT; }
#else
        if (rc == ETIMEDOUT && !t->woke && (!det_wait || guest_ns() >= guest_deadline)) { wait_unlink(t); t->wkind = 0; return R_TIMEOUT; }
#endif
#endif
    }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
    { uint64_t d0 = now_ns() - bt0; static _Atomic uint64_t nrep2; if (d0 > 5000000ull && t->wkind == 0 && t->lock_owner && (atomic_fetch_add(&nrep2,1) % 40 == 0))
        if (triage_on()) fprintf(stderr, "[totk] long-wait h=%#x waits for lock owner=%#x %.1f ms\n", t->handle, (unsigned)t->lock_owner, (double)d0 / 1e6); }
    { uint64_t tn = now_ns(); if (t->handle == 0x1001 && t->woke && t->wake_ns) atomic_fetch_add(&g_main_wake_lat_ns, tn - t->wake_ns);
      if (t->woke && t->wake_ns) { uint64_t L = tn - t->wake_ns; atomic_fetch_add(&g_all_lat_ns, L); atomic_fetch_add(&g_all_lat_n, 1);
          uint64_t mx = atomic_load(&g_all_lat_max); if (L > mx) atomic_store(&g_all_lat_max, L); } }
    { static uint64_t nrep; if (++nrep % 300 == 0 && triage_on()) { uint64_t an = atomic_exchange(&g_all_lat_n, 0), ans = atomic_exchange(&g_all_lat_ns, 0), amx = atomic_exchange(&g_all_lat_max, 0);
        fprintf(stderr, "[totk] wake-lat(300): %llu wakes, avg %.3f ms, max %.3f ms\n", (unsigned long long)an, an ? (double)ans / (double)an / 1e6 : 0.0, (double)amx / 1e6); } }
    { uint64_t d = now_ns() - bt0; atomic_fetch_add(&g_block_ns_tot, d); atomic_fetch_add(&g_block_ns_svc[(unsigned)t->last_svc & 0xff], d);
      if (t->handle == 0x1002) { atomic_fetch_add(&g_b2_ns, d); atomic_fetch_add(&g_b2_n, 1); }
      if (t->handle == 0x1003) { atomic_fetch_add(&g_b3_ns, d); atomic_fetch_add(&g_b3_n, 1); }
      if (t->handle == 0x1001 && t->woke) atomic_fetch_add(&g_main_wake_n, 1);
      if (t->handle == 0x1001) { atomic_fetch_add(&g_main_block_ns, d); atomic_fetch_add(&g_main_block_cnt, 1); atomic_store(&g_main_block_key, t->wkey); atomic_store(&g_main_block_kind, (uint64_t)(unsigned)t->wkind); } }
#endif
#endif
    return t->wres;
#if defined(GAME_ORI)
}

// ---------- Thread activity: 0x32 SetThreadActivity, 0x33 GetThreadContext3 ----------
/* Unity's garbage collector (Ori and the Blind Forest) stops the world with nn::os::SuspendThread: SetThreadActivity
   (handle, 1) returns once the thread runs no guest code, GetThreadContext3 then reads its registers, and activity 0
   lets it go (mesosphere KThread::SetActivity / GetThreadContext3). A thread stops where it is:
     in an SVC (svc_regs, set around the gate's dispatch): already stopped, like a Horizon thread in the kernel; it parks
       at the SVC's exit. Its context is x19..x28, fp, lr, sp and pc at the svc; mesosphere copies only those for a thread
       calling an SVC, the other registers read 0.
     in guest code: SIGUSR2 parks it in core_preempt_handler, with its full register state.
     in a host function called from guest code: it cannot be held there, so it is signalled again every millisecond until
       it is back in guest code or in an SVC. */
#define PARK_GUEST 1
#define PARK_SVC 2
#define PARK_START 3
extern pthread_key_t runtime_keys[8];   // loader.c: [0] guest x18 (K18), [1] guest TPIDR_EL0 (KTLS)
static pthread_cond_t g_parked_cv = PTHREAD_COND_INITIALIZER;
static uint64_t tsd_slot(const thr_t *t, int k) { return t->tp ? *(volatile uint64_t *)(t->tp + runtime_keys[k] * 8) : 0; }
static void park(thr_t *t, int where) {   // holding G: stay stopped, with the core given up, while the pause lasts
    t->parked = where; pthread_cond_broadcast(&g_parked_cv);
    core_put(t);
    while (t->pause) pthread_cond_wait(&t->cv, &G);
    t->parked = 0; core_take(t);
}
static void park_in_guest(thr_t *t, ucontext_t *u) {   // holding G, in the SIGUSR2 handler, t interrupted in guest code
    struct guest_ctx *c = &t->ctx; const struct __darwin_arm_thread_state64 *s = &u->uc_mcontext->__ss;
    memset(c, 0, sizeof *c);
    for (int i = 0; i < 29; i++) c->x[i] = s->__x[i];
    c->x[18] = tsd_slot(t, 0);   // the host x18 is Darwin's; the guest's lives in a TSD slot
    c->fp = s->__fp; c->lr = s->__lr; c->sp = s->__sp; c->pc = s->__pc; c->pstate = s->__cpsr;
    memcpy(c->v, u->uc_mcontext->__ns.__v, sizeof c->v); c->fpsr = u->uc_mcontext->__ns.__fpsr; c->fpcr = u->uc_mcontext->__ns.__fpcr;
    c->tpidr = tsd_slot(t, 1);
    park(t, PARK_GUEST);
}
static void ctx_of(const thr_t *t, struct guest_ctx *c) {   // holding G; t is paused and stopped
    memset(c, 0, sizeof *c);
    const uint64_t *r = t->svc_regs;
    if (t->exited) return;
    if (t->parked == PARK_GUEST) { *c = t->ctx; return; }
    if (!t->started || t->parked == PARK_START) { c->x[0] = t->arg; c->sp = t->stack_top; c->pc = t->entry; return; }
    if (!r) return;
    /* gate.S frame: x0..x30 at 0, q0..q31 at 256, nzcv / fpsr / fpcr at 768, at 800 the guest sp after the gate's x16/x17
       push; above that the gate block's x29/x30 pair (patch_nso.py site_gate), then the sp of the svc */
    uint64_t block = r[100] + 16;
    for (int i = 19; i < 29; i++) c->x[i] = r[i];
    c->fp = r[29]; c->lr = ((const uint64_t *)(uintptr_t)block)[1]; c->sp = block + 16; c->pc = t->svc_pc;
    c->pstate = (uint32_t)r[96]; memcpy(c->v, r + 32, sizeof c->v); c->fpsr = (uint32_t)r[97]; c->fpcr = (uint32_t)r[98];
    c->tpidr = tsd_slot(t, 1);
}
static void pause_until_stopped(thr_t *me, thr_t *t) {   // holding G; t->pause is set
    core_watch_start();   // installs the SIGUSR2 handler
    core_put(me);
    uint64_t t0 = now_ns(); int said = 0;
    while (!t->exited && t->started && !t->parked && !t->svc_regs) {
        pthread_kill(t->pt, CORE_PREEMPT_SIGNAL);
        struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl); dl.tv_nsec += 1000000; if (dl.tv_nsec >= 1000000000) { dl.tv_sec++; dl.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&g_parked_cv, &G, &dl);
        if (!said && now_ns() - t0 > 1000000000) { said = 1; fprintf(stderr, "[totk-thread] SetThreadActivity: thread %#x still not stopped after 1 s (in host code outside an SVC)\n", t->handle); }
    }
    core_take(me);
}
// Gate dispatch (loader.c) brackets every SVC: the thread counts as stopped inside it and parks on the way out.
uint64_t *runtime_thread_svc_enter(uint64_t *regs, uint64_t pc) {
    thr_t *t = me_or_null(); if (!t) return NULL;
    uint64_t *prev = t->svc_regs; t->svc_pc = pc; t->svc_regs = regs; return prev;   // prev: an SVC made from host code inside an SVC
}
void runtime_thread_svc_exit(uint64_t *regs, uint64_t *prev) {
    thr_t *t = me_or_null(); if (!t) return;
    for (;;) {
        if (t->pause) { pthread_mutex_lock(&G); if (t->pause) park(t, PARK_SVC); pthread_mutex_unlock(&G); }
        t->svc_regs = prev;
        if (prev || !t->pause) return;   // still inside the outer SVC, or no pause raced with leaving
        t->svc_regs = regs;              // a pause came as this SVC was left: its pauser may count it as stopped here
    }
#endif
}

// ---------- 锁 ----------
// ---------- Locks ----------
static inline uint32_t ld32(uint64_t a) { return __atomic_load_n((uint32_t *)a, __ATOMIC_SEQ_CST); }
static inline void st32(uint64_t a, uint32_t v) { __atomic_store_n((uint32_t *)a, v, __ATOMIC_SEQ_CST); }
static inline int cas32(uint64_t a, uint32_t *exp, uint32_t v) { return __atomic_compare_exchange_n((uint32_t *)a, exp, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }

#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
/* A thread's lock tag is its own handle (the SDK reads it from the ThreadType at TLR+0x1f8). Any other tag means two
   threads can believe they hold the same mutex (a tag of 0 reads as "free"): logged (holding G). */
static uint64_t g_bad_tags;
static void tag_check(const thr_t *t, uint32_t tag, const char *what, uint64_t addr) {
    if (tag == t->handle) return;
    if (g_bad_tags++ < 40) fprintf(stderr, "[threads] %s by thread %#x with tag %#x (not its handle) on %#llx\n", what, t->handle, tag, (unsigned long long)addr);
}
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* A thread's lock tag is its own handle (the SDK reads it from the ThreadType at TLR+0x1f8). Any other tag means two
   threads can believe they hold the same mutex (a tag of 0 reads as "free"): logged (holding G). */
static uint64_t g_bad_tags;
static void tag_check(const thr_t *t, uint32_t tag, const char *what, uint64_t addr) {
    if (tag == t->handle) return;
    if (g_bad_tags++ < 40) fprintf(stderr, "[threads] %s by thread %#x with tag %#x (not its handle) on %#llx\n", what, t->handle, tag, (unsigned long long)addr);
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#ifdef GAME_BOTW
/* A thread's lock tag is its own handle (the SDK reads it from the ThreadType at TLR+0x1f8). Any other tag means two
   threads can believe they hold the same mutex (a tag of 0 reads as "free"): logged (holding G). */
static uint64_t g_bad_tags;
static void tag_check(const thr_t *t, uint32_t tag, const char *what, uint64_t addr) {
    if (tag == t->handle) return;
    if (g_bad_tags++ < 40) fprintf(stderr, "[threads] %s by thread %#x with tag %#x (not its handle) on %#llx\n", what, t->handle, tag, (unsigned long long)addr);
}
#endif
#endif
#endif
#endif
#endif
// 释放 addr 处的锁：交给等在它上面的第一个线程，或清零（持 G）
// Release the lock at addr: hand it to the first thread waiting on it, or clear it to zero (holding G)
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
static _Atomic uint64_t g_lk_ns[8], g_lk_n[8]; static uint64_t g_lk_addr[8];
#endif
#endif
static void lock_handoff(uint64_t addr) {
#ifdef SCHED_OPT_SUPPORTED
    thr_t *w = NULL; int cnt = 0;
    for (thr_t *t = g_wbucket[wait_hash(addr)]; t; t = t->bnext) {
        if (t->wkind != 1 || t->waddr != addr) continue;
        cnt++;
        if (!w || t->prio < w->prio || (t->prio == w->prio && t->wseq < w->wseq)) w = t;
    }
    if (!w) { st32(addr, 0); return; }
    st32(addr, w->wtag | (cnt > 1 ? WAITERS_BIT : 0));
    wake(w, 0);
#else
    thr_t *w = pick(1, addr); int more = 0;
    if (!w) { st32(addr, 0); return; }
    for (thr_t *t = g_wait; t; t = t->next) if (t != w && t->wkind == 1 && t->waddr == addr) { more = 1; break; }
    st32(addr, w->wtag | (more ? WAITERS_BIT : 0));
    wake(w, 0);
#endif
}
// 让 t 去拿 addr 处的锁：空闲就直接拿到并唤醒，否则置等待者位并转为锁等待（持 G）
// Make t take the lock at addr: if free, it gets it directly and is woken, otherwise set the waiters bit and turn into a lock wait (holding G)
static void lock_acquire_for(thr_t *t, uint64_t addr, uint32_t tag) {
    uint32_t v = ld32(addr);
    for (;;) {
        if (v == 0) { if (cas32(addr, &v, tag)) { wake(t, 0); return; } continue; }
        if (cas32(addr, &v, v | WAITERS_BIT)) break;
    }
#ifdef SCHED_OPT_SUPPORTED
    wait_bucket_unlink(t);
    t->wkind = 1; t->waddr = addr; t->wtag = tag;      // 仍在 g_wait 里，改为锁等待 | Still in g_wait, changed to a lock wait
    t->wseq = ++g_wseq;                                  // 内核把它新插进锁持有者的等待队列：同优先级排在已有锁等待者之后 | The kernel inserts it anew into the lock owner's wait queue: at equal priority it goes after the existing lock waiters
    wait_bucket_link(t, 1);
    pi_recheck_owner(addr);
#else
    t->wkind = 1; t->waddr = addr; t->wtag = tag;      // 仍在 g_wait 里，改为锁等待 | Still in g_wait, changed to a lock wait
    t->wseq = ++g_wseq;                                  // 内核把它新插进锁持有者的等待队列：同优先级排在已有锁等待者之后 | The kernel inserts it anew into the lock owner's wait queue: at equal priority it goes after the existing lock waiters
#endif
}

// ---------- 线程 ----------
// ---------- Threads ----------
extern void dm_thread_enter(uint64_t entry, uint64_t arg, uint64_t sp,uint64_t *host_context);
extern _Noreturn void runtime_thread_leave(const uint64_t *host_context,void *arg,void(*fn)(void *));   // entry.S
uint32_t (*dm_thread_tick_fn)(void);   // 取当前游戏拍；diag.c 初始化时登记（单测不登记，拍号记 0） | Gets the current game tick; registered when diag.c initializes (unit tests do not register it, the tick number is recorded as 0)
void crash_thread_init(void);
void guest_thread_init(void);   // thread.c：每线程 TSD 槽（门、x18、TLS、TLR）唯一设置点 | thread.c: the single place that sets the per-thread TSD slots (gate, x18, TLS, TLR)
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_TMNT)
void tmnt_graphics_owner_thread_exit(void);
#endif
#endif
__attribute__((weak)) void runtime_hle_stack_set(uintptr_t top) { (void)top; }   // standalone thread probe: no host-stack switch
static void *thread_main(void *p) {
    thr_t *t = p;
    pthread_setspecific(g_keythr, t);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    qos_class_t qc = QOS_CLASS_UNSPECIFIED; int rp = 0;
    pthread_get_qos_class_np(pthread_self(), &qc, &rp); t->qos = (uint32_t)qc;

    guest_thread_init();
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    pthread_mutex_lock(&G);
    while (!t->started || g_guest_start_blocked)
        pthread_cond_wait(t->started ? &g_guest_start_cv : &t->cv, &G);
    t->mport = pthread_mach_thread_np(pthread_self());
    core_take(t); pthread_mutex_unlock(&G);
    { volatile char marker = 0; runtime_hle_stack_set((uintptr_t)&marker - 1024); }   // host services of this thread run below this frame
#elif defined(GAME_ORI)
    pthread_mutex_lock(&G); __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(t->tp));
    while (!t->started || g_guest_start_blocked)
        pthread_cond_wait(t->started ? &g_guest_start_cv : &t->cv, &G);
    t->mport = pthread_mach_thread_np(pthread_self());
    if (t->pause) park(t, PARK_START);   // started while paused
    core_take(t); pthread_mutex_unlock(&G);
    { volatile char marker = 0; runtime_hle_stack_set((uintptr_t)&marker - 1024); }   // host services of this thread run below this frame
#else
#ifdef SCHED_OPT_SUPPORTED
    {
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
        while (!t->started || g_guest_start_blocked) {
            wb_flush_in_lock();
            pthread_cond_wait(t->started ? &g_guest_start_cv : &t->cv, &G);
        }
        t->mport = pthread_mach_thread_np(pthread_self());
        core_take_and_unlock(t, &wb, prev_wb);
    }
#else
    pthread_mutex_lock(&G);
    while (!t->started || g_guest_start_blocked)
        pthread_cond_wait(t->started ? &g_guest_start_cv : &t->cv, &G);
    t->mport = pthread_mach_thread_np(pthread_self());
    core_take(t); pthread_mutex_unlock(&G);
#endif
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    { volatile char marker = 0; runtime_hle_stack_set((uintptr_t)&marker - 1024); }   // host services of this thread run below this frame
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    { volatile char marker = 0; runtime_hle_stack_set((uintptr_t)&marker - 1024); }   // host services of this thread run below this frame
#else
#if defined(GAME_ACNH)
    { volatile char marker = 0; runtime_hle_stack_set((uintptr_t)&marker - 1024); ACNH_NOTE_HLE_TOP(t, (uintptr_t)&marker - 1024); }   // host services of this thread run below this frame
#else
    { volatile char marker = 0; runtime_hle_stack_set((uintptr_t)&marker - 1024); }   // host services of this thread run below this frame
#endif
#endif
#endif
#endif
    dm_thread_enter(t->entry, t->arg, t->stack_top,t->host_context);   // 不返回：客体须经 ExitThread 退出 | Does not return: the guest must exit through ExitThread
    die("客体线程入口返回");
}
/* Seal new guest-thread entry in thread_main() and Mach-suspend all already-started guest threads under G.
   Lock order: callers that also hold services.c's memory_lock must acquire memory_lock BEFORE calling
   runtime_guest_freeze_begin() (threads.c never acquires memory_lock). Returns suspended port count or -1. */
int runtime_guest_freeze_begin(unsigned *ports, int max) {
    if (!ports || max <= 0) return -1;
    const mach_port_t self = pthread_mach_thread_np(pthread_self());
    int n = 0;
    pthread_mutex_lock(&G);
    g_guest_start_blocked++;
    for (thr_t *t = g_all; t; t = t->all) {
        if (!t->started || t->exited || !t->mport || t->mport == self) continue;
        if (n >= max) {
            for (int i = n - 1; i >= 0; i--) (void)thread_resume(ports[i]);
            if (--g_guest_start_blocked == 0) pthread_cond_broadcast(&g_guest_start_cv);
            pthread_mutex_unlock(&G);
            return -1;
        }
        kern_return_t kr = thread_suspend(t->mport);
        if (kr == KERN_SUCCESS) {
            ports[n++] = t->mport;
        } else if (kr != KERN_TERMINATED && kr != KERN_INVALID_ARGUMENT) {
            for (int i = n - 1; i >= 0; i--) (void)thread_resume(ports[i]);
            if (--g_guest_start_blocked == 0) pthread_cond_broadcast(&g_guest_start_cv);
            pthread_mutex_unlock(&G);
            return -1;
        }
    }
    pthread_mutex_unlock(&G);
    return n;
}
/* Resume all Mach-suspended guest ports first (before touching G), then unseal new guest-thread entry. */
void runtime_guest_freeze_end(const unsigned *ports, int nports) {
    for (int i = nports - 1; i >= 0; i--) (void)thread_resume(ports[i]);
    pthread_mutex_lock(&G);
    if (g_guest_start_blocked > 0 && --g_guest_start_blocked == 0)
        pthread_cond_broadcast(&g_guest_start_cv);
    pthread_mutex_unlock(&G);
}
static void thr_free(thr_t *t) {   // 持 G；从全部线程链摘下并释放 | Holding G; unlink from the all-threads chain and free
    for (thr_t **p = &g_all; *p; p = &(*p)->all) if (*p == t) { *p = t->all; break; }
#ifdef SCHED_OPT_SUPPORTED
    thr_release_ref(t);
#else
    pthread_cond_destroy(&t->cv); free(t);
#endif
}

static _Noreturn void thread_exit_on_host(void *argument) {
    thr_t *t=argument;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_TMNT)
    tmnt_graphics_owner_thread_exit();
#endif
#endif
    t->exit_ns = now_ns(); t->exit_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
    // 这里不打日志：退出发生在客体线程自己的栈上（有的只有十几 KiB），带浮点的 printf 会把栈撑爆（真机冒烟：LibcurlResolver 退出时 SIGBUS，回溯 fprintf → __dtoa）。时刻只记下来，现场导出时再打
    // No logging here: the exit happens on the guest thread's own stack (some are only a dozen or so KiB), and a printf with floating point would blow the stack (real-device smoke test: SIGBUS when LibcurlResolver exits, backtrace fprintf → __dtoa). Only the time is recorded, and it is printed later in the state dump
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G);
    g_wb_cur = &wb;
    core_put(t);
    t->exited = 1;
    for (thr_t *w = g_wait; w; ) { thr_t *n = w->next; if (w->wkind == 4) wake(w, -1); w = n; }   // 同步等待者重查 | Synchronization waiters re-check
    pthread_setspecific(g_keythr, NULL);
    if (t->closed) thr_free(t);
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb.n) wb_flush(&wb);
#else
    pthread_mutex_lock(&G);
    core_put(t);
    t->exited = 1;
    for (thr_t *w = g_wait; w; ) { thr_t *n = w->next; if (w->wkind == 4) wake(w, -1); w = n; }   // 同步等待者重查 | Synchronization waiters re-check
    pthread_setspecific(g_keythr, NULL);
    if (t->closed) thr_free(t);
    pthread_mutex_unlock(&G);
#endif
    pthread_exit(NULL);
}
static _Noreturn void thread_exit(thr_t *t) {
 if(t->host_context[0])runtime_thread_leave(t->host_context,t,thread_exit_on_host);
 thread_exit_on_host(t);
}
void dm_thread_returned(void) { die("客体线程入口函数返回（Horizon 要求 ExitThread）"); }

// 主线程登记，返回其句柄（交给 nnosInitialize 作主线程句柄）
// Register the main thread and return its handle (passed to nnosInitialize as the main thread handle)
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV)
void runtime_cv_watchdog_start(void);
#endif
#endif
uint32_t svc_thread_main_init(void) {
    pthread_key_create(&g_keythr, NULL);
    thr_t *t = calloc(1, sizeof *t);
    pthread_cond_init(&t->cv, NULL);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
    t->started = 1; t->prio = 44; t->core = PROCESS_IDEAL_CORE; t->mask = 1u << PROCESS_IDEAL_CORE; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#else
    t->started = 1; t->prio = 44; t->core = 0; t->mask = 7; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    t->started = 1; t->prio = 44; t->core = 0; t->mask = 7; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    t->started = 1; t->prio = 44; t->core = 0; t->mask = 7; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    t->started = 1; t->prio = 44; t->core = PROCESS_IDEAL_CORE; t->mask = 1u << PROCESS_IDEAL_CORE; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
    t->started = 1; t->prio = 44; t->core = 0; t->mask = 7; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#elif defined(GAME_DREAD)
    /* As Horizon starts it: the npdm's main-thread priority, pinned to the process's default core. */
    t->started = 1; t->prio = runtime_npdm_main_priority(); t->core = runtime_npdm_default_core(); t->mask = 1ull << t->core; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    t->started = 1; t->prio = 44; t->core = 0; t->mask = 7; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#else
#ifdef GAME_BOTW
    t->started = 1; t->prio = 44; t->core = PROCESS_IDEAL_CORE; t->mask = 1u << PROCESS_IDEAL_CORE; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#else
    t->started = 1; t->prio = 44; t->core = 0; t->mask = ALL_CORES; t->pt = pthread_self(); t->mport = pthread_mach_thread_np(t->pt);
#endif
#endif
#endif
#endif
#endif
    t->cur_core = -1;
#ifdef SCHED_OPT_SUPPORTED
    t->heap_owned = 1;
    __atomic_store_n(&t->wake_refs, 1, __ATOMIC_RELAXED);
#endif
    pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; core_take(t); pthread_mutex_unlock(&G);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
    g_main_handle = t->handle;
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    g_main_handle = t->handle;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#ifdef GAME_BOTW
    g_main_handle = t->handle;
#endif
#endif
#endif
#endif
#endif
    pthread_setspecific(g_keythr, t);
#if defined(GAME_ORI)
    __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(t->tp));
#endif
    qos_class_t qc = QOS_CLASS_UNSPECIFIED; int rp = 0;
    pthread_get_qos_class_np(pthread_self(), &qc, &rp); t->qos = (uint32_t)qc;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV)
    runtime_cv_watchdog_start();
#endif
#endif
    return t->handle;
}

static _Atomic uint64_t g_main_yield_n, g_main_yield_ns;   // 只有客体主线程写；诊断行在同一线程读 | Written only by the guest main thread; the diagnostic line reads it on the same thread
void dm_main_yield_stats(uint64_t *n, uint64_t *ns) { *n = g_main_yield_n; *ns = g_main_yield_ns; }
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#define CORE_TABLE_NS 10000000000ull
static void core_table(void) {
    static _Atomic uint64_t last;
    if (!core_diag_on()) return;
    uint64_t now=now_ns(), previous=atomic_load_explicit(&last,memory_order_relaxed);
    if (previous && now-previous<CORE_TABLE_NS) return;
    enum { ROWS=256 };
    typedef struct { uint32_t handle; int prio, core, svc, active; uint64_t mask, held, wait, count, cpu; } row;
    row *rows=calloc(ROWS,sizeof *rows); if (!rows) return;
    pthread_mutex_lock(&G);
    now=now_ns(); previous=atomic_load_explicit(&last,memory_order_relaxed);
    if (previous && now-previous<CORE_TABLE_NS) { pthread_mutex_unlock(&G); free(rows); return; }
    double span=previous ? (now-previous)/1e6 : 0; atomic_store_explicit(&last,now,memory_order_relaxed); int n=0, truncated=0;
    for (thr_t *t=g_all;t;t=t->all) {
        uint64_t held=t->core_held_ns+(t->cur_core>=0 && t->core_since ? now-t->core_since : 0);
        uint64_t dh=held-t->core_held_prev, dw=t->core_wait_ns-t->core_wait_prev, dn=t->core_nwait-t->core_nwait_prev;
        t->core_held_prev=held; t->core_wait_prev=t->core_wait_ns; t->core_nwait_prev=t->core_nwait;
        uint64_t cpu=0; thread_basic_info_data_t bi; mach_msg_type_number_t count=THREAD_BASIC_INFO_COUNT;
        if (t->mport && thread_info(t->mport,THREAD_BASIC_INFO,(thread_info_t)&bi,&count)==KERN_SUCCESS)
            cpu=(uint64_t)(bi.user_time.seconds+bi.system_time.seconds)*1000000000ull+(uint64_t)(bi.user_time.microseconds+bi.system_time.microseconds)*1000ull;
        uint64_t dc=cpu>=t->cpu_prev_ns ? cpu-t->cpu_prev_ns : 0; t->cpu_prev_ns=cpu;
        if (span && dh<50000000ull && dw<5000000ull) continue;
        if (n==ROWS) { truncated=1; continue; }
        rows[n++]=(row){t->handle,t->prio,t->core,t->last_svc,t->cur_core>=0,t->mask,dh,dw,dn,dc};
    }
#ifndef GAME_BOTW
    uint64_t ap[7]={g_ap_kicks,__atomic_load_n(&g_ap_taken,__ATOMIC_RELAXED),__atomic_load_n(&g_ap_refused,__ATOMIC_RELAXED),
                    __atomic_load_n(&g_ap_deferred,__ATOMIC_RELAXED),g_ap_skip_host,g_ap_skip_disabled,g_ap_skip_recent};
    int ap_on=g_totk_ap==1;
#endif
    pthread_mutex_unlock(&G);
    fprintf(stderr,"[core-table] last %.0f ms; mask: bit 0-2 = virtual cores 0-2\n",span);
    { uint64_t sp = atomic_load_explicit(&g_spin_passes, memory_order_relaxed); if (sp) fprintf(stderr, "[core-table] spin-wait gate passes so far: %llu, core hand-offs %llu%s\n", (unsigned long long)sp, (unsigned long long)atomic_load_explicit(&g_spin_handoffs, memory_order_relaxed), spin_on() ? "" : " (TOTK_SPIN=0: the core is kept)"); }
#ifndef GAME_BOTW
    if (ap_on) fprintf(stderr,"[core-table] asynchronous preemption so far: %llu signals, %llu cores given up in the handler, %llu refused (host code), "
                       "%llu deferred to SVC 0x36; not signalled: %llu in a host function, %llu with preemption disabled, %llu signalled < 2 ms ago\n",
                       (unsigned long long)ap[0],(unsigned long long)ap[1],(unsigned long long)ap[2],(unsigned long long)ap[3],
                       (unsigned long long)ap[4],(unsigned long long)ap[5],(unsigned long long)ap[6]);
#endif
    for (int i=0;i<n;i++) { const row *r=&rows[i];
        fprintf(stderr,"[core-table]   thread %#x priority %d mask %#llx ideal %d: held %.0f ms (%.0f%%), cpu %.0f ms (%.0f%% of held), waited %.1f ms in %llu waits, last svc %#x%s\n",
            r->handle,r->prio,(unsigned long long)r->mask,r->core,r->held/1e6,span ? 100.0*(r->held/1e6)/span : 0,r->cpu/1e6,
            r->held ? 100.0*r->cpu/r->held : 0,r->wait/1e6,(unsigned long long)r->count,r->svc,r->active ? " (on a core now)" : "");
    }
    if (truncated) fputs("[core-table] more than 256 active rows; remaining rows omitted\n",stderr);
    free(rows);
}
/* For the frame TSV (hle_nvn.c @core_wait_ms / @core_wait_all_ms / @core_waits): the calling thread's and all guest
   threads' time waiting for a virtual core, and the number of waits. Called on the presenting thread once a frame. */
void dm_core_wait_stats(uint64_t *self_ns, uint64_t *all_ns, uint64_t *all_n) {
    core_table();
    *self_ns = *all_ns = *all_n = 0;
    if (!dm_wait_stats_enabled()) return;
    pthread_mutex_lock(&G);
    thr_t *me = me_or_null();
    *self_ns = me ? me->core_wait_ns : 0; *all_ns = g_core_wait_all_ns; *all_n = g_core_wait_all_n;
    pthread_mutex_unlock(&G);
}
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#elif defined(GAME_PLA)
/* 卡顿定位（临时）：客体线程在 block_inner（ArbitrateLock/条件变量/事件/同步等待）里阻塞的墙钟时长，按最后一条 SVC 归类 | Stutter triage (temporary): wall time guest threads block in block_inner (ArbitrateLock / condition variables / events / synchronization waits), bucketed by the last SVC */
void dm_block_take(uint64_t *tot, uint64_t *svc, uint64_t *svc_ns, uint64_t *main_ns, uint64_t *main_cnt, uint64_t *key, uint64_t *to_n, uint64_t *wake_n, uint64_t *lat_ns, uint64_t *sig_ns, uint64_t *sig_key, uint64_t *sig_from, uint64_t *sig_svc, uint64_t *self_svc, uint64_t *w2_ns, uint64_t *w2_n, uint64_t *w3_ns, uint64_t *w3_n) {
    *tot = atomic_exchange(&g_block_ns_tot, 0);
    *main_ns = atomic_exchange(&g_main_block_ns, 0); *main_cnt = atomic_exchange(&g_main_block_cnt, 0);
    *key = atomic_load(&g_main_block_key) ^ (atomic_load(&g_main_block_kind) << 56);
    *to_n = atomic_exchange(&g_main_to_n, 0); *wake_n = atomic_exchange(&g_main_wake_n, 0);
    *lat_ns = atomic_exchange(&g_main_wake_lat_ns, 0);
    *sig_ns = atomic_exchange(&g_main_sig_lat_ns, 0); *sig_key = atomic_load(&g_main_sig_key);
    *w2_ns = atomic_exchange(&g_b2_ns, 0); *w2_n = atomic_exchange(&g_b2_n, 0);
    *w3_ns = atomic_exchange(&g_b3_ns, 0); *w3_n = atomic_exchange(&g_b3_n, 0);
    *sig_from = atomic_load(&g_main_sig_from); *sig_svc = atomic_load(&g_main_sig_svc); *self_svc = atomic_load(&g_main_sig_selfsvc);
    uint64_t best = 0, besti = 0;
    for (unsigned i = 0; i < 256; i++) { uint64_t v = atomic_exchange(&g_block_ns_svc[i], 0); if (v > best) { best = v; besti = i; } }
    *svc = besti; *svc_ns = best;
}
/* 卡顿定位（临时）：客体线程在 SleepThread(ns>0) 里真正睡掉的时间与次数；逐帧由图形侧取走清零 | Stutter triage (temporary): time and count the guest threads really spend asleep in SleepThread(ns>0); the graphics side takes and clears them once per frame */
static _Atomic uint64_t g_sleep_ns_sum, g_sleep_cnt;
void dm_sleep_take(uint64_t *ns_out, uint64_t *n_out) {
    *ns_out = atomic_exchange(&g_sleep_ns_sum, 0);
    *n_out = atomic_exchange(&g_sleep_cnt, 0);
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#define CORE_TABLE_NS 10000000000ull
static void core_table(void) {
    static _Atomic uint64_t last;
    if (!core_diag_on()) return;
    uint64_t now=now_ns(), previous=atomic_load_explicit(&last,memory_order_relaxed);
    if (previous && now-previous<CORE_TABLE_NS) return;
    enum { ROWS=256 };
    typedef struct { uint32_t handle; int prio, core, svc, active; uint64_t mask, held, wait, count, cpu; } row;
    row *rows=calloc(ROWS,sizeof *rows); if (!rows) return;
    pthread_mutex_lock(&G);
    now=now_ns(); previous=atomic_load_explicit(&last,memory_order_relaxed);
    if (previous && now-previous<CORE_TABLE_NS) { pthread_mutex_unlock(&G); free(rows); return; }
    double span=previous ? (now-previous)/1e6 : 0; atomic_store_explicit(&last,now,memory_order_relaxed); int n=0, truncated=0;
    for (thr_t *t=g_all;t;t=t->all) {
        uint64_t held=t->core_held_ns+(t->cur_core>=0 && t->core_since ? now-t->core_since : 0);
        uint64_t dh=held-t->core_held_prev, dw=t->core_wait_ns-t->core_wait_prev, dn=t->core_nwait-t->core_nwait_prev;
        t->core_held_prev=held; t->core_wait_prev=t->core_wait_ns; t->core_nwait_prev=t->core_nwait;
        uint64_t cpu=0; thread_basic_info_data_t bi; mach_msg_type_number_t count=THREAD_BASIC_INFO_COUNT;
        if (t->mport && thread_info(t->mport,THREAD_BASIC_INFO,(thread_info_t)&bi,&count)==KERN_SUCCESS)
            cpu=(uint64_t)(bi.user_time.seconds+bi.system_time.seconds)*1000000000ull+(uint64_t)(bi.user_time.microseconds+bi.system_time.microseconds)*1000ull;
        uint64_t dc=cpu>=t->cpu_prev_ns ? cpu-t->cpu_prev_ns : 0; t->cpu_prev_ns=cpu;
        if (span && dh<50000000ull && dw<5000000ull) continue;
        if (n==ROWS) { truncated=1; continue; }
        rows[n++]=(row){t->handle,t->prio,t->core,t->last_svc,t->cur_core>=0,t->mask,dh,dw,dn,dc};
    }
#ifndef GAME_BOTW
    uint64_t ap[7]={g_ap_kicks,__atomic_load_n(&g_ap_taken,__ATOMIC_RELAXED),__atomic_load_n(&g_ap_refused,__ATOMIC_RELAXED),
                    __atomic_load_n(&g_ap_deferred,__ATOMIC_RELAXED),g_ap_skip_host,g_ap_skip_disabled,g_ap_skip_recent};
    int ap_on=g_totk_ap==1;
#else
    uint64_t ap[5]={g_preempt_kicks,g_preempt_async,atomic_load_explicit(&g_preempt_refused,memory_order_relaxed),g_kick_skip_host,g_kick_skip_pending};
    int ap_on=g_async_preempt==1;
#endif
    pthread_mutex_unlock(&G);
    fprintf(stderr,"[core-table] last %.0f ms; mask: bit 0-%d = virtual cores 0-%d\n",span,NCORE-1,NCORE-1);
    { uint64_t sp = atomic_load_explicit(&g_spin_passes, memory_order_relaxed); if (sp) fprintf(stderr, "[core-table] spin-wait gate passes so far: %llu, core hand-offs %llu%s\n", (unsigned long long)sp, (unsigned long long)atomic_load_explicit(&g_spin_handoffs, memory_order_relaxed), spin_on() ? "" : " (TOTK_SPIN=0: the core is kept)"); }
#ifndef GAME_BOTW
    if (ap_on) fprintf(stderr,"[core-table] asynchronous preemption so far: %llu signals, %llu cores given up in the handler, %llu refused (host code), "
                       "%llu deferred to SVC 0x36; not signalled: %llu in a host function, %llu with preemption disabled, %llu signalled < 2 ms ago\n",
                       (unsigned long long)ap[0],(unsigned long long)ap[1],(unsigned long long)ap[2],(unsigned long long)ap[3],
                       (unsigned long long)ap[4],(unsigned long long)ap[5],(unsigned long long)ap[6]);
#else
    if (ap_on) fprintf(stderr,"[core-table] asynchronous preemption so far: %llu signals, %llu cores given up in the handler, %llu refused (outside game code); "
                       "not signalled: %llu in a host function, %llu with a signal still pending%s\n",
                       (unsigned long long)ap[0],(unsigned long long)ap[1],(unsigned long long)ap[2],(unsigned long long)ap[3],
                       (unsigned long long)ap[4], kick_filter_on() ? "" : " (TOTK_KICK_FILTER=0)");
#endif
    for (int i=0;i<n;i++) { const row *r=&rows[i];
        fprintf(stderr,"[core-table]   thread %#x priority %d mask %#llx ideal %d: held %.0f ms (%.0f%%), cpu %.0f ms (%.0f%% of held), waited %.1f ms in %llu waits, last svc %#x%s\n",
            r->handle,r->prio,(unsigned long long)r->mask,r->core,r->held/1e6,span ? 100.0*(r->held/1e6)/span : 0,r->cpu/1e6,
            r->held ? 100.0*r->cpu/r->held : 0,r->wait/1e6,(unsigned long long)r->count,r->svc,r->active ? " (on a core now)" : "");
    }
    if (truncated) fputs("[core-table] more than 256 active rows; remaining rows omitted\n",stderr);
    free(rows);
}
/* For the frame TSV (hle_nvn.c @core_wait_ms / @core_wait_all_ms / @core_waits): the calling thread's and all guest
   threads' time waiting for a virtual core, and the number of waits. Called on the presenting thread once a frame. */
void dm_core_wait_stats(uint64_t *self_ns, uint64_t *all_ns, uint64_t *all_n) {
    core_table();
    *self_ns = *all_ns = *all_n = 0;
    if (!dm_wait_stats_enabled()) return;
    pthread_mutex_lock(&G);
    thr_t *me = me_or_null();
    *self_ns = me ? me->core_wait_ns : 0; *all_ns = g_core_wait_all_ns; *all_n = g_core_wait_all_n;
    pthread_mutex_unlock(&G);
}
#endif
#endif
#endif
#endif
uint32_t dm_guest_work_qos(unsigned *count) {
    uint32_t qos = QOS_CLASS_UNSPECIFIED; unsigned n = 0;
    pthread_mutex_lock(&G);
    for (thr_t *t = g_all; t; t = t->all) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
        if (t->handle == g_main_handle) continue;
#else
        if (t->handle == 0x1001) continue;
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
        if (t->handle == 0x1001) continue;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
        if (t->handle == 0x1001) continue;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        if (t->handle == g_main_handle) continue;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
        if (t->handle == 0x1001) continue;
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        if (t->handle == 0x1001) continue;
#else
#ifdef GAME_BOTW
        if (t->handle == g_main_handle) continue;
#else
        if (t->handle == 0x1001) continue;
#endif
#endif
#endif
#endif
#endif
        if (!n) qos = t->qos; else if (qos != t->qos) qos = UINT32_MAX;
        n++;
    }
    pthread_mutex_unlock(&G);
    if (count) *count = n;
    return qos;
}

// ---------- 同步对象 ----------
// ---------- Synchronization objects ----------
static int sig_obj(uint32_t h, int *bad) {    // 1=已触发（持 G） | 1 = signaled (holding G)
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
    unsigned i = h_index(h);
#else
    unsigned i = h - 0x1000;
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    unsigned i = h - 0x1000;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    unsigned i = h - 0x1000;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    unsigned i = h_index(h);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    unsigned i = h - 0x1000;
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    unsigned i = h - 0x1000;
#else
#ifdef GAME_BOTW
    unsigned i = h_index(h);
#else
    unsigned i = h - 0x1000;
#endif
#endif
#endif
#endif
#endif
    if (h == H_CUR_THREAD) return 0;
    if (i == 0 || i >= MAX_H) { *bad = 1; return 0; }
    switch (g_h[i].type) {
    case O_THREAD: return ((thr_t *)g_h[i].obj)->exited;
    case O_EVENT_R: return ((event_t *)g_h[i].obj)->signaled;
    default: *bad = 1; return 0;
    }
}
// 只唤醒有对象已触发的同步等待者（等待的句柄多于记下的 4 个时照旧全唤醒；句柄失效的也唤醒，好让它返回错误）。
// 原先王国之泪每次触发都唤醒全部同步等待者：每个都要醒来、重新抢虚拟核（core_take，可能为此抢占别的线程）、查一遍句柄再睡回去，
// 一次触发就是每个等待线程一次宿主线程切换，费 CPU 和电（iPhone 上尤甚）。旷野之息从 58ac238 起就这样做（它的 wake_queue 让被唤醒者立即抢核）；
// 当时只放在 GAME_BOTW 下是为了那次提交不改王国之泪的构建，并不是王国之泪有问题。语义不变：没有触发的等待者醒来也只会再睡回去（nxnative df7badd 同理）。
// Wake only the waiters one of whose objects is now signaled (all of them when the wait has more handles than the 4 kept; also those
// holding a handle that is no longer valid, so they return the error). Tears of the Kingdom used to wake every synchronization waiter
// on every signal: each woke, competed for a virtual core again (core_take, which may preempt another thread for it), re-checked its
// handles and went back to sleep, one host thread switch per waiting thread per signal, costing CPU and power (most of all on the
// iPhone). Breath of the Wild has done this since 58ac238 (its wake_queue makes a woken thread compete for a core at once); it was
// kept under GAME_BOTW only so that commit left Tears of the Kingdom's build unchanged, not because of a problem there. Semantics are
// unchanged: a waiter none of whose objects is signaled would only have gone back to sleep (nxnative df7badd does the same).
// Holding G.
static void wake_sync_waiters(void) {
    for (thr_t *w = g_wait; w; ) { thr_t *n = w->next;
        if (w->wkind == 4) { int hit = w->nwh > 4, bad = 0; for (int i = 0; !hit && i < w->nwh; i++) hit = sig_obj(w->wh[i], &bad) || bad; if (hit) wake(w, -1); }
        w = n; }
}

static int64_t now_mono_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000000000ll + ts.tv_nsec; }
void dm_guest_clock_advanced(void) {
    if (!dm_detclock_enabled()) return;
    pthread_mutex_lock(&G);
    for (thr_t *t = g_wait; t; t = t->next) if (t->wkind) pthread_cond_signal(&t->cv);
    pthread_mutex_unlock(&G);
}

// 服务层 SystemEvent 的绑定（见下面 hle_bind_system_event）：客体 SystemEventType 地址 → 它那个内核事件写端的句柄。
// 绑定与写端句柄同生共死：CloseHandle 关掉写端时摘掉它（se_unbind），同一地址上销毁后重建的 SystemEvent 会得到新的内核事件。
// 原先绑定永不结束：第二次绑定见到旧项直接返回，新的内核事件根本没建，触发发给已关的句柄（王国之泪的句柄编号会复用，于是发给了占了那个编号的别的事件）。
// 例如 nfp::AttachAvailabilityChangeEvent：游戏每次用 amiibo 都可能在同一地址重建这个事件（nxnative 49ee623 同理）。锁的次序：先 G 后 g_se_lock（持 g_se_lock 时不取 G）
// Service-layer SystemEvent bindings (see hle_bind_system_event below): guest SystemEventType address -> the handle of its kernel event's
// write end. A binding lives as long as that handle: CloseHandle on the write end removes it (se_unbind), so a SystemEvent destroyed and
// created again at the same address gets a new kernel event. Bindings used to stay forever: the second bind found the old entry and
// returned, the new kernel event was never created, and signals went to the closed handle (Tears of the Kingdom reuses handle numbers,
// so to whatever event took that number). nfp::AttachAvailabilityChangeEvent, for one, may create the event again at the same address
// each time the game uses amiibo (nxnative 49ee623 found the same). Lock order: G, then g_se_lock (nothing takes G holding g_se_lock).
static struct { void *ev; uint32_t wh; } g_se[512];
static int g_nse;
static pthread_mutex_t g_se_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t se_find(void *ev) {   // 调用方持 g_se_lock | Caller holds g_se_lock
    for (int i = 0; i < g_nse; i++) if (g_se[i].ev == ev) return g_se[i].wh;
    return 0;
}
static void se_unbind(uint32_t wh) {   // 调用方持 G | Caller holds G
    pthread_mutex_lock(&g_se_lock);
    for (int i = 0; i < g_nse; ) if (g_se[i].wh == wh) g_se[i] = g_se[--g_nse]; else i++;
    pthread_mutex_unlock(&g_se_lock);
}

// ---------- 服务层的 SystemEvent ----------
// 真机：服务把内核事件的读端交给客户端，客体经 SDK nn::os 等待。宿主：在客体线程上调 SDK 自己的
// CreateSystemEvent(跨进程=true)，SDK 经 SVC 0x45 建出内核事件；记下写端句柄，之后任何线程（含宿主音频线程）都可触发。
// ---------- SystemEvent of the service layer ----------
// Real device: the service hands the read end of a kernel event to the client, and the guest waits on it through SDK nn::os. Host: on a guest thread, call the SDK's own
// CreateSystemEvent(inter-process=true), and the SDK creates the kernel event through SVC 0x45; the write-end handle is recorded, after which any thread (including the host audio thread) can signal it.
void hle_bind_system_event(void *ev, int autoclear) {      // 必须在客体线程上调（要执行 SDK 代码） | Must be called on a guest thread (it has to execute SDK code)
    pthread_mutex_lock(&g_se_lock); uint32_t wh = se_find(ev); pthread_mutex_unlock(&g_se_lock);
    if (wh) return;
    if (!(g_keythr ? pthread_getspecific(g_keythr) : NULL)) die("hle_bind_system_event 须在客体线程上调用");
    static uint32_t (*create)(void *, int, int); static uint32_t (*getw)(const void *);
    if (!create) { create = guest_sym("_ZN2nn2os17CreateSystemEventEPNS0_15SystemEventTypeENS0_14EventClearModeEb");
                   getw = guest_sym("_ZN2nn2os30GetWritableHandleOfSystemEventEPKNS0_15SystemEventTypeE"); }
    uint32_t r = create(ev, autoclear, 1);
    if (r) die("CreateSystemEvent 失败 %#x", r);
    wh = getw(ev);
    pthread_mutex_lock(&g_se_lock);
    if (g_nse >= (int)(sizeof g_se / sizeof g_se[0])) die("SystemEvent 绑定表满");
    g_se[g_nse].ev = ev; g_se[g_nse++].wh = wh;
    pthread_mutex_unlock(&g_se_lock);
}
// 未绑定的在客体线程上按手动清除即时绑定；宿主线程（显示链接的垂直同步回调等）上未绑定说明游戏已销毁了它，这次触发没有对象可发，跳过。
// 查找与触发在同一次持 G 内完成：CloseHandle（会解绑）也在 G 下，句柄不会在两者之间被关掉、编号被别的事件占去
// An unbound one is bound on the spot as manual-clear on a guest thread; on a host thread (the display link's vsync callback and the
// like) unbound means the game destroyed it, and this signal has nothing to go to: skipped. The lookup and the signal happen under one
// hold of G: CloseHandle (which unbinds) also runs under G, so the handle cannot be closed and its number taken by another event between them
static uint64_t g_se_skipped;
void hle_signal_system_event(void *ev) {
    for (int bound = 0; ; bound = 1) {
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
#else
        pthread_mutex_lock(&G);
#endif
        pthread_mutex_lock(&g_se_lock); uint32_t wh = se_find(ev); pthread_mutex_unlock(&g_se_lock);
        if (wh) {
            event_t *e = h_get(wh, O_EVENT_W);
            if (!e) die("SystemEvent 写端句柄失效 %#x", wh);
            e->signaled = 1; wake_sync_waiters();
#ifdef SCHED_OPT_SUPPORTED
            g_wb_cur = prev_wb;
            pthread_mutex_unlock(&G);
            if (wb.n) wb_flush(&wb);
#else
            pthread_mutex_unlock(&G);
#endif
            return;
        }
        int guest = (g_keythr ? pthread_getspecific(g_keythr) : NULL) != NULL;
        if (!guest && g_se_skipped++ < 8) LOG("SystemEvent %p 未绑定（游戏已销毁），宿主线程的触发跳过 | not bound (destroyed by the game): signal from a host thread skipped", ev);
#ifdef SCHED_OPT_SUPPORTED
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
#else
        pthread_mutex_unlock(&G);
#endif
        if (!guest) return;
        if (bound) die("SystemEvent %p 绑定后仍查不到 | still not bound after binding", ev);
        hle_bind_system_event(ev, 0);   // 执行客体代码（其 SVC 要取 G）：不能持 G | runs guest code (its SVCs take G): not under G
    }
}

// SignalToAddress 写进地址的新值（类型 1、2；nw = 正在等这个地址的线程数）。全部唤醒（个数 <= 0）且有等待者时减 2，不是减 1（mesosphère KAddressArbiter::SignalAndModifyByWaitingCountIfEqual，Ryujinx、yuzu 一致；nxnative d47f899 在 Engage 上查到）
// The value SignalToAddress writes (types 1 and 2; nw: the threads waiting on the address). Waking all (count <= 0) with waiters subtracts 2, not 1 (mesosphère KAddressArbiter::SignalAndModifyByWaitingCountIfEqual; Ryujinx and yuzu agree; found by nxnative d47f899 in Engage)
static int32_t signal_value(int type, int32_t val, int cnt, int nw) {
    if (type != 2 || !nw) return val + 1;
    return cnt <= 0 ? val - 2 : nw <= cnt ? val - 1 : val;
}

// 处理线程 / 同步类 SVC；返回 1 = 已处理
// Handle thread / synchronization SVCs; returns 1 = handled
#if defined(GAME_MVDK)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
#ifdef GAME_BOTW
        { int c = (int)regs[5]; if (c == -2) c = PROCESS_IDEAL_CORE;
          if (c < 0 || c > 2) { free(t); regs[0] = R_BAD_CORE; return 1; }   // Horizon: only -2 is adjusted, other negatives are invalid here
          t->prio = (int)regs[4]; t->core = c; t->mask = 1ull << c; }
#else
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
#endif
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
#ifdef GAME_BOTW
            if (me && me->handle == g_main_handle) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#else
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#endif
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
#ifdef GAME_BOTW
        if (t) { int c = (int)regs[1]; uint64_t m = regs[2]; uint32_t r = 0;
                 if (c == -2) { c = PROCESS_IDEAL_CORE; m = 1ull << c; }
                 else if ((m | PROCESS_CORE_MASK) != PROCESS_CORE_MASK) r = R_BAD_CORE;
                 else if (!m) r = R_BAD_COMBO;
                 else if (c >= 0 && c <= 2) { if (!((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c == -3) { c = t->core; if (c >= 0 && !((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c != -1) r = R_BAD_CORE;
                 if (!r) { t->core = c; t->mask = m;
                           if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
                 regs[0] = r; pthread_mutex_unlock(&G); return 1; }
#else
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
#endif
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        tag_check(t, (uint32_t)regs[2], "ArbitrateLock", addr);
#endif
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2];
#ifdef GAME_BOTW
            for (thr_t *o = g_core_wait; o; o = o->cnext) if (o->handle == (uint32_t)regs[0]) { pthread_cond_signal(&o->cv); break; }   // an owner waiting for a core looks again (eff_prio)
#endif
            r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        tag_check(t, (uint32_t)regs[2], "WaitProcessWideKeyAtomic", addr);
#endif
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        unsigned i = h_index((uint32_t)regs[0]);int valid=0;
#else
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
#endif
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
#ifdef GAME_BOTW
    fprintf(stderr, "[totk-dump] preemption signals %llu, cores given up in the signal handler %llu, starvation grants %llu\n",
            (unsigned long long)g_preempt_kicks, (unsigned long long)g_preempt_async, (unsigned long long)g_starve_grants);
    for (thr_t *w = g_core_wait; w; w = w->cnext) if (eff_prio(w) != w->prio) fprintf(stderr, "[totk-dump] core waiter %#x runs at %d (owns a mutex a better thread waits for)\n", w->handle, eff_prio(w));
#endif
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_LM3)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_ORI)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){fprintf(stderr,"[totk-thread] CreateThread refused: priority %d, core %d (this runtime allows 28..59, -3..2)\n",(int)regs[4],(int)regs[5]);regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x32: {  // SetThreadActivity(w0 thread, w1 activity: 0 runnable, 1 paused)
        thr_t *me = cur(); uint32_t act = (uint32_t)regs[1]; int64_t r = 0;
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (!t) r = R_BAD_HANDLE;
        else if (t == me) r = R_BUSY;
        else if (act > 1) r = R_BAD_ENUM;
        else if (act == (uint32_t)(t->pause != 0)) r = R_BAD_STATE;
        else if (act) { t->pause = 1; pause_until_stopped(me, t);
            static int said; if (!said++) fprintf(stderr, "[totk-thread] SetThreadActivity: first pause, thread %#x stopped %s\n", t->handle,
                t->parked == PARK_GUEST ? "in guest code" : t->svc_regs ? "in an SVC" : !t->started || t->parked == PARK_START ? "before it started" : "after it exited"); }
        else { t->pause = 0; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x33: {  // GetThreadContext3(x0 svc::ThreadContext out, w1 thread) of a paused thread
        thr_t *me = cur(); struct guest_ctx c; int64_t r = 0;
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[1], O_THREAD);
        if (!t) r = R_BAD_HANDLE; else if (t == me) r = R_BUSY; else if (!t->pause) r = R_BAD_STATE; else ctx_of(t, &c);
        pthread_mutex_unlock(&G);
        if (!r) memcpy((void *)(uintptr_t)regs[0], &c, sizeof c);
        { static int said; if (!said++) fprintf(stderr, "[totk-thread] GetThreadContext3: first read, thread %#x -> %#llx (sp %#llx)\n", (uint32_t)regs[1], (unsigned long long)r, (unsigned long long)c.sp); }
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_take_session(uint32_t h) {   /* ipc.c: an object a domain request made becomes a domain object, not a handle */
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_TOMODACHI)
int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Transfer a newly made interface from a kernel handle to its CMIF domain. */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_UNICORN)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_WONDER)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
#ifdef GAME_BOTW
        { int c = (int)regs[5]; if (c == -2) c = PROCESS_IDEAL_CORE;
          if (c < 0 || c > 2) { free(t); regs[0] = R_BAD_CORE; return 1; }   // Horizon: only -2 is adjusted, other negatives are invalid here
          t->prio = (int)regs[4]; t->core = c; t->mask = 1ull << c; }
#else
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
#endif
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
#ifdef GAME_BOTW
            if (me && me->handle == g_main_handle) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#else
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#endif
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
#ifdef GAME_BOTW
        if (t) { int c = (int)regs[1]; uint64_t m = regs[2]; uint32_t r = 0;
                 if (c == -2) { c = PROCESS_IDEAL_CORE; m = 1ull << c; }
                 else if ((m | PROCESS_CORE_MASK) != PROCESS_CORE_MASK) r = R_BAD_CORE;
                 else if (!m) r = R_BAD_COMBO;
                 else if (c >= 0 && c <= 2) { if (!((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c == -3) { c = t->core; if (c >= 0 && !((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c != -1) r = R_BAD_CORE;
                 if (!r) { t->core = c; t->mask = m;
                           if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
                 regs[0] = r; pthread_mutex_unlock(&G); return 1; }
#else
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
#endif
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        tag_check(t, (uint32_t)regs[2], "ArbitrateLock", addr);
#endif
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2];
#ifdef GAME_BOTW
            for (thr_t *o = g_core_wait; o; o = o->cnext) if (o->handle == (uint32_t)regs[0]) { pthread_cond_signal(&o->cv); break; }   // an owner waiting for a core looks again (eff_prio)
#endif
            r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        tag_check(t, (uint32_t)regs[2], "WaitProcessWideKeyAtomic", addr);
#endif
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
#ifdef GAME_BOTW
        unsigned i = h_index((uint32_t)regs[0]);int valid=0;
#else
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
#endif
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
#ifdef GAME_BOTW
    fprintf(stderr, "[totk-dump] preemption signals %llu, cores given up in the signal handler %llu, starvation grants %llu\n",
            (unsigned long long)g_preempt_kicks, (unsigned long long)g_preempt_async, (unsigned long long)g_starve_grants);
    for (thr_t *w = g_core_wait; w; w = w->cnext) if (eff_prio(w) != w->prio) fprintf(stderr, "[totk-dump] core waiter %#x runs at %d (owns a mutex a better thread waits for)\n", w->handle, eff_prio(w));
#endif
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }
/* runtime/mem_scan.h: the mach ports of the running guest threads, so a diagnostic watchpoint is armed only where the
   game's code runs (2026-10-27: armed in every thread, a read watch closed the game from a host thread). */
int runtime_guest_thread_ports(unsigned *out, int max) {
    int n = 0; pthread_mutex_lock(&G);
    for (thr_t *t = g_all; t && n < max; t = t->all) if (t->started && !t->exited && t->mport) out[n++] = t->mport;
    pthread_mutex_unlock(&G); return n;
}   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#else
#if defined(GAME_OT0)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){
            LOG("CreateThread refused: entry=%#llx stack=%#llx priority=%d core=%d", (unsigned long long)regs[1], (unsigned long long)regs[3], (int)regs[4], (int)regs[5]);
            regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_XC3)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){
            LOG("CreateThread refused: entry=%#llx stack=%#llx priority=%d core=%d", (unsigned long long)regs[1], (unsigned long long)regs[3], (int)regs[4], (int)regs[5]);
            regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
/* runtime/mem_scan.h: the mach ports of the running guest threads, so a diagnostic watchpoint is armed only where the
   game's code runs (as in games/totk). */
int runtime_guest_thread_ports(unsigned *out, int max) {
    int n = 0; pthread_mutex_lock(&G);
    for (thr_t *t = g_all; t && n < max; t = t->all) if (t->started && !t->exited && t->mport) out[n++] = t->mport;
    pthread_mutex_unlock(&G); return n;
}
#elif defined(GAME_PSV)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. PSV_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("PSV_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("PSV_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

/* Condition watchdog (Pokémon Violet, 2026-10-31): the game's job system now and then lost a job (main thread and job workers
   all waiting on their condition variables, nobody signalling; seen once per 5 to 15 minutes at 60 and 120 fps, in both frame
   modes). A condition variable may wake spuriously, and the game's waits re-check their condition: when the guest main thread
   has waited longer than 1.5 s, every thread waiting on a condition for more than 1 s is woken as a signal would wake it.
   A worker then looks at the queues again. Opt-in (PSV_CV_WATCHDOG=1): in a soak run it woke the waiters 10 times and the
   game stayed hung, so the job is really lost, not merely unannounced. */
static void lock_acquire_for(thr_t *t, uint64_t addr, uint32_t tag);
static uint64_t g_cvdog_kicks;
static void *cv_watchdog(void *arg) {
    (void)arg;
    for (;;) {
        usleep(250000);
        pthread_mutex_lock(&G);
        uint64_t now = now_ns(); thr_t *mainthr = NULL;
        for (thr_t *t = g_all; t; t = t->all) if (t->handle == 0x1001) { mainthr = t; break; }
        if (mainthr && mainthr->wkind == 2 && now - mainthr->wait_ns > 1500000000ull) {
            int n = 0; uint64_t keys[64]; int nk = 0;
            for (thr_t *w = g_wait; w; ) { thr_t *nx = w->next;
                if (w->wkind == 2 && now - w->wait_ns > 1000000000ull) { if (nk < 64) keys[nk++] = w->wkey; lock_acquire_for(w, w->waddr, w->wtag); n++; }
                w = nx; }
            for (int k = 0; k < nk; k++) { int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == keys[k]) { left = 1; break; }
                if (!left) __atomic_store_n((uint32_t *)keys[k], 0, __ATOMIC_SEQ_CST); }
            g_cvdog_kicks++;
            pthread_mutex_unlock(&G);
            LOG("condition watchdog: the main thread waited %.1f s; woke %d condition waiters (kick %llu)", (now - mainthr->wait_ns) / 1e9, n, (unsigned long long)g_cvdog_kicks);
            usleep(750000); continue;
        }
        pthread_mutex_unlock(&G);
    }
    return NULL;
}
void runtime_cv_watchdog_start(void) {
    const char *e = getenv("PSV_CV_WATCHDOG"); if (!e || strcmp(e, "1")) return;   /* opt-in: it did not end the hang (10 kicks, still hung) */
    pthread_t th; if (!pthread_create(&th, NULL, cv_watchdog, NULL)) pthread_detach(th);
}
/* Diagnostic (2026-10-31): the last lock / condition / address-wait SVCs, written while holding G, dumped with "threads" for
   the keys the waiting threads hang on (a lost wake-up shows as a signal with nobody waiting). */
typedef struct { uint64_t ns, a; uint32_t h, b; uint16_t svc; int16_t n; } svc_rec;
#define SVC_RING 65536
static svc_rec g_svc_ring[SVC_RING]; static uint64_t g_svc_n;
static void svc_note(uint32_t h, int svc, uint64_t a, uint32_t b, int n) { svc_rec *r = &g_svc_ring[g_svc_n++ % SVC_RING]; r->ns = now_ns(); r->h = h; r->svc = (uint16_t)svc; r->a = a; r->b = b; r->n = (int16_t)n; }
static void svc_ring_dump(uint64_t key, uint64_t lock) {
    uint64_t n = g_svc_n, from = n > SVC_RING ? n - SVC_RING : 0, now = now_ns(); int shown = 0;
    for (uint64_t i = n; i-- > from && shown < 24;) { svc_rec *r = &g_svc_ring[i % SVC_RING];
        if (r->a != key && r->a != lock) continue;
        fprintf(stderr, "    [svc] #%llu -%.3f s h=%#x svc=%#x a=%#llx b=%#x n=%d\n", (unsigned long long)i, (now - r->ns) / 1e9, r->h, r->svc, (unsigned long long)r->a, r->b, r->n); shown++; }   /* #: global order across all threads (the relative times differ per thread by the printing time) */
}
int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){
            LOG("CreateThread refused: entry=%#llx stack=%#llx priority=%d core=%d", (unsigned long long)regs[1], (unsigned long long)regs[3], (int)regs[4], (int)regs[5]);
            regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        svc_note(t->handle, 0x1A, addr, (uint32_t)regs[0], 0);
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); svc_note(cur()->handle, 0x1B, regs[0], 0, 0); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
        svc_note(t->handle, 0x1C, key, (uint32_t)(addr & 0xffffffff), regs[3] == (uint64_t)-1 ? -1 : 1);
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]); svc_note(t->handle, 0x11C, key, (uint32_t)r, r == R_TIMEOUT ? 2 : 0);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        svc_note(cur()->handle, 0x1D, key, (uint32_t)cnt, n);
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: PSV_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* PSV_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[psv-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[psv-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[psv-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[psv-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[psv-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[psv-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[psv-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (t->wkind == 2) svc_ring_dump(t->wkey, t->waddr);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    /* The game's job system (main+0xb479f4, worker step; 2026-11-04): a stall with the main thread and every job worker
       waiting in main+0xb47d18 is a job nobody runs. Each waiter's condition key is its worker context + 0x4ec (the variable at +0x4e8); the context's
       array [ctx+0x508] holds every context at +0x18 + 8 * i (count at +0x200, own index at ctx+0x504). The contexts are
       printed raw (lock owner +0x4b0, popped job +0x518, queue words before it), so the next stall shows whether the job
       sits in a queue the workers do not see, or is in none. */
    { uint64_t done[16]; int nd = 0;
      for (thr_t *t = g_all; t; t = t->all) {
        if (t->wkind != 2 || !t->wkey) continue;
        uint64_t ctx = t->wkey - 0x4ec, arr = 0, idx = 0, me = 0, cnt = 0; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), ctx + 0x508, 8, (mach_vm_address_t)(uintptr_t)&arr, &got) != KERN_SUCCESS || !arr) continue;
        if (mach_vm_read_overwrite(mach_task_self(), ctx + 0x504, 4, (mach_vm_address_t)(uintptr_t)&idx, &got) != KERN_SUCCESS) continue;
        if (mach_vm_read_overwrite(mach_task_self(), arr + 0x200, 4, (mach_vm_address_t)(uintptr_t)&cnt, &got) != KERN_SUCCESS || !cnt || cnt > 62 || idx >= cnt) continue;
        if (mach_vm_read_overwrite(mach_task_self(), arr + 0x18 + 8 * idx, 8, (mach_vm_address_t)(uintptr_t)&me, &got) != KERN_SUCCESS || me != ctx) continue;
        int seen = 0; for (int i = 0; i < nd; i++) if (done[i] == arr) seen = 1;
        if (seen || nd >= 16) continue; done[nd++] = arr;
        fprintf(stderr, "[psv-dump] job system: context array %#llx, %llu workers\n", (unsigned long long)arr, (unsigned long long)cnt);
        for (uint64_t i = 0; i < cnt; i++) {
            uint64_t c = 0, w[0x520 / 8];
            if (mach_vm_read_overwrite(mach_task_self(), arr + 0x18 + 8 * i, 8, (mach_vm_address_t)(uintptr_t)&c, &got) != KERN_SUCCESS || !c) continue;
            if (mach_vm_read_overwrite(mach_task_self(), c, sizeof w, (mach_vm_address_t)(uintptr_t)w, &got) != KERN_SUCCESS || got != sizeof w) continue;
            const char *who = "-"; for (thr_t *u = g_all; u; u = u->all) if (u->wkind == 2 && u->wkey == c + 0x4ec) { static char hb[16]; snprintf(hb, sizeof hb, "%#x", u->handle); who = hb; }
            fprintf(stderr, "[psv-dump] job worker %llu ctx %#llx waiter %s lock owner %#llx job %#llx state %u flags %#x/%#x\n", (unsigned long long)i, (unsigned long long)c, who,
                    (unsigned long long)w[0x4b0 / 8], (unsigned long long)w[0x518 / 8], (unsigned)(w[0x510 / 8] >> 32), (unsigned)(w[0x248 / 8] & 0xff), (unsigned)(w[0x248 / 8] >> 32));
            for (unsigned o = 0; o < sizeof w / 8; o += 8) {
                int any = 0; for (unsigned k = 0; k < 8; k++) if (w[o + k]) any = 1;
                if (!any) continue;
                fprintf(stderr, "    +%03x", o * 8); for (unsigned k = 0; k < 8; k++) fprintf(stderr, " %016llx", (unsigned long long)w[o + k]); fputc('\n', stderr);
            }
        }
      } }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[psv-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // PSV_INPUT_FILE "threads"
/* Frame stall dump (on by default, PSV_STALL_DUMP=0 off, =<s> sets the seconds): once frames have run, no new frame for
   that long while the window is visible prints every guest thread and the graphics wait points, once per stall.
   A player's session (2026-10-31) stopped drawing after 12 minutes and left nothing in the log. */
__attribute__((weak)) uint64_t dm_nvn_frame_count(void) { return 0; }
__attribute__((weak)) int runtime_front_window_visible(void) { return -1; }
__attribute__((weak)) void mtl_wait_state_dump(void) {}
static void *stall_watch(void *arg) {
    unsigned secs = (unsigned)(uintptr_t)arg; uint64_t last = 0, dumped = 0; unsigned still = 0;
    for (;;) {
        sleep(1); uint64_t f = dm_nvn_frame_count();
        if (f != last || f < 300 || runtime_front_window_visible() == 0) { last = f; still = 0; continue; }
        if (++still < secs || dumped == f) continue;
        dumped = f; fprintf(stderr, "[psv] 【红】no frame for %u s after frame %llu (window visible): thread dump follows\n", still, (unsigned long long)f);
        mtl_wait_state_dump(); dump_threads(still);
    }
    return NULL;
}
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("PSV_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    { const char *s = getenv("PSV_STALL_DUMP"); unsigned secs = s ? (unsigned)strtoul(s, NULL, 10) : 5;
      if (secs) { pthread_t th; pthread_create(&th, NULL, stall_watch, (void *)(uintptr_t)secs); pthread_detach(th); } }
    const char *e = getenv("PSV_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_PLA)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        // 优先级收全 Horizon 用户范围 0..63：PLA 的主逻辑线程用 16（totk 只用 28..59，收窄检查在 PLA 首个
        // CreateThread(prio=16) 处以 diag abort 告终——SDK 对 svc 错误不返回而是断言）。核 -3..2 照旧。
        // Priority accepts the full Horizon user range 0..63: PLA's main logic thread uses 16 (totk only ever used
        // 28..59; the narrower check died on PLA's first CreateThread(prio=16) in an SDK diag abort — the SDK
        // asserts on svc errors instead of returning them). Core range -3..2 unchanged.
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<0||(int)regs[4]>63||(int)regs[5]<-3||(int)regs[5]>2){
         fprintf(stderr,"[totk] CreateThread rejected: entry=%#llx sp=%#llx prio=%d core=%d\n",(unsigned long long)regs[1],(unsigned long long)regs[3],(int)regs[4],(int)regs[5]);
         regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        /* PLA_THREAD_CHAIN=1 (diagnostic): the guest call chain that created this thread, so a thread can be tied to the
           subsystem that starts it. */
        if (getenv("PLA_THREAD_CHAIN")) { fprintf(stderr, "[totk-thread] h=%#x arg=%#llx created by:", t->handle, (unsigned long long)t->arg);
            runtime_trace_guest(regs[29], regs[30]); }
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0) { atomic_fetch_add(&g_sleep_ns_sum, (uint64_t)ns); atomic_fetch_add(&g_sleep_cnt, 1); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]>63){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; t->lock_owner = (uint32_t)regs[0]; r = block(t, 1, -1); }
        { static _Atomic uint64_t n; if ((atomic_fetch_add(&n,1) % 300)==0) { unsigned bi=0; double best=0; for (unsigned i=0;i<8;i++){ uint64_t ns=atomic_exchange(&g_lk_ns[i],0), c=atomic_exchange(&g_lk_n[i],0); double av = c? (double)ns/(double)c/1e6 : 0; if (av>best) { best=av; bi=i; } }
              if (best>0) fprintf(stderr, "[totk] lock-hold: top addr=%#llx avg %.2f ms\n", (unsigned long long)g_lk_addr[bi], best); } }
        t->lock_acq = now_ns(); t->lock_addr = addr;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: { thr_t *t = cur(); uint64_t rel = now_ns();
        if (t && t->lock_acq) { uint64_t h = rel - t->lock_acq; if (h > 5000000ull) {
            if (triage_on()) fprintf(stderr, "[totk] long-lock addr=%#llx held_by=%#x %.1f ms waiters:", (unsigned long long)t->lock_addr, t->handle, (double)h / 1e6);
            for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 1 && w->waddr == t->lock_addr) fprintf(stderr, " %#x/prio%d", w->handle, w->prio);
            fputc('\n', stderr); } unsigned b = (unsigned)((t->lock_addr >> 4) & 7); atomic_fetch_add(&g_lk_ns[b], h); atomic_fetch_add(&g_lk_n[b], 1); g_lk_addr[b] = t->lock_addr; t->lock_acq = 0; }
        pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1; }
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        {static unsigned nlog; if (nlog < 40) { nlog++; fprintf(stderr, "[totk] cv-wait key=%#llx addr=%#llx tag=%#x h=%#x nsvc=%llu\n",
            (unsigned long long)key, (unsigned long long)addr, (uint32_t)regs[2], t->handle, (unsigned long long)t->nsvc); }}
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        {static unsigned nsig; if (nsig < 40) { nsig++; fprintf(stderr, "[totk] cv-signal key=%#llx cnt=%d\n", (unsigned long long)key, cnt); }}
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        /* PLA: the movie waiter polls Waitsync(1, {0}, timeout=0) forever — handle 0 is the movie event
           that never got created (no NVDEC). Horizon: handle 0 is invalid, but the caller ignores the
           error and re-polls. Return timeout instead of bad-handle so the caller's timeout path runs
           (its timeout branch checks the movie state machine and can conclude the movie ended). */
        if (n == 1 && hs[0] == 0 && ns == 0) { regs[0] = R_TIMEOUT; regs[1] = 0; return 1; }
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
        { int c = (int)regs[5]; if (c == -2) c = PROCESS_IDEAL_CORE;
          if (c < 0 || c > 2) { free(t); regs[0] = R_BAD_CORE; return 1; }   // Horizon: only -2 is adjusted, other negatives are invalid here
          t->prio = (int)regs[4]; t->core = c; t->mask = 1ull << c; }
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) { pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G); }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
            uint64_t y0 = now_ns();
            if (me && me->nsvc != me->yrun_svc + 1) me->yrun_ns = y0;   // another SVC since the last yield: a new run
            if (me) me->yrun_svc = me->nsvc;
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
            }
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
            } else if (!give) sched_yield();
            if (me && me->handle == g_main_handle) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
        }
        if (ns > 0) { pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G); }

        return 1;
    }
    case 0x0C: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1; }
    case 0x0D: { if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD); if (t) t->prio = (int)regs[1]; regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1; }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { int c = (int)regs[1]; uint64_t m = regs[2]; uint32_t r = 0;
                 if (c == -2) { c = PROCESS_IDEAL_CORE; m = 1ull << c; }
                 else if ((m | PROCESS_CORE_MASK) != PROCESS_CORE_MASK) r = R_BAD_CORE;
                 else if (!m) r = R_BAD_COMBO;
                 else if (c >= 0 && c <= 2) { if (!((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c == -3) { c = t->core; if (c >= 0 && !((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c != -1) r = R_BAD_CORE;
                 if (!r) { t->core = c; t->mask = m;
                           if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
                 regs[0] = r; pthread_mutex_unlock(&G); return 1; }
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
    }
    case 0x10: { thr_t *t = cur(); regs[0] = (uint64_t)(uint32_t)(t->cur_core >= 0 ? t->cur_core : t->core); return 1; }   // GetCurrentProcessorNumber
    case 0x25: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1; }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
        pthread_mutex_lock(&G);
        tag_check(t, (uint32_t)regs[2], "ArbitrateLock", addr);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2];
            for (thr_t *o = g_core_wait; o; o = o->cnext) if (o->handle == (uint32_t)regs[0]) { pthread_cond_signal(&o->cv); break; }   // an owner waiting for a core looks again (eff_prio)
            r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1B: pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G); regs[0] = 0; return 1;
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
        pthread_mutex_lock(&G);
        tag_check(t, (uint32_t)regs[2], "WaitProcessWideKeyAtomic", addr);
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
        int64_t r = 0;
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
        pthread_mutex_lock(&G);
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        int64_t deadline = ns > 0 ? (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns()) + ns : 0;
        pthread_mutex_lock(&G);
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            int64_t left = ns < 0 ? -1 : ns == 0 ? 0 : deadline - (dm_detclock_enabled() ? (int64_t)guest_ns() : now_mono_ns());
            if (ns > 0 && left <= 0) { r = R_TIMEOUT; break; }
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
        }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
        unsigned i = h_index((uint32_t)regs[0]);int valid=0;
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object;
   from games/by3). */
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
    if (o) { unsigned i = h_index(h); g_h[i].type = O_FREE; g_h[i].obj = NULL; }
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
    fprintf(stderr, "[totk-dump] preemption signals %llu, cores given up in the signal handler %llu, starvation grants %llu\n",
            (unsigned long long)g_preempt_kicks, (unsigned long long)g_preempt_async, (unsigned long long)g_starve_grants);
    for (thr_t *w = g_core_wait; w; w = w->cnext) if (eff_prio(w) != w->prio) fprintf(stderr, "[totk-dump] core waiter %#x runs at %d (owns a mutex a better thread waits for)\n", w->handle, eff_prio(w));
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#else
/* Yield back-off (after nxnative e06a8ec / b703be2). On the Switch a yield with nothing else runnable costs nothing; here
   a guest loop that polls and yields becomes a host busy spin (on the iPhone the system logged about 1,300 wake-ups a
   second for the game). A run of yields with no other SVC between them stays plain sched_yield for its first 2 ms:
   shorter waits are handoffs between working threads, such as the main thread waiting for its ModuleSystem workers on
   the frame's critical path (nxnative started at 200 µs and 1.4.3 then dropped itself to 20 fps). After that each yield
   sleeps an eighth of the run so far, 10 to 250 µs, with the virtual core given up, so a wait ends at most an eighth late.
   Off by default: on the Mac at about 100 fps (1.2.1 field save, 300 s each) it saved 3% CPU (708 -> 685 s) but frames
   dropped steadily, 10-15 per 300 instead of 0-3. TOTK_YIELD_BACKOFF=on turns it on (250:2000); =<cap µs>[:<start µs>]
   sets the cap and the start. Returns the sleep for a yield whose run started run_ns ago, 0 for a plain yield. */
static uint64_t yield_backoff_ns(uint64_t run_ns) {
    static int64_t cap = -1, start = 2000000;
    if (cap < 0) {
        const char *e = getenv("TOTK_YIELD_BACKOFF"); int64_t c = 0;
        if (e && !strcmp(e, "on")) c = 250000;
        else if (e && *e) { c = atoll(e) * 1000; const char *colon = strchr(e, ':'); if (colon) start = atoll(colon + 1) * 1000; }
        if (c) LOG("TOTK_YIELD_BACKOFF: a run of yields backs off after %lld us, sleeping at most %lld us", (long long)(start / 1000), (long long)(c / 1000));
        cap = c;
    }
    if (!cap || run_ns < (uint64_t)start) return 0;
    uint64_t s = run_ns / 8; if (s < 10000) s = 10000;
    return s < (uint64_t)cap ? s : (uint64_t)cap;
}

#ifdef SCHED_OPT_SUPPORTED
static int yield_backoff_active(void) {
    static int on = -1;
    int v = __atomic_load_n(&on, __ATOMIC_RELAXED);
    if (__builtin_expect(v < 0, 0)) {
        const char *e = getenv("TOTK_YIELD_BACKOFF");
        v = e && *e && (strcmp(e, "on") == 0 || atoll(e) > 0);
        __atomic_store_n(&on, v, __ATOMIC_RELAXED);
    }
    return v;
}
#endif

int svc_thread(int num, uint64_t *regs) {
    { thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL); if (me) { me->last_svc = num; me->last_lr = regs[30]; me->last_fp = regs[29]; me->nsvc++; } }

    switch (num) {
    case 0x08: {  // CreateThread(→w1 句柄; x1 入口, x2 参数, x3 栈顶, w4 优先级, w5 核) | CreateThread(→w1 handle; x1 entry, x2 argument, x3 stack top, w4 priority, w5 core)
#if defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_KIRBY) || defined(GAME_XCX)
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||(int)regs[5]<-3||(int)regs[5]>2){regs[0]=R_BAD_STATE;return 1;}
#else
        if(!regs[1]||!regs[3]||(regs[3]&15)||(int)regs[4]<28||(int)regs[4]>59||!create_core_ok((int)regs[5])){LOG("CreateThread rejected: entry=%#llx arg=%#llx sp=%#llx prio=%d core=%d (allowed prio 28..59, core -3..%d)",(unsigned long long)regs[1],(unsigned long long)regs[2],(unsigned long long)regs[3],(int)regs[4],(int)regs[5],NCORE-1);regs[0]=R_BAD_STATE;return 1;}
#endif
        thr_t *t = calloc(1, sizeof *t);
        if(!t)die("thread allocation");
        t->cur_core = -1;
#ifdef SCHED_OPT_SUPPORTED
        t->heap_owned = 1;
        __atomic_store_n(&t->wake_refs, 1, __ATOMIC_RELAXED);
#endif
        pthread_cond_init(&t->cv, NULL);
        t->entry = regs[1]; t->arg = regs[2]; t->stack_top = regs[3] & ~0xFull;
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
#elif defined(GAME_DREAD)
        /* Core -2 is the process's default core; Horizon pins the new thread to its ideal core (affinity mask of that one
           core) until SetThreadCoreMask. Threads that share a core run by priority, never in parallel (Metroid Dread's
           movie player relies on it). */
        t->prio = (int)regs[4]; t->core = (int)regs[5] == -2 ? runtime_npdm_default_core() : (int)regs[5]; t->mask = 1ull << t->core;
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : 7;
#else
#ifdef GAME_BOTW
        { int c = (int)regs[5]; if (c == -2) c = PROCESS_IDEAL_CORE;
          if (c < 0 || c > 2) { free(t); regs[0] = R_BAD_CORE; return 1; }   // Horizon: only -2 is adjusted, other negatives are invalid here
          t->prio = (int)regs[4]; t->core = c; t->mask = 1ull << c; }
#else
        t->prio = (int)regs[4]; t->core = (int)regs[5]; t->mask = t->core >= 0 ? 1ull << t->core : ALL_CORES;
#endif
#endif
#endif
        t->born_ns = now_ns(); t->born_tick = dm_thread_tick_fn ? dm_thread_tick_fn() : 0;
        pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->id = g_next_id++; t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20);   // also the host-service stack of this guest thread
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);   // 退出即回收宿主资源（客体经句柄等待，不 join） | Host resources are reclaimed on exit (the guest waits through the handle, no join)
        if (pthread_create(&t->pt, &a, thread_main, t)) die("pthread_create");
        pthread_attr_destroy(&a);
#if defined(GAME_DREAD)
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx prio=%d core=%d", t->handle,t->entry,t->stack_top,t->prio,t->core);
#else
#if defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_KIRBY) || defined(GAME_XCX)
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx", t->handle,t->entry,t->stack_top);
#else
        LOG("CreateThread h=%#x entry=%#llx sp=%#llx prio=%d core=%d", t->handle,t->entry,t->stack_top,t->prio,t->core);
#endif
#endif
        regs[0] = 0; regs[1] = t->handle; return 1;
    }
    case 0x09: {  // StartThread(w0)
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->started = 1; pthread_cond_signal(&t->cv); }
        pthread_mutex_unlock(&G);
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x0A: thread_exit(cur()); return 1;
    case 0x0B: {  // SleepThread(x0 ns)；0/-1/-2 = 各类让出 | SleepThread(x0 ns); 0/-1/-2 = the various kinds of yield
        int64_t ns = (int64_t)regs[0];

        thr_t *self = cur();
        if (ns > 0) {
#ifdef SCHED_OPT_SUPPORTED
            wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
            pthread_mutex_lock(&G);
            g_wb_cur = &wb;
            core_put(self);
            g_wb_cur = prev_wb;
            pthread_mutex_unlock(&G);
            if (wb.n) wb_flush(&wb);
#else
            pthread_mutex_lock(&G); core_put(self); pthread_mutex_unlock(&G);
#endif
        }
        if (ns > 0 && dm_detclock_enabled()) {
            uint64_t deadline = guest_ns() + (uint64_t)ns;
            while (guest_ns() < deadline) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); }
        } else if (ns > 0) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, 0); }
        else {   // 让出（0 / -1 / -2）。主线程的让出次数与耗时记账：游戏渲染任务图「等全部做完」是纯轮询 + 让出（main+0x15ee898），量它占一帧多少 | Yield (0 / -1 / -2). Count and time of the main thread's yields are recorded: the game's render task graph "wait for everything to finish" is pure polling + yield (main+0x15ee898); measure how much of a frame it takes
            thr_t *me = (g_keythr ? pthread_getspecific(g_keythr) : NULL);
#ifdef SCHED_OPT_SUPPORTED
#ifdef GAME_BOTW
            int is_main_yield = me && me->handle == g_main_handle;
#else
            int is_main_yield = me && me->handle == 0x1001;
#endif
            int need_y0 = is_main_yield || yield_backoff_active();
            uint64_t y0 = need_y0 ? now_ns() : 0;
#else
            uint64_t y0 = now_ns();
#endif
            if (me && me->nsvc != me->yrun_svc + 1) {
                me->yrun_ns = y0;   // another SVC since the last yield: a new run
#ifdef SCHED_OPT_SUPPORTED
                me->yrun_cnt = 0;
#endif
            }
            if (me) {
                me->yrun_svc = me->nsvc;
#ifdef SCHED_OPT_SUPPORTED
                me->yrun_cnt++;
#endif
            }
            int give = 0;   // Horizon yield: hand the core to a waiting thread of equal or higher priority
            if (yield_takes_lock()) {   // only when a thread waits for a core
#ifdef SCHED_OPT_SUPPORTED
                if (!sched_opt_on() || yield_waiter_eligible(me)) {
                    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
                    pthread_mutex_lock(&G);
                    g_wb_cur = &wb;
                    for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && eff_prio(w) <= eff_prio(me);
                    if (give) {
                        core_put(me);
                        core_take_and_unlock(me, &wb, prev_wb);
                    } else {
                        g_wb_cur = prev_wb;
                        pthread_mutex_unlock(&G);
                        if (wb.n) wb_flush(&wb);
                    }
                }
#else
                pthread_mutex_lock(&G);
                for (thr_t *w = g_core_wait; w && !give; w = w->cnext) give = me->cur_core >= 0 && core_allowed(w, me->cur_core) && w->prio <= me->prio;
                if (give) { core_put(me); core_take(me); }
                pthread_mutex_unlock(&G);
#endif
            }
#ifdef SCHED_OPT_SUPPORTED
            uint64_t backoff = !give && me && yield_backoff_active() ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
#else
            uint64_t backoff = !give && me ? yield_backoff_ns(y0 - me->yrun_ns) : 0;
#endif
            if (backoff) {   // a long poll: sleep with the core given up, as SleepThread(ns) does
#ifdef SCHED_OPT_SUPPORTED
                wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
                pthread_mutex_lock(&G); g_wb_cur = &wb; core_put(me); g_wb_cur = prev_wb; pthread_mutex_unlock(&G); if (wb.n) wb_flush(&wb);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); g_wb_cur = &wb; core_take_and_unlock(me, &wb, prev_wb);
#else
                pthread_mutex_lock(&G); core_put(me); pthread_mutex_unlock(&G);
                struct timespec ts = {0, (long)backoff}; nanosleep(&ts, 0);
                pthread_mutex_lock(&G); core_take(me); pthread_mutex_unlock(&G);
#endif
            } else if (!give) {
#ifdef SCHED_OPT_SUPPORTED
                if (sched_opt_on() && cores_enabled() && me && (me->yrun_cnt & 31u)) __asm__ volatile("yield");
                else sched_yield();
#else
                sched_yield();
#endif
            }
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#else
#ifdef GAME_BOTW
            if (me && me->handle == g_main_handle) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#else
            if (me && me->handle == 0x1001) { g_main_yield_ns += now_ns() - y0; g_main_yield_n++; }
#endif
#endif
#endif
        }
        if (ns > 0) {
#ifdef SCHED_OPT_SUPPORTED
            wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
            pthread_mutex_lock(&G);
            g_wb_cur = &wb;
            core_take_and_unlock(self, &wb, prev_wb);
#else
            pthread_mutex_lock(&G); core_take(self); pthread_mutex_unlock(&G);
#endif
        }

        return 1;
    }
    case 0x0C: {
#ifdef SCHED_OPT_SUPPORTED
        if (sched_opt_on() && (uint32_t)regs[1] == H_CUR_THREAD) {
            thr_t *t = me_or_null();
            if (t) { regs[0] = 0; regs[1] = (uint64_t)__atomic_load_n(&t->prio, __ATOMIC_RELAXED); return 1; }
        }
#endif
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)t->prio : 0; pthread_mutex_unlock(&G);return 1;
    }
    case 0x0D: {
        if(regs[1]<28||regs[1]>59){regs[0]=R_BAD_STATE;return 1;}
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G); g_wb_cur = &wb;
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) {
            __atomic_store_n(&t->prio, (int)regs[1], __ATOMIC_RELAXED);
            if (t->cqueued) core_waiter_recheck(t);
            if (t->wkind == 1 && t->waddr) pi_recheck_owner(t->waddr);
            thr_t *me = me_or_null();
            if (t != me && t->cur_core >= 0) core_owner_recheck(t);
            volatile uint16_t *me_tlr = me ? __atomic_load_n(&me->tlr16, __ATOMIC_ACQUIRE) : NULL;
            if (me && me->cur_core >= 0 && !(me_tlr && me_tlr[0x100 / 2]) && core_owner_beaten(me)) {
                regs[0] = 0;
                core_put(me);
                core_take_and_unlock(me, &wb, prev_wb);
                return 1;
            }
            if (t == me && t->cur_core >= 0) core_owner_recheck(t);
        }
        regs[0] = t ? 0 : R_BAD_HANDLE;
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
        return 1;
#else
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) __atomic_store_n(&t->prio, (int)regs[1], __ATOMIC_RELAXED);
        regs[0] = t ? 0 : R_BAD_HANDLE;pthread_mutex_unlock(&G); return 1;
#endif
    }
    case 0x0E: { pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[2], O_THREAD);
                 regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? (uint64_t)(uint32_t)t->core : 0; regs[2] = t ? t->mask : 0;pthread_mutex_unlock(&G); return 1; }
#if defined(GAME_DREAD)
    case 0x0F: {  // SetThreadCoreMask(w0, w1 ideal core, x2 mask): -2 = the process's default core, -1 (don't care) / -3 (no update) leave the ideal core unchanged
#else
    case 0x0F: {  // SetThreadCoreMask(w0, w1 理想核, x2 掩码)：-1 = 用进程缺省、-2/-3 = 不改理想核；宿主只记账 | SetThreadCoreMask(w0, w1 ideal core, x2 mask): -1 = use the process default, -2/-3 = leave the ideal core unchanged; the host only keeps the bookkeeping
#endif
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G); g_wb_cur = &wb;
#else
        pthread_mutex_lock(&G);
#endif
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
#elif defined(GAME_DREAD)
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -2) t->core = runtime_npdm_default_core(); if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); } }   // migrate off a core no longer allowed
#else
#ifdef GAME_BOTW
        if (t) { int c = (int)regs[1]; uint64_t m = regs[2]; uint32_t r = 0;
                 if (c == -2) { c = PROCESS_IDEAL_CORE; m = 1ull << c; }
                 else if ((m | PROCESS_CORE_MASK) != PROCESS_CORE_MASK) r = R_BAD_CORE;
                 else if (!m) r = R_BAD_COMBO;
                 else if (c >= 0 && c <= 2) { if (!((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c == -3) { c = t->core; if (c >= 0 && !((m >> c) & 1)) r = R_BAD_COMBO; }
                 else if (c != -1) r = R_BAD_CORE;
                 if (!r) { t->core = c; t->mask = m;
#ifdef SCHED_OPT_SUPPORTED
                           if (t->cqueued) core_waiter_recheck(t);
                           else if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); regs[0] = 0; core_take_and_unlock(t, &wb, prev_wb); return 1; }
                           else if (t->cur_core >= 0) core_owner_recheck(t);
#else
                           if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); }
#endif
                 }   // migrate off a core no longer allowed
                 regs[0] = r;
#ifdef SCHED_OPT_SUPPORTED
                 g_wb_cur = prev_wb; pthread_mutex_unlock(&G); if (wb.n) wb_flush(&wb);
#else
                 pthread_mutex_unlock(&G);
#endif
                 return 1; }
#else
        if (t) { int c = (int)regs[1]; if (c >= 0) t->core = c; else if (c == -1) t->core = 0; if (regs[2]) t->mask = regs[2];
#ifdef SCHED_OPT_SUPPORTED
                 if (t->cqueued) core_waiter_recheck(t);
                 else if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); regs[0] = 0; core_take_and_unlock(t, &wb, prev_wb); return 1; }
                 else if (t->cur_core >= 0) core_owner_recheck(t);
#else
                 if (t == cur() && t->cur_core >= 0 && !core_allowed(t, t->cur_core)) { core_put(t); core_take(t); }
#endif
        }   // migrate off a core no longer allowed
#endif
#endif
#endif
        regs[0] = t ? 0 : R_BAD_HANDLE;
#ifdef SCHED_OPT_SUPPORTED
        g_wb_cur = prev_wb; pthread_mutex_unlock(&G); if (wb.n) wb_flush(&wb);
#else
        pthread_mutex_unlock(&G);
#endif
        return 1;
    }
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    case 0x10: { thr_t *t = cur(); int c = __atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE); regs[0] = (uint64_t)(uint32_t)(c >= 0 ? c : t->core); return 1; }   // GetCurrentProcessorNumber
#else
#if defined(GAME_ACNH)
    case 0x10: { thr_t *t = cur(); int c = atomic_load_explicit(&t->cur_core, memory_order_acquire); regs[0] = (uint64_t)(uint32_t)(c >= 0 ? c : t->core); ACNH_CORE_EV(t, (int)regs[0], 'R'); return 1; }   // GetCurrentProcessorNumber
#elif defined(GAME_KIRBY)
    case 0x10: { thr_t *t = cur(); int c = atomic_load_explicit(&t->cur_core, memory_order_acquire); regs[0] = (uint64_t)(uint32_t)(c >= 0 ? c : t->core); return 1; }   // GetCurrentProcessorNumber
#else
    case 0x10: { thr_t *t = cur(); int c = __atomic_load_n(&t->cur_core, __ATOMIC_ACQUIRE); regs[0] = (uint64_t)(uint32_t)(c >= 0 ? c : t->core); return 1; }   // GetCurrentProcessorNumber
#endif
#endif
    case 0x25: {
#ifdef SCHED_OPT_SUPPORTED
        if (sched_opt_on() && (uint32_t)regs[1] == H_CUR_THREAD) {
            thr_t *t = me_or_null();
            if (t) { regs[0] = 0; regs[1] = t->id; return 1; }
        }
#endif
        pthread_mutex_lock(&G);thr_t *t = h_get((uint32_t)regs[1], O_THREAD); regs[0] = t ? 0 : R_BAD_HANDLE; regs[1] = t ? t->id : 0;pthread_mutex_unlock(&G); return 1;
    }

    case 0x1A: {  // ArbitrateLock(w0 持有者句柄, x1 地址, w2 本线程标签) | ArbitrateLock(w0 owner handle, x1 address, w2 this thread's tag)
        thr_t *t = cur(); uint64_t addr = regs[1];
#ifdef SCHED_OPT_SUPPORTED
#ifndef GAME_BOTW
        if (sched_opt_on() && ld32(addr) != ((uint32_t)regs[0] | WAITERS_BIT)) { regs[0] = 0; return 1; }
#endif
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
#ifdef GAME_BOTW
        tag_check(t, (uint32_t)regs[2], "ArbitrateLock", addr);
#endif
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) {
            t->waddr = addr; t->wtag = (uint32_t)regs[2];
#ifdef GAME_BOTW
            for (thr_t *o = g_core_wait; o; o = o->cnext) if (o->handle == (uint32_t)regs[0]) {
                if (o->park_mode == 2) { o->park_mode = 0; sched_unpark(o); }
                else pthread_cond_signal(&o->cv);
                break;
            }   // an owner waiting for a core looks again (eff_prio)
#endif
            r = block_and_unlock(t, 1, -1, &wb, prev_wb);
            regs[0] = (uint64_t)r; return 1;
        }
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
        regs[0] = (uint64_t)r; return 1;
#else
        pthread_mutex_lock(&G);
        int64_t r = 0;
        if (ld32(addr) == ((uint32_t)regs[0] | WAITERS_BIT)) { t->waddr = addr; t->wtag = (uint32_t)regs[2]; r = block(t, 1, -1); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
#endif
    }
    case 0x1B: {
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G); g_wb_cur = &wb;
        lock_handoff(regs[0]);
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
#else
        pthread_mutex_lock(&G); lock_handoff(regs[0]); pthread_mutex_unlock(&G);
#endif
        regs[0] = 0; return 1;
    }
    case 0x1C: {  // WaitProcessWideKeyAtomic(x0 锁地址, x1 条件键, w2 标签, x3 超时) | WaitProcessWideKeyAtomic(x0 lock address, x1 condition key, w2 tag, x3 timeout)
        thr_t *t = cur(); uint64_t addr = regs[0], key = regs[1];
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
#else
        pthread_mutex_lock(&G);
#endif
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#ifdef GAME_BOTW
        tag_check(t, (uint32_t)regs[2], "WaitProcessWideKeyAtomic", addr);
#endif
#endif
#endif
        // 顺序要紧：先置条件键 = 1，再放互斥锁。SDK 的 InternalConditionVariable::Signal 在用户态先读条件键、为 0 就不发 svc 0x1D；
        // 用户态抢互斥锁也不经过 G。原先先 lock_handoff 后置键：放锁后、置键前，别的线程可在用户态抢到锁、改完条件、读到键 0 就不唤醒，
        // 本线程随后挂上去永远等不到（并行负载下资源表读写锁 main+0x320e5e0 卡死：读者计数 0、锁空闲、写者条件键 1、写者仍在等）。
        // 挂进等待链在 block 里、仍持 G：svc 0x1D 要取 G，不会落在这之前
        // The order matters: first set the condition key = 1, then release the mutex. The SDK's InternalConditionVariable::Signal first reads the condition key in user mode, and does not issue svc 0x1D if it is 0;
        // grabbing the mutex in user mode does not go through G either. It used to do lock_handoff first and set the key after: after the release and before the key was set, another thread could grab the lock in user mode, change the condition, read key 0 and not wake anyone,
        // and this thread would then link itself in and wait forever (under parallel load the resource table read-write lock main+0x320e5e0 deadlocked: reader count 0, lock free, writer condition key 1, writer still waiting).
        // Linking into the wait chain happens inside block, still holding G: svc 0x1D has to take G, so it cannot land before this
#ifdef DM_TEST_HOOKS
#define CV_TEST_HOOK() { extern void (*dm_test_cv_after_release)(void); if (dm_test_cv_after_release) dm_test_cv_after_release(); }   // 单测：紧跟放锁之后、挂链之前 | Unit test: right after releasing the lock, before linking into the wait chain
#else
#define CV_TEST_HOOK()
#endif
#ifndef DM_TEST_CV_OLD_ORDER
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
        lock_handoff(addr); CV_TEST_HOOK();
#else   // 仅单测 t_condvar 的负对照：还原修复前「先放锁、后置键」的顺序 | Negative control for the unit test t_condvar only: restores the pre-fix order "release the lock first, set the key after"
        lock_handoff(addr); CV_TEST_HOOK();
        st32(key, 1);
        t->wkey = key; t->waddr = addr; t->wtag = (uint32_t)regs[2];
#endif
#ifdef SCHED_OPT_SUPPORTED
        int64_t r = block_and_unlock(t, 2, (int64_t)regs[3], &wb, prev_wb);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
#else
        int64_t r = block(t, 2, (int64_t)regs[3]);   // 超时：不重新拿锁（用户态自己拿） | Timeout: the lock is not re-acquired (user mode takes it itself)
        pthread_mutex_unlock(&G);
#endif
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x1D: {  // SignalProcessWideKey(x0 条件键, w1 个数，<=0 全部) | SignalProcessWideKey(x0 condition key, w1 count, <=0 all)
        uint64_t key = regs[0]; int cnt = (int)regs[1], n = 0;
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wbucket[wait_hash(key)]; w; w = w->bnext) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
#else
        pthread_mutex_lock(&G);
        for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(2, key)); n++) lock_acquire_for(w, w->waddr, w->wtag);   // 按内核顺序；转为锁等待或被唤醒后不再是 kind 2 | In kernel order; once turned into a lock wait or woken it is no longer kind 2
        int left = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 2 && w->wkey == key) { left = 1; break; }
        if (!left) st32(key, 0);
        pthread_mutex_unlock(&G);
#endif
        regs[0] = 0; return 1;
    }

    case 0x34: {  // WaitForAddress(x0 地址, w1 类型, w2 值, x3 超时)：0 小于则等、1 小于则减一再等、2 相等则等 | WaitForAddress(x0 address, w1 type, w2 value, x3 timeout): 0 wait if less than, 1 decrement if less than then wait, 2 wait if equal
        thr_t *t = cur(); uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2];
#ifdef SCHED_OPT_SUPPORTED
        if (sched_opt_on()) {
            uint32_t v0 = ld32(addr);
            int ok0 = type == 2 ? (int32_t)v0 == val : (int32_t)v0 < val;
            if (!ok0) { regs[0] = R_BAD_STATE; return 1; }
        }
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) {
            r = R_BAD_STATE;
            g_wb_cur = prev_wb;
            pthread_mutex_unlock(&G);
            if (wb.n) wb_flush(&wb);
        } else {
            t->waddr = addr;
            r = block_and_unlock(t, 3, (int64_t)regs[3], &wb, prev_wb);
        }
        regs[0] = (uint64_t)r; return 1;
#else
        pthread_mutex_lock(&G);
        int64_t r; uint32_t v = ld32(addr);
        int ok = type == 2 ? (int32_t)v == val : (int32_t)v < val;
        if (ok && type == 1) { while (!cas32(addr, &v, v - 1)) if (!((int32_t)v < val)) { ok = 0; break; } }
        if (!ok) r = R_BAD_STATE;
        else { t->waddr = addr; r = block(t, 3, (int64_t)regs[3]); }
        pthread_mutex_unlock(&G);
        regs[0] = (uint64_t)r; return 1;
#endif
    }
    case 0x35: {  // SignalToAddress(x0 地址, w1 类型, w2 值, w3 个数)：0 唤醒、1 相等则加一并唤醒、2 相等则按等待数改值并唤醒 | SignalToAddress(x0 address, w1 type, w2 value, w3 count): 0 wake, 1 increment if equal and wake, 2 if equal modify the value by waiter count and wake
        uint64_t addr = regs[0]; int type = (int)regs[1]; int32_t val = (int32_t)regs[2]; int cnt = (int)regs[3];
        int64_t r = 0;
#ifdef SCHED_OPT_SUPPORTED
        if (sched_opt_on() && type != 0 && ld32(addr) != (uint32_t)val) { r = R_BAD_STATE; goto sig_addr_done; }
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
        int nw = 0; for (thr_t *w = g_wbucket[wait_hash(addr)]; w; w = w->bnext) if (w->wkind == 3 && w->waddr == addr) nw++;
#else
        pthread_mutex_lock(&G);
        int nw = 0; for (thr_t *w = g_wait; w; w = w->next) if (w->wkind == 3 && w->waddr == addr) nw++;
#endif
        if (type != 0) {
            int32_t nv = signal_value(type, val, cnt, nw);
            uint32_t e = (uint32_t)val;
            if (!cas32(addr, &e, (uint32_t)nv)) r = R_BAD_STATE;
        }
        if (!r && nw) { int n = 0;
            for (thr_t *w; (cnt <= 0 || n < cnt) && (w = pick(3, addr)); n++) wake(w, 0); }
#ifdef SCHED_OPT_SUPPORTED
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
    sig_addr_done:
#else
        pthread_mutex_unlock(&G);
#endif
        regs[0] = (uint64_t)r; return 1;
    }

    case 0x45: {  // CreateEvent(→w1 写端, w2 读端) | CreateEvent(→w1 write end, w2 read end)
        event_t *e = calloc(1, sizeof *e); e->refs = 2;
        pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e), hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G);
        regs[0] = 0; regs[1] = hw; regs[2] = hr; return 1;
    }
    case 0x11: case 0x12: case 0x17: {  // SignalEvent(写端) / ClearEvent(任一端) / ResetSignal(读端，未触发报错) | SignalEvent(write end) / ClearEvent(either end) / ResetSignal(read end, error if not signaled)
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G); g_wb_cur = &wb;
#else
        pthread_mutex_lock(&G);
#endif
        // SignalEvent 只认写端；ClearEvent 两端都认；ResetSignal 只认读端
        // SignalEvent accepts only the write end; ClearEvent accepts both ends; ResetSignal accepts only the read end
        uint32_t h = (uint32_t)regs[0];
        event_t *e = num == 0x11 ? h_peek(h, O_EVENT_W) : num == 0x17 ? h_peek(h, O_EVENT_R)
                   : (h_peek(h, O_EVENT_W) ? h_peek(h, O_EVENT_W) : h_peek(h, O_EVENT_R));
        int64_t r = 0;
        if (!e) { r = (num == 0x17 && h_peek(h, O_THREAD)) ? R_BAD_STATE : R_BAD_HANDLE;
                  if (r == R_BAD_HANDLE) LOG("事件 SVC %#x 句柄无效 %#x", num, h); }
        else if (num == 0x11) { e->signaled = 1; wake_sync_waiters(); }
        else if (num == 0x17 && !e->signaled) r = R_BAD_STATE;
        else e->signaled = 0;
#ifdef SCHED_OPT_SUPPORTED
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
#else
        pthread_mutex_unlock(&G);
#endif
        regs[0] = (uint64_t)r; return 1;
    }
    case 0x18: {  // WaitSynchronization(→w1 下标; x1 句柄数组, w2 个数, x3 超时) | WaitSynchronization(→w1 index; x1 handle array, w2 count, x3 timeout)
        thr_t *t = cur(); const uint32_t *hs = (const uint32_t *)regs[1]; int n = (int)regs[2]; int64_t ns = (int64_t)regs[3];
        if(n<0||n>64||(!hs&&n)){regs[0]=R_BAD_STATE;return 1;}
        uint64_t now0 = ns > 0 ? (dm_detclock_enabled() ? guest_ns() : (uint64_t)now_mono_ns()) : 0;
        uint64_t deadline = ns > 0 ? ((uint64_t)ns > UINT64_MAX - now0 ? UINT64_MAX : now0 + (uint64_t)ns) : 0;
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G);
        g_wb_cur = &wb;
#else
        pthread_mutex_lock(&G);
#endif
        t->nwh = n; for (int i = 0; i < n && i < 4; i++) t->wh[i] = hs[i];
        int64_t r; int idx = -1;
        for (;;) {
            if (t->cancel) { t->cancel = 0; r = R_CANCELLED; break; }
            int bad = 0;
            for (int i = 0; i < n && idx < 0; i++) if (sig_obj(hs[i], &bad)) idx = i;
            if (bad) { r = R_BAD_HANDLE; break; }
            if (idx >= 0) { r = 0; break; }
            uint64_t now_cur = ns > 0 ? (dm_detclock_enabled() ? guest_ns() : (uint64_t)now_mono_ns()) : 0;
            if (ns == 0 || (ns > 0 && now_cur >= deadline)) { r = R_TIMEOUT; break; }
            int64_t left = ns < 0 ? -1 : (deadline - now_cur > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)(deadline - now_cur));
#ifdef SCHED_OPT_SUPPORTED
            if (sched_opt_on() && !(left > 0 && dm_detclock_enabled())) {
                if (block_sync_wait_relock(t, left, &wb, prev_wb) == R_TIMEOUT) { r = R_TIMEOUT; break; }
                continue;
            }
            wb_flush_in_lock();
            g_wb_cur = NULL;
            core_cancel_wait(t);
            int64_t br = block(t, 4, left);
            g_wb_cur = &wb;
            if (br == R_TIMEOUT) { r = R_TIMEOUT; break; }
#else
            if (block(t, 4, left) == R_TIMEOUT) { r = R_TIMEOUT; break; }
#endif
        }
#ifdef SCHED_OPT_SUPPORTED
        if (cores_enabled() && t->cur_core < 0) {
            core_take_and_unlock(t, &wb, prev_wb);
        } else {
            g_wb_cur = prev_wb;
            pthread_mutex_unlock(&G);
            if (wb.n) wb_flush(&wb);
        }
#else
        pthread_mutex_unlock(&G);
#endif
        regs[0] = (uint64_t)r; regs[1] = idx >= 0 ? (uint64_t)idx : 0; return 1;
    }
    case 0x19: {  // CancelSynchronization(w0 线程) | CancelSynchronization(w0 thread)
#ifdef SCHED_OPT_SUPPORTED
        wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
        pthread_mutex_lock(&G); g_wb_cur = &wb;
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        g_wb_cur = prev_wb;
        pthread_mutex_unlock(&G);
        if (wb.n) wb_flush(&wb);
#else
        pthread_mutex_lock(&G);
        thr_t *t = h_get((uint32_t)regs[0], O_THREAD);
        if (t) { t->cancel = 1; if (t->wkind == 4) wake(t, -1); }
        pthread_mutex_unlock(&G);
#endif
        regs[0] = t ? 0 : R_BAD_HANDLE; return 1;
    }
    case 0x16: {  // CloseHandle(w0)：事件两端都关才释放；线程句柄关闭后槽位回收，对象在线程也退出后释放 | CloseHandle(w0): an event is freed only when both ends are closed; after a thread handle is closed the slot is recycled, and the object is freed once the thread has also exited
        pthread_mutex_lock(&G);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
#else
#ifdef GAME_BOTW
        unsigned i = h_index((uint32_t)regs[0]);int valid=0;
#else
        unsigned i = (uint32_t)regs[0] - 0x1000;int valid=0;
#endif
#endif
#endif
        if (i > 0 && i < MAX_H && (g_h[i].type == O_EVENT_R || g_h[i].type == O_EVENT_W)) {
            if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);   // 绑定随写端结束 | the binding ends with its write end
            valid=1;event_t *e = g_h[i].obj; if (--e->refs == 0) free(e);
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
        } else if (i > 0 && i < MAX_H && (g_h[i].type == O_SESSION || g_h[i].type == O_TMEM)) {
            valid=1;void *o = g_h[i].obj; int session = g_h[i].type == O_SESSION;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            pthread_mutex_unlock(&G);
            if (session) runtime_ipc_session_closed(o); else runtime_ipc_tmem_closed(o);
            pthread_mutex_lock(&G);
        } else if (i > 0 && i < MAX_H && g_h[i].type == O_THREAD) {
            valid=1;thr_t *t = g_h[i].obj;
            g_h[i].type = O_FREE; g_h[i].obj = NULL;
            t->closed = 1;
            if (t->exited) thr_free(t);
        }
        pthread_mutex_unlock(&G);
        regs[0] = valid?0:R_BAD_HANDLE; return 1;
    }
    }
    return 0;
}

// ---------- IPC support (ipc.c): sessions, transfer memory and service-owned events ----------
// Weak fallbacks keep standalone thread tests linkable; the runtime links the real ipc.c versions.
__attribute__((weak)) void runtime_ipc_session_closed(void *s) { (void)s; die("IPC session closed without ipc.c"); }
__attribute__((weak)) void runtime_ipc_tmem_closed(void *t) { (void)t; die("transfer memory closed without ipc.c"); }
uint32_t runtime_handle_new(int session, void *obj) { pthread_mutex_lock(&G); uint32_t h = h_new(session ? O_SESSION : O_TMEM, obj); pthread_mutex_unlock(&G); return h; }
void *runtime_handle_get(uint32_t h, int session) { pthread_mutex_lock(&G); void *o = h_peek(h, session ? O_SESSION : O_TMEM); pthread_mutex_unlock(&G); return o; }
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* Removes a session handle without closing the session (ipc.c: a session made inside a CMIF domain becomes a domain object). */
#else
/* Removes a session handle without closing the session (ipc.c, shared/: a session made inside a CMIF domain becomes a
   domain object). */
#endif
#endif
void *runtime_handle_take_session(uint32_t h) {
    pthread_mutex_lock(&G); void *o = h_peek(h, O_SESSION);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    if (o) { unsigned i = h - 0x1000; g_h[i].type = O_FREE; g_h[i].obj = NULL; }
#else
    if (o) {
#ifdef GAME_BOTW
        unsigned i = h_index(h);
#else
        unsigned i = h - 0x1000;
#endif
        g_h[i].type = O_FREE; g_h[i].obj = NULL;
    }
#endif
#endif
    pthread_mutex_unlock(&G); return o;
}
// Service-side event: returns the writable handle kept by the service.
uint32_t runtime_event_new(void) {
    event_t *e = calloc(1, sizeof *e); if (!e) die("event allocation"); e->refs = 1;
    pthread_mutex_lock(&G); uint32_t hw = h_new(O_EVENT_W, e); pthread_mutex_unlock(&G); return hw;
}
// Copy-handle transfer of the readable end: each call gives the client its own handle to the same event.
uint32_t runtime_event_readable(uint32_t hw) {
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->refs++; uint32_t hr = h_new(O_EVENT_R, e); pthread_mutex_unlock(&G); return hr;
}
void runtime_event_signal(uint32_t hw) {
#ifdef SCHED_OPT_SUPPORTED
    wake_batch_t wb = {0}, *prev_wb = g_wb_cur;
    pthread_mutex_lock(&G); g_wb_cur = &wb;
    event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters();
    g_wb_cur = prev_wb;
    pthread_mutex_unlock(&G);
    if (wb.n) wb_flush(&wb);
#else
    pthread_mutex_lock(&G); event_t *e = h_get(hw, O_EVENT_W); if (!e) die("service event handle %#x", hw);
    e->signaled = 1; wake_sync_waiters(); pthread_mutex_unlock(&G);
#endif
}

// ---------- Diagnostics: TOTK_DUMP_AFTER=<seconds> prints every guest thread's wait state and guest return chain ----------
#include "mach_vm_compat.h"
#include <unistd.h>
__attribute__((weak)) void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "%#llx", (unsigned long long)a); }   // loader.c names modules
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
__attribute__((weak)) void runtime_frametrace_event(int kind) { (void)kind; }   // hle_nvn.c; the 1.4.3 Mac runtime's "frametrace" diagnostic defines it (game_patches_v143.c)
__attribute__((weak)) uint64_t runtime_vr_camera_block(void) { return 0; }   // nvn_mtl.m stereo replay: the main scene camera's constant block (game_patches_v143.c; none elsewhere)
#endif
#endif
__attribute__((weak)) uint64_t runtime_account_lock_owner(void) { return 0; }   // account.c is not linked into the thread probe
__attribute__((weak)) void runtime_hle_describe(unsigned i, char *out, size_t n) { snprintf(out, n, "wrapper %u", i); }   // hle_stack.c names it
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX) || defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
__attribute__((weak)) void *runtime_symbol(const char *name) { (void)name; return NULL; }   // loader.c; the thread probes link threads.c without it (flag thread_cpu then reads no game thread names)

/* ---------- flag thread_cpu <seconds>: every thread's CPU over the next seconds (thread_cpu.h; user 2026-12-11: "记录清楚
   cpu gpu 各种成本 详细记录") ----------
   On a helper thread of its own: the guest threads are copied under G before each snapshot (so describing one takes no
   lock) and go by the game's own name for them. Every game thread starts at the same SDK entry (2026-12-11: the 56
   CreateThread of a 1.4.3 run all have one entry), so the name is read from nn::os: the current ThreadType is at
   TLR + c and its name pointer at ThreadType + n, both offsets taken at the first report from the sdk module's own
   accessors (GetCurrentThread: the TLR read, the rewriter's site tpidrro_r, then ldr x0, [x8, #c]; ret;
   GetThreadNamePointer: ldr x0, [x0, #n]; ret; 1.4.3 and the NS2 Edition: c = 0x1f8, n = 0x1a0). A thread with no TLR
   yet (recorded at its first SVC, totk_note_self), other code in those accessors, or a name that is not printable
   ASCII: the thread goes by its priority. Game memory is read with mach_vm_read_overwrite (a thread may exit meanwhile).
   Threads that have exited are left out of the copy (a new thread may get the port name). One report at a time. */
enum { GUEST_COPY = 512, GUEST_NAME = 32 };
typedef struct { mach_port_t mport; uint64_t tlr; int prio, core; uint32_t handle; char name[GUEST_NAME]; } guest_copy;
static guest_copy g_guests[GUEST_COPY];
static int g_nguests, g_tt_off = -1, g_name_off = -1, g_name_offsets_read;
static _Atomic int g_thread_cpu_busy;
static int game_read(uint64_t at, void *out, size_t n) {
    mach_vm_size_t got = 0;
    return at && mach_vm_read_overwrite(mach_task_self(), at, n, (mach_vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == n;
}
static void name_offsets_read(void) {
    if (g_name_offsets_read) return;
    g_name_offsets_read = 1;
    uint32_t cur[3], name[2];
    if (game_read((uintptr_t)runtime_symbol("_ZN2nn2os16GetCurrentThreadEv"), cur, sizeof cur) && tcpu_tlr_read(cur[0]))
        g_tt_off = tcpu_ldr_ret(cur + 1, 8);
    if (game_read((uintptr_t)runtime_symbol("_ZN2nn2os20GetThreadNamePointerEPKNS0_10ThreadTypeE"), name, sizeof name))
        g_name_off = tcpu_ldr_ret(name, 0);
    if (g_tt_off >= 0 && g_name_off >= 0)
        fprintf(stderr, "[thread-cpu] the game's thread names: ThreadType at TLR + %#x, its name pointer at + %#x (the SDK's accessors)\n", g_tt_off, g_name_off);
    else fprintf(stderr, "[thread-cpu] the game's thread names unread: GetCurrentThread %s, GetThreadNamePointer %s; threads go by priority\n",
                 g_tt_off >= 0 ? "ok" : "not found or other code", g_name_off >= 0 ? "ok" : "not found or other code");
}
static void guest_name_read(guest_copy *g) {
    uint64_t tt = 0, at = 0;
    g->name[0] = 0;
    if (!g->tlr || g_tt_off < 0 || g_name_off < 0 || !game_read(g->tlr + (uint64_t)g_tt_off, &tt, sizeof tt) || !tt ||
        !game_read(tt + (uint64_t)g_name_off, &at, sizeof at) || !at) return;
    char s[GUEST_NAME];
    size_t n = sizeof s, page = 0x4000 - (at & 0x3fff);   /* a name near a page end: only up to it */
    if (!game_read(at, s, n) && !(page < n && game_read(at, s, n = page))) return;
    if (tcpu_name_ok(s, n)) memcpy(g->name, s, sizeof g->name);
}
static void guest_copy_take(void) {
    pthread_mutex_lock(&G);
    g_nguests = 0;
    for (thr_t *t = g_all; t && g_nguests < GUEST_COPY; t = t->all)
        if (t->mport && !t->exited)
            g_guests[g_nguests++] = (guest_copy){t->mport, (uintptr_t)t->tlr16, t->prio, t->core, t->handle, {0}};
    pthread_mutex_unlock(&G);
    name_offsets_read();
    for (int i = 0; i < g_nguests; i++) guest_name_read(&g_guests[i]);
}
static int guest_thread_describe(mach_port_t port, char *group, size_t gn, char *detail, size_t dn) {
    for (int i = 0; i < g_nguests; i++) {
        const guest_copy *t = &g_guests[i];
        if (t->mport != port) continue;
        if (t->name[0]) snprintf(group, gn, "game %s", t->name);
        else snprintf(group, gn, "game thread with no name read, priority %d", t->prio);
        snprintf(detail, dn, "handle %#x, priority %d, ideal core %d", t->handle, t->prio, t->core);
        return 1;
    }
    return 0;
}
static void *thread_cpu_main(void *arg) {
    int seconds = (int)(intptr_t)arg;
    pthread_setname_np("thread-cpu");
    tcpu_row *before = calloc(TCPU_MAX, sizeof *before), *after = calloc(TCPU_MAX, sizeof *after);
    uint64_t t0 = now_ns();
    guest_copy_take(); int nb = before ? tcpu_snapshot(before, TCPU_MAX, guest_thread_describe) : -1;
    struct timespec rest = {seconds, 0};
    while (nanosleep(&rest, &rest) && errno == EINTR) {}
    guest_copy_take(); int na = after ? tcpu_snapshot(after, TCPU_MAX, guest_thread_describe) : -1;
    double span = (now_ns() - t0) / 1e9;
    if (nb < 0 || na < 0) fputs("[thread-cpu] no snapshot (memory or task_threads)\n", stderr);
    else tcpu_report(stderr, before, nb, after, na, span);
    free(before); free(after);
    atomic_store(&g_thread_cpu_busy, 0);
    return NULL;
}
static void thread_cpu_start(int seconds) {
    if (seconds < 1 || seconds > 600) { fprintf(stderr, "[thread-cpu] flag thread_cpu takes 1..600 seconds, not %d\n", seconds); return; }
    if (atomic_exchange(&g_thread_cpu_busy, 1)) { fputs("[thread-cpu] a report is already under way\n", stderr); return; }
    fprintf(stderr, "[thread-cpu] every thread's CPU over the next %d s\n", seconds);
    pthread_t th;
    if (pthread_create(&th, NULL, thread_cpu_main, (void *)(intptr_t)seconds)) {
        atomic_store(&g_thread_cpu_busy, 0); fputs("[thread-cpu] no helper thread\n", stderr); return;
    }
    pthread_detach(th);
}

/* ---------- flag cpu_profile <seconds>: the functions that use the CPU over the next seconds (thread_cpu.h cprof_*) ----------
   On a helper thread like thread_cpu's (one report of the two at a time): the same snapshots and thread groups before and
   after, the sampling rounds in between, TOTK_CPU_PROFILE_US microseconds apart on average (200 to 100000; 2000). The
   sampler keeps a core busy reading the clock between rounds (thread_cpu.h: its timer would bring other threads' timers
   forward); TOTK_CPU_PROFILE_WAIT=sleep has it sleep instead. The report goes to stderr ("[cpu-profile]"), every stack to
   TOTK_CPU_PROFILE_FILE when it is set (the folded form, written at the end). The game's code is named module+offset
   (runtime_describe_address, loader.c), ours and the system's by dladdr. 1 to 120 seconds (the stack table's size). */
static uintptr_t cpu_profile_name(uintptr_t pc, int ret, char *frame, size_t fn, char *func, size_t un) {
    return cprof_name_with(pc, ret, frame, fn, func, un, runtime_describe_address);
}
static void cpu_profile_write(cprof_t *p, const tcpu_row *before, int nb, const tcpu_row *after, int na) {
    const char *path = getenv("TOTK_CPU_PROFILE_FILE");
    FILE *stacks = path && *path ? fopen(path, "w") : NULL;
    if (path && *path && !stacks) fprintf(stderr, "[cpu-profile] cannot write %s: %s\n", path, strerror(errno));
    cprof_report(stderr, stacks, p, before, nb, after, na, cpu_profile_name);
    if (stacks && fclose(stacks)) fprintf(stderr, "[cpu-profile] writing %s failed: %s\n", path, strerror(errno));
    else if (stacks) fprintf(stderr, "[cpu-profile] stacks in %s\n", path);
}
static void *cpu_profile_main(void *arg) {
    int seconds = (int)(intptr_t)arg;
    pthread_setname_np("cpu-profile");
    const char *us = getenv("TOTK_CPU_PROFILE_US"), *wait = getenv("TOTK_CPU_PROFILE_WAIT");
    long step = us ? strtol(us, NULL, 10) : 2000;
    if (step < 200 || step > 100000) step = 2000;
    tcpu_row *before = calloc(TCPU_MAX, sizeof *before), *after = calloc(TCPU_MAX, sizeof *after);
    cprof_t *p = cprof_new((uint64_t)step * 1000);
    guest_copy_take(); int nb = before ? tcpu_snapshot(before, TCPU_MAX, guest_thread_describe) : -1;
    if (p && nb >= 0) cprof_run(p, seconds, wait && !strcmp(wait, "sleep") ? CPROF_SLEEP : CPROF_SPIN);
    guest_copy_take(); int na = after ? tcpu_snapshot(after, TCPU_MAX, guest_thread_describe) : -1;
    if (!p || nb < 0 || na < 0) fputs("[cpu-profile] no memory or no snapshot (task_threads)\n", stderr);
    else cpu_profile_write(p, before, nb, after, na);
    cprof_free(p); free(before); free(after);
    atomic_store(&g_thread_cpu_busy, 0);
    return NULL;
}
static void cpu_profile_start(int seconds) {
    if (seconds < 1 || seconds > 120) { fprintf(stderr, "[cpu-profile] flag cpu_profile takes 1..120 seconds, not %d\n", seconds); return; }
    if (atomic_exchange(&g_thread_cpu_busy, 1)) { fputs("[cpu-profile] a report is already under way\n", stderr); return; }
    fprintf(stderr, "[cpu-profile] sampling the running threads over the next %d s\n", seconds);
    pthread_t th;
    if (pthread_create(&th, NULL, cpu_profile_main, (void *)(intptr_t)seconds)) {
        atomic_store(&g_thread_cpu_busy, 0); fputs("[cpu-profile] no helper thread\n", stderr); return;
    }
    pthread_detach(th);
}

#endif
static void dump_chain(uint64_t lr, uint64_t fp) {
    char where[96]; runtime_describe_address(lr, where, sizeof where); fprintf(stderr, "    %s", where);
    for (int i = 0; i < 10 && fp && !(fp & 15); i++) {
        uint64_t f[2]; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), fp, 16, (mach_vm_address_t)(uintptr_t)f, &got) != KERN_SUCCESS || got != 16) break;
        runtime_describe_address(f[1], where, sizeof where); fprintf(stderr, " <- %s", where);
        if (f[0] == fp) break; fp = f[0];   // frames may move between the guest and host stacks
    }
    fputc('\n', stderr);
}
static void dump_threads(unsigned secs);
static void *dump_after(void *arg) { unsigned secs = (unsigned)(uintptr_t)arg; sleep(secs); dump_threads(secs); return NULL; }
/* TOTK_LISTCHECK=<heap-relative object offset>: watch the two intrusive lists at +0x48/+0x60 of one game allocator
   object (seen corrupted after the startup logo) and dump all threads the moment a node's next link is null. */
uint64_t runtime_heap_base(void) __attribute__((weak));
uint64_t runtime_heap_base(void) { return 0; }
static void *list_check(void *arg) {
    uint64_t off = (uint64_t)(uintptr_t)arg;
    for (;;) {
        usleep(200);
        uint64_t base = runtime_heap_base(); if (!base) continue;
        const uint64_t obj = base + off;
        for (int l = 0; l < 2; l++) {
            uint64_t sentinel = obj + (l ? 0x60 : 0x48), head[2]; mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), sentinel, 16, (mach_vm_address_t)(uintptr_t)head, &got) != KERN_SUCCESS) continue;
            uint64_t node = head[1];
            for (int n = 0; n < 100000 && node && node != sentinel; n++) {
                uint64_t link[2];
                if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)link, &got) != KERN_SUCCESS) break;
                if (!link[1]) {
                    usleep(50); uint64_t again[2];
                    if (mach_vm_read_overwrite(mach_task_self(), node, 16, (mach_vm_address_t)(uintptr_t)again, &got) == KERN_SUCCESS && !again[1]) {
                        fprintf(stderr, "[totk-listcheck] list +%#x node %#llx has null next (prev %#llx)\n", l ? 0x60 : 0x48, (unsigned long long)node, (unsigned long long)again[0]);
                        dump_threads(0); return NULL;
                    }
                    break;
                }
                node = link[1];
            }
        }
    }
}
static void dump_threads(unsigned secs) {
    int locked = 0; for (int i = 0; i < 100 && !(locked = pthread_mutex_trylock(&G) == 0); i++) usleep(10000);
    fprintf(stderr, "[totk-dump] global thread lock %s\n", locked ? "acquired" : "HELD BY ANOTHER THREAD (dumping without it)");
    fprintf(stderr, "[totk-dump] guest threads after %u s\n", secs);
    { fprintf(stderr, "[totk-dump] account lock owner host tid %llu\n", (unsigned long long)runtime_account_lock_owner()); }
    for (int c = 0; c < NCORE; c++) fprintf(stderr, "[totk-dump] core %d owner %#x for %.1f ms\n", c, g_core_owner[c] ? g_core_owner[c]->handle : 0,
                                            g_core_owner[c] ? (now_ns() - g_core_owner[c]->core_since) / 1e6 : 0.0);
    for (thr_t *w = g_core_wait; w; w = w->cnext) fprintf(stderr, "[totk-dump] core waiter %#x prio %d mask %#llx ideal %d\n", w->handle, w->prio, (unsigned long long)w->mask, w->core);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#ifdef GAME_BOTW
    fprintf(stderr, "[totk-dump] preemption signals %llu, cores given up in the signal handler %llu, refused outside game code %llu; "
            "not sent: %llu owner in a host function, %llu signal still pending; starvation grants %llu\n",
            (unsigned long long)g_preempt_kicks, (unsigned long long)g_preempt_async,
            (unsigned long long)atomic_load_explicit(&g_preempt_refused, memory_order_relaxed),
            (unsigned long long)g_kick_skip_host, (unsigned long long)g_kick_skip_pending, (unsigned long long)g_starve_grants);
    for (thr_t *w = g_core_wait; w; w = w->cnext) if (eff_prio(w) != w->prio) fprintf(stderr, "[totk-dump] core waiter %#x runs at %d (owns a mutex a better thread waits for)\n", w->handle, eff_prio(w));
#endif
#endif
#endif
    thr_t *run[64]; int nrun = 0;
    for (thr_t *t = g_all; t; t = t->all) {
        uint32_t word = 0; if (t->wkind == 1 && t->waddr) memcpy(&word, (const void *)(uintptr_t)t->waddr, 4);
        uint64_t htid = 0; if (t->pt) pthread_threadid_np(t->pt, &htid);
        fprintf(stderr, "[totk-dump] tid=%llu ", (unsigned long long)htid);
        fprintf(stderr, "core=%d mask=%#llx ", t->cur_core, (unsigned long long)t->mask);
        fprintf(stderr, "h=%#x prio=%d %s wait=%d addr=%#llx key=%#llx tag=%#x word=%#x last_svc=%#x nsvc=%llu\n", t->handle, t->prio,
                t->exited ? "exited" : t->started ? "run" : "new", t->wkind, (unsigned long long)t->waddr, (unsigned long long)t->wkey, t->wtag, word, t->last_svc, (unsigned long long)t->nsvc);
        if (t->wkind == 4) { fprintf(stderr, "    waiting on %d handle(s):", t->nwh); for (int i = 0; i < t->nwh && i < 4; i++) fprintf(stderr, " %#x", t->wh[i]); fputc('\n', stderr); }
        if (t->last_hle) { char nm[256]; runtime_hle_describe((unsigned)t->last_hle - 1, nm, sizeof nm); fprintf(stderr, "    last host call while tracing: %s\n", nm); }
        dump_chain(t->last_lr, t->last_fp);
        if (!t->wkind && !t->exited && t->mport && nrun < 64) run[nrun++] = t;
    }
    if (locked) pthread_mutex_unlock(&G);
    for (int i = 0; i < nrun; i++) { thr_t *t = run[i];
            if (t->mport == pthread_mach_thread_np(pthread_self())) continue;   /* dumping from a crashing guest thread: never suspend ourselves */
            fprintf(stderr, "[totk-dump] live h=%#x\n", t->handle);
            for (int k = 0; k < 3; k++) {
                arm_thread_state64_t st; mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
                thread_suspend(t->mport);
                kern_return_t kr = thread_get_state(t->mport, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt);
                thread_resume(t->mport);
                if (kr != KERN_SUCCESS) break;
                char a[96], b[96]; runtime_describe_address(arm_thread_state64_get_pc(st), a, sizeof a); runtime_describe_address(arm_thread_state64_get_lr(st), b, sizeof b);
                fprintf(stderr, "    live pc=%s lr=%s x0=%#llx x1=%#llx x8=%#llx\n", a, b, (unsigned long long)st.__x[0], (unsigned long long)st.__x[1], (unsigned long long)st.__x[8]);
                dump_chain(arm_thread_state64_get_lr(st), arm_thread_state64_get_fp(st));
                usleep(20000);
            }
    }
}
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
#else
#if defined(GAME_ACNH)
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
/* runtime/mem_scan.h: the mach ports of the running guest threads, so a diagnostic watchpoint is armed only where the
   game's code runs (as in TotK and OoT). */
int runtime_guest_thread_ports(unsigned *out, int max) {
    int n = 0; pthread_mutex_lock(&G);
    for (thr_t *t = g_all; t && n < max; t = t->all) if (t->started && !t->exited && t->mport) out[n++] = t->mport;
    pthread_mutex_unlock(&G); return n;
}
#elif defined(GAME_KIRBY)
void runtime_dump_threads(void) { dump_threads(0); }   // TOTK_INPUT_FILE "threads"
#else
void runtime_dump_threads(void) { dump_threads(0); }
/* runtime/mem_scan.h: the mach ports of the running guest threads, so a diagnostic watchpoint is armed only where the
   game's code runs (2026-10-27: armed in every thread, a read watch closed the game from a host thread). */
int runtime_guest_thread_ports(unsigned *out, int max) {
    int n = 0; pthread_mutex_lock(&G);
    for (thr_t *t = g_all; t && n < max; t = t->all) if (t->started && !t->exited && t->mport) out[n++] = t->mport;
    pthread_mutex_unlock(&G); return n;
}   // TOTK_INPUT_FILE "threads"
#endif
#endif
__attribute__((constructor)) static void dump_init(void) {
    const char *c = getenv("TOTK_LISTCHECK");
    if (c) { pthread_t th; pthread_create(&th, NULL, list_check, (void *)(uintptr_t)strtoull(c, NULL, 0)); pthread_detach(th); }
    const char *e = getenv("TOTK_DUMP_AFTER"); if (!e) return;
    pthread_t th; pthread_create(&th, NULL, dump_after, (void *)(uintptr_t)strtoul(e, NULL, 10)); pthread_detach(th);
}
#endif
#endif
