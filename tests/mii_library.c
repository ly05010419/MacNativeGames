/* tests/test_mii_library.py: what the game's own runtime_override() does when the game asks nn::mii for a random Mii.
   The functions of the Mii library in the game's files are stand-ins here: they note what they are given and in what order. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *runtime_override(const char *name);
void runtime_fail(const char *message) { printf("stopped: %s\n", message); exit(3); }
static void need(int ok, const char *what) { if (!ok) { printf("not so: %s\n", what); exit(1); } }

enum { STORE = 0x44, CHAR_INFO = 0x58 };
static const int32_t asked[3] = {3, 2, 3};   /* any age, gender and race: what Mario Kart 8 Deluxe asks for (main+0x3e141c) */
static const uint8_t *util, *store; static char calls[8];
static void call(char c) { need(strlen(calls) < 7, "each function of the library is called once"); calls[strlen(calls)] = c; }
static void util_new(uint8_t *u) { call('u'); util = u; u[0] = 0x75; }
static void util_end(const uint8_t *u) { call('e'); need(u == util, "the library's helper ends as the object it began as"); }
static void store_random(uint8_t *s, const uint8_t *u, const int32_t *desc) {
    call('r'); store = s;
    need(u == util && u[0] == 0x75, "the library's helper is ready before the Mii is made");
    need(desc == asked, "the library gets the age, gender and race the game asked for");
    for (int i = 0; i < STORE; i++) { need(!s[i], "the library fills a clean Mii"); s[i] = (uint8_t)(i + 1); }
}
static void char_from_store(uint8_t *out, const uint8_t *s) {
    call('c'); need(s == store && s[0] == 1 && s[STORE - 1] == STORE, "the Mii the library made is the one the game gets");
    for (int i = 0; i < CHAR_INFO; i++) out[i] = (uint8_t)(0xa0 + i);
}
void *runtime_symbol(const char *name) {
    static const struct { const char *name; void *fn; } library[] = {
        {"_ZN2nn3mii6detail11UtilityImplC1Ev", util_new}, {"_ZN2nn3mii6detail11UtilityImplD1Ev", util_end},
        {"_ZN2nn3mii6detail12StoreDataRaw11BuildRandomEPNS1_11UtilityImplERKNS0_10RandomDescE", store_random},
        {"_ZN2nn3mii6detail11CharInfoRaw19SetFromStoreDataRawERKNS1_12StoreDataRawE", char_from_store}};
    for (unsigned i = 0; i < sizeof library / sizeof *library; i++) if (!strcmp(name, library[i].name)) return library[i].fn;
    return NULL;
}

int main(void) {
    static _Alignas(16) uint8_t db[0x400]; uint8_t out[CHAR_INFO + 8], id[16], again[16];
    uint32_t (*initialize)(void *) = runtime_override("_ZN2nn3mii8Database10InitializeEv");
    uint32_t (*random)(void *, void *, const void *) = runtime_override("_ZN2nn3mii8Database11BuildRandomEPNS0_8CharInfoERKNS0_10RandomDescE");
    void (*author)(uint8_t *) = runtime_override("_ZN2nn8settings6system14GetMiiAuthorIdEPNS_4util4UuidE");
    if (!random) { puts("not answered"); return 0; }
    if (initialize) need(!initialize(db), "the Mii database opens");
    memset(out, 0x55, sizeof out);
    uint32_t result = random(db, out, asked);
    need(!strcmp(calls, "urce"), "the library in the game's files makes the Mii, whole");
    need(!result, "the game hears that it is there");
    for (int i = 0; i < CHAR_INFO; i++) need(out[i] == (uint8_t)(0xa0 + i), "the game gets the library's Mii unchanged");
    for (int i = CHAR_INFO; i < (int)sizeof out; i++) need(out[i] == 0x55, "nothing after the Mii is written");
    /* the library stamps the console's author id into it (nn::mii::detail::GetDeviceId), which is a service here */
    need(author != NULL, "the console's Mii author id is answered");
    author(id); author(again);
    need(!memcmp(id, again, 16) && id[6] >> 4 == 4 && (id[8] & 0xc0) == 0x80, "one version-4 id for this console");
    puts("made by the library");
    return 0;
}
