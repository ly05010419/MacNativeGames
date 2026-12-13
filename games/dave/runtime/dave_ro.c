/* Dave v1.0.0.209 的静态模块装载路径。
 * 本体 RomFS 不包含 NRO/NRR；三个 NSO 已由宿主装载。
 * 原 nn::ro::Initialize 会写入 Switch rtld 提供的函数指针，不能在
 * 不存在该 rtld 的宿主直接执行。这里只实现静态场景的初始化；
 * 动态装载、注册和符号查询若真正被游戏调用，必须明确失败，不能伪造成功。
 */
#include "runtime.h"
#include <stdio.h>
#include <string.h>

static void ro_initialize(void) {
    fprintf(stderr, "[dave-ro] 静态模块已装载；动态 NRO 装载尚不支持\n");
}

static _Noreturn void ro_dynamic_unsupported(void) {
    runtime_fail("Dave 请求了尚未实现的 nn::ro 动态模块操作");
}

void *runtime_dave_ro_override(const char *name) {
    if (!strcmp(name, "_ZN2nn2ro10InitializeEv")) return ro_initialize;
    static const char *const dynamic_calls[] = {
        "_ZN2nn2ro10LoadModuleEPNS0_6ModuleEPKvPvmi",
        "_ZN2nn2ro12UnloadModuleEPNS0_6ModuleE",
        "_ZN2nn2ro13GetBufferSizeEPmPKv",
        "_ZN2nn2ro18LookupModuleSymbolEPmPKNS0_6ModuleEPKc",
        "_ZN2nn2ro18RegisterModuleInfoEPNS0_16RegistrationInfoEPKv",
        "_ZN2nn2ro20UnregisterModuleInfoEPNS0_16RegistrationInfoE",
        "_ZN2nn2ro12LookupSymbolEPmPKc",
    };
    for (size_t i = 0; i < sizeof dynamic_calls / sizeof *dynamic_calls; ++i)
        if (!strcmp(name, dynamic_calls[i])) return ro_dynamic_unsupported;
    return NULL;
}
