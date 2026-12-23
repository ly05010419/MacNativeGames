/* A path the way the console's file library reads it. The library itself cleans up the path of every nn::fs call before a
   file system sees it (nn::fs::detail::FindFileSystem, then FileSystemAccessor::SetUpPath): a backslash is a slash, several
   slashes are one, "." goes, ".." climbs, the slash at the end goes. So games join a mount and a folder without looking at
   the slashes: Pokopia copies a save to "save://G00/STGDAT01.BIN" ("%s:/", then "%s/%s"). "Invalid path" as the answer to
   that ended the game, which looks for "not found" alone and then closes a handle nobody has set (reports 707 and 802,
   2026-12-22). Five games had been given a remedy of their own before, each for its RomFS alone; now every path a game
   hands over is read here. tests/test_fs_path.py has the library's answers; the libraries of eleven games gave the same
   ones for a million paths each. */
#pragma once
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum { FS_PATH_SIZE = 0x301 };   /* the library's longest path, 0x300, and its end */
enum {                           /* why the library refuses a path */
    FS_PATH_TOO_LONG = 0x2ee602, FS_PATH_BAD_CHARACTER = 0x2ee802, FS_PATH_BAD_FORMAT = 0x2eea02, FS_PATH_ABOVE_ROOT = 0x2eec02,
    FS_PATH_NONE = 0x2f5e02, FS_PATH_NO_MOUNT = 0x2f6202
};

static inline int fs_path_separator(char c) { return c == '/' || c == '\\'; }

/* The length of the mount's name in "mount:/a/b"; the rest of the path starts one character after it. */
static inline unsigned fs_path_mount(const char *path, size_t *length) {
    const char *colon = path ? strchr(path, ':') : NULL;
    if (!path) return FS_PATH_NONE;
    if (!colon || colon == path) return FS_PATH_NO_MOUNT;
    if (!fs_path_separator(colon[1])) return FS_PATH_BAD_FORMAT;
    *length = (size_t)(colon - path);
    return 0;
}

/* Where a name between two slashes leads: into a folder (1), nowhere ("" and ".", 0) or back out ("..", -1). */
static inline int fs_path_step(const char *name, size_t length) {
    if (!length || (length == 1 && name[0] == '.')) return 0;
    return length == 2 && name[0] == '.' && name[1] == '.' ? -1 : 1;
}

/* path: what follows "mount:". out: "/", or "/a/b" without a slash at its end; its text counts only with a 0 result. Only
   what is left at the end has to fit the longest path, not what the game wrote. */
static inline unsigned fs_path_normalize(const char *path, char out[FS_PATH_SIZE]) {
    const char *p = path;
    if (!path || !fs_path_separator(*path)) return FS_PATH_BAD_FORMAT;
    for (long depth = 0; *p;) {   /* from the front: what the library refuses, in its order */
        size_t length = 0;
        for (++p; p[length] && !fs_path_separator(p[length]); ++length)
            if (strchr(":*?<>|", p[length])) return FS_PATH_BAD_CHARACTER;
        if ((depth += fs_path_step(p, length)) < 0) return FS_PATH_ABOVE_ROOT;
        p += length;
    }
    size_t at = FS_PATH_SIZE - 1, out_of = 0;
    out[at] = 0;
    while (p > path) {            /* from the end: the names no ".." after them takes away */
        const char *end = p;
        do --p; while (!fs_path_separator(*p));
        size_t length = (size_t)(end - p);   /* the slash and the name */
        int step = fs_path_step(p + 1, length - 1);
        if (step < 0) ++out_of;
        else if (step && out_of) --out_of;
        else if (step) {
            if (length > at) return FS_PATH_TOO_LONG;
            at -= length; memcpy(out + at, p, length); out[at] = '/';
        }
    }
    if (!out[at]) out[--at] = '/';
    memmove(out, out + at, FS_PATH_SIZE - at);
    return 0;
}

/* The same path in a mount whose files are in the Mac's folder root: root itself for "/". */
static inline unsigned fs_path_in_folder(const char *root, const char *path, char *out, size_t size) {
    char plain[FS_PATH_SIZE];
    unsigned result = fs_path_normalize(path, plain);
    if (result) return result;
    int length = snprintf(out, size, "%s%s", root, plain[1] ? plain : "");
    return length < 0 || (size_t)length >= size ? FS_PATH_TOO_LONG : 0;
}
