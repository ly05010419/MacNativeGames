// cp77：Switch 2 NVN 的 DLSS 入口与其它 NS2 缺失入口的宿主实现。
//
// DLSS 客体（NVNdlssNetworkBuilder / NVNdlssNetwork / NVNdlssParameters）由游戏按 NVN 头的保留大小自己分配，
// 宿主按驱动布局直接读写客体（偏移与大小见 cp77_nvn_dlss.h），Get 读回同一处 —— 游戏 memcpy 客体、或者自己读字段都拿得到真值。
// 上一轮的边表方案只在本进程里按地址记状态，客体本身留着上一任的垃圾，游戏一旦拷贝客体就全丢；现在写客体。
//
// 本宿主没有 DLSS 放大器：网络初始化回 1（会话可用），GetOptimalSettings 六个出参一律答输出分辨率（1:1），
// nvnCommandBufferEvaluateDlss（hle_nvn.c）录一条输入色 → 输出色的贴图拷贝。画面因此正确但没有抗锯齿。
//
// CP77_NS2_LOG_MAX=N：每个入口最多记 N 次（默认 4）。
#include "../../host/hle.h"
#include "nvn_impl.h"
#include "nvn_obj.h"
#include "cp77_nvn_dlss.h"
#include <execinfo.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>

int nvn_samp_pool_base(const void *pool);   // hle_nvn.c

static _Atomic int g_cp77_dlss_saved_pct;      /* 0 = auto (game default), or 34..100 from settings panel */
static _Atomic uint32_t g_cp77_dlss_saved_sz;  /* packed (w << 16 | h) for exact custom render size, 0 = use pct/auto */
static _Atomic uintptr_t g_cp77_dlss_net;      /* active guest NVNdlssNetwork pointer (v262144: cached descriptor at +0x848) */
static _Atomic int g_cp77_dlss_rebuild_req;    /* 1 = invalidate REDengine cached DLSS out_w on next present */

void cp77_dlss_set_saved_pct(int pct) {
    if (pct < 34 || pct > 100) pct = 0;
    atomic_store(&g_cp77_dlss_saved_sz, 0);
    atomic_store(&g_cp77_dlss_saved_pct, pct);
}
int cp77_dlss_saved_pct(void) {
    return atomic_load(&g_cp77_dlss_saved_pct);
}
void cp77_dlss_set_saved_size(unsigned w, unsigned h) {
    if (w >= 640 && w <= 1920 && h >= 360 && h <= 1080) {
        w = (w + 1u) & ~1u; if (w > 1920u) w = 1920u;
        h = (h + 1u) & ~1u; if (h > 1080u) h = 1080u;
        atomic_store(&g_cp77_dlss_saved_pct, 0);
        atomic_store(&g_cp77_dlss_saved_sz, (uint32_t)((w << 16) | h));
    } else {
        atomic_store(&g_cp77_dlss_saved_sz, 0);
    }
}
uint32_t cp77_dlss_saved_size(void) {
    return atomic_load(&g_cp77_dlss_saved_sz);
}
void cp77_dlss_request_live_rebuild(void) {
    atomic_store(&g_cp77_dlss_rebuild_req, 1);
}
/* Runs on the guest render thread at present (hle_nvn.c). In REDengine4 v262144, main+0x853e20 compares
   the frame's DLSS descriptor against its cached copy at (n + 0x848): {enabled(+0x848), preset(+0x84c),
   out_w(+0x850), out_h(+0x854), flag(+0x858)}. Clearing out_w when it matches DLN_OUT_W/H makes REDengine
   safely drain both NVN queues, finalize & re-initialize DLSS with our updated optimal settings, and
   publish the new render resolution to the renderer on the very next frame. */
void cp77_dlss_poll_live_rebuild(void) {
    if (!atomic_exchange(&g_cp77_dlss_rebuild_req, 0)) return;
    void *n = (void *)atomic_load(&g_cp77_dlss_net);
    if (!cp77_guest_ptr(n)) return;
    uint32_t net_w = cp77_get32(n, DLN_OUT_W), net_h = cp77_get32(n, DLN_OUT_H);
    if (!net_w || !net_h) return;
    uint32_t cached_w = cp77_get32(n, 0x850), cached_h = cp77_get32(n, 0x854);
    if (cached_w == net_w && cached_h == net_h) {
        cp77_put32(n, 0x850, 0);
        LOG("[cp77-ns2] live resolution hot-reload: invalidated cached DLSS output %ux%u (net=%p)", net_w, net_h, n);
    } else {
        LOG("[cp77-ns2] live resolution hot-reload skipped: cached=%ux%u != net=%ux%u", cached_w, cached_h, net_w, net_h);
    }
}

enum {
    E_NetBldSetDevice, E_NetBldSetDefaults, E_NetBldSetFlags, E_NetBldSetMaxEval,
    E_NetBldSetMethod, E_NetBldSetPreset, E_NetBldSetOutRes, E_NetBldSetTexIDs,
    E_NetBldSetStorage, E_NetBldGetStorageSize, E_NetBldGetOptimal, E_NetInit, E_NetFinalize, E_NetResize,
    E_ParamsSetDefaults, E_ParamsSetTex, E_ParamsOther,
    E_QGetCmdMem, E_QGetCtlMem, E_QGetCompMem, E_QGetRTMem, E_QResetCounts,
    E_ProgSetDebugHashes, E_SampPoolRegBuilder, E_QBldSetRTMem,
    E_COUNT
};
static _Atomic unsigned g_cp77_cnt[E_COUNT];
static long g_cp77_max = -2;

static void cp77_hexdump(const char *tag, const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    char line[16 * 3 + 1];
    for (size_t i = 0; i < n; i += 16) {
        size_t k = n - i < 16 ? n - i : 16;
        for (size_t j = 0; j < k; j++) snprintf(line + j * 3, 4, "%02x ", b[i + j]);
        line[k * 3] = 0;
        LOG("[cp77-ns2] %s +%#zx: %s", tag, i, line);
    }
}

static void cp77_note(int id, const char *name, const void *obj, size_t dump, const void *lr, uint64_t a1, uint64_t a2) {
    if (g_cp77_max == -2) { const char *e = getenv("CP77_NS2_LOG_MAX"); g_cp77_max = e ? atol(e) : 4; }
    if ((long)atomic_fetch_add(&g_cp77_cnt[id], 1) >= g_cp77_max) return;
    LOG("[cp77-ns2] %s obj=%p lr=%p a1=%#llx a2=%#llx", name, obj, lr, (unsigned long long)a1, (unsigned long long)a2);
    if (dump && obj) cp77_hexdump(name, obj, dump);
}

// ---------- DLSS：网络构建器（客体 0xC0）----------
NVN_NOPROTO(nvnDlssNetworkBuilderSetDefaults, void, void *b) {
    cp77_dlss_builder_defaults(b);
    cp77_note(E_NetBldSetDefaults, "NetBldSetDefaults", b, DLB_SIZE, __builtin_return_address(0), 0, 0);
}
NVN_NOPROTO(nvnDlssNetworkBuilderSetDevice, void, void *b, void *d) {
    cp77_putp(b, DLB_DEVICE, d);
    cp77_note(E_NetBldSetDevice, "NetBldSetDevice", b, 0, __builtin_return_address(0), (uint64_t)(uintptr_t)d, 0);
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetDevice, void *, const void *b) { return (void *)cp77_getp(b, DLB_DEVICE); }
NVN_NOPROTO(nvnDlssNetworkBuilderSetFlags, void, void *b, uint32_t f) {
    cp77_put32(b, DLB_FLAGS, f);
    cp77_note(E_NetBldSetFlags, "NetBldSetFlags", b, 0, __builtin_return_address(0), f, 0);
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetFlags, uint32_t, const void *b) { return cp77_get32(b, DLB_FLAGS); }
NVN_NOPROTO(nvnDlssNetworkBuilderSetOutputResolution, void, void *b, int w, int h) {
    cp77_put32(b, DLB_OUT_W, (uint32_t)w); cp77_put32(b, DLB_OUT_H, (uint32_t)h);
    cp77_note(E_NetBldSetOutRes, "NetBldSetOutputResolution", b, 0, __builtin_return_address(0), (uint32_t)w, (uint32_t)h);
    static _Atomic unsigned traces;
    const char *trace = getenv("CP77_DLSS_CALLERS");
    if (trace && atoi(trace) && atomic_fetch_add_explicit(&traces, 1, memory_order_relaxed) < 8) {
        void *frames[16];
        int count = backtrace(frames, (int)(sizeof frames / sizeof frames[0]));
        LOG("[cp77-ns2] DLSS output %dx%d callers:", w, h);
        backtrace_symbols_fd(frames, count, 2);
    }
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetOutputResolution, void, const void *b, int *w, int *h) {
    if (w) *w = (int)cp77_get32(b, DLB_OUT_W);
    if (h) *h = (int)cp77_get32(b, DLB_OUT_H);
}
NVN_NOPROTO(nvnDlssNetworkBuilderSetMethod, void, void *b, int m) {
    cp77_put32(b, DLB_METHOD, (uint32_t)m);
    cp77_note(E_NetBldSetMethod, "NetBldSetMethod", b, 0, __builtin_return_address(0), (uint32_t)m, 0);
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetMethod, int, const void *b) { return (int)cp77_get32(b, DLB_METHOD); }
NVN_NOPROTO(nvnDlssNetworkBuilderSetPreset, void, void *b, int p) {
    cp77_put32(b, DLB_PRESET, (uint32_t)p);
    cp77_note(E_NetBldSetPreset, "NetBldSetPreset", b, 0, __builtin_return_address(0), (uint32_t)p, 0);
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetPreset, int, const void *b) { return (int)cp77_get32(b, DLB_PRESET); }
NVN_NOPROTO(nvnDlssNetworkBuilderSetMaxEvaluationEntries, void, void *b, int n) {
    cp77_put32(b, DLB_MAXENT, (uint32_t)n);
    cp77_note(E_NetBldSetMaxEval, "NetBldSetMaxEvaluationEntries", b, 0, __builtin_return_address(0), (uint32_t)n, 0);
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetMaxEvaluationEntries, int, const void *b) { return (int)cp77_get32(b, DLB_MAXENT); }
NVN_NOPROTO(nvnDlssNetworkBuilderSetStorage, void, void *b, void *mem, size_t n) {
    cp77_putp(b, DLB_MEM, mem);
    memcpy((uint8_t *)b + DLB_MEMSZ, &n, 8);
    cp77_note(E_NetBldSetStorage, "NetBldSetStorage", b, 0, __builtin_return_address(0), (uint64_t)(uintptr_t)mem, (uint64_t)n);
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetMemory, void *, const void *b) { return (void *)cp77_getp(b, DLB_MEM); }
NVN_NOPROTO(nvnDlssNetworkBuilderGetMemorySize, size_t, const void *b) {
    size_t n; memcpy(&n, (const uint8_t *)b + DLB_MEMSZ, 8); return n;
}
// 两个参数一个是纹理池（客方内存里的 16 字节 NVNtexturePool），一个是 32 项 int 的纹理号数组，都是客方指针，按地址空间分不出来。
// 按内容判：纹理号数组的前 8 项都是小值（-1..0x10000），纹理池的头 8 字节是宿主 pool_t 指针（0x7f…），拆成 int 是大数。
// 认得出数组才拷 128 字节（否则是从 16 字节的池对象上越界读），另一个参数存进纹理池字段。
static int cp77_looks_like_ids(const void *p) {
    if (!cp77_guest_ptr(p)) return 0;
    const int32_t *v = (const int32_t *)p;
    for (int i = 0; i < 8; i++) if (v[i] < -1 || v[i] > 0x10000) return 0;
    return 1;
}
NVN_NOPROTO(nvnDlssNetworkBuilderSetTextureIDs, void, void *b, const void *a1, const void *a2) {
    int i1 = cp77_looks_like_ids(a1), i2 = cp77_looks_like_ids(a2);
    const void *ids = i1 && !i2 ? a1 : i2 && !i1 ? a2 : NULL;
    const void *pool = ids == a1 ? a2 : ids == a2 ? a1 : a1;   // 都认不出时按 (池, 数组) 次序取第一个
    cp77_putp(b, DLB_POOL, pool);
    if (ids) memcpy((uint8_t *)b + DLB_IDS, ids, 32 * 4);
    cp77_note(E_NetBldSetTexIDs, "NetBldSetTextureIDs", b, 0, __builtin_return_address(0), (uint64_t)(uintptr_t)a1, (uint64_t)(uintptr_t)a2);
    LOG("[cp77-ns2] NetBldSetTextureIDs a1=%p a2=%p → 纹理池 %p，纹理号数组 %p（%s）", a1, a2, pool, ids, ids ? "已拷 32 项" : "没认出来，没拷");
}
NVN_NOPROTO(nvnDlssNetworkBuilderGetTexturePool, const void *, const void *b) { return cp77_getp(b, DLB_POOL); }
NVN_NOPROTO(nvnDlssNetworkBuilderGetTextureIDs, void, const void *b, int *ids) {
    if (ids) memcpy(ids, (const uint8_t *)b + DLB_IDS, 32 * 4);
}
// 本宿主不实现 DLSS：没有网络存储要占，答 0（游戏接着传 pool=NULL 的 SetStorage，这条路它已经走通过）。
NVN_NOPROTO(nvnDlssNetworkBuilderGetStorageSize, size_t, const void *b) {
    (void)b;
    cp77_note(E_NetBldGetStorageSize, "NetBldGetStorageSize", b, 0, __builtin_return_address(0), 0, 0);
    return 0x1000;
}
// 六个出参（NVN2 次序：最佳宽高、最小宽高、最大宽高；参见 nxnative hle_nvn.c NVN2 DLSS）。
// 只有「六个都像客方 int 出参，且挤在同一小段内存里（max-min ≤ 256）」才全写 —— 上一轮首崩
// （fault=0x17624512120）就是往寄存器残留值上写。实测 cp77 这六个指针是**降序**连续的栈槽
// （0x…eaac, 0x…eaa8, …, 0x…ea98），所以不能假定升序；真正要防的是「有指针是野值」。
NVN_NOPROTO(nvnDlssNetworkBuilderGetOptimalSettings, uint64_t, const void *b, int *ow, int *oh, int *xw, int *xh, int *nw, int *nh) {
    int o[6];
    int method = (int)cp77_get32(b, DLB_METHOD);
    cp77_dlss_optimal_for((int)cp77_get32(b, DLB_OUT_W), (int)cp77_get32(b, DLB_OUT_H), method, o);
    int *out[6] = {ow, oh, xw, xh, nw, nh};
    int wrote = 0, cluster = 1;
    const char *lo = (const char *)out[0], *hi = (const char *)out[0];
    for (int i = 0; i < 6; i++) {
        if (!cp77_guest_ptr(out[i])) { cluster = 0; break; }
        if ((const char *)out[i] < lo) lo = (const char *)out[i];
        if ((const char *)out[i] > hi) hi = (const char *)out[i];
    }
    if (cluster && (uintptr_t)(hi - lo) > 256) cluster = 0;   // 不在一处：其中有野值，一个都不写
    if (cluster) {
        for (int i = 0; i < 6; i++) { *out[i] = o[i]; wrote++; }
    }
    static int last_o[6];
    int changed = memcmp(last_o, o, sizeof o) != 0;
    if (changed) memcpy(last_o, o, sizeof o);
    if (changed || (long)atomic_fetch_add(&g_cp77_cnt[E_NetBldGetOptimal], 1) < 4) {
        LOG("[cp77-ns2] NetBldGetOptimalSettings 输出 %ux%u 方法 %u（档位比例 %.2f，MetalFX Temporal Scaler）→ 六个出参 %d/%d 写了%s："
            "最佳 %dx%d、最小 %dx%d、最大 %dx%d；指针 %p %p %p %p %p %p",
            cp77_get32(b, DLB_OUT_W), cp77_get32(b, DLB_OUT_H), cp77_get32(b, DLB_METHOD), cp77_dlss_ratio(method),
            wrote, 6, cluster ? "" : "（指针不成簇，未写）",
            o[0], o[1], o[2], o[3], o[4], o[5], (void *)ow, (void *)oh, (void *)xw, (void *)xh, (void *)nw, (void *)nh);
    }
    return 1;
}

// ---------- DLSS：网络（客体 0x218）----------
NVN_NOPROTO(nvnDlssNetworkInitialize, uint64_t, void *n, const void *b) {
    memset(n, 0, DLN_SIZE);
    cp77_putp(n, DLN_DEVICE, cp77_getp(b, DLB_DEVICE));
    cp77_putp(n, DLN_POOL, cp77_getp(b, DLB_POOL));
    memcpy((uint8_t *)n + DLN_IDS, (const uint8_t *)b + DLB_IDS, 32 * 4);
    cp77_putp(n, DLN_HANDLE, n);
    cp77_put32(n, DLN_MAXENT, cp77_get32(b, DLB_MAXENT));
    cp77_put32(n, DLN_METHOD, cp77_get32(b, DLB_METHOD));
    cp77_put32(n, DLN_PRESET, cp77_get32(b, DLB_PRESET));
    cp77_put32(n, DLN_OUT_W, cp77_get32(b, DLB_OUT_W));
    cp77_put32(n, DLN_OUT_H, cp77_get32(b, DLB_OUT_H));
    cp77_put32(n, DLN_FLAGS, cp77_get32(b, DLB_FLAGS));
    uint64_t serial = nvn_new_serial();
    cp77_putp(n, DLN_SERIAL, (const void *)(uintptr_t)serial);
    cp77_put32(n, DLN_MAX_W, cp77_get32(b, DLB_OUT_W));   // Resize 的上限
    cp77_put32(n, DLN_MAX_H, cp77_get32(b, DLB_OUT_H));
    atomic_store(&g_cp77_dlss_net, (uintptr_t)n);
    cp77_note(E_NetInit, "NetInitialize", n, 0, __builtin_return_address(0), (uint64_t)(uintptr_t)b, 0);
    LOG("[cp77-ns2] DLSS 网络 %p (serial=%llu)：输出 %ux%u 方法 %u 预设 %u 标志 %#x 条目 %u（MetalFX Temporal Scaler）", n,
        (unsigned long long)serial, cp77_get32(b, DLB_OUT_W), cp77_get32(b, DLB_OUT_H), cp77_get32(b, DLB_METHOD),
        cp77_get32(b, DLB_PRESET), cp77_get32(b, DLB_FLAGS), cp77_get32(b, DLB_MAXENT));
    return 1;
}
NVN_NOPROTO(nvnDlssNetworkFinalize, void, void *n) {
    if (n && atomic_load(&g_cp77_dlss_net) == (uintptr_t)n) atomic_store(&g_cp77_dlss_net, 0);
    uint64_t serial = n ? (uint64_t)cp77_getp(n, DLN_SERIAL) : 0;
    if (serial) mtl_dlss_forget(serial);
    if (n) memset(n, 0, DLN_SIZE);
    cp77_note(E_NetFinalize, "NetFinalize", n, 0, __builtin_return_address(0), 0, 0);
}
NVN_NOPROTO(nvnDlssNetworkResize, uint64_t, void *n, int w, int h) {
    uint32_t mw = cp77_get32(n, DLN_MAX_W), mh = cp77_get32(n, DLN_MAX_H);
    cp77_note(E_NetResize, "NetResize", n, 0, __builtin_return_address(0), (uint32_t)w, (uint32_t)h);
    if (w <= 0 || h <= 0 || (mw && ((uint32_t)w > mw || (uint32_t)h > mh))) {
        LOG("[cp77-ns2] NetResize %dx%d 超过上限 %ux%u：回 0", w, h, mw, mh);
        return 0;
    }
    cp77_put32(n, DLN_OUT_W, (uint32_t)w); cp77_put32(n, DLN_OUT_H, (uint32_t)h);
    LOG("[cp77-ns2] NetResize 输出分辨率改 %dx%d（上限 %ux%u）", w, h, mw, mh);
    return 1;
}

// ---------- DLSS：参数（客体 0xC8）----------
NVN_NOPROTO(nvnDlssParametersSetDefaults, void, void *p) {
    cp77_dlss_params_defaults(p);
    cp77_note(E_ParamsSetDefaults, "ParamsSetDefaults", p, DLP_SIZE, __builtin_return_address(0), 0, 0);
}
#define CP77_PTEX(NAME, AT, ID)                                                                                   \
    NVN_NOPROTO(NAME, void, void *p, const void *t, const void *v) {                                              \
        cp77_putp(p, AT, t); cp77_putp(p, AT + 8, v);                                                             \
        cp77_note(ID, #NAME, p, 0, __builtin_return_address(0), (uint64_t)(uintptr_t)t, (uint64_t)(uintptr_t)v);   \
    }
CP77_PTEX(nvnDlssParametersSetInputColor, DLP_COLOR, E_ParamsSetTex)
CP77_PTEX(nvnDlssParametersSetOutputColor, DLP_OUTPUT, E_ParamsSetTex)
CP77_PTEX(nvnDlssParametersSetMotionVectors, DLP_MOTION, E_ParamsSetTex)
CP77_PTEX(nvnDlssParametersSetDepth, DLP_DEPTH, E_ParamsSetTex)
CP77_PTEX(nvnDlssParametersSetBiasCurrentColorMask, DLP_BIAS, E_ParamsSetTex)
CP77_PTEX(nvnDlssParametersSetExposureTexture, DLP_EXPOSURE, E_ParamsSetTex)
/* 这套 SDK 的成对入口叫 nvnDlssParameters{Set,Get}<字段>（不是 <字段>{Set,Get}）：名字表 658–690 行，
   写错名字会在 nvn_init_slots 里直接 die（「NVN 实现 %s 不在 main 的名字表里」）。 */
#define CP77_PPAIR(FIELD, AT, ID, T)                                                                               \
    NVN_NOPROTO(nvnDlssParameters##Set##FIELD, void, void *p, T x, T y) {                                           \
        cp77_put32(p, AT, (uint32_t)x); cp77_put32(p, AT + 4, (uint32_t)y);                                         \
        cp77_note(ID, #FIELD " Set", p, 0, __builtin_return_address(0), 0, 0);                                      \
    }                                                                                                               \
    NVN_NOPROTO(nvnDlssParameters##Get##FIELD, void, const void *p, T *x, T *y) {                                   \
        if (x) *x = (T)cp77_get32(p, AT);                                                                           \
        if (y) *y = (T)cp77_get32(p, AT + 4);                                                                       \
    }
CP77_PPAIR(InputSubrectangleSize, DLP_INSIZE, E_ParamsOther, int)
CP77_PPAIR(InputColorSubrectangleBase, DLP_BASE_COLOR, E_ParamsOther, int)
CP77_PPAIR(DepthSubrectangleBase, DLP_BASE_DEPTH, E_ParamsOther, int)
CP77_PPAIR(MotionVectorSubrectangleBase, DLP_BASE_MOTION, E_ParamsOther, int)
CP77_PPAIR(BiasCurrentColorSubrectangleBase, DLP_BASE_BIAS, E_ParamsOther, int)
CP77_PPAIR(OutputSubrectangleBase, DLP_BASE_OUTPUT, E_ParamsOther, int)
#undef CP77_PPAIR
#define CP77_PFPAIR(FIELD, AT, ID)                                                                                 \
    NVN_NOPROTO(nvnDlssParameters##Set##FIELD, void, void *p, float x, float y) {                                   \
        cp77_putf(p, AT, x); cp77_putf(p, AT + 4, y);                                                               \
        cp77_note(ID, #FIELD " Set", p, 0, __builtin_return_address(0), 0, 0);                                      \
    }                                                                                                               \
    NVN_NOPROTO(nvnDlssParameters##Get##FIELD, void, const void *p, float *x, float *y) {                           \
        if (x) *x = cp77_getf(p, AT);                                                                               \
        if (y) *y = cp77_getf(p, AT + 4);                                                                           \
    }
CP77_PFPAIR(JitterOffset, DLP_JITTER, E_ParamsOther)
CP77_PFPAIR(MotionVectorScale, DLP_MVSCALE, E_ParamsOther)
#undef CP77_PFPAIR
NVN_NOPROTO(nvnDlssParametersSetPreExposure, void, void *p, float v) {
    cp77_putf(p, DLP_PREEXP, v);
    cp77_note(E_ParamsOther, "ParamsSetPreExposure", p, 0, __builtin_return_address(0), 0, 0);
}
NVN_NOPROTO(nvnDlssParametersGetPreExposure, float, const void *p) { return cp77_getf(p, DLP_PREEXP); }
NVN_NOPROTO(nvnDlssParametersSetHistoryReset, void, void *p, uint32_t r) {
    ((uint8_t *)p)[DLP_RESET] = (uint8_t)(r ? 1 : 0);
    cp77_note(E_ParamsOther, "ParamsSetHistoryReset", p, 0, __builtin_return_address(0), r, 0);
}
NVN_NOPROTO(nvnDlssParametersGetHistoryReset, uint64_t, const void *p) { return ((const uint8_t *)p)[DLP_RESET] ? 1 : 0; }
NVN_NOPROTO(nvnDlssParametersSetEvaluationIndex, void, void *p, int i) {
    cp77_put32(p, DLP_INDEX, (uint32_t)i);
    cp77_note(E_ParamsOther, "ParamsSetEvaluationIndex", p, 0, __builtin_return_address(0), (uint32_t)i, 0);
}
NVN_NOPROTO(nvnDlssParametersGetEvaluationIndex, int, const void *p) { return (int)cp77_get32(p, DLP_INDEX); }
NVN_NOPROTO(nvnDlssParametersSetOverlayDebugLayer, void, void *p, int v) { cp77_put32(p, DLP_OVERLAY, (uint32_t)v); }
NVN_NOPROTO(nvnDlssParametersSetOverlayFullScreen, void, void *p, int v) { cp77_put32(p, DLP_OVERLAY + 4, (uint32_t)v); }
NVN_NOPROTO(nvnDlssParametersSetOverlayShowNans, void, void *p, int v) { cp77_put32(p, DLP_OVERLAY + 8, (uint32_t)v); }
NVN_NOPROTO(nvnDlssParametersSetOverlayJitterDebug, void, void *p, int v) { cp77_put32(p, DLP_OVERLAY + 12, (uint32_t)v); }

// ---------- 其余 NS2 缺失入口 ----------
/* CP77：NS2 的队列内存记账。宿主不从 NVNqueue 的池里分配任何东西（命令缓冲区是自建环形缓冲、
   纹理/缓冲直接来自 MTLDevice），所以「已用」为 0 是**语义正确**的回答，不是占位：
   游戏拿它只做「是否接近容量上限」的判断，答 0 与答真值同样不会让它退避。
   为了将来接真值，这里同时把 builder 报来的容量下限记在客体上（见 queue_t）。 */
NVN_NOPROTO(nvnQueueGetTotalCommandMemoryUsed, uint64_t, void *q) {
    queue_t *o = q;
    cp77_note(E_QGetCmdMem, "QueueGetTotalCommandMemoryUsed", q, 0, __builtin_return_address(0), o ? o->rt_cmd : 0, 0);
    return o ? o->use_cmd : 0;
}
NVN_NOPROTO(nvnQueueGetTotalControlMemoryUsed, uint64_t, void *q) {
    queue_t *o = q;
    cp77_note(E_QGetCtlMem, "QueueGetTotalControlMemoryUsed", q, 0, __builtin_return_address(0), o ? o->rt_ctl : 0, 0);
    return o ? o->use_ctl : 0;
}
NVN_NOPROTO(nvnQueueGetTotalComputeMemoryUsed, uint64_t, void *q) {
    queue_t *o = q;
    cp77_note(E_QGetCompMem, "QueueGetTotalComputeMemoryUsed", q, 0, __builtin_return_address(0), o ? o->rt_comp : 0, 0);
    return o ? o->use_comp : 0;
}
NVN_NOPROTO(nvnQueueGetTotalRayTracingMemoryUsed, uint64_t, void *q) {
    queue_t *o = q;
    cp77_note(E_QGetRTMem, "QueueGetTotalRayTracingMemoryUsed", q, 0, __builtin_return_address(0), o ? o->rt_rt : 0, 0);
    return o ? o->use_rt : 0;
}
NVN_NOPROTO(nvnQueueResetMemoryUsageCounts, void, void *q) {
    queue_t *o = q;
    if (o) { o->use_cmd = o->use_ctl = o->use_comp = o->use_rt = 0; o->rt_reset_fence = o->submits; }
    cp77_note(E_QResetCounts, "QueueResetMemoryUsageCounts", q, 0, __builtin_return_address(0), o ? o->submits : 0, 0);
}
// NS2 新增：着色器数据的调试哈希数组，只有抓帧/调试工具会读，不参与编译与渲染。
// 构建器（program_builder_t）没有多余空间放变长数组，宿主只记「被设置过」，Get 答空数组 —— 语义与 nxnative 对未知属性一致。
NVN_NOPROTO(nvnProgramBuilderSetDebugDataHashes, void, void *b, uint64_t n, const uint64_t *hashes) {
    cp77_note(E_ProgSetDebugHashes, "ProgramBuilderSetDebugDataHashes", b, 0, __builtin_return_address(0), n, (uint64_t)(uintptr_t)hashes);
}
NVN_NOPROTO(nvnProgramBuilderGetDebugDataHashes, uint64_t, const void *b, uint64_t *out, uint64_t cap) {
    (void)b; if (out && cap) out[0] = 0; return 0;      /* 没有登记过哈希 */
}
// 与 nvnSamplerPoolRegisterSampler 同一个形状：(pool, id, 构建器)。构建器里的 samp_par 直接登记进宿主采样器表。
NVN_NOPROTO(nvnSamplerPoolRegisterSamplerBuilder, void, void *sp, uint64_t id, void *sb) {
    cp77_note(E_SampPoolRegBuilder, "SamplerPoolRegisterSamplerBuilder", sp, 0, __builtin_return_address(0), id, (uint64_t)(uintptr_t)sb);
    if (sb) {
        cp77_hexdump("SamplerPoolRegisterSamplerBuilder.builder", sb, 0x40);
        mtl_reg_samp(nvn_samp_pool_base(sp) + (int)id, &((const samp_builder_t *)sb)->p);
    }
}
// queue_builder_t 正好 0x40 字节（NVNqueue 构建器的保留大小）放不下新字段：尺寸带魔数暂存进 `flush`
// （该字段只由 QueueBuilderSetCommandFlushThreshold 写、宿主无人读），由 nvnQueueInitialize 搬到队列客体。
NVN_NOPROTO(nvnQueueBuilderSetRayTracingMemorySize, void, void *b, uint64_t sz) {
    queue_builder_t *o = b;
    if (o) o->flush = (0x52543077ull << 32) | (sz & 0xffffffffull);
    cp77_note(E_QBldSetRTMem, "QueueBuilderSetRayTracingMemorySize", b, 0, __builtin_return_address(0), sz, 0);
}
NVN_NOPROTO(nvnQueueBuilderGetRayTracingMemorySize, uint64_t, const void *b) {
    const queue_builder_t *o = b;
    return (o && (o->flush >> 32) == 0x52543077ull) ? (o->flush & 0xffffffffull) : 0;
}
