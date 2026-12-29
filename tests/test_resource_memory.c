/* games/totk/runtime/resource_memory.h: prints the bytes added and the Switch 1 / NS2 instructions, for the environment it runs in. */
#include "resource_memory.h"
int main(void) {
    uint64_t extra = resource_memory_extra();
    printf("%llu %08x %08x\n", (unsigned long long)(extra >> 20), resource_memory_instruction(extra),
           resource_memory_instruction_for(RESOURCE_MEMORY_ORIGINAL_TK2, extra));
    return 0;
}
