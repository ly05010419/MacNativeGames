// cp77：Switch 2 NVN 的 DLSS 客体布局与换算。宿主按驱动布局读写**游戏自己分配**的客体，Get 读回同一处。
//
// 事实来源（布局常量，不含本仓代码）：
//   · S2Arm `graphics/nvn/gfx/nvn/nvn2_cmd.h`「DLSS 对象」一节 —— 其事实来自 kartnative（MIT）docs/reference/nvn2.md「Dlss」
//     （马车世界 SDK 19.3.3 反汇编）与火纹 Fortune's Weave 的真机调用实测；客体大小的上界取自 pokopia-recomp nvn2_abi.md §3
//     （游戏自己的栈槽 / 包装类跨度）。
//   · 本文件只取布局常量与换算，代码自写；cp77 是 SDK 20.5.3，与 pokopia（20.5）同代，客体跨度按 0xC0 / 0x218 / 0xC8 写。
//
// 与 S2Arm 的差别：S2Arm 的回放是 MetalFX 时域放大，所以 GetOptimalSettings 按档位给真实比例；本宿主没有放大器，
//   六个出参一律答输出分辨率（1:1），EvaluateDlss 录一条输入色 → 输出色的贴图拷贝（见 hle_nvn.c）。
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// NVNdlssNetworkBuilder 0xC0：+0x00 设备、+0x08 纹理池、+0x10/+0x18 存储与大小、+0x20 标志、+0x24 方法、+0x28 预设、
//   +0x2c/+0x30 输出宽高、+0x34 最多求值条目（缺省 1）、+0x38 纹理号 int[32]。SetDefaults 写 +0x08..+0xbf（设备不清）
enum { DLB_DEVICE = 0x00, DLB_POOL = 0x08, DLB_MEM = 0x10, DLB_MEMSZ = 0x18, DLB_FLAGS = 0x20, DLB_METHOD = 0x24, DLB_PRESET = 0x28,
       DLB_OUT_W = 0x2c, DLB_OUT_H = 0x30, DLB_MAXENT = 0x34, DLB_IDS = 0x38, DLB_SIZE = 0xc0 };
// NVNdlssNetwork 0x218：Initialize 整块清零后填。驱动的 +0x08 设备、+0x10 纹理池、+0x18 纹理号、+0x1c8 最多条目、
//   +0x1d4 方法、+0x1e0 预设、+0x1ec/+0x1f0 输出宽高、+0x210 构建标志；后端句柄（+0xa0）宿主用不到，写一个非 0 标记表示已初始化。
//   DLN_MAX_W / H（+0x1f4 / +0x1f8，驱动 20.5 的 +0x210/+0x214 记它，宿主那里放了构建标志）：Initialize 时的输出分辨率 = Resize 的上限
enum { DLN_DEVICE = 0x08, DLN_POOL = 0x10, DLN_IDS = 0x18, DLN_HANDLE = 0xa0, DLN_MAXENT = 0x1c8, DLN_METHOD = 0x1d4, DLN_PRESET = 0x1e0,
       DLN_OUT_W = 0x1ec, DLN_OUT_H = 0x1f0, DLN_MAX_W = 0x1f4, DLN_MAX_H = 0x1f8, DLN_SERIAL = 0x200, DLN_FLAGS = 0x210, DLN_SIZE = 0x218 };
// NVNdlssParameters 0xC8：(贴图, 视图) 对在 +0x00 输入色、+0x10 输出色、+0x20 运动向量、+0x30 深度、+0x40 偏置掩码、+0x68 曝光；
//   +0x50 抖动 xy、+0x58 运动向量缩放 xy（缺省 1）、+0x60 预曝光（缺省 1）、+0x78 历史重置、+0x7c 求值序号、
//   +0x80 输入子矩形大小（0 = 输入贴图大小）、+0x88/+0x90/+0x98/+0xa0/+0xa8 输入色 / 深度 / 运动 / 偏置 / 输出子矩形起点、
//   +0xb0..+0xbc 叠加调试四项（缺省 -1）。SetDefaults 写满 0..0xc7
enum { DLP_COLOR = 0x00, DLP_OUTPUT = 0x10, DLP_MOTION = 0x20, DLP_DEPTH = 0x30, DLP_BIAS = 0x40, DLP_JITTER = 0x50, DLP_MVSCALE = 0x58,
       DLP_PREEXP = 0x60, DLP_EXPOSURE = 0x68, DLP_RESET = 0x78, DLP_INDEX = 0x7c, DLP_INSIZE = 0x80, DLP_BASE_COLOR = 0x88,
       DLP_BASE_DEPTH = 0x90, DLP_BASE_MOTION = 0x98, DLP_BASE_BIAS = 0xa0, DLP_BASE_OUTPUT = 0xa8, DLP_OVERLAY = 0xb0, DLP_SIZE = 0xc8 };
// 构建标志（NGX 的特性位：第 0 位取反成 HDR，第 1、2、3、6 位照传）：1 运动向量是渲染分辨率、2 运动向量含抖动、3 深度反向（近 1 远 0）、6 自动曝光
enum { DLF_LDR = 1u << 0, DLF_MV_LOWRES = 1u << 1, DLF_MV_JITTERED = 1u << 2, DLF_DEPTH_INVERTED = 1u << 3, DLF_AUTO_EXPOSURE = 1u << 6 };
// 求值记录里六张贴图的次序（Parameters 里 (贴图, 视图) 对的偏移）
enum { DLT_COLOR, DLT_OUTPUT, DLT_MOTION, DLT_DEPTH, DLT_BIAS, DLT_EXPOSURE, DLT_N };
static const unsigned cp77_dlss_tex_at[DLT_N] = {DLP_COLOR, DLP_OUTPUT, DLP_MOTION, DLP_DEPTH, DLP_BIAS, DLP_EXPOSURE};

static inline void cp77_put32(void *o, unsigned at, uint32_t v) { memcpy((uint8_t *)o + at, &v, 4); }
static inline uint32_t cp77_get32(const void *o, unsigned at) { uint32_t v; memcpy(&v, (const uint8_t *)o + at, 4); return v; }
static inline void cp77_putf(void *o, unsigned at, float v) { memcpy((uint8_t *)o + at, &v, 4); }
static inline float cp77_getf(const void *o, unsigned at) { float v; memcpy(&v, (const uint8_t *)o + at, 4); return v; }
static inline void cp77_putp(void *o, unsigned at, const void *p) { memcpy((uint8_t *)o + at, &p, 8); }
static inline const void *cp77_getp(const void *o, unsigned at) { const void *p; memcpy(&p, (const uint8_t *)o + at, 8); return p; }

static inline void cp77_dlss_builder_defaults(void *b) {
    memset((uint8_t *)b + DLB_POOL, 0, DLB_SIZE - DLB_POOL);
    cp77_put32(b, DLB_MAXENT, 1);
}
static inline void cp77_dlss_params_defaults(void *p) {
    memset(p, 0, DLP_SIZE);
    cp77_putf(p, DLP_MVSCALE, 1.0f); cp77_putf(p, DLP_MVSCALE + 4, 1.0f); cp77_putf(p, DLP_PREEXP, 1.0f);
    memset((uint8_t *)p + DLP_OVERLAY, 0xff, 16);
}

// 档位 → 渲染尺寸占输出的比例（NGX：0 性能 1/2、1 均衡 0.58、2 质量 2/3、3 超性能 1/3、4 超质量 0.77、5 DLAA 1）。
// 本宿主不做放大，只用来记日志与判断游戏有没有按它自己的比例渲染。
static inline double cp77_dlss_ratio(int method) {
    static const double r[] = {0.5, 0.58, 2.0 / 3.0, 1.0 / 3.0, 0.77, 1.0};
    return method >= 0 && method < (int)(sizeof r / sizeof *r) ? r[method] : 0.5;
}

// GetOptimalSettings 的六个出参（NGX 次序：最佳宽高、最大宽高、最小宽高）。本宿主没有放大器：六个都答输出分辨率（1:1），
// 游戏因此按输出分辨率渲染，EvaluateDlss 的 1:1 拷贝就是整幅画面。
// optimal / min / max render resolution for NVN2 DLSS (MetalFX Temporal Scaler stand-in)
// o = {opt_w, opt_h, min_w, min_h, max_w, max_h}. Diagnostic CP77_DLSS_1TO1=1 forces 1:1.
extern int cp77_dlss_saved_pct(void);
extern void cp77_dlss_set_saved_pct(int pct);
extern uint32_t cp77_dlss_saved_size(void);                  /* packed (w << 16 | h), 0 = use pct / auto */
extern void cp77_dlss_set_saved_size(unsigned w, unsigned h); /* exact custom render size (0,0 clears) */
extern void cp77_dlss_request_live_rebuild(void);            /* triggers REDengine DLSS rebuild on next frame */
extern void cp77_dlss_poll_live_rebuild(void);               /* called on guest render thread at present */
static inline int cp77_dlss_ceil_div(int v, int d) { return (v + d - 1) / d; }
static inline void cp77_dlss_optimal_for(int out_w, int out_h, int method, int o[6]) {
    if (out_w <= 0 || out_h <= 0) { memset(o, 0, sizeof(int) * 6); return; }
    const char *e = getenv("CP77_DLSS_1TO1");
    const char *native = getenv("CP77_NATIVE_1080P");
    const char *fixed_pct = getenv("CP77_DLSS_PCT");
    const char *mp = getenv("CP77_DLSS_MAX_PCT");
    int pct_override = 0;
    unsigned custom_w = 0, custom_h = 0;
    if (fixed_pct && *fixed_pct) {
        int pct = atoi(fixed_pct);
        if (pct >= 34 && pct <= 100) pct_override = pct;
    } else if ((e && *e && strcmp(e, "0") != 0) || (native && !strcmp(native, "1"))) {
        pct_override = 100;
    } else if (!mp || !*mp) {
        uint32_t packed = cp77_dlss_saved_size();
        if (packed) {
            custom_w = packed >> 16;
            custom_h = packed & 0xffffu;
        } else {
            int saved = cp77_dlss_saved_pct();
            if (saved >= 34 && saved <= 100) pct_override = saved;
        }
    }
    int min_w = cp77_dlss_ceil_div(out_w, 3), min_h = cp77_dlss_ceil_div(out_h, 3);
    min_w = (min_w + 1) & ~1; min_h = (min_h + 1) & ~1;
    if (min_w > out_w) min_w = out_w;
    if (min_h > out_h) min_h = out_h;
    if (custom_w && custom_h) {
        int fw = ((int)custom_w + 1) & ~1;
        int fh = ((int)custom_h + 1) & ~1;
        if (fw < min_w) fw = min_w; else if (fw > out_w) fw = out_w;
        if (fh < min_h) fh = min_h; else if (fh > out_h) fh = out_h;
        for (int i = 0; i < 6; i++) o[i] = (i & 1) ? fh : fw;
        return;
    }
    if (pct_override >= 34 && pct_override <= 100) {
        int fw = pct_override >= 100 ? out_w : (int)((((out_w * (uint32_t)pct_override + 50u) / 100u) + 1u) & ~1u);
        int fh = pct_override >= 100 ? out_h : (int)((((out_h * (uint32_t)pct_override + 50u) / 100u) + 1u) & ~1u);
        if (fw < min_w) fw = min_w; else if (fw > out_w) fw = out_w;
        if (fh < min_h) fh = min_h; else if (fh > out_h) fh = out_h;
        for (int i = 0; i < 6; i++) o[i] = (i & 1) ? fh : fw;
        return;
    }
    double r = cp77_dlss_ratio(method);
    int opt_w = r >= 0.999 ? out_w : (((int)(out_w * r + 0.5) + 1) & ~1);
    int opt_h = r >= 0.999 ? out_h : (((int)(out_h * r + 0.5) + 1) & ~1);
    if (opt_w < min_w) opt_w = min_w; else if (opt_w > out_w) opt_w = out_w;
    if (opt_h < min_h) opt_h = min_h; else if (opt_h > out_h) opt_h = out_h;
    o[0] = opt_w; o[1] = opt_h;
    o[2] = min_w; o[3] = min_h;
    o[4] = out_w; o[5] = out_h;
    int pct = mp ? atoi(mp) : 50;
    if (pct > 0 && pct < 100) {
        int mw = (int)(((out_w * (uint32_t)pct + 99u) / 100u) & ~1u);
        int mh = (int)(((out_h * (uint32_t)pct + 99u) / 100u) & ~1u);
        if (mw < o[2]) mw = o[2];
        if (mh < o[3]) mh = o[3];
        if (mw > (int)out_w) mw = (int)out_w;
        if (mh > (int)out_h) mh = (int)out_h;
        o[4] = mw; o[5] = mh;
        if (o[0] > o[4]) o[0] = o[4];
        if (o[1] > o[5]) o[1] = o[5];
    }
}
static inline void cp77_dlss_optimal(int out_w, int out_h, int o[6]) {
    cp77_dlss_optimal_for(out_w, out_h, 0, o);
}

// 客方地址判定（DLSS 的出参 / 客体指针用）：客方地址空间在本机是 alias 0x7d5a800000 + 0x1000000000（64 GiB）以内，
// 宿主自己的结构在 0x7f…（> 2^41）。出参只写「4 字节对齐 + 落在客方空间」的指针。
static inline int cp77_guest_ptr(const void *p) {
    uintptr_t v = (uintptr_t)p;
    return v >= 0x10000 && v < 0x20000000000ull && !(v & 3);
}
static inline int cp77_host_ptr(const void *p) { return (uintptr_t)p >= 0x20000000000ull; }
