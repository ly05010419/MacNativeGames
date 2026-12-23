/* Mario Kart 8 Deluxe: the console's Mii database and Mii parts, which the host does not ship.

   The Mii database (nn::mii::Database, its public methods replaced): a console with no Mii of its own (nothing in the
   database: no index, nothing to update) that still has the six default Miis every console has. The game lists those
   at boot with Get(..., 6, SourceFlag Default) to build a head for each. They are written below: values the library in
   the game's files accepts (CharInfoAccessor::IsValid, which the game asks before it builds a head) and a create id with
   the UUID version 4 and variant bits that is fixed, so a choice saved in the game finds the same Mii next time. For the
   title's demo race the game asks BuildRandom: that library makes those Miis itself (mii_library.h). The Mii editor
   (AppendMii) is not available: cancelled.
   Found in nxnative's notes on this game (games/mk8d/runtime/games/0100152000022000/README.md, "Miis"); this file is
   the Zelda-line runtime's own (games/mk8dx CHANGELOG.md, "Miis").

   The Mii parts (system data MiiModel, 0100000000000802): see mii_model.c. */
#include "mii_host.h"
#ifndef MII_HOST_TEST
#include "runtime.h"
#include "mii_library.h"
#endif
#include <stdio.h>
#include <string.h>

#define R_MII_NOT_FOUND ((1u << 9) | 126u)       /* nn::mii: not in the database */
#define R_MII_CANCELLED ((67u << 9) | 126u)     /* nn::mii: the applet was closed without a Mii */

/* The six default Miis: three men, then three women, in the console's default face (the same parameters as the
   console's built-in defaults' kinds: hair, eyes, brows and mouth per gender), colours as Switch common colours. */
static const uint8_t default_face[2][MII_FIELDS] = {
    /* font fav gen hgt bld typ reg | face col wrk mk | hair col flip | eye col scl asp rot x y | brow col scl asp rot x y |
       nose scl y | mouth col scl asp y | beard col typ | mus scl y | glass col scl y | mole scl x y */
    {0, 0, 0, 64, 64, 0, 0,  0, 0, 0, 0,  33, 1, 0,  2, 8, 4, 3, 4, 2, 12,  6, 1, 4, 3, 6, 2, 10,
     1, 4, 9,  23, 19, 4, 3, 13,  1, 0,  0, 4, 10,  0, 8, 4, 10,  0, 4, 2, 20},
    {0, 0, 1, 64, 64, 0, 0,  0, 0, 0, 0,  12, 1, 0,  4, 8, 4, 3, 3, 2, 12,  0, 1, 4, 3, 6, 2, 10,
     1, 4, 9,  1, 19, 4, 3, 13,  1, 0,  0, 4, 10,  0, 8, 4, 10,  0, 4, 2, 20},
};
static const uint8_t default_favorite[MII_DEFAULTS] = {0, 4, 8, 1, 5, 10};

static void put_name(MiiCharInfo *c, const char *ascii) {
    memset(c->name, 0, sizeof c->name);
    for (unsigned i = 0; ascii[i] && i < 10; i++) c->name[i] = (uint16_t)(unsigned char)ascii[i];
}
static void version4(uint8_t id[16]) { id[6] = (uint8_t)((id[6] & 0x0f) | 0x40); id[8] = (uint8_t)((id[8] & 0x3f) | 0x80); }

void mii_default(MiiCharInfo *out, unsigned index) {
    memset(out, 0, sizeof *out);
    unsigned gender = index >= MII_DEFAULTS / 2;
    memcpy(out->f, default_face[gender], MII_FIELDS);
    out->f[MII_FAVORITE_COLOR] = default_favorite[index % MII_DEFAULTS];
    /* A fixed id per default Mii: "MK8DXdefaultMii" and the index, with the version 4 and variant bits. */
    static const char seed[] = "MK8DXdefaultMii";
    memcpy(out->create_id, seed, 15); out->create_id[15] = (uint8_t)index; version4(out->create_id);
    put_name(out, "no name");
}

int mii_database_get(MiiCharInfoElement *out, int count, int source_flag) {
    int n = 0;
    /* SourceFlag 1: the console's database (empty here); 2: the default Miis. */
    if (source_flag & 2) for (unsigned i = 0; i < MII_DEFAULTS && n < count; i++, n++) {
        if (out) { mii_default(&out[n].info, i); out[n].source = 1; }
    }
    return n;
}
#ifndef MII_HOST_TEST
/* ---------- nn::mii::Database (the object's first word marks it initialized; the rest is not touched) ---------- */
#define DB_MAGIC 0x4d4b384458444231ULL   /* "MK8DXDB1" */
static void db_construct(uint64_t *self) { if (!self) runtime_fail("mii database object"); *self = 0; }
static void db_destruct(uint64_t *self) { (void)self; }
static uint32_t db_initialize(uint64_t *self) {
    if (!self) runtime_fail("mii database object");
    *self = DB_MAGIC; fprintf(stderr, "[mk8dx] Mii database: none of the console's own Miis, the six default Miis\n");
    return 0;
}
static void db_finalize(uint64_t *self) { if (self) *self = 0; }
static void need_db(const uint64_t *self, const char *what) {
    if (!self || *self != DB_MAGIC) { fprintf(stderr, "[mk8dx] Mii database: %s before Initialize\n", what); runtime_fail("mii database used uninitialized"); }
}
static uint32_t db_get(uint64_t *self, int *out_count, MiiCharInfoElement *out, int count, int source_flag) {
    need_db(self, "Get");
    if (count < 0 || (count && !out)) runtime_fail("mii Get arguments");
    int n = mii_database_get(out, count, source_flag);
    if (out_count) *out_count = n;
    return 0;
}
static uint32_t db_build_random(uint64_t *self, MiiCharInfo *out, const void *desc) { need_db(self, "BuildRandom"); return mii_build_random(self, out, desc); }
/* The database is empty: no Mii to update, no index for one. */
static uint32_t db_update_latest(const uint64_t *self, MiiCharInfo *info, int source_flag) { need_db(self, "UpdateLatest"); (void)info; (void)source_flag; return R_MII_NOT_FOUND; }
static uint32_t db_get_index(const uint64_t *self, int *out, const MiiCharInfo *info) { need_db(self, "GetIndex"); (void)out; (void)info; return R_MII_NOT_FOUND; }
static unsigned char db_full(const uint64_t *self) { need_db(self, "IsFullDatabase"); return 0; }
static uint32_t append_mii(int *index) { (void)index; fprintf(stderr, "[mk8dx] Mii editor: not available on this host (cancelled)\n"); return R_MII_CANCELLED; }

void *runtime_mii_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
        {"_ZN2nn3mii8DatabaseC1Ev", db_construct}, {"_ZN2nn3mii8DatabaseD1Ev", db_destruct},
        {"_ZN2nn3mii8Database10InitializeEv", db_initialize}, {"_ZN2nn3mii8Database8FinalizeEv", db_finalize},
        {"_ZN2nn3mii8Database3GetEPiPNS0_15CharInfoElementEii", db_get},
        {"_ZN2nn3mii8Database11BuildRandomEPNS0_8CharInfoERKNS0_10RandomDescE", db_build_random},
        {"_ZNK2nn3mii8Database12UpdateLatestEPNS0_8CharInfoEi", db_update_latest},
        {"_ZNK2nn3mii8Database8GetIndexEPiRKNS0_8CharInfoE", db_get_index},
        {"_ZNK2nn3mii8Database14IsFullDatabaseEv", db_full},
        {"_ZN2nn3mii9AppendMiiEPi", append_mii},
        {"_ZN2nn8settings6system14GetMiiAuthorIdEPNS_4util4UuidE", mii_author_id},
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
#endif   /* MII_HOST_TEST */
