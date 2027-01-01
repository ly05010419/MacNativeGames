/* In-process Horizon IPC server. Message framing follows the public HIPC/CMIF/TIPC description
   (libnx sf/hipc.h, cmif.h, tipc.h; ISC licence). The SDK client code runs unchanged: requests are
   read from the calling thread's TLS message buffer and answered in place. Unknown services and
   commands stop the runtime with their name and id instead of returning a fake success. */
#include "runtime.h"
#include "ipc.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CMIF_IN_MAGIC 0x49434653u   /* "SFCI" */
#define CMIF_OUT_MAGIC 0x4f434653u  /* "SFCO" */
#define MSG_BYTES 0x100
#define POINTER_BUFFER_SIZE 0x8000

enum { T_CLOSE = 2, T_REQUEST = 4, T_CONTROL = 5, T_REQUEST_CTX = 6, T_CONTROL_CTX = 7, T_TIPC_BASE = 16, T_TIPC_CLOSE = 15 };

typedef struct { const char *name; IpcHandler handler; IpcOpen open; void (*close)(void *); } Service;
static Service services[32];
static unsigned nservices;
static __thread uint64_t trace_fp, trace_lr;   /* guest frame of the current request, for failure reports */
static pthread_mutex_t registry = PTHREAD_MUTEX_INITIALIZER;

void runtime_ipc_register(const char *name, IpcHandler handler, IpcOpen open, void (*close)(void *)) {
    pthread_mutex_lock(&registry);
    if (nservices == sizeof services / sizeof *services) runtime_fail("IPC service registry full");
    services[nservices++] = (Service){name, handler, open, close};
    pthread_mutex_unlock(&registry);
}

static IpcSession *session_new(const char *name, IpcHandler handler, void *state, void (*close)(void *)) {
    IpcSession *s = calloc(1, sizeof *s);
    if (!s) runtime_fail("IPC session allocation");
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
    *s = (IpcSession){name, handler, state, close};
#else
    *s = (IpcSession){name, handler, state, close, NULL};
#endif
    return s;
}
uint32_t runtime_ipc_new_session(const char *name, IpcHandler handler, void *state, void (*close)(void *)) {
    return runtime_handle_new(1, session_new(name, handler, state, close));
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_ORI)
/* ---------- CMIF domains (from games/by3; Ori and the Blind Forest converts its bsd:u session) ----------
   A domain multiplexes objects over one session (libnx cmif.h): object ids address them, objects made by a request
   come back as ids instead of handles, and the client closes an object with a domain close request. Object 1 is the
   session that was converted; each object is an IpcSession of its own, whose close runs when the object is closed. */
#define DOMAIN_OBJECTS 256
typedef struct IpcDomain { pthread_mutex_t lock; unsigned sessions; IpcSession *objects[DOMAIN_OBJECTS]; } IpcDomain;   /* sessions: the domain session and its clones */
static uint32_t domain_add(IpcDomain *d, IpcSession *o) {
    pthread_mutex_lock(&d->lock);
    for (uint32_t id = 1; id < DOMAIN_OBJECTS; id++) if (!d->objects[id]) { d->objects[id] = o; pthread_mutex_unlock(&d->lock); return id; }
    runtime_fail("IPC domain full");
}
static IpcSession *domain_get(IpcDomain *d, uint32_t id) {
    pthread_mutex_lock(&d->lock); IpcSession *o = id < DOMAIN_OBJECTS ? d->objects[id] : NULL; pthread_mutex_unlock(&d->lock);
    if (!o) { fprintf(stderr, "[totk-ipc] domain object %u does not exist\n", id); runtime_fail("IPC domain object"); }
    return o;
}
static void domain_close(IpcDomain *d, uint32_t id) {
    IpcSession *o = domain_get(d, id);
    pthread_mutex_lock(&d->lock); d->objects[id] = NULL; pthread_mutex_unlock(&d->lock);
    runtime_ipc_session_closed(o);
}
#else
/* ---------- CMIF domains ----------
   A domain multiplexes objects over one session (libnx cmif.h): object ids address them, objects made by a request
   come back as ids instead of handles, and the client closes an object with a domain close request. Object 1 is the
   session that was converted; each object is an IpcSession of its own, whose close runs when the object is closed. */
#define DOMAIN_OBJECTS 256
typedef struct IpcDomain { pthread_mutex_t lock; unsigned sessions; IpcSession *objects[DOMAIN_OBJECTS]; } IpcDomain;   /* sessions: the domain session and its clones */
static uint32_t domain_add(IpcDomain *d, IpcSession *o) {
    pthread_mutex_lock(&d->lock);
    for (uint32_t id = 1; id < DOMAIN_OBJECTS; id++) if (!d->objects[id]) { d->objects[id] = o; pthread_mutex_unlock(&d->lock); return id; }
    runtime_fail("IPC domain full");
}
static IpcSession *domain_get(IpcDomain *d, uint32_t id) {
    pthread_mutex_lock(&d->lock); IpcSession *o = id < DOMAIN_OBJECTS ? d->objects[id] : NULL; pthread_mutex_unlock(&d->lock);
#if defined(GAME_PSV)
    if (!o) { fprintf(stderr, "[psv-ipc] domain object %u does not exist\n", id); runtime_fail("IPC domain object"); }
#else
    if (!o) { fprintf(stderr, "[totk-ipc] domain object %u does not exist\n", id); runtime_fail("IPC domain object"); }
#endif
    return o;
}
static void domain_close(IpcDomain *d, uint32_t id) {
    IpcSession *o = domain_get(d, id);
    pthread_mutex_lock(&d->lock); d->objects[id] = NULL; pthread_mutex_unlock(&d->lock);
    runtime_ipc_session_closed(o);
}
#endif
void runtime_ipc_session_closed(void *p) {
    IpcSession *s = p;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#else
    if (s->domain) {
        pthread_mutex_lock(&s->domain->lock); unsigned left = --s->domain->sessions; pthread_mutex_unlock(&s->domain->lock);
        if (!left) {   /* the last session to the domain: close its objects */
            for (uint32_t id = 1; id < DOMAIN_OBJECTS; id++) if (s->domain->objects[id]) runtime_ipc_session_closed(s->domain->objects[id]);
            pthread_mutex_destroy(&s->domain->lock); free(s->domain);
        }
    }
#endif
    if (s->close) s->close(s->state);
    free(s);
}
void runtime_ipc_tmem_closed(void *p) { free(p); }

void *ipc_guest(uint64_t addr, uint64_t size) {
    if (!addr && size) runtime_fail("IPC null buffer");
    if (addr + size < addr) runtime_fail("IPC buffer overflow");
    return (void *)(uintptr_t)addr;
}
const void *ipc_arg(const IpcRequest *rq, uint32_t off, uint32_t n) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    if (off + n > rq->data_size) { fprintf(stderr, "[totk-ipc] cmd %u argument %u+%u beyond %u bytes\n", rq->cmd, off, n, rq->data_size); runtime_fail("IPC argument out of range"); }
#else
#if defined(GAME_PSV)
    if (off + n > rq->data_size) { fprintf(stderr, "[psv-ipc] cmd %u argument %u+%u beyond %u bytes\n", rq->cmd, off, n, rq->data_size); runtime_fail("IPC argument out of range"); }
#else
    if (off + n > rq->data_size) { fprintf(stderr, "[totk-ipc] cmd %u argument %u+%u beyond %u bytes\n", rq->cmd, off, n, rq->data_size); runtime_fail("IPC argument out of range"); }
#endif
#endif
    return rq->data + off;
}
void ipc_out(IpcResponse *rs, const void *p, uint32_t n) {
    if (rs->data_size + n > sizeof rs->data) runtime_fail("IPC response too large");
    memcpy(rs->data + rs->data_size, p, n); rs->data_size += n;
}
_Noreturn void ipc_unimplemented(const IpcSession *s, const IpcRequest *rq) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    fprintf(stderr, "[totk-ipc] %s: command %u not implemented (type %u, data %u bytes, x%u a%u b%u w%u c%u)\n",
#else
#if defined(GAME_PSV)
    fprintf(stderr, "[psv-ipc] %s: command %u not implemented (type %u, data %u bytes, x%u a%u b%u w%u c%u)\n",
#else
    fprintf(stderr, "[totk-ipc] %s: command %u not implemented (type %u, data %u bytes, x%u a%u b%u w%u c%u)\n",
#endif
#endif
            s->name, rq->cmd, rq->type, rq->data_size, rq->nx, rq->na, rq->nb, rq->nw, rq->nc);
    runtime_trace_guest(trace_fp, trace_lr);
    runtime_fail("IPC command not implemented");
}

/* ---------- HIPC framing ---------- */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
static uint64_t static_addr(const uint32_t *d) { return d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36); }
static uint64_t buffer_addr(const uint32_t *d) { return d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36); }
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
uint64_t runtime_ipc_address(uint64_t a);
static uint64_t static_addr(const uint32_t *d) { return runtime_ipc_address(d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36)); }
static uint64_t buffer_addr(const uint32_t *d) { return runtime_ipc_address(d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36)); }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
uint64_t runtime_ipc_address(uint64_t a);   /* services.c: a 39-bit address in the alias mirror window gets bit 39 back */
static uint64_t static_addr(const uint32_t *d) { return runtime_ipc_address(d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36)); }
static uint64_t buffer_addr(const uint32_t *d) { return runtime_ipc_address(d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36)); }
#else
#if defined(GAME_JAMBOREE)
uint64_t runtime_ipc_address(uint64_t a);   /* services.c: a 39-bit address in the alias mirror window gets bit 39 back */
static uint64_t static_addr(const uint32_t *d) { return runtime_ipc_address(d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36)); }
static uint64_t buffer_addr(const uint32_t *d) { return runtime_ipc_address(d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36)); }
#else
static uint64_t static_addr(const uint32_t *d) { return d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36); }
static uint64_t buffer_addr(const uint32_t *d) { return d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36); }
#endif
#endif
#endif
static uint64_t buffer_size(const uint32_t *d) { return d[0] | ((uint64_t)((d[2] >> 24) & 0xf) << 32); }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_XCX)

/* Public libnx HIPC layout: static addresses have 42 bits, mapped buffers 58.
   Verify the exact decoders used by parse() with addresses from our real VA. */
void runtime_ipc_address_probe(uint64_t a){
 if(a>>42)runtime_fail("IPC probe address exceeds narrowest HIPC descriptor");
 uint32_t x[]={((uint32_t)(a>>36)&0x3f)<<6|((uint32_t)(a>>32)&15)<<12,(uint32_t)a};
 uint32_t b[]={0x1234,(uint32_t)a,((uint32_t)(a>>32)&15)<<28|((uint32_t)(a>>36)&0x3fffff)<<2};
 uint32_t c[]={ (uint32_t)a,(uint32_t)(a>>32)&0xffff };
 if(static_addr(x)!=a||buffer_addr(b)!=a||buffer_size(b)!=0x1234||
    (c[0]|((uint64_t)(c[1]&0xffff)<<32))!=a)runtime_fail("HIPC address roundtrip");
}
#endif
#endif
#endif

static void parse(const uint32_t *m, IpcRequest *rq, const uint32_t **data_words, unsigned *ndata) {
    memset(rq, 0, sizeof *rq);
    rq->type = m[0] & 0xffff;
    rq->nx = (m[0] >> 16) & 0xf; rq->na = (m[0] >> 20) & 0xf; rq->nb = (m[0] >> 24) & 0xf; rq->nw = (m[0] >> 28) & 0xf;
    *ndata = m[1] & 0x3ff;
    unsigned recv_mode = (m[1] >> 10) & 0xf, special = m[1] >> 31;
    if (rq->nx > IPC_MAX_BUF || rq->na > IPC_MAX_BUF || rq->nb > IPC_MAX_BUF || rq->nw > IPC_MAX_BUF) runtime_fail("IPC too many buffers");
    const uint32_t *p = m + 2;
    if (special) {
        uint32_t h = *p++;
        rq->has_pid = h & 1; rq->ncopy = (h >> 1) & 0xf; rq->nmove = (h >> 5) & 0xf;
        if (rq->ncopy > 8 || rq->nmove > 8) runtime_fail("IPC too many handles");
        if (rq->has_pid) { memcpy(&rq->pid, p, 8); p += 2; }
        for (unsigned i = 0; i < rq->ncopy; i++) rq->copy[i] = *p++;
        for (unsigned i = 0; i < rq->nmove; i++) rq->move[i] = *p++;
    }
    for (unsigned i = 0; i < rq->nx; i++, p += 2) rq->x[i] = (IpcBuffer){static_addr(p), p[0] >> 16, p[0] & 0x3f};
    IpcBuffer *lists[3] = {rq->a, rq->b, rq->w}; unsigned counts[3] = {rq->na, rq->nb, rq->nw};
    for (unsigned k = 0; k < 3; k++) for (unsigned i = 0; i < counts[k]; i++, p += 3) lists[k][i] = (IpcBuffer){buffer_addr(p), buffer_size(p), i};
    *data_words = p;
    const uint32_t *recv = p + *ndata;
    rq->nc = recv_mode == 2 ? 1 : recv_mode > 2 ? recv_mode - 2 : 0;
    if (rq->nc > IPC_MAX_BUF) runtime_fail("IPC too many receive buffers");
    for (unsigned i = 0; i < rq->nc; i++, recv += 2) rq->c[i] = (IpcBuffer){recv[0] | ((uint64_t)(recv[1] & 0xffff) << 32), recv[1] >> 16, i};
    if ((const uint8_t *)recv - (const uint8_t *)m > MSG_BYTES) runtime_fail("IPC request exceeds message buffer");
}

#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
static void respond(uint32_t *m, int tipc, const IpcResponse *rs) {
#else
static void respond(uint32_t *m, int tipc, int domain, const IpcResponse *rs) {
#endif
    uint32_t out[MSG_BYTES / 4]; memset(out, 0, sizeof out);
    unsigned special = rs->ncopy || rs->nmove;
    uint32_t *p = out + 2;
    if (special) {
        *p++ = (rs->ncopy << 1) | (rs->nmove << 5);
        for (unsigned i = 0; i < rs->ncopy; i++) *p++ = rs->copy[i];
        for (unsigned i = 0; i < rs->nmove; i++) *p++ = rs->move[i];
    }
    for (unsigned i = 0; i < rs->nxout; i++, p += 2) {
        uint64_t a = rs->xout[i].addr;
        p[0] = (rs->xout[i].index & 0x3f) | (uint32_t)(((a >> 36) & 0x3f) << 6) | (uint32_t)(((a >> 32) & 0xf) << 12) | (uint32_t)(rs->xout[i].size << 16);
        p[1] = (uint32_t)a;
    }
    uint8_t *words = (uint8_t *)p, *payload;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
    unsigned header = tipc ? 4 : 16;
#else
    unsigned header = tipc ? 4 : domain ? 32 : 16;   /* a domain reply puts its own header before the CMIF one */
#endif
    if (tipc) payload = words;
    else payload = (uint8_t *)out + (((words - (uint8_t *)out) + 15) & ~15);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
    unsigned used = (unsigned)(payload - words) + header + rs->data_size;
#else
    unsigned used = (unsigned)(payload - words) + header + rs->data_size + 4 * rs->nobjects;
#endif
    unsigned nwords = tipc ? (used + 3) / 4 : (used + 16 + 3) / 4;   /* CMIF keeps alignment slack like libnx */
    if ((size_t)(words - (uint8_t *)out) + nwords * 4 > MSG_BYTES) runtime_fail("IPC response exceeds message buffer");
    if (tipc) memcpy(payload, &rs->result, 4);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
    else { uint32_t h[4] = {CMIF_OUT_MAGIC, 0, rs->result, 0}; memcpy(payload, h, 16); }
#else
    else {
        uint32_t h[4] = {CMIF_OUT_MAGIC, 0, rs->result, 0};
        if (domain) { uint32_t d[4] = {rs->nobjects, 0, 0, 0}; memcpy(payload, d, 16); }
        memcpy(payload + header - 16, h, 16);
    }
#endif
    memcpy(payload + header, rs->data, rs->data_size);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#else
    memcpy(payload + header + rs->data_size, rs->objects, 4 * rs->nobjects);   /* out object ids follow the data */
#endif
    out[0] = (rs->nxout & 0xf) << 16;
    out[1] = (nwords & 0x3ff) | (special ? 1u << 31 : 0);
    memcpy(m, out, MSG_BYTES);
}

/* ---------- Control requests (CMIF) ---------- */
static void control(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 3: { uint16_t n = POINTER_BUFFER_SIZE; IPC_OUT(rs, n); return; }   /* QueryPointerBufferSize */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#else
    case 0: {                                                                 /* ConvertCurrentObjectToDomain */
        if (s->domain) runtime_fail("IPC session is already a domain");
        IpcDomain *d = calloc(1, sizeof *d);
        if (!d) runtime_fail("IPC domain allocation");
        pthread_mutex_init(&d->lock, NULL);
        uint32_t id = domain_add(d, session_new(s->name, s->handler, s->state, s->close));
        s->close = NULL; s->domain = d; d->sessions = 1;                      /* object 1 owns the state now */
        IPC_OUT(rs, id); return;
    }
    case 1: {                                                                 /* CopyFromCurrentDomain(object id) */
        if (!s->domain) runtime_fail("IPC CopyFromCurrentDomain outside a domain");
        IpcSession *o = domain_get(s->domain, IPC_ARG(rq, uint32_t, 0));
        rs->move[rs->nmove++] = runtime_ipc_new_session(o->name, o->handler, o->state, NULL);
        return;
    }
#endif
    case 2: case 4:                                                           /* CloneCurrentObject(Ex) */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#else
        if (s->domain) {                                                      /* a clone reaches the same domain */
            IpcSession *c = session_new(s->name, s->handler, s->state, NULL);
            pthread_mutex_lock(&s->domain->lock); s->domain->sessions++; pthread_mutex_unlock(&s->domain->lock);
            c->domain = s->domain; rs->move[rs->nmove++] = runtime_handle_new(1, c);
            return;
        }
#endif
        rs->move[rs->nmove++] = runtime_ipc_new_session(s->name, s->handler, s->state, NULL);
        return;
    default:
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
        fprintf(stderr, "[totk-ipc] %s: control command %u (domains are not implemented)\n", s->name, rq->cmd);
#elif defined(GAME_ORI)
        fprintf(stderr, "[totk-ipc] %s: control command %u not implemented\n", s->name, rq->cmd);
#else
#if defined(GAME_PSV)
        fprintf(stderr, "[psv-ipc] %s: control command %u not implemented\n", s->name, rq->cmd);
#else
        fprintf(stderr, "[totk-ipc] %s: control command %u not implemented\n", s->name, rq->cmd);
#endif
#endif
        runtime_fail("IPC control command not implemented");
    }
}

#if defined(GAME_ORI)
/* The client thread blocks while the service works (another process on Horizon): its virtual core is free meanwhile. */
static void serve(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    int runtime_core_away(void); void runtime_core_back(int *away);
    int away = runtime_core_away(); s->handler(s, rq, rs); runtime_core_back(&away);
}
#endif
static void dispatch(IpcSession *s, uint32_t *m) {
    IpcRequest rq; const uint32_t *words; unsigned ndata;
    parse(m, &rq, &words, &ndata);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    if (getenv("TOTK_IPC_DUMP") && rq.na + rq.nb) { fprintf(stderr, "[totk-ipc] raw %s:", s->name); for (unsigned i = 0; i < 20; i++) fprintf(stderr, " %08x", m[i]); fputc('\n', stderr); }
#else
#if defined(GAME_PSV)
    if (getenv("PSV_IPC_DUMP") && rq.na + rq.nb) { fprintf(stderr, "[psv-ipc] raw %s:", s->name); for (unsigned i = 0; i < 20; i++) fprintf(stderr, " %08x", m[i]); fputc('\n', stderr); }
#else
    if (getenv("TOTK_IPC_DUMP") && rq.na + rq.nb) { fprintf(stderr, "[totk-ipc] raw %s:", s->name); for (unsigned i = 0; i < 20; i++) fprintf(stderr, " %08x", m[i]); fputc('\n', stderr); }
#endif
#endif
    IpcResponse rs; memset(&rs, 0, sizeof rs);
    if (rq.type == T_CLOSE || rq.type == T_TIPC_CLOSE) return;
    int tipc = rq.type >= T_TIPC_BASE;
    const uint8_t *bytes = (const uint8_t *)words, *end = bytes + ndata * 4;
    if (tipc) { rq.cmd = rq.type - T_TIPC_BASE; rq.data = bytes; rq.data_size = (uint32_t)(end - bytes); }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_ORI)
    else if (s->domain && (rq.type == T_REQUEST || rq.type == T_REQUEST_CTX)) {
        /* CmifDomainInHeader {u8 type, u8 input objects, u16 data size, u32 object id, u32 pad, u32 token}, then the CMIF
           request of that object. Type 1 sends a message, type 2 closes the object. */
        const uint8_t *payload = (const uint8_t *)m + (((bytes - (const uint8_t *)m) + 15) & ~15);
        uint8_t kind = payload[0], nin = payload[1]; uint16_t size; uint32_t id, h[4];
        memcpy(&size, payload + 2, 2); memcpy(&id, payload + 4, 4);
        if (kind == 2) { domain_close(s->domain, id); respond(m, 0, 1, &rs); return; }
        if (kind != 1 || size < 16 || payload + 16 + size > end) { fprintf(stderr, "[totk-ipc] %s: domain request type %u size %u\n", s->name, kind, size); runtime_fail("IPC bad domain request"); }
        if (nin) { fprintf(stderr, "[totk-ipc] %s: domain request with %u input objects\n", s->name, nin); runtime_fail("IPC domain input objects not implemented"); }
        memcpy(h, payload + 16, 16);
        if (h[0] != CMIF_IN_MAGIC) { fprintf(stderr, "[totk-ipc] %s: bad CMIF magic %#x in a domain request\n", s->name, h[0]); runtime_fail("IPC bad CMIF header"); }
        IpcSession *target = domain_get(s->domain, id);
        rq.cmd = h[2]; rq.data = payload + 32; rq.data_size = size - 16u;
        serve(target, &rq, &rs);
        /* Interfaces a domain object returns are objects of the same domain, not handles. */
        unsigned kept = 0;
        for (unsigned i = 0; i < rs.nmove; i++) {
            IpcSession *made = runtime_handle_take_session(rs.move[i]);
            if (!made) { rs.move[kept++] = rs.move[i]; continue; }
            if (rs.nobjects == sizeof rs.objects / sizeof *rs.objects) runtime_fail("IPC too many domain objects out");
            rs.objects[rs.nobjects++] = domain_add(s->domain, made);
        }
        rs.nmove = kept;
        respond(m, 0, 1, &rs); return;
    }
#else
    else if (s->domain && (rq.type == T_REQUEST || rq.type == T_REQUEST_CTX)) {
        /* CmifDomainInHeader {u8 type, u8 input objects, u16 data size, u32 object id, u32 pad, u32 token}, then the CMIF
           request of that object. Type 1 sends a message, type 2 closes the object. */
        const uint8_t *payload = (const uint8_t *)m + (((bytes - (const uint8_t *)m) + 15) & ~15);
        uint8_t kind = payload[0], nin = payload[1]; uint16_t size; uint32_t id, h[4];
        memcpy(&size, payload + 2, 2); memcpy(&id, payload + 4, 4);
        if (kind == 2) { domain_close(s->domain, id); respond(m, 0, 1, &rs); return; }
#if defined(GAME_PSV)
        if (kind != 1 || size < 16 || payload + 16 + size > end) { fprintf(stderr, "[psv-ipc] %s: domain request type %u size %u\n", s->name, kind, size); runtime_fail("IPC bad domain request"); }
        if (nin) { fprintf(stderr, "[psv-ipc] %s: domain request with %u input objects\n", s->name, nin); runtime_fail("IPC domain input objects not implemented"); }
#else
        if (kind != 1 || size < 16 || payload + 16 + size > end) { fprintf(stderr, "[totk-ipc] %s: domain request type %u size %u\n", s->name, kind, size); runtime_fail("IPC bad domain request"); }
        if (nin) { fprintf(stderr, "[totk-ipc] %s: domain request with %u input objects\n", s->name, nin); runtime_fail("IPC domain input objects not implemented"); }
#endif
        memcpy(h, payload + 16, 16);
#if defined(GAME_PSV)
        if (h[0] != CMIF_IN_MAGIC) { fprintf(stderr, "[psv-ipc] %s: bad CMIF magic %#x in a domain request\n", s->name, h[0]); runtime_fail("IPC bad CMIF header"); }
#else
        if (h[0] != CMIF_IN_MAGIC) { fprintf(stderr, "[totk-ipc] %s: bad CMIF magic %#x in a domain request\n", s->name, h[0]); runtime_fail("IPC bad CMIF header"); }
#endif
        IpcSession *target = domain_get(s->domain, id);
        rq.cmd = h[2]; rq.data = payload + 32; rq.data_size = size - 16u;
        target->handler(target, &rq, &rs);
        /* Interfaces a domain object returns are objects of the same domain, not handles. */
        unsigned kept = 0;
        for (unsigned i = 0; i < rs.nmove; i++) {
            IpcSession *made = runtime_handle_take_session(rs.move[i]);
            if (!made) { rs.move[kept++] = rs.move[i]; continue; }
            if (rs.nobjects == sizeof rs.objects / sizeof *rs.objects) runtime_fail("IPC too many domain objects out");
            rs.objects[rs.nobjects++] = domain_add(s->domain, made);
        }
        rs.nmove = kept;
        respond(m, 0, 1, &rs); return;
    }
#endif
    else if (rq.type == T_REQUEST || rq.type == T_REQUEST_CTX || rq.type == T_CONTROL || rq.type == T_CONTROL_CTX) {
        const uint8_t *payload = (const uint8_t *)m + (((bytes - (const uint8_t *)m) + 15) & ~15);
        uint32_t h[4]; memcpy(h, payload, 16);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
        if (h[0] != CMIF_IN_MAGIC) { fprintf(stderr, "[totk-ipc] %s: bad CMIF magic %#x (domain sessions are not implemented)\n", s->name, h[0]); runtime_fail("IPC bad CMIF header"); }
#else
#if defined(GAME_PSV)
        if (h[0] != CMIF_IN_MAGIC) { fprintf(stderr, "[psv-ipc] %s: bad CMIF magic %#x (domain sessions are not implemented)\n", s->name, h[0]); runtime_fail("IPC bad CMIF header"); }
#else
        if (h[0] != CMIF_IN_MAGIC) { fprintf(stderr, "[totk-ipc] %s: bad CMIF magic %#x (domain sessions are not implemented)\n", s->name, h[0]); runtime_fail("IPC bad CMIF header"); }
#endif
#endif
        rq.cmd = h[2]; rq.data = payload + 16; rq.data_size = payload + 16 <= end ? (uint32_t)(end - payload - 16) : 0;
    } else {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
        fprintf(stderr, "[totk-ipc] %s: message type %u at %p:", s->name, rq.type, (void *)m);
#else
#if defined(GAME_PSV)
        fprintf(stderr, "[psv-ipc] %s: message type %u at %p:", s->name, rq.type, (void *)m);
#else
        fprintf(stderr, "[totk-ipc] %s: message type %u at %p:", s->name, rq.type, (void *)m);
#endif
#endif
        for (unsigned i = 0; i < 16; i++) fprintf(stderr, " %08x", m[i]);
        fputc('\n', stderr); runtime_fail("IPC message type not implemented");
    }
    if (rq.type == T_CONTROL || rq.type == T_CONTROL_CTX) control(s, &rq, &rs);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    else s->handler(s, &rq, &rs);
    respond(m, tipc, &rs);
#elif defined(GAME_LM3)
    else {   /* the client thread blocks while the service works (another process on Horizon): its virtual core is free meanwhile */
        int runtime_core_away(void); void runtime_core_back(int *away);
        int away = runtime_core_away(); s->handler(s, &rq, &rs); runtime_core_back(&away);
    }
    respond(m, tipc, &rs);
#elif defined(GAME_ORI)
    else serve(s, &rq, &rs);
    respond(m, tipc, 0, &rs);
#else
    else s->handler(s, &rq, &rs);
    respond(m, tipc, 0, &rs);
#endif
}

/* ---------- sm: service manager ---------- */
/* Names a console refuses every game. The socket library of the newer SDKs (nn::socket::detail::Initialize) asks for the
   system's bsd:s, then bsd:a, and takes bsd:u when it is told no; no game's access list (main.npdm) has the first two (12
   games read on 2026-12-23: each has bsd:u alone). The game ended at the first name instead: website crash report 1363,
   Animal Crossing 3.0.3 as it turned its network on. A port that registers one of the two answers it itself. A TIPC client
   reads the session and the result at fixed places of the answer, so a refusal keeps the session's place, empty: without it
   Animal Crossing read "given, session 0" and ended as it closed that (reports 2406, 2407). */
#define SM_NOT_ALLOWED (21u | 8u << 9)
static int sm_refuses(const char *name) { return !strcmp(name, "bsd:s") || !strcmp(name, "bsd:a"); }
static void sm(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: return;                                          /* RegisterClient / Initialize */
    case 1: {                                                /* GetServiceHandle(name) */
        char name[9] = {0}; memcpy(name, ipc_arg(rq, 0, 8), 8);
        pthread_mutex_lock(&registry);
        const Service *found = NULL;
        for (unsigned i = 0; i < nservices; i++) if (!strcmp(services[i].name, name)) found = &services[i];
        pthread_mutex_unlock(&registry);
        if (!found && sm_refuses(name)) { fprintf(stderr, "[ipc] sm: \"%s\" is not for games, refused\n", name); rs->result = SM_NOT_ALLOWED; if (rq->type >= T_TIPC_BASE) rs->move[rs->nmove++] = 0; return; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
        if (!found) { fprintf(stderr, "[totk-ipc] sm: service \"%s\" not implemented\n", name); runtime_trace_guest(trace_fp, trace_lr); runtime_fail("IPC service not implemented"); }
#else
#if defined(GAME_PSV)
        if (!found) { fprintf(stderr, "[psv-ipc] sm: service \"%s\" not implemented\n", name); runtime_trace_guest(trace_fp, trace_lr); runtime_fail("IPC service not implemented"); }
#else
        if (!found) { fprintf(stderr, "[totk-ipc] sm: service \"%s\" not implemented\n", name); runtime_trace_guest(trace_fp, trace_lr); runtime_fail("IPC service not implemented"); }
#endif
#endif
        rs->move[rs->nmove++] = runtime_ipc_new_session(found->name, found->handler, found->open ? found->open() : NULL, found->close);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
        fprintf(stderr, "[totk-ipc] opened service %s\n", found->name);
#else
#if defined(GAME_PSV)
        fprintf(stderr, "[psv-ipc] opened service %s\n", found->name);
#else
        fprintf(stderr, "[totk-ipc] opened service %s\n", found->name);
#endif
#endif
        return;
    }
    default: ipc_unimplemented(s, rq);
    }
}

/* ---------- SVCs ---------- */
int runtime_ipc_svc(unsigned num, uint64_t *r) {
    switch (num) {
    case 0x1f: {                                             /* ConnectToNamedPort(x1 name) -> w1 */
        char name[13] = {0}; memcpy(name, (const void *)(uintptr_t)r[1], 12);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
        if (strcmp(name, "sm:")) { fprintf(stderr, "[totk-ipc] named port \"%s\"\n", name); runtime_fail("IPC named port not implemented"); }
#else
#if defined(GAME_PSV)
        if (strcmp(name, "sm:")) { fprintf(stderr, "[psv-ipc] named port \"%s\"\n", name); runtime_fail("IPC named port not implemented"); }
#else
        if (strcmp(name, "sm:")) { fprintf(stderr, "[totk-ipc] named port \"%s\"\n", name); runtime_fail("IPC named port not implemented"); }
#endif
#endif
        r[0] = 0; r[1] = runtime_ipc_new_session("sm:", sm, NULL, NULL); return 1;
    }
    case 0x21: case 0x22: {                                  /* SendSyncRequest(w0) / WithUserBuffer(x0, x1, w2) */
        uint32_t h = (uint32_t)(num == 0x21 ? r[0] : r[2]);
        IpcSession *s = runtime_handle_get(h, 1);
        if (!s) { r[0] = 0xe401; return 1; }
        uint32_t *m = num == 0x21 ? pthread_getspecific(runtime_keys[2]) : (uint32_t *)(uintptr_t)r[0];
        if (!m || (num == 0x22 && r[1] < MSG_BYTES)) runtime_fail("IPC message buffer");
        trace_fp = r[29]; trace_lr = r[30];
        dispatch(s, m); r[0] = 0; return 1;
    }
    case 0x15: {                                             /* CreateTransferMemory(x1 addr, x2 size, w3 perm) -> w1 */
        IpcTransferMemory *t = malloc(sizeof *t);
        if (!t) runtime_fail("transfer memory allocation");
        *t = (IpcTransferMemory){r[1], r[2], (uint32_t)r[3]};
        r[0] = 0; r[1] = runtime_handle_new(0, t); return 1;
    }
    default: return 0;
    }
}
