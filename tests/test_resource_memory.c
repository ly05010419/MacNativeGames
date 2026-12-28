/* games/totk/runtime/resource_memory.h: prints the bytes added and the instruction, for the environment it runs in. */
#include "resource_memory.h"
int main(void) {
    uint64_t extra = resource_memory_extra();
    printf("%llu %08x\n", (unsigned long long)(extra >> 20), resource_memory_instruction(extra));
    return 0;
}
