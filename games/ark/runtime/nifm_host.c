/* Offline nifm. ARK's SDK opens "nifm:u" through sm during nnMain, before any C++ nifm call.
   CreateRequest (command 0) returns a request whose state is Blocked, so the game treats the
   network as unavailable and continues. Any other command is logged and answered with a zero word. */
#include "ipc.h"
#include "runtime.h"
#include <stdio.h>

enum { RequestBlocked = 3 };

static void nifm_request(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)s;
    switch (rq->cmd) {
    case 0: { uint32_t state = RequestBlocked; IPC_OUT(rs, state); return; }   /* GetRequestState */
    case 1: rs->result = (122u << 9) | 1u; return;                              /* GetResult: unavailable */
    case 3: case 4: return;                                                     /* Cancel, Submit */
    default: {
        static unsigned seen;
        if (seen < 16) { seen++; fprintf(stderr, "[ark] nifm request command %u\n", rq->cmd); }
        uint32_t zero = 0; IPC_OUT(rs, zero); return;
    }
    }
}

static void nifm_general(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: case 2:   /* CreateRequest, CreateTemporaryRequest */
        rs->move[rs->nmove++] = runtime_ipc_new_session("nifm-request", nifm_request, NULL, NULL);
        return;
    default: {
        static unsigned seen;
        if (seen < 16) { seen++; fprintf(stderr, "[ark] nifm %s command %u (type %u, %u bytes)\n", s->name, rq->cmd, rq->type, rq->data_size); }
        /* Success with an empty body made the client use a null object (sdk+0x39ddb0). Report unavailable. */
        rs->result = (110u << 9) | 1u;
        return;
    }
    }
}

#if defined(GAME_ARK)
/* nn::fs::detail::IsEnabledAccessLog opens fsp-srv from inside the SDK, not through an import.
   Command 1 is SetCurrentProcess. Command 1005 is GetGlobalAccessLogMode: this host does not
   write a console access log, so the mode is 0 and the game skips the log. */
static void fsp_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)s;
    if (rq->cmd == 1) {
        if (!rq->has_pid) runtime_fail("fsp-srv SetCurrentProcess missing process ID");
        return;
    }
    if (rq->cmd == 1005) {
        uint32_t mode = 0;
        IPC_OUT(rs, mode);
        return;
    }
    ipc_unimplemented(s, rq);
}
#endif

__attribute__((constructor)) static void register_nifm(void) {
    runtime_ipc_register("nifm:u", nifm_general, NULL, NULL);
    runtime_ipc_register("nifm:a", nifm_general, NULL, NULL);
    runtime_ipc_register("nifm:s", nifm_general, NULL, NULL);
#if defined(GAME_ARK)
    runtime_ipc_register("fsp-srv", fsp_handler, NULL, NULL);
#endif
}
