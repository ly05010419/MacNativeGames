/* Unit test for MacNativeGames' own 1.4.3 cheats (runtime/cheats_mng.h, written by scripts/make_mng_cheats.py), run by
   the real interpreter (runtime/cheat_vm.c) against a small copy of the game's memory as 1.4.3 lays it out (the
   GameData manager behind main+0x3ad66b0, the player behind the list at main+0x3ada4e0, the code words the cheats
   change; built with GAME_TOTK2, the Nintendo Switch 2 Edition's: main+0x3c21540, main+0x3c253c0 and its code words,
   make_mng_cheats.py BUILDS). Checks what each cheat writes, that the add-item cheats add once, never twice and never past the slot
   count, and that nothing is written when the layout is not 1.4.3's (another build's code word, a missing player, a
   component that is not the effect). Prints one JSON line; exit 1 on failure. */
#include "cheat_vm.h"
#include "cheats_mng.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

enum { MAIN_SIZE = 0x3d00000, HEAP_SIZE = 0x400000 };
#if defined(GAME_TOTK2)
enum { GAMEDATA_AT = 0x3c21540, PLAYER_AT = 0x3c253c0 };
#else
enum { GAMEDATA_AT = 0x3ad66b0, PLAYER_AT = 0x3ada4e0 };
#endif
static uint8_t *main_mem, *heap;
static size_t heap_used;
static int inside(uint64_t a, unsigned n, const uint8_t *b, size_t size) { return a >= (uintptr_t)b && a - (uintptr_t)b + n <= size; }
static int ok_addr(uint64_t a, unsigned n) { return inside(a, n, main_mem, MAIN_SIZE) || inside(a, n, heap, HEAP_SIZE); }
static int rd(void *ctx, uint64_t a, void *out, unsigned n) { (void)ctx; if (!ok_addr(a, n)) return 0; memcpy(out, (void *)(uintptr_t)a, n); return 1; }
static int wr(void *ctx, uint64_t a, const void *in, unsigned n) { (void)ctx; if (!ok_addr(a, n)) return 0; memcpy((void *)(uintptr_t)a, in, n); return 1; }
static uint8_t *alloc(size_t n) { uint8_t *p = heap + heap_used; heap_used += (n + 15) & ~(size_t)15; if (heap_used > HEAP_SIZE) { fprintf(stderr, "heap\n"); exit(2); } return p; }
static void p64(void *at, uint64_t v) { memcpy(at, &v, 8); }
static void p32(void *at, uint32_t v) { memcpy(at, &v, 4); }
static uint32_t g32(const void *at) { uint32_t v; memcpy(&v, at, 4); return v; }
static float gf(const void *at) { float v; memcpy(&v, at, 4); return v; }

/* GameData tables (counts and places as in 1.4.3's GameDataList) */
static uint8_t *mgr, *bools, *ints, *floats, *intarrays, *str64arrays, *pc, *actor, *parts, *effect, *life, *prop;
static uint8_t *array_data(uint8_t *table, unsigned place, unsigned stride, unsigned ptr_at, size_t size) {
    uint8_t *d = alloc(size);
    p64(table + place * stride + ptr_at, (uintptr_t)d);
    return d;
}
static uint8_t *intarray(unsigned place, unsigned n) { return array_data(intarrays, place, 0x40, 0x28, n * 4); }
static uint8_t *names(unsigned place, unsigned n) { return array_data(str64arrays, place, 0x90, 0x78, n * 0x50); }
static void name_put(uint8_t *list, unsigned k, const char *s) { memset(list + k * 0x50 + 0xc, 0, 0x40); memcpy(list + k * 0x50 + 0xc, s, strlen(s)); }
static const char *name_at(const uint8_t *list, unsigned k) { return (const char *)list + k * 0x50 + 0xc; }
static unsigned count_name(const uint8_t *list, unsigned n, const char *s) { unsigned c = 0; for (unsigned k = 0; k < n; k++) c += !strcmp(name_at(list, k), s); return c; }

static uint8_t *weapon_slots, *bow_slots, *shield_slots, *materials, *devices, *weapon_life, *weapons, *armor;
/* the three Autobuild totals, the AutoBuilder debit, the three SmallDungeon calls */
#if defined(GAME_TOTK2)
static const uint32_t retail[][2] = {{0x6a6684, 0xb9404808}, {0x6a6734, 0xb9404808}, {0x1dc3264, 0xb9404808}, {0x1dbeb94, 0x940de2f6},
                                     {0x1d7c610, 0x979270b4}, {0x2226d64, 0x977fc6df}, {0x7c6068, 0x97e94a1e}};
#else
static const uint32_t retail[][2] = {{0x81ad78, 0xb9404808}, {0x81ae20, 0xb9404808}, {0x1d40bf4, 0xb9404808}, {0x1d3c52c, 0x940d7c8a},
                                     {0x1d015fc, 0x979f26e9}, {0x2181600, 0x978d26e8}, {0x7113d4, 0x97f6e773}};
#endif
#define AT(i) (main_mem + retail[i][0])
static void world(void) {
    memset(main_mem, 0, MAIN_SIZE); memset(heap, 0, HEAP_SIZE); heap_used = 0;
    mgr = alloc(0x800);
    p64(main_mem + GAMEDATA_AT, (uintptr_t)mgr);
    p64(mgr + 0x18, (uintptr_t)(bools = alloc(21414 * 0x18)));
    p64(mgr + 0xd8, (uintptr_t)(ints = alloc(5675 * 0x28)));
    p64(mgr + 0x198, (uintptr_t)(floats = alloc(56 * 0x28)));
    p64(mgr + 0x138, (uintptr_t)(intarrays = alloc(589 * 0x40)));
    p64(mgr + 0x678, (uintptr_t)(str64arrays = alloc(281 * 0x90)));
    p32(ints + 4190 * 0x28 + 0x1c, 75000);
    p32(ints + 4198 * 0x28 + 0x1c, 12);
    weapon_slots = intarray(82, 2); p32(weapon_slots, 8);
    bow_slots = intarray(53, 2); p32(bow_slots, 5);
    shield_slots = intarray(70, 2); p32(shield_slots, 4);
    materials = intarray(61, 510); memset(materials, 0xff, 510 * 4); p32(materials, 5); p32(materials + 4, 999); p32(materials + 8, 0);
    devices = intarray(71, 60); memset(devices, 0xff, 60 * 4); p32(devices + 4 * 59, 12);
    weapon_life = intarray(79, 40); memset(weapon_life, 0xff, 40 * 4); intarray(51, 28); intarray(68, 40);
    weapons = names(22, 40); name_put(weapons, 0, "Weapon_Sword_077"); name_put(weapons, 2, "Weapon_Sword_001");
    names(12, 28); names(18, 40);
    armor = names(9, 300); name_put(armor, 0, "Armor_061_Head");
    for (unsigned i = 0; i < sizeof retail / sizeof *retail; i++) p32(main_mem + retail[i][0], retail[i][1]);
    /* the player */
    pc = alloc(0xc00); actor = alloc(0x800); parts = alloc(0x400); effect = alloc(0x300); life = alloc(0x1900); prop = alloc(0x10);
    p64(main_mem + PLAYER_AT, (uintptr_t)(pc + 0x910));
    p64(pc + 0x910, (uintptr_t)(main_mem + PLAYER_AT));
    p64(pc + 0x8f8, (uintptr_t)pc);
    p64(pc + 0x18, (uintptr_t)actor);
    p64(actor + 0x228, (uintptr_t)parts);
    p64(parts + 0x160, (uintptr_t)effect);
    p64(parts + 0x2f8, (uintptr_t)life);
    p32(effect + 0x178, 0x65f40000); p32(effect + 0x1ac, 0x9a88e165); p64(effect + 0x18, (uintptr_t)actor);
    p64(life + 0x18, (uintptr_t)actor); p64(life + 0x1838, (uintptr_t)prop); p32(prop + 8, 12);
}

static Cheat cs[64];
static int ncs;
static uint64_t saved[64][16];
static int find(const char *name) { for (int k = 0; k < ncs; k++) if (!strcmp(cs[k].name, name)) return k; fprintf(stderr, "no cheat %s\n", name); exit(2); }
static int run(const char *name) {
    int k = find(name);
    CheatEnv env = {.base = {(uintptr_t)main_mem, (uintptr_t)heap, 0, 0}, .read = rd, .write = wr, .saved = saved[k]};
    char err[160] = "";
    int r = cheat_run(&cs[k], &env, err, sizeof err);
    CHECK(r == 1 || !err[0], "%s: %s", name, err);
    return r;
}

int main(void) {
    main_mem = calloc(1, MAIN_SIZE); heap = calloc(1, HEAP_SIZE);
    char perr[128];
    ncs = cheat_parse(mng_cheats_text, cs, 64, perr, sizeof perr);
    CHECK(ncs > 0, "parse: %s", perr);
    for (int k = 0; k < ncs; k++) {   /* every instruction has a known length, and every name has a Chinese one */
        unsigned i = 0, len;
        while (i < cs[k].n && (len = cheat_insn_len(cs[k].w, cs[k].n, i))) i += len;
        CHECK(i == cs[k].n, "%s: malformed at word %u", cs[k].name, i);
        int zh = 0;
        for (size_t j = 0; j < sizeof mng_cheat_names_zh / sizeof *mng_cheat_names_zh; j++) zh += !strcmp(mng_cheat_names_zh[j].name, cs[k].name);
        CHECK(zh == 1, "%s: %d Chinese names", cs[k].name, zh);
    }

    world();
    run("MNG: Rupees 999999"); CHECK(g32(ints + 4190 * 0x28 + 0x1c) == 999999, "rupees");
    run("MNG: Max Hearts 40"); CHECK(g32(ints + 4198 * 0x28 + 0x1c) == 160 && g32(prop + 8) == 160, "hearts");
    run("MNG: Max Stamina (3 Wheels)"); CHECK(gf(floats + 36 * 0x28 + 0x1c) == 3000.0f, "stamina");
    run("MNG: Max Battery"); CHECK(gf(floats + 35 * 0x28 + 0x1c) == 48000.0f, "battery");
    run("MNG: Weapon Slots 20"); run("MNG: Bow Slots 14"); run("MNG: Shield Slots 20");
    CHECK(g32(weapon_slots) == 20 && g32(bow_slots) == 14 && g32(shield_slots) == 20, "slots");
    run("MNG: All Materials 999");
    CHECK(g32(materials) == 999 && g32(materials + 4) == 999 && g32(materials + 8) == 999 && g32(materials + 12) == 0xffffffff &&
          g32(materials + 4 * 509) == 0xffffffff, "materials");
    run("MNG: All Zonai Devices 999"); CHECK(g32(devices + 4 * 59) == 999 && g32(devices) == 0xffffffff, "devices");
    run("MNG: Attack Up Lv3 (30 min)"); CHECK(g32(effect + 0x154) == 14 && g32(effect + 0x158) == 3 && gf(effect + 0x15c) == 54000.0f, "attack");
    run("MNG: Defense Up Lv3 (30 min)"); CHECK(g32(effect + 0x154) == 26 && g32(effect + 0x158) == 3, "defence");
    const struct { uint32_t type, level; } meals[] = {{1, 2}, {3, 2}, {14, 3}, {43, 3}, {0, 0}, {50, 0}};
    for (size_t i = 0; i < sizeof meals / sizeof *meals; i++) {
        p32(effect + 0x154, meals[i].type); p32(effect + 0x158, meals[i].type ? 1 : 0); p32(effect + 0x15c, 0);
        run("MNG: Current Meal Effect Top Level (30 min)");
        uint32_t want = meals[i].level ? meals[i].level : (meals[i].type ? 1 : 0);
        CHECK(g32(effect + 0x158) == want && (gf(effect + 0x15c) == 54000.0f) == (meals[i].level != 0), "meal type %u", meals[i].type);
    }

    /* add once, into the first empty place below the slot count, with its life */
    p32(weapon_slots, 8);
    run("MNG: Add Master Sword");
    CHECK(!strcmp(name_at(weapons, 1), "Weapon_Sword_070") && g32(weapon_life + 4) == 40 && count_name(weapons, 40, "Weapon_Sword_070") == 1, "sword added");
    name_put(weapons, 1, ""); run("MNG: Add Master Sword");
    CHECK(count_name(weapons, 40, "Weapon_Sword_070") == 0, "sword: once per switch-on");
    memset(saved[find("MNG: Add Master Sword")], 0, sizeof saved[0]);
    name_put(weapons, 5, "Weapon_Sword_070"); run("MNG: Add Master Sword");
    CHECK(count_name(weapons, 40, "Weapon_Sword_070") == 1, "sword: not twice");
    world(); p32(weapon_slots, 3); name_put(weapons, 1, "Weapon_Sword_002");
    run("MNG: Add Master Sword");
    CHECK(count_name(weapons, 40, "Weapon_Sword_070") == 0, "sword: no room in 3 slots, none past them");
    run("MNG: Add Armor Set 1");
    CHECK(count_name(armor, 300, "Armor_061_Head") == 1 && count_name(armor, 300, "Armor_1040_Head") == 1 &&
          count_name(armor, 300, "Armor_1050_Head") == 1 && count_name(armor, 300, "Armor_1050_Upper") == 0 && !strcmp(name_at(armor, 1), "Armor_1040_Head"), "armour set");

    /* code: only over the retail words; another build's word stays */
    run("MNG: Autobuild Without Zonaite");
    CHECK(g32(AT(0)) == 0x2a1f03e8 && g32(AT(1)) == 0x2a1f03e8 && g32(AT(2)) == 0x2a1f03e8 && g32(AT(3)) == 0xd503201f, "autobuild");
    run("MNG: Zonai Devices and Autobuild in Shrines");
    CHECK(g32(AT(4)) == 0x2a1f03e0 && g32(AT(5)) == 0x2a1f03e0 && g32(AT(6)) == 0x2a1f03e0 && bools[11091 * 0x18 + 0x16] == 1, "shrine");
    world(); p32(AT(0), 0x12345678);
    run("MNG: Autobuild Without Zonaite");
    CHECK(g32(AT(0)) == 0x12345678 && g32(AT(1)) == 0x2a1f03e8, "another build's word stays");

    /* no player, or not the effect: nothing written */
    world(); p64(main_mem + PLAYER_AT, (uintptr_t)(main_mem + PLAYER_AT));
    run("MNG: Attack Up Lv3 (30 min)"); run("MNG: Max Hearts 40");
    CHECK(g32(effect + 0x154) == 0 && g32(prop + 8) == 12 && g32(ints + 4198 * 0x28 + 0x1c) == 160, "empty list: the player untouched");
    world(); p32(effect + 0x1ac, 0);
    run("MNG: Attack Up Lv3 (30 min)"); CHECK(g32(effect + 0x154) == 0, "not the effect component");
    world(); p64(life + 0x18, 0);
    run("MNG: Max Hearts 40"); CHECK(g32(prop + 8) == 12, "life component of another actor");
    world(); p64(main_mem + GAMEDATA_AT, 0);
    CHECK(run("MNG: Rupees 999999") == 0, "no GameData yet: a quiet failure");

    printf("{\"probe\":\"mng-cheats\",\"build\":\"%s\",\"cheats\":%d,\"checks\":%d,\"failures\":%d}\n", MNG_CHEATS_BID, ncs, checks, failures);
    return failures ? 1 : 0;
}
