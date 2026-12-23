/* hwopus IPC service. Cyberpunk's Switch 2 SDK opens it from
   nn::codec::opus::hw::server::GetHardwareOpusDecoderManagerByHipc (sdk+0x2d0edc,
   ConnectToHipcService) while sizing a hardware audio codec. The decoder is libopus.
   Commands follow the public IHardwareOpusDecoderManager / IHardwareOpusDecoder:
   manager 0 opens a decoder, manager 1 returns a work-buffer size, decoder 0 decodes.
   Opus frames carry Nintendo's 8-byte big-endian header (payload size, final range). */
#include "runtime.h"
#include "ipc.h"
#include <opus.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>

typedef struct { OpusDecoder *dec; int rate; int channels; } HwOpus;

static void decoder_close(void *state) {
    HwOpus *d = state;
    if (!d) return;
    if (d->dec) opus_decoder_destroy(d->dec);
    free(d);
}
static void *manager_open(void) { return calloc(1, 8); }
static void manager_close(void *state) { free(state); }

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static void decoder_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    HwOpus *d = s->state;
    if (!d || !d->dec) ipc_unimplemented(s, rq);
    if (rq->cmd != 0) ipc_unimplemented(s, rq);
    if (!rq->na || !rq->a[0].size || !rq->nc || !rq->c[0].size) ipc_unimplemented(s, rq);
    const uint8_t *in = ipc_guest(rq->a[0].addr, rq->a[0].size);
    int16_t *out = ipc_guest(rq->c[0].addr, rq->c[0].size);
    if (!in || !out) ipc_unimplemented(s, rq);
    if (rq->a[0].size < 8) ipc_unimplemented(s, rq);
    uint32_t n = be32(in), range = be32(in + 4);
    if (n > rq->a[0].size - 8) ipc_unimplemented(s, rq);
    size_t capacity = rq->c[0].size / (sizeof(int16_t) * (size_t)d->channels);
    int got = opus_decode(d->dec, in + 8, (opus_int32)n, out, (int)(capacity > INT_MAX ? INT_MAX : capacity), 0);
    if (got < 0) { fprintf(stderr, "[cp77] hwopus: opus_decode: %s\n", opus_strerror(got)); ipc_unimplemented(s, rq); }
    opus_uint32 final = 0; opus_decoder_ctl(d->dec, OPUS_GET_FINAL_RANGE(&final));
    if (n && range && final != range) fprintf(stderr, "[cp77] hwopus: final range %#x != stream %#x\n", final, range);
    uint32_t consumed = 8 + n;
    IPC_OUT(rs, consumed);
    uint32_t samples = (uint32_t)got;
    IPC_OUT(rs, samples);
}

/* Command 100's reply is read as one word at the domain payload +0x20. With no
   data bytes, the domain object id that dispatch assigns to a moved session sits
   exactly there. Returning the manager's own id (1) made the client close the
   manager when it finished with the session. */
typedef struct { uint32_t event_w; } HwClient;
static void client_close(void *state);

static void client_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    HwClient *c = s->state;
    switch (rq->cmd) {
    case 0: {
        /* vtable+0x20 (sdk+0x2d3064): command 0, one 0x120-byte X buffer in, one
           u32 out. WorkBufferSizeCalculator::GetInstanceSize stores it, aligns it
           to 64 and multiplies by the manager's third argument (128 on the first
           call, sample rate 48000). A larger value only grows the allocation. */
        uint64_t tag = 0;
        if (rq->nx && rq->x[0].size >= 8) {
            const void *p = ipc_guest(rq->x[0].addr, 8);
            if (p) memcpy(&tag, p, 8);
        }
        uint32_t size = 0x10000;
        fprintf(stderr, "[cp77] hwopus client instance size tag=%llu bytes=%llu -> %#x\n",
                (unsigned long long)tag, (unsigned long long)(rq->nx ? rq->x[0].size : 0), size);
        IPC_OUT(rs, size);
        return;
    }
    case 10: {
        /* vtable+0x30, HardwareAudioCodecManager::Initialize. 128 bytes of
           parameters in, then a u32 (stored at the manager +0x490), a second
           u32 that is a child object id (0 keeps that empty) and a readable
           event handle. The manager attaches the handle to the SystemEvent
           the game passed in. */
        if (!c) runtime_fail("hwopus client state");
        if (!c->event_w) c->event_w = runtime_event_new();
        /* One data word, then the moved session's object id. The client reads
           that id from the domain reply +0x24 and stores the proxy at the
           manager +0x48. A zero there is what InitializeInstance dereferences. */
        uint32_t zero = 0;
        IPC_OUT(rs, zero);
        uint32_t hr = runtime_event_readable(c->event_w);
        rs->copy[rs->ncopy++] = hr;
        HwClient *child = calloc(1, sizeof *child);
        if (!child) runtime_fail("hwopus manager session allocation");
        child->event_w = c->event_w;
        rs->move[rs->nmove++] = runtime_ipc_new_session("hwopus:mgr", client_handler, child, client_close);
        fprintf(stderr, "[cp77] hwopus client command 10 (%u bytes) readable event %#x\n", rq->data_size, hr);
        return;
    }
    case 1: {
        uint32_t arg = rq->data_size >= 4 ? IPC_ARG(rq, uint32_t, 0) : 0;
        uint32_t size = 0x10000;
        fprintf(stderr, "[cp77] hwopus client work size arg=%u -> %#x\n", arg, size);
        IPC_OUT(rs, size);
        return;
    }
    default: ipc_unimplemented(s, rq);
    }
}
static void client_close(void *state) { free(state); }

static void manager_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)s;
    switch (rq->cmd) {
    case 0: {
        uint32_t rate = IPC_ARG(rq, uint32_t, 0), channels = IPC_ARG(rq, uint32_t, 4);
        HwOpus *d = calloc(1, sizeof *d);
        if (!d) runtime_fail("hwopus session allocation");
        d->rate = (int)rate; d->channels = (int)channels;
        int err;
        d->dec = opus_decoder_create((opus_int32)rate, (int)channels, &err);
        if (!d->dec) { fprintf(stderr, "[cp77] hwopus: opus_decoder_create %u/%u: %s\n", rate, channels, opus_strerror(err)); free(d); runtime_fail("hwopus decoder create"); }
        opus_decoder_ctl(d->dec, OPUS_SET_GAIN(0));
        rs->move[rs->nmove++] = runtime_ipc_new_session("hwopus:decoder", decoder_handler, d, decoder_close);
        fprintf(stderr, "[cp77] hwopus decoder %u Hz x%u\n", rate, channels);
        return;
    }
    case 1: {
        /* The Switch 2 hardware-audio-codec client sends one word (sdk+0x2d8100).
           The older manager sends sample rate and channel count. */
        uint32_t size;
        if (rq->data_size >= 8) {
            uint32_t channels = IPC_ARG(rq, uint32_t, 4);
            size = (uint32_t)(opus_decoder_get_size((int)channels) + 0x1000);
        } else {
            uint32_t arg = rq->data_size >= 4 ? IPC_ARG(rq, uint32_t, 0) : 0;
            size = 0x10000;
            fprintf(stderr, "[cp77] hwopus work size arg=%u -> %#x\n", arg, size);
        }
        IPC_OUT(rs, size);
        return;
    }
    /* Command 100 (sdk+0x2d154c) asks for an IClientSession and reads the word at
       the domain reply +0x20 as its object id. */
    case 100: {
        void *st = calloc(1, sizeof(HwClient));
        if (!st) runtime_fail("hwopus client allocation");
        rs->move[rs->nmove++] = runtime_ipc_new_session("hwopus:client", client_handler, st, client_close);
        fprintf(stderr, "[cp77] hwopus command 100 -> new client session\n");
        return;
    }
    default: ipc_unimplemented(s, rq);
    }
}

__attribute__((constructor)) static void register_hwopus(void) {
    runtime_ipc_register("hwopus", manager_handler, manager_open, manager_close);
}
