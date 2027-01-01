/* Other games, older TOTK versions, and iOS never get auto-attach or consume input. */
#include "../games/totk/runtime/auto_attach.c"
#include <assert.h>
int main(void){
    Module m={0};runtime_auto_attach_install(&m,0);runtime_auto_attach_choose(1);
    assert(!runtime_auto_attach_available() && !runtime_auto_attach_choice() && !runtime_auto_attach_locked());
    assert(runtime_auto_attach_input(UINT64_MAX)==UINT64_MAX);puts("PASS: unsupported build is inert");
}
