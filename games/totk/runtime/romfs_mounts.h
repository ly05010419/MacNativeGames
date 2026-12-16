/* The names the application's RomFS is mounted under (romfs.c; tests/test_romfs_mounts.c exercises it without game files).
   Horizon mounts the same RomFS under every name nn::fs::MountRom is given, and nn::fs::Unmount removes that one name:
   Tears of the Kingdom NS2's main mounts it, then its porter NRO mounts it again under its own name (2026-12-10). A
   name can show one folder of the RomFS instead of all of it (romfs_mounts_add_folder): Breath of the Wild NS2's program
   holds .nrr alone and mounts the Switch 1 program's data beside it, and its .nup has both in one RomFS (2026-12-16). The
   caller holds its lock around these. */
#pragma once
#include "romfs_path.h"
#include <stddef.h>
#include <string.h>

enum { ROMFS_MOUNT_NAMES = 8, ROMFS_MOUNT_NAME_SIZE = 32 };
typedef struct { char name[ROMFS_MOUNT_NAMES][ROMFS_MOUNT_NAME_SIZE]; const char *folder[ROMFS_MOUNT_NAMES]; } RomfsMounts;   /* folder: the only one the name shows; NULL: the whole RomFS */

static inline int romfs_mounts_count(const RomfsMounts *m) {
    int n = 0;
    for (int i = 0; i < ROMFS_MOUNT_NAMES; i++) n += m->name[i][0] != 0;
    return n;
}
/* 1: added; 0: already mounted under that name; -1: no room. The caller checks the name itself (romfs.c mount_rom). The name
   shows folder (a static string without a slash at its ends) alone, or the whole RomFS with NULL. */
static inline int romfs_mounts_add_folder(RomfsMounts *m, const char *name, const char *folder) {
    int free_slot = -1;
    if (!name || !*name || strlen(name) >= ROMFS_MOUNT_NAME_SIZE) return -1;
    for (int i = 0; i < ROMFS_MOUNT_NAMES; i++) {
        if (!m->name[i][0]) { if (free_slot < 0) free_slot = i; continue; }
        if (!strcmp(m->name[i], name)) return 0;
    }
    if (free_slot < 0) return -1;
    memcpy(m->name[free_slot], name, strlen(name) + 1);
    m->folder[free_slot] = folder;
    return 1;
}
static inline int romfs_mounts_add(RomfsMounts *m, const char *name) { return romfs_mounts_add_folder(m, name, NULL); }
/* 1: removed; 0: not mounted under that name. */
static inline int romfs_mounts_remove(RomfsMounts *m, const char *name) {
    for (int i = 0; name && i < ROMFS_MOUNT_NAMES; i++)
        if (m->name[i][0] && !strcmp(m->name[i], name)) { m->name[i][0] = 0; return 1; }
    return 0;
}
/* The RomFS path of "<name>:/<path>" under any mounted name, or NULL (also for a path outside the one folder the name shows). */
static inline const char *romfs_mounts_relative(const RomfsMounts *m, const char *path) {
    for (int i = 0; path && i < ROMFS_MOUNT_NAMES; i++) {
        if (!m->name[i][0]) continue;
        size_t n = strlen(m->name[i]);
        if (strncmp(path, m->name[i], n) || path[n] != ':') continue;
        const char *relative = romfs_path_relative(m->name[i], path), *folder = m->folder[i];
        size_t f = folder ? strlen(folder) : 0;
        return relative && folder && (strncmp(relative, folder, f) || (relative[f] && relative[f] != '/')) ? NULL : relative;
    }
    return NULL;
}
/* Is the path "<name>:..." under a mounted name? */
static inline int romfs_mounts_owns(const RomfsMounts *m, const char *path) {
    for (int i = 0; path && i < ROMFS_MOUNT_NAMES; i++) {
        size_t n = strlen(m->name[i]);
        if (n && !strncmp(path, m->name[i], n) && path[n] == ':') return 1;
    }
    return 0;
}
