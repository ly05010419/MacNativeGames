#include <malloc/malloc.h>
// NVN 接口层：接管 main 导入的 nvnBootstrapLoader，sdk 里的 NVN 驱动整块不执行。
// 523 个 NVN 名字一律返回计数跳板（nvn_thunks.S），跳板再转到这里的实现：
//   · 有语义的（设备 / 内存池 / 贴图与采样器 / 队列 / 窗口 / 同步 / 事件 / 命令缓冲内存）按 NVN 语义实现，对象是真的；
//   · 只改 GPU 状态、没有 CPU 可见结果的（状态对象、绑定、绘制、清除…）录成命令，提交时回放；
//   · 其余（main 只加载不调用的 307 个 + 头文件无原型的）接 nvn_unimpl_entry：被调到即报红打印名字。
// GPU 地址 = CPU 地址（内存池用游戏给的真内存，同时建成零拷贝 MTLBuffer）。命令录进游戏给的命令内存，提交时回放成
// Metal 命令缓冲（nvn_mtl.m）：缓冲拷贝 / uniform 更新走 blit（GPU 时序），事件写值 / 计数器在 GPU 完成后写；
// 同步对象 = 提交栅栏值，等待只在 GPU 完成后放行。
// 每个实现都按 nvn_protos.h 的原型做编译期签名检查（NVNboolean 参数按 uint32_t 收、只看低 8 位）。
// 环境开关：DM_NVN_FRAMES=N 前 N 帧逐帧打印调用表（默认 3）；DM_NVN_TSV=路径 每帧调用表与计时写 TSV（DM_NVN_TSV_CALLS=0 只写计时）；DM_SLOWFRAME=1 只把掉帧的逐帧分项写进日志；DM_NVN_LOG=1 记对象创建。
// NVN interface layer: takes over the nvnBootstrapLoader imported by main; the NVN driver in sdk is not executed at all.
// All 523 NVN names return counting thunks (nvn_thunks.S), and the thunks forward to the implementations here:
//   - those with semantics (device / memory pools / textures and samplers / queue / window / sync / events / command buffer memory) are implemented per NVN semantics, and the objects are real;
//   - those that only change GPU state and have no CPU-visible result (state objects, bindings, draws, clears...) are recorded as commands and replayed at submit;
//   - the rest (the 307 that main only loads but never calls + those without a prototype in the header) go to nvn_unimpl_entry: reports a failure and prints the name when called.
// GPU address = CPU address (memory pools use the real memory given by the game, also built as zero-copy MTLBuffer). Commands are recorded into the command memory given by the game and replayed at submit into a
// Metal command buffer (nvn_mtl.m): buffer copies / uniform updates go through blit (GPU ordering), event value writes / counters are written after the GPU completes;
// sync object = submit fence value, and waits are released only after the GPU completes.
// Every implementation gets a compile-time signature check against the prototypes in nvn_protos.h (NVNboolean parameters are received as uint32_t, only the low 8 bits are looked at).
// Environment switches: DM_NVN_FRAMES=N prints the call table per frame for the first N frames (default 3); DM_NVN_TSV=path writes the per-frame call table and timing to a TSV (DM_NVN_TSV_CALLS=0 writes timing only); DM_SLOWFRAME=1 writes only the per-frame breakdown of dropped frames to the log; DM_NVN_LOG=1 logs object creation.
#include "../../host/hle.h"
#include "nvn_protos.h"
#include "nvn_count.h"
#include "nvn_tex.h"
#include "totk_prompt_icons.h"
#include "nvn_hmap.h"
#include "nvn_mtl.h"
#include "nvn_pace.h"
#include "nvn_diag_range.h"
#include "../../host/front.h"
#include "nvn_dirty.h"
#include "totk_vpool.h"
#include "totk_lifelog.h"
#include "totk_state_report.h"
#include <mach/mach_time.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <mach/mach.h>
#include <TargetConditionals.h>
#include <unistd.h>
#include <stdarg.h>
#include <pthread.h>
#include <os/lock.h>
#if TARGET_OS_OSX
#define DM_MEM_CAP_DEFAULT_GB 24
#else
#define DM_MEM_CAP_DEFAULT_GB 0
#endif
#include <pthread/qos.h>
#include <sys/resource.h>
#include <mach/thread_policy.h>
#include <assert.h>
#include <stdatomic.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>

// ---------- 槽表、跳板、未实现桩 ----------
// ---------- Slot table, thunks, unimplemented stubs ----------
typedef struct { _Atomic uint64_t cnt; void *fn; } nvn_slot_t;
nvn_slot_t nvn_slot[NVN_NFUNC];                 // 跳板按 i*16 访问，布局不可改 | The thunk accesses it by i*16; the layout must not change
_Static_assert(sizeof(nvn_slot_t) == 16, "跳板按 16 字节步长寻址");
extern void *nvn_thunk[NVN_NFUNC];
extern const char *nvn_names[NVN_NFUNC];
extern void nvn_unimpl_entry(void);
extern void nvn_prof_entry(void);
void *nvn_real[NVN_NFUNC];               // DM_NVN_PROF：计时包装调用的真实现 | DM_NVN_PROF: the real implementation called by the timing wrapper
_Atomic uint64_t nvn_prof_ticks[NVN_NFUNC]; // DM_NVN_PROF：各函数累计耗时（cntvct 计数） | DM_NVN_PROF: cumulative time of each function (cntvct counts)
static uint8_t g_unimpl_seen[NVN_NFUNC];

uint64_t nvn_unimpl_c(nvn_slot_t *slot, uint64_t x0, uint64_t x1, uint64_t x2) {
    unsigned i = (unsigned)(slot - nvn_slot);
    if (!g_unimpl_seen[i]++) LOG("【红】NVN 未实现被调用：%s (x0=%#llx x1=%#llx x2=%#llx)", nvn_names[i], x0, x1, x2);
#ifdef GAME_NS2
    /* A Switch 2 game in bring-up (docs/ns2-port.md): an unimplemented entry is named once and answers 0, so one run shows
       every entry the game reaches; what it should have done is missing from the picture. Open, per entry. */
    return 0;
#else
    die("unimplemented NVN call %s",nvn_names[i]);
#endif
}

#include "nvn_impl.h"

static int g_log;
uint64_t nvn_new_serial(void) { static _Atomic uint64_t n; return ++n; }
static unsigned g_nsem;                          // 语义实现个数（nvn_init_slots 填） | Number of semantic implementations (filled by nvn_init_slots)
#define OLOG(...) do { if (g_log) LOG("[nvn] " __VA_ARGS__); } while (0)

static void nvn_init_slots(void) {
    static int done; if (done) return; done = 1;
    g_log = getenv("DM_NVN_LOG") != NULL;
    unsigned long sz;
    const nvn_impl *im = (const nvn_impl *)getsectiondata(&_mh_execute_header, "__DATA", "swnvn", &sz);
    unsigned nim = im ? (unsigned)(sz / sizeof *im) : 0, hit = 0;
    for (unsigned i = 0; i < NVN_NFUNC; i++) nvn_slot[i].fn = (void *)nvn_unimpl_entry;
    for (unsigned k = 0; k < nim; k++) {
        unsigned i = 0;
        while (i < NVN_NFUNC && strcmp(nvn_names[i], im[k].name)) i++;
        if (i == NVN_NFUNC) die("NVN 实现 %s 不在 main 的名字表里", im[k].name);
        nvn_slot[i].fn = im[k].fn; hit++;
    }
    /* NVN_EXTRA implementations (totk_nvn_ext.c: the *Deferred binds and others outside the Switch 1 table) whose names the
       table has as well (the NVN2 names appended to names.txt): they fill those slots, else the lookup would find the
       table's unimplemented stub first (Donkey Kong Bananza: nvnCommandBufferBindTexturesDeferred). */
    const nvn_impl *ex = (const nvn_impl *)getsectiondata(&_mh_execute_header, "__DATA", "totknvnx", &sz);
    for (unsigned k = 0; ex && k < sz / sizeof *ex; k++)
        for (unsigned i = 0; i < NVN_NFUNC; i++)
            if (!strcmp(nvn_names[i], ex[k].name)) { if (nvn_slot[i].fn == (void *)nvn_unimpl_entry) { nvn_slot[i].fn = ex[k].fn; hit++; } break; }
    g_nsem = hit;
}

// TOTK: resolve an implemented entry by name (for NVN_EXTRA fallbacks that forward to regular entries).
void *nvn_slot_fn(const char *name) {
    nvn_init_slots();
    for (unsigned i = 0; i < NVN_NFUNC; i++) if (!strcmp(nvn_names[i], name)) return nvn_slot[i].fn;
    die("nvn_slot_fn: unknown %s", name);
}
void *runtime_hle_wrap(void *fn);   // runtime/hle_stack.c: run on the calling guest thread's host stack
void *runtime_hle_wrap_named(void *fn, const char *name);   // the same, with the NVN name for diagnostics (hletrace)
/* names.txt holds the Switch 1 NVN names first (523, up to nvnDeviceSetCheckpointMaxCallStacksDepth), then the Switch 2's
   NVN2 names and the later SDKs' (from seedds/nxnative's table, MIT). A Switch 1 game is answered from the first part only,
   as before: a name it looks up and does not get stays NULL for it, as its driver would have it. */
#ifdef GAME_NS2
#define NVN_LOOKUP_N NVN_NFUNC
#else
#define NVN_LOOKUP_N 523
#endif
_Static_assert(NVN_LOOKUP_N <= NVN_NFUNC, "names.txt");
static void *nvn_lookup(const char *name) {
    nvn_init_slots();
    for (unsigned i = 0; i < NVN_LOOKUP_N; i++)
        if (!strcmp(nvn_names[i], name)) return nvn_thunk[i];
    unsigned long sz = 0;
    const nvn_impl *ex = (const nvn_impl *)getsectiondata(&_mh_execute_header, "__DATA", "totknvnx", &sz);
    for (unsigned k = 0; ex && name && k < sz / sizeof *ex; k++) if (!strcmp(ex[k].name, name)) return ex[k].fn;
    LOG("【红】NVN 取址未知名字：%s（未实现：若被调用会跳到空地址）", name ? name : "(null)");
    return NULL;
}

// nvnBootstrapLoader 由 main 导入（sdk 定义）；强制接管后 sdk 的 NVN 驱动不再被引用
// nvnBootstrapLoader is imported by main (defined in sdk); after it is forcibly taken over, the NVN driver in sdk is no longer referenced
HLE_FORCE("nvnBootstrapLoader", "NVN 图形接口整块换成宿主空设备（后续 Metal），sdk 的 NVN 驱动不执行",
          void *, h_nvnBootstrapLoader, const char *name) { return runtime_hle_wrap_named(nvn_lookup(name), name); }

// ---------- 布尔参数：Switch 调用方不扩展，只看低 8 位 ----------
// ---------- Boolean parameters: Switch callers do not extend them, only look at the low 8 bits ----------
#define B(x) ((x) & 0xff)

#include "nvn_obj.h"
#include "totk_timeline.h"
void mtl_args_stats(uint64_t *enc, uint64_t *reuse);

// ---------- 设备 ----------
// ---------- Device ----------
// TOTK translation thread (see "translation thread" below)
static uint64_t fence_now(int *token);
static int fence_wait_to(uint64_t k, uint64_t kg, uint64_t timeout_ns);
static void x_drain(void);
static void replay_enter(void), replay_leave(void);   // the replay section (below)
/* guest queue ordering (nvn_queue_order.inc) */
static int qo_on(void); static void qo_init(void); static void qo_submit(const NVNqueue *q, int n, const uint64_t *h);
static int qo_fence_sync(const NVNqueue *q, sync_t *s); static int qo_sync_wait(const sync_t *s, uint64_t timeout);
static int qo_sync_wait_snapshot(const sync_t *s, uint64_t timeout, uint32_t *fenced_out, uint64_t *fence_out);
static void qo_sync_snapshot(const sync_t *s, uint32_t *fenced_out, uint64_t *fence_out);
static void qo_sync_publish(sync_t *s, uint32_t fenced, uint64_t fence);
static void qo_sync_forget(sync_t *s);
static int qo_present(const NVNqueue *q, win_t *o, int idx, double period, const int crop[4], uint64_t frame); static void qo_wait_present(int idx); static int g_qo_pdefer;
static void qo_queue_wait_sync(const NVNqueue *q, const sync_t *s); static void qo_drain(const NVNqueue *q); static void qo_cpu_signal(volatile uint32_t *val); static void qo_queue_flush(const NVNqueue *q);
static int async_replay(void);
static int call_stats_on(void);
static void call_stats_end(const void *cb, const uint8_t *copy);
NVN(nvnDeviceBuilderSetDefaults, void, NVNdeviceBuilder *b) { memset(b, 0, sizeof(dev_builder_t)); }
NVN(nvnDeviceBuilderSetFlags, void, NVNdeviceBuilder *b, int f) { ((dev_builder_t *)b)->flags = f; }
NVN(nvnDeviceInitialize, NVNboolean, NVNdevice *d, const NVNdeviceBuilder *b) {
    dev_t_ *o = (dev_t_ *)d; memset(o, 0, sizeof *o);
    o->magic = MAGIC('D', 'E', 'V', 0); o->flags = ((const dev_builder_t *)b)->flags;
    OLOG("DeviceInitialize %p flags=%#x", (void *)d, o->flags);
#ifdef GAME_NS2
    LOG("[nvn] device flags %#x: its textures use the %s order inside a GOB (nvn_tex.h NVN2_DEVICE_FLAG_X1_GOB)", o->flags,
        nvn_gob_switch2_of_device(o->flags) ? "Switch 2's" : "Tegra X1's");
#endif
    return 1;
}
NVN(nvnDeviceFinalize, void, NVNdevice *d) { ((dev_t_ *)d)->magic = 0; }
NVN(nvnDeviceGetProcAddress, PFNNVNGENERICFUNCPTRPROC, const NVNdevice *d, const char *name) {
    (void)d; return (PFNNVNGENERICFUNCPTRPROC)runtime_hle_wrap_named(nvn_lookup(name), name);
}
void mtl_wb_fence_done(void);   // TOTK: small render targets read from the CPU without an invalidate (grass cut map, nvn_mtl.m)

// 设备属性：Tegra X1 实测值（nnheaders nvn_DeviceConstantsNX.h，在 SMO 上逐项调 nvnDeviceGetInteger 得到）
// Device properties: values measured on Tegra X1 (nnheaders nvn_DeviceConstantsNX.h, obtained by calling nvnDeviceGetInteger item by item on SMO)
static const int g_devinfo[] = {
#if defined(GAME_BOTW) && !defined(GAME_BOTW190)   // 1.9.0 (SDK 20.5) takes the values below, as TOTK
    [0x00] = 53, [0x01] = 311,  // Breath of the Wild 1.6.0 main+0xe55304 requires major 53, minor >= 311 (botw.md).
#elif defined(GAME_OOT)
    [0x00] = 231, [0x01] = 40,   // Ocarina of Time (SDK 22): NVN2 231.40; unsupported calls still stop explicitly.
#elif defined(GAME_SPLR)
    [0x00] = 231, [0x01] = 39,   // Splatoon Raiders (SDK 21.4.4): NVN2 231.39. The game requires minor >= 39 (nxnative
                                 // dm/games/0400380020056000/README.md); 231.39 is the value its own sdk reports.
#elif defined(GAME_NS2)
    // NVN2 (Switch 2): Donkey Kong Bananza requires major 231, minor >= 30 and creates no graphics system otherwise (a null
    // read in its frame loop); found by seedds/nxnative (8dd0c98a, MIT). The minor moves with the SDK; nxnative reads it
    // from the game's own sdk (dm_sdk_nvn2_item), which this layer does not yet.
    [0x00] = 231, [0x01] = 30,
#else
    [0x00] = 55, [0x01] = 15,   // Experimental ABI target: TOTK main+e9d614 requires major 55, minor >= 15. Unsupported functions stop.
#endif
    [0x02] = 14, [0x03] = 65536, [0x04] = 256, [0x05] = 8, [0x06] = 16, [0x07] = 4, [0x08] = 16, [0x09] = 32,
    [0x0A] = 16, [0x0B] = 4, [0x0C] = 4, [0x0D] = 4, [0x0E] = 16, [0x0F] = 32, [0x10] = 32, [0x11] = 256, [0x12] = 256,
    [0x13] = 4, [0x14] = 8, [0x15] = 512, [0x16] = 256, [0x17] = 2, [0x18] = 256, [0x19] = 4096, [0x1A] = 131072,
    [0x1B] = 16, [0x1C] = 1536, [0x1D] = 1024, [0x1E] = 64, [0x1F] = 1536, [0x20] = 65535, [0x21] = 65535, [0x22] = 65535,
    [0x23] = 8, [0x24] = 1048576, [0x25] = 4096, [0x26] = 16, [0x27] = 4096, [0x28] = 1, [0x29] = 1, [0x2A] = 1,
    [0x2B] = 262144, [0x2C] = 15, [0x2D] = 2048, [0x2E] = 1, [0x2F] = 1, [0x30] = 14, [0x31] = 5, [0x32] = 1, [0x33] = 8,
    [0x34] = 8, [0x35] = 4, [0x36] = 32, [0x37] = 128, [0x38] = 32, [0x39] = 128, [0x3A] = 65536, [0x3B] = 1, [0x3C] = 4,
    [0x3D] = 16384, [0x3E] = 134217728, [0x3F] = 2048, [0x40] = 16384, [0x41] = 16384, [0x42] = 1, [0x43] = 1, [0x44] = 1,
    [0x45] = 1, [0x46] = 5, [0x47] = 1, [0x48] = 1, [0x49] = 1, [0x4A] = 1, [0x4B] = 1, [0x4C] = 1, [0x4D] = 16,
    [0x4E] = 1024, [0x4F] = 32, [0x50] = 4096, [0x51] = 65536, [0x52] = 65536, [0x53] = 256, [0x54] = 16384,
    [0x55] = 262144, [0x56] = 4096, [0x57] = 1, [0x58] = 4, [0x59] = 2, [0x5A] = 0, [0x5B] = 4096, [0x5C] = 16384,
    [0x5D] = 4096, [0x5E] = 128, [0x5F] = 4096,
};
NVN(nvnDeviceGetInteger, void, const NVNdevice *d, NVNdeviceInfo what, int *out) {
    (void)d;
    unsigned w = (unsigned)what;
#ifdef GAME_NS2
    /* Native shader/control storage uses 256-byte alignment in this backend. */
    if(w==0x67){*out=256;return;}
#endif
    // 0x5F 分离采样器绑定数、0x60/0x61 在 SMO 实测表里没有：0x5F 按采样器池上限给 4096 未核，0x60/0x61 报红给 0
    // 0x5F separate sampler binding count and 0x60/0x61 are not in the table measured on SMO: 0x5F is given 4096 per the sampler pool limit, unverified; 0x60/0x61 report a failure and return 0
    if (w >= sizeof g_devinfo / sizeof *g_devinfo) { die("unsupported NVN device property %#x", w); }
    *out = g_devinfo[w];
    OLOG("DeviceGetInteger %#x -> %d", w, *out);
}
/* Metal chooses fast-clear encodings itself; this backend has no programmable
 * NVN fast-clear registry. Report unavailable so the game retains normal clears. */
NVN(nvnDeviceRegisterFastClearColor, NVNboolean, NVNdevice *d,const float *color,NVNformat format){(void)d;(void)color;(void)format;return 0;}
// TOTK: fast-clear registration is an optimisation hint; "not registered" keeps the normal clear path.
NVN(nvnDeviceRegisterFastClearColori, NVNboolean, NVNdevice *d, const int *c, NVNformat f) { (void)d; (void)c; (void)f; return 0; }
NVN(nvnDeviceRegisterFastClearColorui, NVNboolean, NVNdevice *d, const uint32_t *c, NVNformat f) { (void)d; (void)c; (void)f; return 0; }
NVN_NOPROTO(nvnDeviceRegisterFastClearDepth, NVNboolean, NVNdevice *d) { (void)d; return 0; }
NVN(nvnDeviceGetImageHandle, NVNimageHandle, const NVNdevice *d, int id) { (void)d; return (NVNimageHandle)id; }
// 分离贴图 / 采样器句柄：值 = 描述符号（采样器号放 20 位以上，与组合句柄的位布局一致）
// Separate texture / sampler handles: value = descriptor index (the sampler index goes in bit 20 and above, consistent with the bit layout of combined handles)
// TOTK: combined handle = texture id (20 bits) | sampler id << 20, the encoding the replay layer decodes.
NVN(nvnDeviceGetTextureHandle, NVNtextureHandle, const NVNdevice *d, int tid, int sid) {
    (void)d; if (tid < 0 || tid >= (1 << 20) || sid < 0 || sid >= (1 << 12)) die("texture handle ids out of range %d/%d", tid, sid);
    return (NVNtextureHandle)((uint64_t)tid | (uint64_t)sid << 20);
}
NVN(nvnDeviceGetTexelFetchHandle, NVNtextureHandle, const NVNdevice *d, int tid) {
    (void)d; if (tid < 0 || tid >= (1 << 20)) die("texel fetch id out of range %d", tid); return (NVNtextureHandle)tid;
}
NVN(nvnDeviceGetSeparateTextureHandle, NVNseparateTextureHandle, const NVNdevice *d, int id) { (void)d; return (NVNseparateTextureHandle){(uint64_t)id}; }
NVN(nvnDeviceGetSeparateSamplerHandle, NVNseparateSamplerHandle, const NVNdevice *d, int id) { (void)d; return (NVNseparateSamplerHandle){(uint64_t)id << 20}; }
NVN(nvnDeviceInstallDebugCallback, void, NVNdevice *d, const PFNNVNDEBUGCALLBACKPROC cb, void *data, uint32_t enable) {
    dev_t_ *o = (dev_t_ *)d; o->dbg_cb = B(enable) ? (void *)cb : NULL; o->dbg_data = data;
}
NVN(nvnDeviceSetWindowOriginMode, void, NVNdevice *d, NVNwindowOriginMode m) { ((dev_t_ *)d)->origin = m; LOG("[nvn] 窗口原点 %s", m ? "左上（同 D3D / Metal）" : "左下（GL）"); }
/* NVN's default depth mode is NEAR_IS_MINUS_W (enum value 0, the OpenGL convention): a device the game never calls
   nvnDeviceSetDepthMode on keeps it. TOTK sets it explicitly; Breath of the Wild never does, and its full-screen copy
   to the swapchain has clip z = -1 (the near plane), which the 0..w convention clipped away: the window stayed magenta
   (botw.md). */
static _Atomic int g_depth_near_minus_w = 1;
/* Also the offline seed's initial state: seed-shaders never boots the game or calls SetDepthMode. Giving it a different
   default compiled Bananza's fullscreen vertices without clip-z conversion; Metal clipped every fragment away. */
int totk_depth_near_minus_w(void) { return atomic_load(&g_depth_near_minus_w); }
void totk_depth_set_near_minus_w(int value) { atomic_store(&g_depth_near_minus_w, value != 0); }
NVN(nvnDeviceSetDepthMode, void, NVNdevice *d, NVNdepthMode m) { ((dev_t_ *)d)->depth_mode = m; totk_depth_set_near_minus_w(m == NVN_DEPTH_MODE_NEAR_IS_MINUS_W); LOG("[nvn] 深度模式 %s", m ? "近=0（同 D3D / Metal）" : "近=-w（GL）：顶点着色器翻译时做 z=(z+w)/2 转换"); }
NVN(nvnDeviceFinalizeCommandHandle, void, NVNdevice *d, NVNcommandHandle h) { (void)d; (void)h; }

// ---------- 内存池 ----------
// ---------- Memory pools ----------
NVN(nvnMemoryPoolBuilderSetDefaults, void, NVNmemoryPoolBuilder *b) { memset(b, 0, sizeof(pool_builder_t)); }
NVN(nvnMemoryPoolBuilderSetDevice, void, NVNmemoryPoolBuilder *b, NVNdevice *d) { ((pool_builder_t *)b)->dev = d; }
NVN(nvnMemoryPoolBuilderSetStorage, void, NVNmemoryPoolBuilder *b, void *m, size_t n) { ((pool_builder_t *)b)->mem = m; ((pool_builder_t *)b)->size = n; }
NVN(nvnMemoryPoolBuilderSetFlags, void, NVNmemoryPoolBuilder *b, int f) { ((pool_builder_t *)b)->flags = f; }
// TOTK: logging switches checked on per-call paths (command memory, recording, submits) are read once.
static int cmdlog_env(void) { static _Atomic int on = -1; int v = atomic_load_explicit(&on, memory_order_relaxed); if (v < 0) { v = getenv("TOTK_CMD_LOG") != NULL; atomic_store_explicit(&on, v, memory_order_relaxed); } return v; }
static int chainlog_env(void) { static _Atomic int on = -1; int v = atomic_load_explicit(&on, memory_order_relaxed); if (v < 0) { v = getenv("TOTK_CHAIN_LOG") != NULL; atomic_store_explicit(&on, v, memory_order_relaxed); } return v; }   // once: EndRecording runs per command buffer
static int poollog_env(void) { static _Atomic int on = -1; int v = atomic_load_explicit(&on, memory_order_relaxed); if (v < 0) { v = getenv("TOTK_POOL_LOG") != NULL; atomic_store_explicit(&on, v, memory_order_relaxed); } return v; }
static void guest_chain(const char *what);
NVN(nvnMemoryPoolInitialize, NVNboolean, NVNmemoryPool *p, const NVNmemoryPoolBuilder *b) {
    const pool_builder_t *s = (const pool_builder_t *)b; pool_t *o = (pool_t *)p;
    memset(o, 0, sizeof *o);
    o->magic = MAGIC('P', 'O', 'O', 'L'); o->flags = s->flags; o->mem = s->mem; o->size = s->size;
    if ((o->flags & (NVN_MEMORY_POOL_FLAGS_PHYSICAL | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) && !totk_vpool_init(o)) { o->magic = 0; return 0; }
    if (o->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) totk_vpool_track(o);   // a whole first mapping may give it the physical pool's storage
    int gpu_visible = !(o->flags & NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS);
    /* #1367 (TOTK 1.2.1): the game now and then initialises a memory pool of zero bytes (the crashing one was
       GPU-visible). mtl_pool_add then asked Metal for a zero-copy buffer of length 0, which always comes back nil,
       and the game aborted after 8 retries. A pool without bytes holds no address the GPU can use: the pool object
       stays valid as is (Map, GetBufferAddress, buffers), it only gets no zero-copy buffer and no dirty range, for
       there is nothing in it to track. */
    if (o->mem && o->size && gpu_visible) { mtl_pool_add(o->mem, o->size); nvn_dirty_add_range(o->mem, o->size); }
    else if (o->mem && !o->size) {   /* with the game code that asked: whether the game means an empty pool or a size of ours came back 0 */
        static _Atomic unsigned said;
        if (atomic_fetch_add(&said, 1) < 4) { LOG("MemoryPoolInitialize 池 %p 没有字节（size=0，flags=%#x）：不建零拷贝缓冲，也不进脏页跟踪", (void *)o->mem, o->flags); guest_chain("empty memory pool"); }
    }
    if (!o->mem) LOG("【红】MemoryPoolInitialize 池没有存储 flags=%#x size=%#llx", o->flags, o->size);
    OLOG("MemoryPool %p mem=%p size=%#llx flags=%#x", (void *)p, (void *)o->mem, o->size, o->flags);
    if (poollog_env()) LOG("[pool] %p mem=%p..%p size=%#llx flags=%#x game=%p", (void *)p, (void *)o->mem, (void *)(o->mem + o->size), o->size, o->flags, (void *)o->game_mem);
#ifdef GAME_BOTW
    { static long want = -2; if (want == -2) { const char *e = getenv("TOTK_POOL_CHAIN"); want = e ? strtol(e, NULL, 0) : -1; }   /* diagnostics: TOTK_POOL_CHAIN=<size> logs who makes pools of that size */
      if (want >= 0 && (long)o->size == want) { LOG("[pool] %p mem=%p size=%#llx flags=%#x", (void *)p, (void *)o->mem, o->size, o->flags); guest_chain("pool of the watched size"); } }
#endif
    return o->mem != NULL;
}
NVN(nvnMemoryPoolFinalize, void, NVNmemoryPool *p) {
    pool_t *o = (pool_t *)p;
    if (!o) return;
    totk_prompt_remove_pool(o->mem, (size_t)o->size);
    /* The same condition nvnMemoryPoolInitialize registered the pool under: an empty pool (size 0) was given no
       buffer and no dirty range, so its teardown is a no-op — a removal by address could otherwise hit a live
       neighbour's range when the game's allocator handed the empty pool an address next to one (#1367). */
    if (o->mem && o->size && !(o->flags & NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS)) { replay_enter(); nvn_dirty_remove_range(o->mem); mtl_pool_del(o->mem); replay_leave(); }
    if (((uintptr_t)o & (_Alignof(_Atomic uint32_t) - 1)) == 0)
        atomic_store_explicit(&o->address_issued, 0, memory_order_release);
    mtl_pool_forget_address(o); totk_vpool_fini(o); o->magic = 0;
}
/* A mirrored render target has private Metal storage. Reconcile GPU writes at mapped-range cache maintenance too:
   BotW flushes its grass masks before reading their pool bytes. The flush entry allows learned late-slot handoff
   (with busy-copy synchronization) while explicit InvalidateMappedRange always awaits coherent completion. */
void mtl_pool_flush(const pool_t *p, uint64_t off, uint64_t n);
NVN(nvnMemoryPoolFlushMappedRange, void, const NVNmemoryPool *p, ptrdiff_t off, size_t n) {
    if (off >= 0 && n) mtl_pool_flush((const pool_t *)p, (uint64_t)off, n);
}
NVN(nvnMemoryPoolGetFlags, NVNmemoryPoolFlags, const NVNmemoryPool *p){return (NVNmemoryPoolFlags)((const pool_t *)p)->flags;}
NVN(nvnMemoryPoolMap, void *, const NVNmemoryPool *p){const pool_t *v=(const void *)p;
#ifdef GAME_BOTW
 if(v->magic!=MAGIC('P','O','O','L')||(v->flags&NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS)||!v->mem){static int n;if(n++<12)LOG("【红】nvnMemoryPoolMap(%p) -> NULL: magic %#x flags %#x mem %p size %#llx",(void *)p,v->magic,v->flags,(void *)v->mem,(unsigned long long)v->size);}
#endif
 if(v->magic!=MAGIC('P','O','O','L'))return NULL;return (v->flags&NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS)?NULL:v->mem;}
NVN(nvnMemoryPoolMapVirtual, NVNboolean, NVNmemoryPool *p, int n, const NVNmappingRequest *r) {
    return (NVNboolean)totk_vpool_map((pool_t *)p, n, (const totk_mapping_request *)(const void *)r);
}
static _Atomic int g_pool_issue_once=-1,g_pool_issue_stats;
static _Atomic uint64_t g_pool_issue_calls,g_pool_issue_skips,g_pool_issue_marks;
void nvn_pool_issue_once_set(int enabled) { atomic_store(&g_pool_issue_once,enabled!=0); }
void nvn_pool_issue_statistics(uint64_t out[3],int enabled) {
    atomic_store(&g_pool_issue_stats,enabled!=0);
    out[0]=atomic_load(&g_pool_issue_calls);out[1]=atomic_load(&g_pool_issue_skips);out[2]=atomic_load(&g_pool_issue_marks);
}
static void pool_mark_addressed(const pool_t *p) {
    if(!p)return;
    int once=atomic_load_explicit(&g_pool_issue_once,memory_order_relaxed);
    if(once<0){const char*s=getenv("OOT_POOL_ISSUE_ONCE");
#if (defined(GAME_OOT) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
        once=s?atoi(s)!=0:1;
#else
        once=s&&atoi(s);
#endif
        int expected=-1;
        atomic_compare_exchange_strong(&g_pool_issue_once,&expected,once);
        once=atomic_load_explicit(&g_pool_issue_once,memory_order_relaxed);}
    int stats=atomic_load_explicit(&g_pool_issue_stats,memory_order_relaxed);
    int aligned=((uintptr_t)p&(_Alignof(_Atomic uint32_t)-1))==0;
    if(stats)atomic_fetch_add_explicit(&g_pool_issue_calls,1,memory_order_relaxed);
    // This belongs to the pool object, not an address cache. Initialize clears
    // the object; Finalize clears address_issued and removes this owner's registration before reuse.
    // Publish only AFTER registration. Concurrent first queries may register
    // redundantly under the existing mutex; every returning caller is covered.
    if(once&&aligned&&atomic_load_explicit(&p->address_issued,memory_order_acquire)){
        if(stats)atomic_fetch_add_explicit(&g_pool_issue_skips,1,memory_order_relaxed);return;
    }
    mtl_pool_addressed(p,p->mem,p->size);
    if(once&&aligned&&p->mem&&p->size&&p->size<=UINTPTR_MAX-(uintptr_t)p->mem)
        atomic_store_explicit(&((pool_t*)p)->address_issued,1,memory_order_release);
    if(stats)atomic_fetch_add_explicit(&g_pool_issue_marks,1,memory_order_relaxed);
}
void nvn_pool_mark_addressed(const pool_t *p) { totk_vpool_note_taken(p); pool_mark_addressed(p); }
/* A shader-code pool's own address (NVN_MEMORY_POOL_FLAGS_SHADER_CODE without VIRTUAL) is asked for to place programs:
   nvnProgramSetShaders takes code addresses. The GPU never reads that code (the shaders run translated, their constants
   are copied into host buffers), so it stays out of the raw pool table, which would make the pool resident and, on iOS,
   wire its pages (nxnative 1c92e400, MIT: Ocarina of Time on the iPhone, 223 pools, 317 MB). A buffer made in such a
   pool still puts it in (nvnBufferInitialize, nvnBufferGetAddress); a lookup by address still makes it resident. */
NVN(nvnMemoryPoolGetBufferAddress, NVNbufferAddress, const NVNmemoryPool *p) {
    const pool_t *o=(const void *)p;
    totk_vpool_note_taken(o);   // the address of a virtual pool's own storage: it cannot move to the physical pool's any more
#if defined(GAME_OOT)   // Ocarina of Time only for now: the other games keep every addressed pool in the table until each is checked
    if((o->flags&(NVN_MEMORY_POOL_FLAGS_SHADER_CODE|NVN_MEMORY_POOL_FLAGS_VIRTUAL))==NVN_MEMORY_POOL_FLAGS_SHADER_CODE)mtl_pool_code_address(o->mem,o->size);
    else
#endif
    pool_mark_addressed(o);
    return (NVNbufferAddress)o->mem;
}

// Buffer objects reference their pool; they do not own the backing allocation.
#include "nvn_buffer_storage.inc"
typedef struct{NVNdevice *dev;pool_t *pool;int64_t off;uint64_t size;} totk_buffer_builder;
typedef struct{uint32_t magic;pool_t *pool;int64_t off;uint64_t size;} totk_buffer;
FITS(totk_buffer_builder,NVNbufferBuilder);FITS(totk_buffer,NVNbuffer);
NVN(nvnBufferBuilderSetDevice, void, NVNbufferBuilder *b,NVNdevice *d){((totk_buffer_builder *)b)->dev=d;}
NVN(nvnBufferBuilderSetDefaults, void, NVNbufferBuilder *b){NVNdevice *d=((totk_buffer_builder *)b)->dev;memset(b,0,sizeof(totk_buffer_builder));((totk_buffer_builder *)b)->dev=d;}
NVN(nvnBufferBuilderSetStorage, void, NVNbufferBuilder *b,NVNmemoryPool *p,ptrdiff_t off,size_t size){totk_buffer_builder *v=(void *)b;v->pool=(void *)p;v->off=off;v->size=size;}
NVN(nvnBufferInitialize, NVNboolean, NVNbuffer *b,const NVNbufferBuilder *builder){const totk_buffer_builder *v=(const void *)builder;
 if(!buffer_storage(v->pool,v->off,v->size))return 0;totk_vpool_note_taken(v->pool);pool_mark_addressed(v->pool);*(totk_buffer *)b=(totk_buffer){MAGIC('B','U','F',0),v->pool,v->off,v->size};return 1;}
NVN(nvnBufferFinalize, void, NVNbuffer *b){memset(b,0,sizeof(totk_buffer));}
NVN(nvnBufferMap, void *, const NVNbuffer *b){const totk_buffer *v=(const void *)b;
#ifdef GAME_BOTW
 if(!(v->pool&&v->pool->mem)){static int n;if(n++<12)LOG("【红】nvnBufferMap(%p) -> NULL: magic %#x pool %p offset %lld size %llu",(void *)b,v->magic,(void *)v->pool,(long long)v->off,(unsigned long long)v->size);}
#endif
 return v->pool&&v->pool->mem?v->pool->mem+v->off:NULL;}
NVN(nvnBufferGetAddress, NVNbufferAddress, const NVNbuffer *b){totk_vpool_note_taken(((const totk_buffer *)b)->pool);pool_mark_addressed(((const totk_buffer *)b)->pool);return (uintptr_t)h_nvnBufferMap(b);}
NVN(nvnBufferGetMemoryPool, NVNmemoryPool *, const NVNbuffer *b){return (void *)((const totk_buffer *)b)->pool;}
NVN(nvnBufferGetMemoryOffset, ptrdiff_t, const NVNbuffer *b){return ((const totk_buffer *)b)->off;}
NVN(nvnBufferGetSize, size_t, const NVNbuffer *b){return ((const totk_buffer *)b)->size;}
NVN(nvnBufferFlushMappedRange, void, const NVNbuffer *b,ptrdiff_t off,size_t size){const totk_buffer *v=(const void *)b;if(off<0||(uint64_t)off>v->size||size>v->size-(uint64_t)off)die("invalid NVN buffer flush range");dm_guest_write_prepare((uint8_t *)h_nvnBufferMap(b)+off,size);}

// ---------- 描述符池 ----------
// ---------- Descriptor pools ----------
/* One ID space per descriptor pool. In NVN a texture, image or sampler ID indexes the pool the command buffer has bound
   (SetTexturePool / SetSamplerPool), and two pools may use the same IDs. The host keeps one table of each kind, so each
   pool gets a base in it, in the order pools are first initialised: registrations go to base + ID, and the handles a
   command buffer binds get the base of the pool it last bound (bind_handles_rec); the replay's bound check takes the
   bound pool's base + size (nvn_mtl.m OP_SET_TEX_POOL). A game with one pool of each kind keeps base 0. Design of
   seedds/nxnative (hle_nvn.c dpool_add / bind_handles, MIT; Fire Emblem: Three Houses), as in kirakira-dev/ouncenative.
   Pokemon Pokopia makes three texture pools (33,024 / 16,640 / 4,352) and three sampler pools; its second texture pool
   registers textures in some scenes, which overwrote the first one's IDs in one table (2026-11-04). */
enum { NDPOOL = 16 };
static struct dpool_base { const void *pool; int base; } g_tpb[NDPOOL], g_spb[NDPOOL];
static _Atomic int g_ntpb, g_nspb;
static int g_tnext, g_snext;
static pthread_mutex_t g_dpool_mu = PTHREAD_MUTEX_INITIALIZER;
static int dpool_add(struct dpool_base *t, _Atomic int *nt, int *next, const void *pool, int n, const char *kind) {   // -> the pool's base
    pthread_mutex_lock(&g_dpool_mu);
    int cur = atomic_load_explicit(nt, memory_order_relaxed);
    int i = 0; while (i < cur && t[i].pool != pool) i++;
    if (i == cur) {
        if (cur == NDPOOL) { pthread_mutex_unlock(&g_dpool_mu); LOG("【红】%s 描述符池超过 %d 个：后面的和第一个池共用编号", kind, NDPOOL); return 0; }
        t[i] = (struct dpool_base){pool, *next}; atomic_store_explicit(nt, cur + 1, memory_order_release); *next += (n + 255) & ~255;
        if (i) LOG("[nvn] %s pool #%d (%d entries): numbered from %d in the host table, apart from the earlier pools", kind, i + 1, n, t[i].base);
    }
    int b = t[i].base; pthread_mutex_unlock(&g_dpool_mu); return b;
}
static int dpool_base(const struct dpool_base *t, const _Atomic int *nt, const void *pool) { int n = atomic_load_explicit(nt, memory_order_acquire); for (int i = 0; i < n; i++) if (t[i].pool == pool) return t[i].base; return 0; }
int nvn_samp_pool_base(const void *pool) { return dpool_base(g_spb, &g_nspb, pool); }
int nvn_tex_pool_base(const void *pool) { return dpool_base(g_tpb, &g_ntpb, pool); }   // nvn_mtl.m: the bound pool's part of the table
/* The pools each command buffer last bound, as bases (only command buffers that bound a pool other than the first). */
static struct { const void *cmd; _Atomic int tb, sb; } g_cbpool[64]; static _Atomic int g_ncbpool;
static void cb_pool_set(const void *c, int tex, int base) {
    pthread_mutex_lock(&g_dpool_mu);
    int i = 0, n = atomic_load_explicit(&g_ncbpool, memory_order_relaxed); while (i < n && g_cbpool[i].cmd != c) i++;
    if (i == n && base && n < 64) {
        g_cbpool[n].cmd = c;
        atomic_store_explicit(&g_cbpool[n].tb, tex ? base : 0, memory_order_relaxed);
        atomic_store_explicit(&g_cbpool[n].sb, tex ? 0 : base, memory_order_relaxed);
        atomic_store_explicit(&g_ncbpool, n + 1, memory_order_release);
    } else if (i < n) {
        if (tex) atomic_store_explicit(&g_cbpool[i].tb, base, memory_order_relaxed);
        else atomic_store_explicit(&g_cbpool[i].sb, base, memory_order_relaxed);
    } else if (base) LOG("【红】超过 64 个命令缓冲绑定了非首个描述符池：多出的按第一个池算");
    pthread_mutex_unlock(&g_dpool_mu);
}
NVN(nvnTexturePoolInitialize, NVNboolean, NVNtexturePool *tp, const NVNmemoryPool *p, ptrdiff_t off, int n) {
    totk_vpool_note_taken((const pool_t *)p);
    *(dpool_t *)tp = (dpool_t){(const pool_t *)p, off, n}; OLOG("TexturePool n=%d", n);
    dpool_add(g_tpb, &g_ntpb, &g_tnext, tp, n, "texture");
    if (getenv("TOTK_BIND_TRACE")) LOG("[pool] TexturePoolInitialize %p memory pool %p +%#llx descriptors %d", (void *)tp, (void *)p, (unsigned long long)off, n);   // diagnostic
    return 1;
}
/* TOTK_BIND_TRACE (diagnostic): per texture pool, registrations and the highest id, every 2,000 registrations. */
static void pool_reg_note(const void *tp, int id, int image) {
    static int on = -1; if (on < 0) on = getenv("TOTK_BIND_TRACE") != NULL;
    if (!on) return;
    static const void *pools[8]; static long cnt[8]; static int maxid[8], np;
    int k = 0; while (k < np && pools[k] != tp) k++;
    if (k == np) { if (np == 8) return; pools[np++] = tp; }
    cnt[k]++; if (id > maxid[k]) maxid[k] = id;
    if (cnt[k] % 2000 == 1) LOG("[pool] texture pool %p: %ld registrations (%s id %d), highest id %d", tp, cnt[k], image ? "image" : "texture", id, maxid[k]);
}
NVN(nvnTexturePoolFinalize, void, NVNtexturePool *tp) { (void)tp; }
extern uint64_t g_frame_pub;
NVN(nvnTexturePoolRegisterTexture, void, const NVNtexturePool *tp, int id, const NVNtexture *t, const NVNtextureView *v) { pool_reg_note(tp, id, 0);
    { static long want = -2; if (want == -2) { const char *e = getenv("DM_NVN_REGLOG"); want = e ? atol(e) : -1; }   // TOTK diagnostic: DM_NVN_REGLOG=<id> logs every registration of that texture id
        static long rf0 = -2, rf1; if (rf0 == -2) { const char *e = getenv("DM_NVN_REGLOG_FRAMES"); rf0 = e ? atol(e) : -1; rf1 = e && strchr(e, '-') ? atol(strchr(e, '-') + 1) : rf0; }   // DM_NVN_REGLOG_FRAMES=a-b: log every registration in those frames
        if ((want >= 0 && id == want) || (rf0 >= 0 && (long)g_frame_pub >= rf0 && (long)g_frame_pub <= rf1)) { const tex_t *x = (const tex_t *)t; const view_t *vv = (const view_t *)v;
            LOG("[reglog] F%llu id=%d ser=%llu fmt=%#x %ux%u lv%u flags=%#x mem=%p pool=%p off=%lld view=%s vfmt=%#x vlv=%d+%d", (unsigned long long)g_frame_pub, id, (unsigned long long)x->serial, x->d.format, x->d.width, x->d.height, x->d.levels, x->d.flags, (void *)x->mem, (void *)x->pool, (long long)x->off,
                vv ? "yes" : "no", vv && vv->set_format ? vv->format : 0, vv && vv->set_levels ? vv->base_level : -1, vv && vv->set_levels ? vv->nlevels : 0); } }
    id += dpool_base(g_tpb, &g_ntpb, tp);   // this pool's part of the host table
    totk_life_reg(id, (const tex_t *)t);
    if (v && totk_life_match((const tex_t *)t)) { const view_t *vv = (const view_t *)v;   // DM_NVN_LIFELOG: what the view changes of the texture's own description
        totk_life_log("reg id=%d view format=%s%#x levels=%s%u+%u layers=%s%u+%u target=%s%d swizzle=%s%u%u%u%u stencil=%d", id, vv->set_format ? "" : "(none)", vv->set_format ? vv->format : 0,
                      vv->set_levels ? "" : "(none)", vv->base_level, vv->nlevels, vv->set_layers ? "" : "(none)", vv->min_layer, vv->nlayers, vv->set_target ? "" : "(none)", vv->target,
                      vv->set_swizzle ? "" : "(none)", vv->swz[0], vv->swz[1], vv->swz[2], vv->swz[3], vv->stencil); }
    mtl_reg_tex(id, (const tex_t *)t, (const view_t *)v); }
/* An image descriptor: NVN keeps texture and image descriptors in one texture pool under one id space (nvnDeviceGetImageHandle
   is the id here), so the image is registered in the same table a texture is, and BindImage(s) finds it by that id.
   Unimplemented until Pokemon Pokopia registered its compute shaders' images with it: their handles named nothing and the
   GPU faulted on an address (kIOGPUCommandBufferCallbackErrorPageFault), then hung. */
NVN(nvnTexturePoolRegisterImage, void, const NVNtexturePool *tp, int id, const NVNtexture *t, const NVNtextureView *v) { pool_reg_note(tp, id, 1);
    { static int on = -1, left = 40; if (on < 0) on = getenv("TOTK_BIND_TRACE") != NULL;   // with the bind trace: each image registration (id -> serial)
      if (on && left > 0) { left--; LOG("[bind] RegisterImage id %d ser %llu %ux%u fmt %#x mem %p", id, (unsigned long long)((const tex_t *)t)->serial, ((const tex_t *)t)->d.width, ((const tex_t *)t)->d.height, ((const tex_t *)t)->d.format, (void *)((const tex_t *)t)->mem); } }
    id += dpool_base(g_tpb, &g_ntpb, tp);   // this pool's part of the host table
    totk_life_reg(id, (const tex_t *)t);
    mtl_reg_tex(id, (const tex_t *)t, (const view_t *)v); }

NVN(nvnSamplerPoolInitialize, NVNboolean, NVNsamplerPool *sp, const NVNmemoryPool *p, ptrdiff_t off, int n) {
    totk_vpool_note_taken((const pool_t *)p);
    *(dpool_t *)sp = (dpool_t){(const pool_t *)p, off, n}; OLOG("SamplerPool n=%d", n);
    dpool_add(g_spb, &g_nspb, &g_snext, sp, n, "sampler");
    if (getenv("TOTK_BIND_TRACE")) LOG("[pool] SamplerPoolInitialize %p memory pool %p +%#llx descriptors %d", (void *)sp, (void *)p, (unsigned long long)off, n);   // diagnostic
    return 1;
}
NVN(nvnSamplerPoolFinalize, void, NVNsamplerPool *sp) { (void)sp; }
NVN(nvnSamplerPoolRegisterSampler, void, const NVNsamplerPool *sp, int id, const NVNsampler *s) { mtl_reg_samp(dpool_base(g_spb, &g_nspb, sp) + id, &((const samp_t *)s)->p); }

// ---------- 贴图 ----------
// ---------- Textures ----------
#define TB(b) ((tex_builder_t *)(b))
NVN(nvnTextureBuilderSetDefaults, void, NVNtextureBuilder *b) {
    NVNdevice *dev = TB(b)->dev; memset(b, 0, sizeof(tex_builder_t)); TB(b)->dev = dev;
    TB(b)->d.swizzle_r=2;TB(b)->d.swizzle_g=3;TB(b)->d.swizzle_b=4;TB(b)->d.swizzle_a=5;
    TB(b)->d.target = NVN_TEXTURE_TARGET_2D; TB(b)->d.width = TB(b)->d.height = TB(b)->d.depth = TB(b)->d.levels = 1;
}
NVN(nvnTextureBuilderSetDevice, void, NVNtextureBuilder *b, NVNdevice *d) { TB(b)->dev = d; }
NVN(nvnTextureBuilderSetFlags, void, NVNtextureBuilder *b, int f) { TB(b)->d.flags = f; }
NVN(nvnTextureBuilderSetTarget, void, NVNtextureBuilder *b, NVNtextureTarget t) { TB(b)->d.target = t; }
NVN(nvnTextureBuilderSetWidth, void, NVNtextureBuilder *b, int v) { TB(b)->d.width = v; }
static void size_chain(int w, int h);
NVN(nvnTextureBuilderSetHeight, void, NVNtextureBuilder *b, int v) { TB(b)->d.height = v; size_chain(TB(b)->d.width, v); }
NVN(nvnTextureBuilderSetDepth, void, NVNtextureBuilder *b, int v) { TB(b)->d.depth = v; }
NVN(nvnTextureBuilderSetSize1D, void, NVNtextureBuilder *b, int w) { TB(b)->d.width = w; TB(b)->d.height = TB(b)->d.depth = 1; }
static void guest_chain(const char *what);
NVN(nvnTextureBuilderSetSize2D, void, NVNtextureBuilder *b, int w, int h) { TB(b)->d.width=w;TB(b)->d.height=h;TB(b)->d.depth=1;
    /* TOTK_SIZE_CHAIN=<w>x<h> (diagnostic): the game call chain of the first 60 textures given this size (where render target sizes come from) */
    size_chain(w, h); }
static void size_chain(int w, int h) {
    static int sw = -1, sh, n; if (sw < 0) { const char *e = getenv("TOTK_SIZE_CHAIN"); if (!e || sscanf(e, "%dx%d", &sw, &sh) != 2) sw = 0; }
    if (sw && w == sw && h == sh && n++ < 60) { char m[64]; snprintf(m, sizeof m, "texture size %dx%d", w, h); guest_chain(m); }
}
NVN(nvnTextureBuilderSetSize3D, void, NVNtextureBuilder *b, int w, int h, int d) { TB(b)->d.width=w;TB(b)->d.height=h;TB(b)->d.depth=d; }
NVN(nvnTextureBuilderSetLevels, void, NVNtextureBuilder *b, int v) { TB(b)->d.levels = v; }
NVN(nvnTextureBuilderSetFormat, void, NVNtextureBuilder *b, NVNformat f) { TB(b)->d.format = f; }
// This adapter currently samples the depth plane; stencil-only sampling stops.
NVN(nvnTextureBuilderSetDepthStencilMode, void, NVNtextureBuilder *b,NVNtextureDepthStencilMode mode){(void)b;if(mode!=NVN_TEXTURE_DEPTH_STENCIL_MODE_DEPTH)die("stencil-plane texture sampling is not implemented");}
NVN(nvnTextureBuilderSetSwizzle, void, NVNtextureBuilder *b,NVNtextureSwizzle r,NVNtextureSwizzle g,NVNtextureSwizzle blue,NVNtextureSwizzle a){if((unsigned)r>5||(unsigned)g>5||(unsigned)blue>5||(unsigned)a>5)die("invalid NVN texture swizzle");TB(b)->d.swizzle_r=r;TB(b)->d.swizzle_g=g;TB(b)->d.swizzle_b=blue;TB(b)->d.swizzle_a=a;}
NVN(nvnTextureBuilderSetSamples, void, NVNtextureBuilder *b, int s) { TB(b)->d.samples = s; }
NVN(nvnTextureBuilderSetStride, void, NVNtextureBuilder *b, ptrdiff_t s) { TB(b)->d.stride = (uint32_t)s; }
NVN(nvnTextureBuilderSetStorage, void, NVNtextureBuilder *b, NVNmemoryPool *p, ptrdiff_t off) { TB(b)->pool = (pool_t *)p; TB(b)->off = off; }
NVN(nvnTextureBuilderSetPackagedTextureLayout, void, NVNtextureBuilder *b, const NVNpackagedTextureLayout *l) {
    TB(b)->has_layout = l != NULL; if (l) memcpy(TB(b)->layout, l->layout, 8);
    TB(b)->d.pkg_block_h = l ? l->layout[0] + 1 : 0;
}
// TOTK: packaged (already GPU-laid-out) data copied into the texture's pool storage at Initialize; the copy is
// a CPU write into the pool, so dirty tracking re-uploads it like any other packaged texture content.
NVN(nvnTextureBuilderSetPackagedTextureData, void, NVNtextureBuilder *b, const void *data) { TB(b)->pkg_data = data; }
NVN(nvnTextureBuilderGetPackagedTextureData, const void *, const NVNtextureBuilder *b) { return ((const tex_builder_t *)b)->pkg_data; }
/* Storage classes are opaque compatibility identifiers for this backend.
 * All encoded texture storage lives in byte-addressed host pools and is decoded
 * per texture descriptor; class 1 therefore shares that backing convention.
 * Buffer textures use class 0. This is not a Tegra memory-kind number.
 */
static NVNstorageClass totk_storage_class(const nvn_texdesc *d){return d->target==NVN_TEXTURE_TARGET_BUFFER?0:1;}
NVN(nvnTextureBuilderGetStorageClass, NVNstorageClass, const NVNtextureBuilder *b){return totk_storage_class(&((const tex_builder_t *)b)->d);}
NVN(nvnTextureBuilderGetFlags, NVNtextureFlags, const NVNtextureBuilder *b) { return (NVNtextureFlags)((const tex_builder_t *)b)->d.flags; }
static uint64_t g_layout_logged;
static void log_layout(const tex_builder_t *b, const nvn_texlayout *L) {
    if (b->has_layout && g_layout_logged++ < 16)
        LOG("[nvn] 预排布贴图 %ux%ux%u 级%u 格式%#x 目标%d 布局字节 %02x%02x%02x%02x%02x%02x%02x%02x → 块高 log2=%u（取布局第 0 字节）尺寸 %#llx",
            b->d.width, b->d.height, b->d.depth, b->d.levels, b->d.format, b->d.target, b->layout[0], b->layout[1], b->layout[2],
            b->layout[3], b->layout[4], b->layout[5], b->layout[6], b->layout[7], L->tileH, L->size);
}
NVN(nvnTextureBuilderGetStorageSize, size_t, const NVNtextureBuilder *b) {
    nvn_texlayout L; nvn_tex_layout(&((const tex_builder_t *)b)->d, &L);
    if (!L.bpb) LOG("【红】TextureBuilderGetStorageSize 未知格式 %#x", ((const tex_builder_t *)b)->d.format);
    log_layout((const tex_builder_t *)b, &L);
    { static int sizelog = -1; if (sizelog < 0) sizelog = getenv("DM_NVN_SIZELOG") != NULL;
      if (sizelog) { const nvn_texdesc *d = &((const tex_builder_t *)b)->d;
        fprintf(stderr, "[nvn-size] t=%d f=%#x fl=%#x s=%d w=%u h=%u d=%u lv=%u st=%u pbh=%d size=%#llx tileH=%u tileD=%u layer=%#llx\n",
            d->target, d->format, d->flags, d->samples, d->width, d->height, d->depth, d->levels, d->stride, d->pkg_block_h,
            (unsigned long long)L.size, L.tileH, L.tileD, (unsigned long long)L.layer_size); } }
    return L.size;
}
NVN(nvnTextureBuilderGetStorageAlignment, size_t, const NVNtextureBuilder *b) {
    nvn_texlayout L; nvn_tex_layout(&((const tex_builder_t *)b)->d, &L); return L.align;
}
#define TX(t) ((tex_t *)(t))
#define CTX(t) ((const tex_t *)(t))
static void live_put(const tex_t *o);
/* The order inside a GOB of a texture's 16-byte pieces (nvn_tex.h): its device's. Tears of the Kingdom NS2 asks for the
   Tegra X1's (flag 0x10000; its textures are the Switch 1 game's files); a texture without a device takes NVN2's own.
   A Switch game's textures always have the Tegra X1's. Every reader and writer of the storage follows o->d.gob_switch2. */
static unsigned tex_gob_switch2(const tex_builder_t *s) {
#ifdef GAME_NS2
    const dev_t_ *dev = (const dev_t_ *)s->dev;
    return dev && dev->magic == MAGIC('D', 'E', 'V', 0) ? nvn_gob_switch2_of_device(dev->flags) : 1;
#else
    (void)s;
    return 0;
#endif
}
NVN(nvnTextureInitialize, NVNboolean, NVNtexture *t, const NVNtextureBuilder *b) {
    const tex_builder_t *s = (const tex_builder_t *)b; tex_t *o = TX(t);
    if (o->magic == MAGIC('T', 'E', 'X', 0) && o->serial) {   // re-initialised without Finalize: release the previous serial's host texture, else it leaks
        totk_texture_lifetime("reinitialize", t, o);
        static _Atomic unsigned n; if (atomic_fetch_add(&n, 1) < 3) LOG("[nvn] texture %p re-initialised without Finalize (serial %llu released)", (void *)t, (unsigned long long)o->serial);
        mtl_tex_release(o);
    }
    memset(o, 0, sizeof *o);
    o->magic = MAGIC('T', 'E', 'X', 0); o->d = s->d; o->pool = s->pool; o->off = s->off;
    o->d.gob_switch2 = tex_gob_switch2(s);   /* its device's order inside a GOB */
    o->has_layout = s->has_layout; memcpy(o->layout, s->layout, 8);
    nvn_tex_layout(&o->d, &o->L);
    totk_vpool_note_taken(s->pool);   // freeze virtual pool storage before reading s->pool->mem
    o->mem = s->pool && s->pool->mem ? s->pool->mem + s->off : NULL;
    { extern void mtl_wb_storage_reused(const uint8_t *mem, uint64_t n); if (o->mem && !s->pkg_data) mtl_wb_storage_reused(o->mem, o->L.size); }
    if (s->pkg_data) {
        if (!o->mem) die("packaged texture data without CPU-visible storage");
        dm_guest_write_prepare(o->mem, (size_t)o->L.size);
        memcpy(o->mem, s->pkg_data, (size_t)o->L.size);
    }
    o->serial = nvn_new_serial();
    live_put(o);
    totk_texture_lifetime("initialize", t, o);
    if (totk_life_match(o)) totk_life_log("init tex=%p ser=%llu mem=%p %ux%ux%u lv%u fmt=%#x flags=%#x pool=%p pool_flags=%#x bytes=%llu swz=%u%u%u%u", (void *)t, (unsigned long long)o->serial, (void *)o->mem,
        o->d.width, o->d.height, o->d.depth, o->d.levels, o->d.format, o->d.flags, (void *)o->pool, o->pool ? o->pool->flags : 0, (unsigned long long)o->L.size,
        o->d.swizzle_r, o->d.swizzle_g, o->d.swizzle_b, o->d.swizzle_a);
    OLOG("Texture %p %ux%ux%u lv%u fmt=%#x tgt=%d flags=%#x size=%#llx", (void *)t, o->d.width, o->d.height, o->d.depth,
         o->d.levels, o->d.format, o->d.target, o->d.flags, o->L.size);
    return 1;
}
/* TOTK: live texture by storage address. The game re-initialises transient textures (G-buffer etc.) every frame at the
   same pool memory without re-registering the texture-pool descriptor (an NVN descriptor refers to the memory, so it
   stays valid on hardware). A registration whose serial has since been finalised is redirected by the replay to the
   texture currently living at that address (nvn_tex_live_at). */
static nvn_hmap g_live_mem = {.klen = 8};   // storage address -> malloc'd tex_t copy of the live texture
static pthread_mutex_t g_live_mu = PTHREAD_MUTEX_INITIALIZER;
static void live_put(const tex_t *o) {
    if (!o->mem) return; uint64_t k = (uint64_t)(uintptr_t)o->mem; tex_t *c = malloc(sizeof *c); if (!c) die("live texture copy"); *c = *o;
    pthread_mutex_lock(&g_live_mu); tex_t *old = nvn_hm_put(&g_live_mem, &k, c); pthread_mutex_unlock(&g_live_mu); free(old);
}
static void live_del(const tex_t *o);
void live_del_x(const tex_t *o) { live_del(o); }
void live_put_x(const tex_t *o) { live_put(o); }   // probe-gpu-reg-follow: the texture the game has just initialised at this storage
static void live_del(const tex_t *o) {
    if (!o->mem) return; uint64_t k = (uint64_t)(uintptr_t)o->mem;
    pthread_mutex_lock(&g_live_mu); tex_t *cur = nvn_hm_get(&g_live_mem, &k); if (cur && cur->serial == o->serial) { nvn_hm_del(&g_live_mem, &k); free(cur); } pthread_mutex_unlock(&g_live_mu);
}
int nvn_tex_live_at(const void *mem, tex_t *out) {
    if (!mem) return 0; uint64_t k = (uint64_t)(uintptr_t)mem;
    pthread_mutex_lock(&g_live_mu); tex_t *cur = nvn_hm_get(&g_live_mem, &k); if (cur) *out = *cur; pthread_mutex_unlock(&g_live_mu);
    return cur != NULL;
}
// TOTK translation thread: the release runs in queue order on a copy (only the serial and storage address are used), so
// a texture finalized right after a submit stays usable by that submit's replay, without waiting for the queue.
NVN(nvnTextureFinalize, void, NVNtexture *t) {
    totk_texture_lifetime("finalize", t, TX(t));
    if (totk_life_match(TX(t))) totk_life_log("fin tex=%p ser=%llu mem=%p", (void *)t, (unsigned long long)TX(t)->serial, (void *)TX(t)->mem);
    if (async_replay()) { void x_texrel(const tex_t *o); x_texrel(TX(t)); TX(t)->magic = 0; return; }
    { int qo_texrel_defer(const tex_t *o); if (qo_texrel_defer(TX(t))) { TX(t)->magic = 0; return; } }   /* queued replay: after the submissions made before it */
    live_del(TX(t)); mtl_tex_release(TX(t)); TX(t)->magic = 0;
}
NVN(nvnTextureGetStorageClass, NVNstorageClass, const NVNtexture *t){return totk_storage_class(&CTX(t)->d);}
NVN(nvnTextureGetFlags, NVNtextureFlags, const NVNtexture *t) { return (NVNtextureFlags)CTX(t)->d.flags; }
NVN(nvnTextureGetWidth, int, const NVNtexture *t) { return (int)CTX(t)->d.width; }
NVN(nvnTextureGetHeight, int, const NVNtexture *t) { return (int)CTX(t)->d.height; }
NVN(nvnTextureGetDepth, int, const NVNtexture *t) { return (int)CTX(t)->d.depth; }
NVN(nvnTextureGetStorageSize, int, const NVNtexture *t) { return (int)CTX(t)->L.size; }
NVN(nvnTextureCompare, NVNboolean, const NVNtexture *a, const NVNtexture *b) {
    const tex_t *x = CTX(a), *y = CTX(b);
    return !memcmp(&x->d, &y->d, sizeof x->d) && x->mem == y->mem;
}
// 头文件无原型；main 0x174899c 一类调用点把返回值与 1 比，不等则置某状态位 0x100。含义未核，先给 1
// No prototype in the header; call sites such as main 0x174899c compare the return value with 1 and set some status bit 0x100 if not equal. Meaning unverified; return 1 for now
NVN_NOPROTO(nvnTextureGetRawStorageClass, int, const NVNtexture *t) { (void)t; return 1; }
#define VW(v) ((view_t *)(v))
NVN(nvnTextureViewSetDefaults, void, NVNtextureView *v) { memset(v, 0, sizeof(view_t)); }
NVN(nvnTextureViewSetLevels, void, NVNtextureView *v, int base, int n) { if ((unsigned)base > 255 || (unsigned)n > 255) die("texture view levels %d/%d", base, n); VW(v)->set_levels = 1; VW(v)->base_level = base; VW(v)->nlevels = n; }
NVN(nvnTextureViewSetLayers, void, NVNtextureView *v, int min, int n) { if ((unsigned)min > 65535 || (unsigned)n > 65535) die("texture view layers %d/%d", min, n); VW(v)->set_layers = 1; VW(v)->min_layer = min; VW(v)->nlayers = n; }
NVN(nvnTextureViewSetFormat, void, NVNtextureView *v, NVNformat f) { if ((unsigned)f > 65535) die("texture view format %d", (int)f); VW(v)->set_format = 1; VW(v)->format = f; }
NVN(nvnTextureViewSetTarget, void, NVNtextureView *v, NVNtextureTarget t) { if ((unsigned)t > 255) die("texture view target %d", (int)t); VW(v)->set_target = 1; VW(v)->target = t; }
NVN(nvnTextureViewGetLayers, NVNboolean, const NVNtextureView *v, int *min, int *n) {
    const view_t *o = (const view_t *)v; *min = o->min_layer; *n = o->nlayers; return o->set_layers;
}
NVN(nvnTextureGetViewOffset, ptrdiff_t, const NVNtexture *t, const NVNtextureView *v) {
    const tex_t *o = CTX(t); const view_t *w = (const view_t *)v;
    if (!w) return 0;
    uint64_t off = w->set_levels ? nvn_tex_level_offset(&o->d, (unsigned)w->base_level) : 0;
    if (w->set_layers) off += (uint64_t)w->min_layer * o->L.layer_size;
    return (ptrdiff_t)off;
}
// CPU 读贴图（NVN ReadTexels）：预排布贴图以池内存为真值（解排布直读），GPU 写出的贴图从 MTLTexture 读回（nvn_mtl.m）
// CPU texture read (NVN ReadTexels): for packaged textures the pool memory is the ground truth (de-layout and read directly); GPU-written textures are read back from the MTLTexture (nvn_mtl.m)
static void read_texels(const tex_t *o, const view_t *v, const NVNcopyRegion *r, uint8_t *dst, ptrdiff_t row, ptrdiff_t img) {
    int bw, bh, bpb = nvn_fmt_bpb(o->d.format, &bw, &bh);
    uint32_t wb = (uint32_t)((r->width + bw - 1) / bw) * bpb, hb = (uint32_t)(r->height + bh - 1) / bh;
    if (!row) row = wb;
    if (!img) img = row * hb;
    unsigned level = v && v->set_levels ? (unsigned)v->base_level : 0, layer0 = v && v->set_layers ? (unsigned)v->min_layer : 0;
    replay_enter(); mtl_read_texels(o, level, layer0, r, dst, (size_t)row, (size_t)img); replay_leave();
}
NVN(nvnTextureReadTexels, void, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r, void *dst) {
    read_texels(CTX(t), (const view_t *)v, r, dst, 0, 0);
}
NVN(nvnTextureReadTexelsStrided, void, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r, void *dst, ptrdiff_t row, ptrdiff_t img) {
    read_texels(CTX(t), (const view_t *)v, r, dst, row, img);
}
static void write_texels(const tex_t *o, const view_t *v, const NVNcopyRegion *r, const uint8_t *src, ptrdiff_t row, ptrdiff_t img) {
    int bw, bh, bpb = nvn_fmt_bpb(o->d.format, &bw, &bh);
    uint32_t wb = (uint32_t)((r->width + bw - 1) / bw) * bpb, hb = (uint32_t)(r->height + bh - 1) / bh;
    if (!row) row = wb;
    if (!img) img = row * hb;
    if (row < (ptrdiff_t)wb || img < row * (ptrdiff_t)hb) die("WriteTexels: stride smaller than region");
    unsigned level = v && v->set_levels ? (unsigned)v->base_level : 0, layer0 = v && v->set_layers ? (unsigned)v->min_layer : 0;
    if (v && v->set_format && v->format != o->d.format) die("WriteTexels: format-reinterpreting view not supported");
    replay_enter(); mtl_write_texels(o, level, layer0, r, src, (size_t)row, (size_t)img); replay_leave();
}
NVN(nvnTextureWriteTexels, void, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r, const void *src) {
    write_texels(CTX(t), (const view_t *)v, r, src, 0, 0);
}
NVN(nvnTextureWriteTexelsStrided, void, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r, const void *src, ptrdiff_t row, ptrdiff_t img) {
    write_texels(CTX(t), (const view_t *)v, r, src, row, img);
}
NVN(nvnTextureFlushTexels, void, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r) { (void)t; (void)v; (void)r; }
NVN(nvnTextureInvalidateTexels, void, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r) { (void)t; (void)v; (void)r; }

// ---------- 采样器 ----------
// ---------- Samplers ----------
#define SB(b) (&((samp_builder_t *)(b))->p)
NVN(nvnSamplerBuilderSetDefaults, void, NVNsamplerBuilder *b) {
    NVNdevice *dev = ((samp_builder_t *)b)->dev; memset(b, 0, sizeof(samp_builder_t)); ((samp_builder_t *)b)->dev = dev;
    samp_par *o = SB(b);
    o->minf = NVN_MIN_FILTER_NEAREST_MIPMAP_LINEAR; o->magf = NVN_MAG_FILTER_LINEAR;   // GL 默认 | GL defaults
    o->ws = o->wt = o->wr = NVN_WRAP_MODE_REPEAT; o->cmp_func = NVN_COMPARE_FUNC_LESS;
    o->lod_min = -1000.f; o->lod_max = 1000.f; o->aniso = 1.f;
}
NVN(nvnSamplerBuilderSetDevice, void, NVNsamplerBuilder *b, NVNdevice *d) { ((samp_builder_t *)b)->dev = d; }
NVN(nvnSamplerBuilderSetMinMagFilter, void, NVNsamplerBuilder *b, NVNminFilter mi, NVNmagFilter ma) { SB(b)->minf = mi; SB(b)->magf = ma; }
NVN(nvnSamplerBuilderSetWrapMode, void, NVNsamplerBuilder *b, NVNwrapMode s, NVNwrapMode t, NVNwrapMode r) { SB(b)->ws = s; SB(b)->wt = t; SB(b)->wr = r; }
NVN(nvnSamplerBuilderSetLodClamp, void, NVNsamplerBuilder *b, float lo, float hi) { SB(b)->lod_min = lo; SB(b)->lod_max = hi; }
NVN(nvnSamplerBuilderSetLodBias, void, NVNsamplerBuilder *b, float v) { SB(b)->lod_bias = v; }
NVN(nvnSamplerBuilderSetCompare, void, NVNsamplerBuilder *b, NVNcompareMode m, NVNcompareFunc f) { SB(b)->cmp_mode = m; SB(b)->cmp_func = f; }
NVN(nvnSamplerBuilderSetBorderColor, void, NVNsamplerBuilder *b, const float *c) { memcpy(SB(b)->border, c, 16); }
NVN(nvnSamplerBuilderSetMaxAnisotropy, void, NVNsamplerBuilder *b, float v) { SB(b)->aniso = v; }
NVN(nvnSamplerBuilderSetLodSnap, void, NVNsamplerBuilder *b, float v) { SB(b)->lod_snap = v; }   // Metal has no LOD snapping; stored for queries   // Metal 无对应，忽略 | No Metal equivalent, ignored
NVN(nvnSamplerBuilderGetMinMagFilter, void, const NVNsamplerBuilder *b, NVNminFilter *mi, NVNmagFilter *ma) {
    const samp_par *o = &((const samp_builder_t *)b)->p; *mi = (NVNminFilter)o->minf; *ma = (NVNmagFilter)o->magf;
}
NVN(nvnSamplerBuilderGetWrapMode, void, const NVNsamplerBuilder *b, NVNwrapMode *s, NVNwrapMode *t, NVNwrapMode *r) {
    const samp_par *o = &((const samp_builder_t *)b)->p; *s = (NVNwrapMode)o->ws; *t = (NVNwrapMode)o->wt; *r = (NVNwrapMode)o->wr;
}
NVN(nvnSamplerBuilderSetReductionFilter, void, NVNsamplerBuilder *b, NVNsamplerReduction r) { if ((unsigned)r > 2) die("invalid sampler reduction %d", (int)r); SB(b)->reduction = (uint8_t)r; }
NVN(nvnSamplerBuilderGetReductionFilter, NVNsamplerReduction, const NVNsamplerBuilder *b) { return (NVNsamplerReduction)((const samp_builder_t *)b)->p.reduction; }
NVN(nvnSamplerGetReductionFilter, NVNsamplerReduction, const NVNsampler *s) { return (NVNsamplerReduction)((const samp_t *)s)->p.reduction; }
NVN(nvnSamplerInitialize, NVNboolean, NVNsampler *s, const NVNsamplerBuilder *b) {
    samp_t *o = (samp_t *)s; o->magic = MAGIC('S', 'M', 'P', 0); o->p = ((const samp_builder_t *)b)->p;
    { static int samplog = -1; if (samplog < 0) samplog = getenv("DM_NVN_SAMPLOG") != NULL;
      if (samplog) { const samp_par *q = &o->p;
        fprintf(stderr, "[nvn-samp] s=%p min=%u mag=%u wrap=%u/%u/%u cmp=%u/%u red=%u lod=%.6g..%.6g bias=%.6g aniso=%.6g border=%.4g,%.4g,%.4g,%.4g snap=%.6g\n",
            (void *)s, q->minf, q->magf, q->ws, q->wt, q->wr, q->cmp_mode, q->cmp_func, q->reduction, q->lod_min, q->lod_max, q->lod_bias, q->aniso,
            q->border[0], q->border[1], q->border[2], q->border[3], q->lod_snap); } }
    return 1;
}
NVN(nvnSamplerFinalize, void, NVNsampler *s) { ((samp_t *)s)->magic = 0; }

// ---------- 程序 ----------
// ---------- Programs ----------
NVN(nvnProgramInitialize, NVNboolean, NVNprogram *p, NVNdevice *d) {
    (void)d; memset(p, 0, sizeof(prog_t)); ((prog_t *)p)->magic = MAGIC('P', 'R', 'O', 'G'); return 1;
}
NVN(nvnProgramFinalize, void, NVNprogram *p) { replay_enter(); mtl_prog_release((prog_t *)p); replay_leave(); ((prog_t *)p)->magic = 0; }
NVN(nvnProgramSetShaders, NVNboolean, NVNprogram *p, int n, const NVNshaderData *sd) {
    NVN_BLOCKING();
    prog_t *o = (prog_t *)p;
    if (n < 0 || n > 6) { LOG("【红】ProgramSetShaders 阶段数 %d", n); return 0; }
    mtl_prog_release(o); o->nstage = n; memcpy(o->sd, sd, n * sizeof *sd); o->serial = nvn_new_serial();
    mtl_prog_prefetch(o);
    OLOG("ProgramSetShaders %p n=%d data0=%#llx", (void *)p, n, n ? (unsigned long long)sd[0].data : 0ull);
    return 1;
}

#ifdef GAME_NS2
/* NVN2 (Switch 2) entry points Donkey Kong Bananza calls before its first frame; from seedds/nxnative 8dd0c98a (MIT).
   Programs come from a builder: SetDefaults, SetDevice, SetShaders(count, NVNshaderData[]), then
   nvnProgramInitializeFromBuilder. The stages are 16-byte {data, control} pairs as in NVN, so initializing from the builder is
   nvnProgramInitialize + nvnProgramSetShaders. The builder keeps the caller's array, which the game keeps until it
   initializes the program (its stack frame), as other NVN builders keep their pointers. */
typedef struct { NVNdevice *dev; const NVNshaderData *sd; int n; } ns2_prog_builder_t;
NVN_NOPROTO(nvnProgramBuilderSetDefaults, void, void *b) { memset(b, 0, sizeof(ns2_prog_builder_t)); }
NVN_NOPROTO(nvnProgramBuilderSetDevice, void, void *b, NVNdevice *d) { ((ns2_prog_builder_t *)b)->dev = d; }
NVN_NOPROTO(nvnProgramBuilderSetShaders, void, void *b, int n, const NVNshaderData *sd) { ((ns2_prog_builder_t *)b)->n = n; ((ns2_prog_builder_t *)b)->sd = sd; }
NVN_NOPROTO(nvnProgramInitializeFromBuilder, NVNboolean, NVNprogram *p, const void *b) {
    const ns2_prog_builder_t *o = (const ns2_prog_builder_t *)b;
    return h_nvnProgramInitialize(p, o->dev) && (!o->n || h_nvnProgramSetShaders(p, o->n, o->sd));
}
/* Hints and modes with nothing to do on Metal (seedds/nxnative implements them the same way): ZCull's stencil cull criteria
   (the host does no ZCull; the draws' own stencil test still applies), a queue's priority (one Metal queue), the
   intermediate shader cache (shaders are translated on the host), colour reduction (a bandwidth optimisation). Per-sample
   shading: Metal shades per sample only where the shader reads the sample index, so the mode is accepted, not applied. */
NVN_NOPROTO(nvnCommandBufferSetStencilCullCriteria, void, NVNcommandBuffer *c, int func, int ref) { (void)c; (void)func; (void)ref; }
NVN_NOPROTO(nvnQueueBuilderSetQueuePriority, void, NVNqueueBuilder *b, int priority) { (void)b; (void)priority; }
NVN_NOPROTO(nvnDeviceSetIntermediateShaderCache, void, NVNdevice *d, int max) { (void)d; (void)max; }
NVN_NOPROTO(nvnCommandBufferSetColorReductionEnable, void, NVNcommandBuffer *c, int on) { (void)c; (void)on; }
NVN_NOPROTO(nvnCommandBufferSetColorReductionThresholds, void, NVNcommandBuffer *c, int fmt, int lo, int hi) { (void)c; (void)fmt; (void)lo; (void)hi; }
NVN_NOPROTO(nvnProgramSetSampleShading, NVNboolean, NVNprogram *p, int mode) { (void)p; static int once; if (!once++) LOG("[nvn] nvnProgramSetSampleShading mode %d: Metal shades per sample only where the shader reads the sample index", mode); return 1; }
/* A queue NVN2 ties to a primary queue (Bananza's second queue): the host runs every queue's submits in order on its one
   Metal queue, so the tie needs no work. */
NVN_NOPROTO(nvnQueueBuilderSetPrimaryQueue, void, NVNqueueBuilder *b, NVNqueue *primary) { (void)b; (void)primary; }
/* NVN2 command buffer modes set on every command buffer Bananza begins: they tune how the GPU's front end runs the commands
   (compute overlapping the next work, geometry processing, recording), not what they produce. The host records and
   replays every command in order on Metal, so none changes its result. Open: what the values select on the console.
   Recording modes are 0, 1 and 2 (Pokemon Pokopia selects all three; kirakira-dev/ouncenative's NVN2 layer, MIT, accepts
   only these): another value is a call the host does not understand, said in red once. */
NVN_NOPROTO(nvnCommandBufferSetRecordingMode, void, NVNcommandBuffer *c, int mode) {
    (void)c;
    if (mode < 0 || mode > 2) { static _Atomic int bad; if (!atomic_exchange(&bad, 1)) LOG("【红】nvnCommandBufferSetRecordingMode %d：NVN2 只有 0 / 1 / 2，宿主照常录制 | unknown NVN2 recording mode, recorded as the others", mode); return; }
    static _Atomic int once; if (!atomic_exchange(&once, 1)) LOG("[nvn] nvnCommandBufferSetRecordingMode %d: the host records every command buffer alike", mode); }
NVN_NOPROTO(nvnCommandBufferSetGeometryProcessingMode, void, NVNcommandBuffer *c, int mode) {
    (void)c; static _Atomic int once; if (!atomic_exchange(&once, 1)) LOG("[nvn] nvnCommandBufferSetGeometryProcessingMode %d: no effect on Metal", mode); }
/* Scheduling hint: Metal schedules this ordered command stream itself. No
 * rendering state or visibility changes when the workload priority changes. */
NVN_NOPROTO(nvnCommandBufferSetComputeWorkloadPriority, void, NVNcommandBuffer *c, int priority) {
 (void)c;static _Atomic int once;if(!atomic_exchange(&once,1))LOG("[nvn] compute workload priority %d: native Metal scheduling, submission order preserved",priority);
}
NVN_NOPROTO(nvnCommandBufferSetComputeOverlapMode, void, NVNcommandBuffer *c, int mode) {
    /* 2026-11-08 diagnostic: the first calls with their value and command buffer (the game calls this once a frame; the value
       decides whether consecutive dispatches may overlap on NVN, i.e. whether the host's per-dispatch barrier is needed). */
    static _Atomic int n; int k = atomic_fetch_add(&n, 1);
    if (k < 48) LOG("[nvn] nvnCommandBufferSetComputeOverlapMode %d (call %d, cmdbuf %p): the host runs compute in submission order", mode, k, (void *)c); }
#endif

#ifdef GAME_SPLR
// NVNshaderDataExt = {data, control, extension}, 0x18 bytes. NVN 55 (Splatoon Raiders, SDK 21.4.4) uses the third field:
// the host identifies a stage by its control section and has no use for it, so it is ignored as seedds/nxnative does
// (dm/gfx/nvn/hle_nvn.c, MIT). Before 2026-12-05 a non-zero extension stopped the program.
typedef struct { NVNbufferAddress data; const void *control; uint64_t extension; } totk_shader_data_ext;
#else
// TOTK: NVNshaderDataExt = {data, control, reserved}, 0x18 bytes (runtime dump of main's call; reserved observed 0).
typedef struct { NVNbufferAddress data; const void *control; uint64_t reserved; } totk_shader_data_ext;
#endif
_Static_assert(sizeof(totk_shader_data_ext) == 0x18, "NVNshaderDataExt stride");
NVN_NOPROTO(nvnProgramSetShadersExt, NVNboolean, NVNprogram *p, int n, const totk_shader_data_ext *sd) {
    if (n < 0 || n > 6) { LOG("【红】ProgramSetShadersExt 阶段数 %d", n); return 0; }
    NVNshaderData plain[6];
    for (int i = 0; i < n; i++) {
#ifdef GAME_SPLR
        if (sd[i].extension) LOG("ProgramSetShadersExt extension field %#llx in stage %d: unused by the host",
                                 (unsigned long long)sd[i].extension, i);
#else
        if (sd[i].reserved) die("ProgramSetShadersExt: unknown non-zero field %#llx in stage %d", (unsigned long long)sd[i].reserved, i);
#endif
        plain[i] = (NVNshaderData){sd[i].data, sd[i].control};
    }
    return h_nvnProgramSetShaders(p, n, plain);
}

// ---------- 同步 / 事件 ----------
// ---------- Sync / events ----------
NVN(nvnSyncInitialize, NVNboolean, NVNsync *s, NVNdevice *d) { (void)d; sync_t *o = (sync_t *)s; qo_sync_forget(o); o->magic = MAGIC('S', 'Y', 'N', 'C'); qo_sync_publish(o, 0, 0); return 1; }
NVN(nvnSyncFinalize, void, NVNsync *s) { sync_t *o = (sync_t *)s; qo_sync_forget(o); o->magic = 0; }
// 围栏 = 「此前提交到队列的命令全部完成」：记下最近一次提交的栅栏值
// Fence = "all commands previously submitted to the queue have completed": record the fence value of the most recent submit
// TOTK: with the translation thread a fence is a submit count (bit 2 of fenced), see fence_now / fence_wait_to.
/* TOTK_SYNC_CHAIN=<n>[:<from frame>] (diagnostic): guest call chains of the first n fence placements and of the first n waits that block,
   to find the game code that makes frame N+1 wait for frame N on the GPU (see the 2026-10-15 timeline). */
static void guest_chain(const char *what);
static uint64_t g_frame;   // tentative; defined with the frame bookkeeping below
/* TOTK_QUEUE_TRACE=<first frame>:<frames> (diagnostic): each queue submit, fence, wait, window acquire and present of those
   frames, in call order with its queue, to see how a game orders work across its queues (Pokemon Pokopia, 2026-11-03) */
static void qtrace(const char *what, const void *q, long a, long b) {
    static long f0 = -1, nf; if (f0 < 0) { const char *e = getenv("TOTK_QUEUE_TRACE"); f0 = e ? atol(e) : 0; nf = e && strchr(e, ':') ? atol(strchr(e, ':') + 1) : (e ? 3 : 0); }
    uint64_t fr = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
    if (!nf || (long)fr < f0 || (long)fr >= f0 + nf) return;
    LOG("[qtrace] F%llu %s q=%p %ld %ld", (unsigned long long)fr, what, q, a, b);
}
static uint64_t g_game_sys;
extern _Atomic int runtime_survey_pending;
extern void runtime_survey_tick(uint64_t frame);
extern const int32_t runtime_survey_sync[2];
/* TOTK_SURVEY_DEBUG=1: while a command is pending, the first 6 waited syncs, their thread and guest call chain, and where the
   system object holds them (pointer at sys+o, or inside / pointed to from the object at *(sys+o)). */
static int vm_read8(uint64_t a, uint64_t *out);
static void survey_wait_debug(const NVNsync *s) {
    static int on = -1; static _Atomic int left = 6;
    if (on < 0) { const char *e = getenv("TOTK_SURVEY_DEBUG"); on = e && !strcmp(e, "1"); }
    if (!on || atomic_fetch_sub(&left, 1) <= 0) return;
    uint64_t sv = (uintptr_t)s, tid = 0; pthread_threadid_np(NULL, &tid);
    LOG("[survey] wait sync=%p frame=%llu thread=%llu", (const void *)s, (unsigned long long)__atomic_load_n(&g_frame, __ATOMIC_RELAXED), (unsigned long long)tid);
    for (uint64_t o = 0; g_game_sys && o < 0x800; o += 8) {
        uint64_t q;
        if (!vm_read8(g_game_sys + o, &q) || !q) continue;
        if (q == sv) LOG("[survey]   = *(sys+%#llx)", (unsigned long long)o);
        if (sv >= q && sv - q < 0x800) LOG("[survey]   = *(sys+%#llx)+%#llx", (unsigned long long)o, (unsigned long long)(sv - q));
        for (uint64_t o2 = 0; o2 < 0x800; o2 += 8) { uint64_t r; if (vm_read8(q + o2, &r) && r == sv) LOG("[survey]   = *(*(sys+%#llx)+%#llx)", (unsigned long long)o, (unsigned long long)o2); }
    }
    guest_chain("survey wait");
}
#ifdef GAME_TOTK2
extern uintptr_t runtime_survey_sync_address(void);
#endif
static void survey_after_wait(const NVNsync *s) {
    if (__builtin_expect(atomic_load_explicit(&runtime_survey_pending, memory_order_relaxed), 0)) {
        survey_wait_debug(s);
        uintptr_t at = g_game_sys ? *(const uintptr_t *)(uintptr_t)(g_game_sys + runtime_survey_sync[0]) : 0;
        if (at && runtime_survey_sync[1] >= 0) at = *(const uintptr_t *)(at + runtime_survey_sync[1]);
#ifdef GAME_TOTK2
        if (!at) at = runtime_survey_sync_address();
#endif
        if (at && (uintptr_t)s == at) runtime_survey_tick(__atomic_load_n(&g_frame, __ATOMIC_RELAXED));
    }
}
/* TOTK_SYNC_CHAIN=<n>[:<from frame>] */
static int sync_chain_left(int k) {
    static int lim = -2; static uint64_t from; static _Atomic int used[2];
    if (lim == -2) { const char *e = getenv("TOTK_SYNC_CHAIN"); lim = e ? atoi(e) : 0; from = e && strchr(e, ':') ? strtoull(strchr(e, ':') + 1, NULL, 10) : 0; }
    return lim > 0 && __atomic_load_n(&g_frame, __ATOMIC_RELAXED) >= from && atomic_fetch_add(&used[k], 1) < lim;
}
NVN(nvnQueueFenceSync, void, NVNqueue *q, NVNsync *s, NVNsyncCondition c, int f) { qtrace("fence", q, (long)(uintptr_t)s, 0); (void)c; (void)f; if (!async_replay() && qo_fence_sync(q, (sync_t *)s)) return; int tok; uint64_t v = fence_now(&tok); qo_sync_publish((sync_t *)s, tok ? 5u : 1u, v);
    if (sync_chain_left(0)) { char w[96]; snprintf(w, sizeof w, "FenceSync sync=%p fence=%llu cond=%d flags=%d", (void *)s, (unsigned long long)v, (int)c, f); guest_chain(w); } }
// 没围栏过的同步对象按真机行为等到超时；已围栏的只在 GPU 真正完成到该栅栏值后放行
// A sync object that was never fenced waits until timeout, as on a real device; a fenced one is released only after the GPU has actually completed up to that fence value
// TOTK_SYNC_LOG=1: CPU waits by kind (0 fence sync, 1 window-acquire sync): calls, calls that had to block, blocked time,
// and calls whose fence was the newest committed one (a full drain of the queue).
_Atomic uint64_t g_sw_calls[2], g_sw_blocked[2], g_sw_ns[2], g_sw_newest[2];
static int synclog_env(void) { static int on = -1; if (on < 0) on = getenv("TOTK_SYNC_LOG") != NULL; return on; }
/* TOTK_SYNC_LAG=1 (runtime "flag sync_lag 0|1"; off by default): the game's main thread waits every frame for the GPU to
   finish the frame it has just submitted (SyncWait on the newest fence, from observed_main; ~7 ms a frame in a heavy
   world scene on an M4 Air), so the game's CPU frame and the GPU frame never overlap. With the switch such a wait settles
   for the submission before it: the main thread computes frame N+1 while the GPU still draws frame N. A wait for any older
   fence is unchanged, and with the translation thread the newest submission must still be translated (its command memory
   is free again) before the wait returns; only the GPU part lags by one frame. */
static _Atomic int g_sync_lag = -1;
/* Metal fences that ended the last two submissions replayed on the game thread (no translation thread): a wait for the
   newest one, or for a later commit such as the present copy (Breath of the Wild presents between its submit and the
   wait), settles for the one before under TOTK_SYNC_LAG. */
static _Atomic uint64_t g_sub_fence_last, g_sub_fence_prev;
void nvn_set_sync_lag(int on) { atomic_store(&g_sync_lag, on != 0); LOG("[flag] sync_lag = %d", on != 0); }
/* Breath of the Wild (Switch 1 and NS2 Edition) has it on by default (user 2026-10-28; 1.6.0 Hebra: 8.78 -> 7.29 ms a frame with p95 unchanged, where
   Tears of the Kingdom's p95 went up to 22 ms and stays off); TOTK_SYNC_LAG=0 turns it off. Paired with SBUF_SNAP_DEFAULT=1 (#2346). */
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
#define SYNC_LAG_DEFAULT 1
#else
#define SYNC_LAG_DEFAULT 0
#endif
/* TOTK_SYNC_LAG=2 (OOT experiment 2026-11-08, default off): the game's main thread waits at the start of frame N+1 for the
   fence that ended frame N's rendering (3 submissions before the newest, so mode 1 never applies): its CPU frame (game
   logic + inline replay, ~10 ms) and the GPU frame never overlap -- 1536x864: 20.2 ms = GPU 18.8 + the serial part;
   handheld 1280x720: 16-25 ms bimodal. Mode 2 records the newest fence at every present (the end of that frame) and
   settles a wait that falls inside frame i for the end of frame i-1, so the CPU runs one frame ahead of the GPU. */
static uint64_t g_pf_fence[16]; static unsigned g_pf_n; static uint64_t g_sw_frame_lagged;
static int sync_lag_frame_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_SYNC_LAG"); v = e && atoi(e) == 2; if (v) LOG("[nvn] TOTK_SYNC_LAG=2：等上一帧渲染栅栏时放宽到再上一帧末（实验）| a wait inside frame i settles for the end of frame i-1"); } return v; }
static int sync_lag_on(void) {
    int v = atomic_load(&g_sync_lag);
    if (v < 0) {
        const char *e = getenv("TOTK_SYNC_LAG");
        if (e) {
            v = atoi(e) == 1;
        } else {
            v = SYNC_LAG_DEFAULT;
            /* Guardrail #2346: never leave default TOTK_SYNC_LAG=1 active when OOT_SBUF_SNAPSHOT=0 is explicitly set
               (prevents 1-frame texture/glyph corruption unless the caller explicitly requests TOTK_SYNC_LAG=1). */
            const char *sb = getenv("OOT_SBUF_SNAPSHOT");
            if (v && sb && atoi(sb) == 0) {
                v = 0;
                LOG("[nvn] Guardrail #2346: OOT_SBUF_SNAPSHOT=0 disables default TOTK_SYNC_LAG=1 (set TOTK_SYNC_LAG=1 explicitly to override)");
            }
        }
        atomic_store(&g_sync_lag, v);
        if (v) LOG("[nvn] TOTK_SYNC_LAG=1：游戏等最近一次提交的 GPU 完成时放宽到上一次提交 | waits for the newest submission settle for the one before it");
    }
    return v;
}
int nvn_sync_lag_active(void) { return sync_lag_on() || sync_lag_frame_on(); }   // nvn_mtl.m: one-off GPU result reads wait (TOTK_READBACK_WAIT)
NVN(nvnSyncWait, NVNsyncWaitResult, const NVNsync *s, uint64_t timeout) {
    NVN_BLOCKING();
    const sync_t *o = (const sync_t *)s;
    uint32_t fenced = 0; uint64_t sfence = 0;
    qo_sync_snapshot(o, &fenced, &sfence);
    if (!fenced) {
        if (sync_chain_left(1)) { char w[96]; snprintf(w, sizeof w, "SyncWait on an unfenced sync=%p timeout=%llu", (const void *)s, (unsigned long long)timeout); guest_chain(w); }
        return NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED;
    }
    if (fenced & 8) {   // fenced on a guest queue whose work is still parked (nvn_queue_order.inc)
        if (!qo_sync_wait_snapshot(o, timeout, &fenced, &sfence)) return NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED;
        if (!fenced) return NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED;
    }
    int k = (fenced & 2) != 0, lg = synclog_env();
    if (lg) { atomic_fetch_add(&g_sw_calls[k], 1); if (sfence == mtl_last_fence()) atomic_fetch_add(&g_sw_newest[k], 1); }
    int tok = (fenced & 4) != 0;
    uint64_t want = sfence;   // the fence whose GPU completion is waited for (TOTK_SYNC_LAG: one submission earlier)
    if (want > 1 && sync_lag_on()) {
        int t; uint64_t last = atomic_load(&g_sub_fence_last), prev = atomic_load(&g_sub_fence_prev);
        if (tok) { if (fence_now(&t) == want) want--; }
        else if (last && want >= last && prev < last) want = prev;
        else if (want == mtl_last_fence()) want--;
    }
    if (want > 1 && !tok && sync_lag_frame_on()) {   // TOTK_SYNC_LAG=2: the wait falls inside frame i -> the end of frame i-1
        uint64_t end_i = 0, end_prev = 0;
        for (unsigned i = 0; i < 16; i++) { uint64_t f = g_pf_fence[i]; if (f >= want && (!end_i || f < end_i)) end_i = f; }
        for (unsigned i = 0; i < 16; i++) { uint64_t f = g_pf_fence[i]; if (end_i && f < end_i && f > end_prev) end_prev = f; }
        if (end_i && end_prev && end_prev < want) { want = end_prev; if (++g_sw_frame_lagged % 600 == 1) LOG("[nvn] 按帧放宽栅栏等待：第 %llu 次（等 %llu → %llu）", (unsigned long long)g_sw_frame_lagged, (unsigned long long)sfence, (unsigned long long)want); }
    }
    if (tok ? fence_wait_to(sfence, want, 0) : mtl_wait(want, 0)) { survey_after_wait(s); mtl_wb_fence_done(); return NVN_SYNC_WAIT_RESULT_ALREADY_SIGNALED; }
    uint64_t t0 = lg ? now_ns() : 0;
    totk_tl(TL_WAIT_IN, sfence, sfence == mtl_last_fence());
    { void qo_note(uint32_t, const void *, uint64_t, uint64_t); qo_note(15, s, sfence, want); }
    if (sync_chain_left(1)) { char w[96]; snprintf(w, sizeof w, "SyncWait sync=%p fence=%llu newest=%d", (const void *)s, (unsigned long long)sfence, sfence == mtl_last_fence()); guest_chain(w); }
    int ok = tok ? fence_wait_to(sfence, want, timeout) : mtl_wait(want, timeout);
    totk_tl(TL_WAIT_OUT, sfence, ok);
    { void qo_note(uint32_t, const void *, uint64_t, uint64_t); qo_note(16, s, sfence, (uint64_t)ok); }
    if (lg) { atomic_fetch_add(&g_sw_blocked[k], 1); atomic_fetch_add(&g_sw_ns[k], now_ns() - t0); }
    if (ok) { survey_after_wait(s); mtl_wb_fence_done(); }
    return ok ? NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED : NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED;
}
NVN(nvnEventBuilderSetDefaults, void, NVNeventBuilder *b) { memset(b, 0, sizeof(ev_builder_t)); }
NVN(nvnEventBuilderSetStorage, void, NVNeventBuilder *b, const NVNmemoryPool *p, int64_t off) { *(ev_builder_t *)b = (ev_builder_t){(const pool_t *)p, off}; }
NVN(nvnEventInitialize, NVNboolean, NVNevent *e, const NVNeventBuilder *b) {
    const ev_builder_t *s = (const ev_builder_t *)b;
    if (s->pool) totk_vpool_note_taken(s->pool);
    if (!s->pool || !s->pool->mem) { LOG("【红】EventInitialize 没有存储"); return 0; }
    *(ev_t *)e = (ev_t){MAGIC('E', 'V', 'N', 'T'), (volatile uint32_t *)(s->pool->mem + s->off)}; return 1;
}
NVN(nvnEventFinalize, void, NVNevent *e) { ((ev_t *)e)->magic = 0; }
NVN(nvnEventGetValue, uint32_t, const NVNevent *e) { return *((const ev_t *)e)->val; }
static void ev_signal(const ev_t *e, int mode, uint32_t v) { if (mode == NVN_EVENT_SIGNAL_MODE_ADD) *e->val += v; else *e->val = v; }
NVN(nvnEventSignal, void, NVNevent *e, NVNeventSignalMode m, uint32_t v) { ev_signal((const ev_t *)e, m, v); qo_cpu_signal(((const ev_t *)e)->val); }

// ---------- 队列 ----------
// ---------- Queue ----------
#define QB(b) ((queue_builder_t *)(b))
NVN(nvnQueueBuilderSetDefaults, void, NVNqueueBuilder *b) {
    NVNdevice *dev = QB(b)->dev; memset(b, 0, sizeof(queue_builder_t)); QB(b)->dev = dev;
    QB(b)->cmd_sz = 65536; QB(b)->comp_sz = 262144; QB(b)->ctl_sz = 16384; QB(b)->flush = 4096;   // 设备默认值 | Device defaults
}
NVN(nvnQueueBuilderSetDevice, void, NVNqueueBuilder *b, NVNdevice *d) { QB(b)->dev = d; }
NVN(nvnQueueBuilderSetFlags, void, NVNqueueBuilder *b, int f) { QB(b)->flags = f; }
NVN(nvnQueueBuilderSetCommandMemorySize, void, NVNqueueBuilder *b, size_t n) { QB(b)->cmd_sz = n; }
NVN(nvnQueueBuilderSetComputeMemorySize, void, NVNqueueBuilder *b, size_t n) { QB(b)->comp_sz = n; }
NVN(nvnQueueBuilderSetControlMemorySize, void, NVNqueueBuilder *b, size_t n) { QB(b)->ctl_sz = n; }
NVN(nvnQueueBuilderSetCommandFlushThreshold, void, NVNqueueBuilder *b, size_t n) { QB(b)->flush = n; }
// 队列内存：命令 + 计算 + 控制三块之和按 4 KiB 取整（宿主不使用，只需游戏按此大小分配）
// Queue memory: the sum of the command + compute + control blocks rounded to 4 KiB (the host does not use it; the game only needs to allocate this size)
NVN(nvnQueueBuilderGetQueueMemorySize, size_t, const NVNqueueBuilder *b) {
    const queue_builder_t *o = (const queue_builder_t *)b;
    return (o->cmd_sz + o->comp_sz + o->ctl_sz + 4095) & ~(size_t)4095;
}
NVN(nvnQueueBuilderSetQueueMemory, void, NVNqueueBuilder *b, void *m, size_t n) { QB(b)->mem = m; QB(b)->mem_sz = n; }
NVN(nvnQueueInitialize, NVNboolean, NVNqueue *q, const NVNqueueBuilder *b) {
    *(queue_t *)q = (queue_t){MAGIC('Q', 'U', 'E', 'U'), ((const queue_builder_t *)b)->dev, 0};
    OLOG("QueueInitialize %p", (void *)q); return 1;
}
NVN(nvnQueueFinalize, void, NVNqueue *q) { ((queue_t *)q)->magic = 0; }
NVN(nvnQueueGetError, NVNqueueGetErrorResult, NVNqueue *q, NVNqueueErrorInfo *info) {
    (void)q; if (info) memset(info, 0, sizeof *info); return NVN_QUEUE_GET_ERROR_RESULT_GPU_NO_ERROR;
}
NVN(nvnQueueFlush, void, NVNqueue *q) { if (!async_replay()) qo_queue_flush(q); }
NVN(nvnQueueFinish, void, NVNqueue *q) { NVN_BLOCKING(); if (!async_replay()) qo_drain(q); totk_tl(TL_FINISH_IN, 0, 0); replay_enter(); mtl_finish(); mtl_wb_fence_done(); replay_leave(); totk_tl(TL_FINISH_OUT, 0, 0); }

// ---------- 命令缓冲：录进游戏的命令内存，提交时执行 CPU 可见副作用 ----------
// ---------- Command buffer: record into the game's command memory, perform CPU-visible side effects at submit ----------
#define CB(c) ((cmd_t *)(c))
#ifdef GAME_BOTW
/* Diagnostics (TOTK_CB_CHECK=1, Breath of the Wild): each record appended and each Begin / EndRecording first checks that
   the host fields of the command buffer still make sense -- the write pointer inside the host segment and the two inline
   sentinels intact -- and logs the first violations with the game code that called (a game writing into the
   NVNcommandBuffer object directly, through code inlined from NVN 53's headers, would show up here). */
static void guest_chain(const char *what);
/* The write pointer each command buffer had after our own last change (side table): a different one at the next record
   means something else moved it. */
#define CB_SEEN 4096
static struct { const cmd_t *o; uint8_t *cur; } g_cb_seen[CB_SEEN];
static pthread_mutex_t g_cb_seen_mu = PTHREAD_MUTEX_INITIALIZER;
static int cb_check_on(void) { static int on = -1; if (on < 0) on = getenv("TOTK_CB_CHECK") != NULL; return on; }
static void cb_seen_set(const cmd_t *o) {
    if (!cb_check_on()) return;
    unsigned i = (unsigned)(((uintptr_t)o >> 5) % CB_SEEN);
    pthread_mutex_lock(&g_cb_seen_mu); g_cb_seen[i].o = o; g_cb_seen[i].cur = o->cur; pthread_mutex_unlock(&g_cb_seen_mu);
}
static void cb_check(const cmd_t *o, const char *where) {
    if (!cb_check_on()) return;
    unsigned i = (unsigned)(((uintptr_t)o >> 5) % CB_SEEN);
    pthread_mutex_lock(&g_cb_seen_mu); int moved = g_cb_seen[i].o == o && g_cb_seen[i].cur != o->cur; uint8_t *was = g_cb_seen[i].cur; pthread_mutex_unlock(&g_cb_seen_mu);
    if (moved) { static _Atomic int said_m; if (atomic_fetch_add(&said_m, 1) < 12) {
        const uint64_t *q = (const uint64_t *)(uintptr_t)was;
        LOG("【红】[cb-check] %s: the write pointer of command buffer %p moved from %p to %p outside our code (%+lld bytes); bytes there: %016llx %016llx %016llx %016llx",
            where, (const void *)o, (void *)was, (void *)o->cur, (long long)(o->cur - was), (unsigned long long)q[0], (unsigned long long)q[1], (unsigned long long)q[2], (unsigned long long)q[3]);
        guest_chain("cb-check moved"); } }
    int bad = o->inline_cur != ~0ull || o->inline_end != 0 || (o->seg && (o->cur < o->seg || o->cur > o->end));
    static _Atomic int said;
    if (bad && atomic_fetch_add(&said, 1) < 12) {
        const uint64_t *w = (const uint64_t *)o;
        LOG("【红】[cb-check] %s: command buffer %p seg %p cur %p end %p flags10 %#llx inline %#llx/%#llx recording %u; words %016llx %016llx %016llx %016llx %016llx %016llx",
            where, (const void *)o, (void *)o->seg, (void *)o->cur, (void *)o->end, (unsigned long long)o->guest_flags, (unsigned long long)o->inline_cur, (unsigned long long)o->inline_end, o->recording,
            (unsigned long long)w[0], (unsigned long long)w[1], (unsigned long long)w[2], (unsigned long long)w[3], (unsigned long long)w[4], (unsigned long long)w[5]);
        guest_chain("cb-check");
    }
}
#endif
#define OP_RESERVE 24                             // 段尾永远留够一条 JUMP / END | Always keep enough room at the segment end for one JUMP / END

static _Atomic size_t g_rec_pins_n;
static void rec_pins_clear(cmd_t *o);
static void rec_pins_end(cmd_t *o);
static void rec_pins_add_ops(cmd_t *o, const uint8_t *p);
NVN(nvnCommandBufferInitialize, NVNboolean, NVNcommandBuffer *c, NVNdevice *d) {
    if (atomic_load_explicit(&g_rec_pins_n, memory_order_relaxed)) rec_pins_clear(CB(c));
    memset(c, 0, sizeof(cmd_t)); CB(c)->magic = MAGIC('C', 'M', 'D', 'B'); CB(c)->dev = d; CB(c)->inline_cur = ~0ull; CB(c)->inline_end = 0; return 1;
}
NVN(nvnCommandBufferFinalize, void, NVNcommandBuffer *c) {
    if (CB(c)->has_rec_pins) { rec_pins_clear(CB(c)); CB(c)->has_rec_pins = 0; }
    free(CB(c)->seg); CB(c)->seg = CB(c)->cur = CB(c)->end = NULL; CB(c)->magic = 0;
}
/* TOTK_CTL_LOG (diagnostic): memory callbacks, control memory additions, and the first recording of each command buffer
   past the control memory it was given (how a game sizes and refills its control memory; Pokemon Pokopia, 2026-11-03) */
static int ctl_log_left(void) { static _Atomic int on = -1; static _Atomic int left = 200; int v = atomic_load_explicit(&on, memory_order_relaxed); if (v < 0) { v = getenv("TOTK_CTL_LOG") != NULL; atomic_store_explicit(&on, v, memory_order_relaxed); } return v && atomic_fetch_sub_explicit(&left, 1, memory_order_relaxed) > 0; }
void runtime_describe_address(uint64_t a, char *out, size_t n);
NVN(nvnCommandBufferSetMemoryCallback, void, NVNcommandBuffer *c, PFNNVNCOMMANDBUFFERMEMORYCALLBACKPROC cb) { CB(c)->cb = cb;
    if (ctl_log_left()) { char w[96] = ""; runtime_describe_address((uint64_t)(uintptr_t)cb, w, sizeof w); LOG("[ctl] SetMemoryCallback cb=%p fn=%s", (void *)c, w); } }
NVN(nvnCommandBufferSetMemoryCallbackData, void, NVNcommandBuffer *c, void *d) { CB(c)->cb_data = d; }
// 诊断 DM_NVN_CMDSTAT=1：每 300 帧记一行命令录制的用量——每帧录了多少字节 / 多少条、游戏每次给多大一段命令内存、每帧补内存回调几次、宿主补段几次、
// 各类命令的条数与字节（找「我们的记录比真机命令大多少」）。只计数，不改录制 / 回放
// Diagnostic DM_NVN_CMDSTAT=1: every 300 frames log one line of command recording usage -- how many bytes / records were recorded per frame, how large a command memory segment the game gives each time, how many out-of-memory callbacks per frame, how many host-supplied segments,
// and the count and bytes of each command type (to find "how much larger our records are than real-device commands"). Counts only; does not change recording / replay
static _Atomic int g_cs_on = -1;
static struct { uint64_t bytes, recs, grants, grant_bytes, grant_min, grant_max, cbs, hostseg, op_n[64], op_b[64], frame0, waste; } g_cs;
static pthread_mutex_t g_cs_mu = PTHREAD_MUTEX_INITIALIZER;
uint64_t dm_nvn_frame_count(void);
static int cs_on(void) { int v = atomic_load_explicit(&g_cs_on, memory_order_relaxed); if (v < 0) { v = getenv("DM_NVN_CMDSTAT") != NULL; atomic_store_explicit(&g_cs_on, v, memory_order_relaxed); } return v; }
static void cs_op(uint32_t op, uint32_t size) { if (!cs_on() || op >= 64) return; pthread_mutex_lock(&g_cs_mu); g_cs.op_n[op]++; g_cs.op_b[op] += size; pthread_mutex_unlock(&g_cs_mu); }
static void cs_dump(void) {   // 每帧调一次（出图处） | Called once per frame (at present)
    if (!cs_on()) return; uint64_t f = dm_nvn_frame_count(); if (f - g_cs.frame0 < 300) return;
    pthread_mutex_lock(&g_cs_mu); double n = (double)(f - g_cs.frame0); char top[700]; int k = 0; uint8_t used[64] = {0};
    for (int r = 0; r < 8; r++) { int bi = -1; for (int i = 0; i < 64; i++) if (!used[i] && g_cs.op_b[i] && (bi < 0 || g_cs.op_b[i] > g_cs.op_b[bi])) bi = i; if (bi < 0) break; used[bi] = 1;
        k += snprintf(top + k, sizeof top - k, " 命令%d：%.0f 条×%.0f 字节=%.1f KB；", bi, g_cs.op_n[bi] / n, (double)g_cs.op_b[bi] / (double)g_cs.op_n[bi], g_cs.op_b[bi] / n / 1024.0); }
    LOG("[nvn] 命令内存 至帧 %llu：每帧录 %.1f KB / %.0f 条；游戏给段 每帧 %.2f 次，每段 均 %.1f KB（最小 %.1f / 最大 %.1f）；补内存回调 每帧 %.2f 次；宿主补段 每帧 %.3f 次；换段丢弃的段尾 每帧 %.1f KB｜每帧%s",
        (unsigned long long)f, g_cs.bytes / n / 1024.0, g_cs.recs / n, g_cs.grants / n, g_cs.grants ? g_cs.grant_bytes / (double)g_cs.grants / 1024.0 : 0, g_cs.grant_min / 1024.0, g_cs.grant_max / 1024.0, g_cs.cbs / n, g_cs.hostseg / n, g_cs.waste / n / 1024.0, top);
    memset(&g_cs, 0, sizeof g_cs); g_cs.frame0 = f; pthread_mutex_unlock(&g_cs_mu);
}
static __thread uint32_t t_rec_hist[OP_COUNT_]; static __thread uint32_t t_rec_n;
static void put_hdr(uint8_t *p, uint32_t op, uint32_t size) { op_hdr h = {op, size}; memcpy(p, &h, sizeof h); if (op) { cs_op(op, size); if (op < OP_COUNT_) t_rec_hist[op]++; } }
// TOTK: records are written into a growable host buffer per command buffer, never into game command memory.
// Games hand the same command memory to several command buffers recording concurrently (budgeted for real NVN
// encodings); our records are larger and would overwrite each other there. The game's memory is accounted only.
static void cmd_reserve(cmd_t *o, size_t need) {
    if (o->seg && o->cur + need + OP_RESERVE <= o->end) return;
    size_t used = o->seg ? (size_t)(o->cur - o->seg) : 0;
    size_t cap = o->seg ? (size_t)(o->end - o->seg) : 0; if (!cap) cap = 64 << 10;
    while (used + need + OP_RESERVE > cap) cap *= 2;
    uint8_t *b = realloc(o->seg, cap); if (!b) die("command recording buffer allocation (%zu bytes)", cap);
    o->seg = b; o->cur = b + used; o->end = b + cap;
}

// TOTK diagnostics: guest return chain of the current NVN call (frames link through runtime_hle_switch).
void runtime_describe_address(uint64_t a, char *out, size_t n);
static void guest_chain(const char *what) {
    char line[1024]; size_t o = 0; uint64_t *fp = (uint64_t *)__builtin_frame_address(0);
    for (int i = 0; i < 14 && fp && !((uintptr_t)fp & 7); i++) { char w[96]; runtime_describe_address(fp[1], w, sizeof w); if (o < sizeof line - 100) o += snprintf(line + o, sizeof line - o, " <- %s", w); if ((uint64_t *)fp[0] == fp) break; fp = (uint64_t *)fp[0]; }
    LOG("[chain] %s%s", what, line);
}
/* Offset in main of the first guest return address on the frame chain (0 = none): which game code issued the call. */
static uint64_t guest_main_caller(void) {
    extern int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
    uint64_t *fp = (uint64_t *)__builtin_frame_address(0);
    for (int i = 0; i < 16 && fp && !((uintptr_t)fp & 7); i++) {
        const char *nm; uint64_t off;
        if (runtime_module_offset(fp[1], &nm, &off) && !strcmp(nm, "main")) return off;
        if ((uint64_t *)fp[0] == fp) break; fp = (uint64_t *)fp[0];
    }
    return 0;
}
static void release_copies(uintptr_t lo, uintptr_t hi);
NVN(nvnCommandBufferAddCommandMemory, void, NVNcommandBuffer *c, const NVNmemoryPool *p, ptrdiff_t off, size_t n) {
    if (cmdlog_env()) LOG("[cmd] AddCommandMemory cb=%p size=%#zx (accounting only)", (void *)c, n);
    /* Command memory can be shared by independent recordings with distinct control memory. */
    totk_vpool_note_taken((const pool_t *)p);
    uintptr_t base = (uintptr_t)(p ? ((const pool_t *)p)->mem : NULL) + (uintptr_t)off;
    CB(c)->cmd_base = base; CB(c)->game_size = n; CB(c)->cmd_used = 0; CB(c)->hw_used = 0;
}
// The SDK encodes handles in control memory (sdk+0x444530). Reusing that storage retires its copies.
NVN(nvnCommandBufferAddControlMemory, void, NVNcommandBuffer *c, void *m, size_t n) {
    if (cmdlog_env()) LOG("[cmd] AddControlMemory cb=%p mem=%p size=%#zx", (void *)c, m, n);
    if (ctl_log_left()) LOG("[ctl] F%llu AddControlMemory cb=%p mem=%p size=%#zx (was %p used %#zx of %#zx)", (unsigned long long)__atomic_load_n(&g_frame_pub, __ATOMIC_ACQUIRE), (void *)c, m, n, CB(c)->ctl, CB(c)->ctl_used, CB(c)->ctl_size);
#ifndef GAME_BOTW   /* NVN 53 handles do not live in control memory: Breath of the Wild re-adds a command buffer's control memory and keeps calling handles recorded before (botw.md) */
    { uintptr_t lo = (uintptr_t)m;
      if (lo && n) {
          if (n > UINTPTR_MAX - lo) {
              static _Atomic int warned;
              if (!atomic_exchange_explicit(&warned, 1, memory_order_relaxed))
                  LOG("【红】[cmd] AddControlMemory range wraps (%p + %#zx): ignored", m, n);
          } else {
              release_copies(lo, lo + n);
          }
      } }
#endif
    CB(c)->ctl = m; CB(c)->ctl_size = (m && n > UINTPTR_MAX - (uintptr_t)m) ? 0 : n; CB(c)->ctl_used = 0;
}
NVN(nvnCommandBufferGetControlMemorySize, size_t, const NVNcommandBuffer *c) { return ((const cmd_t *)c)->ctl_size; }
/* Usage is reported (records live in host memory, but the game decides from it whether a recording is empty);
   it is bounded by the memory the game provided, so the game never sees more used than it gave. */
#ifdef GAME_BOTW
static int used_log_left(void);
static uint64_t guest_main_caller(void);
NVN(nvnCommandBufferGetControlMemoryUsed, size_t, const NVNcommandBuffer *c) { const cmd_t *o = (const cmd_t *)c; size_t r = o->ctl_used < o->ctl_size ? o->ctl_used : o->ctl_size;
    if (used_log_left()) LOG("[cmd-used] control memory used %#zx (given %#zx) asked by main+%#llx", r, o->ctl_size, (unsigned long long)guest_main_caller());
    return r; }
#else
NVN(nvnCommandBufferGetControlMemoryUsed, size_t, const NVNcommandBuffer *c) { const cmd_t *o = (const cmd_t *)c; return o->ctl_used < o->ctl_size ? o->ctl_used : o->ctl_size; }
#endif
NVN(nvnCommandBufferGetControlMemoryFree, size_t, const NVNcommandBuffer *c) { const cmd_t *o = (const cmd_t *)c; return o->ctl_size - (o->ctl_used < o->ctl_size ? o->ctl_used : o->ctl_size); }
NVN(nvnCommandBufferGetCommandMemorySize, size_t, const NVNcommandBuffer *c) { return ((const cmd_t *)c)->game_size; }
#ifdef GAME_BOTW
/* Diagnostics (TOTK_CMD_USED_LOG=<n>): the first n usage queries with the game code that asked and the answer. */
static int used_log_left(void) { static int left = -2; if (left == -2) { const char *e = getenv("TOTK_CMD_USED_LOG"); left = e ? atoi(e) : 0; } return left > 0 ? left-- : 0; }
static uint64_t guest_main_caller(void);
NVN(nvnCommandBufferGetCommandMemoryUsed, size_t, const NVNcommandBuffer *c) { const cmd_t *o = (const cmd_t *)c; size_t r = o->hw_used < o->game_size ? o->hw_used : o->game_size;
    if (used_log_left()) LOG("[cmd-used] command memory used %#zx (records %#zx, given %#zx) asked by main+%#llx", r, o->cmd_used, o->game_size, (unsigned long long)guest_main_caller());
    return r; }
#else
NVN(nvnCommandBufferGetCommandMemoryUsed, size_t, const NVNcommandBuffer *c) { const cmd_t *o = (const cmd_t *)c; return o->hw_used < o->game_size ? o->hw_used : o->game_size; }
#endif
NVN(nvnCommandBufferGetCommandMemoryFree, size_t, const NVNcommandBuffer *c) { const cmd_t *o = (const cmd_t *)c; return o->game_size - (o->hw_used < o->game_size ? o->hw_used : o->game_size); }
NVN(nvnCommandBufferGetMemoryCallback, PFNNVNCOMMANDBUFFERMEMORYCALLBACKPROC, const NVNcommandBuffer *c) { return ((const cmd_t *)c)->cb; }
NVN_NOPROTO(nvnCommandBufferGetMemoryCallbackData, void *, const NVNcommandBuffer *c) { return ((const cmd_t *)c)->cb_data; }
// 取一条记录的空间；不够则按 NVN 约定回调游戏补命令内存
// Get space for one record; if not enough, call back into the game per the NVN convention to add command memory
static uint8_t *cmd_alloc(cmd_t *o, uint32_t size) {
#ifdef GAME_BOTW
    cb_check(o, "record");
#endif
    size = (size + 7) & ~7u;
    cmd_reserve(o, size);
    if (cs_on()) { pthread_mutex_lock(&g_cs_mu); g_cs.bytes += size; g_cs.recs++; pthread_mutex_unlock(&g_cs_mu); }
    uint8_t *p = o->cur; o->cur += size; o->cmd_used += size; o->hw_used += size; o->last_rec = size; put_hdr(p, 0, size);
#ifdef GAME_BOTW
    cb_seen_set(o);
#endif
    return p;
}
/* TOTK: the game sums nvnCommandBufferGetCommandMemoryUsed over recordings to size resource heaps (RSTB), so usage must be what
   the real NVN pushbuffer encoding takes, not our record size. Known encodings (Maxwell methods, from a real recording):
   DrawElements 12 words (index format, index address, 6-word draw macro, 1-word macro), DrawElementsBaseVertex 11 words,
   BindVertexAttribState 1+n words, BindVertexStreamState 16+n words, BindVertexBuffer 6 words each (address + limit). */
static void hw_fix(cmd_t *o, size_t bytes) { o->hw_used += bytes; o->hw_used -= o->last_rec; o->last_rec = bytes; }
/* A Switch 2 game's driver writes other sizes (nvn2_driver_sizes.h): HW_SIZE picks this build's, HW2 gives a call whose
   Switch size was never measured (it counts our record) the Switch 2's. */
#ifdef GAME_NS2
#include "nvn2_driver_sizes.h"
#define HW_SIZE(nvn1, nvn2) (nvn2)
#define HW2(c, bytes) hw_fix(CB(c), bytes)
#else
#define HW_SIZE(nvn1, nvn2) (nvn1)
#define HW2(c, bytes) ((void)0)
#endif
#include "nvn_record_compact.h"
static int reclog_limit(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { const char *e = getenv("DM_NVN_RECLOG"); r = e ? atoi(e) : 0; atomic_store_explicit(&v, r, memory_order_relaxed); } return r; }
extern void runtime_frametrace_event(int kind) __attribute__((weak_import));   // "frametrace" diagnostic (Mac runtime)
NVN(nvnCommandBufferBeginRecording, void, NVNcommandBuffer *c) {
    if (runtime_frametrace_event) runtime_frametrace_event(10);
    cmd_t *o = CB(c);
    if (o->recording) LOG("【红】BeginRecording 重入");
    if (o->has_rec_pins) { rec_pins_clear(o); o->has_rec_pins = 0; }
    o->recording = 1; o->cur = o->seg;   /* the previous recording was copied at EndRecording */
#ifdef GAME_BOTW
    cb_seen_set(o);
#endif
    o->rec_start = o->cmd_used;
    uint8_t *p = cmd_alloc(o, 8); put_hdr(p, OP_BEGIN, 8); o->hw_used -= 8;   /* BEGIN/END records have no hardware equivalent */
    o->hw_start = o->hw_used; memset(t_rec_hist, 0, sizeof t_rec_hist);
}
// TOTK: an NVN command handle lives in the command buffer's control memory; games reuse command memory
// for later recordings while still calling earlier handles (observed: temporary command buffers sharing one
// 4 MiB command region, each with its own control memory). The finished recording is therefore copied into
// host memory (following segment jumps), and the copy lives until the same control memory is added again.
typedef struct { uintptr_t ctl_lo, ctl_hi; uint8_t *copy; uint64_t stale_at; uint32_t token; } cmd_copy;   // stale_at: submit count when its memory was re-added (0 = live); token: its mark is in the control memory (copy_token_write)
static uint64_t g_submits;
static inline uint64_t submits_now(void) { return __atomic_load_n(&g_submits, __ATOMIC_RELAXED); }
/* Recently freed handles, to report what a later use of a freed handle looked like.
   FREED_RING is 131072 (~7.0 MiB BSS) on macOS (exceeding bw2's ~120,760 pre-world-entry drops) and 65536 (~3.5 MiB)
   on iOS; g_freed_token (4096 entries, ~224 KiB) preserves mark-gone releases separately from AddControlMemory churn. */
#if TARGET_OS_IPHONE
#define FREED_RING 65536
#else
#define FREED_RING 131072
#endif
#define FREED_TOKEN_RING 4096
typedef struct { uintptr_t h; uint64_t freed_at, stale_at, used_at, made_at; uintptr_t lo; uint8_t by_token; } freed_rec;
static freed_rec g_freed[FREED_RING]; static unsigned g_nfreed;
static freed_rec g_freed_token[FREED_TOKEN_RING]; static unsigned g_nfreed_token;
/* Sharded live copy-pointer index: 64 cacheline-aligned shards let !GAME_BOTW copy_acquire / copy_acquire_batch
   verify liveness and acquire a per-copy reference under ONLY the target handle's shard lock (zero g_copy_mu on the
   hot path), eliminating multi-core contention while preserving UAF/ABA safety.
   Strict lock hierarchy: g_copy_mu -> g_pin_mu -> shard->lock (never reverse). */
#define COPY_REFCOUNT_AVAILABLE 1
#define LIVE_SHARDS 64u
#define LIVE_SHARD_MASK (LIVE_SHARDS - 1u)
typedef struct {
    _Alignas(128) os_unfair_lock lock;
    uint8_t **tab;
    size_t cap, n;
} live_shard;
_Static_assert(sizeof(live_shard) >= 64 && sizeof(live_shard) % 64 == 0 && _Alignof(live_shard) >= 64, "live_shard must be cacheline-aligned");
static live_shard g_live_shards[LIVE_SHARDS];
static inline uint64_t live_copy_hash(const uint8_t *p) {
    uint64_t x = ((uintptr_t)p >> 4) * UINT64_C(0x9E3779B97F4A7C15);
    return x ^ (x >> 33);
}
static inline size_t live_copy_shard_idx(uint64_t h) { return (size_t)(h >> 58) & LIVE_SHARD_MASK; }
static inline size_t live_copy_slot_hash(uint64_t h, size_t cap) { return (size_t)(h >> 16) & (cap - 1); }
static void live_shard_add_locked(live_shard *s, uint8_t *p, uint64_t h) {   /* s->lock held */
    if ((s->n + 1) * 2 > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 64;
        uint8_t **nt = calloc(nc, sizeof *nt); if (!nt) die("live copy index");
        for (size_t i = 0; i < s->cap; i++) if (s->tab[i]) {
            size_t j = live_copy_slot_hash(live_copy_hash(s->tab[i]), nc);
            while (nt[j]) j = (j + 1) & (nc - 1);
            nt[j] = s->tab[i];
        }
        free(s->tab); s->tab = nt; s->cap = nc;
    }
    size_t j = live_copy_slot_hash(h, s->cap);
    while (s->tab[j]) j = (j + 1) & (s->cap - 1);
    s->tab[j] = p; s->n++;
}
static int live_shard_has_locked(const live_shard *s, const uint8_t *p, uint64_t h) {   /* s->lock held; never dereferences p */
    if (!p || !s->cap) return 0;
    for (size_t j = live_copy_slot_hash(h, s->cap); s->tab[j]; j = (j + 1) & (s->cap - 1))
        if (s->tab[j] == p) return 1;
    return 0;
}
static void live_shard_del_locked(live_shard *s, const uint8_t *p, uint64_t h) {   /* s->lock held; Knuth Algorithm R (zero tombstones) */
    if (!p || !s->cap) return;
    size_t i = live_copy_slot_hash(h, s->cap);
    while (s->tab[i] && s->tab[i] != p) i = (i + 1) & (s->cap - 1);
    if (!s->tab[i]) return;
    for (size_t j = i;;) {
        s->tab[i] = NULL;
        for (;;) {
            j = (j + 1) & (s->cap - 1);
            if (!s->tab[j]) { s->n--; return; }
            size_t k = live_copy_slot_hash(live_copy_hash(s->tab[j]), s->cap);
            if (i <= j ? (i < k && k <= j) : (i < k || k <= j)) continue;
            break;
        }
        s->tab[i] = s->tab[j]; i = j;
    }
}
static void live_copy_add(uint8_t *p) {   /* g_copy_mu held; lock order: g_copy_mu -> shard->lock */
    uint64_t h = live_copy_hash(p);
    live_shard *s = &g_live_shards[live_copy_shard_idx(h)];
    os_unfair_lock_lock(&s->lock);
    live_shard_add_locked(s, p, h);
    os_unfair_lock_unlock(&s->lock);
}
__attribute__((unused)) static int live_copy_has(const uint8_t *p) {   /* shard->lock only; safe with or without g_copy_mu */
    if (!p) return 0;
    uint64_t h = live_copy_hash(p);
    live_shard *s = &g_live_shards[live_copy_shard_idx(h)];
    os_unfair_lock_lock(&s->lock);
    int found = live_shard_has_locked(s, p, h);
    os_unfair_lock_unlock(&s->lock);
    return found;
}
static void live_copy_del(const uint8_t *p) {   /* g_copy_mu held; lock order: g_copy_mu -> shard->lock */
    if (!p) return;
    uint64_t h = live_copy_hash(p);
    live_shard *s = &g_live_shards[live_copy_shard_idx(h)];
    os_unfair_lock_lock(&s->lock);
    live_shard_del_locked(s, p, h);
    os_unfair_lock_unlock(&s->lock);
}
__attribute__((unused)) static size_t live_copy_count(void) {   /* diagnostic / probe helper; lock order: (optional g_copy_mu) -> shard->lock */
    size_t total = 0;
    for (size_t i = 0; i < LIVE_SHARDS; i++) {
        os_unfair_lock_lock(&g_live_shards[i].lock);
        total += g_live_shards[i].n;
        os_unfair_lock_unlock(&g_live_shards[i].lock);
    }
    return total;
}
#ifndef NVN_COPY_HOOK_AFTER_INLINE_ACQUIRE
#define NVN_COPY_HOOK_AFTER_INLINE_ACQUIRE(h) ((void)0)
#endif
#ifndef NVN_COPY_HOOK_BEFORE_SUBMIT_EXEC
#define NVN_COPY_HOOK_BEFORE_SUBMIT_EXEC(h, n) ((void)0)
#endif
#ifndef NVN_COPY_HOOK_BEFORE_QO_SUBMIT
#define NVN_COPY_HOOK_BEFORE_QO_SUBMIT(h, n) ((void)0)
#endif
#ifndef NVN_COPY_HOOK_BEFORE_X_PUSH
#define NVN_COPY_HOOK_BEFORE_X_PUSH(h, n) ((void)0)
#endif
static size_t g_ncopies;
/* TOTK: copies indexed by the 4 KiB page of their control-memory position (a copy covers one byte, ctl_lo). Releasing a
   re-added control region looks at its pages only: it used to scan all ~30,000 live copies under one lock on every
   AddControlMemory (about 65 per frame, from three recording threads), ~19 ms of game-thread time per frame on iPhone 14. */
#define COPY_PAGE_SHIFT 12
typedef struct { uintptr_t page; cmd_copy *v; uint32_t n, cap; uint16_t used, empty; } copy_bucket;   // empty: all its copies are gone (cbk_compact drops it)
static copy_bucket *g_cbk; static size_t g_cbk_cap, g_cbk_used, g_cbk_empty;   // open addressing, power-of-two capacity; emptied buckets go at a sweep window start
static uint64_t g_cbk_compactions;
static size_t cbk_slot(uintptr_t page) { uint64_t h = (uint64_t)page * 0x9E3779B97F4A7C15ull; return (size_t)(h >> 20) & (g_cbk_cap - 1); }
static copy_bucket *cbk_get(uintptr_t page, int create) {   // g_copy_mu held
    if (create && (g_cbk_used + 1) * 2 > g_cbk_cap) {
        size_t oc = g_cbk_cap; copy_bucket *ob = g_cbk; g_cbk_cap = oc ? oc * 2 : 1024; g_cbk = calloc(g_cbk_cap, sizeof *g_cbk); if (!g_cbk) die("command copy index");
        for (size_t i = 0; i < oc; i++) if (ob[i].used) { size_t k = cbk_slot(ob[i].page); while (g_cbk[k].used) k = (k + 1) & (g_cbk_cap - 1); g_cbk[k] = ob[i]; }
        free(ob);
    }
    if (!g_cbk_cap) return NULL;
    for (size_t k = cbk_slot(page);; k = (k + 1) & (g_cbk_cap - 1)) {
        if (g_cbk[k].used && g_cbk[k].page == page) return &g_cbk[k];
        if (!g_cbk[k].used) { if (!create) return NULL; g_cbk[k] = (copy_bucket){page, NULL, 0, 0, 1, 0}; g_cbk_used++; return &g_cbk[k]; }
    }
}
static pthread_mutex_t g_copy_mu = PTHREAD_MUTEX_INITIALIZER;
/* The opaque handle points past this host-only validation and accounting prefix. */
#define COPY_MAGIC 0x59504f43444d43ull   /* "CMDCOPY" */
#ifdef GAME_BOTW
typedef struct copy_prefix {
    _Atomic uint64_t magic; _Atomic uint64_t used_at; uint64_t made_at;
    uint32_t body_bytes, last_size; _Atomic uint32_t used; _Atomic uint32_t refs;
    uint64_t *ubo, *call; uint32_t nubo, ncall; uint32_t *ubo_last, *call_off;
    uint32_t len; _Atomic uint8_t detached; uint8_t has_deferred, has_pins, pad_b1_;
    struct copy_prefix *det_prev, *det_next;
    uint64_t pad3_;
} copy_prefix;   // used: called or submitted at least once (NVN 53 lifetime, release_copies); refs: 1 = live table + active readers/submissions
#else
typedef struct copy_prefix {
    _Atomic uint64_t magic; _Atomic uint64_t used_at; uint64_t made_at;
    uint32_t body_bytes, last_size, hw_bytes; _Atomic uint32_t refs;
    uint64_t *ubo, *call; uint32_t nubo, ncall; uint32_t *ubo_last, *call_off;
    uint32_t len; _Atomic uint8_t detached; uint8_t has_deferred, has_pins;
#ifdef GAME_BOTW2
    _Atomic uint8_t used;
#else
    uint8_t pad_b1_;
#endif
    struct copy_prefix *det_prev, *det_next;
    uint64_t pad3_;
} copy_prefix;   // hw_bytes: the recording's command memory on hardware (EndRecording); refs: 1 = live table + active readers/submissions; ubo / call: the recording's uniform ranges and OP_CALL; ubo_last / call_off / len: see flat_note (2026-11-10)
#endif
_Static_assert(sizeof(copy_prefix) % 16 == 0, "copy_prefix must preserve 16-byte handle alignment");
static _Atomic uint64_t g_copy_bytes;   /* live recording-copy bytes (logged with the copy count) */
static copy_prefix *copy_of(NVNcommandHandle h) { copy_prefix *c = (copy_prefix *)(uintptr_t)h - 1; return c; }
static uint8_t *flatten_recording_ops(const uint8_t *p);
/* The recording's uniform bindings and nested calls, gathered while the copy is made (2026-11-08): the replay's uniform
   snapshot used to walk every op of every submission again, on the game's main thread between the game's signal and the
   commit (usnap_collect 0.76 + rng_sort 0.86 ms a frame in Ocarina's village). Ranges as usnap_collect takes them (an address
   and a size up to 64 KiB), stored as (start, end) pairs deduplicated and sorted by start; the calls are followed by the
   replay through their own copies (nvn_mtl.m usnap_presorted). */
/* 2026-11-10: each range also keeps the offset in the copy of the last OP_BIND_UBO that binds it (ubo_last), each call its
   op's offset (call_off), and the copy its length (len). An item resumed after an event wait takes its uniforms from a
   cursor inside the copy: the ranges still to be bound are those with ubo_last at or past the cursor (hle_copy_ubo_rest),
   so the replay no longer walks and sorts the rest of the stream on every resume (2 of 3 snapshots in Ocarina, tp90a:
   usnap_collect 0.54 + rng_sort 0.75 of 13.9 ms of replay). While gathered, a range is (start, end, offset). */
/* TOTK_FLAT_SORT_FAST (default on; =0 libc qsort path, =2 verify both produce bit-exact lists), 2026-12-28:
   EndRecording used to append every OP_BIND_UBO to a growing malloc'd triple array and call libc qsort with an indirect
   flat_rng_cmp comparator on every recording (2.10% of total process CPU on M4 in TOTK NS2). Instead, deduplicate (lo, hi)
   on the fly in per-thread scratch (linear scan up to 8 unique ranges, then a generation-stamped open-addressed hash table
   with O(1) per-recording reset), skip sorting when unique ranges already arrived sorted, sort deduplicated ranges with an
   inline typed insertion/introsort (no indirect calls, O(n log n) worst case), and pack (ubo pairs + ubo_last) into a
   single exact-size allocation. */
/* flat_sort_begin */
static int flat_sort_fast_mode(void) {
    static _Atomic int v = -1;
    int cur = atomic_load_explicit(&v, memory_order_relaxed);
    if (cur < 0) { const char *e = getenv("TOTK_FLAT_SORT_FAST"); cur = e ? atoi(e) : 1; if (cur < 0 || cur > 2) cur = 1; atomic_store_explicit(&v, cur, memory_order_relaxed); }
    return cur;
}
typedef struct { uint64_t lo; uint32_t size, off; } flat_rng;
typedef struct { uint32_t gen, idx; } flat_ht_ent;
typedef struct { flat_rng *rng; uint32_t cap; flat_ht_ent *ht; uint32_t ht_cap, gen; int in_use; } flat_scratch;
static pthread_key_t g_flat_key;
static pthread_once_t g_flat_once = PTHREAD_ONCE_INIT;
static int g_flat_tls_ok;
static void flat_scratch_free(void *p) { flat_scratch *s = p; if (s) { free(s->rng); free(s->ht); free(s); } }
static void flat_key_init(void) { g_flat_tls_ok = pthread_key_create(&g_flat_key, flat_scratch_free) == 0; }
static flat_scratch *flat_scratch_acquire(int *owned) {
    pthread_once(&g_flat_once, flat_key_init);
    if (g_flat_tls_ok) {
        flat_scratch *s = pthread_getspecific(g_flat_key);
        if (!s) {
            s = calloc(1, sizeof *s);
            if (!s) return NULL;
            if (pthread_setspecific(g_flat_key, s) == 0) { s->in_use = 1; *owned = 0; return s; }
            /* pthread_setspecific failed: hand ownership to caller so flat_store/abort frees s cleanly. */
            s->in_use = 1; *owned = 1; return s;
        }
        if (!s->in_use) { s->in_use = 1; *owned = 0; return s; }
    }
    flat_scratch *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->in_use = 1; *owned = 1; return s;
}
static inline int flat_rng_lt(const flat_rng *a, const flat_rng *b) {
    return a->lo < b->lo || (a->lo == b->lo && (uint64_t)(a->lo + a->size) < (uint64_t)(b->lo + b->size));
}
static inline uint32_t flat_rng_hash(uint64_t lo, uint32_t size) {
    uint64_t h = lo * UINT64_C(0x9E3779B97F4A7C15) ^ (uint64_t)size * UINT64_C(0xBF58476D1CE4E5B9);
    return (uint32_t)(h ^ (h >> 32));
}
static size_t flat_ht_next_cap(size_t cur_cap, size_t n) {
    const size_t max_cap = (size_t)UINT32_MAX < SIZE_MAX / sizeof(flat_ht_ent) ? (size_t)UINT32_MAX : SIZE_MAX / sizeof(flat_ht_ent);
    if (n > (max_cap - 16) / 2) return 0;
    size_t need = n * 2 + 16;
    size_t nc = cur_cap ? cur_cap : 32;
    while (nc < need) {
        if (nc > max_cap / 2) return 0;
        nc *= 2;
    }
    return nc <= max_cap ? nc : 0;
}
static int flat_ht_grow(flat_scratch *s, uint32_t n) {
    size_t nc = flat_ht_next_cap((size_t)s->ht_cap, (size_t)n);
    if (!nc) return 0;
    flat_ht_ent *nt = calloc(nc, sizeof *nt);
    if (!nt) return 0;
    free(s->ht); s->ht = nt; s->ht_cap = (uint32_t)nc; s->gen = 1;
    uint32_t mask = (uint32_t)(nc - 1);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = flat_rng_hash(s->rng[i].lo, s->rng[i].size) & mask;
        while (nt[k].gen == 1) k = (k + 1) & mask;
        nt[k] = (flat_ht_ent){1, i};
    }
    return 1;
}
static int flat_ht_activate(flat_scratch *s, uint32_t n) {
    if (!s->ht || (size_t)n * 2 >= (size_t)s->ht_cap) return flat_ht_grow(s, n);
    if (++s->gen == 0) { memset(s->ht, 0, (size_t)s->ht_cap * sizeof *s->ht); s->gen = 1; }
    uint32_t g = s->gen, mask = s->ht_cap - 1;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = flat_rng_hash(s->rng[i].lo, s->rng[i].size) & mask;
        while (s->ht[k].gen == g) k = (k + 1) & mask;
        s->ht[k] = (flat_ht_ent){g, i};
    }
    return 1;
}
static void flat_rng_insort(flat_rng *a, uint32_t n) {
    for (uint32_t i = 1; i < n; i++) {
        flat_rng v = a[i]; uint32_t j = i;
        while (j > 0 && flat_rng_lt(&v, &a[j - 1])) { a[j] = a[j - 1]; j--; }
        a[j] = v;
    }
}
static void flat_rng_sift(flat_rng *a, uint32_t root, uint32_t n) {
    flat_rng v = a[root];
    for (;;) {
        uint32_t c = root * 2 + 1;
        if (c >= n) break;
        if (c + 1 < n && flat_rng_lt(&a[c], &a[c + 1])) c++;
        if (!flat_rng_lt(&v, &a[c])) break;
        a[root] = a[c]; root = c;
    }
    a[root] = v;
}
static void flat_rng_heapsort(flat_rng *a, uint32_t n) {
    for (uint32_t i = n / 2; i > 0; i--) flat_rng_sift(a, i - 1, n);
    for (uint32_t i = n - 1; i > 0; i--) { flat_rng t = a[0]; a[0] = a[i]; a[i] = t; flat_rng_sift(a, 0, i); }
}
static void flat_rng_introsort(flat_rng *a, uint32_t n, int depth) {
    while (n > 24) {
        if (depth <= 0) { flat_rng_heapsort(a, n); return; }
        depth--;
        uint32_t mid = n >> 1, last = n - 1;
        if (flat_rng_lt(&a[mid], &a[0])) { flat_rng t = a[0]; a[0] = a[mid]; a[mid] = t; }
        if (flat_rng_lt(&a[last], &a[mid])) {
            flat_rng t = a[mid]; a[mid] = a[last]; a[last] = t;
            if (flat_rng_lt(&a[mid], &a[0])) { flat_rng t2 = a[0]; a[0] = a[mid]; a[mid] = t2; }
        }
        flat_rng pivot = a[mid];
        uint32_t i = 0, j = last;
        for (;;) {
            while (flat_rng_lt(&a[i], &pivot)) i++;
            while (flat_rng_lt(&pivot, &a[j])) j--;
            if (i >= j) break;
            flat_rng t = a[i]; a[i] = a[j]; a[j] = t;
            i++; j--;
        }
        uint32_t left = j + 1, right = n - left;
        if (left < right) { flat_rng_introsort(a, left, depth); a += left; n = right; }
        else { flat_rng_introsort(a + left, right, depth); n = left; }
    }
    if (n > 1) flat_rng_insort(a, n);
}
static void flat_rng_sort(flat_rng *a, uint32_t n) {
    if (n <= 24) { if (n > 1) flat_rng_insort(a, n); return; }
    int depth = 2 * (31 - __builtin_clz(n));
    flat_rng_introsort(a, n, depth);
}
typedef struct {
    uint64_t *ubo, *call; uint32_t *coff; uint32_t nubo, cubo, ncall, ccall;
    flat_scratch *sc; int sc_owned, ht_active, unsorted;
    uint64_t *ref_ubo; uint32_t ref_nubo, ref_cubo;
    uint8_t has_deferred, has_pins;
} flat_lists;
static void flat_lists_abort(flat_lists *l) {
    if (l->sc) { if (l->sc_owned) flat_scratch_free(l->sc); else l->sc->in_use = 0; l->sc = NULL; }
    free(l->ubo); free(l->ref_ubo); free(l->call); free(l->coff);
    l->ubo = l->ref_ubo = l->call = NULL; l->coff = NULL;
}
static inline size_t flat_rng_next_cap(size_t cur_cap) {
    const size_t max_cap = (size_t)UINT32_MAX < SIZE_MAX / sizeof(flat_rng) ? (size_t)UINT32_MAX : SIZE_MAX / sizeof(flat_rng);
    if (!cur_cap) return 32;
    if (cur_cap > max_cap / 2) return 0;
    return cur_cap * 2;
}
static inline void flat_rng_push(flat_scratch *s, flat_lists *l, flat_rng r) {
    if (l->nubo == s->cap) {
        size_t nc = flat_rng_next_cap((size_t)s->cap);
        if (!nc) die("uniform range list capacity overflow");
        flat_rng *nr = realloc(s->rng, nc * sizeof *s->rng);
        if (!nr) die("uniform range list");
        s->rng = nr; s->cap = (uint32_t)nc;
    }
    s->rng[l->nubo++] = r;
}
static void flat_note_ubo_fast(flat_lists *l, uint64_t lo, uint32_t size, uint32_t off) {
    if (!l->sc) { l->sc = flat_scratch_acquire(&l->sc_owned); if (!l->sc) die("uniform range scratch"); }
    flat_scratch *s = l->sc;
    flat_rng r = {lo, size, off};
    if (!l->unsorted) {
        if (!l->nubo) { flat_rng_push(s, l, r); return; }
        flat_rng *prev = &s->rng[l->nubo - 1];
        if (prev->lo == lo && prev->size == size) { if (off > prev->off) prev->off = off; return; }
        if (flat_rng_lt(prev, &r)) { flat_rng_push(s, l, r); return; }
        l->unsorted = 1;
        if (l->nubo > 8) { if (!flat_ht_activate(s, l->nubo)) die("uniform range hash"); l->ht_active = 1; }
    }
    if (!l->ht_active) {
        for (uint32_t i = 0; i < l->nubo; i++) {
            if (s->rng[i].lo == lo && s->rng[i].size == size) {
                if (off > s->rng[i].off) s->rng[i].off = off;
                return;
            }
        }
        if (l->nubo == 8) { if (!flat_ht_activate(s, l->nubo)) die("uniform range hash"); l->ht_active = 1; }
    }
    if (l->ht_active) {
        if ((size_t)l->nubo * 2 >= (size_t)s->ht_cap) { if (!flat_ht_grow(s, l->nubo)) die("uniform range hash"); }
        uint32_t g = s->gen, mask = s->ht_cap - 1;
        uint32_t k = flat_rng_hash(lo, size) & mask;
        for (;;) {
            if (s->ht[k].gen != g) {
                uint32_t idx = l->nubo;
                flat_rng_push(s, l, r);
                s->ht[k] = (flat_ht_ent){g, idx};
                return;
            }
            uint32_t idx = s->ht[k].idx;
            if (s->rng[idx].lo == lo && s->rng[idx].size == size) {
                if (off > s->rng[idx].off) s->rng[idx].off = off;
                return;
            }
            k = (k + 1) & mask;
        }
    }
    flat_rng_push(s, l, r);
}
static void flat_note(flat_lists *l, const op_hdr *h, const uint8_t *q, size_t off) {
    if (h->op == OP_BIND_UBO) {
        p_bind_buf b; memcpy(&b, q + 8, sizeof b);
        if (!b.addr || !b.size || b.size > 65536) return;
        int mode = flat_sort_fast_mode();
        if (mode) {
            flat_note_ubo_fast(l, b.addr, (uint32_t)b.size, (uint32_t)off);
            if (mode == 2) {
                if (l->ref_nubo == l->ref_cubo) { l->ref_cubo = l->ref_cubo ? l->ref_cubo * 2 : 16; l->ref_ubo = realloc(l->ref_ubo, (size_t)l->ref_cubo * 3 * sizeof *l->ref_ubo); if (!l->ref_ubo) die("uniform range ref list"); }
                l->ref_ubo[3 * l->ref_nubo] = b.addr; l->ref_ubo[3 * l->ref_nubo + 1] = b.addr + b.size; l->ref_ubo[3 * l->ref_nubo + 2] = off; l->ref_nubo++;
            }
        } else {
            if (l->nubo == l->cubo) { l->cubo = l->cubo ? l->cubo * 2 : 16; l->ubo = realloc(l->ubo, (size_t)l->cubo * 3 * sizeof *l->ubo); if (!l->ubo) die("uniform range list"); }
            l->ubo[3 * l->nubo] = b.addr; l->ubo[3 * l->nubo + 1] = b.addr + b.size; l->ubo[3 * l->nubo + 2] = off; l->nubo++;
        }
    } else if (h->op == OP_CALL) {
        uint64_t t; memcpy(&t, q + 8, 8);
        if (l->ncall == l->ccall) { l->ccall = l->ccall ? l->ccall * 2 : 4; l->call = realloc(l->call, (size_t)l->ccall * sizeof *l->call); l->coff = realloc(l->coff, (size_t)l->ccall * sizeof *l->coff); if (!l->call || !l->coff) die("call list"); }
        l->coff[l->ncall] = (uint32_t)off; l->call[l->ncall++] = t;
        l->has_deferred = 1;
#ifndef FLAT_SORT_INC
    } else if (h->op == OP_BIND_TEX || h->op == OP_BIND_IMG || h->op == OP_BIND_SAMP) {
        const p_bind_handles *b = (const p_bind_handles *)(const void *)(q + 8);
        if (b->src && b->n > 0 && b->n <= 32) l->has_deferred = 1;
    } else if (h->op == OP_SET_RT || h->op == OP_COPY_B2T || h->op == OP_COPY_T2B || h->op == OP_CLEAR_TEX || h->op == OP_COPY_T2T) {
        l->has_pins = 1;
#endif
    }
}
static int flat_rng_cmp(const void *a, const void *b) { const uint64_t *x = a, *y = b; return x[0] < y[0] ? -1 : x[0] > y[0] ? 1 : x[1] < y[1] ? -1 : x[1] > y[1]; }
static uint32_t flat_store_ref(uint64_t *ubo, uint32_t nubo, uint32_t **out_last) {
    if (nubo > 1) qsort(ubo, nubo, 3 * sizeof *ubo, flat_rng_cmp);
    uint32_t *last = malloc((size_t)nubo * sizeof *last); if (!last) die("uniform range offsets");
    uint32_t m = 0;   // deduplicated in place, (start, end, offset) triples packed down to (start, end) pairs; the offset kept is the largest
    for (uint32_t i = 0; i < nubo; i++) {
        uint64_t lo = ubo[3 * i], hi = ubo[3 * i + 1]; uint32_t off = (uint32_t)ubo[3 * i + 2];
        if (m && ubo[2 * m - 2] == lo && ubo[2 * m - 1] == hi) { if (off > last[m - 1]) last[m - 1] = off; continue; }
        ubo[2 * m] = lo; ubo[2 * m + 1] = hi; last[m++] = off;
    }
    *out_last = last;
    return m;
}
static void flat_store(copy_prefix *c, flat_lists *l, size_t len) {
    int mode = flat_sort_fast_mode();
    uint32_t *last = NULL;
    if (mode && l->nubo) {
        flat_scratch *s = l->sc;
        uint32_t m = l->nubo;
        if (m > 1 && l->unsorted) flat_rng_sort(s->rng, m);
        uint64_t *dst = malloc((size_t)m * (2 * sizeof(uint64_t) + sizeof(uint32_t)));
        if (!dst) die("uniform range list");
        last = (uint32_t *)(dst + 2 * (size_t)m);
        for (uint32_t i = 0; i < m; i++) {
            dst[2 * i] = s->rng[i].lo; dst[2 * i + 1] = s->rng[i].lo + s->rng[i].size; last[i] = s->rng[i].off;
        }
        l->ubo = dst;
        if (mode == 2) {
            uint32_t *ref_last = NULL;
            uint32_t ref_m = flat_store_ref(l->ref_ubo, l->ref_nubo, &ref_last);
            if (ref_m != m || memcmp(dst, l->ref_ubo, (size_t)m * 2 * sizeof(uint64_t)) || memcmp(last, ref_last, (size_t)m * sizeof(uint32_t)))
                die("TOTK_FLAT_SORT_FAST=2: uniform range list differs (m=%u ref=%u)", m, ref_m);
            free(ref_last);
        }
    } else if (!mode && l->nubo) {
        l->nubo = flat_store_ref(l->ubo, l->nubo, &last);
    }
    if (l->sc) { if (l->sc_owned) flat_scratch_free(l->sc); else l->sc->in_use = 0; l->sc = NULL; }
    free(l->ref_ubo); l->ref_ubo = NULL;
    c->ubo = l->ubo; c->nubo = l->nubo; c->call = l->call; c->ncall = l->ncall; c->ubo_last = last; c->call_off = l->coff;
    c->len = len <= UINT32_MAX ? (uint32_t)len : 0;
#ifdef FLAT_SORT_INC
    c->pad2_ = 0; c->pad3_ = 0;
#else
    atomic_store_explicit(&c->detached, 0, memory_order_relaxed);
    c->has_deferred = l->has_deferred; c->has_pins = l->has_pins;
#ifdef GAME_BOTW2
    atomic_store_explicit(&c->used, 0, memory_order_relaxed);
#else
    c->pad_b1_ = 0;
#endif
    c->det_prev = c->det_next = NULL; c->pad3_ = 0;
#endif
}
/* flat_sort_end */
/* When TOTK_FLAT_SORT_FAST=1, ubo_last is packed right after the 2*nubo uint64_t pairs in c->ubo's single allocation.
   When TOTK_FLAT_SORT_FAST=0, c->ubo has capacity >= 3*nubo uint64_t so c->ubo + 2*nubo lies strictly inside c->ubo and
   can never alias a separately malloc'd c->ubo_last. */
static void copy_lists_free(copy_prefix *c) {
    if (c->ubo_last && (!c->ubo || c->ubo_last != (uint32_t *)(c->ubo + 2 * (size_t)c->nubo))) free(c->ubo_last);
    free(c->ubo); free(c->call); free(c->call_off);
    c->ubo = c->call = NULL; c->ubo_last = c->call_off = NULL; c->nubo = c->ncall = 0;
}
/* The lists of copy h for a replay that goes on at cur inside it (the ranges with last[i] >= *off and the calls with
   coff[i] >= *off are still to come), or -1 when h is not a copy, has no length or cur lies outside it. */
int hle_copy_ubo_rest(uint64_t h, const uint8_t *cur, const uint64_t **ubo, const uint32_t **last, int *nubo, const uint64_t **call, const uint32_t **coff, int *ncall, uint32_t *off) {
    const copy_prefix *c = copy_of((NVNcommandHandle)h);
    if (!h || atomic_load_explicit(&c->magic, memory_order_acquire) != COPY_MAGIC || !c->len) return -1;
    const uint8_t *base = (const uint8_t *)(uintptr_t)h;
    if (cur < base || cur >= base + c->len) return -1;
    *ubo = c->ubo; *last = c->ubo_last; *nubo = (int)c->nubo; *call = c->call; *coff = c->call_off; *ncall = (int)c->ncall; *off = (uint32_t)(cur - base); return 0;
}
/* For the replay's uniform snapshot: the lists a flattened copy gathered, or -1 for a handle that is not one (a probe's stream). */
int hle_copy_ubo_lists(uint64_t h, const uint64_t **ubo, int *nubo, const uint64_t **call, int *ncall) {
    const copy_prefix *c = copy_of((NVNcommandHandle)h);
    if (!h || atomic_load_explicit(&c->magic, memory_order_acquire) != COPY_MAGIC) return -1;
    *ubo = c->ubo; *nubo = (int)c->nubo; *call = c->call; *ncall = (int)c->ncall; return 0;
}
/* TOTK_FLATTEN_FAST (default on; =0 the op-by-op copy, =2 both and compare), 2026-10-24: a recording sits contiguous in
   the recorder's one buffer (cmd_reserve reallocs it whole), so the copy is one exact-size allocation and one memcpy after
   a header walk that checks the ops and works out what the op-by-op copy derives. The op-by-op copy grew its buffer from
   4 KiB by doubling (realloc moved the bytes each time) and called memcpy per op: ~0.5 ms per frame on the game's main
   thread at Kakariko (tl-dghot: memmove 51 + realloc 32 samples of 965 busy). A recording with a jump goes the old way. */
static int flatten_fast_mode(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { const char *e = getenv("TOTK_FLATTEN_FAST"); r = e ? atoi(e) : 1; atomic_store_explicit(&v, r, memory_order_relaxed); } return r; }
static uint8_t *flatten_recording(const uint8_t *p) {
    int mode = flatten_fast_mode();
    if (!mode) return flatten_recording_ops(p);
    const uint8_t *q = p; size_t len = 0; int compact = 0, bulk_ok = 1, first = 1; uint32_t last_size = 0, end_size = 0; flat_lists fl = {0};
    for (;;) {
        op_hdr h; memcpy(&h, q, sizeof h);
        if (h.size < 8 || (h.size & 7)) die("corrupt recording at %p (op %u size %u)", (const void *)q, h.op, h.size);
        if (h.op == OP_JUMP) { flat_lists_abort(&fl); return flatten_recording_ops(p); }
        uint32_t step = h.size; const uint8_t *record = q; uint8_t expanded[48];
        if (record_draw_expand(q,expanded)) { compact = 1; record = expanded; memcpy(&h,record,8); }
        flat_note(&fl, &h, record, len);
        if (h.op >= OP_COUNT_ || h.size > (64u << 20)) bulk_ok = 0;
        if (first) { if (h.op != OP_BEGIN || h.size != 8) bulk_ok = 0; first = 0; }
        else if (h.op == OP_BEGIN) bulk_ok = 0;
        else if (h.op != OP_END) last_size = h.size;
        q += step; len += h.size;
        if (h.op == OP_END) { end_size = h.size; break; }
    }
    size_t n = sizeof(copy_prefix) + len;
    uint8_t *out = malloc(n); if (!out) die("command copy allocation");
    if (!compact) memcpy(out + sizeof(copy_prefix), p, len);
    else { // one exact allocation; copy unchanged spans together, expand only draws
        const uint8_t *r = p, *span = p; uint8_t *dst = out + sizeof(copy_prefix);
        while (r < q) { op_hdr h; memcpy(&h,r,8); uint8_t expanded[48];
            uint32_t bytes = record_draw_expand(r,expanded);
            if (bytes) { size_t unchanged = (size_t)(r-span); memcpy(dst,span,unchanged); dst += unchanged;
                memcpy(dst,expanded,bytes); dst += bytes; span = r + h.size; }
            r += h.size;
        }
        memcpy(dst,span,(size_t)(q-span));
    }
    copy_prefix *c = (copy_prefix *)out; atomic_store_explicit(&c->used_at, 0, memory_order_relaxed); c->made_at = submits_now(); flat_store(c, &fl, len);
#ifdef GAME_BOTW
    atomic_store_explicit(&c->used, 0, memory_order_relaxed);
#else
    c->hw_bytes = 0;
#endif
    size_t body = n >= sizeof(copy_prefix) + 16 ? n - sizeof(copy_prefix) - 16 : 0;
    c->body_bytes = bulk_ok && end_size == 8 && body <= UINT32_MAX ? (uint32_t)body : 0;
    c->last_size = c->body_bytes ? last_size : 0;
    atomic_store_explicit(&c->refs, 1, memory_order_relaxed);
    atomic_store_explicit(&c->magic, COPY_MAGIC, memory_order_release);
    g_copy_bytes += malloc_size(out);
    if (mode == 2) {   /* self-check: the op-by-op copy must be byte-identical, prefix fields included */
        uint8_t *ref = flatten_recording_ops(p); copy_prefix *r = (copy_prefix *)ref - 1;
        static _Atomic uint64_t checked;
        if (malloc_size(r) < n || memcmp(out + sizeof(copy_prefix), ref, len) || r->body_bytes != c->body_bytes || r->last_size != c->last_size)
            die("TOTK_FLATTEN_FAST=2: fast copy differs (len %zu, body %u/%u, last %u/%u)", len, c->body_bytes, r->body_bytes, c->last_size, r->last_size);
        copy_lists_free(r); g_copy_bytes -= malloc_size(r); free(r);
        if (!(atomic_fetch_add(&checked, 1) % 20000)) LOG("[flatten] TOTK_FLATTEN_FAST=2: %llu recordings identical", (unsigned long long)checked + 1);
    }
    return out + sizeof(copy_prefix);
}
static uint8_t *flatten_recording_ops(const uint8_t *p) {
    size_t n = sizeof(copy_prefix), cap = 4096; uint8_t *out = malloc(cap);
    int bulk_ok = 1; uint32_t last_size = 0; flat_lists fl = {0};
    if (!out) die("command copy allocation");
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.size < 8 || (h.size & 7)) die("corrupt recording at %p (op %u size %u)", (const void *)p, h.op, h.size);
        if (h.op == OP_JUMP) { memcpy(&p, p + 8, 8); continue; }
        uint32_t step = h.size; const uint8_t *record = p; uint8_t expanded[48];
        if (record_draw_expand(p, expanded)) { record = expanded; memcpy(&h, record, sizeof h); }
        flat_note(&fl, &h, record, n - sizeof(copy_prefix));
        if (h.op >= OP_COUNT_ || h.size > (64u << 20)) bulk_ok = 0;
        if (n == sizeof(copy_prefix)) { if (h.op != OP_BEGIN || h.size != 8) bulk_ok = 0; }
        else if (h.op == OP_BEGIN) bulk_ok = 0;
        else if (h.op != OP_END) last_size = h.size;
        if (n + h.size > cap) { while (n + h.size > cap) cap *= 2; out = realloc(out, cap); if (!out) die("command copy allocation"); }
        memcpy(out + n, record, h.size); n += h.size;
        if (h.op == OP_END) {
            uint8_t *trimmed = realloc(out, n); if (trimmed) out = trimmed;
            copy_prefix *c = (copy_prefix *)out; atomic_store_explicit(&c->used_at, 0, memory_order_relaxed); c->made_at = submits_now(); flat_store(c, &fl, n - sizeof(copy_prefix));
#ifdef GAME_BOTW
            atomic_store_explicit(&c->used, 0, memory_order_relaxed);
#endif
            size_t body = n >= sizeof(copy_prefix) + 16 ? n - sizeof(copy_prefix) - 16 : 0;
            c->body_bytes = bulk_ok && h.size == 8 && body <= UINT32_MAX ? (uint32_t)body : 0;
            c->last_size = c->body_bytes ? last_size : 0;
            atomic_store_explicit(&c->refs, 1, memory_order_relaxed);
            atomic_store_explicit(&c->magic, COPY_MAGIC, memory_order_release);
            g_copy_bytes += malloc_size(out); return out + sizeof(copy_prefix);
        }
        p += step;
    }
}
static uint64_t g_copy_drop_readd, g_copy_drop_token, g_copy_mark_faults;   /* why copies were released: their control memory was added again / their mark there is gone (of those: unmapped) */
static uint64_t g_copy_mark_late;   /* Breath of the Wild: handles called after their mark was found gone (botw_resolve_locked; the copy was kept) */
/* Intrusive doubly-linked list of copies detached from g_cbk (or private per-submit deferred-bind clones) that still have
   refs > 0 (held by an in-flight inline_recording, sync submit, x_thread, or QO item). Guarded by g_copy_mu.
   pin_decide walks this list (under g_copy_mu + g_pin_mu) so texture pins referenced by unflushed / in-flight recordings
   are never freed prematurely even after AddControlMemory removes them from g_cbk. */
static copy_prefix *g_detached_head;
static size_t g_ndetached;
static void detached_add_locked(copy_prefix *pf) {   /* g_copy_mu held */
    if (atomic_load_explicit(&pf->detached, memory_order_relaxed)) return;
    pf->det_prev = NULL;
    pf->det_next = g_detached_head;
    if (g_detached_head) g_detached_head->det_prev = pf;
    g_detached_head = pf;
    g_ndetached++;
    atomic_store_explicit(&pf->detached, 1, memory_order_release);
}
static void detached_del_locked(copy_prefix *pf) {   /* g_copy_mu held */
    if (!atomic_load_explicit(&pf->detached, memory_order_relaxed)) return;
    if (pf->det_prev) pf->det_prev->det_next = pf->det_next;
    else g_detached_head = pf->det_next;
    if (pf->det_next) pf->det_next->det_prev = pf->det_prev;
    pf->det_prev = pf->det_next = NULL;
    atomic_store_explicit(&pf->detached, 0, memory_order_relaxed);
    g_ndetached--;
}
static void copy_destroy_now(copy_prefix *pf) {
    copy_lists_free(pf);
    g_copy_bytes -= malloc_size(pf);
    free(pf);
}
static void copy_unref_locked(copy_prefix *pf) {   /* g_copy_mu held */
    if (!pf) return;
    if (atomic_fetch_sub_explicit(&pf->refs, 1, memory_order_acq_rel) != 1) return;
    if (atomic_load_explicit(&pf->detached, memory_order_relaxed)) detached_del_locked(pf);
    copy_destroy_now(pf);
}
static void copy_unref(copy_prefix *pf) {   /* g_copy_mu NOT held: only locks g_copy_mu when refs hits 0 and pf->detached is set */
    if (!pf) return;
    if (atomic_fetch_sub_explicit(&pf->refs, 1, memory_order_acq_rel) != 1) return;
    if (atomic_load_explicit(&pf->detached, memory_order_acquire)) {
        pthread_mutex_lock(&g_copy_mu);
        if (atomic_load_explicit(&pf->detached, memory_order_relaxed)) detached_del_locked(pf);
        pthread_mutex_unlock(&g_copy_mu);
    }
    copy_destroy_now(pf);
}
/* Clone a live recording copy for a submission that resolves deferred binds, so the shared live copy in g_cbk is never
   mutated in place across concurrent or back-to-back submissions. Linked into g_detached_live for pin_scan protection. */
static copy_prefix *copy_clone_for_submit(const copy_prefix *src) {
    size_t body_len = src->len;
    if (!body_len) {
        const uint8_t *p = (const uint8_t *)(src + 1);
        for (;;) {
            op_hdr hh; memcpy(&hh, p, sizeof hh);
            if (hh.size < 8 || (hh.size & 7)) die("corrupt recording at %p while cloning deferred bind copy", (const void *)p);
            body_len += hh.size;
            if (hh.op == OP_END) break;
            p += hh.size;
        }
    }
    size_t total = sizeof(copy_prefix) + body_len;
    uint8_t *out = malloc(total);
    if (!out) die("deferred bind command copy clone");
    copy_prefix *dst = (copy_prefix *)out;
    memset(dst, 0, sizeof *dst);
    dst->made_at = src->made_at;
    dst->body_bytes = src->body_bytes;
    dst->last_size = src->last_size;
#ifndef GAME_BOTW
    dst->hw_bytes = src->hw_bytes;
#endif
    dst->nubo = src->nubo;
    dst->ncall = src->ncall;
    dst->len = src->len;
    dst->has_deferred = src->has_deferred;
    dst->has_pins = src->has_pins;
    memcpy(out + sizeof(copy_prefix), src + 1, body_len);
    if (src->nubo) {
        uint64_t *ub = malloc((size_t)src->nubo * (2 * sizeof(uint64_t) + sizeof(uint32_t)));
        if (!ub) die("deferred bind clone uniform lists");
        uint32_t *ul = (uint32_t *)(ub + 2 * (size_t)src->nubo);
        memcpy(ub, src->ubo, (size_t)src->nubo * 2 * sizeof *ub);
        memcpy(ul, src->ubo_last, (size_t)src->nubo * sizeof *ul);
        dst->ubo = ub;
        dst->ubo_last = ul;
    }
    if (src->ncall) {
        dst->call = malloc((size_t)src->ncall * sizeof *dst->call);
        dst->call_off = malloc((size_t)src->ncall * sizeof *dst->call_off);
        if (!dst->call || !dst->call_off) die("deferred bind clone call lists");
        memcpy(dst->call, src->call, (size_t)src->ncall * sizeof *dst->call);
        memcpy(dst->call_off, src->call_off, (size_t)src->ncall * sizeof *dst->call_off);
    }
    atomic_store_explicit(&dst->detached, 0, memory_order_relaxed);
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    atomic_store_explicit(&dst->used, 1, memory_order_relaxed);
#endif
    atomic_store_explicit(&dst->refs, 1, memory_order_relaxed);
    atomic_store_explicit(&dst->magic, COPY_MAGIC, memory_order_release);
    g_copy_bytes += malloc_size(out);
    pthread_mutex_lock(&g_copy_mu);
    detached_add_locked(dst);
    pthread_mutex_unlock(&g_copy_mu);
    return dst;
}
/* g_copy_mu held: log provenance and abort when h is not in g_live_tab (releases g_copy_mu before die). */
static void copy_not_live_die_locked(NVNcommandHandle h, uint64_t now) {
    int logged = 0;
    for (unsigned i = 0; i < FREED_RING && i < g_nfreed; i++) if (g_freed[i].h == (uintptr_t)h) {
        LOG("【红】handle %#llx made at submit %llu was freed at submit %llu (%s, memory start %#lx, stale %llu, last use %llu); now submit %llu",
            (unsigned long long)h, (unsigned long long)g_freed[i].made_at, (unsigned long long)g_freed[i].freed_at,
            g_freed[i].by_token ? "by missing control-memory mark" : "by re-added control memory",
            (unsigned long)g_freed[i].lo, (unsigned long long)g_freed[i].stale_at, (unsigned long long)g_freed[i].used_at, (unsigned long long)now);
        logged = 1;
    }
    if (!logged) for (unsigned i = 0; i < FREED_TOKEN_RING && i < g_nfreed_token; i++) if (g_freed_token[i].h == (uintptr_t)h)
        LOG("【红】handle %#llx made at submit %llu was freed at submit %llu (by missing control-memory mark, memory start %#lx, stale %llu, last use %llu); now submit %llu",
            (unsigned long long)h, (unsigned long long)g_freed_token[i].made_at, (unsigned long long)g_freed_token[i].freed_at,
            (unsigned long)g_freed_token[i].lo, (unsigned long long)g_freed_token[i].stale_at, (unsigned long long)g_freed_token[i].used_at, (unsigned long long)now);
    pthread_mutex_unlock(&g_copy_mu);
    die("command handle %#llx is not a live recording (freed or never recorded)", (unsigned long long)h);
}
/* s->lock held: validate handle membership in shard s without dereferencing h first, update used_at/used,
   and optionally acquire a caller reference before unlocking s->lock. Returns 0 on failure. */
static int copy_validate_in_shard(live_shard *s, NVNcommandHandle h, uint64_t hh, uint64_t now, int add_ref) {
    if (!live_shard_has_locked(s, (const uint8_t *)(uintptr_t)h, hh)) return 0;
    copy_prefix *c = copy_of(h);
    if (atomic_load_explicit(&c->magic, memory_order_acquire) != COPY_MAGIC) return 0;
    if (atomic_load_explicit(&c->used_at, memory_order_relaxed) != now)
        atomic_store_explicit(&c->used_at, now, memory_order_relaxed);
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    if (!atomic_load_explicit(&c->used, memory_order_relaxed))
        atomic_store_explicit(&c->used, 1, memory_order_relaxed);
#endif
    if (add_ref) atomic_fetch_add_explicit(&c->refs, 1, memory_order_acq_rel);
    return 1;
}
/* Track handle use for diagnostics (probes); lifetime depends on control-memory reuse, never elapsed frames. */
static void copy_touch(NVNcommandHandle h, uint64_t now) {
    uint64_t hh = live_copy_hash((const uint8_t *)(uintptr_t)h);
    live_shard *s = &g_live_shards[live_copy_shard_idx(hh)];
#ifdef GAME_BOTW
    pthread_mutex_lock(&g_copy_mu);
    os_unfair_lock_lock(&s->lock);
    int ok = copy_validate_in_shard(s, h, hh, now, 0);
    os_unfair_lock_unlock(&s->lock);
    if (!ok) copy_not_live_die_locked(h, now);
    pthread_mutex_unlock(&g_copy_mu);
#else
    os_unfair_lock_lock(&s->lock);
    int ok = copy_validate_in_shard(s, h, hh, now, 0);
    os_unfair_lock_unlock(&s->lock);
    if (!ok) {
        pthread_mutex_lock(&g_copy_mu);
        copy_not_live_die_locked(h, now);
    }
#endif
}
#ifdef GAME_BOTW
/* g_copy_mu held: resolve a BotW control-memory position handle to its current live copy (or keep h if direct). */
static NVNcommandHandle botw_resolve_locked(NVNcommandHandle h) {
    copy_bucket *b = cbk_get((uintptr_t)h >> COPY_PAGE_SHIFT, 0);
    if (b) for (uint32_t i = 0; i < b->n; i++) if (b->v[i].ctl_lo == (uintptr_t)h) {
        cmd_copy *c = &b->v[i];
        if (c->stale_at) {   /* called after the sweep found its mark gone: the mark rule is wrong for this position; keep it for good */
            static uint64_t n; if (n++ < 16) LOG("【红】[cmd] handle %#llx was called %llu submits after its control-memory mark was found gone: its copy stays (no more reclaiming at this position)",
                                              (unsigned long long)(uintptr_t)h, (unsigned long long)(submits_now() - c->stale_at));
            g_copy_mark_late++; c->stale_at = 0; c->token = 0;
        }
        return (NVNcommandHandle)(uintptr_t)c->copy;
    }
    return h;
}
__attribute__((unused)) static NVNcommandHandle botw_handle_copy(NVNcommandHandle h) {
    pthread_mutex_lock(&g_copy_mu);
    NVNcommandHandle r = botw_resolve_locked(h);
    pthread_mutex_unlock(&g_copy_mu);
    return r;
}
#endif
/* Validate h and acquire one caller reference (released via copy_unref(copy_of(ret))).
   On !GAME_BOTW, acquires ONLY the target handle's shard lock (zero g_copy_mu on the hot path). */
static NVNcommandHandle copy_acquire(NVNcommandHandle h, uint64_t now) {
#ifdef GAME_BOTW
    pthread_mutex_lock(&g_copy_mu);
    h = botw_resolve_locked(h);
    uint64_t hh = live_copy_hash((const uint8_t *)(uintptr_t)h);
    live_shard *s = &g_live_shards[live_copy_shard_idx(hh)];
    os_unfair_lock_lock(&s->lock);
    int ok = copy_validate_in_shard(s, h, hh, now, 1);
    os_unfair_lock_unlock(&s->lock);
    if (!ok) copy_not_live_die_locked(h, now);
    pthread_mutex_unlock(&g_copy_mu);
#else
    uint64_t hh = live_copy_hash((const uint8_t *)(uintptr_t)h);
    live_shard *s = &g_live_shards[live_copy_shard_idx(hh)];
    os_unfair_lock_lock(&s->lock);
    int ok = copy_validate_in_shard(s, h, hh, now, 1);
    os_unfair_lock_unlock(&s->lock);
    if (!ok) {
        pthread_mutex_lock(&g_copy_mu);
        copy_not_live_die_locked(h, now);
    }
#endif
    return h;
}
static void copy_release_batch(const NVNcommandHandle *h, int n) {
    for (int i = 0; i < n; i++) copy_unref(copy_of(h[i]));
}
/* Validate and acquire one caller reference for every handle in a submission.
   On !GAME_BOTW, each handle takes ONLY its own shard lock (zero g_copy_mu on the hot path). */
static void copy_acquire_batch(const NVNcommandHandle *in, NVNcommandHandle *out, int n, uint64_t now) {
#ifdef GAME_BOTW
    pthread_mutex_lock(&g_copy_mu);
    for (int i = 0; i < n; i++) {
        NVNcommandHandle cur = botw_resolve_locked(in[i]);
        uint64_t hh = live_copy_hash((const uint8_t *)(uintptr_t)cur);
        live_shard *s = &g_live_shards[live_copy_shard_idx(hh)];
        os_unfair_lock_lock(&s->lock);
        int ok = copy_validate_in_shard(s, cur, hh, now, 1);
        os_unfair_lock_unlock(&s->lock);
        if (!ok) {
            for (int k = 0; k < i; k++) copy_unref_locked(copy_of(out[k]));
            copy_not_live_die_locked(cur, now);
        }
        out[i] = cur;
    }
    pthread_mutex_unlock(&g_copy_mu);
#else
    for (int i = 0; i < n; i++) {
        NVNcommandHandle cur = in[i];
        uint64_t hh = live_copy_hash((const uint8_t *)(uintptr_t)cur);
        live_shard *s = &g_live_shards[live_copy_shard_idx(hh)];
        os_unfair_lock_lock(&s->lock);
        int ok = copy_validate_in_shard(s, cur, hh, now, 1);
        os_unfair_lock_unlock(&s->lock);
        if (!ok) {
            for (int k = 0; k < i; k++) copy_unref(copy_of(out[k]));
            pthread_mutex_lock(&g_copy_mu);
            copy_not_live_die_locked(cur, now);
        }
        out[i] = cur;
    }
#endif
}

/* Per-copy reference counting guarantees every in-flight inline_recording, synchronous submit, translation-thread job,
   and guest-queue-order item holds its own reference on each copy it uses until that specific operation finishes.
   copy_drop revokes future lookup from g_live_tab and drops the table's reference: if no caller holds a ref it frees
   immediately; otherwise the copy stays on g_detached_live (keeping its texture pins marked in pin_scan) until its last
   in-flight holder releases its ref, without any cross-queue global watermark or g_retired starvation. */
static int async_replay(void);
static int qo_replay_async(void);
static int qo_on(void);
static void copy_drop(copy_bucket *b, uint32_t i, int by_token) {   /* g_copy_mu held: release copy i of bucket b */
    cmd_copy *c = &b->v[i];
    uint64_t now = submits_now();
    c->stale_at = now + 1;
    copy_prefix *pf = (copy_prefix *)(c->copy - sizeof(copy_prefix));
    if (cmdlog_env()) LOG("[cmd] free copy=%p%s", (void *)c->copy, by_token ? " (its mark in the control memory is gone)" : "");
    freed_rec rec = {(uintptr_t)c->copy, now, c->stale_at, atomic_load_explicit(&pf->used_at, memory_order_relaxed), pf->made_at, c->ctl_lo, (uint8_t)(by_token != 0)};
    g_freed[g_nfreed++ % FREED_RING] = rec;
    if (by_token) g_freed_token[g_nfreed_token++ % FREED_TOKEN_RING] = rec;
    live_copy_del(c->copy);
    atomic_store_explicit(&pf->magic, 0, memory_order_release);
    if (atomic_load_explicit(&pf->refs, memory_order_acquire) == 1) {
        atomic_store_explicit(&pf->refs, 0, memory_order_relaxed);
        copy_destroy_now(pf);
    } else {
        detached_add_locked(pf);
        copy_unref_locked(pf);
    }
    b->v[i] = b->v[--b->n]; g_ncopies--;
    if (by_token) g_copy_drop_token++; else g_copy_drop_readd++;
    if (!b->n && !b->empty) { b->empty = 1; g_cbk_empty++; }
}
static void release_bucket_range_locked(copy_bucket *b, uintptr_t lo, uintptr_t hi) {   /* g_copy_mu held */
    for (uint32_t i = 0; i < b->n;) {
        cmd_copy *c = &b->v[i];
        if (!(c->ctl_lo < hi && lo < c->ctl_hi)) { i++; continue; }
#ifdef GAME_BOTW
        /* Breath of the Wild (NVN 53): a recording the game has not used yet stays when control memory is re-added
           (boot37 / boot38). Once used (called or submitted), re-adding control memory retires it immediately. */
        if (!atomic_load_explicit(&((const copy_prefix *)(c->copy - sizeof(copy_prefix)))->used, memory_order_relaxed)) { i++; continue; }
#elif defined(GAME_BOTW2)
        /* Breath of the Wild Switch 2 Edition (NVN2): preserve ONLY boot-time (made_at == 0) unused copies across
           AddControlMemory so submit-0 boot handles survive until first call at world entry, while post-boot
           (made_at > 0) and already-used copies retire immediately so live copy count stays strictly bounded. */
        {
            const copy_prefix *pf_ = (const copy_prefix *)(c->copy - sizeof(copy_prefix));
            if (pf_->made_at == 0 && !atomic_load_explicit(&pf_->used, memory_order_relaxed)) { i++; continue; }
        }
#endif
        copy_drop(b, i, 0);
    }
}
static void release_copies(uintptr_t lo, uintptr_t hi) {
    if (hi <= lo) return;
    pthread_mutex_lock(&g_copy_mu);
    if (g_cbk_cap) {
        /* A 16-byte copy_token mark placed in the last 15 bytes of a 4 KiB page straddles into the next page;
           include the preceding page bucket when lo lies within 16 bytes of a page start. */
        uintptr_t pg0 = lo >> COPY_PAGE_SHIFT;
        if (pg0 > 0 && (lo & ((1u << COPY_PAGE_SHIFT) - 1)) < 16) pg0--;
        uintptr_t pg1 = (hi - 1) >> COPY_PAGE_SHIFT;
        uintptr_t span = pg1 - pg0 + 1;
        if (span > g_cbk_cap) {
            for (size_t k = 0; k < g_cbk_cap; k++) {
                copy_bucket *b = &g_cbk[k];
                if (!b->used || b->empty || b->page < pg0 || b->page > pg1) continue;
                release_bucket_range_locked(b, lo, hi);
            }
        } else {
            for (uintptr_t pg = pg0; pg <= pg1; pg++) {
                copy_bucket *b = cbk_get(pg, 0); if (!b) continue;
                release_bucket_range_locked(b, lo, hi);
            }
        }
    }
    pthread_mutex_unlock(&g_copy_mu);
}
/* TOTK (2026-10-17): a recording copy also goes when the game reuses its control memory for something else. The original
   driver's handle is the address of a descriptor it writes into the recorder's control memory (sdk+0x444530), so a game
   that overwrites or unmaps that memory has no valid handle left. EndRecording writes a mark (this magic and the copy's
   address) into the 64 bytes of control memory it reports as used; the sweep's walk (pin_scan) releases a copy whose mark
   is gone. Without it, copies were released only when the same control memory was added again, and a game that frees
   a command buffer's control memory to its heap (teleporting between towns: new areas, new command buffers) left every
   copy recorded there behind: 88,000 -> 483,000 live copies (29 -> 146 MiB) in a 27-minute session (analysis/long19),
   and the sweep walks them all. TOTK_COPY_TOKEN=0: no marks (the old behaviour). */
#define COPY_TOKEN_MAGIC 0x4e454b4f54594d43ull
__attribute__((weak)) __thread sigjmp_buf *runtime_fault_guard;   // runtime/loader.c (strong): weak TLS fallback keeps offline auto-stubbed probes valid
static int async_replay(void);   /* below: TOTK_ASYNC_REPLAY */
/* With the translation thread (TOTK_ASYNC_REPLAY=1) the game may reuse a submitted command buffer's control memory as soon
   as the submit call returns, before the queued replay used the copy. Marks are used there too: a copy whose mark is gone
   is released through copy_free, which keeps its memory until every submission pushed before the release has been
   replayed (g_retired). They were off in that mode until 2026-11-03, from before copy_free waited for the replay: Pokemon
   Pokopia (translation thread on, control memory never added again) kept every recording, 100,000 live copies (2 GiB) in
   four minutes, and the sweep's walk over them (pin_scan) stopped the replay for 0.4-0.6 s every 1.5 s. */
static int copy_token_on(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { const char *e = getenv("TOTK_COPY_TOKEN"); r = !(e && !strcmp(e, "0"));
    int exp = -1; if (atomic_compare_exchange_strong(&v, &exp, r) && !r) LOG("[cmd] 录制副本记号：关（TOTK_COPY_TOKEN=0）：副本只在控制内存被重新加入时释放"); r = atomic_load_explicit(&v, memory_order_relaxed); } return r; }
static void copy_token_write(uintptr_t at, const uint8_t *copy) { uint64_t v[2] = {COPY_TOKEN_MAGIC, (uint64_t)(uintptr_t)copy}; memcpy((void *)at, v, sizeof v); }
/* Guarded 16-byte mark write under g_copy_mu: noinline + compiler memory barriers ensure -O2 cannot eliminate
   or reorder runtime_fault_guard around the store, and sigsetjmp(jb, 1) restores the signal mask on fault. */
static __attribute__((noinline)) int copy_token_write_guarded(uintptr_t at, const uint8_t *copy) {
    sigjmp_buf jb;
    sigjmp_buf *volatile prev_guard = runtime_fault_guard;
    if (sigsetjmp(jb, 1)) {
        runtime_fault_guard = prev_guard;
        return 0;
    }
    runtime_fault_guard = &jb;
    __asm__ volatile("" ::: "memory");
    copy_token_write(at, copy);
    __asm__ volatile("" ::: "memory");
    runtime_fault_guard = prev_guard;
    return 1;
}
static int copy_token_negative(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); r = e && atoi(e) == 22; atomic_store_explicit(&v, r, memory_order_relaxed); } return r; }   /* probe negative 22: marks never checked */
/* Reading a mark (pin_scan): the fault guard is armed only around the 16-byte read; the jump buffer is set once per walked
   slice with the signal mask saved (sigsetjmp(…, 1)) -- the crash handler runs with SIGSEGV / SIGBUS blocked, and a jump out
   of it that does not restore the mask leaves them blocked for good: the thread's next fault (a dirty-page write) then
   faults forever at 100 % CPU (2026-10-17 analysis/long20, first version with sigsetjmp(…, 0) per read: hung while loading). */
static sigjmp_buf *g_mark_jb;   /* only the replay thread walks copies (g_copy_mu held) */
static int copy_token_intact(const cmd_copy *c) {
    if (copy_token_negative()) return 1;
    uint64_t v[2];
    sigjmp_buf *prev_guard = runtime_fault_guard;
    runtime_fault_guard = g_mark_jb;
    __asm__ volatile("" ::: "memory");
    memcpy(v, (const void *)c->ctl_lo, sizeof v);
    __asm__ volatile("" ::: "memory");
    runtime_fault_guard = prev_guard;
    return v[0] == COPY_TOKEN_MAGIC && v[1] == (uint64_t)(uintptr_t)c->copy;
}
/* Drop the buckets whose copies are all gone (g_copy_mu held, between sweep windows: the walk keeps bucket positions). */
static void cbk_compact(void) {
    if (g_cbk_empty < 4096 || g_cbk_empty * 2 < g_cbk_used) return;
    size_t oc = g_cbk_cap, live = g_cbk_used - g_cbk_empty, cap = 1024; copy_bucket *ob = g_cbk;
    while (cap < live * 2 + 2) cap *= 2;
    g_cbk = calloc(cap, sizeof *g_cbk); if (!g_cbk) die("command copy index"); g_cbk_cap = cap;
    for (size_t i = 0; i < oc; i++) if (ob[i].used) {
        if (ob[i].empty) { free(ob[i].v); continue; }
        size_t k = cbk_slot(ob[i].page); while (g_cbk[k].used) k = (k + 1) & (g_cbk_cap - 1); g_cbk[k] = ob[i];
    }
    free(ob); g_cbk_used = live; g_cbk_empty = 0; g_cbk_compactions++;
}
#ifndef GAME_BOTW
/* A recording takes 64 bytes of its command buffer's control memory (the handle's descriptor and its mark). When they are
   not left, NVN's driver calls the command buffer's memory callback (NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_CONTROL_MEMORY)
   and the game adds control memory there, often the same memory again (a ring): re-adding it releases the copies recorded
   in it (release_copies), as the handles there are gone on hardware too. The callback was never called before 2026-11-03:
   Pokemon Pokopia gives each command buffer its control memory once and refills it only from its callback (main+0x1144990),
   so its recordings went past the memory after about 1,900 frames, carried no mark, and none was ever released: 100,000
   live copies (2 GiB) in four minutes and a sweep over them that stopped the replay for half a second every 1.5 s. */
static _Atomic uint64_t g_ctl_refills, g_ctl_refill_short;
static void ctl_ensure(NVNcommandBuffer *c, cmd_t *o) {
    if (!o->ctl || (o->ctl_used <= o->ctl_size && o->ctl_size - o->ctl_used >= 64) || !o->cb || o->ctl_cb_off) return;
    o->cb(c, NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_CONTROL_MEMORY, 64, o->cb_data);   /* game code: it adds control memory (nvnCommandBufferAddControlMemory) */
    uint64_t refills = atomic_fetch_add_explicit(&g_ctl_refills, 1, memory_order_relaxed) + 1;
    if ((o->ctl_used > o->ctl_size || o->ctl_size - o->ctl_used < 64) && !atomic_fetch_add_explicit(&g_ctl_refill_short, 1, memory_order_relaxed))
        LOG("【红】控制内存回调之后仍然不够（cb=%p，%#zx 已用 / %#zx）：这次录制不写记号，副本只能等控制内存被重新加入时释放", (void *)c, o->ctl_used, o->ctl_size);
    if (ctl_log_left()) LOG("[ctl] F%llu cb=%p out of control memory: memory callback called (%llu so far), now %p %#zx used of %#zx", (unsigned long long)__atomic_load_n(&g_frame_pub, __ATOMIC_ACQUIRE), (void *)c,
                            (unsigned long long)refills, o->ctl, o->ctl_used, o->ctl_size);
}
#endif
NVN(nvnCommandBufferEndRecording, NVNcommandHandle, NVNcommandBuffer *c) {
    if (runtime_frametrace_event) runtime_frametrace_event(11);
    cmd_t *o = CB(c);
    size_t hw_before = o->hw_used; uint8_t *p = cmd_alloc(o, 8); put_hdr(p, OP_END, 8); o->hw_used -= 8;
    o->recording = 0;
    if (reclog_limit() && (int)t_rec_n < reclog_limit()) { char line[1024]; size_t n = 0; t_rec_n++;
        for (unsigned i = 1; i < OP_COUNT_ && n < sizeof line - 24; i++) if (t_rec_hist[i]) n += snprintf(line + n, sizeof line - n, " op%u×%u", i, t_rec_hist[i]);
        LOG("[rec] #%u cb=%p ours=%zu hw=%zu%s", t_rec_n, (void *)c, o->cmd_used - o->rec_start - 16, hw_before - o->hw_start, line); }
    uint8_t *copy = flatten_recording(o->seg);
#ifndef GAME_BOTW
    copy_of((NVNcommandHandle)(uintptr_t)copy)->hw_bytes = (uint32_t)(hw_before - o->hw_start);   /* what CopyCommands of it adds (inline_recording) */
#endif
    if (call_stats_on()) call_stats_end(c, copy);
    /* Finalizing the recorder does not retire its handle; only reusing the backing control region does. */
    int has_room = o->ctl != NULL && o->ctl_used <= o->ctl_size && o->ctl_size - o->ctl_used >= 64;
#ifdef GAME_BOTW
    /* NVN 53 (Breath of the Wild, botw.md): the handle is the recording's position in the command buffer's control memory,
       as the original driver returns a descriptor address there. The game records into the same control memory position
       frame after frame and keeps calling the handle value it got once: it means "what was last recorded here". So the
       handle returned is that position (a guest address), the copy is found by it at every call (botw_resolve_locked), and a
       new recording at the same position replaces the old copy. Re-adding control or command memory releases nothing:
       2026-10-19 runs with either rule died calling a handle whose memory had been added again (boot33, boot35-40). */
    uintptr_t lo = has_room && (uintptr_t)o->ctl <= UINTPTR_MAX - o->ctl_used ? (uintptr_t)o->ctl + o->ctl_used : 0;
    /* The mark goes at the position too (copy_token_write), as the original driver writes its descriptor there: once the
       game reuses that control memory for something else or gives it back to its heap, the handle is gone on hardware as
       well, and the sweep releases the copy after a grace window (botw_mark_gone_keep). Without it every position the
       game stopped recording at kept its copy for the whole session (#1117, 1.9.0: 352,000 live copies and 256,000
       finalised textures kept for them after 44 minutes). */
    int token = lo != 0 && lo <= UINTPTR_MAX - 16 && copy_token_on();
    uintptr_t hi = lo ? (token ? lo + 16 : (lo < UINTPTR_MAX ? lo + 1 : UINTPTR_MAX)) : 0;
#else
    ctl_ensure(c, o);
    has_room = o->ctl != NULL && o->ctl_used <= o->ctl_size && o->ctl_size - o->ctl_used >= 64;
    int in_ctl = o->ctl != NULL && o->ctl_used < o->ctl_size;
    size_t ctl_off = in_ctl ? o->ctl_used : 0;
    uintptr_t lo = o->ctl && (uintptr_t)o->ctl <= UINTPTR_MAX - ctl_off ? (uintptr_t)o->ctl + ctl_off : 0;
    int token = has_room && lo != 0 && lo <= UINTPTR_MAX - 16 && copy_token_on();   /* only inside the control memory the game gave */
    /* Track the full 16-byte mark span [lo, lo+16) so adjacent 8-byte-aligned AddControlMemory cleanly retires it. */
    uintptr_t hi = token ? lo + 16 : (lo ? (lo < UINTPTR_MAX ? lo + 1 : UINTPTR_MAX) : 0);
#endif
    if (o->ctl && !has_room && o->ctl_used <= o->ctl_size && ctl_log_left())
        LOG("[ctl] F%llu cb=%p recording past its control memory %p (%#zx used of %#zx), memory callback %s", (unsigned long long)__atomic_load_n(&g_frame_pub, __ATOMIC_ACQUIRE), (void *)o, o->ctl, o->ctl_used, o->ctl_size, o->cb ? "set" : "none");
    o->ctl_used = o->ctl_used <= SIZE_MAX - 64 ? o->ctl_used + 64 : SIZE_MAX;
    pthread_mutex_lock(&g_copy_mu);
    if (token && !copy_token_write_guarded(lo, copy)) {
        pthread_mutex_unlock(&g_copy_mu);
        copy_destroy_now(copy_of((NVNcommandHandle)(uintptr_t)copy));
        die("control memory %#lx is not writable while writing recording mark", (unsigned long)lo);
    }
#if defined(GAME_BOTW2) && !defined(GAME_BOTW)
    /* Retire any prior copy whose slot is overwritten by this recording, EXCEPT unused submit-0 boot handles
       (made_at == 0 && !used):
       - when token is set, copy_token_write_guarded just overwrote [lo, hi): for any overlapping [ctl_lo, ctl_hi)
         copy (including page-straddling marks) regardless of ec->token, if epf_->made_at == 0 && !used clear
         ec->token = 0 (so pin_scan does not drop it for the overwritten mark before its first call at world entry)
         and preserve it, otherwise copy_drop(ob, i, 0);
       - when !token && in_ctl, for any prior copy at the same slot ob->v[i].ctl_lo == lo, preserve if
         epf_->made_at == 0 && !used, otherwise copy_drop(ob, i, 0). */
    if (lo && g_cbk_cap) {
        if (token) {
            uintptr_t pg0 = lo >> COPY_PAGE_SHIFT;
            if (pg0 > 0 && (lo & ((1u << COPY_PAGE_SHIFT) - 1)) < 16) pg0--;
            uintptr_t pg1 = (hi - 1) >> COPY_PAGE_SHIFT;
            for (uintptr_t pg = pg0; pg <= pg1; pg++) {
                copy_bucket *ob = cbk_get(pg, 0);
                if (!ob) continue;
                for (uint32_t i = 0; i < ob->n;) {
                    cmd_copy *ec = &ob->v[i];
                    if (ec->ctl_lo < hi && lo < ec->ctl_hi) {
                        const copy_prefix *epf_ = (const copy_prefix *)(ec->copy - sizeof(copy_prefix));
                        if (epf_->made_at == 0 && !atomic_load_explicit(&epf_->used, memory_order_relaxed)) {
                            ec->token = 0;
                            i++;
                        } else {
                            copy_drop(ob, i, 0);
                        }
                    } else {
                        i++;
                    }
                }
            }
        } else if (in_ctl) {
            copy_bucket *ob = cbk_get(lo >> COPY_PAGE_SHIFT, 0);
            if (ob) {
                for (uint32_t i = 0; i < ob->n;) {
                    cmd_copy *ec = &ob->v[i];
                    if (ec->ctl_lo == lo) {
                        const copy_prefix *epf_ = (const copy_prefix *)(ec->copy - sizeof(copy_prefix));
                        if (epf_->made_at == 0 && !atomic_load_explicit(&epf_->used, memory_order_relaxed)) {
                            i++;
                        } else {
                            copy_drop(ob, i, 0);
                        }
                    } else {
                        i++;
                    }
                }
            }
        }
    }
#endif
    { copy_bucket *b = cbk_get(lo >> COPY_PAGE_SHIFT, 1);
#ifdef GAME_BOTW
      if (lo) for (uint32_t i = 0; i < b->n; i++) if (b->v[i].ctl_lo == lo) { copy_drop(b, i, 0); break; }   /* re-recorded at this position */
#endif
      if (b->empty) { b->empty = 0; g_cbk_empty--; }
      if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 8; b->v = realloc(b->v, b->cap * sizeof *b->v); if (!b->v) die("command copy table"); }
      b->v[b->n++] = (cmd_copy){lo, hi, copy, 0, (uint32_t)token}; live_copy_add(copy); g_ncopies++; }
    { static uint64_t made; if (++made % 20000 == 0)
        LOG("[cmd] recording copies: %llu made, %zu live, %.1f MiB, submit %llu; released %llu at a re-added control memory, %llu whose mark there was gone (%llu unmapped, %llu called after it was gone and kept); index %zu buckets (%zu empty) of %zu, compacted %llu times",
            (unsigned long long)made, g_ncopies, g_copy_bytes / 1048576.0, (unsigned long long)submits_now(), (unsigned long long)g_copy_drop_readd, (unsigned long long)g_copy_drop_token, (unsigned long long)g_copy_mark_faults,
            (unsigned long long)g_copy_mark_late, g_cbk_used, g_cbk_empty, g_cbk_cap, (unsigned long long)g_cbk_compactions); }
    pthread_mutex_unlock(&g_copy_mu);
    if (o->has_rec_pins) { rec_pins_end(o); o->has_rec_pins = 0; }
    if (cmdlog_env()) LOG("[cmd] EndRecording cb=%p recorded=%p copy=%p ctl=%p", (void *)c, (void *)o->seg, (void *)copy, o->ctl);
    if (totk_life_on() && totk_life_cb_take(c)) { totk_life_log("end cb=%p handle=%p", (void *)c, (void *)copy); totk_life_handle_add((uint64_t)(uintptr_t)copy); }
    if (chainlog_env()) { static _Atomic int n; if (atomic_fetch_add_explicit(&n, 1, memory_order_relaxed) < 200) guest_chain("EndRecording"); }
#ifdef GAME_BOTW
    if (lo) return (NVNcommandHandle)lo;
    { static _Atomic uint64_t n; if (atomic_fetch_add_explicit(&n, 1, memory_order_relaxed) < 4) LOG("[cmd] recording without room in its control memory: the handle is the copy itself (kept)"); }
#endif
    return (NVNcommandHandle)copy;
}
NVN(nvnCommandBufferIsRecording, NVNboolean, const NVNcommandBuffer *c) { return ((const cmd_t *)c)->recording != 0; }
// TOTK: the referenced recording is copied into the caller at this point (it is complete and valid now). The game
// recycles command memory in small steps, so a handle may be gone by the time the caller is submitted; inlining
// keeps the caller self-contained. Copying at the call position is the observable behaviour of both entry points.
/* TOTK_CALL_STATS=1: how much of a frame comes from called command lists and how much of that repeats unchanged
   (same handle, same bytes as the previous frame): the measure of what caching translated lists could save. Printed
   every 300 frames by nvnQueuePresentTexture. */
static uint64_t g_frame;   // defined with the frame bookkeeping below
typedef struct { uint64_t handle, hash, frame; } call_seen;
#define CALL_SEEN 8192
static pthread_mutex_t g_call_stats_mu = PTHREAD_MUTEX_INITIALIZER;
static call_seen g_call_seen[CALL_SEEN];
static uint64_t g_cs_calls, g_cs_draws, g_cs_same_calls, g_cs_same_draws, g_cs_bytes, g_cs_same_bytes;
static int call_stats_on(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { r = getenv("TOTK_CALL_STATS") != NULL; atomic_store_explicit(&v, r, memory_order_relaxed); } return r; }
// Nested lists are inlined into their caller, so a draw would be counted at every level: each finished list keeps its
// own draws only (total minus what was inlined into it while recording), in host-side direct-mapped tables.
#define CS_TAB 16384
static struct { const void *cb; uint64_t inl; } g_cs_inl[CS_TAB];
static struct { uint64_t handle, own; } g_cs_own[CS_TAB];
static uint64_t list_draws(const uint8_t *q) { uint64_t d = 0; for (;;) { op_hdr x; memcpy(&x, q, sizeof x); if (x.op == OP_END || x.size < 8) break; if (x.op == OP_DRAW || x.op == OP_DRAW_IDX) d++; q += x.size; } return d; }
static void call_stats_end(const void *cb, const uint8_t *copy) {
    uint64_t all = list_draws(copy);
    pthread_mutex_lock(&g_call_stats_mu);
    unsigned i = (unsigned)(((uintptr_t)cb >> 4) % CS_TAB); uint64_t inl = g_cs_inl[i].cb == cb ? g_cs_inl[i].inl : 0; g_cs_inl[i].cb = NULL; g_cs_inl[i].inl = 0;
    unsigned j = (unsigned)(((uintptr_t)copy >> 4) % CS_TAB);
    g_cs_own[j].handle = (uint64_t)(uintptr_t)copy; g_cs_own[j].own = all > inl ? all - inl : 0;
    pthread_mutex_unlock(&g_call_stats_mu);
}
static void call_stats_note(const void *cb, uint64_t hd, const uint8_t *p) {
    uint64_t h = 1469598103934665603ull, draws = 0, alld = 0, bytes = 0;
    for (const uint8_t *q = p;;) { op_hdr x; memcpy(&x, q, sizeof x); if (x.op == OP_END || x.size < 8) break;
        if (x.op == OP_DRAW || x.op == OP_DRAW_IDX) alld++;
        for (uint32_t i = 0; i < x.size; i += 8) { uint64_t w; memcpy(&w, q + i, 8); h = (h ^ w) * 1099511628211ull; }
        bytes += x.size; q += x.size; }
    uint64_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_call_stats_mu);
    { unsigned j = (unsigned)((hd >> 4) % CS_TAB); draws = g_cs_own[j].handle == hd ? g_cs_own[j].own : alld; }
    { unsigned i = (unsigned)(((uintptr_t)cb >> 4) % CS_TAB); if (g_cs_inl[i].cb != cb) { g_cs_inl[i].cb = cb; g_cs_inl[i].inl = 0; } g_cs_inl[i].inl += alld; }
    call_seen *e = &g_call_seen[(hd >> 4) % CALL_SEEN];
    int same = e->handle == hd && e->hash == h && e->frame + 1 >= frame;
    g_cs_calls++; g_cs_draws += draws; g_cs_bytes += bytes;
    if (same) { g_cs_same_calls++; g_cs_same_draws += draws; g_cs_same_bytes += bytes; }
    *e = (call_seen){hd, h, frame};
    pthread_mutex_unlock(&g_call_stats_mu);
}
static _Atomic int g_inline_bulk_on = -1;
static int g_inline_bulk_negative;
static int inline_bulk_on(void) {
    int v = atomic_load_explicit(&g_inline_bulk_on, memory_order_relaxed);
    if (v < 0) {
        const char *e = getenv("TOTK_INLINE_BULK"); int expected = -1;
        /* Default on since 2026-10-21 (TOTK) and 2026-10-27 (Breath of the Wild 1.6.0, Hebra, same-run flag A/B: frame
           9.09 / 9.14 -> 8.96 / 8.98 ms and 9.30 / 9.36 -> 9.08 / 9.10 ms; the record-by-record copy was 9% of its main
           thread). TOTK_INLINE_BULK=0 off. */
        atomic_compare_exchange_strong(&g_inline_bulk_on, &expected, e ? strcmp(e, "0") != 0 : 1);
        v = atomic_load_explicit(&g_inline_bulk_on, memory_order_relaxed);
    }
    return v;
}
void dm_nvn_inline_bulk_set(int v) {
    atomic_store_explicit(&g_inline_bulk_on, v != 0, memory_order_relaxed);
    LOG("[flag] inline_bulk = %d", v != 0);
}
/* The command memory a call or copy of a recording takes, as nvnCommandBufferGetCommandMemoryUsed reports it: the game
   measures it. Tears of the Kingdom records small command sets at start (main+0x219a770: AddCommandMemory of its own
   buffer, BeginRecording, ..., GetCommandMemoryUsed at main+0x8dd9e8) and lays every renderer's GPU memory out from those
   sizes (main+0x7189a0 -> +0xb10 -> main+0x710ff4 +0x40c -> the memory pool request at main+0x9ede94). The bodies were
   copied in at our record size; the original driver (Ryujinx, 1.0.0, NVN 55) reports 40 bytes where we reported 88 for
   two uniform buffer binds (2 x 20) and one CallCommands: a call adds nothing to command memory (the driver puts it in
   control memory) and a copy adds the copied commands' hardware size. With our sizes every request was larger by 48
   bytes per inlined recording; the AreaMergeTarRenderer's 4,152-byte pool went past 4 KiB to 8 KiB and its private
   32 KiB heap ran out near Zora's Domain (#1742: main+0x855560 writes through a NULL allocation). Breath of the Wild is
   not measured and keeps the old accounting. The Switch 2's driver counts the same way: measured 2026-12-16 inside the
   sdk of Breath of the Wild's Nintendo Switch 2 Edition (nvn2_driver_sizes.h), a call of a 48-byte recording adds 0
   bytes of command memory, a copy 48. */
static void inline_recording_body(NVNcommandBuffer *c, NVNcommandHandle hd);
static void inline_recording(NVNcommandBuffer *c, NVNcommandHandle hd, int call) {
    if (!hd) die("CallCommands/CopyCommands with a null handle");
    hd = copy_acquire(hd, submits_now());
    NVN_COPY_HOOK_AFTER_INLINE_ACQUIRE(hd);
    if (copy_of(hd)->has_pins) rec_pins_add_ops(CB(c), (const uint8_t *)(uintptr_t)hd);
#ifdef GAME_BOTW
    (void)call; inline_recording_body(c, hd);
#else
    cmd_t *o = CB(c); size_t hw0 = o->hw_used;
    inline_recording_body(c, hd);
    o->hw_used = hw0 + (call ? 0 : copy_of(hd)->hw_bytes);
#endif
    copy_unref(copy_of(hd));
}
static void inline_recording_body(NVNcommandBuffer *c, NVNcommandHandle hd) {
    const uint8_t *p = (const uint8_t *)(uintptr_t)hd;
    if (call_stats_on()) call_stats_note(c, hd, p);
    /* EndRecording already flattened and checked this contiguous body. Copy
       its bytes now, at exactly the original call position. Deferred bindings
       remain deferred; source handle retirement cannot affect the caller.
       CMDSTAT retains the record-by-record path and its exact counters. */
    const copy_prefix *meta = copy_of(hd);
    if (inline_bulk_on() && !cs_on() && meta->body_bytes && meta->last_size) {
        cmd_t *o = CB(c);
        uint8_t *dst = cmd_alloc(o, meta->body_bytes);
        memcpy(dst, p + 8, meta->body_bytes);
        o->last_rec = meta->last_size;
        if (g_inline_bulk_negative) dst[8] ^= 1;
        return;
    }
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.size < 8 || (h.size & 7) || h.size > (64u << 20) || h.op >= OP_COUNT_) die("corrupt recording in called handle %#llx (op %u size %u)", (unsigned long long)hd, h.op, h.size);
        if (h.op == OP_END) return;
        if (h.op != OP_BEGIN) { uint8_t *d = cmd_alloc(CB(c), h.size); memcpy(d, p, h.size); }
        p += h.size;
    }
}
static void life_call(NVNcommandBuffer *c, int n, const NVNcommandHandle *h, const char *what) {   // DM_NVN_LIFELOG
    if (totk_life_on()) for (int i = 0; i < n; i++) if (totk_life_handle_has(h[i])) { totk_life_log("%s cb=%p handle=%#llx", what, (void *)c, (unsigned long long)h[i]); totk_life_cb_mark(c); }
}
NVN(nvnCommandBufferCopyCommands, void, NVNcommandBuffer *c, int n, const NVNcommandHandle *h) {
    life_call(c, n, h, "copy");
    for (int i = 0; i < n; i++) inline_recording(c, h[i], 0);
}
NVN(nvnCommandBufferCallCommands, void, NVNcommandBuffer *c, int n, const NVNcommandHandle *h) {
    if (cmdlog_env()) for (int i = 0; i < n; i++) LOG("[cmd] CallCommands cb=%p handle=%#llx", (void *)c, (unsigned long long)h[i]);
    life_call(c, n, h, "call");
    for (int i = 0; i < n; i++) inline_recording(c, h[i], 1);
}
NVN(nvnCommandBufferSignalEvent, void, NVNcommandBuffer *c, const NVNevent *e, NVNeventSignalMode m, NVNeventSignalLocation loc, int flags, uint32_t v) {
    (void)loc; (void)flags;
    uint8_t *p = cmd_alloc(CB(c), 24); put_hdr(p, OP_SIGNAL_EVENT, 24);
    const ev_t *ev = (const ev_t *)e; volatile uint32_t *val = ev->val; uint32_t mm = m;
    memcpy(p + 8, &val, 8); memcpy(p + 16, &mm, 4); memcpy(p + 20, &v, 4);
}
/* Recorded (2026-11-08): another guest queue's SignalEvent must run first. The replay counts waits whose event value is
   not yet reached when it meets them (nvn_mtl.m qwait_*): with every queue replayed in submit order on one Metal queue, a
   consumer submitted before its producer would read the previous frame's data (nxnative #1245 / #1703). */
NVN(nvnCommandBufferWaitEvent, void, NVNcommandBuffer *c, const NVNevent *e, NVNeventWaitMode m, uint32_t v) {
    uint8_t *p = cmd_alloc(CB(c), 24); put_hdr(p, OP_WAIT_EVENT, 24);
    volatile uint32_t *val = ((const ev_t *)e)->val; uint32_t mm = (uint32_t)m;
    memcpy(p + 8, &val, 8); memcpy(p + 16, &mm, 4); memcpy(p + 20, &v, 4);
}
NVN(nvnCommandBufferResetCounter, void, NVNcommandBuffer *c, NVNcounterType t) {
    uint8_t *p = cmd_alloc(CB(c), 16); put_hdr(p, OP_RESET_COUNTER, 16); uint64_t tt = t; memcpy(p + 8, &tt, 8); HW2(c, NVN2_RESET_COUNTER);
}
// TOTK: TOTK_CMD_LOG=1 logs selected recorded commands; TOTK_CMD_LOG_FRAMES=a-b restricts it to a frame window (g_frame_pub)
static int cmdlog_on(void) {
    static int on = -1; static long f0 = -1, f1 = -1;
    if (on < 0) { on = getenv("TOTK_CMD_LOG") != NULL; const char *e = getenv("TOTK_CMD_LOG_FRAMES"); if (e) { f0 = atol(e); f1 = strchr(e, '-') ? atol(strchr(e, '-') + 1) : f0; } }
    if (!on) return 0; if (f0 < 0) return 1; extern uint64_t g_frame_pub; return (long)g_frame_pub >= f0 && (long)g_frame_pub <= f1;
}
NVN(nvnCommandBufferReportCounter, void, NVNcommandBuffer *c, NVNcounterType t, NVNbufferAddress a) {
    if (cmdlog_on()) LOG("[cmd] F%llu ReportCounter type=%d addr=%#llx", (unsigned long long)g_frame_pub, (int)t, (unsigned long long)a);
    uint8_t *p = cmd_alloc(CB(c), 24); put_hdr(p, OP_REPORT_COUNTER, 24); uint64_t tt = t; memcpy(p + 8, &tt, 8); memcpy(p + 16, &a, 8); HW2(c, NVN2_REPORT_COUNTER);
}
static void vr_ublog(const char *kind, uint64_t dst, size_t n, uint64_t src, const void *data);
NVN(nvnCommandBufferCopyBufferToBuffer, void, NVNcommandBuffer *c, NVNbufferAddress src, NVNbufferAddress dst, size_t n, int flags) {
    vr_ublog("copy", dst, n, src, NULL);
    (void)flags;
    uint8_t *p = cmd_alloc(CB(c), 32); put_hdr(p, OP_COPY_B2B, 32); uint64_t nn = n;
    memcpy(p + 8, &src, 8); memcpy(p + 16, &dst, 8); memcpy(p + 24, &nn, 8); HW2(c, NVN2_COPY_BUFFER);
}
// uniform 更新：数据在录制时拷进命令内存（NVN 语义：录制后调用方可改原数据），提交时写进缓冲
// uniform update: the data is copied into command memory at record time (NVN semantics: the caller may modify the original data after recording) and written into the buffer at submit
/* TOTK_VR_UBLOG=1 (diagnostic for VR stage 2, off by default): GPU-side writes into the main camera blocks (addresses
   published by the replay's camera scan, nvn_mtl.m vr_camscan: g_vr_cam_blocks): uniform updates and buffer-to-buffer
   copies whose destination overlaps one, with the game's call chain and the source, at most 40 lines. The CPU never
   stores into the block itself (a write watchpoint on it stays silent while its content changes every frame). */
uint64_t g_vr_cam_blocks[8];   // written by the replay thread, read here: a stale read only misses a line
static void vr_ublog(const char *kind, uint64_t dst, size_t n, uint64_t src, const void *data) {
    static int on = -1, lines; if (on < 0) on = getenv("TOTK_VR_UBLOG") != NULL;
    if (!on || lines >= 40) return;
    int hit = -1; for (int i = 0; i < 8 && hit < 0; i++) { uint64_t b = g_vr_cam_blocks[i]; if (b && dst < b + 2368 && dst + n > b) hit = i; }
    if (hit < 0) return;
    char what[256]; snprintf(what, sizeof what, "[vr] camera write F%llu %s dst %#llx (block %#llx %+lld) n %zu src %#llx data %p",
                             (unsigned long long)g_frame_pub, kind, (unsigned long long)dst, (unsigned long long)g_vr_cam_blocks[hit],
                             (long long)(dst - g_vr_cam_blocks[hit]), n, (unsigned long long)src, data);
    guest_chain(what); lines++;
}
NVN(nvnCommandBufferUpdateUniformBuffer, void, NVNcommandBuffer *c, NVNbufferAddress buf, size_t bufsz, ptrdiff_t off, size_t n, const void *data) {
    vr_ublog("update", buf + off, n, 0, data);
    (void)bufsz;
    uint32_t sz = (uint32_t)(24 + n);
    uint8_t *p = cmd_alloc(CB(c), sz); put_hdr(p, OP_UPDATE_UB, (sz + 7) & ~7u);
    uint64_t dst = buf + off, nn = n; memcpy(p + 8, &dst, 8); memcpy(p + 16, &nn, 8); memcpy(p + 24, data, n); HW2(c, nvn2_update_uniform(n));
}

// ---------- 渲染命令：参数按 nvn_obj.h 的载荷格式录进命令内存，回放见 nvn_mtl.m ----------
// ---------- Render commands: parameters are recorded into command memory in the payload format of nvn_obj.h; for replay see nvn_mtl.m ----------
static void *rec(NVNcommandBuffer *c, uint32_t op, size_t payload) {
    uint32_t sz = (uint32_t)((8 + payload + 7) & ~(size_t)7);
    uint8_t *p = cmd_alloc(CB(c), sz); put_hdr(p, op, sz);
    memset(p + 8, 0, sz - 8);
    return p + 8;
}
#define REC(c, OP, T) ((T *)rec((c), (OP), sizeof(T)))
// 带数组的绑定记录按实际个数分配：前缀字段 + n 个元素（回放端只读前 n 个）。原先按最大个数定长记（绑顶点缓冲 272 字节、绑贴图 / 采样器 280 字节，
// 实际常只有 1–2 个），空尾占每帧命令字节的四到五成；88 级法师的高级属性页每帧录 12.5 MB，把游戏自己的命令内存池（约每帧 105 段 × 128 KB）用空
// Binding records with arrays are allocated by the actual count: prefix fields + n elements (the replay side reads only the first n). Previously they were recorded at fixed length for the maximum count (bind vertex buffers 272 bytes, bind textures / samplers 280 bytes,
// while there are usually only 1–2 in practice), and the empty tail took 40–50% of the command bytes per frame; the advanced stats page of the level 88 sorceress recorded 12.5 MB per frame, using up the game's own command memory pool (about 105 segments x 128 KB per frame)
#define RECN(c, OP, T, ARR, N) ((T *)rec((c), (OP), offsetof(T, ARR) + sizeof(((T *)0)->ARR[0]) * (size_t)(N)))
static void copy_view(view_t *dst, uint8_t *has, const NVNtextureView *v) { *has = v != NULL; if (v) *dst = *(const view_t *)v; }
// TOTK: recordings keep texture objects by pointer, but the game may finalize or reuse an NVNtexture (e.g. a
// temporary object) after recording and before submit; NVN itself only captured the GPU state. Records therefore
// point at an immutable host copy per texture initialization (serial).
/* TOTK (2026-10-17): those copies used to live for the whole process. The game initialises its transient render targets
   again every frame (a new serial each time), so a long session piled them up: about 38 a frame, 3.16 million copies and
   405 MB of 128-byte blocks plus a 64 MB index after 27 minutes at the towns (analysis/long18: heap --showSizes), the
   bulk of the long-session memory growth. Now a mark-and-sweep on the replay thread, before a submit's replay, in windows
   of PIN_SWEEP_SUBMITS submits (the live recordings, 39,000 copies / 14 MiB, walked in PIN_SCAN_SLICES steps, one per
   submit: a whole walk at once took 3-6 ms): a copy is marked if a live recording copy refers to it (the ops that hold one: set render
   targets, copy buffer <-> texture, clear texture, copy texture -> texture), if the replay's current render targets do
   (they carry over to the next submit, rt_same reads them), or if it was pinned in the last PIN_SWEEP_SUBMITS submits (a
   recording in progress). It is freed after two windows in a row without a mark: a recording in progress that inlined a
   list released since then, or a copy made after its bucket was walked, is walked in the next one. Marking goes by pointer through a set of the live copies, so a
   stale pointer in an op is never dereferenced. TOTK_PIN_SWEEP=0 keeps every copy (the old behaviour). */
#define PIN_SWEEP_SUBMITS 600   /* one marking window */
#define PIN_SCAN_SLICES 120     /* the live recordings are walked in this many steps, one per submit, early in a window */
typedef struct { tex_t t; uint64_t last_pin, alive_sweep; } pin_t;   /* t first: ops hold (const tex_t *) pins */
_Static_assert(offsetof(pin_t, t) == 0, "ops hold pins as tex_t pointers");
typedef struct { pin_t **v; size_t cap, n; } pin_set;   /* the live copies by address, for marking without dereferencing */
static pthread_mutex_t g_pin_mu = PTHREAD_MUTEX_INITIALIZER;   /* lock order: g_copy_mu, then g_pin_mu */
static pin_t **g_pin_tab; static size_t g_pin_cap, g_pin_n;
static pin_set g_pin_ptrs;
static uint64_t g_pin_sweep_id = 1, g_pin_freed, g_pin_marks;
static size_t pin_slot(uint64_t serial, size_t cap) { return (size_t)((serial * 0x9E3779B97F4A7C15ull) & (cap - 1)); }
static size_t ptr_slot(const void *p, size_t cap) { return (size_t)((((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ull) >> 16) & (cap - 1); }
static void ptrs_put(pin_set *s, pin_t *p) { size_t j = ptr_slot(p, s->cap); while (s->v[j]) j = (j + 1) & (s->cap - 1); s->v[j] = p; s->n++; }
static void pin_rebuild(size_t cap) {   /* g_pin_mu held: the serial table and the address set from the live copies (entries set to NULL are gone) */
    pin_t **t2 = calloc(cap, sizeof *t2); pin_set s2 = {calloc(cap, sizeof(pin_t *)), cap, 0};
    if (!t2 || !s2.v) die("texture pin table");
    for (size_t i = 0; i < g_pin_cap; i++) if (g_pin_tab[i]) {
        size_t j = pin_slot(g_pin_tab[i]->t.serial, cap); while (t2[j]) j = (j + 1) & (cap - 1); t2[j] = g_pin_tab[i];
        ptrs_put(&s2, g_pin_tab[i]);
    }
    free(g_pin_tab); g_pin_tab = t2; g_pin_cap = cap;
    free(g_pin_ptrs.v); g_pin_ptrs = s2;
}
/* Texture pins held by active in-progress cmd_t recorders (between BeginRecording and EndRecording/Finalize).
   Guarded by g_pin_mu so pin_decide marks them without touching mutable cmd_t->seg buffers (zero race with cmd_reserve/realloc). */
typedef struct { const cmd_t *cb; const void **pins; uint32_t n, cap; } rec_pin_entry;
static rec_pin_entry *g_rec_pins; static size_t g_rec_pins_len, g_rec_pins_cap;
static void rec_pins_add_one_locked(cmd_t *o, const void *p) {   /* g_pin_mu held */
    if (!o || !p) return;
    rec_pin_entry *e = NULL;
    for (size_t i = 0; i < g_rec_pins_len; i++) if (g_rec_pins[i].cb == o) { e = &g_rec_pins[i]; break; }
    if (!e) {
        if (g_rec_pins_len == g_rec_pins_cap) {
            size_t nc = g_rec_pins_cap ? g_rec_pins_cap * 2 : 16;
            rec_pin_entry *ne = realloc(g_rec_pins, nc * sizeof *ne); if (!ne) die("active recorder pin table");
            g_rec_pins = ne; g_rec_pins_cap = nc;
        }
        e = &g_rec_pins[g_rec_pins_len++];
        *e = (rec_pin_entry){o, NULL, 0, 0};
        atomic_store_explicit(&g_rec_pins_n, g_rec_pins_len, memory_order_relaxed);
    }
    for (uint32_t i = 0; i < e->n; i++) if (e->pins[i] == p) { o->has_rec_pins = 1; return; }
    if (e->n == e->cap) {
        uint32_t nc = e->cap ? e->cap * 2 : 8;
        const void **np = realloc(e->pins, (size_t)nc * sizeof *np); if (!np) die("active recorder pin list");
        e->pins = np; e->cap = nc;
    }
    e->pins[e->n++] = p;
    o->has_rec_pins = 1;
}
static void rec_pins_add_batch(cmd_t *o, const void *const *pts, uint32_t n) {
    if (!o || !n) return;
    pthread_mutex_lock(&g_pin_mu);
    for (uint32_t i = 0; i < n; i++) rec_pins_add_one_locked(o, pts[i]);
    pthread_mutex_unlock(&g_pin_mu);
}
static void rec_pins_add_ops(cmd_t *o, const uint8_t *p) {   /* p is an immutable ref-held recording copy */
    const void *batch[64]; uint32_t nb = 0;
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.op == OP_END || h.size < 8) break;
        const uint8_t *a = p + 8;
        const void *found[10]; uint32_t nf = 0;
        switch (h.op) {
            case OP_SET_RT: {
                const p_set_rt *r = (const void *)a; int n = r->n < 0 ? 0 : r->n > 8 ? 8 : r->n;
                for (int i = 0; i < n; i++) if (r->color[i]) found[nf++] = r->color[i];
                if (r->depth) found[nf++] = r->depth;
                break;
            }
            case OP_COPY_B2T: case OP_COPY_T2B: {
                const void *t = ((const p_copy_b2t *)(const void *)a)->tex;
                if (t) found[nf++] = t;
                break;
            }
            case OP_CLEAR_TEX: {
                const void *t = ((const p_clear_tex *)(const void *)a)->tex;
                if (t) found[nf++] = t;
                break;
            }
            case OP_COPY_T2T: {
                const p_copy_t2t *c = (const void *)a;
                if (c->src) found[nf++] = c->src;
                if (c->dst) found[nf++] = c->dst;
                break;
            }
            default: break;
        }
        for (uint32_t k = 0; k < nf; k++) {
            batch[nb++] = found[k];
            if (nb == 64) { rec_pins_add_batch(o, batch, nb); nb = 0; }
        }
        p += h.size;
    }
    if (nb) rec_pins_add_batch(o, batch, nb);
}
static void pin_mark(const void *p);
static void rec_pins_drop(cmd_t *o, int mark) {   /* g_pin_mu NOT held: mark=1 in EndRecording covers transfer to an already-scanned g_cbk bucket */
    if (!o) return;
    pthread_mutex_lock(&g_pin_mu);
    for (size_t i = 0; i < g_rec_pins_len; i++) if (g_rec_pins[i].cb == o) {
        if (mark) for (uint32_t k = 0; k < g_rec_pins[i].n; k++) pin_mark(g_rec_pins[i].pins[k]);
        free(g_rec_pins[i].pins);
        g_rec_pins[i] = g_rec_pins[--g_rec_pins_len];
        atomic_store_explicit(&g_rec_pins_n, g_rec_pins_len, memory_order_relaxed);
        break;
    }
    pthread_mutex_unlock(&g_pin_mu);
}
static void rec_pins_clear(cmd_t *o) { rec_pins_drop(o, 0); }
static void rec_pins_end(cmd_t *o) { rec_pins_drop(o, 1); }
static void rec_pins_mark_locked(void) {   /* g_pin_mu held */
    for (size_t i = 0; i < g_rec_pins_len; i++)
        for (uint32_t k = 0; k < g_rec_pins[i].n; k++) pin_mark(g_rec_pins[i].pins[k]);
}
static const tex_t *tex_pin(NVNcommandBuffer *cb, const NVNtexture *nt) {
    const tex_t *t = (const tex_t *)nt;
    if (!t) return NULL;
    if (!t->serial) die("recording references an uninitialized texture object %p", (const void *)t);
    pthread_mutex_lock(&g_pin_mu);
    if ((g_pin_n + 1) * 2 > g_pin_cap) pin_rebuild(g_pin_cap ? g_pin_cap * 2 : 4096);
    size_t j = pin_slot(t->serial, g_pin_cap);
    while (g_pin_tab[j] && g_pin_tab[j]->t.serial != t->serial) j = (j + 1) & (g_pin_cap - 1);
    if (!g_pin_tab[j]) {
        pin_t *c = malloc(sizeof *c); if (!c) die("texture pin copy");
        c->t = *t; c->alive_sweep = g_pin_sweep_id; g_pin_tab[j] = c; g_pin_n++;
        ptrs_put(&g_pin_ptrs, c);   /* same capacity as the serial table, so it has room */
    }
    g_pin_tab[j]->last_pin = submits_now();
    const tex_t *r = &g_pin_tab[j]->t;
    if (cb) rec_pins_add_one_locked(CB(cb), r);
    pthread_mutex_unlock(&g_pin_mu);
    return r;
}
static void pin_mark(const void *p) {   /* g_pin_mu held */
    if (!p || !g_pin_ptrs.cap) return;
    for (size_t j = ptr_slot(p, g_pin_ptrs.cap); g_pin_ptrs.v[j]; j = (j + 1) & (g_pin_ptrs.cap - 1))
        if ((const void *)g_pin_ptrs.v[j] == p) { g_pin_ptrs.v[j]->alive_sweep = g_pin_sweep_id; g_pin_marks++; return; }
}
static int pin_negative(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); r = e && atoi(e) == 21; atomic_store_explicit(&v, r, memory_order_relaxed); } return r; }
static void pin_mark_ops(const uint8_t *p) {   /* one recording copy: OP_BEGIN ... OP_END */
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.op == OP_END || h.size < 8) return;
        const uint8_t *a = p + 8;
        switch (h.op) {
            case OP_SET_RT: { if (pin_negative()) break;   /* probe negative 21: render targets of recordings not marked */
                              const p_set_rt *r = (const void *)a; int n = r->n < 0 ? 0 : r->n > 8 ? 8 : r->n;
                              for (int i = 0; i < n; i++) pin_mark(r->color[i]); pin_mark(r->depth); break; }
            case OP_COPY_B2T: case OP_COPY_T2B: pin_mark(((const p_copy_b2t *)(const void *)a)->tex); break;
            case OP_CLEAR_TEX: pin_mark(((const p_clear_tex *)(const void *)a)->tex); break;
            case OP_COPY_T2T: { const p_copy_t2t *c = (const void *)a; pin_mark(c->src); pin_mark(c->dst); break; }
            default: break;
        }
        p += h.size;
    }
}
void mtl_pin_refs(void (*mark)(const void *));   /* nvn_mtl.m: the replay state that outlives a submit */
static int pin_sweep_on(void) { static _Atomic int v = -1; int r = atomic_load_explicit(&v, memory_order_relaxed); if (r < 0) { const char *e = getenv("TOTK_PIN_SWEEP"); r = !(e && !strcmp(e, "0")); int exp = -1; if (atomic_compare_exchange_strong(&v, &exp, r) && !r) LOG("[nvn] TOTK_PIN_SWEEP=0：录制里的贴图副本一直保留（旧行为，长局内存会涨）"); r = atomic_load_explicit(&v, memory_order_relaxed); } return r; }
/* One window: the copy buckets are walked in slices (pin_scan), then pin_decide frees what no recording, no replay state
   and no recent recording refers to in this window and the one before. A bucket-table resize during the walk makes the
   window incomplete: no decision for it (a skipped bucket must not cost a reference). */
static size_t g_pin_scan_pos, g_pin_scan_cap; static int g_pin_scan_done = 1, g_pin_scan_ok; static uint64_t g_pin_win_end, g_pin_scanned;
static void pin_window_start(uint64_t now) {   /* g_copy_mu held */
    cbk_compact();
    g_pin_win_end = now + PIN_SWEEP_SUBMITS; g_pin_scan_pos = 0; g_pin_scan_cap = g_cbk_cap; g_pin_scan_done = 0; g_pin_scan_ok = 1; g_pin_scanned = 0;
}
#ifdef GAME_BOTW
/* Breath of the Wild: a copy whose mark is gone is released only after PIN_SWEEP_SUBMITS more submits; a call in between
   (botw_handle_copy) clears stale_at and keeps it. 1 = keep it for now. */
static int botw_mark_gone_keep(cmd_copy *c) {
    uint64_t now = submits_now();
    if (!c->stale_at) { c->stale_at = now ? now : 1; return 1; }
    return now < c->stale_at + PIN_SWEEP_SUBMITS;
}
#endif
static void pin_scan(size_t buckets) {   /* g_copy_mu and g_pin_mu held */
    if (g_pin_scan_done) return;
    if (g_cbk_cap != g_pin_scan_cap) { g_pin_scan_ok = 0; g_pin_scan_done = 1; return; }
    volatile size_t end = g_pin_scan_pos + buckets < g_pin_scan_cap ? g_pin_scan_pos + buckets : g_pin_scan_cap;
    volatile size_t k = g_pin_scan_pos; volatile uint32_t i = 0;
    sigjmp_buf jb;
    sigjmp_buf *volatile prev_guard = runtime_fault_guard;
    if (sigsetjmp(jb, 1)) { runtime_fault_guard = prev_guard; copy_drop(&g_cbk[k], i, 1); g_copy_mark_faults++; }   /* reading copy (k, i)'s mark faulted: its control memory is unmapped */
    g_mark_jb = &jb;
    for (; k < end; k++, i = 0) {
        copy_bucket *b = &g_cbk[k]; if (!b->used) continue;
        while (i < b->n) {
            if (b->v[i].token && !copy_token_intact(&b->v[i])
#ifdef GAME_BOTW
                && !botw_mark_gone_keep(&b->v[i])
#endif
               ) { copy_drop(b, i, 1); continue; }   /* its control memory was reused: the copy goes */
            pin_mark_ops(b->v[i].copy); g_pin_scanned++; i++;
        }
    }
    g_mark_jb = NULL;
    g_pin_scan_pos = end; if (end >= g_pin_scan_cap) g_pin_scan_done = 1;
}
/* Linear probing without tombstones: take the entry at slot i out and move each later entry of the run back if its home
   slot does not lie in the gap (Knuth's algorithm R). home(): the slot an entry hashes to. */
static void probe_delete(pin_t **tab, size_t cap, size_t i, size_t (*home)(const pin_t *, size_t)) {
    for (size_t j = i;;) {
        tab[i] = NULL;
        for (;;) {
            j = (j + 1) & (cap - 1);
            if (!tab[j]) return;
            size_t k = home(tab[j], cap);
            if (i <= j ? (i < k && k <= j) : (i < k || k <= j)) continue;   /* home inside (i, j]: it may stay */
            break;
        }
        tab[i] = tab[j]; i = j;
    }
}
static size_t home_serial(const pin_t *p, size_t cap) { return pin_slot(p->t.serial, cap); }
/* Serials of the copies freed by the last decision: nvn_mtl.m forgets them as finalized serials (mtl_dead_forget, called
   without the pin locks), since only a recording's texture copy can bring a finalized serial back to the replay. */
static uint64_t *g_pin_gone; static size_t g_pin_gone_n, g_pin_gone_cap;
void mtl_dead_forget(const uint64_t *serials, size_t n);   /* nvn_mtl.m */
static void pin_gone_flush(void) {   /* g_pin_mu not held */
    pthread_mutex_lock(&g_pin_mu); uint64_t *l = g_pin_gone; size_t n = g_pin_gone_n; g_pin_gone = NULL; g_pin_gone_n = g_pin_gone_cap = 0; pthread_mutex_unlock(&g_pin_mu);
    if (n) mtl_dead_forget(l, n);
    free(l);
}
static int pin_has_serial_locked(uint64_t serial) {   /* g_pin_mu held */
    if (!g_pin_cap) return 0;
    for (size_t j = pin_slot(serial, g_pin_cap); g_pin_tab[j]; j = (j + 1) & (g_pin_cap - 1))
        if (g_pin_tab[j]->t.serial == serial) return 1;
    return 0;
}
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
/* botw.md (the black save thumbnail): a recording copy whose serial was finalised is re-keyed to the texture now living at
   its storage (botw_tex_follow, nvn_mtl.m): the copy's fields become the live texture's, and it moves to the live serial's
   slot of the serial table (its address, which the ops hold, stays). 1 = copy was a pin and is re-keyed; 0 = not a pin. */
int dm_nvn_pin_rekey(const tex_t *copy, const tex_t *live) {
    uint64_t forget_serial = 0;
    pthread_mutex_lock(&g_pin_mu);
    size_t j = 0; int found = 0;
    if (g_pin_cap) for (j = pin_slot(copy->serial, g_pin_cap); g_pin_tab[j]; j = (j + 1) & (g_pin_cap - 1)) if (&g_pin_tab[j]->t == copy) { found = 1; break; }
    if (found) {
        pin_t *p = g_pin_tab[j];
        uint64_t old_serial = p->t.serial;
        probe_delete(g_pin_tab, g_pin_cap, j, home_serial);
        p->t = *live;
        for (j = pin_slot(p->t.serial, g_pin_cap); g_pin_tab[j]; j = (j + 1) & (g_pin_cap - 1)) {}
        g_pin_tab[j] = p;
        if (old_serial && old_serial != live->serial && !pin_has_serial_locked(old_serial))
            forget_serial = old_serial;
    }
    pthread_mutex_unlock(&g_pin_mu);
    if (forget_serial) mtl_dead_forget(&forget_serial, 1);
    return found;
}
#endif
int dm_nvn_pin_has_serial(uint64_t serial) {   /* nvn_mtl.m (texture finalize): a recording may still bring this serial to the replay */
    pthread_mutex_lock(&g_pin_mu);
    int has = pin_has_serial_locked(serial);
    pthread_mutex_unlock(&g_pin_mu);
    return has;
}
static size_t home_ptr(const pin_t *p, size_t cap) { return ptr_slot(p, cap); }
static size_t pin_decide(uint64_t now, size_t *recent_out) {   /* g_pin_mu held; the window's walk is complete */
    mtl_pin_refs(pin_mark);
    rec_pins_mark_locked();
    size_t recent = 0, nf = 0;
    static pin_t **gone; static uint64_t *gone_ser; static size_t gone_cap;
    for (size_t i = 0; i < g_pin_cap; i++) {
        pin_t *p = g_pin_tab[i]; if (!p) continue;
        if (p->last_pin + PIN_SWEEP_SUBMITS > now) { p->alive_sweep = g_pin_sweep_id; recent++; }
        if (g_pin_sweep_id - p->alive_sweep >= 2) {
            if (nf == gone_cap) {
                gone_cap = gone_cap ? gone_cap * 2 : 4096;
                gone = realloc(gone, gone_cap * sizeof *gone);
                gone_ser = realloc(gone_ser, gone_cap * sizeof *gone_ser);
                if (!gone || !gone_ser) die("texture pin sweep list");
            }
            gone[nf++] = p;
        }
    }
    for (size_t f = 0; f < nf; f++) {   /* out of both tables in place (a rebuild of both took ~2 ms at 46,000 copies), then freed */
        pin_t *p = gone[f]; size_t j;
        gone_ser[f] = p->t.serial;
        for (j = pin_slot(p->t.serial, g_pin_cap); g_pin_tab[j] != p; j = (j + 1) & (g_pin_cap - 1)) if (!g_pin_tab[j]) die("texture pin table lost an entry");
        probe_delete(g_pin_tab, g_pin_cap, j, home_serial);
        for (j = ptr_slot(p, g_pin_ptrs.cap); g_pin_ptrs.v[j] != p; j = (j + 1) & (g_pin_ptrs.cap - 1)) if (!g_pin_ptrs.v[j]) die("texture pin set lost an entry");
        probe_delete(g_pin_ptrs.v, g_pin_ptrs.cap, j, home_ptr);
        g_pin_ptrs.n--; g_pin_n--; free(p);
    }
    for (size_t f = 0; f < nf; f++) {   /* only forget a serial once no live pin in g_pin_tab still references it */
        if (pin_has_serial_locked(gone_ser[f])) continue;
        if (g_pin_gone_n == g_pin_gone_cap) { g_pin_gone_cap = g_pin_gone_cap ? g_pin_gone_cap * 2 : 4096; g_pin_gone = realloc(g_pin_gone, g_pin_gone_cap * sizeof *g_pin_gone); if (!g_pin_gone) die("texture pin sweep list"); }
        g_pin_gone[g_pin_gone_n++] = gone_ser[f];
    }
    g_pin_freed += nf; g_pin_sweep_id++; *recent_out = recent;
    return nf;
}
/* Mark texture pins held by recordings detached from g_cbk (or private deferred-bind clones) that still have refs > 0. */
static void pin_mark_detached_locked(void) {   /* g_copy_mu and g_pin_mu held */
    for (copy_prefix *pf = g_detached_head; pf; pf = pf->det_next) {
        pin_mark_ops((const uint8_t *)(pf + 1));
        g_pin_scanned++;
    }
}
/* The replay thread, before a submit's replay (no replay state is being built). */
static void pin_step(uint64_t now) {
    static uint64_t windows, skipped, ns_total, ns_max, ns_decide_max;
    if (!pin_sweep_on()) return;
    uint64_t t0 = now_ns();
    pthread_mutex_lock(&g_copy_mu); pthread_mutex_lock(&g_pin_mu);
    if (!g_pin_win_end) pin_window_start(now);
    pin_scan((g_pin_scan_cap + PIN_SCAN_SLICES - 1) / PIN_SCAN_SLICES);
    size_t freed = 0, recent = 0; int decided = 0;
    if (now >= g_pin_win_end && g_pin_scan_done) {
        uint64_t td = now_ns();
        if (g_pin_scan_ok) { pin_mark_detached_locked(); freed = pin_decide(now, &recent); decided = 1; } else skipped++;
        uint64_t dd = now_ns() - td; if (dd > ns_decide_max) ns_decide_max = dd;
        windows++; pin_window_start(now);
    }
    size_t live = g_pin_n; uint64_t marks = g_pin_marks;
    pthread_mutex_unlock(&g_pin_mu); pthread_mutex_unlock(&g_copy_mu);
    if (decided) pin_gone_flush();
    uint64_t dt = now_ns() - t0; ns_total += dt; if (dt > ns_max) ns_max = dt;
    if (decided && (windows == 1 || windows % 10 == 0))
        LOG("[nvn] 贴图副本回收 至提交 %llu：在册 %zu 个，本周期释放 %zu 个（累计 %llu，周期 %llu 个、扫描没走完不决定 %llu 个），近 %d 次提交录过 %zu 个，累计标记 %llu 次；每次提交平均 %.3f ms、最长 %.2f ms（决定那次最长 %.2f ms）",
            (unsigned long long)now, live, freed, (unsigned long long)g_pin_freed, (unsigned long long)windows, (unsigned long long)skipped, PIN_SWEEP_SUBMITS, recent,
            (unsigned long long)marks, ns_total / 1e6 / (double)now, ns_max / 1e6, ns_decide_max / 1e6);
}
/* The probe's whole sweep in one call: walk every bucket, then decide (now: the submit count it decides at). */
static void pin_sweep(uint64_t now, int force) {
    (void)force;
    pthread_mutex_lock(&g_copy_mu); pthread_mutex_lock(&g_pin_mu);
    pin_window_start(now); pin_scan(g_cbk_cap); size_t recent; if (g_pin_scan_ok) { pin_mark_detached_locked(); pin_decide(now, &recent); }
    g_pin_win_end = 0;   /* the next pin_step starts a fresh window */
    pthread_mutex_unlock(&g_pin_mu); pthread_mutex_unlock(&g_copy_mu);
    pin_gone_flush();
}
size_t dm_nvn_pin_count(void) { pthread_mutex_lock(&g_pin_mu); size_t n = g_pin_n; pthread_mutex_unlock(&g_pin_mu); return n; }
NVN(nvnCommandBufferSetRenderTargets, void, NVNcommandBuffer *c, int n, const NVNtexture *const *ct, const NVNtextureView *const *cv,
    const NVNtexture *dt, const NVNtextureView *dv) {
    if (n < 0 || n > 8) { LOG("【红】SetRenderTargets 数量 %d", n); n = n < 0 ? 0 : 8; }
    p_set_rt *r = REC(c, OP_SET_RT, p_set_rt); r->n = n;
    for (int i = 0; i < n; i++) { r->color[i] = ct ? tex_pin(c, ct[i]) : NULL; copy_view(&r->cview[i], &r->has_cview[i], cv ? cv[i] : NULL); }
    r->depth = tex_pin(c, dt); copy_view(&r->dview, &r->has_dview, dv);
    if (totk_life_on()) for (int i = 0; i <= n; i++) {   // DM_NVN_LIFELOG: render targets of the followed size (i == n: depth)
        const tex_t *x = i < n ? (ct ? (const tex_t *)ct[i] : NULL) : (const tex_t *)dt;
        if (totk_life_match(x)) { totk_life_log("rt cb=%p %s%d ser=%llu mem=%p", (void *)c, i < n ? "c" : "d", i < n ? i : 0, (unsigned long long)x->serial, (void *)x->mem); totk_life_cb_mark(c); }
    }
}

NVN(nvnCommandBufferClearColor, void, NVNcommandBuffer *c, int index, const float *rgba, int mask) {
    p_clear_color *r = REC(c, OP_CLEAR_COLOR, p_clear_color); r->index = index; r->mask = mask; memcpy(r->rgba, rgba, 16); HW2(c, NVN2_CLEAR_COLOR);
    if (cmdlog_on()) LOG("[cmd] F%llu ClearColor %d rgba=%g,%g,%g,%g mask=%#x", (unsigned long long)g_frame_pub, index, rgba[0], rgba[1], rgba[2], rgba[3], mask);
}
NVN(nvnCommandBufferClearDepthStencil, void, NVNcommandBuffer *c, float depth, uint32_t dmask, int stencil, int smask) {
    if (cmdlog_on()) LOG("[cmd] F%llu ClearDepthStencil depth=%g dmask=%u stencil=%d smask=%#x", (unsigned long long)g_frame_pub, depth, dmask, stencil, smask);
    p_clear_ds *r = REC(c, OP_CLEAR_DS, p_clear_ds); *r = (p_clear_ds){depth, (int)B(dmask), stencil, smask}; HW2(c, 0);
}
/* TOTK_VIEWPORT_SITES=1 (diagnostic, off by default; 2026-12-12: Pokopia at 21:9 drew its scene into a 1920-wide viewport
   of 2520-wide targets): each distinct (game code, first viewport, render target) is logged once, with the guest return
   chain, the address the game passed the rectangles from and the first rectangle. Which game object gives a pass its
   viewport. Pokopia 2.0.1 calls this from its render state flush (main+0x17b69e0, the call at 0x17b6cb4) with its backend
   context in x19 and the context's current render target set in x24 (hle_stack.S leaves x19-x28 alone); when the set
   checks out (it is [ctx+0x18] + [ctx+0x24] * 0x268 and the viewport ints its +0x60 points at are this rectangle), the
   line also names the set, its render target ([set+0x50], size at +0x58/+0x5c) and the address of those ints, which a
   memory watch (mscan watch) can then follow. */
static void viewport_set_text(char *out, size_t cap, const float *v, uint64_t ctx, uint64_t set, uint64_t *rt_out) {
    uint64_t sets = 0, idx_word = 0, ints = 0, rt = 0, xy = 0, wh = 0, size = 0;
    *rt_out = 0;
    if (!vm_read8(ctx + 0x18, &sets) || !vm_read8(ctx + 0x20, &idx_word)) { snprintf(out, cap, "set=? (x19 %#llx is not a context)", (unsigned long long)ctx); return; }
    int32_t idx = (int32_t)(idx_word >> 32);
    if (idx < 0 || set != sets + (uint64_t)idx * 0x268) { snprintf(out, cap, "set=? (x24 %#llx is not [x19+0x18] + %d * 0x268)", (unsigned long long)set, idx); return; }
    if (!vm_read8(set + 0x60, &ints) || !vm_read8(set + 0x50, &rt) || !vm_read8(ints, &xy) || !vm_read8(ints + 8, &wh)) { snprintf(out, cap, "set=%#llx unreadable", (unsigned long long)set); return; }
    int32_t q[4] = {(int32_t)xy, (int32_t)(xy >> 32), (int32_t)wh, (int32_t)(wh >> 32)};
    if (q[0] != (int32_t)v[0] || q[1] != (int32_t)v[1] || q[2] != (int32_t)v[2] || q[3] != (int32_t)v[3]) {
        snprintf(out, cap, "set=%#llx ints=%#llx hold %d,%d,%d,%d (not this rectangle)", (unsigned long long)set, (unsigned long long)ints, q[0], q[1], q[2], q[3]); return;
    }
    if (rt) vm_read8(rt + 0x58, &size);
    *rt_out = rt;
    snprintf(out, cap, "set=%#llx rt=%#llx rt_size=%ux%u vp_ints=%#llx (%s)", (unsigned long long)set, (unsigned long long)rt,
             (unsigned)size, (unsigned)(size >> 32), (unsigned long long)ints,
             rt && ints == rt + 0x70 ? "rt+0x70" : ints == set + 0x168 ? "set+0x168" : "elsewhere");
}
static void viewport_site_log(const void *cb, int first, int n, const float *v, uint64_t g19, uint64_t g24) {
    static int on = -1;
    if (on < 0) on = getenv("TOTK_VIEWPORT_SITES") != NULL;
    if (!on || n <= 0) return;
    extern int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
    char chain[600], set_text[200]; int o = 0, k = 0; uint64_t key = 0, rt = 0;
    chain[0] = 0;
    viewport_set_text(set_text, sizeof set_text, v, g19, g24, &rt);
    key = rt;
    uint64_t *fp = (uint64_t *)__builtin_frame_address(0);
    for (int i = 0; i < 32 && fp && !((uintptr_t)fp & 7) && k < 8; i++) {
        const char *nm; uint64_t off;
        if (runtime_module_offset(fp[1], &nm, &off)) {
            if (k < 3) key = key * 1000003u + off;
            k++;
            if (o < (int)sizeof chain - 40) o += snprintf(chain + o, sizeof chain - o, " %s+%#llx", nm, (unsigned long long)off);
        }
        uint64_t *next = (uint64_t *)fp[0];
        if (!next || next == fp) break;
        fp = next;
    }
    key = key * 1000003u + (uint64_t)first;
    for (int i = 0; i < 4; i++) key = key * 1000003u + (uint64_t)(int64_t)v[i];
    enum { SEEN = 8192 };   /* open addressing; full = nothing more is logged */
    static uint64_t seen[SEEN]; static int nseen; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    int log = 0;
    if (!key) key = 1;
    pthread_mutex_lock(&mu);
    for (unsigned i = (unsigned)(key ^ (key >> 29)) % SEEN, j = 0; j < SEEN; j++, i = (i + 1) % SEEN) {
        if (seen[i] == key) break;
        if (!seen[i]) { if (nseen < SEEN * 3 / 4) { seen[i] = key; nseen++; log = 1; } break; }
    }
    pthread_mutex_unlock(&mu);
    if (log) LOG("[vp-site] F%llu cb=%p first=%d n=%d from=%p vp=%g,%g,%g,%g %s chain:%s", (unsigned long long)g_frame_pub, cb,
                 first, n, (const void *)v, v[0], v[1], v[2], v[3], set_text, chain);
}
static void viewports_record(NVNcommandBuffer *c, int first, int n, const float *v, uint64_t g19, uint64_t g24) {
    if (n < 0 || first + n > 16) { LOG("【红】SetViewports first=%d n=%d", first, n); return; }
    viewport_site_log(c, first, n, v, g19, g24);
    p_viewports *r = REC(c, OP_VIEWPORTS, p_viewports); r->first = first; r->n = n;
    for (int i = 0; i < n; i++) memcpy(r->v[i], v + 4 * i, 16);
    HW2(c, (size_t)NVN2_VIEWPORT * (size_t)n);
}
/* optnone: x19 and x24 are read before anything is kept in them (the diagnostic above checks what it read). Only this
   entry is unoptimized; the recording is viewports_record's. */
static void h_nvnCommandBufferSetViewports(NVNcommandBuffer *c, int first, int n, const float *v) __attribute__((optnone));
NVN(nvnCommandBufferSetViewports, void, NVNcommandBuffer *c, int first, int n, const float *v) {
    uint64_t g19, g24;
    __asm__ volatile("mov %0, x19\n\tmov %1, x24" : "=r"(g19), "=r"(g24));
    viewports_record(c, first, n, v, g19, g24);
}
NVN(nvnCommandBufferSetScissor, void, NVNcommandBuffer *c, int x, int y, int w, int h) { *REC(c, OP_SCISSOR, p_scissor) = (p_scissor){x, y, w, h}; HW2(c, NVN2_SCISSOR); }

/* CPU-only regression: independently recorded handles can share command storage. */
void dm_nvn_probe_commands(void) {
    NVNcommandBuffer a, b, caller;
    uint8_t control[3][256] = {{0}}, commands[4096] = {0};
    pool_t pool = {.mem = commands};
    NVNcommandBuffer *buffers[] = {&a, &b, &caller};
    size_t before = g_ncopies; uint64_t bytes_before = g_copy_bytes;
    for (unsigned i = 0; i < 3; i++) {
        h_nvnCommandBufferInitialize(buffers[i], NULL);
        h_nvnCommandBufferAddControlMemory(buffers[i], control[i], sizeof control[i]);
        h_nvnCommandBufferAddCommandMemory(buffers[i], (NVNmemoryPool *)&pool, 0, sizeof commands);
    }
    h_nvnCommandBufferBeginRecording(&a);
    uint8_t *end = CB(&a)->end;
    ((uint8_t *)&a)[0x10] = 1; /* Actual inline NVN dirty-flag write. */
    if (CB(&a)->end != end) die("command probe: guest flag corrupted allocator");
    h_nvnCommandBufferSetScissor(&a, 11, 22, 33, 44);
    NVNcommandHandle ha = h_nvnCommandBufferEndRecording(&a);
    h_nvnCommandBufferFinalize(&a); /* Handles outlive their recorder. */
    h_nvnCommandBufferAddCommandMemory(&b, (NVNmemoryPool *)&pool, 0, sizeof commands);
    if (g_ncopies != before + 1) die("command probe: shared command memory retired a handle");
    h_nvnCommandBufferBeginRecording(&b);
    h_nvnCommandBufferSetScissor(&b, 55, 66, 77, 88);
    NVNcommandHandle hb = h_nvnCommandBufferEndRecording(&b);
    h_nvnCommandBufferBeginRecording(&caller);
    h_nvnCommandBufferCallCommands(&caller, 1, &ha);
    h_nvnCommandBufferCopyCommands(&caller, 1, &hb);
    NVNcommandHandle hc = h_nvnCommandBufferEndRecording(&caller);
    h_nvnCommandBufferAddControlMemory(&b, control[0], sizeof control[0]);
    if (g_ncopies != before + 2) die("command probe: control reuse retired wrong recordings");
    copy_touch(hb, submits_now()); copy_touch(hc, submits_now());
    const uint8_t *p = (const uint8_t *)(uintptr_t)hc;
    const p_scissor expected[] = {{11,22,33,44}, {55,66,77,88}};
    unsigned n = 0;
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.op == OP_END) break;
        if (h.op == OP_SCISSOR) {
            if (n >= 2 || memcmp(p + 8, &expected[n++], sizeof(p_scissor)))
                die("command probe: cached payload changed");
        }
        p += h.size;
    }
    if (n != 2) die("command probe: cached commands lost");
    h_nvnCommandBufferAddControlMemory(&b, control[1], sizeof control[1]);
    h_nvnCommandBufferAddControlMemory(&caller, control[2], sizeof control[2]);
    h_nvnCommandBufferFinalize(&b); h_nvnCommandBufferFinalize(&caller);
    if (g_ncopies != before || g_copy_bytes != bytes_before) die("command probe: copy leak");
}
/* TOTK (2026-10-17): a recording copy goes when its control memory is reused for other data (its mark there is gone) or
   unmapped (reading the mark faults), and not otherwise: a copy whose mark is intact, or one recorded without room for a
   mark, stays. Negative 22 (marks never checked) must fail here. */
void dm_nvn_probe_copy_marks(void) {
    static uint8_t ctl[3][256], cmds[4096]; memset(ctl, 0, sizeof ctl);
    pool_t pool = {.mem = cmds};
    size_t pg = (size_t)getpagesize(); uint8_t *gone = mmap(NULL, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (gone == MAP_FAILED) die("copy mark probe: mmap");
    NVNcommandBuffer a, b, c, d; NVNcommandBuffer *all[] = {&a, &b, &c, &d}; uint8_t *mem[] = {ctl[0], ctl[1], ctl[2], gone};
    size_t size[] = {sizeof ctl[0], sizeof ctl[1], 48 /* no room for a mark */, pg};
    size_t before = g_ncopies; uint64_t by_mark0 = g_copy_drop_token;
    NVNcommandHandle h[4];
    for (int i = 0; i < 4; i++) {
        h_nvnCommandBufferInitialize(all[i], NULL);
        h_nvnCommandBufferAddControlMemory(all[i], mem[i], size[i]);
        h_nvnCommandBufferAddCommandMemory(all[i], (NVNmemoryPool *)&pool, 0, sizeof cmds);
        h_nvnCommandBufferBeginRecording(all[i]); h_nvnCommandBufferSetScissor(all[i], i, i, 1, 1); h[i] = h_nvnCommandBufferEndRecording(all[i]);
    }
    uint64_t m[2]; memcpy(m, ctl[0], sizeof m);
    if (m[0] != COPY_TOKEN_MAGIC || m[1] != (uint64_t)h[0]) die("copy mark probe: EndRecording did not write its mark into the control memory");
    memcpy(m, ctl[2], sizeof m); if (m[0] == COPY_TOKEN_MAGIC) die("copy mark probe: a mark was written past the control memory the game gave");
    memset(ctl[0], 0xa5, 16); memset(ctl[2], 0xa5, 16);   /* the game reuses a's and c's control memory for its own data */
    if (mprotect(gone, pg, PROT_NONE)) die("copy mark probe: mprotect");   /* and d's is gone */
    pin_sweep(submits_now(), 1);
    { sigset_t cur; sigprocmask(SIG_BLOCK, NULL, &cur); if (sigismember(&cur, SIGSEGV) || sigismember(&cur, SIGBUS)) die("copy mark probe: the fault guard left SIGSEGV / SIGBUS blocked"); }
    if (g_ncopies == before + 4) die("copy mark probe: a recording copy whose control memory was reused was not released");
    if (g_ncopies != before + 2 || g_copy_drop_token != by_mark0 + 2)
        die("copy mark probe: %zu of 4 copies left (expected 2: the intact mark and the one without a mark)", g_ncopies - before);
    copy_touch(h[1], submits_now()); copy_touch(h[2], submits_now());   /* the two kept ones are still live recordings */
    munmap(gone, pg);
    h_nvnCommandBufferAddControlMemory(&b, ctl[1], sizeof ctl[1]); h_nvnCommandBufferAddControlMemory(&c, ctl[2], 48);
    for (int i = 0; i < 4; i++) h_nvnCommandBufferFinalize(all[i]);
    if (g_ncopies != before) die("copy mark probe: copy leak");
}
/* TOTK (2026-10-17): texture copies held by recordings go after two windows without a reference (the window a copy is
   made in counts as referenced), and not earlier: not while a live recording, the replay's current render targets or a
   recent recording (pinned in the last window) still refers to them. Negative 21 (render targets of recordings not
   marked) must fail here. */
void mtl_probe_pin_rt(const tex_t *t);   /* nvn_mtl.m: the replay's current colour target (NULL: none) */
void dm_nvn_probe_texture_pins(void) {
    {   /* in-place deletion keeps every remaining entry findable: 3,000 entries in 8,192 slots (clusters wrap around), half deleted at random */
        enum { N = 3000, CAP = 8192 }; static pin_t pins[N]; static pin_t *tab[CAP]; static uint8_t gone[N];
        memset(tab, 0, sizeof tab); memset(gone, 0, sizeof gone); uint64_t x = 0x9E3779B97F4A7C15ull;
        for (int i = 0; i < N; i++) { pins[i].t.serial = 0xfeed100000000000ull + (uint64_t)i * 977u; size_t j = pin_slot(pins[i].t.serial, CAP); while (tab[j]) j = (j + 1) & (CAP - 1); tab[j] = &pins[i]; }
        for (int r = 0; r < N / 2; r++) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17; int i = (int)(x % N); if (gone[i]) continue;
            size_t j = pin_slot(pins[i].t.serial, CAP); while (tab[j] != &pins[i]) { if (!tab[j]) die("pin probe: entry lost before deletion"); j = (j + 1) & (CAP - 1); }
            probe_delete(tab, CAP, j, home_serial); gone[i] = 1;
        }
        size_t left = 0; for (int k = 0; k < CAP; k++) left += tab[k] != NULL;
        for (int i = 0; i < N; i++) {
            size_t j = pin_slot(pins[i].t.serial, CAP); int found = 0;
            for (; tab[j]; j = (j + 1) & (CAP - 1)) if (tab[j] == &pins[i]) { found = 1; break; }
            if (found == gone[i]) die("pin probe: in-place deletion %s entry %d", gone[i] ? "kept a deleted" : "lost a remaining", i);
            left -= !gone[i];
        }
        if (left) die("pin probe: in-place deletion left stray entries");
    }
    const size_t pins0 = dm_nvn_pin_count();
    tex_t t[3]; memset(t, 0, sizeof t); for (int i = 0; i < 3; i++) t[i].serial = 0xfeed0000ull + (uint64_t)i;   /* serials no real texture has */
    NVNcommandBuffer ra, rb; uint8_t ctl_a[256] = {0}, ctl_b[256] = {0}, cmds[4096] = {0}; pool_t pool = {.mem = cmds};
    NVNcommandBuffer *both[] = {&ra, &rb}; uint8_t *ctl[] = {ctl_a, ctl_b};
    for (int i = 0; i < 2; i++) { h_nvnCommandBufferInitialize(both[i], NULL); h_nvnCommandBufferAddControlMemory(both[i], ctl[i], 256); h_nvnCommandBufferAddCommandMemory(both[i], (NVNmemoryPool *)&pool, 0, sizeof cmds); }
    const NVNtexture *c0 = (const NVNtexture *)&t[0], *c2 = (const NVNtexture *)&t[2];
    h_nvnCommandBufferBeginRecording(&ra); h_nvnCommandBufferSetRenderTargets(&ra, 1, &c0, NULL, (const NVNtexture *)&t[1], NULL); NVNcommandHandle ha = h_nvnCommandBufferEndRecording(&ra);
    h_nvnCommandBufferBeginRecording(&rb); h_nvnCommandBufferSetRenderTargets(&rb, 1, &c2, NULL, NULL, NULL); (void)h_nvnCommandBufferEndRecording(&rb);
    if (dm_nvn_pin_count() != pins0 + 3) die("pin probe: three copies expected, %zu", dm_nvn_pin_count() - pins0);
    h_nvnCommandBufferAddControlMemory(&rb, ctl_b, 256);   /* re-adding its control memory retires rb's recording: t[2]'s copy has no reference now */
    const uint64_t far = submits_now() + 10 * PIN_SWEEP_SUBMITS;   /* long after the recordings: none counts as recent */
    /* the window a copy is made in counts as referenced; it goes after two more windows without a reference */
    pin_sweep(far, 1); if (dm_nvn_pin_count() != pins0 + 3) die("pin probe: a copy went in the window it was made in");
    pin_sweep(far + 1, 1); if (dm_nvn_pin_count() != pins0 + 3) die("pin probe: a copy went after one window without a reference");
    pin_sweep(far + 2, 1);
    if (dm_nvn_pin_count() < pins0 + 2) die("pin probe: copies a live recording refers to were freed");
    if (dm_nvn_pin_count() > pins0 + 2) die("pin probe: the unreferenced copy was not freed after two windows without a reference");
    pin_sweep(far + 3, 1); pin_sweep(far + 4, 1); if (dm_nvn_pin_count() != pins0 + 2) die("pin probe: copies a live recording refers to were freed");
    const uint8_t *p = (const uint8_t *)(uintptr_t)ha; const p_set_rt *rt = NULL;
    for (;;) { op_hdr h; memcpy(&h, p, sizeof h); if (h.op == OP_END) break; if (h.op == OP_SET_RT) rt = (const void *)(p + 8); p += h.size; }
    if (!rt || !rt->color[0] || rt->color[0]->serial != t[0].serial || !rt->depth || rt->depth->serial != t[1].serial) die("pin probe: the live recording lost its targets");
    /* the replay's current render target keeps its copy after its recording is gone */
    mtl_probe_pin_rt(rt->color[0]);
    h_nvnCommandBufferAddControlMemory(&ra, ctl_a, 256);   /* retires ha */
    pin_sweep(far + 5, 1); pin_sweep(far + 6, 1); pin_sweep(far + 7, 1);
    if (dm_nvn_pin_count() != pins0 + 1) die("pin probe: %zu copies left, expected only the replay's render target", dm_nvn_pin_count() - pins0);
    mtl_probe_pin_rt(NULL);
    /* a copy pinned in the last window stays (a recording in progress may hold it) */
    h_nvnCommandBufferBeginRecording(&rb); h_nvnCommandBufferSetRenderTargets(&rb, 1, &c2, NULL, NULL, NULL); (void)h_nvnCommandBufferEndRecording(&rb);
    h_nvnCommandBufferAddControlMemory(&rb, ctl_b, 256);
    const uint64_t now = submits_now(); pin_sweep(now, 1); pin_sweep(now, 1); pin_sweep(now, 1);
    if (dm_nvn_pin_count() != pins0 + 2) die("pin probe: a recently pinned copy was freed (%zu left)", dm_nvn_pin_count() - pins0);
    pin_sweep(far + 8, 1); pin_sweep(far + 9, 1);
    if (dm_nvn_pin_count() != pins0) die("pin probe: %zu copies stayed after nothing referred to them", dm_nvn_pin_count() - pins0);
    h_nvnCommandBufferFinalize(&ra); h_nvnCommandBufferFinalize(&rb);
}
/* Compare the complete production recording and allocator accounting against
   the original per-record copier, including growth, nesting and source reuse. */
void dm_nvn_probe_inline_bulk(void) {
    int saved = atomic_load(&g_inline_bulk_on); unsigned checks = 0;
    const unsigned lengths[] = {0, 1, 7, 3000};
    size_t copies_before = g_ncopies; uint64_t bytes_before = g_copy_bytes;
    for (unsigned scenario = 0; scenario < sizeof lengths / sizeof *lengths; scenario++) {
        NVNcommandBuffer cb[4]; uint8_t control[4][256] = {{0}}, commands[4096] = {0};
        pool_t pool = {.mem = commands};
        for (unsigned i = 0; i < 4; i++) {
            h_nvnCommandBufferInitialize(&cb[i], NULL);
            h_nvnCommandBufferAddControlMemory(&cb[i], control[i], sizeof control[i]);
            h_nvnCommandBufferAddCommandMemory(&cb[i], (NVNmemoryPool *)&pool, 0, sizeof commands);
        }
        h_nvnCommandBufferBeginRecording(&cb[0]);
        uint64_t payload[17]; for (unsigned j = 0; j < 17; j++) payload[j] = 0x12340000u + j;
        for (unsigned j = 0; j < lengths[scenario]; j++) {
            h_nvnCommandBufferSetScissor(&cb[0], j, j + 1, j + 2, j + 3);
            if (j % 7 == 0) h_nvnCommandBufferUpdateUniformBuffer(&cb[0], 0x1000, sizeof payload, 0, (j % 17 + 1) * 8, payload);
        }
        NVNcommandHandle source = h_nvnCommandBufferEndRecording(&cb[0]);
        for (unsigned mode = 0; mode < 2; mode++) {
            atomic_store(&g_inline_bulk_on, mode);
            g_inline_bulk_negative = mode && scenario && getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 16;
            h_nvnCommandBufferBeginRecording(&cb[mode + 1]);
            h_nvnCommandBufferSetScissor(&cb[mode + 1], 91, 92, 93, 94);
            h_nvnCommandBufferCallCommands(&cb[mode + 1], 1, &source);
            h_nvnCommandBufferCopyCommands(&cb[mode + 1], 1, &source);
        }
        cmd_t *a = CB(&cb[1]), *b = CB(&cb[2]);
        size_t used = a->cur - a->seg;
        if ((size_t)(b->cur - b->seg) != used || memcmp(a->seg, b->seg, used)) die("inline bulk probe: copied bytes differ"); checks++;
        if (a->cmd_used != b->cmd_used || a->hw_used != b->hw_used || a->last_rec != b->last_rec) die("inline bulk probe: accounting differs"); checks++;
        // An operation after the call must still fix up its own hardware size.
        hw_fix(a, 12); hw_fix(b, 12);
        if (a->hw_used != b->hw_used || a->last_rec != b->last_rec) die("inline bulk probe: hardware fix differs"); checks++;
        NVNcommandHandle reference = h_nvnCommandBufferEndRecording(&cb[1]);
        NVNcommandHandle fast = h_nvnCommandBufferEndRecording(&cb[2]);
        h_nvnCommandBufferBeginRecording(&cb[3]);
        h_nvnCommandBufferCallCommands(&cb[3], 1, &fast);
        NVNcommandHandle nested = h_nvnCommandBufferEndRecording(&cb[3]);
        h_nvnCommandBufferAddControlMemory(&cb[0], control[0], sizeof control[0]);
        h_nvnCommandBufferAddControlMemory(&cb[2], control[2], sizeof control[2]);
        // source and intermediate fast handle are gone; nested bytes must survive.
        size_t full_size = copy_of(reference)->body_bytes + 16;
        if (memcmp((const void *)(uintptr_t)reference, (const void *)(uintptr_t)nested, full_size)) die("inline bulk probe: nested copy changed after source retirement"); checks++;
        for (unsigned i = 0; i < 4; i++) {
            h_nvnCommandBufferAddControlMemory(&cb[i], control[i], sizeof control[i]);
            h_nvnCommandBufferFinalize(&cb[i]);
        }
    }
    if (g_ncopies != copies_before || g_copy_bytes != bytes_before) die("inline bulk probe: copy leak"); checks++;
    g_inline_bulk_negative = 0; atomic_store(&g_inline_bulk_on, saved);
    LOG("inline bulk probe: %u byte/accounting/growth/nesting/lifetime checks passed", checks);
}
NVN(nvnCommandBufferSetDepthRange, void, NVNcommandBuffer *c, float n, float f) { *REC(c, OP_DEPTH_RANGE, p_depth_range) = (p_depth_range){n, f}; HW2(c, NVN2_DEPTH_RANGE); }
// TOTK: the replay keeps one scissor / depth range (index 0); other indices only matter to shaders that
// select a viewport index, so differing values there are reported instead of silently used.
NVN(nvnCommandBufferSetViewport, void, NVNcommandBuffer *c, int x, int y, int w, int h) { float v[4] = {(float)x, (float)y, (float)w, (float)h}; h_nvnCommandBufferSetViewports(c, 0, 1, v); }
NVN(nvnCommandBufferSetScissors, void, NVNcommandBuffer *c, int first, int n, const int *r) {
    if (first < 0 || n < 0 || first + n > 16) die("SetScissors first=%d n=%d", first, n);
    for (int i = 1; i < n; i++) if (memcmp(r + 4 * i, r, 16)) { static int once; if (!once++) LOG("【红】SetScissors: differing scissor %d ignored (single-scissor replay)", first + i); }
    if (first == 0 && n > 0) { h_nvnCommandBufferSetScissor(c, r[0], r[1], r[2], r[3]); HW2(c, (size_t)NVN2_SCISSOR * (size_t)n); }
}
NVN(nvnCommandBufferSetDepthRanges, void, NVNcommandBuffer *c, int first, int n, const float *r) {
    if (first < 0 || n < 0 || first + n > 16) die("SetDepthRanges first=%d n=%d", first, n);
    for (int i = 1; i < n; i++) if (memcmp(r + 2 * i, r, 8)) { static int once; if (!once++) LOG("【红】SetDepthRanges: differing range %d ignored (single-range replay)", first + i); }
    if (first == 0 && n > 0) { h_nvnCommandBufferSetDepthRange(c, r[0], r[1]); HW2(c, (size_t)NVN2_DEPTH_RANGE * (size_t)n); }
}
NVN(nvnCommandBufferSetDepthClamp, void, NVNcommandBuffer *c, uint32_t e) { REC(c, OP_DEPTH_CLAMP, p_flag)->value = B(e) != 0; HW2(c, NVN2_DEPTH_CLAMP); }
NVN(nvnCommandBufferSetRenderEnable, void, NVNcommandBuffer *c, uint32_t e) {
    if (cmdlog_on()) LOG("[cmd] F%llu SetRenderEnable %d", (unsigned long long)g_frame_pub, B(e) != 0);
    REC(c, OP_RENDER_ENABLE, p_flag)->value = B(e) != 0; HW2(c, NVN2_RENDER_ENABLE); }
// Conditional rendering (NVN SetRenderEnableConditional): rendering is enabled when the two NVNcounterData.counter values at
// addr / addr+16 compare equal (mode 0) or not equal (mode 1). TOTK gates most of its ClearColor commands with it: the CPU
// writes counter=1 to request a clear and the TIMESTAMP_TOP report issued right after the clear resets it to 0, so the
// clear runs exactly once. The replay evaluates it in GPU order (see cond_eval in nvn_mtl.m).
NVN(nvnCommandBufferSetRenderEnableConditional, void, NVNcommandBuffer *c, NVNconditionalRenderMode m, NVNbufferAddress a) {
    if (cmdlog_on()) { void *bf; uint64_t off; uint64_t x = 0, xt = 0, y = 0, yt = 0; int ok = mtl_addr(a, 32, &bf, &off);
        if (ok) { memcpy(&x, (const void *)(uintptr_t)a, 8); memcpy(&xt, (const void *)(uintptr_t)(a + 8), 8); memcpy(&y, (const void *)(uintptr_t)(a + 16), 8); memcpy(&yt, (const void *)(uintptr_t)(a + 24), 8); }
        LOG("[cmd] F%llu SetRenderEnableConditional mode=%d addr=%#llx mapped=%d x=%llu/%llu y=%llu/%llu", (unsigned long long)g_frame_pub, (int)m, (unsigned long long)a, ok,
            (unsigned long long)x, (unsigned long long)xt, (unsigned long long)y, (unsigned long long)yt); }
    if ((int)m != 0 && (int)m != 1) die("SetRenderEnableConditional: unknown mode %d", (int)m);
    p_render_cond *r = REC(c, OP_RENDER_COND, p_render_cond); r->mode = (int32_t)m; r->pad = 0; r->addr = a; HW2(c, NVN2_RENDER_ENABLE_COND);
}
// Rasterizer discard runs vertex work without rasterising; with no transform feedback that is the same as not drawing.
NVN(nvnCommandBufferSetRasterizerDiscard, void, NVNcommandBuffer *c, uint32_t e) { REC(c, OP_RASTER_DISCARD, p_flag)->value = B(e) != 0; HW2(c, NVN2_RASTER_DISCARD); }
/* TOTK diagnostic: TOTK_BINDPROG_LOG=<frame_lo>-<frame_hi> prints every BindProgram of those frames with the program object, its
   vertex-stage shader data address and the guest call chain (module+offset), so a program choice can be traced to game code. */
static uint64_t g_frame;
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);
static _Atomic int g_diag_env_once = -1;
static const char *bindprog_env(void) { return getenv("TOTK_BINDPROG_LOG"); }
static int diag_env_once_on(void) {
    int v = atomic_load_explicit(&g_diag_env_once, memory_order_relaxed);
    if (v < 0) {
        // On by default: the range is read once (getenv on every BindProgram cost 26 ms of CPU per second in the world,
        // 2026-10-21 Time Profiler). TOTK_DIAG_ENV_ONCE=0 or the diag_env_once flag brings back the per-call lookup.
        const char *e = getenv("TOTK_DIAG_ENV_ONCE"); int initial = -1;
        int desired = !(e && !strcmp(e, "0"));
        atomic_compare_exchange_strong(&g_diag_env_once, &initial, desired);
        v = atomic_load_explicit(&g_diag_env_once, memory_order_relaxed);
    }
    return v;
}
void nvn_diag_env_once_set(int v) {
    atomic_store_explicit(&g_diag_env_once, v != 0, memory_order_relaxed);
    LOG("[flag] diag_env_once = %d", v != 0);
}
static void bindprog_log(const prog_t *o, int stages) {
    static nvn_diag_range_cache range;
    static _Atomic unsigned lines;
    nvn_diag_range_value v = nvn_diag_range_get(&range, diag_env_once_on(), bindprog_env);
    uint64_t fr = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
    if (v.lo < 0 || (long)fr < v.lo || (long)fr > v.hi) return;
    if (atomic_load_explicit(&lines, memory_order_relaxed) >= 20000) return;
    if (atomic_fetch_add_explicit(&lines, 1, memory_order_relaxed) >= 20000) return;
    char b[700]; int n = snprintf(b, sizeof b, "[bindprog] frame=%llu mask=%#x prog=%p serial=%llu nstage=%u data0=%#llx ctl0=%p chain:", (unsigned long long)fr, stages, (const void *)o, (unsigned long long)(o ? o->serial : 0), o ? o->nstage : 0, o && o->nstage ? (unsigned long long)o->sd[0].data : 0ull, o && o->nstage ? o->sd[0].control : NULL);
    uint64_t *fp = __builtin_frame_address(0); uint64_t *sw = fp ? (uint64_t *)fp[0] : NULL;   /* our frame -> runtime_hle_switch frame record {guest fp, guest lr} */
    uint64_t gfp = sw ? sw[0] : 0, glr = sw ? sw[1] : 0;
    for (int d = 0; d < 8 && n < (int)sizeof b - 48; d++) {
        const char *nm; uint64_t off;
        if (runtime_module_offset(glr, &nm, &off)) n += snprintf(b + n, sizeof b - n, " %s+%#llx", nm, (unsigned long long)off); else n += snprintf(b + n, sizeof b - n, " %#llx", (unsigned long long)glr);
        if (!gfp || (gfp & 7)) break; uint64_t *f = (uint64_t *)(uintptr_t)gfp; glr = f[1]; gfp = f[0]; if (!glr) break;
    }
    LOG("%s", b);
}
NVN(nvnCommandBufferBindProgram, void, NVNcommandBuffer *c, const NVNprogram *p, int stages) {
#ifdef GAME_NS2   /* NVN2 task (0x40) and mesh (0x80) stage bits take the slots NVN1's tessellation stages have (3 and 4) */
    stages=(stages&~0xc0)|((stages&0x40)?8:0)|((stages&0x80)?16:0);
#endif
    *REC(c, OP_BIND_PROGRAM, p_bind_program) = (p_bind_program){(const prog_t *)p, stages};
    bindprog_log((const prog_t *)p, stages);
}
static void bind_state(NVNcommandBuffer *c, int kind, const void *st, size_t n) { p_bind_state *r = REC(c, OP_BIND_STATE, p_bind_state); r->kind = kind; memcpy(r->bytes, st, n); HW2(c, nvn2_state(kind)); }
NVN(nvnCommandBufferBindBlendState, void, NVNcommandBuffer *c, const NVNblendState *st) { bind_state(c, 0, st, sizeof(blend_st)); }
#ifdef GAME_SPLR
NVN(nvnCommandBufferSetAlphaRef, void, NVNcommandBuffer *c, float ref) { bind_state(c, 6, &ref, sizeof ref); }
#endif
NVN(nvnCommandBufferBindColorState, void, NVNcommandBuffer *c, const NVNcolorState *st) { bind_state(c, 1, st, sizeof(color_st)); }
NVN(nvnCommandBufferBindChannelMaskState, void, NVNcommandBuffer *c, const NVNchannelMaskState *st) { bind_state(c, 2, st, sizeof(chmask_st)); }
NVN(nvnCommandBufferBindMultisampleState, void, NVNcommandBuffer *c, const NVNmultisampleState *st) { bind_state(c, 3, st, sizeof(ms_st)); }
NVN(nvnCommandBufferBindPolygonState, void, NVNcommandBuffer *c, const NVNpolygonState *st) { bind_state(c, 4, st, sizeof(poly_st)); }
NVN(nvnCommandBufferBindDepthStencilState, void, NVNcommandBuffer *c, const NVNdepthStencilState *st) { bind_state(c, 5, st, sizeof(ds_st)); }
NVN(nvnCommandBufferBindVertexAttribState, void, NVNcommandBuffer *c, int n, const NVNvertexAttribState *st) {
    if (n < 0 || n > 16) { LOG("【红】BindVertexAttribState n=%d", n); return; }
    p_bind_vattr *r = RECN(c, OP_BIND_VATTR, p_bind_vattr, st, n); r->first = 0; r->n = n; memcpy(r->st, st, 4 * n); hw_fix(CB(c), HW_SIZE(68, nvn2_vattr(n)));   /* the driver always writes all 16 attribute formats (unused = disabled): 17 words */
}
NVN(nvnCommandBufferBindVertexStreamState, void, NVNcommandBuffer *c, int n, const NVNvertexStreamState *st) {
    if (n < 0 || n > 16) { LOG("【红】BindVertexStreamState n=%d", n); return; }
    p_bind_vstream *r = RECN(c, OP_BIND_VSTREAM, p_bind_vstream, st, n); r->first = 0; r->n = n; memcpy(r->st, st, 8 * n); hw_fix(CB(c), HW_SIZE(4 * (16 + (size_t)n), nvn2_vstream(n)));
}
NVN(nvnCommandBufferBindVertexBuffers, void, NVNcommandBuffer *c, int first, int n, const NVNbufferRange *rg) {
    if (n < 0 || first + n > 16) { LOG("【红】BindVertexBuffers first=%d n=%d", first, n); return; }
    p_bind_vbuf *r = RECN(c, OP_BIND_VBUF, p_bind_vbuf, r, n); r->first = first; r->n = n; memcpy(r->r, rg, sizeof *rg * n); hw_fix(CB(c), HW_SIZE(24 * (size_t)n, nvn2_vbuf(n)));
}
/* NVN2 task (6) and mesh (7) use our reserved stage slots 3 and 4. */
static inline NVNshaderStage st_host(NVNshaderStage st) { return (unsigned)st == 6 ? 3 : (unsigned)st == 7 ? 4 : st; }
NVN(nvnCommandBufferBindUniformBuffer, void, NVNcommandBuffer *c, NVNshaderStage st, int i, NVNbufferAddress a, size_t n) { st=st_host(st);
    *REC(c, OP_BIND_UBO, p_bind_buf) = (p_bind_buf){st, i, a, n}; hw_fix(CB(c), HW_SIZE(20, nvn2_ubo(st)));   /* CB_SIZE/ADDRESS (4 words) + CB_BIND (1) */
}
NVN(nvnCommandBufferBindUniformBuffers, void, NVNcommandBuffer *c, NVNshaderStage st, int first, int n, const NVNbufferRange *rg) { st=st_host(st);
    for (int i = 0; i < n; i++) { *REC(c, OP_BIND_UBO, p_bind_buf) = (p_bind_buf){st, first + i, rg[i].address, rg[i].size}; hw_fix(CB(c), HW_SIZE(20, nvn2_ubo_of(st, i))); }
}
NVN(nvnCommandBufferBindStorageBuffer, void, NVNcommandBuffer *c, NVNshaderStage st, int i, NVNbufferAddress a, size_t n) { st=st_host(st);
    *REC(c, OP_BIND_SSBO, p_bind_buf) = (p_bind_buf){st, i, a, n}; hw_fix(CB(c), HW_SIZE(20, nvn2_ssbo(st)));   /* macro 16 (1 word) + CB_DATA address/size (4) */
}
NVN(nvnCommandBufferBindStorageBuffers, void, NVNcommandBuffer *c, NVNshaderStage st, int first, int n, const NVNbufferRange *rg) { st=st_host(st);
    for (int i = 0; i < n; i++) { *REC(c, OP_BIND_SSBO, p_bind_buf) = (p_bind_buf){st, first + i, rg[i].address, rg[i].size}; hw_fix(CB(c), HW_SIZE(20, nvn2_ssbo_of(st, i))); }
}
/* DM_NVN_LIFELOG (totk_lifelog.h): one bound handle of a followed texture; for a deferred bind the logged id is the
   value at record time, the replay's "use" lines show the one resolved at submit. */
static void life_bind(NVNcommandBuffer *c, int op, int st, int slot, const uint64_t *hp, int deferred) {
    int id = (int)(*hp & 0xFFFFF); uint64_t ser = totk_life_reg_serial(id);
    if (!ser) return;
    uint64_t caller = guest_main_caller();
    totk_life_log("bind cb=%p %s%s st=%d slot=%d id=%d ser=%llu hp=%p caller=main+%#llx", (void *)c, op == OP_BIND_TEX ? "tex" : "img", deferred ? " deferred" : "",
                  st, slot, id, (unsigned long long)ser, (const void *)hp, (unsigned long long)caller);
    totk_life_cb_mark(c);
    /* DM_NVN_LIFELOG_WATCH=<main offset of a caller>: write-watch the handle that caller binds first (who stores it, when) */
    { static long want = -2; static int armed; if (want == -2) { const char *e = getenv("DM_NVN_LIFELOG_WATCH"); want = e ? strtol(e, NULL, 0) : -1; }
      if (want > 0 && !armed && caller == (uint64_t)want) { armed = 1; extern void runtime_watch_set(uintptr_t addr, size_t len);
          totk_life_log("watching the handle at %p bound by main+%#lx (id=%d)", (const void *)hp, want, id); runtime_watch_set((uintptr_t)hp, 8); } }
    /* the game's call chain of the first bind per (command buffer, slot): which code picks the handle */
    static const void *chained[32][2]; static int nchained; static pthread_mutex_t chain_mu = PTHREAD_MUTEX_INITIALIZER; int fresh = 0;
    pthread_mutex_lock(&chain_mu);
    { int j = 0; while (j < nchained && !(chained[j][0] == (const void *)c && chained[j][1] == (const void *)(intptr_t)slot)) j++;
      if (j == nchained && nchained < 32) { chained[nchained][0] = c; chained[nchained][1] = (const void *)(intptr_t)slot; nchained++; fresh = 1; } }
    pthread_mutex_unlock(&chain_mu);
    if (fresh) { char w[64]; snprintf(w, sizeof w, "[life] bind chain cb=%p slot=%d", (void *)c, slot); guest_chain(w); }
}
static void bind_handles_rec(NVNcommandBuffer *c, int op, int st, int first, int n, const uint64_t *h, int deferred) {
    st=st_host(st);
    if (n < 0 || n > 32) { LOG("【红】绑定句柄数 %d", n); return; }
    p_bind_handles *r = RECN(c, op, p_bind_handles, h, n); r->stage = st; r->first = first; r->n = n; r->pad_ = 0;
    r->src = deferred ? (uint64_t)(uintptr_t)h : 0; memcpy(r->h, h, 8 * n);
    if (atomic_load_explicit(&g_ncbpool, memory_order_acquire)) {   // a command buffer that bound a pool other than the first: its IDs into that pool's part of the table (texture ID bits 0-19, sampler ID from bit 20)
        int tb = 0, sb = 0, nc = atomic_load_explicit(&g_ncbpool, memory_order_acquire);
        for (int i = 0; i < nc; i++) if (g_cbpool[i].cmd == (const void *)c) { tb = atomic_load_explicit(&g_cbpool[i].tb, memory_order_relaxed); sb = atomic_load_explicit(&g_cbpool[i].sb, memory_order_relaxed); break; }
        if ((tb || sb) && deferred) { static _Atomic int said; if (!atomic_exchange(&said, 1)) LOG("【红】延迟绑定的句柄在提交时才读：非首个描述符池的编号偏移还没加到它们上"); }
        for (int i = 0; i < n && (tb || sb) && !deferred; i++) {
            uint64_t v = r->h[i], tid = v & 0xfffff, sid = v >> 20;
            if (op == OP_BIND_SAMP) { if (sid) r->h[i] = (sid + (uint64_t)sb) << 20; }
            else { if (tid) tid += (uint64_t)tb; if (sid && op == OP_BIND_TEX) sid += (uint64_t)sb; r->h[i] = tid | sid << 20; }
        }
    }
    if (totk_life_on() && (op == OP_BIND_TEX || op == OP_BIND_IMG)) for (int k = 0; k < n; k++) life_bind(c, op, st, first + k, h + k, deferred);
    hw_fix(CB(c), HW_SIZE(16 + 4 * (size_t)n, nvn2_handles(st, n)));   /* macro 7 + method 0x1a2c + CB_POS and one 32-bit handle word per binding (64-bit handles: callers override with 16 + 8n) */
}
static void bind_handles(NVNcommandBuffer *c, int op, int st, int first, int n, const uint64_t *h) { bind_handles_rec(c, op, st, first, n, h, 0); }
/* NVN 55 *Deferred binds (totk_nvn_ext.c): the original driver (sdk+0x46cc00 BindTexturesDeferred) only writes a control
   token {0x17, stage, first, count} and the pointer to the game's handle array; the handles are read when the command
   buffer is submitted. The game relies on that: material command buffers are recorded first and their handle tables
   are filled before the submit. Reading the handles at record time bound the textures registered two frames earlier;
   when the game moved a render target (the linear depth) to other memory, materials, lighting and fog read the old
   memory for two frames: objects flickered and the ground showed through while the camera moved (2026-10-15).
   hw_bytes: command bytes reported for the plain variant (resource heaps are sized from them, keep them unchanged). */
void nvn_bind_handles_deferred(NVNcommandBuffer *c, int op, int st, int first, int n, const uint64_t *h, size_t hw_bytes) {
    bind_handles_rec(c, op, st, first, n, h, 1);
    if (hw_bytes && n >= 0 && n <= 32) hw_fix(CB(c), hw_bytes);
    if (n >= 0 && n <= 32) HW2(c, 0);   /* the Switch 2 driver: 16 bytes of control memory, no command memory */
}
static _Atomic int g_def_on = -1;                   // TOTK_DEFERRED_BINDS=0 / runtime flag "deferred 0": keep the record-time handles (A/B)
static _Atomic uint64_t g_def_n, g_def_changed, g_def_logged, g_def_ns;
void nvn_set_deferred_binds(int on) { atomic_store(&g_def_on, on); LOG("[flag] deferred = %d", on); }
static void resolve_deferred(const uint8_t *p, int depth) {   // read the handles of every deferred bind in a submitted recording
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.size < 8 || (h.size & 7) || h.op >= OP_COUNT_) die("corrupt recording at %p while resolving deferred binds (op %u size %u)", (const void *)p, h.op, h.size);
        if (h.op == OP_END) return;
        if (h.op == OP_JUMP) { memcpy(&p, p + 8, 8); continue; }
        if (h.op == OP_CALL) { uint64_t t; memcpy(&t, p + 8, 8); if (depth >= 16) die("deferred bind resolution: call depth over 16"); resolve_deferred((const uint8_t *)(uintptr_t)t, depth + 1); }
        else if (h.op == OP_BIND_TEX || h.op == OP_BIND_IMG || h.op == OP_BIND_SAMP) {
            p_bind_handles *b = (p_bind_handles *)(uintptr_t)(p + 8);
            if (b->src && b->n > 0 && b->n <= 32) {
                uint64_t cur[32]; memcpy(cur, (const void *)(uintptr_t)b->src, 8 * (size_t)b->n);
                atomic_fetch_add_explicit(&g_def_n, 1, memory_order_relaxed);
                if (memcmp(cur, b->h, 8 * (size_t)b->n)) {
                    if (atomic_fetch_add_explicit(&g_def_logged, 1, memory_order_relaxed) < 6) LOG("[nvn] 延迟绑定在提交时读到新句柄：阶段 %d 槽 %d 起，录制时 %#llx → 提交时 %#llx", b->stage, b->first, (unsigned long long)b->h[0], (unsigned long long)cur[0]);
                    atomic_fetch_add_explicit(&g_def_changed, 1, memory_order_relaxed);
                    memcpy(b->h, cur, 8 * (size_t)b->n);
                }
            }
        }
        p += h.size;
    }
}
// 图像（可写贴图）：句柄 = 贴图池号（GetImageHandle 原样返回；游戏不调 RegisterImage，图像与贴图共用登记）
// Image (writable texture): handle = texture pool index (GetImageHandle returns it as-is; the game does not call RegisterImage, images and textures share registration)
NVN(nvnCommandBufferBindImages, void, NVNcommandBuffer *c, NVNshaderStage st, int first, int n, const NVNimageHandle *h) {
    bind_handles(c, OP_BIND_IMG, st, first, n, (const uint64_t *)h); if (n >= 0 && n <= 32) hw_fix(CB(c), HW_SIZE(16 + 8 * (size_t)n, nvn2_handles(st, n)));
}
NVN(nvnCommandBufferBindSeparateTextures, void, NVNcommandBuffer *c, NVNshaderStage st, int first, int n, const NVNseparateTextureHandle *h) {
    bind_handles(c, OP_BIND_TEX, st, first, n, (const uint64_t *)h); if (n >= 0 && n <= 32) hw_fix(CB(c), HW_SIZE(16 + 8 * (size_t)n, nvn2_handles(st, n)));
}
NVN(nvnCommandBufferBindSeparateSamplers, void, NVNcommandBuffer *c, NVNshaderStage st, int first, int n, const NVNseparateSamplerHandle *h) {
    bind_handles(c, OP_BIND_SAMP, st, first, n, (const uint64_t *)h); if (n >= 0 && n <= 32) hw_fix(CB(c), HW_SIZE(16 + 8 * (size_t)n, nvn2_handles(st, n)));
}
NVN(nvnCommandBufferBindSeparateSampler, void, NVNcommandBuffer *c, NVNshaderStage st, int i, NVNseparateSamplerHandle h) {
    bind_handles(c, OP_BIND_SAMP, st, i, 1, &h.value); hw_fix(CB(c), HW_SIZE(24, nvn2_handle(st)));
}
// TOTK: combined texture handles share the texture slots with separate textures (sampler id in bits 20+).
NVN(nvnCommandBufferBindTexture, void, NVNcommandBuffer *c, NVNshaderStage st, int i, NVNtextureHandle h) { uint64_t v = h; bind_handles(c, OP_BIND_TEX, st, i, 1, &v); HW2(c, nvn2_handle(st)); }
NVN(nvnCommandBufferBindTextures, void, NVNcommandBuffer *c, NVNshaderStage st, int first, int n, const NVNtextureHandle *h) { bind_handles(c, OP_BIND_TEX, st, first, n, (const uint64_t *)h); }
NVN(nvnCommandBufferBindImage, void, NVNcommandBuffer *c, NVNshaderStage st, int i, NVNimageHandle h) { uint64_t v = h; bind_handles(c, OP_BIND_IMG, st, i, 1, &v); hw_fix(CB(c), HW_SIZE(24, nvn2_image(st))); }
NVN(nvnCommandBufferBindSeparateTexture, void, NVNcommandBuffer *c, NVNshaderStage st, int i, NVNseparateTextureHandle h) { bind_handles(c, OP_BIND_TEX, st, i, 1, &h.value); hw_fix(CB(c), HW_SIZE(24, nvn2_handle(st))); }
NVN(nvnCommandBufferBindVertexBuffer, void, NVNcommandBuffer *c, int i, NVNbufferAddress a, size_t n) { NVNbufferRange r = {a, n}; h_nvnCommandBufferBindVertexBuffers(c, i, 1, &r); }
/* CPU-only regression: deferred binds take the handles the game's array holds at submit, also through CallCommands;
   immediate binds keep the recorded value. TOTK_PROBE_NEGATIVE=1 skips the submit-time read and must fail. */
void dm_nvn_probe_deferred_binds(void) {
    typedef void (*bind_fn)(NVNcommandBuffer *, NVNshaderStage, int, int, const NVNtextureHandle *);
    bind_fn deferred = (bind_fn)nvn_lookup("nvnCommandBufferBindTexturesDeferred");
    if (!deferred) die("deferred probe: nvnCommandBufferBindTexturesDeferred not exported");
    NVNcommandBuffer cb, caller;
    uint8_t control[2][256] = {{0}}, commands[4096] = {0};
    pool_t pool = {.mem = commands};
    NVNcommandBuffer *buffers[] = {&cb, &caller};
    for (unsigned i = 0; i < 2; i++) {
        h_nvnCommandBufferInitialize(buffers[i], NULL);
        h_nvnCommandBufferAddControlMemory(buffers[i], control[i], sizeof control[i]);
        h_nvnCommandBufferAddCommandMemory(buffers[i], (NVNmemoryPool *)&pool, 0, sizeof commands);
    }
    NVNtextureHandle table[2] = {0x10200001, 0x10200002}, immediate = 0x10200003;
    h_nvnCommandBufferBeginRecording(&cb);
    deferred(&cb, NVN_SHADER_STAGE_FRAGMENT, 4, 2, table);          /* the game fills the table later */
    h_nvnCommandBufferBindTextures(&cb, NVN_SHADER_STAGE_FRAGMENT, 6, 1, &immediate);
    NVNcommandHandle hd = h_nvnCommandBufferEndRecording(&cb);
    h_nvnCommandBufferBeginRecording(&caller);
    h_nvnCommandBufferCallCommands(&caller, 1, &hd);
    NVNcommandHandle hc = h_nvnCommandBufferEndRecording(&caller);
    table[0] = 0x10200011; table[1] = 0x10200012; immediate = 0x10200013;   /* written after recording, before submit */
    int negative = getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 1;   /* other numbers are later checks of probe-gfx */
    for (unsigned k = 0; k < 2; k++) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)(k ? hc : hd);
        if (!negative) resolve_deferred(p, 0);
        unsigned seen = 0;
        for (;;) {
            op_hdr h; memcpy(&h, p, sizeof h);
            if (h.op == OP_END) break;
            if (h.op == OP_BIND_TEX) {
                const p_bind_handles *b = (const p_bind_handles *)(p + 8);
                if (b->first == 4 && (b->n != 2 || b->h[0] != 0x10200011 || b->h[1] != 0x10200012)) die("deferred probe: %s bind kept the record-time handles %#llx %#llx", k ? "called" : "direct", (unsigned long long)b->h[0], (unsigned long long)b->h[1]);
                if (b->first == 6 && b->h[0] != 0x10200003) die("deferred probe: immediate bind changed after recording");
                seen++;
            }
            p += h.size;
        }
        if (seen != 2) die("deferred probe: %u binds in the %s recording, expected 2", seen, k ? "called" : "direct");
    }
    h_nvnCommandBufferAddControlMemory(&cb, control[1], sizeof control[1]);
    h_nvnCommandBufferAddControlMemory(&caller, control[0], sizeof control[0]);
    h_nvnCommandBufferFinalize(&cb); h_nvnCommandBufferFinalize(&caller);
}
NVN(nvnCommandBufferSetStencilValueMask, void, NVNcommandBuffer *c, NVNface f, int m) { *REC(c, OP_STENCIL, p_stencil) = (p_stencil){f, m, 0, 0, 0}; HW2(c, nvn2_stencil(f)); }
NVN(nvnCommandBufferSetStencilMask, void, NVNcommandBuffer *c, NVNface f, int m) { *REC(c, OP_STENCIL, p_stencil) = (p_stencil){f, 0, m, 0, 1}; HW2(c, nvn2_stencil(f)); }
NVN(nvnCommandBufferSetStencilRef, void, NVNcommandBuffer *c, NVNface f, int v) { *REC(c, OP_STENCIL, p_stencil) = (p_stencil){f, 0, 0, v, 2}; HW2(c, nvn2_stencil(f)); }
NVN(nvnCommandBufferSetPolygonOffsetClamp, void, NVNcommandBuffer *c, float fa, float un, float cl) {
    *REC(c, OP_POLY_OFFSET, p_poly_offset) = (p_poly_offset){fa, un, cl}; HW2(c, NVN2_POLYGON_OFFSET);
}
NVN_NOPROTO(nvnCommandBufferDrawMeshTasksIndirect, void, NVNcommandBuffer *c, NVNbufferAddress indirect) { record_draw(c, &(p_draw){.prim=0x40,.count=1,.instances=1,.ind=indirect}, NULL); HW2(c, NVN2_DRAW_MESH_TASKS_INDIRECT); }
/* Metal has no NVN per-tile fragment shading-rate image. The Mac backend
   evaluates every covered pixel at full rate, preserving full rendering quality
   rather than reducing resolution. This is a performance difference from NVN
   coarse shading; rasterization-rate maps would warp target coordinates. */
NVN_NOPROTO(nvnCommandBufferBindShadingRateImage, void, NVNcommandBuffer *c, const void *view, const void *texture) {
    (void)c; (void)view; (void)texture;
    static int once; if(!once++) LOG("[nvn] shading-rate images: Metal evaluates every covered pixel at full rate");
}
NVN_NOPROTO(nvnCommandBufferShadingRateImagePalette, void, NVNcommandBuffer *c, int first, int count, const void *entries) {
    (void)c; (void)first; (void)count; (void)entries;
}
NVN_NOPROTO(nvnCommandBufferSetShadingRatePaletteMode, void, NVNcommandBuffer *c, int mode) { (void)c; (void)mode; }
NVN_NOPROTO(nvnCommandBufferDrawMeshTasks, void, NVNcommandBuffer *c, int first, int count) { record_draw(c, &(p_draw){.prim=0x40,.first=first,.count=count,.instances=1}, NULL); HW2(c, NVN2_DRAW_MESH_TASKS); }
NVN(nvnCommandBufferDrawArrays, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, int first, int n) { record_draw(c, &(p_draw){pr, first, n, 0, 1}, NULL); HW2(c, NVN2_DRAW_ARRAYS); }
NVN(nvnCommandBufferDrawArraysInstanced, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, int first, int n, int bi, int inst) {
    if (inst <= 0) return;   // NVN: zero instances draw nothing
    record_draw(c, &(p_draw){pr, first, n, bi, inst}, NULL); HW2(c, nvn2_draw_arrays_instanced(bi));
}
NVN(nvnCommandBufferDrawElements, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, NVNindexType it, int n, NVNbufferAddress ib) {
    record_draw(c, NULL, &(p_draw_idx){pr, it, n, 0, 0, 1, ib}); hw_fix(CB(c), HW_SIZE(48, NVN2_DRAW_ELEMENTS));
}
NVN(nvnCommandBufferDrawElementsBaseVertex, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, NVNindexType it, int n, NVNbufferAddress ib, int bv) {
    record_draw(c, NULL, &(p_draw_idx){pr, it, n, bv, 0, 1, ib}); hw_fix(CB(c), HW_SIZE(44, nvn2_draw_base_vertex(bv)));
}
/* Indirect: the 20-byte record at ind is NVN's DrawElementsIndirectData {count, instances, first index, base vertex, base
   instance}, Metal's MTLDrawIndexedPrimitivesIndirectArguments; the GPU reads it when the draw runs, so a record an earlier
   pass wrote this frame is seen (Donkey Kong Bananza's terrain: seedds/nxnative's game note). nvn_mtl.m draw_inner. */
/* The non-indexed form: the 16-byte record at ind is NVN's DrawArraysIndirectData {count, instances, first vertex, base
   instance}, Metal's MTLDrawPrimitivesIndirectArguments (nvn_mtl.m draw_inner). Pokemon Pokopia calls it; seedds/nxnative
   records it the same way (MIT). */
NVN(nvnCommandBufferDrawArraysIndirect, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, NVNbufferAddress ind) {
    record_draw(c, &(p_draw){pr, 0, 0, 0, 1, 0, ind}, NULL); hw_fix(CB(c), HW_SIZE(40, NVN2_DRAW_ARRAYS_INDIRECT));
}
NVN(nvnCommandBufferDrawElementsIndirect, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, NVNindexType it, NVNbufferAddress ib, NVNbufferAddress ind) {
    record_draw(c, NULL, &(p_draw_idx){pr, it, 0, 0, 0, 1, ib, ind}); hw_fix(CB(c), HW_SIZE(48, NVN2_DRAW_ELEMENTS_INDIRECT));
}
#ifdef GAME_NS2
/* NVN2 push constants: (command buffer, a word seen 0, byte offset, size, data); from seedds/nxnative a7bd05f4 (MIT).
   Bananza's upscaler pushes (1 / w, 1 / h, w, h) of its target for its graphics passes and two integer rectangles for its
   compute network. Replayed into the host's block, bound where a shader reads c[24] (nvn_mtl.m encode_args). */
static void push_const(NVNcommandBuffer *c, int compute, uint64_t w, uint64_t off, uint64_t n, const void *data) {
    if (w) { static int once; if (!once++) LOG("[RED] push constants with the word before the offset %#llx: its meaning is not known", (unsigned long long)w); }
    if (off + n > NVN_PUSH_SIZE || !data) { static int k; if (k++ < 8) LOG("[RED] push constants at %#llx + %#llx: beyond the host's %#x-byte block, dropped", (unsigned long long)off, (unsigned long long)n, NVN_PUSH_SIZE); return; }
    p_push_const *r = RECN(c, OP_PUSH_CONST, p_push_const, data, n); r->compute = (uint16_t)compute; r->offset = (uint16_t)off; r->size = (uint32_t)n; memcpy(r->data, data, n);
    HW2(c, compute ? 0 : nvn2_push_graphics(n));
}
NVN_NOPROTO(nvnCommandBufferPushGraphicsConstants, void, NVNcommandBuffer *c, uint64_t w, uint64_t off, uint64_t n, const void *data) { push_const(c, 0, w, off, n, data); }
NVN_NOPROTO(nvnCommandBufferPushComputeConstants, void, NVNcommandBuffer *c, uint64_t w, uint64_t off, uint64_t n, const void *data) { push_const(c, 1, w, off, n, data); }
#endif
NVN(nvnCommandBufferDrawElementsInstanced, void, NVNcommandBuffer *c, NVNdrawPrimitive pr, NVNindexType it, int n, NVNbufferAddress ib,
    int bv, int bi, int inst) {
    record_draw(c, NULL, &(p_draw_idx){pr, it, n, bv, bi, inst, ib}); hw_fix(CB(c), HW_SIZE(44, nvn2_draw_elements_instanced(bv, bi)));   /* assumed: same 6-parameter draw macro as the base-vertex form (unverified) */
}
NVN(nvnCommandBufferDispatchCompute, void, NVNcommandBuffer *c, int x, int y, int z) {
    // 跳板是尾跳（br），这里的返回地址就是游戏里的调用点
    // The thunk is a tail jump (br), so the return address here is the call site in the game
    *REC(c, OP_DISPATCH, p_dispatch) = (p_dispatch){x, y, z, (uint64_t)__builtin_return_address(0), 0}; HW2(c, 0);
}
NVN(nvnCommandBufferDispatchComputeIndirect, void, NVNcommandBuffer *c, NVNbufferAddress indirect) {
    *REC(c, OP_DISPATCH, p_dispatch) = (p_dispatch){.caller=(uint64_t)__builtin_return_address(0), .indirect=indirect}; HW2(c, 0);
}
NVN(nvnCommandBufferBarrier, void, NVNcommandBuffer *c, int bits) { *(int32_t *)rec(c, OP_BARRIER, 8) = bits; HW2(c, nvn2_barrier(bits)); }
NVN(nvnCommandBufferClearBuffer, void, NVNcommandBuffer *c, NVNbufferAddress address, size_t size, uint32_t value) {
    if ((address | size) & 3) { LOG("[RED] ClearBuffer range must be word aligned"); mng_abort("exit-clear-align", "ClearBuffer's range is not word aligned"); }
    uint64_t *r = rec(c, OP_CLEAR_BUF, 24); r[0] = address; r[1] = size; r[2] = value; HW2(c, NVN2_CLEAR_BUFFER);
}
NVN(nvnCommandBufferSetTexturePool, void, NVNcommandBuffer *c, const NVNtexturePool *p) {
    { static _Atomic int on = -1; static _Atomic int left = 20; static _Atomic(const void *) last; int v = atomic_load_explicit(&on, memory_order_relaxed); if (v < 0) { v = getenv("TOTK_BIND_TRACE") != NULL; atomic_store_explicit(&on, v, memory_order_relaxed); }   // diagnostic: changes of the bound texture pool
      if (v && p != atomic_load_explicit(&last, memory_order_relaxed) && atomic_fetch_sub_explicit(&left, 1, memory_order_relaxed) > 0) { atomic_store_explicit(&last, p, memory_order_relaxed); LOG("[pool] F%llu SetTexturePool %p (%d descriptors)", (unsigned long long)__atomic_load_n(&g_frame, __ATOMIC_RELAXED), (const void *)p, p ? ((const dpool_t *)p)->n : 0); } }
    REC(c, OP_SET_TEX_POOL, p_set_pool)->pool = (const dpool_t *)p; HW2(c, 0); cb_pool_set(c, 1, dpool_base(g_tpb, &g_ntpb, p)); }
NVN(nvnCommandBufferSetSamplerPool, void, NVNcommandBuffer *c, const NVNsamplerPool *p) { REC(c, OP_SET_SAMP_POOL, p_set_pool)->pool = (const dpool_t *)p; HW2(c, 0); cb_pool_set(c, 0, dpool_base(g_spb, &g_nspb, p)); }

NVN(nvnCommandBufferCopyBufferToTexture, void, NVNcommandBuffer *c, NVNbufferAddress src, const NVNtexture *t, const NVNtextureView *v,
    const NVNcopyRegion *r, int flags) {
    p_copy_b2t *o = REC(c, OP_COPY_B2T, p_copy_b2t); o->src = src; o->tex = tex_pin(c, t); copy_view(&o->view, &o->has_view, v); o->r = *r; o->flags = flags;
}
NVN(nvnCommandBufferCopyTextureToBuffer, void, NVNcommandBuffer *c, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r,
    NVNbufferAddress dst, int flags) {
    p_copy_b2t *o = REC(c, OP_COPY_T2B, p_copy_b2t); o->src = dst; o->tex = tex_pin(c, t); copy_view(&o->view, &o->has_view, v); o->r = *r; o->flags = flags;
}
// 用给定值清贴图区域（浮点 / 无符号整数两版；mask = 通道写掩码）
// Clear a texture region with the given value (float / unsigned integer versions; mask = channel write mask)
NVN(nvnCommandBufferClearTexture, void, NVNcommandBuffer *c, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r, const float *rgba, int mask) {
    p_clear_tex *o = REC(c, OP_CLEAR_TEX, p_clear_tex); o->tex = tex_pin(c, t); copy_view(&o->view, &o->has_view, v); o->r = *r; o->mask = mask; o->is_uint = 0; memcpy(o->c.f, rgba, 16);
}
NVN(nvnCommandBufferClearTextureui, void, NVNcommandBuffer *c, const NVNtexture *t, const NVNtextureView *v, const NVNcopyRegion *r, const uint32_t *rgba, int mask) {
    p_clear_tex *o = REC(c, OP_CLEAR_TEX, p_clear_tex); o->tex = tex_pin(c, t); copy_view(&o->view, &o->has_view, v); o->r = *r; o->mask = mask; o->is_uint = 1; memcpy(o->c.u, rgba, 16);
}
NVN(nvnCommandBufferCopyTextureToTexture, void, NVNcommandBuffer *c, const NVNtexture *s, const NVNtextureView *sv, const NVNcopyRegion *sr,
    const NVNtexture *d, const NVNtextureView *dv, const NVNcopyRegion *dr, int flags) {
    p_copy_t2t *o = REC(c, OP_COPY_T2T, p_copy_t2t); o->src = tex_pin(c, s); o->dst = tex_pin(c, d);
    copy_view(&o->sv, &o->has_sv, sv); copy_view(&o->dv, &o->has_dv, dv); o->sr = *sr; o->dr = *dr; o->flags = flags;
}
NVN(nvnCommandBufferSetCopyRowStride, void, NVNcommandBuffer *c, ptrdiff_t st) { *REC(c, OP_COPY_STRIDE, p_copy_stride) = (p_copy_stride){st, 0, 0}; HW2(c, 0); }
/* The bytes between the 2D images of a 3D texture or an array copied to or from a buffer (0 = rows x row stride, packed);
   Pokemon Pokopia calls it (seedds/nxnative records it the same way, MIT). nvn_mtl.m copy_b2t / copy_t2b. */
NVN(nvnCommandBufferSetCopyImageStride, void, NVNcommandBuffer *c, ptrdiff_t st) { *REC(c, OP_COPY_STRIDE, p_copy_stride) = (p_copy_stride){st, 1, 0}; HW2(c, 0); }
NVN(nvnCommandBufferSetBlendColor, void, NVNcommandBuffer *c, const float *v) { memcpy(REC(c, OP_BLEND_COLOR, p_blend_color)->rgba, v, 16); HW2(c, NVN2_BLEND_COLOR); }

// ---------- 状态对象：就地打包（nvn_obj.h） ----------
// ---------- State objects: packed in place (nvn_obj.h) ----------
#define ST(T, x) ((T *)(x))
NVN(nvnBlendStateSetDefaults, void, NVNblendState *s) { *ST(blend_st, s) = (blend_st){0, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_EQUATION_ADD, NVN_BLEND_EQUATION_ADD}; }
NVN(nvnBlendStateSetBlendTarget, void, NVNblendState *s, int t) { ST(blend_st, s)->target = t; }
NVN(nvnBlendStateSetBlendFunc, void, NVNblendState *s, NVNblendFunc sr, NVNblendFunc dr, NVNblendFunc sa, NVNblendFunc da) {
    blend_st *o = ST(blend_st, s); o->src_rgb = sr; o->dst_rgb = dr; o->src_a = sa; o->dst_a = da;
}
NVN(nvnBlendStateSetBlendEquation, void, NVNblendState *s, NVNblendEquation er, NVNblendEquation ea) { ST(blend_st, s)->eq_rgb = er; ST(blend_st, s)->eq_a = ea; }
NVN(nvnColorStateSetDefaults, void, NVNcolorState *s) { *ST(color_st, s) = (color_st){0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; }
NVN(nvnColorStateSetBlendEnable, void, NVNcolorState *s, int i, uint32_t en) {
    color_st *o = ST(color_st, s); if (i < 0 || i > 7) return;
    o->blend_en = B(en) ? (o->blend_en | 1u << i) : (o->blend_en & ~(1u << i));
}
NVN(nvnChannelMaskStateSetDefaults, void, NVNchannelMaskState *s) { ST(chmask_st, s)->mask = 0xffffffffu; }
NVN(nvnChannelMaskStateSetChannelMask, void, NVNchannelMaskState *s, int i, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    if (i < 0 || i > 7) return;
    uint32_t m = (B(r) ? 1 : 0) | (B(g) ? 2 : 0) | (B(b) ? 4 : 0) | (B(a) ? 8 : 0);
    chmask_st *o = ST(chmask_st, s); o->mask = (o->mask & ~(0xfu << (4 * i))) | m << (4 * i);
}
NVN(nvnMultisampleStateSetDefaults, void, NVNmultisampleState *s) { memset(s, 0, sizeof(ms_st)); ST(ms_st, s)->enable = 1; }
NVN(nvnMultisampleStateSetMultisampleEnable, void, NVNmultisampleState *s, uint32_t e) { ST(ms_st, s)->enable = B(e) != 0; }
NVN(nvnMultisampleStateSetSamples, void, NVNmultisampleState *s, int n) { ST(ms_st, s)->samples = (uint8_t)n; }
NVN(nvnMultisampleStateSetAlphaToCoverageEnable, void, NVNmultisampleState *s, uint32_t e) { ST(ms_st, s)->a2c = B(e) != 0; }
NVN(nvnMultisampleStateSetSampleLocationsEnable, void, NVNmultisampleState *s, uint32_t e) { ST(ms_st, s)->sl_en = B(e) != 0; }
NVN(nvnMultisampleStateSetSampleLocations, void, NVNmultisampleState *s, int start, int n, const float *v) { (void)s; (void)start; (void)n; (void)v; }
NVN(nvnPolygonStateSetDefaults, void, NVNpolygonState *s) { *ST(poly_st, s) = (poly_st){NVN_FACE_NONE, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; }
NVN(nvnPolygonStateSetCullFace, void, NVNpolygonState *s, NVNface f) { ST(poly_st, s)->cull = f; }
NVN(nvnPolygonStateSetFrontFace, void, NVNpolygonState *s, NVNfrontFace f) { ST(poly_st, s)->front = f; }
NVN(nvnPolygonStateSetPolygonMode, void, NVNpolygonState *s, NVNpolygonMode m) { ST(poly_st, s)->mode = m; }
NVN(nvnPolygonStateSetPolygonOffsetEnables, void, NVNpolygonState *s, int e) { ST(poly_st, s)->offset_en = e; }
NVN(nvnDepthStencilStateSetDefaults, void, NVNdepthStencilState *s) {
    *ST(ds_st, s) = (ds_st){0, 1, NVN_DEPTH_FUNC_LESS, 0, NVN_STENCIL_FUNC_ALWAYS, NVN_STENCIL_FUNC_ALWAYS,
                            NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP};
}
NVN(nvnDepthStencilStateSetDepthTestEnable, void, NVNdepthStencilState *s, uint32_t e) { ST(ds_st, s)->dt = B(e) != 0; }
NVN(nvnDepthStencilStateSetDepthWriteEnable, void, NVNdepthStencilState *s, uint32_t e) { ST(ds_st, s)->dw = B(e) != 0; }
NVN(nvnDepthStencilStateSetDepthFunc, void, NVNdepthStencilState *s, NVNdepthFunc f) { ST(ds_st, s)->df = f; }
NVN(nvnDepthStencilStateSetStencilTestEnable, void, NVNdepthStencilState *s, uint32_t e) { ST(ds_st, s)->st = B(e) != 0; }
NVN(nvnDepthStencilStateSetStencilFunc, void, NVNdepthStencilState *s, NVNface f, NVNstencilFunc fn) {
    ds_st *o = ST(ds_st, s); if (f & NVN_FACE_FRONT) o->sf_f = fn; if (f & NVN_FACE_BACK) o->sf_b = fn;
}
NVN(nvnDepthStencilStateSetStencilOp, void, NVNdepthStencilState *s, NVNface f, NVNstencilOp fail, NVNstencilOp zfail, NVNstencilOp zpass) {
    ds_st *o = ST(ds_st, s);
    if (f & NVN_FACE_FRONT) { o->fail_f = fail; o->zfail_f = zfail; o->zpass_f = zpass; }
    if (f & NVN_FACE_BACK) { o->fail_b = fail; o->zfail_b = zfail; o->zpass_b = zpass; }
}
NVN(nvnVertexAttribStateSetDefaults, void, NVNvertexAttribState *s) { *ST(va_st, s) = (va_st){0, 0, 0}; }
NVN(nvnVertexAttribStateSetFormat, void, NVNvertexAttribState *s, NVNformat f, ptrdiff_t off) {
    if (off < 0 || off >= (1 << 19)) LOG("【红】顶点属性偏移 %td 超出打包范围", off);
    ST(va_st, s)->fmt = f; ST(va_st, s)->offset = (uint32_t)off;
}
NVN(nvnVertexAttribStateSetStreamIndex, void, NVNvertexAttribState *s, int i) { ST(va_st, s)->stream = i; }
NVN(nvnVertexStreamStateSetDefaults, void, NVNvertexStreamState *s) { *ST(vs_st, s) = (vs_st){0, 0}; }
NVN(nvnVertexStreamStateSetStride, void, NVNvertexStreamState *s, ptrdiff_t st) { ST(vs_st, s)->stride = (uint32_t)st; }
NVN(nvnVertexStreamStateSetDivisor, void, NVNvertexStreamState *s, int d) { ST(vs_st, s)->divisor = d; }

static _Atomic uint64_t g_sub_wall_ns, g_sub_cpu_ns, g_sub_instr;   // 提交（不含出图）的墙钟 / 本线程 CPU 时间 / 本线程退休指令数（逐帧取走） | Wall clock / this thread's CPU time / this thread's retired instruction count for submit (excluding present) (taken away per frame)
static _Atomic uint64_t g_cum_sub_instr, g_cum_sub_cpu_ns;   // 同上累计（每 300 帧汇总「翻译」行取差，真机经日志口读：每次绘制指令数 / 每帧提交 CPU） | Cumulative versions of the above (the 「翻译」(translation) summary row every 300 frames takes the difference; on a real device read through the log port: instructions per draw / submit CPU per frame)
extern int thread_selfcounts(int type, void *buf, size_t nbytes);   // 本线程累计 {指令, 周期}（libSystem 私有接口，Mac / iOS 都有） | This thread's cumulative {instructions, cycles} (libSystem private interface, present on both Mac and iOS)
// 提交路径的补充读数（真机 Metal 4 指令数 −18% 而提交 CPU 时间 +49%，要分清是内核态、执行效率还是被降频）：
// 本线程周期数（同一接口的第二项）、内核态 CPU 时间（THREAD_BASIC_INFO）、墙钟
// Supplementary readings for the submit path (on a real device Metal 4 instruction count is -18% while submit CPU time is +49%; need to tell apart kernel mode, execution efficiency, or frequency throttling):
// this thread's cycle count (the second item of the same interface), kernel-mode CPU time (THREAD_BASIC_INFO), wall clock
static void thr_counts(uint64_t *instr, uint64_t *cyc) { uint64_t c[2] = {0, 0}; thread_selfcounts(1, c, sizeof c); *instr = c[0]; *cyc = c[1]; }
static uint64_t thr_sys_ns(void) {
    thread_basic_info_data_t bi; mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT; mach_port_t me = mach_thread_self(); uint64_t r = 0;
    if (thread_info(me, THREAD_BASIC_INFO, (thread_info_t)&bi, &n) == KERN_SUCCESS) r = (uint64_t)bi.system_time.seconds * 1000000000ull + (uint64_t)bi.system_time.microseconds * 1000ull;
    mach_port_deallocate(mach_task_self(), me); return r;
}
static _Atomic uint64_t g_cum_sub_cyc, g_cum_sub_sys_ns, g_cum_sub_wall_ns;
static int frame_rec(void);
static _Atomic uint64_t g_nvn_ns;   // 本帧在提交 / 出图里花的宿主时间（回放编码 + 出图），计时埋点用 | Host time spent in submit / present this frame (replay encoding + present), used by the timing instrumentation

// ---------- 生命周期：dm_gfx_suspend（iOS 进后台前调用；等效 Switch 挂起） ----------
// on=1：之后的提交 / 出图阻塞到 on=0；返回前等正在进行的提交 / 出图调用退出、并等所有在途 GPU 工作完成（iOS 要求后台无 GPU 工作）。
// ---------- Lifecycle: dm_gfx_suspend (called before iOS goes to the background; equivalent to Switch suspend) ----------
// on=1: subsequent submits / presents block until on=0; before returning, wait for in-progress submit / present calls to exit and for all in-flight GPU work to complete (iOS requires no GPU work in the background).
static pthread_mutex_t g_susp_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_susp_cv = PTHREAD_COND_INITIALIZER;
static int g_susp, g_inflight_api;
static void gfx_enter(void) { pthread_mutex_lock(&g_susp_mu); while (g_susp) pthread_cond_wait(&g_susp_cv, &g_susp_mu); g_inflight_api++; pthread_mutex_unlock(&g_susp_mu); }
static void gfx_leave(void) { pthread_mutex_lock(&g_susp_mu); g_inflight_api--; pthread_cond_broadcast(&g_susp_cv); pthread_mutex_unlock(&g_susp_mu); }
void dm_gfx_suspend(int on) {
    pthread_mutex_lock(&g_susp_mu);
    g_susp = on != 0;
    if (on) while (g_inflight_api) pthread_cond_wait(&g_susp_cv, &g_susp_mu);
    else pthread_cond_broadcast(&g_susp_cv);
    pthread_mutex_unlock(&g_susp_mu);
    if (on) { replay_enter(); mtl_drain(); replay_leave(); LOG("[nvn] 图形挂起：在途 GPU 工作已清空"); } else LOG("[nvn] 图形恢复");
}
_Atomic int dm_submit_busy;   // TOTK diagnostic: submissions being replayed (runtime/gfx_bridge.c write watch)
// ---------- TOTK: translation thread (TOTK_ASYNC_REPLAY=1) ----------
// Submits and presents are queued in order to one translation thread; the game thread records them and returns, so game
// logic of the next frame overlaps the replay + Metal encoding of this one (the design of D2R Mobile b94670c, adapted).
//  - Fences: FenceSync records the number of submits enqueued (bit 2 of `fenced` marks such a token). SyncWait first waits
//    until the translation thread has run that submit, then for the Metal fence that submit ended with. Waiting on a fence
//    therefore means "translated and GPU done", so when the game reuses command / control memory or rewrites objects after
//    a fence, the translation thread has long finished reading them.
//  - Presents are jobs too (after the submit that drew the frame); the acquire of a swapchain image first waits for the
//    job of that image's last present, then for its present ticket as before. The replay frame number travels in the job.
//  - Operations that destroy or read Metal state (pool / texture / program finalize, ReadTexels / WriteTexels, QueueFinish,
//    suspend) wait until the queue is empty first (x_drain), so they never overtake a queued replay that still uses them.
// Off by default for every game on every platform since 2026-11-03 (TOTK_ASYNC_REPLAY=1 turns it on). It was on for the
// Mac's non-Breath-of-the-Wild games from 2026-10-21 on one contributor's benchmark (1% / 0.1% lows 35 / 27 -> 38-39 /
// 30-31 fps; runs, spread and cache state not given, never reproduced). Measured again 2026-11-03, Tears of the Kingdom
// 1.4.3, the Lookout Landing walk and flights to Kakariko and Hateno, 1920x1080, one warm cache, off / on alternating,
// three runs each: frame p50 off 12.15 / 11.88 / 11.84 ms, on 12.27 / 12.12 / 12.48; p95 off 13.96 / 13.98 / 14.12, on
// 14.23 / 17.01 / 14.32; frames over 50 ms without new pipelines off 4 / 20 / 16, on 12 / 16 / 13. The replay takes
// ~6 ms a frame and the GPU ~9.5 ms, so the overlap has at most ~2.5 ms to win, and none showed. Synchronous replay is
// one thread fewer and simpler to debug (the user's choice). Breath of the Wild: off since 2026-10-27 (1.6.0 Hebra 9.30 /
// 9.08 ms with it against 9.09 / 8.96 without).
enum { XJ_SUBMIT = 1, XJ_PRESENT, XJ_TEXREL };
typedef struct { int kind, n; uint64_t *h; void *ucap; win_t *win; int idx; double period; int crop[4]; uint64_t frame, sub; tex_t tex; } xjob;   // tex: copy of a finalized texture (XJ_TEXREL); ucap: uniforms captured at the submit call
#define XQ 64
#define XF 4096
static xjob g_xq[XQ];
static uint64_t g_xq_in, g_xq_done, g_xsub_in, g_xsub_done, g_xsub_fence[XF];
static pthread_mutex_t g_xq_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_xq_cv = PTHREAD_COND_INITIALIZER;
static win_t *g_xp_win; static uint64_t g_xp_job[4];   // job number of each swapchain image's last present (TOTK has one window)
static _Atomic uint64_t g_x_drains, g_x_drain_ns;
static int async_replay(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_ASYNC_REPLAY"); v = e && atoi(e) > 0;   /* off by default (2026-11-03 measurements above); =1 turns it on */ if (v) LOG("[nvn] 翻译线程：提交与出图排队交给独立线程回放（TOTK_ASYNC_REPLAY=1 开着；默认关）"); }
    return v;
}
static void submit_exec(int n, const uint64_t *h, void *ucap);
static void present_exec(win_t *o, int idx, double period, const int crop[4], uint64_t frame);
/* The replay section. With the translation thread (TOTK_ASYNC_REPLAY=1) every replay runs on it in order, and an operation
   that reads or changes Metal state from a game thread first waits for it to be idle (x_drain). With synchronous replay
   (the default since 2026-11-04) replays run on the threads that submit: the section is a lock instead, held across
   each submit, present and such operation, and the thread holding it is the replay's own thread (the upload batch's
   owner, nvn_mtl.m mtl_take_submit_thread). Donkey Kong Bananza submits from two threads: without it their replays
   overlapped ("提交重入") and a memory-pool write-back on one thread used the other's upload batch. Recursive: a write-back
   inside a replay (the same thread) enters it again. The guest's virtual core is given back while it waits. */
static pthread_mutex_t g_sync_replay_mu = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
void mtl_take_submit_thread(void);   // nvn_mtl.m
static int async_replay(void);
/* TOTK_STALL_SAMPLE_MS (diagnostic, nvn_queue_order.inc qo_stall_sampler): who holds the section, so a replay that
   waits for it is sampled together with the holder. Written only by the holder, under the lock.
   TOTK_REPLAY_PROFILE_MS (qo_prof_sampler) samples the holder through the same record. */
static int replay_owner_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_STALL_SAMPLE_MS"), *p = getenv("TOTK_REPLAY_PROFILE_MS"); v = (e && atoi(e) > 0) || (p && atoi(p) > 0); } return v; }
static pthread_t g_rep_owner_th; static _Atomic mach_port_t g_rep_owner_port; static int g_rep_depth; static _Atomic uint64_t g_rep_since;
static void replay_owner_in(void) { if (replay_owner_on() && g_rep_depth++ == 0) { g_rep_owner_th = pthread_self(); atomic_store(&g_rep_owner_port, pthread_mach_thread_np(pthread_self())); atomic_store(&g_rep_since, now_ns()); } }
static void replay_owner_out(void) { if (replay_owner_on() && --g_rep_depth == 0) { atomic_store(&g_rep_since, 0); atomic_store(&g_rep_owner_port, 0); } }
static void replay_enter(void) {
    if (async_replay()) { x_drain(); return; }
    { NVN_BLOCKING(); pthread_mutex_lock(&g_sync_replay_mu); }
    replay_owner_in();
    mtl_take_submit_thread();
}
static void replay_leave(void) { if (!async_replay()) { replay_owner_out(); pthread_mutex_unlock(&g_sync_replay_mu); } }
void nvn_replay_enter(void) { replay_enter(); }   // for the graphics layer (memory-pool write-back)
void nvn_replay_leave(void) { replay_leave(); }
/* Idle residency maintenance must not race a replay or steal its upload owner.
   The optional translation-thread mode owns a different queue; let that mode
   keep submission-driven collection until it has an equivalent barrier. */
int nvn_replay_idle_try(void) {
    if (async_replay()) return -1;
    int got = pthread_mutex_trylock(&g_sync_replay_mu) == 0;
    if (got) replay_owner_in();
    return got;
}
void nvn_replay_idle_leave(void) { replay_owner_out(); pthread_mutex_unlock(&g_sync_replay_mu); }

static _Thread_local int t_on_x_thread;   // set on the translation thread: x_drain there would wait for itself
static void *x_thread(void *unused) {
    (void)unused; pthread_setname_np("totk-translate"); t_on_x_thread = 1;
    for (;;) {
        pthread_mutex_lock(&g_xq_mu);
        while (g_xq_done == g_xq_in) pthread_cond_wait(&g_xq_cv, &g_xq_mu);
        xjob j = g_xq[g_xq_done % XQ];
        pthread_mutex_unlock(&g_xq_mu);
        if (j.kind == XJ_SUBMIT) { submit_exec(j.n, j.h, j.ucap); copy_release_batch((const NVNcommandHandle *)j.h, j.n); free(j.h); }
        else if (j.kind == XJ_TEXREL) { void live_del_x(const tex_t *o); live_del_x(&j.tex); mtl_tex_release(&j.tex); }
        else {
            // Real-time like the game's render thread that used to replay (set at acquire): otherwise the game's ~50
            // worker threads preempt the replay (measured: replay 6.6 -> 13 ms, 10 fps). Half the period is declared.
            static uint64_t rt; uint64_t per = (uint64_t)(j.period * 1e9);
            if (per && rt != per) { rt = per; void set_time_constraint_comp_x(uint64_t, uint64_t); set_time_constraint_comp_x(per, per / 2); }
            present_exec(j.win, j.idx, j.period, j.crop, j.frame);
        }
        pthread_mutex_lock(&g_xq_mu);
        if (j.kind == XJ_SUBMIT) { g_xsub_fence[j.sub % XF] = mtl_last_fence(); g_xsub_done = j.sub; }
        g_xq_done++;
        pthread_cond_broadcast(&g_xq_cv);
        pthread_mutex_unlock(&g_xq_mu);
    }
    return NULL;
}
static uint64_t x_push(xjob *j) {   // returns the job number (1-based)
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    void x_start(void);
    pthread_once(&once, x_start);
    pthread_mutex_lock(&g_xq_mu);
    while (g_xq_in - g_xq_done >= XQ) pthread_cond_wait(&g_xq_cv, &g_xq_mu);
    if (j->kind == XJ_SUBMIT) j->sub = ++g_xsub_in;
    g_xq[g_xq_in % XQ] = *j;
    uint64_t no = ++g_xq_in;
    pthread_cond_broadcast(&g_xq_cv);
    pthread_mutex_unlock(&g_xq_mu);
    return no;
}
void x_texrel(const tex_t *o) { xjob j = {.kind = XJ_TEXREL}; j.tex = *o; x_push(&j); }
void x_start(void) {
    pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8u << 20);
    pthread_attr_set_qos_class_np(&a, QOS_CLASS_USER_INTERACTIVE, 0);
    if (pthread_create(&t, &a, x_thread, NULL)) die("translation thread");
    pthread_attr_destroy(&a); pthread_detach(t);
}
static void x_wait_job(uint64_t job) {
    if (!job) return;
    pthread_mutex_lock(&g_xq_mu); while (g_xq_done < job) pthread_cond_wait(&g_xq_cv, &g_xq_mu); pthread_mutex_unlock(&g_xq_mu);
}
static void x_drain(void) {   // everything queued so far has run (no-op when synchronous or idle)
    if (!async_replay() || t_on_x_thread) return;   // on the translation thread everything queued before this job has run
    NVN_BLOCKING();   // a guest thread gives its virtual core back while it waits (TOTK has three)
    pthread_mutex_lock(&g_xq_mu); uint64_t want = g_xq_in, have = g_xq_done; pthread_mutex_unlock(&g_xq_mu);
    if (have >= want) return;
    uint64_t t0 = now_ns(); x_wait_job(want);
    atomic_fetch_add(&g_x_drains, 1); atomic_fetch_add(&g_x_drain_ns, now_ns() - t0);
}
void nvn_x_drain(void) { x_drain(); }   // for the graphics layer (pool invalidate write-back)
// Fence token for FenceSync: submits enqueued so far (async) or the Metal fence (synchronous).
static uint64_t fence_now(int *token) {
    if (!async_replay()) { *token = 0; return mtl_last_fence(); }
    pthread_mutex_lock(&g_xq_mu); uint64_t k = g_xsub_in; pthread_mutex_unlock(&g_xq_mu); *token = 1; return k;
}
// Waits for a token: the submit has been translated, then the Metal fence it ended with. 1 = reached.
// Submit k must be translated; the GPU wait is for the fence of submit kg <= k (TOTK_SYNC_LAG).
static int fence_wait_to(uint64_t k, uint64_t kg, uint64_t timeout_ns) {
    uint64_t t0 = now_ns();
    pthread_mutex_lock(&g_xq_mu);
    if (g_xsub_done < k) {
        struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl);
        uint64_t ns = (uint64_t)dl.tv_nsec + (timeout_ns > 3600000000000ull ? 3600000000000ull : timeout_ns);
        dl.tv_sec += ns / 1000000000ull; dl.tv_nsec = ns % 1000000000ull;
        while (g_xsub_done < k) if (pthread_cond_timedwait(&g_xq_cv, &g_xq_mu, &dl)) break;
    }
    int ok = g_xsub_done >= k;
    uint64_t f = !kg ? 0 : g_xsub_done - kg < XF ? g_xsub_fence[kg % XF] : mtl_last_fence();   // older entries were overwritten: a later fence is conservative
    pthread_mutex_unlock(&g_xq_mu);
    if (!ok) return 0;
    uint64_t used = now_ns() - t0;
    return mtl_wait(f, timeout_ns > used ? timeout_ns - used : 0);
}

/* nvnCommandBufferFenceSync: the sync signals once the GPU has run the commands recorded before it. Its record is found in
   the recordings a submit carries (as resolve_deferred finds deferred binds) and the sync is fenced with that submit: with
   the translation thread, the submission's token (fenced | 4, as nvnQueueFenceSync); without it, the Metal fence the submit
   ended with. The commands after it in the same submission are included: a later signal, never an early one.
   Recording the fence clears the sync: it signals for this fence, not an older one (as Bananza was played with).
   kirakira-dev/ouncenative leaves the sync as it was until the submit; that was tried on 2026-11-03 for Pokemon Pokopia,
   whose frame loop seemed to wait on such a sync forever, but that stop was the virtual-core starvation fixed in
   threads.c core_migrate (its submitting thread got no core). Which the console does is not measured (open). */
static void fence_syncs(const uint8_t *p, int depth, uint64_t fence, int tok) {
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h);
        if (h.size < 8 || (h.size & 7) || h.op >= OP_COUNT_) die("corrupt recording at %p while fencing syncs (op %u size %u)", (const void *)p, h.op, h.size);
        if (h.op == OP_END) return;
        if (h.op == OP_JUMP) { memcpy(&p, p + 8, 8); continue; }
        if (h.op == OP_CALL) { uint64_t t; memcpy(&t, p + 8, 8); if (depth >= 16) die("fence sync scan: call depth over 16"); fence_syncs((const uint8_t *)(uintptr_t)t, depth + 1, fence, tok); }
        else if (h.op == OP_FENCE_SYNC) { sync_t *s = ((const p_fence_sync *)(p + 8))->sync; qo_sync_publish(s, tok ? 5u : 1u, fence); }
        p += h.size;
    }
}
static _Atomic int g_fence_sync_used;
NVN(nvnCommandBufferFenceSync, void, NVNcommandBuffer *c, NVNsync *s, NVNsyncCondition cond, int flags) {
    (void)cond; (void)flags; qo_sync_publish((sync_t *)s, 0, 0);
    REC(c, OP_FENCE_SYNC, p_fence_sync)->sync = s; atomic_store(&g_fence_sync_used, 1);
    if (sync_chain_left(0)) { char w[96]; snprintf(w, sizeof w, "CommandBufferFenceSync cb=%p sync=%p", (void *)c, (void *)s); guest_chain(w); }
}
/* A GPU-side wait on a sync: the host runs every queue's submissions in order on one Metal queue, so what the sync fences is
   always done before what follows (seedds/nxnative does the same). */
/* Recorded into a command buffer and replayed in order on the single Metal queue (as nvnCommandBufferWaitEvent): nothing to do
   at the record but the queue trace */
NVN(nvnCommandBufferWaitSync, void, NVNcommandBuffer *c, const NVNsync *s) { qtrace("cb-wait", c, (long)(uintptr_t)s, 0); }
NVN(nvnQueueWaitSync, NVNboolean, NVNqueue *q, const NVNsync *s) { qtrace("queue-wait", q, (long)(uintptr_t)s, 0); qo_queue_wait_sync(q, (const sync_t *)s); return 1; }
NVN(nvnQueueSubmitCommands, void, NVNqueue *q, int n, const NVNcommandHandle *h) {
    NVN_BLOCKING(); qtrace("submit", q, n, 0);
    if (runtime_frametrace_event) runtime_frametrace_event(8);
    NVNcommandHandle pinned_stack[64];
    NVNcommandHandle *pinned_heap = n > 64 ? malloc(sizeof *pinned_heap * (size_t)n) : NULL;
    if (n > 64 && !pinned_heap) die("submit handle table");
    NVNcommandHandle *hv = pinned_heap ? pinned_heap : pinned_stack;
    totk_tl(TL_SUB_IN, (uint64_t)n, 0);
    { uint64_t now = __atomic_add_fetch(&g_submits, 1, __ATOMIC_RELAXED); copy_acquire_batch(h, hv, n, now); }
    h = hv;
    if (totk_life_on()) { int k = 0; for (int i = 0; i < n; i++) k += totk_life_handle_has(h[i]); totk_life_log("submit n=%d followed=%d", n, k); }
    ((queue_t *)q)->submits++;
    /* TOTK: what the console reads at the submit call is read here, on the game thread, before the submission may be handed
       to the translation thread: the handles of deferred binds (the game fills its handle tables for the next frame as soon
       as this call returns) and, with the translation thread, the bound uniform bytes (other game threads rebuild the
       constant pools right after the submit; see mtl_sub_capture_ubos). */
    if (atomic_load_explicit(&g_def_on, memory_order_relaxed) < 0) {
        const char *e = getenv("TOTK_DEFERRED_BINDS");
        int val = !(e && !strcmp(e, "0")), exp = -1;
        if (atomic_compare_exchange_strong(&g_def_on, &exp, val))
            LOG("[nvn] 延迟绑定：%s", val ? "提交时读句柄" : "录制时读句柄（TOTK_DEFERRED_BINDS=0，旧行为）");
    }
    if (atomic_load_explicit(&g_def_on, memory_order_relaxed)) {
        uint64_t r0 = now_ns();
        int any_def = 0;
        for (int i = 0; i < n; i++) if (copy_of(hv[i])->has_deferred) { any_def = 1; break; }
        if (any_def) {
            for (int i = 0; i < n; i++) {
                copy_prefix *pf = copy_of(hv[i]);
                if (!pf->has_deferred) continue;
                copy_prefix *priv = copy_clone_for_submit(pf);
                resolve_deferred((const uint8_t *)(priv + 1), 0);
                copy_unref(pf);
                hv[i] = (NVNcommandHandle)(uintptr_t)(priv + 1);
            }
            atomic_fetch_add_explicit(&g_def_ns, now_ns() - r0, memory_order_relaxed);
        }
        if (((queue_t *)q)->submits % 600 == 0) LOG("[nvn] 延迟绑定 至提交 %llu：提交时读句柄 %llu 次，其中与录制时不同 %llu 次；每次提交读句柄平均 %.3f ms", (unsigned long long)((queue_t *)q)->submits, (unsigned long long)atomic_load_explicit(&g_def_n, memory_order_relaxed), (unsigned long long)atomic_load_explicit(&g_def_changed, memory_order_relaxed), atomic_load_explicit(&g_def_ns, memory_order_relaxed) / 1e6 / (double)((queue_t *)q)->submits);
    }
    if (async_replay()) {
        if (atomic_load(&g_fence_sync_used)) { pthread_mutex_lock(&g_xq_mu); uint64_t next = g_xsub_in + 1; pthread_mutex_unlock(&g_xq_mu); for (int i = 0; i < n; i++) fence_syncs((const uint8_t *)h[i], 0, next, 1); }
        xjob j = {.kind = XJ_SUBMIT, .n = n, .h = malloc(sizeof(uint64_t) * (n > 0 ? n : 1))};
        if (!j.h) die("submit job");
        memcpy(j.h, h, sizeof(uint64_t) * (size_t)n);
        j.ucap = mtl_sub_capture_ubos((const uint64_t *)h, n);
        NVN_COPY_HOOK_BEFORE_X_PUSH(h, n);
        x_push(&j);   /* ownership of the n acquired refs transfers to x_thread */
        totk_tl(TL_SUB_OUT, 1, 0);
        free(pinned_heap);
        return;
    }
    { extern _Atomic uint64_t g_pf3_fence; uint64_t f = atomic_exchange(&g_pf3_fence, 0); if (f) mtl_wait(f, UINT64_MAX); }
    if (qo_on()) {   // guest queue ordering: cross-queue waits honoured; fences and fenced syncs follow the committed work
        NVN_COPY_HOOK_BEFORE_QO_SUBMIT(h, n);
        qo_init(); qo_submit(q, n, (const uint64_t *)h);   /* ownership of the n acquired refs transfers to qo_item */
    } else {
        NVN_COPY_HOOK_BEFORE_SUBMIT_EXEC(h, n);
        replay_enter(); { extern uint64_t g_qwait_queue; g_qwait_queue = (uint64_t)(uintptr_t)q; } submit_exec(n, (const uint64_t *)h, NULL); replay_leave();
        if (atomic_load(&g_fence_sync_used)) for (int i = 0; i < n; i++) fence_syncs((const uint8_t *)h[i], 0, mtl_last_fence(), 0);   /* without the translation thread: the fence the submit ended with */
        atomic_store(&g_sub_fence_prev, atomic_load(&g_sub_fence_last)); atomic_store(&g_sub_fence_last, mtl_last_fence());
        copy_release_batch(h, n);
    }
    totk_tl(TL_SUB_OUT, 0, 0);
    free(pinned_heap);
}
static void submit_exec(int n, const uint64_t *h, void *ucap) {
    gfx_enter();
    totk_tl(TL_REP_BEGIN, 0, 0);
    pin_step(submits_now());   /* TOTK: free texture copies no recording refers to any more */
    if (cmdlog_env()) for (int i = 0; i < n; i++) {
        unsigned ops = 0, draws = 0, calls = 0; const uint8_t *p = (const uint8_t *)h[i];
        for (;;) { op_hdr hh; memcpy(&hh, p, sizeof hh); ops++; if (hh.op == OP_DRAW || hh.op == OP_DRAW_IDX) draws++; if (hh.op == OP_CALL) calls++; if (hh.op == OP_END || hh.size < 8 || ops > 1000000) break; p += hh.size; }
        LOG("[cmd] Submit %d/%d handle=%#llx ops=%u draws=%u calls=%u", i, n, (unsigned long long)h[i], ops, draws, calls); }
    if (chainlog_env()) { static _Atomic int k; if (atomic_fetch_add_explicit(&k, 1, memory_order_relaxed) < 20) guest_chain("Submit"); }
    uint64_t t0 = now_ns(), c0 = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID), i0, y0, s0 = thr_sys_ns(); thr_counts(&i0, &y0);
    /* TOTK diagnostic (TOTK_WATCH_ADDR): submissions in progress, and their start / end times, to line up guest writes with replay */
    atomic_fetch_add(&dm_submit_busy, 1);
    { static int wl = -1; if (wl < 0) wl = getenv("TOTK_WATCH_ADDR") != NULL; if (wl) LOG("[sub] F%llu start t_us=%llu", (unsigned long long)g_frame_pub, (unsigned long long)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000)); }
    /* Stereo by replay (nvn_mtl.m g_eye_pass, vr开发.md section 23): the same recordings and the same uniform bytes once
       per eye, the left eye first. */
    extern int mtl_stereo_replay(void); extern void mtl_eye_pass(int e); extern void *mtl_ucap_dup(const void *base); extern void *mtl_sub_capture_ubos(const uint64_t *h, int n);
    extern int mtl_ucap_eye(void *cap, int eye); extern int mtl_stereo_project(void); extern void mtl_ucap_free(void *c); extern void mtl_eye_capture(int eye);
    int stereo = mtl_stereo_replay(); const int project = stereo && mtl_stereo_project();
    /* each replay consumes a capture: with two replays the submission's own (taken now when the replay runs inside the
       submit call) goes to the second and a copy of it to the first */
    void *base = stereo ? (ucap ? ucap : mtl_sub_capture_ubos((const uint64_t *)h, n)) : ucap, *first = stereo ? mtl_ucap_dup(base) : NULL;
    /* a submission without the world camera's block (menus, the title, loading, a frame's other submissions) has no eyes
       to make: it is replayed once, as without stereo */
    if (project && mtl_ucap_eye(first, 0) <= 0) { mtl_ucap_free(first); first = NULL; stereo = 0; }
    for (int pass = 0; pass < (stereo ? 2 : 1); pass++) {
        if (stereo) mtl_eye_pass(pass + 1);
        void *cap = stereo && pass == 0 ? first : base;
        if (stereo && project && pass == 1) (void)mtl_ucap_eye(cap, 1);   // the right eye's projection into the second replay's uniforms
        mtl_sub_begin();
        mtl_sub_snapshot_ubos_cap((const uint64_t *)h, n, cap);   // TOTK: uniforms as of the submit call (cap: bytes captured there)
        mtl_sub_index((const uint64_t *)h, n);
        for (int i = 0; i < n; i++) { mtl_exec_rest((const uint64_t *)h + i + 1, n - i - 1); mtl_exec((const uint8_t *)h[i]); }
        mtl_exec_rest(NULL, 0);
        if (stereo && project) mtl_eye_capture(pass);   // this eye's picture, before the commit
        mtl_sub_commit();
    }
    if (stereo) mtl_eye_pass(0);
    atomic_fetch_sub(&dm_submit_busy, 1);
    { static int wl = -1; if (wl < 0) wl = getenv("TOTK_WATCH_ADDR") != NULL; if (wl) LOG("[sub] F%llu end t_us=%llu", (unsigned long long)g_frame_pub, (unsigned long long)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000)); }
    uint64_t dw = now_ns() - t0;
    atomic_fetch_add(&g_nvn_ns, dw); atomic_fetch_add(&g_sub_wall_ns, dw);
    uint64_t i1, y1; thr_counts(&i1, &y1); uint64_t dc = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - c0, di = i1 - i0;
    atomic_fetch_add(&g_cum_sub_cyc, y1 - y0); atomic_fetch_add(&g_cum_sub_sys_ns, thr_sys_ns() - s0); atomic_fetch_add(&g_cum_sub_wall_ns, dw);
    atomic_fetch_add(&g_sub_cpu_ns, dc); atomic_fetch_add(&g_cum_sub_cpu_ns, dc);
    atomic_fetch_add(&g_sub_instr, di); atomic_fetch_add(&g_cum_sub_instr, di);
    totk_tl(TL_REP_END, 0, 0);
    gfx_leave();
}

_Atomic uint64_t g_pf3_fence;   // TOTK_PRESENT_FINISH=3
uint64_t g_qwait_queue;   // the guest queue (NVNqueue address) of the submission being replayed; nvn_mtl.m reads it with each event wait
static void g_qwait_queue_set(uint64_t v) { g_qwait_queue = v; }
#include "nvn_queue_order.inc"

// 只影响 GPU 状态 / 只在 GPU 上执行的命令：空设备只计数（跳板已计）
// Commands that only affect GPU state / only execute on the GPU: the null device only counts them (the thunk has already counted)
static void nvn_nop(void) {}
// TOTK: entries that would silently drop GPU work (indirect draws/dispatch, downsample, depth bounds test) were removed
// so a real call stops at the unimplemented stub. WaitSync/WaitEvent rely on in-order replay on the single Metal queue.
static const char *const g_nops[] = {
    "nvnCommandBufferSetPatchSize",
    "nvnCommandBufferSetShaderScratchMemory",
    "nvnWindowFinalize",
};
#ifndef NVN_POOL_ISSUE_PROBE
__attribute__((constructor))
#endif
static void nvn_nops_register(void) {
    // 空实现在槽表初始化后覆盖未实现桩；名字写错（不在 main 名字表里）启动即报红中止
    // Empty implementations overwrite the unimplemented stubs after the slot table is initialized; a misspelled name (not in main's name table) reports a failure and aborts at startup
    nvn_init_slots();
    for (unsigned k = 0; k < sizeof g_nops / sizeof *g_nops; k++) {
        unsigned i = 0;
        while (i < NVN_NFUNC && strcmp(nvn_names[i], g_nops[k])) i++;
        if (i == NVN_NFUNC) die("NVN 空实现名 %s 不在 main 名字表里", g_nops[k]);
        if (nvn_slot[i].fn != (void *)nvn_unimpl_entry) die("NVN %s 既有实现又列为空实现", g_nops[k]);
        nvn_slot[i].fn = (void *)nvn_nop;
    }
    unsigned nnop = sizeof g_nops / sizeof *g_nops;
    // DM_NVN_PROF=1：已实现的函数（未实现桩与出图除外：出图含节拍等待，单独计）套计时包装，用于拆「翻译层录制期」耗时
    // DM_NVN_PROF=1: implemented functions (except unimplemented stubs and present: present includes the display-link wait and is counted separately) get a timing wrapper, used to break down the time spent in the "translation layer recording phase"
    if (getenv("DM_NVN_PROF"))
        for (unsigned i = 0; i < NVN_NFUNC; i++)
            if (nvn_slot[i].fn != (void *)nvn_unimpl_entry && strcmp(nvn_names[i], "nvnQueuePresentTexture")) { nvn_real[i] = nvn_slot[i].fn; nvn_slot[i].fn = (void *)nvn_prof_entry; }
    LOG("[nvn] 空设备：名字 %u，已实现 %u（语义 %u + 空实现 %u），其余 %u 个接报红桩",
        NVN_NFUNC, g_nsem + nnop, g_nsem, nnop, NVN_NFUNC - g_nsem - nnop);
}

// ---------- 窗口 / 出图 ----------
// ---------- Window / present ----------
#define WB(b) ((win_builder_t *)(b))
NVN(nvnWindowBuilderSetDefaults, void, NVNwindowBuilder *b) { NVNdevice *dev = WB(b)->dev; memset(b, 0, sizeof(win_builder_t)); WB(b)->dev = dev; WB(b)->interval = 1; }
NVN(nvnWindowBuilderSetDevice, void, NVNwindowBuilder *b, NVNdevice *d) { WB(b)->dev = d; }
NVN(nvnWindowBuilderSetNativeWindow, void, NVNwindowBuilder *b, NVNnativeWindow w) { WB(b)->native = w; }
NVN(nvnWindowBuilderSetTextures, void, NVNwindowBuilder *b, int n, NVNtexture *const *t) {
    if (n < 0 || n > 4) { LOG("【红】WindowBuilderSetTextures 数量 %d", n); n = n < 0 ? 0 : 4; }
    WB(b)->ntex = n; for (int i = 0; i < n; i++) WB(b)->tex[i] = t[i];
}
// TOTK sets two active images. Preserve the requested acquisition limit.
NVN_NOPROTO(nvnWindowBuilderSetNumActiveTextures, void, NVNwindowBuilder *b, int n) { if(n<2||n>4)die("unsupported active texture count %d",n);WB(b)->active=n; }
NVN_NOPROTO(nvnWindowBuilderGetNumActiveTextures, int, const NVNwindowBuilder *b) { const win_builder_t *v=(const win_builder_t *)b;return v->active?v->active:v->ntex; }
NVN_NOPROTO(nvnWindowSetNumActiveTextures, void, NVNwindow *w, int n) { win_t *v=(win_t *)w;if(n<2||n>v->ntex)die("invalid active window texture count %d",n);v->active=n; }
NVN_NOPROTO(nvnWindowGetNumActiveTextures, int, const NVNwindow *w) { const win_t *v=(const win_t *)w;return v->active?v->active:v->ntex; }
NVN(nvnWindowBuilderSetPresentInterval, void, NVNwindowBuilder *b, int v) { WB(b)->interval = v; }
NVN(nvnWindowInitialize, NVNboolean, NVNwindow *w, const NVNwindowBuilder *b) {
    const win_builder_t *s = (const win_builder_t *)b; win_t *o = (win_t *)w;
    memset(o, 0, sizeof *o); o->magic = MAGIC('W', 'I', 'N', 'D'); o->native = s->native; o->ntex = s->ntex; o->interval = s->interval; o->active=s->active?s->active:s->ntex;
    if(o->ntex<2||o->ntex>4||o->active<2||o->active>o->ntex)return 0;
    memcpy(o->tex, s->tex, sizeof o->tex);
    for (int i = 0; i < o->ntex; i++) if (o->tex[i]) mtl_xv_window_tex(CTX(o->tex[i])->serial);
    LOG("[nvn] WindowInitialize 交换链 %d 张 间隔 %d 首张 %dx%d 格式 %#x", o->ntex, o->interval,
        o->ntex ? (int)CTX(o->tex[0])->d.width : 0, o->ntex ? (int)CTX(o->tex[0])->d.height : 0, o->ntex ? CTX(o->tex[0])->d.format : 0);
    return 1;
}
/* TOTK: the game picks its present interval (main+0x8f6bec) from its own frame work time: system object +0x118 = ticks
   (19.2 MHz) from the end of the previous frame function to after its update / draw calls (main+0x8f6a54), present not
   included; interval = clamp(trunc(work * 60 + bias) + 1, min, max), raised after +0xc frames over, lowered only after a
   cooldown. The controller calls nvnWindowSetPresentInterval with the system object saved in its frame (caller x19 at
   x29 + 0x38), so it is picked up here, and every frame's +0x118 is reported with the controller state (game_work_tick). */
static int dcmp(const void *a, const void *b);
static int vm_read8(uint64_t a, uint64_t *out) { vm_size_t got = 0; return a && !(a & 7) && vm_read_overwrite(mach_task_self(), (vm_address_t)a, 8, (vm_address_t)out, &got) == KERN_SUCCESS && got == 8; }
extern uintptr_t runtime_frame_controller_return_pc(void);
static void find_game_sys(void) {
    uintptr_t controller_return = runtime_frame_controller_return_pc();
    uint64_t fp = (uint64_t)(uintptr_t)__builtin_frame_address(0);
    for (int i = 0; i < 24 && fp && !(fp & 7); i++) {
        uint64_t f0, f1; if (!vm_read8(fp, &f0) || !vm_read8(fp + 8, &f1)) return;
        if (f1 == controller_return) { uint64_t sys = 0; if (vm_read8(f0 + 0x38, &sys) && sys) { g_game_sys = sys; LOG("[nvn] 游戏系统对象 %#llx（出图间隔控制器的帧里取得）", (unsigned long long)sys); } return; }
        if (f0 == fp) return; fp = f0;
    }
}
static void game_work_tick(uint64_t frame) {
#ifdef GAME_NS2
    (void)frame;
    return;
#else
    if (!g_game_sys) return;
    static double win[300]; static int n; static uint64_t over33;
    int64_t t = *(volatile int64_t *)(uintptr_t)(g_game_sys + 0x118); double ms = t / 19200.0;
    if (ms >= 0 && ms < 10000 && n < 300) win[n++] = ms;   // loading frames leave the frame start unset (absolute tick) if (ms > 33.333) over33++;
    if (frame % 300) return;
    if (n < 30) { LOG("[nvn] 游戏帧工作时间（+0x118）至帧 %llu：有效值不足（%d 个），原始 %lld", (unsigned long long)frame, n, (long long)t); n = 0; return; }
    double v[300]; memcpy(v, win, sizeof(double) * n); qsort(v, n, sizeof *v, dcmp);
    const int32_t *c = (const int32_t *)(uintptr_t)(g_game_sys + 0x248);
    LOG("[nvn] 游戏帧工作时间（+0x118）至帧 %llu：p50 %.2f / p90 %.2f / 最大 %.2f ms（%d 帧，超 33.3 ms 累计 %llu 帧）；控制器 区间 %d..%d 偏置 %.3f 升档需 %d 帧 冷却 %d 当前 %d 降档目标 %d 升计数 %d 冷却计数 %d",
        (unsigned long long)frame, v[n / 2], v[n * 9 / 10], v[n - 1], n, (unsigned long long)over33, c[0], c[1], *(const float *)&c[2], c[3], c[4], c[5], c[6], c[7], c[8]);
    { const uint8_t *b = (const uint8_t *)(uintptr_t)g_game_sys;   // TOTK: frame-end mode (main+0xa91f98): +0x223 1 = wait for the last frame's GPU fence
      LOG("[nvn] 帧结束方式 至帧 %llu：+0x222=%#x +0x223=%u（1 每帧等上一帧 GPU 做完）+0x224=%u +0x225=%#x +0xa6=%u +0x50=%d +0x88=%u", (unsigned long long)frame,
          b[0x222], b[0x223], b[0x224], b[0x225], b[0xa6], *(const int32_t *)(b + 0x50), *(const uint32_t *)(b + 0x88)); }
    n = 0;
#endif
}
/* TOTK diagnostic "flag framewait 0|1": the game's frame-end mode request (system object +0x224: 2 = no per-frame wait for the
   GPU, 1 = wait), applied by the game at the start of its next frame (main+0x8f69e0). Measurement only. */
void nvn_set_framewait(int on) {
    if (!g_game_sys) { LOG("【红】[flag] framewait：游戏系统对象还没找到"); return; }
    *(volatile uint8_t *)(uintptr_t)(g_game_sys + 0x224) = on ? 1 : 2;
    LOG("[flag] framewait = %d（写 +0x224 = %d）", on, on ? 1 : 2);
}
NVN(nvnWindowSetPresentInterval, void, NVNwindow *w, int v) { if (((win_t *)w)->interval != v) LOG("[nvn] 游戏设出图间隔 %d → %d", ((win_t *)w)->interval, v); ((win_t *)w)->interval = v; if (!g_game_sys) find_game_sys(); }
NVN(nvnWindowSetCrop, void, NVNwindow *w, int x, int y, int ww, int hh) {
    win_t *o = (win_t *)w; int v[4] = {x, y, ww, hh};
    if (memcmp(o->crop, v, sizeof v)) { LOG("[nvn] WindowCrop %d,%d %dx%d", x, y, ww, hh); if (getenv("TOTK_SIZE_CHAIN")) guest_chain("window crop"); }
    memcpy(o->crop, v, sizeof v);
}
static void trow(uint64_t f, const char *name, double v);
static void set_time_constraint(uint64_t period_ns);
static void rt_comp_tick(uint64_t period_ns);
static int g_uncapped;   // TOTK_UNCAPPED configured, see present_cfg; suspended while frame interpolation paces the game (uncapped_now)
static int g_paced_hz;   // the display-following rate, used instead of the uncapped clock while interpolation paces the game
static int g_hz = -1;
#include "totk_mfx_mode.h"   /* totk_mfx.m: frame interpolation mode of this game frame (TOTK_MFX, key 2) */
/* TOTK: frame interpolation at 30 fps or at half the refresh rate paces the game itself, so it suspends the uncapped mode;
   the uncapped interpolation mode keeps it. Key 2 cycles the modes at run time (2026-10-16 night). */
/* A frame rate the game itself needs at the moment (runtime/game_patches_botw.c: 30 while Breath of the Wild plays a
   pre-rendered movie, which advances one movie frame per game frame). The game is then paced exactly as in the 30+30
   mode, without the interpolation. Weak: Tears of the Kingdom has none. */
__attribute__((weak)) int runtime_game_fps_limit(void) { return 0; }
/* A rate a cutscene is held at whatever the settings (frame lock, uncapped, interpolation): Ocarina of Time holds 60 while
   one of its movies plays (runtime/ns2_codec.c; user 2026-11-17: "过场动画 锁帧60，和设置无关"). The interpolation is off
   for those frames too (totk_mfx.m). Weak: 0, nothing held, in every other game. */
__attribute__((weak)) int runtime_cutscene_fps(void) { return 0; }
/* TOTK_PHONE_FPS=30: the phone holds 30 fps the same way, presenting every second refresh of its 60 Hz screen, frame
   step and present interval agreeing (lowering the uncapped clock to 30 Hz instead left the game's interval in 60 Hz
   units: it raised it to 3 and the title ran at about 10 fps). The default is the screen's rate, at most 60 on an iPhone
   14 (user 2026-10-23: 30 for an hour, then "iphone 改成锁60"). The touch controls' 60 / 30 button switches it while
   playing (runtime_phone_fps_set): every pacing decision reads it per frame. */
static _Atomic int g_phone_hold30 = -1;   /* -1: TOTK_PHONE_FPS not read yet */
static int phone_holds_30(void) {
#if TARGET_OS_IPHONE
    int v = atomic_load(&g_phone_hold30);
    if (v < 0) { const char *e = getenv("TOTK_PHONE_FPS"); v = e && atoi(e) == 30; atomic_store(&g_phone_hold30, v); }
    return v;
#else
    return 0;
#endif
}
int runtime_phone_fps(void) { return phone_holds_30() ? 30 : 60; }
void runtime_phone_fps_set(int fps) { atomic_store(&g_phone_hold30, fps == 30); fprintf(stderr, "[totk] phone frame rate: %s\n", fps == 30 ? "held at 30" : "up to 60"); }
/* The frame lock (the Mac settings panel, runtime/settings_panel.h; user 2026-10-25 "锁帧"): 0 off, 30, 40, 45, 60, 72, 90 or 120. The game is
   then paced at exactly that rate as the 30 fps hold above does it (display ticks where the rate divides the display's,
   our own clock otherwise), with the uncapped clock suspended; the real-time frame step keeps game speed right. A movie
   or the phone's 30 fps hold still wins; so do the interpolation modes that hold the game (30+30, 40+40, 50+50), which the
   panel never leaves on together with a lock. */
#include "totk_fps_limit.h"
static _Atomic int g_fps_lock;
void nvn_fps_lock_set(int fps) {
    if (!totk_fps_limit_valid(fps)) return;
    if (atomic_exchange(&g_fps_lock, fps) != fps) { if (fps) LOG("[nvn] 锁帧：%d 帧", fps); else LOG("[nvn] 锁帧：关"); }
}
int nvn_fps_lock(void) { return atomic_load(&g_fps_lock); }
int dm_thermal_now(void);   // weak default below (-1 on Mac); strong definition in frontend_ios.m on iOS
/* TOTK_THERMAL_GUARD (default 1 on iOS, 0 on macOS; 0 disables): watches dm_thermal_now() (0=nominal, 1=fair,
   2=serious, 3=critical), logs state transitions, and applies a hysteresis frame-rate ceiling without overriding a
   lower user cap: Serious -> 40 fps on 120 Hz / 30 fps on 60 Hz, Critical -> 30 fps, recover only after >=5s at <=Fair. */
enum { THERMAL_NOMINAL = 0, THERMAL_FAIR = 1, THERMAL_SERIOUS = 2, THERMAL_CRITICAL = 3 };
#define THERMAL_RECOVER_NS (5000000000ull)
typedef struct {
    int last_state;       /* -1 = unseen, else 0..3 */
    int active_level;     /* 0 = none, 2 = serious, 3 = critical */
    int cooling;          /* 1 while timing recovery at <= Fair */
    uint64_t cool_since;  /* monotonic ns when <= Fair began */
} thermal_guard_state;
static const char *thermal_state_name(int st) {
    switch (st) {
    case THERMAL_NOMINAL:  return "nominal";
    case THERMAL_FAIR:     return "fair";
    case THERMAL_SERIOUS:  return "serious";
    case THERMAL_CRITICAL: return "critical";
    default:               return "unknown";
    }
}
static int thermal_guard_enabled(void) {
    static _Atomic int on = -1;
    int v = atomic_load(&on);
    if (v < 0) {
        const char *e = getenv("TOTK_THERMAL_GUARD");
#if TARGET_OS_IPHONE
        v = !(e && !strcmp(e, "0"));
#else
        v = e && *e && strcmp(e, "0") != 0;
#endif
        int expected = -1;
        if (atomic_compare_exchange_strong(&on, &expected, v)) {
#if TARGET_OS_IPHONE
            if (!v) LOG("[thermal] guard disabled (TOTK_THERMAL_GUARD=0)");
#endif
        } else {
            v = expected;
        }
    }
    return v;
}
static int thermal_guard_ceiling_for(int active_level, int display_hz) {
    if (active_level >= THERMAL_CRITICAL) return 30;
    if (active_level == THERMAL_SERIOUS) return display_hz >= 120 ? 40 : 30;
    return 0;
}
static int thermal_guard_step(thermal_guard_state *s, int state, uint64_t now, int display_hz, int *recovered) {
    if (recovered) *recovered = 0;
    if (state < 0) return thermal_guard_ceiling_for(s->active_level, display_hz);
    if (state >= THERMAL_CRITICAL) {
        s->active_level = THERMAL_CRITICAL;
        s->cooling = 0;
        s->cool_since = 0;
    } else if (state == THERMAL_SERIOUS) {
        if (s->active_level < THERMAL_SERIOUS) s->active_level = THERMAL_SERIOUS;
        s->cooling = 0;
        s->cool_since = 0;
    } else if (s->active_level > 0) {
        if (!s->cooling) {
            s->cooling = 1;
            s->cool_since = now;
        } else if (now >= s->cool_since && now - s->cool_since >= THERMAL_RECOVER_NS) {
            s->active_level = 0;
            s->cooling = 0;
            s->cool_since = 0;
            if (recovered) *recovered = 1;
        }
    }
    return thermal_guard_ceiling_for(s->active_level, display_hz);
}
static int apply_thermal_ceiling(int base_fps, int clock_hz, int therm_fps) {
    if (therm_fps <= 0) return base_fps;
    if (base_fps > 0) return therm_fps < base_fps ? therm_fps : base_fps;
    if (clock_hz > 0 && therm_fps >= clock_hz) return 0;
    return therm_fps;
}
/* Display ticks for a held rate, ensuring a thermal-only hold never shortens a longer non-held period
   (e.g. 60 Hz display, 40 Hz clock, interval=2 -> 50 ms = 20 fps must stay 3 display ticks, not 2 = 30 fps). */
static unsigned thermal_effective_ticks(unsigned unheld, int clock_hz, int paced_hz, int hold, int base_hold) {
    int hz = paced_hz > 0 ? paced_hz : 60;
    unsigned t = (unsigned)(hz >= hold * 3 / 2 ? (hz + hold / 2) / hold : 1);
    if (!base_hold && clock_hz > 0) {
        uint64_t hp = 1000000000ull / (uint64_t)hold;
        uint64_t bp = (uint64_t)unheld * 1000000000ull / (uint64_t)clock_hz;
        if (bp > hp) {
            uint64_t scaled = ((uint64_t)unheld * (uint64_t)hz + (uint64_t)clock_hz - 1ull) / (uint64_t)clock_hz;
            if (scaled > t) t = (unsigned)scaled;
        }
    }
    return t;
}
static thermal_guard_state g_thermal_guard = {-1, 0, 0, 0};
static pthread_mutex_t g_thermal_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t g_thermal_last_sample_ns = 0;
static _Atomic int g_thermal_cap = 0;
#define THERMAL_SAMPLE_NS (500000000ull)
static void thermal_guard_tick(uint64_t now) {
    if (!thermal_guard_enabled()) { atomic_store(&g_thermal_cap, 0); return; }
    uint64_t prev_sample = atomic_load_explicit(&g_thermal_last_sample_ns, memory_order_relaxed);
    if (prev_sample && (now < prev_sample || now - prev_sample < THERMAL_SAMPLE_NS)) return;
    pthread_mutex_lock(&g_thermal_mu);
    uint64_t cur = now_ns();
    prev_sample = atomic_load_explicit(&g_thermal_last_sample_ns, memory_order_relaxed);
    if (prev_sample && (cur < prev_sample || cur - prev_sample < THERMAL_SAMPLE_NS)) {
        pthread_mutex_unlock(&g_thermal_mu);
        return;
    }
    atomic_store_explicit(&g_thermal_last_sample_ns, cur ? cur : 1ull, memory_order_relaxed);
    int state = dm_thermal_now();
    if (state < 0) {
        atomic_store(&g_thermal_cap, 0);
        pthread_mutex_unlock(&g_thermal_mu);
        return;
    }
    int paced_hz = __atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED);
    int hz = paced_hz > 0 ? paced_hz : mtl_link_hz();
    int prev_state = g_thermal_guard.last_state;
    int recovered = 0;
    int cap = thermal_guard_step(&g_thermal_guard, state, cur, hz, &recovered);
    g_thermal_guard.last_state = state;
    atomic_store(&g_thermal_cap, cap);
    pthread_mutex_unlock(&g_thermal_mu);
    if (prev_state >= 0 && state != prev_state) {
        LOG("[thermal] state %s(%d) -> %s(%d): ceiling %d fps (display %d Hz)",
            thermal_state_name(prev_state), prev_state, thermal_state_name(state), state, cap, hz);
    } else if (prev_state < 0 && state >= THERMAL_SERIOUS) {
        LOG("[thermal] initial state %s(%d): ceiling %d fps (display %d Hz)",
            thermal_state_name(state), state, cap, hz);
    }
    if (recovered) {
        LOG("[thermal] recovered after >=5s at <=fair (%s): ceiling released", thermal_state_name(state));
    }
}
/* Base held rate before TOTK_THERMAL_GUARD (0: not explicitly held). */
static int game_base_hold_fps(void) {
    int cut = runtime_cutscene_fps();
    if (cut > 0) return cut;
    int rate = 0;
    if (runtime_game_fps_limit() == 30 || phone_holds_30()) rate = 30;
    else {
        int m = mfx_hold_fps(mfx_enabled());
        rate = m ? m : atomic_load(&g_fps_lock);
    }
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
    /* Keep the physical refresh rate for present_ticks. A 120 Hz screen
       needs two refreshes per game frame even with TOTK_UNCAPPED=0. */
    if (rate > 60 || (!rate && !g_uncapped && g_hz == 60 && __atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED) > 60)) rate = 60;
#endif
    return rate;
}
/* The rate the game is held at now (0: not held): a cutscene's own rate first (runtime_cutscene_fps), then 30 for a movie or
   the phone's hold, then 30 / 40 / 50 / 60 for interpolation 30+30 / 40+40 / 50+50 / 60+60, else the frame lock,
   bounded above by TOTK_THERMAL_GUARD without overriding a lower user cap or lower g_hz clock ceiling. */
static int game_hold_fps(void) {
    int rate = game_base_hold_fps();
    if (runtime_cutscene_fps() > 0) return rate;
    if (thermal_guard_enabled()) rate = apply_thermal_ceiling(rate, g_hz, atomic_load(&g_thermal_cap));
    return rate;
}
/* The leaderboard's pacing (runtime/board_upload.h): interp is the interpolation mode as the game's held rate (1: on
   without a held rate, 0: off); lock is the rate the game is held at without interpolation (0: not held). */
void nvn_board_pacing(int *lock, int *interp) {
    int m = mfx_enabled(), hold = mfx_hold_fps(m);
    *interp = m == MFX_OFF ? 0 : hold ? hold : 1;
    *lock = m == MFX_OFF ? game_hold_fps() : 0;
}
static int uncapped_now(void) { int m = mfx_enabled(); return g_uncapped && !game_hold_fps() && (m == MFX_OFF || m == MFX_MAX); }
/* A held rate on a display whose rate is not a multiple of it (30 on the user's 100 Hz): the game is paced by our own clock
   at exactly that rate instead of by the display link (3 refreshes would be 33 fps); the display link still shows each
   picture at a refresh. */
/* 40+40 on an 80 Hz link (mtl_link_hz) too, although 80 divides: a frame that misses its refresh starts at the next one and the
   lost time is never made up, so the GPU looks idle and macOS keeps it slow. Ocarina of Time at 2K in Low Power Mode (M4 Max,
   2026-12-26): 26-33 fps by the refreshes, 36-40 by our clock, where 50+50 (our clock) held. */
/* 60 a second (the 60 lock, 60+60) on a ProMotion display too: by the refreshes, macOS showed every second picture 4 ms
   late for tens of seconds (12.5 + 20.8 ms) with the GPU half idle, and 60+60 lost real pictures. Ocarina of
   Time, M4 Max, Low Power Mode, 2026-12-27: pictures as long as the one before 7-84 % by the refreshes, 58-98 % by our clock;
   60+60 showed 51 of 60 real pictures a second, 58-59 by our clock. 30+30 got worse (22 % uneven against none) and stays on
   the refreshes. Default on in Ocarina of Time and Breath of the Wild NS2 on macOS; TOTK_OWN_CLOCK=0 / 1, flag own_clock. */
#if defined(GAME_OOT) || (defined(GAME_BOTW2) && !TARGET_OS_IPHONE)
enum { OWN_CLOCK_DEFAULT = 1 };
#else
enum { OWN_CLOCK_DEFAULT = 0 };
#endif
int mtl_display_holds_any(void);   // nvn_mtl.m
static _Atomic int g_own_clock = -1;
static int own_clock_on(void) {
    int v = atomic_load(&g_own_clock);
    if (v < 0) { const char *e = getenv("TOTK_OWN_CLOCK"); v = e && *e ? strcmp(e, "0") != 0 : OWN_CLOCK_DEFAULT; atomic_store(&g_own_clock, v); }
    return v;
}
void nvn_own_clock_set(int on) { atomic_store(&g_own_clock, on != 0); LOG("[flag] own_clock = %d", on != 0); }
static int mfx_own_clock(void) { int r = game_hold_fps(); return r && (g_paced_hz <= 0 || g_paced_hz % r || (r == 40 && g_paced_hz == 80) || (r == 60 && g_paced_hz == 120 && own_clock_on() && mtl_display_holds_any())); }
/* Opt-in until live scene/clock validation (Breath of the Wild: on by default, UNCAPPED_INTERVAL_FROM_ENV in nvn_obj.h).
   Only applies to the existing Mac real-time uncapped path; original timing, MetalFX and deterministic tests
   retain the guest interval. GPU/texture lifetime waits are unchanged. */
static _Atomic int g_uncapped_interval = -1;
void nvn_set_uncapped_interval(int on) {
    atomic_store(&g_uncapped_interval, on != 0);
    LOG("[flag] uncapped_interval = %d", on != 0);
}
static int uncapped_interval_on(void) {
    int v = atomic_load(&g_uncapped_interval);
    if (v < 0) { const char *e = getenv("TOTK_UNCAPPED_INTERVAL"); v = UNCAPPED_INTERVAL_FROM_ENV(e); atomic_store(&g_uncapped_interval, v); }
    return v;
}
static double g_rt_comp_ms;   // 当前声明的实时计算量（ms；0 = 未声明） | Currently declared real-time computation amount (ms; 0 = not declared)
static double g_rt_period_ms;
static void sleep_until_ns(uint64_t dl);
static uint64_t present_period(const win_t *o);
static unsigned present_ticks(const win_t *o);
extern void runtime_frame_step_update(uint64_t now_ns) __attribute__((weak_import));
extern void movie_host_tick(void) __attribute__((weak_import));   /* TOTK runtime/movie_host.c: pre-rendered cutscenes at their own frame rate */
__attribute__((weak)) void dm_main_yield_stats(uint64_t *n, uint64_t *ns) { *n = 0; *ns = 0; }   // 宿主 hle_thread.c 提供真值；图形单测里为 0 | The host's hle_thread.c provides the ground truth; 0 in graphics unit tests
__attribute__((weak)) uint32_t dm_guest_work_qos(unsigned *count) { if (count) *count = 0; return QOS_CLASS_UNSPECIFIED; }
extern uint32_t mtl_present_qos(void);
uint64_t g_frame_pub;
static uint64_t g_acq_wait_ns, g_pq_wait_ns;   // 取图里节拍等待 / 等出图队列归还的累计，出图时按帧记（一帧内可有多次取图） | Accumulated display-link wait / wait for the present queue to return inside acquire, recorded per frame at present (there can be several acquires within one frame)
uint64_t dm_nvn_frame_count(void) { return __atomic_load_n(&g_frame, __ATOMIC_RELAXED); }
/* nvn_pace_follow (after nxnative b010f2b8): a frame the display link paced restarts the beat at its present. TOTK_PACE_FOLLOW=0:
   every present steps the beat by one period, as before (it ran ahead of real time while the link paced faster than the period). */
static int pace_follow_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("TOTK_PACE_FOLLOW"); on = !(e && !strcmp(e, "0")); if (!on) LOG("[nvn] TOTK_PACE_FOLLOW=0: the beat steps by one period at every present, also for frames the display link paced"); } return on; }
extern uint64_t g_t0_ns;   // 宿主进程起点（main.c；UIMSG 时间戳同基） | Host process start point (main.c; same base as the UIMSG timestamps)
NVN(nvnWindowAcquireTexture, NVNwindowAcquireTextureResult, NVNwindow *w, NVNsync *s, int *idx) {
    NVN_BLOCKING();
    totk_tl(TL_ACQ_IN, 0, 0);
    win_t *o = (win_t *)w;
    *idx = o->active ? o->next++ % o->active : 0;
    // 垂直同步阻塞在这里（真机 NVN：交换链里的贴图都在等显示时，等下一张被释放），不在出图里——游戏常持锁调出图
    // Vsync blocks here (real-device NVN: when all textures in the swapchain are waiting for display, wait for the next one to be released), not in present -- the game often calls present while holding a lock
    uint64_t at = *idx < 4 ? o->avail[*idx] : 0, now = dm_detclock_enabled() ? guest_ns() : now_ns(), wait = at > now ? at - now : 0;
    o->follow = 0;   // 1 only where the display link paced this frame: present then restarts the beat at it (nvn_pace_follow); 0: the slot time paced it, as before
    if (!dm_detclock_enabled()) {   // 取图线程登记为时间约束线程（不再只在「来早了」时才登记：热态一直落后时也要声明） | Register the acquire thread as a time-constraint thread (no longer registered only when it "arrived early": it must also declare itself when it is constantly behind in the hot state)
        thermal_guard_tick(now);
        static uint64_t rt_period; uint64_t period = present_period(o);
        if (period && rt_period != period) { rt_period = period; set_time_constraint(period); }
        rt_comp_tick(period);
        int link_paced = mtl_link_active() && !uncapped_now() && !mfx_own_clock();
        mtl_link_paced_ticks(link_paced ? present_ticks(o) : 0);   // the display link holds this frame's picture for its whole-refresh period when it spans two or more (#2389, nvn_mtl.m)
        if (link_paced) { if (mtl_link_wait_tick(period ? 2 * period : 33333333ull, present_ticks(o))) o->follow = pace_follow_on(); else if (wait) sleep_until_ns(at); }   // DM_PRESENT_LINK：节拍完全跟显示节拍（跑得快就等下一拍，落后立刻走）；自己的 60 Hz 时钟只作等不到节拍时的兜底 | DM_PRESENT_LINK: pacing fully follows the display link (wait for the next display-link tick when running fast, go immediately when behind); our own 60 Hz clock is only the fallback when no display-link tick arrives
        else if (wait) sleep_until_ns(at);
    } else {   // DM_DETCLOCK_PACE=1（画面闸门用）：客体时钟按帧走的同时，每帧墙钟不短于一个步长——帧数与游戏内时间确定，后台加载线程每帧至少有一个步长的墙钟可用； | DM_DETCLOCK_PACE=1 (used by the screenshot gate): while the guest clock advances per frame, each frame's wall clock is no shorter than one step -- frame count and in-game time are deterministic, and the background loading thread has at least one step of wall clock available per frame;
               // 机器满载时帧只会更慢、后台得到的墙钟只会更多，所以「消息后第 N 帧」截到的画面与负载无关
               // When the machine is fully loaded frames only get slower and the background only gets more wall clock, so the picture captured at "the Nth frame after the message" is independent of load
        mtl_link_paced_ticks(0);
        static int pace = -1; static uint64_t step, last;
        if (pace < 0) { const char *e = getenv("DM_DETCLOCK_PACE"), *d = getenv("DM_DETCLOCK"); step = d ? strtoull(d, 0, 0) : 0; pace = e && atoi(e) && step; }
        if (pace) { if (last && now_ns() < last + step) sleep_until_ns(last + step); last = now_ns(); }
    }
    g_acq_wait_ns += wait; trow(g_frame, "@late_ms", wait ? (now_ns() - at) / 1e6 : 0);
    // 该张上一次出图还没被出图线程处理完（显示跟不上、落后一整轮交换链）：等它归还，再交给游戏画
    // The previous present of this texture has not yet been processed by the present thread (display cannot keep up, a whole swapchain round behind): wait for it to be returned, then hand it to the game to draw
    if (async_replay() && *idx < 4 && g_xp_win == o) x_wait_job(g_xp_job[*idx]);   // TOTK: that image's last present has run (its ticket is set)
    else qo_wait_present(*idx);   // queued presents (OOT_QO_ASYNC): the same
    uint64_t tk = *idx < 4 ? o->ticket[*idx] : 0;
    if (tk) { uint64_t w0 = now_ns(); mtl_present_wait(tk); g_pq_wait_ns += now_ns() - w0; }
    /* TOTK: the acquire sync means "this swapchain texture is no longer read by the display path". mtl_present_wait above
       already waited until the GPU finished the present copy that last read this texture, and every later use of it is
       ordered after that copy on the one Metal queue. Fencing the sync to the newest submission instead (the D2R behaviour,
       TOTK_ACQ_SYNC=old) made the game's CPU wait for the whole previous frame here, so replay and GPU of consecutive
       frames never overlapped and the GPU idled between frames. Bit 1 of fenced marks acquire syncs for TOTK_SYNC_LOG. */
    if (s) { static int old_sync = -1; if (old_sync < 0) { const char *e = getenv("TOTK_ACQ_SYNC"); old_sync = e && !strcmp(e, "old"); }
             int tok = 0; uint64_t v = old_sync ? fence_now(&tok) : 0;
             qo_sync_publish((sync_t *)s, tok ? 7u : 3u, v); }
    totk_tl(TL_ACQ_OUT, (uint64_t)*idx, 0); qtrace("acquire", w, *idx, (long)(uintptr_t)s);
    return NVN_WINDOW_ACQUIRE_TEXTURE_RESULT_SUCCESS;
}
#ifdef GAME_BOTW
/* NVN 53 (Breath of the Wild 1.6.0, botw.md): the queue-side acquire. The same wait as nvnWindowAcquireTexture without a
   sync: it returns once the texture may be drawn into, and every later GPU use of it is ordered after the present copy on
   the one Metal queue. */
NVN(nvnQueueAcquireTexture, NVNqueueAcquireTextureResult, NVNqueue *q, NVNwindow *w, int *idx) {
    (void)q;
    int ok = h_nvnWindowAcquireTexture(w, NULL, idx) == NVN_WINDOW_ACQUIRE_TEXTURE_RESULT_SUCCESS;
    { static int n; win_t *o = (win_t *)w;
      if (n < 6) { n++; LOG("[nvn] QueueAcquireTexture -> %d (texture serial %llu; swapchain %llu / %llu)", *idx,
                            (unsigned long long)(*idx >= 0 && *idx < o->ntex ? CTX(o->tex[*idx])->serial : 0),
                            (unsigned long long)CTX(o->tex[0])->serial, (unsigned long long)(o->ntex > 1 ? CTX(o->tex[1])->serial : 0)); } }
    return ok ? NVN_QUEUE_ACQUIRE_TEXTURE_RESULT_SUCCESS : NVN_QUEUE_ACQUIRE_TEXTURE_RESULT_NATIVE_ERROR;
}
#endif

// 帧边界：每次出图打印 / 落盘本帧各 NVN 函数调用次数
// Frame boundary: on each present, print / write to disk the call count of each NVN function for this frame
static uint64_t g_prev[NVN_NFUNC];
static FILE *g_tsv;
/* DM_NVN_TSV rows go to memory and a writer thread puts them in the file once a second (2026-11-17): written and flushed
   on the presenting thread every frame, a busy external drive held presents for 75-268 ms ([present-steps] dump-frame),
   about 30 times in a 4-minute OOT route, the measurement making the long frames it measured. */
static char *g_tb; static size_t g_tb_n, g_tb_cap; static pthread_mutex_t g_tb_mu = PTHREAD_MUTEX_INITIALIZER;
static void tsv_put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void tsv_put(const char *fmt, ...) {
    char row[256]; va_list ap; va_start(ap, fmt); int n = vsnprintf(row, sizeof row, fmt, ap); va_end(ap);
    if (n <= 0) return; if ((size_t)n >= sizeof row) n = (int)sizeof row - 1;
    pthread_mutex_lock(&g_tb_mu);
    if (g_tb_n + (size_t)n > g_tb_cap) { size_t cap = g_tb_cap ? g_tb_cap * 2 : (1u << 20); while (cap < g_tb_n + (size_t)n) cap *= 2;
        char *b = realloc(g_tb, cap); if (b) { g_tb = b; g_tb_cap = cap; } }
    if (g_tb_n + (size_t)n <= g_tb_cap) { memcpy(g_tb + g_tb_n, row, (size_t)n); g_tb_n += (size_t)n; }
    pthread_mutex_unlock(&g_tb_mu);
}
static void tsv_flush(void) {   // the writer thread and exit only
    static pthread_mutex_t io = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&io);
    pthread_mutex_lock(&g_tb_mu); char *b = g_tb; size_t n = g_tb_n; g_tb = NULL; g_tb_n = g_tb_cap = 0; pthread_mutex_unlock(&g_tb_mu);
    if (b && n && g_tsv) { fwrite(b, 1, n, g_tsv); fflush(g_tsv); }
    free(b); pthread_mutex_unlock(&io);
}
static void *tsv_writer(void *arg) { (void)arg; pthread_setname_np("frames-tsv"); for (;;) { sleep(1); tsv_flush(); } return NULL; }
static void dump_frame(void) {
    static int inited, nframes = 3, calls = 1;
    if (!inited) {
        inited = 1;
        const char *e = getenv("DM_NVN_FRAMES"); if (e) nframes = atoi(e);
        const char *c = getenv("DM_NVN_TSV_CALLS"); if (c) calls = atoi(c);   // 0 = 只写 @ 计时行（真机拉文件有大小上限，调用计数行占约 2/3） | 0 = write only the @ timing rows (pulling files from a real device has a size limit, and the call-count rows take about 2/3)
        const char *t = getenv("DM_NVN_TSV"); if (t && !(g_tsv = fopen(t, "w"))) LOG("【红】打不开 %s", t);
        if (g_tsv) {
            fprintf(g_tsv, "# kind: nvn-per-frame  name 为 NVN 函数名时值 = 调用次数；@ 开头为计时埋点（ms / 个）\nframe\tname\tvalue\n"); fflush(g_tsv);
            pthread_t th; if (!pthread_create(&th, NULL, tsv_writer, NULL)) pthread_detach(th);
            atexit(tsv_flush);
        }
    }
    uint64_t total = 0; unsigned nfn = 0;
    char line[8192]; size_t o = 0; line[0] = 0;
    uint64_t f0 = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < NVN_NFUNC; i++) {
        uint64_t c = atomic_load(&nvn_slot[i].cnt), d = c - g_prev[i];
        g_prev[i] = c;
        if (!d) continue;
        total += d; nfn++;
        if (g_tsv && calls) tsv_put("%llu\t%s\t%llu\n", f0, nvn_names[i], d);
        if (f0 <= (uint64_t)nframes && o < sizeof line - 96) o += snprintf(line + o, sizeof line - o, " %s=%llu", nvn_names[i] + 3, d);
    }
    if (f0 <= (uint64_t)nframes) LOG("[nvn] %s %llu：%u 个函数 %llu 次调用 |%s", f0 ? "帧" : "初始化", f0, nfn, total, line);
    else if (f0 % 300 == 0) LOG("[nvn] 帧 %llu：%u 个函数 %llu 次调用", f0, nfn, total);
    uint64_t nf = __atomic_add_fetch(&g_frame, 1, __ATOMIC_RELAXED); __atomic_store_n(&g_frame_pub, nf, __ATOMIC_RELEASE); cs_dump();
    /* TOTK_BENCH_FRAMES=<file> (benchmark, 2026-10-20): "<frame> <ns>" at every game frame, on the clock the survey
       reports use (scripts/bench_run.py cuts the run into its fly segments by those frame numbers). */
    { static FILE *bf; static int on = -1;
      if (on < 0) { const char *e = getenv("TOTK_BENCH_FRAMES"); on = e && *e && (bf = fopen(e, "w")) != NULL; }
      if (on) { fprintf(bf, "%llu %llu\n", (unsigned long long)nf, (unsigned long long)clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
                if (!(nf % 60)) fflush(bf); } }
    { void runtime_watch_tick(uint64_t); runtime_watch_tick(nf); }   // TOTK diagnostic write watchpoint (TOTK_WATCH_ADDR)
    // 每 300 帧读一次常驻内存，交图形层打内存读数行（mtl_mem_stat，低频封顶）。内存看门狗：常驻超过上限就报红自行退出——只在 Mac 宿主上缺省开（24 GB：宿主内存失控
    // 会把整机拖进内核崩溃，同机别的程序两次如此），或测试时用 DM_MEM_CAP_GB=<整数> 指定；玩家的 iOS 包不设上限（被系统杀之前自己退没有意义，反而多一种闪退）
    // Every 300 frames read resident memory and hand it to the graphics layer to print the memory readout line (mtl_mem_stat, low frequency, capped). Memory watchdog: when resident memory exceeds the cap, log a failure and exit on its own. On by default only on the Mac host (24 GB: runaway host memory
    // drags the whole machine into a kernel panic, which happened twice with other programs on the same machine), or set for tests with DM_MEM_CAP_GB=<integer>; the player's iOS app has no cap (exiting before the system kills it is pointless and only adds another kind of crash)
    if (nf % 300 == 0) { task_vm_info_data_t vi; mach_msg_type_number_t cnt = TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &cnt) == KERN_SUCCESS) { unsigned long long mb = (unsigned long long)(vi.phys_footprint >> 20); void mtl_mem_stat(unsigned long long, unsigned long long); mtl_mem_stat(nf, mb);
            static long cap = -1; if (cap < 0) { const char *e = getenv("DM_MEM_CAP_GB"); cap = e ? atol(e) : DM_MEM_CAP_DEFAULT_GB; }
            if (cap > 0 && mb > (unsigned long long)cap * 1024) { LOG("【红】内存看门狗：常驻 %llu MB 超过上限 %ld GB（帧 %llu），自行退出", mb, cap, (unsigned long long)nf); mng__fail(86, "exit-mem-watchdog", "the memory watchdog: footprint %llu MB over the %ld GB cap (frame %llu; DM_MEM_CAP_GB)", mb, cap, (unsigned long long)nf); } } }
    dm_guest_frame_tick();   // 确定性客体时钟（DM_DETCLOCK，宿主 hle_os.c）：每次出图推进固定步长；未开为空操作 | Deterministic guest clock (DM_DETCLOCK, host hle_os.c): each present advances a fixed step; a no-op when not enabled
}
// ---------- 计时埋点（逐帧行写进 DM_NVN_TSV：frame / @指标 / 值；每 300 帧汇总 p50 / p95 / 最大） ----------
// ---------- Timing instrumentation (per-frame rows written to DM_NVN_TSV: frame / @metric / value; every 300 frames a summary of p50 / p95 / max) ----------
#define TWIN 300
static double g_tw[6][TWIN]; static unsigned g_tn[6];
static double g_pres_iv[TWIN]; static unsigned g_presn;   // 上屏间隔（ms；−1 = 被系统丢弃，0 = 无读数） | Present interval (ms; -1 = dropped by the system, 0 = no reading)
__attribute__((weak)) double dm_brightness_now(void) { return -1; }
__attribute__((weak)) void dm_perf_present(double iv_ms) { (void)iv_ms; }   // 缺省（单测）；宿主 diag.c 的强定义：常开性能记录 perf.txt | Default (unit tests); strong definition in the host's diag.c: always-on performance record perf.txt
uint64_t dm_nvn_sub_cpu_ns(void) { return atomic_load(&g_cum_sub_cpu_ns); }   // 提交（不含出图）累计 CPU 纳秒 | Cumulative CPU nanoseconds of submit (excluding present)
__attribute__((weak)) int dm_thermal_now(void) { return -1; }   // 缺省（Mac）；iOS front_ios.m 覆盖   // 缺省（Mac）；iOS 前端 front_ios.m 的强定义覆盖它 | Default (Mac); overridden by iOS front_ios.m   // default (Mac); the strong definition in the iOS front end front_ios.m overrides it
// 长帧日志的逐帧环（GPU 时间滞后 8 帧才有，所以先存后判）
// Per-frame ring for the long-frame log (GPU time only arrives 8 frames late, so store first and judge later)
#define LFN 16
typedef struct { uint64_t f; double fr, nv, t_s, make_ms, up_mb, up_ms; unsigned pso, lib, up, rup, draws, passes, views, variants, variants_pre, variants_bg, plain_draws; double variant_ms; int ls; } lf_rec;   // ls：这一帧出图时读取画面是否盖着 | ls: whether the loading screen was covering the picture when this frame was presented
static lf_rec g_lf[LFN];
#include "fps_overlay.h"   // hitch_info: every long frame on the corner panel (the graphics unit tests link without it: weak)
extern void hitch_overlay_note(const hitch_info *h, uint64_t now_ns) __attribute__((weak));
__attribute__((weak)) void dm_longframe_note(const char *what) { LOG("[长帧] %s", what); }   // 缺省（图形单测）；宿主 diag.c 的强定义补上场景上下文并写 perf.txt | Default (graphics unit tests); the strong definition in the host's diag.c adds scene context and writes perf.txt
extern void mtl_create_ns(uint64_t *lib_ns, uint64_t *pso_ns); extern uint64_t mtl_upload_bytes(void); extern void mtl_pkg_stats(uint64_t *uploads, uint64_t *reuploads);
extern void mtl_wait_stats(uint64_t *plib_ns, uint64_t *pso_ns); extern void mtl_scan_stats(uint64_t *shader_ns, uint64_t *pso_ns);
extern void totk_rt_submit_stats(uint64_t *wait_n, uint64_t *wait_ns, uint64_t *sync_n, uint64_t *sync_ns);
__attribute__((weak)) void dm_core_wait_stats(uint64_t *self_ns, uint64_t *all_ns, uint64_t *all_n) { *self_ns = *all_ns = *all_n = 0; }
__attribute__((weak)) void dm_svc_stats(uint64_t *a, uint64_t *b, uint64_t *c, uint64_t *d, uint64_t *e, uint64_t *f, uint64_t *g) { *a = *b = *c = *d = *e = *f = *g = 0; }   // runtime/threads.c (TOTK_SVC_STATS)
__attribute__((weak)) uint64_t dm_svc_kind_count(int n) { (void)n; return 0; }
__attribute__((weak)) uint64_t dm_svc_kind_ns(int n) { (void)n; return 0; }
__attribute__((weak)) void dm_sched_stats(uint64_t ns[4], uint64_t n[4]) { for (int i = 0; i < 4; i++) ns[i] = n[i] = 0; }   // runtime/threads.c; 0 in the graphics unit tests
extern uint64_t mtl_view_stats(void); extern void mtl_variant_stats(uint64_t *n, uint64_t *ns, uint64_t *pre, uint64_t *bg, uint64_t *plain);
/* TOTK_LONGFRAME_DETAIL=1: a long-frame line also names the frame's draws, render passes and new texture views, to tell a
   frame that drew far more than usual from one that met many textures for the first time, and the patched shader
   variants compiled from source while it was replayed (2026-10-21: in-world frames of 100-310 ms with the usual work,
   one render pass taking almost all of it, the replay thread in border_src / vs_fn_for). */
static int lf_detail(void) { static int on = -1; if (on < 0) { const char *e = getenv("TOTK_LONGFRAME_DETAIL"); on = e && !strcmp(e, "1"); } return on; }
static const char *const g_tname[6] = {"帧时间", "出帧工作", "NVN 提交+出图", "GPU", "翻译层录制期", "翻译层提交期"};
static void tpush(int k, double v) { g_tw[k][g_tn[k]++ % TWIN] = v; }
// 发热归因（iOS DM_HEAT）：每帧 GPU 毫秒另存一圈，取「上次取数以来」的均值 / p95（最多最近 HRN 帧），与计时汇总的 300 帧窗口互不干扰
// Thermal attribution (iOS DM_HEAT): per-frame GPU milliseconds are kept in a separate ring, taking the mean / p95 "since the last read" (at most the last HRN frames), without interfering with the timing summary's 300-frame window
#define HRN 1024
static double g_hr[HRN]; static uint64_t g_hn, g_hn_read;
static int dcmp(const void *a, const void *b);
void nvn_gpu_recent(double *avg, double *p95, unsigned *n) {
    uint64_t hi = g_hn, lo = g_hn_read > hi ? hi : g_hn_read; if (hi - lo > HRN) lo = hi - HRN; g_hn_read = hi;
    unsigned c = (unsigned)(hi - lo); static double v[HRN]; double s = 0;
    for (unsigned i = 0; i < c; i++) { v[i] = g_hr[(lo + i) % HRN]; s += v[i]; }
    qsort(v, c, sizeof *v, dcmp); *n = c; *avg = c ? s / c : -1; *p95 = c ? v[(c * 95) / 100 < c ? (c * 95) / 100 : c - 1] : -1;
}
static int dcmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static void tsummary(uint64_t frame) {
    char line[1024]; size_t o = 0;
    for (int k = 0; k < 6; k++) {
        unsigned n = g_tn[k] < TWIN ? g_tn[k] : TWIN; if (!n) continue;
        double v[TWIN]; memcpy(v, g_tw[k], n * sizeof *v); qsort(v, n, sizeof *v, dcmp);
        o += snprintf(line + o, sizeof line - o, " %s p50 %.2f / p95 %.2f / 最大 %.2f ms（%u 帧）；", g_tname[k], v[n / 2], v[(n * 95) / 100 < n ? (n * 95) / 100 : n - 1], v[n - 1], n);
    }
    LOG("[nvn] 计时 至帧 %llu：%s", frame, line);
    { unsigned n = g_tn[0] < TWIN ? g_tn[0] : TWIN, over = 0; double v[TWIN];   // 帧间隔另起一行（M1 基线）：本窗口 > 16.7 ms 帧数与 p99 | frame interval gets its own line (M1 baseline): number of frames > 16.7 ms in this window and p99
      if (n) { memcpy(v, g_tw[0], n * sizeof *v); qsort(v, n, sizeof *v, dcmp); for (unsigned i = 0; i < n; i++) over += v[i] > 16.7;
        LOG("[nvn] 帧间隔 至帧 %llu：>16.7ms %u / %u 帧，p99 %.2f ms", frame, over, n, v[(n * 99) / 100 < n ? (n * 99) / 100 : n - 1]); } }
    { unsigned n = g_presn < TWIN ? g_presn : TWIN, k = 0, drop = 0, discard = 0; double v[TWIN];   // 上屏：掉帧 = 间隔 > 16.7 × 1.5 ms 或被丢弃 | on-screen present: dropped frame = interval > 16.7 × 1.5 ms or discarded
      for (unsigned i = 0; i < n; i++) { double x = g_pres_iv[i]; if (x < 0) { drop++; discard++; } else if (x > 0) { v[k++] = x; drop += x > 25.0; } }
      task_vm_info_data_t vi; mach_msg_type_number_t vc = TASK_VM_INFO_COUNT; double fp = task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &vc) == KERN_SUCCESS ? vi.phys_footprint / 1048576.0 : -1;
      double br = dm_brightness_now();   // footprint / 亮度随上屏行带出：不依赖拍入口观测门（营地局也有） | footprint / brightness are carried on the on-screen present row: does not depend on the tick-entry observation gate (camp runs have it too)
      if (k) { qsort(v, k, sizeof *v, dcmp); LOG("[nvn] 上屏 至帧 %llu：%u 帧，掉帧 %u（丢弃 %u），p99 %.2f ms；footprint %.0f MiB；亮度 %.2f；温控 %d", frame, k + discard, drop, discard, v[(k * 99) / 100 < k ? (k * 99) / 100 : k - 1], fp, br, dm_thermal_now()); }
      g_presn = 0; }
    { static uint64_t pi, pc, pd, pf; uint64_t ci = atomic_load(&g_cum_sub_instr), cc = atomic_load(&g_cum_sub_cpu_ns), ps_, dr_; mtl_stats(&ps_, &dr_);   // 翻译层 | translation layer
      if (pf && frame > pf && dr_ > pd) LOG("[nvn] 翻译 至帧 %llu：每次绘制 %.0f 条指令，每帧提交 %.2f M 条 / CPU %.3f ms，每帧绘制 %.0f", frame,
          (double)(ci - pi) / (double)(dr_ - pd), (ci - pi) / 1e6 / (double)(frame - pf), (cc - pc) / 1e6 / (double)(frame - pf), (double)(dr_ - pd) / (double)(frame - pf));
      { static uint64_t pae, par; uint64_t ae, ar; mtl_args_stats(&ae, &ar);   // TOTK: argument blocks encoded vs rebound unchanged
        if (pf && frame > pf) LOG("[nvn] 参数块 至帧 %llu：每帧新编 %.0f 个，复用 %.0f 个（%.0f%%）", frame, (double)(ae - pae) / (double)(frame - pf), (double)(ar - par) / (double)(frame - pf),
                                  ae - pae + ar - par ? 100.0 * (double)(ar - par) / (double)(ae - pae + ar - par) : 0.0);
        pae = ae; par = ar; }
      { extern uint64_t g_draw_skip[16]; static uint64_t prev[16]; char b[512]; size_t o = 0; b[0] = 0;
        static const char *why[] = {"no-program", "zero-source", "defer-take", "render-disabled", "raster-discard", "cull-both", "scissor-empty", "deferred", "no-encoder", "no-pipeline", "viewport-empty", "primitive",
                                    "clear-render-disabled", "cond-disabled", "cond-unknown", "shader-missing"};   // TOTK: 12-14 conditional rendering (see cond_eval); 15 a shader variant the iPhone does not have yet, or (Mac, async shaders) a variant or pipeline still prepared in the background
        for (int i = 0; i < 16; i++) { uint64_t d = g_draw_skip[i] - prev[i]; prev[i] = g_draw_skip[i]; if (d && o < sizeof b - 48) o += snprintf(b + o, sizeof b - o, " %s=%llu", why[i], (unsigned long long)d); }
        if (o) LOG("[nvn] TOTK 回放丢弃的绘制 至帧 %llu:%s", frame, b); }
      { static uint64_t py, pk, pw; uint64_t cy = atomic_load(&g_cum_sub_cyc), ck = atomic_load(&g_cum_sub_sys_ns), cw = atomic_load(&g_cum_sub_wall_ns);
        if (pf && frame > pf && ci > pi && cy > py) { double nf = (double)(frame - pf), cyc = (double)(cy - py), cpu = (double)(cc - pc);
          qos_class_t qc = QOS_CLASS_UNSPECIFIED; int rp = 0; pthread_get_qos_class_np(pthread_self(), &qc, &rp);
          uint64_t aw = 0, ag = 0; int an = 0; void mtl_alloc_stats(uint64_t *, uint64_t *, int *); mtl_alloc_stats(&aw, &ag, &an);
          static uint64_t pyn, pyns; uint64_t yn = 0, yns = 0; dm_main_yield_stats(&yn, &yns);
          LOG("[nvn] 翻译细项 至帧 %llu：每帧提交 周期 %.2f M（每条指令 %.2f 周期）、CPU %.3f ms 其中内核态 %.3f ms、墙钟 %.3f ms；平均主频 %.2f GHz（周期 / CPU 时间）；本线程 QoS %#x；分配器池 %d 个、累计等 GPU %llu 次；实时声明计算 %.2f ms；主线程让出 每帧 %.0f 次 / %.3f ms", frame,
              cyc / 1e6 / nf, cyc / (double)(ci - pi), cpu / 1e6 / nf, (double)(ck - pk) / 1e6 / nf, (double)(cw - pw) / 1e6 / nf, cpu > 0 ? cyc / cpu : 0, (unsigned)qc, an, (unsigned long long)aw, g_rt_comp_ms, (double)(yn - pyn) / nf, (double)(yns - pyns) / 1e6 / nf); pyn = yn; pyns = yns; }
        { static uint64_t pun, puns; uint64_t un = 0, uns = 0; void mtl_upload_wait_stats(uint64_t *, uint64_t *); mtl_upload_wait_stats(&un, &uns);
          if (pf && frame > pf) LOG("[nvn] 上传槽等待 至帧 %llu：每帧 %.2f 次 / %.3f ms", frame, (double)(un - pun) / (double)(frame - pf), (double)(uns - puns) / 1e6 / (double)(frame - pf));
          pun = un; puns = uns; }
        { static uint64_t pcc; uint64_t mtl_chunk_commits(void), cc = mtl_chunk_commits();
          if (pf && frame > pf) LOG("[nvn] 分段提交 至帧 %llu：每帧额外 %.2f 段", frame, (double)(cc - pcc) / (double)(frame - pf));
          pcc = cc; }
        if (synclog_env() && pf && frame > pf) { static uint64_t pc[2], pb[2], pn[2], pw[2]; double nf = (double)(frame - pf);
          for (int k = 0; k < 2; k++) { uint64_t c = atomic_load(&g_sw_calls[k]), b = atomic_load(&g_sw_blocked[k]), n = atomic_load(&g_sw_ns[k]), w = atomic_load(&g_sw_newest[k]);
            LOG("[nvn] CPU 等同步 至帧 %llu：%s 每帧 %.2f 次，其中真的等 %.2f 次 / %.3f ms，等的是最近一次提交 %.2f 次", frame, k ? "取图同步" : "栅栏同步", (c - pc[k]) / nf, (b - pb[k]) / nf, (n - pn[k]) / 1e6 / nf, (w - pw[k]) / nf);
            pc[k] = c; pb[k] = b; pn[k] = n; pw[k] = w; } }
        { static uint64_t pv[6]; uint64_t v[6]; void mtl_blit_stats(uint64_t[6]); mtl_blit_stats(v);
          if (pf && frame > pf) { double nf = (double)(frame - pf);
            LOG("[nvn] 拷贝编码器 至帧 %llu：每帧 %.1f 个（其中打断渲染通道 %.1f）；uniform 更新 %.1f 次（打断 %.1f），缓冲拷贝 %.1f 次（打断 %.1f）", frame,
                (v[0] - pv[0]) / nf, (v[1] - pv[1]) / nf, (v[2] - pv[2]) / nf, (v[3] - pv[3]) / nf, (v[4] - pv[4]) / nf, (v[5] - pv[5]) / nf); }
          memcpy(pv, v, sizeof pv); }
        { static uint64_t pv[5]; uint64_t v[5]; void mtl_dispatch_barrier_stats(uint64_t[5]); mtl_dispatch_barrier_stats(v);   // nvn_dispatch_order.h (DM_NVN_DISPATCH_BARRIER=game)
          if (pf && frame > pf && memcmp(v, pv, sizeof pv)) LOG("[nvn] compute dispatches up to frame %llu: %llu after a barrier of the game's, %llu after a host operation, %llu in the full order (a binding with no range), %llu with no barrier, %llu after a host operation in their argument resolution (DM_NVN_DISPATCH_BARRIER)", frame,
              (unsigned long long)(v[0] - pv[0]), (unsigned long long)(v[1] - pv[1]), (unsigned long long)(v[2] - pv[2]), (unsigned long long)(v[3] - pv[3]), (unsigned long long)(v[4] - pv[4]));
          memcpy(pv, v, sizeof pv); }
        { static uint64_t pp[4]; uint64_t v[4]; void mtl_pool_res_stats(uint64_t[4]); mtl_pool_res_stats(v);   // TOTK: memory pools resident on first GPU use (nvn_mtl.m pool_res)
          if (memcmp(v, pp, sizeof pp)) LOG("[nvn] 内存池 至帧 %llu：在册 %llu 个 / %llu MB，其中已放进驻留集 %llu 个 / %llu MB", frame,
              (unsigned long long)v[0], (unsigned long long)(v[1] >> 20), (unsigned long long)v[2], (unsigned long long)(v[3] >> 20));
          memcpy(pp, v, sizeof pp); }
        { static uint64_t pk[2]; uint64_t v[3]; void mtl_keepalive_stats(uint64_t[3]); mtl_keepalive_stats(v);   // TOTK: GPU keep-alive spin kernels (nvn_mtl.m keepalive_start)
          if (pf && frame > pf && v[0] > pk[0]) LOG("[nvn] GPU 保活 至帧 %llu：每帧 %.2f 个自旋核，平均 %.2f ms，最长 %.2f ms", frame, (double)(v[0] - pk[0]) / (double)(frame - pf),
              (double)(v[1] - pk[1]) / 1e3 / (double)(v[0] - pk[0]), (double)v[2] / 1e3);
          pk[0] = v[0]; pk[1] = v[1]; }
        { static uint64_t pl[4]; uint64_t v[4]; void mtl_layer_stats(uint64_t[4]); mtl_layer_stats(v);   // TOTK: layered passes (nvn_mtl.m g_lay)
          if (pf && frame > pf) { double nf = (double)(frame - pf);
            LOG("[nvn] 渲染通道 至帧 %llu：每帧 %.1f 个，其中分层通道 %.2f 个，并入的设目标 %.2f 次，因绘制不能写层号退回 %.2f 次", frame,
                (v[0] - pl[0]) / nf, (v[1] - pl[1]) / nf, (v[2] - pl[2]) / nf, (v[3] - pl[3]) / nf); }
          memcpy(pl, v, sizeof pl); }
        { static uint64_t pr[7]; uint64_t v[7]; void mtl_ren_stats(uint64_t[7]); mtl_ren_stats(v);
          if (pf && frame > pf) { double nf = (double)(frame - pf);
            LOG("[nvn] uniform 换副本 至帧 %llu：每帧更新 %.1f 次（内容未变跳过 %.1f 次），新副本 %.1f 个 / %.1f KB，提前写回 %.2f 次，开编码器后才发现重叠 %.2f 次，表满回退 %.2f 次", frame,
                (v[0] - pr[0]) / nf, (v[6] - pr[6]) / nf, (v[1] - pr[1]) / nf, (v[2] - pr[2]) / nf / 1024, (v[3] - pr[3]) / nf, (v[4] - pr[4]) / nf, (v[5] - pr[5]) / nf); }
          memcpy(pr, v, sizeof pr); }
        { static uint64_t pv[8]; uint64_t v[8]; void mtl_pend_overlay_stats(uint64_t[8]); mtl_pend_overlay_stats(v);   // nvn_mtl.m pend_overlay_x
          if (pf && frame > pf) { double nf = (double)(frame - pf);
            for (int t = 0; t < 2; t++) { const uint64_t *c = v + 4 * t, *p = pv + 4 * t; double calls = (double)(c[0] - p[0]);
              LOG("[nvn] 待写叠加（%s）至帧 %llu：每帧 %.1f 次，每次扫描 %.1f 条、跳过已完成前缀 %.1f 条、应用 %.2f 条 | pending-write overlays (%s): per frame, scanned / completed prefix skipped / applied per call",
                  t ? "拷贝例程" : "回放", frame, calls / nf, calls ? (c[1] - p[1]) / calls : 0, calls ? (c[2] - p[2]) / calls : 0, calls ? (c[3] - p[3]) / calls : 0, t ? "copy routine" : "replay"); } }
          memcpy(pv, v, sizeof pv); }
        if (frame % 300 == 0) { unsigned wn = 0; uint32_t wq = dm_guest_work_qos(&wn); thread_extended_info_data_t xi; mach_msg_type_number_t xc = THREAD_EXTENDED_INFO_COUNT; int okx = thread_info(pthread_mach_thread_np(pthread_self()), THREAD_EXTENDED_INFO, (thread_info_t)&xi, &xc) == KERN_SUCCESS;
            thread_time_constraint_policy_data_t tp; mach_msg_type_number_t tc = THREAD_TIME_CONSTRAINT_POLICY_COUNT; boolean_t def = 0; int rt_live = thread_policy_get(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&tp, &tc, &def) == KERN_SUCCESS && !def;   // def = 1：实时策略没在生效（没设上 / 被撤） | def = 1: the real-time policy is not in effect (never set / revoked)
            LOG("[nvn] 线程策略：主线程 实时 计算 %.2f ms / 周期 %.2f ms，实时策略%s，当前优先级 %d（基础 %d，调度类 %d）；工作线程 %u 条 QoS %#x；出图 QoS %#x", g_rt_comp_ms, g_rt_period_ms, rt_live ? "在生效" : "未生效", okx ? xi.pth_curpri : -1, okx ? xi.pth_priority : -1, okx ? xi.pth_policy : -1, wn, wq, mtl_present_qos()); }
        py = cy; pk = ck; pw = cw; }
      pi = ci; pc = cc; pd = dr_; pf = frame; }
    uint64_t up, re, fa, pr; mtl_pkg_stats(&up, &re); nvn_dirty_stats(&fa, &pr);
    LOG("[nvn] 预排布贴图 首传 %llu 张、池内容变化重传 %llu 次；写保护缺页 %llu 次、宿主写前解保护 %llu 页；漏检 %llu（累计）", up, re, fa, pr, mtl_pkg_miss());
    memset(g_tn, 0, sizeof g_tn);
}
// DM_SLOWFRAME=1（测试开关，真机经日志端口读）：逐帧计时先存近 16 帧环；滞后 8 帧（GPU / 上屏时刻已回）判掉帧，
// 只对掉帧写一行「[slowframe]\t帧号\t@名=值…」进日志，另每 300 帧一行分母。不写逐帧文件：日志 tee 每行 fsync，逐行写会扰动读数
// DM_SLOWFRAME=1 (test switch, read over the log port on a real device): per-frame timings are first stored in a ring of the last 16 frames; dropped frames are judged 8 frames late (GPU / on-screen present times are back by then),
// and only for dropped frames is one line "[slowframe]\t<frame number>\t@<name>=<value>..." written to the log, plus one denominator line every 300 frames. No per-frame file is written: the log tee fsyncs every line, and writing line by line would disturb the readings
#define SRN 16
static struct { uint64_t f; int n; const char *k[64]; double v[64]; } g_sr[SRN];
static int g_slow = -1;
static int slow_on(void) { if (g_slow < 0) g_slow = getenv("DM_SLOWFRAME") != NULL; return g_slow; }
static int frame_rec(void) { return g_tsv || slow_on(); }
static void trow(uint64_t f, const char *name, double v) {
    if (g_tsv) tsv_put("%llu\t%s\t%.3f\n", f, name, v);
    if (slow_on()) { __typeof__(g_sr[0]) *r = &g_sr[f % SRN]; if (r->f != f) { r->f = f; r->n = 0; } if (r->n < 64) { r->k[r->n] = name; r->v[r->n++] = v; } }
}
static double srow(uint64_t f, const char *name, double dflt) {
    __typeof__(g_sr[0]) *r = &g_sr[f % SRN];
    if (r->f == f) for (int i = 0; i < r->n; i++) if (!strcmp(r->k[i], name)) return r->v[i];
    return dflt;
}
// 掉帧口径：上屏间隔 > 16.7×1.5 ms 或 −1；无窗口（无上屏时刻）退回出图调用间隔
// Dropped-frame definition: on-screen present interval > 16.7×1.5 ms or −1; without a window (no on-screen present time) fall back to the present call interval
static void slow_emit(uint64_t f) {
    static uint64_t judged, slow;
    double pm = srow(f, "@presented_ms", 0), fr = srow(f, "@frame_ms", 0), lim = 1000.0 / 60 * 1.5;
    int has = mtl_has_window(), bad = has ? (pm > lim || pm < 0) : fr > lim;
    if (has ? pm != 0 : fr != 0) judged++;
    if (bad) {
        slow++;
        char b[4096]; size_t o = snprintf(b, sizeof b, "[slowframe]\t%llu", f);
        __typeof__(g_sr[0]) *r = &g_sr[f % SRN];
        for (int i = 0; i < r->n && o < sizeof b - 64; i++) o += snprintf(b + o, sizeof b - o, "\t%s=%.3f", r->k[i], r->v[i]);
        double m = 0; for (uint64_t p = f >= 3 ? f - 3 : 0; p < f; p++) { double x = srow(p, "@frame_ms", 0); if (x > m) m = x; }
        snprintf(b + o, sizeof b - o, "\t@prev3_max_frame_ms=%.3f", m);
        fprintf(stderr, "%s\n", b);
    }
    if (f % 300 == 0) fprintf(stderr, "[slowframe]\t#\t至帧 %llu\tjudged=%llu\tslow=%llu\t判据=%s\n", f, judged, slow, has ? "上屏间隔" : "出图调用间隔（无窗口）");
}
// 时间约束（实时）线程的声明：周期 = 出图周期，约束 = 周期，计算 = 这条线程每帧实际要用的 CPU 时间。
// 原先计算量写死 2 ms，而游戏主线程（游戏逻辑 + 录制 + 提交回放）热态每帧约 10 ms——声明与实际差 5 倍：
// 实时线程超出自己声明的计算量会被系统降级处理，性能控制器也按声明定频（系统就是靠这份声明得知帧期限和工作量的）。
// DM_RT_COMP=<毫秒> 固定声明；缺省 auto = 每 120 帧取本线程每帧 CPU 时间的 p90，与已声明值差 > 15% 就重新声明（上限 0.9 × 周期）。
// Declaration for the time-constraint (real-time) thread: period = present period, constraint = period, computation = the CPU time this thread actually needs per frame.
// The computation used to be hard-coded at 2 ms, while the game main thread (game logic + recording + submit replay) takes about 10 ms per frame when hot - a 5× gap between declared and actual:
// a real-time thread that exceeds its declared computation gets demoted by the system, and the performance controller also sets frequency from the declaration (this declaration is how the system learns the frame deadline and the workload).
// DM_RT_COMP=<ms> fixes the declaration; default auto = every 120 frames take the p90 of this thread's per-frame CPU time and re-declare if it differs from the declared value by > 15% (capped at 0.9 × period).
static void set_time_constraint_comp(uint64_t period_ns, uint64_t comp_ns) {
    static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);
    if (comp_ns < 1000000ull) comp_ns = 1000000ull; if (comp_ns > period_ns * 9 / 10) comp_ns = period_ns * 9 / 10;
    thread_time_constraint_policy_data_t p = {
        .period = (uint32_t)(period_ns * tb.denom / tb.numer), .computation = (uint32_t)(comp_ns * tb.denom / tb.numer),
        .constraint = (uint32_t)(period_ns * tb.denom / tb.numer), .preemptible = 1};
    kern_return_t kr = thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    if (kr == KERN_SUCCESS) { g_rt_comp_ms = comp_ns / 1e6; g_rt_period_ms = period_ns / 1e6; }
    LOG("[nvn] 出图线程时间约束策略（周期 %.3f ms、计算 %.3f ms）%s", period_ns / 1e6, comp_ns / 1e6, kr == KERN_SUCCESS ? "已设" : "设置失败");
}
// TOTK translation thread: the same policy for the calling thread without touching the render thread's declaration state.
void set_time_constraint_comp_x(uint64_t period_ns, uint64_t comp_ns) {
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    thread_time_constraint_policy_data_t p = {
        .period = (uint32_t)(period_ns * tb.denom / tb.numer), .computation = (uint32_t)(comp_ns * tb.denom / tb.numer),
        .constraint = (uint32_t)(period_ns * tb.denom / tb.numer), .preemptible = 1};
    kern_return_t kr = thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    LOG("[nvn] 翻译线程时间约束策略（周期 %.3f ms、计算 %.3f ms）%s", period_ns / 1e6, comp_ns / 1e6, kr == KERN_SUCCESS ? "已设" : "设置失败");
}
static int rt_comp_fixed_ms(void) { static int v = -2; if (v == -2) { const char *e = getenv("DM_RT_COMP"); v = e && *e && strcmp(e, "auto") ? atoi(e) : -1; } return v; }   // −1 = auto
/* The fixed value; in auto mode the computation declared so far, and auto's starting value of 2 ms only the first time.
   TOTK (from nxnative 04ea8f8): resetting to 2 ms at each period change (the game's present interval 1 <-> 2, key 2's
   modes) under-declared the thread until the next p90 window (120 frames); nxnative measured an iPhone then moving the
   game to the efficiency cores (3.4 -> 1.5 GHz, 60 -> 23-30 fps), from which it did not come back. */
static void set_time_constraint(uint64_t period_ns) { int f = rt_comp_fixed_ms(); set_time_constraint_comp(period_ns, f > 0 ? (uint64_t)f * 1000000ull : g_rt_comp_ms > 0 ? (uint64_t)(g_rt_comp_ms * 1e6) : 2000000ull); }
// 每帧在取图处调：记本线程自上次以来的 CPU 时间；auto 模式下按 p90 重新声明
// Called every frame at acquire: records this thread's CPU time since the last call; in auto mode re-declares based on p90
static void rt_comp_tick(uint64_t period_ns) {
    if (rt_comp_fixed_ms() > 0 || !period_ns || !g_rt_comp_ms) return;
    static uint64_t last; static double win[120]; static int n;
    uint64_t c = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); if (!last) { last = c; return; }
    win[n++] = (double)(c - last) / 1e6; last = c;
    if (n < 120) return;
    double v[120]; memcpy(v, win, sizeof v); qsort(v, 120, sizeof *v, dcmp); n = 0;
    double p90 = v[107], comp = p90 * 1.25, cap = period_ns * 0.9 / 1e6; if (comp > cap) comp = cap; if (comp < 1) comp = 1;
    if (comp > g_rt_comp_ms * 1.15 || comp < g_rt_comp_ms * 0.85) set_time_constraint_comp(period_ns, (uint64_t)(comp * 1e6));
}
static void sleep_until_ns(uint64_t dl) {   // 单调时钟上的绝对时刻 | absolute time on the monotonic clock
    static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);
    uint64_t now = now_ns(); if (dl <= now) return;
    mach_wait_until(mach_absolute_time() + (dl - now) * tb.denom / tb.numer);
}
// 出图固定 60 Hz：自适应机制在 24/24 份真机日志第 60 帧退档且不再回升，本期先以 60 帧为硬底。
// DM_PRESENT_HZ=0（不限帧率）只作显式的性能剖析开关：游戏部分界面逻辑按帧计数（同存档不限帧率时
// SaveIndicatorPanel 4181 条、限 60 帧时 0 条，与真值一致），不限帧率在语义上是错的跑法，不能作判据 / 对拍 / 缺省。单测用 nvn_present_config 直接设
// Present is fixed at 60 Hz: the adaptive mechanism stepped down at frame 60 in 24/24 real-device logs and never came back up, so for this phase 60 fps is the hard floor.
// DM_PRESENT_HZ=0 (uncapped frame rate) serves only as an explicit performance profiling switch: some of the game's UI logic counts frames (with the same save, uncapped gives
// 4181 SaveIndicatorPanel entries and capped at 60 fps gives 0, which matches the ground truth), so uncapped is a semantically wrong way to run and must not be used as a criterion / cross-check / default. Unit tests set it directly with nvn_present_config
static int g_display_mode;
static int g_cfg_scr = -1;   // the display rate present_cfg chose for (-1: set by nvn_present_config, kept)
/* TOTK_UNCAPPED (Mac and iPhone, default on; =0 off): like vsync off in other games. The game no longer waits for the display: it is
   paced by our own clock at UNCAPPED_HZ, and the display link shows the newest finished frame at every refresh (older ones
   are merged away, as when the game runs ahead). The Mac's ceiling is 165 by default (user 2026-10-22: 240 back to 120;
   2026-10-28: 240, then 144, "上限改成 144", after #1192: TOTK 1.0.0 crashed on its title screen within two minutes
   with the 240 ceiling, not with the uncapped clock off; 2026-12-02: "最高上限 现在改成 165");
   TOTK_UNCAPPED_HZ goes up to 240: the real-time frame step (game_patches*.c) follows the measured frame time at any
   rate, so the game keeps its speed above 120 fps and on displays above 120 Hz. No ceiling at all (no present period) halved Breath of the Wild 1.9.0 on the same save, 81-93 ->
   42-47 fps, also with a time-constraint declaration from the measured frame time; the cause is not known yet. */
#define UNCAPPED_HZ 240           /* the highest TOTK_UNCAPPED_HZ takes */
#define UNCAPPED_DEFAULT_HZ 165   /* the Mac's ceiling without TOTK_UNCAPPED_HZ */
/* TOTK_UNCAPPED_HZ: the uncapped clock's ceiling, 30..240 (default 165 on the Mac), or "display" for the display's refresh
   rate: the iPhone / iPad default (user 2026-10-17: at most 60 on the iPhone 14's 60 Hz screen, where frames above it are
   never shown and only heat the phone; since 2026-10-23 the phone holds 30, phone_holds_30). The game still does not wait for the display, so a scene slower than the ceiling
   is not held to 60 / 30 steps. */
static int uncapped_cap(int scr) {
    const char *e = getenv("TOTK_UNCAPPED_HZ");
#if TARGET_OS_IPHONE
    if (!e) e = "display";   // at most the screen's rate (60 on an iPhone 14); TOTK_PHONE_FPS=30 holds 30 (phone_holds_30)
#endif
    int v = !e ? UNCAPPED_DEFAULT_HZ : !strcmp(e, "display") ? (scr > 0 ? scr : 60) : atoi(e);
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
    /* Fixed 60 Hz gameplay. Interpolated frames do not call the task tree. */
    if (v > 60) v = 60;
#endif
    return v < 30 ? 30 : v > UNCAPPED_HZ ? UNCAPPED_HZ : v;
}
void nvn_present_config(int hz, int display_mode) { g_hz = hz; __atomic_store_n(&g_paced_hz, hz, __ATOMIC_RELAXED); g_display_mode = display_mode; g_cfg_scr = -1; }
static void present_cfg(const win_t *o) {
    /* again when the window moved to a display with another refresh rate (mtl_display_hz follows the window) */
    if (g_hz >= 0 && (g_cfg_scr < 0 || mtl_link_hz() == g_cfg_scr)) return;
    if (g_hz >= 0) LOG("[nvn] 显示器刷新率变了（%d -> %d Hz）：重新设出图节拍 | the window's display changed refresh rate: pacing set again", g_cfg_scr, mtl_link_hz());
    // 有窗口仍缺省 display 间隔模式；无窗口缺省 game 模式。环境变量可覆盖固定 60 Hz。
    // With a window the default is still display interval mode; without a window the default is game mode. Environment variables can override the fixed 60 Hz.
    int scr = mtl_link_hz(); g_cfg_scr = scr;
    const char *e = getenv("DM_PRESENT_HZ"), *rt = getenv("TOTK_REALTIME");
    int realtime = !(rt && !strcmp(rt, "0"));
    int hz = e ? atoi(e) : (realtime && scr > 0 ? scr : 60);
    g_hz = hz; __atomic_store_n(&g_paced_hz, hz, __ATOMIC_RELAXED);
    { const char *u = getenv("TOTK_UNCAPPED"), *f60 = getenv("TOTK_FPS60");   // the original 30-frame mode needs fixed pacing; MetalFX interpolation suspends it while on (uncapped_now)
      g_uncapped = !e && realtime && !(u && !strcmp(u, "0")) && !(f60 && !strcmp(f60, "0")); }
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
    if (!g_uncapped && g_hz > 60) g_hz = 60;
    if (scr > 0 && g_hz == 60) __atomic_store_n(&g_paced_hz, scr, __ATOMIC_RELAXED);
#endif
    if (g_uncapped) { g_hz = uncapped_cap(scr); LOG("[nvn] 不限帧率（TOTK_UNCAPPED，默认开；=0 关）：不等显示器刷新，自己的时钟上限 %d 帧（TOTK_UNCAPPED_HZ）；显示器 %d Hz 每次刷新显示最新一帧%s", g_hz, scr,
                                       mfx_enabled() ? "（补帧开着时暂停：每两次刷新一帧）" : "（补帧打开时暂停，2 键）"); }
    if (!g_hz) LOG("[nvn] 【警告】DM_PRESENT_HZ=0：不限帧率，帧节奏非真机，界面逻辑可能偏离（仅供性能剖析，不能用于判据 / 对拍）");
    // 剪口（有意偏离原版行为）：DM_PRESENT_INTERVAL=display 时不按游戏设的出图间隔，每个节拍出一帧，
    // 固定 60 帧硬底；逻辑 25 拍不变，且客户端按帧计数的界面逻辑不受影响——
    // 同存档同输入下两模式 UI 消息流逐条一致。证明（选角前）：r9 game / display 60 ×3 / display 120 ×2 共 6 组 uicmp 一致
    // （存档指示按时序竞态豁免），关键消息时刻差在 game 自身噪声带内；进局后的证明尚缺，待动作脚本覆盖
    // Cut (intentional deviation from the original game's behavior): with DM_PRESENT_INTERVAL=display the present interval set by the game is not followed and one frame is presented per display-link tick,
    // with a fixed hard floor of 60 fps; the logic stays at 25 ticks, and the client's frame-counted UI logic is unaffected -
    // with the same save and the same input, the UI message streams of the two modes match message by message. Proof (before character select): r9 game / display 60 ×3 / display 120 ×2, 6 groups in total, uicmp consistent
    // (the save indicator is exempted as a timing race), and the timing differences of key messages are within game mode's own noise band; proof after entering a run is still missing, pending action script coverage
    /* TOTK: game mode is the default. The engine's variable-frame-rate step (main+0x7a83e4) advances game time by the
       present interval it chose for every frame, so presenting on every display tick (D2R's display mode) made menus
       and light scenes run up to twice as fast. DM_PRESENT_INTERVAL=display keeps the old behaviour for comparison. */
    const char *m = getenv("DM_PRESENT_INTERVAL"); g_display_mode = m && !strcmp(m, "display");
    LOG("[nvn] 出图节拍 %d Hz，间隔模式 %s（游戏设的出图间隔 %d；%s）", g_hz, g_display_mode ? "display（每节拍一帧，剪口）" : "game（原版语义）", o->interval,
        e ? "显式指定" : g_uncapped ? "不限帧率" : realtime && scr > 0 ? "跟随显示器" : "固定 60 Hz");
}
static unsigned present_ticks(const win_t *o) {   /* display ticks per game frame */
    present_cfg(o);
    /* TOTK_MFX / the settings panel: MetalFX makes the frame between two game frames. 30+30 / 40+40 / 50+50 (and the frame
       lock): hz / rate ticks (50 at 100 Hz: 2; where the rate does not divide the display's, the own clock paces,
       mfx_own_clock). Held here and not only by the game's controller, because the code carries the 60 FPS patch (the
       controller may choose 1); the real-time frame step keeps game speed right. Uncapped interpolation paces as uncapped. */
    int base_hold = game_base_hold_fps();
    int hold = game_hold_fps();
    unsigned unheld = g_display_mode || (g_uncapped && !base_hold && (mfx_enabled() == MFX_OFF || mfx_enabled() == MFX_MAX) && !dm_detclock_enabled() && uncapped_interval_on()) || o->interval <= 0 ? 1u : (unsigned)o->interval;
    if (hold) return thermal_effective_ticks(unheld, g_hz, __atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED), hold, base_hold);
    return unheld;
}
static uint64_t present_period(const win_t *o) {
    unsigned itv = present_ticks(o); int m = mfx_enabled(), hz = g_uncapped && !uncapped_now() ? __atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED) : g_hz;
    { static int was = -1; if (was >= 0 && m != was)
        LOG("[nvn] 出图节拍切换：%s%s", mfx_hold_fps(m) ? (mfx_own_clock() ? "补帧：游戏按自己的时钟每秒 " : "补帧：跟随显示器，游戏每秒 ") : "",
                                    mfx_hold_fps(m) ? (m == MFX_30 ? "30 帧（30+30）" : m == MFX_40 ? "40 帧（40+40）" : m == MFX_60 ? "60 帧（60+60）" : "50 帧（50+50）") :
                                    m == MFX_MAX ? (g_uncapped ? "补帧 不限帧：不限帧率，每帧补一帧" : "补帧 不限帧：按游戏的出图间隔，每帧补一帧") :
                                    g_uncapped ? "补帧关：不限帧率" : "补帧关：按游戏的出图间隔"); was = m; }
    { static int cut_was; int cut = runtime_cutscene_fps();
      mfx_cutscene(cut > 0);
      if (cut != cut_was) { if (cut) LOG("[nvn] 过场影片：锁 %d 帧（不看锁帧、补帧设置）", cut); else LOG("[nvn] 过场影片结束：回到设置的帧率"); cut_was = cut; } }
    { int base_hold = game_base_hold_fps(), hold = game_hold_fps();
      if (hold) {
          uint64_t hp = 1000000000ull / (uint64_t)hold;
          if (!base_hold && g_hz > 0) {
              unsigned unheld_itv = g_display_mode || (g_uncapped && (m == MFX_OFF || m == MFX_MAX) && !dm_detclock_enabled() && uncapped_interval_on()) || o->interval <= 0 ? 1u : (unsigned)o->interval;
              uint64_t bp = (uint64_t)unheld_itv * 1000000000ull / (uint64_t)g_hz;
              if (bp > hp) return bp;   /* thermal ceiling never speeds up a slower non-held clock/interval */
          }
          return hp;
      }
    }   /* exactly the held rate, by display ticks or by our own clock */
    return hz > 0 ? (uint64_t)itv * 1000000000ull / (uint64_t)hz : 0;
}
/* TOTK_STATE_REPORTING (totk_state_report.m): this frame's cap as the pacing applies it (present_ticks / present_period):
   a held rate and why (and whether our own clock paces it, mfx_own_clock), else the uncapped ceiling (divided by the
   game's present interval unless that is ignored), else the game's interval at the display's rate. Game thread. */
static void sr_frame(const win_t *o) {
    int hold = game_hold_fps(), src, cap = hold;
    if (hold) src = runtime_cutscene_fps() > 0 || runtime_game_fps_limit() == 30 ? SR_CAP_MOVIE : phone_holds_30() ? SR_CAP_PHONE : mfx_hold_fps(mfx_enabled()) ? SR_CAP_INTERP : SR_CAP_LOCK;
    else if (!g_hz) src = SR_CAP_NONE;
    else if (g_display_mode) { src = SR_CAP_DISPLAY; cap = g_hz; }
    else if (uncapped_now()) { cap = g_hz; src = !dm_detclock_enabled() && uncapped_interval_on() ? SR_CAP_UNCAPPED : SR_CAP_UNCAPPED_INTERVAL; }
    else { cap = g_hz; src = SR_CAP_GAME; }
    totk_sr_frame(cap, src, hold && mfx_own_clock(), __atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED), present_ticks(o));
}
/* Exercise production policy, including the shrine's interval=2 and the
   legacy 30 FPS path. No sleep, present or GPU allocation is involved. */
void dm_nvn_probe_present_interval(void) {
    int saved_hz = g_hz, saved_display = g_display_mode, saved_uncapped = g_uncapped;
    int saved_flag = atomic_load(&g_uncapped_interval), checked = 0;
    const char *neg = getenv("TOTK_PROBE_NEGATIVE");
    for (int hz = 60; hz <= 120; hz += 60) for (int uncapped = 0; uncapped < 2; uncapped++)
    for (int display = 0; display < 2; display++) for (int on = 0; on < 2; on++)
    for (int interval = -1; interval <= 3; interval++) {
        win_t w = {.interval = interval}; g_hz = hz; g_display_mode = display; g_uncapped = uncapped;
        atomic_store(&g_uncapped_interval, neg && atoi(neg) == 11 ? 0 : on);
        unsigned expected = display || (uncapped && on && !dm_detclock_enabled()) || interval <= 0 ? 1u : (unsigned)interval;
        if (present_ticks(&w) != expected || present_period(&w) != (uint64_t)expected * 1000000000ull / hz)
            die("present interval probe: effective pacing differs from expected");
        checked++;
    }
    /* Frame interpolation modes (key 2 / flag mfx_interp, taken over at the frame boundary). Half the refresh rate: two
       display ticks per game frame at the display rate, also when the uncapped mode is configured (suspended). 30+30:
       exactly 1/30 s, by display ticks where the rate is a multiple of 30 and by our own clock otherwise (100 Hz).
       Uncapped interpolation: the same pacing as without interpolation. Negative control 20: the request is never taken
       over, so the uncapped pacing stays and the half-rate check fails. */
    extern void mfx_set(int mode); extern int mfx_latch(void);
    int saved_paced = g_paced_hz, saved_mfx = mfx_enabled();
    mfx_set(MFX_50); if (!(neg && atoi(neg) == 20)) mfx_latch();
    for (int uncapped = 0; uncapped < 2; uncapped++) for (int interval = -1; interval <= 3; interval++) {
        win_t w = {.interval = interval}; g_paced_hz = 100; g_hz = uncapped ? UNCAPPED_HZ : 100; g_display_mode = 0; g_uncapped = uncapped;
        if (present_ticks(&w) != 2 || present_period(&w) != 2 * 1000000000ull / 100 || uncapped_now() || mfx_own_clock())
            die("present interval probe: 50+50 on a 100 Hz display must pace two display ticks");
        checked++;
    }
    /* 40+40: exactly 1/40 s, by display ticks at 120 Hz (3), our own clock at 60 / 100 / 144 Hz. */
    mfx_set(MFX_40); mfx_latch();
    { const int r40[] = {60, 100, 120, 144};
      for (int r = 0; r < 4; r++) { win_t w = {.interval = 1}; g_paced_hz = r40[r]; g_hz = r40[r]; g_display_mode = 0; g_uncapped = 1;
        if (present_period(&w) != 1000000000ull / 40 || uncapped_now() || mfx_own_clock() != (r40[r] % 40 != 0) || (r40[r] == 120 && present_ticks(&w) != 3))
            die("present interval probe: 40+40 must pace exactly 40 fps");
        checked++; } }
    mfx_set(MFX_30); mfx_latch();
    const int rates[] = {60, 100, 120, 144}; const unsigned ticks30[] = {2, 3, 4, 5};
    for (int r = 0; r < 4; r++) for (int uncapped = 0; uncapped < 2; uncapped++) {
        win_t w = {.interval = 1}; g_paced_hz = rates[r]; g_hz = uncapped ? UNCAPPED_HZ : rates[r]; g_display_mode = 0; g_uncapped = uncapped;
        if (present_period(&w) != 1000000000ull / 30 || present_ticks(&w) != ticks30[r] || uncapped_now() || mfx_own_clock() != (rates[r] % 30 != 0))
            die("present interval probe: 30+30 must pace exactly 30 fps (display ticks at 60 / 120 Hz, our own clock at 100 / 144 Hz)");
        checked++;
    }
    /* The frame lock at 60 (interpolation off): exactly 1/60 s, by display ticks at 60 / 120 Hz, our own clock at 100 / 144
       Hz, the uncapped clock suspended; at 30 the same as the 30 fps hold. Off again: the uncapped pacing. */
    mfx_set(MFX_OFF); mfx_latch();
    const unsigned ticks60[] = {1, 2, 2, 2};
    for (int r = 0; r < 4; r++) for (int uncapped = 0; uncapped < 2; uncapped++) {
        win_t w = {.interval = 2}; g_paced_hz = rates[r]; g_hz = uncapped ? UNCAPPED_HZ : rates[r]; g_display_mode = 0; g_uncapped = uncapped;
        nvn_fps_lock_set(60);
        if (present_period(&w) != 1000000000ull / 60 || present_ticks(&w) != ticks60[r] || uncapped_now() || mfx_own_clock() != (rates[r] % 60 != 0))
            die("present interval probe: the 60 fps lock must pace exactly 60 fps");
        nvn_fps_lock_set(120);
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
        if (present_period(&w) != 1000000000ull / 60 || present_ticks(&w) != ticks60[r])
            die("present interval probe: the simulation must stay at 60 Hz with a 120 fps request");
#else
        if (present_period(&w) != 1000000000ull / 120 || mfx_own_clock() != (rates[r] % 120 != 0))
            die("present interval probe: switching 60 to 120 must immediately use 1/120 seconds");
#endif
        nvn_fps_lock_set(30);
        if (present_period(&w) != 1000000000ull / 30 || present_ticks(&w) != ticks30[r] || uncapped_now() || mfx_own_clock() != (rates[r] % 30 != 0))
            die("present interval probe: the 30 fps lock must pace as the 30 fps hold");
        nvn_fps_lock_set(40);
        if (present_period(&w) != 1000000000ull / 40 || uncapped_now() || mfx_own_clock() != (rates[r] % 40 != 0))
            die("present interval probe: the 40 fps lock must pace exactly 40 fps");
        nvn_fps_lock_set(0);
        if (uncapped_now() != uncapped) die("present interval probe: the lock off must give the uncapped pacing back");
        checked++;
    }
    mfx_set(MFX_MAX); mfx_latch();
    for (int uncapped = 0; uncapped < 2; uncapped++) for (int interval = -1; interval <= 3; interval++) {
        win_t w = {.interval = interval}; g_paced_hz = 100; g_hz = uncapped ? UNCAPPED_HZ : 100; g_display_mode = 0; g_uncapped = uncapped;
        atomic_store(&g_uncapped_interval, 0);
        unsigned expected = interval <= 0 ? 1u : (unsigned)interval;
        if (present_ticks(&w) != expected || present_period(&w) != (uint64_t)expected * 1000000000ull / (uncapped ? UNCAPPED_HZ : 100) || uncapped_now() != uncapped || mfx_own_clock())
            die("present interval probe: uncapped interpolation must keep the pacing of the mode without interpolation");
        checked++;
    }
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
    for (int interp = 0; interp <= 1; ++interp) {
        win_t w = {.interval = 1};
        g_hz = 60; g_paced_hz = 120; g_uncapped = 0;
        mfx_set(interp ? MFX_60 : MFX_OFF); mfx_latch();
        if (present_ticks(&w) != 2 || present_period(&w) != 1000000000ull / 60 || mfx_own_clock())
            die("present interval probe: 60 Hz simulation on a 120 Hz display");
        checked++;
    }
#endif
    mfx_set(saved_mfx); mfx_latch();
    g_hz = saved_hz; g_paced_hz = saved_paced; g_display_mode = saved_display; g_uncapped = saved_uncapped;
    atomic_store(&g_uncapped_interval, saved_flag);
    LOG("[present-interval] %d pacing cases passed", checked);
}
int (*g_nvn_loadscreen_up)(void);   // 宿主登记：读取画面此刻是否开着（diag.c 订阅界面消息时填；图形单测里为空 = 不设闸） | host registration: whether the loading screen is up right now (filled in when diag.c subscribes to UI messages; null in graphics unit tests = no gate)
// The present itself: screenshot hook, then the present queue (returns at once). frame != 0 (translation thread): also the
// replay frame number, which the synchronous path sets at the end of nvnQueuePresentTexture.
static void present_exec(win_t *o, int idx, double period, const int crop[4], uint64_t frame) {
    gfx_enter();
    { void mtl_shot_at_present(const tex_t *t); if (idx >= 0 && idx < o->ntex && idx < 4) mtl_shot_at_present(CTX(o->tex[idx])); }
    if (idx >= 0 && idx < o->ntex && idx < 4) o->ticket[idx] = mtl_present(CTX(o->tex[idx]), period, (int *)crop);   // 只入队，立即返回 | enqueue only, return immediately
    if (frame) mtl_set_frame(frame);
    gfx_leave();
}
/* [present-steps] (2026-11-17, OOT Castle Town: every 30 s one present call took 128 ms with nothing on its thread in the
   timeline and outside nvn_ms): the clock at each step of nvnQueuePresentTexture; a call over 80 ms logs every step. */
enum { PS_START, PS_FRAMESTEP, PS_MOVIE, PS_WORK, PS_WARM, PS_CFG, PS_PRESENT, PS_STATS, PS_LONG, PS_DUMP, PS_SUMMARY, PS_END, PS_N };
static uint64_t g_ps[PS_N];
static uint64_t g_ps_sub[3]; static int g_ps_path;   // inside "present": 1 queued behind the frame (qo_present), 2 drained then presented
#define PSTEP(i) (g_ps[i] = now_ns())
static void present_steps_report(uint64_t frame) {
    if (g_ps[PS_END] - g_ps[PS_START] < 80000000ull) { g_ps_path = 0; return; }
    if (g_ps_path == 1)
        LOG("[present-steps] frame %llu present: queued behind the frame, qo_present %.1f ms", (unsigned long long)frame, (g_ps_sub[0] - g_ps[PS_CFG]) / 1e6);
    else if (g_ps_path == 2)
        LOG("[present-steps] frame %llu present: qo_present %.1f ms, qo_drain %.1f ms, present_exec %.1f ms", (unsigned long long)frame,
            (g_ps_sub[0] - g_ps[PS_CFG]) / 1e6, (g_ps_sub[1] - g_ps_sub[0]) / 1e6, (g_ps_sub[2] - g_ps_sub[1]) / 1e6);
    g_ps_path = 0;
    static const char *const names[PS_N] = {"start", "frame-step", "movie", "work-tick", "warm-gate", "present-cfg", "present", "stats", "long-frame", "dump-frame", "summary", "end"};
    char b[512]; size_t o = 0;
    for (int i = 1; i < PS_N; i++)
        if (g_ps[i] >= g_ps[i - 1]) o += (size_t)snprintf(b + o, sizeof b - o, " %s %.1f", names[i], (g_ps[i] - g_ps[i - 1]) / 1e6);
    LOG("[present-steps] frame %llu present call %.1f ms:%s", (unsigned long long)frame, (g_ps[PS_END] - g_ps[PS_START]) / 1e6, b);
}
NVN(nvnQueuePresentTexture, void, NVNqueue *q, NVNwindow *w, int idx) {
    NVN_BLOCKING();
    PSTEP(PS_START);
    qtrace("present", q, idx, 0); win_t *o = (win_t *)w; o->presents++;
    if (runtime_frametrace_event) runtime_frametrace_event(9);
    totk_tl_frame(o->presents); totk_tl(TL_PRES_IN, (uint64_t)idx, 0);
    if (runtime_frame_step_update) runtime_frame_step_update(now_ns());
    PSTEP(PS_FRAMESTEP);
    if (movie_host_tick) movie_host_tick();
    PSTEP(PS_MOVIE);
    game_work_tick(o->presents);
    PSTEP(PS_WORK);
    static uint64_t prev_in, prev_out, prev_pass, prev_draw;
    // D2R installs g_nvn_loadscreen_up from its UI-message observer. The TOTK
    // native host has no such observer, so also recognize the first world frame
    // from its draw count. The title transition briefly hit 1473 draws in a
    // measured run; the first world frames exceeded 2000, so >1000 would
    // mistakenly stall the title rather than the save-loading screen.
    // Hold that first frame behind the loading screen if cache warm-up is still
    // active. This does not claim that an undiscovered variant cannot appear.
    // The Mac waits until the warm-up is done, however long (user 2026-10-23: play
    // starts with every listed pipeline ready); the phone keeps the 15 s limit.
    { static int gate; static uint64_t last_draws;
      uint64_t passes, draws; mtl_stats(&passes, &draws);
      uint64_t this_draws = draws >= last_draws ? draws - last_draws : 0;
      last_draws = draws;
      if (!gate && ((g_nvn_loadscreen_up && g_nvn_loadscreen_up()) || this_draws > 2000)) {
#if TARGET_OS_IPHONE
          const int warm_limit_ms = 15000;
#else
          const int warm_limit_ms = -1;
#endif
          gate = 1; extern void mtl_note_world(void); mtl_note_world(); int ms = mtl_warm_wait(warm_limit_ms);
          if (ms) LOG("[nvn] 首次进局等管线预热 %d ms（本帧绘制 %llu）", ms, (unsigned long long)this_draws);
      } }
    PSTEP(PS_WARM);
    present_cfg(o);
    uint64_t t0 = now_ns();
    if (!dm_detclock_enabled()) thermal_guard_tick(t0);
    PSTEP(PS_CFG);
    if (async_replay()) {   // TOTK: the present (and the replay frame number below) run on the translation thread, after this frame's submits
        xjob j = {.kind = XJ_PRESENT, .win = o, .idx = idx, .period = present_period(o) / 1e9};
        memcpy(j.crop, o->crop, sizeof j.crop);
        j.frame = g_frame + 1;   // dump_frame below advances g_frame before mtl_set_frame
        uint64_t no = x_push(&j);
        if (idx >= 0 && idx < 4) { g_xp_win = o; g_xp_job[idx] = no; }
    } else if (g_ps_path = 1, qo_present(q, o, idx, present_period(o) / 1e9, o->crop, g_frame + 1)) { g_qo_pdefer = 1; g_ps_sub[0] = now_ns(); }   // queued behind the frame (dump_frame below advances g_frame)
    else { g_ps_sub[0] = now_ns(); g_ps_path = 2; g_qo_pdefer = 0; qo_drain(q); g_ps_sub[1] = now_ns(); replay_enter(); present_exec(o, idx, present_period(o) / 1e9, o->crop, 0); replay_leave(); g_ps_sub[2] = now_ns(); }
    { static int fin = -1; if (fin < 0) { { const char *e = getenv("TOTK_PRESENT_FINISH"); fin = e ? (atoi(e) >= 2 && atoi(e) <= 3 ? atoi(e) : 1) : 0; } if (fin) LOG("[nvn] TOTK_PRESENT_FINISH: each present waits until its frame has run on the GPU (diagnostic)"); }
      if (fin == 1) { if (async_replay() && idx >= 0 && idx < 4) x_wait_job(g_xp_job[idx]); void mtl_finish(void); mtl_finish(); }
      /* TOTK_PRESENT_FINISH=2 (diagnostic): each present waits until the previous frame has run on the GPU: at most one frame in flight */
      if (fin == 2) { static uint64_t prev; uint64_t cur = mtl_last_fence(); if (prev) mtl_wait(prev, UINT64_MAX); prev = cur; }
      /* TOTK_PRESENT_FINISH=3 (diagnostic): the game's CPU runs on, but the next submission's replay waits until this frame has run on the GPU */
      if (fin == 3) atomic_store(&g_pf3_fence, mtl_last_fence()); }
    atomic_fetch_add(&g_nvn_ns, now_ns() - t0);
    PSTEP(PS_PRESENT);
    uint64_t f = g_frame, ps, dr; mtl_stats(&ps, &dr);
    trow(f, "@present_guest_ticks", o->interval);
    trow(f, "@present_effective_ticks", present_ticks(o));
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
    if (g_tsv) {
        extern unsigned runtime_splr_next_ticks(void);
        trow(f, "@splr_next_ticks", runtime_splr_next_ticks());
    }
#endif
    if (nvn_real[0] || nvn_real[1]) {   // DM_NVN_PROF：录制期 = 除提交外全部已实现函数耗时；提交期 = QueueSubmitCommands | DM_NVN_PROF: record phase = time of all implemented functions except submit; submit phase = QueueSubmitCommands
        static unsigned isub = ~0u; static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);
        if (isub == ~0u) for (isub = 0; isub < NVN_NFUNC && strcmp(nvn_names[isub], "nvnQueueSubmitCommands"); isub++) {}
        uint64_t rec = 0, sub = 0;
        static uint64_t acc[NVN_NFUNC];
        for (unsigned i = 0; i < NVN_NFUNC; i++) { uint64_t t = atomic_exchange(&nvn_prof_ticks[i], 0); acc[i] += t; if (i == isub) sub = t; else rec += t; }
        if ((g_frame + 1) % TWIN == 0) {   // 每 300 帧列出耗时最多的 5 个函数 | every 300 frames list the 5 most time-consuming functions
            char line[1024]; size_t o = 0;
            for (int k = 0; k < 5; k++) { unsigned best = 0; for (unsigned i = 1; i < NVN_NFUNC; i++) if (acc[i] > acc[best]) best = i;
                if (!acc[best]) break; o += snprintf(line + o, sizeof line - o, " %s %.2f ms；", nvn_names[best] + 3, acc[best] * tb.numer / tb.denom / 1e6); acc[best] = 0; }
            LOG("[nvn] 翻译层耗时前 5（近 300 帧合计）：%s", line); memset(acc, 0, sizeof acc);
        }
        trow(g_frame, "@rec_ms", rec * tb.numer / tb.denom / 1e6); trow(g_frame, "@submit_ms", sub * tb.numer / tb.denom / 1e6);
        tpush(4, rec * tb.numer / tb.denom / 1e6); tpush(5, sub * tb.numer / tb.denom / 1e6);
    }
    if (prev_in) {
        double fr = (t0 - prev_in) / 1e6, wk = (t0 - prev_out) / 1e6, nv = atomic_exchange(&g_nvn_ns, 0) / 1e6;
        tpush(0, fr); tpush(1, wk); tpush(2, nv);
        trow(f, "@frame_ms", fr); trow(f, "@work_ms", wk); trow(f, "@nvn_ms", nv);
        // 慢帧归因（只在开 DM_NVN_TSV 时取）：本帧出图线程 CPU 时间（换线程记 −1）、进程全部线程 CPU、取图等待按帧累计、出图调用时刻（与 GPU / 上屏时刻同基：进程起点 ms）
        // Slow-frame attribution (taken only when DM_NVN_TSV is on): this frame's present-thread CPU time (−1 if the thread changed), CPU of all threads in the process, acquire wait accumulated per frame, present call time (same base as the GPU / on-screen present times: ms since process start)
        trow(f, "@wait_ms", g_acq_wait_ns / 1e6); trow(f, "@pq_wait_ms", g_pq_wait_ns / 1e6);
        if (frame_rec()) {
            static pthread_t pth; static uint64_t pcpu, pproc;
            uint64_t c = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); pthread_t th = pthread_self();
            trow(f, "@cpu_ms", pcpu && pthread_equal(th, pth) ? (c - pcpu) / 1e6 : -1); pth = th; pcpu = c;
            struct rusage ru; getrusage(RUSAGE_SELF, &ru);
            uint64_t pc = (uint64_t)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000000000ull + (uint64_t)(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1000ull;
            if (pproc) trow(f, "@proc_cpu_ms", (pc - pproc) / 1e6); pproc = pc;
            trow(f, "@call_ms", (t0 - g_t0_ns) / 1e6);
        }
        trow(f, "@passes", (double)(ps - prev_pass)); trow(f, "@draws", (double)(dr - prev_draw));
        static uint64_t pl, pst, pf, pudc; uint64_t l, st, fu; mtl_bw(&l, &st, &fu);
        trow(f, "@rt_load_mb", (l - pl) / 1048576.0); trow(f, "@rt_store_mb", (st - pst) / 1048576.0); trow(f, "@pass_full_rw", (double)(fu - pf));
        uint64_t udc = mtl_udc_saved_bytes(); trow(f, "@unwritten_dc_mb", (udc - pudc) / 1048576.0);
        pl = l; pst = st; pf = fu; pudc = udc;
        static uint64_t pae, par; uint64_t ae_, ar_; mtl_args_stats(&ae_, &ar_);
        trow(f, "@args_enc", (double)(ae_ - pae)); trow(f, "@args_reuse", (double)(ar_ - par)); pae = ae_; par = ar_;
        static uint64_t puc, pus; uint64_t uc_, us_; mtl_use_stats(&uc_, &us_);
        static uint64_t pdo; uint64_t do_ = mtl_ds_omit(); trow(f, "@ds_omit", (double)(do_ - pdo)); pdo = do_;
        trow(f, "@use_call", (double)(uc_ - puc)); trow(f, "@use_skip", (double)(us_ - pus)); puc = uc_; pus = us_;
        static uint64_t pfa, pre_; uint64_t fa_, pr_, up_, re_; nvn_dirty_stats(&fa_, &pr_); mtl_pkg_stats(&up_, &re_);
        trow(f, "@faults", (double)(fa_ - pfa)); trow(f, "@reuploads", (double)(re_ - pre_)); pfa = fa_; pre_ = re_;
        static uint64_t pmc, pmp, pmn; uint64_t mc_, mpg_, mn_; nvn_dirty_mp_stats(&mc_, &mpg_, &mn_);
        trow(f, "@mprotect_calls", (double)(mc_ - pmc)); trow(f, "@mprotect_pages", (double)(mpg_ - pmp)); trow(f, "@mprotect_ms", (mn_ - pmn) / 1e6); pmc = mc_; pmp = mpg_; pmn = mn_;
        { static uint64_t prw, prn; uint64_t rm_, rp_, rw_, rn_, rx_, rt_; nvn_dirty_read_wait_stats(&rm_, &rp_, &rw_, &rn_, &rx_, &rt_);   // OOT_GPU_READ_FENCE: CPU writes that waited for a GPU reader
          trow(f, "@rd_waits", (double)(rw_ - prw)); trow(f, "@rd_wait_ms", (rn_ - prn) / 1e6); prw = rw_; prn = rn_; }
        double up_ms = mtl_upload_ns_take() / 1e6; trow(f, "@upload_ms", up_ms);
        trow(f, "@upload_gpu_ms", mtl_upload_gpu_ns_take() / 1e6);
        { static uint64_t pn, pr, pb, pns; uint64_t n_, r_, b_, ns_; void mtl_migrate_stats(uint64_t *, uint64_t *, uint64_t *, uint64_t *); mtl_migrate_stats(&n_, &r_, &b_, &ns_);   // alias heap growth migrations (nvn_stor_migrate.h)
          trow(f, "@mig_n", (double)(n_ - pn)); trow(f, "@mig_rows", (double)(r_ - pr)); trow(f, "@mig_mb", (b_ - pb) / 1048576.0); trow(f, "@mig_ms", (ns_ - pns) / 1e6); pn = n_; pr = r_; pb = b_; pns = ns_; }
        { static uint64_t prev[9]; uint64_t now_[9]; void mtl_pool_gen_stats(uint64_t out[9]); mtl_pool_gen_stats(now_);   // what a change of the pool set made the replay do again (nvn_mtl.m)
          static const char *const names[9] = {"@pool_gen", "@pool_adds", "@cap_whole", "@cap_whole_mb", "@ids_full", "@gmem_builds", "@gmem_build_ms", "@cbc_miss", "@dpool_miss"};
          for (int k = 0; k < 9; k++) { double d = (double)(now_[k] - prev[k]); trow(f, names[k], k == 3 ? d / 1048576.0 : k == 6 ? d / 1e6 : d); prev[k] = now_[k]; } }
        { static uint64_t popen, popen_ns; uint64_t n_, ns_; void mtl_par_open_stats(uint64_t *, uint64_t *); mtl_par_open_stats(&n_, &ns_);   // pipeline archive files opened (totk_pipeline_archive.h)
          trow(f, "@par_opens", (double)(n_ - popen)); trow(f, "@par_open_ms", (ns_ - popen_ns) / 1e6); popen = n_; popen_ns = ns_; }
        // 分账：本帧提交线程同步创建数 + 与 UIMSG 同一时钟的时刻（离线按读取画面区间把帧分成 前端 / 读取 / 局内）
        // Accounting: number of synchronous creations on the submit thread this frame + a timestamp on the same clock as UIMSG (offline, frames are split into front end / loading / in-run by the loading screen intervals)
        static uint64_t plib, ppso; uint64_t lib_, pso_; mtl_create_stats(&lib_, &pso_);
        trow(f, "@lib_new", (double)(lib_ - plib)); trow(f, "@pso_new", (double)(pso_ - ppso));
        {   // where the submit thread waited this frame (ms): translating on the spot, waiting for a translation running elsewhere,
            // waiting for a predicted library / pipeline, synchronous library / pipeline creation, the prediction scans;
            // the guest threads waiting for a virtual core (runtime/threads.c)
            static uint64_t pxw, pxs, ppl, ppp, plns2, ppns2, psp, ppp2, pcw_self, pcw_all, pcw_n;
            uint64_t xwn, xw, xsn, xs, pl_, pp_, ln_, pn_, sp_, pp2_, cw_s, cw_a, cw_n;
            totk_rt_submit_stats(&xwn, &xw, &xsn, &xs); mtl_wait_stats(&pl_, &pp_); mtl_create_ns(&ln_, &pn_); mtl_scan_stats(&sp_, &pp2_);
            dm_core_wait_stats(&cw_s, &cw_a, &cw_n);
            trow(f, "@xl_sync_ms", (xs - pxs) / 1e6); trow(f, "@xl_wait_ms", (xw - pxw) / 1e6);
            trow(f, "@plib_wait_ms", (pl_ - ppl) / 1e6); trow(f, "@pso_wait_ms", (pp_ - ppp) / 1e6);
            trow(f, "@lib_ms", (ln_ - plns2) / 1e6); trow(f, "@pso_ms", (pn_ - ppns2) / 1e6);
            trow(f, "@sp_scan_ms", (sp_ - psp) / 1e6); trow(f, "@pp_scan_ms", (pp2_ - ppp2) / 1e6);
            trow(f, "@core_wait_ms", (cw_s - pcw_self) / 1e6); trow(f, "@core_wait_all_ms", (cw_a - pcw_all) / 1e6); trow(f, "@core_waits", (double)(cw_n - pcw_n));
            { static uint64_t ps1, ps2, ps3, pg1, pg2, pg3, pg4, pk[5]; uint64_t s1, s2, s3, g1, g2, g3, g4; dm_svc_stats(&s1, &s2, &s3, &g1, &g2, &g3, &g4);   // TOTK_SVC_STATS (zeros when off)
              trow(f, "@svc_ms", (s1 - ps1) / 1e6); trow(f, "@svc_blocked_ms", (s2 - ps2) / 1e6); trow(f, "@svc_n", (double)(s3 - ps3));
              trow(f, "@g_wait_ms", (g1 - pg1) / 1e6); trow(f, "@g_waits", (double)(g2 - pg2)); trow(f, "@g_hold_ms", (g3 - pg3) / 1e6); trow(f, "@g_locks", (double)(g4 - pg4));
              static const int kinds[5] = {0x1A, 0x1B, 0x1C, 0x1D, 0x0B}; static const char *const names[5] = {"@svc_lock", "@svc_unlock", "@svc_cvwait", "@svc_cvsignal", "@svc_sleep"};
              static const char *const names_ms[5] = {"@svc_lock_ms", "@svc_unlock_ms", "@svc_cvwait_ms", "@svc_cvsignal_ms", "@svc_sleep_ms"}; static uint64_t pkn[5];
              for (int i = 0; i < 5; i++) { uint64_t v = dm_svc_kind_count(kinds[i]), ns = dm_svc_kind_ns(kinds[i]); trow(f, names[i], (double)(v - pk[i])); trow(f, names_ms[i], (ns - pkn[i]) / 1e6); pk[i] = v; pkn[i] = ns; }
              { static uint64_t psn[4], psc[4]; uint64_t sn[4], sc[4]; dm_sched_stats(sn, sc); static const char *const sch[4] = {"@sch_pick", "@sch_grant", "@sch_handoff", "@sch_effprio"}, *const sch_ms[4] = {"@sch_pick_ms", "@sch_grant_ms", "@sch_handoff_ms", "@sch_effprio_ms"};
                for (int i = 0; i < 4; i++) { trow(f, sch[i], (double)(sc[i] - psc[i])); trow(f, sch_ms[i], (sn[i] - psn[i]) / 1e6); psn[i] = sn[i]; psc[i] = sc[i]; } }
              ps1 = s1; ps2 = s2; ps3 = s3; pg1 = g1; pg2 = g2; pg3 = g3; pg4 = g4; }
            pxw = xw; pxs = xs; ppl = pl_; ppp = pp_; plns2 = ln_; ppns2 = pn_; psp = sp_; ppp2 = pp2_; pcw_self = cw_s; pcw_all = cw_a; pcw_n = cw_n;
            (void)xwn; (void)xsn;
        }
        {   // 长帧日志：本帧各项先记进环，等 8 帧后 GPU 时间到了再决定打不打（见下） | long-frame log: this frame's items are first recorded into the ring; whether to print is decided 8 frames later, once the GPU time has arrived (see below)
            static uint64_t plns, ppns, pup, prup, pub; uint64_t lns, pns, up, rup, ub; mtl_create_ns(&lns, &pns); mtl_pkg_stats(&up, &rup); ub = mtl_upload_bytes();
            lf_rec *r = &g_lf[f % LFN]; r->f = f; r->fr = fr; r->nv = nv; r->ls = g_nvn_loadscreen_up ? g_nvn_loadscreen_up() : 0; r->t_s = (now_ns() - g_t0_ns) / 1e9; r->pso = (unsigned)(pso_ - ppso); r->lib = (unsigned)(lib_ - plib);
            r->make_ms = ((lns - plns) + (pns - ppns)) / 1e6; r->up = (unsigned)(up - pup); r->rup = (unsigned)(rup - prup); r->up_mb = (ub - pub) / 1048576.0; r->up_ms = up_ms;
            plns = lns; ppns = pns; pup = up; prup = rup; pub = ub;
            static uint64_t pviews; uint64_t views = mtl_view_stats();
            r->draws = (unsigned)(dr - prev_draw); r->passes = (unsigned)(ps - prev_pass); r->views = (unsigned)(views - pviews); pviews = views;
            static uint64_t pvn, pvns, pvp, pvb, pvl; uint64_t vn, vns, vp, vb, vl; mtl_variant_stats(&vn, &vns, &vp, &vb, &vl); r->variants = (unsigned)(vn - pvn); r->variant_ms = (vns - pvns) / 1e6; r->variants_pre = (unsigned)(vp - pvp); r->variants_bg = (unsigned)(vb - pvb); r->plain_draws = (unsigned)(vl - pvl); pvn = vn; pvns = vns; pvp = vp; pvb = vb; pvl = vl;
        }
        plib = lib_; ppso = pso_;
        trow(f, "@t_s", (now_ns() - g_t0_ns) / 1e9);
        trow(f, "@drawable_ms", mtl_drawable_ns_take() / 1e6);
        trow(f, "@scan_ms", mtl_shader_scan_ns_take() / 1e6);   // shader loads' scans of the MSL text (nvn_mtl.m shader_load_mode)
        trow(f, "@sub_wall_ms", atomic_exchange(&g_sub_wall_ns, 0) / 1e6); trow(f, "@sub_cpu_ms", atomic_exchange(&g_sub_cpu_ns, 0) / 1e6); trow(f, "@sub_instr", (double)atomic_exchange(&g_sub_instr, 0));
    } else atomic_store(&g_nvn_ns, 0);
    g_acq_wait_ns = g_pq_wait_ns = 0;
    PSTEP(PS_STATS);
    if (f >= 8) { double g = mtl_gpu_ms(f - 8); if (g >= 0) { tpush(3, g); trow(f - 8, "@gpu_ms", g); g_hr[g_hn++ % HRN] = g; }   // GPU 时间滞后 8 帧取（已完成） | GPU time is taken 8 frames late (already completed)
        { lf_rec *r = &g_lf[(f - 8) % LFN];   // 长帧日志（缺省开，DM_LONGFRAME=0 关）：整帧 > 20 ms 或 GPU > 16.7 ms、且明显高于近况，才打一行 | long-frame log (on by default, DM_LONGFRAME=0 turns it off): a line is printed only when the whole frame > 20 ms or GPU > 16.7 ms, and it is clearly above recent conditions
          static int on = -1; if (on < 0) { const char *e = getenv("DM_LONGFRAME"); on = !(e && !strcmp(e, "0")); }
          // 「长」是相对近况说的：稳定跑在 30 帧（菜单 / 无窗口宿主）或持续过载时每帧都 > 20 ms，那不是长帧，不刷屏——要比近 16 帧的滑动均值高出四成才算
          // "Long" is relative to recent conditions: when running steadily at 30 fps (menus / windowless host) or under sustained overload, every frame is > 20 ms; those are not long frames and must not flood the log - a frame has to be 40% above the sliding mean of the last 16 frames to count
          static double ef = 16.7, eg = 8; int lf = r->fr > 20.0 && r->fr > 1.4 * ef, lg = g > 16.7 && g > 1.3 * eg;
          if (r->f == f - 8) { ef += ((r->fr < 3 * ef ? r->fr : 3 * ef) - ef) / 16; eg += ((g < 3 * eg ? g : 3 * eg) - eg) / 16; }
          if (r->f == f - 8 && f - 8 > 0 && (lf || lg) && hitch_overlay_note) {   // every long frame on the panel too (fps_overlay.h, user 2026-11-16: "每个卡顿 都有 可视化的 了解")
              const lf_rec *pv = &g_lf[(f - 9) % LFN];
              hitch_info h = {r->t_s, r->fr, r->nv, g, r->make_ms, r->up_ms, r->up_mb, r->pso, r->lib, r->up, r->rup, r->ls || (f >= 9 && pv->f == f - 9 && pv->ls)};
              hitch_overlay_note(&h, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));   // the panel's clock (nvn_mtl.m shader_overlay_prepare)
          }
          if (on && r->f == f - 8 && f - 8 > 0 && (lf || lg)) { char b[1024];
              snprintf(b, sizeof b, "帧 %llu（%.2f s）整帧 %.1f ms，提交+出图 %.1f ms，GPU %.1f ms；新建管线 %u 条 + 着色器库 %u 个共 %.1f ms；上传贴图 首传 %u 张 + 重传 %u 次 %.1f MB / %.1f ms",
                       (unsigned long long)r->f, r->t_s, r->fr, r->nv, g, r->pso, r->lib, r->make_ms, r->up, r->rup, r->up_mb, r->up_ms);
              // 可见性：长帧「晚出来」的那段时间屏幕上停着的是上一帧；上一帧若是读取画面（或本帧自己就是），玩家看到的只是读取画面多停了一下，没有运动被打断
              // Visibility: during the time a long frame "comes out late", what stays on screen is the previous frame; if the previous frame was a loading screen (or this frame itself is one), all the player sees is the loading screen staying a bit longer, with no motion interrupted
              const lf_rec *pv = &g_lf[(f - 9) % LFN]; int hidden = r->ls || (f >= 9 && pv->f == f - 9 && pv->ls);
              if (hidden) strlcat(b, "；接读取画面，不可见", sizeof b);
              if (lf_detail()) { char d[384]; snprintf(d, sizeof d, "；绘制 %u 次、渲染通道 %u 个、新建贴图视图 %u 个；当场编译补丁变体 %u 个共 %.1f ms，读预编的补丁变体 %u 个，后台编补丁变体 %u 个，边框补丁没好先用原管线画 %u 次", r->draws, r->passes, r->views, r->variants, r->variant_ms, r->variants_pre, r->variants_bg, r->plain_draws); strlcat(b, d, sizeof b); }
              dm_longframe_note(b); } }
        uint64_t g0, g1; if (frame_rec() && mtl_gpu_span(f - 8, &g0, &g1)) { trow(f - 8, "@gpu_beg_ms", (g0 - g_t0_ns) / 1e6); trow(f - 8, "@gpu_end_ms", (g1 - g_t0_ns) / 1e6); } }
    PSTEP(PS_LONG);
    prev_in = t0; prev_pass = ps; prev_draw = dr;
    dump_frame();
    PSTEP(PS_DUMP);
    mtl_noread_mark_frame();   // OOT_NOREAD_PROBE (no-op unless set)
    if (sync_lag_frame_on()) { int tk; uint64_t fz = fence_now(&tk); if (!tk && fz) { g_pf_fence[g_pf_n++ & 15] = fz;   // the fence that ends this frame (TOTK_SYNC_LAG=2)
        if (synclog_env() && g_frame >= 1000) LOG("[rd-frame] F%llu present-fence=%llu", (unsigned long long)g_frame, (unsigned long long)fz); } }   // with TOTK_SYNC_LOG: the frame's last fence, for the [rd-wait] attribution
    if (g_frame % TWIN == 0) tsummary(g_frame);
    if (call_stats_on() && g_frame % 300 == 0) {
        static uint64_t pd; uint64_t ps2, dr2; mtl_stats(&ps2, &dr2); uint64_t all = dr2 - pd; pd = dr2;
        pthread_mutex_lock(&g_call_stats_mu);
        uint64_t cs_calls = g_cs_calls, cs_draws = g_cs_draws, cs_same_calls = g_cs_same_calls, cs_same_draws = g_cs_same_draws, cs_bytes = g_cs_bytes, cs_same_bytes = g_cs_same_bytes;
        g_cs_calls = g_cs_draws = g_cs_same_calls = g_cs_same_draws = g_cs_bytes = g_cs_same_bytes = 0;
        pthread_mutex_unlock(&g_call_stats_mu);
        LOG("[nvn] 调用列表 近 300 帧：每帧绘制 %.0f，其中来自被调用列表 %.0f（%.0f%%），与上一帧完全相同的列表里 %.0f（%.0f%%）；每帧调用 %.0f 次 / %.0f KB，相同的 %.0f 次 / %.0f KB",
            all / 300.0, cs_draws / 300.0, all ? 100.0 * cs_draws / all : 0, cs_same_draws / 300.0, all ? 100.0 * cs_same_draws / all : 0,
            cs_calls / 300.0, cs_bytes / 300.0 / 1024, cs_same_calls / 300.0, cs_same_bytes / 300.0 / 1024);
    }
    if (!async_replay() && !g_qo_pdefer) mtl_set_frame(g_frame);   // a queued present sets it on the queue-order thread
    else if (g_frame % 300 == 0) { uint64_t d = atomic_exchange(&g_x_drains, 0), dn = atomic_exchange(&g_x_drain_ns, 0);
        pthread_mutex_lock(&g_xq_mu); uint64_t q = g_xq_in - g_xq_done; pthread_mutex_unlock(&g_xq_mu);
        LOG("[nvn] 翻译线程 至帧 %llu：排空等待 %llu 次 / %.1f ms（近 300 帧），队列中 %llu 项", (unsigned long long)g_frame, (unsigned long long)d, dn / 1e6, (unsigned long long)q); }
    PSTEP(PS_SUMMARY);
    // 真机语义：出图只入队、立即返回；本帧显示时刻按节拍器排，该贴图到「显示时刻 + 一个周期」才可再获取（阻塞在 AcquireTexture）
    // Real-device semantics: present only enqueues and returns immediately; this frame's display time is scheduled by the pacer, and the texture can be acquired again only at "display time + one period" (blocking in AcquireTexture)
    uint64_t period = present_period(o), now = dm_detclock_enabled() ? guest_ns() : now_ns();
    if (totk_sr_on()) sr_frame(o);
    nvn_pacer pc = {o->pace};
    uint64_t slot = now;   // a frame the display link paced is shown from its present on, and the beat follows it (nvn_pace_follow)
    if (o->follow) nvn_pace_follow(&pc, now); else slot += nvn_pace(&pc, now, period);
    o->pace = pc.target;
    if (idx >= 0 && idx < 4) o->avail[idx] = period ? slot + period : 0;
    static uint64_t prev_slot; if (prev_slot && period) trow(f, "@display_ms", (slot - prev_slot) / 1e6); prev_slot = slot;   // 屏幕上相邻两帧的显示间隔（掉帧看这个） | display interval between two adjacent frames on screen (this is the one to look at for dropped frames)
    // 实际呈现间隔（窗口模式）：滞后 8 次出图取（呈现回调已到），第 n 次与第 n−1 次之差；−1 = 被丢弃
    // Actual presentation interval (windowed mode): taken 8 presents late (the presented callback has arrived by then), as the difference between the n-th and the (n−1)-th; −1 = discarded
    { extern uint64_t mtl_present_skipped(void); const uint64_t skipped = mtl_present_skipped(), tickets = o->presents - skipped;   // presents left out take no ticket (nvn_mtl.m)
    static uint64_t skipped_seen; const int left_out = skipped != skipped_seen; skipped_seen = skipped;   // this present was left out: its ticket did not move, so no row (swap-cs6: 45 rows repeated the last interval)
    if (tickets > 9 && !left_out) { uint64_t n = tickets - 8; double a_ = mtl_presented_time(n), b_ = mtl_presented_time(n - 1);
        if (a_ < 0) trow(f - 8, "@presented_ms", -1); else if (a_ > 0 && b_ > 0) trow(f - 8, "@presented_ms", (a_ - b_) * 1e3);
        g_pres_iv[g_presn++ % TWIN] = a_ < 0 ? -1 : (a_ > 0 && b_ > 0 ? (a_ - b_) * 1e3 : 0);
        { double iv_ = a_ < 0 ? -1 : (a_ > 0 && b_ > 0 ? (a_ - b_) * 1e3 : 0); mtl_ub_present(iv_); }   // 同进程交替测量（DM_NVN_UB）按相统计上屏间隔；没开时只是一次原子读 | same-process alternating measurement (DM_NVN_UB) tallies on-screen present intervals per phase; when off it is just one atomic read
        dm_perf_present(a_ < 0 ? -1 : (a_ > 0 && b_ > 0 ? (a_ - b_) * 1e3 : 0));   // 上屏间隔另存一圈，tsummary 每 300 帧报掉帧（M1 判据） | on-screen present intervals are also kept in a separate ring; tsummary reports dropped frames every 300 frames (M1 criterion)
        if (a_ > 0) trow(f - 8, "@pres_at_ms", a_ * 1e3 - g_t0_ns / 1e6);
        /* the display link's pacing of the same present (nvn_mtl.m mtl_present_diag): queued, taken at the tick, the
           tick's target, the drawable copy's GPU end (ms since process start), older frames merged away */
        double q_in, q_tick, q_tgt, q_blit; int q_merged;
        if (frame_rec() && mtl_present_diag(n, &q_in, &q_tick, &q_tgt, &q_blit, &q_merged)) {
            double z = g_t0_ns / 1e6;
            trow(f - 8, "@pq_in_ms", q_in * 1e3 - z); trow(f - 8, "@pq_tick_ms", q_tick * 1e3 - z);
            if (q_tgt > 0) trow(f - 8, "@pq_target_ms", q_tgt * 1e3 - z);
            if (q_blit > 0) trow(f - 8, "@pq_blit_end_ms", q_blit * 1e3 - z);
            trow(f - 8, "@pq_merged", q_merged);
        } } }   // (the last brace closes the tickets block) 上屏时刻（进程起点 ms；presentedTime 与 mach_absolute_time 同基） | on-screen present time (ms since process start; presentedTime shares a time base with mach_absolute_time)
    if (f >= 8 && slow_on()) slow_emit(f - 8);
    PSTEP(PS_END); present_steps_report(f);
    prev_out = now_ns();
    totk_tl(TL_PRES_OUT, 0, 0);
}
