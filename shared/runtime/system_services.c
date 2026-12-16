#if defined(GAME_UNICORN)
/* Horizon services Bayonetta 3 reaches that TotK never did, answered in-process over IPC (ipc.c). Command numbers and
   layouts follow the public switchbrew descriptions. Unknown commands still stop the runtime with their id. */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
/* Horizon services Bayonetta 3 reaches that TotK never did, answered in-process over IPC (ipc.c). Command numbers and
   layouts follow the public switchbrew descriptions. Unknown commands still stop the runtime with their id. */
#elif defined(GAME_PSV)
/* Horizon services Bayonetta 3 reaches that the earlier port never did, answered in-process over IPC (ipc.c). Command numbers and
   layouts follow the public switchbrew descriptions. Unknown commands still stop the runtime with their id. */
#elif defined(GAME_SSBU)
/* Horizon services Super Smash Bros. Ultimate (and Super Mario Odyssey, whose copy this began as) reach that TotK never
   did, answered in-process, as a Switch without a network
   connection. Adapted from games/by3/runtime/system_services.c (its set handler is not needed here: settings_service.c
   registers set). Command numbers and layouts follow the public switchbrew descriptions. Unknown commands still stop the
   runtime with their id. */
#elif defined(GAME_TMNT)
/* Horizon system services used by the TMNT host. Network calls are answered
   as a Switch without a connection; unknown commands fail visibly. */
#else
#if defined(GAME_ALC)
/* Horizon services Astral Chain reaches that TotK never did, answered in-process over IPC (ipc.c). Command numbers and
   layouts follow the public switchbrew descriptions. Unknown commands still stop the runtime with their id. */
#elif defined(GAME_DREAD)
/* Horizon services Bayonetta 3 reached that TotK never did (carried into the Metroid Dread fork; which of them Dread uses
   is found in stage 3), answered in-process over IPC (ipc.c). Command numbers and
   layouts follow the public switchbrew descriptions. Unknown commands still stop the runtime with their id. */
#else
/* Horizon services Bayonetta 3 reaches that TotK never did, answered in-process over IPC (ipc.c). Command numbers and
   layouts follow the public switchbrew descriptions. Unknown commands still stop the runtime with their id. */
#endif
#endif
#endif
#include "runtime.h"
#include "ipc.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#if defined(GAME_UNICORN)

/* ---------- set: nn::settings ISettingsServer ---------- */
/* nn::settings::Language order -> language code (switchbrew "Settings services", LanguageCode). */
static const char *const language_codes[] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419",
    "zh-Hans", "zh-Hant", "pt-BR",
};
enum { LANGUAGES = sizeof language_codes / sizeof *language_codes, REGION_USA = 1 };

static uint64_t code_of(unsigned language) {
    uint64_t v = 0;
    memcpy(&v, language_codes[language], strlen(language_codes[language]));
    return v;
}
/* Writes up to `room` codes into a guest out buffer; returns how many. */
static int32_t write_codes(uint64_t addr, uint64_t size) {
    uint64_t *out = ipc_guest(addr, size);
    int32_t n = 0;
    for (; n < LANGUAGES && (uint64_t)(n + 1) * 8 <= size; n++) out[n] = code_of((unsigned)n);
    return n;
}
static void settings_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: { uint64_t v = runtime_desired_language(); IPC_OUT(rs, v); return; }   /* GetLanguageCode */
    case 1: {                                                                    /* GetAvailableLanguageCodes (C buffer) */
        if (!rq->nc) runtime_fail("set GetAvailableLanguageCodes: no output buffer");
        int32_t n = write_codes(rq->c[0].addr, rq->c[0].size);
        rs->xout[rs->nxout++] = (IpcBuffer){rq->c[0].addr, (uint64_t)n * 8, 0};
        IPC_OUT(rs, n); return;
    }
    case 2: {                                                                    /* MakeLanguageCode(Language) */
        uint32_t language = IPC_ARG(rq, uint32_t, 0);
        if (language >= LANGUAGES) { fprintf(stderr, "[totk-set] MakeLanguageCode(%u)\n", language); runtime_fail("set MakeLanguageCode: unknown language"); }
        uint64_t v = code_of(language); IPC_OUT(rs, v); return;
    }
    case 3: case 6: { int32_t n = LANGUAGES; IPC_OUT(rs, n); return; }          /* GetAvailableLanguageCodeCount(2) */
    case 4: { int32_t v = REGION_USA; IPC_OUT(rs, v); return; }                   /* GetRegionCode */
    case 5: {                                                                    /* GetAvailableLanguageCodes2 (B buffer) */
        if (!rq->nb) runtime_fail("set GetAvailableLanguageCodes2: no output buffer");
        int32_t n = write_codes(rq->b[0].addr, rq->b[0].size); IPC_OUT(rs, n); return;
    }
    case 8: { uint8_t v = 0; IPC_OUT(rs, v); return; }                            /* GetQuestFlag: not a kiosk unit */
    default: ipc_unimplemented(s, rq);
    }
}
#else
#if defined(GAME_OT0) || defined(GAME_XC3)
#include <fcntl.h>
#include <unistd.h>

/* ---------- set: nn::settings ISettingsServer ---------- */
/* nn::settings::Language order -> language code (switchbrew "Settings services", LanguageCode). */
static const char *const language_codes[] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419",
    "zh-Hans", "zh-Hant", "pt-BR",
};
enum { LANGUAGES = sizeof language_codes / sizeof *language_codes, REGION_USA = 1 };

static uint64_t code_of(unsigned language) {
    uint64_t v = 0;
    memcpy(&v, language_codes[language], strlen(language_codes[language]));
    return v;
}
/* Writes up to `room` codes into a guest out buffer; returns how many. */
static int32_t write_codes(uint64_t addr, uint64_t size) {
    uint64_t *out = ipc_guest(addr, size);
    int32_t n = 0;
    for (; n < LANGUAGES && (uint64_t)(n + 1) * 8 <= size; n++) out[n] = code_of((unsigned)n);
    return n;
}
static void settings_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: { uint64_t v = runtime_desired_language(); IPC_OUT(rs, v); return; }   /* GetLanguageCode */
    case 1: {                                                                    /* GetAvailableLanguageCodes (C buffer) */
        if (!rq->nc) runtime_fail("set GetAvailableLanguageCodes: no output buffer");
        int32_t n = write_codes(rq->c[0].addr, rq->c[0].size);
        rs->xout[rs->nxout++] = (IpcBuffer){rq->c[0].addr, (uint64_t)n * 8, 0};
        IPC_OUT(rs, n); return;
    }
    case 2: {                                                                    /* MakeLanguageCode(Language) */
        uint32_t language = IPC_ARG(rq, uint32_t, 0);
        if (language >= LANGUAGES) { fprintf(stderr, "[totk-set] MakeLanguageCode(%u)\n", language); runtime_fail("set MakeLanguageCode: unknown language"); }
        uint64_t v = code_of(language); IPC_OUT(rs, v); return;
    }
    case 3: case 6: { int32_t n = LANGUAGES; IPC_OUT(rs, n); return; }          /* GetAvailableLanguageCodeCount(2) */
    case 4: { int32_t v = REGION_USA; IPC_OUT(rs, v); return; }                   /* GetRegionCode */
    case 5: {                                                                    /* GetAvailableLanguageCodes2 (B buffer) */
        if (!rq->nb) runtime_fail("set GetAvailableLanguageCodes2: no output buffer");
        int32_t n = write_codes(rq->b[0].addr, rq->b[0].size); IPC_OUT(rs, n); return;
    }
    case 8: { uint8_t v = 0; IPC_OUT(rs, v); return; }                            /* GetQuestFlag: not a kiosk unit */
    default: ipc_unimplemented(s, rq);
    }
}
#elif defined(GAME_PSV)
#include <fcntl.h>
#include <unistd.h>

/* ---------- set: nn::settings ISettingsServer ---------- */
/* nn::settings::Language order -> language code (switchbrew "Settings services", LanguageCode). */
static const char *const language_codes[] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419",
    "zh-Hans", "zh-Hant", "pt-BR",
};
enum { LANGUAGES = sizeof language_codes / sizeof *language_codes, REGION_USA = 1 };

static uint64_t code_of(unsigned language) {
    uint64_t v = 0;
    memcpy(&v, language_codes[language], strlen(language_codes[language]));
    return v;
}
/* Writes up to `room` codes into a guest out buffer; returns how many. */
static int32_t write_codes(uint64_t addr, uint64_t size) {
    uint64_t *out = ipc_guest(addr, size);
    int32_t n = 0;
    for (; n < LANGUAGES && (uint64_t)(n + 1) * 8 <= size; n++) out[n] = code_of((unsigned)n);
    return n;
}
static void settings_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: { uint64_t v = runtime_desired_language(); IPC_OUT(rs, v); return; }   /* GetLanguageCode */
    case 1: {                                                                    /* GetAvailableLanguageCodes (C buffer) */
        if (!rq->nc) runtime_fail("set GetAvailableLanguageCodes: no output buffer");
        int32_t n = write_codes(rq->c[0].addr, rq->c[0].size);
        rs->xout[rs->nxout++] = (IpcBuffer){rq->c[0].addr, (uint64_t)n * 8, 0};
        IPC_OUT(rs, n); return;
    }
    case 2: {                                                                    /* MakeLanguageCode(Language) */
        uint32_t language = IPC_ARG(rq, uint32_t, 0);
        if (language >= LANGUAGES) { fprintf(stderr, "[psv-set] MakeLanguageCode(%u)\n", language); runtime_fail("set MakeLanguageCode: unknown language"); }
        uint64_t v = code_of(language); IPC_OUT(rs, v); return;
    }
    case 3: case 6: { int32_t n = LANGUAGES; IPC_OUT(rs, n); return; }          /* GetAvailableLanguageCodeCount(2) */
    case 4: { int32_t v = REGION_USA; IPC_OUT(rs, v); return; }                   /* GetRegionCode */
    case 5: {                                                                    /* GetAvailableLanguageCodes2 (B buffer) */
        if (!rq->nb) runtime_fail("set GetAvailableLanguageCodes2: no output buffer");
        int32_t n = write_codes(rq->b[0].addr, rq->b[0].size); IPC_OUT(rs, n); return;
    }
    case 8: { uint8_t v = 0; IPC_OUT(rs, v); return; }                            /* GetQuestFlag: not a kiosk unit */
    default: ipc_unimplemented(s, rq);
    }
}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#else

/* ---------- set: nn::settings ISettingsServer ---------- */
/* nn::settings::Language order -> language code (switchbrew "Settings services", LanguageCode). */
static const char *const language_codes[] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419",
    "zh-Hans", "zh-Hant", "pt-BR",
};
enum { LANGUAGES = sizeof language_codes / sizeof *language_codes, REGION_USA = 1 };

static uint64_t code_of(unsigned language) {
    uint64_t v = 0;
    memcpy(&v, language_codes[language], strlen(language_codes[language]));
    return v;
}
/* Writes up to `room` codes into a guest out buffer; returns how many. */
static int32_t write_codes(uint64_t addr, uint64_t size) {
    uint64_t *out = ipc_guest(addr, size);
    int32_t n = 0;
    for (; n < LANGUAGES && (uint64_t)(n + 1) * 8 <= size; n++) out[n] = code_of((unsigned)n);
    return n;
}
static void settings_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: { uint64_t v = runtime_desired_language(); IPC_OUT(rs, v); return; }   /* GetLanguageCode */
    case 1: {                                                                    /* GetAvailableLanguageCodes (C buffer) */
        if (!rq->nc) runtime_fail("set GetAvailableLanguageCodes: no output buffer");
        int32_t n = write_codes(rq->c[0].addr, rq->c[0].size);
        rs->xout[rs->nxout++] = (IpcBuffer){rq->c[0].addr, (uint64_t)n * 8, 0};
        IPC_OUT(rs, n); return;
    }
    case 2: {                                                                    /* MakeLanguageCode(Language) */
        uint32_t language = IPC_ARG(rq, uint32_t, 0);
        if (language >= LANGUAGES) { fprintf(stderr, "[totk-set] MakeLanguageCode(%u)\n", language); runtime_fail("set MakeLanguageCode: unknown language"); }
        uint64_t v = code_of(language); IPC_OUT(rs, v); return;
    }
    case 3: case 6: { int32_t n = LANGUAGES; IPC_OUT(rs, n); return; }          /* GetAvailableLanguageCodeCount(2) */
    case 4: { int32_t v = REGION_USA; IPC_OUT(rs, v); return; }                   /* GetRegionCode */
    case 5: {                                                                    /* GetAvailableLanguageCodes2 (B buffer) */
        if (!rq->nb) runtime_fail("set GetAvailableLanguageCodes2: no output buffer");
        int32_t n = write_codes(rq->b[0].addr, rq->b[0].size); IPC_OUT(rs, n); return;
    }
    case 8: { uint8_t v = 0; IPC_OUT(rs, v); return; }                            /* GetQuestFlag: not a kiosk unit */
    default: ipc_unimplemented(s, rq);
    }
}
#endif
#endif

/* ---------- bsd:u: nn::socket, offline ---------- */
/* The game is played offline, as a Switch without a connection: the client registers and its monitor starts, but every
   socket it asks for fails with ENETDOWN. Commands return {s32 ret, u32 errno} (switchbrew "Sockets services"). */
enum { BSD_ENETDOWN = 50 };
static void bsd_result(IpcResponse *rs, int32_t ret, uint32_t err) { IPC_OUT(rs, ret); IPC_OUT(rs, err); }
static void bsd_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: { uint64_t pid = 0; IPC_OUT(rs, pid); return; }                         /* RegisterClient(config, tmem) */
    case 1: return;                                                               /* StartMonitoring(pid) */
#if defined(GAME_UNICORN)
#else
#if defined(GAME_TMNT)
    case 6: { /* Offline Poll: report invalid socket descriptors, never invent readiness. */
        typedef struct { int32_t fd; int16_t events, revents; } PollFd;
        uint32_t count=IPC_ARG(rq,uint32_t,0);
        int32_t timeout=IPC_ARG(rq,int32_t,4);
        const IpcBuffer *in=rq->na&&rq->a[0].size?&rq->a[0]:rq->nx&&rq->x[0].size?&rq->x[0]:NULL;
        const IpcBuffer *out=rq->nb&&rq->b[0].size?&rq->b[0]:rq->nc&&rq->c[0].size?&rq->c[0]:NULL;
        if(count>4096||(count&&(!in||!out||in->size<(uint64_t)count*sizeof(PollFd)||out->size<(uint64_t)count*sizeof(PollFd)))){
            ipc_unimplemented(s,rq);return;
        }
        if(!count||!in||!out){bsd_result(rs,-1,BSD_ENETDOWN);return;}
        const PollFd *src=ipc_guest(in->addr,(uint64_t)count*sizeof(PollFd));
        PollFd *dst=ipc_guest(out->addr,(uint64_t)count*sizeof(PollFd));
        memmove(dst,src,(size_t)count*sizeof(PollFd));
        int32_t ready=0;
        for(uint32_t i=0;i<count;i++){dst[i].revents=dst[i].fd<0?0:0x20;ready+=dst[i].revents!=0;}
        if(!ready&&timeout!=0){bsd_result(rs,-1,BSD_ENETDOWN);return;}
        if(out==&rq->c[0])rs->xout[rs->nxout++]=(IpcBuffer){out->addr,(uint64_t)count*sizeof(PollFd),out->index};
        bsd_result(rs,ready,0);return;
    }
#endif
#endif
    case 2: case 3:                                                               /* Socket / SocketExempt */
#if defined(GAME_UNICORN)
        fprintf(stderr, "[totk-net] socket(%u, %u, %u) refused: offline\n", IPC_ARG(rq, uint32_t, 0), IPC_ARG(rq, uint32_t, 4), IPC_ARG(rq, uint32_t, 8));
#else
#if defined(GAME_PSV)
        fprintf(stderr, "[psv-net] socket(%u, %u, %u) refused: offline\n", IPC_ARG(rq, uint32_t, 0), IPC_ARG(rq, uint32_t, 4), IPC_ARG(rq, uint32_t, 8));
#else
        fprintf(stderr, "[totk-net] socket(%u, %u, %u) refused: offline\n", IPC_ARG(rq, uint32_t, 0), IPC_ARG(rq, uint32_t, 4), IPC_ARG(rq, uint32_t, 8));
#endif
#endif
        bsd_result(rs, -1, BSD_ENETDOWN); return;
    default: ipc_unimplemented(s, rq);
    }
}

#if defined(GAME_UNICORN)
/* ---------- SDK functions answered by name (runtime_by3_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
/* ---------- SDK functions answered by name (runtime_game_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#elif defined(GAME_PLA)
/* ---------- SDK functions answered by name (runtime_pla_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* ---------- SDK functions answered by name (runtime_system_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#else
#if defined(GAME_ALC)
/* ---------- SDK functions answered by name (runtime_alc_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#elif defined(GAME_DREAD) || defined(GAME_EOW)
/* ---------- SDK functions answered by name (runtime_game_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#else
/* ---------- SDK functions answered by name (runtime_by3_override) ----------
   Network-facing libraries answer as a Switch without a connection. The failure results are generic ones of each
   library's module (nifm 110, ssl 123, account 124), not a specific console error: the game only needs "unavailable". */
#endif
#endif
#endif
#define RESULT(module, description) ((uint32_t)(module) | ((uint32_t)(description) << 9))
#define NIFM_UNAVAILABLE RESULT(110, 300)
#if defined(GAME_MK8DX)
#define FRIENDS_UNAVAILABLE RESULT(121, 6)
#endif
#define SSL_UNAVAILABLE RESULT(123, 300)
#define NSA_UNAVAILABLE RESULT(124, 280)
#if defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#define NSD_UNAVAILABLE RESULT(141, 1)
#define RES_FAIL 0x2A2u
#endif
#endif
#endif
#endif
static void nop(void) {}
static uint32_t ok(void) { return 0; }
#if defined(GAME_UNICORN)
static uint8_t network_available(void) { return 0; }
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
static uint8_t network_available(void) { return 0; }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static uint8_t no(void) { return 0; }
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
static uint32_t fail_res(void) { return RES_FAIL; }
static uint32_t fail_count(int *count, ...) { if (count) *count = 0; return RES_FAIL; }
static uint32_t ok_count(int *count, ...) { if (count) *count = 0; return 0; }
static uint32_t false_out(uint8_t *out, ...) { if (out) *out = 0; return 0; }
static const void *null_ptr(void) { return NULL; }
#endif
#endif
static uint8_t network_available(void) { return 0; }
#endif
#endif
static uint32_t nifm_unavailable(void) { return NIFM_UNAVAILABLE; }
#if defined(GAME_MK8DX)
static uint32_t friends_unavailable(void) { return FRIENDS_UNAVAILABLE; }
#endif
static uint32_t ssl_unavailable(void) { return SSL_UNAVAILABLE; }
static uint32_t nsa_unavailable(void) { return NSA_UNAVAILABLE; }
#if defined(GAME_UNICORN)
static void nifm_request(void) { static int once; if (!once++) fprintf(stderr, "[totk-net] network request: offline\n"); }
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static void nifm_request(void) { static int once; if (!once++) fprintf(stderr, "[totk-net] network request: offline\n"); }
#elif defined(GAME_PSV)
/* BCAT delivery cache (news and Mystery Gift, Pokémon Violet): there is no delivery data offline, so the storage does not
   mount and a sync request fails at once, as on a console that never went online (after games/acnh, third_party/COPIES.md). */
#define RES_FAIL 0x2A2u
static uint32_t fail_res(void) { return RES_FAIL; }
static uint32_t fail_count(int *count, ...) { if (count) *count = 0; return RES_FAIL; }
static int64_t zero_size(void) { return 0; }
static uint32_t empty_delivery_directories(int *count,void *names,int capacity){
    (void)names; (void)capacity;
    if(!count)runtime_fail("delivery-cache directory count pointer");
    *count=0; return 0;
}
/* nn::crypto::GenerateCryptographicallyRandomBytes (Pokémon Violet) opens the csrng service; the host's entropy answers it. */
static void random_bytes(void *out, size_t size) { if (size && !out) runtime_fail("random bytes output"); arc4random_buf(out, size); }
/* Bluetooth LE (Pokémon Violet: Poké Ball Plus and GO Plus +): the Mac has no such accessory, so a scan finds nothing,
   its events never fire and every connection attempt fails. Objects (GattService and the like) stay the SDK's own code. */
static uint32_t ble_event(void *event) { if (!event) runtime_fail("bluetooth event pointer"); hle_bind_system_event(event, 0); return 0; }
static int no_ble_entries(void *out, int max) { (void)out; (void)max; return 0; }
static uint32_t ble_scan_parameter(uint8_t *uuid, int which) { (void)which; if (!uuid) runtime_fail("bluetooth scan parameter"); memset(uuid, 0, 0x14); uuid[0] = 0x10; return 0; }
static void nifm_request(void) { static int once; if (!once++) fprintf(stderr, "[psv-net] network request: offline\n"); }
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
static uint32_t nsd_unavailable(void) { return NSD_UNAVAILABLE; }
#endif
static uint32_t empty_delivery_directories(int *count,void *names,int capacity){
    (void)names; (void)capacity;
    if(!count)runtime_fail("delivery-cache directory count pointer");
    *count=0; return 0;
}
#endif
static void nifm_request(void) { static int once; if (!once++) fprintf(stderr, "[totk-net] network request: offline\n"); }
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
/* Non-blocking network request (Odyssey 1.3.0 main calls these from one module at 0x6c9530-0x6cc984, research, 22 October).
   Without an override the SDK's own code ran: no IPC, but HandleNetworkRequestResult returned 0xca6e, which the game
   treats as an error. Per smo-recomp (runtime/os/smo_nn.c), 0 means connected, nifm 190 (0x17c6e: the error was shown
   and dealt with) means not connected, and anything else is an error. */
#define NIFM_HANDLED RESULT(110, 190)
static uint8_t request_on_hold(void) { return 0; }
static uint32_t nifm_request_handled(void) { return NIFM_HANDLED; }
static uint32_t nsa_available(uint8_t *available, const void *user) {
    (void)user; if (!available) runtime_fail("IsNetworkServiceAccountAvailable result pointer"); *available = 0; return 0;
}
#endif
#endif
#endif
static int64_t network_clock_now(void) { return (int64_t)time(NULL); }   /* time_point: seconds since the epoch */
static void environment_identifier(char *out) { if (!out) runtime_fail("nsd environment output"); memset(out, 0, 8); memcpy(out, "lp1", 3); }
#if defined(GAME_UNICORN)
static void execute_program(int index, const void *param, uint64_t size) {
    (void)param; fprintf(stderr, "[totk] nn::oe::ExecuteProgram(%d, %llu bytes)\n", index, (unsigned long long)size);
    runtime_fail("the game asked to start its program index 1 (title 01004A4010FEA001), which is not supported yet");
#else
#if defined(GAME_OT0) || defined(GAME_XC3)
static void execute_program(int index, const void *param, uint64_t size) {
    (void)param; fprintf(stderr, "[totk] nn::oe::ExecuteProgram(%d, %llu bytes)\n", index, (unsigned long long)size);
    runtime_fail("the game asked to start another program index, which is not supported yet");
#elif defined(GAME_PSV)
static void execute_program(int index, const void *param, uint64_t size) {
    (void)param; fprintf(stderr, "[psv] nn::oe::ExecuteProgram(%d, %llu bytes)\n", index, (unsigned long long)size);
    runtime_fail("the game asked to start another program index, which is not supported yet");
#elif defined(GAME_PLA)
static void execute_program(int index, const void *param, uint64_t size) {
    (void)param; fprintf(stderr, "[totk] nn::oe::ExecuteProgram(%d, %llu bytes)\n", index, (unsigned long long)size);
    runtime_fail("the game asked to start its program index 1 (title 01004A4010FEA001), which is not supported yet");
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static void friends_initialize(void) { fprintf(stderr, "[smo] friends: offline\n"); }
/* nn::ldn, local wireless (Q126): Smash 13.0.2 opened ldn:u when the player went into local wireless, and the host, which
   has no ldn:u, stopped the game ("IPC service not implemented"). It now answers as a Switch whose wireless communication
   is off, so the SDK client never opens the service: Initialize fails with 2203-0022 (module 203 Ldn, description 22,
   switchbrew "Error codes"), the state stays None, Finalize has nothing to close, and the state change event is a plain
   event that never fires. */
#define LDN_WIRELESS_OFF RESULT(203, 22)
static uint32_t ldn_initialize(void) {
    static int once; if (!once++) fprintf(stderr, "[totk-net] local wireless: off (ldn Initialize answered 2203-0022)\n");
    return LDN_WIRELESS_OFF;
#else
static void execute_program(int index, const void *param, uint64_t size) {
    (void)param; fprintf(stderr, "[totk] nn::oe::ExecuteProgram(%d, %llu bytes)\n", index, (unsigned long long)size);
#if defined(GAME_ALC)
    runtime_fail("the game asked to start its program index 1 (title 01007300020FA801), which is not supported yet");
#elif defined(GAME_DREAD)
    runtime_fail("the game asked to start another program of its title, which is not supported");
#elif defined(GAME_EOW)
    runtime_fail("the game asked to start another program index, which is not supported");
#else
    runtime_fail("the game asked to start its program index 1 (title 01004A4010FEA001), which is not supported yet");
#endif
#endif
#endif
}
#if defined(GAME_UNICORN)
/* Open users kept across a program jump (PushOpenUsers before ExecuteProgram, PopOpenUsers in the next program). A
   fresh start has none; the game then opens its user the usual way (runtime/account.c). */
static void push_open_users(void) {}
static uint32_t pop_open_users(int32_t *count, void *handles, int32_t max) {
    (void)handles; (void)max; if (!count) runtime_fail("PopOpenUsers count pointer"); *count = 0; return 0;
}
void *runtime_by3_override(const char *name) {
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
/* Open users kept across a program jump (PushOpenUsers before ExecuteProgram, PopOpenUsers in the next program). A
   fresh start has none; the game then opens its user the usual way (runtime/account.c). */
static void push_open_users(void) {}
static uint32_t pop_open_users(int32_t *count, void *handles, int32_t max) {
    (void)handles; (void)max; if (!count) runtime_fail("PopOpenUsers count pointer"); *count = 0; return 0;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static void ldn_attach_state_event(void *event) { if (!event) runtime_fail("ldn state change event"); hle_bind_system_event(event, 0); }
/* Super Smash Bros. Ultimate 13.0.2 reads the friend list and the blocked users at the title, registers play history and
   keeps a friend notification queue. A console that never went online has no friends, blocks no one and never gets a
   notification: lists are empty, the queue's event is never signaled and popping finds nothing (friends module 121). */
#define FRIENDS_QUEUE_EMPTY RESULT(121, 1)
static uint32_t friends_empty_list(int32_t *count) { if (!count) runtime_fail("friends list count pointer"); *count = 0; return 0; }
static uint32_t friends_registration_key(uint8_t *key) { if (key) memset(key, 0, 0x40); return 0; }
static uint8_t friends_queue_event[0x100] __attribute__((aligned(16)));
static void *friends_queue_system_event(void *queue) {
    (void)queue; static int bound;
    if (!bound) { hle_bind_system_event(friends_queue_event, 0); bound = 1; }
    return friends_queue_event;
}
static uint32_t friends_queue_pop(void *queue, void *info) { (void)queue; (void)info; return FRIENDS_QUEUE_EMPTY; }
/* Smash 13.0.2: no Nintendo Account is linked (the SDK's version reads the host's user handle as a service object); the
   screenshot permission, LCD backlight, auto-sleep sections and TV power matching have no Mac counterpart; parental
   controls allow everything (as Initialize, services.c). */
static uint32_t nsa_not_linked(uint8_t *available, const void *user) { (void)user; if (!available) runtime_fail("IsNetworkServiceAccountAvailable output"); *available = 0; return 0; }
static void tv_power_matching(int mode) { (void)mode; }
/* nn::pctl::Check*Permission return a bool, true = permitted (sdk+0x33a620 ends in `cset w0, eq` on the service's
   result). Answering 0 here read as "restricted" at every call (Q70, 2026-10-24: six in main read the free
   communication answer). Free communication is permitted, as on a console without parental controls; stereo vision
   is not, there are no VR goggles on the Mac (BeginVrMode answers with the SDK's own "not permitted", shared_font.c). */
static uint8_t free_communication_permitted(uint8_t show_error) { (void)show_error; return 1; }
static uint8_t stereo_vision_permitted(uint8_t show_error) { (void)show_error; return 0; }
/* The Mii database (mii:e) Super Smash Bros. Ultimate opens at the title for the Mii fighters: a console whose Mii Maker
   holds no Miis. Building default or random Miis still goes to the service and stops with its name until needed. */
static uint32_t mii_initialize(void *db) { (void)db; fprintf(stderr, "[ssbu] mii: database with no Miis\n"); return 0; }
static int32_t mii_count(const void *db, int32_t source) { (void)db; (void)source; return 0; }
static uint32_t mii_get(void *db, int32_t *count, void *out, int32_t max, int32_t source) { (void)db; (void)out; (void)max; (void)source; if (count) *count = 0; return 0; }
static uint8_t mii_updated(void *db, int32_t source) { (void)db; (void)source; return 0; }
/* Building Miis (the six defaults for the Mii fighters, random ones, Mii data in the 3DS format): the SDK carries the Mii
   library the mii:e service runs (nn::mii::detail, with the default table and the random generator), so the host runs that
   code on the game's thread as the service would in its own process: a StoreData from the table, at random or from the
   Ver3 data, then the CharInfo from it. Nothing is made up here. */
/* The console's Mii author id (set:sys), stamped into every Mii built here: one fixed version-4 UUID for this host. */
static void mii_author_id(uint8_t *uuid) {
    static const uint8_t id[16] = {0x4d, 0x61, 0x63, 0x4e, 0x61, 0x74, 0x69, 0x76, 0x65, 0x47, 0x61, 0x6d, 0x65, 0x73, 0x53, 0x42};
    if (!uuid) runtime_fail("GetMiiAuthorId output pointer");
    memcpy(uuid, id, 16); uuid[6] = (uint8_t)((uuid[6] & 0x0f) | 0x40); uuid[8] = (uint8_t)((uuid[8] & 0x3f) | 0x80);
#else
/* Open users kept across a program jump (PushOpenUsers before ExecuteProgram, PopOpenUsers in the next program). A
   fresh start has none; the game then opens its user the usual way (runtime/account.c). */
#if defined(GAME_ALC)
/* nn::vi answered by name: there is no vi IPC service and presentation is the host's own window (the by3 model).
   The display and layer become distinct non-null markers so the game's bookkeeping holds; GetNativeWindow keeps
   by3's behavior of handing the NVN window no native handle (the graphics layer presents from its own window). */
static uint32_t vi_open_display(void **out) { if (!out) runtime_fail("vi OpenDefaultDisplay output"); *out = (void *)0x11; return 0; }
static uint32_t vi_create_layer(void **layer, void **display) { (void)display; if (!layer) runtime_fail("vi CreateLayer output"); *layer = (void *)0x21; return 0; }
static uint32_t vi_get_native_window(void **out, void *layer) { (void)layer; if (!out) runtime_fail("vi GetNativeWindow output"); *out = 0; return 0; }
#endif
static void push_open_users(void) {}
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
/* Odyssey 1.3.0 main imports this SDK call when opening the movie-skip dialog.
   The original sdk+0x323a24 dereferences a Switch album service pointer that is
   null in this host. macOS captures are already oriented by the window system. */
static void screenshot_image_orientation(int orientation) {
    static int reported;
    if (!reported++) fprintf(stderr, "[odyssey-oe] screenshot image orientation request %d handled by macOS window\n", orientation);
}
#endif
static uint32_t pop_open_users(int32_t *count, void *handles, int32_t max) {
    (void)handles; (void)max; if (!count) runtime_fail("PopOpenUsers count pointer"); *count = 0; return 0;
#endif
}
#if defined(GAME_OT0)
#define LDN_UNAVAILABLE RESULT(203, 32)
#define NSD_UNAVAILABLE RESULT(141, 300)
uint64_t mtl_present_count(void);
static void pseudo_device_id(uint8_t *out) {
    if (!out) runtime_fail("GetPseudoDeviceId output");
    const char *dir = getenv("TOTK_PROFILE_DIR"); if (!dir) dir = "user-data";
    char path[1100]; snprintf(path, sizeof path, "%s/pseudo-device-id", dir);
    int fd = open(path, O_RDONLY);
    if (fd >= 0) { ssize_t n = read(fd, out, 16); close(fd); if (n == 16) return; }
    arc4random_buf(out, 16); out[6] = (out[6] & 0x0f) | 0x40; out[8] = (out[8] & 0x3f) | 0x80;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || write(fd, out, 16) != 16 || close(fd)) runtime_fail("store the pseudo device id in the profile folder");
}
static uint32_t latest_frame_number(uint64_t *out, const void *layer) { (void)layer; if (!out) runtime_fail("GetLatestFrameNumber output"); *out = mtl_present_count(); return 0; }
static int32_t list_frame_history(void *out, int32_t count, const void *layer) { (void)out; (void)count; (void)layer; return 0; }
static int32_t ldn_state(void) { return 0; }
static uint32_t ldn_unavailable(void) { return LDN_UNAVAILABLE; }
static uint32_t nsd_unavailable(void) { return NSD_UNAVAILABLE; }
void *runtime_game_override(const char *name) {
#elif defined(GAME_XC3)
#define LDN_UNAVAILABLE RESULT(203, 32)
#define NSD_UNAVAILABLE RESULT(141, 300)
uint64_t mtl_present_count(void);
static void pseudo_device_id(uint8_t *out) {
    if (!out) runtime_fail("GetPseudoDeviceId output");
    const char *dir = getenv("TOTK_PROFILE_DIR"); if (!dir) dir = "user-data";
    char path[1100]; snprintf(path, sizeof path, "%s/pseudo-device-id", dir);
    int fd = open(path, O_RDONLY);
    if (fd >= 0) { ssize_t n = read(fd, out, 16); close(fd); if (n == 16) return; }
    arc4random_buf(out, 16); out[6] = (out[6] & 0x0f) | 0x40; out[8] = (out[8] & 0x3f) | 0x80;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || write(fd, out, 16) != 16 || close(fd)) runtime_fail("store the pseudo device id in the profile folder");
}
static uint32_t latest_frame_number(uint64_t *out, const void *layer) { (void)layer; if (!out) runtime_fail("GetLatestFrameNumber output"); *out = mtl_present_count(); return 0; }
static int32_t list_frame_history(void *out, int32_t count, const void *layer) { (void)out; (void)count; (void)layer; return 0; }
static int32_t ldn_state(void) { return 0; }
static uint32_t ldn_unavailable(void) { return LDN_UNAVAILABLE; }
static uint32_t nsd_unavailable(void) { return NSD_UNAVAILABLE; }
/* nn::ec::ShowShopAddOnContentList: 2.2.1's DLC menu ("Purchase") opens the eShop library applet and blocks until the
   player closes it. There is no eShop here and the host runs no library applets (the SDK read a null applet proxy; seen in
   play, 2026-10-29), so the shop opens and closes at once and the game returns to its menu. The add-ons the player extracted are listed by
   nn::aoc all the same (2.2.1, XC3_AOC=0 hides them). */
static void shop_closed(uint64_t application_id, const void *user) { (void)user; fprintf(stderr, "[totk] eShop add-on list for %016llx: no shop on this Mac, closed at once\n", (unsigned long long)application_id); }
void *runtime_game_override(const char *name) {
#elif defined(GAME_PSV)
#define LDN_UNAVAILABLE RESULT(203, 32)
#define NSD_UNAVAILABLE RESULT(141, 300)
uint64_t mtl_present_count(void);
static void pseudo_device_id(uint8_t *out) {
    if (!out) runtime_fail("GetPseudoDeviceId output");
    const char *dir = getenv("PSV_PROFILE_DIR"); if (!dir) dir = "user-data";
    char path[1100]; snprintf(path, sizeof path, "%s/pseudo-device-id", dir);
    int fd = open(path, O_RDONLY);
    if (fd >= 0) { ssize_t n = read(fd, out, 16); close(fd); if (n == 16) return; }
    arc4random_buf(out, 16); out[6] = (out[6] & 0x0f) | 0x40; out[8] = (out[8] & 0x3f) | 0x80;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || write(fd, out, 16) != 16 || close(fd)) runtime_fail("store the pseudo device id in the profile folder");
}
static uint32_t latest_frame_number(uint64_t *out, const void *layer) { (void)layer; if (!out) runtime_fail("GetLatestFrameNumber output"); *out = mtl_present_count(); return 0; }
static int32_t list_frame_history(void *out, int32_t count, const void *layer) { (void)out; (void)count; (void)layer; return 0; }
/* nn::ldn, local wireless (2026-11-03): Violet opened ldn:u from the overworld (the Poké Portal's local play) and the host,
   which has no ldn:u, stopped the game ("IPC service not implemented"). As in the Smash port, it answers as a Switch whose
   wireless communication is off, so the SDK client never opens the service: Initialize fails with 2203-0022 (module 203 Ldn,
   description 22), the state stays None, Finalize has nothing to close, and the state change event never fires. The other
   calls answer "unavailable" in case the game makes them anyway. */
#define LDN_WIRELESS_OFF RESULT(203, 22)
static uint32_t ldn_initialize(void) {
    static int once; if (!once++) fprintf(stderr, "[psv] local wireless: off (ldn Initialize answered 2203-0022)\n");
    return LDN_WIRELESS_OFF;
}
static void ldn_attach_state_event(void *event) { if (!event) runtime_fail("ldn state change event"); hle_bind_system_event(event, 0); }
static int32_t ldn_state(void) { return 0; }
static uint32_t ldn_unavailable(void) { return LDN_UNAVAILABLE; }
static uint32_t nsd_unavailable(void) { return NSD_UNAVAILABLE; }
/* nn::ec::ShowShopAddOnContentList: the game's add-on content entry opens the eShop library applet and blocks until the
   player closes it. Violet calls the overload with only the user (main+0x820210). There is no eShop here and the host runs
   no library applets (the SDK read a null self controller at sdk+0x3a300, owner 2026-10-30), so the shop opens and closes
   at once: the game returns to its menu, and aoc still reports no add-on. */
static void shop_closed(uint64_t application_id, const void *user) { (void)user; fprintf(stderr, "[psv] eShop add-on list for %016llx: no shop on this Mac, closed at once\n", (unsigned long long)application_id); }
static void shop_closed_for_user(const void *user) { (void)user; fprintf(stderr, "[psv] eShop add-on list: no shop on this Mac, closed at once\n"); }
void *runtime_game_override(const char *name) {
#elif defined(GAME_PLA)
void *runtime_pla_override(const char *name) {
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static void *mii_fn(const char *name) { void *p = runtime_symbol(name); if (!p) { fprintf(stderr, "[ssbu] mii: %s missing\n", name); runtime_fail("Mii library function missing from the SDK"); } return p; }
typedef struct { _Alignas(16) uint8_t b[0x200]; } MiiScratch;   /* UtilityImpl, StoreDataRaw (0x44 bytes) */
static void mii_util(MiiScratch *u) { memset(u, 0, sizeof *u); ((void (*)(void *))mii_fn("_ZN2nn3mii6detail11UtilityImplC1Ev"))(u->b); }
static void mii_util_done(MiiScratch *u) { ((void (*)(void *))mii_fn("_ZN2nn3mii6detail11UtilityImplD1Ev"))(u->b); }
static void mii_char_from_store(void *out, const MiiScratch *store) {
    ((void (*)(void *, const void *))mii_fn("_ZN2nn3mii6detail11CharInfoRaw19SetFromStoreDataRawERKNS1_12StoreDataRawE"))(out, store->b);
}
static void mii_build_default(const void *db, void *out, int32_t index) {
    (void)db; if (!out || index < 0 || index > 5) runtime_fail("nn::mii::Database::BuildDefault: index outside the six default Miis");
    MiiScratch u, s; mii_util(&u); memset(&s, 0, sizeof s);
    ((void (*)(void *, void *, int32_t))mii_fn("_ZN2nn3mii6detail12StoreDataRaw12BuildDefaultEPNS1_11UtilityImplEi"))(s.b, u.b, index);
    mii_char_from_store(out, &s); mii_util_done(&u);
    static int said; if (!said++) fprintf(stderr, "[ssbu] mii: default Miis built by the SDK's own Mii library\n");
}
static uint32_t mii_build_random(void *db, void *out, const void *desc) {
    (void)db; if (!out || !desc) runtime_fail("nn::mii::Database::BuildRandom arguments");
    MiiScratch u, s; mii_util(&u); memset(&s, 0, sizeof s);
    ((void (*)(void *, void *, const void *))mii_fn("_ZN2nn3mii6detail12StoreDataRaw11BuildRandomEPNS1_11UtilityImplERKNS0_10RandomDescE"))(s.b, u.b, desc);
    mii_char_from_store(out, &s); mii_util_done(&u); return 0;
}
static uint32_t mii_convert(void *db, void *out, const void *ver3) {
    (void)db; if (!out || !ver3) runtime_fail("nn::mii::Database::Convert arguments");
    MiiScratch u, s; mii_util(&u); memset(&s, 0, sizeof s);
    ((void (*)(const void *, void *, void *))mii_fn("_ZNK2nn3mii6detail16Ver3StoreDataRaw16BuildToStoreDataEPNS1_12StoreDataRawEPNS1_11UtilityImplE"))(ver3, s.b, u.b);
    mii_char_from_store(out, &s); mii_util_done(&u); return 0;
}
/* Applet functions without a Mac counterpart (the SDK's own versions read an applet object the host never creates): the
   screenshot orientation (the Capture button, after the opening scene), the HOME button blocking around scenes, and the
   extended inactivity time (never extended). */
static void screenshot_orientation(int orientation) { (void)orientation; }
static void home_button_blocking(void) {}
/* BCAT (news and event data the console downloads in the background): a console that never connected has an empty
   delivery cache. It mounts, and its directory list is empty, so the game never opens a file in it. */
static uint32_t bcat_initialize(void) { fprintf(stderr, "[smo] bcat: offline, empty delivery cache\n"); return 0; }
static uint32_t bcat_enumerate(int32_t *count, void *names, int32_t max) {
    (void)names; (void)max; if (!count) runtime_fail("bcat EnumerateDeliveryCacheDirectory count pointer"); *count = 0; return 0;
}
/* The offline web page (the game's own HTML pages, htmlcontents.htdocs/html/<region><language>/index.html): on the console
   a library applet (id 0x17) shows it; the host has none, and the SDK's CreateLibraryApplet read a null applet object
   (2026-10-22, 5 minutes into a session). It is answered as a page the player closed at once. The return value is the
   SDK's 0x1010-byte OfflineHtmlPageReturnValue: exit reason at +0 (its constructor writes 0x14, GetOfflineExitReason reads
   the word), the last URL at +8, its size at +0x1008. The game copies the last URL only for exit reason 3 (a callback URL,
   main+0x6cb5e0), so reason 0 with an empty URL returns it to its menu. */
/* Parental controls for the VR mode (stereo vision): Initialize is answered locally (services.c), so the SDK's versions
   would talk to a pctl session that does not exist. A console without restrictions: the setting can be changed (the
   game calls Confirm...Configurable and Request...Permission as nn::Result, main+0x568ff0 / +0x56901c) and keeps what
   the game sets (GetStereoVisionRestriction is read as a bool). */
static _Atomic uint8_t stereo_vision_restricted;
static uint32_t stereo_vision_ok(void) { return 0; }
static uint8_t stereo_vision_get(void) { return stereo_vision_restricted; }
static void stereo_vision_set(uint8_t on) { stereo_vision_restricted = on & 1; fprintf(stderr, "[smo] pctl: VR mode restriction %s\n", on & 1 ? "on" : "off"); }
static uint32_t show_offline_html_page(uint8_t *ret, const void *arg) {
    (void)arg; if (!ret) runtime_fail("nn::web::ShowOfflineHtmlPage return value pointer");
    memset(ret, 0, 0x1010);
    fprintf(stderr, "[smo] web: the game's offline page is not shown on the Mac; answered as closed\n");
    return 0;
}
void *runtime_system_override(const char *name) {
#else
#if defined(GAME_BY3) || defined(GAME_XCX)
void *runtime_by3_override(const char *name) {
#elif defined(GAME_ALC)
void *runtime_alc_override(const char *name) {
#elif defined(GAME_DREAD) || defined(GAME_EOW)
void *runtime_game_override(const char *name) {
#else
#if defined(GAME_ACNH)
#else
#if defined(GAME_W3)
static int32_t list_frame_history(void *out, int32_t count, const void *layer) { (void)out; (void)count; (void)layer; return 0; }
#endif
#endif
void *runtime_by3_override(const char *name) {
#endif
#endif
#endif
    static const struct { const char *name; void *fn; } entries[] = {
#if defined(GAME_UNICORN)
        {"_ZN2nn2oe13MuteRecordingEv", nop}, {"_ZN2nn2oe15UnmuteRecordingEv", nop},
        {"_ZN2nn2oe15EnableRecordingEv", nop}, {"_ZN2nn2oe16DisableRecordingEv", nop},
        {"_ZN2nn2oe14ExecuteProgramEiPKvm", execute_program},
        {"_ZN2nn4nifm10InitializeEv", ok}, {"_ZN2nn4nifm18IsNetworkAvailableEv", network_available},
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
        {"_ZN2nn2oe13MuteRecordingEv", nop}, {"_ZN2nn2oe15UnmuteRecordingEv", nop},
        {"_ZN2nn2oe15EnableRecordingEv", nop}, {"_ZN2nn2oe16DisableRecordingEv", nop},
        {"_ZN2nn2oe14ExecuteProgramEiPKvm", execute_program},
        {"_ZN2nn4nifm10InitializeEv", ok}, {"_ZN2nn4nifm18IsNetworkAvailableEv", network_available},
#elif defined(GAME_XC3)
        {"_ZN2nn2oe13MuteRecordingEv", nop}, {"_ZN2nn2oe15UnmuteRecordingEv", nop},
        {"_ZN2nn2oe15EnableRecordingEv", nop}, {"_ZN2nn2oe16DisableRecordingEv", nop},
        {"_ZN2nn2oe14ExecuteProgramEiPKvm", execute_program},
        {"_ZN2nn2ec24ShowShopAddOnContentListENS_13ApplicationIdERKNS_7account10UserHandleE", shop_closed},
        {"_ZN2nn4nifm10InitializeEv", ok}, {"_ZN2nn4nifm18IsNetworkAvailableEv", network_available},
#elif defined(GAME_PSV)
        {"_ZN2nn2oe13MuteRecordingEv", nop}, {"_ZN2nn2oe15UnmuteRecordingEv", nop},
        {"_ZN2nn2oe15EnableRecordingEv", nop}, {"_ZN2nn2oe16DisableRecordingEv", nop},
        {"_ZN2nn2oe14ExecuteProgramEiPKvm", execute_program},
        {"_ZN2nn2ec24ShowShopAddOnContentListENS_13ApplicationIdERKNS_7account10UserHandleE", shop_closed},
        {"_ZN2nn2ec24ShowShopAddOnContentListERKNS_7account10UserHandleE", shop_closed_for_user},
        {"_ZN2nn4nifm10InitializeEv", ok}, {"_ZN2nn4nifm18IsNetworkAvailableEv", network_available},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn2oe13MuteRecordingEv", nop}, {"_ZN2nn2oe15UnmuteRecordingEv", nop}, {"_ZN2nn2oe16DisableRecordingEv", nop},
        {"_ZN2nn2oe29SetScreenShotImageOrientationENS_5album16ImageOrientationE", screenshot_orientation},
        {"_ZN2nn2oe23BeginBlockingHomeButtonEv", home_button_blocking}, {"_ZN2nn2oe21EndBlockingHomeButtonEv", home_button_blocking},
        {"_ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv", no},
        {"_ZN2nn4nifm10InitializeEv", ok}, {"_ZN2nn4nifm18IsNetworkAvailableEv", no},
        {"_ZN2nn3ldn10InitializeEv", ldn_initialize}, {"_ZN2nn3ldn8FinalizeEv", ok}, {"_ZN2nn3ldn8GetStateEv", ok},
        {"_ZN2nn3ldn22AttachStateChangeEventEPNS_2os15SystemEventTypeE", ldn_attach_state_event},
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#else
#if defined(GAME_W3)
        /* The Witcher 3 reads the presented frames' history (nn::vi): none recorded here, as games/xc3 answers. */
        {"_ZN2nn2vi16ListFrameHistoryEPNS0_9FrameInfoEiPKNS0_5LayerE", list_frame_history},
#endif
#endif
#endif
        {"_ZN2nn2oe13MuteRecordingEv", nop}, {"_ZN2nn2oe15UnmuteRecordingEv", nop},
        {"_ZN2nn2oe15EnableRecordingEv", nop}, {"_ZN2nn2oe16DisableRecordingEv", nop},
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#else
#if defined(GAME_P5R) || defined(GAME_W3)
        /* Persona 5 Royal: its title and menus turn the capture button off and on; the original sdk+0x36e500 calls through
           the null self controller of this host. The Mac's capture (screenshot.h) does not ask the game. */
        {"_ZN2nn2oe16EnableScreenShotEv", nop}, {"_ZN2nn2oe17DisableScreenShotEv", nop},
#endif
#endif
        {"_ZN2nn2oe29SetScreenShotImageOrientationENS_5album16ImageOrientationE", screenshot_image_orientation},
#endif
        {"_ZN2nn2oe14ExecuteProgramEiPKvm", execute_program},
        {"_ZN2nn4nifm10InitializeEv", ok}, {"_ZN2nn4nifm18IsNetworkAvailableEv", network_available},
#endif
#endif
        {"_ZN2nn4nifm27SubmitNetworkRequestAndWaitEv", nifm_request}, {"_ZN2nn4nifm20CancelNetworkRequestEv", nop},
#if defined(GAME_UNICORN)
        {"_ZN2nn4nifm31HandleNetworkRequestErrorResultEv", nifm_unavailable},
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn4nifm31HandleNetworkRequestErrorResultEv", nifm_unavailable},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        /* A bool in the SDK, true = the error was handled and the request may be submitted again (sdk+0x322d90 ends in
           `and w0, w0, #1`). The Result answered before only read as false because its low bit is 0 (Q72). */
        {"_ZN2nn4nifm31HandleNetworkRequestErrorResultEv", no},
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
        {"_ZN2nn4nifm20SubmitNetworkRequestEv", nifm_request}, {"_ZN2nn4nifm22IsNetworkRequestOnHoldEv", request_on_hold},
        {"_ZN2nn4nifm26HandleNetworkRequestResultEv", nifm_request_handled},
        {"_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE", nsa_available},
#endif
        {"_ZN2nn4nifm31HandleNetworkRequestErrorResultEv", nifm_unavailable},
#endif
#endif
        {"_ZN2nn4nifm22GetCurrentProxySettingEPNS0_12ProxySettingE", nifm_unavailable},
        {"_ZN2nn4nifm26GetCurrentPrimaryIpAddressEPNS_6socket6InAddrE", nifm_unavailable},
#if defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        /* SDK 7.3.2 spellings Super Mario Odyssey imports: a request that is submitted, never on hold, and fails. */
        {"_ZN2nn4nifm20SubmitNetworkRequestEv", nifm_request}, {"_ZN2nn4nifm22IsNetworkRequestOnHoldEv", no},
        {"_ZN2nn4nifm26HandleNetworkRequestResultEv", nifm_unavailable},
        {"_ZN2nn4nifm26GetCurrentPrimaryIpAddressEP7in_addr", nifm_unavailable},
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
        /* Animal Crossing 3.0.1 (2026-10-29, after the mailbox crash): the rest of its network imports, reached from the
           online and local-play menus, answer "unavailable" too instead of going to services this host does not run. */
        {"_ZN2nn4nifm19SetLocalNetworkModeEb", nop},
        {"_ZN2nn4nifm22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_", nifm_unavailable},
        {"_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", ssl_unavailable},
        {"_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE", ssl_unavailable},
        {"_ZN2nn3ssl7Context15ImportClientPkiEPmPKcS4_jj", ssl_unavailable},
        {"_ZN2nn3ssl7Context9ImportCrlEPmPKcj", ssl_unavailable},
        {"_ZN2nn3ssl10Connection19SetSessionCacheModeENS1_16SessionCacheModeE", ssl_unavailable},
        {"_ZN2nn3nsd9ResolveExEPNS0_4FqdnERKS1_", nsd_unavailable},
#else
#if defined(GAME_P5R) || defined(GAME_W3)
        {"_ZN2nn4nifm26GetCurrentPrimaryIpAddressEP7in_addr", nifm_unavailable},   /* the older SDKs' in_addr form (Persona 5 Royal) */
#endif
#endif
#endif
#endif
#endif
        {"_ZN2nn3ssl10InitializeEv", ok}, {"_ZN2nn3ssl8FinalizeEv", ok},
        {"_ZN2nn3ssl14BuiltInManager22GetBuiltInCertificatesEPPNS0_26BuiltInCertificateInfoBaseEPhjPNS0_15CaCertificateIdEj", ssl_unavailable},
        {"_ZN2nn3ssl14BuiltInManager28GetBuiltInCertificateBufSizeEPjPNS0_15CaCertificateIdEj", ssl_unavailable},
        {"_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE", nsa_unavailable},
        {"_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE", nsa_unavailable},
        {"_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE", nsa_unavailable},
        {"_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE", nsa_unavailable},
#if defined(GAME_UNICORN)
        {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ok},
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ok},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn3web19ShowOfflineHtmlPageEPNS0_26OfflineHtmlPageReturnValueERKNS0_22ShowOfflineHtmlPageArgE", show_offline_html_page},
        {"_ZN2nn4pctl42ConfirmStereoVisionRestrictionConfigurableEv", stereo_vision_ok},
        {"_ZN2nn4pctl53RequestStereoVisionRestrictionConfigurationPermissionEv", stereo_vision_ok},
        {"_ZN2nn4pctl26GetStereoVisionRestrictionEv", stereo_vision_get},
        {"_ZN2nn4pctl26SetStereoVisionRestrictionEb", stereo_vision_set},
        {"_ZN2nn7friends10InitializeEv", friends_initialize},
        {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ok},
        {"_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE", friends_empty_list},
        {"_ZN2nn7friends18GetBlockedUserListEPiPNS_7account23NetworkServiceAccountIdERKNS2_3UidEii", friends_empty_list},
        {"_ZN2nn7friends16UpdateFriendInfoEPNS0_6FriendERKNS_7account3UidEPKNS3_23NetworkServiceAccountIdEi", ok},
        {"_ZN2nn7friends14AddPlayHistoryERKNS_7account3UidERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameESA_", ok},
        {"_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb", friends_registration_key},
        {"_ZN2nn7friends17NotificationQueue10InitializeERKNS_7account3UidE", ok},
        {"_ZN2nn7friends17NotificationQueue8FinalizeEv", nop},
        {"_ZN2nn7friends17NotificationQueue14GetSystemEventEv", friends_queue_system_event},
        {"_ZN2nn7friends17NotificationQueue3PopEPNS0_16NotificationInfoE", friends_queue_pop},
        {"_ZN2nn7friends18ShowUserDetailInfoERKNS_7account3UidERKNS1_23NetworkServiceAccountIdERKNS0_15InAppScreenNameESA_", ok},
        {"_ZN2nn3mii8Database10InitializeEv", mii_initialize}, {"_ZNK2nn3mii8Database8GetCountEi", mii_count},
        {"_ZN2nn3mii8Database3GetEPiPNS0_8CharInfoEii", mii_get}, {"_ZN2nn3mii8Database9IsUpdatedEi", mii_updated},
        {"_ZNK2nn3mii8Database12BuildDefaultEPNS0_8CharInfoEi", mii_build_default},
        {"_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE", nsa_not_linked},
        {"_ZN2nn2oe16EnableScreenShotEv", nop}, {"_ZN2nn2oe17DisableScreenShotEv", nop},
        {"_ZN2nn2oe20SwitchLcdBacklightOnEv", nop}, {"_ZN2nn2oe21SwitchLcdBacklightOffEv", nop},
        {"_ZN2nn2oe29BeginAutoSleepDisabledSectionEv", nop}, {"_ZN2nn2oe27EndAutoSleepDisabledSectionEv", nop},
        {"_ZN2nn2oe27SetTvPowerStateMatchingModeENS0_24TvPowerStateMatchingModeE", tv_power_matching},
        {"_ZN2nn4pctl32CheckFreeCommunicationPermissionEb", free_communication_permitted},
        {"_ZN2nn4pctl27CheckStereoVisionPermissionEb", stereo_vision_permitted},
        {"_ZN2nn8settings6system14GetMiiAuthorIdEPNS_4util4UuidE", mii_author_id},
        {"_ZN2nn3mii8Database11BuildRandomEPNS0_8CharInfoERKNS0_10RandomDescE", mii_build_random},
        {"_ZN2nn3mii8Database7ConvertEPNS0_8CharInfoERKNS0_13Ver3StoreDataE", mii_convert},
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
        {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ok},
#else
#if defined(GAME_ACNH)
#else
        {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ok},
#endif
        {"_ZN2nn7friends10InitializeEv", nop},
#if defined(GAME_MK8DX)
        {"_ZN2nn7friends12UserPresence6CommitEv", friends_unavailable},
        {"_ZN2nn7friends28DeclareOpenOnlinePlaySessionERKNS_7account3UidE", friends_unavailable},
        {"_ZN2nn7friends29DeclareCloseOnlinePlaySessionERKNS_7account3UidE", friends_unavailable},
#endif
#if defined(GAME_ACNH)
        {"_ZN2nn7friends12SetAllocatorEPFPvmEPFvS1_mE", nop},
        {"_ZN2nn7friends28DeclareOpenOnlinePlaySessionERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends29DeclareCloseOnlinePlaySessionERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE", fail_count},
        {"_ZN2nn7friends13GetFriendListEPiPNS0_6FriendEiiRKNS0_12FriendFilterE", fail_count},
        {"_ZN2nn7friends16UpdateFriendInfoEPNS0_6FriendERKNS_7account3UidEPKNS3_23NetworkServiceAccountIdEi", fail_res},
        {"_ZN2nn7friends16UpdateFriendInfoEPNS0_6FriendEPKNS_7account23NetworkServiceAccountIdEi", fail_res},
        {"_ZN2nn7friends18GetBlockedUserListEPiPNS_7account23NetworkServiceAccountIdERKNS2_3UidEii", ok_count},
        {"_ZN2nn7friends18GetBlockedUserListEPiPNS_7account23NetworkServiceAccountIdEii", ok_count},
        {"_ZN2nn7friends18ShowUserDetailInfoERKNS_7account3UidERKNS1_23NetworkServiceAccountIdERKNS0_15InAppScreenNameESA_", fail_res},
        {"_ZN2nn7friends25StartSendingFriendRequestERKNS_7account3UidERKNS1_23NetworkServiceAccountIdERKNS0_15InAppScreenNameESA_", fail_res},
        {"_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb", fail_res},
        {"_ZN2nn7friends14AddPlayHistoryERKNS_7account3UidERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameESA_", fail_res},
        {"_ZN2nn7friends14AddPlayHistoryERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameES6_", fail_res},
        {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends12UserPresence14SetDescriptionEPKc", fail_res},
        {"_ZN2nn7friends12UserPresence6CommitEv", fail_res},
        {"_ZN2nn7friends27CheckFriendListAvailabilityEPbRKNS_7account3UidE", false_out},
        {"_ZN2nn7friends25EnsureFriendListAvailableEPNS0_12AsyncContextERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends14ShowFriendListERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends19ShowBlockedUserListERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends29ShowReceivedFriendRequestListERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends23StartFacedFriendRequestERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends33ShowMethodsOfSendingFriendRequestERKNS_7account3UidE", fail_res},
        {"_ZN2nn7friends14GetProfileListEPNS0_12AsyncContextEPNS0_7ProfileERKNS_7account3UidEPKNS5_23NetworkServiceAccountIdEi", fail_res},
#endif
        {"_ZN2nn4bcat10InitializeEv", nop},
#if defined(GAME_ACNH)
        {"_ZN2nn4bcat25MountDeliveryCacheStorageEv", fail_res},
#else
        {"_ZN2nn4bcat25MountDeliveryCacheStorageEv", ok},
#endif
        {"_ZN2nn4bcat27UnmountDeliveryCacheStorageEv", nop},
        {"_ZN2nn4bcat31EnumerateDeliveryCacheDirectoryEPiPNS0_13DirectoryNameEi", empty_delivery_directories},
#if defined(GAME_ACNH)
        {"_ZN2nn4bcat17DeliveryCacheFile4OpenERKNS0_13DirectoryNameERKNS0_8FileNameE", fail_res},
        {"_ZN2nn4bcat17DeliveryCacheFile4ReadEPmlPvm", fail_res},
        {"_ZN2nn4bcat17DeliveryCacheFile9GetDigestEv", null_ptr},
        {"_ZN2nn4bcat21DeliveryCacheProgress6UpdateEv", fail_res},
        {"_ZN2nn4bcat22DeliveryCacheDirectory4OpenERKNS0_13DirectoryNameE", fail_res},
        {"_ZN2nn4bcat22DeliveryCacheDirectory4ReadEPiPNS0_27DeliveryCacheDirectoryEntryEi", fail_count},
        {"_ZN2nn4bcat24RequestSyncDeliveryCacheEPNS0_21DeliveryCacheProgressE", fail_res},
        {"_ZN2nn3ldn10InitializeEv", ok},
        {"_ZN2nn3ldn8FinalizeEv", ok},
        {"_ZN2nn3ldn8GetStateEv", ok},
        {"_ZN2nn3ldn11OpenStationEv", fail_res},
        {"_ZN2nn3ldn12CloseStationEv", ok},
        {"_ZN2nn3ldn15OpenAccessPointEv", fail_res},
        {"_ZN2nn3ldn16CloseAccessPointEv", ok},
        {"_ZN2nn3ldn22AttachStateChangeEventEPNS_2os15SystemEventTypeE", ok},
        {"_ZN2nn3nfp10InitializeEv", ok},
        {"_ZN2nn3nfp8FinalizeEv", ok},
        {"_ZN2nn3nfp8GetStateEv", ok},
        {"_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii", ok_count},
        {"_ZN2nn3nfp14StartDetectionERKNS0_12DeviceHandleE", ok},
        {"_ZN2nn3nfp13StopDetectionERKNS0_12DeviceHandleE", ok},
        {"_ZN2nn3nfp14GetDeviceStateERKNS0_12DeviceHandleE", ok},
        {"_ZN2nn3nfp28AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE", ok},
#endif
#endif
#endif
#endif
        {"_ZN2nn4time26StandardNetworkSystemClock3nowEv", network_clock_now},
        {"_ZN2nn3err21ReportMultimediaErrorENS_6ResultERKN5movie25MultimediaTelemetryReportE", nop},
        {"_ZN2nn3nsd24GetEnvironmentIdentifierEPNS0_21EnvironmentIdentifierE", environment_identifier},
        {"_ZN2nn5prepo10InitializeEv", nop},
#if defined(GAME_UNICORN)
        {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE", nop},
        {"_ZN2nn7account13PushOpenUsersEv", push_open_users},
        {"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi", pop_open_users},
#else
#if defined(GAME_OT0) || defined(GAME_XC3)
        {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE", nop},
        {"_ZN2nn7account13PushOpenUsersEv", push_open_users},
        {"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi", pop_open_users},
        {"_ZN2nn2oe16EnableScreenShotEv", nop}, {"_ZN2nn2oe17DisableScreenShotEv", nop},
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", nop}, {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", nop},
        {"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", pseudo_device_id},
        {"_ZN2nn2vi20GetLatestFrameNumberEPmPKNS0_5LayerE", latest_frame_number},
        {"_ZN2nn2vi16ListFrameHistoryEPNS0_9FrameInfoEiPKNS0_5LayerE", list_frame_history},
        {"_ZN2nn3ldn8GetStateEv", ldn_state},
        {"_ZN2nn3ldn14GetIpv4AddressEPNS0_11Ipv4AddressEPNS0_10SubnetMaskE", ldn_unavailable},
        {"_ZN2nn3nsd9ResolveExEPNS0_4FqdnERKS1_", nsd_unavailable},
        {"_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", ssl_unavailable},
        {"_ZN2nn3ssl7Context15ImportClientPkiEPmPKcS4_jj", ssl_unavailable},
        {"_ZN2nn3ssl7Context9ImportCrlEPmPKcj", ssl_unavailable},
        {"_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE", ssl_unavailable},
#elif defined(GAME_PSV)
        {"_ZN2nn6crypto36GenerateCryptographicallyRandomBytesEPvm", random_bytes},
        {"_ZN2nn9bluetooth13InitializeBleEv", nop},
        {"_ZN2nn9bluetooth19AcquireBleScanEventEPNS_2os15SystemEventTypeE", ble_event},
        {"_ZN2nn9bluetooth24AcquireBleMtuConfigEventEPNS_2os15SystemEventTypeE", ble_event},
        {"_ZN2nn9bluetooth28AcquireBleGattOperationEventEPNS_2os15SystemEventTypeE", ble_event},
        {"_ZN2nn9bluetooth31AcquireBleServiceDiscoveryEventEPNS_2os15SystemEventTypeE", ble_event},
        {"_ZN2nn9bluetooth37AcquireBleConnectionStateChangedEventEPNS_2os15SystemEventTypeE", ble_event},
        {"_ZN2nn9bluetooth23StartBleScanSmartDeviceERKNS0_17GattAttributeUuidE", ok}, {"_ZN2nn9bluetooth22StopBleScanSmartDeviceEv", ok},
        {"_ZN2nn9bluetooth16GetBleScanResultEPNS0_13BleScanResultEi", no_ble_entries},
        {"_ZN2nn9bluetooth24GetBleConnectionInfoListEPNS0_17BleConnectionInfoEi", no_ble_entries},
        {"_ZN2nn9bluetooth19GetBleScanParameterEPNS0_17GattAttributeUuidEi", ble_scan_parameter},
        {"_ZN2nn9bluetooth19ConnectToGattServerERKNS0_7AddressE", fail_res}, {"_ZN2nn9bluetooth24DisconnectFromGattServerEj", fail_res},
        {"_ZN2nn9bluetooth15ConfigureBleMtuEjt", fail_res}, {"_ZN2nn9bluetooth14GetGattServiceEPNS0_11GattServiceERKNS0_17GattAttributeUuidEj", ok},
        {"_ZN2nn9bluetooth22GetGattOperationResultEPNS0_26BleClientGattOperationInfoE", fail_res},
        {"_ZN2nn9bluetooth22ReadGattCharacteristicERKNS0_18GattCharacteristicE", fail_res},
        {"_ZN2nn9bluetooth23WriteGattCharacteristicERKNS0_18GattCharacteristicE", fail_res},
        {"_ZN2nn9bluetooth19WriteGattDescriptorERKNS0_14GattDescriptorE", fail_res},
        {"_ZN2nn9bluetooth36EnableGattCharacteristicNotificationERKNS0_18GattCharacteristicEb", fail_res},
        {"_ZN2nn9bluetooth33RegisterGattOperationNotificationERKNS0_17GattAttributeUuidE", fail_res},
        {"_ZN2nn9bluetooth35UnregisterGattOperationNotificationERKNS0_17GattAttributeUuidE", fail_res},
        {"_ZN2nn4bcat10InitializeEv", nop}, {"_ZN2nn4bcat25MountDeliveryCacheStorageEv", fail_res},
        {"_ZN2nn4bcat27UnmountDeliveryCacheStorageEv", nop},
        {"_ZN2nn4bcat31EnumerateDeliveryCacheDirectoryEPiPNS0_13DirectoryNameEi", empty_delivery_directories},
        {"_ZN2nn4bcat17DeliveryCacheFile4OpenEPKc", fail_res}, {"_ZN2nn4bcat17DeliveryCacheFile4ReadEPmlPvm", fail_res},
        {"_ZN2nn4bcat17DeliveryCacheFile5CloseEv", nop}, {"_ZN2nn4bcat17DeliveryCacheFile7GetSizeEv", zero_size},
        {"_ZN2nn4bcat22DeliveryCacheDirectory4OpenEPKc", fail_res},
        {"_ZN2nn4bcat22DeliveryCacheDirectory4OpenERKNS0_13DirectoryNameE", fail_res},
        {"_ZN2nn4bcat22DeliveryCacheDirectory4ReadEPiPNS0_27DeliveryCacheDirectoryEntryEi", fail_count},
        {"_ZN2nn4bcat22DeliveryCacheDirectory5CloseEv", nop},
        {"_ZN2nn4bcat24RequestSyncDeliveryCacheEPNS0_21DeliveryCacheProgressE", fail_res},
        {"_ZN2nn4bcat21DeliveryCacheProgress6UpdateEv", nop},
        {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE", nop},
        {"_ZN2nn7account13PushOpenUsersEv", push_open_users},
        {"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi", pop_open_users},
        {"_ZN2nn2oe16EnableScreenShotEv", nop}, {"_ZN2nn2oe17DisableScreenShotEv", nop},
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", nop}, {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", nop},
        {"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", pseudo_device_id},
        {"_ZN2nn2vi20GetLatestFrameNumberEPmPKNS0_5LayerE", latest_frame_number},
        {"_ZN2nn2vi16ListFrameHistoryEPNS0_9FrameInfoEiPKNS0_5LayerE", list_frame_history},
        {"_ZN2nn3ldn10InitializeEv", ldn_initialize}, {"_ZN2nn3ldn8FinalizeEv", ok},
        {"_ZN2nn3ldn22AttachStateChangeEventEPNS_2os15SystemEventTypeE", ldn_attach_state_event},
        {"_ZN2nn3ldn11OpenStationEv", ldn_unavailable},
        {"_ZN2nn3ldn15OpenAccessPointEv", ldn_unavailable},
        {"_ZN2nn3ldn4ScanEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", ldn_unavailable},
        {"_ZN2nn3ldn11ScanPrivateEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", ldn_unavailable},
        {"_ZN2nn3ldn13CreateNetworkERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_10UserConfigE", ldn_unavailable},
        {"_ZN2nn3ldn20CreateNetworkPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiPKNS0_12AddressEntryE", ldn_unavailable},
        {"_ZN2nn3ldn7ConnectERKNS0_11NetworkInfoERKNS0_14SecurityConfigERKNS0_10UserConfigEiNS0_13ConnectOptionE", ldn_unavailable},
        {"_ZN2nn3ldn14ConnectPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiNS0_13ConnectOptionE", ldn_unavailable},
        {"_ZN2nn3ldn14GetNetworkInfoEPNS0_11NetworkInfoE", ldn_unavailable},
        {"_ZN2nn3ldn8GetStateEv", ldn_state},
        {"_ZN2nn3ldn14GetIpv4AddressEPNS0_11Ipv4AddressEPNS0_10SubnetMaskE", ldn_unavailable},
        {"_ZN2nn3nsd9ResolveExEPNS0_4FqdnERKS1_", nsd_unavailable},
        {"_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", ssl_unavailable},
        {"_ZN2nn3ssl7Context15ImportClientPkiEPmPKcS4_jj", ssl_unavailable},
        {"_ZN2nn3ssl7Context9ImportCrlEPmPKcj", ssl_unavailable},
        {"_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE", ssl_unavailable},
#elif defined(GAME_PLA)
        {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE", nop},
        {"_ZN2nn7account13PushOpenUsersEv", push_open_users},
        {"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi", pop_open_users},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn4bcat10InitializeEv", bcat_initialize}, {"_ZN2nn4bcat25MountDeliveryCacheStorageEv", ok},
        {"_ZN2nn4bcat27UnmountDeliveryCacheStorageEv", nop},
        {"_ZN2nn4bcat31EnumerateDeliveryCacheDirectoryEPiPNS0_13DirectoryNameEi", bcat_enumerate},
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
        {"_ZN2nn5prepo28RequestImmediateTransmissionEv", ok},
        {"_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE", ok},
        {"_ZN2nn5prepo10PlayReport4SaveEv", ok},
#endif
#endif
        {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE", nop},
#if defined(GAME_ALC)
        {"_ZN2nn2vi10InitializeEv", ok},
        {"_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE", vi_open_display},
        {"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE", vi_create_layer},
        {"_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE", vi_get_native_window},
        {"_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE", ok},
#endif
        {"_ZN2nn7account13PushOpenUsersEv", push_open_users},
        {"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi", pop_open_users},
#endif
#endif
    };
    for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) if (!strcmp(name, entries[i].name)) return entries[i].fn;
    return NULL;
#if defined(GAME_UNICORN)
}

static void filesystem_proxy_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    /* SDK 初始化会发送 SetCurrentProcess；本进程只服务自己，不需要跨进程授权。 */
    if (rq->cmd == 1) {
        if (!rq->has_pid) runtime_fail("fsp-srv SetCurrentProcess missing process ID");
        return;
    }
    /* GetGlobalAccessLogMode：本机不向 Switch SD 卡输出文件访问日志。 */
    if (rq->cmd == 1005) {
        uint32_t mode = 0;
        IPC_OUT(rs, mode);
        return;
    }
    ipc_unimplemented(s, rq);
}

static void random_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)rs;
    /* csrng 的 GetRandomBytes 把随机字节写入调用方提供的单个输出缓冲。 */
    if (rq->cmd != 0) ipc_unimplemented(s, rq);
    if (rq->nb != 1) runtime_fail("csrng GetRandomBytes output buffer missing");
    void *out = ipc_guest(rq->b[0].addr, rq->b[0].size);
    dm_guest_write_prepare(out, rq->b[0].size);
    arc4random_buf(out, rq->b[0].size);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
}

/* SMO_TRACE_FONT=1 (diagnostics): the game's calls into the SDK's scalable font engine, with arguments and results, through
   the loader's observer hook (the original runs; only the first calls of each are printed). */
#define FONT_TRACE(fn, symbol) \
    static uint64_t fn(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e) { \
        static _Atomic unsigned calls; uint64_t (*real)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) = runtime_symbol(symbol); \
        uint64_t r = real(a, b, c, d, e); \
        if (calls++ < 12) fprintf(stderr, "[smo-font] %s(%#llx, %#llx, %#llx, %#llx, %#llx) -> %#llx\n", #fn, (unsigned long long)a, \
                                  (unsigned long long)b, (unsigned long long)c, (unsigned long long)d, (unsigned long long)e, (unsigned long long)r); \
        return r; }
FONT_TRACE(Initialize, "_ZN2nn6fontll18ScalableFontEngine10InitializeEPvj")
static uint64_t LoadFont_raw(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e);
static uint64_t LoadFont(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e) {
    static _Atomic unsigned shown;
    if (c && shown++ < 4) { const uint8_t *p = (const uint8_t *)(uintptr_t)c;
        fprintf(stderr, "[smo-font] LoadFont data %#llx: before %02x%02x%02x%02x %02x%02x%02x%02x | at %02x%02x%02x%02x %02x%02x%02x%02x\n",
                (unsigned long long)c, p[-8], p[-7], p[-6], p[-5], p[-4], p[-3], p[-2], p[-1], p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]); }
    return LoadFont_raw(a, b, c, d, e);
}
FONT_TRACE(LoadFont_raw, "_ZN2nn6fontll18ScalableFontEngine8LoadFontEPcPKvjj")
FONT_TRACE(SetFont, "_ZN2nn6fontll18ScalableFontEngine7SetFontEPc")
FONT_TRACE(Decode, "_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvj")
FONT_TRACE(GetError, "_ZN2nn6fontll18ScalableFontEngine8GetErrorEv")
FONT_TRACE(CheckGlyphExist, "_ZN2nn6fontll18ScalableFontEngine15CheckGlyphExistEj")
FONT_TRACE(AcquireGlyphmap, "_ZN2nn6fontll18ScalableFontEngine15AcquireGlyphmapEjt")
FONT_TRACE(SetScale, "_ZN2nn6fontll18ScalableFontEngine8SetScaleEiiii")
void *runtime_font_observer(const char *name) {
    static int on = -1; if (on < 0) on = getenv("SMO_TRACE_FONT") != NULL;
    if (!on) return NULL;
    static const struct { const char *name; void *fn; } entries[] = {
        {"_ZN2nn6fontll18ScalableFontEngine10InitializeEPvj", Initialize}, {"_ZN2nn6fontll18ScalableFontEngine8LoadFontEPcPKvjj", LoadFont},
        {"_ZN2nn6fontll18ScalableFontEngine7SetFontEPc", SetFont}, {"_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvj", Decode},
        {"_ZN2nn6fontll18ScalableFontEngine8GetErrorEv", GetError}, {"_ZN2nn6fontll18ScalableFontEngine15CheckGlyphExistEj", CheckGlyphExist},
        {"_ZN2nn6fontll18ScalableFontEngine15AcquireGlyphmapEjt", AcquireGlyphmap}, {"_ZN2nn6fontll18ScalableFontEngine8SetScaleEiiii", SetScale},
    };
    for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) if (!strcmp(name, entries[i].name)) return entries[i].fn;
    return NULL;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
}

static void dummy_service_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)s; (void)rq;
    uint32_t zero = 0;
    IPC_OUT(rs, zero);
}

static void generic_service_creator(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    (void)s;
    if (rq->cmd <= 5) {
        rs->move[rs->nmove++] = runtime_ipc_new_session("service:child", dummy_service_handler, NULL, NULL);
        return;
    }
    uint32_t zero = 0;
    IPC_OUT(rs, zero);
#endif
#endif
#endif
#endif
}

__attribute__((constructor)) static void register_system_services(void) {
#if defined(GAME_UNICORN)
    /* Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
    setenv("DM_POOL_BUFFER_MAX_MIB", "2048", 0);
    /* Present pacing as on the Switch: a 60 Hz base, the game's present interval on top (1 = 60 fps, 2 = 30 fps). The
       TotK host follows the display (120 Hz on ProMotion) and runs uncapped, which relies on TotK's real-time frame step
       patch; without it a game that advances per frame would run twice as fast. */
    setenv("DM_PRESENT_HZ", "60", 0);
    setenv("TOTK_UNCAPPED", "0", 0);
    /* It draws a depth pre-pass, then the colour pass with a LEQUAL test: positions must match bit for bit between the two
       (nvn_mtl.m totk_precise_opts, preserveInvariance). */
    setenv("DM_PRESERVE_INVARIANCE", "1", 0);
    /* Its shader binaries mix GLSLC GPU code versions (1.15 and 1.16 seen first); the graphics layer's measured driver
       table stops at 1.14. The layer reads only three control-section fields (code length, stage, compute group size)
       and stops on implausible values, so a newer layout would show at once. */
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 0);
    runtime_ipc_register("set", settings_handler, NULL, NULL);
    runtime_ipc_register("fsp-srv", filesystem_proxy_handler, NULL, NULL);
    runtime_ipc_register("csrng", random_handler, NULL, NULL);
#else
#if defined(GAME_OT0)
    /* Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
    setenv("DM_POOL_BUFFER_MAX_MIB", "2048", 0);
    setenv("TOTK_UNCAPPED_INTERVAL", "1", 0);
    setenv("OT0_MAX_FPS", "120", 0);
    if (atoi(getenv("OT0_MAX_FPS")) > 30) setenv("DM_PRESENT_INTERVAL", "display", 0);
    /* It draws a depth pre-pass, then the colour pass with a LEQUAL test: positions must match bit for bit between the two
       (nvn_mtl.m totk_precise_opts, preserveInvariance). */
    setenv("DM_PRESERVE_INVARIANCE", "1", 0);
    /* Its shader binaries mix GLSLC GPU code versions (1.15 and 1.16 seen first); the graphics layer's measured driver
       table stops at 1.14. The layer reads only three control-section fields (code length, stage, compute group size)
       and stops on implausible values, so a newer layout would show at once. */
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 0);
    runtime_ipc_register("set", settings_handler, NULL, NULL);
#elif defined(GAME_XC3)
    /* The graphics settings below are inherited from games/by3 and games/ot0, where they were measured; Xenoblade Chronicles 3
       runs with them unchanged.
       Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
    setenv("DM_POOL_BUFFER_MAX_MIB", "2048", 0);
    setenv("TOTK_UNCAPPED_INTERVAL", "1", 0);
    /* CPU load at 30 fps (stage 14, the player's save at Yzana Plains, process CPU over 20 s): the game's main thread waits for
       its worker jobs by yielding in a loop (main+0x1280d70), and the encode-stage thread spins 200 us between packets, while
       replay itself takes about 1.5 ms of the 33 ms frame here. Yield back-off (threads.c) and replay on one thread took the
       process from 90% to 54% with the frames unchanged (33.35 ms, 32.6-34.2). */
    setenv("TOTK_YIELD_BACKOFF", "on", 0);
    setenv("TOTK_RENDER_STREAM", "0", 0);
    /* It draws a depth pre-pass, then the colour pass with a LEQUAL test: positions must match bit for bit between the two
       (nvn_mtl.m totk_precise_opts, preserveInvariance). */
    setenv("DM_PRESERVE_INVARIANCE", "1", 0);
    /* Its shader binaries mix GLSLC GPU code versions (1.15 and 1.16 seen first); the graphics layer's measured driver
       table stops at 1.14. The layer reads only three control-section fields (code length, stage, compute group size)
       and stops on implausible values, so a newer layout would show at once. */
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 0);
    /* GPU paths the graphics layer keeps isolated until their standalone probe passes (nvn_mtl.m gpu_path_on); each was
       probed on this host before it was switched on here (an explicit value in the environment wins):
         TOTK_GPU_MIDCLEAR  probe-gpu-midclear 28.10. (Apple M5): 9,216 checks pass; Xenoblade Chronicles 3 clears with a
                            scissor or a partial mask inside a pass at its first event after the difficulty selection. */
    setenv("TOTK_GPU_MIDCLEAR", "1", 0);
    runtime_ipc_register("set", settings_handler, NULL, NULL);
#elif defined(GAME_PSV)
    /* The graphics settings below are inherited from games/by3 and games/ot0, where they were measured; Xenoblade Chronicles 3
       runs with them unchanged.
       Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
    setenv("DM_POOL_BUFFER_MAX_MIB", "2048", 0);
    setenv("PSV_UNCAPPED_INTERVAL", "1", 0);
    /* It draws a depth pre-pass, then the colour pass with a LEQUAL test: positions must match bit for bit between the two
       (nvn_mtl.m psv_precise_opts, preserveInvariance). */
    setenv("DM_PRESERVE_INVARIANCE", "1", 0);
    /* Its shader binaries mix GLSLC GPU code versions (1.15 and 1.16 seen first); the graphics layer's measured driver
       table stops at 1.14. The layer reads only three control-section fields (code length, stage, compute group size)
       and stops on implausible values, so a newer layout would show at once. */
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 0);
    /* GPU paths the graphics layer keeps isolated until their standalone probe passes (nvn_mtl.m gpu_path_on); each was
       probed on this host before it was switched on here (an explicit value in the environment wins):
         PSV_GPU_MIDCLEAR  probe-gpu-midclear 28.10. (Apple M5): 9,216 checks pass; Xenoblade Chronicles 3 clears with a
                            scissor or a partial mask inside a pass at its first event after the difficulty selection. */
    setenv("PSV_GPU_MIDCLEAR", "1", 0);
    runtime_ipc_register("set", settings_handler, NULL, NULL);
#elif defined(GAME_PLA)
    /* Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
    setenv("DM_POOL_BUFFER_MAX_MIB", "2048", 0);
    /* Present pacing as on the Switch: a 60 Hz base, the game's present interval on top (1 = 60 fps, 2 = 30 fps). The
       TotK host follows the display (120 Hz on ProMotion) and runs uncapped, which relies on TotK's real-time frame step
       patch; without it a game that advances per frame would run twice as fast. */
    setenv("DM_PRESENT_HZ", "60", 0);
    setenv("TOTK_UNCAPPED", "0", 0);
    /* It draws a depth pre-pass, then the colour pass with a LEQUAL test: positions must match bit for bit between the two
       (nvn_mtl.m totk_precise_opts, preserveInvariance). */
    setenv("DM_PRESERVE_INVARIANCE", "1", 0);
    /* Its shader binaries mix GLSLC GPU code versions (1.15 and 1.16 seen first); the graphics layer's measured driver
       table stops at 1.14. The layer reads only three control-section fields (code length, stage, compute group size)
       and stops on implausible values, so a newer layout would show at once. */
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 0);
    runtime_ipc_register("set", settings_handler, NULL, NULL);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    /* Present pacing as on the Switch: a 60 Hz base, the game's present interval on top (1 = 60 fps, 2 = 30 fps). The
       TotK host follows the display (120 Hz on ProMotion) and runs uncapped, which relies on TotK's real-time frame step
       patch; without it a game that advances per frame would run twice as fast (as games/by3). A value the user set wins. */
    setenv("DM_PRESENT_HZ", "60", 0);
    setenv("TOTK_UNCAPPED", "0", 0);
#else
#if defined(GAME_ALC)
    /* By3's game made one 1348 MiB NVN memory pool at start; Astral Chain's pool is measured at boot. The shared
       graphics layer refuses zero-copy GPU buffers above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max).
       A value the user set wins. */
#elif defined(GAME_DREAD)
    /* The defaults below are Bayonetta 3's, kept until Metroid Dread's own needs are measured (stage 3).
       Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
#else
    /* Bayonetta 3 makes one 1348 MiB NVN memory pool at start; the shared graphics layer refuses zero-copy GPU buffers
       above 1 GiB unless told otherwise (nvn_mtl.m pool_buffer_max). A value the user set wins. */
#endif
    setenv("DM_POOL_BUFFER_MAX_MIB", "2048", 0);
    /* Present pacing as on the Switch: a 60 Hz base, the game's present interval on top (1 = 60 fps, 2 = 30 fps). The
       TotK host follows the display (120 Hz on ProMotion) and runs uncapped, which relies on TotK's real-time frame step
       patch; without it a game that advances per frame would run twice as fast. */
#if defined(GAME_XCX)
    const char *limit = getenv("XCX_FPS_LIMIT");
    setenv("DM_PRESENT_HZ", limit && !strcmp(limit, "120") ? "120" : "60", 0);
#else
    setenv("DM_PRESENT_HZ", "60", 0);
#endif
    setenv("TOTK_UNCAPPED", "0", 0);
    /* It draws a depth pre-pass, then the colour pass with a LEQUAL test: positions must match bit for bit between the two
       (nvn_mtl.m totk_precise_opts, preserveInvariance). */
    setenv("DM_PRESERVE_INVARIANCE", "1", 0);
    /* Its shader binaries mix GLSLC GPU code versions (1.15 and 1.16 seen first); the graphics layer's measured driver
       table stops at 1.14. The layer reads only three control-section fields (code length, stage, compute group size)
       and stops on implausible values, so a newer layout would show at once. */
    setenv("DM_NVN_GPU_CODE_MAX_MINOR", "31", 0);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_EOW)
    /* Echoes of Wisdom allocates each depth texture's ZCull save area from its own allocator, which stops on a 0-byte
       request; the graphics layer reports 0 by default (Metal has no ZCull; save / restore are no-ops). */
    setenv("DM_NVN_ZCULL_STORAGE", "256", 0);
    /* The pipeline warm-up holds the first frame until its first list is built; EoW's holds everything collected (5 s of
       black window after some play). Start the title after at most 1.5 s; the rest finishes in the background. */
    setenv("DM_WARM_TITLE_WAIT_MS", "1500", 0);
#else
#if defined(GAME_ACNH)
    setenv("TOTK_GPU_MIDCLEAR", "1", 0);
    setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 0);
    setenv("TOTK_GPU_WIDEN", "1", 0);
    setenv("TOTK_GPU_BLOCKRT", "1", 0);
#endif
#endif
    runtime_ipc_register("set", settings_handler, NULL, NULL);
#endif
#endif
    runtime_ipc_register("bsd:u", bsd_handler, NULL, NULL);
#if defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
    runtime_ipc_register("bsd:s", bsd_handler, NULL, NULL);
#elif defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW)
#elif defined(GAME_XCX)
    /* XCX selects the system endpoint of the same BSD protocol. Both remain
       strictly offline: no host sockets, routes or network access. */
    runtime_ipc_register("bsd:s", bsd_handler, NULL, NULL);
#else
#if defined(GAME_ACNH)
    runtime_ipc_register("friend:u", generic_service_creator, NULL, NULL);
    runtime_ipc_register("bcat:u", generic_service_creator, NULL, NULL);
    runtime_ipc_register("bcat:a", generic_service_creator, NULL, NULL);
    runtime_ipc_register("bcat:m", generic_service_creator, NULL, NULL);
    runtime_ipc_register("ldn:u", generic_service_creator, NULL, NULL);
    runtime_ipc_register("nfp:user", generic_service_creator, NULL, NULL);
#endif
#endif
#endif
#endif
}
