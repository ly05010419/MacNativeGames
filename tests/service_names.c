/* Asks a game's service manager (its real ipc.c) for the socket services in the words of the library in the game's own files
   (nn::socket::detail::Initialize of the newer SDKs): the system's bsd:s, then bsd:a, then bsd:u, the first that is given.
   Linked with one game's ipc.c by test_service_names.py, which reads what this prints. */
#include "ipc.h"
#include "runtime.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static uint32_t message[64];
static void *objects[16]; static uint32_t handles;
pthread_key_t runtime_keys[8];
uint32_t runtime_handle_new(int session, void *object) { (void)session; objects[++handles] = object; return handles; }
void *runtime_handle_get(uint32_t h, int session) { (void)session; return h && h <= handles ? objects[h] : NULL; }
uint64_t runtime_ipc_address(uint64_t a) { return a; }
void runtime_fail(const char *why) { printf("the game ends: %s\n", why); fflush(stdout); _exit(3); }
static void answered(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) { (void)s; (void)rq; (void)rs; }

/* GetServiceHandle(name): the result, and the session when it is 0. */
static uint32_t ask(uint32_t manager, const char *name, uint32_t *session) {
    memset(message, 0, sizeof message);
    message[0] = 4; message[1] = (16 + 16 + 8) / 4;
    uint32_t *payload = message + 4;
    payload[0] = 0x49434653; payload[2] = 1; memcpy(payload + 4, name, strlen(name));
    uint64_t r[31] = {manager};
    if (!runtime_ipc_svc(0x21, r) || r[0]) runtime_fail("the request was not taken");
    unsigned special = message[1] >> 31, moved = special ? message[2] >> 5 & 15 : 0;
    const uint32_t *out = message + ((2 + special + moved + 3) & ~3);
    if (out[0] != 0x4f434653) runtime_fail("no answer");
    *session = moved ? message[3] : 0;
    return out[2];
}
/* The same in the words of Animal Crossing 3.0.3's library (sdk 0x159070, TIPC): it reads the answer at fixed places, the
   session in word 3 and the result in word 4, whatever the answer's header says. */
static uint32_t ask_tipc(uint32_t manager, const char *name, uint32_t *session) {
    memset(message, 0, sizeof message);
    message[0] = 0x11; message[1] = 2; memcpy(message + 2, name, strlen(name));
    uint64_t r[31] = {manager};
    if (!runtime_ipc_svc(0x21, r) || r[0]) runtime_fail("the request was not taken");
    *session = message[3];
    return message[4];
}
int main(int argc, char **argv) {
    pthread_key_create(&runtime_keys[2], NULL); pthread_setspecific(runtime_keys[2], message);
    runtime_ipc_register("bsd:u", answered, NULL, NULL);
    uint64_t r[31] = {0, (uint64_t)(uintptr_t)"sm:"};
    if (!runtime_ipc_svc(0x1f, r) || r[0]) runtime_fail("no service manager");
    for (int i = 1; i < argc; i++) {
        uint32_t session, result = ask((uint32_t)r[1], argv[i], &session);
        printf("%s %#x %s\n", argv[i], result, session ? "given" : "none"); fflush(stdout);
        result = ask_tipc((uint32_t)r[1], argv[i], &session);
        printf("%s tipc %#x %s\n", argv[i], result, session ? "given" : "none"); fflush(stdout);
    }
    return 0;
}
