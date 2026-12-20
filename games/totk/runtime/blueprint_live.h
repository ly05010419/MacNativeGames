/* 导入 straight into the running game (Tears of the Kingdom 1.4.3 on the Mac; user 2026-12-06: "能不能 不重启 直接生效？" then
   "直接生效"). Included by settings_blueprints.h.
   While the game runs, the Autobuild history is in its game data manager, not in the save: the 究极建造 menu reads it
   from there, and the game's next save writes it out. So the import writes it there, the way the game writes it when the
   player builds something (all of this read from 1.4.3's code and memory, issues_lessons.md 2026-12-06 "建造历史在游戏内存里的
   位置"):
   - main+0x3ad66b0 holds the manager. Its tables (one per kind) are 0x60 apart: +8 the count, +0x10 the entries, +0x18
     the name hash map ({hash, index} pairs, looked up from hash % capacity, one step on at a time, a 0 key ends it),
     +0x24 its capacity, +0x58 the table's changed mask. The game's own getter (main+0x283020) looks names up this way.
   - Every entry: +8 its mask, +0xc its changed byte. Arrays keep two copies, a and b; an entry whose +0x14 is negative
     (the Int kind: +0x10) has only a. The game's write (main+0xa77b44 for an int array, main+0x2abd728 for a binary
     array) puts the value in a and b, sets the entry's pending byte (+0x18; Int: +0x14) to 0 and its changed byte to 1,
     and ors the entry's mask into the table's. The import does the same.
   What goes where is the Saves tab's job (`blueprint_live_plan`, tools/builder/totk_blueprint_live.py: the save import's
   rules on the history as it is in memory). Before writing, everything it read is read again: if the game changed the
   history in between (the player built something), nothing is written and the page says to press again. */
#pragma once
#include <mach/mach_vm.h>

enum { BL_ENTRIES = 30, BL_BLOB = 6688 };
#if defined(GAME_TOTK2)
/* the NS2 Edition: its manager behind main+0x3c21540 (matched from 1.4.3's code, its tables read in its running game,
   run k1-chain 2026-12-12; make_mng_cheats.py BUILDS['tk2']), the same tables and entries */
enum { BL_MGR_AT = 0x3c21540 };
#else
enum { BL_MGR_AT = 0x3ad66b0 };
#endif
enum { BL_BLOBS, BL_ORDER, BL_PICTURE, BL_FAVORITE, BL_FLAG_B, BL_IN_USE, BL_POS, BL_AT, BL_COUNTER, BL_N };
typedef enum { BL_BINARY, BL_INTS, BL_BOOLS, BL_VEC3, BL_INT } BLKind;
typedef struct { uint32_t table, stride, hash; BLKind kind; const char *name; } BLItem;
/* the save's item names' hashes (tools/builder/totk_blueprint.py) */
static const BLItem bl_items[BL_N] = {
 {0x728, 0x60, 0xa56722b6, BL_BINARY, "AutoBuilder.Draft.Content.CombinedActorInfo"},
 {0x128, 0x40, 0xd27f8651, BL_INTS, "order"}, {0x128, 0x40, 0x4058267a, BL_INTS, "picture"},
 {0x68, 0x40, 0x67f4b46b, BL_BOOLS, "favourite"}, {0x68, 0x40, 0x073a8127, BL_BOOLS, "flag b"},
 {0x68, 0x40, 0xb1c6f532, BL_BOOLS, "in use"},
 {0x428, 0x48, 0xc5bf2815, BL_VEC3, "CameraPos"}, {0x428, 0x48, 0xef74dca7, BL_VEC3, "CameraAt"},
 {0xc8, 0x28, 0x52c64b06, BL_INT, "counter"}};
/* where an array keeps its two copies: {count a, data a, count b, data b} */
static const uint8_t bl_copies[][4] = {[BL_BINARY] = {0x20, 0x28, 0x40, 0x48}, [BL_INTS] = {0x20, 0x28, 0x30, 0x38},
                                      [BL_BOOLS] = {0x20, 0x28, 0x30, 0x38}, [BL_VEC3] = {0x28, 0x30, 0x38, 0x40}};

typedef struct {
 uint64_t mgr, entry[BL_N];
 int has_b[BL_N];
 uint64_t data[BL_N][2];               /* the arrays' copies a and b (a binary array: its records) */
 uint64_t lengths[2];                  /* the binary array's lengths, a and b */
 uint64_t blob[BL_ENTRIES][2];         /* each blueprint's bytes, a and b */
} BLHistory;

static int bl_read(uint64_t address, void *out, size_t size) {   /* fails instead of faulting on a bad address */
 mach_vm_size_t got = 0;
 return address && mach_vm_read_overwrite(mach_task_self(), address, size, (mach_vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == size;
}
static uint64_t bl_u64(uint64_t a) { uint64_t v = 0; return bl_read(a, &v, 8) ? v : 0; }
static int32_t bl_i32(uint64_t a, int *ok) { int32_t v = 0; if (!bl_read(a, &v, 4)) *ok = 0; return v; }

/* The entry of `item` in its table, by the name's hash as the game looks it up; 0 when it is not there. */
static uint64_t bl_lookup(uint64_t mgr, const BLItem *item) {
 uint8_t head[0x28];
 if (!bl_read(mgr + item->table, head, sizeof head)) return 0;
 uint32_t count, cap; uint64_t entries, map;
 memcpy(&count, head + 8, 4); memcpy(&entries, head + 0x10, 8); memcpy(&map, head + 0x18, 8); memcpy(&cap, head + 0x24, 4);
 if (!cap || cap > (1u << 20) || count > cap || !entries || !map) return 0;
 for (uint32_t i = item->hash % cap, steps = 0; steps < cap; i = (i + 1) % cap, steps++) {
  uint32_t pair[2];
  if (!bl_read(map + 8ull * i, pair, 8) || !pair[0]) return 0;
  if (pair[0] == item->hash) return pair[1] < count ? entries + (uint64_t)pair[1] * item->stride : 0;
 }
 return 0;
}

/* Every item found and shaped as 1.4.3 keeps it (30 entries, two copies where the entry says so, 6688-byte blueprints);
   NULL, or what is wrong. */
static const char *bl_find(BLHistory *h) {
 memset(h, 0, sizeof *h);
 uint8_t *main = runtime_module_base("main");
 if (!main) return "no main";
 h->mgr = bl_u64((uintptr_t)main + BL_MGR_AT);
 if (!h->mgr) return "the game has no game data yet";
 for (int k = 0; k < BL_N; k++) {
  const BLItem *it = &bl_items[k];
  uint64_t e = h->entry[k] = bl_lookup(h->mgr, it);
  if (!e) return it->name;
  int ok = 1;
  h->has_b[k] = bl_i32(e + (it->kind == BL_INT ? 0x10 : 0x14), &ok) >= 0;
  if (!ok) return it->name;
  if (it->kind == BL_INT) continue;
  const uint8_t *c = bl_copies[it->kind];
  for (int copy = 0; copy < 1 + h->has_b[k]; copy++) {
   if (bl_i32(e + c[2 * copy], &ok) != BL_ENTRIES || !ok) return it->name;
   if (!(h->data[k][copy] = bl_u64(e + c[2 * copy + 1]))) return it->name;
  }
 }
 const uint64_t e = h->entry[BL_BLOBS];
 for (int copy = 0; copy < 1 + h->has_b[BL_BLOBS]; copy++) {
  int ok = 1;
  if (bl_i32(e + (copy ? 0x50 : 0x30), &ok) != BL_ENTRIES || !ok) return "blueprint lengths";
  if (!(h->lengths[copy] = bl_u64(e + (copy ? 0x58 : 0x38)))) return "blueprint lengths";
  for (int i = 0; i < BL_ENTRIES; i++) {
   uint64_t record[2];   /* {room, bytes} */
   if (!bl_read(h->data[BL_BLOBS][copy] + 16ull * i, record, 16) || record[0] < BL_BLOB || !record[1]) return "blueprint records";
   h->blob[i][copy] = record[1];
  }
 }
 return NULL;
}

/* The history as the planner takes it (totk_blueprint_live.read_state): copy a, as the game reads it. */
static NSDictionary *bl_state(const BLHistory *h, NSString **error) {
 int32_t order[BL_ENTRIES], picture[BL_ENTRIES], counter = 0; float pos[BL_ENTRIES][3], at[BL_ENTRIES][3]; uint64_t fav = 0;
 int ok = bl_read(h->data[BL_ORDER][0], order, sizeof order) && bl_read(h->data[BL_PICTURE][0], picture, sizeof picture) &&
          bl_read(h->data[BL_POS][0], pos, sizeof pos) && bl_read(h->data[BL_AT][0], at, sizeof at) &&
          bl_read(h->data[BL_FAVORITE][0], &fav, 8) && bl_read(h->entry[BL_COUNTER] + 0x1c, &counter, 4);
 NSMutableArray *o = [NSMutableArray array], *p = [NSMutableArray array], *f = [NSMutableArray array], *cp = [NSMutableArray array],
                *ca = [NSMutableArray array], *blobs = [NSMutableArray array];
 NSMutableData *bytes = [NSMutableData dataWithLength:BL_BLOB];
 for (int i = 0; ok && i < BL_ENTRIES; i++) {
  [o addObject:@(order[i])]; [p addObject:@(picture[i])]; [f addObject:(fav >> i & 1) ? @YES : @NO];   /* true / false in the JSON: @(x != 0) is an int, 0 or 1 */
  [cp addObject:@[@(pos[i][0]), @(pos[i][1]), @(pos[i][2])]]; [ca addObject:@[@(at[i][0]), @(at[i][1]), @(at[i][2])]];
  ok = bl_read(h->blob[i][0], bytes.mutableBytes, BL_BLOB);
  [blobs addObject:[bytes base64EncodedStringWithOptions:0]];
 }
 if (!ok) { *error = @"the history could not be read"; return nil; }
 return @{@"order": o, @"picture": p, @"favorite": f, @"counter": @(counter), @"camera_pos": cp, @"camera_at": ca, @"blobs": blobs};
}

/* The game's write's end for item k: the pending byte (0: both copies written), the changed byte, the masks. */
static void bl_mark(const BLHistory *h, int k) {
 const BLItem *it = &bl_items[k];
 uint8_t *e = (uint8_t *)(uintptr_t)h->entry[k];
 uint32_t mask; memcpy(&mask, e + 8, 4);
 if (h->has_b[k]) e[it->kind == BL_INT ? 0x14 : 0x18] = 0;
 e[0xc] = 1;
 uint32_t *changed = (uint32_t *)(uintptr_t)(h->mgr + it->table + 0x58);
 *changed |= mask;
}
static void bl_put(const BLHistory *h, int k, size_t at, const void *value, size_t size) {   /* into both copies */
 for (int copy = 0; copy < 1 + h->has_b[k]; copy++) memcpy((uint8_t *)(uintptr_t)h->data[k][copy] + at, value, size);
}
static void bl_put_bit(const BLHistory *h, int k, int i, int on) {
 for (int copy = 0; copy < 1 + h->has_b[k]; copy++) {
  uint64_t *word = (uint64_t *)(uintptr_t)h->data[k][copy];
  *word = on ? *word | 1ull << i : *word & ~(1ull << i);
 }
}

/* The planner's answer into the game, if the history is still what it read (state); NULL, or why not. */
static NSString *bl_write(NSDictionary *state, NSDictionary *plan) {
 BLHistory h;
 const char *missing = bl_find(&h);
 if (missing) return [NSString stringWithFormat:settings_text("游戏里找不到建造历史（%s）", "The game's Autobuild history is not there (%s)"), missing];
 NSString *why = nil;
 NSDictionary *now = bl_state(&h, &why);
 if (!now) return why;
 if (![now isEqualToDictionary:state]) return settings_text("游戏里的建造历史刚变过，再点一次", "The game's Autobuild history just changed; press again");
 NSInteger index = [plan[@"index"] integerValue];
 NSArray *order = plan[@"order"], *pos = plan[@"camera_pos"], *at = plan[@"camera_at"];
 NSData *blob = [[NSData alloc] initWithBase64EncodedString:plan[@"cai"] ?: @"" options:0];
 if (index < 0 || index >= BL_ENTRIES || order.count != BL_ENTRIES || pos.count != 3 || at.count != 3 || blob.length != BL_BLOB)
  return settings_text("导入计划不对", "The import's plan is not right");
 int32_t ints[BL_ENTRIES], picture = [plan[@"picture"] intValue], counter = [plan[@"counter"] intValue];
 float p[3], a[3];
 for (int i = 0; i < BL_ENTRIES; i++) ints[i] = [order[i] intValue];
 for (int i = 0; i < 3; i++) { p[i] = [pos[i] floatValue]; a[i] = [at[i] floatValue]; }
 /* the blueprint: its bytes and length in both copies (main+0x2abd728) */
 int32_t length = BL_BLOB;
 for (int copy = 0; copy < 1 + h.has_b[BL_BLOBS]; copy++) {
  memcpy((void *)(uintptr_t)h.blob[index][copy], blob.bytes, BL_BLOB);
  memcpy((uint8_t *)(uintptr_t)h.lengths[copy] + 4 * index, &length, 4);
 }
 bl_mark(&h, BL_BLOBS);
 bl_put(&h, BL_ORDER, 0, ints, sizeof ints); bl_mark(&h, BL_ORDER);
 bl_put(&h, BL_PICTURE, 4 * index, &picture, 4); bl_mark(&h, BL_PICTURE);
 bl_put(&h, BL_POS, 12 * index, p, 12); bl_mark(&h, BL_POS);
 bl_put(&h, BL_AT, 12 * index, a, 12); bl_mark(&h, BL_AT);
 bl_put_bit(&h, BL_FAVORITE, (int)index, 0); bl_mark(&h, BL_FAVORITE);
 bl_put_bit(&h, BL_FLAG_B, (int)index, 0); bl_mark(&h, BL_FLAG_B);
 bl_put_bit(&h, BL_IN_USE, (int)index, 1); bl_mark(&h, BL_IN_USE);
 uint8_t *c = (uint8_t *)(uintptr_t)h.entry[BL_COUNTER];
 memcpy(c + 0x1c, &counter, 4);
 if (h.has_b[BL_COUNTER]) memcpy(c + 0x20, &counter, 4);
 bl_mark(&h, BL_COUNTER);
 fprintf(stderr, "[blueprints] into the game: entry %ld, place %s, picture %d, counter %d\n", (long)index,
         [[plan[@"place"] description] UTF8String], picture, counter);
 return nil;
}
