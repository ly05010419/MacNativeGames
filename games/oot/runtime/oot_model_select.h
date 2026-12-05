/* 模型选择 (Ocarina of Time on the Mac, 2026-12-04, user: "做方案1 放在 设置里 新tab 叫 模型选择 点击选中 实时换"): the
   settings page picks the character the player is, through the community mod OoT Character Select (snaildev99, MIT;
   merged as a code mod and its data on the Launcher's Mods page). Nothing of the mod is in this repository: its own
   picker stores the character in a GameData Int of its own and swaps the field Link when the − menu closes while its
   GameData Bool says a swap is pending (its mods/field_swap.py and build.py, read 2026-12-04). This page does what its
   picker's A does and then opens and closes the − menu, so the swap is the mod's own, with its fade:
     CharacterMenu_SelectedCharacter   Int, saved with the save; 0 = the game's own Link, n = the mod's character n
     CharacterMenu_FieldSwapPending    Bool, not saved; read when the − menu closes (Sequence/MinusMenuToMain)
   The game's GameData manager (update 131072): main+0x4c7e180 is a GOT entry of the variable main+0x4e842a8 (checked
   in the retail image; the co-op mod's notes name the same variable), which holds the manager. Its flags are found by the
   murmur3 hash of the name, as the game does: Int map +0xe0 (capacity +0xec), records +0xd8 (count +0xd0, 0x28 bytes,
   value at +0x1c); Bool map +0x20 (capacity +0x2c), records +0x18 (count +0x10, 0x18 bytes, value byte +0x16); map
   entries are {u32 hash, u32 record}, open addressing from hash % capacity, 0 = free. Without the mod's code merged the
   flags do not exist, and the page says so instead of touching anything. */
#pragma once
#include "runtime.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void runtime_input_key_synthetic(unsigned code, int down);   /* runtime/input.c: the fixed key layout (48 = Tab = −) */

enum { OOT_GAMEDATA_VAR = 0x4e842a8, OOT_KEY_MINUS = 48 };

static inline uint32_t oot_murmur3(const char *s) {
    const uint8_t *p = (const uint8_t *)s; size_t n = strlen(s); uint32_t h = 0;
    const uint32_t c1 = 0xcc9e2d51u, c2 = 0x1b873593u;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32_t k; memcpy(&k, p + i, 4);
        k *= c1; k = (k << 15) | (k >> 17); k *= c2;
        h ^= k; h = (h << 13) | (h >> 19); h = h * 5 + 0xe6546b64u;
    }
    uint32_t k = 0;
    switch (n & 3) { case 3: k ^= (uint32_t)p[i + 2] << 16; /* fall through */
                     case 2: k ^= (uint32_t)p[i + 1] << 8;  /* fall through */
                     case 1: k ^= p[i]; k *= c1; k = (k << 15) | (k >> 17); k *= c2; h ^= k; }
    h ^= (uint32_t)n; h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16;
    return h;
}

/* The record of a GameData flag by name (map / capacity / records / count / record size offsets as above), or NULL. */
static inline uint8_t *oot_gamedata_record(const char *name, unsigned map, unsigned cap, unsigned recs, unsigned count, unsigned size) {
    uint8_t *main = runtime_module_base("main");
    if (!main) return NULL;
    uint8_t *mgr; memcpy(&mgr, main + OOT_GAMEDATA_VAR, 8);
    if (!mgr) return NULL;
    uint8_t *table, *records; uint32_t capacity, records_n;
    memcpy(&table, mgr + map, 8); memcpy(&capacity, mgr + cap, 4); memcpy(&records, mgr + recs, 8); memcpy(&records_n, mgr + count, 4);
    if (!table || !capacity || !records) return NULL;
    const uint32_t hash = oot_murmur3(name);
    for (uint32_t probe = 0, at = hash % capacity; probe < capacity; probe++, at = at + 1 == capacity ? 0 : at + 1) {
        uint64_t entry; memcpy(&entry, table + 8ull * at, 8);
        if ((uint32_t)entry == hash) { uint32_t record = (uint32_t)(entry >> 32); return record < records_n ? records + (uint64_t)record * size : NULL; }
        if (!(uint32_t)entry) return NULL;
    }
    return NULL;
}
static inline int32_t *oot_gamedata_int(const char *name) {
    uint8_t *r = oot_gamedata_record(name, 0xe0, 0xec, 0xd8, 0xd0, 0x28);
    return r ? (int32_t *)(void *)(r + 0x1c) : NULL;
}
static inline uint8_t *oot_gamedata_bool(const char *name) {
    uint8_t *r = oot_gamedata_record(name, 0x20, 0x2c, 0x18, 0x10, 0x18);
    return r ? r + 0x16 : NULL;
}

/* The character the player is now (the mod's number, 0 = Link), or -1 without OoT Character Select's code merged. */
static inline int oot_model_current(void) {
    int32_t *v = oot_gamedata_int("CharacterMenu_SelectedCharacter");
    return v ? *v : -1;
}

/* The − menu opened and closed: the mod's own swap runs when it closes (its fade, at the game's own safe point). */
static inline void *oot_model_menu_thread(void *arg) {
    (void)arg;
    usleep(400 * 1000);                                     /* the settings panel has closed; the game has the input */
    runtime_input_key_synthetic(OOT_KEY_MINUS, 1); usleep(120 * 1000); runtime_input_key_synthetic(OOT_KEY_MINUS, 0);
    usleep(900 * 1000);                                     /* the menu is open */
    runtime_input_key_synthetic(OOT_KEY_MINUS, 1); usleep(120 * 1000); runtime_input_key_synthetic(OOT_KEY_MINUS, 0);
    fprintf(stderr, "[model] the − menu opened and closed: OoT Character Select swaps the field Link now\n");
    return NULL;
}

int oot_model_swap_request(int child);   /* oot_model_swap.h: the swap from the frame step, -1 when its hooks are not in */

/* Be character `index`: 0 when done, -1 without the mod's code merged. With the frame-step hooks in (OOT_MODEL_SWAP=1,
   2026-12-05: "选模型时闪地图的问题，根治") the mod's swap routines run directly, without the − menu and without its
   pending flag (which would swap once more at the next menu close); otherwise the menu is opened and closed. */
static inline int oot_model_pick(int index) {
    int32_t *chosen = oot_gamedata_int("CharacterMenu_SelectedCharacter");
    uint8_t *pending = oot_gamedata_bool("CharacterMenu_FieldSwapPending");
    if (!chosen || !pending || index < 0) return -1;
    __atomic_store_n(chosen, index, __ATOMIC_RELEASE);      /* what the picker's A stores */
    uint8_t *child = oot_gamedata_bool("Sequence_IsChildhood");   /* the create node's IsCreateChildPlayer */
    if (oot_model_swap_request(child ? *child : 0) == 0) {
        fprintf(stderr, "[model] character %d picked; the swap runs at the next frame step (no menu)\n", index);
        return 0;
    }
    __atomic_store_n(pending, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[model] character %d picked (CharacterMenu_SelectedCharacter); the swap is pending\n", index);
    pthread_t t;
    if (pthread_create(&t, NULL, oot_model_menu_thread, NULL)) return -1;
    pthread_detach(t);
    return 0;
}
