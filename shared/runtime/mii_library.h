/* Miis made by the game's own SDK. It carries the Mii library that the console's mii:e service runs (nn::mii::detail: the
   six defaults, the random generator, the reader of the 3DS format, the rules a Mii must keep), so the host runs that code
   on the game's thread as the service would in its own process: a StoreData first, then the CharInfo from it. Nothing is
   made up here.

   Mario Kart 8 Deluxe used to make its random Miis itself, from a table of the values each field may have. One number in it
   was wrong (the library's last eyebrow is 23, the table's was 24), so the library refused one random Mii in 25. The game
   asks for them for the title's demo race and never looks whether the head was built: a player's game ended there after ten
   minutes (December 2026, crash 851). tests/test_mii_library.py. */
#pragma once
#include "runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static inline void *mii_fn(const char *name) { void *p = runtime_symbol(name); if (!p) { fprintf(stderr, "[mii] %s missing\n", name); runtime_fail("Mii library function missing from the SDK"); } return p; }
typedef struct { _Alignas(16) uint8_t b[0x200]; } MiiScratch;   /* UtilityImpl, StoreDataRaw (0x44 bytes) */
static inline void mii_util(MiiScratch *u) { memset(u, 0, sizeof *u); ((void (*)(void *))mii_fn("_ZN2nn3mii6detail11UtilityImplC1Ev"))(u->b); }
static inline void mii_util_done(MiiScratch *u) { ((void (*)(void *))mii_fn("_ZN2nn3mii6detail11UtilityImplD1Ev"))(u->b); }
static inline void mii_char_from_store(void *out, const MiiScratch *store) {
    ((void (*)(void *, const void *))mii_fn("_ZN2nn3mii6detail11CharInfoRaw19SetFromStoreDataRawERKNS1_12StoreDataRawE"))(out, store->b);
}
/* nn::mii::Database::BuildRandom(CharInfo *, const RandomDesc &): the age, gender and race the game asks for go to the library. */
static inline uint32_t mii_build_random(void *db, void *out, const void *desc) {
    (void)db; if (!out || !desc) runtime_fail("nn::mii::Database::BuildRandom arguments");
    MiiScratch u, s; mii_util(&u); memset(&s, 0, sizeof s);
    ((void (*)(void *, void *, const void *))mii_fn("_ZN2nn3mii6detail12StoreDataRaw11BuildRandomEPNS1_11UtilityImplERKNS0_10RandomDescE"))(s.b, u.b, desc);
    mii_char_from_store(out, &s); mii_util_done(&u); return 0;
}
/* nn::settings::system::GetMiiAuthorId, the console's Mii author id (set:sys), which the library stamps into every Mii it
   builds: one fixed version-4 UUID for this host. */
static inline void mii_author_id(uint8_t *uuid) {
    static const uint8_t id[16] = {0x4d, 0x61, 0x63, 0x4e, 0x61, 0x74, 0x69, 0x76, 0x65, 0x47, 0x61, 0x6d, 0x65, 0x73, 0x53, 0x42};
    if (!uuid) runtime_fail("GetMiiAuthorId output pointer");
    memcpy(uuid, id, 16); uuid[6] = (uint8_t)((uuid[6] & 0x0f) | 0x40); uuid[8] = (uint8_t)((uuid[8] & 0x3f) | 0x80);
}
