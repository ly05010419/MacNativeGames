/* Test Ocarina of Time's aim reader (games/oot/runtime/oot_bow_state.h) on a fake guest memory: the path from the scene to
   Link's player object (both age lists), the ranged item in equipment slot 3, the action states that are and are not an aim,
   every way the path can be missing, wrong or stale, and the rule that lets R2 take an effect only when every part agrees. */
#include "../games/oot/runtime/oot_bow_state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static void expect(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; } }

/* Fake memory: a few regions; a read outside them fails, as an unmapped page does. */
typedef struct { uint64_t base; uint8_t bytes[0x4000]; } Region;
static Region regions[48];
static int nregions;
static void reset(void) { memset(regions, 0, sizeof regions); nregions = 0; }
static uint8_t *at(uint64_t address, size_t size) {
    for (int i = 0; i < nregions; i++)
        if (address >= regions[i].base && address + size <= regions[i].base + sizeof regions[i].bytes) return regions[i].bytes + (address - regions[i].base);
    if (nregions == 48) abort();
    regions[nregions].base = address & ~0x3fffull;
    return regions[nregions++].bytes + (address & 0x3fff);
}
static int fake_read(uint64_t address, void *out, size_t size) {
    for (int i = 0; i < nregions; i++)
        if (address >= regions[i].base && address + size <= regions[i].base + sizeof regions[i].bytes) { memcpy(out, regions[i].bytes + (address - regions[i].base), size); return 1; }
    return 0;
}
static int failing_read(uint64_t address, void *out, size_t size) { (void)address; (void)out; (void)size; return 0; }
static void put64(uint64_t address, uint64_t v) { memcpy(at(address, 8), &v, 8); }
static void put32(uint64_t address, uint32_t v) { memcpy(at(address, 4), &v, 4); }
static void put8(uint64_t address, uint8_t v) { *at(address, 1) = v; }
static void puts_(uint64_t address, const char *s) { memcpy(at(address, strlen(s) + 1), s, strlen(s) + 1); }

enum { MAIN = 0x100000000 };
static const uint64_t SCENE = 0x7000000000, HOLDER = 0x7000100000, COMPONENTS = 0x7000200000, MGR = 0x7000300000,
                      HANDLE = 0x7000400000, LINK = 0x7000500000, ACTOR = 0x7100000000, PARTS = 0x7100100000,
                      PLAYER = 0x7200000000, RESOURCE = 0x7200100000, USER = 0x7300000000, WLINK = 0x7300100000,
                      WEAPON = 0x7400000000, WPARTS = 0x7400100000, EQUIPMENT = 0x7400200000, WNAME = 0x7400300000;
static const uint64_t MOVEMENT = PLAYER + 0x1d50;

/* A world with Link on the list `on` (0x38 child, 0x48 adult), age byte `age`, the action state `action` and `weapon` in
   equipment slot 3 (NULL: none), drawn or not. */
static void world(uint8_t age, unsigned on, uint32_t action, const char *weapon, int drawn) {
    reset();
    put64(SCENE + 0x1f0, HOLDER); put32(HOLDER + 0x50, 20); put64(HOLDER + 0x58, COMPONENTS); put64(COMPONENTS + 15 * 8, MGR);
    put8(MGR + 0x70, age);
    put32(MGR + 0x38, 0); put32(MGR + 0x48, 0);
    put32(MGR + on, 1); put64(MGR + on + 8, HANDLE);
    put64(HANDLE + 8, LINK); put32(HANDLE + 0x10, 77); put32(LINK + 0x48, 77); put64(LINK + 0x40, ACTOR);
    put64(ACTOR, MAIN + 0x4b25e18); put32(ACTOR + 0x2c, 3); put64(ACTOR + 0x270, PARTS);
    put64(PARTS + 0x320, MOVEMENT); put64(MOVEMENT + 0x18, ACTOR);
    put64(PLAYER, MAIN + 0x4b4c460); put64(PLAYER + 0x10, RESOURCE); puts_(RESOURCE + 0x58, "Player");
    put32(PLAYER + 0x1f60, action);
    put64(PARTS + 0x200, USER);
    if (weapon) {
        const uint64_t slot = USER + 0x20 + 3 * 0x18;
        put64(slot + 8, WLINK); put32(slot + 0x10, 91); put32(WLINK + 0x48, 91); put64(WLINK + 0x40, WEAPON);
        put64(WEAPON + 0x260, WNAME); puts_(WNAME, weapon);
        put64(WEAPON + 0x270, WPARTS); put64(WPARTS + 0x1d8, EQUIPMENT); put8(EQUIPMENT + 0x98, 1); put32(EQUIPMENT + 0x9c, drawn ? 1 : 2);
    }
}
static int state(void) { return oot_bow_state131(MAIN, SCENE, HOLDER, fake_read); }

int main(void) {
    /* the bow and the slingshot: the aim camera bit with 0x42 (raising) or 0x46 (drawn) */
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_BOW, "bow_drawn: adult Link drawing the bow");
    world(0, 0x48, 0x2000442, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_BOW, "bow_raising: raising the bow counts");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow_MiniGame_HitTarget", 1);
    expect(state() == OOT_AIM_BOW, "bow_minigame: the shooting gallery's bow is a bow");
    world(1, 0x38, 0x2000446, "Weapon_Range_SlingShot", 1);
    expect(state() == OOT_AIM_SLINGSHOT, "slingshot_drawn: young Link drawing the slingshot");
    world(0, 0x48, 0x441, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_NONE, "bow_rest: the bow out at rest is no aim");
    world(0, 0x48, 0x40000443, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_NONE, "bow_shot: the shot is no aim");
    world(0, 0x48, 0x2000441, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_NONE, "bow_other_low_byte: the aim camera with another low byte is no aim");
    world(0, 0x48, 0x446, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_NONE, "bow_no_camera: 0x46 without the aim camera is no aim");
    world(0, 0x48, 0x82000446u, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_NONE, "bow_bit31: bit 31 is no aim");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 0);
    expect(state() == OOT_AIM_NONE, "bow_not_drawn: a bow the game does not call drawn is no aim");
    world(0, 0x48, 0x2000446, NULL, 0);
    expect(state() == OOT_AIM_NONE, "no_weapon: an empty ranged slot is no aim");
    {   /* the slot R2 is made ready for, aimed or not */
        int slot;
        world(0, 0x48, 0x441, "Weapon_Range_Bow", 1);
        expect(oot_bow_read131(MAIN, SCENE, HOLDER, fake_read, &slot) == OOT_AIM_NONE && slot == OOT_AIM_BOW, "slot: the bow out at rest");
        world(1, 0x38, 0x441, "Weapon_Range_SlingShot", 0);
        expect(oot_bow_read131(MAIN, SCENE, HOLDER, fake_read, &slot) == OOT_AIM_NONE && slot == OOT_AIM_SLINGSHOT, "slot: the slingshot put away");
        world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1);
        expect(oot_bow_read131(MAIN, SCENE, HOLDER, fake_read, &slot) == OOT_AIM_BOW && slot == OOT_AIM_BOW, "slot: the bow drawn");
        world(0, 0x48, 0x441, "Weapon_Boomerang", 1);
        expect(oot_bow_read131(MAIN, SCENE, HOLDER, fake_read, &slot) == OOT_AIM_NONE && slot == OOT_AIM_NONE, "slot: another item is none");
        expect(oot_bow_read131(MAIN, 0, HOLDER, fake_read, &slot) == OOT_AIM_UNKNOWN && slot == OOT_AIM_NONE, "slot: none when unknown");
    }
    world(0, 0x48, 0x2000446, "Weapon_Boomerang", 1);
    expect(state() == OOT_AIM_NONE, "boomerang: another item in the slot is no aim");

    /* Market guardhouse pots: the same pickup and throw with a stick or the slingshot selected. */
    {
        TriggerReady ready = {0};
        int slot, aim;
        world(1, 0x38, 0x06000000, NULL, 0);
        aim = oot_bow_read131(MAIN, SCENE, HOLDER, fake_read, &slot);
        expect(aim == OOT_AIM_THROW && slot == OOT_AIM_NONE, "pickup: no ranged weapon needed");
        expect(oot_r2_effect(&ready, aim, slot, 1, 1, 0, 1) == OOT_AIM_THROW, "pickup: resistance before the pull");
        put32(PLAYER + 0x1f60, 0x17060000);
        expect(state() == OOT_AIM_THROW, "carrying: still ready once the pot is overhead");
        expect(oot_r2_effect(&ready, state(), slot, 1, 1, 1, 2) == OOT_AIM_THROW, "throw: pull with no ranged item");
        put32(PLAYER + 0x1f60, 0);
        expect(oot_r2_effect(&ready, state(), slot, 1, 1, 1, 3) == OOT_AIM_NONE, "throw: slack as the pot leaves");

        world(1, 0x38, 0x17060000, "Weapon_Range_SlingShot", 0);
        aim = oot_bow_read131(MAIN, SCENE, HOLDER, fake_read, &slot);
        expect(aim == OOT_AIM_THROW && slot == OOT_AIM_SLINGSHOT, "carrying: slingshot still equipped");
        expect(oot_r2_effect(&ready, aim, slot, 1, 1, 0, 4) == OOT_AIM_THROW, "carrying: throw overrides slingshot");
        expect(oot_r2_effect(&ready, aim, slot, 1, 1, 1, 5) == OOT_AIM_THROW, "throw: quick pull meets the resistance");
        const uint64_t held = 5 + TRIGGER_READY_NS;
        expect(oot_r2_effect(&ready, aim, slot, 1, 1, 1, held) == OOT_AIM_THROW, "carrying: no timeout with R2 held");
        put32(PLAYER + 0x1f60, 0);
        expect(oot_r2_effect(&ready, state(), slot, 1, 1, 1, held + 1) == OOT_AIM_NONE, "throw: no slingshot load while held");
        expect(oot_r2_effect(&ready, state(), slot, 1, 1, 0, held + 2) == OOT_AIM_SLINGSHOT, "release: slingshot ready again");
        expect(!oot_r2_effect(&ready, aim, slot, 0, 1, 0, held + 3), "carrying: no effect in settings");
        expect(!oot_r2_effect(&ready, aim, slot, 1, 0, 0, held + 4), "carrying: no effect in the background");
        expect(!oot_r2_effect(&ready, OOT_AIM_UNKNOWN, slot, 1, 1, 0, held + 5), "loading: ignore a stale slot");

        put32(PLAYER + 0x1f60, 0x02000041);
        expect(state() == OOT_AIM_NONE, "aim camera alone is not a lift");
        put32(PLAYER + 0x1f60, 0x04000000);
        expect(state() == OOT_AIM_NONE, "one carry bit is not a lift");
        put32(PLAYER + 0x1f60, 0x86000000);
        expect(state() == OOT_AIM_NONE, "bit 31 suppresses a lift");
    }

    /* the hookshot and longshot: bit 0x200000 while ZR is held */
    world(0, 0x48, 0x200480, "Weapon_Range_Hookshot", 1);
    expect(state() == OOT_AIM_HOOKSHOT, "hookshot_aim: the hookshot aimed");
    world(0, 0x48, 0x200480, "Weapon_Range_Longshot", 1);
    expect(state() == OOT_AIM_HOOKSHOT, "longshot_aim: the longshot aimed");
    world(0, 0x48, 0x480, "Weapon_Range_Hookshot", 1);
    expect(state() == OOT_AIM_NONE, "hookshot_out: the hookshot out, not aimed, is no aim");
    world(0, 0x48, 0x80200480u, "Weapon_Range_Hookshot", 1);
    expect(state() == OOT_AIM_NONE, "hookshot_bit31: bit 31 is no aim");
    world(0, 0x48, 0x2000446, "Weapon_Range_Hookshot", 1);
    expect(state() == OOT_AIM_NONE, "hookshot_bow_state: the bow's aim state with the hookshot is not its aim");
    world(0, 0x48, 0x200480, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_NONE, "bow_hook_state: the hookshot's aim bit with the bow is not its aim");

    /* the age's list first, then the other */
    world(1, 0x48, 0x2000446, "Weapon_Range_Bow", 1);
    expect(state() == OOT_AIM_BOW, "other_list: Link on the other age's list is found");
    world(0, 0x38, 0x2000446, "Weapon_Range_SlingShot", 1);
    expect(state() == OOT_AIM_SLINGSHOT, "other_list: and the other way round");

    /* a path missing, wrong or stale is unknown */
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1);
    expect(oot_bow_state131(MAIN, 0, HOLDER, fake_read) == OOT_AIM_UNKNOWN, "no_scene: no scene seen yet is unknown");
    expect(oot_bow_state131(MAIN, SCENE, HOLDER + 8, fake_read) == OOT_AIM_UNKNOWN, "holder_changed: a scene whose holder changed is unknown");
    expect(oot_bow_state131(0, SCENE, HOLDER, fake_read) == OOT_AIM_UNKNOWN, "no_main: no module base is unknown");
    expect(oot_bow_state131(MAIN, SCENE, HOLDER, failing_read) == OOT_AIM_UNKNOWN, "unreadable: a failed read is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(HOLDER + 0x50, 15);
    expect(state() == OOT_AIM_UNKNOWN, "few_components: 15 components is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(HOLDER + 0x50, 257);
    expect(state() == OOT_AIM_UNKNOWN, "many_components: 257 components is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(LINK + 0x48, 78);
    expect(state() == OOT_AIM_UNKNOWN, "stale_link: a link whose id changed is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(HANDLE + 0x10, 0xffffffffu); put32(LINK + 0x48, 0xffffffffu);
    expect(state() == OOT_AIM_UNKNOWN, "empty_handle: an empty handle is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(ACTOR + 0x2c, 8);
    expect(state() == OOT_AIM_UNKNOWN, "going_away: an actor going away is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put64(ACTOR, MAIN + 0x4b25e20);
    expect(state() == OOT_AIM_UNKNOWN, "actor_vtable: another kind of actor is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put64(MOVEMENT + 0x18, ACTOR + 8);
    expect(state() == OOT_AIM_UNKNOWN, "movement_back: a movement component of another actor is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put64(PLAYER, MAIN + 0x4b4c468);
    expect(state() == OOT_AIM_UNKNOWN, "player_vtable: another player object is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); puts_(RESOURCE + 0x58, "PlayerX");
    expect(state() == OOT_AIM_UNKNOWN, "player_name: the name is compared with its end (PlayerX is not Player)");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); puts_(RESOURCE + 0x58, "Saria");
    expect(state() == OOT_AIM_UNKNOWN, "player_name: another resource is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(MGR + 0x48, 0);
    expect(state() == OOT_AIM_UNKNOWN, "empty_lists: no Player on either list is unknown");
    world(0, 0x48, 0x2000446, "Weapon_Range_Bow", 1); put32(WLINK + 0x48, 92);
    expect(state() == OOT_AIM_NONE, "stale_weapon: a stale weapon link is no aim, Link still known");

    /* R2 takes an effect only when every part agrees */
    expect(oot_bow_effect(OOT_AIM_BOW, 1, 1) == OOT_AIM_BOW, "effect: the bow, the game has the controller, the app in front");
    expect(oot_bow_effect(OOT_AIM_SLINGSHOT, 1, 1) == OOT_AIM_SLINGSHOT && oot_bow_effect(OOT_AIM_HOOKSHOT, 1, 1) == OOT_AIM_HOOKSHOT, "effect: the slingshot and hookshot");
    expect(oot_bow_effect(OOT_AIM_NONE, 1, 1) == OOT_AIM_NONE && oot_bow_effect(OOT_AIM_UNKNOWN, 1, 1) == OOT_AIM_NONE, "effect: none without an aim");
    expect(oot_bow_effect(OOT_AIM_BOW, 0, 1) == OOT_AIM_NONE, "effect: none while the settings panel or keyboard has the controller");
    expect(oot_bow_effect(OOT_AIM_BOW, 1, 0) == OOT_AIM_NONE, "effect: none while the app is in the background");

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("test_oot_bow_state: ok\n");
    return 0;
}
