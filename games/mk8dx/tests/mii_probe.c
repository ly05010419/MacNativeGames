/* Mario Kart 8 Deluxe host pieces without the game (tests/test_mk8dx.py): the Mii database's CharInfo (runtime/mii_host.c,
   built with MII_HOST_TEST) and the add-on content mount cache (runtime/romfs_work_size.h).
   usage: mii_probe <folder with the add-on content's two files> */
#include "../runtime/mii_host.h"
#include "../runtime/romfs_work_size.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* The rules of the library in the game's files (4.0.1, nn::mii::detail::CharInfoRaw::Verify, sdk+0x1b68c8) for each field
   in CharInfo order after the nickname, read from its code. The six default Miis below are written by hand, so they are
   held against them; random Miis are the library's own (tests/test_mii_library.py). */
static const struct { uint8_t lo, hi; } rule[MII_FIELDS] = {
    {0, 3},   /* font_region */      {0, 11},  /* favorite_color */   {0, 1},   /* gender */
    {0, 127}, /* height */           {0, 127}, /* build */            {0, 1},   /* type */
    {0, 3},   /* region_move */      {0, 11},  /* faceline_type */    {0, 9},   /* faceline_color */
    {0, 11},  /* faceline_wrinkle */ {0, 11},  /* faceline_make */    {0, 131}, /* hair_type */
    {0, 99},  /* hair_color */       {0, 1},   /* hair_flip */        {0, 59},  /* eye_type */
    {0, 99},  /* eye_color */        {0, 7},   /* eye_scale */        {0, 6},   /* eye_aspect */
    {0, 7},   /* eye_rotate */       {0, 12},  /* eye_x */            {0, 18},  /* eye_y */
    {0, 23},  /* eyebrow_type */     {0, 99},  /* eyebrow_color */    {0, 8},   /* eyebrow_scale */
    {0, 6},   /* eyebrow_aspect */   {0, 11},  /* eyebrow_rotate */   {0, 12},  /* eyebrow_x */
    {3, 18},  /* eyebrow_y */        {0, 17},  /* nose_type */        {0, 8},   /* nose_scale */
    {0, 18},  /* nose_y */           {0, 35},  /* mouth_type */       {0, 99},  /* mouth_color */
    {0, 8},   /* mouth_scale */      {0, 6},   /* mouth_aspect */     {0, 18},  /* mouth_y */
    {0, 99},  /* beard_color */      {0, 5},   /* beard_type */       {0, 5},   /* mustache_type */
    {0, 8},   /* mustache_scale */   {0, 16},  /* mustache_y */       {0, 19},  /* glasses_type */
    {0, 99},  /* glasses_color */    {0, 7},   /* glasses_scale */    {0, 20},  /* glasses_y */
    {0, 1},   /* mole_type */        {0, 8},   /* mole_scale */       {0, 16},  /* mole_x */
    {0, 30},  /* mole_y */
};
static int valid(const MiiCharInfo *c) {
    if (!c->name[0]) return 0;
    for (unsigned i = 0; i < MII_FIELDS; i++) if (c->f[i] < rule[i].lo || c->f[i] > rule[i].hi) return 0;
    return (c->create_id[6] >> 4) == 4 && (c->create_id[8] & 0xc0) == 0x80 && !c->pad;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    /* The six default Miis: valid, three men then three women, a fixed id each, all different. */
    MiiCharInfo d[MII_DEFAULTS], again;
    for (unsigned i = 0; i < MII_DEFAULTS; i++) {
        mii_default(&d[i], i);
        CHECK(valid(&d[i]), "default Mii %u not valid", i);
        CHECK(d[i].f[MII_GENDER] == (i >= 3), "default Mii %u gender %u", i, d[i].f[MII_GENDER]);
        mii_default(&again, i);
        CHECK(!memcmp(&again, &d[i], sizeof again), "default Mii %u differs between calls (a saved choice must find it again)", i);
        for (unsigned j = 0; j < i; j++) CHECK(memcmp(d[i].create_id, d[j].create_id, 16), "default Miis %u and %u share an id", i, j);
        CHECK(d[i].name[0] == 'n' && d[i].name[7] == 0 && d[i].name[10] == 0, "default Mii %u nickname", i);
    }
    /* A field out of range or an id without the version bits is refused (the check is not vacuous). */
    MiiCharInfo bad = d[0]; bad.f[MII_FAVORITE_COLOR] = 12; CHECK(!valid(&bad), "favorite colour 12 accepted");
    bad = d[0]; bad.f[27] = 2; CHECK(!valid(&bad), "eyebrow_y 2 accepted");
    bad = d[0]; bad.create_id[6] &= 0x0f; CHECK(!valid(&bad), "create id without version 4 accepted");
    bad = d[0]; bad.name[0] = 0; CHECK(!valid(&bad), "empty nickname accepted");
    /* Database::Get: the console's own database is empty; the defaults come with SourceFlag 2, as many as asked for. */
    MiiCharInfoElement e[8]; memset(e, 0xee, sizeof e);
    CHECK(mii_database_get(e, 100, 1) == 0, "the database is not empty");
    CHECK(mii_database_get(e, 8, 2) == 6 && e[5].source == 1 && !memcmp(&e[5].info, &d[5], sizeof d[5]), "Get(.., 6, Default)");
    CHECK(mii_database_get(e, 4, 3) == 4, "Get stops at the count asked for");
    /* The add-on content cache: the two files of the Booster Course Pass's data (contents.dat, version.txt) take 0x88
       bytes of RomFS working memory, the size the game's 0x3130-byte heap leaves room for. */
    uint64_t w = romfs_work_size(argv[1]);
    CHECK(w == 0x88, "add-on content cache %#llx, want 0x88", (unsigned long long)w);
    CHECK(romfs_buckets(1) == 3 && romfs_buckets(5) == 5 && romfs_buckets(6) == 7 && romfs_buckets(19) == 19 && romfs_buckets(20) == 23,
          "RomFS builder bucket counts");
    if (fails) return 1;
    printf("{\"status\":\"pass\",\"probe\":\"mii\",\"scope\":\"the default Miis' values and ids, Database::Get, add-on content cache 0x88\"}\n");
    return 0;
}
