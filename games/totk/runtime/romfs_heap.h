/* A player's mods may change the heap table (System/HeapSize/...HeapDef), which the app's output overlays replace (#2551),
   or bring fonts the game's "UI" heap has no room for (crash reports 1454-1457). scripts/make_mod_manifest.py then writes
   <mods>/.heap: heap-default/ (the mods' table, read when no output overlay applies) and
   romfs-patches-out/<w>x<h>[-scene-<sw>x<sh>]/ (that table with its two 2K heaps grown as the app's own overlay of that size
   grows them, and app-manifest.tsv, a copy of that overlay's manifest.tsv). overlay_init (romfs.c) loads them in place of
   the app's, as it loads a texture pack's. Without them the mods' heap sizes were lost: Weapons of Legend Redux raises the
   RSDB heap from 9,728 to 15,999 KiB, and with the app's table it crashed 3 s in, every time.
   Standard C only: tests/test_romfs_heap.c compiles this header alone.

   With a texture pack (TOTK_TEXTURE_PACK=1) the game has two of a table it reads one of: the pack's resource size table
   knows the sizes of its textures, the mods' those of their files; and the pack has heap tables of its own. The script
   merges the size tables into <mods>/.texture-pack, with made-from.tsv, which names them (romfs_pack_merged), and the heap
   tables into <mods>/.texture-pack/heap, whose folders are .heap's, with the pack's manifest.tsv as app-manifest.tsv. */
#ifndef ROMFS_HEAP_H
#define ROMFS_HEAP_H
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { ROMFS_HEAP_OK = 0, ROMFS_HEAP_MISSING = 1, ROMFS_HEAP_OTHER_APP = 2 };

/* 1 when the mods folder (TOTK_ROMFS_MODS; unset, empty or "0" is none) carries heap tables, with heap = <mods>/.heap. */
static inline int romfs_heap_mods(const char *mods, char *heap, size_t n) {
    char manifest[4200];
    if (!mods || !*mods || !strcmp(mods, "0")) return 0;
    if (snprintf(heap, n, "%s/.heap", mods) >= (int)n) return 0;
    if (snprintf(manifest, sizeof manifest, "%s/heap-default/manifest.tsv", heap) >= (int)sizeof manifest) return 0;
    return access(manifest, R_OK) == 0;
}

/* A small file read whole into buf: its length, or -1 when it is missing, unreadable or longer than cap. */
static inline long romfs_heap_read(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t got = fread(buf, 1, cap, f);
    int longer = fgetc(f) != EOF, bad = ferror(f);
    fclose(f);
    return longer || bad ? -1 : (long)got;
}

/* Whether the mods' heap table of one output size (mine: <.heap>/romfs-patches-out/<size>) was made from the app's overlay
   of that size (app: the app's romfs-patches-out/<size>, or the texture pack's): ROMFS_HEAP_OK when its app-manifest.tsv is that overlay's
   manifest.tsv byte for byte, ROMFS_HEAP_MISSING when the mods have no table of that size, ROMFS_HEAP_OTHER_APP when it was
   made from another one (the app was built again since the mods were applied: its growth of the 2K heaps may differ). */
static inline int romfs_heap_mode(const char *mine, const char *app) {
    char path[4200], made[8192], now[8192];
    if (snprintf(path, sizeof path, "%s/manifest.tsv", mine) >= (int)sizeof path || access(path, R_OK)) return ROMFS_HEAP_MISSING;
    if (snprintf(path, sizeof path, "%s/app-manifest.tsv", mine) >= (int)sizeof path) return ROMFS_HEAP_MISSING;
    long n = romfs_heap_read(path, made, sizeof made);
    if (snprintf(path, sizeof path, "%s/manifest.tsv", app) >= (int)sizeof path) return ROMFS_HEAP_OTHER_APP;
    long m = romfs_heap_read(path, now, sizeof now);
    return n > 0 && n == m && !memcmp(made, now, (size_t)n) ? ROMFS_HEAP_OK : ROMFS_HEAP_OTHER_APP;
}

/* Whether the merged table in folder (<mods>/.texture-pack) was made from the pack's `name` and the mods' as they are now:
   ROMFS_HEAP_OK when made-from.tsv is their one line, ROMFS_HEAP_MISSING without a merged table, ROMFS_HEAP_OTHER_APP when
   it was made from others. */
static inline int romfs_pack_merged(const char *folder, const char *name, const char *pack_sha, const char *mods_sha) {
    char path[4400], made[4400], now[4400];
    if (snprintf(path, sizeof path, "%s/manifest.tsv", folder) >= (int)sizeof path || access(path, R_OK)) return ROMFS_HEAP_MISSING;
    snprintf(path, sizeof path, "%s/made-from.tsv", folder);
    long n = romfs_heap_read(path, made, sizeof made);
    int m = snprintf(now, sizeof now, "%s\t%s\t%s\n", name, pack_sha, mods_sha);
    return n > 0 && n == m && !memcmp(made, now, (size_t)n) ? ROMFS_HEAP_OK : ROMFS_HEAP_OTHER_APP;
}
#endif
