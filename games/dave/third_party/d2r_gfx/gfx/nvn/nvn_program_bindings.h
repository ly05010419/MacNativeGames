/* NVN BindProgram 只修改掩码指定的阶段；计算与图形状态独立。
 * 0 掩码保留现有宿主探针的兼容约定：等同全部图形阶段。
 * 纯 C 状态操作可脱离 Metal 验证，实际回放和预测扫描共用此规则。
 */
#pragma once

typedef struct {
    const void *stage[6];
    unsigned touched;
} nvn_program_bindings;

static inline unsigned nvn_program_mask(unsigned mask) {
    return mask ? mask & 0x3fu : 0x1fu;
}

static inline void nvn_program_bind(nvn_program_bindings *state, const void *program, unsigned mask) {
    mask = nvn_program_mask(mask);
    for (unsigned i = 0; i < 6; ++i) if (mask & (1u << i)) state->stage[i] = program;
    state->touched |= mask;
}
