#if defined(GAME_ORI)
/* csrng (spl::IRandomInterface): the system's cryptographic random numbers, from macOS's. Newer SDKs open it in their
   constructors (seen with Paper Mario: The Thousand-Year Door through scripts/try_game.py). */
#else
#if defined(GAME_TMNT)
/* csrng (spl::IRandomInterface): the system's cryptographic random numbers, from macOS's. Newer SDKs open it in their
   constructors (seen with Paper Mario: The Thousand-Year Door through scripts/try_game.py). */
#else
/* csrng IPC service: the SDK asks the CSPRNG for random bytes (command 0, GetRandomBytes into an X buffer).
   Served with arc4random_buf. Unknown commands dump and stop loudly. */
#include "runtime.h"
#endif
#endif
#include "ipc.h"
#if defined(GAME_ORI)
#include <stdio.h>
#else
#if defined(GAME_TMNT)
#include <stdio.h>
#endif
#endif
#include <stdlib.h>
#if defined(GAME_ORI)
#else
#if defined(GAME_TMNT)
#else
#include <stdio.h>
#endif
#endif

#if defined(GAME_ORI)
static void csrng(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
#else
#if defined(GAME_TMNT)
static void csrng(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
#else
static void *csrng_open(void) { return calloc(1, 8); }
static void csrng_close(void *state) { free(state); }

static void csrng_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)s;
    {static unsigned n; if (n++ < 6) { uint32_t d0 = rq->data_size >= 4 ? *(const uint32_t *)ipc_arg(rq, 0, 4) : 0;
        fprintf(stderr, "[totk-ipc] csrng cmd %u type %u data %u nx %u x0.size=%#llx raw=%#x\n",
        rq->cmd, rq->type, rq->data_size, rq->nx, (unsigned long long)rq->x[0].size, d0); }}
#endif
#endif
    switch (rq->cmd) {
#if defined(GAME_ORI)
    case 0: {   /* GenerateRandomBytes(out buffer): a map-alias (B) buffer, or a pointer (C) one with auto-select */
        const IpcBuffer *b = rq->nb && rq->b[0].size ? &rq->b[0] : rq->nc && rq->c[0].size ? &rq->c[0] : NULL;
        if (!b) return;
        arc4random_buf(ipc_guest(b->addr, b->size), b->size);
        if (b == &rq->c[0]) rs->xout[rs->nxout++] = (IpcBuffer){b->addr, b->size, 0};   /* a pointer reply says what it wrote */
#else
#if defined(GAME_TMNT)
    case 0: {   /* GenerateRandomBytes(out buffer): a map-alias (B) buffer, or a pointer (C) one with auto-select */
        const IpcBuffer *b = rq->nb && rq->b[0].size ? &rq->b[0] : rq->nc && rq->c[0].size ? &rq->c[0] : NULL;
        if (!b) ipc_unimplemented(s, rq);
        arc4random_buf(ipc_guest(b->addr, b->size), b->size);
        if (b == &rq->c[0]) rs->xout[rs->nxout++] = (IpcBuffer){b->addr, b->size, 0};   /* a pointer reply says what it wrote */
#else
    case 0: {  /* GetRandomBytes: TIPC carries a u32 byte count in-raw; CMIF uses the X buffer sizes */
        uint64_t want = rq->x[0].size;
        if (rq->type == 6 && rq->data_size >= 4) want = *(const uint32_t *)ipc_arg(rq, 0, 4);
        if (want > 0x10000) ipc_unimplemented(s, rq);
        if (!want) { uint32_t zero = 0; ipc_out(rs, &zero, 4); return; }   /* zero-length probe: answer OK */
        if (rq->type == 6) {  /* TIPC: the random bytes ride back in the raw response data */
            uint8_t tmp[0x1000];
            if (want > sizeof tmp) ipc_unimplemented(s, rq);
            arc4random_buf(tmp, want);
            ipc_out(rs, tmp, (uint32_t)want);
            return;
        }
        if (!rq->nx) ipc_unimplemented(s, rq);
        uint8_t *dst = ipc_guest(rq->x[0].addr, rq->x[0].size);
        if (!dst) ipc_unimplemented(s, rq);
        arc4random_buf(dst, want);
        rs->xout[rs->nxout++] = (IpcBuffer){rq->x[0].addr, (uint32_t)want, rq->x[0].index};
#endif
#endif
        return;
    }
    default: ipc_unimplemented(s, rq);
    }
}

#if defined(GAME_ORI)
__attribute__((constructor)) static void register_csrng(void) { runtime_ipc_register("csrng", csrng, NULL, NULL); }
#else
#if defined(GAME_TMNT)
__attribute__((constructor)) static void register_csrng(void) { runtime_ipc_register("csrng", csrng, NULL, NULL); }
#else
__attribute__((constructor)) static void register_csrng(void) {
    runtime_ipc_register("csrng", csrng_handler, csrng_open, csrng_close);
}
#endif
#endif
