/* bsd:s / bsd:u, offline. ARK's SDK opens bsd:s from nnMain while bringing the network up.
   The client may register and start its monitor. Every socket call fails with ENETDOWN, so the
   game continues without a connection. Replies are {s32 ret, u32 errno}. */
#include "ipc.h"
#include <stdio.h>

enum { BSD_ENETDOWN = 50 };

static void bsd_result(IpcResponse *rs, int32_t ret, uint32_t err) {
    IPC_OUT(rs, ret);
    IPC_OUT(rs, err);
}

static void bsd_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: { uint64_t pid = 0; IPC_OUT(rs, pid); return; }   /* RegisterClient */
    case 1: return;                                           /* StartMonitoring */
    default: {
        static unsigned seen;
        if (seen < 12) { seen++; fprintf(stderr, "[ark] %s command %u refused: offline\n", s->name, rq->cmd); }
        bsd_result(rs, -1, BSD_ENETDOWN);
        return;
    }
    }
}

__attribute__((constructor)) static void register_bsd(void) {
    runtime_ipc_register("bsd:s", bsd_handler, NULL, NULL);
    runtime_ipc_register("bsd:u", bsd_handler, NULL, NULL);
}
