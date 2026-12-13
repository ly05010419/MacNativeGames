/* macOS 窗口没有 Switch 触摸屏或调试手柄。
 * 为 Dave 实际导入的 1..16 触点模板提供正确大小的空状态；
 * 常规手柄仍由 input.c 驱动，不把这些接口伪装成已连接设备。
 */
#include "runtime.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static _Atomic uint64_t sampling;
static void empty_state(void *out, size_t size) {
    if (!out) runtime_fail("HID 状态输出指针为空");
    memset(out, 0, size);
    uint64_t sequence = atomic_fetch_add_explicit(&sampling, 1, memory_order_relaxed) + 1;
    memcpy(out, &sequence, sizeof sequence);
}
static void debug_initialize(void) {}
static void debug_state(void *out) { empty_state(out, 32); }
static int debug_states(void *out, int max) {
    if (max <= 0) return 0;
    debug_state(out); return 1;
}

/* TouchScreenState<N>：8 字节采样号、4 字节数量、4 字节保留区，随后每触点 40 字节。 */
#define TOUCH(N) \
    static void touch_##N(void *out) { empty_state(out, 16 + 40 * (N)); } \
    static int touches_##N(void *out, int max) { if (max <= 0) return 0; touch_##N(out); return 1; }
TOUCH(1) TOUCH(2) TOUCH(3) TOUCH(4) TOUCH(5) TOUCH(6) TOUCH(7) TOUCH(8)
TOUCH(9) TOUCH(10) TOUCH(11) TOUCH(12) TOUCH(13) TOUCH(14) TOUCH(15) TOUCH(16)
#undef TOUCH

void *runtime_dave_hid_override(const char *name) {
    static const struct { const char *name; void *fn; } entries[] = {
        {"_ZN2nn3hid18InitializeDebugPadEv", debug_initialize},
        {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE", debug_state},
        {"_ZN2nn3hid17GetDebugPadStatesEPNS0_13DebugPadStateEi", debug_states},
#define TOUCH(N) \
        {"_ZN2nn3hid19GetTouchScreenStateILm" #N "EEEvPNS0_16TouchScreenStateIXT_EEE", touch_##N}, \
        {"_ZN2nn3hid20GetTouchScreenStatesILm" #N "EEEiPNS0_16TouchScreenStateIXT_EEEi", touches_##N},
        TOUCH(1) TOUCH(2) TOUCH(3) TOUCH(4) TOUCH(5) TOUCH(6) TOUCH(7) TOUCH(8)
        TOUCH(9) TOUCH(10) TOUCH(11) TOUCH(12) TOUCH(13) TOUCH(14) TOUCH(15) TOUCH(16)
#undef TOUCH
    };
    for (size_t i = 0; i < sizeof entries / sizeof *entries; ++i)
        if (!strcmp(name, entries[i].name)) return entries[i].fn;
    return NULL;
}
