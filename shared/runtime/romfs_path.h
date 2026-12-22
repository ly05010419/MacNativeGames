/* RomFS path validation shared by the runtime and game-data-free regressions. */
#pragma once
#include "fs_path.h"

/* A name as the RomFS index has it: "a/b", nothing in it left to clean up. A mount's name is checked with it too. */
static inline int romfs_path_valid_relative(const char *path) {
    if (!path || !*path || *path == '/' || strchr(path, '\\')) return 0;
    for (const char *part = path; *part;) {
        const char *end = strchr(part, '/');
        size_t size = end ? (size_t)(end - part) : strlen(part);
        if (!size || (size == 1 && part[0] == '.') ||
            (size == 2 && part[0] == '.' && part[1] == '.')) return 0;
        if (!end) break;
        part = end + 1;
    }
    return 1;
}

/* What a game's "mount:/a/b" means inside this mount (fs_path.h): "/a/b", "/" for the mount itself, or NULL when the path
   is another mount's or none the library takes. The text is this thread's and lasts until its next call. */
static inline const char *romfs_path_inside(const char *mount, const char *path) {
    static _Thread_local char plain[FS_PATH_SIZE];
    size_t length = 0;
    if (!mount || !*mount || fs_path_mount(path, &length) || strlen(mount) != length || strncmp(path, mount, length)) return NULL;
    return fs_path_normalize(path + length + 1, plain) ? NULL : plain;
}

/* The index's name for a game's path, "a/b"; NULL for the mount itself too, which has none (romfs_path_is_root). */
static inline const char *romfs_path_relative(const char *mount, const char *path) {
    const char *inside = romfs_path_inside(mount, path);
    return inside && inside[1] ? inside + 1 : NULL;
}

static inline int romfs_path_is_root(const char *mount, const char *path) {
    const char *inside = romfs_path_inside(mount, path);
    return inside && !inside[1];
}
