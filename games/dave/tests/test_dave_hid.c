/* 验证所有触点模板只写规定大小，并将设备报告为空闲/未连接。 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *runtime_dave_hid_override(const char *name);
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "%s\n", message); abort(); }

static void check_state(const unsigned char *b, size_t size) {
    uint64_t sample; memcpy(&sample, b + 8, 8); assert(sample > 0);
    for (size_t i = 0; i < 8; ++i) assert(b[i] == 0xa5);
    for (size_t i = 16; i < size + 8; ++i) assert(b[i] == 0);
    for (size_t i = size + 8; i < 704; ++i) assert(b[i] == 0xa5);
}

int main(void) {
    unsigned char b[704]; char name[160]; unsigned checks = 0;
    for (int n = 1; n <= 16; ++n) {
        snprintf(name, sizeof name, "_ZN2nn3hid19GetTouchScreenStateILm%dEEEvPNS0_16TouchScreenStateIXT_EEE", n);
        void (*single)(void *) = runtime_dave_hid_override(name); assert(single);
        memset(b, 0xa5, sizeof b); single(b + 8); check_state(b, 16 + 40 * (size_t)n); ++checks;
        snprintf(name, sizeof name, "_ZN2nn3hid20GetTouchScreenStatesILm%dEEEiPNS0_16TouchScreenStateIXT_EEEi", n);
        int (*many)(void *, int) = runtime_dave_hid_override(name); assert(many);
        memset(b, 0xa5, sizeof b); assert(many(b + 8, 8) == 1); check_state(b, 16 + 40 * (size_t)n); ++checks;
        memset(b, 0xa5, sizeof b); assert(many(b + 8, 0) == 0 && many(NULL, -1) == 0);
        for (size_t i = 0; i < sizeof b; ++i) assert(b[i] == 0xa5);
        ++checks;
    }
    void (*debug)(void *) = runtime_dave_hid_override("_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE");
    assert(debug); memset(b, 0xa5, sizeof b); debug(b + 8); check_state(b, 32); ++checks;
    assert(!runtime_dave_hid_override("_ZN2nn3hid19GetTouchScreenStateILm17EEEvPNS0_16TouchScreenStateIXT_EEE")); ++checks;
    printf("HID ABI 验证通过：%u 项检查\n", checks);
    return 0;
}
