/* 重现 Dave 的绑定 0x3、随后解绑 0x3c，并覆盖独立计算阶段。 */
#include <assert.h>
#include <stdio.h>
#include "../third_party/d2r_gfx/gfx/nvn/nvn_program_bindings.h"

int main(void) {
    int graphics = 0, compute = 0, vertex = 0, fragment = 0;
    nvn_program_bindings s = {0};
    nvn_program_bind(&s, &graphics, 3);
    nvn_program_bind(&s, NULL, 0x3c);
    assert(s.stage[0] == &graphics && s.stage[1] == &graphics);
    for (int i = 2; i < 6; ++i) assert(s.stage[i] == NULL);
    nvn_program_bind(&s, &compute, 0x20);
    assert(s.stage[5] == &compute && s.stage[0] == &graphics);
    nvn_program_bind(&s, &vertex, 1);
    assert(s.stage[0] == &vertex && s.stage[1] == &graphics && s.stage[5] == &compute);
    nvn_program_bind(&s, &fragment, 2);
    assert(s.stage[0] == &vertex && s.stage[1] == &fragment);
    nvn_program_bindings predicted = s;
    nvn_program_bind(&predicted, NULL, 0x20);
    assert(predicted.stage[5] == NULL && s.stage[5] == &compute);
    assert(predicted.stage[0] == &vertex && predicted.stage[1] == &fragment);
    nvn_program_bind(&s, NULL, 1);
    assert(s.stage[0] == NULL && s.stage[1] == &fragment && s.stage[5] == &compute);
    nvn_program_bind(&s, &graphics, 0);
    for (int i = 0; i < 5; ++i) assert(s.stage[i] == &graphics);
    assert(s.stage[5] == &compute);
    nvn_program_bind(&s, NULL, 0x80);
    assert(s.stage[0] == &graphics && s.stage[5] == &compute);
    nvn_program_bind(&s, NULL, 0x3f);
    for (int i = 0; i < 6; ++i) assert(s.stage[i] == NULL);
    puts("阶段绑定测试通过：部分解绑、独立计算、状态快照和全量解绑");
    return 0;
}
