/* Test the bow-drawn reader (games/totk/runtime/bow_state.h) on a fake guest memory: the pointer paths of Breath of the
   Wild 1.9.0, Tears of the Kingdom 1.4.3 (with 1.4.3's pause word) and its Nintendo Switch 2 Edition, every way a path can be missing, wrong or stale,
   and the rule that lets R2 resist only when every part agrees. */
#include "../games/totk/runtime/bow_state.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static void expect(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; } }

/* Fake memory: a few regions; a read outside them fails, as an unmapped page does. */
typedef struct { uint64_t base; uint8_t bytes[0x1000]; } Region;
static Region regions[64];
static int nregions;
static void reset(void) { memset(regions, 0, sizeof regions); nregions = 0; }
static uint8_t *at(uint64_t address, size_t size) {
    for (int i = 0; i < nregions; i++)
        if (address >= regions[i].base && address + size <= regions[i].base + sizeof regions[i].bytes) return regions[i].bytes + (address - regions[i].base);
    if (nregions == 64) abort();
    regions[nregions].base = address & ~0xfffull;
    return regions[nregions++].bytes + (address & 0xfff);
}
static int fake_read(uint64_t address, void *out, size_t size) {
    for (int i = 0; i < nregions; i++)
        if (address >= regions[i].base && address + size <= regions[i].base + sizeof regions[i].bytes) { memcpy(out, regions[i].bytes + (address - regions[i].base), size); return 1; }
    return 0;
}
static int reads;
static int counting_read(uint64_t address, void *out, size_t size) { reads++; return fake_read(address, out, size); }
static int failing_read(uint64_t address, void *out, size_t size) { (void)address; (void)out; (void)size; return 0; }
/* fails only on the pause word of the actor at link 3 (actor_of(3) + 0x5ac, below) */
static int pause_word_failing_read(uint64_t address, void *out, size_t size) { return address == 0x7100030000ull + 0x5ac ? 0 : fake_read(address, out, size); }
/* simulates a short Mach read (partial bytes copied, BowRead returns 0) on a chosen target address or read index */
static uint64_t short_read_addr;
static int short_read_on_call, read_call_count;
static int short_read(uint64_t address, void *out, size_t size) {
    read_call_count++;
    if ((short_read_addr && address == short_read_addr) || (short_read_on_call && read_call_count == short_read_on_call)) {
        if (size > 1) memset(out, 0xaa, size - 1);   /* partial bytes only; caller must reject */
        return 0;
    }
    return fake_read(address, out, size);
}
/* simulates a mid-unload pointer swap right after the bow progress float is read */
static uint64_t swap_trigger_addr, swap_write_addr, swap_new_value;
static int swap_read(uint64_t address, void *out, size_t size) {
    int ok = fake_read(address, out, size);
    if (ok && swap_trigger_addr && address == swap_trigger_addr) {
        memcpy(at(swap_write_addr, 8), &swap_new_value, 8);
        swap_trigger_addr = 0;
    }
    return ok;
}
static void put64(uint64_t address, uint64_t v) { memcpy(at(address, 8), &v, 8); }
static void put32(uint64_t address, uint32_t v) { memcpy(at(address, 4), &v, 4); }
static void putf(uint64_t address, float v) { memcpy(at(address, 4), &v, 4); }
static void put8(uint64_t address, uint8_t v) { *at(address, 1) = v; }
static void puts_(uint64_t address, const char *s) { memcpy(at(address, strlen(s) + 1), s, strlen(s) + 1); }

enum { MAIN = 0x100000000 };
/* 1.4.3's scene slot and actor name offsets, as runtime/game_version.h has them (GAME_ADDR(0x4663f08), GAME_ACTOR_NAME) */
enum { TOTK_SCENE_SLOT = 0x3add238, TOTK_ACTOR = 0x218 };

/* Breath of the Wild 1.9.0: [[main+0x1e14fb0]+0x744] is the draw timer of an object whose vtable is main+0x1d4fd88. */
static void botw(float timer, uint64_t object, uint64_t vtable) {
    reset();
    put64(MAIN + 0x1e14fb0, object);
    if (object) { put64(object, vtable); putf(object + 0x744, timer); }
}

/* Breath of the Wild NS2 Edition (GAME_BOTW2): PlayerInfo (main+0x1efd308, vtable main+0x1d90670) -> +0x60 Player
   (vtable main+0x1d90698) confirms in-play; UIManager (main+0x1f1f4d0, vtable main+0x1dc0220) +0xa0 holds the draw ratio. */
static void botw2(float progress, uint64_t ui, uint64_t ui_vt, uint64_t player, uint64_t player_vt, uint64_t info, uint64_t info_vt) {
    reset();
    put64(MAIN + BOTW2_PLAYER_INFO_SLOT, info);
    if (info) { put64(info, info_vt); put64(info + BOTW2_PLAYER_INFO_PLAYER, player); }
    if (player) put64(player, player_vt);
    put64(MAIN + BOTW2_DRAW_SLOT, ui);
    if (ui) { put64(ui, ui_vt); putf(ui + BOTW2_DRAW_TIMER, progress); }
}

/* Tears of the Kingdom 1.4.3: main+0x3add238 -> +0x1e8 scene (component count at +0x50) -> +0x58 components -> [13] ->
   +0x20 link count, +0x28 links (0x70 each, data at +8) -> data+0x40 actor, name pointer at +0x218; Player's
   [[actor+0x248]+0x760]+0x9 bit 0x20 is the drawn flag. Actors are 0x7100000000 + i * 0x10000; Player is at link `player`. */
static uint64_t actor_of(int i) { return 0x7100000000ull + (uint64_t)i * 0x10000; }
static void totk(int links, int player, uint8_t flags, int components) {
    reset();
    uint64_t module = 0x7000010000, scene = 0x7000020000, comps = 0x7000030000, resident = 0x7000040000, list = 0x7000050000;
    put64(MAIN + 0x3add238, module); put64(module + 0x1e8, scene);
    put32(scene + 0x50, (uint32_t)components); put64(scene + 0x58, comps); put64(comps + 13 * 8, resident);
    put32(resident + 0x20, (uint32_t)links); put64(resident + 0x28, list);
    for (int i = 0; i < links && i < 16; i++) {
        uint64_t data = 0x7000060000 + (uint64_t)i * 0x100, actor = actor_of(i), name = actor + 0x800;
        put64(list + (uint64_t)i * 0x70 + 8, data); put64(data + 0x40, actor); put64(actor + 0x218, name);
        puts_(name, i == player ? "Player" : i == player + 1 ? "PlayerCamera" : "Parasail");
    }
    if (player >= 0 && player < links) {
        uint64_t block = 0x7200000000, sub = 0x7200010000;
        put64(actor_of(player) + 0x248, block); put64(block + 0x760, sub); put8(sub + 9, flags);
    }
}

/* The NS2 Edition: the same chain from its own slot, main+0x3c28300, with the scene at module+0x2b0 (1.4.3: +0x1e8). */
static void totk2(int links, int player, uint8_t flags, uint32_t pause) {
    totk(links, player, flags, 55);
    uint64_t module = 0x7000010000, scene = 0x7000020000;
    put64(MAIN + 0x3add238, 0); put64(module + 0x1e8, 0);
    put64(MAIN + TOTK2_SCENE_SLOT, module); put64(module + TOTK2_SCENE, scene);
    if (player >= 0) put32(actor_of(player) + 0x5ac, pause);
}

int main(void) {
    /* Breath of the Wild 1.9.0 */
    botw(12.5f, 0x7000001000, MAIN + 0x1d4fd88);
    expect(bow_state_botw190(MAIN, fake_read) == BOW_DRAWN, "botw_drawn: a running draw timer is drawn");
    botw(0, 0x7000001000, MAIN + 0x1d4fd88);
    expect(bow_state_botw190(MAIN, fake_read) == BOW_NOT_DRAWN, "botw_idle: timer 0 is not drawn");
    botw(12.5f, 0, 0);
    expect(bow_state_botw190(MAIN, fake_read) == BOW_UNKNOWN, "botw_no_object: an empty slot (title screen) is unknown");
    botw(12.5f, 0x7000001000, MAIN + 0x1d4fd90);
    expect(bow_state_botw190(MAIN, fake_read) == BOW_UNKNOWN, "botw_wrong_vtable: another object in the slot is unknown");
    botw(NAN, 0x7000001000, MAIN + 0x1d4fd88);
    expect(bow_state_botw190(MAIN, fake_read) == BOW_UNKNOWN, "botw_nan_timer: a non-finite timer is unknown");
    botw(12.5f, 0x7000001000, MAIN + 0x1d4fd88);
    expect(bow_state_botw190(MAIN, failing_read) == BOW_UNKNOWN, "botw_unreadable: a failed read is unknown");

    /* Breath of the Wild NS2 Edition (GAME_BOTW2) */
    const uint64_t bw2_ui = 0x7000011000, bw2_player = 0x7000012000, bw2_info = 0x7000013000;
    const uint64_t bw2_ui_vt = MAIN + BOTW2_DRAW_VTABLE, bw2_pl_vt = MAIN + BOTW2_PLAYER_VTABLE, bw2_in_vt = MAIN + BOTW2_PLAYER_INFO_VTABLE;
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_DRAWN, "botw2_drawn: positive draw progress is drawn");
    botw2(1.0f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_DRAWN, "botw2_full_draw: progress 1.0 is drawn");
    botw2(0.0f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_NOT_DRAWN, "botw2_idle: progress 0 is not drawn");
    botw2(-0.01f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_negative: negative draw progress is unknown");
    botw2(1.01f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_over_one: progress > 1.0 is unknown");
    botw2(INFINITY, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_pos_inf: +inf draw progress is unknown");
    botw2(-INFINITY, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_neg_inf: -inf draw progress is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, 0, 0, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_no_player: title screen with null Player is unknown");
    botw2(0.5f, 0, 0, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_no_ui: missing UIManager is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt + 8, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_wrong_ui_vtable: wrong UIManager vtable is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt + 8, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_wrong_player_vtable: wrong Player vtable is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt + 8);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_wrong_info_vtable: wrong PlayerInfo vtable is unknown");
    botw2(NAN, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, fake_read) == BOW_UNKNOWN, "botw2_nan: non-finite draw progress is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    expect(bow_state_botw2(MAIN, failing_read) == BOW_UNKNOWN, "botw2_unreadable: failed read is unknown");
    /* Short read on progress or on post-read pointer stability re-check must fail closed as BOW_UNKNOWN. */
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    short_read_addr = bw2_ui + BOTW2_DRAW_TIMER; short_read_on_call = 0; read_call_count = 0;
    expect(bow_state_botw2(MAIN, short_read) == BOW_UNKNOWN, "botw2_short_progress_read: short progress read is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    short_read_addr = 0; short_read_on_call = 8; read_call_count = 0;
    expect(bow_state_botw2(MAIN, short_read) == BOW_UNKNOWN, "botw2_short_recheck_read: short stability re-read is unknown");
    /* Mid-swap pointer changes after reading progress (PlayerInfo slot, PlayerInfo->mPlayer, or UIManager slot). */
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    swap_trigger_addr = bw2_ui + BOTW2_DRAW_TIMER; swap_write_addr = MAIN + BOTW2_PLAYER_INFO_SLOT; swap_new_value = bw2_info + 0x100;
    expect(bow_state_botw2(MAIN, swap_read) == BOW_UNKNOWN, "botw2_mid_swap_info: PlayerInfo swap mid-read is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    swap_trigger_addr = bw2_ui + BOTW2_DRAW_TIMER; swap_write_addr = bw2_info + BOTW2_PLAYER_INFO_PLAYER; swap_new_value = 0;
    expect(bow_state_botw2(MAIN, swap_read) == BOW_UNKNOWN, "botw2_mid_swap_player_null: Player unload mid-read is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    swap_trigger_addr = bw2_ui + BOTW2_DRAW_TIMER; swap_write_addr = bw2_info + BOTW2_PLAYER_INFO_PLAYER; swap_new_value = bw2_player + 0x100;
    expect(bow_state_botw2(MAIN, swap_read) == BOW_UNKNOWN, "botw2_mid_swap_player_new: Player swap mid-read is unknown");
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    swap_trigger_addr = bw2_ui + BOTW2_DRAW_TIMER; swap_write_addr = MAIN + BOTW2_DRAW_SLOT; swap_new_value = bw2_ui + 0x100;
    expect(bow_state_botw2(MAIN, swap_read) == BOW_UNKNOWN, "botw2_mid_swap_ui: UIManager swap mid-read is unknown");
    /* Paused / overlay state preserving progress: UIManager keeps progress=0.5f while game_has_input=0 or BOW_PAUSED,
       so bow_resists and bow_ready stay 0 until gameplay input resumes. */
    botw2(0.5f, bw2_ui, bw2_ui_vt, bw2_player, bw2_pl_vt, bw2_info, bw2_in_vt);
    int bw2_preserved = bow_state_botw2(MAIN, fake_read);
    expect(bw2_preserved == BOW_DRAWN && !bow_resists(bw2_preserved, 0, 1) && !bow_ready(bw2_preserved, 0, 1),
           "botw2_paused_preserves_progress: preserved progress does not resist while settings/overlay owns input");
    expect(!bow_resists(BOW_PAUSED, 1, 1) && !bow_ready(BOW_PAUSED, 1, 1),
           "botw2_paused_state: paused state never resists or pre-arms triggers");

    /* Tears of the Kingdom 1.4.3 */
    BowTotkCache cache = {0, 0};
    totk(9, 3, 0x20, 55);
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_DRAWN, "totk_drawn: Player's bit 0x20 is drawn");
    expect(cache.actor == actor_of(3), "totk_drawn: the Player actor is cached");
    reads = 0; bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, counting_read, &cache); int warm = reads;
    put8(0x7200010000 + 9, 0);
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_NOT_DRAWN && cache.actor == actor_of(3), "totk_warm_cache: the cached Player follows the bit");
    cache = (BowTotkCache){0, 0}; reads = 0; bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, counting_read, &cache);
    expect(warm < reads, "totk_warm_cache: a cached Player needs fewer reads than a search");
    totk(9, 3, 0x1f, 55); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_NOT_DRAWN, "totk_other_bits: other bits are not drawn");
    totk(9, -1, 0, 55); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_no_player: no Player actor is unknown");
    expect(cache.actor == 0, "totk_no_player: nothing is cached");
    totk(9, 5, 0x20, 55); cache = (BowTotkCache){actor_of(3), 3};   /* the old Player address now holds another actor */
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_DRAWN, "totk_stale_cache: a stale cache is searched again");
    expect(cache.actor == actor_of(5), "totk_stale_cache: the new Player actor is cached");
    /* a freed Player (a world reload made a new one at link 5): the old memory, in no link now, still reads "Player" with bit 0x20 */
    totk(9, 5, 0x00, 55); cache = (BowTotkCache){0x7400000000, 3};
    put64(0x7400000000 + 0x218, 0x7400000800); puts_(0x7400000800, "Player");
    put64(0x7400000000 + 0x248, 0x7300000000); put64(0x7300000000 + 0x760, 0x7300010000); put8(0x7300010000 + 9, 0x20);
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_NOT_DRAWN, "totk_freed_cache: a freed actor that still reads Player is not used");
    expect(cache.actor == actor_of(5), "totk_freed_cache: the live Player actor is cached");
    totk(0, 3, 0x20, 55); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_count_out_of_range: no links is unknown");
    totk(65, 3, 0x20, 55); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_count_out_of_range: 65 links is unknown");
    totk(9, 3, 0x20, 13); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_count_out_of_range: fewer than 14 components is unknown");
    totk(9, 3, 0x20, 55); put64(MAIN + 0x3add238, 0); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_no_scene: an empty scene slot (title screen) is unknown");
    totk(9, 3, 0x20, 55); put64(actor_of(3) + 0x248, 0); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_null_block: a missing state block is unknown");
    totk(9, 3, 0x20, 55); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, failing_read, &cache) == BOW_UNKNOWN, "totk_unreadable: a failed read is unknown");

    /* a menu pauses the world: the Player's word at +0x5ac gets bit 0x40, and the drawn bit keeps whatever it was */
    totk(9, 3, 0x20, 55); put32(actor_of(3) + 0x5ac, 0x080001e2); cache = (BowTotkCache){0, 0};   /* as read in the pause menu */
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_PAUSED, "totk_paused_drawn: a bow drawn under a menu is paused");
    totk(9, 3, 0x00, 55); put32(actor_of(3) + 0x5ac, 0x40); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_PAUSED, "totk_paused_idle: a paused Player is paused");
    totk(9, 3, 0x20, 55); put32(actor_of(3) + 0x5ac, 0x08000122); cache = (BowTotkCache){0, 0};   /* as read in play */
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_DRAWN, "totk_play_flags: the word's other bits do not pause");
    totk(9, 3, 0x20, 55); put32(actor_of(3) + 0x5ac, 0xffffffbfu); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_DRAWN, "totk_play_flags: every bit but 0x40 does not pause");
    totk(9, 3, 0x20, 55); put32(actor_of(3) + 0x5ac, 0x080001e2); cache = (BowTotkCache){0, 0};
    bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache);
    put32(actor_of(3) + 0x5ac, 0x08000122);   /* the menu closed, ZR still held */
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_DRAWN, "totk_unpaused: the draw counts again once the menu closes");
    totk(9, 3, 0x20, 55); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, pause_word_failing_read, &cache) == BOW_UNKNOWN, "totk_pause_word_unreadable: an unreadable pause word is unknown");

    /* stale state: a cached Player no link holds any more, and a scene count past the limit */
    totk(9, -1, 0, 55); cache = (BowTotkCache){0x7400000000, 3};   /* freed memory that still reads Player, drawn, not paused */
    put64(0x7400000000 + 0x218, 0x7400000800); puts_(0x7400000800, "Player");
    put64(0x7400000000 + 0x248, 0x7300000000); put64(0x7300000000 + 0x760, 0x7300010000); put8(0x7300010000 + 9, 0x20);
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_stale_no_player: a cached Player no link holds is unknown");
    expect(cache.actor == 0, "totk_stale_no_player: the cache is dropped");
    totk(9, 3, 0x20, 257); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "totk_count_out_of_range: 257 components is unknown");

    /* the NS2 Edition, as read in run b2-bow (2026-12-12): byte 0x20 while ZR was held, the word 0x8000122 in play and
       0x80001e2 with the map open */
    totk2(9, 8, 0x20, 0x08000122); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk_at(MAIN, TOTK2_SCENE_SLOT, TOTK2_SCENE, TOTK2_ACTOR_NAME, fake_read, &cache) == BOW_DRAWN, "tk2_drawn: Player's bit 0x20 is drawn");
    totk2(9, 8, 0x00, 0x08000122); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk_at(MAIN, TOTK2_SCENE_SLOT, TOTK2_SCENE, TOTK2_ACTOR_NAME, fake_read, &cache) == BOW_NOT_DRAWN, "tk2_idle: not drawn");
    totk2(9, 8, 0x00, 0x080001e2); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk_at(MAIN, TOTK2_SCENE_SLOT, TOTK2_SCENE, TOTK2_ACTOR_NAME, fake_read, &cache) == BOW_PAUSED, "tk2_paused: the map pauses Player");
    totk2(9, 8, 0x20, 0x08000122); cache = (BowTotkCache){0, 0};
    expect(bow_state_totk143(MAIN, TOTK2_SCENE_SLOT, TOTK2_ACTOR_NAME, fake_read, &cache) == BOW_UNKNOWN, "tk2_old_offset: 1.4.3's +0x1e8 finds no scene on the Edition");
    expect(bow_state_totk143(MAIN, TOTK_SCENE_SLOT, TOTK_ACTOR, fake_read, &cache) == BOW_UNKNOWN, "tk2_old_slot: 1.4.3's slot is empty on the Edition");

    /* R2 resists only when every part agrees */
    expect(bow_resists(BOW_DRAWN, 1, 1), "resists: drawn, the game has the controller, the app in front");
    expect(!bow_resists(BOW_PAUSED, 1, 1), "resists: not while paused");
    expect(!bow_resists(BOW_NOT_DRAWN, 1, 1), "resists: not when not drawn");
    expect(!bow_resists(BOW_UNKNOWN, 1, 1), "resists: not when the state is unknown");
    expect(!bow_resists(BOW_DRAWN, 0, 1), "resists: not while the settings panel or keyboard has the controller");
    expect(!bow_resists(BOW_DRAWN, 1, 0), "resists: not while the app is in the background");
    expect(bow_ready(BOW_NOT_DRAWN, 1, 1) && bow_ready(BOW_DRAWN, 1, 1), "ready: in play, drawn or not");
    expect(!bow_ready(BOW_PAUSED, 1, 1) && !bow_ready(BOW_UNKNOWN, 1, 1), "ready: not under a menu, not while the state is unknown");
    expect(!bow_ready(BOW_NOT_DRAWN, 0, 1) && !bow_ready(BOW_NOT_DRAWN, 1, 0), "ready: not without the controller or in the background");
    expect(!bow_resists(7, 1, 1) && !bow_resists(-2, 1, 1), "resists: not for a value no reader returns");

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("bow state: all checks passed\n");
    return 0;
}
