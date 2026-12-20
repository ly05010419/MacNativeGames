/* The names the application's RomFS is mounted under (romfs.c; tests/test_romfs_mounts.c exercises it without game files).
   Horizon mounts the same RomFS under every name nn::fs::MountRom is given, and nn::fs::Unmount removes that one name:
   Tears of the Kingdom NS2's main mounts it, then its porter NRO mounts it again under its own name (2026-12-10). The
   caller holds its lock around these. */
#pragma once
#include "romfs_path.h"
#include <stddef.h>
#include <string.h>

enum { ROMFS_MOUNT_NAMES = 8, ROMFS_MOUNT_NAME_SIZE = 32 };
typedef struct { char name[ROMFS_MOUNT_NAMES][ROMFS_MOUNT_NAME_SIZE]; } RomfsMounts;

static inline int romfs_mounts_count(const RomfsMounts *m) {
    int n = 0;
    for (int i = 0; i < ROMFS_MOUNT_NAMES; i++) n += m->name[i][0] != 0;
    return n;
}
/* 1: added; 0: already mounted under that name; -1: no room. The caller checks the name itself (romfs.c mount_rom). */
static inline int romfs_mounts_add(RomfsMounts *m, const char *name) {
    int free_slot = -1;
    if (!name || !*name || strlen(name) >= ROMFS_MOUNT_NAME_SIZE) return -1;
    for (int i = 0; i < ROMFS_MOUNT_NAMES; i++) {
        if (!m->name[i][0]) { if (free_slot < 0) free_slot = i; continue; }
        if (!strcmp(m->name[i], name)) return 0;
    }
    if (free_slot < 0) return -1;
    memcpy(m->name[free_slot], name, strlen(name) + 1);
    return 1;
}
/* 1: removed; 0: not mounted under that name. */
static inline int romfs_mounts_remove(RomfsMounts *m, const char *name) {
    for (int i = 0; name && i < ROMFS_MOUNT_NAMES; i++)
        if (m->name[i][0] && !strcmp(m->name[i], name)) { m->name[i][0] = 0; return 1; }
    return 0;
}
/* The RomFS path of "<name>:/<path>" under any mounted name, or NULL. */
static inline const char *romfs_mounts_relative(const RomfsMounts *m, const char *path) {
    for (int i = 0; path && i < ROMFS_MOUNT_NAMES; i++) {
        if (!m->name[i][0]) continue;
        size_t n = strlen(m->name[i]);
        if (!strncmp(path, m->name[i], n) && path[n] == ':') return romfs_path_relative(m->name[i], path);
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
