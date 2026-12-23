/* Is Link carrying something to throw, or aiming the Fairy Bow, Fairy Slingshot or Hookshot / Longshot? Read from the game's
   own memory for the DualSense R2 effect (runtime/feedback_game.h); the Ocarina of Time side of
   games/totk's runtime/bow_state.h. Update 131072 only (the build record's main build id e0f3ccfaf50065ae...); every place
   below was read on that image or is the one the zeldaVR side already uses on it (2026-12-09):

     the scene         the scene object the game hands RESIDENT_HOLDER (main+0x945110) when it makes an area's residents;
                       runtime/oot_model_swap.h's hook on that entry records it (runtime_oot_scene). No global leads to it
                       within two steps (oot_model_swap.h), so without that hook (OOT_MODEL_SWAP=0) there is no state.
     the residents     RESIDENT_MGR (main+0x945170, read on the image): the scene's component holder [scene+0x1f0] has its
                       count at +0x50 (16 or more) and its components at +0x58; the resident manager is component 15
                       (+0x78). The game then checks the component's type with a call; here the Player checks below do.
     the Player actor  as oot_model_swap.h's stash reads it: the manager's age byte +0x70 (1 child) picks the list at +0x38
                       (child) or +0x48 (adult); the list's first handle [list+8] holds the link at +8 and its id at +0x10,
                       the link holds the id again at +0x48 and the actor at +0x40; an actor in states 7-11 is going away.
                       Both lists are tried, the age's first. The actor's vtable is main+0x4b25e18 and its movement component
                       ([[actor+0x270]+0x320], pointing back at the actor at +0x18) lies 0x1d50 into the player object, whose
                       vtable is main+0x4b4c460 and whose resource [+0x10] is named "Player" at +0x58 (runtime/oot_vr.h).
     the action state  the player object's +0x1f60 (oot_vr.h; HookshotVR's notes): the bow and slingshot aim with bit
                       0x2000000 and the low byte 0x42 (raising) or 0x46 (drawn); the shot is 0x40000443, at rest 0x441
                       (zeldaVR run new2). The hookshot's aim, ZR held, has bit 0x200000; bit 31 set is no aim
                       (zeldaVR/runtime/oot_vr_hookshot.h). In the Market guardhouse a pot reads 0x06000000 on pickup,
                       0x17060000 overhead and 0 on throwing it, with or without a slingshot equipped. Require both
                       carry bits (zeldaVR/runtime/oot_vr_bomb.h): the aim camera alone sets one of them.
     the item          equipment slot 3, the ranged weapon (components +0x200 -> +0x20 + 0x18 x slot, the handle's link at
                       +8 and id at +0x10, as above): its actor's name [actor+0x260] begins Weapon_Range_Bow,
                       Weapon_Range_SlingShot, Weapon_Range_Hookshot or Weapon_Range_Longshot (the RomFS's actor packs),
                       and the game calls it drawn: its Equipment component [[actor+0x270]+0x1d8] has +0x98 bit 0 and +0x9c
                       state 1 (oot_vr_sword.h). The bow and slingshot are seen there in zeldaVR's runs; the hookshot in
                       slot 3 is inferred from its name only, so if it lives elsewhere its effect simply never comes.
   The pause menu: the game is not known to leave the aim state when a menu opens over a drawn bow, so R2 may keep resisting
   under it until the draw ends (a check for the player's first test, docs/controls.md).
   Only reads, each through the caller's read function, which fails instead of faulting on a bad address. Anything missing
   or unexpected (no scene seen yet, a load, the title screen, an actor of another type) is OOT_AIM_UNKNOWN, never aiming.
   Pure C: tests/test_oot_bow_state.c checks it on a fake memory. */
#pragma once
#include "bow_state.h"   /* BowRead, bow_read_u64 */
#include "trigger_ready.h"

enum { OOT_AIM_UNKNOWN = -1, OOT_AIM_NONE = 0, OOT_AIM_BOW = 1, OOT_AIM_SLINGSHOT = 2, OOT_AIM_HOOKSHOT = 3, OOT_AIM_THROW = 4 };

enum { OOT131_SCENE_HOLDER = 0x1f0, OOT131_HOLDER_COUNT = 0x50, OOT131_HOLDER_COMPONENTS = 0x58, OOT131_RESIDENT = 15,
       OOT131_MGR_AGE = 0x70, OOT131_MGR_CHILD_LIST = 0x38, OOT131_MGR_ADULT_LIST = 0x48,
       OOT131_HANDLE_LINK = 8, OOT131_HANDLE_ID = 0x10, OOT131_LINK_ACTOR = 0x40, OOT131_LINK_ID = 0x48,
       OOT131_ACTOR_STATE = 0x2c, OOT131_ACTOR_COMPONENTS = 0x270, OOT131_COMPONENTS_MOVEMENT = 0x320,
       OOT131_MOVEMENT_ACTOR = 0x18, OOT131_PLAYER_OF_MOVEMENT = 0x1d50, OOT131_PLAYER_RESOURCE = 0x10,
       OOT131_RESOURCE_NAME = 0x58, OOT131_PLAYER_ACTION = 0x1f60,
       OOT131_COMPONENTS_EQUIP = 0x200, OOT131_EQUIP_SLOTS = 0x20, OOT131_EQUIP_SLOT_SIZE = 0x18, OOT131_RANGED_SLOT = 3,
       OOT131_ACTOR_NAME = 0x260, OOT131_COMPONENTS_EQUIPMENT = 0x1d8, OOT131_EQUIPMENT_ENABLED = 0x98,
       OOT131_EQUIPMENT_STATE = 0x9c };
static const uint64_t OOT131_ACTOR_VTABLE = 0x4b25e18, OOT131_PLAYER_VTABLE = 0x4b4c460;
static const uint32_t OOT131_AIM_CAMERA = 0x2000000u, OOT131_HOOK_AIM = 0x200000u, OOT131_NOT_AIMING = 0x80000000u;
static const uint32_t OOT131_CARRY = 0x06000000u;

/* The actor a handle (+8 the link, +0x10 the id) names, 0 when it is empty or its link is stale. */
static inline uint64_t oot_bow_handle_actor(uint64_t handle, BowRead read) {
    uint64_t link, actor; uint32_t id, link_id;
    if (!bow_read_u64(read, handle + OOT131_HANDLE_LINK, &link) || !read(handle + OOT131_HANDLE_ID, &id, 4) || id == 0xffffffffu ||
        !read(link + OOT131_LINK_ID, &link_id, 4) || link_id != id || !bow_read_u64(read, link + OOT131_LINK_ACTOR, &actor))
        return 0;
    return actor;
}
/* The player object of the actor on a resident list (mgr + list), 0 when it is not the live Player; *components its components. */
static inline uint64_t oot_bow_player_on(uint64_t main_base, uint64_t list, BowRead read, uint64_t *components) {
    uint32_t count, state; uint64_t handle, vtable, movement, back, player_vtable, resource; char name[7];
    if (!read(list, &count, 4) || !count || !bow_read_u64(read, list + 8, &handle)) return 0;
    const uint64_t actor = oot_bow_handle_actor(handle, read);
    if (!actor || !read(actor + OOT131_ACTOR_STATE, &state, 4) || state - 7u < 5u) return 0;   /* 7-11: going away */
    if (!bow_read_u64(read, actor, &vtable) || vtable != main_base + OOT131_ACTOR_VTABLE ||
        !bow_read_u64(read, actor + OOT131_ACTOR_COMPONENTS, components) ||
        !bow_read_u64(read, *components + OOT131_COMPONENTS_MOVEMENT, &movement) || movement < OOT131_PLAYER_OF_MOVEMENT + 4096 ||
        !bow_read_u64(read, movement + OOT131_MOVEMENT_ACTOR, &back) || back != actor)
        return 0;
    const uint64_t player = movement - OOT131_PLAYER_OF_MOVEMENT;
    if (!bow_read_u64(read, player, &player_vtable) || player_vtable != main_base + OOT131_PLAYER_VTABLE ||
        !bow_read_u64(read, player + OOT131_PLAYER_RESOURCE, &resource) || !read(resource + OOT131_RESOURCE_NAME, name, sizeof name) ||
        memcmp(name, "Player", 7))
        return 0;
    return player;
}
/* The ranged weapon in Link's hand: OOT_AIM_BOW, _SLINGSHOT, _HOOKSHOT, or OOT_AIM_NONE (none, another, or not drawn).
   *slot gets the one in his ranged slot, drawn or not: what R2 is made ready for before the pull. */
static inline int oot_bow_ranged_item(uint64_t components, BowRead read, int *slot) {
    *slot = OOT_AIM_NONE;
    uint64_t user, text, parts, equipment; uint8_t enabled; uint32_t state; char name[24] = {0};
    if (!bow_read_u64(read, components + OOT131_COMPONENTS_EQUIP, &user)) return OOT_AIM_NONE;
    const uint64_t actor = oot_bow_handle_actor(user + OOT131_EQUIP_SLOTS + OOT131_RANGED_SLOT * OOT131_EQUIP_SLOT_SIZE, read);
    if (!actor || !bow_read_u64(read, actor + OOT131_ACTOR_NAME, &text)) return OOT_AIM_NONE;
    if (!read(text, name, sizeof name - 1) && !read(text, name, 16)) return OOT_AIM_NONE;   /* the shorter read: a name ending near a page's end */
    const int item = !strncmp(name, "Weapon_Range_SlingShot", 22) ? OOT_AIM_SLINGSHOT : !strncmp(name, "Weapon_Range_Bow", 16) ? OOT_AIM_BOW :
                     !strncmp(name, "Weapon_Range_Hookshot", 21) || !strncmp(name, "Weapon_Range_Longshot", 21) ? OOT_AIM_HOOKSHOT : OOT_AIM_NONE;
    *slot = item;
    if (!item || !bow_read_u64(read, actor + OOT131_ACTOR_COMPONENTS, &parts) || !bow_read_u64(read, parts + OOT131_COMPONENTS_EQUIPMENT, &equipment) ||
        !read(equipment + OOT131_EQUIPMENT_ENABLED, &enabled, 1) || !(enabled & 1) || !read(equipment + OOT131_EQUIPMENT_STATE, &state, 4) || state != 1)
        return OOT_AIM_NONE;
    return item;
}
/* What the action state says for that item: aiming it or not. */
static inline int oot_bow_aims(int item, uint32_t action) {
    if (action & OOT131_NOT_AIMING) return 0;
    if (item == OOT_AIM_BOW || item == OOT_AIM_SLINGSHOT) return (action & OOT131_AIM_CAMERA) && ((action & 0xff) == 0x42 || (action & 0xff) == 0x46);
    if (item == OOT_AIM_HOOKSHOT) return (action & OOT131_HOOK_AIM) != 0;
    return 0;
}
/* scene: the one runtime_oot_scene gave, with the holder it had then (a scene whose holder changed is not used).
   *slot as oot_bow_ranged_item's, OOT_AIM_NONE when the state is unknown. */
static inline int oot_bow_read131(uint64_t main_base, uint64_t scene, uint64_t scene_holder, BowRead read, int *slot) {
    *slot = OOT_AIM_NONE;
    uint64_t holder, components, mgr; int32_t count; uint8_t age;
    if (!main_base || !scene || !scene_holder || !bow_read_u64(read, scene + OOT131_SCENE_HOLDER, &holder) || holder != scene_holder ||
        !read(holder + OOT131_HOLDER_COUNT, &count, 4) || count <= OOT131_RESIDENT || count > 256 ||
        !bow_read_u64(read, holder + OOT131_HOLDER_COMPONENTS, &components) ||
        !bow_read_u64(read, components + OOT131_RESIDENT * 8, &mgr) || !read(mgr + OOT131_MGR_AGE, &age, 1))
        return OOT_AIM_UNKNOWN;
    const uint64_t first = mgr + (age == 1 ? OOT131_MGR_CHILD_LIST : OOT131_MGR_ADULT_LIST), second = mgr + (age == 1 ? OOT131_MGR_ADULT_LIST : OOT131_MGR_CHILD_LIST);
    uint64_t parts = 0, player = oot_bow_player_on(main_base, first, read, &parts);
    if (!player) player = oot_bow_player_on(main_base, second, read, &parts);
    uint32_t action;
    if (!player || !read(player + OOT131_PLAYER_ACTION, &action, 4)) return OOT_AIM_UNKNOWN;
    const int item = oot_bow_ranged_item(parts, read, slot);
    if (!(action & OOT131_NOT_AIMING) && (action & OOT131_CARRY) == OOT131_CARRY) return OOT_AIM_THROW;
    return oot_bow_aims(item, action) ? item : OOT_AIM_NONE;
}
static inline int oot_bow_state131(uint64_t main_base, uint64_t scene, uint64_t scene_holder, BowRead read) {
    int slot;
    return oot_bow_read131(main_base, scene, scene_holder, read, &slot);
}

/* R2 takes an effect only while the game gets input and the app is in front. */
static inline int oot_bow_effect(int state, int game_has_input, int app_active) {
    return state > OOT_AIM_NONE && game_has_input && app_active ? state : OOT_AIM_NONE;
}

/* A lifted object owns R2 even with an empty ranged slot. Like a draw, it stays active through a long pull.
   When it leaves Link's hands, don't load the ranged weapon against a still-depressed trigger. */
static inline int oot_r2_effect(TriggerReady *ready, int state, int slot, int game_has_input, int app_active, float pull, uint64_t now) {
    int effect = oot_bow_effect(state == OOT_AIM_NONE ? slot : state, game_has_input, app_active);
    if (!effect) *ready = (TriggerReady){0, 0, 0};
    else if (!trigger_ready(ready, state > OOT_AIM_NONE, pull, now)) return OOT_AIM_NONE;
    return effect;
}
