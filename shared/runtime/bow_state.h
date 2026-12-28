/* Is Link drawing the bow right now? Read from the game's own memory, so a DualSense's R2 can resist like a bowstring
   only while he is (runtime/gamepad_feedback.m). The game sends a controller nothing for this, so the places were found
   by comparing its memory with the bow drawn and not drawn (on the ground, in the air, quick taps and long holds, ZR
   held in the inventory) and then following pointers back to main; they hold for these versions only:
     Breath of the Wild 1.9.0   the float [[main+0x1e14fb0]+0x744] counts frames since the draw began, 0 when the bow is
                                not drawn (its menu, map and weapon / shield wheels set it to 0 too); the object's vtable
                                is main+0x1d4fd88
     Tears of the Kingdom 1.4.3 bit 0x20 of the byte [[Player+0x248]+0x760]+0x9; the Player actor is found as
                                runtime/world_survey.c finds it (the scene's resident component, the actor named "Player"),
                                with the scene slot and the actor's name offset from runtime/game_version.h
   Tears of the Kingdom's menus pause the world, and a paused Player keeps that bit as it was, so a bow drawn when a menu
   opened read as drawn until it closed. Bit 0x40 of the Player's word at +0x5ac says the world holds him (2026-10-27,
   runtime/mem_scan.h): the actor update main+0x2e27a0 looks the actor's pause groups up in the pause requests every frame
   and sets the bit when one holds it (main+0x2e3c04), else clears it (main+0x2e2b78). The pause menu sets it within a frame
   and closing it clears it; in play, jumping and drawing included, it stays clear; the cameras and enemies get it too.
   Such a Player is BOW_PAUSED, never drawn.
   Only reads, each through the caller's read function, which fails instead of faulting on a bad address. Anything
   missing or unexpected (the title screen, a world being loaded, an object of another type) is BOW_UNKNOWN, never drawn.
   Pure C: tests/test_bow_state.c checks it on a fake memory. */
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef int (*BowRead)(uint64_t address, void *out, size_t size);   /* 1 when all bytes were read */
enum { BOW_UNKNOWN = -1, BOW_NOT_DRAWN = 0, BOW_DRAWN = 1, BOW_PAUSED = 2 };

/* R2 resists only while everything agrees the bowstring is in the player's hand: the game reads drawn (not paused, not
   unknown), the game gets the controller's input (no settings panel or on-screen keyboard holding it), and the app is in
   front (macOS drops a background app's trigger effects anyway). Anything else lets R2 go. */
static inline int bow_resists(int state, int game_has_input, int app_active) {
    return state == BOW_DRAWN && game_has_input && app_active;
}
/* Link is in play and could draw, or draws: what R2 can be made ready for before the pull (trigger_ready.h says when). */
static inline int bow_ready(int state, int game_has_input, int app_active) {
    return (state == BOW_NOT_DRAWN || state == BOW_DRAWN) && game_has_input && app_active;
}

static inline int bow_read_u64(BowRead read, uint64_t address, uint64_t *out) { *out = 0; return address && read(address, out, 8) && *out; }

enum { BOTW190_DRAW_SLOT = 0x1e14fb0, BOTW190_DRAW_VTABLE = 0x1d4fd88, BOTW190_DRAW_TIMER = 0x744 };
static inline int bow_state_botw190(uint64_t main_base, BowRead read) {
    uint64_t object, vtable; float timer;
    if (!bow_read_u64(read, main_base + BOTW190_DRAW_SLOT, &object) || !bow_read_u64(read, object, &vtable) ||
        vtable != main_base + BOTW190_DRAW_VTABLE || !read(object + BOTW190_DRAW_TIMER, &timer, sizeof timer) || !isfinite(timer))
        return BOW_UNKNOWN;
    return timer > 0 ? BOW_DRAWN : BOW_NOT_DRAWN;
}

/* Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 (GAME_BOTW2):
   - main+0x1efd308 is uking::act::PlayerInfo::sInstance (vtable main+0x1d90670, ctor 0x961404), whose +0x60 holds the
     live uking::act::Player* (vtable main+0x1d90698, ctor 0x96846c; zeroed on init/despawn so title and load read as
     BOW_UNKNOWN).
   - main+0x1f1f4d0 is uking::ui::UIManager::sInstance (vtable main+0x1dc0220, ctor 0xb18648), whose float at +0xa0 holds
     the bow draw progress (0..1; written only by 0xb36600 from Player's bow-draw state machine 0x9824e8..0x982c3c, read
     by 0xb36920 for Pa_ArrowPointer_00 and the Bow actor). */
enum { BOTW2_DRAW_SLOT = 0x1f1f4d0, BOTW2_DRAW_VTABLE = 0x1dc0220, BOTW2_DRAW_TIMER = 0xa0,
       BOTW2_PLAYER_INFO_SLOT = 0x1efd308, BOTW2_PLAYER_INFO_VTABLE = 0x1d90670,
       BOTW2_PLAYER_INFO_PLAYER = 0x60, BOTW2_PLAYER_VTABLE = 0x1d90698 };
static inline int bow_state_botw2(uint64_t main_base, BowRead read) {
    uint64_t info, info_vt, player, player_vt, ui, ui_vt, info2, player2, ui2; float progress;
    if (!bow_read_u64(read, main_base + BOTW2_PLAYER_INFO_SLOT, &info) || !bow_read_u64(read, info, &info_vt) ||
        info_vt != main_base + BOTW2_PLAYER_INFO_VTABLE ||
        !bow_read_u64(read, info + BOTW2_PLAYER_INFO_PLAYER, &player) || !bow_read_u64(read, player, &player_vt) ||
        player_vt != main_base + BOTW2_PLAYER_VTABLE ||
        !bow_read_u64(read, main_base + BOTW2_DRAW_SLOT, &ui) || !bow_read_u64(read, ui, &ui_vt) ||
        ui_vt != main_base + BOTW2_DRAW_VTABLE || !read(ui + BOTW2_DRAW_TIMER, &progress, sizeof progress) ||
        !isfinite(progress) || progress < 0.0f || progress > 1.0f)
        return BOW_UNKNOWN;
    /* Re-verify root PlayerInfo, live Player, and UIManager after reading progress to reject mid-unload pointer swaps. */
    if (!bow_read_u64(read, main_base + BOTW2_PLAYER_INFO_SLOT, &info2) || info2 != info ||
        !bow_read_u64(read, info + BOTW2_PLAYER_INFO_PLAYER, &player2) || player2 != player ||
        !bow_read_u64(read, main_base + BOTW2_DRAW_SLOT, &ui2) || ui2 != ui)
        return BOW_UNKNOWN;
    return progress > 0.0f ? BOW_DRAWN : BOW_NOT_DRAWN;
}

enum { TOTK_SCENE = 0x1e8, TOTK_SCENE_COUNT = 0x50, TOTK_SCENE_COMPONENTS = 0x58, TOTK_RESIDENT = 13, TOTK_LINK_COUNT = 0x20,
       TOTK_LINKS = 0x28, TOTK_LINK_STRIDE = 0x70, TOTK_LINK_DATA = 8, TOTK_DATA_ACTOR = 0x40, TOTK143_PLAYER_BLOCK = 0x248,
       TOTK143_BLOCK_STATE = 0x760, TOTK143_STATE_BYTE = 9, TOTK143_STATE_DRAWN = 0x20, TOTK143_ACTOR_FLAGS = 0x5ac,
       TOTK143_ACTOR_PAUSED = 0x40 };
static inline int bow_totk_is_player(uint64_t actor, uint64_t actor_name, BowRead read) {
    uint64_t name; char text[7];
    return bow_read_u64(read, actor + actor_name, &name) && read(name, text, sizeof text) && !memcmp(text, "Player", 7);
}
static inline uint64_t bow_totk_link_actor(uint64_t links, int32_t i, BowRead read) {
    uint64_t data, actor;
    return bow_read_u64(read, links + (uint64_t)i * TOTK_LINK_STRIDE + TOTK_LINK_DATA, &data) && bow_read_u64(read, data + TOTK_DATA_ACTOR, &actor) ? actor : 0;
}
/* The Player actor and its place in the resident links, kept between calls. A cached actor is used only while the live
   link at that place still holds it (a world reload frees the actor, whose memory may keep reading "Player"); otherwise
   the links are searched again. */
/* The Nintendo Switch 2 Edition (GAME_TOTK2, 1.4.3's code built again): its scene slot, which the same eleven reads take
   as 1.4.3's (adrp / add, ldr x0, bl the scene getter, cbz, the count at +0x50 against 0x2c / 0x32; 1.4.3 main+0x3add238
   with getter main+0xaebdb4, the Edition main+0x3c28300 with main+0xa139e4, the same code with a pacibsp in front). The
   Player's pause bit +0x5ac / 0x40 is set and cleared as on 1.4.3.
   Its scene module keeps the scene at +0x2b0, not 1.4.3's +0x1e8: the getter returns [module+0x2b0] (main+0xa13a20 /
   0xa13a34) where 1.4.3's returns [module+0x1e8] (main+0xaebdec / 0xaebe00); the scene's count +0x50 and components +0x58
   are the same (the eleven reads above). */
enum { TOTK2_SCENE_SLOT = 0x3c28300, TOTK2_SCENE = 0x2b0, TOTK2_ACTOR_NAME = 0x218 };
typedef struct { uint64_t actor; int32_t index; } BowTotkCache;
/* The Player actor (0: none: the title, a world being loaded); also VR's first person on the NS2 Edition (world_survey.c). */
static inline uint64_t bow_totk_player(uint64_t main_base, uint64_t scene_slot, uint64_t scene_at, uint64_t actor_name, BowRead read,
                                       BowTotkCache *cache) {
    uint64_t module, scene, components, resident, links, actor = 0; int32_t scene_count, count;
    if (!bow_read_u64(read, main_base + scene_slot, &module) || !bow_read_u64(read, module + scene_at, &scene) ||
        !read(scene + TOTK_SCENE_COUNT, &scene_count, 4) || scene_count <= TOTK_RESIDENT || scene_count > 256 ||
        !bow_read_u64(read, scene + TOTK_SCENE_COMPONENTS, &components) ||
        !bow_read_u64(read, components + TOTK_RESIDENT * 8, &resident) ||
        !read(resident + TOTK_LINK_COUNT, &count, 4) || count < 1 || count > 64 || !bow_read_u64(read, resident + TOTK_LINKS, &links)) {
        *cache = (BowTotkCache){0, 0};
        return 0;
    }
    if (cache->actor && cache->index >= 0 && cache->index < count && bow_totk_link_actor(links, cache->index, read) == cache->actor &&
        bow_totk_is_player(cache->actor, actor_name, read))
        actor = cache->actor;
    for (int32_t i = 0; i < count && !actor; i++) {
        uint64_t candidate = bow_totk_link_actor(links, i, read);
        if (candidate && bow_totk_is_player(candidate, actor_name, read)) { actor = candidate; *cache = (BowTotkCache){actor, i}; }
    }
    if (!actor) *cache = (BowTotkCache){0, 0};
    return actor;
}
static inline int bow_state_totk_at(uint64_t main_base, uint64_t scene_slot, uint64_t scene_at, uint64_t actor_name, BowRead read,
                                    BowTotkCache *cache) {
    const uint64_t actor = bow_totk_player(main_base, scene_slot, scene_at, actor_name, read, cache);
    if (!actor) return BOW_UNKNOWN;
    uint64_t block, state; uint8_t flags; uint32_t actor_flags;
    if (!read(actor + TOTK143_ACTOR_FLAGS, &actor_flags, 4) || !bow_read_u64(read, actor + TOTK143_PLAYER_BLOCK, &block) ||
        !bow_read_u64(read, block + TOTK143_BLOCK_STATE, &state) || !read(state + TOTK143_STATE_BYTE, &flags, 1))
        return BOW_UNKNOWN;
    if (actor_flags & TOTK143_ACTOR_PAUSED) return BOW_PAUSED;   /* a menu holds the world: the drawn bit is frozen */
    return flags & TOTK143_STATE_DRAWN ? BOW_DRAWN : BOW_NOT_DRAWN;
}
static inline int bow_state_totk143(uint64_t main_base, uint64_t scene_slot, uint64_t actor_name, BowRead read, BowTotkCache *cache) {
    return bow_state_totk_at(main_base, scene_slot, TOTK_SCENE, actor_name, read, cache);
}
